/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub_input.h"
#include "services/account/hub_account.h"
#include "services/ai/hub_ai.h"
#include "services/clock/hub_clock.h"
#include "services/store/store.h"
#include "config/api_endpoints.h"
#include <string.h>

int hub_profile_level(void)
{
    if(!HAS_PROFILE || hub.page!=HUB_PROFILE)return 0;
    return hub.pane && !hub.item?2:1;
}

/* A cancelled request may still be closing its socket or card file. */
void hub_probe_update(bool online)
{
    hub.ota_shown[0]=0;
    ota_boot_cancel();
    if(ota_busy){
        hub.probe=online?PROBE_WEB:PROBE_SD;
        return;
    }
    hub.probe=PROBE_NONE;
    if(online)ota_query();
    else ota_local();
}

void hub_ota_input(uint32_t k,bool *redraw)
{
    bool a=(k&MD_KEY_A)!=0,b=(k&MD_KEY_B)!=0;
    if(hub.probe){
        if(b){hub.probe=PROBE_NONE;hub_page_set(hub.parent);}
        else if(!ota_busy){hub_probe_update(hub.probe==PROBE_WEB);*redraw=true;}
        return;
    }
    enum ota_state state=ota_state;
    if(state==OTA_CANCEL_ASK || (state==OTA_DOWNLOAD && b)){
        if(a || b)ota_download_key(a && !b);
        if(ota_state==OTA_CANCELLED)hub_page_set(hub.parent);
        return;
    }
    if(ota_busy && ota_reading(state))ota_watch(b);
    if(b && (!ota_busy || ota_state==OTA_CANCELLED || ota_state==OTA_TIMEOUT)){
        if(hub_update_prompt() && !ota_busy && state==OTA_AVAILABLE)ota_defer();
        hub_page_set(hub.parent);
        return;
    }
    if(a && !b && !ota_busy){
        if(state==OTA_AVAILABLE){
            /* A check can finish between the last frame and this press. */
            if(*hub.ota_shown && !strcmp(hub.ota_shown,ota_version))ota_start();
        }else if(state!=OTA_REBOOT && state!=OTA_PENDING && state!=OTA_DONE)
            hub_probe_update(ota_online);
    }
    /* Track the state AFTER launching work, even if a retry fails identically. */
    state=ota_state;
    unsigned pct=state==OTA_DOWNLOAD?store_percent:ota_percent;
    unsigned token=(unsigned)state*128+(ota_progressing(state) || state==OTA_DOWNLOAD?pct:0);
    if(state==OTA_QUERY && !hub_utc())token|=0x4000;
    if(ota_busy)token|=0x8000;
    if(hub_status_changed(token))*redraw=true;
}

void hub_profile_input(uint32_t k)
{
    bool a=(k&MD_KEY_A)!=0,b=(k&MD_KEY_B)!=0;
    int d=hub_vertical_step(k);
    if(hub.pane){
        if(b && hub_menu_focus()==MENU_AI){
            hub.pane=0;
            hub_page_set(HUB_AI);
            ai_start();
            ai_poll(&chat);
        }else if(b)hub.pane=0;
        else if(a && !hub.item)account_refresh();
        else if((a || (HAS_ONLINE_OTA && (k&MD_KEY_X))) && hub.item){
            hub.parent=HUB_PROFILE;
            hub_page_set(HUB_OTA);
            hub_probe_update(!a);
        }
    }else if(b)hub_page_set(HUB_MENU);
    else if(a)hub.pane=1;
    else if(HAS_PROFILE)hub.item=hub_wrap(hub.item,d,2);
}
