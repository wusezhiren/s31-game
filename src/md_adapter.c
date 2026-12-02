#include "s31/md.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gwenesis.h"

#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define MD_AUDIO_BSS EXT_RAM_BSS_ATTR
#else
#define MD_AUDIO_BSS
#endif

#define MD_AUDIO_FRAMES 800
#define MD_SRAM_SIZE 0x10000

extern unsigned char *VRAM;
extern unsigned char gwenesis_vdp_regs[];
extern unsigned short CRAM565[];
extern unsigned short gwenesis_vdp_status;
extern int screen_width;
extern int screen_height;
extern int hint_pending;

int system_clock;
int scan_line;
MD_AUDIO_BSS int16_t gwenesis_sn76489_buffer[GWENESIS_AUDIO_MAX_SAMPLES];
int sn76489_index;
int sn76489_clock;
MD_AUDIO_BSS int16_t gwenesis_ym2612_buffer[GWENESIS_AUDIO_MAX_SAMPLES];
int ym2612_index;
int ym2612_clock;

struct s31_md {
    uint8_t *indexed;
    uint16_t *frame;
    int16_t *audio;
    uint16_t width;
    uint16_t height;
    s31_buttons_t buttons;
    bool loaded;
    bool presented;
};

static s31_md_t *active;

__attribute__((weak)) int s31_board_present_md(const uint16_t *pixels, uint16_t width, uint16_t height)
{ (void)pixels; (void)width; (void)height; return 0; }
__attribute__((weak)) int s31_board_audio_write_md(const int16_t *samples, size_t bytes)
{ (void)samples; (void)bytes; return 0; }

void gwenesis_io_get_buttons(void) {}
SaveState *saveGwenesisStateOpenForRead(const char *fileName) { (void)fileName; return NULL; }
SaveState *saveGwenesisStateOpenForWrite(const char *fileName) { (void)fileName; return NULL; }
int saveGwenesisStateGet(SaveState *state, const char *tagName) { (void)state; (void)tagName; return 0; }
void saveGwenesisStateSet(SaveState *state, const char *tagName, int value)
{ (void)state; (void)tagName; (void)value; }
void saveGwenesisStateGetBuffer(SaveState *state, const char *tagName, void *buffer, int length)
{ (void)state; (void)tagName; (void)buffer; (void)length; }
void saveGwenesisStateSetBuffer(SaveState *state, const char *tagName, void *buffer, int length)
{ (void)state; (void)tagName; (void)buffer; (void)length; }

s31_md_t *s31_md_create(void)
{
    if (active) return NULL;
    s31_md_t *md = calloc(1, sizeof(*md));
    if (!md) return NULL;
    active = md;
    M68K_RAM = calloc(MAX_RAM_SIZE, 1);
    ZRAM = calloc(MAX_Z80_RAM_SIZE, 1);
    VRAM = calloc(0x10000, 1);
    MD_SRAM = calloc(MD_SRAM_SIZE, 1);
    md->indexed = calloc(320 * 241 + 320, 1);
    md->frame = calloc(320 * 240, sizeof(uint16_t));
    md->audio = calloc(MD_AUDIO_FRAMES * 2, sizeof(int16_t));
    YM2612Init();
    if (!M68K_RAM || !ZRAM || !VRAM || !MD_SRAM || !md->indexed || !md->frame ||
        !md->audio || !YM2612Ready()) {
        s31_md_destroy(md);
        return NULL;
    }
    gwenesis_vdp_set_buffer(md->indexed + 160);
    return md;
}

void s31_md_destroy(s31_md_t *md)
{
    if (!md || md != active) return;
    YM2612Shutdown();
    free(ROM_DATA); ROM_DATA = NULL;
    free(M68K_RAM); M68K_RAM = NULL;
    free(ZRAM); ZRAM = NULL;
    free(VRAM); VRAM = NULL;
    free(MD_SRAM); MD_SRAM = NULL;
    gwenesis_rom_alloc_size = gwenesis_rom_actual_size = 0;
    md_sram_enabled = md_sram_has_header = md_sram_dirty = 0;
    gwenesis_vdp_set_buffer(NULL);
    free(md->indexed); free(md->frame); free(md->audio); free(md);
    active = NULL;
}

int s31_md_load_rom(s31_md_t *md, const uint8_t *data, size_t size)
{
    if (!md || md != active || !data || md->loaded || size < 512 || size > 6u * 1024u * 1024u) return -1;
    bool smd = data[1] == 0x03 && data[8] == 0xAA && data[9] == 0xBB;
    if (smd && size < 1024) return -1;
    size_t payload = size - (smd ? 512u : 0u);
    size_t allocated = (payload + 0xFFFFu) & ~(size_t)0xFFFFu;
    uint8_t *copy = calloc(allocated, 1);
    if (!copy) return -1;
    memcpy(copy, data + (smd ? 512u : 0u), payload);
    if (smd) {
        uint8_t *block = malloc(0x4000);
        if (!block) { free(copy); return -1; }
        for (size_t offset = 0; offset + 0x4000 <= payload; offset += 0x4000) {
            memcpy(block, copy + offset, 0x4000);
            for (size_t index = 0; index < 0x2000; ++index) {
                copy[offset + index * 2] = block[0x2000 + index];
                copy[offset + index * 2 + 1] = block[index];
            }
        }
        /* 不完整交错块没有可靠的偶奇分区，拒绝损坏文件。 */
        free(block);
        if (payload % 0x4000) { free(copy); return -1; }
    }
    uint32_t pc = ((uint32_t)copy[4] << 24) | ((uint32_t)copy[5] << 16) |
                  ((uint32_t)copy[6] << 8) | copy[7];
    if (memcmp(copy + 0x100, "SEGA", 4) && memcmp(copy + 0x101, "SEGA", 4) &&
        (!pc || (pc & 1u) || pc >= payload)) {
        free(copy);
        return -1;
    }
    for (size_t offset = 0; offset < allocated; offset += 2) {
        uint8_t byte = copy[offset];
        copy[offset] = copy[offset + 1];
        copy[offset + 1] = byte;
    }
    gwenesis_rom_alloc_size = (unsigned int)allocated;
    load_cartridge(copy, payload);
    power_on();
    reset_emulation();
    md->loaded = true;
    return 0;
}

void s31_md_set_input(s31_md_t *md, s31_buttons_t buttons) { if (md) md->buttons = buttons; }

static int32_t mixed_sample(unsigned int index)
{
    int32_t sample = (index < (unsigned int)ym2612_index ? gwenesis_ym2612_buffer[index] : 0) +
                     (index < (unsigned int)sn76489_index ? gwenesis_sn76489_buffer[index] : 0);
    if (sample > 32767) sample = 32767;
    if (sample < -32768) sample = -32768;
    return sample;
}

void s31_md_run_frame(s31_md_t *md)
{
    if (!md || md != active || !md->loaded) return;
    const s31_buttons_t mapping[8] = {
        S31_BUTTON_UP, S31_BUTTON_DOWN, S31_BUTTON_LEFT, S31_BUTTON_RIGHT,
        S31_BUTTON_A, S31_BUTTON_B | S31_BUTTON_R,
        S31_BUTTON_X | S31_BUTTON_Y | S31_BUTTON_L, S31_BUTTON_START
    };
    for (int button = 0; button < 8; ++button) {
        if (md->buttons & mapping[button]) gwenesis_io_pad_press_button(0, button);
        else gwenesis_io_pad_release_button(0, button);
    }
    int lines = REG1_PAL ? LINES_PER_FRAME_PAL : LINES_PER_FRAME_NTSC;
    int hint_counter = REG10_LINE_COUNTER;
    screen_width = REG12_MODE_H40 ? 320 : 256;
    screen_height = REG1_PAL ? 240 : 224;
    gwenesis_vdp_set_buffer(md->indexed + 160);
    gwenesis_vdp_render_config();
    system_clock = zclk = ym2612_clock = sn76489_clock = 0;
    ym2612_index = sn76489_index = 0;
    scan_line = 0;
    while (scan_line < lines) {
        m68k_run(system_clock + VDP_CYCLES_PER_LINE);
        z80_run(system_clock + VDP_CYCLES_PER_LINE);
        if (scan_line < screen_height) gwenesis_vdp_render_line(scan_line);
        if (scan_line == 0 || scan_line > screen_height) hint_counter = REG10_LINE_COUNTER;
        if (--hint_counter < 0) {
            if (REG0_LINE_INTERRUPT && scan_line <= screen_height) {
                hint_pending = 1;
                if (!(gwenesis_vdp_status & STATUS_VIRQPENDING)) m68k_update_irq(4);
            }
            hint_counter = REG10_LINE_COUNTER;
        }
        ++scan_line;
        if (scan_line == screen_height) {
            if (REG1_VBLANK_INTERRUPT) {
                gwenesis_vdp_status |= STATUS_VIRQPENDING;
                m68k_set_irq(6);
            }
            z80_irq_line(1);
        }
        if (scan_line == screen_height + 1) z80_irq_line(0);
        system_clock += VDP_CYCLES_PER_LINE;
    }
    gwenesis_SN76489_run(system_clock);
    ym2612_run(system_clock);
    m68k.cycles -= system_clock;
    md->width = (uint16_t)screen_width;
    md->height = (uint16_t)screen_height;
    const uint8_t *base = md->indexed + 160;
    for (unsigned int row = 0; row < md->height; ++row) {
        for (unsigned int column = 0; column < md->width; ++column) {
            uint8_t index = base[row * 320 + column];
            md->frame[row * md->width + column] = CRAM565[MODE_SHI ? index : (0x80 | (index & 0x3F))];
        }
    }
    if (!md->presented) { md->presented = true; printf("MD first frame: %ux%u\n", md->width, md->height); }
    s31_board_present_md(md->frame, md->width, md->height);
    unsigned int count = ym2612_index > sn76489_index ? (unsigned int)ym2612_index : (unsigned int)sn76489_index;
    for (unsigned int frame = 0; frame < MD_AUDIO_FRAMES; ++frame) {
        unsigned int position = count > 1 ? frame * (count - 1u) : 0;
        unsigned int index = position / (MD_AUDIO_FRAMES - 1u);
        unsigned int fraction = position % (MD_AUDIO_FRAMES - 1u);
        int32_t first = mixed_sample(index);
        int32_t second = mixed_sample(index + 1u < count ? index + 1u : index);
        int16_t sample = (int16_t)(first + (second - first) * (int32_t)fraction / (MD_AUDIO_FRAMES - 1));
        md->audio[frame * 2] = md->audio[frame * 2 + 1] = sample;
    }
    s31_board_audio_write_md(md->audio, MD_AUDIO_FRAMES * 2 * sizeof(int16_t));
}

int s31_md_load_sram(s31_md_t *md, const char *path)
{
    if (!md || md != active || !md->loaded || !MD_SRAM || !path) return -1;
    FILE *file = fopen(path, "rb"); if (!file) return -1;
    size_t count = fread(MD_SRAM, 1, MD_SRAM_SIZE, file);
    int error = ferror(file);
    int closed = fclose(file);
    if (!count || error || closed) return -1;
    /* 大于 2MiB 的卡带保持由 $A130F1 锁存器按需切换，避免启动阶段遮蔽 $200000 处的 ROM */
    if (gwenesis_rom_actual_size <= 0x200000) md_sram_enabled = 1;
    return 0;
}

int s31_md_save_sram(s31_md_t *md, const char *path)
{
    if (!md || md != active || !md->loaded || !MD_SRAM || !path) return -1;
    if (!md_sram_has_header && !md_sram_dirty) return 0;
    FILE *file = fopen(path, "wb"); if (!file) return -1;
    size_t count = fwrite(MD_SRAM, 1, MD_SRAM_SIZE, file);
    int error = fclose(file);
    if (count != MD_SRAM_SIZE || error) return -1;
    md_sram_dirty = 0;
    return 0;
}
