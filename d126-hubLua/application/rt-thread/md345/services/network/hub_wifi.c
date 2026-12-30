/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "services/network/md_upload.h"
#include "core/hub.h"
#include "services/network/hub_wifi.h"
#include "services/clock/hub_clock.h"
#include "services/store/store.h"
#include <rtthread.h>
#include <rtdevice.h>
#include <drivers/mmcsd_core.h>
#include <drivers/sdio.h>
#include <drivers/sdio_mgr.h>
#include <wlan_mgnt.h>
#include <lwip/ip_addr.h>
#include <netdev.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <unistd.h>
#include <aic_core.h>
#include <aic_time.h>
#include <lwip/sockets.h>
extern struct rt_sdio_device_id *aic_wifi_target_id(void);
extern struct rt_mmcsd_host *aic_sdmc_get_rthost(int id);
enum { LINK_OK, LINK_ABSENT, LINK_ERROR };
#include "services/network/md_station.inc"
static struct transfer state;
static volatile bool cancel, running;
static unsigned attempts;
static enum net_mode mode;
#include "services/network/hub_network.inc"
static rt_tick_t started;
static struct wifi_profile target_wifi;

static void publish(enum transfer_state s)
{
    rt_enter_critical();
    state.state=s;
    rt_exit_critical();
}
bool transfer_snapshot(struct transfer *out)
{
    rt_enter_critical();
    *out=state;
    bool busy=running;
    if(busy && out->state!=U_READY && out->state!=U_SAVED)
        out->seconds=(rt_tick_t)(rt_tick_get()-started)/RT_TICK_PER_SECOND;
    rt_exit_critical();
    return busy;
}
void transfer_stop(void)
{
    cancel=true;
}
static bool stopped(void)
{
    return !wifi_on || cancel || attempts>=5 || (rt_tick_t)(rt_tick_get()-started)>600u*RT_TICK_PER_SECOND;
}
#include "services/network/wifi_manager.inc"
static bool prepare_hotspot(void)
{
    if(rt_wlan_is_connected() || !station_down())publish(U_LEAVE);
    if(!leave_station())return false;
    /* Station is already down; restore it even if the user cancels before AP. */
    sta_pending=true;
    if(stopped())return false;
    publish(U_AP_START);
    /* Even a failed switch may detach the station's shared lwIP interface. */
    return radio_mode(RT_WLAN_AP) && !stopped();
}

static void (*probe_report)(const struct rt_wlan_info *);

static void probe_event(struct rt_wlan_device *dev,rt_wlan_dev_event_t event,
                        struct rt_wlan_buff *buf,void *arg)
{
    (void)dev;(void)event;(void)arg;
    if(buf && buf->data && buf->len==sizeof(struct rt_wlan_info) && probe_report)
        probe_report(buf->data);
}

static bool probe_networks(void)
{
    struct rt_wlan_device *dev=(struct rt_wlan_device *)rt_device_find(RT_WLAN_DEVICE_STA_NAME);
    if(!dev || !probe_report ||
       rt_wlan_dev_register_event_handler(dev,RT_WLAN_DEV_EVT_SCAN_REPORT,probe_event,NULL))return false;
    int rc=rt_wlan_scan_with_info(RT_NULL);
    rt_wlan_dev_unregister_event_handler(dev,RT_WLAN_DEV_EVT_SCAN_REPORT,probe_event);
    return rc==RT_EOK;
}

bool hub_wifi_probe(void (*report)(const struct rt_wlan_info *))
{
    if(running || !wifi_on || !report)return false;
    probe_report=report;
    return hub_network(MODE_PROBE);
}

static void worker(void *arg)
{
    char ip[16]={0};
    enum transfer_state fail;
    int sock=-1;
    if(maintaining)publish(U_WAIT_RADIO);
    while(maintaining)rt_thread_mdelay(50);
    if(forget_pending)publish(U_LEAVE);
    finish_forget();
    if(forget_pending){fail=U_WIFI;goto done;}
    if(stopped()){fail=U_END;goto done;}
    if(mode==MODE_JOIN){
        fail=join_station(false,ip);
        goto done;
    }
    publish(U_CONNECT);
    fail=prepare_radio();
    if(fail!=U_READY || stopped())goto done;
    if(mode==MODE_SCAN || mode==MODE_PROBE){
        publish(U_SCANNING);
        fail=(mode==MODE_PROBE?probe_networks():scan_networks(false))?U_SCANNED:U_SCAN_FAIL;
        goto done;
    }
    /* Only phone provisioning opens a listener, bound to the AP address. */
    if(mode!=MODE_PROVISION){fail=U_ERROR;goto done;}
    fail=U_AP_FAIL;
    if(!prepare_hotspot())goto done;
    uint64_t stamp=aic_get_time_us();
    char name[22], pass[16];
    snprintf(name,sizeof name,"D126-%04X",(unsigned)md_crc(0,&stamp,sizeof stamp)&65535);
    stamp+=rt_tick_get();
    snprintf(pass,sizeof pass,"%08X",(unsigned)md_crc(0,&stamp,sizeof stamp));
    if(stopped() || rt_wlan_start_ap(name,pass)!=RT_EOK)goto done;
    publish(U_AP_ADDRESS);
    for(int i=0;i<80&&!stopped()&&!ap_ip(ip);i++)rt_thread_mdelay(100);
    if(!ap_ip(ip) || stopped())goto done;
    rt_enter_critical();
    strcpy(state.hotspot,name);
    strcpy(state.pass,pass);
    rt_exit_critical();
    fail=U_ERROR;
    struct sockaddr_in addr={0};
    addr.sin_family=AF_INET;addr.sin_port=htons(8080);addr.sin_addr.s_addr=inet_addr(ip);
    sock=lwip_socket(AF_INET,SOCK_STREAM,0);
    if(sock<0)goto done;
    int yes=1;
    lwip_setsockopt(sock,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof yes);
    if(lwip_bind(sock,(struct sockaddr *)&addr,sizeof addr)||lwip_listen(sock,2))goto done;
    uint64_t t=aic_get_time_us();
    rt_enter_critical();
    snprintf(state.pin,sizeof state.pin,"%06u",(unsigned)(md_crc(0,&t,sizeof t)%1000000));
    snprintf(state.url,sizeof state.url,"http://%s:8080/",ip);
    state.state=U_READY;
    rt_exit_critical();
    rt_kprintf("[wifi] provisioning ready\n");
    while(!stopped()){
        fd_set set;FD_ZERO(&set);FD_SET(sock,&set);
        struct timeval tv={0,200000};
        int n=lwip_select(sock+1,&set,NULL,NULL,&tv);
        if(n<0)goto done;
        if(!n)continue;
        int client=lwip_accept(sock,NULL,NULL);
        if(client>=0){
            int rc=provision_request(client,state.pin,stopped,save_network);
            lwip_close(client);
            if(rc<0)attempts++;
            else if(rc>0){
                /* save_network puts the submitted profile first. */
                strcpy(last_network,profiles[0].ssid);
                publish(U_SAVED);
            }
        }
    }
    fail=U_END;
done:
    if(sock>=0)lwip_close(sock);
    if(stopped())fail=U_END;
    if(mode==MODE_PROVISION && sta_pending){
        enum transfer_state result=prepare_radio();
        if(result!=U_READY)fail=result;
    }
    rt_kprintf("[wifi] mode=%d result=%d ms=%u\n",mode,fail,HUB_ELAPSED_MS(started));
    rt_enter_critical();
    state.state=fail;
    memset(&target_wifi,0,sizeof target_wifi);
    running=false;
    rt_exit_critical();
    wifi_notify();
}
/* False queues the request for the next UI frame. Report startup failure
 * as a completed request, so only an explicit retry starts another worker. */
bool hub_network(enum net_mode requested)
{
    if(running || !wifi_on) return false;
    mode=requested;
    if(mode!=MODE_PROBE && (cancel || mode!=MODE_JOIN))retry_save=false;
    if(mode==MODE_JOIN){
        strcpy(target_wifi.ssid,hub.ssid);
        strcpy(target_wifi.key,hub.password);
    }
    cancel=false;attempts=0;started=rt_tick_get();
    memset(&state,0,sizeof state);
    state.state=U_CONNECT;
    running=true;
    if(!wifi_thread("wificfg",worker,19)){
        memset(&target_wifi,0,sizeof target_wifi);
        running=false;
        state.state=U_ERROR;
    }
    return true;
}
