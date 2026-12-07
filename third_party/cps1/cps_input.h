/*
 * The controllers onto the cabinet, shared by the board (main.cpp) and the
 * host harness, so that both behave the same:
 *
 *   d-pad        joystick (8-way, or 4-way for the games that have one)
 *   Y or A       button 1 (Ghouls'n Ghosts: attack)
 *   B or X       button 2 (jump)
 *   Forgotten Worlds, which has a rotary dial and one button: Y turns the
 *   aim counterclockwise, A clockwise, B or X fires (as the Mega Drive
 *   version has them: the left and right buttons turn, the middle one
 *   fires); rapid fire does not apply, the game fires while held.
 *   Street Fighter II, six buttons by position: the jab, strong and fierce
 *   punches on Y, X and L, the short, forward and roundhouse kicks on B, A
 *   and R, as the SNES version has them; on a Mega Drive pad with six
 *   buttons the punches on X, Y and Z, the kicks on A, B and C.
 *   The quiz games, four answer buttons: Y, X, A and B (clockwise from
 *   the left); on a Mega Drive pad A, B, C and X.
 *   Pang! 3, one button: any face button fires.
 *   Ganbare! Marine Kun: up and down press the service switch, which moves
 *   through the game's own test menu (START confirms there).
 *   SELECT       coin, when released, unless another button was pressed
 *                while it was held (SELECT + START opens the settings menu)
 *   START        1 player start; START on the second controller: 2 players
 *   START + A    shows or hides the frame rate
 *
 * Buttons by position: Y and B are the left and the bottom face buttons, as
 * Super Ghouls'n Ghosts has them on the SNES; A and X, the right and the top,
 * do the same. The second controller plays player 2; its SELECT inserts a
 * coin in the second slot, the same way. Rapid fire, when set for A: 4
 * frames pressed, 4 released.
 */
#ifndef CPS_INPUT_H
#define CPS_INPUT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Pad buttons: those of io::GamePadState mapped by the board, the host's
 * keyboard (host_sdl.h uses the same bits). */
#define CPS_PAD_A 0x001
#define CPS_PAD_B 0x002
#define CPS_PAD_X 0x004
#define CPS_PAD_Y 0x008
#define CPS_PAD_SELECT 0x010
#define CPS_PAD_START 0x020
#define CPS_PAD_UP 0x040
#define CPS_PAD_DOWN 0x080
#define CPS_PAD_LEFT 0x100
#define CPS_PAD_RIGHT 0x200
#define CPS_PAD_COIN 0x400   /* a coin key of its own (host: 5) */
#define CPS_PAD_START2 0x800 /* a 2 player start key (host: 2) */
#define CPS_PAD_L 0x1000
#define CPS_PAD_R 0x2000
#define CPS_PAD_C 0x4000 /* a Mega Drive pad's */
#define CPS_PAD_Z 0x8000
/* Not a button: the pad's face buttons are a diamond of four (SNES,
 * PlayStation, Xbox), not the Mega Drive's two rows of three. */
#define CPS_PAD_DIAMOND 0x10000

typedef struct
{
    uint32_t prev, prev2;
    int select_used, select2_used;
    int coin, coin2;
    int wait_release;
    uint32_t frame;
    uint32_t dir_prev[2]; /* the 4-way joysticks: last frame's directions */
} cps_pads_t;

/* Clears the state; buttons held now count only once
 * released (after the settings menu, which returns with buttons still down). */
void cps_pads_reset(cps_pads_t *s);

/* One frame: the two controllers to CPS_IN_* bits, for a game with `buttons`
 * buttons and the controls `controls` (CPS_CTRL_*). *settings is set when
 * SELECT + START was pressed, *fps when START + A was. */
uint32_t cps_pads_map(cps_pads_t *s, uint32_t p1, uint32_t p2, int buttons, int controls, int rapid_a, int *settings,
                      int *fps);

#ifdef __cplusplus
}
#endif

#endif
