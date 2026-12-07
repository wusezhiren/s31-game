#ifndef S31_GBA_H
#define S31_GBA_H

#include <stddef.h>
#include <stdint.h>
#include "s31/input.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct s31_gba s31_gba_t;

s31_gba_t *s31_gba_create(void);
int s31_gba_load_rom(s31_gba_t *gba, const uint8_t *data, size_t size);
int s31_gba_load_file(s31_gba_t *gba, const char *path);
int s31_gba_load_file_with_cache(s31_gba_t *gba, const char *path, size_t max_cache_bytes);
void s31_gba_set_input(s31_gba_t *gba, s31_buttons_t buttons);
void s31_gba_run_frame(s31_gba_t *gba);
int s31_gba_load_sram(s31_gba_t *gba, const char *path);
int s31_gba_save_sram(s31_gba_t *gba, const char *path);
void s31_gba_destroy(s31_gba_t *gba);

int s31_board_present_gba(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_audio_write_gba(const int16_t *samples, size_t bytes);

#ifdef __cplusplus
}
#endif

#endif
