// The safe start's box (runtime/mod_safestart.h): the game crashed after the mods were changed, and what was put back,
// a row for each kind, in the catalog's box look (ui/catalog_kit.h), with "Keep it this way" under the cursor and "Put my
// changes back". Or: a start without mods crashed as well, with OK. The safe start opens the F1 menu for it once the window
// shows frames (before the title screen); the menu draws it before anything else (ui/menu.cpp menu_overlay_frame). Menu thread
// only.
#pragma once

// Draws the box while the offer waits (and the answer's line after it) and returns true: the menu then draws nothing
// else this frame. *close: the player is done with it; the menu closes. false when there is nothing to show.
bool catalog_safestart_draw(float scale, bool *close);
