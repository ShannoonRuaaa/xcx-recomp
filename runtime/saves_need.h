// Saves that need a mod which isn't running (docs/mod-state.md, "Saves that need a mod"): the label the game's Save and
// Load screens show, and the question before such a save is loaded. Which mods a slot's save needs is in its mod state
// file (mod_state.h, mod_state_slot_needs).
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "mod_state.h"

#ifdef __cplusplus
extern "C" {
#endif

// The mods the save in a slot needs, up to cap into out; returns how many. missing: only those that aren't running. slot: 0 the autosave,
// then the manual slots by number (4 is "gamedata04", the first of the second page). The slot's files are read at the
// first ask and again after they changed. Any thread.
int saves_need_of(int slot, int missing, ModNeed *out, int cap);

// How many saves need one of the mods wanted says yes to, the save in play among them when it wasn't saved yet. wanted
// gets a mod's id; it must not call back in here.
int saves_need_count(int (*wanted)(const char *id, void *ctx), void *ctx);

// The label for a slot whose save needs a mod that isn't running, "Needs Quiet Camps", in English; 0 (and
// "") for any other slot. slot is the data file's own name. Safe for the game's own text widgets (no text tags), and cut
// to fit a row of the Save and Load screens.
int saves_need_label(const char *slot, char *out, size_t cap);

// The slot the title's Continue loads: the one whose save time is time, the save the title holds; -1 when that save needs no
// mod. With time 0 the newest by its file, of the autosave and the three slots of the current page.
int saves_need_continue_slot(uint32_t time);

// The question. A pick that needs a missing mod is held back and saves_need_asking says for which slot, until the menu's
// thread answers: load 1 gives the same press to the game again, which then loads the save as it always does; 0 drops it.
int saves_need_asking(int *slot);
void saves_need_answer(int load);
int saves_need_held(void);   // a press of the Load screen is held back: until the game has it again or the pick is dropped, the cursor under it stays
void saves_need_screen_opens(void);   // a Save or Load screen opens: a pick still held was made on one that is gone, and is dropped

// Hooks of game version 2.0.0 (recomp/saves_ask.py), on the game's thread. Each frame of the title's row of choices: the
// directions that move its cursor; the buttons pressed; then the choice a confirm made (menu is the game's object), 4 for none. Each frame of the Load screen
// (scene, the screen's object): the buttons its confirm test reads.
uint32_t rt_saves_ask_title_move(uint32_t pad);
uint32_t rt_saves_ask_title_pad(uint32_t pad);
uint32_t rt_saves_ask_title_choice(uint64_t menu, uint32_t choice);
uint32_t rt_saves_ask_load(uint64_t scene, uint32_t pad);

#ifdef __cplusplus
}
#endif
