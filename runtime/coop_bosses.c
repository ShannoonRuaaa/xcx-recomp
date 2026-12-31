// Bosses in a co-op room (coop_bosses.h, docs/sim-online/enemies.md "Bosses").
//
// A quest's boss is an enemy of a placement's spawner, like any other: a script asks for it by its pop id
// (RequestEnpop, main+0x3df610, which calls the spawner's request main+0x3835a4 and needs the spawner's flag bit 0) or
// a quest enables its spawner by a condition (its method main+0x383cd0 reads the game's own quest state). The spawner
// then places it through its spawning update (main+0x383e40) and counts it in its list; when the last enemy of a
// spawner a script asked for leaves that list, its removal method (main+0x382ba0) sets "extinct", which the script
// reads as the boss's end (CheckExtinctEnpop).
//
// In a room the owner's enemies are the shared ones (coop_enemies.c): a joined game's placements wait while the
// session is up. A boss's spawner of a joined game is let run once the owner's copy of the enemy it is about to place
// stands near it, and the spawn is answered with that copy, so the joined game's own spawner counts the shared boss and
// its own script follows it (the mod's played path: V195 to V287, with the owner leading the story). Until then the
// joined game asks the owner for the spawner of that bank and row; the owner asks its own spawner with the script's
// request (forced, as ForceRequestEnpop's worker), and its condition method answers "passes" for that spawner while
// the request stands, because the game serves a requested queue only for spawners whose condition passes (main+0x37eb98
// in the budget pass). The owner's enemy is a network one (coop_enemies.c), so its copy comes to the joined game.
//
// A copy leaves a joined game's spawner by the game's retirement (main+0x1ef7e0, at the session's end), which does not
// take it out of the spawner's list: the spawner keeps counting one enemy whose handle no longer resolves, and the
// script's CheckEnHpRatio (main+0x3df910) answers "at or below the ratio" for such a handle, so a story script moves on
// as if the boss were beaten (game run: the next scene and story step about 5 s after the owner left). Before a living
// copy is retired it therefore leaves the spawner by the spawner's own removal (main+0x382ba0), and the spawner is
// asked again at once with the script's own request, which clears the "extinct" that removal sets: the script keeps
// waiting, and after the session the spawner places its own boss. A spawner no script asked for (a quest's condition
// enabled it) is not asked again: its removal queues the enemy again itself (main+0x382e48..0x382ed8). A copy that died
// (its HP at 0) is left as the game has it.
#include "coop_bosses.h"

#include <stdatomic.h>

#include "coop_enemies.h"
#include "coop_guest.h"
#include "coop_wire.h"
#include "dispatch.h"

enum {
    // a spawner (the fields read here, main+0x383e40 and main+0x382ba0)
    SPAWNER_PLACE = 0x10, SPAWNER_ROW = 0x44, SPAWNER_BANK = 0x4c, SPAWNER_ENTRIES = 0x88, SPAWNER_ENTRY = 0x1c,
    SPAWNER_PICK = 0xe8, SPAWNER_QUEUE = 0x178, SPAWNER_QUEUED = 0x1cc, SPAWNER_HELD = 0x1e8, SPAWNER_MOST = 0x210,
    SPAWNER_LIVE = 0x214,
    SPAWNER_TIMERS = 0x228, SPAWNER_FLAGS = 0x2a8, SPAWNER_STATE = 0x2ac, SPAWNER_SIZE = 0x2b8,
    FLAG_REQUESTED = 1, FLAG_APPEARED = 1 << 3, FLAG_EXTINCT = 1 << 5, FLAG_IN_ORDER = 1 << 8,
    NODE_PICK = 0x10, HELD_HANDLE = 0x10,
    // the rows of the loaded banks (main+0x384aa0): two banks, each its rows and their count
    ROWS_READY = 0x100, ROWS_BANK0 = 0x10, ROWS_BANK1 = 0x88, ROWS_TABLE = 0x78, ROWS_COUNT = 0x80, ROW_BYTES = 0x98,
    ROW_LEVEL_LOW = 0x30, ROW_LEVEL_HIGH = 0x34,
    ACTOR_PLACE = 0x50, ACTOR_HANDLE = 0x130, ACTOR_BATTLE = 0x200, ACTOR_DATA = 0x28c, BATTLE_HP = 0x250,
    STORY = 0x7867a,            // the story number (what the scripts' getScenario reads) in the game's save data
    REQUEST_ARGUMENT = 0x64,    // what RequestEnpop passes the request (main+0x3df650)
};

typedef struct {
    CoopBossRequest r;
    uint64_t spawner;           // this game's spawner that waits
    uint32_t seen;              // the update of this session at which it last waited
} Wait;
typedef struct {
    uint32_t handle;            // a copy a spawner of this game holds
    uint64_t spawner;
    uint16_t bank, row;         // that spawner's, when it took the copy
} Bound;
typedef struct {
    uint64_t spawner;
    uint16_t bank, row;
    uint32_t stations;          // bit s: the game at station s asked for it
    int past;                   // the owner's story is past it: its spawner gets `flags` back once the boss is gone
    int alive;                  // its boss was there
    uint16_t flags;             // the spawner's asked for, appeared and extinct bits before the request
} Followed;

static atomic_int on;
static uint64_t thread;
static unsigned own_station, owner_station;
static unsigned lines;
// a joined game
static Wait waits[COOP_BOSS_REQUESTS];
static uint16_t serial;
static uint32_t frame;                  // updates of this session
static int crowded;                     // told once: more spawners wait than requests fit
static uint64_t updating;               // the spawner whose spawning update runs now,
static uint32_t updating_copy;          // the owner's copy its spawn is answered with,
static Bound *updating_bound;           // and where that copy is held then
static int updating_at_limit;           // that update is run by the hook at the enemy limit
static Bound bound[COOP_BOSS_BOUND];
// the owner
static CoopBossRequest asked[COOP_MAX_PEERS + 1][COOP_BOSS_REQUESTS];
static uint16_t handled[COOP_MAX_PEERS + 1][COOP_BOSS_REQUESTS];
static uint16_t said[COOP_MAX_PEERS + 1][COOP_BOSS_REQUESTS][2];    // the serial and the answer of the last line
static struct {
    uint16_t serial;
    uint16_t looks;                     // in a row that found the owner's own game to place a boss its story is past
} own_time[COOP_MAX_PEERS + 1][COOP_BOSS_REQUESTS];
static uint8_t due[COOP_MAX_PEERS + 1];     // its requests came again: those not done are looked at once more
static Followed followed[COOP_BOSS_FOLLOWED];
static int probing, asking;

void coop_bosses_begin(uint64_t of_thread, unsigned self, unsigned owner) {
    memset(waits, 0, sizeof waits), memset(asked, 0, sizeof asked), memset(handled, 0, sizeof handled);
    memset(followed, 0, sizeof followed), memset(bound, 0, sizeof bound), memset(said, 0, sizeof said);
    memset(due, 0, sizeof due), memset(own_time, 0, sizeof own_time);
    updating = 0, updating_copy = 0, updating_bound = NULL, updating_at_limit = 0, lines = 0, frame = 0, crowded = 0;
    thread = of_thread, own_station = self, owner_station = owner;
    atomic_store_explicit(&on, 1, memory_order_release);
}
void coop_bosses_end(void) {
    atomic_store_explicit(&on, 0, memory_order_release);
    memset(waits, 0, sizeof waits), memset(followed, 0, sizeof followed);
}
static int here(void) { return atomic_load_explicit(&on, memory_order_acquire) && thread == plat_thread_id(); }
static int owner(void) { return own_station == owner_station; }
static uint16_t u16(uint64_t base, unsigned offset) {
    uint16_t v = 0;
    coop_read(base + offset, &v, sizeof v);
    return v;
}

static uint16_t story(void) { return u16(coop_u64(COOP_MAIN(0x1dc1408), 0), STORY); }
// That row of a bank whose rows are loaded now, as the spawning update finds it (main+0x383ea8..0x383ef8); 0 for none.
static uint64_t row_of(uint32_t bank, uint32_t row) {
    uint64_t rows = coop_u64(COOP_MAIN(0x1d59838), 0);
    unsigned at;
    if (!coop_pointer(rows) || !coop_u64(rows, ROWS_READY)) return 0;
    if (coop_u32(rows, ROWS_BANK0) == bank) at = 0;
    else if (coop_u32(rows, ROWS_BANK1) == bank) at = 0xf * 8;
    else return 0;
    uint64_t table = coop_u64(rows, at + ROWS_TABLE);
    if (!coop_pointer(table) || (int32_t)row < 0 || row >= coop_u32(rows, at + ROWS_COUNT)) return 0;
    return table + (uint64_t)row * ROW_BYTES;
}
// ---- a joined game
// The spawner places no level of its own: its row's level range is empty (main+0x384b4c..0x384b78 then passes 0).
static int no_level(uint64_t spawner) {
    uint64_t r = row_of(coop_u32(spawner, SPAWNER_BANK), coop_u32(spawner, SPAWNER_ROW));
    return r && (!coop_u32(r, ROW_LEVEL_LOW) || !coop_u32(r, ROW_LEVEL_HIGH));
}
// The spawner's list of the enemies it placed holds that handle, compared as its removal compares
// (main+0x382bb8..0x382c14).
static int holds(uint64_t spawner, uint32_t handle) {
    uint64_t head = coop_u64(spawner, SPAWNER_HELD), node = head;
    if (!coop_pointer(head)) return 0;
    for (unsigned n = 0; n < COOP_BOSS_WALK; n++) {
        node = coop_u64(node, 0);
        if (!coop_pointer(node) || node == head) return 0;
        uint32_t h = coop_u32(node, HELD_HANDLE);
        if ((int32_t)handle < 0 ? h == handle : !((h ^ handle) & 0x8007ffff)) return 1;
    }
    return 0;
}
// The enemy the spawner places next, as its update picks the node (main+0x383f7c..0x383fe8, 0x384048..0x384054): the
// first one in order, or the first whose timer has run out; 0 for none.
static uint16_t next_enemy(uint64_t spawner) {
    uint64_t head = coop_u64(spawner, SPAWNER_QUEUE), node = head;
    if (!coop_pointer(head)) return 0;
    int in_order = (u16(spawner, SPAWNER_FLAGS) & FLAG_IN_ORDER) != 0;
    if (in_order && !coop_u32(spawner, SPAWNER_QUEUED)) return 0;
    for (unsigned n = 0; n < 256; n++) {
        node = coop_u64(node, 0);
        if (!coop_pointer(node) || node == head) return 0;
        int8_t pick[2] = {0, 0};
        int k = (int8_t)coop_u8(node, NODE_PICK);
        if (!coop_read(spawner + SPAWNER_PICK + 2 * k, pick, 2)) return 0;
        if (!in_order) {
            float timer = 1;
            uint64_t timers = coop_u64(spawner, SPAWNER_TIMERS + 0x28 * pick[0]);
            if (!coop_read(timers + 4 * pick[1], &timer, 4)) return 0;
            if (timer > 0) continue;
        }
        return u16(spawner + SPAWNER_ENTRIES + SPAWNER_ENTRY * pick[0], 0);
    }
    return 0;
}
static int is_bound(uint32_t handle) {
    for (unsigned i = 0; i < COOP_BOSS_BOUND; i++)
        if (bound[i].handle == handle && coop_actor(handle)) return 1;
    return 0;
}
int coop_bosses_bound(uint32_t handle) { return handle && is_bound(handle); }
// The nearest copy of the owner's enemy `data` within reach of `place` that no spawner of this game holds; 0 for none.
static uint64_t copy_near(uint16_t data, const float place[3]) {
    uint32_t handles[COOP_ENEMIES_COPIES];
    unsigned n = coop_enemies_copies(handles, COOP_ENEMIES_COPIES);
    uint64_t best = 0;
    float best_d = (float)COOP_BOSS_REACH * COOP_BOSS_REACH;
    for (unsigned i = 0; i < n; i++) {
        uint64_t actor = coop_actor(handles[i]);
        float p[3];
        if (!actor || u16(actor, ACTOR_DATA) != data || is_bound(handles[i]) ||
            (int32_t)coop_u32(coop_u64(actor, ACTOR_BATTLE), BATTLE_HP) <= 0 || !coop_read(actor + ACTOR_PLACE, p, 12))
            continue;
        float d = (p[0] - place[0]) * (p[0] - place[0]) + (p[1] - place[1]) * (p[1] - place[1]) +
                  (p[2] - place[2]) * (p[2] - place[2]);
        if (d <= best_d) best = actor, best_d = d;
    }
    return best;
}
static Wait *wait_of(uint64_t spawner) {
    for (unsigned i = 0; i < COOP_BOSS_REQUESTS; i++)
        if (waits[i].r.serial && waits[i].spawner == spawner) return &waits[i];
    return NULL;
}
// The spawner waits for the owner's enemy: a request is kept for it (a new one only when it waits for another enemy).
// Each place is a spawner's that waited within the last COOP_BOSS_STALE updates (coop_bosses_update drops the others),
// so with all of them taken this spawner stays held without a request until one is free: none is pushed out, which
// would change the serials, and with them the message, every frame.
static void wait_for(uint64_t spawner, uint16_t data, const float place[3]) {
    Wait *w = wait_of(spawner);
    if (w && w->r.data == data) {
        w->seen = frame;
        return;
    }
    for (unsigned i = 0; i < COOP_BOSS_REQUESTS && !w; i++)
        if (!waits[i].r.serial) w = &waits[i];
    if (!w) {
        if (!crowded) rt_log("coop: more than %u bosses of this game's wait for the owner's: one waits unasked",
                             COOP_BOSS_REQUESTS);
        crowded = 1;
        return;
    }
    serial = (uint16_t)(serial == UINT16_MAX ? 1 : serial + 1);
    uint16_t bank = (uint16_t)coop_u32(spawner, SPAWNER_BANK), row = (uint16_t)coop_u32(spawner, SPAWNER_ROW);
    w->r = (CoopBossRequest){serial, bank, row, data, {place[0], place[1], place[2]},
                             u16(spawner, SPAWNER_FLAGS) & FLAG_REQUESTED ? story() : 0};
    w->spawner = spawner, w->seen = frame;
    if (lines++ < 32)
        rt_log("coop: a boss of this game's (%u, bank %u row %u) waits for the owner's", data, w->r.bank, w->r.row);
}

// The update takes its node off the spawner's queue before it spawns (main+0x384024..0x384044), and a spawn that
// answers 0 loses that node. So what the spawn needs is settled here, before the update runs: the copy and the place
// it is held at.
int coop_bosses_placement(Cpu *c, uint64_t spawner) {
    (void)c;
    updating = 0, updating_copy = 0, updating_bound = NULL, updating_at_limit = 0;
    uint16_t flags = u16(spawner, SPAWNER_FLAGS);
    if (!coop_boss_spawner(flags & FLAG_REQUESTED, (coop_u8(spawner, SPAWNER_SIZE) & 0xfe) == 4, no_level(spawner)))
        return 0;
    // what the update returns at before it takes a node runs as it is: it places nothing
    if ((flags & FLAG_APPEARED) || (int32_t)coop_u32(spawner, SPAWNER_MOST) <= (int32_t)coop_u32(spawner, SPAWNER_LIVE))
        return 1;
    // No node is due as read here: the update would take none either (main+0x383fa4, main+0x383ff4). Held, so that an
    // update that takes one all the same (a read that failed) cannot place this game's own boss.
    uint16_t data = next_enemy(spawner);
    if (!data) return 0;
    float place[3];
    if (!coop_read(spawner + SPAWNER_PLACE, place, 12)) return 0;
    uint64_t copy = copy_near(data, place);
    if (!copy) {
        wait_for(spawner, data, place);
        return 0;
    }
    Bound *b = NULL;
    for (unsigned i = 0; i < COOP_BOSS_BOUND && !b; i++)
        if (!bound[i].handle || !coop_actor(bound[i].handle)) b = &bound[i];
    if (!b) {
        if (lines++ < 32) rt_log("coop: more than %u bosses of the owner's held here: one waits", COOP_BOSS_BOUND);
        return 0;
    }
    updating = spawner, updating_copy = coop_u32(copy, ACTOR_HANDLE), updating_bound = b;
    return 1;
}

int coop_bosses_taking(void) { return updating && updating_copy; }
void coop_bosses_at_limit(void) { updating_at_limit = 1; }

int coop_bosses_spawn(Cpu *c) {
    uint64_t spawner = updating, copy = updating_copy ? coop_actor(updating_copy) : 0;
    Bound *b = updating_bound;
    int at_limit = updating_at_limit;
    updating = 0, updating_copy = 0, updating_bound = NULL, updating_at_limit = 0;
    if (!spawner) return 0;
    // The copy chosen before the update ran. Nothing is placed when it went since then (within this update), or when
    // the update took the node of another enemy than the one read for it.
    if (!copy || u16(copy, ACTOR_DATA) != (uint16_t)c->x[3]) {
        c->x[0] = 0;
        return 1;
    }
    *b = (Bound){coop_u32(copy, ACTOR_HANDLE), spawner, (uint16_t)coop_u32(spawner, SPAWNER_BANK),
                 (uint16_t)coop_u32(spawner, SPAWNER_ROW)};
    Wait *w = wait_of(spawner);
    if (w) memset(w, 0, sizeof *w);
    if (lines++ < 32)
        rt_log("coop: a boss of this game's (%u, bank %u row %u) is the owner's", (unsigned)(uint16_t)c->x[3],
               coop_u32(spawner, SPAWNER_BANK), coop_u32(spawner, SPAWNER_ROW));
    // said here, once the copy is taken: an update the hook ran that placed nothing gives no line
    if (at_limit && lines++ < 32)
        rt_log("coop: a boss's spawner of this game ran at the enemy limit to take the owner's copy");
    c->x[0] = copy;
    return 1;
}

unsigned coop_bosses_requests(uint8_t out[COOP_BOSS_REQUESTS * COOP_BOSS_BYTES]) {
    unsigned any = 0;
    for (unsigned i = 0; i < COOP_BOSS_REQUESTS; i++) {
        coop_boss_encode(&waits[i].r, out + i * COOP_BOSS_BYTES);
        any |= waits[i].r.serial;
    }
    return any ? COOP_BOSS_REQUESTS * COOP_BOSS_BYTES : 0;
}

// A copy leaves a spawner of this game. One that is alive is not the boss's end: the spawner's removal runs, which
// takes it out of the list and the count (a spawner left counting it places nothing more, main+0x383efc..0x383f08).
// A spawner a script asked for is then asked again with the script's own request (which takes back the "extinct" the
// removal set), so it places its boss again; any other gets its enemy queued again by the removal itself.
// The spawner was noted when it took the copy, and this game may have walked away from it since: both calls write to
// it, so it must still be that spawner, of a bank whose rows are loaded, with the copy in its list.
void coop_bosses_leaving(Cpu *c, uint64_t actor) {
    if (!coop_pointer(actor) || thread != plat_thread_id()) return;
    uint32_t handle = coop_u32(actor, ACTOR_HANDLE);
    for (unsigned i = 0; i < COOP_BOSS_BOUND; i++) {
        if (!bound[i].handle || bound[i].handle != handle) continue;
        Bound b = bound[i];
        uint64_t spawner = b.spawner;
        memset(&bound[i], 0, sizeof bound[i]);
        if ((int32_t)coop_u32(coop_u64(actor, ACTOR_BATTLE), BATTLE_HP) <= 0) return;
        if (!coop_pointer(spawner) || !row_of(b.bank, b.row) || coop_u32(spawner, SPAWNER_BANK) != b.bank ||
            coop_u32(spawner, SPAWNER_ROW) != b.row || !holds(spawner, handle)) {
            if (lines++ < 32)
                rt_log("coop: the owner's boss leaves this game alive; its spawner (bank %u row %u) is not here now",
                       b.bank, b.row);
            return;
        }
        int requested = u16(spawner, SPAWNER_FLAGS) & FLAG_REQUESTED;
        coop_call(c, COOP_MAIN(0x382ba0), spawner, actor, 0, 0, 0);
        uint64_t asked_again = 0;
        if (requested) asked_again = coop_call(c, COOP_MAIN(0x3835a4), spawner, REQUEST_ARGUMENT, 1, 0, 0) & 1;
        if (lines++ < 32)
            rt_log("coop: the owner's boss leaves this game's spawner (bank %u row %u) alive: %s", b.bank, b.row,
                   !requested    ? "the spawner places its own at its own time"
                   : asked_again ? "the spawner is asked for it again"
                                 : "the spawner took no request");
        return;
    }
}

// ---- the owner
// Its spawner of that bank and row with pop entries, from the placement manager's two containers through their own
// "count" and "item" methods (the manager's passes main+0x36740c and main+0x37e730 read them so); 0 for none.
static uint64_t spawner_of(Cpu *c, unsigned bank, unsigned row) {
    uint64_t manager = coop_u64(coop_u64(coop_u64(COOP_MAIN(0x1d55668), 0), 0), 0x88);
    if (!coop_pointer(manager)) return 0;
    for (unsigned k = 0; k < 2; k++) {
        uint64_t container = coop_u64(manager, 8 + 8 * k), methods = coop_u64(container, 0);
        uint64_t count_of = coop_u64(methods, 0x20), item = coop_u64(methods, 0x40);
        if (!coop_pointer(container) || !rt_dispatch_lookup(count_of) || !rt_dispatch_lookup(item)) continue;
        uint32_t count = (uint32_t)coop_call(c, count_of, container, 0, 0, 0, 0);
        for (uint32_t i = 0; i < count && i < COOP_BOSS_WALK; i++) {
            uint64_t s = coop_call(c, item, container, i, 0, 0, 0);
            if (coop_pointer(s) && coop_u32(s, SPAWNER_BANK) == bank && coop_u32(s, SPAWNER_ROW) == row &&
                coop_u64(s, 0xe0))
                return s;
        }
    }
    return 0;
}
// A spawner asked for is done with. A boss the owner's story was past ends nothing in the owner's quest: its spawner
// has the bits back that the request cleared and its end set, which the owner's scripts read (CheckEnpop,
// CheckExtinctEnpop) and without which a later RequestEnpop does nothing (main+0x3835ec). Only once nothing of it lives,
// and only in a spawner that is still that one.
enum { FLAGS_KEPT = FLAG_REQUESTED | FLAG_APPEARED | FLAG_EXTINCT };
static void unfollow(Followed *f) {
    uint64_t spawner = f->spawner;
    if (f->past && row_of(f->bank, f->row) && coop_u32(spawner, SPAWNER_BANK) == f->bank &&
        coop_u32(spawner, SPAWNER_ROW) == f->row && !coop_u32(spawner, SPAWNER_LIVE)) {
        uint16_t flags = (uint16_t)((u16(spawner, SPAWNER_FLAGS) & ~FLAGS_KEPT) | f->flags);
        memcpy((void *)(uintptr_t)(spawner + SPAWNER_FLAGS), &flags, sizeof flags);
    }
    memset(f, 0, sizeof *f);
}
// The request for it still stands: the spawner is that one, not extinct, and asked for or with its enemy alive.
static int stands(const Followed *f) {
    uint16_t flags = u16(f->spawner, SPAWNER_FLAGS);
    return coop_u32(f->spawner, SPAWNER_BANK) == f->bank && coop_u32(f->spawner, SPAWNER_ROW) == f->row &&
           coop_boss_stands(flags & FLAG_REQUESTED, coop_u32(f->spawner, SPAWNER_LIVE), (flags & FLAG_EXTINCT) != 0);
}
// A boss the owner's story is past is over when its request stands no more, when it was there and is gone (its spawner
// may be asked for by nothing but its row, so its bits alone do not say so), or when its bank is not loaded now.
static int over(Followed *f) {
    uint32_t live = coop_u32(f->spawner, SPAWNER_LIVE);
    if (!stands(f) || !row_of(f->bank, f->row) || (f->alive && !live)) return 1;
    f->alive |= live != 0;
    return 0;
}
static void follow(uint64_t spawner, uint16_t bank, uint16_t row, unsigned s, int past, uint16_t flags) {
    Followed *f = &followed[0];
    for (unsigned i = 0; i < COOP_BOSS_FOLLOWED; i++) {
        if (followed[i].spawner == spawner) {
            followed[i].stations |= 1u << s;
            // asked for in the ordinary way before, and past now: from this request on its bits go back
            if (past && !followed[i].past) followed[i].past = 1, followed[i].alive = 0, followed[i].flags = flags & FLAGS_KEPT;
            return;
        }
        if (!followed[i].spawner) f = &followed[i];
    }
    *f = (Followed){spawner, bank, row, 1u << s, past, 0, flags & FLAGS_KEPT};
}
// One look at the request i of the game at station s; 1 when it is done with: the owner's spawner took the request.
// Every other answer can change (the spawner's bank loads, its enemy goes, its removal ends), so it is looked at again
// when the requests come again.
static int ask(Cpu *c, unsigned s, unsigned i) {
    const CoopBossRequest *r = &asked[s][i];
    uint64_t spawner = spawner_of(c, r->bank, r->row);
    int own = 0;
    if (spawner) {
        probing = 1;
        own = (coop_call(c, COOP_MAIN(0x383cd0), spawner, 0, 0, 0, 0) & 1) != 0;
        probing = 0;
    }
    uint16_t flags = spawner ? u16(spawner, SPAWNER_FLAGS) : 0;
    int verdict = coop_boss_verdict(spawner != 0, own, spawner ? coop_u32(spawner, SPAWNER_LIVE) : 0,
                                    spawner ? coop_u32(spawner, SPAWNER_QUEUED) : 0,
                                    spawner ? coop_u8(spawner, SPAWNER_STATE) : 0, flags & FLAG_REQUESTED);
    int past = coop_boss_past(r->story, story(), flags & (FLAG_REQUESTED | FLAG_EXTINCT));
    if (own_time[s][i].serial != r->serial || verdict != COOP_BOSS_OWN || !past) own_time[s][i].looks = 0;
    own_time[s][i].serial = r->serial;
    if (verdict == COOP_BOSS_OWN && past && own_time[s][i].looks < COOP_BOSS_PATIENCE) own_time[s][i].looks++;
    past = coop_boss_impatient(verdict, past, own_time[s][i].looks, spawner ? coop_u8(spawner, SPAWNER_STATE) : 0);
    if (past) verdict = COOP_BOSS_ASK;
    uint64_t done = 0;
    if (verdict == COOP_BOSS_ASK) {
        asking = 1;
        done = coop_call(c, COOP_MAIN(0x3835a4), spawner, REQUEST_ARGUMENT, 1, 0, 0) & 1;
        asking = 0;
        if (done) follow(spawner, r->bank, r->row, s, past, flags);
    }
    uint16_t answer = (uint16_t)(1 + verdict * 2 + (done != 0));
    int told = said[s][i][0] == r->serial && said[s][i][1] == answer;
    said[s][i][0] = r->serial, said[s][i][1] = answer;
    if (!told && lines++ < 32)
        rt_log("coop: station %u asks for the boss %u (bank %u row %u): %s", s, r->data, r->bank, r->row,
               verdict == COOP_BOSS_NONE  ? "no such spawner here"
               : verdict == COOP_BOSS_OWN   ? "this game places it at its own time"
               : verdict == COOP_BOSS_THERE ? "it is there or on its way"
               : verdict == COOP_BOSS_BUSY  ? "its enemies are being removed: asked again later"
               : done                       ? "its spawner is asked for it"
                                            : "its spawner took no request");
    return verdict == COOP_BOSS_ASK && done;
}

void coop_bosses_requested(unsigned s, const uint8_t *f, unsigned count) {
    if (s == 0 || s > COOP_MAX_PEERS) return;
    for (unsigned i = 0; i < COOP_BOSS_REQUESTS; i++) {
        CoopBossRequest r = {0};
        if (i < count && !coop_boss_decode(f + i * COOP_BOSS_BYTES, &r)) memset(&r, 0, sizeof r);
        asked[s][i] = r;
    }
    due[s] = 1;
}

void coop_bosses_left(unsigned s) {
    if (s == 0 || s > COOP_MAX_PEERS) return;
    memset(asked[s], 0, sizeof asked[s]), memset(handled[s], 0, sizeof handled[s]);
    memset(said[s], 0, sizeof said[s]), memset(own_time[s], 0, sizeof own_time[s]);
    due[s] = 0;
    for (unsigned i = 0; i < COOP_BOSS_FOLLOWED; i++) {
        followed[i].stations &= ~(1u << s);
        // one the owner's story is past is kept until its boss is gone: its spawner's bits go back then
        if (!followed[i].stations && !followed[i].past) memset(&followed[i], 0, sizeof followed[i]);
    }
}

void coop_bosses_update(Cpu *c) {
    if (!here()) return;
    frame++;
    if (!owner()) {
        // A spawner whose update no longer comes and waits (its bank unloaded, it is no boss's spawner now, its boss
        // is held) gives its place up.
        for (unsigned i = 0; i < COOP_BOSS_REQUESTS; i++)
            if (waits[i].r.serial && frame - waits[i].seen > COOP_BOSS_STALE) memset(&waits[i], 0, sizeof waits[i]);
        return;
    }
    for (unsigned i = 0; i < COOP_BOSS_FOLLOWED; i++)
        if (followed[i].past && over(&followed[i])) unfollow(&followed[i]);
    // A joined game sends its requests when they change and every second (coop_game.c): that is the pace at which
    // the ones not done are looked at again, since the look walks both containers with guest calls.
    for (unsigned s = 1; s <= COOP_MAX_PEERS; s++) {
        if (!due[s]) continue;
        due[s] = 0;
        for (unsigned i = 0; i < COOP_BOSS_REQUESTS; i++)
            if (asked[s][i].serial && asked[s][i].serial != handled[s][i] && ask(c, s, i))
                handled[s][i] = asked[s][i].serial;
    }
}

// The owner's own quest asks a spawner for its boss (a script's RequestEnpop or ForceRequestEnpop) while the one placed
// for another game is there: a side mission can have both games at the same step whatever their story numbers are. The
// boss is the owner's from then on, and its end counts in the owner's quest.
void rt_coop_boss_requested(Cpu *c) {
    if (asking || !here() || !owner()) return;
    for (unsigned i = 0; i < COOP_BOSS_FOLLOWED; i++) {
        if (!followed[i].spawner || followed[i].spawner != c->x[0]) continue;
        followed[i].past = 0;
        if (!followed[i].stations) memset(&followed[i], 0, sizeof followed[i]);
    }
}

// The condition method of a spawner the owner asked for another game answers "passes" while that request stands;
// every other spawner, and this one after, gets the game's own answer.
int rt_coop_boss_condition(Cpu *c) {
    if (probing || !here() || !owner()) return 0;
    uint64_t spawner = c->x[0];
    for (unsigned i = 0; i < COOP_BOSS_FOLLOWED; i++) {
        Followed *f = &followed[i];
        if (!f->spawner || f->spawner != spawner) continue;
        if (!stands(f)) {
            unfollow(f);
            return 0;
        }
        c->x[0] = 1;
        return 1;
    }
    return 0;
}
