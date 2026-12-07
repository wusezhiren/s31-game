#include "s31/gw.h"
#include "core_alloc_tracker.h"
#include <stdbool.h>
#include "../third_party/gw/src/gw_sys/gw_romloader.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned frames, audio_calls;

int s31_board_present_gw(const uint16_t *pixels, uint16_t width, uint16_t height)
{
    assert(pixels && width == 320 && height == 240);
    ++frames;
    return 0;
}

int s31_board_audio_write_gw(const int16_t *samples, size_t bytes)
{
    assert(samples && bytes == 750u * 4u);
    ++audio_calls;
    return 0;
}

int main(void)
{
    /* 构造最小合法 SM510 Game & Watch 镜像：头 + 段表 + 2 KiB 程序 + 40 字节键盘表 */
    const unsigned segs_count = 256u;
    const unsigned seg_pixel_off = (unsigned)sizeof(gwromheader_t);
    const unsigned seg_pixel_sz = 16u;
    const unsigned seg_off_off = seg_pixel_off + seg_pixel_sz;
    const unsigned seg_off_sz = segs_count * sizeof(unsigned int);
    const unsigned seg_x_off = seg_off_off + seg_off_sz;
    const unsigned seg_xywh_sz = segs_count * sizeof(unsigned short);
    const unsigned seg_y_off = seg_x_off + seg_xywh_sz;
    const unsigned seg_h_off = seg_y_off + seg_xywh_sz;
    const unsigned seg_w_off = seg_h_off + seg_xywh_sz;
    const unsigned prog_off = seg_w_off + seg_xywh_sz;
    const unsigned prog_sz = 2048u;
    const unsigned kb_off = prog_off + prog_sz;
    const unsigned kb_sz = 10u * sizeof(unsigned int);
    const unsigned total_sz = kb_off + kb_sz;

    uint8_t *rom = calloc(total_sz, 1);
    assert(rom);
    gwromheader_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    memcpy(hdr.cpu_name, "SM510", 5);
    memcpy(hdr.rom_signature, "test_gw0", 8);
    hdr.segments_pixel = seg_pixel_off;
    hdr.segments_pixel_size = seg_pixel_sz;
    hdr.segments_offset = seg_off_off;
    hdr.segments_offset_size = seg_off_sz;
    hdr.segments_x = seg_x_off;
    hdr.segments_x_size = seg_xywh_sz;
    hdr.segments_y = seg_y_off;
    hdr.segments_y_size = seg_xywh_sz;
    hdr.segments_height = seg_h_off;
    hdr.segments_height_size = seg_xywh_sz;
    hdr.segments_width = seg_w_off;
    hdr.segments_width_size = seg_xywh_sz;
    hdr.program = prog_off;
    hdr.program_size = prog_sz;
    hdr.keyboard = kb_off;
    hdr.keyboard_size = kb_sz;
    memcpy(rom, &hdr, sizeof(hdr));

    uint8_t bad_rom[256];
    memset(bad_rom, 0x55, sizeof(bad_rom));

    for (unsigned cycle = 0; cycle < 100; ++cycle) {
        size_t baseline = s31_test_allocations_outstanding();
        s31_gw_t *core = s31_gw_create();
        assert(core && !s31_gw_create());
        assert(s31_gw_load_rom(core, NULL, total_sz) == -1);
        assert(s31_gw_load_rom(core, rom, 64) == -1);
        assert(s31_gw_load_rom(core, rom, 400001u) == -1);
        assert(s31_gw_load_rom(core, bad_rom, sizeof(bad_rom)) == -1);
        assert(s31_gw_load_rom(core, rom, total_sz) == 0);
        assert(s31_gw_load_rom(core, rom, total_sz) == -1);
        assert(s31_gw_frame_period_us(core) == 15625u);
        s31_gw_set_input(core, S31_BUTTON_A | S31_BUTTON_RIGHT);
        s31_gw_run_frame(core);
        assert(s31_gw_save_sram(core, "/tmp/s31-unused-gw.sav") == 0);
        assert(s31_gw_load_sram(core, "/tmp/s31-unused-gw.sav") == -1);
        s31_gw_destroy(core);
        assert(s31_test_allocations_outstanding() == baseline);
    }
    assert(frames == 100 && audio_calls == 100);
    for (int failure = 0; failure < 16; ++failure) {
        size_t baseline = s31_test_allocations_outstanding();
        s31_test_allocations_fail_after(failure);
        s31_gw_t *core = s31_gw_create();
        if (core) (void)s31_gw_load_rom(core, rom, total_sz);
        s31_test_allocations_fail_after(-1);
        s31_gw_destroy(core);
        assert(s31_test_allocations_outstanding() == baseline);
    }
    free(rom);
    s31_gw_destroy(NULL);
    puts("Game & Watch lifecycle, video and audio tests passed");
    return 0;
}
