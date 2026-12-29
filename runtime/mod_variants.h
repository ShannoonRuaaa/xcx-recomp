// Variants and "@setting:" table values (docs/mod-settings.md, "Settings the game reads at the start"): what the game
// reads at the start from a data mod's settings page. Kept in runtime/mod_state.c, beside the mod.json reader.
#pragma once
#include "bdat_merge.h"
#include "mod_ids.h"
#include "mod_settings.h"
#include <stddef.h>

// What the game reads at the start from a mod's settings page (docs/mod-settings.md, "Variants" and "Table values from
// a setting"): runtime/mod_data_pages.c installs its mod_data_page (1 a page into *out, 0 none, -1 refused); unset, no
// mod has a page here. Both follow a next-start field's value as this run started (ModField.start_value).
typedef int (*ModPageSource)(const char *folder, ModView *out);
void mod_state_page_source(ModPageSource page);
// The mod's variants that hold at this start, in mod.json's order (an earlier one's file wins over a later one's, and
// each over romfs/): their folders into romfs (up to cap), how many; 0 for a mod without variants or mod.json; -1 when
// one can't be used ("variants" unreadable; a when naming no field or option of the page, an integer field or one that
// applies live; no page, or a refused one), the reason in why. The mod is then left out (runtime/mod_whole.c).
int mod_state_variants(const char *folder, char (*romfs)[MOD_VARIANT_PATH], int cap, char *why, size_t wcap);
// 1 when <dir>/<folder>/<romfs>, a variant's folder, is a folder of the mod's: each of its parts a real folder, none a
// link (a link out of the mods folder is refused, as romfs/ itself is).
int mod_state_variant_dir(const char *dir, const char *folder, const char *romfs);
// The "@setting:" values of the mod's next-start fields for its data tables' number cells (BdatSetting, for
// runtime/bdat_merge_serve.c): a malloc'd block (free it whole), NULL with *n 0 when it has none.
BdatSetting *mod_state_setting_values(const char *folder, int *n);
// on 1: this thread's calls of the two above answer with the values the settings have now, which the next start will
// take, instead of those this run started with (a merge made ahead: runtime/romfs_mods.c); 0: as before.
void mod_state_ask_next(int on);
