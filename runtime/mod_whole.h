// All or nothing (docs/mod-all-or-nothing.md): a mod whose mod.json says "all_or_nothing": true is used whole or not
// at all, and one that names "game_versions" only on those game versions.
#pragma once
#include <stddef.h>

enum { MOD_WHOLE_OK = 0, MOD_WHOLE_VERSION = 1, MOD_WHOLE_FILES = 2, MOD_WHOLE_VARIANTS = 3 };

// Whether the mod in mods/<folder> is left out for this start: MOD_WHOLE_VERSION when its mod.json's "game_versions"
// doesn't name this game build (the versions it names in why) or is not a list of versions (why empty), MOD_WHOLE_FILES
// when it is all or nothing and one of its files doesn't fit the game's (a file patch made from another copy, a change
// of a data table or placement file the merge would leave out); the first such file and the reason in why, "(and N
// more)" after it. 0 when it is used (or has no mod.json). *later (may be NULL): 1 when a file could not be looked at
// yet (the game's archive isn't mounted); the mod is then let in until it is asked again,
// before the game opens any of the mod's files. A file that can't be looked at for a reason of the game's lets the mod
// in, with a line in the log. For runtime/romfs_mods.c's judge, under its check lock; the answer is kept for the mod's
// files as they are. An all_or_nothing that is neither true nor false is MOD_WHOLE_FILES with the reason in why, files
// or not. files 0: only mod.json is read (game_versions), and an all-or-nothing mod is let in. For readers of the
// enabled mods that ask about a mod the last rebuild of the file map didn't judge: the file look reads the mod's
// numbers (runtime/mod_ids.c), whose hand-out reads the enabled mods, so only the rebuild, which no hand-out calls,
// looks.
// MOD_WHOLE_VARIANTS, for any mod: its mod.json's "variants" can't be used (unreadable, a "when" its settings page can't
// answer at the start, a folder it doesn't have; docs/mod-settings.md, "Variants"), the reason in why. An all-or-nothing
// mod's files are looked at with each of its variants over romfs/, picked or not.
// 0 with why set: let in, but a file couldn't be told (why says which and what), and asked again at the next look.
int mod_whole_refused(const char *folder, char *why, size_t cap, int *later, int files);

// The game version as mod.json's "game_versions" writes it ("2.0.0", the build's rt_game_name); "" when the build
// doesn't know it, and game_versions then lets any version in.
const char *mod_whole_game_version(void);

// For the start notice (runtime/ui/menu.cpp): once the game is at its title screen or in the world, the enabled mods
// on but not applied (romfs_mods_not_applied: another game version, files that don't fit, variants that can't be
// used, a .wasm no library could be made of): how many, and the first's folder in first.
// The answer is 0 when there are none, or when the notice was already shown for this build and this set of mods
// (mods/mod-notice.txt, written here on the first answer that is not 0, and reset when none is left out): a player
// sees it after the game update that made a mod stop fitting, not at every start. -1 while it can't be told yet
// (before the title screen, or while a library is being made).
int mod_whole_notice(char *first, size_t cap);

// The reason a mod left out with unmet (ROMFS_MOD_VERSION, ROMFS_MOD_UNFIT, ROMFS_MOD_VARIANTS, ROMFS_MOD_BUILDING, ROMFS_MOD_UNBUILT, ROMFS_MOD_READY, ROMFS_MOD_ROOM) and why (as
// romfs_mods_unmet gives them) is not applied, in the words of the log, mods/mod-status.txt and --check-mods; 0 for
// another unmet (out untouched).
int mod_whole_reason(int unmet, const char *why, char *out, size_t cap);

// xcx.exe --check-mods: as a start does with the mods (the built-in mods put in place, numbers handed out and kept in
// the profile's mod-ids.txt), then every mod that is on and whose mod.json is all or nothing or names game versions
// judged as a start would judge it. One line per such mod on stdout; 1 when one would not be applied, 2 when none
// would but one can't be told yet (a name without its number: start the game once with it on), else 0. For a
// release check on a PC with the game: CI has no game files.
int mod_whole_check_all(void);
