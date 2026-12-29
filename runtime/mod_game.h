// What the Lua host (mod_runtime.c) reaches of the game, all through copies (runtime/mod_game.c): the game events a
// package listens for ("game.enemy.defeated" in its events table, api=2) and actions it asks for (host.action.*). The
// Lua host's tests stub this file (tests/mods).
//
// The game's threads never wait for Lua: an event is copied into a bounded queue (dropped and counted when it is full)
// and the mod worker is woken only if it can be without waiting.
#pragma once
#include "mod_feats.h"
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { MOD_GAME_KINDS = 16, MOD_GAME_FIELDS = 4, MOD_GAME_OWNERS = 64 };   // owners: at least the Lua host's MOD_LIMIT
// This build's limits for host.limits (mod_game.c checks them against mod_events.h): the event queue, the actions
// queue, actions done per frame, a toast's bytes.
enum { MOD_GAME_QUEUE = 64, MOD_GAME_ACTION_QUEUE = 32, MOD_GAME_ACTIONS_PER_FRAME = 8, MOD_GAME_TOAST_BYTES = 95 };

typedef struct {
    int kind;                      // mod_game_kind of name
    char name[24];                 // "enemy.defeated"
    int n;                         // fields
    char field[MOD_GAME_FIELDS][8];
    uint32_t value[MOD_GAME_FIELDS];
    uint64_t fired_ns;             // kern_now_ns when it fired (e.time, in ms: a steady clock, only differences mean anything)
    uint32_t seq;                  // the how-many-th event of its kind since the game started, dropped ones counted (e.seq)
} ModGameEvent;

int mod_game_kind(const char *name);   // an event's kind (1 ..< MOD_GAME_KINDS) by its name without "game."; 0 none
void mod_game_want(int kind);          // a package listens for it: queue it from now on
int mod_game_take(ModGameEvent *out);  // the mod worker: the oldest queued event; 0 when none
uint64_t mod_game_now_ns(void);        // the clock of fired_ns (author mode's hold on events)
void mod_game_set_wake(void (*wake)(void));   // mods.c: wakes the worker without waiting (NULL: none)
void mod_game_delivered(const ModGameEvent *e);   // the mod worker, after its handlers ran: with XCX_MOD_EVENTS_TEST=log,
                                                  // logs how long after it fired

// For a package (owner = its id). 1 done or queued; 0 refused (logged by the runtime).
int mod_game_answer(const char *owner, const char *name, uint32_t value);   // -1: the game asks no such question
int mod_game_flag(const char *owner, const char *name, uint32_t value);
int mod_game_give(const char *owner, uint32_t type, uint32_t id, uint32_t count);
int mod_game_toast(const char *owner, const char *text);
int mod_game_tutorial(const char *owner);   // mod_tutorials_ask

int mod_game_question(const char *name);           // 1 when the game asks it ("chest-bonus")
void mod_game_answers_drop(const char *owner);     // its script stopped, or starts again: its answers go

// A package's own flag, read back (host.flag). 1 with *value set; 0 when it declares no such flag (or the mod is off).
// A flag set by host.action.flag reads its new value from the frame it is applied.
int mod_game_flag_get(const char *owner, const char *name, uint32_t *value);
// A value of the package's own rules (its mod.json "logic", runtime/mod_rules.h), read back (host.value). 1 with
// *value set; 0 when its rules have no such value (or none loaded).
int mod_game_value_get(const char *owner, const char *name, uint32_t *value);


// For a script about to start while the game runs: whether the mod's rules and data are in (or left out for good): 1 yes, 0 not yet, -1 while
// its .wasm is made ready for this PC. And the save.loaded of the save being played, which it missed: 1 with it in e, 0 with no save loaded or
// its event still to come.
int mod_game_there(const char *owner);
int mod_game_loaded(ModGameEvent *e);
int mod_game_features_known(void);   // 0 early in a start, while a mod that needs a feature of this build is left out for that alone
// A package's feats (mod_feats.h). declare: 1, or 0 with the reason in err; drop: a package that never started takes them
// back. feat: 1 counted (raise 0 adds, 1 keeps the higher), 0 when the package declares no such feat.
int mod_game_feats_declare(const char *owner, const ModFeatSet *set, char *err, size_t cap);
void mod_game_feats_drop(const char *owner);
int mod_game_feat(const char *owner, const char *id, int raise, uint32_t value);

// The version of the package that wrote its part of the save that loaded last (save.loaded's saved_version). 1 with it
// in out; 0 when that save has no part of this package's (a New Game, or saved without it).
int mod_game_saved_version(const char *owner, char *out, int cap);

// Whether a package described by mod.json is let in as a data mod (romfs_mods_unmet: its requires, game_versions, all
// or nothing). A mod left out hears no game event and gets no answer or action taken, as its data is left out;
// nor does one switched off since the start. Remembered until the mods change (mod_rules_mods_generation).
int mod_game_let_in(const char *owner);
// Changes whenever mod_game_let_in may answer differently (the mods changed); never 0. The Lua runtime asks
// mod_game_let_in again only then (runtime/mod_runtime.c, let_in).
uint32_t mod_game_let_in_generation(void);

#ifdef __cplusplus
}
#endif
