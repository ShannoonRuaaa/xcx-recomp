// The co-op game adapter (coop_game.h, docs/sim-online/provider.md).
#include "coop_game.h"

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "coop_addon.h"
#include "coop_bosses.h"
#include "coop_enemies.h"
#include "coop_facial.h"
#include "coop_guest.h"
#include "coop_lift.h"
#include "coop_players.h"
#include "coop_provider.h"
#include "coop_start.h"
#include "coop_topic.h"
#include "coop_world.h"
#include "mod_events.h"
#include "mod_menu.h"

enum {
    STATIONS = COOP_MAX_PEERS,      // stations are 1 to STATIONS
    HOST = 1,                       // the creator's station
    REPEAT_MS = 250,                // a status, and a message without an answer, is sent again after this
    SETTLE_MS = 2000,               // the player has stood in the world this long
    START_MS = 30000,               // a start that is not up by then has failed
    LEAVE_MS = 10000,               // a player that left has its party entry given back by then, whatever the game does
    END_MS = 10000,                 // an end that takes longer is reported, and a new room is left meanwhile
    INBOX_MAX = COOP_TP_BUDGET,     // messages of one station that the game has not taken yet
    RANGE_FAR = 200,                // a joined game this far from the owner (metres, x and z) gets the notice and the return
    RANGE_NEAR = 150,               // and is back in range again this near, so the edge does not flicker
    ARRIVE_MS = 15000,              // a travel's load that has not taken the world down after this is not waited for
    WORLD_MS = 1000,                // the owner's clock and weather are sent again after this; a value the game did not
                                    // take (during a load both routines do nothing) is applied again after this
};

// An adapter message (COOP_WIRE_STATE): domain, type, two bytes of 0, a sequence number, then its fields. All go to
// one station, and each is repeated until it is answered or out of date.
// A build that does not know a domain drops its messages (coop_game_message).
enum { HEADER = 8, DOMAIN_SESSION = 0, DOMAIN_WORLD = 1, DOMAIN_LOOKS = 3 };    // 2 is the add-on's own (coop_addon.c)
enum {
    TYPE_STATUS = 1,        // u8: the flags below, as they are now; repeated for as long as the room is there
    TYPE_TOPIC = 2,         // three u8: the session messages' value (coop_topic.h); repeated until its answer
    TYPE_TOPIC_HAVE = 3,    // the answer: the sequence of the value that was taken
};
// DOMAIN_WORLD: the owner's game sends these to each other game (coop_world.h, coop_enemies.h, docs/sim-online/);
// only the answers go the other way, the lifts, which every game sends to every other, and a joined game's bosses.
enum {
    TYPE_WORLD = 1,         // u16 minute of the day, u16 weather type, then while the owner stands in the world its
                            // place, u32 zone and f32 x, y, z, then u8 how many times the owner's world has gone down
                            // (a load, a game over; counted on, from 0); how things are now, repeated, not answered
                            // (a reader that knows no last byte takes the rest: 4 or 20 bytes without it, 5 or 21 with)
    TYPE_PLACE = 2,         // u32 zone, f32 x, y, z, facing: where the owner is, for a game that has joined; repeated
                            // with the owner's place of the moment until its answer
    TYPE_PLACE_HAVE = 3,    // the answer: this game travelled to the owner
    TYPE_TRAVEL = 4,        // u32 skip travel id: the owner made that fast travel from its map; repeated until its
                            // answer
    TYPE_TRAVEL_HAVE = 5,   // the answer: this game made it too
    TYPE_LIFTS = 6,         // 4 bytes per lift platform this game runs (coop_lift.h); how they are now, repeated, not
                            // answered
    TYPE_BOSSES = 7,        // to the owner: a joined game's bosses that wait for the owner's (coop_bosses.h,
                            // COOP_BOSS_REQUESTS records); how they are now, repeated, not answered
    TYPE_FIGHTS = 8,        // 8 bytes per enemy of the owner's that is fighting, its object's id (coop_enemies.h,
                            // COOP_ENEMIES_FIGHTING at most); how things are now, repeated, not answered
};
// DOMAIN_LOOKS: what the game's own data of a player has no room for. Every game tells every other.
enum {
    TYPE_FACIAL = 1,        // the player's mustache and beard (coop_facial.h, COOP_FACIAL_BYTES); how they are now, repeated,
                            // not answered
    TYPE_LEVELS = 2,        // the levels of the player and of the companions it shows (coop_players.h, COOP_LEVEL_BYTES);
                            // how they are now, repeated, not answered
};
enum {
    STATUS_WORLD = 1,       // this game's player stands in the world
    STATUS_SESSION = 2,     // this game's play session is up and waits for stations
    STATUS_RIDES = 4,       // this game's player rides its Skell (coop_players.c, "riding")
    STATUS_COMPANIONS = 2,  // shift: bits 3 to 5, the owner's companion in party entry 1 to 3 rides its Skell
};

typedef struct Message {
    struct Message *next;
    uint8_t station, kind;
    uint16_t size;
    uint32_t arrival;
    uint8_t bytes[];
} Message;

static atomic_int range_now, return_asked;   // the range (9c), for the menu's thread: see range_update
static atomic_int joined_now;                // a joined game in a running session: the menu row is shown (9c)
static atomic_uint room_now, room_played;    // the room's number (0: none), and the one the play session was begun for

// The room as the add-on tells it. Under the lock.
typedef struct {
    unsigned number;                        // one more for each room; 0: none so far
    int on;
    unsigned self;
    uint32_t arrival[STATIONS + 1];         // of the member at a station; 0: nobody
    uint8_t status[STATIONS + 1];
} Room;
static PlatMutex lock;
static Room told;
static Message *inbox, **inbox_end = &inbox;
static unsigned waiting[STATIONS + 1], dropped;

// The game's side. The controller's thread only.
enum { NO_SESSION, RUNNING, ENDING };
static struct {
    int state;
    Room room;                              // the room the session is for, as of this update
    uint64_t thread, controller;
    CoopProvider *provider;
    uint64_t since;                         // when this state began
    uint8_t flags;                          // this game's status
    uint64_t status_sent;
    uint32_t sequence;
    uint32_t seen[STATIONS + 1];            // the arrival of the member the game was shown at a station
    uint64_t leaving[STATIONS + 1];         // since when that member's player is being taken out of the world
    int players_gone;                       // an end has taken all of them out
    int topic_quiet, up;
    unsigned refused;                       // the last room that was left because of such an end
    int late;                               // an end that takes longer than END_MS was reported
    unsigned players;
    // the session messages' value this game published last, and which stations still have to answer for it
    CoopTopicValue value;
    uint32_t value_sequence;
    uint64_t value_sent;
    unsigned value_open;
    uint32_t value_had[STATIONS + 1];       // the sequence of the last value taken from a station
    uint64_t stood_since, stood_as;         // the world: since when, and as which actor
    // the owner's clock and weather: what this game sent last and when, or what it was given and tried last
    CoopWorld world;
    uint64_t world_sent, world_tried;
    uint32_t world_had;                     // the sequence of the last one taken
    int world_given;
    unsigned world_set;                     // how many times this game's clock or weather was set
    // the owner's world going down: the count (on the owner, with the one sent last, whether its world is down and
    // whether it has stood in the world in this session); on the others, the one taken, and whether this game's player
    // still has to leave the owner's battles
    uint8_t downs, downs_sent;
    int down, stood, downs_given, down_due;
    // the owner: which stations still have to answer its place and its last fast travel, with the sequences asked for
    unsigned place_open, travel_open;
    uint32_t place_sequence[STATIONS + 1], travel_sequence, travel_id;
    unsigned travels;                       // coop_world_map_travels as far as it was sent
    uint64_t place_sent, travel_sent;
    int over;                               // the owner's game over: 1 seen, 2 its world has gone since
    // the others: the owner's place and fast travel to make, with the sequence to answer; place_done: the sequence of
    // the place this game has travelled to, or that a fast travel of the owner's took it past
    CoopPlace place;
    uint32_t place_had, place_done, travel_had, travel_want;
    int place_given, travel_given;
    // the others: the owner's place from its world message, and whether this game is out of range (9c)
    CoopPlace leader;
    int leader_given, away;
    // a travel with the owner that this game made and has not come out of yet (range_update): ARRIVE_*
    int arriving;
    // the owner: a fast travel of its own whose load has not ended yet (its place is left out of its world message)
    int travel_loading;
    uint64_t arriving_since, travel_loading_since;      // when each began to wait for its load (ARRIVE_MS)
    uint32_t screen_logged;                 // the screen mode the update logged last (screen_mode)
    // the lifts: what this game told last and when, and the sequence of the last ones taken from each station
    uint8_t lifts[COOP_LIFTS * COOP_LIFT_BYTES];
    unsigned lift_count;
    uint64_t lifts_sent;
    uint32_t lifts_had[STATIONS + 1];
    // the mustache and beard: what this game told last and when, and the sequence of the last ones taken from each station
    uint8_t facial[COOP_FACIAL_BYTES];
    uint64_t facial_sent;
    uint32_t facial_had[STATIONS + 1];
    uint8_t levels[COOP_LEVEL_BYTES];
    uint64_t levels_sent;
    uint32_t levels_had[STATIONS + 1];
    // a joined game's bosses: what it told last and when; the owner: the sequence of the last ones taken
    uint8_t bosses[COOP_BOSS_REQUESTS * COOP_BOSS_BYTES];
    unsigned boss_bytes;
    uint64_t bosses_sent;
    uint32_t bosses_had[STATIONS + 1];
    // the owner: the fighting enemies it told last and when; a joined game: the sequence of the last list taken
    uint64_t fights[COOP_ENEMIES_FIGHTING];
    unsigned fight_count;
    uint64_t fights_sent;
    uint32_t fights_had;
} g;
static atomic_int awake;                    // there is a room, or a session to end: what the update reads first
static int registered;

// What some of the game's code must hear when it asks "is a play session up?" (main+0x45e710, session_answers.c). In
// the game a session is an online mission, which has its own rewards, its own quest and no story party; here it runs
// in the open world beside the player's own story, so these callers hear no and do what they do offline. The
// answers last as long as the game's session, which ends a little after the room: a story member that is built in
// between is built as offline too.
//
// The names of a character's and a Skell's models are asked per party entry. In a session the entry of the character
// this player controls is "myAvatar"; offline that is Cross's entry, whoever leads (main+0xc3d94). With a story member
// in front the session's names call that member "myAvatar" and leave the member's own name to nobody, so the next
// player who joins gets the member's group of model files while the member still stands, and the game stops on a
// weapon with no skeleton. So each entry of this game's own party, the leader's too, keeps its offline name.
static int asks_for_own(Cpu *c, uint32_t site) {
    // the asked party entry is in a register of the caller; in the entry's character record the character this player
    // controls has bit 0 of its mode set, a story member bit 1 and another game's player bit 5
    unsigned slot = (unsigned)c->x[site == 0xc5b20 ? 21 : 19];
    uint64_t records = 0;
    uint8_t mode = 0;
    return slot <= 3 && coop_read(COOP_MAIN(0x1f90530), &records, sizeof records) &&
           coop_read(records + 0x28 + 0xb0ull * slot + 0x12, &mode, 1) && (mode & 3) && !(mode & 0x20);
}
// One of the game's "not now" conditions for a fast travel is a session, which a fast travel would leave. Two of the
// askers decide about the player's own map: the map itself and the state it reads each frame. The asker's own caller is
// in its stack frame.
static int asks_for_travel(Cpu *c, uint32_t site) {
    (void)site;
    uint64_t caller = 0;
    return coop_read(c->sp + 0x18, &caller, sizeof caller) &&
           (caller == COOP_MAIN(0x562cb8) || caller == COOP_MAIN(0x4162dc));
}
static void answers(const char *owner_name) {
    static const struct { uint32_t site; int (*when)(Cpu *c, uint32_t site); const char *why; } rows[] = {
        {0x6aa04, NULL, "a defeated enemy gives experience"},
        {0x6b5a8, NULL, "a defeated enemy gives class points"},
        {0xfec64, NULL, "an enemy has its base experience"},
        {0xcff80, NULL, "the player's own quests go on"},
        {0xc3b70, asks_for_own, "a member of this party keeps its character model"},
        {0xc3fd8, asks_for_own, "a member of this party keeps its Skell's model"},
        {0xc5b20, asks_for_own, "a member of this party has its stand-in for scenes"},
        {0xc3da4, NULL, "Cross's party entry is found whoever leads"},
        {0xf0c14, asks_for_travel, "the player can fast travel"},
        // a mission's host runs these for everybody; here each game has its own world so far
        {0xe5358, NULL, "a field action's gauge fills"},
        {0xe5848, NULL, "a field action's gauge runs down"},
        {0xe55f0, NULL, "a field action's gauge changes state"},
        {0xe6768, NULL, "a field action's gauge changes state"},
        {0xe6af4, NULL, "a field action's gauge changes state"},
        {0xe56b0, NULL, "a field action's gauge counts its time"},
        {0xe639c, NULL, "a field action's gauge is made"},
        {0xe64f4, NULL, "a field action's gauge is made"},
    };
    int owner = session_answer_owner(owner_name);
    for (size_t i = 0; i < sizeof rows / sizeof *rows; i++)
        session_answer_row(owner, SESSION_TEST_CHECK, rows[i].site, SESSION_DOWN, rows[i].when, 0, rows[i].why);
}

// The game's screen mode, [main+0x1fefb70] + 0xb0 (game_field.c): 4 while its map or main menu is open, 0 on the field.
// Logged by the joined game's update when it changes, so a run shows whether the update runs under the open main menu
// and where a return asked for from it is made (9c, #687).
enum { SCREEN_UNSEEN = 0xffffffffu };
static uint32_t screen_mode(void) { return coop_u32(coop_u64(COOP_MAIN(0x1fefb70), 0), 0xb0); }

static const char *toast_owner = "co-op";   // the add-on's name, for its field toasts (mod_action_toast)
static int range_shown(void) { return atomic_load_explicit(&joined_now, memory_order_acquire); }
static int range_far(void) { return coop_game_range() == COOP_RANGE_FAR; }
static void range_return(void) {
    rt_log("coop: Return to Squad Leader pressed, screen mode %u", screen_mode());
    coop_game_return();
}

int coop_game_register(const char *owner) {
    // The main menu's Online list gets Return to Squad Leader (9c) on a joined game in a running session. There it stays
    // in the list, so the list keeps its length, and is greyed unless the game is out of the owner's range
    // (range_update). Alone and on the owner it is not in the list.
    static const ModMenuRow back = {
        .label = "Return to Squad Leader", .shown = range_shown, .enabled = range_far, .choose = range_return};
    if (registered) return 1;
    registered = coop_provider_register() && coop_topic_register() && coop_start_register() &&
                 coop_players_register() && coop_enemies_register();
    if (registered) answers(owner), mod_menu_runtime_row(&back), toast_owner = owner;
    return registered;
}

// ---- from the add-on
static void list_free(Message *list) {
    while (list) {
        Message *m = list;
        list = m->next;
        free(m);
    }
}

void coop_game_room(int on, unsigned station) {
    if (!registered) return;
    plat_mutex_lock(&lock);
    unsigned number = told.number + (on ? 1 : 0);
    told = (Room){.number = number, .on = on, .self = station};
    atomic_store(&room_now, on ? number : 0);
    Message *list = inbox;
    inbox = NULL;
    inbox_end = &inbox;
    memset(waiting, 0, sizeof waiting);
    if (on) atomic_store(&awake, 1);
    plat_mutex_unlock(&lock);
    list_free(list);
}

void coop_game_member(const CoopPeer *peer, int joined) {
    plat_mutex_lock(&lock);
    told.arrival[peer->station] = joined ? peer->arrival : 0;
    told.status[peer->station] = 0;
    plat_mutex_unlock(&lock);
}

// A session message says how things are now, so a newer one takes the place of one that still waits. Under the lock.
static int replaced(const CoopPeer *from, const uint8_t *bytes, size_t size) {
    for (Message *m = inbox; m; m = m->next)
        if (m->kind == COOP_WIRE_STATE && m->station == from->station && m->arrival == from->arrival &&
            m->bytes[0] == bytes[0] && m->bytes[1] == bytes[1] && m->size == size) {
            memcpy(m->bytes, bytes, size);
            return 1;
        }
    return 0;
}

void coop_game_message(const CoopPeer *from, unsigned kind, const uint8_t *bytes, size_t size) {
    if (!registered || (kind != COOP_WIRE_CARRIER && kind != COOP_WIRE_STATE)) return;
    if (kind == COOP_WIRE_STATE &&
        (size < HEADER || (bytes[0] != DOMAIN_SESSION && bytes[0] != DOMAIN_WORLD && bytes[0] != DOMAIN_LOOKS)))
        return;
    plat_mutex_lock(&lock);
    if (kind == COOP_WIRE_STATE && bytes[0] == DOMAIN_SESSION && bytes[1] == TYPE_STATUS) {
        if (size > HEADER) told.status[from->station] = bytes[HEADER];
    } else if (kind != COOP_WIRE_STATE || !replaced(from, bytes, size)) {
        Message *m = waiting[from->station] < INBOX_MAX ? malloc(sizeof *m + size) : NULL;
        if (m) {
            *m = (Message){.station = from->station, .kind = (uint8_t)kind, .size = (uint16_t)size,
                           .arrival = from->arrival};
            memcpy(m->bytes, bytes, size);
            *inbox_end = m;
            inbox_end = &m->next;
            waiting[from->station]++;
        } else {
            dropped++;
        }
    }
    plat_mutex_unlock(&lock);
}

// ---- messages to the other games
static void domain_send(unsigned station, unsigned domain, unsigned type, uint32_t sequence, const void *fields,
                        size_t size) {
    // the longest fields: the lifts, a joined game's bosses or the owner's fights
    enum {
        LIFT_FIELDS = COOP_LIFTS * COOP_LIFT_BYTES, BOSS_FIELDS = COOP_BOSS_REQUESTS * COOP_BOSS_BYTES,
        FIGHT_FIELDS = COOP_ENEMIES_FIGHTING * 8, MOST = LIFT_FIELDS > BOSS_FIELDS ? LIFT_FIELDS : BOSS_FIELDS,
    };
    uint8_t m[HEADER + (MOST > FIGHT_FIELDS ? MOST : FIGHT_FIELDS)] = {(uint8_t)domain, (uint8_t)type};
    if (size > sizeof m - HEADER) return;
    for (unsigned i = 0; i < 4; i++) m[4 + i] = (uint8_t)(sequence >> 8 * i);
    if (size) memcpy(m + HEADER, fields, size);
    coop_addon_send(station, COOP_WIRE_STATE, m, HEADER + size);
}
static void state_send(unsigned station, unsigned type, uint32_t sequence, const void *fields, size_t size) {
    domain_send(station, DOMAIN_SESSION, type, sequence, fields, size);
}
static uint32_t sequence_of(const Message *m) {
    return (uint32_t)m->bytes[4] | (uint32_t)m->bytes[5] << 8 | (uint32_t)m->bytes[6] << 16 | (uint32_t)m->bytes[7] << 24;
}

static void status_tell(uint8_t flags, uint64_t now) {
    if (flags == g.flags && g.status_sent && now - g.status_sent < REPEAT_MS) return;
    g.flags = flags;
    g.status_sent = now;
    g.sequence++;
    for (unsigned s = 1; s <= STATIONS; s++)
        if (g.room.arrival[s]) state_send(s, TYPE_STATUS, g.sequence, &flags, 1);
}

// Only into the room the play session was begun for: it still says goodbye while it closes, and in a room that started
// again another player may be at that station.
static int link_send(void *context, unsigned station, const void *packet, size_t size) {
    (void)context;
    if (atomic_load(&room_now) != atomic_load(&room_played)) return 0;
    return coop_addon_send(station, COOP_WIRE_CARRIER, packet, size);
}
static unsigned link_budget(void *context, unsigned station) {
    (void)context;
    return coop_addon_budget(station);
}

// ---- the world
// The player's character, from the party's first entry; 0 while there is none.
static uint64_t player_actor(void) {
    uint64_t party = COOP_MAIN(0x1df58d0), actor = coop_actor(coop_u32(party, 0xc));
    return coop_u8(party, 0x15) == 1 && coop_u8(actor, 0xb4) == 2 && coop_u64(actor, 0x1f0) ? actor : 0;
}

// The player has stood in the open world for a while: not at the title, not in the Barracks, no change of scene.
static int world_up(uint64_t now) {
    uint64_t actor = player_actor(), change = coop_u64(COOP_MAIN(0x26d7228), 0);
    uint32_t scene = 1;
    char map[8] = "";
    int there = actor && coop_read(COOP_MAIN(0x1f97dbc), &scene, sizeof scene) && scene == 0 &&
                coop_read(COOP_MAIN(0x1f97ed8), map, sizeof map) && !memcmp(map, "ma9990", 7) &&
                change && !coop_u64(change, 0x78) && !(coop_u8(change, 0x80) & 1) && !coop_u64(change, 0x88);
    if (!there || actor != g.stood_as) {
        g.stood_as = there ? actor : 0;
        g.stood_since = now;
        return 0;
    }
    return now - g.stood_since >= SETTLE_MS;
}

// ---- the session
static void end(const char *why) {
    if (g.state != RUNNING) return;
    rt_log("coop: the play session ends: %s", why);
    g.state = ENDING;
    atomic_store(&range_now, COOP_RANGE_NONE);
    atomic_store(&joined_now, 0);
    coop_lift_stop();
    coop_facial_stop();
    g.since = plat_now_ms();
    g.topic_quiet = g.late = 0;
}

static void begin(Cpu *c, uint64_t controller, uint64_t now) {
    static const CoopProviderLink link = {.send = link_send, .budget = link_budget};
    int host = g.room.self == HOST;
    CoopPair messaging = coop_topic_new(c);
    g.provider = messaging.object ? coop_provider_new(g.room.self, &link, messaging) : NULL;
    if (!g.provider) {
        coop_shared_release(c, &messaging);
        coop_topic_free(c);
        coop_addon_give_up("no memory for the play session");
        return;
    }
    atomic_store(&room_played, g.room.number);
    g.state = RUNNING;
    session_answers_hold(1);
    g.since = now;
    g.thread = plat_thread_id();
    g.controller = controller;
    g.up = 0;
    g.players = 0;
    g.value_sequence = g.value_open = 0;
    g.players_gone = 0;
    memset(g.seen, 0, sizeof g.seen);
    memset(g.leaving, 0, sizeof g.leaving);
    coop_players_begin(controller, g.room.self, HOST);
    coop_enemies_begin(controller, g.room.self, HOST);
    memset(g.value_had, 0, sizeof g.value_had);
    g.world_sent = g.world_tried = 0;
    g.world_had = 0;
    g.world_given = 0;
    g.downs = g.downs_sent = 0, g.down = g.stood = g.downs_given = g.down_due = 0;
    g.place_open = g.travel_open = 0;
    g.place_given = g.travel_given = 0;
    g.place_done = 0;
    g.leader_given = g.away = 0;
    g.arriving = g.travel_loading = 0;      // a travel the last session ended in is not this session's
    atomic_store(&range_now, COOP_RANGE_NONE);
    atomic_store(&return_asked, 0);
    atomic_store(&joined_now, !host);
    g.screen_logged = SCREEN_UNSEEN;
    g.over = 0;
    g.travels = coop_world_map_travels(&g.travel_id);
    g.lift_count = 0, g.lifts_sent = 0;
    memset(g.lifts_had, 0, sizeof g.lifts_had);
    coop_facial_start();
    memset(g.facial, 0, sizeof g.facial), g.facial_sent = 0;
    memset(g.facial_had, 0, sizeof g.facial_had);
    memset(g.levels, 0, sizeof g.levels), g.levels_sent = 0;
    memset(g.levels_had, 0, sizeof g.levels_had);
    g.boss_bytes = 0, g.bosses_sent = 0;
    memset(g.bosses_had, 0, sizeof g.bosses_had);
    g.fight_count = 0, g.fights_sent = 0, g.fights_had = 0;
    coop_lift_start(g.room.self, HOST);
    rt_log("coop: starting the game's play session as station %u (%s)", g.room.self, host ? "host" : "joining");
    if (!coop_start_begin(c, controller, host, g.provider)) {
        end("the game did not build it");
        coop_addon_give_up("the play session did not start");
    } else if (!coop_provider_connect(g.provider)) {
        end("the game did not listen to it");
        coop_addon_give_up("the play session did not start");
    }
}

// Shows the game the members that have a session, and takes away those that left. A member that left and came back
// between two updates has another arrival number, so it is taken away first. Its player leaves the world before its
// station leaves the session, which still holds the player's object then.
static void stations(Cpu *c, uint64_t actor, uint64_t now) {
    for (unsigned s = 1; s <= STATIONS; s++) {
        uint32_t arrival = g.room.arrival[s];
        if (g.seen[s] && g.seen[s] != arrival) {
            if (!g.leaving[s]) g.leaving[s] = now;
            if (!coop_players_leave(c, s, actor, 1, now - g.leaving[s] > LEAVE_MS)) continue;
            g.leaving[s] = 0;
            rt_log("coop: station %u leaves the play session", s);
            coop_provider_remove(c, g.provider, s);
            g.seen[s] = 0;
            g.value_open &= ~(1u << s);
            g.value_had[s] = 0;
            g.place_open &= ~(1u << s);
            g.travel_open &= ~(1u << s);
            g.lifts_had[s] = 0, g.bosses_had[s] = 0, g.facial_had[s] = 0, g.levels_had[s] = 0;
            coop_lift_left(s);
            coop_facial_left(s);
            coop_bosses_left(s);
        }
        if (!g.seen[s] && arrival && (g.flags & STATUS_SESSION) && (g.room.status[s] & STATUS_SESSION) &&
            coop_provider_add(c, g.provider, s)) {
            rt_log("coop: station %u enters the play session", s);
            g.seen[s] = arrival;
            coop_players_join(s);
            if (g.room.self == HOST) g.place_open |= 1u << s, g.place_sequence[s] = ++g.sequence, g.place_sent = 0;
            g.lifts_sent = 0, g.fights_sent = 0, g.facial_sent = 0, g.levels_sent = 0;
            if (g.value_sequence) g.value_open |= 1u << s, g.value_sent = 0;
        }
    }
}

// The game's published session value: to every station, until each has answered.
static void topic_send(Cpu *c, uint64_t now) {
    if (coop_topic_take(&g.value)) {
        g.value_sequence = ++g.sequence;
        g.value_open = 0;
        g.value_sent = 0;
        for (unsigned s = 1; s <= STATIONS; s++)
            if (g.seen[s]) g.value_open |= 1u << s;
    }
    if (!g.value_open) {
        coop_topic_done(c, 1);
        return;
    }
    if (g.value_sent && now - g.value_sent < REPEAT_MS) return;
    g.value_sent = now;
    uint8_t fields[3] = {g.value.can_join, g.value.in_progress, g.value.flag};
    for (unsigned s = 1; s <= STATIONS; s++)
        if (g.value_open & 1u << s) state_send(s, TYPE_TOPIC, g.value_sequence, fields, sizeof fields);
}

// The owner's clock and weather: the owner sends them to every station in the session when they change and every
// WORLD_MS; another game gives them to its world once its player stands there (coop_world.c).
static void travel_share(Cpu *c, uint64_t actor, uint64_t now);
static void lifts_share(uint64_t now);
static void facial_share(uint64_t now);
static void levels_share(uint64_t now);
static void bosses_share(uint64_t now);
static void fights_share(uint64_t now);
static void range_update(uint64_t actor, uint64_t now);
static void range_restart(void);
static void world_share(Cpu *c, uint64_t actor, uint64_t now) {
    travel_share(c, actor, now);
    lifts_share(now);
    facial_share(now);
    levels_share(now);
    bosses_share(now);
    fights_share(now);
    if (g.room.self == HOST) {
        int down = !actor && g.stood;
        if (down && !g.down) g.downs++;
        g.down = down;
        g.stood |= actor != 0;
        // From its own fast travel until that load has taken the world down and it stands again, the owner still reads
        // the place it left: it is left out, as while the owner is out of the world (the others have no range then).
        // A fast travel the game was asked for and did not carry out has no load: after ARRIVE_MS with the world still
        // up it is not waited for, and the place is sent again.
        if (g.travel_loading == 1 && !actor) g.travel_loading = 2;
        else if (g.travel_loading == 2 && actor) g.travel_loading = 0;
        else if (g.travel_loading == 1 && now - g.travel_loading_since >= ARRIVE_MS) {
            g.travel_loading = 0;
            rt_log("coop: this game's fast travel made no load in %u s: its place is sent again", ARRIVE_MS / 1000u);
        }
        CoopWorld w;
        if (!coop_world_read(&w)) return;
        int changed = w.weather != g.world.weather || coop_world_clock_differs(w.minute, g.world.minute) ||
                      g.downs != g.downs_sent;
        if (!changed && g.world_sent && now - g.world_sent < WORLD_MS) return;
        g.world = w;
        g.world_sent = now;
        g.downs_sent = g.downs;
        g.sequence++;
        uint8_t f[21] = {(uint8_t)w.minute, (uint8_t)(w.minute >> 8), (uint8_t)w.weather, (uint8_t)(w.weather >> 8)};
        CoopPlace at;
        size_t size = 4;
        if (actor && !g.travel_loading && coop_world_place(&at) && at.zone)
            memcpy(f + 4, &at.zone, 4), memcpy(f + 8, at.p, 12), size = 20;
        f[size++] = g.downs;    // the last byte, after the place or in its stead
        for (unsigned s = 1; s <= STATIONS; s++)
            if (g.seen[s]) domain_send(s, DOMAIN_WORLD, TYPE_WORLD, g.sequence, f, size);
        return;
    }
    if (g.down_due && actor) {
        g.down_due = 0;
        coop_enemies_owner_down(c, actor);
    }
    range_update(actor, now);
    if (!g.world_given || !actor || (g.world_tried && now - g.world_tried < WORLD_MS)) return;
    g.world_tried = now;
    unsigned set = coop_world_apply(c, &g.world);
    if (set && (g.world_set++ < 16 || !(g.world_set & 63)))
        rt_log("coop: this game takes the owner's%s%s (%02u:%02u, weather %u)",
               set & COOP_WORLD_SET_CLOCK ? " clock" : "", set & COOP_WORLD_SET_WEATHER ? " weather" : "",
               g.world.minute / 60u, g.world.minute % 60u, g.world.weather);
}

// The range (9c). The owner's placements make its enemies near the owner and take them back farther out: in a measured
// run (#396) most appeared within 150 m of the owner and went between 150 and 250 m. So a joined game that stands more
// than RANGE_FAR from the owner, or in another zone, has left the shared world: it gets a field toast once, and the
// main menu's Return to Squad Leader row is enabled (mod_menu_adapter.c asks coop_game_range). It is in range again
// below RANGE_NEAR. The return is the join's travel (coop_world_go) to the owner's place from its last world message;
// the row asks for it from the menu's thread and this update makes it.
// The owner's place is compared only with where this game stands with it: not while a travel with the owner waits (the
// join's, a fast travel's, the one after its game over), where this game still stands at the place from before, and
// not with a place from before such a travel or from before the owner left the world (range_restart, and a world
// message without a place). There is no range then, and no return. Nor is there until such a travel of this game's is
// over: its request is made on a later frame, and a map jump's or a fast travel's load can take seconds, during which
// the game still reads the place from before it (#687: the notice came during the join's load, from another zone); a
// move within the zone has no load. The owner leaves its place out of its world message from its own fast travel
// until that load is over, for the same reason. A request whose frame made no move ends the hold at once, and a
// load that has not taken the world down ARRIVE_MS after the move was made is not waited for, on either side.
int coop_game_range(void) { return atomic_load_explicit(&range_now, memory_order_acquire); }
int coop_game_return(void) {
    if (coop_game_range() != COOP_RANGE_FAR) return 0;
    atomic_store_explicit(&return_asked, 1, memory_order_release);
    return 1;
}
// This game makes a travel with the owner: the owner's place it has, where it is out of range, and a return asked for
// are all from before it.
enum { ARRIVE_ASKED = 1, ARRIVE_LOADING, ARRIVE_LOADED };
static void range_restart(void) {
    g.leader_given = g.away = 0;
    g.arriving = ARRIVE_ASKED;
    atomic_store_explicit(&range_now, COOP_RANGE_NONE, memory_order_release);
    atomic_store_explicit(&return_asked, 0, memory_order_release);
}
static void range_update(uint64_t actor, uint64_t now) {
    CoopPlace at;
    uint32_t mode = screen_mode();
    if (mode != g.screen_logged) {
        g.screen_logged = mode;
        rt_log("coop: the co-op update runs, screen mode %u", mode);
    }
    // A travel this game made with the owner is over once it was made, and, for a map jump or a fast travel, once its
    // load took the world down and the world stands again (actor is 0 until world_up says so).
    if (g.arriving == ARRIVE_ASKED) {
        int went = coop_world_went();
        // a request whose frame made no move (COOP_GO_NONE) is over as one within the zone is: no load follows
        if (went != COOP_GO_WAITING)
            g.arriving = went == COOP_GO_LOAD ? ARRIVE_LOADING : 0, g.arriving_since = now;
    }
    // A load that never comes (a fast travel the game was asked for and did not carry out) would hold the range for
    // the rest of the session: after ARRIVE_MS with the world still up the travel is over.
    if (g.arriving == ARRIVE_LOADING && !actor) g.arriving = ARRIVE_LOADED;
    else if (g.arriving == ARRIVE_LOADED && actor) g.arriving = 0;
    else if (g.arriving == ARRIVE_LOADING && now - g.arriving_since >= ARRIVE_MS) {
        g.arriving = 0;
        rt_log("coop: this game's travel made no load in %u s: its range is judged again", ARRIVE_MS / 1000u);
    }
    int travelling = (g.travel_given && g.travel_want) || (g.place_given && g.place_done != g.place_had);
    if (!actor || travelling || g.arriving || !g.leader_given || !coop_world_place(&at) || !at.zone) {
        atomic_store_explicit(&range_now, COOP_RANGE_NONE, memory_order_release);
        return;
    }
    float dx = at.p[0] - g.leader.p[0], dz = at.p[2] - g.leader.p[2], d = sqrtf(dx * dx + dz * dz);
    int other_zone = at.zone != g.leader.zone;
    if (!g.away && (other_zone || d > RANGE_FAR)) {
        g.away = 1;
        rt_log("coop: this game is out of the owner's range (%s%.0f m)", other_zone ? "another zone, " : "", d);
        mod_action_toast(toast_owner, "You are far from the squad leader.");
    } else if (g.away && !other_zone && d < RANGE_NEAR) {
        g.away = 0;
        rt_log("coop: this game is in the owner's range again (%.0f m)", d);
    }
    atomic_store_explicit(&range_now, g.away ? COOP_RANGE_FAR : COOP_RANGE_NEAR, memory_order_release);
    // A return the dev warp cannot take now (another move waits) is asked for again at the next update.
    if (!atomic_load_explicit(&return_asked, memory_order_acquire)) return;
    if (!g.away) atomic_store_explicit(&return_asked, 0, memory_order_release);
    else if (coop_world_go(&g.leader)) {
        atomic_store_explicit(&return_asked, 0, memory_order_release);
        g.arriving = ARRIVE_ASKED;      // as for a travel with the owner: no range until it is over
        rt_log("coop: this game returns to the owner, zone %u at %.1f %.1f %.1f, screen mode %u", g.leader.zone,
               g.leader.p[0], g.leader.p[1], g.leader.p[2], mode);
    }
}

// Travelling with the owner. A game that joins travels to where the owner is; when the owner makes a fast travel from
// its map, the others make the same one; after the owner's game over, once its world is back where the game put its
// party again, the others travel to it. The owner repeats each until it is answered, with its place of the moment, so a
// game that is loading gets it once it stands in the world again.
static void travel_share(Cpu *c, uint64_t actor, uint64_t now) {
    (void)c;
    if (g.room.self == HOST) {
        uint32_t id = 0;
        unsigned travels = coop_world_map_travels(&id);
        if (travels != g.travels) {
            g.travels = travels;
            g.travel_id = id;
            g.travel_sequence = ++g.sequence;
            g.travel_open = 0;
            g.travel_sent = 0;
            for (unsigned s = 1; s <= STATIONS; s++)
                if (g.seen[s]) g.travel_open |= 1u << s;
            rt_log("coop: this game's fast travel to skip travel %u goes to the others", id);
            g.travel_loading = 1, g.travel_loading_since = now;
        }
        if (g.travel_open && (!g.travel_sent || now - g.travel_sent >= REPEAT_MS)) {
            g.travel_sent = now;
            uint8_t f[4];
            for (unsigned i = 0; i < 4; i++) f[i] = (uint8_t)(g.travel_id >> 8 * i);
            for (unsigned s = 1; s <= STATIONS; s++)
                if (g.travel_open & 1u << s) domain_send(s, DOMAIN_WORLD, TYPE_TRAVEL, g.travel_sequence, f, 4);
        }
        unsigned over = coop_world_game_over();
        if (over) g.over = 1;
        else if (g.over == 1 && !actor) g.over = 2;
        else if (g.over == 2 && actor) {
            g.over = 0;
            g.place_sent = 0;
            for (unsigned s = 1; s <= STATIONS; s++)
                if (g.seen[s]) g.place_open |= 1u << s, g.place_sequence[s] = ++g.sequence;
            rt_log("coop: this game's party is back after its game over; the others travel to it");
        }
        CoopPlace at;
        if (g.place_open && (!g.place_sent || now - g.place_sent >= REPEAT_MS) && actor && coop_world_place(&at)) {
            g.place_sent = now;
            uint8_t f[20];
            memcpy(f, &at.zone, 4), memcpy(f + 4, at.p, 12), memcpy(f + 16, &at.facing, 4);
            for (unsigned s = 1; s <= STATIONS; s++)
                if (g.place_open & 1u << s) domain_send(s, DOMAIN_WORLD, TYPE_PLACE, g.place_sequence[s], f, sizeof f);
        }
        return;
    }
    if (!actor) return;
    // a fast travel of the owner takes this game where the owner is, so it counts as the travel of the join too
    if (g.travel_given && g.travel_want && coop_world_go_skip(g.travel_want)) {
        rt_log("coop: this game follows the owner's fast travel to skip travel %u", g.travel_want);
        g.travel_want = 0;
        if (g.place_given) g.place_done = g.place_had;
        range_restart();
        domain_send(HOST, DOMAIN_WORLD, TYPE_TRAVEL_HAVE, g.travel_had, NULL, 0);
    } else if (g.place_given && g.place_done != g.place_had && coop_world_go(&g.place)) {
        rt_log("coop: this game travels to the owner, zone %u at %.1f %.1f %.1f", g.place.zone, g.place.p[0],
               g.place.p[1], g.place.p[2]);
        g.place_done = g.place_had;
        range_restart();
        domain_send(HOST, DOMAIN_WORLD, TYPE_PLACE_HAVE, g.place_had, NULL, 0);
    }
}

// The lifts: every game tells every other the platforms it runs when they change and every WORLD_MS (coop_lift.c).
static void lifts_share(uint64_t now) {
    uint8_t f[COOP_LIFTS * COOP_LIFT_BYTES];
    unsigned n = coop_lift_own(f, now);
    int changed = n != g.lift_count || memcmp(f, g.lifts, n * COOP_LIFT_BYTES);
    if (!changed && (!n || (g.lifts_sent && now - g.lifts_sent < WORLD_MS))) return;
    if (changed && !n && !g.lift_count) return;
    memcpy(g.lifts, f, n * COOP_LIFT_BYTES);
    g.lift_count = n;
    g.lifts_sent = now;
    g.sequence++;
    for (unsigned s = 1; s <= STATIONS; s++)
        if (g.seen[s] && s != g.room.self)
            domain_send(s, DOMAIN_WORLD, TYPE_LIFTS, g.sequence, f, n * COOP_LIFT_BYTES);
}

// The mustache and beard: every game tells every other its player's when they change and every WORLD_MS, so a member that
// comes later and one that missed a message have them within a second (coop_facial.c).
static void facial_share(uint64_t now) {
    uint8_t f[COOP_FACIAL_BYTES];
    if (!coop_facial_own(f)) return;
    if (!memcmp(f, g.facial, sizeof f) && g.facial_sent && now - g.facial_sent < WORLD_MS) return;
    memcpy(g.facial, f, sizeof f);
    g.facial_sent = now;
    g.sequence++;
    for (unsigned s = 1; s <= STATIONS; s++)
        if (g.seen[s] && s != g.room.self) domain_send(s, DOMAIN_LOOKS, TYPE_FACIAL, g.sequence, f, sizeof f);
}

// The levels (coop_players.c, "levels"), the same way.
static void levels_share(uint64_t now) {
    uint8_t f[COOP_LEVEL_BYTES];
    if (!coop_players_levels(f)) return;
    if (!memcmp(f, g.levels, sizeof f) && g.levels_sent && now - g.levels_sent < WORLD_MS) return;
    memcpy(g.levels, f, sizeof f);
    g.levels_sent = now;
    g.sequence++;
    for (unsigned s = 1; s <= STATIONS; s++)
        if (g.seen[s] && s != g.room.self) domain_send(s, DOMAIN_LOOKS, TYPE_LEVELS, g.sequence, f, sizeof f);
}

// A joined game's bosses that wait for the owner's: told to the owner when they change and every WORLD_MS.
static void bosses_share(uint64_t now) {
    if (g.room.self == HOST || !g.seen[HOST]) return;
    uint8_t f[COOP_BOSS_REQUESTS * COOP_BOSS_BYTES];
    unsigned n = coop_bosses_requests(f);
    int changed = n != g.boss_bytes || memcmp(f, g.bosses, n);
    if (!changed && (!n || (g.bosses_sent && now - g.bosses_sent < WORLD_MS))) return;
    memcpy(g.bosses, f, n);
    g.boss_bytes = n;
    g.bosses_sent = now;
    domain_send(HOST, DOMAIN_WORLD, TYPE_BOSSES, ++g.sequence, f, n);
}

// The owner's enemies that are fighting: told to each other game when they change and every WORLD_MS, also while there
// are none, so a list that was lost cannot leave a fight standing.
static void fights_share(uint64_t now) {
    if (g.room.self != HOST) return;
    uint64_t ids[COOP_ENEMIES_FIGHTING];
    unsigned n = coop_enemies_fighting(ids, COOP_ENEMIES_FIGHTING);
    int changed = n != g.fight_count || memcmp(ids, g.fights, n * sizeof *ids);
    if (!changed && g.fights_sent && now - g.fights_sent < WORLD_MS) return;
    memcpy(g.fights, ids, n * sizeof *ids);
    g.fight_count = n;
    g.fights_sent = now;
    g.sequence++;
    for (unsigned s = 1; s <= STATIONS; s++)
        if (g.seen[s] && s != g.room.self)
            domain_send(s, DOMAIN_WORLD, TYPE_FIGHTS, g.sequence, ids, n * sizeof *ids);
}

// One message from a member. 0: not yet, the game has not been shown its station or has not started the topic.
static int take(Cpu *c, const Message *m) {
    unsigned s = m->station;
    if (g.room.arrival[s] != m->arrival) return 1;      // from a member that is gone
    if (g.seen[s] != m->arrival) return 0;
    if (m->kind == COOP_WIRE_CARRIER) {
        coop_provider_receive(c, g.provider, s, m->bytes, m->size);
        return 1;
    }
    uint32_t sequence = sequence_of(m);
    if (m->bytes[0] == DOMAIN_LOOKS) {
        if (m->bytes[1] == TYPE_FACIAL && (!g.facial_had[s] || (int32_t)(sequence - g.facial_had[s]) > 0) &&
            coop_facial_given(s, m->bytes + HEADER, m->size - HEADER))
            g.facial_had[s] = sequence;
        if (m->bytes[1] == TYPE_LEVELS && (!g.levels_had[s] || (int32_t)(sequence - g.levels_had[s]) > 0) &&
            coop_players_levels_given(s, m->bytes + HEADER, m->size - HEADER))
            g.levels_had[s] = sequence;
        return 1;
    }
    if (m->bytes[0] == DOMAIN_WORLD) {
        const uint8_t *f = m->bytes + HEADER;
        if (m->bytes[1] == TYPE_LIFTS) {    // from every station
            if (!g.lifts_had[s] || (int32_t)(sequence - g.lifts_had[s]) > 0) {
                g.lifts_had[s] = sequence;
                coop_lift_given(s, f, (m->size - HEADER) / COOP_LIFT_BYTES);
            }
            return 1;
        }
        if (g.room.self == HOST && m->bytes[1] == TYPE_BOSSES) {
            if (!g.bosses_had[s] || (int32_t)(sequence - g.bosses_had[s]) > 0) {
                g.bosses_had[s] = sequence;
                coop_bosses_requested(s, f, (m->size - HEADER) / COOP_BOSS_BYTES);
            }
            return 1;
        }
        if (g.room.self == HOST) {      // the answers
            if (m->bytes[1] == TYPE_PLACE_HAVE && sequence == g.place_sequence[s]) g.place_open &= ~(1u << s);
            if (m->bytes[1] == TYPE_TRAVEL_HAVE && sequence == g.travel_sequence) g.travel_open &= ~(1u << s);
            return 1;
        }
        if (s != HOST) return 1;        // the rest only from the owner, which a pair's own key proves (link.md)
        if (m->bytes[1] == TYPE_FIGHTS) {
            if (!g.fights_had || (int32_t)(sequence - g.fights_had) > 0) {
                g.fights_had = sequence;
                coop_enemies_fights_given(f, (m->size - HEADER) / 8);
            }
            return 1;
        }
        if (m->bytes[1] == TYPE_PLACE && m->size >= HEADER + 20) {
            if (g.place_given && sequence == g.place_done) {
                domain_send(HOST, DOMAIN_WORLD, TYPE_PLACE_HAVE, sequence, NULL, 0);   // made; the answer was lost
            } else if (!g.place_given || (int32_t)(sequence - g.place_had) >= 0) {
                memcpy(&g.place.zone, f, 4), memcpy(g.place.p, f + 4, 12), memcpy(&g.place.facing, f + 16, 4);
                g.place_had = sequence;
                g.place_given = 1;
            }
            return 1;
        }
        if (m->bytes[1] == TYPE_TRAVEL && m->size >= HEADER + 4) {
            if (g.travel_given && sequence == g.travel_had && !g.travel_want) {
                domain_send(HOST, DOMAIN_WORLD, TYPE_TRAVEL_HAVE, sequence, NULL, 0);   // made; the answer was lost
            } else if (!g.travel_given || (int32_t)(sequence - g.travel_had) > 0) {
                g.travel_want = (uint32_t)f[0] | (uint32_t)f[1] << 8 | (uint32_t)f[2] << 16 | (uint32_t)f[3] << 24;
                g.travel_had = sequence;
                g.travel_given = 1;
                if (!g.travel_want || g.travel_want > UINT16_MAX) {     // no travel this game can make
                    g.travel_want = 0;
                    domain_send(HOST, DOMAIN_WORLD, TYPE_TRAVEL_HAVE, sequence, NULL, 0);
                }
            }
            return 1;
        }
        if (m->bytes[1] == TYPE_WORLD && m->size >= HEADER + 4 &&
            (!g.world_given || (int32_t)(sequence - g.world_had) > 0)) {
            CoopWorld world = {(uint16_t)(f[0] | f[1] << 8), (uint16_t)(f[2] | f[3] << 8)};
            // the count is the byte after the clock and weather (no place) or after the place: 5 or 21 bytes
            size_t fields = m->size - HEADER, counted = fields >= 20 ? 20 : 4;
            if (fields > counted) {
                if (g.downs_given && f[counted] != g.downs) g.down_due = 1;
                g.downs = f[counted], g.downs_given = 1;
            }
            if (world.minute < COOP_WORLD_DAY) {
                g.world = world;
                g.world_had = sequence;
                g.world_given = 1;
                g.world_tried = 0;
            }
            if (m->size >= HEADER + 20) {
                CoopPlace at = {0};
                memcpy(&at.zone, f + 4, 4), memcpy(at.p, f + 8, 12);
                at.facing = NAN;
                if (at.zone && isfinite(at.p[0]) && isfinite(at.p[1]) && isfinite(at.p[2]))
                    g.leader = at, g.leader_given = 1;
            } else {
                g.leader_given = 0;     // the owner does not stand in the world now
            }
        }
        return 1;
    }
    if (m->bytes[1] == TYPE_TOPIC_HAVE) {
        if (sequence == g.value_sequence) g.value_open &= ~(1u << s);
    } else if (m->bytes[1] == TYPE_TOPIC && m->size >= HEADER + 3) {
        if ((int32_t)(sequence - g.value_had[s]) > 0) {     // a repeated one is only answered again
            CoopTopicValue value = {m->bytes[HEADER] & 1, m->bytes[HEADER + 1] & 1, m->bytes[HEADER + 2] & 1};
            if (!coop_topic_receive(c, &value)) return 0;
            g.value_had[s] = sequence;
        }
        state_send(s, TYPE_TOPIC_HAVE, sequence, NULL, 0);
    }
    return 1;
}
static void receive(Cpu *c) {
    plat_mutex_lock(&lock);
    int same = told.on && told.number == g.room.number;
    Message *list = same ? inbox : NULL, *kept = NULL, **kept_end = &kept;
    unsigned lost = dropped, count[STATIONS + 1] = {0};
    dropped = 0;
    if (same) {
        inbox = NULL;
        inbox_end = &inbox;
        memset(waiting, 0, sizeof waiting);
    }
    plat_mutex_unlock(&lock);
    if (lost) rt_log("coop: %u messages came faster than the game took them", lost);
    while (list) {
        Message *m = list;
        list = m->next;
        m->next = NULL;
        if (g.state == RUNNING && !take(c, m)) {
            *kept_end = m;
            kept_end = &m->next;
            count[m->station]++;
        } else {
            free(m);
        }
    }
    if (!kept) return;
    plat_mutex_lock(&lock);
    if (told.on && told.number == g.room.number) {      // back, before what came meanwhile
        *kept_end = inbox;
        if (!inbox) inbox_end = kept_end;
        inbox = kept;
        for (unsigned s = 1; s <= STATIONS; s++) waiting[s] += count[s];
        kept = NULL;
    }
    plat_mutex_unlock(&lock);
    list_free(kept);
}

static void run(Cpu *c, uint64_t now) {
    coop_provider_pump(c, g.provider);
    if (!coop_topic_pump(c, g.controller)) {
        end("its messages did not start");
        coop_addon_give_up("the play session did not start");
        return;
    }
    if (!coop_start_attached() || coop_provider_closing(g.provider)) {
        end("the game closed it");
        coop_addon_give_up("the game closed the play session");
        return;
    }
    uint8_t flags = STATUS_WORLD | (coop_players_rides() ? STATUS_RIDES : 0) |
                    (uint8_t)((coop_players_companions_ride() & 0xeu) << STATUS_COMPANIONS);
    if ((g.flags & STATUS_SESSION) || (coop_provider_ready(g.provider) && coop_start_listening(g.room.self == HOST)))
        flags |= STATUS_SESSION;
    status_tell(flags, now);
    uint64_t actor = world_up(now) ? player_actor() : 0;
    unsigned known = 0, rides = 0;
    for (unsigned s = 1; s <= STATIONS; s++)
        if (g.room.arrival[s] && (g.room.status[s] & STATUS_WORLD)) {
            known |= 1u << s, rides |= (g.room.status[s] & STATUS_RIDES) ? 1u << s : 0;
            coop_players_companion_reports(s, (g.room.status[s] >> STATUS_COMPANIONS) & 0xeu);
        }
    coop_players_reports(known, rides);
    stations(c, actor, now);
    receive(c);
    topic_send(c, now);
    unsigned shown = 1, players = coop_start_players();
    for (unsigned s = 1; s <= STATIONS; s++) shown += g.seen[s] != 0;
    int up = shown > 1 && coop_start_ready(c) && coop_start_clock() && coop_topic_ready();
    if ((up && !g.up) || players != g.players) {
        g.up |= up;
        g.players = players;
        rt_log("coop: the game's play session: %s, %u of %u players in the game's list", g.up ? "up" : "starting",
               players, shown);
    }
    if (g.up) coop_players_update(c, actor), coop_facial_update(), coop_enemies_update(c, actor);
    world_share(c, actor, now);
    if (!g.up && now - g.since > START_MS) {
        end("it was not up in time");
        coop_addon_give_up("the play session did not start");
    }
}

// The order of an end: the players leave the world first, while the session still holds their objects, and the party is
// as it was; then the session messages, while the game's subscriber is still there to finish what it has queued; then
// the provider and the game's own close; then, once the game has let go, our objects. That can take until the title, so
// everything the hooks need for this session stays until then.
static void finish(Cpu *c, uint64_t now) {
    // end() reads the clock after the update did: `since` can be a millisecond ahead of `now`
    int late = now > g.since && now - g.since > END_MS;
    if (!g.players_gone) {
        uint64_t actor = world_up(now) ? player_actor() : 0;
        if (!coop_players_end(c, actor, coop_start_attached(), late) || !coop_enemies_end(c, coop_start_attached()))
            return;
        g.players_gone = 1;
        g.since = now;          // the session has its own time to end
        late = 0;
    }
    if (!g.topic_quiet && (coop_topic_close(c) || late)) {
        g.topic_quiet = 1;
        coop_provider_close(g.provider);
        coop_start_end(c);
    }
    if (!g.topic_quiet) return;
    coop_provider_pump(c, g.provider);
    if (!coop_start_ended(c) || !coop_topic_close(c) || !coop_provider_free(c, g.provider)) {
        if (late && !g.late)
            rt_log("coop: the game still holds the ended play session: a new one waits until it is gone");
        g.late = late;
        return;
    }
    g.provider = NULL;
    coop_topic_free(c);
    g.state = NO_SESSION;
    session_answers_hold(0);
    g.stood_as = 0;
    rt_log("coop: the play session has ended after %llu ms", (unsigned long long)(now - g.since));
}

void rt_coop_controller_update(Cpu *c, uint64_t controller) {
    if (!atomic_load_explicit(&awake, memory_order_acquire)) return;
    if (g.state != NO_SESSION && (controller != g.controller || g.thread != plat_thread_id())) return;
    uint64_t now = plat_now_ms();
    plat_mutex_lock(&lock);
    Room room = told;
    if (!room.on && g.state == NO_SESSION) atomic_store(&awake, 0);
    plat_mutex_unlock(&lock);
    if (g.state == RUNNING && (!room.on || room.number != g.room.number)) end("the room ended");
    if (g.state == ENDING) {
        finish(c, now);
        if (g.state == ENDING && g.late && room.on && room.number != g.refused) {
            g.refused = room.number;
            coop_addon_give_up("the game still holds the last play session");
        }
        return;
    }
    if (room.number != g.room.number) g.flags = 0, g.status_sent = 0, g.stood_as = 0;
    g.room = room;
    if (!room.on) return;
    if (g.state == RUNNING) {
        run(c, now);
        return;
    }
    int world = world_up(now), wanted = 0;
    status_tell(world ? STATUS_WORLD : 0, now);
    // The host starts when there is somebody to play with; the others when the host's session is there to be joined.
    for (unsigned s = 1; s <= STATIONS; s++) {
        if (!room.arrival[s]) continue;
        if (room.self == HOST ? room.status[s] & STATUS_WORLD : s == HOST && (room.status[s] & STATUS_SESSION)) wanted = 1;
    }
    if (world && wanted && !coop_start_blocked(controller)) begin(c, controller, now);
}
