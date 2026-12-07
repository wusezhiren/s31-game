/*
 * Capcom QSound DL-1425 (HLE): MAME's sound/qsoundhle.cpp (license
 * BSD-3-Clause, copyright-holders superctr, Valley Bell; based on the
 * disassembled DSP program) in C.
 *
 * 16 PCM voices and 3 ADPCM ones, panned through the DSP ROM's tables into
 * a dry and a wet mix per channel, an echo, a 95-tap FIR filter on the wet
 * mix (in mode 2 also on the dry one, 45 and 44 taps), and a delay line with
 * volume on each; one sample every 1248 cycles of the 30 MHz DSP.
 *
 * The arithmetic is MAME's, its integer widths kept; where MAME's C++ relies
 * on a 32-bit product shifted past the sign, the shift is done unsigned (the
 * same bits, without the undefined overflow).
 *
 * The state machine (and the ready flag the sound CPU polls before each
 * write) is states_step().
 */
#include "qsound.h"

#include <string.h>

#include "cps_port.h" /* CPS_HOT: the sample's code in SRAM on the board */

/* the DSP ROM's tables and the program's states (qsoundhle.h) */
#define DATA_PAN_TAB 0x110
#define DATA_ADPCM_TAB 0x9dc
#define DATA_FILTER_TAB 0xd53 /* dual filter mode, 5 tables * 95 taps each */
#define DATA_FILTER_TAB2 0xf2e

#define STATE_BOOT 0x000
#define STATE_INIT1 0x288
#define STATE_INIT2 0x61a
#define STATE_REFRESH1 0x039
#define STATE_REFRESH2 0x04f
#define STATE_NORMAL1 0x314
#define STATE_NORMAL2 0x6b2

#define PAN_TABLE_DRY 0
#define PAN_TABLE_WET 98
#define PAN_TABLE_CH_OFFSET 196
#define FILTER_ENTRY_SIZE 95
#define DELAY_BASE_OFFSET 0x554
#define DELAY_BASE_OFFSET2 0x53c

#define SHL(v, n) ((int32_t)((uint32_t)(v) << (n)))

static inline int32_t clamp32(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static inline uint16_t dsp_rom(const qsound_t *q, uint16_t addr)
{
    return q->dsp_rom[addr & 0xfff];
}

static inline int16_t read_sample(const qsound_t *q, uint16_t bank, uint16_t address)
{
    bank &= 0x7fff;
    const uint32_t a = (((uint32_t)bank << 16) | address) & 0xffffff; /* a 24-bit space */
    return (int16_t)(q->rom[a & q->rom_mask] << 8);                   /* bits 0-7 tied to ground */
}

/* ---------------------------------------------------------------------------
 * The state machine
 * ------------------------------------------------------------------------ */

enum
{
    ACT_NONE,
    ACT_INIT,     /* arg: the mode */
    ACT_REFRESH1, /* the filters' taps for mode 1 */
    ACT_REFRESH2,
    ACT_NORMAL /* arg: the counter before this sample, | 0x100 in mode 2 */
};

static int CPS_HOT(states_step)(qsound_states_t *s, int *arg)
{
    switch (s->state)
    {
    case STATE_REFRESH1:
        s->state = s->next_state = STATE_NORMAL1;
        return ACT_REFRESH1;
    case STATE_REFRESH2:
        s->state = s->next_state = STATE_NORMAL2;
        return ACT_REFRESH2;
    case STATE_NORMAL1:
    case STATE_NORMAL2:
        s->ready = 0x80;
        *arg = s->state_counter | (s->state == STATE_NORMAL2 ? 0x100 : 0);
        /* after 6 samples, the next state is executed */
        if (++s->state_counter > 5)
        {
            s->state_counter = 0;
            s->state = s->next_state;
        }
        return ACT_NORMAL;
    default: /* STATE_BOOT, STATE_INIT1, STATE_INIT2: state_init() */
    {
        const int mode = s->state == STATE_INIT2;
        /* busy for 4 samples, including the filter refresh */
        if (s->state_counter >= 2)
        {
            s->state_counter = 0;
            s->state = s->next_state;
            return ACT_NONE;
        }
        if (s->state_counter == 1)
        {
            s->state_counter++;
            return ACT_NONE;
        }
        s->next_state = mode ? STATE_REFRESH2 : STATE_REFRESH1;
        s->ready = 0;
        s->state_counter = 1;
        *arg = mode;
        return ACT_INIT;
    }
    }
}

static void states_reset(qsound_states_t *s)
{
    s->ready = 0;
    s->state = STATE_BOOT;
    s->next_state = 0;
    s->state_counter = 0;
}

/* ---------------------------------------------------------------------------
 * The chip
 * ------------------------------------------------------------------------ */

static void pan_update(qsound_t *q, int i);

void qsound_init(qsound_t *q, const uint16_t *dsp_rom, const uint8_t *rom, uint32_t rom_size, int16_t *echo_line)
{
    memset(q, 0, sizeof(*q));
    q->echo.delay_line = echo_line;
    memset(echo_line, 0, QSOUND_ECHO_LINE * sizeof(int16_t));
    q->dsp_rom = dsp_rom;
    q->rom = rom;
    uint32_t m = 1;
    while (m < rom_size)
        m <<= 1;
    q->rom_mask = m - 1;
    for (int i = 0; i < 19; i++)
        pan_update(q, i);
    qsound_reset(q);
}

void qsound_reset(qsound_t *q)
{
    states_reset(&q->s);
    q->out[0] = q->out[1] = 0;
}

/* a voice's pan from the DSP ROM's tables (MAME reads them every sample;
 * the ROM does not change) */
static void pan_update(qsound_t *q, int i)
{
    for (int ch = 0; ch < 2; ch++)
    {
        const uint16_t pan_index = (uint16_t)(q->voice_pan[i] + ch * PAN_TABLE_CH_OFFSET);
        q->pan[i][ch][0] = (int16_t)dsp_rom(q, (uint16_t)(pan_index + PAN_TABLE_DRY));
        q->pan[i][ch][1] = (int16_t)dsp_rom(q, (uint16_t)(pan_index + PAN_TABLE_WET));
    }
}

void qsound_write(qsound_t *q, uint8_t reg, uint16_t data)
{
    uint16_t *d = NULL;
    if (reg < 0x80)
    {
        const int i = reg >> 3;
        switch (reg & 7)
        {
        case 0:
            d = &q->voice[(i + 1) % 16].bank; /* the bank applies to the next voice */
            break;
        case 1:
            d = (uint16_t *)&q->voice[i].addr;
            break;
        case 2:
            d = &q->voice[i].rate;
            break;
        case 3:
            d = &q->voice[i].phase;
            break;
        case 4:
            d = (uint16_t *)&q->voice[i].loop_len;
            break;
        case 5:
            d = (uint16_t *)&q->voice[i].end_addr;
            break;
        case 6:
            d = (uint16_t *)&q->voice[i].volume;
            break;
        }
    }
    else if (reg < 0x90)
        d = &q->voice_pan[reg - 0x80];
    else if (reg < 0x93)
        d = &q->voice_pan[16 + reg - 0x90];
    else if (reg == 0x93)
        d = (uint16_t *)&q->echo.feedback;
    else if (reg >= 0xba && reg < 0xca)
        d = (uint16_t *)&q->voice[reg - 0xba].echo;
    else if (reg >= 0xca && reg < 0xd6)
    {
        qsound_adpcm_t *a = &q->adpcm[(reg - 0xca) >> 2];
        switch ((reg - 0xca) & 3)
        {
        case 0:
            d = &a->start_addr;
            break;
        case 1:
            d = &a->end_addr;
            break;
        case 2:
            d = &a->bank;
            break;
        case 3:
            d = (uint16_t *)&a->volume;
            break;
        }
    }
    else if (reg >= 0xd6 && reg < 0xd9)
        d = &q->adpcm[reg - 0xd6].flag; /* non-zero: start */
    else
        switch (reg)
        {
        case 0xd9:
            d = &q->echo.end_pos;
            break;
        case 0xda:
        case 0xdc:
            d = &q->filter[(reg - 0xda) >> 1].table_pos;
            break;
        case 0xdb:
        case 0xdd:
            d = &q->alt_filter[(reg - 0xdb) >> 1].table_pos;
            break;
        case 0xde:
        case 0xe0:
            d = (uint16_t *)&q->wet[(reg - 0xde) >> 1].delay;
            break;
        case 0xdf:
        case 0xe1:
            d = (uint16_t *)&q->dry[(reg - 0xdf) >> 1].delay;
            break;
        case 0xe2:
            d = &q->delay_update; /* non-zero: the delays updated */
            break;
        case 0xe3:
            d = &q->s.next_state;
            break;
        case 0xe4:
        case 0xe6:
            d = (uint16_t *)&q->wet[(reg - 0xe4) >> 1].volume;
            break;
        case 0xe5:
        case 0xe7:
            d = (uint16_t *)&q->dry[(reg - 0xe5) >> 1].volume;
            break;
        }
    if (d)
        *d = data;
    if (reg >= 0x80 && reg < 0x93)
        pan_update(q, reg < 0x90 ? reg - 0x80 : 16 + reg - 0x90);
    q->s.ready = 0;
}

/* a PCM voice: 16 of them, each updated every sample */
static inline int16_t voice_update(const qsound_t *q, qsound_voice_t *v, int32_t *echo_out)
{
    /* silent: 0 whatever the sample (not read) */
    const int16_t output = v->volume ? (int16_t)((v->volume * read_sample(q, v->bank, (uint16_t)v->addr)) >> 14) : 0;
    *echo_out += SHL(output * v->echo, 2);

    /* the rate added to the phase, looped back if needed */
    int32_t new_phase = (int32_t)v->rate + (int32_t)(SHL(v->addr, 12) | (v->phase >> 4));
    if ((new_phase >> 12) >= v->end_addr)
        new_phase -= SHL(v->loop_len, 12);
    new_phase = clamp32(new_phase, -0x8000000, 0x7ffffff);
    v->addr = (int16_t)(new_phase >> 12);
    v->phase = (uint16_t)(SHL(new_phase, 4) & 0xffff);
    return output;
}

/* an ADPCM voice: 3 of them, one updated every sample; its volume set when a
 * sample starts */
static inline int16_t adpcm_update(const qsound_t *q, qsound_adpcm_t *a, int16_t curr_sample, int nibble)
{
    int8_t step;
    if (!nibble)
    {
        if (a->cur_addr == a->end_addr) /* muted at the end */
            a->cur_vol = 0;
        if (a->flag) /* started */
        {
            curr_sample = 0;
            a->flag = 0;
            a->step_size = 10;
            a->cur_vol = a->volume;
            a->cur_addr = a->start_addr;
        }
        step = (int8_t)(read_sample(q, a->bank, a->cur_addr) >> 8); /* the top nibble */
    }
    else
        step = (int8_t)(read_sample(q, a->bank, a->cur_addr++) >> 4); /* the bottom one */
    step = (int8_t)(step >> 4); /* sign extended */

    /* delta = (0.5 + abs(step)) * step_size */
    const int s2 = step * 2;
    int32_t delta = ((1 + (s2 < 0 ? -s2 : s2)) * a->step_size) >> 1;
    if (step <= 0)
        delta = -delta;
    delta += curr_sample;
    delta = clamp32(delta, -32768, 32767);

    a->step_size = (int16_t)((dsp_rom(q, (uint16_t)(DATA_ADPCM_TAB + 8 + step)) * a->step_size) >> 6);
    if (a->step_size < 1)
        a->step_size = 1;
    if (a->step_size > 2000)
        a->step_size = 2000;
    return (int16_t)((delta * a->cur_vol) >> 16);
}

/* the echo: a moving average of the delay line's output */
static inline int16_t echo_apply(qsound_echo_t *e, int32_t input)
{
    int32_t old_sample = e->delay_line[e->delay_pos];
    const int32_t last_sample = e->last_sample;
    e->last_sample = (int16_t)old_sample;
    old_sample = (old_sample + last_sample) >> 1;

    const int32_t new_sample = (int32_t)((uint32_t)input + (uint32_t)SHL(old_sample * e->feedback, 2));
    e->delay_line[e->delay_pos++] = (int16_t)(new_sample >> 16);
    if (e->delay_pos >= e->length)
        e->delay_pos = 0;
    return (int16_t)old_sample;
}

/* the FIR filter, the Q1 transfer function */
static int32_t CPS_HOT(fir_apply)(qsound_fir_t *f, int16_t input)
{
    /* MAME's loop goes once round the ring of tap_count - 1 samples from
     * delay_pos: here in two runs, the products summed (modulo 2^32, as
     * MAME's sum of shifted products is) and shifted once */
    const int len = f->tap_count - 1, pos = f->delay_pos;
    const int16_t *t = f->taps;
    uint32_t acc = 0;
    for (int i = pos; i < len; i++)
        acc += (uint32_t)(*t++ * f->delay_line[i]);
    for (int i = 0; i < pos; i++)
        acc += (uint32_t)(*t++ * f->delay_line[i]);
    acc += (uint32_t)(*t * input);
    f->delay_line[pos] = input;
    f->delay_pos = pos + 1 >= len ? 0 : pos + 1;
    return (int32_t)(0u - (acc << 2));
}

/* the delay line and the component's volume */
static inline int32_t delay_apply(qsound_delay_t *d, int32_t input)
{
    d->delay_line[d->write_pos++] = (int16_t)(input >> 16);
    if (d->write_pos >= 51)
        d->write_pos = 0;
    const int32_t output = d->delay_line[d->read_pos++] * d->volume;
    if (d->read_pos >= 51)
        d->read_pos = 0;
    return output;
}

/* the read position moved to match a new delay */
static void delay_update(qsound_delay_t *d)
{
    const int16_t new_read_pos = (int16_t)((d->write_pos - d->delay) % 51);
    d->read_pos = (int16_t)(new_read_pos < 0 ? new_read_pos + 51 : new_read_pos);
}

static void state_init(qsound_t *q, int mode)
{
    memset(q->voice, 0, sizeof(q->voice));
    memset(q->adpcm, 0, sizeof(q->adpcm));
    memset(q->filter, 0, sizeof(q->filter));
    memset(q->alt_filter, 0, sizeof(q->alt_filter));
    memset(q->wet, 0, sizeof(q->wet));
    memset(q->dry, 0, sizeof(q->dry));
    int16_t *const line = q->echo.delay_line; /* MAME's m_echo = qsound_echo() */
    memset(&q->echo, 0, sizeof(q->echo));
    q->echo.delay_line = line;
    memset(line, 0, QSOUND_ECHO_LINE * sizeof(int16_t));
    for (int i = 0; i < 19; i++)
    {
        q->voice_pan[i] = DATA_PAN_TAB + 0x10;
        q->voice_output[i] = 0;
        pan_update(q, i);
    }
    for (int i = 0; i < 16; i++)
        q->voice[i].bank = 0x8000;
    for (int i = 0; i < 3; i++)
        q->adpcm[i].bank = 0x8000;
    if (mode == 0)
    {
        q->wet[0].delay = 0;
        q->dry[0].delay = 46;
        q->wet[1].delay = 0;
        q->dry[1].delay = 48;
        q->filter[0].table_pos = DATA_FILTER_TAB + FILTER_ENTRY_SIZE * 1;
        q->filter[1].table_pos = DATA_FILTER_TAB + FILTER_ENTRY_SIZE * 2;
        q->echo.end_pos = DELAY_BASE_OFFSET + 6;
    }
    else
    {
        q->wet[0].delay = 1;
        q->dry[0].delay = 0;
        q->wet[1].delay = 0;
        q->dry[1].delay = 0;
        q->filter[0].table_pos = 0xf73;
        q->filter[1].table_pos = 0xfa4;
        q->alt_filter[0].table_pos = 0xf73;
        q->alt_filter[1].table_pos = 0xfa4;
        q->echo.end_pos = DELAY_BASE_OFFSET2 + 6;
    }
    for (int ch = 0; ch < 2; ch++)
        q->wet[ch].volume = q->dry[ch].volume = 0x3fff;
    q->delay_update = 1;
}

static void refresh_filters(qsound_t *q, int mode2)
{
    for (int ch = 0; ch < 2; ch++)
    {
        qsound_fir_t *f = &q->filter[ch];
        f->delay_pos = 0;
        f->tap_count = mode2 ? 45 : 95;
        for (int i = 0; i < f->tap_count; i++)
            f->taps[i] = (int16_t)dsp_rom(q, (uint16_t)(f->table_pos + i));
        if (mode2)
        {
            qsound_fir_t *a = &q->alt_filter[ch];
            a->delay_pos = 0;
            a->tap_count = 44;
            for (int i = 0; i < 44; i++)
                a->taps[i] = (int16_t)dsp_rom(q, (uint16_t)(a->table_pos + i));
        }
    }
}

static void CPS_HOT(normal_update)(qsound_t *q, int arg)
{
    const int counter = arg & 0xff, mode2 = arg >> 8;

    /* the echo's length */
    int16_t len = (int16_t)(q->echo.end_pos - (mode2 ? DELAY_BASE_OFFSET2 : DELAY_BASE_OFFSET));
    q->echo.length = (int16_t)(len < 0 ? 0 : len > 1024 ? 1024 : len);

    int32_t echo_input = 0;
    for (int i = 0; i < 16; i++)
        q->voice_output[i] = voice_update(q, &q->voice[i], &echo_input);

    /* an ADPCM voice every third sample */
    const int av = counter % 3;
    q->voice_output[16 + av] = adpcm_update(q, &q->adpcm[av], q->voice_output[16 + av], counter / 3);

    const int16_t echo_output = echo_apply(&q->echo, echo_input);

    for (int ch = 0; ch < 2; ch++)
    {
        /* the echo is on the unfiltered part of the left channel and the
         * filtered part of the right one */
        int32_t wet = ch == 1 ? SHL(echo_output, 14) : 0;
        int32_t dry = ch == 0 ? SHL(echo_output, 14) : 0;
        for (int i = 0; i < 19; i++)
        {
            dry = (int32_t)((uint32_t)dry - (uint32_t)(q->voice_output[i] * q->pan[i][ch][0]));
            wet = (int32_t)((uint32_t)wet - (uint32_t)(q->voice_output[i] * q->pan[i][ch][1]));
        }
        dry = SHL(clamp32(dry, -0x1fffffff, 0x1fffffff), 2);
        wet = SHL(clamp32(wet, -0x1fffffff, 0x1fffffff), 2);

        wet = fir_apply(&q->filter[ch], (int16_t)(wet >> 16));
        if (mode2)
            dry = fir_apply(&q->alt_filter[ch], (int16_t)(dry >> 16));

        int32_t output = (int32_t)((uint32_t)delay_apply(&q->wet[ch], wet) + (uint32_t)delay_apply(&q->dry[ch], dry));
        output = (int32_t)(((uint32_t)output + 0x2000) & ~0x3fffu); /* the DSP's rounding */
        q->out[ch] = (int16_t)clamp32(output >> 14, -0x7fff, 0x7fff);

        if (q->delay_update)
        {
            delay_update(&q->wet[ch]);
            delay_update(&q->dry[ch]);
        }
    }
    q->delay_update = 0;
}

void CPS_HOT(qsound_sample)(qsound_t *q)
{
    int arg = 0;
    switch (states_step(&q->s, &arg))
    {
    case ACT_INIT:
        state_init(q, arg);
        break;
    case ACT_REFRESH1:
        refresh_filters(q, 0);
        break;
    case ACT_REFRESH2:
        refresh_filters(q, 1);
        break;
    case ACT_NORMAL:
        normal_update(q, arg);
        break;
    default:
        break;
    }
}
