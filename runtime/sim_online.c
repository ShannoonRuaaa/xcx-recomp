// Simulated online. The game believes it is online and in a squad while nothing reaches
// a network. It sits at the game's own online manager (main+0x4dd000..0x4f8000), above Nintendo's online library,
// which stays asleep: patch set sim_online (XCX_SIM_ONLINE, recomp/patches-upd.txt) sends a few of the manager's
// functions to the host functions here. Each redirected function starts with
//     adrp x16, <patch page>; ldr x16, [x16, #slot]; br x16
// and the slot holds the synthetic guest address of the host function (hostfn_register), written at boot before the
// guest runs. The host function returns to the game function's caller (x30 is untouched by the br).
//
// State: "logged in" whenever the set is on (Connect to Server then builds the online HUD); "joined" once the player
// picks a squad (Quick Assignment's request, main+0x4de270), after which the manager's "connected" queries say yes.
// Leaving: back at the title, or a save loading from the menu (the world unloads); the game's own disconnect is still
// to find. While joined, the squad's members are BLADEs of sim_roster.c's pool, in the Player List (members_update), and squad tasks run
// (squad_local.c asks sim_online_joined).
//
// The switch: the Online mode row (xcx.ini online_mode, the F1 menu's Game tab; default Off). Off leaves the
// game's online code as shipped. Read at start only, like the game's text file our wording goes in (sim_text.c), so a
// run is wholly simulated or wholly as shipped, never half of each.
#include "cfg.h"
#include "host.h"
#include "platform/platform.h"
#include "test_hooks.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

enum { SIM_SLOTS = 0x400, SIM_NSLOTS = 32 };   // patch page +0x400..+0x4ff: host function addresses
_Static_assert(SIM_SLOTS + 8 * SIM_NSLOTS <= 0x1000, "the simulated online slots must fit on the patch page");

static int sim_set = -1, join_on_load, leave_after_s;
// The squad state: written by the game's online manager calls, the controller poll and a co-op add-on
// (online_ext_session), read by them and by the add-on's thread (online_session, online_ext_on), so read and
// written whole with relaxed atomics.
static int joined, connected_seen, ext_session;
static unsigned ext_generation; // counts the add-on's sessions: one more each time one begins
static uint64_t joined_at;
#define GET(v) __atomic_load_n(&(v), __ATOMIC_RELAXED)
#define SET(v, x) __atomic_store_n(&(v), (x), __ATOMIC_RELAXED)
static unsigned long calls[SIM_NSLOTS];

static uint64_t now_s(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (uint64_t)ts.tv_sec;
}

static void join(const char *how) {
    if (!GET(joined)) rt_log("sim online: joined a squad (%s)", how);
    SET(joined_at, now_s());
    __atomic_store_n(&joined, 1, __ATOMIC_RELEASE);   // a poll that sees joined (acquire) sees this join's time
}

static void leave(const char *why) {
    if (GET(joined)) rt_log("sim online: left the squad (%s)", why);
    SET(joined, 0), SET(connected_seen, 0);
}

// Player id spaces: our BLADEs are made-up private addresses 10.77.hi.lo (hi.lo: the pool index, see fill_record).
// 10.78.0.0/16 is kept for real players an external owner (co-op) adds, so the two never collide: an id of neither
// kind is the game's own.
enum { ID_NET = 10, ID_BLADES = 77 };

static void log_call(int slot, const char *what, Cpu *c) {
    if (calls[slot]++ < 3)
        rt_log("sim online: %s (x0 %#llx, from main+%#llx)", what, (unsigned long long)c->x[0],
               (unsigned long long)(c->x[30] - ldr_module(0)->base));
}

// main+0x4e3ae4 (online manager, logged in): network up, client library connected, game session ready. The site is
// the function's second instruction (main+0x4e3ae8), after its frame push (stp x29, x30, [sp, #-0x20]!), so the
// first instruction stays the game's: a checked entry hook there (one of the screen hooks) runs first and this
// answers when it doesn't. The push only stored x29 and x30, so popping it is sp + 0x20.
static void sim_logged_in(Cpu *c) {
    c->sp += 0x20;
    int ours = sim_owns(OPT_CONNECT);
    log_call(0, ours ? "logged in? yes" : "logged in? no (Connect to Server is not ours)", c);
    if (ours) SET(connected_seen, 1);
    c->x[0] = (uint64_t)ours;
}

// main+0x4dd310 (online state, connected) and main+0x4dd3b8 (connected and the logged-in user matches).
// In a squad is one answer for both sides (online_session): ours, or a co-op add-on's (Hybrid) through
// online_ext_session, so the game's screens see the add-on's squad as connected too.
//
// One caller always hears no: main+0x1197ac, which the game's per-frame update (through main+0x1196c8) runs on a
// global state object. When connected, it sets that object's online bits, and with them set the BLADE Barracks shows
// the room's defaults (no saved colors, every wall decal at once) and the Customization Center's camera stays on the
// console, so changes made there show nothing (jmars125/xcx-recomp#523). With this caller answered no, the barracks
// shows the player's own room and the console works as offline, in our squad or an add-on's; squad tasks, the squad
// screen and notices ask elsewhere. The answer table (session_answers.c) answers only during an add-on's session, so
// this caller is matched here.
enum { ROOM_STATE_CHECK_RET = 0x1197c8 };   // return address of the call in main+0x1197ac
static void sim_connected(Cpu *c) {
    int squad = online_session() != SESSION_NONE;
    int in = squad && c->x[30] - ldr_module(0)->base != ROOM_STATE_CHECK_RET;
    log_call(1, in ? "connected? yes" : squad ? "connected? no (the barracks room state)" : "connected? no (not in a squad yet)", c);
    c->x[0] = (uint64_t)in;
}
static void sim_user_ok(Cpu *c) {
    int in = online_session() != SESSION_NONE;
    log_call(2, in ? "logged-in user? yes" : "logged-in user? no (not in a squad yet)", c);
    c->x[0] = (uint64_t)in;
}

// main+0x4dd3f8 (online state): seconds until the squad session ends (its end time minus now; 0 without one). The
// per-frame online update (main+0x15ae60) posts the game's "squad will be disbanded" notices at an hour and at five
// minutes left. While in a squad, ours or a co-op add-on's (online_session): a week, so the squad stays (the squad's
// real lifetime is a decision still open).
static void sim_squad_seconds_left(Cpu *c) {
    int in = online_session() != SESSION_NONE;
    log_call(7, in ? "squad time left: a week" : "squad time left: none", c);
    c->x[0] = in ? 7ull * 24 * 3600 : 0;
}

// main+0x4de270 (online manager, x8 = the result's shared pointer): Quick Assignment's matchmaking request. No
// request object; the squad screen's next step only asks "connected?", which now says yes.
static void sim_quick_assignment(Cpu *c) {
    uint64_t out = c->x[8];
    memset((void *)(uintptr_t)out, 0, 16);
    if (!sim_owns(OPT_QUICK)) {   // no request: the next "connected?" says no
        log_call(3, "quick assignment request: not ours", c);
        return;
    }
    join("quick assignment");
    log_call(3, "quick assignment request", c);
}

// Sessions. A feature asks the online manager to open a named session once it is connected (online missions:
// main+0x1659dc -> 0x165a20 -> main+0x4ef090 (x0 the online state, x1 the name, x8 the result's shared pointer)) and
// keeps it (the feature's +0x38). A stand-in is a zeroed block with state +0x140 = 2 (live); its readers that only look
// at fields work on it as they are; the ones that reach into Nintendo's library are redirected here.
// One opens per Connect to Server in our runs (a feature keeps its session for the run), so 8 is room to spare. Past
// that the blocks are handed out again, oldest first, as they are (still live): a null session crashes its reader
// (main+0x165b20); the stand-ins carry no data of their own to mix up.
enum { SESS_SIZE = 0x400, SESS_MAX = 8 };
static _Alignas(16) uint8_t sessions[SESS_MAX][SESS_SIZE];
static int nsessions;

static void sim_open_session(Cpu *c) {
    uint64_t out = c->x[8];
    int i = nsessions++;
    uint8_t *b = sessions[i % SESS_MAX];
    if (i < SESS_MAX) {
        memset(b, 0, SESS_SIZE);
        uint32_t live = 2;
        memcpy(b + 0x140, &live, 4);
    } else if (i == SESS_MAX) {
        rt_log("sim online: more than %d sessions opened: handing out the stand-ins again", SESS_MAX);
    }
    uint64_t s = (uint64_t)(uintptr_t)b;
    uint64_t pair[2] = {s, 0};   // no control block: the shared pointer never frees it
    memcpy((void *)(uintptr_t)out, pair, 16);
    rt_log("sim online: open session %d (name %#llx, from main+%#llx): %#llx", nsessions, (unsigned long long)c->x[1],
           (unsigned long long)(c->x[30] - ldr_module(0)->base), (unsigned long long)s);
}

// main+0x4f69d4 (session ready to start its exchange?): no, the feature stays idle for now.
static void sim_session_ready(Cpu *c) {
    log_call(5, "session ready? no", c);
    c->x[0] = 0;
}

// A job that is done but failed. The screens keep a request's job and ask its +0x20 first as "finished?" (non-zero)
// and then as the status (1: joined), so it answers 2 (sim_job_failed); its other methods say 0 (main+0x15e25c,
// "return 0"). No control block, so nothing frees it.
static uint64_t failed_status_fn;
static void sim_job_failed(Cpu *c) { c->x[0] = 2; }
static uint64_t failed_job(void) {
    static uint64_t vtable[16], job[8];
    const RtLoaded *m = ldr_module(0);
    for (int k = 0; k < 16; k++) vtable[k] = m->base + 0x15e25cull;
    vtable[4] = failed_status_fn;
    job[0] = (uint64_t)(uintptr_t)vtable;
    return (uint64_t)(uintptr_t)job;
}

// main+0x4dfc7c (Play with Friends: ask to join a friend's squad; x0 the online manager, x1 the friend's parsed id;
// returns the request's number, +0xd90 + 1): online it sends the request, marks it waiting (+0xd88 = -1) and the reply
// (main+0x4dfe3c) fills in the request number (+0xd10), a result block (+0xd40, its first byte set) and a status
// (+0xd88: 0 joined, 5 timed out). The Squad Select screen (main+0x6af0c0) polls main+0x4dfdc4, which reads the
// status only for the request it asks about with a result block present, else answers 6. Nobody answers here: the
// reply is written as a timeout, as offline.
static void sim_join_friend(Cpu *c) {
    uint64_t mgr = c->x[0];
    log_call(10, "join a friend's squad: not ours", c);
    uint64_t *num = (uint64_t *)(uintptr_t)(mgr + 0xd90), rid = ++*num;
    c->x[0] = rid;
    memcpy((void *)(uintptr_t)(mgr + 0xd10), &rid, 8);   // the request this reply is for
    memset((void *)(uintptr_t)(mgr + 0xd40), 0, 0x40);   // its result block: present, empty
    *(uint8_t *)(uintptr_t)(mgr + 0xd40) = 1;
    *(int32_t *)(uintptr_t)(mgr + 0xd88) = 5;   // timed out
}

// main+0x4de770 (Create Private Squad, from the online HUD's squad screen: x0 the online manager, x8 the result's shared
// pointer; online a request through Nintendo's library, offline it reaches a session object that is not there): the
// game's offline answer, a request that fails.
static void sim_create_private(Cpu *c) {
    uint64_t out = c->x[8];
    memset((void *)(uintptr_t)out, 0, 16);
    *(uint64_t *)(uintptr_t)out = failed_job();
    log_call(12, "create private squad request: not ours", c);
}

// main+0x4de9b0 (Play in Private Squad: join the squad with this passcode; x0 the online manager, x1 the passcode, x8
// the result's shared pointer): the job fails ("could not join").
static void sim_join_passcode(Cpu *c) {
    uint64_t out = c->x[8];
    memset((void *)(uintptr_t)out, 0, 16);
    *(uint64_t *)(uintptr_t)out = failed_job();
    log_call(14, "join by passcode: not ours", c);
}

// main+0x4dd368 (the squad's passcode, x8 a text buffer; empty when the squad has none): none.
static void sim_squad_passcode(Cpu *c) {
    char *out = (char *)(uintptr_t)c->x[8];
    out[0] = 0;
    log_call(13, "squad passcode", c);
}

// main+0x4deba0 (Play with Friends, after a joined reply: join the friend's session with the reply's block; x8 the
// result's shared pointer): the screen keeps the reply as a job (its +0x4e8) and asks its status; it failed.
static void sim_join_session(Cpu *c) {
    uint64_t out = c->x[8];
    memset((void *)(uintptr_t)out, 0, 16);
    *(uint64_t *)(uintptr_t)out = failed_job();
    log_call(11, "join a friend's session: not ours", c);
}

// main+0x4f7210 (session per-frame update; reaches into Nintendo's library): nothing to do.
static void sim_session_update(Cpu *c) { log_call(6, "session update", c); }

// ---- Who serves each Online option: the routing table is runtime/online_route.c (shared with a co-op add-on, which
// registers there). At start it fills the table from the Online row's mode; the patch set runs while any option is
// ours, so Off and Co-op leave the game's code as shipped.
static void online_owners_init(void) { rt_patch_switch(sim_set, online_route_apply()); }

int sim_owns(int opt) { return sim_online_active() && online_owner(opt) == OWN_SIM; }

// Who holds the squad session: ours (joined through one of our options) or an external owner's, which says so
// through online_ext_session. Every "are we in a squad" question should go through here as owners mix. With both on
// (Hybrid) it reports ours, so an add-on asks online_ext_on whether its own session is on.
int online_session(void) { return GET(joined) ? SESSION_SIM : GET(ext_session) ? SESSION_EXT : SESSION_NONE; }
int online_ext_on(void) { return GET(ext_session); }
unsigned online_ext_generation(void) { return GET(ext_generation); }
void online_ext_session(int on) {
    // Counted before the flag goes up, so a reader that sees the session on sees its number.
    if (on && !GET(ext_session)) __atomic_add_fetch(&ext_generation, 1, __ATOMIC_RELAXED);
    int was = __atomic_exchange_n(&ext_session, !!on, __ATOMIC_RELAXED);
    if (was != !!on) rt_log("sim online: external session %s", on ? "began" : "ended");
    if (on && !was) session_answers_log();   // who answers the game's session test from now on
}

static const struct { int slot; const char *name; GuestFn fn; } fns[] = {
    {0, "sim online: logged in", sim_logged_in},
    {1, "sim online: connected", sim_connected},
    {2, "sim online: logged-in user", sim_user_ok},
    {3, "sim online: quick assignment", sim_quick_assignment},
    {4, "sim online: open session", sim_open_session},
    {5, "sim online: session ready", sim_session_ready},
    {6, "sim online: session update", sim_session_update},
    {7, "sim online: squad time left", sim_squad_seconds_left},
    {10, "sim online: join a friend", sim_join_friend},
    {11, "sim online: join a friend's session", sim_join_session},
    {12, "sim online: create private squad", sim_create_private},
    {13, "sim online: squad passcode", sim_squad_passcode},
    {14, "sim online: join by passcode", sim_join_passcode},
};

// After rt_patches_init, before hostfn_seal (boot.c).
void sim_online_init(void) {
    uint8_t *page = rt_patch_page();
    if (!page || (sim_set = rt_patch_set("sim_online")) < 0) {
        online_route_close();   // no online play to route on this game build
        return;
    }
    online_owners_init();   // the Online row's mode; switches the set to match (Off and Co-op: the game's code)
#ifndef XCX_NO_TEST_HOOKS
    join_on_load = test_key_set("XCX_SIM_JOINED");   // test key: in a squad as soon as the world loads
    const char *l = test_key("XCX_SIM_LEAVE_AFTER");   // test key: leave the squad this many seconds after joining
    leave_after_s = l && *l ? atoi(l) : 0;
#endif
    failed_status_fn = hostfn_register("sim online: failed job status", sim_job_failed);
    for (size_t i = 0; i < sizeof fns / sizeof *fns; i++) {
        uint64_t a = hostfn_register(fns[i].name, fns[i].fn);
        memcpy(page + SIM_SLOTS + 8 * fns[i].slot, &a, 8);
    }
}

int sim_online_joined(void) { return GET(joined); }
int sim_online_connected(void) { return GET(joined) || GET(connected_seen); }   // logged in by Connect to Server, or in a squad

// ---- squad members (the Player List): the online state S = *(*(*(*(main+0x1d558e0)) + 0x78) + 0xce0) (the Player
// List's own route, main+0x6b28b4..: main+0x4de54c reads +0xce0) holds them as a vector of 0x3d8-byte records at
// S+0x10d8 (begin), +0x10e0 (end), +0x10e8 (capacity end); the Player List (main+0x6b2830) builds its rows from it. A
// record's block at +0x50 has the layout the game uses for the player's own avatar when it registers it online
// (main+0x4e73a4): a version (13) at +0x00, ids at +0x04, a name at +0x18, and the avatar at +0x48 (made from the
// game data's avatar, +0xf8, by main+0x4e742c: name, look, class, gear), then +0x354 and +0x374. Without the avatar
// the row says "No avatar data registered".
// While in a squad the vector is ours (the squad's current members, refreshed every few seconds); on leaving the
// game's own (empty) one is put back.
#define ONLINE_G 0x1d558e0ull
enum { MREC = 0x3d8, MMAX = 32 };
static _Alignas(16) uint8_t members[MMAX][MREC];
static uint8_t member_new[MREC];   // a record built here first, copied over only when it changed
static uint64_t members_s, members_old[3];
static uint64_t members_at;

static uint64_t online_state(void) {
    const RtLoaded *m = ldr_module(0);
    uint64_t p = m ? *(const uint64_t *)(uintptr_t)(m->base + ONLINE_G) : 0;
    uint64_t g = p ? *(const uint64_t *)(uintptr_t)p : 0;
    uint64_t o = g ? *(const uint64_t *)(uintptr_t)(g + 0x78) : 0;
    return o ? *(const uint64_t *)(uintptr_t)(o + 0xce0) : 0;
}

// The squad member's avatar, as main+0x4e742c packs the player's own (dst = record block + 0x48): a copy of the
// player's with the squad member's name, then their own look and build over it (fill_record).
static int pack_avatar(uint8_t *d, const char *name) {
    const RtLoaded *m = ldr_module(0);
    uint64_t g = m ? *(const uint64_t *)(uintptr_t)(m->base + 0x1dc1408ull) : 0;
    if (!g) return 0;
    const uint8_t *s = (const uint8_t *)(uintptr_t)(g + 0xf8);
    float f;
    memset(d, 0, 0x30c);
    int n = snprintf((char *)d, 0x20, "%s", name);
    n = n > 0x1f ? 0x1f : n;
    memcpy(d + 0x20, &n, 4);
    memcpy(d + 0x24, s + 0x44, 6);       // three u16
    memcpy(d + 0x2a, s + 0x4a, 4);
    d[0x2e] = s[0x4e], d[0x2f] = s[0x50], d[0x30] = s[0x52], d[0x31] = s[0x54];
    memcpy(&f, s + 0x68, 4), d[0x32] = (uint8_t)(int)(f * 100.0f);
    d[0x33] = s[0x56];
    memcpy(d + 0x34, s + 0x58, 16);      // eight u16
    d[0x44] = s[0x57];
    for (int k = 0; k < 3; k++) memcpy(&f, s + 0x6c + 4 * k, 4), d[0x45 + k] = (uint8_t)(int)(f * 100.0f);
    d[0x48] = s[0x78], d[0x49] = s[0x79], d[0x4a] = s[0x7a];
    d[0x4b] = s[0x2f0];
    memcpy(d + 0x4c, s + 0x7c, 4);
    memcpy(d + 0x50, s + 0x80, 0x270);   // twelve gear slots of 0x34 bytes
    for (int k = 0; k < 12; k++) memset(d + 0x54 + 0x34 * k, 0, 4);
    memcpy(d + 0x2c0, s + 0x2f4, 0x1e);
    memcpy(d + 0x2e0, s + 0x314, 4);
    memcpy(d + 0x2e4, s + 0x318, 0x28);
    return 1;
}

// The Player List's division icon (record +0x374): the division's own icon (1..8, game data order), 0 for none.
static int div_icon(int d) {
    return d >= 0 && d < 8 ? d + 1 : 0;
}

// One squad member's record (0x3d8 bytes) for BLADE id of the pool.
static void fill_record(uint8_t *r, int id, const char *name, int div) {
    uint8_t *b = r + 0x50;
    memset(r, 0, MREC);
    uint32_t version = 13;
    // +0x04 is a tagged value (first byte: type in the low 3 bits, length above; main+0xbad78c reads it). The row
    // shows the avatar only when it differs from the game's own (main+0x491a74; offline that one is the empty
    // type, so ours can't be empty). 0x41 = an address and port (4 + 2 bytes): a made-up private one per BLADE
    // of the pool, so each is stable and different.
    memcpy(b, &version, 4);
    uint8_t tag[7] = {0x41, ID_NET, ID_BLADES, (uint8_t)(id >> 8), (uint8_t)id, 0x30, (uint8_t)(0x39 + (id & 0x3f))};
    memcpy(b + 4, tag, sizeof tag);
    snprintf((char *)b + 0x18, 0x30, "%s", name);
    pack_avatar(b + 0x48, name);
    uint64_t key;
    int hint;
    sim_roster_look_key(id, &key, &hint);
    sim_look_put(b + 0x48, key, hint);   // their own look (sim_looks.c), once the creator's lists are read
    uint64_t st = 0x100000057ull;   // the profile line main+0x4e73a4 starts with (a phrase and the star)
    memcpy(b + 0x354, &st, 8);
    b[0x374] = (uint8_t)div_icon(div);   // the row's division icon
    sim_build_put(b, key ^ 0xB1D5EEDull);   // level, class, gear, arts and profile line of their own (sim_build.c)
}

// The Player List's records, while the player is in our squad and the routing gives us the squad's records (an
// add-on that registered `members` fills them itself): otherwise the game's own list is put back.
// The game's empty list goes back only where ours still is: the online state we wrote to is still the manager's
// and its list still begins at our records (a list the game rebuilt meanwhile is left alone). Not traced: whether the
// game frees or rebuilds that state at the title or on Data > Load; leaving runs on the poll where the world unloads.
static void members_release(void) {
    if (members_s > 1 && online_state() == members_s) {
        uint64_t begin;
        memcpy(&begin, (void *)(uintptr_t)(members_s + 0x10d8), sizeof begin);
        if (begin == (uint64_t)(uintptr_t)members[0])
            memcpy((void *)(uintptr_t)(members_s + 0x10d8), members_old, sizeof members_old);
    }
    members_s = 0;
}

static void members_update(void) {
    if (!GET(joined) || !sim_owns(OPT_MEMBERS)) {
        members_release();
        return;
    }
    if (members_s == 1 || !rt_world_loaded() || now_s() < members_at) return;
    members_at = now_s() + 5;
    uint64_t S = online_state();
    if (!S) return;
    // Without the tables (not read yet, or they looked wrong: sim_looks_init and sim_build_init log it) a record
    // would be a copy of the player's own: the list stays the game's.
    if (!sim_looks_ready() || !sim_build_ready()) return;
    if (members_s > 1 && members_s != S) members_release();   // a new online state: the old one gets its list back
    if (members_s != S) {   // first time: it must be the game's empty member list
        uint64_t v[3];
        memcpy(v, (void *)(uintptr_t)(S + 0x10d8), sizeof v);
        if (v[0] || v[1] || v[2]) {
            rt_log("sim online: the member list isn't empty (%#llx %#llx %#llx); left alone", (unsigned long long)v[0],
                   (unsigned long long)v[1], (unsigned long long)v[2]);
            members_s = 1;
            return;
        }
        memcpy(members_old, v, sizeof v);
        members_s = S;
    }
    const char *names[MMAX];
    int divs[MMAX], ids[MMAX], n = sim_roster_squad(names, divs, ids, MMAX);
    // The Player List shows the vector last record first, so the squad goes in reversed: the members drawn first head
    // the list.
    // Each record is built aside and copied over only when it changed, so a row the Player List shows is rewritten
    // only when its BLADE or their level changes (the list is read on the game's threads while this runs).
    for (int i = 0; i < n; i++) {
        fill_record(member_new, ids[i], names[i], divs[i]);
        if (memcmp(members[n - 1 - i], member_new, MREC)) memcpy(members[n - 1 - i], member_new, MREC);
    }
    uint64_t v[3] = {(uint64_t)(uintptr_t)members[0], (uint64_t)(uintptr_t)members[0] + (uint64_t)n * MREC,
                     (uint64_t)(uintptr_t)members[0] + (uint64_t)MMAX * MREC};
    memcpy((void *)(uintptr_t)(S + 0x10d8), v, sizeof v);
    static int logged_n = -1, logged_first = -1;
    if (n != logged_n || (n && ids[0] != logged_first)) {   // who is in it, in the list's order: name, division, level
        char lv[1600];
        int o = 0;
        for (int i = 0; i < n && o < (int)sizeof lv - 48; i++)
            o += snprintf(lv + o, sizeof lv - (size_t)o, "%s%s/%d/%d", i ? ", " : "", names[i], divs[i] + 1,
                          sim_build_level(ids[i]));
        logged_n = n, logged_first = n ? ids[0] : -1;
        rt_log("sim online: Player List: %d squad members (name/division 1-8/level: %s)", n, n ? lv : "-");
    }
}

int sim_online_available(void) { return sim_set >= 0; }

int sim_online_active(void) { return sim_set >= 0 && rt_patch_enabled(sim_set); }

// The squad's part of sim_online_on_input: the Player List's records, leaving, and the test keys.
void sim_online_poll(void) {
    static int was_loaded;   // the controller-read thread only
    int loaded = rt_world_loaded();
    if (was_loaded && !loaded) party_slots_reset();   // back at the title: held party entries end with the world
    was_loaded = loaded;
    if (sim_set < 0) return;
    if (sim_online_active()) {
        if ((GET(joined) || GET(connected_seen)) && !loaded) leave("back at the title");
        if (!GET(joined) && loaded && join_on_load) join_on_load = 0, join("test key XCX_SIM_JOINED");
        if (__atomic_load_n(&joined, __ATOMIC_ACQUIRE) && leave_after_s > 0 &&
            now_s() >= GET(joined_at) + (uint64_t)leave_after_s)
            leave_after_s = 0, leave("test key XCX_SIM_LEAVE_AFTER");
    }
    members_update();   // after leaving, so the game's list goes back on the same poll
}

// Every controller read (ov_input.c npad_states, before it reads its arguments): the poll, then the game tables the
// squad's BLADEs are built from (once, the first time the world is loaded).
void sim_online_on_input(Cpu *c) {
    sim_online_poll();
    if (sim_online_active()) sim_looks_init(c), sim_build_init(c);
    squad_local_poll(c);   // squad_local.c: squad tasks
}
