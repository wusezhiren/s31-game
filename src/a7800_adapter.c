#include "s31/a7800.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../third_party/prosystem/Cartridge.h"
#include "../third_party/prosystem/Database.h"
#include "../third_party/prosystem/Bios.h"
#include "../third_party/prosystem/ProSystem.h"
#include "../third_party/prosystem/Maria.h"
#include "../third_party/prosystem/Memory.h"
#include "../third_party/prosystem/Palette.h"
#include "../third_party/prosystem/Tia.h"
#include "../third_party/prosystem/Pokey.h"
#include "../third_party/prosystem/BupChip.h"
#include "cart_sram.h"

struct s31_a7800 {
    uint8_t *rom_copy;
    uint16_t *frame;
    int16_t audio[1920];
    uint16_t palette[256];
    uint8_t snapshot[0x4000];
    uint8_t keyboard[17];
    unsigned frequency;
    bool loaded, presented;
};
static s31_a7800_t *active;

__attribute__((weak)) int s31_board_present_a7800(const uint16_t *pixels, uint16_t width, uint16_t height)
{ (void)pixels; (void)width; (void)height; return 0; }
__attribute__((weak)) int s31_board_audio_write_a7800(const int16_t *samples, size_t bytes)
{ (void)samples; (void)bytes; return 0; }

s31_a7800_t *s31_a7800_create(void)
{
    if (active) return NULL;
    s31_a7800_t *a78 = calloc(1, sizeof(*a78));
    if (!a78) return NULL;
    active = a78;
    a78->frame = calloc(320 * 240, sizeof(uint16_t));
    a78->frequency = 60;
    if (!a78->frame) { s31_a7800_destroy(a78); return NULL; }
    return a78;
}

void s31_a7800_destroy(s31_a7800_t *a78)
{
    if (!a78) return;
    if (active == a78) {
        prosystem_Close(true);
        free(tia_buffer); tia_buffer = NULL;
        free(palette_data); palette_data = NULL;
        palette_default = true;
        bios_Release();
        active = NULL;
    }
    free(a78->rom_copy);
    free(a78->frame);
    free(a78);
}

int s31_a7800_load_rom(s31_a7800_t *a78, const uint8_t *data, size_t size)
{
    if (!a78 || active != a78 || a78->loaded || a78->rom_copy || !data || size < 4096 || size > 1024u * 1024u) return -1;
    a78->rom_copy = malloc(size);
    if (!a78->rom_copy) return -1;
    memcpy(a78->rom_copy, data, size);
    if (!cartridge_Load(true, a78->rom_copy, (uint32_t)size)) return -1;
    database_Load(cartridge_digest);
    cartridge_bank = 0;
    bios_enabled = false;
    if (!prosystem_Reset() || !tia_buffer || !palette_data) return -1;
    for (unsigned index = 0; index < 256; ++index) {
        unsigned red = palette_data[index * 3], green = palette_data[index * 3 + 1], blue = palette_data[index * 3 + 2];
        a78->palette[index] = (uint16_t)(((red & 0xF8) << 8) | ((green & 0xFC) << 3) | (blue >> 3));
    }
    a78->frequency = prosystem_frequency;
    memcpy(a78->snapshot, memory_ram + 0x4000, 0x4000);
    a78->loaded = true;
    s31_a7800_set_input(a78, 0);
    return 0;
}

void s31_a7800_set_input(s31_a7800_t *a78, s31_buttons_t buttons)
{
    if (!a78) return;
    uint8_t next[17] = {0};
    next[0] = !!(buttons & S31_BUTTON_RIGHT);
    next[1] = !!(buttons & S31_BUTTON_LEFT);
    next[2] = !!(buttons & S31_BUTTON_DOWN);
    next[3] = !!(buttons & S31_BUTTON_UP);
    next[4] = !!(buttons & (S31_BUTTON_A | S31_BUTTON_Y));
    next[5] = !!(buttons & (S31_BUTTON_B | S31_BUTTON_X));
    s31_buttons_t exit_combo = S31_BUTTON_START | S31_BUTTON_L | S31_BUTTON_R;
    bool system_combo = ((buttons & S31_BUTTON_START) && (buttons & S31_BUTTON_SELECT)) ||
        (buttons & exit_combo) == exit_combo;
    if (!system_combo) {
        next[12] = !!(buttons & S31_BUTTON_L);
        next[13] = !!(buttons & S31_BUTTON_SELECT) && !(buttons & S31_BUTTON_START);
        next[14] = !!(buttons & S31_BUTTON_R);
    }
    next[15] = 1;
    memcpy(a78->keyboard, next, sizeof(next));
}

static int a7800_sample(unsigned position)
{
    int sample = tia_buffer[position];
    if (cartridge_pokey && pokey_buffer) sample = (sample + pokey_buffer[position]) / 2;
    return (sample - 128) * 192;
}

void s31_a7800_run_frame(s31_a7800_t *a78)
{
    if (!a78 || active != a78 || !a78->loaded) return;
    prosystem_ExecuteFrame(a78->keyboard);
    unsigned width = Rect_GetLength(&maria_visibleArea);
    unsigned visible_height = maria_visibleArea.bottom - maria_visibleArea.top + 1;
    unsigned height = visible_height > 240 ? 240 : visible_height;
    unsigned crop_top = (visible_height - height) / 2;
    unsigned stride = Rect_GetLength(&maria_displayArea);
    unsigned first_row = maria_visibleArea.top - maria_displayArea.top + crop_top;
    if (width > 320 || height > 240) return;
    for (unsigned row = 0; row < height; ++row)
        for (unsigned column = 0; column < width; ++column)
            a78->frame[row * width + column] = a78->palette[maria_surface[(first_row + row) * stride + column]];
    if (!a78->presented) { printf("A7800 first frame: %ux%u\n", width, height); a78->presented = true; }
    s31_board_present_a7800(a78->frame, (uint16_t)width, (uint16_t)height);
    unsigned frames = 48000 / a78->frequency;
    for (unsigned index = 0; index < frames; ++index) {
        uint32_t position = tia_size > 1 ? (uint32_t)((uint64_t)index * (tia_size - 1) * 65536 / (frames - 1)) : 0;
        unsigned source = position >> 16;
        unsigned next = source + 1 < tia_size ? source + 1 : source;
        int sample = tia_size ? a7800_sample(source) : 0;
        if (tia_size) sample += (int)(((int64_t)(a7800_sample(next) - sample) * (position & 65535)) / 65536);
        for (unsigned channel = 0; channel < 2; ++channel) {
            int mixed = sample;
            if (cartridge_bupchip && bupchip_buffer) {
                unsigned source_frame = index * (CORETONE_BUFFER_LEN * 2) / frames;
                mixed += bupchip_buffer[source_frame * 2 + channel];
            }
            if (mixed > 32767) mixed = 32767;
            if (mixed < -32768) mixed = -32768;
            a78->audio[index * 2 + channel] = (int16_t)mixed;
        }
    }
    s31_board_audio_write_a7800(a78->audio, frames * 2 * sizeof(int16_t));
}

unsigned s31_a7800_frame_period_us(const s31_a7800_t *a78)
{ return a78 && a78->frequency == 50 ? 20000 : 16667; }

int s31_a7800_load_sram(s31_a7800_t *a78, const char *path)
{
    if (!a78 || active != a78 || !a78->loaded || cartridge_type != CARTRIDGE_TYPE_SUPERCART_RAM) return -1;
    return cart_sram_load(memory_ram + 0x4000, a78->snapshot, 0x4000, path);
}
int s31_a7800_save_sram(s31_a7800_t *a78, const char *path)
{
    if (!a78 || active != a78 || !a78->loaded) return -1;
    if (cartridge_type != CARTRIDGE_TYPE_SUPERCART_RAM) return 0;
    return cart_sram_save(memory_ram + 0x4000, a78->snapshot, 0x4000, path);
}
