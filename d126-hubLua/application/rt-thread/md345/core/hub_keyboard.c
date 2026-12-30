/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub_input.h"
#include "services/ai/hub_ai.h"
#include "services/store/store.h"
#include <string.h>

const char keyboard[]="1234567890abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
                      "-_@.!#$%&*+=?/:;()[]{}<>^~|\\,\"'\x60 ";

static void move_cursor(uint32_t k,int d)
{
    unsigned count=sizeof keyboard-1;
    if(k&(MD_KEY_UP|MD_KEY_DOWN)){
        /* Wrap within this column, even when the last row is short. */
        unsigned col=hub.cursor%HUB_KEY_COLS,rows=1+(count-1-col)/HUB_KEY_COLS;
        unsigned row=hub_wrap(hub.cursor/HUB_KEY_COLS,k&MD_KEY_UP?-1:1,rows);
        hub.cursor=row*HUB_KEY_COLS+col;
    }else hub.cursor=hub_wrap(hub.cursor,d,count);
}

void hub_keyboard_input(struct md_ui *ui,uint32_t k)
{
    bool a=(k&MD_KEY_A)!=0,b=(k&MD_KEY_B)!=0;
    int d=hub_vertical_step(k);
    if(!d)d=hub_horizontal_step(k);
    bool shop_search=hub.page==HUB_STORE_SEARCH;
    bool search=shop_search || hub.page==HUB_SEARCH,ai=hub.page==HUB_AI_EDIT;
    char *text=ai?ai_edit:search?hub.edit:hub.password;
    size_t cap=ai?sizeof ai_edit:search?sizeof hub.edit:sizeof hub.password;
    size_t n=strlen(text);
    if(b){
        memset(text,0,cap);
        if(!ai && !search)hub_password_done(false);
        else hub_page_set(ai?HUB_AI:shop_search?HUB_STORE:HUB_GAME);
    }else if(k&MD_KEY_START){
        if(ai){
            if(ai_ask(text)){
                hub.ai_line=0;
                hub_page_set(HUB_AI);
            }else if(!ai_busy()){
                hub_page_set(HUB_AI);
                ai_start();
            }
        }else if(shop_search){
            hub_store_submit_search();
        }else if(search){
            strcpy(hub.query,text);
            hub.tab=ALL_GAMES;
            hub_page_set(HUB_GAME);
            hub_filter(ui);
            ui->game=hub_game_at(0);
        }else hub_password_done(true);
    }else if(k&MD_KEY_Y){
        if(ai || search)text[0]=0;
        else hub.show_key=!hub.show_key;
    }else if(k&MD_KEY_X){if(n)text[n-1]=0;}
    else if(a && n+1<cap){text[n]=keyboard[hub.cursor];text[n+1]=0;}
    else if(d)move_cursor(k,d);
    if(search && (k&(MD_KEY_A|MD_KEY_X|MD_KEY_Y))){
        if(shop_search)hub.matches=store_matches(text);
        else hub_count_matches();
    }
}
