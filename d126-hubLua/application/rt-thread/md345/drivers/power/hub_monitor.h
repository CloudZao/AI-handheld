/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "game/cart_gfx.h"

#ifndef HUB_POWER_PULSE_MS
#define HUB_POWER_PULSE_MS 100  /* PU7 half-period. Zero disables software shutdown. */
#endif
#ifndef HUB_HWMON_DEFAULT
#define HUB_HWMON_DEFAULT 1  /* Periodic diagnostics. Only FinSH development builds have hwmon on/off. */
#endif

bool hub_power_ready(void);
int hub_battery_mv(void);
enum { HUB_POWER_DELAY=20, HUB_POWER_DUE=HUB_POWER_DELAY+1 };
unsigned hub_shutdown_seconds(bool show);
void hub_power_off(void);

struct hub_meter {int pct,signal;bool charging,ap;int minute;};
struct hub_meter hub_read_meter(void);
void hub_monitor_start(void);
/* Cumulative, one writer per counter. The monitor only samples them. */
struct hub_display_stats { unsigned vsync,flips,stat_edges,icon_edges; };
extern volatile struct hub_display_stats hub_display;
struct hub_frame {
    uint32_t start, render, audio, copy, clean, pan, end;
    uint32_t wait_us;
    struct cart_profile gfx;
    bool reused;
};
bool hub_monitor_enabled(void);
void hub_frame_sample(const struct hub_frame *frame);
