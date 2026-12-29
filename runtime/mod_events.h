// Mod events and actions (runtime/mod_events.c): the spine that mod logic runs on (rules in mod.json and scripts build
// on it). Named events fire from hooks the runtime already has; whatever listens may only queue actions, which are
// checked when they are asked for and done at one safe point on the game thread, at most a few each frame.
//
// The rule both halves keep: the game never waits for a mod. A listener runs on the thread that fired the event and
// must return at once (count, compare, queue); an action is never done in the middle of the game's own code, never
// while a save loads, and only ever makes a state the game itself could reach, so a save still loads with the mod gone.
#pragma once
#include "cpu.h"
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// ---- Events
// a[] is the event's data; the names are what rules and scripts will call them.
typedef enum {
    MOD_EV_ENEMY_DEFEATED = 1,   // "enemy.defeated": a[0] = the enemy's CHR_EnList row (row), a[1] = its family (the
                                 // play statistic id 512-1023 the game counts it under; 0: none) (family), a[2] = its
                                 // kind: the family, or 0x10000 + the row without one (kind), a[3] = 1, or 0 for a
                                 // defeat the game doesn't count for this player in a session (own). The game thread, at the
                                 // game's own defeat report (recomp/field.py; the family from game_watch.c), every defeat the squad tasks hear of.
    MOD_EV_SAVE_LOADED,          // "save.loaded": a[0] = mod_state_save_loads() for it. The present thread, once the world is
                                 // up with that save's mod state (a New Game counts as a load).
    MOD_EV_ZONE_ENTERED,         // "zone.entered": a[0] = the zone, a[1] = the zone before (0: none, as after a load).
                                 // The present thread; only while something listens for it.
    // These four are noticed by the game watch (game_watch.c) while a mod listens for one of them; the present
    // thread.
    MOD_EV_FAST_TRAVELED,        // "fast.traveled": the game's fast travel count rose
    MOD_EV_PARTY_WIPED,          // "party.wiped": the whole party fell
    MOD_EV_ZONE_MOVED,           // "zone.moved": a door, a story or mission warp or a map jump landed in another zone:
                                 // a[0] = the zone, a[1] = the zone it started in
    MOD_EV_CITY_ENTERED,         // "city.entered": the party came into New LA from the field (on foot, by Skell, flying):
                                 // a[0] = the district, a[1] = the zone before
    MOD_EV_CHEST_DROPPED,        // "chest.dropped": a defeated enemy leaves a chest: a[0] = the enemy's CHR_EnList row (row),
                                 // a[1] = its rank, 1 gold, 2 silver, 3 bronze (rank). The game thread, as the game rolls the
                                 // chest (recomp/field.py), after that enemy's defeat; an enemy can leave several, one event each
    MOD_EV_KINDS
} ModEventKind;

enum { MOD_EV_ARGS = 4, MOD_EV_LISTENERS = 8 };

typedef struct {
    uint32_t kind;                // ModEventKind
    uint32_t seq;                 // counts every event of any kind, from 1
    uint32_t a[MOD_EV_ARGS];
} ModEvent;

typedef void (*ModEventFn)(const ModEvent *e, void *user);

const char *mod_event_name(uint32_t kind);   // "enemy.defeated"; NULL for an unknown kind
int mod_event_kind(const char *name);        // the kind of a name; 0 for an unknown one
// The name of an event's field i, at a[i] ("row", "family", "kind", "own"; "zone", "from"; "row", "rank"); NULL past its last field.
const char *mod_event_field(uint32_t kind, int i);
// Adds a listener for one kind; call it at start-up, before the world loads (a later one works but may miss events).
// 1 when added; 0 for an unknown kind or with MOD_EV_LISTENERS already there.
int mod_events_listen(uint32_t kind, ModEventFn fn, void *user);
// Fires an event to its listeners, on the calling thread. Unused args are 0.
void mod_event_fire(uint32_t kind, const uint32_t *a, int n);
uint32_t mod_events_fired(uint32_t kind);   // how many of a kind fired since the start (0: all kinds); for the tests
int mod_events_test_log(void);   // 1 with any XCX_MOD_EVENTS_TEST (log, toast, item)
int mod_events_listened(uint32_t kind);   // 1 when a listener for this kind was added (any thread, one load)

// The present thread, every present (runtime/boot.c, after mod_state_update): fires save.loaded and zone.entered.
void mod_events_update(void);
// Whether the save being played has had its save.loaded, with the event's loads in it. From any thread.
int mod_events_loaded(uint32_t *loads);

// ---- Actions
// Each asks for one change and returns 1 when it is queued, 0 when it is refused (logged, a line per reason and owner):
// a bad value, an owner or a flag that is not there, or a full queue. A queued action is done at the next safe point of
// the same save; a save load drops whatever still waits.
typedef enum { MOD_ACT_FLAG = 1, MOD_ACT_ITEM, MOD_ACT_TOAST } ModActionKind;
enum { MOD_ACT_QUEUE = 32, MOD_ACT_PER_FRAME = 8, MOD_ACT_ADDS_PER_FRAME = 8, MOD_ACT_TEXT = 96 };

// A flag the owner's mod.json declares ("flags"), by its name there; value within the flag's bits.
int mod_action_flag(const char *owner, const char *name, uint32_t value);
// count of an item through the game's own add (the call a script's addItem makes): type 1-63 but 27 (collectibles,
// which the mod state keeps for mods' rows), id 1-8191, count 1-99.
int mod_action_item(const char *owner, uint32_t type, uint32_t id, uint32_t count);
// A line of text on a card at the left of the field, in the look of our field notices (UTF-8, 1 to MOD_ACT_TEXT - 1
// bytes, no control characters). The caller gives it in the player's language.
int mod_action_toast(const char *owner, const char *text);

// The game's frame update, on the game thread (runtime/dev_warp.c rt_dev_warp_frame, the 2.0.0 game only): does up to
// MOD_ACT_PER_FRAME queued actions when it is safe (the world up, the save's mod state current), with at most
// MOD_ACT_ADDS_PER_FRAME calls of the game's add (about 27 us each on a desktop): a bigger give is done over the next
// frames, a part each frame, and what follows it waits.
void mod_actions_frame(Cpu *c);

typedef struct {
    uint32_t queued, done, refused, dropped, failed;   // dropped: a save load came first; failed: the game said no
} ModActionStats;
void mod_actions_stats(ModActionStats *out);

// The toast that is up for the overlay (runtime/ui/menu.cpp): its text into out and when it went up (host ms); 0 when
// none. Every present, mod_events_update puts the next one up once the field is free.
int mod_toast_now(char *out, int cap, uint64_t *at_ms);
enum { MOD_TOAST_MS = 4000 };
int mod_toast_pending(void);   // one is up or waits: the field's HUD state is followed for it (game_field.c)

#ifdef __cplusplus
}
#endif
