// The mod catalog's answers about saves that need a mod (mod.json "saves_need", docs/mod-state.md): how many saves need
// a mod, and the words for the mod's page and for the one confirm of turning mods on or off. Which saves need which mod
// is saves_need.h's to say. Menu thread only.
#pragma once
#include "mod_catalog.h"
#include "mod_catalog_profiles.h"
#include "mod_state.h"

#ifdef __cplusplus
extern "C" {
#endif

// How many saves need the row's mod (a folded row: one of its parts), the save in play among them. Kept, and looked
// at again when a save was written, the rows changed or half a second passed, so a page may ask every frame.
int cat_saves_of(int row);
// The same for one mod of the mods folder (a part).
int cat_saves_of_mod(const char *mod_id);
// The row of a mod a save needs, by the id the save has: its own, or the folded row it is a part of; -1 when it isn't
// installed. on (may be NULL): whether that mod (that part) is on.
int cat_saves_mod_row(const char *mod_id, int *on);
int cat_saves_mod_set(const char *mod_id, int on);   // turns that mod (that part) on or off; as cat_set_on answers
// How a mod that a save needs stands, for one that isn't running: off, on and waiting for the next start, on but not
// running (left out or stopped), or not installed.
enum { CAT_NEED_OFF, CAT_NEED_WAITS, CAT_NEED_IDLE, CAT_NEED_GONE };
int cat_saves_need_state(const char *mod_id);
// What turning on every mod of a save's list (saves_need.h, all of them) changes besides (cat_plan_on). Those that
// aren't installed are left out.
void cat_saves_plan(const ModNeed *needs, int n, CatPlan *plan);
// How many saves need at least one of these rows (each save once).
int cat_saves_of_rows(const int *rows, int n);

// "3 of your saves need this mod. You can't continue or load them while it's off, ...", in the menu language. mods: how
// many mods go off ("these mods" above 1).
void cat_saves_line(int saves, int mods, char *out, size_t cap);

// What the row says about the saves made with it: the author's sentence, or the catalog's own for its "which"; NULL
// when the mod declares nothing.
const char *cat_saves_sentence(const CatRow *r);
// The same from the files themselves, for a mod or part an install has just placed (mod_catalog_placed.c): its row may still be that of the
// version before. The one that waits for the next start counts. Only saves_which and saves_text of *r are set. 1 read, 2 when the
// file has no "card" (the library's page speaks for such a mod); 0, and r as it was, when there is no mod.json to read.
int cat_saves_placed(const char *id, CatRow *r);

// What turning these rows on and off asks the player: the rows that turn on and say something about saves (cat_saves_sentence;
// those that are on already have said it), and how many saves need a mod that turns off.
typedef struct {
    int says[CAT_MODS_MAX], says_count;
    int saves, mods;   // the saves, and the mods among those turned off that a save needs
} CatSavesAsk;
// Returns 1 when there is something to ask.
int cat_saves_ask(const int *on, int on_count, const int *off, int off_count, CatSavesAsk *out);
// The same for files that are installed and turned on, all of the mod row. New parts of an entry that is on count as well: what they say
// may be news.
int cat_saves_ask_files(int row, CatSavesAsk *out);
// The same for a profile's changes (cat_profile_diff), the parts of a folded row it turns off among them.
int cat_saves_ask_diff(const CatDiff *d, CatSavesAsk *out);

#ifdef __cplusplus
}
#endif
