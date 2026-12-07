#ifndef S31_ARCADE_H
#define S31_ARCADE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "s31/input.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct s31_arcade s31_arcade_t;

typedef enum {
    S31_ARCADE_NONE = 0,
    S31_ARCADE_PACMAN,
    S31_ARCADE_GALAGA,
    S31_ARCADE_DKONG,
    S31_ARCADE_FROGGER,
    S31_ARCADE_DIGDUG,
    S31_ARCADE_1942
} s31_arcade_machine_t;

/* 仅根据 ZIP 文件名判断是否属于支持的早期街机白名单 */
s31_arcade_machine_t s31_arcade_identify_zip_name(const char *path);

/* 快速探测 ZIP 中央目录是否包含对应机种所需完整 ROM 条目（不解压） */
bool s31_arcade_probe_zip(const char *path);

s31_arcade_t *s31_arcade_create(void);
int s31_arcade_load_zip(s31_arcade_t *arcade, const char *zip_path);
s31_arcade_machine_t s31_arcade_machine(const s31_arcade_t *arcade);
void s31_arcade_set_input(s31_arcade_t *arcade, s31_buttons_t buttons);
void s31_arcade_run_frame(s31_arcade_t *arcade);
int s31_arcade_load_sram(s31_arcade_t *arcade, const char *path);
int s31_arcade_save_sram(s31_arcade_t *arcade, const char *path);
void s31_arcade_destroy(s31_arcade_t *arcade);

int s31_board_present_arcade(const uint16_t *pixels, uint16_t width, uint16_t height);
int s31_board_audio_write_arcade(const int16_t *samples, size_t bytes);

#ifdef __cplusplus
}
#endif

#endif /* S31_ARCADE_H */
