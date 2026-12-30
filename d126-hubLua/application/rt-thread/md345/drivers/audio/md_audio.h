/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MD345_AUDIO_H
#define MD345_AUDIO_H

#include <stdint.h>
#include <stdbool.h>

/* Single producer. Each NTSC frame supplies 400 interleaved stereo pairs. */
int md_audio_init(unsigned int sample_rate);
void md_audio_submit(const int16_t *stereo, unsigned int frames);
void md_audio_volume(unsigned int percent);
void md_audio_deinit(void);
int md_mic_start(void);
/* Stop accepting DMA periods. Already recorded samples remain readable. */
void md_mic_release(void);
int md_mic_read(int16_t *mono,unsigned limit);
void md_mic_stop(void);
bool md_audio_space(void);

/* Diagnostic playback owns the device exclusively until md_audio_deinit.
 * Select physical amplifiers, not stereo slots on the mono ES8311. */
int md_audio_test_open(bool first,bool second); /* both false for headphones */
void md_audio_test_headphones(void); /* only during owned diagnostic playback */
int md_audio_test_pending(void); /* queued periods, negative on failure */

#endif
