// The players of a co-op session in each other's world (coop_players.h, docs/sim-online/players.md).
#include "coop_players.h"

#include <math.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "coop_wire.h"

// The network object of a player (type 3), the online controller's interface to it, and a character.
#define OBJECT_VTABLE COOP_MAIN(0x1c55b88)
#define INTERFACE_VTABLE COOP_MAIN(0x1c55fe8)
#define CHARACTER_VTABLE COOP_MAIN(0x1c33200)
// A Skell's network object (type 5), which the interface makes with its own function (its +0x220).
#define SKELL_VTABLE COOP_MAIN(0x1c553c8)
#define SKELL_MAKE COOP_MAIN(0x446770)
enum {
    CONTROLLER_ENVIRONMENT = 0x8, CONTROLLER_OWN_PASS = 0x10e9, CONTROLLER_INTERFACE = 0x10f0,
    CONTROLLER_COMMANDS = 0x83f8, ENVIRONMENT_COMMANDS = 0xc98,
    INTERFACE_EVENTS = 0x21,
    OBJECT_CONTROL = 0x10, OBJECT_STATION = 0x28, OBJECT_OWN = 0x30, OBJECT_STATE = 0x64, OBJECT_ENTRY = 0x1d8,
    OBJECT_POSTED = 0x1a50, OBJECT_ASKED = 0x1a5d, OBJECT_NO_DATA = 0x56a,
    ACTOR_SINE = 0x30, ACTOR_COSINE = 0x38, ACTOR_PLACE = 0x50, ACTOR_YAW = 0x64, ACTOR_TYPE = 0xb4, ACTOR_FLAGS = 0xd0,
    ACTOR_CLEANUP = 0xd6, ACTOR_HANDLE = 0x130, ACTOR_EQUIPMENT = 0x180, ACTOR_HOLDER = 0x1c8, ACTOR_NETWORK = 0x1d8,
    ACTOR_ENTRY = 0x28e,
    TYPE_CHARACTER = 2, TYPE_SKELL = 4,
    SKELL_POSTED = 0x1bb0, SKELL_GIVEN = 0x1b58, DESCRIPTOR_MAY_FLY = 0x35,
    SKELL_DESTROYED = 0x218 + 0x3f9,    // in a Skell's object: its record's "destroyed" byte
    SKELL_NO_RECORD = 0x622,            // in a Skell's object: no record was given to it yet
    MODE_PLAYER = 1, MODE_FOLLOWER = 2, MODE_OTHER = 0x20,    // RECORD_MODE
    FLAG_ACTIVE = 1u << 5, FLAG_REMOTE = 1u << 6, FLAG_GOING = 1u << 16,
};

// The party: four entries with the actors, four records with who they are, and the list that the save keeps.
#define PARTY COOP_MAIN(0x1df58d0)
#define RECORDS COOP_MAIN(0x1f90530)
#define SAVE COOP_MAIN(0x1dc1408)
enum {
    ENTRIES = PARTY_SLOTS,
    ENTRY_HANDLE = 0xc, ENTRY_SKELL = 0x10, ENTRY_ON_FOOT = 0x16, ENTRY_SIZE = 0x14,
    RECORD_MODE = 0x28 + 0x12, RECORD_SIZE = 0xb0, SECOND = 0x2e8, SECOND_SIZE = 0x18, SECOND_MODES = SECOND + 0x12,
    DATA = 0x510, DATA_SIZE = 0x748, DATA_SECOND = 0x348, DATA_STATE = 0x78,
    LIST = 0x1b5dc, LIST_SIZE = 8,
    // A character's data in the save, by its number (0: the player's), and in a party record's data at the same place.
    CHARACTER = 0xf8, CHARACTER_SIZE = 0x7f8, CHARACTERS = 0x17, LEVEL = 0x7a, LEVEL_TOP = 99,
    ACTOR_NUMBER = 0x28c, ACTOR_PART = 0x200,
};
// A character's fighter part: its class check, and the calls of its own class for HP, their maximum and TP (2 as the last
// argument, as the game gives) and for making its numbers again from its level and gear, as after a level-up (0: HP stay).
#define PART_IS COOP_MAIN(0x2007b0)
enum { PART_CLASS = 0x26, PART_REFRESH = 0xc8, PART_HP_SET = 0xf0, PART_HP = 0xf8, PART_HP_MAX = 0x110,
       PART_TP_SET = 0x150, PART_TP = 0x158, PART_TP_MAX = 0x178, NUMBERS_LEVEL_SET = 0x110 };

// The bodies of other games that stand in this game's party: each other player, at the index of its station, and on a
// game that is not the owner's, each of the owner's companions, after them at the index of the entry it has there.
enum { STATIONS = COOP_MAX_PEERS, BODIES = STATIONS + ENTRIES, BUILD_MS = 5000, LOOKS_SIZE = 0x348, WHO_SIZE = 0x40 };
// A Skell's record: its parts, gear and colours (main+0xd75c lays it out, main+0x34a830 fills it from the save). Its
// object keeps it from +0x218 (the setter main+0x4380b8: the fields from +0x24 at the same offsets, the word +0x3fc at
// +0x614), so the receiver's comparisons read both at the same offsets. The room is what the game's own callers give.
enum { SKELL_RECORD = 0x218, SKELL_RECORD_ROOM = 0x420 };

enum {
    AWAY,           // no entry
    WANTED,         // the game knows the station: an entry is to be taken
    CLEARING,       // who stood in the entry was told to go
    READY,          // the entry is empty: the player is built once its object has arrived
    BUILDING,       // the game was asked to build the character
    SHOWN,
    LEAVING,        // the character was told to go, for good
    RETURNING,      // the story member was asked back
};
typedef struct {
    int state;
    unsigned station;                   // whose game it comes from
    unsigned from;                      // its entry in that game: 0 for the player, 1 to 3 for a companion
    unsigned entry;                     // 1 to 3; 0: none
    CoopPair object;                    // its object, with an owner's reference of ours
    uint32_t leaving[3];                // the actor that was told to go, and its two weapons
    uint32_t world;                     // the world the character was asked for in
    uint8_t asked;                      // the object's count of the game's own requests, when the entry was ready
    uint64_t since;
    int had;                            // a story member stood in the entry, and this is its record
    uint8_t data[DATA_SIZE], modes[3];
    uint8_t list[LIST_SIZE];            // the entry in the save's party list
} Body;

// Guest-visible memory for the calls.
typedef struct {
    uint8_t descriptor[0x60], data[DATA_SIZE], looks[LOOKS_SIZE], skell[SKELL_RECORD_ROOM];
    CoopPair out;
    uint64_t heap[2];
    float place[3];
    uint32_t handle;
    uint8_t event[COOP_EVENT_BYTES];    // an actor's event record (coop_event_post)
    uint8_t published[0x20];            // a companion's Skell's event record, for the publisher (main+0x1f0700)
} Scratch;

static Scratch *scratch;
static atomic_int on;                   // a session has begun: the hook looks further
static uint64_t thread, controller;
static unsigned own_station, owner_station;
static atomic_uint stations_in;         // byte e: the station whose game has the character in party entry e; 0: this one, or nobody
static atomic_uint held_now;            // the entries held, for the main menu's question from any thread
static Body bodies[BODIES];             // [station] for a player, [STATIONS + entry] for a companion; 0 unused
#define BODY_EACH(b) for (Body *b = bodies + 1; b < bodies + BODIES; b++)
static Body *player_of(unsigned station) { return &bodies[station]; }
static Body *companion_of(unsigned entry) { return &bodies[STATIONS + entry]; }
// An object of this game's, tied to the character it stands for.
typedef struct {
    CoopPair object;
    uint32_t handle;                    // the character the object is tied to; 0: none
    int made;                           // its network part was made here
    unsigned posted;                    // where the object keeps the state it last posted: OBJECT_POSTED or SKELL_POSTED
} Tie;
static Tie own;
static Tie own_skell;                   // this game's player's Skell and its object
static uint16_t own_skell_shown;        // the state its object had while the Skell stood; 0 while it is shown
// The other games' Skells, by body: [station] for a player's, [STATIONS + entry] for one of the owner's companions,
// at the entry the companion has in the owner's game. The object of each one's Skell, held with an owner's reference.
enum { KEPT_EVENTS = 48 };
typedef struct {
    CoopPair object;
    int built;                          // its Skell has stood here: a new world asks for it again
    uint32_t leftover;                  // this game's own Skell that was asked to go from the entry, and when
    uint64_t leftover_ms;
    // Riding (11b): whether the slot here rides as its player's game reports, and what was done to make it so.
    uint8_t wanted, attempts, woken;
    uint64_t mismatch_ms, next_ms;
    uint32_t tried_pilot, tried_skell;  // the actors the attempts were made on: new actors begin them again
    uint32_t settled_skell;             // a Skell actor that was once as reported here: not "just built" any more
    uint32_t parked_handle;             // the Skell actor whose parked animation is counted
    unsigned parked;                    // updates in a row in the parked animation while ridden
    uint32_t seen;                      // what riding() last saw, logged when it changes
    // Event records of its Skell that came while its copy did not stand yet, in their order.
    struct { uint16_t event, movement; uint64_t parameter; } kept[KEPT_EVENTS];
    unsigned kept_count, kept_lost;
} Received;
static Received received[BODIES];
// What the log calls a received Skell: "station 2" for a player's, "station 1's entry 2" for a companion's.
static const char *skell_of(unsigned index) {
    static char name[40];
    if (index <= STATIONS) snprintf(name, sizeof name, "station %u", index);
    else snprintf(name, sizeof name, "station %u's entry %u", owner_station, index - STATIONS);
    return name;
}
static unsigned reports_known, reports_rides;   // stations whose game reported its player, and those that ride
static int own_rides;                           // what this game last reported of its own player (coop_players_rides)
// The companions' riding (11f): what each station's game reported of its companions (bit 0: reported; bit e: the
// companion in its entry e rides), and what this game last reported of its own (coop_players_companions_ride).
static unsigned companion_reports[STATIONS + 1], own_companions_ride;
// A received Skell's object goes as a received player's does (done): the session lets go of it, then our reference.
static void skell_drop(Cpu *c, Received *r, int attached) {
    if (attached) coop_call(c, COOP_MAIN(0xbae8b0), r->object.object, 0, 0, 0, 0);
    coop_shared_release(c, &r->object);
    memset(r, 0, sizeof *r);
}
static int dressed;                     // the game builds this game's player again with other gear
// On the owner's game: the objects of its companions, by party entry, and who each one was given as.
static struct {
    Tie tie;
    uint8_t who[WHO_SIZE];              // the start of the member's data when the object was given them
    Tie skell;                          // the member's Skell and its object (11e)
    uint16_t skell_shown;               // the state that object had while the Skell stood; 0 while it is shown
} companions[ENTRIES];
static uint8_t levels[STATIONS + 1][COOP_LEVEL_BYTES];     // what each station's game told of its characters' levels
static uint32_t world;                  // counts the characters this game's player has had

int coop_players_register(void) {
    if (!scratch) scratch = mem_kernel_alloc(sizeof *scratch, 16);
    return scratch != NULL;
}

static void clear(void) {
    memset(bodies, 0, sizeof bodies);
    atomic_store(&held_now, 0), atomic_store(&stations_in, 0);
    memset(&own, 0, sizeof own);
    memset(&own_skell, 0, sizeof own_skell);
    own_skell_shown = 0;
    memset(received, 0, sizeof received);
    reports_known = reports_rides = 0, own_rides = 0;
    memset(companion_reports, 0, sizeof companion_reports), own_companions_ride = 0;
    memset(companions, 0, sizeof companions);
    memset(levels, 0, sizeof levels);
    dressed = 0;
    world = 0;
}
void coop_players_begin(uint64_t of, unsigned station, unsigned owner) {
    clear();
    controller = of;
    own_station = station;
    owner_station = owner;
    thread = plat_thread_id();
    atomic_store_explicit(&on, 1, memory_order_release);
}

// ---- the party
static uint32_t entry_handle(unsigned entry) { return coop_u32(PARTY, ENTRY_HANDLE + ENTRY_SIZE * entry); }
static uint64_t records(void) { return coop_u64(RECORDS, 0); }
static uint8_t record_mode(unsigned entry) { return coop_u8(records(), RECORD_MODE + RECORD_SIZE * entry); }
static uint8_t record_state(unsigned entry) { return coop_u8(records(), DATA + DATA_SIZE * entry + DATA_STATE); }
static int entry_empty(unsigned entry) {
    return !entry_handle(entry) && !record_mode(entry) && !record_state(entry) &&
           !coop_u32(PARTY, ENTRY_SKELL + ENTRY_SIZE * entry);
}

static unsigned entries_held(void) {
    unsigned mask = 0;
    BODY_EACH(b)
        if (b->entry) mask |= 1u << b->entry;
    return mask;
}
static void hold(void) {
    party_slot_hold(entries_held());
    atomic_store_explicit(&held_now, entries_held(), memory_order_release);
}

// Back at the title every entry is released (party_slots_reset): the party that the entries were taken from is gone,
// and another save's may come, so nothing is put back into it.
static int party_gone(void) { return entries_held() && !party_slots_reserved(); }

// A companion stands in the entry it has in the owner's game, so that what names a companion by its entry means the
// same one everywhere. A player, or a companion whose entry another body holds, takes the highest entry that nobody
// stands in, else the highest one with a story member; never this game's own, 0.
static unsigned entry_choose(const Body *b) {
    unsigned taken = 1 | entries_held();
    if (b->from && !(taken & 1u << b->from)) return b->from;
    for (int empty = 1; empty >= 0; empty--)
        for (unsigned e = ENTRIES - 1; e > 0; e--)
            if (!(taken & 1u << e) && (!empty || entry_empty(e))) return e;
    return 0;
}

static int entry_take(Body *p) {
    unsigned entry = entry_choose(p);
    uint64_t of = records(), save = coop_u64(SAVE, 0);
    if (!entry || !of || !save || !coop_read(of + DATA + DATA_SIZE * entry, p->data, DATA_SIZE) ||
        !coop_read(of + SECOND_MODES + SECOND_SIZE * entry, p->modes + 1, 2) ||
        !coop_read(save + LIST + LIST_SIZE * entry, p->list, LIST_SIZE))
        return 0;
    p->modes[0] = record_mode(entry);
    p->had = !entry_empty(entry);
    p->entry = entry;
    hold();
    return 1;
}

// The game writes the save's party list from who stands in the party when its Active Members screen closes. Another
// game's player there would leave nobody in the list, so a held entry keeps the member it had, unless the player has
// put that member into another entry.
static void list_keep(void) {
    uint64_t list = coop_u64(SAVE, 0) + LIST;
    uint8_t now[ENTRIES][LIST_SIZE];
    if (!coop_read(list, now, sizeof now)) return;
    BODY_EACH(p) {
        if (!p->entry || !memcmp(now[p->entry], p->list, LIST_SIZE)) continue;
        int elsewhere = 0;
        for (unsigned e = 0; e < ENTRIES; e++)
            if (p->had && e != p->entry && !memcmp(now[e], p->list, LIST_SIZE)) elsewhere = 1;
        if (elsewhere) {
            memcpy(p->list, now[p->entry], LIST_SIZE);
            p->had = 0;
            continue;
        }
        memcpy((void *)(uintptr_t)(list + LIST_SIZE * p->entry), p->list, LIST_SIZE);
        memcpy(now[p->entry], p->list, LIST_SIZE);
        rt_log("coop: party entry %u keeps its member in the save", p->entry);
    }
}

// The game writes a save, by hand or by itself: perhaps after the Active Members screen closed and before the next
// update here.
void rt_coop_save(Cpu *c) {
    (void)c;
    if (!atomic_load_explicit(&on, memory_order_acquire)) return;
    if (thread != plat_thread_id()) rt_log("coop: a save on another thread: the party list is as it was last kept");
    else if (!party_gone()) list_keep();
}

// The main menu lets the player open Active Members only while every party member is free: a function (main+0xf17b8)
// asks it of each entry's character (main+0x1f8254, called from four places, one for each entry), and the menu greys
// the row when one says no. A character that another game drives is never free here: its state is that game's, and in
// a mission, where such characters stand, the main menu is not there. On the owner's game, who decides the party, the
// question about an entry that another game's body holds is answered "free"; on the others the row stays grey, and
// the other entries and every other caller get the game's own answer.
int rt_coop_member_free(Cpu *c) {
    static const uint32_t asked_from[ENTRIES] = {0xf180c, 0xf1858, 0xf18a4, 0xf18f0};
    if (!atomic_load_explicit(&on, memory_order_acquire) || own_station != owner_station) return 0;
    unsigned held = atomic_load_explicit(&held_now, memory_order_acquire);
    for (unsigned e = 1; e < ENTRIES; e++)
        if (c->x[30] == COOP_MAIN(asked_from[e]) && (held & 1u << e)) {
            c->x[0] = 1;
            return 1;
        }
    return 0;
}

// The owner's Active Members screen refuses its avatar's entry. The press handler (main+0x89d2bc), in its first state
// (state 0 at +0x58: an entry is being chosen), reads the chosen entry's kind from the screen's own copy of the party
// records (+0x60, eight bytes apart; the record's +0x564, 1 for the avatar), and for kind 1 plays the game's refusal and
// shows its notice instead of opening the reserve list. A pick in an entry another game's player holds would not stay
// (list_keep puts the member back), so that entry is refused the same way: for this one call the copy says avatar, the
// game's own handler runs, and the copy is put back. Every other state, entry, game and caller is the game's own.
int rt_coop_member_pick(Cpu *c) {
    enum { STATE = 0x58, KIND = 0x60, CHOSEN = 0x9c, AVATAR = 1 };
    static int inside;
    uint64_t screen = c->x[0];
    uint16_t state = 1;
    int16_t chosen = 0;
    if (inside || !atomic_load_explicit(&on, memory_order_acquire) || own_station != owner_station ||
        !coop_pointer(screen) || !coop_read(screen + STATE, &state, sizeof state) || state != 0 ||
        !coop_read(screen + CHOSEN, &chosen, sizeof chosen))
        return 0;
    unsigned held = atomic_load_explicit(&held_now, memory_order_acquire);
    if (chosen < 1 || chosen >= ENTRIES || !(held & 1u << chosen)) return 0;
    uint8_t *kind = (uint8_t *)(uintptr_t)(screen + KIND + 8u * (unsigned)chosen);
    uint8_t was = *kind;
    *kind = AVATAR;
    inside = 1;
    coop_call(c, COOP_MAIN(0x89d2bc), screen, 0, 0, 0, 0);
    inside = 0;
    *kind = was;
    rt_log("coop: Active Members refused party entry %d, which another player holds", chosen);
    return 1;
}

// ---- the characters in an entry
// Tells the character that stands in the entry to go, with the game's own removal. 0 when it cannot go yet.
static int entry_clear(Cpu *c, Body *p) {
    uint32_t handle = entry_handle(p->entry);
    uint64_t actor = coop_actor(handle);
    uint16_t entry = 0;
    if (coop_u64(actor, 0) != CHARACTER_VTABLE || coop_u8(actor, ACTOR_TYPE) != TYPE_CHARACTER ||
        !coop_read(actor + ACTOR_ENTRY, &entry, sizeof entry) || entry != p->entry ||
        (coop_u32(actor, ACTOR_FLAGS) & FLAG_GOING))
        return 0;
    p->leaving[0] = handle;
    for (unsigned i = 0; i < 2; i++) p->leaving[1 + i] = coop_u32(actor, ACTOR_EQUIPMENT + 4 * i);
    coop_call(c, COOP_MAIN(0x1ef7e0), actor, 0, 0, 0, 0);
    return 1;
}
// The one told to go is gone with its weapons, and nobody else came. Another one that came is told to go too.
static int entry_cleared(Cpu *c, Body *p) {
    uint32_t handle = entry_handle(p->entry);
    if (handle && handle != p->leaving[0]) entry_clear(c, p);
    if (handle) return 0;
    for (unsigned i = 0; i < 3; i++)
        if (coop_actor(p->leaving[i])) return 0;
    if (record_mode(p->entry) || record_state(p->entry)) coop_call(c, COOP_MAIN(0x34c4f0), p->entry, 0, 0, 0, 0);
    return 1;
}

// The story member's record as it was, through the game's own setters.
static void record_restore(Cpu *c, Body *p) {
    uint64_t of = records(), data = coop_address(scratch->data);
    if (!of) return;
    memcpy(scratch->data, p->data, DATA_SIZE);
    coop_call(c, COOP_MAIN(0x34c380), p->entry, p->modes[0], data, 0, 0);
    coop_call(c, COOP_MAIN(0x34c4c0), p->entry, data + DATA_SECOND, 0, 0, 0);
    uint64_t second = of + SECOND + SECOND_SIZE * p->entry;
    coop_call(c, COOP_MAIN(0x346d84), second, p->modes[1], 0, 0, 0);
    coop_call(c, COOP_MAIN(0x346dc0), second, p->modes[2], 0, 0, 0);
}
// The place each entry's member was asked back to, until the game's command for it runs. A session's end leaves them:
// the command may still wait in the game's queue then.
static struct { int asked; float place[3]; } returning[ENTRIES];

// Asks the game to place the entry's story member, as it does after a fall, where this game's player stands.
static int member_return(Cpu *c, const Body *p, uint64_t actor) {
    float yaw;
    if (!coop_read(actor + ACTOR_PLACE, scratch->place, sizeof scratch->place) ||
        !coop_read(actor + ACTOR_YAW, &yaw, sizeof yaw) || !isfinite(yaw))
        return 0;
    __uint128_t v0 = c->v[0];
    uint32_t bits;
    yaw *= 57.29578f;       // in degrees, in s0
    memcpy(&bits, &yaw, sizeof bits);
    c->v[0] = bits;
    returning[p->entry].asked = 1;
    memcpy(returning[p->entry].place, scratch->place, sizeof scratch->place);
    coop_call(c, COOP_MAIN(0x12be18), p->entry, coop_address(scratch->place), 0, 0, 0);
    c->v[0] = v0;
    return 1;
}
// The game's command that places a member (main+0x123890) waits in a queue that a change of scene leaves as it is. It
// lets go of whoever the entry names, without removing them, and builds the member. After a fall nobody is there. A
// change of scene between member_return and the command builds the whole party, that member too: the command would build
// it twice, and the first would stay in the world with its weapons. Their files are found by party entry alone, so the
// next player in the entry got the first one's weapon files and the game crashed. That one command, known by its entry
// and place, is left out when the member stands there already.
int rt_coop_member_place(Cpu *c) {
    enum { ENTRY = 0x30 };              // the command's: x, y and z eight bytes apart, and the party entry
    if (thread != plat_thread_id()) return 0;
    uint64_t command = c->x[0];
    unsigned entry = coop_u8(command, ENTRY);
    float place[3];
    if (!entry || entry >= ENTRIES || !returning[entry].asked) return 0;
    for (unsigned i = 0; i < 3; i++)
        if (!coop_read(command + 8 * i, &place[i], sizeof place[i])) return 0;
    if (memcmp(place, returning[entry].place, sizeof place)) return 0;
    returning[entry].asked = 0;
    if (!coop_actor(entry_handle(entry))) return 0;
    rt_log("coop: party entry %u's member already stands there: it is not placed again", entry);
    c->x[0] = 0;
    return 1;
}

// ---- another player
static void object_drop(Cpu *c, CoopPair *object, int attached) {
    if (object->object && attached) {
        coop_call(c, COOP_MAIN(0x43e380), object->object, 0, 0, 0, 0);
        coop_call(c, COOP_MAIN(0xbae8b0), object->object, 0, 0, 0, 0);
    }
    coop_shared_release(c, object);
}

// Each player is in entry 0 of its own game, and so its object says: entry 0 here is this game's own player. The object
// is told the entry it was given before the game does anything with it.
static void entry_tell(Cpu *c, const Body *p) {
    int8_t entry = -1;
    if (coop_read(p->object.object + OBJECT_ENTRY, &entry, 1) && entry != (int)p->entry)
        coop_call(c, COOP_MAIN(0x43e4c0), p->object.object, p->entry, 0, 0, 0);
}

// The game's own command that builds a player's character from its object. The game's queues are empty first, so that
// nothing that is still waiting in them is about the same entry.
static int build(Cpu *c, Body *p) {
    uint64_t actors = coop_u64(COOP_MAIN(0x1fefcb0), 0);
    uint16_t state = 0;
    if (!p->object.object || !coop_read(p->object.object + OBJECT_STATE, &state, sizeof state) || !state || !actors ||
        coop_u32(actors, 0x40) || coop_u32(controller, CONTROLLER_COMMANDS) ||
        coop_u32(coop_u64(controller, CONTROLLER_ENVIRONMENT), ENVIRONMENT_COMMANDS))
        return 0;
    entry_tell(c, p);
    uint64_t x4 = c->x[4];
    c->x[4] = p->object.object;         // the fifth argument
    coop_call(c, COOP_MAIN(0x445f80), coop_u64(controller, CONTROLLER_INTERFACE), 0x4a, 3, 1, 0);
    c->x[4] = x4;
    return 1;
}

static void state_set(Body *p, int state) {
    p->state = state;
    p->since = plat_now_ms();
}

// A line of the log about a body: "the player of station 2 ...", "the companion of station 1's entry 2 ...".
static void tell(const Body *p, const char *fmt, ...) {
    char what[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(what, sizeof what, fmt, ap);
    va_end(ap);
    if (p->from) rt_log("coop: the companion of station %u's entry %u %s", p->station, p->from, what);
    else rt_log("coop: the player of station %u %s", p->station, what);
}

static void step(Cpu *c, Body *p) {
    if (p->state == WANTED) {
        if (!entry_take(p)) return;
        tell(p, "takes party entry %u%s", p->entry, p->had ? "; its member is away meanwhile" : "");
        state_set(p, CLEARING);
    }
    uint32_t handle = p->entry ? entry_handle(p->entry) : 0;
    uint64_t actor = coop_actor(handle);
    switch (p->state) {
    case CLEARING:
        if (!entry_cleared(c, p)) break;
        p->asked = coop_u8(p->object.object, OBJECT_ASKED);
        state_set(p, READY);
        break;
    case READY:
        if (actor && coop_u64(actor, ACTOR_HOLDER) == p->object.object && p->object.object) {
            p->world = world;
            state_set(p, BUILDING);             // the game built it itself
        } else if (handle) {
            state_set(p, CLEARING);             // the game built its party again
        } else if (coop_u8(p->object.object, OBJECT_ASKED) != p->asked || build(c, p)) {
            // After a read the game asks for the character itself when the player's looks have changed: one request is
            // enough, two would build the character twice at once.
            p->asked = coop_u8(p->object.object, OBJECT_ASKED);
            p->world = world;
            state_set(p, BUILDING);
        }
        break;
    case BUILDING:
    case SHOWN:
        if (coop_u8(p->object.object, OBJECT_ASKED) != p->asked) {
            // The player's looks have changed: the game takes this character out and builds the player again.
            p->asked = coop_u8(p->object.object, OBJECT_ASKED);
            p->leaving[0] = handle;
            tell(p, "looks different");
        }
        if (p->object.object && coop_u64(actor, ACTOR_HOLDER) == p->object.object) {
            p->world = world;
            if (p->state == BUILDING) {
                tell(p, "stands in party entry %u", p->entry);
                state_set(p, SHOWN);
            }
        } else if ((handle && handle != p->leaving[0]) || p->world != world) {
            // the game built its party again: somebody else is in the entry, or nobody
            tell(p, "is built again");
            p->leaving[0] = 0;
            state_set(p, CLEARING);
        }
        break;
    default:
        break;
    }
}

// The body whose object this is. A new object of another game is its player's when it names entry 0, which is where
// each game's own player stands, and one of the owner's companions when it names entry 1 to 3 and comes from the owner
// while this game is not the owner. NULL for anything else.
static Body *body_of(Cpu *c, uint64_t object, unsigned station) {
    BODY_EACH(b)
        if (b->object.object == object) return b;
    int8_t entry = -1;
    if (!coop_read(object + OBJECT_ENTRY, &entry, 1) || entry < 0 || entry >= ENTRIES ||
        (entry && (station != owner_station || own_station == owner_station)))
        return NULL;
    Body *b = entry ? companion_of((unsigned)entry) : player_of(station);
    if (b->object.object) return NULL;          // that body has its object: this one is no one's
    if (entry && b->state == AWAY) {            // the owner shows this companion: it gets the entry it has there
        b->station = station, b->from = (unsigned)entry;
        state_set(b, WANTED);
    }
    uint64_t control = coop_u64(object, OBJECT_CONTROL);
    if (b->state == AWAY || b->state >= LEAVING || !coop_shared_lock(c, control)) return NULL;
    b->object = (CoopPair){object, control};
    b->asked = coop_u8(object, OBJECT_ASKED);
    return b;
}

int rt_coop_player_read(Cpu *c) {
    if (!atomic_load_explicit(&on, memory_order_acquire) || thread != plat_thread_id()) return 0;
    uint64_t object = c->x[0], station = coop_u64(object, OBJECT_STATION);
    if (c->x[30] != COOP_MAIN(0x3b00d8) || coop_u64(object, 0) != OBJECT_VTABLE ||
        coop_u8(object, OBJECT_OWN) || !station || station > STATIONS || station == own_station)
        return 0;
    Body *p = body_of(c, object, (unsigned)station);
    if (!p || p->state < READY || p->state >= LEAVING) return 1;
    // Somebody else stands in the entry, or nobody any more: a change of scene here. A character built for new looks
    // now would leave that one behind; step() clears the entry and builds the body from the object as it then is.
    uint32_t handle = entry_handle(p->entry);
    if ((handle || p->state == SHOWN) && coop_u64(coop_actor(handle), ACTOR_HOLDER) != object) return 1;
    entry_tell(c, p);
    return 0;
}

// The records of category 1 are an online mission's own state, which its players share: flags, the clock, the weather
// and the mission's progress. Here each player has a story of its own, so they stay in the game that made them. The
// answer 0 is the one the game gives without a queue. The game queues records from many places; this only reads the
// record it is given and keeps nothing, so it needs no check of the thread.
int rt_coop_record_queue(Cpu *c) {
    uint32_t header = 0;
    if (!atomic_load_explicit(&on, memory_order_acquire) || !coop_read(c->x[3], &header, sizeof header) ||
        (header >> 16 & 7) != 1)
        return 0;
    c->x[0] = 0;
    return 1;
}

// A companion's copy on a joined game walks where the owner's object puts it, as a player's does. The owner's records
// also carry its companions' behaviour requests (record 0x13), which this game's reader hands to the copy's own agent,
// as an online mission does for a monster's; the agent runs the behaviour, its animations and actions, and its move
// tasks give the actor a movement input of their own (main+0x1ee8ec(actor, target, speed), called only by behaviour
// tasks). An online mission has no AI companion, so its copies never have a behaviour and an object steering one
// actor; here the two inputs fight and the copy runs in place where it stands (run r10b1: 151 of 282 samples in the run
// animation 212 after a fight, the owner's companion never). That one call is left out for the character of a
// companion's copy, so its agent still plays the behaviour and the object alone moves it (r10b7: the copy idles as the
// owner's companion does, and plays its attacks and Arts). The earlier split-screen mod found the same (its V430).
// Answered on the game's thread only.
int rt_coop_behaviour_move(Cpu *c) {
    if (!atomic_load_explicit(&on, memory_order_acquire) || thread != plat_thread_id()) return 0;
    uint64_t actor = c->x[0], holder = coop_u64(actor, ACTOR_HOLDER);
    if (!holder || coop_u8(actor, ACTOR_TYPE) != TYPE_CHARACTER) return 0;
    BODY_EACH(b) {
        if (b->from && b->object.object == holder) {
            c->x[0] = 0;
            return 1;
        }
    }
    return 0;
}

int coop_players_elsewhere(uint64_t actor) {
    if (!atomic_load_explicit(&on, memory_order_acquire) || thread != plat_thread_id()) return 0;
    const uint64_t holder = coop_u64(actor, ACTOR_HOLDER);
    if (!holder || coop_u8(actor, ACTOR_TYPE) != TYPE_CHARACTER) return 0;
    BODY_EACH(b)
        if (b->object.object == holder) return 1;
    return 0;
}

// The AI's Skell events (11f). A Skell a person drives posts its events with main+0x1f0650, which puts each into the
// Skell's own queue (main+0x1fdbfc) and publishes it as an event record (main+0x1f0700), so its copy on the other games
// handles the same event. For a Skell its AI drives, the game posts four of them to the local queue alone: the flight
// phases 0x29 (the behaviour task, the calls at main+0x4805c and main+0x482fc), the attack 2 and the Art start 0x2c (the
// behaviour script's commands, main+0x3c7c40 and main+0x3c78a0) and the stop 1 (main+0x3c7ca4). A person's Skell posts
// the same events with the same payload through main+0x1f0650 (main+0x204e14, main+0x204ad4, main+0x205244,
// main+0x2041ac to main+0x208650). An online mission has no AI companion, so nothing in the game needs them published;
// here the copies of the owner's companions' Skells took off but stayed in the jump animation, and drew, attacked and
// put their weapons away on the owner's game only (the split-screen mod's V450 and V452 readouts). On the owner's game,
// an event from those five calls to the Skell of one of its companions that has an object is also published, with the
// second half of main+0x1f0650 (the animation from main+0x1f81a0 and main+0x1f0700); the local queue call runs as
// before. The AI's calls come on the game's thread (run s11f4). Brought over from the mod's V451 and V453.
void rt_coop_skell_ai_event(Cpu *c) {
    static const struct { uint32_t event, back; } ways[] = {
        {0x29, 0x48060}, {0x29, 0x48300}, {2, 0x3c7c44}, {0x2c, 0x3c7c44}, {0x2c, 0x3c78a4}, {1, 0x3c7ca8}};
    uint32_t event = (uint32_t)c->x[1];
    unsigned w = 0;
    while (w < sizeof ways / sizeof ways[0] && (ways[w].event != event || COOP_MAIN(ways[w].back) != c->x[30])) w++;
    if (w == sizeof ways / sizeof ways[0]) return;
    if (!atomic_load_explicit(&on, memory_order_acquire) || thread != plat_thread_id() || own_station != owner_station)
        return;
    uint64_t component = c->x[0];
    for (unsigned e = 1; e < ENTRIES; e++) {
        Tie *t = &companions[e].skell;
        uint64_t actor = t->object.object && t->handle ? coop_actor(t->handle) : 0;
        if (!actor || coop_u64(actor, 0x1e0) != component) continue;
        // the publisher's own conditions (main+0x1f0700: a network part at +0x1d0), and no copy (as main+0x1a08f0)
        if (!coop_u64(actor, 0x1d0) || (coop_u32(actor, ACTOR_FLAGS) & FLAG_REMOTE)) return;
        uint64_t part = coop_u64(actor, 0x1f8), payload = c->x[2];
        uint16_t animation = part ? (uint16_t)coop_call(c, COOP_MAIN(0x1f81a0), part, 0, 0, 0, 0) : 0xffff;
        memset(scratch->published, 0, sizeof scratch->published);
        memcpy(scratch->published, &event, 4), memcpy(scratch->published + 4, &animation, 2);
        memcpy(scratch->published + 8, &payload, 8);
        coop_call(c, COOP_MAIN(0x1f0700), actor, coop_address(scratch->published), 0, 0, 0);
        static unsigned told;
        if (told++ < 24)
            rt_log("coop: party entry %u's companion's Skell: its AI's event %x (payload %llu) also goes to the others",
                   e, event, (unsigned long long)payload);
        return;
    }
}

// On a joined game, the owner's records carry its companions' behaviour requests (record 0x13). Their receiver
// (main+0x441bc0) sets the copy's target with main+0x1ef3fc(actor, target), the call at main+0x441c20, for every
// request, and that function posts event 0x5d whether the target changed or not. An AI asks for a behaviour right before
// each Art, so a 0x5d waited in the copy's queue when the Art start (0x2c, published since rt_coop_skell_ai_event) came,
// and the Skell's component refuses an Art start while one of 17 events waits (main+0x195a28, list main+0x1d80f44): in
// the mod's runs the copies took 4 of 15 and 5 of 11 of the owner's Art starts, and 29 of 29 and 20 of 20 with this. For
// the Skell of one of the owner's companions here, that call is left out when the target it names is the one the copy
// has (actor +0x138); the call would change nothing but post the 0x5d. Another target is set as before, and every
// request still goes to the copy's agent. On the owner's game the target is set only when it changes. Brought over from
// the mod's V454.
int rt_coop_skell_copy_target(Cpu *c) {
    if (c->x[30] != COOP_MAIN(0x441c24)) return 0;
    if (!atomic_load_explicit(&on, memory_order_acquire) || thread != plat_thread_id()) return 0;
    uint64_t actor = c->x[0], holder = coop_u64(actor, ACTOR_HOLDER);
    uint32_t target = 0;
    if (!holder || coop_u8(actor, ACTOR_TYPE) != TYPE_SKELL || !coop_read(c->x[1], &target, sizeof target) ||
        target != coop_u32(actor, 0x138))
        return 0;
    for (unsigned s = STATIONS + 1; s < BODIES; s++) {
        if (received[s].object.object != holder) continue;
        static unsigned told;
        if (told++ < 8)
            rt_log("coop: the Skell of %s: a behaviour request names the target it has; the set-target call is left out",
                   skell_of(s));
        c->x[0] = 0;
        return 1;
    }
    return 0;
}

// The action pool (step 10). Hits, attacks, Arts, battle counters and deaths are records of category 2 that the game
// queues for the other games (main+0x4568d0). The controller's update (main+0x45fd50) hands the queued batches to the
// pool's publisher (main+0x457900: each station's batch by main+0x456e50, then the reliable ones by main+0x45d694) only
// while the controller's byte +0x10e9 is set, as in a mission; otherwise it calls main+0x4579b0, which discards them
// (main+0x457240). In a session of the add-on the discard's entry calls the publisher instead and skips the discard:
// the batches leave as the game made them, and the byte stays clear, so nothing else of a mission runs. The other
// games take them as a mission's (main+0x44139c). Category 1 has not been queued (rt_coop_record_queue).
int rt_coop_record_publish(Cpu *c) {
    uint64_t pool = c->x[0];
    if (!atomic_load_explicit(&on, memory_order_acquire) || thread != plat_thread_id() || !coop_pointer(pool)) return 0;
    coop_call(c, COOP_MAIN(0x457900), pool, 0, 0, 0, 0);
    return 1;
}

// A record about another game's character (a hit on it, its heal, a reaction, a buff) is applied by that character's game.
// The game finds the station by the character's party entry in a table it fills by player number (main+0x4465a8, read
// by main+0x45eb50): in a mission the two are the same. Here the first joined player stands in entry 3 on the owner's
// game and has number 1, so the table had no station for it, and the game drops such a record (main+0x77724). The
// answer comes from the entries this file gave out. Any thread may queue a record, so it reads one word the update sets.
static void stations_set(void) {
    unsigned in = 0;
    BODY_EACH(b)
        if (b->entry && b->entry < ENTRIES && (b->state == BUILDING || b->state == SHOWN))
            in |= (b->from ? owner_station : b->station) << 8 * b->entry;
    atomic_store_explicit(&stations_in, in, memory_order_release);
}
void rt_coop_record_station(Cpu *c) {
    uint32_t entry = (uint32_t)c->x[1];
    unsigned station = entry < ENTRIES ? atomic_load_explicit(&stations_in, memory_order_acquire) >> 8 * entry & 0xff : 0;
    if (station) c->x[0] = station;
}

void coop_players_join(unsigned station) {
    if (station < 1 || station > STATIONS || station == own_station || player_of(station)->state != AWAY) return;
    player_of(station)->station = station;
    state_set(player_of(station), WANTED);
}

static void done(Cpu *c, Body *p, int attached) {
    object_drop(c, &p->object, attached);
    memset(p, 0, sizeof *p);
    hold();
}

static int leave(Cpu *c, Body *p, uint64_t actor, int attached) {
    if (!p->entry) {
        if (p->state != AWAY) done(c, p, attached);
        return 1;
    }
    if (!actor) return 0;
    uint32_t handle = entry_handle(p->entry);
    if (p->state < LEAVING) {
        // a character that was asked for comes: it is removed once it is there
        if (p->state == BUILDING && !handle && p->world == world && plat_now_ms() - p->since < BUILD_MS) return 0;
        if (p->state != CLEARING) p->leaving[0] = 0;
        state_set(p, LEAVING);
    }
    if (p->state == LEAVING) {
        if (!entry_cleared(c, p)) return 0;
        if (p->had) {
            record_restore(c, p);
            if (!member_return(c, p, actor)) return 0;
            state_set(p, RETURNING);
            return 0;
        }
    } else if (!coop_actor(handle)) {
        return 0;
    }
    rt_log("coop: party entry %u is %s again", p->entry, p->had ? "its member's" : "empty");
    if (!p->had) coop_call(c, COOP_MAIN(0x1753ec), p->entry, 1, 0, 0, 0);  // the on-foot byte of an empty entry
    done(c, p, attached);
    return 1;
}

static int body_leave(Cpu *c, Body *p, uint64_t actor, int attached, int late) {
    if (leave(c, p, actor, attached)) return 1;
    if (!late) return 0;
    rt_log("coop: party entry %u could not be given back in time: its record is as it was", p->entry);
    if (p->had) record_restore(c, p);
    else coop_call(c, COOP_MAIN(0x34c4f0), p->entry, 0, 0, 0, 0);
    done(c, p, attached);
    return 1;
}

// The station's player goes, and the companions that came from it.
int coop_players_leave(Cpu *c, unsigned station, uint64_t actor, int attached, int late) {
    if (party_gone()) {
        BODY_EACH(b) b->entry = 0;
    }
    if (station <= STATIONS) memset(levels[station], 0, sizeof levels[station]);    // the next one there tells its own
    int all = 1;
    BODY_EACH(b)
        if (b->station == station && b->state != AWAY && !body_leave(c, b, actor, attached, late)) all = 0;
    // The station's Skell goes with it: the game removes it through the station's lookups (main+0x446664), and only
    // our reference is left to let go.
    if (all && station <= STATIONS && received[station].object.object) {
        skell_drop(c, &received[station], attached);
    }
    // and the Skells of the owner's companions with the owner
    for (unsigned e = 1; all && station == owner_station && e < ENTRIES; e++)
        if (received[STATIONS + e].object.object) skell_drop(c, &received[STATIONS + e], attached);
    return all;
}

// ---- this game's player
// The game builds the player's character again when the gear changes. In a mission it then gives the object the
// player's data from the save (main+0x462c80), and the other games build the player again from them. Outside of one it
// leaves that out, so it is done here, once the new character is there. Not after a change of scene: the others would
// build the player again for nothing.
void rt_coop_player_dressed(Cpu *c) {
    if (atomic_load_explicit(&on, memory_order_acquire) && thread == plat_thread_id() && !(uint8_t)c->x[0])
        dressed = 1;
}
static void looks_tell(Cpu *c) {
    memset(scratch->looks, 0, sizeof scratch->looks);
    coop_call(c, COOP_MAIN(0xd5dc), coop_address(scratch->looks), 0, 0, 0, 0);
    coop_call(c, COOP_MAIN(0x34a700), coop_address(scratch->looks), 0, 0, 0, 0);
    scratch->out = own.object;
    coop_call(c, COOP_MAIN(0x449710), coop_u64(controller, CONTROLLER_INTERFACE), 3, coop_address(&scratch->out),
              coop_address(scratch->looks), 0);
    scratch->out = (CoopPair){0, 0};
    rt_log("coop: this game's player looks different: the others are told");
}

// The game's own function makes the object of the character in `entry`, with the descriptor an online mission gives for
// a member of its party: party entry, place, heading. A Skell's object is made the same way, with the interface's
// function for type 5 (`maker`), and its descriptor also says whether the Skell may fly (`may_fly`, +0x35), which the
// object keeps (+0x619) and the other games' copy is built with: without it the copy can neither fly nor show its
// driving animations.
static int object_make_with(Cpu *c, CoopPair *to, unsigned entry, uint64_t actor, uint64_t maker, uint64_t vtable,
                            uint8_t may_fly) {
    uint64_t interface = coop_u64(controller, CONTROLLER_INTERFACE), out = coop_address(&scratch->out);
    float place[3], sine, cosine;
    if (coop_u64(interface, 0) != INTERFACE_VTABLE || !coop_read(actor + ACTOR_PLACE, place, sizeof place) ||
        !coop_read(actor + ACTOR_SINE, &sine, sizeof sine) || !coop_read(actor + ACTOR_COSINE, &cosine, sizeof cosine))
        return 0;
    float heading = atan2f(sine, cosine);
    int32_t number = (int32_t)entry;
    memset(scratch->descriptor, 0, sizeof scratch->descriptor);
    memcpy(scratch->descriptor + 8, &number, sizeof number);
    memcpy(scratch->descriptor + 0x10, place, sizeof place);
    memcpy(scratch->descriptor + 0x20, &heading, sizeof heading);
    scratch->descriptor[0x34] = 1;
    scratch->descriptor[DESCRIPTOR_MAY_FLY] = may_fly;
    scratch->out = (CoopPair){0, 0};
    coop_call(c, maker, interface, coop_address(scratch->descriptor), 0, 0, out);
    // the game gives a weak reference: ours is an owner's
    CoopPair made = scratch->out;
    if (coop_u64(made.object, 0) != vtable || !coop_shared_lock(c, made.control)) return 0;
    *to = made;
    coop_shared_unwatch(c, &scratch->out);
    return 1;
}
static int object_make(Cpu *c, CoopPair *to, unsigned entry, uint64_t actor) {
    return object_make_with(c, to, entry, actor, COOP_MAIN(0x446720), OBJECT_VTABLE, 0);
}

// Gives the character the network part that a mission's characters have, with the game's own steps.
static int network_part(Cpu *c, uint64_t actor, uint32_t handle) {
    uint64_t heap = coop_address(scratch->heap);
    coop_call(c, COOP_MAIN(0x352374), 0, 0, 0, 0, heap);
    uint64_t part = coop_call(c, COOP_MAIN(0x13e17f0), 0x70, heap, 0, 0, 0);
    if (!coop_pointer(part)) return 0;
    scratch->handle = handle;
    coop_call(c, COOP_MAIN(0x1fe93c), part, coop_address(&scratch->handle), 0, 0, 0);
    coop_call(c, COOP_MAIN(0x1ed56c), actor, 0, part, 0, 0);
    coop_call(c, COOP_MAIN(0x1feadc), part, 0, 0, 0, 0);
    return coop_u64(actor, ACTOR_NETWORK) == part;
}

// Ties the object to the character: from then on the character's own update tells the object what it does. The
// player's character is the active one, unless it rides; a companion's never is.
static int tie(Cpu *c, Tie *t, uint64_t actor, uint32_t handle, int player) {
    uint32_t flags = coop_u32(actor, ACTOR_FLAGS);
    int riding = !coop_u8(PARTY, ENTRY_ON_FOOT);
    if ((flags & (FLAG_REMOTE | FLAG_GOING)) || (player && !(flags & FLAG_ACTIVE) && !riding) ||
        (coop_u8(actor, ACTOR_CLEANUP) & 6) || coop_u64(actor, ACTOR_HOLDER) || coop_u64(actor, ACTOR_HOLDER + 8))
        return 0;
    t->made = !coop_u64(actor, ACTOR_NETWORK);
    if (t->made && !network_part(c, actor, handle)) return 0;
    coop_shared_watch(t->object);       // the character's reference is a weak one
    memcpy((void *)(uintptr_t)(actor + ACTOR_HOLDER), &t->object, sizeof t->object);
    if (t->handle) {                    // another character: the others get the whole object once more
        uint32_t none = 0;
        memcpy((void *)(uintptr_t)(t->object.object + (t->posted ? t->posted : OBJECT_POSTED)), &none, sizeof none);
    }
    t->handle = handle;
    return 1;
}
static void untie(Cpu *c, Tie *t, uint64_t actor) {
    if (!t->handle || coop_u32(actor, ACTOR_HANDLE) != t->handle || coop_u64(actor, ACTOR_HOLDER) != t->object.object)
        return;
    if (t->made) coop_call(c, COOP_MAIN(0x1ed5c4), actor, 0, 0, 0, 0);      // the game's own removal of the part
    if (coop_u64(actor, ACTOR_HOLDER) == t->object.object) {
        CoopPair weak = t->object;
        memset((void *)(uintptr_t)(actor + ACTOR_HOLDER), 0, sizeof weak);
        coop_shared_unwatch(c, &weak);
    }
    t->handle = 0;
}

// The object's own update, which in a mission the online controller runs. It compares the state with the last one it
// posted an event for, and sends the whole object while they differ. It writes that word only together with the event,
// which only a mission posts, so it is written here.
static void posted_follow(uint64_t object, unsigned at) {
    uint16_t state = 0;
    if (coop_read(object + OBJECT_STATE, &state, sizeof state) && coop_u32(object, at) != state) {
        uint32_t posted = state;
        memcpy((void *)(uintptr_t)(object + at), &posted, sizeof posted);
    }
}
static void object_update(Cpu *c, uint64_t object) {
    coop_call(c, COOP_MAIN(0x43e140), object, 0, 0, 0, 0);
    posted_follow(object, OBJECT_POSTED);
}

// In an online mission the controller updates all objects itself.
static int objects_ours(void) {
    uint64_t interface = coop_u64(controller, CONTROLLER_INTERFACE);
    return interface && !coop_u8(controller, CONTROLLER_OWN_PASS) && !coop_u8(interface, INTERFACE_EVENTS);
}

static void own_update(Cpu *c, uint64_t actor) {
    if (!own.object.object) {
        if (!object_make(c, &own.object, 0, actor)) return;
        rt_log("coop: this game's player has its object, as station %u", own_station);
    }
    uint32_t handle = coop_u32(actor, ACTOR_HANDLE), had = own.handle;
    if (had != handle) {
        if (!tie(c, &own, actor, handle, 1)) return;
        if (had && dressed) looks_tell(c);
        dressed = 0;
        world++;
    }
    object_update(c, own.object.object);
}

// ---- this game's player's Skell
// The Skell in this game's party entry 0, the game's own actor class with actor type 4. None while the player has no
// Skell (none yet, or destroyed until the Barracks repairs it): then nothing is made and nothing waits for one.
static uint64_t skell_actor_in(unsigned entry) {
    uint64_t actor = coop_actor(coop_u32(PARTY, ENTRY_SKELL + ENTRY_SIZE * entry));
    if (coop_u64(actor, 0) != CHARACTER_VTABLE || coop_u8(actor, ACTOR_TYPE) != TYPE_SKELL) return 0;
    return actor;
}

// The object's state (+0x64) through the interface's own setter (main+0x447610), as the game does for its own Skell
// (main+0x130340): 2 says the Skell is gone, and the other games' update of their copy then retires it; the state it had
// builds it again.
static void skell_state(Cpu *c, const Tie *t, uint16_t state) {
    scratch->out = t->object;
    coop_call(c, COOP_MAIN(0x447610), coop_u64(controller, CONTROLLER_INTERFACE), 5, coop_address(&scratch->out),
              state, 0);
    scratch->out = (CoopPair){0, 0};
}

// The Skell's looks after the hangar. The game builds the Skell actor again when its parts, gear or colours change (the
// Barracks, a gear change). In a mission the owner's refresh (main+0x462d80) then makes the record anew from the save
// (main+0xd75c, main+0x34a830) and gives it to the Skell's object with its setter (main+0x4380b8), which raises the
// object's appearance revision (+0x618); the other games' post-read turns that into the Skell built again. That refresh
// finds the object by the session member's index as party entry, which outside a mission is not this game's entry 0, so
// it is done here, each time this game's Skell is tied to a new actor after its object was made. Only when the record
// differs by the comparison the receiving game makes before it builds a Skell again (main+0x4618c0..0x461910: parts
// main+0x461ad0, gear main+0x461bc0, colours main+0x461cac, each 1 when equal, and the bytes +0x3f4 and +0x3f6): a
// record compared byte by byte also differs in values that change in a fight, and a revision raised then builds the
// other games' copy again, on foot, before its riding is restored.
static int skell_looks_same(Cpu *c, uint64_t was, uint64_t now) {
    uint16_t frame_was = 0, frame_now = 0;
    if (!coop_read(was + 0x3f6, &frame_was, 2) || !coop_read(now + 0x3f6, &frame_now, 2)) return 1;
    return (coop_call(c, COOP_MAIN(0x461ad0), was + 0x24, now + 0x24, 0, 0, 0) & 1) &&
           (coop_call(c, COOP_MAIN(0x461bc0), was + 0x22c, now + 0x22c, 0, 0, 0) & 1) &&
           (coop_call(c, COOP_MAIN(0x461cac), was + 0x364, now + 0x364, 0, 0, 0) & 1) &&
           coop_u8(was, 0x3f4) == coop_u8(now, 0x3f4) && frame_was == frame_now;
}
static void skell_looks_tell(Cpu *c) {
    uint64_t object = own_skell.object.object, now = coop_address(scratch->skell);
    memset(scratch->skell, 0, sizeof scratch->skell);
    coop_call(c, COOP_MAIN(0xd75c), now, 0, 0, 0, 0);
    coop_call(c, COOP_MAIN(0x34a830), now, 0, 0, 0, 0);
    if (skell_looks_same(c, object + SKELL_RECORD, now)) return;
    uint8_t may_fly = (uint8_t)(coop_call(c, COOP_MAIN(0x173ac4), 0, 0, 0, 0, 0) & 1);
    coop_call(c, COOP_MAIN(0x4380b8), object, now, may_fly, 0, 0);
    rt_log("coop: this game's Skell looks different: the others are told");
}

// In a mission the setup makes each player's Skell object right after the player's (main+0x16c268): the same here, once
// the player's object is tied. The Skell's own update (main+0x437af0) then tells the others what it does, and the state
// it last posted (+0x1bb0) follows the state as the player's does, or a parked Skell sends its whole record of about
// 1.3 KB on every update.
static void own_skell_update(Cpu *c) {
    uint64_t actor = skell_actor_in(0);
    if (!actor) {
        // the Skell this object stood for is gone (destroyed, or another world without it): the others are told so
        uint16_t state = 0;
        if (own_skell.object.object && !own_skell_shown && coop_read(own_skell.object.object + OBJECT_STATE, &state,
                                                                     sizeof state) && state != 2) {
            own_skell_shown = state;
            own_skell.handle = 0;
            skell_state(c, &own_skell, 2);
            rt_log("coop: this game's Skell is gone: the others are told");
        }
        // the posted state follows to 2 as well, or the object sends its whole record on every update until the repair
        if (own_skell.object.object) {
            coop_call(c, COOP_MAIN(0x437af0), own_skell.object.object, 0, 0, 0, 0);
            posted_follow(own_skell.object.object, SKELL_POSTED);
        }
        return;
    }
    if (own_skell_shown) {
        // The repair clears the "destroyed" byte in the save's record only. The object's copy would go on to the other
        // games, whose builder (main+0xf44a0) stops at that byte (main+0x33e598) and never builds the Skell again.
        uint8_t standing = 0;
        memcpy((void *)(uintptr_t)(own_skell.object.object + SKELL_DESTROYED), &standing, sizeof standing);
        skell_state(c, &own_skell, own_skell_shown);
        own_skell_shown = 0;
        rt_log("coop: this game's Skell is back: the others are told");
    }
    int made = 0;
    if (!own_skell.object.object) {
        // whether this game's player may fly a Skell yet: the mission setup's own question for its descriptor
        uint8_t may_fly = (uint8_t)(coop_call(c, COOP_MAIN(0x173ac4), 0, 0, 0, 0, 0) & 1);
        if (!object_make_with(c, &own_skell.object, 0, actor, SKELL_MAKE, SKELL_VTABLE, may_fly)) return;
        own_skell.posted = SKELL_POSTED;
        made = 1;
        rt_log("coop: this game's Skell has its object (may fly: %u)", may_fly);
    }
    uint32_t handle = coop_u32(actor, ACTOR_HANDLE);
    if (own_skell.handle != handle) {
        if (!tie(c, &own_skell, actor, handle, 0)) return;
        if (!made) skell_looks_tell(c);   // the object made now has the record already (main+0x443c34..0x443c50)
    }
    coop_call(c, COOP_MAIN(0x437af0), own_skell.object.object, 0, 0, 0, 0);
    posted_follow(own_skell.object.object, SKELL_POSTED);
}

// ---- the owner's companions
// A party entry shows a companion to the others when an AI member stands in it: not this game's player, not another
// game's, and not an entry that another player holds.
static uint64_t companion_actor(unsigned entry) {
    uint8_t mode = record_mode(entry);
    uint64_t actor = coop_actor(entry_handle(entry));
    uint16_t at = 0;
    if ((entries_held() & 1u << entry) || !(mode & MODE_FOLLOWER) || (mode & (MODE_PLAYER | MODE_OTHER)) ||
        coop_u64(actor, 0) != CHARACTER_VTABLE || coop_u8(actor, ACTOR_TYPE) != TYPE_CHARACTER ||
        !coop_read(actor + ACTOR_ENTRY, &at, sizeof at) || at != entry)
        return 0;
    return actor;
}

// Gives the object the member's data, through the game's setter, as the owner's own refresh (main+0x462c80) does for
// the player. The setter raises the data's version, which makes the other games build the character again, unless the
// object's byte "no data yet" is set; the object's making used that byte up for the player's data, which it copies, so
// it is set again for the first data, and the companion is built once.
static void companion_tell(Cpu *c, unsigned entry, int first) {
    uint64_t data = records() + DATA + DATA_SIZE * entry;
    if (first) *(volatile uint8_t *)(uintptr_t)(companions[entry].tie.object.object + OBJECT_NO_DATA) = 1;
    scratch->out = companions[entry].tie.object;
    uint64_t interface = coop_u64(controller, CONTROLLER_INTERFACE);
    coop_call(c, COOP_MAIN(0x449710), interface, 3, coop_address(&scratch->out), data, 0);
    scratch->out = (CoopPair){0, 0};
    coop_read(data, companions[entry].who, WHO_SIZE);
}

// A Skell object of this game's goes the way its own state says a Skell goes, then as a character's object does.
static void skell_object_drop(Cpu *c, Tie *t, int attached) {
    if (!t->object.object) return;
    uint64_t skell = coop_actor(t->handle);
    if (skell) untie(c, t, skell);
    if (attached) {
        skell_state(c, t, 2);
        coop_call(c, COOP_MAIN(0xbae8b0), t->object.object, 0, 0, 0, 0);
    }
    coop_shared_release(c, &t->object);
    memset(t, 0, sizeof *t);
}

// A companion's Skell (11e), as this game's player's: an object made with the mission setup's call, tied to the Skell
// in the companion's entry, told gone (state 2) while the member has no Skell and back when it has one again. The
// object's making copies this game's player's Skell record (main+0x34a830); the member's own record (the second part of
// its data, +0x348) is given with the class's setter (main+0x4380b8), after the byte "no record yet" (+0x622), which the
// making used up, is set again: the setter then raises no appearance revision (+0x618), and the other games build the
// Skell once, after its character, instead of building it at once and again (the split-screen mod's V311, V312, V322).
static uint64_t member_skell_record(unsigned entry) { return records() + DATA + DATA_SIZE * entry + DATA_SECOND; }
static void companion_skell_update(Cpu *c, unsigned entry) {
    Tie *t = &companions[entry].skell;
    uint64_t actor = skell_actor_in(entry);
    if (!actor) {
        uint16_t state = 0;
        if (t->object.object && !companions[entry].skell_shown &&
            coop_read(t->object.object + OBJECT_STATE, &state, sizeof state) && state != 2) {
            companions[entry].skell_shown = state;
            t->handle = 0;
            skell_state(c, t, 2);
            rt_log("coop: party entry %u's companion has no Skell: the others are told", entry);
        }
        if (t->object.object) {
            coop_call(c, COOP_MAIN(0x437af0), t->object.object, 0, 0, 0, 0);
            posted_follow(t->object.object, SKELL_POSTED);
        }
        return;
    }
    if (companions[entry].skell_shown) {
        uint8_t standing = 0;
        memcpy((void *)(uintptr_t)(t->object.object + SKELL_DESTROYED), &standing, sizeof standing);
        skell_state(c, t, companions[entry].skell_shown);
        companions[entry].skell_shown = 0;
        rt_log("coop: party entry %u's companion has its Skell again: the others are told", entry);
    }
    if (!t->object.object) {
        uint8_t may_fly = (uint8_t)(coop_call(c, COOP_MAIN(0x173ac4), 0, 0, 0, 0, 0) & 1);
        if (!object_make_with(c, &t->object, entry, actor, SKELL_MAKE, SKELL_VTABLE, may_fly)) return;
        t->posted = SKELL_POSTED;
        *(volatile uint8_t *)(uintptr_t)(t->object.object + SKELL_NO_RECORD) = 1;
        coop_call(c, COOP_MAIN(0x4380b8), t->object.object, member_skell_record(entry), may_fly, 0, 0);
        rt_log("coop: party entry %u's companion's Skell has its object (may fly: %u)", entry, may_fly);
    }
    uint32_t handle = coop_u32(actor, ACTOR_HANDLE);
    if (t->handle != handle && !tie(c, t, actor, handle, 0)) return;
    coop_call(c, COOP_MAIN(0x437af0), t->object.object, 0, 0, 0, 0);
    posted_follow(t->object.object, SKELL_POSTED);
}

static void companion_drop(Cpu *c, unsigned entry, int attached) {
    Tie *t = &companions[entry].tie;
    if (!t->object.object) return;
    skell_object_drop(c, &companions[entry].skell, attached);
    uint64_t actor = coop_actor(t->handle);
    if (actor) untie(c, t, actor);
    object_drop(c, &t->object, attached);
    memset(&companions[entry], 0, sizeof companions[entry]);
    rt_log("coop: party entry %u shows no companion to the others", entry);
}

static void companions_update(Cpu *c) {
    for (unsigned e = 1; e < ENTRIES; e++) {
        Tie *t = &companions[e].tie;
        uint64_t actor = companion_actor(e);
        if (!actor) {
            // the member left the party, or another player holds the entry; a change of scene leaves it empty a while
            if (t->object.object && (record_mode(e) & (MODE_OTHER | MODE_PLAYER) || !record_mode(e) ||
                                     (entries_held() & 1u << e)))
                companion_drop(c, e, 1);
            continue;
        }
        if (!t->object.object) {
            if (!object_make(c, &t->object, e, actor)) continue;
            companion_tell(c, e, 1);
            rt_log("coop: party entry %u shows its companion to the others", e);
        } else {
            uint8_t who[WHO_SIZE];
            uint64_t data = records() + DATA + DATA_SIZE * e;
            if (coop_read(data, who, WHO_SIZE) && memcmp(who, companions[e].who, WHO_SIZE)) {
                companion_tell(c, e, 0);        // another member stands in the entry
                rt_log("coop: party entry %u has another companion: the others are told", e);
                if (companions[e].skell.object.object)  // and its Skell: the setter raises the revision this time
                    coop_call(c, COOP_MAIN(0x4380b8), companions[e].skell.object.object, member_skell_record(e),
                              coop_u8(companions[e].skell.object.object, 0x619), 0, 0);
            }
        }
        uint32_t handle = coop_u32(actor, ACTOR_HANDLE);
        if (t->handle != handle && !tie(c, t, actor, handle, 0)) continue;
        object_update(c, t->object.object);
        companion_skell_update(c, e);
    }
}

// ---- the other players' Skells
// After another game's Skell object was read (main+0x438580). The object names the entry its Skell has in its own game,
// 0 for that game's player; here the player stands in the entry this game gave it, and the class's own setter
// (main+0x438378) gives the object that entry before the game builds anything from it. The object is held from its first
// read. The game goes on with the read either way.
int rt_coop_skell_read(Cpu *c) {
    if (!atomic_load_explicit(&on, memory_order_acquire) || thread != plat_thread_id()) return 0;
    uint64_t object = c->x[0], station = coop_u64(object, OBJECT_STATION);
    int8_t entry = -1;
    if (coop_u64(object, 0) != SKELL_VTABLE || coop_u8(object, OBJECT_OWN) || !station || station > STATIONS ||
        station == own_station || !coop_read(object + OBJECT_ENTRY, &entry, 1))
        return 0;
    // An object held already, whatever entry it names by now: the setter below changes that.
    unsigned index = 0;
    for (unsigned i = 1; i < BODIES && !index; i++)
        if (received[i].object.object == object) index = i;
    if (!index) {
        // A new object names the entry its Skell has in its own game: 0 for that game's player, 1 to 3 for one of the
        // owner's companions (11e), which only the owner's game shows.
        if (entry < 0 || entry >= ENTRIES || (entry && station != owner_station)) return 0;
        index = entry ? STATIONS + (unsigned)entry : (unsigned)station;
        Received *r = &received[index];
        if (r->object.object) return 0;         // that body's earlier object has not gone yet
        uint64_t control = coop_u64(object, OBJECT_CONTROL);
        Cpu saved = *c;
        int held = coop_shared_lock(c, control);
        *c = saved;
        if (!held) return 0;
        r->object = (CoopPair){object, control};
        rt_log("coop: the Skell of %s has its object here", skell_of(index));
    }
    const Body *p = &bodies[index];
    if (p->entry && entry != (int)p->entry) {
        Cpu saved = *c;
        coop_call(c, COOP_MAIN(0x438378), object, p->entry, 0, 0, 0);
        *c = saved;
    }
    return 0;
}

// ---- this game's Skell, unchanged
// Two setters of the Skell object store a field group and mark the record for publishing without comparing the value
// with the one stored: +0x1b5c (3 floats, main+0x4384ac) and +0x1b68 (4 floats, main+0x4384fc), each called once per
// update (from main+0x44b5ec and main+0x44b5f8). Each sets +0x1b58 to 1 and bit 2 of +0x1b88, which publishes the whole
// record: about 30 packets and 35 KB a second for a Skell that stands still (runs sbase and sval6). The player's setters
// (main+0x43e4e0, main+0x43e534) store each time and mark only when a value moved by more than 1e-6. For this game's own
// Skell the hook (entry of both setters) leaves out a call whose values are the stored ones within the same 1e-6, store
// and mark both, so the next comparison is always against the last value that was marked and a slow drift is still sent
// once it adds up. While +0x1b58 is 0 (a new object: only these two setters write it, main+0x438538 reads it) the call
// goes through, so the byte and its first publication are as the game makes them. Another game's Skell and every other
// object go through unchanged. 1: the call is left out.
int rt_coop_skell_set(Cpu *c, unsigned at, unsigned n) {
    if (!atomic_load_explicit(&on, memory_order_acquire) || !own_skell.object.object ||
        c->x[0] != own_skell.object.object || !coop_u8(c->x[0], SKELL_GIVEN))
        return 0;
    float now[4], was[4];
    if (n > 4 || !coop_read(c->x[1], now, 4 * n) || !coop_read(c->x[0] + at, was, 4 * n)) return 0;
    for (unsigned i = 0; i < n; i++)
        if (!(fabsf(now[i] - was[i]) <= 1e-6f)) return 0;
    return 1;
}

// A Skell of this game's own that still stands in an entry another player now holds: the game gives a new Skell the heap
// group of a model whose owner's name no party entry has any more (main+0xb7370), and this one's entry has the other
// player's name now, so its group would be taken while it still stands, and the build stops on a weapon rig with no
// skeleton. It is asked to go first (main+0x1ef7e0), and the build waits for it, 5 s at most. 1 when none is left.
static int leftover_gone(Cpu *c, Received *r, unsigned entry, uint64_t actor) {
    uint16_t at = 0;
    uint32_t handle = coop_u32(PARTY, ENTRY_SKELL + ENTRY_SIZE * entry);
    int leftover = actor && coop_u64(actor, 0) == CHARACTER_VTABLE && coop_u8(actor, ACTOR_TYPE) == TYPE_SKELL &&
                   coop_read(actor + ACTOR_ENTRY, &at, sizeof at) && at == entry && !coop_u64(actor, ACTOR_HOLDER) &&
                   !coop_u64(actor, ACTOR_HOLDER + 8) && !(coop_u32(actor, ACTOR_FLAGS) & (FLAG_REMOTE | FLAG_GOING));
    uint64_t now = plat_now_ms();
    if (leftover && r->leftover != handle) {
        r->leftover = handle, r->leftover_ms = now;
        coop_call(c, COOP_MAIN(0x1ef7e0), actor, 0, 0, 0, 0);
        rt_log("coop: party entry %u still has this game's own Skell: it is asked to go first", entry);
        return 0;
    }
    if (leftover && now - r->leftover_ms < 5000) return 0;
    r->leftover = 0;
    return 1;
}

// Whether a Skell's model has loaded its files, the game's own question (main+0x1fb248): until then its heap group is not
// settled, and a second Skell built meanwhile gets the same group.
static int skell_loaded(Cpu *c, uint64_t actor) {
    uint64_t model = coop_u64(actor, 0x1f0);
    if (!model || !coop_u32(model, 0x21c) || !coop_u64(model, 0x1ab8)) return 0;
    return (int)(coop_call(c, COOP_MAIN(0x1fb248), model, 0, 0, 0, 0) & 1);
}

// Each received Skell object's own update (main+0x437af0), which in a mission the controller runs for every object: for
// an object of another game it publishes nothing, and it asks for the Skell's creation (event 0x4a) whenever the state
// differs from the one it last posted. It posts only while the interface's events byte is set, which outside a mission
// is clear, so it is set for that call only. A Skell is built after its player stands here and its entry's record is a
// network member's (the game names a Skell's model from that record), and one at a time.
static void kept_post(Cpu *c, Received *r, unsigned station, uint64_t actor);
static void riding(Cpu *c, Received *r, unsigned index, unsigned entry, uint64_t skell);
static void skells_update(Cpu *c) {
    uint64_t interface = coop_u64(controller, CONTROLLER_INTERFACE);
    uint64_t actors[BODIES] = {0};
    int busy = 0, clear = 1;
    // A companion's Skell whose object the session has let go (the owner's companion left, or the session ends there):
    // only our reference is left.
    for (unsigned s = STATIONS + 1; s < BODIES; s++)
        if (received[s].object.object && coop_shared_owners(received[s].object) == 1) {
            skell_drop(c, &received[s], 0);
            rt_log("coop: the Skell of %s is no longer shown by its owner", skell_of(s));
        }
    // First what holds a build back: a Skell that was built and has not loaded yet, or a Skell of this game's own still
    // standing in any entry a received Skell goes to (its heap group would be free for any new Skell).
    for (unsigned s = 1; s < BODIES; s++) {
        Received *r = &received[s];
        const Body *p = &bodies[s];
        uint64_t object = r->object.object;
        if (!object || p->state != SHOWN || !p->entry) continue;
        uint64_t actor = actors[s] = coop_actor(coop_u32(PARTY, ENTRY_SKELL + ENTRY_SIZE * p->entry));
        uint16_t state = 0;
        coop_read(object + OBJECT_STATE, &state, sizeof state);
        if (actor && coop_u64(actor, ACTOR_HOLDER) == object) {
            if (state != 2 && !skell_loaded(c, actor)) busy = 1;
        } else if (state != 2 && !leftover_gone(c, r, p->entry, actor)) {
            clear = 0;
        }
    }
    for (unsigned s = 1; s < BODIES; s++) {
        Received *r = &received[s];
        const Body *p = &bodies[s];
        uint64_t object = r->object.object;
        if (!object || p->state != SHOWN || !p->entry) continue;
        int built = actors[s] && coop_u64(actors[s], ACTOR_HOLDER) == object;
        uint16_t state = 0;
        coop_read(object + OBJECT_STATE, &state, sizeof state);
        if (state == 2 && r->kept_count) {
            rt_log("coop: %u event records of %s's Skell are dropped: its owner reports it gone", r->kept_count,
                   skell_of(s));
            r->kept_count = 0, r->kept_lost = 0;
        }
        if (!built && state != 2) {
            // A parked Skell sends nothing after its first record, which may have come before its player had an entry
            // here: the entry is given here too, with the same setter as after a read.
            int8_t entry = -1;
            if (coop_read(object + OBJECT_ENTRY, &entry, 1) && entry != (int)p->entry)
                coop_call(c, COOP_MAIN(0x438378), object, p->entry, 0, 0, 0);
            if (busy || !clear || !coop_read(object + OBJECT_ENTRY, &entry, 1) || entry != (int)p->entry ||
                !(record_mode(p->entry) & MODE_OTHER))
                continue;
            uint16_t flags = 0;
            if (r->built && coop_read(object + 0x66, &flags, sizeof flags)) {
                // a new world: the object asks for its Skell again (flag bit 3)
                *(volatile uint16_t *)(uintptr_t)(object + 0x66) = (uint16_t)(flags | 8);
                r->built = 0;
                rt_log("coop: the Skell of %s is asked for again", skell_of(s));
            }
            busy = 1;                           // this one is built now: the next waits until it has loaded
        }
        if (built && !r->built) {
            r->built = 1;
            rt_log("coop: the Skell of %s stands in party entry %u", skell_of(s), p->entry);
        }
        uint8_t events = coop_u8(interface, INTERFACE_EVENTS);
        if (!events) *(volatile uint8_t *)(uintptr_t)(interface + INTERFACE_EVENTS) = 1;
        coop_call(c, COOP_MAIN(0x437af0), object, 0, 0, 0, 0);
        if (!events) *(volatile uint8_t *)(uintptr_t)(interface + INTERFACE_EVENTS) = 0;
        if (built) kept_post(c, r, s, actors[s]);
        riding(c, r, s, p->entry, built ? actors[s] : 0);
    }
}

// ---- riding (11b)
// Each game reports whether its player rides with its status (coop_game.c, STATUS_RIDES): the party's first entry names
// the Skell as the body (its on-foot byte +0x16 is 0) and a Skell stands there.
// Read only while this game's own entry is settled: its byte +9 is 1 and the on-foot byte 0 or 1. A world reset or a
// travel builds the entry again (the joiner's first travel to the owner among them), and its Skell's actor is away
// meanwhile; the answer from before holds then, so the other games do not see the player get out and in again.
int coop_players_rides(void) {
    uint8_t on_foot = coop_u8(PARTY, ENTRY_ON_FOOT);
    if (coop_u8(PARTY, ENTRY_ON_FOOT - 1) == 1 && on_foot <= 1 && own_rides != !on_foot) {
        own_rides = !on_foot;
        rt_log("coop: this game's player %s", own_rides ? "rides its Skell" : "is on foot");
    }
    return own_rides;
}

// The same for the owner's companions (11f): bit e for the companion in party entry e that rides, for an entry that
// shows a companion to the others. A companion's entry never has the byte that says the player's is settled (it stays
// 0; the split-screen mod's V333 readout, and run s11f2 here, where reading it so left a riding companion walking): the
// entry rides while it has its character and its Skell and the on-foot byte is 0, as the mod's V334 read it.
unsigned coop_players_companions_ride(void) {
    if (!atomic_load_explicit(&on, memory_order_acquire) || own_station != owner_station) return 0;
    unsigned rides = 0;
    for (unsigned e = 1; e < ENTRIES; e++)
        if (companions[e].tie.object.object && coop_u32(PARTY, ENTRY_HANDLE + ENTRY_SIZE * e) &&
            coop_u32(PARTY, ENTRY_SKELL + ENTRY_SIZE * e) && !coop_u8(PARTY, ENTRY_ON_FOOT + ENTRY_SIZE * e))
            rides |= 1u << e;
    if (rides != own_companions_ride) {
        for (unsigned e = 1; e < ENTRIES; e++)
            if ((rides ^ own_companions_ride) & 1u << e)
                rt_log("coop: party entry %u's companion %s", e, rides & 1u << e ? "rides its Skell" : "is on foot");
        own_companions_ride = rides;
    }
    return rides;
}

// What station's game reported of its companions: `entries` bit e, the companion in its entry e rides.
void coop_players_companion_reports(unsigned station, unsigned entries) {
    if (station >= 1 && station <= STATIONS) companion_reports[station] = 1u | (entries & 0xeu);
}

// What the other games last reported: `known`, the stations whose game reported its player in the world; `rides`, those
// whose player rides.
void coop_players_reports(unsigned known, unsigned rides) {
    reports_known = known, reports_rides = rides & known;
}

// The game's own test before it switches an actor (main+0x1f8168, main+0x1f8068 on the actor's part +0x1f8): the part
// has no loader at +0x20, or the loader's byte +0x20 is set. main+0x111d68 leaves an actor alone that fails it.
static int actor_ready(uint64_t actor) {
    uint64_t part = coop_u64(actor, 0x1f8), loader = part ? coop_u64(part, 0x20) : 0;
    return part && (!loader || coop_u8(loader, 0x20));
}

static void event_post(Cpu *c, uint64_t actor, uint16_t event, uint16_t movement, uint64_t parameter) {
    coop_event_post(c, actor, scratch->event, event, movement, parameter);
}

static uint16_t u16_at(uint64_t base, unsigned offset) {
    uint16_t v = 0;
    return coop_read(base + offset, &v, sizeof v) ? v : 0;
}

// After the game's receiver looked up the actor of an event record (the call at main+0x4413fc to main+0x1f57d0). With no
// actor it drops the record (main+0x441408); in a mission every Skell stands before anybody can board or fly. Here a
// received Skell is built again after each world reset, and its first events after a fast travel (a jump, a take-off)
// can come before it stands: its copy then flew with ground animations. The records of a received Skell that has no
// actor yet are kept in their order and posted to its copy once it stands (kept_post). The game drops them as before.
//
// A record that comes while kept ones still wait (the copy stands, its motion part is not ready yet) is kept behind them,
// and the game is given no actor for it, so that it drops it: otherwise it would reach the copy ahead of older ones.
// Past KEPT_EVENTS the oldest goes, since the newest (a take-off, a landing) says most about the Skell now. Nothing is
// kept for a Skell its owner reports gone (object state 2: destroyed, or another world without it): the repaired Skell
// gets only what comes after it.
void rt_coop_skell_event(Cpu *c) {
    if (!atomic_load_explicit(&on, memory_order_acquire) || thread != plat_thread_id()) return;
    uint64_t record = c->x[19], frame = c->x[29];
    uint32_t handle = 0;
    if (!coop_read(frame - 4, &handle, sizeof handle)) return;
    uint64_t id = coop_u64(record, 0);
    for (unsigned s = 1; s < BODIES; s++) {
        Received *r = &received[s];
        if (!id || !r->object.object || coop_u64(r->object.object, 0x20) != id) continue;
        if ((handle & 0x8007ffff) && !r->kept_count) return;    // the copy stands and nothing waits: the game's own
        uint16_t state = 0;
        coop_read(r->object.object + OBJECT_STATE, &state, sizeof state);
        if (state == 2) return;
        if (r->kept_count == KEPT_EVENTS) {
            memmove(r->kept, r->kept + 1, sizeof r->kept[0] * (KEPT_EVENTS - 1));
            r->kept_count--, r->kept_lost++;
        }
        r->kept[r->kept_count++] = (typeof(r->kept[0])){u16_at(record, 8), u16_at(record, 0xa), coop_u64(record, 0x10)};
        if (handle & 0x8007ffff) *(volatile uint32_t *)(uintptr_t)(frame - 4) = 0;
        return;
    }
}

// The kept records go to the copy once its motion part is ready (the handlers' own test, main+0x1f8068).
static void kept_post(Cpu *c, Received *r, unsigned station, uint64_t actor) {
    if (!r->kept_count || !coop_motion_ready(actor)) return;
    unsigned n = r->kept_count;
    for (unsigned k = 0; k < n; k++) event_post(c, actor, r->kept[k].event, r->kept[k].movement, r->kept[k].parameter);
    rt_log("coop: %u event records of %s's Skell came while it was being built: posted to it in their order "
           "(first %x, last %x; %u older ones not kept)",
           n, skell_of(station), r->kept[0].event, r->kept[n - 1].event, r->kept_lost);
    r->kept_count = 0, r->kept_lost = 0;
}

// A Skell's event to its own handler (main+0x196400, the Skell action component's +0xe0): 0x3d is the boarding, which on
// a copy wakes a parked Skell (main+0x196d2c) and gives its part the request. The movement field is the Skell's present
// animation (main+0x1f81a0 of its part), as a record would carry it. 1 when it was made.
static int skell_wake(Cpu *c, uint64_t skell) {
    uint64_t component = coop_u64(skell, 0x1e0), part = coop_u64(skell, 0x1f8);
    if (!component || !part || coop_u64(coop_u64(component, 0), 0xe0) != COOP_MAIN(0x196400)) return 0;
    uint16_t movement = (uint16_t)coop_call(c, COOP_MAIN(0x1f81a0), part, 0, 0, 0, 0);
    memset(scratch->event, 0, sizeof scratch->event);
    uint32_t id = 0x3d;
    memcpy(scratch->event, &id, 4), memcpy(scratch->event + 4, &movement, 2);
    coop_call(c, COOP_MAIN(0x196400), component, coop_address(scratch->event), 0, 0, 0);
    return 1;
}

// Between games a party entry's "on foot or riding" travels only with the boarding and dismount records. A received
// Skell can be built after those passed: after a world reset (the borrowed entry comes back on foot from this game's
// save, and the other player, who never got out, sends no boarding), at the join of a player whose save loads riding,
// or when a record came before the copy stood. The game keeps it per entry in the on-foot byte (+0x16; 0: the Skell is
// the body) and applies it to the entry's two actors with one function (main+0x111d68(entry, 1, 0)); each of its own
// changes is the setter main+0x1753ec(entry, value) and then that function. Ridden is: the byte 0, the Skell active
// (flag bit 3), and the pilot aboard (pilot flag bit 0 clear). On foot is: the byte 1 and the character active.
//
// When the entry here differs from what the player's game reports, the game's own steps are made:
// - At once while both actors have no unfinished request, the moment the game's world set-up makes that pair (right
//   after it builds an entry's actors), for a Skell that has not yet been as reported here.
// - Otherwise after 2 s, which leave the boarding or dismount record its turn, every 500 ms, 40 times at most; new
//   actors (a world reset, a fast travel) begin the count again. Toward
//   riding, the boarding's own routine for the pilot first (main+0x1ab580 on the pilot's action component, as event
//   0x3d makes it on a copy) and the Skell's handler with event 0x3d if its part's object is not enabled yet. A
//   character left without the active bit on foot gets the function's own call for it (main+0xf94f8), and a Skell whose
//   active bit the pair did not change gets the function's own switch (main+0xfc040), which it skips while the Skell's
//   part has an unfinished request.
// A ridden Skell still in the parked animation (0x2c) after 120 updates gets event 0x3d again, at most three times.
// A companion's Skell (index above STATIONS) follows what the owner reports of the companion in that entry (11f): the
// AI's boarding and getting out reach the other games as records too, and pass before the copy stands just the same.
// Brought over from the split-screen mod (its V225 to V229, V332 to V342, V392, V406 to V408, V429, V433, V455).
static void riding(Cpu *c, Received *r, unsigned index, unsigned entry, uint64_t skell) {
    int wanted;
    if (index <= STATIONS) {
        if (!(reports_known & 1u << index)) return;
        wanted = !!(reports_rides & 1u << index);
    } else {
        unsigned m = companion_reports[owner_station];
        if (!(m & 1)) return;
        wanted = !!(m & 1u << (index - STATIONS));
    }
    const char *who = index <= STATIONS ? "its player" : "its companion";
    uint64_t pilot = coop_actor(coop_u32(PARTY, ENTRY_HANDLE + ENTRY_SIZE * entry));
    uint8_t on_foot = coop_u8(PARTY, ENTRY_ON_FOOT + ENTRY_SIZE * entry);
    uint32_t pf = pilot ? coop_u32(pilot, ACTOR_FLAGS) : 0, sf = skell ? coop_u32(skell, ACTOR_FLAGS) : 0;
    int rides = skell && !on_foot && (sf & 8) && !(pf & 1), walks = on_foot && (pf & 8);
    uint32_t seen = 1u | (uint32_t)wanted << 1 | (uint32_t)rides << 2 | (uint32_t)walks << 3 | (uint32_t)!!skell << 4 |
                    (uint32_t)(on_foot & 3) << 5 | (pilot ? 1u << 7 : 0);
    if (seen != r->seen) {
        r->seen = seen;
        rt_log("coop: party entry %u (%s): %s %s; here the on-foot byte %u, character %08x, Skell %08x%s",
               entry, skell_of(index), who, wanted ? "rides" : "walks", on_foot, pf, sf, skell ? "" : " (none)");
    }
    if (!pilot || coop_u8(pilot, ACTOR_TYPE) != TYPE_CHARACTER || (pf & FLAG_GOING) || (sf & FLAG_GOING)) return;
    if (wanted && !skell) return;                   // the Skell is built first
    uint64_t now = plat_now_ms();
    uint32_t pilot_handle = coop_u32(pilot, ACTOR_HANDLE), skell_handle = skell ? coop_u32(skell, ACTOR_HANDLE) : 0;
    if (wanted ? rides : walks) {
        r->mismatch_ms = 0, r->attempts = 0;
        if (skell) r->settled_skell = skell_handle;
        if (!wanted) return;
        uint16_t animation = (uint16_t)coop_call(c, COOP_MAIN(0x1f81a0), coop_u64(skell, 0x1f8), 0, 0, 0, 0);
        uint32_t handle = coop_u32(skell, ACTOR_HANDLE);
        if (r->parked_handle != handle) r->parked_handle = handle, r->parked = 0, r->woken = 0;
        if (animation != 0x2c) {
            r->parked = 0;
        } else if (++r->parked >= 120 && r->woken < 3 && skell_wake(c, skell)) {
            r->parked = 0, r->woken++;
            rt_log("coop: %s's ridden Skell stayed parked for 120 updates: event 0x3d to its handler (%u)",
                   skell_of(index), r->woken);
        }
        return;
    }
    if (r->wanted != wanted || r->tried_pilot != pilot_handle || r->tried_skell != skell_handle)
        r->wanted = (uint8_t)wanted, r->tried_pilot = pilot_handle, r->tried_skell = skell_handle, r->mismatch_ms = 0,
        r->attempts = 0;
    // "At once" is for a Skell just built (r->settled_skell is another actor): for one that was already as reported, a
    // difference is a record on its way that the status has not caught up with yet (getting out before "walks"), and
    // it gets its 2 s.
    int early = wanted && skell_handle != r->settled_skell && actor_ready(skell) && actor_ready(pilot);
    if (!r->mismatch_ms) {
        r->mismatch_ms = now, r->next_ms = early ? now : now + 2000;
        if (!early) return;
    }
    if (now < r->next_ms || r->attempts >= 40) return;
    r->attempts++, r->next_ms = now + 500;
    if (wanted && !early) {
        uint64_t component = coop_u64(pilot, 0x1e0), part = coop_u64(skell, 0x1f8);
        uint64_t object = part ? coop_u64(part, 0x20) : 0;
        if (component && coop_u64(coop_u64(component, 0), 0xe0) == COOP_MAIN(0x1a8ab0)) {
            coop_call(c, COOP_MAIN(0x1ab580), component, 0, 0, 0, 0);
            if (object && !coop_u8(object, 0x20)) skell_wake(c, skell);
        }
    }
    coop_call(c, COOP_MAIN(0x1753ec), entry, wanted ? 0 : 1, 0, 0, 0);
    coop_call(c, COOP_MAIN(0x111d68), entry, 1, 0, 0, 0);
    uint32_t pf2 = coop_u32(pilot, ACTOR_FLAGS);
    if (!wanted && !(pf2 & 8)) {
        uint64_t part = coop_u64(pilot, 0x1f8);
        if (part) coop_call(c, COOP_MAIN(0xf94f8), pilot, 0, (coop_call(c, COOP_MAIN(0x1f8168), part, 0, 0, 0, 0) & 1) ? 0 : 1, 0, 0);
    }
    if (skell && (!early || r->attempts > 6) && !!(coop_u32(skell, ACTOR_FLAGS) & 8) != wanted) {
        uint64_t part = coop_u64(skell, 0x1f8);
        uint64_t pending = part ? coop_call(c, COOP_MAIN(0x1f8168), part, 0, 0, 0, 0) : 1;
        coop_call(c, COOP_MAIN(0xfc040), skell, wanted ? 2 : 0, (pending & 1) ? 0 : 1, 0, 0);
    }
    if (r->attempts == 1 || r->attempts == 40)
        rt_log("coop: party entry %u (%s) %s here while %s %s: the game's own steps%s, attempt %u",
               entry, skell_of(index), wanted ? "stands on foot" : "rides", who, wanted ? "rides" : "walks",
               early ? ", at once" : "", r->attempts);
}

// ---- levels
// A player's data go to the others when its object is made and after a change of gear, so a level gained in between would
// stay unknown to them. Giving the object new data would make them build the character again, in the middle of the fight
// that paid the level. So the levels go in a message of the session's own (coop_game.c, TYPE_LEVELS), and each game does
// to the character here what the game's own walk over the party does (main+0x1791b0, copies of players too): the level to
// the numbers object, then the part's numbers made again without filling HP. HP keep their share of the maximum until the
// player's own next arrive; the game's level-up itself fills them, on the player's own game.
int coop_players_levels(uint8_t out[COOP_LEVEL_BYTES]) {
    uint64_t save = coop_u64(SAVE, 0);
    memset(out, 0, COOP_LEVEL_BYTES);
    if (!save) return 0;
    out[0] = coop_u8(save, CHARACTER + LEVEL);      // the others are shown the player's own character, whoever leads
    for (unsigned e = 1; own_station == owner_station && e < ENTRIES; e++) {
        uint16_t number = 0;
        uint64_t actor = companions[e].tie.object.object ? companion_actor(e) : 0;
        if (actor && coop_read(actor + ACTOR_NUMBER, &number, sizeof number) && number < CHARACTERS)
            out[e] = coop_u8(save, CHARACTER + CHARACTER_SIZE * number + LEVEL);
    }
    return out[0] != 0;
}

int coop_players_levels_given(unsigned station, const uint8_t *fields, size_t size) {
    if (!station || station > STATIONS || size < COOP_LEVEL_BYTES) return 0;
    memcpy(levels[station], fields, COOP_LEVEL_BYTES);
    return 1;
}

static uint32_t part_get(Cpu *c, uint64_t part, unsigned slot) {
    return (uint32_t)coop_call(c, coop_u64(coop_u64(part, 0), slot), part, 2, 0, 0, 0);
}
static void part_set(Cpu *c, uint64_t part, unsigned slot, uint32_t value) {
    coop_call(c, coop_u64(coop_u64(part, 0), slot), part, value, 2, 0, 0);
}
static void level_follow(Cpu *c, const Body *b) {
    uint8_t level = levels[b->station][b->from];
    uint64_t data = records() + DATA + DATA_SIZE * b->entry, actor = coop_actor(entry_handle(b->entry));
    uint8_t was = coop_u8(data, LEVEL);
    // entry 0 is this game's own player, always
    if (b->state != SHOWN || !b->entry || !level || level > LEVEL_TOP || level == was || entry_handle(b->entry) == b->leaving[0] ||
        coop_u64(actor, 0) != CHARACTER_VTABLE)
        return;
    uint64_t part = coop_u64(actor, ACTOR_PART), numbers;
    if (!part || !(coop_call(c, PART_IS, part, PART_CLASS, 0, 0, 0) & 1) ||
        !(numbers = coop_call(c, COOP_MAIN(0x1ef060), actor, 0, 0, 0, 0)))
        return;
    // the record's own byte as well: it is what is compared above, so a level is given once whatever the object does
    memcpy((void *)(uintptr_t)(data + LEVEL), &level, sizeof level);
    coop_call(c, coop_u64(coop_u64(numbers, 0), NUMBERS_LEVEL_SET), numbers, level, 0, 0, 0);
    uint32_t hp = part_get(c, part, PART_HP), most = part_get(c, part, PART_HP_MAX);
    coop_call(c, coop_u64(coop_u64(part, 0), PART_REFRESH), part, 0, 0, 0, 0);
    uint32_t now = part_get(c, part, PART_HP_MAX), tp = part_get(c, part, PART_TP_MAX);
    if (hp && most && now) {
        uint64_t share = (uint64_t)hp * now / most;
        part_set(c, part, PART_HP_SET, share < 1 ? 1 : share > now ? now : (uint32_t)share);
    }
    if (part_get(c, part, PART_TP) > tp) part_set(c, part, PART_TP_SET, tp);
    char who[24] = "player";
    if (b->from) snprintf(who, sizeof who, "companion %u", b->from);
    rt_log("coop: station %u's %s is level %u now, was %u (HP %u of %u, were %u of %u)", b->station, who, level, was,
           part_get(c, part, PART_HP), now, hp, most);
}

// ---- once per update
void coop_players_update(Cpu *c, uint64_t actor) {
    if (party_gone()) return;
    list_keep();
    if (!actor || !objects_ours()) return;
    own_update(c, actor);
    if (!own.handle) return;
    own_skell_update(c);
    BODY_EACH(b) {
        // The owner no longer shows this companion: the session has let go of its object, which only ours holds now.
        if (b->from && b->object.object && (b->state >= LEAVING || coop_shared_owners(b->object) == 1)) {
            if (b->state < LEAVING) tell(b, "is no longer shown by its owner");
            body_leave(c, b, actor, 0, 0);
            continue;
        }
        if (b->state != AWAY) step(c, b);
        if (b->state == SHOWN) level_follow(c, b);
    }
    stations_set();
    skells_update(c);
    // after the players have taken their entries, so that an entry a player takes is not shown as a companion first
    if (own_station == owner_station) companions_update(c);
}

int coop_players_end(Cpu *c, uint64_t actor, int attached, int late) {
    if (!atomic_load(&on)) return 1;
    int left = 0;
    if (!party_gone()) list_keep();
    for (unsigned s = 1; s <= STATIONS; s++)
        if (!coop_players_leave(c, s, actor, attached, late)) left = 1;
    if (left) return 0;
    for (unsigned e = 1; e < ENTRIES; e++) companion_drop(c, e, attached);
    for (unsigned s = 1; s < BODIES; s++)
        if (received[s].object.object) skell_drop(c, &received[s], attached);
    skell_object_drop(c, &own_skell, attached);
    if (own.object.object) {
        if (own.handle && !actor && !late && coop_actor(own.handle)) return 0;
        if (actor) untie(c, &own, actor);
        object_drop(c, &own.object, attached);
    }
    atomic_store(&on, 0);
    clear();
    return 1;
}

// step notes the game's request for other looks in the update after it was made, frames before another character is there,
// and has a character built itself only in an entry it found empty.
unsigned coop_players_station_in(unsigned entry, int *leaving) {
    uint32_t handle = entry ? entry_handle(entry) : 0;
    *leaving = 0;
    for (unsigned s = 1; handle && s <= STATIONS; s++) {
        const Body *p = player_of(s);
        if (p->entry != entry) continue;
        if (p->state == CLEARING || p->state == LEAVING) *leaving = 1;
        if (p->state != BUILDING && p->state != SHOWN) continue;
        *leaving = handle == p->leaving[0];
        return *leaving ? 0 : s;
    }
    return 0;
}

unsigned coop_players_shown(void) {
    unsigned shown = 0;
    for (unsigned s = 1; s <= STATIONS; s++)
        if (player_of(s)->state == SHOWN) shown |= 1u << s;
    return shown;
}
