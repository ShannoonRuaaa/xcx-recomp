// Which copy of the save goes when there are more than are kept (fs_host.c save_copy_aside; tests/save_copies_test.py).
#pragma once
#include <string.h>

// Whether name is one a copy gets: YYYYMMDD-HHMMSS. A folder with another name is the player's own.
static inline int save_copy_name(const char *name) {
    for (int i = 0; i < 15; i++)
        if (i == 8 ? name[i] != '-' : name[i] < '0' || name[i] > '9') return 0;
    return !name[15];
}

// The folders of the copies, one after another. The oldest by name goes, as the names sort by time. Never the one just made (fresh): the
// clock can have been set back.
typedef struct {
    const char *fresh;
    int copies;
    const char *oldest;
} SaveCopies;
static inline void save_copies_add(SaveCopies *s, const char *name) {
    if (!save_copy_name(name)) return;
    s->copies++;
    if (strcmp(name, s->fresh) && (!s->oldest || strcmp(name, s->oldest) < 0)) s->oldest = name;
}
// The folder to remove, NULL none. keep: how many stay, the new one among them.
static inline const char *save_copies_gone(const SaveCopies *s, int keep) { return s->copies > keep ? s->oldest : NULL; }
