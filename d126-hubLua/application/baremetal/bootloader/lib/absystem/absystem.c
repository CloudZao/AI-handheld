/*
 * Copyright (c) 2022-2025, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 * Modified for the D126 handheld by the AI-handheld project, 2026-12-30.
 *
 * Authors: xuan.wen <xuan.wen@artinchip.com>
 */

#include <rtconfig.h>
#include <stdio.h>
#include <aic_core.h>
#include <stdlib.h>
#include <stdint.h>
#include <limits.h>
#include <string.h>
#include <absystem.h>
#include <env.h>

#define APPLICATION_PART           "os"
#define APPLICATION_PART_REDUNDAND "os_r"

static int slot(char *key)
{
    char *value = fw_getenv(key);

    if (!value || (value[0] != 'A' && value[0] != 'B') || value[1])
        return 0;
    return value[0];
}

static int count_value(char *key)
{
    char *value = fw_getenv(key);
    int count = 0;

    if (!value || !*value)
        return -1;
    while (*value) {
        if (*value < '0' || *value > '9' || count > (INT_MAX - 10) / 10)
            return -1;
        count = count * 10 + *value++ - '0';
    }
    return count;
}

static int fallback(int next)
{
    if (fw_env_write("osAB_next", next == 'A' ? "B" : "A") ||
        fw_env_write("bootcount", "0") ||
        fw_env_write("upgrade_available", "0"))
        return -1;
    return 0;
}

int aic_ota_check(void)
{
    char string[32];
    int count, limit, next, ret = -1;
    char *status;

    if (fw_env_open_checked())
        return -1;
    status = fw_getenv("upgrade_available");
    next = slot("osAB_next");
    if (!status || !next || !slot("osAB_now"))
        goto out;
    if (!strcmp(status, "0")) {
        ret = 0;
        goto out;
    }
    if (strcmp(status, "1"))
        goto out;

    limit = count_value("bootlimit");
    count = count_value("bootcount");
    if (limit < 0 || count < 0)
        goto out;
    if (limit < count) {
        pr_warn("Boot limit exceeded, reverting system slot\n");
        ret = fallback(next);
    } else {
        ret = fw_env_write("bootcount", itoa(count + 1, string, 10));
    }
    if (!ret)
        ret = fw_env_flush_checked();
out:
    fw_env_close();
    return ret;
}

/* Never start an uncounted trial. If the last recorded slot is already
 * the trial, persist the rollback first so the old OS cannot confirm it. */
int aic_get_previous_os(char *target_os)
{
    int next, now, ret = -1;
    char *status;

    if (fw_env_open_checked())
        return -1;
    next = slot("osAB_next");
    now = slot("osAB_now");
    status = fw_getenv("upgrade_available");
    if (!next || !now || !status || strcmp(status, "1"))
        goto out;
    if (next == now) {
        if (count_value("bootcount") <= 0 || fallback(next) ||
            fw_env_write("osAB_now", next == 'A' ? "B" : "A") ||
            fw_env_flush_checked())
            goto out;
    }
    strcpy(target_os, next == 'A' ? APPLICATION_PART_REDUNDAND : APPLICATION_PART);
    ret = 0;
out:
    fw_env_close();
    return ret;
}

static int select_slot(char *next_key, char *now_key)
{
    int next = slot(next_key);
    int now = slot(now_key);

    if (!next || !now)
        return -1;
    if (next != now && fw_env_write(now_key, next == 'A' ? "A" : "B"))
        return -1;
    return next;
}

int aic_get_os_to_startup(char *target_os)
{
    int os, ret = -1;

    if (fw_env_open_checked())
        return -1;
    os = select_slot("osAB_next", "osAB_now");
    if (os < 0 || select_slot("rodataAB_next", "rodataAB_now") < 0 ||
        select_slot("dataAB_next", "dataAB_now") < 0)
        goto out;
    ret = fw_env_flush_checked();
    if (!ret)
        strcpy(target_os, os == 'A' ? APPLICATION_PART : APPLICATION_PART_REDUNDAND);
out:
    fw_env_close();
    return ret;
}
