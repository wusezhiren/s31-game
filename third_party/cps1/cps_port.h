/*
 * Build glue shared by the CPS1 core. The core has no Pico dependencies, so
 * the same sources build for the board and for the host harness in
 * hosttest/. On the board the hot paths go to SRAM.
 *
 * So do the tables they read: CPS_RAM_DATA, the SDK's __not_in_flash (not
 * merely leaving out const: GCC puts a table that is never written in flash
 * all the same). Flash is read through the XIP cache, which the ROMs and the
 * graphics RAM in PSRAM and core1's sound code compete for; a table there
 * misses all the time, and each miss waits for the QSPI bus. The same goes
 * for library calls (memset, memcpy, 64-bit division), which live in flash:
 * the hot paths use loops.
 *
 * From pico-robocop2's r2_port.h (from pico-system16's s16_port.h, from
 * pico-contra's, pico-ddragon's and pico-salamander's).
 */
#ifndef CPS_PORT_H
#define CPS_PORT_H

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#include "pico.h"
#define CPS_HOT(f) __not_in_flash_func(f)
#define CPS_RAM_DATA __not_in_flash("ra")
#define CPS_EXT_BSS
/* for const tables: a section of their own, as a read-only and a writable
 * object cannot share one */
#define CPS_RAM_CONST __not_in_flash("raro")
/* the copy GCC makes of an inline helper where it does not inline it (the
 * 68000's immediate fetches, bus and addressing modes: musashi/m68kcpu.h,
 * cps_bus.h): in SRAM, beside the hot handlers that call it, not in flash */
#define CPS_INLINE_HOT __attribute__((section(".time_critical.cps_inline")))
#include "hardware/sync.h"
#include "pico/time.h"
/* what one core writes for the other: in order (the QSound board's
 * snapshots), and a short wait for it */
#define cps_memory_barrier() __dmb()
#define cps_wait_us(us) busy_wait_us_32(us)
#elif defined(ESP_PLATFORM)
#include "esp_attr.h"
/* ESP32-S31 通过 PSRAM XIP 执行并在八线 PSRAM 放置大块静态缓冲，保护内部 DIRAM */
#define CPS_HOT(f) f
#define CPS_RAM_DATA EXT_RAM_BSS_ATTR
#define CPS_EXT_BSS EXT_RAM_BSS_ATTR
#define CPS_RAM_CONST
#define CPS_INLINE_HOT
#define cps_memory_barrier() __sync_synchronize()
#define cps_wait_us(us) ((void)(us))
#else
#define CPS_HOT(f) f
#define CPS_RAM_DATA
#define CPS_EXT_BSS
#define CPS_RAM_CONST
#define CPS_INLINE_HOT
#define cps_memory_barrier() ((void)0)
#define cps_wait_us(us) ((void)0)
#endif

/* The Z80 core (z80.c, 80 KB of code) runs from flash unless the build asks
 * for SRAM (CPS_Z80_IN_SRAM=1), as in pico-system16. */
#if CPS_Z80_IN_SRAM
#define CPS_Z80_HOT(f) CPS_HOT(f)
#else
#define CPS_Z80_HOT(f) f
#endif

#endif
