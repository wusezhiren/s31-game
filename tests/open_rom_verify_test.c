#include "s31/md.h"
#include "s31/ws.h"
#include "s31/ngp.h"
#include "s31/a7800.h"
#include "s31/lynx.h"
#include "s31/snes.h"
#include "core_alloc_tracker.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>

static unsigned video_calls, audio_calls, last_width, last_height;
static size_t audio_bytes, nonzero, colors;
static uint8_t seen[65536];

static int capture_video(const uint16_t *pixels, uint16_t width, uint16_t height)
{
    assert(pixels && width > 0 && width <= 320 && height > 0 && height <= 240);
    ++video_calls;
    last_width = width; last_height = height;
    nonzero = colors = 0;
    memset(seen, 0, sizeof(seen));
    for (size_t index = 0; index < (size_t)width * height; ++index) {
        if (pixels[index]) ++nonzero;
        if (!seen[pixels[index]]) { seen[pixels[index]] = 1; ++colors; }
    }
    return 0;
}
static int capture_audio(const int16_t *samples, size_t bytes)
{
    assert(samples && bytes > 0 && bytes % 4 == 0);
    ++audio_calls; audio_bytes += bytes;
    return 0;
}

#define CAPTURE_CORE(core) \
int s31_board_present_##core(const uint16_t *pixels, uint16_t width, uint16_t height) \
{ return capture_video(pixels, width, height); } \
int s31_board_audio_write_##core(const int16_t *samples, size_t bytes) \
{ return capture_audio(samples, bytes); }
CAPTURE_CORE(md)
CAPTURE_CORE(ws)
CAPTURE_CORE(ngp)
CAPTURE_CORE(a7800)
CAPTURE_CORE(lynx)
CAPTURE_CORE(snes)

int main(void)
{
    const char *directory = getenv("S31_OPEN_ROM_DIR");
    if (!directory) directory = "/tmp/ccn-open-roms";
    struct stat status;
    if (stat(directory, &status) != 0) {
        if (errno != ENOENT || getenv("S31_REQUIRE_OPEN_ROMS")) { fprintf(stderr, "Required ROM directory unavailable: %s\n", directory); return 1; }
        puts("SKIP: open ROM directory missing");
        return 0;
    }
    assert(S_ISDIR(status.st_mode));
    const char *names[] = {"doukutsu-en.gen", "spritepriority.ws", "144p-test-ws.wsc", "Stargunner.ngc", "bforest-mgcdemo.a78", "snake.lnx", "PinkWall.sfc"};
    for (unsigned game = 0; game < 7; ++game) {
        size_t baseline = s31_test_allocations_outstanding();
        char path[1024];
        assert(snprintf(path, sizeof(path), "%s/%s", directory, names[game]) < (int)sizeof(path));
        FILE *file = fopen(path, "rb");
        assert(file && fseek(file, 0, SEEK_END) == 0);
        long length = ftell(file);
        assert(length > 0 && fseek(file, 0, SEEK_SET) == 0);
        uint8_t *rom = malloc((size_t)length);
        assert(rom && fread(rom, 1, (size_t)length, file) == (size_t)length);
        fclose(file);
        video_calls = audio_calls = last_width = last_height = 0;
        audio_bytes = nonzero = colors = 0;
        if (game == 0) {
            s31_md_t *core = s31_md_create(); assert(core);
            assert(s31_md_load_rom(core, rom, (size_t)length) == 0);
            for (unsigned frame = 0; frame < 120; ++frame) s31_md_run_frame(core);
            s31_md_destroy(core);
        } else if (game <= 2) {
            s31_ws_t *core = s31_ws_create(); assert(core);
            assert(s31_ws_load_rom(core, rom, (size_t)length, game == 1 ? S31_GAME_WS : S31_GAME_WSC) == 0);
            for (unsigned frame = 0; frame < 120; ++frame) s31_ws_run_frame(core);
            s31_ws_destroy(core);
        } else if (game == 3) {
            s31_ngp_t *core = s31_ngp_create(); assert(core);
            assert(s31_ngp_load_rom(core, rom, (size_t)length, S31_GAME_NGPC) == 0);
            for (unsigned frame = 0; frame < 120; ++frame) s31_ngp_run_frame(core);
            s31_ngp_destroy(core);
        } else if (game == 4) {
            s31_a7800_t *core = s31_a7800_create(); assert(core);
            assert(s31_a7800_load_rom(core, rom, (size_t)length) == 0);
            for (unsigned frame = 0; frame < 120; ++frame) s31_a7800_run_frame(core);
            s31_a7800_destroy(core);
        } else if (game == 5) {
            s31_lynx_t *core = s31_lynx_create(); assert(core);
            assert(s31_lynx_load_rom(core, rom, (size_t)length) == 0);
            for (unsigned frame = 0; frame < 120; ++frame) s31_lynx_run_frame(core);
            s31_lynx_destroy(core);
        } else {
            s31_snes_t *core = s31_snes_create(); assert(core);
            assert(s31_snes_load_rom(core, rom, (size_t)length) == 0);
            for (unsigned frame = 0; frame < 120; ++frame) s31_snes_run_frame(core);
            s31_snes_destroy(core);
        }
        free(rom);
        assert(s31_test_allocations_outstanding() == baseline);
        printf("ROM %s: %ux%u video=%u nonzero=%zu colors=%zu audio_calls=%u audio_frames=%zu\n",
               names[game], last_width, last_height, video_calls, nonzero, colors, audio_calls, audio_bytes / 4);
        fflush(stdout);
        assert(video_calls == 120 && nonzero > 100 && colors >= 2);
        assert(audio_calls >= 100 && audio_bytes > 0);
    }
    return 0;
}
