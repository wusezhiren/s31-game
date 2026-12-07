/*
 * CPS1: the picture, after MAME's capcom/cps1_v.cpp (screen_update_cps1,
 * render_layers, the tilemaps' scans and tile infos, cps1_render_sprites,
 * gfxrom_bank_mapper, cps1_build_palette; license BSD-3-Clause,
 * copyright-holders Paul Leaman).
 *
 * Three tile layers in the graphics RAM, each a map of 64 x 64 tiles of two
 * words (the code, then the attributes: colour in bits 0-4, flip X in 5,
 * flip Y in 6, the priority group in 7-8):
 *   - scroll1, 8x8 tiles (512 x 512 pixels): each tile the left or the right
 *     half of a 16-pixel row of the graphics ROM, by the map column's parity;
 *   - scroll2, 16x16 tiles (1024 x 1024), with row scroll: each line its own
 *     X from the "other" table;
 *   - scroll3, 32x32 tiles (2048 x 2048), 14-bit codes.
 * The sprites: up to 256 entries of 4 words (X, Y, code, attributes) up to
 * the first whose attributes are 0xffxx; blocks of up to 16 x 16 tiles of
 * 16x16, from the table latched at the start of the frame's vblank. The
 * first entry in the table is in front: where it has a pixel, no later one
 * shows (MAME draws them in table order, each marking the pixels it has, and
 * a marked pixel is not drawn again: gfx_element::prio_transpen() sets the
 * priority mask's high bit). Here a band's sprites are drawn from the last
 * entry to the first, each over the ones before: the same picture.
 *
 * The CPS-B's layer control register orders the four (0 the sprites) from
 * the back, and enables the tile layers. The layer just below the sprites
 * may cover them with some of its pens: each tile's group picks one of four
 * priority masks, and a sprite pixel over such a pen is hidden. MAME draws
 * that with a priority bitmap: the layer's covering pens mark 1, a sprite
 * pixel is drawn where nothing is marked, and every pixel a sprite has
 * marks 31, which keeps the later sprites out: the first sprite over a
 * covering pen is hidden there, and with it every later one. So a covering
 * pen hides all the sprites. Sprites a second time in the layer order (after
 * another layer) draw nothing: every pixel they have is marked already.
 *
 * Pen 15 is transparent, tiles and sprites alike; a tile the B-board's mapper
 * does not reach is transparent. Colours: 6 pages of 512 (the sprites,
 * scroll1, 2, 3, the two star layers), 4 bits a component scaled by a 4-bit
 * brightness; the background is colour 0xbff.
 *
 * How it is drawn: a band of 16 rows at a time, straight into the canvas as
 * RGB555: its tiles listed from the maps in the graphics RAM (PSRAM), their
 * rows of pixels (a word of nibbles each) fetched from the graphics into
 * SRAM, then drawn layer by layer with the tiles' 16 colours. The colours
 * are converted as the CPS-B copies the palette.
 *
 * The star layers (MAME's cps1_render_stars; Forgotten Worlds, Strider):
 * over the background, under everything else, each a grid of 16 columns of
 * 32 pixels by 256 rows with at most one star a cell, from 32 KB of the
 * graphics ROM as it is before decoding (a byte a cell: its X in the cell in
 * bits 0-4, 15 none; its colour in bits 5-7, stepped through 16 shades, or
 * 15 with bit 7, every 16 frames). The second layer (pens 0x800) is drawn
 * over the first (0xa00).
 *
 * Not emulated: the flipped picture (videocontrol bit 15).
 *
 * MAME's screen starts at line 16 and pixel 64: picture row r is MAME's line
 * r + 16.
 */
#include "cps_internal.h"

/* the host harness's reference for the sprites' priority: MAME's priority
 * bitmap as it is (see the top), against the drawing here */
#ifndef CPS_REF_SPRITES
#define CPS_REF_SPRITES 0
#endif

/* the palette as RGB555 or RGB565 */
static uint16_t CPS_RAM_DATA colours[CPS_PAL_ENTRIES];
/* a component of 4 bits at a brightness, as 5/6 bits (MAME's cps1_build_palette) */
static uint8_t CPS_RAM_DATA level5[16][16];
static uint8_t CPS_RAM_DATA level6[16][16];

/* --- The B-board's mapper, as a table --------------------------------------
 * MAME's gfxrom_bank_mapper scales a code to a common unit (64 bytes: an 8x8
 * tile) and looks it up in the ranges, the first that holds it and serves
 * the kind; the bank's offset plus the code within the bank. The ranges are
 * aligned to MAP_UNIT units, so a table of each kind's ranges in steps of
 * MAP_UNIT does: an entry is 0 (no range: transparent) or bit 31 with the
 * bank's offset in bits 0-23 and the log2 of the bank's size in bits 24-28.
 */
#define MAP_SHIFT 10
#define MAP_ENTRIES (0x20000 >> MAP_SHIFT)
enum
{
    K_SPRITES = 0,
    K_SCROLL1,
    K_SCROLL2,
    K_SCROLL3,
    K_COUNT
};
static const uint8_t kind_shift[K_COUNT] = {1, 0, 1, 3};
static const uint8_t kind_type[K_COUNT] = {CPS_GFX_SPRITES, CPS_GFX_SCROLL1, CPS_GFX_SCROLL2, CPS_GFX_SCROLL3};
static uint32_t CPS_RAM_DATA map_lut[K_COUNT][MAP_ENTRIES];
static uint8_t map_slow; /* a mapper not aligned to MAP_UNIT: looked up as MAME does */

/* the graphics as words of 8 pixels, and how many tiles of each size */
static const uint32_t *gfx;
static uint32_t n8, n16, n32;

/* The tiles that are wholly transparent (pen 15), worked out at the start:
 * 2 bits a unit of 64 bytes, its left and right 8 pixels (an 8x8 tile's two
 * halves), 4 units a byte. A 16x16 tile is two units (a nibble), a 32x32 one
 * eight (two bytes). In PSRAM: one read a tile, against its rows' reads. */
static const uint8_t *empty;

static inline int empty8(uint32_t t, unsigned half)
{
    return (empty[t >> 2] >> (2 * (t & 3) + half)) & 1;
}

static inline int empty16(uint32_t t)
{
    return ((empty[t >> 1] >> (4 * (t & 1))) & 15) == 15;
}

static inline int empty32(uint32_t t)
{
    return (empty[2 * t] & empty[2 * t + 1]) == 0xff;
}

static void scan_empty(void)
{
    uint8_t *e = cps_m.empty;
    empty = e;
    if (!e)
        return;
    uint32_t units = n8;
    if (units > CPS_EMPTY_BYTES * 4)
        units = CPS_EMPTY_BYTES * 4;
    memset(e, 0, CPS_EMPTY_BYTES);
    for (uint32_t u = 0; u < units; u++)
    {
        const uint32_t *w = &gfx[u * 16];
        uint32_t l = 0xffffffffu, r = 0xffffffffu;
        for (int y = 0; y < 8; y++)
        {
            l &= w[2 * y];
            r &= w[2 * y + 1];
        }
        e[u >> 2] |= (uint8_t)(((l == 0xffffffffu) | (r == 0xffffffffu) << 1) << (2 * (u & 3)));
    }
}

/* the tiles of a layer's map in the graphics RAM and their scroll */
typedef struct
{
    uint8_t enable;
    const uint16_t *vram;
    int32_t scrollx, scrolly;
} layer_t;

static layer_t CPS_RAM_DATA layers[4]; /* 1-3: scroll1, 2, 3 */
static uint8_t stars_on[2];            /* the star layers, pens 0xa00 and 0x800 */
static uint16_t stars_x[2], stars_y[2];
static uint16_t stars_shade[2];        /* their shades this frame: bit 7 clear, set */
static uint8_t order[4];               /* back to front: 0 the sprites, 1-3 the layers */
static uint16_t high_pens[4];          /* per group: the pens of the layer below the sprites that cover them */
static uint8_t rowscroll;              /* scroll2's lines have their own X */
static const uint16_t *other;          /* the row scroll table */
static int32_t other_offs;

/* the sprite tiles of this frame, in the order they are drawn */
typedef struct
{
    int16_t x, y;    /* MAME's screen coordinates of the tile's top left */
    uint16_t code;   /* the 16x16 tile */
    uint16_t cf; /* its first colour (16 * colour, bits 0-8), flipped: X bit 14, Y bit 15 */
} sprite_tile_t;

#define T_FLIPX(t) ((t)->cf & 0x4000)
#define T_FLIPY(t) ((t)->cf & 0x8000)

#define MAX_TILES 640
#define BANDS (CPS_H / 16)

static sprite_tile_t CPS_RAM_DATA tiles[MAX_TILES];
static int ntiles;
/* per band of 16 rows, the tiles that reach into it, in the order they are
 * drawn: band b's are band_tiles[band_start[b] .. band_start[b + 1]) */
static uint16_t CPS_RAM_DATA band_tiles[2 * MAX_TILES];
static uint16_t band_start[BANDS + 1];

/* the host harness's --layers: bit 0 scroll1, 1 scroll2, 2 scroll3, 3 the
 * sprites */
int cps_video_mask = 0xf;

static void lists_reset(void);

/* ---------------------------------------------------------------------------
 * Set-up
 * ------------------------------------------------------------------------ */

void cps_video_init(void)
{
    for (int b = 0; b < 16; b++)
    {
        const int bright = 0x0f + (b << 1);
        for (int v = 0; v < 16; v++)
        {
            const int c = (v * 0x11 * bright) / 0x2d;
            level5[b][v] = (uint8_t)(c >> 3);
            level6[b][v] = (uint8_t)(c >> 2);
        }
    }
}

static int pow2_log(uint32_t x)
{
    int l = 0;
    while ((1u << l) < x)
        l++;
    return (1u << l) == x ? l : -1;
}

/* MAME's gfxrom_bank_mapper: the tile of a code of kind k, or -1 */
static int32_t map_search(int k, uint32_t code)
{
    const cps_mapper_t *mp = cps_m.hw->mapper;
    const uint32_t scaled = code << kind_shift[k];
    for (int i = 0; i < mp->nranges; i++)
    {
        const cps_range_t *r = &mp->ranges[i];
        if (scaled >= r->start && scaled <= r->end && (r->type & kind_type[k]))
        {
            uint32_t base = 0;
            for (int b = 0; b < r->bank; b++)
                base += mp->bank_size[b];
            return (int32_t)((base + (scaled & (mp->bank_size[r->bank] - 1))) >> kind_shift[k]);
        }
    }
    return -1;
}

static void build_map_lut(void)
{
    const cps_mapper_t *mp = cps_m.hw->mapper;
    map_slow = 0;
    for (int i = 0; i < mp->nranges; i++)
    {
        const cps_range_t *r = &mp->ranges[i];
        if ((r->start & ((1u << MAP_SHIFT) - 1)) || ((r->end + 1) & ((1u << MAP_SHIFT) - 1)))
            map_slow = 1;
    }
    for (int b = 0; b < 4; b++)
        if (mp->bank_size[b] && (pow2_log(mp->bank_size[b]) < 0 || mp->bank_size[b] < (1u << MAP_SHIFT)))
            map_slow = 1;
    for (int k = 0; k < K_COUNT; k++)
        for (int e = 0; e < MAP_ENTRIES; e++)
        {
            const uint32_t scaled = (uint32_t)e << MAP_SHIFT;
            uint32_t v = 0;
            for (int i = 0; i < mp->nranges && !map_slow; i++)
            {
                const cps_range_t *r = &mp->ranges[i];
                if (scaled >= r->start && scaled <= r->end && (r->type & kind_type[k]))
                {
                    uint32_t base = 0;
                    for (int b = 0; b < r->bank; b++)
                        base += mp->bank_size[b];
                    v = 0x80000000u | ((uint32_t)pow2_log(mp->bank_size[r->bank]) << 24) | base;
                    break;
                }
            }
            map_lut[k][e] = v;
        }
}

/* the tile of a code of kind k, or -1 (a code not mapped: transparent) */
static inline __attribute__((always_inline)) int32_t map_code(int k, uint32_t code)
{
    const uint32_t scaled = code << kind_shift[k];
    if (map_slow)
        return map_search(k, code);
    const uint32_t e = map_lut[k][(scaled >> MAP_SHIFT) & (MAP_ENTRIES - 1)];
    if (!e)
        return -1;
    const uint32_t mask = (1u << ((e >> 24) & 31)) - 1;
    return (int32_t)(((e & 0xffffff) + (scaled & mask)) >> kind_shift[k]);
}

/* the star layers' bytes (MAME's "stars" region, the raw graphics at
 * stars_from: layer 0 reads offset 8 * cell + 4, layer 1 8 * cell, cell =
 * column * 256 + row), taken back out of the decoded graphics: a raw byte is
 * plane 0 of its group of 4, bit 0 of each nibble of the decoded word. Laid
 * out [layer][row][column]: a row of a band is 16 bytes. */
static void build_stars(void)
{
    stars_on[0] = stars_on[1] = 0;
    if (!cps_m.hw->stars || !cps_m.stars || cps_m.hw->stars_from + 0x8000 > cps_m.part_size[CPS_P_GFX])
        return;
    const uint32_t *g = gfx + cps_m.hw->stars_from / 4;
    for (int layer = 0; layer < 2; layer++)
        for (int cell = 0; cell < 4096; cell++)
        {
            const uint32_t w = g[2 * cell + (layer == 0 ? 1 : 0)];
            unsigned b = 0;
            for (int x = 0; x < 8; x++)
                b |= ((w >> (4 * x)) & 1) << (7 - x);
            cps_m.stars[layer * 4096 + (cell & 255) * 16 + (cell >> 8)] = (uint8_t)b;
        }
}

void cps_video_reset(void)
{
    ntiles = 0;
    for (int b = 0; b <= BANDS; b++)
        band_start[b] = 0;
    gfx = (const uint32_t *)cps_m.part[CPS_P_GFX];
    const uint32_t size = cps_m.part_size[CPS_P_GFX];
    n8 = size / 64;
    n16 = size / 128;
    n32 = size / 512;
    build_map_lut();
    scan_empty();
    build_stars();
    cps_fetch_init();
    cps_fetch_base(gfx);
    cps_fetch_reset();
    lists_reset();
}

void CPS_HOT(cps_palette_page)(int page, uint32_t src)
{
    const uint32_t wmask = CPS_GFXRAM_BYTES / 2 - 1;
    uint16_t *d = &colours[page * 0x200];
    if (cps_m.fmt == CPS_FMT_RGB565)
    {
        for (uint32_t k = 0; k < 0x200; k++)
        {
            const unsigned p = cps_m.gfxram[(src + k) & wmask], b = p >> 12;
            d[k] = (uint16_t)(level5[b][(p >> 8) & 15] << 11 | level6[b][(p >> 4) & 15] << 5 | level5[b][p & 15]);
        }
    }
    else
    {
        for (uint32_t k = 0; k < 0x200; k++)
        {
            const unsigned p = cps_m.gfxram[(src + k) & wmask], b = p >> 12;
            d[k] = (uint16_t)(level5[b][(p >> 8) & 15] << 10 | level5[b][(p >> 4) & 15] << 5 | level5[b][p & 15]);
        }
    }
}

void cps_palette_clear(void)
{
    for (int i = 0; i < CPS_PAL_ENTRIES; i++)
        colours[i] = 0; /* a colour 0 at brightness 0 */
}

const uint16_t *cps_colours(void)
{
    return colours;
}

/* MAME's cps1_render_sprites, collected: the tiles on the picture, in the
 * order they are drawn */
static void collect_sprites(void)
{
    const uint16_t *obj = cps_m.sprbuf;
    /* find_last_sprite */
    int last = 0x400 - 4;
    for (int off = 0; off < 0x400; off += 4)
        if ((obj[off + 3] & 0xff00) == 0xff00)
        {
            last = off - 4;
            break;
        }
    int n = 0;
    for (int i = 0; i <= last; i += 4)
    {
        const int x = obj[i], y = obj[i + 1];
        const unsigned colour = obj[i + 3];
        const int32_t code = map_code(K_SPRITES, obj[i + 2]);
        if (code < 0)
            continue;
        const unsigned col = colour & 0x1f;
        const int fx = (colour >> 5) & 1, fy = (colour >> 6) & 1;
        int nx = 1, ny = 1;
        if (colour & 0xff00)
        {
            nx = ((colour >> 8) & 0xf) + 1;
            ny = ((colour >> 12) & 0xf) + 1;
        }
        for (int nys = 0; nys < ny; nys++)
        {
            const int sy = (y + nys * 16) & 0x1ff;
            for (int nxs = 0; nxs < nx; nxs++)
            {
                const int sx = (x + nxs * 16) & 0x1ff;
                uint32_t c = (uint32_t)code;
                if (colour & 0xff00)
                {
                    const int cx = fx ? (nx - 1) - nxs : nxs;
                    const int cy = fy ? (ny - 1) - nys : nys;
                    c = (c & ~0xfu) + ((c + (uint32_t)cx) & 0xf) + 0x10 * (uint32_t)cy;
                }
                /* on the picture: MAME's lines 16-239 (a tile at sy reaches
                 * sy..sy+15, the bitmap ends at line 261), pixels 64-447 */
                if (sx >= CPS_PIC_LEFT + CPS_W || sx + 16 <= CPS_PIC_LEFT || sy >= CPS_PIC_TOP + CPS_H ||
                    sy + 16 <= CPS_PIC_TOP)
                    continue;
                if (empty16(c % n16))
                    continue; /* wholly transparent */
                if (n >= MAX_TILES)
                    goto full;
                sprite_tile_t *t = &tiles[n++];
                t->x = (int16_t)sx;
                t->y = (int16_t)sy;
                t->code = (uint16_t)(c % n16);
                t->cf = (uint16_t)(16 * col | fx << 14 | fy << 15);
            }
        }
    }
full:
    ntiles = n;
    cps_m.stats.sprites_drawn += (uint32_t)n;
    if ((uint32_t)n > cps_m.stats.max_sprite_tiles)
        cps_m.stats.max_sprite_tiles = (uint32_t)n;

    /* into the bands, in the order they are drawn */
    uint16_t count[BANDS];
    for (int b = 0; b < BANDS; b++)
        count[b] = 0;
    for (int k = 0; k < n; k++)
    {
        const int r0 = tiles[k].y - CPS_PIC_TOP, r1 = r0 + 15;
        for (int b = (r0 < 0 ? 0 : r0 / 16); b <= (r1 >= CPS_H ? BANDS - 1 : r1 / 16); b++)
            count[b]++;
    }
    band_start[0] = 0;
    for (int b = 0; b < BANDS; b++)
        band_start[b + 1] = (uint16_t)(band_start[b] + count[b]);
    uint16_t fill[BANDS];
    for (int b = 0; b < BANDS; b++)
        fill[b] = band_start[b];
    for (int k = 0; k < n; k++)
    {
        const int r0 = tiles[k].y - CPS_PIC_TOP, r1 = r0 + 15;
        for (int b = (r0 < 0 ? 0 : r0 / 16); b <= (r1 >= CPS_H ? BANDS - 1 : r1 / 16); b++)
            band_tiles[fill[b]++] = (uint16_t)k;
    }
}

void cps_render_begin(void)
{
    CPS_PROF_START(t0);
    const cps_cpsb_t *b = cps_m.cpsb;
    const unsigned lc = cps_m.cps_b[b->layer_control / 2];
    const unsigned vc = cps_m.cps_a[CPS_A_VIDEOCONTROL];
    order[0] = (lc >> 6) & 3;
    order[1] = (lc >> 8) & 3;
    order[2] = (lc >> 10) & 3;
    order[3] = (lc >> 12) & 3;
    layers[1].enable = (lc & b->layer_enable[0]) != 0;
    layers[2].enable = (lc & b->layer_enable[1]) && (vc & 4);
    layers[3].enable = (lc & b->layer_enable[2]) && (vc & 8);
    if (cps_m.hw->stars && cps_m.stars)
    {
        stars_on[0] = (lc & b->layer_enable[3]) != 0;
        stars_on[1] = (lc & b->layer_enable[4]) != 0;
        stars_x[0] = cps_m.cps_a[CPS_A_STARS2_X];
        stars_y[0] = cps_m.cps_a[CPS_A_STARS2_Y];
        stars_x[1] = cps_m.cps_a[CPS_A_STARS1_X];
        stars_y[1] = cps_m.cps_a[CPS_A_STARS1_Y];
        stars_shade[0] = (uint16_t)((cps_m.frame / 16) % 16);
        stars_shade[1] = (uint16_t)((cps_m.frame / 16) % 15);
    }
    for (int l = 1; l <= 3; l++)
    {
        layers[l].vram = cps_base(CPS_A_SCROLL1_BASE + (l - 1), 0x4000);
        layers[l].scrollx = cps_m.cps_a[CPS_A_SCROLL1_X + 2 * (l - 1)];
        layers[l].scrolly = cps_m.cps_a[CPS_A_SCROLL1_Y + 2 * (l - 1)];
    }
    for (int g = 0; g < 4; g++)
        high_pens[g] = b->priority[g] >= 0 ? cps_m.cps_b[b->priority[g] / 2] : 0;
    rowscroll = vc & 1;
    other = cps_base(CPS_A_OTHER_BASE, 0x800);
    other_offs = cps_m.cps_a[CPS_A_ROWSCROLL_OFFS];
    collect_sprites();
    CPS_PROF_ADD(8, t0);
}

/* ---------------------------------------------------------------------------
 * Drawing
 *
 * A band of up to 16 rows at a time (the sprites are listed per band of 16):
 * the background, then the layers from the back, each over the whole band.
 * A tile layer goes a row of its tiles at a time: each tile's map entry, its
 * code mapped and its colours once, then its rows in the band. A word of 8
 * pixels without pen 15 is written straight; a wholly transparent one is
 * passed over.
 *
 * MAME's priority bitmap, for the band: a bit plane `cover` (1 in MAME: the
 * layer below the sprites has a covering pen there) and `touched` (31: a
 * sprite pixel was there). Only kept in a band that has sprites.
 * ------------------------------------------------------------------------ */

/* The drawing's innermost helpers are inlined into loops specialised for
 * each layer's tile size (the loops' bounds and strides then constants):
 * called, or with the sizes as variables, a word of 8 pixels took about
 * 110 cycles on the board, most of it overhead. */
#define CPS_INLINE static inline __attribute__((always_inline))

/* the 8 nibbles of a row of 8 pixels mirrored */
CPS_INLINE uint32_t rev8(uint32_t w)
{
    w = ((w & 0x0f0f0f0fu) << 4) | ((w >> 4) & 0x0f0f0f0fu);
    w = ((w & 0x00ff00ffu) << 8) | ((w >> 8) & 0x00ff00ffu);
    return (w << 16) | (w >> 16);
}

/* bit 3 of each nibble of a word of 8 pixels: the pixel is not pen 15 */
CPS_INLINE uint32_t opaque8(uint32_t w)
{
    const uint32_t t = ~w;
    return (((t & 0x77777777u) + 0x77777777u) | t) & 0x88888888u;
}

#define ALL8 0x88888888u

/* the nibbles k0..k1-1 (bit 3 of each) */
CPS_INLINE uint32_t range8(int k0, int k1)
{
    if (k0 >= k1 || k0 >= 8)
        return 0;
    const uint32_t hi = k1 >= 8 ? 0xffffffffu : (1u << (4 * k1)) - 1;
    return hi & ~((1u << (4 * k0)) - 1) & 0x88888888u;
}

/* all 8 pixels of a word at d[0..7] */
CPS_INLINE void put8_all(uint16_t *d, uint32_t w, const uint16_t *pal)
{
    d[0] = pal[w & 15];
    d[1] = pal[(w >> 4) & 15];
    d[2] = pal[(w >> 8) & 15];
    d[3] = pal[(w >> 12) & 15];
    d[4] = pal[(w >> 16) & 15];
    d[5] = pal[(w >> 20) & 15];
    d[6] = pal[(w >> 24) & 15];
    d[7] = pal[w >> 28];
}

/* the pixels of a word whose nibbles are in `op` (not all), at d[0..7] */
CPS_INLINE void put8_some(uint16_t *d, uint32_t w, uint32_t op, const uint16_t *pal)
{
    if (op & 0x00000008u)
        d[0] = pal[w & 15];
    if (op & 0x00000080u)
        d[1] = pal[(w >> 4) & 15];
    if (op & 0x00000800u)
        d[2] = pal[(w >> 8) & 15];
    if (op & 0x00008000u)
        d[3] = pal[(w >> 12) & 15];
    if (op & 0x00080000u)
        d[4] = pal[(w >> 16) & 15];
    if (op & 0x00800000u)
        d[5] = pal[(w >> 20) & 15];
    if (op & 0x08000000u)
        d[6] = pal[(w >> 24) & 15];
    if (op & 0x80000000u)
        d[7] = pal[w >> 28];
}

/* bit 3 of each nibble (an opaque8 mask) as bits 0-7, and back */
CPS_INLINE unsigned nib_bits(uint32_t op)
{
    uint32_t t = op >> 3;
    t = (t | t >> 3) & 0x03030303u;
    t = (t | t >> 6) & 0x000f000fu;
    return (t | t >> 12) & 0xffu;
}

CPS_INLINE uint32_t bits_nib(unsigned b)
{
    uint32_t t = b;
    t = (t | t << 12) & 0x000f000fu;
    t = (t | t << 6) & 0x03030303u;
    t = (t | t << 3) & 0x11111111u;
    return t << 3;
}

/* the pixels of a word whose nibbles are in `op`, at d[0..7] */
CPS_INLINE void put8(uint16_t *d, uint32_t w, uint32_t op, const uint16_t *pal)
{
    if (op == ALL8)
        put8_all(d, w, pal);
    else if (op)
        put8_some(d, w, op, pal);
}

/* the band's priority plane, a bit a pixel: the covering pens of the layer
 * below the sprites (MAME's 1); the sprites come after it */
#define PW (CPS_W / 32)
static uint32_t CPS_RAM_DATA cover[16][PW];
#if CPS_REF_SPRITES
/* the host harness's reference: MAME's 31, the pixels sprites have */
static uint32_t touched[16][PW];
#endif
static uint8_t band_marks; /* the plane is in use for this band */

/* a word of a tile of the layer below the sprites at row r, pixel x: its
 * covering pens (hi) marked */
static inline void CPS_HOT(mark8)(int r, int x, uint32_t w, unsigned hi, int k0, int k1)
{
    for (int k = k0; k < k1; k++)
    {
        const unsigned pen = (w >> (4 * k)) & 15;
        if ((hi >> pen) & 1)
        {
            const int xx = x + k;
            const uint32_t bit = 1u << (xx & 31);
#if CPS_REF_SPRITES
            if (touched[r][xx >> 5] & bit)
                continue;
#endif
            cover[r][xx >> 5] |= bit;
        }
    }
}

/* --- The graphics a band needs, fetched -------------------------------------
 * The graphics are in PSRAM. Read through the XIP cache, each row of a tile
 * waits for the QSPI bus, and the rows a picture reads (about 100 KB in a
 * busy scene) push everything else out of the cache. So a band is drawn in
 * two passes: first its layers' and sprites' tiles are listed (`jobs`, in
 * the order they are drawn), each with the rows of its graphics the band
 * needs, which the DMA copies into `stage` (SRAM) in the background
 * (cps_fetch.c); then they are drawn from there, each tile as soon as its
 * rows have landed. A band whose tiles do not fit the lists is drawn in
 * parts. What is drawn is the same as read from PSRAM: only where the words
 * come from differs. On the board this takes about 15% off the drawing in a
 * busy scene; most of the drawing is the CPU's own work (the loops below).
 * CPS_NO_FETCH=1 draws from PSRAM as before (to time the fetch against).
 *
 * A layer's job: the tile's left edge, its colours, its rows in the band
 * and its tile row at the first, flips, its group (the priority mask), the
 * half of a 16-pixel unit (scroll1); its rows of graphics fetched: from the
 * lowest in memory (the flipped tile's rows are in reverse). A sprite's job:
 * its tile (tiles[]) and its rows in the band. */
#ifndef CPS_NO_FETCH
#define CPS_NO_FETCH 0
#endif
#if CPS_NO_FETCH
#define CPS_STAGE_WORDS 64 /* not used */
#define CHAIN_PAIRS 16
#endif
#ifndef CPS_STAGE_WORDS
#define CPS_STAGE_WORDS 1024 /* 4 KB */
#endif
#ifndef CPS_STAGE_JOBS
#define CPS_STAGE_JOBS 128
#endif
/* the chain: an entry a job, and an end entry a start of the DMA (at most
 * one a step and two more before the band's lists are drawn) */
#ifndef CHAIN_PAIRS
#define CHAIN_PAIRS (CPS_STAGE_JOBS + 8)
#endif

enum
{
    J_FX = 1,
    J_FY = 2,
    J_HALF = 4,
    J_GROUP = 3 /* the shift of the group's 2 bits */
};

typedef struct
{
    const uint32_t *src; /* the rows fetched (in stage), or NULL: no graphics (transparent) */
    int16_t a;           /* a layer's tile: its left edge; a sprite: its index in tiles[] */
    uint16_t pal;        /* a layer's tile: its first colour in colours[] */
    uint8_t r, rows;     /* its rows in the band */
    uint8_t ty;          /* a layer's tile: its row at band row r */
    uint8_t fl;          /* a layer's tile: J_* */
} job_t;

/* what is drawn in turn: a layer (1-3) or the sprites (0), and its jobs from
 * `first` */
typedef struct
{
    uint8_t l, mark;
    uint16_t first;
} step_t;

static job_t CPS_RAM_DATA jobs[CPS_STAGE_JOBS];
static uint32_t CPS_RAM_DATA stage[CPS_STAGE_WORDS];
static uint32_t CPS_RAM_DATA chain_words[CHAIN_PAIRS], chain_srcs[CHAIN_PAIRS];
static step_t steps[5];
static int nsteps, njobs;
static unsigned nstage;       /* the words of stage taken */
static unsigned nchain;       /* the entries of the chain written */
static unsigned chain_k;      /* the first entry not handed to the DMA yet */
static unsigned stage_k;      /* where its words go */

/* the band being drawn: into fb (its row 0, column wx0), from picture row y0 */
static uint16_t *band_fb;
static int band_stride, band_y0, band_wx0, band_wx1;

/* the rows of graphics a layer's tile takes: its rows' stride */
static inline unsigned row_words_of(int l)
{
    return l == 3 ? 4 : 2;
}

/* the jobs not handed to the DMA yet, if it is done with the last chain */
static void CPS_HOT(pump)(void)
{
    if (chain_k == nchain || cps_fetch_busy())
        return;
    chain_words[nchain] = chain_srcs[nchain] = 0;
    cps_fetch_kick(stage + stage_k, &chain_words[chain_k], &chain_srcs[chain_k]);
    nchain++;
    chain_k = nchain;
    stage_k = nstage;
}

/* until the words below end have landed */
static void CPS_HOT(fetch_wait)(const uint32_t *end)
{
#if CPS_NO_FETCH
    (void)end;
    return;
#endif
    CPS_PROF_START(t0);
    if (end > stage + stage_k)
    {
        /* not handed to the DMA yet: after the chain it is busy with */
        while (cps_fetch_busy())
            ;
        pump();
    }
    while (cps_fetch_landed() < end)
        ;
    CPS_PROF_ADD(14, t0);
}

/* mark8 for all 8 pixels of a word within the picture's columns: the bits
 * of the pixels with a covering pen, set in `cover` */
CPS_INLINE void mark8_all(int r, int xx, uint32_t w, unsigned hi)
{
#if CPS_REF_SPRITES
    mark8(r, xx, w, hi, 0, 8);
    return;
#endif
    unsigned b = 0;
    for (int k = 0; k < 8; k++)
        b |= ((hi >> ((w >> (4 * k)) & 15)) & 1u) << k;
    if (!b)
        return;
    const int i = xx >> 5, sft = xx & 31;
    uint32_t *const cv = cover[r];
    const uint64_t m64 = (uint64_t)b << sft;
    cv[i] |= (uint32_t)m64;
    if (i + 1 < PW)
        cv[i + 1] |= (uint32_t)(m64 >> 32);
}

/* a job of tile layer l at the band's edge or marking the covering pens
 * (hi): the pixels one at a time where needed */
static void __attribute__((noinline)) CPS_HOT(draw_layer_job_any)(int l, const job_t *J, unsigned hi)
{
    const unsigned sh = l == 1 ? 3 : l == 2 ? 4 : 5; /* the tile's size: 8, 16, 32 */
    const unsigned ts = 1u << sh, nw = ts / 8, row_words = row_words_of(l);
    const int wx0 = band_wx0, wx1 = band_wx1, stride = band_stride;
    uint16_t *const fb = band_fb - wx0; /* fb[x]: picture column x */
    const uint32_t *src = J->src;
    const int rows = J->rows, fx = J->fl & J_FX, fy = J->fl & J_FY;
    const uint16_t *pal = &colours[J->pal];
    const int x = J->a;
    const int step = fy ? -(int)row_words : (int)row_words;
    const uint32_t *rw = src ? src + (fy ? (rows - 1) * (int)row_words : 0) + ((J->fl & J_HALF) ? 1 : 0) : NULL;
    for (int rr = 0; rr < rows; rr++)
    {
        uint16_t *d = fb + (J->r + rr) * stride;
        for (unsigned k = 0; k < nw; k++)
        {
            const int xx = x + 8 * (int)k;
            if (xx >= wx1 || xx <= wx0 - 8)
                continue;
            const uint32_t w = rw ? (fx ? rev8(rw[nw - 1 - k]) : rw[k]) : 0xffffffffu;
            uint32_t op = opaque8(w);
            int k0 = 0, k1 = 8;
            if (xx < wx0 || xx > wx1 - 8)
            {
                k0 = xx < wx0 ? wx0 - xx : 0;
                k1 = xx > wx1 - 8 ? wx1 - xx : 8;
                op &= range8(k0, k1);
            }
            put8(d + xx, w, op, pal);
            if (hi)
            {
                if (k0 == 0 && k1 == 8)
                    mark8_all(J->r + rr, xx, w, hi);
                else
                    mark8(J->r + rr, xx, w, hi, k0, k1);
            }
        }
        if (rw)
            rw += step;
    }
}

/* the jobs j0..j1-1 of tile layer l (a constant where it is inlined) */
CPS_INLINE void draw_layer_jobs_l(const int l, int mark, int j0, int j1)
{
    const unsigned sh = l == 1 ? 3 : l == 2 ? 4 : 5; /* the tile's size: 8, 16, 32 */
    const unsigned ts = 1u << sh, nw = ts / 8, row_words = row_words_of(l);
    const int wx0 = band_wx0, wx1 = band_wx1, stride = band_stride;
    uint16_t *const fb = band_fb - wx0; /* fb[x]: picture column x */
    for (int j = j0; j < j1; j++)
    {
        const job_t *J = &jobs[j];
        if (chain_k != nchain)
            pump();
        const uint32_t *src = J->src;
        const int rows = J->rows, fy = J->fl & J_FY;
        if (src)
            fetch_wait(src + (unsigned)rows * row_words);
        const unsigned hi = mark ? high_pens[(J->fl >> J_GROUP) & 3] : 0;
        const int x = J->a;
        if (!src || hi)
        {
            draw_layer_job_any(l, J, hi);
            continue;
        }
        if (x < wx0 || x + (int)ts > wx1)
        {
            /* across the band's edge (the turned views' narrow cells cut
             * many tiles): the words wholly inside drawn as they are, those
             * across the edge clipped */
            const uint16_t *pal = &colours[J->pal];
            const int fx = J->fl & J_FX;
            const int step = fy ? -(int)row_words : (int)row_words;
            const uint32_t *rw = src + (fy ? (rows - 1) * (int)row_words : 0) + ((J->fl & J_HALF) ? 1 : 0);
            uint16_t *d = fb + J->r * stride;
            for (int rr = 0; rr < rows; rr++, rw += step, d += stride)
                for (unsigned k = 0; k < nw; k++)
                {
                    const int xx = x + 8 * (int)k;
                    if (xx >= wx1 || xx <= wx0 - 8)
                        continue;
                    const uint32_t w = fx ? rev8(rw[nw - 1 - k]) : rw[k];
                    uint32_t op = opaque8(w);
                    if (xx < wx0 || xx > wx1 - 8)
                        op &= range8(xx < wx0 ? wx0 - xx : 0, xx > wx1 - 8 ? wx1 - xx : 8);
                    put8(d + xx, w, op, pal);
                }
            continue;
        }
        /* wholly inside the band's columns, nothing to mark; the rows
         * fetched are from the lowest in memory: a flipped tile's first row
         * is the last of them */
        const uint16_t *pal = &colours[J->pal];
        const int step = fy ? -(int)row_words : (int)row_words;
        const uint32_t *rw = src + (fy ? (rows - 1) * (int)row_words : 0) + ((J->fl & J_HALF) ? 1 : 0);
        uint16_t *d = fb + J->r * stride + x;
        if (J->fl & J_FX)
            for (int rr = 0; rr < rows; rr++, rw += step, d += stride)
                for (unsigned k = 0; k < nw; k++)
                {
                    const uint32_t w = rev8(rw[nw - 1 - k]);
                    put8(d + 8 * k, w, opaque8(w), pal);
                }
        else
            for (int rr = 0; rr < rows; rr++, rw += step, d += stride)
                for (unsigned k = 0; k < nw; k++)
                {
                    const uint32_t w = rw[k];
                    put8(d + 8 * k, w, opaque8(w), pal);
                }
    }
}

static void CPS_HOT(draw_layer1_jobs)(int mark, int j0, int j1)
{
    draw_layer_jobs_l(1, mark, j0, j1);
}

static void CPS_HOT(draw_layer2_jobs)(int mark, int j0, int j1)
{
    draw_layer_jobs_l(2, mark, j0, j1);
}

static void CPS_HOT(draw_layer3_jobs)(int mark, int j0, int j1)
{
    draw_layer_jobs_l(3, mark, j0, j1);
}

static void CPS_HOT(draw_sprite_jobs)(int j0, int j1)
{
    const int Y0 = band_y0 + CPS_PIC_TOP;
    const int wx0 = band_wx0, wx1 = band_wx1, stride = band_stride;
    uint16_t *const fb = band_fb - wx0;
    for (int j = j0; j < j1; j++)
    {
        const job_t *J = &jobs[j];
        if (chain_k != nchain)
            pump();
        const sprite_tile_t *t = &tiles[J->a];
        const int rows = J->rows;
        const uint32_t *src = J->src;
        fetch_wait(src + 2u * (unsigned)rows);
        const int x0 = t->x - CPS_PIC_LEFT;
        const uint16_t *pal = &colours[t->cf & 0x1ff];
        const int whole = x0 >= wx0 && x0 <= wx1 - 16;
        if (!CPS_REF_SPRITES && whole && !band_marks)
        {
            /* wholly inside the band's columns, no priority: the rows
             * fetched are from the lowest in memory, a flipped tile's first
             * the last of them */
            const uint32_t *row = src + (T_FLIPY(t) ? 2 * (rows - 1) : 0);
            const int step = T_FLIPY(t) ? -2 : 2;
            uint16_t *d = fb + J->r * stride + x0;
            if (T_FLIPX(t))
                for (int rr = 0; rr < rows; rr++, row += step, d += stride)
                {
                    const uint32_t lo = rev8(row[1]), hi = rev8(row[0]);
                    put8(d, lo, opaque8(lo), pal);
                    put8(d + 8, hi, opaque8(hi), pal);
                }
            else
                for (int rr = 0; rr < rows; rr++, row += step, d += stride)
                {
                    const uint32_t lo = row[0], hi = row[1];
                    put8(d, lo, opaque8(lo), pal);
                    put8(d + 8, hi, opaque8(hi), pal);
                }
            continue;
        }
        const int ty_a = Y0 + J->r - t->y; /* the tile's row at the job's first */
        const int m_lo = T_FLIPY(t) ? 15 - (ty_a + rows - 1) : ty_a;
        for (int rr = 0; rr < rows; rr++)
        {
            const int r = J->r + rr, ty0 = ty_a + rr;
            const uint32_t *row = src + ((T_FLIPY(t) ? 15 - ty0 : ty0) - m_lo) * 2;
            uint32_t lo = row[0], hi = row[1];
            if (T_FLIPX(t))
            {
                const uint32_t l2 = rev8(hi);
                hi = rev8(lo);
                lo = l2;
            }
            uint32_t op_lo = opaque8(lo), op_hi = opaque8(hi);
            if (!(op_lo | op_hi))
                continue;
            uint16_t *d = fb + r * stride;
            if (!whole)
            {
                /* the window's edges */
                const int a0 = x0 < wx0 ? wx0 - x0 : 0, a1 = x0 > wx1 - 16 ? wx1 - x0 : 16;
                op_lo &= range8(a0 < 8 ? a0 : 8, a1 < 8 ? a1 : 8);
                op_hi &= range8(a0 > 8 ? a0 - 8 : 0, a1 > 8 ? a1 - 8 : 0);
            }
#if CPS_REF_SPRITES
            /* MAME's priority bitmap, as it is: drawn where neither covered
             * nor had by a sprite before; every pixel marks the place (31) */
            for (int p = 0; p < 16; p++)
            {
                const uint32_t w = p < 8 ? lo : hi, op = p < 8 ? op_lo : op_hi;
                const int q = p & 7;
                if (!((op >> (4 * q + 3)) & 1))
                    continue;
                const int xx = x0 + p;
                const uint32_t bit = 1u << (xx & 31);
                if (!((cover[r][xx >> 5] | touched[r][xx >> 5]) & bit))
                    d[xx] = pal[(w >> (4 * q)) & 15];
                touched[r][xx >> 5] |= bit;
            }
            continue;
#endif
            if (!band_marks)
            {
                put8(d + x0, lo, op_lo, pal);
                put8(d + x0 + 8, hi, op_hi, pal);
                continue;
            }
            /* not where the layer below covers them: within the band's
             * columns, 16 pixels at a time as bits */
            if (whole)
            {
                const unsigned o = nib_bits(op_lo) | nib_bits(op_hi) << 8;
                const int i = x0 >> 5, sft = x0 & 31;
                const uint32_t *const cv = cover[r];
                const uint64_t c64 = cv[i] | (i + 1 < PW ? (uint64_t)cv[i + 1] << 32 : 0);
                const unsigned drawn = o & ~(unsigned)(c64 >> sft);
                put8(d + x0, lo, op_lo & bits_nib(drawn & 0xff), pal);
                put8(d + x0 + 8, hi, op_hi & bits_nib(drawn >> 8), pal);
                continue;
            }
            for (int p = 0; p < 16; p++)
            {
                const uint32_t w = p < 8 ? lo : hi, op = p < 8 ? op_lo : op_hi;
                const int q = p & 7;
                if (!((op >> (4 * q + 3)) & 1))
                    continue;
                const int xx = x0 + p;
                if (!(cover[r][xx >> 5] & (1u << (xx & 31))))
                    d[xx] = pal[(w >> (4 * q)) & 15];
            }
        }
    }
}

/* the jobs listed, drawn in turn; then the lists are empty again, but for
 * the step being listed (if any), which goes on */
static void CPS_HOT(draw_jobs)(void)
{
    for (int s = 0; s < nsteps; s++)
    {
        const int j0 = steps[s].first, j1 = s + 1 < nsteps ? steps[s + 1].first : njobs;
        if (j0 == j1)
            continue;
        CPS_PROF_START(t1);
        if (steps[s].l == 0)
            draw_sprite_jobs(j0, j1);
        else if (steps[s].l == 1)
            draw_layer1_jobs(steps[s].mark, j0, j1);
        else if (steps[s].l == 2)
            draw_layer2_jobs(steps[s].mark, j0, j1);
        else
            draw_layer3_jobs(steps[s].mark, j0, j1);
        CPS_PROF_ADD(steps[s].l == 0 ? 8 : 4 + steps[s].l, t1);
    }
    /* the DMA is done: every job's rows have landed (the last entry's end is
     * the last job's) */
    while (cps_fetch_busy())
        ;
    if (nsteps)
    {
        steps[0] = steps[nsteps - 1];
        steps[0].first = 0;
        nsteps = 1;
    }
    lists_reset();
}

static void CPS_HOT(lists_reset)(void)
{
    njobs = 0;
    nstage = stage_k = 0;
    nchain = chain_k = 0;
#if !(defined(PICO_ON_DEVICE) && PICO_ON_DEVICE)
    /* on the host: what is drawn before it is copied shows */
    memset(stage, 0x5a, sizeof(stage));
#endif
}

/* a job, its graphics (words from `from`, NULL for none) to be fetched */
static job_t *CPS_HOT(new_job)(const uint32_t *from, unsigned words)
{
    if (njobs == CPS_STAGE_JOBS || (!CPS_NO_FETCH && (nstage + words > CPS_STAGE_WORDS || nchain + 8 > CHAIN_PAIRS)))
    {
        /* full: what is listed is drawn first */
        CPS_PROF_START(t0);
        draw_jobs();
        CPS_PROF_SUB(13, t0); /* not listing */
    }
    job_t *J = &jobs[njobs++];
    J->src = NULL;
#if CPS_NO_FETCH
    /* drawn from PSRAM, through the cache (to time the fetch against) */
    J->src = from;
    (void)words;
    return J;
#endif
    if (from)
    {
        J->src = stage + nstage;
        chain_words[nchain] = words;
        chain_srcs[nchain] = cps_fetch_src(from);
        nchain++;
        nstage += words;
    }
    return J;
}


static void begin_step(int l, int mark)
{
    steps[nsteps].l = (uint8_t)l;
    steps[nsteps].mark = (uint8_t)mark;
    steps[nsteps].first = (uint16_t)njobs;
    nsteps++;
}

/* the jobs of tile layer l on band rows prow..prow+n-1 (picture rows
 * y0..y0+n-1), scrolled by sx (scroll2's row scroll: a row at a time), its
 * columns wx0..wx1-1; mark: the layer is below the sprites */
CPS_INLINE void list_layer_l(const int l, int y0, int n, int32_t sx, int mark, int prow, int wx0, int wx1)
{
    const layer_t *L = &layers[l];
    const unsigned sh = l == 1 ? 3 : l == 2 ? 4 : 5; /* the tile's size: 8, 16, 32 */
    const unsigned ts = 1u << sh, wmask = (64u << sh) - 1;
    const int kind = l == 1 ? K_SCROLL1 : l == 2 ? K_SCROLL2 : K_SCROLL3;
    const uint32_t ntiles = l == 1 ? n8 : l == 2 ? n16 : n32;
    const unsigned tile_words = l == 1 ? 16 : l == 2 ? 32 : 128; /* the words of a tile */
    const unsigned row_words = row_words_of(l);                  /* the words of its rows' stride */
    const unsigned colshift = l == 1 ? 5 : l == 2 ? 4 : 3;
    const uint32_t *vram = (const uint32_t *)L->vram; /* the code in the low half, the attributes high */
    const unsigned px0 = (unsigned)(CPS_PIC_LEFT + sx + wx0) & wmask;
    const unsigned c0 = px0 >> sh, tx0 = px0 & (ts - 1);
    const int ncols = (int)((tx0 + (unsigned)(wx1 - wx0) + ts - 1) >> sh);

    /* the last map entry found wholly transparent (per column parity, for
     * scroll1's halves): a layer's empty tiles are mostly one code */
    uint32_t blank[2] = {0, 0};
    uint8_t blank_ok[2] = {0, 0};
    int r = 0;
    while (r < n)
    {
        const unsigned py = (unsigned)(y0 + r + CPS_PIC_TOP + L->scrolly) & wmask;
        const unsigned row = py >> sh, ty0 = py & (ts - 1);
        int rows = (int)(ts - ty0);
        if (rows > n - r)
            rows = n - r;
        /* the map's offset of the row (MAME's tilemap0/1/2_scan) */
        unsigned rowbase;
        if (l == 1)
            rowbase = (row & 0x1f) + ((row & 0x20) << 6);
        else if (l == 2)
            rowbase = (row & 0x0f) + ((row & 0x30) << 6);
        else
            rowbase = (row & 0x07) + ((row & 0x38) << 6);
        for (int k = 0; k < ncols; k++)
        {
            const unsigned col = (c0 + (unsigned)k) & 63;
            const uint32_t e = vram[rowbase + (col << colshift)];
            const unsigned par = l == 1 ? (col & 1) : 0;
            if (blank_ok[par] && e == blank[par])
                continue;
            uint32_t code = e & 0xffff;
            const unsigned attr = e >> 16;
            if (l == 3)
                code &= 0x3fff;
            const int32_t t = map_code(kind, code);
            const unsigned group = (attr >> 7) & 3;
            const unsigned hi = mark ? high_pens[group] : 0;
            if (t < 0 && !(hi & 0x8000))
            {
                blank[par] = e; /* not mapped: transparent, nothing covering */
                blank_ok[par] = 1;
                continue;
            }
            const unsigned fy = (attr >> 6) & 1;
            const uint32_t *from = NULL;
            /* the rows fetched: from the lowest in memory */
            const unsigned m_lo = fy ? ts - ty0 - (unsigned)rows : ty0;
            if (t >= 0)
            {
                uint32_t tt = (uint32_t)t;
                if (tt >= ntiles)
                    tt %= ntiles;
                if (!(hi & 0x8000) &&
                    (l == 1 ? empty8(tt, col & 1) : l == 2 ? empty16(tt) : empty32(tt)))
                {
                    blank[par] = e; /* wholly transparent, nothing covering */
                    blank_ok[par] = 1;
                    continue;
                }
                from = &gfx[tt * tile_words + m_lo * row_words];
            }
            job_t *J = new_job(from, (unsigned)rows * row_words);
            J->a = (int16_t)(wx0 + k * (int)ts - (int)tx0); /* the tile's left edge on the picture */
            J->pal = (uint16_t)(0x200u * (unsigned)l + 16 * (attr & 0x1f));
            J->r = (uint8_t)(prow + r);
            J->rows = (uint8_t)rows;
            J->ty = (uint8_t)ty0;
            J->fl = (uint8_t)(((attr >> 5) & 1) * J_FX | fy * J_FY | (l == 1 && (col & 1)) * J_HALF |
                              group << J_GROUP);
        }
        r += rows;
    }
}

static void CPS_HOT(list_layer)(int l, int y0, int n, int32_t sx, int mark, int prow, int wx0, int wx1)
{
    if (l == 1)
        list_layer_l(1, y0, n, sx, mark, prow, wx0, wx1);
    else if (l == 2)
        list_layer_l(2, y0, n, sx, mark, prow, wx0, wx1);
    else
        list_layer_l(3, y0, n, sx, mark, prow, wx0, wx1);
}

/* the jobs of the sprites over band `band` (picture rows y0..y0+n-1),
 * columns wx0..wx1-1 */
static void CPS_HOT(list_sprites)(int band, int y0, int n, int wx0, int wx1)
{
    const int Y0 = y0 + CPS_PIC_TOP;
    /* the last first: each over the ones before, the first entry in front
     * (the reference: the first first, as MAME, see the top) */
    const int k0 = band_start[band], k1 = band_start[band + 1];
    for (int i = k0; i < k1; i++)
    {
        const int k = CPS_REF_SPRITES ? i : k1 - 1 - (i - k0);
        const sprite_tile_t *t = &tiles[band_tiles[k]];
        const int x0 = t->x - CPS_PIC_LEFT;
        if (x0 >= wx1 || x0 <= wx0 - 16)
            continue;
        /* its rows in the band: those where the tile's row is 0-15 */
        int ra = t->y - Y0, rb = ra + 16;
        if (ra < 0)
            ra = 0;
        if (rb > n)
            rb = n;
        if (ra >= rb)
            continue;
        const int ty_a = Y0 + ra - t->y;
        const int m_lo = T_FLIPY(t) ? 15 - (ty_a + (rb - ra) - 1) : ty_a;
        job_t *J = new_job(&gfx[(uint32_t)t->code * 32 + (unsigned)m_lo * 2], 2u * (unsigned)(rb - ra));
        J->a = (int16_t)band_tiles[k];
        J->r = (uint8_t)ra;
        J->rows = (uint8_t)(rb - ra);
    }
}

/* the star layers' stars on rows y0..y0+n-1, columns wx0..wx1-1 (fb[0] is
 * column wx0) */
static void stars_band(int y0, int n, uint16_t *fb, int stride, int wx0, int wx1)
{
    for (int layer = 0; layer < 2; layer++)
    {
        if (!stars_on[layer])
            continue;
        const uint16_t *pal = &colours[layer == 0 ? 0xa00 : 0x800];
        const uint8_t *grid = cps_m.stars + layer * 4096;
        for (int r = 0; r < n; r++)
        {
            const int row = (y0 + r + CPS_PIC_TOP + stars_y[layer]) & 0xff;
            uint32_t cells[4];
            memcpy(cells, grid + row * 16, 16);
            const uint8_t *c = (const uint8_t *)cells;
            uint16_t *d = fb + r * stride;
            for (int col = 0; col < 16; col++)
            {
                const unsigned s = c[col];
                if ((s & 0x1f) == 0x0f)
                    continue;
                const int x = ((col * 32 - stars_x[layer] + (s & 0x1f)) & 0x1ff) - CPS_PIC_LEFT - wx0;
                if ((unsigned)x < (unsigned)(wx1 - wx0))
                    d[x] = pal[((s & 0xe0) >> 1) + stars_shade[s >> 7]];
            }
        }
    }
}

/* rows y0..y0+n-1 of one band, its columns wx0..wx1-1 (fb[0] is column wx0) */
static void CPS_HOT(render_band)(uint16_t *fb, int stride, int y0, int n, int wx0, int wx1)
{
    const int band = y0 / 16;
    const uint16_t bg = colours[0xbff];
    const int ww = wx1 - wx0;
    for (int r = 0; r < n; r++)
    {
        uint16_t *d = fb + r * stride;
        for (int x = 0; x < ww; x++)
            d[x] = bg;
    }
    if (stars_on[0] | stars_on[1])
        stars_band(y0, n, fb, stride, wx0, wx1);
    const int has_sprites = band_start[band + 1] > band_start[band] && (cps_video_mask & 8);
    /* a layer marks its covering pens only for sprites drawn after it */
    band_marks = 0;
    for (int i = 0; i < 3; i++)
        if (order[i + 1] == 0 && order[i] != 0 && layers[order[i]].enable && has_sprites)
            band_marks = 1;
    if (band_marks)
        for (int r = 0; r < n; r++)
            for (int w = wx0 >> 5; w <= (wx1 - 1) >> 5; w++)
                cover[r][w] = 0;
#if CPS_REF_SPRITES
    if (has_sprites)
        for (int r = 0; r < n; r++)
            for (int w = wx0 >> 5; w <= (wx1 - 1) >> 5; w++)
                cover[r][w] = touched[r][w] = 0;
#endif
    /* the layers' and sprites' tiles listed, their graphics fetched while
     * the next are listed, then drawn */
    band_fb = fb;
    band_stride = stride;
    band_y0 = y0;
    band_wx0 = wx0;
    band_wx1 = wx1;
    nsteps = 0;
    CPS_PROF_START(t1);
    int sprites_done = 0; /* sprites again later in the order draw nothing (see the top) */
    for (int i = 0; i < 4; i++)
    {
        const int l = order[i];
        if (l == 0)
        {
            if (has_sprites && (CPS_REF_SPRITES || !sprites_done))
            {
                begin_step(0, 0);
                list_sprites(band, y0, n, wx0, wx1);
                pump();
            }
            sprites_done = 1;
            continue;
        }
        if (!layers[l].enable || !(cps_video_mask & (1 << (l - 1))))
            continue;
        const int mark = band_marks && i < 3 && order[i + 1] == 0;
        begin_step(l, mark);
        if (l == 2 && rowscroll)
        {
            /* each line its own X: the lines with the same one listed
             * together (Mega Man and Street Fighter Zero keep row scroll on
             * with one X a band) */
            for (int r = 0; r < n;)
            {
                const uint16_t x = other[(y0 + r + CPS_PIC_TOP + other_offs) & 0x3ff];
                int k = r + 1;
                while (k < n && other[(y0 + k + CPS_PIC_TOP + other_offs) & 0x3ff] == x)
                    k++;
                list_layer(2, y0 + r, k - r, layers[2].scrollx + x, mark, r, wx0, wx1);
                r = k;
            }
        }
        else
            list_layer(l, y0, n, layers[l].scrollx, mark, 0, wx0, wx1);
        pump();
    }
    CPS_PROF_ADD(13, t1);
    draw_jobs();
}

void CPS_HOT(cps_render_rows)(uint16_t *fb, int stride, int y0, int y1)
{
    CPS_PROF_START(t0);
    for (int y = y0; y < y1;)
    {
        int n = 16 - (y & 15);
        if (n > y1 - y)
            n = y1 - y;
        render_band(fb + (y - y0) * stride, stride, y, n, 0, CPS_W);
        y += n;
    }
    CPS_PROF_ADD(4, t0);
}

/* ---------------------------------------------------------------------------
 * The turned views (cps_render_view): the raster drawn in cells of up to
 * CPS_VIEW_CELL x 16 pixels, within one band (the sprites are listed per
 * band), each then copied turned into the canvas. A band of the view is a
 * strip of the raster: for the upright view up to CPS_VIEW_CELL of its
 * columns, from the right; turned 180 degrees, up to 16 of its rows, from
 * the bottom.
 * ------------------------------------------------------------------------ */

/* The cells' width: the fewer cells, the less each layer's tiles and the
 * band's sprite list are gone over again (64: about a third less drawing
 * than 16, at 2 KB). The upright view's bands up to this many rows (cps1.h). */
#ifndef CPS_VIEW_CELL
#define CPS_VIEW_CELL 64
#endif
static uint16_t CPS_RAM_DATA cell[CPS_VIEW_CELL * 16];

void CPS_HOT(cps_render_view)(int view, uint16_t *fb, int stride, int v0, int v1)
{
    CPS_PROF_START(t0);
    for (int v = v0; v < v1;)
    {
        if (view == CPS_VIEW_UPRIGHT)
        {
            /* view rows v..v+n-1: the raster's columns 383-v down to
             * 384-v-n, all its rows */
            int n = CPS_VIEW_CELL - (v % CPS_VIEW_CELL);
            if (n > v1 - v)
                n = v1 - v;
            const int wx0 = CPS_W - v - n, wx1 = CPS_W - v;
            for (int y = 0; y < CPS_H; y += 16)
            {
                render_band(cell, n, y, 16, wx0, wx1);
                /* raster (wx0 + x, y + r) to view (y + r, 383 - wx0 - x):
                 * two pixels a store (y and the stride are even) */
                for (int x = 0; x < n; x++)
                {
                    uint32_t *d = (uint32_t *)(fb + (CPS_W - 1 - wx0 - x - v0) * stride + y);
                    const uint16_t *c = cell + x;
                    for (int r = 0; r < 16; r += 2)
                        d[r / 2] = c[n * r] | (uint32_t)c[n * (r + 1)] << 16;
                }
            }
            v += n;
        }
        else
        {
            /* view rows v..v+n-1: the raster's rows 223-v up to 224-v-n, in
             * cells of 16 columns, all turned */
            const int rb = CPS_H - 1 - v; /* the raster row of view row v */
            int n = (rb & 15) + 1;        /* up to the band's first row */
            if (n > v1 - v)
                n = v1 - v;
            const int ry0 = rb - n + 1;
            for (int x = 0; x < CPS_W; x += CPS_VIEW_CELL)
            {
                render_band(cell, CPS_VIEW_CELL, ry0, n, x, x + CPS_VIEW_CELL);
                /* raster (x + c, ry0 + r) to view (383 - x - c, 223 - ry0 - r) */
                for (int r = 0; r < n; r++)
                {
                    uint16_t *d = fb + (CPS_H - 1 - ry0 - r - v0) * stride + (CPS_W - 1 - x);
                    const uint16_t *c = cell + CPS_VIEW_CELL * r;
                    for (int k = 0; k < CPS_VIEW_CELL; k++)
                        d[-k] = c[k];
                }
            }
            v += n;
        }
    }
    CPS_PROF_ADD(4, t0);
}

#if CPS_FRAME_STATS
/* the fetch's speed (main.cpp prints it): cycles for 4 KB of tiles spread
 * over the graphics, by the DMA in pieces of 128 bytes, in one piece, in
 * pieces of 64 bytes, and read by the CPU through the cache */
void cps_fetch_bench(uint32_t *cycles)
{
    if (!gfx || n16 < 64)
        return;
    uint32_t *const dst = (uint32_t *)cell; /* 2 KB, used only while a turned view is drawn */
    uint32_t bw[33], bs[33];
    cycles[4] = 0;
    for (int test = 0; test < 3; test++)
    {
        const unsigned words = test == 0 ? 32 : test == 1 ? 512 : 16, n = 512 / words;
        for (unsigned i = 0; i < n; i++)
        {
            bw[i] = words;
            bs[i] = cps_fetch_src(&gfx[((i * 7919u + 101u * test) % n16) * 32]);
        }
        bw[n] = bs[n] = 0;
        const uint32_t t0 = cps_cycles();
        cps_fetch_kick(dst, bw, bs);
        while (cps_fetch_busy())
            ;
        cycles[test] = cps_cycles() - t0;
        /* the words copied, against the CPU's reads */
        for (unsigned i = 0; i < n; i++)
            for (unsigned w = 0; w < words; w++)
                if (dst[i * words + w] != gfx[((i * 7919u + 101u * test) % n16) * 32 + w])
                    cycles[4]++;
    }
    uint32_t sum = 0;
    const uint32_t t0 = cps_cycles();
    for (unsigned i = 0; i < 16; i++)
    {
        const volatile uint32_t *p = &gfx[((i * 104729u + 13u) % n16) * 32];
        for (int w = 0; w < 32; w++)
            sum += p[w];
    }
    cycles[3] = cps_cycles() - t0;
    dst[0] = sum;
}
#endif
