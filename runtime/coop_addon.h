// The built-in co-op add-on (docs/sim-online/addon.md): it registers with the Online routing table as a native
// add-on, and makes or joins a co-op room when the player uses the Create Private Squad or Play in Private Squad card,
// or when the settings ask for a room at start. In a room the game runs its own play session
// with the other members (coop_game.h); nothing of the game's world is shared yet.
#ifndef COOP_ADDON_H
#define COOP_ADDON_H

#include <stddef.h>

// Once, after the mods loaded and before rt_boot (main.c): registers when the setting coop_addon is 1 and no other
// add-on did.
void coop_addon_init(void);
// 1 when the built-in add-on registered: what the F1 menu shows its setting under.
int coop_addon_registered(void);
// 1 from the moment a room is asked for until its end was told, also while it is made again. Any thread; takes no lock.
int coop_addon_in_room(void);
// Every controller read (ov_input.c npad_states): the session's poll. Returns at once unless a room is wanted or up.
void coop_addon_poll(void);
// After rt_boot returned (main.c): leaves the room, which ends it for everyone when this game created it.
void coop_addon_close(void);
// The same from the exit hook (main.c exit_hook), which is how a game run really ends: from any thread, also in a
// crash's exit or a signal handler. Returns when the others were told, or after half a second.
void coop_addon_exit(void);
// Back at the title (sim_online.c): leaves the room, since the world it was for is gone.
void coop_addon_title(void);

// What a player typed into the F1 menu's Port and Address rows (ui/coop_rows.cpp). 1 with the setting's text in out,
// "" for the setting unset; 0 for text that is neither. A port is 0 (any free one) to 65535; an address a.b.c.d or
// a.b.c.d:port, up to three of them with commas or spaces between.
int coop_addon_port_typed(const char *typed, char out[8]);
int coop_addon_address_typed(const char *typed, char *out, size_t cap);
// The port the next room this game creates would take with the settings as they are, 0 for any free one: what the
// Port row shows.
unsigned coop_addon_next_port(void);

// For the game adapter (coop_game.c), from its thread. `station` is a member's game station.
int coop_addon_send(unsigned station, unsigned kind, const void *bytes, size_t size);   // 1: handed to the transport
unsigned coop_addon_budget(unsigned station);       // coop_session_budget for that member
void coop_addon_give_up(const char *why);           // the play session cannot go on: leaves the room, and says so

#endif
