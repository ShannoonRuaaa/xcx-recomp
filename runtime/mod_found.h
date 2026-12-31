// The files of a mod the player downloads from its own page, looked for by the game itself: in the Downloads folder and at the top
// of the mods folder, by size and SHA-256 (mod_files.h), again every few seconds while the mod is on screen. The names of other
// files there are never told. Menu thread; the disk is a worker's.
#pragma once
#include "mod_library.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    MOD_FOUND_NOT,
    MOD_FOUND_HERE,    // the library's file
    MOD_FOUND_OTHER,   // a file with the name the library gives, and other content; one that still grows isn't told
};
typedef struct {
    char id[65];       // what it installs as: the entry's id, or "<entry>.<part>"
    int state;         // MOD_FOUND_*
    int in_mods;       // in the mods folder, not in Downloads
    char path[1100];
    char name[160];    // the file's; on screen only through mod_read_text
} ModFoundFile;
typedef struct {
    char entry[65];
    int n;             // 0 until the first look is done
    ModFoundFile file[MODLIB_LISTED];
} ModFound;

// The entry on screen, each frame it is. Its first look starts at once.
void mod_found_show(const char *entry);
// Looks again now: the window has the focus again, or the mods here have changed.
void mod_found_again(void);
// What the last look at entry found; NULL when there was none yet. gen (may be NULL): another number after each change.
const ModFound *mod_found(const char *entry, unsigned *gen);
// The Downloads folder it looks in; 0 when there is none.
int mod_found_folder(char *out, size_t cap);
// For tests: this folder in place of the Downloads folder ("": none).
void mod_found_downloads(const char *folder);

#ifdef __cplusplus
}
#endif
