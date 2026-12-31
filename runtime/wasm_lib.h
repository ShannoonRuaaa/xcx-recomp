// Loads the library made of a mod's .wasm (wasm_build.h). It is in mods-built/ beside the game. Its note, <SHA-256 of
// the .wasm>-<id of the key>.<dll or so>.json, names it, gives its own hash and its builder's, and is signed with this PC's key (wasm_key.h).
// Only a library whose bytes match a note this PC signed, and whose note names this game's own builder, is loaded, and never one from a mod's folder.
#pragma once
#include "wasm_mod.h"
#include <stddef.h>
#include <stdint.h>

const char *wasm_lib_dir(void);        // mods-built/ beside the game, "" when that is not known
int wasm_lib_there(const char *sha);   // 1 when wasm_lib_open would load the library of the module with this hash; nothing is loaded

// Why start, call or draw gave this code, as the end of a sentence about the mod ("read or wrote outside its memory").
const char *wasm_stop_text(int code, char *buf, size_t cap);

// The library of the module with this hash (a handle for wasm_lib_close) and what it offers; NULL with why. mod: whose it is, for wasm_lib_mod (NULL: not said).
void *wasm_lib_open(const char *sha, const char *mod, const WasmModApi **api, const char **why);
void wasm_lib_close(void *lib, const char *mod);   // mod as at its open; a NULL lib: nothing
// The mod whose library is loaded at base, NULL when none is. For the crash report (main.c), as the library's own name says
// nothing of it; two mods with the same file share one, and the first is named. Any thread, no lock.
const char *wasm_lib_mod(uintptr_t base);
