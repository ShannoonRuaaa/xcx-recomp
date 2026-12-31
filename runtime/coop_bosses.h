// Bosses in a co-op room: a joined game's quest follows the room owner's boss (runtime/coop_bosses.c,
// docs/sim-online/enemies.md "Bosses").
#ifndef COOP_BOSSES_H
#define COOP_BOSSES_H

#include <stdint.h>
#include <string.h>

#include "cpu.h"

enum {
    COOP_BOSS_REQUESTS = 8,     // a joined game's bosses that wait for the owner's at once, one per spawner
    COOP_BOSS_BYTES = 22,       // per request on the wire
    COOP_BOSS_BOUND = 16,       // copies a joined game's spawners hold at once
    COOP_BOSS_FOLLOWED = 8,     // spawners the owner asked for the other games at once
    // how far from the spawner's point the owner's copy of its enemy may stand (the mod's played value: a boss the
    // owner's player already fights moves from its point)
    COOP_BOSS_REACH = 150,
    // updates of the session after which a spawner that no longer waits gives up its request: a held spawner's update
    // comes every frame while its timer is out (main+0x382a7c..0x382aa8), so one not seen for this long is gone (its
    // bank unloaded) or waits no more
    COOP_BOSS_STALE = 120,
    // memory safety of the owner's search through the placement manager's two containers, and of the walk through a
    // spawner's list: a count or a list read from memory that is not one must not run away
    COOP_BOSS_WALK = 4096,
};

// A joined game's request: the owner's spawner of that bank and row is asked for the enemy it waits for. serial is
// never 0 and changes for a new request. story is that game's story number when a script asked for the boss, 0 when none
// did (a quest's condition enabled the spawner).
typedef struct {
    uint16_t serial, bank, row, data;
    float place[3];
    uint16_t story;
} CoopBossRequest;

static inline void coop_boss_encode(const CoopBossRequest *r, uint8_t out[COOP_BOSS_BYTES]) {
    out[0] = (uint8_t)r->serial, out[1] = (uint8_t)(r->serial >> 8), out[2] = (uint8_t)r->bank;
    out[3] = (uint8_t)(r->bank >> 8), out[4] = (uint8_t)r->row, out[5] = (uint8_t)(r->row >> 8);
    out[6] = (uint8_t)r->data, out[7] = (uint8_t)(r->data >> 8);
    memcpy(out + 8, r->place, 12);
    out[20] = (uint8_t)r->story, out[21] = (uint8_t)(r->story >> 8);
}
// 1 for a request a game can act on: a serial, an enemy and a finite place.
static inline int coop_boss_decode(const uint8_t in[COOP_BOSS_BYTES], CoopBossRequest *r) {
    r->serial = (uint16_t)(in[0] | in[1] << 8), r->bank = (uint16_t)(in[2] | in[3] << 8);
    r->row = (uint16_t)(in[4] | in[5] << 8), r->data = (uint16_t)(in[6] | in[7] << 8);
    memcpy(r->place, in + 8, 12);
    r->story = (uint16_t)(in[20] | in[21] << 8);
    if (!r->serial || !r->data) return 0;
    for (unsigned i = 0; i < 3; i++)
        if (!(r->place[i] == r->place[i]) || r->place[i] > 1.0e7f || r->place[i] < -1.0e7f) return 0;
    return 1;
}

// Which of a joined game's spawners wait for the owner's boss instead of spawning nothing (the mod's rule, V286): one
// a script asked for (its flag bit 0, which the script's RequestEnpop serves and its CheckExtinctEnpop reads), or one
// that places an enemy of the large classes with no level of its own (a quest's conditional boss, whose spawner a
// quest enables by its condition rather than by a request).
static inline int coop_boss_spawner(int requested, int large, int no_level) { return requested || (large && no_level); }

// What the owner does with a request, from its own spawner of that bank and row (the mod's rule, V274 to V280).
enum { COOP_BOSS_NONE, COOP_BOSS_OWN, COOP_BOSS_THERE, COOP_BOSS_BUSY, COOP_BOSS_ASK };
static inline int coop_boss_verdict(int found, int own_condition, uint32_t live, uint32_t queued, unsigned state,
                                    int requested) {
    if (!found) return COOP_BOSS_NONE;                          // not in the owner's loaded area
    if (live || (requested && queued)) return COOP_BOSS_THERE;  // alive, or asked for and waiting
    if (own_condition) return COOP_BOSS_OWN;                    // the owner's own game places it at its own time
    if ((state & 0xfe) == 4) return COOP_BOSS_BUSY;             // being removed: the request does nothing then
    return COOP_BOSS_ASK;
}
// The owner's story is past a boss a joined game's script waits for: the owner's script asks for it no more, while the
// spawner's condition still passes, so "at its own time" would be never. Both games must have a script's boss there (the
// joined game's story number is sent for one only; the owner's spawner is asked for by its bit 0, or its boss is beaten,
// bit 5), and the owner's story number must be the higher one: with the same or a lower one its own script may still be
// about to ask, and a boss placed and beaten before that would be missing from the owner's quest. (Bit 0 is set from the
// spawner's row when its bank loads, so it says that a script may ask, not that one did.)
static inline int coop_boss_past(unsigned story, unsigned owner_story, int scripted) {
    return story && owner_story > story && scripted;
}
// A request answered "at its own time" for this many looks in a row, about one a second, whose boss the owner's story is
// past, is served like one whose condition does not pass.
enum { COOP_BOSS_PATIENCE = 10 };
static inline int coop_boss_impatient(int verdict, int past, unsigned looks, unsigned state) {
    return verdict == COOP_BOSS_OWN && past && looks >= COOP_BOSS_PATIENCE && (state & 0xfe) != 4;
}
// The owner's answer "passes" for a spawner it asked for stands while that spawner is not extinct and still asked for
// or has its enemy alive.
static inline int coop_boss_stands(int requested, uint32_t live, int extinct) {
    return !extinct && (requested || live);
}

// Called by coop_enemies.c.
void coop_bosses_begin(uint64_t thread, unsigned self, unsigned owner);
void coop_bosses_end(void);
void coop_bosses_update(Cpu *c);
// A joined game: a placement's spawning update (main+0x383e40) is about to run; 1 when it runs.
int coop_bosses_placement(Cpu *c, uint64_t spawner);
// 1 when coop_bosses_placement chose the owner's copy for that spawner's update (the update would take it).
int coop_bosses_taking(void);
// That update is one rt_coop_enemy_spawners runs at the enemy limit: coop_bosses_spawn says so once it took the copy.
void coop_bosses_at_limit(void);
// A joined game: the spawn (main+0x384c60, from that update) of a spawner let run; 1 when answered (x0 set).
int coop_bosses_spawn(Cpu *c);
// A joined game's requests for the owner (COOP_BOSS_REQUESTS records), 0 bytes when there are none.
unsigned coop_bosses_requests(uint8_t out[COOP_BOSS_REQUESTS * COOP_BOSS_BYTES]);
// The owner: the requests of the game at station s.
void coop_bosses_requested(unsigned s, const uint8_t *f, unsigned count);
// The owner: the game at station s left the room; what it asked for is forgotten.
void coop_bosses_left(unsigned s);

// A joined game: a copy of the owner's enemies is about to be retired (coop_enemies.c, the session's end).
void coop_bosses_leaving(Cpu *c, uint64_t actor);
// 1 when a spawner of this game holds the copy of that handle.
int coop_bosses_bound(uint32_t handle);

// Hook: a spawner's condition method main+0x383cd0 (1: answered, the function does not run).
int rt_coop_boss_condition(Cpu *c);

#endif
