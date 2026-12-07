/*
 * The games and their versions, from MAME's capcom/cps1.cpp (license
 * BSD-3-Clause, copyright-holders Paul Leaman). The files are found by size
 * and CRC32 (romload.c), so their names are only for messages. The tables of
 * the games, their files, hardware and DIP switches are generated
 * (tools/mkcps1.py from tools/cps1_games.py: cps_gen.h).
 *
 * A file that versions share is listed once, for all of them: the loader
 * matches by CRC and would otherwise find the same file twice. MAME's merged
 * zips hold every version (the clones in subfolders); a split or non-merged
 * set holds one.
 *
 * The DIP switches start at MAME's defaults. A menu offers the coinage and
 * the game's own switches, but not the flipped picture, the cocktail
 * cabinet, the freeze, the test mode and the unused ones
 * (tools/cps1_inputs.py).
 */
#include "cps1.h"

#define V0 0x001
#define V1 0x002
#define V2 0x004
#define V3 0x008
#define V4 0x010
#define V5 0x020
#define V6 0x040
#define V7 0x080

#include "cps_gen.h"

const cps_set_info_t cps_sets[CPS_SET_COUNT] = {CPS_GEN_SETS};

const cps_dip_t *cps_variant_dips(cps_set_id_t set, int variant, int *count)
{
    const cps_variant_dips_t *d = &cps_sets[set].vdips[variant];
    *count = d->ndips;
    return d->dips;
}

void cps_dip_defaults(cps_set_id_t set, int variant, uint8_t *ports)
{
    const cps_variant_dips_t *d = &cps_sets[set].vdips[variant];
    for (int p = 0; p < CPS_DIP_PORTS; p++)
        ports[p] = d->dsw[p];
}

int cps_dip_choice(const cps_dip_t *d, const uint8_t *ports)
{
    for (int c = 0; c < d->count; c++)
        if ((ports[d->port] & d->mask) == d->values[c])
            return c;
    return -1;
}

void cps_dip_select(const cps_dip_t *d, uint8_t *ports, int choice)
{
    ports[d->port] = (uint8_t)((ports[d->port] & ~d->mask) | d->values[choice]);
}

cps_files_t cps_variant_files(cps_set_id_t set, int v)
{
    const cps_set_info_t *s = &cps_sets[set];
    cps_files_t mk = 0;
    for (int i = 0; i < s->nfiles; i++)
        if (!s->files[i].variants || (s->files[i].variants & (1u << v)))
            mk |= (cps_files_t)1 << i;
    return mk;
}

int cps_variant_found(cps_set_id_t set, cps_files_t found)
{
    for (int v = 0; v < cps_sets[set].nvariants; v++)
    {
        const cps_files_t need = cps_variant_files(set, v);
        if ((found & need) == need)
            return v;
    }
    return -1;
}

int cps_variant_nearest(cps_set_id_t set, cps_files_t found)
{
    int best = 0, best_missing = 1000;
    for (int v = 0; v < cps_sets[set].nvariants; v++)
    {
        const cps_files_t missing = cps_variant_files(set, v) & ~found;
        const int n = __builtin_popcountll(missing);
        if (n < best_missing)
        {
            best_missing = n;
            best = v;
        }
    }
    return best;
}
