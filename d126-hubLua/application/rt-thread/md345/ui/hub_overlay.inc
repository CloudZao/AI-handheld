/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A transient replaces the status, including a search field wider than
 * the transient. Keep the title only if it fits in full beside the box.
 * Each launcher row has a solid background at x=0. Do this before drawing
 * the meter so the network and battery icons remain visible. */
static int prepare_prompt(const struct md_ui *ui,int box_left)
{
    if(ui->page==LIBRARY || (ui->page==PAUSED && ui->saves.enabled)){
        bool home=ui->page==LIBRARY && hub.page==HUB_GAME;
        int cy=home?37:43; /* Library tabs start at y=64. */
        int left=home?24+label_width(library_title()):hub_title_end;
        if(left+8>box_left)left=home?24:76;
        for(int y=cy-23;y<cy+23;y++)strip(left,y,WIDTH-left,*at(0,y));
        return cy;
    }
    if(ui->page==CONTROLS)return 449; /* Below the last shortcut at y=396. */
    if(!ui->show_volume && (hub.loading || ui->notice!=NOTICE_NONE))
        return ui->page==PAUSED?438:86; /* Leave the loading/error line intact. */
    return 43;
}

/* The system strip stays out of gameplay. Low power takes priority over volume. */
unsigned hub_overlay(uint16_t *fb,const struct md_ui *ui)
{
    dst=fb;
    unsigned seconds=hub_shutdown_seconds(false);
    int w=seconds?296:202,left=320-w/2;
    int cy=(seconds || ui->show_volume)?prepare_prompt(ui,left):0;
    if(ui->page==LIBRARY && hub.page!=HUB_DIAG){
        struct hub_meter meter=ui->meter;
        int bars=meter.ap || meter.signal==4?3:meter.signal;
        uint16_t c=meter.ap?HONEY:MINT;
        for(int y=0;y<=17;y++){
            for(int x=-17;x<=17;x++){
                int r=x*x+y*y;
                int level=r<25?1:r<144?2:3;
                int edge=level==1?32:32*(y-(x<0?-x:x))+24;
                if(edge<=0)continue;
                int alpha=level==1?circle_alpha(2*x,2*y,6):
                          level==2?ring_alpha(x,y,7,10):ring_alpha(x,y,14,17);
                blend_pixel(493+x,51-y,level<=bars?c:LINE,edge<alpha?edge:alpha);
            }
        }
        if(!bars)for(int i=0;i<21;i++)strip(482+i,32+i,3,DIM);
        if(meter.ap)ui_text(528,43,"AP",HONEY);
        else if(meter.pct>=0){
            char text[16];
            snprintf(text,sizeof text,"%d%%",meter.pct);
            ui_cells(564-12*(int)strlen(text),43,text,DIM);
        }
        box(570,33,39,20,5,DIM);
        box(609,39,4,8,2,DIM);
        box(572,35,35,16,3,INK);
        if(meter.pct<0)ui_cells(584,43,"?",DIM);
        else {
            int width=(meter.pct*31+50)/100;
            if(width)box(574,37,width,12,width<4?0:2,meter.pct<20?HONEY:MINT);
        }
        if(meter.charging){
            for(int i=0;i<7;i++){
                strip(590-i,35+i,5,HONEY);
                strip(590-i,43+i,5,HONEY);
            }
            strip(584,42,12,HONEY);
        }
    }
    if(!cy)return 0;
    box(left,cy-23,w,46,15,LINE);
    box(left+2,cy-21,w-4,42,13,INK);
    if(seconds){
        char line[80];
        if(seconds==HUB_POWER_DUE && hub_usb_active() && !hub_ejected())
            strcpy(line,tr("请接电或安全弹出存储卡","Plug in or eject safely"));
        else if(seconds==HUB_POWER_DUE)strcpy(line,tr("电量过低，请连接充电器","Low battery. Plug in."));
        else snprintf(line,sizeof line,tr("请在 %u 秒内连接充电器","Plug in within %u s"),seconds);
        ui_label(320-text_width(line)/2,cy,line,HONEY,18,w-12);
    }else{
        label(&t_volume,239,cy,DIM);
        volume(304,cy,ui->volume);
    }
    return seconds;
}
