#include "s31/vectrex.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../third_party/vecx/vecx.h"
#include "../third_party/vecx/vecx_psg.h"
#include "../third_party/vecx/e6809.h"
#include "../third_party/vecx/osint.h"
#include "../third_party/vecx/bios/system.h"

#define VECX_OUT_W 198u
#define VECX_OUT_H 240u
#define VECX_VECTOR_CNT (VECTREX_MHZ / 30)
#define VECX_VECTOR_HASH 65521u
#define VECX_RAW_AUDIO_LEN 3800u
#define VECX_AUDIO_FRAMES 960u

struct s31_vectrex {
    uint8_t *cart;
    vector_t *vectors_set;
    long *vector_hash;
    uint16_t *frame;
    int16_t *psgbuf;
    int16_t *dacbuf;
    int16_t audio[VECX_AUDIO_FRAMES * 2u];
    s31_buttons_t buttons;
    bool loaded, presented;
};

static s31_vectrex_t *active;

__attribute__((weak)) int s31_board_present_vectrex(const uint16_t *pixels, uint16_t width, uint16_t height)
{ (void)pixels; (void)width; (void)height; return 0; }
__attribute__((weak)) int s31_board_audio_write_vectrex(const int16_t *samples, size_t bytes)
{ (void)samples; (void)bytes; return 0; }

static uint16_t vecx_rgb565(unsigned char intensity)
{
    unsigned r5 = (unsigned)intensity >> 2;
    unsigned g6 = (unsigned)intensity >> 1;
    unsigned b5 = (unsigned)intensity >> 2;
    return (uint16_t)((r5 << 11) | (g6 << 5) | b5);
}

static void draw_pixel(uint16_t *fb, int x, int y, uint16_t color)
{
    if (x >= 0 && x < (int)VECX_OUT_W && y >= 0 && y < (int)VECX_OUT_H)
        fb[(unsigned)y * VECX_OUT_W + (unsigned)x] = color;
}

static void draw_line(uint16_t *fb, int x0, int y0, int x1, int y1, uint16_t color)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = (dx > dy ? dx : -dy) / 2;
    for (;;) {
        draw_pixel(fb, x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err;
        if (e2 > -dx) { err -= dy; x0 += sx; }
        if (e2 < dy) { err += dx; y0 += sy; }
    }
}

void osint_render(void)
{
    if (!active || !active->frame) return;
    memset(active->frame, 0, VECX_OUT_W * VECX_OUT_H * sizeof(uint16_t));
    for (long i = 0; i < vector_draw_cnt; ++i) {
        unsigned char intensity = vectors_draw[i].color;
        if (intensity >= VECTREX_COLORS) continue;
        int x0 = (int)((int64_t)vectors_draw[i].x0 * (int64_t)VECX_OUT_W / ALG_MAX_X);
        int x1 = (int)((int64_t)vectors_draw[i].x1 * (int64_t)VECX_OUT_W / ALG_MAX_X);
        int y0 = (int)((int64_t)vectors_draw[i].y0 * (int64_t)VECX_OUT_H / ALG_MAX_Y);
        int y1 = (int)((int64_t)vectors_draw[i].y1 * (int64_t)VECX_OUT_H / ALG_MAX_Y);
        uint16_t color = vecx_rgb565(intensity);
        if (x0 == x1 && y0 == y1) draw_pixel(active->frame, x0, y0, color);
        else draw_line(active->frame, x0, y0, x1, y1, color);
    }
}

void vecx_snd_push(unsigned samps)
{
    if (!active || !active->psgbuf || !active->dacbuf) return;
    if (samps > VECX_RAW_AUDIO_LEN) samps = VECX_RAW_AUDIO_LEN;
    for (unsigned i = 0; i < VECX_AUDIO_FRAMES; ++i) {
        int32_t sample = 0;
        if (samps > 0) {
            unsigned start = (unsigned)((uint64_t)i * samps / VECX_AUDIO_FRAMES);
            unsigned end = (unsigned)((uint64_t)(i + 1u) * samps / VECX_AUDIO_FRAMES);
            if (end <= start) end = start + 1u;
            if (end > samps) end = samps;
            int32_t sum = 0;
            for (unsigned j = start; j < end; ++j)
                sum += (int32_t)active->psgbuf[j] + (int32_t)active->dacbuf[j];
            sample = sum / (int32_t)(end - start);
        }
        if (sample > 32767) sample = 32767;
        if (sample < -32768) sample = -32768;
        active->audio[i * 2u] = (int16_t)sample;
        active->audio[i * 2u + 1u] = (int16_t)sample;
    }
    s31_board_audio_write_vectrex(active->audio, sizeof(active->audio));
}

s31_vectrex_t *s31_vectrex_create(void)
{
    if (active) return NULL;
    s31_vectrex_t *vec = calloc(1, sizeof(*vec));
    if (!vec) return NULL;
    active = vec;
    vec->cart = calloc(65536u, 1);
    vec->vectors_set = calloc(2u * VECX_VECTOR_CNT, sizeof(vector_t));
    vec->vector_hash = calloc(VECX_VECTOR_HASH, sizeof(long));
    vec->frame = calloc(VECX_OUT_W * VECX_OUT_H, sizeof(uint16_t));
    vec->psgbuf = calloc(VECX_RAW_AUDIO_LEN, sizeof(int16_t));
    vec->dacbuf = calloc(VECX_RAW_AUDIO_LEN, sizeof(int16_t));
    if (!vec->cart || !vec->vectors_set || !vec->vector_hash ||
        !vec->frame || !vec->psgbuf || !vec->dacbuf) {
        s31_vectrex_destroy(vec);
        return NULL;
    }
    vecx_cart_set_buffer(vec->cart);
    vecx_vectors_set_buffer(vec->vectors_set, vec->vector_hash);
    vecx_psg_set_buffer(vec->psgbuf);
    vecx_dac_set_buffer(vec->dacbuf);
    return vec;
}

void s31_vectrex_destroy(s31_vectrex_t *vec)
{
    if (!vec) return;
    if (active == vec) {
        vecx_cart_set_buffer(NULL);
        vecx_vectors_set_buffer(NULL, NULL);
        vecx_psg_set_buffer(NULL);
        vecx_dac_set_buffer(NULL);
        active = NULL;
    }
    free(vec->cart);
    free(vec->vectors_set);
    free(vec->vector_hash);
    free(vec->frame);
    free(vec->psgbuf);
    free(vec->dacbuf);
    free(vec);
}

int s31_vectrex_load_rom(s31_vectrex_t *vec, const uint8_t *data, size_t size)
{
    if (!vec || active != vec || vec->loaded || !data || size == 0 || size > 65536u) return -1;
    memcpy(vecx_rom, bios_data, bios_data_size);
    memset(vec->cart, 0, 65536u);
    vecx_reset();
    for (size_t i = 0; i < size; ++i) set_cart((unsigned)i, data[i]);
    vecx_reset();
    vec->loaded = true;
    return 0;
}

void s31_vectrex_set_input(s31_vectrex_t *vec, s31_buttons_t buttons)
{
    if (vec) vec->buttons = buttons;
}

void s31_vectrex_run_frame(s31_vectrex_t *vec)
{
    if (!vec || active != vec || !vec->loaded) return;
    s31_buttons_t buttons = vec->buttons;
    alg_jch0 = (buttons & S31_BUTTON_LEFT) ? 0x00u : ((buttons & S31_BUTTON_RIGHT) ? 0xffu : 128u);
    alg_jch1 = (buttons & S31_BUTTON_UP) ? 0xffu : ((buttons & S31_BUTTON_DOWN) ? 0x00u : 128u);
    alg_jch2 = 128u;
    alg_jch3 = 128u;
    uint8_t btn = 0xffu;
    if (buttons & S31_BUTTON_A) btn &= (uint8_t)~0x01u;
    if (buttons & S31_BUTTON_B) btn &= (uint8_t)~0x02u;
    if (buttons & S31_BUTTON_X) btn &= (uint8_t)~0x04u;
    if (buttons & S31_BUTTON_Y) btn &= (uint8_t)~0x08u;
    vecx_psg_io_wr(btn);
    (void)vecx_emu(30000);
    if (!vec->presented) {
        printf("Vectrex first frame: %ux%u\n", VECX_OUT_W, VECX_OUT_H);
        vec->presented = true;
    }
    s31_board_present_vectrex(vec->frame, VECX_OUT_W, VECX_OUT_H);
}

unsigned s31_vectrex_frame_period_us(const s31_vectrex_t *vec)
{
    (void)vec;
    return 20000u;
}

int s31_vectrex_load_sram(s31_vectrex_t *vec, const char *path)
{
    (void)vec; (void)path;
    return -1;
}

int s31_vectrex_save_sram(s31_vectrex_t *vec, const char *path)
{
    (void)path;
    return (vec && active == vec && vec->loaded) ? 0 : -1;
}
