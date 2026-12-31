// Works out which files of a player's own archive are the game's and where they go, from its entries' names only. The
// rules are those of installer/mod_layout.py, which says why each is there; tests/mod_layout_c_test.py holds both to the
// same answers. Three differences, all on purpose: this never guesses (Setup, which may not know the game's files, reads an
// archive by its folder names and asks), it refuses a file where another file needs a folder, and it does not refuse a
// script mod (Setup does, refuse_script_mod): the script is left out, or placed below romfs/ as a file the game does not have, so
// whoever unpacks the archive has to look for one among all its entries (mod_files.c, holds_script).
#pragma once
#include "mod_archive.h"

#ifdef __cplusplus
extern "C" {
#endif

// Whether path (lowercase, '/' between its parts) is a file of the game; archive_only: of its sts archive, which is all
// that file patches can change.
typedef struct { int (*has)(const char *path, int archive_only, void *ctx); void *ctx; } ModLayoutGame;

enum {
    MOD_LAYOUT_OK,
    MOD_LAYOUT_EMPTY,        // no files at all
    MOD_LAYOUT_NO_FILES,     // none of the game's files, and nothing else the game reads
    MOD_LAYOUT_INNER,        // the same, and what it does hold is another archive (detail: its name)
    MOD_LAYOUT_SEVERAL,      // folders side by side that fit as well as each other: choices, then a plan with one as top
    MOD_LAYOUT_OTHER_GAME,   // a folder named with another game's title id (detail)
    MOD_LAYOUT_TWICE,        // the same file twice, in any case (detail)
    MOD_LAYOUT_CLASH,        // a file where another file needs a folder (detail)
    MOD_LAYOUT_NO_MEMORY,
};
enum { MOD_LAYOUT_ROMFS, MOD_LAYOUT_LOADER, MOD_LAYOUT_MATCHED, MOD_LAYOUT_DATA };   // how: a romfs folder, romfs/mod/, a
                                                                                    // folder found by its files, a mod.json alone
// (MOD_LAYOUT_DATA: names say nothing of what mod.json holds, so whoever unpacks it refuses one that names a script)
enum {                       // what becomes of an entry
    MOD_LAYOUT_DIR,          // a folder: made when a file needs it
    MOD_LAYOUT_SKIP,         // a file named romfs: nothing
    MOD_LAYOUT_LEFT_EXEFS,   // left out: Switch code
    MOD_LAYOUT_LEFT_DOC,     // left out: a text, a picture, an archive
    MOD_LAYOUT_LEFT_OUTSIDE, // left out: outside of the game's folders
    MOD_LAYOUT_ROOT,         // installed in the mod's own folder (MOD_ROOT, mod_zip.h)
    MOD_LAYOUT_GAME,         // installed: a file of the game (from here on below romfs/)
    MOD_LAYOUT_TABLE,        // ... a data table as JSON
    MOD_LAYOUT_PLACEMENT,    // ... records of a placement file
    MOD_LAYOUT_PIECE,        // ... a piece of the map
    MOD_LAYOUT_PATCH,        // ... a file patch the game puts on
    MOD_LAYOUT_PAINT,        // ... a region paint file
    MOD_LAYOUT_CHART,        // ... a chart past the region map
    MOD_LAYOUT_NEW,          // ... a file the game does not have, or a patch it never uses: often a misplaced file
    MOD_LAYOUT_KINDS,
};

typedef struct {
    int error;
    char detail[256];         // it can come from the archive: not for the screen as it is
    char **choices;           // MOD_LAYOUT_SEVERAL
    int nchoices;
    int how;
    char top[1024];           // MOD_LAYOUT_MATCHED: the archive's folder read as the top of the game's ("" the archive's)
    int matched;              // files that are the game's, tables and the like of its files among them
    uint8_t *what;            // for each entry of the list
    int count[MOD_LAYOUT_KINDS];
    ModArchivePick *picks;    // for mod_archive_unpack: "romfs/<path>" or a path in the mod's own folder
    int npicks;
    char *text;               // what picks[].target points into
} ModLayout;

// top: NULL, or the one of choices the player picked. 1, or 0 with error. mod_layout_free in both cases.
int mod_layout_plan(const ModArchiveList *list, const ModLayoutGame *game, const char *top, ModLayout *out);
void mod_layout_free(ModLayout *p);
// Whether the player should see the plan first: anything but a romfs archive (or a mod.json) with only the game's files.
int mod_layout_needs_look(const ModLayout *p);

#ifdef __cplusplus
}
#endif
