/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "config/api_endpoints.h"
#include <stdio.h>
#include <string.h>

static bool id_ok(const char *s)
{
    return s && *s && strlen(s)<=36 &&
           s[strspn(s,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")]=='\0';
}

bool store_service_available(void)
{
    return D126_ENABLE_STORE && STORE_HOST[0] && STORE_PATH[0] &&
           STORE_COVER[0] && STORE_DOWNLOAD[0] && HAS_CLOCK;
}

bool store_service_url(char *out,size_t cap,enum store_route route,unsigned page,const char *id)
{
    if(!out || !cap)return false;
    *out=0;
    if(!store_service_available() || (unsigned)route>STORE_DOWNLOAD_URL ||
       (route!=STORE_LIST_URL && !id_ok(id)))return false;
    const char *format=route==STORE_LIST_URL?"https://" STORE_HOST STORE_PATH:
                       route==STORE_COVER_URL?"https://" STORE_HOST STORE_COVER:
                       "https://" STORE_HOST STORE_DOWNLOAD;
    int n=route==STORE_LIST_URL?snprintf(out,cap,format,page):snprintf(out,cap,format,id);
    if(n>0 && (size_t)n<cap && n<STORE_QUERY_CAP)return true;
    *out=0;
    return false;
}
