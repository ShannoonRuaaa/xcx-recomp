// The programs that make a mod ready, among XCX Setup's own files on this PC: Clang and wasm2c for its library, or the Python that runs a
// builder (mod_make.h). No others are looked for: Setup's Clang is the one that built the game, so it fits it, and its Python has numpy.
#pragma once
#include "wasm_build.h"

enum { WASM_SETUP_TOOLS, WASM_SETUP_PYTHON };   // want
typedef struct {
    int want;           // set by the caller, before the first call
    WasmTools tools;
    char python[1300];
    char from[1300];    // the Setup folder, or its .AppImage: its programs must be unpacked first (wasm_setup_unpack)
    int packed;
} WasmSetup;

enum { WASM_SETUP_NONE, WASM_SETUP_OLD, WASM_SETUP_OK, WASM_SETUP_BROKEN };   // OLD: a Setup without wasm2c, from before the game made mods ready; never for Python, which all have
// Looks beside the game (some file sizes, nothing runs): where "setup" in xcx-install.json says, the folder the game
// lies in, the game's own, and what the in-game update downloaded. old: the ids of AppImages known to be OLD, a line each.
int wasm_setup_find(const char *game, const char *old, WasmSetup *t);
// An AppImage's programs into the folder dir, and the paths to them: OLD, OK (also for a Setup that needs none of it) or BROKEN, which
// a stopped one is too.
int wasm_setup_unpack(WasmSetup *t, const char *dir, int (*stop)(void));
