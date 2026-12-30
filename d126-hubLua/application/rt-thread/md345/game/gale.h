/* Gale Arena. Native 640x480 fixed step 60 Hz, one simulation owner. */
#ifndef GAME2D_GALE_H
#define GAME2D_GALE_H
#include <stdint.h>
enum { GA_W=640, GA_H=480, GA_FLOOR=391, GA_MAXHP=100, GA_POWER=100 };
enum { GA_LAN, GA_LI, GA_XIA, GA_FENG, GA_ROSTER, GA_DEFAULT_LEAD=GA_FENG };
enum { GA_LEFT=1, GA_RIGHT=2, GA_UP=4, GA_DOWN=8, GA_A=16, GA_B=32, GA_X=64, GA_Y=128,
       GA_R2=256, GA_RESET=512 };
enum { GA_IDLE,GA_WALK,GA_CROUCH,GA_JUMP,GA_JAB,GA_KICK,GA_HEAVY,GA_SWEEP,GA_GUARD,
       GA_HURT,GA_FALL,GA_SUPER,GA_WIN,GA_CAST,GA_RISE,GA_ROLL,GA_THROW,GA_FLOORED };
enum { GA_INTRO, GA_FIGHT, GA_KO, GA_VICTORY, GA_DEFEAT };
enum { GA_S_SWING=1,GA_S_HIT=2,GA_S_HEAVY=4,GA_S_GUARD=8,GA_S_JUMP=16,GA_S_SUPER=32,
       GA_S_KO=64,GA_S_START=128,GA_S_WIN=256,GA_S_LOSE=512,
       GA_S_CAST=1024,GA_S_RISE=2048,GA_S_ROLL=4096,GA_S_THROW=8192,GA_S_CHARGE=16384 };
typedef struct {
    int16_t x,y;
    int8_t face;
    uint8_t id,pose,flash,hp,energy,combo,combo_ttl;
    uint8_t trail,air,run,guard_low;
    uint16_t age;
} GaFighter;
typedef struct {
    GaFighter f[2];
    struct {int16_t x,y; int8_t dir; uint8_t kind,age,hits;} shot[2];
    int16_t cam;
    uint8_t stop,shake,cut,owner,counter,perfect,timeout;
    uint32_t tick,score;
    uint16_t state_age,seconds;
    uint8_t state,round,first[2],lost[2]; /* first ids, cyclic roster, # eliminated */
    int16_t fx_x,fx_y;
    uint8_t fx_ttl,fx_kind; /* impact, TTL<=12, 1 light/2 heavy/3 guard/4 super */
    int8_t fx_dir; /* attack facing */
} GaView;
void ga_init(unsigned first);
int ga_assets_init(void);
unsigned ga_step(unsigned held,unsigned pressed); /* sound flags */
void ga_capture(GaView *view);
unsigned ga_demo_keys(void);
void ga_actor(uint16_t *p,const GaFighter *f,unsigned tick,int team);
void ga_echo(uint16_t *p,const GaFighter *f,unsigned tick,int color);
void ga_stage(uint16_t *p,unsigned tick,int camera);
void ga_render(const GaView *v,uint16_t *p,int title);
void ga_guide(uint16_t *pixels,unsigned id);
void ga_pcm(int16_t *out,unsigned events,unsigned tick);
#endif
