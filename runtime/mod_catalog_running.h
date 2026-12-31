// What the mods that run in this session mean for all of it (runtime/mod_catalog_running.c):
// - one in the catalog's Cheats category: achievement unlocks count as Casual (runtime/achievements.c), as with a cheat code on.
//   The catalog decides it for every mod, from the category its author declares (docs/mod-catalog-cards.md) or, for mods whose
//   files declare none, from a list of ours (mod_catalog_known.h), so no mod asks for it itself;
// - one that says "coop": "never", or that we know to (mod_catalog_known.h): this game makes and joins no co-op room
//   (online_kept_out, runtime/online_route.c).
//
// It counts what runs, not what is switched on for the next start:
// - a script mod while its script runs, started with the game or in play (one that stopped with an error included);
// - a game-file mod that was on when the game read its data tables, until the game ends (the tables stay), and one
//   switched on since when something of it works at once (its rules, a feature it turns on, files with no data table);
// - a mod with no script and no game files, all of it switched in play (mod_in_play.h): while it is on.
// A mod the loader left out (a capability this build lacks, another game version, past the limit of script mods...) is not
// running. A mod's own settings make no difference: on with everything at the game's values still counts.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// 1 while such a mod runs. Works without the catalog ever opened, from any thread, and is cheap to ask every frame (two counters
// compared): mods are looked at again only when the enabled mods or the running scripts changed. The first calls,
// from boot on (runtime/achievements.c), note what the game started with.
int cat_cheats_running(void);
// The same for one that is not for co-op.
int cat_coop_kept_out(void);
// The same or after a restart: a mod that is on now, whatever it waits for. For what restarts the game to play together.
int cat_coop_kept_out_next(void);

#ifdef __cplusplus
}
#endif
