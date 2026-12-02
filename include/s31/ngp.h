#ifndef S31_NGP_H
#define S31_NGP_H
#include <stddef.h>
#include <stdint.h>
#include "s31/input.h"
#include "s31/game_catalog.h"

typedef struct s31_ngp s31_ngp_t;
s31_ngp_t *s31_ngp_create(void);
void s31_ngp_destroy(s31_ngp_t *core);
int s31_ngp_load_rom(s31_ngp_t *core, const uint8_t *data, size_t size, s31_game_platform_t platform);
void s31_ngp_set_input(s31_ngp_t *core, s31_buttons_t buttons);
void s31_ngp_run_frame(s31_ngp_t *core);
int s31_ngp_load_sram(s31_ngp_t *core, const char *path);
int s31_ngp_save_sram(s31_ngp_t *core, const char *path);
#endif
