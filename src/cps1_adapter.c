/*
 * CPS1（Capcom Play System 1）模拟器适配层
 * 核心源自 PicoPlus-devel/pico-cps1（GPLv3 / BSD-3-Clause / Musashi MIT），
 * 重构为动态 PSRAM/堆管理、原生小端 RGB565 输出、48 kHz 立体声音频与安全启停生命周期。
 */

#include "s31/cps1.h"
#include "cps1.h"
#include "cps_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifdef ESP_PLATFORM
#include "esp_log.h"
#define CPS1_LOGI(fmt, ...) ESP_LOGI("s31_cps1", fmt, ##__VA_ARGS__)
#define CPS1_LOGW(fmt, ...) ESP_LOGW("s31_cps1", fmt, ##__VA_ARGS__)
#define CPS1_LOGE(fmt, ...) ESP_LOGE("s31_cps1", fmt, ##__VA_ARGS__)
#else
#define CPS1_LOGI(fmt, ...) ((void)0)
#define CPS1_LOGW(fmt, ...) fprintf(stderr, "W s31_cps1: " fmt "\n", ##__VA_ARGS__)
#define CPS1_LOGE(fmt, ...) fprintf(stderr, "E s31_cps1: " fmt "\n", ##__VA_ARGS__)
#endif

_Static_assert(S31_CPS1_PARTS_COUNT == CPS_P_COUNT, "CPS_P_COUNT mismatch");

/* cps1 核心内部目前使用单一静态机器实例，单时刻仅允许一个活跃句柄 */
static bool cps1_instance_active = false;

struct s31_cps1 {
    s31_cps1_callbacks_t callbacks;
    uint16_t *frame_rgb565;
    int16_t *audio_pcm;
    const uint8_t *owned_parts[CPS_P_COUNT];
    uint32_t part_sizes[CPS_P_COUNT];
    bool owns_parts;
    bool loaded;
    bool vertical;
    int set;
    int variant;
    uint8_t controller_buttons;
    uint32_t inputs;
};

static void *cps1_alloc_slow(uint32_t size)
{
    return malloc(size ? size : 1u);
}

static void free_owned_parts(s31_cps1_t *cps1)
{
    if (!cps1) {
        return;
    }
    if (cps1->owns_parts) {
        for (int p = 0; p < CPS_P_COUNT; p++) {
            free((void *)cps1->owned_parts[p]);
            cps1->owned_parts[p] = NULL;
            cps1->part_sizes[p] = 0;
        }
    }
    cps1->owns_parts = false;
}

static void extract_parent_dir(const char *path, char *dir_out, size_t dir_cap)
{
    const char *slash = strrchr(path, '/');
    const char *bslash = strrchr(path, '\\');
    const char *sep = slash > bslash ? slash : bslash;
    if (sep && (size_t)(sep - path) > 0) {
        size_t dlen = (size_t)(sep - path);
        if (dlen >= dir_cap) dlen = dir_cap - 1u;
        memcpy(dir_out, path, dlen);
        dir_out[dlen] = '\0';
    } else if (sep == path) {
        snprintf(dir_out, dir_cap, "/");
    } else {
        snprintf(dir_out, dir_cap, ".");
    }
}

static int start_machine(s31_cps1_t *cps1, int set, int variant,
                         const uint8_t *const parts[CPS_P_COUNT],
                         const uint32_t part_sizes[CPS_P_COUNT])
{
    if (!cps1 || set < 0 || set >= CPS_SET_COUNT ||
        variant < 0 || variant >= cps_sets[set].nvariants) {
        return -1;
    }
    if (!parts[CPS_P_MAIN] || !part_sizes[CPS_P_MAIN] ||
        !parts[CPS_P_GFX] || !part_sizes[CPS_P_GFX]) {
        return -1;
    }

    cps_shutdown(free, free);
    cps_init(CPS_FMT_RGB565, (int)S31_CPS1_AUDIO_RATE);
    if (!cps_reserve(cps1_alloc_slow)) {
        CPS1_LOGE("Out of memory reserving CPS1 workspace");
        cps_shutdown(free, free);
        return -1;
    }
    if (!cps_start((cps_set_id_t)set, variant, parts, part_sizes, NULL, cps1_alloc_slow)) {
        CPS1_LOGE("Failed to start CPS1 set %d variant %d", set, variant);
        cps_shutdown(free, free);
        return -1;
    }

    cps1->set = set;
    cps1->variant = variant;
    cps1->vertical = cps_sets[set].vertical != 0;
    cps1->controller_buttons = cps_sets[set].buttons;
    cps1->inputs = 0;
    cps1->loaded = true;
    return 0;
}

s31_cps1_t *s31_cps1_create(const s31_cps1_callbacks_t *callbacks)
{
    if (cps1_instance_active) {
        CPS1_LOGE("Only one active CPS1 instance is supported");
        return NULL;
    }
    s31_cps1_t *cps1 = (s31_cps1_t *)calloc(1u, sizeof(s31_cps1_t));
    if (!cps1) {
        return NULL;
    }
    cps1->frame_rgb565 = (uint16_t *)calloc(S31_CPS1_WIDTH * S31_CPS1_HEIGHT, sizeof(uint16_t));
    cps1->audio_pcm = (int16_t *)calloc(S31_CPS1_AUDIO_FRAMES * 2u, sizeof(int16_t));
    if (!cps1->frame_rgb565 || !cps1->audio_pcm) {
        free(cps1->audio_pcm);
        free(cps1->frame_rgb565);
        free(cps1);
        return NULL;
    }
    if (callbacks) {
        cps1->callbacks = *callbacks;
    }
    cps1->set = -1;
    cps1_instance_active = true;
    return cps1;
}

void s31_cps1_destroy(s31_cps1_t *cps1)
{
    if (!cps1) {
        return;
    }
    cps_shutdown(free, free);
    free_owned_parts(cps1);
    free(cps1->audio_pcm);
    free(cps1->frame_rgb565);
    free(cps1);
    cps1_instance_active = false;
}

int s31_cps1_load_zip(s31_cps1_t *cps1, const char *zip_path)
{
    if (!cps1 || !zip_path || !*zip_path) {
        return -1;
    }

    int set = -1;
    int variant = -1;
    if (!s31_cps1_probe_zip(zip_path, &set, &variant) || set < 0 || variant < 0) {
        CPS1_LOGE("Unsupported or incomplete CPS1 ZIP: %s", zip_path);
        return -1;
    }

    cps_shutdown(free, free);
    free_owned_parts(cps1);
    cps1->loaded = false;

    char dir[256];
    extract_parent_dir(zip_path, dir, sizeof(dir));

    cps_io_t io;
    s31_cps1_init_stdio_io(&io);

    const uint8_t *parts[CPS_P_COUNT] = {0};
    uint32_t sizes[CPS_P_COUNT] = {0};
    const cps_files_t want = cps_variant_files((cps_set_id_t)set, variant);
    cps_files_t got = cps_load((cps_set_id_t)set, variant, &io, dir,
                               cps1_alloc_slow, free, parts, sizes);

    if (got != want) {
        const cps_files_t want_nodsp = cps_parts_files(
            (cps_set_id_t)set, variant, ((1u << CPS_P_COUNT) - 1u) & ~(1u << CPS_P_DSP));
        if (cps_sets[set].hw[variant].qsound && want_nodsp && (got & want_nodsp) == want_nodsp) {
            /* cps_load 未命中完整掩码时会自动释放已分配缓冲，此处跳过 DSP ROM 重新装载 */
            memset(parts, 0, sizeof(parts));
            memset(sizes, 0, sizeof(sizes));
            got = cps_load_parts((cps_set_id_t)set, variant, &io, dir, cps1_alloc_slow, free,
                                 ((1u << CPS_P_COUNT) - 1u) & ~(1u << CPS_P_DSP), parts, sizes);
            if (got == want_nodsp) {
                CPS1_LOGW("QSound DSP ROM missing (dl-1425.bin), running with muted QSound");
            } else {
                got = 0;
            }
        } else {
            got = 0;
        }
        if (got == 0) {
            CPS1_LOGE("Failed to load ROM files for %s", cps_sets[set].title);
            return -1;
        }
    }

    for (int p = 0; p < CPS_P_COUNT; p++) {
        cps1->owned_parts[p] = parts[p];
        cps1->part_sizes[p] = sizes[p];
    }
    cps1->owns_parts = true;

    if (start_machine(cps1, set, variant, cps1->owned_parts, cps1->part_sizes) != 0) {
        free_owned_parts(cps1);
        return -1;
    }

    CPS1_LOGI("Loaded CPS1 set '%s' (%s)%s",
              cps_sets[set].title,
              cps_sets[set].variant_set[variant],
              cps_qsound_dsp_muted() ? " [DSP muted]" : "");
    return 0;
}

int s31_cps1_load_parts(s31_cps1_t *cps1, int set, int variant,
                        const uint8_t *const parts[S31_CPS1_PARTS_COUNT],
                        const uint32_t part_sizes[S31_CPS1_PARTS_COUNT])
{
    if (!cps1 || !parts || !part_sizes) {
        return -1;
    }
    cps_shutdown(free, free);
    free_owned_parts(cps1);
    cps1->loaded = false;
    return start_machine(cps1, set, variant, parts, part_sizes);
}

void s31_cps1_reset(s31_cps1_t *cps1)
{
    if (!cps1 || !cps1->loaded) {
        return;
    }
    cps_reset();
    cps_sound_reset();
}

void s31_cps1_set_buttons(s31_cps1_t *cps1, s31_buttons_t s31_buttons)
{
    if (!cps1) {
        return;
    }
    uint32_t in = 0;
    if (s31_buttons & S31_BUTTON_UP)     in |= CPS_IN_UP;
    if (s31_buttons & S31_BUTTON_DOWN)   in |= CPS_IN_DOWN;
    if (s31_buttons & S31_BUTTON_LEFT)   in |= CPS_IN_LEFT;
    if (s31_buttons & S31_BUTTON_RIGHT)  in |= CPS_IN_RIGHT;
    if (s31_buttons & S31_BUTTON_A)      in |= CPS_IN_B1;
    if (s31_buttons & S31_BUTTON_B)      in |= CPS_IN_B2;
    if (s31_buttons & S31_BUTTON_X)      in |= CPS_IN_B3;
    if (s31_buttons & S31_BUTTON_Y) {
        if (cps1->controller_buttons == 4 && cps_m.hw && !cps_m.six_buttons && !cps_m.changer) {
            in |= CPS_IN_B4;
        } else {
            in |= CPS_IN_X4;
        }
    }
    if (s31_buttons & S31_BUTTON_L)      in |= CPS_IN_X5;
    if (s31_buttons & S31_BUTTON_R)      in |= CPS_IN_X6;
    if (s31_buttons & S31_BUTTON_SELECT) in |= CPS_IN_COIN1;
    if (s31_buttons & S31_BUTTON_START)  in |= CPS_IN_START1;
    cps1->inputs = in;
}

int s31_cps1_step_frame(s31_cps1_t *cps1)
{
    if (!cps1 || !cps1->loaded) {
        return -1;
    }

    cps_run_frame(cps1->inputs);

    const cps_event_t *events = NULL;
    const int nevents = cps_take_events(&events);
    cps_sound_frame(events, nevents, cps1->audio_pcm, (int)S31_CPS1_AUDIO_FRAMES);

    cps_render_begin();
    uint16_t out_w = (uint16_t)S31_CPS1_WIDTH;
    uint16_t out_h = (uint16_t)S31_CPS1_HEIGHT;
    if (cps1->vertical) {
        out_w = (uint16_t)S31_CPS1_V_WIDTH;
        out_h = (uint16_t)S31_CPS1_V_HEIGHT;
        cps_render_view(CPS_VIEW_UPRIGHT, cps1->frame_rgb565, (int)out_w, 0, (int)out_h);
    } else {
        cps_render_rows(cps1->frame_rgb565, (int)out_w, 0, (int)out_h);
    }

    if (cps1->callbacks.present_frame) {
        if (cps1->callbacks.present_frame(cps1->frame_rgb565, out_w, out_h, cps1->callbacks.ctx) != 0) {
            return -1;
        }
    }
    if (cps1->callbacks.write_audio) {
        if (cps1->callbacks.write_audio(cps1->audio_pcm,
                                        S31_CPS1_AUDIO_FRAMES * 2u * sizeof(int16_t),
                                        cps1->callbacks.ctx) != 0) {
            return -1;
        }
    }
    return 0;
}

int s31_cps1_load_backup(s31_cps1_t *cps1, const uint8_t *data, size_t size)
{
    if (!cps1 || !cps1->loaded || !data) {
        return -1;
    }
    uint32_t expected = cps_backup_bytes();
    if (expected == 0 || size < expected) {
        return -1;
    }
    cps_backup_put(data, 0, expected);
    cps_backup_loaded();
    return 0;
}

size_t s31_cps1_save_backup(const s31_cps1_t *cps1, uint8_t *data, size_t capacity)
{
    if (!cps1 || !cps1->loaded || !data) {
        return 0;
    }
    uint32_t bytes = cps_backup_bytes();
    if (bytes == 0 || capacity < bytes) {
        return 0;
    }
    cps_backup_get(data, 0, bytes);
    return (size_t)bytes;
}

bool s31_cps1_backup_dirty(s31_cps1_t *cps1)
{
    if (!cps1 || !cps1->loaded) {
        return false;
    }
    return cps_backup_changed() != 0;
}

size_t s31_cps1_backup_size(const s31_cps1_t *cps1)
{
    if (!cps1 || !cps1->loaded) {
        return 0;
    }
    return (size_t)cps_backup_bytes();
}

void s31_cps1_video_dimensions(const s31_cps1_t *cps1, uint16_t *width, uint16_t *height)
{
    const bool vert = cps1 && cps1->vertical;
    if (width) *width = vert ? (uint16_t)S31_CPS1_V_WIDTH : (uint16_t)S31_CPS1_WIDTH;
    if (height) *height = vert ? (uint16_t)S31_CPS1_V_HEIGHT : (uint16_t)S31_CPS1_HEIGHT;
}

bool s31_cps1_is_vertical(const s31_cps1_t *cps1)
{
    return cps1 ? cps1->vertical : false;
}

const char *s31_cps1_set_name(const s31_cps1_t *cps1)
{
    if (!cps1 || !cps1->loaded || cps1->set < 0 || cps1->set >= CPS_SET_COUNT) {
        return "";
    }
    return cps_sets[cps1->set].title;
}
