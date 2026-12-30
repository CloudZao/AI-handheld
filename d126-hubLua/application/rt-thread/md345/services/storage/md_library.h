/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool game_cover(uint16_t *dst,int dw,int dh,const unsigned char *data,int len);
/* RT-Thread DFS uses signed 32-bit file offsets on D126. */
#define MD_FILE_MAX 0x7fffffffu
struct scan_result { unsigned added, existing, invalid, first; };
bool hub_usb_active(void);
bool library_present(void);
bool library_ready(void);
bool library_scanned(void);
unsigned library_revision(void);
#define FONT_DIR "/sdcard/Fonts"
struct md_glyph {
    uint32_t code;
    uint8_t body[18*20/2],title[32*34/2];
};
void library_font_close(bool clear_cache);
const struct md_glyph *library_glyph(unsigned code);
bool library_mount(void);
bool library_release(void);
bool library_scan(struct scan_result *result);
unsigned library_find(const char *path);
bool hub_dirs(void);
unsigned library_count(void);
const char *library_path(unsigned index);
const char *library_name(unsigned index);
enum { COVER_W=216, COVER_H=116, COVER_SLOTS=4 };
const uint16_t *library_art(unsigned game);
bool library_remove(unsigned game,bool *extra);
uint32_t md_crc(uint32_t crc,const void *data,size_t n);
