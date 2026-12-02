#ifndef S31_CART_SRAM_H
#define S31_CART_SRAM_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int cart_sram_load(uint8_t *memory, uint8_t *snapshot, size_t size, const char *path)
{
    if (!path || !memory || !snapshot) return -1;
    FILE *file = fopen(path, "rb");
    if (!file) return -1;
    uint8_t *copy = (uint8_t *)malloc(size);
    int result = -1;
    if (copy && fread(copy, 1, size, file) == size && fgetc(file) == EOF) {
        memcpy(memory, copy, size);
        // 同步基线快照，避免加载后未修改时无谓重写 .sav。
        memcpy(snapshot, copy, size);
        result = 0;
    }
    free(copy);
    fclose(file);
    return result;
}

static int cart_sram_save(uint8_t *memory, uint8_t *snapshot, size_t size, const char *path)
{
    if (!path || !memory || !snapshot) return -1;
    if (!memcmp(memory, snapshot, size)) return 0;
    bool all_zero = true, all_ff = true;
    for (size_t index = 0; index < size; ++index) {
        all_zero &= memory[index] == 0;
        all_ff &= memory[index] == 255;
    }
    if (all_zero || all_ff) return 0;
    size_t length = strlen(path) + 5;
    char *temporary = (char *)malloc(length);
    if (!temporary) return -1;
    snprintf(temporary, length, "%s.tmp", path);
    FILE *file = fopen(temporary, "wb");
    int result = -1;
    if (file) {
        bool written = fwrite(memory, 1, size, file) == size;
        if (fclose(file) != 0) written = false;
        if (written && rename(temporary, path) == 0) {
            memcpy(snapshot, memory, size);
            result = 0;
        }
    }
    if (result) remove(temporary);
    free(temporary);
    return result;
}
#endif
