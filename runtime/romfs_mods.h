// Loose RomFS mod files in place of sts.ard entries, switchable while the game runs (runtime/romfs_mods.c; the game
// side is recomp/romfs_mods.py).
#pragma once
#include <stddef.h>
#include <stdint.h>

// Called by the generated C where the archive device loads its list of declined paths (prefixes, NUL-terminated,
// ended by an empty string) for the path operation on path (a guest string): a list holding just that path when an
// enabled mod has a file for it, so the game opens rom:/<path> instead; else list unchanged.
uint64_t romfs_mod_declines(uint64_t list, uint64_t path);
// Another part of the runtime's claims on those lookups: claims(key) (the path as the lookup has it: lowercase, no
// mount) returns 1 for a path the game should open through rom:/ although no mod has it, because that part serves it
// (runtime/region_layout.c, set by runtime/regions.c when the first mod region appears; runtime/minimap_tiles.c, set
// at boot; runtime/creator_layout.c, set by creator_layout_want; runtime/collect_sheets.c, set at boot). Any number of
// parts; adding one already there does nothing.
void romfs_mods_claim_also(int (*claims)(const char *key));
// 1 in a build that has the character creator hooks: defined by gen.py in main_table.c (recomp/avatar_beard.py
// TABLE_TEXT), else romfs_mods.c's weak copy answers 0.
int avatar_beard_hooks_built(void);

// The room fs_host.c's open_file gives romfs_mod_file's path (its PATH_CAP): a data table is claimed only when the
// file served for it fits, so a claimed path is always one the open can take.
#define ROMFS_MOD_PATH_CAP 1100

// The host path of an enabled mod's file for a RomFS path ("rom:/chr/..." or "chr/..."), copied to out (may be NULL);
// 0 when none, or when the path doesn't fit in cap.
int romfs_mod_file(const char *path, char *out, size_t cap);

// The scene, from the files the game loads (runtime/mod_state.c reads it): 1 when the title screen's files (ev/title/)
// came after the world's last (gimmick/world_info.bin, map/mapcoli/; after the menu's Load the map's own gimmick files
// too); and how many times the world loaded after the title.
int romfs_mods_at_title(void);
uint32_t romfs_mods_world_loads(void);
int rt_world_loaded(void);   // 1 in the world after the title screen; 0 at the title and before either
uint32_t romfs_mods_scene(void);   // both in one read: romfs_mods_world_loads() * 2 + romfs_mods_at_title()
// A save loaded from the in-game menu: the next world files are a new load of the world, as after the title.
void romfs_mods_load_started(void);
// 1 from the menu's Load until the world's files are read again: romfs_mods_at_title is set then too, though the title
// screen does not show.
int romfs_mods_menu_loading(void);
// The enabled mods' ids as this file reads romfs-enabled.txt (valid ids, in order, without repeats; each 65 bytes),
// without those whose mod.json requires a capability that is unknown or off, or whose requires is not a list of names
// (mod_requires_unmet), and without those that number what they add (mod_strict_refused); how many.
// A generation bumped whenever the list changed or a mod was updated in place.
// ROMFS_MODS_MAX: the most mods of game files on at once. The first that many of the list count (one left out for a reason
// of its own too, so another mod's place doesn't hang on it); a mod below them is left out, ROMFS_MOD_OVER. An array of
// this many ids is 16 KB: on the heap or static in anything a thread of the game may call.
#define ROMFS_MODS_MAX 256
#define ROMFS_LIST_BYTES 32768   // of romfs-enabled.txt that are read, comments included
int romfs_mods_enabled(char (*ids)[65], int cap);
// The mods that get numbers for their names (runtime/mod_ids.c): romfs_mods_enabled's, and those left out whole (all or
// nothing, ROMFS_MOD_UNFIT, for a variant, ROMFS_MOD_VARIANTS, or for a .wasm that has no library or got it after the start,
// ROMFS_MOD_BUILDING, ROMFS_MOD_UNBUILT and ROMFS_MOD_READY, or for a co-op room, ROMFS_MOD_ROOM), so the check that refused one sees its names numbered as when it is let in, and the
// verdict doesn't change with its numbers.
int romfs_mods_numbered(char (*ids)[65], int cap);
// Whether the enabled mod id is left out, as the last rebuild of the file map decided: for its mod.json's requires
// (mod_requires_unmet's answer: 1 with the missing names in why, 2 for a requires that is not a list of names), or
// ROMFS_MOD_NUMBERED for something it adds by number or by a key written by hand (mod_strict_refused; the file and the
// fix in why); 0 loaded. A mod that rebuild did not look at is asked now.
#define ROMFS_MOD_NUMBERED 3
// ROMFS_MOD_VERSION: its mod.json's game_versions doesn't name this game build; ROMFS_MOD_UNFIT: it is all or nothing
// and a file of it doesn't fit the game's (runtime/mod_whole.c); the reason in why
#define ROMFS_MOD_VERSION 4
#define ROMFS_MOD_UNFIT 5
// ROMFS_MOD_VARIANTS: its mod.json's variants can't be used (runtime/mod_whole.c, MOD_WHOLE_VARIANTS); the reason in why
#define ROMFS_MOD_VARIANTS 6
// ROMFS_MOD_OVER: ROMFS_MODS_MAX mods are on above it; the reason in why
#define ROMFS_MOD_OVER 7
// A mod with a .wasm whose library is not there (romfs_mods_builder): being made, or it could not be, with the whole sentence in why
#define ROMFS_MOD_BUILDING 8
#define ROMFS_MOD_UNBUILT 9
// It got ready only after the game had asked, and the mod has a part that only a start reads (mod_in_play.h): letting it in now could give the
// game some of its tables and not the others. In whole from the next start.
#define ROMFS_MOD_READY 10
// It isn't for co-op, and this game is in a co-op room (mod_room.h). In once the room is over.
#define ROMFS_MOD_ROOM 11
// Who makes what a mod must have compiled before it is let in (runtime/wasm_make.h; without one, as in most tests, nobody). state: 0 for
// the mod in the folder dir, 1 being made, 2 not made, 3 made too late for this run, with why; romfs_mods_reload when that changes. again: the player switched the mod on,
// so what failed is tried once more. The others may be NULL, and are about a mod whose files the game makes ("build" in its mod.json,
// runtime/mod_make.h): off: the player switched it off, so what is being made for it stops; files: the folder that has a romfs/ of made files
// for the mod, 0 none; making and unmake: romfs_mods_making's and romfs_mods_unmake's.
typedef struct {
    int made, busy;    // the files are there and nothing is about to replace them; they are being made now
    int done, total;   // parts of them (for facial hair, heads)
    int next_start;    // turned on now, the mod comes in with the next start: this run began without the files
} RomfsMaking;
typedef struct {
    int (*state)(const char *dir, char *why, size_t cap);
    void (*again)(const char *dir);
    void (*off)(const char *dir);
    int (*files)(const char *dir, char *out, size_t cap);
    int (*making)(const char *dir, RomfsMaking *out);
    void (*unmake)(const char *dir, const char *now);
} RomfsModsBuilder;
void romfs_mods_builder(const RomfsModsBuilder *b);
// How it stands with the files the game makes for the mod, on or off: 0 for a mod without any. Reads the mod's mod.json, and looks at names on the disk.
int romfs_mods_making(const char *id, RomfsMaking *out);
// Deletes them unless another installed mod has the same made for it, stopping what makes them first (up to some seconds): for a mod that is
// removed, once it is off and its folder was renamed to now.
void romfs_mods_unmake(const char *id, const char *now);
// The unmet answer for runtime/mod_whole.c's verdict (MOD_WHOLE_VERSION 1, MOD_WHOLE_FILES 2, MOD_WHOLE_VARIANTS 3).
static inline int romfs_mods_unmet_of(int whole) {
    return whole == 1 ? ROMFS_MOD_VERSION : whole == 2 ? ROMFS_MOD_UNFIT : whole == 3 ? ROMFS_MOD_VARIANTS : 0;
}
// 1 for a mod that is on and "not applied" (red in the Mods tab, in the start notice): another game version, all or
// nothing and not all of it fits, variants that can't be used, or a .wasm no library could be made of. Other unmet answers are "left out".
static inline int romfs_mods_not_applied(int unmet) {
    return unmet == ROMFS_MOD_VERSION || unmet == ROMFS_MOD_UNFIT || unmet == ROMFS_MOD_VARIANTS ||
           unmet == ROMFS_MOD_UNBUILT;
}
#define ROMFS_MOD_WHY 600   // room for the longest why
int romfs_mods_unmet(const char *id, char *why, size_t cap);
uint32_t romfs_mods_generation(void);
// 1 when romfs_mods_unmet and romfs_mods_enabled answer for the mods as the last switch or update (romfs_mods_set, romfs_mods_reload) left
// them; until then it looks at them itself, unless another thread is.
int romfs_mods_settled(void);
// The region set numbers the enabled mods' files use as they are (a romfs/gimmick/<number>/ folder, MOD_SET_FIRST to
// MOD_SET_GIVEN_LAST of runtime/mod_ids.h), each once, up to cap into out; how many. The hand-out gives them to no
// set's name.
int romfs_mods_set_folders(uint32_t *out, int cap);
// The mods folder (XCX_MOD_DIR, else "mods" beside xcx.exe); NULL when there is none.
const char *romfs_mods_dir(void);
// Rebuilds the file map at the next lookup, for a mod whose files changed (an update) while its id stayed listed.
void romfs_mods_reload(void);
// Turns a mod on or off; 1 when the list was written. A mod turned off and on again while the game runs goes back
// where it was; any other goes last in romfs-enabled.txt, at the lowest priority. The game picks the change up within
// CHECK_MS of romfs_mods.c.
int romfs_mods_set(const char *id, int on);
// A list of the mods folder, as text (free it); NULL when it is missing or empty, or, with *bad, there but not to be read: then it is not
// written anew.
char *romfs_mods_list_text(const char *path, uint64_t *size, int *bad);
// Looks at every mod file of the data tables the game read, once for all of them, for romfs_mods_tables_changed,
// romfs_mod_changed and romfs_mods_premerge_state, which compare what was looked at last. The Mods tab calls it at each
// refresh; otherwise mod files are looked at only at start-up, after a list change or an update, and by a merge made
// ahead, so with the menu closed and nothing changing none is touched.
void romfs_mods_check_files(void);
// 1 when romfs-enabled.txt is no longer as it was when the game read its data tables (romfs_mods_tables_changed can
// also be 1 for an updated mod with the list unchanged).
int romfs_mods_list_changed(void);
// A mod's place in the list the game started with, 0 the top; -1 when it wasn't on then (or no list was read yet).
int romfs_mods_start_rank(const char *id);
// 0 when the game is at the title screen (it loaded the title's scene, at boot or after Return to Title, and no world
// since), else 1: in the world (a save, or a new game) or not known, from the files it asks the archive for
// (romfs_mod_declines). Restart now asks first unless the game is known to be at the title: if the
// guess from file names is ever wrong, it asks once too often rather than skipping the question in the world.
int romfs_game_in_world(void);
// How mod id's data tables differ from what the game read at start-up: 1 its files were updated since (sizes or
// times, as last looked at: romfs_mods_check_files), 2 it was turned on since, 0 neither (or it has none). For the mark
// on its Mod priority row.
int romfs_mod_changed(const char *id);
// A chart's files (runtime/far_zone.c) as the file map has them, case folded as every mod file is: per loaded mod with
// any, highest priority first, its zone/chart.json (NULL: none) and its zone/chart/<any>.json paint files in key order,
// up to cap mods (ROMFS_MODS_MAX takes them all). The mods are the loaded ones only while romfs-enabled.txt is as it
// was when the game read its data tables (or before it read one): -2 when it is not, -1 out of memory, else how many.
// Free with romfs_mods_chart_free.
typedef struct {
    char id[65];
    char *manifest;
    char **paint;
    int npaint;
} RomfsChartMod;
int romfs_mods_chart(RomfsChartMod *out, int cap);
void romfs_mods_chart_free(RomfsChartMod *m, int n);
// Writes romfs-enabled.txt back as it was when the game read its data tables; 1 when written.
int romfs_mods_restore_list(void);
// 1 when the mods that data tables the game read at start-up would be made from (which mods, in which order, and
// their files' sizes and times, as last looked at: romfs_mods_check_files) are no longer the ones they were made from:
// the game reads those tables only once, so it needs a restart.
int romfs_mods_tables_changed(void);
// Merges the data tables the game read at start-up from the mods as they are now, on a thread of its own, so the next
// start finds them made (bdat_merge_prepare); romfs_mods_next does it when it is time. 1 when it started; 0 when one is running
// or the game has read no data table yet.
int romfs_mods_premerge(void);
// 0: no merge made ahead for the mods as they are now; 1: one running; 2: made for them (what it said:
// bdat_merge_next_status, bdat_merge_next_mod_tag).
int romfs_mods_premerge_state(void);
// For the mod catalog, what the next start's data tables will be: as this run's (SAME: bdat_merge_overlaps holds), made
// ahead (MADE: bdat_merge_next_overlaps), not known yet (CHECKING), or not to be known in this run, one without mods (LATER). A change of the list, a mod's files, a version that waits or a
// next-start setting leads to one merge ahead once nothing has changed for a moment, on a thread of its own, below normal priority.
// Asked over and over by a worker thread while the catalog is open (it may read the mods' settings), never by the menu's.
enum { ROMFS_NEXT_SAME, ROMFS_NEXT_CHECKING, ROMFS_NEXT_MADE, ROMFS_NEXT_LATER };
int romfs_mods_next(void);
// With MADE: 1 for a mod that merge says nothing of, as its version that waits, or its variants for the next start, can't be judged yet.
int romfs_mods_next_unknown(const char *id);
// What the next start would say of the mod in folder (below the mods folder), such as a version that isn't in its place yet: 0 loaded, else
// a ROMFS_MOD_* or romfs_mods_unmet's 1 or 2, with the reason in why. *later: 1 when a file it had to look at can't be read now, so 0 is
// no answer. A .wasm without its library counts as loaded, as the start makes that. Any thread but the menu's: it reads the mod's data files.
int romfs_mods_would(const char *folder, char *why, size_t cap, int *later);
// Whether the loaded mod id has files of data tables. Any thread.
int romfs_mods_in_tables(const char *id);
// The versions that wait for the next start (runtime/mod_library.c, from mod_journal.h): each mod's id, the folder below
// the mods folder it waits in and a number for which copy it is, up to cap into out (NULL: none); the count. *stamp (may
// be NULL): another number whenever what waits changed, cheap to ask. Set once, before the catalog is used.
#define ROMFS_MODS_WAITS 512
typedef struct { char id[65], folder[96]; uint64_t mark; } RomfsModsWait;
typedef int (*RomfsModsWaits)(RomfsModsWait *out, int cap, uint64_t *stamp);
void romfs_mods_next_waits(RomfsModsWaits fn);
// The ids of romfs-enabled.txt in order, the top (winning) mod first, into ids; the count. All of them, those left out
// (romfs_mods_unmet) too (the Mods tab lists those, saying why): what is loaded is romfs_mods_enabled.
int romfs_mods_priority(char (*ids)[65], int cap);
// Moves the mod to place (0 = the top) of what romfs_mods_priority lists, past the end = the last, in one write: the others
// keep their order between them, and comments their lines. 1 when the list was written, 0 when it could not be (the log says
// why), -1 when there was nothing to move (the mod is no longer listed, or there already). Files follow the new order the next
// time the game loads them, as with romfs_mods_set; the game reads its data tables at start-up, so a new order for those applies
// at the next start.
int romfs_mods_move_to(const char *id, int place);
// Puts the listed mods in the order of ids (the top, winning one first), in the lines they take up between them: a mod
// that ids doesn't name stays where it is, and so do comments; an id that is not listed is passed over. 1 when the list
// was written, 0 when it could not be, -1 when it was in that order already. When it takes effect: as romfs_mods_move_to.
int romfs_mods_set_order(const char (*ids)[65], int n);
