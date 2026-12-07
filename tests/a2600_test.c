#include "s31/a2600.h"
extern "C" {
#include "core_alloc_tracker.h"
}
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

void *operator new(size_t size)
{
    void *memory = malloc(size);
    if (!memory) throw std::bad_alloc();
    return memory;
}
void *operator new[](size_t size) { return ::operator new(size); }
void *operator new(size_t size, const std::nothrow_t &) noexcept { return malloc(size); }
void *operator new[](size_t size, const std::nothrow_t &) noexcept { return malloc(size); }
void operator delete(void *memory) noexcept { free(memory); }
void operator delete[](void *memory) noexcept { free(memory); }
void operator delete(void *memory, const std::nothrow_t &) noexcept { free(memory); }
void operator delete[](void *memory, const std::nothrow_t &) noexcept { free(memory); }
void operator delete(void *memory, size_t) noexcept { free(memory); }
void operator delete[](void *memory, size_t) noexcept { free(memory); }

static unsigned frames, audio_calls;
static size_t nonzero_pixels;

extern "C" int s31_board_present_a2600(const uint16_t *pixels, uint16_t width, uint16_t height)
{
    assert(pixels && width == 320 && height > 0 && height <= 240);
    nonzero_pixels = 0;
    for (size_t i = 0; i < (size_t)width * height; ++i)
        if (pixels[i]) ++nonzero_pixels;
    ++frames;
    return 0;
}

extern "C" int s31_board_audio_write_a2600(const int16_t *samples, size_t bytes)
{
    assert(samples && bytes > 0 && bytes <= 1024u * 4u && bytes % 4u == 0);
    ++audio_calls;
    return 0;
}

int main(void)
{
    uint8_t rom[4096];
    memset(rom, 0xEA, sizeof(rom));
    /* 6507 最小测试程序：设置背景色 COLUBK($09)=$44、关闭 VBLANK($01) 并输出标准 VSYNC + 255 扫描线 */
    const uint8_t prog[] = {
        0xA9, 0x44, 0x85, 0x09, /* LDA #$44; STA COLUBK */
        0xA9, 0x00, 0x85, 0x01, /* LDA #$00; STA VBLANK */
        0xA9, 0x02, 0x85, 0x00, /* $F008: LDA #$02; STA VSYNC */
        0x85, 0x02, 0x85, 0x02, 0x85, 0x02, /* 3x STA WSYNC */
        0xA9, 0x00, 0x85, 0x00, /* LDA #$00; STA VSYNC */
        0xA2, 0xFF,             /* LDX #$FF */
        0x85, 0x02, 0xCA, 0xD0, 0xFB, /* $F018: STA WSYNC; DEX; BNE $F018 */
        0x4C, 0x08, 0xF0        /* JMP $F008 */
    };
    memcpy(rom, prog, sizeof(prog));
    rom[0x0FFC] = 0x00;
    rom[0x0FFD] = 0xF0;

    uint8_t mvc[2048] = { 'M', 'V', 'C', 0 };
    for (unsigned cycle = 0; cycle < 50; ++cycle) {
        size_t baseline = s31_test_allocations_outstanding();
        s31_a2600_t *core = s31_a2600_create();
        assert(core && !s31_a2600_create());
        assert(s31_a2600_load_rom(core, NULL, sizeof(rom)) == -1);
        assert(s31_a2600_load_rom(core, rom, 2047) == -1);
        assert(s31_a2600_load_rom(core, rom, 512u * 1024u + 1u) == -1);
        assert(s31_a2600_load_rom(core, mvc, sizeof(mvc)) == -1);
        assert(s31_a2600_load_rom(core, rom, sizeof(rom)) == 0);
        assert(s31_a2600_load_rom(core, rom, sizeof(rom)) == -1);
        assert(s31_a2600_frame_period_us(core) >= 16000u && s31_a2600_frame_period_us(core) <= 21000u);
        s31_a2600_set_input(core, S31_BUTTON_A | S31_BUTTON_UP);
        s31_a2600_run_frame(core);
        s31_a2600_run_frame(core);
        assert(s31_a2600_save_sram(core, "/tmp/s31-unused-a26.sav") == 0);
        assert(s31_a2600_load_sram(core, "/tmp/s31-unused-a26.sav") == -1);
        s31_a2600_destroy(core);
        assert(s31_test_allocations_outstanding() == baseline);
    }
    assert(frames == 100 && audio_calls == 100 && nonzero_pixels > 1000);
    s31_a2600_destroy(NULL);
    puts("A2600 lifecycle, video and audio tests passed");
    return 0;
}
