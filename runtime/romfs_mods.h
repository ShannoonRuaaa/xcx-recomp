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
// 1 in a build that has the Mustache and Beard hooks: defined by gen.py in main_table.c (recomp/avatar_beard.py
// TABLE_TEXT), else romfs_mods.c's weak copy answers 0 and a facial hair head mod's files are left to the game.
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
// The enabled mods' ids as this file reads romfs-enabled.txt (valid ids, in order, without repeats; each 65 bytes),
// without those whose mod.json requires a capability that is unknown or off, or whose requires is not a list of names
// (mod_requires_unmet), and without those that number what they add (mod_strict_refused); how many.
// A generation bumped whenever the list changed or a mod was updated in place.
#define ROMFS_MODS_MAX 32
int romfs_mods_enabled(char (*ids)[65], int cap);
// The mods that get numbers for their names (runtime/mod_ids.c): romfs_mods_enabled's, and those left out whole (all or
// nothing, ROMFS_MOD_UNFIT), so the check that refused one sees its names numbered as when it is let in, and the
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
#define ROMFS_MOD_WHY 600   // room for the longest why
int romfs_mods_unmet(const char *id, char *why, size_t cap);
uint32_t romfs_mods_generation(void);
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
// Looks at every mod file of the data tables the game read, once for all of them, for romfs_mods_tables_changed,
// romfs_mod_changed and romfs_mods_premerge_state, which compare what was looked at last. The Mods tab calls it at each
// refresh; otherwise mod files are looked at only at start-up, after a list change or an update, and by a merge made
// ahead, so with the menu closed and nothing changing none is touched.
void romfs_mods_check_files(void);
// 1 when romfs-enabled.txt is no longer as it was when the game read its data tables (romfs_mods_tables_changed can
// also be 1 for an updated mod with the list unchanged).
int romfs_mods_list_changed(void);
// 0 when the game is at the title screen (it loaded the title's scene, at boot or after Return to Title, and no world
// since), else 1: in the world (a save, or a new game) or not known, from the files it asks the archive for
// (romfs_mod_declines). Restart now in the Mods tab asks first unless the game is known to be at the title: if the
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
// the game reads those tables only at start-up, so it needs a restart.
int romfs_mods_tables_changed(void);
// Merges the data tables the game read at start-up from the mods as they are now, on a thread of its own, so the next
// start finds them made (bdat_merge_prepare; the F1 Mods tab's Merge now). 1 when it started; 0 when one is running
// or the game has read no data table yet.
int romfs_mods_premerge(void);
// 0: no merge made ahead for the mods as they are now; 1: one running; 2: made for them (what it said:
// bdat_merge_next_status, bdat_merge_next_mod_tag).
int romfs_mods_premerge_state(void);
// The Mods tab's "merge automatically" (xcx.ini bdat_merge_auto): with it on, a list that stays changed for
// AUTO_MS (romfs_mods.c) is merged ahead as by romfs_mods_premerge, without Merge now. Set saves xcx.ini.
int romfs_mods_auto_merge(void);
void romfs_mods_set_auto_merge(int on);
// The ids of romfs-enabled.txt in order, the top (winning) mod first, into ids; the count. All of them, those left out
// (romfs_mods_unmet) too (the Mods tab lists those, saying why): what is loaded is romfs_mods_enabled.
int romfs_mods_priority(char (*ids)[65], int cap);
// Swaps the mod with the one above it (up) or below it in romfs-enabled.txt; 1 when the list was written, 0 when it
// could not be (the log says why), -1 when there was nothing to move (the mod is no longer listed, or no mod is on
// beyond it). Files follow
// the new order the next time the game loads them, as with romfs_mods_set; the game reads its data tables at
// start-up, so a new order for those applies at the next start.
int romfs_mods_move(const char *id, int up);
