// A mod's page in the mod catalog: on the left the name, the action bar (on / off), the chips and three tabs (Overview,
// Versions, Credits); on the right the gallery, Compatibility and Performance. Drawn by the catalog window
// (ui/catalog_window.cpp) in place of its grid. Menu thread only.
#pragma once

#include "ui/catalog_kit.h"

// Opens the page of a row (cat_row).
void catalog_page_open(int row, const char *key = NULL);   // key: on the Settings tab, the cursor on that setting
// Back to the grid (B): the row the page showed stays the grid's cursor.
void catalog_page_close(void);
bool catalog_page_shown(void);
// A line beside the page's switch for a while: what the window has to say about the mod shown (a refused switch).
// plain: it is no fault (the player's own answer): dim, not amber.
void catalog_page_note(const char *text, bool plain = false);
int catalog_page_row(void);   // -1 when not shown
// The page just opened came by itself, after a wait: A, Enter and Space do nothing on it until they have been up for 0.4 s, so a
// press meant for the button that led here doesn't install the mod or restart the game.
void catalog_page_hold_a(void);

// The page in the space left in the window, height high. toggle: how the window turns a row on or off (through its
// confirm, cat_plan_toggle); cover_of: the cover the row's card shows (the window's loader).
void catalog_page_draw(float scale, bool pad, float height, void (*toggle)(int row),
                       kit::CardCover (*cover_of)(const CatRow *r));
// The footer's hints for the page, for the pane and state the pad is in (at most cap; returns how many).
int catalog_page_hints(kit::Hint *out, int cap);
// The page used B itself this frame (it closed something of its own): the window neither steps to another mod nor goes back.
bool catalog_page_holds_keys(void);
