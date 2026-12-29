// The game watch (game_watch.c): what happens to the party on the field, noticed from the game's own hooks and state and
// told as the mods' events (mod_events.h): fast.traveled, party.wiped, zone.moved, city.entered, and the family of each
// defeated enemy for enemy.defeated.
//
// It runs only while a mod listens for one of its events. Otherwise each present costs a few loads and the map jump
// hook returns at once.
#ifndef GAME_WATCH_H
#define GAME_WATCH_H
#include <stdint.h>
#include "cpu.h"
#ifdef __cplusplus
extern "C" {
#endif

int game_watch_running(void);   // a mod listens for one of its events

// The family the game counted the defeat being reported under (main+0x1d45f0 runs as the blow lands): the
// enemy's family play statistic id, 0 when it has none. *counted: 1 when the game counted this defeat at all, which it
// does not for one another player made or nobody struck. The count is found by the enemy whose death is being handled
// (rt_watch_dying) and taken once.
uint32_t game_watch_family_take(int *counted);

// Every present (runtime/boot.c): the fast travel count, the wipe flag, a map jump
// under way and the zone, while it runs.
void game_watch_update(void);

// The update's pieces on their own, for the tests:
void game_watch_stats(uint32_t fast_travels, uint32_t wiped);   // a rise of the one, the other turning on
void game_watch_jump(uint32_t from, uint64_t now_ms);           // a map jump starts from this zone
void game_watch_landed(uint32_t zone, const float *at, uint64_t now_ms);   // the zone and the leader since (NULL: none)
int game_watch_jumping(void);
void game_watch_zone(uint32_t zone);   // the zone this present: coming into New LA from the field

#ifdef __cplusplus
}
#endif
#endif
