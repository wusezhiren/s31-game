#include "s31/game_catalog.h"
#include "s31/input.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

static void test_search(void)
{
    static const struct { const char *title; const char *query; bool expected; } cases[] = {
        {"魂斗罗.nes", "hdl", true}, {"魂斗罗.nes", "HDL", true},
        {"梦幻模拟战.ws", "MHMNZ", true}, {"WonderSwan Color.wsc", "WSC", true},
        {"Neo Geo Pocket.ngp", "NGP", true}, {"Neo Geo Pocket Color.ngc", "NGPC", true},
        {"Black Forest.a78", "BF", true}, {"格斗之王.ngpc", "GDZW", true},
        {"魂斗罗.nes", "HdL", true}, {"魂斗罗.nes", "sjl", false},
        {"001_双截龙2.nes", "sjl", true}, {"001_双截龙2.nes", "SJL2", true},
        {"001_双截龙2.nes", "001sjl", true}, {"重装机兵.nes", "zzjb", true},
        {"重装机兵.nes", "ZZJB", true}, {"重装机兵.nes", "czjb", true},
        {"重装机兵.nes", "CZJB", true}, {"梦幻模拟战2.md", "mhmnz", true},
        {"梦幻模拟战2.md", "MHMNZ2", true}, {"F1赛车.nes", "f1sc", true},
        {"F1赛车.nes", "F1SC", true}, {"Super Mario Bros 3.nes", "smb", true},
        {"Super Mario Bros 3.nes", "SMB3", true}, {"Super Mario Bros 3.nes", "mario", true},
        {"Super Mario Bros 3.nes", "MARIO", true}, {"Sonic The Hedgehog.md", "sth", true},
        {"Sonic The Hedgehog.md", "STH", true}, {"Sonic The Hedgehog.md", "sonic", true},
        {"contra.nes", "nes", false}, {"sonic.md", "md", false},
        {"KOF97格斗之王.md", "kof97", true}, {"KOF97格斗之王.md", "gdzw", true},
        {"SuperMarioBros.nes", "smb", true}, {"魂斗罗.nes", " h D\tL\n", true},
        {"魂斗罗.nes", "斗罗", true}, {"魂斗罗.nes", "hl", false},
        {"〇号.md", "lh", true}, {"001.魂斗罗.nes", "001hdl", true},
        {".hidden", "hidden", true}, {"a-b_c 2.nes", "abc2", true},
        {"魂斗罗.nes", "\t \r\n", true}, {"魂斗罗.nes", NULL, true},
        {NULL, "", false}, {"", "", true}, {"", "a", false},
        {"\xe9\xad.nes", "hdl", false}, {"\xff.nes", "h", false},
        {"abcdefghijklmnopqrstuvwxyza.nes", "ABCDEFGHIJKLMNOPQRSTUVWXYZA", true},
        {"Super Mario Bros 3.nes", " Mario Bros ", true},
        {"Super Mario.nes", "um", false}, {"aaaaab.nes", "aaab", true},
        {"魂斗罗.nes", "魂 斗罗", true}, {"魂斗罗.nes", "魂斗罗.nes", false}
    };
    for (size_t index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index)
        assert(s31_game_title_matches_query(cases[index].title, cases[index].query) == cases[index].expected);
    static const struct { uint32_t codepoint; const char *letters; } polyphones[] = {
        {0x91cd, "zc"}, {0x957f, "cz"}, {0x4f20, "zc"}, {0x5f39, "dt"},
        {0x884c, "xh"}, {0x85cf, "cz"}, {0x5947, "qj"}, {0x8c03, "td"},
        {0x5927, "dt"}, {0x6076, "ew"}, {0x5355, "dsc"}, {0x89e3, "jx"},
        {0x5f3a, "qj"}, {0x4e50, "ly"}, {0x5361, "kq"}, {0x963f, "ae"}, {0x3007, "l"}
    };
    for (size_t index = 0; index < sizeof(polyphones) / sizeof(polyphones[0]); ++index)
        for (const char *letter = polyphones[index].letters; *letter; ++letter)
            assert(s31_pinyin_initial_mask(polyphones[index].codepoint) & (1u << (*letter - 'a')));
    assert(!s31_pinyin_initial_mask(0x4dff));
    assert(!s31_pinyin_initial_mask(0xa000));
    assert(!s31_pinyin_initial_mask(0xffffffff));

    s31_game_catalog_t mixed = {0};
    const char *titles[] = {"魂斗罗.nes", "Super Mario Bros 3.nes", "重装机兵.nes", "Sonic The Hedgehog.md", "魂斗罗2.nes"};
    mixed.count = sizeof(titles) / sizeof(titles[0]);
    for (size_t index = 0; index < mixed.count; ++index) strcpy(mixed.entries[index].title, titles[index]);
    uint16_t indices[5] = {99, 99, 99, 99, 99};
    assert(s31_game_catalog_filter(&mixed, "HDL", indices, 5) == 2);
    assert(indices[0] == 0 && indices[1] == 4 && indices[2] == 99);
    assert(s31_game_catalog_filter(&mixed, "CZJB", indices, 5) == 1 && indices[0] == 2);
    assert(s31_game_catalog_filter(&mixed, "sth", indices, 5) == 1 && indices[0] == 3);
    assert(s31_game_catalog_filter(&mixed, "notfound", indices, 5) == 0);
    assert(s31_game_catalog_filter(&mixed, "", indices, 5) == 5);
    for (size_t index = 0; index < mixed.count; ++index) assert(indices[index] == index);
    assert(s31_game_catalog_filter(&mixed, "hdl", indices, 1) == 1 && indices[0] == 0);
    assert(!s31_game_catalog_filter(&mixed, "", indices, 0));
    assert(!s31_game_catalog_filter(NULL, "", indices, 5));
    assert(!s31_game_catalog_filter(&mixed, "", NULL, 5));

    s31_catalog_search_t search;
    s31_catalog_search_init(&search);
    assert(search.uppercase && !search.active && !search.query[0] && !search.cursor_key);
    assert(s31_catalog_search_press_key(&search, 7) == S31_SEARCH_ACT_CHANGED && !strcmp(search.query, "H"));
    assert(s31_catalog_search_press_key(&search, 38) == S31_SEARCH_ACT_NONE && !search.uppercase);
    assert(s31_catalog_search_press_key(&search, 3) == S31_SEARCH_ACT_CHANGED && !strcmp(search.query, "Hd"));
    assert(s31_catalog_search_press_key(&search, 35) == S31_SEARCH_ACT_CHANGED && !strcmp(search.query, "Hd9"));
    assert(s31_catalog_search_press_key(&search, 36) == S31_SEARCH_ACT_CHANGED && !strcmp(search.query, "Hd"));
    assert(s31_catalog_search_backspace(&search) == S31_SEARCH_ACT_CHANGED && !strcmp(search.query, "H"));
    assert(s31_catalog_search_press_key(&search, 37) == S31_SEARCH_ACT_CHANGED && !search.query[0]);
    assert(s31_catalog_search_backspace(&search) == S31_SEARCH_ACT_NONE);
    assert(s31_catalog_search_press_key(&search, 37) == S31_SEARCH_ACT_NONE);
    assert(s31_catalog_search_press_key(&search, 40) == S31_SEARCH_ACT_NONE);
    search.active = true;
    assert(s31_catalog_search_press_key(&search, 39) == S31_SEARCH_ACT_CLOSE && !search.active);
    for (size_t index = 0; index < S31_SEARCH_QUERY_MAX - 1; ++index)
        assert(s31_catalog_search_press_key(&search, 0) == S31_SEARCH_ACT_CHANGED);
    assert(s31_catalog_search_press_key(&search, 0) == S31_SEARCH_ACT_NONE);
    assert(strlen(search.query) == S31_SEARCH_QUERY_MAX - 1);
    s31_catalog_search_clear(&search);
    assert(!search.query[0]);
    s31_catalog_search_move_cursor(&search, S31_BUTTON_LEFT);
    assert(search.cursor_key == 9);
    s31_catalog_search_move_cursor(&search, S31_BUTTON_UP);
    assert(search.cursor_key == 39);
    s31_catalog_search_move_cursor(&search, S31_BUTTON_RIGHT | S31_BUTTON_DOWN);
    assert(search.cursor_key == 0);
    s31_catalog_search_move_cursor(&search, S31_BUTTON_DOWN);
    assert(search.cursor_key == 10);
    for (int32_t vertical = 236; vertical < 436; ++vertical)
        for (int32_t horizontal = 32; horizontal < 768; ++horizontal)
            assert(s31_catalog_search_hit_key(horizontal, vertical) ==
                   ((vertical - 236) / 50) * 10 + ((horizontal - 32) * 10) / 736);
    assert(s31_catalog_search_hit_key(31, 236) == -1);
    assert(s31_catalog_search_hit_key(768, 236) == -1);
    assert(s31_catalog_search_hit_key(32, 235) == -1);
    assert(s31_catalog_search_hit_key(32, 436) == -1);
    assert(s31_catalog_search_hit_key(INT32_MIN, INT32_MAX) == -1);
}

static void test_extra_platforms(void)
{
    const struct {
        const char *extension, *name, *icon;
        s31_game_platform_t platform;
        size_t minimum, maximum;
    } cases[] = {
        {".WS", "WonderSwan", "WS", S31_GAME_WS, 1024, 8u * 1024u * 1024u},
        {".wSc", "WonderSwan Color", "WSC", S31_GAME_WSC, 1024, 8u * 1024u * 1024u},
        {".NGP", "Neo Geo Pocket", "NGP", S31_GAME_NGP, 64, 4u * 1024u * 1024u},
        {".NgC", "Neo Geo Pocket Color", "NGPC", S31_GAME_NGPC, 64, 4u * 1024u * 1024u},
        {".ngpc", "Neo Geo Pocket Color", "NGPC", S31_GAME_NGPC, 64, 4u * 1024u * 1024u},
        {".A78", "Atari 7800", "A78", S31_GAME_A7800, 4096, 1024u * 1024u},
        {".LnX", "Atari Lynx", "LYNX", S31_GAME_LYNX, 64, 4u * 1024u * 1024u},
        {".lYx", "Atari Lynx", "LYNX", S31_GAME_LYNX, 64, 4u * 1024u * 1024u},
        {".SfC", "SFC/SNES", "SFC", S31_GAME_SNES, 32768, 6u * 1024u * 1024u},
        {".SmC", "SFC/SNES", "SFC", S31_GAME_SNES, 32768, 6u * 1024u * 1024u},
        {".A26", "Atari 2600", "A26", S31_GAME_A2600, 2048, 512u * 1024u},
        {".VeC", "Vectrex", "VEC", S31_GAME_VECTREX, 1, 64u * 1024u},
        {".Gw", "Game & Watch", "GW", S31_GAME_GW, 108, 400000u},
        {".GbA", "GBA", "GBA", S31_GAME_GBA, 192u, 32u * 1024u * 1024u},
    };
    char directory[] = "/tmp/s31-catalog-extra-XXXXXX";
    assert(mkdtemp(directory));
    for (size_t index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        assert(s31_game_platform_from_path(cases[index].extension) == cases[index].platform);
        assert(!strcmp(s31_game_platform_name(cases[index].platform), cases[index].name));
        assert(!strcmp(s31_game_platform_icon(cases[index].platform), cases[index].icon));
        size_t sizes[] = {cases[index].minimum - 1, cases[index].minimum, cases[index].maximum, cases[index].maximum + 1};
        for (unsigned boundary = 0; boundary < 4; ++boundary) {
            char path[256];
            snprintf(path, sizeof(path), "%s/%zu-%u%s", directory, index, boundary, cases[index].extension);
            FILE *file = fopen(path, "wb");
            assert(file && ftruncate(fileno(file), (off_t)sizes[boundary]) == 0 && fclose(file) == 0);
        }
    }
    s31_game_catalog_t scanned;
    assert(s31_game_catalog_scan(directory, &scanned) == 56);
    for (size_t index = 0; index < scanned.count; ++index) {
        s31_game_entry_t *entry = &scanned.entries[index];
        unsigned boundary;
        size_t platform_index;
        assert(sscanf(entry->title, "%zu-%u", &platform_index, &boundary) == 2);
        assert(entry->platform == cases[platform_index].platform);
        assert(entry->supported == (boundary == 1 || boundary == 2));
        assert(remove(entry->path) == 0);
    }
    assert(rmdir(directory) == 0);
}

int main(void)
{
    test_extra_platforms();
    test_search();
    assert(s31_game_platform_from_path("/roms/mario.NES") == S31_GAME_NES);
    assert(s31_game_platform_from_path("/roms/pokemon.gbc") == S31_GAME_GBC);
    assert(s31_game_platform_from_path("/roms/sonic.SMS") == S31_GAME_SMS);
    assert(s31_game_platform_from_path("/roms/columns.gg") == S31_GAME_GG);
    assert(s31_game_platform_from_path("/roms/monaco.sg1000") == S31_GAME_SG1000);
    assert(s31_game_platform_from_path("/roms/bonk.PCE") == S31_GAME_PCE);
    assert(s31_game_platform_from_path("/roms/sf2.zip") == S31_GAME_ARCADE);
    assert(strcmp(s31_game_platform_icon(S31_GAME_NES), "FC") == 0);
    assert(s31_game_catalog_page_move(0, 25, 1) == 10);
    assert(s31_game_catalog_page_move(13, 25, 1) == 20);
    assert(s31_game_catalog_page_move(24, 25, 1) == 0);
    assert(s31_game_catalog_page_move(13, 25, -1) == 0);
    assert(s31_game_catalog_page_move(0, 25, -1) == 20);

    s31_game_nav_repeat_t repeat = {0};
    assert(s31_game_catalog_repeat(&repeat, 1u, 1u, 1000) == 1u);
    assert(s31_game_catalog_repeat(&repeat, 1u, 0, 1399) == 0);
    assert(s31_game_catalog_repeat(&repeat, 1u, 0, 1400) == 1u);
    assert(s31_game_catalog_repeat(&repeat, 1u, 0, 1499) == 0);
    assert(s31_game_catalog_repeat(&repeat, 1u, 0, 1500) == 1u);
    assert(s31_game_catalog_repeat(&repeat, 0, 0, 1510) == 0);
    assert(repeat.held_button == 0);

    uint8_t header[8] = {'N','E','S',0x1a,1,1,0x40,0};
    uint16_t mapper;
    bool supported;
    assert(s31_game_probe_nes(header, sizeof(header), &mapper, &supported) == 0);
    assert(mapper == 4 && supported);
    header[6] = 0xf0; header[7] = 0x10;
    assert(s31_game_probe_nes(header, sizeof(header), &mapper, &supported) == 0);
    assert(mapper == 31 && !supported);

    assert(s31_game_platform_from_path("/roms/sonic.MD") == S31_GAME_MD);
    assert(s31_game_platform_from_path("/roms/sonic.gen") == S31_GAME_MD);
    assert(s31_game_platform_from_path("/roms/sonic.smd") == S31_GAME_MD);
    assert(s31_game_platform_from_path("/roms/unrelated.bin") == S31_GAME_UNKNOWN);
    assert(!strcmp(s31_game_platform_icon(S31_GAME_MD), "MD"));
    assert(!strcmp(s31_game_platform_name(S31_GAME_MD), "Mega Drive"));
    uint8_t md_header[512] = {0};
    assert(!s31_game_probe_md(NULL, 512));
    assert(!s31_game_probe_md(md_header, 511));
    assert(!s31_game_probe_md(md_header, sizeof(md_header)));
    memcpy(md_header + 0x100, "SEGA", 4);
    assert(s31_game_probe_md(md_header, sizeof(md_header)));
    memset(md_header + 0x100, 0, 4);
    memcpy(md_header + 0x101, "SEGA", 4);
    assert(s31_game_probe_md(md_header, sizeof(md_header)));
    memset(md_header, 0, sizeof(md_header));
    md_header[1] = 3; md_header[8] = 0xAA; md_header[9] = 0xBB;
    assert(s31_game_probe_md(md_header, sizeof(md_header)));

    /* 实际扫描大小写扩展名，普通二进制和超范围文件不得误入目录。 */
    char directory[] = "/tmp/s31-md-catalog-XXXXXX";
    assert(mkdtemp(directory));
    const char *names[] = {"valid.BIN", "junk.bin", "small.md", "large.gen", "normal.smd"};
    for (size_t index = 0; index < 5; ++index) {
        char path[256];
        snprintf(path, sizeof(path), "%s/%s", directory, names[index]);
        FILE *file = fopen(path, "wb");
        assert(file);
        if (index == 0 || index == 4) assert(fwrite(md_header, 1, sizeof(md_header), file) == sizeof(md_header));
        else if (index == 1) {
            uint8_t garbage[512] = {0};
            assert(fwrite(garbage, 1, sizeof(garbage), file) == sizeof(garbage));
        } else if (index == 3) {
            assert(fseek(file, 6u * 1024u * 1024u, SEEK_SET) == 0);
            assert(fputc(0, file) == 0);
        }
        assert(fclose(file) == 0);
    }
    s31_game_catalog_t scanned;
    assert(s31_game_catalog_scan(directory, &scanned) == 4);
    size_t runnable = 0;
    for (size_t index = 0; index < scanned.count; ++index) {
        assert(scanned.entries[index].platform == S31_GAME_MD);
        runnable += scanned.entries[index].supported;
    }
    assert(runnable == 2);
    for (size_t index = 0; index < 5; ++index) {
        char path[256];
        snprintf(path, sizeof(path), "%s/%s", directory, names[index]);
        assert(remove(path) == 0);
    }
    assert(rmdir(directory) == 0);

    /* 验证目录缓存保存与读取往返一致性 */
    s31_game_catalog_t saved = {0};
    saved.count = 2;
    strcpy(saved.entries[0].path, "/roms/1942.nes");
    strcpy(saved.entries[0].title, "1942.nes");
    saved.entries[0].platform = S31_GAME_NES;
    saved.entries[0].size = 40976;
    saved.entries[0].mapper = 3;
    saved.entries[0].valid_header = true;
    saved.entries[0].supported = true;
    strcpy(saved.entries[1].path, "/roms/test.gb");
    strcpy(saved.entries[1].title, "test.gb");
    saved.entries[1].platform = S31_GAME_GB;
    saved.entries[1].supported = true;
    assert(s31_game_catalog_save_cache("test_catalog.cache", &saved) == 0);
    s31_game_catalog_t loaded = {0};
    assert(s31_game_catalog_load_cache("test_catalog.cache", &loaded) == 2);
    assert(loaded.count == 2 && strcmp(loaded.entries[0].title, "1942.nes") == 0 &&
           loaded.entries[0].mapper == 3 && loaded.entries[1].platform == S31_GAME_GB);
    FILE *old_cache = fopen("test_catalog.cache", "r+b");
    uint32_t old_version = 5u;
    assert(old_cache && fseek(old_cache, sizeof(uint32_t), SEEK_SET) == 0);
    assert(fwrite(&old_version, sizeof(old_version), 1, old_cache) == 1);
    assert(fclose(old_cache) == 0);
    assert(s31_game_catalog_load_cache("test_catalog.cache", &loaded) == -1);
    remove("test_catalog.cache");
    return 0;
}
