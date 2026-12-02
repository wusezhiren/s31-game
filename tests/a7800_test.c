#include "s31/a7800.h"
#include "core_alloc_tracker.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
extern uint8_t *memory_ram, *maria_surface, *tia_buffer;
extern uint8_t cartridge_type;
static unsigned frames, audio_calls, expected_height = 223, expected_bytes = 3200;
int s31_board_present_a7800(const uint16_t *pixels, uint16_t width, uint16_t height)
{ assert(pixels && width == 320 && height == expected_height); ++frames; return 0; }
int s31_board_audio_write_a7800(const int16_t *samples, size_t bytes)
{ assert(samples && bytes == expected_bytes); ++audio_calls; return 0; }
int main(void)
{
    uint8_t *rom = calloc(128 + 0x4000, 1); assert(rom);
    rom[0] = 1; memcpy(rom + 1, "ATARI7800", 9);
    rom[51] = 0x40;
    rom[128] = 0x4C; rom[129] = 0; rom[130] = 0xC0;
    rom[128 + 0x3FFC] = 0; rom[128 + 0x3FFD] = 0xC0;
    char path[128]; snprintf(path, sizeof(path), "/tmp/s31-a78-%ld.sav", (long)getpid());
    unlink(path);
    char ram_path[128]; snprintf(ram_path, sizeof(ram_path), "/tmp/s31-a78-ram-%ld.sav", (long)getpid());
    unlink(ram_path);
    for (unsigned cycle = 0; cycle < 100; ++cycle) {
        size_t baseline = s31_test_allocations_outstanding();
        rom[57] = cycle & 1;
        expected_height = cycle & 1 ? 240 : 223;
        expected_bytes = cycle & 1 ? 3840 : 3200;
        s31_a7800_t *core = s31_a7800_create(); assert(core && !s31_a7800_create());
        assert(s31_a7800_load_rom(core, rom, 10) != 0);
        assert(s31_a7800_load_rom(core, rom, 128 + 0x4000) == 0);
        assert(s31_a7800_frame_period_us(core) == (cycle & 1 ? 20000 : 16667));
        s31_a7800_set_input(core, S31_BUTTON_A | S31_BUTTON_UP);
        s31_a7800_run_frame(core);
        assert(s31_a7800_save_sram(core, path) == 0 && access(path, F_OK) != 0);
        /* 单独切换到带 RAM 的卡带类型，验证非平凡存档与恢复。 */
        cartridge_type = 3;
        if (cycle == 0) {
            memory_ram[0x4017] = 0x5A;
            assert(s31_a7800_save_sram(core, ram_path) == 0);
        } else assert(s31_a7800_load_sram(core, ram_path) == 0 && memory_ram[0x4017] == 0x5A);
        s31_a7800_destroy(core); assert(!memory_ram && !maria_surface && !tia_buffer);
        assert(s31_test_allocations_outstanding() == baseline);
    }
    assert(frames == 100 && audio_calls == 100);
    /* PAL 卡带退出后，无头镜像不得继承制式与带 RAM 的卡带类型。 */
    size_t raw_baseline = s31_test_allocations_outstanding();
    s31_a7800_t *raw_core = s31_a7800_create(); assert(raw_core);
    expected_height = 223; expected_bytes = 3200;
    assert(s31_a7800_load_rom(raw_core, rom + 128, 0x4000) == 0);
    assert(s31_a7800_frame_period_us(raw_core) == 16667 && cartridge_type == 0);
    s31_a7800_run_frame(raw_core);
    s31_a7800_destroy(raw_core);
    assert(s31_test_allocations_outstanding() == raw_baseline);
    for (int failure = 0; failure < 32; ++failure) {
        size_t baseline = s31_test_allocations_outstanding();
        s31_test_allocations_fail_after(failure);
        s31_a7800_t *core = s31_a7800_create();
        if (core) (void)s31_a7800_load_rom(core, rom, 128 + 0x4000);
        s31_test_allocations_fail_after(-1);
        s31_a7800_destroy(core);
        assert(s31_test_allocations_outstanding() == baseline);
    }
    unlink(ram_path); free(rom); s31_a7800_destroy(NULL);
    puts("A7800 NTSC/PAL lifecycle and audio tests passed");
    return 0;
}
