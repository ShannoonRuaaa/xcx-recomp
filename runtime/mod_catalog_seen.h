// The mods the player knows, each with the version they saw last: what the catalog's NEW and UPDATED tags go by
// (mod_catalog_source.c). Known are the mods that were there at the first visit to the catalog, the library's
// included, and those the player turned on or off in it; a mod that isn't in the record arrived since.
// mod-catalog-seen.txt beside xcx.exe: "mods-seen 1 <how many mods> <0 or 1: CAT_SEEN_ALL>", then a line for each,
// "<id> <tab> <version>", where the version may be empty. A file that isn't exactly that counts as none: the next visit is a
// first one again.
// Plain C with no locks and no files of its own: the caller has both.
#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CAT_SEEN_KEY 140   // a mod's id, or "<id>/<part's id>" for a part of a mod in parts

enum {
    CAT_SEEN_NONE,      // no record yet: the player was never in the catalog
    CAT_SEEN_NO_LIST,   // the mods of the first visit are in it, but the library's list had not been read by then
    CAT_SEEN_ALL        // ... and the library's
};
int cat_seen_state(void);
void cat_seen_state_set(int state);

// Takes the file's text (n bytes, any bytes) as the record. 0 when it is damaged: there is no record then.
int cat_seen_parse(const char *text, size_t n);
// The version of key's mod the player saw last ("" when it had none), or NULL when they don't know the mod.
const char *cat_seen_version(const char *key);
// They saw this version. 1 when that is something the record didn't say yet.
int cat_seen_set(const char *key, const char *version);
// The whole record as the file's text, for the caller to free; NULL when out of memory.
char *cat_seen_text(size_t *n);

#ifdef __cplusplus
}
#endif
