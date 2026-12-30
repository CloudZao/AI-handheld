/* SPDX-License-Identifier: GPL-3.0-or-later
 * Included only by cart.c. The cartridge owns the schema, the host owns the
 * byte format and the files. No Lua source or bytecode is read from a slot. */

int cart_saves(void)
{
    return cart.ready && cart.save_ref>0 && cart.load_ref>0;
}

static int request_checkpoint(lua_State *L)
{
    int ok=cart.stepping && cart_saves();
    if(ok)cart.checkpoint=1;
    lua_pushboolean(L,ok);
    return 1;
}

int cart_checkpoint(void)
{
    int pending=cart.checkpoint;
    cart.checkpoint=0;
    return pending;
}

static int save_name(const char *name,size_t len)
{
    if(!len || len>=sizeof cart.save_id)return 0;
    for(size_t i=0;i<len;i++){
        char c=name[i];
        if(!((c>='a' && c<='z') || (c>='A' && c<='Z') ||
             (c>='0' && c<='9') || c=='_' || c=='-'))return 0;
    }
    memcpy(cart.save_id,name,len);
    cart.save_id[len]=0;
    return 1;
}

/* Invalid optional metadata disables slots without breaking older games. */
static void register_save(lua_State *L)
{
    int spec=lua_gettop(L);
    if(lua_getfield(L,spec,"save")!=LUA_TFUNCTION ||
       lua_getfield(L,spec,"load")!=LUA_TFUNCTION)return;
    int type=lua_getfield(L,spec,"saveId");
    if(type==LUA_TNIL){
        const char *end=cart.root+strlen(cart.root);
        while(end>cart.root && (end[-1]=='/' || end[-1]=='\\'))end--;
        const char *start=end;
        while(start>cart.root && start[-1]!='/' && start[-1]!='\\')start--;
        if(!save_name(start,end-start))return;
    }else{
        if(type!=LUA_TSTRING)return;
        size_t len;
        const char *name=lua_tolstring(L,-1,&len);
        if(!save_name(name,len))return;
    }
    lua_pop(L,1);
    cart.save_version=1;
    if(lua_getfield(L,spec,"saveVersion")!=LUA_TNIL){
        if(!lua_isinteger(L,-1))return;
        lua_Integer version=lua_tointeger(L,-1);
        if(version<1 || version>INT_MAX)return;
        cart.save_version=(unsigned)version;
    }
    lua_pop(L,1);
    cart.load_ref=luaL_ref(L,LUA_REGISTRYINDEX);
    cart.save_ref=luaL_ref(L,LUA_REGISTRYINDEX);
}

/* One root table. Lengths and pair counts are little-endian u16, numbers
 * are signed little-endian i64. Shared tables are copied by value. */
enum { STATE_TABLE=1, STATE_INT, STATE_STR, STATE_FALSE, STATE_TRUE };
enum { STATE_DEPTH=8, STATE_PAIRS=2048 };
struct state_stream {
    uint8_t *data;
    unsigned pos,limit,pairs;
    int ok;
    const void *parents[STATE_DEPTH];
};

static uint8_t *state_take(struct state_stream *s,unsigned n)
{
    if(n>s->limit-s->pos)return NULL;
    s->pos+=n;
    return s->data+(s->pos-n);
}

static int encode_value(lua_State *L,struct state_stream *s,int index,unsigned depth,int key)
{
    int type=lua_type(L,index);
    uint8_t *p;
    if(type==LUA_TSTRING){
        size_t len;
        const char *str=lua_tolstring(L,index,&len);
        if(len>CART_SAVE_MAX || !(p=state_take(s,3+(unsigned)len)))return 0;
        p[0]=STATE_STR;
        p[1]=(uint8_t)len;
        p[2]=(uint8_t)(len>>8);
        memcpy(p+3,str,len);
        return 1;
    }
    if(lua_isinteger(L,index)){
        if(!(p=state_take(s,9)))return 0;
        uint64_t n=(uint64_t)lua_tointeger(L,index);
        p[0]=STATE_INT;
        for(unsigned i=0;i<8;i++){p[i+1]=(uint8_t)n;n>>=8;}
        return 1;
    }
    if(key)return 0;
    if(type==LUA_TBOOLEAN){
        if(!(p=state_take(s,1)))return 0;
        p[0]=lua_toboolean(L,index)?STATE_TRUE:STATE_FALSE;
        return 1;
    }
    if(type!=LUA_TTABLE || depth>=STATE_DEPTH || !(p=state_take(s,3)))return 0;
    const void *table=lua_topointer(L,index);
    for(unsigned i=0;i<depth;i++)if(s->parents[i]==table)return 0;
    s->parents[depth]=table;
    int at=lua_absindex(L,index);
    unsigned count=0;
    lua_pushnil(L);
    while(lua_next(L,at)){
        if(++s->pairs>STATE_PAIRS || !encode_value(L,s,-2,depth+1,1) ||
           !encode_value(L,s,-1,depth+1,0))return 0;
        count++;
        lua_pop(L,1);
    }
    p[0]=STATE_TABLE;
    p[1]=(uint8_t)count;
    p[2]=(uint8_t)(count>>8);
    return 1;
}

static int decode_value(lua_State *L,struct state_stream *s,unsigned depth,int key)
{
    uint8_t *p=state_take(s,1);
    if(!p)return 0;
    unsigned tag=*p;
    if(tag==STATE_INT){
        if(!(p=state_take(s,8)))return 0;
        uint64_t raw=0;
        for(int i=7;i>=0;i--)raw=(raw<<8)|p[i];
        int64_t n=(raw>>63)?-1-(int64_t)~raw:(int64_t)raw;
        if(n<LUA_MININTEGER || n>LUA_MAXINTEGER)return 0;
        lua_pushinteger(L,(lua_Integer)n);
        return 1;
    }
    if(tag==STATE_STR){
        if(!(p=state_take(s,2)))return 0;
        unsigned len=p[0]+(p[1]<<8);
        if(!(p=state_take(s,len)))return 0;
        lua_pushlstring(L,(const char *)p,len);
        return 1;
    }
    if(key)return 0;
    if(tag==STATE_FALSE || tag==STATE_TRUE){
        lua_pushboolean(L,tag==STATE_TRUE);
        return 1;
    }
    if(tag!=STATE_TABLE || depth>=STATE_DEPTH || !(p=state_take(s,2)))return 0;
    unsigned count=p[0]+(p[1]<<8);
    if(count>STATE_PAIRS-s->pairs || count>(s->limit-s->pos)/4)return 0;
    s->pairs+=count;
    lua_createtable(L,0,(int)count);
    int at=lua_gettop(L);
    for(unsigned i=0;i<count;i++){
        if(!decode_value(L,s,depth+1,1))return 0;
        lua_pushvalue(L,-1);
        if(lua_rawget(L,at)!=LUA_TNIL)return 0; /* Duplicate key. */
        lua_pop(L,1);
        if(!decode_value(L,s,depth+1,0))return 0;
        lua_rawset(L,at);
    }
    return 1;
}

/* Both traversal and callbacks allocate Lua objects. Keep all of them
 * inside pcall so even an exhausted heap cannot panic the VM. */
static int collect_state(lua_State *L)
{
    struct state_stream *s=lua_touserdata(L,1);
    luaL_checkstack(L,STATE_DEPTH*2+8,NULL);
    lua_rawgeti(L,LUA_REGISTRYINDEX,cart.save_ref);
    lua_call(L,0,1);
    s->ok=lua_istable(L,-1) && encode_value(L,s,-1,0,0);
    return 0;
}

static int apply_state(lua_State *L)
{
    struct state_stream *s=lua_touserdata(L,1);
    luaL_checkstack(L,STATE_DEPTH*2+8,NULL);
    if(!decode_value(L,s,0,0) || !lua_istable(L,-1) || s->pos!=s->limit)return 0;
    lua_rawgeti(L,LUA_REGISTRYINDEX,cart.ref[INIT]);
    lua_pushinteger(L,1);
    lua_call(L,1,0);
    lua_rawgeti(L,LUA_REGISTRYINDEX,cart.load_ref);
    lua_pushvalue(L,-2);
    lua_call(L,1,1);
    s->ok=lua_isnil(L,-1) || (lua_isboolean(L,-1) && lua_toboolean(L,-1));
    return 0;
}

static int state_call(struct state_stream *s,int restoring)
{
    lua_State *L=cart.L;
    int top=lua_gettop(L);
    cart.quiet=1; /* Never send trial sounds to the live mixer. */
    cart.can_switch=restoring;
    watch(L,restoring?2000:250);
    lua_pushcfunction(L,restoring?apply_state:collect_state);
    lua_pushlightuserdata(L,s);
    int rc=lua_pcall(L,1,0,0);
    lua_settop(L,top);
    cart.can_switch=cart.quiet=0;
    cart_clear();
    if(rc==LUA_ERRMEM)return SAVE_MEMORY;
    if(rc!=LUA_OK || !s->ok)return restoring?SAVE_INVALID:SAVE_FORMAT;
    return SAVE_OK;
}

int cart_slot(unsigned slot)
{
    if(!cart_saves())return SAVE_UNAVAILABLE;
    return save_read(cart.save_id,cart.save_version,slot,NULL,NULL);
}

int cart_erase(unsigned slot)
{
    if(!cart_saves())return SAVE_UNAVAILABLE;
    return save_delete(cart.save_id,slot);
}

void cart_discard(void)
{
    free(cart.snapshot);
    cart.snapshot=NULL;
    cart.snapshot_size=0;
}

/* Encode into separate storage. A rejected checkpoint must leave any
 * queued bytes intact, including the snapshot reserved for an I/O retry. */
static int capture_state(struct state_stream *s)
{
    s->limit=CART_SAVE_MAX;
    s->data=cart_resize(NULL,0,s->limit);
    if(!s->data){cart_clear();return SAVE_MEMORY;}
    int result=state_call(s,0);
    if(result!=SAVE_OK)free(s->data);
    return result;
}

int cart_capture(void)
{
    if(!cart_saves())return SAVE_UNAVAILABLE;
    struct state_stream s={0};
    int result=capture_state(&s);
    if(result!=SAVE_OK)return result;
    cart_discard();
    cart.snapshot=s.data;
    cart.snapshot_size=s.pos;
    return SAVE_OK;
}

int cart_flush(void)
{
    if(!cart_saves() || !cart.snapshot_size)return SAVE_UNAVAILABLE;
    int rc=save_write(cart.save_id,cart.save_version,0,cart.snapshot,cart.snapshot_size);
    if(rc==SAVE_OK)cart_discard();
    return rc;
}

int cart_save(unsigned slot)
{
    if(!cart_saves())return SAVE_UNAVAILABLE;
    if(slot>3)return SAVE_FORMAT;
    struct state_stream s={0};
    int result=capture_state(&s);
    if(result!=SAVE_OK)return result;
    result=save_write(cart.save_id,cart.save_version,slot,s.data,s.pos);
    free(s.data);
    return result;
}

/* Only the active VM may run or close: its allocator and timeout hook use
 * cart. Defer the physical bank switch until script and data both succeed. */
int cart_restore(unsigned slot)
{
    if(!cart_saves())return SAVE_UNAVAILABLE;
    if(slot>3)return SAVE_FORMAT;
    struct state_stream s={0};
    s.data=cart_resize(NULL,0,CART_SAVE_MAX);
    if(!s.data){cart_clear();return SAVE_MEMORY;}
    int result=save_read(cart.save_id,cart.save_version,slot,s.data,&s.limit);
    if(result!=SAVE_OK){free(s.data);return result;}
    if(!s.limit || s.limit>CART_SAVE_MAX || s.data[0]!=STATE_TABLE){
        free(s.data);
        return SAVE_INVALID;
    }

    struct cartridge previous=cart;
    memset(&cart,0,sizeof cart);
    strcpy(cart.root,previous.root);
    cart.quiet=1;
    result=load_script();
    if(result==SAVE_OK){
        if(!cart_saves() || strcmp(cart.save_id,previous.save_id) ||
           cart.save_version!=previous.save_version)result=SAVE_VERSION;
        else result=state_call(&s,1);
    }
    free(s.data);
    if(result!=SAVE_OK){
        close_vm();
        cart=previous;
        cart_clear();
        return result;
    }

    cart.stage=previous.stage;
    if(cart.pending!=cart.stage && !load_stage(cart.pending)){
        /* load_stage closed the trial VM and disturbed the shared banks.
         * If the old card is gone too, cart_ok() must stay false. */
        cart=previous;
        cart_clear();
        load_stage(cart.stage);
        return SAVE_IO;
    }
    struct cartridge replacement=cart;
    cart=previous;
    close_vm();
    cart=replacement;
    cart_audio_reset();
    /* An empty list invalidates an old same-bank frame before first draw. */
    CartList blank;
    cart_draw_begin(&blank);
    cart_draw_begin(NULL);
    return SAVE_OK;
}
