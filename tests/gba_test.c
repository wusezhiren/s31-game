#include "s31/gba.h"
#include "core_alloc_tracker.h"

#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static unsigned video_frames;
static unsigned audio_calls;
static size_t audio_bytes_total;
static uint16_t last_frame[240 * 160];

int s31_board_present_gba(const uint16_t *pixels, uint16_t width, uint16_t height)
{
    assert(pixels && width == 240 && height == 160);
    memcpy(last_frame, pixels, sizeof(last_frame));
    ++video_frames;
    return 0;
}

int s31_board_audio_write_gba(const int16_t *samples, size_t bytes)
{
    assert(samples && (bytes % 4u) == 0u);
    ++audio_calls;
    audio_bytes_total += bytes;
    return 0;
}

static void write_u32(uint8_t *buf, size_t off, uint32_t val)
{
    buf[off + 0] = (uint8_t)(val & 0xffu);
    buf[off + 1] = (uint8_t)((val >> 8) & 0xffu);
    buf[off + 2] = (uint8_t)((val >> 16) & 0xffu);
    buf[off + 3] = (uint8_t)((val >> 24) & 0xffu);
}

static uint32_t arm_b(uint32_t cur_off, uint32_t target_off)
{
    int32_t diff = (int32_t)target_off - (int32_t)(cur_off + 8u);
    return 0xEA000000u | ((uint32_t)(diff >> 2) & 0x00FFFFFFu);
}

static uint32_t arm_mov_imm(unsigned rd, uint8_t imm8, unsigned rot4)
{
    return 0xE3A00000u | ((rot4 & 0xFu) << 8) | ((rd & 0xFu) << 12) | imm8;
}

static uint32_t arm_orr_imm(unsigned rd, unsigned rn, uint8_t imm8, unsigned rot4)
{
    return 0xE3800000u | ((rn & 0xFu) << 16) | ((rd & 0xFu) << 12) | ((rot4 & 0xFu) << 8) | imm8;
}

static uint32_t arm_strh_imm(unsigned rd, unsigned rn, uint8_t off)
{
    return 0xE1C000B0u | ((rn & 0xFu) << 16) | ((rd & 0xFu) << 12) |
           (((uint32_t)off & 0xF0u) << 4) | (off & 0x0Fu);
}

static uint32_t arm_strb_imm(unsigned rd, unsigned rn, uint16_t off)
{
    return 0xE5C00000u | ((rn & 0xFu) << 16) | ((rd & 0xFu) << 12) | (off & 0xFFFu);
}

static uint32_t arm_ldrh_off0(unsigned rd, unsigned rn)
{
    return 0xE1D000B0u | ((rn & 0xFu) << 16) | ((rd & 0xFu) << 12);
}

static uint32_t arm_ldr_pc(unsigned rd, uint32_t cur_off, uint32_t lit_off)
{
    uint32_t diff = lit_off - (cur_off + 8u);
    return 0xE59F0000u | ((rd & 0xFu) << 12) | (diff & 0xFFFu);
}

static void init_gba_header(uint8_t *rom, const char *title, const char *code)
{
    write_u32(rom, 0x00u, arm_b(0x00u, 0xC0u));
    memcpy(rom + 0xA0u, title, strlen(title) < 12u ? strlen(title) : 12u);
    memcpy(rom + 0xACu, code, 4u);
    memcpy(rom + 0xB0u, "01", 2u);
    rom[0xB2u] = 0x96u;
    uint8_t sum = 0u;
    for (size_t i = 0xA0u; i < 0xBDu; ++i) {
        sum = (uint8_t)(sum - rom[i]);
    }
    rom[0xBDu] = (uint8_t)(sum - 0x19u);
}

/* 构造测试 1/2 用小 ROM：开启 Mode 3 画多色像素、发声并写入 SRAM */
static uint8_t *build_basic_test_rom(size_t size)
{
    uint8_t *rom = (uint8_t *)calloc(1u, size);
    assert(rom);
    init_gba_header(rom, "S31TEST", "AS31");

    size_t pc = 0xC0u;
    /* r0 = 0x04000000, r1 = 0x06000000, r2 = 0x0E000000（常量池放在 0x160） */
    write_u32(rom, pc, arm_mov_imm(0, 0x04u, 4u)); pc += 4u; /* 0x04000000 */
    write_u32(rom, pc, arm_mov_imm(1, 0x06u, 4u)); pc += 4u; /* 0x06000000 */
    write_u32(rom, pc, arm_mov_imm(2, 0x0Eu, 4u)); pc += 4u; /* 0x0E000000 */

    /* REG_DISPCNT = 0x0403 */
    write_u32(rom, pc, arm_mov_imm(3, 0x04u, 12u)); pc += 4u; /* 0x0400 */
    write_u32(rom, pc, arm_orr_imm(3, 3, 0x03u, 0u)); pc += 4u;
    write_u32(rom, pc, arm_strh_imm(3, 0, 0x00u)); pc += 4u;

    /* 写入 4 个不同颜色的像素到 Mode 3 VRAM */
    write_u32(rom, pc, arm_mov_imm(3, 0x1Fu, 0u)); pc += 4u; /* 红 */
    write_u32(rom, pc, arm_strh_imm(3, 1, 0x00u)); pc += 4u;
    write_u32(rom, pc, arm_mov_imm(3, 0x3Eu, 14u)); pc += 4u; /* 0x03E0 = 0x3E << 4 (ror 28 = rot 14) 绿 */
    write_u32(rom, pc, arm_strh_imm(3, 1, 0x02u)); pc += 4u;
    write_u32(rom, pc, arm_mov_imm(3, 0x7Cu, 12u)); pc += 4u; /* 0x7C00 = 0x7C << 8 (ror 24 = rot 12) 蓝 */
    write_u32(rom, pc, arm_strh_imm(3, 1, 0x04u)); pc += 4u;
    write_u32(rom, pc, arm_orr_imm(3, 3, 0x1Fu, 0u)); pc += 4u; /* 紫 */
    write_u32(rom, pc, arm_strh_imm(3, 1, 0x06u)); pc += 4u;

    /* 开启 PSG 通道 1 产生音频：SOUNDCNT_X(0x84)=0x80, SOUNDCNT_L(0x80)=0xFF77, SOUNDCNT_H(0x82)=0x0002 */
    write_u32(rom, pc, arm_mov_imm(3, 0x80u, 0u)); pc += 4u;
    write_u32(rom, pc, arm_strh_imm(3, 0, 0x84u)); pc += 4u;
    write_u32(rom, pc, arm_mov_imm(3, 0xFFu, 12u)); pc += 4u;
    write_u32(rom, pc, arm_orr_imm(3, 3, 0x77u, 0u)); pc += 4u;
    write_u32(rom, pc, arm_strh_imm(3, 0, 0x80u)); pc += 4u;
    write_u32(rom, pc, arm_mov_imm(3, 0x02u, 0u)); pc += 4u;
    write_u32(rom, pc, arm_strh_imm(3, 0, 0x82u)); pc += 4u;
    /* SOUND1CNT_H(0x62)=0xF780, SOUND1CNT_X(0x64)=0x8400 */
    write_u32(rom, pc, arm_mov_imm(3, 0xF7u, 12u)); pc += 4u;
    write_u32(rom, pc, arm_orr_imm(3, 3, 0x80u, 0u)); pc += 4u;
    write_u32(rom, pc, arm_strh_imm(3, 0, 0x62u)); pc += 4u;
    write_u32(rom, pc, arm_mov_imm(3, 0x84u, 12u)); pc += 4u;
    write_u32(rom, pc, arm_strh_imm(3, 0, 0x64u)); pc += 4u;

    /* 写入特征字节到 SRAM 0x0E000000..0x0E000003 */
    write_u32(rom, pc, arm_mov_imm(3, 0x5Au, 0u)); pc += 4u;
    write_u32(rom, pc, arm_strb_imm(3, 2, 0u)); pc += 4u;
    write_u32(rom, pc, arm_mov_imm(3, 0xA5u, 0u)); pc += 4u;
    write_u32(rom, pc, arm_strb_imm(3, 2, 1u)); pc += 4u;
    write_u32(rom, pc, arm_mov_imm(3, 0x3Cu, 0u)); pc += 4u;
    write_u32(rom, pc, arm_strb_imm(3, 2, 2u)); pc += 4u;
    write_u32(rom, pc, arm_mov_imm(3, 0xC3u, 0u)); pc += 4u;
    write_u32(rom, pc, arm_strb_imm(3, 2, 3u)); pc += 4u;

    /* 死循环等待帧结束 */
    write_u32(rom, pc, arm_b((uint32_t)pc, (uint32_t)pc));
    return rom;
}

/* 构造测试 3 用分页 ROM：128 KiB，测试远跳跨页、第 6 页数据读、顺序穿过 16 KiB 页边界 */
static void build_paged_test_rom(const char *path)
{
    const size_t rom_size = 128u * 1024u;
    uint8_t *rom = (uint8_t *)calloc(1u, rom_size);
    assert(rom);
    init_gba_header(rom, "S31PAGED", "AP31");

    /* 第 0 页 (0xC0)：设 Mode 3，然后直接远跳转到第 2 页 0x8000 */
    size_t pc = 0xC0u;
    write_u32(rom, pc, arm_mov_imm(0, 0x04u, 4u)); pc += 4u;
    write_u32(rom, pc, arm_mov_imm(3, 0x04u, 12u)); pc += 4u;
    write_u32(rom, pc, arm_orr_imm(3, 3, 0x03u, 0u)); pc += 4u;
    write_u32(rom, pc, arm_strh_imm(3, 0, 0x00u)); pc += 4u;
    write_u32(rom, pc, arm_b((uint32_t)pc, 0x8000u));

    /* 第 2 页 (0x8000)：从第 6 页 (0x08018000) 读两色像素，然后 NOP 滑过 0xC000 页边界进入第 3 页 */
    pc = 0x8000u;
    const uint32_t lit_vram = 0x8040u;
    const uint32_t lit_data = 0x8044u;
    write_u32(rom, pc, arm_ldr_pc(1, (uint32_t)pc, lit_vram)); pc += 4u;
    write_u32(rom, pc, arm_ldr_pc(2, (uint32_t)pc, lit_data)); pc += 4u;
    write_u32(rom, pc, arm_ldrh_off0(3, 2)); pc += 4u;
    write_u32(rom, pc, arm_strh_imm(3, 1, 0x00u)); pc += 4u;
    write_u32(rom, pc, arm_b((uint32_t)pc, 0xBFF0u));
    write_u32(rom, lit_vram, 0x06000000u);
    write_u32(rom, lit_data, 0x08018000u);

    /* 在 0xBFF0 连续填充 MOV R4, R4 (NOP) 直到跨越 0xC000 边界到达 0xC008（第 3 页） */
    for (uint32_t off = 0xBFF0u; off < 0xC008u; off += 4u) {
        write_u32(rom, off, 0xE1A04004u);
    }
    pc = 0xC008u;
    const uint32_t lit_data2 = 0xC030u;
    write_u32(rom, pc, arm_ldr_pc(2, (uint32_t)pc, lit_data2)); pc += 4u;
    write_u32(rom, pc, arm_ldrh_off0(3, 2)); pc += 4u;
    write_u32(rom, pc, arm_strh_imm(3, 1, 0x02u)); pc += 4u;
    write_u32(rom, pc, arm_b((uint32_t)pc, (uint32_t)pc));
    write_u32(rom, lit_data2, 0x0801C002u);

    /* 第 6 页 (0x18000) 和第 7 页 (0x1C002) 存放颜色数据（RGB555 红 0x001F、绿 0x03E0） */
    rom[0x18000u] = 0x1Fu;
    rom[0x18001u] = 0x00u;
    rom[0x1C002u] = 0xE0u;
    rom[0x1C003u] = 0x03u;

    FILE *f = fopen(path, "wb");
    assert(f && fwrite(rom, 1u, rom_size, f) == rom_size && fclose(f) == 0);
    free(rom);
}

int main(void)
{
    size_t base_alloc = s31_test_allocations_outstanding();
    unsigned pid = (unsigned)getpid();

    /* 测试 1：直驻模式 + HLE BIOS 引导 + Mode 3 多色输出 + 音频采样 */
    uint8_t *basic_rom = build_basic_test_rom(12288u); /* 故意选非 2 的幂 12 KiB，验证自动对齐而非 32 MiB OOM */
    s31_gba_t *gba = s31_gba_create();
    assert(gba);
    assert(s31_gba_load_rom(gba, basic_rom, 12288u) == 0);
    free(basic_rom);

    video_frames = 0u;
    audio_calls = 0u;
    audio_bytes_total = 0u;
    s31_gba_set_input(gba, S31_BUTTON_A | S31_BUTTON_RIGHT);
    for (int i = 0; i < 10; ++i) {
        s31_gba_run_frame(gba);
    }
    assert(video_frames == 10u);
    assert(audio_calls > 0u && audio_bytes_total > 0u);
    /* 验证 RGB565 输出：红(0xF800)、绿(0x07C0/0x07E0)、蓝(0x001F)、紫(0xF81F) 均在首行且互不相同 */
    assert(last_frame[0] == 0xF800u);
    assert((last_frame[1] & 0x07E0u) == 0x07C0u);
    assert(last_frame[2] == 0x001Fu);
    assert(last_frame[3] == 0xF81Fu);

    /* 测试 2：SRAM 持久化保存与重新加载验证 */
    char sav_path[128];
    snprintf(sav_path, sizeof(sav_path), "/tmp/s31_gba_test_%u.sav", pid);
    assert(s31_gba_save_sram(gba, sav_path) == 0);
    s31_gba_destroy(gba);

    FILE *sf = fopen(sav_path, "rb");
    assert(sf);
    uint8_t sram_bytes[4] = {0};
    assert(fread(sram_bytes, 1u, 4u, sf) == 4u && fclose(sf) == 0);
    assert(sram_bytes[0] == 0x5Au && sram_bytes[1] == 0xA5u &&
           sram_bytes[2] == 0x3Cu && sram_bytes[3] == 0xC3u);

    /* 写入新特征并验证新实例能加载 .sav */
    uint8_t *empty_rom = (uint8_t *)calloc(1u, 4096u);
    assert(empty_rom);
    init_gba_header(empty_rom, "S31EMPTY", "AS32");
    write_u32(empty_rom, 0xC0u, arm_b(0xC0u, 0xC0u));
    gba = s31_gba_create();
    assert(gba && s31_gba_load_rom(gba, empty_rom, 4096u) == 0);
    assert(s31_gba_load_sram(gba, sav_path) == 0);
    s31_gba_destroy(gba);
    free(empty_rom);
    remove(sav_path);

    /* 测试 3：强制分页缓存模式跨 16 KiB 页跳转、数据读与顺序边界执行 */
    char paged_path[128];
    snprintf(paged_path, sizeof(paged_path), "/tmp/s31_gba_paged_%u.gba", pid);
    build_paged_test_rom(paged_path);
    gba = s31_gba_create();
    assert(gba);
    assert(s31_gba_load_file_with_cache(gba, paged_path, 64u * 1024u) == 0);
    video_frames = 0u;
    memset(last_frame, 0, sizeof(last_frame));
    for (int i = 0; i < 5; ++i) {
        s31_gba_run_frame(gba);
    }
    assert(video_frames == 5u);
    assert(last_frame[0] == 0xF800u);
    assert((last_frame[1] & 0x07E0u) == 0x07C0u);
    s31_gba_destroy(gba);

    /* 测试 4：20 次创建/分页加载/运行/销毁循环零内存泄漏 */
    for (int round = 0; round < 20; ++round) {
        s31_gba_t *loop_gba = s31_gba_create();
        assert(loop_gba);
        assert(s31_gba_load_file_with_cache(loop_gba, paged_path, 64u * 1024u) == 0);
        s31_gba_run_frame(loop_gba);
        s31_gba_destroy(loop_gba);
    }
    remove(paged_path);

    assert(s31_test_allocations_outstanding() == base_alloc);
    return 0;
}
