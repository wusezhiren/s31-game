#ifndef S31_ROM_CACHE_H
#define S31_ROM_CACHE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct s31_rom_cache s31_rom_cache_t;

/* 打开只读 ROM 页缓存：文件不大于 max_cache_bytes 时整片直驻内存，否则启用 2-路组相联页缓存 */
s31_rom_cache_t *s31_rom_cache_open(const char *path, size_t page_size, size_t max_cache_bytes);

/* 关闭页缓存并释放所有内存与文件句柄 */
void s31_rom_cache_close(s31_rom_cache_t *cache);

/* 返回 ROM 文件总字节数 */
size_t s31_rom_cache_size(const s31_rom_cache_t *cache);

/* 返回是否处于整片直驻模式 */
bool s31_rom_cache_is_resident(const s31_rom_cache_t *cache);

/* 从指定偏移读取最多 length 字节到 dst，返回实际读取字节数 */
size_t s31_rom_cache_read(s31_rom_cache_t *cache, size_t offset, void *dst, size_t length);

/* 获取覆盖 offset 所在页的只读内存指针，并通过 out_avail 返回从 offset 到本页末尾的有效字节数 */
const uint8_t *s31_rom_cache_get_page(s31_rom_cache_t *cache, size_t offset, size_t *out_avail);

/* 查询缓存命中与未命中次数 */
void s31_rom_cache_stats(const s31_rom_cache_t *cache, uint64_t *hits, uint64_t *misses);

#ifdef __cplusplus
}
#endif

#endif
