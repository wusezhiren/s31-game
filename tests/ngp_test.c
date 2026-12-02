#include "s31/ngp.h"
#include "core_alloc_tracker.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
extern uint8_t *mainram, *cpuram, *cpurom, *ngpSaveBuf;
extern uint8_t realBIOSloaded, ngpSaveBufDirty, ngpInputState;
extern uint16_t *totalpalette;
static unsigned frames, audio_calls;
int s31_board_present_ngp(const uint16_t *pixels, uint16_t width, uint16_t height)
{ assert(pixels && width == 160 && height == 152); ++frames; return 0; }
int s31_board_audio_write_ngp(const int16_t *samples, size_t bytes)
{ assert(samples && bytes == 3200); ++audio_calls; return 0; }
int main(void)
{
    uint8_t rom[64] = {0};
    memcpy(rom, "COPYRIGHT BY SNK CORPORATION", 27);
    rom[0x1C] = 0x30; rom[0x1E] = 0x20; rom[0x23] = 0x10;
    rom[0x30] = 0x68; rom[0x31] = 0xFE;
    char path[128]; snprintf(path, sizeof(path), "/tmp/s31-ngp-%ld.sav", (long)getpid());
    unlink(path);
    for (unsigned cycle = 0; cycle < 100; ++cycle) {
        size_t baseline = s31_test_allocations_outstanding();
        s31_ngp_t *core = s31_ngp_create(); assert(core && !s31_ngp_create());
        assert(s31_ngp_load_rom(core, rom, 1, S31_GAME_NGPC) != 0);
        assert(s31_ngp_load_rom(core, rom, sizeof(rom), cycle & 1 ? S31_GAME_NGP : S31_GAME_NGPC) == 0);
        assert(!realBIOSloaded && cpuram[0x6F] == 0x4E && cpuram[0xB8] == 0xAA);
        assert(cpurom[0xE000] == 0xC8 && mainram[0x2F87] == 1);
        assert(mainram[0x2F91] == (cycle & 1 ? 0 : 0x10));
        assert(totalpalette[0x00F] == 0xF800 && totalpalette[0x0F0] == 0x07E0 && totalpalette[0xF00] == 0x001F);
        s31_ngp_set_input(core, S31_BUTTON_A | S31_BUTTON_UP | S31_BUTTON_START);
        assert(ngpInputState == 0x51);
        s31_ngp_set_input(core, S31_BUTTON_START | S31_BUTTON_SELECT); assert(!ngpInputState);
        s31_ngp_run_frame(core);
        if (cycle == 0) {
            assert(s31_ngp_save_sram(core, path) == 0 && access(path, F_OK) != 0);
            ngpSaveBuf[7] = 0x5A; ngpSaveBufDirty = 1;
            assert(s31_ngp_save_sram(core, path) == 0);
        } else assert(s31_ngp_load_sram(core, path) == 0 && ngpSaveBuf[7] == 0x5A);
        s31_ngp_destroy(core);
        assert(s31_test_allocations_outstanding() == baseline);
        assert(!mainram && !cpuram && !cpurom && !ngpSaveBuf && !totalpalette);
    }
    assert(frames == 100 && audio_calls == 100);
    for (int failure = 0; failure < 40; ++failure) {
        size_t baseline = s31_test_allocations_outstanding();
        s31_test_allocations_fail_after(failure);
        s31_ngp_t *core = s31_ngp_create();
        if (core) (void)s31_ngp_load_rom(core, rom, sizeof(rom), S31_GAME_NGPC);
        s31_test_allocations_fail_after(-1);
        s31_ngp_destroy(core);
        assert(s31_test_allocations_outstanding() == baseline);
    }
    unlink(path); s31_ngp_destroy(NULL);
    puts("NGP lifecycle, HLE, RGB565, input and flash tests passed");
    return 0;
}
