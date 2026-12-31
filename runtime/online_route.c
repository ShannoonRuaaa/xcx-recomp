// Who serves each Online option (docs/sim-online/coop.md): the routing table simulated online and a co-op add-on share.
// The Online row (xcx.ini online_mode) picks the mode: Off (the default: the game's online as shipped), Simulated (the
// options simulated online answers), Co-op (the add-on serves what it registered, simulated online the rest it answers)
// or Hybrid (the add-on serves what it registered except Connect to Server and Quick Assignment, which stay simulated,
// as does the rest). The mode fills a table of owners at start and again when the row changes in the run (sim_online.c
// apply_mode); simulated online's host functions ask it first (sim_online.c sim_owns), and an option that isn't theirs
// gets the game's offline answer, so the add-on's own hooks of those screens can take it.
//
// A co-op add-on says it is present with online_addon_register, before the table is filled: from its mod's load (main.c
// starts the mods, rt_mods_start, and waits for them before rt_boot) or from native code before rt_boot.
// sim_online_init (rt_boot) first fills the table; a registration after that is logged and ignored. Readers on other
// threads (the hooks, the poll) load each entry and the mode with relaxed atomics; a refill builds the table aside and
// publishes it entry by entry, each one whole, so a reader sees for each entry what the old mode or the new one gives. Without an add-on, Co-op
// and Hybrid run as Simulated, with a log line. The test key XCX_ONLINE_OWNERS (option:owner pairs,
// "friends:game,create:ext") overrides single options, for tests.
#include "cfg.h"
#include "coop_addon.h"
#include "credits.h"
#include "host.h"
#include "mod_catalog_running.h"
#include "mod_room.h"
#include "platform/platform.h"
#include "test_hooks.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

static int mode_now = -1;
static int sealed;   // under route_lock: the table was filled (or let go), so a registration comes too late
static unsigned char owners[OPT_COUNT];
static const char *const opt_names[OPT_COUNT] = {"connect", "quick", "friends", "create", "passcode", "members",
                                                 "social", "feed", "tasks", "nemesis", "scout"};
static const char *const own_names[] = {"game", "sim", "ext"};
static const char *const mode_names[] = {"off", "simulated", "coop", "hybrid"};

// The options simulated online answers in this build. An option not listed stays the game's in every mode (its host
// functions give the game's offline answers): each part of simulated online lists the options it serves, so a build
// with only some parts never routes an option to code that isn't there. Here: Connect to Server, Quick Assignment,
// the squad's member records and squad tasks.
static const unsigned char answered[OPT_COUNT] = {[OPT_CONNECT] = 1, [OPT_QUICK] = 1, [OPT_MEMBERS] = 1, [OPT_TASKS] = 1};

// The co-op add-on, as registered: a copy, with the fields the add-on's struct didn't have left zero.
static OnlineAddon addon;
static int addon_on;
// Registration (from a mod's thread) against the mode applying (rt_boot): one decides first, so an add-on that is
// accepted is always one the table saw, and one too late is always refused.
static PlatMutex route_lock = PLAT_MUTEX_INIT;

int online_addon_register(const OnlineAddon *a) {
    if (!a || a->size < offsetof(OnlineAddon, options) + sizeof a->options) {
        rt_log("online: an add-on registration without its options (size %u) was ignored", a ? a->size : 0u);
        return 0;
    }
    const char *nm = a->size >= offsetof(OnlineAddon, name) + sizeof a->name && a->name ? a->name : "an add-on";
    plat_mutex_lock(&route_lock);
    if (sealed) {
        plat_mutex_unlock(&route_lock);
        rt_log("online: %s registered after the Online mode applied: ignored (register before the game starts)", nm);
        return 0;
    }
    if (addon_on) {
        plat_mutex_unlock(&route_lock);
        rt_log("online: %s registered while %s is: ignored (one add-on at a time)", nm, addon.name ? addon.name : "an add-on");
        return 0;
    }
    memset(&addon, 0, sizeof addon);
    memcpy(&addon, a, a->size < sizeof addon ? a->size : sizeof addon);
    if (a->size < offsetof(OnlineAddon, credit) + sizeof a->credit) addon.credit = NULL;   // not all of the pointer
    addon.size = sizeof addon;
    unsigned all = (1u << OPT_COUNT) - 1;
    if (addon.options & ~all) rt_log("online: %s named options this build doesn't have (%#x): left out", nm, addon.options & ~all);
    addon.options &= all;
    if (addon.flags & ~(unsigned)ONLINE_ADDON_DETAILS) rt_log("online: %s named flags this build doesn't have (%#x): left out", nm, addon.flags & ~(unsigned)ONLINE_ADDON_DETAILS);
    addon.flags &= ONLINE_ADDON_DETAILS;
    if (!(addon.flags & ONLINE_ADDON_DETAILS)) addon.start = NULL; // a start handler needs the details flag
    // A card the add-on serves through a handler of this struct needs that handler: the card hooks would otherwise
    // take the player's Confirm and have nothing to call. Such an option stays with the mode's other owner.
    unsigned unhandled = (addon.friends ? 0 : 1u << OPT_FRIENDS) | (addon.create ? 0 : 1u << OPT_CREATE) |
                         (addon.join ? 0 : 1u << OPT_PASSCODE);
    if (addon.options & unhandled) {
        static const char *const handler_names[OPT_COUNT] = {[OPT_FRIENDS] = "friends", [OPT_CREATE] = "create",
                                                             [OPT_PASSCODE] = "join"};
        char left[120];
        size_t k = 0;
        left[0] = 0;
        for (int o = 0; o < OPT_COUNT && k < sizeof left; o++)
            if (addon.options & unhandled & 1u << o)
                k += (size_t)snprintf(left + k, sizeof left - k, " %s (no %s)", opt_names[o], handler_names[o]);
        rt_log("online: %s named options without their handler, left out:%s", nm, left);
    }
    addon.options &= ~unhandled;
    addon_on = 1;
    plat_mutex_unlock(&route_lock);
    // The add-on's own credit is Co-op's in the menu (and Hybrid's co-op part): its authors name themselves.
    if (addon.credit && *addon.credit) credit_set("ONLINE_MODE", "coop", addon.credit);
    char line[200];
    size_t n = (size_t)snprintf(line, sizeof line, "online: add-on %s registered, serving", nm);
    for (int o = 0; o < OPT_COUNT && n < sizeof line; o++)
        if (addon.options & 1u << o) n += (size_t)snprintf(line + n, sizeof line - n, " %s", opt_names[o]);
    rt_log("%s%s", line, addon.options ? "" : " nothing");
    return 1;
}

// A game build without simulated online's patch set (sim_online_init): the mode is Off and stays so; an add-on that
// registered is let go and a later one refused, so online_addon() never hands out handlers the table didn't route.
void online_route_close(void) {
    plat_mutex_lock(&route_lock);
    const char *let_go = addon_on ? (addon.name ? addon.name : "the add-on") : NULL;
    addon_on = 0;
    memset(owners, OWN_GAME, sizeof owners);
    __atomic_store_n(&mode_now, ONLINE_OFF, __ATOMIC_RELAXED);
    sealed = 1;
    plat_mutex_unlock(&route_lock);
    if (let_go) rt_log("online: %s let go: this game build has no online play to route", let_go);
}

const OnlineAddon *online_addon(void) { return addon_on ? &addon : NULL; }
int online_coop_available(void) { return addon_on; }
// 1 while a mod that runs keeps this game out of an Online mode ("coop": "never", mod_catalog_running.h). Asked by everything that makes
// or joins a room (coop_addon.c begin, native_ui_adapter.c card_call) and by the menus that lead there; any thread, every frame.
// The mode itself stays as set, so its cards can say why they do nothing.
int online_kept_out(int mode) { return (mode == ONLINE_COOP || mode == ONLINE_HYBRID) && cat_coop_kept_out(); }
// mod_room.h: this game is in a room or about to be. An add-on's session (online_ext_session), the built-in one's from before it asks
// online_kept_out until its end was told, or a card's wait for whichever add-on, which opens before that question too.
int mod_room_on(void) { return online_ext_on() || coop_addon_in_room() || online_addon_wait() != 0; }
// The add-on serves Quick Assignment and squad tasks itself: in Co-op no squad of simulated online's runs then.
int online_addon_serves_squad(void) {
    const unsigned squad = 1u << OPT_QUICK | 1u << OPT_TASKS;
    return addon_on && (addon.options & squad) == squad;
}

// The Online mode setting as written (ONLINE_*), before the add-on check: online_mode, Off when it is unset or
// not one of the four values. The F1 menu's row reads it here too.
int online_mode_setting(void) {
    const char *m = cfg_get("XCX_ONLINE_MODE");
    for (int i = 0; m && *m && i < 4; i++)
        if (!strcmp(m, mode_names[i])) return i;
    return ONLINE_OFF;
}

// The options the add-on serves in a mode. Co-op: all it registered; the rest are simulated online's, so Connect to
// Server and the cards can be reached before the add-on serves them, and each moves to the add-on once it registers it.
// Hybrid: the same, except that Quick Assignment's squad stays simulated whatever the add-on registers (Connect to
// Server, that card and the squad's records in the Player List).
static unsigned addon_options(int mode) {
    const unsigned squad = 1u << OPT_CONNECT | 1u << OPT_QUICK | 1u << OPT_MEMBERS;
    if (!addon_on) return 0;
    return mode == ONLINE_COOP ? addon.options : mode == ONLINE_HYBRID ? addon.options & ~squad : 0;
}

// 1 when simulated online serves an option in `mode`, so its patch set is on there: not in Off, nor in Co-op with an
// add-on that serves all of its options (sim_online.c apply_blocked asks before a change of the mode).
int online_mode_uses_sim(int mode) {
    if (mode == ONLINE_OFF) return 0;
    for (int o = 0; o < OPT_COUNT; o++)
        if (answered[o] && !(addon_options(mode) & 1u << o)) return 1;
    return 0;
}

int online_route_apply(void) {
    int mode = online_mode_setting();
    const char *set = cfg_get("XCX_ONLINE_MODE");
    if (set && *set && strcmp(set, mode_names[mode]))
        rt_log("sim online: online mode %s is not off, simulated, coop or hybrid: off", set);
    plat_mutex_lock(&route_lock);   // after this, addon and addon_on don't change (a later registration is refused)
    if ((mode == ONLINE_COOP || mode == ONLINE_HYBRID) && !addon_on) {
        rt_log("sim online: online mode %s needs the co-op add-on, which is not present: simulated", mode_names[mode]);
        mode = ONLINE_SIMULATED;
    }
    sealed = 1;
    plat_mutex_unlock(&route_lock);
    unsigned char next[OPT_COUNT];
    const unsigned theirs = addon_options(mode);
    for (int o = 0; o < OPT_COUNT; o++) {
        next[o] = theirs & 1u << o ? OWN_EXT : mode == ONLINE_OFF ? OWN_GAME : OWN_SIM;
    }
#ifndef XCX_NO_TEST_HOOKS
    const char *k = test_key("XCX_ONLINE_OWNERS");   // test key (environment only): "friends:game,create:ext"
#else
    const char *k = NULL;
#endif
    if (k && *k) {
        char buf[256];
        snprintf(buf, sizeof buf, "%s", k);
        for (char *t = strtok(buf, ", "); t; t = strtok(NULL, ", ")) {
            char *colon = strchr(t, ':');
            if (!colon) continue;
            *colon = 0;
            for (int o = 0; o < OPT_COUNT; o++)
                for (int w = 0; w < 3; w++)
                    if (!strcmp(t, opt_names[o]) && !strcmp(colon + 1, own_names[w])) next[o] = (unsigned char)w;
        }
    }
    for (int o = 0; o < OPT_COUNT; o++)
        if (next[o] == OWN_SIM && !answered[o]) next[o] = OWN_GAME;
    int any = 0;
    for (int o = 0; o < OPT_COUNT; o++) any |= next[o] == OWN_SIM, __atomic_store_n(&owners[o], next[o], __ATOMIC_RELAXED);
    __atomic_store_n(&mode_now, mode, __ATOMIC_RELAXED);
    char line[256];
    size_t n = (size_t)snprintf(line, sizeof line, "sim online: online mode %s:", mode_names[mode]);
    for (int o = 0; o < OPT_COUNT && n < sizeof line; o++)
        n += (size_t)snprintf(line + n, sizeof line - n, " %s=%s", opt_names[o], own_names[next[o]]);
    rt_log("%s", line);
    return any;
}

int online_mode(void) {
    int m = __atomic_load_n(&mode_now, __ATOMIC_RELAXED);
    return m < 0 ? ONLINE_OFF : m;
}
int online_owner(int opt) {
    if (__atomic_load_n(&mode_now, __ATOMIC_RELAXED) < 0 || opt < 0 || opt >= OPT_COUNT) return OWN_GAME;
    return __atomic_load_n(&owners[opt], __ATOMIC_RELAXED);
}
