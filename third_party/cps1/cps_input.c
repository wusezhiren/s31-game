/*
 * The controllers onto the cabinet; see cps_input.h. From pico-robocop2's
 * r2_input.c (from pico-salamander's sal_input.c, after pico-1943's).
 */
#include "cps_input.h"

#include "cps1.h"

/* A coin switch is a pulse: held this many frames. */
#define COIN_FRAMES 6

#define DIRS (CPS_IN_UP | CPS_IN_DOWN | CPS_IN_LEFT | CPS_IN_RIGHT)

void cps_pads_reset(cps_pads_t *s)
{
    s->prev = s->prev2 = ~0u;
    s->select_used = s->select2_used = 1;
    s->coin = s->coin2 = 0;
    s->wait_release = 1;
    s->dir_prev[0] = s->dir_prev[1] = 0;
}

/* MAME's 4-way joystick: a diagonal keeps the direction pressed last (the
 * one not held the frame before), and on a tie the horizontal one. */
static uint32_t four_way(uint32_t in, uint32_t *prev)
{
    const uint32_t d = in & DIRS;
    uint32_t w = d;
    if ((w & (CPS_IN_UP | CPS_IN_DOWN)) && (w & (CPS_IN_LEFT | CPS_IN_RIGHT)))
    {
        w &= ~*prev;
        if ((w & (CPS_IN_UP | CPS_IN_DOWN)) && (w & (CPS_IN_LEFT | CPS_IN_RIGHT)))
            w &= ~(uint32_t)(CPS_IN_UP | CPS_IN_DOWN);
        if (!w)
            w = d & ~(uint32_t)(CPS_IN_UP | CPS_IN_DOWN);
    }
    *prev = d;
    return (in & ~(uint32_t)DIRS) | w;
}

/* A player's pad on the cabinet's controls (see cps_input.h); *dial: the
 * dial turned (bit 0 counterclockwise, 1 clockwise) for a game with one. */
static uint32_t player(uint32_t pad, int buttons, int controls, int rapid_a, int rapid_phase, unsigned *dial)
{
    uint32_t in = 0;
    if (pad & CPS_PAD_RIGHT)
        in |= CPS_IN_RIGHT;
    if (pad & CPS_PAD_LEFT)
        in |= CPS_IN_LEFT;
    if (pad & CPS_PAD_DOWN)
        in |= CPS_IN_DOWN;
    if (pad & CPS_PAD_UP)
        in |= CPS_IN_UP;
    *dial = 0;
    if (controls & CPS_CTRL_DIAL)
    {
        /* Y and A turn the dial, B and X fire */
        if (pad & CPS_PAD_Y)
            *dial |= 1;
        if (pad & CPS_PAD_A)
            *dial |= 2;
        if (pad & (CPS_PAD_B | CPS_PAD_X))
            in |= CPS_IN_B1;
        return in;
    }
    if (buttons >= 6)
    {
        /* by position: the punches on the upper buttons, the kicks on the
         * lower ones (rapid fire does not apply) */
        static const uint32_t diamond[6] = {CPS_PAD_Y, CPS_PAD_X, CPS_PAD_L, CPS_PAD_B, CPS_PAD_A, CPS_PAD_R};
        static const uint32_t rows[6] = {CPS_PAD_X, CPS_PAD_Y, CPS_PAD_Z, CPS_PAD_A, CPS_PAD_B, CPS_PAD_C};
        static const uint32_t cab[6] = {CPS_IN_B1, CPS_IN_B2, CPS_IN_B3, CPS_IN_X4, CPS_IN_X5, CPS_IN_X6};
        const uint32_t *k = (pad & CPS_PAD_DIAMOND) ? diamond : rows;
        for (int i = 0; i < 6; i++)
            if (pad & k[i])
                in |= cab[i];
        return in;
    }
    if (buttons == 4)
    {
        /* the quiz games' four answers: clockwise from the left on a
         * diamond (Y, X, A, B), along the lower row and then X on a Mega
         * Drive pad (A, B, C, X); no rapid fire */
        static const uint32_t diamond[4] = {CPS_PAD_Y, CPS_PAD_X, CPS_PAD_A, CPS_PAD_B};
        static const uint32_t rows[4] = {CPS_PAD_A, CPS_PAD_B, CPS_PAD_C, CPS_PAD_X};
        static const uint32_t cab[4] = {CPS_IN_B1, CPS_IN_B2, CPS_IN_B3, CPS_IN_B4};
        const uint32_t *k = (pad & CPS_PAD_DIAMOND) ? diamond : rows;
        for (int i = 0; i < 4; i++)
            if (pad & k[i])
                in |= cab[i];
        return in;
    }
    const int a = (pad & CPS_PAD_A) && (!rapid_a || rapid_phase);
    if (pad & CPS_PAD_Y || a)
        in |= CPS_IN_B1;
    /* one button (Pang! 3): every face button */
    if (pad & (CPS_PAD_B | CPS_PAD_X))
        in |= buttons >= 2 ? CPS_IN_B2 : CPS_IN_B1;
    /* a third button: the shoulder buttons (as Mega Man X's weapon change
     * on the SNES), a Mega Drive pad's C (and Z) */
    if ((controls & CPS_CTRL_3B) && (pad & (CPS_PAD_L | CPS_PAD_R | CPS_PAD_C | CPS_PAD_Z)))
        in |= CPS_IN_B3;
    return in;
}

uint32_t cps_pads_map(cps_pads_t *s, uint32_t p1, uint32_t p2, int buttons, int controls, int rapid_a, int *settings,
                      int *fps)
{
    /* the face buttons' layout, not a button */
    const uint32_t layout1 = p1 & CPS_PAD_DIAMOND, layout2 = p2 & CPS_PAD_DIAMOND;
    p1 &= ~(uint32_t)CPS_PAD_DIAMOND;
    p2 &= ~(uint32_t)CPS_PAD_DIAMOND;
    const uint32_t combo = CPS_PAD_SELECT | CPS_PAD_START;
    const uint32_t pushed = p1 & ~s->prev;
    s->frame++;
    *settings = (p1 & combo) == combo && (s->prev & combo) != combo;
    *fps = (p1 & CPS_PAD_START) && (pushed & CPS_PAD_A);

    if (p1 & CPS_PAD_SELECT)
    {
        if (p1 & ~(uint32_t)CPS_PAD_SELECT)
            s->select_used = 1;
    }
    else if (s->prev & CPS_PAD_SELECT)
    {
        if (!s->select_used)
            s->coin = COIN_FRAMES;
        s->select_used = 0;
    }
    if (pushed & CPS_PAD_COIN)
        s->coin = COIN_FRAMES;
    /* the second controller's SELECT: a coin in the second slot */
    if (p2 & CPS_PAD_SELECT)
    {
        if (p2 & ~(uint32_t)CPS_PAD_SELECT)
            s->select2_used = 1;
    }
    else if (s->prev2 & CPS_PAD_SELECT)
    {
        if (!s->select2_used)
            s->coin2 = COIN_FRAMES;
        s->select2_used = 0;
    }
    s->prev = p1;
    s->prev2 = p2;

    if (s->wait_release)
    {
        s->wait_release = (p1 | p2) != 0;
        s->coin = s->coin2 = 0;
        return 0;
    }

    uint32_t in = 0;
    if (s->coin > 0)
    {
        s->coin--;
        in |= CPS_IN_COIN1;
    }
    if (s->coin2 > 0)
    {
        s->coin2--;
        in |= CPS_IN_COIN2;
    }
    if (p1 & CPS_PAD_SELECT)
        return in; /* a modifier combination, not game input */
    if (p2 & CPS_PAD_SELECT)
        p2 = 0; /* the same on the second controller */

    const int rapid_phase = (s->frame & 4) != 0;
    if ((p1 & CPS_PAD_START) && !(p1 & CPS_PAD_A))
        in |= CPS_IN_START1;
    if ((p2 & CPS_PAD_START) || (p1 & CPS_PAD_START2))
        in |= CPS_IN_START2;
    /* while START is held, A toggles the frame rate rather than plays */
    unsigned dial_a, dial_b;
    uint32_t a = player(((p1 & CPS_PAD_START) ? (p1 & ~(uint32_t)CPS_PAD_A) : p1) | layout1, buttons, controls,
                        rapid_a, rapid_phase, &dial_a);
    uint32_t b = player(p2 | layout2, buttons, controls, rapid_a, rapid_phase, &dial_b);
    /* the dial's counter counts up clockwise */
    if (dial_a & 1)
        in |= CPS_IN_DIAL1_DEC;
    if (dial_a & 2)
        in |= CPS_IN_DIAL1_INC;
    if (dial_b & 1)
        in |= CPS_IN_DIAL2_DEC;
    if (dial_b & 2)
        in |= CPS_IN_DIAL2_INC;
    if (controls & CPS_CTRL_4WAY)
    {
        a = four_way(a, &s->dir_prev[0]);
        b = four_way(b, &s->dir_prev[1]);
    }
    if ((controls & CPS_CTRL_SERVICE) && (a & (CPS_IN_UP | CPS_IN_DOWN)))
    {
        a &= ~(uint32_t)(CPS_IN_UP | CPS_IN_DOWN);
        in |= CPS_IN_SERVICE;
    }
    /* buttons 4-6 have bits of their own, player 2's above player 1's */
    const uint32_t xb = CPS_IN_X4 | CPS_IN_X5 | CPS_IN_X6;
    in |= (a & ~xb) | CPS_IN_P2(b & ~xb) | (a & xb) | CPS_IN_X_P2(b & xb);
    return in;
}
