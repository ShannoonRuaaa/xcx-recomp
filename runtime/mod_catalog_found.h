// A catalog row whose files come from the mod's own page: which of them are here, which lie in Downloads or the mods folder
// (mod_found.h), and their install. Menu thread.
#pragma once
#include "mod_catalog_need.h"
#include "mod_files.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    CAT_OWN_NOT,     // not here and not found
    CAT_OWN_FOUND,   // not here, its file is
    CAT_OWN_HERE,    // installed
    CAT_OWN_NEWER,   // installed, and the file found is the newer version
    CAT_OWN_OLD,     // installed; the newer version is on the page only
    CAT_OWN_HELD,    // not here, and another part that is here holds it
};
typedef struct {
    char id[CAT_ID];               // what it installs as
    char key[CAT_ID];              // its part's id, the setting's key (CatSetting); "" when the mod is one file
    char name[CAT_NAME];           // the part's in the menu's language, or the mod's
    char version[CAT_VERSION];     // the library's
    uint64_t size;
    int state;                     // CAT_OWN_*
    int on;                        // installed and on
    int waits;                     // installed, and another version takes its place at the next start: state is that one's
    int in_mods;                   // its file is in the mods folder, not in Downloads
    int holder;                    // CAT_OWN_HELD: the part that holds it
    // As the library has them; each may be empty. page: https, or empty (then the mod's own is where to get it).
    char desc[400], file[160], page[400];
} CatOwnFile;
typedef struct {
    int n, parts;                  // parts: 1 when the mod comes in parts
    int here, found, newer, missing;   // counts; found: with newer; missing: CAT_OWN_NOT and CAT_OWN_OLD
    int unmet;                     // one that was found needs what this game lacks
    int looked;                    // the folders have been looked at
    char other[160];               // a file with the right name and other content, one of those missing; "" none
    int other_in_mods;
    CatOwnFile file[MODLIB_LISTED];
} CatOwn;

// The row's files; NULL for a mod that has none on a page of its own. Kept until the rows or the folders change.
const CatOwn *cat_own(int row);
// As cat_own, and has the folders looked at: each frame the row's page or box is up.
const CatOwn *cat_own_show(int row);

// What installs with "Install the N found": 1 with the plan, 0 when nothing was found.
int cat_own_plan(int row, CatGetPlan *plan);
// The files of a plan of cat_own_plan, for mod_files_install; free() gives them back. NULL when one is no longer found.
ModFile *cat_own_files(int row, const CatGetPlan *plan);

// Why a file can't be installed, in the menu's language.
void cat_file_why(const ModFileError *e, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
