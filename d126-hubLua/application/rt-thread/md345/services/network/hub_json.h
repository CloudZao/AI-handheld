/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "cJSON.h"
#include "services/network/hub_http.h"
#include <string.h>
cJSON *console_info(int *status);
static inline cJSON *json_data(const cJSON *root)
{
    cJSON *code=cJSON_GetObjectItemCaseSensitive(root,"code");
    return cJSON_IsNumber(code) && code->valuedouble==0?
           cJSON_GetObjectItemCaseSensitive(root,"data"):NULL;
}

static inline const char *json_text(const cJSON *item,const char *key)
{
    const cJSON *v=cJSON_GetObjectItemCaseSensitive(item,key);
    return cJSON_IsString(v)?v->valuestring:"";
}

static inline void copy_text(char *dst,size_t cap,const char *src)
{
    size_t n=strlen(src);
    if(n>=cap){
        n=cap-1;
        while(n && (src[n]&0xc0)==0x80)n--;
    }
    for(size_t i=0;i<n;i++)dst[i]=(unsigned char)src[i]<32?' ':src[i];
    dst[n]=0;
}

static inline cJSON *device_data(const char *path,const char *body)
{
    char buf[2*AVATAR_URL_MAX+2048];
    if(device_request(path,body,buf,sizeof buf)<=0)return NULL;
    cJSON *root=cJSON_ParseWithOpts(buf,NULL,1),*data=NULL;
    if(json_data(root))
        data=cJSON_DetachItemFromObjectCaseSensitive(root,"data");
    cJSON_Delete(root);
    return data;
}

