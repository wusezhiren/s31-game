#include "s31/snes.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../third_party/snes9x/snes9x.h"
#include "cart_sram.h"

struct s31_snes {
    uint16_t *frame;
    int16_t *audio;
    uint8_t *snapshot;
    s31_buttons_t buttons;
    bool loaded, presented;
};
static s31_snes_t *active;

__attribute__((weak)) int s31_board_present_snes(const uint16_t *pixels, uint16_t width, uint16_t height)
{ (void)pixels; (void)width; (void)height; return 0; }
__attribute__((weak)) int s31_board_audio_write_snes(const int16_t *samples, size_t bytes)
{ (void)samples; (void)bytes; return 0; }

bool S9xInitDisplay(void)
{
    // 行跨度固定为 512 像素，另预留隔行模式的双倍行数。
    GFX.Pitch = 512 * sizeof(uint16_t);
    GFX.ZPitch = 512;
    GFX.Screen = calloc(512 * SNES_HEIGHT_EXTENDED * 2, sizeof(uint16_t));
    GFX.SubScreen = calloc(512 * SNES_HEIGHT_EXTENDED * 2, sizeof(uint16_t));
    GFX.ZBuffer = calloc(512 * SNES_HEIGHT_EXTENDED * 2, 1);
    GFX.SubZBuffer = calloc(512 * SNES_HEIGHT_EXTENDED * 2, 1);
    return GFX.Screen && GFX.SubScreen && GFX.ZBuffer && GFX.SubZBuffer;
}

void S9xDeinitDisplay(void)
{
    free(GFX.Screen); GFX.Screen = NULL;
    free(GFX.SubScreen); GFX.SubScreen = NULL;
    free(GFX.ZBuffer); GFX.ZBuffer = NULL;
    free(GFX.SubZBuffer); GFX.SubZBuffer = NULL;
}

uint32_t S9xReadJoypad(int32_t port)
{
    if (!active || port != 0) return 0;
    s31_buttons_t buttons = active->buttons;
    uint32_t joypad = 0;
    static const struct { s31_buttons_t local; uint32_t snes; } mapping[] = {
        {S31_BUTTON_A, SNES_A_MASK}, {S31_BUTTON_B, SNES_B_MASK},
        {S31_BUTTON_X, SNES_X_MASK}, {S31_BUTTON_Y, SNES_Y_MASK},
        {S31_BUTTON_L, SNES_TL_MASK}, {S31_BUTTON_R, SNES_TR_MASK},
        {S31_BUTTON_UP, SNES_UP_MASK}, {S31_BUTTON_DOWN, SNES_DOWN_MASK},
        {S31_BUTTON_LEFT, SNES_LEFT_MASK}, {S31_BUTTON_RIGHT, SNES_RIGHT_MASK},
    };
    for (size_t index = 0; index < sizeof(mapping) / sizeof(mapping[0]); ++index)
        if (buttons & mapping[index].local) joypad |= mapping[index].snes;
    s31_buttons_t exit_combo = S31_BUTTON_START | S31_BUTTON_L | S31_BUTTON_R;
    bool system_combo = ((buttons & S31_BUTTON_START) && (buttons & S31_BUTTON_SELECT)) || (buttons & exit_combo) == exit_combo;
    if (!system_combo) {
        if (buttons & S31_BUTTON_START) joypad |= SNES_START_MASK;
        if (buttons & S31_BUTTON_SELECT) joypad |= SNES_SELECT_MASK;
    }
    return joypad;
}

bool S9xReadMousePosition(int32_t port, int32_t *x, int32_t *y, uint32_t *buttons)
{ (void)port; (void)x; (void)y; (void)buttons; return false; }
bool S9xReadSuperScopePosition(int32_t *x, int32_t *y, uint32_t *buttons)
{ (void)x; (void)y; (void)buttons; return false; }
bool JustifierOffscreen(void) { return true; }
void JustifierButtons(uint32_t *buttons) { if (buttons) *buttons = 0; }

s31_snes_t *s31_snes_create(void)
{
    if (active) return NULL;
    s31_snes_t *snes = calloc(1, sizeof(*snes));
    if (!snes) return NULL;
    active = snes;
    memset(&Settings, 0, sizeof(Settings));
    memset(&Memory, 0, sizeof(Memory));
    memset(&GFX, 0, sizeof(GFX));
    memset(&IPPU, 0, sizeof(IPPU));
    Settings.CyclesPercentage = 100;
    Settings.H_Max = SNES_CYCLES_PER_SCANLINE;
    Settings.FrameTimePAL = 20000;
    Settings.FrameTimeNTSC = 16667;
    Settings.ControllerOption = SNES_JOYPAD;
    Settings.HBlankStart = (256 * Settings.H_Max) / SNES_HCOUNTER_MAX;
    Settings.SoundPlaybackRate = 48000;
    // 传统 SPC700 混音器仅使用播放率；此字段仅供可选的另一种 APU 使用。
    Settings.SoundInputRate = 32000;
    Settings.APUEnabled = true;
    Settings.InterpolatedSound = true;
    snes->frame = calloc(256 * SNES_HEIGHT_EXTENDED, sizeof(uint16_t));
    snes->audio = calloc(960 * 2, sizeof(int16_t));
    snes->snapshot = calloc(SRAM_SIZE, 1);
    if (!snes->frame || !snes->audio || !snes->snapshot || !S9xInitDisplay() ||
        !S9xInitMemory() || !S9xInitAPU() || !S9xInitSound(0, 0) || !S9xInitGFX()) {
        s31_snes_destroy(snes);
        return NULL;
    }
    return snes;
}

void s31_snes_destroy(s31_snes_t *snes)
{
    if (!snes) return;
    if (active == snes) {
        S9xDeinitGFX();
        S9xDeinitSound();
        S9xDeinitAPU();
        S9xDeinitMemory();
        S9xDeinitDisplay();
        active = NULL;
    }
    free(snes->snapshot);
    free(snes->audio);
    free(snes->frame);
    free(snes);
}

int s31_snes_load_rom(s31_snes_t *snes, const uint8_t *data, size_t size)
{
    if (!snes || active != snes || snes->loaded || !data || size < 32768 || size > 6u * 1024u * 1024u) return -1;
    if (!LoadROMFromBuffer(data, size)) return -1;
    S9xSetPlaybackRate(48000);
    memcpy(snes->snapshot, Memory.SRAM, SRAM_SIZE);
    snes->loaded = true;
    return 0;
}

void s31_snes_set_input(s31_snes_t *snes, s31_buttons_t buttons)
{ if (snes) snes->buttons = buttons; }

unsigned s31_snes_fps(const s31_snes_t *snes)
{ return snes && active == snes && snes->loaded && Memory.ROMFramesPerSecond == 50 ? 50 : 60; }

void s31_snes_run_frame(s31_snes_t *snes)
{
    if (!snes || active != snes || !snes->loaded) return;
    IPPU.RenderThisFrame = true;
    S9xMainLoop();
    unsigned source_height = IPPU.RenderedScreenHeight ? IPPU.RenderedScreenHeight : 224;
    unsigned height = source_height > 239 ? 239 : source_height;
    unsigned horizontal_step = IPPU.RenderedScreenWidth == 512 ? 2 : 1;
    unsigned vertical_step = IPPU.DoubleHeightPixels ? 2 : 1;
    if (vertical_step == 2) height = source_height / 2 > 239 ? 239 : source_height / 2;
    for (unsigned row = 0; row < height; ++row) {
        const uint16_t *source = (const uint16_t *)((const uint8_t *)GFX.Screen + row * vertical_step * GFX.RealPitch);
        for (unsigned column = 0; column < 256; ++column)
            snes->frame[row * 256 + column] = source[column * horizontal_step];
    }
    if (!snes->presented) { printf("SNES first frame: %ux%u\n", 256u, height); snes->presented = true; }
    s31_board_present_snes(snes->frame, 256, (uint16_t)height);
    unsigned frames = s31_snes_fps(snes) == 50 ? 960u : 800u;
    S9xMixSamples(snes->audio, frames * 2u);
    s31_board_audio_write_snes(snes->audio, frames * 2u * sizeof(int16_t));
}

static size_t sram_size(void)
{
    if (!Memory.SRAM || !Memory.SRAMSize || !Memory.SRAMMask) return 0;
    size_t size = (size_t)Memory.SRAMMask + 1;
    return size > SRAM_SIZE ? SRAM_SIZE : size;
}

int s31_snes_load_sram(s31_snes_t *snes, const char *path)
{
    if (!snes || active != snes || !snes->loaded || !sram_size()) return -1;
    return cart_sram_load(Memory.SRAM, snes->snapshot, sram_size(), path);
}

int s31_snes_save_sram(s31_snes_t *snes, const char *path)
{
    if (!snes || active != snes || !snes->loaded) return -1;
    if (!sram_size()) return 0;
    return cart_sram_save(Memory.SRAM, snes->snapshot, sram_size(), path);
}
