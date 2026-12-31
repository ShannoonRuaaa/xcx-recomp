// In-game updates, the screens (runtime/update_check.c has the data): the version plate in the F1 menu's title strip,
// its footer hint, the update window over F1, and the title screen's card. All drawn on the present path; none of it
// touches the network (upd_status reads a snapshot).
//
// The way in is the version at the top right of the F1 title strip: while a newer release is out it becomes a small
// plate, "0.2.0 · 0.2.1 available" with a mint dot (amber and "important fix" for a release marked critical), and Y on a
// pad, U on the keyboard or a click opens the update window. Under RecompLauncher it reads the full version text, then
// "· RecompLauncher" (the launcher does the updating, and its rules forbid a check of ours) and opens What's new, the
// installed version's notes, when the install has them.
// version: the F1 menu's full version text (menu.cpp menu_version, with the build hash and the game version), which the
// plate would otherwise hide: the window's "You have" row shows it.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "imgui.h"

// Once per overlay frame, before the menu decides whether it has anything to draw: notices the title screen (it starts
// the day's check, upd_title_screen) and runs the card's clock. A load and a compare while nothing changes.
void upd_ui_tick(bool menu_open);
// The card is on screen: the overlay has something to draw.
bool upd_ui_live(void);
// The card, drawn at the left of the 16:9 picture (X, Y its top left, H its height in pixels); pad: the last input
// was a pad (the prompt shows Minus and Plus, else F1).
void upd_ui_card(ImDrawList *dl, float X, float Y, float H, bool pad);

// The title strip's plate, in the Game look: right-aligned to right, centered on cy, text of size fs (today's version
// text's), scale the menu's; pad: the last input was a pad (the Y cap, else U). With nothing newer (or the check off) it
// draws the version text with the same key, which opens the status window; while the version the
// last update replaced is kept, "0.2.1 · 0.2.0 kept", which opens the update window with Go back.
void upd_ui_plate_game(const char *version, float right, float cy, float fs, float scale, bool pad);
// The same in the Classic look, on the title line, right-aligned in the window.
void upd_ui_plate_classic(const char *version, bool pad);
// "See 0.2.1" for the footer's hints (the Game look's hint line) while a newer release is out; false otherwise.
bool upd_ui_see(char *out, size_t n);
// Y (or U while no text field has the keyboard) opens the update window while a newer release is out or an older version
// is kept (Go back, the check's status and Check now), else the status window (how the check stands, with Check now);
// under RecompLauncher What's new, when the install has its notes. The menu calls it only while nothing else (a prompt, a
// popup, a list) has the input.
void upd_ui_keys(bool typing);

// The update window, the status window or What's new over F1, in the menu's style (look::on): one at a time, up until B,
// Esc or a choice.
bool upd_ui_window_up(void);
void upd_ui_window(const char *version, uint32_t w, uint32_t h, float scale, bool pad);
bool upd_ui_launcher(void);       // RecompLauncher started the game: the Game tab's row is greyed (its rules)

// What's new: the installed version's notice, features, mods, contributors and changes (update_check.h upd_whats_new) in the
// update window's frame, with a scrolled tab each for the features, the mods, the changes and the contributors. It opens once, at the title screen, on the first start of a version: the title screen asks for F1
// (upd_ui_take_open), which holds the game's input but is not drawn (upd_ui_alone), and closing the window closes F1
// again (upd_ui_take_close). From F1 the update and status windows have a button for it, and under RecompLauncher the
// plate opens it. A highlight that adds a setting is a button: Try it closes the window and F1 goes to that row
// (upd_ui_take_try, the row's key); so does one that names split screen, whose row is a button (opens: split-screen).
// One that names a window (opens: catalog) has Open: F1 goes to its Mods tab and the
// Mod Catalog opens over it (upd_ui_take_catalog). A mod is a button too:
// its page draws over What's new, which stays up. The strip on the contributors' tab links to F1's Credits tab (upd_ui_take_credits).
void upd_ui_whats_new(uint32_t w, uint32_t h, float scale, bool pad);
bool upd_ui_alone(void);              // the title screen's own What's new is up: draw no F1 behind it
bool upd_ui_take_open(void);          // F1 should open for What's new (polled while F1 is closed)
bool upd_ui_take_close(void);         // What's new closed and had opened F1 itself: close F1 (once)
const char *upd_ui_take_try(void);    // a row's key (a setting's, or a button's id) once after Try it, else NULL
bool upd_ui_take_catalog(void);       // once after an item's Open: F1 shows its Mods tab, the Mod Catalog over it
bool upd_ui_take_credits(void);       // once after the contributors' Credits link: F1 shows its Credits tab
// After Try it, Open or Credits, F1's next B or Esc comes back to What's new, once, with the cursor and the page where they were. Another tab or
// F1 closing drops that. back_tick: once per frame F1 is laid out, with its tab, moving while F1 is on its way to the row.
bool upd_ui_back_set(void);           // B leads back to What's new: the footer says so
void upd_ui_back_tick(int tab, bool moving);
bool upd_ui_back(void);               // B was pressed: What's new is up again; false when it wasn't set
