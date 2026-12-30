/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>

enum ota_state {
    OTA_SCAN, OTA_QUERY, OTA_DOWNLOAD, OTA_CHECK, OTA_FONT, OTA_WRITE, OTA_VERIFY, OTA_DONE,
    OTA_AVAILABLE, OTA_CURRENT, OTA_OFFLINE, OTA_AUTH, OTA_FAILED, OTA_REBOOT,
    OTA_NO_CARD, OTA_MISSING, OTA_FORMAT, OTA_BOARD_MISMATCH, OTA_SAME, OTA_OLDER,
    OTA_CHANGED, OTA_READ_ERROR, OTA_CORRUPT, OTA_FONT_ERROR, OTA_LAYOUT, OTA_ENV,
    OTA_FLASH_ERROR, OTA_VERIFY_ERROR, OTA_COMMIT_ERROR, OTA_MEMORY, OTA_TIMEOUT,
    OTA_CANCELLED, OTA_PENDING, OTA_ACTIVATE, OTA_POWER, OTA_UNAVAILABLE,
    OTA_SPACE, OTA_SOURCE, OTA_SERVICE, OTA_CANCEL_ASK, OTA_CLOCK, OTA_MOUNT_ERROR
};
static inline bool ota_reading(enum ota_state state)
{
    return state==OTA_SCAN || state==OTA_QUERY || state==OTA_CHECK || state==OTA_FONT;
}
static inline bool ota_progressing(enum ota_state state)
{
    return state==OTA_CHECK || state==OTA_FONT || state==OTA_WRITE || state==OTA_VERIFY;
}
extern volatile unsigned ota_percent;
extern volatile bool ota_busy;
void ota_low_power(void);
void ota_local(void);
void ota_watch(bool cancel);
void ota_download_key(bool confirm);
extern volatile enum ota_state ota_state;
extern char ota_version[32];
extern bool ota_online;
void ota_query(void);
bool ota_query_cancelled(void);
void ota_start(void);
void ota_boot(void);
bool ota_boot_poll(bool idle);
void ota_boot_cancel(void);
void ota_defer(void);
bool ota_should_prompt(void);
bool ota_take_activation(char code[7]);
bool ota_check_activation(char code[7]);
