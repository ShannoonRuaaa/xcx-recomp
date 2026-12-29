// Tutorials of the player's mods, and of ours made only of rules and a script (docs/tutorials.md, "From any mod"): mod.json's "tutorial" of each mod that is on, opened
// in the game's own tip window (tutorials.h) once in a save, when the mod's rules or script ask for it, or as the mod is
// first on ("opens": "start").
#pragma once
#include "cpu.h"

// Any thread: the mod whose id this is wants its tutorial shown. It opens when the field is free, the first time in this save;
// asking again does nothing. 0 when no save is loaded or too many mods asked.
int mod_tutorials_ask(const char *owner);
int mod_tutorials_waiting(void);   // any thread: one waits for the field, so what hides it must be known (game_field.c)
// Every game frame on the game thread (dev_warp.c rt_dev_warp_frame); the registers are put back.
void mod_tutorials_frame(Cpu *c);
