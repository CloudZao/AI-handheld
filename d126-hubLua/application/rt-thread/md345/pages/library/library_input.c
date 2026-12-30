/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub_input.h"
#include "pages/library/library_state.h"
#include "services/ai/hub_ai.h"
#include <string.h>

static void finish_remove(struct md_ui *ui)
{
    bool ok=library_scan(NULL);
    unsigned count=library_count();
    if(ui->game>=count)ui->game=count?count-1:0;
    hub_filter(ui);
    hub_page_set(ok && hub.parent==HUB_MENU?HUB_MENU:HUB_GAME);
}

static void remove_game(struct md_ui *ui)
{
    const char *path = library_path(ui->game);
    if (!path) {
        hub.fav_error = true;
        return;
    }
    /* Keep the old index until cleanup completes. */
    if (hub.page != HUB_CLEANUP && !library_remove(ui->game,&hub.remove_extra)) {
        hub.fav_error = true;
        return;
    }
    if(hub_forget_favorite(ui->game))finish_remove(ui);
    else hub_page_set(HUB_CLEANUP);
}

void hub_remove_input(struct md_ui *ui,uint32_t k)
{
    bool a=(k&MD_KEY_A)!=0,b=(k&MD_KEY_B)!=0;
    switch(hub.page){
    case HUB_REMOVE:
        if(b && hub.fav_error)finish_remove(ui);
        else if(b)hub_page_set(hub.parent==HUB_MENU?HUB_MENU:HUB_GAME);
        else if(a)remove_game(ui);
        break;
    case HUB_CLEANUP:
        if (b) finish_remove(ui);
        else if (a) remove_game(ui);
        break;
    default: break;
    }
}

bool hub_library_input(struct md_ui *ui,uint32_t k,bool *redraw)
{
    bool a=(k&MD_KEY_A)!=0,b=(k&MD_KEY_B)!=0;
    static bool closing;
    if(closing!=ai_busy()){
        closing=!closing;
        *redraw=true;
    }
    if (!k) return false;
    *redraw=true;
    hub.fav_error=false;
    if (k&MD_KEY_Y) {
        strcpy(hub.edit,hub.query);
        hub_count_matches();
        hub.cursor=0;
        hub_page_set(HUB_SEARCH);
    } else if (b && *hub.query) {
        hub.query[0]=0;
        hub_filter(ui);
    } else if ((k&MD_KEY_SELECT) || (b && hub.local_games && hub.tab==ALL_GAMES)) {
        hub_page_set(HUB_MENU);
    } else if ((b && hub.tab!=ALL_GAMES) || (k&(MD_KEY_L1|MD_KEY_R1))) {
        int tab=hub_axis_step(k,MD_KEY_L1,MD_KEY_R1);
        if(!b && !tab)return true;
        hub.query[0]=0;
        hub.tab=b?ALL_GAMES:hub_wrap(hub.tab,tab,FILTER_COUNT);
        hub_filter(ui);
        ui->game=hub_game_at(0);
    } else if (a && hub.local_games && !library_count()) {
        hub.quick_scan=false;
        hub_page_set(HUB_TRANSFER);
    } else if (a && !hub.count && (!library_scanned() || !library_count())) {
        hub.quick_scan=true;
        hub.usb_result=SCAN_ONLY;
        hub_page_set(HUB_IMPORT);
    } else if (!hub.count) return true;
    else if (k&(MD_HORIZONTAL|MD_KEY_L2|MD_KEY_R2)) {
        int jump=hub_axis_step(k,MD_KEY_L2,MD_KEY_R2);
        unsigned pos=0;
        while(pos<hub.count && hub_game_at(pos)!=ui->game)pos++;
        if(pos>=hub.count)pos=0;
        if(jump<0)pos=pos>=COVER_SLOTS?pos-COVER_SLOTS:0;
        else if(jump>0)pos=hub.count-pos>COVER_SLOTS?pos+COVER_SLOTS:hub.count-1;
        else pos=hub_wrap(pos,hub_horizontal_step(k),hub.count);
        ui->game=hub_game_at(pos);
    } else if (k&MD_KEY_X) {
        hub_toggle_favorite(ui->game);
        if (hub.tab==FAVORITE_GAMES) hub_filter(ui);
    } else if (a && !closing) return false;
    return true;
}
