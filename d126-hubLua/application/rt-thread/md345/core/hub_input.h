/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "core/hub.h"

/* Use only the axis that the current control actually displays. */
static inline int hub_axis_step(uint32_t k,uint32_t prev,uint32_t next)
{
    return !!(k&next)-!!(k&prev);
}
static inline int hub_vertical_step(uint32_t k)
{
    return hub_axis_step(k,MD_KEY_UP,MD_KEY_DOWN);
}
static inline int hub_horizontal_step(uint32_t k)
{
    return hub_axis_step(k,MD_KEY_LEFT,MD_KEY_RIGHT);
}
static inline int hub_scroll_step(uint32_t k)
{
    return hub_axis_step(k,MD_KEY_SCROLL_UP,MD_KEY_SCROLL_DOWN);
}
static inline unsigned hub_wrap(unsigned i,int delta,unsigned n)
{
    return n?(i+n+delta)%n:0;
}

/* Private launcher interface. Only hub_input normalizes key combinations.
 * Page handlers run on the UI thread and receive the same pressed mask. */
bool hub_library_input(struct md_ui *ui,uint32_t k,bool *redraw);
void hub_remove_input(struct md_ui *ui,uint32_t k);
void hub_menu_input(struct md_ui *ui,uint32_t k);
void hub_keyboard_input(struct md_ui *ui,uint32_t k);
void hub_ai_input(uint32_t k,bool *redraw);
void hub_profile_input(uint32_t k);
void hub_ota_input(uint32_t k,bool *redraw);
void hub_store_input(struct md_ui *ui,uint32_t k,bool *redraw);
void hub_wifi_input(struct md_ui *ui,uint32_t k,bool *redraw);
void hub_transfer_input(struct md_ui *ui,uint32_t k,bool *redraw);

/* State shared only at page boundaries. */
enum hub_menu hub_menu_focus(void);
bool hub_status_changed(unsigned token);
void hub_probe_update(bool online);
bool hub_update_usb_wait(void);
void hub_count_matches(void);
void hub_password_done(bool submit);
void hub_store_enter(unsigned game);
void hub_store_edit_poll(bool *redraw);
void hub_store_submit_search(void);
