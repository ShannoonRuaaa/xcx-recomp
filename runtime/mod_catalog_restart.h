// The mod catalog's restart bar: which changes wait for the next start of the game, and Restart now, which
// starts the game again (rt_restart_game) at once, or after the next save when a save is loaded in the world, so
// nothing played since the last save is lost. The bar is ui/catalog_restart.cpp; this is its model, C for the tests.
//
// Threading: cat_restart_pending and the calls that change the state run on the menu's thread, as the other cat_*
// calls. The wait for a save runs on a thread of its own (cat_restart_after_save), so it goes on while the menu is
// closed and the player saves in the game.
#pragma once
#include <stdint.h>

#include "mod_catalog.h"

#ifdef __cplusplus
extern "C" {
#endif

// Whether something of a row waits for the next start (CatRow.waits, filled by mod_catalog_source.c): its switch, a
// setting read at start, or an update of a mod that is on. A switch that waits for an area change or the next load of a
// save does not count: those come without a restart (CAT_F_PENDING covers them). An Available row (not installed) never
// counts.
int cat_row_waits_for_start(const CatRow *r);

// How many rows wait for the next start; their row indexes into rows, in row order (at most cap; rows may be NULL).
int cat_restart_pending(int *rows, int cap);

enum {
    CAT_RESTART_IDLE = 0,       // nothing asked
    CAT_RESTART_WAIT_SAVE = 1,  // armed: restarts once the game has written a save, or is back at the title
    CAT_RESTART_STARTED = 2,    // under way: the window closes and the game starts again
    CAT_RESTART_FAILED = 3,     // the new start could not be made (the player starts the game themselves)
};
int cat_restart_state(void);

// Restart now: rt_restart_game. Returns CAT_RESTART_STARTED or CAT_RESTART_FAILED.
int cat_restart_now(void);
// The same into what the next start is asked for (mod_boot.h MOD_WISH_*). The wish is written as the restart begins and
// not before, so a wait that is canceled, or a game closed meanwhile, leaves the next start as it is.
int cat_restart_now_into(int into);
int cat_restart_after_save_into(int into);
int cat_restart_into(void);   // what the last one asked for goes into; 0 the usual start
// Restart after the next save: arms the wait (or restarts at once when no save is loaded: at the title). Returns the
// state after the call.
int cat_restart_after_save(void);
// Undo cat_restart_after_save while it waits: back to idle. Nothing to undo once it started.
void cat_restart_cancel(void);

// One look of the wait, for the thread and the tests: given the saves committed so far, whether a save is still being
// written and whether the game is in the world, 1 when the restart should start now. armed_commits is the count when
// the wait was armed.
int cat_restart_due(int32_t armed_commits, int32_t commits, int save_busy, int in_world);

// The seams the model calls (the real ones by default; tests set their own with cat_restart_set_seams).
typedef struct {
    int (*restart_game)(void);       // rt_restart_game (main.c): 1 started, 0 failed
    int32_t (*save_commits)(void);   // fs_save_commits (fs_host.c)
    int (*save_busy)(void);          // fs_save_busy
    int (*in_world)(void);           // romfs_game_in_world (romfs_mods.c): not known yet counts as in the world
    int (*start_watch)(void);        // starts the thread that calls cat_restart_watch_step: 1 started
    int (*wish)(int into);           // mod_boot_wish (mod_boot.c): 1 written
} CatRestartSeams;
void cat_restart_set_seams(const CatRestartSeams *s);   // NULL: the real ones
// The watch thread's body for one look: restarts when due. 0 when the wait is over (started, failed or canceled).
int cat_restart_watch_step(void);

#ifdef __cplusplus
}
#endif
