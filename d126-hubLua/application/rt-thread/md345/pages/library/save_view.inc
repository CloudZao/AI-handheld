/* SPDX-License-Identifier: GPL-3.0-or-later */
static const char *slot_name(unsigned slot)
{
    static const char *const zh[]={"自动存档","存档 1","存档 2","存档 3"};
    static const char *const en[]={"Autosave","Slot 1","Slot 2","Slot 3"};
    return tr(zh[slot],en[slot]);
}

static const char *slot_status(int rc)
{
    switch(rc){
    case SAVE_OK:return tr("已有存档","Saved");
    case SAVE_EMPTY:return tr("空","Empty");
    case SAVE_VERSION:return tr("存档版本不匹配","Incompatible save version");
    case SAVE_INVALID:return tr("存档损坏或无法读取","Damaged or unreadable save");
    case SAVE_MEMORY:return tr("游戏内存不足","Not enough memory");
    case SAVE_FORMAT:return tr("存档格式错误或过大","Invalid or oversized save");
    case SAVE_UNAVAILABLE:return tr("暂时无法存档","Saving unavailable");
    default:return tr("读写失败，请检查存储卡","Check SD card and free space");
    }
}

static void save_sheet(const struct md_ui *ui)
{
    const struct md_save_ui *s=&ui->saves;
    hub_header(s->panel==SAVE_PICK?&t_save_game:s->panel==LOAD_PICK?&t_load_game:
               s->startup?&t_progress:&t_paused);
    const char *name=library_name(ui->game);
    if(name)ui_label(290,43,name,DIM,18,315);
    if(s->message || s->confirm!=SLOT_IDLE){
        const char *text;
        if(s->message){
            if(s->result!=SAVE_OK)text=slot_status(s->result);
            else text=s->panel==SAVE_PICK?tr("保存成功","Game saved"):tr("存档已删除","Save deleted");
        }else switch(s->confirm){
        case SLOT_WRITE:text=tr("覆盖这个存档吗？","Overwrite this save?");break;
        case SLOT_READ:text=tr("读取后将丢失未保存的进度","Load and lose unsaved progress?");break;
        case SLOT_REMOVE:text=tr("删除这个存档吗？","Delete this save?");break;
        case SLOT_NEW:text=tr("新游戏会在保存时覆盖自动存档","New saves will replace the autosave.");break;
        default:text=tr("不保存就退出吗？","Quit without saving?");break;
        }
        if(s->confirm!=SLOT_QUIT)hub_message(slot_name(s->slot),320,193,MINT);
        hub_message(text,320,245,ICE);
        hub_footer(false,&t_confirm);
        return;
    }
    if(s->panel==SAVE_MENU){
        const char *pause[]={tr("继续游戏","Resume"),tr("保存游戏","Save game"),
            tr("读取存档","Load game"),tr("保存并退出","Save and quit"),tr("退出游戏","Quit game")};
        const char *start[]={tr("继续游戏","Continue"),tr("读取存档","Load game"),
            tr("新游戏","New game"),tr("退出游戏","Quit game")};
        unsigned first=md_first_save(s),skip=s->startup && first==4;
        for(unsigned i=skip;i<(s->startup?4u:5u);i++){
            bool focus=i==s->menu;
            int cy=menu_row(i-skip,28,584,focus);
            ui_text(56,cy,s->startup?start[i]:pause[i],focus?ICE:DIM);
            const char *detail=s->startup && !i?slot_name(first):!s->startup && i==3?slot_name(0):NULL;
            if(detail)ui_text(576-text_width(detail),cy,detail,focus?MINT:DIM);
        }
    }else{
        unsigned skip=s->panel==SAVE_PICK;
        for(unsigned i=skip;i<4;i++){
            bool focus=i==s->slot;
            int cy=menu_row(i-skip,28,584,focus);
            ui_text(56,cy,slot_name(i),focus?ICE:DIM);
            const char *detail=slot_status(s->status[i]);
            ui_text(576-text_width(detail),cy,detail,focus?MINT:DIM);
        }
        int state=s->status[s->slot];
        if(s->panel==LOAD_PICK && (state==SAVE_OK || state==SAVE_VERSION || state==SAVE_INVALID)){
            const struct footer_item items[]={{NULL,&t_hub_select},{&t_x,&t_hub_delete},
                                              {&t_b,&t_back},{&t_a,&t_confirm}};
            draw_footer(items,4);
            return;
        }
    }
    hub_footer(true,&t_confirm);
}
