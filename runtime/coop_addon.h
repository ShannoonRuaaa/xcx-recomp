// The built-in co-op add-on (docs/sim-online/addon.md): it registers with the Online routing table as a native
// add-on, and makes or joins a co-op room when the player uses the Create Private Squad or Play in Private Squad card,
// or when the settings ask for a room at start. So far a room is its session and roster only: who is in it is in the
// log and on the details screen, and nothing of the game's world is shared or changed.
#ifndef COOP_ADDON_H
#define COOP_ADDON_H

// Once, after the mods loaded and before rt_boot (main.c): registers when the setting coop_addon is 1 and no other
// add-on did.
void coop_addon_init(void);
// Every controller read (ov_input.c npad_states): the session's poll. Returns at once unless a room is wanted or up.
void coop_addon_poll(void);
// After rt_boot returned (main.c): leaves the room, which ends it for everyone when this game created it.
void coop_addon_close(void);
// The same from the exit hook (main.c exit_hook), which is how a game run really ends: from any thread, also in a
// crash's exit or a signal handler. Returns when the others were told, or after half a second.
void coop_addon_exit(void);

#endif
