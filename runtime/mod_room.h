// A mod that says "coop": "never" (docs/mod-catalog-cards.md) and a co-op room. While it runs no room is made or joined (online_kept_out,
// runtime/online_route.c); while a room is on, it doesn't start. Two places see to that:
// - mod_library.c refuses to turn it on, for every switch of the player's (modlib_set_enabled, MODLIB_WHY_COOP_ROOM), and lets an
//   update that brings the word wait for the next start;
// - romfs_mods.c leaves it out (ROMFS_MOD_ROOM) when it is on all the same, for a list or a mod changed on the disk or a mod that was still
//   being made ready when the room opened. Its script waits for that too (mod_game.c, mod_game_there). It comes in once the room is over.
//
// A room can open while a mod is being turned on. Each side first says what it is about to do and then looks at the other: the room counts as
// on (mod_room_on) before online_kept_out is asked, and the switch is in the lists before the room is looked at again. online_kept_out goes by
// what runs, not by the lists, so a mod that is listed and not in yet lets the room open: it is left out then, as above. Both may give way.
// A mod that was in before the room stays in: the room is the one to be refused.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// 1 from the moment this game sets out to make or join a room until it has left it, also while a lost one is made again
// (runtime/online_route.c). Any thread.
int mod_room_on(void);
// Whether the mod in that folder of the mods folder isn't for co-op (runtime/mod_catalog_running.c): its files are read. Also for one that is no
// mod's place yet, such as an update's. Any thread.
int mod_room_never(const char *folder);

// Whether the mod must not start now. Its files are read only while there is a room.
static inline int mod_room_keeps_out(const char *folder) { return mod_room_on() && mod_room_never(folder); }

#ifdef __cplusplus
}
#endif
