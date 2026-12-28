// Where the list of mods (mod_catalog.h) gets its rows: the published set (mod_catalog.c, plain C) takes them from a CatSource,
// and the game's own one (mod_catalog_source.c) builds them from the mods folder, the library, the Lua runtime and the data
// mods on a thread of its own. A reader of the list needs mod_catalog.h only; this header is for the model's own files, for
// whoever turns the list on, and for tests.
#pragma once
#include "mod_catalog_card.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CAT_SETTINGS_MAX (CAT_MODS_MAX * 8)

// 1 when s holds q, case-blind for ASCII and Cyrillic letters (mod_catalog_query.c). "" is in nothing.
int cat_text_has(const char *s, const char *q);

// Where the rows come from. take runs on the reader's thread from cat_refresh: it copies a set newer than the last one it
// gave into rows / settings and returns 1, else 0 (nothing changes). set_on does what turning a row on or off does
// (enabled.txt, romfs-enabled.txt); 0 done, -1 refused.
typedef struct {
    int (*take)(CatRow *rows, int *count, CatSetting *settings, int *setting_count);
    int (*set_on)(const CatRow *row, int on);
    int (*set_part)(int row, const char *part, int on);   // the same for one part of a folded row, by its key; NULL: none can be
    // The absolute path of file rel (already checked against the path rules) in the row's folder, 1 when that
    // file is there (a file, not a link, at most 4 MB); 0 when not. NULL: no folders.
    int (*file)(const CatRow *row, const char *rel, char *out, size_t cap);
    void (*row_seen)(int row);   // cat_row_seen keeps it; NULL: nothing is kept
} CatSource;
// cat_picture_path's half in the published set: the source's file call for row.
int cat_source_file(int row, const char *rel, char *out, size_t cap);
// Makes s the source of the rows (NULL: none, so no new rows come) and makes room for the published set. 0 without the memory for
// it: then there is no source.
int cat_source_use(const CatSource *s);

// Makes the mods folder, the library, the Lua runtime and the data mods the source: once, by the first one that wants the
// list, after the mods folder is known. It allocates all the list's memory, address space for about 85 MB of which only
// what is filled is used, and starts the thread that builds the rows, which sleeps while nobody asks for them. Until then the
// list is empty and costs nothing; without the memory it stays empty, and the log says so.
void cat_source_install(void);
// How many of our own mods have no folder (builtin_mods_missing), as of the last set of rows. Any thread, no disk.
int cat_missing_ours(void);
// The catalog's window opened. At the first time ever, the mods that are there are the ones the player knows; one that comes
// later is NEW (mod_catalog_seen.h).
void cat_showing(void);
// The game is closing (gfx_present.c): writes that record if what changed last is not in the file yet.
void cat_at_quit(void);
// Tests: where the record of known mods is kept (before cat_source_install).
void cat_source_seen_file(const char *path);

#ifdef __cplusplus
}
#endif
