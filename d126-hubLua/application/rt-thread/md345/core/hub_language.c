/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub.h"
#include "services/storage/md_storage.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* The system language belongs to the launcher, independent of the TF card. */
#define LANGUAGE_PATH "/data/language"
static bool use_english;

bool hub_english(void)
{
    return use_english;
}

static bool read_language(const char *path,bool *english)
{
    FILE *f=fopen(path,"rb");
    if(!f)return false;
    char tag[3];
    bool ok=fread(tag,1,sizeof tag,f)==2 && !ferror(f);
    fclose(f);
    if(!ok || (memcmp(tag,"en",2) && memcmp(tag,"zh",2)))return false;
    *english=!memcmp(tag,"en",2);
    return true;
}

void hub_language_load(void)
{
    use_english=false;
    if(md_storage_ready() && !read_language(LANGUAGE_PATH,&use_english))
        read_language(LANGUAGE_PATH ".bak",&use_english);
}

bool hub_language_set(bool english)
{
    if(english==use_english)return true;
    if(!md_storage_ready())return false;
    FILE *f=fopen(LANGUAGE_PATH ".tmp","wb");
    if(!f)return false;
    bool ok=fwrite(english?"en":"zh",1,2,f)==2;
    if(fclose(f) || !ok)goto fail;
    /* DFS may not replace an existing file. Keep the old value until commit. */
    bool previous;
    if(hub_exists(LANGUAGE_PATH)){
        if(!hub_exists(LANGUAGE_PATH ".bak") || read_language(LANGUAGE_PATH,&previous)){
            if(hub_exists(LANGUAGE_PATH ".bak") && unlink(LANGUAGE_PATH ".bak"))goto fail;
            if(rename(LANGUAGE_PATH,LANGUAGE_PATH ".bak"))goto fail;
        }else if(unlink(LANGUAGE_PATH))goto fail; /* Retain any valid backup. */
    }
    if(rename(LANGUAGE_PATH ".tmp",LANGUAGE_PATH)){
        if(hub_exists(LANGUAGE_PATH ".bak"))rename(LANGUAGE_PATH ".bak",LANGUAGE_PATH);
        goto fail;
    }
    unlink(LANGUAGE_PATH ".bak");
    use_english=english;
    return true;
fail:
    unlink(LANGUAGE_PATH ".tmp");
    return false;
}
