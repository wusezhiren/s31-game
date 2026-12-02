#include "s31/ws.h"
#include "core_alloc_tracker.h"
#include "../third_party/oswan/WSApu.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern uint8_t **RAMMap, *IRAM, *IO;
extern uint16_t *FrameBuffer;
extern int16_t *sndbuffer[2];
extern void SetHVMode(int mode);
extern int ws_input_poll(int mode);
extern void WsWaveSet(uint8_t voice, uint8_t hvoice);
extern unsigned char *PData[4];
static unsigned frames, audio_calls, expected_width = 224;
int s31_board_present_ws(const uint16_t *pixels, uint16_t width, uint16_t height)
{ assert(pixels && width == expected_width && height == (width == 224 ? 144 : 224)); ++frames; return 0; }
int s31_board_audio_write_ws(const int16_t *samples, size_t bytes)
{ assert(samples && bytes > 0 && bytes % 4 == 0); ++audio_calls; return 0; }

int main(void)
{
    uint8_t *rom = calloc(0x10000, 1); assert(rom);
    rom[0] = 0xEB; rom[1] = 0xFE;
    const uint8_t reset[] = {0xEA, 0, 0, 0, 0xF0};
    memcpy(rom + 0xFFF0, reset, sizeof(reset));
    rom[0xFFFB] = 1;
    char path[128]; snprintf(path, sizeof(path), "/tmp/s31-ws-%ld.sav", (long)getpid());
    unlink(path);
    for (unsigned cycle = 0; cycle < 100; ++cycle) {
        size_t baseline = s31_test_allocations_outstanding();
        s31_ws_t *core = s31_ws_create(); assert(core && !s31_ws_create());
        assert(s31_ws_load_rom(core, rom, 32, S31_GAME_WS) != 0);
        assert(s31_ws_load_rom(core, rom, 0x10000, S31_GAME_WS) == 0);
        assert(!rBuf && !wBuf && !Ch[0].on);
        expected_width = 224;
        s31_ws_set_input(core, S31_BUTTON_UP | S31_BUTTON_A);
        assert(ws_input_poll(0) == ((1 << 4) | (1 << 10)));
        assert(ws_input_poll(1) == ((1 << 1) | (1 << 5) | (1 << 10)));
        s31_ws_run_frame(core);
        SetHVMode(1); expected_width = 144; s31_ws_run_frame(core);
        Ch[0].on = 1; Ch[0].freq = 2000; Ch[0].volL = 15; Ch[0].volR = 0;
        memset(PData[0], 15, 32);
        int sample_position = wBuf;
        WsWaveSet(128, 128);
        assert(sndbuffer[0][sample_position] != sndbuffer[1][sample_position]);
        if (cycle == 0) {
            assert(s31_ws_save_sram(core, path) == 0 && access(path, F_OK) != 0);
            RAMMap[0][17] = 0x5A;
            assert(s31_ws_save_sram(core, path) == 0);
        } else {
            assert(s31_ws_load_sram(core, path) == 0 && RAMMap[0][17] == 0x5A);
            if (cycle == 99) {
                assert(remove(path) == 0);
                assert(s31_ws_save_sram(core, path) == 0 && access(path, F_OK) != 0);
            }
        }
        s31_ws_destroy(core);
        assert(s31_test_allocations_outstanding() == baseline);
        assert(!RAMMap && !IRAM && !IO && !FrameBuffer && !sndbuffer[0] && !sndbuffer[1]);
    }
    assert(frames == 200 && audio_calls == 200);
    for (int failure = 0; failure < 32; ++failure) {
        size_t baseline = s31_test_allocations_outstanding();
        s31_test_allocations_fail_after(failure);
        s31_ws_t *core = s31_ws_create();
        if (core) (void)s31_ws_load_rom(core, rom, 0x10000, S31_GAME_WS);
        s31_test_allocations_fail_after(-1);
        s31_ws_destroy(core);
        assert(s31_test_allocations_outstanding() == baseline);
    }
    unlink(path); free(rom); s31_ws_destroy(NULL);
    puts("WS lifecycle, input, rotation and SRAM tests passed");
    return 0;
}
