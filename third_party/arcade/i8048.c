/*
 * i8048.c - 8048 emulator for galagino/donkey kong arcade audio controller
 * Derived from harbaum/galagino (GPLv3), adapted to be reentrant without globals.
 */

#include "i8048.h"
#include <stddef.h>
#include <string.h>

#define GET_BIT(val, bit) (((val) >> (bit)) & 1)
#define SET_BIT(val, bit) ((val) | (1 << (bit)))
#define CLR_BIT(val, bit) ((val) & ~(1 << (bit)))
#define SET_BIT_TO(val, bit, st) (((val) & ~(1 << (bit))) | (((st) ? 1 : 0) << (bit)))

static inline void ram_write(arcade_i8048_state_t *state, uint8_t addr, uint8_t data) {
    state->ram[addr & 0x7fu] = data;
}

static inline uint8_t ram_read(arcade_i8048_state_t *state, uint8_t addr) {
    return state->ram[addr & 0x7fu];
}

static inline uint8_t readReg(arcade_i8048_state_t *state, uint8_t reg) {
    uint16_t base = !GET_BIT(state->PSW, ARCADE_I8048_BS_BIT)
                        ? ARCADE_I8048_REG_BANK0
                        : ARCADE_I8048_REG_BANK1;
    return ram_read(state, (uint8_t)(base + reg));
}

static inline void writeReg(arcade_i8048_state_t *state, uint8_t reg, uint8_t val) {
    uint16_t base = !GET_BIT(state->PSW, ARCADE_I8048_BS_BIT)
                        ? ARCADE_I8048_REG_BANK0
                        : ARCADE_I8048_REG_BANK1;
    ram_write(state, (uint8_t)(base + reg), val);
}

static inline void setCarry(arcade_i8048_state_t *state, bool carry) {
    state->PSW = (uint8_t)SET_BIT_TO(state->PSW, ARCADE_I8048_CY_BIT, carry);
}

static void addToAcc(arcade_i8048_state_t *state, int value) {
    value &= 0xff;
    int oldA = state->A;
    int oldLoNibble = state->A & 0xf;
    state->A = (uint8_t)((state->A + value) & 0xff);
    int loNibble = state->A & 0xf;
    setCarry(state, oldA > state->A);
    state->PSW = (uint8_t)SET_BIT_TO(state->PSW, ARCADE_I8048_AC_BIT, oldLoNibble > loNibble);
}

static inline uint8_t rom_read_cb(arcade_i8048_state_t *state, uint16_t addr) {
    return state->rom_read ? state->rom_read(state, addr) : 0xffu;
}

static inline uint8_t port_read_cb(arcade_i8048_state_t *state, uint8_t port) {
    return state->port_read ? state->port_read(state, port) : 0u;
}

static inline void port_write_cb(arcade_i8048_state_t *state, uint8_t port, uint8_t val) {
    if (state->port_write) {
        state->port_write(state, port, val);
    }
}

static inline uint8_t xdm_read_cb(arcade_i8048_state_t *state, uint8_t addr) {
    return state->xdm_read ? state->xdm_read(state, addr) : 0xffu;
}

static inline void xdm_write_cb(arcade_i8048_state_t *state, uint8_t addr, uint8_t data) {
    if (state->xdm_write) {
        state->xdm_write(state, addr, data);
    }
}

void arcade_i8048_reset(arcade_i8048_state_t *state) {
    void *userdata = state->userdata;
    uint8_t (*rom_read)(arcade_i8048_state_t *, uint16_t) = state->rom_read;
    uint8_t (*port_read)(arcade_i8048_state_t *, uint8_t) = state->port_read;
    void (*port_write)(arcade_i8048_state_t *, uint8_t, uint8_t) = state->port_write;
    uint8_t (*xdm_read)(arcade_i8048_state_t *, uint8_t) = state->xdm_read;
    void (*xdm_write)(arcade_i8048_state_t *, uint8_t, uint8_t) = state->xdm_write;

    memset(state, 0, sizeof(*state));
    state->userdata = userdata;
    state->rom_read = rom_read;
    state->port_read = port_read;
    state->port_write = port_write;
    state->xdm_read = xdm_read;
    state->xdm_write = xdm_write;

    state->p2_state = 0xff;
    state->notINT = true;
    state->T0 = true;
    state->T1 = true;
    state->PSW = 0x08;
}

static inline void tick(arcade_i8048_state_t *state) {
    if (state->timerRunning) {
        state->cyclesUntilCount--;
        if (!(state->cyclesUntilCount & 31)) {
            state->TF |= (state->T == 0xff);
            state->timerInterruptRequested |= (state->T == 0xff);
            state->T++;
        }
    }
}

static inline uint8_t fetch(arcade_i8048_state_t *state) {
    tick(state);
    return rom_read_cb(state, state->PC++);
}

static void push(arcade_i8048_state_t *state) {
    uint8_t sp = state->PSW & 0x7;
    ram_write(state, (uint8_t)(8 + 2 * sp), (uint8_t)(state->PC & 0xff));
    ram_write(state, (uint8_t)(9 + 2 * sp),
              (uint8_t)((state->PSW & 0xf0) | ((state->PC >> 8) & 0xf)));
    state->PSW = (uint8_t)((state->PSW & 0xf8) | ((sp + 1) & 0x7));
}

static void pop(arcade_i8048_state_t *state, bool restoreState) {
    uint8_t sp = (uint8_t)((state->PSW - 1) & 0x7);
    uint8_t highbyte = ram_read(state, (uint8_t)(9 + 2 * sp));
    state->PC = (uint16_t)(((highbyte & 0xf) << 8) | ram_read(state, (uint8_t)(8 + 2 * sp)));
    if (restoreState) {
        state->PSW = (uint8_t)((highbyte & 0xf0) | 0x8 | (sp & 0x7));
        state->inInterrupt = false;
    } else {
        state->PSW = (uint8_t)((state->PSW & 0xf0) | 0x8 | (sp & 0x7));
    }
}

static void handleInterrupts(arcade_i8048_state_t *state) {
    if (!state->inInterrupt) {
        if (!state->notINT && state->externalInterruptsEnabled) {
            push(state);
            state->PC = 3;
            state->inInterrupt = true;
        } else if (state->timerInterruptRequested && state->tcntInterruptsEnabled) {
            state->timerInterruptRequested = false;
            push(state);
            state->PC = 7;
            state->inInterrupt = true;
        }
    }
}

static inline void cjump(arcade_i8048_state_t *state, bool condition) {
    uint16_t addr = fetch(state) & 0xffu;
    addr |= (state->PC - 1) & 0xf00u;
    if (condition) {
        state->PC = addr;
    }
}

void arcade_i8048_step(arcade_i8048_state_t *state) {
    uint8_t op = fetch(state);

    switch (op) {
    case 0x00:
        break;
    case 0x03:
        addToAcc(state, fetch(state));
        break;
    case 0x04: case 0x24: case 0x44: case 0x64:
    case 0x84: case 0xa4: case 0xc4: case 0xe4:
        state->PC = (uint16_t)((state->DBF ? (1 << 11) : 0) | ((op & 0xe0) << 3) | fetch(state));
        break;
    case 0x05:
        state->externalInterruptsEnabled = true;
        break;
    case 0x07:
        state->A = (uint8_t)((state->A - 1) & 0xff);
        break;
    case 0x09: case 0x0a:
        tick(state);
        state->A = port_read_cb(state, op & 0x3u);
        break;
    case 0x10: case 0x11:
        ram_write(state, readReg(state, op & 0x1u),
                  (uint8_t)(ram_read(state, readReg(state, op & 0x1u)) + 1));
        break;
    case 0x12: case 0x32: case 0x52: case 0x72:
    case 0x92: case 0xb2: case 0xd2: case 0xf2:
        cjump(state, (state->A & (1u << ((op >> 5) & 0x7))) != 0);
        break;
    case 0x13:
        addToAcc(state, GET_BIT(state->PSW, ARCADE_I8048_CY_BIT) + fetch(state));
        break;
    case 0x14: case 0x34: case 0x54: case 0x74:
    case 0x94: case 0xb4: case 0xd4: case 0xf4: {
        uint16_t addr = (uint16_t)((state->DBF ? (1 << 11) : 0) | ((op & 0xe0) << 3) | fetch(state));
        push(state);
        state->PC = addr;
        break;
    }
    case 0x15:
        state->externalInterruptsEnabled = false;
        break;
    case 0x16: {
        uint16_t addr = fetch(state);
        addr |= (state->PC - 1) & 0xf00u;
        if (state->TF) {
            state->TF = false;
            state->PC = addr;
        }
        break;
    }
    case 0x17:
        state->A++;
        break;
    case 0x18: case 0x19: case 0x1a: case 0x1b:
    case 0x1c: case 0x1d: case 0x1e: case 0x1f:
        writeReg(state, op & 0x7u, (uint8_t)(readReg(state, op & 0x7u) + 1));
        break;
    case 0x20: case 0x21: {
        uint8_t pos = readReg(state, op & 0x1u);
        uint8_t tmp = state->A;
        state->A = ram_read(state, pos);
        ram_write(state, pos, tmp);
        break;
    }
    case 0x23:
        state->A = fetch(state);
        break;
    case 0x25:
        state->tcntInterruptsEnabled = true;
        break;
    case 0x26:
        cjump(state, !state->T0);
        break;
    case 0x27:
        state->A = 0;
        break;
    case 0x28: case 0x29: case 0x2a: case 0x2b:
    case 0x2c: case 0x2d: case 0x2e: case 0x2f: {
        uint8_t tmp = readReg(state, op & 0x7u);
        writeReg(state, op & 0x7u, state->A);
        state->A = tmp;
        break;
    }
    case 0x30: case 0x31: {
        uint8_t pos = readReg(state, op & 0x1u);
        uint8_t tmp = ram_read(state, pos) & 0xfu;
        ram_write(state, pos, (uint8_t)((ram_read(state, pos) & 0xf0u) | (state->A & 0x0fu)));
        state->A = (uint8_t)((state->A & 0xf0u) | tmp);
        break;
    }
    case 0x35:
        state->tcntInterruptsEnabled = false;
        state->timerInterruptRequested = false;
        break;
    case 0x36:
        cjump(state, state->T0);
        break;
    case 0x37:
        state->A = (uint8_t)~state->A;
        break;
    case 0x39: case 0x3a:
        tick(state);
        port_write_cb(state, op & 0x3u, state->A);
        break;
    case 0x40: case 0x41:
        state->A |= ram_read(state, readReg(state, op & 0x1u));
        break;
    case 0x42:
        state->A = state->T;
        break;
    case 0x43:
        state->A |= fetch(state);
        break;
    case 0x45:
        state->counterRunning = true;
        state->timerRunning = false;
        break;
    case 0x46:
        cjump(state, !state->T1);
        break;
    case 0x47:
        state->A = (uint8_t)(((state->A & 0x0fu) << 4) | ((state->A & 0xf0u) >> 4));
        break;
    case 0x48: case 0x49: case 0x4a: case 0x4b:
    case 0x4c: case 0x4d: case 0x4e: case 0x4f:
        state->A |= readReg(state, op & 0x7u);
        break;
    case 0x50: case 0x51:
        state->A &= ram_read(state, readReg(state, op & 0x1u));
        break;
    case 0x53:
        state->A &= fetch(state);
        break;
    case 0x55:
        state->counterRunning = false;
        state->timerRunning = true;
        state->cyclesUntilCount = 32;
        break;
    case 0x56:
        cjump(state, state->T1);
        break;
    case 0x57: {
        if ((state->A & 0x0f) > 9 || GET_BIT(state->PSW, ARCADE_I8048_AC_BIT)) {
            state->A = (uint8_t)(state->A + 6);
        }
        int hiNibble = (state->A & 0xf0) >> 4;
        if (hiNibble > 9 || GET_BIT(state->PSW, ARCADE_I8048_CY_BIT)) {
            hiNibble += 6;
        }
        state->A = (uint8_t)(((hiNibble << 4) | (state->A & 0xf)) & 0xff);
        setCarry(state, hiNibble > 15);
        break;
    }
    case 0x58: case 0x59: case 0x5a: case 0x5b:
    case 0x5c: case 0x5d: case 0x5e: case 0x5f:
        state->A &= readReg(state, op & 0x7u);
        break;
    case 0x60: case 0x61:
        addToAcc(state, ram_read(state, readReg(state, op & 0x1u)));
        break;
    case 0x62:
        state->T = state->A;
        break;
    case 0x65:
        state->timerRunning = false;
        state->counterRunning = false;
        break;
    case 0x67: {
        bool newCarry = (state->A & 1u) != 0;
        state->A = (uint8_t)SET_BIT_TO(state->A >> 1, 7, GET_BIT(state->PSW, ARCADE_I8048_CY_BIT));
        setCarry(state, newCarry);
        break;
    }
    case 0x68: case 0x69: case 0x6a: case 0x6b:
    case 0x6c: case 0x6d: case 0x6e: case 0x6f:
        addToAcc(state, readReg(state, op & 0x7u));
        break;
    case 0x70: case 0x71:
        addToAcc(state, GET_BIT(state->PSW, ARCADE_I8048_CY_BIT) +
                            ram_read(state, readReg(state, op & 0x1u)));
        break;
    case 0x76:
        cjump(state, state->F1);
        break;
    case 0x77:
        if (state->A & 1u) state->A = (uint8_t)((state->A >> 1) | 0x80u);
        else state->A >>= 1;
        break;
    case 0x78: case 0x79: case 0x7a: case 0x7b:
    case 0x7c: case 0x7d: case 0x7e: case 0x7f:
        addToAcc(state, GET_BIT(state->PSW, ARCADE_I8048_CY_BIT) + readReg(state, op & 0x7u));
        break;
    case 0x80: case 0x81:
        state->A = xdm_read_cb(state, readReg(state, op & 0x1u));
        tick(state);
        break;
    case 0x83:
        tick(state);
        pop(state, false);
        break;
    case 0x85:
        state->PSW = (uint8_t)CLR_BIT(state->PSW, ARCADE_I8048_F0_BIT);
        break;
    case 0x86:
        cjump(state, state->notINT);
        break;
    case 0x89: case 0x8a:
        port_write_cb(state, op & 0x3u, (uint8_t)((port_read_cb(state, op & 0x3u) | fetch(state)) & 0xff));
        break;
    case 0x90: case 0x91:
        xdm_write_cb(state, readReg(state, op & 0x1u), state->A);
        tick(state);
        break;
    case 0x93:
        tick(state);
        pop(state, true);
        break;
    case 0x95:
        state->PSW = (uint8_t)SET_BIT_TO(state->PSW, ARCADE_I8048_F0_BIT,
                                         !GET_BIT(state->PSW, ARCADE_I8048_F0_BIT));
        break;
    case 0x96:
        cjump(state, state->A != 0);
        break;
    case 0x97:
        state->PSW = (uint8_t)CLR_BIT(state->PSW, ARCADE_I8048_CY_BIT);
        break;
    case 0x99: case 0x9a:
        port_write_cb(state, op & 0x3u, (uint8_t)(port_read_cb(state, op & 0x3u) & fetch(state)));
        break;
    case 0xa0: case 0xa1:
        ram_write(state, readReg(state, op & 0x1u), state->A);
        break;
    case 0xa3:
        tick(state);
        state->A = rom_read_cb(state, (uint16_t)((state->PC & 0xf00u) | state->A));
        break;
    case 0xa5:
        state->F1 = false;
        break;
    case 0xa7:
        state->PSW = (uint8_t)SET_BIT_TO(state->PSW, ARCADE_I8048_CY_BIT,
                                         !GET_BIT(state->PSW, ARCADE_I8048_CY_BIT));
        break;
    case 0xa8: case 0xa9: case 0xaa: case 0xab:
    case 0xac: case 0xad: case 0xae: case 0xaf:
        writeReg(state, op & 0x7u, state->A);
        break;
    case 0xb0: case 0xb1:
        ram_write(state, readReg(state, op & 0x1u), fetch(state));
        break;
    case 0xb3:
        tick(state);
        state->PC = (uint16_t)((state->PC & 0xff00u) |
                               rom_read_cb(state, (uint16_t)((state->PC & 0xff00u) | state->A)));
        break;
    case 0xb5:
        state->F1 = !state->F1;
        break;
    case 0xb6:
        cjump(state, GET_BIT(state->PSW, ARCADE_I8048_F0_BIT) != 0);
        break;
    case 0xb8: case 0xb9: case 0xba: case 0xbb:
    case 0xbc: case 0xbd: case 0xbe: case 0xbf:
        writeReg(state, op & 0x7u, fetch(state));
        break;
    case 0xc5:
        state->PSW = (uint8_t)CLR_BIT(state->PSW, ARCADE_I8048_BS_BIT);
        break;
    case 0xc6:
        cjump(state, state->A == 0);
        break;
    case 0xc7:
        state->A = state->PSW;
        break;
    case 0xc8: case 0xc9: case 0xca: case 0xcb:
    case 0xcc: case 0xcd: case 0xce: case 0xcf:
        writeReg(state, op & 0x7u, (uint8_t)(readReg(state, op & 0x7u) - 1));
        break;
    case 0xd0: case 0xd1:
        state->A ^= ram_read(state, readReg(state, op & 0x1u));
        break;
    case 0xd3:
        state->A ^= fetch(state);
        break;
    case 0xd5:
        state->PSW = (uint8_t)SET_BIT(state->PSW, ARCADE_I8048_BS_BIT);
        break;
    case 0xd7:
        state->PSW = state->A;
        break;
    case 0xd8: case 0xd9: case 0xda: case 0xdb:
    case 0xdc: case 0xdd: case 0xde: case 0xdf:
        state->A ^= readReg(state, op & 0x7u);
        break;
    case 0xe3:
        tick(state);
        state->A = rom_read_cb(state, (uint16_t)(0x300u | state->A));
        break;
    case 0xe5:
        state->DBF = false;
        break;
    case 0xe6:
        cjump(state, !GET_BIT(state->PSW, ARCADE_I8048_CY_BIT));
        break;
    case 0xe7:
        state->A = (uint8_t)(((state->A << 1) & 0xffu) | ((state->A & 0x80u) >> 7));
        break;
    case 0xe8: case 0xe9: case 0xea: case 0xeb:
    case 0xec: case 0xed: case 0xee: case 0xef: {
        uint8_t val = (uint8_t)(readReg(state, op & 0x7u) - 1);
        writeReg(state, op & 0x7u, val);
        cjump(state, val != 0);
        break;
    }
    case 0xf0: case 0xf1:
        state->A = ram_read(state, readReg(state, op & 0x1u));
        break;
    case 0xf5:
        state->DBF = true;
        break;
    case 0xf6:
        cjump(state, GET_BIT(state->PSW, ARCADE_I8048_CY_BIT) != 0);
        break;
    case 0xf7: {
        uint8_t newCarry = state->A & 0x80u;
        state->A = (uint8_t)((state->A << 1) & 0xffu);
        if (GET_BIT(state->PSW, ARCADE_I8048_CY_BIT)) {
            state->A |= 1u;
        }
        setCarry(state, newCarry > 0);
        break;
    }
    case 0xf8: case 0xf9: case 0xfa: case 0xfb:
    case 0xfc: case 0xfd: case 0xfe: case 0xff:
        state->A = readReg(state, op & 0x7u);
        break;
    default:
        break;
    }
    handleInterrupts(state);
}
