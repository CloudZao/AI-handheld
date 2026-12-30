/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "drivers/input/md_control.h"

static enum md_action leave_menu(struct md_ui *ui,bool quit)
{
    ui->page=quit?LIBRARY:PLAYING;
    ui->saves.startup=false;
    return quit?EXIT_GAME:RESUME;
}

static enum md_action save_keys(struct md_ui *ui,uint32_t keys)
{
    struct md_save_ui *s=&ui->saves;
    bool back=keys&MD_KEY_B, accept=keys&MD_KEY_A;
    if(s->message){
        if(!back && !accept)return NONE;
        s->message=false;
        return REDRAW;
    }
    if(s->confirm!=SLOT_IDLE){
        if(back){s->confirm=SLOT_IDLE;return REDRAW;}
        return accept?SLOT_ACTION:NONE;
    }
    if(back || (!s->startup && s->panel==SAVE_MENU && (keys&MD_KEY_START))){
        if(s->panel==SAVE_MENU)return leave_menu(ui,s->startup);
        s->panel=SAVE_MENU;
        return REDRAW;
    }
    unsigned first=md_first_save(s);
    if(keys&MD_VERTICAL){
        unsigned *pos=s->panel==SAVE_MENU?&s->menu:&s->slot;
        unsigned min=s->panel==SAVE_MENU?(s->startup && first==4):(s->panel==SAVE_PICK);
        unsigned max=s->panel==SAVE_MENU && !s->startup?4:3;
        if(keys&MD_KEY_UP)*pos=*pos<=min?max:*pos-1;
        else *pos=*pos>=max?min:*pos+1;
        return REDRAW;
    }
    if(s->panel==LOAD_PICK && (keys&MD_KEY_X)){
        int state=s->status[s->slot];
        if(state!=SAVE_OK && state!=SAVE_INVALID && state!=SAVE_VERSION)return NONE;
        s->confirm=SLOT_REMOVE;
        return REDRAW;
    }
    if(!accept)return NONE;
    if(s->panel!=SAVE_MENU){
        int state=s->status[s->slot];
        if(state!=SAVE_OK && !(s->panel==SAVE_PICK && (state==SAVE_EMPTY || state==SAVE_INVALID))){
            s->message=true;
            s->result=state;
            return REDRAW;
        }
        s->confirm=s->panel==SAVE_PICK?SLOT_WRITE:SLOT_READ;
        return state==SAVE_EMPTY || (s->startup && s->confirm==SLOT_READ)?SLOT_ACTION:REDRAW;
    }
    if(s->startup){
        if(!s->menu && first<4){
            s->slot=first;
            s->confirm=SLOT_READ;
            return SLOT_ACTION;
        }
        if(s->menu==3)return leave_menu(ui,true);
        if(s->menu==2){
            if(s->status[0]==SAVE_EMPTY)return leave_menu(ui,false);
            s->slot=0;
            s->confirm=SLOT_NEW; /* New game may replace the automatic save. */
            return REDRAW;
        }
    }else{
        if(!s->menu)return leave_menu(ui,false);
        if(s->menu==1){s->panel=SAVE_PICK;s->slot=1;return REDRAW;}
        if(s->menu==3){s->slot=0;s->confirm=SLOT_FINISH;return SLOT_ACTION;}
        if(s->menu==4){s->confirm=SLOT_QUIT;return REDRAW;}
    }
    s->panel=LOAD_PICK;
    s->slot=first<4?first:0;
    return REDRAW;
}

enum md_action md_press(struct md_ui *ui, uint32_t pressed)
{
    if (!pressed) return NONE;
    /* A new press must be unambiguous. A simultaneous B always cancels. */
    if (ui->page==PAUSED) {
        pressed &= MD_VERTICAL|MD_KEY_A|MD_KEY_B|MD_KEY_X|MD_KEY_START;
        if (pressed&MD_KEY_B) pressed=MD_KEY_B;
        else if (pressed & (pressed-1)) return NONE;
    }
    switch (ui->page) {
    case LIBRARY:
        /* hub_input owns library navigation and the filtered selection. */
        return (pressed & MD_KEY_A) ? LAUNCH : NONE;
    case CONTROLS:
        if (pressed & MD_KEY_B) {
            ui->page = LIBRARY;
            return REDRAW;
        }
        return NONE;
    case PLAYING:
        if (!(pressed & MD_KEY_START)) return NONE;
        ui->page = PAUSED;
        ui->leave = false;
        ui->saves.panel=SAVE_MENU;
        ui->saves.menu=0;
        ui->saves.confirm=SLOT_IDLE;
        ui->saves.message=false;
        return PAUSE;
    case PAUSED:
        if(ui->saves.enabled)return save_keys(ui,pressed);
        if (pressed & (MD_KEY_B | MD_KEY_START)) {
            ui->page = PLAYING;
            return RESUME;
        }
        if (pressed & MD_KEY_A) {
            ui->page = ui->leave ? LIBRARY : PLAYING;
            return ui->leave ? EXIT_GAME : RESUME;
        }
        if (pressed & MD_VERTICAL) {
            ui->leave = !ui->leave;
            return REDRAW;
        }
        return NONE;
    }
    return NONE;
}
