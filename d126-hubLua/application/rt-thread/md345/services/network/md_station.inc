/* Adapted from diag345/diag_link.c (Apache-2.0). */
/* The two devices keep their mode, but only one owns the lwIP interface.
 * Setting the same mode again transfers the protocol back to that device. */
static bool radio_mode(rt_wlan_mode_t mode)
{
    const char *name = mode == RT_WLAN_AP ? RT_WLAN_DEVICE_AP_NAME : RT_WLAN_DEVICE_STA_NAME;
    struct rt_wlan_device *dev = (struct rt_wlan_device *)rt_device_find(name);
    if (!dev)
        return false;
    if (dev->mode == mode && dev->prot && dev->netdev)
        return true;

    int rc = rt_wlan_set_mode(name, mode);
    if (rc != RT_EOK || dev->mode != mode || !dev->prot || !dev->netdev) {
        rt_kprintf("[wifi] %s attach failed rc=%d\n", name, rc);
        return false;
    }
    rt_kprintf("[wifi] %s attached\n", name);
    return true;
}

static int radio_start(void)
{
    struct rt_mmcsd_host *host = aic_sdmc_get_rthost(AIC_WIFI_SDMC_ID);
    const struct rt_sdio_device_id *driver = aic_wifi_target_id();
    rt_device_t mgr = rt_device_find("sdio_mgr");
    struct rt_sdio_mgr_wait_params wait = {
        .wait_events = SDIO_EVENT_SDIO_DEVICE_READY,
        .wait_mode = WAIT_MODE_ANY,
        .timeout_ticks = 2 * RT_TICK_PER_SECOND,
    };
    if (!host || !driver || !mgr || rt_device_open(mgr, RT_DEVICE_OFLAG_RDWR) != RT_EOK)
        return LINK_ERROR;
    int rc = rt_device_control(mgr, SDIO_MGR_CMD_WAIT_READY, &wait);
    rt_device_close(mgr);
    if (rc != RT_EOK)
        return LINK_ABSENT;

    /* wlan0 is registered even without a physical radio. Check SDIO first. */
    if (rt_mutex_take(&host->bus_lock, RT_TICK_PER_SECOND) != RT_EOK)
        return LINK_ERROR;
    const struct rt_mmcsd_card *card = host->card;
    int match = 0;
    if (card && (card->card_type == CARD_TYPE_SDIO || card->card_type == CARD_TYPE_SDIO_COMBO) &&
        card->cis.manufacturer == driver->manufacturer) {
        for (unsigned i = 1; i <= card->sdio_function_num; ++i) {
            const struct rt_sdio_function *f = card->sdio_function[i];
            if (f && f->product == driver->product)
                match = 1;
        }
    }
    mmcsd_host_unlock(host);
    if (!match)
        return LINK_ERROR;

#ifdef RT_WLAN_AUTO_CONNECT_ENABLE
    rt_wlan_config_autoreconnect(RT_FALSE);
#endif
    return radio_mode(RT_WLAN_STATION) ? LINK_OK : LINK_ERROR;
}

#include <lwip/netifapi.h>
#include <lwip/dhcp.h>
#include <lwip/prot/dhcp.h>

static struct netdev *station_dev(void)
{
    struct rt_wlan_device *dev=(struct rt_wlan_device *)rt_device_find(RT_WLAN_DEVICE_STA_NAME);
    return dev ? dev->netdev : RT_NULL;
}

static bool station_down(void)
{
    struct netdev *d=station_dev();
    return !d || (!netdev_is_link_up(d) && ip_addr_isany_val(d->ip_addr));
}

/* Executed by tcpip_thread. Do not discard a lease that just arrived. */
static err_t retry_dhcp(struct netif *n)
{
    if(!netif_is_up(n) || !netif_is_link_up(n) ||
       !ip4_addr_isany_val(*netif_ip4_addr(n)))return ERR_IF;
    struct dhcp *client=netif_dhcp_data(n);
    if(!client || client->state==DHCP_STATE_OFF || client->state==DHCP_STATE_INIT)
        return dhcp_start(n);
    /* Shorten early waits on a lossy link. Keep lwIP's transaction ID,
     * ARP checks and lease renewal timers intact. */
    if(client->state==DHCP_STATE_SELECTING || client->state==DHCP_STATE_REQUESTING){
        unsigned ms=client->tries<=2?1000:2000;
        unsigned ticks=(ms+DHCP_FINE_TIMER_MSECS-1)/DHCP_FINE_TIMER_MSECS;
        if(client->request_timeout>ticks)client->request_timeout=ticks;
    }
    return ERR_INPROGRESS;
}

static void station_check(bool retry)
{
    struct netdev *d=station_dev();
    if(!d){rt_kprintf("[wifi] STA netdev missing\n");return;}
    int link=!!netdev_is_link_up(d),address=!ip_addr_isany_val(d->ip_addr);
    if(!retry || !link)
        rt_kprintf("[wifi] STA link=%d ipv4=%d ready=%d\n",link,address,rt_wlan_is_ready());
    if(retry && link && !address && d->user_data && rt_wlan_is_connected()){
        int rc=netifapi_netif_common((struct netif *)d->user_data,NULL,retry_dhcp);
        if(rc!=ERR_INPROGRESS)rt_kprintf("[wifi] DHCP restart rc=%d\n",rc);
    }
}

static void station_ready(rt_tick_t start)
{
    struct netdev *d=station_dev();
    rt_kprintf("[wifi] ready dhcp_ms=%u gateway=%d dns=%d\n",
               HUB_ELAPSED_MS(start),
               d && !ip_addr_isany_val(d->gw),d && !ip_addr_isany_val(d->dns_servers[0]));
}

/* Read the station's own interface. netdev_default may point at loopback. */
static int station_ip(char ip[16])
{
    struct netdev *d=station_dev();
    /* RT_WLAN_EVT_READY is posted by a separate one-shot timer. */
    if (!rt_wlan_is_connected() || !d || !netdev_is_up(d) || !netdev_is_link_up(d))
        return 0;
    ip_addr_t a = d->ip_addr;
    return IP_IS_V4(&a) && !ip_addr_isany_val(a) &&
           ip4addr_ntoa_r(ip_2_ip4(&a), ip, 16) != RT_NULL;
}

