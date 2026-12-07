#ifndef S31_CPS1_H
#define S31_CPS1_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "s31/input.h"

#ifdef __cplusplus
extern "C" {
#endif

#define S31_CPS1_WIDTH 384u
#define S31_CPS1_HEIGHT 224u
#define S31_CPS1_V_WIDTH 224u
#define S31_CPS1_V_HEIGHT 384u
#define S31_CPS1_AUDIO_RATE 48000u
#define S31_CPS1_AUDIO_FRAMES 800u
#define S31_CPS1_PARTS_COUNT 6u

typedef struct s31_cps1 s31_cps1_t;

typedef struct {
    int (*present_frame)(const uint16_t *rgb565, uint16_t width, uint16_t height, void *ctx);
    int (*write_audio)(const int16_t *pcm_stereo, size_t bytes, void *ctx);
    void *ctx;
} s31_cps1_callbacks_t;

/* 基于单 ZIP 中央目录与同目录补齐快速探测是否为支持的 CPS1 街机套件 */
bool s31_cps1_probe_zip(const char *zip_path, int *out_set, int *out_variant);

s31_cps1_t *s31_cps1_create(const s31_cps1_callbacks_t *callbacks);
void s31_cps1_destroy(s31_cps1_t *cps1);

/* 从 ZIP 路径加载（支持 merged / non-merged / split 与 qsound.zip 补齐） */
int s31_cps1_load_zip(s31_cps1_t *cps1, const char *zip_path);

/* 直接从内存分片加载（供无版权合成镜像单元测试使用） */
int s31_cps1_load_parts(s31_cps1_t *cps1, int set, int variant,
                        const uint8_t *const parts[S31_CPS1_PARTS_COUNT],
                        const uint32_t part_sizes[S31_CPS1_PARTS_COUNT]);

void s31_cps1_reset(s31_cps1_t *cps1);
void s31_cps1_set_buttons(s31_cps1_t *cps1, s31_buttons_t s31_buttons);
int s31_cps1_step_frame(s31_cps1_t *cps1);

/* 93C46 EEPROM (128B) 或 M48T35 NVRAM (32KB) 掉电存档读写接口 */
int s31_cps1_load_backup(s31_cps1_t *cps1, const uint8_t *data, size_t size);
size_t s31_cps1_save_backup(const s31_cps1_t *cps1, uint8_t *data, size_t capacity);
bool s31_cps1_backup_dirty(s31_cps1_t *cps1);
size_t s31_cps1_backup_size(const s31_cps1_t *cps1);

void s31_cps1_video_dimensions(const s31_cps1_t *cps1, uint16_t *width, uint16_t *height);
bool s31_cps1_is_vertical(const s31_cps1_t *cps1);
const char *s31_cps1_set_name(const s31_cps1_t *cps1);

/* 共用 stdio + dirent 的 cps_io_t 构造助手（供探测与加载模块共享） */
void s31_cps1_init_stdio_io(void *io_out);

#ifdef __cplusplus
}
#endif

#endif /* S31_CPS1_H */
