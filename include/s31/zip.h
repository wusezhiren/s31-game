#ifndef S31_ZIP_H
#define S31_ZIP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char name[128];
    uint32_t crc32;
    uint32_t comp_size;
    uint32_t uncomp_size;
    uint32_t local_header_offset;
    uint16_t method;
} s31_zip_entry_t;

/* 扫描 ZIP 中央目录并列出普通文件条目（忽略目录项），out_count 返回实际条目总数 */
int s31_zip_list_file(const char *path, s31_zip_entry_t *entries,
                      size_t max_entries, size_t *out_count);

/* 按可选 CRC32（优先）或忽略大小写的文件名查找条目索引，未找到返回 -1 */
int s31_zip_find_entry(const s31_zip_entry_t *entries, size_t count,
                       const char *name, uint32_t crc32_optional);

/* 流式解压指定 ZIP 条目到 out_buf 并校验 CRC32（支持 STORE 与 DEFLATE） */
int s31_zip_extract_entry(const char *path, const s31_zip_entry_t *entry,
                          uint8_t *out_buf, size_t out_cap, size_t *out_size);

#ifdef __cplusplus
}
#endif

#endif
