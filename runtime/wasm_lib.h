// Loads the library made of a mod's .wasm (wasm_build.h). It is in mods-built/ beside the game. Its note, <SHA-256 of
// the .wasm>-<id of the key>.<dll or so>.json, names it, gives its own hash and its builder's, and is signed with this PC's key (wasm_key.h).
// Only a library whose bytes match a note this PC signed, and whose note names this game's own builder, is loaded, and never one from a mod's folder.
#pragma once
#include "wasm_mod.h"
#include <stddef.h>

const char *wasm_lib_dir(void);        // mods-built/ beside the game, "" when that is not known
int wasm_lib_there(const char *sha);   // 1 when wasm_lib_open would load the library of the module with this hash; nothing is loaded

// Why start, call or draw gave this code, as the end of a sentence about the mod ("read or wrote outside its memory").
const char *wasm_stop_text(int code, char *buf, size_t cap);

// The library of the module with this hash (a handle for plat_lib_close) and what it offers; NULL with why.
void *wasm_lib_open(const char *sha, const WasmModApi **api, const char **why);
