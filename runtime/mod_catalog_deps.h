// What mods need of each other (mod_catalog_deps.c, mod_catalog_version.c): version ranges, the state of every depends /
// conflicts entry, and the health that follows from them. Plain C.
#pragma once
#include "mod_catalog.h"

#ifdef __cplusplus
extern "C" {
#endif

// A version "x.y.z" as three numbers; a missing part is 0 ("2" is 2.0.0). 1 when s is one to three dot-separated
// numbers of at most 9 digits each (spaces around it allowed), else 0 with v zeroed.
int cat_version_parse(const char *s, unsigned v[3]);

// Does version satisfy range? Conditions joined by ',' must all hold: "1.2.0" (exact), ">=1.2", ">1.2", "<=1.2",
// "<2", "1.x" / "1.2.x" (that major / minor), "^1.2" (>=1.2 and below the next major; below 1.0,
// "^0.3" stays within 0.3). Empty or NULL: any version.
// Returns 1 yes, 0 no, -1 when the range cannot be read. A version that cannot be read ("1.2.0-beta", "") satisfies only
// the empty range.
int cat_version_matches(const char *version, const char *range);

// range in words for the player, in the menu language: ">=1.0" "1.0 or later", ">1" "newer than 1", "<=2" "2 or
// earlier", "<2.0" "before 2.0", "^1.2" "1.2 or later, before 2.0" ("^0.3": before 0.4), ">=1.0, <2.0" "1.0 or
// later, before 2.0", ">=1, <=2" "1 to 2", "1.x" "any 1.x", "1.0" "1.0". Empty or NULL: "". A range with no plain
// words (unreadable, more than two conditions, ">1, <2") comes back as written.
void cat_range_words(const char *range, char *out, size_t cap);

// How the range of a depends or conflicts entry takes this version of its mod: cat_version_matches, and -1 too when the entry's
// "version" couldn't be kept (range_bad).
static inline int cat_dep_matches(const CatDep *d, const char *version) {
    return d->range_bad ? -1 : cat_version_matches(version, d->range);
}
// Does a conflicts entry mean this version of its mod? A range or a version that can't be read counts as a conflict: better a
// needless line than two clashing mods left on in silence.
static inline int cat_dep_clashes(const CatDep *c, const char *version) {
    unsigned v[3];
    return cat_dep_matches(c, version) != 0 || !cat_version_parse(version, v);
}

// Call after building the rows, and again after anything that changes a row's "on": sets every
// needs[].state and conflicts[].state (and the entry's name) from the rows, and each row's health and health_why from
// its dependencies, on top of the health the row came with (kept in own_health / own_why, so calling again is safe).
// A version or range that can't be read leaves a need unmet and makes a conflict. Reasons are in the menu language. A
// freshly built row must have dep_applied = 0 (memset does it). At most CAT_MODS_MAX rows; any thread, on its own rows.
// 0, or -1 when there is no memory for it: the rows are as they were, a new row's needs not looked at yet.
int cat_deps_apply(CatRow *rows, int n);
// Can't the mods of these two rows be on together? By what both cards say, for the versions the next start has.
int cat_rows_clash(int a, int b);

// The installed mods that need row, itself or through another mod, on or off: each once, the ones that are on first, then by
// name. Their rows go into out (at most cap); returns how many there are. cat_plan_toggle lists only those that are on.
int cat_needed_by(int row, int *out, int cap);
// The same for one part of a folded row (part: its setting's key): those that would lack it, or what only it holds. NULL: the row.
int cat_part_needed_by(int row, const char *part, int *out, int cap);

// The id of the row a depends entry is about: the entry's for a part.
static inline const char *cat_dep_row_id(const CatDep *d) { return d->entry[0] ? d->entry : d->id; }
// Before cat_deps_apply: fills entry, part and the rest of a depends entry that names a part of a library entry in parts.
// s: the part's setting on its entry's row. NULL: the part isn't here; the entry is found by the installers' names for
// parts, "<entry>.<part>" (an entry in parts that is here, or one the library lists). Leaves an id that is a row's own as it is.
void cat_dep_find_part(CatDep *d, const CatRow *rows, int n, const CatSetting *s);

#ifdef __cplusplus
}
#endif
