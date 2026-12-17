#pragma once
// Built-in mods (runtime/builtin_mods.c, docs/builtin-mods.md): the mods shipped inside xcx.exe.

// Puts the built-in mods' files in the mods folder as this build has them; a first install turns a part on only when
// its library.ini says default = on. At start-up, before any game-file mod is read (Lua mods are read earlier).
void builtin_mods_install(void);

// Whether this build ships the mod id: it can be turned off, never removed (the F1 Mods tab and runtime/mod_library.c).
int builtin_mods_ships(const char *id);
