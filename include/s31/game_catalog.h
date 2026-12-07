#ifndef S31_GAME_CATALOG_H
#define S31_GAME_CATALOG_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef enum { S31_GAME_UNKNOWN = 0, S31_GAME_NES, S31_GAME_GB, S31_GAME_GBC, S31_GAME_SMS, S31_GAME_GG, S31_GAME_SG1000, S31_GAME_PCE, S31_GAME_GBA, S31_GAME_ARCADE, S31_GAME_MD, S31_GAME_WS, S31_GAME_WSC, S31_GAME_NGP, S31_GAME_NGPC, S31_GAME_A7800, S31_GAME_LYNX, S31_GAME_SNES, S31_GAME_A2600, S31_GAME_VECTREX, S31_GAME_GW, S31_GAME_CPS1 } s31_game_platform_t;
typedef struct { char path[256]; char title[128]; s31_game_platform_t platform; size_t size; uint16_t mapper; bool valid_header; bool supported; } s31_game_entry_t;
#define S31_GAME_CATALOG_MAX 512
#define S31_SEARCH_QUERY_MAX 24
#define S31_SEARCH_KB_COLS 10
#define S31_SEARCH_KB_ROWS 4
#define S31_SEARCH_KB_KEYS (S31_SEARCH_KB_COLS * S31_SEARCH_KB_ROWS)
typedef enum { S31_SEARCH_ACT_NONE = 0, S31_SEARCH_ACT_CHANGED, S31_SEARCH_ACT_CLOSE } s31_search_action_t;
typedef struct {
    char query[S31_SEARCH_QUERY_MAX];
    uint8_t cursor_key;
    bool active;
    bool uppercase;
} s31_catalog_search_t;
typedef struct { s31_game_entry_t entries[S31_GAME_CATALOG_MAX]; size_t count; } s31_game_catalog_t;
typedef struct { uint32_t held_button; uint32_t pressed_at_ms; uint32_t next_repeat_ms; } s31_game_nav_repeat_t;
const char *s31_game_platform_name(s31_game_platform_t platform);
const char *s31_game_platform_icon(s31_game_platform_t platform);
s31_game_platform_t s31_game_platform_from_path(const char *path);
bool s31_game_probe_md(const uint8_t *header, size_t length);
int s31_game_probe_nes(const uint8_t *header, size_t length, uint16_t *mapper, bool *supported);
int s31_game_catalog_scan(const char *root, s31_game_catalog_t *catalog);
int s31_game_catalog_load_cache(const char *cache_path, s31_game_catalog_t *catalog);
int s31_game_catalog_save_cache(const char *cache_path, const s31_game_catalog_t *catalog);
void s31_game_catalog_sort(s31_game_catalog_t *catalog);
size_t s31_game_catalog_page_move(size_t selected, size_t count, int direction);
uint32_t s31_game_catalog_repeat(s31_game_nav_repeat_t *state, uint32_t buttons,
                                 uint32_t pressed, uint32_t now_ms);
bool s31_game_nes_mapper_supported(uint16_t mapper);
uint32_t s31_pinyin_initial_mask(uint32_t codepoint);
bool s31_game_title_matches_query(const char *title, const char *query);
size_t s31_game_catalog_filter(const s31_game_catalog_t *catalog, const char *query,
                               uint16_t *out_indices, size_t max_out);
void s31_catalog_search_init(s31_catalog_search_t *search);
s31_search_action_t s31_catalog_search_press_key(s31_catalog_search_t *search, uint8_t key_index);
s31_search_action_t s31_catalog_search_backspace(s31_catalog_search_t *search);
void s31_catalog_search_clear(s31_catalog_search_t *search);
void s31_catalog_search_move_cursor(s31_catalog_search_t *search, uint32_t nav_buttons);
int s31_catalog_search_hit_key(int32_t x, int32_t y);
#endif
