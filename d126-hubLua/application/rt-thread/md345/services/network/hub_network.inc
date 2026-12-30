#include "services/network/wifi_profiles.inc"
char networks[20][33];
unsigned network_count;
static bool matching;
static unsigned seen;
/* Read the STA cache without starting the radio or requiring a lease. */
bool hub_station_mac(char mac[18])
{
    struct netdev *dev=station_dev();
    uint8_t addr[6];
    if(!dev || dev->hwaddr_len!=sizeof addr)return false;
    memcpy(addr,dev->hwaddr,sizeof addr);
    if((addr[0]&1) || !memcmp(addr,(uint8_t[6]){0},sizeof addr))return false;
    snprintf(mac,18,"%02X:%02X:%02X:%02X:%02X:%02X",
             addr[0],addr[1],addr[2],addr[3],addr[4],addr[5]);
    return true;
}
bool hub_station_ip(char ip[16]){return wifi_on && station_ip(ip);}
bool hub_connected(void){char ip[16];return hub_station_ip(ip);}
static bool station_matches(const char *ssid)
{
    struct rt_wlan_info info;
    return rt_wlan_is_connected() && rt_wlan_get_info(&info)==RT_EOK &&
        info.ssid.len==strlen(ssid) && !memcmp(info.ssid.val,ssid,info.ssid.len);
}
bool hub_use_saved(const char *ssid)
{
    int i=hub_saved_index(ssid);
    if(i<0)return false;
    strcpy(hub.password,profiles[i].key);
    return true;
}
static int ap_ip(char ip[16])
{
    struct rt_wlan_device *dev=(struct rt_wlan_device *)rt_device_find(RT_WLAN_DEVICE_AP_NAME);
    if(!dev || !dev->netdev)return 0;
    ip_addr_t a=dev->netdev->ip_addr;
    return IP_IS_V4(&a) && !ip_addr_isany_val(a) &&
        ip4addr_ntoa_r(ip_2_ip4(&a),ip,16)!=NULL && !strcmp(ip,DHCPD_SERVER_IP);
}
/* A background scan must not overwrite the list shown while entering a password. */
static struct scan_hint {
    uint8_t bssid[6];
    int16_t channel,rssi;
} hints[sizeof networks/sizeof networks[0]],saved_hints[MAX_SAVED];
static rt_tick_t scanned_at;
static unsigned hint_count;

static struct scan_hint *manual_hint(const char *ssid)
{
    if((rt_tick_t)(rt_tick_get()-scanned_at)>=120u*RT_TICK_PER_SECOND)hint_count=0;
    for(unsigned i=0;i<hint_count;i++)
        if(hints[i].channel && !strcmp(networks[i],ssid))return &hints[i];
    return NULL;
}

/* As in diag345, collect reports before SCAN_DONE on the device callback. */
static void report_ssid(struct rt_wlan_device *dev,rt_wlan_dev_event_t event,
                        struct rt_wlan_buff *buf,void *arg)
{
    if(!buf || !buf->data || buf->len!=sizeof(struct rt_wlan_info))return;
    const struct rt_wlan_info *info=buf->data;
    unsigned n=info->ssid.len;
    if(!n || n>32 || memchr(info->ssid.val,0,n))return;
    char name[33]={0};
    memcpy(name,info->ssid.val,n);
    struct scan_hint *h;
    if(matching){
        int index=hub_saved_index(name);
        if(index<0)return;
        seen|=1u<<index;
        h=&saved_hints[index];
    }else{
        unsigned i=0;
        while(i<network_count && strcmp(networks[i],name))i++;
        if(i==network_count){
            if(i>=sizeof hints/sizeof hints[0])return;
            strcpy(networks[network_count++],name);
            hints[i].channel=0;
        }
        h=&hints[i];
    }
    if(info->channel<1 || info->channel>14 || (info->bssid[0]&1) ||
       !memcmp(info->bssid,(uint8_t[6]){0},sizeof h->bssid) ||
       (h->channel && info->rssi<=h->rssi))return;
    memcpy(h->bssid,info->bssid,sizeof h->bssid);
    h->channel=info->channel;
    h->rssi=info->rssi;
}
static bool scan_networks(bool saved_only)
{
    struct rt_wlan_device *dev=(struct rt_wlan_device *)rt_device_find(RT_WLAN_DEVICE_STA_NAME);
    matching=saved_only;
    seen=0;
    if(matching)memset(saved_hints,0,sizeof saved_hints);
    else network_count=hint_count=0;
    if(!dev || rt_wlan_dev_register_event_handler(dev,RT_WLAN_DEV_EVT_SCAN_REPORT,report_ssid,NULL))return false;
    int rc=rt_wlan_scan_with_info(RT_NULL);
    rt_wlan_dev_unregister_event_handler(dev,RT_WLAN_DEV_EVT_SCAN_REPORT,report_ssid);
    if(!matching && rc==RT_EOK){
        scanned_at=rt_tick_get();
        hint_count=network_count;
    }
    return rc==RT_EOK;
}
