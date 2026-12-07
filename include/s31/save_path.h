#ifndef S31_SAVE_PATH_H
#define S31_SAVE_PATH_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 计算标准 IEEE CRC32（支持以已有 CRC 作为 seed 分段增量计算） */
uint32_t s31_crc32(uint32_t seed, const void *data, size_t length);

/* 根据平台与 ROM 文件名生成无碰撞存档路径，同时输出旧版按体积计算的兼容路径 */
int s31_save_build_paths(const char *save_dir, const char *rom_path,
                         uint32_t platform_id, size_t rom_size, uint32_t legacy_tag,
                         char *out_path, size_t out_cap,
                         char *legacy_path, size_t legacy_cap);

#ifdef __cplusplus
}
#endif

#endif
