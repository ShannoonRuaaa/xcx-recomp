#pragma once
// Built-in mods (runtime/builtin_mods.c, docs/builtin-mods.md): the mods shipped inside xcx.exe.

// Puts the built-in mods' files in the mods folder as this build has them; a first install turns a part on only when
// its library.ini says default = on. At start-up, before any game-file mod is read (Lua mods are read earlier).
void builtin_mods_install(void);

// Whether mod id comes with XCX Recomp, in xcx.exe or as a folder XCX Setup installs (builtin_mods_moved): it can be turned
// off, never removed (the F1 Mods tab and runtime/mod_library.c).
int builtin_mods_ships(const char *id);

// Whether the folder mods/<id> is that mod: one xcx.exe installs, or one XCX Setup installs whose library.ini says
// builtin = 1 (installer/mod_folders.py, says_builtin). Somebody else's mod under one of our ids is an ordinary mod: nothing is
// taken over to it, and it can be removed. Reads the file: once a scan, not once a frame.
int builtin_mods_ours(const char *id);

// ---- our mods as folders that XCX Setup installs (docs/mod-folders.md)
// builtin_mods.c has one short list of our mods' ids, each with a mark. The mark is the one switch that moves a feature:
// - not marked: the feature still reads xcx.ini. A folder of its id does nothing: no line in the Mods tab, no copy of the
//   old settings (mod_carry.h);
// - marked: the folder is the mod. Its page and switch come from there, and the feature's code asks mod_switch.h.
int builtin_mods_moved(const char *id);     // on the list and marked
int builtin_mods_waiting(const char *id);   // on the list, not marked, and xcx.exe doesn't install it either
// How many marked mods have no folder in the mods folder (XCX Setup puts them back). A look at the disk for each: not per frame.
int builtin_mods_missing(void);
const char *builtin_mods_moved_at(int i);   // the i-th marked id, NULL past the last
// On the list as one of the catalog's own collection "TechnoOerba's Core Experience" (mod_catalog_collections.c).
int builtin_mods_core(const char *id);

// Whether our mod id has game files (under romfs/). Those are read at start-up; a mod without any only switches a feature
// of the runtime, which follows the switch at once.
int builtin_mods_game_files(const char *id);

// The bytes this build ships for the file path below built-in mod id (for example "mod.json"): 1 with *data and *size
// set, 0 when it ships no such file. The list of mods reads a built-in's card from here, not from mods/<id>/, which a
// linked mods folder (test instances share Game\mods) never brings up to date.
#include <stddef.h>
int builtin_mods_file(const char *id, const char *path, const unsigned char **data, size_t *size);
