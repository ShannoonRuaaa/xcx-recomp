// A mod file the player downloaded, from the archive on the disk to a mod in the mods folder: which of the library's files
// it is, what in it is the game's (mod_archive.h, mod_layout.h), and its install through the library's own
// (modlib_install_files, mod_library.h), with its questions, Cancel and all-or-none. The player's file is only read.
#pragma once
#include "mod_archive.h"
#include "mod_layout.h"
#include "mod_library.h"

#ifdef __cplusplus
extern "C" {
#endif

// Why a file can't be installed: one of the three is set. text() in English, for the log and modlib_status.
enum { MOD_FILE_OK, MOD_FILE_NO_GAME /* the game's own files are not known (yet) */, MOD_FILE_NOT_IT /* not the library's file any more */,
       MOD_FILE_NEEDS_GAME /* the library says it needs something this version doesn't have */,
       MOD_FILE_SCRIPT /* it runs code, which only comes from the library or a folder the player puts there */,
       MOD_FILE_LISTED /* the game files of a mod whose other files are in the library; detail: its name */ };
typedef struct {
    int archive;              // MOD_AR_*
    int layout;               // MOD_LAYOUT_*
    int other;                // MOD_FILE_*
    char detail[256];         // a name or a reason, may be ""; on screen only through mod_read_text
} ModFileError;
const char *mod_file_error_text(const ModFileError *e);

// An installed mod the file is probably another version of.
typedef struct {
    char id[65], name[96];
    int order;                // the file is the newer one (1), the older one (-1), or it can't be told (0)
} ModFileTwin;
#define MOD_FILE_TWINS 4

typedef struct ModFile {
    char path[4200];
    int64_t size, mtime;
    char sha256[65];          // the library lists the file: what it must be. Empty: a file the library does not know
    ModLibRow row;            // what it installs as
    int game_files;           // ... from the library only: this is a part of it (MOD_FILE_LISTED)
    int read;                 // mod_file_read has succeeded: the rest is set
    int picked;               // the layout's top is the player's choice
    ModArchiveList list;
    ModLayout layout;
    uint64_t unpacked;        // bytes of the files that are installed
    ModFileTwin twin[MOD_FILE_TWINS];   // mod_file_twins
    int ntwins;
    int replaces;             // row.id is an installed mod's, whose place it takes; else its id is one nothing here has
    char beside[96];          // an installed mod of the same name that stays as it is: the library's or one of ours, or one with other files; "" none
} ModFile;                    // large (tens of KB): on the heap

// The name a mod gets from its file's: without the folder, the ending, a browser's " (1)" and the numbers a mod page adds.
void mod_file_title(const char *path, char out[96]);

// The first three block: a worker thread's job. tick: about four times a second; returning 0 cancels.
// What the file at path is: the library's (by size, then SHA-256, each file hashed once a run), else one of its own, named
// after the file. 0 when it can't be read or it was canceled.
int mod_file_know(ModFile *f, const char *path, ModArchiveTick tick, void *ctx);
// Its list and layout. top: NULL, or the one of f->layout.choices the player picked. 0 with *err; MOD_LAYOUT_SEVERAL leaves the
// choices in f->layout.
int mod_file_read(ModFile *f, const char *top, ModArchiveTick tick, void *ctx, ModFileError *err);
// After mod_file_read, for a file the library does not know. The one installed mod of just its name takes it, as an update, when half of
// the game's files are the same (of the one with fewer) or the mod.json of both says the same name and author. Else twin[] gets the mods it
// may be another version of: the same name but for the version and half of the files, or just its name and some of them. Never one of ours
// or of the library's: it goes beside those. Reads the names of those mods' files, and may unpack the file's mod.json (what tick
// can cancel: in a 7z or RAR all before it is unpacked on the way).
void mod_file_twins(ModFile *f, ModArchiveTick tick, void *ctx);
// Gives a file that replaces no mod an id that nothing has: no folder or file in the mods folder, no mod of ours or of the library's list,
// and nothing taken says yes to (NULL: nobody is asked). mod_file_twins has done it without taken.
void mod_file_own_id(ModFile *f, int (*taken)(const char *id, void *ctx), void *ctx);
// The player says it is twin i: it is installed in that mod's place, with its id.
void mod_file_is_twin(ModFile *f, int i);
void mod_file_free(ModFile *f);   // what it points to, not f
// The same, but the player's choice of a version stays: it is read again when it is installed, and refused when it has changed.
void mod_file_forget(ModFile *f);

// Installs the files, all or none; what they become follows with modlib_set_status(serial), modlib_ask and modlib_stop. A second
// file of the same mod is left out. Those not read yet are read then. Takes what files point to (the array stays the caller's);
// 0 when the library is busy, and nothing is taken.
int mod_files_install(ModFile *files, int n);
// What the last install failed on, and which of its files; 0 when it didn't, or on something of the library's own (modlib_set_status).
int mod_files_failed(ModFileError *err, char name[96]);
// Frees what an install that has ended still holds. Call when modlib_set_status shows its end; harmless at any time.
void mod_files_tidy(void);

#ifdef __cplusplus
}
#endif
