#include "s31/lynx.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include "../third_party/handy/system.h"
#include "cart_sram.h"

struct s31_lynx {
    CSystem *system;
    uint16_t *frame;
    int16_t *audio;
    uint8_t *snapshot;
    s31_buttons_t buttons;
    unsigned width, height, rotation;
    bool presented;
};
static s31_lynx_t *active;

extern "C" __attribute__((weak)) int s31_board_present_lynx(const uint16_t *pixels, uint16_t width, uint16_t height)
{ (void)pixels; (void)width; (void)height; return 0; }
extern "C" __attribute__((weak)) int s31_board_audio_write_lynx(const int16_t *samples, size_t bytes)
{ (void)samples; (void)bytes; return 0; }

static void release_system(s31_lynx_t *lynx)
{
    delete lynx->system;
    lynx->system = NULL;
    free(lynx->snapshot);
    lynx->snapshot = NULL;
    gPrimaryFrameBuffer = NULL;
    gAudioBuffer = NULL;
    gAudioBufferPointer = 0;
    gAudioEnabled = 0;
}

s31_lynx_t *s31_lynx_create(void)
{
    if (active) return NULL;
    s31_lynx_t *lynx = static_cast<s31_lynx_t *>(calloc(1, sizeof(*lynx)));
    if (!lynx) return NULL;
    active = lynx;
    lynx->frame = static_cast<uint16_t *>(calloc(160 * 160, sizeof(uint16_t)));
    lynx->audio = static_cast<int16_t *>(calloc(HANDY_AUDIO_BUFFER_LENGTH, sizeof(int16_t)));
    if (!lynx->frame || !lynx->audio) {
        s31_lynx_destroy(lynx);
        return NULL;
    }
    return lynx;
}

void s31_lynx_destroy(s31_lynx_t *lynx)
{
    if (!lynx) return;
    if (active == lynx) {
        release_system(lynx);
        active = NULL;
    }
    free(lynx->frame);
    free(lynx->audio);
    free(lynx);
}

static bool valid_bank(unsigned size)
{ return size == 0 || size == 0x100 || size == 0x200 || size == 0x400 || size == 0x800; }

int s31_lynx_load_rom(s31_lynx_t *lynx, const uint8_t *data, size_t size)
{
    if (!lynx || active != lynx || lynx->system || !data || size < 64 || size > 4u * 1024u * 1024u) return -1;
    // 卡带银行大小必须合法，避免上游未初始化掩码及越界拷贝。
    if (!memcmp(data, "LYNX", 4)) {
        unsigned bank0 = data[4] | (data[5] << 8), bank1 = data[6] | (data[7] << 8);
        if (!valid_bank(bank0) || !valid_bank(bank1) || !bank0 ||
            size < 64u + (size_t)(bank0 + bank1) * 256u) return -1;
    } else if (!memcmp(data + 6, "BS93", 4)) {
        unsigned address = data[2] | (data[3] << 8), length = data[4] | (data[5] << 8);
        if (size <= 64 || address < 10 || length < 10 || length > size || (size_t)address - 10 + length > 65536) return -1;
    } else if (size != 65536 && size != 131072 && size != 262144 && size != 524288) {
        return -1;
    }
    lynx->system = new (std::nothrow) CSystem(data, static_cast<ULONG>(size), MIKIE_PIXEL_FORMAT_16BPP_565, 48000);
    if (!lynx->system || lynx->system->mFileType == HANDY_FILETYPE_ILLEGAL) {
        release_system(lynx);
        return -1;
    }
    unsigned rotation = lynx->system->mCart->CartGetRotate();
    switch (lynx->system->mCart->CRC32()) {
        case 0x97501709: case 0x0271B6E9: case 0x006FD398: case 0xBCD10C3A:
            rotation = CART_ROTATE_LEFT; break;
        case 0x7F0EC7AD: case 0xAC564BAA: case 0xA53649F1:
            rotation = CART_ROTATE_RIGHT; break;
        default: break;
    }
    lynx->rotation = rotation == CART_ROTATE_LEFT ? MIKIE_ROTATE_L :
        rotation == CART_ROTATE_RIGHT ? MIKIE_ROTATE_R : MIKIE_NO_ROTATE;
    lynx->width = lynx->rotation == MIKIE_NO_ROTATE ? 160 : 102;
    lynx->height = lynx->rotation == MIKIE_NO_ROTATE ? 102 : 160;
    lynx->system->mMikie->SetRotation(lynx->rotation);
    CEEPROM *eeprom = lynx->system->mEEPROM;
    if (eeprom && eeprom->Available() && eeprom->Size() > 0) {
        lynx->snapshot = static_cast<uint8_t *>(malloc(eeprom->Size()));
        if (!lynx->snapshot) { release_system(lynx); return -1; }
        memcpy(lynx->snapshot, eeprom->Data(), eeprom->Size());
    }
    return 0;
}

void s31_lynx_set_input(s31_lynx_t *lynx, s31_buttons_t buttons)
{ if (lynx) lynx->buttons = buttons; }

void s31_lynx_run_frame(s31_lynx_t *lynx)
{
    if (!lynx || active != lynx || !lynx->system) return;
    unsigned up = BUTTON_UP, down = BUTTON_DOWN, left = BUTTON_LEFT, right = BUTTON_RIGHT;
    if (lynx->rotation == MIKIE_ROTATE_L) {
        up = BUTTON_RIGHT; down = BUTTON_LEFT; left = BUTTON_UP; right = BUTTON_DOWN;
    } else if (lynx->rotation == MIKIE_ROTATE_R) {
        up = BUTTON_LEFT; down = BUTTON_RIGHT; left = BUTTON_DOWN; right = BUTTON_UP;
    }
    s31_buttons_t buttons = lynx->buttons;
    ULONG input = 0;
    if (buttons & S31_BUTTON_UP) input |= up;
    if (buttons & S31_BUTTON_DOWN) input |= down;
    if (buttons & S31_BUTTON_LEFT) input |= left;
    if (buttons & S31_BUTTON_RIGHT) input |= right;
    if (buttons & S31_BUTTON_A) input |= BUTTON_A;
    if (buttons & S31_BUTTON_B) input |= BUTTON_B;
    if (buttons & S31_BUTTON_L) input |= BUTTON_OPT1;
    if (buttons & S31_BUTTON_R) input |= BUTTON_OPT2;
    const s31_buttons_t exit_combo = S31_BUTTON_START | S31_BUTTON_L | S31_BUTTON_R;
    bool system_combo = ((buttons & S31_BUTTON_START) && (buttons & S31_BUTTON_SELECT)) || (buttons & exit_combo) == exit_combo;
    if (!system_combo) {
        if (buttons & S31_BUTTON_START) input |= BUTTON_PAUSE;
        if (buttons & S31_BUTTON_SELECT) input |= BUTTON_OPT1;
    }
    lynx->system->SetButtonData(input);
    gPrimaryFrameBuffer = reinterpret_cast<UBYTE *>(lynx->frame);
    gAudioBuffer = lynx->audio;
    gAudioEnabled = 1;
    gAudioBufferPointer = 0;
    lynx->system->UpdateFrame(true);
    if (!gEndOfFrame || gSystemHalt) return;
    if (!lynx->presented) {
        printf("Lynx first frame: %ux%u\n", lynx->width, lynx->height);
        lynx->presented = true;
    }
    s31_board_present_lynx(lynx->frame, lynx->width, lynx->height);
    if (gAudioBufferPointer)
        s31_board_audio_write_lynx(lynx->audio, gAudioBufferPointer * sizeof(int16_t));
}

int s31_lynx_load_sram(s31_lynx_t *lynx, const char *path)
{
    if (!lynx || active != lynx || !lynx->system || !lynx->snapshot) return -1;
    CEEPROM *eeprom = lynx->system->mEEPROM;
    return cart_sram_load(eeprom->Data(), lynx->snapshot, eeprom->Size(), path);
}

int s31_lynx_save_sram(s31_lynx_t *lynx, const char *path)
{
    if (!lynx || active != lynx || !lynx->system) return -1;
    if (!lynx->snapshot) return 0;
    CEEPROM *eeprom = lynx->system->mEEPROM;
    return cart_sram_save(eeprom->Data(), lynx->snapshot, eeprom->Size(), path);
}
