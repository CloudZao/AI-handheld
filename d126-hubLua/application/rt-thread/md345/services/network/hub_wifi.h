/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Keep existing status numbers in field logs. */
enum transfer_state { U_IDLE,U_CONNECT,U_READY,U_CONFIG=6,U_WIFI,U_ERROR,U_END,U_JOINED,U_SCANNED,U_SAVED,
    U_ASSOC,U_DHCP,U_RADIO_FAIL,U_SCAN_FAIL,U_DHCP_FAIL,U_SAVE_FAIL,U_AP_FAIL,U_FULL,U_NOT_NEAR,
    U_AUTH_FAIL,U_JOIN_TIMEOUT,U_LINK_LOST,U_KEY_SHORT,
    U_WAIT_RADIO,U_LEAVE,U_SCANNING,U_WAIT_LINK,U_SAVING,U_AP_START,U_AP_ADDRESS,U_DIRECT };
enum transfer_state hub_wifi_error(void);
static inline bool wifi_key_valid(size_t bytes)
{
    return !bytes || (bytes>=8 && bytes<=63);
}
static inline bool wifi_retryable(enum transfer_state s)
{
    return s==U_NOT_NEAR || s==U_WIFI || s==U_SCAN_FAIL || s==U_DHCP_FAIL ||
           s==U_RADIO_FAIL || s==U_AUTH_FAIL || s==U_JOIN_TIMEOUT || s==U_LINK_LOST;
}
static inline bool wifi_can_retry(enum transfer_state s)
{
    return wifi_retryable(s) || s==U_AP_FAIL || s==U_SAVE_FAIL || s==U_ERROR || s==U_END;
}
struct transfer {
    enum transfer_state state;
    char url[48],pin[8],hotspot[22],pass[16];
    unsigned attempt,ip_check,seconds;
    int code;
};
void transfer_stop(void);
bool transfer_snapshot(struct transfer *out);

enum net_mode { MODE_PROVISION, MODE_SCAN, MODE_JOIN, MODE_PROBE };
struct rt_wlan_info;
/* UI thread only. Uses the normal Wi-Fi worker; leaves the settings list intact. */
bool hub_wifi_probe(void (*report)(const struct rt_wlan_info *));
bool hub_station_mac(char mac[18]);
extern char networks[20][33];
extern unsigned network_count;
bool hub_station_ip(char ip[16]);
bool hub_connected(void);
bool hub_saved(void);
void hub_wifi_start(void);
bool hub_wifi_enabled(void);
bool hub_wifi_toggle(void);
unsigned hub_saved_count(void);
const char *hub_saved_name(unsigned index);
int hub_saved_index(const char *ssid);
bool hub_use_saved(const char *ssid);
bool hub_forget(unsigned index);
bool hub_current(const char *ssid);
bool hub_joined(const char *ssid,const char *key);
bool hub_network(enum net_mode mode);
