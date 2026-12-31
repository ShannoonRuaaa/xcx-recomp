// "Install from a file": the archives in the Downloads folder and at the top of the mods folder, the newest first, looked at again
// every few seconds while the list is on screen, and the reading of the one the player picked (mod_files.h). Nothing there is
// copied, moved or deleted. Menu thread; the disk is a worker's.
#pragma once
#include "mod_files.h"
#include "mod_oldver.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MOD_FILE_LIST_MAX 64
enum { MOD_FILE_IS_NONE /* an archive by its ending only */, MOD_FILE_IS_ZIP, MOD_FILE_IS_RAR, MOD_FILE_IS_SEVEN };
typedef struct {
    char path[1100];
    char name[160];       // the file's; on screen only through mod_read_text
    uint64_t size;
    int64_t mtime;        // plat_file_time_unix
    int in_mods;          // in the mods folder, not in Downloads
    int is;               // MOD_FILE_IS_*
    int held;             // another program has it open (a download, a virus scan): is comes from its ending, and it is looked at again
    int listed;           // the library's file, under any name: row is what it installs as
    int game_files;       // ... and that is only half of it: the zip with the game files of a mod whose program is in the library
    ModLibRow row;
} ModFileItem;

// Each frame the list is on screen; the first look starts at once.
void mod_file_list_show(void);
// Looks again now, at everything.
void mod_file_list_again(void);
// A picked file could not be read; that is known until it changes or everything is looked at again. Menu thread.
void mod_file_list_failed(const ModFileItem *it);
int mod_file_list_has_failed(const ModFileItem *it);
// What the last look found: how many, -1 before the first one is done. *items stays until the next call.
int mod_file_list(const ModFileItem **items);

// Reads the file at path, which the player picked; top: NULL, or the version they chose. It takes the place of one still read.
void mod_file_list_read(const char *path, const char *top);
enum { MOD_FILE_READ_NONE, MOD_FILE_READING, MOD_FILE_READ, MOD_FILE_READ_SEVERAL /* f->layout.choices */, MOD_FILE_READ_FAILED };
// How far that is. *f (READ, SEVERAL) stays until the next mod_file_list_read or _drop.
int mod_file_list_reading(const ModFile **f, ModFileError *err);
// Whether the data tables of the file that was read are an older version's (mod_oldver.h). Looked at after the reading; that counts as READING
// for up to a second, so most files have their answer when they are shown. 0: still looking.
int mod_file_list_old_version(ModOldver *out);
// The file that was read, for cat_queue_add_files, without its list (mod_file_forget); malloc'ed. NULL: none.
ModFile *mod_file_list_take(void);
void mod_file_list_drop(void);   // forget it, or stop reading

#ifdef __cplusplus
}
#endif
