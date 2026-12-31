// The co-op provider and the game adapter (runtime/coop_game.c, coop_provider.c, coop_topic.c, coop_start.c,
// coop_players.c, coop_guest.c; docs/sim-online/provider.md and players.md) with the game and the add-on around them
// replaced by this file: the game's functions the adapter calls are small stand-ins that keep the game's objects the
// way the adapter reads them, and the other members of the room are status messages and packets this file hands in.
// So each case says what the game was told and what left for which station, with up to four players.
// tests/coop_game_test.py builds it. No game files.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#include "../runtime/coop_game.c"
#include "../runtime/dev_warp.h"
#include "../runtime/coop_provider.c"
#include "../runtime/dispatch.h"
#include "../runtime/avatar_beard.h"
#include "../runtime/player_model.h"

static int failures, checks;
#define CHECK(cond, ...)                                                                                              \
    do {                                                                                                              \
        checks++;                                                                                                     \
        if (!(cond)) {                                                                                                \
            failures++;                                                                                               \
            printf("FAIL line %d: ", __LINE__);                                                                       \
            printf(__VA_ARGS__);                                                                                      \
            printf("\n");                                                                                             \
        }                                                                                                             \
    } while (0)

// ---- the platform: one thread, and a clock this file moves
static uint64_t clock_ms = 1000, tick_per_read;     // tick_per_read: the clock also moves between two readings
uint64_t plat_now_ns(void) { return (clock_ms += tick_per_read) * 1000000u; }
static uint32_t thread_id = 7;
uint32_t plat_thread_id(void) { return thread_id; }
static int locked;
void plat_mutex_lock(PlatMutex *m) {
    (void)m;
    CHECK(!locked, "the adapter's lock was taken twice");
    locked = 1;
}
void plat_mutex_unlock(PlatMutex *m) { (void)m, locked = 0; }

static char logged[65536];
void rt_log(const char *fmt, ...) {
    size_t n = strlen(logged);
    if (n > sizeof logged - 600) n = 0;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(logged + n, 500, fmt, ap);
    va_end(ap);
    strcat(logged, "\n");
}
static int log_has(const char *text) { return strstr(logged, text) != NULL; }

// ---- guest memory: a block where the game's modules are, with room behind for what is allocated
enum { GUEST_BYTES = 0x7000000, ARENA = 0x6000000 };
static size_t arena_at = ARENA;
static int blocks;      // allocated and not freed
static int in_guest(uint64_t a, size_t n) {
    return a >= MOD_MAIN_BASE && a - MOD_MAIN_BASE <= GUEST_BYTES && n <= GUEST_BYTES - (a - MOD_MAIN_BASE);
}
int plat_mem_read(uint64_t a, void *out, size_t n) {
    if (!in_guest(a, n)) return 0;
    memcpy(out, (void *)(uintptr_t)a, n);
    return 1;
}
void *mem_kernel_alloc(uint64_t size, uint64_t align) {
    (void)align;
    size_t at = arena_at;
    arena_at += (size + 63) & ~63ull;
    if (arena_at > GUEST_BYTES) abort();
    blocks++;
    return (void *)(uintptr_t)(MOD_MAIN_BASE + at);
}
void mem_kernel_free(void *p, uint64_t size) {
    memset(p, 0xdd, size);
    blocks--;
}
static void put64(uint64_t a, uint64_t v) { memcpy((void *)(uintptr_t)a, &v, sizeof v); }
static void put32(uint64_t a, uint32_t v) { memcpy((void *)(uintptr_t)a, &v, sizeof v); }
static void put8(uint64_t a, uint8_t v) { *(uint8_t *)(uintptr_t)a = v; }
static uint8_t get8(uint64_t a) { return *(uint8_t *)(uintptr_t)a; }
static uint16_t get16(uint64_t a) { return *(uint16_t *)(uintptr_t)a; }
static void put16(uint64_t a, uint16_t v) { *(uint16_t *)(uintptr_t)a = v; }
static uint32_t get32(uint64_t a) {
    uint32_t v;
    memcpy(&v, (void *)(uintptr_t)a, sizeof v);
    return v;
}
static uint64_t get64(uint64_t a) {
    uint64_t v;
    memcpy(&v, (void *)(uintptr_t)a, sizeof v);
    return v;
}

// ---- host functions: called by the address they were registered at
static GuestFn fns[64];
static unsigned fn_count;
#define FN_BASE 0x70200000000ull
uint64_t hostfn_register(const char *name, GuestFn fn) {
    (void)name;
    fns[fn_count] = fn;
    return FN_BASE + 16 * fn_count++;
}

// ---- the loader: the modules are main, subsdk0 and sdk
static const RtLoaded sdk = {.name = "sdk", .base = 0x7005000000ull};
const RtLoaded *ldr_module(int i) { return i == 2 ? &sdk : NULL; }

// ---- the answer table: the rows are asked by hand
static int answer_rows, cross_found;
static int (*own_member)(Cpu *c, uint32_t site), (*travel)(Cpu *c, uint32_t site);
int session_answer_owner(const char *name) { return !strcmp(name, "test") ? 3 : -1; }
static int answers_held;
void session_answers_hold(int on) { answers_held = on; }
int session_answer_row(int owner, uint32_t check, uint32_t site, int answer, int (*when)(Cpu *c, uint32_t site),
                       unsigned flags, const char *why) {
    CHECK(owner == 3 && check == SESSION_TEST_CHECK && answer == SESSION_DOWN && !flags && why, "row %#x", site);
    answer_rows++;
    if (site == 0xc3da4) cross_found = !when;       // asked with nobody's entry in a register: always "no"
    if (when) *(site == 0xf0c14 ? &travel : &own_member) = when;
    return 1;
}

// ---- the add-on: what left for which station
enum { SENT_MAX = 4096 };
static struct {
    unsigned station, kind;
    size_t size;
    uint8_t bytes[64];
} sent[SENT_MAX];
static unsigned sent_count;
static const char *gave_up;
int coop_addon_send(unsigned station, unsigned kind, const void *bytes, size_t size) {
    CHECK(!locked, "a send with the adapter's lock held");
    if (sent_count == SENT_MAX) sent_count = 0;
    sent[sent_count].station = station;
    sent[sent_count].kind = kind;
    sent[sent_count].size = size;
    memcpy(sent[sent_count].bytes, bytes, size < 64 ? size : 64);
    sent_count++;
    return 1;
}
unsigned coop_addon_budget(unsigned station) { return 100 + station; }
static const ModMenuRow *menu_row;      // the main menu's row co-op registered (mod_menu.c)
void mod_menu_runtime_row(const ModMenuRow *row) { menu_row = row; }
static int toasts;
static char toast[64];
int mod_action_toast(const char *owner, const char *text) {
    (void)owner;
    toasts++;
    snprintf(toast, sizeof toast, "%s", text);
    return 1;
}
void coop_addon_give_up(const char *why) {
    gave_up = why;
    coop_game_room(0, 0);
}
static int sent_state(unsigned station, unsigned type) {    // the index of the last one and 1; 0: none
    for (unsigned i = sent_count; i-- > 0;)
        if (sent[i].station == station && sent[i].kind == COOP_WIRE_STATE && sent[i].bytes[0] == DOMAIN_SESSION &&
            sent[i].bytes[1] == type)
            return (int)i + 1;
    return 0;
}
static unsigned counted, counted_published;   // main+0x1f0a30's calls
static int32_t counted_by;
static int sent_world_type(unsigned station, unsigned type) {   // the index of the last one and 1; 0: none
    for (unsigned i = sent_count; i-- > 0;)
        if (sent[i].station == station && sent[i].kind == COOP_WIRE_STATE && sent[i].bytes[0] == DOMAIN_WORLD &&
            sent[i].bytes[1] == type)
            return (int)i + 1;
    return 0;
}
static unsigned sent_count_of(unsigned station, unsigned type) {
    unsigned n = 0;
    for (unsigned i = 0; i < sent_count; i++)
        n += sent[i].station == station && sent[i].kind == COOP_WIRE_STATE && sent[i].bytes[0] == DOMAIN_WORLD &&
             sent[i].bytes[1] == type;
    return n;
}
static uint32_t sent_sequence(int at) {
    uint32_t q;
    memcpy(&q, sent[at - 1].bytes + 4, 4);
    return q;
}
static unsigned sent_world(unsigned station) {    // how many of the owner's clock and weather left for that station
    unsigned n = 0;
    for (unsigned i = 0; i < sent_count; i++)
        n += sent[i].station == station && sent[i].kind == COOP_WIRE_STATE && sent[i].bytes[0] == DOMAIN_WORLD &&
             sent[i].bytes[1] == TYPE_WORLD && (sent[i].size == HEADER + 5 || sent[i].size == HEADER + 21);
    return n;
}

// ---- the head mod's styles (avatar_beard.c) and the models of the characters (player_model.c), which coop_facial.c asks about
static struct {
    int mod;                    // the head mod is on, with have[] styles of the list `styles`
    uint32_t style[2], have[2]; // style: what this game's player wears
    uint64_t styles;
    struct { uint64_t ctl; int entry, cockpit, dirty; } model[120];  // entry: the answer; dirty: its loop is to run again
    unsigned models, asked, redraws, idle, lose;  // lose: this many redraws are lost
} face;
int avatar_beard_installed(uint32_t n[2], uint64_t *styles) {
    n[0] = face.mod ? face.have[0] : 0, n[1] = face.mod ? face.have[1] : 0, *styles = face.mod ? face.styles : 0;
    return face.mod;
}
int avatar_beard_picked(uint32_t style[2], uint64_t *styles) {
    style[0] = face.mod ? face.style[0] : 0, style[1] = face.mod ? face.style[1] : 0, *styles = face.mod ? face.styles : 0;
    return face.mod && face.styles;
}
int avatar_beard_redraw(uint64_t ctl) {
    for (unsigned i = 0; i < face.models; i++)
        if (face.model[i].ctl == ctl) {
            face.redraws++;
            if (face.lose) face.lose--;
            else face.model[i].dirty = 1;
            return 1;
        }
    return 0;                   // freed
}
int player_model_party_entry(uint64_t ctl, int *cockpit) {
    face.asked++;
    *cockpit = 0;
    for (unsigned i = 0; i < face.models; i++)
        if (face.model[i].ctl == ctl) return *cockpit = face.model[i].cockpit, face.model[i].entry;
    return -1;
}

// ---- the held party entries
static unsigned held;
int party_slot_hold(unsigned mask) {
    held = mask;
    return 1;
}
unsigned party_slots_reserved(void) { return held; }

// ---- the game
#define GAME(offset) (MOD_MAIN_BASE + (offset))
enum {
    CTRL = 0x5800000, ROOT = 0x5810000, SCENE = 0x5811000, ENV = 0x5812000, APP = 0x5813000, TASKS = 0x5814000,
    SESSION = 0x5820000, MANAGER = 0x5821000, SUBSCRIBER = 0x5822000, ACTOR = 0x5824000, CHANGE = 0x5825000,
    NOTES = 0x5826000,
};
static struct {
    uint64_t listener;
    char told[4096];            // what the listener heard, one word each
    int starts, refuse, never_ready, hold_session;
    int values;                 // session values delivered, and the last one
    uint8_t value[3];
    CoopPair operation;         // the reference the session's task holds
    uint64_t backend;           // the control block of the one the session's adapter owns
} game;

static void tell(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    size_t n = strlen(game.told);
    vsnprintf(game.told + n, sizeof game.told - n, fmt, ap);
    va_end(ap);
}

// libc++'s two releases on a control block: ours has host functions in its table, the game's own has none here.
static void control_release(Cpu *c, uint64_t control, int weak) {
    int64_t n = (int64_t)get64(control + 8 + 8 * (unsigned)weak);
    CHECK(n >= 0, "a reference too many was released");
    put64(control + 8 + 8 * (unsigned)weak, (uint64_t)(n - 1));
    if (n) return;
    uint64_t table = get64(control), fn = table ? get64(table + (weak ? 0x20 : 0x10)) : 0;
    if (fn >= FN_BASE) {
        c->x[0] = control;
        fns[(fn - FN_BASE) / 16](c);
    }
    if (!weak) control_release(c, control, 1);
}

// The game's start, as distant as the hooks see it.
static void session_open(Cpu *c, uint64_t controller, uint64_t out, int host) {
    game.starts++;
    memset((void *)(uintptr_t)GAME(SESSION - 0x20), 0, 0x220);      // its control block is in front of it
    uint64_t task = GAME(TASKS + 0x400);
    memset((void *)(uintptr_t)task, 0, 0x200);
    put64(task, GAME(0x1ca14d8));
    put64(GAME(SESSION + 0x38), GAME(MANAGER));
    put64(GAME(MANAGER + 0x18), GAME(MANAGER + 0x100));
    put64(GAME(SESSION + 0x48), task);
    put64(controller + 0x18, GAME(SESSION));
    put64(controller + 0x20, GAME(SESSION - 0x20));
    if (host) {
        c->x[0] = controller + 8, c->x[30] = GAME(0x45cbbc);
        CHECK(rt_coop_start_config(c), "the service's configuration was not answered");
        c->x[30] = GAME(0x45cbc0);
        CHECK(!rt_coop_start_config(c), "another caller's configuration was answered");
    }
    if (!game.refuse) {
        c->x[0] = GAME(SESSION), c->x[8] = out;
        CHECK(!(host ? rt_coop_start_join(c) : rt_coop_start_host(c)), "the other start function was answered");
        CHECK(host ? rt_coop_start_host(c) : rt_coop_start_join(c), "the start was not answered");
        // the subscriber of the session's messages, and its subscription
        memset((void *)(uintptr_t)GAME(SUBSCRIBER - 0x20), 0, 0x1100);
        uint64_t context = get64(get64(GAME(SESSION + 0x108)) + 0x278);
        put64(GAME(SUBSCRIBER + 0xd0), get64(get64(context + 0x1f8) + 0x10));
        put32(GAME(SUBSCRIBER + 0x140), 1);
        put64(controller + 0x28, GAME(SUBSCRIBER));
        put64(controller + 0x30, GAME(SUBSCRIBER - 0x20));
        uint64_t given = GAME(SUBSCRIBER + 0x800);
        put64(given, GAME(0x1c5b418));
        put64(given + 0x40, GAME(0x1c5b6e8));
        c->x[0] = GAME(SUBSCRIBER + 0xd0), c->x[1] = given, c->x[2] = given + 0x40, c->x[8] = GAME(SUBSCRIBER + 0x148);
        CHECK(rt_coop_topic_subscribe(c), "the subscription was not answered");
        c->x[0] = GAME(SUBSCRIBER + 0xd0);
        CHECK(rt_coop_topic_allocator(c) && c->x[0] == GAME(0x1d81d78), "the topic's allocator");
        c->x[0] = GAME(SUBSCRIBER + 0x108);
        CHECK(!rt_coop_topic_allocator(c), "another topic was answered");
    }
    put64(controller + 0x92b0, (uint64_t)host);     // the host is in its own list
    put64(controller + 0x880, (uint64_t)host), put64(controller + 0x690, GAME(0x1c57308));
    put64(controller + 0x698, controller);
    put64(controller + 0xa90, (uint64_t)host), put64(controller + 0x8a0, GAME(0x1c57350));
    put64(controller + 0x8a8, controller);
}

// The controller lets go of the session, whose parts let go of ours.
static void session_close(Cpu *c, uint64_t controller) {
    if (!get64(controller + 0x18)) return;
    CHECK(answers_held, "the answers stopped before the game's session did");
    uint64_t x0 = c->x[0];      // the game's handler for the end: with the world there, and after a return to the title
    c->x[0] = GAME(SCENE);
    CHECK(!rt_coop_start_over(c), "the world was not told that the session is over");
    c->x[0] = 0;
    CHECK(rt_coop_start_over(c), "a world that is gone was told that the session is over");
    c->x[0] = x0;
    tell("close ");
    put64(controller + 0x18, 0), put64(controller + 0x20, 0);
    put8(GAME(TASKS + 0x409), 1);
    if (game.hold_session || !game.operation.control) return;
    control_release(c, game.operation.control, 0);
    game.operation.control = 0;
    control_release(c, get64(GAME(SESSION + 0x110)), 1);    // a weak reference; the adapter's is an owner's
    control_release(c, game.backend, 0);
    put64(GAME(SESSION - 0x18), get64(GAME(SESSION - 0x18)) - 1);
}

static unsigned station_in(uint64_t pair, uint8_t state) {
    uint64_t record = get64(pair);
    CHECK(get8(record + 8) == state, "a station's record has state %u", get8(record + 8));
    return (unsigned)get64(record);
}

// The party: four entries whose characters come and go some updates after they were asked for. A character is an actor
// with a row of its own in the game's table, and has two weapons, which go one update after it.
enum {
    PARTY_AT = 0x1df58d0, RECORDS_AT = 0x5830000, SAVE_AT = 0x5840000, ACTORS_AT = 0x5860000, ACTOR_BYTES = 0x400,
    OBJECTS_AT = 0x5900000, OBJECT_BYTES = 0x2000, INTERFACE_AT = 0x5858000, QUEUE_AT = 0x5859000, OWN_OBJECT = 0,
    COMPANION_OBJECT = 40,
};
static struct {
    unsigned rows;                  // of actors so distant; 16 is the first
    struct { uint32_t handle, weapon[2]; int in; } going[16];
    struct { unsigned entry; uint64_t object; int in; float place[3]; } coming[16];
    int built, returned, updates, unregistered, parts, own_made, told_looks, companions_made, told_companion;
    float yaw;
    uint32_t none;                  // a build was asked for with no place for it
    int presses, press_kind;        // Active Members' press handler: calls, and the chosen entry's kind it read
} party;

static uint32_t actor_new(uint64_t *actor) {
    unsigned row = 16 + party.rows++;
    uint32_t handle = row << 19 | (row + 100);
    uint64_t at = GAME(0x1dc1868) + row * 0x18ull, a = GAME(ACTORS_AT) + (row - 16) * (uint64_t)ACTOR_BYTES;
    CHECK(row < 16 + 0xa0000 / ACTOR_BYTES, "too many actors");
    memset((void *)(uintptr_t)a, 0, ACTOR_BYTES);
    put64(at + 0x10, a), put32(at + 0x20, handle & 0x7ffff), put32(a + 0x130, handle);
    if (actor) *actor = a;
    return handle;
}
static void actor_gone(uint32_t handle) {
    if (handle) put32(GAME(0x1dc1868) + (uint64_t)(handle >> 19) * 0x18 + 0x20, 0);
}
static uint64_t entry_at(unsigned e) { return GAME(PARTY_AT) + 0x14ull * e; }
static uint32_t in_entry(unsigned e) {
    uint32_t handle;
    memcpy(&handle, (void *)(uintptr_t)(entry_at(e) + 0xc), 4);
    return handle;
}
static uint64_t record_at(unsigned e) { return GAME(RECORDS_AT) + 0x28 + 0xb0ull * e; }
static uint64_t data_at(unsigned e) { return GAME(RECORDS_AT) + 0x510 + 0x748ull * e; }
static uint64_t list_at(unsigned e) { return GAME(SAVE_AT) + 0x1b5dc + 8ull * e; }
static uint64_t place(unsigned e, uint64_t object) {    // a character stands in the entry
    uint64_t a;
    uint32_t handle = actor_new(&a);
    put64(a, GAME(0x1c33200)), put8(a + 0xb4, 2), put8(a + 0x28e, (uint8_t)e), put32(a + 0xd0, 1u << 5);
    put64(a + 0x1f0, a + 0x300);
    put32(a + 0x180, actor_new(NULL)), put32(a + 0x184, actor_new(NULL));
    if (object) put64(a + 0x1c8, object), put64(a + 0x1d0, object - 0x20), put32(a + 0xd0, 1u << 6);
    put32(entry_at(e) + 0xc, handle), put8(entry_at(e) + 0x15, 1), put8(entry_at(e) + 0x16, 1);
    return a;
}
static void member_in(unsigned e) {                     // a story member stands in it, with its record and list entry
    place(e, 0);
    put8(record_at(e) + 0x12, 2), put8(data_at(e) + 0x78, 1), put8(data_at(e) + 0x100, (uint8_t)(40 + e));
    put64(list_at(e), 0x1000 + e);
}
static void go(uint32_t handle) {
    for (unsigned i = 0; i < 16; i++)
        if (!party.going[i].in) {
            uint64_t a = coop_actor(handle);
            party.going[i].handle = handle, party.going[i].in = 2;
            for (unsigned w = 0; w < 2; w++) party.going[i].weapon[w] = (uint32_t)get64(a + 0x180 + 4 * w);
            put32(a + 0xd0, (uint32_t)get64(a + 0xd0) | 1u << 16);
            return;
        }
}
static void come_to(unsigned e, uint64_t object, const void *where) {
    for (unsigned i = 0; i < 16; i++)
        if (!party.coming[i].in) {
            if (where) memcpy(party.coming[i].place, where, sizeof party.coming[i].place);
            party.coming[i].entry = e, party.coming[i].object = object, party.coming[i].in = 3;
            return;
        }
}
static void come(unsigned e, uint64_t object) { come_to(e, object, NULL); }
static void party_tick(void) {
    for (unsigned i = 0; i < 16; i++) {
        if (party.going[i].in && !--party.going[i].in)
            for (unsigned w = 0; w < 2; w++) actor_gone(party.going[i].weapon[w]);
        else if (party.going[i].in == 1) {
            for (unsigned e = 0; e < 4; e++)
                if (in_entry(e) == party.going[i].handle) put32(entry_at(e) + 0xc, 0);
            actor_gone(party.going[i].handle);
        }
        if (party.coming[i].in && !--party.coming[i].in) {
            unsigned e = party.coming[i].entry;
            if (!party.coming[i].object) {              // the game's command that places a member (main+0x123890)
                uint64_t command = GAME(NOTES + 0x400);
                for (unsigned k = 0; k < 3; k++) memcpy((void *)(uintptr_t)(command + 8 * k), &party.coming[i].place[k], 4);
                put8(command + 0x30, (uint8_t)e);
                Cpu run = {0};
                run.x[0] = command;
                if (rt_coop_member_place(&run)) continue;
            }
            CHECK(e >= 1 && e <= 3 && !in_entry(e), "a character was built into entry %u, where somebody stands", e);
            place(e, party.coming[i].object);
            if (party.coming[i].object) put8(record_at(e) + 0x12, 0x20), put8(data_at(e) + 0x78, 1);
        }
    }
}
// The game's own step for a station that left (main+0x44661c), with the generated call that looks the character up.
static void station_left(Cpu *c, unsigned station) {
    c->x[0] = station - 1;
    rt_coop_start_left(c);
    if (c->x[0] <= 3 && in_entry((unsigned)c->x[0])) go(in_entry((unsigned)c->x[0]));
}
static uint64_t object_at(unsigned station) { return GAME(OBJECTS_AT) + OBJECT_BYTES * (uint64_t)station + 0x20; }
static uint64_t object_new(unsigned station, int mine) {
    uint64_t o = object_at(station);
    memset((void *)(uintptr_t)(o - 0x20), 0, OBJECT_BYTES);
    put64(o, GAME(0x1c55b88)), put64(o + 8, o), put64(o + 0x10, o - 0x20), put64(o + 0x28, station);
    put8(o + 0x30, (uint8_t)mine);
    return o;
}
static int64_t owners(uint64_t object) { return (int64_t)get64(object - 0x18) + 1; }

// ---- Skells: their objects (type 5) stand at SKELL_OBJECT + the station, and their actors in an entry's +0x10; this
// game's companions' Skells' objects at COMPANION_SKELL + the entry, and another game's companions' at OTHER_COMPANION_SKELL +
// 4 x its station + the entry
enum {
    SKELL_OBJECT = 50, COMPANION_SKELL = 56, OTHER_COMPANION_SKELL = 60, SKELL_MODELS_AT = 0x5f90000,
    SKELL_MODEL_BYTES = 0x2000,
};
static unsigned skell_models;
static struct {
    int made, built, may_fly, loaded, states, received_quiet;
    uint8_t descriptor_fly;
    int companion_made, records;    // companions' Skell objects made; records given with the class's setter
    uint64_t record_from;           // the last one's source
    int pairs, boardings, wakes, switches, standings, posted;
    int stuck;                      // the entry's body function (main+0x111d68) changes nothing
    uint16_t animation, events[8];
    int looks;                          // records given to this game's Skell object by its setter
    uint8_t saved[0x420];               // the Skell's record in the save, as main+0x34a830 fills it
    int published;                  // event records given to the publisher (main+0x1f0700), and the last one
    uint32_t published_event;
    uint16_t published_animation;
    uint64_t published_payload;
} sk;
// An actor's parts, as the game's switch tests them (+0x1f8: no loader at +0x20, or its byte +0x20 set), with a
// component at +0x1e0 whose handler (+0xe0 of its table) is the one given.
static void parts_of(uint64_t a, uint64_t handler) {
    put64(a + 0x1f8, a + 0x340), put64(a + 0x340 + 0x20, a + 0x368), put8(a + 0x368 + 0x20, 1);
    put64(a + 0x1e0, a + 0x3a0), put64(a + 0x3a0, a + 0x3d0 - 0xe0), put64(a + 0x3d0, GAME(handler));
}
static uint64_t skell_object(unsigned station) { return object_at(SKELL_OBJECT + station); }
static uint64_t skell_in(unsigned e, uint64_t object) {    // a Skell stands in the entry
    uint64_t a;
    uint32_t handle = actor_new(&a);
    uint64_t model = GAME(SKELL_MODELS_AT) + SKELL_MODEL_BYTES * (uint64_t)(skell_models++ % 16);
    put64(a, GAME(0x1c33200)), put8(a + 0xb4, 4), put8(a + 0x28e, (uint8_t)e), put64(a + 0x1f0, model);
    put32(model + 0x21c, 199), put64(model + 0x1ab8, 1);
    parts_of(a, 0x196400);
    if (object) put64(a + 0x1c8, object), put64(a + 0x1d0, object - 0x20), put32(a + 0xd0, 1u << 6);
    put32(entry_at(e) + 0x10, handle);
    return a;
}
static uint64_t skell_at(unsigned e) { return coop_actor(get32(entry_at(e) + 0x10)); }
static uint64_t skell_arrives(unsigned station) {   // another game's player's Skell object, as the session makes it
    uint64_t o = object_new(SKELL_OBJECT + station, 0);
    put64(o, GAME(0x1c553c8)), put64(o + 0x28, station), put8(o + 0x64, 1);
    return o;
}
static int skell_call(Cpu *c, uint64_t fn, const uint64_t *a, uint64_t x8, uint64_t *result) {
    *result = 0;
    switch (fn) {
    case 0x446770: {
        unsigned entry = get32(a[1] + 8);
        CHECK(a[0] == GAME(INTERFACE_AT) && entry < 4 && get8(a[1] + 0x34) == 1, "the Skell's description");
        uint64_t o = object_new(entry ? COMPANION_SKELL + entry : SKELL_OBJECT, 1);
        put64(o, GAME(0x1c553c8)), put8(o + 0x619, get8(a[1] + 0x35)), put8(o + 0x64, 1), put8(o + 0x1d8, (uint8_t)entry);
        if (entry) sk.companion_made++;
        else sk.made++;
        sk.descriptor_fly = get8(a[1] + 0x35);
        put64(o - 0x10, 1);
        put64(x8, o), put64(x8 + 8, o - 0x20);
        return 1;
    }
    case 0x173ac4: *result = (uint64_t)sk.may_fly; return 1;
    case 0xd75c: memset((void *)(uintptr_t)a[0], 0xee, 0x404); return 1;
    case 0x34a830: memcpy((void *)(uintptr_t)a[0], sk.saved, 0x404); return 1;
    // the receiver's comparisons, 1 when equal: parts from +0x24, gear from +0x22c, colours from +0x364
    case 0x461ad0: *result = !memcmp((void *)(uintptr_t)a[0], (void *)(uintptr_t)a[1], 0x208); return 1;
    case 0x461bc0: *result = !memcmp((void *)(uintptr_t)a[0], (void *)(uintptr_t)a[1], 0x138); return 1;
    case 0x461cac: *result = !memcmp((void *)(uintptr_t)a[0], (void *)(uintptr_t)a[1], 0x90); return 1;
    case 0x4380b8: {        // the class's record setter: a new appearance revision, unless no record was given yet
        uint64_t o = a[0];
        int own = o == skell_object(0);     // this game's own Skell, or a companion's
        CHECK(get64(o) == GAME(0x1c553c8) && a[2] == (own ? (uint64_t)sk.may_fly : get8(o + 0x619)),
              "the setter's object and may-fly");
        // the fields from +0x24 are kept at +0x218 + the same offsets
        memcpy((void *)(uintptr_t)(o + 0x218 + 0x24), (void *)(uintptr_t)(a[1] + 0x24), 0x3d8);
        put32(o + 0x614, get32(a[1] + 0x3fc)), put8(o + 0x619, (uint8_t)a[2]);
        if (get8(o + 0x622)) put8(o + 0x622, 0);
        else put8(o + 0x618, (uint8_t)(get8(o + 0x618) + 1));
        if (own) sk.looks++;
        else sk.records++, sk.record_from = a[1];
        return 1;
    }
    case 0x1fb248: *result = (uint64_t)sk.loaded; return 1;
    case 0x438378: put8(a[0] + 0x1d8, (uint8_t)a[1]); return 1;
    case 0x447610:
        CHECK(a[1] == 5, "a Skell's state for type %u", (unsigned)a[1]);
        put16(get64(a[2]) + 0x64, (uint16_t)a[3]), sk.states++;
        return 1;
    case 0x1f81a0: *result = sk.animation; return 1;
    case 0x1f8168: *result = 0; return 1;
    case 0x1753ec: put8(entry_at((unsigned)a[0]) + 0x16, (uint8_t)a[1]); return 1;
    case 0x111d68: {        // the entry's body: the Skell (byte 0, ridden bit 3, pilot aboard) or the character
        unsigned e = (unsigned)a[0];
        uint64_t pilot = coop_actor(in_entry(e)), skell = skell_at(e);
        sk.pairs++;
        if (sk.stuck) return 1;
        if (!get8(entry_at(e) + 0x16)) {
            if (skell) put32(skell + 0xd0, get32(skell + 0xd0) | 8);
            if (pilot) put32(pilot + 0xd0, get32(pilot + 0xd0) & ~9u);
        } else {
            if (skell) put32(skell + 0xd0, get32(skell + 0xd0) & ~8u);
            if (pilot) put32(pilot + 0xd0, get32(pilot + 0xd0) | 9);
        }
        return 1;
    }
    case 0x1ab580: sk.boardings++; return 1;
    case 0x1f0700:
        CHECK(get64(a[0] + 0x1d0) && get32(a[1] + 0x10) == 0, "a record for the publisher");
        sk.published++, sk.published_event = get32(a[1]), sk.published_animation = get16(a[1] + 4);
        sk.published_payload = get64(a[1] + 8);
        return 1;
    case 0x196400:
        CHECK(get32(a[1]) == 0x3d, "a Skell's event %#x", get32(a[1]));
        sk.wakes++;
        return 1;
    case 0xf94f8: put32(a[0] + 0xd0, get32(a[0] + 0xd0) | 8), sk.standings++; return 1;
    case 0xfc040: put32(a[0] + 0xd0, a[1] ? get32(a[0] + 0xd0) | 8 : get32(a[0] + 0xd0) & ~8u), sk.switches++; return 1;
    case 0x1f07dc:
        if (sk.posted < 8) sk.events[sk.posted] = (uint16_t)get32(a[1]);
        sk.posted++;
        return 1;
    case 0x437af0: {        // a received object asks for its Skell while its state is not the one it posted
        uint64_t o = a[0];
        if (get8(o + 0x30)) return 1;
        if (!get8(GAME(INTERFACE_AT) + 0x21)) { sk.received_quiet++; return 1; }
        uint16_t flags = get16(o + 0x66);
        if (flags & 8) put16(o + 0x66, flags & ~8u), put32(o + 0x1bb0, 0);
        uint16_t state = get16(o + 0x64);
        if (state != get32(o + 0x1bb0)) {
            put32(o + 0x1bb0, state);
            if (state == 1) skell_in(get8(o + 0x1d8), o), sk.built++;
        }
        return 1;
    }
    default: return 0;
    }
}

// The game's calls about the party and the players' objects. 0: not one of them.
static int party_call(Cpu *c, uint64_t fn, const uint64_t *a, uint64_t x8, uint64_t *result) {
    *result = 0;
    switch (fn) {
    case 0x446720: {
        unsigned entry = (unsigned)get64(a[1] + 8) & 0xffffffffu;
        CHECK(entry < 4, "an object for party entry %u", entry);
        uint64_t o = object_new(entry ? COMPANION_OBJECT + entry : OWN_OBJECT, 1);
        put8(o + 0x1d8, (uint8_t)entry);
        if (entry) party.companions_made++;
        else party.own_made++;
        CHECK(a[0] == GAME(INTERFACE_AT) && get8(a[1] + 0x34) == 1, "the own player's description");
        CHECK(in_guest(x8, 16), "no place for the own player's object in x8");
        if (!in_guest(x8, 16)) return 1;
        put64(o - 0x10, 1);         // the weak reference that is given
        put64(x8, o), put64(x8 + 8, o - 0x20);
        return 1;
    }
    case 0x352374: put64(x8, 77); return 1;
    case 0x13e17f0:
        CHECK(a[0] == 0x70 && get64(a[1]) == 77, "the network part's memory");
        *result = GAME(NOTES + 0x600);
        return 1;
    case 0x1fe93c: put32(a[0] + 8, (uint32_t)get64(a[1])); return 1;
    case 0x1ed56c: put64(a[0] + 0x1d8, a[2]), party.parts++; return 1;
    case 0x1feadc: return 1;
    case 0x1ed5c4: {                // the part goes, and with it the character's reference to the object
        uint64_t control = get64(a[0] + 0x1d0);
        put64(a[0] + 0x1d8, 0), put64(a[0] + 0x1c8, 0), put64(a[0] + 0x1d0, 0), party.parts--;
        if (control) control_release(c, control, 1);
        return 1;
    }
    case 0xd5dc: memset((void *)(uintptr_t)a[0], 0, 0x348); return 1;
    case 0x34a700: memcpy((void *)(uintptr_t)a[0], (void *)(uintptr_t)GAME(SAVE_AT + 0xf8), 0x348); return 1;
    case 0x449710: {
        uint64_t o = get64(a[2]);
        CHECK(a[0] == GAME(INTERFACE_AT) && a[1] == 3 && get64(a[2] + 8) == o - 0x20, "looks for no object");
        if (get8(o + 0x56a)) put8(o + 0x56a, 0);        // the first data: no new version
        else put8(o + 0x560, (uint8_t)(get8(o + 0x560) + 1));
        if (o != object_at(OWN_OBJECT)) {
            unsigned entry = (unsigned)((o - object_at(COMPANION_OBJECT)) / OBJECT_BYTES);
            CHECK(entry >= 1 && entry <= 3 && a[3] == data_at(entry), "a companion's object was given other data");
            party.told_companion++;
            return 1;
        }
        CHECK(!memcmp((void *)(uintptr_t)a[3], (void *)(uintptr_t)GAME(SAVE_AT + 0xf8), 0x348), "other looks");
        party.told_looks++;
        return 1;
    }
    case 0x43e140: party.updates++; return 1;
    case 0x43e4c0: put8(a[0] + 0x1d8, (uint8_t)a[1]); return 1;
    case 0x43e380: party.unregistered++; return 1;
    case 0xbae8b0: control_release(c, a[0] - 0x20, 0); return 1;     // the session lets go of it
    case 0x1ef7e0: go((uint32_t)get64(a[0] + 0x130)); return 1;
    case 0x34c4f0:
        CHECK(!in_entry((unsigned)a[0]), "entry %u was cleared under its character", (unsigned)a[0]);
        put8(record_at((unsigned)a[0]) + 0x12, 0);
        memset((void *)(uintptr_t)data_at((unsigned)a[0]), 0, 0x748);
        return 1;
    case 0x34c380:
        put8(record_at((unsigned)a[0]) + 0x12, (uint8_t)a[1]);
        memcpy((void *)(uintptr_t)data_at((unsigned)a[0]), (void *)(uintptr_t)a[2], 0x348);
        return 1;
    case 0x34c4c0:
        memcpy((void *)(uintptr_t)(data_at((unsigned)a[0]) + 0x348), (void *)(uintptr_t)a[1], 0x400);
        return 1;
    case 0x346d84: put8(a[0] + 0x12, (uint8_t)a[1]); return 1;
    case 0x346dc0: put8(a[0] + 0x13, (uint8_t)a[1]); return 1;
    case 0x12be18: {
        uint32_t bits = (uint32_t)c->v[0];
        memcpy(&party.yaw, &bits, 4);
        party.returned++;
        come_to((unsigned)a[0], 0, (void *)(uintptr_t)a[1]);
        return 1;
    }
    case 0x445f80:
        CHECK(a[0] == GAME(INTERFACE_AT) && a[1] == 0x4a && a[2] == 3 && a[3] == 1, "the command that builds a player");
        party.built++;
        come(get8(c->x[4] + 0x1d8), c->x[4]);
        return 1;
    default: return 0;
    }
}

static int level_call(uint64_t fn, const uint64_t *a, uint64_t *result);
static int world_call(Cpu *c, uint64_t fn, const uint64_t *a, uint64_t *result);
static int lift_call(uint64_t fn, const uint64_t *a, uint64_t *result);
static int foe_call(Cpu *c, uint64_t fn, const uint64_t *a, uint64_t x8, uint64_t *result);
static unsigned publishes;
static uint64_t published_pool;
uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    uint64_t a[8] = {0}, x8 = c->x[8], controller = GAME(CTRL);
    va_list ap;
    va_start(ap, n);
    for (int i = 0; i < n && i < 8; i++) a[i] = va_arg(ap, uint64_t);
    va_end(ap);
    CHECK(!locked, "a call into the game with the adapter's lock held");
    if (fn >= FN_BASE) {
        memcpy(c->x, a, sizeof a);
        fns[(fn - FN_BASE) / 16](c);
        return c->x[0];
    }
    if (fn == sdk.base + 0x5b7970) {
        control_release(c, a[0], 0);
        return 0;
    }
    uint64_t result;
    if (foe_call(c, fn - MOD_MAIN_BASE, a, x8, &result)) return result;
    if (party_call(c, fn - MOD_MAIN_BASE, a, x8, &result)) return result;
    if (skell_call(c, fn - MOD_MAIN_BASE, a, x8, &result)) return result;
    if (world_call(c, fn - MOD_MAIN_BASE, a, &result)) return result;
    if (lift_call(fn - MOD_MAIN_BASE, a, &result)) return result;
    if (level_call(fn - MOD_MAIN_BASE, a, &result)) return result;
    switch (fn - MOD_MAIN_BASE) {
    case 0x89d2bc:          // Active Members' press handler: reads the chosen entry's kind
        party.presses++, party.press_kind = get8(a[0] + 0x60 + 8 * (uint64_t)(int16_t)get16(a[0] + 0x9c));
        return 0;
    case 0x17329c0: control_release(c, a[0], 1); return 0;
    case 0x1f0a30:          // an actor's battle counter changes (by w2), the change published with w3
        counted++, counted_by = (int32_t)(uint32_t)a[2], counted_published = (unsigned)a[3];
        put32(a[0] + 0x2c0, get32(a[0] + 0x2c0) + (uint32_t)a[2]);
        return 0;
    case 0x457900:          // the action pool's publisher
        publishes++, published_pool = a[0];
        return 0;
    case 0x1732d30:
        if ((int64_t)get64(a[0] + 8) < 0) return 0;
        put64(a[0] + 8, get64(a[0] + 8) + 1);
        return a[0];
    case 0x45cab0:
        CHECK(a[1] == 4, "%u players asked for", (unsigned)a[1]);
        session_open(c, a[0], x8, 1);
        return 0;
    case 0x45d180: session_open(c, a[0], x8, 0); return 0;
    case 0x4dd2ec: session_close(c, a[0]); return 0;
    case 0x3bcd08: return !game.never_ready;
    case 0x111000: {        // the game's allocator; what it gives is not ours to free
        uint64_t p = coop_address(mem_kernel_alloc(a[1], a[2]));
        blocks--;
        return p;
    }
    case 0xc072f0:          // the session's adapter listens to the backend, and owns it
        game.listener = a[0];
        game.backend = get64(a[2] + 8);
        put64(game.backend + 8, get64(game.backend + 8) + 1);
        c->x[0] = get64(a[2]), c->x[1] = a[0];
        fns[(get64(get64(c->x[0]) + 8 * 6) - FN_BASE) / 16](c);
        return 0;
    case 0x160900:          // the task takes the function object's reference over and leaves an empty one
        game.operation = (CoopPair){get64(a[1] + 8), get64(a[1] + 16)};
        put64(GAME(0x111100), GAME(0x111104));
        put64(a[1], GAME(0x111100));
        return 0;
    case 0xbf7a48: return (uint32_t)get64(a[0] + 0x210);
    case 0xc07b80:
        tell("ready ");
        put64(GAME(SESSION + 0x88), GAME(MANAGER + 0x200));
        put8(GAME(MANAGER + 0x231), 1);
        put64(GAME(SESSION + 0xa8), controller + 0x10d8);
        return 0;
    case 0xc07ac0:
        CHECK(a[0] == game.listener, "another listener");
        tell("+%u ", station_in(a[1], 2));
        put64(controller + 0x92b0, get64(controller + 0x92b0) + 1);
        return 0;
    case 0xc07b20:
        tell("-%u ", station_in(a[1], 3));
        put64(controller + 0x92b0, get64(controller + 0x92b0) - 1);
        station_left(c, station_in(a[1], 3));
        return 0;
    case 0xc078f0: tell("%u:%u ", station_in(a[1], 2), get8(a[2])); return a[3] - a[2];
    case 0xc07bd0: tell("closed "); return 0;
    // the session's messages
    case 0x4da1d0: put64(a[1], GAME(0x1c5b470)); return 0;
    case 0x4dc42c: put64(a[1], GAME(0x1c5b740)); return 0;
    case 0x1046a40: put64(a[0], get64(a[1])); return 0;
    case 0x1046bc0: put64(a[0], 0); return 0;
    case 0x101dd54: put64(a[0], a[1]), put64(a[0] + 8, 0); return 0;
    case 0x101ddc4: return 1;
    case 0x101ed18: put64(x8, a[0]); return 0;
    case 0x4da318: {
        uint64_t state = get64(get64(a[1] + 0x50) + 0x18);
        game.values++;
        game.value[0] = get8(state + 1), game.value[1] = get8(state + 2), game.value[2] = get8(state + 0x28);
        return 0;
    }
    case 0x4dc5d8: put32(GAME(SUBSCRIBER + 0x140), 2); return 0;
    case 0xca4f14: return get8(a[0] + (a[1] == GAME(0x17cfc8a) ? 0 : a[1] == GAME(0x1781948) ? 1 : 2));
    default: return 0;
    }
}

// ---- the clock and the weather (coop_world.c): the clock's guard and object, the weather manager and its state
enum { WORLD_AT = 0x5f00000 };
static struct {
    int clock_sets, weather_sets, refuse;
} sky;
static void sky_is(unsigned minute, unsigned type) {
    put64(GAME(0x1d56040), GAME(WORLD_AT)), put8(GAME(WORLD_AT), 1);
    put64(GAME(0x1d56048), GAME(WORLD_AT + 0x100));
    float clock = minute * 30.0f;
    memcpy((void *)(uintptr_t)GAME(WORLD_AT + 0x130), &clock, 4);
    put64(GAME(0x1df5970), GAME(WORLD_AT + 0x200)), put64(GAME(WORLD_AT + 0x218), GAME(WORLD_AT + 0x300));
    put32(GAME(WORLD_AT + 0x30c), type);
}
static unsigned sky_minute(void) {
    float clock;
    memcpy(&clock, (void *)(uintptr_t)GAME(WORLD_AT + 0x130), 4);
    return (unsigned)(clock / 30.0f);
}
static unsigned sky_weather(void) {
    uint32_t type;
    memcpy(&type, (void *)(uintptr_t)GAME(WORLD_AT + 0x30c), 4);
    return type;
}
static int world_call(Cpu *c, uint64_t fn, const uint64_t *a, uint64_t *result) {
    *result = 0;
    if (fn == 0xed8b0) {        // the set-time routine (hour, minute, send on)
        CHECK(a[0] < 24 && a[1] < 60 && !a[2], "set-time with %llu:%llu flag %llu", (unsigned long long)a[0],
              (unsigned long long)a[1], (unsigned long long)a[2]);
        sky.clock_sets++;
        if (!sky.refuse) {
            float clock = (a[0] * 60 + a[1]) * 30.0f;
            memcpy((void *)(uintptr_t)GAME(WORLD_AT + 0x130), &clock, 4);
        }
        return 1;
    }
    if (fn == 0xe4110) {        // the weather's own apply (manager, area, row, type, duration)
        CHECK(a[0] == GAME(WORLD_AT + 0x200) && !a[1] && !a[2] && !c->x[4], "the weather applied with %llx %llu %llu, "
              "duration %llu", (unsigned long long)a[0], (unsigned long long)a[1], (unsigned long long)a[2],
              (unsigned long long)c->x[4]);
        sky.weather_sets++;
        if (!sky.refuse) put32(GAME(WORLD_AT + 0x30c), (uint32_t)a[3]);
        return 1;
    }
    return 0;
}

// ---- enemies (coop_enemies.c): their bodies and battle blocks, their objects, the list of remote enemies
enum { FOES_AT = 0x5f10000, FOE_OBJECTS = 16, FOE_OBJECT_BYTES = 0x2000, FOE_BATTLE_BYTES = 0x4000, FOE_BATTLES = 8 };
static struct {
    int on;                         // the test's calls are answered here
    unsigned objects, battles, made, updates, built, retired, demoted, unregistered, parts_gone;
    uint64_t made_args[8], made_stack[2];
    unsigned pauses_back;           // main+0xf30e0: the groups given back, each call's added up
    unsigned appends;               // main+0x52050: rows added to an enemy's list of who fights it
    uint64_t append_list[4], append_handle[4], append_kind[4], append_propagate[4];
    uint32_t rows[20];              // the list's rows, as the game keeps them: a handle once, at most 20
    unsigned row_count, counter;    // and the owner's player's battle counter, one for each row that names it
    unsigned defeats, defeated;     // main+0xef690: "this enemy was defeated", and the last enemy data id told
    unsigned starts;                // main+0x1f07dc for an enemy: its events, and the last one
    uint64_t start_actor, start_parameter;
    uint32_t start_event;
    uint16_t start_movement;
} foe;
static uint64_t foe_object_at(unsigned i) { return GAME(FOES_AT) + FOE_OBJECT_BYTES * (uint64_t)i + 0x20; }
static uint64_t foe_list(void) { return GAME(FOES_AT + 0x40000); }
static void foes_reset(void) {
    memset(&foe, 0, sizeof foe);
    foe.on = 1;
    memset((void *)(uintptr_t)GAME(FOES_AT), 0, 0x60000);
    put64(GAME(0x1dfc490), GAME(FOES_AT + 0x50000)), put64(GAME(FOES_AT + 0x50000 + 0x88), foe_list());
    put32(foe_list() + 0x108c, 64), put8(foe_list() + 0xe46, 0xff);
    put64(GAME(0x1d55f48), GAME(FOES_AT + 0x50100)), put64(GAME(FOES_AT + 0x50100), GAME(FOES_AT + 0x50200));
}
// A body of an enemy where x and z are, with its enemy, level and HP.
static uint64_t foe_body(uint16_t data, uint16_t level, int32_t hp, float x, float z) {
    uint64_t a, battle = GAME(FOES_AT + 0x20000) + FOE_BATTLE_BYTES * (uint64_t)(foe.battles++ % FOE_BATTLES);
    actor_new(&a);
    float at[3] = {x, 0, z}, cosine = 1;
    put8(a + 0xb4, 5), memcpy((void *)(uintptr_t)(a + 0x28c), &data, 2), memcpy((void *)(uintptr_t)(a + 0x50), at, 12);
    memcpy((void *)(uintptr_t)(a + 0x38), &cosine, 4);
    put64(a + 0x200, battle), put32(battle + 0x250, (uint32_t)hp);
    memcpy((void *)(uintptr_t)(battle + 0x3e3e), &level, 2);
    return a;
}
// A placement spawns that body here, as the game's local spawn does: the body factory, then the set-up.
static void foe_spawned(uint64_t actor, uint32_t bank, uint32_t ordinal, uint32_t scale) {
    uint16_t data;
    memcpy(&data, (void *)(uintptr_t)(actor + 0x28c), 2);
    Cpu at = {0};
    at.x[0] = data, at.x[1] = scale, at.x[30] = GAME(0x384ea8);
    rt_coop_enemy_body(&at);
    memset(&at, 0, sizeof at);
    at.x[0] = actor, at.x[1] = bank, at.x[2] = ordinal, at.x[3] = data, at.x[30] = GAME(0x384bcc);
    rt_coop_enemy_placed(&at);
}
// The spawn's entry with the network argument 0, from a placement: what the hook answers, and the argument after it.
static int foe_spawn(unsigned *network, uint64_t from) {
    Cpu at = {0};
    at.x[0] = 0x1234, at.x[6] = 0, at.x[30] = GAME(from);
    int answered = rt_coop_enemy_spawn(&at);
    *network = (unsigned)at.x[6];
    return answered ? (at.x[0] == 0 ? 1 : 2) : 0;
}
// A placement's spawning update from its caller (or another): 1 when the hook keeps it from running.
static int spoils_hold(int hold) {
    Cpu at = {0};
    at.x[1] = 0x30000, at.x[2] = (uint64_t)hold;
    return rt_coop_spoils_hold(&at);
}
// a battle's end: the window asked for, then its last step; the groups given back at each
static void battle_end(int asked, unsigned *early, unsigned *late) {
    Cpu at = {0};
    foe.pauses_back = 0;
    if (asked) rt_coop_spoils_asked(&at);
    *early = foe.pauses_back;
    at.x[0] = 0x38000, at.x[1] = 0;
    *late = rt_coop_battle_over(&at) ? 0 : 0x38000;
}
// the spoils window's closing clears the list, and the next battle's end asks for the window: the groups in the list then
enum { LOOT_AT = 0x1f7ac48, LOOT_GROUP = 0x1040, LOOT_COUNT = 0x14508 };
static void loot_groups(unsigned from, unsigned to) {
    for (unsigned i = from; i < to; i++) put32(GAME(LOOT_AT + 8 + i * LOOT_GROUP), 100 + i), put32(GAME(LOOT_AT + 8 + i * LOOT_GROUP + 0x103c), 200 + i);
    put64(GAME(LOOT_AT + LOOT_COUNT), to);
}
static void loot_closed(void) {
    Cpu at = {0};
    rt_coop_spoils_closing(&at);
    memset((void *)(uintptr_t)GAME(LOOT_AT), 0, LOOT_COUNT + 8);
}
static unsigned loot_due(int asks) {
    Cpu at = {0};
    at.x[0] = GAME(FOES_AT + 0x5e400);
    put32(at.x[0] + 0x18, asks ? 0x00ffffff : 0x01000000);      // its byte 0x1b
    rt_coop_spoils_due(&at);
    return (unsigned)get64(GAME(LOOT_AT + LOOT_COUNT));
}
static int loot_is(unsigned at, unsigned mark) {
    return get32(GAME(LOOT_AT + 8 + at * LOOT_GROUP)) == 100 + mark && get32(GAME(LOOT_AT + 8 + at * LOOT_GROUP + 0x103c)) == 200 + mark;
}
static int foe_placement(uint64_t from) {
    Cpu at = {0};
    at.x[0] = 0x1234, at.x[30] = GAME(from);
    return rt_coop_enemy_placement(&at);
}
// An object of the owner's enemy as the session made it on this game: id, station, state of its arrival.
static uint64_t foe_object(unsigned i, uint64_t id, unsigned station, int mine, uint16_t data, uint8_t level) {
    uint64_t o = foe_object_at(i);
    memset((void *)(uintptr_t)(o - 0x20), 0, FOE_OBJECT_BYTES);
    put64(o, GAME(0x1c557f8)), put64(o + 0x10, o - 0x20), put64(o + 0x20, id), put64(o + 0x28, station);
    put8(o + 0x30, (uint8_t)mine), put32(o + 0x180, 100);
    memcpy((void *)(uintptr_t)(o + 0x21a), &data, 2), put8(o + 0x21e, level);
    put64(o + 0x58, (uint64_t)-1);
    return o;
}
static void foe_arrived(uint64_t o) {           // its keys and HP have come, and its record
    put64(o + 0x58, 1), put8(o + 0x260, 1), put32(o + 0x264, 500), put64(o + 0x38, o + 0x1900);
}
static void foe_read(uint64_t o, uint64_t from) {
    Cpu at = {0};
    at.x[0] = o, at.x[30] = GAME(from);
    rt_coop_enemy_read(&at);
}
// ---- bosses (coop_bosses.c): spawners, the rows of the loaded bank, the placement manager's container
enum { BOSS_AT = 0x5f70000, BOSS_SPAWNER_BYTES = 0x1000, BOSS_ROWS = BOSS_AT + 0x8000, BOSS_TABLE = BOSS_AT + 0x9000,
       BOSS_MANAGER = BOSS_AT + 0xc000, BOSS_COUNT_FN = 0x7f0100, BOSS_ITEM_FN = 0x7f0110 };
static struct {
    unsigned spawners;              // in the manager's container
    unsigned removals, requests, own, walks, updates;
    uint64_t updated;               // the spawner the last update ran for
    unsigned retired_then;          // the copies retired when the removal ran
    uint64_t request_args[3];
} boss;
static uint64_t boss_spawner(unsigned i) {      // ten of them: the rows, their table and the manager lie between
    return GAME(BOSS_AT) + BOSS_SPAWNER_BYTES * (uint64_t)(i < 8 ? i : i + 5);
}
static void boss_fn(Cpu *c) { (void)c; }
GuestFn rt_dispatch_lookup(uint64_t pc) {
    return pc == GAME(BOSS_COUNT_FN) || pc == GAME(BOSS_ITEM_FN) ? boss_fn : NULL;
}
// A spawner of bank 5 at x, z, with its flags, its size class, its row and one node whose enemy is `data`, whose timer
// has run out; the list of the enemies it placed is empty.
static uint64_t boss_make(unsigned i, uint16_t flags, uint8_t size, unsigned row, uint16_t data, float x, float z) {
    uint64_t s = boss_spawner(i), head = s + 0x400, node = s + 0x420, timers = s + 0x800;
    memset((void *)(uintptr_t)s, 0, BOSS_SPAWNER_BYTES);
    float at[3] = {x, 0, z};
    memcpy((void *)(uintptr_t)(s + 0x10), at, 12);
    put32(s + 0x44, row), put32(s + 0x4c, 5), put64(s + 0xe0, 1), memcpy((void *)(uintptr_t)(s + 0x2a8), &flags, 2);
    put8(s + 0x2b8, size), put32(s + 0x210, 1), put32(s + 0x1cc, 1);
    put64(s + 0x178, head), put64(head, node), put64(node, head), put8(node + 0x10, 0);
    put8(s + 0xe8, 0), put8(s + 0xe9, 0), put64(s + 0x228, timers), put32(timers, 0);
    memcpy((void *)(uintptr_t)(s + 0x88), &data, 2);
    put64(s + 0x1e8, s + 0x500), put64(s + 0x500, s + 0x500);
    return s;
}
// The spawner placed that enemy, as its update does with what the spawn answered: in its list, and counted.
static void boss_hold(uint64_t s, uint32_t handle) {
    put64(s + 0x520, s + 0x500), put64(s + 0x500, s + 0x520), put32(s + 0x520 + 0x10, handle);
    put32(s + 0x214, 1);
}
static void boss_rows(unsigned row, uint32_t low, uint32_t high) {   // the loaded bank 5 and a row's level range
    put64(GAME(0x1d59838), GAME(BOSS_ROWS)), put64(GAME(BOSS_ROWS + 0x100), 1), put32(GAME(BOSS_ROWS + 0x10), 5);
    put64(GAME(BOSS_ROWS + 0x78), GAME(BOSS_TABLE)), put32(GAME(BOSS_ROWS + 0x80), 64);
    put32(GAME(BOSS_TABLE) + 0x98ull * row + 0x30, low), put32(GAME(BOSS_TABLE) + 0x98ull * row + 0x34, high);
}
static void boss_manager(unsigned spawners) {
    boss.spawners = spawners;
    uint64_t m = GAME(BOSS_MANAGER);
    put64(GAME(0x1d55668), m), put64(m, m + 0x100), put64(m + 0x100 + 0x88, m + 0x200);
    put64(m + 0x200 + 8, m + 0x300), put64(m + 0x200 + 0x10, 0), put64(m + 0x300, m + 0x400);
    put64(m + 0x400 + 0x20, GAME(BOSS_COUNT_FN)), put64(m + 0x400 + 0x40, GAME(BOSS_ITEM_FN));
}
static int boss_call(uint64_t fn, const uint64_t *a, uint64_t *result) {
    switch (fn) {
    case BOSS_COUNT_FN: *result = boss.spawners, boss.walks++; return 1;
    case BOSS_ITEM_FN: *result = boss_spawner((unsigned)a[1]); return 1;
    case 0x383cd0: *result = boss.own; return 1;
    case 0x383e40: boss.updates++, boss.updated = a[0]; return 1;   // the spawner's update, run by the hook
    case 0x382ba0: {        // the removal: the copy leaves the list; a spawner a script asked for goes extinct
        uint64_t head = get64(a[0] + 0x1e8), node = get64(head);
        if (node == head || get32(node + 0x10) != get32(a[1] + 0x130)) return 1;    // not in its list: nothing
        put64(head, head);
        boss.removals++, boss.retired_then = foe.retired;
        put32(a[0] + 0x214, get32(a[0] + 0x214) - 1);
        uint16_t flags;
        memcpy(&flags, (void *)(uintptr_t)(a[0] + 0x2a8), 2);
        if ((flags & 1) && !get32(a[0] + 0x214)) flags = (uint16_t)((flags & ~1) | 0x20);
        memcpy((void *)(uintptr_t)(a[0] + 0x2a8), &flags, 2);
        return 1;
    }
    case 0x3835a4: {        // the script's request, forced
        boss.requests++;
        memcpy(boss.request_args, a, sizeof boss.request_args);
        uint16_t flags;
        memcpy(&flags, (void *)(uintptr_t)(a[0] + 0x2a8), 2);
        flags = (uint16_t)((flags & 0xffd6) | 1);
        memcpy((void *)(uintptr_t)(a[0] + 0x2a8), &flags, 2);
        *result = 1;
        return 1;
    }
    default: return 0;
    }
}
static int foe_call(Cpu *c, uint64_t fn, const uint64_t *a, uint64_t x8, uint64_t *result) {
    *result = 0;
    if (!foe.on) return 0;
    switch (fn) {
    case 0xef690:           // the game's "this enemy was defeated"
        CHECK(!a[1] && !a[2], "the defeat call's other arguments");
        foe.defeats++, foe.defeated = (unsigned)a[0];
        return 1;
    case 0x1f07dc:          // an event handed to an actor (the players' Skells' events are answered elsewhere)
        if (get8(a[0] + 0xb4) != 5) return 0;
        foe.starts++, foe.start_actor = a[0], foe.start_event = get32(a[1]), foe.start_movement = get16(a[1] + 4);
        foe.start_parameter = get64(a[1] + 8);
        return 1;
    case 0xf30e0:           // a pause of groups of characters, or its end
        CHECK(!(a[1] & 1), "a pause begun");
        foe.pauses_back += (unsigned)a[0];
        return 1;
    case 0x52050:           // an enemy's AI adds a row to its list of who fights it
        if (foe.appends < 4) {
            unsigned i = foe.appends;
            foe.append_list[i] = a[0], foe.append_handle[i] = get32(a[1]), foe.append_kind[i] = a[2];
            foe.append_propagate[i] = a[3];
        }
        foe.appends++;
        {   // the game's append: a handle that is there, or a full list, adds nothing; a row counts on its actor
            uint32_t h = get32(a[1]);
            int there = 0;
            for (unsigned i = 0; i < foe.row_count; i++) there |= foe.rows[i] == h;
            if (!there && foe.row_count < 20) {
                foe.rows[foe.row_count++] = h;
                if (h == 0x00410007) foe.counter++;
            }
        }
        return 1;
    case 0x443de8: {        // the interface makes the object of a body that stands: a weak reference in x8's pair
        memcpy(foe.made_args, a, sizeof foe.made_args);
        foe.made_stack[0] = get64(c->sp), foe.made_stack[1] = get64(c->sp + 8);
        CHECK(in_guest(x8, 16) && a[0] == GAME(INTERFACE_AT), "the object's call: x8 %llx", (unsigned long long)x8);
        uint64_t o = foe_object(foe.objects++, 0x1000000000000ull + foe.made, 1, 1, (uint16_t)a[4],
                                (uint8_t)foe.made_stack[0]);
        put32(o + 0x60, (uint32_t)foe.made_stack[1]);
        foe.made++;
        put64(x8, o), put64(x8 + 8, o - 0x20);
        return 1;
    }
    case 0x13e17f0: *result = GAME(FOES_AT + 0x58000) + 0x80 * (uint64_t)foe.made; return 1;   // a network part
    case 0x1ed56c: put64(a[0] + 0x1d8, a[2]); return 1;
    case 0x1ed5c4: put64(a[0] + 0x1d8, 0), foe.parts_gone++; return 1;
    case 0x43af2c:
        CHECK(get64(a[0] + 0x1788) == (get64(a[0] + 0x64) & 0xffff), "the object's state was not posted first");
        foe.updates++;
        return 1;
    case 0x43b0f0: foe.demoted++; return 1;
    case 0xbae8b0: foe.unregistered++; return 1;
    case 0x45a3e0:          // the typed lookup by id: the object with a weak reference, or nothing
        put64(x8, 0), put64(x8 + 8, 0);
        CHECK(a[0] == GAME(FOES_AT + 0x50200), "the lookup's table");
        for (unsigned i = 0; i < foe.objects + 8 && i < FOE_OBJECTS; i++) {
            uint64_t o = foe_object_at(i);
            if (get64(o) != GAME(0x1c557f8) || get64(o + 0x20) != a[1]) continue;
            put64(o - 0x10, get64(o - 0x10) + 1);
            put64(x8, o), put64(x8 + 8, o - 0x20);
            break;
        }
        return 1;
    case 0x124360: {        // the builder of a copy: a body tied to the object, the tail of the remote list
        uint64_t id = get64(a[0]), list = foe_list(), body = 0;
        for (unsigned i = 0; i < FOE_OBJECTS; i++)
            if (!body && get64(foe_object_at(i)) == GAME(0x1c557f8) && get64(foe_object_at(i) + 0x20) == id)
                body = foe_body((uint16_t)get32(a[0] + 0x1a), get8(a[0] + 0x22), 500, 0, 0),
                put64(body + 0x1c8, foe_object_at(i));
        if (!body) return *result = 3, 1;
        put32(list + 0x108c, get32(list + 0x108c) - 1);
        uint8_t tail = (uint8_t)(get8(list + 0xe46) + 1);
        put8(list + 0xe46, tail), put32(list + 0xe40 + 8ull * tail, get64(body + 0x130));
        CHECK(!get8(a[0] + 0x10) && !get8(a[0] + 0x11) && (get32(a[0] + 0x20) & 0xffff) == 100,
              "the copy's description");
        foe.built++;
        return 1;
    }
    case 0x1ef7e0: foe.retired++, actor_gone((uint32_t)get64(a[0] + 0x130)); return 1;
    }
    return boss_call(fn, a, result);
}

// ---- a lift platform (coop_lift.c): the image's state addresses, the platform, its data and its model
enum { LIFT_AT = 0x5f02000 };
static struct {
    unsigned model;                 // where the model answers: COOP_LIFT_A (0xcf), COOP_LIFT_B (0xd0), else neither
    int flags, arrivals;
    uint64_t flag_index, flag_value, arrived;
} lift;
static uint64_t platform(void) { return GAME(LIFT_AT); }
static void lift_rests(unsigned place) {
    put64(platform() + 0x138, GAME(place == COOP_LIFT_A ? 0x38fecc : place == COOP_LIFT_B ? 0x38ff54 : 0x39081c));
    put64(platform() + 0x140, 0);
}
static void lift_is(uint16_t key, unsigned place) {
    memset(&lift, 0, sizeof lift);
    memset((void *)(uintptr_t)GAME(LIFT_AT), 0, 0x1000);
    put64(GAME(0x1d59cd8), GAME(0x38fecc)), put64(GAME(0x1d59ce0), GAME(0x38ff54));
    put64(GAME(0x1d59cc0), GAME(0x390664));
    put64(platform() + 0x70, GAME(LIFT_AT + 0x400)), put32(GAME(LIFT_AT + 0x400), key);
    put64(GAME(LIFT_AT + 0x800 + 0x20), 1);
    lift_rests(place);
    lift.model = place;
}
static void lift_update(void) {
    Cpu u = {0};
    u.x[0] = platform();
    rt_coop_lift(&u);
}
static int lift_call(uint64_t fn, const uint64_t *a, uint64_t *result) {
    *result = 0;
    switch (fn) {
    case 0x38b980: *result = GAME(LIFT_AT + 0x800); return 1;     // the platform's model
    case 0x1f81c8:
        CHECK(a[0] == GAME(LIFT_AT + 0x800), "a model question about %llx", (unsigned long long)a[0]);
        *result = (a[1] == 0xcf && lift.model == COOP_LIFT_A) || (a[1] == 0xd0 && lift.model == COOP_LIFT_B);
        return 1;
    case 0xc94a0:
        CHECK(a[0] == 1 && !a[3], "a flag set with type %llu, notify %llu", (unsigned long long)a[0],
              (unsigned long long)a[3]);
        lift.flags++, lift.flag_index = a[1], lift.flag_value = a[2];
        return 1;
    case 0x18cb94:
        CHECK(a[0] == GAME(LIFT_AT + 0x800) && a[1] == 0x1ca, "the arrival's animation");
        lift.arrivals++, lift.arrived = a[2];
        return 1;
    case 0x18cb88: return 1;
    default: return 0;
    }
}
static void world_message(unsigned station, unsigned type, uint32_t sequence, const void *fields, size_t size);
static void lifts_say(unsigned station, uint32_t sequence, uint16_t key, unsigned place, unsigned starts,
                      unsigned rides) {
    uint8_t r[4];
    coop_lift_encode(&(CoopLift){key, (uint8_t)place, (uint8_t)starts, (uint8_t)rides}, r);
    world_message(station, TYPE_LIFTS, sequence, r, 4);
}
static int lift_told(unsigned station, CoopLift *p) {       // what this game told that station last
    int at = sent_world_type(station, TYPE_LIFTS);
    return at && sent[at - 1].size == HEADER + 4 && coop_lift_decode(sent[at - 1].bytes + HEADER, p);
}

// ---- the dev warp's moves (dev_warp.c), which travelling with the owner asks for
static struct {
    uint32_t zone, skip;
    float p[3], facing, asked_p[3], asked_facing;
    int there, refuse, requests, skips;
    int pending, load;                  // a request waits for its frame; the last one made was a load (else near)
    int none;                           // the last request's frame made no move
    uint32_t asked_zone;
} warp;
int dev_warp_pending(void) { return warp.pending; }
int dev_warp_last_move(void) { return warp.none ? 0 : warp.load ? DEV_WARP_MAP_JUMP : DEV_WARP_NEAR; }
uint32_t dev_warp_zone(void) { return warp.zone; }
int dev_warp_player_pos(float p[3]) {
    if (warp.there) memcpy(p, warp.p, sizeof warp.p);
    return warp.there;
}
int dev_warp_player_facing(float *deg) {
    *deg = warp.facing;
    return warp.there;
}
int dev_warp_request(uint32_t zone, const float p[3], float rot) {
    if (warp.refuse) return 0;
    warp.requests++, warp.asked_zone = zone, warp.asked_facing = rot;
    memcpy(warp.asked_p, p, sizeof warp.asked_p);
    return 1;
}
int dev_warp_request_skip(uint32_t id) {
    if (warp.refuse) return 0;
    warp.skips++, warp.skip = id;
    return 1;
}

static Cpu cpu;
static void step(unsigned ms) {
    clock_ms += ms;
    party_tick();
    Cpu before = cpu;
    rt_coop_controller_update(&cpu, GAME(CTRL));
    CHECK(!memcmp(&before, &cpu, offsetof(Cpu, fpcr)), "the update changed the game's registers");
    CHECK(answers_held == (g.state != NO_SESSION), "the answers last as long as the game's session");
}
static void steps(unsigned count) {
    while (count--) step(100);
}

static void world(int up) { put32(GAME(0x1f97dbc), up ? 0 : 1); }
static void game_reset(void) {
    memset(&game, 0, sizeof game);
    gave_up = NULL;
    logged[0] = 0;
    sent_count = 0;
    memset((void *)(uintptr_t)GAME(CTRL), 0, 0x10000);
    put64(GAME(CTRL + 8), GAME(ENV));
    world(1);
}
static void game_setup(void) {
    put64(GAME(0x1e0cc48), GAME(ROOT)), put64(GAME(ROOT + 0x78), GAME(SCENE));
    put64(GAME(SCENE + 0xcf0), GAME(CTRL)), put64(GAME(SCENE + 0xcf8), GAME(CTRL + 0xf000));
    put64(GAME(0x1ff39b8), GAME(APP)), put64(GAME(APP + 0x18), GAME(APP + 0x100));
    put64(GAME(ROOT + 0x30), GAME(TASKS)), put64(GAME(APP + 0x60), GAME(TASKS + 0x200));
    put64(GAME(TASKS), GAME(0x1ca14d8)), put64(GAME(TASKS + 0x200), GAME(0x1ca14d8));
    put64(GAME(0x1d81d78), GAME(0x112000)), put64(GAME(0x112010), GAME(0x111000));
    for (unsigned i = 0; i < 4; i++) put64(GAME(0x1d5a2b0 + 8 * i), GAME(0x113000));
    // the player: party entry 0 names row 3 of the actors, generation 5
    uint32_t handle = 3u << 19 | 5;
    put8(GAME(0x1df58d0 + 0x15), 1), put8(GAME(0x1df58d0 + 0x16), 1), put32(GAME(0x1df58d0 + 0xc), handle);
    put32(GAME(0x1dc1868 + 3 * 0x18 + 0x20), 5), put64(GAME(0x1dc1868 + 3 * 0x18 + 0x10), GAME(ACTOR));
    put8(GAME(ACTOR + 0xb4), 2), put32(GAME(ACTOR + 0x130), handle), put64(GAME(ACTOR + 0x1f0), GAME(ACTOR + 0x800));
    put64(GAME(0x26d7228), GAME(CHANGE));
    memcpy((void *)(uintptr_t)GAME(0x1f97ed8), "ma9990", 7);
}

// ---- the other members
static CoopPeer members[STATIONS + 1];
static uint32_t arrivals = 1;
static void member(unsigned station, int there) {
    if (there)
        members[station] = (CoopPeer){.id = (uint8_t)station, .station = (uint8_t)station, .arrival = ++arrivals};
    coop_game_member(&members[station], there);
}
static void says(unsigned station, unsigned type, uint32_t sequence, const void *fields, size_t size) {
    uint8_t m[16] = {0, (uint8_t)type};
    memcpy(m + 4, &sequence, 4);
    if (size) memcpy(m + HEADER, fields, size);
    coop_game_message(&members[station], COOP_WIRE_STATE, m, HEADER + size);
}
static void world_says(unsigned station, uint32_t sequence, unsigned minute, unsigned type) {
    uint8_t m[HEADER + 4] = {DOMAIN_WORLD, TYPE_WORLD, 0, 0, 0, 0, 0, 0, (uint8_t)minute, (uint8_t)(minute >> 8),
                             (uint8_t)type, (uint8_t)(type >> 8)};
    memcpy(m + 4, &sequence, 4);
    coop_game_message(&members[station], COOP_WIRE_STATE, m, sizeof m);
}
static void world_downs(unsigned station, uint32_t sequence, unsigned minute, unsigned type, unsigned downs) {
    uint8_t m[HEADER + 5] = {DOMAIN_WORLD, TYPE_WORLD, 0, 0, 0, 0, 0, 0, (uint8_t)minute, (uint8_t)(minute >> 8),
                             (uint8_t)type, (uint8_t)(type >> 8), (uint8_t)downs};
    memcpy(m + 4, &sequence, 4);
    coop_game_message(&members[station], COOP_WIRE_STATE, m, sizeof m);
}
static int last_world(unsigned station) {     // the index of the owner's last clock and weather for that station, and 1
    for (unsigned i = sent_count; i-- > 0;)
        if (sent[i].station == station && sent[i].kind == COOP_WIRE_STATE && sent[i].bytes[0] == DOMAIN_WORLD &&
            sent[i].bytes[1] == TYPE_WORLD)
            return (int)i + 1;
    return 0;
}
static void world_message(unsigned station, unsigned type, uint32_t sequence, const void *fields, size_t size) {
    uint8_t m[HEADER + 24] = {DOMAIN_WORLD, (uint8_t)type};
    memcpy(m + 4, &sequence, 4);
    if (size) memcpy(m + HEADER, fields, size);
    coop_game_message(&members[station], COOP_WIRE_STATE, m, HEADER + size);
}
static void status(unsigned station, uint8_t flags) { says(station, TYPE_STATUS, 1, &flags, 1); }
static void packet(unsigned station, uint8_t first, size_t size) {
    uint8_t p[COOP_TP_PACKET] = {first};
    coop_game_message(&members[station], COOP_WIRE_CARRIER, p, size);
}
static int told_is(const char *text) { return !strcmp(game.told, text); }
enum { BOTH = STATUS_WORLD | STATUS_SESSION };

// ---- the cases
static void no_room(void) {
    game_reset();
    steps(50);
    CHECK(!sent_count && !game.starts && !logged[0], "without a room the update did something");
    cpu.x[0] = GAME(SESSION), cpu.x[30] = GAME(0x45cbbc);
    cpu.x[0] = 2;
    rt_coop_start_left(&cpu);
    CHECK(cpu.x[0] == 2, "a party entry of the game's own online session was replaced");
    cpu.x[0] = 0;
    CHECK(!rt_coop_start_over(&cpu), "the end of the game's own online session was changed");
    CHECK(!rt_coop_start_host(&cpu) && !rt_coop_start_join(&cpu) && !rt_coop_start_config(&cpu) &&
          !rt_coop_start_connection(&cpu) && !rt_coop_topic_allocator(&cpu) && !rt_coop_topic_subscribe(&cpu) &&
          !rt_coop_topic_publish(&cpu), "a hook answered without a session");
    memset(&cpu, 0, sizeof cpu);
}

static void own_party(void) {
    uint64_t records = GAME(NOTES + 0x400);
    put64(GAME(0x1f90530), records);
    // Cross in front, a story member, another game's player, a hire; then a story member in front (bits 0 and 1), Cross
    // behind, a player in another game's own words (bits 0 and 5), and an empty entry
    static const uint8_t modes[2][4] = {{1, 2, 0x20, 0x0a}, {3, 2, 0x21, 0}};
    static const int yes[2][6] = {{1, 1, 0, 1, 0, 0}, {1, 1, 0, 0, 0, 0}};
    for (unsigned n = 0; n < 12; n++) {
        unsigned party = n / 6, i = n % 6;
        for (unsigned k = 0; k < 4; k++) put8(records + 0x28 + 0xb0 * k + 0x12, modes[party][k]);
        cpu.x[19] = i, cpu.x[21] = 99;
        CHECK(own_member(&cpu, 0xc3b70) == yes[party][i], "party %u, entry %u", party, i);
        CHECK(own_member(&cpu, 0xc3fd8) == yes[party][i], "party %u, entry %u, the Skell", party, i);
        cpu.x[19] = 99, cpu.x[21] = i;
        CHECK(own_member(&cpu, 0xc5b20) == yes[party][i], "party %u, entry %u, the stand-in", party, i);
    }
    memset(&cpu, 0, sizeof cpu);
}

// The "not now" conditions of a fast travel ask for the map and for the map's state, and for others too.
static void travel_answers(void) {
    static const struct { uint32_t caller; int yes; } asks[] = {{0x562cb8, 1}, {0x4162dc, 1}, {0x4162f0, 0}, {0, 0}};
    uint64_t frame = GAME(NOTES + 0x400);
    for (unsigned i = 0; i < sizeof asks / sizeof *asks; i++) {
        put64(frame + 0x18, GAME(asks[i].caller));
        cpu.sp = frame;
        CHECK(travel(&cpu, 0xf0c14) == asks[i].yes, "a fast travel asked for by main+%#x", asks[i].caller);
    }
    memset(&cpu, 0, sizeof cpu);
}

static void host_of_three(void) {
    game_reset();
    int before = blocks;
    coop_game_room(1, 1);
    member(2, 1);
    status(2, 0);
    steps(40);
    CHECK(!game.starts, "the host started for a member whose world is not up");
    int s = sent_state(2, TYPE_STATUS);
    CHECK(s && sent[s - 1].bytes[HEADER] == STATUS_WORLD, "the host did not say that its world is up");
    unsigned count = sent_count;
    steps(12);
    CHECK(sent_count - count == 4, "%u statuses in 1.2 s of 100 ms updates", sent_count - count);
    status(2, STATUS_WORLD);
    steps(3);
    CHECK(game.starts == 1 && told_is("ready "), "one start: %d, '%s'", game.starts, game.told);
    s = sent_state(2, TYPE_STATUS);
    CHECK(s && sent[s - 1].bytes[HEADER] == BOTH, "the host did not say that its session is up");

    // packets before the member is shown are kept, in order
    packet(2, 11, 100), packet(2, 12, COOP_TP_PACKET);
    steps(3);
    CHECK(told_is("ready "), "a packet from a station the game does not know: '%s'", game.told);
    status(2, BOTH);
    packet(2, 13, 8);
    step(16);
    CHECK(told_is("ready +2 2:11 2:12 2:13 "), "the order of packets: '%s'", game.told);
    CHECK(log_has("up, 2 of 2 players"), "the session is up: %s", logged);

    // two more, and one of them is not ready at first
    member(3, 1), member(4, 1);
    status(3, BOTH), status(4, STATUS_WORLD);
    packet(3, 31, 8), packet(4, 41, 8);
    step(16);
    status(4, BOTH);
    step(16);
    CHECK(told_is("ready +2 2:11 2:12 2:13 +3 3:31 +4 4:41 "), "three members: '%s'", game.told);

    // what the game sends goes to the station it names
    uint64_t backend = get64(GAME(SESSION + 0x108)), table = get64(backend), pieces = GAME(NOTES + 0x100);
    uint64_t text = GAME(NOTES + 0x200), pair = GAME(NOTES);
    memcpy((void *)(uintptr_t)text, "abcdef", 6);
    put64(pieces, 2);
    put64(pieces + 8, text), put64(pieces + 16, text + 2);
    put64(pieces + 24, text + 2), put64(pieces + 32, text + 6);
    for (unsigned station = 2; station <= 4; station++) {
        put64(pair, g.provider->record[station].object);
        CHECK(rt_call(&cpu, get64(table + 8 * 9), 3, backend, pair, pieces) == 1, "a send to %u", station);
        CHECK(sent[sent_count - 1].station == station && sent[sent_count - 1].kind == COOP_WIRE_CARRIER &&
              sent[sent_count - 1].size == 6 && !memcmp(sent[sent_count - 1].bytes, "abcdef", 6),
              "what was sent to %u", station);
        CHECK(rt_call(&cpu, get64(table + 8 * 10), 2, backend, pair) == COOP_TP_PACKET, "the capacity");
        CHECK(rt_call(&cpu, get64(table + 8 * 11), 2, backend, pair) == 100 + station, "the budget of %u", station);
    }
    count = sent_count;
    put64(pieces + 32, text + 2000);
    CHECK(!rt_call(&cpu, get64(table + 8 * 9), 3, backend, pair, pieces), "a packet that is too long");
    put64(pieces + 32, text + 6);
    put64(pair, g.provider->host.object);
    CHECK(!rt_call(&cpu, get64(table + 8 * 9), 3, backend, pair, pieces) && sent_count == count, "a send to itself");
    CHECK(rt_call(&cpu, get64(table + 8 * 4), 1, backend) == STATE_OPEN, "the state");
    CHECK(!rt_call(&cpu, get64(table + 8 * 3), 1, backend), "done while it is open");
    cpu.x[30] = GAME(0x3bd080), cpu.x[19] = GAME(SESSION);
    CHECK(rt_coop_start_connection(&cpu) && cpu.x[0] == 1, "the network is there");
    memset(&cpu, 0, sizeof cpu);

    // one leaves; another leaves and is back before the next update
    game.told[0] = 0;
    member(3, 0);
    packet(4, 42, 8);
    packet(2, 98, 8);
    member(2, 0);
    member(2, 1);
    status(2, BOTH);
    packet(2, 21, 8);
    step(16);
    CHECK(told_is("-2 +2 -3 4:42 2:21 "), "leaving and coming back: '%s'", game.told);

    // the room ends
    game.told[0] = 0;
    coop_game_room(0, 0);
    steps(3);
    CHECK(told_is("close -2 -4 closed "), "the end: '%s'", game.told);
    CHECK(log_has("has ended after"), "the end was not finished: %s", logged);
    CHECK(!gave_up && blocks == before, "%d blocks left", blocks - before);
    count = sent_count;
    steps(20);
    CHECK(sent_count == count, "messages after the end");
}

static void joining(void) {
    game_reset();
    int before = blocks;
    coop_game_room(1, 3);
    member(1, 1), member(2, 1);
    status(1, STATUS_WORLD), status(2, BOTH);
    steps(40);
    CHECK(!game.starts, "joined before the host's session was there");
    world(0);
    step(16);
    status(1, BOTH);
    steps(30);
    CHECK(!game.starts, "joined outside the world");
    world(1);
    steps(15);
    CHECK(!game.starts, "joined before the player stood for two seconds");
    steps(10);
    CHECK(game.starts == 1 && told_is("ready +1 +2 "), "joined: '%s'", game.told);
    CHECK((uint32_t)get64(get64(GAME(SESSION + 0x108)) + 0x210) == 3, "this game's station");

    // the session's messages: the default first, then what the host published, taken once and answered each time
    CHECK(game.values == 1 && !game.value[0] && !game.value[1] && !game.value[2], "the first of %d", game.values);
    uint8_t value[3] = {1, 0, 1};
    for (int i = 0; i < 2; i++) {
        says(1, TYPE_TOPIC, 40, value, sizeof value);
        sent_count = 0;
        step(16);
        int s = sent_state(1, TYPE_TOPIC_HAVE);
        CHECK(s && sent[s - 1].bytes[4] == 40, "no answer to the host's value");
    }
    CHECK(game.values == 2 && game.value[0] == 1 && !game.value[1] && game.value[2] == 1, "the host's value");
    coop_game_room(0, 0);
    steps(3);
    CHECK(log_has("has ended after") && blocks == before, "%d blocks left", blocks - before);
}

static void publishing(void) {
    game_reset();
    coop_game_room(1, 1);
    member(2, 1), member(3, 1);
    status(2, BOTH), status(3, BOTH);
    steps(25);
    CHECK(told_is("ready +2 +3 "), "'%s'", game.told);
    uint64_t properties = GAME(NOTES), out = GAME(NOTES + 0x100);
    put8(properties, 1), put8(properties + 1, 1), put8(properties + 2, 0);
    cpu.x[0] = get64(get64(GAME(SESSION + 0x108)) + 0x278), cpu.x[2] = properties, cpu.x[8] = out;
    thread_id = 8;
    logged[0] = 0;
    CHECK(!rt_coop_topic_publish(&cpu), "a publication on another thread was answered");
    CHECK(strstr(logged, "on another thread"), "a publication on another thread was not logged: '%s'", logged);
    logged[0] = 0;
    CHECK(!rt_coop_topic_publish(&cpu) && !strstr(logged, "on another thread"), "the second one was logged again");
    thread_id = 7;
    CHECK(rt_coop_topic_publish(&cpu), "the publication was not answered");
    memset(&cpu, 0, sizeof cpu);
    uint64_t operation = get64(out), operation_status = get64(get64(operation) + 8 * 4);
    sent_count = 0;
    step(16);
    int two = sent_state(2, TYPE_TOPIC), three = sent_state(3, TYPE_TOPIC);
    CHECK(two && three && sent[two - 1].bytes[HEADER] == 1 && sent[two - 1].bytes[HEADER + 1] == 1 &&
          !sent[two - 1].bytes[HEADER + 2], "what was published");
    uint32_t sequence;
    memcpy(&sequence, sent[two ? two - 1 : 0].bytes + 4, 4);
    says(2, TYPE_TOPIC_HAVE, sequence, NULL, 0);
    step(16);
    Cpu other = {0};
    CHECK(rt_call(&other, operation_status, 1, operation) == COOP_OPERATION_PENDING, "done with one answer of two");
    sent_count = 0;
    step(260);
    CHECK(!sent_state(2, TYPE_TOPIC) && sent_state(3, TYPE_TOPIC), "repeated to the one that did not answer");
    says(3, TYPE_TOPIC_HAVE, sequence, NULL, 0);
    step(16);
    CHECK(rt_call(&other, operation_status, 1, operation) == COOP_OPERATION_DONE, "not done with both answers");
    control_release(&other, get64(out + 8), 0);
    // one that comes later gets the value as it is
    member(4, 1);
    status(4, BOTH);
    sent_count = 0;
    step(16);
    CHECK(sent_state(4, TYPE_TOPIC) && !sent_state(2, TYPE_TOPIC), "the value for a late member");
    coop_game_room(0, 0);
    steps(3);
    CHECK(log_has("has ended after"), "%s", logged);
}

static void room_with_two(void) {
    coop_game_room(1, 1);
    member(2, 1);
    status(2, BOTH);
}

static void failing(void) {
    // the game does not build the session
    game_reset();
    int before = blocks;
    game.refuse = 1;
    room_with_two();
    steps(30);
    CHECK(gave_up && log_has("has ended after") && blocks == before, "a start the game refused: %s", logged);

    // it is never up
    game_reset();
    game.never_ready = 1;
    room_with_two();
    steps(280);
    CHECK(!gave_up, "gave up early");
    steps(60);
    CHECK(gave_up && log_has("not up in time") && log_has("has ended after") && blocks == before, "never up: %s", logged);

    // the game closes it by itself
    game_reset();
    room_with_two();
    steps(25);
    Cpu other = {0};
    session_close(&other, GAME(CTRL));
    steps(5);
    CHECK(gave_up && log_has("the game closed it") && log_has("has ended after") && blocks == before,
          "closed by the game: %s", logged);

    // the game keeps something of it for longer than ten seconds: the hooks go on, and a new room waits for it
    game_reset();
    game.hold_session = 1;
    room_with_two();
    steps(25);
    coop_game_room(0, 0);
    steps(50);
    CHECK(!log_has("has ended after"), "ended while the game holds it");
    steps(60);
    CHECK(log_has("still holds the ended play session") && !log_has("has ended after") && !gave_up, "%s", logged);
    cpu.x[0] = 0;
    CHECK(rt_coop_start_over(&cpu), "a late end without a world was told to it");
    cpu.x[0] = 1;
    rt_coop_start_left(&cpu);
    CHECK(cpu.x[0] == 4, "a story member was found by a late end");
    cpu.x[0] = GAME(NOTES), cpu.x[8] = 0;
    uint64_t topic = get64(get64(get64(GAME(SESSION + 0x108)) + 0x278) + 0x1f8);
    put64(GAME(NOTES), get64(topic + 0x10));
    CHECK(rt_coop_topic_allocator(&cpu), "the topic went before the session");
    memset(&cpu, 0, sizeof cpu);
    room_with_two();
    steps(5);
    CHECK(game.starts == 1 && gave_up && strstr(gave_up, "the last play session"), "a room beside it: %s", logged);
    coop_game_room(0, 0);
    Cpu late = {0};
    control_release(&late, game.operation.control, 0);      // the game lets go after all
    control_release(&late, get64(GAME(SESSION + 0x110)), 1);
    control_release(&late, game.backend, 0);
    put64(GAME(SESSION - 0x18), get64(GAME(SESSION - 0x18)) - 1);
    steps(3);
    CHECK(log_has("has ended after") && blocks == before, "the late end: %s", logged);
    game_reset();
    room_with_two();
    steps(30);
    CHECK(game.starts == 1 && told_is("ready +2 "), "the next room: %d '%s'", game.starts, game.told);
    coop_game_room(0, 0);
    steps(3);
    CHECK(strstr(game.told, "closed") && blocks == before, "the next room's end: '%s'", game.told);
}

static void too_much(void) {
    game_reset();
    coop_game_room(1, 1);
    member(2, 1);
    member(3, 1);
    for (int i = 0; i < INBOX_MAX + 50; i++) packet(2, 1, 8);
    CHECK(waiting[2] == INBOX_MAX && dropped == 50, "%u waiting, %u dropped", waiting[2], dropped);
    uint8_t value[3] = {1, 0, 0};
    for (uint32_t i = 1; i <= 40; i++) value[1] = i == 40, says(3, TYPE_TOPIC, i, value, sizeof value);
    const Message *last = (const Message *)((char *)inbox_end - offsetof(Message, next));
    CHECK(waiting[3] == 1 && dropped == 50 && last->station == 3 && sequence_of(last) == 40,
          "the repeats of a value: %u waiting", waiting[3]);
    packet(3, 1, 8);
    CHECK(waiting[3] == 2 && dropped == 50, "another station has its own place");
    uint8_t bad[3] = {0, TYPE_STATUS, 0};
    coop_game_message(&members[2], COOP_WIRE_STATE, bad, sizeof bad);       // shorter than its header
    coop_game_message(&members[2], COOP_WIRE_LINK, bad, sizeof bad);
    coop_game_room(0, 0);
    CHECK(!waiting[2] && !waiting[3] && !inbox, "messages of a room that ended");
    step(16);
    CHECK(!atomic_load(&awake), "the update still has something to do");
}

// ---- the players in the world
static void own_player(void) {      // another character of this game's player, as after a change of scene
    uint64_t a = place(0, 0);
    float sine = 1, yaw = 0.5f;
    memcpy((void *)(uintptr_t)(a + 0x30), &sine, 4), memcpy((void *)(uintptr_t)(a + 0x64), &yaw, 4);
}
static void party_reset(unsigned members_mask) {
    game_reset();
    memset(&party, 0, sizeof party);
    held = 0;
    memset((void *)(uintptr_t)GAME(RECORDS_AT), 0, 0x8000), memset((void *)(uintptr_t)GAME(SAVE_AT), 0, 0x1c000);
    memset((void *)(uintptr_t)GAME(PARTY_AT), 0, 0x60);
    put64(GAME(0x1f90530), GAME(RECORDS_AT)), put64(GAME(0x1dc1408), GAME(SAVE_AT));
    put64(GAME(0x1fefcb0), GAME(QUEUE_AT)), put64(GAME(INTERFACE_AT), GAME(0x1c55fe8));
    own_player();
    put8(record_at(0) + 0x12, 1), put64(list_at(0), 0x1000);
    for (unsigned e = 1; e < 4; e++)
        if (members_mask & 1u << e) member_in(e);
}
static void players_room(unsigned others) {
    coop_game_room(1, 1);
    for (unsigned s = 2; s < 2 + others; s++) member(s, 1), status(s, BOTH);
    steps(22);
    put64(GAME(CTRL + 0x10f0), GAME(INTERFACE_AT));
    steps(1);
}
static int read_player(unsigned station) {      // the game read an update of that player; 1: its own step was left out
    uint64_t o = object_at(station);
    Cpu reader = {0};
    reader.x[0] = o, reader.x[30] = GAME(0x3b00d8);
    return rt_coop_player_read(&reader);
}
static uint64_t arrives(unsigned station) {     // the object that the session made for that player
    uint64_t o = object_new(station, 0);
    put8(o + 0x64, 1);
    return o;
}
static uint64_t holder(unsigned e) { return coop_u64(coop_actor(in_entry(e)), 0x1c8); }
static void save_of(uint8_t *out) {
    memcpy(out, (void *)(uintptr_t)GAME(SAVE_AT), 0x1c000);
}

static void three_players(void) {
    static uint8_t before[0x1c000], after[0x1c000], data[3][0x748];
    int had = blocks;
    party_reset(1u << 1 | 1u << 2);             // two story members; the last entry is empty
    save_of(before);
    for (unsigned e = 1; e < 3; e++) memcpy(data[e], (void *)(uintptr_t)data_at(e), 0x748);
    players_room(3);
    CHECK(party.own_made == 1 && party.parts == 1 && party.updates, "this game's player: %d %d", party.own_made,
          party.parts);
    CHECK(held == 0xe, "entries held: %#x", held);
    for (unsigned s = 2; s <= 4; s++) {
        arrives(s);
        read_player(s);
    }
    steps(6);
    for (int i = 0; i < 12; i++) {
        for (unsigned s = 2; s <= 4; s++) read_player(s);
        steps(3);
    }
    CHECK(coop_players_shown() == 0x1c && party.built == 3, "shown %#x, %d built: %s", coop_players_shown(),
          party.built, logged);
    // the empty entry first, then from the last story member down, in the order of the stations
    CHECK(holder(3) == object_at(2) && holder(2) == object_at(3) && holder(1) == object_at(4), "who stands where");
    for (unsigned s = 2; s <= 4; s++) CHECK(!read_player(s) && owners(object_at(s)) == 2, "station %u's object", s);
    Cpu other = {0};
    other.x[0] = object_at(OWN_OBJECT), other.x[30] = GAME(0x3b00d8);
    CHECK(!rt_coop_player_read(&other) && !get8(object_at(OWN_OBJECT) + 0x1d8), "this game's own object was moved");

    // the Active Members screen closes: the game writes who stands in the party, which would be the other players
    for (unsigned e = 1; e < 4; e++) put64(list_at(e), 0xbad0 + e);
    steps(1);
    save_of(after);
    CHECK(!memcmp(before, after, sizeof after), "another player is in the save");
    // and a save is written before the next update
    for (unsigned e = 1; e < 4; e++) put64(list_at(e), 0xbad0 + e);
    rt_coop_save(&other);
    save_of(after);
    CHECK(!memcmp(before, after, sizeof after), "another player is in a save of the same frame");

    CHECK(!party.companions_made, "a companion was shown in an entry that a player holds");
    // one leaves: its entry's member is back, and the others are shown it as a companion; the other players stay
    member(3, 0);
    steps(12);
    CHECK(held == 0xa && coop_players_shown() == 0x14 && in_entry(2) && party.returned == 1,
          "one left: held %#x, shown %#x", held, coop_players_shown());
    CHECK(party.companions_made == 1 && holder(2) == object_at(COMPANION_OBJECT + 2) && party.told_companion == 1 &&
          !get8(object_at(COMPANION_OBJECT + 2) + 0x560), "its member as a companion: %s", logged);
    CHECK(!memcmp(data[2], (void *)(uintptr_t)data_at(2), 0x748) && get8(record_at(2) + 0x12) == 2, "its record");
    CHECK(party.yaw > 28.6f && party.yaw < 28.7f, "its heading: %f degrees", party.yaw);
    CHECK(strstr(game.told, "-3 "), "its station stays: '%s'", game.told);
    CHECK(!owners(object_at(3)) && party.unregistered == 1, "its object");

    // the room ends; the player in the last entry rode
    put8(entry_at(3) + 0x16, 0);
    coop_game_room(0, 0);
    steps(15);
    CHECK(log_has("has ended after") && !held && !coop_players_shown(), "the end: %s", logged);
    CHECK(in_entry(1) && !holder(1) && !in_entry(3) && !get8(record_at(3) + 0x12), "the party after it");
    CHECK(get8(entry_at(3) + 0x16) == 1, "an entry left empty is on foot: %u", get8(entry_at(3) + 0x16));
    CHECK(!memcmp(data[1], (void *)(uintptr_t)data_at(1), 0x748), "the first member's record");
    CHECK(!party.parts && !coop_u64(coop_actor(in_entry(0)), 0x1c8) && !owners(object_at(OWN_OBJECT)) &&
          (int64_t)get64(object_at(OWN_OBJECT) - 0x10) < 0, "this game's own object is still there");
    save_of(after);
    CHECK(!memcmp(before, after, sizeof after), "the save's party list after it");
    CHECK(blocks == had, "%d blocks left", blocks - had);
}

static void putf(uint64_t at, float v) { memcpy((void *)(uintptr_t)at, &v, 4); }
static int read_skell(unsigned station) {
    Cpu reader = {0};
    reader.x[0] = skell_object(station);
    return rt_coop_skell_read(&reader);
}
static uint64_t entry_of(unsigned station) {
    for (unsigned e = 1; e < 4; e++)
        if (holder(e) == object_at(station)) return e;
    return 0;
}
static void skells(void) {
    int had = blocks;
    memset(&sk, 0, sizeof sk);
    party_reset(0);
    sk.may_fly = 1;
    uint64_t own = skell_in(0, 0);                      // this game's player has a Skell
    players_room(2);
    uint64_t o = skell_object(0);
    CHECK(sk.made == 1 && sk.descriptor_fly == 1 && get8(o + 0x619) == 1, "this game's Skell's object: %d %u", sk.made,
          sk.descriptor_fly);
    CHECK(coop_u64(own, 0x1c8) == o && log_has("this game's Skell has its object (may fly: 1)"), "its Skell is tied");
    put16(o + 0x64, 5);
    steps(1);
    CHECK(get32(o + 0x1bb0) == 5 && sk.made == 1, "the state it last posted follows its state: %u", get32(o + 0x1bb0));

    // its two field setters: the first call goes through, an unchanged value is left out, a change of more than 1e-6
    // goes through (and is compared with from then on), another object's call always goes through
    {
        uint64_t given = GAME(SKELL_MODELS_AT) + 0x31000;   // the values the caller gives
        Cpu set = {0};
        set.x[0] = o, set.x[1] = given;
        put8(o + 0x1b58, 0);
        for (unsigned i = 0; i < 7; i++) put32(o + 0x1b5c + 4 * i, 0);     // the values the setters stored
        for (unsigned i = 0; i < 4; i++) put32(given + 4 * i, 0);
        CHECK(!rt_coop_skell_set(&set, 0x1b5c, 3), "a new object's first call goes through");
        put8(o + 0x1b58, 1);                                    // the game's setter set it
        CHECK(rt_coop_skell_set(&set, 0x1b5c, 3) && rt_coop_skell_set(&set, 0x1b68, 4), "unchanged values are left out");
        putf(given + 4, 5e-7f);
        CHECK(rt_coop_skell_set(&set, 0x1b5c, 3), "a change within 1e-6 is left out");
        putf(given + 4, 3e-6f);
        CHECK(!rt_coop_skell_set(&set, 0x1b5c, 3), "a change of more than 1e-6 goes through");
        putf(given + 4, 0), putf(given + 12, 1.0f);
        CHECK(!rt_coop_skell_set(&set, 0x1b68, 4), "the fourth float counts");
        putf(given + 12, NAN);
        CHECK(!rt_coop_skell_set(&set, 0x1b68, 4), "a value that is no number goes through");
        putf(given + 12, 0);
        set.x[0] = o + 0x4000;
        CHECK(!rt_coop_skell_set(&set, 0x1b5c, 3), "another object's call goes through");
    }

    // the other two players arrive and stand here, then their Skells' objects
    for (unsigned s = 2; s <= 3; s++) arrives(s), read_player(s);
    steps(6);
    for (int i = 0; i < 12; i++) {
        for (unsigned s = 2; s <= 3; s++) read_player(s);
        steps(3);
    }
    CHECK(coop_players_shown() == 0xc, "shown %#x", coop_players_shown());
    unsigned e2 = (unsigned)entry_of(2), e3 = (unsigned)entry_of(3);
    CHECK(e2 && e3 && e2 != e3, "their entries: %u %u", e2, e3);
    uint64_t leftover = skell_in(e2, 0);                // a Skell of this game's own still stands in one of them
    uint32_t leftover_handle = get32(leftover + 0x130);
    for (unsigned s = 2; s <= 3; s++) {
        skell_arrives(s);
        CHECK(!read_skell(s), "the read goes on");
    }
    CHECK(get8(skell_object(2) + 0x1d8) == e2 && get8(skell_object(3) + 0x1d8) == e3, "their entries here");
    CHECK(owners(skell_object(2)) == 2 && owners(skell_object(3)) == 2, "held from the first read");
    steps(1);
    CHECK(!sk.built && log_has("still has this game's own Skell: it is asked to go first"), "the leftover first: %s",
          logged);
    steps(6);
    CHECK(!coop_actor(leftover_handle) || sk.built, "the leftover went");
    for (int i = 0; i < 8 && !sk.built; i++) steps(1);
    CHECK(sk.built == 1 && !sk.received_quiet, "one Skell built: %d (%d quiet updates)", sk.built, sk.received_quiet);
    steps(6);
    CHECK(sk.built == 1, "the second waits while the first loads: %d", sk.built);
    sk.loaded = 1;
    steps(2);
    CHECK(sk.built == 2 && coop_u64(skell_at(e2), 0x1c8) == skell_object(2) &&
          coop_u64(skell_at(e3), 0x1c8) == skell_object(3), "both Skells stand: %d", sk.built);
    CHECK(log_has("the Skell of station 2 stands in party entry") && log_has("the Skell of station 3 stands"),
          "the log: %s", logged);

    // a Skell whose object was read before its player had an entry here, and that sends nothing more (parked)
    put8(skell_object(3) + 0x1d8, 0);
    actor_gone(get32(entry_at(e3) + 0x10)), put32(entry_at(e3) + 0x10, 0);
    steps(2);
    CHECK(get8(skell_object(3) + 0x1d8) == e3 && coop_u64(skell_at(e3), 0x1c8) == skell_object(3),
          "a parked Skell read early gets its entry and stands: %u", get8(skell_object(3) + 0x1d8));

    // this game's Skell is destroyed: the others are told it is gone, and told again when it is back
    actor_gone(get32(entry_at(0) + 0x10));
    steps(1);
    CHECK(get16(o + 0x64) == 2 && log_has("this game's Skell is gone"), "gone: state %u", get16(o + 0x64));
    CHECK(get32(o + 0x1bb0) == 2, "the state it last posted follows to gone: %u", get32(o + 0x1bb0));
    put8(o + 0x218 + 0x3f9, 1);                         // the game marks the object's record as destroyed
    steps(3);
    CHECK(sk.states == 1 && get32(o + 0x1bb0) == 2, "told once: %d, posted %u", sk.states, get32(o + 0x1bb0));
    CHECK(get8(o + 0x218 + 0x3f9) == 1, "the destroyed byte is left alone while the Skell is gone");
    uint64_t again = skell_in(0, 0);
    steps(1);
    CHECK(get16(o + 0x64) == 5 && coop_u64(again, 0x1c8) == o && log_has("this game's Skell is back"),
          "back: state %u", get16(o + 0x64));
    CHECK(!get8(o + 0x218 + 0x3f9) && get32(o + 0x1bb0) == 5, "repaired: the object's destroyed byte is cleared (%u) "
          "and the posted state follows (%u)", get8(o + 0x218 + 0x3f9), get32(o + 0x1bb0));

    // the room ends: every object is let go
    coop_game_room(0, 0);
    steps(15);
    CHECK(!owners(o) && !owners(skell_object(2)) && !owners(skell_object(3)), "the Skells' objects after the end: "
          "%lld %lld %lld", (long long)owners(o), (long long)owners(skell_object(2)), (long long)owners(skell_object(3)));
    CHECK(blocks == had, "%d blocks left", blocks - had);
}

// This game's Skell is built again (the hangar, a repair, new gear): its object is given the record anew only when the
// receiver's own comparison would build the Skell again, not for values outside it that change in a fight.
static void skell_looks(void) {
    int had = blocks;
    memset(&sk, 0, sizeof sk);
    party_reset(0);
    sk.may_fly = 1;
    for (unsigned i = 0; i < 0x404; i++) sk.saved[i] = (uint8_t)(i * 7);
    skell_in(0, 0);
    players_room(2);
    uint64_t o = skell_object(0);
    memcpy((void *)(uintptr_t)(o + 0x23c), sk.saved + 0x24, 0x3d8);   // the creation gave it the record (main+0x443c34)
    steps(1);
    CHECK(!sk.looks, "a new object is not told again: %d", sk.looks);

    actor_gone(get32(entry_at(0) + 0x10)), skell_in(0, 0);   // built again, the same Skell
    steps(1);
    CHECK(!sk.looks && !log_has("looks different"), "the same Skell is not told: %d", sk.looks);
    sk.saved[0x10] ^= 0xff, sk.saved[0x3fd] ^= 0xff;         // outside what the receiver compares
    actor_gone(get32(entry_at(0) + 0x10)), skell_in(0, 0);
    steps(1);
    CHECK(!sk.looks, "values outside the comparison are not told: %d", sk.looks);

    static const unsigned changes[] = {0x100, 0x300, 0x370, 0x3f4, 0x3f7};   // parts, gear, colours, +0x3f4, +0x3f6
    for (unsigned i = 0; i < sizeof changes / sizeof *changes; i++) {
        sk.saved[changes[i]] ^= 0x5a;
        actor_gone(get32(entry_at(0) + 0x10)), skell_in(0, 0);
        steps(1);
        CHECK(sk.looks == (int)i + 1 && get8(o + 0x618) == i + 1 && !memcmp((void *)(uintptr_t)(o + 0x23c), sk.saved + 0x24, 0x3d8),
              "a change at +%#x is told once: %d", changes[i], sk.looks);
        steps(3);
        CHECK(sk.looks == (int)i + 1, "and not again: %d", sk.looks);
    }
    CHECK(log_has("this game's Skell looks different: the others are told"), "the log: %s", logged);

    coop_game_room(0, 0);
    steps(15);
    CHECK(!owners(o) && blocks == had, "after the end: %lld owners, %d blocks", (long long)owners(o), blocks - had);
}

// The game's receiver after it looked up an event record's actor (the call at main+0x4413fc): `handle` for that id, 0
// for none. The handle the game then reads.
static uint32_t event_to(uint64_t id, uint16_t event, uint32_t handle) {
    uint64_t record = GAME(SKELL_MODELS_AT) + 0x30000, frame = record + 0x100;
    put64(record, id), put16(record + 8, event), put16(record + 0xa, 6), put64(record + 0x10, 0);
    Cpu reader = {0};
    reader.x[19] = record, reader.x[29] = frame;
    put32(frame - 4, handle);
    rt_coop_skell_event(&reader);
    return get32(frame - 4);
}
static void event_arrives(uint64_t id, uint16_t event) { event_to(id, event, 0); }
static void riding_check(void) {
    int had = blocks;
    memset(&sk, 0, sizeof sk);
    party_reset(0);
    sk.may_fly = 1, sk.loaded = 1;
    skell_in(0, 0);
    players_room(1);
    arrives(2), read_player(2);
    steps(6);
    for (int i = 0; i < 12; i++) read_player(2), steps(3);
    unsigned e = (unsigned)entry_of(2);
    CHECK(e && coop_players_shown() == 4, "the other player stands: entry %u", e);
    parts_of(coop_actor(in_entry(e)), 0x1a8ab0);
    put32(coop_actor(in_entry(e)) + 0xd0, get32(coop_actor(in_entry(e)) + 0xd0) | 9);   // on foot, active

    // its game reports riding; a jump of its Skell comes before its copy stands, and is kept
    uint64_t o = skell_arrives(2);
    put64(o + 0x20, 0x1234567);
    read_skell(2);
    status(2, BOTH | STATUS_RIDES);
    event_arrives(0x1234567, 0x10), event_arrives(0x1234567, 0x29), event_arrives(0x7777, 0x10);
    // one more comes with an actor while those still wait: kept behind them, and the game is given none for it
    CHECK(!event_to(0x1234567, 0x2c, 0x10001), "a record behind kept ones goes to the game without an actor");
    steps(2);
    CHECK(sk.built == 1 && coop_u64(skell_at(e), 0x1c8) == o, "its Skell stands: %d", sk.built);
    CHECK(sk.posted == 3 && sk.events[0] == 0x10 && sk.events[1] == 0x29 && sk.events[2] == 0x2c,
          "the kept events, in order: %d %x %x %x", sk.posted, sk.events[0], sk.events[1], sk.events[2]);
    // nothing waits now: a record for the standing copy is the game's own
    CHECK(event_to(0x1234567, 0x10, 0x10001) == 0x10001, "a record for a standing copy keeps its actor");
    steps(2);
    CHECK(sk.posted == 3, "and is not kept: %d", sk.posted);
    uint64_t skell = skell_at(e), pilot = coop_actor(in_entry(e));
    CHECK(!get8(entry_at(e) + 0x16) && (get32(skell + 0xd0) & 8) && !(get32(pilot + 0xd0) & 1) && sk.pairs >= 1,
          "riding at once, both actors ready: byte %u, Skell %#x, pilot %#x, %d pairs", get8(entry_at(e) + 0x16),
          get32(skell + 0xd0), get32(pilot + 0xd0), sk.pairs);
    CHECK(!sk.boardings && log_has("stands on foot here while its player rides"), "no boarding routine: %d", sk.boardings);

    // it stays in the parked animation while ridden: woken after 120 updates, three times at most
    sk.animation = 0x2c;
    for (int i = 0; i < 125; i++) step(16);
    CHECK(sk.wakes == 1, "a parked ridden Skell is woken once: %d", sk.wakes);
    for (int i = 0; i < 500; i++) step(16);
    CHECK(sk.wakes == 3, "at most three times: %d", sk.wakes);
    sk.animation = 0;

    // its getting-out record comes before the status that says so: no boarding at once for a Skell that was ridden here
    put8(entry_at(e) + 0x16, 1);
    put32(skell + 0xd0, get32(skell + 0xd0) & ~8u), put32(pilot + 0xd0, get32(pilot + 0xd0) | 9);
    steps(5);
    CHECK(get8(entry_at(e) + 0x16) == 1 && !(get32(skell + 0xd0) & 8), "getting out is not undone at once: byte %u",
          get8(entry_at(e) + 0x16));
    steps(20);
    CHECK(!get8(entry_at(e) + 0x16) && (get32(skell + 0xd0) & 8), "ridden again after 2 s, as reported: byte %u",
          get8(entry_at(e) + 0x16));

    // it gets out: after 2 s, the character is the body again
    int pairs = sk.pairs;
    status(2, BOTH);
    steps(5);
    CHECK(sk.pairs == pairs && get8(entry_at(e) + 0x16) == 0, "the dismount record has its turn first");
    steps(20);
    CHECK(get8(entry_at(e) + 0x16) == 1 && (get32(pilot + 0xd0) & 8) && !(get32(skell + 0xd0) & 8), "on foot: %#x %#x",
          get32(pilot + 0xd0), get32(skell + 0xd0));

    // it boards again, and the Skell's part is busy: after 2 s the boarding's own routines, then the pair
    put8(skell + 0x368 + 0x20, 0);
    status(2, BOTH | STATUS_RIDES);
    steps(25);
    CHECK(sk.boardings >= 1 && sk.wakes >= 4 && !get8(entry_at(e) + 0x16) && (get32(skell + 0xd0) & 8),
          "boarding after a missed record: %d boardings, %d wakes", sk.boardings, sk.wakes);

    // the steps change nothing (the pilot stays aboard its character): 40 attempts, then none; new actors (a fast
    // travel) begin them again
    status(2, BOTH);
    steps(25);
    sk.stuck = 1;
    status(2, BOTH | STATUS_RIDES);
    steps(250);
    pairs = sk.pairs;
    steps(20);
    CHECK(pairs >= 40 && sk.pairs == pairs, "40 attempts, then no more: %d %d", pairs, sk.pairs);
    put32(skell + 0x130, get32(skell + 0x130) + 0x10000);
    steps(25);
    CHECK(sk.pairs > pairs, "a new Skell actor begins the attempts again: %d %d", pairs, sk.pairs);
    sk.stuck = 0;
    steps(25);
    CHECK(!get8(entry_at(e) + 0x16) && (get32(skell + 0xd0) & 8) && !(get32(pilot + 0xd0) & 1), "ridden: byte %u",
          get8(entry_at(e) + 0x16));

    // more than 48 records come before the copy can take them: the oldest go
    for (unsigned k = 0; k < 50; k++) event_arrives(0x1234567, (uint16_t)(0x100 + k));
    sk.posted = 0;
    steps(2);
    CHECK(sk.posted == 48 && sk.events[0] == 0x102 && log_has("2 older ones not kept"),
          "the newest 48 are posted: %d, first %x", sk.posted, sk.events[0]);
    // its owner reports it gone (destroyed): what was kept goes, nothing more is kept, and the repaired one gets none
    put16(o + 0x64, 9);
    event_arrives(0x1234567, 0x10), event_arrives(0x1234567, 0x29), event_arrives(0x1234567, 0x10);
    put16(o + 0x64, 2);
    event_arrives(0x1234567, 0x29);
    int posted = sk.posted;
    steps(2);
    CHECK(log_has("3 event records of station 2's Skell are dropped: its owner reports it gone"),
          "the kept records of a gone Skell are dropped");
    put16(o + 0x64, 9);
    steps(2);
    CHECK(sk.posted == posted, "none posted to the repaired Skell: %d %d", posted, sk.posted);

    // this game's own player boards: the status it sends says so
    put8(entry_at(0) + 0x15, 1);
    CHECK(!coop_players_rides(), "this game's player walks");
    put8(entry_at(0) + 0x16, 0);
    CHECK(coop_players_rides(), "this game's player rides");
    put8(entry_at(0) + 0x15, 0), put8(entry_at(0) + 0x16, 1);
    CHECK(coop_players_rides(), "an entry being built again keeps the answer from before");
    put8(entry_at(0) + 0x15, 1);
    CHECK(!coop_players_rides(), "settled again: on foot");

    coop_game_room(0, 0);
    steps(15);
    CHECK(blocks == had, "%d blocks left", blocks - had);
}

static void one_request(void) {         // the game asks for the character itself when its looks came with a read
    party_reset(0);
    players_room(1);
    uint64_t o = arrives(2);
    put8(GAME(QUEUE_AT) + 0x40, 1);     // the game is busy: ours waits
    steps(2);
    CHECK(!read_player(2), "the first read in a ready entry");
    put8(o + 0x1a5d, 1), come(3, o);
    put8(GAME(QUEUE_AT) + 0x40, 0);
    for (int i = 0; i < 10; i++) read_player(2), steps(1);
    CHECK(!party.built && coop_players_shown() == 4, "built %d more", party.built);

    // another scene: the game builds its own party again, and the player comes back into it
    put32(entry_at(3) + 0xc, 0), own_player();
    steps(40);
    CHECK(party.built == 1 && coop_players_shown() == 4 && holder(3) == o, "after a change of scene: %d", party.built);
    CHECK(party.own_made == 1 && coop_u64(coop_actor(in_entry(0)), 0x1c8) == object_at(OWN_OBJECT), "its own object");

    // records of a mission's own state stay here, the others leave
    uint64_t record = GAME(NOTES + 0x700);
    Cpu queue = {0};
    queue.x[3] = record, queue.x[0] = 9;
    put32(record, 0x20306);
    CHECK(!rt_coop_record_queue(&queue) && queue.x[0] == 9, "a battle record was kept");
    put32(record, 0x10207);
    CHECK(rt_coop_record_queue(&queue) && !queue.x[0], "a mission's record left");
    // the action pool's batches go to its publisher instead of the discard, with the pool and nothing else changed
    Cpu pool = {0};
    pool.x[0] = GAME(NOTES + 0x800), pool.x[19] = 77;
    publishes = 0;
    CHECK(rt_coop_record_publish(&pool) && publishes == 1 && published_pool == GAME(NOTES + 0x800) &&
          pool.x[0] == GAME(NOTES + 0x800) && pool.x[19] == 77, "the pool's publish: %u", publishes);
    pool.x[0] = 0;
    CHECK(!rt_coop_record_publish(&pool) && publishes == 1, "a pool of 0 was published");
    coop_game_room(0, 0);
    steps(15);
    CHECK(log_has("has ended after"), "%s", logged);
    queue.x[0] = 9;
    CHECK(!rt_coop_record_queue(&queue) && queue.x[0] == 9 && !read_player(2), "a hook answered after the session");
    pool.x[0] = GAME(NOTES + 0x800);
    CHECK(!rt_coop_record_publish(&pool) && publishes == 1, "the pool was published after the session");
}

static void other_looks(void) {
    party_reset(0);
    players_room(1);
    uint64_t o = arrives(2);
    for (int i = 0; i < 12; i++) read_player(2), steps(1);
    CHECK(party.built == 1 && coop_players_shown() == 4, "%s", logged);

    // this game's player: another character after a change of scene, then other gear, then another scene
    Cpu dress = {0};
    own_player(), steps(40);
    CHECK(!party.told_looks, "looks were told after a change of scene");
    put8(GAME(SAVE_AT + 0x200), 7);
    dress.x[0] = 1, rt_coop_player_dressed(&dress);     // a story member's gear
    own_player(), steps(40);
    CHECK(!party.told_looks, "a story member's gear was told as the player's");
    dress.x[0] = 0, rt_coop_player_dressed(&dress);
    steps(2);
    CHECK(!party.told_looks, "told before the character was built again");
    own_player(), steps(40);
    CHECK(party.told_looks == 1 && log_has("the others are told"), "told %d times", party.told_looks);
    own_player(), steps(40);
    CHECK(party.told_looks == 1, "told %d times", party.told_looks);

    // the other player: the game takes the character out, whose object goes first, and builds it again, all by itself
    for (int i = 0; i < 4; i++) read_player(2), steps(1);
    uint32_t old = in_entry(3);
    put8(data_at(3) + 0x100, 55), put8(o + 0x1a5d, (uint8_t)(get8(o + 0x1a5d) + 1));
    steps(1);
    put64(coop_actor(old) + 0x1c8, 0), put64(coop_actor(old) + 0x1d0, 0);
    steps(2);
    go(old);
    for (int i = 0; i < 6; i++) read_player(2), steps(1);
    CHECK(get8(data_at(3) + 0x100) == 55, "the player's new data were cleared");
    come(3, o);
    for (int i = 0; i < 10; i++) read_player(2), steps(1);
    CHECK(party.built == 1 && coop_players_shown() == 4 && holder(3) == o && in_entry(3) != old,
          "after other looks: %d built: %s", party.built, logged);

    // new looks while this game builds its party again: the game's own step waits until the entry is ready
    put32(entry_at(3) + 0xc, 0);
    CHECK(read_player(2), "a character for new looks was asked for into an empty world");
    place(3, 0);
    CHECK(read_player(2), "a character for new looks was asked for where somebody else stands");
    for (int i = 0; i < 40; i++) read_player(2), steps(1);
    CHECK(party.built == 2 && holder(3) == o && !read_player(2), "after it: %d built: %s", party.built, logged);
    coop_game_room(0, 0);
    steps(15);
    CHECK(log_has("has ended after"), "%s", logged);
}

static void ends_between_two_millis(void) {
    // the room ends and a millisecond passes between the update's reading of the clock and the end's: the end still
    // has its time, so the party is given back
    party_reset(0xe);
    players_room(1);
    arrives(2);
    for (int i = 0; i < 12; i++) read_player(2), steps(1);
    CHECK(coop_players_shown() == 4 && held == 8, "%s", logged);
    logged[0] = 0;
    tick_per_read = 1;
    coop_game_room(0, 0);
    steps(50);
    tick_per_read = 0;
    CHECK(!log_has("could not be given back in time") && !held && log_has("has ended after"), "given up at once: %s",
          logged);
}

static int game_sends(unsigned station, uint64_t backend) {    // the session's own send, as the game makes it
    uint64_t pieces = GAME(NOTES + 0x100), text = GAME(NOTES + 0x200), pair = GAME(NOTES);
    memcpy((void *)(uintptr_t)text, "abcdef", 6);
    put64(pieces, 1), put64(pieces + 8, text), put64(pieces + 16, text + 6);
    put64(pair, g.provider->record[station].object);
    return (int)rt_call(&cpu, get64(get64(backend) + 8 * 9), 3, backend, pair, pieces);
}
static void old_session_in_a_new_room(void) {
    // the room ends and starts again while the game still has the last play session: it says goodbye to the stations it
    // knew, where other players may be now, so none of that goes into the new room
    party_reset(0xe);
    players_room(1);
    arrives(2);
    for (int i = 0; i < 12; i++) read_player(2), steps(1);
    uint64_t backend = get64(GAME(SESSION + 0x108));
    CHECK(game_sends(2, backend) == 1, "a send while the room is up");
    coop_game_room(0, 0);
    unsigned count = sent_count;
    CHECK(!game_sends(2, backend) && sent_count == count, "a send with no room");
    coop_game_room(1, 1);
    member(2, 1);
    CHECK(!game_sends(2, backend) && sent_count == count, "a send into the room that started again");
    steps(50);
    CHECK(log_has("has ended after"), "the old session was not finished: %s", logged);
    // the new room's own play session sends again
    status(2, BOTH);
    steps(22);
    CHECK(g.state == RUNNING, "no new session: %s", logged);
    arrives(2);
    for (int i = 0; i < 12; i++) read_player(2), steps(1);
    CHECK(game_sends(2, get64(GAME(SESSION + 0x108))) == 1 && sent[sent_count - 1].station == 2, "the new session's send");
    coop_game_room(0, 0);
    steps(50);
}

static void left_in_a_move(void) {
    // the member is asked back, and a change of scene builds the party before the game's command for it runs: the
    // command is left out, and the entry keeps the one member it has
    party_reset(0xe);
    players_room(1);
    arrives(2);
    for (int i = 0; i < 12; i++) read_player(2), steps(1);
    CHECK(held == 8 && party.built == 1, "%s", logged);
    member(2, 0);
    for (int i = 0; i < 20 && !party.returned; i++) steps(1);
    CHECK(party.returned == 1 && !in_entry(3), "its member was not asked back: %s", logged);
    place(3, 0);
    uint32_t stands = in_entry(3);
    // the game's own command for that entry, after a fall, names another place: it runs
    uint64_t command = GAME(NOTES + 0x400);
    float elsewhere[3] = {1, 2, 3};
    for (unsigned k = 0; k < 3; k++) memcpy((void *)(uintptr_t)(command + 8 * k), &elsewhere[k], 4);
    put8(command + 0x30, 3);
    Cpu fall = {0};
    fall.x[0] = command;
    CHECK(!rt_coop_member_place(&fall), "the game's own command was left out");
    steps(12);
    CHECK(!held && in_entry(3) == stands && log_has("already stands there"), "placed twice: %s", logged);
    CHECK(!rt_coop_member_place(&fall), "a command was left out a second time");
    coop_game_room(0, 0);
    steps(50);
}

static void interrupted(void) {
    // the room ends while this game's player is away from the world for good: the record is put back, nobody is built
    uint8_t data[0x748];
    party_reset(0xe);
    memcpy(data, (void *)(uintptr_t)data_at(3), sizeof data);
    players_room(1);
    arrives(2);
    for (int i = 0; i < 12; i++) read_player(2), steps(1);
    CHECK(coop_players_shown() == 4, "%s", logged);
    world(0);
    coop_game_room(0, 0);
    steps(50);
    CHECK(held == 8 && !party.returned, "given back outside the world");
    steps(60);
    CHECK(log_has("could not be given back in time") && !held && !party.returned &&
          !memcmp(data, (void *)(uintptr_t)data_at(3), sizeof data) && log_has("has ended after"), "late: %s", logged);

    // back at the title: that party is gone, and the one a loaded save brings is not touched
    party_reset(0xe);
    players_room(1);
    arrives(2);
    for (int i = 0; i < 12; i++) read_player(2), steps(1);
    CHECK(coop_players_shown() == 4 && held == 8, "%s", logged);
    world(0);
    held = 0;                           // party_slots_reset
    actor_gone(in_entry(0)), put32(entry_at(0) + 0xc, 0), put32(entry_at(3) + 0xc, 0);
    put8(data_at(3) + 0x100, 99), put8(record_at(3) + 0x12, 2);
    coop_game_room(0, 0);
    steps(5);
    CHECK(get8(data_at(3) + 0x100) == 99 && get8(record_at(3) + 0x12) == 2 && !party.returned, "the next save's party");
    CHECK(!held && log_has("has ended after"), "the title: %s", logged);
}

// The station a record about the character in that entry goes to, when the game's own table says `table`.
static uint64_t record_goes(unsigned entry, uint64_t table) {
    Cpu c = {0};
    c.x[0] = table, c.x[1] = entry;
    rt_coop_record_station(&c);
    return c.x[0];
}

// ---- the owner's companions on another game
static void joined_room(unsigned self, unsigned others) {      // this game joins the host's room as `self`
    coop_game_room(1, self);
    for (unsigned s = 1; s <= 1 + others; s++)
        if (s != self) member(s, 1), status(s, BOTH);
    steps(40);
    put64(GAME(CTRL + 0x10f0), GAME(INTERFACE_AT));
    steps(1);
}
static uint64_t companion_arrives(unsigned station, unsigned entry) {   // the object of a companion of that game
    uint64_t o = GAME(OBJECTS_AT) + OBJECT_BYTES * (uint64_t)(8 + 4 * station + entry) + 0x20;
    memset((void *)(uintptr_t)(o - 0x20), 0, OBJECT_BYTES);
    put64(o, GAME(0x1c55b88)), put64(o + 8, o), put64(o + 0x10, o - 0x20), put64(o + 0x28, station);
    put8(o + 0x64, 1), put8(o + 0x1d8, (uint8_t)entry);
    return o;
}
static int read_object(uint64_t o) {
    Cpu reader = {0};
    reader.x[0] = o, reader.x[30] = GAME(0x3b00d8);
    return rt_coop_player_read(&reader);
}

static void companions(void) {
    static uint8_t before[0x1c000], after[0x1c000], data[4][0x748];
    int had = blocks;
    // two players: this game's own two story members go, the host's two companions stand in their entries
    party_reset(1u << 1 | 1u << 2);
    save_of(before);
    for (unsigned e = 1; e < 3; e++) memcpy(data[e], (void *)(uintptr_t)data_at(e), 0x748);
    joined_room(2, 1);
    CHECK(game.starts == 1 && party.own_made == 1, "joined: %s", logged);
    uint64_t c1 = companion_arrives(1, 1), c2 = companion_arrives(1, 2);
    CHECK(read_object(c1) && read_object(c2), "a companion's step was left in before it stands");
    uint64_t p1 = arrives(1);
    for (int i = 0; i < 14; i++) read_object(c1), read_object(c2), read_player(1), steps(3);
    CHECK(holder(1) == c1 && holder(2) == c2 && holder(3) == p1 && party.built == 3, "P2, C, C, P1: %d built: %s",
          party.built, logged);
    CHECK(held == 0xe && coop_players_shown() == 2, "held %#x, shown %#x", held, coop_players_shown());
    CHECK(log_has("the companion of station 1's entry 2 stands in party entry 2"), "%s", logged);
    CHECK(record_goes(1, ~0ull) == 1 && record_goes(2, 3) == 1 && record_goes(0, 2) == 2,
          "a hit on the host's companion does not go to the host");
    // a companion's object names a story member here: it is the companion's, not another player's
    CHECK(get8(c1 + 0x1d8) == 1 && get8(p1 + 0x1d8) == 3, "the entries the objects were told");
    // a behaviour's movement input is left out for a companion's copy, not for the other player or a Skell
    uint64_t copy_actor = coop_actor(in_entry(1)), player_actor = coop_actor(in_entry(3));
    {
        put8(copy_actor + 0xb4, 2), put8(player_actor + 0xb4, 2);
        Cpu move = {0};
        move.x[0] = copy_actor, move.x[1] = 5;
        CHECK(rt_coop_behaviour_move(&move) && !move.x[0], "a companion copy's movement input was handed over");
        move.x[0] = player_actor;
        CHECK(!rt_coop_behaviour_move(&move) && move.x[0] == player_actor,
              "the other player's movement input was left out");
        put8(copy_actor + 0xb4, 3), move.x[0] = copy_actor;
        CHECK(!rt_coop_behaviour_move(&move) && move.x[0] == copy_actor, "an actor of another type was left out");
        put8(copy_actor + 0xb4, 2);
        CHECK(coop_players_elsewhere(copy_actor) && coop_players_elsewhere(player_actor), "a character of another game's counts as ours");
        CHECK(!coop_players_elsewhere(coop_actor(in_entry(0))), "this game's player counts as another game's");
    }
    // another joiner's object that names an entry is no one's: only the owner has companions
    uint64_t stray = companion_arrives(3, 1);
    CHECK(read_object(stray) && owners(stray) == 1, "another joiner's companion was taken");

    // the Active Members screen closes: the save keeps this game's own members
    for (unsigned e = 1; e < 4; e++) put64(list_at(e), 0xbad0 + e);
    steps(1);
    save_of(after);
    CHECK(!memcmp(before, after, sizeof after), "a companion is in the save");

    // the room ends: this game's members come back, the save's list is as it was
    coop_game_room(0, 0);
    steps(30);
    CHECK(log_has("has ended after") && !held && !coop_players_shown(), "the end: %s", logged);
    {
        Cpu move = {0};
        move.x[0] = copy_actor;
        CHECK(!rt_coop_behaviour_move(&move) && move.x[0] == copy_actor,
              "a movement input was left out after the session");
        CHECK(!coop_players_elsewhere(copy_actor), "after the session a character counts as another game's");
    }
    CHECK(party.returned == 2 && !memcmp(data[1], (void *)(uintptr_t)data_at(1), 0x748) &&
          !memcmp(data[2], (void *)(uintptr_t)data_at(2), 0x748), "this game's members: %d back", party.returned);
    CHECK(!owners(c1) && !owners(c2) && !owners(p1), "an object is still held");
    save_of(after);
    CHECK(!memcmp(before, after, sizeof after), "the save's party list after it");
    CHECK(blocks == had, "%d blocks left", blocks - had);

    // three players: the owner holds entry 2 for the second joiner and shows one companion; here that companion keeps
    // entry 1 and the other joiner takes entry 2
    party_reset(1u << 1 | 1u << 2);
    joined_room(3, 2);
    c1 = companion_arrives(1, 1);
    read_object(c1);                    // the companion is seen first
    p1 = arrives(1);
    uint64_t p2 = arrives(2);
    for (int i = 0; i < 14; i++) read_object(c1), read_player(1), read_player(2), steps(3);
    CHECK(holder(1) == c1 && holder(2) == p2 && holder(3) == p1, "P3, C, P2, P1: %s", logged);
    CHECK(coop_players_shown() == 6, "shown %#x", coop_players_shown());

    // the owner leaves: its player and its companion go, this game's members come back
    member(1, 0);
    steps(30);
    CHECK(held == 4 && in_entry(1) && !holder(1) && in_entry(3) == 0 && holder(2) == p2, "the owner left: held %#x",
          held);
    coop_game_room(0, 0);
    steps(30);
    CHECK(log_has("has ended after") && !held, "the end: %s", logged);
}

static void owner_companions(void) {
    int had = blocks;
    party_reset(1u << 1 | 1u << 2);             // two companions; the joiner takes the empty last entry
    players_room(1);
    uint64_t p2 = arrives(2);
    for (int i = 0; i < 12; i++) read_player(2), steps(1);
    uint64_t c1 = object_at(COMPANION_OBJECT + 1), c2 = object_at(COMPANION_OBJECT + 2);
    CHECK(holder(3) == p2 && party.companions_made == 2 && holder(1) == c1 && holder(2) == c2, "shown: %s", logged);
    CHECK(get8(c1 + 0x1d8) == 1 && get8(c2 + 0x1d8) == 2 && owners(c1) == 2, "the companions' objects");
    CHECK(party.told_companion == 2 && !get8(c1 + 0x560) && !get8(c2 + 0x560), "their first data made a new version");
    int updates = party.updates;
    steps(1);
    CHECK(party.updates == updates + 3, "%d objects updated", party.updates - updates);

    // the main menu asks whether each member is free before it opens Active Members: the joiner's entry is, here
    Cpu menu = {0};
    menu.x[30] = GAME(0xf18f0), menu.x[0] = 0;
    CHECK(rt_coop_member_free(&menu) && menu.x[0] == 1, "the joiner's entry was not free on the owner");
    menu.x[30] = GAME(0xf1858), menu.x[0] = 7;
    CHECK(!rt_coop_member_free(&menu) && menu.x[0] == 7, "a companion's entry was answered");
    menu.x[30] = GAME(0x123456);
    CHECK(!rt_coop_member_free(&menu), "another caller was answered");
    // the screen refuses the joiner's entry as it refuses the avatar's: one call of the game's handler, as entry kind 1
    uint64_t at = GAME(0x118000);
    put8(at + 0x60 + 8 * 3, 2), put16(at + 0x9c, 3);
    Cpu press = {0};
    press.x[0] = at;
    CHECK(rt_coop_member_pick(&press) && party.presses == 1 && party.press_kind == 1 && get8(at + 0x60 + 24) == 2,
          "the joiner's entry: %d calls, kind %d", party.presses, party.press_kind);
    put16(at + 0x9c, 1);
    CHECK(!rt_coop_member_pick(&press) && party.presses == 1, "a companion's entry was refused");
    put16(at + 0x9c, 3), put16(at + 0x58, 1);
    CHECK(!rt_coop_member_pick(&press), "a press in the reserve list was refused");

    // Active Members: another member stands in entry 1, as one character built again
    go(in_entry(1)), steps(3);
    put8(data_at(1), 77);
    member_in(1), put8(data_at(1), 77);
    steps(3);
    CHECK(party.companions_made == 2 && party.told_companion == 3 && get8(c1 + 0x560) == 1 && holder(1) == c1,
          "the new member: %d made, %d told: %s", party.companions_made, party.told_companion, logged);
    // a change of scene: the same member, another character
    put32(entry_at(2) + 0xc, 0), steps(2);
    CHECK(owners(c2) == 2, "a companion's object went in a change of scene");
    member_in(2), steps(2);
    CHECK(holder(2) == c2 && party.told_companion == 3, "after the change of scene");
    // the member of entry 2 leaves the party
    go(in_entry(2)), steps(3);
    put8(record_at(2) + 0x12, 0);
    steps(2);
    CHECK(!owners(c2) && log_has("party entry 2 shows no companion"), "a member that left: %s", logged);

    coop_game_room(0, 0);
    steps(15);
    // the characters that the game removed took their network parts with them; the one that stays has none
    CHECK(log_has("has ended after") && !owners(c1) && !holder(1) && !coop_u64(coop_actor(in_entry(1)), 0x1d8),
          "the end: %s", logged);
    CHECK(blocks == had, "%d blocks left", blocks - had);

    // on a joiner, the owner stops showing a companion: the session lets go of its object, the member comes back
    party_reset(1u << 1 | 1u << 2);
    joined_room(2, 1);
    uint64_t c = companion_arrives(1, 1), p1 = arrives(1);
    for (int i = 0; i < 14; i++) read_object(c), read_player(1), steps(3);
    CHECK(holder(1) == c && holder(3) == p1, "shown: %s", logged);
    Cpu asked = {0};
    asked.x[30] = GAME(0xf18f0);
    CHECK(!rt_coop_member_free(&asked), "a joiner opened Active Members for the owner's party");
    CHECK(!rt_coop_member_pick(&asked), "a joiner's screen refused an entry");
    int returned = party.returned;
    control_release(&cpu, c - 0x20, 0);
    steps(20);
    CHECK(held == 8 && party.returned == returned + 1 && in_entry(1) && !holder(1) && !owners(c),
          "a companion no longer shown: held %#x: %s", held, logged);
    coop_game_room(0, 0);
    steps(30);
    CHECK(log_has("has ended after") && !held, "the end: %s", logged);
}

// ---- the owner's companions' Skells (11e)
static void owner_companion_skells(void) {
    int had = blocks;
    memset(&sk, 0, sizeof sk);
    party_reset(1u << 1 | 1u << 2);             // two companions: entry 1's has a Skell, entry 2's none
    sk.may_fly = 1, sk.loaded = 1;
    uint64_t first = skell_in(1, 0);
    players_room(1);
    steps(2);
    uint64_t k = object_at(COMPANION_SKELL + 1);
    CHECK(sk.companion_made == 1 && get8(k + 0x1d8) == 1 && coop_u64(first, 0x1c8) == k,
          "entry 1's companion's Skell: %d made: %s", sk.companion_made, logged);
    CHECK(sk.records == 1 && sk.record_from == data_at(1) + 0x348 && !get8(k + 0x618) && !get8(k + 0x622),
          "its member's record, without a new revision: %d records, revision %u", sk.records, get8(k + 0x618));
    CHECK(log_has("party entry 1's companion's Skell has its object (may fly: 1)"), "the log: %s", logged);
    put16(k + 0x64, 5);
    steps(1);
    CHECK(get32(k + 0x1bb0) == 5 && sk.companion_made == 1 && sk.records == 1, "the state it last posted follows: %u",
          get32(k + 0x1bb0));

    // the member's Skell is destroyed, and comes back
    actor_gone(get32(entry_at(1) + 0x10));
    steps(1);
    CHECK(get16(k + 0x64) == 2 && log_has("party entry 1's companion has no Skell"), "gone: state %u", get16(k + 0x64));
    steps(2);
    CHECK(sk.states == 1 && get32(k + 0x1bb0) == 2, "told once: %d", sk.states);
    uint64_t again = skell_in(1, 0);
    steps(1);
    CHECK(get16(k + 0x64) == 5 && coop_u64(again, 0x1c8) == k && log_has("party entry 1's companion has its Skell again"),
          "back: state %u", get16(k + 0x64));

    // its AI's events that the game posts to the Skell's queue alone (11f): those five calls are also published
    uint64_t component = again + 0x3a0;
    put64(again + 0x1d0, k - 0x20);         // the network part the game gave it
    sk.animation = 46;
    Cpu ai = {0};
    ai.x[0] = component, ai.x[1] = 0x29, ai.x[2] = 1, ai.x[30] = GAME(0x48060);
    rt_coop_skell_ai_event(&ai);
    CHECK(sk.published == 1 && sk.published_event == 0x29 && sk.published_payload == 1 && sk.published_animation == 46,
          "a take-off published: %d %#x %llu %u", sk.published, sk.published_event,
          (unsigned long long)sk.published_payload, sk.published_animation);
    ai.x[1] = 0x2c, ai.x[2] = 378, ai.x[30] = GAME(0x3c78a4);
    rt_coop_skell_ai_event(&ai);
    ai.x[1] = 1, ai.x[2] = 0, ai.x[30] = GAME(0x3c7ca8);
    rt_coop_skell_ai_event(&ai);
    CHECK(sk.published == 3 && sk.published_event == 1, "an Art start and a stop: %d", sk.published);
    ai.x[1] = 0x29, ai.x[30] = GAME(0x1f067c);      // a person's Skell: the game published it itself
    rt_coop_skell_ai_event(&ai);
    ai.x[1] = 0x17, ai.x[30] = GAME(0x48060);       // another event from that call
    rt_coop_skell_ai_event(&ai);
    ai.x[1] = 0x29, ai.x[0] = first + 0x3a0;        // the queue of a Skell that is not the companion's now
    rt_coop_skell_ai_event(&ai);
    put32(again + 0xd0, get32(again + 0xd0) | 1u << 6), ai.x[0] = component;    // a copy
    rt_coop_skell_ai_event(&ai);
    put32(again + 0xd0, get32(again + 0xd0) & ~(1u << 6));
    CHECK(sk.published == 3, "published only from the AI's calls to a companion's own Skell: %d", sk.published);
    // the companion boards: the owner reports it once its entry is settled
    CHECK(!coop_players_companions_ride(), "the companion walks");
    put8(entry_at(1) + 0x15, 0), put8(entry_at(1) + 0x16, 0);     // a companion's entry: the settled byte stays 0
    CHECK(coop_players_companions_ride() == 2u && log_has("party entry 1's companion rides its Skell"),
          "the companion rides: %#x", coop_players_companions_ride());
    uint32_t its_skell = get32(entry_at(1) + 0x10);
    put32(entry_at(1) + 0x10, 0);
    CHECK(!coop_players_companions_ride(), "no Skell in the entry: not riding");
    put32(entry_at(1) + 0x10, its_skell), put8(entry_at(1) + 0x16, 1);
    CHECK(!coop_players_companions_ride() && log_has("party entry 1's companion is on foot"), "on foot again");

    // another member stands in entry 1: its record, and this time a new revision
    go(in_entry(1)), steps(3);
    put8(data_at(1), 77);
    member_in(1), put8(data_at(1), 77);
    steps(3);
    CHECK(sk.records == 2 && get8(k + 0x618) == 1 && sk.companion_made == 1, "the new member's Skell: %d records, "
          "revision %u", sk.records, get8(k + 0x618));

    // the member leaves the party: its Skell's object goes with its own
    go(in_entry(1)), steps(3);
    put8(record_at(1) + 0x12, 0);
    steps(2);
    CHECK(!owners(k) && get16(k + 0x64) == 2 && log_has("party entry 1 shows no companion"), "a member that left: %lld: %s",
          (long long)owners(k), logged);

    coop_game_room(0, 0);
    steps(15);
    CHECK(log_has("has ended after"), "the end: %s", logged);
    CHECK(blocks == had, "%d blocks left", blocks - had);
}

static uint64_t companion_skell_arrives(unsigned station, unsigned entry) {
    uint64_t o = object_new(OTHER_COMPANION_SKELL + 4 * station + entry, 0);
    put64(o, GAME(0x1c553c8)), put64(o + 0x28, station), put8(o + 0x64, 1), put8(o + 0x1d8, (uint8_t)entry);
    return o;
}
static int read_skell_object(uint64_t o) {
    Cpu reader = {0};
    reader.x[0] = o;
    return rt_coop_skell_read(&reader);
}
static void joiner_companion_skells(void) {
    int had = blocks;
    memset(&sk, 0, sizeof sk);
    party_reset(1u << 1 | 1u << 2);
    sk.loaded = 1;
    joined_room(2, 2);
    uint64_t c = companion_arrives(1, 1), p1 = arrives(1);
    for (int i = 0; i < 14; i++) read_object(c), read_player(1), steps(3);
    CHECK(holder(1) == c, "the owner's companion stands in entry 1: %s", logged);
    (void)p1;
    // its Skell's object: held from the first read, built in the companion's entry
    uint64_t k = companion_skell_arrives(1, 1);
    CHECK(!read_skell_object(k) && owners(k) == 2, "held: %lld", (long long)owners(k));
    CHECK(log_has("the Skell of station 1's entry 1 has its object here"), "the log: %s", logged);
    for (int i = 0; i < 12 && !(skell_at(1) && coop_u64(skell_at(1), 0x1c8) == k); i++) steps(1);
    steps(1);
    CHECK(skell_at(1) && coop_u64(skell_at(1), 0x1c8) == k && log_has("the Skell of station 1's entry 1 stands in party "
          "entry 1"), "built: %s", logged);
    // a behaviour request that names the target the copy has: its set-target call is left out (11f)
    uint64_t copy = skell_at(1), target = GAME(SKELL_MODELS_AT) + 0x31000;
    put32(copy + 0x138, 0x80020011), put32(target, 0x80020011);
    Cpu set = {0};
    set.x[0] = copy, set.x[1] = target, set.x[30] = GAME(0x441c24);
    CHECK(rt_coop_skell_copy_target(&set) && !set.x[0], "the same target: left out");
    put32(target, 0x80020012), set.x[0] = copy;
    CHECK(!rt_coop_skell_copy_target(&set), "another target is set");
    put32(target, 0x80020011), set.x[30] = GAME(0x44149c + 4);
    CHECK(!rt_coop_skell_copy_target(&set), "another caller");
    // the owner reports its companion riding: the entry here follows (11f)
    uint64_t pilot = coop_actor(in_entry(1));
    parts_of(pilot, 0x1a8ab0);
    put32(pilot + 0xd0, get32(pilot + 0xd0) | 9);
    status(1, BOTH | 1u << (STATUS_COMPANIONS + 1));
    steps(3);
    CHECK(!get8(entry_at(1) + 0x16) && (get32(copy + 0xd0) & 8) && log_has("stands on foot here while its companion "
          "rides"), "the companion rides here: byte %u: %s", get8(entry_at(1) + 0x16), logged);
    status(1, BOTH);
    steps(30);
    CHECK(get8(entry_at(1) + 0x16) == 1 && log_has("(station 1's entry 1): its companion walks"), "and gets out: %s",
          logged);
    // a read after the game named another entry in it keeps the same object
    put8(k + 0x1d8, 3);
    CHECK(!read_skell_object(k) && owners(k) == 2 && get8(k + 0x1d8) == 1, "read again: entry %u", get8(k + 0x1d8));
    // another joiner's object that names an entry is no one's
    uint64_t stray = companion_skell_arrives(3, 1);
    CHECK(!read_skell_object(stray) && owners(stray) == 1, "another joiner's companion's Skell was taken");
    // the owner lets go of it: only ours is left, and it goes
    control_release(&cpu, k - 0x20, 0);
    steps(2);
    CHECK(!owners(k) && log_has("the Skell of station 1's entry 1 is no longer shown by its owner"), "let go: %lld: %s",
          (long long)owners(k), logged);
    coop_game_room(0, 0);
    steps(30);
    CHECK(log_has("has ended after"), "the end: %s", logged);
    CHECK(blocks == had, "%d blocks left", blocks - had);
}

// The owner's clock and weather: the owner sends them to every other game in the session, again when they change and
// once a second; the others take them only from the owner, only once their player stands in the world, with the game's
// own routines, and only what differs.
// The range (9c): the owner's place in its world message, a joiner out of range past RANGE_FAR or in another zone, in
// range again below RANGE_NEAR, and its return.
static void map_travel(uint32_t id, uint32_t from);
static void owner_says(uint32_t sequence, uint32_t zone, float x, float z) {
    uint8_t f[20] = {30, 2, 5, 0};      // 09:00, weather 5
    float p[3] = {x, 7, z};
    memcpy(f + 4, &zone, 4), memcpy(f + 8, p, 12);
    world_message(1, TYPE_WORLD, sequence, f, sizeof f);
}
static void range(void) {
    // the owner sends its place with its clock and weather while it stands in the world
    party_reset(0);
    memset(&warp, 0, sizeof warp);
    warp.there = 1, warp.zone = 1501, warp.p[0] = 10, warp.p[2] = 20;
    players_room(2);
    steps(11);
    int w = sent_world_type(2, TYPE_WORLD);
    uint32_t z = 0;
    float p[3] = {0};
    if (w) memcpy(&z, sent[w - 1].bytes + HEADER + 4, 4), memcpy(p, sent[w - 1].bytes + HEADER + 8, 12);
    CHECK(w && sent[w - 1].size == HEADER + 21 && z == 1501 && p[0] == 10 && p[2] == 20, "the owner's place was not sent");
    CHECK(coop_game_range() == COOP_RANGE_NONE && !coop_game_return(), "the owner has a range");
    // the owner's fast travel: until its load has taken its world down and it stands again, its world message has no
    // place (it still reads the place it left)
    map_travel(7, 0x562bd0), steps(12);
    w = sent_world_type(2, TYPE_WORLD);
    CHECK(w && sent[w - 1].size == HEADER + 5, "the owner's place was sent before its travel's load");
    world(0), steps(12);
    warp.zone = 1101, warp.p[0] = 50;
    world(1), steps(40);
    w = sent_world_type(2, TYPE_WORLD);
    if (w) memcpy(&z, sent[w - 1].bytes + HEADER + 4, 4), memcpy(p, sent[w - 1].bytes + HEADER + 8, 12);
    CHECK(w && sent[w - 1].size == HEADER + 21 && z == 1101 && p[0] == 50, "the owner's place after its travel's load");
    CHECK(menu_row && menu_row->shown && !menu_row->shown(), "the owner's Online list shows the row");
    // a fast travel the game did not carry out (no load comes): the place is left out for 15 s, then sent again
    map_travel(8, 0x562bd0), steps(140);
    w = sent_world_type(2, TYPE_WORLD);
    CHECK(w && sent[w - 1].size == HEADER + 5, "the owner's place was sent 14 s into a travel without a load");
    logged[0] = 0, steps(22);
    w = sent_world_type(2, TYPE_WORLD);
    CHECK(w && sent[w - 1].size == HEADER + 21 && log_has("fast travel made no load in 15 s"),
          "the owner's place stayed out after a travel without a load");
    // a session that ends during the owner's fast travel: the next one sends its place from the start
    map_travel(9, 0x562bd0), steps(12);
    w = sent_world_type(2, TYPE_WORLD);
    CHECK(w && sent[w - 1].size == HEADER + 5, "the owner's place was sent before its second travel's load");
    coop_game_room(0, 0);
    steps(30);
    sent_count = 0;
    players_room(2);
    steps(11);
    w = sent_world_type(2, TYPE_WORLD);
    CHECK(w && sent[w - 1].size == HEADER + 21, "a travel of the last session kept the owner's place out of this one");
    coop_game_room(0, 0);
    steps(30);
    CHECK(!menu_row->shown(), "the Online list shows the row after the session");

    // a joiner
    party_reset(0);
    memset(&warp, 0, sizeof warp);
    warp.there = 1, warp.zone = 1501;
    toasts = 0;
    joined_room(2, 2);
    steps(3);
    CHECK(coop_game_range() == COOP_RANGE_NONE, "a range before the owner's place");
    CHECK(menu_row->shown() && !menu_row->enabled(), "the joined game's row: shown %d", menu_row->shown());
    CHECK(log_has("the co-op update runs, screen mode 0"), "the screen mode was not logged: %s", logged);
    owner_says(1, 1501, 150, 0), steps(2);
    CHECK(coop_game_range() == COOP_RANGE_NEAR && !toasts && !coop_game_return(), "150 m: %d", coop_game_range());
    CHECK(menu_row && !menu_row->enabled(), "the menu row was enabled in range");
    owner_says(2, 1501, 0, 199), steps(2);
    CHECK(coop_game_range() == COOP_RANGE_NEAR && !toasts, "199 m was out of range");
    owner_says(3, 1501, 0, 201), steps(2);
    CHECK(coop_game_range() == COOP_RANGE_FAR && toasts == 1 && !strcmp(toast, "You are far from the squad leader."),
          "201 m: range %d, %d toasts", coop_game_range(), toasts);
    CHECK(menu_row && !strcmp(menu_row->label, "Return to Squad Leader") && menu_row->shown() && menu_row->enabled() &&
          menu_row->choose, "the menu row out of range");
    owner_says(4, 1501, 160, 0), steps(2);
    CHECK(coop_game_range() == COOP_RANGE_FAR && toasts == 1, "160 m was in range again");
    owner_says(5, 1501, 300, 0), steps(2);
    CHECK(toasts == 1, "a second toast while out of range");
    owner_says(6, 1501, 149, 0), steps(2);
    CHECK(coop_game_range() == COOP_RANGE_NEAR && log_has("in the owner's range again (149 m)"), "149 m: %s", logged);
    owner_says(7, 1301, 0, 0), steps(2);
    CHECK(coop_game_range() == COOP_RANGE_FAR && toasts == 2, "another zone was in range");
    owner_says(6, 1501, 0, 0), steps(2);
    CHECK(coop_game_range() == COOP_RANGE_FAR, "an older place was taken");
    // the return: to the owner's last place, once
    world(0), steps(2);
    CHECK(coop_game_range() == COOP_RANGE_NONE && !coop_game_return(), "a range out of the world");
    world(1), steps(25);                // the player stands in the world again (SETTLE_MS)
    owner_says(8, 1301, -500, 40), steps(2);
    CHECK(coop_game_range() == COOP_RANGE_FAR, "the range back in the world: %d", coop_game_range());
    warp.refuse = 1;
    menu_row->choose();                 // as the menu's press
    CHECK(atomic_load(&return_asked) && log_has("Return to Squad Leader pressed, screen mode 0"),
          "the press asked for no return");
    steps(2);
    CHECK(!warp.requests, "a refused travel was counted");
    warp.refuse = 0;                    // asked for again at the next update, without another press
    steps(2);
    CHECK(warp.requests == 1 && warp.asked_zone == 1301 && warp.asked_p[0] == -500 && warp.asked_p[2] == 40 &&
          log_has("returns to the owner, zone 1301 at -500.0 7.0 40.0, screen mode 0"), "the return: %d requests: %s", warp.requests,
          logged);
    steps(5);
    CHECK(warp.requests == 1, "the return was made twice");
    // the owner leaves the world (its message carries no place): no range and no return until it stands again; the
    // notice is not given a second time for the same absence
    warp.zone = 1301, warp.p[0] = -500, warp.p[2] = 40;
    owner_says(9, 1301, -500, 500), steps(2);
    CHECK(coop_game_range() == COOP_RANGE_FAR && toasts == 2, "out of range before the owner left the world");
    world_says(1, 10, 540, 5), steps(2);
    CHECK(coop_game_range() == COOP_RANGE_NONE && !menu_row->enabled() && !coop_game_return(),
          "a range with the owner out of the world: %d", coop_game_range());
    owner_says(11, 1301, -500, 500), steps(2);
    CHECK(coop_game_range() == COOP_RANGE_FAR && toasts == 2, "the range with the owner back: %d, %d toasts",
          coop_game_range(), toasts);
    // a return is asked for as the owner fast travels: this game follows the travel, and makes no return to the place
    // the owner had before it
    unsigned returns = warp.requests;
    uint8_t id[4] = {42, 0, 0, 0};
    warp.refuse = 1;
    menu_row->choose();
    world_message(1, TYPE_TRAVEL, 30, id, 4), steps(3);
    CHECK(coop_game_range() == COOP_RANGE_NONE && !menu_row->enabled(), "a range while a fast travel waits: %d",
          coop_game_range());
    warp.refuse = 0, steps(3);
    CHECK(warp.skips == 1 && warp.requests == returns && !atomic_load(&return_asked) &&
          coop_game_range() == COOP_RANGE_NONE, "the return after the owner's fast travel: %d skips, %d requests",
          warp.skips, warp.requests - returns);
    // this game arrives first: the owner's place from before the travel is not compared, in whatever zone it is
    warp.zone = 1101, warp.p[0] = 0, warp.p[2] = 0;
    steps(5);
    CHECK(coop_game_range() == COOP_RANGE_NONE && toasts == 2, "the owner's old place was compared after the travel");
    owner_says(12, 1101, 10, 10), steps(2);
    CHECK(coop_game_range() == COOP_RANGE_NEAR && toasts == 2, "the range after the travel: %d", coop_game_range());
    coop_game_room(0, 0);
    steps(30);
    CHECK(coop_game_range() == COOP_RANGE_NONE, "a range after the room");

    // joining from another place: the owner's place comes with its clock while the join's travel still waits; no
    // notice and no row for where this game stood before it joined
    party_reset(0);
    memset(&warp, 0, sizeof warp);
    warp.there = 1, warp.zone = 1501, warp.refuse = 1;
    toasts = 0;
    joined_room(2, 1);
    uint8_t place[20];
    uint32_t zone = 1301;
    float there[4] = {100, 5, -200, 90};
    memcpy(place, &zone, 4), memcpy(place + 4, there, 16);
    world_message(1, TYPE_PLACE, 5, place, sizeof place);
    owner_says(6, 1301, 100, -200), steps(5);
    CHECK(coop_game_range() == COOP_RANGE_NONE && !toasts && !menu_row->enabled() && !warp.requests,
          "the range was judged before the join's travel: %d, %d toasts", coop_game_range(), toasts);
    warp.refuse = 0, warp.pending = 1, warp.load = 1, steps(2);
    CHECK(warp.requests == 1 && warp.asked_zone == 1301 && coop_game_range() == COOP_RANGE_NONE && !toasts,
          "the join's travel: %d requests, range %d", warp.requests, coop_game_range());
    // its request waits for its frame, then its map jump loads: the game still reads the place it joined from, in
    // another zone, and moves 3 m there before the load, while the owner's place comes again
    owner_says(7, 1301, 100, -200), steps(3);
    warp.pending = 0, warp.p[0] += 3, steps(3);
    CHECK(coop_game_range() == COOP_RANGE_NONE && !toasts && !menu_row->enabled(),
          "the range was judged before the join's load: %d, %d toasts", coop_game_range(), toasts);
    world(0), steps(5);
    warp.zone = 1301, warp.p[0] = 100, warp.p[2] = -200;
    CHECK(coop_game_range() == COOP_RANGE_NONE && !toasts, "a range during the join's load");
    world(1), owner_says(8, 1301, 100, -200), steps(25);
    CHECK(coop_game_range() == COOP_RANGE_NEAR && !toasts, "the range after the join's travel: %d", coop_game_range());
    // a travel within the zone has no load: the range is judged once it is made
    owner_says(9, 1301, 400, -200), steps(2);
    CHECK(coop_game_range() == COOP_RANGE_FAR && toasts == 1, "300 m away: %d", coop_game_range());
    warp.load = 0, warp.pending = 1, menu_row->choose(), steps(2);
    CHECK(warp.requests == 2 && coop_game_range() == COOP_RANGE_NONE, "the return: %d requests, range %d",
          warp.requests, coop_game_range());
    warp.pending = 0, warp.p[0] = 400, steps(2);       // the frame makes the move
    CHECK(coop_game_range() == COOP_RANGE_NEAR && toasts == 1, "the range after a return within the zone: %d",
          coop_game_range());
    // a return whose frame makes no move: the hold ends with the frame, and the game is still out of range
    owner_says(10, 1301, 800, -200), steps(2);
    CHECK(coop_game_range() == COOP_RANGE_FAR && toasts == 2, "400 m away: %d", coop_game_range());
    warp.none = 1, warp.pending = 1, menu_row->choose(), steps(2);
    CHECK(warp.requests == 3 && coop_game_range() == COOP_RANGE_NONE, "the second return: %d requests, range %d",
          warp.requests, coop_game_range());
    warp.pending = 0, steps(2);
    CHECK(coop_game_range() == COOP_RANGE_FAR && toasts == 2, "a return that made no move held the range: %d",
          coop_game_range());
    // a return that is a load which never comes: no range for 15 s, then it is judged again
    warp.none = 0, warp.load = 1, warp.pending = 1, menu_row->choose(), steps(2);
    warp.pending = 0, steps(140);
    CHECK(warp.requests == 4 && coop_game_range() == COOP_RANGE_NONE, "a range 14 s into a load that has not come: %d",
          coop_game_range());
    logged[0] = 0, steps(12);
    CHECK(coop_game_range() == COOP_RANGE_FAR && toasts == 2 && log_has("travel made no load in 15 s"),
          "a load that never came held the range: %d", coop_game_range());
    // a load that comes within that time ends the hold as before
    logged[0] = 0, warp.pending = 1, menu_row->choose(), steps(2);
    warp.pending = 0, steps(50), world(0), steps(120);
    CHECK(coop_game_range() == COOP_RANGE_NONE && !log_has("travel made no load in 15 s"), "a range during a long load");
    warp.p[0] = 800, world(1), steps(25);
    CHECK(coop_game_range() == COOP_RANGE_NEAR, "the range after a long load: %d", coop_game_range());
    coop_game_room(0, 0);
    steps(30);
    CHECK(!menu_row->shown() && !menu_row->enabled(), "the row after the joined game left the room");
}

static void world_state(void) {
    party_reset(0);
    memset(&sky, 0, sizeof sky);
    sky_is(8 * 60 + 30, 5);
    players_room(2);
    unsigned two = sent_world(2), three = sent_world(3);
    CHECK(two && three, "the owner sent no clock and weather: %u, %u", two, three);
    int w = 0;
    for (unsigned i = sent_count; i-- > 0 && !w;)
        if (sent[i].station == 3 && sent[i].bytes[0] == DOMAIN_WORLD) w = (int)i + 1;
    CHECK(w && sent[w - 1].bytes[HEADER] == (510 & 0xff) && sent[w - 1].bytes[HEADER + 1] == 510 >> 8 &&
          sent[w - 1].bytes[HEADER + 2] == 5 && !sent[w - 1].bytes[HEADER + 3], "what the owner sent");
    steps(5);
    CHECK(sent_world(2) == two, "sent again before a second");
    steps(6);
    CHECK(sent_world(2) == two + 1 && sent_world(3) == three + 1, "not sent again after a second");
    sky_is(8 * 60 + 31, 5), steps(1);
    CHECK(sent_world(2) == two + 1, "a clock that runs on was sent at once");
    sky_is(8 * 60 + 31, 9), steps(1);
    CHECK(sent_world(2) == two + 2 && sent_world(3) == three + 2, "a new weather was not sent at once");
    sky_is(20 * 60, 9), steps(1);
    CHECK(sent_world(2) == two + 3, "a jump of the clock was not sent at once");
    // the owner's world goes down (a load, a game over): counted once each time, and sent at once
    w = last_world(2);
    CHECK(w && !sent[w - 1].bytes[HEADER + 4], "a world that has not gone down: %u", sent[w - 1].bytes[HEADER + 4]);
    world(0), steps(1);
    w = last_world(2);
    CHECK(sent_world(2) == two + 4 && sent[w - 1].bytes[HEADER + 4] == 1 && sent_world(3) == three + 4,
          "the owner's world went down: %u", sent[w - 1].bytes[HEADER + 4]);
    steps(12);
    w = last_world(2);
    CHECK(sent[w - 1].bytes[HEADER + 4] == 1, "counted again while down: %u", sent[w - 1].bytes[HEADER + 4]);
    world(1), steps(25), world(0), steps(1);
    w = last_world(3);
    CHECK(sent[w - 1].bytes[HEADER + 4] == 2, "down a second time: %u", sent[w - 1].bytes[HEADER + 4]);
    world(1), steps(25);
    world_says(2, 99, 100, 1), steps(2);
    CHECK(!sky.clock_sets && !sky.weather_sets && sky_minute() == 20 * 60, "the owner took another game's clock");
    CHECK(!sky.clock_sets && !sky.weather_sets, "the owner set its own clock or weather");
    coop_game_room(0, 0);
    steps(30);
    unsigned after = sent_world(2);
    steps(20);
    CHECK(sent_world(2) == after, "sent after the room ended");

    // a joiner, beside another joiner at station 3
    party_reset(0);
    memset(&sky, 0, sizeof sky);
    sky_is(20 * 60, 3);
    joined_room(2, 2);
    CHECK(!sent_world(1) && !sent_world(3), "a joiner sent a clock and weather");
    world_says(3, 5, 6 * 60, 7), steps(2);
    CHECK(!sky.clock_sets && !sky.weather_sets, "a joiner took the clock and weather of another joiner");
    world(0);
    world_says(1, 5, 8 * 60 + 30, 5), steps(3);
    CHECK(!sky.clock_sets && !sky.weather_sets, "set while the player was not in the world");
    world(1), steps(25);
    CHECK(sky_minute() == 8 * 60 + 30 && sky_weather() == 5 && sky.clock_sets == 1 && sky.weather_sets == 1,
          "the owner's clock and weather: %02u:%02u weather %u, %d and %d sets: %s", sky_minute() / 60,
          sky_minute() % 60, sky_weather(), sky.clock_sets, sky.weather_sets, logged);
    CHECK(log_has("takes the owner's clock weather (08:30, weather 5)"), "%s", logged);
    world_says(1, 6, 8 * 60 + 31, 5), steps(12);
    CHECK(sky.clock_sets == 1, "a clock a minute apart was set");
    world_says(1, 4, 23 * 60, 2), steps(12);
    CHECK(sky.clock_sets == 1 && sky.weather_sets == 1 && sky_weather() == 5, "an older message was taken");
    world_says(1, 7, 23 * 60 + 59, 0), steps(12);
    CHECK(sky.clock_sets == 2 && sky.weather_sets == 1 && sky_minute() == 23 * 60 + 59, "the clock round midnight, or "
          "a weather of none: %d, %d", sky.clock_sets, sky.weather_sets);
    world_says(1, 8, 0, 2), steps(12);
    CHECK(sky.clock_sets == 2, "a minute past midnight was set");
    // the game does not take it (as during a load): tried again once a second, not every update
    sky.refuse = 1;
    world_says(1, 9, 12 * 60, 4), steps(1);
    int sets = sky.weather_sets;
    steps(5);
    CHECK(sky.weather_sets == sets, "tried again within a second: %d", sky.weather_sets - sets);
    steps(6);
    CHECK(sky.weather_sets == sets + 1, "not tried again after a second");
    sky.refuse = 0, steps(11);
    CHECK(sky_minute() == 12 * 60 && sky_weather() == 4, "taken at last");
    // the owner's world goes down: its rows of this game's player are gone with it, and the count left goes, by the
    // game's own change, not published; the first count heard, the same count again and a player in none change nothing
    {
        uint64_t me = coop_actor(get32(GAME(0x1df58d0) + 0xc));
        CHECK(me != 0, "no player to count battles on");
        put32(me + 0x2c0, 2), counted = 0;
        world_downs(1, 11, 12 * 60, 4, 3), steps(2);
        CHECK(counted == 0 && get32(me + 0x2c0) == 2, "the first count heard took the battles");
        world_downs(1, 12, 12 * 60, 4, 4), steps(2);
        CHECK(counted == 1 && counted_by == -2 && !counted_published && !get32(me + 0x2c0) &&
              log_has("left the owner's battles: the owner's world went down (2)"), "the battles after the owner's "
              "world went down: %u %d %u", counted, counted_by, get32(me + 0x2c0));
        put32(me + 0x2c0, 1);
        world_downs(1, 13, 12 * 60, 4, 4), world_says(1, 14, 12 * 60, 4), steps(2);
        CHECK(counted == 1 && get32(me + 0x2c0) == 1, "the same count, or none, took the battles");
        world(0), world_downs(1, 15, 12 * 60, 4, 5), steps(3);
        CHECK(counted == 1, "taken while this game's player was not in the world");
        world(1), steps(25);
        CHECK(counted == 2 && !get32(me + 0x2c0), "not taken once the player stood again: %u", counted);
        world_downs(1, 16, 12 * 60, 4, 6), steps(2);
        CHECK(counted == 2, "a player in no battle was counted");
        // with the owner's place in the message the count is the byte after it (21 bytes): the place is taken as
        // the place, never as a count, and a message with a place and no count (20 bytes) changes nothing
        {
            uint8_t f[21] = {(uint8_t)(12 * 60), (uint8_t)(12 * 60 >> 8), 4, 0};
            uint32_t zone = 1501;
            float at[3] = {10, 7, 20};
            memcpy(f + 4, &zone, 4), memcpy(f + 8, at, 12);
            put32(me + 0x2c0, 1);
            f[20] = 6, world_message(1, TYPE_WORLD, 17, f, 21), steps(2);
            CHECK(counted == 2 && get32(me + 0x2c0) == 1, "a place beside the same count took the battles");
            world_message(1, TYPE_WORLD, 18, f, 20), steps(2);
            CHECK(counted == 2 && get32(me + 0x2c0) == 1, "a place without a count took the battles");
            f[20] = 7, world_message(1, TYPE_WORLD, 19, f, 21), steps(2);
            CHECK(counted == 3 && !get32(me + 0x2c0), "the count after the owner's place was not taken: %u", counted);
            world_says(1, 20, 12 * 60, 4), steps(2);
        }
        // the copies here of the owner's party (its player in entry 3 with a Skell, a companion in entry 1) leave the
        // owner's battles with this game's player; an empty entry is left alone
        {
            uint64_t ally = place(1, 0), boss = place(3, 0), skell;
            put32(entry_at(3) + 0x10, actor_new(&skell));
            put32(me + 0x2c0, 1), put32(ally + 0x2c0, 1), put32(boss + 0x2c0, 2), put32(skell + 0x2c0, 1);
            unsigned before = counted;
            world_downs(1, 21, 12 * 60, 4, 8), steps(2);
            CHECK(counted == before + 4 && !get32(me + 0x2c0) && !get32(ally + 0x2c0) && !get32(boss + 0x2c0) &&
                  !get32(skell + 0x2c0) && !counted_published &&
                  log_has("the copies here of the owner's party left its battles: the owner's world went down (4)"),
                  "the owner's party's copies after its world went down: %u calls, %u %u %u", counted - before,
                  get32(ally + 0x2c0), get32(boss + 0x2c0), get32(skell + 0x2c0));
            world_downs(1, 22, 12 * 60, 4, 9), steps(2);
            CHECK(counted == before + 4, "copies in no battle were counted");
            put32(entry_at(1) + 0xc, 0), put32(entry_at(3) + 0xc, 0), put32(entry_at(3) + 0x10, 0);
            counted = before;
        }
        // a record's change of this game's player's count (main+0x441550): as the game makes it; after this game's
        // world went down and its player came back with fewer, as many releases as it lost change nothing, and none
        // takes the count below 0; another caller and another actor are left as they are
        Cpu change = {0};
        change.x[0] = me, change.x[30] = GAME(0x441554);
        put32(me + 0x2c0, 1), steps(1);
        change.x[2] = (uint32_t)-1, rt_coop_enemy_counted(&change);
        CHECK((int32_t)change.x[2] == -1, "a release in a battle was changed: %d", (int32_t)change.x[2]);
        put32(me + 0x2c0, 2), steps(1);
        world(0), steps(2), put32(me + 0x2c0, 0), world(1), steps(25);
        CHECK(log_has("built again in 2 of the owner's battles"), "the player built again: %s", logged);
        change.x[2] = 1, rt_coop_enemy_counted(&change);
        CHECK(change.x[2] == 1, "a new battle's row was changed");
        put32(me + 0x2c0, 1);
        int32_t made[4];
        for (int i = 0; i < 4; i++) {
            change.x[2] = (uint32_t)-1, rt_coop_enemy_counted(&change);
            made[i] = (int32_t)change.x[2];
            put32(me + 0x2c0, get32(me + 0x2c0) + (uint32_t)made[i]);
        }
        CHECK(made[0] == 0 && made[1] == 0 && made[2] == -1 && made[3] == 0 && !get32(me + 0x2c0),
              "the releases after the player was built again: %d %d %d %d", made[0], made[1], made[2], made[3]);
        put32(me + 0x2c0, 0);
        change.x[2] = (uint32_t)-1, change.x[30] = GAME(0x441000), rt_coop_enemy_counted(&change);
        CHECK((int32_t)change.x[2] == -1, "another caller's change was changed");
        change.x[30] = GAME(0x441554), change.x[0] = me + 0x1000, rt_coop_enemy_counted(&change);
        CHECK((int32_t)change.x[2] == -1, "another actor's change was changed");
        // the owner's world going down also forgets the rows the old character had
        change.x[0] = me, put32(me + 0x2c0, 1), steps(1);
        world(0), steps(2), put32(me + 0x2c0, 0), world(1), steps(25);
        world_downs(1, 23, 12 * 60, 4, 10), steps(2);
        put32(me + 0x2c0, 1);
        change.x[2] = (uint32_t)-1, rt_coop_enemy_counted(&change);
        CHECK((int32_t)change.x[2] == -1, "a row was left out after the owner's world went down");
        put32(me + 0x2c0, 0);
    }
    // the room ends while this game's player and its Skell are in the owner's battles: the owner's releases never
    // come, so the counts left go at the end, by the game's own change, not published
    uint64_t me_end = coop_actor(get32(GAME(0x1df58d0) + 0xc)), sk_end;
    uint32_t sk_was = get32(GAME(0x1df58d0) + 0x10);
    put32(GAME(0x1df58d0) + 0x10, actor_new(&sk_end));
    put32(me_end + 0x2c0, 2), put32(sk_end + 0x2c0, 2);
    unsigned counted_end = counted;
    coop_game_room(0, 0);
    steps(30);
    CHECK(counted == counted_end + 2 && !get32(me_end + 0x2c0) && !get32(sk_end + 0x2c0) &&
          !counted_published && log_has("left the owner's battles: the session ended (4)"),
          "the battles after the room ended: %u calls, %u %u", counted - counted_end, get32(me_end + 0x2c0),
          get32(sk_end + 0x2c0));
    put32(GAME(0x1df58d0) + 0x10, sk_was);
    int at_end = sky.clock_sets + sky.weather_sets;
    world_says(1, 10, 3 * 60, 6), steps(20);
    CHECK(sky.clock_sets + sky.weather_sets == at_end && log_has("has ended after"), "taken after the end");
    // the helper: two minutes apart, the shorter way round midnight
    CHECK(!coop_world_clock_differs(10, 11) && coop_world_clock_differs(10, 12) && !coop_world_clock_differs(0, 1439) &&
          coop_world_clock_differs(1, 1439) && !coop_world_clock_differs(1440, 3), "the clock's distance");
}

// Travelling with the owner: a game that joins travels to where the owner is, once; the owner's fast travels from the
// map are made by the others too; each repeated by the owner until it is answered.
static void map_travel(uint32_t id, uint32_t from) {
    Cpu map = {0};
    map.x[0] = id, map.x[30] = GAME(from);
    rt_coop_map_travel(&map);
}
static void travel_with_owner(void) {
    party_reset(0);
    memset(&warp, 0, sizeof warp);
    warp.there = 1, warp.zone = 1101, warp.p[0] = 100, warp.p[1] = 5, warp.p[2] = -200, warp.facing = 90;
    map_travel(7, 0x562bd0);            // before the session: not the others' to make
    players_room(2);
    int at2 = sent_world_type(2, TYPE_PLACE), at3 = sent_world_type(3, TYPE_PLACE);
    CHECK(at2 && at3 && sent[at2 - 1].size == HEADER + 20, "the owner's place did not go to the joined games");
    uint32_t zone;
    float p[3], facing;
    memcpy(&zone, sent[at3 - 1].bytes + HEADER, 4), memcpy(p, sent[at3 - 1].bytes + HEADER + 4, 12);
    memcpy(&facing, sent[at3 - 1].bytes + HEADER + 16, 4);
    CHECK(zone == 1101 && p[0] == 100 && p[1] == 5 && p[2] == -200 && facing == 90, "the place sent");
    CHECK(!sent_world_type(2, TYPE_TRAVEL), "a fast travel from before the session was sent");
    world_message(2, TYPE_PLACE_HAVE, sent_sequence(at2) + 1, NULL, 0);     // not the one asked for
    world_message(2, TYPE_PLACE_HAVE, sent_sequence(at2), NULL, 0);
    steps(1);
    unsigned two = sent_count_of(2, TYPE_PLACE), three = sent_count_of(3, TYPE_PLACE);
    warp.p[0] = 150, steps(3);
    CHECK(sent_count_of(2, TYPE_PLACE) == two && sent_count_of(3, TYPE_PLACE) > three, "the place after one answer");
    at3 = sent_world_type(3, TYPE_PLACE);
    memcpy(p, sent[at3 - 1].bytes + HEADER + 4, 12);
    CHECK(p[0] == 150, "the place repeated is not the owner's of the moment");
    world_message(3, TYPE_PLACE_HAVE, sent_sequence(at3), NULL, 0);
    steps(3);
    unsigned now3 = sent_count_of(3, TYPE_PLACE);
    steps(5);
    CHECK(sent_count_of(3, TYPE_PLACE) == now3, "the place after both answered");
    // the owner's fast travel from its map, and one the map did not ask for
    map_travel(9, 0x123456), steps(2);
    CHECK(!sent_world_type(2, TYPE_TRAVEL), "a fast travel not made from the map was sent");
    map_travel(42, 0x562bd0), steps(1);
    int t2 = sent_world_type(2, TYPE_TRAVEL), t3 = sent_world_type(3, TYPE_TRAVEL);
    CHECK(t2 && t3 && sent[t2 - 1].bytes[HEADER] == 42 && !sent[t2 - 1].bytes[HEADER + 1], "the fast travel sent");
    CHECK(log_has("fast travel to skip travel 42 goes to the others"), "%s", logged);
    world_message(2, TYPE_TRAVEL_HAVE, sent_sequence(t2), NULL, 0);
    steps(1);
    unsigned tr2 = sent_count_of(2, TYPE_TRAVEL), tr3 = sent_count_of(3, TYPE_TRAVEL);
    steps(5);
    CHECK(sent_count_of(2, TYPE_TRAVEL) == tr2 && sent_count_of(3, TYPE_TRAVEL) > tr3, "the travel after one answer");
    // a station that leaves is not waited for
    member(3, 0), steps(30);
    unsigned left3 = sent_count_of(3, TYPE_TRAVEL);
    steps(5);
    CHECK(sent_count_of(3, TYPE_TRAVEL) == left3, "sent to a station that left");
    // the owner's game over: once its party is back in the world, the others travel to it again
    uint64_t over = GAME(WORLD_AT + 0x400);
    put64(GAME(0x1f91e30), over), put32(over + 8, 3), steps(2);
    unsigned places = sent_count_of(2, TYPE_PLACE);
    put32(over + 8, 4), steps(2);
    world(0), put32(over + 8, 0), steps(5);
    CHECK(sent_count_of(2, TYPE_PLACE) == places, "the place was sent before the party was back");
    warp.p[0] = 300, world(1), steps(25);
    int again = sent_world_type(2, TYPE_PLACE);
    memcpy(p, sent[again ? again - 1 : 0].bytes + HEADER + 4, 12);
    CHECK(sent_count_of(2, TYPE_PLACE) > places && sent_sequence(again) != sent_sequence(at2) && p[0] == 300 &&
          log_has("back after its game over"), "after the owner's game over: %s", logged);
    world_message(2, TYPE_PLACE_HAVE, sent_sequence(again), NULL, 0), steps(1);
    places = sent_count_of(2, TYPE_PLACE), steps(5);
    CHECK(sent_count_of(2, TYPE_PLACE) == places, "the place after its answer");
    put32(over + 8, 3), steps(2), world(0), steps(3), world(1), steps(25);
    CHECK(sent_count_of(2, TYPE_PLACE) == places, "sent after the party was only down");
    put64(GAME(0x1f91e30), 0);
    coop_game_room(0, 0);
    steps(30);

    // a joiner beside another joiner at station 3
    party_reset(0);
    memset(&warp, 0, sizeof warp);
    warp.there = 1;
    joined_room(2, 2);
    uint8_t place[20];
    uint32_t z = 1101;
    float at[4] = {100, 5, -200, 90};
    memcpy(place, &z, 4), memcpy(place + 4, at, 16);
    world_message(3, TYPE_PLACE, 10, place, sizeof place), steps(3);
    CHECK(!warp.requests, "a joiner travelled to another joiner");
    world(0);
    world_message(1, TYPE_PLACE, 10, place, sizeof place), steps(3);
    CHECK(!warp.requests && !sent_world_type(1, TYPE_PLACE_HAVE), "travelled while out of the world");
    warp.refuse = 1, world(1), steps(25);
    CHECK(!warp.requests && !sent_world_type(1, TYPE_PLACE_HAVE), "answered a travel that was refused");
    warp.refuse = 0, steps(1);
    int have = sent_world_type(1, TYPE_PLACE_HAVE);
    CHECK(warp.requests == 1 && warp.asked_zone == 1101 && warp.asked_p[0] == 100 && warp.asked_p[2] == -200 &&
          warp.asked_facing == 90 && have && sent_sequence(have) == 10, "the travel to the owner: %d requests: %s",
          warp.requests, logged);
    CHECK(log_has("travels to the owner, zone 1101 at 100.0 5.0 -200.0"), "%s", logged);
    world_message(1, TYPE_PLACE, 10, place, sizeof place), steps(3);
    CHECK(warp.requests == 1 && sent_count_of(1, TYPE_PLACE_HAVE) == 2, "a repeated place: travelled again or not "
          "answered");
    // the owner's fast travels
    uint8_t id[4] = {42, 0, 0, 0};
    world_message(3, TYPE_TRAVEL, 20, id, 4), steps(2);
    CHECK(!warp.skips, "a joiner followed another joiner's fast travel");
    world_message(1, TYPE_TRAVEL, 20, id, 4), steps(2);
    have = sent_world_type(1, TYPE_TRAVEL_HAVE);
    CHECK(warp.skips == 1 && warp.skip == 42 && have && sent_sequence(have) == 20, "the owner's fast travel");
    world_message(1, TYPE_TRAVEL, 20, id, 4), steps(2);
    CHECK(warp.skips == 1 && sent_count_of(1, TYPE_TRAVEL_HAVE) == 2, "a repeated fast travel");
    id[0] = 43;
    world_message(1, TYPE_TRAVEL, 19, id, 4), steps(2);
    CHECK(warp.skips == 1, "an older fast travel was made");
    uint8_t none[4] = {0, 0, 1, 0};     // a skip travel id no game has
    world_message(1, TYPE_TRAVEL, 21, none, 4), steps(2);
    have = sent_world_type(1, TYPE_TRAVEL_HAVE);
    CHECK(warp.skips == 1 && sent_sequence(have) == 21, "a fast travel this game cannot make was not answered");
    world_message(1, TYPE_TRAVEL, 22, id, 4), steps(2);
    CHECK(warp.skips == 2 && warp.skip == 43, "the next fast travel");
    // a newer place, as after the owner's game over: travelled to again, once
    at[0] = 300, memcpy(place + 4, at, 16);
    world_message(1, TYPE_PLACE, 30, place, sizeof place), steps(2);
    have = sent_world_type(1, TYPE_PLACE_HAVE);
    CHECK(warp.requests == 2 && warp.asked_p[0] == 300 && sent_sequence(have) == 30, "a newer place: %d requests",
          warp.requests);
    world_message(1, TYPE_PLACE, 30, place, sizeof place), steps(2);
    CHECK(warp.requests == 2, "the newer place again");
    // a place that waits, and then a fast travel of the owner's, which takes this game past it
    warp.refuse = 1;
    world_message(1, TYPE_PLACE, 40, place, sizeof place), steps(2);
    warp.refuse = 0, id[0] = 44;
    world_message(1, TYPE_TRAVEL, 41, id, 4), steps(2);
    world_message(1, TYPE_PLACE, 40, place, sizeof place), steps(2);
    have = sent_world_type(1, TYPE_PLACE_HAVE);
    CHECK(warp.skips == 3 && warp.requests == 2 && sent_sequence(have) == 40, "a place after a fast travel: %d, %d",
          warp.skips, warp.requests);
    coop_game_room(0, 0);
    steps(30);
    world_message(1, TYPE_TRAVEL, 23, id, 4), steps(5);
    CHECK(warp.skips == 3 && log_has("has ended after"), "a fast travel after the end");
}

// Lifts: each game tells the others where its platforms rest and how many rides of its own began and ended; a resting
// platform takes another game's place when that ride reached its model, rides too when it did not, and a joiner takes
// the owner's place once, when it first sees it.
static void lift_updates(unsigned n) {
    while (n--) lift_update(), step(100);
}
static void lifts(void) {
    // the owner, with joiners at stations 2 and 3
    party_reset(0);
    lift_is(1, COOP_LIFT_B);
    players_room(2);
    lift_updates(2);
    CoopLift p;
    CHECK(lift_told(2, &p) && lift_told(3, &p) && p.key == 1 && p.place == COOP_LIFT_B && !p.starts && !p.rides,
          "what the owner told of its lift");
    unsigned told = sent_count_of(2, TYPE_LIFTS);
    lift_updates(5);
    CHECK(sent_count_of(2, TYPE_LIFTS) == told, "told again within a second");
    lift_updates(6);
    CHECK(sent_count_of(2, TYPE_LIFTS) == told + 1, "not told again after a second");
    // first sight of a joiner's lift elsewhere: the owner's does not change
    lifts_say(2, 10, 1, COOP_LIFT_A, 0, 0), lift_updates(3);
    CHECK(!lift.flags && get64(platform() + 0x138) == GAME(0x38ff54), "the owner took a joiner's place");
    // station 2 rides from A to B, and the game carries it to this model: nothing, the two rest in one place
    lifts_say(2, 11, 1, COOP_LIFT_BUSY, 1, 0), lift.model = 0, lift_updates(10);
    lift.model = COOP_LIFT_B, lifts_say(2, 12, 1, COOP_LIFT_B, 1, 1), lift_updates(3);
    CHECK(!lift.flags && get8(platform() + 0x150) == 0 && get8(platform() + 0x151) == 0, "a ride to this place");
    // and back to A, carried to this model: this platform takes the place, with the model's arrival
    lifts_say(2, 13, 1, COOP_LIFT_BUSY, 2, 1), lift.model = 0, lift_updates(10);
    lift.model = COOP_LIFT_A, lifts_say(2, 14, 1, COOP_LIFT_A, 2, 2), lift_updates(2);
    CHECK(lift.flags == 1 && lift.flag_index == 1 + 0x9c19 && lift.flag_value == 0 &&
          get64(platform() + 0x138) == GAME(0x390664) && lift.arrivals == 1 && lift.arrived == 1 &&
          log_has("this platform takes the place"), "a carried ride: %d flags, %d arrivals: %s", lift.flags,
          lift.arrivals, logged);
    lift_rests(COOP_LIFT_A), lift_updates(12);
    CHECK(lift.flags == 1 && lift_told(2, &p) && p.place == COOP_LIFT_A && !p.starts && !p.rides,
          "a place taken is no ride of this game's: %u %u %u", p.place, p.starts, p.rides);
    // station 2 rides to B and the game does not carry it: this platform rides too, by its request byte
    lifts_say(2, 15, 1, COOP_LIFT_BUSY, 3, 2), lift_updates(3);
    CHECK(!get8(platform() + 0x151), "rode before the grace");
    lift_updates(6);
    CHECK(get8(platform() + 0x151) == 1 && log_has("this platform rides too"), "not carried: no ride of its own");
    put8(platform() + 0x151, 0), put64(platform() + 0x138, GAME(0x390a4c)), lift.model = 0, lift_updates(3);
    lifts_say(2, 16, 1, COOP_LIFT_B, 3, 3), lift.model = COOP_LIFT_B, lift_rests(COOP_LIFT_B), lift_updates(12);
    CHECK(lift_told(2, &p) && p.place == COOP_LIFT_B && !p.starts && !p.rides && lift.flags == 1,
          "a ride for another game's ride was counted: %u %u", p.starts, p.rides);
    // this game's own ride is counted
    put64(platform() + 0x138, GAME(0x39081c)), lift.model = 0, lift_updates(1);
    put64(platform() + 0x138, GAME(0x390da0)), lift_updates(2);
    CHECK(lift_told(2, &p) && p.place == COOP_LIFT_BUSY && p.starts == 1 && !p.rides, "its own ride began: %u %u",
          p.place, p.starts);
    lift.model = COOP_LIFT_A, lift_rests(COOP_LIFT_A), lift_updates(2);
    CHECK(lift_told(3, &p) && p.place == COOP_LIFT_A && p.starts == 1 && p.rides == 1, "its own ride ended: %u %u",
          p.starts, p.rides);
    // a request while this model rides another game's ride (both pressed): cleared
    put8(platform() + 0x151, 1), lift.model = 0, lift_update();
    CHECK(!get8(platform() + 0x151) && log_has("is cleared"), "a request while the model rides");
    put8(platform() + 0x151, 1), lift.model = COOP_LIFT_A, lift_update();
    CHECK(get8(platform() + 0x151) == 1, "the game's own request was cleared");
    put8(platform() + 0x151, 0);
    // a station that left is forgotten
    int flags = lift.flags;
    member(2, 0), lift_updates(30);
    lifts_say(2, 20, 1, COOP_LIFT_B, 9, 9), lift_updates(5);
    CHECK(lift.flags == flags && !get8(platform() + 0x151), "a station that left");
    coop_game_room(0, 0);
    steps(30);
    told = sent_count_of(3, TYPE_LIFTS);
    lifts_say(3, 30, 1, COOP_LIFT_B, 9, 9), lift_updates(20);
    CHECK(sent_count_of(3, TYPE_LIFTS) == told && lift.flags == flags, "lifts after the end");

    // a joiner at 2, beside a joiner at 3: the owner's place at first sight, the other joiner's not
    party_reset(0);
    lift_is(1, COOP_LIFT_B);
    joined_room(2, 2);
    lifts_say(3, 5, 1, COOP_LIFT_A, 4, 4), lift_updates(3);
    CHECK(!lift.flags, "a joiner took another joiner's place at first sight");
    lifts_say(1, 5, 1, COOP_LIFT_A, 7, 7), lift_updates(2);
    CHECK(lift.flags == 1 && lift.flag_value == 0 && !lift.arrivals && get64(platform() + 0x138) == GAME(0x390664),
          "the joiner did not take the owner's place: %d", lift.flags);
    lift_rests(COOP_LIFT_A), lift.model = COOP_LIFT_A, lift_updates(5);
    lifts_say(1, 4, 1, COOP_LIFT_B, 6, 8), lift_updates(5);
    CHECK(lift.flags == 1, "an older message was taken");
    CHECK(lift_told(1, &p) && lift_told(3, &p) && p.place == COOP_LIFT_A, "the joiner told its lift");
    // its area unloads: the lift is told as gone once
    told = sent_count_of(1, TYPE_LIFTS);
    steps(50);
    unsigned gone = sent_count_of(1, TYPE_LIFTS);
    int at = sent_world_type(1, TYPE_LIFTS);
    CHECK(gone > told && gone <= told + 6 && sent[at - 1].size == HEADER, "a lift that is gone: %u after %u", gone,
          told);
    steps(30);
    CHECK(sent_count_of(1, TYPE_LIFTS) == gone, "nothing told again without lifts");
    coop_game_room(0, 0);
    steps(30);

    // the pure rules
    CHECK(coop_lift_take(1, 0, 0, 0, 1, 1, 1) == COOP_LIFT_TAKE_TAKE && coop_lift_take(0, 0, 0, 0, 1, 1, 1) ==
          COOP_LIFT_TAKE_NOTE && coop_lift_take(1, 0, 0, 0, 0, 1, 1) == COOP_LIFT_TAKE_WAIT &&
          coop_lift_take(0, 1, 3, 3, 1, 1, 1) == COOP_LIFT_TAKE_NOTE && coop_lift_take(0, 1, 3, 4, 1, 1, 0) ==
          COOP_LIFT_TAKE_NOTE, "coop_lift_take");
    CHECK(coop_lift_ended(1, 1, 1) == COOP_LIFT_NOTHING && coop_lift_ended(1, 2, 2) == COOP_LIFT_SETUP &&
          coop_lift_ended(1, 2, 1) == COOP_LIFT_RIDE && coop_lift_ended(1, 2, 3) == COOP_LIFT_WAIT &&
          coop_lift_begun(3, 1, 1) == COOP_LIFT_NOTHING && coop_lift_begun(1, 1, 0) == COOP_LIFT_NOTHING,
          "coop_lift_ended, coop_lift_begun");
}

static unsigned foe_shared(uint64_t actor) { return get64(actor + 0x1c8) && get64(actor + 0x1d8); }
static void enemies(void) {
    // the owner: two enemies stood before the session, the nearer one is shared first
    party_reset(0);
    foes_reset();
    cpu.sp = GAME(FOES_AT + 0x5f000);         // the game's stack, for the arguments a call takes there
    unsigned network;
    CHECK(!foe_spawn(&network, 0x384bac) && !network, "a spawn without a session");
    CHECK(!foe_placement(0x382aac), "a placement held without a session");
    uint64_t farther = foe_body(4027, 45, 900, 300, 0), nearer = foe_body(4025, 39, 700, 10, 0);
    foe_spawned(farther, 7, 3, 100), foe_spawned(nearer, 7, 4, 120);
    uint64_t lost = foe_body(4032, 43, 600, 5, 0);
    Cpu at = {0};
    at.x[0] = 4032, at.x[1] = 100, at.x[30] = GAME(0x384000);         // made by another caller: not noted
    rt_coop_enemy_body(&at);
    at.x[0] = lost, at.x[1] = 1, at.x[2] = 1, at.x[3] = 4032, at.x[30] = GAME(0x384bcc);
    rt_coop_enemy_placed(&at);
    players_room(2);
    put8(GAME(CTRL + 0x10e8), 1);
    steps(1);
    CHECK(foe.made == 1 && foe_shared(nearer) && !foe_shared(farther) && !foe_shared(lost), "the nearer enemy first");
    CHECK(!foe_placement(0x382aac), "the owner's placement was held");
    uint32_t handle = (uint32_t)get64(nearer + 0x130);
    CHECK(foe.made_args[1] == get64(GAME(0x1f97dbc)) % 0x100000000ull && foe.made_args[2] == 7 &&
          foe.made_args[3] == 4 && foe.made_args[4] == 4025 && foe.made_args[7] == 120 && foe.made_stack[0] == 39 &&
          foe.made_stack[1] == (handle & 0x7ffff), "the object's call: placement %llu %llu enemy %llu scale %llu "
          "level %llu token %llx", (unsigned long long)foe.made_args[2], (unsigned long long)foe.made_args[3],
          (unsigned long long)foe.made_args[4], (unsigned long long)foe.made_args[7],
          (unsigned long long)foe.made_stack[0], (unsigned long long)foe.made_stack[1]);
    float place[3];
    memcpy(place, (void *)(uintptr_t)foe.made_args[5], 12);
    CHECK(place[0] == 10 && place[2] == 0, "the place given");
    steps(1);
    CHECK(foe.made == 2 && foe_shared(farther) && !foe_shared(lost),
          "the farther one next, not one that was not noted");
    unsigned updates = foe.updates;
    steps(3);
    CHECK(foe.updates == updates + 6, "each shared object is updated each step: %u", foe.updates - updates);
    steps(2);
    CHECK(foe.made == 2, "an object asked for again");
    // a spawn while the session is up: the network argument, unless the game's byte says it would make nothing
    CHECK(!foe_spawn(&network, 0x384bac) && network == 1, "the owner's spawn without the network argument");
    CHECK(!foe_spawn(&network, 0x385358) && !network, "another caller's spawn was changed");
    put8(GAME(CTRL + 0x10e8), 0);
    CHECK(!foe_spawn(&network, 0x384bac) && !network, "a network spawn the game would refuse");
    put8(GAME(CTRL + 0x10e8), 1);
    uint64_t made = foe_body(4032, 43, 600, 50, 0), object = foe_object(foe.objects++, 0x1000000000099ull, 1, 1, 4032,
                                                                        43);
    put64(made + 0x1c8, object), put64(made + 0x1d0, object - 0x20), put64(made + 0x1d8, 1);
    foe_spawned(made, 2, 2, 100);
    updates = foe.updates, steps(1);
    CHECK(foe.updates == updates + 3, "a network spawn's object is not updated: %u", foe.updates - updates);
    // the game removed an object: it is updated no more
    put64(nearer + 0x1c8, 0), put64(nearer + 0x1d0, 0);
    steps(1), updates = foe.updates, steps(1);
    CHECK(foe.updates == updates + 2, "a removed object was updated");
    // a fight taken up: after the game's own call the owner's player is added beside the attacker
    uint32_t entry0 = get32(GAME(PARTY_AT + 0xc)), skell0 = get32(GAME(PARTY_AT + 0x10));
    put32(GAME(PARTY_AT + 0xc), 0x00410007), put32(GAME(PARTY_AT + 0x10), 0);
    uint64_t list = GAME(FOES_AT + 0x5e000);
    put32(GAME(FOES_AT + 0x5e100), 0x80420009);         // another game's player attacked
    Cpu fight = {0};
    fight.x[0] = list, fight.x[1] = GAME(FOES_AT + 0x5e100), fight.x[2] = 2, fight.x[3] = 1;
    fight.x[30] = GAME(0x4cd10);
    foe.appends = 0;
    CHECK(rt_coop_enemy_engage(&fight) && foe.appends == 2 && foe.append_list[0] == list &&
          foe.append_handle[0] == 0x80420009 && foe.append_kind[0] == 2 && foe.append_propagate[0] == 1 &&
          foe.append_list[1] == list && foe.append_handle[1] == 0x00410007 && foe.append_kind[1] == 2 &&
          !foe.append_propagate[1], "the fight's rows: %u, %llx kind %llu", foe.appends,
          (unsigned long long)foe.append_handle[1], (unsigned long long)foe.append_kind[1]);
    // the owner's Skell: its row follows the character's, kind 2, no propagation, as main+0x524dc adds it
    put32(GAME(PARTY_AT + 0x10), 0x00410045), foe.appends = 0, foe.row_count = 0, fight.x[0] = list;
    CHECK(rt_coop_enemy_engage(&fight) && foe.appends == 3 && foe.append_handle[1] == 0x00410007 &&
          foe.append_list[2] == list && foe.append_handle[2] == 0x00410045 && foe.append_kind[2] == 2 &&
          !foe.append_propagate[2] && foe.row_count == 3, "the Skell's row: %u appends, %llx, rows %u, list %d kind %llu", foe.appends,
          (unsigned long long)foe.append_handle[2], foe.row_count, foe.append_list[2] == list, (unsigned long long)foe.append_kind[2]);
    foe.row_count = foe.counter = 0;
    for (int i = 0; i < 58; i++) rt_coop_enemy_engage(&fight);
    CHECK(foe.row_count == 3, "rows %u with the Skell, taken up 58 times", foe.row_count);
    put32(GAME(PARTY_AT + 0x10), 0);
    // the battle counter: the enemy takes the fight up again and again (58 times in run r10c2), one row stays
    foe.row_count = foe.counter = 0;
    for (int i = 0; i < 58; i++) rt_coop_enemy_engage(&fight);
    CHECK(foe.row_count == 2 && foe.counter == 1, "rows %u, battle counter %u during the fight", foe.row_count,
          foe.counter);
    for (unsigned i = 0; i < foe.row_count; i++)      // the enemy dies: its AI clears the list (main+0x51fd0)
        if (foe.rows[i] == 0x00410007) foe.counter--;
    foe.row_count = 0;
    CHECK(!foe.counter, "the battle counter after the fight: %u", foe.counter);
    // a full list: the game adds nothing, and nothing of ours is counted
    for (unsigned i = 0; i < 20; i++) foe.rows[i] = 0x80500000u + i;
    foe.row_count = 20;
    rt_coop_enemy_engage(&fight);
    CHECK(foe.row_count == 20 && !foe.counter, "a full list took a row: %u, counter %u", foe.row_count, foe.counter);
    foe.row_count = 0;
    fight.x[30] = GAME(0x4c000), foe.appends = 0;
    CHECK(!rt_coop_enemy_engage(&fight) && !foe.appends, "another caller's row was taken");
    put32(GAME(PARTY_AT + 0xc), 0), fight.x[30] = GAME(0x4cd10);
    CHECK(rt_coop_enemy_engage(&fight) && foe.appends == 1, "a row for no player of the owner's");
    put32(GAME(PARTY_AT + 0xc), entry0), put32(GAME(PARTY_AT + 0x10), skell0);
    loot_groups(0, 0), spoils_hold(1), loot_groups(0, 2), loot_closed(), spoils_hold(0);     // dropped by the end
    CHECK(spoils_hold(1) && spoils_hold(0) && spoils_hold(1), "the owner's spoils window pauses the enemies");   // closed after the end
    {
        Cpu asked = {0};
        foe.pauses_back = 0, rt_coop_spoils_asked(&asked);   // its last step never comes: the title
        CHECK(foe.pauses_back == 0x38000, "the owner's battle end gave back %x", foe.pauses_back);
    }
    // the end: each enemy keeps its body and loses its object (the players' end takes its own player's part)
    unsigned parts = foe.parts_gone;
    coop_game_room(0, 0);
    steps(30);
    CHECK(!get64(farther + 0x1c8) && !get64(farther + 0x1d8) && !get64(made + 0x1c8) && foe.demoted == 2 &&
          foe.parts_gone == parts + 3 && !foe.retired && log_has("2 enemies of this game's keep their bodies"),
          "the owner's end: %u demoted, %u parts gone: %s", foe.demoted, foe.parts_gone, logged);
    CHECK(!foe_spawn(&network, 0x384bac) && !network, "a spawn after the end");
    fight.x[30] = GAME(0x4cd10), foe.appends = 0;
    CHECK(!rt_coop_enemy_engage(&fight) && !foe.appends, "a fight's row taken after the end");

    unsigned early, late;
    battle_end(1, &early, &late);
    CHECK(!early && late == 0x38000, "a battle's end without a session: %x, then %x", early, late);
    for (int i = 0; i < 2; i++) {   // a battle that a return to the title ended after it asked, in a session: no last step
        battle_end(1, &early, &late);
        CHECK(!early && late == 0x38000, "a battle after one without a last step: %x, then %x", early, late);
    }
    // the spoils window opened before that end closes after it, without the call that would undo a pause never made
    CHECK(spoils_hold(0) && !spoils_hold(1) && !spoils_hold(0), "the window's pause after the end");

    // a joining game: its own enemies give way, its placements make none, the owner's are built from their objects
    party_reset(0);
    foes_reset();
    loot_groups(0, 1), spoils_hold(1), loot_groups(1, 3), loot_closed();
    CHECK(!loot_due(1), "spoils kept without a session, or past the end of one");
    CHECK(!spoils_hold(1), "a window without a session does not pause");   // closed in the session below
    uint64_t own = foe_body(4025, 40, 700, 0, 0);
    foe_spawned(own, 7, 4, 100);
    joined_room(2, 1);
    put8(GAME(CTRL + 0x10e8), 0);
    steps(1);
    fight.x[30] = GAME(0x4cd10), foe.appends = 0;
    CHECK(!rt_coop_enemy_engage(&fight) && !foe.appends, "a joined game's fight took a row of ours");
    CHECK(!spoils_hold(0), "a pause from before the session was not undone");
    battle_end(0, &early, &late);
    CHECK(!early && late == 0x38000, "a battle's end that asked before the session: %x, then %x", early, late);
    for (int i = 0; i < 2; i++) {
        battle_end(1, &early, &late);
        CHECK(early == 0x38000 && !late, "a battle's end in a session: %x, then %x", early, late);
    }
    {
        Cpu at = {0};
        rt_coop_spoils_asked(&at);      // and no last step: the title
        battle_end(1, &early, &late);
        CHECK(early == 0x38000 && !late, "a session's battle after one without a last step: %x, then %x", early, late);
    }
    CHECK(spoils_hold(1) && spoils_hold(0) && !spoils_hold(0), "a joined game's spoils window pauses the enemies");
    // three groups came while the window with two was open: not in the list until a battle's end asks, after its own then
    loot_groups(0, 2), spoils_hold(1), loot_groups(2, 5), loot_closed(), spoils_hold(0);
    CHECK(!get64(GAME(LOOT_AT + LOOT_COUNT)), "spoils in the list without a window");
    loot_groups(0, 1);
    CHECK(loot_due(0) == 1, "spoils given to an end that asks for no window");
    CHECK(loot_due(1) == 4 && loot_is(0, 0) && loot_is(1, 2) && loot_is(2, 3) && loot_is(3, 4), "the kept spoils after the new ones");
    CHECK(loot_due(1) == 4, "the kept spoils given twice");
    spoils_hold(1), loot_closed(), spoils_hold(0);
    CHECK(!loot_due(1), "spoils the window showed came back");
    // more than the list has room for: the rest waits for the window after
    loot_groups(0, 0), spoils_hold(1), loot_groups(0, 5), loot_closed(), spoils_hold(0), loot_groups(0, 18);
    CHECK(loot_due(1) == 20 && loot_is(17, 17) && loot_is(18, 0) && loot_is(19, 1), "a list made full");
    spoils_hold(1), loot_closed(), spoils_hold(0);
    CHECK(loot_due(1) == 3 && loot_is(0, 2) && loot_is(2, 4), "the rest of the kept spoils");
    // two windows in a row with 15 each: 20 are kept
    for (int i = 0; i < 2; i++) loot_groups(0, 0), spoils_hold(1), loot_groups(0, 15), loot_closed(), spoils_hold(0);
    CHECK(loot_due(1) == 20 && loot_is(14, 14) && loot_is(15, 0), "more spoils kept than the game's list has");
    loot_groups(0, 0);
    // a copy dies in the death handler: told defeated when this game was in its battle, as an enemy of its own is
    {
        uint64_t dying = GAME(FOES_AT + 0x5d000), combat = GAME(FOES_AT + 0x5d800), at = GAME(FOES_AT + 0x5dc00);
        put64(GAME(0x1d55678), at), put64(at, combat), put32(combat + 0x2e8, 4);
        put32(dying + 0xd0, 1u << 6), put8(dying + 0xb6, 0x20), put32(dying + 0x28c, 4032);
        Cpu death = {0};
        death.x[0] = dying, death.x[19] = 77;
        foe.defeats = 0;
        rt_coop_enemy_defeated(&death);
        CHECK(foe.defeats == 1 && foe.defeated == 4032 && death.x[0] == dying && death.x[19] == 77,
              "a copy this game fought: %u calls, data %u", foe.defeats, foe.defeated);
        CHECK(log_has("enemy (4032) died: battle flags 0020, combat manager 4"), "the death's line: %s", logged);
        put8(dying + 0xb6, 0);
        rt_coop_enemy_defeated(&death);
        CHECK(foe.defeats == 1, "a copy whose battle this game was not in was told defeated");
        put8(dying + 0xb6, 0x20), put32(combat + 0x2e8, 0);
        rt_coop_enemy_defeated(&death);
        CHECK(foe.defeats == 1, "a copy was told defeated without the combat manager's participation");
        put32(combat + 0x2e8, 4), put32(dying + 0xd0, 0);
        rt_coop_enemy_defeated(&death);
        CHECK(foe.defeats == 1, "an enemy of this game's own was told defeated twice");
        put32(dying + 0xd0, 1u << 6);
        death.x[0] = 0;
        rt_coop_enemy_defeated(&death);
        CHECK(foe.defeats == 1, "a death without an actor");
        death.x[0] = dying;
    }
    CHECK(!coop_actor((uint32_t)get64(own + 0x130)) && foe.retired >= 1 && log_has("give way to the owner's"),
          "the joining game's own enemy stayed");
    unsigned retired = foe.retired;
    CHECK(foe_placement(0x382aac), "a joining game's placement spawned during the session");
    CHECK(!foe_placement(0x382000), "another caller's placement update was held");
    CHECK(!foe_spawn(&network, 0x384bac) && !network, "a joining game's spawn was changed");
    uint64_t o1 = foe_object(0, 0x1000000000001ull, 1, 0, 4027, 45), o2 = foe_object(1, 0x1000000000002ull, 1, 0, 4032,
                                                                                     43);
    uint64_t mine = foe_object(2, 0x2000000000001ull, 2, 1, 4032, 43);
    foe.objects = 3;
    foe_read(o1, 0x3b00d8), foe_read(o2, 0x3b00d8), foe_read(mine, 0x3b00d8), foe_read(o1, 0x3b00d8);
    foe_read(foe_object(3, 0x1000000000003ull, 1, 0, 4032, 43), 0x3b0000);         // another caller: not noted
    foe.objects = 4;
    steps(1);
    CHECK(!foe.built, "a copy built before its object arrived");
    foe_arrived(o1), foe_arrived(o2), foe_arrived(foe_object_at(3));
    steps(1);
    CHECK(foe.built == 2 && log_has("the owner's enemy 4027 (level 45) is shown here"), "the copies: %u", foe.built);
    uint32_t copy = get32(foe_list() + 0xe40 + 8ull * get8(foe_list() + 0xe46));
    CHECK(get64(coop_actor(copy) + 0x1c8) == o2, "the last copy is not tied to its object");
    steps(3);
    CHECK(foe.built == 2, "a copy built twice");
    // a copy that goes while this game's world stays is not built again; after a change of scene it is
    actor_gone(copy), steps(2);
    CHECK(foe.built == 2, "a copy the game removed was built again");
    own_player(), steps(40);
    CHECK(foe.built == 3, "a copy was not built again in a new world");
    // no room in the game's list: none is built
    put32(foe_list() + 0x108c, 0);
    uint64_t o3 = foe_object(4, 0x1000000000004ull, 1, 0, 4032, 43);
    foe.objects = 5, foe_arrived(o3), foe_read(o3, 0x3b00d8), steps(2);
    CHECK(foe.built == 3, "a copy built with a full list");
    put32(foe_list() + 0x108c, 10), steps(1);
    CHECK(foe.built == 4, "a copy not built when the list had room again");
    // the owner removed an object: its copy's entry goes, and it is not built
    memset((void *)(uintptr_t)(o1 - 0x20), 0, FOE_OBJECT_BYTES), steps(2);
    CHECK(foe.built == 4, "a removed enemy was built");
    // a copy that went while the owner's object stands: its entry waits for the object, however often it is looked at.
    // The enemy is not built again, not noted a second time when its object is read again, and each look gives the
    // object back
    uint64_t standing = foe_object_at(5);
    foe.objects = 6;
    foe_arrived(foe_object(5, 0x1000000000005ull, 1, 0, 4032, 43)), foe_read(standing, 0x3b00d8), steps(1);
    CHECK(foe.built == 5, "the enemy whose object stays: %u", foe.built);
    actor_gone(get32(foe_list() + 0xe40 + 8ull * get8(foe_list() + 0xe46)));
    uint64_t held = get64(standing - 0x10);
    steps(3 * COOP_ENEMIES_COPIES), foe_read(standing, 0x3b00d8), steps(3 * COOP_ENEMIES_COPIES);
    CHECK(foe.built == 5, "built again while its object stands: %u", foe.built);
    CHECK(get64(standing - 0x10) == held, "looks that kept the object: %d", (int)(get64(standing - 0x10) - held));
    memset((void *)(uintptr_t)(standing - 0x20), 0, FOE_OBJECT_BYTES), steps(2 * COOP_ENEMIES_COPIES);
    // a long stay in one world: far more enemies than a joined game has places for come, die here and are removed by
    // the owner; each one that went gives its place back (one place is looked at an update), so the last is shown like the first
    uint64_t passing = foe_object_at(5);
    foe.objects = 6;
    unsigned shown = foe.built;
    for (unsigned i = 0; i < 2 * COOP_ENEMIES_COPIES; i++) {
        foe_arrived(foe_object(5, 0x1000000001000ull + i, 1, 0, 4032, 43)), foe_read(passing, 0x3b00d8), steps(1);
        uint32_t h = get32(foe_list() + 0xe40 + 8ull * get8(foe_list() + 0xe46));
        actor_gone(h), put32(foe_list() + 0x108c, 10);      // the game's list has its node back
        memset((void *)(uintptr_t)(passing - 0x20), 0, FOE_OBJECT_BYTES), steps(8);
    }
    CHECK(foe.built == shown + 2 * COOP_ENEMIES_COPIES && !log_has("of the owner's enemies at once"),
          "enemies that went kept their places: %u of %u shown", foe.built - shown, 2 * COOP_ENEMIES_COPIES);
    // the end: the copies are retired
    coop_game_room(0, 0);
    steps(30);
    CHECK(foe.retired >= retired + 2 && log_has("copies of the owner's enemies retired"), "the joining game's end");
    CHECK(!foe_spawn(&network, 0x384bac), "a spawn refused after the end");
    CHECK(!foe_placement(0x382aac), "a joining game's placement held after the end");
    foe.on = 0;
}

// ---- fights that began before a game joined (14b)
// The owner's list of its fighting enemies as it arrives here.
static void owner_fights(uint32_t sequence, const uint64_t *ids, unsigned n) {
    uint8_t m[HEADER + 8 * 8] = {DOMAIN_WORLD, TYPE_FIGHTS};
    memcpy(m + 4, &sequence, 4);
    if (n) memcpy(m + HEADER, ids, 8 * n);
    coop_game_message(&members[HOST], COOP_WIRE_STATE, m, HEADER + 8 * n);
    steps(2);
}
// The copy of that object in the list of remote enemies; its handle in *handle.
static uint64_t copy_of(uint64_t object, uint32_t *handle) {
    uint64_t found = 0;
    for (unsigned i = 0; i < 64; i++) {
        uint32_t h = get32(foe_list() + 0xe40 + 8ull * i);
        uint64_t a = h ? coop_actor(h) : 0;
        if (a && get64(a + 0x1c8) == object) {
            found = a;
            if (handle) *handle = h;
        }
    }
    return found;
}
// The ids the owner's last list for that station holds; -1 when none was sent.
static int fights_told(unsigned station, uint64_t *first) {
    int at = sent_world_type(station, TYPE_FIGHTS);
    if (!at) return -1;
    if (first && sent[at - 1].size > HEADER) memcpy(first, sent[at - 1].bytes + HEADER, 8);
    return (int)(sent[at - 1].size - HEADER) / 8;
}
static void fights_of_the_owner(void) {
    party_reset(0);
    foes_reset();
    cpu.sp = GAME(FOES_AT + 0x5f000);
    uint64_t a = foe_body(4025, 39, 700, 10, 0), b = foe_body(4027, 45, 900, 20, 0), id = 0;
    foe_spawned(a, 7, 4, 100), foe_spawned(b, 7, 3, 100);
    players_room(2);
    put8(GAME(CTRL + 0x10e8), 1);
    steps(12);
    CHECK(foe.made == 2 && fights_told(2, NULL) == 0 && fights_told(3, NULL) == 0,
          "a list with no fight for each other game: %d %d", fights_told(2, NULL), fights_told(3, NULL));
    // one takes up a fight: told at once, with its object's id
    put8(a + 0xb6, 0x20), sent_count = 0, steps(1);
    CHECK(fights_told(2, &id) == 1 && id == get64(get64(a + 0x1c8) + 0x20) && fights_told(3, NULL) == 1,
          "the fighting enemy: %d %llx", fights_told(2, &id), (unsigned long long)id);
    sent_count = 0, steps(3);
    CHECK(fights_told(2, NULL) == -1, "an unchanged list sent every update");
    steps(8);
    CHECK(fights_told(2, NULL) == 1, "an unchanged list not repeated");
    // the other fights too, the first dies: only the living one
    put8(b + 0xb6, 0x20), put32(get64(a + 0x200) + 0x250, 0), steps(1);
    CHECK(fights_told(2, &id) == 1 && id == get64(get64(b + 0x1c8) + 0x20), "a dead enemy is still listed");
    put8(b + 0xb6, 0), steps(1);
    CHECK(fights_told(2, NULL) == 0, "a fight that ended is still listed");
    sent_count = 0, steps(12);
    CHECK(fights_told(2, NULL) == 0, "an empty list not repeated");
    coop_game_room(0, 0);
    steps(30);
    foe.on = 0;
}
static void fights_on_a_joined_game(void) {
    party_reset(0);
    foes_reset();
    logged[0] = 0;
    joined_room(2, 1);
    put8(GAME(CTRL + 0x10e8), 0);
    uint64_t o[6], ids[6];
    for (unsigned i = 0; i < 6; i++) {
        ids[i] = 0x1000000000010ull + i;
        o[i] = foe_object(i, ids[i], 1, 0, (uint16_t)(4020 + i), 45);
    }
    foe.objects = 4;
    for (unsigned i = 0; i < 4; i++) foe_arrived(o[i]), foe_read(o[i], 0x3b00d8);
    steps(1);
    uint32_t h0 = 0;
    uint64_t c0 = copy_of(o[0], &h0), c1 = copy_of(o[1], NULL), c2 = copy_of(o[2], NULL), c3 = copy_of(o[3], NULL);
    CHECK(foe.built == 4 && c0 && c1 && c2 && c3, "the copies: %u", foe.built);
    sk.animation = 0x21;
    // the first list names fights that began before: the ready copy gets the start, one not ready waits, one with its
    // flag set needs none, one whose enemy is dead gets none
    parts_of(c0, 0x196400), parts_of(c2, 0x196400), parts_of(c3, 0x196400);
    put8(c2 + 0xb6, 0x20), put32(get64(c3 + 0x200) + 0x250, 0);
    owner_fights(1, ids, 4);
    CHECK(foe.starts == 1 && foe.start_actor == c0 && foe.start_event == 0x14 && foe.start_movement == 0x21 &&
          foe.start_parameter == 1, "the start of a running fight: %u, event %x %x %llu", foe.starts,
          (unsigned)foe.start_event, foe.start_movement, (unsigned long long)foe.start_parameter);
    CHECK(log_has("the fight of the owner's enemy 4020 is started on its copy here"), "its line: %s", logged);
    steps(10);
    CHECK(foe.starts == 1, "a copy started twice: %u", foe.starts);
    put8(c2 + 0xb6, 0), steps(3);
    CHECK(foe.starts == 1, "a copy that had its flag was started when it lost it");
    parts_of(c1, 0x196400), steps(1);
    CHECK(foe.starts == 2 && foe.start_actor == c1, "a copy that became ready: %u", foe.starts);
    // a copy built again (this game travelled) needs the start again
    actor_gone(h0), own_player(), steps(40);
    uint64_t again = copy_of(o[0], NULL);
    CHECK(again && again != c0 && foe.starts == 2, "a copy not ready yet was started");
    parts_of(again, 0x196400), steps(1);
    CHECK(foe.starts == 3 && foe.start_actor == again, "a copy built again: %u", foe.starts);
    // a fight that begins while this game listens: a copy that is ready gets the game's own record, one that is built
    // after that does not
    foe.objects = 6;
    foe_arrived(o[4]), foe_read(o[4], 0x3b00d8), steps(1);
    uint64_t c4 = copy_of(o[4], NULL);
    parts_of(c4, 0x196400);
    uint64_t list2[6] = {ids[0], ids[1], ids[4], ids[5]};
    owner_fights(2, list2, 4);
    steps(3);
    CHECK(foe.starts == 3, "a new fight's ready copy was started here: %u", foe.starts);
    foe_arrived(o[5]), foe_read(o[5], 0x3b00d8), steps(1);
    uint64_t c5 = copy_of(o[5], NULL);
    parts_of(c5, 0x196400), steps(1);
    CHECK(foe.starts == 4 && foe.start_actor == c5, "a copy built after its fight began: %u", foe.starts);
    // an older list changes nothing; an id that leaves the list is logged when its start came from a list, and one that
    // comes back is a new fight
    uint64_t without[2] = {ids[1], ids[4]};
    owner_fights(1, without, 2);
    CHECK(!log_has("left that list"), "an older list was taken");
    owner_fights(3, without, 2);
    CHECK(log_has("left that list after"), "no line for a start whose fight left the list: %s", logged);
    put8(again + 0xb6, 0), owner_fights(4, list2, 4);
    steps(3);
    CHECK(foe.starts == 4, "a new fight's copy that was ready was started here: %u", foe.starts);
    // a release below 0 on a character of this party: left out; a release it can count, a new row and another actor
    // stay as the game has them
    uint64_t ally = place(1, 0), skell;
    put32(entry_at(3) + 0x10, actor_new(&skell));
    Cpu change = {0};
    change.x[30] = GAME(0x441554), change.x[0] = ally, change.x[2] = (uint32_t)-1;
    rt_coop_enemy_counted(&change);
    CHECK((int32_t)change.x[2] == 0, "a copy's release below 0 was kept: %d", (int32_t)change.x[2]);
    change.x[0] = skell, change.x[2] = (uint32_t)-1, rt_coop_enemy_counted(&change);
    CHECK((int32_t)change.x[2] == 0, "a Skell's release below 0 was kept: %d", (int32_t)change.x[2]);
    put32(ally + 0x2c0, 1), change.x[0] = ally, change.x[2] = (uint32_t)-2, rt_coop_enemy_counted(&change);
    CHECK((int32_t)change.x[2] == -1, "a release of more rows than counted: %d", (int32_t)change.x[2]);
    change.x[2] = (uint32_t)-1, rt_coop_enemy_counted(&change);
    CHECK((int32_t)change.x[2] == -1, "a release that can be counted was changed: %d", (int32_t)change.x[2]);
    put32(ally + 0x2c0, 0), change.x[2] = 1, rt_coop_enemy_counted(&change);
    CHECK(change.x[2] == 1, "a new row was changed");
    change.x[0] = ally + 0x1000, change.x[2] = (uint32_t)-1, rt_coop_enemy_counted(&change);
    CHECK((int32_t)change.x[2] == -1, "an actor outside the party was changed");
    change.x[0] = ally, change.x[30] = GAME(0x441000), change.x[2] = (uint32_t)-1, rt_coop_enemy_counted(&change);
    CHECK((int32_t)change.x[2] == -1, "another caller's change was changed");
    put32(entry_at(1) + 0xc, 0), put32(entry_at(3) + 0x10, 0);
    coop_game_room(0, 0);
    steps(30);
    foe.on = 0;
}

// A placement's spawning update of that spawner on this game: 1 when the hook keeps it from running.
static int boss_update(uint64_t spawner) {
    Cpu at = {0};
    at.x[0] = spawner, at.x[30] = GAME(0x382aac);
    return rt_coop_enemy_placement(&at);
}
// The spawn from that update, at x, z, of enemy `data`, with the row's network argument: the body it was answered
// with, 0 for none, -1: not answered.
static int64_t boss_spawn_as(uint16_t data, float x, float z, unsigned network) {
    float at[3] = {x, 0, z};
    memcpy((void *)(uintptr_t)GAME(BOSS_AT + 0xf000), at, 12);
    Cpu c = {0};
    c.x[0] = GAME(BOSS_AT + 0xf100), c.x[3] = data, c.x[4] = GAME(BOSS_AT + 0xf000), c.x[30] = GAME(0x384bac);
    c.x[6] = network;
    return rt_coop_enemy_spawn(&c) ? (int64_t)c.x[0] : -1;
}
static int64_t boss_spawn(uint16_t data, float x, float z) { return boss_spawn_as(data, x, z, 0); }
// A joined game (station 2) whose spawner 2, made with those flags, size class and row, took the owner's living boss
// `data`: the spawn was answered with the copy, and the spawner holds it. The spawner; the copy and its handle.
static uint64_t boss_taken(uint16_t flags, uint8_t size, unsigned row, uint16_t data, unsigned network, uint64_t *copy,
                           uint32_t *handle) {
    party_reset(0);
    foes_reset();
    memset(&boss, 0, sizeof boss);
    uint64_t s = boss_make(2, flags, size, row, data, 10, 10);
    joined_room(2, 1);
    put8(GAME(CTRL + 0x10e8), 0);
    uint64_t o = foe_object(0, 0x1000000000001ull, 1, 0, data, 45);
    foe.objects = 1, foe_arrived(o), foe_read(o, 0x3b00d8), steps(1);
    *handle = get32(foe_list() + 0xe40 + 8ull * get8(foe_list() + 0xe46));
    *copy = coop_actor(*handle);
    // the spawn's own place may be a random one in the row's area, distant from the spawner's point
    CHECK(*copy && !boss_update(s) && boss_spawn_as(data, 900, 900, network) == (int64_t)*copy,
          "the boss %u was not taken", data);
    boss_hold(s, *handle);
    return s;
}
static int boss_condition(uint64_t spawner, uint64_t *answer) {
    Cpu c = {0};
    c.x[0] = spawner;
    int answered = rt_coop_boss_condition(&c);
    *answer = c.x[0];
    return answered;
}
// The joined game's last requests to the owner, as the owner reads them; how many stand.
static unsigned boss_told(CoopBossRequest *first) {
    int at = sent_world_type(HOST, TYPE_BOSSES);
    if (!at) return 0;
    unsigned n = 0, records = (unsigned)(sent[at - 1].size - HEADER) / COOP_BOSS_BYTES;
    for (unsigned i = 0; i < records && i < 2; i++) {     // the record keeps 64 bytes: two requests
        CoopBossRequest r;
        if (coop_boss_decode(sent[at - 1].bytes + HEADER + i * COOP_BOSS_BYTES, &r) && n++ == 0 && first) *first = r;
    }
    return n;
}
static uint16_t boss_story;     // the story number the joined game's requests carry
static void story_put(uint16_t number) { put16(GAME(SAVE_AT) + 0x7867a, number); }
static void boss_ask(unsigned station, uint32_t sequence, uint16_t serial, unsigned row, uint16_t data) {
    uint8_t m[HEADER + COOP_BOSS_REQUESTS * COOP_BOSS_BYTES] = {DOMAIN_WORLD, TYPE_BOSSES};
    memcpy(m + 4, &sequence, 4);
    CoopBossRequest r = {serial, 5, (uint16_t)row, data, {10, 0, 10}, boss_story};
    coop_boss_encode(&r, m + HEADER);
    coop_game_message(&members[station], COOP_WIRE_STATE, m, sizeof m);
}

static void bosses(void) {
    // the wire and the rules
    CoopBossRequest r = {7, 5, 602, 4076, {1, 2, 3}, 0x1234}, back;
    uint8_t bytes[COOP_BOSS_BYTES];
    coop_boss_encode(&r, bytes);
    CHECK(coop_boss_decode(bytes, &back) && !memcmp(&r, &back, sizeof r), "a request read back");
    r.serial = 0, coop_boss_encode(&r, bytes);
    CHECK(!coop_boss_decode(bytes, &back), "a request without a serial was read");
    r.serial = 7, r.place[1] = NAN, coop_boss_encode(&r, bytes);
    CHECK(!coop_boss_decode(bytes, &back), "a request with no place was read");
    CHECK(coop_boss_spawner(1, 0, 0) && coop_boss_spawner(0, 1, 1) && !coop_boss_spawner(0, 1, 0) &&
          !coop_boss_spawner(0, 0, 1), "coop_boss_spawner");
    CHECK(coop_boss_verdict(0, 0, 0, 0, 0, 0) == COOP_BOSS_NONE, "coop_boss_verdict: none");
    CHECK(coop_boss_verdict(1, 0, 1, 0, 0, 0) == COOP_BOSS_THERE, "coop_boss_verdict: there");
    CHECK(coop_boss_verdict(1, 0, 0, 1, 0, 1) == COOP_BOSS_THERE, "coop_boss_verdict: queued");
    CHECK(coop_boss_verdict(1, 1, 0, 0, 0, 0) == COOP_BOSS_OWN, "coop_boss_verdict: own");
    CHECK(coop_boss_verdict(1, 0, 0, 0, 5, 0) == COOP_BOSS_BUSY && coop_boss_verdict(1, 0, 0, 1, 0, 0) == COOP_BOSS_ASK,
          "coop_boss_verdict: busy, ask");
    CHECK(coop_boss_stands(1, 0, 0) && coop_boss_stands(0, 1, 0) && !coop_boss_stands(1, 1, 1) &&
          !coop_boss_stands(0, 0, 0), "coop_boss_stands");

    // a joined game: its spawners wait, a boss's spawner waits for the owner's copy and then holds it
    party_reset(0);
    foes_reset();
    memset(&boss, 0, sizeof boss);
    boss_rows(12, 30, 32), boss_rows(13, 0, 0);
    uint64_t plain = boss_make(0, 0, 0, 12, 999, 10, 10), big = boss_make(1, 0, 4, 12, 998, 10, 10);
    uint64_t quest = boss_make(2, 1, 0, 12, 4076, 10, 10), cond = boss_make(3, 0, 4, 13, 734, 400, 400);
    joined_room(2, 1);
    put8(GAME(CTRL + 0x10e8), 0);
    story_put(6);
    steps(1);
    CHECK(boss_update(plain) && boss_update(big), "a spawner of this game's ran while the owner's enemies are shown");
    CHECK(boss_update(quest) && boss_update(cond), "a boss's spawner ran without the owner's boss");
    steps(2);
    CoopBossRequest told;
    CHECK(boss_told(&told) == 2 && told.bank == 5 && told.row == 12 && told.data == 4076 && told.place[0] == 10 &&
          told.story == 6,
          "the owner was not asked for the bosses: %u", boss_told(NULL));
    CHECK(log_has("a boss of this game's (4076, bank 5 row 12) waits for the owner's") &&
          log_has("a boss of this game's (734, bank 5 row 13)"), "the waits were not told");
    // a node whose timer runs is not the next one: the spawner waits for the enemy of the one after it
    uint64_t later = boss_spawner(4);
    boss_make(4, 1, 0, 12, 500, 10, 10);
    uint64_t second = later + 0x440, timers = later + 0x800;
    put64(second, later + 0x400), put64(later + 0x420, second), put8(second + 0x10, 1);
    put8(later + 0xea, 1), put8(later + 0xeb, 1);
    memcpy((void *)(uintptr_t)(later + 0x88 + 0x1c), &(uint16_t){4077}, 2);
    float running = 5;
    memcpy((void *)(uintptr_t)timers, &running, 4), put32(timers + 0x28 + 4, 0);
    put64(later + 0x228 + 0x28, timers + 0x28);
    CHECK(boss_update(later) && log_has("(4077, bank 5 row 12) waits"),
          "the next enemy was not the one whose time came");
    // in order: the first node, and none while nothing is queued
    put8(later + 0x2a9, 1);
    put32(later + 0x1cc, 0);
    unsigned waits_told = (unsigned)strlen(logged);
    CHECK(boss_update(later) && strlen(logged) == waits_told, "a spawner with nothing queued ran, or asked");
    // the owner's boss comes as a copy near the spawner: the update runs, and its spawn holds the copy
    uint64_t o = foe_object(0, 0x1000000000001ull, 1, 0, 4076, 45);
    foe.objects = 1, foe_arrived(o), foe_read(o, 0x3b00d8), steps(1);
    CHECK(foe.built == 1, "the owner's boss was not built");
    uint32_t handle = get32(foe_list() + 0xe40 + 8ull * get8(foe_list() + 0xe46));
    uint64_t copy = coop_actor(handle);
    CHECK(!boss_update(quest), "a boss's spawner waited with the owner's boss here");
    CHECK(boss_spawn(999, 12, 8) == 0, "a spawn of another enemy than the one read for it took the boss");
    CHECK(!boss_update(quest), "a boss's spawner waited with the owner's boss here, again");
    CHECK(boss_spawn(4076, 12, 8) == (int64_t)copy && log_has("(4076, bank 5 row 12) is the owner's"),
          "the spawn was not answered with the owner's boss");
    CHECK(boss_spawn(4076, 12, 8) == -1, "a spawn no boss's spawner let run was answered");
    steps(12);
    CHECK(boss_told(&told) == 1 && told.data == 734 && !told.story, "the boss held is still asked for: %u", boss_told(NULL));
    // another spawner of the same enemy: the copy is held, so it waits
    uint64_t again = boss_make(5, 1, 0, 12, 4076, 10, 10);
    CHECK(boss_update(again), "a second spawner took a boss that is held");
    // a boss that died is left as the game has it at the end
    put32(get64(copy + 0x200) + 0x250, 0);
    coop_game_room(0, 0);
    steps(30);
    CHECK(foe.retired == 1 && boss.removals == 0 && boss.requests == 0, "a dead boss's copy left its spawner: %u %u",
          boss.removals, boss.requests);
    CHECK(!boss_update(plain) && !boss_update(quest), "a spawner held after the end");

    // a living boss's copy leaves its spawner before it is retired, and the spawner is asked for its boss again
    quest = boss_taken(1, 0, 12, 4076, 0, &copy, &handle);
    coop_game_room(0, 0);
    steps(30);
    CHECK(foe.retired == 1 && boss.removals == 1 && boss.retired_then == 0,
          "the boss's copy did not leave first: %u %u %u", foe.retired, boss.removals, boss.retired_then);
    CHECK(boss.requests == 1 && boss.request_args[0] == quest && boss.request_args[1] == 0x64 &&
          boss.request_args[2] == 1 &&
          log_has("leaves this game's spawner (bank 5 row 12) alive: the spawner is asked"),
          "the spawner was not asked again: %u", boss.requests);
    uint16_t flags;
    memcpy(&flags, (void *)(uintptr_t)(quest + 0x2a8), 2);
    CHECK((flags & 0x21) == 1 && !get32(quest + 0x214), "the spawner was left extinct: %04x", flags);
    CHECK(!boss_update(quest), "the spawner held after the end");

    // At the enemy limit (the manager's word clear) the placement's update of a spawner runs no spawner of size class 1
    // or 2: the hook runs a boss's spawner whose owner's copy stands near, as the original would at its time
    {
        Cpu at = {0};
        party_reset(0);
        foes_reset();
        memset(&boss, 0, sizeof boss);
        quest = boss_make(3, 1, 0, 12, 4076, 10, 10);
        joined_room(2, 1);
        put8(GAME(CTRL + 0x10e8), 0);
        uint64_t o = foe_object(0, 0x1000000000001ull, 1, 0, 4076, 45);
        foe.objects = 1, foe_arrived(o), foe_read(o, 0x3b00d8), steps(1);
        copy = coop_actor(get32(foe_list() + 0xe40 + 8ull * get8(foe_list() + 0xe46)));
        CHECK(copy != 0, "the owner's boss was not built");
        put32(quest + 0x168, 1), put8(quest + 0x2ac, 1);
        unsigned before = boss.updates;
        at.x[0] = quest;
        put32(GAME(0x26e1db0), 1), rt_coop_enemy_spawners(&at);
        CHECK(boss.updates == before, "a spawner ran by the hook below the limit");
        put32(GAME(0x26e1db0), 0);
        uint64_t plain = boss_make(4, 0, 0, 12, 4076, 10, 10);       // no boss's spawner
        put32(plain + 0x168, 1), put8(plain + 0x2ac, 1), at.x[0] = plain, rt_coop_enemy_spawners(&at);
        CHECK(boss.updates == before, "a spawner that is no boss's ran at the limit");
        at.x[0] = quest;
        float later = 2;
        memcpy((void *)(uintptr_t)(quest + 0x2a4), &later, 4), rt_coop_enemy_spawners(&at);
        CHECK(boss.updates == before, "a spawner ran at the limit before its time");
        later = 0, memcpy((void *)(uintptr_t)(quest + 0x2a4), &later, 4);
        put8(quest + 0x2ac, 4), rt_coop_enemy_spawners(&at);
        CHECK(boss.updates == before, "a spawner of another class ran at the limit");
        put8(quest + 0x2ac, 1), put16(quest + 0x2a8, 0x21), rt_coop_enemy_spawners(&at);
        CHECK(boss.updates == before, "a spawner marked not to run ran at the limit");
        put16(quest + 0x2a8, 1), logged[0] = 0, rt_coop_enemy_spawners(&at);
        CHECK(boss.updates == before + 1 && boss.updated == quest,
              "a boss's spawner with the owner's copy near did not run at the limit");
        // the line comes once the update's spawn took the copy, not for an update the hook ran that placed nothing
        CHECK(!log_has("ran at the enemy limit"), "the enemy limit's line came before a copy was taken");
        CHECK(boss_spawn(4076, 12, 8) == (int64_t)copy, "the update the hook ran was not answered with the copy");
        CHECK(log_has("ran at the enemy limit"), "no line for the copy taken at the enemy limit");
        // an ordinary update's take after that is not said to be at the limit
        put32(GAME(0x26e1db0), 1);
        uint64_t second = boss_make(5, 1, 0, 13, 4077, 40, 40);
        uint64_t o2 = foe_object(1, 0x1000000000002ull, 1, 0, 4077, 45);
        foe.objects = 2, foe_arrived(o2), foe_read(o2, 0x3b00d8), steps(1);
        logged[0] = 0;
        CHECK(!boss_update(second) && boss_spawn(4077, 40, 40) > 0 && log_has("is the owner's") &&
              !log_has("ran at the enemy limit"), "an ordinary take was logged as one at the enemy limit");
        put32(GAME(0x26e1db0), 1);
        coop_game_room(0, 0);
        steps(30);
    }

    // during the session: a boss's copy the owner removes (it walked or warped away) leaves its spawner while its body
    // is still here, so the spawner's script does not read the handle as its boss beaten; one whose object still
    // stands stays, and it leaves only once
    for (unsigned how = 0; how < 2; how++) {
        quest = boss_taken(1, 0, 12, 4076, 0, &copy, &handle);
        uint64_t o = foe_object_at(0);
        steps(5);
        CHECK(boss.removals == 0 && boss.requests == 0, "a standing boss's copy left its spawner (%u)", how);
        if (how == 0) put32(o + 0x1900 + 0xc, 2);                         // the owner's record: removed
        else memset((void *)(uintptr_t)(o - 0x20), 0, FOE_OBJECT_BYTES);  // the object: gone
        logged[0] = 0;
        steps(1);
        CHECK(coop_actor(handle) && foe.retired == 0 && boss.removals == 1 && boss.retired_then == 0 &&
              boss.requests == 1 && boss.request_args[0] == quest &&
              log_has("leaves this game's spawner (bank 5 row 12) alive: the spawner is asked"),
              "a removed boss's copy did not leave its spawner while here (%u): %u %u", how, boss.removals,
              boss.requests);
        memcpy(&flags, (void *)(uintptr_t)(quest + 0x2a8), 2);
        CHECK((flags & 0x21) == 1 && !get32(quest + 0x214), "the spawner was left counting it (%u): %04x", how, flags);
        steps(5);
        CHECK(boss.removals == 1 && boss.requests == 1, "the copy left its spawner twice (%u)", how);
        int held = boss_update(quest);
        int64_t answered = boss_spawn(4076, 12, 8);
        CHECK(held && answered == -1, "the spawner took the removed copy again (%u): %d %lld", how, held,
              (long long)answered);
        coop_game_room(0, 0);
        steps(30);
        CHECK(boss.removals == 1, "the end took a copy out again that had left (%u)", how);
    }
    // a removed copy whose body went with this game's world and whose object stands again at the owner is built
    // again in its slot, and is the owner's standing boss once more: the spawner takes it
    {
        quest = boss_taken(1, 0, 12, 4076, 0, &copy, &handle);
        uint64_t o = foe_object_at(0);
        put32(o + 0x1900 + 0xc, 2), steps(1);
        CHECK(boss.removals == 1 && boss_update(quest) && boss_spawn(4076, 12, 8) == -1,
              "the removed copy was not kept from its spawner");
        unsigned built = foe.built;
        actor_gone(handle), put32(o + 0x1900 + 0xc, 0);
        own_player(), steps(40);
        CHECK(foe.built == built + 1, "the removed copy was not built again in a new world: %u", foe.built - built);
        uint64_t again = coop_actor(get32(foe_list() + 0xe40 + 8ull * get8(foe_list() + 0xe46)));
        int held = boss_update(quest);
        int64_t answered = boss_spawn(4076, 12, 8);
        CHECK(again && !held && answered == (int64_t)again, "a copy built again stayed removed: %d %lld", held,
              (long long)answered);
        coop_game_room(0, 0);
        steps(30);
    }
    // an enemy's copy that no spawner holds: the owner's removal is the game's alone
    party_reset(0);
    foes_reset();
    memset(&boss, 0, sizeof boss);
    joined_room(2, 1);
    put8(GAME(CTRL + 0x10e8), 0);
    {
        uint64_t o = foe_object(0, 0x1000000000001ull, 1, 0, 4032, 45);
        foe.objects = 1, foe_arrived(o), foe_read(o, 0x3b00d8), steps(1);
        put32(o + 0x1900 + 0xc, 2), steps(2);
        CHECK(foe.built == 1 && boss.removals == 0 && boss.requests == 0, "a plain copy's removal reached a spawner");
        coop_game_room(0, 0);
        steps(30);
    }

    // a boss's spawner no script asked for (a quest's condition enables it; here its row also asks for a network
    // enemy): its living copy leaves it too, or it would keep counting it; the request is the script's, so none here
    boss_rows(13, 0, 0);
    cond = boss_taken(0, 4, 13, 734, 1, &copy, &handle);
    coop_game_room(0, 0);
    steps(30);
    CHECK(foe.retired == 1 && boss.removals == 1 && boss.retired_then == 0 && boss.requests == 0 &&
          !get32(cond + 0x214) && log_has("(bank 5 row 13) alive: the spawner places its own at its own time"),
          "the condition boss's copy did not leave its spawner: %u %u %u", foe.retired, boss.removals, boss.requests);
    // the spawner noted with the copy is written to only while it is still that spawner: its row, its bank's rows
    // loaded, the copy in its list
    for (unsigned gone = 0; gone < 3; gone++) {
        quest = boss_taken(1, 0, 12, 4076, 0, &copy, &handle);
        if (gone == 0) put32(quest + 0x44, 77);                         // another spawner lies there now
        if (gone == 1) put32(GAME(BOSS_ROWS + 0x10), 6);                // its bank is not a loaded one
        if (gone == 2) put64(quest + 0x500, quest + 0x500);             // it does not hold the copy
        logged[0] = 0;
        coop_game_room(0, 0);
        steps(30);
        put32(GAME(BOSS_ROWS + 0x10), 5);
        memcpy(&flags, (void *)(uintptr_t)(quest + 0x2a8), 2);
        CHECK(foe.retired == 1 && boss.removals == 0 && boss.requests == 0 && flags == 1 &&
              log_has("its spawner (bank 5 row 12) is not here now"),
              "a spawner that is not the copy's any more was written to (%u): %u %u", gone, boss.removals,
              boss.requests);
    }

    // waits: with more spawners waiting than requests fit, none is pushed out (the message stays as it is), and a
    // spawner whose update no longer comes gives its request up
    party_reset(0);
    foes_reset();
    memset(&boss, 0, sizeof boss);
    for (unsigned i = 0; i < 10; i++) boss_make(i, 1, 0, 12, (uint16_t)(4000 + i), 10, 10);
    joined_room(2, 1);
    put8(GAME(CTRL + 0x10e8), 0);
    steps(1);
    for (unsigned i = 0; i < 8; i++) CHECK(boss_update(boss_spawner(i)), "a boss's spawner ran");
    steps(1);
    unsigned messages = sent_count_of(HOST, TYPE_BOSSES);
    for (unsigned n = 0; n < 5; n++) {
        for (unsigned i = 0; i < 10; i++) CHECK(boss_update(boss_spawner(i)), "a boss's spawner ran");
        steps(1);
    }
    CHECK(sent_count_of(HOST, TYPE_BOSSES) <= messages + 1 && log_has("more than 8 bosses of this game's wait") &&
          !log_has("(4008, bank 5 row 12) waits") && !log_has("(4009, bank 5 row 12) waits"),
          "the requests changed while more spawners waited than fit: %u messages in 5 frames",
          sent_count_of(HOST, TYPE_BOSSES) - messages);
    for (unsigned n = 0; n < COOP_BOSS_STALE + 5; n++) boss_update(boss_spawner(9)), steps(1);
    CHECK(log_has("(4009, bank 5 row 12) waits") && boss_told(&told) == 1 && told.data == 4009,
          "the spawners that no longer wait kept their requests: %u", boss_told(NULL));
    coop_game_room(0, 0);
    steps(30);

    // the owner: a joined game asks for a boss of a spawner whose own condition keeps it
    party_reset(0);
    foes_reset();
    memset(&boss, 0, sizeof boss);
    uint64_t mine = boss_make(0, 0, 0, 12, 4076, 10, 10), other = boss_make(1, 0, 0, 14, 734, 0, 0);
    put32(mine + 0x1cc, 0), put32(other + 0x1cc, 0);
    boss_manager(2);
    players_room(1);
    put8(GAME(CTRL + 0x10e8), 1);
    steps(1);
    uint64_t answer;
    CHECK(!boss_condition(mine, &answer), "the condition answered before a request");
    boss_ask(2, 1, 1, 12, 4076), steps(1);
    CHECK(boss.requests == 1 && boss.request_args[0] == mine && boss.request_args[1] == 0x64 &&
          boss.request_args[2] == 1 &&
          log_has("station 2 asks for the boss 4076 (bank 5 row 12): its spawner is asked for it"),
          "the owner's spawner was not asked: %u", boss.requests);
    CHECK(boss_condition(mine, &answer) && answer == 1 && !boss_condition(other, &answer),
          "the condition of the spawner asked for");
    boss_ask(2, 2, 1, 12, 4076), steps(2);
    CHECK(boss.requests == 1, "the same request asked twice");
    // its enemy goes: the spawner is extinct, and the condition is the game's own again
    put16(mine + 0x2a8, 0x20);
    CHECK(!boss_condition(mine, &answer), "the condition answered for an extinct spawner");
    put16(mine + 0x2a8, 1);
    CHECK(!boss_condition(mine, &answer), "the condition answered after its request ended");
    // a spawner whose enemy lives, whose own condition passes, that is not here, that is being removed
    put32(mine + 0x214, 1), boss_ask(2, 3, 2, 12, 4076), steps(1);
    CHECK(boss.requests == 1 && log_has("it is there or on its way"), "a living boss asked for");
    put32(mine + 0x214, 0), boss.own = 1, boss_ask(2, 4, 3, 12, 4076), steps(1);
    CHECK(boss.requests == 1 && log_has("this game places it at its own time"), "a boss of the owner's own asked for");
    boss.own = 0, boss_ask(2, 5, 4, 40, 4076), steps(1);
    CHECK(boss.requests == 1 && log_has("no such spawner here"), "a spawner that is not here");
    put8(mine + 0x2ac, 4), put16(mine + 0x2a8, 0), boss_ask(2, 6, 5, 12, 4076), steps(2);
    CHECK(boss.requests == 1 && log_has("being removed"), "a spawner being removed was asked");
    put8(mine + 0x2ac, 0), steps(3);
    CHECK(boss.requests == 1, "a request was looked at again before it came again");
    boss_ask(2, 7, 5, 12, 4076), steps(1);
    CHECK(boss.requests == 2, "a request was not asked again once its spawner could take it: %u", boss.requests);
    // a spawner that is not loaded yet is found once it is; the look comes with the requests, not with every frame
    unsigned walks = boss.walks;
    boss_ask(2, 8, 6, 40, 4078), steps(4);
    CHECK(boss.requests == 2 && boss.walks == walks + 1, "a spawner that is not here: %u requests, %u looks",
          boss.requests, boss.walks - walks);
    uint64_t distant = boss_make(2, 0, 0, 40, 4078, 0, 0);
    put32(distant + 0x1cc, 0);
    boss_manager(3);
    boss_ask(2, 9, 6, 40, 4078), steps(1);
    CHECK(boss.requests == 3 && boss.request_args[0] == distant, "a spawner was not asked once it was loaded: %u",
          boss.requests);
    boss_ask(2, 10, 6, 40, 4078), steps(1);
    CHECK(boss.requests == 3, "a request the spawner took was asked again");
    // a boss that is there and goes later is asked for then
    put32(distant + 0x214, 1), boss_ask(2, 11, 7, 40, 4078), steps(1);
    CHECK(boss.requests == 3, "a living boss asked for");
    put32(distant + 0x214, 0), boss_ask(2, 12, 7, 40, 4078), steps(1);
    CHECK(boss.requests == 4, "a boss that was there and went was not asked for: %u", boss.requests);
    // the owner's story is past a boss: its condition passes, and nothing asks for it any more. After ten looks that
    // found it so in a row the spawner is asked; a boss that stood there in between, or another request, starts over
    enum { OF_FLAGS = 0x2a8 };
    uint32_t q = 13;
    uint16_t bits;
    boss_rows(40, 0, 0), put16(distant + OF_FLAGS, 1), boss.own = 1, story_put(8), boss_story = 6;
    for (unsigned k = 0; k < 9; k++) boss_ask(2, q++, 8, 40, 4078), steps(1);
    CHECK(boss.requests == 4, "the owner's own game got no time: %u", boss.requests);
    put32(distant + 0x214, 1), boss_ask(2, q++, 8, 40, 4078), steps(1);
    put32(distant + 0x214, 0);
    for (unsigned k = 0; k < 9; k++) boss_ask(2, q++, 8, 40, 4078), steps(1);
    CHECK(boss.requests == 4, "a boss that stood there did not start the wait over: %u", boss.requests);
    for (unsigned k = 0; k < 9; k++) boss_ask(2, q++, 9, 40, 4078), steps(1);
    CHECK(boss.requests == 4, "another request went on with the old one's wait: %u", boss.requests);
    boss_ask(2, q++, 9, 40, 4078), steps(1);
    CHECK(boss.requests == 5 && boss.request_args[0] == distant,
          "a boss the owner's story is past was not asked for: %u", boss.requests);
    boss_ask(2, q++, 9, 40, 4078), steps(1);
    CHECK(boss.requests == 5, "it was asked for twice");
    // while it stands its spawner is as the game has it; once it is beaten the bits are as they were before
    put16(distant + OF_FLAGS, 0x109), put32(distant + 0x214, 1), steps(2);
    memcpy(&bits, (void *)(uintptr_t)(distant + OF_FLAGS), 2);
    CHECK(bits == 0x109, "the bits of a boss that stands were changed: %#x", bits);
    put16(distant + OF_FLAGS, 0x128), put32(distant + 0x214, 0), steps(1);
    memcpy(&bits, (void *)(uintptr_t)(distant + OF_FLAGS), 2);
    CHECK(bits == 0x101, "the owner's spawner kept a trace of the other game's boss: %#x", bits);
    // one the owner has beaten itself is beaten again afterwards, also when the game that asked left before its end
    put16(distant + OF_FLAGS, 0x28);
    for (unsigned k = 0; k < 10; k++) boss_ask(2, q++, 10, 40, 4078), steps(1);
    CHECK(boss.requests == 6, "a boss the owner has beaten was not asked for: %u", boss.requests);
    coop_bosses_left(2);
    put16(distant + OF_FLAGS, 1), put32(distant + 0x214, 1), steps(1);
    put16(distant + OF_FLAGS, 0x20), put32(distant + 0x214, 0), steps(1);
    memcpy(&bits, (void *)(uintptr_t)(distant + OF_FLAGS), 2);
    CHECK(bits == 0x28, "the owner's beaten boss is not marked as before: %#x", bits);
    // the owner's own quest asks for it while it stands: its end is the owner's too, and nothing is put back
    Cpu request = {0};
    request.x[0] = distant;
    put16(distant + OF_FLAGS, 1);
    for (unsigned k = 0; k < 10; k++) boss_ask(2, q++, 20, 40, 4078), steps(1);
    CHECK(boss.requests == 7, "the boss was not asked for: %u", boss.requests);
    put16(distant + OF_FLAGS, 9), put32(distant + 0x214, 1), steps(1);
    rt_coop_boss_requested(&request);
    put16(distant + OF_FLAGS, 0x28), put32(distant + 0x214, 0), steps(1);
    memcpy(&bits, (void *)(uintptr_t)(distant + OF_FLAGS), 2);
    CHECK(bits == 0x28, "the owner's quest lost the boss it had asked for: %#x", bits);
    // it goes without being beaten: it is done with then, and a later one is the owner's
    put16(distant + OF_FLAGS, 1);
    for (unsigned k = 0; k < 10; k++) boss_ask(2, q++, 21, 40, 4078), steps(1);
    CHECK(boss.requests == 8, "the boss was not asked for: %u", boss.requests);
    put16(distant + OF_FLAGS, 9), put32(distant + 0x214, 1), steps(1);
    put32(distant + 0x214, 0), steps(1);
    memcpy(&bits, (void *)(uintptr_t)(distant + OF_FLAGS), 2);
    CHECK(bits == 1, "a boss that went left its mark: %#x", bits);
    put16(distant + OF_FLAGS, 0x28), steps(1);
    memcpy(&bits, (void *)(uintptr_t)(distant + OF_FLAGS), 2);
    CHECK(bits == 0x28, "the owner's own kill was taken back: %#x", bits);
    // its bank is unloaded: it is done with, and what is loaded there next is not written to
    put16(distant + OF_FLAGS, 1);
    for (unsigned k = 0; k < 10; k++) boss_ask(2, q++, 22, 40, 4078), steps(1);
    CHECK(boss.requests == 9, "the boss was not asked for: %u", boss.requests);
    put32(GAME(BOSS_ROWS + 0x10), 6), steps(1), put32(GAME(BOSS_ROWS + 0x10), 5);
    put16(distant + OF_FLAGS, 0x28), steps(1);
    memcpy(&bits, (void *)(uintptr_t)(distant + OF_FLAGS), 2);
    CHECK(bits == 0x28, "a spawner of a bank loaded again was written to: %#x", bits);
    // never: the owner at the same story step or behind, a boss no script asked for there or here
    static const struct { uint16_t owner, joined, flags; } never[] = {{8, 8, 1}, {6, 8, 1}, {8, 0, 1}, {8, 6, 0}};
    for (unsigned n = 0; n < sizeof never / sizeof never[0]; n++) {
        story_put(never[n].owner), boss_story = never[n].joined, put16(distant + OF_FLAGS, never[n].flags);
        for (unsigned k = 0; k < 25; k++) boss_ask(2, q++, (uint16_t)(11 + n), 40, 4078), steps(1);
        CHECK(boss.requests == 9, "case %u: a boss that is the owner's own to place was asked for", n);
    }
    story_put(0), boss_story = 0;
    boss.own = 0;
    // another game's message: none from the owner itself, the end clears what was asked
    coop_game_room(0, 0);
    steps(30);
    CHECK(!boss_condition(mine, &answer), "the condition answered after the end");

    // a game that leaves the room: what it asked for is forgotten, and the next game at its station is heard from its
    // first request on
    party_reset(0);
    foes_reset();
    memset(&boss, 0, sizeof boss);
    mine = boss_make(0, 0, 0, 12, 4076, 10, 10), other = boss_make(1, 0, 0, 14, 734, 0, 0);
    put32(mine + 0x1cc, 0), put32(other + 0x1cc, 0);
    boss_manager(2);
    players_room(2);
    put8(GAME(CTRL + 0x10e8), 1);
    steps(1);
    boss_ask(2, 1, 1, 12, 4076), steps(1);
    CHECK(boss.requests == 1 && boss_condition(mine, &answer), "the owner's spawner was not asked in a room of three");
    member(2, 0), steps(2);
    CHECK(!boss_condition(mine, &answer), "the condition answered for a game that left");
    member(2, 1), status(2, BOTH), steps(22);
    boss_ask(2, 1, 1, 14, 734), steps(1);
    CHECK(boss.requests == 2 && boss.request_args[0] == other,
          "the first request of a new game at that station was skipped: %u", boss.requests);
    coop_game_room(0, 0);
    steps(30);
    foe.on = 0;
}

// A partner's mustache and beard: every game tells every other its player's, and the styles go on the model of that
// member's character only.
static unsigned stands_in(unsigned entry) { int leaving; return coop_players_station_in(entry, &leaving); }
static uint32_t face_drawn[120];     // by model: what its last loop drew, Mustache | Beard << 8
static void face_loop(unsigned i) {
    uint32_t w[2] = {0, 0};
    coop_facial_loop(face.model[i].ctl);
    face_drawn[i] = coop_facial_worn(face.model[i].ctl, face.mod, w) ? w[0] | w[1] << 8 : 0;
    face.model[i].dirty = 0;
}
static unsigned face_built(uint64_t ctl, int entry) {       // the game builds a model and runs its loop
    unsigned i = 0;
    while (i < face.models && face.model[i].ctl != ctl) i++;
    if (i == face.models) face.models++;
    face.model[i].ctl = ctl, face.model[i].entry = entry;
    face_loop(i);
    return i;
}
static void face_steps(unsigned n) {
    while (n--) {
        step(100);
        for (unsigned i = 0; i < face.models; i++)
            if (face.model[i].dirty && face.idle) {
                coop_facial_loop(face.model[i].ctl), coop_facial_loop(face.model[i].ctl), face.model[i].dirty = 0;
            } else if (face.model[i].dirty) {       // the game begins the loop twice for one dirty bit, and one of them sets the pieces: here
                static unsigned second;     // the first and the second by turns
                if (second ^= 1) coop_facial_loop(face.model[i].ctl), face_loop(i);
                else face_loop(i), coop_facial_loop(face.model[i].ctl);
            }
    }
}
static void face_message(unsigned domain, unsigned station, uint32_t sequence, const uint8_t *f, size_t size) {
    uint8_t m[HEADER + 24] = {(uint8_t)domain, TYPE_FACIAL};
    memcpy(m + 4, &sequence, 4), memcpy(m + HEADER, f, size);
    coop_game_message(&members[station], COOP_WIRE_STATE, m, HEADER + size);
}
#define STYLES 0x6f9959d2fc1c5c69ull
static void face_says(unsigned station, uint32_t sequence, unsigned mustache, unsigned beard, uint64_t styles) {
    uint8_t f[COOP_FACIAL_BYTES] = {(uint8_t)mustache, (uint8_t)beard};
    memcpy(f + 4, &styles, 8);
    face_message(DOMAIN_LOOKS, station, sequence, f, sizeof f);
}
static unsigned faces_told(unsigned station) {
    unsigned n = 0;
    for (unsigned i = 0; i < sent_count; i++) n += sent[i].station == station && sent[i].bytes[0] == DOMAIN_LOOKS && sent[i].bytes[1] == TYPE_FACIAL;
    return n;
}
static int face_told(unsigned station, unsigned mustache, unsigned beard, uint64_t styles) {   // the last one
    for (unsigned i = sent_count; i-- > 0;)
        if (sent[i].station == station && sent[i].bytes[0] == DOMAIN_LOOKS && sent[i].bytes[1] == TYPE_FACIAL)
            return sent[i].kind == COOP_WIRE_STATE && sent[i].size == HEADER + 12 &&
                   sent[i].bytes[HEADER] == mustache && sent[i].bytes[HEADER + 1] == beard &&
                   !sent[i].bytes[HEADER + 2] && !sent[i].bytes[HEADER + 3] && !memcmp(sent[i].bytes + HEADER + 4, &styles, 8);
    return 0;
}
static void all_arrive(unsigned last) {
    for (unsigned s = 2; s <= last; s++) arrives(s), read_player(s);
    face_steps(6);
    for (int i = 0; i < 12; i++) {
        for (unsigned s = 2; s <= last; s++) read_player(s);
        face_steps(3);
    }
}
#define DRAWN(i, m, b) (face_drawn[i] == ((m) | (b) << 8))
// More avatars than the list has room for, before anybody told a style: the member's model, built first, is not dropped.
static void facial_crowd(void) {
    memset(&face, 0, sizeof face), memset(face_drawn, 0, sizeof face_drawn);
    face.mod = 1, face.have[0] = 4, face.have[1] = 8, face.styles = STYLES;
    party_reset(0);
    players_room(1), all_arrive(2);
    unsigned entry = 0;
    for (unsigned e = 1; e < 4; e++) if (stands_in(e) == 2) entry = e;
    CHECK(entry, "nobody stands there");
    // a hit on it goes to its game, whatever the table by player number has; the other entries keep the table's answer
    CHECK(record_goes(entry, ~0ull) == 2 && record_goes(entry, 4) == 2, "a hit on station 2's player goes to %llu",
          (unsigned long long)record_goes(entry, ~0ull));
    for (unsigned e = 0; e < 6; e++)
        if (e != entry) CHECK(record_goes(e, ~0ull) == ~0ull && record_goes(e, 1) == 1, "entry %u's records were sent on", e);
    unsigned first = face_built(0xa000, (int)entry);
    for (unsigned i = 0; i < 80; i++) {
        face_built(0x10000 + 0x100 * i, 0);
        if (i % 2) face_steps(1);       // two of them an update, twice what is asked
    }
    face_says(2, 1, 2, 3, STYLES), face_steps(200);
    CHECK(DRAWN(first, 2, 3), "the member's model, listed before a crowd: %#x", face_drawn[first]);
    CHECK(!log_has("avatars listed"), "%s", logged);
    // a crowd that comes all at once drops it, and the log says so
    for (unsigned i = 0; i < 70; i++) coop_facial_loop(0x20000 + 0x100 * i);
    face_steps(1);
    CHECK(log_has("more than 64 avatars listed"), "a full list is not logged");
    coop_game_room(0, 0);
    steps(15);
    party_reset(0);
}

// A partner's first pick comes together with other looks: its old model was never asked about, and its record stayed.
static void facial_first_pick(void) {
    memset(&face, 0, sizeof face), memset(face_drawn, 0, sizeof face_drawn);
    face.mod = 1, face.have[0] = 4, face.have[1] = 8, face.styles = STYLES;
    party_reset(0);
    players_room(1), all_arrive(2);
    unsigned entry = 0;
    for (unsigned e = 1; e < 4; e++) if (stands_in(e) == 2) entry = e;
    unsigned before = face_built(0xa000, (int)entry);
    uint64_t o = holder(entry);
    uint32_t old = in_entry(entry);
    face_steps(5);
    CHECK(!face.asked, "asked before anyone told a style");
    put8(o + 0x1a5d, (uint8_t)(get8(o + 0x1a5d) + 1)), face_steps(1);
    CHECK(!stands_in(entry), "the character is taken out");
    CHECK(record_goes(entry, ~0ull) == 2, "its game hears of it no more while it is built again");
    put64(coop_actor(old) + 0x1c8, 0), put64(coop_actor(old) + 0x1d0, 0), face_steps(2);
    coop_facial_loop(face.model[before].ctl);   // and once more right before it goes
    go(old), face_steps(4);
    come(entry, o), face_steps(4);
    CHECK(stands_in(entry) == 2, "the new character stands there");
    face_says(2, 1, 2, 3, STYLES), face_steps(30);
    CHECK(face.asked && !face.redraws, "%u writes to the model from before the new looks", face.redraws);
    unsigned after = face_built(0xb000, (int)entry);
    face_steps(8);
    CHECK(DRAWN(after, 2, 3) && DRAWN(before, 0, 0), "the new looks' model: %#x %#x", face_drawn[after], face_drawn[before]);

    // the same when a member that told no style leaves and another takes the entry
    face_says(2, 2, 0, 0, STYLES), face_steps(20);
    member(2, 0), face_steps(20), member(2, 1), status(2, BOTH), all_arrive(2);
    unsigned quiet = face_built(0xc000, (int)entry);
    face.asked = 0, face_steps(5);
    CHECK(!face.asked, "asked while nobody has a style");
    member(2, 0), face_steps(1);
    CHECK(!stands_in(entry) && in_entry(entry), "one that leaves still has its character for a while");
    coop_facial_loop(face.model[quiet].ctl);    // a redraw from before runs its loop now
    face_steps(20), member(2, 1), status(2, BOTH), all_arrive(2);
    CHECK(stands_in(entry) == 2, "the next member stands in another entry");
    face.redraws = 0, face_says(2, 1, 1, 4, STYLES), face_steps(30);
    CHECK(face.asked && !face.redraws, "%u writes to the model of one that left", face.redraws);
    unsigned next = face_built(0xd000, (int)entry);
    face_steps(8);
    CHECK(DRAWN(next, 1, 4) && DRAWN(quiet, 0, 0), "the next member's model: %#x %#x", face_drawn[next], face_drawn[quiet]);
    coop_game_room(0, 0);
    steps(15);
    party_reset(0);
}

static void facial(void) {
    // what this game tells
    memset(&face, 0, sizeof face), memset(face_drawn, 0, sizeof face_drawn);
    party_reset(0);
    players_room(2);
    face_steps(30);
    CHECK(!faces_told(2) && !faces_told(3), "told a face without the head mod");
    face.mod = 1, face.have[0] = 4, face.have[1] = 8, face.styles = STYLES, face.style[0] = 2, face.style[1] = 7;
    face_steps(1);
    CHECK(faces_told(2) == 1 && faces_told(3) == 1 && face_told(2, 2, 7, STYLES) && face_told(3, 2, 7, STYLES), "what it told");
    face_steps(5);
    CHECK(faces_told(2) == 1, "told again within a second");
    face_steps(6);
    CHECK(faces_told(2) == 2, "not repeated after a second: %u", faces_told(2));
    face.style[1] = 3, face_steps(1);
    CHECK(faces_told(2) == 3 && face_told(2, 2, 3, STYLES), "a pick that changed was not told at once");
    // one that comes later is told at once
    member(4, 1), status(4, BOTH), face_steps(2);
    CHECK(face_told(4, 2, 3, STYLES), "a member that came later was not told");
    // the mod turned off: told as none, so the others take the styles off
    face.mod = 0, face_steps(2);
    CHECK(face_told(2, 0, 0, 0), "the mod turned off was not told");
    face.mod = 1;

    // whose model: the members at 2, 3 and 4 stand in entries 3, 2 and 1
    all_arrive(4);
    CHECK(holder(3) == object_at(2) && holder(2) == object_at(3) && holder(1) == object_at(4), "who stands where");
    unsigned a = face_built(0xa000, -1), b = face_built(0xb000, 2), cockpit = face_built(0xa800, 3);
    face.model[cockpit].cockpit = 1;
    unsigned hired = face_built(0xc000, 0), unknown = face_built(0xd000, -1);
    face.asked = 0, face_steps(20);
    CHECK(!face.asked && !face.redraws, "%u questions while no member told a face", face.asked);
    face_says(2, 1, 4, 5, STYLES);
    unsigned questions = face.asked;
    face_steps(1);
    CHECK(face.asked <= questions + 1, "%u questions in one update", face.asked - questions);
    face_steps(7);
    CHECK(DRAWN(cockpit, 4, 5) && DRAWN(b, 0, 0) && DRAWN(a, 0, 0), "one member told: %#x %#x %#x", face_drawn[cockpit],
          face_drawn[b], face_drawn[a]);
    face.model[a].entry = 3, face_steps(8);       // the record that names the model is there now
    CHECK(DRAWN(a, 4, 5), "a model named later: %#x", face_drawn[a]);
    face_says(3, 1, 0, 8, STYLES), face_steps(8);
    CHECK(DRAWN(b, 0, 8) && DRAWN(a, 4, 5), "the second member: %#x %#x", face_drawn[b], face_drawn[a]);
    face_steps(200);
    CHECK(DRAWN(hired, 0, 0) && DRAWN(unknown, 0, 0), "a hired avatar or an unknown one: %#x %#x", face_drawn[hired],
          face_drawn[unknown]);
    face.asked = 0, face.redraws = 0, face_steps(100);
    CHECK(!face.asked && !face.redraws, "nothing changed: %u questions, %u redraws", face.asked, face.redraws);
    // a pick that changed, and an older message after it
    face_says(2, 5, 1, 2, STYLES), face_steps(8);
    CHECK(DRAWN(a, 1, 2) && DRAWN(cockpit, 1, 2) && DRAWN(b, 0, 8), "a pick that changed");
    face_says(2, 4, 3, 3, STYLES), face_steps(8);
    CHECK(DRAWN(a, 1, 2), "an older message was taken");

    // no styles any more: taken off, with one redraw a model
    face.redraws = 0, face_says(2, 6, 0, 0, STYLES), face_steps(30);
    CHECK(DRAWN(a, 0, 0) && DRAWN(cockpit, 0, 0) && face.redraws == 2, "no styles any more: %#x %#x, %u redraws", face_drawn[a],
          face_drawn[cockpit], face.redraws);
    // a request that sets no pieces at all: given up after eight tries, and the next change is drawn
    face.redraws = 0, face.idle = 1, face_says(2, 7, 3, 3, STYLES), face_steps(60);
    CHECK(DRAWN(a, 0, 0) && face.redraws == 16, "loops that set nothing: %#x, %u redraws", face_drawn[a], face.redraws);
    face.idle = 0, face_says(2, 8, 2, 3, STYLES), face_steps(8);
    CHECK(DRAWN(a, 2, 3) && DRAWN(cockpit, 2, 3), "the change after them: %#x %#x", face_drawn[a], face_drawn[cockpit]);
    // a redraw the game loses is asked for again, and one that never works is given up
    face.lose = 2, face_says(2, 9, 4, 4, STYLES), face_steps(20);
    CHECK(DRAWN(a, 4, 4) && DRAWN(cockpit, 4, 4), "a lost redraw: %#x %#x", face_drawn[a], face_drawn[cockpit]);
    face.lose = 1000, face.redraws = 0, face_says(2, 10, 1, 2, STYLES), face_steps(200);
    CHECK(face.redraws == 16, "%u redraws that never came", face.redraws);
    face.lose = 0, face_says(2, 11, 2, 2, STYLES), face_steps(8), face_says(2, 12, 1, 2, STYLES), face_steps(8);
    CHECK(DRAWN(a, 1, 2), "a change after them: %#x", face_drawn[a]);
    // a peer that changes its styles with every message: a model redraws four times a second at most
    face.redraws = 0;
    for (unsigned i = 0; i < 20; i++) face_says(2, 13 + i, 1 + i % 2, 2, STYLES), face_steps(1);
    CHECK(face.redraws <= 16, "%u redraws in two seconds", face.redraws);
    face_says(2, 33, 1, 2, STYLES), face_steps(8);
    // new gear: a new model of the same kind takes the old one's place, which the game freed and is not written to again
    face_built(0xe000, 3);
    unsigned dressed = face.models - 1;
    face_steps(8), face.model[a].dirty = 0, face_says(2, 34, 3, 2, STYLES);
    for (unsigned i = 0; i < 8; i++) {
        face_steps(1);
        CHECK(DRAWN(a, 1, 2), "the model before the gear changed was asked to redraw");
    }
    CHECK(DRAWN(dressed, 3, 2) && DRAWN(cockpit, 3, 2), "the new gear's model: %#x %#x", face_drawn[dressed], face_drawn[cockpit]);
    face_built(0xa000, 3), face_says(2, 35, 1, 2, STYLES), face_steps(16);
    CHECK(DRAWN(a, 1, 2), "a model at the first address again: %#x", face_drawn[a]);

    // what is no such message changes nothing
    static const struct { const char *what; uint8_t f[COOP_FACIAL_BYTES + 1]; size_t size; unsigned domain; } bad[] = {
        {"no fields", {0}, 0, DOMAIN_LOOKS},
        {"a short one", {3, 3, 0, 0, 0x69, 0x5c, 0x1c, 0xfc, 0xd2, 0x59, 0x99}, COOP_FACIAL_BYTES - 1, DOMAIN_LOOKS},
        {"a mustache no mod has", {AVATAR_BEARD_MAX_MUSTACHES + 1, 3, 0, 0, 0x69, 0x5c, 0x1c, 0xfc, 0xd2, 0x59, 0x99, 0x6f}, 12, DOMAIN_LOOKS},
        {"a beard no mod has", {3, AVATAR_BEARD_MAX_BEARDS + 1, 0, 0, 0x69, 0x5c, 0x1c, 0xfc, 0xd2, 0x59, 0x99, 0x6f}, 12, DOMAIN_LOOKS},
        {"byte 2", {3, 3, 1, 0, 0x69, 0x5c, 0x1c, 0xfc, 0xd2, 0x59, 0x99, 0x6f}, 12, DOMAIN_LOOKS},
        {"byte 3", {3, 3, 0, 1, 0x69, 0x5c, 0x1c, 0xfc, 0xd2, 0x59, 0x99, 0x6f}, 12, DOMAIN_LOOKS},
        {"a domain this build does not know", {3, 3, 0, 0, 0x69, 0x5c, 0x1c, 0xfc, 0xd2, 0x59, 0x99, 0x6f}, 12, 9},
    };
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        face_message(bad[i].domain, 2, 100 + i, bad[i].f, bad[i].size), face_steps(8);
        CHECK(DRAWN(a, 1, 2), "%s was taken: %#x", bad[i].what, face_drawn[a]);
    }
    face_says(2, 46, 2, 1, STYLES), face_steps(8);
    CHECK(DRAWN(a, 2, 1), "a message after refused ones, whose sequence does not count");
    uint8_t longer[COOP_FACIAL_BYTES + 4] = {3, 4, 0, 0, 0x69, 0x5c, 0x1c, 0xfc, 0xd2, 0x59, 0x99, 0x6f, 9, 9, 9, 9};
    face_message(DOMAIN_LOOKS, 2, 47, longer, sizeof longer), face_steps(8);
    CHECK(DRAWN(a, 3, 4), "a newer build's longer message");
    // A game's own answer to a domain it does not know, which is an older build's to this one: nothing at all.
    unsigned before = sent_count;
    uint8_t topic[HEADER + 3] = {9, TYPE_TOPIC, 0, 0, 0xff, 0xff, 0, 0, 1};
    coop_game_message(&members[2], COOP_WIRE_STATE, topic, sizeof topic), step(1);
    for (unsigned i = before; i < sent_count; i++)
        CHECK(sent[i].bytes[0] != DOMAIN_SESSION || sent[i].bytes[1] != TYPE_TOPIC_HAVE, "an unknown domain was answered");
    // styles this game does not have
    face_says(2, 48, 3, 4, STYLES + 1), face_steps(8);
    CHECK(DRAWN(a, 0, 0) && DRAWN(b, 0, 8), "styles of another list: %#x", face_drawn[a]);
    face_says(2, 49, 3, 4, 0), face_steps(8);
    CHECK(DRAWN(a, 0, 0), "styles of no list");
    face.styles = 0, face_steps(8);
    CHECK(DRAWN(a, 0, 0), "a list without a hash on both sides");
    face.styles = STYLES;
    face_says(2, 50, 3, 4, STYLES), face.have[0] = 2, face_steps(8);
    CHECK(DRAWN(a, 0, 0), "a mustache past this game's count: %#x", face_drawn[a]);
    face.have[0] = 4, face.have[1] = 3, face_steps(8);
    CHECK(DRAWN(a, 0, 0), "a beard past this game's count: %#x", face_drawn[a]);
    face.have[1] = 8;
    face_says(2, 51, 3, 4, STYLES), face_steps(8);
    CHECK(DRAWN(a, 3, 4), "styles this game has again");
    // the viewer's mod off and on between two updates, with the pieces set meanwhile
    uint32_t none[2];
    CHECK(!coop_facial_worn(0xa000, 0, none), "drawn with the mod off");
    face.redraws = 0, face_steps(8);
    CHECK(face.redraws == 1 && DRAWN(a, 3, 4), "%u redraws after the mod was off for a moment", face.redraws);
    // and for longer
    face.mod = 0, face_steps(8);
    CHECK(DRAWN(a, 0, 0) && DRAWN(b, 0, 0), "without the mod");
    face.mod = 1, face_steps(8);
    CHECK(DRAWN(a, 3, 4) && DRAWN(b, 0, 8), "the mod on again");

    // another model built at a member's address right after its redraw: the next update finds out
    face_says(2, 52, 3, 5, STYLES), face_steps(1);
    face_built(0xa000, 0), face_steps(1);
    CHECK(DRAWN(a, 0, 0), "another model within the redraw's time kept the styles: %#x", face_drawn[a]);
    face_built(0xa000, 3), face_says(2, 53, 3, 4, STYLES), face_steps(6);
    CHECK(DRAWN(a, 3, 4), "the member's model again: %#x", face_drawn[a]);
    // a map jump: the models are built again, and at the addresses of others
    face_built(0xa000, 2), face_built(0xb000, 0), face_built(0xc000, 3);
    CHECK(DRAWN(a, 0, 0) && DRAWN(b, 0, 0), "a model built at another's address began with its styles");
    face_steps(8);
    CHECK(DRAWN(a, 0, 8) && DRAWN(b, 0, 0) && DRAWN(hired, 3, 4), "built again: %#x %#x %#x", face_drawn[a], face_drawn[b],
          face_drawn[hired]);
    // freed and its record gone, with no loop since: asked again before the redraw, it is not written to
    face.model[a].entry = -1, face.redraws = 0, face_says(3, 60, 0, 7, STYLES), face_steps(20);
    CHECK(!face.redraws && DRAWN(a, 0, 8), "%u writes to a freed model", face.redraws);
    face_built(0xa000, 2), face_says(3, 61, 0, 8, STYLES), face_steps(8);
    CHECK(DRAWN(a, 0, 8), "the member's model after it: %#x", face_drawn[a]);
    // the freed model's record answered for the new one at first
    face_built(0xb000, 3), face_steps(8);
    CHECK(DRAWN(b, 3, 4), "what the old record says");
    face.model[b].entry = 0, face_steps(20);
    CHECK(DRAWN(b, 0, 0), "a citizen kept a member's styles: %#x", face_drawn[b]);
    // and the other way: a record of another says no member's at first
    face_built(0xb000, 0), face_steps(4), face.model[b].entry = 3, face_steps(30);
    CHECK(DRAWN(b, 3, 4), "a member's model behind an old record: %#x", face_drawn[b]);
    // Models a member had while nobody told a style, whose records stayed: the newest is dressed, no other is written to.
    face_says(2, 54, 0, 0, STYLES), face_says(3, 62, 0, 0, STYLES), face_steps(30);
    unsigned was[3];
    for (unsigned i = 0; i < 3; i++) was[i] = face_built(0x20000 + 0x1000 * i, 3), face_steps(4);
    face_says(2, 55, 2, 3, STYLES);
    for (unsigned i = 0; i < 40; i++) {
        face_steps(1);
        CHECK(DRAWN(was[0], 0, 0) && DRAWN(was[1], 0, 0), "a freed model was asked to redraw");
    }
    CHECK(DRAWN(was[2], 2, 3), "the newest model: %#x", face_drawn[was[2]]);
    // the newest one's address is a citizen's now: the older ones do not come back
    face_built(0x22000, 0), face_says(2, 56, 3, 3, STYLES), face_steps(40);
    CHECK(DRAWN(was[0], 0, 0) && DRAWN(was[1], 0, 0) && DRAWN(was[2], 0, 0), "a freed model came back");
    // nor does one that was known for long when the newer one came
    face_built(0x21000, 3), face_steps(30), face_built(0x22000, 3), face_steps(30), face_built(0x22000, 0);
    face_says(2, 57, 4, 3, STYLES), face_steps(40);
    CHECK(DRAWN(was[1], 3, 3), "the model from before the gear changed came back: %#x", face_drawn[was[1]]);
    // a hired avatar where the member's model before was, whose record answers at first: the member's own stays listed
    face_built(0x21000, 3), face_steps(30), face_built(0x20000, 3), face_steps(4);
    face.model[was[0]].entry = 0, face_steps(40), face_says(2, 58, 4, 4, STYLES), face_steps(8);
    CHECK(DRAWN(was[1], 4, 4) && DRAWN(was[0], 0, 0), "after another's wrong answer: %#x %#x", face_drawn[was[1]], face_drawn[was[0]]);
    // the styles go off although whose model it is was not known at that moment, and nobody has any
    face.model[was[1]].entry = -1, face_says(2, 59, 0, 0, STYLES), face_steps(2);
    face.model[was[1]].entry = 3, face_steps(40);
    CHECK(DRAWN(was[1], 0, 0), "styles that were taken off stayed: %#x", face_drawn[was[1]]);

    face_says(2, 60, 3, 4, STYLES), face_says(3, 63, 0, 8, STYLES), face_steps(8);
    face_built(0xc000, 3), face_steps(16);
    // many others around: the members' models stay listed
    for (unsigned i = 0; i < 80; i++) face_built(0x10000 + 0x100 * i, 0), face_steps(1);
    face_says(2, 61, 1, 1, STYLES), face_steps(8);
    CHECK(DRAWN(hired, 1, 1) && DRAWN(a, 0, 8), "a member's model in a crowd: %#x %#x", face_drawn[hired], face_drawn[a]);

    // A member's looks change: the game takes its character out and builds it again. Its freed model's record still names the
    // member, and is not written to; the new model is dressed.
    uint64_t o = holder(2);
    uint32_t old = in_entry(2);
    CHECK(stands_in(2) == 3, "who stands in entry 2");
    put8(o + 0x1a5d, (uint8_t)(get8(o + 0x1a5d) + 1)), face_steps(1);
    coop_facial_loop(face.model[a].ctl);        // a redraw from before runs its loop now, and lists the old model again
    CHECK(!stands_in(2), "a character that is taken out still stands there");
    face.redraws = 0, face_says(3, 64, 2, 2, STYLES), face_steps(10);
    put64(coop_actor(old) + 0x1c8, 0), put64(coop_actor(old) + 0x1d0, 0), face_steps(2), go(old), face_steps(4);
    CHECK(!face.redraws && DRAWN(a, 0, 8), "%u writes to the model of the old looks", face.redraws);
    come(2, o), face_steps(4);
    CHECK(stands_in(2) == 3, "the character with the new looks does not stand there");
    unsigned anew = face_built(0xf800, 2);
    face_steps(8);
    CHECK(DRAWN(anew, 2, 2) && DRAWN(a, 0, 8), "the new looks' model: %#x, the old one's %#x", face_drawn[anew], face_drawn[a]);

    // one leaves: its styles go off, and the next at its station has none until it tells its own, from its first message on
    face.redraws = 0;
    member(2, 0), face_steps(20);
    CHECK(!face.redraws && DRAWN(a, 0, 8), "%u writes to the models of one that left", face.redraws);
    member(2, 1), status(2, BOTH);
    face_built(0xf000, 3);                      // built before its player is known to stand there
    unsigned early = 0;
    while (face.model[early].ctl != 0xf000) early++;
    face_says(3, 65, 0, 6, STYLES), face_steps(20);
    all_arrive(2);
    unsigned entry = 0;
    for (unsigned e = 1; e < 4; e++) if (stands_in(e) == 2) entry = e;
    CHECK(entry == 3, "the member that came back stands in entry %u", entry);
    face_says(2, 1, 1, 1, STYLES), face_steps(40);
    CHECK(DRAWN(early, 1, 1), "a model built before its player stood there: %#x", face_drawn[early]);
    member(2, 0), face_steps(20), member(2, 1), status(2, BOTH), all_arrive(2);
    face.redraws = 0, face_says(2, 1, 3, 3, STYLES), face_steps(80);
    CHECK(!face.redraws, "%u writes to models from before the member came back", face.redraws);
    member(2, 0), face_steps(20), member(2, 1), status(2, BOTH), all_arrive(2);
    face_built(0xc000, 3), face_steps(5);
    CHECK(DRAWN(hired, 0, 0), "the styles of the one before it: %#x", face_drawn[hired]);
    face_says(2, 1, 2, 2, STYLES), face_steps(8);
    CHECK(DRAWN(hired, 2, 2), "the first message of the one that came back: %#x", face_drawn[hired]);

    // the end: nothing told, nothing drawn, and nothing left for the next session
    uint32_t w[2];
    CHECK(coop_facial_worn(0xf800, 1, w), "a member's model before the end");
    coop_game_room(0, 0);
    face_steps(30);
    unsigned n = faces_told(3);
    face_says(3, 50, 3, 3, STYLES), face_steps(20);
    CHECK(faces_told(3) == n && !coop_facial_worn(0xf800, 1, w), "after the end");
    CHECK(!locked, "a lock is held");
    party_reset(0);
    players_room(1), all_arrive(2);
    face_built(0xc000, 3), face_steps(5);
    CHECK(DRAWN(hired, 0, 0), "the last session's styles: %#x", face_drawn[hired]);
    coop_game_room(0, 0), steps(30);
    memset(&face, 0, sizeof face);
}

// ---- levels: a character's fighter part and its numbers object, whose maxima the part has only once it was made again
enum { LEVEL_VTABLES = 0x583c000, LEVEL_CALLS = 0x5f00000, PART_IN = 0x320, NUMBERS_IN = 0x3a0, NUMBERS_CLASS = 0x800 };
static struct { int refreshed, foreign; uint64_t last; } lv;
static uint64_t fighter(unsigned e, uint32_t hp, uint32_t most, uint32_t tp) {   // the character in entry e fights
    uint64_t a = coop_actor(in_entry(e)), part = a + PART_IN, numbers = a + NUMBERS_IN;
    for (unsigned slot = 0; slot < 0x200; slot += 8) {
        put64(GAME(LEVEL_VTABLES) + slot, GAME(LEVEL_CALLS) + slot);
        put64(GAME(LEVEL_VTABLES) + NUMBERS_CLASS + slot, GAME(LEVEL_CALLS) + NUMBERS_CLASS + slot);
    }
    put64(a + 0x200, part), put64(part, GAME(LEVEL_VTABLES)), put64(numbers, GAME(LEVEL_VTABLES) + NUMBERS_CLASS);
    put32(part + 8, hp), put32(part + 12, most), put32(part + 16, tp), put32(part + 20, 3000);
    return part;
}
static int level_call(uint64_t fn, const uint64_t *a, uint64_t *result) {
    *result = 0;
    if (fn == 0x2007b0) return *result = a[1] == 0x26 && get64(a[0]) == GAME(LEVEL_VTABLES), 1;
    if (fn == 0x1ef060) return *result = a[0] + NUMBERS_IN, 1;
    if (fn < LEVEL_CALLS || fn >= LEVEL_CALLS + 0x1000) return 0;
    uint64_t part = a[0], numbers = part - PART_IN + NUMBERS_IN;
    switch (fn - LEVEL_CALLS) {
    case NUMBERS_CLASS + 0x110: put32(a[0] + 8, (uint32_t)a[1]); return 1;
    case 0xc8:              // the part's numbers from its level: 100 HP and 1000 TP a level
        CHECK(!a[1], "a refresh that gives the HP back");
        put32(part + 12, 100 * get32(numbers + 8)), put32(part + 20, 1000 * get32(numbers + 8));
        lv.refreshed++, lv.last = part;
        return 1;
    case 0xf0: put32(part + 8, (uint32_t)a[1]); return 1;
    case 0xf8: *result = get32(part + 8); return 1;
    case 0x110: *result = get32(part + 12); return 1;
    case 0x150: put32(part + 16, (uint32_t)a[1]); return 1;
    case 0x158: *result = get32(part + 16); return 1;
    case 0x178: *result = get32(part + 20); return 1;
    default: lv.foreign++; return 1;
    }
}
static void levels_say(unsigned station, uint32_t sequence, unsigned l0, unsigned l1, unsigned l2, unsigned l3, size_t size) {
    uint8_t m[HEADER + 8] = {DOMAIN_LOOKS, TYPE_LEVELS};
    memcpy(m + 4, &sequence, 4);
    m[HEADER] = (uint8_t)l0, m[HEADER + 1] = (uint8_t)l1, m[HEADER + 2] = (uint8_t)l2, m[HEADER + 3] = (uint8_t)l3;
    coop_game_message(&members[station], COOP_WIRE_STATE, m, HEADER + size);
}
static unsigned levels_told(unsigned station, const uint8_t **last) {
    unsigned n = 0;
    for (unsigned i = 0; i < sent_count; i++)
        if (sent[i].station == station && sent[i].bytes[0] == DOMAIN_LOOKS && sent[i].bytes[1] == TYPE_LEVELS) {
            CHECK(sent[i].kind == COOP_WIRE_STATE && sent[i].size == HEADER + 4, "the message: %u bytes", (unsigned)sent[i].size);
            *last = sent[i].bytes + HEADER, n++;
        }
    return n;
}
static int levels_are(const uint8_t *f, unsigned l0, unsigned l1, unsigned l2, unsigned l3) {
    return f && f[0] == l0 && f[1] == l1 && f[2] == l2 && f[3] == l3;
}
static void save_level(unsigned number, unsigned level) { put8(GAME(SAVE_AT) + 0xf8 + 0x7f8 * number + 0x7a, (uint8_t)level); }
#define FIGHTS(part, hp, most, tp) (get32((part) + 8) == (hp) && get32((part) + 12) == (most) && get32((part) + 16) == (tp))

static void levels_of_the_owner(void) {
    // told: the player's own character and the companions shown, by their number, not by the entry
    const uint8_t *f = NULL;
    party_reset(1u << 1 | 1u << 2);
    memset(&lv, 0, sizeof lv);
    players_room(1);
    uint64_t p2 = arrives(2);
    for (int i = 0; i < 12; i++) read_player(2), steps(1);
    CHECK(holder(3) == p2 && !levels_told(2, &f), "told levels of a save that has none");
    put16(coop_actor(in_entry(1)) + 0x28c, 7), put16(coop_actor(in_entry(2)) + 0x28c, 0x17);
    save_level(0, 5), save_level(7, 9), save_level(1, 60), save_level(0x17, 50);
    steps(1);
    CHECK(levels_told(2, &f) == 1 && levels_are(f, 5, 9, 0, 0), "told %u times", levels_told(2, &f));
    steps(5);
    CHECK(levels_told(2, &f) == 1, "told again within a second");
    steps(6);
    CHECK(levels_told(2, &f) == 2, "not repeated after a second: %u", levels_told(2, &f));
    save_level(7, 10), steps(1);
    CHECK(levels_told(2, &f) == 3 && levels_are(f, 5, 10, 0, 0), "a companion's new level was not told at once");
    member(3, 1), status(3, BOTH), steps(2);
    CHECK(levels_told(3, &f) && levels_are(f, 5, 10, 0, 0), "a member that came later was not told");

    // taken: the copy's record, numbers and maximum, the same share of its HP, no TP over the maximum
    uint64_t data = data_at(3), part = fighter(3, 125, 250, 3000);
    put8(data + 0x7a, 1);
    levels_say(2, 10, 2, 0, 0, 0, 4), steps(1);
    CHECK(get8(data + 0x7a) == 2 && lv.refreshed == 1 && lv.last == part && FIGHTS(part, 100, 200, 2000),
          "level 2: HP %u of %u, TP %u", get32(part + 8), get32(part + 12), get32(part + 16));
    CHECK(log_has("station 2's player is level 2 now, was 1 (HP 100 of 200, were 125 of 250)"), "%s", logged);
    steps(20);
    CHECK(lv.refreshed == 1, "made again with no new level: %d", lv.refreshed);
    levels_say(2, 9, 8, 0, 0, 0, 4), steps(1);
    CHECK(get8(data + 0x7a) == 2, "an older message was taken");
    levels_say(2, 11, 8, 0, 0, 0, 3), steps(1);
    CHECK(get8(data + 0x7a) == 2, "a short message was taken");
    levels_say(2, 12, 100, 0, 0, 0, 4), steps(1);
    CHECK(get8(data + 0x7a) == 2 && lv.refreshed == 1, "level 100 was taken");
    levels_say(2, 13, 0, 0, 0, 0, 4), steps(1);
    CHECK(get8(data + 0x7a) == 2 && lv.refreshed == 1, "level 0 was taken");
    levels_say(2, 14, 10, 90, 90, 90, 6), steps(1);
    CHECK(get8(data + 0x7a) == 10 && FIGHTS(part, 500, 1000, 2000), "a longer message: HP %u", get32(part + 8));
    CHECK(get8(data_at(1) + 0x7a) != 90 && get8(data_at(2) + 0x7a) != 90, "a joiner set the owner's companions");
    // somebody with little HP left does not fall by it; somebody down stays down
    put32(part + 8, 1);
    levels_say(2, 15, 3, 0, 0, 0, 4), steps(1);
    CHECK(FIGHTS(part, 1, 300, 2000), "the last HP: %u", get32(part + 8));
    put32(part + 8, 0);
    levels_say(2, 16, 4, 0, 0, 0, 4), steps(1);
    CHECK(FIGHTS(part, 0, 400, 2000), "somebody down: HP %u", get32(part + 8));
    // a character whose fighter part is not there yet gets it once it is
    put64(coop_actor(in_entry(3)) + 0x200, 0);
    levels_say(2, 17, 6, 0, 0, 0, 4), steps(3);
    CHECK(get8(data + 0x7a) == 4, "a record changed without its part");
    part = fighter(3, 400, 400, 0), steps(1);
    CHECK(get8(data + 0x7a) == 6 && FIGHTS(part, 600, 600, 0), "the part that came later: HP %u", get32(part + 8));
    // the next one at a station that somebody left does not get the last one's
    member(2, 0), steps(15);
    member(2, 1), status(2, BOTH), steps(5);
    p2 = arrives(2);
    for (int i = 0; i < 12; i++) read_player(2), steps(1);
    unsigned e = 0;
    while (e < 4 && holder(e) != p2) e++;
    CHECK(e < 4, "the player is not back: %s", logged);
    if (e < 4) {
        int before = lv.refreshed;
        put8(data_at(e) + 0x7a, 30), fighter(e, 100, 100, 0), steps(3);
        CHECK(get8(data_at(e) + 0x7a) == 30 && lv.refreshed == before, "the last one's level at that station was kept");
        levels_say(2, 1, 31, 0, 0, 0, 4), steps(1);
        CHECK(get8(data_at(e) + 0x7a) == 31, "a new member's first message was taken for an old one");
    }
    CHECK(!lv.foreign, "%d calls of the part that nobody asked for", lv.foreign);
    coop_game_room(0, 0);
    steps(20);
}

static void levels_on_a_joined_game(void) {
    const uint8_t *f = NULL;
    party_reset(1u << 1 | 1u << 2);
    memset(&lv, 0, sizeof lv);
    save_level(0, 12);
    joined_room(2, 1);
    uint64_t c1 = companion_arrives(1, 1), c2 = companion_arrives(1, 2), p1 = arrives(1);
    for (int i = 0; i < 14; i++) read_object(c1), read_object(c2), read_player(1), steps(3);
    CHECK(holder(1) == c1 && holder(2) == c2 && holder(3) == p1, "shown: %s", logged);
    CHECK(levels_told(1, &f) && levels_are(f, 12, 0, 0, 0), "a joiner told companions");
    uint64_t own1 = fighter(1, 100, 100, 0), own2 = fighter(2, 100, 100, 0), player = fighter(3, 100, 100, 0);
    levels_say(1, 500, 20, 21, 22, 23, 4), steps(1);
    CHECK(get8(data_at(1) + 0x7a) == 21 && get8(data_at(2) + 0x7a) == 22 && get8(data_at(3) + 0x7a) == 20,
          "the owner's: %u %u %u", get8(data_at(1) + 0x7a), get8(data_at(2) + 0x7a), get8(data_at(3) + 0x7a));
    CHECK(FIGHTS(own1, 2100, 2100, 0) && FIGHTS(own2, 2200, 2200, 0) && FIGHTS(player, 2000, 2000, 0), "their HP");
    CHECK(log_has("station 1's companion 1 is level 21 now"), "%s", logged);
    CHECK(get8(GAME(SAVE_AT) + 0xf8 + 0x7a) == 12, "the player's own level in the save changed");
    coop_game_room(0, 0);
    steps(30);
}

int main(void) {
#ifdef _WIN32
    void *at = VirtualAlloc((void *)(uintptr_t)MOD_MAIN_BASE, GUEST_BYTES, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    void *at = mmap((void *)(uintptr_t)MOD_MAIN_BASE, GUEST_BYTES, PROT_READ | PROT_WRITE,
                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
#endif
    if (at != (void *)(uintptr_t)MOD_MAIN_BASE) {
        printf("no memory at the game's address\n");
        return 2;
    }
    game_setup();
    if (!coop_game_register("test")) return 2;
    CHECK(answer_rows == 17, "%d answer rows", answer_rows);
    CHECK(cross_found, "Cross's party entry is not always looked for as offline");
    no_room();
    own_party();
    travel_answers();
    host_of_three();
    joining();
    publishing();
    failing();
    too_much();
    three_players();
    skells();
    skell_looks();
    riding_check();
    other_looks();
    one_request();
    ends_between_two_millis();
    old_session_in_a_new_room();
    left_in_a_move();
    interrupted();
    companions();
    owner_companions();
    owner_companion_skells();
    joiner_companion_skells();
    world_state();
    range();
    travel_with_owner();
    lifts();
    enemies();
    fights_of_the_owner();
    fights_on_a_joined_game();
    bosses();
    facial();
    facial_crowd();
    facial_first_pick();
    levels_of_the_owner();
    levels_on_a_joined_game();
    printf("coop_game_check: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
