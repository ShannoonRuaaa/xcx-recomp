// The mod catalog's window: one full-screen window over the game, opened from F1 > Mods, with a card for every mod in the mods
// folder. B (Esc) goes back to the F1 menu where it was. Also the banner on F1 > Mods that opens it, and the confirm for a mod
// whose switch changes other mods too. Menu thread only (ui/menu.cpp menu_overlay_frame).
#pragma once

// Opens the window, with no filter and no search.
void catalog_window_show(void);
void catalog_window_hide(void);   // the menu closed: F1 opens on the F1 menu next time
// In the open menu's frame, before the F1 menu's own window: draws the catalog when it is shown and returns true (the
// F1 menu then draws nothing this frame); false when it is not shown.
bool catalog_window_draw(float scale);
// Before the menu looks whether a text entry is up (ui/menu.cpp): takes the answer of the catalog's own search entry
// (menu_text_begin, for a pad), which ends that entry.
void catalog_window_text_poll(void);
// The banner that opens the window, at the top of F1 > Mods (ui/mods_page.cpp mods_page). focus_first: the tab's first focus
// goes to it; returns true when it took it.
bool catalog_launch_pad(float scale, bool focus_first);
