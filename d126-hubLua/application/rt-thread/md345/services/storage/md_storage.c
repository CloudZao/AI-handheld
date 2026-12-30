/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "services/storage/md_storage.h"

#include <stdint.h>
#include <string.h>
#include <rtdevice.h>
#include <dfs_fs.h>
#include <fal.h>
#include <sfud.h>
#include <aic_core.h>

/* D126 demo124 NOR image_cfg.json. Do not provision another layout. */
enum {
    DATA_OFFSET = 0xf00000,
    DATA_BYTES = 512 * 1024,
    ERASE_BYTES = 4096
};

static bool ready;

bool md_storage_ready(void)
{
    return ready;
}

/* The Lua image stores read-only glyphs directly in the rodata partition. */
bool md_resource_read(size_t offset, void *buf, size_t len)
{
    static const struct fal_partition *part;
    static const struct fal_flash_dev *flash;
    if (!part && fal_init_check()) {
        part = fal_partition_find("rodata");
        if (part && !strcmp(part->flash_name, FAL_USING_NOR_FLASH_DEV_NAME))
            flash = fal_flash_device_find(part->flash_name);
    }
    const sfud_flash *chip = flash ? flash->user_data : NULL;
    if (!chip || !chip->init_ok || offset > part->len || len > part->len - offset)
        return false;
    return sfud_read(chip, flash->addr + part->offset + offset, len, buf) == SFUD_SUCCESS;
}

static bool unavailable(const char *why)
{
    rt_kprintf("[md] saves disabled: %s\n", why);
    return false;
}

static bool valid_layout(const struct fal_flash_dev *flash, rt_device_t dev)
{
    if (!flash || flash->addr || flash->len < DATA_OFFSET + DATA_BYTES ||
        flash->blk_size != ERASE_BYTES || !dev || dev->type != RT_Device_Class_MTD)
        return false;
    const struct rt_mtd_nor_device *nor = RT_MTD_NOR_DEVICE(dev);
    if (nor->block_start || nor->block_size != ERASE_BYTES ||
        nor->block_end != DATA_BYTES / ERASE_BYTES)
        return false;

    size_t count;
    const struct fal_partition *parts = fal_get_partition_table(&count);
    bool found = false;
    for (size_t i = 0; parts && i < count; ++i) {
        const struct fal_partition *p = &parts[i];
        const bool same_flash = !strcmp(p->flash_name, flash->name);
        if (p->magic_word != FAL_PART_MAGIC_WORD)
            return false;
        if (!strcmp(p->name, "data")) {
            if (found || !same_flash || p->offset != DATA_OFFSET || p->len != DATA_BYTES)
                return false;
            found = true;
        } else if (same_flash) {
            size_t start = p->offset;
            if (start > flash->len || p->len > flash->len - start ||
                (start < DATA_OFFSET + DATA_BYTES && start + p->len > DATA_OFFSET))
                return false;
        }
    }
    return found;
}

static bool erased(const struct fal_flash_dev *flash)
{
    const sfud_flash *chip = flash->user_data;
    if (!chip || !chip->init_ok || chip->chip.capacity != flash->len)
        return false;

    uint8_t block[ERASE_BYTES] __attribute__((aligned(CACHE_LINE_SIZE)));
    for (unsigned off = 0; off < DATA_BYTES; off += sizeof(block)) {
        memset(block, 0, sizeof(block));
        if (sfud_read(chip, DATA_OFFSET + off, sizeof(block), block) != SFUD_SUCCESS)
            return false;
        for (unsigned i = 0; i < sizeof(block); i++)
            if (block[i] != 0xff)
                return false;
    }
    return true;
}

static bool mounted(rt_device_t dev)
{
    const struct dfs_filesystem *fs = dfs_filesystem_lookup("/data");
    return fs && fs->dev_id == dev && fs->ops && fs->data &&
           !strcmp(fs->path, "/data") && !strcmp(fs->ops->name, "lfs");
}

static bool available_to_mount(rt_device_t dev)
{
    /* DFS lookup falls back to the root ROMFS when /data is unmounted. */
    const struct dfs_filesystem *fs = dfs_filesystem_lookup("/data");
    return fs && !strcmp(fs->path, "/") && !dev->ref_count &&
           !dfs_filesystem_get_mounted_path(dev);
}

bool md_storage_init(void)
{
    ready = false;
    if (!fal_init_check())
        return unavailable("FAL not initialized");
    const struct fal_flash_dev *flash = fal_flash_device_find(FAL_USING_NOR_FLASH_DEV_NAME);
    rt_device_t dev = rt_device_find("data");
    if (!valid_layout(flash, dev))
        return unavailable("unexpected NOR data partition");

    if (!mounted(dev)) {
        if (!available_to_mount(dev))
            return unavailable("data device or mount point unavailable");
        if (dfs_mount("data", "/data", "lfs", 0, RT_NULL) != 0) {
            if (!erased(flash))
                return unavailable("data not blank or unreadable; format skipped");
            if (!available_to_mount(dev))
                return unavailable("data in use; format skipped");
            rt_kprintf("[md] creating LittleFS on verified blank 512 KiB data partition\n");
            if (dfs_mkfs("lfs", "data") != 0 ||
                dfs_mount("data", "/data", "lfs", 0, RT_NULL) != 0)
                return unavailable("LittleFS creation or mount failed");
        }
        if (!mounted(dev))
            return unavailable("unexpected save mount");
    }
    ready = true;
    rt_kprintf("[md] saves ready\n");
    return true;
}
