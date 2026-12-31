// Files a mod has the game make on the player's PC, from the player's own game files: "build" in its mod.json names one of the builders here
// (docs/mod-builds.md). A builder is a tool of ours that the game carries (mod_make.c), run with the Python of XCX Setup (wasm_setup.h) by the
// worker that makes the libraries of .wasm mods too (wasm_make.c). A mod only names a builder: none brings one, and none gives it arguments.
//
// What it makes lies beside the game, never in the mod's folder: mods-built/<builder>-<key>-<whose>/ with romfs/, laid out as a mod's, and
// made.json, which is signed for this PC (wasm_key.h) and has the hash of all files. The key is of the builder and of the game it read.
#pragma once
#include <stddef.h>

enum { MOD_MAKE_NONE = -1, MOD_MAKE_UNKNOWN = -2 };
// The builder that the mod in folder dir names: its number, NONE without a "build", or UNKNOWN for one this game does not have.
int mod_make_of(const char *dir);
const char *mod_make_name(int b);
int mod_make_parts(int b);     // of how many parts it tells when one is done

// The folder of what the builder made: 1, or 2 for what an older version of it made, which the game can still use; 0 when nothing is there,
// or not whole, or from another PC. Reads all of it (some MB).
int mod_make_there(int b, char made[1300]);
int mod_make_seen(int b);      // 1 when there is something, from a look at the names alone
int mod_make_any(int b);       // the same, what an older version of it made too
// The reason of the last try, when that would fail again: kept beside the results until the player asks for another one (mod_make_forget).
int mod_make_failed(int b, char *why, size_t cap);
void mod_make_forget(int b);
// Makes it, on the calling thread. python: Setup's. stop: asked while it runs. 1, or 0 with a sentence in why.
int mod_make_run(int b, const char *python, int (*stop)(void), char *why, size_t cap);
void mod_make_begin(void);     // none of its parts are done
int mod_make_done(void);       // how many parts of what runs now are done; any thread
void mod_make_tidy(int b);     // removes what older versions of the builder made on this PC, and why they failed
void mod_make_remove(int b);   // removes all this PC made with it: for the last mod that names it
