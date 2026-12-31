// The library's jobs and the library itself in a player's words, for the mod's page (ui/catalog_page.cpp) and the grid:
// what the calls of mod_catalog.h, "the library's jobs", leave to say. Menu thread. Every text is in the menu language.
#pragma once
#include "mod_catalog.h"
#include "mod_library.h"

#ifdef __cplusplus
extern "C" {
#endif

// The sentence for one of the library's reasons (MODLIB_WHY_*, mod_library.h); "" for MODLIB_WHY_NONE. A reason without a
// sentence of its own, MODLIB_WHY_OTHER or one added later, is told from job (CAT_JOB_INSTALLING, UPDATING or REMOVING: what
// could not be done) and english (the library's own message, may be ""); an English menu shows the message alone.
void cat_why_text(int why, int job, const char *english, char *out, size_t cap);

// The mod page's line about a row's last job: "That didn't work: <why>" for CAT_JOB_FAILED (returns 1, a caution), what the
// player chose to keep for CAT_JOB_LEFT (returns 0, a plain line), "" and 0 for any other state.
int cat_job_line(const CatJob *job, char *out, size_t cap);

// Why the library can't be read now (cat_library_state is OFFLINE or TOO_NEW), for a line on a page; "" when it can be.
void cat_library_offline_text(char *out, size_t cap);

// The page's Remove (a folded row's parts together). cat_row_job says how it goes.
void cat_job_remove(const CatRow *r);
// Removes one part of a folded row (part: its setting's key); the last one that is here is the whole mod. 0: no such part.
int cat_job_remove_part(int row, const char *part);

// The site a row's homepage is on, for "Get it from %s": Nexus Mods, GameBanana, else the address's host. "" when it has none.
void cat_row_site(const CatRow *r, char *out, size_t cap);
// The host of a part's own page, when it is another than the homepage's (www. aside); else "".
void cat_part_site(const CatRow *r, const char *page, char *out, size_t cap);

// "Version 1.2 is in the library. You have 1.0." for a row with CAT_F_UPDATE; 0 and "" for any other.
int cat_update_line(const CatRow *r, char *out, size_t cap);
// The page's button about the version before: "Use this version", or "Stay on 1.2" while another version waits for the next start (an
// update or the way back). 0 and "" for a row without one. cat_back_press does what it says, on the library's thread; it does nothing
// while the library works (modlib_status), so the button is greyed then.
int cat_back_label(const CatRow *r, char *out, size_t cap);
static inline void cat_back_press(const CatRow *r) {
    if (r->waits & CAT_WAITS_QUEUED) modlib_unwait(r->id);
    else if (r->kept) modlib_back(r->id);
}
// What waits for the next start besides the switch (CatRow.waits): the update that came, else the changed setting. 0 and ""
// when neither does.
int cat_waits_line(const CatRow *r, char *out, size_t cap);

// What to say of a need that is not installed (CAT_DEP_MISSING): whether the library has it, and what to do about it. name:
// what to call it, the library's name for it when it is listed.
void cat_missing_need(const CatDep *d, char *name, size_t name_cap, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
