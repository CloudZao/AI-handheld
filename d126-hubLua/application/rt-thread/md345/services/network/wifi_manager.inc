/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "services/network/hub_retry.h"

/* One foreground worker or one background attempt owns the radio.
 * SDK calls can block, so only protect the handoff, never the calls. */
static struct rt_semaphore wifi_wake;
static bool wake_ready;
static volatile bool maintaining, forget_pending, retry_save;
static bool sta_pending;
static volatile enum transfer_state restore_error;

enum transfer_state hub_wifi_error(void)
{
    return wifi_on && !hub_connected()?restore_error:U_IDLE;
}

/* Keep the last working SSID across retries. Hidden APs do not appear in scans. */
static char last_network[33];
static uint32_t last_id;

static void load_last_network(void)
{
    last_id=0;
    strcpy(last_network,hub_saved_name(0));
    if(!saved_count)return;
    FILE *f=fopen(PROFILE ".last","rb");
    if(!f)return;
    uint32_t id;
    bool ok=fread(&id,sizeof id,1,f)==1 && fgetc(f)==EOF && !ferror(f);
    if(fclose(f) || !ok)return;
    for(unsigned i=0;i<saved_count;i++){
        const char *ssid=profiles[i].ssid;
        if(md_crc(0,ssid,strlen(ssid))==id){
            last_id=id;
            strcpy(last_network,ssid);
            return;
        }
    }
}

/* Record only an SSID hint after DHCP. Never reorder the live saved list. */
static void remember_network(const char *ssid)
{
    strcpy(last_network,ssid);
    uint32_t id=md_crc(0,ssid,strlen(ssid));
    if(id==last_id)return;
    FILE *f=fopen(PROFILE ".last","wb");
    if(!f)return;
    bool ok=fwrite(&id,sizeof id,1,f)==1;
    if(!fclose(f) && ok)last_id=id;
}

static char joined_ssid[33],joined_key[64];

/* rt_wlan_get_info also requests RSSI. Check the driver once at association. */
bool hub_current(const char *ssid)
{
    rt_enter_critical();
    bool match=wifi_on && rt_wlan_is_connected() && joined_ssid[0] && !strcmp(joined_ssid,ssid);
    rt_exit_critical();
    return match;
}

static void clear_join(void)
{
    rt_enter_critical();
    joined_ssid[0]=joined_key[0]=0;
    retry_save=false;
    rt_exit_critical();
}

static void wifi_notify(void)
{
    if(wake_ready)rt_sem_release(&wifi_wake);
}

static void link_lost(int event,struct rt_wlan_buff *buf,void *arg)
{
    hub_clock_disconnected();
    store_disconnected();
    clear_join();
    if(!running && !maintaining){
        rt_kprintf("[wifi] link lost, waking restore\n");
        wifi_notify();
    }
}

static volatile unsigned generation;

bool hub_wifi_toggle(void)
{
    if(wifi_on){
        FILE *f=fopen(PROFILE ".off","wb");
        if(!f || fclose(f))return false;
    }else if(unlink(PROFILE ".off") && hub_exists(PROFILE ".off"))return false;
    wifi_on=!wifi_on;
    generation++;
    restore_error=U_IDLE;
    if(!wifi_on){
        forget_pending=true;
        if(running)transfer_stop();
    }
    wifi_notify();
    return true;
}

bool hub_forget(unsigned index)
{
    if(index>=saved_count)return false;
    char ssid[sizeof profiles[index].ssid];
    strcpy(ssid,profiles[index].ssid);
    if(!remove_profile(index))return false;
    generation++;
    /* A background join may finish while the updated list is written. */
    if(hub_current(ssid))forget_pending=true;
    restore_error=U_IDLE;
    wifi_notify();
    return true;
}

static bool leave_station(void)
{
    if(!rt_wlan_is_connected() && station_down()){clear_join();return true;}
    int rc=RT_EOK;
    if(rt_wlan_is_connected()){
        rt_kprintf("[wifi] leaving station\n");
        rc=rt_wlan_disconnect();
    }
    for(int i=0;i<40 && !station_down();i++)rt_thread_mdelay(50);
    if(rc || rt_wlan_is_connected() || !station_down()){
        rt_kprintf("[wifi] disconnect rc=%d\n",rc);
        return false;
    }
    clear_join();
    return true;
}

static bool leave_hotspot(void)
{
    if(!rt_wlan_ap_is_active())return true;
    int rc=rt_wlan_ap_stop();
    if(rc || rt_wlan_ap_is_active()){
        rt_kprintf("[wifi] AP stop rc=%d\n",rc);
        return false;
    }
    return true;
}

static bool interrupted(bool background)
{
    return !wifi_on || (background ? (running || forget_pending) : stopped());
}

static enum transfer_state prepare_radio(void)
{
    if(!leave_hotspot())return U_AP_FAIL;
    if(!wifi_on)return U_END;
    if(sta_pending){
        if(!radio_mode(RT_WLAN_STATION))return U_RADIO_FAIL;
        sta_pending=false;
        return U_READY;
    }
    int rc=radio_start();
    if(rc!=LINK_OK){
        rt_kprintf("[wifi] radio init rc=%d\n",rc);
        return U_RADIO_FAIL;
    }
    return U_READY;
}

static volatile bool join_failed;

static void join_fail(int event,struct rt_wlan_buff *buf,void *arg)
{
    (void)event;(void)buf;(void)arg;
    join_failed=true;
}

/* The driver may block inside connect_adv. Poll only for a pending result. */
static int station_join(const char *ssid,const char *key,bool background,struct scan_hint *hint)
{
    struct rt_wlan_info info;
    size_t n=strlen(ssid);
    if(!n || n>32)return -RT_EINVAL;
    memset(&info,0,sizeof info);
    info.ssid.len=(rt_uint8_t)n;
    memcpy(info.ssid.val,ssid,n);
    retry_save=false;
    join_failed=false;
    if(rt_wlan_register_event_handler(RT_WLAN_EVT_STA_CONNECTED_FAIL,join_fail,NULL)!=RT_EOK)
        return -RT_ERROR;
    if(hint){
        memcpy(info.bssid,hint->bssid,sizeof hint->bssid);
        info.channel=hint->channel;
        hint->channel=0;
    }
    if(!background)publish(hint?U_DIRECT:U_ASSOC);
    rt_tick_t begin=rt_tick_get();
    int rc=rt_wlan_connect_adv(&info,key[0]?key:NULL);
    rt_kprintf("[wifi] join ch=%d driver=%ums rc=%d\n",info.channel,
               HUB_ELAPSED_MS(begin),rc);
    for(int waited=0;rc==RT_EOK && waited<RT_WLAN_CONNECT_WAIT_MS;waited+=100){
        if(rt_wlan_is_connected() || join_failed || interrupted(background))break;
        if(!background && !waited)publish(U_WAIT_LINK);
        rt_thread_mdelay(100);
    }
    rt_wlan_unregister_event_handler(RT_WLAN_EVT_STA_CONNECTED_FAIL);
    if(rt_wlan_is_connected()){
        /* A foreground scan may inherit only the requested association. */
        bool keep=background ? !forget_pending : !stopped();
        if(wifi_on && keep && station_matches(ssid)){
            rt_enter_critical();
            if(rt_wlan_is_connected()){
                strcpy(joined_ssid,ssid);
                strcpy(joined_key,key);
            }
            rt_exit_critical();
            return RT_EOK;
        }
        leave_station();
    }else if(rc==RT_EOK && !join_failed){
        /* A pending association must not complete during a later request. */
        rt_wlan_disconnect();
        return -RT_ETIMEOUT;
    }
    return rc==RT_EOK?-RT_ERROR:rc;
}

bool hub_joined(const char *ssid,const char *key)
{
    int index=hub_saved_index(ssid);
    return index>=0 && !strcmp(profiles[index].key,key) && hub_current(ssid) &&
           !strcmp(joined_key,key);
}

/* DHCP polls share one association. Keep the join number visible. */
static void join_stage(enum transfer_state stage,unsigned attempt,unsigned check)
{
    rt_enter_critical();
    state.state=stage;
    if(!check)state.attempt=attempt;
    state.ip_check=check;
    state.code=0;
    rt_exit_critical();
}

/* AIC8800 wlan_if.h documents the negative wlan_start_sta results.
 * Do not assume every failed association indicates an incorrect key. */
static enum transfer_state join_error(int rc)
{
    if(rc==-12)return U_AUTH_FAIL;
    if(rc==-6)return U_DHCP_FAIL;
    if(rc==-RT_ETIMEOUT)return U_JOIN_TIMEOUT;
    return U_WIFI;
}

/* The owner of the radio distinguishes an early driver error from a
 * complete series of IP checks on the same DHCP transaction. */
static bool dhcp_exhausted;

static enum transfer_state save_join(const struct wifi_profile *target)
{
    publish(U_SAVING);
    retry_save=true;
    if(!save_network(target->ssid,target->key)){
        rt_kprintf("[wifi] profile save failed\n");
        return U_SAVE_FAIL;
    }
    retry_save=false;
    remember_network(target->ssid);
    return U_JOINED;
}

static enum transfer_state join_one(bool background,char ip[16],
                                    const struct wifi_profile *target,struct scan_hint *hint)
{
    if(interrupted(background))return U_END;
    const bool manual=!background;
    dhcp_exhausted=false;
    if(background && station_ip(ip))return U_READY;
    if(target && !wifi_key_valid(strlen(target->key)))return U_KEY_SHORT;
    if(manual){
        if(saved_count==MAX_SAVED && hub_saved_index(target->ssid)<0)return U_FULL;
        if(!hub_joined(target->ssid,target->key)){
            if(rt_wlan_is_connected() || !station_down())publish(U_LEAVE);
            if(!leave_station())return U_WIFI;
        }
    }
    bool started_here=target && !rt_wlan_is_connected();
    if(started_here){
        /* The WLAN disconnect event precedes lwIP clearing the old address. */
        if(!station_down() && !leave_station())return U_WIFI;
        if(interrupted(background))return U_END;
        rt_kprintf("[wifi] %s join\n",manual?"manual":"saved");
        int rc=station_join(target->ssid,target->key,background,hint);
        if(interrupted(background))return U_END;
        if(rc!=RT_EOK){
            rt_kprintf("[wifi] join failed rc=%d\n",rc);
            if(manual){
                rt_enter_critical();
                state.code=rc;
                rt_exit_critical();
            }
            return join_error(rc);
        }
    }
    enum { DHCP_POLLS=25, DHCP_LIMIT=HUB_IP_CHECKS*DHCP_POLLS };
    rt_tick_t start=rt_tick_get();
    for(unsigned i=0;i<=DHCP_LIMIT;i++){
        if(interrupted(background)){
            if(manual && started_here)leave_station();
            return U_END;
        }
        if(station_ip(ip)){
            if(target && !hub_current(target->ssid))return U_WIFI;
            if(interrupted(background))return U_END;
            station_ready(start);
            if(manual)return save_join(target);
            if(target)remember_network(target->ssid);
            return U_READY;
        }
        if(!rt_wlan_is_connected()){
            rt_kprintf("[wifi] link lost before IP\n");
            return U_LINK_LOST;
        }
        if(!station_dev()){
            rt_kprintf("[wifi] STA interface lost before IP\n");
            leave_station();
            return U_RADIO_FAIL;
        }
        if(i==DHCP_LIMIT)break;
        if(manual && !(i%DHCP_POLLS))join_stage(U_DHCP,0,1+i/DHCP_POLLS);
        if(i%DHCP_POLLS==5)station_check(true);
        rt_thread_mdelay(100);
    }
    dhcp_exhausted=true;
    station_check(false);
    rt_kprintf("[wifi] IP readiness timeout\n");
    leave_station();
    return U_DHCP_FAIL;
}

static enum transfer_state join_saved(unsigned index,unsigned epoch,char ip[16],struct scan_hint *hint)
{
    struct wifi_profile target;
    rt_enter_critical();
    if(generation!=epoch || index>=saved_count){
        rt_exit_critical();
        return U_END;
    }
    target=profiles[index];
    rt_exit_critical();
    enum transfer_state result=join_one(true,ip,&target,hint);
    /* The chosen AP may have moved. Retry by SSID before trying another network. */
    if(hint && (result==U_WIFI || result==U_JOIN_TIMEOUT || result==U_LINK_LOST) &&
       generation==epoch && !interrupted(true) && !rt_wlan_is_connected())
        result=join_one(true,ip,&target,NULL);
    if(generation!=epoch || !wifi_on){
        if(hub_saved_index(target.ssid)<0 || !wifi_on)leave_station();
        return U_END;
    }
    return result;
}

static enum transfer_state join_station(bool background,char ip[16])
{
    if(interrupted(background))return U_END;
    if(!background){
        /* Only the original page and the same live association can retry a write. */
        if(retry_save && hub_current(target_wifi.ssid) && station_ip(ip))return save_join(&target_wifi);
        retry_save=false;
        /* This worker owns the radio. An authentication retry can reuse STA mode. */
        bool prepared=false;
        for(unsigned attempt=1;;attempt++){
            if(interrupted(false))return U_END;
            join_stage(prepared?U_ASSOC:U_CONNECT,attempt,0);
            enum transfer_state result=prepared?U_READY:prepare_radio();
            if(result==U_READY)result=join_one(false,ip,&target_wifi,manual_hint(target_wifi.ssid));
            prepared=result==U_AUTH_FAIL;
            if(interrupted(false))return U_END;
            if(!wifi_retryable(result) || attempt>=HUB_RETRY_ATTEMPTS ||
               (result==U_DHCP_FAIL && dhcp_exhausted))return result;
            publish(result);
            unsigned wait=hub_retry_ms(attempt);
            rt_kprintf("[wifi] manual %u/%u state=%d retry=%ums\n",
                       attempt,HUB_RETRY_ATTEMPTS,result,wait);
            for(unsigned t=0;t<wait && !interrupted(false);t+=100)rt_thread_mdelay(100);
        }
    }
    if(rt_wlan_is_connected())return join_one(true,ip,NULL,NULL);
    if(!saved_count)return U_CONFIG;

    unsigned epoch=generation;
    int recent=saved_count==1?0:hub_saved_index(last_network);
    /* Forgetting the last working SSID must not strand hidden profiles. */
    if(recent<0 && last_network[0])recent=0;
    enum transfer_state result=U_NOT_NEAR;
    if(recent>=0){
        rt_kprintf("[wifi] reconnect last network\n");
        result=join_saved(recent,epoch,ip,NULL);
        if(result==U_READY || result==U_END || !leave_station() || saved_count==1)return result;
    }
    if(!scan_networks(true))return U_SCAN_FAIL;
    if(interrupted(background) || generation!=epoch)return U_END;
    for(unsigned i=0;i<saved_count;i++){
        if((int)i==recent || !(seen & (1u<<i)))continue;
        result=join_saved(i,epoch,ip,saved_hints[i].channel?&saved_hints[i]:NULL);
        if(result==U_READY || result==U_END || !leave_station())return result;
    }
    /* Try one hidden profile per empty scan. Once normal retries have
     * failed, a visible but unusable AP must not block that rotation. */
    unsigned count=saved_count;
    if(recent<0 || count<2 || (seen && restore_error==U_IDLE))return result;
    static unsigned cursor;
    for(unsigned n=0;n<count;n++){
        if(cursor>=count)cursor=0;
        unsigned i=cursor++;
        if((int)i==recent || (seen & (1u<<i)))continue;
        bool exhausted=dhcp_exhausted;
        enum transfer_state extra=join_saved(i,epoch,ip,NULL);
        if(extra==U_READY || extra==U_END)return extra;
        dhcp_exhausted=exhausted;
        leave_station();
        break;
    }
    return result;
}

static void finish_forget(void)
{
    if(forget_pending && leave_station())forget_pending=false;
}

static void wifi_keep(void *arg)
{
    unsigned failures=0,reads=0,wait=0;
    for(;;){
        if(rt_sem_take(&wifi_wake,rt_tick_from_millisecond(wait))==RT_EOK){
            failures=reads=0;
            restore_error=U_IDLE;
        }
        wait=1000;
        rt_enter_critical();
        maintaining=!running;
        rt_exit_critical();
        if(!maintaining){failures=0;restore_error=U_IDLE;continue;}
        finish_forget();
        /* Retry transient storage errors only. A blank or damaged list needs no polling. */
        if(wifi_on && !hub_saved() && profile_error==PROFILE_IO && reads<HUB_RETRY_ATTEMPTS){
            reads++;
            profile_error=load_profiles(false);
            if(hub_saved())load_last_network();
        }
        if(forget_pending || rt_wlan_ap_is_active()){
            if(!leave_hotspot()){restore_error=U_AP_FAIL;wait=5000;}
        }else if(wifi_on && !sta_pending && !hub_saved() && profile_error){
            if(profile_error==PROFILE_IO && reads<HUB_RETRY_ATTEMPTS)wait=hub_retry_ms(reads);
            else{restore_error=U_CONFIG;wait=5000;}
        }else if(!wifi_on || (!sta_pending && (hub_connected() || !hub_saved()))){
            failures=0;
            restore_error=U_IDLE;
            wait=5000;
        }else if(!hub_saved() && failures>=HUB_RETRY_ATTEMPTS){
            wait=5000;
        }else{
            char ip[16];
            enum transfer_state result=prepare_radio();
            if(result==U_READY && hub_saved())result=join_station(true,ip);
            if(result==U_END || result==U_READY){
                failures=0;
                restore_error=U_IDLE;
            }else{
                if(result==U_DHCP_FAIL && dhcp_exhausted)failures=HUB_RETRY_ATTEMPTS;
                else if(failures<HUB_RETRY_ATTEMPTS)failures++;
                if(failures>=HUB_RETRY_ATTEMPTS){
                    restore_error=result;
                    wait=5000;
                }else wait=hub_retry_ms(failures);
                rt_kprintf("[wifi] restore %u/%u state=%d retry=%ums\n",
                           failures,HUB_RETRY_ATTEMPTS,result,wait);
            }
        }
        maintaining=false;
    }
}

static bool wifi_thread(const char *name,void (*entry)(void *),rt_uint8_t priority)
{
    rt_thread_t th=rt_thread_create(name,entry,NULL,16384,priority,10);
    if(!th)return false;
    if(rt_thread_startup(th)==RT_EOK)return true;
    rt_thread_delete(th);
    return false;
}

void hub_wifi_start(void)
{
    profiles_init();
    load_last_network();
    if(rt_sem_init(&wifi_wake,"wifiev",0,RT_IPC_FLAG_FIFO)!=RT_EOK){
        rt_kprintf("[wifi] event init failed\n");
        return;
    }
    wake_ready=true;
    if(rt_wlan_register_event_handler(RT_WLAN_EVT_STA_DISCONNECTED,link_lost,NULL)!=RT_EOK)
        rt_kprintf("[wifi] disconnect event unavailable, polling\n");
    if(!wifi_thread("wifikeep",wifi_keep,21))rt_kprintf("[wifi] keeper unavailable\n");
}
