// Mods of the library that update by themselves: docs/mod-catalog-code.md, "Updates by themselves".
#pragma once

// main.c, once the mods run: a thread that waits until the world is up and calm, looks at the library once a day and lets the new versions
// wait for the next start. Nothing is started when this start has no such updates: without mods, under RecompLauncher, in the split
// screen's second game or a second copy in this folder, or driven (a script or a test plays) without XCX_MOD_AUTO_UPDATE.
void mod_auto_update_start(int driven);
