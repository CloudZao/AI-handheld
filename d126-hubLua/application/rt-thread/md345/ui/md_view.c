/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <rtconfig.h>
#include "services/storage/md_storage.h"
#include "core/hub.h"
#include "config/api_endpoints.h"
#include "services/account/hub_account.h"
#include "services/ai/hub_ai.h"
#include "services/clock/hub_clock.h"
#include "drivers/power/hub_monitor.h"
#include "services/network/hub_wifi.h"
#include "services/store/store_index.h"
#include "ui/md_view.h"
#include "drivers/display/md_ge.h"
#include "cart_io.h"
#include "library.h"
#include <string.h>
#include <stdio.h>
#include "third_party/qrcodegen.h"
#include "third_party/stb_image.h"

#define RGB(c) ((((c) >> 8) & 0xf800) | (((c) >> 5) & 0x07e0) | (((c) >> 3) & 31))
#define ICE RGB(0xf4faf5)
#define DIM RGB(0xa9c4c0)
#define MINT RGB(0xadf4bf)
#define INK RGB(0x0e2728)
#define LINE RGB(0x324949)
#define HONEY RGB(0xffd197)
#define WIDTH 640
#define HEIGHT 480
struct label {
    int16_t w,h;
    const unsigned char *mask;
    const char *text;
    unsigned packed;
    const struct label *en;
};
#include "ui/md_labels.inc"
#include "ui/md_text.inc"
#include "ui/push_labels.inc"

static uint16_t *dst;

/* BOE forward scan already matches the logical screen direction. */
#ifdef AIC_NV3051F_HD35098
#define X_STEP 1
#define PANEL_X(x, width) (x)
#else
#define X_STEP (-1)
#define PANEL_X(x, width) ((width) - 1 - (x))
#endif

static inline uint16_t *at(int x, int y)
{
    return dst + y * WIDTH + PANEL_X(x, WIDTH);
}

static inline uint16_t mix(uint16_t a, uint16_t b, int k)
{
    unsigned rb = ((a & 0xf81f) * (32-k) + (b & 0xf81f) * k) >> 5;
    unsigned g = ((a & 0x07e0) * (32-k) + (b & 0x07e0) * k) >> 5;
    return (rb & 0xf81f) | (g & 0x07e0);
}

static void strip(int x, int y, int w, uint16_t color)
{
    if ((unsigned)y>=HEIGHT || x>=WIDTH || w<=0) return;
    if (x<0) { w+=x; x=0; }
    if (w<=0) return;
    if (w>WIDTH-x) w=WIDTH-x;
    uint16_t *p = at(X_STEP > 0 ? x : x+w-1, y);
    while (w-- > 0) *p++ = color;
}

/* Distances are in half pixels. Sample only pixels crossing the arc. */
static int circle_alpha(int x, int y, int r)
{
    if (x < 0) x = -x;
    if (y < 0) y = -y;
    int rr = r*r;
    if ((x+1)*(x+1)+(y+1)*(y+1) <= rr) return 32;
    if (x*x+y*y-2*(x+y) >= rr) return 0;
    int alpha = 0;
    for (int j=-3; j<=3; j+=2) {
        int dy = 4*y+j;
        for (int i=-3; i<=3; i+=2) {
            int dx = 4*x+i;
            if (dx*dx+dy*dy <= 16*rr) alpha += 2;
        }
    }
    return alpha;
}

static int ring_alpha(int x, int y, int inner, int outer)
{
    return circle_alpha(2*x,2*y,2*outer)-circle_alpha(2*x,2*y,2*inner);
}

static inline void blend_pixel(int x, int y, uint16_t color, int alpha)
{
    if (!alpha || (unsigned)x>=WIDTH || (unsigned)y>=HEIGHT) return;
    uint16_t *p = at(x,y);
    *p = alpha == 32 ? color : mix(*p,color,alpha);
}

static int corner(int row, int h, int r)
{
    int d = row < h/2 ? row : h-1-row;
    return d < r ? 2*(r-d)-1 : 0;
}

static void box(int x, int y, int w, int h, int r, uint16_t color)
{
    if (r > w/2) r = w/2;
    if (r > h/2) r = h/2;
    for (int j=0; j<h; j++) {
        int dy = corner(j,h,r), n = 0;
        while (dy && n < r) {
            int alpha = circle_alpha(2*(r-n)-1,dy,2*r);
            if (alpha == 32) break;
            blend_pixel(x+n,y+j,color,alpha);
            blend_pixel(x+w-1-n,y+j,color,alpha);
            n++;
        }
        strip(x+n,y+j,w-2*n,color);
    }
}

static void draw_mask_clip(const struct label *l, int x, int cy, uint16_t color, int left, int right)
{
    int y=cy-l->h/2;
    if (x>=WIDTH || y>=HEIGHT || x<=-l->w || y<=-l->h) return;
    int first=x<left?left-x:0, last=x+l->w>right?right-x:l->w;
    for (int j=y<0?-y:0; j<l->h && y+j<HEIGHT; j++) {
        const unsigned char *row=l->mask+j*(l->w/2);
        for (int i=first; i<last; i++) {
            unsigned v=row[i/2];
            unsigned a=i&1?v&15:v>>4;
            if (a) {
                uint16_t *p=at(x+i,y+j);
                *p=mix(*p,color,(a*32+7)/15);
            }
        }
    }
}

static void draw_mask(const struct label *l, int x, int cy, uint16_t color)
{
    draw_mask_clip(l,x,cy,color,0,WIDTH);
}

static const struct label *localized(const struct label *l)
{
    return l->en && hub_english()?l->en:l;
}

static const char *tr(const char *zh,const char *en)
{
    return hub_english()?en:zh;
}

/* Only for firmware diagnostics. Never match player or server text. */
static const char *diagnostic(const char *text)
{
    if(!hub_english() || !text)return text;
    static const struct { const char *zh,*en; } messages[]={
#define MESSAGE(zh,en) {zh,en},
#include "ui/md_messages.inc"
#undef MESSAGE
    };
    for(unsigned i=0;i<sizeof messages/sizeof *messages;i++)
        if(!strcmp(text,messages[i].zh))return messages[i].en;
    return text;
}

static int label_width(const struct label *l)
{
    l=localized(l);
    return l->text ? text_width(l->text) : l->w;
}

static void ui_text(int x, int cy, const char *s, uint16_t color);

static void label(const struct label *l, int x, int cy, uint16_t color)
{
    l=localized(l);
    if (l->text) ui_text(x,cy,l->text,color);
    else if(!l->packed)draw_mask(l,x,cy,color);
    else{
        /* Only larger baked masks use the existing PNG inflater. */
        static unsigned char pixels[LABEL_BYTES];
        static const unsigned char *last;
        if(last!=l->mask){
            last=NULL;
            if(stbi_zlib_decode_buffer((char *)pixels,sizeof pixels,
               (const char *)l->mask,l->packed)!=l->w*l->h/2)return;
            last=l->mask;
        }
        const struct label plain={l->w,l->h,pixels};
        draw_mask(&plain,x,cy,color);
    }
}

static void centered(const struct label *l, int cx, int cy, uint16_t c)
{
    label(l, cx-label_width(l)/2,cy,c);
}

static int key_width(const struct label *button)
{
    if(button==&t_select)return 62;
    if(button==&t_start)return 56;
    if(button==&t_l1 || button==&t_r1 || button==&t_l2 || button==&t_r2)return 36;
    return 30;
}

static void key(int x,int y,const struct label *button,uint16_t color)
{
    int w=key_width(button);
    box(x,y-14,w,28,10,color);
    centered(button,x+w/2,y,INK);
}

static void dpad(int x, int y)
{
    box(x,y-5,30,10,2,DIM);
    box(x+10,y-15,10,30,2,DIM);
    box(x+13,y-2,4,4,1,LINE);
}

static void volume(int x, int y, int level)
{
    box(x,y-4,6,9,1,DIM);
    for (int j=-8; j<=8; j++) {
        int n=j<0?-j:j;
        strip(x+(n>4?n:4),y+j,11-(n>4?n:4),DIM);
    }
    for (int i=0;i<10;i++)
        box(x+20+7*i,y-7,4,15,2,i*10<level?MINT:LINE);
}

struct footer_item { const struct label *button, *caption; };

enum { HINT_GAP=12, FOOTER_INSET=36, FOOTER_Y=448 };

static int hint_width(const struct footer_item *item)
{
    return key_width(item->button)+HINT_GAP+label_width(item->caption);
}

static void draw_hint(const struct footer_item *item,int x,int y)
{
    const struct label *b=item->button;
    bool primary=b==&t_a || b==&t_start;
    if(b)key(x,y,b,primary?MINT:DIM);
    else dpad(x,y);
    label(item->caption,x+key_width(b)+HINT_GAP,y,primary?ICE:DIM);
}

static void hint_row(const struct footer_item *items,int count,int inset,int y)
{
    /* Anchor the middle hint, then distribute each side independently. */
    int x=inset, end=WIDTH-inset;
    if(count&1){
        int mid=count/2, w=hint_width(items+mid);
        int center=(WIDTH-w)/2;
        draw_hint(items+mid,center,y);
        int left=center-x, right=end-center-w;
        for(int i=0;i<mid;i++){
            left-=hint_width(items+i);
            right-=hint_width(items+count-1-i);
        }
        for(int i=0;i<mid;i++){
            const struct footer_item *last=items+count-1-i;
            end-=hint_width(last);
            draw_hint(items+i,x+left*i/mid,y);
            draw_hint(last,end-right*i/mid,y);
            x+=hint_width(items+i);
        }
    }else{
        int room=end-x;
        for(int i=0;i<count;i++)room-=hint_width(items+i);
        for(int i=0;i<count;i++){
            draw_hint(items+i,x+(room*i+(count-1)/2)/(count-1),y);
            x+=hint_width(items+i);
        }
    }
}

static void draw_footer(const struct footer_item *items,int count)
{
    hint_row(items,count,FOOTER_INSET,FOOTER_Y);
}

/* The NOR banks share a code-point index. Each record starts with its code. */
static const uint16_t font_codes[] = {
#include "ui/game_font.inc"
};
enum { FONT_COUNT = sizeof font_codes / sizeof *font_codes, TITLE_SIZE = 31 };
struct font_bank {
    unsigned w, h, count, used;
    uint32_t *cache;
    uint8_t order[128];
};

static struct label cached_glyph(struct font_bank *bank, unsigned cp, unsigned offset)
{
    unsigned words = 1+bank->w*bank->h/8;
    /* Move slot numbers only. Glyph pointers stay valid until eviction. */
    unsigned i=0;
    while(i<bank->used && bank->cache[bank->order[i]*words]!=cp)i++;
    unsigned slot;
    if(i==bank->used){
        if(i==bank->count)i--;
        slot=i<bank->used?bank->order[i]:i;
        uint32_t *p=bank->cache+slot*words;
        if(!md_resource_read(offset,p,words*sizeof *p) || *p!=cp){
            *p=0;
            return (struct label){0};
        }
        bank->used=i+1;
    }else slot=bank->order[i];
    memmove(bank->order+1,bank->order,i);
    bank->order[0]=slot;
    return (struct label){bank->w,bank->h,(const uint8_t *)(bank->cache+slot*words+1)};
}

static struct label extra_label(const struct md_glyph *g,bool large)
{
    return large?(struct label){32,34,g->title}:(struct label){18,20,g->body};
}

static struct label ui_glyph(unsigned cp, bool large)
{
    enum { SMALL = 4+18*20/2, TITLE = 4+32*34/2, LATIN = 4+20*34/2 };
    static uint32_t small[128*SMALL/4], title[32*TITLE/4], latin[32*LATIN/4];
    static struct font_bank body = {18,20,128,0,small};
    static struct font_bank heading = {32,34,32,0,title};
    static struct font_bank ascii = {20,34,32,0,latin};
    const struct label missing = *glyphs['?'-32];
    if (cp < 128) {
        if (cp < 32 || cp >= 127) return missing;
        if (large) {
            struct label g = cached_glyph(&ascii,cp,FONT_COUNT*(SMALL+TITLE)+(cp-32)*LATIN);
            if (g.mask) return g;
        }
        return *glyphs[cp-32];
    }
    /* Firmware fixes override NOR. Optional SD languages only fill gaps. */
    static const struct md_glyph patch[]={
#include "ui/font_patch.inc"
    };
    for(unsigned i=0;i<sizeof patch/sizeof *patch;i++)
        if(patch[i].code==cp)return extra_label(&patch[i],large);
    unsigned lo = 0, hi = FONT_COUNT;
    while (lo < hi) {
        unsigned mid = (lo+hi)/2;
        if (font_codes[mid] < cp) lo = mid+1;
        else hi = mid;
    }
    if (lo < FONT_COUNT && font_codes[lo] == cp) {
        if (large) {
            struct label g = cached_glyph(&heading,cp,FONT_COUNT*SMALL+lo*TITLE);
            if (g.mask) return g;
        }
        struct label g = cached_glyph(&body,cp,lo*SMALL);
        if (g.mask) return g;
    }
    const struct md_glyph *g=library_glyph(cp);
    return g?extra_label(g,large):missing;
}

static int coverage(const struct label *g, int x, int y)
{
    unsigned v = g->mask[(y*g->w+x)/2];
    return x&1 ? v&15 : v>>4;
}

/* Latin accents share a padded CJK mask. Keep any ink beyond the advance. */
static int latin_span(const struct label *g, int advance)
{
    for (int i=g->w-1; i>=advance; i--)
        for (int j=0; j<g->h; j++)
            if (coverage(g,i,j)) return i+1;
    return advance;
}

static void scaled_glyph(const struct label *g, int span, int x, int cy, int w, int h, uint16_t color,
                         int left, int right)
{
    int first=x<left?left-x:0, last=x+w>right?right-x:w;
    for (int j=0; j<h; j++) {
        int fy = g->h==h ? j*256 : j*(g->h-1)*256/h, row = fy>>8, b = fy&255;
        for (int i=first; i<last; i++) {
            int fx = i*(span-1)*256/w, col = fx>>8, a = fx&255;
            int top = coverage(g,col,row)*(256-a)+coverage(g,col+1,row)*a;
            int bot = b ? coverage(g,col,row+1)*(256-a)+coverage(g,col+1,row+1)*a : top;
            /* Map interpolated A4 coverage to mix()'s 0..32 scale. */
            const int unit = 15*256*256/32;
            int alpha = (top*(256-b)+bot*b+unit/2)/unit;
            blend_pixel(x+i,cy+j-h/2,color,alpha);
        }
    }
}

static int ui_label_window(int x, int cy, const char *text, uint16_t color, int size, int limit,
                           int shift)
{
    if (!text) return 0;
    int width = 0, pen = -shift;
    int left=x>0?x:0, right=x+limit<WIDTH?x+limit:WIDTH;
    const bool body = size == 18;
    if (!body) {
        const char *p = text;
        while (*p) width += hub_cell_width(hub_next_char(&p));
        if (width*size > limit*18) size = limit*18/width;
    }
    while (*text && size > 0) {
        unsigned cp = hub_next_char(&text);
        int cell = hub_cell_width(cp);
        if (!cell) continue;
        int w = cell*size/18;
        int advance = body ? hub_char_width(cp) : w;
        if (pen>=limit || (!shift && pen+advance>limit)) break;
        if (pen+advance<=0) { pen+=advance; continue; }
        struct label g = ui_glyph(cp,size>18);
        int y = cy+(g.h==25 ? 3*size/18 : 0);
        int native = g.h==34 ? TITLE_SIZE : 18;
        int span = cell==12 ? latin_span(&g,cell*native/18) : g.w;
        int origin = x+pen;
        if (body && cp>=32 && cp<=126) origin += hub_ascii[cp-32].offset;
        if (size == native && (cell!=12 || span<=w)) draw_mask_clip(&g,origin,y,color,left,right);
        else scaled_glyph(&g,span,origin,y,w,g.h*size/native,color,left,right);
        pen += advance;
    }
    return pen;
}

static int ui_label(int x, int cy, const char *text, uint16_t color, int size, int limit)
{
    return ui_label_window(x,cy,text,color,size,limit,0);
}

static void ui_text(int x, int cy, const char *s, uint16_t color)
{
    ui_label(x,cy,s,color,18,WIDTH-x);
}

/* The cursor, on-screen keys and clock rely on fixed positions. They use
 * exactly the same masks as running text, without the spacing offsets. */
static void ui_cells(int x,int cy,const char *s,uint16_t color)
{
    while (*s && x<WIDTH) {
        unsigned cp=hub_next_char(&s);
        draw_mask(glyphs[(cp>=32 && cp<=126 ? cp : '?')-32],x,cy+3,color);
        x+=12;
    }
}

static void removal_card(unsigned game)
{
    box(24,90,592,146,20,LINE);
    box(27,93,586,140,17,RGB(0x172e31));
    if(!library_path(game)){
        centered(&t_error,320,163,HONEY);
        return;
    }
    const uint16_t *art=library_art(game);
    if(!art){
        box(40,105,216,116,10,RGB(0x245858));
        ui_text(148-text_width("LUA")/2,163,"LUA",MINT);
    }else{
        for(int j=0;j<116;j++){
            int dy=corner(j,116,10);
            for(int i=0;i<216;i++){
                int dx=corner(i,216,10);
                blend_pixel(40+i,105+j,art[216*j+i],dx && dy?circle_alpha(dx,dy,20):32);
            }
        }
    }
    char id[22];
    snprintf(id,sizeof id,"2D  %03u / %03u",game+1,library_count());
    ui_text(280,122,id,DIM);
    ui_label(280,163,library_name(game),ICE,TITLE_SIZE,308);
    label(&t_sdgame,280,203,DIM);
}

static void game_tile(unsigned game,int x,int y,int w,int h,bool large,const uint16_t *src,bool favorite)
{
    int stride=COVER_W;
    int r=large?16:10;
    for(int j=0;j<h;j++){
        int dy=corner(j,h,r);
        int sy=COVER_H*j/h;
        for(int i=0;i<w;i++){
            uint16_t c=!src ? RGB(0x255159) : src[sy*stride+i*stride/w];
            int fade=large?((w-i)*19/w+j*13/h):j*26/h;
            int dx=dy?corner(i,w,r):0;
            blend_pixel(x+i,y+j,mix(c,RGB(0x06171b),fade),dx?circle_alpha(dx,dy,2*r):32);
        }
    }
    int left=x+(large?24:10),cy=y+h-(large?62:19);
    const char *name=library_name(game);
    if(name)ui_label(left,cy,name,ICE,large?TITLE_SIZE:16,w-2*(left-x));
    else label(&t_error,left,cy,HONEY);
    if(large){
        label(&t_sdgame,left,y+h-26,MINT);
        ui_text(left+96,y+h-26,"2D  /  LUA",DIM);
    }
    if(favorite){
        int cx=x+w-20,sy=y+12;
        for(int j=0;j<15;j++){
            int half=j<6?j/2:j<9?8-(j-6)*2:4+(j-9)/3;
            int gap=j>11?j-11:0;
            for(int i=-half;i<=half;i++)if(i<=-gap || i>=gap)*at(cx+i,sy+j)=HONEY;
        }
    }
}

enum {
    KEY_SIZE=32, KEY_STEP=36,
    KEYBOARD_W=(HUB_KEY_COLS-1)*KEY_STEP+KEY_SIZE,
    KEYBOARD_X=(WIDTH-KEYBOARD_W)/2
};

static void input_icon(int x,int cy,enum hub_page page)
{
    if(page==HUB_PASSWORD){
        for(int j=-6;j<=0;j++)for(int i=-6;i<=6;i++)
            blend_pixel(x+i,cy-4+j,MINT,ring_alpha(i,j,3,5));
        box(x-7,cy-4,15,12,3,MINT);
        box(x-1,cy,3,5,1,INK);
    }else if(page==HUB_AI_EDIT){
        box(x-9,cy-8,19,15,5,MINT);
        for(int i=0;i<3;i++)strip(x-5,cy+7+i,4-i,MINT);
        for(int i=-4;i<=4;i+=4)box(x+i-1,cy-2,2,3,1,INK);
    }else{
        for(int j=-7;j<=7;j++)for(int i=-7;i<=7;i++)
            blend_pixel(x+i,cy-2+j,MINT,ring_alpha(i,j,5,7));
        for(int i=5;i<=10;i++){
            blend_pixel(x-1+i,cy-2+i,MINT,22);
            *at(x+i,cy-2+i)=MINT;
            blend_pixel(x+1+i,cy-2+i,MINT,22);
        }
    }
}

/* Only the library uses the compact, read-only field. */
static void input_box(enum hub_page page,const char *text)
{
    bool editing=page!=HUB_GAME;
    int x=editing?KEYBOARD_X:160,cy=editing?105:37,w=editing?KEYBOARD_W:304;
    box(x,cy-18,w,36,15,editing?MINT:LINE);
    box(x+2,cy-16,w-4,32,13,INK);
    input_icon(x+20,cy,page);

    int left=x+41,right=x+w-16;
    if(page==HUB_SEARCH || page==HUB_STORE_SEARCH){
        char count[12];
        snprintf(count,sizeof count,"%u",hub.matches);
        right-=text_width(count);
        ui_text(right,cy,count,hub.matches?MINT:HONEY);
        right-=16;
    }
    /* The on-screen keyboard enters fixed-width ASCII. Scroll only the view. */
    unsigned visible=(right-left-4)/12,n=strlen(text);
    if(n>visible)text+=n-visible;
    char mask[sizeof hub.password];
    if(page==HUB_PASSWORD && !hub.show_key){
        n=strlen(text);
        memset(mask,'*',n);
        mask[n]=0;
        text=mask;
    }
    /* Center the visible ink, excluding transparent rows in the glyphs. */
    int top=64,bottom=-64;
    for(const char *s=text;*s;s++){
        if(*s<32 || *s>=127)continue;
        const struct label *g=glyphs[*s-32];
        const unsigned char *mask=g->mask;
        for(int j=0;j<g->h;j++){
            int y=j-g->h/2;
            for(int i=0;i<g->w;i+=2){
                if(!*mask++)continue;
                if(y<top)top=y;
                if(y>=bottom)bottom=y+1;
            }
        }
    }
    ui_cells(left,cy-3-(top+bottom)/2,text,ICE);
    if(editing)box(left+1+12*strlen(text),cy-9,2,18,0,MINT);
}

static const struct label *card_error(void)
{
    if(!library_present())return &t_card_missing;
    return library_ready()?&t_scan_failed:&t_card_mount;
}

static const struct label *library_title(void)
{
    return hub.local_games?&t_manage_games:&t_hub_games;
}

static void library(const struct md_ui *ui)
{
    const struct label *tabs[]={&t_all,&t_recent,&t_fav};
    for(int j=0;j<HEIGHT;j++)strip(0,j,WIDTH,mix(RGB(0x153637),RGB(0x081819),j/15));
    label(library_title(),24,37,ICE);
    int minute=ui->meter.minute;
    char clock[8]="--:--";
    if(minute>=0 && minute<1440)snprintf(clock,sizeof clock,"%02d:%02d",minute/60,minute%60);
    if(!ui->show_volume && ui->notice==NOTICE_NONE){
        if(ai_busy()){
            const char *status=tr("正在退出助手","Closing AI chat");
            ui_text(320-text_width(status)/2,37,status,DIM);
        }else if(*hub.query)input_box(HUB_GAME,hub.query);
        else ui_cells(290,37,clock,ICE);
    }
    const int tab_x=66,tab_step=82,tab_width=76,search_x=530;
    key(24,80,&t_l1,DIM);
    for(unsigned i=0;i<FILTER_COUNT;i++){
        int x=tab_x+tab_step*i;
        box(x,64,tab_width,32,16,i==hub.tab?MINT:LINE);
        centered(tabs[i],x+tab_width/2,80,i==hub.tab?INK:DIM);
    }
    int next_x=tab_x+FILTER_COUNT*tab_step;
    key(next_x,80,&t_r1,DIM);
    key(search_x,80,&t_y,*hub.query?MINT:DIM);
    label(&t_find,search_x+key_width(&t_y)+HINT_GAP,80,*hub.query?MINT:DIM);
    unsigned pos=0;
    while(pos<hub.count && hub_game_at(pos)!=ui->game)pos++;
    bool marked=false;
    int tabs_end=next_x+key_width(&t_r1);
    int cx=(tabs_end+search_x)/2;
    if(hub.fav_error)centered(&t_hub_errorio,cx,80,HONEY);
    else if(pos<hub.count){
        char count[24];
        snprintf(count,sizeof count,hub.count>9999?"%u/%u":"%03u / %03u",pos+1,hub.count);
        ui_text(cx-text_width(count)/2,80,count,DIM);
    }
    if(pos<hub.count){
        unsigned first=pos>1?pos-1:0;
        if(first+COVER_SLOTS>hub.count)first=hub.count>COVER_SLOTS?hub.count-COVER_SLOTS:0;
        for(unsigned n=0;n<COVER_SLOTS && first+n<hub.count;n++){
            unsigned game=hub_game_at(first+n);
            int x=24+n*150;
            bool fav=hub_favorite(game);
            const uint16_t *art=library_art(game);
            if(game==ui->game){
                marked=fav;
                game_tile(game,24,107,592,204,true,art,fav);
                box(x-3,322,148,91,13,MINT);
            }
            game_tile(game,x,325,142,85,false,art,fav);
        }
    }else{
        box(24,107,592,303,16,RGB(0x142f33));
        const struct label *msg=!library_scanned()?card_error():
            *hub.query?&t_no_match:hub.tab==FAVORITE_GAMES?&t_empty_fav:
            hub.tab==RECENT_GAMES?&t_empty_recent:HAS_STORE?&t_empty_imp:&t_empty_usb;
        centered(msg,320,258,*hub.query?ICE:DIM);
    }
    strip(24,423,592,LINE);
    struct footer_item actions[4];
    int n=0;
    bool filtered=*hub.query || hub.tab!=ALL_GAMES;
    if(!hub.local_games)actions[n++]=(struct footer_item){&t_select,&t_menu};
    if(hub.count)actions[n++]=(struct footer_item){&t_x,marked?&t_unfav:&t_fav};
    if(filtered)actions[n++]=(struct footer_item){&t_b,*hub.query?&t_clear_search:&t_all};
    else if(hub.local_games)actions[n++]=(struct footer_item){&t_b,&t_back};
    if(hub.count)actions[n++]=(struct footer_item){&t_a,&t_play};
    else if(hub.local_games && !library_count())actions[n++]=(struct footer_item){&t_a,&t_hub_transfer_row};
    else if(!library_scanned() || !library_count())actions[n++]=(struct footer_item){&t_a,&t_hub_retry};
    draw_footer(actions,n);
}

static void copy_native(const uint16_t *src)
{
#if X_STEP == 1
#ifdef AIC_GE_NORMAL
    if(md_ge_copy(dst,src))return;
#endif
    memcpy(dst,src,WIDTH*HEIGHT*sizeof *dst);
#else
    for (int y=0;y<HEIGHT;y++)
        for (int x=0;x<WIDTH;x++)
            *at(x,y)=src[y*WIDTH+x];
#endif
}

static void shade(void)
{
    for (int i=0;i<WIDTH*HEIGHT;i++)
        dst[i]=mix(dst[i],RGB(0x061618),24);
}

static void control_key(int cx,int y,const struct label *button,uint16_t color)
{
    key(cx-key_width(button)/2,y,button,color);
}

static void control_sheet(void)
{
    shade();
    box(91,36,458,408,24,LINE);
    box(93,38,454,404,22,INK);
    label(&t_controls,123,78,ICE);
    const struct footer_item back={&t_b,&t_back};
    draw_hint(&back,518-hint_width(&back),78);
    strip(122,110,396,LINE);
    const int cx=209,caption=313;
    dpad(cx-key_width(NULL)/2,141);
    label(&t_dir_md,caption,141,ICE);
    const struct label *game_keys[]={&t_a,&t_b,&t_x,&t_y,&t_r2};
    for(int i=0;i<5;i++)control_key(cx+(i-2)*36,184,game_keys[i],MINT);
    label(&t_action_md,caption,184,ICE);
    control_key(cx,227,&t_start,DIM);
    label(&t_pause,caption,227,ICE);
    strip(122,252,396,LINE);
    control_key(cx-21,276,&t_l1,DIM);
    control_key(cx+21,276,&t_r1,DIM);
    label(&t_library_tabs,caption,276,ICE);
    control_key(cx-21,316,&t_l2,DIM);
    control_key(cx+21,316,&t_r2,DIM);
    label(&t_library_jump,caption,316,ICE);
    control_key(cx,356,&t_y,MINT);
    label(&t_find,caption,356,ICE);
    if(HAS_STORE){
        control_key(cx-21,396,&t_l1,DIM);
        control_key(cx+21,396,&t_r1,DIM);
        label(&t_store_jump,caption,396,ICE);
    }else{
        control_key(cx,396,&t_x,MINT);
        label(&t_fav,caption,396,ICE);
    }
}

static void pause_sheet(const struct md_ui *ui)
{
    shade();
    box(126,83,388,314,24,LINE);
    box(128,85,384,310,22,INK);
    centered(&t_paused,320,119,MINT);
    const char *name=library_name(ui->game);
    if(name){
        int width=text_width(name);
        ui_label(320-(width>300?300:width)/2,162,name,ICE,18,300);
    }
    for (int i=0;i<2;i++) {
        bool focus=(i==ui->leave);
        box(161,202+65*i,318,53,12,focus?MINT:LINE);
        centered(i?&t_exit:&t_resume,320,228+65*i,focus?INK:ICE);
    }
    const struct footer_item items[]={{&t_a,&t_confirm},{&t_b,&t_back}};
    hint_row(items,2,212,358);
}

static void save_sheet(const struct md_ui *ui);

void md_draw(uint16_t *fb, const struct md_ui *ui)
{
    dst=fb;
    if(ui->page==PAUSED && ui->saves.enabled){
        save_sheet(ui);
    }else if (ui->page==PLAYING || ui->page==PAUSED) {
        copy_native(md_core_fb());
        if (ui->page==PAUSED) pause_sheet(ui);
    } else {
        library(ui);
        if (ui->page==CONTROLS) control_sheet();
    }
    if (!ui->show_volume && (ui->notice!=NOTICE_NONE || hub.loading)) {
        const struct label *msg=ui->notice==NOTICE_AUTO?&t_auto_fail:ui->notice==NOTICE_SAVE?&t_nosave:
            ui->notice==NOTICE_LOADING?&t_game_loading:ui->notice==NOTICE_LOAD?&t_error:ui->notice==NOTICE_KEYS?&t_nokeys:&t_muted;
        if(hub.loading){
            char status[48];
            if(ui->page==PAUSED && ui->saves.enabled){
                snprintf(status,sizeof status,tr("读取存档 %u%%","Loading save %u%%"),hub.load_pct);
                int w=text_width(status);
                box(28,89,584,317,14,INK);
                ui_text((WIDTH-w)/2,245,status,MINT);
                return;
            }
            snprintf(status,sizeof status,ui->page==PLAYING?
                     tr("关卡 %.12s %u%%","Level %.12s %u%%"):
                     tr("%.12s %u%%  B 取消","%.12s %u%%  B Cancel"),
                     hub.loading,hub.load_pct);
            int w=text_width(status);
            box((WIDTH-w)/2-12,19,w+24,36,12,INK);
            ui_text((WIDTH-w)/2,37,status,MINT);
            return;
        }
        if(ui->notice==NOTICE_LOAD && *cart_problem()){
            const char *why=diagnostic(cart_problem());
            char memory[48];
            unsigned kb;
            if(hub_english() && sscanf(why,"申请 %u KB 内存失败",&kb)==1){
                snprintf(memory,sizeof memory,diagnostic("申请 %u KB 内存失败"),kb);
                why=memory;
            }
            int w=text_width(why);
            box((WIDTH-w)/2-12,19,w+24,36,12,INK);
            ui_text((WIDTH-w)/2,37,why,HONEY);
            return;
        }
        int width=label_width(msg)+24;
        if(width<182)width=182;
        box((WIDTH-width)/2,19,width,36,12,INK);
        centered(msg,WIDTH/2,37,HONEY);
    }
}

#include "ui/hub_view.inc"
