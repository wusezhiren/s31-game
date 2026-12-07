/*
 * CPS1: the 68000's side of the board and the frame, after MAME's
 * capcom/cps1.cpp (main_map, cps1_dsw_r, the latches, cps1_interrupt, the
 * cps1_10MHz machine config) and capcom/cps1_v.cpp (cps1_cps_a_w,
 * cps1_cps_b_r/w, cps1_build_palette, cps1_objram_latch) (license
 * BSD-3-Clause, copyright-holders Paul Leaman).
 *
 * The 68000's memory map (main_map):
 *   000000-3fffff  ROM
 *   800000-800007  the players' inputs (P2 in the high byte), mirrored
 *   800018-80001f  the system inputs and DIP switches A, B, C, in the high
 *                  bytes
 *   800030-800037  coin counters and lockouts (not emulated)
 *   800100-80013f  the CPS-A's registers (written only)
 *   800040, 800048 Forgotten Worlds: the dials' counters reset (uPD4701)
 *   800052-800055  ... player 1's dial read, 80005a-80005d player 2's
 *   800140-80017f  the CPS-B's: where its registers are differs from board
 *                  to board (cps_cpsb_t); what it reads is its ID, the
 *                  multiplier's product, extra inputs, or 0xffff
 *   800180-800187  the sound command; 800188-80018f the second latch
 *   900000-92ffff  the graphics RAM: the tile maps, the sprite table, the
 *                  row scroll table and the palette, where the CPS-A's base
 *                  registers say
 *   ff0000-ffffff  work RAM
 * Interrupts: 2 at the start of vblank (line 240), held until acknowledged.
 *
 * The CPS-B copies the palette out of the graphics RAM when the palette base
 * register is written (MAME does it at once; so does this), and the sprite
 * table is latched at the start of vblank: the picture of a frame shows the
 * sprites of the frame before.
 *
 * From pico-robocop2's r2.c (from pico-robocop's, pico-system16's s16.c,
 * pico-tmnt's, pico-rastan's and pico-salamander's).
 */
#include "cps_internal.h"
#include "cps_bus.h"
#include "m68k.h"

cps_t CPS_EXT_BSS cps_m;

cps_page_t CPS_EXT_BSS cps_rd[256];
cps_wpage_t CPS_EXT_BSS cps_wr[256];
const uint16_t *CPS_EXT_BSS cps_fetch_page[CPS_FETCH_PAGES];

/* what is not mapped executes as zeros */
static const uint16_t zero_page[2048];

/* The 4 KB pages of the program ROM kept in SRAM, by their offset in the
 * ROM, in order of how much they are read (the host harness's --profile of
 * attract mode and scripted play): per set. */
#define NHOT_MAX 16
static uint16_t *hot_copy[NHOT_MAX]; /* the SRAM copies */
static uint16_t hot_page[NHOT_MAX];  /* their ROM offset / 4 KB */
static int nhot;

/* the SRAM copy of a page of the ROM, or NULL */
static const uint16_t *hot_copy_of(int page)
{
    for (int i = 0; i < nhot; i++)
        if (hot_page[i] == page)
            return hot_copy[i];
    return NULL;
}

#if CPS_FRAME_STATS
uint32_t cps_prof[CPS_NPROF];
#endif

/* the 68000's cycles of this frame run so far (the last frame's overshoot
 * included) */
static int32_t done;
static int32_t debt;
/* the 68000's interrupt lines (bit n: level n), held until acknowledged */
static uint8_t irq_lines;

uint32_t CPS_HOT(cps_main_cycle_now)(void)
{
    int32_t cycle = done + m68k_cycles_run();
    if (cycle < 0)
        cycle = 0;
    return (uint32_t)cycle;
}

uint32_t cps_frame_cycles(void)
{
    return cps_m.frame_cycles;
}

static int fast_cpu = 1;

/* 512 pixels of the 8 MHz pixel clock a line, 64 us: the clock / 15625; a
 * quarter more for the fast 68000 (the clock / 12500, 80 us) */
static void set_frame_cycles(void)
{
    cps_m.line_cycles = cps_m.hw->clock / (fast_cpu ? 12500u : 15625u);
    cps_m.frame_cycles = cps_m.line_cycles * CPS_LINES;
}

void cps_set_fast_cpu(int fast)
{
    fast_cpu = fast != 0;
    if (cps_m.hw)
        set_frame_cycles();
}

/* IRQ 2 is the IPL1 line, IRQ 4 IPL2: both held make level 6 (MAME's
 * raster interrupt at the time of vblank) */
/* not inlined: inlined, it took 1.5 KB of SRAM in Musashi's interrupt
 * entry */
static void __attribute__((noinline)) CPS_HOT(update_irq)(void)
{
    m68k_set_irq((irq_lines & (1 << 2) ? 2u : 0u) | (irq_lines & (1 << 4) ? 4u : 0u));
}

/* MAME's irqack_r: the acknowledge clears both IPL1 and IPL2 */
int CPS_HOT(cps_m68k_int_ack)(int level)
{
    (void)level;
    irq_lines &= (uint8_t) ~((1 << 2) | (1 << 4));
    update_irq();
    return M68K_INT_ACK_AUTOVECTOR;
}

static void CPS_HOT(add_event)(uint8_t kind, uint8_t value)
{
    if (cps_m.nevents >= CPS_MAX_EVENTS)
    {
        cps_m.stats.events_dropped++;
        return;
    }
    cps_event_t *e = &cps_m.events[cps_m.nevents++];
    e->cycle = cps_main_cycle_now();
    if (e->cycle >= cps_m.frame_cycles)
        e->cycle = cps_m.frame_cycles - 1;
    e->kind = kind;
    e->value = value;
}

/* --- The inputs ------------------------------------------------------------ */

/* 0x800000: the players, active low, P1 in the low byte */
static uint16_t CPS_HOT(in1)(void)
{
    uint32_t v = cps_m.inputs & 0xffff;
    if (cps_m.changer)
    {
        /* the CPS Changer's button 4 is the players' fourth bit */
        if (cps_m.inputs & CPS_IN_X4)
            v |= CPS_IN_B4;
        if (cps_m.inputs & CPS_IN_X_P2(CPS_IN_X4))
            v |= CPS_IN_P2(CPS_IN_B4);
    }
    return (uint16_t)~v;
}

/* 0x800018's high byte: coins, service, starts, active low */
static uint8_t CPS_HOT(in0)(void)
{
    unsigned v = 0xff;
    if ((cps_m.hw->eeprom || cps_m.hw->nvram) && (cps_m.inputs & CPS_IN_TEST))
        v &= ~0x40u; /* MAME's PORT_SERVICE_NO_TOGGLE(0x40): the games with an EEPROM or battery RAM */
    if (cps_m.changer)
    {
        /* MAME's sfzch port: buttons 5 and 6 and the pads' select buttons
         * where the arcade boards have coins and service (coin = select) */
        static const uint32_t bit[8] = {CPS_IN_X5,    CPS_IN_X_P2(CPS_IN_X5), CPS_IN_COIN1, CPS_IN_COIN2,
                                        CPS_IN_START1, CPS_IN_START2,         CPS_IN_X6,    CPS_IN_X_P2(CPS_IN_X6)};
        for (int i = 0; i < 8; i++)
            if (cps_m.inputs & bit[i])
                v &= ~(1u << i);
        return (uint8_t)v;
    }
    if (cps_m.inputs & CPS_IN_COIN1)
        v &= ~0x01u;
    if (cps_m.inputs & CPS_IN_COIN2)
        v &= ~0x02u;
    if (cps_m.inputs & CPS_IN_SERVICE)
        v &= ~0x04u;
    if (cps_m.inputs & CPS_IN_START1)
        v &= ~0x10u;
    if (cps_m.inputs & CPS_IN_START2)
        v &= ~0x20u;
    return (uint8_t)v;
}

/* Forgotten Worlds' dials (MAME's forgottn_map, upd4701_device): a 12-bit
 * counter each, read as how far it went since its last reset; the low byte
 * at the first word's low byte, the high 4 bits at the second's (its button
 * bits 12-15 are not wired). */
static uint16_t dial_read(unsigned o)
{
    const int p = o >= 0x5a;
    const unsigned d = (unsigned)(cps_m.dial[p] - cps_m.dial_start[p]) & 0xfff;
    return (uint16_t)((o - (p ? 0x5au : 0x52u)) >= 2 ? d >> 8 : d & 0xff);
}

static void dial_frame(void)
{
    static const uint32_t dec[2] = {CPS_IN_DIAL1_DEC, CPS_IN_DIAL2_DEC};
    static const uint32_t inc[2] = {CPS_IN_DIAL1_INC, CPS_IN_DIAL2_INC};
    for (int p = 0; p < 2; p++)
    {
        if (cps_m.inputs & dec[p])
            cps_m.dial[p] = (uint16_t)(cps_m.dial[p] - CPS_DIAL_STEP);
        if (cps_m.inputs & inc[p])
            cps_m.dial[p] = (uint16_t)(cps_m.dial[p] + CPS_DIAL_STEP);
    }
}

/* ---------------------------------------------------------------------------
 * The page tables: the map is fixed
 * ------------------------------------------------------------------------ */

static void map_page(int p, const uint16_t *rd, uint16_t *wr, uint32_t mask, uint32_t lo, uint32_t span,
                     uint8_t type)
{
    cps_rd[p].ptr = rd;
    cps_rd[p].mask = mask;
    cps_rd[p].lo = lo;
    cps_rd[p].span = span;
    cps_rd[p].type = type;
    cps_wr[p].ptr = wr;
    cps_wr[p].mask = mask;
    cps_wr[p].lo = lo;
    cps_wr[p].span = span;
    cps_wr[p].type = type;
}

/* --- Ganbare's M48T35 timekeeper ----------------------------------------------
 * MAME's machine/timekpr.cpp (license BSD-3-Clause, copyright-holders Aaron
 * Giles): 32 KB of battery RAM, which the 68000 sees in the work RAM's low
 * bytes (MAME's ganbare_ram_r/w: word n's low byte is the chip's byte n),
 * the clock's registers its last eight. The counters tick once a second and
 * are copied into the RAM unless the game holds R; the game sets the clock
 * while it holds W. MAME starts the clock at the host's time; here it starts
 * at the game's date, Tuesday 11 April 2000, 10:00:00. */
#define TK_REGS 0x7ff8 /* the control register, then the counters */
#define TK_DAY (TK_REGS + 4)
#define TK_W 0x80
#define TK_R 0x40
#define TK_ST 0x80 /* seconds: the oscillator stopped */
#define TK_CEB 0x20
#define TK_CB 0x10
#define TK_FRAME_MHZ 59637 /* CPS1's frames a second, x 1000 (8 MHz / 512 / 262) */

static void tk_put(unsigned n, uint8_t v)
{
    cps_m.ram[n] = (uint16_t)((cps_m.ram[n] & 0xff00) | v);
}

static void tk_to_ram(void)
{
    for (int i = 0; i < 8; i++)
        tk_put(TK_REGS + i, cps_m.tk.reg[i]);
}

static void tk_from_ram(void)
{
    for (int i = 0; i < 8; i++)
        cps_m.tk.reg[i] = (uint8_t)cps_m.ram[TK_REGS + i];
}

/* MAME's time_helper::inc_bcd */
static int inc_bcd(uint8_t *data, int mask, int min, int max)
{
    int bcd = (*data + 1) & mask, carry = 0;
    if ((bcd & 0x0f) > 9)
    {
        bcd &= 0xf0;
        bcd += 0x10;
    }
    if (bcd > max)
    {
        bcd = min;
        carry = 1;
    }
    *data = (uint8_t)((*data & ~mask) | (bcd & mask));
    return carry;
}

static int from_bcd(uint8_t v)
{
    return (v >> 4) * 10 + (v & 15);
}

static void tk_start(void)
{
    static const uint8_t start[8] = {0x00, 0x00, 0x00, 0x10, 0x03, 0x11, 0x04, 0x00};
    memcpy(cps_m.tk.reg, start, sizeof(start));
    cps_m.tk.century = 0x20;
    cps_m.tk.acc = 0;
    tk_to_ram();
}

/* MAME's timer_tick, once a second */
static void __attribute__((noinline)) tk_tick(void)
{
    uint8_t *r = cps_m.tk.reg;
    if ((r[1] & TK_ST) || (r[0] & TK_W))
        return;
    int carry = inc_bcd(&r[1], 0x7f, 0x00, 0x59);
    if (carry)
        carry = inc_bcd(&r[2], 0x7f, 0x00, 0x59);
    if (carry)
        carry = inc_bcd(&r[3], 0x3f, 0x00, 0x23);
    if (carry)
    {
        static const uint8_t daysinmonth[] = {0x31, 0x28, 0x31, 0x30, 0x31, 0x30,
                                              0x31, 0x31, 0x30, 0x31, 0x30, 0x31};
        inc_bcd(&r[4], 0x07, 0x01, 0x07);
        const int month = from_bcd(r[6]), year = from_bcd(r[7]);
        int maxdays = 0x31;
        if (month == 2 && year % 4 == 0)
            maxdays = 0x29;
        else if (month >= 1 && month <= 12)
            maxdays = daysinmonth[month - 1];
        carry = inc_bcd(&r[5], 0x3f, 0x01, maxdays);
    }
    if (carry)
        carry = inc_bcd(&r[6], 0x1f, 0x01, 0x12);
    if (carry)
        carry = inc_bcd(&r[7], 0xff, 0x00, 0x99);
    if (carry)
    {
        inc_bcd(&cps_m.tk.century, 0xff, 0x00, 0x99);
        if (r[4] & TK_CEB)
            r[4] ^= TK_CB;
    }
    if (!(r[0] & TK_R))
        tk_to_ram();
}

/* MAME's timekeeper_device::write, for the chip's byte n */
static void __attribute__((noinline)) tk_write(unsigned n, uint8_t data)
{
    if (n == TK_REGS)
    {
        if ((cps_m.tk.reg[0] & TK_W) && !(data & TK_W))
            tk_from_ram();
        if ((cps_m.tk.reg[0] & TK_R) && !(data & TK_W)) /* MAME's test, W */
            tk_to_ram();
        cps_m.tk.reg[0] = data;
    }
    else if (n == TK_DAY)
        cps_m.tk.reg[4] = (uint8_t)((cps_m.tk.reg[4] & ~TK_CEB) | (data & TK_CEB));
    tk_put(n, data);
}

static void map_pages(void)
{
    for (int p = 0; p < 256; p++)
        map_page(p, NULL, NULL, 0xffff, 0, 0x10000, CPS_PG_NONE);
    const uint16_t *rom = (const uint16_t *)cps_m.part[CPS_P_MAIN];
    const uint32_t rom_size = cps_m.part_size[CPS_P_MAIN];
    for (uint32_t p = 0; p < rom_size >> 16 && p < 0x40; p++)
        map_page((int)p, rom + (p << 15), NULL, 0xffff, 0, 0x10000, CPS_PG_ROM);
    for (int p = 0x40; p < 0x80; p++)
        map_page(p, NULL, NULL, 0xffff, 0, 0, CPS_PG_ROM); /* the rest of the ROM space: zeros */
    map_page(0x80, NULL, NULL, 0xffff, 0, 0, CPS_PG_IO);
    for (int p = 0; p < 3; p++)
        map_page(0x90 + p, cps_m.gfxram + p * 0x8000, cps_m.gfxram + p * 0x8000, 0xffff, 0, 0x10000, CPS_PG_GFXRAM);
    map_page(0xff, cps_m.ram, cps_m.ram, 0xffff, 0, 0x10000, CPS_PG_RAM);
    if (cps_m.hw->nvram)
        cps_wr[0xff].span = 0xfff0; /* the timekeeper's registers: the slow side */
    if (cps_m.hw->qsound)
    {
        /* the QSound board's (qsound_main_map): the sound ROM read, the
         * shared RAM, players 3 and 4 and the EEPROM, all on the slow side */
        map_page(0xf0, NULL, NULL, 0xffff, 0, 0, CPS_PG_QSOUND);
        map_page(0xf1, NULL, NULL, 0xffff, 0, 0, CPS_PG_QSOUND);
    }

    /* instruction fetches in the program's first 2 MB: 4 KB pages */
    for (int page = 0; page < CPS_FETCH_PAGES; page++)
    {
        const uint32_t ro = (uint32_t)page << 12;
        if (ro < rom_size)
        {
            const uint16_t *hot = hot_copy_of(page);
            cps_fetch_page[page] = hot ? hot : rom + ro / 2;
        }
        else
            cps_fetch_page[page] = zero_page;
    }
}

/* ---------------------------------------------------------------------------
 * The CPS-A and CPS-B
 * ------------------------------------------------------------------------ */

static inline void combine(uint16_t *r, unsigned v, unsigned mask)
{
    *r = (uint16_t)((*r & ~mask) | (v & mask));
}

/* MAME's cps1_build_palette: the pages the palette control register names
 * copied from the graphics RAM at the palette base; when the first pages are
 * left out, the next ones are taken from the base on. */
static void CPS_HOT(build_palette)(void)
{
    CPS_PROF_START(t0);
    const uint32_t wmask = CPS_GFXRAM_BYTES / 2 - 1;
    const uint32_t base = (uint32_t)(cps_base(CPS_A_PALETTE_BASE, 0x400) - cps_m.gfxram);
    const int pc = cps_m.cpsb->palette_control;
    const unsigned ctrl = pc >= 0 ? cps_m.cps_b[pc / 2] : 0;
    uint32_t src = base;
    for (int page = 0; page < 6; page++)
    {
        if ((ctrl >> page) & 1)
        {
            cps_palette_page(page, src & wmask);
            src += 0x200;
        }
        else if (src != base)
            src += 0x200;
    }
    cps_m.stats.palette_copies++;
    CPS_PROF_ADD(9, t0);
}

static void CPS_HOT(cps_a_w)(unsigned reg, unsigned v, unsigned mask)
{
    combine(&cps_m.cps_a[reg], v, mask);
    if (reg == CPS_A_PALETTE_BASE)
        build_palette();
}

static void __attribute__((noinline)) rast_sync(void);

/* the pixel of the line run now (512 a line), the counters brought to it */
static unsigned __attribute__((noinline)) raster_hpos(void)
{
    rast_sync();
    const int32_t c = (int32_t)cps_main_cycle_now() - (int32_t)((uint32_t)cps_m.rast.k * cps_m.line_cycles);
    return c <= 0 ? 0 : c >= (int32_t)cps_m.line_cycles ? 511 : (unsigned)((uint32_t)c * 512u / cps_m.line_cycles);
}

static unsigned CPS_HOT(cps_b_r)(unsigned offset)
{
    const cps_cpsb_t *b = cps_m.cpsb;
    if (cps_m.hw->rasters)
    {
        /* MAME's cps1_cps_b_r: the raster counters */
        if (offset == 0x0e)
            return ((cps_m.rast.counter[2] - raster_hpos() / 2) << 1 & 0x1fe) | (cps_m.cps_b[0x0e / 2] & 1);
        if (offset == 0x10 || offset == 0x12)
        {
            rast_sync();
            return cps_m.rast.counter[(offset >> 1) & 1] & 0x1ff;
        }
    }
    if ((int)offset == b->id_addr)
        return (uint16_t)b->id_value;
    if (b->mult_lo >= 0 && (int)offset == b->mult_lo)
        return ((uint32_t)cps_m.cps_b[b->mult_factor1 / 2] * cps_m.cps_b[b->mult_factor2 / 2]) & 0xffff;
    if (b->mult_hi >= 0 && (int)offset == b->mult_hi)
        return ((uint32_t)cps_m.cps_b[b->mult_factor1 / 2] * cps_m.cps_b[b->mult_factor2 / 2]) >> 16;
    if (cps_m.hw->in2_addr && offset == cps_m.hw->in2_addr)
    {
        if (!cps_m.six_buttons)
            return 0xff; /* the third player (none yet) */
        /* buttons 4-6: player 1 in bits 0-2, player 2 in bits 4-6 */
        const unsigned x = (cps_m.inputs / CPS_IN_X4) & 0x3f;
        return (uint16_t)~((x & 7) | (x & 0x38) << 1) & 0xff;
    }
    if (cps_m.hw->in3_addr && offset == cps_m.hw->in3_addr)
        return 0xff; /* the fourth */
    return 0xffff;
}

/* ---------------------------------------------------------------------------
 * The slow side of the bus: page 0x80
 * ------------------------------------------------------------------------ */

#ifndef PICO_ON_DEVICE
uint32_t cps_slow_count[256][2]; /* host harness: slow reads, writes per page */
#endif

/* the EEPROM's time: the 68000's cycles since the reset */
static uint64_t CPS_HOT(eeprom_now)(void)
{
    return (uint64_t)cps_m.frame * cps_m.frame_cycles + cps_main_cycle_now();
}

/* 0xf00000-0xf1ffff on the QSound board (MAME's qsound_main_map) */
static unsigned CPS_HOT(qsound_read)(unsigned a)
{
    const unsigned o = a & 0xffff;
    if ((a & 0xff0000) == 0xf00000)
    {
        /* the sound CPU's ROM as it is (Slam Masters' protection); MAME
         * reads 0 without its copy */
        const unsigned k = o >> 1;
        return cps_m.hw->audio_raw && k < cps_m.part_size[CPS_P_AUDIO] ? cps_m.part[CPS_P_AUDIO][k] | 0xff00u : 0;
    }
    if (o >= 0x8000 && o < 0xa000)
    {
        cps_m68k_changes++; /* the Z80's side of it changes between frames: not a polling loop to skip */
        return cps_qsound_ram_read(0, (o - 0x8000) >> 1) | 0xff00u;
    }
    if (o >= 0xe000)
    {
        cps_m68k_changes++;
        return cps_qsound_ram_read(1, (o - 0xe000) >> 1) | 0xff00u;
    }
    if (o == 0xc000 || o == 0xc002)
        return 0x00ff; /* players 3 and 4: none */
    if (o == 0xc006)
    {
        cps_m68k_changes++;
        return (unsigned)eeprom93c46_do(&cps_m.eeprom, eeprom_now());
    }
    return 0;
}

static unsigned CPS_HOT(read_word)(unsigned a)
{
#ifndef PICO_ON_DEVICE
    cps_slow_count[(a >> 16) & 0xff][0]++;
#endif
    const unsigned o = a & 0xffff;
    if (cps_rd[(a >> 16) & 0xff].type == CPS_PG_QSOUND)
        return qsound_read(a);
    if (cps_rd[(a >> 16) & 0xff].type != CPS_PG_IO)
        return 0;
    if (o < 0x08)
        return in1();
    if (o >= 0x18 && o < 0x20)
    {
        const unsigned k = (o - 0x18) >> 1;
        const unsigned in = k == 0 ? in0() : cps_m.dsw[k - 1];
        return (in << 8) | 0xff;
    }
    if (o == 0x17a && cps_m.hw->eeprom == CPS_EEPROM_PANG3)
    {
        /* Pang! 3's EEPROM, in the CPS-B's range (MAME's init_pang3b) */
        cps_m68k_changes++;
        return (unsigned)eeprom93c46_do(&cps_m.eeprom, eeprom_now());
    }
    if (o >= 0x140 && o < 0x180)
    {
        cps_m68k_changes++;
        return cps_b_r(o - 0x140);
    }
    if (cps_m.dial_on && ((o >= 0x52 && o < 0x56) || (o >= 0x5a && o < 0x5e)))
        return dial_read(o);
    return 0;
}

unsigned CPS_HOT(cps_m68k_read16_slow)(unsigned a)
{
    CPS_PROF_START(t0);
    const unsigned w = read_word(a);
    CPS_PROF_ADD(12, t0);
    return w;
}

unsigned CPS_HOT(cps_m68k_read8_slow)(unsigned a)
{
    CPS_PROF_START(t0);
    const unsigned w = read_word(a & ~1u);
    const unsigned r = (a & 1) ? (w & 0xff) : (w >> 8);
    CPS_PROF_ADD(12, t0);
    return r;
}

/* a write of 16 bits or 8 (mask: the byte lanes, 0xff00 the high one) */
static void CPS_HOT(write_slow)(unsigned a, unsigned v, unsigned mask)
{
#ifndef PICO_ON_DEVICE
    cps_slow_count[(a >> 16) & 0xff][1]++;
#endif
    const unsigned o = a & 0xffff;
    if (cps_wr[(a >> 16) & 0xff].type == CPS_PG_QSOUND)
    {
        /* the shared RAM and the EEPROM's lines take the low byte; the coin
         * control of players 3 and 4 (0xf1c004) is not kept */
        if ((a & 0xff0000) == 0xf10000 && (mask & 0xff))
        {
            if (o >= 0x8000 && o < 0xa000)
                cps_qsound_ram_write(0, (o - 0x8000) >> 1, (uint8_t)v);
            else if (o >= 0xe000)
                cps_qsound_ram_write(1, (o - 0xe000) >> 1, (uint8_t)v);
            else if (o == 0xc006)
                eeprom93c46_write(&cps_m.eeprom, v & 1, (v >> 6) & 1, (v >> 7) & 1, eeprom_now());
        }
        cps_m68k_changes++;
        return;
    }
    if (cps_wr[(a >> 16) & 0xff].type == CPS_PG_RAM)
    {
        /* the timekeeper's registers (cps_m.hw->nvram) */
        combine(&cps_m.ram[o >> 1], v, mask & 0xff00);
        if (mask & 0xff)
            tk_write(o >> 1, (uint8_t)v);
        return;
    }
    if (cps_wr[(a >> 16) & 0xff].type != CPS_PG_IO)
        return;
    if (o >= 0x100 && o < 0x140)
        cps_a_w((o - 0x100) >> 1, v, mask);
    else if (o == 0x17a && cps_m.hw->eeprom == CPS_EEPROM_PANG3)
    {
        if (mask & 0xff)
            eeprom93c46_write(&cps_m.eeprom, v & 1, (v >> 6) & 1, (v >> 7) & 1, eeprom_now());
    }
    else if (o >= 0x140 && o < 0x180)
    {
        const unsigned r = o - 0x140;
        if (cps_m.hw->rasters && (r == 0x0e || r == 0x10 || r == 0x12))
            rast_sync(); /* the counters as of now, before the write */
        combine(&cps_m.cps_b[r >> 1], v, mask);
        const unsigned d = cps_m.cps_b[r >> 1];
        if (cps_m.hw->rasters && r == 0x0e)
            cps_m.rast.reload[2] = (uint16_t)(d >> 1 & 0xff);
        else if (cps_m.hw->rasters && (r == 0x10 || r == 0x12))
        {
            /* MAME's cps1_cps_b_w: bit 15 reloads the counter now */
            cps_m.rast.reload[(r >> 1) & 1] = (uint16_t)(d & 0x1ff);
            if (d & 0x8000)
                cps_m.rast.counter[(r >> 1) & 1] = cps_m.rast.reload[(r >> 1) & 1];
        }
        if (cps_m.hw->rasters && (r == 0x0e || r == 0x10 || r == 0x12))
        {
            /* the next interrupt may have moved: the run planned again */
            cps_m.rast.cut = 1;
            m68k_end_timeslice();
        }
    }
    else if (cps_m.hw->qsound)
        ; /* no sound latches on the QSound board */
    else if (o >= 0x180 && o < 0x188)
    {
        /* MAME's cps1_soundlatch_w: the low byte, or the high one alone */
        add_event(CPS_EV_LATCH, (uint8_t)((mask & 0xff) ? v & 0xff : v >> 8));
        cps_m.stats.latch_writes++;
    }
    else if (o >= 0x188 && o < 0x190)
    {
        if (mask & 0xff)
            add_event(CPS_EV_LATCH2, (uint8_t)(v & 0xff));
    }
    else if (cps_m.dial_on && (o == 0x40 || o == 0x48) && (mask & 0xff))
        cps_m.dial_start[o == 0x48] = cps_m.dial[o == 0x48];
    cps_m68k_changes++;
}

void CPS_HOT(cps_m68k_write16_slow)(unsigned a, unsigned v)
{
    CPS_PROF_START(t0);
    write_slow(a & 0xffffff, v & 0xffff, 0xffff);
    CPS_PROF_ADD(12, t0);
}

void CPS_HOT(cps_m68k_write8_slow)(unsigned a, unsigned v)
{
    CPS_PROF_START(t0);
    v &= 0xff;
    if (a & 1)
        write_slow(a & 0xfffffe, v, 0x00ff);
    else
        write_slow(a & 0xfffffe, v << 8, 0xff00);
    CPS_PROF_ADD(12, t0);
}

/* ---------------------------------------------------------------------------
 * Life cycle
 * ------------------------------------------------------------------------ */

void cps_init(cps_fmt_t fmt, int samplerate)
{
    cps_m.fmt = fmt;
    cps_m.samplerate = samplerate;
    cps_m.running = 0;
    cps_m.set = -1;
    for (int p = 0; p < CPS_FETCH_PAGES; p++)
        cps_fetch_page[p] = zero_page;
    cps_video_init();
}

/* The hot pages of each game, by ROM offset / 4 KB, measured on its first
 * version (the host harness's --profile): Ghouls'n Ghosts' from attract mode
 * and play (74% of the instructions; tested on the board in wave 1), the
 * others' from scripted play (64-94%). Other versions are laid out alike, or
 * only run slower. */
typedef struct
{
    uint8_t n;
    uint8_t page[NHOT_MAX];
} hot_pages_t;

static const hot_pages_t hot_pages[CPS_SET_COUNT] = {
    [CPS_SET_GHOULS] = {8, {0, 84, 14, 13, 85, 4, 21, 104}},
    [CPS_SET_STRIDER] = {8, {111, 0, 108, 1, 112, 105, 27, 6}},
    [CPS_SET_FORGOTTN] = {8, {0, 4, 8, 3, 6, 20, 1, 7}},
    [CPS_SET_DYNWAR] = {8, {0, 11, 9, 4, 6, 8, 10, 65}},
    [CPS_SET_WILLOW] = {8, {47, 1, 59, 2, 15, 3, 56, 44}},
    [CPS_SET_UNSQUAD] = {8, {0, 6, 7, 13, 11, 1, 67, 10}},
    [CPS_SET_FFIGHT] = {8, {0, 22, 5, 8, 3, 97, 4, 2}},
    [CPS_SET_MSWORD] = {8, {4, 0, 3, 2, 11, 8, 5, 7}},
    [CPS_SET_MTWINS] = {8, {0, 2, 14, 15, 3, 5, 13, 1}},
    [CPS_SET_NEMO] = {8, {87, 0, 2, 65, 3, 1, 5, 66}},
    [CPS_SET_CAWING] = {8, {0, 100, 2, 101, 79, 1, 20, 66}},
    [CPS_SET_G3WONDERS] = {8, {1, 109, 110, 15, 35, 0, 111, 30}},
    [CPS_SET_KOD] = {8, {0, 6, 15, 13, 1, 7, 2, 8}},
    [CPS_SET_CAPTCOMM] = {8, {0, 7, 5, 1, 4, 3, 28, 26}},
    [CPS_SET_KNIGHTS] = {8, {0, 15, 11, 3, 14, 7, 1, 9}},
    [CPS_SET_G1941] = {8, {0, 1, 84, 15, 85, 2, 40, 4}},
    [CPS_SET_MERCS] = {8, {5, 0, 6, 4, 45, 36, 3, 9}},
    [CPS_SET_VARTH] = {8, {0, 1, 3, 112, 78, 31, 2, 5}},
    [CPS_SET_SF2] = {8, {127, 0, 2, 9, 1, 16, 50, 126}},
    [CPS_SET_SF2CE] = {8, {0, 9, 20, 1, 55, 3, 2, 59}},
    [CPS_SET_SF2HF] = {8, {46, 81, 4, 29, 28, 6, 80, 2}},
    [CPS_SET_MEGAMAN] = {8, {3, 0, 17, 30, 1, 29, 13, 14}},
    [CPS_SET_SFZCH] = {8, {16, 1, 19, 26, 0, 20, 25, 27}},
    /* the QSound games: 4 pages, the sound CPU's hottest code the rest of
     * the arena (cps_qsound_hot) */
    [CPS_SET_WOF] = {4, {0, 93, 82, 1}},
    [CPS_SET_DINO] = {4, {0, 20, 35, 24}},
    [CPS_SET_PUNISHER] = {4, {0, 21, 20, 1}},
    [CPS_SET_SLAMMAST] = {4, {64, 0, 65, 113}},
    [CPS_SET_MBOMBRD] = {4, {64, 0, 68, 67}},
    [CPS_SET_WOFCH] = {4, {0, 99, 1, 88}},
    [CPS_SET_QAD] = {4, {10, 4, 29, 6}},
    [CPS_SET_CWORLD2J] = {4, {0, 3, 15, 40}},
    [CPS_SET_QTONO2J] = {4, {1, 6, 0, 3}},
    [CPS_SET_POKONYAN] = {4, {32, 41, 33, 40}},
    [CPS_SET_GULUNPA] = {4, {7, 0, 9, 4}},
    [CPS_SET_PANG3] = {4, {32, 33, 35, 34}},
    [CPS_SET_GANBARE] = {4, {0, 30, 9, 29}},
};

_Static_assert(CPS_RESERVED_BYTES ==
                   CPS_GFXRAM_BYTES + CPS_EMPTY_BYTES + CPS_STARS_BYTES + CPS_EVENTS_BYTES + CPS_QSOUND_BYTES,
               "cps1.h");
_Static_assert(sizeof(cps_event_t) * CPS_MAX_EVENTS == CPS_EVENTS_BYTES, "cps1.h");

int cps_reserve(cps_alloc_fn slow)
{
    if (!cps_m.gfxram)
        cps_m.gfxram = (uint16_t *)slow(CPS_GFXRAM_BYTES);
    if (!cps_m.empty)
        cps_m.empty = (uint8_t *)slow(CPS_EMPTY_BYTES);
    if (!cps_m.stars)
        cps_m.stars = (uint8_t *)slow(CPS_STARS_BYTES);
    if (!cps_m.events)
        cps_m.events = (cps_event_t *)slow(CPS_EVENTS_BYTES);
    return cps_m.gfxram && cps_m.empty && cps_m.stars && cps_m.events && cps_qsound_reserve(slow);
}

int cps_start(cps_set_id_t set, int variant, const uint8_t *const *parts, const uint32_t *part_sizes,
              cps_alloc_fn fast, cps_alloc_fn slow)
{
    if ((int)set < 0 || set >= CPS_SET_COUNT || variant < 0 || variant >= cps_sets[set].nvariants)
        return 0;
    cps_m.running = 0;
    cps_m.set = -1;
    cps_m.fast_bytes = 0;
    for (int p = 0; p < CPS_P_COUNT; p++)
    {
        cps_m.part[p] = parts[p];
        cps_m.part_size[p] = part_sizes[p];
    }
    cps_m.hw = &cps_sets[set].hw[variant];
    cps_m.cpsb = cps_m.hw->cpsb;
    cps_m.dial_on = (cps_sets[set].controls & CPS_CTRL_DIAL) != 0;
    cps_m.six_buttons = cps_sets[set].buttons >= 5 && cps_m.hw->in2_addr; /* not the quiz games: button 4 on IN1 */
    cps_m.changer = (cps_sets[set].controls & CPS_CTRL_CHANGER) != 0;
    set_frame_cycles();

    /* the graphics RAM and the transparent tiles' bits: once, kept across
     * sets */
    if (!cps_m.gfxram)
    {
        cps_m.gfxram = slow ? (uint16_t *)slow(CPS_GFXRAM_BYTES) : NULL;
        if (!cps_m.gfxram)
            return 0;
    }
    if (!cps_m.empty)
    {
        cps_m.empty = slow ? (uint8_t *)slow(CPS_EMPTY_BYTES) : NULL;
        if (!cps_m.empty)
            return 0;
    }
    if (cps_m.hw->stars && !cps_m.stars)
    {
        cps_m.stars = slow ? (uint8_t *)slow(CPS_STARS_BYTES) : NULL;
        if (!cps_m.stars)
            return 0;
    }
    if (!cps_m.events)
    {
        cps_m.events = slow ? (cps_event_t *)slow(CPS_EVENTS_BYTES) : NULL;
        if (!cps_m.events)
            return 0;
    }
    if (cps_m.hw->qsound && !cps_qsound_start(slow))
        return 0;
    if (cps_m.hw->eeprom)
        eeprom93c46_init(&cps_m.eeprom, cps_m.hw->clock, cps_m.hw->eeprom == CPS_EEPROM_PANG3);

    /* the hottest pages of the program ROM, copied into SRAM */
    nhot = 0;
    const hot_pages_t *hot = &hot_pages[set];
    for (int i = 0; i < hot->n && i < NHOT_MAX; i++)
    {
        const uint32_t ro = (uint32_t)hot->page[i] << 12;
        if (ro + 4096 > part_sizes[CPS_P_MAIN])
            continue;
        uint16_t *copy = fast ? (uint16_t *)fast(4096) : NULL;
        if (!copy)
            break;
        memcpy(copy, parts[CPS_P_MAIN] + ro, 4096);
        hot_copy[nhot] = copy;
        hot_page[nhot++] = (uint16_t)(ro >> 12);
        cps_m.fast_bytes += 4096;
    }
    /* the QSound board's sound CPU: its hottest code, in what is left */
    if (cps_m.hw->qsound)
        cps_m.fast_bytes += cps_qsound_hot(fast);

    uint8_t dips[CPS_DIP_PORTS];
    cps_dip_defaults(set, variant, dips);
    cps_set_dips(dips);
    cps_m.set = set;
    cps_m.variant = variant;
    cps_m.running = 1;

    static int cpu_done;
    if (!cpu_done)
    {
        m68k_init();
        m68k_set_cpu_type(M68K_CPU_TYPE_68000);
        cpu_done = 1;
    }
    /* the battery RAM: its contents as dumped (MAME's nvram_default), the
     * clock started */
    if (cps_m.hw->nvram)
    {
        const uint8_t *d = cps_m.part[CPS_P_NVRAM];
        for (uint32_t n = 0; n < 0x8000; n++)
            cps_m.ram[n] = d && n < cps_m.part_size[CPS_P_NVRAM] ? d[n] : 0xff;
        tk_start();
    }
    cps_sound_start();
    cps_reset();
    return 1;
}

int cps_running(void)
{
    return cps_m.running ? cps_m.set : -1;
}

void cps_shutdown(void (*free_slow)(void *), void (*free_fast)(void *))
{
    cps_qsound_shutdown(free_slow, free_fast);
    for (int i = 0; i < nhot; i++)
    {
        if (free_fast && hot_copy[i])
            free_fast(hot_copy[i]);
        hot_copy[i] = NULL;
    }
    nhot = 0;
    if (free_slow)
    {
        if (cps_m.gfxram)
            free_slow(cps_m.gfxram);
        if (cps_m.empty)
            free_slow(cps_m.empty);
        if (cps_m.stars)
            free_slow(cps_m.stars);
        if (cps_m.events)
            free_slow(cps_m.events);
    }
    cps_m.gfxram = NULL;
    cps_m.empty = NULL;
    cps_m.stars = NULL;
    cps_m.events = NULL;
    cps_m.nevents = 0;
    cps_m.running = 0;
    cps_m.set = -1;
    cps_m.variant = 0;
    cps_m.hw = NULL;
    cps_m.cpsb = NULL;
    cps_m.fast_bytes = 0;
    for (int p = 0; p < CPS_P_COUNT; p++)
    {
        cps_m.part[p] = NULL;
        cps_m.part_size[p] = 0;
    }
}

uint32_t cps_fast_bytes(void)
{
    return cps_m.fast_bytes;
}

const cps_stats_t *cps_stats(void)
{
    cps_m.stats.main_pc = m68k_get_reg(NULL, M68K_REG_PC);
    cps_m.stats.sound_pc = cps_m.hw && cps_m.hw->qsound ? cps_qsound_pc() : cps_sound_pc();
    extern uint32_t cps_m68k_spins;
    cps_m.stats.m68k_spins = cps_m68k_spins;
    return &cps_m.stats;
}

uint32_t cps_backup_bytes(void)
{
    if (!cps_m.running)
        return 0;
    return cps_m.hw->eeprom ? CPS_EEPROM_BYTES : cps_m.hw->nvram ? CPS_NVRAM_BYTES : 0;
}

void cps_backup_get(uint8_t *buf, uint32_t ofs, uint32_t n)
{
    const uint32_t size = cps_backup_bytes();
    for (uint32_t k = 0; k < n && ofs + k < size; k++)
        buf[k] = cps_m.hw->eeprom ? cps_m.eeprom.cells[ofs + k] : (uint8_t)cps_m.ram[ofs + k];
}

void cps_backup_put(const uint8_t *buf, uint32_t ofs, uint32_t n)
{
    const uint32_t size = cps_backup_bytes();
    for (uint32_t k = 0; k < n && ofs + k < size; k++)
        if (cps_m.hw->eeprom)
            cps_m.eeprom.cells[ofs + k] = buf[k];
        else
            tk_put(ofs + k, buf[k]);
}

void cps_backup_loaded(void)
{
    if (!cps_m.running)
        return;
    if (cps_m.hw->eeprom)
        cps_m.eeprom.dirty = 0; /* loading is not a change */
    else if (cps_m.hw->nvram)
        tk_to_ram(); /* MAME's nvram_read: the clock's counters as they run */
}

int cps_backup_changed(void)
{
    if (!cps_m.running || !cps_m.hw->eeprom || !cps_m.eeprom.dirty)
        return 0;
    cps_m.eeprom.dirty = 0;
    return 1;
}

void cps_set_dips(const uint8_t *ports)
{
    for (int p = 0; p < CPS_DIP_PORTS; p++)
        cps_m.dsw[p] = ports[p];
}

void cps_reset(void)
{
    if (!cps_m.running)
        return;
    if (cps_m.hw->nvram)
        for (uint32_t n = 0; n < 0x8000; n++)
            cps_m.ram[n] &= 0x00ff; /* the battery RAM's bytes kept */
    else
        memset(cps_m.ram, 0, sizeof(cps_m.ram));
    memset(cps_m.gfxram, 0, CPS_GFXRAM_BYTES);
    memset(cps_m.cps_a, 0, sizeof(cps_m.cps_a));
    memset(cps_m.cps_b, 0, sizeof(cps_m.cps_b));
    cps_palette_clear();
    memset(cps_m.sprbuf, 0, sizeof(cps_m.sprbuf));
    /* MAME's video_start: the CPS-A's bases at power-on */
    cps_m.cps_a[CPS_A_OBJ_BASE] = 0x9200;
    cps_m.cps_a[CPS_A_SCROLL1_BASE] = 0x9000;
    cps_m.cps_a[CPS_A_SCROLL2_BASE] = 0x9040;
    cps_m.cps_a[CPS_A_SCROLL3_BASE] = 0x9080;
    cps_m.cps_a[CPS_A_OTHER_BASE] = 0x9100;
    cps_m.nevents = 0;
    cps_m.frame = 0;
    cps_m.dial[0] = cps_m.dial[1] = cps_m.dial_start[0] = cps_m.dial_start[1] = 0;
    done = debt = 0;
    irq_lines = 0;
    /* MAME's init_rasters */
    memset(&cps_m.rast, 0, sizeof(cps_m.rast));
    cps_m.rast.reload[0] = cps_m.rast.reload[1] = 0x1ff;
    memset(&cps_m.stats, 0, sizeof(cps_m.stats));
    map_pages();
    cps_video_reset();
    if (cps_m.hw->qsound)
        cps_qsound_reset();
    if (cps_m.hw->eeprom)
        eeprom93c46_reset(&cps_m.eeprom); /* the cells kept */
    m68k_set_irq(0);
    m68k_pulse_reset();
}

/* ---------------------------------------------------------------------------
 * Running
 * ------------------------------------------------------------------------ */

static void CPS_HOT(run_to)(int32_t end)
{
    while (done < end)
    {
        CPS_PROF_START(t1);
        done += m68k_execute((int)(end - done));
        CPS_PROF_ADD(11, t1);
    }
}

/* MAME's raster_scanline at the start of line `line` (0 the first of the
 * display's 262; vblank from 240): the counters counted, and the cycle in
 * the line of the interrupt they raise, or -1 */
static int32_t raster_line(int line)
{
    int pending = 0;
    for (int i = 0; i < 2; i++)
    {
        if (line == 0)
            cps_m.rast.counter[i] = cps_m.rast.reload[i];
        else
            cps_m.rast.counter[i] = (uint16_t)((cps_m.rast.counter[i] - 1) & 0x1ff);
        if (cps_m.rast.counter[i] == 0)
            pending = 1;
    }
    cps_m.rast.counter[2] = cps_m.rast.reload[2];
    /* MAME: the counter's value x 2 pixels into the line */
    return pending ? (int32_t)((uint32_t)cps_m.rast.counter[2] * 2u * cps_m.line_cycles / 512u) : -1;
}

/* the counters brought to line k of the frame, a line at a time */
static void rast_step_to(int k)
{
    if (k >= CPS_LINES)
        k = CPS_LINES - 1;
    while (cps_m.rast.k < k)
    {
        cps_m.rast.k++;
        const int32_t irq = raster_line((240 + cps_m.rast.k) % CPS_LINES);
        if (irq >= 0) /* MAME's adjust: the latest one counts */
            cps_m.rast.irq_at = (int32_t)((uint32_t)cps_m.rast.k * cps_m.line_cycles) + irq;
    }
}

/* ... to the line of the 68000's instruction now */
static void __attribute__((noinline)) rast_sync(void)
{
    rast_step_to((int)(cps_main_cycle_now() / cps_m.line_cycles));
}

/* the cycle of the next interrupt the counters raise after line k, as they
 * stand (a write to them plans again), or -1 for none in the frame */
static int32_t rast_predict(void)
{
    uint16_t c[2] = {cps_m.rast.counter[0], cps_m.rast.counter[1]};
    for (int k = cps_m.rast.k + 1; k < CPS_LINES; k++)
    {
        int pending = 0;
        for (int i = 0; i < 2; i++)
        {
            c[i] = (240 + k) % CPS_LINES == 0 ? cps_m.rast.reload[i] : (uint16_t)((c[i] - 1) & 0x1ff);
            if (c[i] == 0)
                pending = 1;
        }
        if (pending)
            return (int32_t)((uint32_t)k * cps_m.line_cycles + (uint32_t)cps_m.rast.reload[2] * 2u * cps_m.line_cycles / 512u);
    }
    return -1;
}

/* a frame of a game with raster interrupts (MAME's raster_scanline: the
 * counters counted at the start of each line, from line 240, vblank; the
 * interrupt raised in its line). The 68000 runs to the next interrupt in
 * one go, not a line at a time, so that a wait loop longer than a line
 * (Ganbare's task scheduler) is still seen and skipped; the counters are
 * brought to the line of a read or write of them, which is the same. */
static void __attribute__((noinline)) run_rasters(void)
{
    cps_m.rast.k = -1;
    cps_m.rast.irq_at = -1;
    rast_step_to(0);
    for (;;)
    {
        const int32_t next = cps_m.rast.irq_at >= 0 ? cps_m.rast.irq_at : rast_predict();
        const int32_t end = next >= 0 && next < (int32_t)cps_m.frame_cycles ? next : (int32_t)cps_m.frame_cycles;
        cps_m.rast.cut = 0;
        while (done < end && !cps_m.rast.cut)
        {
            CPS_PROF_START(t1);
            done += m68k_execute((int)(end - done));
            CPS_PROF_ADD(11, t1);
        }
        if (cps_m.rast.cut)
            continue;
        if (end == (int32_t)cps_m.frame_cycles && end != next)
            break;
        /* the interrupt: its line reached */
        rast_step_to((int)((uint32_t)end / cps_m.line_cycles));
        cps_m.rast.irq_at = -1;
        irq_lines |= 1 << 4;
        update_irq();
        if (end >= (int32_t)cps_m.frame_cycles)
            break;
    }
    rast_step_to(CPS_LINES - 1); /* the frame's lines all counted */
}

void CPS_HOT(cps_run_frame)(uint32_t inputs)
{
    if (!cps_m.running)
        return;
    cps_m.inputs = inputs;
    cps_m.nevents = 0;
    if (cps_m.hw->qsound)
        cps_qsound_frame_begin();
    if (cps_m.dial_on)
        dial_frame();
    CPS_PROF_START(t0);

    /* the start of vblank: the sprite table latched (MAME's
     * cps1_objram_latch, after the picture before was drawn), IRQ 2 held
     * until acknowledged */
    {
        const uint32_t wmask = CPS_GFXRAM_BYTES / 2 - 1;
        const uint32_t obj = (uint32_t)(cps_base(CPS_A_OBJ_BASE, 0x800) - cps_m.gfxram);
        for (int k = 0; k < 0x400; k++)
            cps_m.sprbuf[k] = cps_m.gfxram[(obj + (uint32_t)k) & wmask];
    }
    irq_lines |= 1 << 2;
    update_irq();
    cps_m.stats.main_irqs++;

    done = debt;
    if (cps_m.hw->rasters)
        run_rasters();
    else
        run_to((int32_t)cps_m.frame_cycles);
    debt = done - (int32_t)cps_m.frame_cycles;
    cps_m.frame++;
    if (cps_m.hw->nvram && (cps_m.tk.acc += 1000) >= TK_FRAME_MHZ)
    {
        cps_m.tk.acc -= TK_FRAME_MHZ;
        tk_tick();
    }
    CPS_PROF_ADD(0, t0);
    if (cps_m.nevents > (int)cps_m.stats.max_events)
        cps_m.stats.max_events = (uint32_t)cps_m.nevents;
}

int cps_take_events(const cps_event_t **events)
{
    *events = cps_m.events;
    return cps_m.nevents;
}
