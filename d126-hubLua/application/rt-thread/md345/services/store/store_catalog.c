/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "services/store/store_index.h"
#include "services/store/store_config.h"
_Static_assert(STORE_PAGE_SIZE==STORE_CAPACITY,"store page size");
#include "config/hub_product.h"
#include "services/network/hub_json.h"
#include "game/library.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <strings.h>

#define HEX_DIGITS "0123456789abcdefABCDEF"

bool store_valid_id(const char *id)
{
    if(strlen(id)!=36)return false;
    for(unsigned i=0;i<36;i++){
        bool dash=i==8 || i==13 || i==18 || i==23;
        if(dash?id[i]!='-':!strchr(HEX_DIGITS,id[i]))return false;
    }
    return true;
}

/* Match the package reader and library before advertising a download. */
bool store_game_dir(const char *file,char *dir,size_t cap)
{
    size_t n=strlen(file);
    if(n<5 || n-4>=cap || strcasecmp(file+n-4,".CZL"))return false;
    memcpy(dir,file,n-4);
    dir[n-4]=0;
    return lib_folder(dir)!=0;
}

bool store_path(const char *file,char *path,size_t cap)
{
    char id[64];
    if(!store_game_dir(file,id,sizeof id))return false;
    int n=snprintf(path,cap,STORE_ROOT "/%s",id);
    return n>0 && (size_t)n<cap;
}

void store_trim(struct catalog *out,unsigned keep)
{
    if(out->index){
        if(!keep)store_reset(out);
        return;
    }
    while(out->count>keep){
        struct store_entry *g=&out->games[--out->count];
        if(g->intro){
            out->intro_bytes-=strlen(g->intro)+1;
            free(g->intro);
            g->intro=NULL;
        }
    }
}

/* Rows stay at stable addresses until release. Only lightweight pointers move
 * when a batch arrives or the user changes filters. */
enum { BLOCK_ROWS=12, INDEX_BUCKETS=257, SIGNATURES=8 };
struct store_item {
    struct store_entry entry;
    struct store_item *next;
    unsigned ordinal;
};
struct store_block {
    struct store_block *next;
    unsigned count;
    struct store_item rows[];
};
struct store_index {
    struct store_block *first,*last;
    struct store_item *buckets[INDEX_BUCKETS],**view;
    const char **genres;
    unsigned capacity,genre_count,stalled;
    uint32_t signatures[SIGNATURES];
};

static void free_blocks(struct store_block *block)
{
    while(block){
        struct store_block *next=block->next;
        for(unsigned i=0;i<block->count;i++)free(block->rows[i].entry.intro);
        free(block);
        block=next;
    }
}

void store_reset(struct catalog *out)
{
    struct store_index *idx=out->index;
    if(idx){
        free_blocks(idx->first);
        free(idx->view);
        free(idx->genres);
        free(idx);
    }else store_trim(out,0);
    memset(out,0,sizeof *out);
}

static bool listed(const struct catalog *out,const char *id)
{
    for(unsigned i=0;i<out->count;i++)
        if(!strcasecmp(out->games[i].id,id))return true;
    return false;
}

static unsigned downloads(const cJSON *item)
{
    const cJSON *value=cJSON_GetObjectItemCaseSensitive(item,"downloads");
    if(cJSON_IsNumber(value) && value->valuedouble>0)
        return value->valuedouble>=UINT32_MAX?UINT32_MAX:(unsigned)value->valuedouble;
    if(!cJSON_IsString(value))return 0;
    unsigned count=0;
    for(const char *s=value->valuestring;*s;s++){
        if(*s<'0' || *s>'9')return 0;
        unsigned digit=*s-'0';
        count=count>(UINT32_MAX-digit)/10?UINT32_MAX:count*10+digit;
    }
    return count;
}

static const char *translation(const cJSON *item,const char *camel,const char *snake)
{
    const char *s=json_text(item,camel);
    if(s[strspn(s," \t\r\n")])return s;
    s=json_text(item,snake);
    return s[strspn(s," \t\r\n")]?s:"";
}

/* Return the unfiltered page size, so other device types do not stop paging. */
int store_parse(struct catalog *out,const char *body)
{
    if(!out || !body || out->index || out->count>STORE_CAPACITY || out->intro_bytes>STORE_INTRO_BUDGET)return -1;
    unsigned before=out->count;
    cJSON *root=cJSON_ParseWithOpts(body,NULL,1);
    const cJSON *data=json_data(root);
    int rows=-1;
    if(cJSON_IsArray(data)){
        rows=0;
        out->page_signature=2166136261u;
        const cJSON *item;
        cJSON_ArrayForEach(item,data){
            rows++;
            /* Ignore expiring URL parameters when detecting a stuck server. */
            for(const unsigned char *p=(const unsigned char *)json_text(item,"id");*p;p++)
                out->page_signature=(out->page_signature^*p)*16777619u;
            if(strcmp(json_text(item,"status"),"PUBLISHED"))continue;
            const cJSON *devices=cJSON_GetObjectItemCaseSensitive(item,"devices"),*device;
            if(!cJSON_IsArray(devices))continue;
            cJSON_ArrayForEach(device,devices)
                if(cJSON_IsString(device) && (!strcmp(device->valuestring,HUB_BOARD) ||
                   !strcmp(device->valuestring,PREVIOUS_BOARD) ||
                   !strcmp(device->valuestring,LEGACY_BOARD)))break;
            if(!device)continue;
            const char *id=json_text(item,"id"),*sha=json_text(item,"sha256"),*file=json_text(item,"fileName");
            char dir[sizeof ((LibGame *)0)->dir];
            if(!store_valid_id(id) || strlen(sha)!=64 || strspn(sha,HEX_DIGITS)!=64 ||
               strlen(file)>=sizeof out->games[0].file || !store_game_dir(file,dir,sizeof dir))continue;
            const char *original=json_text(item,"title");
            const char *english=translation(item,"titleEn","title_en");
            const char *title=out->english && *english?english:original;
            if(!title[strspn(title," \t\r\n")])continue;
            /* A legacy board or overlapping page may repeat an earlier UUID. */
            if(listed(out,id))continue;
            if(out->count>=STORE_CAPACITY){rows=-2;break;}
            const char *intro=out->english?translation(item,"introEn","intro_en"):"";
            if(!*intro)intro=json_text(item,"intro");
            size_t bytes=*intro?strlen(intro)+1:0;
            if(bytes>STORE_INTRO_BUDGET-out->intro_bytes){rows=-3;break;}
            char *text=bytes?malloc(bytes):NULL;
            if(bytes && !text){rows=FETCH_NO_MEMORY;break;}
            if(text)copy_text(text,bytes,intro);
            struct store_entry *g=&out->games[out->count++];
            g->intro=text;
            out->intro_bytes+=bytes;
            copy_text(g->id,sizeof g->id,id);
            copy_text(g->sha256,sizeof g->sha256,sha);
            copy_text(g->title,sizeof g->title,title);
            /* The on-card manifest can keep its original title in English UI. */
            copy_text(g->original_title,sizeof g->original_title,original);
            copy_text(g->title_en,sizeof g->title_en,english);
            copy_text(g->genre,sizeof g->genre,json_text(item,"genre"));
            g->downloads=downloads(item);
            copy_text(g->author,sizeof g->author,json_text(item,"author"));
            copy_text(g->file,sizeof g->file,file);
            const cJSON *size=cJSON_GetObjectItemCaseSensitive(item,"size");
            const cJSON *date=cJSON_GetObjectItemCaseSensitive(item,"date");
            char stamp[32];
            const char *version=json_text(item,"date");
            if(cJSON_IsNumber(date)){
                snprintf(stamp,sizeof stamp,"%.0f",date->valuedouble);
                version=stamp;
            }
            g->revision=0;
            while(*version)g->revision=g->revision*33u+(unsigned char)*version++;
            g->size=cJSON_IsNumber(size) && size->valuedouble>0?
                (size->valuedouble>2147483647.0?0x80000000u:(unsigned)size->valuedouble):0;
        }
    }
    cJSON_Delete(root);
    /* Roll back this parse if it was not a complete batch. */
    if(rows<0 && rows!=-2)store_trim(out,before);
    return rows;
}

/* Continuous catalog index. */
static unsigned bucket(const char *id)
{
    uint32_t hash=2166136261u;
    for(;*id;id++)hash=(hash^((unsigned char)*id|32u))*16777619u;
    return hash%INDEX_BUCKETS;
}

static bool known(const struct store_index *idx,const char *id)
{
    for(const struct store_item *p=idx->buckets[bucket(id)];p;p=p->next)
        if(!strcasecmp(p->entry.id,id))return true;
    return false;
}

/* Reserve the whole incoming batch before taking ownership of any strings.
 * A failed allocation must leave even a sorted or filtered selection intact. */
static bool reserve_batch(struct store_index *idx,unsigned count,size_t total)
{
    if(total>SIZE_MAX/sizeof *idx->view || total>SIZE_MAX/sizeof *idx->genres)return false;
    struct store_block *first=NULL,*last=NULL;
    for(unsigned left=count;left;){
        unsigned n=left>BLOCK_ROWS?BLOCK_ROWS:left;
        struct store_block *block=malloc(sizeof *block+n*sizeof *block->rows);
        if(!block){free_blocks(first);return false;}
        block->count=0;
        block->next=NULL;
        if(last)last->next=block;
        else first=block;
        last=block;
        left-=n;
    }
    if(total>idx->capacity){
        struct store_item **view=malloc(total*sizeof *view);
        const char **genres=malloc(total*sizeof *genres);
        if(!view || !genres){
            free(view);
            free(genres);
            free_blocks(first);
            return false;
        }
        if(idx->genre_count)memcpy(genres,idx->genres,idx->genre_count*sizeof *genres);
        free(idx->genres);
        free(idx->view);
        idx->view=view;
        idx->genres=genres;
        idx->capacity=total;
    }
    if(idx->last)idx->last->next=first;
    else idx->first=first;
    idx->last=last;
    return true;
}

static void add_genre(struct store_index *idx,const char *name)
{
    if(!*name)return;
    for(unsigned i=0;i<idx->genre_count;i++)
        if(!strcasecmp(name,idx->genres[i]))return;
    idx->genres[idx->genre_count++]=name;
}

int store_merge(struct catalog *out,struct catalog *page,int raw_rows)
{
    if(raw_rows<0)return raw_rows;
    if(raw_rows>STORE_PAGE_SIZE || out->page==UINT32_MAX)return -3;
    if(out==page || page->index || page->count>(unsigned)raw_rows ||
        (!out->index && (out->count || out->total)))return -1;
    struct store_index *idx=out->index;
    if(!idx){
        idx=malloc(sizeof *idx);
        if(!idx)return FETCH_NO_MEMORY;
        memset(idx,0,sizeof *idx);
    }

    /* store_parse has already removed duplicates within this batch. */
    unsigned items[STORE_CAPACITY],count=0;
    for(unsigned i=0;i<page->count;i++)
        if(!known(idx,page->games[i].id))items[count++]=i;
    if(count){
        unsigned total=out->total+count;
        struct store_block *last=idx->last;
        if(total<out->total || page->intro_bytes>SIZE_MAX-out->intro_bytes ||
           !reserve_batch(idx,count,total)){
            if(!out->index)free(idx);
            return FETCH_NO_MEMORY;
        }
        struct store_block *block=last?last->next:idx->first;
        for(unsigned i=0;i<count;i++){
            if(block->count==BLOCK_ROWS)block=block->next;
            struct store_item *item=&block->rows[block->count++];
            struct store_entry *g=&page->games[items[i]];
            item->entry=*g;
            item->ordinal=out->total++;
            if(g->intro){
                size_t n=strlen(g->intro)+1;
                g->intro=NULL;
                page->intro_bytes-=n;
                out->intro_bytes+=n;
            }
            unsigned h=bucket(g->id);
            item->next=idx->buckets[h];
            idx->buckets[h]=item;
            add_genre(idx,item->entry.genre);
        }
        idx->stalled=0;
    }else if(raw_rows==STORE_PAGE_SIZE){
        /* Skip pages for other boards, but stop if a server ignores the
         * page number. Count only repeated pages that add no new UUIDs. */
        unsigned hits=0;
        for(unsigned i=0;i<idx->stalled && i<SIGNATURES;i++)
            if(idx->signatures[i]==page->page_signature)hits++;
        if(hits>=2)return -1;
        idx->signatures[idx->stalled++%SIGNATURES]=page->page_signature;
    }
    out->index=idx;
    out->page++;
    out->more=raw_rows==STORE_PAGE_SIZE;
    out->page_signature=page->page_signature;
    store_filter(out,NULL,NULL,false,NULL);
    return 0;
}

const struct store_entry *store_row(const struct catalog *out,unsigned index)
{
    if(index>=out->count)return NULL;
    return out->index?&out->index->view[index]->entry:&out->games[index];
}

unsigned store_genres(const struct catalog *out)
{
    return out->index?out->index->genre_count:0;
}

const char *store_genre(const struct catalog *out,unsigned index)
{
    return index<store_genres(out)?out->index->genres[index]:"";
}

static bool contains(const char *s,const char *query,size_t n)
{
    for(;*s;s++)if(!strncasecmp(s,query,n))return true;
    return false;
}

static unsigned collect_rows(const struct catalog *out,const char *query,const char *genre,
                             bool (*exclude)(const struct store_entry *),struct store_item **view)
{
    if(!out->index)return 0;
    size_t n=query?strlen(query):0;
    while(n && query[n-1]==' ')n--;
    while(n && *query==' '){query++;n--;}
    unsigned count=0;
    for(struct store_block *b=out->index->first;b;b=b->next){
        for(unsigned i=0;i<b->count;i++){
            const struct store_entry *g=&b->rows[i].entry;
            if(genre && *genre && strcasecmp(genre,g->genre))continue;
            if(n && !contains(g->original_title,query,n) && !contains(g->title_en,query,n) &&
               !contains(g->file,query,n) && !contains(g->author,query,n))continue;
            if(exclude && exclude(g))continue;
            if(view)view[count]=&b->rows[i];
            count++;
        }
    }
    return count;
}

unsigned store_match_count(const struct catalog *out,const char *query,const char *genre,
                           bool (*exclude)(const struct store_entry *))
{
    return collect_rows(out,query,genre,exclude,NULL);
}

static int by_popularity(const void *a,const void *b)
{
    const struct store_item *x=*(struct store_item *const *)a,*y=*(struct store_item *const *)b;
    if(x->entry.downloads!=y->entry.downloads)
        return x->entry.downloads>y->entry.downloads?-1:1;
    return (x->ordinal>y->ordinal)-(x->ordinal<y->ordinal);
}

void store_filter(struct catalog *out,const char *query,const char *genre,bool popular,
                  bool (*exclude)(const struct store_entry *))
{
    if(!out->index)return;
    struct store_item **view=out->index->view;
    out->count=collect_rows(out,query,genre,exclude,view);
    if(popular && out->count>1)qsort(view,out->count,sizeof *view,by_popularity);
}
