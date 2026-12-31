// Settings pages that data mods declare in their mod.json ("settings", docs/mod-settings.md), for every installed mod,
// on or off: read on first use (runtime/mod_page.c checks them), read again when the Mods tab shows the mod and its
// mod.json changed, values kept in mod-settings/<folder>.ini as a Lua mod's are (runtime/mod_settings.c).
#pragma once
#include "mod_settings.h"
#include <stddef.h>

// Mods looked at for a page, on or off, with one or not; a mod past them has none, and the log says so. The pages of
// every game-file mod that can be on (ROMFS_MODS_MAX) and of the installed ones that are off fit. A page takes about
// 15 KB, a mod without one under 200 bytes.
#define MOD_DATA_PAGES 1024

// The page of the mod in mods/<folder>: 1 copied into *out, 0 the mod has none, -1 its page is refused (out->diagnostic
// says why; out->id is set). For the Mods tab: rereads mod.json when it last looked over a second ago.
int mod_data_page(const char *folder, ModView *out);
// The Mods tab sets a field. done 1: the change is finished (a box ticked, an option picked, a slider let go) and is
// saved now; done 0: a slider still moving, kept and saved when a done change comes, or by mod_data_page a second
// after the last change. 0 when there is no such page or field, or the value is out of its range.
int mod_data_page_set(const char *folder, const char *field, int value, int done);
// Another number after each change of any page or value: a caller that keeps values reads them again then.
uint32_t mod_data_pages_version(void);
// Saves every change not saved yet: the menu calls it when the Mods tab is not shown (a slider held while the tab
// changed or the menu closed is never let go).
void mod_data_pages_flush(void);
// The files of the values were written by somebody else (the safe start puts settings back): every page takes them from there, or its
// next save would write the old values over them. A next-start field still keeps the value it started with.
void mod_data_pages_reread(void);
// A field's value as the mod reads it: a next-start field keeps the value it had when the page was first read in this
// run. type is MOD_BOOL, MOD_INTEGER or MOD_ENUM; option (cap bytes) gets an enum's option id. 1 found, 0 no such
// page or field. Reads mod.json only the first time (then the Mods tab keeps it current).
int mod_data_page_value(const char *folder, const char *field, int *type, int *value, char *option, size_t cap);
// 1 when the mod in mods/<folder> declares a page in its mod.json (refused or not): a Lua mod's own register is then
// refused (runtime/mod_runtime.c).
int mod_data_page_declared(const char *folder);
// Makes these pages the Lua runtime's view of mod.json pages (mod_page_hooks) and the source of mod.json's
// "@setting:" options (mod_state_setting_source), and of variants and "@setting:" table values (mod_state_page_source);
// main.c calls it before the mods start.
void mod_data_pages_install(void);
// The mods folder (tests; the game uses romfs_mods_dir()).
void mod_data_pages_root(const char *mods_dir);
