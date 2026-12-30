#ifndef CART_H
#define CART_H
#ifdef GA_SD_PACKAGE
#include "cart_gfx.h"
#include "cart_audio.h"
#include "cart_save.h"

/* The simulation thread owns the VM. The video thread only consumes lists. */
int cart_load(const char *root);
/* Only after rendering of the previous cart's lists has stopped. */
void cart_close(void);
int cart_ok(void);
void cart_init(int title);
unsigned cart_demo(void);
void cart_step(unsigned held,unsigned pressed,int16_t *pcm);
int cart_x(void);
int cart_score(void);
void cart_draw(CartList *list,int page);

/* Only at a simulation boundary, with the renderer idle. The two queries
 * return booleans, the four slot operations return enum save_result. */
int cart_saves(void);
int cart_checkpoint(void); /* Consume a request raised by step(). */
/* A pending checkpoint owns an encoded copy of that tick's progress. */
int cart_capture(void);
int cart_flush(void);
void cart_discard(void);
int cart_save(unsigned slot);
int cart_restore(unsigned slot);
int cart_slot(unsigned slot);
int cart_erase(unsigned slot);
#endif
#endif
