#pragma once

#include "esp_err.h"
#include "s31/input.h"
#include "s31/video.h"
#include "s31/game_catalog.h"

typedef void (*s31_board_key_cb_t)(int key, bool down, void *context);

esp_err_t s31_board_init(s31_video_t *video);
esp_err_t s31_board_start_input(s31_board_key_cb_t callback, void *context);
void s31_board_set_touch_callback(void (*callback)(int32_t x, int32_t y, bool down, void *context), void *context);
esp_err_t s31_board_audio_write(const int16_t *samples, size_t bytes);
esp_err_t s31_board_set_volume(int volume);
esp_err_t s31_board_set_brightness(int brightness);
const char *s31_board_rom_root(void);
int s31_board_present_nes(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_present_gb(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_present_sms(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_present_md(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_audio_write_md(const int16_t *samples, size_t bytes);
int s31_board_present_pce(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_audio_write_pce(const int16_t *samples, size_t bytes);
void s31_board_show_catalog(const s31_game_catalog_t *catalog, size_t first, size_t selected, const char *status);
void s31_board_show_catalog_view(const s31_game_catalog_t *catalog,
                                 const uint16_t *indices, size_t filtered_count,
                                 size_t first, size_t selected,
                                 const s31_catalog_search_t *search, const char *status);
void s31_board_show_game(void);
void s31_board_show_pause(bool paused);
void s31_board_show_pause_ex(bool paused, bool arcade_mode);
int s31_board_present_scaled(const uint16_t *pixels, uint16_t width, uint16_t height,
                             uint16_t max_w, uint16_t max_h, bool allow_fractional);

int s31_board_present_ws(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_audio_write_ws(const int16_t *samples, size_t bytes);

int s31_board_present_ngp(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_audio_write_ngp(const int16_t *samples, size_t bytes);

int s31_board_present_lynx(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_audio_write_lynx(const int16_t *samples, size_t bytes);
int s31_board_present_snes(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_audio_write_snes(const int16_t *samples, size_t bytes);
int s31_board_present_a7800(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_audio_write_a7800(const int16_t *samples, size_t bytes);
int s31_board_present_a2600(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_audio_write_a2600(const int16_t *samples, size_t bytes);
int s31_board_present_vectrex(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_audio_write_vectrex(const int16_t *samples, size_t bytes);
int s31_board_present_gw(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_audio_write_gw(const int16_t *samples, size_t bytes);
int s31_board_present_gba(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_audio_write_gba(const int16_t *samples, size_t bytes);
int s31_board_present_arcade(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_audio_write_arcade(const int16_t *samples, size_t bytes);
int s31_board_present_cps1(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_audio_write_cps1(const int16_t *samples, size_t bytes);
