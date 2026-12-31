// The mod catalog window's tabs that are lists of sets of mods (ui/catalog_window.cpp draws the window and calls these), and the small
// pieces such tabs share. The box they ask in is the kit's (ui/catalog_kit.h). Menu thread only.
#pragma once
#include "imgui.h"

extern "C" {
#include "mod_catalog.h"
}

// The Collections tab's body, drawn inside the window under the sub-tabs. foot: the height the footer takes at the bottom.
void collections_tab(float scale, bool pad, float foot);
// The word the footer shows beside A there; NULL while there is no collection.
const char *collections_tab_hint(void);
// The word for X there, NULL while X does nothing A doesn't do.
const char *collections_tab_hint_x(void);
// Lets the tab start afresh: the catalog window was opened.
void collections_tab_opened(void);

// The same for the Profiles tab. A always does something there.
void profiles_tab(float scale, bool pad, float foot);
const char *profiles_tab_hint(void);
void profiles_tab_opened(void);
// The list of a profile's mods is longer than its pane: the right stick and PgUp / PgDn scroll it.
bool profiles_tab_scrolls(void);
// The text entry the tab asked for (menu_text_begin) has been answered: called before the frame draws, as the catalog's
// search is (catalog_window_text_poll), because the window is not drawn while the entry is up.
void profiles_tab_text_poll(void);

namespace cattab {

// The mod runs a script of someone else's.
bool runs_script(int row);
// "Runs a script: ..." with the mods of rows that do, quietly; nothing when none does. Not our built-in ones.
void scripts(const int *rows, int n);
// The tab was not drawn last frame (another tab or screen was up): reload and put the cursor back.
bool entered(int *last_frame);

}   // namespace cattab
