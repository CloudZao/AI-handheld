/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Right edge of the title drawn for this frame, before status text. */
static int hub_title_end;
static void hub_header(const struct label *title)
{
    for(int j=0;j<480;j++)strip(0,j,640,mix(RGB(0x143330),RGB(0x0a191f),j/15));
    for(int i=0;i<3;i++)box(30+11*i,28+(i==1?4:0),8,28,3,i==1?HONEY:MINT);
    bool usb=title==&t_hub_usb || title==&t_hub_usb_done || title==&t_hub_transfer;
    title=localized(title);
    if(usb && hub_shutdown_seconds(false))hub_title_end=76+ui_label(76,43,"USB",ICE,24,90);
    else if(title->text)hub_title_end=76+ui_label(76,43,title->text,ICE,24,198);
    else{
        label(title,76,43,ICE);
        hub_title_end=76+label_width(title);
    }
    strip(28,78,584,LINE);
    strip(28,416,584,LINE);
}

static void hub_footer(bool select,const struct label *action)
{
    const struct footer_item items[]={{NULL,&t_hub_select},{&t_b,&t_back},{&t_a,action}};
    draw_footer(items+!select,1+select+(action!=NULL));
}

static int hub_label(int x,int cy,const char *text,uint16_t color,int limit)
{
    return ui_label(x,cy,text,color,18,limit);
}

static void hub_message(const char *text,int x,int y,uint16_t color)
{
    int w=text_width(text);
    int limit=x==320?(y==43?238:540):300;
    hub_label(x-(w>limit?limit:w)/2,y,text,color,limit);
}

static void menu_card(int x,int y,int w,int h,bool focus)
{
    box(x,y,w,h,14,focus?MINT:LINE);
    box(x+2,y+2,w-4,h-4,12,focus?RGB(0x20433e):RGB(0x172e31));
}

enum { ROW_TOP=89, ROW_HEIGHT=56, ROW_STEP=65 };

static unsigned menu_first(unsigned count,int bar_x)
{
    /* Keep the visible rows in place until the cursor crosses an edge. */
    static unsigned top[HUB_PAGE_COUNT];
    unsigned first=top[hub.page],last=count>MENU_ROWS?count-MENU_ROWS:0;
    if(hub.item<first)first=hub.item;
    else if(hub.item>=first+MENU_ROWS)first=hub.item+1-MENU_ROWS;
    if(first>last)first=last;
    top[hub.page]=first;
    if(last){
        int h=(MENU_ROWS-1)*ROW_STEP+ROW_HEIGHT,thumb=h*MENU_ROWS/count;
        if(thumb<14)thumb=14;
        box(bar_x,ROW_TOP,4,h,2,LINE);
        box(bar_x,ROW_TOP+(unsigned)((uint64_t)(h-thumb)*first/last),4,thumb,2,MINT);
    }
    return first;
}

static int menu_row(unsigned row,int x,int width,bool focus)
{
    int y=ROW_TOP+row*ROW_STEP;
    menu_card(x,y,width,ROW_HEIGHT,focus);
    return y+ROW_HEIGHT/2;
}

static void menu_option(unsigned i,const struct label *text,const char *detail)
{
    bool focus=hub.item==i;
    int cy=menu_row(i,28,584,focus);
    label(text,56,cy,focus?ICE:DIM);
    ui_text(576-text_width(detail),cy,detail,focus?MINT:DIM);
}

static void download_cancel_view(void)
{
    centered(&t_hub_store_cancelask,320,229,HONEY);
    hub_footer(false,&t_confirm);
}
