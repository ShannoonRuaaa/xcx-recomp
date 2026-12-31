// Ordinary-game lifecycle adapter. Lua executes only on this dedicated host thread.
#include "mods.h"
#include "mod_internal.h"
#include "mod_boot.h"
#include "mod_game.h"
#include "mod_in_play.h"
#include "mod_library.h"
#include "mod_menu.h"
#include "mod_native_ui.h"
#include "platform/platform.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern void rt_log(const char *format,...);
static PlatMutex lock=PLAT_MUTEX_INIT;
static PlatCond condition=PLAT_COND_INIT;
static PlatThread *thread;
static ModPlan *plan;
static atomic_int stopping;
static uint32_t worker_id;
static int started, ready, closing;
static int begun;                     // under lock: rt_mods_start is through
static int switched;                  // under lock: the lists of mods changed, the worker reads them
static char mods_root[4096];          // set once, before the worker
static void log_message(const char *message) { rt_log("%s",message); }
static int cancelled(void) { return atomic_load_explicit(&stopping,memory_order_acquire); }
// Which of them can start and stop while the game runs: mods described by a mod.json with nothing that waits for a start, and at the start
// also with no mod beside them that needs them: that one has a mod.ini and runs until the next start, on what it started with. In play
// nothing that runs needs a mod that is only now turned on.
static void mark_in_play(ModPlan *p,int start) {
    char dir[4200];
    for(int i=0;i<p->count;++i){ModPackage *m=&p->mods[i];
        if(!m->enabled||m->rejected)continue;
        m->at_start=snprintf(dir,sizeof dir,"%s/%s",p->root,m->id)>=(int)sizeof dir||!mod_in_play(dir);
        m->in_play=!m->at_start&&!(start&&mod_package_needed(p,i));}
}
static void said_before(const char *message) { (void)message; }   // what is wrong with a package is logged at the first look, not at each
// The player turned a mod on or off, or the library updated one: read the lists again (first), once; *now is kept while scripts wait for
// their mod's rules and data, which come in at the game's own next look at its list. How many wait.
static int read_again(ModRuntime *runtime,ModPlan **now,int wait,int first) {
    if(first)mod_packages_free(*now),*now=NULL;
    if(!*now){
        *now=mod_packages_look(mods_root,first?log_message:said_before);
        if(!*now)return wait;   // the list can't be read: it may be being written
        mark_in_play(*now,0);
    }
    const int waiting=mod_runtime_switch(runtime,*now,wait);
    if(!waiting)mod_packages_free(*now),*now=NULL;
    return waiting;
}
// A script whose library is still being made at the start (runtime/wasm_make.c), or could not be made, which the player's turning the mod
// off and on tries again, is taken out of this plan, so that it comes in as one turned on in play does, once the library is there: also
// one that another mod needs, which can't run before the next start either way. An update of it waits for the next start all the same, as
// that of any mod that was on at this one (mod_journal_ran).
// One that can't start in play stays, and says why it doesn't run.
static int hold_back(ModPlan *p) {
    int held=0;
    for(int i=0;i<p->count;++i){ModPackage *m=&p->mods[i];if(m->wasm&&!m->rejected&&!m->at_start&&mod_runtime_made(m)<=0)m->enabled=0,m->rejected=1,held=1;}
    return held;
}
static void worker(void *unused) {
    (void)unused;
    plat_mutex_lock(&lock); worker_id=plat_thread_id(); plat_mutex_unlock(&lock);
    ModRuntime *runtime=mod_runtime_start(plan,log_message,cancelled);
    if(!runtime) {
        plat_mutex_lock(&lock);ready=1;worker_id=0;plat_cond_broadcast(&condition);plat_mutex_unlock(&lock);
        return; // Startup failure has no Lua states or work to dispatch.
    }
    // This event means host mod startup, not game readiness or a guest scheduler point.
    while (!cancelled() && mod_runtime_event(runtime,cancelled)) plat_sleep_ms(1);
    plat_mutex_lock(&lock); ready=1; plat_cond_broadcast(&condition);
    // Looks at the lists while scripts wait: for their rules and data every 50 ms, for 5 s at most (a script works without, and its mod may
    // have none that will ever come in), and for a library being made every second (the maker says when it is done).
    int waiting=0,first=0;uint64_t until=0,next=0;ModPlan *now=NULL;
    while (!cancelled()) {
        uint64_t t=plat_now_ms();
        if(switched)switched=0,waiting=first=1,next=t,until=t+5000;
        plat_mutex_unlock(&lock);
        if(waiting&&t>=next)waiting=read_again(runtime,&now,t<until,first),first=0,next=plat_now_ms()+(t<until?50:1000);
        int processed=mod_runtime_actions(runtime,cancelled);
        plat_mutex_lock(&lock);
        if(!cancelled()&&!switched) plat_cond_wait_ms(&condition,&lock,processed?1:waiting?50:100);
    }
    plat_mutex_unlock(&lock);
    mod_packages_free(now);
    mod_runtime_stop(runtime);
}
static void wake_worker(void) {plat_mutex_lock(&lock);plat_cond_broadcast(&condition);plat_mutex_unlock(&lock);}
// From the game's threads (mod_game.c): a wake that never waits. When the lock is busy the worker is awake or about to
// look again within its idle wait.
static void wake_worker_try(void) {if(plat_mutex_trylock(&lock)){plat_cond_broadcast(&condition);plat_mutex_unlock(&lock);}}
// From the mod library's thread, once a change is in the lists, from the maker's when a mod's library is made or can't be, and from whichever
// thread looks at the list of mods (romfs_mods.c, rebuild) when a co-op room keeps one out. A game
// started with no script on has no worker yet; rt_mods_start makes it, or is done first.
void rt_mods_look_again(void) {
    plat_mutex_lock(&lock);
    switched=1;
    if(begun&&!thread&&!closing&&!cancelled()) {
        plan=calloc(1,sizeof *plan);
        if(plan) {
            extern const char rt_game_name[];
            strcpy(plan->root,mods_root);snprintf(plan->game_id,sizeof plan->game_id,"%s",rt_game_name);
            thread=plat_thread_new(worker,NULL,"xcx-mods");
            if(!thread){mod_packages_free(plan);plan=NULL;log_message("mods: worker creation failed");}
        }
    }
    plat_cond_broadcast(&condition);
    plat_mutex_unlock(&lock);
}
void rt_mods_author(unsigned seed) { mod_runtime_author(seed); }
int rt_mods_author_on(void) { return mod_runtime_author_on(); }
void rt_mods_start(void) {
    if (started) return;
    started=1;
    char settings[4096]={0};
    if(plat_exe_path(settings,sizeof settings)) {
        char *s=strrchr(settings,'/'),*b=strrchr(settings,'\\');if(b&&(!s||b>s))s=b;
        if(s && (size_t)(s-settings)+14<sizeof settings)strcpy(s+1,"mod-settings");else settings[0]=0;
    }
    mod_ui_reset(settings);
    if (mod_boot_without_mods()) return;   // the list of Lua mods that run is empty, not unknown (mod_ui_host_started); what is switched waits
    char root[4096]; const char *configured=getenv("XCX_MOD_DIR");
    if (configured) {
#ifdef _WIN32
        int absolute=(strlen(configured)>2 && configured[1]==':' && (configured[2]=='/' || configured[2]=='\\'));
#else
        int absolute=configured[0]=='/';
#endif
        if (!absolute || strlen(configured)>=sizeof root) { log_message("mods: XCX_MOD_DIR must be an absolute bounded path"); return; }
        strcpy(root,configured);
    } else {
        if (!plat_exe_path(root,sizeof root)) return;
        char *slash=strrchr(root,'/'), *back=strrchr(root,'\\'); if (back && (!slash || back>slash)) slash=back;
        if (!slash || (size_t)(slash-root)+6>=sizeof root) return;
        strcpy(slash+1,"mods");
    }
    mod_menu_reset();mod_native_ui_reset();mod_native_ui_set_wake(wake_worker);mod_game_set_wake(wake_worker_try);
    extern int rt_native_ui_capable(void);mod_native_ui_support(rt_native_ui_capable());
    mod_menu_support(rt_mod_menu_capable());
    strcpy(mods_root,root);
    modlib_on_switch(rt_mods_look_again);
    plan=mod_packages_read(root,log_message);
    if(plan)mark_in_play(plan,1);
    // The loader compares schema-2 requirements with actual linked game metadata.
    if(plan){extern const char rt_game_name[];snprintf(plan->game_id,sizeof plan->game_id,"%s",rt_game_name);}
    if(plan&&hold_back(plan)){plat_mutex_lock(&lock);switched=1;plat_mutex_unlock(&lock);}
    plat_mutex_lock(&lock);
    begun=1;
    if (!plan) { plat_mutex_unlock(&lock); return; } // No enabled valid package: no worker, Lua state or event queue.
    thread=plat_thread_new(worker,NULL,"xcx-mods");
    if (!thread) { plat_mutex_unlock(&lock); mod_packages_free(plan); plan=NULL; log_message("mods: worker creation failed"); mod_ui_start_failed("Mod worker creation failed; restart to retry."); return; }
    while (!ready) plat_cond_wait(&condition,&lock);
    plat_mutex_unlock(&lock);
}
void rt_mods_shutdown(void) {
    mod_menu_support(0);mod_menu_invalidate();mod_native_ui_support(0);mod_native_ui_invalidate();mod_native_ui_set_wake(NULL);mod_game_set_wake(NULL);
    plat_mutex_lock(&lock);
    mod_ui_shutdown();
    atomic_store_explicit(&stopping,1,memory_order_release); plat_cond_broadcast(&condition);
    // Script API cannot request exit; retain this guard for native exit callers on our thread.
    if (worker_id && worker_id==plat_thread_id()) { plat_mutex_unlock(&lock); return; }
    while (closing) plat_cond_wait(&condition,&lock);
    PlatThread *joining=thread;
    if (!joining) { plat_mutex_unlock(&lock); return; }
    closing=1; plat_mutex_unlock(&lock);
    plat_thread_join(joining); // No host lock is held while a callback finishes.
    mod_packages_free(plan);
    plat_mutex_lock(&lock); plan=NULL; thread=NULL; closing=0; plat_cond_broadcast(&condition); plat_mutex_unlock(&lock);
}

int rt_mods_ui_submit(const ModAction *action) {
    if(cancelled() || !mod_ui_submit(action))return 0;
    plat_mutex_lock(&lock);plat_cond_broadcast(&condition);plat_mutex_unlock(&lock);return 1;
}

int rt_mods_set(const ModAction *action) {
    if(cancelled() || !mod_ui_native_submit(action))return 0;
    plat_mutex_lock(&lock);plat_cond_broadcast(&condition);plat_mutex_unlock(&lock);return 1;
}

int rt_mods_ui_intent(const ModIntent *intent) {
    if(cancelled()||!mod_ui_intent_submit(intent))return 0;
    plat_mutex_lock(&lock);plat_cond_broadcast(&condition);plat_mutex_unlock(&lock);return 1;
}
