/*
 * The 68000's bus: what Musashi reads and writes, inline, through page
 * tables (cps1.c). Included by m68kconf.h, so every file of Musashi sees it.
 *
 *   - cps_rd and cps_wr: a page of 64 KB each, with a pointer to the words
 *     it reaches (ROM, RAM, with its mirroring as an address mask) for the
 *     offsets lo..lo+span-1, or NULL; the rest goes to the slow side of
 *     cps1.c (the inputs, the CPS-A and CPS-B, the latches, writes to ROM).
 *     The graphics RAM (in PSRAM on the board) and the work RAM are read
 *     and written directly.
 *   - cps_fetch_page: for instruction fetches in the first CPS_FETCH_SPAN
 *     bytes (where the games have their ROM), a page of 4 KB each: the ROM
 *     (its pages read most copied into SRAM), a page of zeros for the rest.
 *     Above it (sf2ce runs code in the graphics RAM), fetches go through
 *     cps_rd.
 * The memory is 16-bit words in the host's byte order, so a byte at address
 * A is at byte A ^ 1 of its word (both the host and the board are
 * little-endian).
 *
 * From pico-robocop2's r2_bus.h (from pico-robocop's, pico-system16's,
 * pico-tmnt's, pico-rastan's and pico-salamander's).
 */
#ifndef CPS_BUS_H
#define CPS_BUS_H

#include <stdint.h>

#include "cps_internal.h"

/* the program's first 2 MB: 512 pages of 4 KB */
#define CPS_FETCH_SPAN 0x200000u
#define CPS_FETCH_PAGES (CPS_FETCH_SPAN >> 12)

extern cps_page_t cps_rd[256];
extern cps_wpage_t cps_wr[256];
extern const uint16_t *cps_fetch_page[CPS_FETCH_PAGES];

/* musashi/m68kcpu.c: for the polling loop detector, the I/O changes and the
 * words of RAM written since its last check, with what they held then */
extern uint32_t cps_m68k_changes;
typedef struct
{
    uint16_t *p[16];
    uint16_t old[16];
    uint8_t n, overflow;
} cps_m68k_wlog_t;
extern cps_m68k_wlog_t cps_m68k_wlog;

/* a word about to change */
static inline CPS_INLINE_HOT void cps_m68k_log(uint16_t *p)
{
    if (cps_m68k_wlog.overflow)
        return;
    for (int i = 0; i < cps_m68k_wlog.n; i++)
        if (cps_m68k_wlog.p[i] == p)
            return;
    if (cps_m68k_wlog.n == 16)
    {
        cps_m68k_wlog.overflow = 1;
        return;
    }
    cps_m68k_wlog.p[cps_m68k_wlog.n] = p;
    cps_m68k_wlog.old[cps_m68k_wlog.n++] = *p;
}

/* r2.c: the interrupt acknowledge, and the slow side of the bus */
int cps_m68k_int_ack(int level);
unsigned cps_m68k_read16_slow(unsigned a);
unsigned cps_m68k_read8_slow(unsigned a);
void cps_m68k_write16_slow(unsigned a, unsigned v);
void cps_m68k_write8_slow(unsigned a, unsigned v);

static inline CPS_INLINE_HOT unsigned cps_m68k_fetch16(unsigned a)
{
    a &= 0xffffff;
    if (a < CPS_FETCH_SPAN)
        return cps_fetch_page[a >> 12][(a & 0xfff) >> 1];
    const cps_page_t *p = &cps_rd[a >> 16];
    return p->ptr && (a & 0xffff) - p->lo < p->span ? p->ptr[(a & p->mask) >> 1] : 0;
}

static inline CPS_INLINE_HOT unsigned cps_m68k_fetch32(unsigned a)
{
    return (cps_m68k_fetch16(a) << 16) | cps_m68k_fetch16(a + 2);
}

static inline CPS_INLINE_HOT unsigned cps_m68k_read16(unsigned a)
{
    const cps_page_t *p = &cps_rd[(a >> 16) & 0xff];
    if (p->ptr && (a & 0xffff) - p->lo < p->span)
        return p->ptr[(a & p->mask) >> 1];
    return cps_m68k_read16_slow(a & 0xffffff);
}

static inline CPS_INLINE_HOT unsigned cps_m68k_read8(unsigned a)
{
    const cps_page_t *p = &cps_rd[(a >> 16) & 0xff];
    if (p->ptr && (a & 0xffff) - p->lo < p->span)
        return ((const uint8_t *)p->ptr)[(a & p->mask) ^ 1];
    return cps_m68k_read8_slow(a & 0xffffff);
}

static inline CPS_INLINE_HOT unsigned cps_m68k_read32(unsigned a)
{
    return (cps_m68k_read16(a) << 16) | cps_m68k_read16(a + 2);
}

static inline CPS_INLINE_HOT void cps_m68k_write16(unsigned a, unsigned v)
{
    const cps_wpage_t *w = &cps_wr[(a >> 16) & 0xff];
    if (w->ptr && (a & 0xffff) - w->lo < w->span)
    {
        uint16_t *p = &w->ptr[(a & w->mask) >> 1];
        if (*p != (uint16_t)v)
        {
            cps_m68k_log(p);
            *p = (uint16_t)v;
        }
        return;
    }
    cps_m68k_write16_slow(a & 0xffffff, v);
}

static inline CPS_INLINE_HOT void cps_m68k_write8(unsigned a, unsigned v)
{
    const cps_wpage_t *w = &cps_wr[(a >> 16) & 0xff];
    if (w->ptr && (a & 0xffff) - w->lo < w->span)
    {
        uint16_t *p = &w->ptr[(a & w->mask) >> 1];
        uint8_t *b = &((uint8_t *)p)[(a & 1) ^ 1];
        if (*b != (uint8_t)v)
        {
            cps_m68k_log(p);
            *b = (uint8_t)v;
        }
        return;
    }
    cps_m68k_write8_slow(a & 0xffffff, v);
}

static inline CPS_INLINE_HOT void cps_m68k_write32(unsigned a, unsigned v)
{
    cps_m68k_write16(a, v >> 16);
    cps_m68k_write16(a + 2, v & 0xffff);
}

#endif
