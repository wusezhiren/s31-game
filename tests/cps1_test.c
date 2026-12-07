#include "s31/cps1.h"
#include "cps1.h"
#include "cps_internal.h"
#include "core_alloc_tracker.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static uint16_t g_last_frame[S31_CPS1_WIDTH * S31_CPS1_HEIGHT];
static uint16_t g_last_w;
static uint16_t g_last_h;
static unsigned g_frame_count;

static int16_t g_last_audio[S31_CPS1_AUDIO_FRAMES * 2u];
static size_t g_last_audio_bytes;
static unsigned g_audio_count;

static int test_present_cb(const uint16_t *rgb565, uint16_t width, uint16_t height, void *ctx)
{
    (void)ctx;
    assert(rgb565 != NULL);
    assert((width == S31_CPS1_WIDTH && height == S31_CPS1_HEIGHT) ||
           (width == S31_CPS1_V_WIDTH && height == S31_CPS1_V_HEIGHT));
    memcpy(g_last_frame, rgb565, (size_t)width * height * sizeof(uint16_t));
    g_last_w = width;
    g_last_h = height;
    ++g_frame_count;
    return 0;
}

static int test_audio_cb(const int16_t *pcm_stereo, size_t bytes, void *ctx)
{
    (void)ctx;
    assert(pcm_stereo != NULL);
    assert(bytes == S31_CPS1_AUDIO_FRAMES * 2u * sizeof(int16_t));
    memcpy(g_last_audio, pcm_stereo, bytes);
    g_last_audio_bytes = bytes;
    ++g_audio_count;
    return 0;
}

/* M68K 机器码发射辅助（写入大端字到主机小端 uint16_t 数组） */
static void m68k_emit_w(uint16_t *rom, size_t *pc_words, uint16_t w)
{
    rom[(*pc_words)++] = w;
}

static void m68k_emit_l(uint16_t *rom, size_t *pc_words, uint32_t v)
{
    m68k_emit_w(rom, pc_words, (uint16_t)(v >> 16));
    m68k_emit_w(rom, pc_words, (uint16_t)(v & 0xffffu));
}

/* MOVE.W #imm16, (addr).l */
static void m68k_move_imm_w(uint16_t *rom, size_t *pc_words, uint16_t imm, uint32_t addr)
{
    m68k_emit_w(rom, pc_words, 0x33fcu);
    m68k_emit_w(rom, pc_words, imm);
    m68k_emit_l(rom, pc_words, addr);
}

/* MOVE.W (src).l, (dst).l */
static void m68k_move_abs_w(uint16_t *rom, size_t *pc_words, uint32_t src, uint32_t dst)
{
    m68k_emit_w(rom, pc_words, 0x33f9u);
    m68k_emit_l(rom, pc_words, src);
    m68k_emit_l(rom, pc_words, dst);
}

static uint16_t find_scroll1_code(const cps_hw_t *hw)
{
    const cps_mapper_t *mp = hw->mapper;
    for (int i = 0; i < mp->nranges; ++i) {
        if (mp->ranges[i].type & CPS_GFX_SCROLL1) {
            return (uint16_t)mp->ranges[i].start;
        }
    }
    return 0x4000u;
}

static uint32_t map_scroll1_gfx_offset(const cps_hw_t *hw, uint16_t code)
{
    const cps_mapper_t *mp = hw->mapper;
    for (int i = 0; i < mp->nranges; ++i) {
        const cps_range_t *r = &mp->ranges[i];
        if ((r->type & CPS_GFX_SCROLL1) && code >= r->start && code <= r->end) {
            uint32_t base = 0u;
            for (int b = 0; b < r->bank; ++b) base += mp->bank_size[b];
            return (base + (code & (mp->bank_size[r->bank] - 1u))) * 64u;
        }
    }
    return (uint32_t)code * 64u;
}

/* 构造合成 68000 主程序 + 已解码 4bpp GFX + Z80/YM2151 声音程序 */
static void build_synthetic_parts(int set_id, int variant,
                                  uint8_t **out_main, uint32_t *out_main_sz,
                                  uint8_t **out_gfx, uint32_t *out_gfx_sz,
                                  uint8_t **out_audio, uint32_t *out_audio_sz,
                                  uint8_t **out_oki, uint32_t *out_oki_sz)
{
    const cps_hw_t *hw = &cps_sets[set_id].hw[variant];
    const cps_cpsb_t *cpsb = hw->cpsb;
    const uint32_t main_sz = hw->region_size[CPS_R_MAIN];
    const uint32_t gfx_sz = hw->region_size[CPS_R_GFX];
    const uint32_t aud_sz = hw->region_size[CPS_R_AUDIO];
    const uint32_t oki_sz = hw->region_size[CPS_R_OKI];

    uint8_t *main_buf = (uint8_t *)calloc(1u, main_sz);
    uint8_t *gfx_buf = (uint8_t *)calloc(1u, gfx_sz);
    uint8_t *aud_buf = (uint8_t *)calloc(1u, aud_sz);
    uint8_t *oki_buf = (uint8_t *)calloc(1u, oki_sz ? oki_sz : 0x40000u);
    assert(main_buf && gfx_buf && aud_buf && oki_buf);

    /* 1. 填充有效 4bpp GFX Tile（Scroll1 编码 c0, c0+1, c0+2 与 Sprite 编码 0） */
    uint16_t s1_code = find_scroll1_code(hw);
    uint32_t s1_off = map_scroll1_gfx_offset(hw, s1_code);
    uint32_t *gfx_w = (uint32_t *)gfx_buf;
    for (uint32_t k = 0; k < 16u; ++k) {
        /* Scroll1 tile c0: pen 1; tile c0+1: pen 2; tile c0+2: pen 3 */
        gfx_w[s1_off / 4u + k] = 0x11111111u;
        gfx_w[(s1_off + 64u) / 4u + k] = 0x22222222u;
        gfx_w[(s1_off + 128u) / 4u + k] = 0x33333333u;
    }
    /* Sprite tile 0: pen 4（64 words = 16x16 像素） */
    for (uint32_t k = 0; k < 64u; ++k) {
        gfx_w[k] = 0x44444444u;
    }

    /* 2. 构造 M68K 复位向量与代码（从 0x0400 开始） */
    uint16_t *rom = (uint16_t *)main_buf;
    rom[0] = 0x00ffu; rom[1] = 0xfe00u; /* SSP */
    rom[2] = 0x0000u; rom[3] = 0x0400u; /* PC */
    /* Autovector 26 (VBlank IRQ2) -> 0x0500 (RTE) */
    rom[0x68 / 2] = 0x0000u;
    rom[0x6a / 2] = 0x0500u;
    rom[0x0500 / 2] = 0x4e73u; /* RTE */

    size_t pc = 0x0400u / 2u;
    /* 初始化 CPS-A 寄存器 */
    m68k_move_imm_w(rom, &pc, 0x9200u, 0x800100u); /* OBJ base */
    m68k_move_imm_w(rom, &pc, 0x9000u, 0x800102u); /* SCROLL1 base */
    m68k_move_imm_w(rom, &pc, 0x9040u, 0x800104u); /* SCROLL2 base */
    m68k_move_imm_w(rom, &pc, 0x9080u, 0x800106u); /* SCROLL3 base */
    m68k_move_imm_w(rom, &pc, 0x9100u, 0x800108u); /* OTHER base */
    m68k_move_imm_w(rom, &pc, 0x0000u, 0x80010cu); /* SCROLL1 X */
    m68k_move_imm_w(rom, &pc, 0x0000u, 0x80010eu); /* SCROLL1 Y */
    m68k_move_imm_w(rom, &pc, 0x000eu, 0x800122u); /* VIDEOCONTROL */

    /* 初始化 CPS-B：使能全部 6 页调色板，仅开启 Scroll1 + Sprites */
    if (cpsb->palette_control >= 0) {
        m68k_move_imm_w(rom, &pc, 0x003fu, 0x800140u + (uint32_t)cpsb->palette_control);
    }
    if (cpsb->layer_control >= 0) {
        uint16_t lc = (uint16_t)((0u << 6) | (1u << 8) | (2u << 10) | (3u << 12) | cpsb->layer_enable[0]);
        m68k_move_imm_w(rom, &pc, lc, 0x800140u + (uint32_t)cpsb->layer_control);
    }

    /* 在 GFXRAM 0x90c000 写入 12-bit RGB+Brightness 调色板 */
    /* Page 0 (Sprites @ 0x90c000): pen 4 = 白 (0xffff) */
    m68k_move_imm_w(rom, &pc, 0xffffu, 0x90c008u);
    /* Page 1 (Scroll1 @ 0x90c400): pen 1 = 纯红(0xff00), pen 2 = 纯绿(0xf0f0), pen 3 = 纯蓝(0xf00f) */
    m68k_move_imm_w(rom, &pc, 0xff00u, 0x90c402u);
    m68k_move_imm_w(rom, &pc, 0xf0f0u, 0x90c404u);
    m68k_move_imm_w(rom, &pc, 0xf00fu, 0x90c406u);
    /* Page 5 Background colour 0xbff (@ 0x90cbfe): 深蓝灰 0x8124 */
    m68k_move_imm_w(rom, &pc, 0x8124u, 0x90cbfeu);

    /* 写入 PALETTE_BASE = 0x90c0 立即生成 RGB565 查找表 */
    m68k_move_imm_w(rom, &pc, 0x90c0u, 0x80010au);

    /* 在 Scroll1 可见区域 (row 4 -> y=32, col 10/12/14 -> x=80/96/112) 放置红/绿/蓝 3 个瓦片 */
    /* Scroll1 VRAM 偏移: (col * 64 + row) * 4 */
    const uint32_t base_s1 = 0x900000u;
    const uint32_t row = 4u;
    m68k_move_imm_w(rom, &pc, s1_code, base_s1 + (10u * 64u + row) * 4u);
    m68k_move_imm_w(rom, &pc, 0x0000u, base_s1 + (10u * 64u + row) * 4u + 2u);
    m68k_move_imm_w(rom, &pc, (uint16_t)(s1_code + 1u), base_s1 + (12u * 64u + row) * 4u);
    m68k_move_imm_w(rom, &pc, 0x0000u, base_s1 + (12u * 64u + row) * 4u + 2u);
    m68k_move_imm_w(rom, &pc, (uint16_t)(s1_code + 2u), base_s1 + (14u * 64u + row) * 4u);
    m68k_move_imm_w(rom, &pc, 0x0000u, base_s1 + (14u * 64u + row) * 4u + 2u);

    /* 在 OBJ RAM (0x920000) 写入 1 个白块精灵（X=160, Y=64）以及结束哨兵 0xff00 */
    m68k_move_imm_w(rom, &pc, 160u, 0x920000u);
    m68k_move_imm_w(rom, &pc, 64u, 0x920002u);
    m68k_move_imm_w(rom, &pc, 0x0000u, 0x920004u);
    m68k_move_imm_w(rom, &pc, 0x0000u, 0x920006u);
    m68k_move_imm_w(rom, &pc, 0xff00u, 0x92000eu);

    /* 发送一次声音命令锁存 */
    m68k_move_imm_w(rom, &pc, 0x0001u, 0x800180u);

    /* 主循环：持续把 0x800000 (IN1), 0x800018 (IN0), in2_addr 镜像到 Work RAM 0xff0000.. */
    size_t loop_pc_bytes = pc * 2u;
    m68k_move_abs_w(rom, &pc, 0x800000u, 0xff0000u);
    m68k_move_abs_w(rom, &pc, 0x800018u, 0xff0002u);
    if (hw->in2_addr) {
        m68k_move_abs_w(rom, &pc, 0x800140u + (uint32_t)hw->in2_addr, 0xff0004u);
    }
    /* BRA.S loop_pc_bytes (当前指令 PC+2 到目标偏移) */
    int16_t disp = (int16_t)((int32_t)loop_pc_bytes - (int32_t)(pc * 2u + 2u));
    m68k_emit_w(rom, &pc, (uint16_t)(0x6000u | ((uint16_t)disp & 0x00ffu)));

    /* 3. 构造极简 Z80 音频程序（配置 YM2151 CH0 发声） */
    size_t zp = 0u;
    /* ld hl, 0xf000 */
    aud_buf[zp++] = 0x21u; aud_buf[zp++] = 0x00u; aud_buf[zp++] = 0xf0u;
    static const uint8_t ym_seq[] = {
        0x20u, 0xc7u, /* RL/FB/CON: L+R + Alg 7 */
        0x28u, 0x4au, /* KC */
        0x40u, 0x01u, 0x48u, 0x01u, 0x50u, 0x01u, 0x58u, 0x01u, /* DT1/MUL */
        0x60u, 0x00u, 0x68u, 0x00u, 0x70u, 0x00u, 0x78u, 0x00u, /* TL = 0 (最大音量) */
        0x80u, 0x1fu, 0x88u, 0x1fu, 0x90u, 0x1fu, 0x98u, 0x1fu, /* KS/AR = 31 */
        0x08u, 0x78u  /* Key-On 4 operators on CH0 */
    };
    for (size_t i = 0; i + 1u < sizeof(ym_seq); i += 2u) {
        aud_buf[zp++] = 0x2eu; aud_buf[zp++] = 0x00u; /* ld l, 0x00 */
        aud_buf[zp++] = 0x36u; aud_buf[zp++] = ym_seq[i];
        aud_buf[zp++] = 0x2cu;                        /* inc l (0xf001) */
        aud_buf[zp++] = 0x36u; aud_buf[zp++] = ym_seq[i + 1u];
    }
    aud_buf[zp++] = 0x18u; aud_buf[zp++] = 0xfeu;     /* jr -2 */

    *out_main = main_buf;
    *out_main_sz = main_sz;
    *out_gfx = gfx_buf;
    *out_gfx_sz = gfx_sz;
    *out_audio = aud_buf;
    *out_audio_sz = aud_sz;
    *out_oki = oki_buf;
    *out_oki_sz = oki_sz ? oki_sz : 0x40000u;
}

static uint16_t rgb565_from_12bit(uint16_t p12)
{
    uint32_t b = (p12 >> 12) & 15u;
    uint32_t bright = 0x0fu + (b << 1);
    uint32_t r5 = (((((p12 >> 8) & 15u) * 0x11u * bright) / 0x2du) >> 3) & 31u;
    uint32_t g6 = (((((p12 >> 4) & 15u) * 0x11u * bright) / 0x2du) >> 2) & 63u;
    uint32_t b5 = ((((p12 & 15u) * 0x11u * bright) / 0x2du) >> 3) & 31u;
    return (uint16_t)((r5 << 11) | (g6 << 5) | b5);
}

static void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)(v >> 8);
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void write_cps1_cd_zip(const char *path, int set_id, int variant)
{
    const cps_set_info_t *info = &cps_sets[set_id];
    const cps_files_t want = cps_variant_files((cps_set_id_t)set_id, variant);
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    uint16_t count = 0u;
    for (int i = 0; i < info->nfiles; ++i) {
        if (!((want >> i) & 1u)) continue;
        const cps_romfile_t *rf = &info->files[i];
        size_t nlen = strlen(rf->name);
        uint8_t cdh[46] = {0};
        put_le32(cdh + 0, 0x02014b50u);
        put_le16(cdh + 4, 20u);
        put_le16(cdh + 6, 20u);
        put_le32(cdh + 16, rf->crc);
        put_le32(cdh + 20, rf->size);
        put_le32(cdh + 24, rf->size);
        put_le16(cdh + 28, (uint16_t)nlen);
        put_le32(cdh + 42, 0u);
        assert(fwrite(cdh, 1u, sizeof(cdh), f) == sizeof(cdh));
        assert(fwrite(rf->name, 1u, nlen, f) == nlen);
        ++count;
    }
    uint32_t cd_sz = (uint32_t)ftell(f);
    uint8_t eocd[22] = {0};
    put_le32(eocd + 0, 0x06054b50u);
    put_le16(eocd + 8, count);
    put_le16(eocd + 10, count);
    put_le32(eocd + 12, cd_sz);
    put_le32(eocd + 16, 0u);
    assert(fwrite(eocd, 1u, sizeof(eocd), f) == sizeof(eocd));
    assert(fclose(f) == 0);
}

static void test_horizontal_ffight_video_audio_input(void)
{
    uint8_t *main_buf = NULL, *gfx_buf = NULL, *aud_buf = NULL, *oki_buf = NULL;
    uint32_t main_sz = 0, gfx_sz = 0, aud_sz = 0, oki_sz = 0;
    build_synthetic_parts(CPS_SET_FFIGHT, 0,
                          &main_buf, &main_sz, &gfx_buf, &gfx_sz,
                          &aud_buf, &aud_sz, &oki_buf, &oki_sz);

    const uint8_t *parts[S31_CPS1_PARTS_COUNT] = {main_buf, gfx_buf, aud_buf, oki_buf, NULL, NULL};
    const uint32_t sizes[S31_CPS1_PARTS_COUNT] = {main_sz, gfx_sz, aud_sz, oki_sz, 0u, 0u};

    const s31_cps1_callbacks_t cb = {test_present_cb, test_audio_cb, NULL};
    s31_cps1_t *cps1 = s31_cps1_create(&cb);
    assert(cps1 != NULL);
    /* 验证单实例互斥防护 */
    assert(s31_cps1_create(&cb) == NULL);

    assert(s31_cps1_load_parts(cps1, CPS_SET_FFIGHT, 0, parts, sizes) == 0);
    assert(!s31_cps1_is_vertical(cps1));
    uint16_t vw = 0, vh = 0;
    s31_cps1_video_dimensions(cps1, &vw, &vh);
    assert(vw == 384u && vh == 224u);

    g_frame_count = 0u;
    g_audio_count = 0u;
    s31_cps1_set_buttons(cps1, S31_BUTTON_RIGHT | S31_BUTTON_A | S31_BUTTON_SELECT | S31_BUTTON_START);
    for (int f = 0; f < 4; ++f) {
        assert(s31_cps1_step_frame(cps1) == 0);
    }
    assert(g_frame_count == 4u && g_audio_count == 4u);
    assert(g_last_w == 384u && g_last_h == 224u);
    assert(g_last_audio_bytes == S31_CPS1_AUDIO_FRAMES * 2u * sizeof(int16_t));

    /* 验证原生 RGB565 红、绿、蓝与白块精灵渲染精确命中 */
    const uint16_t exp_red = rgb565_from_12bit(0xff00u);
    const uint16_t exp_green = rgb565_from_12bit(0xf0f0u);
    const uint16_t exp_blue = rgb565_from_12bit(0xf00fu);
    const uint16_t exp_white = rgb565_from_12bit(0xffffu);
    bool seen_red = false, seen_green = false, seen_blue = false, seen_white = false;
    for (size_t i = 0; i < 384u * 224u; ++i) {
        uint16_t px = g_last_frame[i];
        if (px == exp_red) seen_red = true;
        if (px == exp_green) seen_green = true;
        if (px == exp_blue) seen_blue = true;
        if (px == exp_white) seen_white = true;
    }
    assert(seen_red && seen_green && seen_blue && seen_white);

    /* 验证 YM2151 产生了非静音 48 kHz 立体声音频波形 */
    bool nonzero_audio = false;
    for (size_t i = 0; i < S31_CPS1_AUDIO_FRAMES * 2u; ++i) {
        if (g_last_audio[i] != 0) {
            nonzero_audio = true;
            break;
        }
    }
    assert(nonzero_audio);

    /* 验证输入映射到 Work RAM 镜像（有效低电平） */
    uint16_t in1 = cps_m.ram[0];
    uint16_t in0 = cps_m.ram[1];
    assert((in1 & CPS_IN_RIGHT) == 0);
    assert((in1 & CPS_IN_B1) == 0);
    assert((in1 & CPS_IN_LEFT) != 0);
    assert((in0 & 0x0100u) == 0); /* Coin 1 -> bit 0 of high byte */
    assert((in0 & 0x1000u) == 0); /* Start 1 -> bit 4 of high byte */

    s31_cps1_destroy(cps1);
    free(main_buf);
    free(gfx_buf);
    free(aud_buf);
    free(oki_buf);
}

static void test_six_button_sf2(void)
{
    uint8_t *main_buf = NULL, *gfx_buf = NULL, *aud_buf = NULL, *oki_buf = NULL;
    uint32_t main_sz = 0, gfx_sz = 0, aud_sz = 0, oki_sz = 0;
    build_synthetic_parts(CPS_SET_SF2, 0,
                          &main_buf, &main_sz, &gfx_buf, &gfx_sz,
                          &aud_buf, &aud_sz, &oki_buf, &oki_sz);

    const uint8_t *parts[S31_CPS1_PARTS_COUNT] = {main_buf, gfx_buf, aud_buf, oki_buf, NULL, NULL};
    const uint32_t sizes[S31_CPS1_PARTS_COUNT] = {main_sz, gfx_sz, aud_sz, oki_sz, 0u, 0u};

    const s31_cps1_callbacks_t cb = {test_present_cb, test_audio_cb, NULL};
    s31_cps1_t *cps1 = s31_cps1_create(&cb);
    assert(cps1 != NULL);
    assert(s31_cps1_load_parts(cps1, CPS_SET_SF2, 0, parts, sizes) == 0);
    s31_cps1_set_buttons(cps1, S31_BUTTON_Y | S31_BUTTON_R);
    assert(s31_cps1_step_frame(cps1) == 0);
    /* in2_addr 扩展口低位 bit 0=X4 (Y), bit 1=X5 (L), bit 2=X6 (R)（有效低电平） */
    uint8_t extra = (uint8_t)(cps_m.ram[2] & 0xffu);
    assert((extra & 0x01u) == 0u); /* Y */
    assert((extra & 0x02u) != 0u); /* L 未按 */
    assert((extra & 0x04u) == 0u); /* R */

    s31_cps1_destroy(cps1);
    free(main_buf);
    free(gfx_buf);
    free(aud_buf);
    free(oki_buf);
}

static void test_vertical_1941(void)
{
    uint8_t *main_buf = NULL, *gfx_buf = NULL, *aud_buf = NULL, *oki_buf = NULL;
    uint32_t main_sz = 0, gfx_sz = 0, aud_sz = 0, oki_sz = 0;
    build_synthetic_parts(CPS_SET_G1941, 0,
                          &main_buf, &main_sz, &gfx_buf, &gfx_sz,
                          &aud_buf, &aud_sz, &oki_buf, &oki_sz);

    const uint8_t *parts[S31_CPS1_PARTS_COUNT] = {main_buf, gfx_buf, aud_buf, oki_buf, NULL, NULL};
    const uint32_t sizes[S31_CPS1_PARTS_COUNT] = {main_sz, gfx_sz, aud_sz, oki_sz, 0u, 0u};

    const s31_cps1_callbacks_t cb = {test_present_cb, test_audio_cb, NULL};
    s31_cps1_t *cps1 = s31_cps1_create(&cb);
    assert(cps1 != NULL);
    assert(s31_cps1_load_parts(cps1, CPS_SET_G1941, 0, parts, sizes) == 0);
    assert(s31_cps1_is_vertical(cps1));
    uint16_t vw = 0, vh = 0;
    s31_cps1_video_dimensions(cps1, &vw, &vh);
    assert(vw == 224u && vh == 384u);

    assert(s31_cps1_step_frame(cps1) == 0);
    assert(g_last_w == 224u && g_last_h == 384u);
    const uint16_t exp_red = rgb565_from_12bit(0xff00u);
    bool seen_red = false;
    for (size_t i = 0; i < 224u * 384u; ++i) {
        if (g_last_frame[i] == exp_red) {
            seen_red = true;
            break;
        }
    }
    assert(seen_red);

    s31_cps1_destroy(cps1);
    free(main_buf);
    free(gfx_buf);
    free(aud_buf);
    free(oki_buf);
}

static void test_eeprom_backup_and_probe(void)
{
    /* 1. 测试 EEPROM (CPS_SET_PANG3 128 字节) */
    const cps_hw_t *hw = &cps_sets[CPS_SET_PANG3].hw[0];
    uint8_t *m_buf = (uint8_t *)calloc(1u, hw->region_size[CPS_R_MAIN]);
    uint8_t *g_buf = (uint8_t *)calloc(1u, hw->region_size[CPS_R_GFX]);
    uint8_t *a_buf = (uint8_t *)calloc(1u, hw->region_size[CPS_R_AUDIO]);
    uint8_t *o_buf = (uint8_t *)calloc(1u, hw->region_size[CPS_R_OKI]);
    assert(m_buf && g_buf && a_buf && o_buf);
    uint16_t *w = (uint16_t *)m_buf;
    w[0] = 0x00ffu; w[1] = 0xfe00u;
    w[2] = 0x0000u; w[3] = 0x0400u;
    w[0x0400 / 2] = 0x60feu; /* BRA.S . */

    const uint8_t *parts[S31_CPS1_PARTS_COUNT] = {m_buf, g_buf, a_buf, o_buf, NULL, NULL};
    const uint32_t sizes[S31_CPS1_PARTS_COUNT] = {
        hw->region_size[CPS_R_MAIN], hw->region_size[CPS_R_GFX],
        hw->region_size[CPS_R_AUDIO], hw->region_size[CPS_R_OKI], 0u, 0u
    };

    const s31_cps1_callbacks_t cb = {test_present_cb, test_audio_cb, NULL};
    s31_cps1_t *cps1 = s31_cps1_create(&cb);
    assert(cps1 != NULL);
    assert(s31_cps1_load_parts(cps1, CPS_SET_PANG3, 0, parts, sizes) == 0);
    assert(s31_cps1_backup_size(cps1) == CPS_EEPROM_BYTES);

    uint8_t pattern[CPS_EEPROM_BYTES];
    uint8_t readback[CPS_EEPROM_BYTES];
    for (size_t i = 0; i < sizeof(pattern); ++i) pattern[i] = (uint8_t)((i * 37u) ^ 0x5au);
    assert(s31_cps1_load_backup(cps1, pattern, sizeof(pattern)) == 0);
    assert(!s31_cps1_backup_dirty(cps1));
    assert(s31_cps1_save_backup(cps1, readback, sizeof(readback)) == sizeof(readback));
    assert(memcmp(pattern, readback, sizeof(pattern)) == 0);
    s31_cps1_destroy(cps1);

    free(m_buf);
    free(g_buf);
    free(a_buf);
    free(o_buf);

    /* 2. 测试单 ZIP Central Directory 探测与容错 */
    char dir[] = "/tmp/s31-cps1-probe-XXXXXX";
    assert(mkdtemp(dir));
    char zip_ok[256], zip_bad[256];
    snprintf(zip_ok, sizeof(zip_ok), "%s/ffight.zip", dir);
    snprintf(zip_bad, sizeof(zip_bad), "%s/corrupt.zip", dir);
    write_cps1_cd_zip(zip_ok, CPS_SET_FFIGHT, 0);
    FILE *bf = fopen(zip_bad, "wb");
    assert(bf && fwrite("NOT_A_ZIP", 1, 9, bf) == 9 && fclose(bf) == 0);

    int set = -1, var = -1;
    assert(s31_cps1_probe_zip(zip_ok, &set, &var));
    assert(set == CPS_SET_FFIGHT && var == 0);
    assert(!s31_cps1_probe_zip(zip_bad, NULL, NULL));
    assert(!s31_cps1_probe_zip("/nonexistent/missing.zip", NULL, NULL));

    cps1 = s31_cps1_create(&cb);
    assert(cps1 && s31_cps1_load_zip(cps1, zip_bad) != 0);
    s31_cps1_destroy(cps1);

    assert(remove(zip_ok) == 0 && remove(zip_bad) == 0 && rmdir(dir) == 0);
}

static void test_zero_leak_lifecycle(void)
{
    uint8_t *m_buf = NULL, *g_buf = NULL, *a_buf = NULL, *o_buf = NULL;
    uint32_t m_sz = 0, g_sz = 0, a_sz = 0, o_sz = 0;
    build_synthetic_parts(CPS_SET_FFIGHT, 0, &m_buf, &m_sz, &g_buf, &g_sz, &a_buf, &a_sz, &o_buf, &o_sz);
    const uint8_t *parts[S31_CPS1_PARTS_COUNT] = {m_buf, g_buf, a_buf, o_buf, NULL, NULL};
    const uint32_t sizes[S31_CPS1_PARTS_COUNT] = {m_sz, g_sz, a_sz, o_sz, 0u, 0u};
    const s31_cps1_callbacks_t cb = {test_present_cb, test_audio_cb, NULL};

    /* 第 1 轮热身一次 */
    s31_cps1_t *warm = s31_cps1_create(&cb);
    assert(warm && s31_cps1_load_parts(warm, CPS_SET_FFIGHT, 0, parts, sizes) == 0);
    assert(s31_cps1_step_frame(warm) == 0);
    s31_cps1_destroy(warm);

    size_t base_allocs = s31_test_allocations_outstanding();
    for (int iter = 0; iter < 3; ++iter) {
        s31_cps1_t *c = s31_cps1_create(&cb);
        assert(c && s31_cps1_load_parts(c, CPS_SET_FFIGHT, 0, parts, sizes) == 0);
        assert(s31_cps1_step_frame(c) == 0);
        s31_cps1_destroy(c);
        assert(s31_test_allocations_outstanding() == base_allocs);
    }

    /* 验证 OOM 注入下优雅失败且无内存泄漏 */
    s31_test_allocations_fail_after(3);
    s31_cps1_t *oom_c = s31_cps1_create(&cb);
    if (oom_c) {
        assert(s31_cps1_load_parts(oom_c, CPS_SET_FFIGHT, 0, parts, sizes) != 0);
        s31_cps1_destroy(oom_c);
    }
    s31_test_allocations_fail_after(-1);
    assert(s31_test_allocations_outstanding() == base_allocs);

    free(m_buf);
    free(g_buf);
    free(a_buf);
    free(o_buf);
}

int main(void)
{
    test_horizontal_ffight_video_audio_input();
    test_six_button_sf2();
    test_vertical_1941();
    test_eeprom_backup_and_probe();
    test_zero_leak_lifecycle();
    return 0;
}
