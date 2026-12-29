// Tutorials of the player's mods (mod_tutorials.h).
//
// A mod asks from a fight, a menu or a load; the window opens on the game's frame hook once the field has been the player's
// for CALM_MS, and the field stands still while it is up; in a co-op session only the player does. Who asked is kept
// until a save loads: whether that save has seen a tutorial is the save's to say (tutorial_seen).
#include "mod_tutorials.h"
#include "battle_actors.h"
#include "builtin_mods.h"
#include "game_field.h"
#include "game_watch.h"
#include "host.h"
#include "mod_ids.h"
#include "mod_json.h"
#include "mod_state.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "spoils_list.h"
#include "tutorials.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int menu_is_open(void);   // ui/menu.h, which needs Vulkan's headers

// The game's tip window doesn't hold the field by itself. The player's reasons to stand still are bits of a byte, the groups'
// pauses are counted: each hold needs its release. The bits are not counted, so the window doesn't open while one of them is set
// (player_held); a hold of the game's that began while the window is up would end with it. Addresses of the 2.0.0 game, the only
// one with the frame hook.
#define MAIN 0x7000000000ull
enum { PAUSE_PLAYER = 0x1e1bec, PAUSE_GROUPS = 0xf30e0, PLAYER_OBJ = 0x1fefb70, PLAYER_HOLDS = 0xb0, PLAYER_ALL = 7, GROUPS = 0x301e0 };
#ifndef MOD_TUTORIALS_TESTING
static int player_held(void) {
    const uint64_t player = LD64(MAIN + PLAYER_OBJ);
    return player && LD8(player + PLAYER_HOLDS) & PLAYER_ALL;
}
static void hold_player(Cpu *c, int hold) {
    const uint64_t player = LD64(MAIN + PLAYER_OBJ);
    if (player) rt_call(c, MAIN + PAUSE_PLAYER, 3, player, (uint64_t)PLAYER_ALL, (uint64_t)hold);
}
static void hold_groups(Cpu *c, int hold) { rt_call(c, MAIN + PAUSE_GROUPS, 2, (uint64_t)GROUPS, (uint64_t)hold); }
#endif

enum { CALM_MS = 1500, RELEASE_MS = 250, ATTACK_MS = 200 };   // RELEASE: the press that closed the window is over before the field gets it

static PlatMutex lock = PLAT_MUTEX_INIT;
static struct { char owner[64]; int done; } asked[TUTORIALS_MAX];   // under the lock, as are the next two
static int nasked;
static uint32_t asked_loads;
static int waiting;   // one of them is not done: a look without the lock

int mod_tutorials_waiting(void) { return __atomic_load_n(&waiting, __ATOMIC_ACQUIRE); }

int mod_tutorials_ask(const char *owner) {
    if (strlen(owner) >= sizeof asked[0].owner) return 0;
    plat_mutex_lock(&lock);
    const uint32_t loads = mod_state_save_loads();   // under the lock: an older count than another asker's would empty the list
    if (!loads) return plat_mutex_unlock(&lock), 0;
    if (asked_loads != loads) nasked = 0, asked_loads = loads;
    int i = 0;
    while (i < nasked && strcmp(asked[i].owner, owner)) i++;
    if (i == nasked && nasked < TUTORIALS_MAX) {
        snprintf(asked[i].owner, sizeof asked[i].owner, "%s", owner);
        asked[nasked++].done = 0;
        __atomic_store_n(&waiting, 1, __ATOMIC_RELEASE);
    }
    const int ok = i < nasked;
    plat_mutex_unlock(&lock);
    return ok;
}

// The first that waits; 0 when none does, or the save it asked in is gone.
static int first_waiting(char owner[64]) {
    const uint32_t loads = mod_state_save_loads();
    plat_mutex_lock(&lock);
    int i = 0;
    while (i < nasked && asked[i].done) i++;
    const int got = i < nasked && asked_loads == loads;
    if (got) memcpy(owner, asked[i].owner, sizeof asked[i].owner);
    else __atomic_store_n(&waiting, 0, __ATOMIC_RELEASE);
    plat_mutex_unlock(&lock);
    return got;
}
static void done(const char *owner) {
    plat_mutex_lock(&lock);
    for (int i = 0; i < nasked; i++)
        if (!strcmp(asked[i].owner, owner)) asked[i].done = 1;
    plat_mutex_unlock(&lock);
}

static struct { char owner[64]; } at_start[TUTORIALS_MAX];   // the game thread's, as is all below
static int nat_start;

// Whether the folder has a tutorial that is read here. A mod of ours with code in the game names that code in "features", and the
// code opens its tutorial; one without is like any player's mod.
static int declares(const char *folder) {
    char path[1300];
    uint64_t n = 0;
    if (snprintf(path, sizeof path, "%s/%s/mod.json", romfs_mods_dir(), folder) >= (int)sizeof path) return 0;
    char *text = plat_file_size(path) <= TUTORIAL_MANIFEST_MAX ? (char *)plat_file_read(path, &n) : NULL;
    const int has = text && json_has(text, n, "tutorial") && !(builtin_mods_ours(folder) && json_has(text, n, "features"));
    free(text);
    return has;
}

// The mods that are on changed, or a save loaded.
static void look(void) {
    static char folders[ROMFS_MODS_MAX][65];
    static uint32_t gen = ~0u, switches, loads;
    const uint32_t g = romfs_mods_generation(), s = mod_state_switches(), l = mod_state_save_loads();
    if (g != gen || s != switches) {
        gen = g, switches = s;
        plat_mutex_lock(&lock);
        for (int i = 0; i < nasked; i++) asked[i].done = 0;   // one whose mod was off may be shown now
        if (nasked) __atomic_store_n(&waiting, 1, __ATOMIC_RELEASE);
        plat_mutex_unlock(&lock);
        nat_start = 0;
        const int n = romfs_mods_enabled(folders, ROMFS_MODS_MAX);
        for (int i = 0; i < n; i++) {
            char owner[64];
            int starts = 0;
            if (!declares(folders[i])) continue;
            mod_ids_id_of(folders[i], owner);
            if (owner[0] && tutorials_from_folder(folders[i], owner, &starts) && starts && nat_start < TUTORIALS_MAX)
                snprintf(at_start[nat_start++].owner, sizeof at_start[0].owner, "%s", owner);
        }
    } else if (l == loads) return;
    loads = l;
    for (int i = 0; i < nat_start; i++) mod_tutorials_ask(at_start[i].owner);
}

// In a fight: by the player's own flag, which stays 0 while they are attacked with their weapon not drawn, or because an enemy that
// is in a fight itself has them as its target: them, or while they sit in their Skell (me is the Skell then) the pilot inside. One that
// has only seen them is in none. A look at the loaded characters takes many reads, so it is done every ATTACK_MS, and only while a
// tutorial waits or holds the player.
static int in_fight(uint64_t me) {
    static uint64_t next;
    static int attacked;
    if (!me) return 0;   // no leader to read; an enemy without a target has 0 too
    if (battle_actor_fights(me)) return 1;
    const uint64_t now = kern_now_ns() / 1000000;
    if (now < next) return attacked;
    next = now + ATTACK_MS, attacked = 0;
    BattlePilot p[BATTLE_PARTY];
    BattleActor skell;
    uint32_t inside = 0;
    for (int i = battle_actor_pilots(p); i-- > 0;)
        if (p[i].seated && battle_actor_read(p[i].used, ACTOR_SKELL, &skell) && skell.act == me) inside = p[i].idle;
    static BattleActor a[96];   // those in a fight; one past them would only not count
    const int n = battle_actors(a, 96, 1);
    for (int i = 0; i < n && !attacked; i++) {
        uint64_t target = 0;
        if (a[i].side != ACTOR_ENEMY) continue;
        attacked = (inside && a[i].target == inside) || (battle_actor_target(a[i].act, &target) && target == me);
    }
    return attacked;
}

static int field_is_free(Cpu *c) {
    const uint64_t me = battle_actor_leader();
    return me && !player_held() && !field_hud_away() && !field_busy() && !menu_is_open() &&
           !field_notice_up() && !game_watch_jumping() && !rt_spoils_list_live() && !tutorial_showing(c) && !in_fight(me);
}

static int up;   // our window is open, or closed for less than RELEASE_MS
static int groups_held, reader_held;
static void reader(Cpu *c, int hold) {
    if (hold == reader_held) return;
    reader_held = hold;
    hold_player(c, hold);
}
// The groups stand still while a player alone reads. In a session one game runs the enemies of all: held there, the others
// would find none to fight. So they are let go when a session begins with the window up, and not held again when it ends.
static void groups(Cpu *c, int hold) {
    if (hold == groups_held) return;
    groups_held = hold;
    hold_groups(c, hold);
}
static void frame(Cpu *c) {
    static uint64_t since;   // waiting: free since; up: closed since
    const uint64_t now = kern_now_ns() / 1000000;
    if (up) {
        if (session_answers_on()) groups(c, 0);
        // in a session the enemies are free, so a fight can take in the reader: let go for good, nobody stands held in one
        if (reader_held && !groups_held && rt_world_loaded() && in_fight(battle_actor_leader()))
            reader(c, 0), rt_log("mod tutorials: a fight began%s: the reader is let go",
                                 battle_actor_fights(battle_actor_leader()) ? "" : ", an enemy attacks");
        if (rt_world_loaded() && tutorial_showing(c)) {
            since = 0;
            return;
        }
        if (!since) since = now;
        if (rt_world_loaded() && now - since < RELEASE_MS) return;
        reader(c, 0), groups(c, 0);
        rt_log("mod tutorials: closed");
        up = 0, since = 0;
        return;
    }
    char owner[64], id[72];
    if (!first_waiting(owner)) {
        since = 0;
        return;
    }
    snprintf(id, sizeof id, "mod.%s", owner);
    if (!tutorial_there(id) || tutorial_seen(id)) {
        if (!tutorial_there(id) && mod_state_owner_on(owner)) rt_log("mod tutorials: %s asks for its tutorial, but has none that can be used", owner);
        done(owner);
        return;
    }
    if (!rt_world_loaded() || !field_is_free(c)) since = 0;
    else if (!since) since = now;
    else if (now - since >= CALM_MS) {
        since = 0;
        if (tutorial_first(c, id)) reader(c, 1), groups(c, !session_answers_on()), up = 1;
        // neither opened nor listed: the save's marks aren't in for a moment (it is being saved, or after a fast travel), so later
        if (up || tutorial_seen(id)) done(owner);
    }
}

void mod_tutorials_frame(Cpu *c) {
    look();
    if (!up && !mod_tutorials_waiting()) return;
    uint64_t x[19], lr = c->x[30];
    __uint128_t v[32];
    memcpy(x, c->x, sizeof x), memcpy(v, c->v, sizeof v);
    frame(c);
    memcpy(c->x, x, sizeof x), memcpy(c->v, v, sizeof v);
    c->x[30] = lr;
}
