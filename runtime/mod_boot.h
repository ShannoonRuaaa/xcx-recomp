// A start without mods: this one run reads none of the player's mods and none of the features that come as mods, and
// changes nothing about them. The lists, the order, the settings and the saves stay as they are, and the next start has
// the mods again. mod_boot_begin (main.c) decides it before anything reads the mods.
//
// Ways in: --no-mods on the command line; left Shift held down as the game starts (Windows); L and R held on the
// controller as the window comes up, which starts the game again without mods; and mod_boot_restart (the catalog's
// button), which leaves a wish for one start in mod-start.txt. A wish wins over the command line and the key: a restart
// passes the command line on, so "Restart with mods" has to win over a --no-mods in it. And by itself, after two crashes at
// start in a row (mod_safestart.h).
//
// And by the answer to a question: when the start before hung and was ended like that (no frame any more, or none at all: run_marker.h,
// mod_safestart_hung), this one asks before it reads any mod, in the game's window with nothing behind the box: "Start as usual", which B, Esc
// and a box that can't be drawn mean too, or "Start without mods". It never decides by itself: a hang looks like a slow start that was given up.
//
// What such a start keeps from happening: everything that asks which mods run is told none (romfs_mods.c, mods.c,
// mod_switch.c, cheats.c), and what a start writes into the mods folder on its own isn't written (boot.c, mod_state.c,
// romfs_mods.c, cheats.c). The catalog still shows and changes the player's real lists. Before the first save every save
// is copied to <profile>/save-before-no-mods (fs_host.c), the newest three copies kept; no copy, no save.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Set once by mod_boot_begin, before any thread that reads the mods starts. One variable for every file that includes
// this, so a test that builds one of those files alone needs no stand-in for mod_boot.c.
#ifdef _WIN32
__declspec(selectany) int mod_boot_off_now = 0;
#else
__attribute__((weak)) int mod_boot_off_now = 0;
#endif
// 1: this start runs without mods. Any thread, from before rt_mods_start until the end of the run.
static inline int mod_boot_without_mods(void) { return mod_boot_off_now; }

enum {
    MOD_BOOT_NORMAL = 0,
    MOD_BOOT_WISH,   // asked for in the run before (mod_boot_restart)
    MOD_BOOT_ARG,    // --no-mods
    MOD_BOOT_KEY,    // left Shift
    MOD_BOOT_CRASHES,   // by itself: the last two starts with mods crashed (mod_safestart.h)
    MOD_BOOT_HUNG,      // the player's answer, as the start before hung
};
// main.c, once per normal start: after run_marker_check and test_hooks_init, before anything reads the mods. no_mods:
// --no-mods was given; driven: --seconds or --shot, which ends by itself (no box, and the controller is not looked at).
// Runs the safe start's check (mod_safestart.h), but in a driven start, which starts no Lua mods and so says nothing about
// the setup, and in a second copy of the game in this folder (rt_second_copy), whose record is the first one's.
void mod_boot_begin(int no_mods, int driven);
// What a run can ask of the next start (0 nothing). Above 0: something the restart bar is to wait for on its own.
enum {
    MOD_WISH_WITH = -1,
    MOD_WISH_WITHOUT = 1,
    MOD_WISH_GOOD = 2,   // with mods, and the last setup that worked put back first (mod_safestart.h SAFESTART_GOOD)
};
// The decision itself: MOD_BOOT_*. wish: MOD_WISH_*, 0 none.
int mod_boot_decide(int wish, int no_mods, int key);

// Starts the game again, without mods (1) or with them (0), for that one start. 0 when it could not: the wish could not
// be written or the new copy not started, and nothing changed. Any thread.
int mod_boot_restart(int without);
// Only the wish: the next start, whenever it comes, is what wish says (MOD_WISH_*), or as usual (0). For a restart
// that waits for a save (mod_catalog_restart.h). 0 when it could not be written.
int mod_boot_wish(int wish);
// 1 in a second copy of the game in this folder, the second player's too: the record is the first copy's, so nothing here asks anything of
// the next start (mod_boot_wish fails). Any thread, after mod_boot_begin.
int mod_boot_shared(void);

// The box of a start without mods (ui/catalog_mods_off.cpp): 1 while it waits, with MOD_BOOT_* in *why. Menu thread.
int mod_boot_box(int *why);
void mod_boot_box_answered(void);
// A box about the mods at this start (this one, or the safe start's): 2 while it waits for its answer, 1 once it was
// answered, 0 when there was none. Any thread.
int mod_boot_box_due(void);

// The question about a start that hung (ui/catalog_hung.cpp): 1 while it is up. Any thread. The answer, once.
int mod_boot_asks(void);
void mod_boot_answer(int without);

// The buttons the game is given at each input poll (ov_input.c): L and R held as the window comes up.
void mod_boot_pad(uint64_t buttons);

// fs_host.c could not copy the saves, so the save was refused. take: 1 once for each time, for the notice on screen.
void mod_boot_save_refused(void);
int mod_boot_take_save_refused(void);

#ifdef __cplusplus
}
#endif
