/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "services/store/store.h"

/* Synchronous worker calls. The scheduler owns the row and cancellation flag
 * until the call returns, including cleanup after a directory swap. */
bool store_retry_wait(unsigned attempt,unsigned limit,const volatile bool *stop);
/* data holds THUMB_LIMIT + 1 bytes. Returns byte count or a fetch error. */
int store_download_cover(const struct store_entry *game,unsigned char *data,const volatile bool *stop);
enum store_dl store_download_install(const struct store_entry *game,bool replace,const volatile bool *stop);
