/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#if __has_include("cloudzao_local.h")
#include "cloudzao_local.h"
#else
#define STORE_HOST ""
#define STORE_PATH ""
#define STORE_DOWNLOAD ""
#define STORE_COVER ""
#define DEVICE_HOST ""
#define DEVICE_PATH ""
#define CONSOLE_HOST ""
#define CONSOLE_PATH ""
#define FIRMWARE_HTTP_HOST ""
#define FIRMWARE_HTTP_PORT ""
#define FIRMWARE_HTTP_PATH ""
#define NTP_NUMERIC ""
#define NTP_FIRST ""
#define NTP_SECOND ""
#define CONSOLE_ACTIVATE_SUFFIX ""
#define DEVICE_FULL_QUERY ""
#define DEVICE_INCREMENTAL_QUERY ""
#define DEVICE_ACK_SUFFIX ""
#endif
