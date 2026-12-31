// The mod catalog's UI kit (docs/mod-catalog-code.md):
// the pieces its screens are built from, in the F1 menu's level-2 look (ui/menu_look.h): a full-screen window with a
// title tab and sub-tabs, a box that asks, a card, a filter chip, a slanted button, a footer of button hints, and a grid of cards
// that a pad (D-pad, A, X) and the mouse both drive. Sizes are in pixels at 1080 lines times
// the menu's scale. The pieces draw the Game look only: the catalog has no Classic style (look::on() is for the F1
// menu's own pages).
#pragma once

#include "imgui.h"

extern "C" {
#include "mod_catalog.h"
}

namespace kit {
ImU32 health_dot(const CatRow &r);   // red, amber or green; dim while it can't be told yet (CatRow.unsure)

// Colors the catalog adds to the menu's.
constexpr ImU32 kCaution = IM_COL32(240, 140, 120, 255);        // caution salmon: an install that failed, an action that deletes
constexpr ImU32 kMakerOurs = IM_COL32(126, 219, 229, 255);      // the maker bar: label cyan = ours
constexpr ImU32 kMakerCommunity = IM_COL32(155, 127, 214, 255); // violet = community
constexpr ImU32 kHealthOk = IM_COL32(60, 207, 142, 255);
constexpr ImU32 kHealthNote = IM_COL32(224, 180, 86, 255);
constexpr ImU32 kHealthBlocked = IM_COL32(226, 74, 66, 255);    // the game's failure red; also the NEW tag
constexpr ImU32 kDim = IM_COL32(159, 176, 191, 255);            // a tagline, a crumb, a badge's text
constexpr ImU32 kBadge = IM_COL32(40, 50, 66, 230);             // a flat badge's plate
constexpr ImU32 kUpdatedFill = IM_COL32(29, 107, 117, 235);     // UPDATED: a teal plate, its rim the label cyan
constexpr ImU32 kUpdateFill = IM_COL32(42, 74, 31, 235);        // an update: the mod page's Update button
constexpr ImU32 kUpdateRim = IM_COL32(127, 208, 96, 255);
constexpr ImU32 kChipOn = IM_COL32(32, 100, 112, 255);          // a chosen chip (teal; 1 px cyan rim)
constexpr ImU32 kOnFill = IM_COL32(22, 112, 116, 255);          // the plate of the check mark on a mod that is on (on_mark)

// ---- the window
// A full-screen window over the dimmed game: the body with cut corners, the slanted title tab with title, the cyan
// rule, small ring marks, and crumb (dim, at the right of the title line; NULL: none). Draws nothing and
// returns false when ImGui refuses the window. Always pair with window_end. id keeps ImGui state apart per screen.
bool window_begin(const char *id, const char *title, const char *crumb, float scale);
void window_end(void);

// The sub-tabs under the title (the map screen's band): LB / RB tiles (Q / E keys) at the ends, the names spread
// between, the chosen one a slanted teal plate with a cyan underline. LB / RB and clicks change *sel; returns true on
// the frame it changed. pad: the device used last shows its buttons (LB / RB) or keys (Q / E).
bool subtabs(const char *const *names, int n, int *sel, float scale, bool pad);

// ---- the box: every modal box of the catalog
// An opaque box in the middle of the screen over the page, dimmed to 0.72 black behind it; 1 px border, 36 x 28 px
// padding, square corners. Open it with ImGui::OpenPopup(id); width: pixels at 1080 lines. Returns true while it is up;
// box_end only then. (A modal is an ImGui popup, so its plate is ImGuiCol_PopupBg, not WindowBg: the box sets both.)
constexpr ImU32 kBoxRim = IM_COL32(126, 219, 229, 90);
constexpr ImU32 kBoxCaution = IM_COL32(240, 140, 120, 115);   // the border of a box that asks about something that can't be undone
bool box_begin(const char *id, float width, float scale, ImU32 border = kBoxRim);
void box_end(void);
// What goes in it, in the game's choice-box look.
// One answer, centered, width pixels at 1080 lines: the standard cursor (a teal fill with cyan corner brackets) when the
// cursor is on it, a plate under the mouse. first: the cursor starts there. Returns true when pressed.
bool choice(const char *label, float scale, bool first, float width = 360, bool caution = false);   // caution: salmon text
// text in the middle, wrapped to the box's width, each line in the middle by itself.
void centered(const char *text, ImU32 col);
// The thin cyan line under a prompt.
void rule(float scale);
// B or Esc: shut the box.
bool cancelled(void);

// A button at the right end of a bar (Restart now) from a to b, with its A cap (Enter) while the cursor is on it; the width
// its label needs. disabled: drawn dim, never pressed. main: what the screen is for, lit without the cursor too.
bool bar_button(const char *id, const char *label, ImVec2 a, ImVec2 b, float scale, bool disabled, bool main = false);
float bar_button_width(const char *label, float scale);

// ---- pieces (nav items: the D-pad and the mouse reach them; A or a click presses them)
// A filter chip: slanted by 6 px, its label and then count (label cyan; count < 0 shows none). on: teal with a 1 px
// cyan rim. Returns true when pressed.
bool chip(const char *label, int count, bool on, float scale);
// A slanted button. size.x 0 = fit the label.
bool slant_button(const char *label, ImVec2 size, float scale, bool caution = false);   // caution: salmon text
// A pick list: a slanted button showing shown ("Category: Any"); A or a click opens the list of its choices
// under it, in the box's look (opaque, 1 px kBoxRim), the cursor on the current choice. Up / Down move (it scrolls past
// ten rows), A or a click picks, B or Esc closes it unchanged; after either the cursor is back on the button. Each choice
// is a label and a count at its right in label cyan (count < 0: none); the chosen one's label is label cyan. id: a
// stable name (the button's ImGui id, so it keeps the cursor while its text changes). *sel in/out; returns true on the
// frame a different choice was picked.
struct PickItem {
    const char *label;
    int count;
};
bool pick_list(const char *id, const char *shown, const PickItem *items, int n, int *sel, float scale);
// True while a pick list is open (and on the frame it closed): the window leaves B and its footer to it.
bool pick_list_open(void);
// A flat badge at p (its text in col, 0 = kDim, on a dark plate); returns its width. on: a small check mark before the text, for a
// mod that is on in a list that also has others.
float badge(ImDrawList *dl, ImVec2 p, const char *text, float scale, ImU32 col = 0, bool on = false);
float badge_width(const char *text, float scale, bool on = false);
// The mark of a mod that is on: a white check on a teal plate with a cyan rim, its top right corner at p; returns its
// width. In a start without mods none of them runs: the check is on a dark plate then, with "Next start" beside it. A mod
// that is off has no mark.
float on_mark(ImDrawList *dl, ImVec2 p, float scale);
float on_mark_height(float scale);
// The pattern a card with no cover picture shows: a motif (CAT_MOTIF_*) in its hue over a dark field.
void cover_pattern(ImDrawList *dl, ImVec2 a, ImVec2 b, int hue, int motif, int seed);
// A card's cover picture: the texture and the part of it the 16:9 cover shows; tex 0 = none (the drawn pattern).
struct CardCover {
    ImTextureID tex;
    ImVec2 uv0, uv1;
};
// Where cards get their cover pictures (the catalog window's loader, ui/catalog_covers.h), asked for every card drawn
// (it answers at once from its cache). Until it is set, or while it answers tex 0, a card shows its pattern.
void set_cover_source(CardCover (*cover_of)(const CatRow *r));
// What a card says besides its row: the window decides it (set_state_source), card_draw only draws it.
enum {
    CARD_TAG_SWITCH = 0,   // on_mark on a mod that is on, nothing on one that is off
    CARD_TAG_GET,          // an action it offers ("Install", "Get it from ..."): label cyan with a 1 px rim
    CARD_TAG_WAIT,         // the same action while it can't be done: grey, no rim
    CARD_TAG_JOB,          // the library works on it ("Installing... 42%"): white with a rim, and the bar under the cover
};
struct CardState {
    int tag = CARD_TAG_SWITCH;
    char tag_text[128] = "";    // the tag's words (not for CARD_TAG_SWITCH)
    float progress = -1;        // 0 to 1: a bar along the cover's lower edge; -1 none
    char line[480] = "";        // in place of the tagline: why an install failed, why it can't be installed
    ImU32 line_col = 0;
    bool away = false;          // the filter no longer lists it; it stays, dimmed, until the filter changes
};
// Where cards get their state, asked for every card drawn. Until it is set a card shows its check mark or "Install".
void set_state_source(void (*state_of)(const CatRow *r, CardState *s));
// One card, drawn at a, w wide (its height: card_height): the cover with the maker bar at its left edge, the name, up to
// two lines of its tagline, then the categories (up to two) and the author. focused: the cursor rim. Draw only: grid() makes
// the nav item. The name is white in every state; the cover of a mod that is off is dimmed. An Available row (CAT_F_AVAILABLE: in the
// library, not installed) is drawn quiet: a darker cover, an "Install" tag in the check mark's place and no health dot.
void card_draw(ImDrawList *dl, const CatRow *r, ImVec2 a, float w, float scale, bool focused, bool hovered);
float card_height(float w, float scale);
// text in one line, cut with "..." to fit w at size fs.
void fit_text(ImDrawList *dl, ImFont *f, float fs, ImVec2 p, ImU32 col, const char *text, float w);
// The same over two lines, line apart.
void fit_text2(ImDrawList *dl, ImFont *f, float fs, ImVec2 p, float line, ImU32 col, const char *text, float w);
// Megabytes as a player reads them: "14", "2.6", "0.1" for anything smaller.
const char *megabytes(uint64_t bytes, char out[24]);
// How long a note stays, in seconds: least, and longer for one that takes longer to read.
double read_secs(const char *text, double least);
// The mods of a list in a box, one after the other, and how many there are besides. parts: the one part of each that is meant
// (CatPlan.turn_on_part), NULL for whole rows. col 0: the menu's text.
void names_line(const int *rows, const int *parts, int n, ImU32 col = 0);

// ---- over a mod's page
// The band over a mod's page (the map screen's): the mods LB / RB (Q / E) lead to at its sides, the page's own between them with its
// place in the list ("4 of 23", "" none). before, after: NULL when there is no other mod. Returns -1 or 1 when a side was
// clicked, else 0; the keys are the caller's.
int neighbors(const char *before, const char *here, const char *after, const char *place, float scale, bool pad);

// A row that opens something: a dot, the text in its color, the A cap. True when pressed.
bool link_row(const char *id, const char *text, ImU32 col, float scale);

// ---- the grid of cards
// rows: indexes for cat_row (cat_query's order). Lays out as many columns as fit min_w-wide cards in the space left
// (at least 1), in a child that scrolls and keeps the focused card in view. The D-pad and the stick move between
// cards (ImGui's nav), the mouse hovers and clicks. focus: the row index under the cursor (in/out; -1 none); kept on
// its card while the order changes. Returns the event of this frame.
enum { GRID_NONE = 0, GRID_OPEN = 1, GRID_TOGGLE = 2 };   // A or a click; X, Space or a right click
struct GridEvent {
    int type;          // GRID_*
    int row;           // its row (cat_row)
    int cursor = -1;   // the row of the card the cursor is on this frame, -1 when it is on no card (a chip, a button)
};
// Rows of their own look in place of the cards, one under the other.
struct GridRows {
    float (*height)(int row, float w, float scale);
    void (*draw)(ImDrawList *dl, int row, ImVec2 a, float w, float scale, bool focused, bool hovered);
};
GridEvent grid(const char *id, const int *rows, int n, int *focus, float min_w, float height, float scale, const GridRows *list = NULL);
// The grid takes the cursor onto its first card in the next frames, wherever the cursor is (a search answered: the
// results), or onto the card of *focus (focused). Tried for a few frames until that card has it.
void grid_take_cursor(bool focused = false);

// ---- the footer: a thin cyan line, then the hints on the left (caps for pad buttons or keys, each with its word).
struct Hint {
    const char *pad, *key;   // the cap on a pad ("A", "X", "LB") and on the keyboard ("Enter", "Space"); "" none: the word is a
                             // state, not a button, and is drawn dim ("Installing... 42%")
    const char *word;
    int spare = 0;           // without room for all: the hint with the highest goes first
};
// Hints that don't fit are left out: by spare, and the later one of two alike. The last, the way back, always shows.
// right: room at its end that something else takes.
void footer(const Hint *hints, int n, float scale, bool pad, float right = 0);

// The device used last, for the caps: true once a pad button was pressed, false after a key or a mouse click. The menu's own
// (menu_pad_last), which it keeps whatever is drawn: a window's caps are right in its first frame.
bool pad_last(void);

}   // namespace kit
