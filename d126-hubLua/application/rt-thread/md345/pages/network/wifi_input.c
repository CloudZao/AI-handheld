/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub_input.h"
#include "services/network/hub_wifi.h"
#include <string.h>

static enum hub_page off_return, password_return, join_return;
static bool off_edit;
static unsigned saved_item;
static struct transfer last;
static enum net_mode task;

static bool wifi_disabled(bool edit)
{
    if(hub_wifi_enabled())return false;
    off_return=hub.page;
    off_edit=edit;
    hub_page_set(HUB_WIFI_OFF);
    return true;
}
static void network(enum net_mode which)
{
    task=which;
    if(wifi_disabled(false))return;
    hub.net_wait=!hub_network(which);
    if(which==MODE_JOIN && hub.page!=HUB_NETWORK)join_return=hub.page;
    memset(&last,0,sizeof last);
    hub_page_set(HUB_NETWORK);
}

static void choose_wifi(const char *ssid,bool edit)
{
    if(wifi_disabled(edit))return;
    strcpy(hub.ssid,ssid);
    memset(hub.password,0,sizeof hub.password);
    if(!edit && hub_use_saved(ssid)){network(MODE_JOIN);return;}
    password_return=hub.page;
    hub.cursor=0;
    hub.show_key=false;
    hub_page_set(HUB_PASSWORD);
}

void hub_password_done(bool submit)
{
    if(submit)network(MODE_JOIN);
    else hub_page_set(password_return);
}

void hub_wifi_input(struct md_ui *ui,uint32_t k,bool *redraw)
{
    bool a=(k&MD_KEY_A)!=0,b=(k&MD_KEY_B)!=0;
    int d=hub_vertical_step(k);
    switch(hub.page){
    case HUB_SETTINGS:
        hub.item=hub_wrap(hub.item,d,4);
        if(b){hub_page_set(HUB_MENU);hub_filter(ui);}
        else if(a){
            hub.fav_error=false;
            if(!hub.item)hub.fav_error=!hub_wifi_toggle();
            else if(hub.item==3)hub_page_set(HUB_SAVED);
            else network(hub.item==1?MODE_SCAN:MODE_PROVISION);
        }
        break;
    case HUB_WIFI_OFF:
        if(b)hub_page_set(off_return);
        else if(a){
            if(!hub_wifi_enabled() && !hub_wifi_toggle()){hub.fav_error=true;break;}
            hub_page_set(off_return);
            if(off_return==HUB_SAVED)choose_wifi(hub_saved_name(hub.item),off_edit);
            else network(task);
        }
        break;
    case HUB_SAVED:
        hub.item=hub_wrap(hub.item,d,hub_saved_count());
        if(b){hub_page_set(HUB_SETTINGS);hub.item=3;}
        else if(hub_saved_count()){
            if(k&MD_KEY_X){
                saved_item=hub.item;
                strcpy(hub.ssid,hub_saved_name(hub.item));
                hub_page_set(HUB_FORGET);
            }else if(a || (k&MD_KEY_Y))choose_wifi(hub_saved_name(hub.item),!a);
        }
        break;
    case HUB_FORGET:
        if(b || a){
            bool ok=b || hub_forget(saved_item);
            hub_page_set(HUB_SAVED);
            hub.item=saved_item<hub_saved_count()?saved_item:0;
            hub.fav_error=!ok;
        }
        break;
    case HUB_NETWORK:{
        struct transfer cur;
        if(b){
            transfer_stop();
            if(task!=MODE_JOIN || join_return!=HUB_PASSWORD)
                memset(hub.password,0,sizeof hub.password);
            else hub.show_key=false;
            hub_page_set(task==MODE_JOIN?join_return:HUB_SETTINGS);
            *redraw=true;
            break;
        }
        if(hub.net_wait){
            if(hub_network(task)){hub.net_wait=false;*redraw=true;}
            break;
        }
        bool busy=transfer_snapshot(&cur);
        if(memcmp(&last,&cur,sizeof cur)){last=cur;*redraw=true;}
        if(!busy && cur.state==U_SCANNED){
            hub_page_set(HUB_SCAN);
            if(hub.item>=network_count)hub.item=0;
            *redraw=true;
        }else if(!busy && (cur.state==U_JOINED ||
                (task==MODE_JOIN && wifi_retryable(cur.state) && hub_connected() &&
                 hub_joined(hub.ssid,hub.password)))){
            memset(hub.password,0,sizeof hub.password);
            hub_page_set(HUB_SETTINGS);
            *redraw=true;
        }else if(!busy && a && wifi_can_retry(cur.state))network(task);
        break;
    }
    case HUB_SCAN:
        hub.item=hub_wrap(hub.item,d,network_count);
        if(b)hub_page_set(HUB_SETTINGS);
        else if(k&MD_KEY_X)network(MODE_SCAN);
        else if(a && network_count)choose_wifi(networks[hub.item],false);
        break;
    default: break;
    }
}
