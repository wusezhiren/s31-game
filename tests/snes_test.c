#include "s31/snes.h"
#include "core_alloc_tracker.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../third_party/snes9x/snes9x.h"

static unsigned video_calls, audio_calls, expected_fps = 60;
int s31_board_present_snes(const uint16_t *pixels, uint16_t width, uint16_t height)
{ assert(pixels && width == 256 && height > 0 && height <= 239); ++video_calls; return 0; }
int s31_board_audio_write_snes(const int16_t *samples, size_t bytes)
{ assert(samples && bytes == (expected_fps == 50 ? 3840u : 3200u)); ++audio_calls; return 0; }

static void make_rom(uint8_t *rom, unsigned region)
{
    memset(rom, 0, 32768);
    // 自制 LoROM：开屏、写入红色背景，然后停留在短跳转循环。
    const uint8_t program[] = {
        0x78, 0xA9, 0x0F, 0x8D, 0x00, 0x21,
        0xA9, 0x00, 0x8D, 0x21, 0x21,
        0xA9, 0x1F, 0x8D, 0x22, 0x21,
        0xA9, 0x00, 0x8D, 0x22, 0x21, 0x80, 0xFE,
    };
    memcpy(rom, program, sizeof(program));
    memset(rom + 0x7FC0, ' ', 21);
    memcpy(rom + 0x7FC0, "S31 SYNTHETIC TEST", 18);
    rom[0x7FD5] = 0x20; rom[0x7FD6] = 2; rom[0x7FD7] = 5;
    rom[0x7FD8] = 3; rom[0x7FD9] = (uint8_t)region;
    rom[0x7FDC] = 0xFF; rom[0x7FDD] = 0xFF;
    rom[0x7FFD] = 0x80;
}

int main(void)
{
    uint8_t rom[32768];
    char path[128]; snprintf(path, sizeof(path), "/tmp/s31-snes-%ld.sav", (long)getpid()); unlink(path);
    for (unsigned cycle = 0; cycle < 100; ++cycle) {
        size_t baseline = s31_test_allocations_outstanding();
        expected_fps = cycle & 1 ? 50 : 60;
        make_rom(rom, cycle & 1 ? 2 : 1);
        s31_snes_t *core = s31_snes_create(); assert(core && !Memory.ROM && !s31_snes_create());
        assert(s31_snes_load_rom(core, NULL, sizeof(rom)) == -1);
        assert(s31_snes_load_rom(core, rom, 32767) == -1);
        assert(s31_snes_load_rom(core, rom, 6u * 1024u * 1024u + 1) == -1);
        if (cycle & 2) {
            uint8_t headered[32768 + 512] = {0}; memcpy(headered + 512, rom, sizeof(rom));
            assert(s31_snes_load_rom(core, headered, sizeof(headered)) == 0);
            assert(Memory.ROM_Offset == 512);
        } else assert(s31_snes_load_rom(core, rom, sizeof(rom)) == 0);
        assert(Memory.ROM_AllocSize < 200000 && s31_snes_fps(core) == expected_fps);
        s31_snes_set_input(core, S31_BUTTON_A | S31_BUTTON_B | S31_BUTTON_X | S31_BUTTON_Y |
            S31_BUTTON_L | S31_BUTTON_R | S31_BUTTON_UP | S31_BUTTON_DOWN | S31_BUTTON_LEFT | S31_BUTTON_RIGHT);
        assert(S9xReadJoypad(0) == (SNES_A_MASK | SNES_B_MASK | SNES_X_MASK | SNES_Y_MASK |
            SNES_TL_MASK | SNES_TR_MASK | SNES_UP_MASK | SNES_DOWN_MASK | SNES_LEFT_MASK | SNES_RIGHT_MASK));
        assert(!S9xReadJoypad(1));
        s31_snes_set_input(core, S31_BUTTON_START | S31_BUTTON_SELECT); assert(!S9xReadJoypad(0));
        s31_snes_set_input(core, S31_BUTTON_START); assert(S9xReadJoypad(0) == SNES_START_MASK);
        s31_snes_run_frame(core);
        if (cycle % 4 == 0) {
            S9xSetPPU(5, 0x2105);
            S9xSetPPU(1, 0x2133);
        } else if (cycle % 4 == 1) {
            S9xSetPPU(5, 0x2105);
        }
        s31_snes_run_frame(core);
        if (cycle % 4 <= 1) assert(IPPU.RenderedScreenWidth == 512);
        if (cycle == 0) {
            assert(s31_snes_save_sram(core, path) == 0 && access(path, F_OK) != 0);
            Memory.SRAM[7] = 0x5A;
            assert(s31_snes_save_sram(core, path) == 0);
        } else assert(s31_snes_load_sram(core, path) == 0 && Memory.SRAM[7] == 0x5A);
        s31_snes_destroy(core);
        assert(!Memory.ROM && !Memory.RAM && !Memory.SRAM && !IAPU.RAM);
        assert(!GFX.Screen && !GFX.SubScreen && !GFX.ZBuffer && !GFX.SubZBuffer);
        assert(s31_test_allocations_outstanding() == baseline);
    }
    assert(video_calls == 200 && audio_calls == 200);
    make_rom(rom, 1);
    for (int failure = 0; failure < 32; ++failure) {
        size_t baseline = s31_test_allocations_outstanding();
        s31_test_allocations_fail_after(failure);
        s31_snes_t *core = s31_snes_create();
        if (core) (void)s31_snes_load_rom(core, rom, sizeof(rom));
        s31_test_allocations_fail_after(-1);
        s31_snes_destroy(core);
        assert(s31_test_allocations_outstanding() == baseline);
    }
    unlink(path); s31_snes_destroy(NULL);
    puts("SNES lifecycle, dynamic ROM, PAL/NTSC, input and SRAM tests passed");
    return 0;
}
