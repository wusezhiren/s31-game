#include "s31/vectrex.h"
#include "core_alloc_tracker.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned frames, audio_calls;
static size_t nonzero_pixels;

int s31_board_present_vectrex(const uint16_t *pixels, uint16_t width, uint16_t height)
{
    assert(pixels && width == 198 && height == 240);
    nonzero_pixels = 0;
    for (size_t i = 0; i < (size_t)width * height; ++i)
        if (pixels[i]) ++nonzero_pixels;
    ++frames;
    return 0;
}

int s31_board_audio_write_vectrex(const int16_t *samples, size_t bytes)
{
    assert(samples && bytes == 960u * 4u);
    ++audio_calls;
    return 0;
}

int main(void)
{
    uint8_t rom[256] = {0};
    for (unsigned cycle = 0; cycle < 100; ++cycle) {
        size_t baseline = s31_test_allocations_outstanding();
        s31_vectrex_t *core = s31_vectrex_create();
        assert(core && !s31_vectrex_create());
        assert(s31_vectrex_load_rom(core, NULL, sizeof(rom)) == -1);
        assert(s31_vectrex_load_rom(core, rom, 0) == -1);
        assert(s31_vectrex_load_rom(core, rom, 65537u) == -1);
        assert(s31_vectrex_load_rom(core, rom, sizeof(rom)) == 0);
        assert(s31_vectrex_load_rom(core, rom, sizeof(rom)) == -1);
        assert(s31_vectrex_frame_period_us(core) == 20000u);
        s31_vectrex_set_input(core, S31_BUTTON_A | S31_BUTTON_LEFT);
        s31_vectrex_run_frame(core);
        assert(s31_vectrex_save_sram(core, "/tmp/s31-unused-vec.sav") == 0);
        assert(s31_vectrex_load_sram(core, "/tmp/s31-unused-vec.sav") == -1);
        s31_vectrex_destroy(core);
        assert(s31_test_allocations_outstanding() == baseline);
    }
    assert(frames == 100 && audio_calls == 100);
    /* 连续运行数帧让内建 BIOS 画出启动矢量画面 */
    size_t boot_base = s31_test_allocations_outstanding();
    s31_vectrex_t *boot = s31_vectrex_create();
    assert(boot && s31_vectrex_load_rom(boot, rom, sizeof(rom)) == 0);
    for (unsigned f = 0; f < 10; ++f) s31_vectrex_run_frame(boot);
    s31_vectrex_destroy(boot);
    assert(s31_test_allocations_outstanding() == boot_base);
    assert(nonzero_pixels > 0);
    for (int failure = 0; failure < 16; ++failure) {
        size_t baseline = s31_test_allocations_outstanding();
        s31_test_allocations_fail_after(failure);
        s31_vectrex_t *core = s31_vectrex_create();
        if (core) (void)s31_vectrex_load_rom(core, rom, sizeof(rom));
        s31_test_allocations_fail_after(-1);
        s31_vectrex_destroy(core);
        assert(s31_test_allocations_outstanding() == baseline);
    }
    s31_vectrex_destroy(NULL);
    puts("Vectrex lifecycle, vector rendering and audio tests passed");
    return 0;
}
