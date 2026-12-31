// The one time an old xcx.ini line counts for a mod (docs/mod-folders.md): features of ours that were settings became mods
// with a folder, and a player's choice from before is copied over at the first start with that folder. Afterward xcx.ini is
// never read for it. The rows (mod_carry_rows.c) are to be removed some releases later.
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *mod;        // the mod's id
    const char *key;        // the old setting, as XCX_TARGET_LINES
    const char *on_words;   // its values that turn the mod on ("on_you|enemies|all"); NULL: the mod has no switch
    const char *field;      // the field of the mod's settings page its value goes to; NULL: none
} ModCarry;
extern const ModCarry mod_carry_rows[];   // up to a row with mod NULL

// At boot, after the settings are read and before any mod is. For each row whose folder is in mods/ and is ours
// (builtin_mods_ours: somebody else's mod under that id is left alone, and nothing is recorded), and whose id
// mods/carried.txt doesn't list yet: the choices, then the id into that file, then on or off. When one can't be written, the
// next start tries again: a mod is never on without the player's choice, never recorded without it, and never switched on
// twice. (When the switch fails, the id goes out of the file again.) A line that isn't in xcx.ini, or a value nobody knows, is
// library.ini's "default": this is the one place that applies it, Setup doesn't. A mod that is already in romfs-enabled.txt
// stays on, and a mod-settings file that is there wins. Values from the environment or --set are never copied. xcx.ini is not
// written.
//
// carried.txt is this function's own and only grows, so a folder that was deleted and put back is not copied to twice. Not
// mods/builtin-mods.txt: builtin_mods_install, also an older build's, deletes the folder of each id there it doesn't ship.
// How many mods it copied for.
int mod_carry_run(void);

// The old setting key (as XCX_TARGET_LINES) of mod with its old value, as the mod's settings page has it now: 1 with the field's
// id and the option's id, 0 when it is one of the old settings but there is nothing to keep (the mod's off value, a value nobody
// knows, a plain on), -1 when it is none of them.
int mod_carry_setting(const char *mod, const char *key, const char *value, char *field, size_t field_cap, char *out, size_t cap);
// Whether v is one of words ("a|b|c").
int mod_carry_one_of(const char *words, const char *v);

#ifdef __cplusplus
}
#endif
