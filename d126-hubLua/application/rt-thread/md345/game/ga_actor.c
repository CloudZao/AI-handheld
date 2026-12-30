/* Sprite poses are selected in simulation ticks, independent of display rate. */
#include "gale.h"
struct plate { int16_t x,y; uint16_t rows; const uint8_t *stream; };
#ifndef GA_SD_PACKAGE
#include "ga_actor_data.h"
#endif

/* The 24 full-size drawings in each bank use the ground pivot of the
 * corresponding preview. Durations below are simulation ticks (60 Hz).
 * Keep the impact drawings locked to the contact windows in ga_logic.c. */
struct fine_sprite {
    const uint16_t *colors;
    const uint8_t *runs;
    unsigned length;
};
#ifdef GA_SD_PACKAGE
#include "ga_assets.h"
#include "ga_slots.h"
static struct plate plates[SP_NUM];
static struct fine_sprite fine_sprites[72];
#define dyes ga_gfx.dyes
_Static_assert(SP_NUM==80,"plate count");

/* The hot loops below trust their input. Verify row lengths and literal
 * escapes once on load, before constructing native pointers. */
int ga_actor_bind(void)
{
    for(unsigned i=0;i<SP_NUM;i++){
        const struct ga_frame *s=&ga_gfx.frames[i];
        unsigned at=s->start;
        if(at>=sizeof ga_gfx.li || !s->rows || s->rows>GA_H)return 0;
        for(unsigned y=0;y<s->rows;y++){
            if(at+2>sizeof ga_gfx.li)return 0;
            unsigned end=at+2+ga_gfx.li[at+1];
            if(end>sizeof ga_gfx.li)return 0;
            at+=2;
            while(at<end)if(ga_gfx.li[at++]>=192)at++;
            if(at!=end)return 0;
        }
        plates[i]=(struct plate){s->x,s->y,s->rows,ga_gfx.li+s->start};
    }
    for(unsigned i=0;i<72;i++){
        struct ga_slice s=ga_gfx.fine[i];
        if(!s.length || s.start>=sizeof ga_gfx.sprites ||
           s.length>sizeof ga_gfx.sprites-s.start)return 0;
        const uint8_t *src=ga_gfx.sprites+s.start;
        unsigned at=0;
        while(at<s.length){
            if(at+4>s.length || !src[at+3])return 0;
            unsigned n=src[at+3];
            at+=4;
            while(n--){
                if(at>=s.length)return 0;
                if(!src[at++])at+=2;
            }
            if(at>s.length)return 0;
        }
        fine_sprites[i]=(struct fine_sprite){ga_gfx.palettes[i],src,s.length};
    }
    return 1;
}
#else
#include "ga_fine_data.h"

extern int ga_unpack(void *out,unsigned bytes,const void *src,unsigned length);
static int initialized;
int ga_assets_init(void)
{
    if(!initialized)
        initialized=ga_unpack(ga_li_runs,sizeof ga_li_runs,ga_li_z,sizeof ga_li_z) &&
                    ga_unpack(ga_fine_runs,sizeof ga_fine_runs,ga_fine_z,sizeof ga_fine_z);
    return initialized;
}
#endif

static unsigned dagger_pose(const GaFighter *f,unsigned tick)
{
    unsigned a=f->age;
    static const uint8_t rest[]={0,1,2,1,3};
    static const uint8_t steps[]={12,13,14,15,12};
    switch(f->pose){
    case GA_WALK: return steps[(a/(f->run?2:4))%5];
    case GA_CROUCH:return 17;
    case GA_JUMP: return a<4?20:a<15?21:a<31?22:a<42?21:20;
    case GA_JAB: return a<2?5:a<6?6:a<10?7:4;
    case GA_KICK:return a<3?8:a<8?10:a<12?7:5;
    case GA_HEAVY:return a<2?8:a<5?9:a<8?10:a<15?11:a<19?7:8;
    case GA_SWEEP:return a<3?4:a<6?5:a<15?11:a<22?7:17;
    case GA_GUARD:return f->guard_low?17:16;
    case GA_HURT:return a<6?18:19;
    case GA_FALL:return a<9?18:a<18?19:20;
    case GA_FLOORED:return a<6?18:a<13?19:a<27?20:a<32?17:16;
    case GA_CAST:return a<6?4:a<12?9:a<17?10:a<23?11:a<29?7:16;
    case GA_RISE:return a<5?20:a<14?21:a<22?22:a<37?23:a<41?20:17;
    case GA_ROLL:return a<4?4:a<8?13:a<17?14:a<21?15:7;
    case GA_THROW:return a<5?5:a<12?6:a<18?9:a<26?11:a<32?20:17;
    case GA_SUPER:return a<5?4:a<10?14:a<13?5:a<17?6:a<19?9:
                         a<23?10:a<25?5:a<29?6:a<31?9:a<38?11:a<43?7:15;
    case GA_WIN:return a<10?7:a<20?16:12;
    default:return rest[(tick/10)%5];
    }
}

static unsigned fine_pose(const GaFighter *f,unsigned tick)
{
    static const uint8_t walk[]={12,13,14,15,14,13};
    static const uint8_t rest[2][6]={{0,1,3,2,3,1},{0,1,2,3,1,0}};
    unsigned a=f->age;
    int sword=f->id==GA_XIA;
    if(f->id==GA_FENG)return dagger_pose(f,tick);
    switch(f->pose){
    case GA_WALK: return walk[(a/(f->run?3:5))%6];
    case GA_CROUCH:return 17;
    case GA_JUMP:  return a<4?17:a<14?21:a<34?23:a<43?21:17;
    case GA_JAB:   return a<2?5:a<7?6:a<9?5:7;
    case GA_KICK:  if(sword)return a<1?8:a<3?9:a<9?10:a<14?7:12;
                   return a<1?8:a<3?9:a<9?10:a<12?9:a<15?11:12;
    case GA_HEAVY:
        if(sword)return a<2?8:a<5?9:a<8?10:a<15?11:a<19?10:7;
        return a<2?20:a<3?4:a<5?5:a<13?6:a<17?5:7;
    case GA_SWEEP:
        if(sword)return a<2?17:a<4?8:a<6?10:a<16?11:a<21?20:a<25?17:7;
        return a<2?17:a<4?20:a<6?13:a<15?14:a<19?15:a<24?17:12;
    case GA_GUARD: return f->guard_low?17:16;
    case GA_HURT:  return a<6?18:19;
    case GA_FALL:  return a<10?18:a<19?19:17;
    case GA_FLOORED:return a<7?18:a<14?19:a<28?17:a<32?20:16;
    case GA_CAST:  return a<4?17:a<9?(sword?8:4):a<12?(sword?9:5):
                          a<18?(sword?10:6):a<26?(sword?11:5):7;
    case GA_RISE:  return a<3?17:a<6?20:a<9?21:a<23?22:a<35?23:a<40?17:16;
    case GA_ROLL:  return a<3?17:a<7?20:a<16?23:a<21?20:17;
    case GA_THROW: return a<4?4:a<10?5:a<15?20:a<18?21:a<24?(sword?11:6):a<30?17:16;
    case GA_SUPER:
        if(sword)return a<5?8:a<10?9:a<13?5:a<17?6:a<19?9:
                        a<22?10:a<25?11:a<29?6:a<31?9:a<34?10:a<41?11:7;
        return a<5?17:a<9?20:a<13?5:a<21?6:a<26?4:a<32?6:a<39?5:7;
    case GA_WIN:   return a<8?7:a<18?16:sword?2:1;
    default:       return rest[sword][(tick/10)%6];
    }
}
static inline void gleam(uint16_t *p,int x,int y,uint16_t color)
{
    if((unsigned)x<GA_W && (unsigned)y<GA_H)p[y*GA_W+x]=color;
}
static void sword_glint(uint16_t *p,int x,int y,int radius)
{
    for(int i=-radius;i<=radius;i++){
        uint16_t c=i<-radius/2 || i>radius/2?0x7e7f:0xffff;
        gleam(p,x+i,y,c);gleam(p,x,y+i,c);
        if(i>-radius/2 && i<radius/2){
            gleam(p,x+i,y+i,0xdfff);gleam(p,x-i,y+i,0xdfff);
        }
    }
}
/* Quadratic through the sword tips, in 8-bit fixed point. No frame buffers
 * or per-frame trigonometry. Both orientations use the same local path. */
static void sword_trail(uint16_t *p,const GaFighter *f,unsigned k)
{
    int age=f->age;
    if((k==10 || k==11) && !(f->pose==GA_HEAVY && age>=15)){
        int low=k==11;
        int first=low?84:10;
        if(low && f->pose!=GA_SUPER){
            int elapsed=age-(f->pose==GA_SWEEP?6:f->pose==GA_CAST?18:f->pose==GA_THROW?18:8);
            first+=elapsed*25;
        }
        for(int t=first;t<=256;t++){
            int z=256-t;
            int x=(65*z*z+2*(low?200:188)*t*z+(low?185:156)*t*t+32768)>>16;
            int h=(197*z*z+2*(low?167:171)*t*z+(low?10:62)*t*t+32768)>>16;
            int width=((t-first)*z*(low?16:13))>>14;
            for(int u=0;u<=width;u++){
                int j=f->x+f->face*(x-u),y=f->y-h+(u*z>>9);
                uint16_t c=u<2?0xf7ff:u<4?0x977f:u<7?0x3dbe:0x3bba;
                gleam(p,j,y,c);gleam(p,j,y+1,c);
            }
        }
    }else if(k==6){
        for(int n=-2;n<2;n++)for(int j=0;j<64;j++)
            gleam(p,f->x+f->face*(106+j-n*7),f->y-133+n*6,j>52?0xe7ff:0x5e5e);
    }else if(k==22 && age<16){
        for(int j=0;j<108;j++){
            int x=124+j*(108-j)/114;
            gleam(p,f->x+f->face*x,f->y-135-j,0x8f7f);
            gleam(p,f->x+f->face*(x-1),f->y-135-j,0x3dbe);
        }
    }
}
static void dagger_trail(uint16_t *p,const GaFighter *f,unsigned k)
{
    int x=f->x,y=f->y,d=f->face;
    if(k==6 || k==10 || k==11){
        int flat=k==6,low=k==11;
        int x1=flat?-43:low?45:17,h1=flat?92:low?196:215;
        int x2=flat?62:low?146:126,h2=flat?51:low?162:207;
        int x3=flat?161:low?129:133,h3=flat?86:low?57:84;
        int start=flat?72:low?92:36;
        for(int t=start;t<=256;t++){
            int z=256-t;
            int u=(z*z*x1+2*z*t*x2+t*t*x3+32768)>>16;
            int h=(z*z*h1+2*z*t*h2+t*t*h3+32768)>>16;
            int w=(t-start)*z*(flat?9:13)>>14;
            for(int n=0;n<=w;n++){
                uint16_t c=n<2?0xefff:n<4?0x86fd:n<6?0x1694:0x0431;
                gleam(p,x+d*(u-(flat?0:n)),y-h+n/2,c);
            }
        }
    }else if(k==23){
        for(int i=0;i<65;i++)for(int j=0;j<4;j++)
            gleam(p,x+d*(113-i-j),y-4-i+j,j==1?0xbffe:0x05f5);
    }else if(k==14){
        for(int n=0;n<8;n++)for(int j=0;j<43+(n*17)%43;j++)
            gleam(p,x-d*(26+(n*13)%32+j),y-136+n*10+j/14,j<29?0x7f79:0x0cd1);
    }
}
static inline uint16_t tint(uint16_t c,int team,int flash,int dagger)
{
    unsigned r=c>>11,g=(c>>5)&63,b=c&31;
    /* Alternate costume only when two copies of one fighter meet. */
    if(team && dagger && g>r*3 && b>r){unsigned t=r;r=g/2;g=t*2;b=(b+19)/2;}
    else if(team && r>b*2 && g<r){unsigned t=b;b=r;r=t;}
    if(flash){r=(r+31)>>1;g=(g+55)>>1;b=(b+24)>>1;}
    return (r<<11)|(g<<5)|b;
}
static void fine_actor(uint16_t *pixels,const GaFighter *f,unsigned tick,int team,int color)
{
    unsigned k=fine_pose(f,tick);
    int sword=f->id==GA_XIA;
    int dagger=f->id==GA_FENG;
    const struct fine_sprite *s=&fine_sprites[k+24*(dagger?2:sword)];
    const uint8_t *ptr=s->runs,*end=ptr+s->length;
    uint16_t palette[256];
    const uint16_t *pal=s->colors;
    int d=f->face;
    if(color<0){
        if(sword)sword_trail(pixels,f,k);
        if(dagger)dagger_trail(pixels,f,k);
        if(team || f->flash){
            for(int i=0;i<256;i++)palette[i]=tint(pal[i],team,f->flash,dagger);
            pal=palette;
        }
    }
    while(ptr<end){
        int dx=ptr[0]+((ptr[1]&1)<<8)-256;
        int y=f->y-(ptr[2]+((ptr[1]&2)<<7));
        int n=ptr[3],x=f->x+d*dx;
        ptr+=4;
        /* Literal escapes are part of the stream even off screen. */
        int inside=(unsigned)y<GA_H && (unsigned)x<GA_W && (unsigned)(x+(n-1)*d)<GA_W;
        if(inside && color<0){
            uint16_t *row=pixels+y*GA_W;
            do{
                unsigned idx=*ptr++;
                uint16_t c=pal[idx];
                if(!idx){
                    c=ptr[0]|(ptr[1]<<8);ptr+=2;
                    if(team || f->flash)c=tint(c,team,f->flash,dagger);
                }
                row[x]=c;x+=d;
            }while(--n);
        }else{
            do{
                unsigned idx=*ptr++;
                uint16_t c=pal[idx];
                if(!idx){
                    c=ptr[0]|(ptr[1]<<8);ptr+=2;
                    if(team || f->flash)c=tint(c,team,f->flash,dagger);
                }
                gleam(pixels,x,y,color<0?c:(uint16_t)color);x+=d;
            }while(--n);
        }
    }
    if(color<0 && dagger){
        if(k==6)sword_glint(pixels,f->x+d*161,f->y-86,5+(f->age&2));
        if(k==11)sword_glint(pixels,f->x+d*129,f->y-57,5);
        if(k==2 && tick%10<4)sword_glint(pixels,f->x-d*98,f->y-83,4);
    }else if(color<0 && sword){
        if(k==6)sword_glint(pixels,f->x+d*236,f->y-135,5+((f->age&2)?5:0));
        if(k==11 && f->age<19)sword_glint(pixels,f->x+d*185,f->y-9,5);
        if(k==2 && (tick%10)<5)sword_glint(pixels,f->x+d*108,f->y-206,(tick%10)==2?6:3);
    }
}

static int animation(const GaFighter *f,unsigned tick)
{
    unsigned a=f->age;
    switch(f->pose){
    case GA_WALK:   return f->run?SP_run0+(a/2)%8:SP_walk0+(a/4)%8;
    case GA_CROUCH: return a<3?SP_duck0:SP_duck1;
    case GA_JUMP:   return a<13?SP_jump0:a<29?SP_jump1:SP_jump2;
    case GA_JAB:    return a<2?SP_jab0:a<7?SP_jab1:SP_jab2;
    case GA_KICK:   if(f->air)return a<3?SP_jump1:a<11?SP_fly0:SP_jump2;
                    return a<1?SP_kick0:a<3?SP_kick1:a<9?SP_kick2:SP_kick3;
    case GA_HEAVY:  return a<2?SP_wind0:a<4?SP_wind1:a<5?SP_heavy0:
                           a<12?SP_heavy1:a<18?SP_heavy2:SP_heavy3;
    case GA_SWEEP:  if(f->air)return a<5?SP_jump1:a<17?SP_fly1:SP_jump2;
                    return a<6?SP_sweep0:a<16?SP_sweep1:SP_sweep2;
    case GA_GUARD:  return f->guard_low?SP_guard2:SP_guard0+((a/6)&1);
    case GA_HURT:   return a<5?SP_hurt0:SP_hurt1;
    case GA_FALL:   return SP_fall0+(a<24?a/4:5);
    case GA_CAST:   return a<4?SP_wind0:a<9?SP_cast0:a<12?SP_cast1:
                           a<20?SP_cast2:a<28?SP_cast3:SP_heavy3;
    case GA_RISE:   return a<3?SP_duck0:a<5?SP_duck1:a<7?SP_rise0:
                           a<16?SP_rise1:a<23?SP_rise2:a<33?SP_jump1:SP_jump2;
    case GA_ROLL:   return a<2?SP_duck1:a<22?SP_roll0+(a-2)/3:SP_duck0;
    case GA_THROW:  return a<4?SP_jab0:a<11?SP_grab0:a<18?SP_grab1:
                           a<26?SP_grab2:a<32?SP_duck1:SP_duck0;
    case GA_FLOORED:return a<12?SP_fall0+a/3:a<17?SP_fall4:a<23?SP_fall5:
                           a<27?SP_roll5:a<32?SP_duck1:SP_duck0;
    case GA_SUPER:
        if(a<4)return SP_wind0;
        if(a<10)return SP_cast0;
        if(a<13)return SP_dash0;
        if(f->id==2)return a<35?SP_dash1+((a-13)/3)%3:a<40?SP_kick1:SP_kick0;
        return a<22?SP_dash1:a<28?SP_dash2:a<34?SP_dash3:a<38?SP_cast3:SP_heavy3;
    case GA_WIN:    return a<10?SP_win0:SP_win1+((a/11)&1);
    default: {
        static const uint8_t idle[]={0,1,2,3,4,5,5,4,3,2,1,0};
        return SP_idle0+idle[((tick+7*f->id)/(f->id==0?3:4))%12];
    }
    }
}
static void draw_cel(uint16_t *pixels,const GaFighter *f,unsigned tick,int team,int color)
{
    if(!ga_assets_init())return;
    if(f->id!=GA_LI){
        fine_actor(pixels,f,tick,team,color);
        return;
    }
    const struct plate *a=&plates[animation(f,tick)];
    const uint16_t *colors=dyes[2*(team==1)+!!f->flash];
    const uint8_t *r=a->stream;
    const int dir=f->face;
    int y=f->y+a->y;
    /* Each scanline has a transparent margin, compressed length, then
       6-bit palette indices and 2-bit lengths. Long runs have a suffix. */
    for(unsigned j=0;j<a->rows;j++,y++){
        int x=f->x+dir*(a->x+r[0]);
        const uint8_t *end=r+2+r[1];
        r+=2;
        if((unsigned)y>=GA_H){r=end;continue;}
        uint16_t *row=pixels+y*GA_W;
        while(r<end){
            int code=*r++,n=1+(code>>6),index=code&63;
            if(n==4)n+=*r++;
            if(index){
                int left=dir>0?x:x-n+1,right=left+n;
                if(left<0)left=0;
                if(right>GA_W)right=GA_W;
                uint16_t c=color<0?colors[index]:(uint16_t)color;
                for(int i=left;i<right;i++)row[i]=c;
            }
            x+=n*dir;
        }
    }
}
void ga_actor(uint16_t *pixels,const GaFighter *f,unsigned tick,int team)
{
    draw_cel(pixels,f,tick,team,-1);
}
void ga_echo(uint16_t *pixels,const GaFighter *f,unsigned tick,int color)
{
    draw_cel(pixels,f,tick,0,(uint16_t)color);
}
