/* Lantern Quay. RGB565 parallax renderer owned by the video task. The
 * landscape, sliding shop wings and floor are unpacked only on first use. */
#include <stdint.h>
#include <string.h>
#include "gale.h"
#ifdef GA_SD_PACKAGE
#include "ga_assets.h"
#define tiles ga_gfx.tiles
#define ga_edges ga_gfx.edges
#define ga_club ga_gfx.club
#define ga_offset ga_gfx.offset
#define ga_fans ga_gfx.fans
#define EDGE_COUNT ga_gfx.edge_count
#else
#include "ga_stage_data.h"
#define EDGE_COUNT (sizeof ga_edges/sizeof *ga_edges)
#endif

enum { W=GA_W, H=GA_H, SKY_W=720, SHOPS_W=864, DOCK_W=1152, WATER=318,
       SKY_SIZE=SKY_W*WATER, DOCK_SIZE=DOCK_W*(H-WATER) };
#ifndef GA_SD_PACKAGE
static uint16_t tiles[SKY_SIZE+DOCK_SIZE+GA_EDGE_PIXELS] __attribute__((aligned(32)));
#endif
static uint16_t limits[WATER][2];
static int ready;

#ifdef GA_SD_PACKAGE
int ga_stage_bind(void)
{
    ready=0;
    memset(limits,0,sizeof limits);
    if(EDGE_COUNT>sizeof ga_edges/sizeof *ga_edges)return 0;
    unsigned pixels=0;
    for(unsigned i=0;i<EDGE_COUNT;i++){
        const struct ga_edge *s=&ga_edges[i];
        if(s->y>=WATER || s->x+s->n>SHOPS_W)return 0;
        pixels+=s->n;
    }
    if(pixels!=ga_gfx.edge_pixels || pixels+SKY_SIZE+DOCK_SIZE>sizeof tiles/sizeof *tiles)return 0;
    for(unsigned i=0;i<40;i++){
        unsigned at=ga_offset[i];
        for(unsigned row=0;row<102;row++){
            for(;;){
                if(at>=sizeof ga_fans)return 0;
                unsigned tag=ga_fans[at++];
                if(!tag)break;
                if(!(tag&128))at++;
            }
        }
    }
    return 1;
}
#endif
static void prepare(void)
{
#ifndef GA_SD_PACKAGE
    const uint8_t *src=ga_pack;
    uint16_t *dst=tiles;
    while(*src){
        unsigned tag=*src++,count=tag&127;
        if(tag&128){
            uint16_t value=ga_swatch[*src++];
            while(count--)*dst++=value;
        }else{
            while(count--)*dst++=ga_swatch[*src++];
        }
    }
#endif
    /* Skip the part of the sky hidden by each solid storefront. */
    for(int i=0;i<WATER;i++)limits[i][1]=SHOPS_W;
    for(unsigned j=0;j<EDGE_COUNT;j++){
        const struct ga_edge *s=&ga_edges[j];
        if(!s->x)limits[s->y][0]=s->n;
        if(s->x+s->n==SHOPS_W)limits[s->y][1]=s->x;
    }
    ready=1;
}
static inline void put(uint16_t *p,int x,int y,uint16_t c)
{
    if((unsigned)x<W && (unsigned)y<H)p[y*W+x]=c;
}
static inline void line(uint16_t *p,int x,int y,int n,uint16_t c)
{
    if(x<0){n+=x;x=0;}
    if(x+n>W)n=W-x;
    if(n<=0)return;
    uint16_t *dest=p+y*W+x;
    while(n--)*dest++=c;
}
static const int8_t wave[64]={
     0, 1, 2, 2, 3, 4, 4, 5, 6, 6, 7, 7, 7, 8, 8, 8,
     8, 8, 8, 8, 7, 7, 7, 6, 6, 5, 4, 4, 3, 2, 2, 1,
     0,-1,-2,-2,-3,-4,-4,-5,-6,-6,-7,-7,-7,-8,-8,-8,
    -8,-8,-8,-8,-7,-7,-7,-6,-6,-5,-4,-4,-3,-2,-2,-1
};
static void light(uint16_t *p,int x,int y,int size,uint16_t color)
{
    for(int i=1;i<=size;i++){
        put(p,x-i,y,color);put(p,x+i,y,color);
        put(p,x,y-i,color);put(p,x,y+i,color);
    }
    put(p,x,y,0xffdc);
}
static void audience(uint16_t *p,int x,int rev,int frame)
{
    if(x< -38 || x>=W+38)return;
    const uint8_t *q=ga_fans+ga_offset[frame];
    int start=x+(rev?38:-38);
    for(int y=WATER-102;y<WATER;y++){
        int u=start;
        while(*q){
            unsigned tag=*q++;
            int n=tag&127;
            int l=rev?u-n:u;
            u+=rev?-n:n;
            if(!(tag&128))line(p,l,y,n,ga_club[*q++]);
        }
        q++;
    }
}
static void quay(uint16_t *p,int offset,unsigned tick)
{
    /* Anodized metal and wood, just in front of the water. */
    line(p,0,278,W,0x1110);line(p,0,279,W,0x9992);
    line(p,0,280,W,0x41f0);line(p,0,281,W,0x190b);
    line(p,0,282,W,0x190b);line(p,0,283,W,0x18eb);
    line(p,0,305,W,0x110c);line(p,0,306,W,0x416f);
    for(int x=22-offset;x<W+5;x+=84){
        if(x< -5)continue;
        for(int j=276;j<WATER;j++){
            line(p,x-3,j,6,0x18eb);
            line(p,x-1,j,2,0x420e);
        }
        line(p,x-4,275,8,0xb3f0);line(p,x-4,276,8,0x10ed);
        line(p,x-4,277,8,0x5330);
    }
    static const uint8_t phase[]={0,1,3,4,4,4,3,2,1,0,1,2,2,1,0,0};
    static const uint8_t actors[2][8]={{7,6,5,1,3,2,0,4},{1,3,2,0,7,5,4,6}};
    for(int i=0;i<8;i++)for(int rev=0;rev<2;rev++){
        int a=actors[rev][i],base=24+i*43+(i&1)*4;
        int pos=(rev?927-base:base)-offset;
        int f=phase[(tick/(5u+(unsigned)(a%3))+i*3+7*rev)&15];
        audience(p,pos,rev,5*a+f);
    }
}
static void vapor(uint16_t *p,int x,int y,unsigned tick,int sign)
{
    /* Steam from the two kitchens. Blend only short arcs, never the frame. */
    for(unsigned plume=0;plume<3;plume++){
        unsigned phase=tick/2+plume*31;
        for(unsigned t=0;t<33;t++){
            int u=x+sign*((int)plume*6+wave[(phase+2*t)&63]+(int)t/4);
            int n=2+((wave[(phase+3*t)&63]+8)>>2);
            int opacity=(t<7 || t>21)?1:2;
            if((phase+t*2)%43>34)continue;
            for(int j=0;j<n;j++){
                if((unsigned)(u+j)>=W)continue;
                uint16_t *q=p+(y-(int)t)*W+u+j;
                unsigned a=*q,b=0xef5f;
                unsigned rb=(((a&0xf81f)*(16-opacity)+(b&0xf81f)*opacity)>>4)&0xf81f;
                unsigned g=(((a&0x7e0)*(16-opacity)+(b&0x7e0)*opacity)>>4)&0x7e0;
                *q=(uint16_t)(rb|g);
            }
        }
    }
}
void ga_stage(uint16_t *p,unsigned tick,int camera)
{
#ifdef GA_SD_PACKAGE
    if(!ga_assets_init())return;
#endif
    if(!ready)prepare();
    if(camera<0)camera=0;
    if(camera>320)camera=320;
    int far=camera/4,mid=(camera*7+5)/10,near=(camera*9+5)/10;
    for(int y=0;y<WATER;y++){
        int l=(int)limits[y][0]-mid,r=(int)limits[y][1]-mid;
        if(l<0)l=0;
        if(r>W)r=W;
        if(r>l)memcpy(p+y*W+l,tiles+y*SKY_W+far+l,(r-l)*sizeof *p);
    }
    unsigned t=tick%140;
    if(t<24)light(p,438-far,83,t<=10?2:1,0xfd0b);
    for(unsigned i=0;i<37;i++){
        unsigned phase=tick+i*87;
        int u=i%3==0?438:i%3==1?333:375;
        int x=u-far+wave[(phase/4)&63]*(int)(i&3);
        int len=2+wave[(phase/2)&63]/2;
        int y=253+(int)(i*17%24);
        line(p,x,y,len,i%3==1?0xfdb0:0xca11);
    }
    const uint16_t *data=tiles+SKY_SIZE+DOCK_SIZE;
    for(unsigned j=0;j<EDGE_COUNT;j++){
        const struct ga_edge *s=&ga_edges[j];
        int x=s->x-mid,l=x<0?0:x,r=x+s->n;
        if(r>W)r=W;
        if(r>l)memcpy(p+s->y*W+l,data+(l-x),(r-l)*sizeof *p);
        data+=s->n;
    }
    vapor(p,149-mid,247,tick,1);
    vapor(p,821-mid,246,tick+31,-1);
    quay(p,near,tick);
    /* Perspective-correct scroll around a single vanishing point. */
    for(int y=WATER;y<H;y++){
        int sx=256+((camera-160)*(y-224))/(GA_FLOOR-224);
        memcpy(p+y*W,tiles+SKY_SIZE+(y-WATER)*DOCK_W+sx,W*sizeof *p);
    }
    /* Airborne glowing scraps of paper above the market stalls. */
    for(unsigned i=0;i<18;i++){
        unsigned a=tick+i*349;
        int y=88+(int)((a/3)%193);
        int x=(i&1?586:15)+(int)((a/3+i*43)%257)-mid+wave[(a/4)&63];
        int slope=wave[(a/3)&63]>0?1:-1;
        uint16_t c=wave[(a/2)&63]>0?0xfe16:0xd36e;
        put(p,x,y,c);put(p,x+1,y,c);
        if((i&2) && (a&15)>3){
            put(p,x+2,y+slope,c);put(p,x+3,y+slope,c);
        }
    }
}
