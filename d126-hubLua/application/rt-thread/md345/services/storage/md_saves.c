/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "drivers/input/md_control.h"
#include "cart.h"

/* Simulation thread only. Rendering and navigation never touch the card. */
static void md_saves_refresh(struct md_ui *ui)
{
    struct md_save_ui *s=&ui->saves;
    if(!s->enabled)return;
    for(unsigned i=0;i<4;i++)s->status[i]=cart_slot(i);
    if(s->startup && !s->menu && md_first_save(s)==4)s->menu=1;
}

void md_saves_open(struct md_ui *ui)
{
    struct md_save_ui *s=&ui->saves;
    *s=(struct md_save_ui){.enabled=cart_saves()!=0};
    ui->page=PLAYING;
    if(!s->enabled)return;
    md_saves_refresh(ui);
    for(unsigned i=0;i<4;i++){
        if(s->status[i]==SAVE_EMPTY)continue;
        s->startup=true;
        s->menu=md_first_save(s)==4?1:0;
        ui->page=PAUSED;
        break;
    }
}

enum md_action md_saves_apply(struct md_ui *ui,bool allow_write)
{
    struct md_save_ui *s=&ui->saves;
    enum md_save_op op=s->confirm;
    s->confirm=SLOT_IDLE;
    if(!s->enabled || op==SLOT_IDLE || s->slot>=4)return NONE;
    int rc=SAVE_OK;
    if(op==SLOT_READ)rc=cart_restore(s->slot);
    else if(op==SLOT_REMOVE)rc=allow_write?cart_erase(s->slot):SAVE_UNAVAILABLE;
    else if(op==SLOT_WRITE || op==SLOT_FINISH)
        rc=allow_write?cart_save(s->slot):SAVE_UNAVAILABLE;
    s->result=rc;
    if(rc==SAVE_OK){
        if(op==SLOT_REMOVE && !s->slot){
            cart_discard();
            s->pending=false;
        }
        if(op==SLOT_READ || op==SLOT_NEW){
            s->startup=s->pending=false;
            s->next_auto=0;
            ui->page=PLAYING;
            return RESUME;
        }
        if(op==SLOT_QUIT || op==SLOT_FINISH){
            ui->page=LIBRARY;
            return EXIT_GAME;
        }
    }
    md_saves_refresh(ui);
    s->message=true;
    return REDRAW;
}

/* Write the most recent requested snapshot, never a later game state.
 * A transient card error gets two retries. No queue survives closing the VM. */
static void flush_checkpoint(struct md_save_ui *s)
{
    s->result=cart_flush();
    s->pending=(s->result==SAVE_IO || s->result==SAVE_UNAVAILABLE) && ++s->retries<=2;
    if(!s->pending && s->result!=SAVE_OK)cart_discard();
}

void md_saves_pause(struct md_ui *ui,bool allow_write)
{
    struct md_save_ui *s=&ui->saves;
    if(!s->enabled)return;
    if(s->pending && allow_write){
        flush_checkpoint(s);
        if(s->result!=SAVE_OK){
            s->message=true;
            s->slot=0;
        }
    }
    md_saves_refresh(ui);
}

bool md_saves_tick(struct md_ui *ui,uint64_t now,bool allow_write)
{
    struct md_save_ui *s=&ui->saves;
    if(!s->enabled || ui->page!=PLAYING)return false;
    int capture=SAVE_OK;
    if(cart_checkpoint()){
        capture=cart_capture();
        s->result=capture;
        if(capture==SAVE_OK){
            s->pending=true;
            s->retries=0;
        }
    }
    /* A failed new request must not postpone an already due write. */
    if(!s->pending || now<s->next_auto || !allow_write)return capture!=SAVE_OK;
    s->next_auto=now+3000000;
    flush_checkpoint(s);
    if(s->result==SAVE_OK)s->result=capture;
    return true;
}
