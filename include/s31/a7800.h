#ifndef S31_A7800_H
#define S31_A7800_H
#include <stddef.h>
#include <stdint.h>
#include "s31/input.h"
#include "s31/game_catalog.h"

typedef struct s31_a7800 s31_a7800_t;
s31_a7800_t *s31_a7800_create(void);
void s31_a7800_destroy(s31_a7800_t *core);
int s31_a7800_load_rom(s31_a7800_t *core, const uint8_t *data, size_t size);
void s31_a7800_set_input(s31_a7800_t *core, s31_buttons_t buttons);
void s31_a7800_run_frame(s31_a7800_t *core);
int s31_a7800_load_sram(s31_a7800_t *core, const char *path);
int s31_a7800_save_sram(s31_a7800_t *core, const char *path);
unsigned s31_a7800_frame_period_us(const s31_a7800_t *core);
#endif
