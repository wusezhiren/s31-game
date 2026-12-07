#include "s31/rom_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct s31_rom_cache {
    FILE *file;
    size_t file_size;
    uint8_t *resident;
    size_t page_size;
    unsigned page_shift;
    size_t num_sets;
    size_t set_mask;
    uint8_t *slots_data;
    size_t *page_idx;
    size_t *valid_bytes;
    uint8_t *lru_way;
    uint64_t hits;
    uint64_t misses;
};

static bool is_power_of_two(size_t value)
{
    return value != 0u && (value & (value - 1u)) == 0u;
}

static unsigned log2_pow2(size_t value)
{
    unsigned shift = 0u;
    while ((size_t)1u << shift < value) {
        ++shift;
    }
    return shift;
}

s31_rom_cache_t *s31_rom_cache_open(const char *path, size_t page_size, size_t max_cache_bytes)
{
    if (!path) return NULL;
    if (page_size == 0u) page_size = 16384u;
    if (page_size < 512u || !is_power_of_two(page_size)) return NULL;

    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    long len_l = ftell(file);
    if (len_l <= 0) {
        fclose(file);
        return NULL;
    }
    rewind(file);
    size_t file_size = (size_t)len_l;

    s31_rom_cache_t *cache = (s31_rom_cache_t *)calloc(1u, sizeof(*cache));
    if (!cache) {
        fclose(file);
        return NULL;
    }
    cache->file_size = file_size;
    cache->page_size = page_size;
    cache->page_shift = log2_pow2(page_size);

    /* 文件不大于预算时整片常驻内存，立即关闭文件句柄 */
    if (file_size <= max_cache_bytes) {
        cache->resident = (uint8_t *)malloc(file_size);
        if (cache->resident) {
            if (fread(cache->resident, 1u, file_size, file) == file_size) {
                fclose(file);
                return cache;
            }
            free(cache->resident);
            cache->resident = NULL;
        }
    }

    size_t max_slots = max_cache_bytes / page_size;
    if (max_slots < 4u) max_slots = 4u;
    /* 将槽数向下对齐到 2 的幂以支持 2-路组相联 O(1) 位掩码索引 */
    size_t num_slots = 4u;
    while (num_slots * 2u <= max_slots) {
        num_slots *= 2u;
    }
    size_t num_sets = num_slots / 2u;

    cache->file = file;
    cache->num_sets = num_sets;
    cache->set_mask = num_sets - 1u;
    cache->slots_data = (uint8_t *)malloc(num_slots * page_size);
    cache->page_idx = (size_t *)malloc(num_slots * sizeof(size_t));
    cache->valid_bytes = (size_t *)calloc(num_slots, sizeof(size_t));
    cache->lru_way = (uint8_t *)calloc(num_sets, sizeof(uint8_t));
    if (!cache->slots_data || !cache->page_idx || !cache->valid_bytes || !cache->lru_way) {
        s31_rom_cache_close(cache);
        return NULL;
    }
    for (size_t i = 0; i < num_slots; ++i) {
        cache->page_idx[i] = (size_t)-1;
    }
    return cache;
}

void s31_rom_cache_close(s31_rom_cache_t *cache)
{
    if (!cache) return;
    if (cache->file) fclose(cache->file);
    free(cache->resident);
    free(cache->slots_data);
    free(cache->page_idx);
    free(cache->valid_bytes);
    free(cache->lru_way);
    free(cache);
}

size_t s31_rom_cache_size(const s31_rom_cache_t *cache)
{
    return cache ? cache->file_size : 0u;
}

bool s31_rom_cache_is_resident(const s31_rom_cache_t *cache)
{
    return cache && cache->resident != NULL;
}

const uint8_t *s31_rom_cache_get_page(s31_rom_cache_t *cache, size_t offset, size_t *out_avail)
{
    if (!cache || offset >= cache->file_size) {
        if (out_avail) *out_avail = 0u;
        return NULL;
    }
    if (cache->resident) {
        cache->hits++;
        if (out_avail) *out_avail = cache->file_size - offset;
        return cache->resident + offset;
    }

    size_t pidx = offset >> cache->page_shift;
    size_t in_page = offset & (cache->page_size - 1u);
    size_t set = pidx & cache->set_mask;
    size_t base_slot = set * 2u;

    for (size_t way = 0; way < 2u; ++way) {
        size_t slot = base_slot + way;
        if (cache->page_idx[slot] == pidx) {
            cache->hits++;
            cache->lru_way[set] = (uint8_t)(way ^ 1u);
            if (in_page >= cache->valid_bytes[slot]) {
                if (out_avail) *out_avail = 0u;
                return NULL;
            }
            if (out_avail) *out_avail = cache->valid_bytes[slot] - in_page;
            return cache->slots_data + slot * cache->page_size + in_page;
        }
    }

    cache->misses++;
    size_t victim_way = cache->lru_way[set] & 1u;
    size_t victim_slot = base_slot + victim_way;
    size_t page_off = pidx << cache->page_shift;
    size_t expect = cache->file_size - page_off;
    if (expect > cache->page_size) expect = cache->page_size;

    uint8_t *dst = cache->slots_data + victim_slot * cache->page_size;
    if (fseek(cache->file, (long)page_off, SEEK_SET) != 0 ||
        fread(dst, 1u, expect, cache->file) != expect) {
        cache->page_idx[victim_slot] = (size_t)-1;
        cache->valid_bytes[victim_slot] = 0u;
        if (out_avail) *out_avail = 0u;
        return NULL;
    }
    cache->page_idx[victim_slot] = pidx;
    cache->valid_bytes[victim_slot] = expect;
    cache->lru_way[set] = (uint8_t)(victim_way ^ 1u);

    if (in_page >= expect) {
        if (out_avail) *out_avail = 0u;
        return NULL;
    }
    if (out_avail) *out_avail = expect - in_page;
    return dst + in_page;
}

size_t s31_rom_cache_read(s31_rom_cache_t *cache, size_t offset, void *dst, size_t length)
{
    if (!cache || !dst || length == 0u || offset >= cache->file_size) return 0u;
    size_t remain = cache->file_size - offset;
    if (length > remain) length = remain;

    uint8_t *out = (uint8_t *)dst;
    size_t copied = 0u;
    while (copied < length) {
        size_t avail = 0u;
        const uint8_t *ptr = s31_rom_cache_get_page(cache, offset + copied, &avail);
        if (!ptr || avail == 0u) break;
        size_t chunk = length - copied;
        if (chunk > avail) chunk = avail;
        memcpy(out + copied, ptr, chunk);
        copied += chunk;
    }
    return copied;
}

void s31_rom_cache_stats(const s31_rom_cache_t *cache, uint64_t *hits, uint64_t *misses)
{
    if (!cache) return;
    if (hits) *hits = cache->hits;
    if (misses) *misses = cache->misses;
}
