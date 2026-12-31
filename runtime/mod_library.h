// The mod library in the F1 menu's Mods tab: the library's index (github.com/jmars125/xcx-recomp-mods) joined with
// the mods in the mods folder, and installs, updates, removals and on/off switches, the same operations as XCX
// Setup's Mods window (installer/mods.py), on a worker thread.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define MODLIB_ROWS 512   // the 64 Lua mods that may run (MOD_LIMIT), the game-file mods and the library's others
#define MODLIB_NOTES 16
#define MODLIB_VERSION 32   // bytes of a version, with its 0

// A line on a folder of the mods folder put there by hand: moved to the layout the game reads, or not read and why.
enum {
    MODLIB_NOTE_ARCHIVE,       // name: a .zip or .rar, which is no mod until it is installed
    MODLIB_NOTE_NAME,          // a script or data mod whose folder name can't be an id
    MODLIB_NOTE_NO_MOD,        // no romfs folder, mod.json or mod.ini in it
    MODLIB_NOTE_TWO_ROMFS,
    MODLIB_NOTE_OTHER_GAME,    // more: the title ID
    MODLIB_NOTE_NOT_MOVED,     // more: "error <n>"
    MODLIB_NOTE_MOVED,         // more: the mod's id
    MODLIB_NOTE_SCRIPTS_LIMIT  // name: the script mods past the most that run, more: that number
};
typedef struct {
    char text[300];           // English, for the log
    int error;                // not read
    int kind;                 // MODLIB_NOTE_*, with name and more: for a text in the menu's language
    char name[240], more[72];
} ModLibNote;

// A picture of the library's own (index-4.json, "pictures"): its address, at most 256 bytes, and what the file must be.
typedef struct {
    char url[257];            // empty: none
    char sha256[65];
    uint64_t size;
} ModLibPicture;

typedef struct {
    char id[65];
    char kind[8];             // "romfs" (game files) or "lua"
    char name[96];
    char author[64];
    char description[400];
    char notes[600];
    char homepage[200];
    char version[MODLIB_VERSION];         // the library's version; empty when the mod is not in the library
    char have_version[MODLIB_VERSION];    // the installed copy's version (library.ini's, else its own mod.json's or mod.ini's); empty when
                                          // it has none or is not installed
    uint64_t size;            // bytes of the download (its zip, or a hosted mod's files together)
    int in_library, installed, enabled;
    int update;               // the library's version is newer than the installed copy's (mod_library.c, "versions"), and than one that waits
    // A part of a library entry that comes in parts (installer/mods.py, install_part): the entry's id and its name,
    // from library.ini. The Mods tab lists an entry's parts together under one row that opens.
    char group[65];
    char group_name[96];
    // The part's own key in its entry, and the keys of the parts it already holds, comma separated (library.ini).
    char part[65];
    char includes[400];
    // Comes with this build (builtin_mods_ours, runtime/builtin_mods.c): it can't be downloaded again, so it can
    // be turned off but not removed.
    int builtin;
    int no_files;   // changes no game files (settings, rules or collections alone, no romfs folder), though its kind is "romfs"
    // A Lua mod turned on past the MOD_LIMIT the game runs (mod_library.c, mark_over_limit_locked): it stays off.
    int over_limit;
    // The mod's own description from its library.ini, in Simplified Chinese (description.zh-Hans);
    // description above holds the library's text, else library.ini's description.
    char description_zh_hans[800];   // wider: CJK takes three bytes a letter
    // library.ini's "source": the page it came from (a Nexus Mods or GameBanana URL), "library", "folder", "zip", "local"...
    char source[200];
    // An entry this list can't install itself (downloaded from its own page, or in parts): listed with its homepage, never
    // installed.
    int manual;
    int page_update;          // installed from its own page, and the library's list says there is a newer version there
    // An entry in parts: its parts' names, ", " between, as the index spells them (empty otherwise).
    char part_names[400];
    // The entry's pictures (index-4.json, "pictures"), in the library's own repository: a cover and up to 8 more.
    // Empty / 0 when the entry has none.
    ModLibPicture cover;
    ModLibPicture gallery[8];
    int gallery_count;
    // What the entry needs that this game doesn't have (index-4.json, "needs": a capability, mod_state.h; "install": a way
    // to install it this build doesn't know). Empty when it can be installed; listed either way, never installed.
    char unmet[64];
    // Mods that change places at the next start, and the version before (mod_journal.h).
    int waits;                             // MODLIB_WAITS_*: another version takes its place at the next start
    char wait_version[MODLIB_VERSION];     // ... this one; may be empty
    int kept;                              // the version before is here (modlib_back); not while it waits to come back
    char kept_version[MODLIB_VERSION];     // ... this one; may be empty
    int same_mod;   // modlib_install_files only: the player said it is the mod in its place, under another name
} ModLibRow;
enum { MODLIB_WAITS_NOT, MODLIB_WAITS_UPDATE, MODLIB_WAITS_BACK };

enum { MODLIB_IDLE, MODLIB_LOADING, MODLIB_WORKING };
// The author the project's own example mods name (the library's `hello`): the Credits tab doesn't thank them.
#define MODLIB_EXAMPLES_AUTHOR "XCX Recomp"

typedef struct {
    int count;
    ModLibRow rows[MODLIB_ROWS];
    int state;                // MODLIB_*
    char job[65];             // the mod the running job works on
    uint64_t done, total;     // download progress of the running job
    char message[400];        // the last job's outcome; English reasons
    int message_error;
    int index_ok;             // the library was read
    int nnotes;               // lines on the folders put in mods/ by hand, from the last reading of the library
    ModLibNote notes[MODLIB_NOTES];
    int hidden;               // library entries and installed mods past the MODLIB_ROWS the list holds: not listed
    uint64_t generation;      // changes whenever the view does
} ModLibView;

// The current view, into a zeroed one or the one from the last call, which is left as it is when nothing changed since. The first
// call starts reading the library.
void modlib_snapshot(ModLibView *v);
// The view's notes alone, for a window that shows them every frame: copied (up to MODLIB_NOTES) only when the view changed
// since *generation, which is set. Returns whether they were.
int modlib_notes(ModLibNote *out, int *n, uint64_t *generation);
// The running job and the outcome of the last one, without copying the rows. last_id: the mod the last install, update or
// removal was for, last_outcome a MODLIB_DONE_*, last_message the English reason (as ModLibView.message).
enum { MODLIB_DONE_NONE, MODLIB_DONE_INSTALLED, MODLIB_DONE_UPDATED, MODLIB_DONE_REMOVED, MODLIB_DONE_FAILED,
       MODLIB_DONE_ASKED };   // no failure: the install waits for the player's answer about the folder in its place
// Why the job of last_id failed, for a text in the menu's language (last_message is the English one). NONE unless
// last_outcome is MODLIB_DONE_FAILED, and from the start of the next install, update or removal. Switching a mod or reading
// the list never changes it.
enum {
    MODLIB_WHY_NONE = 0,
    MODLIB_WHY_OFFLINE,        // no connection, or the server doesn't answer or answers with an error
    MODLIB_WHY_CHECKSUM,       // the download is not the file the list says
    MODLIB_WHY_SPACE,          // the disk is full
    MODLIB_WHY_IN_USE,         // the game or another program holds the mod's files
    MODLIB_WHY_NEEDS_GAME,     // needs a newer XCX Recomp or another version of the game
    MODLIB_WHY_NOT_LISTED,     // not (any more) in the library
    MODLIB_WHY_OTHER_SITE,     // downloaded from its own page
    MODLIB_WHY_LIST_TOO_NEW,   // index_reason only: a list format this build doesn't know; reading it again can't help
    MODLIB_WHY_KEPT_YOURS,     // the player kept a folder that was put there by hand or changed
    MODLIB_WHY_SAME_ID,        // the player kept another mod that has this id
    MODLIB_WHY_BAD_FILE,       // the download is the listed file, but it can't be unpacked or is refused
    MODLIB_WHY_CANT_WRITE,     // the mods folder can't be written, with room on the disk and nothing known to hold the files
    MODLIB_WHY_LUA_LIMIT,      // modlib_refusal only: as many Lua mods as can run are on already
    MODLIB_WHY_OTHER,
    MODLIB_WHY_STOPPED,        // the player canceled it (modlib_stop)
    MODLIB_WHY_FILES_LIMIT,    // modlib_refusal only: as many mods of game files as the game loads are on already
    MODLIB_WHY_COOP_ROOM,      // modlib_refusal only: it isn't for co-op, and this game is in a room or about to be (mod_room.h)
    MODLIB_WHY_SCRIPT          // the listed zip runs a script, a drawing or a page, which only the library's own files bring
};
// What a job does. UPDATE: a copy of this mod was installed when the job started, whatever its version. INSTALL: none was, also when
// another mod's folder has its id. REMOVE: modlib_remove_group too.
enum { MODLIB_JOB_NONE = 0, MODLIB_JOB_INSTALL, MODLIB_JOB_UPDATE, MODLIB_JOB_REMOVE };
typedef struct {
    int state;                // MODLIB_*
    char job[65];
    int job_kind;             // the running job's MODLIB_JOB_*; NONE when none runs, and while only the list is read
    uint64_t done, total;
    int index_ok;
    char last_id[65];
    int last_outcome;
    int last_kind;            // MODLIB_JOB_* of the job last_id and last_outcome are about, also when it failed or asked. NONE from the
                              // start of the next one, as last_reason; switching a mod or reading the list never changes it
    char last_message[400];
    int last_reason;          // MODLIB_WHY_*
    int index_reason;         // why the list could not be read the last time: MODLIB_WHY_OFFLINE, _LIST_TOO_NEW or _OTHER; else _NONE
    uint64_t generation;
} ModLibStatus;
void modlib_status(ModLibStatus *s);
// Reads the library again (a no-op while a job runs).
void modlib_refresh(void);
// The library's mod authors, for the F1 menu's Credits tab: every library entry (also those only XCX Setup installs) but
// the project's own examples, in the library's order, read once per run on a thread of their own (no library job, no mods
// folder). Copies the list into *out when it changed since out->generation (start from a zeroed struct); the first call
// starts reading it.
#define MODLIB_AUTHORS 64
typedef struct { char author[64], name[96]; } ModLibAuthor;
typedef struct {
    int state;                // 0 while read, 1 read, -1 the library could not be reached (asked again 30 s later)
    int count;
    ModLibAuthor rows[MODLIB_AUTHORS];
    uint64_t generation;
} ModLibAuthors;
void modlib_authors(ModLibAuthors *out);
// The page of a library entry, a mod.json-shaped object (index-4.json, "about"), into out; 0 when it has none or it
// does not fit in cap. 65537 bytes hold any.
int modlib_page(const char *id, char *out, size_t cap);
// One file of a mod the library hosts itself, by its name there ("CHANGELOG.md"); 0 when the entry has none. Where it is, and what it
// has to be once fetched.
typedef struct { char url[600], sha256[65]; uint64_t size; } ModLibFile;
int modlib_file(const char *id, const char *name, ModLibFile *out);
// The mods an entry needs by the list's "requires" (a hosted Lua mod's, from its mod.ini), as lines of a mod.ini
// ("requires=<id>"); 0 when it names none.
#define MODLIB_REQUIRES_CAP 1300
int modlib_requires(const char *id, char out[MODLIB_REQUIRES_CAP]);
// Installs or updates a library mod; a mod that was on stays on, a new one starts off. The new version of one that runs in this start
// takes its place at the next one (ModLibRow.waits), in modlib_install_set and modlib_install_files too; so does one that isn't for co-op, of a
// mod that is on, while this game is in a room (mod_room.h). It stops at a question (modlib_ask)
// when the folder in its place may be somebody's only copy.
void modlib_install(const char *id);
// A mod and what it needs in one install: ids, what is needed first, the mod that was asked for last. Every folder that may be
// somebody's only copy is asked about before anything is downloaded, everything is downloaded before anything is placed, and all of
// it is placed or none. The question (modlib_ask) holds the whole set: modlib_answer(1) goes on with it, 0 ends it. After a failure
// the finished downloads stay for another call with the same ids, until modlib_stop or another install. The mods arrive as
// modlib_install's do. Its serial when it started; 0 when the library is busy (call again later) or the ids are no set.
#define MODLIB_SET_MAX 32
enum { MODLIB_SET_NONE, MODLIB_SET_RUNNING, MODLIB_SET_ASKED, MODLIB_SET_DONE, MODLIB_SET_FAILED, MODLIB_SET_STOPPED };
typedef struct {
    int serial;               // the call of modlib_install_set it came from; 0 for modlib_install's
    int state;                // MODLIB_SET_* of the install under way, or of the last one (modlib_install's too)
    int at, n;                // the mod it is at or failed at, from 0, of how many
    char id[65];              // that mod
    uint64_t done, total;     // its download
    int ready;                // how many are downloaded and checked
    int why;                  // MODLIB_WHY_* when it failed
    int stays;                // ... mods of it that are in the folder all the same: they could not be moved back
    char message[400];        // ... in English
} ModLibSetStatus;
int modlib_install_set(const char (*ids)[65], int n);
// The same for mods whose files the caller has, with no library entry and no download: the questions, all or none, what becomes of
// the copy in their place, Cancel and modlib_set_status are the set's. fill puts the files of mod i into its staged folder,
// which is there and empty (romfs/ and the rest, no library.ini); NULL, or in English why it couldn't, with *why a MODLIB_WHY_*.
// It runs on the library's thread, once for each mod, in order; it should look at modlib_stopping, and say how far it is with
// modlib_progress. After a failure nothing is kept.
// A row needs id, kind ("romfs" or "lua") and name, and may have author, version, size (what it takes on the disk), homepage,
// else source, and for a part of an entry group, group_name, part and includes; the rest is ignored. rows are copied. ctx has
// to last until modlib_set_status shows this serial as DONE, FAILED or STOPPED, or another one. 0 also for a row that is no mod's.
typedef const char *(*ModLibFill)(void *ctx, int i, const char *staged, int *why);
int modlib_install_files(const ModLibRow *rows, int n, ModLibFill fill, void *ctx);
// The files the player downloads from a mod's own page ("download": "manual"), as the list has them: what each must be, and the row it
// installs as with modlib_install_files, a part as "<entry>.<part>". None for an entry with a part that is incomplete, or with more than
// MODLIB_LISTED of them.
typedef struct {
    ModLibRow row;            // size: the file's. description: a part's own, empty when it has none. unmet: it needs what this game doesn't have
    char sha256[65];          // lowercase
    char file[160];           // its name on the page; may be empty
    char page[400];           // where it is; empty for an address that doesn't fit
    int game_files;           // only a part of the mod, whose other files are in the library: it is installed from there
} ModLibListed;               // a few KB each: an array of them on the heap
#define MODLIB_LISTED 32
// Those of the mod id (NULL: of every mod) with exactly this size (0: any), at most cap; the count. With a size, which is a file's that is
// here, also the one archive of a mod the game downloads itself (no file or page): it can come from a browser too.
int modlib_listed(const char *id, uint64_t size, ModLibListed *out, int cap);
int modlib_stopping(void);                             // in fill: Cancel was pressed
void modlib_progress(uint64_t done, uint64_t total);   // in fill: of this mod
void modlib_set_status(ModLibSetStatus *s);
// Cancels the install with this serial, never another one: a download stops, a question or a failure is given up, and what was
// downloaded goes. It ends STOPPED, also when it was about to ask or had just failed; only one whose mods are being placed, which
// takes a moment, may still end DONE.
void modlib_stop(int serial);
// Why a folder is not replaced without a yes: another mod has the id; it was put there by hand; its files changed after
// their install; it was installed before installs kept a record of their files, so nobody can tell.
enum { MODLIB_ASK_NONE, MODLIB_ASK_OTHER, MODLIB_ASK_HAND, MODLIB_ASK_CHANGED, MODLIB_ASK_UNKNOWN };
typedef struct {
    int why;                  // MODLIB_ASK_*
    char id[65];
    char name[96], version[MODLIB_VERSION];   // the library's mod
    char old_name[96], old_author[64], old_version[MODLIB_VERSION];   // the folder's: the id for a name nobody gave, else empty
} ModLibAsk;
// The question the last install left; 0 when there is none. modlib_answer(1) replaces the folder, which is kept in
// mods/.previous, modlib_answer(0) leaves it. Another job drops the question. The Mods tab asks it.
int modlib_ask(ModLibAsk *q);
void modlib_answer(int replace);
// The mod goes back to the version before (ModLibRow.kept), and the one it has now becomes that: again goes forward. At once when the mod
// doesn't run in this start, else at the next one. Its settings and its switch stay. The outcome is an update's (modlib_status).
void modlib_back(const char *id);
// What the mod waits for (ModLibRow.waits) doesn't happen, nor for those that would change with it.
void modlib_unwait(const char *id);
// mods/<id> has become another version (back: the one kept from before): the lists of what is on follow its form, and a mod that went back
// is noted for modlib_quiet_refuses. main.c, before anything reads the mods.
void modlib_placed(const char *id, int back);
// Whether mods/<id> was put there by hand or changed since its install, so that a change of versions keeps it (mod_journal.h, own).
int modlib_changed_copy(const char *id);
// Whether the version an install left in the folder dir is whole (mod_journal_whole): 1, 0, or -1 when a file can't be read now. Reads
// all of it.
int modlib_version_whole(const char *dir);
// An install or a removal that was cut off: a copy it moved out of the way goes back to its place, and the lists of the mods that are
// on fit what is there. What it left over is deleted when the library is first read. At start-up, before anything reads the mods; does
// nothing in the second player's copy of the game.
void modlib_put_back(void);
// Turns the mod off and deletes its folder, and the version before (not a built-in mod: those are only turned off).
void modlib_remove(const char *id);
// The same for every installed part of a library entry in parts (library.ini group), in one job: the catalog shows
// such an entry as one mod.
void modlib_remove_group(const char *group);
// Mods switch while the game runs, but for those with parts that a start sets up (mod_in_play.h).
// 1: the mod is now as asked (also when it already was). 0: refused or not written, and left as it was: no such mod, one
// mod too many, a list of mods that can't be written, or a mod that isn't for co-op while this game is in a room. Every switch of the
// player's goes through here.
int modlib_set_enabled(const char *id, int on);
// Why the last modlib_set_enabled on this thread that was refused left the mod as it was: MODLIB_WHY_CANT_WRITE,
// _LUA_LIMIT, _FILES_LIMIT, _COOP_ROOM, or _NONE when it is not known (no such mod). Read once: a second read gives _NONE.
int modlib_refusal(void);
// Reads the lists again for which installed mods are on, after another part of the game rewrote one (the Mods tab's
// Revert to the start-up list).
void modlib_reread_enabled(void);
// fn is called after a change of which mods are on, or of an installed one's files, is in the mods folder: on the
// library's thread, or on the caller's of modlib_reread_enabled.
void modlib_on_switch(void (*fn)(void));
// Updates by themselves (mod_auto_update.c, docs/mod-catalog-code.md "Updates by themselves"), on a thread of their own. They are no job:
// modlib_status, the view's state and its messages say nothing of them, and a job of the player's stops them and goes first. The others
// only between _begin (0: a job runs, or a question is open) and _end. Texts are English, for the log; NULL: all is well.
// may: asked before each request, at each block of one and between the steps; 0 stops them as well. Any thread.
int modlib_quiet_begin(int (*may)(void));
void modlib_quiet_end(void);
int modlib_quiet_stopped(void);                    // a job waits, or may said no: give everything back at once
// Looks at the mods folder and, with a mod in it that isn't ours (*any), at the library's list, unless this run has read it already.
const char *modlib_quiet_look(int *any);
int modlib_quiet_rows(ModLibRow **out);            // a copy of the rows (free it); the count
// Why the update of id is the player's to ask for, as far as the list and the folder say. Reads the mod's files.
const char *modlib_quiet_refuses(const char *id);
int modlib_quiet_files(const char *id, char out[65]);   // a hash that changes when the list has other files for id; 0: not listed
// Downloads the listed version into dir with every check of an install. It stays there until _wait or _drop.
const char *modlib_quiet_fetch(const char *id, char dir[4200]);
#define MODLIB_NAMES_PROGRAM "its mod.json names a script, a drawing or a page, which can't be installed from a zip"   // so it says until the version changes, as MOD_ZIP_SCRIPT (mod_zip.h)
// Every file that is not the same in mods/<id> (before) and in the version fetched (after). 0: not all of them could be read.
int modlib_quiet_compare(const char *id, void (*see)(const char *rel, int before, int after, void *ctx), void *ctx);
int modlib_quiet_wait(const char (*ids)[65], int n);    // these fetched versions take their places together at the next start; 1 done
void modlib_quiet_drop(const char *id);
void modlib_quiet_unwait(const char *id);               // what waits since then, its whole group, doesn't happen after all
int modlib_quiet_on(ModLibRow *row, int n);             // enabled of these rows as the lists say now; 0: they can't be read
