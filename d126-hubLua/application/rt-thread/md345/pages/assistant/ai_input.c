/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub_input.h"
#include "services/ai/hub_ai.h"
#include "services/account/hub_account.h"
#include "config/api_endpoints.h"

static unsigned line_count(const char *s,int width)
{
    unsigned n=0;
    while(*s){
        int step=hub_take(s,NULL,0,width);
        s+=step?step:1;
        n++;
    }
    return n;
}
unsigned ai_pages(void){return (line_count(chat.answer,AI_WIDTH)+AI_ROWS-1)/AI_ROWS;}

void hub_ai_input(uint32_t k,bool *redraw)
{
    bool a=(k&MD_KEY_A)!=0,b=(k&MD_KEY_B)!=0;
    int d=hub_vertical_step(k);
    if(!d)d=hub_scroll_step(k);
    /* B must still mean stop if the final frame arrived during this key press. */
    bool active=ai_replying(chat.state) || chat.state==AI_RECORD;
    if(ai_poll(&chat)){
        if(hub.ai_line>=ai_pages())hub.ai_line=0;
        *redraw=true;
    }
    bool replying=ai_replying(chat.state);
    if(b){
        if(!ai_interrupt() && !active && !replying && chat.state!=AI_RECORD){
            ai_stop();
            hub_page_set(HUB_MENU);
        }
    }else if(chat.state==AI_IDLE){
        /* The previous session may have closed during the menu's first poll. */
        ai_start();
    }else if(chat.state==AI_BIND && a){
        if(!HAS_PROFILE)return;
        ai_stop();
        hub_page_set(HUB_PROFILE);
        hub.item=0;
        hub.pane=1;
        account_refresh();
    }else if(ai_can_ask(chat.state) && (k&MD_KEY_X)){
        ai_interrupt();
        hub.cursor=0;
        hub_page_set(HUB_AI_EDIT);
    }else if(a && ai_can_ask(chat.state)){
        if(ai_ask(NULL))hub.ai_line=0;
    }else if(a && !ai_busy())ai_start();
    else if(d){
        unsigned pages=ai_pages();
        if(d<0 && hub.ai_line)hub.ai_line--;
        if(d>0 && hub.ai_line+1<pages)hub.ai_line++;
    }
}
