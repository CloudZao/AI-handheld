#ifndef GA_ASSETS_H
#define GA_ASSETS_H

#ifdef GA_SD_PACKAGE
#include "package_bank.h"

/* Load once, before starting either mixer or renderer. Do not replace these
 * buffers during play: consumers hold pointers for the whole session. */
int ga_resources_load(const char *root);
int ga_read_exact(const char *root,const char *name,void *dest,unsigned size,unsigned crc32);

#ifdef G2_LIBRARY_BANK
#define ga_gfx (ga_bank->graphics)
#define ga_snd (ga_bank->audio)
void ga_resources_release(void);
void ga_sound_reset(void);
#else
extern struct ga_graphics ga_gfx;
extern struct ga_audio ga_snd;
#endif
int ga_stage_bind(void);
int ga_actor_bind(void);
int ga_ui_bind(void);
#endif
#endif
