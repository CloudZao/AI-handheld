/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/hub_input.h"
#include "pages/diagnostics/hub_diag.h"
#include "services/ai/hub_ai.h"
#include "drivers/power/hub_monitor.h"
#include "config/api_endpoints.h"

/* The cursor and the scroll bar use contiguous rows. All actions, labels and
 * held-key guards must resolve the same row, even when AI is disabled. */
unsigned hub_menu_rows(void)
{
    return (hub.count ? MENU_REMOVE+1 : MENU_DIAG+1) - !HAS_AI;
}

enum hub_menu hub_menu_action(unsigned row)
{
    return (enum hub_menu)(row+(!HAS_AI && row>=MENU_AI));
}

void hub_menu_input(struct md_ui *ui,uint32_t k)
{
    bool a=(k&MD_KEY_A)!=0,b=(k&MD_KEY_B)!=0;
    int d=hub_vertical_step(k);
    switch(hub.page){
    case HUB_MENU:
        hub.item=hub_wrap(hub.item,d,hub_menu_rows());
        if(b){hub_page_set(HUB_GAME);hub_filter(ui);}
        else if(a){
            switch(hub_menu_action(hub.item)){
            case MENU_AI:
                hub_page_set(HUB_AI);
                hub.ai_line=0;
                ai_start();
                ai_poll(&chat);
                break;
            case MENU_PROFILE:hub_page_set(HUB_PROFILE);hub.pane=0;break;
            case MENU_TRANSFER:hub.quick_scan=false;hub_page_set(HUB_TRANSFER);break;
            case MENU_NETWORK:hub_page_set(HUB_SETTINGS);break;
            case MENU_STORE:{
                if(!HAS_STORE){
                    /* Reuse the library, including search, favorites and launch.
                     * An empty filter is not an empty TF card. */
                    hub.query[0]=0;
                    hub.tab=ALL_GAMES;
                    hub.local_games=true;
                    hub_filter(ui);
                    hub_page_set(HUB_GAME);
                    break;
                }
                hub_store_enter(ui->game);
                break;
            }
            case MENU_LANGUAGE:
                hub_page_set(HUB_LANGUAGE);
                hub.item=hub_english();
                hub.language_error=false;
                break;
            case MENU_HELP:ui->page=CONTROLS;break;
            case MENU_DIAG:
                if(hub_shutdown_seconds(false)!=HUB_POWER_DUE){
                    hub_page_set(HUB_DIAG);
                    ui->show_volume=false;
                    hub_diag_enter();
                }
                break;
            case MENU_REMOVE:hub.parent=HUB_MENU;hub_page_set(HUB_REMOVE);break;
            }
        }
        break;
    case HUB_LANGUAGE:
        if(d){
            hub.item=hub_wrap(hub.item,d,2);
            hub.language_error=false;
        }
        if(b)hub_page_set(HUB_MENU);
        else if(a){
            hub.language_error=!hub_language_set(hub.item!=0);
            if(!hub.language_error)hub_page_set(HUB_MENU);
        }
        break;
    default: break;
    }
}
