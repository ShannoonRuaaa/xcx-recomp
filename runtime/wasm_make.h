// The game makes the libraries of mods with a .wasm itself (wasm_build.h), with XCX Setup's compiler (wasm_setup.h), on a thread of its own
// at low priority. They go to mods-built/ beside the game (wasm_lib.h). The same thread makes the files of a mod that names a builder
// (mod_make.h), one mod after another. A mod is left out whole until all of it is there (romfs_mods.c, judge).
#pragma once

// The list of mods asks here from now on (romfs_mods_builder). makes 0: only says which libraries are there (--check-mods).
// ended (or NULL) is called on the maker's thread after each library that is made or can't be, once the list knows how it went; made 1 for one
// made just now, 0 for one that was there or can't be made.
void wasm_make_init(int makes, void (*ended)(int made));
// 1 while a mod that is on has not run with what is made for it: that is being made, or came too late for this run. One that can't be made doesn't
// count, and one that did come in later (made 1 above) still does. Any thread.
int wasm_make_waits(void);
void wasm_make_stop(void);   // the game ends: the tool at work is ended, a second at most. For any exit, a crash or a signal too: no lock
