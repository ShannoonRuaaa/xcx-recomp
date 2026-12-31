// The mod catalog's profiles: a player's own setups, each a whole one (what is on, the settings, the load order) that replaces the set
// now when it is applied. Pure C on the model (mod_catalog.h); the Profiles tab (ui/catalog_profiles_tab.cpp) calls what is here.
//
// Threading: as mod_catalog.h, the menu's thread only.
#pragma once
#include "mod_catalog.h"
#include "mod_catalog_text.h"
#include "ui_text.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CATP_FORMAT 1
#define CATP_SETTINGS_MAX 1024   // of one mod: a settings file has no room for more
#define CATP_MAX 64             // the player's own profiles, beside the rolling one

// ---- profiles
typedef struct { char key[CAT_ID], value[CAT_NAME]; } CatProfileSetting;   // as the ini stores the value
typedef struct {
    char id[CAT_ID], version[CAT_VERSION];   // version "" = any
    int on;
    int needed;                              // not listed, only needed by one that is (cat_profile_diff's own copy)
    int first_setting, setting_count;        // its run in CatProfile.settings
} CatProfileMod;
typedef struct { char id[CAT_ID]; char *text; } CatProfileFile;   // text NULL: the mod had no settings file
typedef struct {
    char id[CAT_ID], name[CAT_NAME], note[CAT_LINE], saved[12];   // saved: "2026-12-14", "" = never
    CatProfileMod *mods;
    int mod_count, mod_cap;
    CatProfileSetting *settings;
    int setting_count, setting_cap;
    char (*order)[CAT_ID];                   // the load order: mods-folder ids, the winning mod first; none: not given
    int order_count, order_cap;
    CatProfileFile *files;                   // cat_profile_before: settings files as they were, put back byte for byte
    int file_count, file_cap;
} CatProfile;

// A CatProfile holds allocations: cat_profile_free it (a zeroed one is empty and safe to free).
void cat_profile_free(CatProfile *p);
// Add a mod (returns its index, -1 when the id is already there or there is no room), then its settings (they go to
// the last mod added; 0 when there is none). A setting from before its mod had a folder (XCX_TARGET_LINES = all) is
// added as the mod's page has it now ("arcs" = "e:all"), or left out when it says nothing more than on or off.
int cat_profile_add_mod(CatProfile *p, const char *id, const char *version, int on);
int cat_profile_add_setting(CatProfile *p, const char *key, const char *value);
// Add a mod to the end of the load order, by its mods-folder id (a folded row's part has its own). One that is there
// already is left where it is. 0 when the id is no id, or there is no room.
int cat_profile_add_order(CatProfile *p, const char *id);

// The player's set now as a profile: every mod that is on, with its known setting values, and the load order. A script mod
// that has not run in this start has no known ones: it gets what its settings file holds, which it will start with. 1 on
// success.
int cat_profile_from_rows(CatProfile *p, const char *name);
// The settings such a script mod starts with, as out's only mod, for other lists of the set now: 1 when row is one and
// has a settings file. cat_profile_free after, either way.
int cat_profile_waiting(int row, CatProfile *out);

// The file format (mod-profiles/<id>.json). "order" (the load order) is left out when there is none. parse fills
// an empty *out and returns 1; else 0 with the reason in err.
int cat_profile_parse(const char *json, size_t len, CatProfile *out, char *err, size_t cap);
char *cat_profile_write(const CatProfile *p);   // malloc'd, NULL when out of memory

// ---- the list the Profiles tab shows: the player's files by name.
// The folder of the player's profiles; unset, mod-profiles/ beside the exe. Tests point it elsewhere.
void cat_profiles_directory(const char *dir);
int cat_profiles_reload(void);                  // reads the list; returns how many
int cat_profile_count(void);
const CatProfile *cat_profile(int i);           // NULL out of range; good until the next reload, save or delete
int cat_profile_find(const char *id);           // index, or -1
// A name as it is kept: without the spaces around it, also a no-break and a full-width (Japanese) one. In place; 0 when
// nothing is left, which is no name.
int cat_name_trim(char *name);
// Writes p to its file and reloads the list. p->name is trimmed (0 without a name); an empty p->id is made from it (unused
// one); p->saved is set to today. 0 for a new one when there are CATP_MAX already.
int cat_profile_save(CatProfile *p);
int cat_profiles_full(void);                    // CATP_MAX of the player's own: no new one
int cat_profile_delete(const char *id);         // reloads the list
// The profile with that name, whatever its capitals and the spaces around it, or -1. Not the rolling one below: its name is the catalog's.
int cat_profile_find_name(const char *name);
// Gives a profile another name (trimmed); its file, its date and the rest stay. Reloads the list.
enum { CATP_RENAME_FAILED = 0, CATP_RENAME_OK, CATP_RENAME_USED };   // used: another profile has that name
int cat_profile_rename(const char *id, const char *name);
// The rolling "Before <name>" profile: snapshot (a setup taken with cat_profile_from_rows before an Apply) is saved as
// the profile id CATP_BEFORE_ID with that note; a later call replaces it, so an Apply can be undone. Frees snapshot.
// Reloads the list (profile pointers from before are stale). 1 on success.
#define CATP_BEFORE_ID "before-apply"
int cat_profile_keep_before(CatProfile *snapshot, const char *note);
// The set now with everything applying p would change, so that applying *out brings it back: cat_profile_from_rows, the values of
// mods that are off, and the settings files p writes to, those of mods that aren't installed included. 0 when one can't be kept.
// Write the pages first (mod_data_pages_flush): a file counts for more than the page.
int cat_profile_before(CatProfile *out, const char *name, const CatProfile *p);
// Keeps snapshot as the rolling profile before p is applied: nothing may be applied when it gives 0. Applying the rolling profile
// itself: the new one waits beside it until cat_profile_kept, so that a close of the game in between never loses the way back.
// Frees snapshot; p may be an entry of the list no longer (cat_profile_copy it first).
int cat_profile_keep_first(CatProfile *snapshot, const char *note, const CatProfile *p);
int cat_profile_kept(void);                     // after the apply; 1 when the rolling profile is the one kept last
int cat_profile_copy(const CatProfile *p, CatProfile *out);   // into an empty *out; 0 out of memory
// Puts p's settings files back: where p holds one, that is what the mod's settings are to be, and the diff gives a page in memory the
// same values. scripts 1, before the settings are written: those of scripts that run, which save their page over it (its other lines
// stay as in the file). 0, after they are written: all others, byte for byte. A mod that is here at another major version than p has it
// keeps its file. Returns how many files are not as p has them.
int cat_profile_files_back(const CatProfile *p, int scripts);
// What the setup kept before applying profile id is called, and its note: "Before <called>", or, when that profile is the
// rolling one itself, "Before going back". So going back swaps the two, and doing it again returns.
void cat_profile_before_texts(const char *id, const char *called, char *name, size_t name_cap, char *note, size_t note_cap);

// ---- the diff: what applying a profile would change, shown before the player says yes
typedef enum {
    // The order the player reads them in (entries are grouped by it): what would block, what is installed first
    // (cat_profile_get, mod_catalog_many.h, adds those), then on, off, settings, the new
    // load order, what waits for the next load of a save, then for the next start, what is not installed or at another version.
    CATD_BLOCKED = 0, CATD_INSTALL, CATD_TURN_ON, CATD_TURN_OFF, CATD_SETTING, CATD_SETTING_LATER, CATD_SETTING_START, CATD_ORDER, CATD_NEXT_LOAD, CATD_NEXT_START,
    CATD_NOT_INSTALLED, CATD_OTHER_VERSION,
    CATD_KINDS
} CatDiffKind;
typedef struct {
    int kind;                     // CatDiffKind
    int row;                      // the mod's row, -1 when it is not installed (CATD_INSTALL: the library's)
    char id[CAT_ID], name[CAT_NAME];   // name: the library's for a mod only there, the id when nobody knows it
    char key[CAT_ID], label[CAT_LABEL];   // CATD_SETTING; CATD_ORDER: label is a folded row's part
    // CATD_SETTING: stored values, from -> to. CATD_OTHER_VERSION: installed version -> the profile's.
    // CATD_SETTING_LATER: a script mod that has not run in this start. Its page is not known, so label is made from the key,
    // from is what its settings file has ("" = nothing) and to "" is the mod's default. row -1: a mod that isn't installed, whose
    // kept values change. CATD_SETTING_START: the same of a mod whose script starts as soon as it is on.
    // CATD_TURN_ON: to = "needed" for one the profile doesn't list, but a mod of it needs.
    // CATD_BLOCKED: to = the name of the mod it needs and would not have. CATD_ORDER: to = its place, "1" wins; one entry
    // per mod of the profile's order that will be on, and none at all when the order would come out as it is now.
    char from[CAT_NAME], to[CAT_NAME];
    char why[320];                // CATD_NOT_INSTALLED, CATD_BLOCKED: why the game can't fetch it (cat_profile_get), or ""
} CatDiffEntry;
typedef struct { CatDiffEntry *e; int count, cap; } CatDiff;   // entries grouped by kind, in CatDiffKind order

// A setting or option the profile has under an old name of it (mod.json's "was") counts as the one it is now, here and in
// cat_profile_apply. The profile and its file keep the names they have. For a script mod that has not run, its next start reads them so (CATD_SETTING_LATER has them as is).
// A mod that is here and that the profile doesn't list, but one of its mods needs, counts as on and keeps its settings: a version since
// may have come to need it. The same for one that a mod still to come from the library needs. One it lists as off is off.
int cat_profile_diff(const CatProfile *p, CatDiff *d);         // 1 on success; cat_diff_free after
// The same when only the n mods in coming will be brought: what another one of the library needs is not turned on for it, but stays on.
int cat_profile_diff_but(const CatProfile *p, const char (*coming)[CAT_ID], int n, CatDiff *d);
void cat_diff_free(CatDiff *d);
int cat_diff_count(const CatDiff *d, int kind);
UiTextId cat_diff_heading(int kind);
// One entry's line in the menu language ("Far grass", "Feats: Card notices: off -> on", "kit: not installed",
// "1. Far grass").
void cat_diff_line(const CatDiffEntry *e, char *out, size_t cap);

// ---- apply
typedef struct { int row; char mod[CAT_ID], key[CAT_ID], value[CAT_NAME]; } CatSettingChange;
typedef struct {
    CatSettingChange *s;          // the setting values for the caller (the settings view) to apply
    int count, cap;
    int turned_on, turned_off, failed;   // turned_*: rows that really changed
    char failed_id[CAT_ID];       // the first mod that did not turn on or off
    int why;                      // the first reason the library gave for one (modlib_refusal), and the name of that mod
    char why_name[CAT_NAME * 2];  // "entry: part" for a part
    int missing;                  // mods the profile has on that are not installed, and the first names of them
    char missing_name[CATP_MISSING_NAMED][CAT_NAME];
    int later, later_mods;        // settings written for script mods that read them when they start, and those mods
    char later_name[CATP_MISSING_NAMED][CAT_NAME];
    int kept;                     // script mods that have not started, listed without a setting: their files' values stay
    char kept_name[CATP_MISSING_NAMED][CAT_NAME];
    int off;                      // script mods that are off now, with settings written into their files for when they are on again
    char off_name[CATP_MISSING_NAMED][CAT_NAME];
    unsigned char want[CAT_MODS_MAX];   // rows that were off and that the profile has on
} CatApplyResult;
// Call it after a switch of the mod called name that failed: takes the library's reason, if it gave one.
void cat_apply_refused(CatApplyResult *r, const char *name);
// The caller wrote a setting of the mod called name into its file, as the mod is off (each mod counts once, its settings in a row).
void cat_apply_kept_off(CatApplyResult *r, const char *name);
// Turns mods on and off with cat_set_on (offs first, then ons with what they need first) and lists the setting values
// to write. Mods the profile lists at another major version, or not installed, are left alone. The settings of a script mod
// that has not run in this start go into its settings file here (mod_settings_replace). 1 on success (failed counts
// refusals, and values for settings a mod no longer has); cat_apply_result_free after.
int cat_profile_apply(const CatProfile *p, CatApplyResult *r);
// The same while the n mods in coming are about to be installed or get what they lack: they are left as they are, and counted
// neither as missing nor as failed. Either way the values for a mod that isn't here go into its settings file, so that they are its
// own whenever it comes, in this start or a later one.
int cat_profile_apply_but(const CatProfile *p, const char (*coming)[CAT_ID], int n, CatApplyResult *r);
void cat_apply_result_free(CatApplyResult *r);
// Call it once the settings are written, as they turn an entry's parts on: a mod that went on and needs one that was refused goes off
// again. How many did; they are counted in r too.
int cat_profile_off_again(CatApplyResult *r);
// What to tell the player, in the menu language: that name was applied, how many changes could not be made (failed: the
// result's own and the caller's), which mods were left out because they are not installed, whose settings wait for a
// restart or for the mod to be on again, and which kept the settings they had. CAT_APPLY_SAID holds it with the longest names (Cyrillic is two bytes a letter).
#define CAT_APPLY_SAID 1856
void cat_apply_message(const CatApplyResult *r, const char *name, int failed, char *out, size_t cap);
// Then the load order, once the caller has written the settings (a folded row's parts are settings): the profile's mods
// that are on go in its order, the others keep their places. Nothing for a profile without one. 0 when the list could
// not be written, else 1.
int cat_profile_apply_order(const CatProfile *p);

// ---- set code: a short code of a setup, to see whether two are the same
#define CAT_SET_CODE 14          // "XCX-7F3A-K9Q2" + NUL
// One line per mod that is on, sorted by id: "id@major.minor:key=value,key=value". Values equal to the installed
// mod's default are left out. Then, with a load order of two mods or more, ">id,id": the winning mod first. malloc'd,
// NULL when out of memory.
char *cat_profile_canonical(const CatProfile *p);
void cat_set_code(const char *canonical, char out[CAT_SET_CODE]);
int cat_profile_set_code(const CatProfile *p, char out[CAT_SET_CODE]);

#ifdef __cplusplus
}
#endif
