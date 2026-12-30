/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>

struct hub_diag_board {
    int x, y, z;              /* SC7A20H signed 12-bit samples */
    int jack_raw, headphone;  /* PA7 ADC and plug state. -1 means unknown. */
    int usb, stat;            /* PA8 and PD0 raw levels */
    bool accel_ok, motor_on, led_on;
    unsigned pulses, lights;  /* Accepted requests only, no physical feedback */
};

/* UI thread only. One session owns PA7, the accelerometer and actuators. */
void hub_diag_board_enter(void);
void hub_diag_board_leave(void);
const struct hub_diag_board *hub_diag_board_poll(void);
bool hub_diag_board_pulse(void);
bool hub_diag_board_light(void);
