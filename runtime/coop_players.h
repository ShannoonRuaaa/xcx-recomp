// The players of a co-op session in each other's world (docs/sim-online/players.md).
//
// The game replicates a player with a network object: its owner's character feeds the object, the session carries it,
// and the receiving game builds a character from it into one of its four party entries. An online mission sets that up
// for its party. Here the world is the player's own, with story members in the party, so this file does that setup:
//   - this game's player gets its object, tied to the character that stands in party entry 0;
//   - each other player gets a party entry of this game. A story member that stands there leaves for the session and
//     comes back after it. The game's own code builds the character, moves it and removes it;
//   - on a game that is not the owner's, each companion whose object the owner sends gets the same treatment, in the
//     entry it has in the owner's party when that entry is free here.
//
// The thread that updates the online controller makes every call, and the hook runs on it too.
#ifndef COOP_PLAYERS_H
#define COOP_PLAYERS_H

#include "coop_guest.h"

int coop_players_register(void);        // once; 0 without memory
// A session starts, with this game at `station`; the owner's station is `owner`.
void coop_players_begin(uint64_t controller, unsigned station, unsigned owner);

// Once per update of a session that is up. `actor` is this game's player while it stands in the open world, else 0,
// and then nothing is built or moved.
void coop_players_update(Cpu *c, uint64_t actor);
void coop_players_join(unsigned station);       // the game was shown this station: its player gets an entry
// The player at `station` goes, with the companions that came from that station: 1 once their entries are as they were
// before; 0 to ask again at the next update. `attached`: the session that holds their objects is still there. `late`:
// do not wait any longer; the story members are put back into the party's records, and the game shows them when it
// next builds its party.
int coop_players_leave(Cpu *c, unsigned station, uint64_t actor, int attached, int late);
// All of them and this game's own object: 1 once done.
int coop_players_end(Cpu *c, uint64_t actor, int attached, int late);

// The levels this game's characters have now: its player's, then those of the companions in party entries 1 to 3, which only
// the owner's game shows to the others (0: none). 0 while the save cannot be read.
enum { COOP_LEVEL_BYTES = 4 };
int coop_players_levels(uint8_t out[COOP_LEVEL_BYTES]);
// What station's game told of its own. 1 when it was taken; the characters here get them in the update.
int coop_players_levels_given(unsigned station, const uint8_t *fields, size_t size);
unsigned coop_players_shown(void);   // the stations whose player stands in this world, bit s for station s
// The station whose player's character stands in party entry `entry` here; 0 for a companion or nobody, and with *leaving
// set while the game takes the character out, for good or to build it with other looks: its models are freed then.
unsigned coop_players_station_in(unsigned entry, int *leaving);
int coop_players_rides(void);           // this game's player rides its Skell
unsigned coop_players_companions_ride(void);    // on the owner's game: bit e, the companion in party entry e rides
void coop_players_companion_reports(unsigned station, unsigned entries);   // what station's game reported of those
// What the other games report: bit s, station s's player is in the world (known) and rides (rides).
void coop_players_reports(unsigned known, unsigned rides);

// After the game read an update of another game's player or companion object (recomp/coop_hooks.py): 1 to leave out
// the game's own step after the read, which the next read then does.
int rt_coop_player_read(Cpu *c);
int rt_coop_skell_read(Cpu *c);         // after a Skell's object was read (main+0x438580): its party entry here
void rt_coop_skell_event(Cpu *c);       // after the game looked up an event record's actor (the call at main+0x4413fc)
void rt_coop_skell_ai_event(Cpu *c);    // an event into an actor's local queue (main+0x1fdbfc)
int rt_coop_skell_copy_target(Cpu *c);  // a set-target call (main+0x1ef3fc): 1 to leave it out
// 1: another game moves this character, a player or an owner's companion shown here. On the game's thread.
int coop_players_elsewhere(uint64_t actor);
// Before the game queues a record for the other games: 1 to leave it out.
int rt_coop_record_queue(Cpu *c);
int rt_coop_record_publish(Cpu *c);
// After the game looked up the station a record about the character in party entry w1 goes to: x0 is that character's game.
void rt_coop_record_station(Cpu *c);
// Before the game builds a party member again because its gear changed.
void rt_coop_player_dressed(Cpu *c);
// Before the game writes a save.
void rt_coop_save(Cpu *c);
// The game asks whether a party member is free (main+0x1f8254): 1 when it was answered, in x0.
int rt_coop_member_free(Cpu *c);
// The owner's Active Members screen handles a press (main+0x89d2bc): 1 when an entry another player holds was refused.
int rt_coop_member_pick(Cpu *c);
// The game's command that places a party member runs (main+0x123890): 1 when it is left out, as the member stands there.
int rt_coop_member_place(Cpu *c);

#endif
