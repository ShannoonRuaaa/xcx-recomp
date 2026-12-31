// The room owner's enemies on the other games (coop_enemies.h, docs/sim-online/enemies.md).
//
// In an online mission the host's enemies are network objects of type 4, and the other games show copies of them. A
// placement spawn (main+0x384c60) takes that path when its network argument is set and a session is up: it creates the
// object through the interface (main+0x443de8), builds the body with a network part (main+0xfd4b4) and ties the
// two. In the open world every placement passes 0 there (main+0x384aa0 takes it from the placement's row), so each game
// makes its own enemies, and two games roll the same placement differently (one placement gave three of one enemy on
// one game and five of another on the other). So the owner's world is the shared one:
// - on the owner's game a placement's spawn gets the network argument while the session is up, and the objects of the
//   enemies it made are updated each frame, which the online controller does only in a mission (as for the players);
// - a game that joined spawns nothing from its own placements while the session is up, and builds a copy of each of the
//   owner's enemies whose object it has read, with the game's own builder (main+0x124360, what the game uses for a
//   mission's copies): it finds the object, builds the body with the object's enemy, scale and level, and enters it in
//   the list of remote enemies, which has room for 64 and takes the next one from a stack it does not check
//   (main+0x37dfec), so a copy is built only while that stack has one.
// The enemies that stood before the session were spawned locally. The owner gives each its object afterwards, nearest
// first, with the same call the network spawn makes (main+0x443de8), and the network part the network spawn's body
// gets.
// That call needs the placement each came from (bank, ordinal), its enemy and its scale, which only the spawn knows: so
// from the start of the game, while the co-op add-on is on, the spawns of placements are noted (main+0xfcc90 is told
// the enemy and its scale, main+0x384f70 the body and its placement).
// Hits, deaths and rewards across games are a later step; an enemy the owner removes is removed from the others by the
// game's own removal of its object.
#include "coop_enemies.h"

#include <math.h>
#include <stdatomic.h>
#include <string.h>

#include "coop_bosses.h"
#include "coop_guest.h"
#include "coop_wire.h"

#define ENEMY_VTABLE COOP_MAIN(0x1c557f8)
enum {
    CONTROLLER_MEMBERS = 0x10e8, CONTROLLER_OWN_PASS = 0x10e9, CONTROLLER_INTERFACE = 0x10f0,
    INTERFACE_EVENTS = 0x21,
    OBJECT_CONTROL = 0x10, OBJECT_ID = 0x20, OBJECT_STATION = 0x28, OBJECT_OWN = 0x30, OBJECT_RECORD = 0x38,
    OBJECT_KEYS = 0x58, OBJECT_TOKEN = 0x60, OBJECT_STATE = 0x64, OBJECT_SCALE = 0x180, OBJECT_DATA = 0x21a,
    OBJECT_LEVEL = 0x21e, OBJECT_HAS_HP = 0x260, OBJECT_HP = 0x264, OBJECT_POSTED = 0x1788,
    RECORD_FLAGS = 0xc, RECORD_REMOVED = 2,
    ACTOR_SINE = 0x30, ACTOR_COSINE = 0x38, ACTOR_PLACE = 0x50, ACTOR_TYPE = 0xb4, ACTOR_FLAGS = 0xd0,
    ACTOR_CLEANUP = 0xd6, ACTOR_HANDLE = 0x130, ACTOR_HOLDER = 0x1c8, ACTOR_NETWORK = 0x1d8, ACTOR_BATTLE = 0x200,
    ACTOR_BATTLE_COUNT = 0x2c0, ACTOR_BATTLE_FLAGS = 0xb6, BATTLE_FLAG_FIGHTING = 0x20,
    ACTOR_DATA = 0x28c, BATTLE_HP = 0x250, BATTLE_LEVEL = 0x3e3e,
    EVENT_BATTLE_START = 0x14,
    TYPE_ENEMY = 5, FLAG_REMOTE = 1u << 6,
    // the list of remote enemies: its nodes (a handle each), the last node's index, the free stack's count
    LIST_NODES = 0xe40, LIST_TAIL = 0xe46, LIST_FREE = 0x108c,
};

typedef struct {
    uint64_t id;                // the object's id
    uint32_t handle;            // the copy; 0: none yet
    uint32_t world;             // this game's player when it was built
    int removed;                // the owner removed it while its body is still here: no spawner takes it again
    uint32_t started;           // the copy handle that needs no more battle start in this fight; 0: none
    uint8_t posted;             // that battle start was posted here from the owner's list
    uint8_t lists;              // the owner's lists seen since
} Copy;

// A body a placement spawned locally, and where it came from.
typedef struct {
    uint32_t handle, bank, ordinal, data, scale;
    int tried;                  // its object was asked for once: not again
} Spawned;

// Guest-visible memory for the calls.
typedef struct {
    uint8_t descriptor[0x30];
    CoopPair out;
    float place[4], turn[4];
    uint64_t heap[2];
    uint32_t handle;
    uint8_t event[COOP_EVENT_BYTES];
} Scratch;

static Scratch *scratch;
static atomic_int on;
static uint64_t thread, controller;
static unsigned own_station, owner_station;
static uint32_t owned[COOP_ENEMIES_OWNED];      // the owner: handles of its enemies with objects
static unsigned owned_count;
static Copy copies[COOP_ENEMIES_COPIES];        // a joined game: the owner's enemies it has read
static unsigned lines, built;
static unsigned looked;                 // a joined game: updates of the copies, for whose turn it is
// Noted from the start of the game, on the thread of the first spawn.
static atomic_int noting;
static uint32_t noting_thread, pending_data, pending_scale;
static Spawned spawned[COOP_ENEMIES_SPAWNED];
static unsigned promoted;
static int retired;                     // a joined game: its own enemies were retired
// A joined game: the owner's fighting enemies as its last list told them, and whether any list has come.
static uint64_t fights[COOP_ENEMIES_FIGHTING];
static unsigned fight_count;
static int fights_heard;
static unsigned starts, ended_early, deaths;     // log lines

int coop_enemies_register(void) {
    if (!scratch) scratch = mem_kernel_alloc(sizeof *scratch, 16);
    if (scratch) atomic_store_explicit(&noting, 1, memory_order_release);
    return scratch != NULL;
}

// This game's player in the owner's battles, on a joined game (below, "this game's player in the owner's battles").
static struct {
    uint64_t actor;     // this game's player as last seen standing; 0: none yet
    int32_t had;        // its count then
    int gone;           // its world has gone down since
    int32_t old;        // the owner's rows that counted on a character this game has built again since
    unsigned told;      // log lines
} me;

void coop_enemies_begin(uint64_t of, unsigned self, unsigned owner) {
    memset(owned, 0, sizeof owned), memset(copies, 0, sizeof copies);
    owned_count = lines = built = promoted = looked = 0;
    retired = 0;
    fight_count = 0, fights_heard = 0, starts = ended_early = deaths = 0;
    memset(&me, 0, sizeof me);
    for (unsigned i = 0; i < COOP_ENEMIES_SPAWNED; i++) spawned[i].tried = 0;
    controller = of, own_station = self, owner_station = owner;
    thread = plat_thread_id();
    coop_bosses_begin(thread, self, owner);
    atomic_store_explicit(&on, 1, memory_order_release);
}

static int here(void) { return atomic_load_explicit(&on, memory_order_acquire) && thread == plat_thread_id(); }
static int owner(void) { return own_station == owner_station; }

// ---- the spawn
// A placement's update that spawns one of its enemies (main+0x383e40, called by main+0x382aa8 once the placement's
// spawn timer has run out): it takes the next waiting spawn off the placement's list before the spawn, and a spawn that
// makes no enemy loses it, so the placement would not spawn that enemy again after the session. On a game that joined
// the update does not run while the session is up, as when the game's own early returns there hold it: the timer stays
// run out, the waiting spawns stay on the list, and the update spawns them once the session is over. A boss's spawner
// runs once the owner's copy of its enemy is here (coop_bosses.c).
int rt_coop_enemy_placement(Cpu *c) {
    return c->x[30] == COOP_MAIN(0x382aac) && here() && !owner() && !coop_bosses_placement(c, c->x[0]);
}

// A placement's update of its spawners (main+0x382a10) runs a spawner of size class 1 or 2 only while the placement
// manager's "below the limit" word (main+0x26e1db0) is set (main+0x382a6c); main+0x37cd00 sets it while the live
// enemies (main+0x1f473c, type 5) are fewer than the manager's maximum (+0x10a4). On a joined game the owner's copies
// count there, so near many of them the spawner of a boss never runs, and never takes the owner's copy that stands
// there (TechnoOerba's runs: 64 of 64, all copies, three bosses not taken). Taking the copy adds no enemy. So while
// the word is clear, the update runs here for a boss's spawner that the original would have run at its time (not
// marked 0x8024, its list in use, its timer out), and only when the owner's copy is chosen for it; the original goes
// on as it would, and with the word clear it runs no update itself.
void rt_coop_enemy_spawners(Cpu *c) {
    uint64_t spawner = c->x[0];
    if (!here() || owner() || !coop_pointer(spawner) || coop_u32(COOP_MAIN(0x26e1db0), 0)) return;
    uint16_t flags = 0;
    float timer = 0;
    uint8_t size = coop_u8(spawner, 0x2ac);
    if (!coop_read(spawner + 0x2a8, &flags, 2) || (flags & 0x8024) || size < 1 || size > 2 ||
        !coop_u32(spawner, 0x168) || !coop_read(spawner + 0x2a4, &timer, 4) || timer > 0)
        return;
    if (!coop_bosses_placement(c, spawner) || !coop_bosses_taking()) return;
    coop_bosses_at_limit();     // the line is logged once the update's spawn has taken the copy
    coop_call(c, COOP_MAIN(0x383e40), spawner, 0, 0, 0, 0);
}

int rt_coop_enemy_spawn(Cpu *c) {
    if (!here() || c->x[30] != COOP_MAIN(0x384bac)) return 0;
    // a boss's spawner a joined game let run, also one whose row asks for a network enemy itself (x6, row +0x70)
    if (!owner()) return coop_bosses_spawn(c);
    if ((uint32_t)c->x[6]) return 0;
    // With the argument set and the byte clear the spawn makes no enemy at all (main+0x384d78): it stays local then.
    if (coop_u8(controller, CONTROLLER_MEMBERS) == 1) c->x[6] = 1;
    return 0;
}

// The body factory, as the local spawn calls it (main+0x384ea8): the enemy and its scale of the body it makes.
void rt_coop_enemy_body(Cpu *c) {
    if (!atomic_load_explicit(&noting, memory_order_acquire) || c->x[30] != COOP_MAIN(0x384ea8)) return;
    if (!noting_thread) noting_thread = plat_thread_id();
    if (noting_thread != plat_thread_id()) return;
    pending_data = (uint32_t)c->x[0], pending_scale = (uint32_t)c->x[1];
}
static void note_spawned(uint64_t actor, uint32_t bank, uint32_t ordinal, uint32_t data) {
    uint16_t made = 0;
    if (noting_thread != plat_thread_id() || coop_u8(actor, ACTOR_TYPE) != TYPE_ENEMY ||
        !coop_read(actor + ACTOR_DATA, &made, sizeof made) || made != pending_data || made != data)
        return;
    Spawned *at = NULL;
    for (unsigned i = 0; i < COOP_ENEMIES_SPAWNED && !at; i++)
        if (!spawned[i].handle || !coop_actor(spawned[i].handle)) at = &spawned[i];
    if (at) *at = (Spawned){coop_u32(actor, ACTOR_HANDLE), bank, ordinal, data, pending_scale, 0};
}

// The placement's set-up of a body it spawned: a body without an object is noted; on the owner's game in a session, an
// enemy with an object is one of its shared ones.
void rt_coop_enemy_placed(Cpu *c) {
    if (!atomic_load_explicit(&noting, memory_order_acquire) || c->x[30] != COOP_MAIN(0x384bcc)) return;
    if (!coop_u64(c->x[0], ACTOR_HOLDER)) {
        note_spawned(c->x[0], (uint32_t)c->x[1], (uint32_t)c->x[2], (uint32_t)c->x[3]);
        return;
    }
    if (!here() || !owner()) return;
    uint32_t handle = coop_u32(c->x[0], ACTOR_HANDLE);
    for (unsigned i = 0; i < owned_count; i++)
        if (owned[i] == handle) return;
    if (owned_count < COOP_ENEMIES_OWNED) owned[owned_count++] = handle;
    else if (lines++ < 32)
        rt_log("coop: more than %u enemies of this game's are shared: one is not updated", owned_count);
}

// ---- the owner: its enemies' objects
static int objects_ours(void) {
    uint64_t interface = coop_u64(controller, CONTROLLER_INTERFACE);
    return interface && !coop_u8(controller, CONTROLLER_OWN_PASS) && !coop_u8(interface, INTERFACE_EVENTS);
}
// The object an enemy's body holds, with an owner's reference of ours for as long as it is used; {0, 0} for none.
static CoopPair object_of(Cpu *c, uint64_t actor) {
    uint64_t object = coop_u64(actor, ACTOR_HOLDER), control = coop_u64(actor, ACTOR_HOLDER + 8);
    if (coop_u64(object, 0) != ENEMY_VTABLE || object != control + 0x20 || !coop_shared_lock(c, control))
        return (CoopPair){0, 0};
    return (CoopPair){object, control};
}
// The object's own update, which a mission's controller runs: it sends what changed. Like a player's, it posts an
// event for a state other than the one it posted last, which only a mission's controller takes; that word is written
// here, so no event is posted.
static void owned_update(Cpu *c) {
    for (unsigned i = 0; i < owned_count;) {
        uint64_t actor = coop_actor(owned[i]);
        CoopPair o = actor ? object_of(c, actor) : (CoopPair){0, 0};
        if (!o.object || coop_u8(o.object, OBJECT_OWN) != 1) {
            if (o.object) coop_shared_release(c, &o);
            owned[i] = owned[--owned_count];
            continue;
        }
        uint32_t posted = coop_u32(o.object, OBJECT_STATE) & 0xffff;
        memcpy((void *)(uintptr_t)(o.object + OBJECT_POSTED), &posted, sizeof posted);
        coop_call(c, COOP_MAIN(0x43af2c), o.object, 0, 0, 0, 0);
        coop_shared_release(c, &o);
        i++;
    }
}

static void owned_add(uint32_t handle) {
    for (unsigned i = 0; i < owned_count; i++)
        if (owned[i] == handle) return;
    if (owned_count < COOP_ENEMIES_OWNED) owned[owned_count++] = handle;
}

// The object of a body that stood before the session, with the network spawn's own call (main+0x384c60 at
// main+0x384e18): the interface, the map, the placement, the enemy, its place, its turn and its scale in registers, its
// level and the body's generation on the stack, the object as a weak reference in x8's pair.
static CoopPair member_make(Cpu *c, uint64_t actor, const Spawned *e, uint32_t level) {
    uint64_t interface = coop_u64(controller, CONTROLLER_INTERFACE);
    float sine = 0, cosine = 1;
    if (!coop_read(actor + ACTOR_PLACE, scratch->place, 12) || !coop_read(actor + ACTOR_SINE, &sine, 4) ||
        !coop_read(actor + ACTOR_COSINE, &cosine, 4))
        return (CoopPair){0, 0};
    memset(scratch->turn, 0, sizeof scratch->turn);
    scratch->turn[1] = atan2f(sine, cosine);
    scratch->out = (CoopPair){0, 0};
    Cpu saved = *c;
    uint64_t fpcr = rt_get_fpcr(), fpsr = rt_get_fpsr();
    uint64_t sp = (c->sp - 0x200) & ~15ull, token = e->handle & 0x7ffff, level64 = level;
    memcpy((void *)(uintptr_t)sp, &level64, 8), memcpy((void *)(uintptr_t)(sp + 8), &token, 8);
    c->sp = sp, c->x[8] = coop_address(&scratch->out);
    rt_call(c, COOP_MAIN(0x443de8), 8, interface, (uint64_t)coop_u32(COOP_MAIN(0x1f97dbc), 0), (uint64_t)e->bank,
            (uint64_t)e->ordinal, (uint64_t)e->data, coop_address(scratch->place), coop_address(scratch->turn),
            (uint64_t)e->scale);
    *c = saved;
    rt_set_fpcr(fpcr), rt_set_fpsr(fpsr), rt_fpcr_sync(c);
    CoopPair made = scratch->out;
    scratch->out = (CoopPair){0, 0};
    return made;
}
// The network part that the network spawn gives its body (main+0xfd4b4), and its start, which a body that is already
// in the world has had (coop_players.c, network_part).
static int network_part(Cpu *c, uint64_t actor) {
    uint64_t heap = coop_address(scratch->heap);
    coop_call(c, COOP_MAIN(0x352374), 0, 0, 0, 0, heap);
    uint64_t part = coop_call(c, COOP_MAIN(0x13e17f0), 0x70, heap, 0, 0, 0);
    if (!coop_pointer(part)) return 0;
    scratch->handle = coop_u32(actor, ACTOR_HANDLE);
    coop_call(c, COOP_MAIN(0x1fe93c), part, coop_address(&scratch->handle), 0, 0, 0);
    coop_call(c, COOP_MAIN(0x1ed56c), actor, 0, part, 0, 0);
    coop_call(c, COOP_MAIN(0x1feadc), part, 0, 0, 0, 0);
    return coop_u64(actor, ACTOR_NETWORK) == part;
}
// A body that can have an object: an enemy of this game's, standing, alive, still the one the placement spawned.
static uint32_t promotable(uint64_t actor, const Spawned *e) {
    uint64_t battle = coop_u64(actor, ACTOR_BATTLE);
    uint16_t data = 0, level = 0;
    int32_t hp = (int32_t)coop_u32(battle, BATTLE_HP);
    if (coop_u8(actor, ACTOR_TYPE) != TYPE_ENEMY || coop_u64(actor, ACTOR_HOLDER) ||
        coop_u64(actor, ACTOR_HOLDER + 8) || coop_u64(actor, ACTOR_NETWORK) ||
        (coop_u32(actor, ACTOR_FLAGS) & FLAG_REMOTE) || (coop_u8(actor, ACTOR_CLEANUP) & 6) || hp <= 0 ||
        !coop_read(actor + ACTOR_DATA, &data, 2) || data != e->data ||
        !coop_read(battle + BATTLE_LEVEL, &level, 2) || !level || !e->scale)
        return 0;
    return level;
}
// One body that stood before the session gets its object: the one nearest this game's player.
static void promote(Cpu *c, uint64_t player) {
    float at[3], p[3];
    if (coop_u8(controller, CONTROLLER_MEMBERS) != 1 || !coop_read(player + ACTOR_PLACE, at, sizeof at)) return;
    Spawned *best = NULL;
    uint64_t best_actor = 0;
    float best_d = INFINITY;
    for (unsigned i = 0; i < COOP_ENEMIES_SPAWNED; i++) {
        Spawned *e = &spawned[i];
        uint64_t actor = e->handle && !e->tried ? coop_actor(e->handle) : 0;
        if (!actor || !coop_read(actor + ACTOR_PLACE, p, sizeof p)) continue;
        float d = (p[0] - at[0]) * (p[0] - at[0]) + (p[2] - at[2]) * (p[2] - at[2]);
        if (d < best_d) best = e, best_actor = actor, best_d = d;
    }
    if (!best) return;
    best->tried = 1;
    uint32_t level = promotable(best_actor, best);
    if (!level) return;
    CoopPair made = member_make(c, best_actor, best, level);
    uint16_t data = 0;
    if (coop_u64(made.object, 0) != ENEMY_VTABLE || made.object != made.control + 0x20 ||
        coop_u32(made.object, OBJECT_TOKEN) != (best->handle & 0x7ffff) || coop_u8(made.object, OBJECT_OWN) != 1 ||
        !coop_read(made.object + OBJECT_DATA, &data, 2) || data != best->data) {
        if (made.control) coop_shared_unwatch(c, &made);
        if (lines++ < 32) rt_log("coop: an enemy of this game's (%u) got no object", best->data);
        return;
    }
    // the body holds the weak reference the call gave, as the network spawn's body does
    memcpy((void *)(uintptr_t)(best_actor + ACTOR_HOLDER), &made, sizeof made);
    if (!network_part(c, best_actor)) {
        memset((void *)(uintptr_t)(best_actor + ACTOR_HOLDER), 0, sizeof made);
        coop_shared_unwatch(c, &made);
        coop_call(c, COOP_MAIN(0xbae8b0), made.object, 0, 0, 0, 0);
        return;
    }
    owned_add(best->handle);
    if (promoted++ < 8 || !(promoted & 31))
        rt_log("coop: an enemy of this game's (%u) that stood before the session is shared; %u so far", best->data,
               promoted);
}

// ---- a joined game: the copies
// The step after the game read an enemy's object: one of the owner's that this game has not seen is noted.
void rt_coop_enemy_read(Cpu *c) {
    uint64_t object = c->x[0];
    if (!here() || owner() || c->x[30] != COOP_MAIN(0x3b00d8) || coop_u64(object, 0) != ENEMY_VTABLE ||
        coop_u8(object, OBJECT_OWN) || coop_u64(object, OBJECT_STATION) != owner_station)
        return;
    uint64_t id = coop_u64(object, OBJECT_ID);
    Copy *free = NULL;
    for (unsigned i = 0; i < COOP_ENEMIES_COPIES; i++) {
        if (copies[i].id == id) return;
        if (!free && !copies[i].id) free = &copies[i];
    }
    if (free) *free = (Copy){.id = id};
    else if (lines++ < 32)
        rt_log("coop: more than %u of the owner's enemies at once: one is not shown", COOP_ENEMIES_COPIES);
}

static uint64_t remote_list(void) { return coop_u64(coop_u64(COOP_MAIN(0x1dfc490), 0), 0x88); }
// The object of that id as the game finds it, with the lookup's reference; {0, 0}: the game has none.
static CoopPair lookup(Cpu *c, uint64_t id) {
    scratch->out = (CoopPair){0, 0};
    coop_call(c, COOP_MAIN(0x45a3e0), coop_u64(coop_u64(COOP_MAIN(0x1d55f48), 0), 0), id, 0, 0,
              coop_address(&scratch->out));
    CoopPair found = scratch->out;
    scratch->out = (CoopPair){0, 0};
    return found;
}
// The object holds the enemy as the owner has it (its keys and its HP have arrived), and the owner has not removed it.
static int standing(uint64_t object) {
    int32_t hp = (int32_t)coop_u32(object, OBJECT_HP);
    uint64_t record = coop_u64(object, OBJECT_RECORD);
    return coop_u64(object, OBJECT_KEYS) == 1 && coop_u8(object, OBJECT_HAS_HP) == 1 && hp > 0 && record &&
           !(coop_u32(record, RECORD_FLAGS) & RECORD_REMOVED);
}
// Builds the copy with the game's own builder; 1 when built.
static int build(Cpu *c, Copy *e, uint64_t object, uint32_t world) {
    uint64_t list = remote_list();
    if (!list || (int32_t)coop_u32(list, LIST_FREE) <= 0) return 0;
    uint32_t token = coop_u32(object, OBJECT_TOKEN), scale = coop_u32(object, OBJECT_SCALE);
    uint16_t data = 0, level = coop_u8(object, OBJECT_LEVEL);
    if (!coop_read(object + OBJECT_DATA, &data, sizeof data) || !data || !scale || scale > UINT16_MAX || !level)
        return 0;
    uint16_t scale16 = (uint16_t)scale;
    uint8_t *d = scratch->descriptor;
    memset(d, 0, sizeof scratch->descriptor);
    memcpy(d, &e->id, 8), memcpy(d + 8, &token, 4);     // +0x10 0: entered in the list of remote enemies
    memcpy(d + 0x1a, &data, 2), memcpy(d + 0x20, &scale16, 2), memcpy(d + 0x22, &level, 2);
    if (coop_call(c, COOP_MAIN(0x124360), coop_address(d), 0, 0, 0, 0) & 0xff) return 0;
    uint32_t handle = coop_u32(list + LIST_NODES + 8ull * coop_u8(list, LIST_TAIL), 0);
    uint64_t actor = coop_actor(handle);
    if (!actor || coop_u64(actor, ACTOR_HOLDER) != object) return 0;
    // built again, the copy is the owner's standing enemy once more: a spawner may take it
    e->handle = handle, e->world = world, e->removed = 0;
    if (built++ < 8 || !(built & 63))
        rt_log("coop: the owner's enemy %u (level %u) is shown here; %u built", data, level, built);
    return 1;
}
// ---- fights that began before (14b)
// An enemy's battle start (event 0x14) is published once, when it takes up the fight, and the record reader drops a
// record whose actor is not there (main+0x44139c). A copy built later never gets its battle flag (+0xb6 bit 5), and the
// death handler rewards this game only with that flag (below, "a copy's death"). So the owner tells each joined game
// which of its enemies are fighting, as how things are now, and a joined game gives the start to its copies that need
// it, on this game only, with the game's own event handler (main+0x1f07dc; m90403's rules, #396). The handler sets
// the flag without testing it, so a copy gets it once. A copy that was there and ready when its enemy first showed up in
// the list got (or gets) the game's own record, unless that list was the first one this game had: its fights began before.
unsigned coop_enemies_fighting(uint64_t *out, unsigned most) {
    if (!here() || !owner()) return 0;
    unsigned n = 0;
    for (unsigned i = 0; i < owned_count && n < most; i++) {
        uint64_t actor = coop_actor(owned[i]);
        uint64_t object = actor ? coop_u64(actor, ACTOR_HOLDER) : 0;
        uint16_t flags = 0;
        if (coop_u64(object, 0) != ENEMY_VTABLE || coop_u8(object, OBJECT_OWN) != 1 ||
            !coop_read(actor + ACTOR_BATTLE_FLAGS, &flags, 2) || !(flags & BATTLE_FLAG_FIGHTING) ||
            (int32_t)coop_u32(coop_u64(actor, ACTOR_BATTLE), BATTLE_HP) <= 0)
            continue;
        out[n++] = coop_u64(object, OBJECT_ID);
    }
    return n;
}

static int listed(uint64_t id) {
    for (unsigned i = 0; i < fight_count; i++)
        if (fights[i] == id) return 1;
    return 0;
}

void coop_enemies_fights_given(const uint8_t *ids, unsigned count) {
    if (!here() || owner()) return;
    uint64_t next[COOP_ENEMIES_FIGHTING];
    if (count > COOP_ENEMIES_FIGHTING) count = COOP_ENEMIES_FIGHTING;
    for (unsigned i = 0; i < count; i++) memcpy(&next[i], ids + 8 * i, 8);
    for (unsigned i = 0; i < COOP_ENEMIES_COPIES; i++) {
        Copy *e = &copies[i];
        if (!e->id) continue;
        int now = 0;
        for (unsigned k = 0; k < count; k++) now |= next[k] == e->id;
        if (!now) {
            // an id this game started from the list, gone again: logged, to see whether a list can run behind the
            // game's own record of the end of a fight
            if (e->posted && ended_early < 32) {
                ended_early++;
                rt_log("coop: an enemy whose fight this game started from the owner's list left that list after %u "
                       "list(s)", e->lists + 1u);
            }
            e->started = 0, e->posted = 0;
            continue;
        }
        if (e->posted && e->lists < UINT8_MAX) e->lists++;
        if (!listed(e->id) && fights_heard) {
            uint64_t actor = e->handle ? coop_actor(e->handle) : 0;
            if (actor && coop_motion_ready(actor)) e->started = e->handle;
        }
    }
    memcpy(fights, next, count * sizeof *fights);
    fight_count = count, fights_heard = 1;
}

// The battle start of the listed copies that need it and can take it.
static void fights_start(Cpu *c) {
    for (unsigned i = 0; i < COOP_ENEMIES_COPIES; i++) {
        Copy *e = &copies[i];
        if (!e->id || !e->handle || e->removed || e->started == e->handle || !listed(e->id)) continue;
        uint64_t actor = coop_actor(e->handle);
        uint16_t flags = 0;
        if (!actor || coop_u8(actor, ACTOR_TYPE) != TYPE_ENEMY || (coop_u8(actor, ACTOR_CLEANUP) & 6) ||
            !coop_read(actor + ACTOR_BATTLE_FLAGS, &flags, 2))
            continue;
        if (flags & BATTLE_FLAG_FIGHTING) {     // the game's own record set it
            e->started = e->handle;
            continue;
        }
        if ((int32_t)coop_u32(coop_u64(actor, ACTOR_BATTLE), BATTLE_HP) <= 0 || !coop_motion_ready(actor)) continue;
        // as the game's own record carries it: the copy's present animation (main+0x1f81a0 of its motion part), and 1
        uint16_t movement = (uint16_t)coop_call(c, COOP_MAIN(0x1f81a0), coop_u64(actor, 0x1f8), 0, 0, 0, 0);
        coop_event_post(c, actor, scratch->event, EVENT_BATTLE_START, movement, 1);
        e->started = e->handle, e->posted = 1, e->lists = 0;
        if (starts < 32) {
            uint16_t data = 0;
            coop_read(actor + ACTOR_DATA, &data, sizeof data);
            starts++;
            rt_log("coop: the fight of the owner's enemy %u is started on its copy here (it began before the copy)",
                   data);
        }
    }
}

// The enemies this game's own placements made before it joined: the owner's copies stand in their place now. They go
// with the game's own retirement request, once; the placements make no new ones while the session is up.
static void own_retire(Cpu *c) {
    unsigned n = 0;
    for (unsigned i = 0; i < COOP_ENEMIES_SPAWNED; i++) {
        uint64_t actor = spawned[i].handle ? coop_actor(spawned[i].handle) : 0;
        spawned[i].tried = 1;
        if (!actor || coop_u8(actor, ACTOR_TYPE) != TYPE_ENEMY || coop_u64(actor, ACTOR_HOLDER) ||
            (coop_u8(actor, ACTOR_CLEANUP) & 6))
            continue;
        coop_call(c, COOP_MAIN(0x1ef7e0), actor, 0, 0, 0, 0);
        n++;
    }
    if (n) rt_log("coop: %u enemies of this game's own placements give way to the owner's", n);
}
static void copies_update(Cpu *c, uint64_t actor) {
    if (!retired) {
        own_retire(c);
        retired = 1;
    }
    uint32_t world = coop_u32(actor, ACTOR_HANDLE);
    unsigned builds = 0, turn = looked++ % COOP_ENEMIES_COPIES;     // at most one entry whose copy is over is looked up
    for (unsigned i = 0; i < COOP_ENEMIES_COPIES && builds < COOP_ENEMIES_BUILDS; i++) {
        Copy *e = &copies[i];
        if (!e->id) continue;
        uint64_t body = e->handle ? coop_actor(e->handle) : 0;
        if (body) {
            // A boss's copy the owner removes (it walked or warped away) goes with the game's network removal, which
            // leaves it in this game's spawner, as a retirement does: there the spawner's script would read the
            // handle that no longer resolves as the boss beaten and move its story on. While the body is still here
            // and the owner's object is gone or marked removed, the copy leaves its spawner as at the end.
            if (coop_bosses_bound(e->handle)) {
                CoopPair o = lookup(c, e->id);
                uint64_t record = o.object ? coop_u64(o.object, OBJECT_RECORD) : 0;
                if (!record || (coop_u32(record, RECORD_FLAGS) & RECORD_REMOVED)) {
                    e->removed = 1;
                    coop_bosses_leaving(c, body);
                }
                coop_shared_unwatch(c, &o);
            }
            continue;
        }
        // a copy that went with this game's world (a reset, a travel) is built again; one that went otherwise (it died,
        // the owner's game let it go) is not: its entry only waits for the owner's object to go, and is free then
        int over = e->handle && e->world == world;
        if (over && i != turn) continue;
        CoopPair o = lookup(c, e->id);
        if (!o.object && !o.control) {          // the owner removed it
            *e = (Copy){0};
            continue;
        }
        if (over) {
            coop_shared_unwatch(c, &o);
            continue;
        }
        int done = coop_u64(o.object, 0) == ENEMY_VTABLE && coop_u64(o.object, OBJECT_ID) == e->id &&
                   standing(o.object) && build(c, e, o.object, world);
        coop_shared_unwatch(c, &o);
        builds += done;
    }
    fights_start(c);
}

// ---- who fights an enemy (10c)
// An enemy's AI keeps a list of the actors it is in battle with (AI +0x158: rows at +0x10, their count at +0xb0, at most
// 20). Where it takes up a fight it adds the actor that attacked (main+0x52050(list, actor, kind 2, propagate 1) at
// main+0x4cd0c, returning to main+0x4cd10), and the propagation (main+0x524dc) adds the attacker's party with it. While
// the game's online session is up that propagation leaves this game's own player out: in a mission every player's game
// adds its own. Here only the owner's game has the enemy, so when only another game's player fights it, the owner's
// list has no player of the owner's, its combat manager is not a participant, and the game releases the enemy within
// seconds (main+0x4c3a8 in world mode 0, run r10a2). On the owner, after the game's call, the same function adds the
// owner's own player with kind 2 and no propagation, as the propagation does offline; it skips a row that is there and a
// full list itself. The propagation adds two rows for each member, its character (main+0x174eec) and its Skell
// (main+0x1751f8), so the owner's Skell gets its row the same way: an owner who fights from its Skell is the Skell in the
// battle, and with the character's row alone its game is still no participant (the earlier split-screen mod, V238,
// played). A party entry with no Skell (none yet, or destroyed) has 0 there and gets no row. The earlier split-screen
// mod does the same (its V237 and V238, played).
int rt_coop_enemy_engage(Cpu *c) {
    if (c->x[30] != COOP_MAIN(0x4cd10) || !here() || !owner()) return 0;
    uint64_t list = c->x[0];
    uint64_t result = coop_call(c, COOP_MAIN(0x52050), list, c->x[1], c->x[2], c->x[3], 0);
    for (unsigned k = 0; k < 2; k++) {      // party entry 0's character, then its Skell
        uint32_t own = coop_u32(COOP_MAIN(0x1df58d0), 0xc + 4 * k);
        if (!own) continue;
        scratch->handle = own;
        coop_call(c, COOP_MAIN(0x52050), list, coop_address(&scratch->handle), 2, 0, 0);
    }
    c->x[0] = result;
    return 1;
}

// ---- this game's player in the owner's battles
// An enemy's list of who fights it (AI +0x158) counts each row on its actor's battle counter (+0x2c0) with
// main+0x1f0a30(actor, kind, delta, publish): +1 where a row is added (main+0x521c4), -1 where it is released
// (main+0x527a8), published through the actor's network object. On a joined game every change of this game's player's
// count comes from the owner's records (main+0x441550, unpublished): it counts the owner's rows that name this player.
// A world that goes down on either game parts the two:
// - The owner's: its world reset removes its copy of this game's player before the lists are cleared, and the release
//   skips a row whose actor no longer resolves (main+0x52770); no -1 is made, and this game's player stays in battle
//   (+0x2c0 at 1 to the end, its battle view kept; runs r10d1, r10d4, r10d6 after a game over, r10db after a warp). The
//   owner's game tells the others each time its world goes down (coop_game.c, TYPE_WORLD), and the count left is
//   taken away then with the same call the records make.
//   The same goes for the copies here of the owner's party (its player, its companions and their Skells, in this
//   game's party entries 1 to 3): the owner's reset builds its own characters again with their counts at 0 and
//   publishes no -1 for the old ones, so their copies here kept the +1 their records brought (r13c: the owner's player
//   and companion at 1 to the end after the owner's warp). Their counts left are taken away at the same time.
// - This game's: the player's character is built again with its count at 0, while the owner's rows that counted on
//   the old one stay until the owner's enemies let them go; their -1 then takes the new one below 0 (r10dc, r10df:
//   0xffffffff to the end). The count the old character had is kept as rows that are not this one's, and as many -1s
//   as there are such rows change nothing. A -1 that would take the count below 0 is left out too: the original adds
//   it without a test, but on a joined game such a -1 can only be for a row whose +1 went to a character or a world
//   that is gone.
static void player_watch(uint64_t actor) {
    if (!actor) {
        me.gone = 1;
        return;
    }
    int32_t now = (int32_t)coop_u32(actor, ACTOR_BATTLE_COUNT);
    if (me.actor && (me.gone || actor != me.actor) && me.had > now) {
        me.old += me.had - now;
        rt_log("coop: this game's player was built again in %d of the owner's battles: their release is not counted",
               me.had - now);
    }
    me.actor = actor, me.had = now, me.gone = 0;
}

static int32_t battles_leave(Cpu *c, uint64_t actor) {
    int32_t left = actor ? (int32_t)coop_u32(actor, ACTOR_BATTLE_COUNT) : 0;
    if (left > 0) coop_call(c, COOP_MAIN(0x1f0a30), actor, 0x20, (uint64_t)(uint32_t)-left, 0, 0);
    return left > 0 ? left : 0;
}

void coop_enemies_owner_down(Cpu *c, uint64_t actor) {
    if (!here() || owner() || !actor) return;
    me.old = 0;
    int32_t left = battles_leave(c, actor);
    if (left) {
        me.had = 0;
        rt_log("coop: this game's player left the owner's battles: the owner's world went down (%d)", left);
    }
    int32_t copies = 0;
    for (unsigned i = 1; i < 4; i++)
        for (unsigned k = 0; k < 2; k++) {
            uint32_t handle = coop_u32(COOP_MAIN(0x1df58d0), 0xc + 0x14 * i + 4 * k);
            uint64_t other = handle ? coop_actor(handle) : 0;
            if (other && other != actor) copies += battles_leave(c, other);
        }
    if (copies)
        rt_log("coop: the copies here of the owner's party left its battles: the owner's world went down (%d)",
               copies);
}

// A character in one of this game's party entries (+0xc) or its Skell (+0x10).
static int in_party(uint64_t actor) {
    for (unsigned i = 0; i < 4; i++)
        for (unsigned k = 0; k < 2; k++) {
            uint32_t handle = coop_u32(COOP_MAIN(0x1df58d0), 0xc + 0x14 * i + 4 * k);
            if (handle && coop_actor(handle) == actor) return 1;
        }
    return 0;
}

// The others in this game's party entries (other players, the owner's companions, their Skells, this game's own Skell):
// a fight that began before this game joined brought no +1 for them, so the owner's release of it would take their
// count below 0. It is left out, as for this game's player.
static void party_counted(Cpu *c, uint64_t actor) {
    int32_t delta = (int32_t)(uint32_t)c->x[2];
    int32_t have = (int32_t)coop_u32(actor, ACTOR_BATTLE_COUNT);
    if (delta >= 0 || have + delta >= 0 || !in_party(actor)) return;
    int32_t keep = have > 0 ? -have : 0;
    c->x[2] = (uint64_t)(uint32_t)keep;
    if (me.told++ < 32)
        rt_log("coop: the owner's release of %d row(s) of another character in this party counts %d (count %d)",
               -delta, keep, have);
}

void rt_coop_enemy_counted(Cpu *c) {
    if (!here() || owner() || c->x[30] != COOP_MAIN(0x441554)) return;
    if (!me.actor || c->x[0] != me.actor) {
        party_counted(c, c->x[0]);
        return;
    }
    int32_t delta = (int32_t)(uint32_t)c->x[2], keep = delta;
    int32_t have = (int32_t)coop_u32(me.actor, ACTOR_BATTLE_COUNT);
    me.had = have + delta;      // also while its world is down: a change of the same character is not a new one
    if (delta >= 0) return;
    if (me.old > 0) {
        int32_t t = -delta < me.old ? -delta : me.old;
        me.old -= t, keep += t;
    }
    if (have + keep < 0) keep = -have;
    if (keep == delta) return;
    c->x[2] = (uint64_t)(uint32_t)keep;
    me.had = have + keep;
    if (me.told++ < 32)
        rt_log("coop: the owner's release of %d row(s) of this game's player counts %d (count %d, %d older rows left)",
               -delta, keep, have, me.old);
}

// ---- a copy's death (10d)
// An enemy's death handler (main+0x1a4204, event 0x2f) tells the game "this enemy was defeated" (main+0xef690(enemy
// data id, 0, 0), called at main+0x1a4264): the quest manager (main+0xd5c74) and the squad and segment receivers hear of
// a kill only from that call. For a network copy (actor +0xd0 bit 6) the handler skips it (main+0x1a424c), because in a
// mission the copy's own game, the host's, makes it. Here a joiner's enemies are all copies of the owner's, so its quests
// would never count a kill. The handler then rewards this game only if it was in the battle: the enemy's battle flags
// (+0xb6, bit 5) and the combat manager's participation (main+0x1d55678's object, +0x2e8). On a joined game, right after
// the call that comes after the skip (main+0x1a426c, both ways reach it), a copy that passes those two tests is told
// defeated with the same call and arguments, once, as the handler tells an enemy of its own; a game that did not fight
// gets neither the rewards nor the count. The earlier split-screen mod made the same call for a copy (its V251).
void rt_coop_enemy_defeated(Cpu *c) {
    if (!here() || owner()) return;
    uint64_t actor = c->x[0];         // main+0x48088's answer: the dying actor
    uint16_t battle = 0, data = 0;
    if (!actor || !(coop_u32(actor, ACTOR_FLAGS) & FLAG_REMOTE) ||
        !coop_read(actor + ACTOR_BATTLE_FLAGS, &battle, 2) || !coop_read(actor + ACTOR_DATA, &data, 2))
        return;
    uint64_t combat = coop_u64(coop_u64(COOP_MAIN(0x1d55678), 0), 0);
    uint32_t taking_part = combat ? coop_u32(combat, 0x2e8) : 0;
    if (deaths < 64) {
        deaths++;
        rt_log("coop: a copy of the owner's enemy (%u) died: battle flags %04x, combat manager %u", data, battle,
               taking_part);
    }
    if (!(battle & BATTLE_FLAG_FIGHTING) || !taking_part) return;
    coop_call(c, COOP_MAIN(0xef690), data, 0, 0, 0, 0);
    if (lines++ < 32) rt_log("coop: a copy of the owner's enemy (%u) was defeated in this game's battle", data);
}

// ---- the Battle Spoils window
// The game counts pauses of groups of characters. The battle manager's end pauses three of them (main+0xf30e0(0x38000, 1),
// step 2) and gives them back in its last step (main+0x698a8), which waits until the Battle Spoils window is closed. The
// window pauses two of the three (0x30000) once more while it is open (main+0x41e638 at main+0x79c8b4, undone at
// main+0x79f26c). The owner's game runs the enemies of all, so they stood still for every joiner, unhurt by any hit, until
// the owner had taken its spoils. In a session the battle's end gives all three back as soon as it has asked for the window
// (two are not enough: the third, 0x8000, is the one the enemies' fighting asks about), and the window leaves its pause out;
// on a joined game too, which may become the owner with its window open. What was given back or left out is not undone
// again, also when the session ends meanwhile. The flag is set anew at each battle's end: a return to the title ends one
// without its last step (and clears the game's counts).
//
// So enemies die while the window is open, and the player may be owed their spoils. The window shows the list as it was
// when it opened, and its closing clears the whole list (main+0x83ea0 from main+0x79f238). What came later is kept here
// until a battle's end is about to ask for the window again (main+0x40a58c, which asks when the list has any): the game
// refuses some things while the list has spoils and no window shows them, and a fast travel clears it.
static int given_back, pause_left_out;
enum { SPOILS = 0x1f7ac48, SPOILS_FIRST = 8, SPOILS_GROUP = 0x1040, SPOILS_GROUPS = 20, SPOILS_COUNT = 0x14508 };   // plain data
static uint32_t spoils_shown, spoils_kept_n;                    // groups: in the list at the window's opening, kept here
static uint8_t spoils_kept[SPOILS_GROUPS * SPOILS_GROUP];

void rt_coop_spoils_asked(Cpu *c) {
    given_back = here();
    if (given_back) coop_call(c, COOP_MAIN(0xf30e0), 0x38000, 0, 0, 0, 0);
}

int rt_coop_battle_over(Cpu *c) {
    (void)c;
    const int done = given_back;
    given_back = 0;
    return done;
}

int rt_coop_spoils_hold(Cpu *c) {
    if (c->x[2] & 1) {
        spoils_shown = coop_u32(COOP_MAIN(SPOILS), SPOILS_COUNT);
        return pause_left_out = here();
    }
    const int skip = pause_left_out;
    pause_left_out = 0;
    return skip;
}

void rt_coop_spoils_closing(Cpu *c) {
    (void)c;
    const uint32_t groups = coop_u32(COOP_MAIN(SPOILS), SPOILS_COUNT), before = spoils_kept_n;
    if (!pause_left_out || !here() || groups > SPOILS_GROUPS) return;
    for (uint32_t i = spoils_shown; i < groups && spoils_kept_n < SPOILS_GROUPS; i++)
        memcpy(spoils_kept + spoils_kept_n++ * SPOILS_GROUP,
               (void *)(uintptr_t)(COOP_MAIN(SPOILS) + SPOILS_FIRST + i * SPOILS_GROUP), SPOILS_GROUP);
    if (spoils_kept_n > before)
        rt_log("coop: %u enemies' spoils came while the Battle Spoils window was open: kept for the next one", spoils_kept_n - before);
}

void rt_coop_spoils_due(Cpu *c) {
    const uint64_t have = coop_u64(COOP_MAIN(SPOILS), SPOILS_COUNT);
    if (!spoils_kept_n || have >= SPOILS_GROUPS || (coop_u32(c->x[0], 0x18) >> 24)) return;   // its byte 0x1b: asks for none
    const uint32_t room = SPOILS_GROUPS - (uint32_t)have, n = spoils_kept_n < room ? spoils_kept_n : room;
    const uint64_t count = have + n;
    memcpy((void *)(uintptr_t)(COOP_MAIN(SPOILS) + SPOILS_FIRST + have * SPOILS_GROUP), spoils_kept, n * SPOILS_GROUP);
    memcpy((void *)(uintptr_t)(COOP_MAIN(SPOILS) + SPOILS_COUNT), &count, sizeof count);
    spoils_kept_n -= n;
    memmove(spoils_kept, spoils_kept + n * SPOILS_GROUP, spoils_kept_n * SPOILS_GROUP);
    rt_log("coop: %u enemies' spoils kept from the last Battle Spoils window go into the next", n);
}

void coop_enemies_update(Cpu *c, uint64_t actor) {
    if (here() && !owner()) player_watch(actor);
    if (!here() || !actor) return;
    coop_bosses_update(c);
    if (owner()) {
        if (!objects_ours()) return;
        promote(c, actor);
        owned_update(c);
    } else {
        copies_update(c, actor);
    }
}

// ---- the end
int coop_enemies_end(Cpu *c, int attached) {
    spoils_kept_n = 0;      // another save may be loaded next
    if (!atomic_load_explicit(&on, memory_order_acquire)) return 1;
    unsigned n = 0;
    if (owner()) {
        // Each enemy keeps its body as a local one: its object is let go, as a player's is (coop_players.c, untie).
        for (unsigned i = 0; i < owned_count; i++) {
            uint64_t actor = coop_actor(owned[i]);
            CoopPair o = actor ? object_of(c, actor) : (CoopPair){0, 0};
            if (!o.object) continue;
            if (attached) {
                coop_call(c, COOP_MAIN(0x43b0f0), o.object, 0, 0, 0, 0);
                coop_call(c, COOP_MAIN(0xbae8b0), o.object, 0, 0, 0, 0);
            }
            coop_call(c, COOP_MAIN(0x1ed5c4), actor, 0, 0, 0, 0);       // the game's own removal of the part
            CoopPair weak = {coop_u64(actor, ACTOR_HOLDER), coop_u64(actor, ACTOR_HOLDER + 8)};
            if (weak.object == o.object) {
                memset((void *)(uintptr_t)(actor + ACTOR_HOLDER), 0, sizeof weak);
                coop_shared_unwatch(c, &weak);
            }
            coop_shared_release(c, &o);
            n++;
        }
    } else {
        // The copies stand for enemies of a world this game no longer shares: the game's own retirement.
        for (unsigned i = 0; i < COOP_ENEMIES_COPIES; i++) {
            uint64_t actor = copies[i].handle ? coop_actor(copies[i].handle) : 0;
            if (actor && coop_u8(actor, ACTOR_TYPE) == TYPE_ENEMY) {
                coop_bosses_leaving(c, actor);
                coop_call(c, COOP_MAIN(0x1ef7e0), actor, 0, 0, 0, 0);
                n++;
            }
        }
        // This game's player and its Skell (party entry 0) leave the owner's battles. Their counts came from the
        // owner's records only (above, "this game's player in the owner's battles"), and the owner's -1s never come
        // once the room has ended, so the game kept them in battle to the end: the battle view stayed and the combat
        // manager still counted this game in (run bl3: the owner's game ends while the joiner fights, both counts 2
        // to the end). The counts left are taken away with the same call the records make, as when the owner's world
        // goes down. The retirement of the copies above takes none away: their lists do not hold this game's player.
        int32_t left = 0;
        for (unsigned k = 0; k < 2; k++) {
            uint32_t handle = coop_u32(COOP_MAIN(0x1df58d0), 0xc + 4 * k);
            left += battles_leave(c, handle ? coop_actor(handle) : 0);
        }
        if (left) rt_log("coop: this game's player left the owner's battles: the session ended (%d)", left);
        memset(&me, 0, sizeof me);
    }
    if (n) rt_log("coop: the session's end: %u %s", n, owner() ? "enemies of this game's keep their bodies"
                                                                : "copies of the owner's enemies retired");
    coop_bosses_end();
    atomic_store_explicit(&on, 0, memory_order_release);
    return 1;
}

unsigned coop_enemies_copies(uint32_t *out, unsigned most) {
    unsigned n = 0;
    for (unsigned i = 0; i < COOP_ENEMIES_COPIES && n < most; i++)
        if (copies[i].handle && !copies[i].removed && coop_actor(copies[i].handle)) out[n++] = copies[i].handle;
    return n;
}
