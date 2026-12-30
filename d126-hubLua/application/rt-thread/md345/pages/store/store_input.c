/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub_input.h"
#include "services/ai/hub_ai.h"
#include "services/clock/hub_clock.h"
#include "drivers/power/hub_monitor.h"
#include "services/network/hub_wifi.h"
#include "services/store/store_index.h"
#include <stdio.h>
#include <string.h>
#include <aic_core.h>
#include <aic_time.h>

/* Keep the library selection separate from the catalog query and launch. */
static char store_selection[96];

void hub_store_enter(unsigned game)
{
    shop.just_installed[0]=0;
    const char *path=library_path(game);
    snprintf(store_selection,sizeof store_selection,"%s",path?path:"");
    hub_store_return();
}

void hub_store_edit_poll(bool *redraw)
{
    static unsigned last_catalog_tick;
    if(last_catalog_tick!=store_tick){
        last_catalog_tick=store_tick;
        if(hub.page==HUB_STORE_SEARCH)hub.matches=store_matches(hub.edit);
        *redraw=true;
    }
}

/* Only offsets survive between draws. A catalogue refresh can free every string. */
static void intro_move(const char *s,int direction)
{
    enum { STRIDE=64, MARKS=128 };
    static unsigned offsets[MARKS];
    if(direction>0){
        const char *start=s+hub.intro_offset;
        const char *next=start+hub_intro_take(start,NULL,0),*p=next;
        for(unsigned i=1;i<STORE_INTRO_ROWS && *p;i++)p+=hub_intro_take(p,NULL,0);
        if(!*p)return;
        hub.intro_offset=next-s;
        unsigned line=++hub.intro_line;
        if(line%STRIDE==0 && line/STRIDE<MARKS)offsets[line/STRIDE]=hub.intro_offset;
    }else if(hub.intro_line){
        unsigned line=--hub.intro_line,mark=line/STRIDE;
        if(mark>=MARKS)mark=MARKS-1;
        unsigned off=offsets[mark];
        for(unsigned i=mark*STRIDE;i<line;i++)off+=hub_intro_take(s+off,NULL,0);
        hub.intro_offset=off;
    }
}

static char resume_id[40],launch_path[96];
static uint64_t title_since;
static void store_reset_text(void)
{
    hub.intro_line=hub.intro_offset=hub.title_shift=0;
    title_since=0;
}

static void store_marquee(const char *title,bool *redraw)
{
    int travel=text_width(title)-STORE_LIST_W+(int)hub_store_inset(store.count);
    if(travel<=0)return;
    /* One second at the beginning, 40 pixels/s, then hold the last letters. */
    uint64_t now=aic_get_time_us();
    if(!title_since)title_since=now;
    unsigned step=((now-title_since)/50000)%(20+(travel+1)/2+25);
    unsigned shift=step<20?0:(step-20)*2;
    if(shift>(unsigned)travel)shift=travel;
    if(shift!=hub.title_shift){
        hub.title_shift=shift;
        *redraw=true;
    }
}

static void store_look(void)
{
    if(store_state!=STORE_READY || !store.count)return;
    if(hub.item>=store.count)hub.item=0;
    store_fetch_cover(hub.item);
}
static uint64_t notice_until;
static void store_notice(bool *redraw)
{
    if(store_dl==DL_IDLE || store_dl==DL_WORK){notice_until=0;return;}
    uint64_t now=aic_get_time_us();
    if(!notice_until)notice_until=now+2000000;
    else if(now>=notice_until){
        store_dl=DL_IDLE;
        notice_until=0;
        *redraw=true;
    }
}

bool hub_store_refreshable(void)
{
    return store_state==STORE_OFFLINE || store_state==STORE_ERROR || store_state==STORE_LIMIT ||
           (store_state==STORE_CLOCK && hub_clock_error()!=CLOCK_OK) ||
           (store_state==STORE_READY && !store.total && !store.count && !store_reading());
}

/* Incomplete games may already occupy a directory without being listed. */
static bool confirm_replacement(unsigned index)
{
    if(index>=store.count || !store_path(store_at(index)->file,hub.replace_path,sizeof hub.replace_path))
        return false;
    const char *name=store_local_name(index);
    if(!name && !hub_exists(hub.replace_path))return false;
    snprintf(hub.replace_title,sizeof hub.replace_title,"%s",name?name:"");
    return true;
}

static void store_pick(int delta)
{
    unsigned last=store.count-1;
    if(store.more && ((delta>0 && hub.item==last) || (delta<0 && !hub.item)))return;
    unsigned item;
    if(delta>1)item=last-hub.item>=MENU_ROWS?hub.item+MENU_ROWS:last;
    else if(delta< -1)item=hub.item>=MENU_ROWS?hub.item-MENU_ROWS:0;
    else item=hub_wrap(hub.item,delta,store.count);
    if(item==hub.item)return;
    store_dl=DL_IDLE;
    notice_until=0;
    hub.item=item;
    store_reset_text();
    store_look();
}

static void apply_shop(void)
{
    resume_id[0]=0;
    hub_page_set(HUB_STORE);
    hub.pane=hub.item=0;
    store_reset_text();
    store_reorder();
}

void hub_store_submit_search(void)
{
    strcpy(shop.query,hub.edit);
    apply_shop();
}

static void open_shop_filter(void)
{
    hub.shop_genre=0;
    for(unsigned i=0;i<store_genres(&store);i++)
        if(!strcmp(shop.genre,store_genre(&store,i)))hub.shop_genre=i+1;
    hub.shop_installed=shop.installed;
    hub.shop_popular=shop.popular;
    hub_page_set(HUB_STORE_FILTER);
}

static void filter_input(uint32_t k)
{
    if(k&MD_KEY_B){hub_page_set(HUB_STORE);return;}
    if(k&MD_KEY_A){
        if(hub.item==3){
            shop.genre[0]=0;
            shop.installed=0;
            shop.popular=false;
        }else{
            const char *name=hub.shop_genre?store_genre(&store,hub.shop_genre-1):"";
            snprintf(shop.genre,sizeof shop.genre,"%s",name);
            shop.installed=hub.shop_installed;
            shop.popular=hub.shop_popular;
        }
        apply_shop();
        return;
    }
    int change=hub_horizontal_step(k);
    if(k&MD_VERTICAL)hub.item=hub_wrap(hub.item,hub_vertical_step(k),4);
    else if(change){
        if(hub.item==0)hub.shop_genre=hub_wrap(hub.shop_genre,change,1+store_genres(&store));
        else if(hub.item==1)hub.shop_installed=hub_wrap(hub.shop_installed,change,3);
        else if(hub.item==2)hub.shop_popular=!hub.shop_popular;
    }
}

void hub_store_return(void)
{
    launch_path[0]=0;
    hub_page_set(HUB_STORE);
    hub.pane=hub.item=0;
    notice_until=0;
    store_reset_text();
    store_refresh();
}

bool hub_store_take_launch(unsigned *game)
{
    if(hub.page!=HUB_STORE_START || !*launch_path || store_busy() || store_scanning() || ai_busy())return false;
    unsigned index=library_find(launch_path);
    if(index>=library_count() || !library_ready()){
        hub_store_return();
        store_dl=DL_CARD;
        return false;
    }
    *game=index;
    launch_path[0]=0;
    hub_page_set(HUB_GAME);
    return true;
}

/* Retain the work ID, never a pointer into a freed catalog or a stale row
 * number. A user navigation command overrides a pending restoration. */
static void remember_shop(void)
{
    const struct store_entry *g=store_at(hub.item);
    if(g)strcpy(resume_id,g->id);
}

void hub_store_input(struct md_ui *ui,uint32_t k,bool *redraw)
{
    if(hub.page==HUB_STORE_FILTER){filter_input(k);return;}
    if(hub.page==HUB_STORE_START){
        if(k&MD_KEY_B)hub_store_return();
        return;
    }
    static unsigned seen;
    if(seen!=store_tick){seen=store_tick;*redraw=true;}
    bool a=(k&MD_KEY_A)!=0,b=(k&MD_KEY_B)!=0;
    switch(hub.page){
    case HUB_STORE:{
        if(store_scanning())break;
        if(store_state==STORE_READY && *resume_id){
            if(k)resume_id[0]=0;
            else if(*redraw || !store_reading()){
                for(unsigned i=0;i<store.count;i++){
                    if(strcmp(store_at(i)->id,resume_id))continue;
                    store.focus=i+1;
                    resume_id[0]=0;
                    break;
                }
                if(!store.more)resume_id[0]=0;
            }
        }
        if(store_state!=STORE_READY || !store.count)store_reset_text();
        else if(store.focus){
            hub.item=store.focus<=store.count?store.focus-1:0;
            store.focus=0;
            hub.pane=0;
            store_reset_text();
            *redraw=true;
            k&=MD_KEY_B;
            a=false;
        }
        store_notice(redraw);
        if((store_state==STORE_OFFLINE && hub_connected()) ||
           (store_state==STORE_CLOCK && (hub_utc() || !hub_connected())))store_refresh();
        if(store_dl==DL_WORK){
            if(b)hub_page_set(HUB_STORE_CANCEL);
            break;
        }
        /* The worker publishes rescan before it clears DL_WORK. Recheck
         * after observing completion, before using the old library index. */
        if(store_scanning() || (store_updating() && !b))break;
        if(store_state==STORE_READY && store.count){
            if(hub.item>=store.count)hub.item=0;
            if((k&MD_SCROLL) && !(k&(MD_VERTICAL|MD_HORIZONTAL))){
                /* Reading with the right stick never moves the list selection. */
                int delta=hub_scroll_step(k);
                if(delta)intro_move(store_intro(store_at(hub.item)),delta);
            }else if(!hub.pane){
                if(k&MD_KEY_UP)store_pick(-1);
                else if(k&MD_KEY_DOWN)store_pick(1);
                else if(k&MD_KEY_L1)store_pick(-MENU_ROWS);
                else if(k&MD_KEY_R1)store_pick(MENU_ROWS);
                else if(k&MD_KEY_RIGHT)hub.pane=1;
            }else if(k&MD_KEY_LEFT)hub.pane=0;
            else if(hub_vertical_step(k))
                intro_move(store_intro(store_at(hub.item)),hub_vertical_step(k));
            store_marquee(store_at(hub.item)->title,redraw);
        }
        if(b){
            if(hub.pane)hub.pane=0;
            else if(store_state==STORE_READY && !store_updating() && store_filtered()){
                memset(&shop,0,sizeof shop);
                apply_shop();
            }else{
                if(store_state==STORE_READY && !store_updating())remember_shop();
                store_leave();
                if(*store_selection)ui->game=library_find(store_selection);
                hub_filter(ui);
                store_dl=DL_IDLE;
                notice_until=0;
                hub_page_set(HUB_MENU);
            }
        }else if((k&MD_KEY_X) && store_state==STORE_READY && store.notice!=LIST_COMPLETE){
            store_retry();
        }else if(store_state==STORE_READY && (k&MD_KEY_Y)){
            strcpy(hub.edit,shop.query);
            hub.matches=store_matches(hub.edit);
            hub.cursor=0;
            hub_page_set(HUB_STORE_SEARCH);
        }else if(store_state==STORE_READY && (k&MD_KEY_R2)){
            open_shop_filter();
        }else if((a || (k&MD_KEY_X)) && store_state==STORE_READY && store.count){
            if(!library_scanned() && !hub_shutdown_seconds(false))library_scan(NULL);
            const struct store_entry *g=store_at(hub.item);
            const char *local=store_local_name(hub.item);
            bool same=store_same_game(g,local);
            if(a && same && store_path(g->file,launch_path,sizeof launch_path)){
                remember_shop();
                hub_page_set(HUB_STORE_START);
                store_leave();
            }else if(a || same){
                if(confirm_replacement(hub.item))hub_page_set(HUB_STORE_ASK);
                else store_install(hub.item,false);
            }
        }else if(a && hub_store_refreshable()){
            if(store_state==STORE_CLOCK)hub_clock_retry();
            else store_refresh();
        }else if(!k)store_look();
        break;
    }
    case HUB_STORE_ASK:
        if(a || b){
            hub_page_set(HUB_STORE);
            if(a && !b)store_install(hub.item,true);
        }
        break;
    case HUB_STORE_CANCEL:
        if(store_dl!=DL_WORK || a || b){
            if(a && !b && store_dl==DL_WORK)store_cancel();
            *redraw=true;
            hub_page_set(HUB_STORE);
        }
        break;
    default: break;
    }
}
