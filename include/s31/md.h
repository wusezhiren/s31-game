#ifndef S31_MD_H
#define S31_MD_H

#include <stddef.h>
#include <stdint.h>
#include "s31/input.h"

typedef struct s31_md s31_md_t;
s31_md_t *s31_md_create(void);
void s31_md_destroy(s31_md_t *md);
int s31_md_load_rom(s31_md_t *md, const uint8_t *data, size_t size);
void s31_md_set_input(s31_md_t *md, s31_buttons_t buttons);
void s31_md_run_frame(s31_md_t *md);
int s31_md_load_sram(s31_md_t *md, const char *path);
int s31_md_save_sram(s31_md_t *md, const char *path);

#endif
