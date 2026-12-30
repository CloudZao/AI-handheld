/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MD345_CONTROL_H
#define MD345_CONTROL_H
#include "drivers/input/md_keys.h"
#include "ui/md_view.h"

enum md_action { NONE, REDRAW, LAUNCH, PAUSE, RESUME, EXIT_GAME, SLOT_ACTION };
void md_saves_open(struct md_ui *ui);
void md_saves_pause(struct md_ui *ui, bool allow_write);
enum md_action md_saves_apply(struct md_ui *ui, bool allow_write);
bool md_saves_tick(struct md_ui *ui, uint64_t now, bool allow_write);
enum md_action md_press(struct md_ui *ui, uint32_t pressed);
#endif
