#ifndef S31_WS_H
#define S31_WS_H
#include <stddef.h>
#include <stdint.h>
#include "s31/input.h"
#include "s31/game_catalog.h"

typedef struct s31_ws s31_ws_t;
s31_ws_t *s31_ws_create(void);
void s31_ws_destroy(s31_ws_t *core);
int s31_ws_load_rom(s31_ws_t *core, const uint8_t *data, size_t size, s31_game_platform_t platform);
void s31_ws_set_input(s31_ws_t *core, s31_buttons_t buttons);
void s31_ws_run_frame(s31_ws_t *core);
int s31_ws_load_sram(s31_ws_t *core, const char *path);
int s31_ws_save_sram(s31_ws_t *core, const char *path);
#endif
