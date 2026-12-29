// The mod catalog's restart bar: "N changes apply at the next start" with Restart now, over the catalog's
// tabs (ui/catalog_window.cpp) and at the top of F1 > Mods (ui/mods_page.cpp). Restart now starts the game again at
// once at the title; with a save loaded it asks first, and starts on "Restart after the next save" (the model:
// mod_catalog_restart.h). Menu thread only.
#pragma once

// Draws the bar across the space left when a change waits for the next start, or while a restart waits for a save or
// is under way; draws nothing otherwise. Returns whether it drew. page: at the top of F1 > Mods, which goes to its top
// and puts the cursor on the bar's button when the restart's state changes while it is open.
bool catalog_restart_bar(float scale, bool page = false);

// Restart now from elsewhere (the load order on F1 > Mods): the bar's next draw does what its own button does (asks first
// in the world, waits for a data merge). Nothing when no change waits for the next start.
void catalog_restart_request(void);
