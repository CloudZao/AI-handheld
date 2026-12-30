/* SPDX-License-Identifier: GPL-3.0-or-later */
static const struct label *clock_failure(void)
{
    switch(hub_clock_error()){
    case CLOCK_DNS:return &t_hub_clock_dns;
    case CLOCK_SEND:return &t_hub_clock_send;
    case CLOCK_TIMEOUT:return &t_hub_clock_timeout;
    case CLOCK_INVALID:return &t_hub_clock_invalid;
    case CLOCK_START:return &t_hub_clock_start;
    default:return NULL;
    }
}

static const struct label *wifi_message(enum transfer_state state)
{
    switch(state){
    case U_CONNECT:return &t_hub_radio_setup;
    case U_WAIT_RADIO:return &t_hub_netwait;
    case U_LEAVE:return &t_hub_leaving;
    case U_SCANNING:return &t_hub_scanning;
    case U_DIRECT:return &t_hub_direct;
    case U_ASSOC:return *hub.password?&t_hub_auth:&t_hub_assoc;
    case U_WAIT_LINK:return &t_hub_link_wait;
    case U_DHCP:return &t_hub_dhcp;
    case U_SAVING:return &t_hub_saving;
    case U_JOINED:return &t_hub_connected;
    case U_AP_START:return &t_hub_ap_start;
    case U_AP_ADDRESS:return &t_hub_ap_addr;
    case U_WIFI:return &t_hub_netbad;
    case U_RADIO_FAIL:return &t_hub_radio_fail;
    case U_SCAN_FAIL:return &t_hub_scan_fail;
    case U_DHCP_FAIL:return &t_hub_dhcp_fail;
    case U_CONFIG:return &t_hub_profile_fail;
    case U_SAVE_FAIL:return &t_hub_save_fail;
    case U_AP_FAIL:return &t_hub_ap_fail;
    case U_FULL:return &t_hub_full;
    case U_NOT_NEAR:return &t_hub_not_near;
    case U_AUTH_FAIL:return &t_hub_auth_fail;
    case U_JOIN_TIMEOUT:return &t_hub_join_timeout;
    case U_LINK_LOST:return &t_hub_link_lost;
    case U_KEY_SHORT:return &t_hub_short_key;
    case U_END:return &t_hub_timeup;
    default:return &t_hub_neterror;
    }
}

static void status_value(const struct label *name,const char *line,int y)
{
    int x=320-(label_width(name)+16+text_width(line))/2;
    label(name,x,y,DIM);
    ui_text(x+label_width(name)+16,y,line,DIM);
}

static void attempts_view(unsigned attempt,int code)
{
    char line[48];
    if(!attempt)return;
    snprintf(line,sizeof line,code?tr("%u / %u  错误码 %d","%u / %u  Error %d"):"%u / %u",attempt,HUB_RETRY_ATTEMPTS,code);
    status_value(&t_hub_attempt,line,277);
}
