// A mod's mark: a number that changes when a file of its folder comes, goes or is written, so with an update and with an author's edit
// under the same version, and stays when the folder is renamed or moved. Names, sizes and dates only, from the folders' listings: no
// file is opened. library.ini and what editors, git and Explorer leave in a folder don't count (mod_mark.c).
#pragma once
#include <stdint.h>

// Of the folder parent/id. 0: not known (no such folder, or one that could not be listed), which never counts as a change.
uint64_t mod_mark(const char *parent, const char *id);
