// What runs a mod's script beside Lua (runtime/mod_runtime.c): the order of the mods, their events, actions, faults, restarts and
// lines on the Mods tab are the runtime's; an engine loads one script and calls its handlers. mod_wasm.c is the only one there is,
// for a mod.json with "script": "main.wasm". Lua is built into mod_runtime.c. Everything here is the mod thread's.
#pragma once
#include "mod_game.h"
#include "mod_internal.h"
#include "wasm_mod.h"

// The handlers: these, and MOD_ON_GAME + an event's kind (mod_game_kind).
enum { MOD_ON_INIT, MOD_ON_STARTED, MOD_ON_SETTINGS, MOD_ON_GAME, MOD_ON_ALL = MOD_ON_GAME + MOD_GAME_KINDS };

// The runtime's answer to what a script asks for. NULL: answered, in *out; else why the mod is stopped for asking.
typedef const char *(*ModEngineAsk)(void *mod, const WasmModAsk *ask, uint32_t *out);

typedef struct ModEngine {
    // Each gives why (for the log and the Mods tab) when it fails.
    void *(*open)(const ModPackage *package, ModEngineAsk ask, void *mod, char *why, size_t cap);
    int (*start)(void *script, char *why, size_t cap);   // from the beginning: its memory as the file has it, no handler run
    int (*call)(void *script, int on, const ModGameEvent *e, uint32_t seq, char *why, size_t cap);   // e: NULL but for a game event
    int (*hears)(void *script, int on);
    int (*settings_changed)(void *script);   // 1 when a setting of the mod's page is another than at the last call
    size_t (*memory)(void *script);
    void (*close)(void *script);
    // Whether open has what it needs, which may be made while the game runs: 1 yes, 0 not yet, -1 it can't be made (open says why).
    int (*made)(const ModPackage *package);
} ModEngine;

void mod_runtime_engine(const ModEngine *wasm);   // before mod_runtime_start; without it a mod with a .wasm script does not start
