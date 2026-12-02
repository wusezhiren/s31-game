#include "s31/ngp.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../third_party/race/types.h"
#define RETRO_COMPAT_IMPLEMENTATION
#include "../third_party/race/retro_compat.h"
#include "../third_party/race/race-memory.h"
#include "../third_party/race/tlcs900h.h"
#include "../third_party/race/cz80_support.h"
#include "../third_party/race/graphics.h"
#include "../third_party/race/flash.h"

int tipo_consola, gfx_hacks, m_bIsActive;
char retro_save_directory[3] = "/";
volatile unsigned g_frame_ready;
unsigned short *drawBuffer, *patterns, *tile_table_front, *tile_table_back, *palette_table;
unsigned short *bgTable, *oowTable;
unsigned char *rasterY, *scanlineY, *frame0Pri, *frame1Pri, *color_switch;
unsigned char *sprite_table, *pattern_table, *sprite_palette_numbers, *bw_palette_table;
unsigned char *wndTopLeftX, *wndTopLeftY, *wndSizeX, *wndSizeY;
unsigned char *scrollSpriteX, *scrollSpriteY, *scrollFrontX, *scrollFrontY, *scrollBackX, *scrollBackY;
unsigned char *bgSelect, *oowSelect;
extern int finscan;
int Cz80_allocate_flag_tables(void);
void Cz80_free_flag_tables(void);

struct s31_ngp {
    uint8_t *rom_copy;
    uint16_t *frame;
    int16_t audio[1600];
    uint16_t psg[800], dac[800];
    bool loaded, presented;
};
static s31_ngp_t *active;

__attribute__((weak)) int s31_board_present_ngp(const uint16_t *pixels, uint16_t width, uint16_t height)
{ (void)pixels; (void)width; (void)height; return 0; }
__attribute__((weak)) int s31_board_audio_write_ngp(const int16_t *samples, size_t bytes)
{ (void)samples; (void)bytes; return 0; }

static void map_vdp_tables_full(void)
{
    sprite_table = (unsigned char *)get_address(0x8800);
    pattern_table = (unsigned char *)get_address(0xA000);
    patterns = (unsigned short *)pattern_table;
    tile_table_front = (unsigned short *)get_address(0x9000);
    tile_table_back = (unsigned short *)get_address(0x9800);
    palette_table = (unsigned short *)get_address(0x8200);
    bw_palette_table = (unsigned char *)get_address(0x8100);
    sprite_palette_numbers = (unsigned char *)get_address(0x8C00);
    scanlineY = rasterY = (unsigned char *)get_address(0x8009);
    frame0Pri = (unsigned char *)get_address(0x8000);
    frame1Pri = (unsigned char *)get_address(0x8030);
    wndTopLeftX = (unsigned char *)get_address(0x8002);
    wndTopLeftY = (unsigned char *)get_address(0x8003);
    wndSizeX = (unsigned char *)get_address(0x8004);
    wndSizeY = (unsigned char *)get_address(0x8005);
    scrollSpriteX = (unsigned char *)get_address(0x8020);
    scrollSpriteY = (unsigned char *)get_address(0x8021);
    scrollFrontX = (unsigned char *)get_address(0x8032);
    scrollFrontY = (unsigned char *)get_address(0x8033);
    scrollBackX = (unsigned char *)get_address(0x8034);
    scrollBackY = (unsigned char *)get_address(0x8035);
    bgSelect = (unsigned char *)get_address(0x8118);
    bgTable = (unsigned short *)get_address(0x83E0);
    oowSelect = (unsigned char *)get_address(0x8012);
    oowTable = (unsigned short *)get_address(0x83F0);
    color_switch = (unsigned char *)get_address(0x6F91);
}

s31_ngp_t *s31_ngp_create(void)
{
    if (active) return NULL;
    s31_ngp_t *ngp = calloc(1, sizeof(*ngp));
    if (!ngp) return NULL;
    active = ngp;
    ngp->frame = calloc(160 * 152, sizeof(uint16_t));
    if (!ngp->frame) { s31_ngp_destroy(ngp); return NULL; }
    return ngp;
}

void s31_ngp_destroy(s31_ngp_t *ngp)
{
    if (!ngp) return;
    if (active == ngp) {
        m_bIsActive = 0;
        ngpSoundOff();
        flashShutdown();
        ngp_sound_free();
        ngp_graphics_free();
        tlcs_free_tables();
        Cz80_free_flag_tables();
        ngp_mem_free();
        drawBuffer = NULL;
        ngpInputState = 0;
        active = NULL;
    }
    free(ngp->rom_copy);
    free(ngp->frame);
    free(ngp);
}

int s31_ngp_load_rom(s31_ngp_t *ngp, const uint8_t *data, size_t size, s31_game_platform_t platform)
{
    if (!ngp || active != ngp || ngp->loaded || ngp->rom_copy || !data || size < 64 || size > 4u * 1024u * 1024u ||
        (platform != S31_GAME_NGP && platform != S31_GAME_NGPC)) return -1;
    /* 覆盖整个卡带地址空间，未装载区域保持开总线值，Flash 尾窗也不会越界。 */
    ngp->rom_copy = malloc(4u * 1024u * 1024u);
    if (!ngp->rom_copy) return -1;
    memset(ngp->rom_copy, 0xFF, 4u * 1024u * 1024u);
    memcpy(ngp->rom_copy, data, size);
    ngp_mem_set_rom(ngp->rom_copy, size);
    m_emuInfo.machine = platform == S31_GAME_NGP ? NGP : NGPC;
    m_emuInfo.romSize = (int)size;
    tipo_consola = platform == S31_GAME_NGP ? 1 : 0;
    setFlashSize((unsigned)size);
    if (!ngpSaveBuf || !Cz80_allocate_flag_tables() || !ngp_mem_init() || tlcs_alloc_tables() != 0 ||
        !ngp_sound_allocate_state()) return -1;
    map_vdp_tables_full();
    tlcs_init();
    ngpSoundOff();
    Z80_Init();
    Z80_Reset();
    tlcsMemWriteB(0x6F91, tipo_consola == 1 ? 0 : 0x10);
    tlcsMemWriteB(0x6F87, 1);
    tlcsMemWriteB(0x4000, tlcsMemReadB(0x4000) | 0xC0);
    tlcsMemWriteB(0x6F84, 0x40);
    tlcsMemWriteB(0x6F85, 0);
    tlcsMemWriteB(0x6F86, 0);
    drawBuffer = ngp->frame;
    if (!graphics_init()) return -1;
    if (!*wndSizeX || !*wndSizeY) {
        *wndTopLeftX = *wndTopLeftY = 0;
        *wndSizeX = 160;
        *wndSizeY = 152;
    }
    *bgSelect |= 0x80;
    *frame0Pri |= 0xC0;
    finscan = 198;
    if (ngp_audio_dac_init() != 0) return -1;
    ngp_sound_init(48000);
    m_bIsActive = 1;
    g_frame_ready = 0;
    ngp->loaded = true;
    return 0;
}

void s31_ngp_set_input(s31_ngp_t *ngp, s31_buttons_t buttons)
{
    if (!ngp || ngp != active) return;
    ngpInputState = 0;
    if (buttons & S31_BUTTON_UP) ngpInputState |= 1 << 0;
    if (buttons & S31_BUTTON_DOWN) ngpInputState |= 1 << 1;
    if (buttons & S31_BUTTON_LEFT) ngpInputState |= 1 << 2;
    if (buttons & S31_BUTTON_RIGHT) ngpInputState |= 1 << 3;
    if (buttons & (S31_BUTTON_A | S31_BUTTON_Y)) ngpInputState |= 1 << 4;
    if (buttons & (S31_BUTTON_B | S31_BUTTON_X)) ngpInputState |= 1 << 5;
    s31_buttons_t exit_combo = S31_BUTTON_START | S31_BUTTON_L | S31_BUTTON_R;
    if ((buttons & exit_combo) != exit_combo &&
        !!(buttons & S31_BUTTON_START) != !!(buttons & S31_BUTTON_SELECT)) ngpInputState |= 1 << 6;
}

void s31_ngp_run_frame(s31_ngp_t *ngp)
{
    if (!ngp || active != ngp || !ngp->loaded) return;
    tlcs_execute(6144000 / 60);
    if (!ngp->presented) { printf("NGP first frame: 160x152\n"); ngp->presented = true; }
    s31_board_present_ngp(ngp->frame, 160, 152);
    memset(ngp->dac, 0, sizeof(ngp->dac));
    ngp_sound_update(ngp->psg, sizeof(ngp->psg));
    ngp_dac_update(ngp->dac, sizeof(ngp->dac));
    for (unsigned index = 0; index < 800; ++index) {
        int sample = (int16_t)ngp->psg[index] + (int16_t)ngp->dac[index];
        if (sample > 32767) sample = 32767;
        if (sample < -32768) sample = -32768;
        ngp->audio[index * 2] = ngp->audio[index * 2 + 1] = (int16_t)sample;
    }
    s31_board_audio_write_ngp(ngp->audio, sizeof(ngp->audio));
}

static const uint32_t block_offsets[] = {0, 0x8000, 0xA000, 0xC000, 0x10000};

int s31_ngp_load_sram(s31_ngp_t *ngp, const char *path)
{
    if (!ngp || ngp != active || !ngp->loaded || !path || !ngpSaveBufActive) return -1;
    FILE *file = fopen(path, "rb");
    if (!file) return -1;
    uint32_t magic;
    uint16_t version, count;
    uint8_t *copy = malloc(0x10000);
    bool valid = copy && fread(&magic, 4, 1, file) == 1 && magic == 0x5343474Eu &&
        fread(&version, 2, 1, file) == 1 && version == 1 && fread(&count, 2, 1, file) == 1 && count <= 4;
    unsigned seen = 0;
    if (copy) memcpy(copy, ngpSaveBuf, 0x10000);
    for (unsigned block = 0; valid && block < count; ++block) {
        uint16_t index, reserved;
        uint32_t size;
        valid = fread(&index, 2, 1, file) == 1 && fread(&reserved, 2, 1, file) == 1 &&
            fread(&size, 4, 1, file) == 1 && index < 4 && !(seen & (1u << index)) &&
            size == block_offsets[index + 1] - block_offsets[index];
        if (valid) {
            seen |= 1u << index;
            valid = fread(copy + block_offsets[index], 1, size, file) == size;
        }
    }
    valid = valid && fgetc(file) == EOF;
    fclose(file);
    if (valid) { memcpy(ngpSaveBuf, copy, 0x10000); ngpSaveBufDirty = 0; }
    free(copy);
    return valid ? 0 : -1;
}

int s31_ngp_save_sram(s31_ngp_t *ngp, const char *path)
{
    if (!ngp || ngp != active || !ngp->loaded || !path) return -1;
    if (!ngpSaveBuf || !ngpSaveBufActive || !ngpSaveBufDirty) return 0;
    /* 每次持久化完整窗口，避免后续脏块覆盖导致旧块丢失。 */
    size_t length = strlen(path) + 5;
    char *temporary = malloc(length);
    if (!temporary) return -1;
    snprintf(temporary, length, "%s.tmp", path);
    FILE *file = fopen(temporary, "wb");
    bool valid = file != NULL;
    uint32_t magic = 0x5343474E;
    uint16_t version = 1, count = 4;
    if (valid) valid = fwrite(&magic, 4, 1, file) == 1 && fwrite(&version, 2, 1, file) == 1 && fwrite(&count, 2, 1, file) == 1;
    for (uint16_t index = 0; valid && index < 4; ++index) {
        uint16_t reserved = 0;
        uint32_t size = block_offsets[index + 1] - block_offsets[index];
        valid = fwrite(&index, 2, 1, file) == 1 && fwrite(&reserved, 2, 1, file) == 1 &&
            fwrite(&size, 4, 1, file) == 1 && fwrite(ngpSaveBuf + block_offsets[index], 1, size, file) == size;
    }
    if (file && fclose(file) != 0) valid = false;
    if (valid) valid = rename(temporary, path) == 0;
    if (valid) {
        ngpSaveBufDirty = needToWriteFile = 0;
        memset(blocksDirty, 0, sizeof(blocksDirty));
    } else remove(temporary);
    free(temporary);
    return valid ? 0 : -1;
}
