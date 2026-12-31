// runtime/mod_game.c on its own, for tests/mod_events_test.py: a Lua package's wanted kinds are the only ones listened
// to, so the events nobody wants (and the game watch behind them) stay idle, and each heard event reaches the mod
// worker's queue with its fields named. The events side is simulated. No game files.
#include <stdarg.h>
#include <stdio.h>
#include "../runtime/mod_game.c"

static int fails;
#define WANT(cond, ...) do { if (!(cond)) fails++, printf("FAIL line %d: ", __LINE__), printf(__VA_ARGS__), puts(""); } while (0)

int g_test_hooks;
void rt_log(const char *fmt, ...) { (void)fmt; }
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
uint64_t kern_now_ns(void) { return 5000000; }
const char *test_key(const char *k) { (void)k; return NULL; }
int mod_state_saved_version(const char *o, char *out, int cap) { (void)o, (void)out, (void)cap; return 0; }
int mod_state_flag_value(const char *o, const char *n, uint32_t *v) { (void)o, (void)n, (void)v; return 0; }
uint32_t mod_rules_value(const char *o, const char *n, int *found) { (void)o, (void)n; *found = 0; return 0; }
static int settled = 1, state_read = 1, rules_read = 1, verdict;
int romfs_mods_settled(void) { return settled; }
#define FILES_GEN 1000   // romfs_mods_generation counts apart from mod_rules_mods_generation
int mod_state_read(uint32_t g) { return state_read && g == FILES_GEN; }
int mod_rules_read(uint32_t g) { return rules_read && g == FILES_GEN; }
int mod_capabilities_ready(void) { return 1; }
int mod_question(const char *n) { return strcmp(n, "chest-bonus") ? -1 : 0; }
static char answered[64];
int mod_rules_script_answer(const char *o, const char *n, uint32_t v) { snprintf(answered, sizeof answered, "%s %s %u", o, n, v); return 1; }
static int game_2_0_0 = 1;   // no capability here: none is registered yet when a script's init asks
int dev_warp_available(void) { return game_2_0_0; }
void mod_rules_script_drop(const char *o) { snprintf(answered, sizeof answered, "%s gone", o); }
static int unmet;   // the capabilities a mod requires aren't registered yet
int romfs_mods_unmet(const char *id, char *why, size_t cap) { snprintf(why, cap, "unmet"); return unmet && !strcmp(id, "needs") ? 1 : verdict; }
static uint32_t gen;
uint32_t mod_rules_mods_generation(void) { return gen; }
uint32_t romfs_mods_generation(void) { return FILES_GEN; }
static int data_on;
int mod_state_owner_on(const char *o) { (void)o; return data_on; }
static int data_off;
int mod_rules_mod_off(const char *o) { return data_off && strcmp(o, "plain"); }
int mod_action_flag(const char *o, const char *n, uint32_t v) { (void)o, (void)n, (void)v; return 1; }
int mod_action_item(const char *o, uint32_t t, uint32_t i, uint32_t c) { (void)o, (void)t, (void)i, (void)c; return 1; }
int mod_tutorials_ask(const char *o) { (void)o; return 1; }
int mod_action_toast(const char *o, const char *t) { (void)o, (void)t; return 1; }
static int world;
int mod_events_loaded(uint32_t *loads) { *loads = 3; return world; }
// mod-events' extras (rules, Feats): not what this check is about
int mod_feats_declare(const char *o, int s, const ModFeatSet *set, char *err, size_t cap) { (void)o, (void)s, (void)set, (void)err, (void)cap; return 0; }
void mod_feats_drop(const char *o, int s) { (void)o, (void)s; }
int mod_feats_report(const char *o, const char *id, int r, uint32_t v) { (void)o, (void)id, (void)r, (void)v; return 0; }

// mod_events.c's side: which kinds got a listener, and their names
static ModEventFn fns[MOD_EV_KINDS];
static int listens[MOD_EV_KINDS], listen_full;
int mod_events_listen(uint32_t kind, ModEventFn fn, void *user) {
    (void)user;
    if (!kind || kind >= MOD_EV_KINDS || listen_full) return 0;
    listens[kind]++, fns[kind] = fn;
    return 1;
}
const char *mod_event_name(uint32_t kind) {
    static const char *const n[MOD_EV_KINDS] = {[MOD_EV_ENEMY_DEFEATED] = "enemy.defeated", [MOD_EV_SAVE_LOADED] = "save.loaded",
        [MOD_EV_ZONE_ENTERED] = "zone.entered", [MOD_EV_FAST_TRAVELED] = "fast.traveled", [MOD_EV_PARTY_WIPED] = "party.wiped",
        [MOD_EV_ZONE_MOVED] = "zone.moved", [MOD_EV_CITY_ENTERED] = "city.entered", [MOD_EV_CHEST_DROPPED] = "chest.dropped"};
    return kind < MOD_EV_KINDS ? n[kind] : NULL;
}
const char *mod_event_field(uint32_t kind, int i) {
    static const char *const defeated[] = {"row", "family", "kind", "own"}, *const zone[] = {"zone", "from"}, *const chest[] = {"row", "rank"};
    if (kind == MOD_EV_ENEMY_DEFEATED) return i >= 0 && i < 4 ? defeated[i] : NULL;
    if (kind == MOD_EV_CHEST_DROPPED) return i >= 0 && i < 2 ? chest[i] : NULL;
    if (kind == MOD_EV_ZONE_ENTERED || kind == MOD_EV_ZONE_MOVED || kind == MOD_EV_CITY_ENTERED) return i >= 0 && i < 2 ? zone[i] : NULL;
    return NULL;
}
int mod_event_kind(const char *name) {
    for (uint32_t k = 1; k < MOD_EV_KINDS; k++)
        if (!strcmp(mod_event_name(k), name)) return (int)k;
    return 0;
}
static int wakes;
static void wake_me(void) { wakes++; }
static void fire(uint32_t kind, uint32_t a0, uint32_t a1, uint32_t a2) {
    ModEvent e = {.kind = kind, .a = {a0, a1, a2}};
    if (fns[kind]) fns[kind](&e, NULL);
}

int main(void) {
    // a package with only an enemy.defeated handler: that kind alone is listened to, once
    mod_game_want(mod_game_kind("enemy.defeated"));
    mod_game_want(mod_game_kind("enemy.defeated"));
    WANT(listens[MOD_EV_ENEMY_DEFEATED] == 1, "enemy.defeated listened %d times", listens[MOD_EV_ENEMY_DEFEATED]);
    for (uint32_t k = 1; k < MOD_EV_KINDS; k++)
        WANT(k == MOD_EV_ENEMY_DEFEATED || !listens[k], "%s listened with nobody wanting it", mod_event_name(k));
    // another package wants two of the watch's events and an unknown one
    mod_game_want(mod_game_kind("zone.moved"));
    mod_game_want(mod_game_kind("fast.traveled"));
    mod_game_want(mod_game_kind("no.such"));
    mod_game_want(0), mod_game_want(-1), mod_game_want(MOD_GAME_KINDS);
    WANT(listens[MOD_EV_ZONE_MOVED] == 1 && listens[MOD_EV_FAST_TRAVELED] == 1 && !listens[MOD_EV_PARTY_WIPED] &&
         !listens[MOD_EV_CITY_ENTERED] && !listens[MOD_EV_ZONE_ENTERED] && !listens[MOD_EV_SAVE_LOADED], "only the wanted kinds");

    // heard events reach the queue in order, with their fields named, and wake the worker
    mod_game_set_wake(wake_me);
    fire(MOD_EV_ENEMY_DEFEATED, 2021, 610, 610);
    fire(MOD_EV_ZONE_MOVED, 5000, 1501, 0);
    fire(MOD_EV_FAST_TRAVELED, 0, 0, 0);
    ModGameEvent g;
    WANT(mod_game_take(&g) && g.kind == MOD_EV_ENEMY_DEFEATED && !strcmp(g.name, "enemy.defeated") && g.n == 4 &&
         !strcmp(g.field[0], "row") && !strcmp(g.field[1], "family") && !strcmp(g.field[2], "kind") && !strcmp(g.field[3], "own") && g.value[0] == 2021 &&
         g.value[1] == 610 && g.value[2] == 610 && g.fired_ns == 5000000 && g.seq == 1, "enemy.defeated's fields");
    WANT(mod_game_take(&g) && g.kind == MOD_EV_ZONE_MOVED && g.n == 2 && !strcmp(g.field[0], "zone") &&
         !strcmp(g.field[1], "from") && g.value[0] == 5000 && g.value[1] == 1501 && g.seq == 1, "zone.moved's fields (its own seq)");
    WANT(mod_game_take(&g) && g.kind == MOD_EV_FAST_TRAVELED && g.n == 0, "fast.traveled has no fields");
    WANT(!mod_game_take(&g) && wakes == 3, "the queue empty after three, %d wakes", wakes);
    // a full queue drops the newest and never waits
    for (int i = 0; i < 70; i++) fire(MOD_EV_ENEMY_DEFEATED, (uint32_t)i, 0, 0x10000u + (uint32_t)i);
    int n = 0;
    while (mod_game_take(&g)) {
        WANT(g.value[0] == (uint32_t)n, "in order: %u at %d", g.value[0], n);
        n++;
    }
    WANT(n == 64, "the queue keeps 64 (%d)", n);
    // seq counts the dropped ones too, so a script sees the gap: 71 defeats heard so far
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    WANT(mod_game_take(&g) && g.seq == 72, "seq after six were dropped: %u", g.seq);
    // a full queue still takes a save.loaded (a stopped mod comes back as it is taken), and only one
    mod_game_want(mod_game_kind("save.loaded"));
    for (int i = 0; i < 64; i++) fire(MOD_EV_ENEMY_DEFEATED, (uint32_t)i, 0, 0);
    fire(MOD_EV_ENEMY_DEFEATED, 99, 0, 0);
    fire(MOD_EV_SAVE_LOADED, 0, 0, 0);
    fire(MOD_EV_SAVE_LOADED, 0, 0, 0);
    n = 0;
    int loads = 0;
    while (mod_game_take(&g)) n++, loads += g.kind == MOD_EV_SAVE_LOADED;
    WANT(n == 65 && loads == 1 && g.kind == MOD_EV_SAVE_LOADED, "full queue: %d taken, %d save.loaded, last %d", n, loads, g.kind);

    // a listener table that was full: the next want tries again
    listen_full = 1, mod_game_want(mod_game_kind("party.wiped")), listen_full = 0;
    WANT(!listens[MOD_EV_PARTY_WIPED], "not listened while full");
    mod_game_want(mod_game_kind("party.wiped"));
    WANT(listens[MOD_EV_PARTY_WIPED] == 1, "listened at the next want (%d)", listens[MOD_EV_PARTY_WIPED]);

    // a script started in play: the save.loaded it missed, unless none was fired yet or it is still in the queue
    WANT(!mod_game_loaded(&g), "no save is loaded");
    world = 1;
    WANT(mod_game_loaded(&g) && g.kind == MOD_EV_SAVE_LOADED && g.fired_ns && !strcmp(g.name, "save.loaded"), "the load it missed");
    fire(MOD_EV_SAVE_LOADED, 0, 0, 0);
    ModGameEvent h;
    WANT(!mod_game_loaded(&h), "it will hear the one in the queue");
    WANT(mod_game_take(&h) && mod_game_loaded(&h), "taken by then");
    WANT(!mod_game_there("both"), "its data is not in");
    data_on = 1;
    WANT(mod_game_there("both"), "its data is in");
    int *const old[] = {&settled, &state_read, &rules_read};   // updated or switched: who has not read the mods since answers for the mod before
    for (int i = 0; i < 3; i++) {
        *old[i] = 0;
        WANT(mod_game_there("both") == 0, "%d is of the mod before", i);
        *old[i] = 1;
    }
    verdict = ROMFS_MOD_BUILDING;
    WANT(mod_game_there("both") == -1, "being made");
    verdict = ROMFS_MOD_ROOM;
    WANT(mod_game_there("both") == -1, "not for co-op, and in a room: its script waits too");
    verdict = ROMFS_MOD_VERSION, data_on = 0;
    WANT(mod_game_there("both") == 1, "left out for good");
    verdict = 0;
    data_on = 0;
    // answers go to the rules' side under the package's id
    WANT(mod_game_question("chest-bonus") && !mod_game_question("weather"), "the questions the game asks");
    game_2_0_0 = 0;   // another game version: the hook isn't there
    WANT(!mod_game_question("chest-bonus") && mod_game_answer("lucky", "chest-bonus", 4) == -1, "not asked by this game");
    game_2_0_0 = 1;
    WANT(mod_game_answer("lucky", "chest-bonus", 5) == 1 && !strcmp(answered, "lucky chest-bonus 5"), "%s", answered);
    mod_game_answers_drop("lucky");
    WANT(!strcmp(answered, "lucky gone"), "%s", answered);

    // let in: a pure Lua mod (never a data mod) stays in; a data mod switched off since is left out
    WANT(mod_game_let_in("plain"), "a Lua-only mod");
    WANT(mod_game_let_in("both"), "a data mod that is on");
    // in init, before the mods were looked at: one that requires a capability is not in yet, and the answer isn't kept
    unmet = 1;
    WANT(!mod_game_let_in("needs"), "its capability isn't there yet");
    unmet = 0;
    WANT(mod_game_let_in("needs"), "a no before the first look is not remembered");
    gen++;
    WANT(mod_game_let_in("needs"), "in after the first look");
    data_off = 1, gen++;
    WANT(!mod_game_let_in("needs"), "switched off: out, though its script asked before the first look");
    WANT(!mod_game_let_in("both") && mod_game_let_in("plain"), "the data mod switched off; the Lua-only one still in");
    data_off = 0, gen++;
    WANT(mod_game_let_in("both") && mod_game_let_in("needs"), "switched on again");
    for (int k = 0; k < MOD_GAME_OWNERS + 1; k++) {
        char id[16];
        snprintf(id, sizeof id, "m%d", k);
        WANT(mod_game_let_in(id), "owner %d", k);
    }

    printf("%s: %d failure(s)\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
