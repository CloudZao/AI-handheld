/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
void hub_http_init(void);
struct connection;
struct connection *ws_open(const char *url,const char *token);
int ws_poll(struct connection *c);
void ws_close(struct connection *c);
bool ws_send(struct connection *c,int type,const void *data,unsigned size);
enum { WS_CONTROL=9 };
int ws_receive(struct connection *c,unsigned char *data,unsigned cap,unsigned *size);
/* cap is the payload limit. Callers reserve one extra byte for NUL. */
int fetch_memory(const char *url,char *buf,int cap);
enum { AVATAR_URL_MAX=2048, FETCH_BAD_URL=-5, FETCH_NO_MEMORY=-6, FETCH_BAD_IMAGE=-7 };
int fetch_avatar(const char *url,char *buf,int cap);
int fetch_original(const char *url,uint16_t *dst);
int fetch_file(const char *url,const char *path,unsigned limit);
bool file_matches(const char *tmp,unsigned size,const char *expected);
int console_activate(void);
int console_request(const char *body,char *buf,int cap);
bool firmware_url(const char *url);
int device_request(const char *path,const char *body,char *buf,int cap);
enum { DOWNLOAD_CORRUPT=-8, DOWNLOAD_SERVICE=-9 };
int device_download(const char *url,const char *tmp,unsigned size,const char *sha);

/* Only the owning task can cancel a request or update its UI. */
bool cancelled(void);
bool catalog_running(void);
bool ai_request(void);
void dl_reset(unsigned total);
void dl_progress(unsigned size,unsigned expect);
