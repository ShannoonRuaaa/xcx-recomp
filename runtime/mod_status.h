// Status lines: one short line a runtime feature puts under its mod's row in the F1 Mods tab, and at the top of the
// mod's pane, about the save the game holds ("Level 3, 120 points to the next"). runtime/mod_status.c,
// docs/mod-status.md.
//
// The line is a ui_text.h id plus up to MOD_STATUS_ARGS whole numbers, formatted when the menu draws it, so it follows
// the menu language (en, ru, zh-Hans) even when the player changes it while the line shows. A line belongs to the mod
// state it was set in (mod_state_loads(), runtime/mod_state.c): once another save loads, a New Game starts or the mods
// are switched, it no longer shows, so a line about one save never shows beside another. The feature sets it again
// when it sees mod_state_loads() change.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "ui_text.h"

#define MOD_STATUS_ARGS 4     // whole numbers a line's text may use
#define MOD_STATUS_MAX 64     // mods with a line at once
#define MOD_STATUS_TEXT 256   // the longest line drawn, in bytes with its end

// Sets mod_id's line: text in the menu language, its %d taking args[0..nargs-1] in order, or %1$d..%4$d by place (for a
// translation that puts them in another order); %% is a percent sign. Any thread, but not while holding
// mod_state.c's lock (it reads mod_state_loads()). A status text's id starts with UI_MODS_STATUS_, so
// tests/menu_text_test.py checks that it fits MOD_STATUS_TEXT in every language. A mod id longer than 64 bytes, a
// text id out of range or nargs outside 0..MOD_STATUS_ARGS is logged and ignored. Past MOD_STATUS_MAX mods, a line
// from an earlier mod state makes room; when none is left, the call is logged and ignored.
void mod_status_set(const char *mod_id, UiTextId text, const int32_t *args, int nargs);
// Takes mod_id's line away (the feature has nothing to say, or was switched off).
void mod_status_clear(const char *mod_id);
// mod_id's line for the mod state now, in the menu language, cut at a whole character to fit cap: 1 with a line, 0
// (out empty) with none. For the menu, once per row drawn.
int mod_status_line(const char *mod_id, char *out, size_t cap);
// Lays out text with args as mod_status_line does, cut at a whole character to fit cap. Returns out.
const char *mod_status_format(const char *text, const int32_t *args, int nargs, char *out, size_t cap);
