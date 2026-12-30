#ifdef GA_SD_PACKAGE
#include "cart_audio.h"
#include "ga_assets.h"
#include <string.h>

/* Two loops and seven one-shots. Disk offsets index mono 12 kHz samples,
 * encoded with the package's signed 16-bit expansion table. */
enum { VOICES=CART_VOICES, HALF=2048 };
#include "cart_io.h"
#include <stdlib.h>
#include <limits.h>

static struct cart_file sound;
static struct clip { unsigned id; struct ga_slice range; } *clips;
static unsigned count;
static int16_t expand[256];
static struct {
    struct voice {
        uint64_t pos; /* Q12, including clips longer than 2^20 samples */
        struct ga_slice clip;
        unsigned start,len;
        uint8_t buffer[1024];
    } voices[VOICES];
    int pitch,level,gain;
    unsigned next;
} mix;

static int trigger(unsigned slot,unsigned id)
{
    unsigned lo=0,hi=count;
    while(lo<hi){
        unsigned mid=(lo+hi)/2;
        if(clips[mid].id==id){
            struct voice *v=&mix.voices[slot];
            v->clip=clips[mid].range;
            v->pos=0;
            v->len=0;
            return 1;
        }
        if(clips[mid].id<id)lo=mid+1;
        else hi=mid;
    }
    return 0;
}

int cart_effect(unsigned id)
{
    if(!id || id>INT_MAX-2)return 0;
    unsigned slot=id<=7?id+1:2+mix.next++%(VOICES-2);
    return trigger(slot,id+2);
}

void cart_audio_reset(void)
{
    memset(&mix,0,sizeof mix);
    trigger(0,1);
    trigger(1,2);
}

void cart_audio_close(void)
{
    cart_release(&sound);
    free(clips);
    clips=NULL;
    count=0;
    cart_audio_reset();
}

int cart_audio_load(const char *root)
{
    char magic[8];
    unsigned n=VOICES;
    if(!cart_open(&sound,root,"SOUND.BIN",512*1024) || !cart_copy(&sound,4,magic,8))return 0;
    int old=!memcmp(magic,"CARTSND1",8);
    if(old?sound.size!=4+CART_AUDIO_BYTES:memcmp(magic,"CARTSND2",8)!=0)
        return cart_error("音频格式错误");
    if(!old && !cart_copy(&sound,12,&n,4))return 0;
    unsigned record=old?8:12,start=old?12:16;
    if(sound.size<start+512 || n>(sound.size-start-512)/record)
        return cart_error("音频索引错误");
    unsigned base=start+record*n+512;
    if(!cart_copy(&sound,base-512,expand,512))return 0;
    if(n && !(clips=cart_resize(NULL,0,n*sizeof *clips)))return 0;
    unsigned last=0,total=sound.size-base;
    for(unsigned i=0;i<n;i++){
        struct clip *c=&clips[i];
        c->id=i+1;
        if(!cart_copy(&sound,start+i*record,old?(void *)&c->range:(void *)c,record))return 0;
        if(c->id<=last || c->id>INT_MAX || !c->range.length || c->range.length>total ||
           c->range.start>total-c->range.length)return cart_error("音频索引错误");
        c->range.start+=base;
        last=c->id;
    }
    sound.loading=NULL;
    count=n;
    cart_audio_reset();
    return 1;
}

static inline int value(struct voice *v,unsigned pos)
{
    if(pos-v->start>=v->len){
        unsigned len=v->clip.length-pos;
        if(len>sizeof v->buffer)len=sizeof v->buffer;
        /* A failed card read ends this frame. Do not retry it for every sample. */
        if(*cart_problem() || !cart_copy(&sound,v->clip.start+pos,v->buffer,len))return 0;
        v->start=pos;
        v->len=len;
    }
    return expand[v->buffer[pos-v->start]];
}

static inline int sample(unsigned slot,unsigned step)
{
    struct voice *v=&mix.voices[slot];
    uint64_t p=v->pos,end=(uint64_t)v->clip.length<<12;
    if(p>=end)return 0;
    unsigned k=(unsigned)(p>>12),frac=p&4095u;
    int a=value(v,k);
    int b=k+1<v->clip.length?value(v,k+1):slot<2?value(v,0):0;
    p+=step;
    if(slot<2)while(p>=end)p-=end;
    v->pos=p;
    return a+(((b-a)*(int)frac)>>12);
}

static int ramp(int x,int y,int step)
{
    return x<y-step?x+step : x>y+step?x-step : y;
}

void cart_pcm(int16_t *pcm,unsigned events,unsigned pitch,unsigned gain)
{
    if(!count){memset(pcm,0,800*sizeof *pcm);return;}
    if(pitch>300)pitch=300;
    if(gain>100)gain=100;
    for(unsigned i=2;i<VOICES;i++)if(events&(1u<<(i-2)))trigger(i,i+1);
    int rate=(!pitch?mix.pitch:(int)(pitch*HALF/100));
    if(!mix.pitch)mix.pitch=rate;
    int volume=(int)(gain*256/100);
    for(int j=0;j<400;j++){
        mix.pitch=ramp(mix.pitch,rate,4);
        mix.level=ramp(mix.level,pitch?256:0,1);
        mix.gain=ramp(mix.gain,volume,1);
        int v=sample(0,HALF)*mix.gain;
        if(mix.level)v+=sample(1,(unsigned)mix.pitch)*mix.level;
        v>>=8;
        for(unsigned i=2;i<VOICES;i++)v+=sample(i,HALF);
        int mag=v<0?-v:v;
        if(mag>24000)mag=24000+((mag-24000)>>2);
        if(mag>32000)mag=32000;
        int16_t mono=(int16_t)(v<0?-mag:mag);
        *pcm++=mono;
        *pcm++=mono;
    }
}
#endif
