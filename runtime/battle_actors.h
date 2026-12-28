// The game's loaded characters (party members, their Skells, enemies) and who each one targets, read from game memory
// (battle_actors.c). XCX DE 2.0.0 only: everything returns 0 on another version. Plain reads, any thread.
#pragma once
#include <stdint.h>

// The sides, as the game's actor registry marks its groups.
enum { ACTOR_PARTY = 0x04, ACTOR_SKELL = 0x10, ACTOR_ENEMY = 0x20 };
typedef struct {
    uint64_t act;      // the actor object
    uint32_t handle;   // the game's name for it; targets are handles too
    uint32_t side;     // ACTOR_*
    uint32_t target;   // the handle of its current target, 0 none
    int fighting;      // in a fight
    float pos[3];      // its feet
} BattleActor;

int battle_actors_available(void);               // this game build has the addresses
uint64_t battle_actor_leader(void);              // who the player drives: the leader on foot, or the Skell they pilot
int battle_actor_fights(uint64_t act);           // 0 also when it cannot be read
// Each of these is 0, and out untouched, when it cannot be read.
int battle_actor_fighting(uint64_t act, uint32_t *out);   // 1 in a fight, else 0
int battle_actor_target(uint64_t act, uint64_t *out);     // the actor it targets, 0 none
int battle_actor_aim(uint64_t act, uint32_t *out);   // the part of its target it goes for, from 1; 0 the body or none
int battle_actor_dist(uint64_t a, uint64_t b, float *out);   // between their feet, heights left out, m
int battle_actor_yaw(uint64_t a, uint64_t b, float *out);    // the way from a to b, degrees: 0 is +z, 90 is +x
int battle_actor_row(uint64_t act, uint32_t *out);   // an enemy's CHR_EnList row (a party member's DEF_PcList row)
// The family the game counts an enemy's defeat under, as enemy.defeated names it (mod_events.h): 0 none, or no enemy.
int battle_actor_family(uint64_t act, uint32_t *out);
// How far an art of the character's palette is charged: 0 recharging, 1 ready, 2 and 3 its further cooldowns. 0 and out
// untouched also when the art is not on the palette.
int battle_actor_art(uint64_t act, uint32_t art, uint32_t *out);
int battle_actor_cursor(uint64_t act, uint32_t *art);   // the art the palette's cursor is on, 0 the ring or an empty slot
// Its HP and their maximum (0 HP: down), and its TP (a Skell's: GP), as the screen shows them.
int battle_actor_hp(uint64_t act, uint32_t *hp, uint32_t *max);
int battle_actor_tp(uint64_t act, uint32_t *out);
// What is on it now: buffs, debuffs, the aura and arts effects. The count, -1 when they cannot be read.
enum { BATTLE_BUFFS = 63 };
typedef struct {
    uint32_t row;     // BTL_BuffList
    uint32_t level;
    float left;       // seconds; INFINITY without a time limit
    float value;      // of its first effect: the hits a Decoy still takes
} BattleBuff;
int battle_actor_buffs(uint64_t act, BattleBuff out[BATTLE_BUFFS]);
// The leader's Overdrive: the hits counted (100 at most, shown as MAX) and the seconds left; both 0 without one.
int battle_overdrive(uint32_t *hits, float *left);
int battle_morale(uint32_t *level, float *left);   // the squad's morale, 0 to 3, and the seconds left of it (0 at level 0)
int battle_soul_cue(uint64_t act, uint32_t *out);  // the cue (BTL_SoulTrigger row) of its soul voice that is out now, 0 none
// The button challenge on the screen: the closing ring with B in it. While one is up the game skips X and Y. The ring's
// time runs from 30 to 0, and a press of B is judged by it: perfect from 12 to 6.9, good before that from 15 on and after
// it to the end, missed above 15 and without a press (main+0x5c64c0).
// The kinds, as far as the code tells: 5 a Soul Challenge, 4 helping a downed member, 3 holding a caught enemy, 2 breaking
// out of a catch, 1 not identified.
enum { CHALLENGE_SOUL = 5 };
enum { CHALLENGE_MISS = 0, CHALLENGE_GOOD = 1, CHALLENGE_PERFECT = 2 };
typedef struct {
    int up;        // the game skips X and Y: from the ring's first frame to a moment after the result
    int kind;      // CHALLENGE_SOUL or 1 to 4; 0: no ring to read (always while up is 0)
    int closing;   // the time runs (not while the ring comes in) and no result yet
    int result;    // CHALLENGE_*, -1 none yet
    float left;    // the ring's time; it stays where it was judged, less that frame's share
    float step;    // what a 30th of a second takes off it, 1 to 1.7 by morale; a frame at 60 fps takes half
} BattleChallenge;
int battle_challenge(BattleChallenge *out);   // 0, and out untouched, when it cannot be read whether one is up
// A party member with a Skell is two actors, and the game leaves the one they are not in with its target and, in a fight,
// its fight flag: the pilot inside the Skell, or the Skell they got out of. out: for each such member the handle in use
// and the one that is not. The count.
enum { BATTLE_PARTY = 4 };
typedef struct { uint32_t used, idle; int seated; } BattlePilot;   // seated: in the Skell, so idle is the pilot
int battle_actor_pilots(BattlePilot out[BATTLE_PARTY]);
int battle_actor_read(uint32_t handle, uint32_t side, BattleActor *out);   // one actor as it is now, 0 when it is gone
void battle_actor_body(const BattleActor *a, float out[3]);   // its chest, whatever its size
// The body part of the enemy t that a goes for (the reticle's): its number, from 1, and where it is in the world; 0 and
// out untouched when it goes for none or the part cannot be read.
int battle_actor_part(const BattleActor *a, const BattleActor *t, float out[3]);
// Every actor of the three sides (fighting: only those in a fight), at most max. Reads every loaded actor.
int battle_actors(BattleActor *out, int max, int fighting);
// Reads the n actors of an earlier list again into out (room for n), without the ones that are gone or not fighting now;
// the count. The list stays as it is, so an actor left out once is asked again next time.
int battle_actors_refresh(const BattleActor *list, int n, BattleActor *out);
