/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "services/store/store_download.h"
#include "services/store/store_config.h"
#include "services/store/store_cache.h"
#include "services/store/store_pack.h"
#include "services/store/store_service.h"
#include "services/network/hub_wifi.h"
#include "services/network/hub_retry.h"
#include "services/network/hub_http.h"
#include "services/network/hub_json.h"
#include "services/storage/md_library.h"
#include <rtthread.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static bool parse_signed(const char *body,char *url,int cap)
{
    cJSON *root=cJSON_Parse(body);
    const cJSON *data=json_data(root);
    bool ok=cJSON_IsString(data) &&
            !strncmp(data->valuestring,"https://",8) && strlen(data->valuestring)<(size_t)cap;
    if(ok)snprintf(url,cap,"%s",data->valuestring);
    cJSON_Delete(root);
    return ok;
}

bool store_retry_wait(unsigned attempt,unsigned limit,const volatile bool *stop)
{
    if(attempt>=limit)return false;
    for(unsigned left=hub_retry_ms(attempt);left;){
        if(*stop || !hub_connected())return false;
        unsigned ms=left>100?100:left;
        rt_thread_mdelay(ms);
        left-=ms;
    }
    return !*stop && hub_connected();
}

/* Renew the signed URL on a transient failure. Never retry a local write
 * or a bad package. A queued install cancels the active thumbnail job. */
static int download_game(const struct store_entry *game,char *buf,bool thumb,const volatile bool *stop)
{
    char api[STORE_QUERY_CAP],url[768];
    int cap=thumb?THUMB_LIMIT:STORE_RESPONSE_MAX;
    if(!store_service_url(api,sizeof api,thumb?STORE_COVER_URL:STORE_DOWNLOAD_URL,0,game->id))return -3;
    for(unsigned attempt=1;;attempt++){
        if(*stop || !hub_connected())return -1;
        int rc=fetch_memory(api,buf,cap);
        if(rc==-4)return -3; /* API rejected request, no storage failure. */
        if(rc>=0){
            if(*stop || !parse_signed(buf,url,sizeof url))return -1;
            if(!thumb)dl_reset(game->size);
            rc=thumb?fetch_memory(url,buf,cap):fetch_file(url,STORE_TEMP,MD_FILE_MAX);
        }
        if((rc!=-1 && rc!=-2) || !store_retry_wait(attempt,thumb?2:3,stop))return rc;
    }
}

int store_download_cover(const struct store_entry *game,unsigned char *data,const volatile bool *stop)
{
    return download_game(game,(char *)data,true,stop);
}

enum store_dl store_download_install(const struct store_entry *game,bool replace,const volatile bool *stop)
{
    if(!hub_dirs())return library_ready()?DL_STORAGE:DL_CARD;
    if(!game || !store_valid_id(game->id))return DL_FAIL;
    char *json=malloc(STORE_RESPONSE_MAX+1);
    enum store_dl result=DL_OK;
    if(unlink(STORE_TEMP)){
        int err=rt_get_errno();
        if(err!=ENOENT && err!=-ENOENT)result=DL_STORAGE;
    }
    if(result==DL_OK)result=store_reclaim();
    if(result==DL_OK)result=store_space(game->size);
    int rc=json && result==DL_OK?download_game(game,json,false,stop):-1;
    free(json);
    if(result!=DL_OK)return result;
    if(rc==-4)return DL_STORAGE;
    if(rc==-6)return DL_RANGE;
    if(rc)return DL_FAIL;

    /* Never publish a package that failed verification or was cancelled.
     * Once unpacking has started its own transaction must finish. */
    if(!file_matches(STORE_TEMP,game->size,game->sha256))result=DL_HASH;
    else if(*stop)result=DL_FAIL;
    else result=store_unpack(STORE_TEMP,game->file,replace);
    if(unlink(STORE_TEMP))rt_kprintf("[store] temp cleanup failed\n");
    return result;
}
