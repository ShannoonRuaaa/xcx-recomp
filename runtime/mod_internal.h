#pragma once
#include <stddef.h>
#include <stdint.h>
#include "mod_settings.h"
// MOD_LIMIT, the Lua mods that run at once, is in mod_settings.h: the Mods tab's views are sized by it too.
#define MOD_REQUIRES_MAX 16          // packages one mod.ini may require
#define MOD_SOURCE_LIMIT 65536
#define MOD_WASM_LIMIT (1u << 20)    // a .wasm script: what the builder takes (runtime/wasm_check.c, FILE_MAX)
#define MOD_WASM_MEMORY (1u << 20)   // and the largest memory it may declare (PAGES there)
#define MOD_LIST_BYTES 32768         // enabled.txt and catalog.txt: room for 256 ids of 64 characters, ample past MOD_LIMIT
#define MOD_MEMORY_LIMIT (1024u * 1024u)   // one Lua state
// All Lua states together: past it a mod is refused memory as past its own limit. 64 mods at their usual 30-40 KiB
// use about 2 MiB; this bounds the worst case well below 64 states at their own limit.
#define MOD_MEMORY_TOTAL (32u * 1024u * 1024u)
// A set of plan indexes (dependencies): one bit per package.
typedef struct { uint64_t w[(MOD_LIMIT + 63) / 64]; } ModSet;
static inline void mod_set_add(ModSet *s, int i) { s->w[i >> 6] |= 1ull << (i & 63); }
static inline int mod_set_has(const ModSet *s, int i) { return (int)(s->w[i >> 6] >> (i & 63) & 1); }
static inline int mod_set_within(const ModSet *s, const ModSet *of) {   // every member of s is in of
    for (int k = 0; k < (MOD_LIMIT + 63) / 64; ++k) if (s->w[k] & ~of->w[k]) return 0;
    return 1;
}
typedef void (*ModLog)(const char *message);
typedef struct {
    char id[65], version[32], name[97], diagnostic[257];
    char requires[MOD_REQUIRES_MAX][65];
    int require_count, rejected, enabled, api, json;   // api: 1, or 2 for game events and actions (mod_game.h); json: described by mod.json (no mod.ini)
    int in_play;   // its script may start and stop while the game runs (mods.c says so: nothing else of the mod waits for a start)
    int at_start;  // it has a part that only a start reads (mod_in_play.h)
    int local;   // "coop": "local" (coop=local): its effects stay in this game, so co-op partners need not have it (docs/lua-mods.md)
    int wasm;    // its script is a WebAssembly module (mod_wasm.h); source is the file's bytes
    ModSet dependencies;
    char *source;
    size_t source_size;
} ModPackage;
typedef struct { ModPackage mods[MOD_LIMIT]; int count, runnable; char root[4096],game_id[65]; } ModPlan;
typedef struct ModRuntime ModRuntime;
typedef int (*ModCancelled)(void);
ModPlan *mod_packages_read(const char *root, ModLog log);
ModPlan *mod_packages_look(const char *root, ModLog log);   // the same, with nothing published, and an empty plan when no package is on
void mod_packages_free(ModPlan *plan);
ModRuntime *mod_runtime_start(ModPlan *plan, ModLog log, ModCancelled cancelled);
int mod_runtime_event(ModRuntime *runtime, ModCancelled cancelled);
int mod_runtime_actions(ModRuntime *runtime,ModCancelled cancelled);
// The player changed which mods are on (now, as mod_packages_look read it): the scripts no longer in it stop and the new
// ones start, each alone; the others run on untouched. Scripts that belong to the start (not
// in_play, or with parts registered for the whole run) stay as they are until the next one. wait: leave one whose rules
// and data are not in yet for a later call. The number left waiting. On the mod thread only; now's sources may move.
int mod_runtime_switch(ModRuntime *runtime,ModPlan *now,int wait);
int mod_package_needed(const ModPlan *plan,int at);   // whether a mod of the plan that is on needs this one
int mod_runtime_made(const ModPackage *package);   // 1, or for a .wasm script 0 while its library is still to be made, -1 when it can't be (mod_engine.h, made)
int mod_runtime_action(ModRuntime *runtime,const ModAction *action);
void mod_runtime_stop(ModRuntime *runtime);
// Author mode (the MOD_AUTHOR_MODE setting; docs/lua-mods.md, "Author mode"): before mod_runtime_start, a seed other
// than 0 turns it on for that runtime. It does what the rules leave open, on purpose: the order between mods shuffled
// at each event, events held back a while, each script started again at each save load, only the floor of steps per
// listener, and gaps in e.seq. 0 turns it off.
void mod_runtime_author(unsigned seed);
int mod_runtime_author_on(void);   // the mode the running runtime started with (the Mods tab's line)
