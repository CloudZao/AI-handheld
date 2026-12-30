/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MD345_VIEW_H
#define MD345_VIEW_H

#include "game/md_core.h"
#include "drivers/power/hub_monitor.h"
#include "game/cart_save.h"

enum md_page { LIBRARY, CONTROLS, PLAYING, PAUSED };
enum md_notice { NOTICE_NONE, NOTICE_SAVE, NOTICE_LOAD, NOTICE_AUDIO, NOTICE_KEYS, NOTICE_LOADING, NOTICE_AUTO };

enum md_save_panel { SAVE_MENU, SAVE_PICK, LOAD_PICK };
enum md_save_op { SLOT_IDLE, SLOT_WRITE, SLOT_READ, SLOT_REMOVE, SLOT_QUIT, SLOT_NEW, SLOT_FINISH };
struct md_save_ui {
    bool enabled, startup, message, pending;
    enum md_save_panel panel;
    enum md_save_op confirm;
    unsigned menu, slot, retries;
    int status[4], result;
    uint64_t next_auto;
};

static inline unsigned md_first_save(const struct md_save_ui *s)
{
    for(unsigned i=0;i<4;i++)
        if(s->status[i]==SAVE_OK)return i;
    return 4;
}

struct md_ui {
    enum md_page page;
    unsigned game;
    enum md_notice notice;
    unsigned volume;
    bool leave;
    bool show_volume;
    struct hub_meter meter;
    struct md_save_ui saves;
};

/* Native panel scans right to left. Only this renderer knows its orientation. */
void md_draw(uint16_t *fb, const struct md_ui *ui);
#endif
