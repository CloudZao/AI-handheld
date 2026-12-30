/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "game/md_core.h"
#include "drivers/display/md_ge.h"
#include "drivers/power/hub_monitor.h"
#include "drivers/input/md_keys.h"
#include "services/storage/md_library.h"
#include "library.h"
#include "gale.h"
#include "ga_assets.h"
#include "ga_sd.h"
#include "cart.h"
#include "cart_io.h"
#include "cart_gfx.h"
#include "package_bank.h"

#include <string.h>
#include <rtthread.h>
#include <aic_core.h>
#include <aic_time.h>

enum { PLAY_NONE, PLAY_GALE, PLAY_CART };
static int playing;
static bool waiting;
static unsigned last_pad, lead = GA_DEFAULT_LEAD;
static GaView duel;
static CartList list;
/* 1280 bytes per row. Keep the GE source alignment stable across links. */
static uint16_t frame[640 * 480] __attribute__((aligned(256)));

static unsigned action_keys(uint32_t keys)
{
    unsigned pad = 0;
    if (keys & MD_KEY_LEFT) pad |= GA_LEFT;
    if (keys & MD_KEY_RIGHT) pad |= GA_RIGHT;
    if (keys & MD_KEY_UP) pad |= GA_UP;
    if (keys & MD_KEY_DOWN) pad |= GA_DOWN;
    if (keys & MD_KEY_A) pad |= GA_A;
    if (keys & MD_KEY_B) pad |= GA_B;
    if (keys & MD_KEY_X) pad |= GA_X;
    if (keys & MD_KEY_Y) pad |= GA_Y;
    if (keys & MD_KEY_R2) pad |= GA_R2;
    return pad;
}

static int open_package(const char *path, int engine)
{
    if (!g2_bank_hold(engine)) {
        if (!*cart_problem()) cart_error("游戏内存不足");
        return -RT_ERROR;
    }
#ifdef AIC_GE_NORMAL
    md_ge_init(frame);
#endif
    if (engine == G2_GALE) {
        if (!ga_resources_load(path) || !ga_assets_init() || !ga_lua_load(path)) {
            ga_lua_close();
            g2_bank_drop();
            return -RT_ERROR;
        }
        playing = PLAY_GALE;
        waiting = true;
        lead = GA_DEFAULT_LEAD;
        ga_capture(&duel);
        return RT_EOK;
    }
    if (engine == G2_CART) {
        if (!cart_load(path) || !cart_ok()) {
            cart_close();
            g2_bank_drop();
            return -RT_ERROR;
        }
        memset(frame, 0, sizeof frame);
        playing = PLAY_CART;
        waiting = false;
        return RT_EOK;
    }
    g2_bank_drop();
    return -RT_ERROR;
}

void md_core_close(void)
{
    if (playing == PLAY_GALE) ga_lua_close();
    if (playing == PLAY_CART) cart_close();
    g2_bank_drop();
    playing = PLAY_NONE;
    waiting = false;
    last_pad = 0;
}

void md_core_restored(void)
{
    last_pad=0;
    list=(CartList){0};
}

int md_core_open(unsigned game)
{
    md_core_close();
    cart_clear();
    const char *path=library_path(game);
    const LibGame *item=path?lib_get(game):NULL;
    if(!item || !library_ready()){
        cart_error("存储卡不可用");
        return -RT_EINVAL;
    }
    int rc=open_package(path,item->game);
    if(rc && !*cart_problem())cart_error("请检查游戏资源和脚本");
    return rc;
}

const uint16_t *md_core_fb(void)
{
    return frame;
}

bool md_core_unchanged(void)
{
    return playing == PLAY_CART && list.unchanged;
}

bool md_core_step(uint32_t keys, int16_t *stereo, struct hub_frame *sample)
{
    unsigned pad=action_keys(keys), down=action_keys(keys & ~last_pad);
    int16_t silent[GAME_FRAME_SAMPLES * 2];
    int16_t *pcm = stereo ? stereo : silent;
    if (playing == PLAY_NONE) return false;

    last_pad = keys;

    if (playing == PLAY_CART) {
        cart_step(pad, down, pcm);
        if (!cart_ok()) return false;
        cart_draw(&list, 0);
        if (!cart_ok()) return false;
        if (sample) sample->render=aic_get_time_us();
        /* Overlays go to the display buffers, leaving this game frame intact. */
        if (!list.unchanged) {
            static unsigned probe;
            if (sample) {
                list.profile=&sample->gfx;
                sample->gfx.samples=!(probe++ & 7u);
            }
            cart_render(&list, frame);
        }
        return cart_ok();
    }
    if (playing == PLAY_GALE) {
        if (waiting) {
            if (down & (GA_LEFT | GA_RIGHT)) {
                unsigned at = duel.tick;
                lead = (lead + ((down & GA_RIGHT) ? 1 : GA_ROSTER - 1)) % GA_ROSTER;
                ga_init(lead);
                ga_capture(&duel);
                duel.tick = at;
            }
            ++duel.tick;
            if (down & GA_A) {
                waiting = false;
                down = pad = 0;
            }
        }
        if (!waiting) {
            unsigned events = ga_step(pad, down);
            if (!ga_lua_ok()) return false;
            ga_capture(&duel);
            ga_pcm(pcm, events, duel.tick);
        } else {
            memset(pcm, 0, GAME_FRAME_SAMPLES * 2 * sizeof(*pcm));
        }
        if (sample) sample->render=aic_get_time_us();
        ga_render(&duel, frame, waiting);
        return true;
    }
    return false;
}
