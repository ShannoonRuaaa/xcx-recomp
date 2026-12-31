// The version in the name of a mod's file ("X-0-5-0", "X v1.2 beta 3"), and the name without it: what tells another version of a mod
// from another mod when no list knows either. A guess: whoever uses it asks the player.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char stem[128];      // lowercase, letters and digits only, without its versions. "" when nothing else is in the name
    char version[32];    // "0.5.0", "1.2-beta3"; "" when it has none, or more than one
    int n;               // the version's numbers, and what follows them
    unsigned part[6];
    int rank;            // 0 alpha, 1 beta, 2 rc, 3 none of these
    unsigned rank_no;
    char letter;         // of "1.2b", or 0
} ModName;

// name: UTF-8, a file's name without its ending. "SW1", "Pack 2" and "16-9" are no versions: they stay in the stem.
void mod_name_read(const char *name, ModName *out);
// > 0 when a is the newer one, < 0 the older, 0 when they are the same or it can't be told.
int mod_name_order(const ModName *a, const ModName *b);

#ifdef __cplusplus
}
#endif
