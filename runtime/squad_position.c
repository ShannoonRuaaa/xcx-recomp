// Party AI Positioning: a few arts do more from behind a foe or from its side, and the game's own squad AI never sees to that. In test
// fights it used such an art from the right spot between one time in seven and two in five. With the mod positioning on
// (its folder in mods/, "features": ["positioning"] in its mod.json), the member walks there first.
//
// - Which arts: no table column marks them; the bonus is only in each art's caption. So the mod lists them, by BTL_ArtsList row:
//   "positions" in its mod.json. Another mod that is on can add its own arts the same way.
// - How: the squad script asks the engine for an art through its queue function (main+0x4dfc0). A request for a back or side art from
//   elsewhere is held, the member walks, and the same request goes in again: once there, when the foe turns to face the member (only
//   its front can be reached then), when it goes too far off, or after 5 seconds. Not held at all when the way is too long for that.
// - Who: squad members at party positions 1 to 3, on foot, in a fight. Not the leader, whom the player drives, and in co-op not a
//   character another game moves: the companions belong to the owner of the room, whose game does this for them or doesn't.
// - Where a member is: its angle around the foe against the foe's facing (actor +0x64, yaw in radians, 0 = +z). The game's own
//   sectors, from its MovePosition native (main+0x3c8080): front within 45 degrees of the facing, sides 45 to 135, back past 135.
// - The steering: each AI object holds its mover at +0x40 (main+0x4bd0c passes ai+0x40 to the mover's frame step
//   main+0x4126c, which tail-calls the update main+0x413f0). rt_squad_position_move is an entry hook on that update.
//   For a member with a live want it rewrites the mover to mode 1 (go to a point) with our goal, right before the
//   update reads it, every frame, so the squad script's own MoveTarget order (mode 0xd, follow the target) is replaced
//   while it lasts. Mover fields: goal (x, y, z floats) +0x30, mode +0x60, arrival radius +0x64 (its sign
//   +0xa0), keep-height flag +0x78 (0: walk flat), best distance so far +0xa4 (100000.0 to reset, 0 at +0xa8), new-order
//   byte +0xd5.
// - Where to: the nearest edge of that side, 10 degrees inside it, the shortest way there; at a big foe that is far out. A member that
//   stops getting anywhere (something blocks the line) goes round instead, 60 degrees at a time at its own distance. Once the art is
//   sent, the goal is the foe itself along the member's own angle, so the game's walk into the art's reach stays on that side.
// - On or off, and the list of arts, are read again at the battle step after the enabled mods changed. Off, the
//   battle step compares their version with the one it read, and the other two hooks are one check each.
// The reads are plain ones: every hook runs on the game's thread, on objects the game is using at that moment.
#include "cfg.h"
#include "host.h"
#include "mod_json.h"
#include "mod_limits.h"
#include "mod_state.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const char rt_game_name[];
int coop_players_elsewhere(uint64_t actor);   // coop_players.h, which needs the generated layout.h

#ifndef MAIN   // tests/squad_position_check.c gives memory of its own
#define MAIN 0x7000000000ull
#endif
enum { MOVER = 0x40, MODE = 0x60, GOAL = 0x30, NEW_ORDER = 0xd5, LIMIT = 0xa4, RADIUS = 0x64, RADIUS_SIGN = 0xa0, KEEP_Y = 0x78 };
enum { ACT_OVERDRIVE = 184, ACT_REVIVE = 188 };
enum { QUEUE = 0x4dfc0, IS_CLASS = 0x2007b0, ART_OF_SLOT = 0x191238, ACT_ART = 213, ACT_NOW = 0x10, Q_ACT = 0x14, Q_SLOT = 0x18, FOLLOW = 0xd /* mover mode */ };
enum { CLOSE = 4 /* with a side: in toward the foe along the member's own angle */ };
enum { BACK = 1, SIDE = 2 };
enum { HANDLES = 0x1d55130 };
enum { ARTS = 2048, WANTS = 4, MEMBERS = 8 };
#define PI_F 3.14159265f
#define LIVE_NS 400000000ull
#define WAIT_NS 5000000000ull    // an art waits this long for its side, then it is used from wherever the member stands
#define START_NS 4000000000ull   // sent again and not started by then: given up

static uint8_t sides[ARTS];      // by art: BACK, SIDE, 0 anywhere
static int on, trace;
static int active;               // on or trace
static uint64_t looked;          // the state of the enabled mods they were read from, + 1; 0 never
static uint32_t rd32(uint64_t a) { return a ? *(volatile uint32_t *)a : 0; }
static uint64_t rd64(uint64_t a) { return a ? *(volatile uint64_t *)a : 0; }
static uint16_t rd16(uint64_t a) { return a ? *(volatile uint16_t *)a : 0; }
static uint8_t rd8(uint64_t a) { return a ? *(volatile uint8_t *)a : 0; }
static float rdf(uint64_t a) { return a ? *(volatile float *)a : 0.0f; }
static double secs(void) { return (double)kern_now_ns() / 1e9; }   // for the log lines

static uint64_t actor_of(uint32_t h) {   // the actor of a handle, 0 for one that is gone (battle_actors.c says how)
    const uint64_t t = rd64(MAIN + HANDLES);
    if (!t || !(h & 0x7ffffu)) return 0;
    const uint64_t e = h & 0x80000000u ? t + 0x1a028 + (uint64_t)((h >> 19) & 0xfff) * 0x18 : t + (uint64_t)(h >> 19) * 0x18;
    return rd32(e + 0x20) == (h & 0x7ffffu) ? rd64(e + 0x10) : 0;
}
static float distance(uint64_t a, uint64_t b) {
    const float x = rdf(a + 0x50) - rdf(b + 0x50), y = rdf(a + 0x54) - rdf(b + 0x54), z = rdf(a + 0x58) - rdf(b + 0x58);
    return sqrtf(x * x + y * y + z * z);
}
static int faces(uint64_t foe, uint64_t me) { return rd32(foe + 0x138) == rd32(me + 0x130); }   // it turns to them: only its front is there
static const char *side_name(int s) { return s == BACK ? "back" : "side"; }

// ---- The arts. "positions": {"back": [6, 72], "side": [25]} at the top level of a mod's mod.json.
static int add_list(const char *obj, const char *end, const char *key, int side) {
    const char *q = json_at(obj, end, key);
    int n = 0;
    if (!q || *q != '[') return 0;
    for (++q; q < end && *q != ']';) {
        if (*q == ',' || *q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') { ++q; continue; }
        char *e = (char *)q;
        const long art = *q >= '0' && *q <= '9' ? strtol(q, &e, 10) : 0;
        const int whole = *e == ',' || *e == ']' || *e == ' ' || *e == '\t' || *e == '\r' || *e == '\n';
        if (whole && art > 0 && art < ARTS) sides[art] = (uint8_t)side, n++;
        for (q = e; q < end && *q != ',' && *q != ']'; ++q) {}   // anything but a whole number is left out
    }
    return n;
}

static int add_arts(const char *folder) {
    char path[1300];
    const char *dir = romfs_mods_dir();
    if (!dir || snprintf(path, sizeof path, "%s/%s/mod.json", dir, folder) >= (int)sizeof path) return 0;
    uint64_t size = 0;
    char *const text = (char *)plat_file_read(path, &size);
    if (!text) return 0;
    const char *end = text + size, *obj = size <= MOD_LIMIT_JSON_BYTES ? json_at(text, end, "positions") : NULL;
    if (!obj || *obj != '{') return free(text), 0;
    int depth = 0;
    const char *e = obj;   // the object's own end, so a "back" further down in the file isn't taken for it
    for (; e < end; ++e) {
        if (*e == '{') depth++;
        else if (*e == '}' && !--depth) { ++e; break; }
    }
    const int n = add_list(obj, e, "back", BACK) + add_list(obj, e, "side", SIDE);
    free(text);
    return n;
}

static void look(void) {
    const char *force = cfg_from_env("XCX_POSITIONING") ? cfg_get("XCX_POSITIONING") : NULL;
    if (!strcmp(rt_game_name, "2.0.0")) {   // the build the hooks are for
        on = force ? !strcmp(force, "1") : mod_state_feature("positioning", NULL, 0);
        trace = cfg_bool("XCX_POSITIONING_TRACE");
    }
    const int was = active;
    active = on || trace;   // (the trace also tells how the game does without the mod)
    memset(sides, 0, sizeof sides);
    if (!active) {
        if (was) rt_log("positioning: off");
        return;
    }
    int arts = add_arts("positioning"), more = 0;
    char (*ids)[65] = mod_state_on() ? malloc(ROMFS_MODS_MAX * sizeof *ids) : NULL;
    const int n = ids ? romfs_mods_priority(ids, ROMFS_MODS_MAX) : 0;
    for (int i = n - 1; i >= 0; i--)   // the mod that wins comes first in the list, so it goes on last
        if (strcmp(ids[i], "positioning") && !romfs_mods_unmet(ids[i], NULL, 0)) more += add_arts(ids[i]);
    free(ids);
    rt_log("positioning: %s, %d back and side arts%s", on ? "on" : "off, watching", arts + more, more ? " (some from other mods)" : "");
}

static int side_of(int art) { return on && art > 0 && art < ARTS ? sides[art] : 0; }

// ---- The steering

// The member's angle around the foe, radians: 0 = in front of it, +-pi = behind.
static float angle_around(uint64_t foe, uint64_t me) {
    float a = atan2f(rdf(me + 0x50) - rdf(foe + 0x50), rdf(me + 0x58) - rdf(foe + 0x58)) - rdf(foe + 0x64);
    if (!isfinite(a)) return 0.0f;
    while (a > PI_F) a -= 2 * PI_F;
    while (a < -PI_F) a += 2 * PI_F;
    return a;
}

static float degrees(uint64_t foe, uint64_t me) { return foe && me ? angle_around(foe, me) * 180.0f / PI_F : 0.0f; }

static int place(uint64_t foe, uint64_t me) {
    float d = fabsf(degrees(foe, me));
    return d > 135.0f ? BACK : d > 45.0f ? SIDE : 0;
}

// On that side and 3 degrees inside it: an art sent right on the line started on the wrong side of it (a member at 45 degrees, its art
// at 44), since it moves on before the art starts.
static int well_in(uint64_t foe, uint64_t me, int side) {
    const float d = fabsf(degrees(foe, me));
    return side == BACK ? d > 138.0f : d > 48.0f && d < 132.0f;
}

static struct {
    uint64_t ai, ns;
    int side;
    int round;           // the straight line got nowhere: go round the foe for the rest of this walk
    uint64_t chk_ns;     // the last progress check (every 0.5 s): where the member stood then
    float chk_x, chk_z;
} wants[WANTS];
static volatile int live;   // a want was given in the last LIVE_NS: the hook looks further

static void want_side(uint64_t ai, int side) {
    uint64_t now = kern_now_ns();
    int k = -1;
    for (int i = 0; i < WANTS; i++)
        if (wants[i].ai == ai) { k = i; break; }
    for (int i = 0; k < 0 && i < WANTS; i++)
        if (!wants[i].ai || now - wants[i].ns > LIVE_NS) k = i;
    if (k < 0) return;
    if (wants[k].ai != ai || now - wants[k].ns > LIVE_NS || wants[k].side != side) wants[k].round = 0, wants[k].chk_ns = 0;
    wants[k].ai = ai, wants[k].ns = now, wants[k].side = side;
    live = 1;
}

static void drop(uint64_t ai) {
    for (int i = 0; i < WANTS; i++)
        if (wants[i].ai == ai) wants[i].ai = 0;
}

// An art of theirs is under way. The AI's current act alone doesn't say: it is 213 from
// the first step of the walk to an art, and it stays 213 after the art until the script queues something else, so a member
// whose requests are dropped would stand still for the whole wait.
static int art_running(uint64_t me) {   // its BTL_ArtsList row, 0 none
    const uint64_t holder = rd64(me + 0x1e0), rec = holder ? rd64(holder + 0x12b8) : 0;
    const int r = rec ? (int)rd32(rec + 0x512c) : -1;
    if (r < 0 || r >= 40 || rd8(rec + 0x64 + (uint64_t)r * 0x130)) return 0;
    const int art = (int)rd32(rec + 0x38 + (uint64_t)r * 0x130);
    return art > 0 ? art : 0;
}

// The nearest spot on a side from an angle (0 to pi) and a distance: its angle, 10 degrees inside the side, and its distance in *r,
// which comes in as the least it may be.
static float near_edge(int side, float cur, float dist, float *r) {
    const float in = (side == BACK ? 145 : cur > PI_F / 2 ? 125 : 55) * PI_F / 180, off = fabsf(in - cur);
    if (off < PI_F / 2 && dist * cosf(off) > *r) *r = dist * cosf(off);
    return in;
}

// More than a member walks in the time an art waits: of 47 walks in the test fights those under 20 m often got there (20 of 35), the
// longer ones never (0 of 12), so waiting would only cost them the time.
static int too_long(uint64_t foe, uint64_t me, int side) {
    const float cur = fabsf(angle_around(foe, me)), dx = rdf(me + 0x50) - rdf(foe + 0x50), dz = rdf(me + 0x58) - rdf(foe + 0x58);
    const float dist = sqrtf(dx * dx + dz * dz);
    float r = dist < 3 ? 3 : dist > 5 ? 5 : dist;
    const float off = fabsf(near_edge(side, cur, dist, &r) - cur);
    return dist * dist + r * r - 2 * dist * r * cosf(off) > 20.0f * 20.0f;
}

// Writes our order into the member's mover when it has a live want. 1: written.
static int steer(uint64_t ai) {
    uint64_t mv = ai + MOVER;
    uint64_t now = kern_now_ns();
    int k = -1, any = 0;
    for (int i = 0; i < WANTS; i++) {
        if (!wants[i].ai || now - wants[i].ns > LIVE_NS) continue;
        any = 1;
        if (wants[i].ai == ai) k = i;
    }
    if (!any) live = 0;
    if (k < 0) return 0;
    uint64_t me = actor_of(rd32(ai + 8));
    if (!me || !(*(volatile uint16_t *)(me + 0xb6) & 0x20)) return 0;   // not in a fight
    uint64_t foe = actor_of(rd32(me + 0x138));
    if (!foe || foe == me) return 0;
    if (faces(foe, me)) return 0;
    if (rd32(ai + 0x10) == 213 && art_running(me)) return 0;   // an art plays out in place
    float mx = rdf(me + 0x50), mz = rdf(me + 0x58);
    float fx = rdf(foe + 0x50), fy = rdf(foe + 0x54), fz = rdf(foe + 0x58), yaw = rdf(foe + 0x64);
    float dx = mx - fx, dz = mz - fz, dist = sqrtf(dx * dx + dz * dz);
    if (!isfinite(dist) || !isfinite(yaw)) return 0;
    const int side = wants[k].side, kind = side & (BACK | SIDE);
    const float cur = angle_around(foe, me), sg = cur >= 0 ? 1.0f : -1.0f, deg = PI_F / 180;
    float want, r;
    if (side & CLOSE) {   // the art is sent: in toward the foe, along the member's angle
        const float lo = (kind == BACK ? 145 : 55) * deg, hi = (kind == BACK ? 180 : 125) * deg, ac = fabsf(cur);
        want = sg * (ac < lo ? lo : ac > hi ? hi : ac);
        r = 1.0f;
    } else {
        // progress: under 0.4 m in 0.5 s while still away from the side's middle = blocked, so go round
        const float middle = sg * (kind == BACK ? 180 : 90) * deg;
        if (!wants[k].chk_ns || now - wants[k].chk_ns > 500000000ull) {
            const float px = mx - wants[k].chk_x, pz = mz - wants[k].chk_z;
            if (wants[k].chk_ns && px * px + pz * pz < 0.16f && fabsf(middle - cur) > 10 * deg) wants[k].round = 1;
            wants[k].chk_ns = now, wants[k].chk_x = mx, wants[k].chk_z = mz;
        }
        r = dist < 3.0f ? 3.0f : dist > 5.0f ? 5.0f : dist;
        want = sg * near_edge(kind, fabsf(cur), dist, &r);
        if (wants[k].round) {   // 60 degrees at a time, at the member's own distance (a big foe's body edge)
            const float diff = want - cur, step = PI_F / 3;
            want = cur + (diff > step ? step : diff < -step ? -step : diff);
            if (dist > r) r = dist;
        }
    }
    float a = want;
    float goal[3] = {fx + r * sinf(yaw + a), fy, fz + r * cosf(yaw + a)};
    memcpy((void *)(uintptr_t)(mv + GOAL), goal, sizeof goal);
    *(volatile uint32_t *)(mv + MODE) = 1;
    *(volatile uint8_t *)(mv + NEW_ORDER) = 1;
    *(volatile float *)(mv + LIMIT) = 100000.0f;
    *(volatile uint32_t *)(mv + LIMIT + 4) = 0;
    *(volatile float *)(mv + RADIUS) = 1.0f;
    *(volatile uint32_t *)(mv + RADIUS_SIGN) = 0;
    *(volatile uint32_t *)(mv + KEEP_Y) = 0;
    return 1;
}

// Entry hook on the mover update main+0x413f0 (x0 = the mover; every frame for every AI object that moves, NPCs in the
// field too, so the off path is one load and compare). Plain reads and writes, no guest calls.
void rt_squad_position_move(uint64_t mv) {
    if (!live) return;
    uint64_t ai = mv ? *(volatile uint64_t *)(mv + 8) : 0;
    if (ai && ai == mv - MOVER) steer(ai);
}

// Between orders the game leaves the mover idle (mode 0), and then its frame step never calls the update, so the hook above never
// runs. So an idle mover gets the order here, from the battle step; the update takes it over from the next frame.
static void wake(uint64_t ai) {
    if (live && ai && rd32(ai + MOVER + MODE) == 0) steer(ai);
}

// ---- One entry per member

typedef struct {
    uint64_t ai, seen;
    int state;               // 1 a request is held while the member walks, 2 sent again and waiting to start
    int slot, held, side, dropped;
    uint64_t a3, a4, held_ns;
    uint32_t foe;
    float from;
    uint32_t near_foe;       // the target, and the farthest the game itself had the member stand from it
    float near;
    // the trace
    int running, starts, sided, right, wrong_faced, holds, lost;
} Place;
static Place places[MEMBERS];

static Place *of(uint64_t ai) {
    int k = 0;
    for (int i = 0; i < MEMBERS; i++) {
        if (places[i].ai == ai) return places[i].seen = kern_now_ns(), &places[i];
        if (places[i].seen < places[k].seen) k = i;
    }
    memset(&places[k], 0, sizeof places[k]);   // the one not seen for longest: an AI object of an earlier load
    places[k].ai = ai, places[k].seen = kern_now_ns();
    return &places[k];
}

static uint64_t foe_of(uint64_t me) {
    uint64_t foe = actor_of(rd32(me + 0x138));
    return foe && foe != me ? foe : 0;
}
static int pc_of(uint64_t me) { return rd16(me + 0x28c); }

static int art_at(Cpu *c, uint64_t me, int slot) {
    uint64_t holder = rd64(me + 0x1e0);
    if (slot < 0 || slot > 7 || !holder || !(rt_call(c, MAIN + IS_CLASS, 2, holder, (uint64_t)0xf) & 1)) return 0;
    return (int)(int32_t)(uint32_t)rt_call(c, MAIN + ART_OF_SLOT, 2, holder, (uint64_t)slot);
}

static int squad_member(uint64_t me) {   // a person at party position 1..3: not the leader, whom the player steers, and no Skell
    const int pos = me && rd8(me + 0xb4) == 2 ? rd16(me + 0x28e) : 0;
    return pos >= 1 && pos <= 3;
}

// Too far off to be fighting: there is no point in walking round a foe that left. The game's own follow distance grows with the foe
// (97 m from the middle of the biggest), so it is that and 10 m, and never under 20 m, from where a fight begins. Only its follow order
// names it, and between orders there is none, so it is remembered while the target stays the same.
static void note_near(Place *p, uint64_t me) {
    const uint32_t foe = rd32(me + 0x138);
    if (p->near_foe != foe) p->near_foe = foe, p->near = 0;
    if (rd32(p->ai + MOVER + MODE) != FOLLOW) return;
    const float r = rdf(p->ai + MOVER + RADIUS);
    if (r > p->near && r < 200) p->near = r;
}
static void stop_all(void) {   // no hold and no walk outlives a change of the switch or the list
    for (int i = 0; i < MEMBERS; i++) places[i].state = 0;
    memset(wants, 0, sizeof wants), live = 0;
}
static int far_off(const Place *p, uint64_t me, uint64_t foe) { return distance(me, foe) > (p->near > 10 ? p->near + 10 : 20); }

// Entry hook on the engine's queue function main+0x4dfc0 (x0 = the AI object, w1 = the act, 213 = use an art, w2..w4 its arguments: the
// palette slot, 90, 0). 1: the request is held, and the function returns.
int rt_squad_position_queue(Cpu *c) {
    if (!on || c->x[30] == RT_RET_HOST) return 0;   // (from our own code: an art sent again)
    const uint64_t ai = c->x[0], me = actor_of(rd32(ai + 8));
    if (!squad_member(me) || !(rd16(me + 0xb6) & 0x20)) return 0;
    if (coop_players_elsewhere(me)) {
        if (trace && (uint32_t)c->x[1] == ACT_ART)
            rt_log("positioning: pc %d another game's: its art slot %d is left alone %.3f s", pc_of(me), (int)(uint32_t)c->x[2], secs());
        return 0;
    }
    Place *p = of(ai);
    const int act = (int)(uint32_t)c->x[1], slot = (int)(uint32_t)c->x[2];
    if (p->state && (act == ACT_OVERDRIVE || act == ACT_REVIVE)) {   // these come first: the hold is over, and nobody is steered away from them
        if (trace) rt_log("positioning: pc %d art %d: given up for act %d %.3f s", pc_of(me), p->held, act, secs());
        p->state = 0;
        drop(ai);
        return 0;
    }
    if (p->state == 1) return act == ACT_ART ? p->dropped++, 1 : 0;   // the held art goes first
    // sent again and still in the queue: the script's next act, pacing about say, would take its place
    if (p->state == 2) return act == ACT_ART || (rd32(ai + Q_ACT) == ACT_ART && (int)rd32(ai + Q_SLOT) == p->slot) ? p->dropped++, 1 : 0;
    if (act != ACT_ART) return 0;
    note_near(p, me);
    uint64_t keep[31];
    __uint128_t vkeep[8];
    memcpy(keep, c->x, sizeof keep), memcpy(vkeep, c->v, sizeof vkeep);
    const int art = art_at(c, me, slot), side = side_of(art);
    memcpy(c->x, keep, sizeof keep), memcpy(c->v, vkeep, sizeof vkeep);
    uint64_t foe = side ? foe_of(me) : 0;
    if (!foe) return 0;
    const char *go = place(foe, me) == side ? "in place" : faces(foe, me) ? "the foe faces them" : far_off(p, me, foe) ? "too far off" : too_long(foe, me, side) ? "too long a way" : NULL;
    if (go) {
        if (trace)
            rt_log("positioning: pc %d the game's art %d (%s) goes on at %.0f degrees, %.1f m (the game's %.0f): %s %.3f s", pc_of(me), art, side_name(side),
                   (double)degrees(foe, me), (double)distance(me, foe), (double)p->near, go, secs());
        return 0;
    }
    p->state = 1, p->slot = slot, p->held = art, p->side = side, p->a3 = keep[3], p->a4 = keep[4], p->dropped = 0;
    p->held_ns = kern_now_ns(), p->foe = rd32(me + 0x138), p->from = degrees(foe, me), p->holds++;
    if (trace)
        rt_log("positioning: pc %d holds the game's art %d (%s) at %.0f degrees, %.1f m %.3f s", pc_of(me), art, side_name(side), (double)p->from,
               (double)distance(me, foe), secs());
    return 1;
}

// The trace: where the member stood as each art started.
static void started(Place *p, uint64_t me, int art) {
    const int side = art < ARTS ? sides[art] : 0;
    uint64_t foe = side ? foe_of(me) : 0;
    p->starts++;
    if (foe) {
        const int right = place(foe, me) == side, f = faces(foe, me);
        p->sided++, p->right += right, p->wrong_faced += !right && f;
        rt_log("positioning: pc %d starts %s art %d from %.0f degrees, %.1f m: %s%s%s %.3f s", pc_of(me), side_name(side), art, (double)degrees(foe, me),
               (double)distance(me, foe), right ? "right" : "wrong", !right && f ? ", the foe faces them" : "",
               p->state == 2 && art == p->held ? ", held" : "", secs());
    }
    rt_log("positioning: pc %d so far: %d arts, %d back or side, %d of them right, %d wrong with the foe facing them; %d held, %d lost %.3f s",
           pc_of(me), p->starts, p->sided, p->right, p->wrong_faced, p->holds, p->lost, secs());
}

static void held(Cpu *c, Place *p, uint64_t me, int art) {
    const uint64_t now = kern_now_ns(), foe = foe_of(me), ai = p->ai;
    const char *end = NULL;
    if (!(rd16(me + 0xb6) & 0x20) || !foe || rd32(me + 0x138) != p->foe) end = "the foe is gone or another";
    else if (p->state == 2 && art == p->held) end = "started";
    else if (p->state == 2 && now - p->held_ns > START_NS) end = "lost: sent again, never started", p->lost++;
    if (end) {
        if (trace)
            rt_log("positioning: pc %d art %d: %s (%.2f s in state %d; %d of the game's requests dropped) %.3f s", pc_of(me), p->held, end,
                   (double)(now - p->held_ns) / 1e9, p->state, p->dropped, secs());
        p->state = 0;
        drop(ai);
        return;
    }
    if (p->state == 2) {
        // on that side while it waits, and all the way in when the game walks them into its reach (its act is the art's already)
        if (now - p->held_ns < 2000000000ull || rd32(ai + ACT_NOW) == ACT_ART) want_side(ai, p->side | CLOSE);
        return;
    }
    const int there = well_in(foe, me, p->side), f = faces(foe, me), gone = far_off(p, me, foe);
    if (!there && !f && !gone && now - p->held_ns < WAIT_NS) {
        if (!art) want_side(ai, p->side);
        return;
    }
    if (art) return;   // another art plays out first
    if (trace)
        rt_log("positioning: pc %d sends art %d again after %.2f s: %s, from %.0f to %.0f degrees, %.1f m %.3f s", pc_of(me), p->held,
               (double)(now - p->held_ns) / 1e9, there ? "in place" : f ? "the foe turned to them" : gone ? "the foe went off" : "no way there in 5 s",
               (double)p->from, (double)degrees(foe, me), (double)distance(me, foe), secs());
    p->state = 2, p->held_ns = now;
    uint64_t keep[31];
    memcpy(keep, c->x, sizeof keep);
    rt_call(c, MAIN + QUEUE, 5, ai, (uint64_t)ACT_ART, (uint64_t)p->slot, p->a3, p->a4);
    memcpy(c->x, keep, sizeof keep);
}

// Entry hook on the squad scripts' IsEnd native main+0x3d7550: the first call of a fighter's battle step, x1 = its AI object.
void rt_squad_position_step(Cpu *c) {
    const uint64_t now = (uint64_t)mod_state_features_version() + 1;   // read first: a change in between is seen at the next step
    if (now != looked) looked = now, stop_all(), look();
    if (!active) return;
    const uint64_t ai = c->x[1], me = actor_of(rd32(ai + 8));
    if (squad_member(me) && (rd16(me + 0xb6) & 0x20) && !coop_players_elsewhere(me)) {
        Place *p = of(ai);
        if (on) note_near(p, me);
        if (p->state || trace) {
            const int art = art_running(me);
            if (trace && art && art != p->running) started(p, me, art);
            p->running = art;
            if (p->state) held(c, p, me, art);
        }
    }
    wake(ai);
}
