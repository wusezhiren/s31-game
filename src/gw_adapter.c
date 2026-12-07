#include "s31/gw.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../third_party/gw/src/rom_manager.h"
#include "../third_party/gw/src/gw_sys/gw_type_defs.h"
#include "../third_party/gw/src/gw_sys/gw_romloader.h"
#include "../third_party/gw/src/gw_sys/gw_system.h"

#define GW_TICKS_PER_FRAME 2u
#define GW_RAW_SAMPLES (GW_AUDIO_BUFFER_LENGTH * GW_TICKS_PER_FRAME)
#define GW_OUT_AUDIO_FRAMES 750u

unsigned char *ROM_DATA = NULL;
unsigned int ROM_DATA_LENGTH = 0;

struct s31_gw {
    uint8_t *rom_copy;
    uint16_t *frame;
    uint8_t raw_audio[GW_RAW_SAMPLES];
    int16_t audio[GW_OUT_AUDIO_FRAMES * 2u];
    s31_buttons_t buttons;
    bool loaded, presented;
};

static s31_gw_t *active;

__attribute__((weak)) int s31_board_present_gw(const uint16_t *pixels, uint16_t width, uint16_t height)
{ (void)pixels; (void)width; (void)height; return 0; }
__attribute__((weak)) int s31_board_audio_write_gw(const int16_t *samples, size_t bytes)
{ (void)samples; (void)bytes; return 0; }

unsigned int gw_get_buttons(void)
{
    if (!active) return 0;
    s31_buttons_t buttons = active->buttons;
    unsigned int mask = 0;
    if (buttons & S31_BUTTON_LEFT) mask |= GW_BUTTON_LEFT;
    if (buttons & S31_BUTTON_UP) mask |= GW_BUTTON_UP;
    if (buttons & S31_BUTTON_RIGHT) mask |= GW_BUTTON_RIGHT;
    if (buttons & S31_BUTTON_DOWN) mask |= GW_BUTTON_DOWN;
    if (buttons & S31_BUTTON_A) mask |= GW_BUTTON_A;
    if (buttons & S31_BUTTON_B) mask |= GW_BUTTON_B;
    if (buttons & S31_BUTTON_X) mask |= GW_BUTTON_GAME;
    if (buttons & S31_BUTTON_Y) mask |= GW_BUTTON_TIME;
    s31_buttons_t exit_combo = S31_BUTTON_START | S31_BUTTON_L | S31_BUTTON_R;
    bool system_combo = ((buttons & S31_BUTTON_START) && (buttons & S31_BUTTON_SELECT)) ||
                        (buttons & exit_combo) == exit_combo;
    if (!system_combo) {
        if (buttons & S31_BUTTON_START) mask |= GW_BUTTON_GAME;
        if (buttons & S31_BUTTON_SELECT) mask |= GW_BUTTON_TIME;
    }
    return mask;
}

s31_gw_t *s31_gw_create(void)
{
    if (active) return NULL;
    s31_gw_t *gw = calloc(1, sizeof(*gw));
    if (!gw) return NULL;
    active = gw;
    gw->frame = calloc(GW_SCREEN_WIDTH * GW_SCREEN_HEIGHT, sizeof(uint16_t));
    if (!gw->frame) {
        s31_gw_destroy(gw);
        return NULL;
    }
    return gw;
}

void s31_gw_destroy(s31_gw_t *gw)
{
    if (!gw) return;
    if (active == gw) {
        gw_romloader_free();
        ROM_DATA = NULL;
        ROM_DATA_LENGTH = 0;
        active = NULL;
    }
    free(gw->rom_copy);
    free(gw->frame);
    free(gw);
}

int s31_gw_load_rom(s31_gw_t *gw, const uint8_t *data, size_t size)
{
    if (!gw || active != gw || gw->loaded || gw->rom_copy || !data ||
        size < sizeof(gwromheader_t) || size > 400000u) return -1;
    gw->rom_copy = malloc(size);
    if (!gw->rom_copy) return -1;
    memcpy(gw->rom_copy, data, size);
    ROM_DATA = gw->rom_copy;
    ROM_DATA_LENGTH = (unsigned int)size;
    if (!gw_system_romload() || !gw_system_config()) {
        gw_romloader_free();
        ROM_DATA = NULL;
        ROM_DATA_LENGTH = 0;
        free(gw->rom_copy);
        gw->rom_copy = NULL;
        return -1;
    }
    gw_system_start();
    gw_system_reset();
    gw_system_sound_init();
    gw->loaded = true;
    return 0;
}

void s31_gw_set_input(s31_gw_t *gw, s31_buttons_t buttons)
{
    if (gw) gw->buttons = buttons;
}

void s31_gw_run_frame(s31_gw_t *gw)
{
    if (!gw || active != gw || !gw->loaded) return;
    for (unsigned tick = 0; tick < GW_TICKS_PER_FRAME; ++tick) {
        gw_system_run(GW_SYSTEM_CYCLES);
        memcpy(gw->raw_audio + tick * GW_AUDIO_BUFFER_LENGTH, gw_audio_buffer, GW_AUDIO_BUFFER_LENGTH);
        gw_audio_buffer_copied = true;
    }
    gw_system_blit(gw->frame);
    if (!gw->presented) {
        printf("GW first frame: %ux%u\n", GW_SCREEN_WIDTH, GW_SCREEN_HEIGHT);
        gw->presented = true;
    }
    s31_board_present_gw(gw->frame, GW_SCREEN_WIDTH, GW_SCREEN_HEIGHT);
    for (unsigned i = 0; i < GW_OUT_AUDIO_FRAMES; ++i) {
        unsigned src = (unsigned)((uint64_t)i * GW_RAW_SAMPLES / GW_OUT_AUDIO_FRAMES);
        uint8_t level = gw->raw_audio[src];
        int16_t sample = (int16_t)(level ? (int)(level & 3u) * 4096 : 0);
        gw->audio[i * 2u] = sample;
        gw->audio[i * 2u + 1u] = sample;
    }
    s31_board_audio_write_gw(gw->audio, sizeof(gw->audio));
}

unsigned s31_gw_frame_period_us(const s31_gw_t *gw)
{
    (void)gw;
    return 15625u;
}

int s31_gw_load_sram(s31_gw_t *gw, const char *path)
{
    (void)gw; (void)path;
    return -1;
}

int s31_gw_save_sram(s31_gw_t *gw, const char *path)
{
    (void)path;
    return (gw && active == gw && gw->loaded) ? 0 : -1;
}
