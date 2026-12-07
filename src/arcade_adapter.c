/*
 * 早期街机六合一适配器（Pac-Man / Galaga / Donkey Kong / Frogger / Dig Dug / 1942）
 * CPU 核心：superzazu/z80 (MIT) + i8048 (GPLv3)
 * 硬件驱动与渲染逻辑源自 harbaum/galagino (GPLv3)，重构为全堆分配可重入结构、本机小端 RGB565 与 48 kHz 立体声。
 */

#include "arcade_internal.h"
#include "i8048.h"
#include "z80.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define ARCADE_INST_PER_FRAME (300000 / 60 / 4)
#define ARCADE_AUDIO_24K_SAMPLES 400u
#define ARCADE_AUDIO_48K_FRAMES 800u
#define ARCADE_MAX_ACTIVE_SPRITES 124u
#define DKONG_AUDIO_QUEUE_LEN 16u
#define DKONG_AUDIO_QUEUE_MASK (DKONG_AUDIO_QUEUE_LEN - 1u)

enum {
    ARCADE_BTN_LEFT = 1u << 0,
    ARCADE_BTN_RIGHT = 1u << 1,
    ARCADE_BTN_UP = 1u << 2,
    ARCADE_BTN_DOWN = 1u << 3,
    ARCADE_BTN_FIRE = 1u << 4,
    ARCADE_BTN_START = 1u << 5,
    ARCADE_BTN_COIN = 1u << 6,
    ARCADE_BTN_B2 = 1u << 7
};

/* 默认 DIP 设置与 Galagino 保持一致 */
#define PACMAN_DIP_CFG 0xc9u
#define GALAGA_DIPA_CFG 0x16u
#define GALAGA_DIPB_CFG 0x00u
#define DKONG_DIP_CFG 0x80u
#define FROGGER_DIP1_CFG 0x00u
#define FROGGER_DIP2_CFG 0x00u
#define DIGDUG_DIPA_CFG 0x66u
#define DIGDUG_DIPB_CFG 0xc9u
#define M1942_DIPA_CFG 0x88u
#define M1942_DIPB_CFG 0x00u

typedef struct {
    int16_t x;
    int16_t y;
    uint16_t code;
    uint8_t color;
    uint8_t flags;
} arcade_sprite_t;

typedef struct {
    uint8_t x;
    uint8_t y;
    uint16_t col;
} arcade_star_t;

/* 28x36 街机竖屏地址查找表（来自 tileaddr.h） */
static const uint16_t arcade_tileaddr[36][28] = {
    {989,988,987,986,985,984,983,982,981,980,979,978,977,976,975,974,973,972,971,970,969,968,967,966,965,964,963,962},
    {1021,1020,1019,1018,1017,1016,1015,1014,1013,1012,1011,1010,1009,1008,1007,1006,1005,1004,1003,1002,1001,1000,999,998,997,996,995,994},
    {928,896,864,832,800,768,736,704,672,640,608,576,544,512,480,448,416,384,352,320,288,256,224,192,160,128,96,64},
    {929,897,865,833,801,769,737,705,673,641,609,577,545,513,481,449,417,385,353,321,289,257,225,193,161,129,97,65},
    {930,898,866,834,802,770,738,706,674,642,610,578,546,514,482,450,418,386,354,322,290,258,226,194,162,130,98,66},
    {931,899,867,835,803,771,739,707,675,643,611,579,547,515,483,451,419,387,355,323,291,259,227,195,163,131,99,67},
    {932,900,868,836,804,772,740,708,676,644,612,580,548,516,484,452,420,388,356,324,292,260,228,196,164,132,100,68},
    {933,901,869,837,805,773,741,709,677,645,613,581,549,517,485,453,421,389,357,325,293,261,229,197,165,133,101,69},
    {934,902,870,838,806,774,742,710,678,646,614,582,550,518,486,454,422,390,358,326,294,262,230,198,166,134,102,70},
    {935,903,871,839,807,775,743,711,679,647,615,583,551,519,487,455,423,391,359,327,295,263,231,199,167,135,103,71},
    {936,904,872,840,808,776,744,712,680,648,616,584,552,520,488,456,424,392,360,328,296,264,232,200,168,136,104,72},
    {937,905,873,841,809,777,745,713,681,649,617,585,553,521,489,457,425,393,361,329,297,265,233,201,169,137,105,73},
    {938,906,874,842,810,778,746,714,682,650,618,586,554,522,490,458,426,394,362,330,298,266,234,202,170,138,106,74},
    {939,907,875,843,811,779,747,715,683,651,619,587,555,523,491,459,427,395,363,331,299,267,235,203,171,139,107,75},
    {940,908,876,844,812,780,748,716,684,652,620,588,556,524,492,460,428,396,364,332,300,268,236,204,172,140,108,76},
    {941,909,877,845,813,781,749,717,685,653,621,589,557,525,493,461,429,397,365,333,301,269,237,205,173,141,109,77},
    {942,910,878,846,814,782,750,718,686,654,622,590,558,526,494,462,430,398,366,334,302,270,238,206,174,142,110,78},
    {943,911,879,847,815,783,751,719,687,655,623,591,559,527,495,463,431,399,367,335,303,271,239,207,175,143,111,79},
    {944,912,880,848,816,784,752,720,688,656,624,592,560,528,496,464,432,400,368,336,304,272,240,208,176,144,112,80},
    {945,913,881,849,817,785,753,721,689,657,625,593,561,529,497,465,433,401,369,337,305,273,241,209,177,145,113,81},
    {946,914,882,850,818,786,754,722,690,658,626,594,562,530,498,466,434,402,370,338,306,274,242,210,178,146,114,82},
    {947,915,883,851,819,787,755,723,691,659,627,595,563,531,499,467,435,403,371,339,307,275,243,211,179,147,115,83},
    {948,916,884,852,820,788,756,724,692,660,628,596,564,532,500,468,436,404,372,340,308,276,244,212,180,148,116,84},
    {949,917,885,853,821,789,757,725,693,661,629,597,565,533,501,469,437,405,373,341,309,277,245,213,181,149,117,85},
    {950,918,886,854,822,790,758,726,694,662,630,598,566,534,502,470,438,406,374,342,310,278,246,214,182,150,118,86},
    {951,919,887,855,823,791,759,727,695,663,631,599,567,535,503,471,439,407,375,343,311,279,247,215,183,151,119,87},
    {952,920,888,856,824,792,760,728,696,664,632,600,568,536,504,472,440,408,376,344,312,280,248,216,184,152,120,88},
    {953,921,889,857,825,793,761,729,697,665,633,601,569,537,505,473,441,409,377,345,313,281,249,217,185,153,121,89},
    {954,922,890,858,826,794,762,730,698,666,634,602,570,538,506,474,442,410,378,346,314,282,250,218,186,154,122,90},
    {955,923,891,859,827,795,763,731,699,667,635,603,571,539,507,475,443,411,379,347,315,283,251,219,187,155,123,91},
    {956,924,892,860,828,796,764,732,700,668,636,604,572,540,508,476,444,412,380,348,316,284,252,220,188,156,124,92},
    {957,925,893,861,829,797,765,733,701,669,637,605,573,541,509,477,445,413,381,349,317,285,253,221,189,157,125,93},
    {958,926,894,862,830,798,766,734,702,670,638,606,574,542,510,478,446,414,382,350,318,286,254,222,190,158,126,94},
    {959,927,895,863,831,799,767,735,703,671,639,607,575,543,511,479,447,415,383,351,319,287,255,223,191,159,127,95},
    {29,28,27,26,25,24,23,22,21,20,19,18,17,16,15,14,13,12,11,10,9,8,7,6,5,4,3,2},
    {61,60,59,58,57,56,55,54,53,52,51,50,49,48,47,46,45,44,43,42,41,40,39,38,37,36,35,34}
};

/* Galaga 星空种子表（已转换为本机小端 RGB565） */
static const arcade_star_t arcade_galaga_stars[4][63] = {
    {
        {0x85,0x06,0x52bf},{0x8f,0x08,0x001f},{0xe5,0x1b,0xfaa0},{0x22,0x1c,0x501f},
        {0xe5,0x25,0x57ea},{0x15,0x26,0x5554},{0x80,0x2d,0xfd5f},{0x97,0x2e,0x07ea},
        {0xba,0x3b,0x52a0},{0x36,0x3d,0xa2bf},{0x57,0x44,0x5540},{0xcf,0x44,0x57ff},
        {0x61,0x4e,0xfab4},{0x87,0x64,0xa54a},{0xd6,0x64,0xfaaa},{0x0b,0x6c,0x07ff},
        {0x06,0x6d,0x02b4},{0x18,0x6e,0xa55f},{0xa9,0x79,0xf814},{0x8a,0x7b,0x500a},
        {0xd6,0x80,0x07e0},{0x67,0x82,0xffff},{0x39,0x83,0x055f},{0x72,0x83,0x02aa},
        {0xec,0x84,0xa2aa},{0x8e,0x85,0x000a},{0x20,0x88,0x52b4},{0x95,0x8a,0xffe0},
        {0x0e,0x8d,0x0000},{0x06,0x91,0xa7f4},{0x07,0x94,0x57e0},{0xae,0x97,0xfd40},
        {0x00,0x98,0x57f4},{0x86,0x9b,0x5000},{0x58,0xa1,0x02bf},{0xfe,0xa1,0xa7ff},
        {0xa2,0xa8,0xffea},{0x41,0xaa,0xa540},{0x3f,0xac,0xa01f},{0xde,0xac,0xf800},
        {0xd4,0xb9,0xa2b4},{0x6d,0xbb,0xfd4a},{0x62,0xbd,0x555f},{0xc9,0xbe,0x054a},
        {0x6c,0xc1,0x02a0},{0x59,0xc3,0x5014},{0x60,0xcc,0xa7e0},{0x91,0xcc,0xa00a},
        {0x3f,0xcf,0xa2a0},{0xf7,0xcf,0xa014},{0x44,0xd0,0xf81f},{0x34,0xd2,0x0540},
        {0xd3,0xd9,0x0014},{0x71,0xdd,0xfabf},{0x73,0xe1,0x07f4},{0xb9,0xe3,0xfff4},
        {0xa9,0xe4,0xf80a},{0xd3,0xe7,0x554a},{0x37,0xed,0xa000},{0xbd,0xf4,0x52aa},
        {0x0f,0xf6,0x0554},{0x4f,0xf7,0xfd54},{0xfb,0xff,0xa554}
    },
    {
        {0xfe,0x04,0x57ff},{0xc4,0x06,0x000a},{0x1e,0x07,0x57f4},{0x83,0x0b,0xffea},
        {0x2e,0x0d,0x07ff},{0x1f,0x0e,0x0000},{0xd8,0x0e,0x07f4},{0x03,0x0f,0xfaaa},
        {0x95,0x11,0xffff},{0x6a,0x17,0x52bf},{0xcc,0x17,0xa000},{0x00,0x18,0xa01f},
        {0x92,0x1d,0xa2bf},{0xe3,0x21,0x02a0},{0x2f,0x2d,0xfabf},{0xf0,0x2f,0x07e0},
        {0x9b,0x3e,0xa2a0},{0xa4,0x4c,0xfaa0},{0xea,0x4d,0xf80a},{0x84,0x4e,0x5014},
        {0x33,0x52,0xffe0},{0x70,0x53,0xa7e0},{0x06,0x59,0x0540},{0x81,0x60,0x0554},
        {0x37,0x61,0x5554},{0x8f,0x67,0xfff4},{0x1b,0x6a,0x57ea},{0xbf,0x7c,0xa00a},
        {0x51,0x7f,0x501f},{0x61,0x86,0x52b4},{0x6a,0x8f,0x57e0},{0x6a,0x91,0x554a},
        {0x90,0x92,0x52a0},{0x3b,0x96,0x02b4},{0x8c,0x97,0xa540},{0x06,0x99,0xf800},
        {0x38,0x99,0x055f},{0xa8,0x99,0x054a},{0x76,0xa6,0x0014},{0xad,0xa6,0x07ea},
        {0xec,0xa6,0xa7ea},{0x86,0xac,0x52aa},{0x78,0xaf,0xa7ff},{0x7b,0xb3,0x5540},
        {0x27,0xb8,0x555f},{0x88,0xc2,0xf814},{0x44,0xc3,0xa55f},{0xcf,0xc5,0x02bf},
        {0x35,0xc9,0x001f},{0x6e,0xd1,0xfd5f},{0xd6,0xd7,0xa2aa},{0x3a,0xd9,0xfd54},
        {0xab,0xe0,0x500a},{0xe0,0xe2,0xfd4a},{0x6f,0xe6,0xfd40},{0xb8,0xe8,0x02aa},
        {0xd9,0xe8,0xa54a},{0xf9,0xe8,0xa014},{0x04,0xf1,0xa7f4},{0x49,0xf8,0xa2b4},
        {0x10,0xf9,0x5000},{0x39,0xfb,0xf81f},{0x28,0xfc,0xfab4}
    },
    {
        {0xfa,0x06,0x554a},{0xe4,0x07,0x57f4},{0x72,0x0a,0xf800},{0x84,0x1b,0x0000},
        {0xba,0x1d,0x5554},{0xe3,0x22,0x02a0},{0xd1,0x26,0xa554},{0x89,0x32,0x001f},
        {0x5b,0x36,0xfab4},{0x84,0x3a,0xa2bf},{0x53,0x3f,0x57e0},{0x08,0x40,0x57ea},
        {0x55,0x40,0xa54a},{0xaa,0x41,0x501f},{0xfb,0x41,0xfd54},{0xbc,0x46,0xa2aa},
        {0x93,0x52,0x555f},{0xb9,0x57,0x000a},{0x54,0x59,0x0554},{0xe6,0x5a,0x5000},
        {0xa7,0x5d,0xfd4a},{0x2d,0x5e,0x52bf},{0x14,0x62,0x5014},{0x69,0x6d,0xffea},
        {0xce,0x6f,0xfd40},{0xdf,0x75,0xfff4},{0xcb,0x77,0xa00a},{0x4e,0x7c,0xf814},
        {0x4a,0x84,0xffe0},{0x12,0x86,0x52b4},{0x68,0x8c,0xa01f},{0x03,0x95,0x0014},
        {0x0a,0x9c,0xfaaa},{0x5b,0xa3,0x0540},{0x5f,0xa4,0xa7ff},{0x72,0xa4,0xa7f4},
        {0xcc,0xa6,0xa2a0},{0x8a,0xab,0x07e0},{0xe0,0xad,0xa2b4},{0xf3,0xaf,0xa540},
        {0x75,0xb4,0xf80a},{0x68,0xb7,0x500a},{0x6d,0xc2,0x07f4},{0x76,0xc3,0x02aa},
        {0xcf,0xc4,0xa7ea},{0x04,0xc5,0x07ea},{0x13,0xc6,0xffff},{0xb9,0xc7,0x07ff},
        {0x05,0xd7,0x02bf},{0x95,0xd7,0xa55f},{0xfc,0xd8,0xa000},{0xe7,0xdc,0x5540},
        {0x1d,0xe1,0x52a0},{0x05,0xe6,0xf81f},{0x1c,0xe9,0xfd5f},{0xa2,0xed,0xfabf},
        {0x28,0xee,0xfaa0},{0xdd,0xef,0x054a},{0x6d,0xf0,0x055f},{0xa1,0xf2,0xa7e0},
        {0x74,0xf7,0x57ff},{0x69,0xf9,0xa014},{0x3f,0xff,0x02b4}
    },
    {
        {0x71,0x10,0x02bf},{0xaf,0x11,0xf814},{0xa0,0x14,0xa2b4},{0x02,0x17,0xa000},
        {0x4b,0x19,0x501f},{0x93,0x1c,0xa7e0},{0x1b,0x1e,0x52b4},{0x32,0x20,0xa7f4},
        {0xee,0x20,0xa55f},{0x79,0x22,0xfff4},{0x6c,0x23,0xfaaa},{0xbc,0x25,0x500a},
        {0x41,0x29,0x001f},{0x1c,0x2e,0xa01f},{0xb9,0x31,0x5000},{0x83,0x32,0x52a0},
        {0x95,0x3a,0xa00a},{0x0d,0x3f,0xfaa0},{0x20,0x41,0xf81f},{0x92,0x45,0x07f4},
        {0xd4,0x47,0x0540},{0xa1,0x4b,0x57f4},{0xd2,0x4b,0xfd5f},{0xd6,0x52,0x02b4},
        {0x9a,0x5f,0x07ea},{0x16,0x60,0x57ff},{0x1a,0x63,0xffea},{0xcd,0x66,0x0554},
        {0xff,0x67,0x000a},{0x35,0x69,0x0014},{0x8f,0x6c,0x02a0},{0xca,0x6c,0xa554},
        {0x5a,0x74,0x5540},{0x60,0x78,0x055f},{0x72,0x79,0xa7ea},{0x37,0x7f,0x5554},
        {0x12,0x80,0x02aa},{0x29,0x82,0xfd54},{0x84,0x98,0xa2bf},{0x32,0x99,0xfabf},
        {0xbb,0xa0,0x554a},{0x3e,0xa3,0xa7ff},{0x4a,0xa6,0xa54a},{0x29,0xa7,0x5014},
        {0x9d,0xb7,0xa014},{0x6c,0xb9,0x52aa},{0x0c,0xc0,0xa540},{0xc2,0xc3,0xffe0},
        {0x2f,0xc9,0x57e0},{0xd2,0xce,0xa2aa},{0xf3,0xce,0xfd40},{0x75,0xcf,0xfab4},
        {0x1a,0xd5,0x52bf},{0x26,0xd6,0x555f},{0x80,0xda,0x07ff},{0xa9,0xdd,0x0000},
        {0xbc,0xeb,0xf800},{0x32,0xef,0xfd4a},{0x67,0xf0,0xffff},{0xef,0xf1,0x054a},
        {0xa8,0xf3,0x07e0},{0xde,0xf9,0x57ea},{0x2c,0xfa,0xf80a}
    }
};

struct s31_arcade {
    s31_arcade_romset_t rom;
    uint8_t *ram;
    uint16_t *frame;
    int16_t *audio;

    arcade_z80 cpu[3];
    arcade_i8048_state_t cpu_8048;

    uint8_t current_cpu;
    uint8_t input_mask;
    bool loaded;
    bool game_started;

    uint8_t irq_enable[3];
    uint8_t irq_ptr;
    uint8_t sub_cpu_reset;

    /* 音视频寄存器与精灵准备列表 */
    uint8_t soundregs[32];
    arcade_sprite_t sprites[ARCADE_MAX_ACTIVE_SPRITES];
    uint8_t active_sprites;

    /* Galaga 06xx / 51xx / 星空控制 */
    uint8_t credit;
    uint8_t credit_mode;
    int namco_cnt;
    int namco_busy;
    uint8_t cs_ctrl;
    int nmi_cnt;
    int coincred_mode;
    uint8_t starcontrol;
    uint8_t stars_scroll_y;
    uint8_t galaga_prev_mask;
    uint8_t galaga_cached_mask;
    uint8_t galaga_fire_latched;

    /* Donkey Kong 声音队列与色表切换 */
    uint8_t colortable_select;
    uint8_t dkong_sfx_index;
    int8_t dkong_audio_assembly[64];
    int dkong_bptr;
    int8_t dkong_audio_queue[DKONG_AUDIO_QUEUE_LEN][64];
    uint8_t dkong_rptr;
    uint8_t dkong_wptr;
    uint8_t dkong_prev_trig[3];

    /* Frogger 次 CPU 与 AY 接口 */
    uint8_t frogger_snd_irq_state;
    uint8_t frogger_snd_command;
    uint8_t frogger_snd_ay_port;
    uint32_t frogger_snd_icnt;

    /* Dig Dug 06xx / 51xx / 视口控制 */
    uint8_t namco_command;
    uint8_t namco_mode;
    uint8_t namco_nmi_counter;
    uint8_t namco_credit;
    uint8_t digdug_video_latch;
    uint8_t digdug_key_hist[3];

    /* 1942 银行 / 卷轴 / 音效锁存 */
    uint8_t m1942_bank;
    uint8_t m1942_palette;
    uint16_t m1942_scroll;
    uint8_t m1942_sound_latch;
    uint8_t m1942_ay_addr[2];
    uint8_t m1942_last_coin;

    /* Namco WSG 波形合成器状态（24 kHz） */
    uint32_t wsg_cnt[3];
    uint32_t wsg_freq[3];
    const int8_t *wsg_wave[3];
    uint8_t wsg_vol[3];

    /* AY-3-8910 双芯片状态（24 kHz） */
    uint16_t ay_period[2][4];
    uint8_t ay_volume[2][3];
    uint8_t ay_enable[2][3];
    int16_t ay_cnt[2][4];
    int8_t ay_toggle[2][3];
    uint32_t ay_noise_rng[2];

    /* 程序化离散音效发生器（替代原仓受版权约束的离散采样头文件） */
    uint32_t sfx_rng;
    int32_t sfx_lp;
    uint32_t boom_rem;
    uint32_t boom_phase;
    uint16_t dk_walk_rem;
    uint16_t dk_jump_rem;
    uint32_t dk_jump_phase;
    uint16_t dk_stomp_rem;
    uint32_t dk_stomp_phase;

    /* 24 kHz 单声道中间缓冲 -> 48 kHz 立体声上采样 */
    int16_t mono_24k[ARCADE_AUDIO_24K_SAMPLES];
    int16_t prev_mono_24k;
    int16_t dk_last_dac;
};

static uint8_t z80_rd_cb(void *userdata, uint16_t addr);
static void z80_wr_cb(void *userdata, uint16_t addr, uint8_t val);
static uint8_t z80_in_cb(arcade_z80 *z, uint8_t port);
static void z80_out_cb(arcade_z80 *z, uint8_t port, uint8_t val);
static uint8_t i8048_rom_rd(arcade_i8048_state_t *st, uint16_t addr);
static uint8_t i8048_port_rd(arcade_i8048_state_t *st, uint8_t port);
static void i8048_port_wr(arcade_i8048_state_t *st, uint8_t port, uint8_t val);
static uint8_t i8048_xdm_rd(arcade_i8048_state_t *st, uint8_t addr);
static void i8048_xdm_wr(arcade_i8048_state_t *st, uint8_t addr, uint8_t data);

static void reset_z80_slot(s31_arcade_t *a, size_t idx)
{
    arcade_z80 *z = &a->cpu[idx];
    arcade_z80_init(z);
    z->userdata = a;
    z->read_byte = z80_rd_cb;
    z->write_byte = z80_wr_cb;
    z->port_in = z80_in_cb;
    z->port_out = z80_out_cb;
}

static void reset_machine_state(s31_arcade_t *a)
{
    s31_arcade_machine_t m = a->rom.machine;
    memset(a->ram, 0, S31_ARCADE_RAM_SIZE);
    memset(a->irq_enable, 0, sizeof(a->irq_enable));
    memset(a->soundregs, 0, sizeof(a->soundregs));
    a->irq_ptr = 0u;
    a->game_started = false;
    a->current_cpu = 0u;
    a->sub_cpu_reset = (m == S31_ARCADE_PACMAN || m == S31_ARCADE_DKONG || m == S31_ARCADE_FROGGER) ? 0u : 1u;

    a->credit = 0u;
    a->credit_mode = 0u;
    a->namco_cnt = 0;
    a->namco_busy = 0;
    a->cs_ctrl = 0u;
    a->nmi_cnt = 0;
    a->coincred_mode = 0;
    a->starcontrol = 0u;
    a->stars_scroll_y = 0u;
    a->galaga_prev_mask = 0u;
    a->galaga_cached_mask = 0u;
    a->galaga_fire_latched = 0u;

    a->colortable_select = 0u;
    a->dkong_sfx_index = 0u;
    memset(a->dkong_audio_assembly, 0, sizeof(a->dkong_audio_assembly));
    a->dkong_bptr = 0;
    a->dkong_rptr = 0u;
    a->dkong_wptr = 0u;
    memset(a->dkong_prev_trig, 0, sizeof(a->dkong_prev_trig));

    a->frogger_snd_irq_state = 0u;
    a->frogger_snd_command = 0u;
    a->frogger_snd_ay_port = 0u;
    a->frogger_snd_icnt = 0u;

    a->namco_command = 0u;
    a->namco_mode = 0u;
    a->namco_nmi_counter = 0u;
    a->namco_credit = 0u;
    a->digdug_video_latch = 0u;
    memset(a->digdug_key_hist, 0, sizeof(a->digdug_key_hist));

    a->m1942_bank = 0u;
    a->m1942_palette = 0u;
    a->m1942_scroll = 0u;
    a->m1942_sound_latch = 0u;
    memset(a->m1942_ay_addr, 0, sizeof(a->m1942_ay_addr));
    a->m1942_last_coin = 0u;

    memset(a->wsg_cnt, 0, sizeof(a->wsg_cnt));
    memset(a->wsg_freq, 0, sizeof(a->wsg_freq));
    memset(a->wsg_wave, 0, sizeof(a->wsg_wave));
    memset(a->wsg_vol, 0, sizeof(a->wsg_vol));

    memset(a->ay_period, 0, sizeof(a->ay_period));
    memset(a->ay_volume, 0, sizeof(a->ay_volume));
    memset(a->ay_enable, 0, sizeof(a->ay_enable));
    memset(a->ay_cnt, 0, sizeof(a->ay_cnt));
    for (int chip = 0; chip < 2; ++chip) {
        a->ay_toggle[chip][0] = 1;
        a->ay_toggle[chip][1] = 1;
        a->ay_toggle[chip][2] = 1;
        a->ay_noise_rng[chip] = 1u;
    }

    a->sfx_rng = 0x12345678u;
    a->sfx_lp = 0;
    a->boom_rem = 0u;
    a->boom_phase = 0u;
    a->dk_walk_rem = 0u;
    a->dk_jump_rem = 0u;
    a->dk_jump_phase = 0u;
    a->dk_stomp_rem = 0u;
    a->dk_stomp_phase = 0u;
    a->prev_mono_24k = 0;
    a->dk_last_dac = 0;

    for (size_t i = 0; i < 3u; ++i) {
        reset_z80_slot(a, i);
    }
    a->cpu_8048.userdata = a;
    a->cpu_8048.rom_read = i8048_rom_rd;
    a->cpu_8048.port_read = i8048_port_rd;
    a->cpu_8048.port_write = i8048_port_wr;
    a->cpu_8048.xdm_read = i8048_xdm_rd;
    a->cpu_8048.xdm_write = i8048_xdm_wr;
    arcade_i8048_reset(&a->cpu_8048);
}

/* ==================== Z80 / I8048 内存与 IO 映射 ==================== */

static uint8_t pacman_rd(s31_arcade_t *a, uint16_t addr)
{
    addr &= 0x7fffu;
    if (addr < a->rom.cpu_rom_len[0]) return a->rom.cpu_rom[0][addr];
    if ((addr & 0xf000u) == 0x4000u) return a->ram[addr - 0x4000u];
    if ((addr & 0xf000u) == 0x5000u) {
        uint8_t keys = a->input_mask;
        if (addr == 0x5080u) return PACMAN_DIP_CFG;
        if (addr == 0x5000u) {
            uint8_t r = 0xffu;
            if (keys & ARCADE_BTN_UP) r &= ~0x01u;
            if (keys & ARCADE_BTN_LEFT) r &= ~0x02u;
            if (keys & ARCADE_BTN_RIGHT) r &= ~0x04u;
            if (keys & ARCADE_BTN_DOWN) r &= ~0x08u;
            if (keys & ARCADE_BTN_COIN) r &= ~0x20u;
            return r;
        }
        if (addr == 0x5040u) {
            uint8_t r = 0xffu;
            if (keys & ARCADE_BTN_START) r &= ~0x20u;
            return r;
        }
    }
    return 0xffu;
}

static void pacman_wr(s31_arcade_t *a, uint16_t addr, uint8_t val)
{
    addr &= 0x7fffu;
    if ((addr & 0xf000u) == 0x4000u) {
        if (addr == 0x4000u + 985u && val == 85u) a->game_started = true;
        a->ram[addr - 0x4000u] = val;
        return;
    }
    if ((addr & 0xff00u) == 0x5000u) {
        if ((addr & 0xfff0u) == 0x5060u) a->ram[addr - 0x4000u] = val;
        if (addr == 0x5000u) a->irq_enable[0] = val & 1u;
        if ((addr & 0xffe0u) == 0x5040u) a->soundregs[addr - 0x5040u] = val & 0x0fu;
    }
}

static uint8_t galaga_rd(s31_arcade_t *a, uint16_t addr)
{
    uint8_t idx = a->current_cpu;
    if (idx < 3u && addr < a->rom.cpu_rom_len[idx]) {
        return a->rom.cpu_rom[idx][addr];
    }
    if ((addr & 0xe000u) == 0x8000u) return a->ram[addr - 0x8000u];
    if ((addr & 0xfff8u) == 0x6800u) {
        uint8_t da = (GALAGA_DIPA_CFG & (0x80u >> (addr & 7u))) ? 0u : 1u;
        uint8_t db = (GALAGA_DIPB_CFG & (0x80u >> (addr & 7u))) ? 0u : 2u;
        return (uint8_t)(da + db);
    }
    if ((addr & 0xfe00u) == 0x7000u) {
        if (addr & 0x100u) return a->namco_busy ? 0x00u : 0x10u;
        uint8_t retval = 0x00u;
        if (a->cs_ctrl & 1u) {
            if (!a->credit_mode) {
                if (a->namco_cnt <= 2) retval = 0xffu;
                else return 0xffu;
            } else {
                if (a->namco_cnt == 0) {
                    a->galaga_cached_mask = a->input_mask;
                    a->galaga_fire_latched =
                        (uint8_t)(((a->galaga_cached_mask & ~a->galaga_prev_mask) &
                                   (ARCADE_BTN_FIRE | ARCADE_BTN_B2)) != 0u);
                    if ((a->galaga_cached_mask & ARCADE_BTN_START) &&
                        !(a->galaga_prev_mask & ARCADE_BTN_START) && a->credit) {
                        a->credit--;
                    }
                    if ((a->galaga_cached_mask & ARCADE_BTN_COIN) &&
                        !(a->galaga_prev_mask & ARCADE_BTN_COIN) && a->credit < 99u) {
                        a->credit++;
                    }
                    a->galaga_prev_mask = a->galaga_cached_mask;
                }
                if (a->namco_cnt > 2) return 0xffu;
                if (a->namco_cnt == 0) {
                    retval = (uint8_t)(16u * (a->credit / 10u) + (a->credit % 10u));
                } else if (a->namco_cnt == 1) {
                    uint8_t b = 0xffu;
                    if (a->galaga_cached_mask & ARCADE_BTN_LEFT) b &= ~0x08u;
                    if (a->galaga_cached_mask & ARCADE_BTN_UP) b &= ~0x04u;
                    if (a->galaga_cached_mask & ARCADE_BTN_RIGHT) b &= ~0x02u;
                    if (a->galaga_cached_mask & ARCADE_BTN_DOWN) b &= ~0x01u;
                    if (a->galaga_fire_latched) b &= ~0x10u;
                    retval = b;
                } else {
                    retval = 0xffu;
                }
            }
            a->namco_cnt++;
        }
        return retval;
    }
    return 0xffu;
}

static void galaga_wr(s31_arcade_t *a, uint16_t addr, uint8_t val)
{
    if (addr < 16384u) return;
    if ((addr & 0xe000u) == 0x8000u) a->ram[addr - 0x8000u] = val;
    if ((addr & 0xf800u) == 0x7000u) {
        if (addr & 0x100u) {
            a->namco_cnt = 0;
            a->cs_ctrl = val;
            a->namco_busy = 5000;
            if (val == 0xa8u) {
                /* 触发 ~0.6s 爆炸噪声 */
                a->boom_rem = 14400u;
            }
        } else if (a->cs_ctrl & 1u) {
            if (a->coincred_mode > 0) {
                a->coincred_mode--;
                return;
            }
            if (val == 1u) a->coincred_mode = 4;
            else if (val == 2u) a->credit_mode = 1u;
            else if (val == 5u) a->credit_mode = 0u;
            a->namco_cnt++;
        }
        return;
    }
    if ((addr & 0xffe0u) == 0x6800u) {
        a->soundregs[addr - 0x6800u] = val & 0x0fu;
        return;
    }
    if ((addr & 0xfffcu) == 0x6820u) {
        uint16_t sub = addr & 3u;
        if (sub < 3u) {
            a->irq_enable[sub] = val & 1u;
        } else {
            a->sub_cpu_reset = !(val & 1u);
            a->credit_mode = 0u;
            if (a->sub_cpu_reset) {
                reset_z80_slot(a, 1u);
                reset_z80_slot(a, 2u);
            }
        }
        return;
    }
    if (val == 0u && addr == 0x8210u) a->game_started = true;
    if ((addr & 0xfff0u) == 0xa000u) {
        uint8_t bit = (uint8_t)(1u << (addr & 7u));
        if (val & 1u) a->starcontrol |= bit;
        else a->starcontrol &= (uint8_t)~bit;
    }
}

static uint8_t dkong_rd(s31_arcade_t *a, uint16_t addr)
{
    if (addr < a->rom.cpu_rom_len[0]) return a->rom.cpu_rom[0][addr];
    if ((addr & 0xf000u) == 0x6000u || (addr & 0xf800u) == 0x7000u) {
        return a->ram[addr - 0x6000u];
    }
    if ((addr & 0xfff0u) == 0x7c00u) {
        uint8_t k = a->input_mask;
        uint8_t r = 0x00u;
        if (k & ARCADE_BTN_RIGHT) r |= 0x01u;
        if (k & ARCADE_BTN_LEFT) r |= 0x02u;
        if (k & ARCADE_BTN_UP) r |= 0x04u;
        if (k & ARCADE_BTN_DOWN) r |= 0x08u;
        if (k & (ARCADE_BTN_FIRE | ARCADE_BTN_B2)) r |= 0x10u;
        return r;
    }
    if ((addr & 0xfff0u) == 0x7c80u) return 0x00u;
    if ((addr & 0xfff0u) == 0x7d00u) {
        uint8_t k = a->input_mask;
        uint8_t r = 0x00u;
        if (k & ARCADE_BTN_COIN) r |= 0x80u;
        if (k & ARCADE_BTN_START) r |= 0x04u;
        return r;
    }
    if ((addr & 0xfff0u) == 0x7d80u) return DKONG_DIP_CFG;
    return 0xffu;
}

static void dkong_wr(s31_arcade_t *a, uint16_t addr, uint8_t val)
{
    if ((addr & 0xf000u) == 0x6000u || (addr & 0xf800u) == 0x7000u) {
        a->ram[addr - 0x6000u] = val;
        return;
    }
    if ((addr & 0xfe00u) == 0x7c00u) {
        if (addr == 0x7c00u) a->dkong_sfx_index = val;
        if ((addr & 0xfff0u) == 0x7d00u) {
            uint8_t reg = addr & 0x0fu;
            if (reg <= 2u) {
                uint8_t active = (uint8_t)(val != 0u);
                if (active && !a->dkong_prev_trig[reg]) {
                    if (reg == 0u) a->dk_walk_rem = 1100u;
                    else if (reg == 1u) { a->dk_jump_rem = 4800u; a->dk_jump_phase = 0u; }
                    else { a->dk_stomp_rem = 4200u; a->dk_stomp_phase = 0u; }
                }
                a->dkong_prev_trig[reg] = active;
            } else if (reg == 3u) {
                if (val & 1u) a->cpu_8048.p2_state &= ~0x20;
                else a->cpu_8048.p2_state |= 0x20;
            } else if (reg == 4u) {
                a->cpu_8048.T1 = !(val & 1u);
            } else if (reg == 5u) {
                a->cpu_8048.T0 = !(val & 1u);
            }
        }
        if (addr == 0x7d80u) a->cpu_8048.notINT = !(val & 1u);
        if (addr == 0x7d84u) a->irq_enable[0] = val & 1u;
        if (addr == 0x7d85u && (val & 1u)) memcpy(a->ram + 0x1000u, a->ram + 0x900u, 384u);
        if (addr == 0x7d86u) a->colortable_select = (uint8_t)((a->colortable_select & ~1u) | (val & 1u));
        if (addr == 0x7d87u) a->colortable_select = (uint8_t)((a->colortable_select & ~2u) | ((val << 1) & 2u));
    }
}

static uint8_t frogger_rd(s31_arcade_t *a, uint16_t addr)
{
    if (a->current_cpu == 0u) {
        if (addr < a->rom.cpu_rom_len[0]) return a->rom.cpu_rom[0][addr];
        if ((addr & 0xf800u) == 0x8000u) return a->ram[addr - 0x8000u];
        if (addr == 0x4000u || addr == 0x8800u) return 0x00u;
        if ((addr & 0xc000u) == 0xc000u) {
            uint8_t k = a->input_mask;
            uint8_t r = 0xffu;
            if (addr == 0xe000u) {
                if (k & ARCADE_BTN_LEFT) r &= ~0x20u;
                if (k & ARCADE_BTN_RIGHT) r &= ~0x10u;
                if (k & (ARCADE_BTN_FIRE | ARCADE_BTN_B2)) r &= ~0x08u;
                if (k & ARCADE_BTN_COIN) r &= ~0x04u;
            } else if (addr == 0xe002u) {
                r = FROGGER_DIP1_CFG | 0xfcu;
                if (k & ARCADE_BTN_START) r &= ~0x80u;
            } else if (addr == 0xe004u) {
                r = FROGGER_DIP2_CFG | 0xf9u;
                if (k & ARCADE_BTN_UP) r &= ~0x10u;
                if (k & ARCADE_BTN_DOWN) r &= ~0x40u;
            }
            return r;
        }
    } else {
        if (addr < a->rom.cpu_rom_len[1]) return a->rom.cpu_rom[1][addr];
        if ((addr & 0xfc00u) == 0x4000u) return a->ram[addr - 0x4000u + 0x1000u];
    }
    return 0xffu;
}

static void frogger_wr(s31_arcade_t *a, uint16_t addr, uint8_t val)
{
    if (a->current_cpu == 0u) {
        if ((addr & 0xf800u) == 0x8000u) { a->ram[addr - 0x8000u] = val; return; }
        if ((addr & 0xfc00u) == 0xa800u) {
            if (!a->game_started && addr == 0xa800u + 800u && val == 1u) a->game_started = true;
            a->ram[addr - 0xa800u + 0x800u] = val;
            return;
        }
        if ((addr & 0xff00u) == 0xb000u) { a->ram[addr - 0xb000u + 0xc00u] = val; return; }
        if (addr == 0xb808u) { a->irq_enable[0] = val & 1u; return; }
        if (addr == 0xd000u) { a->frogger_snd_command = val; return; }
        if (addr == 0xd002u) {
            if (!(a->frogger_snd_irq_state & 1u) && (val & 8u)) a->frogger_snd_irq_state |= 1u;
            if (!(val & 8u) && (a->frogger_snd_irq_state & 1u)) {
                a->frogger_snd_irq_state = (uint8_t)((a->frogger_snd_irq_state | 2u) & ~1u);
            }
        }
    } else {
        if ((addr & 0xfc00u) == 0x4000u) a->ram[addr - 0x4000u + 0x1000u] = val;
    }
}

static uint8_t digdug_namco_rd(s31_arcade_t *a, uint16_t addr)
{
    if (addr & 0x100u) return a->namco_command;
    uint8_t km = a->input_mask;
    a->digdug_key_hist[2] = a->digdug_key_hist[1];
    a->digdug_key_hist[1] = a->digdug_key_hist[0];
    a->digdug_key_hist[0] = km;
    uint8_t kp = (uint8_t)((km ^ a->digdug_key_hist[2]) & km);
    uint8_t fire = (uint8_t)(ARCADE_BTN_FIRE | ARCADE_BTN_B2);

    if ((a->digdug_key_hist[0] & ARCADE_BTN_COIN) &&
        !(a->digdug_key_hist[1] & ARCADE_BTN_COIN) && a->namco_credit < 99u) {
        a->namco_credit++;
    }
    if ((a->digdug_key_hist[0] & ARCADE_BTN_START) &&
        !(a->digdug_key_hist[1] & ARCADE_BTN_START) && a->namco_credit > 0u) {
        a->namco_credit--;
    }

    uint16_t slot = addr & 15u;
    if (a->namco_command == 0x71u) {
        if (a->namco_mode) {
            if (slot == 0u) {
                uint8_t r = 0u;
                if (km & ARCADE_BTN_COIN) r |= 0x01u;
                if (km & ARCADE_BTN_START) r |= 0x10u;
                return (uint8_t)~r;
            }
            if (slot == 1u) {
                uint8_t r = 0u;
                if (km & ARCADE_BTN_UP) r |= 0x01u;
                if (km & ARCADE_BTN_DOWN) r |= 0x04u;
                if (km & ARCADE_BTN_LEFT) r |= 0x08u;
                if (km & ARCADE_BTN_RIGHT) r |= 0x02u;
                if (a->digdug_key_hist[1] & fire) r |= 0x20u;
                if (kp & fire) r |= 0x10u;
                return (uint8_t)~r;
            }
            if (slot == 2u) return 0xffu;
        } else {
            if (slot == 0u) return (uint8_t)(16u * (a->namco_credit / 10u) + (a->namco_credit % 10u));
            if (slot == 1u) {
                uint8_t r = 0u;
                if (km & fire) r |= 0x20u;
                if (kp & fire) r |= 0x10u;
                if (km & ARCADE_BTN_UP) r |= 0x0fu;
                else if (km & ARCADE_BTN_RIGHT) r |= 0x0du;
                else if (km & ARCADE_BTN_DOWN) r |= 0x0bu;
                else if (km & ARCADE_BTN_LEFT) r |= 0x09u;
                else r |= 0x07u;
                return (uint8_t)~r;
            }
            if (slot == 2u) return 0xf8u;
        }
    } else if (a->namco_command == 0xd2u) {
        if (slot == 0u) return (uint8_t)~DIGDUG_DIPA_CFG;
        if (slot == 1u) return (uint8_t)~DIGDUG_DIPB_CFG;
    } else if (a->namco_command == 0xb1u) {
        return slot <= 2u ? 0x00u : 0xffu;
    }
    return 0xffu;
}

static uint8_t digdug_rd(s31_arcade_t *a, uint16_t addr)
{
    uint8_t idx = a->current_cpu;
    if (idx < 3u && addr < a->rom.cpu_rom_len[idx]) return a->rom.cpu_rom[idx][addr];
    if ((addr & 0xe000u) == 0x8000u) return a->ram[addr - 0x8000u];
    if ((addr & 0xfe00u) == 0x7000u) return digdug_namco_rd(a, addr & 0x1ffu);
    if ((addr & 0xffc0u) == 0xb800u) return 0x00u;
    return 0xffu;
}

static void digdug_wr(s31_arcade_t *a, uint16_t addr, uint8_t val)
{
    if ((addr & 0xe000u) == 0x8000u) {
        if (addr == 0x8000u + 985u && (val & 0x7fu) == 46u) a->game_started = true;
        a->ram[addr - 0x8000u] = val;
        return;
    }
    if ((addr & 0xffe0u) == 0x6800u) { a->soundregs[addr - 0x6800u] = val & 0x0fu; return; }
    if ((addr & 0xfff8u) == 0x6820u && (addr & 0x0cu) == 0u) {
        uint16_t sub = addr & 3u;
        if (sub < 3u) {
            a->irq_enable[sub] = val & 1u;
        } else {
            a->sub_cpu_reset = !(val & 1u);
            if (a->sub_cpu_reset) {
                a->namco_command = 0u;
                a->namco_mode = 0u;
                a->namco_nmi_counter = 0u;
                reset_z80_slot(a, 1u);
                reset_z80_slot(a, 2u);
            }
        }
        return;
    }
    if ((addr & 0xfe00u) == 0x7000u) {
        if (addr & 0x100u) {
            a->namco_command = val;
            if (val == 0xa1u) a->namco_mode = 1u;
            if (val == 0xc1u || val == 0xe1u) a->namco_mode = 0u;
            a->namco_nmi_counter = (val != 0x10u) ? 30u : 0u;
        }
        return;
    }
    if ((addr & 0xfff8u) == 0xa000u) {
        uint8_t bit = (uint8_t)(1u << (addr & 7u));
        if (val & 1u) a->digdug_video_latch |= bit;
        else a->digdug_video_latch &= (uint8_t)~bit;
    }
}

static uint8_t m1942_rd(s31_arcade_t *a, uint16_t addr)
{
    if (a->current_cpu == 0u) {
        if (addr < 32768u) return a->rom.cpu_rom[0][addr];
        if ((addr & 0xc000u) == 0x8000u) {
            uint8_t bank = a->m1942_bank;
            if (bank < 3u) {
                uint16_t off = (uint16_t)(addr - 0x8000u);
                if (off < a->rom.bank_rom_len[bank]) return a->rom.bank_rom[bank][off];
            }
            return 0xffu;
        }
        if ((addr & 0xf000u) == 0xe000u) return a->ram[addr - 0xe000u];
        if ((addr & 0xff80u) == 0xcc00u) return a->ram[addr - 0xcc00u + 0x2400u];
        if ((addr & 0xf800u) == 0xd000u) return a->ram[addr - 0xd000u + 0x1000u];
        if ((addr & 0xfc00u) == 0xd800u) return a->ram[addr - 0xd800u + 0x2000u];
        if (addr == 0xc000u) {
            uint8_t r = 0xffu;
            uint8_t coin = (uint8_t)(a->input_mask & ARCADE_BTN_COIN);
            if (coin && !a->m1942_last_coin) r &= ~0x80u;
            if (a->input_mask & ARCADE_BTN_START) r &= ~0x01u;
            a->m1942_last_coin = coin;
            return r;
        }
        if (addr == 0xc001u) {
            uint8_t k = a->input_mask;
            uint8_t r = 0xffu;
            if (k & ARCADE_BTN_RIGHT) r &= ~0x01u;
            if (k & ARCADE_BTN_LEFT) r &= ~0x02u;
            if (k & ARCADE_BTN_DOWN) r &= ~0x04u;
            if (k & ARCADE_BTN_UP) r &= ~0x08u;
            if (k & ARCADE_BTN_FIRE) r &= ~0x10u;
            if (k & ARCADE_BTN_B2) r &= ~0x20u;
            return r;
        }
        if (addr == 0xc002u) return 0xffu;
        if (addr == 0xc003u) return (uint8_t)~M1942_DIPA_CFG;
        if (addr == 0xc004u) return (uint8_t)~M1942_DIPB_CFG;
    } else {
        if (addr < a->rom.cpu_rom_len[1]) return a->rom.cpu_rom[1][addr];
        if ((addr & 0xf800u) == 0x4000u) return a->ram[addr - 0x4000u + 0x1800u];
        if (addr == 0x6000u) return a->m1942_sound_latch;
    }
    return 0xffu;
}

static void m1942_wr(s31_arcade_t *a, uint16_t addr, uint8_t val)
{
    if (a->current_cpu == 0u) {
        if ((addr & 0xf000u) == 0xe000u) { a->ram[addr - 0xe000u] = val; return; }
        if ((addr & 0xff80u) == 0xcc00u) { a->ram[addr - 0xcc00u + 0x2400u] = val; return; }
        if ((addr & 0xf800u) == 0xd000u) { a->ram[addr - 0xd000u + 0x1000u] = val; return; }
        if ((addr & 0xfc00u) == 0xd800u) { a->ram[addr - 0xd800u + 0x2000u] = val; return; }
        if ((addr & 0xfff0u) == 0xc800u) {
            if (addr == 0xc800u) a->m1942_sound_latch = val;
            else if (addr == 0xc802u) a->m1942_scroll = (uint16_t)(val | (a->m1942_scroll & 0xff00u));
            else if (addr == 0xc803u) a->m1942_scroll = (uint16_t)((val << 8) | (a->m1942_scroll & 0xffu));
            else if (addr == 0xc804u) {
                a->sub_cpu_reset = val & 0x10u;
                if (a->sub_cpu_reset) reset_z80_slot(a, 1u);
            } else if (addr == 0xc805u) a->m1942_palette = val & 0x0fu;
            else if (addr == 0xc806u) a->m1942_bank = val;
        }
    } else {
        if ((addr & 0xf800u) == 0x4000u) { a->ram[addr - 0x4000u + 0x1800u] = val; return; }
        if (addr & 0x8000u) {
            int ay = (addr & 0x4000u) != 0u;
            if (addr & 1u) a->soundregs[16 * ay + a->m1942_ay_addr[ay]] = val;
            else a->m1942_ay_addr[ay] = val & 15u;
        }
    }
}

static uint8_t z80_rd_cb(void *userdata, uint16_t addr)
{
    s31_arcade_t *a = (s31_arcade_t *)userdata;
    switch (a->rom.machine) {
    case S31_ARCADE_PACMAN: return pacman_rd(a, addr);
    case S31_ARCADE_GALAGA: return galaga_rd(a, addr);
    case S31_ARCADE_DKONG: return dkong_rd(a, addr);
    case S31_ARCADE_FROGGER: return frogger_rd(a, addr);
    case S31_ARCADE_DIGDUG: return digdug_rd(a, addr);
    case S31_ARCADE_1942: return m1942_rd(a, addr);
    default: return 0xffu;
    }
}

static void z80_wr_cb(void *userdata, uint16_t addr, uint8_t val)
{
    s31_arcade_t *a = (s31_arcade_t *)userdata;
    switch (a->rom.machine) {
    case S31_ARCADE_PACMAN: pacman_wr(a, addr, val); break;
    case S31_ARCADE_GALAGA: galaga_wr(a, addr, val); break;
    case S31_ARCADE_DKONG: dkong_wr(a, addr, val); break;
    case S31_ARCADE_FROGGER: frogger_wr(a, addr, val); break;
    case S31_ARCADE_DIGDUG: digdug_wr(a, addr, val); break;
    case S31_ARCADE_1942: m1942_wr(a, addr, val); break;
    default: break;
    }
}

static uint8_t z80_in_cb(arcade_z80 *z, uint8_t port)
{
    static const uint8_t frogger_timer[20] = {
        0x00,0x10,0x00,0x10,0x08,0x18,0x08,0x18,0x40,0x50,
        0x80,0x90,0x80,0x90,0x88,0x98,0x88,0x98,0xc0,0xd0
    };
    s31_arcade_t *a = (s31_arcade_t *)z->userdata;
    if (a->rom.machine == S31_ARCADE_FROGGER && a->current_cpu == 1u && port == 0x40u) {
        if (a->frogger_snd_ay_port < 14u) return a->soundregs[a->frogger_snd_ay_port];
        if (a->frogger_snd_ay_port == 14u) return a->frogger_snd_command;
        if (a->frogger_snd_ay_port == 15u) return frogger_timer[(a->frogger_snd_icnt / 20u) % 20u];
        return 0u;
    }
    return 0xffu;
}

static void z80_out_cb(arcade_z80 *z, uint8_t port, uint8_t val)
{
    s31_arcade_t *a = (s31_arcade_t *)z->userdata;
    if (a->rom.machine == S31_ARCADE_PACMAN) {
        (void)port;
        a->irq_ptr = val;
    } else if (a->rom.machine == S31_ARCADE_FROGGER && a->current_cpu == 1u) {
        if (port == 0x40u) a->soundregs[a->frogger_snd_ay_port] = val;
        else if (port == 0x80u) a->frogger_snd_ay_port = val & 15u;
    }
}

static uint8_t i8048_rom_rd(arcade_i8048_state_t *st, uint16_t addr)
{
    s31_arcade_t *a = (s31_arcade_t *)st->userdata;
    if (!a->rom.cpu_rom[1] || a->rom.cpu_rom_len[1] == 0u) return 0u;
    return a->rom.cpu_rom[1][addr % a->rom.cpu_rom_len[1]];
}

static uint8_t i8048_port_rd(arcade_i8048_state_t *st, uint8_t port)
{
    return port == 2u ? (uint8_t)st->p2_state : 0u;
}

static void i8048_port_wr(arcade_i8048_state_t *st, uint8_t port, uint8_t val)
{
    s31_arcade_t *a = (s31_arcade_t *)st->userdata;
    if (port == 1u) {
        a->dkong_audio_assembly[a->dkong_bptr++] = (int8_t)((int)val - 128);
        if (a->dkong_bptr == 64) {
            a->dkong_bptr = 0;
            uint8_t next_w = (uint8_t)((a->dkong_wptr + 1u) & DKONG_AUDIO_QUEUE_MASK);
            if (next_w != a->dkong_rptr) {
                memcpy(a->dkong_audio_queue[a->dkong_wptr], a->dkong_audio_assembly, 64u);
                a->dkong_wptr = next_w;
            }
        }
    } else if (port == 2u) {
        st->p2_state = val;
    }
}

static uint8_t i8048_xdm_rd(arcade_i8048_state_t *st, uint8_t addr)
{
    s31_arcade_t *a = (s31_arcade_t *)st->userdata;
    if (st->p2_state & 0x40) return a->dkong_sfx_index ^ 0x0fu;
    if (!a->rom.cpu_rom[1] || a->rom.cpu_rom_len[1] == 0u) return 0u;
    size_t off = 2048u + addr + 256u * (size_t)(st->p2_state & 7);
    return a->rom.cpu_rom[1][off % a->rom.cpu_rom_len[1]];
}

static void i8048_xdm_wr(arcade_i8048_state_t *st, uint8_t addr, uint8_t data)
{
    (void)st;
    (void)addr;
    (void)data;
}

/* ==================== 每帧 CPU 步进与中断调度 ==================== */

static void step_frame_cpus(s31_arcade_t *a)
{
    switch (a->rom.machine) {
    case S31_ARCADE_PACMAN:
        a->current_cpu = 0u;
        for (int i = 0; i < ARCADE_INST_PER_FRAME; ++i) {
            arcade_z80_step(&a->cpu[0]);
            arcade_z80_step(&a->cpu[0]);
            arcade_z80_step(&a->cpu[0]);
            arcade_z80_step(&a->cpu[0]);
        }
        if (a->irq_enable[0]) arcade_z80_gen_int(&a->cpu[0], a->irq_ptr);
        break;

    case S31_ARCADE_GALAGA:
        for (int i = 0; i < ARCADE_INST_PER_FRAME; ++i) {
            a->current_cpu = 0u;
            for (int k = 0; k < 4; ++k) arcade_z80_step(&a->cpu[0]);
            if (!a->sub_cpu_reset) {
                a->current_cpu = 1u;
                for (int k = 0; k < 4; ++k) arcade_z80_step(&a->cpu[1]);
                a->current_cpu = 2u;
                for (int k = 0; k < 4; ++k) arcade_z80_step(&a->cpu[2]);
            }
            if (a->namco_busy > 0) a->namco_busy--;
            if ((a->cs_ctrl & 0xe0u) != 0u) {
                int thresh = (a->cs_ctrl >> 5) * 64;
                if (a->nmi_cnt < thresh) a->nmi_cnt++;
                else {
                    a->current_cpu = 0u;
                    arcade_z80_gen_nmi(&a->cpu[0]);
                    a->nmi_cnt = 0;
                }
            }
            if (!a->sub_cpu_reset && !a->irq_enable[2] &&
                (i == ARCADE_INST_PER_FRAME / 4 || i == (3 * ARCADE_INST_PER_FRAME) / 4)) {
                a->current_cpu = 2u;
                arcade_z80_gen_nmi(&a->cpu[2]);
            }
        }
        if (a->irq_enable[0]) { a->current_cpu = 0u; arcade_z80_gen_int(&a->cpu[0], 0xffu); }
        if (!a->sub_cpu_reset && a->irq_enable[1]) {
            a->current_cpu = 1u;
            arcade_z80_gen_int(&a->cpu[1], 0xffu);
        }
        break;

    case S31_ARCADE_DKONG:
        a->current_cpu = 0u;
        a->game_started = true;
        for (int i = 0; i < ARCADE_INST_PER_FRAME; ++i) {
            arcade_z80_step(&a->cpu[0]);
            arcade_z80_step(&a->cpu[0]);
            arcade_z80_step(&a->cpu[0]);
            arcade_z80_step(&a->cpu[0]);
            if (((a->dkong_wptr + 1u) & DKONG_AUDIO_QUEUE_MASK) != a->dkong_rptr) {
                for (int k = 0; k < 6; ++k) arcade_i8048_step(&a->cpu_8048);
            }
        }
        if (a->irq_enable[0]) arcade_z80_gen_nmi(&a->cpu[0]);
        break;

    case S31_ARCADE_FROGGER:
        for (int i = 0; i < ARCADE_INST_PER_FRAME; ++i) {
            a->current_cpu = 0u;
            for (int k = 0; k < 4; ++k) arcade_z80_step(&a->cpu[0]);
            a->current_cpu = 1u;
            arcade_z80_step(&a->cpu[1]);
            a->frogger_snd_icnt++;
            arcade_z80_step(&a->cpu[1]);
            a->frogger_snd_icnt++;
            if ((a->frogger_snd_irq_state & 2u) && a->cpu[1].iff1 && a->cpu[1].iff_delay == 0u) {
                arcade_z80_gen_int(&a->cpu[1], 0xffu);
                a->frogger_snd_irq_state &= (uint8_t)~2u;
            }
        }
        if (a->irq_enable[0]) { a->current_cpu = 0u; arcade_z80_gen_nmi(&a->cpu[0]); }
        break;

    case S31_ARCADE_DIGDUG:
        for (int c = 0; c < 4; ++c) {
            for (int i = 0; i < ARCADE_INST_PER_FRAME / 4; ++i) {
                a->current_cpu = 0u;
                for (int k = 0; k < 4; ++k) arcade_z80_step(&a->cpu[0]);
                if (!a->sub_cpu_reset) {
                    a->current_cpu = 1u;
                    for (int k = 0; k < 4; ++k) arcade_z80_step(&a->cpu[1]);
                    a->current_cpu = 2u;
                    for (int k = 0; k < 4; ++k) arcade_z80_step(&a->cpu[2]);
                }
                if (a->namco_nmi_counter > 0u) {
                    a->namco_nmi_counter--;
                    if (a->namco_nmi_counter == 0u) {
                        a->current_cpu = 0u;
                        arcade_z80_gen_nmi(&a->cpu[0]);
                        a->namco_nmi_counter = 30u;
                    }
                }
            }
            if (!a->sub_cpu_reset && !a->irq_enable[2] && (c == 1 || c == 3)) {
                a->current_cpu = 2u;
                arcade_z80_gen_nmi(&a->cpu[2]);
            }
        }
        if (a->irq_enable[0]) { a->current_cpu = 0u; arcade_z80_gen_int(&a->cpu[0], 0xffu); }
        if (!a->sub_cpu_reset && a->irq_enable[1]) {
            a->current_cpu = 1u;
            arcade_z80_gen_int(&a->cpu[1], 0xffu);
        }
        break;

    case S31_ARCADE_1942:
        a->game_started = true;
        for (int f = 0; f < 4; ++f) {
            for (int i = 0; i < ARCADE_INST_PER_FRAME / 3; ++i) {
                a->current_cpu = 0u;
                for (int k = 0; k < 4; ++k) arcade_z80_step(&a->cpu[0]);
                if (!a->sub_cpu_reset) {
                    a->current_cpu = 1u;
                    for (int k = 0; k < 3; ++k) arcade_z80_step(&a->cpu[1]);
                }
            }
            if (f & 1) {
                a->current_cpu = 0u;
                arcade_z80_gen_int(&a->cpu[0], (f & 2) ? 0xcfu : 0xd7u);
            }
            if (!a->sub_cpu_reset) {
                a->current_cpu = 1u;
                arcade_z80_gen_int(&a->cpu[1], 0xffu);
            }
        }
        break;

    default:
        break;
    }
}

/* ==================== 边界安全的 224x288 RGB565 渲染 ==================== */

static void push_sprite(s31_arcade_t *a, int16_t x, int16_t y, uint16_t code, uint8_t color, uint8_t flags)
{
    if (a->active_sprites >= ARCADE_MAX_ACTIVE_SPRITES) return;
    if (x <= -16 || x >= (int16_t)S31_ARCADE_WIDTH || y <= -16 || y >= (int16_t)S31_ARCADE_HEIGHT) return;
    arcade_sprite_t *s = &a->sprites[a->active_sprites++];
    s->x = x;
    s->y = y;
    s->code = code;
    s->color = color;
    s->flags = flags;
}

static void prepare_sprites(s31_arcade_t *a)
{
    a->active_sprites = 0u;
    switch (a->rom.machine) {
    case S31_ARCADE_PACMAN:
        for (int idx = 0; idx < 8; ++idx) {
            const uint8_t *sb = a->ram + 2 * (7 - idx);
            push_sprite(a, (int16_t)(255 - 16 - sb[0x1060]), (int16_t)(16 + 256 - sb[0x1061]),
                        (uint16_t)((sb[0x0ff0] >> 2) & 63u), (uint8_t)(sb[0x0ff1] & 63u), sb[0x0ff0] & 3u);
        }
        break;

    case S31_ARCADE_GALAGA:
        for (int idx = 0; idx < 64 && a->active_sprites < ARCADE_MAX_ACTIVE_SPRITES; ++idx) {
            const uint8_t *sb = a->ram + 2 * (63 - idx);
            if ((sb[0x1b80 + 1] & 2u) != 0u) continue;
            uint16_t code = sb[0x0b80];
            if (code >= 128u) continue;
            uint8_t color = sb[0x0b80 + 1] & 63u;
            uint8_t flags = sb[0x1b80];
            int16_t sx = (int16_t)(sb[0x1380] - 16);
            int16_t sy = (int16_t)(sb[0x1380 + 1] + 0x100 * (sb[0x1b80 + 1] & 1) - 40);
            push_sprite(a, sx, sy, (uint16_t)(code + ((flags & 0x08u) ? 2u : 0u)), color, flags);
            if (flags & 0x08u) push_sprite(a, (int16_t)(sx + 16), sy, code, color, flags);
            if (flags & 0x04u) push_sprite(a, sx, (int16_t)(sy + 16), (uint16_t)(code + 3u), color, flags);
            if ((flags & 0x0cu) == 0x0cu) {
                push_sprite(a, (int16_t)(sx + 16), (int16_t)(sy + 16), (uint16_t)(code + 1u), color, flags);
            }
        }
        break;

    case S31_ARCADE_DKONG:
        for (int idx = 0; idx < 96 && a->active_sprites < ARCADE_MAX_ACTIVE_SPRITES; ++idx) {
            const uint8_t *sb = a->ram + 0x1000u + 4 * idx;
            push_sprite(a, (int16_t)(sb[0] - 23), (int16_t)(sb[3] + 8),
                        sb[1] & 0x7fu, sb[2] & 0x0fu,
                        (uint8_t)(((sb[2] & 0x80u) ? 1u : 0u) | ((sb[1] & 0x80u) ? 2u : 0u)));
        }
        break;

    case S31_ARCADE_FROGGER:
        for (int idx = 7; idx >= 0; --idx) {
            const uint8_t *sb = a->ram + 0xc40u + 4 * idx;
            if (!sb[3]) continue;
            uint8_t raw_x = sb[0];
            int16_t sx = (int16_t)(((raw_x << 4) & 0xf0) | ((raw_x >> 4) & 0x0f)) - 16;
            uint8_t c = sb[2] & 7u;
            uint8_t col = (uint8_t)(((c >> 1) & 3u) | ((c << 2) & 4u));
            uint8_t fl = (sb[1] & 0x80u) ? 3u : 0u;
            push_sprite(a, sx, (int16_t)(sb[3] + 16), sb[1] & 0x3fu, col, fl);
        }
        break;

    case S31_ARCADE_DIGDUG:
        for (int idx = 0; idx < 64 && a->active_sprites < ARCADE_MAX_ACTIVE_SPRITES; ++idx) {
            const uint8_t *sb = a->ram + 2 * idx;
            if ((sb[0x1b80 + 1] & 2u) != 0u) continue;
            uint16_t code = sb[0x0b80];
            uint8_t color = sb[0x0b80 + 1] & 63u;
            uint8_t flags = sb[0x1b80];
            int16_t sx = (int16_t)(sb[0x1380] - 16);
            int16_t sy = (int16_t)(sb[0x1380 + 1] - 40 + 1);
            if (sy < 16) sy += 256;
            if (code & 0x80u) {
                flags |= 0x0cu;
                code = (uint16_t)((code & 0xc0u) | ((code & ~0xc0u) << 2));
            }
            if ((flags & 0x0cu) == 0u) {
                push_sprite(a, sx, sy, code & 0xffu, color, flags);
            } else {
                uint16_t c0 = (uint16_t)((code + ((flags & 2u) ? 0u : 2u)) & 0xffu);
                uint16_t c1 = (uint16_t)((code + ((flags & 2u) ? 2u : 0u)) & 0xffu);
                if (flags & 0x08u) {
                    push_sprite(a, sx, sy, c0, color, flags);
                    push_sprite(a, (int16_t)(sx + 16), sy, c1, color, flags);
                } else {
                    push_sprite(a, sx, sy, code & 0xffu, color, flags);
                }
                if ((flags & 0x0cu) == 0x0cu) {
                    uint16_t b0 = (uint16_t)((code + ((flags & 2u) ? 1u : 3u)) & 0xffu);
                    uint16_t b1 = (uint16_t)((code + ((flags & 2u) ? 3u : 1u)) & 0xffu);
                    push_sprite(a, sx, (int16_t)(sy + 16), b0, color, flags);
                    push_sprite(a, (int16_t)(sx + 16), (int16_t)(sy + 16), b1, color, flags);
                } else if (flags & 0x04u) {
                    push_sprite(a, sx, (int16_t)(sy + 16), (uint16_t)((code + 3u) & 0xffu), color, flags);
                }
            }
        }
        break;

    case S31_ARCADE_1942:
        for (int idx = 0; idx < 32 && a->active_sprites < ARCADE_MAX_ACTIVE_SPRITES; ++idx) {
            const uint8_t *sb = a->ram + 0x2400u + 4 * (31 - idx);
            if (!sb[3] || !sb[2]) continue;
            uint16_t code = (uint16_t)((sb[0] & 0x7fu) + 4u * (sb[1] & 0x20u));
            uint8_t color = sb[1] & 0x0fu;
            int16_t sx = (int16_t)(sb[2] - 16);
            int16_t sy = (int16_t)(256 - (sb[3] - 0x10 * (sb[1] & 0x10)));
            uint8_t flags = (uint8_t)((sb[0] & 0x80u) >> 7);
            if (idx >= 8 && idx < 16) flags |= 0x80u;
            if (idx >= 0 && idx < 8) flags |= 0x40u;
            push_sprite(a, sx, sy, code, color, flags);
            if (sb[1] & 0xc0u) {
                push_sprite(a, (int16_t)(sx + 16), sy, (uint16_t)(code + 1u), color, flags);
                if (sb[1] & 0x80u) {
                    push_sprite(a, (int16_t)(sx + 32), sy, (uint16_t)(code + 2u), color, flags);
                    push_sprite(a, (int16_t)(sx + 48), sy, (uint16_t)(code + 3u), color, flags);
                }
            }
        }
        break;

    default:
        break;
    }
}

static void blit_tile_8x8(uint16_t *fb_row, int col, const uint16_t *tile, const uint16_t *colors, bool skip_zero)
{
    uint16_t *ptr = fb_row + col * 8;
    for (int r = 0; r < 8; ++r, ptr += (S31_ARCADE_WIDTH - 8u)) {
        uint16_t pix = tile[r];
        for (int c = 0; c < 8; ++c, pix >>= 2) {
            uint8_t ci = (uint8_t)(pix & 3u);
            if (ci != 0u && (!skip_zero || colors[ci] != 0u)) {
                ptr[c] = colors[ci];
            }
        }
    }
}

static void blit_sprite_2bpp_row(uint16_t *fb_row, int row, const arcade_sprite_t *sp,
                                 const uint32_t *spr_data, const uint16_t *colors, bool zero_col_transparent)
{
    int row_y0 = row * 8;
    int y0 = sp->y > row_y0 ? sp->y : row_y0;
    int y1 = (sp->y + 16) < (row_y0 + 8) ? (sp->y + 16) : (row_y0 + 8);
    if (y0 >= y1) return;

    int x_start = sp->x < 0 ? -sp->x : 0;
    int x_end = (sp->x + 16 > (int)S31_ARCADE_WIDTH) ? ((int)S31_ARCADE_WIDTH - sp->x) : 16;
    if (x_start >= x_end) return;

    for (int py = y0; py < y1; ++py) {
        uint32_t pix = spr_data[py - sp->y] >> (2 * x_start);
        uint16_t *dst = fb_row + (size_t)(py - row_y0) * S31_ARCADE_WIDTH + (size_t)(sp->x + x_start);
        for (int c = x_start; c < x_end; ++c, pix >>= 2, ++dst) {
            uint8_t ci = (uint8_t)(pix & 3u);
            if (ci == 0u) continue;
            uint16_t col = colors[ci];
            if (!zero_col_transparent || col != 0u) {
                *dst = col;
            }
        }
    }
}

static void render_frogger_tile_scroll(s31_arcade_t *a, uint16_t *fb_row, int row, int col, uint8_t scroll)
{
    int sub = (int)(scroll & 7u);
    uint16_t addr = (col >= 0) ? arcade_tileaddr[row][col] : arcade_tileaddr[row][0];
    addr = (uint16_t)((addr + ((col < 0) ? 32u : 0u) + ((scroll & ~7u) << 2)) & 1023u);
    const uint16_t *tile = a->rom.tiles[a->ram[0x0800u + addr]];
    int c = a->ram[0x0c00u + 2u * (addr & 31u) + 1u] & 7;
    const uint16_t *colors = a->rom.cmap_4[((c >> 1) & 3) | ((c << 2) & 4)];
    int base_x = col * 8 + sub;

    for (int r = 0; r < 8; ++r) {
        uint16_t pix = tile[r];
        uint16_t *dst_line = fb_row + (size_t)r * S31_ARCADE_WIDTH;
        for (int cx = 0; cx < 8; ++cx, pix >>= 2) {
            int px = base_x + cx;
            if ((pix & 3u) != 0u && px >= 0 && px < (int)S31_ARCADE_WIDTH) {
                dst_line[px] = colors[pix & 3u];
            }
        }
    }
}

static void render_1942_row(s31_arcade_t *a, uint16_t *fb_row, int row)
{
    if (row < 2 || row >= 34) return;

    /* 背景 16x16 卷轴砖块 */
    int adj_row = row + 30;
    int line = (-8 * adj_row + (int)a->m1942_scroll) & 511;
    int yoffset = (16 - line) & 15;
    int lines2draw = yoffset > 8 ? (16 - yoffset) : 8;
    uint16_t addr = (uint16_t)(0x2000u + 32u * (uint16_t)(((line - 1) & 511) / 16) + 1u);
    uint16_t next_addr = (uint16_t)(0x2000u + 32u * (uint16_t)(((line - 17) & 511) / 16) + 1u);

    for (int col = 0; col < 14; ++col) {
        uint8_t attr = a->ram[addr + (uint16_t)col + 16u];
        const uint16_t *colors = a->rom.cmap_1942_bg[a->m1942_palette][attr & 31u];
        uint16_t chr = (uint16_t)(a->ram[addr + (uint16_t)col] + ((attr & 0x80u) << 1));
        const uint32_t *tile = a->rom.tiles_1942_bg[(size_t)((attr >> 5) & 3u) * 512u + chr] + 2 * yoffset;
        int r = 0;
        for (; r < lines2draw; ++r) {
            uint16_t *dst = fb_row + (size_t)r * S31_ARCADE_WIDTH + (size_t)col * 16u;
            uint32_t lo = tile[r * 2], hi = tile[r * 2 + 1];
            for (int c = 0; c < 8; ++c, lo >>= 4) dst[c] = colors[lo & 7u];
            for (int c = 0; c < 8; ++c, hi >>= 4) dst[8 + c] = colors[hi & 7u];
        }
        if (r < 8) {
            attr = a->ram[next_addr + (uint16_t)col + 16u];
            colors = a->rom.cmap_1942_bg[a->m1942_palette][attr & 31u];
            chr = (uint16_t)(a->ram[next_addr + (uint16_t)col] + ((attr & 0x80u) << 1));
            tile = a->rom.tiles_1942_bg[(size_t)((attr >> 5) & 3u) * 512u + chr];
            for (int k = 0; r < 8; ++r, ++k) {
                uint16_t *dst = fb_row + (size_t)r * S31_ARCADE_WIDTH + (size_t)col * 16u;
                uint32_t lo = tile[k * 2], hi = tile[k * 2 + 1];
                for (int c = 0; c < 8; ++c, lo >>= 4) dst[c] = colors[lo & 7u];
                for (int c = 0; c < 8; ++c, hi >>= 4) dst[8 + c] = colors[hi & 7u];
            }
        }
    }

    /* 4bpp 精灵（含左右半屏裁剪标志 0x80 / 0x40） */
    int row_y0 = row * 8;
    for (uint8_t s = 0u; s < a->active_sprites; ++s) {
        const arcade_sprite_t *sp = &a->sprites[s];
        if (sp->y >= row_y0 + 8 || sp->y + 16 <= row_y0) continue;
        const uint32_t *spr = a->rom.sprites_1942[(sp->code + 256u * (sp->flags & 1u)) & 511u];
        const uint16_t *colors = (const uint16_t *)a->rom.cmap_sprite_4 + 16u * (sp->color & 15u);
        int x_min = (sp->flags & 0x40u) ? 113 : 0;
        int x_max = (sp->flags & 0x80u) ? 113 : (int)S31_ARCADE_WIDTH;
        int y0 = sp->y > row_y0 ? sp->y : row_y0;
        int y1 = (sp->y + 16) < (row_y0 + 8) ? (sp->y + 16) : (row_y0 + 8);
        for (int py = y0; py < y1; ++py) {
            const uint32_t *line_words = spr + 2 * (py - sp->y);
            uint16_t *dst = fb_row + (size_t)(py - row_y0) * S31_ARCADE_WIDTH;
            uint32_t lo = line_words[0], hi = line_words[1];
            for (int c = 0; c < 8; ++c, lo >>= 4) {
                int px = sp->x + c;
                if ((lo & 15u) != 15u && px >= x_min && px < x_max) dst[px] = colors[lo & 15u];
            }
            for (int c = 0; c < 8; ++c, hi >>= 4) {
                int px = sp->x + 8 + c;
                if ((hi & 15u) != 15u && px >= x_min && px < x_max) dst[px] = colors[hi & 15u];
            }
        }
    }

    /* 前景字符 */
    for (int col = 0; col < 28; ++col) {
        uint16_t faddr = arcade_tileaddr[35 - row][27 - col];
        uint16_t chr = a->ram[0x1000u + faddr];
        if (chr == 0x30u) continue;
        uint8_t attr = a->ram[0x1400u + faddr];
        if (attr & 0x80u) chr += 256u;
        blit_tile_8x8(fb_row, col, a->rom.fg_tiles[chr & 511u], a->rom.cmap_4[attr & 63u], false);
    }
}

static void render_full_frame(s31_arcade_t *a)
{
    prepare_sprites(a);
    for (int row = 0; row < 36; ++row) {
        uint16_t *fb_row = a->frame + (size_t)row * 8u * S31_ARCADE_WIDTH;
        uint16_t bg = (a->rom.machine == S31_ARCADE_FROGGER && row <= 17) ? 0x0010u : 0x0000u;
        if (bg == 0u) {
            memset(fb_row, 0, sizeof(uint16_t) * S31_ARCADE_WIDTH * 8u);
        } else {
            for (size_t i = 0; i < S31_ARCADE_WIDTH * 8u; ++i) fb_row[i] = bg;
        }

        if (a->rom.machine == S31_ARCADE_PACMAN) {
            for (int col = 0; col < 28; ++col) {
                uint16_t addr = arcade_tileaddr[row][col];
                blit_tile_8x8(fb_row, col, a->rom.tiles[a->ram[addr]],
                              a->rom.cmap_4[a->ram[0x400u + addr] & 63u], false);
            }
            for (uint8_t s = 0u; s < a->active_sprites; ++s) {
                const arcade_sprite_t *sp = &a->sprites[s];
                uint16_t idx = (uint16_t)((sp->flags & 3u) * a->rom.sprite_2bpp_stride + (sp->code & 63u));
                blit_sprite_2bpp_row(fb_row, row, sp, a->rom.sprites_2bpp[idx],
                                     a->rom.cmap_4[sp->color & 63u], true);
            }
        } else if (a->rom.machine == S31_ARCADE_GALAGA) {
            if (a->starcontrol & 0x20u) {
                int sets[2] = {(a->starcontrol & 0x08u) ? 1 : 0, (a->starcontrol & 0x10u) ? 3 : 2};
                for (int si = 0; si < 2; ++si) {
                    const arcade_star_t *st = arcade_galaga_stars[sets[si]];
                    for (int k = 0; k < 63; ++k) {
                        uint16_t sx = (uint16_t)((244u - st[k].x) & 0xffu);
                        int sy = (int)((st[k].y + a->stars_scroll_y) & 0xffu) + 16 - row * 8;
                        if (sy >= 0 && sy < 8 && sx < S31_ARCADE_WIDTH) {
                            fb_row[(size_t)sy * S31_ARCADE_WIDTH + sx] = st[k].col;
                        }
                    }
                }
            }
            for (uint8_t s = 0u; s < a->active_sprites; ++s) {
                const arcade_sprite_t *sp = &a->sprites[s];
                const uint16_t *cols = a->rom.cmap_sprite_4[sp->color & 63u];
                if (cols[0] != 0u) continue;
                uint16_t idx = (uint16_t)((sp->flags & 3u) * a->rom.sprite_2bpp_stride + (sp->code & 127u));
                blit_sprite_2bpp_row(fb_row, row, sp, a->rom.sprites_2bpp[idx], cols, true);
            }
            for (int col = 0; col < 28; ++col) {
                uint16_t addr = arcade_tileaddr[row][col];
                if (a->ram[addr] == 0x24u) continue;
                blit_tile_8x8(fb_row, col, a->rom.tiles[a->ram[addr]],
                              a->rom.cmap_4[a->ram[0x400u + addr] & 63u], false);
            }
        } else if (a->rom.machine == S31_ARCADE_DKONG) {
            if (row >= 2 && row < 34) {
                for (int col = 0; col < 28; ++col) {
                    uint16_t addr = arcade_tileaddr[row][col];
                    uint8_t chr = a->ram[0x1400u + addr];
                    if (chr == 0x10u) continue;
                    blit_tile_8x8(fb_row, col, a->rom.tiles[chr],
                                  a->rom.dkong_cmap[a->colortable_select & 3u][row - 2 + 32 * (col / 4)],
                                  false);
                }
            }
            for (uint8_t s = 0u; s < a->active_sprites; ++s) {
                const arcade_sprite_t *sp = &a->sprites[s];
                uint16_t idx = (uint16_t)((sp->flags & 3u) * a->rom.sprite_2bpp_stride + (sp->code & 127u));
                blit_sprite_2bpp_row(fb_row, row, sp, a->rom.sprites_2bpp[idx],
                                     a->rom.dkong_cmap_sprite[a->colortable_select & 3u][sp->color & 15u],
                                     false);
            }
        } else if (a->rom.machine == S31_ARCADE_FROGGER) {
            if (row >= 2 && row < 34) {
                uint8_t scroll = a->ram[0x0c00u + 2 * (row - 2)];
                scroll = (uint8_t)(((scroll << 4) & 0xf0u) | ((scroll >> 4) & 0x0fu));
                if (scroll == 0u) {
                    for (int col = 0; col < 28; ++col) {
                        uint16_t addr = arcade_tileaddr[row][col];
                        int c = a->ram[0x0c00u + 2 * (addr & 31u) + 1] & 7;
                        blit_tile_8x8(fb_row, col, a->rom.tiles[a->ram[0x0800u + addr]],
                                      a->rom.cmap_4[((c >> 1) & 3) | ((c << 2) & 4)], false);
                    }
                } else {
                    if (scroll & 7u) render_frogger_tile_scroll(a, fb_row, row, -1, scroll);
                    for (int col = 0; col < 28; ++col) render_frogger_tile_scroll(a, fb_row, row, col, scroll);
                }
                for (uint8_t s = 0u; s < a->active_sprites; ++s) {
                    const arcade_sprite_t *sp = &a->sprites[s];
                    uint16_t idx = (uint16_t)((sp->flags & 3u) * a->rom.sprite_2bpp_stride + (sp->code & 63u));
                    blit_sprite_2bpp_row(fb_row, row, sp, a->rom.sprites_2bpp[idx],
                                         a->rom.cmap_4[sp->color & 7u], false);
                }
            }
        } else if (a->rom.machine == S31_ARCADE_DIGDUG) {
            for (int col = 0; col < 28; ++col) {
                uint16_t addr = arcade_tileaddr[row][col];
                uint8_t bg_chr = a->rom.playfield[addr + (a->digdug_video_latch & 3u) * 0x400u];
                const uint16_t *bg_cols = a->rom.cmap_4[(a->digdug_video_latch & 0x30u) + (bg_chr >> 4)];
                const uint16_t *bg_tile = a->rom.tiles[bg_chr];
                uint8_t fg_chr = a->ram[addr];
                const uint16_t *fg_tile = a->rom.fg_tiles[fg_chr & 0x7fu];
                uint16_t fg_col = (a->digdug_video_latch & 4u)
                                      ? a->rom.digdug_direct_cmap[fg_chr & 15u]
                                      : a->rom.digdug_direct_cmap[((fg_chr >> 4) & 0x0eu) | ((fg_chr >> 3) & 2u)];
                uint16_t *ptr = fb_row + col * 8;
                for (int r = 0; r < 8; ++r, ptr += (S31_ARCADE_WIDTH - 8u)) {
                    uint16_t bp = bg_tile[r], fp = fg_tile[r];
                    for (int c = 0; c < 8; ++c, bp >>= 2, fp >>= 2) {
                        if (!(a->digdug_video_latch & 8u)) ptr[c] = bg_cols[bp & 3u];
                        if (fp & 3u) ptr[c] = fg_col;
                    }
                }
            }
            for (uint8_t s = 0u; s < a->active_sprites; ++s) {
                const arcade_sprite_t *sp = &a->sprites[s];
                const uint16_t *cols = a->rom.cmap_sprite_4[sp->color & 63u];
                if (cols[0] != 0u) continue;
                uint16_t idx = (uint16_t)((sp->flags & 3u) * a->rom.sprite_2bpp_stride + (sp->code & 255u));
                blit_sprite_2bpp_row(fb_row, row, sp, a->rom.sprites_2bpp[idx], cols, true);
            }
        } else if (a->rom.machine == S31_ARCADE_1942) {
            render_1942_row(a, fb_row, row);
        }
    }
    a->stars_scroll_y++;
}

/* ==================== 48 kHz 立体声音频合成 ==================== */

static int32_t next_noise(s31_arcade_t *a)
{
    uint32_t x = a->sfx_rng ? a->sfx_rng : 0x12345678u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    a->sfx_rng = x;
    return (int32_t)(x >> 16) - 32768;
}

static void render_frame_audio(s31_arcade_t *a)
{
    s31_arcade_machine_t m = a->rom.machine;
    if (m == S31_ARCADE_PACMAN || m == S31_ARCADE_GALAGA || m == S31_ARCADE_DIGDUG) {
        for (int ch = 0; ch < 3; ++ch) {
            a->wsg_vol[ch] = a->soundregs[ch * 5 + 0x15];
            if (a->wsg_vol[ch]) {
                uint32_t freq = (ch == 0) ? a->soundregs[0x10] : 0u;
                freq += (uint32_t)a->soundregs[ch * 5 + 0x11] << 4;
                freq += (uint32_t)a->soundregs[ch * 5 + 0x12] << 8;
                freq += (uint32_t)a->soundregs[ch * 5 + 0x13] << 12;
                freq += (uint32_t)a->soundregs[ch * 5 + 0x14] << 16;
                a->wsg_freq[ch] = freq;
                uint8_t w = (uint8_t)(a->soundregs[ch * 5 + 0x05] & ((m == S31_ARCADE_GALAGA) ? 7u : 15u));
                if (m == S31_ARCADE_GALAGA) w &= 7u;
                a->wsg_wave[ch] = a->rom.wavetable[w % a->rom.wavetable_count];
            }
        }
    } else if (m == S31_ARCADE_FROGGER || m == S31_ARCADE_1942) {
        int chips = (m == S31_ARCADE_FROGGER) ? 1 : 2;
        for (int ay = 0; ay < chips; ++ay) {
            int off = ay * 16;
            for (int c = 0; c < 3; ++c) {
                a->ay_period[ay][c] = (uint16_t)(a->soundregs[off + 2 * c] +
                                                  256u * (a->soundregs[off + 2 * c + 1] & 15u));
                a->ay_enable[ay][c] = (uint8_t)((((a->soundregs[off + 7] >> c) & 1u) |
                                                 ((a->soundregs[off + 7] >> (c + 2)) & 2u)) ^ 3u);
                a->ay_volume[ay][c] = a->soundregs[off + 8 + c] & 0x0fu;
            }
            a->ay_period[ay][3] = a->soundregs[off + 6] & 0x1fu;
        }
    }

    for (size_t i = 0; i < ARCADE_AUDIO_24K_SAMPLES; ++i) {
        int32_t v = 0;
        if (m == S31_ARCADE_PACMAN || m == S31_ARCADE_GALAGA || m == S31_ARCADE_DIGDUG) {
            for (int ch = 0; ch < 3; ++ch) {
                if (a->wsg_vol[ch] && a->wsg_wave[ch]) {
                    v += (int32_t)a->wsg_vol[ch] * a->wsg_wave[ch][(a->wsg_cnt[ch] >> 13) & 0x1fu];
                }
                a->wsg_cnt[ch] += a->wsg_freq[ch];
            }
            if (m == S31_ARCADE_GALAGA && a->boom_rem > 0u) {
                /* 衰减低通噪声模拟爆炸声 */
                int32_t n = next_noise(a) >> 6;
                a->sfx_lp = (a->sfx_lp * 7 + n) >> 3;
                v += (a->sfx_lp * (int32_t)(a->boom_rem >> 6)) >> 7;
                a->boom_rem--;
            }
            v *= 36;
        } else if (m == S31_ARCADE_FROGGER || m == S31_ARCADE_1942) {
            int chips = (m == S31_ARCADE_FROGGER) ? 1 : 2;
            int16_t ay_inc = (m == S31_ARCADE_FROGGER) ? 9 : 8;
            int32_t ay_vol = (m == S31_ARCADE_FROGGER) ? 11 : 4;
            for (int ay = 0; ay < chips; ++ay) {
                if (a->ay_period[ay][3]) {
                    a->ay_cnt[ay][3] += ay_inc;
                    if (a->ay_cnt[ay][3] > (int16_t)a->ay_period[ay][3]) {
                        a->ay_cnt[ay][3] -= (int16_t)a->ay_period[ay][3];
                        uint32_t rng = a->ay_noise_rng[ay];
                        rng ^= (((rng & 1u) ^ ((rng >> 3) & 1u)) << 17);
                        a->ay_noise_rng[ay] = rng >> 1;
                    }
                }
                for (int c = 0; c < 3; ++c) {
                    if (a->ay_period[ay][c] && a->ay_volume[ay][c] && a->ay_enable[ay][c]) {
                        int bit = 1;
                        if (a->ay_enable[ay][c] & 1u) bit &= (a->ay_toggle[ay][c] > 0) ? 1 : 0;
                        if (a->ay_enable[ay][c] & 2u) bit &= (int)(a->ay_noise_rng[ay] & 1u);
                        if (bit == 0) bit = -1;
                        v += ay_vol * bit * a->ay_volume[ay][c];
                        a->ay_cnt[ay][c] += ay_inc;
                        if (a->ay_cnt[ay][c] > (int16_t)a->ay_period[ay][c]) {
                            a->ay_cnt[ay][c] -= (int16_t)a->ay_period[ay][c];
                            a->ay_toggle[ay][c] = (int8_t)-a->ay_toggle[ay][c];
                        }
                    }
                }
            }
            v *= 32;
        } else if (m == S31_ARCADE_DKONG) {
            /* 8048 DAC (~12 kHz -> 24 kHz 线性保持插值) + 离散逻辑音效程序合成 */
            size_t sub = (i % 128u) / 2u;
            if ((i & 1u) == 0u) {
                if ((i % 128u) == 0u && i > 0u && a->dkong_rptr != a->dkong_wptr) {
                    a->dkong_rptr = (uint8_t)((a->dkong_rptr + 1u) & DKONG_AUDIO_QUEUE_MASK);
                }
                if (a->dkong_rptr != a->dkong_wptr) {
                    a->dk_last_dac = (int16_t)(a->dkong_audio_queue[a->dkong_rptr][sub] * 96);
                } else {
                    a->dk_last_dac = 0;
                }
            }
            v = a->dk_last_dac;
            if (a->dk_walk_rem > 0u) {
                v += ((a->dk_walk_rem & 32u) ? 900 : -900) * (int32_t)a->dk_walk_rem / 1100;
                a->dk_walk_rem--;
            }
            if (a->dk_jump_rem > 0u) {
                a->dk_jump_phase += 200u + (4800u - a->dk_jump_rem) / 8u;
                v += ((a->dk_jump_phase & 0x800u) ? 2400 : -2400) * (int32_t)a->dk_jump_rem / 4800;
                a->dk_jump_rem--;
            }
            if (a->dk_stomp_rem > 0u) {
                a->dk_stomp_phase += 120u + a->dk_stomp_rem / 32u;
                v += ((a->dk_stomp_phase & 0x800u) ? 3200 : -3200) * (int32_t)a->dk_stomp_rem / 4200;
                a->dk_stomp_rem--;
            }
        }
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        a->mono_24k[i] = (int16_t)v;
    }

    if (m == S31_ARCADE_DKONG && a->dkong_rptr != a->dkong_wptr) {
        a->dkong_rptr = (uint8_t)((a->dkong_rptr + 1u) & DKONG_AUDIO_QUEUE_MASK);
    }

    int16_t prev = a->prev_mono_24k;
    for (size_t i = 0; i < ARCADE_AUDIO_24K_SAMPLES; ++i) {
        int16_t cur = a->mono_24k[i];
        int16_t mid = (int16_t)(((int32_t)prev + cur) / 2);
        a->audio[i * 4u + 0u] = mid;
        a->audio[i * 4u + 1u] = mid;
        a->audio[i * 4u + 2u] = cur;
        a->audio[i * 4u + 3u] = cur;
        prev = cur;
    }
    a->prev_mono_24k = prev;
}

/* ==================== 公开适配器生命周期接口 ==================== */

s31_arcade_t *s31_arcade_create(void)
{
    s31_arcade_t *a = (s31_arcade_t *)calloc(1u, sizeof(*a));
    if (!a) return NULL;
    a->ram = (uint8_t *)calloc(1u, S31_ARCADE_RAM_SIZE);
    a->frame = (uint16_t *)calloc((size_t)S31_ARCADE_WIDTH * S31_ARCADE_HEIGHT, sizeof(uint16_t));
    a->audio = (int16_t *)calloc(ARCADE_AUDIO_48K_FRAMES * 2u, sizeof(int16_t));
    if (!a->ram || !a->frame || !a->audio) {
        s31_arcade_destroy(a);
        return NULL;
    }
    return a;
}

int s31_arcade_load_zip(s31_arcade_t *arcade, const char *zip_path)
{
    if (!arcade || !zip_path || arcade->loaded) return -1;
    s31_arcade_machine_t machine = s31_arcade_identify_zip_name(zip_path);
    if (machine == S31_ARCADE_NONE) return -1;
    if (s31_arcade_load_romset(zip_path, machine, &arcade->rom) != 0) return -1;
    reset_machine_state(arcade);
    arcade->loaded = true;
    return 0;
}

s31_arcade_machine_t s31_arcade_machine(const s31_arcade_t *arcade)
{
    return arcade && arcade->loaded ? arcade->rom.machine : S31_ARCADE_NONE;
}

void s31_arcade_set_input(s31_arcade_t *arcade, s31_buttons_t buttons)
{
    if (!arcade) return;
    uint8_t mask = 0u;
    if (buttons & S31_BUTTON_LEFT) mask |= ARCADE_BTN_LEFT;
    if (buttons & S31_BUTTON_RIGHT) mask |= ARCADE_BTN_RIGHT;
    if (buttons & S31_BUTTON_UP) mask |= ARCADE_BTN_UP;
    if (buttons & S31_BUTTON_DOWN) mask |= ARCADE_BTN_DOWN;
    if (buttons & S31_BUTTON_A) mask |= ARCADE_BTN_FIRE;
    if (buttons & S31_BUTTON_B) mask |= ARCADE_BTN_B2;
    if (buttons & S31_BUTTON_START) mask |= ARCADE_BTN_START;
    if (buttons & S31_BUTTON_SELECT) mask |= ARCADE_BTN_COIN;
    arcade->input_mask = mask;
}

void s31_arcade_run_frame(s31_arcade_t *arcade)
{
    if (!arcade || !arcade->loaded) return;
    step_frame_cpus(arcade);
    render_full_frame(arcade);
    s31_board_present_arcade(arcade->frame, S31_ARCADE_WIDTH, S31_ARCADE_HEIGHT);
    render_frame_audio(arcade);
    s31_board_audio_write_arcade(arcade->audio, ARCADE_AUDIO_48K_FRAMES * 2u * sizeof(int16_t));
}

int s31_arcade_load_sram(s31_arcade_t *arcade, const char *path)
{
    (void)path;
    return (arcade && arcade->loaded) ? 0 : -1;
}

int s31_arcade_save_sram(s31_arcade_t *arcade, const char *path)
{
    (void)path;
    return (arcade && arcade->loaded) ? 0 : -1;
}

void s31_arcade_destroy(s31_arcade_t *arcade)
{
    if (!arcade) return;
    s31_arcade_free_romset(&arcade->rom);
    free(arcade->audio);
    free(arcade->frame);
    free(arcade->ram);
    free(arcade);
}
