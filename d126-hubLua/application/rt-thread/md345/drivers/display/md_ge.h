/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MD_GE_H
#define MD_GE_H

#include <stdbool.h>
#include <stdint.h>

/* UI thread only. Inputs are clipped, native 640-wide RGB565 rows. */
void md_ge_init(uint16_t *frame);
bool md_ge_fill(uint16_t *dst,int x,int w,int h,uint16_t color);
bool md_ge_copy(uint16_t *dst,const uint16_t *src);
#endif
