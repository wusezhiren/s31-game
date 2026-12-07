#include "s31/arcade.h"
#include "s31/save_path.h"
#include "core_alloc_tracker.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static unsigned g_frames;
static unsigned g_audio_calls;
static uint16_t g_last_frame[224u * 288u];
static int16_t g_last_audio[800u * 2u];
static size_t g_last_audio_bytes;

int s31_board_present_arcade(const uint16_t *pixels, uint16_t width, uint16_t height)
{
    assert(pixels && width == 224u && height == 288u);
    memcpy(g_last_frame, pixels, sizeof(g_last_frame));
    ++g_frames;
    return 0;
}

int s31_board_audio_write_arcade(const int16_t *samples, size_t bytes)
{
    assert(samples && bytes == 800u * 2u * sizeof(int16_t));
    memcpy(g_last_audio, samples, bytes);
    g_last_audio_bytes = bytes;
    ++g_audio_calls;
    return 0;
}

typedef struct {
    const char *name;
    const uint8_t *data;
    uint32_t size;
} mem_zip_item_t;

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

static void write_store_zip(const char *path, const mem_zip_item_t *items, size_t count)
{
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    uint32_t offsets[32];
    uint32_t crcs[32];
    assert(count <= 32u);

    for (size_t i = 0; i < count; ++i) {
        offsets[i] = (uint32_t)ftell(f);
        crcs[i] = s31_crc32(0u, items[i].data, items[i].size);
        size_t nlen = strlen(items[i].name);
        uint8_t lfh[30] = {0};
        put_le32(lfh + 0, 0x04034b50u);
        put_le16(lfh + 4, 20u);
        put_le32(lfh + 14, crcs[i]);
        put_le32(lfh + 18, items[i].size);
        put_le32(lfh + 22, items[i].size);
        put_le16(lfh + 26, (uint16_t)nlen);
        assert(fwrite(lfh, 1u, sizeof(lfh), f) == sizeof(lfh));
        assert(fwrite(items[i].name, 1u, nlen, f) == nlen);
        assert(fwrite(items[i].data, 1u, items[i].size, f) == items[i].size);
    }

    uint32_t cd_off = (uint32_t)ftell(f);
    for (size_t i = 0; i < count; ++i) {
        size_t nlen = strlen(items[i].name);
        uint8_t cdh[46] = {0};
        put_le32(cdh + 0, 0x02014b50u);
        put_le16(cdh + 4, 20u);
        put_le16(cdh + 6, 20u);
        put_le32(cdh + 16, crcs[i]);
        put_le32(cdh + 20, items[i].size);
        put_le32(cdh + 24, items[i].size);
        put_le16(cdh + 28, (uint16_t)nlen);
        put_le32(cdh + 42, offsets[i]);
        assert(fwrite(cdh, 1u, sizeof(cdh), f) == sizeof(cdh));
        assert(fwrite(items[i].name, 1u, nlen, f) == nlen);
    }
    uint32_t cd_sz = (uint32_t)ftell(f) - cd_off;
    uint8_t eocd[22] = {0};
    put_le32(eocd + 0, 0x06054b50u);
    put_le16(eocd + 8, (uint16_t)count);
    put_le16(eocd + 10, (uint16_t)count);
    put_le32(eocd + 12, cd_sz);
    put_le32(eocd + 16, cd_off);
    assert(fwrite(eocd, 1u, sizeof(eocd), f) == sizeof(eocd));
    assert(fclose(f) == 0);
}

static size_t count_distinct_nonzero_colors(const uint16_t *pix, size_t n)
{
    uint16_t seen[32];
    size_t count = 0u;
    for (size_t i = 0; i < n; ++i) {
        uint16_t c = pix[i];
        if (c == 0u) continue;
        bool found = false;
        for (size_t j = 0; j < count; ++j) {
            if (seen[j] == c) {
                found = true;
                break;
            }
        }
        if (!found && count < 32u) seen[count++] = c;
    }
    return count;
}

static bool audio_has_signal(const int16_t *samples, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if (samples[i] != 0) return true;
    }
    return false;
}

static uint8_t swap_d01(uint8_t b)
{
    return (uint8_t)((b & 0xfcu) | ((b & 2u) >> 1) | ((b & 1u) << 1));
}

/* 构造最小可测试合成 ROM 资产（完全开源自制字节码与图形） */
static void make_pattern_4k(uint8_t out[4096], uint8_t a, uint8_t b)
{
    for (size_t i = 0; i < 4096u; ++i) {
        out[i] = (i & 1u) ? b : a;
    }
}

static void make_wave_256(uint8_t out[256])
{
    for (size_t w = 0; w < 8u; ++w) {
        for (size_t s = 0; s < 32u; ++s) {
            out[w * 32u + s] = (s < 16u) ? 15u : 0u;
        }
    }
}

static void make_palette_32(uint8_t out[32])
{
    static const uint8_t colors[8] = {0x00u, 0x07u, 0x38u, 0xc0u, 0xffu, 0x3fu, 0xc7u, 0xf8u};
    for (size_t i = 0; i < 32u; ++i) {
        out[i] = colors[i & 7u];
    }
}

static void make_cmap_256(uint8_t out[256])
{
    for (size_t i = 0; i < 64u; ++i) {
        out[i * 4u + 0u] = 0u;
        out[i * 4u + 1u] = (uint8_t)(1u + (i & 3u));
        out[i * 4u + 2u] = (uint8_t)(4u + ((i >> 1) & 3u));
        out[i * 4u + 3u] = (uint8_t)(7u - (i & 3u));
    }
}

static void build_pacman_zip(const char *path)
{
    static uint8_t c0[4096], c1[4096], c2[4096], c3[4096], chr[4096], spr[4096];
    static uint8_t pal[32], cmap[256], w0[256], w1[256];
    memset(c0, 0, sizeof(c0));
    memset(c1, 0, sizeof(c1));
    memset(c2, 0, sizeof(c2));
    memset(c3, 0, sizeof(c3));

    /* CPU0: 填 VRAM/ColorRAM、放边缘精灵、开启 Namco WSG 声音与 IM2 中断 */
    const uint8_t code[] = {
        0x31, 0xE0, 0x4F,       /* LD SP, 0x4FE0 */
        0x3E, 0x20, 0xD3, 0x00, /* LD A, 0x20; OUT (0), A */
        0x3E, 0x01, 0xED, 0x47, /* LD A, 0x01; LD I, A */
        0x21, 0x00, 0x40,       /* LD HL, 0x4000 */
        0x01, 0x00, 0x04,       /* LD BC, 0x0400 */
        0x36, 0x01, 0x23, 0x0B, 0x78, 0xB1, 0x20, 0xF8, /* fill tiles=1 */
        0x01, 0x00, 0x04,       /* LD BC, 0x0400 */
        0x36, 0x02, 0x23, 0x0B, 0x78, 0xB1, 0x20, 0xF8, /* fill colors=2 */
        0x3E, 0x04, 0x32, 0xF0, 0x4F, /* sprite0 code=1 */
        0x3E, 0x03, 0x32, 0xF1, 0x4F, /* sprite0 color=3 */
        0x3E, 0x8B, 0x32, 0x60, 0x50, /* sprite0 x=100 */
        0x3E, 0x98, 0x32, 0x61, 0x50, /* sprite0 y=120 */
        0x3E, 0x04, 0x32, 0xF2, 0x4F, /* sprite1 clipped right */
        0x3E, 0x05, 0x32, 0xF3, 0x4F,
        0x3E, 0x17, 0x32, 0x62, 0x50, /* sprite1 x=216 */
        0x3E, 0x84, 0x32, 0x63, 0x50, /* sprite1 y=140 */
        0x3E, 0x0F, 0x32, 0x55, 0x50, /* WSG ch0 vol=15 */
        0x3E, 0x08, 0x32, 0x52, 0x50, /* WSG ch0 freq */
        0x3E, 0x01, 0x32, 0x45, 0x50, /* WSG ch0 wave=1 */
        0x3E, 0x01, 0x32, 0x00, 0x50, /* irq_enable[0] = 1 */
        0xED, 0x5E, 0xFB,             /* IM 2; EI */
        0x3A, 0x00, 0x50, 0x32, 0x01, 0x4C, /* poll IN0 -> 0x4C01 */
        0x18, 0xF8
    };
    memcpy(c0, code, sizeof(code));
    c0[0x0120] = 0x00u;
    c0[0x0121] = 0x02u;
    const uint8_t isr[] = {0x21, 0x00, 0x4C, 0x34, 0xFB, 0xED, 0x4D}; /* INC (0x4C00); EI; RETI */
    memcpy(c0 + 0x0200, isr, sizeof(isr));

    make_pattern_4k(chr, 0xffu, 0x55u);
    make_pattern_4k(spr, 0xf0u, 0x0fu);
    make_palette_32(pal);
    make_cmap_256(cmap);
    make_wave_256(w0);
    make_wave_256(w1);

    const mem_zip_item_t items[] = {
        {"pacman.6e", c0, 4096u}, {"pacman.6f", c1, 4096u}, {"pacman.6h", c2, 4096u}, {"pacman.6j", c3, 4096u},
        {"pacman.5e", chr, 4096u}, {"pacman.5f", spr, 4096u},
        {"82s123.7f", pal, 32u}, {"82s126.4a", cmap, 256u}, {"82s126.1m", w0, 256u}, {"82s126.3m", w1, 256u}
    };
    write_store_zip(path, items, sizeof(items) / sizeof(items[0]));
}

static void build_galaga_zip(const char *path)
{
    static uint8_t c0[4096], c1[4096], c2[4096], c3[4096], sc1[4096], sc2[4096];
    static uint8_t chr[4096], sp0[4096], sp1[4096], pal[32], ct[256], cs[256], w0[256];
    memset(c0, 0, sizeof(c0));
    memset(c1, 0, sizeof(c1));
    memset(c2, 0, sizeof(c2));
    memset(c3, 0, sizeof(c3));
    memset(sc1, 0, sizeof(sc1));
    memset(sc2, 0, sizeof(sc2));

    const uint8_t code[] = {
        0x31, 0x00, 0x90,
        0x21, 0x00, 0x80, 0x01, 0x00, 0x04, 0x36, 0x01, 0x23, 0x0B, 0x78, 0xB1, 0x20, 0xF8,
        0x01, 0x00, 0x04, 0x36, 0x02, 0x23, 0x0B, 0x78, 0xB1, 0x20, 0xF8,
        0x3E, 0x01, 0x32, 0x05, 0xA0, /* starcontrol enable */
        0x3E, 0xA8, 0x32, 0x00, 0x71, /* trigger boom sfx */
        0x3E, 0x0F, 0x32, 0x15, 0x68,
        0x3E, 0x08, 0x32, 0x12, 0x68,
        0x3E, 0x01, 0x32, 0x23, 0x68,
        0x18, 0xFE
    };
    memcpy(c0, code, sizeof(code));
    make_pattern_4k(chr, 0xffu, 0x33u);
    make_pattern_4k(sp0, 0xccu, 0x55u);
    make_pattern_4k(sp1, 0xaau, 0x11u);
    make_palette_32(pal);
    make_cmap_256(ct);
    make_cmap_256(cs);
    make_wave_256(w0);

    const mem_zip_item_t items[] = {
        {"gg1_1b.3p", c0, 4096u}, {"gg1_2b.3m", c1, 4096u}, {"gg1_3.2m", c2, 4096u}, {"gg1_4b.2l", c3, 4096u},
        {"gg1_5b.3f", sc1, 4096u}, {"gg1_7b.2c", sc2, 4096u},
        {"gg1_9.4l", chr, 4096u}, {"gg1_11.4d", sp0, 4096u}, {"gg1_10.4f", sp1, 4096u},
        {"prom-5.5n", pal, 32u}, {"prom-4.2n", ct, 256u}, {"prom-3.1c", cs, 256u}, {"prom-1.1d", w0, 256u}
    };
    write_store_zip(path, items, sizeof(items) / sizeof(items[0]));
}

static void build_dkong_zip(const char *path)
{
    static uint8_t c0[4096], c1[4096], c2[4096], c3[4096], s0[2048], s1[2048];
    static uint8_t t0[2048], t1[2048], sp[4][2048], p0[256], p1[256], cm[256];
    memset(c0, 0, sizeof(c0));
    memset(c1, 0, sizeof(c1));
    memset(c2, 0, sizeof(c2));
    memset(c3, 0, sizeof(c3));
    memset(s0, 0, sizeof(s0));
    memset(s1, 0, sizeof(s1));

    const uint8_t code[] = {
        0x31, 0x00, 0x68,
        0x21, 0x00, 0x74, 0x01, 0x00, 0x04, 0x36, 0x01, 0x23, 0x0B, 0x78, 0xB1, 0x20, 0xF8,
        0x3E, 0x60, 0x32, 0x00, 0x69, /* sprite DMA src x */
        0x3E, 0x01, 0x32, 0x01, 0x69,
        0x3E, 0x02, 0x32, 0x02, 0x69,
        0x3E, 0x60, 0x32, 0x03, 0x69,
        0x3E, 0x01, 0x32, 0x85, 0x7D, /* trigger DMA */
        0x32, 0x01, 0x7D,             /* trigger jump SFX */
        0x32, 0x84, 0x7D,             /* enable NMI */
        0x18, 0xFE
    };
    memcpy(c0, code, sizeof(code));
    /* 8048 循环翻转 DAC 输出并写 Port 1 */
    const uint8_t snd[] = {0x23, 0xD0, 0x39, 0xE7, 0x04, 0x02};
    memcpy(s0, snd, sizeof(snd));

    for (size_t i = 0; i < 2048u; ++i) {
        t0[i] = 0xaau;
        t1[i] = 0x55u;
        for (size_t k = 0; k < 4u; ++k) sp[k][i] = 0xffu;
    }
    for (size_t i = 0; i < 256u; ++i) {
        p0[i] = (uint8_t)(i & 0x0fu);
        p1[i] = (uint8_t)((i >> 4) & 0x0fu);
        cm[i] = (uint8_t)((i + 1u) & 0x0fu);
    }

    const mem_zip_item_t items[] = {
        {"c_5et_g.bin", c0, 4096u}, {"c_5ct_g.bin", c1, 4096u}, {"c_5bt_g.bin", c2, 4096u}, {"c_5at_g.bin", c3, 4096u},
        {"s_3i_b.bin", s0, 2048u}, {"s_3j_b.bin", s1, 2048u},
        {"v_5h_b.bin", t0, 2048u}, {"v_3pt.bin", t1, 2048u},
        {"l_4m_b.bin", sp[0], 2048u}, {"l_4n_b.bin", sp[1], 2048u}, {"l_4r_b.bin", sp[2], 2048u}, {"l_4s_b.bin", sp[3], 2048u},
        {"c-2k.bpr", p0, 256u}, {"c-2j.bpr", p1, 256u}, {"v-5e.bpr", cm, 256u}
    };
    write_store_zip(path, items, sizeof(items) / sizeof(items[0]));
}

static void build_frogger_zip(const char *path)
{
    static uint8_t c0[4096], c1[4096], c2[4096], s0[2048], s1[2048], s2[2048], g0[2048], g1[2048], pal[32];
    memset(c0, 0, sizeof(c0));
    memset(c1, 0, sizeof(c1));
    memset(c2, 0, sizeof(c2));
    memset(s0, 0, sizeof(s0));
    memset(s1, 0, sizeof(s1));
    memset(s2, 0, sizeof(s2));

    const uint8_t code0[] = {
        0x31, 0x00, 0x88,
        0x21, 0x00, 0xA8, 0x01, 0x00, 0x04, 0x36, 0x01, 0x23, 0x0B, 0x78, 0xB1, 0x20, 0xF8,
        0x3E, 0x30, 0x32, 0x04, 0xB0, /* row scroll = 3 */
        0x3E, 0x7E, 0x32, 0x40, 0xB0, /* edge sprite x=215 */
        0x3E, 0x01, 0x32, 0x41, 0xB0,
        0x3E, 0x02, 0x32, 0x42, 0xB0,
        0x3E, 0x80, 0x32, 0x43, 0xB0,
        0x18, 0xFE
    };
    memcpy(c0, code0, sizeof(code0));

    /* CPU1：前面 8 字节构造 D0/D1 交换特征并跳转到 0x010B 开启 AY-3-8910 */
    const uint8_t hdr[8] = {0x06u, 0x00u, 0x21u, 0x00u, 0x40u, 0xc3u, 0x0bu, 0x01u};
    memcpy(s0, hdr, sizeof(hdr));
    const uint8_t code1[] = {
        0x3E, 0x00, 0xD3, 0x80, 0x3E, 0x40, 0xD3, 0x40, /* reg0 = 0x40 */
        0x3E, 0x07, 0xD3, 0x80, 0x3E, 0x3E, 0xD3, 0x40, /* mixer chA tone on */
        0x3E, 0x08, 0xD3, 0x80, 0x3E, 0x0F, 0xD3, 0x40, /* volA = 15 */
        0x18, 0xFE
    };
    memcpy(s0 + 0x010bu, code1, sizeof(code1));
    for (size_t i = 0; i < 2048u; ++i) s0[i] = swap_d01(s0[i]);

    for (size_t i = 0; i < 2048u; ++i) {
        g1[i] = 0x5au;
        g0[i] = swap_d01(g1[i]); /* 前 16 字节满足 D0/D1 互换触发自动修复 */
    }
    make_palette_32(pal);

    const mem_zip_item_t items[] = {
        {"frogger.26", c0, 4096u}, {"frogger.27", c1, 4096u}, {"frsm3.7", c2, 4096u},
        {"frogger.608", s0, 2048u}, {"frogger.609", s1, 2048u}, {"frogger.610", s2, 2048u},
        {"frogger.606", g0, 2048u}, {"frogger.607", g1, 2048u}, {"pr-91.6l", pal, 32u}
    };
    write_store_zip(path, items, sizeof(items) / sizeof(items[0]));
}

static void build_digdug_zip(const char *path)
{
    static uint8_t c0[4096], c1[4096], c2[4096], c3[4096], s0[4096], s1[4096], s2[4096];
    static uint8_t pf[4096], fg[2048], bg[4096], sp[4][4096], pal[32], ct[256], cs[256], w0[256], w1[256];
    memset(c0, 0, sizeof(c0));
    memset(c1, 0, sizeof(c1));
    memset(c2, 0, sizeof(c2));
    memset(c3, 0, sizeof(c3));
    memset(s0, 0, sizeof(s0));
    memset(s1, 0, sizeof(s1));
    memset(s2, 0, sizeof(s2));

    const uint8_t code[] = {
        0x31, 0x00, 0x88,
        0x21, 0x00, 0x80, 0x01, 0x00, 0x04, 0x36, 0x10, 0x23, 0x0B, 0x78, 0xB1, 0x20, 0xF8,
        0x3E, 0x01, 0x32, 0x80, 0x8B, /* sprite0 code */
        0x3E, 0x01, 0x32, 0x81, 0x8B, /* sprite0 color=1 */
        0x3E, 0x70, 0x32, 0x80, 0x93, /* sprite0 x */
        0x3E, 0x90, 0x32, 0x81, 0x93, /* sprite0 y */
        0x3E, 0x0E, 0x32, 0x80, 0x9B, /* doubled + hflip flags=0x0E */
        0x3E, 0x00, 0x32, 0x81, 0x9B, /* visible */
        0x3E, 0x0F, 0x32, 0x15, 0x68,
        0x3E, 0x09, 0x32, 0x12, 0x68,
        0x18, 0xFE
    };
    memcpy(c0, code, sizeof(code));
    memset(pf, 1, sizeof(pf));
    for (size_t i = 0; i < sizeof(fg); ++i) fg[i] = (i & 1u) ? 0x00u : 0xffu;
    make_pattern_4k(bg, 0xf0u, 0x55u);
    for (size_t i = 0; i < 4u; ++i) make_pattern_4k(sp[i], 0xffu, 0xaau);
    make_palette_32(pal);
    make_cmap_256(ct);
    make_cmap_256(cs);
    make_wave_256(w0);
    make_wave_256(w1);

    const mem_zip_item_t items[] = {
        {"dd1a.1", c0, 4096u}, {"dd1a.2", c1, 4096u}, {"dd1a.3", c2, 4096u}, {"dd1a.4", c3, 4096u},
        {"dd1a.5", s0, 4096u}, {"dd1a.6", s1, 4096u}, {"dd1.7", s2, 4096u}, {"dd1.10b", pf, 4096u},
        {"dd1.9", fg, 2048u}, {"dd1.11", bg, 4096u},
        {"dd1.15", sp[0], 4096u}, {"dd1.14", sp[1], 4096u}, {"dd1.13", sp[2], 4096u}, {"dd1.12", sp[3], 4096u},
        {"136007.113", pal, 32u}, {"136007.112", ct, 256u}, {"136007.111", cs, 256u},
        {"136007.110", w0, 256u}, {"136007.109", w1, 256u}
    };
    write_store_zip(path, items, sizeof(items) / sizeof(items[0]));
}

static void build_1942_zip(const char *path)
{
    static uint8_t c0a[16384], c0b[16384], b0[16384], b1[8192], b2[16384], c1[16384];
    static uint8_t fg[8192], bp[6][8192], spl[2][16384], sph[2][16384];
    static uint8_t p0[256], p1[256], p2[256], cmfg[256], tm0[256], tm1[256], tm2[256], cmsp[256];
    memset(c0a, 0, sizeof(c0a));
    memset(c0b, 0, sizeof(c0b));
    memset(b0, 0, sizeof(b0));
    memset(b1, 0, sizeof(b1));
    memset(b2, 0, sizeof(b2));
    memset(c1, 0, sizeof(c1));

    b1[0x0000] = 0x5au; /* 供 CPU0 bank1 读取测试 */
    const uint8_t rst08[] = {0xFB, 0xED, 0x4D};
    memcpy(c0a + 0x0008, rst08, sizeof(rst08));
    memcpy(c0a + 0x0010, rst08, sizeof(rst08));
    const uint8_t main_code[] = {
        0x31, 0x00, 0xF0,             /* LD SP, 0xF000 */
        0x3E, 0x01, 0x32, 0x06, 0xC8, /* bank = 1 */
        0x3A, 0x00, 0x80,             /* read bank1[0] */
        0x32, 0x00, 0xD8,             /* store BG VRAM */
        0x21, 0x00, 0xD0, 0x01, 0x00, 0x04, 0x36, 0x01, 0x23, 0x0B, 0x78, 0xB1, 0x20, 0xF8, /* FG chr=1 */
        0x3E, 0x05, 0x32, 0x02, 0xC8, /* scroll */
        0x3E, 0x01, 0x32, 0x00, 0xCC, /* sprite0 code */
        0x3E, 0xC1, 0x32, 0x01, 0xCC, /* quad + color */
        0x3E, 0x60, 0x32, 0x02, 0xCC, /* sprite0 x */
        0x3E, 0x80, 0x32, 0x03, 0xCC, /* sprite0 y */
        0x3E, 0x00, 0x32, 0x04, 0xC8, /* unreset CPU1 */
        0xED, 0x46, 0xFB,             /* IM 0; EI */
        0x3A, 0x01, 0xC0, 0x32, 0x00, 0xE0, /* read P1 input (with B button roll) */
        0x18, 0xF8
    };
    memcpy(c0a + 0x0040, main_code, sizeof(main_code));
    c0a[0] = 0xc3u;
    c0a[1] = 0x40u;
    c0a[2] = 0x00u;

    /* CPU1 打开 AY0 音调与音量 */
    const uint8_t snd_code[] = {
        0x31, 0x00, 0x48,
        0x3E, 0x00, 0x32, 0x00, 0x80, 0x3E, 0x50, 0x32, 0x01, 0x80, /* AY0 reg0=0x50 */
        0x3E, 0x07, 0x32, 0x00, 0x80, 0x3E, 0x3E, 0x32, 0x01, 0x80, /* mixer */
        0x3E, 0x08, 0x32, 0x00, 0x80, 0x3E, 0x0F, 0x32, 0x01, 0x80, /* vol */
        0x18, 0xFE
    };
    memcpy(c1, snd_code, sizeof(snd_code));

    memset(fg, 0x55, sizeof(fg));
    for (size_t i = 0; i < 6u; ++i) memset(bp[i], (int)(0x33u + i), sizeof(bp[i]));
    for (size_t i = 0; i < 2u; ++i) {
        memset(spl[i], 0x55, sizeof(spl[i]));
        memset(sph[i], 0xaa, sizeof(sph[i]));
    }
    for (size_t i = 0; i < 256u; ++i) {
        p0[i] = (uint8_t)((i * 3u) & 0x0fu);
        p1[i] = (uint8_t)((i * 5u) & 0x0fu);
        p2[i] = (uint8_t)((i * 7u) & 0x0fu);
        cmfg[i] = (uint8_t)(i & 0x0fu);
        tm0[i] = (uint8_t)(i & 0x0fu);
        tm1[i] = (uint8_t)(i & 0x0fu);
        tm2[i] = (uint8_t)(i & 0x03u);
        cmsp[i] = (uint8_t)((i + 1u) & 0x0fu);
    }

    const mem_zip_item_t items[] = {
        {"srb-03.m3", c0a, 16384u}, {"srb-04.m4", c0b, 16384u},
        {"srb-05.m5", b0, 16384u}, {"srb-06.m6", b1, 8192u}, {"srb-07.m7", b2, 16384u},
        {"sr-01.c11", c1, 16384u}, {"sr-02.f2", fg, 8192u},
        {"sr-08.a1", bp[0], 8192u}, {"sr-09.a2", bp[1], 8192u}, {"sr-10.a3", bp[2], 8192u},
        {"sr-11.a4", bp[3], 8192u}, {"sr-12.a5", bp[4], 8192u}, {"sr-13.a6", bp[5], 8192u},
        {"sr-14.l1", spl[0], 16384u}, {"sr-15.l2", spl[1], 16384u},
        {"sr-16.n1", sph[0], 16384u}, {"sr-17.n2", sph[1], 16384u},
        {"sb-5.e8", p0, 256u}, {"sb-6.e9", p1, 256u}, {"sb-7.e10", p2, 256u},
        {"sb-0.f1", cmfg, 256u}, {"sb-4.d6", tm0, 256u}, {"sb-3.d2", tm1, 256u},
        {"sb-2.d1", tm2, 256u}, {"sb-8.k3", cmsp, 256u}
    };
    write_store_zip(path, items, sizeof(items) / sizeof(items[0]));
}

static void verify_machine_run(const char *zip_path, s31_arcade_machine_t expect_m, s31_buttons_t btns)
{
    g_frames = 0u;
    g_audio_calls = 0u;
    g_last_audio_bytes = 0u;

    s31_arcade_t *core = s31_arcade_create();
    assert(core != NULL);
    assert(s31_arcade_load_zip(core, zip_path) == 0);
    assert(s31_arcade_machine(core) == expect_m);
    assert(s31_arcade_load_zip(core, zip_path) == -1);
    s31_arcade_set_input(core, btns);

    bool saw_audio = false;
    for (int f = 0; f < 4; ++f) {
        s31_arcade_run_frame(core);
        if (audio_has_signal(g_last_audio, 1600u)) saw_audio = true;
    }
    assert(g_frames == 4u && g_audio_calls == 4u && g_last_audio_bytes == 3200u);
    assert(count_distinct_nonzero_colors(g_last_frame, 224u * 288u) >= 2u);
    assert(saw_audio);
    if (expect_m == S31_ARCADE_FROGGER) {
        /* 确认 Frogger 上半屏海水底色使用了本机小端 RGB565 (0x0010) 而非字节序错误值 */
        assert(g_last_frame[0] == 0x0010u);
    }
    assert(s31_arcade_save_sram(core, "/tmp/unused_arc.sav") == 0);
    assert(s31_arcade_load_sram(core, "/tmp/unused_arc.sav") == 0);
    s31_arcade_destroy(core);
}

int main(void)
{
    char dir[] = "/tmp/s31-arcade-test-XXXXXX";
    assert(mkdtemp(dir) != NULL);

    char p_pac[256], p_gal[256], p_dk[256], p_frg[256], p_dd[256], p_1942[256], p_bad[256], p_kov[256];
    snprintf(p_pac, sizeof(p_pac), "%s/pacman.zip", dir);
    snprintf(p_gal, sizeof(p_gal), "%s/galaga.zip", dir);
    snprintf(p_dk, sizeof(p_dk), "%s/dkong.zip", dir);
    snprintf(p_frg, sizeof(p_frg), "%s/frogger.zip", dir);
    snprintf(p_dd, sizeof(p_dd), "%s/digdug.zip", dir);
    snprintf(p_1942, sizeof(p_1942), "%s/1942.zip", dir);
    snprintf(p_bad, sizeof(p_bad), "%s/pacman_bad.zip", dir);
    snprintf(p_kov, sizeof(p_kov), "%s/kovplus.zip", dir);

    build_pacman_zip(p_pac);
    build_galaga_zip(p_gal);
    build_dkong_zip(p_dk);
    build_frogger_zip(p_frg);
    build_digdug_zip(p_dd);
    build_1942_zip(p_1942);

    assert(s31_arcade_identify_zip_name("/roms/PacMan.ZIP") == S31_ARCADE_PACMAN);
    assert(s31_arcade_identify_zip_name("/roms/kovplus.zip") == S31_ARCADE_NONE);
    assert(s31_arcade_probe_zip(p_pac));
    assert(s31_arcade_probe_zip(p_gal));
    assert(s31_arcade_probe_zip(p_dk));
    assert(s31_arcade_probe_zip(p_frg));
    assert(s31_arcade_probe_zip(p_dd));
    assert(s31_arcade_probe_zip(p_1942));

    const uint8_t dummy[16] = {0};
    const mem_zip_item_t bad_items[] = {{"pacman.6e", dummy, 16u}};
    write_store_zip(p_bad, bad_items, 1u);
    write_store_zip(p_kov, bad_items, 1u);
    assert(!s31_arcade_probe_zip(p_bad));
    assert(!s31_arcade_probe_zip(p_kov));

    size_t baseline = s31_test_allocations_outstanding();
    verify_machine_run(p_pac, S31_ARCADE_PACMAN, S31_BUTTON_SELECT | S31_BUTTON_START | S31_BUTTON_RIGHT);
    verify_machine_run(p_gal, S31_ARCADE_GALAGA, S31_BUTTON_A | S31_BUTTON_LEFT);
    verify_machine_run(p_dk, S31_ARCADE_DKONG, S31_BUTTON_A | S31_BUTTON_UP);
    verify_machine_run(p_frg, S31_ARCADE_FROGGER, S31_BUTTON_UP | S31_BUTTON_RIGHT);
    verify_machine_run(p_dd, S31_ARCADE_DIGDUG, S31_BUTTON_A | S31_BUTTON_DOWN);
    verify_machine_run(p_1942, S31_ARCADE_1942, S31_BUTTON_A | S31_BUTTON_B);
    assert(s31_test_allocations_outstanding() == baseline);

    /* 错误处理与 30 次生命周期泄漏压力测试 */
    const char *paths[6] = {p_pac, p_gal, p_dk, p_frg, p_dd, p_1942};
    for (unsigned cycle = 0; cycle < 30u; ++cycle) {
        size_t b = s31_test_allocations_outstanding();
        s31_arcade_t *core = s31_arcade_create();
        assert(core != NULL);
        assert(s31_arcade_load_zip(core, NULL) == -1);
        assert(s31_arcade_load_zip(core, p_kov) == -1);
        assert(s31_arcade_load_zip(core, paths[cycle % 6u]) == 0);
        s31_arcade_run_frame(core);
        s31_arcade_destroy(core);
        assert(s31_test_allocations_outstanding() == b);
    }

    for (int fail = 0; fail < 20; ++fail) {
        size_t b = s31_test_allocations_outstanding();
        s31_test_allocations_fail_after(fail);
        s31_arcade_t *core = s31_arcade_create();
        if (core) (void)s31_arcade_load_zip(core, p_pac);
        s31_test_allocations_fail_after(-1);
        s31_arcade_destroy(core);
        assert(s31_test_allocations_outstanding() == b);
    }

    s31_arcade_destroy(NULL);
    assert(remove(p_pac) == 0 && remove(p_gal) == 0 && remove(p_dk) == 0 &&
           remove(p_frg) == 0 && remove(p_dd) == 0 && remove(p_1942) == 0 &&
           remove(p_bad) == 0 && remove(p_kov) == 0);
    assert(rmdir(dir) == 0);
    puts("Early arcade (6 machines), probing, audio and lifecycle tests passed");
    return 0;
}
