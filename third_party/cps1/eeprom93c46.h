/*
 * The 93C46 serial EEPROM, 128 x 8 bits (eeprom93c46.c).
 */
#ifndef EEPROM93C46_H
#define EEPROM93C46_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct
{
    uint8_t cells[128]; /* 128 cells of 8 bits, or 64 of 16 (big-endian) */
    uint8_t dirty;      /* a cell changed since the board last saved them */
    uint8_t data_bits, address_bits;
    uint8_t state, cs, clk, di, locked, command, address;
    uint16_t accum;
    int bits;
    uint32_t shift;
    uint32_t clock;      /* the time's unit: the 68000's cycles a second */
    uint64_t completion; /* busy until then */
    uint64_t cs_rise;
} eeprom93c46_t;

/* Erased (0xff) cells, 8 bits each (128) or 16 (64: Pang! 3's); the time
 * counted at `clock` per second. */
void eeprom93c46_init(eeprom93c46_t *e, uint32_t clock, int bits16);
/* The chip's power-on state, the cells kept. */
void eeprom93c46_reset(eeprom93c46_t *e);
/* The lines as written at time `now`, and DO as read. */
void eeprom93c46_write(eeprom93c46_t *e, int di, int clk, int cs, uint64_t now);
int eeprom93c46_do(const eeprom93c46_t *e, uint64_t now);

#ifdef __cplusplus
}
#endif

#endif
