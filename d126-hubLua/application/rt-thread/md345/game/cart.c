/* One independent Lua VM per active cartridge. No filesystem or Lua
 * libraries in the script environment. The host owns all slot I/O. */
#ifdef GA_SD_PACKAGE
#include <lua.h>
#include <lauxlib.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <stdio.h>
#include "cart.h"
#include "ga_sd.h"
#include "cart_io.h"
#include <errno.h>
enum { INIT, STEP, DEMO, DRAW, NUM_CALLBACKS };
static const char *const methods[NUM_CALLBACKS]={"init","step","demo","draw"};
static struct cartridge {
    lua_State *L;
    int ref[NUM_CALLBACKS];
    unsigned used,peak,start,timeout;
    int ready,x,score,stage,pending,can_switch;
    int save_ref,load_ref,stepping,checkpoint,quiet;
    unsigned save_version;
    char save_id[64];
    unsigned char *snapshot;
    unsigned snapshot_size;
    char root[216];
} cart;

static int request_checkpoint(lua_State *L);
static void register_save(lua_State *L);

static void *allocate(void *ud,void *p,size_t old,size_t bytes)
{
    (void)ud;
    if(!p)old=0; /* Lua passes an object type tag for brand new allocations. */
    void *q=cart_resize(p,old,bytes);
    if(!q && bytes)return NULL;
    cart.used=cart.used-old+bytes;
    if(cart.used>cart.peak)cart.peak=cart.used;
    return q;
}

static void timeout(lua_State *L,lua_Debug *ar)
{
    (void)ar;
    if(cart_ms()-cart.start>=cart.timeout){
        cart_error("脚本运行超时");
        luaL_error(L,"script timeout");
    }
}

static void watch(lua_State *L,unsigned ms)
{
    cart.start=cart_ms();
    cart.timeout=ms;
    lua_sethook(L,timeout,LUA_MASKCOUNT,4096);
}

struct source { FILE *file; char buf[2048]; unsigned at,total; int bad; };
static const char *read_source(lua_State *L,void *data,size_t *size)
{
    struct source *s=data;
    (void)L;
    *size=fread(s->buf,1,sizeof s->buf,s->file);
    s->at+=*size;
    if(ferror(s->file) || (!*size && s->at!=s->total) || s->at>s->total){
        cart_error("读卡失败");
        s->bad=1;
    }else if(memchr(s->buf,0,*size)){
        cart_error("脚本格式错误");
        s->bad=1;
    }else if(*size && cart_progress && !cart_progress("MAIN.LUA",s->at,s->total)){
        cart_error("已取消加载");
        s->bad=1;
    }
    if(s->bad)*size=0;
    return *size?s->buf:NULL;
}

static int effect(lua_State *L)
{
    lua_Integer n=luaL_checkinteger(L,1);
    if(n<1 || n>INT_MAX-2 || (!cart.quiet && !cart_effect((unsigned)n)))
        return luaL_error(L,"invalid sound id");
    return 0;
}

static void close_vm(void)
{
    cart.ready=0;
    cart_discard();
    if(cart.L)lua_close(cart.L);
    memset(&cart,0,sizeof cart);
}

void cart_close(void)
{
    close_vm();
    cart_gfx_close();
    cart_audio_close();
}

static int stop(const char *where,const char *message)
{
    /* On a script error the previous frame may still be in flight.
     * Leave its backing bank alone until cart_close(). */
    cart_error("游戏脚本错误");
    if(message)GA_LOG("[cart] %s: %s\n",where,message);
    close_vm();
    return 0;
}

/* The Lua error string can contain arbitrary game text. */
static int script_error(const char *where,int rc)
{
    GA_LOG("[cart] %s Lua failed rc=%d\n",where,rc);
    return stop(where,NULL);
}

/* Lua selects a number, never a path. Keep the same VM and reuse both banks. */
static int select_stage(lua_State *L)
{
    lua_Integer n=luaL_checkinteger(L,1);
    if(!cart.can_switch || n<0 || n>INT_MAX)
        return luaL_error(L,"invalid stage or callback");
    cart.pending=(int)n;
    return 0;
}

static int load_stage(int n)
{
    char path[240];
    if(n)snprintf(path,sizeof path,"%s/S%d",cart.root,n);
    const char *root=n?path:cart.root;
    /* Drop both old banks before allocating the next stage's images. */
    cart_audio_close();
    if(!cart_gfx_load(root) || !cart_audio_load(root))
        return stop("stage",cart_problem());
    cart.stage=n;
    return 1;
}

static int bootstrap(lua_State *L)
{
    /* Pin functions once. No table reads or string lookups per tick. */
    (void)cart_gfx_register(L);
    lua_register(L,"stage",select_stage);
    lua_register(L,"sound",effect);
    lua_register(L,"checkpoint",request_checkpoint);
    lua_pushvalue(L,1);
    lua_call(L,0,1);
    luaL_checktype(L,-1,LUA_TTABLE);
    for(unsigned i=0;i<NUM_CALLBACKS;i++){
        if(lua_getfield(L,-1,methods[i])!=LUA_TFUNCTION)
            return luaL_error(L,"missing %s",methods[i]);
        cart.ref[i]=luaL_ref(L,LUA_REGISTRYINDEX);
    }
    register_save(L);
    return 0;
}

/* Can also prepare a replacement VM without touching the active banks. */
static int load_script(void)
{
    struct source src={0};
    char path[240];
    snprintf(path,sizeof path,"%s/MAIN.LUA",cart.root);
    src.file=fopen(path,"rb");
    if(!src.file){
        cart_error(errno==ENOENT || errno==-ENOENT?"文件缺失":"读卡失败");
        return SAVE_IO;
    }
    if(!cart_size(src.file,&src.total)){fclose(src.file);return SAVE_IO;}
    lua_State *L=cart.L=lua_newstate(allocate,NULL);
    if(!L){fclose(src.file);stop("load","VM allocation failed");return SAVE_MEMORY;}
    lua_pushcfunction(L,bootstrap);
    int rc=lua_load(L,read_source,&src,"@MAIN.LUA","t");
    fclose(src.file);
    if(src.bad){stop("load","script read failed");return SAVE_IO;}
    watch(L,2000);
    if(rc==LUA_OK)rc=lua_pcall(L,1,0,0);
    if(rc!=LUA_OK){
        script_error("load",rc);
        return rc==LUA_ERRMEM?SAVE_MEMORY:SAVE_FORMAT;
    }
    cart_clear(); /* Lua may have retried an allocation after collection. */
    cart.ready=1;
    return SAVE_OK;
}

int cart_load(const char *root)
{
    cart_close();
    cart_clear();
    if(!root || strlen(root)>=sizeof cart.root)return stop("load","invalid path");
    strcpy(cart.root,root);
    if(!load_stage(0) || load_script()!=SAVE_OK)return 0;
    cart_init(1);
    if(cart.ready)GA_LOG("[cart] Lua ready, heap peak=%u B\n",cart.peak);
    return cart.ready;
}

static int invoke(int action,unsigned a,unsigned b)
{
    if(!cart.ready)return 0;
    lua_State *L=cart.L;
    int nargs=action==STEP?2:action==DEMO?0:1;
    int nout=action==STEP?5:action==DEMO?1:0;
    lua_rawgeti(L,LUA_REGISTRYINDEX,cart.ref[action]);
    if(nargs>0)lua_pushinteger(L,a);
    if(nargs>1)lua_pushinteger(L,b);
    watch(L,action==INIT?2000:250);
    cart.can_switch=action==INIT || action==STEP;
    cart.stepping=action==STEP;
    if(action==INIT)cart.pending=0;
    int rc=lua_pcall(L,nargs,nout,0);
    cart.stepping=0;
    if(rc!=LUA_OK)return script_error(methods[action],rc);
    cart_clear();
    cart.can_switch=0;
    for(int i=1;i<=nout;i++){
        if(!lua_isinteger(L,i))return stop(methods[action],"expected integer result");
        lua_Integer val=lua_tointeger(L,i);
        if(val<INT_MIN || val>INT_MAX || (i<=3 && val<0))
            return stop(methods[action],"result out of range");
    }
    return cart.pending==cart.stage || load_stage(cart.pending);
}

int cart_ok(void){return cart.ready && !*cart_problem();}
int cart_x(void){return cart.x;}
int cart_score(void){return cart.score;}

void cart_init(int title)
{
    cart_audio_reset();
    cart.checkpoint=0;
    cart.x=cart.score=0;
    invoke(INIT,!!title,0);
}

unsigned cart_demo(void)
{
    if(!invoke(DEMO,0,0))return 0;
    unsigned mask=(unsigned)lua_tointeger(cart.L,1);
    lua_pop(cart.L,1);
    return mask;
}

void cart_step(unsigned held,unsigned pressed,int16_t *pcm)
{
    if(!invoke(STEP,held,pressed)){
        memset(pcm,0,800*sizeof *pcm);
        return;
    }
    lua_State *L=cart.L;
    unsigned events=(unsigned)lua_tointeger(L,1);
    unsigned pitch=(unsigned)lua_tointeger(L,2);
    unsigned gain=(unsigned)lua_tointeger(L,3);
    cart.x=(int)lua_tointeger(L,4);
    cart.score=(int)lua_tointeger(L,5);
    lua_pop(L,5);
    cart_pcm(pcm,events,pitch,gain);
}

void cart_draw(CartList *list,int page)
{
    cart_draw_begin(list);
    if(!invoke(DRAW,(unsigned)page,0))
        cart_draw_begin(list); /* Discard partial commands on error. */
    cart_draw_begin(NULL);
}

#include "cart_state.inc"
#endif
