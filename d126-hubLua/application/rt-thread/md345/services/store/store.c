/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub.h"
#include "services/ai/hub_ai.h"
#include "services/clock/hub_clock.h"
#include "drivers/power/hub_monitor.h"
#include "services/network/hub_wifi.h"
#include "services/network/hub_retry.h"
#include "services/network/hub_http.h"
#include "services/store/store_index.h"
#include "services/store/store_cache.h"
#include "services/store/store_service.h"
#include "services/store/store_download.h"
#include <rtthread.h>
#include <stdlib.h>
#include <string.h>

struct catalog store;
volatile enum store_state store_state;
volatile enum catalog_error store_error;
volatile enum store_dl store_dl;
volatile unsigned store_percent, store_tick, store_attempt;
volatile unsigned store_got, store_total, store_speed;
static rt_tick_t dl_tick, dl_mark_tick;
static unsigned dl_mark_got;

#define RESPONSE_MAX STORE_RESPONSE_MAX
static volatile bool cancel, cover_done, rescan, power_stop, offline;
static volatile bool reading, catalog_done;
static bool reorder_queued;
static struct catalog *batch;
static int batch_rows;
struct store_options shop;
static const struct store_entry *warm_target;
static rt_thread_t store_thread;

/* The radio can reconnect between polls. Only flag the loss here; the UI
 * owns retries, worker state and cached pixels. */
void store_disconnected(void)
{
    if(store_state==STORE_LOADING || store_state==STORE_ERROR || store_state==STORE_READY)offline=true;
}

bool cancelled(void)
{
    return (cancel && store_busy() && rt_thread_self()==store_thread) || ota_query_cancelled() ||
           ai_cancelled();
}

/* Account and OTA workers also use this HTTPS client. */
bool catalog_running(void)
{
    return reading && rt_thread_self()==store_thread;
}
void catalog_error(enum catalog_error why,int status)
{
    if(!catalog_running())return;
    store.http_status=status;
    store_error=why;
}
static bool covering, cover_ok, install_queued, leaving, reopen;
static bool allow_replace, waiting_install;
static unsigned job_index;
static unsigned cover_index, focus_index;
static uint16_t *cover_pixels;
static rt_tick_t focus_tick;
static void install_worker(void *arg);

static void bump(void){ ++store_tick; }
void dl_reset(unsigned total)
{
    store_percent=0;
    store_got=0;
    store_total=total;
    store_speed=0;
    dl_tick=dl_mark_tick=rt_tick_get();
    dl_mark_got=0;
}
void dl_progress(unsigned size,unsigned expect)
{
    rt_tick_t now=rt_tick_get(), span;
    unsigned pct=expect?(unsigned)((uint64_t)size*100/expect):0;
    store_got=size;
    if(expect)store_total=expect;
    if(pct>100)pct=100;
    span=now-dl_mark_tick;
    if(span>=RT_TICK_PER_SECOND/2){
        store_speed=(unsigned)((uint64_t)(size-dl_mark_got)*RT_TICK_PER_SECOND/span);
        dl_mark_tick=now;
        dl_mark_got=size;
        store_percent=pct;
        bump();
    }else if(pct!=store_percent){
        if(now>dl_tick)store_speed=(unsigned)((uint64_t)size*RT_TICK_PER_SECOND/(now-dl_tick));
        store_percent=pct;
        bump();
    }
}

static int fetch_catalog(struct catalog *dst,unsigned page)
{
    char url[STORE_QUERY_CAP];
    if(!store_service_url(url,sizeof url,STORE_LIST_URL,page,NULL))return -3;
    char *buf=malloc(RESPONSE_MAX+1);
    if(!buf){
        store_error=CATALOG_MEMORY;
        rt_kprintf("[store] catalog out of memory\n");
        return FETCH_NO_MEMORY;
    }
    store_error=CATALOG_NETWORK;
    int n=fetch_memory(url,buf,RESPONSE_MAX);
    int rows=n<0?n:store_parse(dst,buf);
    if(rows==FETCH_NO_MEMORY)store_error=CATALOG_MEMORY;
    else if(n>=0 && rows<0)store_error=CATALOG_DATA;
    if(rows<0 && !cancel)rt_kprintf("[store] catalog bytes=%d rows=%d\n",n,rows);
    free(buf);
    return rows;
}

static int read_page(struct catalog *dst,unsigned page)
{
    int rc=-1;
    for(unsigned attempt=1;attempt<=HUB_RETRY_ATTEMPTS;attempt++){
        if(attempt>1 && !store_retry_wait(attempt-1,HUB_RETRY_ATTEMPTS,&cancel))break;
        offline=false;
        if(cancel || !hub_connected())return -1;
        store_attempt=attempt;
        store.http_status=0;
        bump();
        store_trim(dst,0);
        unsigned start=rt_tick_get();
        rc=fetch_catalog(dst,page);
        rt_kprintf("[store] page=%u try=%u rows=%d games=%u ms=%u\n",
                   page,attempt,rc,dst->count,HUB_ELAPSED_MS(start));
        if(cancel)return -1;
        if(rc!=-1)break;
    }
    return rc;
}

static void catalog_worker(void *arg)
{
    (void)arg;
    if(warm_target && !cancel && library_ready())cache_warm(warm_target);
    batch=calloc(1,sizeof *batch);
    if(batch)batch->english=store.english;
    batch_rows=batch?read_page(batch,store.page):FETCH_NO_MEMORY;
    /* Only the UI publishes, sorts or frees directory entries. */
    catalog_done=true;
}

static bool load_thumb(unsigned index,unsigned char *data)
{
    const struct store_entry *game=store_at(index);
    if(cancel || !store_valid_id(game->id))return false;
    if(library_ready() && cache_read(index,cover_pixels,data))return true;
    if(cancel)return false;
    int n=store_download_cover(game,data,&cancel);
    if(n<=0 || cancel || !game_cover(cover_pixels,216,116,data,n))return false;
    if(!cancel && library_ready())cache_write(index,data,n);
    return true;
}

static void cover_worker(void *arg)
{
    (void)arg;
    rt_tick_t start=rt_tick_get();
    unsigned char *data=malloc(THUMB_LIMIT+1);
    cover_ok=data && load_thumb(cover_index,data);
    free(data);
    if(!cancel && !cover_ok)rt_kprintf("[store] cover failed ms=%u\n",HUB_ELAPSED_MS(start));
    cover_done=true;
}

volatile unsigned store_missing;

static void install_worker(void *arg)
{
    unsigned start=rt_tick_get();
    (void)arg;
    const struct store_entry *game=job_index<store.count?store_at(job_index):NULL;
    enum store_dl result=store_download_install(game,allow_replace,&cancel);
    if(result==DL_OK){
        store_percent=100;
        rescan=true;
    }else if(result==DL_BACKUP)rescan=true;
    else if(cancel)result=power_stop?DL_POWER:DL_IDLE;
    store_dl=result;
    bump();
    rt_kprintf("[store] install result=%d ms=%u\n",result,HUB_ELAPSED_MS(start));
}

static bool start_job(void (*entry)(void *),unsigned stack)
{
    power_stop=cancel=false;
    rt_thread_t th=rt_thread_create("store",entry,NULL,stack,21,10);
    if(!th)return false;
    store_thread=th;
    if(rt_thread_startup(th)==RT_EOK)return true;
    store_thread=NULL;
    rt_thread_delete(th);
    return false;
}

static bool install_power(void)
{
    if(!hub_shutdown_seconds(false))return true;
    store_dl=DL_POWER;
    bump();
    return false;
}

static void start_install(void)
{
    if(!install_power())return;
    store_dl=DL_WORK;
    dl_reset(job_index<store.count?store_at(job_index)->size:0);
    bump();
    if(!start_job(install_worker,24576)){
        store_dl=DL_FAIL;
        bump();
    }
}

unsigned store_count(void){return store.count;}
const struct store_entry *store_at(unsigned index){return store_row(&store,index);}
bool store_reading(void){return reading;}
bool store_updating(void){return reorder_queued;}

static const char *local_title(const struct store_entry *g)
{
    char path[96];
    if(!g || !store_path(g->file,path,sizeof path))return NULL;
    return library_name(library_find(path));
}

const char *store_local_name(unsigned index)
{
    return local_title(store_at(index));
}

bool store_same_game(const struct store_entry *g,const char *name)
{
    return g && name && (!strcmp(name,g->title) || !strcmp(name,g->original_title) ||
        (*g->title_en && !strcmp(name,g->title_en)) || (*shop.just_installed && !strcmp(g->id,shop.just_installed)));
}

static bool exclude_game(const struct store_entry *g)
{
    if(!shop.installed)return false;
    if(shop.installed==1 && *shop.just_installed && !strcmp(g->id,shop.just_installed))return false;
    bool have=store_same_game(g,local_title(g));
    return shop.installed==1?have:!have;
}

unsigned store_matches(const char *query)
{
    return store_match_count(&store,query,shop.genre,exclude_game);
}

static void select_rows(bool append)
{
    store_filter(&store,shop.query,shop.genre,shop.popular,exclude_game);
    /* Only a plain append guarantees that existing visible offsets survive. */
    if(!append || shop.popular || shop.installed){
        focus_index=~0u;
        cache_reselect();
    }
}

void store_reorder(void)
{
    if(leaving || store_dl==DL_WORK)return;
    if(shop.installed==1)shop.just_installed[0]=0;
    if(covering){
        cancel=true;
        reorder_queued=true;
        return;
    }
    reorder_queued=false;
    select_rows(false);
    store.focus=store.count?1:0;
    store_dl=DL_IDLE;
    bump();
}

static void catalog_failure(int rc)
{
    if(rc==FETCH_NO_MEMORY)store_error=CATALOG_MEMORY;
    bool oversized=rc==-2 || rc==-3;
    store.notice=oversized?LIST_OVERSIZE:LIST_PARTIAL;
    if(store.total)store_state=STORE_READY;
    else if(!hub_connected())store_state=STORE_OFFLINE;
    else store_state=oversized?STORE_LIMIT:STORE_ERROR;
    bump();
}

static bool browsing(void)
{
    return hub.page==HUB_STORE || hub.page==HUB_STORE_SEARCH || hub.page==HUB_STORE_FILTER;
}

static unsigned selected_row(void)
{
    if(store.focus)return store.focus-1;
    return hub.page==HUB_STORE?hub.item:hub.shop_anchor;
}

static void start_batch(void)
{
    store_attempt=0;
    catalog_done=false;
    /* Stable block storage keeps this entry alive until finish_batch(). */
    unsigned row=selected_row();
    warm_target=hub.page==HUB_STORE && row<store.count && !store_cover_px(row)?store_at(row):NULL;
    reading=true;
    if(!store.total)store_state=STORE_LOADING;
    bump();
    if(!start_job(catalog_worker,24576)){
        reading=false;
        catalog_failure(FETCH_NO_MEMORY);
    }
}

void store_retry(void)
{
    if(leaving || store_state!=STORE_READY || reading || store_dl==DL_WORK || rescan || hub_shutdown_seconds(false))return;
    store.notice=LIST_COMPLETE;
    store.more=true;
    if(covering)cancel=true;
    else start_batch();
}

static void finish_batch(void)
{
    reading=catalog_done=false;
    int rc=batch_rows;
    bool first=!store.total;
    char id[40]={0};
    unsigned previous=selected_row();
    if(!first && previous<store.count)strcpy(id,store_at(previous)->id);
    if(!cancel && rc>=0)rc=store_merge(&store,batch,rc);
    if(batch){
        store_trim(batch,0);
        free(batch);
        batch=NULL;
    }
    if(cancel){
        if(power_stop)store_state=STORE_POWER;
        else if(!store.total)store_state=STORE_IDLE;
    }else if(rc<0)catalog_failure(rc);
    else{
        select_rows(!first);
        if(first && store.count)store.focus=1;
        if(*id){
            for(unsigned i=0;i<store.count;i++){
                if(strcmp(store_at(i)->id,id))continue;
                if(i!=previous)store.focus=i+1;
                break;
            }
        }
        store.notice=LIST_COMPLETE;
        store_state=store.total || !store.more?STORE_READY:STORE_LOADING;
    }
    bump();
}

void store_refresh(void)
{
    if(store_busy()){
        reopen=leaving;
        if(reopen)store_state=STORE_IDLE;
        return;
    }
    leaving=offline=false;
    store_attempt=0;
    store_reset(&store);
    reorder_queued=false;
    store.english=hub_english();
    store.notice=LIST_COMPLETE;
    store_dl=DL_IDLE;
    store_percent=0;
    cache_clear();
    focus_index=~0u;
    if(hub_shutdown_seconds(false)){store_state=STORE_POWER;bump();return;}
    if(!hub_connected()){store_state=STORE_OFFLINE;bump();return;}
    if(!hub_utc()){store_state=STORE_CLOCK;bump();return;}
    start_batch();
}

/* Only the UI publishes and frees pixels, never during a draw. */
void store_poll(void)
{
    if(store_state==STORE_ERROR && (offline || !hub_connected())){
        store_state=STORE_OFFLINE;
        bump();
    }
    if(rescan && store_dl!=DL_WORK){
        /* The directory swap is complete. Resume indexing on power recovery. */
        if(hub_shutdown_seconds(false)==HUB_POWER_DUE)return;
        bool ok=library_scan(NULL);
        if(!ok && hub_shutdown_seconds(false)==HUB_POWER_DUE)return;
        rescan=false;
        if(ok && store_dl==DL_OK && job_index<store.count)
            strcpy(shop.just_installed,store_at(job_index)->id);
        if(!ok && store_dl==DL_OK){
            rt_kprintf("[store] rescan failed\n");
            store_dl=DL_RESCAN;
            bump();
        }
    }
    if(store_busy() || store_state==STORE_POWER || store_dl==DL_POWER){
        unsigned low=hub_shutdown_seconds(false);
        if(low==HUB_POWER_DUE && store_busy()){
            /* Let the worker finish cleanup or an in-progress directory swap. */
            power_stop=true;
            store_cancel();
        }else if(low && covering && !install_queued)cancel=true;
        else if(!low){
            if(store_dl==DL_POWER){store_dl=DL_IDLE;bump();}
            if(!leaving && store_state==STORE_POWER)store_refresh();
        }
    }
    if(covering && cover_done){
        covering=false;
        if(!cancel)cache_commit(cover_index,cover_ok);
        if(cover_index==focus_index){
            if(!cancel && !cover_ok)focus_tick=rt_tick_get();
            bump();
        }
    }
    /* Continue indexing in the keyboard and filter, but freeze confirmations. */
    if(reading){
        bool done=catalog_done;
        if(cache_publish(!cancel && !leaving))bump();
        if(done && (cancel || leaving || browsing()))finish_batch();
    }
    if(!reading && !covering && !leaving){
        if(reorder_queued)store_reorder();
        if(install_queued){
            install_queued=false;
            start_install();
        }else if(store_dl==DL_WORK && waiting_install){
            store_dl=power_stop?DL_POWER:DL_IDLE;
            bump();
        }else if(store.more && store.notice==LIST_COMPLETE && store_dl!=DL_WORK &&
                 !rescan && (store_state==STORE_READY || store_state==STORE_LOADING) &&
                 browsing() && !hub_shutdown_seconds(false))start_batch();
        waiting_install=false;
    }
    if(leaving && !store_busy()){
        cache_clear();
        store_reset(&store);
        store_state=STORE_IDLE;
        leaving=false;
        if(reopen){reopen=false;store_refresh();}
    }
}

void store_leave(void)
{
    leaving=true;
    if(waiting_install)store_dl=DL_IDLE;
    waiting_install=false;
    reorder_queued=false;
    reopen=false;
    if(store_busy())store_cancel();
    store_poll();
}

void store_fetch_cover(unsigned index)
{
    static rt_tick_t checked;
    static unsigned retries;
    if(leaving || reading || reorder_queued || index>=store.count || store_dl==DL_WORK || hub_shutdown_seconds(false))return;
    if(index!=focus_index){
        focus_index=index;
        checked=focus_tick=rt_tick_get();
        retries=0;
        offline=false;
        if(covering && cover_index!=index && !store_cover_px(index))cancel=true;
    }
    if(store_busy())return;
    int next=cache_next(index);
    if(next<0){
        rt_tick_t now=rt_tick_get();
        if(store_cover_px(index) || now-checked<RT_TICK_PER_SECOND)return;
        checked=now;
        if(!hub_connected()){offline=true;return;}
        if(offline)retries=0;
        else{
            if(retries>=2 || now-focus_tick<(retries?15u:5u)*RT_TICK_PER_SECOND)return;
            retries++;
        }
        offline=false;
        cache_retry();
        next=cache_next(index);
        if(next<0)return;
    }
    unsigned delay=(unsigned)next==index?80:300;
    if(rt_tick_get()-focus_tick<delay*RT_TICK_PER_SECOND/1000)return;
    cover_index=next;
    cover_pixels=cache_reserve(cover_index);
    if(!cover_pixels)return;
    covering=true;
    cover_done=false;
    if(!start_job(cover_worker,24576)){
        covering=false;
        cache_commit(cover_index,false);
    }
}

void store_install(unsigned index,bool replace)
{
    if(leaving || reorder_queued || store_state!=STORE_READY || store_dl==DL_WORK || rescan || index>=store.count)return;
    if(!install_power())return;
    if(!library_scanned()){
        store_dl=DL_CARD;
        bump();
        return;
    }
    job_index=index;
    allow_replace=replace;
    if(covering || reading){
        waiting_install=install_queued=true;
        store_dl=DL_WORK;
        dl_reset(store_at(index)->size);
        cancel=true;
        bump();
        return;
    }
    start_install();
}

void store_cancel(void){cancel=true;install_queued=false;}
bool store_scanning(void){return rescan;}
bool store_busy(void){return reading || store_dl==DL_WORK || covering;}
