/*
 * Loading a set: the ROM files into their regions as MAME's ROM loader puts
 * them (capcom/cps1.cpp's ROM_START blocks, license BSD-3-Clause, Paul
 * Leaman), then the parts the machine runs from.
 *
 *   - The 68000's program: the region as MAME has it before its byte order is
 *     fixed (big-endian words: ROM_LOAD16_BYTE a byte every 2,
 *     ROM_LOAD16_WORD as it is, ROM_LOAD16_WORD_SWAP each pair swapped),
 *     made 16-bit words in the host's order.
 *   - The graphics: ROM_LOAD64_WORD puts 2 bytes, ROM_LOAD64_BYTE 1, of every
 *     8; 8 bytes are a row of 16 pixels in four bit planes: bytes 0-3 the
 *     left 8 pixels, bytes 4-7 the right 8, the pen's bit 3 in byte 3 down
 *     to bit 0 in byte 0, the leftmost pixel in bit 7 (MAME's cps1_layout*:
 *     planes 24, 16, 8, 0). Each group of 4 bytes becomes, in place, a
 *     32-bit word of 8 pixels, 4 bits each, the leftmost in the low nibble.
 *     An 8x8 tile is 8 rows of 8 bytes (the left or the right half of each:
 *     its gfx set), a 16x16 one 16 rows, a 32x32 one 32 rows of 16 bytes.
 *   - The Z80's region with ROM_CONTINUE, and the OKI6295's samples, as they
 *     are.
 *
 * All the regions are allocated at once and filled in one pass over the
 * set's files; a file that is not placed as it is (the interleaved ones,
 * ROM_CONTINUE) is spread into its region a piece at a time as it is
 * inflated (romload.c), with no buffer for the whole file: the largest sets
 * only just fit PSRAM.
 */
#include "cps_internal.h"

#include <stdlib.h>

typedef struct
{
    const cps_set_info_t *s;
    uint8_t *region[CPS_R_COUNT];
    uint32_t size[CPS_R_COUNT];
    uint32_t win[CPS_R_COUNT]; /* the region's first byte held (cps_load_window) */
    int failed;
} load_ctx_t;

/* where a file goes: straight into its region, or the staging buffer */
static int direct(const cps_romfile_t *f)
{
    return (f->kind == CPS_LD_BYTE || f->kind == CPS_LD_16WORD) && f->len1 == f->size;
}

/* the bytes of the region n bytes of a file reach, from where they go */
static uint32_t reach(const cps_romfile_t *f, uint32_t n)
{
    switch (f->kind)
    {
    case CPS_LD_16BYTE:
        return 2 * n - 1;
    case CPS_LD_64WORD:
        return 4 * n - 6;
    case CPS_LD_64BYTE:
        return 8 * n - 7;
    default:
        return n;
    }
}

/* the bytes of the region a file reaches past its offset; its rest after a
 * ROM_CONTINUE (cont) is checked on its own */
static uint32_t span(const cps_romfile_t *f)
{
    return reach(f, f->len1 < f->size ? f->len1 : f->size);
}

static uint8_t *dest(void *arg, int i)
{
    load_ctx_t *c = (load_ctx_t *)arg;
    const cps_romfile_t *f = &c->s->files[i];
    uint8_t *r = c->region[f->region];
    if (!r)
        return NULL;
    const uint32_t w = c->win[f->region];
    if (f->offset < w || f->offset - w + span(f) > c->size[f->region] ||
        (f->len1 < f->size && f->cont != CPS_LD_IGNORE &&
         (f->cont < w || f->cont - w + reach(f, f->size - f->len1) > c->size[f->region])))
    {
        c->failed = 1; /* a table error, or a file across the window's edge */
        return NULL;
    }
    return direct(f) ? r + (f->offset - w) : CPS_LOAD_STREAM;
}

/* bytes ofs..ofs+n-1 of a file that is not placed as it is, into its region */
static void put(void *arg, int i, uint32_t ofs, const uint8_t *s, uint32_t n)
{
    load_ctx_t *c = (load_ctx_t *)arg;
    const cps_romfile_t *f = &c->s->files[i];
    uint8_t *const base = c->region[f->region];
    uint8_t *r = base + (f->offset - c->win[f->region]);
    const uint32_t end = ofs + n;
    s -= ofs; /* s[k]: byte k of the file */
    switch (f->kind)
    {
    case CPS_LD_BYTE: /* with ROM_CONTINUE, or the rest ignored (ROM_IGNORE) */
        for (uint32_t k = ofs; k < end; k++)
            if (k < f->len1)
                r[k] = s[k];
            else if (f->cont != CPS_LD_IGNORE)
                base[f->cont - c->win[f->region] + (k - f->len1)] = s[k];
        break;
    case CPS_LD_16BYTE:
        for (uint32_t k = ofs; k < end; k++)
            r[2 * k] = s[k];
        break;
    case CPS_LD_16WORD_SWAP:
        for (uint32_t k = ofs; k < end; k++)
            r[k ^ 1] = s[k];
        break;
    case CPS_LD_64WORD: /* the rest after a ROM_CONTINUE as the first part, from cont */
        for (uint32_t k = ofs; k < end; k++)
            if (k < f->len1)
                r[4 * (k & ~1u) + (k & 1)] = s[k];
            else
            {
                const uint32_t j = k - f->len1;
                base[f->cont - c->win[f->region] + 4 * (j & ~1u) + (j & 1)] = s[k];
            }
        break;
    case CPS_LD_64BYTE:
        for (uint32_t k = ofs; k < end; k++)
            r[8 * k] = s[k];
        break;
    }
}

/* the bytes of a region (part of it in a window) made what the machine runs
 * from: the program's words to the host's order, the graphics decoded */
static void finish(const cps_hw_t *hw, int r, uint8_t *p, uint32_t from, uint32_t size);

/* 8 bits of a plane, the leftmost pixel in bit 7, spread to bit 0 of 8
 * nibbles, the leftmost in the low one */
static uint32_t spread_bits(unsigned b)
{
    uint32_t w = 0;
    for (int x = 0; x < 8; x++)
        if (b & (0x80u >> x))
            w |= 1u << (4 * x);
    return w;
}

/* the graphics, each group of 4 bytes (planes 0-3) to a word of 8 pixels, in
 * place */
static void decode_gfx(uint8_t *g, uint32_t size)
{
    uint32_t lut[256];
    for (unsigned b = 0; b < 256; b++)
        lut[b] = spread_bits(b);
    uint32_t *w = (uint32_t *)g;
    for (uint32_t k = 0; k < size / 4; k++)
    {
        const uint8_t *p = g + 4 * k;
        w[k] = lut[p[0]] | lut[p[1]] << 1 | lut[p[2]] << 2 | lut[p[3]] << 3;
    }
}

/* Pang! 3's program (MAME's init_pang3): from 0x80000 the low byte of each
 * word encrypted; p holds the region's bytes from `from`, words in the host's
 * order */
static void decrypt_pang3(uint8_t *p, uint32_t from, uint32_t size)
{
    uint16_t *w = (uint16_t *)p;
    for (uint32_t a = from < 0x80000 ? 0x80000 : from; a + 1 < from + size && a < 0x100000; a += 2)
    {
        const unsigned src = w[(a - from) / 2];
        unsigned dst = src & 0xff00;
        if (src & 0x01)
            dst ^= 0x04;
        if (src & 0x02)
            dst ^= 0x21;
        if (src & 0x04)
            dst ^= 0x01;
        if (~src & 0x08)
            dst ^= 0x50;
        if (src & 0x10)
            dst ^= 0x40;
        if (src & 0x20)
            dst ^= 0x06;
        if (src & 0x40)
            dst ^= 0x08;
        if (~src & 0x80)
            dst ^= 0x88;
        w[(a - from) / 2] = (uint16_t)dst;
    }
}

/* p: the region's bytes from `from` (a window), size of them */
static void finish(const cps_hw_t *hw, int r, uint8_t *p, uint32_t from, uint32_t size)
{
    if (r == CPS_R_MAIN)
    {
        for (uint32_t k = 0; k + 1 < size; k += 2)
        {
            const uint8_t t = p[k];
            p[k] = p[k + 1];
            p[k + 1] = t;
        }
        if (hw->crypt == CPS_CRYPT_PANG3)
            decrypt_pang3(p, from, size);
    }
    else if (r == CPS_R_GFX)
    {
        /* MAME's ROM_FILL, after the files (Gulun.Pa!'s patch of a bad dump) */
        for (uint32_t k = 0; k < hw->fill_len; k++)
            if (hw->fill_ofs + k >= from && hw->fill_ofs + k < from + size)
                p[hw->fill_ofs + k - from] = hw->fill_val;
        decode_gfx(p, size);
    }
}

/* the part each region is: a set has the OKI6295's samples or the QSound's,
 * never both */
static const uint8_t region_part[CPS_R_COUNT] = {
    [CPS_R_MAIN] = CPS_P_MAIN, [CPS_R_GFX] = CPS_P_GFX,    [CPS_R_AUDIO] = CPS_P_AUDIO,
    [CPS_R_OKI] = CPS_P_OKI,   [CPS_R_QSOUND] = CPS_P_OKI, [CPS_R_DSP] = CPS_P_DSP,
    [CPS_R_NVRAM] = CPS_P_NVRAM,
};

uint32_t cps_part_size(cps_set_id_t set, int v, cps_part_t part)
{
    const cps_hw_t *hw = &cps_sets[set].hw[v];
    for (int r = 0; r < CPS_R_COUNT; r++)
        if (region_part[r] == (uint8_t)part && hw->region_size[r])
            return hw->region_size[r];
    return 0;
}

cps_files_t cps_parts_files(cps_set_id_t set, int v, unsigned part_mask)
{
    const cps_set_info_t *s = &cps_sets[set];
    const cps_files_t all = cps_variant_files(set, v);
    cps_files_t mk = 0;
    for (int i = 0; i < s->nfiles; i++)
        if ((all >> i & 1) && (part_mask >> region_part[s->files[i].region] & 1))
            mk |= (cps_files_t)1 << i;
    return mk;
}

cps_files_t cps_load(cps_set_id_t set, int v, const cps_io_t *io, const char *dir, void *(*alloc)(uint32_t),
                     void (*free_fn)(void *), const uint8_t **parts, uint32_t *part_sizes)
{
    return cps_load_parts(set, v, io, dir, alloc, free_fn, (1u << CPS_P_COUNT) - 1, parts, part_sizes);
}

cps_files_t cps_load_parts(cps_set_id_t set, int v, const cps_io_t *io, const char *dir, void *(*alloc)(uint32_t),
                           void (*free_fn)(void *), unsigned part_mask, const uint8_t **parts, uint32_t *part_sizes)
{
    const cps_set_info_t *s = &cps_sets[set];
    const cps_hw_t *hw = &s->hw[v];
    load_ctx_t c;
    memset(&c, 0, sizeof(c));
    c.s = s;
    for (int p = 0; p < CPS_P_COUNT; p++)
    {
        parts[p] = NULL;
        part_sizes[p] = 0;
    }
    const cps_files_t want = cps_parts_files(set, v, part_mask);
    cps_files_t got = 0;

    for (int r = 0; r < CPS_R_COUNT; r++)
    {
        c.size[r] = hw->region_size[r];
        if (!c.size[r] || !(part_mask >> region_part[r] & 1))
            continue;
        c.region[r] = (uint8_t *)alloc(c.size[r]);
        if (!c.region[r])
            goto fail;
        memset(c.region[r], (hw->erase_ff >> r & 1) ? 0xff : 0x00, c.size[r]);
    }
    got = cps_load_files(set, want, io, dir, dest, put, NULL, &c);
    if (c.failed)
        goto fail;
    if (got != want)
        goto out;

    for (int r = 0; r < CPS_R_COUNT; r++)
        if (c.region[r])
            finish(hw, r, c.region[r], 0, c.size[r]);

    for (int r = 0; r < CPS_R_COUNT; r++)
        if (c.region[r])
        {
            parts[region_part[r]] = c.region[r];
            part_sizes[region_part[r]] = c.size[r];
        }
    return got;

fail:
    got = 0;
out:
    for (int r = 0; r < CPS_R_COUNT; r++)
        if (c.region[r])
            free_fn(c.region[r]);
    return got;
}

/* the region a part is */
static int part_region(cps_part_t part)
{
    for (int r = 0; r < CPS_R_COUNT; r++)
        if (region_part[r] == (uint8_t)part)
            return r;
    return -1;
}

cps_files_t cps_window_files(cps_set_id_t set, int v, cps_part_t part, uint32_t ofs, uint32_t size)
{
    const cps_set_info_t *s = &cps_sets[set];
    const cps_files_t mine = cps_parts_files(set, v, 1u << part);
    cps_files_t w = 0;
    for (int i = 0; i < s->nfiles; i++)
        if ((mine >> i & 1) && s->files[i].offset >= ofs && s->files[i].offset < ofs + size)
            w |= (cps_files_t)1 << i;
    return w;
}

int cps_load_window(cps_set_id_t set, int v, const cps_io_t *io, const char *dir, cps_part_t part, uint32_t ofs,
                    uint32_t size, uint8_t *buf)
{
    const int r = part_region(part);
    const cps_hw_t *hw = &cps_sets[set].hw[v];
    /* whole 8-byte groups: a graphics row, 2 program words */
    if (r < 0 || (r != CPS_R_MAIN && r != CPS_R_GFX) || (ofs | size) & 7 || ofs + size > hw->region_size[r])
        return 0;
    load_ctx_t c;
    memset(&c, 0, sizeof(c));
    c.s = &cps_sets[set];
    c.region[r] = buf;
    c.size[r] = size;
    c.win[r] = ofs;
    memset(buf, (hw->erase_ff >> r & 1) ? 0xff : 0x00, size);
    const cps_files_t want = cps_window_files(set, v, part, ofs, size);
    const cps_files_t got = cps_load_files(set, want, io, dir, dest, put, NULL, &c);
    if (c.failed || got != want)
        return 0;
    finish(hw, r, buf, ofs, size);
    return 1;
}
