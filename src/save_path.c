#include "s31/save_path.h"

#include <stdio.h>
#include <string.h>

/* 使用 16 项半字节查表计算标准 IEEE 802.3 CRC32，仅占用 64 字节只读空间 */
uint32_t s31_crc32(uint32_t seed, const void *data, size_t length)
{
    static const uint32_t nibble_table[16] = {
        0x00000000u, 0x1db71064u, 0x3b6e20c8u, 0x26d930acu,
        0x76dc4190u, 0x6b6b51f4u, 0x4db26158u, 0x5005713cu,
        0xedb88320u, 0xf00f9344u, 0xd6d6a3e8u, 0xcb61b38cu,
        0x9b64c2b0u, 0x86d3d2d4u, 0xa00ae278u, 0xbdbdf21cu,
    };
    if (!data || !length) return seed;
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t crc = ~seed;
    for (size_t i = 0; i < length; ++i) {
        crc ^= bytes[i];
        crc = (crc >> 4) ^ nibble_table[crc & 0x0fu];
        crc = (crc >> 4) ^ nibble_table[crc & 0x0fu];
    }
    return ~crc;
}

static const char *extract_basename(const char *path)
{
    if (!path) return "";
    const char *slash = strrchr(path, '/');
    const char *backslash = strrchr(path, '\\');
    const char *sep = slash;
    if (backslash && (!sep || backslash > sep)) sep = backslash;
    return sep ? sep + 1 : path;
}

int s31_save_build_paths(const char *save_dir, const char *rom_path,
                         uint32_t platform_id, size_t rom_size, uint32_t legacy_tag,
                         char *out_path, size_t out_cap,
                         char *legacy_path, size_t legacy_cap)
{
    if (!save_dir || !rom_path || !out_path || out_cap == 0u) return -1;
    const char *name = extract_basename(rom_path);
    if (!name[0]) return -1;

    uint8_t tag_bytes[4] = {
        (uint8_t)(platform_id & 0xffu),
        (uint8_t)((platform_id >> 8) & 0xffu),
        (uint8_t)((platform_id >> 16) & 0xffu),
        (uint8_t)((platform_id >> 24) & 0xffu),
    };
    uint32_t crc = s31_crc32(0u, tag_bytes, sizeof(tag_bytes));
    crc = s31_crc32(crc, name, strlen(name));

    int n = snprintf(out_path, out_cap, "%s/p%02x_%08lx.sav",
                     save_dir, (unsigned)(platform_id & 0xffu), (unsigned long)crc);
    if (n < 0 || (size_t)n >= out_cap) return -1;

    if (legacy_path && legacy_cap > 0u) {
        int ln = snprintf(legacy_path, legacy_cap, "%s/%08lx.sav",
                          save_dir, (unsigned long)rom_size ^ (unsigned long)legacy_tag);
        if (ln < 0 || (size_t)ln >= legacy_cap) {
            legacy_path[0] = '\0';
        }
    }
    return 0;
}
