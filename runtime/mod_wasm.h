// The logic of WebAssembly mods (runtime/mod_wasm.c): "script": "main.wasm" and "requires": ["wasm-mods"] in mod.json. The module hears
// the game's events on the mod thread, as a Lua script does, and asks for what the table tools/data/mod_calls.json lists.
#pragma once
#include "wasm_mod.h"

enum { MOD_WASM_STEPS = 200000 };   // a handler's, its own: other mods take nothing from it
void mod_wasm_init(void);           // before the mods start (rt_mods_start)

// What a mod's script gave last with show, for its draw (runtime/mod_draw.c), on any thread. shows: another number after every show.
// shown: 1 with the bytes when they are others than *version says, which is set to theirs; none given yet: 0 bytes.
uint32_t mod_wasm_shows(void);
int mod_wasm_shown(const char *id, uint32_t *version, uint8_t bytes[WASM_MOD_STATE], uint32_t *n);
