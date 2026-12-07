#ifndef S31_VECTREX_H
#define S31_VECTREX_H
#include <stddef.h>
#include <stdint.h>
#include "s31/input.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct s31_vectrex s31_vectrex_t;
s31_vectrex_t *s31_vectrex_create(void);
void s31_vectrex_destroy(s31_vectrex_t *vectrex);
int s31_vectrex_load_rom(s31_vectrex_t *vectrex, const uint8_t *data, size_t size);
void s31_vectrex_set_input(s31_vectrex_t *vectrex, s31_buttons_t buttons);
void s31_vectrex_run_frame(s31_vectrex_t *vectrex);
unsigned s31_vectrex_frame_period_us(const s31_vectrex_t *vectrex);
int s31_vectrex_load_sram(s31_vectrex_t *vectrex, const char *path);
int s31_vectrex_save_sram(s31_vectrex_t *vectrex, const char *path);
#ifdef __cplusplus
}
#endif
#endif
