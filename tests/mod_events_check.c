// runtime/mod_events.c on its own, for tests/mod_events_test.py: events reach their listeners, actions are checked when
// they are asked for, wait for the safe point, never outlive their save, keep to the per-frame cap and the queue's
// size, and toasts wait for the field. The game's side is simulated. No game files.
#include <stdarg.h>
#include <stdio.h>
#include "../runtime/mod_events.c"

static int fails;
#define WANT(cond, ...) do { if (!(cond)) fails++, printf("FAIL line %d: ", __LINE__), printf(__VA_ARGS__), puts(""); } while (0)

// ---- the runtime around it
int g_test_hooks;
void rt_log(const char *fmt, ...) { (void)fmt; }
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
void plat_sleep_ms(uint32_t ms) { (void)ms; }
static const char *events_key;
const char *test_key(const char *name) { return !strcmp(name, "XCX_MOD_EVENTS_TEST") ? events_key : NULL; }
static uint64_t now_ms = 1000;
uint64_t kern_now_ns(void) { return now_ms * 1000000ull; }
static int world = 1, current = 1, hud_away, notice_up, feat_up;
static uint32_t loads = 1, zone;
int rt_world_loaded(void) { return world; }
int mod_state_current(void) { return current; }
uint32_t mod_state_save_loads(void) { return loads; }
static int state_on = 1;
int mod_state_on(void) { return state_on; }
static int hooked = 1;
int dev_warp_available(void) { return hooked; }
uint32_t dev_warp_zone(void) { return zone; }
int field_hud_away(void) { return hud_away; }
int field_notice_up(void) { return notice_up; }
int feats_notice(uint64_t *at, uint32_t *tier, uint32_t *value) { (void)at, (void)tier, (void)value; return feat_up ? 0 : -1; }

// one mod declares one 1-bit flag and one 8-bit flag
static uint32_t flag_hunter, flag_level;
static int mod_on = 1;
uint32_t mod_state_flag_type(const char *owner, const char *name) {
    if (!mod_on || strcmp(owner, "reef")) return 0;
    return !strcmp(name, "hunter") ? 1 : !strcmp(name, "level") ? 8 : 0;
}
int mod_state_set_flag(const char *owner, const char *name, uint32_t v) {
    if (!mod_state_flag_type(owner, name)) return 0;
    *(!strcmp(name, "hunter") ? &flag_hunter : &flag_level) = v;
    return 1;
}

// the game's add: the last call's arguments, how many, and whether it says yes
static uint64_t guest[8];
void *mem_kernel_alloc(uint64_t size, uint64_t align) { (void)size, (void)align; return guest; }
static int adds, add_ok = 1;
static uint64_t add_args[4];
uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    WANT(fn == F_ADD_ITEM && n == 4, "the add's address and arguments");
    va_list ap;
    va_start(ap, n);
    for (int i = 0; i < 4; i++) add_args[i] = va_arg(ap, uint64_t);
    va_end(ap);
    c->x[0] = 0xdead, c->x[19] = 0xbeef;   // the call changes registers; the hook must put them back
    adds++;
    return (uint64_t)add_ok;
}

// ---- listeners
static ModEvent last[MOD_EV_KINDS];
static int heard[MOD_EV_KINDS], order[4], norder;
static void hear(const ModEvent *e, void *user) {
    heard[e->kind]++, last[e->kind] = *e;
    if (norder < 4) order[norder++] = (int)(intptr_t)user;
}
static void ask_on_defeat(const ModEvent *e, void *user) {
    (void)user;
    mod_action_item("reef", 10, e->a[0], 1);   // what a listener may do: ask
}

static Cpu cpu;
static void frame(void) { mod_actions_frame(&cpu); }
static void present(void) { mod_events_update(); }

int main(void) {
    // names
    WANT(!strcmp(mod_event_name(MOD_EV_ENEMY_DEFEATED), "enemy.defeated") && mod_event_kind("zone.entered") == MOD_EV_ZONE_ENTERED &&
         !mod_event_kind("nope") && !mod_event_name(0) && !mod_event_name(MOD_EV_KINDS), "event names");
    WANT(!strcmp(mod_event_field(MOD_EV_ENEMY_DEFEATED, 2), "kind") && !strcmp(mod_event_field(MOD_EV_ENEMY_DEFEATED, 3), "own") &&
         !mod_event_field(MOD_EV_ENEMY_DEFEATED, 4) && !strcmp(mod_event_field(MOD_EV_CHEST_DROPPED, 1), "rank") && !mod_event_field(MOD_EV_CHEST_DROPPED, 2) &&
         !strcmp(mod_event_field(MOD_EV_CITY_ENTERED, 1), "from") && !mod_event_field(MOD_EV_ZONE_MOVED, 2) &&
         !mod_event_field(MOD_EV_SAVE_LOADED, 0) && !mod_event_field(MOD_EV_FAST_TRAVELED, 0) &&
         !mod_event_field(MOD_EV_ENEMY_DEFEATED, -1) && !mod_event_field(0, 0) && !mod_event_field(MOD_EV_KINDS, 0), "event fields");

    // listeners: in the order they were added, each gets the data; no more than MOD_EV_LISTENERS
    WANT(mod_events_listen(MOD_EV_ENEMY_DEFEATED, hear, (void *)1) && mod_events_listen(MOD_EV_ENEMY_DEFEATED, hear, (void *)2),
         "listeners added");
    WANT(!mod_events_listen(0, hear, NULL) && !mod_events_listen(MOD_EV_KINDS, hear, NULL) &&
         !mod_events_listen(MOD_EV_SAVE_LOADED, NULL, NULL), "a bad kind or no function");
    const uint32_t row = 3141;
    mod_event_fire(MOD_EV_ENEMY_DEFEATED, &row, 1);
    WANT(heard[MOD_EV_ENEMY_DEFEATED] == 2 && last[MOD_EV_ENEMY_DEFEATED].a[0] == row && !last[MOD_EV_ENEMY_DEFEATED].a[1] &&
         order[0] == 1 && order[1] == 2, "both listeners, in order, with the row");
    const uint32_t seq1 = last[MOD_EV_ENEMY_DEFEATED].seq;
    mod_event_fire(MOD_EV_ENEMY_DEFEATED, &row, 1);
    WANT(last[MOD_EV_ENEMY_DEFEATED].seq == seq1 + 1, "seq counts up");
    WANT(mod_events_fired(MOD_EV_ENEMY_DEFEATED) == 2, "fired counted");
    mod_event_fire(MOD_EV_SAVE_LOADED, NULL, 0);   // no listener: counted, nothing called
    WANT(mod_events_fired(MOD_EV_SAVE_LOADED) == 1 && mod_events_fired(0) == 3, "fired without listeners");
    for (int i = 2; i < MOD_EV_LISTENERS; i++) WANT(mod_events_listen(MOD_EV_SAVE_LOADED, hear, NULL), "room for %d", i);
    WANT(mod_events_listen(MOD_EV_SAVE_LOADED, hear, NULL) && mod_events_listen(MOD_EV_SAVE_LOADED, hear, NULL) &&
         !mod_events_listen(MOD_EV_SAVE_LOADED, hear, NULL), "at most MOD_EV_LISTENERS");

    // save.loaded once per load, when the world is up with the save's state
    heard[MOD_EV_SAVE_LOADED] = 0;
    world = 0;
    present();
    WANT(!heard[MOD_EV_SAVE_LOADED], "not at the title");
    world = 1;
    present();
    WANT(heard[MOD_EV_SAVE_LOADED] == MOD_EV_LISTENERS && last[MOD_EV_SAVE_LOADED].a[0] == loads, "save.loaded in the world");
    present();
    WANT(heard[MOD_EV_SAVE_LOADED] == MOD_EV_LISTENERS, "once per load");

    // zone.entered: only with a listener, on a change, never for zone 0; a load starts over
    zone = 1101;
    present();
    WANT(!mod_events_fired(MOD_EV_ZONE_ENTERED), "no listener: the zone is not even read for it");
    mod_events_listen(MOD_EV_ZONE_ENTERED, hear, NULL);
    present();
    WANT(heard[MOD_EV_ZONE_ENTERED] == 1 && last[MOD_EV_ZONE_ENTERED].a[0] == 1101 && !last[MOD_EV_ZONE_ENTERED].a[1], "first zone");
    present();
    WANT(heard[MOD_EV_ZONE_ENTERED] == 1, "same zone");
    zone = 0;
    present();
    zone = 1201;
    present();
    WANT(heard[MOD_EV_ZONE_ENTERED] == 2 && last[MOD_EV_ZONE_ENTERED].a[0] == 1201 && last[MOD_EV_ZONE_ENTERED].a[1] == 1101,
         "next zone, the one before given");

    // validation when asked for
    ModActionStats st;
    WANT(!mod_action_flag("reef", "nope", 1) && !mod_action_flag("other", "hunter", 1) && !mod_action_flag("reef", "hunter", 2) &&
         !mod_action_flag("", "hunter", 1) && !mod_action_flag(NULL, "hunter", 1) && !mod_action_flag("reef", "", 1),
         "undeclared flag, another owner, too big a value, no owner, no name");
    WANT(!mod_action_item("reef", 27, 5, 1) && !mod_action_item("reef", 0, 5, 1) && !mod_action_item("reef", 64, 5, 1) &&
         !mod_action_item("reef", 10, 0, 1) && !mod_action_item("reef", 10, 8192, 1) && !mod_action_item("reef", 10, 5, 0) &&
         !mod_action_item("reef", 10, 5, 100), "item bounds");
    WANT(!mod_action_toast("reef", "") && !mod_action_toast("reef", "line\nbreak") && !mod_action_toast("reef", NULL), "toast text");
    char longtext[MOD_ACT_TEXT + 1];
    memset(longtext, 'a', MOD_ACT_TEXT), longtext[MOD_ACT_TEXT] = 0;
    WANT(!mod_action_toast("reef", longtext), "toast too long");
    hooked = 0;   // a game build with no frame hook: nothing would ever drain, so all three refuse
    WANT(!mod_action_flag("reef", "hunter", 1) && !mod_action_item("reef", 10, 5, 1) && !mod_action_toast("reef", "hi"),
         "no frame hook: refused");
    hooked = 1;
    state_on = 0;   // XCX_MOD_STATE=0: no save is ever current, so nothing would carry it out
    WANT(!mod_action_toast("reef", "hi") && !mod_action_item("reef", 10, 5, 1), "mod state off: refused");
    state_on = 1;
    mod_actions_stats(&st);
    WANT(st.refused == 22 && !st.queued, "refusals counted, nothing queued");

    // done at the safe point only, registers kept, the game's answer counted
    WANT(mod_action_flag("reef", "level", 200) && mod_action_flag("reef", "hunter", 1) && mod_action_item("reef", 10, 77, 3),
         "valid actions queued");
    WANT(!flag_level && !adds, "nothing done when asked");
    current = 0;
    frame();
    WANT(!flag_level, "not while the save's state is not current");
    current = 1, world = 0;
    frame();
    WANT(!flag_level, "not at the title");
    world = 1;
    cpu.x[0] = 1, cpu.x[19] = 19;
    frame();
    WANT(flag_level == 200 && flag_hunter == 1, "flags set");
    WANT(adds == 3 && add_args[0] == 10 && add_args[1] == 77 && add_args[2] == (uint64_t)(uintptr_t)guest && add_args[3] == 0,
         "the item added three times, through the game's add");
    WANT(cpu.x[0] == 1 && cpu.x[19] == 19, "registers as they were");
    mod_actions_stats(&st);
    WANT(st.done == 3 && !st.failed, "three done");
    add_ok = 0;
    mod_action_item("reef", 10, 77, 1);
    frame();
    mod_actions_stats(&st);
    WANT(st.failed == 1, "the game said no: failed");
    add_ok = 1;

    // a mod switched off between the ask and the safe point: its flag is not set
    mod_action_flag("reef", "hunter", 0);
    mod_on = 0;
    frame();
    WANT(flag_hunter == 1, "off since it was asked for");
    mod_on = 1;

    // a save load drops what waits
    mod_action_flag("reef", "level", 5);
    loads++;
    frame();
    mod_actions_stats(&st);
    WANT(flag_level == 200 && st.dropped == 1, "dropped at a load");

    // per-frame cap and queue size
    adds = 0;
    for (int i = 0; i < MOD_ACT_QUEUE; i++) WANT(mod_action_item("reef", 10, 1, 1), "queued %d", i);
    WANT(!mod_action_item("reef", 10, 1, 1), "the queue is full: refused, never waits");
    frame();
    WANT(adds == MOD_ACT_PER_FRAME, "at most MOD_ACT_PER_FRAME a frame (%d)", adds);
    for (int i = 0; i < 4; i++) frame();
    WANT(adds == MOD_ACT_QUEUE, "the rest over the next frames (%d)", adds);
    // item counts share a frame's MOD_ACT_ADDS_PER_FRAME (8) calls of the game's add; a bigger give goes on over the next
    // frames, and what is queued after it waits
    adds = 0;
    WANT(mod_action_item("reef", 10, 1, 3) && mod_action_item("reef", 10, 2, 10) && mod_action_item("reef", 10, 3, 20) &&
         mod_action_toast("reef", "Between"), "gives queued");
    frame();
    WANT(adds == 8 && add_args[1] == 2, "the first give and a part of the second (%d)", adds);
    frame();
    WANT(adds == 16 && add_args[1] == 3, "the second's rest, then a part of the third (%d)", adds);
    frame(), frame();
    WANT(adds == 32 && !mod_toast_pending(), "the third over two more frames; the toast still waits (%d)", adds);
    frame();
    WANT(adds == 33 && mod_toast_pending(), "the third's last add and the toast after it (%d)", adds);
    adds = 0;
    WANT(mod_action_item("reef", 10, 4, 99), "a give of 99");
    for (int i = 0; i < 12; i++) frame();
    WANT(adds == 96, "8 a frame (%d)", adds);
    frame(), frame();
    WANT(adds == 99, "all 99, never more (%d)", adds);
    present(), now_ms += 2 * MOD_TOAST_MS, present(), now_ms += 2 * MOD_TOAST_MS, present();   // the toast goes

    // a listener asks; the safe point does it
    adds = 0;
    mod_events_listen(MOD_EV_ENEMY_DEFEATED, ask_on_defeat, NULL);
    mod_event_fire(MOD_EV_ENEMY_DEFEATED, &row, 1);
    WANT(!adds, "not done inside the event");
    frame();
    WANT(adds == 1 && add_args[1] == row, "done at the safe point");

    // toasts: one at a time, waiting for the field and the game's notice, gone after MOD_TOAST_MS
    char text[MOD_ACT_TEXT];
    uint64_t at;
    present();
    WANT(!mod_toast_pending() && !mod_toast_now(text, sizeof text, &at), "none");
    mod_action_toast("reef", "First");
    mod_action_toast("reef", "Second");
    frame();
    WANT(mod_toast_pending(), "pending");
    hud_away = 1;
    present();
    WANT(!mod_toast_now(text, sizeof text, &at), "waits while the HUD is away");
    hud_away = 0, notice_up = 1;
    present();
    WANT(!mod_toast_now(text, sizeof text, &at), "waits for the game's notice");
    notice_up = 0, feat_up = 1;
    present();
    WANT(!mod_toast_now(text, sizeof text, &at), "waits for a feat's card");
    feat_up = 0;
    present();
    WANT(mod_toast_now(text, sizeof text, &at) && !strcmp(text, "First") && at == now_ms, "the first is up");
    now_ms += MOD_TOAST_MS - 1;
    present();
    WANT(mod_toast_now(text, sizeof text, NULL) && !strcmp(text, "First"), "still up");
    hud_away = 1;
    WANT(!mod_toast_now(text, sizeof text, NULL), "a card that is up hides when the map opens");
    hud_away = 0;
    now_ms += 1;
    present();
    WANT(mod_toast_now(text, sizeof text, NULL) && !strcmp(text, "Second"), "then the second");
    now_ms += MOD_TOAST_MS;
    present();
    WANT(!mod_toast_pending(), "all shown");
    for (int i = 0; i < 6; i++) {
        char t[8];
        snprintf(t, sizeof t, "T%d", i);
        mod_action_toast("reef", t);
    }
    frame();
    present();
    WANT(mod_toast_now(text, sizeof text, NULL) && !strcmp(text, "T2"), "the ring keeps the newest four (%s)", text);
    loads++;
    present();
    WANT(!mod_toast_pending(), "a load drops the last save's cards");


    printf("%s: %d failure(s)\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
