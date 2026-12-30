/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub.h"
#include "services/network/hub_http.h"
#include "services/account/hub_avatar.h"
#include "services/account/hub_account.h"
#include "services/clock/hub_clock.h"
#include "services/network/hub_wifi.h"
#include "config/api_endpoints.h"
#include "services/network/hub_json.h"
#include "ui/md_pixels.h"
#include <rtthread.h>
#include <stdio.h>
#include <string.h>

enum { IMAGE_LIMIT=192*1024, PHOTO_ATTEMPTS=3, NAME=1, PHOTO=2 };
enum action { CHECK, POLL, PROFILE, FULL, ACK, IDLE };

struct hub_account account;
const uint16_t *hub_avatar;
static uint16_t pixels[AVATAR*AVATAR],*picture;
static struct hub_account result;
static char binding[65];
static int name_version,photo_version;
static unsigned pending,shown,confirm;
static bool preview,original_pending,metadata_pending,manual;
static bool photo,rebuilt,refresh,entered,detail,online,running,retry;
static volatile bool done;
static enum action job,next;
static uint64_t due;
static unsigned failures,photo_tries;

static int number(cJSON *data,const char *name)
{
    cJSON *v=cJSON_GetObjectItemCaseSensitive(data,name);
    return cJSON_IsNumber(v) && v->valueint>=0 && v->valueint==v->valuedouble?v->valueint:-1;
}

static void clear_owner(void)
{
    memset(&result,0,sizeof result);
    binding[0]=0;
    pending=photo_tries=0;
    photo_version=-1; /* No metadata yet. A disabled avatar has a valid version. */
    photo=preview=original_pending=metadata_pending=false;
}

static void activate(const char *code)
{
    if(*code){
        clear_owner();
        rebuilt=false;
        result.known=true;
        strcpy(result.code,code);
        next=POLL;
    }else next=PROFILE;
}

/* The server may send a flag as 0/1 or a JSON boolean. Versions and sizes
 * are still integers. Keep addresses and credentials out of the status text. */
static int flag(cJSON *data,const char *name)
{
    cJSON *v=cJSON_GetObjectItemCaseSensitive(data,name);
    return cJSON_IsBool(v)?!!cJSON_IsTrue(v):number(data,name);
}

/* Only the 128x128 preview has a declared byte count and PNG layout. */
static const char *download_avatar(const char *url,int expected)
{
    static const char png[]="\x89PNG\r\n\x1a\n\0\0\0\rIHDR\0\0\0\x80\0\0\0\x80\x08";
    if(!*url)return "云端未返回头像地址";
    if(strlen(url)>=AVATAR_URL_MAX)return "头像地址过长";
    char *data=NULL;
    int n;
    if(expected){
        if(expected<33 || expected>IMAGE_LIMIT)return "头像大小超出范围";
        data=pix_alloc(expected+1);
        if(!data)return "头像内存不足";
        n=fetch_avatar(url,data,expected);
    }else n=fetch_original(url,picture);
    const char *error=NULL;
    if(n==FETCH_NO_MEMORY)error="头像内存不足";
    else if(n==FETCH_BAD_URL)error="头像地址格式错误";
    else if(n==FETCH_BAD_IMAGE)error="头像解码失败";
    else if(n==-4)error="头像链接不可用";
    else if(n==-3 || (n>=0 && expected && n!=expected))error="头像大小不符";
    else if(n<0)error="头像下载失败";
    else if(expected && memcmp(data,png,sizeof png-1))error="头像格式不符";
    else if(expected && !game_cover(picture,AVATAR,AVATAR,(unsigned char *)data,n))error="头像解码失败";
    pix_free(data);
    if(error)rt_kprintf("[avatar] %s failed try=%u fetch=%d\n",expected?"preview":"original",photo_tries,n);
    return error;
}

static const char *avatar(cJSON *image)
{
    int enabled=flag(image,"enabled"),version=number(image,"version");
    pending&=~PHOTO;
    if(version!=photo_version || enabled!=1){
        photo_tries=0;
        photo=preview=original_pending=false;
    }
    metadata_pending=true;
    if(version<0 || (enabled!=0 && enabled!=1))return "头像信息不完整";
    photo_version=version;
    if(enabled && flag(image,"ready")!=1)return "云端头像未就绪";
    metadata_pending=false;
    if(!enabled){pending|=PHOTO;return "云端未启用头像";}
    /* A repeated delta for the same owner and version may omit the original. */
    if(photo && !preview){
        pending|=PHOTO;
        return NULL;
    }
    if(photo_tries>=PHOTO_ATTEMPTS)return result.avatar_status;

    const char *original=json_text(image,"original_url"),*url=json_text(image,"url");
    if(*original)original_pending=true;
    photo_tries++;
    picture=pix_alloc(sizeof pixels);
    if(!picture)return "头像内存不足";
    const char *error=download_avatar(original,0);
    if(!error){
        photo=true;
        preview=original_pending=false;
    }else if(preview || (*url && strcmp(original,url))){
        if(preview){
            /* The last attempt may have partially overwritten the work buffer. */
            pix_free(picture);
            picture=NULL;
        }else{
            int size=number(image,"size");
            error=size>0?download_avatar(url,size):"头像大小超出范围";
            photo=preview=!error;
            if(error)return error;
        }
        /* A preview is final only on servers which supply no original. */
        if(original_pending)return "暂用小图，按 A 重试原图";
    }else{
        photo=preview=false;
        return error;
    }
    photo_tries=0;
    pending|=PHOTO;
    return preview?"云端仅提供小图":NULL;
}

static void profile(void)
{
    cJSON *data=device_data(job==FULL?DEVICE_PATH DEVICE_FULL_QUERY:DEVICE_PATH DEVICE_INCREMENTAL_QUERY,NULL);
    int bound=number(data,"bound");
    const char *id=json_text(data,"binding_id");
    if(bound==0){
        clear_owner();
        rebuilt=false;
        result.known=true;
        next=CHECK;
        retry=true;
    }else if(bound!=1 || !*id || strlen(id)>=sizeof binding ||
             strspn(id,"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_")!=strlen(id)){
        result.error=true;
        next=PROFILE;
    }else{
        bool changed=strcmp(id,binding)!=0;
        if(changed){
            clear_owner();
            strcpy(binding,id);
        }
        result.known=result.bound=true;
        result.code[0]=0;
        int name=flag(data,"profile_update"),image=flag(data,"avatar_update");
        if(name==1){
            cJSON *p=cJSON_GetObjectItemCaseSensitive(data,"profile");
            const char *s=json_text(p,"nickname");
            name_version=number(p,"version");
            pending&=~NAME;
            if(name_version>=0 && *s && strlen(s)<sizeof result.nickname){
                strcpy(result.nickname,s);
                pending|=NAME;
            }else retry=true;
        }else if(name!=0)retry=true;
        if(image==1){
            if(manual)photo_tries=0;
            result.avatar_status=avatar(cJSON_GetObjectItemCaseSensitive(data,"avatar"));
            if(!(pending&PHOTO) && photo_tries<PHOTO_ATTEMPTS && failures<3)retry=true;
        }else if(image!=0){
            result.avatar_status="头像信息不完整";
            if(failures<3)retry=true;
        }else if(!photo && !result.avatar_status)result.avatar_status="云端未返回头像";
        /* A full request rotates the binding id. Never repeat it on a partial response. */
        /* A not-ready version has no download attempt yet. It still needs
         * one explicit refresh if the server now reports an empty delta. */
        bool missing=manual && !image && (metadata_pending || photo_version<0 ||
                                          preview || original_pending || photo_tries);
        manual=false;
        if(job!=FULL && !rebuilt && (missing || (changed && (!name || !image)))){
            rebuilt=true;
            next=FULL;
        }else{
            /* The rebuild guard belongs to this owner change only. */
            rebuilt=false;
            next=retry?PROFILE:IDLE;
        }
    }
    cJSON_Delete(data);
}

static void acknowledge(void)
{
    char body[160];
    int n=snprintf(body,sizeof body,"{\"binding_id\":\"%s\"",binding);
    if(confirm&NAME)n+=snprintf(body+n,sizeof body-n,",\"profile_version\":%d",name_version);
    if(confirm&PHOTO)n+=snprintf(body+n,sizeof body-n,",\"avatar_version\":%d",photo_version);
    strcpy(body+n,"}");
    cJSON *data=device_data(DEVICE_PATH DEVICE_ACK_SUFFIX,body);
    /* A lost response may already have been accepted. On conflict or error,
     * query the current owner before acknowledging anything again. */
    pending&=~confirm;
    if(!data){
        pending=0;
        result.error=true;
        next=PROFILE;
        return;
    }
    if(number(data,"bound")==0){
        clear_owner();
        rebuilt=false;
        next=CHECK;
    }else if(number(data,"bound")!=1 || strcmp(json_text(data,"binding_id"),binding)){
        clear_owner();
        result.error=true;
        next=PROFILE;
    }else if(((confirm&NAME) && flag(data,"profile_update")!=0) ||
             ((confirm&PHOTO) && flag(data,"avatar_update")!=0)){
        next=PROFILE;
        retry=true;
    }
    cJSON_Delete(data);
}

static void worker(void *arg)
{
    char code[7];
    retry=false;
    result.error=false;
    if(job==CHECK){
        if(ota_check_activation(code))activate(code);
        else result.error=true;
    }else if(job==POLL){
        int status=console_activate();
        if(status>0){
            result.code[0]=0;
            next=CHECK;
        }else if(status<0){
            result.error=true;
            next=CHECK;
        }
    }else if(job==ACK)acknowledge();
    else profile();
    if(result.error || retry)
        rt_kprintf("[account] job=%d failed=%d retry=%d\n",job,result.error,retry);
    done=true;
}

/* Called only after the framebuffer containing these fields was submitted. */
void account_presented(void)
{
    if(running || !online || account.error || !account.bound)return;
    shown|=pending&PHOTO;
    if(hub_profile_level()==2)shown|=pending&NAME;
}

void account_refresh(void)
{
    refresh=true;
}

bool account_poll(uint64_t now)
{
    if(!HAS_PROFILE)return false;
    int level=hub_profile_level();
    bool redraw=false,page=level!=0,binding_page=level==2;
    bool opening=(page && !entered) || (binding_page && !detail);
    entered=page;
    detail=binding_page;
    if(!detail)refresh=false;
    bool ready=hub_connected() && hub_utc();
    if(!ready && online){
        online=false;
        account=(struct hub_account){0};
        hub_avatar=NULL;
        shown=0;
        return true;
    }
    if(running){
        if(!done)return false;
        /* Publish complete pixels only on the UI thread. */
        if(picture){
            if(photo)memcpy(pixels,picture,sizeof pixels);
            pix_free(picture);
            picture=NULL;
        }
        running=false;
        shown=0;
        if(!online)return false;
        /* The activation check does not establish the owner. Keep cached
         * fields private until a profile verifies the binding after reconnect. */
        if(result.error || (!account.known && result.bound && job==CHECK)){
            account=(struct hub_account){.error=result.error};
            hub_avatar=NULL;
        }else{
            account=result;
            hub_avatar=photo?pixels:NULL;
        }
        /* A successful nickname ACK must not restart the photo retry timer. */
        if(job==ACK && next==PROFILE && !result.error && !retry)return true;
        unsigned delay=next==POLL?4:next==IDLE?30:0;
        if(result.error || retry){
            delay=4u<<failures;
            if(failures<3)failures++;
        }else if(next!=PROFILE || job==ACK)failures=0;
        due=now+(uint64_t)delay*1000000;
        return true;
    }
    if(!ready)return redraw;
    if(hub_account_paused())
        return redraw;
    if(!online){online=true;next=CHECK;due=0;failures=photo_tries=0;}
    char code[7];
    if(ota_take_activation(code)){
        activate(code);
        if(*code){
            account=result;
            hub_avatar=NULL;
            shown=0;
            redraw=true;
        }
        due=now;
    }
    if(refresh || (opening && next==POLL)){
        manual=refresh;
        failures=0;
        next=CHECK;
        due=0;
        refresh=false;
    }else if(opening && next==IDLE){
        next=PROFILE;
        due=0;
    }
    confirm=shown&pending;
    if(confirm && next!=CHECK && next!=FULL)job=ACK;
    else{
        if(now<due || (next==POLL && !detail) || (next==IDLE && !page))return redraw;
        job=next==IDLE?PROFILE:next;
    }
    rt_thread_t t=rt_thread_create("account",worker,NULL,32768,22,10);
    done=false;
    if(t && rt_thread_startup(t)==RT_EOK)running=true;
    else{
        rt_kprintf("[account] worker unavailable\n");
        shown=0;
        next=job==ACK?PROFILE:job;
        due=now+4000000;
    }
    return redraw;
}
