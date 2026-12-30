/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MD_CART_SAVE_H
#define MD_CART_SAVE_H

#define CART_SAVE_MAX 16384

enum save_result {
    SAVE_OK = 0, SAVE_EMPTY, SAVE_INVALID, SAVE_VERSION,
    SAVE_IO, SAVE_MEMORY, SAVE_FORMAT, SAVE_UNAVAILABLE
};

/* Single game thread only. Slot 0 is automatic, slots 1..3 are manual.
 * Pass NULL, NULL to probe. Otherwise data must hold CART_SAVE_MAX bytes.
 * Only SAVE_OK makes the returned bytes valid. */
int save_read(const char *id, unsigned version, unsigned slot, void *data, unsigned *size);
int save_write(const char *id, unsigned version, unsigned slot, const void *data, unsigned size);
int save_delete(const char *id, unsigned slot);

#endif
