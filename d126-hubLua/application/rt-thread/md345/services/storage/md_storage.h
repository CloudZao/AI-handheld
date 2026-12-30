/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MD345_STORAGE_H
#define MD345_STORAGE_H

#include <stdbool.h>
#include <stddef.h>

/* Call at startup, after the board mount table and before md_core_open().
 * Failure disables persistence for this boot. The games can still run. */
bool md_storage_init(void);
bool md_storage_ready(void);
bool md_resource_read(size_t offset, void *buf, size_t len);

#endif
