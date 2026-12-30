/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The in-test controls mirror physical positions. No key doubles as a tab. */
static void diag_button(uint32_t bit,int cx,int cy,int w,const char *name)
{
    bool down=(diag_ui.keys.gpio & bit)!=0,done=(diag_ui.released & bit)!=0;
    box(cx-w/2,cy-16,w,32,9,down?HONEY:done?MINT:RGB(0x24464e));
    diag_text(cx,cy,18,down || done?INK:ICE,name,1);
}

static int diag_offset(int value,int center)
{
    if(value<0 || center<=0 || center>=4095)return 0;
    int d=(value-center)*25/(value>center?4095-center:center);
    return d < -25 ? -25 : d > 25 ? 25 : d;
}

static void diag_disk(int x,int y,int r,uint16_t color)
{
    box(x-r,y-r,r*2,r*2,r,color);
}

static void diag_stick_view(unsigned i,int cx)
{
    const struct md_key_sources *keys=&diag_ui.keys;
    int x=keys->stick[i].x,y=keys->stick[i].y;
    int zx=keys->stick[i].cx,zy=keys->stick[i].cy;
    int sign=keys->stick[i].inverted?-1:1;
    uint32_t dirs=keys->stick[i].directions,travel=diag_ui.travel[i];
    bool sampled=x>=0 && y>=0,centered=zx>0 && zy>0;
    bool done=sampled && centered && travel==(MD_HORIZONTAL|MD_VERTICAL);
    const char *title=i?tr("右摇杆","Right stick"):tr("左摇杆","Left stick");
    diag_text(cx,108,16,done?MINT:ICE,!sampled?tr("无采样","No sample"):
              !centered?tr("松开回中","Center stick"):title,1);
    int cy=159;
    diag_disk(cx,cy,34,done?MINT:DIAG_EDGE);
    diag_disk(cx,cy,32,INK);
    strip(cx-31,cy,62,DIAG_EDGE);
    box(cx,cy-31,1,62,0,DIAG_EDGE);
    for(unsigned k=0;k<4;k++){
        int ox=k==2?-33:k==3?33:0,oy=k==0?-33:k==1?33:0;
        uint32_t bit=1u<<k;
        diag_disk(cx+ox,cy+oy,5,(dirs&bit)?HONEY:(travel&bit)?MINT:DIM);
    }
    if(sampled && centered){
        int dx=sign*diag_offset(x,zx),dy=sign*diag_offset(y,zy);
        /* Keep diagonal motion inside the ring without distorting cardinal travel. */
        while(dx*dx+dy*dy>625){
            if(dx>0)dx--;else if(dx<0)dx++;
            if(dy>0)dy--;else if(dy<0)dy++;
        }
        diag_disk(cx+dx,cy+dy,8,dirs?HONEY:DIAG_AQUA);
    }
    char line[24];
    snprintf(line,sizeof line,"%d / %d",x,y);
    diag_text(cx,214,16,done?MINT:sampled && centered?DIM:HONEY,sampled?line:"-- / --",1);
}

static void diag_controls_view(void)
{
    static const char *const top[]={"L2","L1","L3","SELECT","START","R3","R1","R2"};
    static const uint32_t keys[]={MD_KEY_L2,MD_KEY_L1,MD_KEY_L3,MD_KEY_SELECT,
                                 MD_KEY_START,MD_KEY_R3,MD_KEY_R1,MD_KEY_R2};
    int pos=17;
    for(unsigned i=0;i<8;i++){
        int w=i==3 || i==4?96:62;
        diag_button(keys[i],pos+w/2,66,w,top[i]);
        pos+=w+6;
    }
    diag_tile(16,90,608,142);
    diag_stick_view(0,247);
    diag_stick_view(1,393);
    const char *pad[]={tr("上","Up"),tr("下","Dn"),tr("左","Lt"),tr("右","Rt"),"X","B","Y","A"};
    static const int ox[]={0,0,-47,47},oy[]={-33,33,0,0};
    static const uint32_t map[]={MD_KEY_UP,MD_KEY_DOWN,MD_KEY_LEFT,MD_KEY_RIGHT,
                                 MD_KEY_X,MD_KEY_B,MD_KEY_Y,MD_KEY_A};
    for(unsigned i=0;i<8;i++)
        diag_button(map[i],(i<4?98:542)+ox[i%4],145+oy[i%4],42,pad[i]);
    diag_button(MD_KEY_VOL_DOWN,98,213,110,"VOL -");
    diag_button(MD_KEY_VOL_UP,542,213,110,"VOL +");
}
