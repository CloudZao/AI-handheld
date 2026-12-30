/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "services/store/store_cache.h"
#include "services/store/store_config.h"
#include "services/network/hub_http.h"
#include "services/storage/md_library.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* The UI chooses a victim before starting the single cover worker.
 * A slot is visible only after its last pixel has been written. */
enum { CACHE_SLOTS=5, DISK_SLOTS=100 };
static struct slot {
    uint16_t *pixels;
    unsigned key;
} slots[CACHE_SLOTS];
static struct slot *pending;
/* A failed prefetch suppresses just that entry in the five-cover window. */
static unsigned failed[CACHE_SLOTS];
static unsigned selected;
static bool indexed;

const uint16_t *store_cover_px(unsigned index)
{
    if(index>=store_count())return NULL;
    for(unsigned i=0;i<CACHE_SLOTS;i++)
        if(slots[i].key==index+1)return slots[i].pixels;
    return NULL;
}

static unsigned distance(unsigned a,unsigned b,unsigned count)
{
    if(a>=count || b>=count)return count;
    unsigned d=a>b?a-b:b-a;
    return d<count-d?d:count-d;
}

static void mark_failed(unsigned index)
{
    for(unsigned i=0;i<CACHE_SLOTS;i++){
        if(!failed[i] || failed[i]==index+1){
            failed[i]=index+1;
            return;
        }
    }
}

int cache_next(unsigned focus)
{
    static const int offset[CACHE_SLOTS]={0,1,-1,2,-2};
    unsigned count=store_count();
    if(focus>=count)return -1;
    if(selected!=focus+1){
        selected=focus+1;
        for(unsigned i=0;i<CACHE_SLOTS;i++)
            if(failed[i]==selected || (failed[i] && distance(failed[i]-1,focus,count)>2))
                failed[i]=0;
    }
    for(int i=0;i<CACHE_SLOTS;i++){
        unsigned k=(focus+2*count+offset[i])%count;
        unsigned j=0;
        while(j<CACHE_SLOTS && failed[j]!=k+1)j++;
        if(j==CACHE_SLOTS && !store_cover_px(k))return k;
    }
    return -1;
}

uint16_t *cache_reserve(unsigned index)
{
    unsigned count=store_count();
    if(index>=count)return NULL;
    pending=slots;
    for(unsigned i=0;i<CACHE_SLOTS;i++){
        if(!slots[i].key){pending=&slots[i];break;}
        if(distance(slots[i].key-1,selected-1,count)>distance(pending->key-1,selected-1,count))
            pending=&slots[i];
    }
    pending->key=0;
    if(!pending->pixels)pending->pixels=malloc(THUMB_PIXELS*sizeof(uint16_t));
    if(!pending->pixels)mark_failed(index);
    return pending->pixels;
}

void cache_commit(unsigned index,bool success)
{
    if(!pending || index>=store_count())return;
    if(success && pending->pixels)pending->key=index+1;
    else mark_failed(index);
    pending=NULL;
}

void cache_retry(void)
{
    memset(failed,0,sizeof failed);
}

void cache_reselect(void)
{
    for(unsigned i=0;i<CACHE_SLOTS;i++)slots[i].key=0;
    pending=NULL;
    cache_retry();
    selected=0;
}

void cache_clear(void)
{
    cache_reselect();
    for(unsigned i=0;i<CACHE_SLOTS;i++){
        free(slots[i].pixels);
        slots[i].pixels=NULL;
    }
    indexed=false;
}

/* Only files owned by this cache are replaced. Limit disk usage to 100 slots. */
struct header {
    char id[40], sha[65];
    unsigned revision,size,crc;
};
/* The index is a lookup hint. A hit still needs the complete ID, digest,
 * revision and image CRC below. Storage is bounded even on a long list. */
static struct disk_entry {
    uint32_t tag;
    unsigned used;
} disk[DISK_SLOTS];
static unsigned newest;

static void cache_path(char *path,unsigned index)
{
    snprintf(path,64,STORE_CACHE_DIR "/CZ%02u.CCH",index);
}

/* Only the cover worker touches the index. Scan once after a direct miss. */
static void index_cache(void)
{
    memset(disk,0,sizeof disk);
    newest=1;
    DIR *dir=opendir(STORE_CACHE_DIR);
    if(dir){
        struct dirent *entry;
        while(!cancelled() && (entry=readdir(dir))){
            const char *name=entry->d_name;
            if(strncmp(name,"CZ",2) || strspn(name+2,"0123456789")!=2 || strcmp(name+4,".CCH"))continue;
            unsigned slot=(name[2]-'0')*10+name[3]-'0';
            if(slot>=DISK_SLOTS)continue;
            char path[64];
            cache_path(path,slot);
            FILE *f=fopen(path,"rb");
            if(!f)continue;
            struct header h;
            bool ok=fread(&h,1,sizeof h,f)==sizeof h;
            fclose(f);
            if(!ok || !h.id[0] || !memchr(h.id,0,sizeof h.id))continue;
            disk[slot].tag=md_crc(0,h.id,strlen(h.id));
            disk[slot].used=1;
        }
        closedir(dir);
        if(cancelled())return;
    }
    indexed=true;
}

static unsigned disk_slot(uint32_t tag)
{
    unsigned victim=0;
    for(unsigned i=0;i<DISK_SLOTS;i++){
        if(disk[i].used && disk[i].tag==tag)return i;
        if(disk[i].used<disk[victim].used)victim=i;
    }
    return victim;
}

static bool read_cover(const struct store_entry *g,unsigned slot,uint16_t *pixels,unsigned char *data)
{
    char path[64];
    cache_path(path,slot);
    FILE *f=fopen(path,"rb");
    if(!f)return false;
    struct header h;
    bool ok=fread(&h,1,sizeof h,f)==sizeof h && h.size && h.size<THUMB_LIMIT &&
        !strncmp(h.id,g->id,sizeof h.id) && !strncmp(h.sha,g->sha256,sizeof h.sha) &&
        h.revision==g->revision && fread(data,1,h.size,f)==h.size &&
        md_crc(0,data,h.size)==h.crc;
    fclose(f);
    return ok && game_cover(pixels,216,116,data,h.size);
}

static bool lookup(const struct store_entry *g,unsigned index,uint16_t *pixels,unsigned char *data)
{
    if(!g || cancelled())return false;
    if(!indexed){
        if(index!=~0u && read_cover(g,index%DISK_SLOTS,pixels,data))return true;
        if(cancelled())return false;
        index_cache();
        if(!indexed)return false;
    }
    uint32_t tag=md_crc(0,g->id,strlen(g->id));
    unsigned slot=disk_slot(tag);
    if(!disk[slot].used || disk[slot].tag!=tag || !read_cover(g,slot,pixels,data))return false;
    disk[slot].used=++newest;
    return true;
}

bool cache_read(unsigned index,uint16_t *pixels,unsigned char *data)
{
    return lookup(store_at(index),index,pixels,data);
}

/* The same worker serves catalog and cover jobs. On its way to the next
 * batch, try the selected disk image without blocking input or using HTTP.
 * Never read a changing view from this worker. The UI owns the five slots. */
static uint16_t *warm_pixels;
static const struct store_entry *volatile ready_entry;
void cache_warm(const struct store_entry *entry)
{
    unsigned char *data=malloc(THUMB_LIMIT+1);
    if(!data)return;
    uint16_t *pixels=malloc(THUMB_PIXELS*sizeof *pixels);
    if(pixels && lookup(entry,~0u,pixels,data)){
        warm_pixels=pixels;
        ready_entry=entry;
    }else free(pixels);
    free(data);
}

bool cache_publish(bool visible)
{
    const struct store_entry *g=ready_entry;
    if(!g)return false;
    bool changed=false;
    for(unsigned i=0;visible && i<store_count();i++){
        if(store_at(i)!=g)continue;
        if(!store_cover_px(i)){
            uint16_t *dst=cache_reserve(i);
            if(dst){
                memcpy(dst,warm_pixels,THUMB_PIXELS*sizeof *dst);
                cache_commit(i,true);
                changed=true;
            }
        }
        break;
    }
    free(warm_pixels);
    warm_pixels=NULL;
    ready_entry=NULL;
    return changed;
}

void cache_write(unsigned index,const unsigned char *data,unsigned size)
{
    const struct store_entry *g=store_at(index);
    if(!g || !size || size>=THUMB_LIMIT || cancelled())return;
    if(!indexed)index_cache();
    if(!indexed)return;
    char path[64];
    const char *tmp=STORE_CACHE_DIR "/THUMB.TMP";
    struct header h={0};
    strcpy(h.id,g->id);
    strcpy(h.sha,g->sha256);
    h.revision=g->revision;
    h.size=size;
    h.crc=md_crc(0,data,size);
    mkdir("/sdcard/Cache",0777);
    mkdir(STORE_CACHE_DIR,0777);
    FILE *f=fopen(tmp,"wb");
    if(!f)return;
    bool ok=fwrite(&h,1,sizeof h,f)==sizeof h && fwrite(data,1,size,f)==size;
    if(fclose(f))ok=false;
    if(!ok || cancelled()){unlink(tmp);return;}
    uint32_t tag=md_crc(0,g->id,strlen(g->id));
    unsigned slot=disk_slot(tag);
    cache_path(path,slot);
    unlink(path);
    if(rename(tmp,path)){unlink(tmp);disk[slot].used=0;return;}
    disk[slot].tag=tag;
    disk[slot].used=++newest;
}
