#include "s31/a2600.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include "Console.hxx"
#include "Cart.hxx"
#include "Props.hxx"
#include "MD5.hxx"
#include "Sound.hxx"
#include "SerialPort.hxx"
#include "TIA.hxx"
#include "Switches.hxx"
#include "PropsSet.hxx"
#include "Paddles.hxx"
#include "M6532.hxx"
#include "Stubs.hxx"

struct s31_a2600 {
    OSystem *osystem;
    Settings *settings;
    Cartridge *cartridge;
    Console *console;
    uint16_t *frame;
    int16_t *raw_audio;
    int16_t *out_audio;
    const uint32_t *palette32;
    uint16_t palette16[256];
    int32_t dc_x_l, dc_y_l, dc_x_r, dc_y_r;
    s31_buttons_t buttons;
    bool presented;
};

static s31_a2600_t *active;

extern "C" __attribute__((weak)) int s31_board_present_a2600(const uint16_t *pixels, uint16_t width, uint16_t height)
{ (void)pixels; (void)width; (void)height; return 0; }
extern "C" __attribute__((weak)) int s31_board_audio_write_a2600(const int16_t *samples, size_t bytes)
{ (void)samples; (void)bytes; return 0; }

static void release_console(s31_a2600_t *a2600)
{
    if (a2600->console) {
        delete a2600->console;
        a2600->console = NULL;
        a2600->cartridge = NULL;
    } else if (a2600->cartridge) {
        delete a2600->cartridge;
        a2600->cartridge = NULL;
    }
    if (a2600->osystem) a2600->osystem->myConsole = NULL;
    if (a2600->settings) {
        delete a2600->settings;
        a2600->settings = NULL;
    }
    a2600->palette32 = NULL;
}

s31_a2600_t *s31_a2600_create(void)
{
    if (active) return NULL;
    s31_a2600_t *a2600 = static_cast<s31_a2600_t *>(calloc(1, sizeof(*a2600)));
    if (!a2600) return NULL;
    active = a2600;
    a2600->frame = static_cast<uint16_t *>(calloc(320u * 240u, sizeof(uint16_t)));
    a2600->raw_audio = static_cast<int16_t *>(calloc(1024u * 2u, sizeof(int16_t)));
    a2600->out_audio = static_cast<int16_t *>(calloc(1024u * 2u, sizeof(int16_t)));
    a2600->osystem = new (std::nothrow) OSystem();
    if (!a2600->frame || !a2600->raw_audio || !a2600->out_audio || !a2600->osystem) {
        s31_a2600_destroy(a2600);
        return NULL;
    }
    a2600->osystem->myConsole = NULL;
    return a2600;
}

void s31_a2600_destroy(s31_a2600_t *a2600)
{
    if (!a2600) return;
    if (active == a2600) {
        release_console(a2600);
        delete a2600->osystem;
        a2600->osystem = NULL;
        active = NULL;
    }
    free(a2600->frame);
    free(a2600->raw_audio);
    free(a2600->out_audio);
    free(a2600);
}

int s31_a2600_load_rom(s31_a2600_t *a2600, const uint8_t *data, size_t size)
{
    if (!a2600 || active != a2600 || a2600->console || !data || size < 2048u || size > 512u * 1024u) return -1;
    /* 拒绝流式 MovieCart 格式，仅支持标准内存卡带镜像 */
    if (size >= 4 && data[0] == 'M' && data[1] == 'V' && data[2] == 'C' && data[3] == 0) return -1;
    string cart_md5 = MD5(data, static_cast<uint32_t>(size));
    Properties props;
    a2600->osystem->propSet().getMD5(cart_md5, props);
    string cart_type = props.get(Cartridge_Type);
    string cart_id;
    a2600->settings = new (std::nothrow) Settings(a2600->osystem);
    if (!a2600->settings) return -1;
    a2600->settings->setValue("romloadcount", false);
    a2600->settings->setValue("palette", "standard");
    a2600->cartridge = Cartridge::create(data, static_cast<uint32_t>(size), cart_md5,
                                         cart_type, cart_id, *a2600->osystem,
                                         *a2600->settings, string(""));
    if (!a2600->cartridge) {
        release_console(a2600);
        return -1;
    }
    a2600->console = new (std::nothrow) Console(a2600->osystem, a2600->cartridge, props);
    if (!a2600->console) {
        release_console(a2600);
        return -1;
    }
    a2600->osystem->myConsole = a2600->console;
    a2600->console->initializeVideo();
    a2600->console->initializeAudio();
    a2600->dc_x_l = a2600->dc_y_l = a2600->dc_x_r = a2600->dc_y_r = 0;
    a2600->palette32 = NULL;
    return 0;
}

void s31_a2600_set_input(s31_a2600_t *a2600, s31_buttons_t buttons)
{
    if (a2600) a2600->buttons = buttons;
}

static void convert_palette(const uint32_t *palette32, uint16_t *palette16)
{
    for (unsigned i = 0; i < 256; ++i) {
        uint32_t c = palette32[i];
        palette16[i] = static_cast<uint16_t>(((c & 0xF80000u) >> 8) |
                                             ((c & 0x00FC00u) >> 5) |
                                             ((c & 0x0000F8u) >> 3));
    }
}

static void apply_dc_block(s31_a2600_t *a2600, int16_t *buf, unsigned frames)
{
    const int32_t R = 65274;
    int32_t xl_prev = a2600->dc_x_l, yl_prev = a2600->dc_y_l;
    int32_t xr_prev = a2600->dc_x_r, yr_prev = a2600->dc_y_r;
    for (unsigned i = 0; i < frames; ++i) {
        int32_t xl = buf[i * 2];
        int32_t xr = buf[i * 2 + 1];
        int32_t yl = static_cast<int32_t>(xl - xl_prev + ((static_cast<int64_t>(R) * yl_prev) >> 16));
        int32_t yr = static_cast<int32_t>(xr - xr_prev + ((static_cast<int64_t>(R) * yr_prev) >> 16));
        if (yl > 32767) yl = 32767; else if (yl < -32768) yl = -32768;
        if (yr > 32767) yr = 32767; else if (yr < -32768) yr = -32768;
        buf[i * 2] = static_cast<int16_t>(yl);
        buf[i * 2 + 1] = static_cast<int16_t>(yr);
        xl_prev = xl; yl_prev = yl;
        xr_prev = xr; yr_prev = yr;
    }
    a2600->dc_x_l = xl_prev; a2600->dc_y_l = yl_prev;
    a2600->dc_x_r = xr_prev; a2600->dc_y_r = yr_prev;
}

void s31_a2600_run_frame(s31_a2600_t *a2600)
{
    if (!a2600 || active != a2600 || !a2600->console) return;
    Event &ev = a2600->osystem->eventHandler().event();
    s31_buttons_t buttons = a2600->buttons;
    ev.set(Event::JoystickZeroUp,    (buttons & S31_BUTTON_UP) != 0);
    ev.set(Event::JoystickZeroDown,  (buttons & S31_BUTTON_DOWN) != 0);
    ev.set(Event::JoystickZeroLeft,  (buttons & S31_BUTTON_LEFT) != 0);
    ev.set(Event::JoystickZeroRight, (buttons & S31_BUTTON_RIGHT) != 0);
    ev.set(Event::JoystickZeroFire,  (buttons & (S31_BUTTON_A | S31_BUTTON_B | S31_BUTTON_Y)) != 0);
    if (a2600->console->controller(Controller::Left).type() == Controller::Genesis)
        ev.set(Event::JoystickZeroFire5, (buttons & S31_BUTTON_X) != 0);
    const s31_buttons_t exit_combo = S31_BUTTON_START | S31_BUTTON_L | S31_BUTTON_R;
    bool system_combo = ((buttons & S31_BUTTON_START) && (buttons & S31_BUTTON_SELECT)) ||
                        (buttons & exit_combo) == exit_combo;
    ev.set(Event::ConsoleSelect,    !system_combo && (buttons & S31_BUTTON_SELECT) != 0);
    ev.set(Event::ConsoleReset,     !system_combo && (buttons & S31_BUTTON_START) != 0);
    ev.set(Event::ConsoleLeftDiffA, !system_combo && (buttons & S31_BUTTON_L) != 0);
    ev.set(Event::ConsoleRightDiffA,!system_combo && (buttons & S31_BUTTON_R) != 0);
    a2600->console->controller(Controller::Left).update();
    a2600->console->controller(Controller::Right).update();
    a2600->console->switches().update();

    TIA &tia = a2600->console->tia();
    tia.update();

    unsigned src_w = tia.width();
    unsigned src_h = tia.height();
    if (src_w > 160u) src_w = 160u;
    if (src_h > 320u) src_h = 320u;
    unsigned out_w = src_w * 2u;
    unsigned out_h = src_h > 240u ? 240u : src_h;
    unsigned crop_top = (src_h - out_h) / 2u;
    const uint32_t *palette32 = a2600->console->getPalette(0);
    if (palette32 != a2600->palette32) {
        a2600->palette32 = palette32;
        convert_palette(palette32, a2600->palette16);
    }
    const uint8_t *src = tia.currentFrameBuffer();
    for (unsigned row = 0; row < out_h; ++row) {
        const uint8_t *in_row = src + (crop_top + row) * tia.width();
        uint16_t *out_row = a2600->frame + row * out_w;
        for (unsigned col = 0; col < src_w; ++col) {
            uint16_t pixel = a2600->palette16[in_row[col]];
            out_row[col * 2] = pixel;
            out_row[col * 2 + 1] = pixel;
        }
    }
    if (!a2600->presented) {
        printf("A2600 first frame: %ux%u\n", out_w, out_h);
        a2600->presented = true;
    }
    s31_board_present_a2600(a2600->frame, static_cast<uint16_t>(out_w), static_cast<uint16_t>(out_h));

    uint32_t num = a2600->console->getFramerateNum();
    uint32_t den = a2600->console->getFramerateDen();
    if (!num) { num = 1498u; den = 25u; }
    uint32_t src_frames = (31400u * den) / num;
    if (src_frames < 1u) src_frames = 1u;
    if (src_frames > 1024u) src_frames = 1024u;
    a2600->osystem->sound().processFragment(a2600->raw_audio, src_frames);
    apply_dc_block(a2600, a2600->raw_audio, src_frames);

    uint32_t dst_frames = (48000u * den) / num;
    if (dst_frames < 1u) dst_frames = 1u;
    if (dst_frames > 1024u) dst_frames = 1024u;
    for (uint32_t i = 0; i < dst_frames; ++i) {
        uint32_t pos = src_frames > 1u ? static_cast<uint32_t>((static_cast<uint64_t>(i) * (src_frames - 1u) * 65536u) / (dst_frames > 1u ? dst_frames - 1u : 1u)) : 0u;
        uint32_t idx = pos >> 16;
        uint32_t next = idx + 1u < src_frames ? idx + 1u : idx;
        uint32_t frac = pos & 65535u;
        for (unsigned ch = 0; ch < 2u; ++ch) {
            int32_t s0 = a2600->raw_audio[idx * 2u + ch];
            int32_t s1 = a2600->raw_audio[next * 2u + ch];
            a2600->out_audio[i * 2u + ch] = static_cast<int16_t>(s0 + (((s1 - s0) * static_cast<int32_t>(frac)) >> 16));
        }
    }
    s31_board_audio_write_a2600(a2600->out_audio, dst_frames * 2u * sizeof(int16_t));
}

unsigned s31_a2600_frame_period_us(const s31_a2600_t *a2600)
{
    if (!a2600 || !a2600->console) return 16667u;
    uint32_t num = a2600->console->getFramerateNum();
    uint32_t den = a2600->console->getFramerateDen();
    if (!num) return 16667u;
    return static_cast<unsigned>((1000000ULL * den) / num);
}

int s31_a2600_load_sram(s31_a2600_t *a2600, const char *path)
{
    (void)a2600; (void)path;
    return -1;
}

int s31_a2600_save_sram(s31_a2600_t *a2600, const char *path)
{
    (void)path;
    return (a2600 && active == a2600 && a2600->console) ? 0 : -1;
}
