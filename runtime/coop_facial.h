// A co-op partner's mustache and beard (docs/character-creator-beards.md, "A co-op partner"; runtime/coop_facial.c).
//
// The styles of the facial hair head mod are kept on the PC of the player who picked them, and the game's own data of a
// player have no room for them. So in a co-op session each game tells the others what its player wears, and a game that
// has the same styles installed switches them on, on the model of that member's character and on no other.
#ifndef COOP_FACIAL_H
#define COOP_FACIAL_H

#include <stddef.h>
#include <stdint.h>

// On the wire: u8 Mustache style, u8 Beard style (0 none), two bytes of 0, then u64, little-endian: the styles hash of the
// sender's head mod (avatar_beard_installed). A reader takes the first COOP_FACIAL_BYTES of a longer message.
enum { COOP_FACIAL_BYTES = 12 };

// The session's side, on the co-op controller's thread. coop_facial_start: a session begins; coop_facial_stop: none.
void coop_facial_start(void);
void coop_facial_stop(void);
// What to tell the others of this game's player: COOP_FACIAL_BYTES, or 0 while there is nothing to tell (no head mod, and
// nothing was told in this session).
size_t coop_facial_own(uint8_t out[COOP_FACIAL_BYTES]);
// What the game at station told of its player. 1 when it was taken; anything that is no such message changes nothing.
int coop_facial_given(unsigned station, const uint8_t *fields, size_t size);
void coop_facial_left(unsigned station);
// Once per update of a session: which styles each party entry's model is to draw, and the models that draw others run
// their facial-hair loop again.
void coop_facial_update(void);

// The facial-hair hooks (avatar_beard.c), on the thread that builds the models; one load each outside a session.
// The facial-hair loop of the model controller ctl, a male avatar's, begins.
void coop_facial_loop(uint64_t ctl);
// The styles that model draws: 1 with style[0] the Mustache and style[1] the Beard when it is the model of a member's
// character and that member told styles this game has. can: 0 while the head mod is off, when it draws none; it is asked
// then too, each time the pieces are set, because this is also how the update knows what the model draws.
int coop_facial_worn(uint64_t ctl, int can, uint32_t style[2]);

#endif
