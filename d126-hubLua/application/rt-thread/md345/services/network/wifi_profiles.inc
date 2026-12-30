/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A v1.2/v1.3 single record is already a valid one-entry list. */
#include <errno.h>
#include <sys/stat.h>
#ifndef PROFILE
#define PROFILE "/data/d126.wlan"
#endif
#define MAX_SAVED 10
struct wifi_profile { char ssid[33],key[64]; };
static struct wifi_profile profiles[MAX_SAVED];
static unsigned saved_count;
static volatile bool wifi_on;
static int profile_error;

bool hub_wifi_enabled(void){return wifi_on;}
bool hub_saved(void){return saved_count!=0;}
unsigned hub_saved_count(void){return saved_count;}
const char *hub_saved_name(unsigned i){return i<saved_count?profiles[i].ssid:"";}
int hub_saved_index(const char *name)
{
    for(unsigned i=0;i<saved_count;i++)if(!strcmp(name,profiles[i].ssid))return (int)i;
    return -1;
}

enum { PROFILE_ABSENT=-1, PROFILE_INVALID=-2, PROFILE_IO=-3 };

static int profile_size(const char *path)
{
    struct stat st;
    if(!stat(path,&st))return S_ISREG(st.st_mode)?st.st_size:PROFILE_IO;
    int err=rt_get_errno();
    return err==ENOENT || err==-ENOENT?PROFILE_ABSENT:PROFILE_IO;
}

static int read_profiles(const char *path,struct wifi_profile *list)
{
    int size=profile_size(path);
    if(size<0)return size;
    if((size_t)size>sizeof profiles || size%sizeof *list)return PROFILE_INVALID;
    FILE *f=fopen(path,"rb");
    if(!f)return PROFILE_IO;
    bool ok=fread(list,1,size,f)==(size_t)size && fgetc(f)==EOF && !ferror(f);
    if(fclose(f) || !ok)return PROFILE_IO;
    unsigned count=size/sizeof *list;
    for(unsigned i=0;i<count;i++){
        if(!list[i].ssid[0] || list[i].ssid[32] || list[i].key[63])return PROFILE_INVALID;
        for(unsigned j=0;j<i;j++)
            if(!strcmp(list[i].ssid,list[j].ssid))return PROFILE_INVALID;
    }
    return count;
}

static void publish_profiles(const struct wifi_profile *list,unsigned count)
{
    rt_enter_critical();
    memcpy(profiles,list,count*sizeof *list);
    memset(profiles+count,0,sizeof profiles-count*sizeof *list);
    saved_count=count;
    rt_exit_critical();
}

static bool keep_invalid(const char *path)
{
    char name[sizeof PROFILE ".bad99"];
    for(unsigned i=0;i<100;i++){
        snprintf(name,sizeof name,PROFILE ".bad%u",i);
        int size=profile_size(name);
        if(size==PROFILE_ABSENT)return !rename(path,name);
        if(size<0)return false;
    }
    return false;
}

/* Only a user save or forget may quarantine damaged records. A failed read
 * must be retried before composing a replacement, never treated as empty. */
static int load_profiles(bool repair)
{
    struct wifi_profile list[MAX_SAVED];
    int primary=read_profiles(PROFILE,list);
    if(primary==PROFILE_IO)return PROFILE_IO;
    if(primary>=0){
        publish_profiles(list,primary);
        return 0;
    }
    int backup=read_profiles(PROFILE ".bak",list);
    if(backup==PROFILE_IO)return PROFILE_IO;
    if(backup>=0)publish_profiles(list,backup);
    if(primary==PROFILE_INVALID && (!repair || !keep_invalid(PROFILE)))return PROFILE_INVALID;
    if(backup==PROFILE_INVALID && (!repair || !keep_invalid(PROFILE ".bak")))return PROFILE_INVALID;
    return backup>=0 && rename(PROFILE ".bak",PROFILE)?PROFILE_IO:0;
}

static void profiles_init(void)
{
    wifi_on=!hub_exists(PROFILE ".off");
    saved_count=0;
    profile_error=load_profiles(false);
}

static bool profiles_ready(void)
{
    if(profile_error)profile_error=load_profiles(true);
    return !profile_error;
}

/* Only worker or menu writes, never the background scan. */
static bool store_profiles(struct wifi_profile *next,unsigned count)
{
    if(count>MAX_SAVED)return false;
    FILE *f=fopen(PROFILE ".tmp","wb");
    if(!f)return false;
    bool ok=fwrite(next,sizeof *next,count,f)==count;
    if(fclose(f) || !ok){unlink(PROFILE ".tmp");return false;}
    int size=profile_size(PROFILE);
    if(size==PROFILE_IO)goto fail;
    if(size>=0){
        /* A power loss can leave a stale backup alongside a valid main file. */
        struct wifi_profile old[MAX_SAVED];
        int backup=read_profiles(PROFILE ".bak",old);
        if(backup==PROFILE_IO)goto fail;
        if(backup==PROFILE_INVALID && !keep_invalid(PROFILE ".bak"))goto fail;
        if(backup>=0 && unlink(PROFILE ".bak"))goto fail;
        if(rename(PROFILE,PROFILE ".bak"))goto fail;
    }
    if(rename(PROFILE ".tmp",PROFILE)){
        if(size>=0 && rename(PROFILE ".bak",PROFILE))profile_error=PROFILE_IO;
        goto fail;
    }
    unlink(PROFILE ".bak");
    publish_profiles(next,count);
    return true;
fail:
    unlink(PROFILE ".tmp");
    return false;
}

static bool save_network(const char *ssid,const char *key)
{
    if(!*ssid || strlen(ssid)>32 || !wifi_key_valid(strlen(key)))return false;
    if(!profiles_ready())return false;
    int old=hub_saved_index(ssid);
    if(old==0 && !strcmp(key,profiles[0].key))return true;
    if(old<0 && saved_count==MAX_SAVED)return false;
    struct wifi_profile next[MAX_SAVED]={0};
    strcpy(next[0].ssid,ssid);
    strcpy(next[0].key,key);
    unsigned n=1;
    for(unsigned i=0;i<saved_count;i++)if((int)i!=old)next[n++]=profiles[i];
    return store_profiles(next,n);
}

static bool remove_profile(unsigned index)
{
    if(index>=saved_count)return false;
    if(profile_error){
        struct wifi_profile selected=profiles[index];
        if(!profiles_ready() || index>=saved_count || strcmp(selected.ssid,profiles[index].ssid))return false;
    }
    struct wifi_profile next[MAX_SAVED]={0};
    unsigned n=0;
    for(unsigned i=0;i<saved_count;i++)if(i!=index)next[n++]=profiles[i];
    return store_profiles(next,n);
}
