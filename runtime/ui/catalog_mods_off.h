// The box of a start without mods (runtime/mod_boot.h): "Started without mods" over the game, in the catalog's box look
// (ui/catalog_kit.h), with "Play without mods" under the cursor and "Restart with mods". mod_boot.c opens the F1 menu
// for it once the window shows frames; the menu draws it before anything else (ui/menu.cpp menu_overlay_frame). Menu
// thread only.
#pragma once
extern "C" {
#include "mod_boot.h"
#include "ui_text.h"
}

// Draws the box while it waits for its answer and returns true: the menu then draws nothing else this frame. *close: the
// player is done with it; the menu closes. false when there is nothing to show.
bool catalog_mods_off_draw(float scale, bool *close);

// The line that stands in the restart bar's place while such a start lasts ("This start is without mods ..."), across
// the space left, with Restart with mods at its right end; draws nothing and returns false in a start with mods.
// restart: Restart now was pressed elsewhere (ui/catalog_restart.h catalog_restart_request). cursor: its button takes the cursor.
bool catalog_mods_off_bar(float scale, bool restart, bool cursor = false);

// Starts the game again into what is asked for (mod_boot.h MOD_WISH_*): at once at the title, after a question while a save is loaded. The
// caller draws the question (catalog_mods_off_ask_draw) each frame in its own window; catalog_mods_off_bar does so itself.
void catalog_mods_off_restart(int into);
void catalog_mods_off_ask_draw(float scale);

// The last rows of F1 > Mods: "Back to the last setup that worked", which restarts the game into it (or says that there is
// nothing to go back to), and "Restart without mods", each with the question while a save is loaded. A start without mods
// has the first alone: its line has "Restart with mods".
void catalog_mods_off_row(float scale);

// The word for a mod that is on (a card, a mod's page, the Mods tab) and the head over those mods: "On" and "On now", or
// in such a start "Next start" and "On from the next start with mods", as none of them runs.
static inline UiTextId catalog_mods_off_on(void) { return mod_boot_without_mods() ? UI_CAT_PAGE_NEXT_START : UI_MENU_ON; }
static inline UiTextId catalog_mods_off_on_head(void) { return mod_boot_without_mods() ? UI_CAT_RESCUE_ON_NEXT : UI_CAT_PAD_ON; }
