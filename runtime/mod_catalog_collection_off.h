// Turning a collection off, and what the catalog remembers for it: the mods that turning the collection on really turned
// on, so that they can be told from the ones the player had on before. Only those go off again. Kept in mod-collections.json beside the exe:
//   {"format":1,"collections":[{"id":"...","from":"<mod id>","mods":["pose-kit","photo-plus"]}]}
// A file that is missing, damaged or of a newer format is logged and counts as no note; the player gets no error. One of
// a newer format, or one that can't be read, is never written over: the notes then last until the game closes.
//
// Threading: as mod_catalog.h, the menu's thread only.
#pragma once
#include "mod_catalog_collections.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CATN_FORMAT 1

// Another file for the notes (tests); what was read before is forgotten. NULL or "": the one beside the exe again.
void cat_collection_notes_file(const char *path);
// Add ids to c's note, those whose rows are installed and on, and write the file. None on: no note is made.
void cat_collection_notes_add(const CatCollection *c, const char (*ids)[CAT_ID], int n);
// A noted mod that is installed and off was turned off since, by the player or something else: it leaves its note, so turned on again
// it is the player's own. One that is not installed stays noted. Cheap while the rows are the same: may be called each frame.
void cat_collection_notes_watch(void);
// The watch passes over the rows there are now and looks at the next set: these say mods are off that are being turned back
// on (the safe start's answer), so they would leave their notes though the player never switched them.
void cat_collection_notes_skip(void);
// The mods c's note holds, into out (at most cap); returns how many there are, 0 without a note. A note belongs to the
// collection's id and the mod that ships it: one of the same id from another mod has none.
int cat_collection_noted(const CatCollection *c, char (*out)[CAT_ID], int cap);
// On: it has a note of a mod that is installed, or all of its installed mods are on (and there is one).
int cat_collection_is_on(const CatCollection *c);

// Why a mod stays on when its collection goes off, the first that holds.
enum {
    CATN_ALSO_IN,      // another collection that was turned on (one with a note) lists it; who: that one (cat_collection)
    CATN_NEEDED_BY,    // a mod that stays on needs it; who: that mod's row
    CATN_BEFORE,       // it was on before the collection was turned on
};
typedef struct { int row, why, who; } CatCollectionStay;   // who: -1 when there is none
// What turning a collection off would do. No mod goes off that is neither its own nor noted. The numbers are good for the rows
// there are now (cat_generation).
typedef struct {
    int turn_off[CAT_MODS_MAX], turn_off_count;   // rows, what needs others first
    CatCollectionStay stays[CAT_MODS_MAX];        // its other mods that are on, and noted ones
    int stays_count;
    int noted;      // there is a note. Without one all of its mods that are on are up for it, when all of them are on
} CatCollectionOff;
void cat_collection_plan_off(const CatCollection *c, CatCollectionOff *p);
// Turns off what cat_collection_plan_off says now, and ends c's note: a noted mod that another collection lists goes into that
// one's note, any other that stays on is the player's own. One that couldn't be turned off stays noted, for another try.
// Returns how many went off.
int cat_collection_apply_off(const CatCollection *c, CatCollectionDone *d);

#ifdef __cplusplus
}
#endif
