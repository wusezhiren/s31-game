#include "arcade_internal.h"
#include "s31/zip.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define ARCADE_ZIP_MAX_ENTRIES 64u

typedef struct {
    const char *names[3];
    uint32_t sizes[3];
} arcade_rom_slot_t;

static char ascii_tolower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int ascii_strcasecmp(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = ascii_tolower(*a++);
        char cb = ascii_tolower(*b++);
        if (ca != cb) {
            return (unsigned char)ca - (unsigned char)cb;
        }
    }
    return (unsigned char)ascii_tolower(*a) - (unsigned char)ascii_tolower(*b);
}

static const char *zip_basename(const char *name)
{
    const char *slash = strrchr(name, '/');
    const char *bslash = strrchr(name, '\\');
    const char *base = name;
    if (slash && slash + 1 > base) base = slash + 1;
    if (bslash && bslash + 1 > base) base = bslash + 1;
    return base;
}

static bool slot_matches_size(const arcade_rom_slot_t *slot, uint32_t size)
{
    for (size_t i = 0; i < 3; ++i) {
        if (slot->sizes[i] != 0u && slot->sizes[i] == size) {
            return true;
        }
    }
    return false;
}

static bool slot_matches_name(const arcade_rom_slot_t *slot, const char *entry_name)
{
    const char *base = zip_basename(entry_name);
    for (size_t i = 0; i < 3; ++i) {
        if (slot->names[i] && ascii_strcasecmp(base, slot->names[i]) == 0) {
            return true;
        }
    }
    return false;
}

static const s31_zip_entry_t *find_slot_entry(const s31_zip_entry_t *entries, size_t count,
                                              const arcade_rom_slot_t *slot)
{
    for (size_t i = 0; i < count; ++i) {
        if (slot_matches_name(slot, entries[i].name) &&
            slot_matches_size(slot, entries[i].uncomp_size)) {
            return &entries[i];
        }
    }
    return NULL;
}

/* 6 款早期街机白名单所需 ROM 槽位描述 */
static const arcade_rom_slot_t pacman_slots[] = {
    {{"pacman.6e", "namcopac.6e", "pm1_prg1.6e"}, {4096u, 0u, 0u}},
    {{"pacman.6f", "namcopac.6f", "pm1_prg2.6f"}, {4096u, 0u, 0u}},
    {{"pacman.6h", "namcopac.6h", "pm1_prg3.6h"}, {4096u, 0u, 0u}},
    {{"pacman.6j", "namcopac.6j", "pm1_prg4.6j"}, {4096u, 0u, 0u}},
    {{"pacman.5e", "pm1_chg1.5e", NULL}, {4096u, 0u, 0u}},
    {{"pacman.5f", "pm1_chg2.5f", NULL}, {4096u, 0u, 0u}},
    {{"82s123.7f", "pr1_col1.7f", NULL}, {32u, 0u, 0u}},
    {{"82s126.4a", "pr1_col2.4a", NULL}, {256u, 0u, 0u}},
    {{"82s126.1m", "pr1_snd1.1m", NULL}, {256u, 0u, 0u}},
    {{"82s126.3m", "pr1_snd2.3m", NULL}, {256u, 0u, 0u}},
};

static const arcade_rom_slot_t galaga_slots[] = {
    {{"gg1_1b.3p", "gg1_1.3p", "gg1-1b.3p"}, {4096u, 0u, 0u}},
    {{"gg1_2b.3m", "gg1_2.3m", "gg1-2b.3m"}, {4096u, 0u, 0u}},
    {{"gg1_3.2m", "gg1-3.2m", NULL}, {4096u, 0u, 0u}},
    {{"gg1_4b.2l", "gg1_4.2l", "gg1-4b.2l"}, {4096u, 0u, 0u}},
    {{"gg1_5b.3f", "gg1_5.3f", "gg1-5b.3f"}, {4096u, 0u, 0u}},
    {{"gg1_7b.2c", "gg1_7.2c", "gg1-7b.2c"}, {4096u, 0u, 0u}},
    {{"gg1_9.4l", "gg1-9.4l", NULL}, {4096u, 0u, 0u}},
    {{"gg1_11.4d", "gg1-11.4d", NULL}, {4096u, 0u, 0u}},
    {{"gg1_10.4f", "gg1-10.4f", NULL}, {4096u, 0u, 0u}},
    {{"prom-5.5n", "5n.bin", NULL}, {32u, 0u, 0u}},
    {{"prom-4.2n", "2n.bin", NULL}, {256u, 0u, 0u}},
    {{"prom-3.1c", "1c.bin", NULL}, {256u, 0u, 0u}},
    {{"prom-1.1d", "1d.bin", NULL}, {256u, 0u, 0u}},
};

static const arcade_rom_slot_t dkong_slots[] = {
    {{"c_5et_g.bin", "5et.cpu", NULL}, {4096u, 0u, 0u}},
    {{"c_5ct_g.bin", "5ct.cpu", NULL}, {4096u, 0u, 0u}},
    {{"c_5bt_g.bin", "5bt.cpu", NULL}, {4096u, 0u, 0u}},
    {{"c_5at_g.bin", "5at.cpu", NULL}, {4096u, 0u, 0u}},
    {{"s_3i_b.bin", "3i.snd", NULL}, {2048u, 0u, 0u}},
    {{"s_3j_b.bin", "3j.snd", NULL}, {2048u, 0u, 0u}},
    {{"v_5h_b.bin", "5h.vid", NULL}, {2048u, 0u, 0u}},
    {{"v_3pt.bin", "3pt.vid", NULL}, {2048u, 0u, 0u}},
    {{"l_4m_b.bin", "4m.vid", NULL}, {2048u, 0u, 0u}},
    {{"l_4n_b.bin", "4n.vid", NULL}, {2048u, 0u, 0u}},
    {{"l_4r_b.bin", "4r.vid", NULL}, {2048u, 0u, 0u}},
    {{"l_4s_b.bin", "4s.vid", NULL}, {2048u, 0u, 0u}},
    {{"c-2k.bpr", "2k.bpr", NULL}, {256u, 0u, 0u}},
    {{"c-2j.bpr", "2j.bpr", NULL}, {256u, 0u, 0u}},
    {{"v-5e.bpr", "5e.bpr", NULL}, {256u, 0u, 0u}},
};

static const arcade_rom_slot_t frogger_slots[] = {
    {{"frogger.26", "epr-1012.ic5", NULL}, {4096u, 0u, 0u}},
    {{"frogger.27", "epr-1013.ic6", NULL}, {4096u, 0u, 0u}},
    {{"frsm3.7", "frogger.28", "epr-1014.ic7"}, {4096u, 0u, 0u}},
    {{"frogger.608", "epr-608.ic32", NULL}, {2048u, 0u, 0u}},
    {{"frogger.609", "epr-609.ic33", NULL}, {2048u, 0u, 0u}},
    {{"frogger.610", "epr-610.ic34", NULL}, {2048u, 0u, 0u}},
    {{"frogger.606", "epr-606.ic51", NULL}, {2048u, 0u, 0u}},
    {{"frogger.607", "epr-607.ic52", NULL}, {2048u, 0u, 0u}},
    {{"pr-91.6l", "6l.bpr", NULL}, {32u, 0u, 0u}},
};

static const arcade_rom_slot_t digdug_slots[] = {
    {{"dd1a.1", "dd1.1", NULL}, {4096u, 0u, 0u}},
    {{"dd1a.2", "dd1.2", NULL}, {4096u, 0u, 0u}},
    {{"dd1a.3", "dd1.3", NULL}, {4096u, 0u, 0u}},
    {{"dd1a.4", "dd1.4", NULL}, {4096u, 0u, 0u}},
    {{"dd1a.5", "dd1.5", NULL}, {4096u, 0u, 0u}},
    {{"dd1a.6", "dd1.6", NULL}, {4096u, 0u, 0u}},
    {{"dd1.7", "dd1a.7", NULL}, {4096u, 0u, 0u}},
    {{"dd1.10b", "dd1.10", NULL}, {4096u, 0u, 0u}},
    {{"dd1.9", NULL, NULL}, {2048u, 0u, 0u}},
    {{"dd1.11", NULL, NULL}, {4096u, 0u, 0u}},
    {{"dd1.15", NULL, NULL}, {4096u, 0u, 0u}},
    {{"dd1.14", NULL, NULL}, {4096u, 0u, 0u}},
    {{"dd1.13", NULL, NULL}, {4096u, 0u, 0u}},
    {{"dd1.12", NULL, NULL}, {4096u, 0u, 0u}},
    {{"136007.113", "dd1.113", NULL}, {32u, 0u, 0u}},
    {{"136007.112", "dd1.112", NULL}, {256u, 0u, 0u}},
    {{"136007.111", "dd1.111", NULL}, {256u, 0u, 0u}},
    {{"136007.110", "dd1.110", NULL}, {256u, 0u, 0u}},
    {{"136007.109", "dd1.109", NULL}, {256u, 0u, 0u}},
};

static const arcade_rom_slot_t m1942_slots[] = {
    {{"srb-03.m3", "1942.03", NULL}, {16384u, 0u, 0u}},
    {{"srb-04.m4", "1942.04", NULL}, {16384u, 0u, 0u}},
    {{"srb-05.m5", "1942.05", NULL}, {16384u, 0u, 0u}},
    {{"srb-06.m6", "1942.06", NULL}, {16384u, 8192u, 12288u}},
    {{"srb-07.m7", "1942.07", NULL}, {16384u, 0u, 0u}},
    {{"sr-01.c11", "srb-01.c11", NULL}, {16384u, 0u, 0u}},
    {{"sr-02.f2", "srb-02.f2", NULL}, {8192u, 0u, 0u}},
    {{"sr-08.a1", NULL, NULL}, {8192u, 0u, 0u}},
    {{"sr-09.a2", NULL, NULL}, {8192u, 0u, 0u}},
    {{"sr-10.a3", NULL, NULL}, {8192u, 0u, 0u}},
    {{"sr-11.a4", NULL, NULL}, {8192u, 0u, 0u}},
    {{"sr-12.a5", NULL, NULL}, {8192u, 0u, 0u}},
    {{"sr-13.a6", NULL, NULL}, {8192u, 0u, 0u}},
    {{"sr-14.l1", NULL, NULL}, {16384u, 0u, 0u}},
    {{"sr-15.l2", NULL, NULL}, {16384u, 0u, 0u}},
    {{"sr-16.n1", NULL, NULL}, {16384u, 0u, 0u}},
    {{"sr-17.n2", NULL, NULL}, {16384u, 0u, 0u}},
    {{"sb-5.e8", NULL, NULL}, {256u, 0u, 0u}},
    {{"sb-6.e9", NULL, NULL}, {256u, 0u, 0u}},
    {{"sb-7.e10", NULL, NULL}, {256u, 0u, 0u}},
    {{"sb-0.f1", NULL, NULL}, {256u, 0u, 0u}},
    {{"sb-4.d6", NULL, NULL}, {256u, 0u, 0u}},
    {{"sb-3.d2", NULL, NULL}, {256u, 0u, 0u}},
    {{"sb-2.d1", NULL, NULL}, {256u, 0u, 0u}},
    {{"sb-8.k3", NULL, NULL}, {256u, 0u, 0u}},
};

static void machine_slots(s31_arcade_machine_t m, const arcade_rom_slot_t **slots, size_t *count)
{
    switch (m) {
    case S31_ARCADE_PACMAN:
        *slots = pacman_slots;
        *count = sizeof(pacman_slots) / sizeof(pacman_slots[0]);
        break;
    case S31_ARCADE_GALAGA:
        *slots = galaga_slots;
        *count = sizeof(galaga_slots) / sizeof(galaga_slots[0]);
        break;
    case S31_ARCADE_DKONG:
        *slots = dkong_slots;
        *count = sizeof(dkong_slots) / sizeof(dkong_slots[0]);
        break;
    case S31_ARCADE_FROGGER:
        *slots = frogger_slots;
        *count = sizeof(frogger_slots) / sizeof(frogger_slots[0]);
        break;
    case S31_ARCADE_DIGDUG:
        *slots = digdug_slots;
        *count = sizeof(digdug_slots) / sizeof(digdug_slots[0]);
        break;
    case S31_ARCADE_1942:
        *slots = m1942_slots;
        *count = sizeof(m1942_slots) / sizeof(m1942_slots[0]);
        break;
    default:
        *slots = NULL;
        *count = 0u;
        break;
    }
}

s31_arcade_machine_t s31_arcade_identify_zip_name(const char *path)
{
    if (!path) return S31_ARCADE_NONE;
    const char *base = zip_basename(path);
    const char *dot = strrchr(base, '.');
    if (!dot || ascii_strcasecmp(dot, ".zip") != 0 || dot == base) {
        return S31_ARCADE_NONE;
    }
    size_t stem_len = (size_t)(dot - base);
    char stem[32];
    if (stem_len >= sizeof(stem)) {
        return S31_ARCADE_NONE;
    }
    for (size_t i = 0; i < stem_len; ++i) {
        stem[i] = ascii_tolower(base[i]);
    }
    stem[stem_len] = '\0';

    if (strcmp(stem, "pacman") == 0 || strcmp(stem, "puckman") == 0) return S31_ARCADE_PACMAN;
    if (strcmp(stem, "galaga") == 0 || strcmp(stem, "galagamw") == 0 || strcmp(stem, "galagao") == 0) {
        return S31_ARCADE_GALAGA;
    }
    if (strcmp(stem, "dkong") == 0 || strcmp(stem, "dkongo") == 0) return S31_ARCADE_DKONG;
    if (strcmp(stem, "frogger") == 0 || strcmp(stem, "froggers1") == 0) return S31_ARCADE_FROGGER;
    if (strcmp(stem, "digdug") == 0 || strcmp(stem, "digdug1") == 0) return S31_ARCADE_DIGDUG;
    if (strcmp(stem, "1942") == 0 || strcmp(stem, "1942a") == 0 || strcmp(stem, "1942b") == 0) {
        return S31_ARCADE_1942;
    }
    return S31_ARCADE_NONE;
}

bool s31_arcade_probe_zip(const char *path)
{
    s31_arcade_machine_t machine = s31_arcade_identify_zip_name(path);
    if (machine == S31_ARCADE_NONE) {
        return false;
    }
    const arcade_rom_slot_t *slots = NULL;
    size_t slot_count = 0u;
    machine_slots(machine, &slots, &slot_count);
    if (!slots || slot_count == 0u) {
        return false;
    }
    s31_zip_entry_t *entries = (s31_zip_entry_t *)malloc(sizeof(*entries) * ARCADE_ZIP_MAX_ENTRIES);
    if (!entries) {
        return false;
    }
    size_t total = 0u;
    int rc = s31_zip_list_file(path, entries, ARCADE_ZIP_MAX_ENTRIES, &total);
    bool ok = (rc == 0);
    if (ok) {
        size_t avail = total < ARCADE_ZIP_MAX_ENTRIES ? total : ARCADE_ZIP_MAX_ENTRIES;
        for (size_t i = 0; i < slot_count; ++i) {
            if (!find_slot_entry(entries, avail, &slots[i])) {
                ok = false;
                break;
            }
        }
    }
    free(entries);
    return ok;
}

static uint16_t pack_rgb565(uint16_t r5, uint16_t g6, uint16_t b5)
{
    return (uint16_t)(((r5 & 0x1fu) << 11) | ((g6 & 0x3fu) << 5) | (b5 & 0x1fu));
}

static uint16_t prom_color_single(uint8_t c)
{
    uint16_t b = (uint16_t)((31u * ((c >> 6) & 0x3u)) / 3u);
    uint16_t g = (uint16_t)((63u * ((c >> 3) & 0x7u)) / 7u);
    uint16_t r = (uint16_t)((31u * (c & 0x7u)) / 7u);
    return pack_rgb565(r, g, b);
}

static uint16_t prom_color_dkong(uint8_t lo, uint8_t hi)
{
    uint8_t c = (uint8_t)(((hi & 0x0fu) << 4) | (lo & 0x0fu));
    uint16_t r = (uint16_t)(31u - (31u * ((c >> 5) & 0x7u)) / 7u);
    uint16_t g = (uint16_t)(63u - (63u * ((c >> 2) & 0x7u)) / 7u);
    uint16_t b = (uint16_t)(31u - (31u * (c & 0x3u)) / 3u);
    return pack_rgb565(r, g, b);
}

static uint8_t bit01_swap(uint8_t a)
{
    return (uint8_t)((a & 0xfcu) | ((a & 0x02u) >> 1) | ((a & 0x01u) << 1));
}

static int extract_slot_into(const char *zip_path, const s31_zip_entry_t *entries, size_t entry_count,
                             const arcade_rom_slot_t *slot, uint8_t *dst, size_t dst_cap, size_t *out_len)
{
    const s31_zip_entry_t *entry = find_slot_entry(entries, entry_count, slot);
    if (!entry || entry->uncomp_size > dst_cap) {
        return -1;
    }
    size_t got = 0u;
    if (s31_zip_extract_entry(zip_path, entry, dst, dst_cap, &got) != 0 || got != entry->uncomp_size) {
        return -1;
    }
    if (out_len) {
        *out_len = got;
    }
    return 0;
}

static int extract_slot_alloc(const char *zip_path, const s31_zip_entry_t *entries, size_t entry_count,
                              const arcade_rom_slot_t *slot, uint8_t **out_buf, size_t *out_len)
{
    const s31_zip_entry_t *entry = find_slot_entry(entries, entry_count, slot);
    if (!entry || entry->uncomp_size == 0u) {
        return -1;
    }
    uint8_t *buf = (uint8_t *)malloc(entry->uncomp_size);
    if (!buf) {
        return -1;
    }
    size_t got = 0u;
    if (s31_zip_extract_entry(zip_path, entry, buf, entry->uncomp_size, &got) != 0 ||
        got != entry->uncomp_size) {
        free(buf);
        return -1;
    }
    *out_buf = buf;
    if (out_len) {
        *out_len = got;
    }
    return 0;
}

/* 解码 2bpp 8x8 瓷砖（x=0 位于低 2 位，匹配 tileconv.py） */
static void pack_chr_8x8(uint8_t pix[8][8], uint16_t out[8])
{
    for (int y = 0; y < 8; ++y) {
        uint16_t val = 0u;
        for (int x = 0; x < 8; ++x) {
            val = (uint16_t)((val >> 2) | ((uint16_t)(pix[y][x] & 3u) << 14));
        }
        out[y] = val;
    }
}

/* 4096 B 标准街机 256 字块解码（pacman / galaga / digdug_pf） */
static void decode_tiles_256_std(const uint8_t *rom, uint16_t (*out)[8])
{
    for (uint16_t chr = 0u; chr < 256u; ++chr) {
        const uint8_t *d = rom + (size_t)chr * 16u;
        uint8_t pix[8][8];
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 8; ++x) {
                uint8_t byte = d[15 - x - 2 * (y & 4)];
                uint8_t c0 = (byte & (0x08u >> (y & 3))) ? 1u : 0u;
                uint8_t c1 = (byte & (0x80u >> (y & 3))) ? 2u : 0u;
                pix[y][x] = (uint8_t)(c0 + c1);
            }
        }
        pack_chr_8x8(pix, out[chr]);
    }
}

/* 2x2048 B 双平面 256 字块解码（dkong / frogger） */
static void decode_tiles_256_planar(const uint8_t *rom0, const uint8_t *rom1, uint16_t (*out)[8])
{
    for (uint16_t chr = 0u; chr < 256u; ++chr) {
        const uint8_t *d0 = rom0 + (size_t)chr * 8u;
        const uint8_t *d1 = rom1 + (size_t)chr * 8u;
        uint8_t pix[8][8];
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 8; ++x) {
                uint8_t c0 = (d0[7 - x] & (0x80u >> y)) ? 1u : 0u;
                uint8_t c1 = (d1[7 - x] & (0x80u >> y)) ? 2u : 0u;
                pix[y][x] = (uint8_t)(c0 + c1);
            }
        }
        pack_chr_8x8(pix, out[chr]);
    }
}

static void pack_sprite_2bpp_all_flips(uint8_t pix[16][16], uint32_t (*base)[16],
                                       uint16_t stride, uint16_t sprite_idx)
{
    for (int flip_x = 0; flip_x < 2; ++flip_x) {
        for (int flip_y = 0; flip_y < 2; ++flip_y) {
            int fidx = (flip_x << 1) | flip_y;
            uint32_t *dst = base[(size_t)fidx * stride + sprite_idx];
            for (int my = 0; my < 16; ++my) {
                int y = flip_y ? (15 - my) : my;
                uint32_t val = 0u;
                for (int x = 0; x < 16; ++x) {
                    if (!flip_x) {
                        val = (val >> 2) | ((uint32_t)(pix[y][x] & 3u) << 30);
                    } else {
                        val = (val << 2) | (uint32_t)(pix[y][x] & 3u);
                    }
                }
                dst[my] = val;
            }
        }
    }
}

static void decode_sprites_std(const uint8_t *rom, uint16_t count, bool pacman_shift,
                               uint32_t (*base)[16], uint16_t stride, uint16_t offset)
{
    for (uint16_t s = 0u; s < count; ++s) {
        const uint8_t *d = rom + (size_t)s * 64u;
        uint8_t pix[16][16];
        for (int y = 0; y < 16; ++y) {
            int sy = pacman_shift ? ((y + 4) & 15) : y;
            for (int x = 0; x < 16; ++x) {
                int idx = ((sy & 8) << 1) + (((x & 8) ^ 8) << 2) + (7 - (x & 7)) + 2 * (sy & 4);
                uint8_t c0 = (d[idx] & (0x08u >> (sy & 3))) ? 1u : 0u;
                uint8_t c1 = (d[idx] & (0x80u >> (sy & 3))) ? 2u : 0u;
                pix[y][x] = (uint8_t)(c0 + c1);
            }
        }
        pack_sprite_2bpp_all_flips(pix, base, stride, (uint16_t)(offset + s));
    }
}

static void fill_cmap_4(const uint8_t *cmap_rom, const uint16_t *pal, size_t pal_count,
                        uint16_t (*out)[4])
{
    for (size_t i = 0; i < 64u; ++i) {
        for (size_t k = 0; k < 4u; ++k) {
            uint8_t ci = (uint8_t)(cmap_rom[i * 4u + k] & 0x0fu);
            out[i][k] = pal[ci % pal_count];
        }
    }
}

static void fill_wavetable(const uint8_t *rom, int8_t (*out)[32])
{
    for (size_t w = 0; w < 8u; ++w) {
        for (size_t s = 0; s < 32u; ++s) {
            out[w][s] = (int8_t)((int)(rom[w * 32u + s] & 0x0fu) - 7);
        }
    }
}

static int load_pacman(const char *zip_path, const s31_zip_entry_t *entries, size_t n,
                       s31_arcade_romset_t *r)
{
    uint8_t *tiles = NULL, *sprites = NULL, *pal_r = NULL, *cmap_r = NULL, *w0 = NULL, *w1 = NULL;
    r->cpu_rom[0] = (uint8_t *)malloc(16384u);
    r->tiles = (uint16_t (*)[8])calloc(256u, sizeof(*r->tiles));
    r->sprites_2bpp = (uint32_t (*)[16])calloc(4u * 64u, sizeof(*r->sprites_2bpp));
    r->cmap_4 = (uint16_t (*)[4])calloc(64u, sizeof(*r->cmap_4));
    r->wavetable = (int8_t (*)[32])calloc(16u, sizeof(*r->wavetable));
    if (!r->cpu_rom[0] || !r->tiles || !r->sprites_2bpp || !r->cmap_4 || !r->wavetable) {
        return -1;
    }
    r->cpu_rom_len[0] = 16384u;
    r->tile_count = 256u;
    r->sprite_2bpp_stride = 64u;
    r->sprite_2bpp_count = 64u;
    r->cmap_4_count = 64u;
    r->wavetable_count = 16u;

    for (size_t i = 0; i < 4u; ++i) {
        if (extract_slot_into(zip_path, entries, n, &pacman_slots[i],
                              r->cpu_rom[0] + i * 4096u, 4096u, NULL) != 0) {
            return -1;
        }
    }
    int err = 0;
    if (extract_slot_alloc(zip_path, entries, n, &pacman_slots[4], &tiles, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &pacman_slots[5], &sprites, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &pacman_slots[6], &pal_r, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &pacman_slots[7], &cmap_r, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &pacman_slots[8], &w0, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &pacman_slots[9], &w1, NULL) != 0) {
        err = -1;
    } else {
        uint16_t pal[32];
        for (size_t i = 0; i < 32u; ++i) pal[i] = prom_color_single(pal_r[i]);
        decode_tiles_256_std(tiles, r->tiles);
        decode_sprites_std(sprites, 64u, true, r->sprites_2bpp, 64u, 0u);
        fill_cmap_4(cmap_r, pal, 16u, r->cmap_4);
        fill_wavetable(w0, r->wavetable);
        fill_wavetable(w1, r->wavetable + 8);
    }
    free(tiles);
    free(sprites);
    free(pal_r);
    free(cmap_r);
    free(w0);
    free(w1);
    return err;
}

static int load_galaga(const char *zip_path, const s31_zip_entry_t *entries, size_t n,
                       s31_arcade_romset_t *r)
{
    uint8_t *tiles = NULL, *spr0 = NULL, *spr1 = NULL, *pal_r = NULL, *cmap_t = NULL, *cmap_s = NULL, *w0 = NULL;
    r->cpu_rom[0] = (uint8_t *)malloc(16384u);
    r->cpu_rom[1] = (uint8_t *)malloc(4096u);
    r->cpu_rom[2] = (uint8_t *)malloc(4096u);
    r->tiles = (uint16_t (*)[8])calloc(256u, sizeof(*r->tiles));
    r->sprites_2bpp = (uint32_t (*)[16])calloc(4u * 128u, sizeof(*r->sprites_2bpp));
    r->cmap_4 = (uint16_t (*)[4])calloc(64u, sizeof(*r->cmap_4));
    r->cmap_sprite_4 = (uint16_t (*)[4])calloc(64u, sizeof(*r->cmap_sprite_4));
    r->wavetable = (int8_t (*)[32])calloc(8u, sizeof(*r->wavetable));
    if (!r->cpu_rom[0] || !r->cpu_rom[1] || !r->cpu_rom[2] || !r->tiles ||
        !r->sprites_2bpp || !r->cmap_4 || !r->cmap_sprite_4 || !r->wavetable) {
        return -1;
    }
    r->cpu_rom_len[0] = 16384u;
    r->cpu_rom_len[1] = 4096u;
    r->cpu_rom_len[2] = 4096u;
    r->tile_count = 256u;
    r->sprite_2bpp_stride = 128u;
    r->sprite_2bpp_count = 128u;
    r->cmap_4_count = 64u;
    r->wavetable_count = 8u;

    for (size_t i = 0; i < 4u; ++i) {
        if (extract_slot_into(zip_path, entries, n, &galaga_slots[i],
                              r->cpu_rom[0] + i * 4096u, 4096u, NULL) != 0) {
            return -1;
        }
    }
    if (extract_slot_into(zip_path, entries, n, &galaga_slots[4], r->cpu_rom[1], 4096u, NULL) != 0 ||
        extract_slot_into(zip_path, entries, n, &galaga_slots[5], r->cpu_rom[2], 4096u, NULL) != 0) {
        return -1;
    }
    /* 匹配原始 Namco Galaga Rev.B ROM 时打入快速启动补丁 */
    if (r->cpu_rom[0][0x3382] == 0x06u && r->cpu_rom[0][0x3383] == 0x0au &&
        r->cpu_rom[0][0x3384] == 0xd9u && r->cpu_rom[0][0x348a] == 0x1eu &&
        r->cpu_rom[0][0x352b] == 0xe5u) {
        r->cpu_rom[0][0x3382] = 0xc3u;
        r->cpu_rom[0][0x3383] = 0x35u;
        r->cpu_rom[0][0x3384] = 0x34u;
        r->cpu_rom[0][0x348a] = 0x01u;
        r->cpu_rom[0][0x352b] = 0xc9u;
    }

    int err = 0;
    if (extract_slot_alloc(zip_path, entries, n, &galaga_slots[6], &tiles, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &galaga_slots[7], &spr0, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &galaga_slots[8], &spr1, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &galaga_slots[9], &pal_r, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &galaga_slots[10], &cmap_t, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &galaga_slots[11], &cmap_s, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &galaga_slots[12], &w0, NULL) != 0) {
        err = -1;
    } else {
        uint16_t pal[32];
        for (size_t i = 0; i < 32u; ++i) pal[i] = prom_color_single(pal_r[i]);
        decode_tiles_256_std(tiles, r->tiles);
        decode_sprites_std(spr0, 64u, false, r->sprites_2bpp, 128u, 0u);
        decode_sprites_std(spr1, 64u, false, r->sprites_2bpp, 128u, 64u);
        fill_cmap_4(cmap_t, pal + 16, 16u, r->cmap_4);
        fill_cmap_4(cmap_s, pal, 16u, r->cmap_sprite_4);
        fill_wavetable(w0, r->wavetable);
    }
    free(tiles);
    free(spr0);
    free(spr1);
    free(pal_r);
    free(cmap_t);
    free(cmap_s);
    free(w0);
    return err;
}

static int load_dkong(const char *zip_path, const s31_zip_entry_t *entries, size_t n,
                      s31_arcade_romset_t *r)
{
    uint8_t *t0 = NULL, *t1 = NULL, *sp[4] = {NULL, NULL, NULL, NULL};
    uint8_t *pal0 = NULL, *pal1 = NULL, *cmap_r = NULL;
    r->cpu_rom[0] = (uint8_t *)malloc(16384u);
    r->cpu_rom[1] = (uint8_t *)malloc(4096u);
    r->tiles = (uint16_t (*)[8])calloc(256u, sizeof(*r->tiles));
    r->sprites_2bpp = (uint32_t (*)[16])calloc(4u * 128u, sizeof(*r->sprites_2bpp));
    r->dkong_cmap = (uint16_t (*)[256][4])calloc(4u, sizeof(*r->dkong_cmap));
    r->dkong_cmap_sprite = (uint16_t (*)[16][4])calloc(4u, sizeof(*r->dkong_cmap_sprite));
    if (!r->cpu_rom[0] || !r->cpu_rom[1] || !r->tiles || !r->sprites_2bpp ||
        !r->dkong_cmap || !r->dkong_cmap_sprite) {
        return -1;
    }
    r->cpu_rom_len[0] = 16384u;
    r->cpu_rom_len[1] = 4096u;
    r->tile_count = 256u;
    r->sprite_2bpp_stride = 128u;
    r->sprite_2bpp_count = 128u;

    for (size_t i = 0; i < 4u; ++i) {
        if (extract_slot_into(zip_path, entries, n, &dkong_slots[i],
                              r->cpu_rom[0] + i * 4096u, 4096u, NULL) != 0) {
            return -1;
        }
    }
    for (size_t i = 0; i < 2u; ++i) {
        if (extract_slot_into(zip_path, entries, n, &dkong_slots[4u + i],
                              r->cpu_rom[1] + i * 2048u, 2048u, NULL) != 0) {
            return -1;
        }
    }
    int err = 0;
    if (extract_slot_alloc(zip_path, entries, n, &dkong_slots[6], &t0, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &dkong_slots[7], &t1, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &dkong_slots[8], &sp[0], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &dkong_slots[9], &sp[1], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &dkong_slots[10], &sp[2], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &dkong_slots[11], &sp[3], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &dkong_slots[12], &pal0, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &dkong_slots[13], &pal1, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &dkong_slots[14], &cmap_r, NULL) != 0) {
        err = -1;
    } else {
        uint16_t pal[256];
        for (size_t i = 0; i < 256u; ++i) pal[i] = prom_color_dkong(pal0[i], pal1[i]);
        decode_tiles_256_planar(t0, t1, r->tiles);
        for (uint16_t s = 0u; s < 128u; ++s) {
            uint8_t pix[16][16];
            for (int y = 0; y < 16; ++y) {
                for (int x = 0; x < 16; ++x) {
                    uint8_t c0 = (sp[y / 8][(size_t)s * 16u + (15 - x)] & (0x80u >> (y & 7))) ? 1u : 0u;
                    uint8_t c1 = (sp[y / 8 + 2][(size_t)s * 16u + (15 - x)] & (0x80u >> (y & 7))) ? 2u : 0u;
                    pix[y][x] = (uint8_t)(c0 + c1);
                }
            }
            pack_sprite_2bpp_all_flips(pix, r->sprites_2bpp, 128u, s);
        }
        for (size_t s = 0; s < 4u; ++s) {
            for (size_t i = 0; i < 256u; ++i) {
                uint8_t idx = (uint8_t)((cmap_r[i] & 0x0fu) + 16u * s);
                for (size_t k = 0; k < 4u; ++k) {
                    r->dkong_cmap[s][i][k] = pal[idx * 4u + k];
                }
            }
            for (size_t i = 0; i < 16u; ++i) {
                uint8_t idx = (uint8_t)(i + 16u * s);
                for (size_t k = 0; k < 4u; ++k) {
                    r->dkong_cmap_sprite[s][i][k] = pal[idx * 4u + k];
                }
            }
        }
    }
    free(t0);
    free(t1);
    for (size_t i = 0; i < 4u; ++i) free(sp[i]);
    free(pal0);
    free(pal1);
    free(cmap_r);
    return err;
}

static int load_frogger(const char *zip_path, const s31_zip_entry_t *entries, size_t n,
                        s31_arcade_romset_t *r)
{
    static const uint8_t swapped_sig[8] = {0x05u, 0x00u, 0x22u, 0x00u, 0x40u, 0xc3u, 0x0bu, 0x02u};
    uint8_t *g0 = NULL, *g1 = NULL, *pal_r = NULL;
    r->cpu_rom[0] = (uint8_t *)malloc(12288u);
    r->cpu_rom[1] = (uint8_t *)malloc(6144u);
    r->tiles = (uint16_t (*)[8])calloc(256u, sizeof(*r->tiles));
    r->sprites_2bpp = (uint32_t (*)[16])calloc(4u * 64u, sizeof(*r->sprites_2bpp));
    r->cmap_4 = (uint16_t (*)[4])calloc(8u, sizeof(*r->cmap_4));
    if (!r->cpu_rom[0] || !r->cpu_rom[1] || !r->tiles || !r->sprites_2bpp || !r->cmap_4) {
        return -1;
    }
    r->cpu_rom_len[0] = 12288u;
    r->cpu_rom_len[1] = 6144u;
    r->tile_count = 256u;
    r->sprite_2bpp_stride = 64u;
    r->sprite_2bpp_count = 64u;
    r->cmap_4_count = 8u;

    for (size_t i = 0; i < 3u; ++i) {
        if (extract_slot_into(zip_path, entries, n, &frogger_slots[i],
                              r->cpu_rom[0] + i * 4096u, 4096u, NULL) != 0 ||
            extract_slot_into(zip_path, entries, n, &frogger_slots[3u + i],
                              r->cpu_rom[1] + i * 2048u, 2048u, NULL) != 0) {
            return -1;
        }
    }
    if (memcmp(r->cpu_rom[1], swapped_sig, sizeof(swapped_sig)) == 0) {
        for (size_t i = 0; i < 2048u; ++i) {
            r->cpu_rom[1][i] = bit01_swap(r->cpu_rom[1][i]);
        }
    }

    int err = 0;
    if (extract_slot_alloc(zip_path, entries, n, &frogger_slots[6], &g0, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &frogger_slots[7], &g1, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &frogger_slots[8], &pal_r, NULL) != 0) {
        err = -1;
    } else {
        bool swap_gfx = true;
        for (size_t i = 0; i < 16u; ++i) {
            if (bit01_swap(g0[i]) != g1[i]) {
                swap_gfx = false;
                break;
            }
        }
        if (swap_gfx) {
            for (size_t i = 0; i < 2048u; ++i) g0[i] = bit01_swap(g0[i]);
        }
        decode_tiles_256_planar(g0, g1, r->tiles);
        for (uint16_t s = 0u; s < 64u; ++s) {
            const uint8_t *d0 = g0 + (size_t)s * 32u;
            const uint8_t *d1 = g1 + (size_t)s * 32u;
            uint8_t pix[16][16];
            for (int y = 0; y < 16; ++y) {
                for (int x = 0; x < 16; ++x) {
                    int ym = (y & 7) | ((x & 8) ^ 8);
                    int xm = (x & 7) | (y & 8);
                    int bidx = (xm ^ 7) + ((ym & 8) << 1);
                    uint8_t c0 = (d0[bidx] & (0x80u >> (ym & 7))) ? 1u : 0u;
                    uint8_t c1 = (d1[bidx] & (0x80u >> (ym & 7))) ? 2u : 0u;
                    pix[y][x] = (uint8_t)(c0 + c1);
                }
            }
            pack_sprite_2bpp_all_flips(pix, r->sprites_2bpp, 64u, s);
        }
        for (size_t idx = 0; idx < 8u; ++idx) {
            for (size_t k = 0; k < 4u; ++k) {
                r->cmap_4[idx][k] = prom_color_single(pal_r[idx * 4u + k]);
            }
        }
    }
    free(g0);
    free(g1);
    free(pal_r);
    return err;
}

static int load_digdug(const char *zip_path, const s31_zip_entry_t *entries, size_t n,
                       s31_arcade_romset_t *r)
{
    uint8_t *fg_r = NULL, *bg_r = NULL, *sp[4] = {NULL, NULL, NULL, NULL};
    uint8_t *pal_r = NULL, *cm_t = NULL, *cm_s = NULL, *w0 = NULL, *w1 = NULL;
    r->cpu_rom[0] = (uint8_t *)malloc(16384u);
    r->cpu_rom[1] = (uint8_t *)malloc(8192u);
    r->cpu_rom[2] = (uint8_t *)malloc(4096u);
    r->playfield = (uint8_t *)malloc(4096u);
    r->fg_tiles = (uint16_t (*)[8])calloc(128u, sizeof(*r->fg_tiles));
    r->tiles = (uint16_t (*)[8])calloc(256u, sizeof(*r->tiles));
    r->sprites_2bpp = (uint32_t (*)[16])calloc(4u * 256u, sizeof(*r->sprites_2bpp));
    r->cmap_4 = (uint16_t (*)[4])calloc(64u, sizeof(*r->cmap_4));
    r->cmap_sprite_4 = (uint16_t (*)[4])calloc(64u, sizeof(*r->cmap_sprite_4));
    r->digdug_direct_cmap = (uint16_t *)calloc(32u, sizeof(uint16_t));
    r->wavetable = (int8_t (*)[32])calloc(16u, sizeof(*r->wavetable));
    if (!r->cpu_rom[0] || !r->cpu_rom[1] || !r->cpu_rom[2] || !r->playfield ||
        !r->fg_tiles || !r->tiles || !r->sprites_2bpp || !r->cmap_4 ||
        !r->cmap_sprite_4 || !r->digdug_direct_cmap || !r->wavetable) {
        return -1;
    }
    r->cpu_rom_len[0] = 16384u;
    r->cpu_rom_len[1] = 8192u;
    r->cpu_rom_len[2] = 4096u;
    r->fg_tile_count = 128u;
    r->tile_count = 256u;
    r->sprite_2bpp_stride = 256u;
    r->sprite_2bpp_count = 256u;
    r->cmap_4_count = 64u;
    r->wavetable_count = 16u;

    for (size_t i = 0; i < 4u; ++i) {
        if (extract_slot_into(zip_path, entries, n, &digdug_slots[i],
                              r->cpu_rom[0] + i * 4096u, 4096u, NULL) != 0) {
            return -1;
        }
    }
    for (size_t i = 0; i < 2u; ++i) {
        if (extract_slot_into(zip_path, entries, n, &digdug_slots[4u + i],
                              r->cpu_rom[1] + i * 4096u, 4096u, NULL) != 0) {
            return -1;
        }
    }
    if (extract_slot_into(zip_path, entries, n, &digdug_slots[6], r->cpu_rom[2], 4096u, NULL) != 0 ||
        extract_slot_into(zip_path, entries, n, &digdug_slots[7], r->playfield, 4096u, NULL) != 0) {
        return -1;
    }

    int err = 0;
    if (extract_slot_alloc(zip_path, entries, n, &digdug_slots[8], &fg_r, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &digdug_slots[9], &bg_r, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &digdug_slots[10], &sp[0], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &digdug_slots[11], &sp[1], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &digdug_slots[12], &sp[2], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &digdug_slots[13], &sp[3], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &digdug_slots[14], &pal_r, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &digdug_slots[15], &cm_t, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &digdug_slots[16], &cm_s, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &digdug_slots[17], &w0, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &digdug_slots[18], &w1, NULL) != 0) {
        err = -1;
    } else {
        uint16_t pal[32];
        for (size_t i = 0; i < 32u; ++i) {
            pal[i] = prom_color_single(pal_r[i]);
            r->digdug_direct_cmap[i] = pal[i];
        }
        for (uint16_t chr = 0u; chr < 128u; ++chr) {
            const uint8_t *d = fg_r + (size_t)chr * 8u;
            uint8_t pix[8][8];
            for (int y = 0; y < 8; ++y) {
                for (int x = 0; x < 8; ++x) {
                    pix[y][x] = (d[7 - x] & (0x01u << y)) ? 3u : 0u;
                }
            }
            pack_chr_8x8(pix, r->fg_tiles[chr]);
        }
        decode_tiles_256_std(bg_r, r->tiles);
        for (size_t part = 0; part < 4u; ++part) {
            decode_sprites_std(sp[part], 64u, false, r->sprites_2bpp, 256u, (uint16_t)(part * 64u));
        }
        fill_cmap_4(cm_t, pal, 16u, r->cmap_4);
        fill_cmap_4(cm_s, pal + 16, 16u, r->cmap_sprite_4);
        fill_wavetable(w0, r->wavetable);
        fill_wavetable(w1, r->wavetable + 8);
    }
    free(fg_r);
    free(bg_r);
    for (size_t i = 0; i < 4u; ++i) free(sp[i]);
    free(pal_r);
    free(cm_t);
    free(cm_s);
    free(w0);
    free(w1);
    return err;
}

static int load_1942(const char *zip_path, const s31_zip_entry_t *entries, size_t n,
                     s31_arcade_romset_t *r)
{
    uint8_t *fg_r = NULL, *bp[6] = {NULL};
    uint8_t *sp_l[2] = {NULL, NULL}, *sp_h[2] = {NULL, NULL};
    uint8_t *pr[3] = {NULL, NULL, NULL}, *cm_fg = NULL;
    uint8_t *tm[3] = {NULL, NULL, NULL}, *cm_sp = NULL;

    r->cpu_rom[0] = (uint8_t *)malloc(32768u);
    r->cpu_rom[1] = (uint8_t *)malloc(16384u);
    r->bank_rom[0] = (uint8_t *)malloc(16384u);
    r->bank_rom[1] = (uint8_t *)malloc(16384u);
    r->bank_rom[2] = (uint8_t *)malloc(16384u);
    r->fg_tiles = (uint16_t (*)[8])calloc(512u, sizeof(*r->fg_tiles));
    r->tiles_1942_bg = (uint32_t (*)[32])calloc(4u * 512u, sizeof(*r->tiles_1942_bg));
    r->sprites_1942 = (uint32_t (*)[32])calloc(512u, sizeof(*r->sprites_1942));
    r->cmap_4 = (uint16_t (*)[4])calloc(64u, sizeof(*r->cmap_4));
    r->cmap_sprite_4 = (uint16_t (*)[4])calloc(64u, sizeof(*r->cmap_sprite_4));
    r->cmap_1942_bg = (uint16_t (*)[32][8])calloc(16u, sizeof(*r->cmap_1942_bg));
    if (!r->cpu_rom[0] || !r->cpu_rom[1] || !r->bank_rom[0] || !r->bank_rom[1] ||
        !r->bank_rom[2] || !r->fg_tiles || !r->tiles_1942_bg || !r->sprites_1942 ||
        !r->cmap_4 || !r->cmap_sprite_4 || !r->cmap_1942_bg) {
        return -1;
    }
    r->cpu_rom_len[0] = 32768u;
    r->cpu_rom_len[1] = 16384u;
    r->bank_rom_len[0] = 16384u;
    r->bank_rom_len[2] = 16384u;
    r->fg_tile_count = 512u;
    r->cmap_4_count = 64u;

    memset(r->bank_rom[1], 0xff, 16384u);
    if (extract_slot_into(zip_path, entries, n, &m1942_slots[0], r->cpu_rom[0], 16384u, NULL) != 0 ||
        extract_slot_into(zip_path, entries, n, &m1942_slots[1], r->cpu_rom[0] + 16384u, 16384u, NULL) != 0 ||
        extract_slot_into(zip_path, entries, n, &m1942_slots[2], r->bank_rom[0], 16384u, NULL) != 0 ||
        extract_slot_into(zip_path, entries, n, &m1942_slots[3], r->bank_rom[1], 16384u, &r->bank_rom_len[1]) != 0 ||
        extract_slot_into(zip_path, entries, n, &m1942_slots[4], r->bank_rom[2], 16384u, NULL) != 0 ||
        extract_slot_into(zip_path, entries, n, &m1942_slots[5], r->cpu_rom[1], 16384u, NULL) != 0) {
        return -1;
    }

    int err = 0;
    if (extract_slot_alloc(zip_path, entries, n, &m1942_slots[6], &fg_r, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[7], &bp[0], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[8], &bp[1], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[9], &bp[2], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[10], &bp[3], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[11], &bp[4], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[12], &bp[5], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[13], &sp_l[0], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[14], &sp_l[1], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[15], &sp_h[0], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[16], &sp_h[1], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[17], &pr[0], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[18], &pr[1], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[19], &pr[2], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[20], &cm_fg, NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[21], &tm[0], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[22], &tm[1], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[23], &tm[2], NULL) != 0 ||
        extract_slot_alloc(zip_path, entries, n, &m1942_slots[24], &cm_sp, NULL) != 0) {
        err = -1;
    } else {
        uint16_t pal[256];
        for (size_t i = 0; i < 256u; ++i) {
            pal[i] = pack_rgb565((uint16_t)((pr[0][i] & 0x0fu) << 1),
                                 (uint16_t)((pr[1][i] & 0x0fu) << 2),
                                 (uint16_t)((pr[2][i] & 0x0fu) << 1));
        }
        /* 前景 512 字符（2bpp 8x8） */
        for (uint16_t chr = 0u; chr < 512u; ++chr) {
            const uint8_t *d = fg_r + (size_t)chr * 16u;
            uint8_t pix[8][8];
            for (int y = 0; y < 8; ++y) {
                for (int x = 0; x < 8; ++x) {
                    uint8_t byte = d[2 * x + (y < 4 ? 1 : 0)];
                    uint8_t c0 = (byte & (0x10u << (y & 3))) ? 1u : 0u;
                    uint8_t c1 = (byte & (0x01u << (y & 3))) ? 2u : 0u;
                    pix[y][x] = (uint8_t)(c0 + c1);
                }
            }
            pack_chr_8x8(pix, r->fg_tiles[chr]);
        }
        /* 背景 512 大砖（3bpp 16x16，预生成 4 种翻转） */
        for (uint16_t tidx = 0u; tidx < 512u; ++tidx) {
            size_t part = tidx < 256u ? 0u : 1u;
            size_t off = (size_t)(tidx & 255u) * 32u;
            const uint8_t *p0 = bp[part] + off;
            const uint8_t *p1 = bp[part + 2u] + off;
            const uint8_t *p2 = bp[part + 4u] + off;
            uint8_t pix[16][16];
            for (int y = 0; y < 16; ++y) {
                for (int x = 0; x < 16; ++x) {
                    uint8_t bit = (uint8_t)(1u << (y & 7));
                    int byte = x + ((y / 8) ? 0 : 16);
                    uint8_t v0 = (p0[byte] & bit) ? 4u : 0u;
                    uint8_t v1 = (p1[byte] & bit) ? 2u : 0u;
                    uint8_t v2 = (p2[byte] & bit) ? 1u : 0u;
                    pix[y][x] = (uint8_t)(v0 + v1 + v2);
                }
            }
            for (int hflip = 0; hflip < 2; ++hflip) {
                for (int vflip = 0; vflip < 2; ++vflip) {
                    int fidx = (hflip << 1) | vflip;
                    uint32_t *dst = r->tiles_1942_bg[(size_t)fidx * 512u + tidx];
                    for (int my = 0; my < 16; ++my) {
                        int y = vflip ? (15 - my) : my;
                        uint32_t lo = 0u, hi = 0u;
                        for (int mx = 0; mx < 8; ++mx) {
                            int x = hflip ? (15 - mx) : mx;
                            lo = (lo >> 4) | ((uint32_t)(pix[y][x] & 0x0fu) << 28);
                        }
                        for (int mx = 8; mx < 16; ++mx) {
                            int x = hflip ? (15 - mx) : mx;
                            hi = (hi >> 4) | ((uint32_t)(pix[y][x] & 0x0fu) << 28);
                        }
                        dst[my * 2] = lo;
                        dst[my * 2 + 1] = hi;
                    }
                }
            }
        }
        /* 精灵 512 个（4bpp 16x16） */
        for (uint16_t s = 0u; s < 512u; ++s) {
            size_t part = s < 256u ? 0u : 1u;
            size_t off = (size_t)(s & 255u) * 64u;
            const uint8_t *dl = sp_l[part] + off;
            const uint8_t *dh = sp_h[part] + off;
            uint8_t pix[16][16];
            for (int y = 0; y < 16; ++y) {
                for (int x = 0; x < 16; ++x) {
                    int byte = 2 * x + (((15 - y) & 4) >> 2) + (((15 - y) & 8) << 2);
                    int bit = (15 - y) & 3;
                    uint8_t c0 = (dl[byte] & (0x80u >> bit)) ? 1u : 0u;
                    uint8_t c1 = (dl[byte] & (0x08u >> bit)) ? 2u : 0u;
                    uint8_t c2 = (dh[byte] & (0x80u >> bit)) ? 4u : 0u;
                    uint8_t c3 = (dh[byte] & (0x08u >> bit)) ? 8u : 0u;
                    pix[y][x] = (uint8_t)(c0 + c1 + c2 + c3);
                }
            }
            uint32_t *dst = r->sprites_1942[s];
            for (int y = 0; y < 16; ++y) {
                uint32_t lo = 0u, hi = 0u;
                for (int x = 0; x < 8; ++x) lo = (lo >> 4) | ((uint32_t)pix[y][x] << 28);
                for (int x = 8; x < 16; ++x) hi = (hi >> 4) | ((uint32_t)pix[y][x] << 28);
                dst[y * 2] = lo;
                dst[y * 2 + 1] = hi;
            }
        }
        /* 字符 / 背景 / 精灵三套调色映射表 */
        fill_cmap_4(cm_fg, pal + 128, 16u, r->cmap_4);
        fill_cmap_4(cm_sp, pal + 64, 16u, r->cmap_sprite_4);
        uint8_t bg_map[256];
        for (size_t i = 0; i < 256u; ++i) {
            bg_map[i] = (uint8_t)((tm[1][i] + 16u * (tm[2][i] & 3u)) & 0xffu);
        }
        for (size_t tab = 0; tab < 16u; ++tab) {
            for (size_t idx = 0; idx < 32u; ++idx) {
                for (size_t k = 0; k < 8u; ++k) {
                    uint8_t c = (uint8_t)(tm[0][idx * 8u + k] & 0x0fu);
                    r->cmap_1942_bg[tab][idx][k] = pal[bg_map[tab * 16u + c]];
                }
            }
        }
    }

    free(fg_r);
    for (size_t i = 0; i < 6u; ++i) free(bp[i]);
    for (size_t i = 0; i < 2u; ++i) { free(sp_l[i]); free(sp_h[i]); }
    for (size_t i = 0; i < 3u; ++i) { free(pr[i]); free(tm[i]); }
    free(cm_fg);
    free(cm_sp);
    return err;
}

int s31_arcade_load_romset(const char *zip_path, s31_arcade_machine_t machine,
                           s31_arcade_romset_t *out)
{
    if (!zip_path || !out || machine == S31_ARCADE_NONE) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    out->machine = machine;

    s31_zip_entry_t *entries = (s31_zip_entry_t *)malloc(sizeof(*entries) * ARCADE_ZIP_MAX_ENTRIES);
    if (!entries) {
        return -1;
    }
    size_t total = 0u;
    if (s31_zip_list_file(zip_path, entries, ARCADE_ZIP_MAX_ENTRIES, &total) != 0) {
        free(entries);
        return -1;
    }
    size_t avail = total < ARCADE_ZIP_MAX_ENTRIES ? total : ARCADE_ZIP_MAX_ENTRIES;

    int rc = -1;
    switch (machine) {
    case S31_ARCADE_PACMAN:
        rc = load_pacman(zip_path, entries, avail, out);
        break;
    case S31_ARCADE_GALAGA:
        rc = load_galaga(zip_path, entries, avail, out);
        break;
    case S31_ARCADE_DKONG:
        rc = load_dkong(zip_path, entries, avail, out);
        break;
    case S31_ARCADE_FROGGER:
        rc = load_frogger(zip_path, entries, avail, out);
        break;
    case S31_ARCADE_DIGDUG:
        rc = load_digdug(zip_path, entries, avail, out);
        break;
    case S31_ARCADE_1942:
        rc = load_1942(zip_path, entries, avail, out);
        break;
    default:
        break;
    }
    free(entries);
    if (rc != 0) {
        s31_arcade_free_romset(out);
    }
    return rc;
}

void s31_arcade_free_romset(s31_arcade_romset_t *romset)
{
    if (!romset) return;
    for (size_t i = 0; i < 3u; ++i) {
        free(romset->cpu_rom[i]);
        free(romset->bank_rom[i]);
    }
    free(romset->playfield);
    free(romset->fg_tiles);
    free(romset->tiles);
    free(romset->sprites_2bpp);
    free(romset->tiles_1942_bg);
    free(romset->sprites_1942);
    free(romset->cmap_4);
    free(romset->cmap_sprite_4);
    free(romset->dkong_cmap);
    free(romset->dkong_cmap_sprite);
    free(romset->digdug_direct_cmap);
    free(romset->cmap_1942_bg);
    free(romset->wavetable);
    memset(romset, 0, sizeof(*romset));
}
