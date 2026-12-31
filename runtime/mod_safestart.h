// The safe start (mod catalog, "Safe start"): when the game crashed, at start or in play, after the player changed something about the
// mods, the next start puts the last setup that worked back before anything reads the mods, and the F1 overlay says so with
// the way back: "Put my changes back" (ui/catalog_safestart.cpp). When it crashes again, the start after that runs without
// mods (mod_boot.h), and when that one crashes too, the next has the mods again and says that they are probably not the cause.
//
// A setup: the lists that say which mods run, in the mods folder (romfs_mods_dir): enabled.txt (Lua mods), romfs-enabled.txt
// (data mods, in load order) and providers-enabled.txt (a Lua mod's native library); cheats-enabled.txt; and the settings
// files of the mods that are on (mod-settings/<mod>.ini). Each start with mods writes the setup it began with beside xcx.exe:
// the lists' entries to mod-start.txt, with a mark of each mod's files (names, sizes and dates; mod_safestart.c, mod_mark),
// as "starting", and the files themselves to mod-start/now.txt (mod_start_keep.h). Once the game has been in the world for
// SAFESTART_SETTLED_S seconds the run is "started", and that setup is the good one (mod-start/good.txt), as it was when the
// start began.
//
// A crash at start: the run before is still "starting" and there is a crash report written since it began
// (rt_crash_report_path: a crash the handler saw, or "ended without a report" for a fail-fast, which main.c's
// run_marker_check writes before this check runs) whose kind is not "freeze". A run the player closed (the window, Quit)
// leaves no report; neither does one another program ended (a launcher's Stop, testnet ending a boot): run_marker_check
// only logs those, also when the run had frozen and recovered before. Crashes of starts with mods are counted until one goes well or the setup changes:
//   the first    the good setup is put back where the crashed one differs. What it replaces is kept in mod-start/undo.txt until
//                the player has answered, also over later starts and over a second time the setup is put back: the way back
//                leads to what there was before the first. A start that ends while it does this is finished by the next. A mod whose files changed since the good start (updated, or
//                edited by its author) goes back to the version from then when that is the kept one (mod_journal.h), else
//                off: its old files are gone. When nothing differs, or no start has gone well yet,
//                the start is as it was
//   from the second on, the next start runs without mods
// Mods switched in play (turned on or off, updated, removed, by hand or by a setup or collection): their code comes in at once, so the
// run is written down again before it does (mod_safestart_switched), with the setup as it is on the disk now: "starting" again, no
// crashes counted, SAFESTART_SETTLED_S from anew. A crash in that time counts for that setup, and the next start puts the good one back.
// The good setup stays the one it was, also once the run has settled: what was switched may still wait for the next start. That one
// proves it. One write for each mod; a run that ends between two of them has its lists a mod ahead of the record, told by the times of the
// lists and of the report (lists_crashed). A run without mods, one whose files can't be read and one that has crashed already write
// nothing. A mod turned off is written down too: what runs is another setup then.
// A setting that applies in play, saved while the run is "starting", changes that file of the record and nothing else, or it would read as
// a change made after the crash. The good setup keeps the settings the run began with. One that waits for a restart changes nothing.
// A start that hung until it was ended is no crash here, also when run_marker_check wrote a report of that end: it can't be told for sure from
// a slow start that was given up. It moves neither the count nor the undo; the next start asks (mod_boot.h).
// When mod-start.txt can't be written any more (a full disk), a start runs without mods while there is a crash report it doesn't know, as
// crashes can't be counted. Where it could never be written there is nothing to compare with, and the mods always run;
// so they do where the logs folder can't be written to either, as no report shows the crash. A run whose record wasn't written never
// becomes the good setup.
// A load order or a cheat changed in play isn't told to the safe start: a crash right after it counts from the next start on.
// Three starts in a row that ended while the setup was being put back: it isn't tried again, and the start runs without mods.
// A crash of a start without mods, after one with them: the mods run again, and the offer says what that means. Not that they
// aren't the cause when a save had begun to load: a save can need its mods.
// A setup that isn't the one that crashed any more was changed by the player since, or updated: it gets its chance as it is. A state
// file from before the marks has none, and a mark that isn't known never counts as a change. The mods that come with the game
// have no mark: they change with the game.
//
// A list or settings file that is there but can't be read is no empty one: that start goes on as it is, nothing is put back, what it
// began with never becomes the good setup, and an undo waits.
//
// Test runs: under the test hooks (TEST_HOOKS_ON) it does nothing unless XCX_SAFE_START=1, so test boots that change
// the mods per run neither get mods turned off nor move the good set.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "mod_settings.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SAFESTART_SETTLED_S 60   // seconds in the world after which a start counts as good
#define SAFESTART_SHOWN 8        // mods the offer names of each kind (more are counted)

// What was asked of this start: nothing; mods (a restart with them, which no count of crashes turns into one without); none;
// the last setup that worked (F1 > Mods, ui/catalog_mods_off.h), which is put back as after a crash, with the same undo.
enum { SAFESTART_USUAL, SAFESTART_WITH, SAFESTART_WITHOUT, SAFESTART_GOOD };

// main.c, once per normal start: after run_marker_check (it may write the report this reads) and before the mods start
// (mod_data_pages_install, rt_mods_start) and anything reads the lists. 1: this start is to run without mods, as the last ones
// crashed.
int mod_safestart_check(int asked);
// Whether the run before was a start with mods that hung until it was ended, before it had gone well, and didn't crash, and a mod is on
// now that a start without mods would leave out. Before mod_safestart_check: what mod_boot.c asks about.
int mod_safestart_hung(void);
// Whether there is a last setup that worked to go back to, and whether anything differs from it now. Looks at the files of
// every mod that is on, so once per press, not per frame. Menu thread. NONE too in a run that keeps no record.
enum { SAFESTART_GOOD_NONE, SAFESTART_GOOD_SAME, SAFESTART_GOOD_OTHER };
int mod_safestart_good(void);
// Whether the folder parent/id is the version of the mod that ran in the last start that went well (mod_journal_good). Any thread.
int mod_safestart_ran_good(const char *parent, const char *id);
// A save begins to load (mod_state.c: the title goes with one in the game data, or the game's own menu loads one). Any thread; only the first call in a run does anything.
void mod_safestart_save_loads(void);
// The lists of mods, or the files of a mod, are others now: the library calls it once they are written and before anything takes the
// change in. Any thread. Writes two small files when the setup isn't the one on record, else nothing.
void mod_safestart_switched(void);
// A mod that was on without running comes in now, as its library has just been made (wasm_make.h). Any thread. The setup is the same, but this
// run is watched from anew, and it doesn't make the setup the good one: the next start does.
void mod_safestart_came(void);
// Who says whether a mod that is on has not run in this start, as what it needs is still being made or is used from the next start on
// (wasm_make_waits): such a run doesn't make its setup the good one. NULL, as before the first call: none does.
void mod_safestart_waits(int (*waits)(void));

// mod-start.txt beside xcx.exe, NULL when its place is not known. It also holds the wish for one start (mod_boot.h):
// MOD_WISH_* (mod_boot.h). take reads it and removes it; one that can't be removed doesn't count, or every start
// from then on would follow it. set writes it (0: none) and returns 0 when it could not. The rest of the file is kept.
const char *mod_safestart_state_path(void);
int mod_safestart_wish_take(const char *path);
int mod_safestart_wish_set(const char *path, int wish);

// The offer, for the overlay. Menu thread.
enum {
    SAFESTART_BACK,           // the last setup that worked was put back: the rest of SafeStartOffer says what that changed
    SAFESTART_ASKED,          // the same, as the player asked for it
    SAFESTART_BARE,           // a start without mods crashed as well; nothing to choose
    SAFESTART_BARE_LOADING,   // the same, while a save was loading
};
typedef struct {
    int count;                       // more than SAFESTART_SHOWN: the rest are not named
    char id[SAFESTART_SHOWN][64];
    char name[SAFESTART_SHOWN][96];  // mod.json / mod.ini "name", else the id; the catalog knows the one in the menu's language
} SafeStartNames;
typedef struct {
    int kind;                 // SAFESTART_BACK ...
    SafeStartNames off;       // turned off: turned on since the good start
    SafeStartNames back;      // back to the version from the good start: updated since
    SafeStartNames updated;   // turned off: updated since, and that version is gone
    SafeStartNames on;        // turned on again
    SafeStartNames settings;  // their settings put back
    int order, cheats;        // the load order, the switched-on cheats put back
} SafeStartOffer;
// 1 while the offer waits for an answer, with it in *out.
int mod_safestart_offer(SafeStartOffer *out);
// The answer. keep: 1 closes the offer; 0 puts the player's files back as they were (those nobody has changed since) and
// returns 1 when every one went back, 0 when one could not (it says which in the log), -1 when nothing did, as one of the files can't
// be read or none could be written: asked again at the next start.
int mod_safestart_answer(int keep);

// ---- the parts below are the check itself, on given paths (tests/mod_safestart_test.py)
typedef struct {
    const char *mods_dir;     // where the three lists are
    const char *state_path;   // mod-start.txt
    const char *crash_path;   // crash.txt, NULL when there is none
    int64_t now_s;            // this start, Unix seconds
    const char *settings_dir; // mod-settings, NULL: no settings are kept
    int64_t hung;             // when the run before began, if it hung until it was ended (rt_hung_before), else 0
} SafeStartPaths;
// The check on those paths: reads the state, decides, puts the good setup back and writes the state. The result is
// mod_safestart_check's; mod_safestart_offer says whether there is an offer.
int mod_safestart_run(const SafeStartPaths *p, int asked);
// The run reached the world and stayed SAFESTART_SETTLED_S seconds: its setup is the good one now (one without mods changes nothing there).
int mod_safestart_settled(const SafeStartPaths *p);
// mod_safestart_hung on those paths.
int mod_safestart_hung_state(const SafeStartPaths *p);
// Whether a list of this mods folder names a mod that is there.
int mod_safestart_any_on(const char *mods);
// mod_safestart_good on those paths.
int mod_safestart_good_state(const SafeStartPaths *p);
// The run has begun to load a save.
int mod_safestart_loading(const SafeStartPaths *p);
// mod_safestart_switched on those paths, and a settings file of mod id that was saved (mod_settings_on_save); page NULL: any of its settings
// may apply in play. 1 when the record was written.
int mod_safestart_record(const SafeStartPaths *p);
int mod_safestart_came_in(const SafeStartPaths *p);   // mod_safestart_came
int mod_safestart_setting(const SafeStartPaths *p, const char *id, const ModView *page);
// Forget the offer (tests, between runs).
void mod_safestart_reset(void);

#ifdef __cplusplus
}
#endif
