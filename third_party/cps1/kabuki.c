/*
 * The "Kabuki" Z80 encryption of the QSound board's sound CPU, MAME's
 * capcom/kabuki.cpp (license BSD-3-Clause, copyright-holders Nicola
 * Salmoria): each byte of the first 32 KB is decrypted twice, as an opcode
 * and as data, by a bit swap, rotate and XOR sequence whose swaps depend on
 * the byte's address. The CPS1 games' keys are MAME's wof_decode,
 * dino_decode, punisher_decode and slammast_decode.
 */
#include "kabuki.h"

#include "cps1.h"

static int bitswap1(int src, int key, int select)
{
    if (select & (1 << ((key >> 0) & 7)))
        src = (src & 0xfc) | ((src & 0x01) << 1) | ((src & 0x02) >> 1);
    if (select & (1 << ((key >> 4) & 7)))
        src = (src & 0xf3) | ((src & 0x04) << 1) | ((src & 0x08) >> 1);
    if (select & (1 << ((key >> 8) & 7)))
        src = (src & 0xcf) | ((src & 0x10) << 1) | ((src & 0x20) >> 1);
    if (select & (1 << ((key >> 12) & 7)))
        src = (src & 0x3f) | ((src & 0x40) << 1) | ((src & 0x80) >> 1);
    return src;
}

static int bitswap2(int src, int key, int select)
{
    if (select & (1 << ((key >> 12) & 7)))
        src = (src & 0xfc) | ((src & 0x01) << 1) | ((src & 0x02) >> 1);
    if (select & (1 << ((key >> 8) & 7)))
        src = (src & 0xf3) | ((src & 0x04) << 1) | ((src & 0x08) >> 1);
    if (select & (1 << ((key >> 4) & 7)))
        src = (src & 0xcf) | ((src & 0x10) << 1) | ((src & 0x20) >> 1);
    if (select & (1 << ((key >> 0) & 7)))
        src = (src & 0x3f) | ((src & 0x40) << 1) | ((src & 0x80) >> 1);
    return src;
}

static int bytedecode(int src, uint32_t swap_key1, uint32_t swap_key2, int xor_key, int select)
{
    src = bitswap1(src, (int)(swap_key1 & 0xffff), select & 0xff);
    src = ((src & 0x7f) << 1) | ((src & 0x80) >> 7);
    src = bitswap2(src, (int)(swap_key1 >> 16), select & 0xff);
    src ^= xor_key;
    src = ((src & 0x7f) << 1) | ((src & 0x80) >> 7);
    src = bitswap2(src, (int)(swap_key2 & 0xffff), select >> 8);
    src = ((src & 0x7f) << 1) | ((src & 0x80) >> 7);
    src = bitswap1(src, (int)(swap_key2 >> 16), select >> 8);
    return src;
}

int cps_kabuki_decode(int keys, const uint8_t *src, uint8_t *op, uint8_t *data, int length)
{
    static const struct
    {
        uint32_t swap_key1, swap_key2;
        int addr_key, xor_key;
    } k[] = {
        [CPS_KABUKI_WOF] = {0x01234567, 0x54163072, 0x5151, 0x51},
        [CPS_KABUKI_DINO] = {0x76543210, 0x24601357, 0x4343, 0x43},
        [CPS_KABUKI_PUNISHER] = {0x67452103, 0x75316024, 0x2222, 0x22},
        [CPS_KABUKI_SLAMMAST] = {0x54321076, 0x65432107, 0x3131, 0x19},
    };
    if (keys < CPS_KABUKI_WOF || keys > CPS_KABUKI_SLAMMAST)
        return 0;
    for (int a = 0; a < length; a++)
    {
        /* the base address is 0: the first 32 KB (MAME's cps1_decode) */
        op[a] = (uint8_t)bytedecode(src[a], k[keys].swap_key1, k[keys].swap_key2, k[keys].xor_key,
                                    (a + k[keys].addr_key) & 0xffff);
        data[a] = (uint8_t)bytedecode(src[a], k[keys].swap_key1, k[keys].swap_key2, k[keys].xor_key,
                                      ((a ^ 0x1fc0) + k[keys].addr_key + 1) & 0xffff);
    }
    return 1;
}
