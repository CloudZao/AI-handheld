/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub.h"
#include "config/hub_product.h"
#include "lua/lua.h"
#include <aic_core.h>
#include <aic_common.h>
#include <ram_param.h>
#include <fal.h>
#include <stdio.h>

/* Report physical capacities, independent of the save partition and heap. */
void hub_device_info(struct hub_device *info)
{
    const struct fal_flash_dev *nor = fal_init_check() ?
        fal_flash_device_find(FAL_USING_NOR_FLASH_DEV_NAME) : NULL;
    info->chip = aic_get_chip_name();
    info->board = HUB_BOARD;
    info->runtime = LUA_RELEASE;
    info->build = __DATE__ " " __TIME__;
    info->flash_mib = nor ? nor->len / (1024 * 1024) : 0;
    info->ram_mib = aic_get_ram_size() / (1024 * 1024);
    snprintf(info->system, sizeof info->system, "Luban-Lite %d.%d.%d",
             LL_VERSION, LL_SUBVERSION, LL_REVISION);
}
