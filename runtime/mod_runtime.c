// Serialized Lua host domain. Source and event data are copied; no engine ABI is exposed.
#include "mod_internal.h"
#include "mod_provider.h"
#include "mod_menu.h"
#include "message_text.h"
#include "mod_native_ui.h"
#include "mod_text.h"
#include "mod_page.h"
#include "mod_game.h"
#include "mod_engine.h"
#include "mod_wasm.h"
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CALL_BUDGET 20000
// The steps one game event gives all the mods that hear it: a base, and a floor per listener that the mods before a
// listener can't take from it (budget_start, hook). A mod that stays within DISPATCH_FLOOR steps never misses an event
// for the others, however many there are; the most one event costs grows by DISPATCH_FLOOR a listener, so 64 mods
// that all hear it cap it at 88000 steps (docs/mod-logic.md, "How many Lua mods"). Each call is charged 100 steps before it starts, so the floor a handler may
// spend is DISPATCH_FLOOR - 100. These are current values, not promises: a script reads them in host.limits.
#define DISPATCH_BASE 24000
#define DISPATCH_FLOOR 1000
#define AUTHOR_HOLD_MS 250   // author mode: the longest an event is held back (author_take)
typedef union { size_t capacity; long double align; void *pointer; } Allocation;
typedef struct {
    struct ModRuntime *runtime;
    ModPackage *package;
    lua_State *L;
    size_t used, peak, attempts, denied;
    ModView view;
    int action_field;
    char action_id[65],action_text[65];unsigned action_wait;ModServiceEvent service_event;
    int refs[6], failed, initialized, phase, instructions, logs;
    int game_refs[MOD_GAME_KINDS];   // api=2: the "game.<event>" handlers (LUA_NOREF: none)
    ModGameEvent game_event;         // the event being delivered (phase 12)
    int game_fault;                  // it stopped in a game event (phase 12): back at the next save load (revive)
    int cut;                         // its call was stopped for the shared budget, within its own share (budget_cut)
    unsigned missed, crowded;        // events it missed for the shared budget; events others missed while it led
    int feats;                       // it declared its feats (host.feats.register)
    uint32_t let_gen; int let_ok;    // mod_game_let_in's answer for it, and the generation it holds for (let_in)
    char needs[48];                  // the first event it listens for that this build doesn't have (newer_note)
    int restart;                     // author mode: its init runs again in a new state (registered_before)
    void *script;                    // run by an engine and not Lua (package->wasm, mod_engine.h): L is NULL and game_refs only say what it hears
    int unknown;                     // names it asked for that its mod.json does not have: the first is in the log
    uint32_t seq_skew[MOD_GAME_KINDS];   // author mode: the seq numbers it was made to skip, per kind (gaps)
    int at_start;                    // it registered a part that lives from start to end (a menu entry, an online add-on)
    int unmade;                      // its library was not there: started again when it is
    int late, too_late;              // started while the game runs; it then tried to register such a part
} ModState;
struct ModRuntime {
    ModPlan *plan;
    ModProviders *providers;
    ModCancelled cancelled;int stopping;
    ModLog log;
    ModState states[MOD_LIMIT];
    int order[MOD_LIMIT], count, aggregate, event_cursor;unsigned service_cursor,lane;
    // The steps one event, action or provider call gives all the mods that hear it (budget_start): the pool, its fair
    // share per listener, the floor kept back for the listeners still to come, and the mod that has used the most.
    int pool, share, reserve, top_used; ModState *top;
    size_t used;           // the bytes of every Lua state together (MOD_MEMORY_TOTAL)
    // Author mode (mod_runtime_author): its random numbers, the event it holds back and until when, and what it did,
    // for the line at the end.
    int author; uint32_t rng; int holding; ModGameEvent held; uint64_t release_ns;
    unsigned shuffled, held_events, restarts, gaps; uint64_t held_ms;
};
static const ModEngine *engine;
void mod_runtime_engine(const ModEngine *wasm) { engine=wasm; }
static unsigned author_seed;
static int author_running;   // the UI thread reads it (__atomic, below)
void mod_runtime_author(unsigned seed) { author_seed=seed; }
int mod_runtime_author_on(void) { return __atomic_load_n(&author_running,__ATOMIC_RELAXED); }
static uint32_t author_roll(ModRuntime *rt,uint32_t below) {   // xorshift32: 0 ..< below
    uint32_t x=rt->rng; x^=x<<13; x^=x>>17; x^=x<<5; rt->rng=x; return below?x%below:0;
}
static void sync_view(ModState *m);
static void retire_native(ModState *m) {
    ModProviderToken token;uint64_t native_owner=(uint64_t)(m->package-m->runtime->plan->mods)+1;
    if(mod_providers_token(m->runtime->providers,native_owner,&token)&&!mod_providers_stop_owner(m->runtime->providers,native_owner,token)) {
        m->runtime->log("providers: fatal owner cleanup failure; Lua state retained");abort();
    }
    sync_view(m);mod_ui_publish(&m->view);
}
static const char *phase_names[]={"state","setup","load","chunk","descriptor","init","event","shutdown","close","settings","action","provider","game"};
static ModState *owner(lua_State *L) { return *(ModState **)lua_getextraspace(L); }
// A mod that faulted: what it registered goes, and the game's questions are answered without it.
static void stopped(ModState *m) { m->failed=1; mod_game_answers_drop(m->package->id); retire_native(m); }
static void message(ModState *m,const char *kind,const char *s,size_t n) {
    char line[512];
    int at=snprintf(line,sizeof line,"mods: %s %s %s: ",m->package->id,kind,phase_names[m->phase]);
    if (n>256) n=256;
    for (size_t i=0;i<n && at<(int)sizeof(line)-1;++i) { unsigned char c=(unsigned char)s[i]; line[at++]=c>=32 && c!=127 ? (char)c : '?'; }
    line[at]=0; m->runtime->log(line);
    if(!strcmp(kind,"error")) {m->view.status=MOD_FAULTED;snprintf(m->view.diagnostic,sizeof m->view.diagnostic,"%s",line);mod_ui_publish(&m->view);}
}
static void fail(ModState *m,const char *s) { message(m,"error",s,strlen(s)); m->game_fault|=m->phase==12; stopped(m); }
static void *allocate(void *context,void *ptr,size_t old,size_t n) {
    ModState *m=context; Allocation *block=ptr?(Allocation *)ptr-1:NULL;
    size_t capacity=block?block->capacity:0; (void)old;
    if (!n) { free(block); m->used-=capacity; m->runtime->used-=capacity; return NULL; }
    if (n<=capacity) return ptr; // Lua requires shrinking requests to succeed.
    ++m->attempts;
#ifdef XCX_MOD_TESTING
    const char *id=getenv("MOD_FAIL_ID"), *phase=getenv("MOD_FAIL_PHASE"), *after=getenv("MOD_FAIL_AFTER");
    if (id && phase && !strcmp(id,m->package->id) && !strcmp(phase,phase_names[m->phase]) && m->attempts>(after?strtoul(after,NULL,10):0)) { ++m->denied; return NULL; }
#endif
    if (n-capacity>MOD_MEMORY_LIMIT-m->used || n-capacity>MOD_MEMORY_TOTAL-m->runtime->used) { ++m->denied; return NULL; }
    Allocation *p=realloc(block,sizeof(*p)+n); if (!p) return NULL;
    p->capacity=n; m->used=m->used-capacity+n; m->runtime->used=m->runtime->used-capacity+n; if (m->used>m->peak) m->peak=m->used;
    return p+1;
}
// Every 100 steps. One call may take CALL_BUDGET steps, and all the mods that hear one event the pool together, less
// the floor kept back for each listener still to come (reserve). When what it may use runs out, the mod running at the
// time is to blame only if it used more than its fair share (budget_start): then it faults, as one past its own
// budget. Otherwise it is cut short without a fault, and the Mods tab says it missed the event and which mod used the
// most (budget_cut).
static void hook(lua_State *L,lua_Debug *ar) {
    (void)ar; ModState *m=owner(L); m->instructions-=100;
    if (m->phase==6 || m->phase>=9) {
        ModRuntime *rt=m->runtime; rt->aggregate-=100;
        if (rt->aggregate<=rt->reserve) {
            int used=CALL_BUDGET-m->instructions;
            if (used<=rt->share) { m->cut=1; luaL_error(L,"cut short: the steps Lua mods share per event ran out"); }
            luaL_error(L,"aggregate dispatch budget exceeded: used %d steps, more than its share (%d) of the %d all mods share per event",used,rt->share,rt->pool);
        }
    }
    if (m->instructions<=0) luaL_error(L,"instruction budget exceeded");
}
static void budget_start(ModRuntime *rt,int listeners) {
    rt->pool=rt->aggregate=DISPATCH_BASE+DISPATCH_FLOOR*(listeners>1?listeners:1); rt->reserve=0;
    rt->share=listeners>1?rt->pool/listeners-100:CALL_BUDGET; rt->top=NULL; rt->top_used=0;
}
// m missed an event (or was cut short) because the mods before it used the shared steps: said on its row in the Mods
// tab and, for the mod that used the most, on that one's row too; the log has the first and every 64th.
static void budget_cut(ModState *m) {
    ModRuntime *rt=m->runtime; ModState *top=rt->top&&rt->top!=m?rt->top:NULL; ++m->missed;
    if (m->view.status!=MOD_FAULTED) {
        if (top) snprintf(m->view.diagnostic,sizeof m->view.diagnostic,"Missed %u event%s: Lua mods share %d steps per event, and %s used the most (%d).",m->missed,m->missed==1?"":"s",rt->pool,top->package->id,rt->top_used);
        else snprintf(m->view.diagnostic,sizeof m->view.diagnostic,"Missed %u event%s: Lua mods share %d steps per event, and the mods before it used them.",m->missed,m->missed==1?"":"s",rt->pool);
        mod_ui_publish(&m->view);
    }
    if (top && !top->failed && top->view.status!=MOD_FAULTED) {
        ++top->crowded;
        snprintf(top->view.diagnostic,sizeof top->view.diagnostic,"Uses the most of the %d steps Lua mods share per event: other mods missed %u event%s.",rt->pool,top->crowded,top->crowded==1?"":"s");
        mod_ui_publish(&top->view);
    }
    if (m->missed==1 || m->missed%64==0) {
        char line[256]; snprintf(line,sizeof line,"mods: %s missed a %s event (%u so far): the mods before it used the %d steps they share per event (most: %s, %d)",m->package->id,m->phase==12?"game":m->phase==6?"host":phase_names[m->phase],m->missed,rt->pool,top?top->package->id:"none",top?rt->top_used:0);
        rt->log(line);
    }
}
static int log_message(lua_State *L) {
    ModState *m=owner(L); size_t n; luaL_checktype(L,1,LUA_TSTRING);
    const char *s=lua_tolstring(L,1,&n); if (n>256) return luaL_error(L,"log exceeds 256 bytes");
    if (m->logs++<16) message(m,"log",s,n); return 0;
}
static void select_fields(lua_State *L,int original,const char *const *names) {
    original=lua_absindex(L,original); lua_newtable(L);
    for (;*names;++names) { lua_getfield(L,original,*names); lua_setfield(L,-2,*names); }
}
static int settings_register(lua_State *L);
static int settings_get(lua_State *L);
static int menu_register(lua_State *L);
static int online_register_addon(lua_State *L);static int native_ui_report(lua_State *L);static int native_ui_toast(lua_State *L);static int native_ui_details_status(lua_State *L);
static int provider_status(lua_State *L);
static int provider_submit(lua_State *L);
static int ui_status(lua_State *L);
static int ui_enable(lua_State *L);
static int feats_register(lua_State *L);static int feats_report_add(lua_State *L);static int feats_report_raise(lua_State *L);
static void newer_note(ModState *m);static int flag_get(lua_State *L);static int value_get(lua_State *L);static int host_has(lua_State *L);static void push_limits(lua_State *L);static int answer_set(lua_State *L);static int action_flag(lua_State *L);static int action_give(lua_State *L);static int action_toast(lua_State *L);static int action_tutorial(lua_State *L);
static void sync_view(ModState *m) {
    ModServiceView v;mod_provider_view(m->runtime->providers,(uint64_t)(m->package-m->runtime->plan->mods)+1,&v);
    m->view.provider_available=v.available;m->view.provider_pending=v.pending;snprintf(m->view.provider_note,sizeof m->view.provider_note,"%s",v.text);
}
static void opaque(char *out,size_t cap,uint64_t generation,uint64_t owner,uint64_t request) {snprintf(out,cap,"%016llx:%016llx:%016llx",(unsigned long long)generation,(unsigned long long)owner,(unsigned long long)request);}
static int setup(lua_State *L) {
    static const char *const base[]={"assert","error","ipairs","next","pairs","select","tonumber","tostring","type","_VERSION",NULL};
    static const char *const strings[]={"byte","char","len","lower","reverse","sub","upper",NULL};
    static const char *const tables[]={"concat","insert","pack","remove","unpack",NULL};
    static const char *const maths[]={"abs","ceil","floor","max","min","sqrt","huge","maxinteger","mininteger","pi","tointeger","type",NULL};
#ifdef XCX_MOD_TESTING
    static const char *const base_meta[]={"assert","error","ipairs","next","pairs","select","tonumber","tostring","type","_VERSION","setmetatable",NULL};
    luaopen_base(L); select_fields(L,-1,getenv("MOD_TEST_METATABLE")?base_meta:base); lua_remove(L,-2); // a test build may give a mod setmetatable, to hand the host a table with an __index
#else
    luaopen_base(L); select_fields(L,-1,base); lua_remove(L,-2);
#endif
    lua_pushvalue(L,-1); lua_setfield(L,-2,"_G"); lua_rawseti(L,LUA_REGISTRYINDEX,LUA_RIDX_GLOBALS);
    luaopen_string(L); select_fields(L,-1,strings); lua_remove(L,-2);
    // String method lookup must use the restricted table too.
    lua_pushliteral(L,""); lua_getmetatable(L,-1); lua_pushvalue(L,-3); lua_setfield(L,-2,"__index"); lua_pop(L,2); lua_setglobal(L,"string");
    luaopen_table(L); select_fields(L,-1,tables); lua_remove(L,-2); lua_setglobal(L,"table");
    luaopen_math(L); select_fields(L,-1,maths); lua_remove(L,-2); lua_setglobal(L,"math");
    lua_newtable(L); lua_pushcfunction(L,log_message); lua_setfield(L,-2,"log");
    lua_newtable(L);lua_pushcfunction(L,settings_register);lua_setfield(L,-2,"register");lua_pushcfunction(L,settings_get);lua_setfield(L,-2,"get");lua_setfield(L,-2,"settings");
    lua_newtable(L);lua_pushcfunction(L,provider_status);lua_setfield(L,-2,"status");lua_pushcfunction(L,provider_submit);lua_setfield(L,-2,"submit");lua_setfield(L,-2,"provider");
    lua_newtable(L);lua_pushcfunction(L,ui_status);lua_setfield(L,-2,"status");lua_pushcfunction(L,ui_enable);lua_setfield(L,-2,"enable");lua_setfield(L,-2,"ui");
    lua_newtable(L);lua_pushcfunction(L,menu_register);lua_setfield(L,-2,"register");lua_setfield(L,-2,"menu");
    lua_newtable(L);lua_pushcfunction(L,native_ui_report);lua_setfield(L,-2,"report");lua_pushcfunction(L,native_ui_details_status);lua_setfield(L,-2,"details_status");lua_pushcfunction(L,native_ui_toast);lua_setfield(L,-2,"toast");lua_setfield(L,-2,"native_ui");
    lua_newtable(L);lua_pushcfunction(L,online_register_addon);lua_setfield(L,-2,"register_addon");lua_setfield(L,-2,"online");
    if(owner(L)->package->api>=2){ // api=2: actions on the game, all checked and queued (mod_game.h), and the package's own flags
        lua_newtable(L);lua_pushcfunction(L,answer_set);lua_setfield(L,-2,"set");lua_setfield(L,-2,"answer");
        lua_newtable(L);lua_pushcfunction(L,action_flag);lua_setfield(L,-2,"flag");lua_pushcfunction(L,action_give);lua_setfield(L,-2,"give");lua_pushcfunction(L,action_toast);lua_setfield(L,-2,"toast");lua_pushcfunction(L,action_tutorial);lua_setfield(L,-2,"tutorial");lua_setfield(L,-2,"action");
        lua_pushcfunction(L,flag_get);lua_setfield(L,-2,"flag");lua_pushcfunction(L,value_get);lua_setfield(L,-2,"value");
        lua_newtable(L);lua_pushcfunction(L,feats_register);lua_setfield(L,-2,"register");lua_pushcfunction(L,feats_report_add);lua_setfield(L,-2,"add");lua_pushcfunction(L,feats_report_raise);lua_setfield(L,-2,"raise");lua_setfield(L,-2,"feats");
        lua_pushcfunction(L,host_has);lua_setfield(L,-2,"has");push_limits(L);lua_setfield(L,-2,"limits");
    }
    lua_pushinteger(L,owner(L)->package->api>=2?2:1); lua_setfield(L,-2,"api"); lua_pushstring(L,owner(L)->package->id); lua_setfield(L,-2,"id"); lua_setglobal(L,"host");
    return 0;
}
static int load(lua_State *L) {
    ModPackage *p=owner(L)->package;
    if (luaL_loadbufferx(L,p->source,p->source_size,p->id,"t")!=LUA_OK) return lua_error(L);
    return 1;
}
static int discover(lua_State *L) {
    ModState *m=owner(L); luaL_checktype(L,1,LUA_TTABLE);
    lua_pushliteral(L,"shutdown"); lua_rawget(L,1); luaL_checktype(L,-1,LUA_TFUNCTION); m->refs[2]=luaL_ref(L,LUA_REGISTRYINDEX);
    lua_pushliteral(L,"init"); lua_rawget(L,1); luaL_checktype(L,-1,LUA_TFUNCTION); m->refs[0]=luaL_ref(L,LUA_REGISTRYINDEX);
    lua_pushliteral(L,"events"); lua_rawget(L,1); luaL_checktype(L,-1,LUA_TTABLE);
    lua_pushnil(L);
    while (lua_next(L,-2)) {
        size_t size=0; const char *name=lua_type(L,-2)==LUA_TSTRING?lua_tolstring(L,-2,&size):NULL;
        int game=name && m->package->api>=2 && size>5 && size<29 && !memcmp(name,"game.",5)?mod_game_kind(name+5):0;
        if (!name || !(game || (size==12 && !memcmp(name,"host.started",12)) || (size==16 && !memcmp(name,"settings.changed",16)) || (size==9 && !memcmp(name,"ui.action",9)) || (size==14 && !memcmp(name,"provider.event",14)))) {
            // api=2: an event of the game's or the host's that a newer build has is a note on the Mods tab, not a
            // rejection; its handler never runs here (host.has tells a script beforehand)
            if (!name || m->package->api<2 || size<=5 || size>=sizeof m->needs || !(!memcmp(name,"game.",5) || !memcmp(name,"host.",5))) return luaL_error(L,"unsupported event name");
            luaL_checktype(L,-1,LUA_TFUNCTION); if (!m->needs[0]) memcpy(m->needs,name,size+1);
            lua_pop(L,1); continue;
        }
        if (game) { luaL_checktype(L,-1,LUA_TFUNCTION); lua_pushvalue(L,-1); m->game_refs[game]=luaL_ref(L,LUA_REGISTRYINDEX); mod_game_want(game); mod_game_want(mod_game_kind("save.loaded")); }
        lua_pop(L,1);
    }
    if (m->needs[0] && !m->restart) { newer_note(m); char line[160]; snprintf(line,sizeof line,"mods: %s listens for %s, which needs a newer build; the rest of it runs",m->package->id,m->needs); m->runtime->log(line); }
    lua_pushliteral(L,"host.started"); lua_rawget(L,-2); luaL_checktype(L,-1,LUA_TFUNCTION); m->refs[1]=luaL_ref(L,LUA_REGISTRYINDEX);
    lua_pushliteral(L,"settings.changed");lua_rawget(L,-2);
    if(!lua_isnil(L,-1)) {luaL_checktype(L,-1,LUA_TFUNCTION);m->refs[3]=luaL_ref(L,LUA_REGISTRYINDEX);} else lua_pop(L,1);
    const char *extra[]={"ui.action","provider.event"};
    for(int i=0;i<2;++i){lua_pushstring(L,extra[i]);lua_rawget(L,-2);if(!lua_isnil(L,-1)){luaL_checktype(L,-1,LUA_TFUNCTION);m->refs[4+i]=luaL_ref(L,LUA_REGISTRYINDEX);}else lua_pop(L,1);}
    return 0;
}
// The event's number as the mod sees it: author mode skips some.
static uint32_t event_seq(ModState *m,const ModGameEvent *e) {
    if(m->runtime->author&&author_roll(m->runtime,4)==0){uint32_t skip=1+author_roll(m->runtime,3);m->seq_skew[e->kind]+=skip;m->runtime->gaps+=skip;}
    return e->seq+m->seq_skew[e->kind];
}
static int invoke(lua_State *L) {
    ModState *m=owner(L);
    if(m->phase==12){ // a game event: its handler gets a table of the event's name and fields
        ModGameEvent *e=&m->game_event;lua_rawgeti(L,LUA_REGISTRYINDEX,m->game_refs[e->kind]);lua_newtable(L);
        lua_pushstring(L,e->name);lua_setfield(L,-2,"name");
        lua_pushinteger(L,event_seq(m,e));lua_setfield(L,-2,"seq");lua_pushinteger(L,(lua_Integer)(e->fired_ns/1000000u));lua_setfield(L,-2,"time");
        for(int i=0;i<e->n;++i){lua_pushinteger(L,e->value[i]);lua_setfield(L,-2,e->field[i]);}
        char saved[32];if(e->kind==mod_game_kind("save.loaded")&&mod_game_saved_version(m->package->id,saved,sizeof saved)){lua_pushstring(L,saved);lua_setfield(L,-2,"saved_version");}
        lua_call(L,1,0);return 0;
    }
    int slot=m->phase==5?0:m->phase==6?1:m->phase==9?3:m->phase==10?4:m->phase==11?5:2;
    lua_rawgeti(L,LUA_REGISTRYINDEX,m->refs[slot]);
    if (slot==1) { lua_newtable(L); lua_newtable(L);lua_pushcfunction(L,menu_register);lua_setfield(L,-2,"register");lua_setfield(L,-2,"menu");
    lua_newtable(L);lua_pushcfunction(L,online_register_addon);lua_setfield(L,-2,"register_addon");lua_setfield(L,-2,"online");
    lua_pushinteger(L,1); lua_setfield(L,-2,"api"); lua_pushliteral(L,"startup"); lua_setfield(L,-2,"phase"); }
    if(slot==3) {
        ModField *f=&m->view.fields[m->action_field];lua_newtable(L);
        lua_pushstring(L,m->view.page_id);lua_setfield(L,-2,"page");lua_pushstring(L,f->id);lua_setfield(L,-2,"field");
        if(f->type==MOD_BOOL)lua_pushboolean(L,f->value);else if(f->type==MOD_ENUM)lua_pushstring(L,f->options[f->value].id);else lua_pushinteger(L,f->value);
        lua_setfield(L,-2,"value");
    }
    if(slot==4){lua_newtable(L);lua_pushstring(L,m->action_id);lua_setfield(L,-2,"action");
        if(m->action_wait){lua_pushinteger(L,m->action_wait);lua_setfield(L,-2,"wait");}
        if(m->action_text[0]){lua_pushstring(L,m->action_text);lua_setfield(L,-2,"text");}} // a card action: the number of the wait it answers
    if(slot==5){ModServiceEvent *e=&m->service_event;lua_newtable(L);char handle[64];opaque(handle,sizeof handle,e->terminal?e->result.generation:e->status.generation,e->terminal?e->result.owner:e->status.owner,0);lua_pushstring(L,handle);lua_setfield(L,-2,"handle");lua_pushstring(L,e->terminal?"result":"status");lua_setfield(L,-2,"kind");
        if(e->terminal){char request[64];opaque(request,sizeof request,e->result.generation,e->result.owner,e->result.request);lua_pushstring(L,request);lua_setfield(L,-2,"request");lua_pushstring(L,e->result.result==XMP_OK?"ok":e->result.result==XMP_INVALID?"rejected":"failed");lua_setfield(L,-2,"result");lua_pushstring(L,e->result.message);lua_setfield(L,-2,"message");}
        else{lua_pushstring(L,e->status.text);lua_setfield(L,-2,"message");}
    }
    lua_call(L,slot==1 || slot==3 || slot==4 || slot==5,0); return 0;
}
static int call(ModState *m,lua_CFunction fn,int args,int results,int phase) {
    m->phase=phase; m->instructions=CALL_BUDGET; m->attempts=m->denied=0;
    // Zero-upvalue C functions don't allocate. Arguments are prepared inside the trampoline.
    if (fn) { lua_pushcfunction(m->L,fn); if (args) lua_insert(m->L,-1-args); }
    lua_sethook(m->L,hook,LUA_MASKCOUNT,100);
    int status=lua_pcall(m->L,args,results,0); lua_sethook(m->L,NULL,0,0);
    int used=CALL_BUDGET-m->instructions; if (used>m->runtime->top_used && !m->cut) { m->runtime->top_used=used; m->runtime->top=m; }
    if (m->cut) { m->cut=0; if (status!=LUA_OK) lua_pop(m->L,1); else if (results) lua_pop(m->L,results); budget_cut(m); return 0; }
    if (status!=LUA_OK) {
        size_t n=0; const char *s=lua_type(m->L,-1)==LUA_TSTRING?lua_tolstring(m->L,-1,&n):NULL;
        message(m,"error",s?s:"non-string error",s?n:16); m->game_fault|=phase==12; lua_pop(m->L,1); stopped(m);
    }
#ifdef XCX_MOD_TESTING
    char line[160]; snprintf(line,sizeof line,"alloc %s %s attempts=%zu denied=%zu",m->package->id,phase_names[phase],m->attempts,m->denied); m->runtime->log(line);
#endif
    return status==LUA_OK;
}
// ---- A mod run by an engine: the same phases, faults and lines as Lua's, with steps of its own (mod_wasm.h) instead of the pool
static int engine_failed(ModState *m,const char *why) { fail(m,why); return 0; }
static int engine_call(ModState *m,int phase) {
    const int on=phase==5?MOD_ON_INIT:phase==6?MOD_ON_STARTED:phase==9?MOD_ON_SETTINGS:MOD_ON_GAME+m->game_event.kind;
    char why[200]; m->phase=phase;
    if (!engine->hears(m->script,on)) return 1;
    const ModGameEvent *e=phase==12?&m->game_event:NULL;
    const int ok=engine->call(m->script,on,e,e?event_seq(m,e):0,why,sizeof why);
    const size_t now=engine->memory(m->script); if (now>m->peak) m->peak=now;
    return ok?1:engine_failed(m,why);
}
static int engine_start(ModState *m) {   // its script from the beginning, up to the end of init
    char why[200]; m->phase=3;
    return engine->start(m->script,why,sizeof why)?engine_call(m,5):engine_failed(m,why);
}
static const char *host_ask(void *mod,const WasmModAsk *k,uint32_t *out);
int mod_runtime_made(const ModPackage *p) { return p->wasm && engine ? engine->made(p) : 1; }
static int engine_open(ModState *m) {
    char why[200]="this build does not run .wasm scripts"; m->phase=2;
    if (engine) m->script=engine->open(m->package,host_ask,m,why,sizeof why);
    if (!m->script) { m->unmade=mod_runtime_made(m->package)<=0; return engine_failed(m,why); }
    for (int k=1;k<MOD_GAME_KINDS;++k) if (engine->hears(m->script,MOD_ON_GAME+k)) { m->game_refs[k]=0; mod_game_want(k); }
    mod_game_want(mod_game_kind("save.loaded"));   // where a stopped one starts again
    if (engine_start(m)) return 1;
    engine->close(m->script); m->script=NULL; return 0;   // off until the game restarts: another mod may have the same file
}
static int unavailable(ModRuntime *rt,ModState *m) {
    for (int i=0;i<rt->plan->count;++i) if (mod_set_has(&m->package->dependencies,i) && (!rt->states[i].initialized || rt->states[i].failed)) return 1;
    return 0;
}
static void no_refs(ModState *m) {
    for (int r=0;r<6;++r) m->refs[r]=LUA_NOREF;
    for (int r=0;r<MOD_GAME_KINDS;++r) m->game_refs[r]=LUA_NOREF;
}
// The view and handlers of a package about to start (runtime, package and failed are set).
static void state_reset(ModState *m) {
    snprintf(m->view.id,sizeof m->view.id,"%s",m->package->id);snprintf(m->view.version,sizeof m->view.version,"%s",m->package->version);
    snprintf(m->view.name,sizeof m->view.name,"%s",m->package->name[0]?m->package->name:m->package->id);
    m->view.status=m->failed?MOD_INCOMPATIBLE:MOD_STARTING; m->view.at_start=!m->package->in_play;
    no_refs(m);
}
// Its script from the first line to the end of init. 1: ready, and the Mods tab shows it.
static void feats_drop(ModState *m) { if (m->feats) mod_game_feats_drop(m->package->id),m->feats=0; }   // its records stay with the save
static int state_open(ModState *m) {
    int ok;
    if (m->package->wasm) ok=engine_open(m);
    else {
        m->L=lua_newstate(allocate,m,0);
#ifdef XCX_MOD_TESTING
        char state_line[160]; snprintf(state_line,sizeof state_line,"alloc %s state attempts=%zu denied=%zu",m->package->id,m->attempts,m->denied); m->runtime->log(state_line);
#endif
        if (!m->L) { fail(m,"state allocation failed"); return 0; }
        *(ModState **)lua_getextraspace(m->L)=m;
        ok=call(m,setup,0,0,1) && call(m,load,0,1,2) && call(m,NULL,0,1,3) && call(m,discover,1,0,4) && call(m,invoke,0,0,5);
    }
    if (!ok) { feats_drop(m); return 0; }   // it may have declared them before it failed
    m->initialized=1; m->view.status=MOD_LOADED; m->view.at_start|=m->at_start; sync_view(m); mod_ui_publish(&m->view);
    message(m,"ready",m->package->version,strlen(m->package->version));
    return 1;
}
// Its shutdown handler, then everything its script holds.
static void state_close(ModState *m) {
    m->initialized=0;
    if (m->L) {
        if (m->refs[2]!=LUA_NOREF) call(m,invoke,0,0,7);
        m->phase=8; m->attempts=m->denied=0; lua_close(m->L); m->L=NULL;
    }
    if (m->script) { engine->close(m->script); m->script=NULL; }
    no_refs(m);
    char line[192]; snprintf(line,sizeof line,"mods: %s closed bytes=%zu callbacks=0 peak=%zu",m->package->id,m->used,m->peak); m->runtime->log(line);
    if (m->used) m->runtime->log("mods: allocator accounting violation");
}
ModRuntime *mod_runtime_start(ModPlan *plan,ModLog log,ModCancelled cancelled) {
    ModRuntime *rt=calloc(1,sizeof *rt); if (!rt) { log("mods: runtime allocation failed"); mod_ui_start_failed("Native mod runtime allocation failed; restart to retry."); return NULL; }
    rt->plan=plan; rt->log=log;rt->cancelled=cancelled;
    rt->author=author_seed!=0; rt->rng=author_seed|1u; __atomic_store_n(&author_running,rt->author,__ATOMIC_RELAXED);
    if (rt->author) { char line[320]; snprintf(line,sizeof line,"mods: author mode on (seed %u): the order between mods is shuffled at each event, events are held up to %d ms, each script starts again at each save load, a Lua handler gets only the floor of %d steps, and e.seq skips numbers",author_seed,AUTHOR_HOLD_MS,DISPATCH_FLOOR); log(line); }
    rt->providers=mod_providers_start(plan,log);
    ModSet processed={0};
    for (int i=0;i<plan->count;++i) {
        ModState *m=&rt->states[i]; m->runtime=rt; m->package=&plan->mods[i]; m->failed=m->package->rejected;
        state_reset(m);
        if (m->failed) mod_set_add(&processed,i);
    }
    for (int step=0;step<plan->count;++step) {
        int chosen=-1;
        for (int i=0;i<plan->count;++i) if (!mod_set_has(&processed,i) && mod_set_within(&plan->mods[i].dependencies,&processed)) { chosen=i; break; }
        if (chosen<0 || (cancelled && cancelled())) break;
        mod_set_add(&processed,chosen); rt->order[rt->count++]=chosen; ModState *m=&rt->states[chosen];
        if (unavailable(rt,m)) { fail(m,"dependency unavailable"); continue; }
        state_open(m);
    }
    return rt;
}
int mod_runtime_event(ModRuntime *rt,ModCancelled cancelled) {
    if (!rt) return 0;
    // host.started, once per mod: one pool a batch, and a mod starts only while a whole call's steps are left, so none
    // is cut short (a mod that misses its start would run half set up); the rest wait for the next batch
    budget_start(rt,1);
    while (rt->event_cursor<rt->count && rt->aggregate>=CALL_BUDGET+100 && !(cancelled && cancelled())) {
        ModState *m=&rt->states[rt->order[rt->event_cursor++]];
        if (m->failed || !m->initialized) continue;
        if (unavailable(rt,m)) { m->phase=6; fail(m,"dependency unavailable"); continue; }
        if (m->script) { engine_call(m,6); continue; }
        rt->aggregate-=100; call(m,invoke,0,0,6);
    }
    return rt->event_cursor<rt->count && !(cancelled && cancelled());
}
static int apply_action(ModRuntime *rt,const ModAction *a) {
    if(!rt)return 0;
    if(!mod_ui_action_current(a))return 0;
    for(int n=0;n<rt->count;++n) {
        ModState *m=&rt->states[rt->order[n]];
        if(m->failed || !m->initialized)continue;
        if(unavailable(rt,m)) {m->phase=9;fail(m,"dependency unavailable");continue;}
        if(strcmp(a->mod,m->view.id))continue;
        for(int f=0;f<m->view.field_count;++f) {
            ModField *field=&m->view.fields[f];
            if(strcmp(a->field,field->id) || field->type!=a->type || a->value<field->minimum || a->value>field->maximum)continue;
            if(field->value==a->value) {
                if(m->view.persistence_dirty){mod_settings_save(&m->view);mod_ui_publish(&m->view);}
                return 1; // Persistence retry is independent of value-change delivery.
            }
            field->value=a->value;m->action_field=f;
            mod_settings_save(&m->view);
            // a next-start field (page version 2) is saved, and the mod reads it at its next start: no event now
            if(m->refs[3]!=LUA_NOREF&&!field->next_start) {rt->aggregate-=100;call(m,invoke,0,0,9);}
            mod_ui_publish(&m->view);
            for(int j=0;j<rt->count;++j) {ModState *dependent=&rt->states[rt->order[j]];if(!dependent->failed&&dependent->initialized&&unavailable(rt,dependent)){dependent->phase=9;fail(dependent,"dependency unavailable");}}
            return 1;
        }
    }
    return 0;
}
int mod_runtime_action(ModRuntime *rt,const ModAction *a) {
    if(!rt)return 0;budget_start(rt,1);return apply_action(rt,a);
}
static int action_intent(ModRuntime *rt,const ModIntent *intent) {
    if(!mod_ui_intent_current(intent))return 0;
    for(int i=0;i<rt->count;++i){ModState *m=&rt->states[rt->order[i]];if(strcmp(m->view.id,intent->mod)||m->failed||!m->initialized)continue;
        if(unavailable(rt,m)){m->phase=10;fail(m,"dependency unavailable");return 0;}
        for(int j=0;j<m->view.button_count;++j){ModButton *b=&m->view.buttons[j];if(strcmp(b->id,intent->action)||!b->enabled||m->refs[4]==LUA_NOREF)continue;
            sync_view(m);if(b->provider&&(!m->view.provider_available||m->view.provider_pending))return 0;
            strcpy(m->action_id,b->id);m->action_wait=intent->wait;snprintf(m->action_text,sizeof m->action_text,"%s",intent->text);rt->aggregate-=100;call(m,invoke,0,0,10);sync_view(m);mod_ui_publish(&m->view);return 1;
        }
    }return 0;
}
// The Mods tab's note for a package that listens for an event this build doesn't have (empty without one).
static void newer_note(ModState *m) {
    if (m->needs[0]) snprintf(m->view.diagnostic,sizeof m->view.diagnostic,"Needs a newer build for %s; the rest of it runs.",m->needs);
    else m->view.diagnostic[0]=0;
}
// A package that stopped in a game event (an error, or past its budget) comes back when a save loads: the game's
// outcome was never changed by it, the Mods tab showed why it stopped, and its game.save.loaded handler hears the load
// first: it is revived as that save.loaded event is taken, so events from before the load never reach it. What it
// registered at start (Mods-page parts, native UI) stays retired until the next start.
static void revive(ModRuntime *rt) {
    for(int n=0;n<rt->count;++n){ModState *m=&rt->states[rt->order[n]];
        if(!m->game_fault||!m->failed||!m->initialized||(m->script&&rt->cancelled&&rt->cancelled()))continue;
        m->failed=0;m->game_fault=0;
        if(m->script&&!rt->author&&!engine_start(m))continue;   // a stopped module's memory may be half written: it starts anew (author mode: restart_state does it)
        m->view.status=MOD_LOADED;newer_note(m);sync_view(m);mod_ui_publish(&m->view);
        char line[160];snprintf(line,sizeof line,"mods: %s back after a save load (it had stopped in a game event)",m->package->id);rt->log(line);
    }
}
// A game event (mod_game.h) to every package with a handler for it, in start-up order.
// Each event has its own budget, so a burst of events doesn't starve the mods late in the order; one that the budget
// doesn't reach misses the event, and its row says so (budget_cut).
static int let_in(ModState *m);
static int hears(ModState *m,int kind) {
    return !m->failed&&m->initialized&&m->game_refs[kind]!=LUA_NOREF&&let_in(m); // a left-out data mod's script sleeps
}
// Author mode: takes the next event only once the one it holds back is due: 0 to AUTHOR_HOLD_MS after the game fired
// it, and never before the event ahead of it, so events still come in order, only later. The hold counts from the
// firing, so a burst is not held once per event in a row.
static int author_take(ModRuntime *rt,ModGameEvent *e) {
    uint64_t now=mod_game_now_ns();
    if (!rt->holding) {
        if (!mod_game_take(&rt->held)) return 0;
        uint32_t ms=author_roll(rt,AUTHOR_HOLD_MS+1); const uint64_t due=rt->held.fired_ns+(uint64_t)ms*1000000u;
        rt->holding=1; if (due>rt->release_ns) rt->release_ns=due;   // never before the one ahead of it
        if (ms) { ++rt->held_events; rt->held_ms+=ms; }
    }
    if (now<rt->release_ns) return 0;
    *e=rt->held; rt->holding=0; return 1;
}
// Author mode, at a save load: every api=2 mod's Lua state is closed (a module's memory set back) and its script runs again up to the end of init
// (not host.started), as a later build may do at any load (docs/lua-mods.md, "What a mod may rely on"). A mod that
// kept something only in Lua variables finds it gone; flags, rules values and settings stay.
static void restart_state(ModRuntime *rt,ModState *m) {
    if (!m->initialized || m->failed || !(m->L || m->script) || m->package->api<2) return;
    if (m->script) {
        if (rt->cancelled && rt->cancelled()) return;
        const int ok=engine_start(m); ++rt->restarts;
        char line[160]; snprintf(line,sizeof line,"mods: %s started again at the save load (author mode)%s",m->package->id,ok?"":": its init failed"); rt->log(line);
        return;
    }
    lua_close(m->L); m->L=NULL; mod_game_answers_drop(m->package->id);
    for (int r=0;r<6;++r) m->refs[r]=LUA_NOREF;
    for (int r=0;r<MOD_GAME_KINDS;++r) m->game_refs[r]=LUA_NOREF;
    m->needs[0]=0; m->L=lua_newstate(allocate,m,0);
    if (!m->L) { m->phase=1; fail(m,"state allocation failed"); return; }   // a start-up failure: off until the game restarts, never revived
    *(ModState **)lua_getextraspace(m->L)=m; m->restart=1;
    int ok=call(m,setup,0,0,1) && call(m,load,0,1,2) && call(m,NULL,0,1,3) && call(m,discover,1,0,4) && call(m,invoke,0,0,5);
    m->restart=0; ++rt->restarts;
    char line[160]; snprintf(line,sizeof line,"mods: %s started again at the save load (author mode)%s",m->package->id,ok?"":": its init failed"); rt->log(line);
}
static int game_delivery(ModRuntime *rt) {
    ModGameEvent e;if(!(rt->author?author_take(rt,&e):mod_game_take(&e)))return 0;
    if(e.kind==mod_game_kind("save.loaded")){revive(rt);if(rt->author)for(int n=0;n<rt->count;++n)restart_state(rt,&rt->states[rt->order[n]]);}
    ModState *heard[MOD_LIMIT];int listeners=0,sharing=0;   // in start-up order; sharing: those of Lua, which share its steps
    for(int n=0;n<rt->count;++n){ModState *m=&rt->states[rt->order[n]];if(hears(m,e.kind))heard[listeners++]=m,sharing+=!m->script;}
    if(rt->author&&listeners>1){++rt->shuffled;for(int n=listeners-1;n>0;--n){int k=(int)author_roll(rt,(uint32_t)n+1);ModState *t=heard[n];heard[n]=heard[k];heard[k]=t;}}
    budget_start(rt,sharing);
    if(rt->author){rt->pool=rt->aggregate=DISPATCH_FLOOR*(sharing>1?sharing:1);rt->share=DISPATCH_FLOOR-200;}   // the floor alone, and the pool is no more than the floors: a handler that
    // runs out spent its own floor, so it faults (as one past its share), never just misses the event
    for(int n=0;n<listeners;++n){ModState *m=heard[n];
        if(!m->script)--sharing;   // those after it
        if(m->failed)continue;   // a mod before it failed, and this one needs it
        if(unavailable(rt,m)){m->phase=12;fail(m,"dependency unavailable");continue;}
        m->game_event=e;m->phase=12;
        if(m->script){if(!(rt->cancelled&&rt->cancelled()))engine_call(m,12);continue;}   // each has steps of its own: the game's exit waits for one at most
        rt->reserve=DISPATCH_FLOOR*sharing;
        if(rt->aggregate-rt->reserve<100){budget_cut(m);continue;}
        if(rt->author)rt->aggregate=rt->reserve+DISPATCH_FLOOR;   // each its own floor: steps one leaves don't pass to the next
        rt->aggregate-=100;call(m,invoke,0,0,12);
    }rt->reserve=0;mod_game_delivered(&e);return 1;
}
static int provider_delivery(ModRuntime *rt) {
    for(int n=0;n<rt->count;++n){int i=rt->service_cursor++%rt->count;ModState *m=&rt->states[rt->order[i]];
        if(m->failed||!m->initialized)continue;if(unavailable(rt,m)){m->phase=11;fail(m,"dependency unavailable");continue;}
        if(!mod_provider_take(rt->providers,(uint64_t)(m->package-rt->plan->mods)+1,&m->service_event))continue;
        if(m->refs[5]!=LUA_NOREF){rt->aggregate-=100;call(m,invoke,0,0,11);}sync_view(m);mod_ui_publish(&m->view);return 1;
    }return 0;
}
int mod_runtime_actions(ModRuntime *rt,ModCancelled cancelled) {
    if(!rt||rt->stopping||(cancelled&&cancelled()))return 0;int processed=0;mod_provider_pump(rt->providers);
    for(int i=0;i<rt->count;++i){ModState *m=&rt->states[rt->order[i]];if(m->failed||!m->initialized)continue;
        if(unavailable(rt,m)){m->phase=11;fail(m,"dependency unavailable");continue;}
        if(m->script&&!(cancelled&&cancelled())&&engine->settings_changed(m->script)&&!engine_call(m,9))continue;
        sync_view(m);mod_ui_publish(&m->view);
    }
    while(processed<8 && !(cancelled&&cancelled())) {   // each item its own budget (game_delivery: per listener)
        budget_start(rt,1);int work=0;for(int try=0;try<4&&!work;++try){int lane=rt->lane++%4;
            if(lane==0){ModAction a;if(mod_ui_pop(&a)){apply_action(rt,&a);work=1;}}
            else if(lane==1){ModIntent a;if(mod_ui_intent_pop(&a)){action_intent(rt,&a);work=1;}}
            else if(lane==2) work=provider_delivery(rt);
            else work=game_delivery(rt);
        }if(!work)break;++processed;
    }return processed;
}
// ---- The player turned mods on or off while the game runs (mod_internal.h)
// What only a start can set up: a mod started later is told so, and waits for the next start as a whole.
static int too_late(ModState *m) { if (m->late) m->too_late=1; return m->late; }
static ModPackage *listed(ModPlan *now,const char *id) {
    for (int i=0;i<now->count;++i) if (!strcmp(now->mods[i].id,id)) return &now->mods[i];
    return NULL;
}
static ModState *running(ModRuntime *rt,const char *id) {
    for (int n=0;n<rt->count;++n) if (!strcmp(rt->states[rt->order[n]].package->id,id)) return &rt->states[rt->order[n]];
    return NULL;
}
static void drop(ModRuntime *rt,ModState *m) {   // out of the order: no event, action or budget knows it any more
    int at=0;
    state_close(m); mod_game_answers_drop(m->package->id); feats_drop(m);   // started again, it has none until it gives them
    while (rt->order[at]!=(int)(m-rt->states)) ++at;
    --rt->count; if (at<rt->event_cursor) --rt->event_cursor;
    for (;at<rt->count;++at) rt->order[at]=rt->order[at+1];
    if (rt->top==m) rt->top=NULL;
}
static void off_view(const ModPackage *p,int status,int at_start) {   // the row of a mod whose script does not run
    ModView *v=calloc(1,sizeof *v); if (!v) return;
    snprintf(v->id,sizeof v->id,"%s",p->id);snprintf(v->name,sizeof v->name,"%s",p->name[0]?p->name:p->id);snprintf(v->version,sizeof v->version,"%s",p->version);
    snprintf(v->diagnostic,sizeof v->diagnostic,"%s",status==MOD_INCOMPATIBLE?p->diagnostic:at_start?"The script starts with the game: turned on, it runs from the next start.":""); v->status=status; v->at_start=at_start;
    mod_ui_publish(v); free(v);
}
// A place for one more: the one it had, a new one, or that of a mod that does not run and that nothing refers to.
static int place(ModRuntime *rt,const char *id) {
    ModPlan *plan=rt->plan; int spare=-1;
    for (int i=0;i<plan->count;++i) {
        if (!strcmp(plan->mods[i].id,id)) return i;
        ModProviderToken token; int used=rt->states[i].initialized || mod_providers_token(rt->providers,(uint64_t)i+1,&token);
        for (int n=0;n<rt->count;++n) used|=rt->order[n]==i;
        for (int j=0;j<plan->count;++j) used|=mod_set_has(&plan->mods[j].dependencies,i);
        if (!used) spare=i;
    }
    return plan->count<MOD_LIMIT?plan->count++:spare;
}
static void deliver(ModRuntime *rt,ModState *m,const ModGameEvent *e) {   // one event to one mod, with a budget of its own
    if (!hears(m,e->kind)) return;
    m->game_event=*e;m->phase=12;budget_start(rt,1);
    if (m->script) engine_call(m,12); else {rt->aggregate-=100;call(m,invoke,0,0,12);}
}
static int start_late(ModRuntime *rt,ModPackage *p) {
    const int i=place(rt,p->id);
    if (i<0) {
        snprintf(p->diagnostic,sizeof p->diagnostic,"Only %d script mods can run at once.",MOD_LIMIT); off_view(p,MOD_INCOMPATIBLE,1); return 0;
    }
    ModState *m=&rt->states[i]; free(rt->plan->mods[i].source);
    rt->plan->mods[i]=*p; p->source=NULL; memset(m,0,sizeof *m);
    m->runtime=rt; m->package=&rt->plan->mods[i]; m->late=1; state_reset(m); rt->order[rt->count++]=i; rt->event_cursor=rt->count;
    const int ready=state_open(m);
    if (m->too_late) {   // never half on
        char line[160]; snprintf(line,sizeof line,"mods: %s adds parts that a start sets up; it runs from the next one",m->package->id); rt->log(line);
        drop(rt,m); off_view(m->package,MOD_DISABLED,1); m->package->in_play=0; return 0;
    }
    if (!ready) return 1;   // stays listed with its reason, as one that fails at the start
    m->phase=6; budget_start(rt,1);
    if (m->script) engine_call(m,6); else {rt->aggregate-=100;call(m,invoke,0,0,6);}
    char line[160]; snprintf(line,sizeof line,"mods: %s started in play",m->package->id); rt->log(line);
    ModGameEvent e;   // it missed the load of the save being played
    if (mod_game_loaded(&e) && !(rt->holding && rt->held.kind==e.kind)) deliver(rt,m,&e);
    return 1;
}
struct Known { ModRuntime *rt; ModPlan *now; };
static int known(void *of,const char *id) {
    const struct Known *k=of; const ModPackage *p=listed(k->now,id);
    return (p && p->enabled) || running(k->rt,id);
}
int mod_runtime_switch(ModRuntime *rt,ModPlan *now,int wait) {
    if (!rt || !now || rt->stopping || (rt->cancelled && rt->cancelled())) return 0;
    int waiting=0;
    for (int n=rt->count-1;n>=0;--n) {
        ModState *m=&rt->states[rt->order[n]]; const ModPackage *p=listed(now,m->package->id);
        const int on=p && p->enabled && !p->rejected;
        if (on && !p->source) continue;   // started from this very plan, which gave its source away
        // an update of the mod is a stop and a start; its version alone changes nothing that runs. One that now has a part for the start
        // only is stopped until then: the script would run beside data that is not its own
        const int parts=on && p->at_start && m->package->in_play && !m->at_start;
        if (on && !parts && p->source_size==m->package->source_size && !memcmp(p->source,m->package->source,p->source_size) && !(m->unmade && mod_runtime_made(p)>0)) continue;
        if (!m->package->in_play || m->at_start) continue;
        drop(rt,m); if (!on || p->in_play) off_view(p&&p->rejected&&p->enabled?p:m->package,p&&p->rejected&&p->enabled?MOD_INCOMPATIBLE:MOD_DISABLED,0);
        if (m->unmade) continue;   // it never ran
        char line[160]; snprintf(line,sizeof line,"mods: %s stopped in play",m->package->id); rt->log(line);
    }
    for (int i=0;i<now->count && !(rt->cancelled && rt->cancelled());++i) {
        ModPackage *p=&now->mods[i];
        if (!p->enabled || running(rt,p->id)) continue;
        if (p->rejected) { off_view(p,MOD_INCOMPATIBLE,0); continue; }
        for (int k=0;k<rt->plan->count;++k) if (!strcmp(rt->plan->mods[k].id,p->id) && rt->plan->mods[k].enabled && !rt->plan->mods[k].rejected && !rt->plan->mods[k].in_play && p->in_play) p->in_play=0;   // it was too late for it before
        if (!p->in_play) { off_view(p,MOD_DISABLED,1); continue; }
        int there=mod_game_there(p->id);   // below 0: its library is being made, and the end of that brings us here again
        if (there>0 && !mod_runtime_made(p)) there=0;
        // before the game has said which features it has, a mod that needs one is left out for that alone
        if (there<0 || (!there && (wait || !mod_game_features_known()))) { ++waiting; off_view(p,MOD_STARTING,0); continue; }
        start_late(rt,p);
    }
    struct Known k={rt,now}; mod_ui_only(known,&k);
    return waiting;
}
void mod_runtime_stop(ModRuntime *rt) {
    if (!rt) return;
    if (rt->author) { char line[256]; snprintf(line,sizeof line,"mods: author mode: %u events shuffled between mods, %u held back (%llu ms in all), %u scripts started again, %u seq numbers skipped",rt->shuffled,rt->held_events,(unsigned long long)rt->held_ms,rt->restarts,rt->gaps); rt->log(line); }
    __atomic_store_n(&author_running,0,__ATOMIC_RELAXED);
    rt->stopping=1;mod_menu_support(0);mod_menu_invalidate();mod_native_ui_support(0);mod_native_ui_invalidate();
    if(!mod_providers_stop(rt->providers)){rt->log("providers: fatal cleanup failure; Lua states not closed");abort();}
    mod_providers_free(rt->providers);rt->providers=NULL;
    for (int n=rt->count-1;n>=0;--n) {
        state_close(&rt->states[rt->order[n]]);
    }
    free(rt);
}

static void schema_text(lua_State *L,int table,const char *key,char *out,size_t cap,int id) {
    table=lua_absindex(L,table);lua_pushstring(L,key);lua_rawget(L,table);luaL_checktype(L,-1,LUA_TSTRING);
    size_t n;const unsigned char *s=(const unsigned char *)lua_tolstring(L,-1,&n);
    if(!n || n>=cap || memchr(s,0,n))luaL_error(L,"invalid bounded settings label/ID");
    for(size_t i=0;i<n;) {
        unsigned c=s[i++];
        if(id) {if((i==1 && !(c>='a'&&c<='z')) || (!(c>='a'&&c<='z')&&!(c>='0'&&c<='9')&&c!='_'&&c!='-'&&c!='.'))luaL_error(L,"invalid settings ID");}
        else {
            if(c<32 || c==127)luaL_error(L,"control character in settings label");
            if(c>=128) {
                unsigned code;int more;
                if(c>=0xc2&&c<=0xdf){code=c&31;more=1;}else if(c>=0xe0&&c<=0xef){code=c&15;more=2;}else if(c>=0xf0&&c<=0xf4){code=c&7;more=3;}else {luaL_error(L,"invalid UTF-8 label");return;}
                int width=more;
                while(more--) {if(i>=n || (s[i]&0xc0)!=0x80)luaL_error(L,"invalid UTF-8 label");code=(code<<6)|(s[i++]&63);}
                if((width==2&&code<0x800)||(width==3&&code<0x10000)||code>0x10ffff||(code>=0xd800&&code<=0xdfff))luaL_error(L,"invalid UTF-8 label");
            }
        }
    }
    memcpy(out,s,n);out[n]=0;lua_pop(L,1);
}
static int schema_integer(lua_State *L,int table,const char *key) {
    table=lua_absindex(L,table);lua_pushstring(L,key);lua_rawget(L,table);
    if(!lua_isinteger(L,-1))luaL_error(L,"settings integer required");
    lua_Integer n=lua_tointeger(L,-1);if(n < -1000000 || n>1000000)luaL_error(L,"settings integer exceeds host limits");lua_pop(L,1);return(int)n;
}
// A Lua value as a page's document node (runtime/mod_page.h): lists (keys 1..n), tables of named keys, strings,
// numbers and booleans. NULL when it fits, else why not. Uses no call that can raise a Lua error, so the caller frees
// the document before it reports.
static const char *page_node(lua_State *L,int idx,ModPageDoc *d,int parent,const char *key,size_t kn,int depth) {
    idx=lua_absindex(L,idx);int t=lua_type(L,idx),at;
    if(t==LUA_TSTRING){size_t n;const char *s=lua_tolstring(L,idx,&n);return mod_page_doc_add(d,parent,key,kn,MOD_NODE_STRING,s,n,0)<0?"the page is too big":NULL;}
    if(t==LUA_TBOOLEAN)return mod_page_doc_add(d,parent,key,kn,MOD_NODE_BOOL,NULL,0,lua_toboolean(L,idx))<0?"the page is too big":NULL;
    if(t==LUA_TNUMBER)return mod_page_doc_add(d,parent,key,kn,MOD_NODE_NUMBER,NULL,0,lua_tonumber(L,idx))<0?"the page is too big":NULL;
    if(t!=LUA_TTABLE)return "a page holds tables, strings, numbers and booleans only";
    if(depth>8)return "the page's tables nest too deep";
    if(!lua_checkstack(L,4))return "the page's tables nest too deep";
    size_t len=lua_rawlen(L,idx),entries=0;int named=0;
    lua_pushnil(L);
    while(lua_next(L,idx)){entries++;if(lua_type(L,-2)==LUA_TSTRING)named=1;lua_pop(L,1);}
    if(named&&entries!=(size_t)0&&len)return "a table mixes a list with named keys";
    if(!named&&entries!=len)return "a list has gaps or keys that are not 1..n";
    if((at=mod_page_doc_add(d,parent,key,kn,!entries?MOD_NODE_EMPTY:named?MOD_NODE_OBJECT:MOD_NODE_LIST,NULL,0,0))<0)return "the page is too big";
    if(!named){
        for(size_t i=1;i<=len;++i){lua_rawgeti(L,idx,(lua_Integer)i);const char *why=page_node(L,-1,d,at,NULL,0,depth+1);lua_pop(L,1);if(why)return why;}
        return NULL;
    }
    lua_pushnil(L);
    while(lua_next(L,idx)){
        if(lua_type(L,-2)!=LUA_TSTRING){lua_pop(L,2);return "a table mixes a list with named keys";}
        size_t n;const char *k=lua_tolstring(L,-2,&n);const char *why=page_node(L,-1,d,at,k,n,depth+1);
        lua_pop(L,1);if(why){lua_pop(L,1);return why;}
    }
    return NULL;
}
// The stored values of the page that is being registered; the log hears of those that are back at their defaults.
static void load_stored(ModState *m,ModView *page) {
    char note[257],line[340];
    mod_settings_load(page);mod_settings_load_line(page,note,sizeof note);
    if(note[0]){snprintf(line,sizeof line,"mods: %s: %s",page->id,note);m->runtime->log(line);}
}
// host.settings.register{version=2,...}: the table is read into a document and checked by mod_page_read, the reader of
// mod.json pages too.
static int settings_register_v2(lua_State *L,ModState *m) {
    ModPageDoc *d=mod_page_doc_new();if(!d)return luaL_error(L,"out of memory");
    const char *why=page_node(L,1,d,-1,NULL,0,0);
    ModView candidate=m->view;ModPageText *text=NULL;char err[300];
    int ok=!why&&mod_page_read(d,0,1,&candidate,&text,err,sizeof err);
    mod_page_doc_free(d);
    if(why)return luaL_error(L,"settings page: %s",why);
    if(!ok)return luaL_error(L,"settings page: %s",err);
    if(candidate.button_count&&m->refs[4]==LUA_NOREF){mod_page_text_free(text);return luaL_error(L,"invalid actions or missing ui.action handler");}
    load_stored(m,&candidate);
    for(int i=0;i<candidate.field_count;++i)candidate.fields[i].start_value=candidate.fields[i].value;
    m->view=candidate;mod_ui_text_set(m->view.id,text);return 0;
}
// Author mode starts a state again with init (restart_state): what init registered the first time (settings, a menu
// entry, an online add-on, feats) stands, so a second registration is answered as the first was, and nothing changes.
static int registered_before(lua_State *L,int results){if(results)lua_pushboolean(L,1);return results;}
static int settings_register(lua_State *L) {
    ModState *m=owner(L);
    if(m->restart)return registered_before(L,0);
    if(m->phase!=5 || m->view.page_id[0])return luaL_error(L,"settings registration is init-only and once per mod");
    luaL_checktype(L,1,LUA_TTABLE);
    if(mod_page_declared(m->package->id))return luaL_error(L,"this mod's settings come from its mod.json");
    lua_pushliteral(L,"version");lua_rawget(L,1);int two=lua_isinteger(L,-1)&&lua_tointeger(L,-1)>=2;lua_pop(L,1);   // 3 on: "needs a newer build"
    if(two)return settings_register_v2(L,m);
    if(schema_integer(L,1,"version")!=1)return luaL_error(L,"unsupported settings schema version");
    ModView candidate=m->view;
    schema_text(L,1,"id",candidate.page_id,sizeof candidate.page_id,1);
    schema_text(L,1,"title",candidate.title,sizeof candidate.title,0);
    lua_pushliteral(L,"actions");lua_rawget(L,1);
    if(!lua_isnil(L,-1)){
        luaL_checktype(L,-1,LUA_TTABLE);size_t n=lua_rawlen(L,-1);if(!n||n>MOD_BUTTON_MAX||m->refs[4]==LUA_NOREF)return luaL_error(L,"invalid actions or missing ui.action handler");candidate.button_count=(int)n;int actions=lua_gettop(L);
        for(size_t i=0;i<n;++i){lua_rawgeti(L,actions,(lua_Integer)i+1);luaL_checktype(L,-1,LUA_TTABLE);ModButton *b=&candidate.buttons[i];schema_text(L,-1,"id",b->id,sizeof b->id,1);schema_text(L,-1,"label",b->label,sizeof b->label,0);b->enabled=1;
            lua_pushliteral(L,"provider");lua_rawget(L,-2);if(!lua_isnil(L,-1)){luaL_checktype(L,-1,LUA_TBOOLEAN);b->provider=lua_toboolean(L,-1);}lua_pop(L,1);
            for(size_t j=0;j<i;++j)if(!strcmp(b->id,candidate.buttons[j].id))return luaL_error(L,"duplicate action ID");lua_pop(L,1);
        }
    }lua_pop(L,1);
    lua_pushliteral(L,"fields");lua_rawget(L,1);luaL_checktype(L,-1,LUA_TTABLE);
    int fields=lua_gettop(L);size_t count=lua_rawlen(L,fields);
    if((!count&&!candidate.button_count) || count>MOD_FIELD_MAX)return luaL_error(L,"settings field count exceeds bounds");
    candidate.field_count=(int)count;
    for(size_t i=0;i<count;++i) {
        ModField *f=&candidate.fields[i];lua_rawgeti(L,fields,(lua_Integer)i+1);luaL_checktype(L,-1,LUA_TTABLE);int table=lua_gettop(L);
        schema_text(L,table,"id",f->id,sizeof f->id,1);schema_text(L,table,"label",f->label,sizeof f->label,0);
        for(size_t j=0;j<i;++j)if(!strcmp(f->id,candidate.fields[j].id))return luaL_error(L,"duplicate settings field ID");
        char type[16];schema_text(L,table,"type",type,sizeof type,1);
        if(!strcmp(type,"bool")) {
            f->type=MOD_BOOL;f->minimum=0;f->maximum=1;lua_pushliteral(L,"default");lua_rawget(L,table);luaL_checktype(L,-1,LUA_TBOOLEAN);f->value=lua_toboolean(L,-1);lua_pop(L,1);
        } else if(!strcmp(type,"integer")) {
            f->type=MOD_INTEGER;f->minimum=schema_integer(L,table,"min");f->maximum=schema_integer(L,table,"max");f->value=schema_integer(L,table,"default");
            if(f->minimum>f->maximum || f->value<f->minimum || f->value>f->maximum)return luaL_error(L,"invalid settings integer range/default");
        } else if(!strcmp(type,"enum")) {
            f->type=MOD_ENUM;lua_pushliteral(L,"options");lua_rawget(L,table);luaL_checktype(L,-1,LUA_TTABLE);int options=lua_gettop(L);size_t n=lua_rawlen(L,options);
            if(n<2 || n>MOD_ENUM_MAX)return luaL_error(L,"invalid settings enum size");f->option_count=(int)n;f->minimum=0;f->maximum=(int)n-1;
            for(size_t j=0;j<n;++j) {
                lua_rawgeti(L,options,(lua_Integer)j+1);luaL_checktype(L,-1,LUA_TTABLE);
                schema_text(L,-1,"id",f->options[j].id,sizeof f->options[j].id,1);schema_text(L,-1,"label",f->options[j].label,sizeof f->options[j].label,0);
                for(size_t k=0;k<j;++k)if(!strcmp(f->options[j].id,f->options[k].id))return luaL_error(L,"duplicate enum option ID");lua_pop(L,1);
            }
            lua_pop(L,1);char def[65];schema_text(L,table,"default",def,sizeof def,1);f->value=-1;
            for(int j=0;j<f->option_count;++j)if(!strcmp(def,f->options[j].id))f->value=j;
            if(f->value<0)return luaL_error(L,"invalid enum default");
        } else return luaL_error(L,"unsupported settings type");
        f->default_value=f->value;lua_pop(L,1);
    }
    load_stored(m,&candidate);candidate.page_version=1;m->view=candidate;return 0;
}
static int settings_get(lua_State *L) {
    ModState *m=owner(L);luaL_checktype(L,1,LUA_TSTRING);size_t n;const char *id=lua_tolstring(L,1,&n);
    for(int i=0;i<m->view.field_count;++i) {
        ModField *f=&m->view.fields[i];if(strlen(f->id)!=n || memcmp(id,f->id,n))continue;
        int v=f->next_start?f->start_value:f->value;   // next start: the value the page had at this start
        if(f->type==MOD_BOOL)lua_pushboolean(L,v);else if(f->type==MOD_ENUM)lua_pushstring(L,f->options[v].id);else lua_pushinteger(L,v);return 1;
    }
    // a mod whose mod.json declares the page (runtime/mod_data_pages.c): its values from there
    char field[65],option[65];int type,v;
    if(!m->view.field_count&&n<sizeof field){
        memcpy(field,id,n);field[n]=0;
        if(mod_page_value(m->package->id,field,&type,&v,option,sizeof option)){
            if(type==MOD_BOOL)lua_pushboolean(L,v);else if(type==MOD_ENUM)lua_pushstring(L,option);else lua_pushinteger(L,v);return 1;
        }
    }
    return luaL_error(L,"unknown settings field");
}

static int provider_status(lua_State *L) {
    ModState *m=owner(L);ModServiceView v;mod_provider_view(m->runtime->providers,(uint64_t)(m->package-m->runtime->plan->mods)+1,&v);
    if(m->phase==7){v.available=0;v.pending=0;strcpy(v.text,"Provider stopped");}
    lua_newtable(L);lua_pushboolean(L,v.available);lua_setfield(L,-2,"available");lua_pushstring(L,v.text);lua_setfield(L,-2,"message");lua_pushstring(L,v.service);lua_setfield(L,-2,"service");lua_pushinteger(L,v.pending);lua_setfield(L,-2,"pending");
    char token[64];opaque(token,sizeof token,v.generation,v.owner,0);lua_pushstring(L,token);lua_setfield(L,-2,"handle");snprintf(token,sizeof token,"%016llx",(unsigned long long)v.capabilities);lua_pushstring(L,token);lua_setfield(L,-2,"capabilities");
    lua_newtable(L);for(int i=0;i<v.command_count;++i){const XmsCommandSpec *c=&v.commands[i];lua_newtable(L);lua_pushstring(L,c->id);lua_setfield(L,-2,"id");lua_pushstring(L,c->type==XMS_NONE?"none":c->type==XMS_BOOL?"bool":"integer");lua_setfield(L,-2,"type");lua_pushinteger(L,c->minimum);lua_setfield(L,-2,"min");lua_pushinteger(L,c->maximum);lua_setfield(L,-2,"max");lua_rawseti(L,-2,i+1);}lua_setfield(L,-2,"commands");return 1;
}
static int provider_submit(lua_State *L) {
    ModState *m=owner(L);if(!m->initialized || m->failed || m->runtime->stopping || (m->runtime->cancelled&&m->runtime->cancelled()) || m->phase==7 || m->refs[5]==LUA_NOREF){lua_pushnil(L);lua_pushliteral(L,"stopped or missing provider.event handler");return 2;}
    luaL_checktype(L,1,LUA_TSTRING);size_t n;const char *name=lua_tolstring(L,1,&n);if(!n||n>64||memchr(name,0,n))return luaL_error(L,"invalid command ID");
    ModServiceView v;uint64_t own=(uint64_t)(m->package-m->runtime->plan->mods)+1;mod_provider_view(m->runtime->providers,own,&v);
    if(!v.available){lua_pushnil(L);lua_pushstring(L,v.text);return 2;}
    const XmsCommandSpec *c=NULL;for(int i=0;i<v.command_count;++i)if(!strcmp(v.commands[i].id,name))c=&v.commands[i];if(!c)return luaL_error(L,"unknown provider command");
    int64_t value=0;if(c->type==XMS_NONE){if(!lua_isnoneornil(L,2))return luaL_error(L,"command takes no argument");}
    else if(c->type==XMS_BOOL){luaL_checktype(L,2,LUA_TBOOLEAN);value=lua_toboolean(L,2);}
    else{if(!lua_isinteger(L,2))return luaL_error(L,"command requires integer");value=lua_tointeger(L,2);if(value<c->minimum||value>c->maximum)return luaL_error(L,"command integer outside range");}
    uint64_t request=0;int result=mod_provider_submit(m->runtime->providers,own,name,(int)c->type,value,&request);
    if(result!=XMP_OK){lua_pushnil(L);lua_pushstring(L,result==XMP_BUSY?"busy":result==XMP_INVALID?"rejected":result==XMP_INCOMPATIBLE?"unavailable":"failed");return 2;}
    char token[64];opaque(token,sizeof token,v.generation,own,request);lua_pushstring(L,token);return 1;
}
static int ui_status(lua_State *L){ModState *m=owner(L);luaL_checktype(L,1,LUA_TSTRING);size_t n;const char *text=lua_tolstring(L,1,&n);if(n>256||!mod_text_valid(text,n))return luaL_error(L,"invalid bounded UI status");memcpy(m->view.ui_status,text,n);m->view.ui_status[n]=0;if(m->initialized)mod_ui_publish(&m->view);return 0;}
static int ui_enable(lua_State *L){ModState *m=owner(L);luaL_checktype(L,1,LUA_TSTRING);luaL_checktype(L,2,LUA_TBOOLEAN);size_t n;const char *id=lua_tolstring(L,1,&n);for(int i=0;i<m->view.button_count;++i)if(strlen(m->view.buttons[i].id)==n&&!memcmp(id,m->view.buttons[i].id,n)){m->view.buttons[i].enabled=lua_toboolean(L,2);if(m->initialized)mod_ui_publish(&m->view);return 0;}return luaL_error(L,"unknown action ID");}

static int menu_register(lua_State *L){
 ModState *m=owner(L);if(m->restart)return registered_before(L,1);if(m->phase!=5||too_late(m)){lua_pushnil(L);lua_pushliteral(L,"unavailable");return 2;}
 luaL_checktype(L,1,LUA_TTABLE);lua_getfield(L,1,"version");lua_Integer version=lua_isinteger(L,-1)?lua_tointeger(L,-1):0;lua_pop(L,1);
 lua_getfield(L,1,"location");size_t n;const char *location=lua_tolstring(L,-1,&n);int supported=version==1&&location&&n==6&&!memcmp(location,"online",6);lua_pop(L,1);
 if(!supported){lua_pushnil(L);lua_pushliteral(L,"unsupported");return 2;}
 ModMenuEntry e={0};snprintf(e.owner,sizeof e.owner,"%s",m->package->id);
 const char *keys[]={"id","page","label"};char *dest[]={e.entry,e.page,e.label};size_t caps[]={sizeof e.entry,sizeof e.page,sizeof e.label};
 for(int i=0;i<3;++i){lua_getfield(L,1,keys[i]);luaL_checktype(L,-1,LUA_TSTRING);const char *v=lua_tolstring(L,-1,&n);if(!n||n>=caps[i]||memchr(v,0,n))return luaL_error(L,"invalid menu string");for(size_t j=0;j<n;++j)if(i==2?!((v[j]>='a'&&v[j]<='z')||(v[j]>='A'&&v[j]<='Z')||(v[j]>='0'&&v[j]<='9')||v[j]==' '||v[j]=='-'||v[j]=='_'||v[j]=='.'||v[j]=='('||v[j]==')'):!((v[j]>='a'&&v[j]<='z')||(j&&((v[j]>='0'&&v[j]<='9')||v[j]=='.'||v[j]=='_'||v[j]=='-'))))return luaL_error(L,"invalid menu label or ID");memcpy(dest[i],v,n);lua_pop(L,1);}
 if(!m->view.page_id[0]||strcmp(e.page,m->view.page_id)){lua_pushnil(L);lua_pushliteral(L,"unavailable");return 2;}
 const char *error=mod_menu_register(&e);if(error){lua_pushnil(L);lua_pushstring(L,error);return 2;}m->at_start=1;lua_pushboolean(L,1);return 1;
}

// A field of the report's table: read raw (no __index runs, whatever the table is) and copied, since a pointer from lua_tostring is not
// valid once the value is off the stack. The table is on top of the stack. absent: 0; present: 1 with out holding the string; any other
// type, or more than max bytes, is a Lua error (the caller then checks the content).
static int details_text(lua_State *L,const char *key,size_t max,char *out){
 lua_pushstring(L,key);lua_rawget(L,-2);
 if(lua_isnil(L,-1)){lua_pop(L,1);return 0;}
 if(lua_type(L,-1)!=LUA_TSTRING)return luaL_error(L,"native_ui %s must be a string",key);
 size_t n;const char *v=lua_tolstring(L,-1,&n);
 if(n>max)return luaL_error(L,"native_ui %s is longer than %d characters",key,(int)max);
 memcpy(out,v,n);out[n]=0;lua_pop(L,1);return 1;
}
static void details_short_text(lua_State *L,const char *key,size_t max,char *out,const char **field){
 if(!details_text(L,key,max,out))return;
 if(!message_text_short_valid(out,max))luaL_error(L,"native_ui %s must be 1 to %d printable ASCII characters",key,(int)max);
 *field=out;
}
// host.native_ui.report("ok" | "failed" [, text-or-details [, wait]]): the registered owner's answer to the native option it was asked to run (host
// or join), shown by the game's own windows. The action's event carries `wait`, the number of the wait it answers; pass it back so a
// late answer of an earlier attempt cannot settle a later one. Without it the report returns false. Only a wait that is open takes an answer, and takes one.
// A failure may carry the text of the message window (1 to 75 printable ASCII characters, a newline is allowed); without one the game's own
// failure text is shown. An "ok" may carry a table, for an add-on registered with details: {passcode=?, mode="created"|"joined"|"in_squad", field=?,
// label=?, status=?} (online_addon_report_details in runtime/host.h has the limits). Returns true when accepted. Another mod, or no registration, gets false.
static int native_ui_report(lua_State *L){
 ModState *m=owner(L);const char *v=luaL_checkstring(L,1);
 unsigned status=!strcmp(v,"ok")?MOD_NATIVE_OK:!strcmp(v,"failed")?MOD_NATIVE_FAILED:0;
 if(!status)return luaL_error(L,"native_ui report must be \"ok\" or \"failed\"");
 unsigned wait=0;
 if(!lua_isnoneornil(L,3)){
  if(!lua_isinteger(L,3)||lua_tointeger(L,3)<=0||lua_tointeger(L,3)>0xffffffffLL)return luaL_error(L,"native_ui report wait must be the wait number of the action's event");
  wait=(unsigned)lua_tointeger(L,3);
 }
 if(status==MOD_NATIVE_OK&&lua_type(L,2)==LUA_TTABLE){
  OnlineAddonDetails d={.mode=ONLINE_ADDON_MODE_DEFAULT};
  char passcode[ONLINE_ADDON_PASSCODE_MAX+1],field[ONLINE_ADDON_FIELD_MAX+1],label[ONLINE_ADDON_LABEL_MAX+1],status[ONLINE_ADDON_STATUS_MAX+1];
  lua_pushvalue(L,2);
  if(details_text(L,"passcode",ONLINE_ADDON_PASSCODE_MAX,passcode)){
   if(!mod_native_ui_passcode_valid(passcode))return luaL_error(L,"native_ui passcode must be 1 to %d letters, digits or hyphens",ONLINE_ADDON_PASSCODE_MAX);
   d.passcode=passcode;
  }
  lua_pushliteral(L,"mode");lua_rawget(L,-2);
  if(!lua_isnil(L,-1)){
   const char *mode=lua_type(L,-1)==LUA_TSTRING?lua_tostring(L,-1):NULL;
   if(mode&&!strcmp(mode,"created"))d.mode=ONLINE_ADDON_MODE_CREATED;else if(mode&&!strcmp(mode,"joined"))d.mode=ONLINE_ADDON_MODE_JOINED;
   else if(mode&&!strcmp(mode,"in_squad"))d.mode=ONLINE_ADDON_MODE_IN_SQUAD;else return luaL_error(L,"native_ui mode must be \"created\", \"joined\" or \"in_squad\"");
  }
  lua_pop(L,1);
  details_short_text(L,"field",ONLINE_ADDON_FIELD_MAX,field,&d.field);details_short_text(L,"label",ONLINE_ADDON_LABEL_MAX,label,&d.label);details_short_text(L,"status",ONLINE_ADDON_STATUS_MAX,status,&d.status);
  lua_pushboolean(L,mod_native_ui_report_details(m->package->id,wait,&d));return 1;
 }
 const char *text=NULL;
 if(!lua_isnoneornil(L,2)){
  if(lua_type(L,2)!=LUA_TSTRING)return luaL_error(L,"native_ui report text must be a string");
  text=lua_tostring(L,2);
  if(status!=MOD_NATIVE_FAILED)return luaL_error(L,"native_ui report text goes only with \"failed\"");
  if(!mod_native_ui_text_valid(text))return luaL_error(L,"native_ui report text must be 1 to %d printable ASCII characters (a newline is allowed)",MOD_NATIVE_TEXT_MAX);
 }
 lua_pushboolean(L,mod_native_ui_report_message(m->package->id,wait,status,text));return 1;
}

// host.native_ui.details_status(text): changes the text where the details screen's countdown is (1 to 8 printable ASCII characters, for example "2 / 4")
// while it is open. Returns true when accepted, false while no details screen is open, for another mod or for an add-on registered without details.
static int native_ui_details_status(lua_State *L){
 ModState *m=owner(L);
 if(lua_type(L,1)!=LUA_TSTRING)return luaL_error(L,"native_ui details_status text must be a string");
 const char *text=lua_tostring(L,1);
 if(!message_text_short_valid(text,ONLINE_ADDON_STATUS_MAX))return luaL_error(L,"native_ui details_status text must be 1 to %d printable ASCII characters",ONLINE_ADDON_STATUS_MAX);
 lua_pushboolean(L,mod_native_ui_details_status(m->package->id,text));return 1;
}

// host.native_ui.toast(text): the game's own toast (the red offline-refusal one) with the
// registered owner's words, while the native squad screen is open. 1 to 46 printable ASCII characters on one line; the
// game's text markup passes through ("[ST:col p1=red ]" makes it red). Returns true when accepted, false for another mod or no
// registration; a toast already on screen finishes first.
static int native_ui_toast(lua_State *L){
 ModState *m=owner(L);
 if(lua_type(L,1)!=LUA_TSTRING)return luaL_error(L,"native_ui toast text must be a string");
 const char *text=lua_tostring(L,1);
 if(!mod_native_ui_toast_valid(text))return luaL_error(L,"native_ui toast text must be 1 to %d printable ASCII characters on one line",MOD_NATIVE_TOAST_MAX);
 lua_pushboolean(L,mod_native_ui_toast(m->package->id,text));return 1;
}

// host.online.register_addon{version=1, create=?, join=?, friends=?, leave=?, details=?}. Startup only. Each handler value names a button id of this
// mod's own page; details={start=?} gives the add-on the game's details screen, and its start names the button of the screen's Start button. The host fills one OnlineAddon (runtime/host.h) whose handlers hand the card to that button's action as a native
// intent, as a Mods overlay press would, and passes it to online_addon_register. create, join or friends is needed; leave is the
// handler for the player leaving the add-on's squad (the details screen's Leave button runs it too). Returns true, or nil plus "unsupported" (wrong build), "unavailable" (not at
// startup), "full" (another mod holds the registration, or this one already registered an add-on) or "refused" (the Online
// routing took no add-on: a late call, or one already registered). Only copied strings enter the registry.
static int online_register_addon(lua_State *L){
 ModState *m=owner(L);if(m->restart)return registered_before(L,1);if(m->phase!=5||too_late(m)){lua_pushnil(L);lua_pushliteral(L,"unavailable");return 2;}
 luaL_checktype(L,1,LUA_TTABLE);
 lua_getfield(L,1,"version");lua_Integer version=lua_isinteger(L,-1)?lua_tointeger(L,-1):0;lua_pop(L,1);
 if(version!=1){lua_pushnil(L);lua_pushliteral(L,"unsupported");return 2;}
 ModNativeUi r={0};snprintf(r.owner,sizeof r.owner,"%s",m->package->id);
 static const char *const keys[]={"friends","create","join","leave"};
 static const unsigned slot[]={MOD_NATIVE_PLAY_WITH_FRIENDS,MOD_NATIVE_CREATE_PRIVATE,MOD_NATIVE_PLAY_PRIVATE,MOD_NATIVE_LEAVE};
 for(int i=0;i<4;++i){
  lua_getfield(L,1,keys[i]);
  if(!lua_isnil(L,-1)){
   size_t n;const char *v=lua_type(L,-1)==LUA_TSTRING?lua_tolstring(L,-1,&n):NULL;
   if(!v||!n||n>=sizeof r.action[0]||memchr(v,0,n))return luaL_error(L,"invalid online add-on action");
   memcpy(r.action[slot[i]],v,n);
  }
  lua_pop(L,1);
 }
 lua_getfield(L,1,"details");
 if(!lua_isnil(L,-1)){
  if(!lua_istable(L,-1))return luaL_error(L,"details must be a table");
  lua_getfield(L,-1,"start");
  if(!lua_isnil(L,-1)){
   size_t n;const char *v=lua_type(L,-1)==LUA_TSTRING?lua_tolstring(L,-1,&n):NULL;
   if(!v||!n||n>=sizeof r.action[0]||memchr(v,0,n))return luaL_error(L,"invalid online add-on action");
   memcpy(r.action[MOD_NATIVE_DETAILS_START],v,n);
  }
  lua_pop(L,1);
 }
 int details=!lua_isnil(L,-1);lua_pop(L,1);
 if(!r.action[MOD_NATIVE_PLAY_WITH_FRIENDS][0]&&!r.action[MOD_NATIVE_CREATE_PRIVATE][0]&&!r.action[MOD_NATIVE_PLAY_PRIVATE][0])return luaL_error(L,"online add-on names no handler");
 r.features=MOD_NATIVE_ADDON|(details?MOD_NATIVE_DETAILS:0);
 const char *error=mod_native_ui_register_addon(&r);
 if(!error)m->at_start=1;
 char line[128];snprintf(line,sizeof line,"mods: %s online add-on %s",m->package->id,error?error:"accepted");m->runtime->log(line);
 if(error){lua_pushnil(L);lua_pushstring(L,error);return 2;}
 lua_pushboolean(L,1);return 1;
}
// api=2 (mod_game.h): actions the game does at its next safe point. Numbers are whole, 0 to 4294967295; an action
// that is refused returns false (the reason is in the log).
// Asked once per change of the mods (mod_game_let_in_generation), not per event: it is on every listener's path.
static int let_in(ModState *m){
    if(!m->package->json)return 1;
    uint32_t g=mod_game_let_in_generation();
    if(!m->let_gen||m->let_gen!=g){m->let_ok=mod_game_let_in(m->package->id);m->let_gen=g;}
    return m->let_ok;
}
static uint32_t whole(lua_State *L,int i){lua_Integer v=luaL_checkinteger(L,i);if(v<0||v>4294967295LL)luaL_error(L,"a whole number from 0 to 4294967295");return (uint32_t)v;}
// host.answer.set(question, value): a question the game doesn't ask is an error (host.has("answer.<question>") tells).
static int answer_set(lua_State *L){ModState *m=owner(L);const char *name=luaL_checkstring(L,1);uint32_t v=whole(L,2);if(!mod_game_question(name))return luaL_error(L,"the game asks no such question");lua_pushboolean(L,let_in(m)&&mod_game_answer(m->package->id,name,v)>0);return 1;}
static int action_flag(lua_State *L){ModState *m=owner(L);const char *name=luaL_checkstring(L,1);uint32_t v=whole(L,2);lua_pushboolean(L,let_in(m)&&mod_game_flag(m->package->id,name,v));return 1;}
static int action_give(lua_State *L){ModState *m=owner(L);uint32_t t=whole(L,1),id=whole(L,2),n=whole(L,3);lua_pushboolean(L,let_in(m)&&mod_game_give(m->package->id,t,id,n));return 1;}
static int action_toast(lua_State *L){ModState *m=owner(L);size_t n;const char *text=luaL_checklstring(L,1,&n);if(!n||n>MOD_GAME_TOAST_BYTES||!mod_text_valid(text,n))return luaL_error(L,"a toast is 1 to 95 bytes of text");lua_pushboolean(L,let_in(m)&&mod_game_toast(m->package->id,text));return 1;}
static int action_tutorial(lua_State *L){ModState *m=owner(L);lua_pushboolean(L,let_in(m)&&mod_game_tutorial(m->package->id));return 1;}
// api=2: the package's feats on the Feats screen (mod_feats.h). register{title=, compact=, records={{id=, name=, desc=, goals=}}},
// once, in init; a text is a string (English) or a table of languages with "en" among them.
static void feats_string(lua_State *L,ModFeatText *t,const char *lang,size_t lang_len,size_t max,const char *what){
    size_t n=0;const char *s=lua_type(L,-1)==LUA_TSTRING?lua_tolstring(L,-1,&n):NULL;
    if(!s||!mod_feats_text(t,lang,lang_len,s,n,max))luaL_error(L,"feats: %s is 1 to %d bytes of text, or a table of languages (%d at most)",what,(int)max,(int)MOD_FEAT_LANGS);
}
static void feats_text(lua_State *L,int table,const char *what,ModFeatText *t,size_t max){
    lua_getfield(L,table,what);memset(t,0,sizeof *t);
    if(!lua_istable(L,-1))feats_string(L,t,"en",2,max,what);
    else{int at=lua_gettop(L);lua_pushnil(L);
        while(lua_next(L,at)){
            size_t n=0;const char *lang=lua_type(L,-2)==LUA_TSTRING?lua_tolstring(L,-2,&n):NULL;
            if(!lang)luaL_error(L,"feats: %s: a table of languages is {en=\"...\"}",what);
            feats_string(L,t,lang,n,max,what);lua_pop(L,1);
        }
    }
    lua_pop(L,1);
}
static void feats_keys(lua_State *L,int table,const char *const *keys,const char *where){
    lua_pushnil(L);
    while(lua_next(L,table)){
        const char *k=lua_type(L,-2)==LUA_TSTRING?lua_tostring(L,-2):NULL;int i=0;
        while(k&&keys[i]&&strcmp(k,keys[i]))++i;
        if(!k||!keys[i])luaL_error(L,"feats: %s has no such key: %s",where,k?k:"(not a name)");
        lua_pop(L,1);
    }
}
static int feats_register(lua_State *L){
    static ModFeatSet set;   // large, and the mod worker's alone
    static const char *const page[]={"title","compact","records",NULL},*const record[]={"id","name","desc","goals",NULL};
    ModState *m=owner(L);if(m->restart)return registered_before(L,0);
    if(m->phase!=5)return luaL_error(L,"host.feats.register is for init");
    if(m->feats)return luaL_error(L,"this mod has registered its feats");
    luaL_checktype(L,1,LUA_TTABLE);memset(&set,0,sizeof set);feats_keys(L,1,page,"the registration");
    feats_text(L,1,"title",&set.title,MOD_FEAT_NAME_MAX);
    lua_getfield(L,1,"compact");
    if(!lua_isnil(L,-1)){if(!lua_isboolean(L,-1))return luaL_error(L,"feats: compact is true or false");set.compact=lua_toboolean(L,-1)?1:-1;}
    lua_pop(L,1);
    lua_getfield(L,1,"records");if(!lua_istable(L,-1))return luaL_error(L,"feats: records is a list");
    const int records=lua_gettop(L);const lua_Integer n=(lua_Integer)lua_rawlen(L,records);
    if(n<1||n>MOD_FEATS_PER_MOD)return luaL_error(L,"feats: a mod has 1 to %d records",(int)MOD_FEATS_PER_MOD);
    for(set.n=0;set.n<n;++set.n){
        ModFeat *f=&set.feat[set.n];
        lua_rawgeti(L,records,set.n+1);if(!lua_istable(L,-1))return luaL_error(L,"feats: a record is a table");
        const int at=lua_gettop(L);feats_keys(L,at,record,"a record");
        lua_getfield(L,at,"id");size_t len=0;const char *id=lua_type(L,-1)==LUA_TSTRING?lua_tolstring(L,-1,&len):NULL;
        if(!id||len>MOD_FEAT_ID_MAX||strlen(id)!=len)return luaL_error(L,"feats: a record's id is 1 to %d letters",(int)MOD_FEAT_ID_MAX);
        memcpy(f->id,id,len+1);lua_pop(L,1);
        feats_text(L,at,"name",&f->name,MOD_FEAT_NAME_MAX);feats_text(L,at,"desc",&f->desc,MOD_FEAT_DESC_MAX);
        lua_getfield(L,at,"goals");if(!lua_istable(L,-1)||lua_rawlen(L,-1)!=FEAT_TIERS)return luaL_error(L,"feats: goals are %d whole numbers",(int)FEAT_TIERS);
        for(int g=0;g<FEAT_TIERS;++g){lua_rawgeti(L,-1,g+1);f->goals[g]=whole(L,-1);lua_pop(L,1);}
        lua_pop(L,2);
    }
    lua_pop(L,1);
    char err[200];
    if(!mod_game_feats_declare(m->package->id,&set,err,sizeof err))return luaL_error(L,"feats: %s",err);
    m->feats=1;return 0;
}
// host.feats.add(id, n) and host.feats.raise(id, value): false when the package has no such feat.
static int feats_report(lua_State *L,int raise){ModState *m=owner(L);const char *id=luaL_checkstring(L,1);uint32_t v=whole(L,2);lua_pushboolean(L,let_in(m)&&mod_game_feat(m->package->id,id,raise,v));return 1;}
static int feats_report_add(lua_State *L){return feats_report(L,0);}
static int feats_report_raise(lua_State *L){return feats_report(L,1);}
// api=2: the package's own flags (declared in its mod.json), read back; nil when it has no such one.
static int flag_get(lua_State *L){ModState *m=owner(L);uint32_t v;if(!mod_game_flag_get(m->package->id,luaL_checkstring(L,1),&v))lua_pushnil(L);else lua_pushinteger(L,v);return 1;}
// api=2: a value of the package's own rules (its mod.json "logic", runtime/mod_rules.c) by name; nil when its rules have none.
static int value_get(lua_State *L){ModState *m=owner(L);uint32_t v;if(!mod_game_value_get(m->package->id,luaL_checkstring(L,1),&v))lua_pushnil(L);else lua_pushinteger(L,v);return 1;}
// api=2: what this build has, by name (docs/lua-mods.md, "Capabilities"): "game.<event>", "host.<call>" (dotted for
// the tables: "host.action.give") and the event fields added after api=2 ("event.seq", "event.time",
// "save.loaded.saved_version", "enemy.defeated.own"). A script asks before it uses something newer than the build it was written for.
static int has_name(const char *s,size_t n,int lua){
    static const char *const alone[]={"host.api","host.id","host.settings.register","host.provider.status",
        "host.provider.submit","host.ui.status","host.ui.enable","host.menu.register","host.native_ui.report",
        "host.native_ui.details_status","host.native_ui.toast","host.online.register_addon",
        "host.answer.set","host.feats.register","host.feats.add","host.feats.raise",
        "save.loaded.saved_version",NULL};   // what a .wasm script can't ask for
    static const char *const names[]={"host.has","host.settings.get","host.log","host.limits","host.flag","host.value","host.action.flag","host.action.give","host.action.toast","host.action.tutorial",
        "event.seq","event.time","enemy.defeated.own",NULL};
    int has=(n>5&&n<29&&!memcmp(s,"game.",5)&&mod_game_kind(s+5))||(lua&&n>7&&!memcmp(s,"answer.",7)&&mod_game_question(s+7));
    for(int i=0;!has&&names[i];++i)has=!strcmp(s,names[i]);
    for(int i=0;lua&&!has&&alone[i];++i)has=!strcmp(s,alone[i]);
    return has;
}
static int host_has(lua_State *L){size_t n;const char *s=luaL_checklstring(L,1,&n);lua_pushboolean(L,has_name(s,n,1));return 1;}
// api=2: this build's limits, read at run time instead of taken from the docs (they may change in any build).
static void push_limits(lua_State *L){
    static const struct { const char *name; lua_Integer value; } limits[]={
        {"mods",MOD_LIMIT},{"memory",MOD_MEMORY_LIMIT},{"memory_total",MOD_MEMORY_TOTAL},{"steps_per_call",CALL_BUDGET},{"steps_per_event",DISPATCH_BASE+DISPATCH_FLOOR},
        {"steps_floor",DISPATCH_FLOOR},{"event_queue",MOD_GAME_QUEUE},{"action_queue",MOD_GAME_ACTION_QUEUE},
        {"actions_per_frame",MOD_GAME_ACTIONS_PER_FRAME},{"toast_bytes",MOD_GAME_TOAST_BYTES}};
    lua_createtable(L,0,(int)(sizeof limits/sizeof limits[0]));
    for(size_t i=0;i<sizeof limits/sizeof limits[0];++i){lua_pushinteger(L,limits[i].value);lua_setfield(L,-2,limits[i].name);}
    if(owner(L)->runtime->author){lua_pushinteger(L,DISPATCH_FLOOR);lua_setfield(L,-2,"steps_per_event");}   // author mode: the floor alone
}
// What a script run by an engine asks for: the calls of api=2 with the checks Lua's have (mod_calls.json names them for authors).
static const char *host_ask(void *mod,const WasmModAsk *k,uint32_t *out){
    static const struct { const char *name; uint32_t value; } limits[]={
        {"mods",MOD_LIMIT},{"memory",MOD_WASM_MEMORY},{"steps_per_call",MOD_WASM_STEPS},{"steps_per_event",MOD_WASM_STEPS},
        {"steps_floor",MOD_WASM_STEPS},{"event_queue",MOD_GAME_QUEUE},{"action_queue",MOD_GAME_ACTION_QUEUE},
        {"actions_per_frame",MOD_GAME_ACTIONS_PER_FRAME},{"toast_bytes",MOD_GAME_TOAST_BYTES}};
    ModState *m=mod;const char *id=m->package->id;char text[97];int known=1;*out=0;
    if(k->what==WASM_ASK_LOG){
        if(k->len>256)return "log exceeds 256 bytes";
        if(m->logs++<16)message(m,"log",k->text,k->len);
        return NULL;
    }
    if(k->what==WASM_ASK_TUTORIAL){*out=let_in(m)&&mod_game_tutorial(id);return NULL;}
    if(k->what==WASM_ASK_GIVE){*out=let_in(m)&&mod_game_give(id,k->a,k->b,k->c);return NULL;}
    const int fits=k->len<sizeof text&&!memchr(k->text,0,k->len);
    if(fits)memcpy(text,k->text,k->len),text[k->len]=0;else text[0]=0;   // too long or with a 0 in it: a name nothing has
    switch(k->what){
    case WASM_ASK_HAS:*out=(uint32_t)has_name(text,strlen(text),0);break;
    case WASM_ASK_LIMIT:for(size_t i=0;i<sizeof limits/sizeof limits[0];++i)if(!strcmp(limits[i].name,text))*out=limits[i].value;break;
    case WASM_ASK_FLAG:known=mod_game_flag_get(id,text,out);break;
    case WASM_ASK_VALUE:known=mod_game_value_get(id,text,out);break;
    case WASM_ASK_SETTING:known=0;break;
    case WASM_ASK_SET_FLAG:*out=let_in(m)&&mod_game_flag(id,text,k->a);break;
    case WASM_ASK_TOAST:
        if(!fits||!k->len||k->len>MOD_GAME_TOAST_BYTES||!mod_text_valid(text,k->len))return "a toast is 1 to 95 bytes of text";
        *out=let_in(m)&&mod_game_toast(id,text);break;
    default:return "asked for something this build does not have";
    }
    if(!known)*out=0;
    if(!known&&!m->unknown++){char line[160];snprintf(line,sizeof line,"asks for \"%s\", which its mod.json does not have: 0",text);message(m,"log",line,strlen(line));}
    return NULL;
}
