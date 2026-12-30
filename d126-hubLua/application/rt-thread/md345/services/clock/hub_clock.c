/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "services/clock/hub_clock.h"
#include "services/network/hub_wifi.h"
#include "services/network/hub_retry.h"
#include "config/api_endpoints.h"
#include <rtthread.h>
#include <rtdevice.h>
#include <drivers/rtc.h>
#include <aic_core.h>
#include <aic_time.h>
#include <lwip/dns.h>
#include <lwip/tcpip.h>
#include <lwip/sockets.h>
#include <netdev.h>
#include <errno.h>
#include <string.h>

/* Keep a UTC anchor even if the RTC cannot retain a write. The monotonic
 * timer is independent of the calendar and of network availability. */
static time_t anchor;
static uint64_t anchor_us;
static bool valid_time(time_t utc)
{
    return utc>=1767225600LL && utc<4102444800LL;
}

time_t hub_utc(void)
{
    rt_enter_critical();
    time_t utc=anchor;
    uint64_t start=anchor_us;
    rt_exit_critical();
    uint64_t now=aic_get_time_us();
    if(!utc || now<start)return 0;
    utc+=(now-start)/1000000ULL;
    return valid_time(utc)?utc:0;
}

int hub_clock_minute(void)
{
    time_t utc=hub_utc();
    return utc?(int)((utc/60+8*60)%1440):-1;
}

static void anchor_time(time_t utc)
{
    rt_enter_critical();
    anchor_us=aic_get_time_us();
    anchor=utc;
    rt_exit_critical();
}

/* A successful write does not prove the RTC counter is running. Check it
 * on a later clock tick without holding up network synchronization. */
static bool rtc_ready,rtc_retry_pending;
static time_t rtc_sample;
static uint64_t rtc_us,rtc_retry;
#define RTC_RETRY_US (5*60*1000000ULL)

static bool rtc_probe(void)
{
    rt_device_t dev=rt_device_find("rtc");
    return dev && rt_device_init(dev)==RT_EOK;
}

static void rtc_check(time_t utc)
{
    if(!rtc_ready || aic_get_time_us()<rtc_retry)return;
    rtc_retry=0;
    time_t stamp=0;
    int rc=get_timestamp(&stamp);
    if(!utc){
        if(rc || !valid_time(stamp))return;
    }else if(rc || stamp<utc-1 || stamp>utc+1){
        rc=set_timestamp(utc);
        if(rc){
            rtc_sample=0;
            rtc_retry=aic_get_time_us()+RTC_RETRY_US;
            rt_kprintf("[clock] RTC write failed rc=%d, using software clock\n",rc);
            return;
        }
        stamp=utc;
    }
    rtc_sample=stamp;
    rtc_us=aic_get_time_us();
}

/* Retry a late RTC without blocking Wi-Fi or replacing a newer network time. */
static void rtc_poll(void)
{
    enum { BOOT_READS=3, LATE_READ_US=10000000 };
    static unsigned attempts;
    static uint64_t next;
    uint64_t now=aic_get_time_us();
    if(rtc_sample){
        if(now-rtc_us<2000000)return;
        time_t stamp=0,expected=rtc_sample+(now-rtc_us)/1000000ULL;
        rtc_sample=0;
        int rc=get_timestamp(&stamp);
        if(rc || !valid_time(stamp) || stamp<expected-1 || stamp>expected+1){
            if(anchor)rtc_retry=now+RTC_RETRY_US;
            else next=now+(attempts==BOOT_READS?LATE_READ_US:1000000);
            rt_kprintf("[clock] RTC mismatch rc=%d expected=%u rtc=%u\n",
                       rc,(unsigned)expected,(unsigned)stamp);
        }else{
            if(!anchor)anchor_time(stamp);
            rt_kprintf("[clock] RTC verified\n");
        }
        return;
    }
    /* Allow one delayed check per network sync, even if Wi-Fi went away.
     * A stalled counter must not trigger writes every five minutes. */
    if(rtc_ready && anchor){
        if(rtc_retry_pending && rtc_retry && now>=rtc_retry){
            rtc_retry_pending=false;
            rtc_check(hub_utc());
        }
        return;
    }
    /* A slow counter can still report its reset date on all three boot
     * reads. Allow one delayed read, never a write or a second init. */
    unsigned limit=rtc_ready?BOOT_READS+1:BOOT_READS;
    if(now<next || attempts>=limit)return;
    next=now+1000000;
    if(!rtc_ready){
        if(!rtc_probe()){
            attempts++;
            rt_kprintf("[clock] RTC init failed %u/%u\n",attempts,BOOT_READS);
            return;
        }
        rtc_ready=true;
        attempts=0;
    }
    attempts++;
    rtc_check(hub_utc());
    if(attempts==BOOT_READS && !rtc_sample)next=now+LATE_READ_US;
    if(attempts>BOOT_READS && !rtc_sample)
        rt_kprintf(HAS_CLOCK?"[clock] RTC time unavailable, waiting for network sync\n":
                             "[clock] RTC time unavailable, network sync not configured\n");
}

/* SNTP time and RTC timestamps are UTC. */
static bool decode_time(const uint8_t *reply,int length,const uint8_t *token,time_t *utc)
{
    if(length<48 || (reply[0]>>6)==3 || (reply[0]&7)!=4 ||
       ((reply[0]>>3)&7)<3 || ((reply[0]>>3)&7)>4 ||
       !reply[1] || reply[1]>15 || memcmp(reply+24,token,8))return false;
    uint32_t seconds=0;
    for(int i=40;i<44;i++)seconds=(seconds<<8)|reply[i];
    if(!seconds)return false;
    /* Unsigned subtraction also handles the 2036 NTP era change. */
    uint32_t unix_sec=seconds-2208988800u;
    time_t stamp=(time_t)unix_sec;
    if(!valid_time(stamp))return false;
    *utc=stamp;
    return true;
}

static volatile enum hub_clock_error last_error;
static volatile bool retry_now,disconnected;
static rt_thread_t clock_thread;

/* A fast reconnect can finish between two clock polls. */
void hub_clock_disconnected(void)
{
    disconnected=true;
}

void hub_clock_retry(void)
{
    if(!clock_thread)hub_clock_start();
    if(clock_thread && last_error!=CLOCK_OK)retry_now=true;
}

enum hub_clock_error hub_clock_error(void)
{
    return last_error;
}

/* Only one name lookup is in flight. The callback never references the
 * clock thread's stack. A slow DNS server cannot block the numeric peer. */
static const char *const servers[]={NTP_NUMERIC,NTP_FIRST,NTP_SECOND};
static volatile uintptr_t resolving;
static volatile uint32_t resolved;
static volatile unsigned backup;

static void reset_dns(void)
{
    resolving=0;
    resolved=0;
    backup=0;
}

static void dns_done(const char *host,const ip_addr_t *addr,void *arg)
{
    rt_enter_critical();
    if(resolving && resolving==(uintptr_t)arg){
        resolved=backup && addr && IP_IS_V4(addr)?ip4_addr_get_u32(ip_2_ip4(addr)):0;
        resolving=0;
    }
    rt_exit_critical();
}

static void dns_start(void *arg)
{
    ip_addr_t addr;
    unsigned peer=backup;
    if(resolving!=(uintptr_t)arg)return;
    const char *host=servers[peer];
    err_t rc=peer && netdev_default?dns_gethostbyname(host,&addr,dns_done,arg):ERR_VAL;
    if(rc!=ERR_INPROGRESS)dns_done(host,rc==ERR_OK?&addr:NULL,arg);
}

static enum hub_clock_error sync_server(unsigned index,uint32_t address)
{
    struct sockaddr_in peer={0};
    peer.sin_family=AF_INET;
    peer.sin_len=sizeof peer;
    peer.sin_port=lwip_htons(123);
    peer.sin_addr.s_addr=address;
    int fd=lwip_socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    if(fd<0)return CLOCK_SEND;
    struct timeval timeout={1,0};
    uint8_t query[48]={0x23},reply[96];
    time_t utc;
    uint64_t token=aic_get_time_us();
    memcpy(query+40,&token,8);
    if(lwip_setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof timeout) ||
       lwip_connect(fd,(struct sockaddr *)&peer,sizeof peer) ||
       lwip_send(fd,query,sizeof query,0)!=sizeof query){
        lwip_close(fd);
        return CLOCK_SEND;
    }
    int n=lwip_recv(fd,reply,sizeof reply,0);
    int err=errno;
    lwip_close(fd);
    if(n<0)return err==EAGAIN || err==EWOULDBLOCK || err==ETIMEDOUT?CLOCK_TIMEOUT:CLOCK_SEND;
    if(!decode_time(reply,n,query+40,&utc))return CLOCK_INVALID;
    if(!hub_connected() || disconnected)return CLOCK_SEND;
    anchor_time(utc);
    int minute=hub_clock_minute();
    rt_kprintf("[clock] synced peer=%u delay_ms=%u Beijing %02d:%02d\n",
               index,(unsigned)((aic_get_time_us()-token)/1000),minute/60,minute%60);
    /* Give an RTC missing during all boot probes one chance per sync. */
    if(!rtc_ready)rtc_ready=rtc_probe();
    rtc_retry_pending=true;
    rtc_check(utc);
    return CLOCK_OK;
}

static void clock_poll(void)
{
    static unsigned failures,candidate=1;
    static uint64_t next;
    if(disconnected){
        disconnected=false;
        reset_dns();
        failures=0;
        next=0;
    }
    bool online=hub_connected();
    if(online && !retry_now && aic_get_time_us()<next)return;
    retry_now=false;
    last_error=CLOCK_OK;

    unsigned peer=failures && !resolving && resolved?backup:0;
    enum hub_clock_error error=CLOCK_OK;
    if(online){
        error=sync_server(peer,peer?resolved:inet_addr(servers[0]));
        online=hub_connected() && !disconnected;
    }
    if(!online || error==CLOCK_OK){
        /* lwIP can combine pending requests for the same hostname. Keep
         * the next fallback across a disconnect instead of rejoining it. */
        if(online)candidate=1;
        reset_dns();
        failures=0;
        next=online?aic_get_time_us()+6*3600*1000000ULL:0;
        return;
    }

    if(failures && backup && !peer && !resolved && error==CLOCK_TIMEOUT)error=CLOCK_DNS;
    static const char *const errors[]={"ok","timeout, DNS unavailable","socket","timeout","invalid response"};
    rt_kprintf("[clock] peer=%u attempt %u/%u %s\n",peer,failures+1,
               HUB_RETRY_ATTEMPTS,errors[error]);
    if(++failures==HUB_RETRY_ATTEMPTS){
        last_error=error;
        reset_dns();
        failures=0;
        next=aic_get_time_us()+30000000;
        return;
    }
    next=aic_get_time_us()+1000*hub_retry_ms(failures);
    /* Keep a result that arrived while the numeric peer was in flight. */
    if(resolving || (!peer && backup && resolved))return;
    /* A slow lookup may span several numeric retries. Rotate only when queued. */
    unsigned count=sizeof servers/sizeof servers[0];
    resolved=0;
    backup=peer==count-1?0:candidate;
    if(backup){
        /* A lookup from a previous network may complete after reconnect. */
        static uintptr_t serial;
        if(++serial==0)serial=1;
        resolving=serial;
        if(tcpip_try_callback(dns_start,(void *)serial)!=ERR_OK)resolving=0;
        else if(++candidate==count)candidate=1;
    }
}

static void clock_worker(void *arg)
{
    for(;;){
        rtc_poll();
        if(HAS_CLOCK)clock_poll();
        rt_thread_mdelay(anchor?1000:250);
    }
}

void hub_clock_start(void)
{
    if(clock_thread)return;
    clock_thread=rt_thread_create("clock",clock_worker,NULL,6144,24,10);
    if(!clock_thread || rt_thread_startup(clock_thread)!=RT_EOK){
        if(clock_thread)rt_thread_delete(clock_thread);
        clock_thread=NULL;
        last_error=CLOCK_START;
        rt_kprintf("[clock] thread unavailable\n");
    }else if(last_error==CLOCK_START)last_error=CLOCK_OK;
}
