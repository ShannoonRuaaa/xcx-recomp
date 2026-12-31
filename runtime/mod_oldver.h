// Whether a mod's own copies of the game's data tables (bdat/) come from an older version of the game: which rows, tables and columns of
// the game's they lack. The game keeps what a mod's copy lacks (bdat_merge.h, bdat_merge_lacks), so this is a fact to show, not a
// problem. Tables of only some rows lack nothing, and neither does a row a mod removes on purpose ("$remove").
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int rows, tables;     // rows of the game's that are lacking, and the tables they are of; a text's rows once, however many languages
    int whole;            // tables and columns lacking altogether
    int lost;             // of all of these, what the game can't keep
    int newer;            // MOD_OLDVER_NEWER_*: where a newer version of the mod is, by its name
    char newer_name[96];  // ...; in Downloads a file's name, on screen only through mod_read_text
} ModOldver;              // start from zeros: nothing is lacking
enum { MOD_OLDVER_NEWER_NONE, MOD_OLDVER_NEWER_DOWNLOADS, MOD_OLDVER_NEWER_LIBRARY };

// What the tables below <folder>/romfs/bdat lack, for each of the n folders one mod comes in (its parts). Reads the files: a worker's job.
// going (may be NULL): asked between files, and within one whose tables are far from the game's; 0 ends it, and nothing is said.
void mod_oldver_look(const char *const *folders, int n, ModOldver *out, int (*going)(void *ctx), void *ctx);
// The same for a file that was read (mod_file_read), before it is installed: its data tables are unpacked into the temporary folder for as long
// as it takes. With where a newer version is.
struct ModFile;
void mod_oldver_file(const struct ModFile *f, ModOldver *out, int (*tick)(uint64_t done, void *ctx), void *ctx);
// Where a newer version of the mod of that name and version is ("" when the name has it). but: a file in Downloads that isn't meant.
void mod_oldver_newer(const char *name, const char *version, const char *but, ModOldver *out);

// 1 when an update of the game is the likely reason: an update adds rows to several tables at once.
int mod_oldver_is_old(const ModOldver *o);
// The lines in the menu's language, i from 0: what is the case, what is lost, where a newer version is. 0, and out "", past the last one.
int mod_oldver_line(const ModOldver *o, int i, char *out, size_t cap);

// The installed mod on screen, by its folders in the mods folder: call it as the page opens and when the mods have changed. A worker of its
// own looks; mods whose files are as they were at an earlier look are not read again.
void mod_oldver_show(const char (*ids)[132], int n);
// What it found; 0 while it still looks. Each frame.
int mod_oldver_shown(ModOldver *out);

#ifdef __cplusplus
}
#endif
