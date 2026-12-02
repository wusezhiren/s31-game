#include "s31/md.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "gwenesis.h"

static unsigned int frames;
static unsigned int audio_frames;
static uint16_t expected_color = 0xE000;
extern unsigned char button_state[];

int s31_board_present_md(const uint16_t *pixels, uint16_t width, uint16_t height)
{
    assert(pixels && (width == 256 || width == 320) && (height == 224 || height == 240));
    bool colored = false;
    for (size_t index = 0; index < (size_t)width * height; ++index)
        if (pixels[index] == expected_color) colored = true;
    assert(colored);
    ++frames;
    return 0;
}

int s31_board_audio_write_md(const int16_t *samples, size_t bytes)
{
    assert(samples && bytes == 3200);
    for (size_t index = 0; index < 800; ++index) assert(samples[index * 2] == samples[index * 2 + 1]);
    ++audio_frames;
    return 0;
}

static uint8_t *make_rom(void)
{
    uint8_t *rom = calloc(0x10000, 1);
    assert(rom);
    const uint8_t vectors[] = {0x00, 0xFF, 0xFE, 0x00, 0x00, 0x00, 0x02, 0x00};
    memcpy(rom, vectors, sizeof(vectors));
    memcpy(rom + 0x100, "SEGA MEGA DRIVE ", 16);
    memcpy(rom + 0x1B0, "RA", 2);
    rom[0x1F0] = 'U';
    /* 设置显示、背景调色板与 SRAM 字节，随后原地循环。 */
    const uint8_t program[] = {
        0x33, 0xFC, 0x81, 0x44, 0x00, 0xC0, 0x00, 0x04,
        0x23, 0xFC, 0xC0, 0x00, 0x00, 0x00, 0x00, 0xC0, 0x00, 0x04,
        0x33, 0xFC, 0x00, 0x0E, 0x00, 0xC0, 0x00, 0x00,
        0x13, 0xFC, 0x00, 0x5A, 0x00, 0x20, 0x00, 0x00,
        0x60, 0xFE
    };
    memcpy(rom + 0x200, program, sizeof(program));
    return rom;
}

static void check_memory(void)
{
    assert(FETCH32ROM(2) == 0xFE000000u);
    assert(FETCH16ROM(1) == 0xFFFEu);
    assert(FETCH8ROM(gwenesis_rom_alloc_size) == 0);
    assert(FETCH16ROM(gwenesis_rom_alloc_size) == 0);
    assert(FETCH32ROM(gwenesis_rom_alloc_size - 2u) == 0);
    assert(m68k_read_memory_8(0xA08000) == 0);
    WRITE32RAM(2, 0x12345678u);
    assert(FETCH32RAM(2) == 0x12345678u);
    WRITE32RAM(0xFFFF, 0x89ABCDEFu);
    assert(FETCH32RAM(0xFFFF) == 0x89ABCDEFu);
    m68k_write_memory_16(0x20FFFF, 0x1234);
    assert(m68k_read_memory_16(0x20FFFF) == 0x1234);
    m68k_write_memory_8(0xA130F1, 0);
    assert(!md_sram_enabled && m68k_read_memory_8(0x200000) == 0);
    m68k_write_memory_16(0xA130F0, 1);
    assert(md_sram_enabled && m68k_read_memory_8(0x200000) == 0x34);
    m68k_write_memory_8(0x200000, 0x5A);
}

int main(void)
{
    uint8_t *rom = make_rom();
    uint8_t invalid[1024] = {0};
    s31_md_destroy(NULL);
    s31_md_run_frame(NULL);
    s31_md_set_input(NULL, 0);
    assert(s31_md_load_rom(NULL, rom, 0x10000) == -1);
    assert(s31_md_load_sram(NULL, "missing") == -1);
    assert(s31_md_save_sram(NULL, "missing") == -1);
    s31_md_t *md = s31_md_create();
    assert(md && !s31_md_create());
    assert(s31_md_load_rom(md, NULL, 0x10000) == -1);
    assert(s31_md_load_rom(md, rom, 0) == -1);
    assert(s31_md_load_rom(md, rom, 511) == -1);
    assert(s31_md_load_rom(md, rom, 6u * 1024u * 1024u + 1u) == -1);
    assert(s31_md_load_rom(md, invalid, sizeof(invalid)) == -1);
    invalid[7] = 3;
    assert(s31_md_load_rom(md, invalid, sizeof(invalid)) == -1);
    invalid[6] = 4; invalid[7] = 0;
    assert(s31_md_load_rom(md, invalid, sizeof(invalid)) == -1);
    memset(invalid, 0, sizeof(invalid));
    invalid[1] = 3; invalid[8] = 0xAA; invalid[9] = 0xBB;
    assert(s31_md_load_rom(md, invalid, 512) == -1);
    assert(s31_md_load_rom(md, invalid, sizeof(invalid)) == -1);
    s31_md_run_frame(md);
    assert(!frames && !audio_frames);
    assert(s31_md_load_rom(md, rom, 0x10000) == 0);
    assert(s31_md_load_rom(md, rom, 0x10000) == -1);
    assert(md_sram_has_header && md_sram_enabled);
    s31_md_set_input(md, S31_BUTTON_UP | S31_BUTTON_A | S31_BUTTON_X | S31_BUTTON_START);
    s31_md_run_frame(md);
    assert(frames == 1 && audio_frames == 1);
    assert(button_state[0] == (uint8_t)~((1u << PAD_UP) | (1u << PAD_B) | (1u << PAD_A) | (1u << PAD_S)));
    assert(m68k_read_memory_8(0x200000) == 0x5A);
    assert(SHI_HIGHLIGHT(0x85) == 0x45);
    assert(SHI_SHADOW(0x85) == 0x05);
    check_memory();
    assert(s31_md_load_sram(md, NULL) == -1);
    assert(s31_md_save_sram(md, NULL) == -1);
    char save_path[] = "/tmp/s31-md-sram-XXXXXX";
    int descriptor = mkstemp(save_path);
    assert(descriptor >= 0);
    close(descriptor);
    assert(s31_md_load_sram(md, save_path) == -1);
    assert(s31_md_save_sram(md, save_path) == 0);
    FILE *file = fopen(save_path, "rb");
    assert(file && fgetc(file) == 0x5A);
    assert(fseek(file, 0, SEEK_END) == 0 && ftell(file) == 0x10000);
    assert(fclose(file) == 0);
    s31_md_destroy(md);
    assert(!ROM_DATA && !M68K_RAM && !ZRAM && !MD_SRAM && !YM2612Ready());

    /* 将同一 ROM 编码为带头的交错块，验证解包及重新创建后的存档恢复。 */
    uint8_t *smd = calloc(0x10000 + 512, 1);
    assert(smd);
    smd[1] = 3; smd[8] = 0xAA; smd[9] = 0xBB;
    for (size_t offset = 0; offset < 0x10000; offset += 0x4000) {
        for (size_t index = 0; index < 0x2000; ++index) {
            smd[512 + offset + index] = rom[offset + index * 2 + 1];
            smd[512 + offset + 0x2000 + index] = rom[offset + index * 2];
        }
    }
    md = s31_md_create();
    assert(md && s31_md_load_rom(md, smd, 0x10000 + 512) == 0);
    assert(s31_md_load_sram(md, save_path) == 0);
    assert(m68k_read_memory_8(0x200000) == 0x5A);
    s31_md_run_frame(md);
    assert(frames == 2 && audio_frames == 2);
    /* PAL 阴影高光模式下，低优先级背景应使用阴影亮度。 */
    m68k_write_memory_16(0xC00004, 0x814C);
    m68k_write_memory_16(0xC00004, 0x8C09);
    expected_color = (0xE000 >> 1) & 0x7BEF;
    s31_md_run_frame(md);
    assert(ym2612_index > 1000 && ym2612_index <= GWENESIS_AUDIO_MAX_SAMPLES);
    assert(sn76489_index > 1000 && sn76489_index <= GWENESIS_AUDIO_MAX_SAMPLES);
    s31_md_set_input(md, S31_BUTTON_DOWN | S31_BUTTON_RIGHT | S31_BUTTON_Y | S31_BUTTON_R);
    s31_md_run_frame(md);
    assert(button_state[0] == (uint8_t)~((1u << PAD_DOWN) | (1u << PAD_RIGHT) | (1u << PAD_A) | (1u << PAD_C)));
    ym2612_run(10000000);
    gwenesis_SN76489_run(10000000);
    assert(ym2612_index == GWENESIS_AUDIO_MAX_SAMPLES);
    assert(sn76489_index == GWENESIS_AUDIO_MAX_SAMPLES);
    s31_md_destroy(md);

    /* 无厂商标识的自制 ROM 可通过有效的复位向量加载。 */
    memset(rom + 0x100, 0, 16);
    memset(rom + 0x1B0, 0, 2);
    md = s31_md_create();
    assert(md && s31_md_load_rom(md, rom, 0x10000) == 0);
    assert(!md_sram_has_header && !md_sram_dirty);
    assert(remove(save_path) == 0);
    assert(s31_md_save_sram(md, save_path) == 0);
    assert(access(save_path, F_OK) != 0);
    m68k_write_memory_8(0x200000, 0xA5);
    assert(md_sram_dirty && md_sram_enabled);
    assert(s31_md_save_sram(md, save_path) == 0);
    assert(remove(save_path) == 0);
    s31_md_destroy(md);

    /* 六 MiB 卡带不应翻倍分配，较大 ROM 的 SRAM 默认关闭并可由锁存器启用。 */
    uint8_t *large = calloc(6u * 1024u * 1024u, 1);
    assert(large);
    memcpy(large, rom, 0x10000);
    memcpy(large + 0x1B0, "RA", 2);
    large[0x200000] = 0x9B;
    md = s31_md_create();
    assert(md && s31_md_load_rom(md, large, 6u * 1024u * 1024u) == 0);
    assert(gwenesis_rom_alloc_size == 6u * 1024u * 1024u);
    assert(md_sram_has_header && !md_sram_enabled);
    assert(m68k_read_memory_8(0x200000) == 0x9B);
    m68k_write_memory_16(0xA130F0, 1);
    assert(m68k_read_memory_8(0x200000) == 0);
    m68k_write_memory_16(0x200000, 0xBEEF);
    assert(m68k_read_memory_16(0x200000) == 0xBEEF);
    m68k_write_memory_8(0xA130F1, 0);
    assert(m68k_read_memory_8(0x200000) == 0x9B);
    assert(s31_md_save_sram(md, save_path) == 0);
    s31_md_destroy(md);

    /* 重新启动并加载存档后仍映射 ROM，关闭 SRAM 时写探针不得改变存档或脏标记。 */
    md = s31_md_create();
    assert(md && s31_md_load_rom(md, large, 6u * 1024u * 1024u) == 0);
    assert(s31_md_load_sram(md, save_path) == 0);
    assert(!md_sram_enabled && !md_sram_dirty);
    assert(m68k_read_memory_8(0x200000) == 0x9B);
    uint8_t saved_sram[0x10000];
    memcpy(saved_sram, MD_SRAM, sizeof(saved_sram));
    m68k_write_memory_8(0xA130F1, 0);
    m68k_write_memory_8(0x200000, 0xA5);
    assert(!md_sram_enabled && !md_sram_dirty);
    assert(memcmp(saved_sram, MD_SRAM, sizeof(saved_sram)) == 0);
    assert(m68k_read_memory_8(0x200000) == 0x9B);
    m68k_write_memory_16(0x200000, 0x1234);
    assert(!md_sram_enabled && !md_sram_dirty);
    assert(memcmp(saved_sram, MD_SRAM, sizeof(saved_sram)) == 0);
    assert(m68k_read_memory_8(0x200000) == 0x9B);
    m68k_write_memory_8(0xA130F1, 1);
    assert(md_sram_enabled && m68k_read_memory_16(0x200000) == 0xBEEF);
    m68k_write_memory_8(0x200000, 0x5A);
    assert(md_sram_dirty && m68k_read_memory_16(0x200000) == 0x5AEF);
    assert(remove(save_path) == 0);
    s31_md_destroy(md);
    free(large);
    free(smd); free(rom);
    return 0;
}
