#ifndef CART_AUDIO_H
#define CART_AUDIO_H
#ifdef GA_SD_PACKAGE
#include <stdint.h>
int cart_audio_load(const char *root);
int cart_effect(unsigned id);
void cart_audio_close(void);
void cart_audio_reset(void);
/* 400 frames, 24 kHz S16 stereo. Seven event bits restart their respective
 * sample. Pitch and music gain are percentages; zero mutes that loop. */
void cart_pcm(int16_t *pcm,unsigned events,unsigned pitch,unsigned gain);
#endif
#endif
