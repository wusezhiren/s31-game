#ifndef S31_GW_H
#define S31_GW_H
#include <stddef.h>
#include <stdint.h>
#include "s31/input.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct s31_gw s31_gw_t;
s31_gw_t *s31_gw_create(void);
void s31_gw_destroy(s31_gw_t *gw);
int s31_gw_load_rom(s31_gw_t *gw, const uint8_t *data, size_t size);
void s31_gw_set_input(s31_gw_t *gw, s31_buttons_t buttons);
void s31_gw_run_frame(s31_gw_t *gw);
unsigned s31_gw_frame_period_us(const s31_gw_t *gw);
int s31_gw_load_sram(s31_gw_t *gw, const char *path);
int s31_gw_save_sram(s31_gw_t *gw, const char *path);
#ifdef __cplusplus
}
#endif
#endif
