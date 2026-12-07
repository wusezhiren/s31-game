#ifndef S31_ARCADE_Z80_H_
#define S31_ARCADE_Z80_H_

#include <stdbool.h>
#include <stdint.h>

typedef struct arcade_z80 arcade_z80;
struct arcade_z80 {
    uint8_t (*read_byte)(void *, uint16_t);
    void (*write_byte)(void *, uint16_t, uint8_t);
    uint8_t (*port_in)(arcade_z80 *, uint8_t);
    void (*port_out)(arcade_z80 *, uint8_t, uint8_t);
    void *userdata;

    unsigned long cyc;

    uint16_t pc, sp, ix, iy;
    uint16_t mem_ptr;
    uint8_t a, b, c, d, e, h, l;
    uint8_t a_, b_, c_, d_, e_, h_, l_, f_;
    uint8_t i, r;

    bool sf : 1, zf : 1, yf : 1, hf : 1, xf : 1, pf : 1, nf : 1, cf : 1;

    uint8_t iff_delay;
    uint8_t interrupt_mode;
    uint8_t int_data;
    bool iff1 : 1, iff2 : 1;
    bool halted : 1;
    bool int_pending : 1, nmi_pending : 1;
};

void arcade_z80_init(arcade_z80 *const z);
void arcade_z80_step(arcade_z80 *const z);
void arcade_z80_gen_nmi(arcade_z80 *const z);
void arcade_z80_gen_int(arcade_z80 *const z, uint8_t data);

#endif /* S31_ARCADE_Z80_H_ */
