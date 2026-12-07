#ifndef S31_A2600_H
#define S31_A2600_H
#include <stddef.h>
#include <stdint.h>
#include "s31/input.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct s31_a2600 s31_a2600_t;
s31_a2600_t *s31_a2600_create(void);
void s31_a2600_destroy(s31_a2600_t *a2600);
int s31_a2600_load_rom(s31_a2600_t *a2600, const uint8_t *data, size_t size);
void s31_a2600_set_input(s31_a2600_t *a2600, s31_buttons_t buttons);
void s31_a2600_run_frame(s31_a2600_t *a2600);
unsigned s31_a2600_frame_period_us(const s31_a2600_t *a2600);
int s31_a2600_load_sram(s31_a2600_t *a2600, const char *path);
int s31_a2600_save_sram(s31_a2600_t *a2600, const char *path);
#ifdef __cplusplus
}
#endif
#endif
