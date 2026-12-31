// Settings pages in two panes (ui/option_rows.cpp): option rows on the left, the selected (controller) or hovered (mouse)
// row's description on the right. Each row shows a setting of the cfg table (cfg.h) and changes it through cfg_set: A or
// a click steps it (toggle, next value), left and right step it. A row marks the default value, says "after restart" when
// the setting is read at start, and is greyed out with a note when an environment variable fixes it.
//
//   opt_begin("##screen", scale);
//   opt_toggle("XCX_MOTION", UI_MENU_MOTION, UI_MENU_MOTION_DESC);
//   opt_end();
//
// key: the setting's XCX_ name, which must have a cfg_meta row. Present path only (ImGui).
#pragma once
#include "imgui.h"

extern "C" {
#include "ui_text.h"
}

void opt_begin(const char *id, float scale);
void opt_end(void);
// The height the next pages leave free under their panes (the menu's bottom row).
void opt_reserve_bottom(float h);
// The next page's first row takes the controller's cursor (opening the menu, switching tabs).
void opt_focus_first(void);
// For a page that draws items of its own above its rows: true when opt_focus_first was asked for; the caller gives one of
// its own items the cursor and the rows leave it alone.
bool opt_take_focus_first(void);
// Right after the Begin of a window whose cursor we place ourselves: when the window has just appeared, Dear ImGui's own
// pick of its first item is dropped. It would take the cursor back a frame later.
void opt_keep_cursor(void);
// Such a page, before its opt_begin, for each of its own items that has the mouse (hovered) or the cursor: the description
// pane shows desc. The mouse's item wins over the cursor's, among these and against the rows.
void opt_desc(UiTextId desc, bool hovered);
// The row of key (or button id) takes the cursor, scrolled into view, when it is next drawn.
void opt_focus_key(const char *key);
bool opt_focus_pending(void);   // opt_focus_key's row has not been drawn yet
const char *opt_focus_wanted(void);   // that row's key, "" when none is pending
// The next row is greyed out like one the environment fixes, with note under its label and in its description.
void opt_disable_next(UiTextId note);
void opt_disable_next_raw(const char *note);   // the same with a note of the caller's (kept until the row is drawn)
// Greyed out with note in its description only, no line under the label: the page says it once for all its rows.
void opt_disable_next_quiet(const char *note);
// The last opt_* row drawn has the cursor or the mouse on it.
bool opt_row_current(void);
// The next row is a sub-row of the one above: indented, with a connector from the row above to its left edge.
void opt_indent_next(void);

// Page text that is not a row: a group heading in the accent colour, a wrapped paragraph (warn: the warning colour).
void opt_group(UiTextId title);
void opt_group_raw(const char *title);   // a group heading not from ui_text (a cheat list's)
void opt_section(const char *title);     // a section heading on a page of ImGui widgets (Mods): follows the Menu style
void opt_scale(float scale);             // the menu's scale for this frame: headings drawn outside opt_begin use it
void opt_text(UiTextId text, bool warn = false);

// The return value of every row: true when it changed the setting this frame.
// inverted: the row shows "on" while the key is 0 (a setting whose key names the opposite).
bool opt_toggle(const char *key, UiTextId label, UiTextId desc, bool inverted = false);
// One name per value of the key's cfg_meta values list, in its order. When the key has no fixed default (an empty
// def), names[0] is the automatic choice (the key unset) and names[1..] follow the values. note: a short line under
// the value in place of the "default" mark (NULL: none).
bool opt_choice(const char *key, UiTextId label, const UiTextId *names, int n, UiTextId desc,
                const char *note = nullptr);
// A choice over a list the caller builds (devices, window sizes): values[i] is written, names[i] shown; "" means the key
// unset. cur: the index in effect, -1 to find cfg_value(key) in values (no match: the value shown as it is).
bool opt_choice_list(const char *key, UiTextId label, const char *const *values, const char *const *names, int n,
                     UiTextId desc, int cur = -1, const char *note = nullptr);
// A short line under the next row's label, in the row itself; a grayed row shows its note there instead.
void opt_hint_next(UiTextId hint);
// The next opt_choice / opt_choice_list row lists the values whose bit is set in greyed (bit i = values[i]) but can't
// pick them ("greyed, not hidden"): stepping onto one shows it greyed with why under it and writes nothing; leaving
// the row, or stepping on, drops it. A value the setting already holds that is greyed is drawn greyed too.
void opt_choice_disabled_next(unsigned greyed, const char *why);
// The names the next opt_choice_list row's credit line uses for its values, where the row shows more than the name
// ("Co-op (alpha)", credited as "Co-op by ..."): as many as the row's values, kept until the row is drawn.
void opt_choice_credit_names_next(const char *const *names);
// A row that runs an action: true on A or a click. id: unique on the page and not a setting ("##copy_info"); value:
// shown on the right ("" none).
bool opt_button(const char *id, UiTextId label, UiTextId desc, const char *value = "");
// The same with the caller's own label and description, shown as they are.
bool opt_button_text(const char *id, const char *label, const char *desc, const char *value);
// A notice where a row used to be: name, then quietly where it went, with no plate until the cursor or the mouse is on it. True on
// A, Enter or a click, which goes there. The texts are the caller's own.
bool opt_moved(const char *id, const char *name, const char *where, const char *desc);
// The cursor is on such a notice, drawn since the last call: the footer says Open instead of Change.
bool opt_on_moved(void);
// An on / off row over a list the caller builds, not a setting (a cheat, a mod). id: unique on the page, not a setting;
// label and desc are shown as they are. Returns true when the player flipped it; the caller keeps the state.
// opt_disable_next greys it out as any row.
bool opt_row_text(const char *id, const char *label, const char *desc, bool on);
// A choice over a list the caller builds, not a setting (a group of cheats): names[cur] shown, names[0] first (Off).
// id, label and desc as for opt_row_text. Returns the index the player stepped to, or -1 when unchanged.
int opt_choice_text(const char *id, const char *label, const char *desc, const char *const *names, int n, int cur);
// A whole number from lo to hi the caller keeps, by ones, and faster while left or right is held over a long range. id,
// label and desc as for opt_row_text. Returns the number the player stepped to, cur when unchanged.
int opt_number_text(const char *id, const char *label, const char *desc, int lo, int hi, int cur);
// The next opt_row_text, opt_choice_text or opt_number_text row takes a mark of the caller's (a cheat on until the next start only):
// note, when not NULL, shows under its value in place of the "default" mark, and the game's X button
// (ImGuiKey_GamepadFaceUp, whichever pad button is bound to it) on the selected row or a right-click on the row asks to
// flip it. opt_mark_flipped: the last such row was asked this frame. A grayed-out row takes no mark.
void opt_mark_next(const char *note);
bool opt_mark_flipped(void);
// A wrapped line of text that is not from the catalog (a path).
void opt_text_raw(const char *text);
// lo..hi in steps of step (left and right held for a second go ten times as fast); fmt formats the value ("%.0f %%").
bool opt_slider(const char *key, UiTextId label, float lo, float hi, UiTextId desc, float step = 1,
                const char *fmt = "%g");

// Binding rows (remapping on the Controls tab): a label, sub (NULL none) as a smaller, dimmer line under it, and its
// cells first..last of 0, 1 (keys) and 2 (the controller), each selectable on its own (left / right move between them).
// opt_bind_header: the column titles above them.
// opt_bind_row: key is the setting's name without XCX_ (BIND_A; the description names it when the environment sets it);
// cells is indexed by the cell's number; note (NULL none) follows the description. Returns the cell A / Enter / a click
// activated (0..2), 10 + the cell Delete, Backspace or X cleared, or -1. opt_focus_key("<key>#<cell>") puts the cursor
// on a cell. opt_disable_next grays the row out: its cells only show their description.
void opt_bind_header(const UiTextId cols[3], int first, int last);
int opt_bind_row(const char *key, const char *label, const char *sub, UiTextId desc, const char *const cells[3], int first,
                 int last, const char *note = nullptr);

// xcx.ini is written a moment after the last change (a held slider would rewrite it every frame) and when the menu
// closes. opt_save_tick: on every frame the menu lays out; force: write now if anything is pending. 1 while a write is
// pending.
int opt_save_tick(int force);
// A change made outside a row (Reset, F10): xcx.ini is written as after a row's change.
void opt_save_soon(void);

// Test hooks (test_hooks.h). XCX_MENU_GEOM=1 logs each row's value column as the page draws it
// ("menu: row geom <key>: ..."), again whenever it changes and on each new page. opt_row_arrow: where the left (dir < 0)
// or right arrow of key's row was drawn last frame, in screen pixels; false when it was not drawn.
bool opt_row_arrow(const char *key, int dir, float *x, float *y);
