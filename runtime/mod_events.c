// Mod events and actions (mod_events.h): named events fired from the runtime's existing hooks, and the queue of the
// changes that whatever listens asks for, done at one safe point on the game thread.
//
// Why a queue: a listener runs on the thread that fired the event, often the game thread in the middle of the game's own
// work (the defeat report is called from inside the battle's bookkeeping). Giving an item or setting a flag there would
// change the game's state under code that does not expect it. So a listener only asks; the game's frame update, before
// the field, battle and event updates run, does what was asked, the way an event script's own addItem would. The queue
// is small and bounded and refuses rather than waits: the game never waits for a mod. Its lock, like the Lua side's
// (runtime/mod_game.c), is held only to copy a few small records, never across a call into the game or into Lua, so a
// game thread that meets it held waits for a copy, not for a mod.
//
// Test hook XCX_MOD_EVENTS_TEST (runtime/cfg_rows/test_mod_events.inc, docs/testing.md): "log" logs every event and every
// chest roll (runtime/chest_roll.c);
// "toast" also puts a card up for each defeat; "item:<type>:<id>" also gives one of that item at the first defeat.
#include "mod_events.h"
#include "dev_warp.h"
#include "feats.h"
#include "game_field.h"
#include "host.h"
#include "mod_state.h"
#include "test_hooks.h"
#include "platform/platform.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define F_ADD_ITEM 0x700013f594ull   // the game's per-item add (dev_grant.c): (type, id, u32 *result, notify) -> 1 added

// ---- Events
static const char *const names[MOD_EV_KINDS] = {
    [MOD_EV_ENEMY_DEFEATED] = "enemy.defeated",
    [MOD_EV_SAVE_LOADED] = "save.loaded",
    [MOD_EV_ZONE_ENTERED] = "zone.entered",
    [MOD_EV_FAST_TRAVELED] = "fast.traveled",
    [MOD_EV_PARTY_WIPED] = "party.wiped",
    [MOD_EV_ZONE_MOVED] = "zone.moved",
    [MOD_EV_CITY_ENTERED] = "city.entered",
    [MOD_EV_CHEST_DROPPED] = "chest.dropped",
};
static struct { ModEventFn fn; void *user; } listeners[MOD_EV_KINDS][MOD_EV_LISTENERS];
static atomic_int nlisteners[MOD_EV_KINDS];
static atomic_uint fired[MOD_EV_KINDS], seq;
static PlatMutex listen_lock = PLAT_MUTEX_INIT;

const char *mod_event_name(uint32_t kind) { return kind && kind < MOD_EV_KINDS ? names[kind] : NULL; }

const char *mod_event_field(uint32_t kind, int i) {
    static const char *const defeated[] = {"row", "family", "kind", "own", NULL}, *const zone[] = {"zone", "from", NULL},
                             *const chest[] = {"row", "rank", NULL};
    const char *const *f = kind == MOD_EV_ENEMY_DEFEATED ? defeated : kind == MOD_EV_CHEST_DROPPED ? chest
                         : kind == MOD_EV_ZONE_ENTERED || kind == MOD_EV_ZONE_MOVED || kind == MOD_EV_CITY_ENTERED ? zone : NULL;
    for (int k = 0; f && k <= i; k++)
        if (!f[k]) return NULL;
    return f && i >= 0 ? f[i] : NULL;
}

int mod_event_kind(const char *name) {
    for (int k = 1; name && k < MOD_EV_KINDS; k++)
        if (!strcmp(names[k], name)) return k;
    return 0;
}

int mod_events_listen(uint32_t kind, ModEventFn fn, void *user) {
    if (!kind || kind >= MOD_EV_KINDS || !fn) return 0;
    plat_mutex_lock(&listen_lock);
    const int n = atomic_load(&nlisteners[kind]);
    if (n < MOD_EV_LISTENERS) {
        listeners[kind][n].fn = fn, listeners[kind][n].user = user;
        atomic_store_explicit(&nlisteners[kind], n + 1, memory_order_release);   // written before it is counted
    }
    plat_mutex_unlock(&listen_lock);
    return n < MOD_EV_LISTENERS;
}

void mod_event_fire(uint32_t kind, const uint32_t *a, int n) {
    if (!kind || kind >= MOD_EV_KINDS) return;
    atomic_fetch_add(&fired[kind], 1);
    const int nl = atomic_load_explicit(&nlisteners[kind], memory_order_acquire);
    if (!nl) return;
    ModEvent e = {.kind = kind, .seq = atomic_fetch_add(&seq, 1) + 1};
    for (int i = 0; a && i < n && i < MOD_EV_ARGS; i++) e.a[i] = a[i];
    for (int i = 0; i < nl; i++) listeners[kind][i].fn(&e, listeners[kind][i].user);
}

int mod_events_listened(uint32_t kind) {
    return kind && kind < MOD_EV_KINDS && atomic_load_explicit(&nlisteners[kind], memory_order_relaxed) > 0;
}

uint32_t mod_events_fired(uint32_t kind) {
    if (kind && kind < MOD_EV_KINDS) return atomic_load(&fired[kind]);
    uint32_t t = 0;
    for (int k = 1; k < MOD_EV_KINDS; k++) t += atomic_load(&fired[k]);
    return t;
}

// ---- Actions
typedef struct {
    uint8_t kind;
    char owner[65];            // a mod id: up to 64 bytes (runtime/mod_package.c)
    char text[MOD_ACT_TEXT];   // a flag's name, a toast's text
    uint32_t a, b, c;          // flag: value; item: type, id, count
    uint32_t loads;            // mod_state_save_loads() when it was asked for: the save it belongs to
} Action;

static PlatMutex qlock = PLAT_MUTEX_INIT;
static Action queue[MOD_ACT_QUEUE];
static unsigned qhead, qtail;     // under qlock; qtail - qhead waiting
static atomic_uint waiting;       // the same, for the frame hook's first look without the lock
static ModActionStats stats;      // under qlock

static void refused(const char *owner, const char *what, const char *why) {
    stats.refused++;
    if (stats.refused <= 16)   // the first ones with their reason, then a count now and then: a mod asking in a loop
        rt_log("mod events: %s's %s refused: %s", owner && owner[0] ? owner : "(no owner)", what, why);   // never floods
    else if (!(stats.refused % 256))
        rt_log("mod events: %u actions refused so far (the latest: %s's %s, %s)", stats.refused,
               owner && owner[0] ? owner : "(no owner)", what, why);
}

static int valid_owner(const char *owner) { return owner && owner[0] && strlen(owner) < sizeof(((Action *)0)->owner); }

static int push(const Action *a) {
    plat_mutex_lock(&qlock);
    const int room = qtail - qhead < MOD_ACT_QUEUE;
    if (room) {
        queue[qtail % MOD_ACT_QUEUE] = *a;
        qtail++;
        stats.queued++;
        atomic_store(&waiting, qtail - qhead);
    }
    plat_mutex_unlock(&qlock);
    return room;
}

static int ask(Action *a, const char *what) {
    if (!mod_state_on()) {   // XCX_MOD_STATE=0: no save state is ever current, so nothing would carry it out
        plat_mutex_lock(&qlock);
        refused(a->owner, what, "the mod state is off (XCX_MOD_STATE=0)");
        plat_mutex_unlock(&qlock);
        return 0;
    }
    a->loads = mod_state_save_loads();
    if (push(a)) return 1;
    plat_mutex_lock(&qlock);
    refused(a->owner, what, "the queue is full");
    plat_mutex_unlock(&qlock);
    return 0;
}

static void refuse(const char *owner, const char *what, const char *why) {
    plat_mutex_lock(&qlock);
    refused(owner, what, why);
    plat_mutex_unlock(&qlock);
}

int mod_action_flag(const char *owner, const char *name, uint32_t value) {
    if (!valid_owner(owner) || !name || !name[0] || strlen(name) >= MOD_ACT_TEXT) {
        refuse(owner, "flag", "no owner or no name");
        return 0;
    }
    const uint32_t type = mod_state_flag_type(owner, name);
    if (!type) {
        refuse(owner, "flag", "its mod.json declares no such flag, or the mod is off");
        return 0;
    }
    if (type < 32 && value >> type) {
        refuse(owner, "flag", "the value does not fit the flag's bits");
        return 0;
    }
    if (!dev_warp_available()) {
        refuse(owner, "flag", "this game build has no frame hook");
        return 0;
    }
    Action a = {.kind = MOD_ACT_FLAG, .a = value};
    snprintf(a.owner, sizeof a.owner, "%s", owner);
    snprintf(a.text, sizeof a.text, "%s", name);
    return ask(&a, "flag");
}

int mod_action_item(const char *owner, uint32_t type, uint32_t id, uint32_t count) {
    if (!valid_owner(owner)) {
        refuse(owner, "item", "no owner");
        return 0;
    }
    if (!type || type > 63 || type == 27 || !id || id > 8191 || !count || count > 99) {
        refuse(owner, "item", "type 1-63 but 27, id 1-8191, count 1-99");
        return 0;
    }
    if (!dev_warp_available()) {
        refuse(owner, "item", "this game build has no frame hook");
        return 0;
    }
    Action a = {.kind = MOD_ACT_ITEM, .a = type, .b = id, .c = count};
    snprintf(a.owner, sizeof a.owner, "%s", owner);
    return ask(&a, "item");
}

static int text_ok(const char *s) {
    size_t n = s ? strlen(s) : 0;
    if (!n || n >= MOD_ACT_TEXT) return 0;
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)s[i] < 0x20 || s[i] == 0x7f) return 0;
    return 1;
}

int mod_action_toast(const char *owner, const char *text) {
    if (!valid_owner(owner) || !text_ok(text)) {
        refuse(owner, "toast", "no owner, or a text that is empty, too long or has control characters");
        return 0;
    }
    if (!dev_warp_available()) {
        refuse(owner, "toast", "this game build has no frame hook");
        return 0;
    }
    Action a = {.kind = MOD_ACT_TOAST};
    snprintf(a.owner, sizeof a.owner, "%s", owner);
    snprintf(a.text, sizeof a.text, "%s", text);
    return ask(&a, "toast");
}

void mod_actions_stats(ModActionStats *out) {
    plat_mutex_lock(&qlock);
    *out = stats;
    plat_mutex_unlock(&qlock);
}

// ---- Toasts: a ring the frame hook fills; the present thread puts the next one up once the field is free.
enum { TOASTS = 4 };
static PlatMutex tlock = PLAT_MUTEX_INIT;
static char toasts[TOASTS][MOD_ACT_TEXT], up_text[MOD_ACT_TEXT];
static unsigned tfrom, tend;           // under tlock
static atomic_int up;                  // a toast is up
static _Atomic uint64_t up_ms;

static void toast_add(const char *owner, const char *text) {
    static uint32_t dropped;
    plat_mutex_lock(&tlock);
    const int full = tend - tfrom == TOASTS;
    if (full) tfrom++, dropped++;   // the oldest gives way: the newest say most about now
    snprintf(toasts[tend % TOASTS], MOD_ACT_TEXT, "%s", text);
    tend++;
    const uint32_t n = dropped;
    plat_mutex_unlock(&tlock);
    if (full && (n <= 16 || !(n % 256)))
        rt_log("mod events: %s's toast pushed out the oldest waiting one (%d waiting at most; %u so far)", owner, (int)TOASTS, n);
}

static void toasts_drop(void) {
    plat_mutex_lock(&tlock);
    tfrom = tend;
    atomic_store(&up, 0);
    plat_mutex_unlock(&tlock);
}

// Every present. A card waits while the field's HUD is away, or the game's own notice or a feat's card is in that corner.
static void toast_tick(uint64_t now) {
    if (atomic_load(&up) && now < atomic_load(&up_ms) + MOD_TOAST_MS) return;
    atomic_store(&up, 0);
    if (field_hud_away() || field_notice_up() || feats_notice(NULL, NULL, NULL) >= 0) return;
    plat_mutex_lock(&tlock);
    if (tfrom != tend) {
        snprintf(up_text, sizeof up_text, "%s", toasts[tfrom % TOASTS]);
        tfrom++;
        atomic_store(&up_ms, now);
        atomic_store(&up, 1);
    }
    plat_mutex_unlock(&tlock);
}

int mod_toast_pending(void) {
    plat_mutex_lock(&tlock);
    const int p = atomic_load(&up) || tfrom != tend;
    plat_mutex_unlock(&tlock);
    return p;
}

int mod_toast_now(char *out, int cap, uint64_t *at_ms) {
    if (!atomic_load(&up)) return 0;
    if (field_hud_away() || field_notice_up()) return 0;   // a card that is up hides under the game's map, menus and notices
    plat_mutex_lock(&tlock);
    const int on = atomic_load(&up);
    if (on && out && cap > 0) snprintf(out, (size_t)cap, "%s", up_text);
    if (on && at_ms) *at_ms = atomic_load(&up_ms);
    plat_mutex_unlock(&tlock);
    return on;
}

// ---- The safe point
static uint64_t scratch(void) {   // guest memory for the add's result; process lifetime
    static uint64_t b;
    if (!b) b = (uint64_t)(uintptr_t)mem_kernel_alloc(0x40, 16);
    return b;
}

// One action, on the game thread. 1 done, 0 the game said no.
static int apply(Cpu *c, const Action *a) {
    switch (a->kind) {
    case MOD_ACT_FLAG:
        if (!mod_state_set_flag(a->owner, a->text, a->a)) return 0;   // switched off since it was asked for
        rt_log("mod events: %s: flag %s = %u", a->owner, a->text, a->a);
        return 1;
    case MOD_ACT_ITEM: {
        const uint64_t res = scratch();
        if (!res) return 0;
        uint64_t x[31];
        __uint128_t v[32];
        memcpy(x, c->x, sizeof x);
        memcpy(v, c->v, sizeof v);
        uint32_t added = 0;
        const uint64_t t0 = kern_now_ns();
        for (uint32_t i = 0; i < a->c; i++) {
            ST32(res, 0u);   // the add's result word, as runtime/dev_grant.c grant_one clears it
            added += (uint32_t)(rt_call(c, F_ADD_ITEM, 4, (uint64_t)a->a, (uint64_t)a->b, res, 0ull) & 1);
        }
        memcpy(c->x, x, sizeof x);   // the frame update goes on as if nothing ran before it
        memcpy(c->v, v, sizeof v);
        rt_log("mod events: %s: item type %u id %u: %u of %u added (%llu us)", a->owner, a->a, a->b, added, a->c,
               (unsigned long long)((kern_now_ns() - t0) / 1000));
        return added == a->c;
    }
    case MOD_ACT_TOAST:
        toast_add(a->owner, a->text);
        rt_log("mod events: %s: toast \"%s\"", a->owner, a->text);
        return 1;
    }
    return 0;
}

void mod_actions_frame(Cpu *c) {
    if (!atomic_load(&waiting)) return;   // the usual frame: one load
    if (!rt_world_loaded() || !mod_state_current()) return;   // a load or the title: they wait (or a load drops them)
    Action batch[MOD_ACT_PER_FRAME];
    int n = 0;
    const uint32_t loads = mod_state_save_loads();
    uint32_t adds = 0;   // calls of the game's add this frame: each one is real work on the game thread
    plat_mutex_lock(&qlock);
    while (qhead != qtail && n < MOD_ACT_PER_FRAME) {
        Action *a = &queue[qhead % MOD_ACT_QUEUE];
        if (a->loads == loads && a->kind == MOD_ACT_ITEM) {
            const uint32_t room = MOD_ACT_ADDS_PER_FRAME - adds;
            if (!room) break;   // the next frame's
            if (a->c > room) {   // a part of the give now; the rest stays at the head for the next frames
                batch[n] = *a, batch[n++].c = room;
                a->c -= room, adds += room;
                break;
            }
            adds += a->c;
        }
        qhead++;
        if (a->loads != loads) stats.dropped++;   // asked for in another save's time
        else batch[n++] = *a;
    }
    atomic_store(&waiting, qtail - qhead);
    plat_mutex_unlock(&qlock);
    int done = 0;
    for (int i = 0; i < n; i++) done += apply(c, &batch[i]);
    plat_mutex_lock(&qlock);
    stats.done += (uint32_t)done, stats.failed += (uint32_t)(n - done);
    plat_mutex_unlock(&qlock);
}

// ---- The test hook
static int test_mode;   // 0 off, 1 log, 2 toast, 3 item
static uint32_t test_type, test_id;

static void test_listener(const ModEvent *e, void *user) {
    (void)user;
    rt_log("mod events: test: #%u %s %u %u %u %u", e->seq, mod_event_name(e->kind), e->a[0], e->a[1], e->a[2], e->a[3]);
    if (e->kind != MOD_EV_ENEMY_DEFEATED || test_mode < 2) return;
    char t[64];
    snprintf(t, sizeof t, "Mod events test: enemy row %u defeated", e->a[0]);
    mod_action_toast("_test", t);
    static atomic_int given;
    if (test_mode == 3 && !atomic_exchange(&given, 1)) mod_action_item("_test", test_type, test_id, 1);
}

int mod_events_test_log(void) { return test_mode != 0; }

static void test_start(void) {
    const char *v = test_key("XCX_MOD_EVENTS_TEST");
    if (!v || !v[0]) return;
    unsigned t, id;
    if (!strcmp(v, "log")) test_mode = 1;
    else if (!strcmp(v, "toast")) test_mode = 2;
    else if (sscanf(v, "item:%u:%u", &t, &id) == 2) test_mode = 3, test_type = t, test_id = id;
    else {
        rt_log("mod events: XCX_MOD_EVENTS_TEST=%s not understood (log, toast or item:<type>:<id>)", v);
        return;
    }
    for (int k = 1; k < MOD_EV_KINDS; k++) mod_events_listen((uint32_t)k, test_listener, NULL);
    rt_log("mod events: test hook on (%s)", v);
}

// ---- Every present
static atomic_uint loads_fired = ~0u, loads_heard = ~0u;   // the loads of the last save.loaded: about to be fired, and fired
int mod_events_loaded(uint32_t *loads) {
    while ((*loads = atomic_load(&loads_fired)) != atomic_load(&loads_heard)) plat_sleep_ms(1);   // its listeners have it in a moment
    return *loads != ~0u && rt_world_loaded() && *loads == mod_state_save_loads();
}

void mod_events_update(void) {
    static int started;
    static uint32_t zone_now;
    if (!started) {
        started = 1;
        if (TEST_HOOKS_ON()) test_start();
    }
    if (!rt_world_loaded() || !mod_state_current()) return;
    const uint32_t loads = mod_state_save_loads();
    if (loads != atomic_load(&loads_fired)) {
        atomic_store(&loads_fired, loads);
        zone_now = 0;
        toasts_drop();   // the last save's cards
        mod_event_fire(MOD_EV_SAVE_LOADED, &loads, 1);
        atomic_store(&loads_heard, loads);
    }
    if (atomic_load_explicit(&nlisteners[MOD_EV_ZONE_ENTERED], memory_order_relaxed)) {
        const uint32_t z = dev_warp_zone();
        if (z && z != zone_now) {
            const uint32_t a[2] = {z, zone_now};
            zone_now = z;
            mod_event_fire(MOD_EV_ZONE_ENTERED, a, 2);
        }
    }
    toast_tick(kern_now_ns() / 1000000);
}
