#pragma once
// Whether a mod in the mods folder can be turned on and off while the game runs: every part its mod.json names is read again when it is, and it
// has none of the folders that are read at the start. dir: the mod's folder. The mod catalog asks what to say (mod_catalog_source.c), the script host
// what to do (mods.c), and the maker of libraries whether a mod whose library came late may come in at once (wasm_make.c).
int mod_in_play(const char *dir);
