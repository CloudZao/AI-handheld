#ifndef MD345_KEYS_H
#define MD345_KEYS_H

#include <stdint.h>

enum {
    MD_KEY_UP       = 1u << 0,
    MD_KEY_DOWN     = 1u << 1,
    MD_KEY_LEFT     = 1u << 2,
    MD_KEY_RIGHT    = 1u << 3,
    MD_KEY_A        = 1u << 4,
    MD_KEY_B        = 1u << 5,
    MD_KEY_X        = 1u << 6,
    MD_KEY_Y        = 1u << 7,
    MD_KEY_START    = 1u << 8,
    MD_KEY_SELECT   = 1u << 9,
    MD_KEY_L1       = 1u << 10,
    MD_KEY_R1       = 1u << 11,
    MD_KEY_L2       = 1u << 12,
    MD_KEY_R2       = 1u << 13,
    MD_KEY_L3       = 1u << 14,
    MD_KEY_R3       = 1u << 15,
    MD_KEY_VOL_UP   = 1u << 16,
    MD_KEY_VOL_DOWN = 1u << 17,
    /* Logical UI inputs, never sent to a game. */
    MD_KEY_SCROLL_UP   = 1u << 18,
    MD_KEY_SCROLL_DOWN = 1u << 19
};

#define MD_VERTICAL (MD_KEY_UP | MD_KEY_DOWN)
#define MD_HORIZONTAL (MD_KEY_LEFT | MD_KEY_RIGHT)
#define MD_SCROLL (MD_KEY_SCROLL_UP | MD_KEY_SCROLL_DOWN)

/* Give physical direction buttons priority on each axis. Preserve both
 * sticks in-game, but never move a menu selection with the reading stick. */
static inline uint32_t md_key_directions(uint32_t gpio, uint32_t left,
                                         uint32_t right, int playing)
{
    uint32_t analog = left | (playing ? right : 0);
    if (!(gpio & MD_HORIZONTAL)) gpio |= analog & MD_HORIZONTAL;
    if (!(gpio & MD_VERTICAL)) gpio |= analog & MD_VERTICAL;
    if ((gpio & MD_HORIZONTAL) == MD_HORIZONTAL) gpio &= ~MD_HORIZONTAL;
    if ((gpio & MD_VERTICAL) == MD_VERTICAL) gpio &= ~MD_VERTICAL;
    if (!playing) {
        if ((right & MD_VERTICAL) == MD_KEY_UP) gpio |= MD_KEY_SCROLL_UP;
        if ((right & MD_VERTICAL) == MD_KEY_DOWN) gpio |= MD_KEY_SCROLL_DOWN;
    }
    return gpio;
}

/* One poll per sample on the main thread. Buttons are active high. */
int md_keys_init(void);
uint32_t md_keys_read(void);
uint32_t md_keys_read_ui(void);

/* Same-thread view of the last poll, before merging sticks with the D-pad. */
struct md_key_sources {
    uint32_t gpio;
    struct {
        int x, y, cx, cy;
        uint8_t inverted; /* raw X/Y decrease toward screen right/down */
        uint32_t directions;
    } stick[2];
};
void md_keys_sources(struct md_key_sources *out);

#endif
