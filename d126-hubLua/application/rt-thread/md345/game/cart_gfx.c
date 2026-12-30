/* SD image bank and Lua display list. The video thread never calls Lua. */
#ifdef GA_SD_PACKAGE
#include "cart_gfx.h"
#ifdef __riscv
#include <rtconfig.h>
#include "drivers/display/md_ge.h"
#endif
#include "ga_assets.h"
#include "ga_sd.h"
#include <lauxlib.h>
#include <string.h>

#include "cart_io.h"
#include <stdlib.h>
#include <limits.h>

enum { SW=640, SH=480, KEY=0xf81f, BLIT, RECT, STRIP };
struct image { unsigned id; struct cart_texture tex; };
static struct image *images;
static int8_t *opaque;
static struct cart_file pixels;
static unsigned loaded,capacity,previous_count;
static unsigned frame_start;
static const uint16_t *last_frame;
static CartList *output;
static CartCommand *commands;

void cart_gfx_close(void)
{
    cart_release(&pixels);
    free(images);
    free(commands);
    images=NULL;
    opaque=NULL;
    commands=NULL;
    loaded=capacity=previous_count=0;
    last_frame=NULL;
    output=NULL;
}

int cart_gfx_load(const char *root)
{
    cart_gfx_close();
    unsigned header[2];
    if(!cart_open(&pixels,root,"PIXELS.BIN",1536*1024) ||
       !cart_copy(&pixels,4,header,sizeof header))return 0;
    int old=header[0]==0x31585447u;
    unsigned n=header[1],record=old?8:12;
    if((!old && header[0]!=0x32585447u) || !n || n>(pixels.size-12)/record ||
       (old && (n>CART_IMAGES || pixels.size!=12+8*CART_IMAGES+2*CART_PIXELS)))
        return cart_error("图片格式错误");
    unsigned base=12+(old?CART_IMAGES:n)*record;
    if((pixels.size-base)%2)return cart_error("图片格式错误");
    images=cart_resize(NULL,0,n*sizeof *images+(pixels.fp?0:n));
    if(!images)return 0;
    if(!pixels.fp){
        opaque=(int8_t *)(images+n);
        memset(opaque,0,n);
    }
    unsigned last=0,total=(pixels.size-base)/2;
    for(unsigned i=0;i<n;i++){
        struct image *im=&images[i];
        im->id=i+1;
        if(!cart_copy(&pixels,12+i*record,old?(void *)&im->tex:(void *)im,record))return 0;
        struct cart_texture *t=&im->tex;
        unsigned len=(unsigned)t->w*t->h;
        if(im->id<=last || im->id>INT_MAX || !len || len>total || t->offset>total-len)
            return cart_error("图片索引错误");
        t->offset=base+t->offset*2;
        last=im->id;
    }
    pixels.loading=NULL;
    loaded=n;
    return 1;
}

static int image_index(lua_State *L)
{
    lua_Integer id=luaL_checkinteger(L,1);
    unsigned lo=0,hi=loaded;
    while(lo<hi){
        unsigned mid=(lo+hi)/2;
        if(id==images[mid].id)return (int)mid;
        if(id<images[mid].id)hi=mid;
        else lo=mid+1;
    }
    return luaL_error(L,"missing sprite in current stage");
}

/* Include both positions when a sprite moves. STRIP always spans the row. */
static void include_draw(CartList *list,const CartCommand *c)
{
    int x=c->op==STRIP?0:c->x,right=c->op==STRIP?SW:x+c->w;
    if(x<list->left)list->left=x;
    if(c->y<list->top)list->top=c->y;
    if(right>list->right)list->right=right;
    if(c->y+c->h>list->bottom)list->bottom=c->y+c->h;
}

void cart_draw_begin(CartList *list)
{
    if(list){
        *list=(CartList){.commands=commands,.unchanged=previous_count!=0,.left=SW,.top=SH};
    }else if(output){
        if(output->count!=previous_count){
            output->unchanged=0;
            output->left=output->right=0; /* A different list length needs a full redraw. */
        }
        if(!output->unchanged)previous_count=0;
    }
    output=list;
}

static int integer(lua_State *L, int i, int low, int high)
{
    lua_Integer v = luaL_checkinteger(L, i);
    if (v < low || v > high) return luaL_error(L, "draw argument %d out of range", i);
    return (int)v;
}

static int emit(lua_State *L, int op, int x, int y, int w, int h, int arg)
{
    if (!output) return luaL_error(L, "draw outside frame");
    if(output->count==capacity){
        unsigned next=capacity?capacity*2:64;
        if(next<=capacity || next>INT_MAX/sizeof *commands)return luaL_error(L,"draw overflow");
        void *p=cart_resize(commands,capacity*sizeof *commands,next*sizeof *commands);
        if(!p)return luaL_error(L,"draw allocation failed");
        output->commands=commands=p;
        capacity=next;
    }
    /* Compare before overwriting the last list. A bank change resets the count. */
    CartCommand cmd={x, y, w, h, arg, op};
    unsigned at=output->count++;
    if(at<previous_count && memcmp(commands+at,&cmd,sizeof cmd)){
        output->unchanged=0;
        include_draw(output,commands+at);
        include_draw(output,&cmd);
    }
    commands[at]=cmd;
    return 0;
}

static int blit(lua_State *L)
{
    int n = lua_gettop(L);
    if (n != 3 && n != 5) return luaL_error(L, "blit(id,x,y[,w,h])");
    int id = image_index(L);
    int x = integer(L, 2, -32768, 32767);
    int y = integer(L, 3, -32768, 32767);
    int w = n == 5 ? integer(L, 4, 1, 65535) : images[id].tex.w;
    int h = n == 5 ? integer(L, 5, 1, 65535) : images[id].tex.h;
    return emit(L, BLIT, x, y, w, h, id);
}

static int rect(lua_State *L)
{
    if (lua_gettop(L) != 5) return luaL_error(L, "rect(x,y,w,h,rgb565)");
    int x = integer(L, 1, -32768, 32767);
    int y = integer(L, 2, -32768, 32767);
    int w = integer(L, 3, 0, 65535);
    int h = integer(L, 4, 0, 65535);
    int color = integer(L, 5, 0, 65535);
    return emit(L, RECT, x, y, w, h, color);
}

static int strip(lua_State *L)
{
    if (lua_gettop(L) != 5) return luaL_error(L, "strip(id,y,h,center,halfwidth)");
    int id = image_index(L);
    if (images[id].tex.h != 1) return luaL_error(L, "strip needs one row");
    int y = integer(L, 2, -32768, 32767);
    int h = integer(L, 3, 1, 65535);
    int x = integer(L, 4, -32768, 32767);
    int half = integer(L, 5, 1, 32767);
    return emit(L, STRIP, x, y, 2*half, h, id);
}

int cart_gfx_register(lua_State *L)
{
    lua_register(L, "blit", blit);
    lua_register(L, "rect", rect);
    lua_register(L, "strip", strip);
    return 1;
}

/* The target only supports naturally aligned 32-bit stores. */
typedef uint32_t pair_t __attribute__((__may_alias__));
static inline pair_t pair(uint16_t color)
{
    return color | ((uint32_t)color << 16);
}

static inline void fill(uint16_t *dst, int n, uint16_t color)
{
    if (n && ((uintptr_t)dst & 2u)) {
        *dst++ = color;
        --n;
    }
    pair_t *p = (pair_t *)dst;
    uint32_t two = pair(color);
    while (n >= 8) {
        p[0] = p[1] = p[2] = p[3] = two;
        p += 4;
        n -= 8;
    }
    while (n >= 2) {
        *p++ = two;
        n -= 2;
    }
    if (n) *(uint16_t *)p = color;
}

/* Keep the current read window while traversing adjacent pixels. */
struct window { unsigned start,end; const uint16_t *p; struct cart_profile *profile; };
static inline const uint16_t *window_at(struct window *w,unsigned at)
{
    if(at<w->start || at>=w->end){
        unsigned bytes;
        if(pixels.fp && cart_ms()-frame_start>=1000){
            cart_error("画面绘制超时");
            w->p=NULL;
            return NULL;
        }
        unsigned mark=w->profile?cart_us():0;
        w->p=cart_bytes(&pixels,at,&bytes);
        if(w->profile)w->profile->cache_us+=cart_us()-mark;
        if(!w->p)return NULL;
        w->start=at;
        w->end=at+bytes;
    }
    return w->p+(at-w->start)/2;
}

static inline unsigned pixel(struct window *w,unsigned at)
{
    const uint16_t *p=window_at(w,at);
    return p?*p:KEY;
}

static void draw_strip(const CartCommand *c,uint16_t *dst,int h,struct cart_profile *p)
{
    const struct cart_texture *t=&images[c->arg].tex;
    int origin=c->x-c->w/2;
    struct window win={.profile=p};
    for(int x=0;x<SW;){
        unsigned u=x<=origin?0:x>=origin+c->w?t->w-1u:(unsigned)(x-origin)*t->w/c->w;
        unsigned color=pixel(&win,t->offset+2*u);
        if(!win.p)return;
        while(++u<t->w){
            unsigned next=pixel(&win,t->offset+2*u);
            if(!win.p)return;
            if(next!=color)break;
        }
        int end=u==t->w?SW:origin+(int)((u*c->w+t->w-1)/t->w);
        if(end>SW)end=SW;
        if(color!=KEY)for(int k=0;k<h;k++)fill(dst+k*SW+x,end-x,color);
        x=end;
    }
}

/* Integer DDA gives floor((offset + i) * src / dst) even at clipped edges.
 * Per-pixel work is addition and comparison. Reuse the x map for every row. */
struct axis { unsigned at, rem, inc, frac, size; };
static struct axis axis_init(unsigned offset, unsigned src, unsigned dst)
{
    unsigned pos = offset*src;
    return (struct axis){pos/dst, pos%dst, src/dst, src%dst, dst};
}
static inline unsigned next_texel(struct axis *a)
{
    unsigned value = a->at;
    a->at += a->inc;
    a->rem += a->frac;
    if (a->rem >= a->size) {
        a->rem -= a->size;
        ++a->at;
    }
    return value;
}

/* Cache transparency only for resident backgrounds. A clipped draw must
 * never classify the whole texture using just its visible pixels. */
static int solid_image(unsigned id,const uint16_t *src,int w,int h)
{
    if(!src)return 0;
    if(opaque[id])return opaque[id]>0;
    const struct cart_texture *t=&images[id].tex;
    unsigned n=(unsigned)t->w*t->h;
    if(w<128 || h<64 || n>4u*w*h)return 0;
    while(n && src[n-1]!=KEY)--n;
    opaque[id]=n?-1:1;
    return !n;
}

static inline void copy_keyed(uint16_t *out,const uint16_t *row,int w)
{
    for(int j=0;j<w;j++)if(row[j]!=KEY)out[j]=row[j];
}

static inline void copy_mapped(uint16_t *out,const uint16_t *row,const uint16_t *map,
                               int w,unsigned first)
{
    for(int i=0;i<w;i++){
        uint16_t color=row[map[i]-first];
        if(color!=KEY)out[i]=color;
    }
}

static inline void expand_row(uint16_t *dst,const uint16_t *row,int w)
{
    pair_t *out=(pair_t *)dst;
    for(int j=0;j<w/2;j++){
        uint16_t color=row[j];
        if(color!=KEY)out[j]=out[j+SW/2]=pair(color);
    }
}

static void draw_sprite(const CartCommand *c, uint16_t *dst, int x, int y, int w, int h,
                        struct cart_profile *p)
{
    const struct cart_texture *t=&images[c->arg].tex;
    const uint16_t *src=pixels.fp?NULL:(const uint16_t *)(pixels.data+t->offset);
    int solid=solid_image(c->arg,src,w,h);
    int same=c->w==t->w && c->h==t->h;
    if(src && same){
        src+=(unsigned)y*t->w+x;
        if(solid && w==SW && w==t->w){
            memcpy(dst,src,w*h*sizeof *dst);
            return;
        }
        for(int i=0;i<h;i++){
            const uint16_t *row=src+i*t->w;
            uint16_t *out=dst+i*SW;
            if(solid)memcpy(out,row,w*sizeof *out);
            else copy_keyed(out,row,w);
        }
        return;
    }
    int paired=c->w==2*t->w && !((x|w)&1) && !((uintptr_t)dst&2u);
    int twice=paired && c->h==2*t->h && !((y|h)&1);
    /* A complete 2x block takes one source read and two aligned stores. */
    if(src && twice){
        src+=(unsigned)(y/2)*t->w+x/2;
        for(int i=0;i<h;i+=2){
            const uint16_t *row=src+(i/2)*t->w;
            expand_row(dst+i*SW,row,w);
        }
        return;
    }
    /* Consume each span before another page can evict it. A 2x span
     * writes both output rows even if the source row crosses a page. */
    struct window win={.profile=p};
    if(!src && (same || twice)){
        int step=twice?2:1;
        if(twice){x/=2;y/=2;w/=2;}
        unsigned at=t->offset+2*((unsigned)y*t->w+x);
        for(int i=0;i<h;i+=step,at+=2u*t->w){
            uint16_t *out=dst+i*SW;
            for(int j=0;j<w;){
                unsigned pos=at+2*j;
                const uint16_t *row=window_at(&win,pos);
                if(!row)return;
                int n=(win.end-pos)/2;
                if(n>w-j)n=w-j;
                if(twice)expand_row(out+2*j,row,2*n);
                else copy_keyed(out+j,row,n);
                j+=n;
            }
        }
        return;
    }
    uint16_t map[SW];
    struct axis v=axis_init(y,t->h,c->h);
    if(!paired || !solid){
        struct axis u=axis_init(x,t->w,c->w);
        for(int j=0;j<w;j++)map[j]=next_texel(&u);
    }
    unsigned last=UINT_MAX;
    for(int i=0;i<h;i++){
        unsigned sy=next_texel(&v),start=sy*t->w;
        uint16_t *out=dst+i*SW;
        if(solid){
            if(start==last)memcpy(out,out-SW,w*sizeof *out);
            else if(paired){
                const uint16_t *row=src+start+x/2;
                pair_t *pairs=(pair_t *)out;
                for(int j=0;j<w/2;j++)pairs[j]=pair(row[j]);
            }else for(int j=0;j<w;j++)out[j]=src[start+map[j]];
            last=start;
            continue;
        }
        if(src){
            copy_mapped(out,src+start,map,w,0);
            continue;
        }
        /* The x map is monotone. Split only at pages actually sampled.
         * Repeated output rows can share the source, never the background. */
        unsigned at=t->offset+2*start;
        int repeat=i+1<h && v.at==sy;
        for(int j=0;j<w;){
            unsigned first=map[j];
            const uint16_t *row=window_at(&win,at+2*first);
            if(!row)return;
            unsigned limit=(win.end-at)/2;
            int end=w;
            if(map[w-1]>=limit){
                end=j+1;
                while(end<w && map[end]<limit)++end;
            }
            if(c->w==t->w && !repeat)copy_keyed(out+j,row,end-j);
            else if(repeat){
                for(int k=j;k<end;k++){
                    uint16_t color=row[map[k]-first];
                    if(color!=KEY)out[k]=out[k+SW]=color;
                }
            }else copy_mapped(out+j,row,map+j,end-j,first);
            j=end;
        }
        if(repeat){
            next_texel(&v);
            ++i;
        }
    }
}

/* Paged banks can clip a cache-hit replay only with an initial full
 * clear. Never cull earlier paged commands or assume a sprite is opaque. */
static unsigned background(const CartList *list,int *strips)
{
    for(unsigned i=list->count;i;i--){
        const CartCommand *c=&commands[i-1];
        if(c->op==STRIP)*strips=1;
        if(pixels.fp && (i!=1 || c->op!=RECT))continue;
        if(c->x>0 || c->y>0 || c->x+c->w<SW || c->y+c->h<SH)continue;
        if(c->op==RECT)return i;
        if(c->op==BLIT && c->arg<loaded){
            const uint16_t *src=(const uint16_t *)(pixels.data+images[c->arg].tex.offset);
            if(solid_image(c->arg,src,SW,SH))return i;
        }
    }
    return 0;
}

void cart_render(const CartList *list, uint16_t *frame)
{
    if (!loaded || !list || !frame || list->commands!=commands || list->count>capacity) return;
    previous_count=0;
    frame_start=cart_ms();
    struct cart_profile *p=list->profile;
    if(p && !p->samples)p=NULL;
    int strips=0,left=0,top=0,end=SW,limit=SH;
    unsigned reads=pixels.reads,clock=pixels.clock,io=pixels.read_us;
    unsigned base=background(list,&strips),first=base?base-1:0;
    if(base && frame==last_frame && list->right>list->left && list->bottom>list->top){
        if(!strips && list->left>left)left=list->left;
        if(!strips && list->right<end)end=list->right;
        if(list->top>top)top=list->top;
        if(list->bottom<limit)limit=list->bottom;
    }
    if(p){
        p->culled=first;
        p->partial=left || top || end<SW || limit<SH;
    }
    last_frame=NULL;
    for (unsigned i = first; i < list->count; ++i) {
        if(*cart_problem())return;
        if(!(i%16) && cart_ms()-frame_start>=1000){
            cart_error("画面绘制超时");
            return;
        }
        const CartCommand *c = &list->commands[i];
        int y = c->y < top ? top : c->y;
        int bottom = c->y + c->h;
        if (bottom > limit) bottom = limit;
        if (bottom <= y) continue;
        uint16_t *dst = frame + y*SW;
        unsigned mark=p?cart_us():0;
        if (c->op == STRIP) {
            if (c->arg < loaded && c->w) draw_strip(c, dst, bottom-y,p);
        } else {
            int x = c->x < left ? left : c->x;
            int right = c->x + c->w;
            if (right > end) right = end;
            if (right <= x) continue;
            if (c->op == RECT) {
                int w=right-x,h=bottom-y;
#ifdef AIC_GE_NORMAL
                if(w*h<16384 || !md_ge_fill(dst,x,w,h,c->arg))
#endif
                    for(int k=0;k<h;k++)fill(dst+k*SW+x,w,c->arg);
            } else if (c->op == BLIT && c->arg < loaded) {
                draw_sprite(c, dst+x, x-c->x, y-c->y, right-x, bottom-y,p);
            }
        }
        if(p){
            unsigned us=cart_us()-mark;
            if(c->op==RECT)p->fill+=us;
            else {
                const struct cart_texture *t=c->op==BLIT && c->arg<loaded?&images[c->arg].tex:NULL;
                int same=t && c->w==t->w && c->h==t->h;
                if(pixels.fp){
                    p->paged+=us;
                    if(same)p->native+=us;
                    else if(t && c->w==2*t->w && c->h==2*t->h)p->twice+=us;
                }else if(same)p->blit+=us;
                else p->scale+=us;
            }
        }
    }
    /* Count every page read, including frames between timing probes. */
    if(list->profile && pixels.fp){
        unsigned us=pixels.read_us-io;
        list->profile->lookups=pixels.clock-clock;
        list->profile->reads=pixels.reads-reads;
        list->profile->read_us=us;
        if(p)p->cache_us-=us;
    }
    /* A full cache-hit pass proves an identical replay needs no card I/O.
     * Only this renderer reads the pixel bank until the next stage load. */
    if(pixels.reads==reads && !*cart_problem()){
        previous_count=list->count;
        last_frame=frame;
    }
}
#endif
