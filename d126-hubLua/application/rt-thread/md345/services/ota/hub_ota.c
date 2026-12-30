/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub.h"
#include <rtthread.h>
#include <rthw.h>
#include <unistd.h>
#include <errno.h>
#include "services/network/hub_http.h"
#include "config/hub_product.h"
#include "config/api_endpoints.h"
#include "drivers/power/hub_monitor.h"
#include "services/clock/hub_clock.h"
#include "services/network/hub_wifi.h"
#include "services/store/store.h"
#include "services/network/hub_json.h"
#include <stdio.h>
#include <string.h>
#include <fal.h>
#include <sys/statfs.h>
#include <env.h>
#include <mbedtls/sha256.h>

#define OTA_TMP "/sdcard/.hub-ota.tmp"
#define OTA_PATH "/sdcard/ota.cpio"

struct ota_header {
    char board[24],version[16];
    uint32_t size,font_size;
    uint8_t font_hash[32],hash[32];
};

/* Padded newc headers for manifest, d12p_os.itb and TRAILER!!!. */
enum {
    SLOT_SIZE=0x400000, BLOCK=4096,
    PACKAGE_OVERHEAD=120+sizeof(struct ota_header)+124+124
};

volatile enum ota_state ota_state;
volatile unsigned ota_percent;
volatile bool ota_busy;
static volatile rt_tick_t last_block;
static rt_tick_t ota_started;
bool ota_online;
char ota_version[32];
static char url[768],digest[65];
static unsigned bytes;

static bool version(const char *s,unsigned v[3])
{
    for(int i=0;i<3;i++){
        unsigned n=0;
        v[i]=0;
        if(i==2 && !*s)return true;
        if(i && *s++!='.')return false;
        while(*s>='0' && *s<='9'){
            if(++n>9)return false;
            v[i]=v[i]*10+(*s++-'0');
        }
        if(!n)return false;
    }
    return !*s;
}

static int compare(const char *left,const char *right)
{
    unsigned a[3],b[3];
    if(!version(left,a) || !version(right,b))return -2;
    for(int i=0;i<3;i++)if(a[i]!=b[i])return a[i]>b[i]?1:-1;
    return 0;
}

/* This boot only. Explicit SD checks remain available for a skipped version. */
static char deferred[sizeof ota_version];

bool ota_should_prompt(void)
{
    return ota_state==OTA_AVAILABLE && (!*deferred || compare(ota_version,deferred)>0);
}

void ota_defer(void)
{
    if(ota_should_prompt())strcpy(deferred,ota_version);
}

/* The console returns top-level fields, unlike the device API envelope. */
static enum ota_state latest(cJSON *root)
{
    cJSON *fw=cJSON_GetObjectItemCaseSensitive(root,"firmware");
    if(!fw)return OTA_UNAVAILABLE;
    const char *target=json_text(fw,"version"),*link=json_text(fw,"url");
    const char *sha=json_text(fw,"sha256");
    cJSON *size=cJSON_GetObjectItemCaseSensitive(fw,"size");
    int order=compare(target,HUB_VERSION);
    const char *dot=strchr(target,'.');
    if(order==-2 || !dot || !strchr(dot+1,'.'))return OTA_FAILED;
    if(order<=0)return OTA_CURRENT;
    if(!*link || strstr(link,"NOT_ACTIVATED_FIRMWARE"))return OTA_UNAVAILABLE;
    if(strcmp(json_text(fw,"fileType"),"cpio") || strlen(target)>=sizeof(((struct ota_header *)0)->version) ||
       !cJSON_IsNumber(size) || size->valuedouble!=size->valueint ||
       size->valueint<BLOCK+PACKAGE_OVERHEAD || size->valueint>SLOT_SIZE+PACKAGE_OVERHEAD ||
       strlen(sha)!=64 || strspn(sha,"0123456789abcdef")!=64)return OTA_FORMAT;
    if(strlen(link)>=sizeof url || !firmware_url(link))return OTA_SOURCE;
    strcpy(ota_version,target);
    strcpy(url,link);
    strcpy(digest,sha);
    bytes=size->valueint;
    return OTA_AVAILABLE;
}

static bool matches(char *key,const char *value)
{
    const char *s=fw_getenv(key);
    return s && !strcmp(s,value);
}

static bool slot_ready(const char *slot,const char *pending)
{
    return matches("osAB_now",slot) && matches("osAB_next",slot) &&
           matches("upgrade_available",pending);
}

static enum ota_state check_slot(bool *active_a)
{
    if(fw_env_open_checked())return OTA_ENV;
    bool a=slot_ready("A","0"),ready=a || slot_ready("B","0");
    fw_env_close();
    if(!ready)return OTA_PENDING;
    if(active_a)*active_a=a;
    return OTA_AVAILABLE;
}

static bool commit(char *next,char *source)
{
    return (!next || !fw_env_write("osAB_next",next)) &&
           (!source || !fw_env_write("ota_source",source)) &&
           !fw_env_write("bootcount","0") &&
           !fw_env_write("upgrade_available",next?"1":"0") && !fw_env_flush_checked();
}

static const struct fal_partition *partition(const char *name,long offset,size_t size)
{
    const struct fal_partition *p=fal_partition_find(name);
    return p && p->offset==offset && p->len==size &&
           !strcmp(p->flash_name,FAL_USING_NOR_FLASH_DEV_NAME)?p:NULL;
}

/* The UI may abandon a stalled read, never an erase or a slot switch.
 * Keep ownership until the worker has closed the card and released the buffer. */
void ota_watch(bool cancel)
{
    rt_enter_critical();
    if(ota_busy && ota_reading(ota_state) &&
       (cancel || rt_tick_get()-last_block>=15*RT_TICK_PER_SECOND))
        ota_state=cancel?OTA_CANCELLED:OTA_TIMEOUT;
    rt_exit_critical();
}

void ota_download_key(bool confirm)
{
    rt_enter_critical();
    if(ota_state==OTA_CANCEL_ASK)
        ota_state=confirm?OTA_CANCELLED:OTA_DOWNLOAD;
    else if(!confirm && ota_state==OTA_DOWNLOAD)
        ota_state=OTA_CANCEL_ASK;
    rt_exit_critical();
}

void ota_low_power(void)
{
    rt_enter_critical();
    if(ota_busy && (ota_reading(ota_state) || ota_state==OTA_DOWNLOAD ||
                    ota_state==OTA_CANCEL_ASK))
        ota_state=OTA_POWER;
    rt_exit_critical();
}

static bool stopped(void)
{
    return ota_state==OTA_CANCELLED || ota_state==OTA_TIMEOUT || ota_state==OTA_POWER;
}

/* Keep a pending choice until the user answers, even when an operation
 * fails. Return with the scheduler locked so a second B cannot race us. */
static void lock_stage(void)
{
    rt_enter_critical();
    while(ota_state==OTA_CANCEL_ASK){
        rt_exit_critical();
        rt_thread_mdelay(50);
        rt_enter_critical();
    }
}

static bool stage(enum ota_state state)
{
    lock_stage();
    bool ok=!stopped();
    if(ok){
        last_block=rt_tick_get();
        ota_percent=0;
        ota_state=state;
    }
    rt_exit_critical();
    if(ok)rt_kprintf("[ota] %s\n",state==OTA_DOWNLOAD?"download":state==OTA_FONT?"check font":
                     state==OTA_WRITE?"write slot":state==OTA_VERIFY?"read back":"check package");
    return ok;
}

static void progress(size_t count,size_t length)
{
    last_block=rt_tick_get();
    ota_percent=count*100/length;
}

/* A NULL file reads flash. Distinguish a failed read from a different build
 * of the same version, which cleanup must leave alone. */
static enum ota_state verify(FILE *file,const struct fal_partition *part,uint8_t *buf,
                             const struct ota_header *h,bool font)
{
    mbedtls_sha256_context ctx;
    uint8_t hash[32];
    size_t len=font?h->font_size:h->size;
    enum ota_state error=font?OTA_FONT_ERROR:OTA_CORRUPT;
    mbedtls_sha256_init(&ctx);
    bool ok=!mbedtls_sha256_starts_ret(&ctx,0);
    if(!font){
        ok=ok && !mbedtls_sha256_update_ret(&ctx,(const uint8_t *)h,sizeof(*h)-sizeof h->hash);
    }
    for(size_t i=0;ok && !stopped() && i<len;i+=BLOCK){
        int n=len-i>BLOCK?BLOCK:len-i;
        ok=file?fread(buf,1,n,file)==(size_t)n:fal_partition_read(part,i,buf,n)==n;
        if(!ok && !file)error=OTA_VERIFY_ERROR;
        if(ok && !i && !font)ok=!memcmp(buf,"\xd0\x0d\xfe\xed",4);
        if(ok)ok=!mbedtls_sha256_update_ret(&ctx,buf,n);
        if(ok)progress(i+n,len);
    }
    ok=ok && !stopped() && !mbedtls_sha256_finish_ret(&ctx,hash) &&
       !memcmp(hash,font?h->font_hash:h->hash,sizeof hash);
    mbedtls_sha256_free(&ctx);
    return ok?OTA_DONE:error;
}

/* A key press or timeout may arrive while the card is servicing a read. */
static bool read_record(FILE *file,void *buf,size_t size)
{
    return !stopped() && fread(buf,1,size,file)==size && !stopped();
}

/* Accept only the three newc records emitted by the release tool. */
static bool record(FILE *file,const char *name,unsigned size)
{
    char buf[128],field[9];
    size_t len=strlen(name)+1,n=(110+len+3)&~3u;
    if(n>sizeof buf || !read_record(file,buf,n) || memcmp(buf,"070701",6) ||
       memcmp(buf+110,name,len))return false;
    snprintf(field,sizeof field,"%08x",(unsigned)len);
    if(memcmp(buf+94,field,8))return false;
    snprintf(field,sizeof field,"%08x",size);
    return !memcmp(buf+54,field,8);
}

static enum ota_state manifest(FILE *file,struct ota_header *h)
{
    static const char board[24]=HUB_BOARD HUB_OTA_TAG;
    if(!record(file,"manifest",sizeof *h) || !read_record(file,h,sizeof *h))
        return ferror(file)?OTA_READ_ERROR:OTA_FORMAT;
    if(memcmp(h->board,board,sizeof board))return OTA_BOARD_MISMATCH;
    if(h->size<BLOCK || h->size>SLOT_SIZE || h->size%4 || !h->font_size ||
       h->font_size>0x600000 || !memchr(h->version,0,sizeof h->version) ||
       !record(file,"d12p_os.itb",h->size))return ferror(file)?OTA_READ_ERROR:OTA_FORMAT;
    switch(compare(h->version,HUB_VERSION)){
    case -2:return OTA_FORMAT;
    case -1:return OTA_OLDER;
    case 0:return OTA_SAME;
    default:return OTA_AVAILABLE;
    }
}

static bool payload(FILE *file,uint8_t *buf,const struct ota_header *h)
{
    return verify(file,NULL,buf,h,false)==OTA_DONE && record(file,"TRAILER!!!",0) &&
           fgetc(file)==EOF && !ferror(file);
}

static const struct fal_partition *system_slot(bool a)
{
    return a?partition("os",0x100000,SLOT_SIZE):partition("os_r",0xb00000,SLOT_SIZE);
}

static uint8_t offered[32];

static enum ota_state card_unavailable(void)
{
    return library_present()?OTA_MOUNT_ERROR:OTA_NO_CARD;
}

static enum ota_state card_error(void)
{
    int err=rt_get_errno();
    if(!library_ready())return card_unavailable();
    return err==ENOENT || err==-ENOENT?OTA_MISSING:OTA_READ_ERROR;
}

static enum ota_state inspect(void)
{
    struct stat st;
    struct ota_header h;
    if(!library_ready())return card_unavailable();
    if(stat(OTA_PATH,&st))return card_error();
    if(!S_ISREG(st.st_mode))return OTA_FORMAT;
    FILE *file=fopen(OTA_PATH,"rb");
    if(!file)return card_error();
    enum ota_state state=manifest(file,&h);
    if(state==OTA_AVAILABLE || state==OTA_SAME || state==OTA_OLDER){
        uint8_t magic[4];
        if(st.st_size!=h.size+PACKAGE_OVERHEAD)state=OTA_FORMAT;
        else if(!read_record(file,magic,sizeof magic) ||
                fseek(file,h.size-sizeof magic,SEEK_CUR))state=OTA_READ_ERROR;
        else if(memcmp(magic,"\xd0\x0d\xfe\xed",4) || !record(file,"TRAILER!!!",0))
            state=ferror(file)?OTA_READ_ERROR:OTA_FORMAT;
        else{
            strcpy(ota_version,h.version);
            memcpy(offered,h.hash,sizeof offered);
        }
    }
    return fclose(file)?OTA_READ_ERROR:state;
}

static char *cleanup_marker;

static bool save_marker(char *value)
{
    return !fw_env_write("ota_source",value) && !fw_env_flush_checked();
}

/* The card may have changed. Verify the file against the confirmed system,
 * then retire the persistent marker before unlinking any matching copy. */
static enum ota_state remove_package(void)
{
    bool a=!strcmp(cleanup_marker,"sdA");
    struct ota_header h;
    const struct fal_partition *p=system_slot(a);
    const struct fal_partition *font=partition("rodata",0x500000,0x600000);
    if(!p || !font)return OTA_LAYOUT;
    FILE *file=fopen(OTA_PATH,"rb");
    if(!file)return card_error();
    uint8_t *buf=rt_malloc(BLOCK);
    if(!buf){fclose(file);return OTA_MEMORY;}
    enum ota_state state=OTA_SAME;
    if(manifest(file,&h)==OTA_SAME && payload(file,buf,&h)){
        state=verify(NULL,p,buf,&h,false);
        if(state==OTA_DONE)state=verify(NULL,font,buf,&h,true);
    }
    rt_free(buf);
    bool failed=ferror(file);
    if(fclose(file) || failed){
        rt_kprintf("[ota] cleanup read failed\n");
        return OTA_READ_ERROR;
    }
    if(state==OTA_VERIFY_ERROR){
        rt_kprintf("[ota] cleanup flash read failed\n");
        return state;
    }
    if(state!=OTA_DONE || stopped())return OTA_SAME;
    if(fw_env_open_checked())return OTA_ENV;
    state=OTA_SAME;
    if(slot_ready(a?"A":"B","0") && matches("ota_source",cleanup_marker) && !stopped()){
        if(!save_marker(""))state=OTA_ENV;
        else if(!stopped() && !unlink(OTA_PATH)){
            cleanup_marker=NULL;
            state=OTA_MISSING;
        }else{
            if(!stopped()){
                rt_kprintf("[ota] cleanup unlink failed\n");
                state=OTA_READ_ERROR;
            }
            if(!save_marker(cleanup_marker))state=OTA_ENV;
        }
        rt_kprintf("[ota] package cleanup state=%d\n",state);
    }
    fw_env_close();
    return state;
}

/* Retry a deferred cleanup on later SD checks, including USB re-import. */
static enum ota_state scan_card(void)
{
    if(stopped())return ota_state;
    enum ota_state state=inspect();
    if(cleanup_marker && state==OTA_SAME && !stopped())return remove_package();
    return state;
}

/* Keep only the SD version while the normal online check runs. Its
 * manifest hash stays in offered until another SD scan takes ownership. */
static enum { BOOT_DONE, BOOT_CLEAN, BOOT_WAIT, BOOT_QUERY } boot;
static char card_version[16];
static rt_tick_t boot_tick;

static void boot_card_checked(void)
{
    if(ota_state==OTA_AVAILABLE)strcpy(card_version,ota_version);
    rt_kprintf("[ota] boot sd=%d version=%s\n",ota_state,card_version);
    boot=BOOT_WAIT;
}

void ota_boot(void)
{
    boot=BOOT_DONE;
    ota_online=false;
    cleanup_marker=NULL;
    if(fw_env_open_checked()){
        ota_state=OTA_ENV;
        rt_kprintf("[ota] boot environment unavailable\n");
        return;
    }
    bool a=matches("osAB_now","A");
    char *slot=a?"A":"B",*marker=a?"sdA":"sdB";
    bool trial=slot_ready(slot,"1");
    /* SD-only releases before v1.35 did not set ota_source. */
    bool clean=trial?matches("ota_source","sd") || !fw_getenv("ota_source"):
                     matches("ota_source",marker);
    bool ok=trial?commit(NULL,clean?marker:NULL):slot_ready(slot,"0");
    fw_env_close();
    if(trial)rt_kprintf("[ota] confirm %s\n",ok?"ok":"failed");
    if(!ok){
        ota_state=trial?OTA_COMMIT_ERROR:OTA_PENDING;
        if(!trial)rt_kprintf("[ota] boot slot not ready\n");
        return;
    }

    card_version[0]=0;
    boot_tick=rt_tick_get();
    if(clean)cleanup_marker=marker;
    if(clean && library_ready()){
        /* The slot is confirmed. The full package, flash and font rereads
         * belong to the cancellable SD worker, never the first UI frame. */
        boot=BOOT_CLEAN;
        ota_local();
    }else{
        ota_state=OTA_SCAN;
        ota_state=inspect();
        boot_card_checked();
    }
}

/* Manual checks and USB access supersede the boot candidate. */
void ota_boot_cancel(void)
{
    if((boot==BOOT_CLEAN || boot==BOOT_QUERY) && ota_busy)ota_watch(true);
    boot=BOOT_DONE;
}

bool ota_boot_poll(bool idle)
{
    if(boot==BOOT_DONE)return false;
    if((boot==BOOT_CLEAN || boot==BOOT_QUERY) && ota_busy){
        ota_watch(false);
        return false;
    }
    if(boot==BOOT_CLEAN)boot_card_checked();
    if(!idle)return false;

    if(boot==BOOT_WAIT && HAS_ONLINE_OTA){
        bool online=hub_connected();
        bool waiting=rt_tick_get()-boot_tick<45u*RT_TICK_PER_SECOND;
        if(online && hub_utc()){
            boot=BOOT_QUERY;
            ota_query();
            return false;
        }
        if(waiting && hub_wifi_enabled() && (online || hub_saved()))return false;
    }
    bool cloud=boot==BOOT_QUERY && ota_state==OTA_AVAILABLE;
    boot=BOOT_DONE;
    if(cloud && (!*card_version || compare(ota_version,card_version)>0)){
        rt_kprintf("[ota] boot selected online v%s\n",ota_version);
        return true;
    }
    if(!*card_version)return false;
    ota_online=false;
    ota_state=OTA_AVAILABLE;
    strcpy(ota_version,card_version);
    rt_kprintf("[ota] boot selected SD v%s\n",ota_version);
    return true;
}

static enum ota_state install(FILE *file,uint8_t *buf)
{
    struct ota_header h;
    const struct fal_partition *font=partition("rodata",0x500000,0x600000);
    if(!font)return OTA_LAYOUT;
    enum ota_state status=manifest(file,&h);
    if(status==OTA_OLDER || status==OTA_SAME)return OTA_CHANGED;
    if(status!=OTA_AVAILABLE)return status;
    if(compare(h.version,ota_version)!=0 ||
       (!ota_online && memcmp(h.hash,offered,sizeof offered)))return OTA_CHANGED;
    long start=ftell(file);
    if(start<0)return OTA_READ_ERROR;
    if(!payload(file,buf,&h))return ferror(file)?OTA_READ_ERROR:OTA_CORRUPT;
    if(fseek(file,start,SEEK_SET))return OTA_READ_ERROR;
    if(!stage(OTA_FONT))return ota_state;
    status=verify(NULL,font,buf,&h,true);
    if(status!=OTA_DONE)return status;

    bool a;
    status=check_slot(&a);
    if(status!=OTA_AVAILABLE)return status;
    const struct fal_partition *p=system_slot(!a);
    if(!p)return OTA_LAYOUT;
    if(!hub_power_ready())return OTA_POWER;
    if(!stage(OTA_WRITE))return ota_state;
    rt_kprintf("[ota] v%s -> %s\n",h.version,p->name);
    for(size_t i=0;i<h.size;i+=BLOCK){
        int n=h.size-i>BLOCK?BLOCK:h.size-i;
        if(fread(buf,1,n,file)!=(size_t)n)return OTA_READ_ERROR;
        if(fal_partition_erase(p,i,BLOCK)!=BLOCK || fal_partition_write(p,i,buf,n)!=n)
            return OTA_FLASH_ERROR;
        progress(i+n,h.size);
    }
    stage(OTA_VERIFY);
    if(verify(NULL,p,buf,&h,false)!=OTA_DONE)return OTA_VERIFY_ERROR;
    if(fw_env_open_checked())return OTA_ENV;
    /* Recheck power after reading the environment, just before switching slots. */
    status=OTA_COMMIT_ERROR;
    if(slot_ready(a?"A":"B","0")){
        if(!hub_power_ready())status=OTA_POWER;
        else if(commit(a?"B":"A",ota_online?"net":"sd"))status=OTA_DONE;
    }
    fw_env_close();
    return status;
}

/* Only the OTA worker publishes codes. A profile refresh never changes a
 * pending upgrade or its approved download ticket. */
static char activation[7];
static bool activation_ready;

bool ota_take_activation(char code[7])
{
    if(ota_busy || !activation_ready)return false;
    memcpy(code,activation,sizeof activation);
    activation_ready=false;
    return true;
}

cJSON *console_info(int *status)
{
    static const char request[]="{\"version\":2,\"chip_model_name\":\"D126FCR\","
        "\"application\":{\"name\":\"" HUB_BOARD "\",\"version\":\"" HUB_RELEASE "\"},"
        "\"board\":{\"type\":\"" HUB_BOARD "\"}}";
    char *body=rt_malloc(8192);
    *status=-ENOMEM;
    if(!body)return NULL;
    *status=console_request(request,body,8192);
    cJSON *root=*status>0?cJSON_ParseWithOpts(body,NULL,1):NULL;
    rt_free(body);
    return root;
}

static enum ota_state query_console(char code[7])
{
    int n;
    cJSON *root=console_info(&n);
    if(n==-ENOMEM)return OTA_MEMORY;
    if(n==-1 && !hub_connected())return OTA_OFFLINE;
    enum ota_state state=n==-401?OTA_AUTH:OTA_SERVICE;
    cJSON *pending=cJSON_GetObjectItemCaseSensitive(root,"activation");
    if(cJSON_IsObject(root) && !cJSON_GetObjectItemCaseSensitive(root,"error")){
        if(cJSON_GetObjectItemCaseSensitive(root,"code"))state=OTA_FAILED;
        else if(pending && !cJSON_IsNull(pending)){
            const char *value=json_text(pending,"code");
            if(strlen(value)==6 && strspn(value,"0123456789")==6){
                if(code)strcpy(code,value);
                state=OTA_ACTIVATE;
            }
        }else state=code?OTA_CURRENT:latest(root);
    }
    if(!code && !stopped() && state!=OTA_AUTH && state!=OTA_SERVICE && state!=OTA_FAILED){
        if(state==OTA_ACTIVATE)strcpy(activation,json_text(pending,"code"));
        else activation[0]=0;
        activation_ready=true;
    }
    cJSON_Delete(root);
    return state;
}

bool ota_check_activation(char code[7])
{
    code[0]=0;
    enum ota_state state=query_console(code);
    return state==OTA_ACTIVATE || state==OTA_CURRENT;
}

static void record_failure(enum ota_state state);

static void finish(enum ota_state state,bool log_failure)
{
    lock_stage();
    if(stopped())state=ota_state;
    else ota_state=state;
    /* Publish the final reason before logging. Keep ownership of the
     * version and file until logging finishes, without blocking the UI. */
    if(log_failure && state!=OTA_CANCELLED){
        rt_exit_critical();
        record_failure(state);
        rt_enter_critical();
    }
    unsigned ms=HUB_ELAPSED_MS(ota_started);
    bool online=ota_online;
    ota_busy=false;
    rt_exit_critical();
    rt_kprintf("[ota] source=%s result=%d ms=%u\n",online?"web":"sd",state,ms);
}

/* Only cancel this OTA worker. Account and store
 * requests may use the same HTTPS client on other threads. */
static rt_thread_t query_thread;

bool ota_query_cancelled(void)
{
    return stopped() && query_thread==rt_thread_self();
}

static void check_update(void *arg)
{
    enum ota_state state;
    if(ota_online){
        /* Leaving the store cancels its worker asynchronously. Keep the
         * query cancellable and bounded while the last request drains. */
        while(store_busy() && !stopped() && hub_connected()){
            rt_thread_mdelay(100);
            ota_watch(false);
        }
        /* A manual check can precede the first network time sample. */
        if(!hub_utc() && !stopped() && hub_connected()){
            hub_clock_retry();
            for(int i=0;i<50 && !stopped() && hub_connected() && !hub_utc();i++)
                rt_thread_mdelay(100);
        }
        last_block=rt_tick_get();
        query_thread=rt_thread_self();
        if(stopped())state=ota_state;
        else if(!hub_connected())state=OTA_OFFLINE;
        else if(!hub_utc())state=OTA_CLOCK;
        else state=query_console(NULL);
        query_thread=RT_NULL;
    }else state=library_mount()?scan_card():card_unavailable();
    finish(state,false);
}

/* Resolve a pending cancel choice before renewing the ticket or retrying. */
static bool download_active(void)
{
    return ota_state==OTA_CANCEL_ASK?stage(OTA_DOWNLOAD):!stopped();
}

/* Renew a short-lived ticket once. Never switch releases after confirmation. */
static enum ota_state download(void)
{
    char approved[sizeof ota_version],hash[sizeof digest];
    strcpy(approved,ota_version);
    strcpy(hash,digest);
    unsigned size=bytes;
    for(unsigned attempt=0;attempt<2;attempt++){
        if(!download_active())return ota_state;
        int rc=device_download(url,OTA_TMP,bytes,digest);
        if(!download_active())return ota_state;
        if(!rc)return OTA_DONE;
        if(rc==DOWNLOAD_CORRUPT)return OTA_CORRUPT;
        if(rc==FETCH_BAD_URL)return OTA_SOURCE;
        if(rc==-4)return OTA_READ_ERROR;
        if(rc==-3)return OTA_FAILED;
        if(!hub_connected())return OTA_OFFLINE;
        if(attempt)return rc==DOWNLOAD_SERVICE?OTA_SERVICE:OTA_FAILED;
        if(rc!=-2)rt_thread_mdelay(1000);
        if(!download_active())return ota_state;
        if(!hub_connected())return OTA_OFFLINE;
        enum ota_state status=query_console(NULL);
        if(!download_active())return ota_state;
        if(status!=OTA_AVAILABLE)return status==OTA_CURRENT?OTA_CHANGED:status;
        if(strcmp(approved,ota_version) || strcmp(hash,digest) || size!=bytes)return OTA_CHANGED;
    }
    return OTA_FAILED;
}

static const char *failure(enum ota_state result)
{
    switch(result){
    case OTA_TIMEOUT:return "read timed out";
    case OTA_OFFLINE:return "network disconnected";
    case OTA_SERVICE:return "update service unavailable";
    case OTA_AUTH:return "service authorization failed";
    case OTA_ACTIVATE:return "activation required";
    case OTA_SOURCE:return "unsupported download address";
    case OTA_CORRUPT:return "file integrity or source mismatch";
    case OTA_CHANGED:return "release changed";
    case OTA_READ_ERROR:return "storage read or write";
    case OTA_FONT_ERROR:return "font mismatch";
    case OTA_ENV:return "boot environment unavailable";
    case OTA_PENDING:return "boot slot not ready";
    case OTA_POWER:return "low power";
    case OTA_FLASH_ERROR:return "flash write";
    case OTA_VERIFY_ERROR:return "flash readback";
    case OTA_COMMIT_ERROR:return "slot commit";
    case OTA_BOARD_MISMATCH:return "board mismatch";
    case OTA_MEMORY:return "insufficient memory";
    case OTA_FAILED:return "download or query failed";
    default:return "package or installation failed";
    }
}

static void record_failure(enum ota_state state)
{
    rt_kprintf("[ota] %s\n",failure(state));
    FILE *file=fopen("/data/ota.last","w");
    if(!file)return;
    fprintf(file,"%s -> %s: %s (%d)\n",HUB_RELEASE,ota_version,failure(state),state);
    fclose(file);
}

/* A card inserted after boot may still need detection and mounting. */
static enum ota_state prepare_download(void)
{
    struct statfs fs;
    struct stat st;
    if(!library_mount())return card_unavailable();
    if(!stage(OTA_DOWNLOAD))return ota_state;
    if(!hub_power_ready())return OTA_POWER;
    if(!stat(OTA_TMP,&st)){
        if(!S_ISREG(st.st_mode) || unlink(OTA_TMP))return OTA_READ_ERROR;
    }else{
        enum ota_state error=card_error();
        if(error!=OTA_MISSING)return error;
    }
    if(statfs("/sdcard",&fs))return OTA_READ_ERROR;
    if((uint64_t)fs.f_bfree*fs.f_bsize<bytes)return OTA_SPACE;
    return OTA_AVAILABLE;
}

static void upgrade(void *arg)
{
    const char *path=ota_online?OTA_TMP:OTA_PATH;
    if(ota_online){
        enum ota_state status=prepare_download();
        if(status!=OTA_AVAILABLE){finish(status,false);return;}
        /* Check before downloading, but choose the slot only just before writing. */
        status=check_slot(NULL);
        if(status!=OTA_AVAILABLE){finish(status,true);return;}
        query_thread=rt_thread_self();
        status=download();
        query_thread=RT_NULL;
        if(status==OTA_DONE && !stage(OTA_CHECK))status=ota_state;
        if(status!=OTA_DONE){
            unlink(path);
            finish(status,true);
            return;
        }
    }else rt_kprintf("[ota] check SD package\n");
    FILE *file=fopen(path,"rb");
    uint8_t *buf=file?rt_malloc(BLOCK):NULL;
    enum ota_state result;
    if(!file)result=ota_online?OTA_READ_ERROR:card_error();
    else if(!buf)result=OTA_MEMORY;
    else result=install(file,buf);
    if(file)fclose(file);
    if(buf)rt_free(buf);
    if(ota_online)unlink(path);
    if(stopped())result=ota_state;
    rt_kprintf("[ota] stage=%d result=%d ms=%u\n",ota_state,result,HUB_ELAPSED_MS(ota_started));
    if(result==OTA_DONE){
        ota_state=OTA_DONE;
        rt_thread_mdelay(1200);
        rt_hw_cpu_reset();
        result=OTA_REBOOT;
    }
    finish(result,ota_online && result!=OTA_REBOOT);
}

static void run(void (*worker)(void *),enum ota_state state)
{
    ota_busy=true;
    ota_percent=0;
    ota_started=last_block=rt_tick_get();
    ota_state=state;
    rt_thread_t t=rt_thread_create("ota",worker,NULL,ota_online?32768:16384,20,10);
    if(!t || rt_thread_startup(t)!=RT_EOK){
        if(t)rt_thread_delete(t);
        finish(OTA_MEMORY,false);
    }
}

void ota_query(void)
{
    if(ota_busy || !HAS_ONLINE_OTA)return;
    ota_online=true;
    if(!hub_connected())ota_state=OTA_OFFLINE;
    else run(check_update,OTA_QUERY);
}

void ota_local(void)
{
    if(ota_busy)return;
    ota_online=false;
    run(check_update,OTA_SCAN);
}

void ota_start(void)
{
    if(ota_busy || ota_state!=OTA_AVAILABLE)return;
    if(ota_online && !hub_connected()){ota_state=OTA_OFFLINE;return;}
    if(!ota_online && !library_ready()){ota_state=card_unavailable();return;}
    if(!hub_power_ready()){ota_state=OTA_POWER;return;}
    if(ota_online)dl_reset(bytes);
    run(upgrade,ota_online?OTA_DOWNLOAD:OTA_CHECK);
}
