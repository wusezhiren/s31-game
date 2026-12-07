#ifndef S31_ARCADE_INTERNAL_H
#define S31_ARCADE_INTERNAL_H

#include "s31/arcade.h"
#include <stddef.h>
#include <stdint.h>

#define S31_ARCADE_WIDTH 224u
#define S31_ARCADE_HEIGHT 288u
#define S31_ARCADE_RAM_SIZE (8192u + 1024u + 128u)

/* 运行期解压并预转换后的单机种街机 ROM 与调色板资产 */
typedef struct {
    s31_arcade_machine_t machine;

    /* CPU ROM 缓冲区与实际可用字节长度 */
    uint8_t *cpu_rom[3];
    size_t cpu_rom_len[3];

    /* 1942 CPU1 额外切换库（0..2）与 CPU2 专用 8048 程序（dkong） */
    uint8_t *bank_rom[3];
    size_t bank_rom_len[3];

    /* digdug 地形图（4096 B）与主背板/前景图块（8x8x2bpp，每字块 8 行 uint16_t） */
    uint8_t *playfield;
    uint16_t (*fg_tiles)[8];
    uint16_t fg_tile_count;
    uint16_t (*tiles)[8];
    uint16_t tile_count;

    /* 2bpp 精灵表：[4 种翻转][sprite_count][16 行 uint32_t] */
    uint32_t (*sprites_2bpp)[16];
    uint16_t sprite_2bpp_stride; /* 单翻转组内精灵数量 */
    uint16_t sprite_2bpp_count;

    /* 1942 专用的 4bpp 背景大砖与精灵 */
    uint32_t (*tiles_1942_bg)[32]; /* [4 种翻转][512][32] */
    uint32_t (*sprites_1942)[32];  /* [512][32] */

    /* 调色板与颜色映射表（统一使用本机小端 RGB565，不进行字节序交换） */
    uint16_t (*cmap_4)[4];         /* 通用 [n][4] 表 */
    uint16_t cmap_4_count;
    uint16_t (*cmap_sprite_4)[4];  /* galaga / digdug 独立精灵色表 [64][4] */
    uint16_t (*dkong_cmap)[256][4];        /* [4][256][4] */
    uint16_t (*dkong_cmap_sprite)[16][4];  /* [4][16][4] */
    uint16_t *digdug_direct_cmap;          /* [32] */
    uint16_t (*cmap_1942_bg)[32][8];       /* [16][32][8] */

    /* Namco WSG 波形表：[wave_count][32] */
    int8_t (*wavetable)[32];
    uint8_t wavetable_count;
} s31_arcade_romset_t;

int s31_arcade_load_romset(const char *zip_path, s31_arcade_machine_t machine,
                           s31_arcade_romset_t *out);
void s31_arcade_free_romset(s31_arcade_romset_t *romset);

#endif /* S31_ARCADE_INTERNAL_H */
