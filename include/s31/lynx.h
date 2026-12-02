#ifndef S31_LYNX_H
#define S31_LYNX_H
#include <stddef.h>
#include <stdint.h>
#include "s31/input.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct s31_lynx s31_lynx_t;
s31_lynx_t *s31_lynx_create(void);
void s31_lynx_destroy(s31_lynx_t *lynx);
int s31_lynx_load_rom(s31_lynx_t *lynx, const uint8_t *data, size_t size);
void s31_lynx_set_input(s31_lynx_t *lynx, s31_buttons_t buttons);
void s31_lynx_run_frame(s31_lynx_t *lynx);
int s31_lynx_load_sram(s31_lynx_t *lynx, const char *path);
int s31_lynx_save_sram(s31_lynx_t *lynx, const char *path);
#ifdef __cplusplus
}
#endif
#endif
