// The Lua host's way to the game (mod_game.h): mod events copied into a queue for the mod worker, and a package's
// answers and actions handed to mod_rules.c and mod_events.c.
#include "mod_game.h"
#include "dev_warp.h"
#include "host.h"
#include "mod_events.h"
#include "mod_internal.h"
#include "mod_rules.h"
#include "mod_state.h"
#include "mod_tutorials.h"
#include "romfs_mods.h"
#include "platform/platform.h"
#include "test_hooks.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

enum { QUEUE = MOD_GAME_QUEUE };
_Static_assert(MOD_GAME_ACTION_QUEUE == MOD_ACT_QUEUE && MOD_GAME_ACTIONS_PER_FRAME == MOD_ACT_PER_FRAME &&
               MOD_GAME_TOAST_BYTES == MOD_ACT_TEXT - 1, "host.limits says what mod_events.c does");
static PlatMutex qlock = PLAT_MUTEX_INIT;
static ModGameEvent queue[QUEUE + 1];   // one more for a save.loaded: it is never dropped, since a mod stopped in a
                                        // game event comes back as it is taken (mod_runtime.c revive)
static unsigned head, tail, dropped;   // under qlock
static uint32_t seqs[MOD_GAME_KINDS];   // under qlock: events of each kind heard, dropped ones too (e.seq)
static atomic_uint wanted;             // a bit per kind some package listens for, each listened to once
static void (*_Atomic wake)(void);

int mod_game_kind(const char *name) {
    const int k = mod_event_kind(name);
    return k > 0 && k < MOD_GAME_KINDS ? k : 0;
}

static void fill(const ModEvent *e, ModGameEvent *g) {
    memset(g, 0, sizeof *g);
    g->kind = (int)e->kind;
    snprintf(g->name, sizeof g->name, "%s", mod_event_name(e->kind));
    for (const char *f; g->n < MOD_GAME_FIELDS && (f = mod_event_field(e->kind, g->n)); g->n++)
        snprintf(g->field[g->n], sizeof g->field[g->n], "%s", f), g->value[g->n] = e->a[g->n];
}

// On the thread that fired the event: a copy into the queue, then a wake that never waits.
static void heard(const ModEvent *e, void *user) {
    (void)user;
    ModGameEvent g;
    fill(e, &g);
    g.fired_ns = kern_now_ns();
    plat_mutex_lock(&qlock);
    if (g.kind > 0 && g.kind < MOD_GAME_KINDS) g.seq = ++seqs[g.kind];   // a gap a script can see when one is dropped
    if (tail - head < QUEUE || (g.kind == MOD_EV_SAVE_LOADED && tail - head < QUEUE + 1)) queue[tail++ % (QUEUE + 1)] = g;
    else if (dropped++ % 64 == 0) rt_log("mod game: the Lua event queue is full; %u event(s) dropped so far", dropped);
    plat_mutex_unlock(&qlock);
    void (*w)(void) = atomic_load(&wake);
    if (w) w();
}

// Only the kinds a package listens for get a listener, so the events nobody wants (and the game watch behind them)
// stay idle.
void mod_game_want(int kind) {
    if (kind <= 0 || kind >= MOD_GAME_KINDS || kind >= MOD_EV_KINDS) return;
    const unsigned bit = 1u << kind;
    if (atomic_fetch_or(&wanted, bit) & bit) return;
    if (!mod_events_listen((uint32_t)kind, heard, NULL)) atomic_fetch_and(&wanted, ~bit);   // full: the next want tries again
}

int mod_game_take(ModGameEvent *out) {
    plat_mutex_lock(&qlock);
    const int got = head != tail;
    if (got) *out = queue[head++ % (QUEUE + 1)];
    plat_mutex_unlock(&qlock);
    return got;
}

uint64_t mod_game_now_ns(void) { return kern_now_ns(); }

void mod_game_set_wake(void (*w)(void)) { atomic_store(&wake, w); }

// Asked by this game too, not only known: the hooks are the 2.0.0 game's. Not taken from the capabilities, which are
// registered (runtime/boot.c) only after the scripts' init has run.
int mod_game_question(const char *name) { return mod_question(name) >= 0 && dev_warp_available(); }
int mod_game_answer(const char *owner, const char *name, uint32_t value) {
    return mod_game_question(name) ? mod_rules_script_answer(owner, name, value) : -1;
}
void mod_game_answers_drop(const char *owner) { mod_rules_script_drop(owner); }
int mod_game_flag(const char *owner, const char *name, uint32_t value) { return mod_action_flag(owner, name, value); }
int mod_game_give(const char *owner, uint32_t type, uint32_t id, uint32_t count) { return mod_action_item(owner, type, id, count); }
int mod_game_toast(const char *owner, const char *text) { return mod_action_toast(owner, text); }
int mod_game_tutorial(const char *owner) { return mod_tutorials_ask(owner); }

int mod_game_there(const char *owner) {
    char why[ROMFS_MOD_WHY];
    if (!romfs_mods_settled()) return 0;
    const uint32_t gen = romfs_mods_generation();   // the answers below may be of the mod before a switch or an update until all three have read it
    const int unmet = romfs_mods_unmet(owner, why, sizeof why);
    if (unmet == ROMFS_MOD_BUILDING || unmet == ROMFS_MOD_ROOM) return -1;
    return mod_state_read(gen) && mod_rules_read(gen) && (unmet || mod_state_owner_on(owner));
}

int mod_game_features_known(void) { return mod_capabilities_ready(); }

int mod_game_loaded(ModGameEvent *e) {
    uint32_t a[MOD_EV_ARGS] = {0};
    if (!mod_events_loaded(a)) return 0;
    const ModEvent now = {.kind = MOD_EV_SAVE_LOADED, .a = {a[0]}};
    fill(&now, e);
    e->fired_ns = kern_now_ns();
    int coming = 0;
    plat_mutex_lock(&qlock);
    for (unsigned i = head; i != tail; i++) coming |= queue[i % (QUEUE + 1)].kind == MOD_EV_SAVE_LOADED;
    e->seq = seqs[MOD_EV_SAVE_LOADED];
    plat_mutex_unlock(&qlock);
    return !coming;
}

int mod_game_feats_declare(const char *owner, const ModFeatSet *set, char *err, size_t cap) {
    return mod_feats_declare(owner, MOD_FEATS_SCRIPT, set, err, cap);
}
void mod_game_feats_drop(const char *owner) { mod_feats_drop(owner, MOD_FEATS_SCRIPT); }
int mod_game_feat(const char *owner, const char *id, int raise, uint32_t value) { return mod_feats_report(owner, id, raise, value); }

int mod_game_flag_get(const char *owner, const char *name, uint32_t *value) { return mod_state_flag_value(owner, name, value); }
int mod_game_value_get(const char *owner, const char *name, uint32_t *value) {
    int found;
    *value = mod_rules_value(owner, name, &found);
    return found;
}
int mod_game_saved_version(const char *owner, char *out, int cap) { return mod_state_saved_version(owner, out, cap); }

_Static_assert(MOD_GAME_OWNERS >= MOD_LIMIT, "a let-in answer for every Lua package");
_Static_assert(MOD_RULES_SCRIPT_ANSWERS >= MOD_LIMIT * MOD_QUESTIONS, "room for every Lua package's answers");

uint32_t mod_game_let_in_generation(void) { return mod_rules_mods_generation() + 1; }

int mod_game_let_in(const char *owner) {
    // The script of a mod that waits for the next start runs on while its data half follows the Mods tab: a mod switched off
    // since it was on is left out, so it is never half on.
    static struct { char id[65]; uint32_t gen; int ok; } seen[MOD_GAME_OWNERS];   // the mod worker's alone
    const uint32_t gen = mod_rules_mods_generation();
    int i = 0;
    while (i < MOD_GAME_OWNERS && seen[i].id[0] && strcmp(seen[i].id, owner)) i++;
    if (i < MOD_GAME_OWNERS && seen[i].id[0] && seen[i].gen == gen) return seen[i].ok;
    const int first = i >= MOD_GAME_OWNERS || !seen[i].id[0];
    char why[ROMFS_MOD_WHY];
    int ok = romfs_mods_unmet(owner, why, sizeof why) == 0;
    if (ok && mod_rules_mod_off(owner))
        ok = 0, snprintf(why, sizeof why, "it was switched off in the Mods tab");
    // Before the first look at the mods (a script's init) the capabilities a mod requires aren't registered yet: no
    // now, asked again after it, and nothing to tell.
    if (!gen) return ok;
    if (i < MOD_GAME_OWNERS) {
        if ((first || seen[i].ok != ok) && !ok)
            rt_log("mod game: %s is left out as a data mod, so its script hears no game event and changes nothing: %s", owner, why);
        snprintf(seen[i].id, sizeof seen[i].id, "%s", owner), seen[i].gen = gen, seen[i].ok = ok;
    }
    return ok;
}

// XCX_MOD_EVENTS_TEST=log (test builds): how long a game event takes from the thread that fired it to the end of the
// Lua handlers that heard it, the queue and the wake included, for the budgets in docs/mod-logic.md.
void mod_game_delivered(const ModGameEvent *e) {
    static int logging = -1;
    static uint64_t n, sum, worst;   // the mod worker's alone
    if (logging < 0) {
        const char *v = TEST_HOOKS_ON() ? test_key("XCX_MOD_EVENTS_TEST") : NULL;
        logging = v && !strcmp(v, "log");
    }
    if (!logging || !e->fired_ns) return;
    const uint64_t us = (kern_now_ns() - e->fired_ns) / 1000;
    n++, sum += us, worst = us > worst ? us : worst;
    rt_log("mod game: %s heard %llu us after it fired (mean %llu, slowest %llu, over %llu)", e->name,
           (unsigned long long)us, (unsigned long long)(sum / n), (unsigned long long)worst, (unsigned long long)n);
}
