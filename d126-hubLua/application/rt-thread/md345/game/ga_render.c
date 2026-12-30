/* Original rooftop arena. The renderer never mutates the combat simulation. */
#include "gale.h"
#ifdef GA_SD_PACKAGE
#include "ga_assets.h"
#define GA_UI_IDS
#include "ga_slots.h"
#define art_index ga_gfx.art_index
#define art_color ga_gfx.art_color
#define badge_spans ga_gfx.badge
#define BADGE_COUNT ga_gfx.badge_count
int ga_ui_bind(void)
{
    if(BADGE_COUNT>sizeof badge_spans/sizeof *badge_spans)return 0;
    for(unsigned i=0;i<BADGE_COUNT;i++){
        const struct ga_badge *s=&badge_spans[i];
        if(s->x+146+s->w>GA_W || s->c>=7)return 0;
    }
    unsigned count=sizeof ga_gfx.runs/sizeof *ga_gfx.runs;
    for(unsigned i=0;i<sizeof ga_labels/sizeof *ga_labels;i++){
        const struct ga_mask *m=&ga_gfx.masks[i];
        if(m->w>GA_W || m->h>GA_H || m->start>count || m->count>count-m->start)return 0;
        const struct hd_run *r=ga_gfx.runs+m->start;
        for(unsigned j=0;j<m->count;j++)
            if(r[j].y>=m->h || r[j].x+r[j].len>m->w || r[j].a>16)return 0;
        ga_labels[i]=(struct hd_label){m->w,m->h,m->count,r};
    }
    return 1;
}
#else
#include "ga_labels.h"
#include "ga_portraits.h"
#define BADGE_COUNT (sizeof badge_spans/sizeof *badge_spans)
#endif
enum { W=GA_W,H=GA_H,INK=0x1086,DEEP=0x212b,LINE=0x526f,WHITE=0xffff,ICE=0xb7ff,
       MINT=0x37fc,CYAN=0x04dc,GOLD=0xfe87,AMBER=0xfc45,RED=0xf20a,ROSE=0xfbd1,
       VIOLET=0xd41f,CREAM=0xffb7 };
static inline void span(uint16_t *p,int n,int c)
{
    for(int i=0;i<n;i++)p[i]=(uint16_t)c;
}
static inline void box(uint16_t *p,int x,int y,int w,int h,int c)
{
    if(x<0){w+=x;x=0;}
    if(y<0){h+=y;y=0;}
    if(x+w>W)w=W-x;
    if(y+h>H)h=H-y;
    if(w<=0||h<=0)return;
    for(int j=0;j<h;j++) span(p+(y+j)*W+x,w,c);
}
static void plate(uint16_t *p,int x,int y,int w,int h,int c)
{
    if(w<9 || h<9){box(p,x,y,w,h,c);return;}
    box(p,x,y+4,w,h-8,c);
    for(int i=0;i<4;i++){
        int d=i==0?4:i==1?2:1;
        box(p,x+d,y+i,w-2*d,1,c);
        box(p,x+d,y+h-1-i,w-2*d,1,c);
    }
}
static void label(uint16_t *p,int cx,int cy,const struct hd_label *text,int c)
{
    int x=cx-text->w/2,y=cy-text->h/2;
    if(x<0 || y<0 || x+text->w>W || y+text->h>H)return;
    const struct hd_run *r=text->runs;
    for(int i=0;i<text->n;i++,r++){
        uint16_t *s=p+(y+r->y)*W+x+r->x;
        int a=r->a;
        if(a==16)span(s,r->len,c);
        else {
            unsigned b=16-a,rb=(c&0xf81f)*a,g=(c&0x7e0)*a;
            for(int k=0;k<r->len;k++){
                unsigned q=s[k];
                s[k]=((((q&0xf81f)*b+rb)>>4)&0xf81f)|((((q&0x7e0)*b+g)>>4)&0x7e0);
            }
        }
    }
}
static void digits(uint16_t *p,int x,int cy,unsigned n,int len,int c)
{
    while(len>0){label(p,x+13*--len,cy,nums[n%10],c);n/=10;}
}
static void prompt(uint16_t *p,int x,int y,const struct hd_label *k,const struct hd_label *s,int c)
{
    int w=k->w>16?k->w+12:25;
    plate(p,x,y-12,w,25,c);
    label(p,x+w/2,y,k,INK);
    label(p,x+w+8+s->w/2,y,s,WHITE);
}
static const struct hd_label *const cn[]={&t_lan,&t_li,&t_xia,&t_feng};
static const struct hd_label *const en[]={&t_lanEN,&t_liEN,&t_xiaEN,&t_fengEN};
static const struct hd_label *const skills[]={&t_rush,&t_force,&t_jian,&t_dagger};
static const int accent[]={MINT,GOLD,ROSE,0x5ff4};
static const struct hd_label *const projectile[]={&t_hold,&t_hold,&t_wave,&t_wind};
static const struct hd_label *const lift[]={&t_lift,&t_lift,&t_rise,&t_dive};
static void slash(uint16_t *p,int x,int y,int w,int h,int c)
{
    for(int i=0;i<h;i++)box(p,x+(h/2-i)/3,y+i,w,1,c);
}
static void shadow(uint16_t *p,int x,int y,int r,int color)
{
    for(int j=-8;j<=8;j++){
        int a=r-j*j*r/78;
        box(p,x-a,y+j,2*a,1,color);
    }
}
static const int deep[]={0x02f3,0xeb44,0xa174,0x042f};
static const struct hd_label *const power[]={&t_move1,&t_move2,&t_move3,&t_move4};
static const struct hd_label *const power_en[]={&t_s1,&t_s2,&t_s3,&t_s4};
static int abs_i(int a){return a<0?-a:a;}
static int min_i(int a,int b){return a<b?a:b;}
static int max_i(int a,int b){return a>b?a:b;}
static void text(uint16_t *p,int x,int y,const struct hd_label *t,int color)
{
    label(p,x+1,y+2,t,INK);label(p,x,y,t,color);
}
static void featured(uint16_t *p,int x,int y,const struct hd_label *title,int color)
{
    /* Layer a skewed two-tone arcade wordmark on the live background. */
    const struct hd_run *a=title->runs;
    int w=title->w,h=title->h;
    for(int j=0;j<3;j++){
        for(int i=0;i<title->n;i++){
            const struct hd_run *r=a+i;
            if(r->a<5)continue;
            int u=x-w/2+r->x+(h/2-r->y)/5, v0=y-h/2+r->y;
            if(j==0)box(p,u-3,v0-2,r->len+6,10,INK);
            else if(j==1)box(p,u-1,v0+1,r->len+2,4,RED);
            else box(p,u,v0,r->len,1,r->y<h/2?WHITE:color);
        }
    }
}
enum { ART_W=100, ART_H=132, ART_KEY=255 };
_Static_assert(sizeof art_index==ART_W*ART_H*GA_ROSTER,"one portrait per fighter");
_Static_assert(sizeof art_color==256*GA_ROSTER*sizeof(uint16_t),"one palette per fighter");
static inline uint16_t artwork(int id,int x,int y,int background)
{
    int index=art_index[(ART_H*id+y)*ART_W+x];
    return index==ART_KEY?background:art_color[id*256+index];
}
static void portrait(uint16_t *p,int x,int y,int side,int id,int flip)
{
    int face=id==1?94:76,top=id==1?0:9;
    for(int j=0;j<side;j++){
        int yy=top+face*j/side;
        for(int i=0;i<side;i++){
            int a=(id==1?3:21)+face*i/side;
            p[(y+j)*W+x+(flip?side-1-i:i)]=artwork(id,a,yy,deep[id]);
        }
    }
}
static void select_screen(const GaView *v,uint16_t *p)
{
    int lead=v->first[0],tick=v->tick,hot=accent[lead];
    box(p,0,0,W,H,INK);
    for(int y=0;y<95;y++){
        int a=(tick/2+y*2)%150;
        for(int x=a-90;x<W;x+=150)box(p,x,y,78,1,DEEP);
    }
    static const int paint[]={0,INK,0x92cd,RED,AMBER,WHITE,CREAM};
    for(unsigned i=0;i<BADGE_COUNT;i++)
        span(p+(badge_spans[i].y+1)*W+146+badge_spans[i].x,badge_spans[i].w,paint[badge_spans[i].c]);
    label(p,84,41,&t_title,WHITE);
    label(p,551,41,&t_team,WHITE);
    for(int k=0;k<8;k++){
        slash(p,39+k*13,60,8,8,k==tick/9%8?WHITE:hot);
        slash(p,500+k*13,60,8,8,k==7-tick/9%8?WHITE:hot);
    }
    /* Three numbered cards form the player's squad. Show the unpicked
       fourth fighter as a dimmer, unnumbered alternative. */
    for(int k=0;k<GA_ROSTER;k++){
        int mid=86+k*156,sel=lead==k,col=accent[k],y=sel?96:106;
        int n=(k+GA_ROSTER-lead)%GA_ROSTER;
        int h=sel?270:250;
        int left=k==GA_LI?14:20;
        box(p,mid-76,y-4,152,h+8,sel?col:LINE);
        box(p,mid-74,y-2,148,h+4,INK);
        for(int j=0;j<(h-56)/2;j++){
            uint16_t *q=p+(2*j+y)*W+mid-73;
            for(int a=0;a<73;a++){
                int t=(2*j+a+(sel?tick/4:0))%67;
                int bg=t<2?col:t<10?DEEP:deep[k];
                int c=artwork(k,a+left,j,bg);
                if(n==3)c=(c&0xf7de)>>1;
                else if(!sel)c=((c&0xf7de)>>1)+((c&0xe79c)>>2);
                q[0]=q[1]=q[W]=q[W+1]=c;
                q+=2;
            }
        }
        if(sel){
            int sweep=(tick*5)%460;
            for(int s=0;s<18;s++){
                int i=sweep-s;
                if(i>=0 && i<152)box(p,mid-76+i,y-4,1,3,WHITE);
                if(i>=152 && i<152+h)box(p,mid+73,y+i-152,3,1,WHITE);
            }
        }
        if(n<3){
            slash(p,mid-65,y+7,39,25,INK);
            digits(p,mid-52,y+20,n+1,2,sel?col:WHITE);
        }
        int bottom=y+h;
        box(p,mid-73,bottom-56,146,2,sel?col:LINE);
        slash(p,mid-61,bottom-47,40,39,sel?col:DEEP);
        label(p,mid-41,bottom-27,cn[k],sel?INK:WHITE);
        label(p,mid+23,bottom-40,en[k],col);
        label(p,mid+23,bottom-17,skills[k],WHITE);
    }
    box(p,0,385,640,45,DEEP);
    box(p,0,385,640,1,LINE);
    /* Use the same four shortcuts in the handheld and desktop builds. */
#ifdef GA_DESKTOP
    const struct hd_label *btn[]={&t_Z,&t_A,&t_X,&t_A};
#else
    const struct hd_label *btn[]={&t_A,&t_X,&t_B,&t_X};
#endif
    const struct hd_label *tag[]={projectile[lead],lift[lead],&t_dash,&t_toss};
    for(int i=0;i<4;i++){
        int x=19+i*154;
        for(int a=0;a<7;a++){
            if(i==3){box(p,x+10+a,400+a,3,3,hot);box(p,x+10+a,412-a,3,3,hot);}
            else {box(p,x+a,407+a,3,3,hot);box(p,x+12-a,407+a,3,3,hot);}
        }
        if(i==3)box(p,x,406,17,3,hot);else box(p,x+6,399,3,14,hot);
        prompt(p,x+27,407,btn[i],tag[i],WHITE);
    }
    for(int i=0;i<6;i++){
        slash(p,17+11*i,449,7,16,hot);
        slash(p,559+11*i,449,7,16,hot);
    }
    text(p,219,454,&t_select,WHITE);
#ifdef GA_DESKTOP
    prompt(p,368,454,&t_Z,&t_start,GOLD);
#else
    prompt(p,368,454,&t_A,&t_start,GOLD);
#endif
}
static void clock_digit(uint16_t *p,int x,int y,int n,int c)
{
    static const int bits[]={63,6,91,79,102,109,125,7,127,111};
    int b=bits[n%10];
    if(b&1) box(p,x+2,y,14,4,c);
    if(b&2) box(p,x+14,y+2,4,13,c);
    if(b&4) box(p,x+14,y+17,4,13,c);
    if(b&8) box(p,x+2,y+28,14,4,c);
    if(b&16)box(p,x,y+17,4,13,c);
    if(b&32)box(p,x,y+2,4,13,c);
    if(b&64)box(p,x+2,y+14,14,4,c);
}
static void status(const GaView *v,uint16_t *p)
{
    for(int i=0;i<2;i++){
        const GaFighter *f=v->f+i;
        int x=i?354:78,face=i?562:10,h=2*f->hp,e=2*f->energy;
        int col=i?ROSE:MINT;
        /* A pair of life bars drains towards the portraits. */
        slash(p,x-5,10,213,47,INK);
        box(p,x-2,15,204,22,WHITE);
        box(p,x-1,16,202,20,INK);
        box(p,x,18,200,16,0x490b);
        box(p,x+(i?200-2*f->trail:0),18,2*f->trail,16,RED);
        int pos=x+(i?200-h:0);
        box(p,pos,18,h,16,f->hp>24?GOLD:RED);
        box(p,pos,18,h,4,CREAM);
        box(p,pos,30,h,4,f->hp>24?AMBER:0xb0ea);
        for(int j=1;j<4;j++)box(p,x+50*j,18,1,5,INK);
        box(p,face,9,68,66,INK);
        box(p,face+2,11,64,62,col);
        portrait(p,face+5,13,58,f->id,i);
        label(p,i?520:119,48,en[f->id],WHITE);
        label(p,i?394:240,48,i?&t_two:&t_one,col);
        /* Show the actual reserve order under each portrait. */
        for(int j=1;j<3;j++){
            int xx=face+2+33*(i?2-j:j-1);
            box(p,xx,75,31,30,INK);
            if(j+v->lost[i]<3)portrait(p,xx+2,76,27,(v->first[i]+v->lost[i]+j)%GA_ROSTER,i);
            else for(int a=0;a<17;a++){
                box(p,xx+7+a,80+a,3,2,LINE);box(p,xx+7+a,96-a,3,2,LINE);
            }
        }
        int bx=i?416:24;
        slash(p,bx-5,438,211,27,INK);
        slash(p,bx-2,442,205,19,e==200?GOLD:LINE);
        slash(p,bx,444,200,15,DEEP);
        if(e){
            slash(p,bx+(i?200-e:0),444,e,15,e==200?((v->tick/6)&1?GOLD:AMBER):col);
            slash(p,bx+(i?200-e:0)+2,446,e,2,WHITE);
        }
        for(int k=1;k<4;k++)slash(p,bx+k*50,444,2,16,INK);
        text(p,bx+100,451,e==200?&t_charge:&t_power,WHITE);
        if(f->combo>=2 && f->combo_ttl){
            int u=i?562:77;
            slash(p,u-49,134,100,50,INK);
            clock_digit(p,u-34,143,f->combo/10,WHITE);
            clock_digit(p,u-12,143,f->combo,GOLD);
            label(p,u+27,158,&t_hit,WHITE);
        }
    }
    for(int y=0;y<67;y++){
        int w=40-max_i(0,y-42)/2;
        box(p,320-w,y,w*2,1,GOLD);
        if(y<64)box(p,323-w,y,w*2-6,1,INK);
    }
    label(p,312,12,&t_round,GOLD);
    digits(p,348,12,v->round,1,GOLD);
    int c=v->seconds<=10?RED:WHITE;
    clock_digit(p,299,24,v->seconds/10,c);clock_digit(p,323,24,v->seconds,c);
    slash(p,251,439,138,26,INK);
    label(p,279,452,&t_points,GOLD);
    digits(p,310,452,v->score%100000,5,WHITE);
    if(v->counter && v->state==GA_FIGHT)text(p,320,98,&t_counter,AMBER);
}
static void streak(uint16_t *p,int x,int y,int dx,int dy,int thick,int c)
{
    int len=max_i(abs_i(dx),abs_i(dy));
    if(!len)return;
    int sx=(dx*256)/len,sy=(dy*256)/len;
    for(int j=0;j<len;j++){
        int n=1+thick*(len-j)/len;
        box(p,x+((sx*j)>>8)-n/2,y+((sy*j)>>8)-n/2,n,n,c);
    }
}
static void ellipse(uint16_t *p,int x,int y,int w,int h,int color)
{
    if(w<1 || h<1)return;
    int u=w;
    for(int a=0;a<=h;a++){
        while(u>1 && u*u*h*h>(h*h-a*a)*w*w)--u;
        box(p,x-u,y+a,2*u,1,color);
        if(a)box(p,x-u,y-a,2*u,1,color);
    }
}
static void charge(uint16_t *p,int x,int y,int dir,int id,int big,int phase)
{
    int col=accent[id],edge=deep[id],r=big?41:21;
    if(id==GA_XIA || id==GA_FENG){
        /* Shared projectile type; the owner's blade sets the palette. */
        int jade=id==GA_FENG;
        for(int j=-46;j<=46;j++){
            int bend=j*j/54,w=18-j*j/120;
            int tip=x+dir*(16-bend-j/5);
            int n=1+w/3;
            box(p,tip-(dir>0?w:0),y+j,w+1,1,jade?0x0431:0x3bba);
            box(p,tip-(dir>0?2*n:0),y+j,2*n+1,1,jade?0x1694:0x3dbe);
            box(p,tip-(dir>0?n:0),y+j,n+1,1,jade?0x86fd:0x977f);
            box(p,tip-(dir>0?2:0),y+j,3,1,0xf7ff);
        }
        for(int i=0;i<8;i++){
            int offset=(phase*9+i*11)%55;
            int h=(phase*3+i*35)%69-34;
            box(p,x-dir*(h*h/54+offset+10),y+h,2+(55-offset)/7,1+i%2,i%3?ICE:WHITE);
        }
        return;
    }
    if(id==1){
        for(int i=0;i<8;i++){
            int h=(25+(phase*7+i*31)%52)*(big?2:1);
            streak(p,x+dir*(24-i*9),389,-dir*(h/3),-h,17,edge);
            streak(p,x+dir*(24-i*9),388,-dir*(h/3),-h+10,11,col);
            streak(p,x+dir*(24-i*9),387,-dir*(h/3),-h/2,6,CREAM);
        }
        ellipse(p,x,388,r+27,4,GOLD);
        return;
    }
    for(int k=0;k<10;k++){
        int st=(k*37+phase*9)%78;
        int y0=(k*43+phase*3)%(r*2)-r;
        streak(p,x,y+y0,-dir*(st+r),-y0/2,(k%4)+3,(k&1)?col:edge);
    }
    int rr=r+phase%4;
    ellipse(p,x,y,rr+6,rr+5,edge);
    ellipse(p,x,y,rr+3,rr+1,col);
    ellipse(p,x+dir*4,y,r-4,r-5,WHITE);
    ellipse(p,x-dir*8,y,r-3,r-7,col);
    ellipse(p,x-dir*10,y,r-9,r-12,WHITE);
    for(int k=0;k<8;k++){
        int u=(k*23+phase*11)%93;
        int j=(u/3+r/2)*(k%2?1:-1);
        box(p,x-dir*u,y+j,3,3,WHITE);
    }
}
static void spark(uint16_t *p,const GaView *v)
{
    if(!v->fx_ttl)return;
    const int vx[]={16,11,5,-4,-14,-16,-10,-4,7,14};
    const int vy[]={-3,-11,-16,-12,-7,2,14,17,11,6};
    int t=12-v->fx_ttl,guard=v->fx_kind==3,hot=v->fx_kind==4;
    int x=v->fx_x,y=v->fx_y,large=hot||v->fx_kind==2;
    int c=guard?MINT:hot?ICE:GOLD;
    for(int k=0;k<10;k++){
        int len=17+((k*13)%23)+large*16;
        int dx=vx[k]*v->fx_dir,dy=vy[k];
        int j=len*t/12+3*t;
        int l=(12-t)*len/12;
        int u=x+j*dx/16,w=y+j*dy/16+(t*t/15);
        streak(p,u,w,l*dx/16,l*dy/16,large?9:5,guard?CYAN:hot?VIOLET:RED);
        streak(p,u,w,l*dx/16,l*dy/16,large?6:3,c);
        streak(p,u,w,l*dx/23,l*dy/23,2,WHITE);
    }
    int s=12-t;
    ellipse(p,x,y,s+4,s+4,c);
    ellipse(p,x,y,s,s,WHITE);
}
static void dramatic(uint16_t *p,const GaView *v)
{
    int id=v->f[v->owner].id,side=v->owner;
    int c=accent[id],t=25-v->cut;
    int hw=min_i(66,min_i((t+1)*14,v->cut*14));
    for(int j=-hw;j<=hw;j++){
        int y=154+j;
        int boundary=306-j/2;
        for(int i=0;i<640;i++){
            int z=i<boundary?artwork(id,min_i(99,(i+max_i(0,13-t))*100/boundary),
                                      (id==GA_LI?45:id==GA_XIA?50:id==GA_FENG?52:43)+j/3,deep[id]):
               ((i+2*j+t*25)%79<6?deep[id]:INK);
            p[W*y+(side?639-i:i)]=z;
        }
    }
    box(p,0,152-hw,W,3,c);box(p,0,154+hw,W,3,c);
    if(hw>=50){
        int xx=side?157:482;
        text(p,xx,129,power_en[id],c);
        text(p,xx,167,power[id],WHITE);
    }
}
static void figure(uint16_t *p,const GaFighter *f,unsigned tick,int team)
{
    int x=f->x,y=f->y,d=f->face,a=f->age;
    int c=accent[f->id];
    if((f->pose==GA_SUPER && a>11 && a<34) || f->pose==GA_RISE || f->run || f->pose==GA_ROLL){
        GaFighter echo=*f;
        echo.x=x-16*d;
        if(f->pose==GA_RISE)echo.y+=22;
        ga_echo(p,&echo,tick,deep[f->id]);
        echo.x=x-7*d;echo.y=f->y+(f->pose==GA_RISE?10:0);
        ga_echo(p,&echo,tick,c);
    }
    if(f->pose==GA_CAST && a<12){
        int r=a+6;
        ellipse(p,x+20*d,y-111,r,r,deep[f->id]);
        ellipse(p,x+20*d,y-111,r-3,r-3,c);
    }
    if(f->pose==GA_ROLL || f->run || (f->pose==GA_SUPER && a>9 && a<33)){
        for(int k=0;k<10;k++){
            int n=10+(k*29+tick*6)%68;
            streak(p,x-d*18,y-14-12*k,-d*n,2,3,k%2?c:WHITE);
        }
    }
    ga_actor(p,f,tick,team);
    if(f->id==GA_XIA || f->id==GA_FENG)return; /* Blade trails follow the cel in ga_actor. */
    if((f->pose==GA_SWEEP && a>=6 && a<14) || (f->pose==GA_RISE && a>5 && a<19)){
        int rise=f->pose==GA_RISE;
        for(int k=0;k<22;k++){
            int u=rise?65-k*k/8:126-k*3;
            int r=rise?140+k*5:20+(21-k)*(21-k)/13;
            box(p,x+u*d,y-r,7,6,deep[f->id]);
            box(p,x+u*d,y-r,4,4,c);
        }
    }
}
void ga_render(const GaView *v,uint16_t *p,int title)
{
#ifdef GA_SD_PACKAGE
    if(!ga_assets_init())return;
#endif
    if(title){select_screen(v,p);return;}
    int bump=(v->tick&2?1:-1)*((int)v->shake/2);
    int cam=max_i(0,min_i(320,v->cam-bump));
    ga_stage(p,v->tick,cam);
    if(v->cut || (v->state==GA_KO && v->state_age<9)){
        for(int y=0;y<H;y+=2)span(p+y*W,W,INK);
    }
    GaFighter actors[2]={v->f[0],v->f[1]};
    for(int j=0;j<2;j++){
        GaFighter *f=&actors[j];f->x+=bump;
        int w=(f->id==1?65:94)-max_i(0,(GA_FLOOR-f->y)/4);
        shadow(p,f->x,GA_FLOOR,w,INK);
        if(f->y==GA_FLOOR && (f->run || f->pose==GA_ROLL || f->pose==GA_FALL)){
            for(int k=0;k<7;k++){
                int u=(k*7+v->tick*3)%46;
                box(p,f->x-f->face*(32+u),GA_FLOOR-u/5,6,3,k%2?LINE:0x946f);
            }
        }
    }
    int top=actors[1].pose==GA_SUPER || actors[0].pose==GA_HURT ||
            actors[0].pose==GA_FLOORED || actors[0].pose==GA_FALL;
    for(int k=0;k<2;k++){
        int i=k?top:!top;
        figure(p,actors+i,v->tick,i && actors[0].id==actors[1].id);
    }
    for(int i=0;i<2;i++)if(v->shot[i].kind){
        int kind=v->shot[i].kind;
        charge(p,v->shot[i].x+bump,v->shot[i].y,v->shot[i].dir,v->f[i].id,kind>=4,v->shot[i].age);
    }
    spark(p,v);
    status(v,p);
    if(v->cut){dramatic(p,v);return;}
    if(v->state==GA_INTRO || (v->state==GA_FIGHT && v->state_age<10)){
        int ready=v->state==GA_INTRO && v->state_age<61;
        int x=ready?320-max_i(0,13-(int)v->state_age)*17:320;
        featured(p,x,154,ready?&t_ready:&t_go,ready?ICE:GOLD);
    }else if(v->state==GA_KO){
        featured(p,320,148,v->timeout?&t_time:&t_ko,GOLD);
        if(v->perfect)text(p,320,206,&t_pk,GOLD);
    }else if(v->state==GA_VICTORY || v->state==GA_DEFEAT){
        int won=v->state==GA_VICTORY;
        slash(p,237,96,166,64,INK);
        text(p,320,128,won?&t_win:&t_lose,won?GOLD:ROSE);
        slash(p,235,179,170,39,INK);
#ifdef GA_DESKTOP
        prompt(p,260,198,&t_Z,&t_again,GOLD);
#else
        prompt(p,260,198,&t_A,&t_again,GOLD);
#endif
    }
}

void ga_guide(uint16_t *p,unsigned id)
{
#ifdef GA_SD_PACKAGE
    if(!ga_assets_init())return;
#endif
    for(int i=0;i<W*H;i++)p[i]=(p[i]&0xf7de)>>1;
    plate(p,65,70,510,340,MINT);
    plate(p,65,65,510,340,INK);
    box(p,90,117,460,2,LINE);
    label(p,124,94,cn[id],accent[id]);label(p,193,94,&t_help,WHITE);label(p,458,94,&t_logo,GOLD);
    int knife=id==GA_FENG,sword=id==GA_XIA;
    prompt(p,111,149,&t_A,knife?&t_stab:sword?&t_thrust:&t_jab,MINT);
    prompt(p,225,149,&t_B,knife?&t_quick:sword?&t_cut:&t_kick,MINT);
    prompt(p,339,149,&t_X,knife?&t_drop:sword?&t_cleave:&t_heavy,ROSE);
    prompt(p,453,149,&t_Y,knife||sword?&t_low:&t_sweep,ROSE);
    const struct hd_label *btn[]={&t_A,&t_X,&t_B,&t_X};
    const struct hd_label *tag[]={projectile[id],lift[id],&t_dash,&t_toss};
    for(int i=0;i<4;i++){
        int x=91+i*115;
        for(int a=0;a<7;a++){
            if(i==3){box(p,x+10+a,187+a,3,3,MINT);box(p,x+10+a,199-a,3,3,MINT);}
            else {box(p,x+a,194+a,3,3,MINT);box(p,x+12-a,194+a,3,3,MINT);}
        }
        if(i==3)box(p,x,193,17,3,MINT);else box(p,x+6,186,3,14,MINT);
        prompt(p,x+24,194,btn[i],tag[i],WHITE);
    }
    label(p,150,242,&t_jump,ICE);label(p,264,242,&t_hint,ICE);
    prompt(p,366,242,&t_R2,&t_energy,GOLD);
    box(p,90,270,460,2,LINE);
    prompt(p,113,303,&t_L2,&t_stats,WHITE);
    prompt(p,322,303,&t_R1,&t_pick,ICE);
    slash(p,93,333,452,53,DEEP);
    prompt(p,136,360,&t_A,&t_resume,MINT);
    prompt(p,323,360,&t_B,&t_home,GOLD);
}

