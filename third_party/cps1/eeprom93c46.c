/*
 * The 93C46 serial EEPROM, as the QSound games have it (128 cells of 8
 * bits) and Pang! 3 (64 of 16): MAME's machine/eepromser.cpp and eeprom.cpp
 * (license BSD-3-Clause, copyright-holders Aaron Giles) for
 * EEPROM_93C46_8BIT and _16BIT, in C.
 *
 * The chip sees CS, CLK and DI (the 68000's writes to 0xf1c006) and answers
 * on DO. A write or an erase keeps it busy for MAME's time (2 ms for a cell,
 * 8 ms for the whole chip), counted in the 68000's cycles: DO reads 0 while
 * CS is raised again and the chip is busy.
 */
#include "eeprom93c46.h"

#include <string.h>

enum
{
    ST_IN_RESET,
    ST_WAIT_FOR_START_BIT,
    ST_WAIT_FOR_COMMAND,
    ST_READING_DATA,
    ST_WAIT_FOR_DATA,
    ST_WAIT_FOR_COMPLETION
};

enum
{
    CMD_INVALID,
    CMD_READ,
    CMD_WRITE,
    CMD_ERASE,
    CMD_LOCK,
    CMD_UNLOCK,
    CMD_WRITEALL,
    CMD_ERASEALL
};

#define ADDRESS_BITS (e->address_bits)
#define DATA_BITS (e->data_bits)
#define CELLS (1u << e->address_bits)

void eeprom93c46_init(eeprom93c46_t *e, uint32_t clock, int bits16)
{
    memset(e->cells, 0xff, sizeof(e->cells));
    e->data_bits = bits16 ? 16 : 8;
    e->address_bits = bits16 ? 6 : 7;
    e->clock = clock;
    e->dirty = 0;
    eeprom93c46_reset(e);
}

void eeprom93c46_reset(eeprom93c46_t *e)
{
    e->state = ST_IN_RESET;
    e->cs = e->clk = e->di = 0;
    e->locked = 1;
    e->bits = 0;
    e->accum = 0;
    e->command = CMD_INVALID;
    e->address = 0;
    e->shift = 0;
    e->completion = 0;
    e->cs_rise = 0;
}

static uint64_t after_us(const eeprom93c46_t *e, uint64_t now, uint32_t us)
{
    return now + (uint64_t)us * e->clock / 1000000u;
}

static int ready(const eeprom93c46_t *e, uint64_t now)
{
    return now >= e->completion;
}

static uint32_t cell(const eeprom93c46_t *e, unsigned a)
{
    return e->data_bits == 16 ? (uint32_t)e->cells[2 * a] << 8 | e->cells[2 * a + 1] : e->cells[a];
}

static void store(eeprom93c46_t *e, unsigned a, uint32_t v)
{
    if (cell(e, a) == (v & ((1u << e->data_bits) - 1)))
        return;
    if (e->data_bits == 16)
    {
        e->cells[2 * a] = (uint8_t)(v >> 8);
        e->cells[2 * a + 1] = (uint8_t)v;
    }
    else
        e->cells[a] = (uint8_t)v;
    e->dirty = 1;
}

static void execute_command(eeprom93c46_t *e, uint64_t now)
{
    /* MAME's eeprom_serial_93cxx_device::parse_command_and_address */
    e->command = CMD_INVALID;
    e->address = e->accum & ((1u << ADDRESS_BITS) - 1);
    switch (e->accum >> ADDRESS_BITS)
    {
    case 0:
        switch (e->address >> (ADDRESS_BITS - 2))
        {
        case 0:
            e->command = CMD_LOCK;
            break;
        case 1:
            e->command = CMD_WRITEALL;
            break;
        case 2:
            e->command = CMD_ERASEALL;
            break;
        case 3:
            e->command = CMD_UNLOCK;
            break;
        }
        e->address = 0;
        break;
    case 1:
        e->command = CMD_WRITE;
        break;
    case 2:
        e->command = CMD_READ;
        break;
    case 3:
        e->command = CMD_ERASE;
        break;
    }
    e->bits = 0;
    switch (e->command)
    {
    case CMD_READ:
        e->shift = 0; /* the dummy 0 bit before the first clock */
        e->state = ST_READING_DATA;
        break;
    case CMD_WRITE:
    case CMD_WRITEALL:
        e->shift = 0;
        e->state = ST_WAIT_FOR_DATA;
        break;
    case CMD_ERASE:
        if (e->locked)
        {
            e->state = ST_IN_RESET;
            break;
        }
        store(e, e->address, 0xffff);
        e->completion = after_us(e, now, 1000);
        e->state = ST_WAIT_FOR_COMPLETION;
        break;
    case CMD_LOCK:
        e->locked = 1;
        e->state = ST_IN_RESET;
        break;
    case CMD_UNLOCK:
        e->locked = 0;
        e->state = ST_IN_RESET;
        break;
    case CMD_ERASEALL:
        if (e->locked)
        {
            e->state = ST_IN_RESET;
            break;
        }
        for (unsigned a = 0; a < CELLS; a++)
            store(e, a, 0xffff);
        e->completion = after_us(e, now, 8000);
        e->state = ST_WAIT_FOR_COMPLETION;
        break;
    default:
        e->state = ST_IN_RESET;
        break;
    }
}

static void execute_write(eeprom93c46_t *e, uint64_t now)
{
    if (e->locked)
    {
        e->state = ST_IN_RESET;
        return;
    }
    if (e->command == CMD_WRITE)
    {
        store(e, e->address, e->shift);
        e->completion = after_us(e, now, 1750);
    }
    else /* CMD_WRITEALL: ANDed with what is there (an ERASEALL goes first) */
    {
        for (unsigned a = 0; a < CELLS; a++)
            store(e, a, cell(e, a) & e->shift);
        e->completion = after_us(e, now, 8000);
    }
    e->state = ST_WAIT_FOR_COMPLETION;
}

enum
{
    EV_CS_RISE,
    EV_CS_FALL,
    EV_CLK_RISE,
    EV_CLK_FALL
};

static void handle_event(eeprom93c46_t *e, int ev, uint64_t now)
{
    switch (e->state)
    {
    case ST_IN_RESET:
        if (ev == EV_CS_RISE)
            e->state = ST_WAIT_FOR_START_BIT;
        break;
    case ST_WAIT_FOR_START_BIT:
        /* a clock edge at the very time CS rose is not taken */
        if (ev == EV_CLK_RISE && e->di && ready(e, now) && now > e->cs_rise)
        {
            e->accum = 0;
            e->bits = 0;
            e->state = ST_WAIT_FOR_COMMAND;
        }
        else if (ev == EV_CS_FALL)
            e->state = ST_IN_RESET;
        break;
    case ST_WAIT_FOR_COMMAND:
        if (ev == EV_CLK_RISE)
        {
            e->accum = (uint16_t)((e->accum << 1) | e->di);
            if (++e->bits == 2 + ADDRESS_BITS)
                execute_command(e, now);
        }
        else if (ev == EV_CS_FALL)
            e->state = ST_IN_RESET;
        break;
    case ST_READING_DATA:
        if (ev == EV_CLK_RISE)
        {
            const int bit_index = e->bits++;
            if (bit_index == 0) /* no streaming: one cell */
                e->shift = cell(e, e->address & ((1u << ADDRESS_BITS) - 1)) << (32 - DATA_BITS);
            else
                e->shift = (e->shift << 1) | 1;
        }
        else if (ev == EV_CS_FALL)
            e->state = ST_IN_RESET;
        break;
    case ST_WAIT_FOR_DATA:
        if (ev == EV_CLK_RISE)
        {
            e->shift = (e->shift << 1) | e->di;
            if (++e->bits == DATA_BITS)
                execute_write(e, now);
        }
        else if (ev == EV_CS_FALL)
            e->state = ST_IN_RESET;
        break;
    case ST_WAIT_FOR_COMPLETION:
        if (ev == EV_CS_FALL)
            e->state = ST_IN_RESET;
        break;
    }
}

void eeprom93c46_write(eeprom93c46_t *e, int di, int clk, int cs, uint64_t now)
{
    /* MAME's port order: DI, then CLK, then CS */
    e->di = (uint8_t)(di & 1);
    clk &= 1;
    if (clk != e->clk)
    {
        e->clk = (uint8_t)clk;
        handle_event(e, clk ? EV_CLK_RISE : EV_CLK_FALL, now);
    }
    cs &= 1;
    if (cs != e->cs)
    {
        e->cs = (uint8_t)cs;
        if (cs)
            e->cs_rise = now;
        handle_event(e, cs ? EV_CS_RISE : EV_CS_FALL, now);
    }
}

int eeprom93c46_do(const eeprom93c46_t *e, uint64_t now)
{
    /* DO is also READY/BUSY: polled with CS raised after a write */
    if (e->state == ST_WAIT_FOR_START_BIT)
        return ready(e, now);
    if (e->state == ST_READING_DATA)
        return (e->shift & 0x80000000u) != 0;
    return 1; /* tristated, pulled up */
}
