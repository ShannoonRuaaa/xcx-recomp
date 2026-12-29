// Dev warp: moves the player once a save has loaded (XCX_DEV_WARP), so a test starts where it needs to be instead of
// walking there. Off without the variable or a request (below); a development aid, not a player feature, so it has no
// xcx.ini key and no menu entry. XCX DE 2.0.0 only (recomp/dev_warp.py adds the hook for that build alone).
//
//   XCX_DEV_WARP=<location>          a FLD_Location row: the game's own fast travel to its landing point. The row's
//                                    SkipTravel_id (FLD_SkipTravel) is read through the game's table reader
//                                    (main+0xc7554 by name, main+0x3ddfe4 a cell), then main+0x128bc0 (skip travel
//                                    id, 0) runs, the call the map's fast travel makes (main+0x562ba8) without its
//                                    check that the point is discovered. A row without a landing is refused.
//   XCX_DEV_WARP=<zone>:<x>,<y>,<z>  a world position. In the current zone and within NEAR units, the move the game's
//                                    own area warp makes for a near target (main+0x2e1aa0): main+0x132514 (position,
//                                    -1, rotation) queues the party's move and main+0x129b78 follows it. Otherwise a
//                                    map jump, which fades out and loads the zone: main+0x130258 (request, 0), the
//                                    entry changeWorld and the area warp use, with the request laid out as the fast
//                                    travel fills it (main+0x128bc0): position and Skell position at +0x0 and +0x10,
//                                    rotations at +0x20, the world at +0x2c (4 in zone 6000 and 5 in zone 7000, as the
//                                    fast travel picks them, else 0), -1 at +0x40 (no formation). A position only
//                                    reaches the zones of the current world; a separate interior needs <location>.
// xcx-db's tools/warp_for.py prints the line for a location, a placement or an FN site.
//
// Requests: other parts of the runtime ask for the same moves at any time (dev_warp_request, dev_warp_request_skip;
// the test plan's warp and jump lines, runtime/world_probe.c; co-op's travel with the room's owner, coop_world.c),
// made by the same frame hook. A position request may
// leave the zone out (0): the move within NEAR units is made from any zone, a farther one is a map jump with the world
// field 0 (measured to reach targets in Primordia, Noctilum, Oblivia and Sylvalum; the field itself is not traced), so
// give 6000 and 7000. The party faces rot degrees (the game's yaw: 0 is +z, 90 is +x), or as the leader faces now
// with NAN; the setting's own warps face 0. The caller reads the position back itself (dev_warp_player_pos) and
// dev_warp_last_move says which move was made. One move at a time: a request claims the one slot (go) with a
// compare-and-swap, so a second request, or one while the frame hook is making the last, is refused. Requests are
// refused while XCX_DEV_WARP is set: its warp after every load would undo a requested move.
//
// When: each time a save loads, once the player and the zone have been in place for READY_MS (a warp asked for while
// the zone still reads 0, during the load, was dropped by the game). A thread watches the flag store
// as runtime/dev_state.c does (a load moves it or rewrites LOAD_WORDS or more words at once; a warp does neither, so
// the warp does not repeat), then asks the hook on the game's frame update (main+0x1e287c) to warp: the game's
// functions run on the game thread. Afterwards the thread reads the player's position back until it settles and logs
// it with its distance from the target.
//
// The player: battle_actor_leader (battle_actors.c), the leader on foot or the Skell they pilot; the position is at
// +0x50 of the actor and the way it faces at +0x64, the yaw in radians (measured in game, not traced).
// The zone is +0xac of [[main+0x1d55148]] (getZone, main+0x3ed2d0).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "battle_actors.h"
#include "feats_tutorial.h"
#include "dev_warp.h"
#include "mod_events.h"
#include "host.h"
#include "platform/platform.h"
#include "test_hooks.h"
#include "mod_tutorials.h"

extern const char rt_game_name[];

#define MAIN 0x7000000000ull
#define F_FAST_TRAVEL (MAIN + 0x128bc0)   // (skip travel id, flag)
#define F_TABLE_NAMED (MAIN + 0xc7554)    // (table name): a BDAT table
#define F_CELL (MAIN + 0x3ddfe4)          // (table, column name, row id, type): a cell's value
#define F_INNER_POS (MAIN + 0x132514)     // (position, -1, rotation in degrees in s0): queues the party's move
#define F_INNER_DONE (MAIN + 0x129b78)    // queued after it by the area warp
#define F_MAP_JUMP (MAIN + 0x130258)      // (request, 0)
#define S_LOCATION (MAIN + 0x178f84e)     // "FLD_Location"
#define S_SKIP_TRAVEL (MAIN + 0x17de0c8)  // "SkipTravel_id"
#define CELL_U16 2
#define REQUEST_SIZE 0x48
#define ZONE_GOT 0x1d55148u
#define STORE_PTR 0x1F94DF8u     // [[[main + this] + 8]]: the flag store (runtime/dev_state.c)
#define STORE_SIZE 0x7800u
#define LOAD_WORDS 64
#define POLL_MS 50
#define READY_MS 3000            // the player in the field this long after a load before the warp
#define SETTLE_LOOKS 20          // looks without moving (1 s) before the position is read back
#define ARRIVE_MS 60000          // reading back gives up after this
#define ARRIVE_UNITS 30.0f       // a position warp has arrived this close (the party lands on the ground below it)
#define NEAR 250.0f              // the area warp's own limit for a move without a map jump
#define REQUEST_LIMIT 1e5f       // a requested position further out than this in any axis is refused

enum { MODE_NONE, MODE_LOCATION, MODE_POSITION, MODE_SKIP };

static int mode;
static uint32_t location, zone;
static float target[3];
static char setting[128];
static volatile int setting_on;  // XCX_DEV_WARP's thread runs: requests are refused
// go: GO_SETTING is ORed in by the thread; a request moves it 0 -> GO_CLAIM (written) -> GO_REQUEST (waiting) ->
// GO_BUSY (the frame hook makes it) -> 0. The frame hook ignores GO_CLAIM.
enum { GO_SETTING = 1, GO_CLAIM = 2, GO_REQUEST = 4, GO_BUSY = 8 };
static volatile int go;
static volatile int last_move;   // DEV_WARP_* of the last request's move, 0 until the frame hook made it
static volatile int held;        // dev_warp_hold: the dev grant's ride, scene or title card is under way
static struct { int mode, jump; uint32_t zone, skip; float target[3], rot; } req;   // a request's move (written under GO_CLAIM)

static int available(void) { return !strcmp(rt_game_name, "2.0.0"); }

static int rd(uint64_t a, void *out, uint64_t n) { return a && a < RT_ADDRESS_LIMIT && plat_mem_read(a, out, n); }

static uint64_t rd64(uint64_t a) {
    uint64_t v = 0;
    return rd(a, &v, 8) ? v : 0;
}

static int player_pos(float p[3]) {
    uint64_t a = battle_actor_leader();
    return a && rd(a + 0x50, p, 12) && isfinite(p[0]) && isfinite(p[1]) && isfinite(p[2]);
}

// The way the leader faces, degrees (0 is +z, 90 is +x).
static int facing(float *deg) {
    uint64_t a = battle_actor_leader();
    float yaw;
    if (!a || !rd(a + 0x64, &yaw, 4) || !isfinite(yaw)) return 0;
    *deg = yaw * 57.29578f;
    return 1;
}

static uint32_t current_zone(void) {
    uint32_t z = 0;
    uint64_t o = rd64(rd64(MAIN + ZONE_GOT));
    return o && rd(o + 0xac, &z, 4) ? z : 0;
}

static float dist(const float a[3], const float b[3]) {
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}

static int parse(const char *s) {
    char *end;
    unsigned long v = strtoul(s, &end, 10);
    if (end != s && !*end && v && v <= 0xFFFF) {
        mode = MODE_LOCATION, location = (uint32_t)v;
        return 1;
    }
    if (end == s || *end != ':') return 0;
    zone = (uint32_t)v;
    const char *p = end + 1;
    for (int i = 0; i < 3; i++) {
        target[i] = strtof(p, &end);
        if (end == p || !isfinite(target[i]) || *end != (i < 2 ? ',' : 0)) return 0;
        p = end + 1;
    }
    mode = MODE_POSITION;
    return 1;
}

// Guest memory for the request; process lifetime.
static uint64_t scratch(void) {
    static uint64_t b;
    if (!b) b = (uint64_t)(uintptr_t)mem_kernel_alloc(0x100, 16);
    return b;
}

static void warp_location(Cpu *c) {
    if (memcmp((const void *)(uintptr_t)S_LOCATION, "FLD_Location", 13) ||
        memcmp((const void *)(uintptr_t)S_SKIP_TRAVEL, "SkipTravel_id", 14)) {
        rt_log("dev_warp: the table names are not where 2.0.0 keeps them, nothing done");
        return;
    }
    uint64_t table = rt_call(c, F_TABLE_NAMED, 1, S_LOCATION);
    uint32_t skip = table ? (uint32_t)rt_call(c, F_CELL, 4, table, S_SKIP_TRAVEL, (uint64_t)location, (uint64_t)CELL_U16) & 0xFFFF : 0;
    if (!skip) {
        rt_log("dev_warp: location %u has no fast-travel landing; give its position as <zone>:<x>,<y>,<z>", location);
        return;
    }
    rt_call(c, F_FAST_TRAVEL, 2, (uint64_t)skip, 0ull);
    rt_log("dev_warp: location %u: fast travel to skip travel point %u", location, skip);
}

// Returns the move made: DEV_WARP_NEAR, DEV_WARP_MAP_JUMP, or 0 (none).
static int warp_position(Cpu *c, uint32_t z, const float to[3], int any_zone, float rot, int jump) {
    uint64_t b = scratch();
    if (!b) {
        rt_log("dev_warp: no guest memory for the request, nothing done");
        return 0;
    }
    float here[3];
    uint32_t now_zone = current_zone();
    int near = !jump && (any_zone || now_zone == z) && player_pos(here) && dist(here, to) < NEAR;
    memset((void *)(uintptr_t)b, 0, 0x100);
    if (near) {
        memcpy((void *)(uintptr_t)b, to, 12);
        uint32_t bits;
        memcpy(&bits, &rot, 4);
        c->v[0] = bits;   // the rotation in degrees
        rt_call(c, F_INNER_POS, 2, b, (uint64_t)0xFFFFFFFFu);
        rt_call(c, F_INNER_DONE, 0);
        rt_log("dev_warp: zone %u (%.1f, %.1f, %.1f): moved within the zone, %.0f units", z, to[0], to[1],
               to[2], dist(here, to));
        return DEV_WARP_NEAR;
    }
    memcpy((void *)(uintptr_t)b, to, 12);
    memcpy((void *)(uintptr_t)(b + 0x10), to, 12);
    memcpy((void *)(uintptr_t)(b + 0x20), &rot, 4);   // the party's and the Skell's rotation, degrees, written where
    memcpy((void *)(uintptr_t)(b + 0x24), &rot, 4);   // the fast travel writes them
    ST32(b + 0x2c, z == 6000 ? 4u : z == 7000 ? 5u : 0u);
    ST32(b + 0x40, 0xFFFFFFFFu);
    rt_call(c, F_MAP_JUMP, 2, b, 0ull);
    rt_log("dev_warp: zone %u (%.1f, %.1f, %.1f): map jump from zone %u", z, to[0], to[1], to[2], now_zone);
    return DEV_WARP_MAP_JUMP;
}

// Entry hook of the game's frame update. Everything the game's functions may change is put back for the update.
// The dev grant, the fight lab and the plan line face (dev_grant.c, fight_lab.c, test_avatar.c: test hooks) and the mods'
// actions (mod_events.c) run their calls from here too.
void rt_dev_warp_frame(Cpu *c) {
    frame_step_game_tick();
    if (TEST_HOOKS_ON()) dev_grant_frame(c);
    if (TEST_HOOKS_ON()) fight_lab_frame(c);     // the "lab" plan line's changes
    if (TEST_HOOKS_ON()) test_avatar_frame(c);   // the "face" and "hair" plan lines' calls
    mod_actions_frame(c);   // what mods asked for (mod_events.c): here, before the game's updates, is its safe point
    mod_tutorials_frame(c);   // the mods' tutorials open here
    feats_tutorial_frame();   // its page joins the game's tips once Feats is on
    int g = __atomic_load_n(&go, __ATOMIC_ACQUIRE), want = GO_REQUEST;
    if (!(g & GO_SETTING) &&
        !(g == GO_REQUEST && __atomic_compare_exchange_n(&go, &want, GO_BUSY, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)))
        return;
    uint64_t x[19], lr = c->x[30];
    __uint128_t v[32];
    memcpy(x, c->x, sizeof x);
    memcpy(v, c->v, sizeof v);
    if (g & GO_SETTING) {
        if (mode == MODE_LOCATION) warp_location(c);
        else warp_position(c, zone, target, 0, 0.0f, 0);
    } else if (req.mode == MODE_SKIP) {
        rt_call(c, F_FAST_TRAVEL, 2, (uint64_t)req.skip, 0ull);
        rt_log("dev_warp: fast travel to skip travel point %u (asked for)", req.skip);
        last_move = DEV_WARP_FAST_TRAVEL;
    } else {
        float rot = req.rot;
        if (isnan(rot) && !facing(&rot)) rot = 0.0f;   // as the leader faces now
        last_move = warp_position(c, req.zone, req.target, !req.zone, rot, req.jump);
    }
    memcpy(c->x, x, sizeof x);
    memcpy(c->v, v, sizeof v);
    c->x[30] = lr;
    if (g & GO_SETTING) __atomic_and_fetch(&go, ~GO_SETTING, __ATOMIC_RELEASE);
    else __atomic_store_n(&go, 0, __ATOMIC_RELEASE);
}

static uint64_t store_address(void) {
    uint64_t p = rd64(rd64(rd64(MAIN + STORE_PTR) + 8));
    return p && plat_mem_readable(p, STORE_SIZE) ? p : 0;
}

static void warp_thread(void *arg) {
    (void)arg;
    static uint32_t prev[STORE_SIZE / 4], cur[STORE_SIZE / 4];
    uint64_t last_store = 0, ready_since = 0, asked = 0;
    int have_prev = 0, armed = 0, still = 0, loads = 0;
    float from[3] = {0}, last[3] = {0};
    uint32_t from_zone = 0;
    for (;; plat_sleep_ms(POLL_MS)) {
        uint64_t now = plat_now_ms(), store = store_address();
        if (!store) {
            have_prev = 0, last_store = 0;
        } else if (plat_mem_read(store, cur, STORE_SIZE)) {
            int words = 0;
            if (have_prev && store == last_store)
                for (uint32_t k = 0; k < STORE_SIZE / 4; k++) words += prev[k] != cur[k];
            if (!have_prev || store != last_store || words >= LOAD_WORDS) {
                rt_log("dev_warp: load %d seen, waiting for the field", ++loads);
                armed = 1, ready_since = 0, asked = 0;
            }
            memcpy(prev, cur, sizeof prev);
            have_prev = 1, last_store = store;
        }
        float p[3];
        int present = player_pos(p);
        if (armed && !asked) {
            if (!present || !current_zone()) ready_since = 0;   // the zone reads 0 until the field is up
            else if (!ready_since) ready_since = now;
            else if (now - ready_since >= READY_MS) {
                memcpy(from, p, sizeof from);
                from_zone = current_zone();
                rt_log("dev_warp: %s: from zone %u (%.1f, %.1f, %.1f)", setting, from_zone, p[0], p[1], p[2]);
                asked = now, still = 0, armed = 0;
                __atomic_or_fetch(&go, GO_SETTING, __ATOMIC_RELEASE);
            }
            continue;
        }
        if (!asked || (__atomic_load_n(&go, __ATOMIC_ACQUIRE) & GO_SETTING)) continue;
        // The warp was made: read the position back once the player stands still where the warp puts them (a
        // position: within ARRIVE_UNITS of it; a location, whose landing the host does not know: away from the start).
        int moved = present && (mode == MODE_POSITION ? dist(p, target) < ARRIVE_UNITS
                                                       : dist(p, from) > 1.0f || current_zone() != from_zone);
        still = present && dist(p, last) < 0.05f ? still + 1 : 0;
        if (present) memcpy(last, p, sizeof last);
        int timeout = now - asked >= ARRIVE_MS;
        if ((moved && still >= SETTLE_LOOKS) || timeout) {
            uint32_t z = current_zone();
            if (!present) rt_log("dev_warp: no player after %u s", (unsigned)((now - asked) / 1000));
            else if (mode == MODE_POSITION)
                rt_log("dev_warp: %s at zone %u (%.1f, %.1f, %.1f), %.1f units from the target, %.1f s after the warp",
                       timeout ? "not there; gave up waiting," : "arrived", z, p[0], p[1], p[2], dist(p, target),
                       (now - asked) / 1000.0);
            else
                rt_log("dev_warp: %s at zone %u (%.1f, %.1f, %.1f), %.1f s after the warp", timeout ? "not moved; gave up waiting," : "arrived",
                       z, p[0], p[1], p[2], (now - asked) / 1000.0);
            asked = 0;
        }
    }
}

void dev_warp_start(void) {
    if (!plat_getenv("XCX_DEV_WARP", setting, sizeof setting) || !setting[0]) return;
    if (!available()) {
        rt_log("dev_warp: XCX_DEV_WARP needs the 2.0.0 game, ignored");
        return;
    }
    if (!parse(setting)) {
        rt_log("dev_warp: XCX_DEV_WARP=%s not understood (<location> or <zone>:<x>,<y>,<z>)", setting);
        return;
    }
    if (!plat_thread_spawn(warp_thread, NULL, "dev_warp", 128 << 10)) {
        rt_log("dev_warp: no thread, no warp");
        return;
    }
    setting_on = 1;
    if (mode == MODE_LOCATION) rt_log("dev_warp: location %u after each save load", location);
    else rt_log("dev_warp: zone %u (%.1f, %.1f, %.1f) after each save load", zone, target[0], target[1], target[2]);
}

// ---- requests (dev_warp.h)
static int request(int m, uint32_t z, uint32_t skip, const float p[3], float rot, int jump) {
    if (!available()) {   // another build has no frame hook: nothing would make the move
        rt_log("dev_warp: a warp needs the 2.0.0 game, refused");
        return 0;
    }
    if (setting_on) {
        rt_log("dev_warp: XCX_DEV_WARP is set and warps after every load, which would undo this move; refused");
        return 0;
    }
    int free_slot = 0;
    if (!__atomic_compare_exchange_n(&go, &free_slot, GO_CLAIM, 0, __ATOMIC_SEQ_CST, __ATOMIC_ACQUIRE)) {
        rt_log("dev_warp: another warp is waiting, refused");
        return 0;
    }
    // claim, then look at the hold; dev_warp_hold sets the hold, then looks at the claim: one of the two sees the other
    if (__atomic_load_n(&held, __ATOMIC_SEQ_CST)) {
        __atomic_store_n(&go, 0, __ATOMIC_RELEASE);
        rt_log("dev_warp: another move of the party (the dev grant's ride, scene or title card) is under way, refused");
        return 0;
    }
    req.mode = m, req.jump = jump, req.zone = z, req.skip = skip, req.rot = rot;
    if (p) memcpy(req.target, p, sizeof req.target);
    last_move = 0;
    __atomic_store_n(&go, GO_REQUEST, __ATOMIC_RELEASE);
    return 1;
}

static int request_position(uint32_t z, const float p[3], float rot, int jump) {
    for (int i = 0; i < 3; i++)
        if (!isfinite(p[i]) || fabsf(p[i]) > REQUEST_LIMIT) {
            rt_log("dev_warp: position (%g, %g, %g) out of range (finite, at most %g), refused", p[0], p[1], p[2],
                   (double)REQUEST_LIMIT);
            return 0;
        }
    if (isinf(rot)) return 0;
    if (!isnan(rot)) rot = remainderf(rot, 360.0f);
    return request(MODE_POSITION, z, 0, p, rot, jump);
}

int dev_warp_request(uint32_t z, const float p[3], float rot) { return request_position(z, p, rot, 0); }

int dev_warp_request_jump(uint32_t z, const float p[3], float rot) { return request_position(z, p, rot, 1); }

int dev_warp_request_skip(uint32_t skip) { return skip && skip <= 0xFFFF && request(MODE_SKIP, 0, skip, NULL, 0.0f, 0); }

static int move_waiting(void) { return (__atomic_load_n(&go, __ATOMIC_SEQ_CST) & (GO_CLAIM | GO_REQUEST | GO_BUSY)) != 0; }

int dev_warp_pending(void) { return move_waiting() || __atomic_load_n(&held, __ATOMIC_ACQUIRE); }

int dev_warp_hold(void) {
    if (setting_on) return -1;
    __atomic_store_n(&held, 1, __ATOMIC_SEQ_CST);
    if (!move_waiting()) return 1;
    __atomic_store_n(&held, 0, __ATOMIC_RELEASE);
    return 0;
}

void dev_warp_release(void) { __atomic_store_n(&held, 0, __ATOMIC_RELEASE); }

int dev_warp_held(void) { return __atomic_load_n(&held, __ATOMIC_ACQUIRE); }

int dev_warp_cancel(void) {
    int waiting = GO_REQUEST;
    return __atomic_compare_exchange_n(&go, &waiting, 0, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

int dev_warp_last_move(void) { return last_move; }

int dev_warp_available(void) { return available(); }

int dev_warp_player_pos(float p[3]) { return available() && player_pos(p); }

int dev_warp_player_facing(float *deg) { return available() && facing(deg); }

uint32_t dev_warp_zone(void) { return available() ? current_zone() : 0; }

// Entry hook of the script command that the barracks network console's event script runs first when the console opens
// (main+0x3f2cb0, recomp/dev_warp.py CONSOLE). A press that the game refuses with the red toast never runs it (the
// event script runs the HUD telop command instead), so the one line below tells an open console from a refusal where
// a picture was the only evidence. The command is a small state machine that the script calls again until it is done:
// its state is the 16-bit value at +0x66 of the command's object (x0), 0 on the first call, so one open logs once.
// Behind TEST_HOOKS_ON(), like the other test lines: a player's log never gets it. It reads two bytes and changes
// nothing; it carries no game text.
void rt_dev_console_command(Cpu *c) {
    if (!TEST_HOOKS_ON()) return;
    if (LD16(c->x[0] + 0x66) != 0) return;
    rt_log("screen: barracks console opened");
}
