/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "config/cloudzao_endpoints.h"
#include "services/store/store_service.h"

#define STORE_CA "config/certs/store_ca.inc"
#define STORE_OSS_CA "config/certs/store_oss_ca.inc"

#define ACTIVATE_PATH CONSOLE_PATH CONSOLE_ACTIVATE_SUFFIX
#define FIRMWARE_HOST CONSOLE_HOST
#define FIRMWARE_ORIGIN "http://" FIRMWARE_HOST
#define FIRMWARE_HTTP_ORIGIN "http://" FIRMWARE_HTTP_HOST ":" FIRMWARE_HTTP_PORT

#define HAS_CLOCK (NTP_NUMERIC[0] && NTP_FIRST[0] && NTP_SECOND[0])
#define HAS_CONSOLE (CONSOLE_HOST[0] && CONSOLE_PATH[0] && CONSOLE_ACTIVATE_SUFFIX[0] && HAS_CLOCK)
#define HAS_PROFILE (D126_ENABLE_PROFILE && DEVICE_HOST[0] && DEVICE_PATH[0] && DEVICE_FULL_QUERY[0] && DEVICE_INCREMENTAL_QUERY[0] && DEVICE_ACK_SUFFIX[0] && HAS_CONSOLE)

/* Independently configurable features. Empty service settings never enable
 * a cloud feature. The store is independent of the console and profile. */
#ifndef D126_ENABLE_STORE
#define D126_ENABLE_STORE 1
#endif
#ifndef D126_ENABLE_AI
#define D126_ENABLE_AI 1
#endif
#ifndef D126_ENABLE_PROFILE
#define D126_ENABLE_PROFILE 1
#endif
#ifndef D126_ENABLE_ONLINE_OTA
#define D126_ENABLE_ONLINE_OTA 1
#endif
#define HAS_AI (D126_ENABLE_AI && HAS_CONSOLE)
#define HAS_ONLINE_OTA (D126_ENABLE_ONLINE_OTA && HAS_CONSOLE)
#define HAS_STORE (D126_ENABLE_STORE && store_service_available())
