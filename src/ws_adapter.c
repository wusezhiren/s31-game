#include "s31/ws.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../third_party/oswan/WS.h"
#include "../third_party/oswan/WSFileio.h"
#include "../third_party/oswan/WSRender.h"
#include "../third_party/oswan/WSApu.h"
#include "cart_sram.h"

struct s31_ws {
    uint8_t *rom_copy;
    uint8_t *snapshot;
    uint16_t *frame;
    int16_t *audio;
    s31_buttons_t buttons;
    bool loaded, painted, presented;
};
static s31_ws_t *active;

__attribute__((weak)) int s31_board_present_ws(const uint16_t *pixels, uint16_t width, uint16_t height)
{ (void)pixels; (void)width; (void)height; return 0; }
__attribute__((weak)) int s31_board_audio_write_ws(const int16_t *samples, size_t bytes)
{ (void)samples; (void)bytes; return 0; }

int ws_input_poll(int mode)
{
    if (!active) return 0;
    s31_buttons_t buttons = active->buttons;
    int state = 0;
    if (mode == 0) {
        if (buttons & S31_BUTTON_UP) state |= 1 << 4;
        if (buttons & S31_BUTTON_RIGHT) state |= 1 << 5;
        if (buttons & S31_BUTTON_DOWN) state |= 1 << 6;
        if (buttons & S31_BUTTON_LEFT) state |= 1 << 7;
        if (buttons & S31_BUTTON_Y) state |= 1 << 0;
        if (buttons & S31_BUTTON_X) state |= 1 << 1;
        if (buttons & S31_BUTTON_R) state |= 1 << 2;
        if (buttons & S31_BUTTON_L) state |= 1 << 3;
    } else {
        if (buttons & S31_BUTTON_UP) state |= 1 << 1;
        if (buttons & S31_BUTTON_RIGHT) state |= 1 << 2;
        if (buttons & S31_BUTTON_DOWN) state |= 1 << 3;
        if (buttons & S31_BUTTON_LEFT) state |= 1 << 0;
        if (buttons & S31_BUTTON_A) state |= 1 << 5;
        if (buttons & S31_BUTTON_B) state |= 1 << 6;
        if (buttons & S31_BUTTON_X) state |= 1 << 4;
        if (buttons & S31_BUTTON_Y) state |= 1 << 7;
    }
    if (buttons & S31_BUTTON_A) state |= 1 << 10;
    if (buttons & S31_BUTTON_B) state |= 1 << 11;
    if (buttons & S31_BUTTON_START) state |= 1 << 9;
    if (buttons & S31_BUTTON_SELECT) state |= 1 << 8;
    return state;
}

void ws_graphics_paint(void)
{
    if (active) active->painted = true;
}

s31_ws_t *s31_ws_create(void)
{
    if (active) return NULL;
    s31_ws_t *ws = calloc(1, sizeof(*ws));
    if (!ws) return NULL;
    active = ws;
    ws->frame = calloc(224 * 144, sizeof(uint16_t));
    ws->audio = calloc(SND_RNGSIZE * 2, sizeof(int16_t));
    ws->snapshot = calloc(0x8000, 1);
    if (!ws->frame || !ws->audio || !ws->snapshot || WsInit() != 0) {
        s31_ws_destroy(ws);
        return NULL;
    }
    return ws;
}

void s31_ws_destroy(s31_ws_t *ws)
{
    if (!ws) return;
    if (ws == active) { WsDeInit(); active = NULL; }
    free(ws->rom_copy);
    free(ws->snapshot);
    free(ws->frame);
    free(ws->audio);
    free(ws);
}

int s31_ws_load_rom(s31_ws_t *ws, const uint8_t *data, size_t size, s31_game_platform_t platform)
{
    if (!ws || ws != active || ws->loaded || !data || size < 1024 || size > 8u * 1024u * 1024u ||
        (platform != S31_GAME_WS && platform != S31_GAME_WSC)) return -1;
    /* 按整银行右对齐填充，避免小镜像或尾部不足一页时越界。 */
    size_t padded = (size + 0xFFFFu) & ~(size_t)0xFFFFu;
    ws->rom_copy = malloc(padded);
    if (!ws->rom_copy) return -1;
    memset(ws->rom_copy, 0xFF, padded);
    memcpy(ws->rom_copy + padded - size, data, size);
    if (WsCreateFromMemory(ws->rom_copy, padded) != 0) {
        WsRelease();
        free(ws->rom_copy); ws->rom_copy = NULL;
        return -1;
    }
    ws->loaded = true;
    if (platform == S31_GAME_WS) IO[0xA0] &= (uint8_t)~2u;
    if (RAMBanks == 1 && RAMSize > 0 && RAMSize <= 0x8000)
        memcpy(ws->snapshot, RAMMap[0], (size_t)RAMSize);
    return 0;
}

void s31_ws_set_input(s31_ws_t *ws, s31_buttons_t buttons)
{ if (ws) ws->buttons = buttons; }

void s31_ws_run_frame(s31_ws_t *ws)
{
    if (!ws || ws != active || !ws->loaded) return;
    ws->painted = false;
    WsRun();
    uint16_t width = WsGetHVMode() ? 144 : 224;
    uint16_t height = WsGetHVMode() ? 224 : 144;
    if (ws->painted) {
        for (unsigned row = 0; row < 144; ++row)
            for (unsigned column = 0; column < 224; ++column) {
                size_t target = width == 224 ? row * 224 + column : (223 - column) * 144 + row;
                ws->frame[target] = FrameBuffer[row * SCREEN_WIDTH + column];
            }
        if (!ws->presented) { printf("WS first frame: %ux%u\n", width, height); ws->presented = true; }
        s31_board_present_ws(ws->frame, width, height);
    }
    size_t frames = 0;
    while (rBuf != wBuf && frames < SND_RNGSIZE) {
        ws->audio[frames * 2] = sndbuffer[0][rBuf];
        ws->audio[frames * 2 + 1] = sndbuffer[1][rBuf];
        rBuf = (rBuf + 1) % SND_RNGSIZE;
        ++frames;
    }
    if (frames) s31_board_audio_write_ws(ws->audio, frames * 2 * sizeof(int16_t));
}

static bool ws_has_sram(s31_ws_t *ws)
{
    return ws && ws == active && ws->loaded && RAMBanks == 1 && RAMSize > 0 && RAMSize <= 0x8000 &&
        RAMMap && RAMMap[0] && RAMMap[0] != MemDummy;
}
int s31_ws_load_sram(s31_ws_t *ws, const char *path)
{ return ws_has_sram(ws) ? cart_sram_load(RAMMap[0], ws->snapshot, (size_t)RAMSize, path) : -1; }
int s31_ws_save_sram(s31_ws_t *ws, const char *path)
{ return ws_has_sram(ws) ? cart_sram_save(RAMMap[0], ws->snapshot, (size_t)RAMSize, path) : 0; }
