// The game watch (game_watch.h): fast travels, party wipes, moves to another zone, coming into New LA, and the family of
// each defeated enemy and whether the game counted it, told as the mods' events (mod_events.h).
//
// Three entry hooks of its own (recomp/field.py), on the game thread:
// - main+0x1d45f0, the game counting a defeat toward the enemy's family for its achievements (x0 = the enemy's battle part, *(actor+0x200); its u16 at
//   +0x3d66 is the family's play statistic id, 512..705: all suids share one). The defeat report (main+0x17dad0, game_field.c
//   rt_field_defeat) takes the family for enemy.defeated; a hook ahead of it (main+0x1a4248) says which enemy it is
//   about. The game counts any enemy, one without a family too, but not a defeat that is another player's: its three
//   callers ask the one who struck (bit 6 of the byte at +0xd0: somebody another game plays).
// - main+0x12f960 and main+0x130340, the game's two map jumps (x0 = the request): every door, story or mission warp and
//   fast travel ends in one of them (main+0x130258 picks between them; the fast travel and some scripts call them
//   directly).
// The rest is read each present: a fast travel is the game's play statistic 675 (game data + 0x90C28 + (id - 512) * 4)
// rising. A wipe is bit 13 (0x2000) of the word at *(main+0x1df5960) + 0x10 turning on: the flag the game's own
// all-party-dead script check (main+0x3dfbc0) reads; it stays on 3-4 s until the party is rebuilt at a landmark and is
// never on in a fight, a fast travel or a load (statistic 648 is not written then, so the flag is read instead).
// On another game build than 2.0.0 the hooks are not there and the update reads nothing (rt_world_loaded stays 0 there,
// as its hooks are the 2.0.0 game's too): the addresses are that build's.
#include "dev_warp.h"
#include "game_watch.h"
#include "host.h"
#include "mod_events.h"
#include "mod_state.h"
#include <string.h>

enum { GW_DATA = 0x1dc1408, GW_STATS = 0x90c28, GW_FAST_TRAVEL = 675, GW_WIPE_STATE = 0x1df5960, GW_WIPE_BIT = 0x2000,
       GW_FAMILY_AT = 0x3d66 };

// The save loads seen: a change of the enabled mods is the same save and party.
static uint32_t gw_loads(void) { return mod_state_save_loads(); }

int game_watch_running(void) {
    return mod_events_listened(MOD_EV_FAST_TRAVELED) || mod_events_listened(MOD_EV_PARTY_WIPED) ||
           mod_events_listened(MOD_EV_ZONE_MOVED) || mod_events_listened(MOD_EV_CITY_ENTERED);
}

// ---- The family of the defeat being reported
// main+0x1d45f0 counts a defeat in the family statistics as the blow lands; the game reports the defeat (main+0x17dad0) when it
// handles that enemy's death, on the same game thread. Several counts can come before the first report, so each is kept by the
// enemy's battle part until that enemy is reported. One that is never reported goes with a save load, or when GW_COUNTS newer
// ones came; before that only an enemy in the same place in memory could take it. (The loads seen also go up once a while into
// a New Game: a defeat counted before that and reported after it has no family.)
enum { GW_COUNTS = 32 };
static struct { uint64_t part; uint32_t family; } gw_counts[GW_COUNTS];
static unsigned gw_next;
static uint64_t gw_dying;
static void gw_counts_of_this_load(void) {
    static uint32_t of_loads;
    const uint32_t loads = gw_loads();
    if (of_loads != loads) of_loads = loads, memset(gw_counts, 0, sizeof gw_counts);
}
void rt_watch_family(Cpu *c) {
    gw_counts_of_this_load();
    const uint64_t part = c->x[0];
    if (!part) return;
    unsigned i = 0;
    while (i < GW_COUNTS && gw_counts[i].part != part) i++;
    if (i == GW_COUNTS) i = gw_next++ % GW_COUNTS;
    gw_counts[i].part = part, gw_counts[i].family = *(volatile uint16_t *)(part + GW_FAMILY_AT);   // loads; noted whether or not anyone runs
}
void rt_watch_dying(uint64_t part) { gw_dying = part; }
uint32_t game_watch_family_take(int *counted) {
    const uint64_t part = gw_dying;
    gw_dying = 0, *counted = 0;
    gw_counts_of_this_load();
    for (int i = 0; part && i < GW_COUNTS; i++)
        if (gw_counts[i].part == part) return gw_counts[i].part = 0, *counted = 1, gw_counts[i].family;
    return 0;
}

// ---- Fast travel and party wipe
// The fast travel statistic and the wipe flag (0 or not) as read this present. A change of save is a load, and the
// watch starting again may follow travels it never saw, so the first values after either are only taken in.
static uint32_t gw_stats_loads = ~0u;
static int gw_stats_fresh = 1;
void game_watch_stats(uint32_t fast_travels, uint32_t wiped) {
    static uint32_t ft_seen, wiped_seen;
    const uint32_t loads = gw_loads();
    if (gw_stats_fresh || gw_stats_loads != loads) {
        gw_stats_fresh = 0, gw_stats_loads = loads;
        ft_seen = fast_travels, wiped_seen = wiped;
        return;
    }
    if (fast_travels > ft_seen) mod_event_fire(MOD_EV_FAST_TRAVELED, NULL, 0);
    if (wiped && !wiped_seen) mod_event_fire(MOD_EV_PARTY_WIPED, NULL, 0);
    ft_seen = fast_travels, wiped_seen = wiped;
}

// ---- A move to another zone
// The zone id alone doesn't tell: it also changes on foot, with no load (at New LA's edge, 1001 to 1501, and between
// its districts). Every move the game makes itself ends in one of its two map jump functions, so a jump is noted with
// the zone it started in. The party is away once its leader is missing or the zone reads 0 (a frame or two in game) or
// the leader is suddenly GW_LEAP_M from where they were. The zone id follows the party by a number of frames, 30 behind
// a door in New LA whether they take half a second (60 fps) or a whole one (30 fps), so the zones are compared as soon
// as it differs, and only GW_SETTLE_FRAMES presents and GW_SETTLE_MS after the landing, whichever comes last, the jump
// is over: the same zone is no move. A jump that never moves the party (GW_JUMP_MS) is dropped, so a border walked
// across later is not taken for its end, and so is one from before a save load. A warp that leads straight into
// another, the party still away, is one move from the zone the first started in, and a jump from the open sea (zone
// 0) starts from the last real zone. Nothing is read while no jump is under way.
enum { GW_JUMP_MS = 15000, GW_SETTLE_MS = 1000, GW_SETTLE_FRAMES = 60, GW_LEAP_M = 50 };
static struct { int on, away, had; uint32_t from, loads, frames; uint64_t ms, landed; float at[3]; } gw_jump;
static int gw_jump_asked;   // a map jump was asked for (the game thread's hook), from zone gw_jump_from
static uint32_t gw_jump_from;
static uint32_t gw_city_last;   // the last real zone the party was in (game_watch_zone)

void game_watch_jump(uint32_t from, uint64_t now_ms) {
    if (gw_jump.on && gw_jump.away && !gw_jump.landed && gw_jump.from && gw_jump.loads == gw_loads()) {
        gw_jump.ms = now_ms;   // the zone the first one started in counts
        return;
    }
    if (!from) from = gw_city_last;   // from the open sea
    gw_jump = (__typeof__(gw_jump)){.on = 1, .from = from, .loads = gw_loads(), .ms = now_ms};
}
int game_watch_jumping(void) { return gw_jump.on || __atomic_load_n(&gw_jump_asked, __ATOMIC_ACQUIRE); }

void game_watch_landed(uint32_t zone, const float *at, uint64_t now_ms) {
    if (!gw_jump.on) return;
    if (gw_jump.loads != gw_loads()) {   // a save loaded under it: not a move of this save's party
        gw_jump.on = 0;
        return;
    }
    if (!zone || !at) {
        gw_jump.away = 1, gw_jump.landed = 0;
        return;
    }
    if (gw_jump.had) {
        const float x = at[0] - gw_jump.at[0], y = at[1] - gw_jump.at[1], z = at[2] - gw_jump.at[2];
        if (x * x + y * y + z * z > (float)GW_LEAP_M * GW_LEAP_M) gw_jump.away = 1, gw_jump.landed = 0;
    }
    memcpy(gw_jump.at, at, sizeof gw_jump.at), gw_jump.had = 1;
    if (!gw_jump.away) {
        if (now_ms - gw_jump.ms > GW_JUMP_MS) gw_jump.on = 0;
        return;
    }
    if (!gw_jump.landed) gw_jump.landed = now_ms, gw_jump.frames = 0;
    if (zone != gw_jump.from) {
        gw_jump.on = 0;
        const uint32_t moved[2] = {zone, gw_jump.from};
        mod_event_fire(MOD_EV_ZONE_MOVED, moved, 2);
    } else if (++gw_jump.frames >= GW_SETTLE_FRAMES && now_ms - gw_jump.landed >= GW_SETTLE_MS) {
        gw_jump.on = 0;
    }
}

// The game's map jump is asked for (x0 = the request), on the game thread.
void rt_watch_jump(Cpu *c) {
    (void)c;   // that a jump is asked for is enough: the zones tell where it goes
    if (!game_watch_running()) return;
    __atomic_store_n(&gw_jump_from, dev_warp_zone(), __ATOMIC_RELAXED);
    __atomic_store_n(&gw_jump_asked, 1, __ATOMIC_RELEASE);
}

// ---- Coming into New LA
// From the field, on foot, by Skell or flying; no map jump tells, so the zone id does, read each present. Going out of
// the city, from one of its districts to another and from one continent to another are no entry. 0 (a load, the open
// sea) is no zone: the last real one counts.
static int gw_in_new_la(uint32_t zone) {
    return zone == 1001 || zone == 1101 || zone == 1201 || zone == 1301 || zone == 1401;
}
void game_watch_zone(uint32_t zone) {
    if (!zone) return;
    if (gw_city_last && !gw_in_new_la(gw_city_last) && gw_in_new_la(zone)) {
        const uint32_t into[2] = {zone, gw_city_last};
        mod_event_fire(MOD_EV_CITY_ENTERED, into, 2);
    }
    gw_city_last = zone;
}

// ---- Every present
static uint32_t gw_stat(uint64_t gd, int id) { return *(volatile uint32_t *)(gd + GW_STATS + (uint64_t)(id - 512) * 4); }

void game_watch_update(void) {
    static uint64_t base;
    if (!game_watch_running() || !rt_world_loaded()) {   // nothing to carry into a later start
        gw_jump.on = 0, gw_city_last = 0, gw_stats_fresh = 1;
        __atomic_store_n(&gw_jump_asked, 0, __ATOMIC_RELAXED);
        return;
    }
    if (!base) {
        const RtLoaded *m = ldr_module(0);
        if (!m) return;
        base = m->base;
    }
    const uint64_t gd = LD64(base + GW_DATA), ws = LD64(base + GW_WIPE_STATE);
    if (gd) game_watch_stats(gw_stat(gd, GW_FAST_TRAVEL), ws ? LD32(ws + 0x10) & GW_WIPE_BIT : 0);
    // after the fast travel check: a fast travel into another zone is told as a fast travel first
    const uint64_t now_ms = kern_now_ns() / 1000000;
    if (__atomic_exchange_n(&gw_jump_asked, 0, __ATOMIC_ACQUIRE))
        game_watch_jump(__atomic_load_n(&gw_jump_from, __ATOMIC_RELAXED), now_ms);
    if (gw_jump.on) {
        float p[3];
        const int here = dev_warp_player_pos(p);
        game_watch_landed(dev_warp_zone(), here ? p : NULL, now_ms);
    }
    game_watch_zone(dev_warp_zone());
}
