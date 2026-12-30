/* Only the simulation thread owns this VM. The renderer takes snapshots.
 * SD packages supply Lua source, never bytecode. No host libraries opened. */
#ifdef GA_SD_PACKAGE
#include "gale.h"
#include "ga_sd.h"
#include "ga_assets.h"
#include <lua.h>
#include <lauxlib.h>
#include <stdlib.h>
#include <string.h>

enum { HEAP_LIMIT=384*1024, MAX_SOURCE=64*1024, INIT, STEP, DEMO };
static struct {
    lua_State *L;
    int ref,ok;
    unsigned used,peak;
    GaView frame;
} vm;

static void *bounded_alloc(void *ud,void *ptr,size_t old,size_t size)
{
    (void)ud;
    /* For new objects Lua passes a type tag in old. */
    if(!ptr)old=0;
    if(size>HEAP_LIMIT-vm.used+old)return NULL;
    void *p=NULL;
    if(!size)free(ptr);
    else if(!(p=realloc(ptr,size)))return NULL;
    vm.used=vm.used-old+size;
    if(vm.used>vm.peak)vm.peak=vm.used;
    return p;
}

static void timeout(lua_State *L,lua_Debug *ar)
{
    (void)ar;
    luaL_error(L,"script instruction limit");
}

static int failed(lua_State *L,int rc)
{
    GA_LOG("[gale] Lua failed rc=%d\n",rc);
    lua_settop(L,0);
    vm.ok=0;
    return 0;
}

static int number(lua_State *L,const char *name)
{
    lua_getfield(L,-1,name);
    if(!lua_isinteger(L,-1))return luaL_error(L,"expected integer %s",name);
    int val=(int)lua_tointeger(L,-1);
    lua_pop(L,1);
    return val;
}
static void table(lua_State *L,const char *name)
{
    if(lua_getfield(L,-1,name)!=LUA_TTABLE)luaL_error(L,"expected table %s",name);
}
static void pair(lua_State *L,const char *name,uint8_t out[2])
{
    table(L,name);
    for(int i=0;i<2;i++){
        lua_rawgeti(L,-1,i+1);
        if(!lua_isinteger(L,-1))luaL_error(L,"expected %s pair",name);
        out[i]=(uint8_t)lua_tointeger(L,-1);
        lua_pop(L,1);
    }
    lua_pop(L,1);
}
/* Validate a complete frame before publishing it to the graphics thread. */
static void capture(lua_State *L)
{
    GaView v={0};
    table(L,"view");
#define READ(dst,field) (dst).field=number(L,#field)
#define V(field) READ(v,field)
    V(cam); V(stop); V(shake); V(cut); V(owner); V(counter); V(perfect);
    V(timeout); V(tick); V(score); V(state_age); V(seconds); V(state); V(round);
    V(fx_x); V(fx_y); V(fx_ttl); V(fx_kind); V(fx_dir);
#undef V
    pair(L,"first",v.first);
    pair(L,"lost",v.lost);
    table(L,"f");
    for(int i=0;i<2;i++){
        if(lua_rawgeti(L,-1,i+1)!=LUA_TTABLE)luaL_error(L,"missing fighter");
        GaFighter *f=&v.f[i];
#define F(field) READ(*f,field)
        F(x); F(y); F(face); F(id); F(pose); F(flash); F(hp); F(energy);
        F(combo); F(combo_ttl); F(trail); F(air); F(run); F(guard_low); F(age);
#undef F
        if(v.first[i]>=GA_ROSTER || f->id>=GA_ROSTER || f->pose>GA_FLOORED ||
           f->hp>100 || f->trail>100 || f->energy>100 || (f->face!=1 && f->face!=-1))
            luaL_error(L,"invalid fighter state");
        lua_pop(L,1);
    }
    lua_pop(L,1);
    table(L,"shot");
    for(int i=0;i<2;i++){
        if(lua_rawgeti(L,-1,i+1)!=LUA_TTABLE)luaL_error(L,"missing projectile");
#define S(field) READ(v.shot[i],field)
        S(x); S(y); S(dir); S(kind); S(age); S(hits);
#undef S
        lua_pop(L,1);
    }
#undef READ
    lua_pop(L,2);
    if(v.owner>1 || v.state>GA_DEFEAT || v.seconds>99 || v.fx_ttl>12 || v.cut>25)
        luaL_error(L,"invalid match state");
    vm.frame=v;
}

static int dispatch(lua_State *L)
{
    int action=(int)lua_tointeger(L,1);
    unsigned result=0;
    lua_rawgeti(L,LUA_REGISTRYINDEX,vm.ref);
    lua_getfield(L,-1,action==INIT?"init":action==STEP?"step":"demo");
    if(action!=DEMO)lua_pushvalue(L,2);
    if(action==STEP)lua_pushvalue(L,3);
    lua_call(L,action==INIT?1:action==STEP?2:0,action!=INIT);
    if(action!=INIT){
        if(!lua_isinteger(L,-1))return luaL_error(L,"expected event mask");
        result=(unsigned)lua_tointeger(L,-1);
        lua_pop(L,1);
    }
    if(action!=DEMO)capture(L);
    lua_pushinteger(L,result);
    return 1;
}
static unsigned invoke(int action,unsigned a,unsigned b)
{
    lua_State *L=vm.L;
    if(!vm.ok)return 0;
    lua_pushcfunction(L,dispatch);
    lua_pushinteger(L,action);
    lua_pushinteger(L,a);
    lua_pushinteger(L,b);
    lua_sethook(L,timeout,LUA_MASKCOUNT,100000);
    int rc=lua_pcall(L,3,1,0);
    if(rc!=LUA_OK)return failed(L,rc);
    unsigned result=(unsigned)lua_tointeger(L,-1);
    lua_pop(L,1);
    return result;
}

static int bootstrap(lua_State *L)
{
    lua_pushvalue(L,1);
    lua_call(L,0,1);
    luaL_checktype(L,-1,LUA_TTABLE);
    const char *methods[]={"init","step","demo"};
    for(unsigned i=0;i<3;i++){
        if(lua_getfield(L,-1,methods[i])!=LUA_TFUNCTION)
            return luaL_error(L,"missing %s",methods[i]);
        lua_pop(L,1);
    }
    vm.ref=luaL_ref(L,LUA_REGISTRYINDEX);
    return 0;
}
static void close_vm(void)
{
    if(vm.L)lua_close(vm.L);
    memset(&vm,0,sizeof vm);
}

void ga_lua_close(void)
{
    close_vm();
#ifdef G2_LIBRARY_BANK
    ga_resources_release();
#endif
}

int ga_lua_load(const char *root)
{
    /* The caller has already read the new graphics and audio. */
    close_vm();
    char *src=malloc(MAX_SOURCE);
    if(!src)return 0;
    unsigned size=ga_script_read(root,src,MAX_SOURCE);
    lua_State *L=vm.L=size?lua_newstate(bounded_alloc,NULL):NULL;
    if(!L){free(src);return 0;}
    lua_pushcfunction(L,bootstrap);
    int rc=luaL_loadbufferx(L,src,size,"@MAIN.LUA","t");
    free(src);
    lua_sethook(L,timeout,LUA_MASKCOUNT,200000);
    if(rc==LUA_OK)rc=lua_pcall(L,1,0,0);
    if(rc!=LUA_OK){
        failed(L,rc);
        close_vm();
        return 0;
    }
    vm.ok=1;
    ga_init(GA_DEFAULT_LEAD);
    if(!vm.ok)close_vm();
    return vm.ok;
}
unsigned ga_lua_peak(void){return vm.peak;}
int ga_lua_ok(void){return vm.ok;}
void ga_init(unsigned first){invoke(INIT,first,0);}
unsigned ga_step(unsigned held,unsigned pressed){return invoke(STEP,held,pressed);}
void ga_capture(GaView *v){*v=vm.frame;}
unsigned ga_demo_keys(void){return invoke(DEMO,0,0);}
#endif
