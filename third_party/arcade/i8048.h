#ifndef S31_ARCADE_I8048_H_
#define S31_ARCADE_I8048_H_

#include <stdbool.h>
#include <stdint.h>

/* PSW 标志位索引 */
#define ARCADE_I8048_CY_BIT 7
#define ARCADE_I8048_AC_BIT 6
#define ARCADE_I8048_F0_BIT 5
#define ARCADE_I8048_BS_BIT 4

#define ARCADE_I8048_REG_BANK0 0
#define ARCADE_I8048_REG_BANK1 24

typedef struct arcade_i8048_state arcade_i8048_state_t;

struct arcade_i8048_state {
    bool TF;
    bool notINT;
    bool timerInterruptRequested;
    bool T0;
    bool T1;

    uint8_t T;
    uint8_t A;
    uint16_t PC;
    uint8_t PSW;
    bool DBF;
    bool F1;

    bool externalInterruptsEnabled;
    bool tcntInterruptsEnabled;
    bool counterRunning;
    bool timerRunning;
    long cyclesUntilCount;
    bool inInterrupt;

    uint8_t ram[128];
    int p2_state;

    void *userdata;
    uint8_t (*rom_read)(arcade_i8048_state_t *state, uint16_t addr);
    uint8_t (*port_read)(arcade_i8048_state_t *state, uint8_t port);
    void (*port_write)(arcade_i8048_state_t *state, uint8_t port, uint8_t val);
    uint8_t (*xdm_read)(arcade_i8048_state_t *state, uint8_t addr);
    void (*xdm_write)(arcade_i8048_state_t *state, uint8_t addr, uint8_t data);
};

void arcade_i8048_reset(arcade_i8048_state_t *state);
void arcade_i8048_step(arcade_i8048_state_t *state);

#endif /* S31_ARCADE_I8048_H_ */
