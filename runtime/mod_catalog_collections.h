// The mod catalog's collections: an author's list of mods that go together, turned on in one go. Turning one on only adds; turning it
// off again is mod_catalog_collection_off.h. Pure C on the model (mod_catalog.h); the Collections tab (ui/catalog_collections_tab.cpp)
// calls what is here.
//
// Threading: as mod_catalog.h, the menu's thread only.
#pragma once
#include "mod_catalog.h"
#include "mod_catalog_text.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CATC_FORMAT 1
#define CATC_MAX 128            // collections the catalog lists, its own ones included
#define CATC_OWN 2              // of them, the places kept for its own ones
#define CATC_MODS 64            // mods one collection lists
#define CATC_PER_MOD 4          // collections/<id>.json files read per mod
#define CATC_CLASSIC_ID "classic-xenoblade-x"   // the catalog's own collection of every Classic mod
#define CATC_CORE_ID "technooerba-core"         // the catalog's own collection of our mods marked core (builtin_mods_core)

typedef struct { char id[CAT_ID], range[CAT_VERSION]; } CatCollectionMod;
typedef struct {
    char id[CAT_ID], name[CAT_NAME], author[CAT_AUTHOR], pitch[CAT_LINE], cover[CAT_PATH];
    char from_mod[CAT_ID];       // the mod whose folder holds the file, "" for the catalog's own
    char folder[260];            // that folder: cover is a path inside it
    int hue;                     // 0-359, from the id when the file gives none
    int computed;                // the catalog's own, made from the rows, not from a file: 1 Core Experience,
                                 // 2 Classic Xenoblade X (the order they list in, after the shipped ones); 0 a file
    int mod_count;
    CatCollectionMod mods[CATC_MODS];
} CatCollection;

// Forget all, add each installed mod's folder (its collections/*.json), then finish: ids that collide are settled
// (the first by mod id wins) and the catalog's own collections are made from the rows. cat_collections_scan does all three
// for a mods folder whose subfolders are the mods.
void cat_collections_reset(void);
void cat_collections_add_folder(const char *mod_id, const char *folder);
void cat_collections_finish(void);   // again by itself when only the rows changed: no file is read
void cat_collections_scan(const char *mods_dir);
int cat_collection_count(void);
const CatCollection *cat_collection(int i);      // shipped ones by name, then the catalog's own; good until the next scan

// Reads one collection file's text into *out (from_mod left empty). 1 on success, else 0 with the reason.
int cat_collection_parse(const char *json, size_t len, const char *lang, CatCollection *out, char *err, size_t cap);

// What turning a collection on would do. It only ever turns mods on: its listed mods that are off, and what they need.
#define CATC_PLAN 128
typedef struct {
    int turn_on[CATC_PLAN], turn_on_count;       // rows, what is needed first
    int turn_on_part[CATC_PLAN];                 // as CatPlan's
    int missing[CATC_MODS], missing_count;       // indexes into the collection's mods: not installed or wrong version
    int skipped[CATC_MODS], skipped_count;       // rows of listed mods that can't turn on
    char skipped_why[CATC_MODS][CAT_WHY];
    char missing_why[CATC_MODS][320];            // why the library can't help (cat_collection_get, mod_catalog_many.h), or ""
} CatCollectionPlan;
void cat_collection_plan(const CatCollection *c, CatCollectionPlan *plan);
// How turning one on or off went, as mod ids: the rows may be built again while it is on screen.
typedef struct { char id[CATC_PLAN + CATC_MODS][CAT_ID]; int count; } CatIdList;
void cat_id_list_add(CatIdList *l, const char *id);   // once each; nothing more when it is full
typedef struct {
    int off;                     // it was turned off (mod_catalog_collection_off.h): missing and other stay empty
    CatIdList turned;            // turned on: its mods, and what they need; or turned off
    CatIdList already;           // its mods that were on; or the mods that stay on
    CatIdList missing, other;    // its mods that are not installed, or there at a version it doesn't take
    CatIdList cannot;            // couldn't be turned on, or off
} CatCollectionDone;
// Turns on the plan's rows, and keeps a note of those that really went on (mod_catalog_collection_off.h). Returns how many
// did. One that is only in the library is missing, and stays so: no install starts.
int cat_collection_apply(const CatCollection *c, CatCollectionDone *d);
// What to tell the player, in the menu language. line1: "Turned on: Pose Kit, Photo Mode Plus and 3 more", or that nothing was;
// line2: what was on already, is not installed, has another version or couldn't be turned on, "" when nothing of it. After an
// off: "Turned off: ...", then what is still on and what couldn't be turned off.
// brief: how many instead of the names, for a line that has no room for them; either line may be NULL. Reads the rows as
// they are now: a mod whose change was taken and then put back (a list that couldn't be written) counts as not changed.
void cat_collection_done_text(const CatCollectionDone *d, int brief, char *line1, size_t cap1, char *line2, size_t cap2);
// The row of the collection's mod i when it is installed at a version the collection takes, else -1; and, for one that
// is not, whether it is there at another version.
int cat_collection_row(const CatCollection *c, int i);
int cat_collection_other_version(const CatCollection *c, int i);
// Mod i in words: its name, "Far grass (not installed)" or "Kill Chain: has 1.4.0".
void cat_collection_mod_text(const CatCollection *c, int i, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
