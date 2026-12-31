// The F1 menu's look, after the game's own menus: flat slate plates with cut corners, a slanted title tab, a tab band
// with a slanted selected tab, and the cursor as a cyan rim around a teal fill. Shapes only (no textures): every edge is
// straight, so anti-aliased polygons draw them as crisply as the game's own art. Sizes are in pixels at 1080 lines and
// take the menu's scale.
#pragma once

#include "imgui.h"

namespace look {

// The Menu style setting (XCX_MENU_STYLE, Game tab): on() is true for "game" (the default), this look, and false for
// "classic", the menu's earlier rounded look. latch() reads the setting (again only after the settings change,
// cfg_version) and is called once at the start of each menu frame, so a change made in the menu (its own row) takes
// effect at the next frame, never halfway through one.
void latch(void);
bool on(void);

// Colors measured from the game's menus.
// window body: the game's slate at 94 % (the game's own 86 % sits over a darkened backdrop; over the live field the HUD
// showed through it)
constexpr ImU32 kBody = IM_COL32(15, 18, 26, 240);
constexpr ImU32 kTitleTab = IM_COL32(52, 63, 80, 255);     // the slanted title tab
constexpr ImU32 kRule = IM_COL32(126, 219, 229, 140);      // the line under the title
constexpr ImU32 kLabel = IM_COL32(126, 219, 229, 255);     // group names, arrows
constexpr ImU32 kRim = IM_COL32(45, 247, 251, 255);        // the cursor's rim, the selected tab's underline
constexpr ImU32 kCursor = IM_COL32(16, 74, 82, 255);       // the cursor's fill
constexpr ImU32 kPlate = IM_COL32(46, 56, 72, 153);        // a row or button
constexpr ImU32 kPlateHover = IM_COL32(60, 74, 94, 200);   // a row or button under the mouse
constexpr ImU32 kBand = IM_COL32(30, 40, 56, 179);         // the tab band
constexpr ImU32 kTabOn = IM_COL32(32, 100, 112, 255);      // the selected tab
constexpr ImU32 kTabText = IM_COL32(170, 182, 194, 255);   // the other tabs' names
constexpr ImU32 kPill = IM_COL32(32, 120, 128, 255);       // the mark before a group name
constexpr ImU32 kText = IM_COL32(236, 240, 244, 255);      // the game's near-white
constexpr ImU32 kDisabled = IM_COL32(96, 103, 116, 255);   // a row that cannot be changed
constexpr ImU32 kCap = IM_COL32(236, 238, 241, 255);       // a button cap in the hint line
constexpr ImU32 kCapText = IM_COL32(26, 29, 34, 255);

// A rectangle with its top-left and bottom-right corners cut by cut pixels.
void plate(ImDrawList *dl, ImVec2 a, ImVec2 b, float cut, ImU32 col);
// The same shape's outline, th pixels wide, inside the rectangle.
void rim(ImDrawList *dl, ImVec2 a, ImVec2 b, float cut, ImU32 col, float th);
// The cursor: a teal plate inside a cyan rim (scale: the menu's).
void cursor(ImDrawList *dl, ImVec2 a, ImVec2 b, float cut, float scale);
// A row's or button's plate in its state: the cursor when selected, lighter under the mouse.
void row_plate(ImDrawList *dl, ImVec2 a, ImVec2 b, float cut, float scale, bool selected, bool hovered);
// A parallelogram leaning right by s pixels (the selected tab).
void slant(ImDrawList *dl, ImVec2 a, ImVec2 b, float s, ImU32 col);
// The same parallelogram's outline, th pixels wide, inside it (a tab under the cursor).
void slant_rim(ImDrawList *dl, ImVec2 a, ImVec2 b, float s, ImU32 col, float th);
// A tab square on the left with its right end slanted by s pixels (the title tab).
void title_tab(ImDrawList *dl, ImVec2 a, ImVec2 b, float s, ImU32 col);
// A group heading at p, w wide: the teal pill, the name in label cyan, a thin line to the end. Returns its height.
float group_head(ImDrawList *dl, ImVec2 p, float w, const char *name, float scale);
// A button cap with text t, its left edge at x, centred on cy; returns its width. round: a pad's face button (a disc);
// else a key or a shoulder button (a rounded box).
// With a pad in use the player's own icon of the button is drawn instead where there is one, two for a pair ("LB/RB").
float cap(ImDrawList *dl, float x, float cy, const char *t, float scale, bool round);
float cap_width(const char *t, float scale, bool round);
// Who draws those icons (button_caps.h): the button named t into [a, b], or with dl NULL only whether it has one.
typedef bool (*ButtonArt)(ImDrawList *dl, const char *t, ImVec2 a, ImVec2 b);
void button_art(ButtonArt draw);
// The right stick moved up and down: the player's icon as in cap, else a disc with R, an arrowhead over and under it.
float right_stick_cap(ImDrawList *dl, float x, float cy, float scale);
float right_stick_cap_width(float scale);

// A small slanted button with label t in text size fs and an arrowhead after it, for a card or strip that is itself the
// item (Try it, Credits); on: its card has the cursor or the mouse. The label and its arrowhead sit in the middle, with
// the same space to each slanted edge at half height. Every size is a whole pixel.
ImVec2 chip_size(const char *t, float fs);
void chip(ImDrawList *dl, ImVec2 a, const char *t, float fs, bool on);

// A button in the menu's look (Continue, Quit, a prompt's answers): a nav item like ImGui::Button.
bool button(const char *label, ImVec2 size, float scale);

// Text wrapped to the space left on the line's right (as ImGui's PushTextWrapPos(0) + TextUnformatted), in the current
// text color, but a line may also break between two Chinese, Japanese or Korean characters, not only at a space:
// ImGui's own wrap breaks only at spaces, so a Chinese line with one space (a mod name, then Chinese) broke there and
// left the rest of the Chinese run whole. No break before closing punctuation (U+3001, U+3002, U+FF0C, U+FF1A ...) or
// after an opening bracket. '\n' breaks a line. Text with no CJK in it wraps as ImGui's own does: at spaces, a word
// longer than the line cut where it overflows.
void text_wrapped(const char *text);
// The same into a draw list at o, wrapped to width at a font size; returns the height. dl NULL: only measures.
float draw_wrapped(ImDrawList *dl, ImVec2 o, float width, float size, ImU32 col, const char *text);
// Whether a line may break between the characters prev and c (code points) because one of them is Chinese, Japanese or Korean
// (ImGui's own wrap breaks at spaces only): not before closing punctuation or after an opening bracket. A space is a break of
// its own (not counted here).
bool cjk_break(unsigned prev, unsigned c);

}   // namespace look
