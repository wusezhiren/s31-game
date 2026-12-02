#include "s31/lynx.h"
extern "C" {
#include "core_alloc_tracker.h"
}
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <unistd.h>
#include "../third_party/handy/system.h"

// 测试中让 C++ 分配也经过同一跟踪器，覆盖核心对象与数组释放。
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
extern "C" int s31_board_present_lynx(const uint16_t *pixels, uint16_t width, uint16_t height)
{ assert(pixels && width == 160 && height == 102); ++frames; return 0; }
extern "C" int s31_board_audio_write_lynx(const int16_t *samples, size_t bytes)
{ assert(samples && bytes > 0 && bytes <= 8192 * sizeof(int16_t) && bytes % 4 == 0); ++audio_calls; return 0; }

int main(void)
{
    assert(handy_crc32_le(0, (const uint8_t *)"123456789", 9) == 0xCBF43926u);
    uint8_t rom[128] = {0};
    rom[0] = 0x80; rom[1] = 8;
    rom[2] = 0x00; rom[3] = 0x02; rom[4] = sizeof(rom);
    memcpy(rom + 6, "BS93", 4);
    // 自制 65C02 程序：设置行与帧定时器，再进入无限循环。
    const uint8_t program[] = {
        0xA9, 158, 0x8D, 0x00, 0xFD, 0xA9, 0x18, 0x8D, 0x01, 0xFD,
        0xA9, 101, 0x8D, 0x08, 0xFD, 0xA9, 0x1F, 0x8D, 0x09, 0xFD,
        0x80, 0xFE,
    };
    memcpy(rom + 10, program, sizeof(program));
    for (unsigned cycle = 0; cycle < 100; ++cycle) {
        size_t baseline = s31_test_allocations_outstanding();
        s31_lynx_t *core = s31_lynx_create(); assert(core);
        assert(!s31_lynx_create());
        assert(s31_lynx_load_rom(core, NULL, sizeof(rom)) == -1);
        assert(s31_lynx_load_rom(core, rom, 63) == -1);
        assert(s31_lynx_load_rom(core, rom, 4u * 1024u * 1024u + 1) == -1);
        assert(s31_lynx_load_rom(core, rom, sizeof(rom)) == 0);
        assert(s31_lynx_load_rom(core, rom, sizeof(rom)) == -1);
        s31_lynx_set_input(core, S31_BUTTON_A | S31_BUTTON_UP);
        s31_lynx_run_frame(core);
        s31_lynx_run_frame(core);
        assert(gAudioBufferPointer > 0 && gAudioEnabled);
        assert(s31_lynx_save_sram(core, "/tmp/s31-unused-lynx.sav") == 0);
        s31_lynx_destroy(core);
        assert(!gPrimaryFrameBuffer && !gAudioBuffer && !gAudioBufferPointer && !gAudioEnabled);
        assert(s31_test_allocations_outstanding() == baseline);
    }
    assert(frames == 200 && audio_calls >= 100 && audio_calls <= 200);
    // 同一幅非对称测试图验证左右旋转和紧致行跨度。
    uint16_t *pixels = (uint16_t *)calloc(160 * 160, sizeof(uint16_t));
    uint16_t *horizontal = (uint16_t *)malloc(160 * 102 * sizeof(uint16_t));
    assert(pixels && horizontal);
    {
        CSystem system(rom, sizeof(rom), MIKIE_PIXEL_FORMAT_16BPP_565, 48000);
        gPrimaryFrameBuffer = (uint8_t *)pixels;
        for (unsigned index = 0; index < 16; ++index) {
            system.Poke_CPU(0xFDA0 + index, index);
            system.Poke_CPU(0xFDB0 + index, index | (index << 4));
        }
        system.Poke_CPU(0xFD94, 0);
        system.Poke_CPU(0xFD95, 0x40);
        for (unsigned index = 0; index < 80 * 102; ++index)
            system.GetRamPointer()[0x4000 + index] = (uint8_t)(index * 7 + index / 80);
        for (unsigned frame = 0; frame < 4; ++frame) system.UpdateFrame(true);
        memcpy(horizontal, pixels, 160 * 102 * sizeof(uint16_t));
        assert(horizontal[3] != horizontal[0]);
        for (unsigned rotation = MIKIE_ROTATE_L; rotation <= MIKIE_ROTATE_R; ++rotation) {
            memset(pixels, 0, 160 * 160 * sizeof(uint16_t));
            system.mMikie->SetRotation((UBYTE)rotation);
            for (unsigned frame = 0; frame < 4; ++frame) system.UpdateFrame(true);
            for (unsigned row = 0; row < 102; ++row)
                for (unsigned column = 0; column < 160; ++column) {
                    unsigned offset = rotation == MIKIE_ROTATE_L ? (159 - column) * 102 + row : column * 102 + 101 - row;
                    if (pixels[offset] != horizontal[row * 160 + column])
                        fprintf(stderr, "Lynx rotation mismatch: rotation=%u x=%u y=%u actual=%04x expected=%04x\n",
                                rotation, column, row, pixels[offset], horizontal[row * 160 + column]);
                    assert(pixels[offset] == horizontal[row * 160 + column]);
                }
        }
    }
    free(horizontal); free(pixels); gPrimaryFrameBuffer = NULL;
    char path[128]; snprintf(path, sizeof(path), "/tmp/s31-lynx-%ld.sav", (long)getpid());
    // 独立验证全部 EEPROM 容量，尤其是超过旧 1024 字节上限的存档。
    for (unsigned type = 1; type <= 5; ++type) {
        CEEPROM eeprom((UBYTE)type);
        eeprom.Save();
        assert(eeprom.GetFilename()[0] == '\0');
        eeprom.SetFilename(path);
        memset(eeprom.Data(), 0x5A, eeprom.Size());
        eeprom.Save();
        memset(eeprom.Data(), 0, eeprom.Size());
        eeprom.Load();
        for (int index = 0; index < eeprom.Size(); ++index) assert(eeprom.Data()[index] == 0x5A);
    }
    uint8_t *cart = (uint8_t *)calloc(65536 + 64, 1); assert(cart);
    memcpy(cart, "LYNX", 4); cart[5] = 1; cart[60] = 5;
    s31_lynx_t *core = s31_lynx_create(); assert(core);
    assert(s31_lynx_load_rom(core, cart, 65536 + 64) == 0);
    assert(s31_lynx_load_sram(core, path) == 0);
    assert(s31_lynx_save_sram(core, path) == 0);
    s31_lynx_destroy(core); free(cart); unlink(path);
    s31_lynx_destroy(NULL);
    puts("Lynx lifecycle, CRC32, audio and EEPROM tests passed");
    return 0;
}
