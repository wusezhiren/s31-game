#ifndef S31_SNES_H
#define S31_SNES_H
#include <stddef.h>
#include <stdint.h>
#include "s31/input.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct s31_snes s31_snes_t;
s31_snes_t *s31_snes_create(void);
void s31_snes_destroy(s31_snes_t *snes);
int s31_snes_load_rom(s31_snes_t *snes, const uint8_t *data, size_t size);
void s31_snes_set_input(s31_snes_t *snes, s31_buttons_t buttons);
void s31_snes_run_frame(s31_snes_t *snes);
unsigned s31_snes_fps(const s31_snes_t *snes);
int s31_snes_load_sram(s31_snes_t *snes, const char *path);
int s31_snes_save_sram(s31_snes_t *snes, const char *path);
#ifdef __cplusplus
}
#endif
#endif
