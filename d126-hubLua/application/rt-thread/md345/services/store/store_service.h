/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>

enum store_route { STORE_LIST_URL, STORE_COVER_URL, STORE_DOWNLOAD_URL };
enum { STORE_QUERY_CAP=320 };
bool store_service_available(void);
bool store_service_url(char *out,size_t cap,enum store_route route,unsigned page,const char *id);
