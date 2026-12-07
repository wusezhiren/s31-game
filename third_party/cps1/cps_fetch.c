/*
 * Copying the graphics' rows a band needs from PSRAM into SRAM (cps_video.c)
 * in the background: on the board by the XIP's streaming engine and the
 * DMA, one chain of copies a call; on the host a copy at a time, as the
 * drawing asks for them (so that drawing from a part not copied yet shows on
 * the host too: what is not copied is filled with a pattern).
 *
 * The chain: two lists, the copies' sizes in words, ended by 0, and their
 * sources (cps_fetch_src), each copied to where the one before ended, from
 * dst on.
 *
 * On the board the XIP streams each copy (STREAM_ADDR, STREAM_CTR) into its
 * FIFO, in the QSPI bus's idle cycles, past the cache, and the copying
 * channel moves the words from the FIFO (read through XIP_AUX, paced by the
 * FIFO) into SRAM. Three control channels set up the next copy when one is
 * done: the stream's address, its count (which starts it), the copying
 * channel's count (which triggers it). The size 0 halts the stream and is a
 * null trigger, which ends the chain. (The DMA's access to XIP_CTRL is
 * turned on for that: off by default.) Read straight through the XIP's bus
 * instead, each word would hold the DMA's read port for the QSPI read
 * (~80 ns), and the HSTX video's channel, which needs a word every 79 ns,
 * starves: the display loses the picture.
 *
 * The stream reads PSRAM as it is, so the cache's dirty lines are written
 * back once, when a game starts (cps_fetch_reset): the graphics are not
 * written after that.
 */
#include "cps_internal.h"

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#include "hardware/dma.h"
#include "hardware/regs/addressmap.h"
#include "hardware/structs/accessctrl.h"
#include "hardware/structs/xip_ctrl.h"
#include "hardware/structs/xip_aux.h"
#include "hardware/xip_cache.h"

/* the copying channel, the stream's address, its count, the copy's count */
static int ch_copy = -1, ch_addr, ch_ctr, ch_trig;
static const uint32_t *chain_end; /* ch_trig's read address once the chain has ended */

/* a channel no one has: from the top, not claimed and never set up
 * (pico_shared's drivers take channels by number, or one found unclaimed
 * below 12, which they use without claiming it: the I2S audio's) */
static int free_channel(void)
{
    for (int ch = NUM_DMA_CHANNELS - 1; ch >= 0; ch--)
        if (!dma_channel_is_claimed((uint)ch) && dma_hw->ch[ch].al1_ctrl == 0)
        {
            dma_channel_claim((uint)ch);
            return ch;
        }
    panic("cps_fetch: no DMA channel");
}

/* a control channel: a word from its list (read address) to reg, then
 * chain_to */
static void control_channel(int ch, volatile void *reg, int chain_to)
{
    dma_channel_config k = dma_channel_get_default_config((uint)ch);
    channel_config_set_transfer_data_size(&k, DMA_SIZE_32);
    channel_config_set_read_increment(&k, true);
    channel_config_set_write_increment(&k, false);
    channel_config_set_chain_to(&k, (uint)chain_to);
    channel_config_set_irq_quiet(&k, true);
    dma_channel_configure((uint)ch, &k, reg, NULL, 1, false);
}

/* once, at the first game's start: after the board's drivers have set up
 * their channels */
void cps_fetch_init(void)
{
    if (ch_copy >= 0)
        return;
    /* the control channels write the stream's registers: the DMA may not
     * reach XIP_CTRL by default (ACCESSCTRL; its other masters as they were) */
    accessctrl_hw->xip_ctrl = ACCESSCTRL_PASSWORD_BITS | (accessctrl_hw->xip_ctrl & 0xffu) | ACCESSCTRL_XIP_CTRL_DMA_BITS;
    ch_copy = free_channel();
    ch_addr = free_channel();
    ch_ctr = free_channel();
    ch_trig = free_channel();
    dma_channel_config c = dma_channel_get_default_config((uint)ch_copy);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_32);
    channel_config_set_read_increment(&c, false);
    channel_config_set_write_increment(&c, true);
    channel_config_set_dreq(&c, DREQ_XIP_STREAM);
    channel_config_set_chain_to(&c, (uint)ch_addr);
    channel_config_set_irq_quiet(&c, true);
    dma_channel_configure((uint)ch_copy, &c, NULL, (const void *)&xip_aux_hw->stream, 0, false);
    control_channel(ch_addr, &xip_ctrl_hw->stream_addr, ch_ctr);
    control_channel(ch_ctr, &xip_ctrl_hw->stream_ctr, ch_trig);
    control_channel(ch_trig, &dma_hw->ch[ch_copy].al1_transfer_count_trig, ch_trig); /* no chain: the copy is next */
}

void cps_fetch_reset(void)
{
    xip_cache_clean_all();
}

void cps_fetch_base(const void *base)
{
    (void)base;
}

uint32_t CPS_HOT(cps_fetch_src)(const void *p)
{
    /* the XIP address of the cached window (flash, PSRAM) */
    const uint32_t a = (uint32_t)p;
    if (a >= XIP_BASE && a < XIP_NOCACHE_NOALLOC_END)
        return (a & 0x03ffffffu) | XIP_BASE;
    return a;
}

void CPS_HOT(cps_fetch_kick)(uint32_t *dst, const uint32_t *words, const uint32_t *srcs)
{
    const uint32_t *e = words;
    while (*e)
        e++;
    chain_end = e + 1;
    dma_hw->ch[ch_copy].write_addr = (uint32_t)dst;
    dma_hw->ch[ch_ctr].read_addr = (uint32_t)words;
    dma_hw->ch[ch_trig].read_addr = (uint32_t)words;
    dma_hw->ch[ch_addr].al3_read_addr_trig = (uint32_t)srcs;
}

int CPS_HOT(cps_fetch_busy)(void)
{
    if (!chain_end)
        return 0;
    if ((dma_hw->ch[ch_copy].ctrl_trig | dma_hw->ch[ch_addr].ctrl_trig | dma_hw->ch[ch_ctr].ctrl_trig |
         dma_hw->ch[ch_trig].ctrl_trig) &
        DMA_CH0_CTRL_TRIG_BUSY_BITS)
        return 1;
    /* between two copies no channel may show busy for a moment: done is the
     * last control channel past the end */
    return dma_hw->ch[ch_trig].read_addr != (uint32_t)chain_end;
}

const uint32_t *CPS_HOT(cps_fetch_landed)(void)
{
    return (const uint32_t *)dma_hw->ch[ch_copy].write_addr;
}

#else

static uint32_t *h_dst;
static const uint32_t *h_words, *h_srcs;

void cps_fetch_init(void)
{
}

void cps_fetch_reset(void)
{
}

/* the host's pointers do not fit the chain's 32-bit words: a source is
 * kept as its offset from the graphics (cps_fetch_base) */
static const uint8_t *h_base;

void cps_fetch_base(const void *base)
{
    h_base = (const uint8_t *)base;
}

uint32_t cps_fetch_src(const void *p)
{
    return (uint32_t)((const uint8_t *)p - h_base);
}

void cps_fetch_kick(uint32_t *dst, const uint32_t *words, const uint32_t *srcs)
{
    h_dst = dst;
    h_words = words;
    h_srcs = srcs;
}

/* one more copy; at the size 0 the chain is done (the entries after it are
 * the next chain's) */
static int h_step(void)
{
    if (!h_words)
        return 0;
    if (!*h_words)
    {
        h_words = NULL;
        return 0;
    }
    const uint32_t n = *h_words++;
    memcpy(h_dst, h_base + *h_srcs++, n * 4);
    h_dst += n;
    return 1;
}

int cps_fetch_busy(void)
{
    return h_step();
}

const uint32_t *cps_fetch_landed(void)
{
    h_step();
    return h_dst;
}

#endif
