#include "s31/gba.h"

#include <mgba/core/blip_buf.h>
#include <mgba/core/core.h>
#include <mgba/gba/core.h>
#include <mgba/gba/interface.h>
#include <mgba/internal/gba/gba.h>
#include <mgba/internal/gba/memory.h>
#include <mgba/internal/gba/savedata.h>
#include <mgba-util/vfs.h>

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S31_GBA_CACHE_BYTES (4u * 1024u * 1024u)
#define S31_GBA_AUDIO_MAX_FRAMES 2048u

struct s31_gba {
    struct mCore *core;
    uint16_t *frame;
    int16_t *audio;
    uint8_t *save_buf;
    uint8_t *rom_copy;
    uint32_t gba_keys;
    bool loaded;
};

/* 将 S31 统一按键位图映射为 GBA KEYINPUT 低电平前（高有效位）掩码 */
static uint32_t map_buttons(s31_buttons_t buttons)
{
    uint32_t keys = 0u;
    if (buttons & S31_BUTTON_A) keys |= 1u << 0;
    if (buttons & S31_BUTTON_B) keys |= 1u << 1;
    if (buttons & S31_BUTTON_SELECT) keys |= 1u << 2;
    if (buttons & S31_BUTTON_START) keys |= 1u << 3;
    if (buttons & S31_BUTTON_RIGHT) keys |= 1u << 4;
    if (buttons & S31_BUTTON_LEFT) keys |= 1u << 5;
    if (buttons & S31_BUTTON_UP) keys |= 1u << 6;
    if (buttons & S31_BUTTON_DOWN) keys |= 1u << 7;
    if (buttons & S31_BUTTON_R) keys |= 1u << 8;
    if (buttons & S31_BUTTON_L) keys |= 1u << 9;
    return keys;
}

/* 加载 ROM 后统一完成 HLE BIOS 配置、复位与 128 KiB 存档内存挂载 */
static int gba_post_load(s31_gba_t *gba)
{
    struct GBA *board = (struct GBA *)gba->core->board;
    board->idleOptimization = IDLE_LOOP_REMOVE;
    gba->core->opts.useBios = false;
    gba->core->opts.skipBios = true;
    gba->core->opts.audioBuffers = S31_GBA_AUDIO_MAX_FRAMES;
    gba->core->opts.sampleRate = 48000u;
    gba->core->reloadConfigOption(gba->core, NULL, NULL);
    gba->core->setVideoBuffer(gba->core, gba->frame, GBA_VIDEO_HORIZONTAL_PIXELS);
    gba->core->setAudioBufferSize(gba->core, S31_GBA_AUDIO_MAX_FRAMES);
    gba->core->reset(gba->core);

    memset(gba->save_buf, 0xFF, SIZE_CART_FLASH1M);
    struct VFile *save_vf = VFileFromMemory(gba->save_buf, SIZE_CART_FLASH1M);
    if (!save_vf || !gba->core->loadSave(gba->core, save_vf)) {
        if (save_vf) save_vf->close(save_vf);
        return -1;
    }
    gba->loaded = true;
    return 0;
}

s31_gba_t *s31_gba_create(void)
{
    s31_gba_t *gba = (s31_gba_t *)calloc(1u, sizeof(*gba));
    if (!gba) return NULL;
    gba->frame = (uint16_t *)calloc((size_t)GBA_VIDEO_HORIZONTAL_PIXELS * GBA_VIDEO_VERTICAL_PIXELS, sizeof(uint16_t));
    gba->audio = (int16_t *)calloc(S31_GBA_AUDIO_MAX_FRAMES * 2u, sizeof(int16_t));
    gba->save_buf = (uint8_t *)malloc(SIZE_CART_FLASH1M);
    if (!gba->frame || !gba->audio || !gba->save_buf) {
        s31_gba_destroy(gba);
        return NULL;
    }
    memset(gba->save_buf, 0xFF, SIZE_CART_FLASH1M);
    gba->core = GBACoreCreate();
    if (!gba->core) {
        s31_gba_destroy(gba);
        return NULL;
    }
    mCoreInitConfig(gba->core, NULL);
    if (!gba->core->init(gba->core)) {
        mCoreConfigDeinit(&gba->core->config);
        gba->core->deinit(gba->core);
        gba->core = NULL;
        s31_gba_destroy(gba);
        return NULL;
    }
    return gba;
}

int s31_gba_load_rom(s31_gba_t *gba, const uint8_t *data, size_t size)
{
    if (!gba || !gba->core || !data || size < 192u || size > SIZE_CART0 || gba->loaded) {
        return -1;
    }
    gba->rom_copy = (uint8_t *)malloc(size);
    if (!gba->rom_copy) return -1;
    memcpy(gba->rom_copy, data, size);
    struct VFile *vf = VFileFromMemory(gba->rom_copy, size);
    if (!vf || !gba->core->loadROM(gba->core, vf)) {
        if (vf) vf->close(vf);
        free(gba->rom_copy);
        gba->rom_copy = NULL;
        return -1;
    }
    return gba_post_load(gba);
}

int s31_gba_load_file_with_cache(s31_gba_t *gba, const char *path, size_t max_cache_bytes)
{
    if (!gba || !gba->core || !path || gba->loaded) {
        return -1;
    }
    struct GBA *board = (struct GBA *)gba->core->board;
    if (!GBALoadROMFileCached(board, path, max_cache_bytes)) {
        return -1;
    }
    return gba_post_load(gba);
}

int s31_gba_load_file(s31_gba_t *gba, const char *path)
{
    return s31_gba_load_file_with_cache(gba, path, S31_GBA_CACHE_BYTES);
}

void s31_gba_set_input(s31_gba_t *gba, s31_buttons_t buttons)
{
    if (!gba) return;
    gba->gba_keys = map_buttons(buttons);
}

void s31_gba_run_frame(s31_gba_t *gba)
{
    if (!gba || !gba->core || !gba->loaded) return;
    gba->core->setKeys(gba->core, gba->gba_keys);
    gba->core->runFrame(gba->core);
    s31_board_present_gba(gba->frame, GBA_VIDEO_HORIZONTAL_PIXELS, GBA_VIDEO_VERTICAL_PIXELS);

    blip_t *left = gba->core->getAudioChannel(gba->core, 0);
    blip_t *right = gba->core->getAudioChannel(gba->core, 1);
    if (left && right) {
        int avail = blip_samples_avail(left);
        if (avail > (int)S31_GBA_AUDIO_MAX_FRAMES) {
            avail = (int)S31_GBA_AUDIO_MAX_FRAMES;
        }
        if (avail > 0) {
            int produced = blip_read_samples(left, gba->audio, avail, true);
            blip_read_samples(right, gba->audio + 1, avail, true);
            if (produced > 0) {
                s31_board_audio_write_gba(gba->audio, (size_t)produced * 2u * sizeof(int16_t));
            }
        }
    }
}

int s31_gba_load_sram(s31_gba_t *gba, const char *path)
{
    if (!gba || !gba->core || !gba->loaded || !path) return -1;
    FILE *file = fopen(path, "rb");
    if (!file) return -1;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return -1;
    }
    long len_l = ftell(file);
    rewind(file);
    if (len_l <= 0) {
        fclose(file);
        return -1;
    }
    size_t read_len = (size_t)len_l;
    if (read_len > SIZE_CART_FLASH1M) read_len = SIZE_CART_FLASH1M;
    memset(gba->save_buf, 0xFF, SIZE_CART_FLASH1M);
    if (fread(gba->save_buf, 1u, read_len, file) != read_len) {
        fclose(file);
        return -1;
    }
    fclose(file);

    struct GBA *board = (struct GBA *)gba->core->board;
    if (board->memory.savedata.data) {
        size_t active_len = GBASavedataSize(&board->memory.savedata);
        if (active_len > read_len) active_len = read_len;
        if (active_len > 0u) {
            memcpy(board->memory.savedata.data, gba->save_buf, active_len);
        }
    }
    return 0;
}

int s31_gba_save_sram(s31_gba_t *gba, const char *path)
{
    if (!gba || !gba->core || !gba->loaded || !path) return -1;
    struct GBA *board = (struct GBA *)gba->core->board;
    if (board->memory.savedata.type == SAVEDATA_AUTODETECT ||
        board->memory.savedata.type == SAVEDATA_FORCE_NONE ||
        !board->memory.savedata.data) {
        return 0;
    }
    size_t sav_size = GBASavedataSize(&board->memory.savedata);
    if (sav_size == 0u || sav_size > SIZE_CART_FLASH1M) return 0;

    FILE *file = fopen(path, "wb");
    if (!file) return -1;
    size_t written = fwrite(board->memory.savedata.data, 1u, sav_size, file);
    if (fclose(file) != 0 || written != sav_size) {
        return -1;
    }
    return 0;
}

void s31_gba_destroy(s31_gba_t *gba)
{
    if (!gba) return;
    if (gba->core) {
        mCoreConfigDeinit(&gba->core->config);
        gba->core->deinit(gba->core);
        gba->core = NULL;
    }
    free(gba->rom_copy);
    free(gba->save_buf);
    free(gba->audio);
    free(gba->frame);
    free(gba);
}
