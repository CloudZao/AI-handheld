/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MD345_CORE_H
#define MD345_CORE_H

#include <stdbool.h>
#include <stdint.h>

enum { GAME_FRAME_SAMPLES = 400, GAME_SAMPLE_RATE = 24000 };

/* The game thread owns the active TF package and native framebuffer. */
int md_core_open(unsigned game);
void md_core_close(void);
void md_core_restored(void);

struct hub_frame;
bool md_core_step(uint32_t keys, int16_t *stereo, struct hub_frame *sample);
bool md_core_unchanged(void);
const uint16_t *md_core_fb(void);
#endif
