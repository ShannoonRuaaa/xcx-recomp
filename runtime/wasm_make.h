// The game makes the libraries of mods with a .wasm itself (wasm_build.h), with XCX Setup's compiler (wasm_setup.h), on a thread of its own
// at low priority. They go to mods-built/ beside the game (wasm_lib.h). A mod is left out whole until its library is there (romfs_mods.c, judge).
#pragma once

// The list of mods asks here from now on (romfs_mods_builder). makes 0: only says which libraries are there (--check-mods).
// ended (or NULL) is called on the maker's thread after each library that is made or can't be, once the list knows how it went.
void wasm_make_init(int makes, void (*ended)(void));
void wasm_make_stop(void);   // the game ends: the tool at work is ended, a second at most. For any exit, a crash or a signal too: no lock
