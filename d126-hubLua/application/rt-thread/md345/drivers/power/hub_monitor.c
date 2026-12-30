/* Reuse diag345's BQ27220 measurements outside the render/input thread. */
#include "core/hub.h"
#include "drivers/power/hub_monitor.h"
#include "core/hub_build.inc"
#include "services/clock/hub_clock.h"
#include "services/network/hub_wifi.h"
#include "config/api_endpoints.h"
#include <rtthread.h>
#include <rtdevice.h>
#include <wlan_mgnt.h>
#include <aic_core.h>
#include <aic_hal_gpio.h>
#include <aic_time.h>
#include <string.h>
#ifdef AIC_DISP_MIPI_DSI
#include <aic_hal_dsi.h>
#endif

#define GAUGE_ADDR 0x55u
static struct rt_i2c_bus_device *bus;
static struct hub_meter current={-1,0,false,false,-1};
static volatile bool logging=HUB_HWMON_DEFAULT;

#ifdef RT_USING_FINSH
#include <finsh.h>
static int hwmon(int argc,char **argv)
{
    if(argc==2 && !strcmp(argv[1],"off")){logging=false;hub_frame_sample(NULL);}
    else if(argc==2 && !strcmp(argv[1],"on"))logging=true;
    else if(argc!=1){
        rt_kprintf("hwmon [on|off]\n");
        return -RT_EINVAL;
    }
    rt_kprintf("[hw] monitor %s\n",logging?"on":"off");
    return 0;
}
MSH_CMD_EXPORT(hwmon, Enable or mute periodic hardware readings);
#endif

/* BQ27220, SLUUBD4A table 2-1. Keep both messages under one bus lock.
 * Return an unsigned word or -1. Only Current() is cast to signed. */
static int gauge_word(uint8_t reg)
{
    uint8_t data[2];
    struct rt_i2c_msg msgs[] = {
        { .addr = GAUGE_ADDR, .flags = RT_I2C_WR, .buf = &reg, .len = 1 },
        { .addr = GAUGE_ADDR, .flags = RT_I2C_RD, .buf = data, .len = 2 },
    };
    if(!bus)return -1;
    if(rt_i2c_transfer(bus,msgs,2)!=2){
        rt_thread_mdelay(2);
        if(rt_i2c_transfer(bus,msgs,2)!=2)return -1;
    }
    return data[0] | (data[1]<<8);
}

static int display_soc(int raw)
{
    if(raw<0 || raw>100)return -1;
    return raw<=5?0:((raw-5)*100+47)/95;
}

/* The first frame is drawn before the monitor configures the pins. */
static bool power_pins_ready;

static bool plugged(void)
{
    /* VBUS1 via ER1/PR2. PD0 is charger STAT, not proof of input power. */
    return power_pins_ready && rt_pin_read(PA8)==PIN_HIGH;
}

static bool charging(void)
{
    return power_pins_ready && rt_pin_read(PD0)==PIN_LOW;
}

#define SAMPLE_WINDOW_US 3000000ULL
#define WAIT_FOR_DISPLAY UINT64_MAX
/* A voltage sample can be fresh even when the SOC register failed. */
static uint64_t meter_at,sampled,shutdown_at;
static unsigned shutdown_rounds;
static int battery_mv=-1,battery_raw=-1,last_pct=-1;
static int battery_ma=-1,battery_temp=-1;

static void cancel_shutdown(void)
{
    shutdown_at=0;
    shutdown_rounds=0;
}

static uint64_t shutdown_deadline(void)
{
    if(shutdown_at && (plugged() || charging()))cancel_shutdown();
    return shutdown_at;
}

static void update_meter(void)
{
    int mv=gauge_word(0x08);
    if(mv<=0 || mv>5000)mv=-1;
    int raw=mv<0?-1:gauge_word(0x2c),pct=display_soc(raw);
    uint64_t now=aic_get_time_us();
    rt_enter_critical();
    if(plugged() || charging() || pct>1)cancel_shutdown();
    else if(pct>=0 && !shutdown_rounds && (!shutdown_at || now-sampled>SAMPLE_WINDOW_US))
        shutdown_at=WAIT_FOR_DISPLAY;
    /* Only the display can reuse a recent reading after an I2C error. */
    if(pct>=0){last_pct=pct;sampled=now;}
    current.pct=pct;
    rt_exit_critical();

    /* Publish the safety reading first. Keep I2C out of the low-priority
     * logger, which can be preempted for several frames during a transfer. */
    int ma=-1,temp=-1;
    if(logging && mv>0){
        ma=gauge_word(0x0c);
        temp=gauge_word(0x28);
    }
    rt_enter_critical();
    meter_at=now;
    battery_mv=mv;
    battery_raw=raw;
    battery_ma=ma;
    battery_temp=temp;
    rt_exit_critical();
}

/* Read the last monitor sample. Diagnostics never poll the gauge themselves. */
int hub_battery_mv(void)
{
    rt_enter_critical();
    int mv=battery_mv;
    uint64_t at=meter_at;
    rt_exit_critical();
    return mv>0 && aic_get_time_us()-at<=SAMPLE_WINDOW_US ? mv : -1;
}

bool hub_power_ready(void)
{
    rt_enter_critical();
    bool ok=plugged() || (sampled && current.pct>=20 &&
                          aic_get_time_us()-sampled<=SAMPLE_WINDOW_US);
    rt_exit_critical();
    return ok;
}

unsigned hub_shutdown_seconds(bool show)
{
    rt_enter_critical();
    uint64_t now=aic_get_time_us(),due=shutdown_deadline();
    bool valid=current.pct>=0,sent=shutdown_rounds!=0;
    if(now-sampled>SAMPLE_WINDOW_US)due=0;
    /* A slow card scan must not consume the warning before it is drawn. */
    if(show && due==WAIT_FOR_DISPLAY)due=shutdown_at=now+HUB_POWER_DELAY*1000000ULL;
    rt_exit_critical();
    if(!due)return 0;
    if(due==WAIT_FOR_DISPLAY)return HUB_POWER_DELAY;
    if(sent)return HUB_POWER_DUE;
    if(now>=due)return valid?HUB_POWER_DUE:1;
    return (unsigned)((due-now+999999)/1000000);
}

#if HUB_POWER_PULSE_MS
static bool cutoff_due(void)
{
    uint64_t now=aic_get_time_us(),due=shutdown_deadline();
    return due && now>=due && current.pct>=0 && current.pct<=1 &&
           now-sampled<=SAMPLE_WINDOW_US;
}
#endif

/* PU7 PA6 counts pulses on PD27. SW3 goes directly to PU7 PA3. */
void hub_power_off(void)
{
#if HUB_POWER_PULSE_MS
    enum { PULSES=10, MAX_ROUNDS=3 };
    rt_enter_critical();
    bool ready=cutoff_due() && shutdown_rounds<MAX_ROUNDS;
    rt_exit_critical();
    if(!ready)return;
    rt_kprintf("[hw] low battery, PD27 x%d, %d ms per level\n",PULSES,HUB_POWER_PULSE_MS);
    rt_pin_write(PD27,PIN_LOW);
    rt_pin_mode(PD27,PIN_MODE_OUTPUT);
    int i=0;
    for(;i<PULSES;i++){
        /* Recheck after logging and count only an actual first edge.
         * Once started, only power or an actual recovery cancels the train. */
        rt_enter_critical();
        bool send=i?shutdown_deadline() && shutdown_rounds:cutoff_due();
        if(send){
            if(!i)shutdown_rounds++;
            rt_pin_write(PD27,PIN_HIGH);
        }
        rt_exit_critical();
        if(!send)break;
        rt_thread_mdelay(HUB_POWER_PULSE_MS);
        rt_pin_write(PD27,PIN_LOW);
        rt_thread_mdelay(HUB_POWER_PULSE_MS);
    }
    rt_pin_mode(PD27,PIN_MODE_INPUT);
    rt_enter_critical();
    if(i && shutdown_rounds)shutdown_at=aic_get_time_us()+10000000ULL;
    rt_exit_critical();
#endif
}

/* Keep serial output out of the frame loop. A new game or resume starts a
 * fresh window. Unsigned differences also cover the 32-bit timer wrap. */
static struct frame_stats {
    unsigned count,reused;
    uint32_t first,last,step,render,audio,copy,clean,pan;
    struct cart_profile gfx;
} stats;

bool hub_monitor_enabled(void){return logging;}

void hub_frame_sample(const struct hub_frame *f)
{
    rt_enter_critical();
    if(!f)memset(&stats,0,sizeof stats);
    else if(logging){
        if(!stats.count)stats.first=f->start;
        stats.count++;
        stats.last=f->start;
        stats.step+=f->render-f->start;
        stats.render+=f->audio-f->render;
        stats.audio+=f->copy-f->audio;
        stats.copy+=f->clean-f->copy-f->wait_us;
        stats.clean+=f->pan-f->clean;
        stats.pan+=f->end-f->pan+f->wait_us;
        stats.reused+=f->reused;
        stats.gfx.lookups+=f->gfx.lookups;
        stats.gfx.reads+=f->gfx.reads;
        stats.gfx.read_us+=f->gfx.read_us;
        if(f->gfx.samples){
            stats.gfx.samples++;
            stats.gfx.culled+=f->gfx.culled;
            stats.gfx.partial+=f->gfx.partial;
            stats.gfx.fill+=f->gfx.fill;
            stats.gfx.blit+=f->gfx.blit;
            stats.gfx.scale+=f->gfx.scale;
            stats.gfx.paged+=f->gfx.paged;
            stats.gfx.cache_us+=f->gfx.cache_us;
            stats.gfx.native+=f->gfx.native;
            stats.gfx.twice+=f->gfx.twice;
        }
    }
    rt_exit_critical();
}

static void log_frames(void)
{
    rt_enter_critical();
    struct frame_stats s=stats;
    memset(&stats,0,sizeof stats);
    rt_exit_critical();
    unsigned n=s.count,span=s.last-s.first;
    if(n<2 || !span)return;
    unsigned fps=(uint64_t)(n-1)*10000000/span;
    unsigned m=s.gfx.samples?s.gfx.samples:1;
    if(s.gfx.lookups)
        rt_kprintf("[hw] pages=%u reads=%u io_us=%u avg_us cache=%u native=%u twice=%u other=%u\n",
                   s.gfx.lookups,s.gfx.reads,s.gfx.read_us,s.gfx.cache_us/m,
                   s.gfx.native/m,s.gfx.twice/m,(s.gfx.paged-s.gfx.native-s.gfx.twice)/m);
    if(s.gfx.samples || s.reused){
        rt_kprintf("[hw] draw n=%u reused=%u probes=%u culled=%u partial=%u "
                   "avg_us fill=%u blit=%u scale=%u paged=%u\n",
                   n,s.reused,s.gfx.samples,s.gfx.culled,s.gfx.partial,
                   s.gfx.fill/m,s.gfx.blit/m,s.gfx.scale/m,s.gfx.paged/m);
    }
    rt_kprintf("[hw] fps=%u.%u avg_us step=%u render=%u audio=%u copy=%u clean=%u pan=%u\n",
               fps/10,fps%10,s.step/n,s.render/n,s.audio/n,s.copy/n,s.clean/n,s.pan/n);
}

/* Keep the 128-byte console line budget even at maximum uptime. */
static void log_build(void)
{
    rt_kprintf("[hw] build=" HUB_BUILD "\n");
}

static void log_power(void)
{
    static unsigned report;
    if(!report)log_build();
    report=(report+1)%15;
    rt_enter_critical();
    int mv=battery_mv,pct=battery_raw,ma=battery_ma,t=battery_temp;
    uint64_t at=meter_at;
    rt_exit_critical();
    char voltage[16]="NA",soc[12]="NA",display[12]="NA",current_ma[12]="NA",temp[12]="NA";
    if(mv>0 && aic_get_time_us()-at<=SAMPLE_WINDOW_US){
        int level=display_soc(pct);
        rt_snprintf(voltage,sizeof voltage,"%dmV",mv);
        if(level>=0){
            rt_snprintf(soc,sizeof soc,"%d%%",pct);
            rt_snprintf(display,sizeof display,"%d%%",level);
        }
        if(ma>=0)rt_snprintf(current_ma,sizeof current_ma,"%dmA",(int16_t)ma);
        /* Internal gauge sensor, in tenths of a kelvin. */
        if(t>0 && t<65535){
            int c=t-2731,abs_c=c<0?-c:c;
            rt_snprintf(temp,sizeof temp,"%s%d.%dC",c<0?"-":"",abs_c/10,abs_c%10);
        }
    }
    rt_kprintf("[hw] fw=" HUB_VERSION " up=%us clock=%d bat=%s soc=%s display=%s ibat=%s gauge_temp=%s chg=%d vbus1=%d\n",
        (unsigned)(aic_get_time_us()/1000000ULL),hub_clock_minute()>=0,voltage,soc,display,current_ma,temp,
        charging(),plugged());
}

volatile struct hub_display_stats hub_display;

static void log_status(bool ap,bool ready,int rssi)
{
    const char *wifi=ap?"ap":ready?"up":!hub_wifi_enabled()?"off":
                     rt_wlan_is_connected()?"dhcp":"down";
    rt_size_t total=0,used=0,peak=0;
    char signal[12]="NA",dsi[32]="";
    if(rssi<0 && rssi>=-110)rt_snprintf(signal,sizeof signal,"%ddBm",rssi);
#ifdef AIC_DISP_MIPI_DSI
    unsigned phy=reg_read((void *)(MIPI_DSI_BASE+DSI_PHY_STA));
    rt_snprintf(dsi,sizeof dsi," phy=0x%x lock=%d",phy,!!(phy&DSI_PHY_STA_PHY_LOCK));
#endif
    rt_memory_info(&total,&used,&peak);
    /* sd0 registration only. Do not touch the filesystem during USB export. */
    rt_kprintf("[hw] wifi=%s rssi=%s sd0=%d msc=%d heap_free=%uKiB min=%uKiB%s cloud=%d\n",
        wifi,signal,rt_device_find("sd0")!=NULL,hub_usb_active(),
        (unsigned)((total-used)/1024),(unsigned)((total-peak)/1024),dsi,!!HAS_CONSOLE);
}

/* UI thread only. Shutdown and diagnostics still read STAT immediately. */
#define CHARGE_STABLE_US 100000u

static bool charge_icon(uint64_t now)
{
    static uint64_t since;
    static bool candidate,visible;
    bool raw=charging();
    if(raw!=candidate){
        candidate=raw;
        since=now;
        hub_display.stat_edges++;
    }else if(raw!=visible && now-since>=CHARGE_STABLE_US){
        visible=raw;
        hub_display.icon_edges++;
    }
    return visible;
}

struct hub_meter hub_read_meter(void)
{
    rt_enter_critical();
    struct hub_meter result=current;
    uint64_t now=aic_get_time_us();
    result.pct=now-sampled<=SAMPLE_WINDOW_US?last_pct:-1;
    rt_exit_critical();
    result.charging=charge_icon(now);
    result.minute=hub_clock_minute();
    return result;
}

/* Keep blocking WLAN and console work out of the battery sampling period. */
static void battery(void *arg)
{
    rt_tick_t tick=rt_tick_get();
    for(;;){
        update_meter();
        rt_thread_delay_until(&tick,RT_TICK_PER_SECOND);
    }
}

static void monitor(void *arg)
{
    unsigned report=0;
    rt_tick_t tick=rt_tick_get();
    for(;;){
        bool ready=hub_connected();
        int rssi=ready?rt_wlan_get_rssi():0;
        bool ap=rt_wlan_ap_is_active();
        rt_enter_critical();
        current.signal=!ready?0:rssi>=0 || rssi < -110 ? 4 : rssi>=-57 ? 3 : rssi>=-73 ? 2 : 1;
        current.ap=ap;
        rt_exit_critical();
        if(logging && !report){
            log_power();
            log_status(ap,ready,rssi);
            rt_kprintf("[hw] lcd vsync=%u flips=%u stat_edges=%u icon_edges=%u\n",
                hub_display.vsync,hub_display.flips,hub_display.stat_edges,hub_display.icon_edges);
            log_frames();
            report=2;
        }
        if(report)report--;
        rt_thread_delay_until(&tick,RT_TICK_PER_SECOND);
    }
}

static void start_monitor(const char *name,void (*entry)(void *),unsigned stack,rt_uint8_t priority)
{
    rt_thread_t thread=rt_thread_create(name,entry,NULL,stack,priority,10);
    if(thread && rt_thread_startup(thread)==RT_EOK)return;
    if(thread)rt_thread_delete(thread);
    rt_kprintf("[hw] %s start failed\n",name);
}

void hub_monitor_start(void)
{
    bus=rt_i2c_bus_device_find("i2c1");
    /* STAT is active low. High alone does not mean fully charged. */
    rt_pin_mode(PD0,PIN_MODE_INPUT_PULLUP);
    rt_pin_mode(PA8,PIN_MODE_INPUT);
    power_pins_ready=true;
    start_monitor("battery",battery,2048,RT_MAIN_THREAD_PRIORITY-1);
    start_monitor("meters",monitor,4096,23);
}
