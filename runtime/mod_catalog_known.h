// What we know of installed mods whose own files don't say it (runtime/mod_catalog_known.c): mods of game files alone,
// with no mod.json, and the parts of a library entry that comes in parts.
#pragma once
#include "mod_catalog_source.h"   // CAT_TRAIT_*

#ifdef __cplusplus
extern "C" {
#endif

// The CAT_TRAIT_* (mod_catalog_source.h) of the mod in mods/<id>/ that its mod.json and mod.ini don't give, from any thread:
// - its library.ini: "coop = never", or what a list of ours says of the entry (and the part) it names, or of the page it came from;
// - a folder put in by hand: that list again, by the SHA-256 of a file each part has;
// - a merged mod ("source = merge"): nothing says what is in it, so it is kept out of co-op, as it may hold such a mod.
// It reads small files, and a big one only when its size is the listed one. 0 for a folder that can't be read.
unsigned cat_known_traits(const char *id);

// The same for an entry in parts by its id in the library, installed or not: what any part of it has.
unsigned cat_known_entry(const char *entry);
// The names of its parts that have the trait, ", " between, in the menu's language, without those the catalog no longer offers
// (mod_catalog_withdrawn.h); "" for none.
void cat_known_parts(const char *entry, unsigned trait, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
