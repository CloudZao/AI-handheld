/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <time.h>

void hub_clock_start(void);
void hub_clock_disconnected(void);
void hub_clock_retry(void);
enum hub_clock_error { CLOCK_OK, CLOCK_DNS, CLOCK_SEND, CLOCK_TIMEOUT, CLOCK_INVALID, CLOCK_START };
enum hub_clock_error hub_clock_error(void);
int hub_clock_minute(void);
time_t hub_utc(void);
