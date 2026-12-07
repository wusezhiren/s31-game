/*
 * CPS1: the QSound sound board of the later games, after MAME's
 * capcom/cps1.cpp (qsound_main_map, qsound_sub_map, the qsound machine
 * config; license BSD-3-Clause, copyright-holders Paul Leaman) with
 * sound/qsoundhle.cpp (qsound.c) and capcom/kabuki.cpp (kabuki.c).
 *
 * Sound CPU (Z80, 8 MHz; its first 32 KB Kabuki-encrypted, opcodes and data
 * apart):
 *   0000-7fff  ROM
 *   8000-bfff  a bank of 16 KB of the ROM from 0x10000 (0xd003)
 *   c000-cfff  RAM shared with the 68000 (0xf18000-0xf19fff, odd bytes)
 *   d000-d001  the DSP's data latch (high, low byte)
 *   d002  (w)  a DSP register: the latch written to it
 *   d003  (w)  bits 0-3: the bank
 *   d007  (r)  the DSP's ready flag (0x80)
 *   f000-ffff  RAM shared with the 68000 (0xf1e000-0xf1ffff)
 * Interrupts: INT, held until taken, at 250 Hz (every 32,000 cycles).
 *
 * The board runs on core1 a frame behind the 68000, as sound board A does:
 * the Z80 and the DSP together, the DSP made up to the Z80's time before
 * each register write and each read of its ready flag, so the Z80 sees what
 * it would see. The 68000's writes to the shared RAM reach the Z80 as the
 * frame's events, at their cycle. Where the 68000 reads the shared RAM it
 * reads a copy, its view: the RAM as core1 left it at the end of the frame
 * before last (a snapshot it takes of each frame), with the 68000's own
 * writes since put back over it. The 68000 sees the Z80's side of the RAM
 * two frames late: Warriors of Fate, Cadillacs, The Punisher read only
 * their command queue's flag there, which lets a sound command out up to
 * two frames later; Slam Masters also reads the sound program's status.
 * (Run with the 68000, on core0, the Z80 costs it a third of a frame in
 * play: its core runs from flash.)
 *
 * A frame of the board is played in a frame of the display, as sound board
 * A does (cps_sound.c): 400.64 DSP samples a frame, the pitch kept, the
 * tempo 0.6% faster. The DSP's 24,038 Hz is resampled to the output rate,
 * linearly, two DSP samples behind (the last DSP sample of a frame is still
 * to come when the frame's last output sample is made).
 */
#include "cps_internal.h"

#include "kabuki.h"
#include "qsound.h"
#include "z80.h"

#define QS_IRQ_CYCLES 32000 /* 8 MHz / 32000: 250 Hz */
/* the DSP's samples per frame of the display (60 Hz): 60 MHz / 2496 / 60 */
#define QS_SAMPLES_NUM 60000000u
#define QS_SAMPLES_DEN (QSOUND_DIV * 60u)
/* a frame of the board: 512 x 262 cycles of the 8 MHz pixel clock, which is
 * the Z80's clock (the 68000's cycles a frame are mapped onto it) */
#define QS_Z_FRAME (512u * CPS_LINES)

/* The 68000's writes to the shared RAM kept per frame, for its view; the
 * snapshots of the RAM core1 takes */
#define QS_LOG_FRAMES 4
#define QS_LOG_MAX 512 /* a frame's runs of writes */
#define QS_SNAPS 4

/* The board's slow memory, allocated once at boot (outside cps_sound_mem,
 * which a set with sound board A takes over): the first 32 KB of the sound
 * CPU's ROM decrypted as opcodes and as data, the shared RAM at 0xc000 (the
 * 68000's mailbox: a few accesses a frame, where the one at 0xf000 holds the
 * Z80's stack and variables), the DSP's echo line, the 68000's view of both
 * RAMs, core1's snapshots of them and the 68000's logs of its writes. */
#define QS_OP 0
#define QS_DATA 0x8000
#define QS_RAM0 0x10000
#define QS_ECHO 0x11000
#define QS_VIEW (QS_ECHO + QSOUND_ECHO_LINE * 2)
#define QS_SNAP (QS_VIEW + 0x2000)
#define QS_LOG (QS_SNAP + QS_SNAPS * 0x2000)
#define QS_SLOW_BYTES (QS_LOG + QS_LOG_FRAMES * QS_LOG_MAX * 4)
_Static_assert(QS_SLOW_BYTES == CPS_QSOUND_BYTES, "cps1.h");
static uint8_t *qs_slow;

/* The sound CPU's hottest 256-byte pages of the decrypted 32 KB (the
 * instructions of Warriors of Fate, Cadillacs, The Punisher and Slam
 * Masters in play: their sound programs are the same driver), copied as
 * opcodes and as data into fast memory. */
static const uint8_t hot_pages[] = {0x00, 0x2a, 0x13, 0x0a, 0x01, 0x29, 0x12, 0x11, 0x14, 0x21, 0x0b, 0x10};
#define QS_NHOT (sizeof(hot_pages))

/* --- core1: the sound CPU and the DSP (in cps_sound_mem) ------------------ */

typedef struct
{
    z80_t cpu;
    uint8_t ram1[0x1000]; /* 0xf000; 0xc000 is slow memory (qs_slow) */
    const uint8_t *op_pages[256];
    const uint8_t *hot[QS_NHOT]; /* fast copies of hot_pages[]: 256 opcodes, then 256 data; or NULL */
    uint16_t latch;
    /* the time: the Z80 is at cycle base - icount of the frame */
    int32_t base, next_irq;
    uint32_t frame;    /* frames made since the reset */
    uint32_t nsamples; /* the DSP's samples this frame */
    uint32_t made;     /* of them made */
    uint32_t writes;   /* register writes, for the stats */
    qsound_t chip;
    /* the output: its samples made, where the next one is, the last two DSP
     * samples */
    int16_t *audio;
    int nout, jout;
    uint32_t at, rem; /* the next output sample's DSP sample (from the frame's start) and rest */
    int16_t s1[2], s2[2];
    uint8_t dsp_muted;
} qs_board_t;
_Static_assert(sizeof(qs_board_t) <= sizeof(cps_sound_mem), "CPS_SOUND_MEM_BYTES");
#define qs (*(qs_board_t *)cps_sound_mem)

#define RAM0 (qs_slow + QS_RAM0)
#define ECHO ((int16_t *)(qs_slow + QS_ECHO))

/* --- core0: the 68000's view ---------------------------------------------- */

#define VIEW(which) (qs_slow + QS_VIEW + (which) * 0x1000)
#define SNAP(i) (qs_slow + QS_SNAP + (i) * 0x2000)
#define LOG(f) ((uint32_t *)(qs_slow + QS_LOG) + ((f) % QS_LOG_FRAMES) * QS_LOG_MAX)

static volatile int32_t snap_tag[QS_SNAPS]; /* the frame each snapshot is of, or -1 */
static uint16_t CPS_EXT_BSS log_n[QS_LOG_FRAMES];
static int32_t log_frame[QS_LOG_FRAMES]; /* the frame each log is of */
static uint8_t qs_no_dsp;
static uint8_t qs_active;

/* --- the DSP --------------------------------------------------------------- */

/* the frame's DSP samples: those of 1/60 s, the fraction carried */
static uint32_t frame_samples(uint32_t f)
{
    return (uint32_t)(((uint64_t)(f + 1) * QS_SAMPLES_NUM) / QS_SAMPLES_DEN -
                      ((uint64_t)f * QS_SAMPLES_NUM) / QS_SAMPLES_DEN);
}

/* the output samples whose DSP samples are made: output sample t is at DSP
 * sample p = t * 24038.46 / samplerate, made from DSP samples floor(p) - 2
 * and floor(p) - 1 (from the frame's start: at - 2, at - 1) */
static void CPS_HOT(emit)(void)
{
    const uint32_t den = QSOUND_DIV * (uint32_t)cps_m.samplerate;
    const uint32_t inv = (uint32_t)((1ull << 47) / den); /* rem * inv >> 32: the fraction in Q15 */
    while (qs.jout < qs.nout && qs.at <= qs.made)
    {
        const uint32_t frac = (uint32_t)(((uint64_t)qs.rem * inv) >> 32);
        for (int ch = 0; ch < 2; ch++)
        {
            const int32_t a = qs.s2[ch], b = qs.s1[ch];
            qs.audio[2 * qs.jout + ch] = (int16_t)(a + (((b - a) * (int32_t)frac) >> 15));
        }
        qs.jout++;
        qs.rem += QSOUND_CLOCK;
        while (qs.rem >= den)
        {
            qs.rem -= den;
            qs.at++;
        }
    }
}

/* the DSP's samples of the frame up to k; their time in the stats' "YM2151"
 * slot (2): the QSound board has none (the board's whole time is slot 1) */
static void CPS_HOT(dsp_to)(uint32_t k)
{
    if (k > qs.nsamples)
        k = qs.nsamples;
    if (qs.made >= k)
        return;
    if (qs.dsp_muted)
    {
        qs.made = k;
        emit();
        return;
    }
    CPS_PROF_START(t0);
    while (qs.made < k)
    {
        qsound_sample(&qs.chip);
        qs.s2[0] = qs.s1[0];
        qs.s2[1] = qs.s1[1];
        qs.s1[0] = qs.chip.out[0];
        qs.s1[1] = qs.chip.out[1];
        qs.made++;
        emit();
    }
    CPS_PROF_ADD(2, t0);
}

/* --- the sound CPU --------------------------------------------------------- */

static inline int32_t CPS_HOT(z_now)(void)
{
    return qs.base - qs.cpu.icount;
}

/* the DSP's samples a Z80 cycle has seen made (MAME's stream update before a
 * write or a read) */
static inline uint32_t CPS_HOT(sample_at)(int32_t cycle)
{
    if (cycle <= 0)
        return 0;
    const uint32_t k = (uint32_t)(((uint64_t)(uint32_t)cycle * qs.nsamples) / QS_Z_FRAME);
    return k < qs.nsamples ? k : qs.nsamples;
}

/* the first Z80 cycle by which k samples are made */
static inline int32_t CPS_HOT(cycle_of)(uint32_t k)
{
    return (int32_t)(((uint64_t)k * QS_Z_FRAME + qs.nsamples - 1) / qs.nsamples);
}

static void CPS_HOT(set_bank)(uint8_t data)
{
    /* MAME's qsound_banksw_w: past the region, bank 0 */
    const uint8_t *rom = cps_m.part[CPS_P_AUDIO];
    unsigned bank = data & 0x0f;
    if (0x10000u + bank * 0x4000u >= cps_m.part_size[CPS_P_AUDIO])
        bank = 0;
    const uint8_t *b = rom + 0x10000u + bank * 0x4000u;
    for (int p = 0; p < 0x40; p++)
        qs.cpu.rd_page[0x80 + p] = b + p * 256;
}

static uint8_t CPS_HOT(q_read)(z80_t *cpu, uint16_t addr)
{
    (void)cpu;
    if (addr == 0xd007)
    {
        dsp_to(sample_at(z_now()));
        return qs.dsp_muted ? 0x80 : qs.chip.s.ready;
    }
    return 0;
}

static void CPS_HOT(q_write)(z80_t *cpu, uint16_t addr, uint8_t value)
{
    switch (addr)
    {
    case 0xd000:
        qs.latch = (uint16_t)((qs.latch & 0x00ff) | value << 8);
        break;
    case 0xd001:
        qs.latch = (uint16_t)((qs.latch & 0xff00) | value);
        break;
    case 0xd002:
        dsp_to(sample_at(z_now()));
        if (!qs.dsp_muted)
            qsound_write(&qs.chip, value, qs.latch);
        qs.writes++;
        z80_spin_break(cpu); /* the ready flag changed */
        break;
    case 0xd003:
        set_bank(value);
        z80_spin_break(cpu);
        break;
    }
}

static uint8_t CPS_HOT(q_in)(z80_t *cpu, uint16_t port)
{
    (void)cpu;
    (void)port;
    return 0xff;
}

static void CPS_HOT(q_out)(z80_t *cpu, uint16_t port, uint8_t value)
{
    (void)cpu;
    (void)port;
    (void)value;
}

/* what a polling loop could see change besides memory: the ready flag */
static uint64_t CPS_HOT(spin_state)(void)
{
    return (uint64_t)qs.chip.s.ready << 32 | qs.chip.s.state;
}

/* Runs the Z80 up to cycle `end` of the frame. A run also ends at an
 * interrupt and, while the DSP is busy, at its next sample: the ready flag
 * changes there by itself, and within a run nothing the Z80 can see may
 * change but through its own accesses (its polling loop detector). */
static void CPS_HOT(run_to)(int32_t end)
{
    z80_t *cpu = &qs.cpu;
    while (z_now() < end)
    {
        int32_t stop = end < qs.next_irq ? end : qs.next_irq;
        dsp_to(sample_at(z_now()));
        if (!qs.chip.s.ready && qs.made < qs.nsamples)
        {
            const int32_t t = cycle_of(qs.made + 1);
            if (t < stop)
                stop = t > z_now() ? t : z_now() + 1;
        }
        if (z80_waiting(cpu))
        {
            qs.base = stop; /* halted with nothing to wake it: the time passes */
            cpu->icount = 0;
        }
        else
        {
            const int32_t delta = stop - qs.base;
            qs.base = stop;
            z80_run(cpu, delta);
        }
        while (z_now() >= qs.next_irq)
        {
            z80_hold_irq(cpu, 0xff);
            qs.next_irq += QS_IRQ_CYCLES;
        }
    }
}

/* --- life cycle ------------------------------------------------------------ */

int cps_qsound_reserve(cps_alloc_fn slow)
{
    if (!qs_slow)
        qs_slow = slow ? (uint8_t *)slow(QS_SLOW_BYTES) : NULL;
    return qs_slow != NULL;
}

int cps_qsound_start(cps_alloc_fn slow)
{
    if (!cps_qsound_reserve(slow))
        return 0;
    memset(&qs, 0, sizeof(qs));
    const uint8_t *rom = cps_m.part[CPS_P_AUDIO];
    if (!rom || cps_m.part_size[CPS_P_AUDIO] < 0x10000 ||
        !cps_kabuki_decode(cps_m.hw->qsound, rom, qs_slow + QS_OP, qs_slow + QS_DATA, 0x8000))
        return 0;
    /* 若缺少 QSound DSP ROM (dl-1425.bin)，降级为仅静音输出而允许游戏继续运行 */
    qs_no_dsp = (!cps_m.part[CPS_P_DSP] || cps_m.part_size[CPS_P_DSP] < 0x2000) ? 1 : 0;
    qs_active = 1;
    return 1;
}

int cps_qsound_dsp_muted(void)
{
    return qs_no_dsp;
}

void cps_qsound_shutdown(void (*free_slow)(void *), void (*free_fast)(void *))
{
    if (qs_active)
    {
        for (unsigned i = 0; i < QS_NHOT; i++)
        {
            if (free_fast && qs.hot[i])
                free_fast((void *)qs.hot[i]);
            qs.hot[i] = NULL;
        }
        qs_active = 0;
    }
    if (free_slow && qs_slow)
        free_slow(qs_slow);
    qs_slow = NULL;
    qs_no_dsp = 0;
    memset((void *)snap_tag, 0, sizeof(snap_tag));
    memset(log_n, 0, sizeof(log_n));
    memset(log_frame, 0, sizeof(log_frame));
}

uint32_t cps_qsound_hot(cps_alloc_fn fast)
{
    uint32_t bytes = 0;
    for (unsigned i = 0; i < QS_NHOT; i++)
    {
        uint8_t *c = fast ? (uint8_t *)fast(512) : NULL;
        if (!c)
            break;
        memcpy(c, qs_slow + QS_OP + hot_pages[i] * 256, 256);
        memcpy(c + 256, qs_slow + QS_DATA + hot_pages[i] * 256, 256);
        qs.hot[i] = c;
        bytes += 512;
    }
    return bytes;
}

/* the 68000's side: its view and logs */
void cps_qsound_reset(void)
{
    memset(VIEW(0), 0, 0x2000);
    for (int i = 0; i < QS_SNAPS; i++)
        snap_tag[i] = -1;
    for (int i = 0; i < QS_LOG_FRAMES; i++)
    {
        log_n[i] = 0;
        log_frame[i] = -1;
    }
}

/* core1's side (cps_sound_start, _reset) */
void cps_qsound_board_start(void)
{
    qs.dsp_muted = qs_no_dsp;
    if (!qs.dsp_muted)
        qsound_init(&qs.chip, (const uint16_t *)cps_m.part[CPS_P_DSP], cps_m.part[CPS_P_OKI], cps_m.part_size[CPS_P_OKI], ECHO);
    else
        memset(&qs.chip, 0, sizeof(qs.chip));
    cps_qsound_board_reset();
}

void cps_qsound_board_reset(void)
{
    z80_t *cpu = &qs.cpu;
    memset(RAM0, 0, 0x1000);
    memset(qs.ram1, 0, sizeof(qs.ram1));
    z80_init(cpu);
    z80_reset(cpu);
    for (int p = 0; p < 256; p++)
    {
        cpu->rd_page[p] = NULL;
        cpu->wr_page[p] = NULL;
        qs.op_pages[p] = NULL; /* opcodes past 0x8000 are read as data */
    }
    for (int p = 0; p < 0x80; p++)
    {
        cpu->rd_page[p] = qs_slow + QS_DATA + p * 256;
        qs.op_pages[p] = qs_slow + QS_OP + p * 256;
    }
    for (unsigned i = 0; i < QS_NHOT; i++)
        if (qs.hot[i])
        {
            qs.op_pages[hot_pages[i]] = qs.hot[i];
            cpu->rd_page[hot_pages[i]] = qs.hot[i] + 256;
        }
    for (int p = 0; p < 0x10; p++)
    {
        cpu->rd_page[0xc0 + p] = cpu->wr_page[0xc0 + p] = RAM0 + p * 256;
        cpu->rd_page[0xf0 + p] = cpu->wr_page[0xf0 + p] = qs.ram1 + p * 256;
    }
    cpu->op_page = qs.op_pages;
    cpu->read = q_read;
    cpu->write = q_write;
    cpu->in = q_in;
    cpu->out = q_out;
    cpu->spin_state = spin_state;
    set_bank(0);
    qs.latch = 0;
    if (!qs.dsp_muted)
        qsound_reset(&qs.chip);
    else
        qs.chip.s.ready = 0x80;
    qs.base = 0;
    qs.next_irq = QS_IRQ_CYCLES;
    qs.frame = 0;
    qs.writes = 0;
    qs.at = qs.rem = 0;
    qs.s1[0] = qs.s1[1] = qs.s2[0] = qs.s2[1] = 0;
}

/* --- core0: the 68000 at the shared RAM ------------------------------------ */

/* At the start of the 68000's frame f: the view, from the newest snapshot of
 * a frame up to f - 2 (core1 is asked to have made it; it is waited for a
 * moment), the 68000's writes of the frames after it put back. */
void CPS_HOT(cps_qsound_frame_begin)(void)
{
    const int32_t f = (int32_t)cps_m.frame;
    int best = -1;
    CPS_PROF_START(tw); /* the wait for core1, in the stats' "OKI6295" slot (3) */
    for (int tries = 0; tries < 4000; tries++) /* core1 a frame behind: at most a few ms */
    {
        best = -1;
        for (int i = 0; i < QS_SNAPS; i++)
        {
            const int32_t t = snap_tag[i];
            if (t >= 0 && t <= f - 2 && (best < 0 || t > snap_tag[best]))
                best = i;
        }
        if (f < 2 || (best >= 0 && snap_tag[best] == f - 2))
            break;
        cps_wait_us(1);
    }
    CPS_PROF_ADD(3, tw);
    cps_memory_barrier();
    int32_t from = 0;
    if (best >= 0)
    {
        memcpy(VIEW(0), SNAP(best), 0x2000);
        from = snap_tag[best] + 1;
    }
    else if (f >= 2)
        from = f - QS_LOG_FRAMES + 1; /* none: the writes there are (a reset's RAM is 0) */
    if (from < 0)
        from = 0;
    for (int32_t g = from; g < f; g++)
    {
        const int i = g % QS_LOG_FRAMES;
        if (log_frame[i] != g)
            continue;
        const uint32_t *w = LOG(g);
        for (int k = 0; k < log_n[i]; k++)
            memset(VIEW(w[k] >> 31) + ((w[k] >> 8) & 0xfff), (uint8_t)w[k], ((w[k] >> 20) & 0x7ff) + 1);
    }
    log_frame[f % QS_LOG_FRAMES] = f;
    log_n[f % QS_LOG_FRAMES] = 0;

    /* the frame's first event: its number, which names core1's snapshot */
    if (cps_m.nevents < CPS_MAX_EVENTS)
    {
        cps_event_t *e = &cps_m.events[cps_m.nevents++];
        e->cycle = (uint32_t)f;
        e->kind = CPS_EV_QFRAME;
        e->value = 0;
        e->data = 0;
    }
}

uint8_t CPS_HOT(cps_qsound_ram_read)(int which, unsigned offset)
{
    return VIEW(which)[offset & 0xfff];
}

/* A write of the 68000: into its view, its log and the frame's events. A
 * byte with the value of the write before, at the next address, makes that
 * one longer: the games fill the RAM at boot, 4 to 6 KB in a frame (one
 * run, which reaches the Z80 at the cycle of its first byte). */
void CPS_HOT(cps_qsound_ram_write)(int which, unsigned offset, uint8_t value)
{
    offset &= 0xfff;
    VIEW(which)[offset] = value;
    const int i = (int)(cps_m.frame % QS_LOG_FRAMES);
    uint32_t *log = LOG(cps_m.frame);
    const uint32_t lw = (uint32_t)which << 31 | offset << 8 | value; /* the run's length - 1 in bits 20-30 */
    if (log_n[i])
    {
        const uint32_t prev = log[log_n[i] - 1], len = ((prev >> 20) & 0x7ff) + 1;
        if ((prev & 0x800000ffu) == (lw & 0x800000ffu) && ((prev >> 8) & 0xfff) + len == offset && len < 0x800)
            log[log_n[i] - 1] = prev + (1u << 20);
        else if (log_n[i] < QS_LOG_MAX)
            log[log_n[i]++] = lw;
    }
    else
        log[log_n[i]++] = lw;

    if (cps_m.nevents > 0)
    {
        cps_event_t *e = &cps_m.events[cps_m.nevents - 1];
        const uint32_t len = (e->cycle >> 18) + 1;
        if (e->kind == CPS_EV_QSHARED && e->value == value && (e->data >> 12) == (unsigned)which &&
            (e->data & 0xfff) + len == offset && len < 0x4000)
        {
            e->cycle += 1u << 18;
            return;
        }
    }
    if (cps_m.nevents >= CPS_MAX_EVENTS)
    {
        cps_m.stats.events_dropped++;
        return;
    }
    cps_event_t *e = &cps_m.events[cps_m.nevents++];
    e->cycle = (uint32_t)(((uint64_t)cps_main_cycle_now() * QS_Z_FRAME) / cps_m.frame_cycles);
    if (e->cycle > QS_Z_FRAME)
        e->cycle = QS_Z_FRAME;
    e->kind = CPS_EV_QSHARED;
    e->value = value;
    e->data = (uint16_t)((unsigned)which << 12 | offset);
}

/* --- core1: a frame ------------------------------------------------------- */

void CPS_HOT(cps_qsound_sound_frame)(const cps_event_t *events, int nevents, int16_t *audio, int n)
{
    int32_t tag = -1;
    qs.nsamples = frame_samples(qs.frame++);
    qs.made = 0;
    qs.audio = audio;
    qs.nout = n;
    qs.jout = 0;
    emit(); /* the first output sample: the last two DSP samples of the frame before */
    for (int ev = 0; ev < nevents; ev++)
    {
        const cps_event_t *e = &events[ev];
        if (e->kind == CPS_EV_QFRAME)
        {
            tag = (int32_t)e->cycle;
            continue;
        }
        if (e->kind != CPS_EV_QSHARED)
            continue;
        run_to((int32_t)(e->cycle & 0x3ffff));
        uint8_t *p = (e->data >> 12) ? &qs.ram1[e->data & 0xfff] : &RAM0[e->data & 0xfff];
        uint32_t len = (e->cycle >> 18) + 1;
        if (len > 0x1000u - (e->data & 0xfff))
            len = 0x1000u - (e->data & 0xfff);
        for (uint32_t k = 0; k < len; k++)
            if (p[k] != e->value)
            {
                memset(p, e->value, len);
                z80_spin_break(&qs.cpu);
                break;
            }
    }
    run_to((int32_t)QS_Z_FRAME);
    dsp_to(qs.nsamples);
    /* the next frame's time starts here: the overshoot carried */
    qs.base -= (int32_t)QS_Z_FRAME;
    qs.next_irq -= (int32_t)QS_Z_FRAME;
    qs.at -= qs.nsamples;
    /* as many output samples as asked for, whatever the rounding left */
    while (qs.jout < n)
    {
        audio[2 * qs.jout] = qs.s1[0];
        audio[2 * qs.jout + 1] = qs.s1[1];
        qs.jout++;
    }
    if (qs.dsp_muted)
        memset(audio, 0, (size_t)(2 * n) * sizeof(int16_t));
    cps_m.stats.z80_spins = qs.cpu.spins;

    /* the RAM as the frame leaves it, for the 68000's view */
    if (tag >= 0)
    {
        const int i = tag % QS_SNAPS;
        snap_tag[i] = -1;
        cps_memory_barrier();
        memcpy(SNAP(i), RAM0, 0x1000);
        memcpy(SNAP(i) + 0x1000, qs.ram1, 0x1000);
        cps_memory_barrier();
        snap_tag[i] = tag;
    }
}

uint32_t cps_qsound_pc(void)
{
    return qs.cpu.pc.w;
}

uint32_t cps_qsound_writes(void)
{
    return qs.writes;
}
