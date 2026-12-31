// The mod catalog's window: one full-screen window over the game, opened from F1 > Mods, with the tabs Catalog (a card for every mod
// in the mods folder and in the library, and a page for each, ui/catalog_page.h), Collections (ui/catalog_tabs.h) and Load order. B (Esc) goes back to the F1 menu where
// it was, or to What's New. Also the F1 Mods tab's launch pad (a banner that opens the window, the line about mods that need attention, the mods that are
// on with quick toggles) and the one confirm both use when a switch changes other mods too. Menu thread only (ui/menu.cpp
// menu_overlay_frame).
#pragma once

// Opens the window on the Catalog tab, with no filter and no search; attention: with the "Needs attention" chip set (the launch pad's
// line). from: where it was opened, so B on a page opened from What's New or F1 > Game goes back there.
enum CatalogFrom { CATALOG_FROM_MODS = 0, CATALOG_FROM_NEWS, CATALOG_FROM_GAME };
void catalog_window_show(bool attention = false, CatalogFrom from = CATALOG_FROM_MODS);
void catalog_window_show_collections(void);   // the same, on the Collections tab
// What's New's button for a mod: opens the window on this mod's page, installed or not, on or off. B there closes the window, and
// what was under it shows again. The first look of a run has the mods read: the window says so until the mod is there. An id the
// catalog doesn't list, or one the library would have to name while it is out of reach, leads to the cards.
void catalog_window_open_mod(const char *id);
// The mod page's More by: back to the grid with every filter and the search cleared and only this author's mods.
void catalog_window_more_by(const char *author);
// The mod page's Remove was accepted for a mod whose card goes with its files: once it has, a line says so.
void catalog_window_leaves(const char *id, const char *name);
// Turns one part of a row (its key) on or off as the player asked; a refusal is said in the page's bar. Menu thread.
void catalog_window_set_part(int row, const char *part, int on);
bool catalog_window_shown(void);   // open: catalog_window_draw draws it in F1's place
void catalog_window_hide(void);   // the menu closed: F1 opens on the F1 menu next time
// In the open menu's frame, before the F1 menu's own window: draws the catalog when it is shown and returns true (the
// F1 menu then draws nothing this frame); false when it is not shown.
bool catalog_window_draw(float scale);
// Before the menu looks whether a text entry is up (ui/menu.cpp): takes the answer of the catalog's own search entry
// (menu_text_begin, for a pad), which ends that entry.
void catalog_window_text_poll(void);
// The F1 Mods tab's launch pad, at the top of its page (ui/mods_page.cpp mods_page). focus_first: the tab's first focus
// goes to the banner; returns true when it took it.
bool catalog_launch_pad(float scale, bool focus_first);
// Whether the pad shows all it has: while the mods are first read and the banner's covers loaded it is only a plate, and what
// comes under it waits, so nothing moves or fills in piece by piece.
bool catalog_launch_pad_ready(void);
// On F1 > Game, where features that are mods now had their rows: a notice for each of these mods that is installed (ui/option_rows.h
// opt_moved), which opens its page. B on the page comes back to that row.
void catalog_moved_rows(const char *const *ids, int n);
