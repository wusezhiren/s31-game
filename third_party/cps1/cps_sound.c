/*
 * CPS1: the sound board, after MAME's capcom/cps1.cpp (sub_map,
 * cps1_snd_bankswitch_w, cps1_oki_pin7_w, the cps1_10MHz machine config;
 * license BSD-3-Clause, copyright-holders Paul Leaman).
 *
 * Sound CPU (Z80, 3.579545 MHz):
 *   0000-7fff  ROM
 *   8000-bfff  one of two banks of the ROM from 0x10000
 *   d000-d7ff  RAM
 *   f000-f001  YM2151 (3.579545 MHz)
 *   f002       OKI6295 (1 MHz, pin 7 high at reset)
 *   f004  (w)  bit 0: the bank
 *   f006  (w)  bit 0: the OKI6295's pin 7
 *   f008  (r)  the sound command (a latch the main CPU writes; no interrupt)
 *   f00a  (r)  the second latch (the music's fade)
 * Interrupts: the YM2151's timers, on INT.
 *
 * The main CPU only ever reaches this board through the latches, so the
 * board runs a frame at a time after the main CPU, from that frame's writes,
 * timestamped in main CPU cycles. That is exact, and lets the board run on
 * core1 a frame behind.
 *
 * The chips are rendered up to the Z80's current cycle before each write.
 * The YM2151's status (and its interrupt, which drives the sound program)
 * changes by itself only at its timers' overflows
 * (ym2151_status_horizon), and a write to its timer registers moves that
 * point: a run of the Z80 ends at the one or after the other, with the chips
 * rendered up to its end, so the interrupt comes at the right sample and
 * within a run the status reads the same. A polling loop with nothing to
 * change it passes at once (the Z80's loop detector); a read of the
 * OKI6295's status counts as a change (its voices end as they are
 * rendered).
 *
 * MAME's mix into one speaker: the YM2151's two outputs at 0.35 each, the
 * OKI6295 at 0.30.
 *
 * The output keeps the chips' pitch: a frame of the board (1 / 59.64 s) is
 * played in a frame of the display (1 / 60 s), so the music is 0.6% faster
 * in tempo, not in pitch.
 *
 * From pico-system16's s16_sound.c and pico-robocop2's r2_sound.c.
 */
#include "cps_internal.h"

#include "oki6295.h"
#include "ym2151.h"
#include "z80.h"

#define YM_CLOCK 3579545
#define OKI_CLOCK 1000000

/* MAME's levels in Q8 of the chips' own full scale: the YM2151's 16 bits,
 * the OKI6295 as oki6295_render gives it */
#define YM_GAIN_Q8 90  /* 0.35 */
#define OKI_GAIN_Q8 77 /* 0.30 */

/* the whole mix, in Q8 */
#define MASTER_Q8 256

#define MAX_CHUNK 64

typedef struct
{
    z80_t cpu;
    uint8_t ram[0x800];
    uint8_t latch, latch2;
    ym2151_t ym;
    oki6295_t oki;
    const uint8_t *rom; /* the sound CPU's region */
    uint32_t rom_size;
    uint8_t bank;

    /* the time: the Z80 is at cycle base - icount of the frame */
    int32_t base;
    /* the run's end where the YM2151's status changes: a read past it (an
     * instruction that started before) brings the chip up to it first */
    int32_t horizon;
    /* the 68000's cycles to the Z80's: x ratio_q12 / 4096 */
    uint32_t ratio_q12;

    /* the frame being made */
    int16_t *out; /* stereo, interleaved */
    int nout, pos;
    int irq_was;
} sound_t;

/* in the sound board's memory, which the QSound board uses instead */
uint64_t CPS_EXT_BSS cps_sound_mem[CPS_SOUND_MEM_BYTES / 8];
_Static_assert(sizeof(sound_t) <= sizeof(cps_sound_mem), "CPS_SOUND_MEM_BYTES");
#define snd (*(sound_t *)cps_sound_mem)

/* The host harness's choice of what is heard (--sndmask): bit 0 the YM2151,
 * bit 1 the OKI6295; and a count of the writes to each. */
int cps_snd_mask = 3;
uint32_t cps_snd_writes[2];

/* ---------------------------------------------------------------------------
 * Audio
 * ------------------------------------------------------------------------ */

static inline int16_t CPS_HOT(clamp16)(int32_t v)
{
    if (v > 32767)
        return 32767;
    if (v < -32768)
        return -32768;
    return (int16_t)v;
}

/* Renders the chips up to sample `upto` of the frame. */
static void CPS_HOT(render_upto)(int upto)
{
    if (upto > snd.nout)
        upto = snd.nout;
    while (snd.pos < upto)
    {
        int n = upto - snd.pos;
        if (n > MAX_CHUNK)
            n = MAX_CHUNK;
        int32_t l[MAX_CHUNK], r[MAX_CHUNK], o[MAX_CHUNK];
        for (int i = 0; i < n; i++)
            l[i] = r[i] = o[i] = 0;
        CPS_PROF_START(t0);
        ym2151_render(&snd.ym, l, r, n);
        CPS_PROF_ADD(2, t0);
        CPS_PROF_START(t1);
        oki6295_render(&snd.oki, o, n);
        CPS_PROF_ADD(3, t1);
        const int gy = (cps_snd_mask & 1) ? YM_GAIN_Q8 : 0;
        const int go = (cps_snd_mask & 2) ? OKI_GAIN_Q8 : 0;
        int16_t *out = snd.out + 2 * snd.pos;
        for (int i = 0; i < n; i++)
        {
            const int32_t mix = ((l[i] + r[i]) * gy + o[i] * go) >> 8;
            const int16_t v = clamp16((mix * MASTER_Q8) >> 8);
            out[2 * i] = v;
            out[2 * i + 1] = v;
        }
        snd.pos += n;
    }
}

static inline int32_t CPS_HOT(now)(void)
{
    return snd.base - snd.cpu.icount;
}

/* The sample of the frame at Z80 cycle t. */
static inline int CPS_HOT(sample_at)(int32_t t)
{
    if (t < 0)
        t = 0;
    /* 60021 * 735 fits in 32 bits: no 64-bit division (in flash) */
    return (int)(((uint32_t)t * (uint32_t)snd.nout) / CPS_SOUND_PER_FRAME);
}

static inline int CPS_HOT(sample_now)(void)
{
    return sample_at(now());
}

/* Ends the Z80's run here (after the instruction being run). */
static void CPS_HOT(stop_run)(void)
{
    const int32_t t = now();
    const int32_t cut = snd.base - t;
    if (cut > 0)
    {
        snd.cpu.icount -= cut;
        snd.base = t;
    }
}

static void CPS_HOT(update_irq)(void)
{
    const int irq = ym2151_irq(&snd.ym);
    if (irq && !snd.irq_was)
        cps_m.stats.sound_irqs++;
    snd.irq_was = irq;
    z80_set_irq_line(&snd.cpu, irq);
}

static void CPS_HOT(set_bank)(uint8_t data)
{
    snd.bank = data & 1;
    const uint8_t *bank = snd.rom + 0x10000 + (uint32_t)snd.bank * 0x4000;
    const uint8_t *end = snd.rom + snd.rom_size;
    for (int p = 0; p < 0x40; p++)
    {
        const uint8_t *pg = bank + p * 256;
        snd.cpu.rd_page[0x80 + p] = pg + 256 <= end ? pg : NULL;
    }
}

/* ---------------------------------------------------------------------------
 * Sound CPU memory
 * ------------------------------------------------------------------------ */

static uint8_t CPS_HOT(s_read)(z80_t *cpu, uint16_t addr)
{
    switch (addr)
    {
    case 0xf000:
    case 0xf001:
        if (now() >= snd.horizon)
            render_upto(sample_now());
        return ym2151_read(&snd.ym, addr & 1);
    case 0xf002:
        render_upto(sample_now());
        z80_spin_break(cpu); /* its voices end as they are rendered */
        return oki6295_read(&snd.oki);
    case 0xf008:
        return snd.latch;
    case 0xf00a:
        return snd.latch2;
    }
    return 0; /* what is not mapped, and the bank past the ROM's end */
}

static void CPS_HOT(s_write)(z80_t *cpu, uint16_t addr, uint8_t value)
{
    switch (addr)
    {
    case 0xf000:
        ym2151_write(&snd.ym, 0, value);
        break;
    case 0xf001:
        cps_snd_writes[0]++;
        render_upto(sample_now()); /* a register: up to now with the old value */
        if (snd.ym.lastreg == 0x08)
            cps_m.stats.ym_keyons++;
        ym2151_write(&snd.ym, 1, value);
        update_irq();
        /* the timers and their flags: the status's horizon changes, so the
         * run ends here and the next one is planned up to the new horizon */
        if (snd.ym.lastreg >= 0x10 && snd.ym.lastreg <= 0x14)
            stop_run();
        break;
    case 0xf002:
        cps_snd_writes[1]++;
        render_upto(sample_now());
        oki6295_write(&snd.oki, value);
        z80_spin_break(cpu);
        break;
    case 0xf004:
        set_bank(value);
        z80_spin_break(cpu);
        break;
    case 0xf006:
        render_upto(sample_now());
        oki6295_set_pin7(&snd.oki, value & 1);
        break;
    }
}

static uint8_t CPS_HOT(s_in)(z80_t *cpu, uint16_t port)
{
    (void)cpu;
    (void)port;
    return 0xff;
}

static void CPS_HOT(s_out)(z80_t *cpu, uint16_t port, uint8_t value)
{
    (void)cpu;
    (void)port;
    (void)value;
}

/* What a polling loop could see of the board but its memory: the YM2151's
 * status (the latches change only between runs, with a z80_spin_break). */
static uint64_t CPS_HOT(spin_state)(void)
{
    return (uint64_t)snd.ym.status;
}

/* ---------------------------------------------------------------------------
 * Life cycle
 * ------------------------------------------------------------------------ */

uint32_t cps_sound_pc(void)
{
    return snd.cpu.pc.w;
}

void cps_sound_start(void)
{
    if (cps_m.hw->qsound)
    {
        cps_qsound_board_start(); /* the QSound board (cps_qsound.c) */
        return;
    }
    /* the memory the QSound board used before: nothing of it kept (its Z80's
     * op_page, for one, which this board's Z80 does not set) */
    memset(&snd, 0, sizeof(snd));
    snd.rom = cps_m.part[CPS_P_AUDIO];
    snd.rom_size = cps_m.part_size[CPS_P_AUDIO];
    ym2151_init(&snd.ym, YM_CLOCK, (uint32_t)cps_m.samplerate);
    oki6295_init(&snd.oki, cps_m.part[CPS_P_OKI], cps_m.part_size[CPS_P_OKI], OKI_CLOCK, 1, (uint32_t)cps_m.samplerate);
    cps_sound_reset();
}

void cps_sound_reset(void)
{
    if (cps_m.hw && cps_m.hw->qsound)
    {
        cps_qsound_board_reset();
        return;
    }
    z80_t *cpu = &snd.cpu;
    /* the 68000's cycles to the Z80's (cps_set_fast_cpu changes them) */
    snd.ratio_q12 = (uint32_t)(((uint64_t)CPS_SOUND_PER_FRAME << 12) / cps_m.frame_cycles);
    memset(snd.ram, 0, sizeof(snd.ram));
    snd.latch = snd.latch2 = 0;
    z80_init(cpu);
    z80_reset(cpu);
    for (int p = 0; p < 256; p++)
    {
        cpu->rd_page[p] = NULL;
        cpu->wr_page[p] = NULL;
    }
    for (int p = 0; p < 0x80; p++)
        cpu->rd_page[p] = (uint32_t)(p + 1) * 256 <= snd.rom_size ? snd.rom + p * 256 : NULL;
    for (int p = 0; p < 8; p++)
        cpu->rd_page[0xd0 + p] = cpu->wr_page[0xd0 + p] = snd.ram + p * 256;
    cpu->op_page = NULL; /* opcodes are read as data */
    cpu->read = s_read;
    cpu->write = s_write;
    cpu->in = s_in;
    cpu->out = s_out;
    cpu->spin_state = spin_state;
    ym2151_reset(&snd.ym);
    oki6295_reset(&snd.oki);
    oki6295_set_pin7(&snd.oki, 1);
    snd.base = 0;
    snd.horizon = INT32_MAX;
    set_bank(0);
}

/* ---------------------------------------------------------------------------
 * A frame
 * ------------------------------------------------------------------------ */

/* Runs the sound CPU up to cycle `end` of the frame, each run ending where
 * the YM2151's status would change, with the chips rendered up to its
 * start. */
static void CPS_HOT(run_to)(int32_t end)
{
    z80_t *cpu = &snd.cpu;
    while (now() < end)
    {
        int32_t stop = end;
        render_upto(sample_now());
        const int h = ym2151_status_horizon(&snd.ym);
        snd.horizon = INT32_MAX;
        if (h >= 0 && snd.pos + h <= snd.nout)
        {
            const uint32_t s_h = (uint32_t)(snd.pos + h);
            const int32_t t_h =
                (int32_t)((s_h * CPS_SOUND_PER_FRAME + (uint32_t)snd.nout - 1) / (uint32_t)snd.nout);
            snd.horizon = t_h;
            if (t_h < stop)
                stop = t_h > now() ? t_h : now() + 1;
        }
        if (z80_waiting(cpu))
        {
            /* halted with nothing to wake it: the time passes */
            snd.base = stop;
            cpu->icount = 0;
        }
        else
        {
            const int32_t delta = stop - snd.base;
            snd.base = stop;
            z80_run(cpu, delta);
        }
        /* at the horizon: the status changes as the chip is rendered to it */
        render_upto(sample_now());
        update_irq();
    }
}

void CPS_HOT(cps_sound_frame)(const cps_event_t *events, int nevents, int16_t *audio, int n)
{
    for (int i = 0; i < 2 * n; i++)
        audio[i] = 0;
    if (!cps_m.running)
        return;
    if (cps_m.hw->qsound)
    {
        CPS_PROF_START(tq);
        cps_qsound_sound_frame(events, nevents, audio, n);
        CPS_PROF_ADD(1, tq);
        return;
    }
    snd.out = audio;
    snd.nout = n;
    snd.pos = 0;

    CPS_PROF_START(t0);
    for (int ev = 0; ev < nevents; ev++)
    {
        const cps_event_t *e = &events[ev];
        run_to((int32_t)((e->cycle * snd.ratio_q12) >> 12));
        if (e->kind == CPS_EV_LATCH)
            snd.latch = e->value;
        else
            snd.latch2 = e->value;
        z80_spin_break(&snd.cpu);
    }
    run_to(CPS_SOUND_PER_FRAME);
    render_upto(n);
    /* the next frame's time starts here: the overshoot carried */
    snd.base -= CPS_SOUND_PER_FRAME;
    CPS_PROF_ADD(1, t0); /* the whole board, the chips (2, 3) included */
    cps_m.stats.z80_spins = snd.cpu.spins;
}
