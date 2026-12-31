// What the files of a mod's page share (catalog_page.cpp, which draws it, and those that draw one of its tabs). Inside
// only: the rest of the menu uses catalog_page.h. Menu thread only.
#pragma once
#include <float.h>
#include <math.h>
#include <stdint.h>

#include <vector>

#include "imgui.h"

#include "ui/catalog_kit.h"

extern "C" {
#include "mod_catalog.h"
#include "mod_catalog_found.h"
#include "ui_text.h"
}

namespace catpage {

static inline float px(float v, float scale) { return roundf(v * scale); }

// ---- the look
static const ImU32 kBarFill = IM_COL32(17, 25, 35, 255), kBarRim = IM_COL32(36, 50, 61, 255);
static const ImU32 kOnText = IM_COL32(111, 224, 184, 255), kOffText = IM_COL32(200, 210, 220, 255);
static const ImU32 kPendText = IM_COL32(240, 192, 112, 255), kBadText = IM_COL32(255, 154, 138, 255);
static const ImU32 kSub = IM_COL32(159, 176, 191, 255);         // the line under a state, a caption
static const ImU32 kHead2 = IM_COL32(111, 214, 226, 255);       // the label over a group
static const ImU32 kBodyText = IM_COL32(223, 230, 238, 255);
static const ImU32 kTagline = IM_COL32(184, 196, 208, 255);
static const ImU32 kRuleDim = IM_COL32(36, 50, 61, 255);
static const ImU32 kTabLine = IM_COL32(67, 198, 212, 255);

extern const UiTextId kAppliesText[4];   // by CAT_APPLIES_*

// ---- the page's state
enum { TAB_OVERVIEW, TAB_SETTINGS, TAB_CHANGELOG, TAB_CREDITS, PAGE_TABS };
// Where the pad's cursor is on the left side: in the tab's body, on the tabs, or on the action bar.
enum { AT_BODY, AT_TABS, AT_BAR };
extern int g_row;            // the row shown, -1 none
extern char g_id[CAT_ID];    // its id: the page follows the mod when the rows are built again
extern int g_tab;            // TAB_*
extern int g_at;             // AT_*
extern int g_moved;          // the frame the cursor went from one of them to another: its press does nothing more
extern bool g_right;         // the right pane has the pad's focus
extern bool g_pad;           // this frame: the device used last is a pad (the caps the page's lines name)
extern float g_scroll_to;    // the body's scroll it moves to, -1 none

// What A can take in a document, as the D-pad stops at it: a works-with card (its block), or the version before (STOP_BACK).
enum { STOP_NONE = -1, STOP_BACK = -2 };
struct Stop { float y, h; int id; };
extern std::vector<Stop> g_stops;   // this frame's, by their place in the scrolling body
extern int g_stop;                  // the one under the cursor
struct Head { float y; int block; int level; };   // a document's heading: its top, for the section jumps

bool popup_open(void);
bool pressed(ImGuiKey pad, ImGuiKey key, bool repeat = false);
void cursor_to(int at);

// ---- the Settings tab (catalog_settings.cpp)
extern char g_focus_key[CAT_ID + 8];   // the row the cursor goes to at the next draw ("" the first one)
extern bool g_focus_new;               // the tab was just shown: the cursor goes to the settings
extern bool g_focus_btn;               // DOWN from the tabs into a Settings tab without rows: its first button takes the cursor
extern bool g_has_rows;                // the tab drew settings (none: A changes nothing there)
extern bool g_forget_ask;              // open the forget confirm at the next popup point
extern char g_note[256];               // a line under the buttons (a tutorial that can't be read, data forgotten)
extern double g_note_until;
void take_cursor(void);                // after a button of the tab: the cursor that came down from the tabs, while g_focus_btn
void note(const char *t);
bool has_tutorial(const CatRow *r);
void show_me(const CatRow *r);

// ---- the Parts tab (catalog_parts.cpp), in the place of Settings on a mod that comes in parts
struct PartAt {
    char key[CAT_ID];   // the part whose row has the cursor, "" none
    bool can, on;       // its switch works; it is on
};
extern PartAt g_part;
extern const char *g_row_word;   // the footer's word for A on the row under the cursor, NULL: Change
// Whether the page's mod comes in parts, so that its second tab is Parts: the parts that are here, those of the library's entry, or
// both. Not for one that is here in one piece while the library has it in parts: its tab is its own settings.
bool in_parts(const CatRow *r);
const CatSetting *part_setting(int row, const char *key);   // NULL: that part isn't here
void parts_body(int row, const CatRow *r, float scale);
const CatOwn *own_of_page(void);     // the files of the page's mod, NULL when they don't come from its own page
void own_card(const CatRow *r, float scale);   // ... on the Overview: each part and where it is, and a file that isn't the one it should be
void open_part_page(const CatRow *r, const char *page);   // a part's own page ("" the mod's) in the browser; the action bar says how it went
void ask_remove(const char *part);   // the action bar asks about removing one part (its key), or the whole mod ("")

// ---- small pieces
void heading(const char *t, float scale);   // a group's heading, with the menu's look
void wrapped(const char *t, ImU32 col);
void dot_line(const char *t, ImU32 dot, ImU32 col, float scale);   // a line with a colored dot before it
ImU32 hue_col(int hue);
void fade(ImDrawList *dl, ImVec2 a, ImVec2 b, ImU32 col, bool from_a);   // a thin line that fades out toward b, or toward a (from_a)
// Text drawn a letter at a time with sp pixels between letters.
float spaced_w(float size, const char *s, float sp);
void spaced_text(ImDrawList *dl, float size, ImVec2 at, ImU32 col, const char *s, float sp, bool bold);
float spaced_caps(char *s, float size, float em);   // s to upper case; returns its letter spacing, 0 (and s as written) with CJK in it
bool font_has(const char *t);                       // the font draws every letter of t
void monogram(ImDrawList *dl, ImVec2 c, float d, const char *name, float scale);   // a person's initials on a disc
// A section header: the title in spaced capitals between two lines. Returns its height; 0, and nothing drawn, for a
// title too long to leave the lines room. dl NULL: only measured. title is changed to capitals.
float b_header(ImDrawList *dl, ImVec2 o, float width, char *title, int hue, float scale);

// ---- the body of a tab
void body_scroll(float step_h);   // the left stick scrolls it
// The D-pad goes to the document's next heading (heads, n of them from top) or stop, else scrolls; from the top, to the tabs.
void section_keys(float view, const Head *heads = NULL, int n = 0, float top = 0);
void overview_card(const CatRow *r, float scale, bool keys = true);   // the Overview from the card alone

// ---- the version that is here
UiTextId version_pill(const CatRow *r);   // the word on its pill: in use, or only installed
ImU32 pill_plate(UiTextId pill);          // ... and the color under it

// ---- its files
// Moves when what the page read from the mod's folder may be out of date: another row, or its mod.json, README or
// CHANGELOG changed, or a page opened. What is read from the folder keys on it.
uint64_t files_no(int row, const CatRow *r);

// ---- its pictures
// Picture i's absolute path (0 the cover, 1.. the gallery; "" none), its size and whether it fits in the mod's
// CAT_MEDIA_MOD_BYTES. Worked out when the page shows another mod or the rows are built again, not each frame (file
// sizes are a disk call).
struct Media {
    char id[CAT_ID];
    uint64_t gen;
    char path[1 + CAT_SHOTS][1024];
    int64_t bytes[1 + CAT_SHOTS];   // -1 none; a file named twice counts the first time
    int cut;                        // pictures from this one on are past the mod's budget: not loaded
};
const Media &media_of(int row, const CatRow *r);
void past_the_total(char *note, size_t cap);   // why those are left out

}  // namespace catpage
