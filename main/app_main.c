#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "s31_board_idf.h"
#include "s31_serial_upload.h"
#include "s31/config.h"
#include "s31/gamepad.h"
#include "s31/game_catalog.h"
#include "s31/save_path.h"
#include "s31/nes.h"
#include "s31/gb.h"
#include "s31/sms.h"
#include "s31/pce.h"
#include "s31/md.h"
#include "s31/ws.h"
#include "s31/ngp.h"
#include "s31/a7800.h"
#include "s31/lynx.h"
#include "s31/snes.h"
#include "s31/a2600.h"
#include "s31/vectrex.h"
#include "s31/gw.h"
#include "s31/gba.h"
#include "s31/arcade.h"
#include "s31/cps1.h"

extern esp_err_t s31_bt_gamepad_init(void);
extern esp_err_t s31_usb_gamepad_init(void);

typedef enum { APP_CATALOG, APP_RUNNING, APP_PAUSED } app_mode_t;
typedef enum { CORE_NONE, CORE_NES, CORE_GB, CORE_SMS, CORE_PCE, CORE_MD, CORE_WS, CORE_NGP, CORE_A7800, CORE_LYNX, CORE_SNES, CORE_A2600, CORE_VECTREX, CORE_GW, CORE_GBA, CORE_ARCADE, CORE_CPS1 } core_type_t;
static const char *TAG = "s31_game";
/* 目录约 200KB，放入 PSRAM BSS 释放内部 SRAM，仅主任务访问且不在 ISR 中使用 */
EXT_RAM_BSS_ATTR static s31_game_catalog_t catalog;
EXT_RAM_BSS_ATTR static uint16_t filtered_indices[S31_GAME_CATALOG_MAX];
static size_t filtered_count;
static s31_catalog_search_t search_state;
static s31_nes_t *active_nes;
static s31_gb_t *active_gb;
static s31_sms_t *active_sms;
static s31_pce_t *active_pce;
static s31_md_t *active_md;
static s31_ws_t *active_ws;
static s31_ngp_t *active_ngp;
static s31_a7800_t *active_a7800;
static s31_lynx_t *active_lynx;
static s31_snes_t *active_snes;
static s31_a2600_t *active_a2600;
static s31_vectrex_t *active_vectrex;
static s31_gw_t *active_gw;
static s31_gba_t *active_gba;
static s31_arcade_t *active_arcade;
static s31_cps1_t *active_cps1;
static volatile bool extra_frame_running;
static core_type_t active_core;
static volatile s31_buttons_t input_buttons;
static volatile bool nes_task_running;
static volatile bool serial_upload_finished;
static volatile bool serial_command_pending;
static bool catalog_input_armed;
static size_t selected;
static size_t catalog_first;
static s31_game_nav_repeat_t nav_repeat;
static char active_save_path[320];
static char serial_upload_name[96];
static char serial_command_name[96];
static char serial_command_action[8];
static volatile app_mode_t mode = APP_CATALOG;
static int start_selected_game(void);
static int start_catalog_entry(size_t raw_index);
static void refresh_catalog(const char *status);
static bool is_arcade_core(core_type_t core)
{
    return core == CORE_ARCADE || core == CORE_CPS1;
}
static portMUX_TYPE touch_lock = portMUX_INITIALIZER_UNLOCKED;
static struct {
    int32_t x0, y0, x, y;
    bool down, pending;
    unsigned id;
} touch;

static void apply_catalog_filter(void)
{
    filtered_count = s31_game_catalog_filter(&catalog, search_state.query, filtered_indices, S31_GAME_CATALOG_MAX);
    if (selected >= filtered_count) selected = filtered_count ? filtered_count - 1 : 0;
    size_t rows = search_state.active ? 4 : 10;
    size_t max_first = filtered_count > rows ? filtered_count - rows : 0;
    if (catalog_first > max_first) catalog_first = max_first;
    if (selected < catalog_first) catalog_first = selected;
    if (selected >= catalog_first + rows) catalog_first = selected - rows + 1;
}

static void show_catalog(const char *status)
{
    s31_board_show_catalog_view(&catalog, filtered_indices, filtered_count, catalog_first, selected, &search_state, status);
}

static void apply_search_action(s31_search_action_t action)
{
    if (action == S31_SEARCH_ACT_CHANGED) selected = catalog_first = 0;
    apply_catalog_filter();
    show_catalog(NULL);
}

static void on_touch(int32_t x, int32_t y, bool down, void *context)
{
    (void)context;
    portENTER_CRITICAL(&touch_lock);
    if (down && !touch.down) {
        touch.x0 = x;
        touch.y0 = y;
        ++touch.id;
    }
    touch.x = x;
    touch.y = y;
    touch.down = down;
    touch.pending = true;
    portEXIT_CRITICAL(&touch_lock);
}

static void handle_touch(void)
{
    static unsigned gesture_id;
    static size_t drag_first;
    static bool dragging;
    portENTER_CRITICAL(&touch_lock);
    typeof(touch) sample = touch;
    touch.pending = false;
    portEXIT_CRITICAL(&touch_lock);
    if (!sample.pending) return;
    if (gesture_id != sample.id) {
        gesture_id = sample.id;
        drag_first = catalog_first;
        dragging = false;
    }
    int32_t dx = sample.x - sample.x0;
    int32_t dy = sample.y - sample.y0;
    if (mode == APP_RUNNING || mode == APP_PAUSED) {
        if (sample.down) return;
        if (sample.x0 < 266 && abs(dy) >= 40 && abs(dy) > abs(dx)) {
            static int brightness = 100;
            brightness += dy < 0 ? 5 : -5;
            if (brightness < 10) brightness = 10;
            if (brightness > 100) brightness = 100;
            s31_board_set_brightness(brightness);
        } else if (sample.x0 >= 534 && abs(dy) >= 40 && abs(dy) > abs(dx)) {
            static int volume = 100;
            volume += dy < 0 ? 5 : -5;
            if (volume < 0) volume = 0;
            if (volume > 100) volume = 100;
            s31_board_set_volume(volume);
        }
        return;
    }
    if (s31_serial_upload_active()) return;
    if (sample.x0 >= 244 && sample.x0 <= 534 && sample.y0 >= 18 && sample.y0 <= 74) {
        if (!sample.down && abs(dx) < 12 && abs(dy) < 12) {
            if (sample.x0 >= 476 && search_state.query[0]) {
                s31_catalog_search_clear(&search_state);
                apply_search_action(S31_SEARCH_ACT_CHANGED);
            } else {
                search_state.active = !search_state.active;
                apply_search_action(S31_SEARCH_ACT_NONE);
            }
        }
        return;
    }
    if (search_state.active) {
        if (sample.down || abs(dx) >= 12 || abs(dy) >= 12) return;
        int key = s31_catalog_search_hit_key(sample.x0, sample.y0);
        if (key >= 0) {
            search_state.cursor_key = (uint8_t)key;
            apply_search_action(s31_catalog_search_press_key(&search_state, (uint8_t)key));
        } else if (sample.x0 >= 24 && sample.x0 < 776 && sample.y0 >= 82 && sample.y0 < 218 &&
                   (sample.y0 - 82) % 34 < 30) {
            size_t row = (size_t)((sample.y0 - 82) / 34);
            if (catalog_first + row < filtered_count) {
                selected = catalog_first + row;
                search_state.active = false;
                apply_catalog_filter();
                int result = start_selected_game();
                if (result == -3) refresh_catalog("rescan");
                else if (result) show_catalog("unsupported or load failed");
            }
        }
        return;
    }
    if (dragging || (abs(dy) >= 24 && abs(dy) > abs(dx))) {
        dragging = true;
        int first = (int)drag_first - dy / 34;
        int max_first = filtered_count > 10 ? (int)filtered_count - 10 : 0;
        if (first < 0) first = 0;
        if (first > max_first) first = max_first;
        if (catalog_first != (size_t)first) {
            catalog_first = (size_t)first;
            /* 拖动滚动时同步保持选中项位于当前可视范围内，避免状态错位 */
            if (selected < catalog_first) selected = catalog_first;
            else if (filtered_count && selected >= catalog_first + 10) {
                size_t last_visible = catalog_first + 9;
                selected = last_visible < filtered_count ? last_visible : filtered_count - 1;
            }
            show_catalog(NULL);
        }
        return;
    }
    if (sample.down) return;
    if (abs(dx) >= 40 && abs(dx) > abs(dy)) {
        /* 触摸翻页严格钳位在首末页之间，到头停住不循环回绕 */
        size_t max_first = filtered_count > 10 ? filtered_count - 10 : 0;
        int next_first = (int)catalog_first + (dx < 0 ? 10 : -10);
        if (next_first < 0) next_first = 0;
        if (next_first > (int)max_first) next_first = (int)max_first;
        if ((size_t)next_first != catalog_first || selected != (size_t)next_first) {
            selected = catalog_first = (size_t)next_first;
            ESP_LOGI(TAG, "touch page=%u selected=%u", (unsigned)(selected / 10 + 1), (unsigned)(selected + 1));
            show_catalog(NULL);
        }
    } else if (abs(dx) < 12 && abs(dy) < 12 && sample.x0 >= 24 && sample.x0 < 776 &&
               sample.y0 >= 82 && sample.y0 < 422 && (sample.y0 - 82) % 34 < 30) {
        size_t row = (size_t)((sample.y0 - 82) / 34);
        if (catalog_first + row < filtered_count) {
            selected = catalog_first + row;
            int result = start_selected_game();
            if (result == -3) refresh_catalog("rescan");
            else if (result) show_catalog("unsupported or load failed");
        }
    }
}

static bool serial_upload_allowed(void *context)
{
    (void)context;
    return mode == APP_CATALOG;
}

static void serial_upload_complete(const char *filename, void *context)
{
    (void)context;
    snprintf(serial_upload_name, sizeof(serial_upload_name), "%s", filename);
    serial_upload_finished = true;
}

static void serial_command_received(const char *command, const char *argument, void *context)
{
    (void)context;
    if (serial_command_pending) {
        s31_serial_reply("CMD ERR BUSY");
        return;
    }
    snprintf(serial_command_action, sizeof(serial_command_action), "%s", command);
    snprintf(serial_command_name, sizeof(serial_command_name), "%s", argument ? argument : "");
    serial_command_pending = true;
}

static void on_key(int key, bool down, void *context)
{
    (void)context;
    s31_buttons_t button = key == 0 ? S31_BUTTON_A : key == 1 ? S31_BUTTON_B :
                           key == 2 ? S31_BUTTON_UP : S31_BUTTON_DOWN;
    if (down) input_buttons |= button; else input_buttons &= ~button;
}

static void on_gamepad(const s31_gamepad_state_t *state, void *context)
{
    (void)context;
    input_buttons = state->connected ? state->buttons : 0;
}

static void nes_task(void *arg)
{
    (void)arg;
    nes_task_running = true;
    vTaskDelay(pdMS_TO_TICKS(50));
    s31_nes_run(active_nes);
    nes_task_running = false;
    vTaskDelete(NULL);
}

/* 统一微秒级帧节拍，原生帧率独立设置并定期让出处理器。 */
static void pace_frame_us(int64_t *next_frame_us, int64_t *last_yield_us, int64_t period_us)
{
    *next_frame_us += period_us;
    int64_t now_us = esp_timer_get_time();
    int64_t remain_us = *next_frame_us - now_us;
    if (remain_us >= 1000) {
        vTaskDelay(pdMS_TO_TICKS((uint32_t)(remain_us / 1000)));
        *last_yield_us = esp_timer_get_time();
    } else {
        if (remain_us < -2 * period_us) {
            *next_frame_us = now_us;
        }
        if (now_us - *last_yield_us >= 100000) {
            vTaskDelay(1);
            *last_yield_us = esp_timer_get_time();
        }
    }
}

static void pace_60hz_frame(int64_t *next_frame_us, int64_t *last_yield_us)
{
    pace_frame_us(next_frame_us, last_yield_us, 16667);
}

static void gb_task(void *arg)
{
    (void)arg;
    nes_task_running = true;
    vTaskDelay(pdMS_TO_TICKS(50));
    int64_t next_frame_us = esp_timer_get_time();
    int64_t last_yield_us = next_frame_us;
    while (active_gb && mode != APP_CATALOG) {
        if (mode == APP_RUNNING) {
            s31_gb_run_frame(active_gb);
            pace_60hz_frame(&next_frame_us, &last_yield_us);
        } else {
            vTaskDelay(pdMS_TO_TICKS(20));
            next_frame_us = esp_timer_get_time();
            last_yield_us = next_frame_us;
        }
    }
    nes_task_running = false;
    vTaskDelete(NULL);
}

static void sms_task(void *arg)
{
    (void)arg;
    nes_task_running = true;
    vTaskDelay(pdMS_TO_TICKS(50));
    int64_t next_frame_us = esp_timer_get_time();
    int64_t last_yield_us = next_frame_us;
    while (active_sms && mode != APP_CATALOG) {
        if (mode == APP_RUNNING) {
            s31_sms_run_frame(active_sms);
            pace_60hz_frame(&next_frame_us, &last_yield_us);
        } else {
            vTaskDelay(pdMS_TO_TICKS(20));
            next_frame_us = esp_timer_get_time();
            last_yield_us = next_frame_us;
        }
    }
    nes_task_running = false;
    vTaskDelete(NULL);
}

static void pce_task(void *arg)
{
    (void)arg;
    nes_task_running = true;
    vTaskDelay(pdMS_TO_TICKS(50));
    int64_t next_frame_us = esp_timer_get_time();
    int64_t last_yield_us = next_frame_us;
    while (active_pce && mode != APP_CATALOG) {
        if (mode == APP_RUNNING) {
            s31_pce_run_frame(active_pce);
            pace_60hz_frame(&next_frame_us, &last_yield_us);
        } else {
            vTaskDelay(pdMS_TO_TICKS(20));
            next_frame_us = esp_timer_get_time();
            last_yield_us = next_frame_us;
        }
    }
    nes_task_running = false;
    vTaskDelete(NULL);
}

static void md_task(void *arg)
{
    (void)arg;
    nes_task_running = true;
    vTaskDelay(pdMS_TO_TICKS(50));
    int64_t next_frame_us = esp_timer_get_time();
    int64_t last_yield_us = next_frame_us;
    while (active_md && mode != APP_CATALOG) {
        if (mode == APP_RUNNING) {
            s31_md_run_frame(active_md);
            pace_60hz_frame(&next_frame_us, &last_yield_us);
        } else {
            vTaskDelay(pdMS_TO_TICKS(20));
            next_frame_us = esp_timer_get_time();
            last_yield_us = next_frame_us;
        }
    }
    nes_task_running = false;
    vTaskDelete(NULL);
}

static const char *CATALOG_CACHE_PATH = "/sdcard/roms/.s31-catalog.bin";

static void refresh_catalog_opts(const char *status, bool use_cache)
{
    int64_t t0 = esp_timer_get_time();
    bool from_cache = false;
    int count = -1;
    if (use_cache) {
        count = s31_game_catalog_load_cache(CATALOG_CACHE_PATH, &catalog);
        if (count > 0) from_cache = true;
    }
    if (!from_cache) {
        count = s31_game_catalog_scan(s31_board_rom_root(), &catalog);
        if (count > 0) s31_game_catalog_save_cache(CATALOG_CACHE_PATH, &catalog);
    }
    size_t supported = 0;
    for (size_t i = 0; i < catalog.count; ++i) supported += catalog.entries[i].supported ? 1u : 0u;
    apply_catalog_filter();
    int64_t elapsed_ms = (esp_timer_get_time() - t0) / 1000;
    ESP_LOGI(TAG, "game catalog: %d entries, %u supported, %u unsupported (%s in %lld ms)", count,
             (unsigned)supported, (unsigned)(catalog.count - supported),
             from_cache ? "cache" : "scan", (long long)elapsed_ms);
    show_catalog(status);
}

static void refresh_catalog(const char *status)
{
    refresh_catalog_opts(status, false);
}

static int start_selected_game(void)
{
    if (selected >= filtered_count) return -1;
    return start_catalog_entry(filtered_indices[selected]);
}

static void ws_task(void *arg)
{
    (void)arg;
    nes_task_running = true;
    int64_t next_frame_us = esp_timer_get_time();
    int64_t last_yield_us = next_frame_us;
    while (active_ws && mode != APP_CATALOG) {
        extra_frame_running = true;
        if (mode == APP_RUNNING) {
            s31_ws_run_frame(active_ws);
            extra_frame_running = false;
            pace_frame_us(&next_frame_us, &last_yield_us, 13250);
        } else {
            extra_frame_running = false;
            vTaskDelay(pdMS_TO_TICKS(20));
            next_frame_us = last_yield_us = esp_timer_get_time();
        }
    }
    extra_frame_running = false;
    nes_task_running = false;
    vTaskDelete(NULL);
}

static void ngp_task(void *arg)
{
    (void)arg;
    nes_task_running = true;
    int64_t next_frame_us = esp_timer_get_time();
    int64_t last_yield_us = next_frame_us;
    while (active_ngp && mode != APP_CATALOG) {
        extra_frame_running = true;
        if (mode == APP_RUNNING) {
            s31_ngp_run_frame(active_ngp);
            extra_frame_running = false;
            pace_frame_us(&next_frame_us, &last_yield_us, 16667);
        } else {
            extra_frame_running = false;
            vTaskDelay(pdMS_TO_TICKS(20));
            next_frame_us = last_yield_us = esp_timer_get_time();
        }
    }
    extra_frame_running = false;
    nes_task_running = false;
    vTaskDelete(NULL);
}

static void a7800_task(void *arg)
{
    (void)arg;
    nes_task_running = true;
    int64_t next_frame_us = esp_timer_get_time();
    int64_t last_yield_us = next_frame_us;
    while (active_a7800 && mode != APP_CATALOG) {
        extra_frame_running = true;
        if (mode == APP_RUNNING) {
            s31_a7800_run_frame(active_a7800);
            extra_frame_running = false;
            pace_frame_us(&next_frame_us, &last_yield_us, s31_a7800_frame_period_us(active_a7800));
        } else {
            extra_frame_running = false;
            vTaskDelay(pdMS_TO_TICKS(20));
            next_frame_us = last_yield_us = esp_timer_get_time();
        }
    }
    extra_frame_running = false;
    nes_task_running = false;
    vTaskDelete(NULL);
}

static void lynx_task(void *arg)
{
    (void)arg;
    nes_task_running = true;
    int64_t next_frame_us = esp_timer_get_time();
    int64_t last_yield_us = next_frame_us;
    while (active_lynx && mode != APP_CATALOG) {
        extra_frame_running = true;
        if (mode == APP_RUNNING) {
            s31_lynx_run_frame(active_lynx);
            extra_frame_running = false;
            pace_frame_us(&next_frame_us, &last_yield_us, 16667);
        } else {
            extra_frame_running = false;
            vTaskDelay(pdMS_TO_TICKS(20));
            next_frame_us = last_yield_us = esp_timer_get_time();
        }
    }
    extra_frame_running = false;
    nes_task_running = false;
    vTaskDelete(NULL);
}

static void snes_task(void *arg)
{
    (void)arg;
    nes_task_running = true;
    int64_t next_frame_us = esp_timer_get_time();
    int64_t last_yield_us = next_frame_us;
    while (active_snes && mode != APP_CATALOG) {
        extra_frame_running = true;
        if (mode == APP_RUNNING) {
            s31_snes_run_frame(active_snes);
            extra_frame_running = false;
            pace_frame_us(&next_frame_us, &last_yield_us, s31_snes_fps(active_snes) == 50 ? 20000 : 16667);
        } else {
            extra_frame_running = false;
            vTaskDelay(pdMS_TO_TICKS(20));
            next_frame_us = last_yield_us = esp_timer_get_time();
        }
    }
    extra_frame_running = false;
    nes_task_running = false;
    vTaskDelete(NULL);
}

static void a2600_task(void *arg)
{
    (void)arg;
    nes_task_running = true;
    int64_t next_frame_us = esp_timer_get_time();
    int64_t last_yield_us = next_frame_us;
    while (active_a2600 && mode != APP_CATALOG) {
        extra_frame_running = true;
        if (mode == APP_RUNNING) {
            s31_a2600_run_frame(active_a2600);
            extra_frame_running = false;
            pace_frame_us(&next_frame_us, &last_yield_us, s31_a2600_frame_period_us(active_a2600));
        } else {
            extra_frame_running = false;
            vTaskDelay(pdMS_TO_TICKS(20));
            next_frame_us = last_yield_us = esp_timer_get_time();
        }
    }
    extra_frame_running = false;
    nes_task_running = false;
    vTaskDelete(NULL);
}

static void vectrex_task(void *arg)
{
    (void)arg;
    nes_task_running = true;
    int64_t next_frame_us = esp_timer_get_time();
    int64_t last_yield_us = next_frame_us;
    while (active_vectrex && mode != APP_CATALOG) {
        extra_frame_running = true;
        if (mode == APP_RUNNING) {
            s31_vectrex_run_frame(active_vectrex);
            extra_frame_running = false;
            pace_frame_us(&next_frame_us, &last_yield_us, s31_vectrex_frame_period_us(active_vectrex));
        } else {
            extra_frame_running = false;
            vTaskDelay(pdMS_TO_TICKS(20));
            next_frame_us = last_yield_us = esp_timer_get_time();
        }
    }
    extra_frame_running = false;
    nes_task_running = false;
    vTaskDelete(NULL);
}

static void gw_task(void *arg)
{
    (void)arg;
    nes_task_running = true;
    int64_t next_frame_us = esp_timer_get_time();
    int64_t last_yield_us = next_frame_us;
    while (active_gw && mode != APP_CATALOG) {
        extra_frame_running = true;
        if (mode == APP_RUNNING) {
            s31_gw_run_frame(active_gw);
            extra_frame_running = false;
            pace_frame_us(&next_frame_us, &last_yield_us, s31_gw_frame_period_us(active_gw));
        } else {
            extra_frame_running = false;
            vTaskDelay(pdMS_TO_TICKS(20));
            next_frame_us = last_yield_us = esp_timer_get_time();
        }
    }
    extra_frame_running = false;
    nes_task_running = false;
    vTaskDelete(NULL);
}

static void gba_task(void *arg)
{
    (void)arg;
    nes_task_running = true;
    int64_t next_frame_us = esp_timer_get_time();
    int64_t last_yield_us = next_frame_us;
    while (active_gba && mode != APP_CATALOG) {
        extra_frame_running = true;
        if (mode == APP_RUNNING) {
            s31_gba_run_frame(active_gba);
            extra_frame_running = false;
            /* GBA 原生刷新率为 59.7275 Hz（每帧约 16742 us） */
            pace_frame_us(&next_frame_us, &last_yield_us, 16742);
        } else {
            extra_frame_running = false;
            vTaskDelay(pdMS_TO_TICKS(20));
            next_frame_us = last_yield_us = esp_timer_get_time();
        }
    }
    extra_frame_running = false;
    nes_task_running = false;
    vTaskDelete(NULL);
}

static void arcade_task(void *arg)
{
    (void)arg;
    nes_task_running = true;
    int64_t next_frame_us = esp_timer_get_time();
    int64_t last_yield_us = next_frame_us;
    while (active_arcade && mode != APP_CATALOG) {
        extra_frame_running = true;
        if (mode == APP_RUNNING) {
            s31_arcade_run_frame(active_arcade);
            extra_frame_running = false;
            pace_frame_us(&next_frame_us, &last_yield_us, 16667);
        } else {
            extra_frame_running = false;
            vTaskDelay(pdMS_TO_TICKS(20));
            next_frame_us = last_yield_us = esp_timer_get_time();
        }
    }
    extra_frame_running = false;
    nes_task_running = false;
    vTaskDelete(NULL);
}

static int cps1_present_cb(const uint16_t *rgb565, uint16_t width, uint16_t height, void *ctx)
{
    (void)ctx;
    return s31_board_present_cps1(rgb565, width, height);
}

static int cps1_audio_cb(const int16_t *pcm_stereo, size_t bytes, void *ctx)
{
    (void)ctx;
    return s31_board_audio_write_cps1(pcm_stereo, bytes);
}

static void load_cps1_backup(s31_cps1_t *cps1, const char *path)
{
    if (!cps1 || !path || !*path) return;
    size_t cap = s31_cps1_backup_size(cps1);
    if (!cap) return;
    FILE *fp = fopen(path, "rb");
    if (!fp) return;
    uint8_t *buf = malloc(cap);
    if (buf) {
        size_t n = fread(buf, 1, cap, fp);
        if (n == cap) {
            s31_cps1_load_backup(cps1, buf, n);
        }
        free(buf);
    }
    fclose(fp);
}

static void save_cps1_backup(const s31_cps1_t *cps1, const char *path)
{
    if (!cps1 || !path || !*path) return;
    size_t cap = s31_cps1_backup_size(cps1);
    if (!cap) return;
    uint8_t *buf = malloc(cap);
    if (!buf) return;
    size_t n = s31_cps1_save_backup(cps1, buf, cap);
    if (n == cap) {
        FILE *fp = fopen(path, "wb");
        if (fp) {
            fwrite(buf, 1, n, fp);
            fclose(fp);
        }
    }
    free(buf);
}

static void cps1_task(void *arg)
{
    (void)arg;
    nes_task_running = true;
    int64_t next_frame_us = esp_timer_get_time();
    int64_t last_yield_us = next_frame_us;
    while (active_cps1 && mode != APP_CATALOG) {
        extra_frame_running = true;
        if (mode == APP_RUNNING) {
            s31_cps1_step_frame(active_cps1);
            extra_frame_running = false;
            pace_frame_us(&next_frame_us, &last_yield_us, 16766);
        } else {
            extra_frame_running = false;
            vTaskDelay(pdMS_TO_TICKS(20));
            next_frame_us = last_yield_us = esp_timer_get_time();
        }
    }
    extra_frame_running = false;
    nes_task_running = false;
    vTaskDelete(NULL);
}

static int start_catalog_entry(size_t raw_index)
{
    if (raw_index >= catalog.count) return -1;
    const s31_game_entry_t *entry = &catalog.entries[raw_index];
    if (!entry->supported) return -2;
    /* 路径直传核心分支点：GBA 与早期街机按路径流式加载或解压，跳过整文件 malloc */
    uint8_t *data = NULL;
    if (entry->platform == S31_GAME_GBA) {
        active_gba = s31_gba_create();
        if (!active_gba || s31_gba_load_file(active_gba, entry->path) != 0) {
            s31_gba_destroy(active_gba);
            active_gba = NULL;
            return -5;
        }
        active_core = CORE_GBA;
    } else if (entry->platform == S31_GAME_ARCADE) {
        active_arcade = s31_arcade_create();
        if (!active_arcade || s31_arcade_load_zip(active_arcade, entry->path) != 0) {
            s31_arcade_destroy(active_arcade);
            active_arcade = NULL;
            return -5;
        }
        active_core = CORE_ARCADE;
    } else if (entry->platform == S31_GAME_CPS1) {
        const s31_cps1_callbacks_t cb = {
            .present_frame = cps1_present_cb,
            .write_audio = cps1_audio_cb,
            .ctx = NULL,
        };
        active_cps1 = s31_cps1_create(&cb);
        if (!active_cps1 || s31_cps1_load_zip(active_cps1, entry->path) != 0) {
            s31_cps1_destroy(active_cps1);
            active_cps1 = NULL;
            return -5;
        }
        active_core = CORE_CPS1;
    } else {
        FILE *file = fopen(entry->path, "rb");
        if (!file || fseek(file, 0, SEEK_END) != 0) { if (file) fclose(file); return -3; }
        long length = ftell(file);
        rewind(file);
        data = length > 0 ? malloc((size_t)length) : NULL;
        if (!data || fread(data, 1, (size_t)length, file) != (size_t)length) {
            free(data); fclose(file); return -4;
        }
        fclose(file);
        if (entry->platform == S31_GAME_NES) {
            active_nes = s31_nes_create();
            if (!active_nes || s31_nes_load_rom(active_nes, data, (size_t)length) != 0) { free(data); if(active_nes)s31_nes_destroy(active_nes);active_nes=NULL;return -5; }
            active_core = CORE_NES;
        } else if (entry->platform == S31_GAME_GB || entry->platform == S31_GAME_GBC) {
            active_gb = s31_gb_create();
            if (!active_gb || s31_gb_load_rom(active_gb, data, (size_t)length) != 0) { free(data); if(active_gb)s31_gb_destroy(active_gb);active_gb=NULL;return -5; }
            active_core = CORE_GB;
        } else if (entry->platform == S31_GAME_SMS || entry->platform == S31_GAME_GG || entry->platform == S31_GAME_SG1000) {
            active_sms = s31_sms_create();
            if (!active_sms || s31_sms_load_rom(active_sms, data, (size_t)length, entry->platform) != 0) { free(data); if(active_sms)s31_sms_destroy(active_sms);active_sms=NULL;return -5; }
            active_core = CORE_SMS;
        } else if (entry->platform == S31_GAME_PCE) {
            active_pce = s31_pce_create();
            if (!active_pce || s31_pce_load_rom(active_pce, data, (size_t)length) != 0) { free(data); if(active_pce)s31_pce_destroy(active_pce);active_pce=NULL;return -5; }
            active_core = CORE_PCE;
        } else if (entry->platform == S31_GAME_MD) {
            active_md = s31_md_create();
            if (!active_md || s31_md_load_rom(active_md, data, (size_t)length) != 0) { free(data); if(active_md)s31_md_destroy(active_md);active_md=NULL;return -5; }
            active_core = CORE_MD;
        } else if (entry->platform == S31_GAME_WS || entry->platform == S31_GAME_WSC) {
            active_ws = s31_ws_create();
            if (!active_ws || s31_ws_load_rom(active_ws, data, (size_t)length, entry->platform) != 0) { free(data); s31_ws_destroy(active_ws);active_ws=NULL;return -5; }
            active_core = CORE_WS;
        } else if (entry->platform == S31_GAME_NGP || entry->platform == S31_GAME_NGPC) {
            active_ngp = s31_ngp_create();
            if (!active_ngp || s31_ngp_load_rom(active_ngp, data, (size_t)length, entry->platform) != 0) { free(data); s31_ngp_destroy(active_ngp);active_ngp=NULL;return -5; }
            active_core = CORE_NGP;
        } else if (entry->platform == S31_GAME_LYNX) {
            active_lynx = s31_lynx_create();
            if (!active_lynx || s31_lynx_load_rom(active_lynx, data, (size_t)length) != 0) { free(data); s31_lynx_destroy(active_lynx);active_lynx=NULL;return -5; }
            active_core = CORE_LYNX;
        } else if (entry->platform == S31_GAME_SNES) {
            active_snes = s31_snes_create();
            if (!active_snes || s31_snes_load_rom(active_snes, data, (size_t)length) != 0) { free(data); s31_snes_destroy(active_snes);active_snes=NULL;return -5; }
            active_core = CORE_SNES;
        } else if (entry->platform == S31_GAME_A7800) {
            active_a7800 = s31_a7800_create();
            if (!active_a7800 || s31_a7800_load_rom(active_a7800, data, (size_t)length) != 0) { free(data); s31_a7800_destroy(active_a7800);active_a7800=NULL;return -5; }
            active_core = CORE_A7800;
        } else if (entry->platform == S31_GAME_A2600) {
            active_a2600 = s31_a2600_create();
            if (!active_a2600 || s31_a2600_load_rom(active_a2600, data, (size_t)length) != 0) { free(data); s31_a2600_destroy(active_a2600);active_a2600=NULL;return -5; }
            active_core = CORE_A2600;
        } else if (entry->platform == S31_GAME_VECTREX) {
            active_vectrex = s31_vectrex_create();
            if (!active_vectrex || s31_vectrex_load_rom(active_vectrex, data, (size_t)length) != 0) { free(data); s31_vectrex_destroy(active_vectrex);active_vectrex=NULL;return -5; }
            active_core = CORE_VECTREX;
        } else if (entry->platform == S31_GAME_GW) {
            active_gw = s31_gw_create();
            if (!active_gw || s31_gw_load_rom(active_gw, data, (size_t)length) != 0) { free(data); s31_gw_destroy(active_gw);active_gw=NULL;return -5; }
            active_core = CORE_GW;
        } else {
            free(data); return -2;
        }
    }
    free(data);
    mkdir("/sdcard/saves", 0775);
    char legacy_save_path[320];
    uint32_t legacy_tag = active_nes ? (uint32_t)s31_nes_mapper(active_nes) : (uint32_t)entry->platform;
    if (s31_save_build_paths("/sdcard/saves", entry->path, (uint32_t)entry->platform,
                             entry->size, legacy_tag,
                             active_save_path, sizeof(active_save_path),
                             legacy_save_path, sizeof(legacy_save_path)) != 0) {
        active_save_path[0] = 0;
        legacy_save_path[0] = 0;
    }
    struct stat save_st;
    const char *load_path = active_save_path;
    if (active_save_path[0] && stat(active_save_path, &save_st) != 0 &&
        legacy_save_path[0] && stat(legacy_save_path, &save_st) == 0) {
        /* 优先加载无碰撞新路径存档，若不存在则回退读取旧版体积命名存档 */
        load_path = legacy_save_path;
    }
    if(active_nes){s31_nes_load_battery(active_nes,load_path);s31_nes_set_input(active_nes,input_buttons);}
    if(active_gb){s31_gb_load_sram(active_gb,load_path);s31_gb_set_input(active_gb,input_buttons);}
    if(active_sms){s31_sms_load_sram(active_sms,load_path);s31_sms_set_input(active_sms,input_buttons);}
    if(active_pce){s31_pce_load_sram(active_pce,load_path);s31_pce_set_input(active_pce,input_buttons);}
    if(active_md){s31_md_load_sram(active_md,load_path);s31_md_set_input(active_md,input_buttons);}
    if(active_ws){s31_ws_load_sram(active_ws,load_path);s31_ws_set_input(active_ws,input_buttons);}
    if(active_ngp){s31_ngp_load_sram(active_ngp,load_path);s31_ngp_set_input(active_ngp,input_buttons);}
    if(active_a7800){s31_a7800_load_sram(active_a7800,load_path);s31_a7800_set_input(active_a7800,input_buttons);}
    if(active_lynx){s31_lynx_load_sram(active_lynx,load_path);s31_lynx_set_input(active_lynx,input_buttons);}
    if(active_snes){s31_snes_load_sram(active_snes,load_path);s31_snes_set_input(active_snes,input_buttons);}
    if(active_a2600){s31_a2600_load_sram(active_a2600,load_path);s31_a2600_set_input(active_a2600,input_buttons);}
    if(active_vectrex){s31_vectrex_load_sram(active_vectrex,load_path);s31_vectrex_set_input(active_vectrex,input_buttons);}
    if(active_gw){s31_gw_load_sram(active_gw,load_path);s31_gw_set_input(active_gw,input_buttons);}
    if(active_gba){s31_gba_load_sram(active_gba,load_path);s31_gba_set_input(active_gba,input_buttons);}
    if(active_arcade){s31_arcade_load_sram(active_arcade,load_path);s31_arcade_set_input(active_arcade,input_buttons);}
    if(active_cps1){load_cps1_backup(active_cps1,load_path);s31_cps1_set_buttons(active_cps1,input_buttons);}
    mode = APP_RUNNING;
    s31_board_show_game();
    nes_task_running = true;
    TaskFunction_t task = active_core == CORE_NES ? nes_task : active_core == CORE_GB ? gb_task : active_core == CORE_SMS ? sms_task : active_core == CORE_MD ? md_task : active_core == CORE_WS ? ws_task : active_core == CORE_NGP ? ngp_task : active_core == CORE_A7800 ? a7800_task : active_core == CORE_LYNX ? lynx_task : active_core == CORE_SNES ? snes_task : active_core == CORE_A2600 ? a2600_task : active_core == CORE_VECTREX ? vectrex_task : active_core == CORE_GW ? gw_task : active_core == CORE_GBA ? gba_task : active_core == CORE_ARCADE ? arcade_task : active_core == CORE_CPS1 ? cps1_task : pce_task;
    uint32_t stack_size = (active_core == CORE_GBA || active_core == CORE_CPS1) ? 24576 : (active_core == CORE_SNES || active_core == CORE_A2600) ? 20480 : 16384;
    /* 模拟器任务栈使用带 L1 DCache 的 PSRAM，避免误落入低速 RTCRAM 并保留内部 DMA 堆 */
    if (xTaskCreatePinnedToCoreWithCaps(task, "emu_core", stack_size, NULL, 5, NULL, 1,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        nes_task_running = false;
        s31_nes_destroy(active_nes); active_nes = NULL;
        s31_gb_destroy(active_gb); active_gb = NULL;
        s31_sms_destroy(active_sms); active_sms = NULL;
        s31_pce_destroy(active_pce); active_pce = NULL;
        s31_md_destroy(active_md); active_md = NULL;
        s31_ws_destroy(active_ws); active_ws = NULL;
        s31_ngp_destroy(active_ngp); active_ngp = NULL;
        s31_a7800_destroy(active_a7800); active_a7800 = NULL;
        s31_lynx_destroy(active_lynx); active_lynx = NULL;
        s31_snes_destroy(active_snes); active_snes = NULL;
        s31_a2600_destroy(active_a2600); active_a2600 = NULL;
        s31_vectrex_destroy(active_vectrex); active_vectrex = NULL;
        s31_gw_destroy(active_gw); active_gw = NULL;
        s31_gba_destroy(active_gba); active_gba = NULL;
        s31_arcade_destroy(active_arcade); active_arcade = NULL;
        s31_cps1_destroy(active_cps1); active_cps1 = NULL;
        active_core = CORE_NONE; mode = APP_CATALOG; return -6;
    }
    ESP_LOGI(TAG, "%s started: %s", s31_game_platform_name(entry->platform), entry->path);
    return 0;
}

static void stop_game(void)
{
    if (!active_nes && !active_gb && !active_sms && !active_pce && !active_md && !active_ws && !active_ngp && !active_a7800 && !active_lynx && !active_snes && !active_a2600 && !active_vectrex && !active_gw && !active_gba && !active_arcade && !active_cps1) return;
    mode = APP_CATALOG;
    catalog_input_armed = false;
    if (active_nes) s31_nes_stop(active_nes);
    while (nes_task_running) vTaskDelay(pdMS_TO_TICKS(10));
    if (active_save_path[0]) {
        if (active_nes) s31_nes_save_battery(active_nes, active_save_path);
        if (active_gb) s31_gb_save_sram(active_gb, active_save_path);
        if (active_sms) s31_sms_save_sram(active_sms, active_save_path);
        if (active_pce) s31_pce_save_sram(active_pce, active_save_path);
        if (active_md) s31_md_save_sram(active_md, active_save_path);
        if (active_ws) s31_ws_save_sram(active_ws, active_save_path);
        if (active_ngp) s31_ngp_save_sram(active_ngp, active_save_path);
        if (active_a7800) s31_a7800_save_sram(active_a7800, active_save_path);
        if (active_lynx) s31_lynx_save_sram(active_lynx, active_save_path);
        if (active_snes) s31_snes_save_sram(active_snes, active_save_path);
        if (active_a2600) s31_a2600_save_sram(active_a2600, active_save_path);
        if (active_vectrex) s31_vectrex_save_sram(active_vectrex, active_save_path);
        if (active_gw) s31_gw_save_sram(active_gw, active_save_path);
        if (active_gba) s31_gba_save_sram(active_gba, active_save_path);
        if (active_arcade) s31_arcade_save_sram(active_arcade, active_save_path);
        if (active_cps1) save_cps1_backup(active_cps1, active_save_path);
    }
    s31_nes_destroy(active_nes);
    if(active_gb)s31_gb_destroy(active_gb);
    if(active_sms)s31_sms_destroy(active_sms);
    if(active_pce)s31_pce_destroy(active_pce);
    if(active_md)s31_md_destroy(active_md);
    s31_ws_destroy(active_ws); active_ws = NULL;
    s31_ngp_destroy(active_ngp); active_ngp = NULL;
    s31_a7800_destroy(active_a7800); active_a7800 = NULL;
    s31_lynx_destroy(active_lynx); active_lynx = NULL;
    s31_snes_destroy(active_snes); active_snes = NULL;
    s31_a2600_destroy(active_a2600); active_a2600 = NULL;
    s31_vectrex_destroy(active_vectrex); active_vectrex = NULL;
    s31_gw_destroy(active_gw); active_gw = NULL;
    s31_gba_destroy(active_gba); active_gba = NULL;
    s31_arcade_destroy(active_arcade); active_arcade = NULL;
    s31_cps1_destroy(active_cps1); active_cps1 = NULL;
    active_nes = NULL;
    active_gb = NULL;
    active_sms = NULL;
    active_pce = NULL;
    active_md = NULL;
    active_core = CORE_NONE;
    active_save_path[0] = 0;
    mode = APP_CATALOG;
    show_catalog("saved");
}

void app_main(void)
{
    s31_catalog_search_init(&search_state);
    s31_video_t video = {0};
    ESP_ERROR_CHECK(s31_board_init(&video));
    /* 开机优先从缓存秒读并渲染游戏目录，让首屏立即可见，随后初始化外设输入 */
    refresh_catalog_opts(NULL, true);
    s31_board_set_touch_callback(on_touch, NULL);
    ESP_ERROR_CHECK(s31_board_start_input(on_key, NULL));
    ESP_ERROR_CHECK(s31_serial_upload_start(serial_upload_allowed, serial_upload_complete,
                                             serial_command_received, NULL));
    s31_gamepad_set_callback(on_gamepad, NULL);
    if (s31_bt_gamepad_init() != ESP_OK) ESP_LOGW(TAG, "Bluetooth gamepad unavailable");
    if (s31_usb_gamepad_init() != ESP_OK) ESP_LOGW(TAG, "USB gamepad unavailable");
    /* 外设初始化完成后打印各类堆余量，便于评估内部 SRAM/DMA/PSRAM 剩余空间 */
    ESP_LOGI(TAG, "heap after init: internal=%u (largest %u) dma=%u (largest %u) psram=%u (largest %u) catalog@%p",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), (void *)&catalog);
    s31_buttons_t previous = 0;
    for (;;) {
        handle_touch();
        if (serial_command_pending) {
            serial_command_pending = false;
            if (!strcmp(serial_command_action, "STOP")) {
                if (mode == APP_CATALOG) s31_serial_reply("STOP OK");
                else { stop_game(); s31_serial_reply("STOP OK"); }
            } else if (!strcmp(serial_command_action, "LIST")) {
                unsigned page = 1;
                if (serial_command_name[0]) {
                    unsigned parsed = (unsigned)strtoul(serial_command_name, NULL, 10);
                    if (parsed > 0) page = parsed;
                }
                size_t start = (size_t)(page - 1u) * 10u;
                for (size_t i = start; i < catalog.count && i < start + 10u; ++i) {
                    const s31_game_entry_t *e = &catalog.entries[i];
                    ESP_LOGI(TAG, "catalog[%u] %s mapper=%u ok=%u size=%u %s",
                             (unsigned)i, s31_game_platform_name(e->platform),
                             (unsigned)e->mapper, (unsigned)e->supported,
                             (unsigned)e->size, e->title);
                }
                s31_serial_reply("LIST OK");
            } else if (!strcmp(serial_command_action, "RUN")) {
                if (mode != APP_CATALOG || s31_serial_upload_active()) {
                    s31_serial_reply("RUN ERR BUSY");
                } else {
                    size_t match = catalog.count;
                    if (serial_command_name[0] == '#') {
                        unsigned long idx = strtoul(serial_command_name + 1, NULL, 10);
                        if (idx < catalog.count) match = (size_t)idx;
                    } else {
                        for (size_t i = 0; i < catalog.count; ++i) {
                            const char *name = strrchr(catalog.entries[i].path, '/');
                            if (!strcmp(name ? name + 1 : catalog.entries[i].path, serial_command_name)) {
                                match = i;
                                break;
                            }
                        }
                        if (match == catalog.count) {
                            /* 缓存未命中时再触发全盘重扫，避免每次串口启动都重扫 3 秒 */
                            refresh_catalog(NULL);
                            for (size_t i = 0; i < catalog.count; ++i) {
                                const char *name = strrchr(catalog.entries[i].path, '/');
                                if (!strcmp(name ? name + 1 : catalog.entries[i].path, serial_command_name)) {
                                    match = i;
                                    break;
                                }
                            }
                        }
                    }
                    if (match == catalog.count) {
                        s31_serial_reply("RUN ERR NOTFOUND");
                    } else {
                        int result = start_catalog_entry(match);
                        char response[48];
                        if (result) snprintf(response, sizeof(response), "RUN ERR %d", result);
                        else snprintf(response, sizeof(response), "RUN OK");
                        vTaskDelay(pdMS_TO_TICKS(20));
                        s31_serial_reply(response);
                    }
                }
            } else if (!strcmp(serial_command_action, "TOUCH")) {
                int x0, y0, x1, y1;
                if (sscanf(serial_command_name, "%d %d %d %d", &x0, &y0, &x1, &y1) != 4) {
                    s31_serial_reply("TOUCH ERR FORMAT");
                } else {
                    on_touch(x0, y0, true, NULL);
                    on_touch(x1, y1, false, NULL);
                    handle_touch();
                    s31_serial_reply("TOUCH OK");
                }
            }
        }
        if (serial_upload_finished && mode == APP_CATALOG) {
            serial_upload_finished = false;
            refresh_catalog(serial_upload_name);
        }
        s31_buttons_t buttons = input_buttons;
        s31_buttons_t pressed = buttons & ~previous;
        if (mode == APP_CATALOG) {
            if (s31_serial_upload_active()) {
                previous = buttons;
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            if (!catalog_input_armed) {
                if (buttons == 0) {
                    catalog_input_armed = true;
                    previous = 0;
                } else {
                    previous = buttons;
                }
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            uint32_t now_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
            s31_buttons_t navigation = s31_game_catalog_repeat(&nav_repeat, buttons, pressed, now_ms);
            if (search_state.active) {
                s31_search_action_t action = S31_SEARCH_ACT_NONE;
                if (navigation) s31_catalog_search_move_cursor(&search_state, navigation);
                if (pressed & S31_BUTTON_A)
                    action = s31_catalog_search_press_key(&search_state, search_state.cursor_key);
                if (pressed & S31_BUTTON_B) {
                    if (search_state.query[0]) action = s31_catalog_search_backspace(&search_state);
                    else search_state.active = false;
                }
                if (pressed & (S31_BUTTON_START | S31_BUTTON_SELECT)) search_state.active = false;
                if (navigation || pressed) apply_search_action(action);
                previous = buttons;
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            if (pressed & (S31_BUTTON_SELECT | S31_BUTTON_X | S31_BUTTON_Y)) {
                search_state.active = true;
                apply_search_action(S31_SEARCH_ACT_NONE);
                previous = buttons;
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            if (((navigation & (S31_BUTTON_UP | S31_BUTTON_DOWN)) || (pressed & S31_BUTTON_A)) &&
                (selected < catalog_first || selected >= catalog_first + 10))
                selected = catalog_first;
            if ((navigation & S31_BUTTON_UP) && selected) selected--;
            if ((navigation & S31_BUTTON_DOWN) && selected + 1 < filtered_count) selected++;
            if (navigation & S31_BUTTON_LEFT) selected = catalog_first = s31_game_catalog_page_move(catalog_first, filtered_count, -1);
            if (navigation & S31_BUTTON_RIGHT) selected = catalog_first = s31_game_catalog_page_move(catalog_first, filtered_count, 1);
            if (navigation) {
                if (selected < catalog_first) catalog_first = selected;
                if (selected >= catalog_first + 10) catalog_first = selected - 9;
                show_catalog(NULL);
            }
            if (pressed & S31_BUTTON_A) {
                int result = start_selected_game();
                if (result == -3) {
                    /* 若缓存中的文件已被移除或变动，自动重扫刷新目录 */
                    refresh_catalog("rescan");
                } else if (result) {
                    show_catalog("unsupported or load failed");
                }
            }
            if (pressed & S31_BUTTON_B) {
                if (search_state.query[0]) {
                    s31_catalog_search_clear(&search_state);
                    selected = catalog_first = 0;
                    apply_catalog_filter();
                    show_catalog("all");
                } else refresh_catalog("refreshed");
            }
        } else if (active_nes || active_gb || active_sms || active_pce || active_md || active_ws || active_ngp || active_a7800 || active_lynx || active_snes || active_a2600 || active_vectrex || active_gw || active_gba || active_arcade || active_cps1) {
            if(active_nes)s31_nes_set_input(active_nes,buttons);
            if(active_gb)s31_gb_set_input(active_gb,buttons);
            if(active_sms)s31_sms_set_input(active_sms,buttons);
            if(active_pce)s31_pce_set_input(active_pce,buttons);
            if(active_md)s31_md_set_input(active_md,buttons);
            if(active_ws)s31_ws_set_input(active_ws,buttons);
            if(active_ngp)s31_ngp_set_input(active_ngp,buttons);
            if(active_a7800)s31_a7800_set_input(active_a7800,buttons);
            if(active_lynx)s31_lynx_set_input(active_lynx,buttons);
            if(active_snes)s31_snes_set_input(active_snes,buttons);
            if(active_a2600)s31_a2600_set_input(active_a2600,buttons);
            if(active_vectrex)s31_vectrex_set_input(active_vectrex,buttons);
            if(active_gw)s31_gw_set_input(active_gw,buttons);
            if(active_gba)s31_gba_set_input(active_gba,buttons);
            if(active_arcade)s31_arcade_set_input(active_arcade,buttons);
            if(active_cps1)s31_cps1_set_buttons(active_cps1,buttons);
            bool arcade = is_arcade_core(active_core);
            s31_buttons_t pause = arcade ? (S31_BUTTON_L | S31_BUTTON_R | S31_BUTTON_SELECT)
                                         : (S31_BUTTON_START | S31_BUTTON_SELECT);
            s31_buttons_t exit = S31_BUTTON_START | S31_BUTTON_L | S31_BUTTON_R;
            if ((buttons & exit) == exit && (previous & exit) != exit) stop_game();
            else if ((buttons & pause) == pause && (previous & pause) != pause) {
                bool paused = mode != APP_PAUSED;
                if (paused) {
                    mode = APP_PAUSED;
                    while (extra_frame_running) vTaskDelay(1);
                }
                if(active_nes)s31_nes_set_paused(active_nes,paused);
                if(paused&&active_save_path[0]){if(active_nes)s31_nes_save_battery(active_nes,active_save_path);if(active_gb)s31_gb_save_sram(active_gb,active_save_path);if(active_sms)s31_sms_save_sram(active_sms,active_save_path);if(active_pce)s31_pce_save_sram(active_pce,active_save_path);if(active_md)s31_md_save_sram(active_md,active_save_path);if(active_ws)s31_ws_save_sram(active_ws,active_save_path);if(active_ngp)s31_ngp_save_sram(active_ngp,active_save_path);if(active_a7800)s31_a7800_save_sram(active_a7800,active_save_path);if(active_lynx)s31_lynx_save_sram(active_lynx,active_save_path);if(active_snes)s31_snes_save_sram(active_snes,active_save_path);if(active_a2600)s31_a2600_save_sram(active_a2600,active_save_path);if(active_vectrex)s31_vectrex_save_sram(active_vectrex,active_save_path);if(active_gw)s31_gw_save_sram(active_gw,active_save_path);if(active_gba)s31_gba_save_sram(active_gba,active_save_path);if(active_arcade)s31_arcade_save_sram(active_arcade,active_save_path);if(active_cps1)save_cps1_backup(active_cps1,active_save_path);}
                mode = paused ? APP_PAUSED : APP_RUNNING;
                s31_board_show_pause_ex(paused, arcade);
            }
        }
        previous = buttons;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
