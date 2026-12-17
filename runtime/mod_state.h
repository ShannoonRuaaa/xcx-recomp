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
// (the game's function doesn't run), else 0. Nothing is lost by skipping the set's notify: with w3 set the game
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
// Every present: loads the mod state of a slot the game loaded, follows mods switched on or off, and samples the spot
// to return to when a save made on a mod's land loads with that mod off.
void mod_state_update(void);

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
// A runtime value of an owner (an enabled mod or a runtime owner) in the state of the save the game holds; names are
// at most 95 bytes, no quote, backslash or control character. Setting one for an owner that is off does nothing.
int mod_state_value(const char *owner, const char *name, uint32_t *v);
void mod_state_set_value(const char *owner, const char *name, uint32_t v);
// Bumped each time the state is replaced (a slot loaded, another save or a New Game, mods switched): read the values
// again. mod_state_current: 1 while the state is the one of the save the game holds (0 during a load and before it).
uint32_t mod_state_loads(void);
// Bumped each time the enabled mods change (each such change bumps mod_state_loads too), so a reader tells a change
// of mods while the game runs from a load.
uint32_t mod_state_switches(void);
int mod_state_current(void);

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
