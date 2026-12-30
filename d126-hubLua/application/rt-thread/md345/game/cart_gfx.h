#ifndef CART_GFX_H
#define CART_GFX_H

struct cart_profile {
    unsigned fill,blit,scale,paged,culled,partial,samples;
    unsigned lookups,reads,read_us,cache_us,native,twice;
};

#ifdef GA_SD_PACKAGE
#include <stdint.h>
#include <lua.h>

typedef struct {
    int16_t x, y;
    uint16_t w, h;
    unsigned arg, op;
} CartCommand;

typedef struct {
    unsigned count;
    CartCommand *commands;
    int unchanged;
    int left,top,right,bottom;
    struct cart_profile *profile;
} CartList;

/* Only replace the bank between games, with the video consumer idle. */
void cart_gfx_close(void);
int cart_gfx_load(const char *root);
int cart_gfx_register(lua_State *L);

/* One Lua producer, one video consumer. Hand off a complete list before
 * rendering. Passing NULL ends recording without changing the last list. */
void cart_draw_begin(CartList *list);
void cart_render(const CartList *list, uint16_t *pixels);
#endif
#endif
