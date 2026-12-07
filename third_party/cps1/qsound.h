/*
 * Capcom QSound DL-1425 (HLE): MAME's sound/qsoundhle.cpp in C (qsound.c).
 */
#ifndef QSOUND_H
#define QSOUND_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The DSP's sample rate: 60 MHz / 2 / 1248 */
#define QSOUND_CLOCK 60000000u
#define QSOUND_DIV 2496u

typedef struct
{
    uint16_t bank;
    int16_t addr; /* the top word is the sample address */
    uint16_t phase;
    uint16_t rate;
    int16_t loop_len;
    int16_t end_addr;
    int16_t volume;
    int16_t echo;
} qsound_voice_t;

typedef struct
{
    uint16_t start_addr, end_addr, bank;
    int16_t volume;
    uint16_t flag;
    int16_t cur_vol, step_size;
    uint16_t cur_addr;
} qsound_adpcm_t;

typedef struct
{
    int tap_count; /* usually 95 */
    int delay_pos;
    uint16_t table_pos;
    int16_t taps[95];
    int16_t delay_line[95];
} qsound_fir_t;

typedef struct
{
    int16_t delay, volume, write_pos, read_pos;
    int16_t delay_line[51];
} qsound_delay_t;

typedef struct
{
    uint16_t end_pos;
    int16_t feedback, length, last_sample;
    int16_t *delay_line; /* QSOUND_ECHO_LINE: a sample's read and write, so slow memory will do */
    int16_t delay_pos;
} qsound_echo_t;

#define QSOUND_ECHO_LINE 1024

/* The DSP's state machine and ready flag (what the sound CPU can see), and
 * the whole chip. */
typedef struct
{
    uint16_t state, next_state;
    int state_counter;
    uint8_t ready;
} qsound_states_t;

typedef struct
{
    const uint16_t *dsp_rom; /* the DSP's internal ROM (dl-1425.bin), 4096 words */
    const uint8_t *rom;      /* the samples */
    uint32_t rom_mask;       /* their size - 1 (a power of 2) */
    qsound_states_t s;
    uint16_t delay_update;
    int16_t out[2];
    qsound_voice_t voice[16];
    qsound_adpcm_t adpcm[3];
    uint16_t voice_pan[16 + 3];
    int16_t pan[16 + 3][2][2]; /* the DSP ROM's pan table at voice_pan: [channel][dry, wet] */
    int16_t voice_output[16 + 3];
    qsound_echo_t echo;
    qsound_fir_t filter[2], alt_filter[2];
    qsound_delay_t wet[2], dry[2];
} qsound_t;

/* echo_line: QSOUND_ECHO_LINE samples of memory for the echo */
void qsound_init(qsound_t *q, const uint16_t *dsp_rom, const uint8_t *rom, uint32_t rom_size, int16_t *echo_line);
void qsound_reset(qsound_t *q);
/* A register written (MAME's write_data: the sound CPU's 0xd002 with the
 * data latch of 0xd000-0xd001). */
void qsound_write(qsound_t *q, uint8_t reg, uint16_t data);
/* The next sample, into q->out. */
void qsound_sample(qsound_t *q);


#ifdef __cplusplus
}
#endif

#endif
