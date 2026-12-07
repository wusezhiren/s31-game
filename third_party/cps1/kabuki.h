/*
 * The QSound board's sound CPU encryption (kabuki.c).
 */
#ifndef KABUKI_H
#define KABUKI_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The first `length` bytes of src decrypted as opcodes into op and as data
 * into data, with the keys CPS_KABUKI_* (cps1.h). 0 for unknown keys. */
int cps_kabuki_decode(int keys, const uint8_t *src, uint8_t *op, uint8_t *data, int length);

#ifdef __cplusplus
}
#endif

#endif
