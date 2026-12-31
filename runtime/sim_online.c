// Simulated online. The game believes it is online and in a squad while nothing reaches
// a network. It sits at the game's own online manager (main+0x4dd000..0x4f8000), above Nintendo's online library,
// which stays asleep: patch set sim_online (XCX_SIM_ONLINE, recomp/patches-upd.txt) sends a few of the manager's
// functions to the host functions here. Each redirected function starts with
//     adrp x16, <patch page>; ldr x16, [x16, #slot]; br x16
// and the slot holds the synthetic guest address of the host function (hostfn_register), written at boot before the
// guest runs. The host function returns to the game function's caller (x30 is untouched by the br).
//
// State: "logged in" whenever the set is on (Connect to Server then builds the online HUD); "joined" once the player
// picks a squad (Quick Assignment's request, main+0x4de270), after which the manager's "connected" queries about the
// squad say yes (rt_sim_connected).
// Leaving: back at the title, or a save loading from the menu (the world unloads); the game's own disconnect is still
// to find. While joined, the squad's members are BLADEs of sim_roster.c's pool, in the Player List (members_update), and squad tasks run
// (squad_local.c asks sim_online_joined).
//
// The switch: the Online mode row (xcx.ini online_mode, the F1 menu's Game tab; default Off). Off leaves the game's
// online code as shipped. A change applies in the run (sim_online_apply): at once from Off, at the title and
// at the load's online prompt (below), which sets the row too; in the world in any other mode at the title, so a squad
// is never half one mode; once a stand-in session was handed out, one that turns the set off at the next start
// (apply_blocked).
#include "cfg.h"
#include "coop_addon.h"
#include "host.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "test_hooks.h"
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

enum { SIM_SLOTS = 0x400, SIM_NSLOTS = 32 };   // patch page +0x400..+0x4ff: host function addresses
_Static_assert(SIM_SLOTS + 8 * SIM_NSLOTS <= 0x1000, "the simulated online slots must fit on the patch page");

static int sim_set = -1, join_on_load, leave_after_s;
static int handed_out;   // a stand-in session or job went to the game: the set stays on for the run (apply_blocked)
// A change of the row that waits (sim_online_apply; read by the F1 menu's thread for its note): 0 none, WAIT_TITLE
// until the title screen, WAIT_START until the next start.
enum { WAIT_TITLE = 1, WAIT_START = 2 };
static int waiting, waiting_to;   // waiting_to: the mode a waiting change wants (the poll's retry asks apply_blocked)
static int apply_mode(const char *why, int at_load);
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

// main+0x4dd3b8 (connected and the logged-in user matches): yes while in a squad (online_session), ours or a co-op
// add-on's (Hybrid) through online_ext_session, so the game's screens see the add-on's squad as connected too.
//
// main+0x4dd310 ("connected?") has an entry hook (recomp/session_test.py), rt_sim_connected below. The game asks it of
// two objects of its online manager (mgr = *(*(main+0x1e0cc48) + 0x78), the route of its own getter main+0x46014c):
// the squad (*(mgr+0xce0), getter main+0x4de54c: the squad screen, Quick Assignment, the Network Console, squad tasks,
// notices) and the co-op room (*(mgr+0xcf0), getter main+0x46014c through main+0x4de23c: the 4-player play session). A squad doesn't open a
// room (jmars125/xcx-recomp#707). While the set is on:
// - the squad hears yes while in a squad, ours or an add-on's (online_session);
// - an object that is neither, or a call before the manager exists, hears the same, and the log names it: every caller
//   found in the game asks one of the two (#707's census), so such an object is one nobody traced, and it keeps the
//   squad's answer rather than one nobody checked;
// - the room hears the game's own answer: with no room open (its session at +0x18 is null), no. While an add-on's
//   session is on or its room still closing (session_answers_on), or in Online mode Co-op, the room hears what the
//   squad hears instead. In a two-game run in Online mode Co-op (host and joiner, #707) only the two callers in
//   room_no_callers asked about the room; what its other callers (main+0x45ea58, main+0x167a78) need there is not
//   traced yet;
// - the callers in room_no_callers hear no, whatever object they ask about and whatever room is open, matched by their
//   return address. With a real room open the game's own answer to both is yes, on the host and on the joiner (the same
//   run), and a yes is what breaks the barracks and hides mission objects (the rows below say how).
// While the set is off (Online mode Off, or Co-op with an add-on that serves every option simulated online answers) the
// hook returns at once and the game's own code answers every caller.
//
// The manager is read afresh each call (its objects change on a return to the title and a load), with the same loads
// the game's getters make just before they call here. online_state() reaches the same manager through the Player
// List's route (main+0x1d558e0).
static const struct { uint32_t ret; const char *why; } room_no_callers[] = {
    // main+0x1197ac, which the game's per-frame update (through main+0x1196c8) runs on a global state object. When
    // connected, it sets that object's online bits, and with them set the BLADE Barracks shows the room's defaults (no
    // saved colors, every wall decal at once) and the Customization Center's camera stays on the console, so changes
    // made there show nothing (jmars125/xcx-recomp#523).
    {0x1197c8, "the barracks room state"},
    // The "Mode" condition of the game's condition sets (FLD_GameCondition type 12, FLD_ConditionList_Mode), checked in
    // main+0xc89f0. Its `mode` column asks for connected (1) or not connected (0), and every row the game's conditions
    // use asks for not connected. With yes, the mission objects behind such a condition vanish: the Skell wreckage of
    // the normal mission Data Miner, its pickup and smoke (jmars125/xcx-recomp#700), and effects and check points of
    // other normal missions.
    {0xc8e40, "a Mode condition"},
};
#define ONLINE_GLOBAL 0x1e0cc48ull          // the online manager's holder, as main+0x46014c reads it
enum { RECV_NULL, RECV_SQUAD, RECV_ROOM, RECV_OTHER, RECV_NO_MANAGER };
static const char *const recv_names[] = {"no object", "the squad", "the room", "another object", "no manager yet"};

static uint64_t online_manager(const RtLoaded *m) {
    uint64_t g = *(const uint64_t *)(uintptr_t)(m->base + ONLINE_GLOBAL);
    return g ? *(const uint64_t *)(uintptr_t)(g + 0x78) : 0;
}
static int receiver_kind(const RtLoaded *m, uint64_t x0) {
    if (!x0) return RECV_NULL;
    uint64_t mgr = online_manager(m);
    if (!mgr) return RECV_NO_MANAGER;
    if (x0 == *(const uint64_t *)(uintptr_t)(mgr + 0xce0)) return RECV_SQUAD;
    if (x0 == *(const uint64_t *)(uintptr_t)(mgr + 0xcf0)) return RECV_ROOM;
    return RECV_OTHER;
}

// Each object kind, caller and answer is logged once. A run sees a few dozen (about 50 callers reach the function,
// counting the callers of its two tail callers); past CONNECTED_SEEN the log says once that it notes no more.
enum { CONNECTED_SEEN = 256 };
static uint64_t connected_seen_keys[CONNECTED_SEEN];
static int connected_full_said;
static void connected_note(int kind, uint64_t ret, int answer, const char *why) {
    uint64_t key = (ret & 0xfffffffull) << 8 | (uint64_t)kind << 2 | (uint64_t)(answer + 1) | 1ull << 40;
    uint32_t h = ((uint32_t)(key ^ key >> 32) * 0x9e3779b1u) >> 24;   // the product's top bits: they mix the caller
    for (uint32_t i = 0; i < CONNECTED_SEEN; i++) {
        uint64_t *e = &connected_seen_keys[(h + i) & (CONNECTED_SEEN - 1)];
        uint64_t v = __atomic_load_n(e, __ATOMIC_RELAXED);
        if (v == key) return;
        if (v) continue;
        uint64_t zero = 0;
        if (__atomic_compare_exchange_n(e, &zero, key, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
            rt_log("sim online: connected? %s from main+%#llx: %s%s%s%s", recv_names[kind], (unsigned long long)ret,
                   answer < 0 ? "the game's answer" : answer ? "yes" : "no", why ? " (" : "", why ? why : "",
                   why ? ")" : "");
            return;
        }
        if (zero == key) return;
    }
    if (!__atomic_exchange_n(&connected_full_said, 1, __ATOMIC_RELAXED))
        rt_log("sim online: connected? %d answers logged, the log notes no more", CONNECTED_SEEN);
}

int rt_sim_connected(Cpu *c) {
    if (!sim_online_active()) return 0;   // Off, or the set is off: the game's code
    const RtLoaded *m = ldr_module(0);
    if (!m) return 0;
    uint64_t ret = c->x[30] - m->base;
    int squad = online_session() != SESSION_NONE;
    int kind = receiver_kind(m, c->x[0]);
    const char *why = NULL;
    for (size_t i = 0; i < sizeof room_no_callers / sizeof *room_no_callers; i++)
        if (ret == room_no_callers[i].ret) why = room_no_callers[i].why;
    int a;   // 1 yes, 0 no, -1 the game's answer
    if (why) a = 0;
    else if (kind == RECV_ROOM && !session_answers_on() && online_mode() != ONLINE_COOP) a = -1;
    else a = squad;
    connected_note(kind, ret, a, why);
    if (a < 0) return 0;
    c->x[0] = (uint64_t)a;
    return 1;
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
    SET(handed_out, 1);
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
    SET(handed_out, 1);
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
// registers there). At start and on each change of the Online mode it fills the table from the row's mode; the patch
// set runs while any option is ours: off in Online mode Off, and in Co-op only when the add-on serves every option
// simulated online answers (online_route.c, answered[]: Connect to Server, Quick Assignment, the Player List, squad
// tasks); and the squad screen's card hooks read again whether an add-on owns a card (native_ui_adapter.c).
static void online_owners_init(void) {
    rt_patch_switch(sim_set, online_route_apply());
    rt_native_ui_route_read();
}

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
    int was = __atomic_exchange_n(&ext_session, !!on, __ATOMIC_SEQ_CST);   // mod_room.h: seen before the add-on asks about mods
    if (was != !!on) rt_log("sim online: external session %s", on ? "began" : "ended");
    if (on && !was) session_answers_log();   // who answers the game's session test from now on
}

static void sim_prompt_answer(Cpu *c);   // the load's online prompt, below
static void sim_squad_card(Cpu *c);
static const struct { int slot; const char *name; GuestFn fn; } fns[] = {
    {0, "sim online: logged in", sim_logged_in},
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
    {23, "sim online: squad screen first card", sim_squad_card},
    {24, "sim online: load prompt answer", sim_prompt_answer},
};

// ---- The load's online prompt (patch set online_prompt, recomp/patches-upd.txt): the game asks at a save's load
// whether to play online or offline, and in this port its Online choice can't reach a server. Its box offers
// Simulated Online (Solo), Co-op (Play with Friends) and Play in Offline Mode instead, in every Online mode, and the
// choice sets the Online mode row (xcx.ini, as the F1 menu does) and applies it at once (apply_mode: the load comes
// before any squad; only the wait for the next start holds here too). The game's own steps go on: an online choice
// connects for the mode now set, Offline loads offline, and the game's Show / Hide box after it keeps its meaning.
// Co-op is grayed while no co-op add-on is present or a mod that runs is not for co-op (the message says why: sim_text.c). Hybrid is a fourth row only
// while the row already says Hybrid, so a Hybrid player who keeps the box stays in it; anyone else sets Hybrid in the
// F1 menu. Without our text (the text file couldn't be made) the set is off and the game's two choices stay.
// Patch page words in the place of slots 25 and 26 (no host function may use those slots: sim_online_init checks):
// Co-op's and Hybrid's disabled flag and whether Hybrid is offered, read by the box's build; and the latter as the
// build read it (written there by the patch), which the answer reads, so a settings change while the box is up
// doesn't shift its rows.
enum { PROMPT_NO_COOP = 0x4c8, PROMPT_HYBRID = 0x4cc, PROMPT_HYBRID_SHOWN = 0x4d0, PROMPT_SLOT_A = 25, PROMPT_SLOT_B = 26 };
static int prompt_set = -1;
int sim_online_prompt_on(void) { return prompt_set >= 0 && rt_patch_enabled(prompt_set); }
void sim_online_prompt_off(const char *why) {
    if (!sim_online_prompt_on()) return;
    rt_patch_switch(prompt_set, 0);
    sim_text_refresh();   // the prompt's rows, if already set in the game's copy, go back (the game's box shows them)
    rt_log("sim online: load prompt: the game's own (%s)", why);
}

// Co-op and Hybrid can't be picked in the box: no add-on, or a mod that runs is not for co-op.
static int coop_closed(void) { return !online_coop_available() || online_kept_out(ONLINE_COOP); }
static void prompt_page(void) {
    uint8_t *page = rt_patch_page();
    if (!page) return;
    uint32_t no_coop = (uint32_t)coop_closed(), hybrid = online_mode_setting() == ONLINE_HYBRID;
    memcpy(page + PROMPT_NO_COOP, &no_coop, 4);
    memcpy(page + PROMPT_HYBRID, &hybrid, 4);
}

// main+0x78b2dc (load scene, state 4, once the box has an answer): x20 = the choice, 1-based (Simulated, Co-op, then
// Hybrid when offered, then Offline). Returns 1 for an online choice and 2 for Offline, which the next site moves to x20
// for the game's test that follows. Not written to x20 here: the generated code keeps x19-x28 in locals across a call,
// as the ABI has the callee preserve them (recomp/regs.py), so a write to them is lost.
// The ONLINE_* mode of a choice (1 Simulated, 2 Co-op, 3 Hybrid, 4 Offline).
static int pick_mode(unsigned pick) {
    return pick == 1 ? ONLINE_SIMULATED : pick == 2 ? ONLINE_COOP : pick == 3 ? ONLINE_HYBRID : ONLINE_OFF;
}
// The load's own squad screen: an online choice at the prompt has the game open the squad screen before the field, and
// the next one built is that one (sim_squad_card). Any later one is opened in the field. The details screen's Start
// button says what it does from that (native_ui_adapter.c, details_start_label).
static int load_squad_due;
static _Atomic uint64_t load_squad;
uint64_t sim_online_load_squad(void) { return atomic_load_explicit(&load_squad, memory_order_relaxed); }
static void sim_prompt_answer(Cpu *c) {
    static const char *const modes[] = {NULL, "simulated", "coop", "hybrid", "off"};
    uint32_t hybrid = 0;
    memcpy(&hybrid, rt_patch_page() + PROMPT_HYBRID_SHOWN, 4);   // as the box was built
    unsigned pick = (unsigned)c->x[20];
    if (!hybrid && pick == 3) pick = 4;   // no Hybrid row: the third is Offline
    if ((pick == 2 || pick == 3) && coop_closed()) pick = 4;   // grayed, so not picked; never while closed
    if (pick >= 1 && pick <= 4) {
        if (cfg_from_env("XCX_ONLINE_MODE")) {
            rt_log("sim online: load prompt: %s picked, but the environment sets XCX_ONLINE_MODE: left as it is", modes[pick]);
        } else {
            // Without an add-on a Co-op or Hybrid row runs as Simulated already: picking Simulated keeps the player's row
            int keep = pick == 1 && !online_coop_available() && online_mode_setting() >= ONLINE_COOP;
            keep |= online_mode_setting() == pick_mode(pick);   // unchanged: xcx.ini isn't rewritten at each load
            if (!keep) cfg_set("XCX_ONLINE_MODE", modes[pick]), cfg_save();   // a few ms, behind the loading box
            int now = apply_mode("the load prompt", 1);
            rt_log("sim online: load prompt: %s picked%s%s", modes[pick], keep ? " (the row kept as it is)" : "",
                   now ? "" : GET(waiting) == WAIT_START ? " (applies at the next start)" : " (waits for the title)");
        }
    }
    load_squad_due = pick == 2 || pick == 3;   // Co-op or Hybrid with an add-on: the squad screen opens next
    c->x[0] = pick >= 1 && pick <= 4 ? (pick == 4 ? 2 : 1) : (uint32_t)c->x[20];
}

// main+0x716090 (the squad screen's constructor, x19 = the screen): the store of the card the cursor starts on, which
// the adapter picks (rt_native_ui_first_card: in Co-op the first card the add-on serves, else the first card, the
// game's 0). Changes no register.
static void sim_squad_card(Cpu *c) {
    uint32_t card = rt_native_ui_first_card();
    *(uint32_t *)(uintptr_t)(c->x[19] + 0x90) = card;   // the instruction the site replaced: str wzr, [x19, #0x90]
    atomic_store_explicit(&load_squad, load_squad_due ? c->x[19] : 0, memory_order_relaxed);   // a later screen may reuse the address
    load_squad_due = 0;
    if (card) rt_log("sim online: squad screen: the cursor starts on card %u (the add-on's)", card);
}

// After rt_patches_init, before hostfn_seal (boot.c).
void sim_online_init(void) {
    uint8_t *page = rt_patch_page();
    prompt_set = rt_patch_set("online_prompt");
    int card_set = rt_patch_set("coop_card");
    if (!page || (sim_set = rt_patch_set("sim_online")) < 0) {
        online_route_close();   // no online play to route on this game build
        if (prompt_set >= 0) rt_patch_switch(prompt_set, 0);
        if (card_set >= 0) rt_patch_switch(card_set, 0);   // its slot is filled below, which this build skips
        return;
    }
    online_owners_init();   // the Online row's mode; switches the set to match
    prompt_page();
    for (size_t i = 0; i < sizeof fns / sizeof *fns; i++) {
        if (fns[i].slot < 0 || fns[i].slot >= SIM_NSLOTS) rt_fatal("sim online: slot %d is off the page's slots", fns[i].slot);
        if (fns[i].slot == PROMPT_SLOT_A || fns[i].slot == PROMPT_SLOT_B) rt_fatal("sim online: slot %d is the prompt's data", fns[i].slot);
    }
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

// The Online mode as the row now says (Co-op and Hybrid run as Simulated without an add-on, as at start), against the
// mode this run applied.
static int wanted_mode(void) {
    int m = online_mode_setting();
    return (m == ONLINE_COOP || m == ONLINE_HYBRID) && !online_coop_available() ? ONLINE_SIMULATED : m;
}
int sim_online_pending(void) { return GET(waiting); }
// Why a change to mode `to` can't be taken now (0: it can). at_load: the load's online prompt, before this load
// connects.
static int apply_blocked(int to, int at_load) {
    // Off turns the sim_online set off, and so does Co-op when the add-on serves all of simulated online's options. Once
    // the game holds one of our stand-in sessions or jobs, the game's own code would then run on them (its session
    // update reaches into Nintendo's library): not until the next start.
    int set_off = !online_mode_uses_sim(to);
    if (set_off && GET(handed_out)) return WAIT_START;
    if (GET(joined) || GET(ext_session)) return WAIT_TITLE;
    if (at_load || online_mode() == ONLINE_OFF) return 0;
    // In the world, or in a load from the game's menu, the game holds itself logged in through the mode it runs in, squad or not (it
    // asks all the time, and an add-on may be connecting unseen): that mode stays until the title. The title asks too,
    // but nothing there hangs on the answer.
    return rt_world_loaded() || romfs_mods_menu_loading() ? WAIT_TITLE : 0;
}
// Takes a change of the Online mode row now: the owner table and the patch set again, our rows in the game's text.
// Returns 1 when the run now runs as the row says, 0 when the change waits (asked again at each poll). The poll's
// thread and the game's (the prompt) both call it: one at a time.
static int apply_mode(const char *why, int at_load) {
    if (sim_set < 0) return 1;
    static PlatMutex lock = PLAT_MUTEX_INIT;
    plat_mutex_lock(&lock);
    int was = online_mode(), to = wanted_mode(), wait = to == was ? 0 : apply_blocked(to, at_load);
    SET(waiting, wait), SET(waiting_to, to);
    if (to != was && !wait) {
        online_owners_init();   // logs the new owners
        SET(connected_seen, 0);   // answered in the mode just left
        sim_text_refresh();
        static const char *const names[] = {"off", "simulated", "coop", "hybrid"};
        rt_log("sim online: switched in the run (%s): online mode %s -> %s", why, names[was], names[online_mode()]);
    }
    plat_mutex_unlock(&lock);
    return !wait;
}
static int sim_online_apply(const char *why) { return apply_mode(why, 0); }

// The squad's part of sim_online_on_input: the Player List's records, leaving, and the test keys.
void sim_online_poll(void) {
    static int was_loaded;   // the controller-read thread only
    int loaded = rt_world_loaded();
    if (was_loaded && !loaded) {    // back at the title: held party entries end with the world, and a co-op room
        party_slots_reset();
        coop_addon_title();
    }
    was_loaded = loaded;
    if (sim_set < 0) return;
    static int seen_closed = -1;
    const int closed = coop_closed();
    if (closed != seen_closed) {   // a mod that is not for co-op started or ended: the prompt's Co-op row and its message
        if (seen_closed >= 0) prompt_page(), sim_text_refresh();
        seen_closed = closed;
    }
    static unsigned seen_version;
    unsigned v = cfg_version();
    if (v != seen_version) {   // a setting changed: the prompt's page words, then the Online mode row
        seen_version = v;
        prompt_page();
        sim_online_apply("a settings change");
    } else if (GET(waiting) == WAIT_TITLE && apply_blocked(GET(waiting_to), 0) != WAIT_TITLE) {   // what held it ended
        sim_online_apply("at the title");
    }
    sim_text_poll();
    static int prompt_checked;   // the prompt's rows are ours only when our text file was made: else the game's box
    if (!prompt_checked && sim_text_tried()) {
        prompt_checked = 1;
        if (!sim_text_prompt_ready()) sim_online_prompt_off("our text file or its prompt rows weren't made");
    }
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
