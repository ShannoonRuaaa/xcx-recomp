// Mod state: what game-file mods add that must last (their flags, their survey rewards' claimed marks), kept in a
// JSON file per save slot inside the save folder, never in the game's save data (runtime/mod_state.c,
// docs/mod-state.md). The game side is recomp/mod_state.py.
#pragma once
#include "cpu.h"
#include <stdint.h>

// The flag ids that belong to mods: every id from here up, of any flag type, but 0xFFFF (the game's "no flag"). The
// game's tables keep flag ids in 16-bit cells, so mods' ids must fit there too; the game's own data uses ids up to about
// 41200 (the highest: SYS_ClearRewriteFlags, FLD_ConditionList_Flag), so 0xC000..0xFFFE (16383 ids) is left to mods.
#define MOD_FLAG_FIRST 0xC000u
#define MOD_FLAG_NONE 0xFFFFu
#define MOD_IS_FLAG(id) ((id) >= MOD_FLAG_FIRST && (id) != MOD_FLAG_NONE)
// The discovery flag a mod region gets when its FLD_FieldNameList row names none (runtime/regions.c region_flag). The
// hand-out gives no mod a flag from 0xFE00 to 0xFEFF, and the mod state keeps this one by the region's name.
#define MOD_REGION_FOUND(region) (0xFE00u + (uint32_t)(region))
// The survey reward rows (SEG_ExploreReward.flag_index, a 16-bit cell) whose claimed mark belongs to mods: from here
// up. The game's claimed marks are a 320-bit block in its save (flag_index 1-260 in the game's data).
#define MOD_REWARD_FIRST 0x8000u

// Called by the generated C at the entry of the game's flag test (main+0xc96d0: w0 = flag type, w1 = id) and flag
// set (main+0xc94a0: w0 type, w1 id, w2 value, w3 notify): for a mod flag they answer from the mod state and return 1
// (the game's function doesn't run); for a game flag a runtime feature hooks (mod_state_game_flag_hook, below) the
// test may return its answer (1) and the set tells it the value first (0); else 0. Nothing is lost by skipping the set's notify: with w3 set the game
// notifies only for type 1 ids 1-4097 (a 0 -> 1 change), type 2 ids 1-100, 304-603 and 2105-2904, and type 16 id 1
// (main+0xc95c0 on), all far below MOD_FLAG_FIRST, so for a mod flag's id the game itself would notify nothing.
int mod_flag_get(Cpu *c);
int mod_flag_set(Cpu *c);
// The Collectopedia's flags (recomp/mod_state.py): "registered" is the 1-bit flag MOD_COLLECT_BASE + the
// ITM_CollectList row and "reward paid" MOD_COLLECT_REWARD_BASE + the collepediareward row. The two ranges touch, so a
// row past the game's (MOD_COLLECT_GAME_ROWS, MOD_COLLECT_GAME_REWARDS) would hit another row's flag. The generated C
// passes each such id through these after the game forms it: a game row's id comes back as it is, a mod row's as
// MOD_COLLECT_FLAG(row) / MOD_COLLECT_REWARD(row), past 0xFFFF, which the flag test and set hooks answer from the mod
// state under the name the mod's mod.json gives that row ("rows" of ITM_CollectList / collepediareward).
#define MOD_COLLECT_BASE 8555u
#define MOD_COLLECT_GAME_ROWS 300u
#define MOD_COLLECT_REWARD_BASE 8855u
#define MOD_COLLECT_GAME_REWARDS 115u
#define MOD_COLLECT_FLAG(row) (0x10000u + (row))
#define MOD_COLLECT_REWARD(row) (0x20000u + (row))
uint64_t mod_collect_flag(uint64_t id);
uint64_t mod_collect_reward_flag(uint64_t id);
// At the game's checks over all its rows ("every row of a category registered", "every reward paid"): a mod row's id
// becomes MOD_COLLECT_SET, which the flag test answers 1, so the game's own rewards keep their thresholds.
#define MOD_COLLECT_SET 0x30000u
uint64_t mod_collect_flag_game_only(uint64_t id);
uint64_t mod_collect_reward_flag_game_only(uint64_t id);
// The collectible rows (ITM_CollectList past the game's) the enabled mods name: up to cap into out, sorted by owner and
// name, and how many (with out NULL: how many there are). name is the row's name in its mod.json, owner its mod's id,
// row the number it was given, held[] the item box entry kept for it in the mod state (runtime/collect_box.c): the
// count and the entry's other two words, the mod's runtime values MOD_COLLECT_HELD<name>, ..._B<name>, ..._C<name>.
#define MOD_COLLECT_HELD "held/"
#define MOD_COLLECT_HELD_B "held-b/"
#define MOD_COLLECT_HELD_C "held-c/"
typedef struct { char owner[64], name[96]; uint32_t row, held[3]; } ModCollectRow;
int mod_collect_rows(ModCollectRow *out, int cap);
// runtime/collect_box.c, every present after mod_state_update: the item box's collectible list with room for the
// mods' collectibles, their counts kept in the mod state.
void collect_box_update(void);
// The survey reward grant (main+0x561b90), at its claimed-mark test (word = the game's word for the row's mark, mask =
// the row's bit in it, index = the row's flag_index) and at its claim (word = the word with the bit set, at = the
// address the game stores it to; a mod row gets back the word read from there as the claim's last step): for a mod
// row the answer comes from and goes to the mod state, and the game's block is left as it was.
void mod_reward_begin(void);   // the grant's entry: no mod row tested yet in this call
uint64_t mod_reward_test(uint64_t index, uint64_t word, uint64_t mask);
uint64_t mod_reward_claim(uint64_t word, uint64_t at);

// 1 when name is a save slot's data file: "gamedata" and more, no '.' (not its .tmb picture) and no separator,
// at most MOD_STATE_SLOT_MAX - 1 bytes (the game's are gamedata01 .. gamedata03 and gamedataa).
#define MOD_STATE_SLOT_MAX 24
int mod_state_slot_file(const char *name);
// fs_host.c: a save slot's data file was opened for writing.
void mod_state_slot_written(const char *name);
// fs_host.c, the save Commit, before it snapshots the working copy (root = the save mount's working copy): writes the
// mod state into root/mods/state-<slot>.json for each slot written since the last Commit.
void mod_state_before_commit(const char *work_root);
// fs_host.c: a save slot's data file was read to its end (the game is loading that slot, or listing it in its save and
// load screens), and the folder the game reads its save from (the working copy, which the Commit thread never writes).
void mod_state_save_read(const char *name);
void mod_state_set_save_dir(const char *save_dir);
// load_menu.c: a save was loaded from the in-game menu (the world loads again for it, as after the title screen).
void mod_state_menu_load(void);
// load_menu.c: the in-game menu's Load screen was opened (1) or its request ended (0). In between, the game data may already
// hold the save picked there, with its state not applied yet (mod_state_same_play).
void mod_state_load_screen(int up);
// Every present: loads the mod state of a slot the game loaded, follows mods switched on or off, samples the spot to
// return to, and moves the party of a save made on a mod's land that isn't there (that mod off, or the map without it).
void mod_state_update(void);
// 1 once after a load moved the party (the land its save was made on isn't there now) and the party stands at the new
// spot: the menu's notice line says so.
int mod_state_take_moved(void);

// ---- Runtime values and features
// For the runtime's own features (not game-file mods): numbers kept per save in the same file, and features a mod
// turns on by naming them in its mod.json ("features": ["example.extra-rules"], ids by the mod id rule). This is
// how a feature built into the runtime is shipped as an opt-in mod: its code is here, a mod switches it on (and may
// tune it through the game's tables, bdat-merge.md), and its numbers live in that mod's section of the file, so they
// stay dormant while the mod is off and come back with it.
int mod_state_on(void);   // 0 with XCX_MOD_STATE=0: then nothing below keeps anything
// A runtime owner: its section ("values") is read and written whatever mods are on. Call before the first load.
void mod_state_owner(const char *id);
// 1 when an enabled mod names this feature (the top one by priority), its id into owner.
int mod_state_feature(const char *feature, char *owner, size_t cap);
// Changes each time the enabled mods' manifests were read again: an answer of mod_state_feature kept with this number
// (read before asking) holds while the number stays. One atomic load.
uint32_t mod_state_features_version(void);
// An option the top enabled mod naming the feature gives it in mod.json ("options": {"<feature>": {"<key>": 0.85,
// "<key2>": [600, 800], "<key3>": null}}): its numbers into v (up to cap), how many it holds (1 for a single number,
// 0 for null or []: the mod turns that part off), or -1 when that mod gives no such option (the feature's default).
// Only the top mod's options count, even for keys a lower one gives. The feature checks the values; a value it can't
// use falls back to its default, logged.
int mod_state_option(const char *feature, const char *key, double *v, int cap);
// An option may name a field of the mod's own settings page instead ("@setting:<field>" or
// "@setting:<field>=<option>", docs/mod-settings.md): mod_state_option then asks this source for the field's value
// (runtime/mod_data_pages.c installs mod_data_page_value; without one such options are not given).
typedef int (*ModSettingValue)(const char *folder, const char *field, int *type, int *value, char *option, size_t cap);
void mod_state_setting_source(ModSettingValue value);
// A runtime value of an owner (an enabled mod or a runtime owner) in the state of the save the game holds; names are
// at most 95 bytes, no quote, backslash or control character. Setting one for an owner that is off does nothing.
int mod_state_value(const char *owner, const char *name, uint32_t *v);
void mod_state_set_value(const char *owner, const char *name, uint32_t v);
int mod_state_count_values(const char *owner, const char *prefix);   // how many it has whose names begin so
// A flag a mod's mod.json declares, by its owner and name (runtime/mod_events.c): its type (bits), 0 when the owner is
// off or declares none such; and setting it, as the game's flag set would (1 when it is declared and on).
uint32_t mod_state_flag_type(const char *owner, const char *name);
int mod_state_set_flag(const char *owner, const char *name, uint32_t v);
int mod_state_flag_value(const char *owner, const char *name, uint32_t *v);   // its value now; 1 when declared and on
// The version a mod had when the save that loaded last was written (its section's "version"); 1 with it in out, 0 when
// that save has no section of the mod's or none with a version (a New Game).
int mod_state_saved_version(const char *owner, char *out, int cap);
// Bumped each time the state is replaced (a slot loaded, another save or a New Game, mods switched): read the values
// again. mod_state_current: 1 while the state is the one of the save the game holds (0 during a load and before it).
uint32_t mod_state_loads(void);
// Bumped each time the enabled mods change (each such change bumps mod_state_loads too), so a reader tells a change
// of mods while the game runs from a load.
uint32_t mod_state_switches(void);
// mod_state_loads less the changes of mods: bumped by a slot loaded, another save or a New Game only. Game events,
// mod actions and the Lua host's revive (runtime/mod_events.c, game_watch.c, mod_game.c) all go by this one.
uint32_t mod_state_save_loads(void);
// 1 when owner's values are read: an enabled mod with a mod.json, or a runtime owner.
int mod_state_owner_on(const char *owner);
int mod_state_read(uint32_t generation);   // 1 when the enabled mods were read at this romfs_mods_generation (or never are: XCX_MOD_STATE=0)
int mod_state_current(void);
// As mod_state_current, and also 1 while the game has moved its own save time in the world (a fast travel, a wipe, a jump
// into another zone, a save) and the state is yet to follow it, two seconds later or at the save's Commit: the same play
// goes on, with the same values. 0 for a save time that moved at the title or while the in-game Load screen is up.
int mod_state_same_play(void);
// The mod catalog's "Forget this save's data" (ui/catalog_settings.cpp): mod_state_has says how many entries the state of
// the save the game holds keeps for owner, the "id" of a mod's mod.json (its flags, rewards and values, a section kept
// while it is off, the FrontierNav sites found); mod_state_forget drops them all and returns how many went, so the next
// save writes the save's mod file without them, its sites as not found. The map shows a site until that save is loaded.
// A mod with rules goes through mod_rules_forget (runtime/mod_rules.h), which starts them over too. 0 while no save is held (mod_state_current) or with XCX_MOD_STATE=0.
int mod_state_has(const char *owner);
int mod_state_forget(const char *owner);
// Bumped by each mod_state_forget, whoever's data it was. A reader that keeps copies of its values reads them again when it
// moves, and writes none until then, or they would go back into the state.
uint32_t mod_state_forgets(void);

// ---- Saves that need a mod (docs/mod-state.md)
// A mod's mod.json says which saves need it ("saves_need"); each slot's state file lists the mods its save needs. The id
// decides; name and version are what the mod had when the save was written, for messages, also once it is deleted.
typedef struct { char id[64], name[96], version[32]; } ModNeed;
// The mods the save in a slot needs, up to cap into out (NULL with cap 0), and how many there are, read from the slot's
// state file without loading the save. slot is the data file's own name ("gamedata04" on the second page of slots). 0 for
// a save that needs none, a slot without a usable file, and a list written with other data than the slot holds now. NULL:
// the save in play. Usable as soon as the save is mounted, before the game's first read of a slot, from any thread. It
// reads the state file, and the slot's whole data file when the state file lists a mod (5 ms or less): keep the answer.
int mod_state_slot_needs(const char *slot, ModNeed *out, int cap);   // -1: its file could not be read just now
// 1 when the mod id runs in this session: on, not left out by the loader, and on since the game started, unless all of it
// switches in play (mod_in_play.h; any other turned on later waits for a restart). For game-file mods by the id of their
// mod.json, their script running too when that names one, and for script mods with a mod.ini, which run until the game closes once started. 0 for any other id, and with
// XCX_MOD_STATE=0. A mod switched off or on shows here within half a second.
int mod_state_mod_running(const char *id);
// 1 when the save in play needs the mod id: listed, or marked by its flag since the last save, so the next one lists it.
int mod_state_needed(const char *id);
// The mods the save in play needs, up to cap into out, and how many there are; unsaved[i] is 1 when no save written so far
// says so (a New Game that wasn't saved yet, or a mark set since the last save).
int mod_state_play_needs(ModNeed *out, int cap, int *unsaved);
// For runtime/saves_need.c. A number that moves when a slot's list may have changed: the game writes a slot, a Commit, the
// save folder set, a slot's file created, deleted or renamed (mod_state_slots_changed). Never 0.
uint32_t mod_state_needs_serial(void);
void mod_state_slots_changed(void);
int mod_state_slot_writing(const char *slot);         // 1 while the game writes the slot, until its Commit
int mod_state_save_dir(char *out, size_t cap);        // the save folder (mod_state_set_save_dir); 0 before it is set
int mod_state_slot_time(const char *slot, uint32_t *time);   // the save time in the slot's state file; 0 without a usable file
uint32_t mod_state_loaded_time(void);                 // the save time in the game data as it is now; 0 while there is none

// ---- Answered and heard flags (docs/mod-flag-answers.md)
// A runtime feature can answer flags itself and hear when the game sets them, so a mod's tables and scripts ask the
// feature questions and tell it things through the game's own flag test and set (the conditions of FLD_GameCondition
// included). Register at boot; registrations are never taken back. The callbacks run on the thread that tests or sets
// the flag, without the mod state's lock, so they may call the functions above; keep them short (the game tests flags
// many times a frame), and never set the flag a callback is hearing from inside it (that set would come back to it).
//
// Mod flags (MOD_IS_FLAG), by the owner and name their mod.json declares:
// - get: 1 when it answers (the value into *v), 0 to leave the flag to the mod state; set: 1 when it takes the value
//   (it is then not stored), 0 to store it as usual. The first hook that answers or takes it counts. They see every
//   mod flag that has no answer, the Collectopedia marks (collect/<row>) and _undeclared ones included, and a mod flag
//   is a whole number whatever its type. At most 4; 1 when registered.
typedef int (*ModFlagGet)(const char *owner, const char *name, uint32_t *v);
typedef int (*ModFlagSet)(const char *owner, const char *name, uint32_t v);
int mod_state_flag_hook(ModFlagGet get, ModFlagSet set);
// - A flag a mod.json declares with an "answer" is never stored: {"name": "hide-stall", "type": 1, "answer": "never"}.
//   "never" reads 0 and "always" 1; "<feature>.<name>" reads what the answer registered under that name gives (get's
//   1 with *v; its 0 reads 0), and a set goes to its set (the return is ignored) and nowhere else. An answer no feature
//   of this build registered, or one this build can't read, reads 0 (one log line per answer). It still gets its
//   number from the mods' flags, so the game's own flags are untouched, and a value the mod state holds at its name or
//   number is never read for it. Up to 16 answers; the name follows the mod id rule with a '.' in it, and "never" and
//   "always" are the mod state's own. 1 when registered.
int mod_state_answer(const char *name, ModFlagGet get, ModFlagSet set);
//
// Game flags (below MOD_FLAG_FIRST), by flag type and id: get answers the game's flag test in place of the game's
// stored value (1, *v, cut to the flag's width for types 1-16: the type is its bits) or leaves it to the game (0);
// set hears every set of that flag, before the game stores and notifies it as always (the game's own set still runs).
// Either may be NULL; with several on one flag, the first get that answers counts and every set hears. They work with
// the mod state off too (XCX_MOD_STATE=0). Up to 16; 1 when registered.
typedef int (*ModGameFlagGet)(uint32_t type, uint32_t id, uint32_t *v);
typedef void (*ModGameFlagSet)(uint32_t type, uint32_t id, uint32_t v);
int mod_state_game_flag_hook(uint32_t type, uint32_t id, ModGameFlagGet get, ModGameFlagSet set);

// ---- Requirements (docs/mod-state.md, "Mods that need a capability")
// A capability is a name the runtime registers for something a build may or may not have (the mod id rule), on or
// off. A mod's mod.json may require some ("requires": ["globe"]); a mod whose requirement is unknown to this build or
// off is left out as if it were turned off (runtime/romfs_mods.c), so its saved state stays dormant and comes back
// with the capability. Registering one that is on, or switching one, has the mods read again; the call waits for a
// look at the list that is under way (it walks the mods' files), so call it at boot, before the game opens its first
// file (data tables and map pieces are read at start-up: a later switch reaches them at the next start), or from a
// thread that may wait that long. A name that breaks the mod id rule, or past 32 names, is logged and not registered.
void mod_capability_set(const char *name, int on);
// The capabilities of the build itself (row-keys), registered at boot (runtime/boot.c) and by xcx.exe --check-mods.
void mod_capabilities_builtin(void);
int mod_capability_on(const char *name);
// The same for telling a player what to do: MOD_CAP_ON, MOD_CAP_OFF (the feature it belongs to can be turned on),
// MOD_CAP_LACKS (one of the game's own that this game hasn't got, so only a newer one helps) or MOD_CAP_UNKNOWN (no name
// this game has heard of: one of a later version, where a capability is meant).
enum { MOD_CAP_OFF, MOD_CAP_ON, MOD_CAP_LACKS, MOD_CAP_UNKNOWN };
int mod_capability_state(const char *name);
int mod_capabilities_ready(void);   // 1 once the boot has registered its own (mod_capabilities_publish)
// Writes mods/capabilities.txt (each name registered, "on" or "off", a line each) for XCX Setup's Mods window, and
// again at each later registration or switch. Called once at boot, after the boot's own mod_capability_set calls
// (runtime/boot.c); nothing is written before it. Every build with it writes the file at each start, with no
// capability line when it registers none, so Setup can tell such a build from an older one.
void mod_capabilities_publish(void);
// 1 when the mod in folder requires a capability that is unknown or off, the names it lacks into why (", " between
// them); 2 when its "requires" is not a list of names (a string, a number, a name outside the mod id rule), or when
// the file is not JSON before its requires but names one, why empty. Either way the mod is left out. 0 when it has
// none or all are on, and when its mod.json is missing or not JSON and names no requires (the mod state reports the
// file where it reads it). Reads the file each call: the readers of the enabled mods ask romfs_mods_unmet, which keeps
// the file map's verdicts.
int mod_requires_unmet(const char *folder, char *why, size_t cap);
