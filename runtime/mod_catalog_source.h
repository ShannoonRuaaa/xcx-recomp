// Where the list of mods (mod_catalog.h) gets its rows: the published set (mod_catalog.c, plain C) takes them from a CatSource,
// and the game's own one (mod_catalog_source.c) builds them from the mods folder, the library, the Lua runtime and the data
// mods on a thread of its own. A reader of the list needs mod_catalog.h only; this header is for the model's own files, for
// whoever turns the list on, and for tests.
#pragma once
#include "mod_catalog_card.h"
#include "mod_settings.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CAT_SETTINGS_MAX (CAT_MODS_MAX * 8)

// What a mod.json says that counts while the mod runs (mod_catalog_running.c; any thread), a bit each: CAT_TRAIT_CHEATS, its
// card lists the category Cheats, first or not; CAT_TRAIT_NO_COOP, "coop": "never". *live: the mod has parts that work as soon as it is switched on while the
// game runs, whatever its data tables wait for: rules ("logic") or features it turns on. 0 for a file that is not JSON, as
// cat_card_json reads it.
enum { CAT_TRAIT_CHEATS = 1u << 0, CAT_TRAIT_NO_COOP = 1u << 1 };
unsigned cat_card_traits(const char *json, size_t n, int *live);
// Whether a mod.ini has the line coop=never.
int cat_ini_no_coop(const char *ini, size_t n);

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
    int (*part)(const char *mod_id);   // cat_part_setting; NULL: no row has parts
    int (*order_waits)(void);   // cat_load_order_waits; NULL: never
    // cat_load_order and cat_load_order_set; NULL: no load order. Without a source the rows' load_rank stands in.
    int (*order)(char (*ids)[CAT_ID], int cap);
    int (*set_order)(const char (*ids)[CAT_ID], int n);
    int (*page)(const CatRow *row, ModView *out);   // cat_page; NULL: none is known
} CatSource;
// The mods-folder ids of the mods that are on and change game files, the winning one first (a folded row's parts each by
// their own id), up to cap; the count. As the list is now, also right after a mod was turned on.
int cat_load_order(char (*ids)[CAT_ID], int cap);
// Puts those of ids that are on in that order; the other mods keep their places. 0 when the list could not be written,
// else 1.
int cat_load_order_set(const char (*ids)[CAT_ID], int n);
// 1 when the mods that were on at the start of the game stand in another load order now, which waits for the next start.
int cat_load_order_waits(void);
// The setting (an index for cat_setting) that switches the folded row's part mod_id; -1 when it is not a part.
int cat_part_setting(const char *mod_id);
// The settings page of the row's mod as it is now: 1 with a copy in *out, 0 when it has none or none is known yet (a script
// mod that has not run in this start).
int cat_page(int row, ModView *out);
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
// How many mods the last set of rows has no place for (CAT_MODS_MAX, MODLIB_ROWS). Any thread, no disk.
int cat_left_out(void);
// The catalog's window opened. At the first time ever, the mods that are there are the ones the player knows; one that comes
// later is NEW (mod_catalog_seen.h).
void cat_showing(void);
// The lists that say which mods are on were written by something else than the catalog's switches (the safe start's "Put
// my changes back"): a set of rows built before this is dropped, and a new one is built. Any thread.
void cat_lists_changed(void);
// The game is closing (gfx_present.c): writes that record if what changed last is not in the file yet.
void cat_at_quit(void);
// Tests: where the record of known mods is kept (before cat_source_install).
void cat_source_seen_file(const char *path);

#ifdef __cplusplus
}
#endif
