// A mod's page in the mod catalog (catalog_page.h):
//
// Left pane: the name, the author and the tagline, the action bar (a switch and what the mod's state means), the chips
// (categories, version, where it is from, Save safe), then three tabs that LT / RT switch, or the cursor on them:
//   - Overview: the mod's README (ui/catalog_readme.cpp); without one the card's points and what the mod adds.
//   - Versions: its CHANGELOG, with a mark on the version that is here; a dot on the tab while the player hasn't read it.
//   - Credits: the card's author, mod.json "credits" groups, and the links.
// Right pane: the gallery (the cover, the pictures, the video link's own thumbnail), then Compatibility (health, needs,
// clashes, co-op, when it takes effect) and, where the card has a measurement (our own mods only), Performance: a line
// for a PC, one for a Steam Deck.
//
// Keys: X turns the mod on or off; Y is "Show me how"; RIGHT moves into the right pane, where LEFT / RIGHT step the
// pictures, UP / DOWN reach the Compatibility links, A opens a picture large or a linked page, and B (or LEFT on the
// first picture) goes back. UP from the top of a tab goes to the tabs (LEFT / RIGHT change them), then to the action bar,
// then to what stands over the page. In a README UP / DOWN go from section to section, and A opens the works-with card
// they stop at. The left stick scrolls the text. The right stick is the right pane's on every tab:
// left / right the pictures, up / down scroll; R3 opens the picture large. LB / RB the previous / next mod (opened from
// the cards) and B back are the window's (catalog_window.cpp), which asks catalog_page_holds_keys first.
#include "ui/catalog_page.h"
#include "ui/catalog_page_parts.h"
#include "ui/catalog_restart.h"
#include "ui/catalog_window.h"

#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "imgui_internal.h"   // SetKeyOwner, NavCursorVisible, PushItemFlag

#include "ui/catalog_covers.h"
#include "ui/catalog_readme.h"
#include "ui/catalog_queue.h"
#include "ui/catalog_settings.h"
#include "ui/catalog_tutorial.h"
#include "ui/catalog_mods_off.h"
#include "ui/menu_look.h"

extern "C" {
#include "mod_catalog_job.h"
#include "mod_catalog_restart.h"
#include "mod_catalog_saves.h"
#include "builtin_mods.h"
#include "mod_catalog_card.h"
#include "mod_catalog_deps.h"
#include "mod_catalog_media.h"
#include "mod_catalog_notes.h"
#include "mod_catalog_queue.h"
#include "mod_catalog_source.h"
#include "mod_catalog_text.h"
#include "mod_language.h"
#include "mod_oldver.h"
#include "mod_status.h"
#include "platform/platform.h"
#include "ui_plural.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // host.h, which is C only
int menu_left_stick(float *x, float *y);   // ui/menu.h, which needs Vulkan's headers
}

using namespace catpage;

const UiTextId catpage::kAppliesText[4] = {UI_CAT_PAGE_APPLIES_LIVE, UI_CAT_PAGE_APPLIES_AREA, UI_CAT_PAGE_APPLIES_LOAD, UI_CAT_PAGE_APPLIES_RESTART};

// ---- state (menu thread only)

int catpage::g_row = -1;
char catpage::g_id[CAT_ID];
int catpage::g_tab;
int catpage::g_at;
int catpage::g_moved = -1;
bool catpage::g_right;
bool catpage::g_pad;
float catpage::g_scroll_to = -1;
char catpage::g_focus_key[CAT_ID + 8];
bool catpage::g_focus_new;
bool catpage::g_focus_btn;
bool catpage::g_has_rows;
bool catpage::g_forget_ask;
char catpage::g_note[256];
double catpage::g_note_until;
std::vector<Stop> catpage::g_stops;
int catpage::g_stop = STOP_NONE;

static unsigned g_mark;              // CAT_F_NEW or CAT_F_UPDATED as its card said it when the page was opened: it says so until it is left
static uint64_t g_seen_gen;          // the rows (cat_generation) the page was last marked as seen in
static bool g_opening;               // not drawn since it was opened
static bool g_right_scrolls;         // the right pane is taller than its window (the footer shows Scroll there)
static int g_shot;                   // the gallery's picture: 0 the cover, 1.. a picture, then the video's slot
static int g_right_item;             // in the right pane: 0 the gallery, 1.. the Compatibility links
static int g_right_links;            // links drawn last frame
static bool g_files_again;           // the page opened: read the mod's files again (files_no)
static int g_link_hit = -1;          // A on a link this frame: its number
static bool g_right_opens;           // the right pane's link under the cursor leads somewhere (a mod that is not here has no page)
static bool g_notes_all;             // the notes for the mod's author: the ones past the first few show too
static bool g_full_ask;              // open the full-screen picture at the next popup point
static int g_took_back = -1;         // the frame the page used B itself (the window must not go back too)
static char g_say[CAT_QUEUE_NOTE];   // the action bar's line for a while (catalog_page_note)
static double g_say_until;
static bool g_say_plain;             // it is no fault: dim, not amber
static double g_page_until;          // ... or, after "Open its page", whether the browser started, and the address
static int g_opened;                 // Open page was pressed: 1 the browser started, -1 it did not, 0 not pressed
static char g_part_url[400];         // the part's page that was opened, which the bar names in place of the mod's; "" none
static double g_part_url_until;      // how long it takes the line of a bar that has something else to say
static int g_copied;                 // Copy link was pressed: 1 it is on the clipboard, -1 it is not; the later of the two shows
enum { BAR_NONE, BAR_SWITCH, BAR_X, BAR_ACTION, BAR_REMOVE, BAR_PAGE };   // PAGE: over the bar, beside the byline (page_btn)
static int g_bar_at;                 // AT_BAR: the piece under it
static bool g_remove_ask;            // the action bar asks "Remove ...?"
static char g_remove_part[CAT_ID];   // ... about this part alone; "" the mod
static int g_remove_sel;             // ... the choice under the cursor: 0 No, 1 Remove
static double g_hold_from = -1;      // when Y went down on a mod that can go: held for kHold, it asks
static const double kHold = 0.6;
// A box over the page shows Dear ImGui's cursor (kit::box_begin). Once it is gone the page's A is the page's again, not a button's over it.
static bool g_boxed, g_cursor_was;
static ImGuiID g_owner_id;           // the page's id as the owner of the X button
static int g_body_tab = -1;          // the tab whose body was drawn last (a tab change starts at the top)
static bool g_up_held;               // UP brought the cursor to the tabs or the bar and is still down: it goes no further until pressed again
static float g_page_top;             // where the page starts on the screen: what is above it is the window's
static bool g_up_wait;               // UP was pressed on a row, g_up_from (0: Dear ImGui took the cursor off a row its window cuts):
static ImGuiID g_up_from;            // ... when the cursor is still there at the next frame, it was the first
static bool g_body_nav;              // the body had Dear ImGui's cursor at the last frame
static bool g_enter;                 // DOWN from the tabs into a document
static bool g_back_hit;              // A on the version before
static float g_head_y = -1;          // the heading the D-pad went to last, which may be too far down to stand at the top
static bool g_pane_top;              // a picture was stepped to: the right pane shows it
void catpage::cursor_to(int at) {
    g_at = at, g_stop = STOP_NONE, g_moved = ImGui::GetFrameCount(), g_up_held = true;
    if (at != AT_BODY) ImGui::SetNavCursorVisible(false);
}
void catpage::note(const char *t) {
    snprintf(g_note, sizeof g_note, "%s", t);
    g_note_until = ImGui::GetTime() + 5.0;
}
catpage::PartAt catpage::g_part;
const char *catpage::g_row_word;
void catpage::ask_remove(const char *part) {
    snprintf(g_remove_part, sizeof g_remove_part, "%s", part);
    g_remove_ask = true, g_remove_sel = 0, g_hold_from = -1;
}
// The cursor is on a part's row: X switches that part, not the mod.
static bool on_part(void) { return g_tab == TAB_SETTINGS && g_at == AT_BODY && g_part.key[0] && GImGui->NavCursorVisible; }
void catalog_page_note(const char *text, bool plain) {
    g_say_plain = plain;
    snprintf(g_say, sizeof g_say, "%s", text);
    g_say_until = ImGui::GetTime() + kit::read_secs(text, 8.0);
}

static bool g_a_held;                // catalog_page_hold_a: A, Enter and Space do nothing yet
static double g_a_up_since;          // all of them up since then, -1: one is down
void catalog_page_hold_a(void) { g_a_held = true, g_a_up_since = -1; }
static void a_hold_tick(void) {
    if (!g_a_held) return;
    if (ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown) || ImGui::IsKeyDown(ImGuiKey_Enter) || ImGui::IsKeyDown(ImGuiKey_Space)) g_a_up_since = -1;
    else if (g_a_up_since < 0) g_a_up_since = ImGui::GetTime();
    else if (ImGui::GetTime() - g_a_up_since >= 0.4) g_a_held = false;
}

void catalog_page_open(int row, const char *key) {
    const CatRow *r = cat_row(row);
    if (!r) return;
    g_row = row;
    g_opening = true, g_a_held = false;
    snprintf(g_id, sizeof g_id, "%s", r->id);
    g_say[0] = 0, g_page_until = 0;
    g_opened = g_copied = 0, g_part_url[0] = 0;
    g_remove_ask = false;
    g_part.key[0] = 0;
    g_hold_from = -1;   // a Y still down is the last page's
    snprintf(g_focus_key, sizeof g_focus_key, "%s", key ? key : "");
    g_focus_new = true, g_focus_btn = false, g_up_wait = false, g_note[0] = 0;
    g_tab = key && *key ? TAB_SETTINGS : TAB_OVERVIEW, g_at = AT_BODY, g_stop = STOP_NONE, g_head_y = -1, g_enter = g_back_hit = false;   // a settings search hit opens on its row
    g_shot = 0;
    g_right = false, g_right_item = 0;
    g_notes_all = false;
    g_full_ask = false;
    g_files_again = true;
    g_boxed = false;
    g_scroll_to = -1, g_body_tab = -1;
    if (g_tab != TAB_SETTINGS) ImGui::SetNavCursorVisible(false);   // the keys start on the page, not on a button above it that had them last
    rt_log("catalog: page %s%s%s", r->id, key && *key ? " at " : "", key ? key : "");
}

void catalog_page_close(void) {
    if (g_row >= 0) rt_log("catalog: page %s closed", g_id);
    g_row = -1;
    if (g_owner_id)
        for (ImGuiKey k : {ImGuiKey_GamepadFaceUp, ImGuiKey_GamepadFaceLeft, ImGuiKey_Space}) ImGui::SetKeyOwner(k, ImGuiKeyOwner_NoOwner);
}

// Dear ImGui's own cursor is on something drawn in this frame (it stays on the id of a strip that is gone).
static bool cursor_shown(void) { return GImGui->NavId && GImGui->NavIdIsAlive && GImGui->NavCursorVisible; }
// ... and that is over the page: the button of the restart bar or of an install's strip, which UP reaches.
static bool above_page(void) {
    ImGuiWindow *w = GImGui->NavWindow;
    return cursor_shown() && w && ImGui::WindowRectRelToAbs(w, w->NavRectRel[GImGui->NavLayer]).Max.y <= g_page_top + 1;
}
static bool bar_empty(void), bar_at_top(void);

// The keys the page itself answers to are kept from Dear ImGui, which would move its cursor to that button, or press it, with the
// same press.
static void keep_keys(void) {
    if (ImGui::GetIO().WantTextInput) return;
    const auto keep = [](std::initializer_list<ImGuiKey> keys) { for (ImGuiKey k : keys) ImGui::SetKeyOwner(k, g_owner_id); };
    if (!ImGui::IsKeyDown(ImGuiKey_GamepadDpadUp) && !ImGui::IsKeyDown(ImGuiKey_UpArrow)) g_up_held = false;
    if (g_tab == TAB_SETTINGS && g_at == AT_BODY && !g_remove_ask) return;   // there they are the rows'
    const bool above = above_page();
    if (g_remove_ask || !above) keep({ImGuiKey_GamepadFaceDown, ImGuiKey_Enter, ImGuiKey_GamepadDpadLeft, ImGuiKey_LeftArrow, ImGuiKey_GamepadDpadRight, ImGuiKey_RightArrow});
    keep({ImGuiKey_GamepadDpadDown, ImGuiKey_DownArrow});
    const bool top = !g_up_held && ((g_at == AT_BAR && bar_at_top()) || (g_at == AT_TABS && bar_empty()));   // UP goes on to what is over the page
    if (g_remove_ask || (!above && !top)) keep({ImGuiKey_GamepadDpadUp, ImGuiKey_UpArrow});
    // after a click in a pane, which takes no keys of Dear ImGui's, UP starts from the window
    if (!above && top && GImGui->NavWindow && (GImGui->NavWindow->Flags & ImGuiWindowFlags_NoNavInputs)) ImGui::FocusWindow(ImGui::GetCurrentWindow());
}

bool catalog_page_shown(void) { return g_row >= 0; }
int catalog_page_row(void) {   // by its id: the rows may have been built anew since the page was drawn
    if (g_row < 0) return -1;
    const CatRow *r = cat_row(g_row);
    return r && !strcmp(r->id, g_id) ? g_row : cat_find(g_id);
}
bool catalog_page_holds_keys(void) { return g_row >= 0 && (g_remove_ask || g_took_back == ImGui::GetFrameCount()); }

bool catpage::popup_open(void) { return ImGui::IsPopupOpen((const char *)NULL, ImGuiPopupFlags_AnyPopupId); }
bool catpage::pressed(ImGuiKey pad, ImGuiKey key, bool repeat) {
    if (key >= ImGuiKey_A && key <= ImGuiKey_Z && ImGui::GetIO().KeyCtrl) key = ImGuiKey_None;   // Ctrl+Z is no Z
    return ImGui::IsKeyPressed(pad, repeat) || (key != ImGuiKey_None && ImGui::IsKeyPressed(key, repeat));
}

// ---- small pieces

static ImU32 health_col(int h) { return h == CAT_HEALTH_BLOCKED ? kit::kHealthBlocked : h == CAT_HEALTH_NOTE ? kit::kHealthNote : kit::kHealthOk; }

// The right pane's rows this frame (top and bottom in the pane's content, scroll included): the right stick steps by them.
// Recorded while g_rec is set.
struct RowSpan { float top, bot; };
static std::vector<RowSpan> g_rows, g_rows_prev;
static bool g_rec;
static float g_row_top;
static void row_begin(void) { g_row_top = ImGui::GetCursorPosY(); }
static void row_end(void) {
    if (g_rec) g_rows.push_back({g_row_top, ImGui::GetCursorPosY()});
}

void catpage::heading(const char *t, float scale) {
    ImGui::Dummy(ImVec2(0, px(6, scale)));
    row_begin();
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::Dummy(ImVec2(w, look::group_head(ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(), w, t, scale)));
    row_end();
}

void catpage::wrapped(const char *t, ImU32 col) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(col));
    look::text_wrapped(t);   // breaks inside Chinese text too (ImGui's own wrap only at spaces)
    ImGui::PopStyleColor();
}

void catpage::dot_line(const char *t, ImU32 dot, ImU32 col, float scale) {
    row_begin();
    const float F = ImGui::GetFontSize(), d = px(4, scale);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + d + px(2, scale), p.y + F * 0.55f), d, dot, 16);
    ImGui::SetCursorScreenPos(ImVec2(p.x + px(22, scale), p.y));
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(col));
    look::text_wrapped(t);
    ImGui::PopStyleColor();
    row_end();
    ImGui::Dummy(ImVec2(0, px(2, scale)));
}

// A dot line another mod's page opens from: the mouse clicks it; the pad reaches it in the right pane (focused: the
// pane's cursor is on it). Returns true on a click. A long line wraps; the row grows to fit it.
static bool link_line(const char *id, const char *t, ImU32 dot, bool focused, float scale) {
    const float w = ImGui::GetContentRegionAvail().x, F = ImGui::GetFontSize();
    const float wrap = w - px(22, scale) - px(8, scale);
    const ImVec2 ts = ImGui::CalcTextSize(t, NULL, false, wrap);
    const float h = roundf(fmaxf(F * 1.45f, ts.y + F * 0.45f));
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
    row_begin();
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
    row_end();
    ImGui::PopItemFlag();
    const bool hov = ImGui::IsItemHovered();
    if (focused && !ImGui::IsRectVisible(a, b)) ImGui::SetScrollHereY(0.8f);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (focused || hov) look::row_plate(dl, a, b, px(8, scale), scale, focused, hov);
    const float ty = roundf((a.y + b.y - ts.y) * 0.5f);
    dl->AddCircleFilled(ImVec2(a.x + px(6, scale), ty + F * 0.55f), px(4, scale), dot, 16);
    dl->AddText(ImGui::GetFont(), F, ImVec2(a.x + px(22, scale), ty), look::kText, t, NULL, wrap);
    return clicked;
}

// A title with Chinese, Japanese or Korean in it (any code point from U+3000 on, whose UTF-8 lead byte is 0xE3 or
// more): drawn as written, without letter spacing or capitals.
static bool wide_script(const char *s) {
    for (; *s; s++)
        if ((unsigned char)*s >= 0xE3) return true;
    return false;
}

float catpage::spaced_w(float size, const char *s, float sp) {
    float w = 0;
    int n = 0;
    for (const char *p = s; *p;) {
        unsigned c = 0;
        const int len = ImTextCharFromUtf8(&c, p, NULL);
        if (len <= 0) break;
        w += ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, p, p + len).x, n++;
        p += len;
    }
    return n ? w + sp * (n - 1) : 0;
}
void catpage::spaced_text(ImDrawList *dl, float size, ImVec2 at, ImU32 col, const char *s, float sp, bool bold) {
    ImFont *f = ImGui::GetFont();
    float x = roundf(at.x);
    for (const char *p = s; *p;) {
        unsigned c = 0;
        const int len = ImTextCharFromUtf8(&c, p, NULL);
        if (len <= 0) break;
        dl->AddText(f, size, ImVec2(x, roundf(at.y)), col, p, p + len);
        if (bold) dl->AddText(f, size, ImVec2(x + 1, roundf(at.y)), col, p, p + len);
        x += f->CalcTextSizeA(size, FLT_MAX, 0, p, p + len).x + sp;
        p += len;
    }
}
float catpage::spaced_caps(char *s, float size, float em) {
    if (wide_script(s)) return 0;
    cat_md_upper(s, strlen(s));
    return roundf(size * em);
}

bool catpage::font_has(const char *t) {
    for (const char *p = t; *p;) {
        unsigned c = 0;
        const int len = ImTextCharFromUtf8(&c, p, NULL);
        if (len <= 0 || !ImGui::GetFont()->FindGlyphNoFallback((ImWchar)c)) return false;
        p += len;
    }
    return true;
}

void catpage::monogram(ImDrawList *dl, ImVec2 c, float d, const char *name, float scale) {
    char mono[16];
    cat_author_initials(name, mono, sizeof mono);
    dl->AddCircleFilled(c, d * 0.5f, look::kCursor, 32);
    dl->AddCircle(c, d * 0.5f - px(1, scale), look::kRim, 32, px(2, scale));
    if (mono[0] && font_has(mono)) {
        const float ms = roundf(d * 0.44f);
        const ImVec2 mz = ImGui::GetFont()->CalcTextSizeA(ms, FLT_MAX, 0, mono);
        dl->AddText(ImGui::GetFont(), ms, ImVec2(roundf(c.x - mz.x * 0.5f), roundf(c.y - mz.y * 0.5f)), look::kText, mono);
    } else {
        dl->PushClipRect(ImVec2(c.x - d * 0.5f, c.y - d * 0.5f), ImVec2(c.x + d * 0.5f, c.y + d * 0.5f - px(2, scale)), true);
        dl->AddCircleFilled(ImVec2(c.x, c.y - d * 0.12f), d * 0.16f, look::kText, 20);
        dl->AddCircleFilled(ImVec2(c.x, c.y + d * 0.38f), d * 0.30f, look::kText, 24);
        dl->PopClipRect();
    }
}

ImU32 catpage::hue_col(int hue) {
    float r, g, b;
    ImGui::ColorConvertHSVtoRGB((float)(hue % 360) / 360.0f, 0.72f, 0.88f, r, g, b);
    return IM_COL32((int)(r * 255), (int)(g * 255), (int)(b * 255), 255);
}

// In whole pixels: its rows must not blur at 0.74x.
void catpage::fade(ImDrawList *dl, ImVec2 a, ImVec2 b, ImU32 col, bool from_a) {
    const ImVec2 p0(roundf(a.x), roundf(a.y)), p1(roundf(b.x), fmaxf(roundf(b.y), roundf(a.y) + 1));
    const ImU32 clear = col & ~IM_COL32_A_MASK, l = from_a ? clear : col, r = from_a ? col : clear;
    dl->AddRectFilledMultiColor(p0, p1, l, r, r, l);
}

float catpage::b_header(ImDrawList *dl, ImVec2 o, float width, char *title, int hue, float scale) {
    const ImU32 flourish = IM_COL32(90, 122, 140, 255);   // the lines at their solid end
    const float size = roundf(ImGui::GetFontSize() * 1.3f), sp = spaced_caps(title, size, 0.16f);
    const float tw = spaced_w(size, title, sp) + 1.0f, gap = px(14, scale), dm = px(10, scale);
    const float line = floorf((width - tw) * 0.5f) - gap - dm - px(4, scale);   // each side's line
    if (line < px(60, scale)) return 0;
    const float top = px(6, scale), h = roundf(size * 1.3f), th = fmaxf(1.0f, px(2, scale));   // whole pixels, 1 at least
    if (!dl) return top + h + px(6, scale);
    const float cy = roundf(o.y + top + roundf(h * 0.5f)), ly = cy - floorf(th * 0.5f), tx = o.x + roundf((width - tw) * 0.5f);
    spaced_text(dl, size, ImVec2(tx, o.y + top + roundf((h - size) * 0.5f)), look::kText, title, sp, true);
    fade(dl, ImVec2(o.x, ly), ImVec2(o.x + line, ly + th), flourish, true);
    fade(dl, ImVec2(o.x + width - line, ly), ImVec2(o.x + width, ly + th), flourish, false);
    const float r = roundf(dm * 0.5f);
    for (const float x : {tx - gap - dm * 0.5f, tx + tw + gap + dm * 0.5f}) {
        const float cx = roundf(x);
        dl->AddQuad(ImVec2(cx, cy - r), ImVec2(cx + r, cy), ImVec2(cx, cy + r), ImVec2(cx - r, cy), hue_col(hue), th);
    }
    return top + h + px(6, scale);
}

// The rows are built anew every few seconds whether anything changed or not, and most of what the page reads from a mod's folder
// can't be seen in them. This number moves only when the page's row or one of the files it reads did, or when a page opens: until
// then what was read holds, and what the log said is not said again.
static uint64_t g_files_no;
static struct FilesSeen {
    uint64_t gen;
    struct { int64_t size, mtime; } file[5];   // mod.json, the README and the CHANGELOG, and those of the menu's language
    CatRow row;
} g_files_seen;
uint64_t catpage::files_no(int row, const CatRow *r) {
    FilesSeen &s = g_files_seen;
    if (!g_files_again && s.gen == cat_generation() && !strcmp(s.row.id, r->id)) return g_files_no;
    const char *lang = menu_lang();
    char names[5][64] = {"mod.json", "README.md", "CHANGELOG.md"}, path[1024];
    if (lang) snprintf(names[3], sizeof names[3], "README.%s.md", lang), snprintf(names[4], sizeof names[4], "CHANGELOG.%s.md", lang);
    bool moved = g_files_again || memcmp(&s.row, r, sizeof *r);
    for (int i = 0; i < 5; i++) {
        int64_t size = -1, mtime = 0;
        if (!(r->flags & CAT_F_AVAILABLE) && names[i][0] && cat_source_file(row, names[i], path, sizeof path) && !plat_file_stat(path, &size, &mtime)) size = -1;
        moved |= s.file[i].size != size || s.file[i].mtime != mtime;
        s.file[i].size = size, s.file[i].mtime = mtime;
    }
    if (moved) g_files_no++;
    g_files_again = false, s.gen = cat_generation(), memcpy(&s.row, r, sizeof *r);
    return g_files_no;
}

// ---- the gallery's pictures (mod_catalog_media.h): the cover and up to CAT_SHOTS pictures, at the page's size

static Media g_media;

const Media &catpage::media_of(int row, const CatRow *r) {
    const uint64_t no = files_no(row, r);
    if (g_media.gen == no && !strcmp(g_media.id, r->id)) return g_media;
    g_media.gen = no;
    snprintf(g_media.id, sizeof g_media.id, "%s", r->id);
    int kinds[1 + CAT_SHOTS];
    const int n = 1 + r->shot_count;
    for (int i = 0; i < n; i++) {
        const char *rel = i ? r->shots[i - 1] : r->cover;
        g_media.path[i][0] = 0;
        if (rel[0]) cat_picture_path(row, rel, g_media.path[i], sizeof g_media.path[i]);
        g_media.bytes[i] = g_media.path[i][0] ? plat_file_size(g_media.path[i]) : -1;
        for (int k = 0; k < i; k++)
            if (!strcmp(g_media.path[k], g_media.path[i])) g_media.bytes[i] = -1;
        kinds[i] = i ? CAT_PIC_GALLERY : CAT_PIC_COVER;
    }
    g_media.cut = cat_media_budget_cut(g_media.bytes, kinds, n);
    if (g_media.cut < n) {
        char most[24];
        rt_log("catalog: %s: its pictures pass %s from picture %d on; those are not shown", r->id,
               cat_media_size(CAT_MEDIA_MOD_BYTES, most, sizeof most), g_media.cut);
    }
    return g_media;
}

void catpage::past_the_total(char *note, size_t cap) {
    char most[24];
    snprintf(note, cap, "past the mod's %s of pictures: skipped", cat_media_size(CAT_MEDIA_MOD_BYTES, most, sizeof most));
}

// Whether the page leaves out picture i (0 the cover) for the size of its file, with the reason in note. Known before
// the loader is asked: it reads the cover here at the gallery's size, where a gallery picture's limit would hold.
static bool media_skipped(const Media &m, int i, char *note, size_t cap) {
    const int kind = i ? CAT_PIC_GALLERY : CAT_PIC_COVER;
    if (i >= m.cut) return past_the_total(note, cap), true;
    return m.bytes[i] > (int64_t)cat_media_max_bytes(kind) && cat_media_judge(kind, (uint64_t)m.bytes[i], 0, 0, note, cap) == CAT_MEDIA_SKIP;
}

// The picture i of row r (0 the cover, 1.. the gallery) at the page's size, or a texture of 0. A cover the card does
// not give itself comes through the window's loader at the cards' size.
static kit::CardCover picture(int row, const CatRow *r, int i, kit::CardCover (*cover_of)(const CatRow *)) {
    const Media &m = media_of(row, r);
    char note[160];
    if (i > r->shot_count || media_skipped(m, i, note, sizeof note)) return kit::CardCover{};
    if (!m.path[i][0]) return i == 0 && cover_of ? cover_of(r) : kit::CardCover{};
    const CatCover c = catalog_picture(m.path[i], CAT_PIC_GALLERY);
    if (!c.tex && i == 0 && cover_of) return cover_of(r);   // the card's copy while the big one loads
    return kit::CardCover{c.tex, c.uv0, c.uv1};
}

static void draw_picture(ImDrawList *dl, const CatRow *r, const kit::CardCover &c, ImVec2 a, ImVec2 b, int seed) {
    if (c.tex) dl->AddImage(c.tex, a, b, c.uv0, c.uv1);
    else kit::cover_pattern(dl, a, b, r->hue, r->motif, seed);
}

// ---- what the page reads from the mod's own files, once as it opens and again when its row or its mod.json changes

// A mod put in by hand (a folder, a zip), its author's own copy most likely: the page tells what is wrong with its files.
static bool by_hand(const CatRow *r) { return r->source == CAT_SRC_IMPORTED && !(r->flags & (CAT_F_BUILTIN | CAT_F_AVAILABLE)); }

static struct Info {
    char id[CAT_ID], lang[16];
    uint64_t gen;
    CatCredits credits;
    ModNotes notes;   // for the author of a mod put in by hand
} g_info;

static void credits_of(int row, CatCredits *out) {
    out->count = 0;
    char path[1024];
    if (!cat_source_file(row, "mod.json", path, sizeof path)) return;
    uint64_t n = 0;
    char *t = (char *)plat_file_read(path, &n);
    if (!t) return;
    struct W { static void warn(void *ctx, const char *what) { rt_log("catalog: %s: mod.json %s", (const char *)ctx, what); } };
    cat_card_credits(t, (size_t)n, menu_lang(), out, W::warn, g_id);
    free(t);
}

static void info_of(int row, const CatRow *r) {
    const char *lang = menu_lang() ? menu_lang() : "en";
    const uint64_t no = files_no(row, r);
    if (g_info.gen == no && !strcmp(g_info.id, r->id) && !strcmp(g_info.lang, lang)) return;
    g_info.gen = no;
    snprintf(g_info.id, sizeof g_info.id, "%s", r->id);
    snprintf(g_info.lang, sizeof g_info.lang, "%s", lang);
    if (r->flags & CAT_F_AVAILABLE) g_info.credits.count = 0;   // no folder
    else credits_of(row, &g_info.credits);
    if (by_hand(r)) cat_notes_read_disk(r->id, &g_info.notes);
    else g_info.notes.count = g_info.notes.more = 0;
}

// ---- the right pane: the gallery, Compatibility, Performance

// The gallery's slots: the cover, the pictures, then the video link's own (a thumbnail with a badge; nothing plays).
static int gallery_slots(const CatRow *r) { return 1 + r->shot_count + (r->link_video[0] ? 1 : 0); }
static bool video_slot(const CatRow *r, int i) { return r->link_video[0] && i == 1 + r->shot_count; }

static void play_mark(ImDrawList *dl, ImVec2 a, ImVec2 b, float r) {
    const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    dl->AddCircleFilled(c, r, IM_COL32(5, 7, 11, 190), 32);
    dl->AddCircle(c, r, IM_COL32(236, 240, 244, 220), 32, 2.0f);
    dl->AddTriangleFilled(ImVec2(c.x - r * 0.35f, c.y - r * 0.5f), ImVec2(c.x - r * 0.35f, c.y + r * 0.5f), ImVec2(c.x + r * 0.55f, c.y),
                          IM_COL32(236, 240, 244, 240));
}

// The picture can be opened large: two corners pulled apart, at its bottom right.
static void enlarge_mark(ImDrawList *dl, ImVec2 b, float scale) {
    const float s = px(34, scale), in = px(9, scale), arm = px(7, scale), th = fmaxf(1.5f, 2.0f * scale);
    const ImVec2 q(b.x - px(8, scale), b.y - px(8, scale)), p(q.x - s, q.y - s);
    dl->AddRectFilled(p, q, IM_COL32(5, 7, 11, 200), px(4, scale));
    const ImVec2 u(q.x - in, p.y + in), v(p.x + in, q.y - in);   // the two corners
    const ImVec2 one[] = {ImVec2(u.x - arm, u.y), u, ImVec2(u.x, u.y + arm)}, two[] = {ImVec2(v.x + arm, v.y), v, ImVec2(v.x, v.y - arm)};
    dl->AddPolyline(one, 3, look::kText, 0, th);
    dl->AddPolyline(two, 3, look::kText, 0, th);
    dl->AddLine(u, v, look::kText, th);
}

// The slot's picture (the video's slot shows the cover under its mark).
static void slot_picture(ImDrawList *dl, int row, const CatRow *r, int i, ImVec2 a, ImVec2 b, int seed,
                         kit::CardCover (*cover_of)(const CatRow *)) {
    const bool video = video_slot(r, i);
    kit::CardCover c = picture(row, r, video ? 0 : i, cover_of);
    const float aspect = (b.x - a.x) / fmaxf(b.y - a.y, 1.0f);
    if (c.tex && aspect > 16.0f / 9.0f + 0.01f) {   // a box wider than 16:9: the picture's middle band
        const float keep = (16.0f / 9.0f) / aspect, mid = (c.uv0.y + c.uv1.y) * 0.5f, half = (c.uv1.y - c.uv0.y) * keep * 0.5f;
        c.uv0.y = mid - half, c.uv1.y = mid + half;
    }
    draw_picture(dl, r, c, a, b, seed + (video ? 0 : i));
}

static void gallery(int row, const CatRow *r, float scale, kit::CardCover (*cover_of)(const CatRow *)) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float w = ImGui::GetContentRegionAvail().x, F = ImGui::GetFontSize();
    const int n = gallery_slots(r), seed = (int)(r->added + 7u * (unsigned)r->id[0]);
    if (g_shot >= n) g_shot = 0;
    {   // the big picture: the pane's width at 16:9, so the whole picture shows uncropped;
        // Compatibility and Performance go below it, and the right pane scrolls to them when they don't fit
        const float h = roundf(w * 9.0f / 16.0f), pw = w;
        row_begin();
        const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + pw, a.y + h);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        if (ImGui::InvisibleButton("##hero", ImVec2(pw, h)) && !video_slot(r, g_shot)) g_full_ask = true;   // a click: large
        ImGui::PopItemFlag();
        const bool hov = ImGui::IsItemHovered();
        slot_picture(dl, row, r, g_shot, a, b, seed, cover_of);
        if (video_slot(r, g_shot)) play_mark(dl, a, b, px(34, scale));
        else if (hov || (g_right && g_right_item == 0)) enlarge_mark(dl, b, scale);
        if (g_right && g_right_item == 0) dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(b.x + 1, b.y + 1), look::kRim, 0, 0, 2.0f * scale);
        row_end();
    }
    if (n > 1) {   // the thumbnails: four across at least; nine at most and the video's
        const int slots = n > 4 ? n : 4;
        const float gap = px(6, scale), tw = floorf((w - gap * (slots - 1)) / slots), th = roundf(tw * 9.0f / 16.0f);
        ImGui::Dummy(ImVec2(0, px(2, scale)));
        row_begin();
        for (int i = 0; i < n; i++) {
            if (i) ImGui::SameLine(0, gap);
            const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + tw, a.y + th);
            ImGui::PushID(i);
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
            if (ImGui::InvisibleButton("##shot", ImVec2(tw, th))) g_shot = i;
            ImGui::PopItemFlag();
            const bool hov = ImGui::IsItemHovered();
            ImGui::PopID();
            slot_picture(dl, row, r, i, a, b, seed, cover_of);
            if (video_slot(r, i)) {
                play_mark(dl, a, b, th * 0.22f);
                const char *v = menu_text(UI_CAT_P_VIDEO);
                kit::badge(dl, ImVec2(a.x + px(4, scale), a.y + px(4, scale)), v, scale, look::kText);
            }
            if (i != g_shot && !hov) dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, 80));
            if (i == g_shot) dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(b.x + 1, b.y + 1), kTabLine, 0, 0, 3.0f * scale);
        }
        row_end();
    }
    {   // the caption: "1 of 4: the author's words", the video's link
        char t[CAT_LINK + CAT_LINE + 96];
        if (video_slot(r, g_shot)) snprintf(t, sizeof t, menu_text(UI_CAT_P_VIDEO_LINE), r->link_video);
        else if (g_shot >= 1 && r->shot_caption[g_shot - 1][0]) snprintf(t, sizeof t, menu_text(UI_CAT_P_PIC_OF_CAP), g_shot + 1, 1 + r->shot_count, r->shot_caption[g_shot - 1]);
        else if (n > 1) snprintf(t, sizeof t, menu_text(UI_CAT_P_PIC_OF), g_shot + 1, 1 + r->shot_count);
        else t[0] = 0;
        if (t[0]) {
            row_begin();
            const float fs = roundf(F * 0.8f);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, w, t);
            dl->PushClipRect(p, ImVec2(p.x + w, p.y + ts.y + px(4, scale)), true);
            dl->AddText(ImGui::GetFont(), fs, ImVec2(p.x, p.y + px(2, scale)), kSub, t, NULL, w);
            dl->PopClipRect();
            ImGui::Dummy(ImVec2(w, ts.y + px(4, scale)));
            row_end();
        }
    }
    if (!by_hand(r)) return;   // what the loader said about a picture past a limit
    const Media &m = media_of(row, r);
    for (int i = 0; i <= r->shot_count; i++) {
        const char *rel = i ? r->shots[i - 1] : r->cover;
        char note[160];
        if (!rel[0] || !m.path[i][0]) continue;
        if (!media_skipped(m, i, note, sizeof note)) snprintf(note, sizeof note, "%s", catalog_picture_note(m.path[i]));
        if (!note[0]) continue;
        char t[CAT_PATH + 200];
        snprintf(t, sizeof t, menu_text(UI_CAT_MEDIA_AUTHOR), rel, note);
        wrapped(t, kit::kHealthNote);
    }
    catalog_readme_skipped();
}

// On the Overview, under the pictures: what is wrong in the mod's own files, for its author. The worst first; past
// NOTES_FIRST the others are behind a row that opens, the right pane's item 1. Returns the items it took.
static int author_notes(float scale) {
    enum { NOTES_FIRST = 5 };
    const ModNotes &m = g_info.notes;
    if (g_tab != TAB_OVERVIEW || !m.count) return 0;
    heading(menu_text(UI_CAT_JOB_AUTHOR), scale);
    int shown = 0, items = 0;
    for (int severity = MOD_NOTE_ERROR; severity >= MOD_NOTE_INFO; severity--)
        for (int i = 0; i < m.count; i++) {
            if (m.note[i].severity != severity) continue;
            if (shown++ == NOTES_FIRST) {
                char t[96];
                if (g_notes_all) snprintf(t, sizeof t, "%s", menu_text(UI_CAT_JOB_AUTHOR_FEWER));
                else snprintf(t, sizeof t, menu_text(UI_CAT_JOB_AUTHOR_SHOW), m.count - NOTES_FIRST);
                items = 1;
                if (g_right_item == 1) g_right_opens = true;
                if (link_line("##notes", t, kit::kHealthNote, g_right && g_right_item == 1, scale) || g_link_hit == 1) g_notes_all = !g_notes_all;
            }
            if (shown > NOTES_FIRST && !g_notes_all) return items;
            char t[1000];
            row_begin();
            cat_note_place(&m.note[i], t, sizeof t);
            const float w = ImGui::GetContentRegionAvail().x;
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(w, look::draw_wrapped(ImGui::GetWindowDrawList(), p, w, roundf(ImGui::GetFontSize() * 0.8f), kSub, t)));
            cat_note_text(&m.note[i], t, sizeof t);
            wrapped(t, kit::kHealthNote);
            row_end();
            ImGui::Dummy(ImVec2(0, px(4, scale)));
        }
    if (m.more) {   // found, but not kept
        char t[96];
        snprintf(t, sizeof t, menu_text(UI_CAT_JOB_AUTHOR_MORE), m.more);
        row_begin();
        wrapped(t, kSub);
        row_end();
    }
    return items;
}

// What it needs isn't here yet, but the queue or the library is bringing it.
static bool need_comes(const CatDep &d) {
    const int row = cat_dep_row(&d);
    CatJob job;
    return d.state == CAT_DEP_MISSING && row >= 0 && (cat_queue_waits(cat_row(row)->id) || cat_row_job(row, &job) == CAT_JOB_INSTALLING);
}

static void dep_line(const CatDep &d, char *out, size_t cap) {
    char words[CAT_VERSION * 4], name[CAT_NAME], missing[300];
    cat_range_words(d.range, words, sizeof words);
    snprintf(name, sizeof name, "%s", d.name[0] ? d.name : d.id);
    const char *st = menu_text(d.state == CAT_DEP_MET ? UI_CAT_PAGE_DEP_ON : d.state == CAT_DEP_OFF ? UI_CAT_PAGE_DEP_OFF
                               : d.state == CAT_DEP_WRONG_VERSION ? UI_CAT_PAGE_DEP_VERSION : UI_CAT_PAGE_DEP_CLASH);
    if (d.state == CAT_DEP_MISSING) cat_missing_need(&d, name, sizeof name, missing, sizeof missing), st = need_comes(d) ? menu_text(UI_CAT_QUEUE_COMING) : missing;
    snprintf(out, cap, "%s%s%s  ·  %s", name, words[0] ? " " : "", words, st);
}

static ImU32 dep_col(int state) {
    return state == CAT_DEP_MET ? kit::kHealthOk : state == CAT_DEP_OFF || state == CAT_DEP_CONFLICT_ON ? kit::kHealthNote : kit::kHealthBlocked;
}

// The mod's text is of one language only, and the game runs in another ("" otherwise). The folders are read once as the page opens.
static const char *language_line(int row, const CatRow *r) {
    static char id[CAT_ID];
    static uint64_t gen;
    static ModLanguages l;
    static char line[300];
    if (const uint64_t no = files_no(row, r); strcmp(id, r->id) || gen != no) {
        snprintf(id, sizeof id, "%s", r->id), gen = no, l = {};
        if (!(r->flags & CAT_F_AVAILABLE)) mod_language_add_mod(&l, r->id);
        for (int i = 0; (r->flags & CAT_F_PARTS) && i < cat_setting_count(); i++) {
            char part[CAT_ID * 2 + 2];
            if (cat_setting(i)->row != row) continue;
            snprintf(part, sizeof part, "%s.%s", r->id, cat_setting(i)->key);
            mod_language_add_mod(&l, part);
        }
    }
    mod_language_line(&l, line, sizeof line);
    return line;
}

// The mod's data tables are from an older version of the game: what they lack, kept from the game's own (a plain dot: nothing is wrong), or
// lost. A worker reads them once as the page opens; the lines come when it is done.
static void old_version_lines(int row, const CatRow *r, float scale) {
    static char id[CAT_ID];
    static uint64_t gen;
    static bool asked;
    if (strcmp(id, r->id) || gen != cat_generation()) {
        static char folders[64][132];
        int n = 0;
        snprintf(id, sizeof id, "%s", r->id), gen = cat_generation();
        if (!(r->flags & CAT_F_AVAILABLE)) snprintf(folders[n++], sizeof folders[0], "%s", r->id);
        for (int i = 0; (r->flags & CAT_F_PARTS) && i < cat_setting_count() && n < 64; i++)
            if (cat_setting(i)->row == row) snprintf(folders[n++], sizeof folders[0], "%s.%s", r->id, cat_setting(i)->key);
        asked = n > 0;
        if (asked) mod_oldver_show(folders, n);
    }
    ModOldver o;
    if (!asked || !mod_oldver_shown(&o)) return;
    char t[400];
    for (int i = 0; mod_oldver_line(&o, i, t, sizeof t); i++) dot_line(t, o.lost ? kit::kHealthNote : kit::kDim, look::kText, scale);
}

// Compatibility: the health, what it needs (each a link to that mod's page, the right pane's items after the link ones
// before them), what it clashes with, co-op, when a change takes effect. What needs it is not here: the
// question before it is turned off names those mods.
static void compatibility(int row, const CatRow *r, int link, float scale) {
    heading(menu_text(UI_CAT_PAGE_COMPAT), scale);
    // a health that only repeats an unmet need is said once, by that need's own line below (a link to it)
    bool said_below = false;
    for (int k = 0; r->health_why[0] && k < r->need_count; k++)
        if (r->needs[k].state != CAT_DEP_MET && (strstr(r->health_why, r->needs[k].id) || (r->needs[k].name[0] && strstr(r->health_why, r->needs[k].name))))
            said_below = true;
    if (r->health == CAT_HEALTH_OK && r->unsure) dot_line(menu_text(r->unsure == CAT_UNSURE_CHECKING ? UI_CAT_QUEUE_CHECKING : UI_CAT_QUEUE_CHECK_LATER), kit::kDim, look::kText, scale);
    else if (r->health == CAT_HEALTH_OK && !r->making) dot_line(menu_text(UI_CAT_PAGE_HEALTH_OK), kit::kHealthOk, look::kText, scale);
    else if (r->health != CAT_HEALTH_OK && !said_below) dot_line(r->health_why[0] ? r->health_why : menu_text(UI_CAT_PAGE_HEALTH_NOTE), health_col(r->health), look::kText, scale);
    if (r->fyi[0]) dot_line(r->fyi, kit::kDim, kit::kDim, scale);
    if (const char *says = language_line(row, r); says[0]) dot_line(says, kit::kHealthNote, look::kText, scale);
    old_version_lines(row, r, scale);
    char status[MOD_STATUS_TEXT];   // the mod's line about the loaded save, unless the health says it already (rules left out)
    if (r->on && mod_status_line(r->id, status, sizeof status) && !(r->health_why[0] && !strncmp(status, r->health_why, strlen(r->health_why))))
        dot_line(status, kit::kDim, look::kText, scale);
    char t[CAT_NAME + CAT_VERSION * 4 + 400], d[CAT_NAME + CAT_VERSION * 4 + 300];
    for (int k = 0; k < r->need_count; k++) {
        dep_line(r->needs[k], d, sizeof d);
        snprintf(t, sizeof t, menu_text(UI_CAT_P_NEEDS), d);
        const int i = cat_dep_row(&r->needs[k]);
        ImGui::PushID(k);
        if (g_right_item == ++link) g_right_opens = i >= 0;
        if ((link_line("##need", t, need_comes(r->needs[k]) ? kit::kHealthNote : dep_col(r->needs[k].state), g_right && g_right_item == link, scale) || g_link_hit == link) && i >= 0) catalog_page_open(i);
        ImGui::PopID();
    }
    for (int k = 0; k < r->conflict_count; k++) {
        const CatDep &c = r->conflicts[k];
        char words[CAT_VERSION * 4];
        cat_range_words(c.range, words, sizeof words);
        snprintf(d, sizeof d, "%s%s%s  ·  %s", c.name[0] ? c.name : c.id, words[0] ? " " : "", words,
                 menu_text(c.state == CAT_DEP_CONFLICT_ON ? UI_CAT_PAGE_DEP_CLASH : UI_CAT_PAGE_CLASH_OFF));
        snprintf(t, sizeof t, menu_text(UI_CAT_P_CLASHES), d);
        const int i = cat_find(c.id);
        ImGui::PushID(2000 + k);
        if (g_right_item == ++link) g_right_opens = i >= 0;
        if ((link_line("##clash", t, c.state == CAT_DEP_CONFLICT_ON ? kit::kHealthNote : kit::kDim, g_right && g_right_item == link, scale) || g_link_hit == link) && i >= 0)
            catalog_page_open(i);
        ImGui::PopID();
    }
    g_right_links = link;
    if (r->cheat_parts[0]) {
        snprintf(t, sizeof t, menu_text(UI_CAT_P_CASUAL_PARTS), r->cheat_parts);
        dot_line(t, kit::kHealthNote, look::kText, scale);
    } else if (cat_row_in(r, CAT_CATEGORY_CHEATS)) dot_line(menu_text(UI_CAT_P_CASUAL), kit::kHealthNote, look::kText, scale);
    dot_line(menu_text(r->coop == CAT_COOP_NEVER ? r->applies == CAT_APPLIES_LIVE && !(r->flags & CAT_F_BUILTIN) ? UI_CAT_P_COOP_NEVER_LIVE : UI_CAT_P_COOP_NEVER : r->coop == CAT_COOP_LOCAL ? UI_CAT_PAGE_COOP_LOCAL : r->coop == CAT_COOP_UNKNOWN ? UI_CAT_COOP_PAGE : UI_CAT_PAGE_COOP_BOTH), r->coop == CAT_COOP_LOCAL ? kit::kHealthOk : kit::kHealthNote, look::kText, scale);
    // files being made are used from the next start, whatever its switch does once they are there
    const int ap = r->making == 2 ? CAT_APPLIES_RESTART : r->applies >= 0 && r->applies <= CAT_APPLIES_RESTART ? r->applies : 0;
    dot_line(menu_text(kAppliesText[ap]), ap == CAT_APPLIES_LIVE ? kit::kHealthOk : kit::kHealthNote, look::kText, scale);
    if (const char *says = cat_saves_sentence(r)) dot_line(says, kit::kHealthNote, look::kText, scale);
    const int saves = catalog_readme_turn_off() ? 0 : cat_saves_of(row);   // that section says it
    if (saves) {
        char line[600];
        cat_saves_line(saves, 1, line, sizeof line);
        dot_line(line, kit::kHealthNote, look::kText, scale);
    }
}

// Performance: our mod's card in general words, on a PC and on a Steam Deck, each only from a measurement (never a
// guess); no section for a mod with neither.
static void performance(const CatRow *r, float scale) {
    if (!r->perf[0] && !r->perf_deck[0]) return;
    heading(menu_text(UI_CAT_P_PERFORMANCE), scale);
    if (r->perf[0]) dot_line(r->perf, kit::kHealthOk, look::kText, scale);
    if (r->perf_deck[0]) {
        char t[CAT_LINE + 64];
        snprintf(t, sizeof t, menu_text(UI_CAT_P_DECK), r->perf_deck);
        dot_line(t, kit::kHealthOk, look::kText, scale);
    }
}

// ---- the action bar

enum { BTN_NONE, BTN_INSTALL, BTN_UPDATE, BTN_RESTART, BTN_OPEN, BTN_AGAIN, BTN_FILES };   // FILES: the downloaded files that were found
enum { X_NONE, X_COPY, X_OPEN };

struct Bar {
    int sw;                 // the switch: 0 none (not installed), 1 on, 2 off, 3 waits (amber), 4 can't turn on (grey)
    bool sw_right;          // the knob at the right (on, or a wait to turn on)
    char head[CAT_LINE + 64];
    ImU32 head_col;
    const char *cap;        // a button cap before the line ("X"), NULL none
    char line[CAT_QUEUE_NOTE];
    ImU32 line_col;
    char url[400];          // under the line: the address Open page opens, to type where no browser starts (a Steam Deck in game mode)
    const char *then;       // under the address: what to do with the download, NULL none
    int x;                  // X_*: Copy link or Open page on X, before the button
    float progress;         // >= 0: a bar in place of the line
    int button;             // BTN_*, the button at the right (A)
    bool button_greyed;
    bool remove;            // Y Remove at the right
};

static const char *pct_head(UiTextId with, UiTextId without, const CatJob &job, char *buf, size_t cap) {
    if (job.progress >= 0) snprintf(buf, cap, menu_text(with), (int)(100.0f * job.progress));
    else snprintf(buf, cap, "%s", menu_text(without));
    return buf;
}

static void append(char *out, size_t cap, const char *t) {
    if (!t || !t[0]) return;
    const size_t n = strlen(out);
    snprintf(out + n, cap - n, "%s%s", n ? " · " : "", t);
}

static const char *files_word(const CatOwn *o) {
    static char t[96];
    if (o->newer == o->found) return menu_text(UI_MODS_UPDATE);
    if (o->found == 1) return menu_text(UI_MODS_INSTALL);
    snprintf(t, sizeof t, menu_text(UI_CAT_FILE_INSTALL_N), o->found);
    return t;
}

// Where the files that were found lie.
static const char *found_word(const CatOwn *o) {
    bool mods = true;
    for (int i = 0; i < o->n; i++) mods &= o->file[i].in_mods || (o->file[i].state != CAT_OWN_FOUND && o->file[i].state != CAT_OWN_NEWER);
    return menu_text(mods ? UI_CAT_FILE_FOUND_MODS : UI_CAT_FILE_FOUND);
}

static const char *opened_line(void) {
    return menu_text(g_copied > 0 ? UI_CAT_GET_COPIED : g_copied < 0 ? UI_CAT_GET_COPY_FAILED
                     : g_opened > 0 ? UI_CAT_JOB_OPENED : g_opened < 0 ? UI_CAT_JOB_NOT_OPENED : UI_CAT_JOB_OTHER_SITE);
}

static const char *page_url(const CatRow *r) { return g_part_url[0] ? g_part_url : r->homepage; }

// A part's page was just opened, and the bar speaks of something else: the line and the address for a while.
static void part_opened(Bar *b) {
    if (!g_opened || !g_part_url[0] || ImGui::GetTime() >= g_part_url_until) return;
    snprintf(b->line, sizeof b->line, "%s", opened_line());
    snprintf(b->url, sizeof b->url, "%s", g_part_url);
    b->cap = NULL, b->line_col = kSub;
}

// Why a press has to wait: the library works on another mod (its name, "" while it reads its list).
static void busy_words(const char *with, char *out, size_t cap) {
    if (with[0]) snprintf(out, cap, menu_text(UI_CAT_GRID_BUSY), with);
    else snprintf(out, cap, "%s", menu_text(UI_CAT_GRID_BUSY_READING));
}

// Its switch waits: for the next start, or for the next load of a save. A setting that waits is no switch.
static bool switch_waits(const CatRow *r) {
    return r->applies == CAT_APPLIES_RESTART ? (r->waits & CAT_WAITS_SWITCH) != 0
           : r->applies == CAT_APPLIES_LOAD && (r->flags & CAT_F_PENDING) && !(r->waits & CAT_WAITS_SETTING);
}

static Bar bar_of(const CatRow *r) {
    Bar b = {};
    b.progress = -1, b.line_col = kSub, b.head_col = kOffText;
    CatJob job;
    cat_row_job(g_row, &job);
    const bool job_here = job.state != CAT_JOB_NONE && job.state != CAT_JOB_FAILED && job.state != CAT_JOB_LEFT;
    const bool busy = cat_library_busy(NULL, 0) != 0;
    char t[CAT_LINE + 64];
    if (r->flags & CAT_F_AVAILABLE) {
        if (!job_here && cat_queue_waits(r->id)) {
            snprintf(b.head, sizeof b.head, "%s", menu_text(UI_CAT_QUEUE_WAITING));
            b.head_col = look::kText, b.progress = 0;
            return b;
        }
        if (job_here) {   // Cancel is on the strip over the page (ui/catalog_queue.cpp)
            snprintf(b.head, sizeof b.head, "%s", pct_head(UI_CAT_P_INSTALLING, UI_CAT_P_INSTALLING_WAIT, job, t, sizeof t));
            b.head_col = look::kText;
            b.progress = fmaxf(job.progress, 0);
            return b;
        }
        snprintf(b.head, sizeof b.head, "%s", menu_text(UI_CAT_P_NOT_INSTALLED));
        b.head_col = look::kText;
        const CatOwn *own = own_of_page();
        if (own && own->found) {   // the player downloaded it
            snprintf(b.head, sizeof b.head, "%s", found_word(own));
            uint64_t size = 0;
            for (int i = 0; i < own->n; i++) size += own->file[i].state == CAT_OWN_FOUND ? own->file[i].size : 0;
            snprintf(b.line, sizeof b.line, menu_text(UI_CAT_P_SIZE), std::max(0.1, size / 1048576.0));
            if (job.why[0]) b.line_col = cat_job_line(&job, b.line, sizeof b.line) ? kit::kCaution : kSub;
            if (own->unmet) snprintf(b.line, sizeof b.line, "%s", menu_text(UI_CAT_JOB_WHY_NEEDS_GAME)), b.line_col = kit::kHealthNote;
            b.button = BTN_FILES, b.button_greyed = own->unmet != 0;
            if (own->missing && r->homepage[0]) b.x = X_OPEN;
            part_opened(&b);
            return b;
        }
        if (r->flags & CAT_F_MANUAL) {   // the library can't fetch it: where to get it
            char site[CAT_LINK];
            cat_row_site(r, site, sizeof site);
            if (site[0]) snprintf(b.head, sizeof b.head, menu_text(UI_CAT_JOB_GET_FROM), site);
            else snprintf(b.head, sizeof b.head, "%s", menu_text(UI_CAT_JOB_GET_PAGE));
            snprintf(b.line, sizeof b.line, "%s", opened_line());
            snprintf(b.url, sizeof b.url, "%s", page_url(r));
            b.then = menu_text(UI_CAT_GET_THEN);
            if (r->homepage[0]) b.button = BTN_OPEN, b.x = X_COPY;
            return b;
        }
        if (r->size) snprintf(t, sizeof t, menu_text(UI_CAT_P_SIZE), std::max(0.1, r->size / 1048576.0)), append(b.line, sizeof b.line, t);
        for (int k = 0; k < r->need_count; k++)   // what it needs that is not here: Install asks about it
            if (r->needs[k].state == CAT_DEP_MISSING) {
                char name[CAT_NAME], why[300];
                cat_missing_need(&r->needs[k], name, sizeof name, why, sizeof why);
                snprintf(t, sizeof t, menu_text(UI_CAT_P_NEEDS_FIRST), name);
                append(b.line, sizeof b.line, t);
            }
        // where it installs from: the site it is on, or the mod library itself
        if (r->source == CAT_SRC_NEXUS || r->source == CAT_SRC_GAMEBANANA) snprintf(t, sizeof t, menu_text(UI_CAT_P_FROM), cat_source_name(r->source));
        else snprintf(t, sizeof t, "%s", menu_text(UI_CAT_P_FROM_LIBRARY));
        append(b.line, sizeof b.line, t);
        if (job.why[0]) {   // failed, or the player kept what was there
            b.line_col = cat_job_line(&job, b.line, sizeof b.line) ? kit::kCaution : kSub;
        } else {
            cat_library_offline_text(t, sizeof t);
            if (t[0]) snprintf(b.line, sizeof b.line, "%s", t), b.line_col = kit::kHealthNote;
        }
        if (r->unmet[0]) {   // it needs something this game lacks: the library refuses it, so the reason shows first
            const bool newer = !strcmp(r->unmet, "install") || !strcmp(r->unmet, "needs");
            snprintf(b.line, sizeof b.line, menu_text(newer ? UI_CAT_LIBRARY_NEWER : UI_CAT_LIBRARY_UNMET), r->unmet);
            b.line_col = kit::kHealthNote;
        }
        b.button = BTN_INSTALL, b.button_greyed = r->unmet[0] != 0;   // while the library works, the install waits its turn
        return b;
    }
    const bool ours = (r->flags & CAT_F_BUILTIN) != 0;
    b.remove = (r->flags & CAT_F_REMOVABLE) && !ours;
    // its switch waits: for the next start, or for the next load of a save
    const bool pending = switch_waits(r);
    if (job_here && job.state == CAT_JOB_REMOVING) {
        snprintf(b.head, sizeof b.head, "%s", menu_text(UI_CAT_JOB_REMOVING));
        b.head_col = look::kText;
        b.remove = false;
        return b;
    }
    if (job_here) {   // an update downloading
        b.sw = r->on ? 1 : 2, b.sw_right = r->on;
        snprintf(b.head, sizeof b.head, "%s", job.state == CAT_JOB_INSTALLING   // in another mod's place
                 ? pct_head(UI_CAT_P_INSTALLING, UI_CAT_P_INSTALLING_WAIT, job, t, sizeof t)
                 : pct_head(UI_CAT_P_UPDATING, UI_CAT_JOB_UPDATING, job, t, sizeof t));
        b.head_col = look::kText;
        b.progress = fmaxf(job.progress, 0);
        b.remove = false;
        return b;
    }
    if (!r->on && r->health == CAT_HEALTH_BLOCKED) {   // can't turn on: the reason in red
        b.sw = 4;
        snprintf(b.head, sizeof b.head, "%s", r->health_why[0] ? r->health_why : menu_text(UI_CAT_P_CANT_ON));
        b.head_col = kBadText;
        snprintf(b.line, sizeof b.line, "%s", menu_text(UI_CAT_P_SEE_COMPAT));
    } else if (pending) {   // waits for the next start or load: amber, X again undoes it
        b.sw = 3, b.sw_right = r->on;
        const bool start = r->applies == CAT_APPLIES_RESTART;
        snprintf(b.head, sizeof b.head, "%s", menu_text(r->on ? (start ? UI_CAT_P_ON_NEXT_START : UI_CAT_P_ON_NEXT_LOAD)
                                                              : (start ? UI_CAT_P_OFF_NEXT_START : UI_CAT_P_OFF_NEXT_LOAD)));
        b.head_col = kPendText;
        b.cap = g_pad ? "X" : "Space";
        snprintf(b.line, sizeof b.line, "%s", menu_text(UI_CAT_P_UNDO));
        if (cat_row_waits_for_start(r) && cat_restart_state() != CAT_RESTART_STARTED) b.button = BTN_RESTART;
    } else if (r->on && r->making) {   // on, and not in use yet
        b.sw = 1, b.sw_right = true;
        snprintf(b.head, sizeof b.head, "%s", menu_text(UI_CAT_P_MAKING));
        b.head_col = look::kText;
        snprintf(b.line, sizeof b.line, "%s", r->making == 2 ? r->fyi : menu_text(UI_CAT_P_MAKING_LINE));   // files: how far they are
    } else if (r->on) {
        b.sw = 1, b.sw_right = true;
        snprintf(b.head, sizeof b.head, "%s", menu_text(mod_boot_without_mods() ? UI_CAT_RESCUE_ON_NEXT : UI_MENU_ON));
        b.head_col = kOnText;
        if (ours) snprintf(b.line, sizeof b.line, "%s", menu_text(UI_CAT_P_BUILTIN_LINE));
        else {
            static const UiTextId kAt[] = {UI_CAT_P_AT_ONCE, UI_CAT_P_AT_AREA, UI_CAT_P_AT_LOAD, UI_CAT_P_AT_START};
            const int ap = r->applies >= 0 && r->applies <= CAT_APPLIES_RESTART ? r->applies : 0;
            if (r->scope == CAT_SCOPE_SAVE) snprintf(b.line, sizeof b.line, "%s · %s", menu_text(UI_CAT_P_ON_SAVE), menu_text(kAt[ap]));
            else {   // alone, so it starts the line
                snprintf(b.line, sizeof b.line, "%s", menu_text(kAt[ap]));
                if (b.line[0] >= 'a' && b.line[0] <= 'z') b.line[0] = (char)(b.line[0] - 'a' + 'A');
            }
        }
    } else {
        b.sw = 2;
        snprintf(b.head, sizeof b.head, "%s", menu_text(UI_MENU_OFF));
        b.head_col = kOffText;
        b.cap = g_pad ? "X" : "Space";
        snprintf(b.line, sizeof b.line, "%s", menu_text(UI_CAT_P_OFF_LINE));
    }
    if ((r->flags & CAT_F_PARTS) && b.sw && b.sw != 4) {   // this switch is every part's, and says so
        snprintf(t, sizeof t, menu_text(UI_CAT_PN_WHOLE), b.head);
        snprintf(b.head, sizeof b.head, "%s", t);
        if (b.cap && on_part()) b.cap = NULL, snprintf(b.line, sizeof b.line, "%s", menu_text(UI_CAT_PN_WHOLE_LINE));   // X is the part's
    }
    const bool made = r->on && (r->again || r->making);
    if (!pending && r->on && r->again) {   // its library or files could not be made: why, and Try again
        snprintf(b.line, sizeof b.line, "%s", r->health_why);
        b.cap = NULL, b.line_col = kBadText, b.button = BTN_AGAIN;
    }
    // an update that came, or a setting read at start; a setting not over Try again, which a restart may not do by itself
    if (!pending && (!(r->on && r->again) || (r->waits & CAT_WAITS_UPDATE)) && cat_waits_line(r, t, sizeof t)) {
        snprintf(b.line, sizeof b.line, "%s", t);   // through t: without a wait it empties what it is given
        b.cap = NULL, b.line_col = kPendText;
        if (cat_restart_state() != CAT_RESTART_STARTED) b.button = BTN_RESTART;
    }
    if (cat_update_line(r, t, sizeof t)) {   // the library has another version: both, and Update
        snprintf(b.line, sizeof b.line, "%s", t);
        b.cap = NULL, b.line_col = kSub;
        b.button = BTN_UPDATE, b.button_greyed = cat_queue_waits(r->id) != 0;
        if (b.button_greyed) snprintf(b.line, sizeof b.line, "%s", menu_text(UI_CAT_QUEUE_WAITING));
    }
    const CatOwn *own = own_of_page();
    if (own && own->found && b.button != BTN_UPDATE) {
        snprintf(b.line, sizeof b.line, "%s", own->unmet ? menu_text(UI_CAT_JOB_WHY_NEEDS_GAME) : own->newer == own->found ? menu_text(UI_CAT_FILE_NEWER) : found_word(own));
        b.cap = NULL, b.line_col = own->unmet ? kit::kHealthNote : kit::kHealthOk;
        b.button = BTN_FILES, b.button_greyed = own->unmet || cat_queue_waits(r->id);
        if (cat_queue_waits(r->id)) snprintf(b.line, sizeof b.line, "%s", menu_text(UI_CAT_QUEUE_WAITING)), b.line_col = kSub;
    } else if (((own && own->missing) || (r->flags & CAT_F_UPDATE_PAGE)) && !b.button && r->homepage[0]) {   // the rest, or the newer version, is on its page
        if (r->flags & CAT_F_UPDATE_PAGE) snprintf(b.line, sizeof b.line, "%s", menu_text(UI_CAT_FILE_PAGE_NEWER)), b.cap = NULL, b.line_col = kSub;
        if (g_opened) snprintf(b.line, sizeof b.line, "%s", opened_line()), snprintf(b.url, sizeof b.url, "%s", page_url(r)), b.cap = NULL, b.line_col = kSub;
        b.button = BTN_OPEN;
    }
    part_opened(&b);
    ModLibStatus st;
    modlib_status(&st);
    if (!busy && job.why[0]) {
        b.cap = NULL, b.line_col = cat_job_line(&job, b.line, sizeof b.line) ? kit::kCaution : kSub;
    } else if (!busy && !made && !(r->waits & CAT_WAITS_UPDATE) && !(r->flags & CAT_F_UPDATE) && !strcmp(st.last_id, r->id) && st.last_outcome == MODLIB_DONE_UPDATED &&
               st.last_kind == MODLIB_JOB_UPDATE) {
        if (r->version[0]) snprintf(b.line, sizeof b.line, menu_text(UI_CAT_JOB_UPDATED), r->version);   // off: nothing waits
        else snprintf(b.line, sizeof b.line, "%s", menu_text(UI_CAT_LIBRARY_UPDATED));
        b.cap = NULL, b.line_col = kit::kHealthOk;
    }
    if (busy) b.remove = false;
    return b;
}

// "Open its page", beside the byline: a mod that isn't ours and has a page. Not while the action bar has that button.
static bool page_btn(const CatRow *r, const Bar &b) {
    return r->homepage[0] && !(r->flags & CAT_F_BUILTIN) && b.button != BTN_OPEN && b.x != X_OPEN;
}
// Its words, with the site's name where that is known.
static const char *page_btn_word(const CatRow *r, char *buf, size_t cap) {
    static const struct { const char *host, *name; } kSites[] = {{"gamebanana.com", "GameBanana"}, {"nexusmods.com", "Nexus Mods"}, {"github.com", "GitHub"}};
    const char *h = strncmp(r->homepage, "https://", 8) ? "" : r->homepage + 8;
    if (!strncmp(h, "www.", 4)) h += 4;
    for (const auto &s : kSites) {
        const size_t n = strlen(s.host);
        if (strncmp(h, s.host, n) || (h[n] && !strchr("/?#:", h[n]))) continue;
        snprintf(buf, cap, menu_text(UI_CAT_PN_SITE_PAGE), s.name);
        return buf;
    }
    return menu_text(UI_CAT_PN_ITS_PAGE);
}

// What the cursor can go to in the bar, from left to right, then the button over it; returns how many.
static int bar_items(const CatRow *r, const Bar &b, int out[5]) {
    int n = 0;
    if (b.sw && b.sw != 4) out[n++] = BAR_SWITCH;
    if (b.x) out[n++] = BAR_X;
    if (b.button && !b.button_greyed) out[n++] = BAR_ACTION;
    if (b.remove) out[n++] = BAR_REMOVE;
    if (page_btn(r, b)) out[n++] = BAR_PAGE;
    return n;
}
static bool bar_empty(void) {
    const CatRow *r = cat_row(g_row);
    int items[5];
    return !r || !bar_items(r, bar_of(r), items);
}
static bool bar_at_top(void) {   // no "Open its page" over the piece under the cursor
    const CatRow *r = cat_row(g_row);
    return !r || g_bar_at == BAR_PAGE || !page_btn(r, bar_of(r));
}
static bool bar_on(int item) { return g_at == AT_BAR && g_bar_at == item; }

// The switch: a rounded track and knob; green and glowing when on, amber while a change waits, greyed when
// it can't turn on. A click turns the mod on or off (through the window's confirm).
static bool draw_switch(ImDrawList *dl, ImVec2 a, const Bar &b, float scale) {
    const float w = px(84, scale), h = px(34, scale), r = h * 0.5f;
    const ImVec2 e(a.x + w, a.y + h);
    ImGui::SetCursorScreenPos(a);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    const bool clicked = ImGui::InvisibleButton("##switch", ImVec2(w, h)) && b.sw != 4;
    ImGui::PopItemFlag();
    ImU32 track = IM_COL32(38, 48, 60, 255), knob = IM_COL32(138, 150, 163, 255);
    if (b.sw == 1) {
        track = IM_COL32(29, 107, 90, 255), knob = IM_COL32(234, 255, 246, 255);
        for (int k = 3; k >= 1; k--)   // the glow
            dl->AddRect(ImVec2(a.x - k * 2.0f * scale, a.y - k * 2.0f * scale), ImVec2(e.x + k * 2.0f * scale, e.y + k * 2.0f * scale),
                        IM_COL32(47, 208, 160, 26), r + k * 2.0f * scale, 0, 2.0f * scale);
    } else if (b.sw == 3) {
        track = IM_COL32(90, 71, 32, 255), knob = IM_COL32(255, 226, 160, 255);
    } else if (b.sw == 4) {
        track = IM_COL32(38, 48, 60, 110), knob = IM_COL32(138, 150, 163, 110);
    }
    dl->AddRectFilled(a, e, track, r);
    const float kr = r - px(5, scale), kx = b.sw_right ? e.x - r : a.x + r;
    dl->AddCircleFilled(ImVec2(kx, a.y + r), kr, knob, 24);
    if (bar_on(BAR_SWITCH)) dl->AddRect(ImVec2(a.x - px(5, scale), a.y - px(5, scale)), ImVec2(e.x + px(5, scale), e.y + px(5, scale)), look::kRim, r + px(5, scale), 0, 2.0f * scale);
    return clicked;
}

// A button at the bar's right: primary (Install, cyan; Update, green) or quiet (Restart now; Remove in salmon), with
// its pad cap. Returns true on a click.
static float bar_button_w(const char *label, const char *cap, float scale) {
    return ImGui::CalcTextSize(label).x + (cap ? look::cap_width(cap, scale, cap[1] == 0) + px(8, scale) : 0) + px(36, scale);
}
static bool bar_btn(const char *id, ImVec2 a, ImVec2 b, const char *label, const char *cap, int kind, bool greyed, bool focus, float scale) {
    ImGui::SetCursorScreenPos(a);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(b.x - a.x, b.y - a.y)) && !greyed;
    ImGui::PopItemFlag();
    const bool hov = ImGui::IsItemHovered();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    // kind: 0 primary cyan, 1 update green, 2 quiet, 3 remove (salmon)
    ImU32 fill = kind == 0 ? IM_COL32(29, 107, 117, 255) : kind == 1 ? IM_COL32(42, 74, 31, 255) : IM_COL32(21, 28, 38, 255);
    ImU32 rim = kind == 0 ? IM_COL32(67, 198, 212, 255) : kind == 1 ? IM_COL32(127, 208, 96, 255) : kind == 3 ? IM_COL32(106, 58, 54, 255) : IM_COL32(58, 70, 82, 255);
    ImU32 text = kind == 3 ? IM_COL32(255, 176, 160, 255) : look::kText;
    if (focus) rim = look::kRim;
    if (hov && !greyed) fill = (fill & 0x00FFFFFF) | 0xFF000000, fill += IM_COL32(12, 14, 16, 0);
    if (greyed) fill = (fill & 0x00FFFFFF) | IM_COL32(0, 0, 0, 110), rim = (rim & 0x00FFFFFF) | IM_COL32(0, 0, 0, 110), text = look::kDisabled;
    dl->AddRectFilled(a, b, fill);
    dl->AddRect(a, b, rim, 0, 0, (kind <= 1 || focus ? 2.0f : 1.0f) * scale);
    const float cy = (a.y + b.y) * 0.5f;
    float x = a.x + px(16, scale);
    if (cap) x += look::cap(dl, x, cy, cap, scale, cap[1] == 0) + px(8, scale);
    const ImVec2 ts = ImGui::CalcTextSize(label);
    dl->AddText(ImVec2(x, roundf(cy - ts.y * 0.5f)), text, label);
    return clicked;
}

static const char *button_label(int button) {
    const CatOwn *own = button == BTN_FILES ? cat_own(g_row) : NULL;
    if (own) return files_word(own);
    return menu_text(button == BTN_INSTALL ? UI_MODS_INSTALL : button == BTN_UPDATE ? UI_MODS_UPDATE : button == BTN_OPEN ? UI_CAT_JOB_OPEN_PAGE : button == BTN_AGAIN ? UI_MODS_AGAIN : UI_MODS_RESTART);
}

static void open_page(const CatRow *r, const char *url) {
    g_opened = plat_open_url(url) ? 1 : -1, g_copied = 0;
    rt_log("catalog: %s's page %s%s", r->id, url, g_opened > 0 ? "" : ": could not start the browser");
}

void catpage::open_part_page(const CatRow *r, const char *page) {
    snprintf(g_part_url, sizeof g_part_url, "%s", page);
    g_part_url_until = ImGui::GetTime() + 20.0;
    open_page(r, page[0] ? page : r->homepage);
}

static void do_button(int row, const CatRow *r, int button, void (*toggle)(int)) {
    if (button == BTN_INSTALL) {
        rt_log("catalog: install %s", r->id);
        if (toggle) toggle(row);
        else catalog_queue_ask(row);
    } else if (button == BTN_UPDATE) {
        rt_log("catalog: update %s", r->id);
        catalog_queue_update(row);
    } else if (button == BTN_FILES) {
        rt_log("catalog: install the files of %s", r->id);
        catalog_queue_files(row);
    } else if (button == BTN_OPEN) {
        g_part_url[0] = 0;
        open_page(r, r->homepage);
    } else if (button == BTN_AGAIN) {
        rt_log("catalog: try again for %s", r->id);
        if (cat_again(row) < 0) rt_log("catalog: %s was not asked for again", r->id);
    } else if (button == BTN_RESTART) {
        rt_log("catalog: restart now from %s's page", r->id);
        catalog_restart_request();
    }
}

static void open_its_page(const CatRow *r) {   // the button beside the byline; the action bar says for a while how it went
    g_part_url[0] = 0, g_say[0] = 0;
    open_page(r, r->homepage);
    g_page_until = ImGui::GetTime() + 8.0;
}

static void do_copy(const CatRow *r) {
    g_copied = plat_clipboard_set(page_url(r)) ? 1 : -1;
    rt_log("catalog: %s's link copied%s", r->id, g_copied > 0 ? "" : ": no clipboard");
}

static void do_x(int row, const CatRow *r, int x) {
    if (x == X_COPY) do_copy(r);
    else if (x == X_OPEN) do_button(row, r, BTN_OPEN, NULL);
}
static const char *x_word(int x) { return menu_text(x == X_OPEN ? UI_CAT_JOB_OPEN_PAGE : UI_CAT_GET_COPY); }

// Remove's word on its button: a pad's Y is held, a click or Del is not.
// brief: where the bar has no room for it (the footer says it too).
static const char *remove_word(bool brief = false) { return menu_text(g_pad && !brief ? UI_CAT_HOLD_REMOVE : UI_MODS_REMOVE); }

// Nothing is left of the mod to install again once its files are gone (a merged or hand-copied one), so its card goes too.
// While the library's list hasn't been read, what the mod says of where it came from decides.
static bool leaves_no_card(const CatRow *r) {
    if (r->flags & CAT_F_LISTED) return false;
    return cat_library_state() == CAT_LIBRARY_OK || (r->source == CAT_SRC_IMPORTED && !r->homepage[0]);
}

static void do_remove(const CatRow *r) {
    rt_log("catalog: remove %s%s%s accepted", r->id, g_remove_part[0] ? " part " : "", g_remove_part);
    if (g_remove_part[0]) {
        cat_job_remove_part(g_row, g_remove_part);
    } else {
        if (leaves_no_card(r)) catalog_window_leaves(r->id, r->name);
        cat_job_remove(r);
    }
    g_remove_ask = false;
}

// The Remove question's line about the mods that need this one, "" when none does. Built anew only when the rows are: the
// search goes over every row's needs.
static const char *needed_by_line(int row) {
    static char line[400];
    static uint64_t at;
    static int of = -1;
    static const char *in;   // the text's own words: another one in another language
    static char part[CAT_ID];
    if (at == cat_generation() && of == row && !strcmp(part, g_remove_part) && in == menu_text(UI_CAT_JOB_NEEDS_IT)) return line;
    at = cat_generation(), of = row, in = menu_text(UI_CAT_JOB_NEEDS_IT);
    snprintf(part, sizeof part, "%s", g_remove_part);
    int who[CATP_MISSING_NAMED];
    const int n = cat_part_needed_by(row, part[0] ? part : NULL, who, CATP_MISSING_NAMED), shown = n < CATP_MISSING_NAMED ? n : CATP_MISSING_NAMED;
    line[0] = 0;
    if (!n) return line;
    char names[CATP_MISSING_NAMED][CAT_NAME], text[300];
    for (int i = 0; i < shown; i++) {
        const CatRow *r = cat_row(who[i]);
        char mark[32] = "", name[CAT_NAME];
        if (!r->on) snprintf(mark, sizeof mark, " %s", menu_text(UI_CAT_JOB_NEEDS_OFF));
        cat_text_copy(name, sizeof name - strlen(mark), r->name);   // a long name is cut, not its mark
        snprintf(names[i], sizeof names[i], "%s%s", name, mark);
    }
    cat_names_text(names, shown, n, text, sizeof text);
    snprintf(line, sizeof line, menu_text(n == 1 ? UI_CAT_JOB_NEEDS_IT_ONE : UI_CAT_JOB_NEEDS_IT), text);
    return line;
}

// How many saves need what the Remove question is about. Kept for half a second: every frame asks.
static int remove_saves(int row) {
    if (!g_remove_part[0]) return cat_saves_of(row);
    static char part[CAT_ID];
    static uint64_t gen;
    static double until;
    static int n;
    const double now = ImGui::GetTime();
    if (gen == cat_generation() && !strcmp(part, g_remove_part) && now < until) return n;
    char id[CAT_ID];
    gen = cat_generation(), until = now + 0.5, snprintf(part, sizeof part, "%s", g_remove_part);
    return n = cat_part_id(row, part, id, sizeof id) ? cat_saves_of_mod(id) : 0;
}

static void action_bar(int row, const CatRow *r, float scale, void (*toggle)(int)) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float w = ImGui::GetContentRegionAvail().x, F = ImGui::GetFontSize(), pad = px(18, scale), bh = px(44, scale);
    const float hs = roundf(F * 1.05f), ls = roundf(F * 0.78f);
    Bar b = g_remove_ask ? Bar{} : bar_of(r);
    if (g_say[0] && ImGui::GetTime() < g_say_until && b.progress < 0) {
        snprintf(b.line, sizeof b.line, "%s", g_say);
        b.line_col = g_say_plain ? kit::kDim : kit::kHealthNote, b.cap = NULL, b.url[0] = 0, b.then = NULL;
    }
    else if (ImGui::GetTime() < g_page_until && b.progress < 0 && !g_remove_ask && g_opened) {
        snprintf(b.line, sizeof b.line, "%s", opened_line());
        snprintf(b.url, sizeof b.url, "%s", r->homepage);
        b.line_col = kSub, b.cap = NULL;
    }
    // the cap of the button at the right: none while the cursor is on another piece of the bar or a stop of the document, which A then takes
    const char *a_cap = b.button == BTN_RESTART || (g_at == AT_BAR && g_bar_at != BAR_ACTION) ? NULL : g_pad ? "A" : "Enter";
    // what is left of the row for the mod's state once its switch and buttons have theirs
    const auto room_beside = [&](bool brief) {
        float room = w - pad * 2 - px(12, scale);
        if (b.sw) room -= px(84, scale) + px(18, scale);
        if (b.remove) room -= bar_button_w(remove_word(brief), g_pad ? "Y" : "Del", scale) + px(12, scale);
        if (b.x) room -= bar_button_w(x_word(b.x), g_pad ? "X" : "Space", scale) + px(12, scale);
        if (b.button) room -= bar_button_w(button_label(b.button), a_cap, scale);
        return room;
    };
    const bool brief = b.remove && ImGui::GetFont()->CalcTextSizeA(hs, FLT_MAX, 0, b.head).x > room_beside(false);
    // as tall as its text needs: one row each as ever, more for a state or a reason that wraps beside the buttons
    const float head_step = roundf(hs * 1.15f);
    const bool head_two = b.progress < 0 && ImGui::GetFont()->CalcTextSizeA(hs, FLT_MAX, 0, b.head).x > room_beside(brief);
    const float head_h = head_two ? hs + head_step : hs;
    float h = px(82, scale), line_h = 0;
    if (b.line[0] && b.progress < 0) {
        float text_w = room_beside(brief);
        if (b.cap) text_w -= look::cap_width(b.cap, scale * 0.85f, b.cap[1] == 0) + px(6, scale);
        line_h = ImGui::GetFont()->CalcTextSizeA(ls, FLT_MAX, text_w, b.line).y;
        if (line_h <= ls * 1.5f && !head_two) line_h = 0;
    }
    if (head_two || line_h > 0) h = fmaxf(h, head_h + line_h + px(34, scale));
    // under that row, as wide as the bar: the address and what to do with the download
    float below = 0, url_h = 0;
    if (b.url[0]) below += url_h = ImGui::GetFont()->CalcTextSizeA(ls, FLT_MAX, w - pad * 2, b.url).y + px(4, scale);
    if (b.then) below += ImGui::GetFont()->CalcTextSizeA(ls, FLT_MAX, w - pad * 2, b.then).y + px(4, scale);
    if (below > 0) h += below += px(8, scale);
    // the Remove question: who needs the mod, then what the player loses or where it comes back from
    const float small = roundf(F * 0.72f), gap = px(5, scale);
    enum { ASKS = 3 };
    char ask[ASKS][400] = {"", "", ""};
    float ask_w = 0, ask_h[ASKS] = {0, 0, 0}, asks_h = 0;
    if (g_remove_ask) {
        snprintf(ask[0], sizeof ask[0], "%s", needed_by_line(row));
        const int saves = remove_saves(row);
        // before where a reinstall comes from: the saves that need it meanwhile
        if (saves) snprintf(ask[1], sizeof ask[1], menu_text(ui_plural_id(menu_lang(), saves, UI_CAT_SN_REMOVE_ONE, UI_CAT_SN_REMOVE)), saves);
        else if (g_remove_part[0]) snprintf(ask[1], sizeof ask[1], "%s", menu_text(UI_CAT_PARTS_KEEPS));
        else if (!leaves_no_card(r)) snprintf(ask[1], sizeof ask[1], "%s", menu_text(UI_CAT_P_REMOVE_LIB));
        // a mod whose card goes with it can't be brought back from here: always said, and louder
        if (!g_remove_part[0] && leaves_no_card(r)) snprintf(ask[2], sizeof ask[2], "%s", menu_text(UI_CAT_P_REMOVE_HAND));
        ask_w = w - pad * 2 - px(24, scale) - bar_button_w(menu_text(UI_MODS_REMOVE), NULL, scale) - bar_button_w(menu_text(UI_CAT_NO), NULL, scale);
        for (int i = 0; i < ASKS; i++)
            if (ask[i][0]) asks_h += ask_h[i] = ImGui::GetFont()->CalcTextSizeA(small, FLT_MAX, ask_w, ask[i]).y + gap;
        h = fmaxf(h, hs + asks_h + px(30, scale));
    }
    const ImVec2 a = ImGui::GetCursorScreenPos(), e(a.x + w, a.y + h);
    dl->AddRectFilled(a, e, kBarFill);
    dl->AddRect(a, e, kBarRim);
    const float cy = (a.y + e.y - below) * 0.5f;
    float right = e.x - pad;
    char t[CAT_NAME + CAT_LABEL + 64];
    if (g_remove_ask) {   // Remove: asks first, starting on Cancel
        const CatSetting *part = g_remove_part[0] ? part_setting(row, g_remove_part) : NULL;
        snprintf(t, sizeof t, menu_text(UI_CAT_P_REMOVE_ASK), part ? part->label : r->name);
        const char *rm = menu_text(UI_MODS_REMOVE), *no = menu_text(UI_CAT_NO);
        const float rw = bar_button_w(rm, NULL, scale), nw = bar_button_w(no, NULL, scale);
        const ImVec2 ra(right - rw, cy - bh * 0.5f), na(ra.x - px(14, scale) - nw, ra.y);
        if (bar_btn("##rm_yes", ra, ImVec2(ra.x + rw, ra.y + bh), rm, NULL, 3, false, g_remove_sel == 1, scale)) do_remove(r);
        else if (bar_btn("##rm_no", na, ImVec2(na.x + nw, na.y + bh), no, NULL, 2, false, g_remove_sel == 0, scale)) {
            rt_log("catalog: remove %s cancelled", r->id);
            g_remove_ask = false;
        }
        dl->PushClipRect(a, ImVec2(na.x - px(10, scale), e.y), true);
        float y = roundf(cy - (hs + asks_h) * 0.5f);
        dl->AddText(ImGui::GetFont(), hs, ImVec2(a.x + pad, y), kBadText, t);
        y += hs;
        for (int i = 0; i < ASKS; i++) {
            const bool warn = i != 1 || remove_saves(row) > 0;
            if (ask[i][0]) look::draw_wrapped(dl, ImVec2(a.x + pad, y + gap), ask_w, small, warn ? kit::kHealthNote : kSub, ask[i]);
            y += ask_h[i];
        }
        dl->PopClipRect();
        ImGui::SetCursorScreenPos(a);
        ImGui::Dummy(ImVec2(w, h));
        return;
    }
    float x = a.x + pad;
    if (b.sw) {
        if (draw_switch(dl, ImVec2(x, cy - px(17, scale)), b, scale) && toggle) toggle(row);
        x += px(84, scale) + px(18, scale);
    }
    // the buttons at the right: Remove (Y), then the action's (A) before it
    if (b.remove) {
        const char *rm = remove_word(brief), *cap = g_pad ? "Y" : "Del";
        const float bw = bar_button_w(rm, cap, scale);
        const ImVec2 ba(right - bw, cy - bh * 0.5f);
        if (bar_btn("##remove", ba, ImVec2(right, ba.y + bh), rm, cap, 3, false, bar_on(BAR_REMOVE), scale)) ask_remove("");
        if (g_hold_from >= 0) {   // how far the hold is
            const float k = fminf((float)((ImGui::GetTime() - g_hold_from) / kHold), 1.0f);
            dl->AddRectFilled(ba, ImVec2(ba.x + bw * k, ba.y + bh), IM_COL32(255, 176, 160, 70));
        }
        right = ba.x - px(12, scale);
    }
    if (b.button) {
        const char *label = button_label(b.button);
        const float bw = bar_button_w(label, a_cap, scale);
        const ImVec2 ba(right - bw, cy - bh * 0.5f);
        if (bar_btn("##action", ba, ImVec2(right, ba.y + bh), label, a_cap, b.button == BTN_INSTALL || b.button == BTN_OPEN || b.button == BTN_FILES ? 0 : b.button == BTN_UPDATE ? 1 : 2,
                    b.button_greyed, bar_on(BAR_ACTION), scale))
            do_button(row, r, b.button, toggle);
        right = ba.x - px(12, scale);
    }
    if (b.x) {
        const char *label = x_word(b.x), *cap = g_pad ? "X" : "Space";
        const float bw = bar_button_w(label, cap, scale);
        const ImVec2 ba(right - bw, cy - bh * 0.5f);
        if (bar_btn("##copy", ba, ImVec2(right, ba.y + bh), label, cap, 2, false, bar_on(BAR_X), scale)) do_x(row, r, b.x);
        right = ba.x - px(12, scale);
    }
    // the state and the line under it
    dl->PushClipRect(a, ImVec2(right, e.y), true);
    const float top = roundf(cy - (head_h + (line_h > 0 ? px(6, scale) + line_h : 0)) * 0.5f);   // several rows: all of them centered together
    const float hy = head_two || line_h > 0 ? top : b.line[0] || b.progress >= 0 ? cy - hs - px(1, scale) : cy - hs * 0.5f;
    if (head_two) kit::fit_text2(dl, ImGui::GetFont(), hs, ImVec2(x, hy), head_step, b.head_col, b.head, right - x);
    else kit::fit_text(dl, ImGui::GetFont(), hs, ImVec2(x, hy), b.head_col, b.head, right - x);
    if (b.progress >= 0) {
        const float bw = right - x, by = cy + px(8, scale), th = px(8, scale);
        dl->AddRectFilled(ImVec2(x, by), ImVec2(x + bw, by + th), IM_COL32(38, 48, 60, 255));
        dl->AddRectFilled(ImVec2(x, by), ImVec2(x + bw * fminf(fmaxf(b.progress, 0), 1), by + th), kTabLine);
    } else if (b.line[0]) {
        float lx = x;
        const float ly = line_h > 0 ? top + head_h + px(6, scale) : cy + px(5, scale);
        if (b.cap) {   // "X turns it on", "X again to undo": the cap the player presses
            lx += look::cap(dl, lx, ly + ls * 0.55f, b.cap, scale * 0.85f, b.cap[1] == 0) + px(6, scale);
        }
        dl->AddText(ImGui::GetFont(), ls, ImVec2(lx, ly), b.line_col, b.line, NULL, right - lx);
    }
    dl->PopClipRect();
    const float uy = e.y - below;
    if (b.url[0]) dl->AddText(ImGui::GetFont(), ls, ImVec2(a.x + pad, uy), look::kLabel, b.url, NULL, w - pad * 2);
    if (b.then) dl->AddText(ImGui::GetFont(), ls, ImVec2(a.x + pad, uy + url_h), kSub, b.then, NULL, w - pad * 2);
    ImGui::SetCursorScreenPos(a);
    ImGui::Dummy(ImVec2(w, h));
}

// ---- the head: name, the author's byline, tagline; the chips

// How many rows of the catalog this author made (the grid's Author filter counts the same way).
static int author_mods(const char *author) {
    int n = 0;
    for (int i = 0; author[0] && i < cat_count(); i++) n += cat_same_author(cat_row(i)->author, author);
    return n;
}

static void head(const CatRow *r, float scale) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float F = ImGui::GetFontSize(), w = ImGui::GetContentRegionAvail().x;
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const float ns = roundf(F * 1.55f), ts = roundf(F * 0.9f);
    const bool page = page_btn(r, bar_of(r));
    const float bs = r->author[0] ? roundf(F * 1.05f) : 0, bh = page || r->author[0] ? roundf(F * (page ? 1.6f : 1.45f)) : 0;   // the byline
    const float by = a.y + ns + px(4, scale), ty = by + bh + (bh ? px(2, scale) : 0);
    dl->PushClipRect(a, ImVec2(a.x + w, ty + ts + px(6, scale)), true);
    dl->AddText(ImGui::GetFont(), ns, a, look::kText, r->name);
    float edge = a.x + w;   // where the byline ends
    if (page) {   // "Open its page" at the right of that row
        char buf[CAT_LABEL + 32];
        const char *t = page_btn_word(r, buf, sizeof buf);
        const float fs = roundf(F * 0.82f), tw = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, t).x, bw = tw + px(28, scale);
        const ImVec2 back = ImGui::GetCursorScreenPos(), ba(a.x + w - bw - px(1, scale), by), be(a.x + w - px(1, scale), by + bh);
        ImGui::SetCursorScreenPos(ba);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        if (ImGui::InvisibleButton("##its_page", ImVec2(be.x - ba.x, bh))) open_its_page(r);
        ImGui::PopItemFlag();
        const bool focus = bar_on(BAR_PAGE);
        dl->AddRectFilled(ba, be, ImGui::IsItemHovered() ? IM_COL32(33, 42, 54, 255) : IM_COL32(21, 28, 38, 255));
        dl->AddRect(ba, be, focus ? look::kRim : IM_COL32(58, 70, 82, 255), 0, 0, (focus ? 2.0f : 1.0f) * scale);
        dl->AddText(ImGui::GetFont(), fs, ImVec2(ba.x + px(14, scale), roundf(by + (bh - fs) * 0.5f)), look::kText, t);
        ImGui::SetCursorScreenPos(back);
        edge = ba.x - px(12, scale);
    }
    if (r->author[0]) {   // the author, a size below the name: a monogram, the name in the accent, how many mods they have
        const float d = bh - px(4, scale), cy = by + bh * 0.5f;
        monogram(dl, ImVec2(a.x + d * 0.5f, cy), d, r->author, scale);
        float x = a.x + d + px(10, scale);
        const ImVec2 az = ImGui::GetFont()->CalcTextSizeA(bs, FLT_MAX, 0, r->author);
        kit::fit_text(dl, ImGui::GetFont(), bs, ImVec2(x, roundf(cy - az.y * 0.5f)), look::kLabel, r->author, edge - x);
        x = fminf(x + az.x, edge);
        const int n = author_mods(r->author);
        if (n > 1) {
            char t[96], c[80];
            snprintf(c, sizeof c, menu_text(ui_plural_id(menu_lang(), n, UI_CAT_P_AUTHOR_MODS_ONE, UI_CAT_P_AUTHOR_MODS)), n);
            snprintf(t, sizeof t, "  ·  %s", c);
            const float cs = roundf(F * 0.82f);
            const ImVec2 cz = ImGui::GetFont()->CalcTextSizeA(cs, FLT_MAX, 0, t);
            if (x + cz.x <= edge) dl->AddText(ImGui::GetFont(), cs, ImVec2(x, roundf(cy - cz.y * 0.5f)), kit::kDim, t), x += cz.x;
            // the mouse: the byline is More by (the pad's View, the keyboard's M)
            const ImVec2 back = ImGui::GetCursorScreenPos();
            ImGui::SetCursorScreenPos(ImVec2(a.x, by));
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
            if (ImGui::InvisibleButton("##more_by", ImVec2(fmaxf(1.0f, x - a.x), bh))) catalog_window_more_by(r->author);
            ImGui::PopItemFlag();
            if (ImGui::IsItemHovered()) dl->AddLine(ImVec2(a.x + d + px(10, scale), by + bh - px(3, scale)), ImVec2(x, by + bh - px(3, scale)), look::kLabel, px(1, scale));
            ImGui::SetCursorScreenPos(back);
        }
    }
    dl->AddText(ImGui::GetFont(), ts, ImVec2(a.x, ty), kTagline, r->tagline);
    dl->PopClipRect();
    ImGui::Dummy(ImVec2(w, ty - a.y + ts + px(14, scale)));
}

static void chips(const CatRow *r, float scale) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    char text[8 + CAT_CATEGORY_COUNT][96];
    ImU32 col[8 + CAT_CATEGORY_COUNT] = {0};
    int nb = 0;
    CatCategory cats[CAT_CATEGORY_COUNT];   // every category the mod lists, the primary one first
    for (int k = 0, nc = cat_row_categories(r, cats); k < nc; k++)
        snprintf(text[nb++], 96, "%s", menu_text((UiTextId)(UI_CAT_CATEGORY_OTHER + cats[k])));
    if (r->version[0]) snprintf(text[nb++], 96, menu_text(UI_CAT_PAGE_VERSION), r->version);
    if (r->flags & CAT_F_BUILTIN) snprintf(text[nb++], 96, "%s", menu_text(UI_CAT_BADGE_BUILTIN));
    else if (r->source == CAT_SRC_NEXUS || r->source == CAT_SRC_GAMEBANANA) snprintf(text[nb++], 96, menu_text(UI_CAT_LIBRARY_BADGE_SOURCE), cat_source_name(r->source));
    else if (r->flags & (CAT_F_MANUAL | CAT_F_OWN_PAGE)) {   // the library only lists it: the site it is downloaded from
        char site[CAT_LINK];
        cat_row_site(r, site, sizeof site);
        if (site[0]) snprintf(text[nb++], 96, menu_text(UI_CAT_LIBRARY_BADGE_SOURCE), site);
    }
    else snprintf(text[nb++], 96, "%s", r->source == CAT_SRC_LIBRARY ? menu_text(UI_CAT_LIBRARY_BADGE_LIBRARY) : cat_source_name(r->source));
    if (r->saves_safe) col[nb] = kit::kHealthOk, snprintf(text[nb++], 96, "%s", menu_text(UI_CAT_BADGE_SAVE_SAFE));
    if (r->flags & CAT_F_LIBRARY) snprintf(text[nb++], 96, "%s", menu_text(UI_CAT_BADGE_LIBRARY));
    if (g_mark) col[nb] = g_mark & CAT_F_NEW ? kit::kHealthBlocked : kit::kMakerOurs, snprintf(text[nb++], 96, "%s", menu_text(g_mark & CAT_F_NEW ? UI_CAT_NEW : UI_CAT_UPDATED));
    ImGui::Dummy(ImVec2(0, px(10, scale)));
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float right = o.x + ImGui::GetContentRegionAvail().x, bfs = ImGui::GetFontSize() * 0.72f, line = bfs + px(12, scale);
    float x = o.x, y = o.y;
    for (int i = 0; i < nb; i++) {
        const float bw = ImGui::GetFont()->CalcTextSizeA(bfs, FLT_MAX, 0, text[i]).x + px(12, scale);
        if (x > o.x && x + bw > right) x = o.x, y += line;
        x += kit::badge(dl, ImVec2(x, y), text[i], scale, col[i]) + px(5, scale);
    }
    ImGui::Dummy(ImVec2(0, y - o.y + line));
}

// The tabs under the chips: the chosen one's words white over a darker plate with the cyan line; Versions with a dot while
// the changelog changed since the player last read it.
static void tab_to(const CatRow *r, int tab) {
    g_tab = tab, g_stop = STOP_NONE, g_head_y = -1, g_enter = false;
    if (g_tab == TAB_SETTINGS) g_right = false;
    g_focus_new = g_focus_btn = g_at == AT_BODY;   // the rows' cursor (or a button's), unless it stays on the tabs
    ImGui::SetNavCursorVisible(g_tab == TAB_SETTINGS && g_at == AT_BODY);
    rt_log("catalog: page %s tab %d", r->id, g_tab);
}

static void page_tabs(const CatRow *r, bool dot, float scale) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float w = ImGui::GetContentRegionAvail().x, F = ImGui::GetFontSize(), h = roundf(F * 2.0f), padx = px(24, scale);
    const ImVec2 o = ImGui::GetCursorScreenPos();
    char names[PAGE_TABS][64];
    snprintf(names[TAB_OVERVIEW], 64, "%s", menu_text(UI_CAT_P_TAB_OVERVIEW));
    if (in_parts(r)) snprintf(names[TAB_SETTINGS], 64, "%s", menu_text(UI_CAT_FILE_PARTS));
    else if (r->setting_count) snprintf(names[TAB_SETTINGS], 64, menu_text(UI_CAT_P_TAB_SETTINGS), r->setting_count);
    else snprintf(names[TAB_SETTINGS], 64, "%s", menu_text(UI_CAT_P_TAB_SETTINGS_NONE));
    snprintf(names[TAB_CHANGELOG], 64, "%s", menu_text(UI_CAT_P_TAB_CHANGELOG));
    snprintf(names[TAB_CREDITS], 64, "%s", menu_text(UI_CAT_P_TAB_CREDITS));
    dl->AddRectFilled(ImVec2(o.x, o.y + h - px(2, scale)), ImVec2(o.x + w, o.y + h), kRuleDim);
    float x = o.x;
    for (int i = 0; i < PAGE_TABS; i++) {
        const float tw = ImGui::CalcTextSize(names[i]).x + padx * 2 + (i == TAB_CHANGELOG && dot ? px(14, scale) : 0);
        ImGui::SetCursorScreenPos(ImVec2(x, o.y));
        ImGui::PushID(i);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        if (ImGui::InvisibleButton("##ptab", ImVec2(tw, h)) && g_tab != i) g_at = AT_BODY, g_right = false, tab_to(r, i);
        ImGui::PopItemFlag();
        const bool hov = ImGui::IsItemHovered();
        ImGui::PopID();
        const bool on = g_tab == i;
        if (on && g_at == AT_TABS) {   // the cursor on it, as on the menu's own tabs (ui/menu.cpp tab_band): slanted, so nothing square under it
            const float s = px(12, scale);
            look::slant(dl, ImVec2(x, o.y), ImVec2(x + tw, o.y + h), s, look::kTabOn);
            look::slant_rim(dl, ImVec2(x, o.y), ImVec2(x + tw, o.y + h), s, look::kRim, fmaxf(px(2, scale), 1.5f));
        } else if (on) {
            dl->AddRectFilled(ImVec2(x, o.y), ImVec2(x + tw, o.y + h), IM_COL32(20, 35, 44, 255));
            dl->AddRectFilled(ImVec2(x, o.y + h - px(3, scale)), ImVec2(x + tw, o.y + h), kTabLine);
        } else if (hov) {
            dl->AddRectFilled(ImVec2(x, o.y), ImVec2(x + tw, o.y + h - px(2, scale)), look::kPlateHover);
        }
        const ImVec2 ts = ImGui::CalcTextSize(names[i]);
        dl->AddText(ImVec2(x + padx, roundf(o.y + (h - ts.y) * 0.5f)), on ? look::kText : kTagline, names[i]);
        if (i == TAB_CHANGELOG && dot) dl->AddCircleFilled(ImVec2(x + padx + ts.x + px(9, scale), o.y + h * 0.36f), px(4, scale), kit::kHealthNote, 12);
        x += tw;
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + h));
    ImGui::Dummy(ImVec2(w, px(12, scale)));
}

// ---- the tabs' bodies

// The scrolling body of a document tab: the left stick scrolls it by how far it is pushed, PgUp / PgDn too; a section jump eases there.
void catpage::body_scroll(float step_h) {
    ImGuiIO &io = ImGui::GetIO();
    static float rest;   // Dear ImGui scrolls by whole pixels: what a slow push has moved so far
    float sx, sy;
    menu_left_stick(&sx, &sy);
    if (sy != 0 && fabsf(sy) >= fabsf(sx) && g_at == AT_BODY && !g_right && !popup_open()) {
        rest -= sy * io.DeltaTime * 1400.0f;
        const float by = truncf(rest);
        rest -= by;
        if (by != 0) ImGui::SetScrollY(ImGui::GetScrollY() + by), g_scroll_to = -1, g_stop = STOP_NONE;
    } else rest = 0;
    if (!popup_open()) {
        if (ImGui::IsKeyPressed(ImGuiKey_PageDown, true)) ImGui::SetScrollY(ImGui::GetScrollY() + step_h * 0.85f), g_scroll_to = -1, g_stop = STOP_NONE;
        if (ImGui::IsKeyPressed(ImGuiKey_PageUp, true)) ImGui::SetScrollY(ImGui::GetScrollY() - step_h * 0.85f), g_scroll_to = -1, g_stop = STOP_NONE;
    }
    if (io.MouseWheel != 0) g_scroll_to = -1, g_stop = STOP_NONE;
    if (g_scroll_to >= 0) {   // ease to the section, a pixel a frame at least: Dear ImGui would round less away, and it would never arrive
        const float now = ImGui::GetScrollY(), left = fminf(g_scroll_to, ImGui::GetScrollMaxY()) - now, by = left * fminf(1.0f, io.DeltaTime * 14.0f);
        if (fabsf(left) <= 1.0f) ImGui::SetScrollY(now + left), g_scroll_to = -1;
        else ImGui::SetScrollY(now + (fabsf(by) < 1.0f ? (left > 0 ? 1.0f : -1.0f) : by));
    }
}

// UP / DOWN on a tab: to the heading or the stop (g_stops: what A can take) before or after, else a step of the page; UP
// at the top to the tabs. The left stick, which the menu turns into the D-pad, has scrolled the text already (body_scroll):
// of it only a new push UP at the top counts here.
void catpage::section_keys(float view, const Head *heads, int n, float top) {
    if (g_right || g_at != AT_BODY || popup_open()) return;
    const float most = ImGui::GetScrollMaxY(), now = fminf(g_scroll_to >= 0 ? g_scroll_to : ImGui::GetScrollY(), most), F = ImGui::GetFontSize();
    const Stop *at = NULL;
    for (const Stop &s : g_stops)
        if (s.id == g_stop) at = &s;
    if (!at) g_stop = STOP_NONE;
    const auto stop_at = [&](const Stop &s) {
        g_stop = s.id, g_head_y = -1;
        if (s.y - F * 2.5f < now) g_scroll_to = fmaxf(0.0f, s.y - F * 2.5f);
        else if (s.y + s.h + F > now + view) g_scroll_to = s.y + s.h + F - view;
    };
    if (g_enter) {   // down from the tabs: the version before stands first, so the cursor is on it at once
        g_enter = false;
        if (!g_stops.empty() && g_stops[0].id == STOP_BACK) stop_at(g_stops[0]);
    }
    if (g_moved == ImGui::GetFrameCount()) return;   // the press that came here
    const int dir = pressed(ImGuiKey_GamepadDpadDown, ImGuiKey_DownArrow, true) ? 1 : pressed(ImGuiKey_GamepadDpadUp, ImGuiKey_UpArrow, true) ? -1 : 0;
    if (!dir) return;
    float sx, sy;
    const bool stick = menu_left_stick(&sx, &sy) != 0;
    if (g_head_y >= 0 && fabsf(now - fminf(g_head_y, most)) > 2) g_head_y = -1;   // scrolled away since
    const float from = at ? at->y : g_head_y >= 0 ? g_head_y : now - 1;
    const Stop *stop = NULL;   // the next one that way
    for (const Stop &s : g_stops)
        if (dir > 0 ? s.y > from + 1 && (!stop || s.y < stop->y) : s.y < from - 1 && (!stop || s.y > stop->y)) stop = &s;
    float head = -1, over = -1;   // the next heading that way; the one the cursor stands under
    for (int i = 0; i < n; i++) {
        if (heads[i].level > 1 && n > 3) continue;   // long ones jump by # and ## sections
        const float y = fmaxf(0.0f, top + heads[i].y - 4);
        if (dir > 0 && head < 0 && y > fmaxf(from, now) + 2 && fminf(y, most) > now + 2) head = y;
        if (dir < 0 && y < fminf(from, now) - 2) head = y;
        if (y < from) over = y;
    }
    if (dir < 0 && now <= 2 && (stick || (!stop && !(at && over >= 0)))) {   // nothing above: a new press goes to the tabs
        if (pressed(ImGuiKey_GamepadDpadUp, ImGuiKey_UpArrow)) cursor_to(AT_TABS);
        return;
    }
    if (stick) return;
    const bool near = stop && (dir > 0 ? stop->y < now + view : stop->y + stop->h > now - view);
    if (dir < 0 && at && over >= now - 2 && !(stop && stop->y > over)) {   // from the first stop under a heading that is in view
        g_stop = STOP_NONE;
        return;
    }
    if (near && (head < 0 || (dir > 0 ? stop->y < head : stop->y > head))) return stop_at(*stop);
    if (at && dir > 0 && head < 0 && now >= most - 2) return;   // the last one: the cursor stays
    g_stop = STOP_NONE, g_head_y = head;
    if (head >= 0) g_scroll_to = head;
    else if (dir < 0 && n) g_scroll_to = 0;
    else g_scroll_to = fmaxf(0.0f, now + dir * view * 0.4f);
}

// A heading of the Overview over the card's own points and tiles: as a README's ## heads (b_header), which stand above them on the same tab.
static void overview_head(const char *t, int hue, float w, float scale) {
    char title[128];
    snprintf(title, sizeof title, "%s", t);
    const float h = hue >= 0 ? b_header(ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(), w, title, hue, scale) : 0;
    if (h > 0) ImGui::Dummy(ImVec2(w, h));
    else heading(t, scale);
}

void catpage::overview_card(const CatRow *r, float scale, bool keys) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *f = ImGui::GetFont();
    const float F = ImGui::GetFontSize(), w = ImGui::GetContentRegionAvail().x - px(14, scale);
    if (keys) section_keys(ImGui::GetWindowHeight());
    if (r->point_count) {
        overview_head(menu_text(UI_CAT_PAGE_WHAT_IT_DOES), r->hue, w, scale);
        for (int i = 0; i < r->point_count; i++) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            dl->AddCircleFilled(ImVec2(p.x + px(8, scale), p.y + F * 0.55f), px(3, scale), kBodyText, 12);
            ImGui::SetCursorScreenPos(ImVec2(p.x + px(22, scale), p.y));
            wrapped(r->points[i], kBodyText);
            ImGui::Dummy(ImVec2(0, px(3, scale)));
        }
    }
    struct Tile { UiTextId title; char text[160]; } tiles[8];
    int nt = 0;
    // a built-in part that ships no game files (live, mod_catalog_source.c) is a feature of the runtime too
    const bool files = (r->flags & CAT_F_DATA) && !((r->flags & CAT_F_BUILTIN) && (r->builds || r->applies < CAT_APPLIES_RESTART));
    if ((r->flags & CAT_F_DATA) && !files) tiles[nt].title = UI_CAT_PAGE_ADDS_FEATURE, snprintf(tiles[nt++].text, 160, "%s", menu_text(UI_CAT_PAGE_ADDS_FEATURE_TEXT));
    if (r->setting_count && !(r->flags & CAT_F_PARTS)) tiles[nt].title = UI_CAT_PAGE_ADDS_SETTINGS, snprintf(tiles[nt++].text, 160, menu_text(ui_plural_id(menu_lang(), r->setting_count, UI_CAT_PAGE_ADDS_SETTINGS_ONE, UI_CAT_PAGE_ADDS_SETTINGS_TEXT)), r->setting_count);
    if (r->flags & CAT_F_TUTORIAL) tiles[nt].title = UI_CAT_PAGE_ADDS_TUTORIAL, snprintf(tiles[nt++].text, 160, "%s", menu_text(UI_CAT_PAGE_ADDS_TUTORIAL_TEXT));
    if (r->flags & CAT_F_LUA) tiles[nt].title = UI_CAT_PAGE_ADDS_SCRIPT, snprintf(tiles[nt++].text, 160, "%s", menu_text(UI_CAT_PAGE_ADDS_SCRIPT_TEXT));
    if (files && !(r->flags & CAT_F_NO_FILES)) {
        tiles[nt].title = UI_CAT_PAGE_ADDS_FILES;
        if (r->load_rank) snprintf(tiles[nt++].text, 160, menu_text(UI_CAT_PAGE_ADDS_FILES_RANK), r->load_rank);
        else snprintf(tiles[nt++].text, 160, "%s", menu_text(UI_CAT_PAGE_ADDS_FILES_TEXT));
    }
    if (r->parts) tiles[nt].title = UI_CAT_PAGE_ADDS_PARTS, snprintf(tiles[nt++].text, 160, menu_text(ui_plural_id(menu_lang(), r->parts, UI_CAT_PAGE_ADDS_PARTS_ONE, UI_CAT_PAGE_ADDS_PARTS_TEXT)), r->parts);
    if (r->flags & CAT_F_LIBRARY) tiles[nt].title = UI_CAT_BADGE_LIBRARY, snprintf(tiles[nt++].text, 160, "%s", menu_text(UI_CAT_PAGE_ADDS_LIBRARY_TEXT));
    if (!nt || (nt == 1 && tiles[0].title == UI_CAT_PAGE_ADDS_FEATURE)) return;   // that it is included is said by its chip and the bar
    if (r->point_count) ImGui::Dummy(ImVec2(0, px(10, scale)));
    overview_head(menu_text(UI_CAT_PAGE_ADDS), r->hue, w, scale);
    const float gap = px(6, scale), cw = floorf((w - gap) * 0.5f), pad = px(9, scale);
    for (int i = 0; i < nt; i += 2) {   // a line of two: as tall as the taller
        float hh = 0;
        for (int k = i; k < i + 2 && k < nt; k++)
            hh = fmaxf(hh, F * 0.8f + px(4, scale) + f->CalcTextSizeA(F * 0.85f, FLT_MAX, cw - pad * 2, tiles[k].text).y);
        const ImVec2 o = ImGui::GetCursorScreenPos();
        for (int k = i; k < i + 2 && k < nt; k++) {
            const ImVec2 a(o.x + (k - i) * (cw + gap), o.y), b(a.x + cw, a.y + hh + pad * 2);
            dl->AddRectFilled(a, b, IM_COL32(22, 27, 39, 255));
            dl->AddText(f, F * 0.8f, ImVec2(a.x + pad, a.y + pad), look::kLabel, menu_text(tiles[k].title));
            dl->AddText(f, F * 0.85f, ImVec2(a.x + pad, a.y + pad + F * 0.8f + px(4, scale)), look::kText, tiles[k].text, NULL, cw - pad * 2);
        }
        ImGui::Dummy(ImVec2(w, hh + pad * 2 + gap));
    }
}

// What the pill beside the version that is here says: in use, in use from the next start, or only installed.
UiTextId catpage::version_pill(const CatRow *r) {
    if (r->flags & CAT_F_AVAILABLE) return UI_CAT_P_NOT_INSTALLED;
    if ((r->waits & CAT_WAITS_UPDATE) && !(r->waits & CAT_WAITS_QUEUED)) return UI_CAT_PAGE_NEXT_START;   // its files were replaced while it runs
    if (!r->on == !switch_waits(r) || r->making || r->again) return UI_CAT_FILE_INSTALLED;   // off, being made ready or could not be, or on from the next start or load: not in use now
    return UI_CAT_P_ACTIVE_PILL;
}
ImU32 catpage::pill_plate(UiTextId pill) {
    return pill == UI_CAT_P_ACTIVE_PILL ? IM_COL32(29, 107, 90, 255) : pill == UI_CAT_PAGE_NEXT_START ? IM_COL32(90, 71, 32, 255) : IM_COL32(58, 70, 86, 255);
}

// One version of the mod with its pill; button: also the version before's, or the one for staying on this one (cat_back_label).
static void version_row(const CatRow *r, const char *name, UiTextId pill, const char *button, bool busy, float scale) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *f = ImGui::GetFont();
    const float F = ImGui::GetFontSize(), w = ImGui::GetContentRegionAvail().x - px(14, scale), pad = px(15, scale), h = px(button ? 60 : 46, scale), ps = roundf(F * 0.7f);
    const float y = ImGui::GetCursorPosY(), bw = button ? kit::bar_button_width(button, scale) : 0, bh = px(44, scale);
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
    const float cy = (a.y + b.y) * 0.5f, end = button ? b.x - px(8, scale) - bw : b.x;
    const float pw = f->CalcTextSizeA(ps, FLT_MAX, 0, menu_text(pill)).x + px(14, scale), tw = fminf(ImGui::CalcTextSize(name).x, end - a.x - pad * 2 - px(12, scale) - pw);
    dl->AddRectFilled(a, b, look::kPlate);
    kit::fit_text(dl, f, F, ImVec2(a.x + pad, roundf(cy - F * 0.5f)), look::kText, name, tw + 1);
    const float x = a.x + pad + tw + px(12, scale), pt = roundf(cy - ps * 0.5f);
    dl->AddRectFilled(ImVec2(x, pt - px(3, scale)), ImVec2(x + pw, pt + ps + px(3, scale)), pill_plate(pill), 3.0f);
    dl->AddText(f, ps, ImVec2(x + px(7, scale), pt), look::kText, menu_text(pill));
    if (button) {
        const bool here = g_stop == STOP_BACK && g_at == AT_BODY && !g_right;
        if (bar_btn("##back", ImVec2(end, cy - bh * 0.5f), ImVec2(end + bw, cy + bh * 0.5f), button, NULL, 2, busy, here, scale) || (g_back_hit && !busy)) {
            rt_log("catalog: %s: %s", r->id, r->waits & CAT_WAITS_QUEUED ? "stay on this version" : "back to the version before");
            cat_back_press(r);
        }
        g_stops.push_back(Stop{y, h, STOP_BACK});
        ImGui::SetCursorScreenPos(a);
    }
    ImGui::Dummy(ImVec2(w, h));
}

// The versions on this PC, over the changelog: the one that is here, unless the changelog marks it, and the one before it, or while
// another one waits for the next start that one. Its button is greyed while the library works, with why under it.
static void version_rows(const CatRow *r, float scale) {
    char label[CAT_LABEL + CAT_VERSION], t[CAT_NAME + CAT_LABEL + 200];
    const bool other = cat_back_label(r, label, sizeof label) != 0, queued = (r->waits & CAT_WAITS_QUEUED) != 0;
    if (!other && catalog_readme_version_head() >= 0) return;
    if (!(r->flags & CAT_F_AVAILABLE)) heading(menu_text(UI_CAT_BACK_HEAD), scale);
    if (r->version[0]) snprintf(t, sizeof t, menu_text(UI_CAT_PAGE_VERSION), r->version);
    else snprintf(t, sizeof t, "%s", r->name);   // it names no version
    version_row(r, t, version_pill(r), NULL, false, scale);
    if (other) {
        char with[CAT_NAME + CAT_LABEL];
        const bool busy = cat_library_busy(with, sizeof with) != 0;
        const char *v = queued ? r->wait_version : r->kept_version;
        if (v[0]) snprintf(t, sizeof t, menu_text(UI_CAT_PAGE_VERSION), v);
        else snprintf(t, sizeof t, "%s", menu_text(queued && !(r->waits & CAT_WAITS_BACK) ? UI_MODS_UPDATE : UI_CAT_PN_BEFORE));
        version_row(r, t, queued ? UI_CAT_PAGE_NEXT_START : UI_CAT_PN_DOWNLOADED, label, busy, scale);
        if (busy) busy_words(with, t, sizeof t);
        else if (!queued || !cat_waits_line(r, t, sizeof t)) snprintf(t, sizeof t, "%s", menu_text(UI_CAT_BACK_LINE));
        wrapped(t, kSub);
    }
    ImGui::Dummy(ImVec2(0, px(10, scale)));
}

// Versions: the versions that are on this PC, then the changelog.
static void versions_body(const CatRow *r, float scale) {
    version_rows(r, scale);
    if (catalog_readme_changelog(scale)) return;
    section_keys(ImGui::GetWindowHeight());
    ImGui::Dummy(ImVec2(0, px(6, scale)));
    wrapped(menu_text((r->flags & CAT_F_AVAILABLE) ? UI_CAT_P_CHANGELOG_AVAIL : UI_CAT_P_NO_CHANGELOG), kSub);
}

// A group of names under a heading, with its line.
static void credit_block(const char *title, const char *names, const char *line, float scale) {
    heading(title, scale);
    if (names && names[0]) wrapped(names, look::kText);
    if (line && line[0]) wrapped(line, kSub);
}

static void credits_body(const CatRow *r, float scale) {
    section_keys(ImGui::GetWindowHeight());
    char names[CAT_CREDIT_NAMES * (CAT_AUTHOR + 2)] = "";   // all of them, and ", " between two
    if (r->author[0]) {
        credit_block(menu_text(UI_CAT_P_MADE_BY), r->author, NULL, scale);
    } else if (!g_info.credits.count) {
        wrapped(menu_text(UI_CAT_P_NO_AUTHOR), kSub);   // nobody named at all: a line, so the tab isn't blank
    }
    static const UiTextId kGroup[] = {UI_TEXT_COUNT, UI_CAT_P_CREDIT_TESTERS, UI_CAT_P_CREDIT_INSPIRATION, UI_CAT_P_CREDIT_THANKS,
                                      UI_CAT_P_CREDIT_TRANSLATION, UI_CAT_P_CREDIT_ART, UI_CAT_P_CREDIT_CODE};
    for (int i = 0; i < g_info.credits.count; i++) {
        const CatCreditGroup &g = g_info.credits.groups[i];
        names[0] = 0;
        for (int k = 0; k < g.name_count; k++) {
            const size_t n = strlen(names);
            snprintf(names + n, sizeof names - n, "%s%s", k ? ", " : "", g.names[k]);
        }
        credit_block(g.kind ? menu_text(kGroup[g.kind]) : g.group, names, g.line, scale);
    }
    // the links: the guide, the source, support, the mod's page in the library, the video
    if (r->link_docs[0] || r->link_source[0] || r->link_support[0] || r->homepage[0] || r->link_video[0]) {
        heading(menu_text(UI_CAT_PAGE_LINKS), scale);
        char t[CAT_LINK + 64];
        const struct { const char *url; UiTextId what; } kLinks[] = {
            {r->link_docs, UI_CAT_PAGE_LINK_DOCS}, {r->link_source, UI_CAT_PAGE_LINK_SOURCE}, {r->link_support, UI_CAT_PAGE_LINK_SUPPORT},
            {r->homepage, UI_CAT_LIBRARY_HOMEPAGE}, {r->link_video, UI_CAT_MEDIA_VIDEO}};
        for (const auto &l : kLinks) {
            if (!l.url[0]) continue;
            snprintf(t, sizeof t, menu_text(l.what), l.url);
            wrapped(t, kit::kDim);
        }
    }
}

// The right stick's keys count from past the menu's dead zone (menu.cpp pad_events): the value for a push of the stick.
static constexpr float stick_at(float push) { return (push - 0.2f) / 0.8f; }

// The right stick's step through the pictures: one per push, then slowly while it is held. Asked once a frame.
static int stick_step(void) {
    static int held;
    static double next;
    const auto v = [](ImGuiKey k) { return ImGui::GetKeyData(k)->AnalogValue; };
    const float x = v(ImGuiKey_GamepadRStickRight) - v(ImGuiKey_GamepadRStickLeft), y = v(ImGuiKey_GamepadRStickDown) - v(ImGuiKey_GamepadRStickUp);
    const double now = ImGui::GetTime();
    if (held && x * held < stick_at(0.35f)) held = 0;
    const int dir = fabsf(x) > stick_at(0.5f) && fabsf(x) > fabsf(y) ? (x > 0 ? 1 : -1) : 0;
    if (!dir || (dir == held && now < next)) return 0;
    next = now + (dir == held ? 0.45 : 0.7), held = dir;
    return dir;
}
// The right stick pressed; both sticks together are the performance overlay's (input_map.c input_overlay_gate).
static bool stick_pressed(void) { return ImGui::IsKeyPressed(ImGuiKey_GamepadR3, false) && !ImGui::IsKeyDown(ImGuiKey_GamepadL3); }

static void full_screen(int row, const CatRow *r, float scale, kit::CardCover (*cover_of)(const CatRow *)) {
    if (g_full_ask) ImGui::OpenPopup("##cat_full"), g_full_ask = false;
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.02f, 0.03f, 0.045f, 0.97f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    const bool open = ImGui::BeginPopup("##cat_full", ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    if (!open) return;
    const int n = 1 + r->shot_count;   // pictures only (the video's slot has none)
    if (g_shot >= n) g_shot = 0;
    if (const int step = stick_step()) g_shot = (g_shot + step + n) % n;
    if (pressed(ImGuiKey_GamepadDpadRight, ImGuiKey_RightArrow, true) || pressed(ImGuiKey_GamepadR2, ImGuiKey_C)) g_shot = (g_shot + 1) % n;
    if (pressed(ImGuiKey_GamepadDpadLeft, ImGuiKey_LeftArrow, true) || pressed(ImGuiKey_GamepadL2, ImGuiKey_Z)) g_shot = (g_shot + n - 1) % n;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float F = ImGui::GetFontSize(), foot = F * 3.2f;
    const float W = vp->Size.x - px(80, scale), H = vp->Size.y - foot - px(60, scale);
    const float pw = fminf(W, H * 16.0f / 9.0f), ph = roundf(pw * 9.0f / 16.0f);
    const ImVec2 a(roundf(vp->Pos.x + (vp->Size.x - pw) * 0.5f), vp->Pos.y + px(30, scale)), b(a.x + pw, a.y + ph);
    draw_picture(dl, r, picture(row, r, g_shot, cover_of), a, b, (int)(r->added + 7u * (unsigned)r->id[0]) + g_shot);
    char t[CAT_LINE + 64];
    if (g_shot >= 1 && r->shot_caption[g_shot - 1][0]) snprintf(t, sizeof t, menu_text(UI_CAT_P_PIC_OF_CAP), g_shot + 1, n, r->shot_caption[g_shot - 1]);
    else snprintf(t, sizeof t, menu_text(UI_CAT_P_PIC_OF), g_shot + 1, n);
    dl->AddText(ImVec2(a.x, b.y + px(12, scale)), kSub, t);
    // the hints: pictures, close
    float x = a.x;
    const float cy = vp->Pos.y + vp->Size.y - foot * 0.5f;
    const char *hint[][3] = {{g_pad ? "RS" : "Left/Right", "", menu_text(UI_CAT_MEDIA_HINT_PICTURES)}, {g_pad ? "B" : "Esc", "", menu_text(UI_CAT_P_HINT_CLOSE)}};
    for (auto &h : hint) {
        x += look::cap(dl, x, cy, h[0], scale, g_pad && !h[0][1]) + px(7, scale);
        const ImVec2 ts = ImGui::CalcTextSize(h[2]);
        dl->AddText(ImVec2(x, roundf(cy - ts.y * 0.5f)), look::kText, h[2]);
        x += ts.x + px(22, scale);
    }
    if (!ImGui::IsWindowAppearing() &&   // the press that opened it is not the one that closes it
        (pressed(ImGuiKey_GamepadFaceRight, ImGuiKey_Escape) || pressed(ImGuiKey_GamepadFaceDown, ImGuiKey_Enter) || stick_pressed() || ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
        ImGui::CloseCurrentPopup();
        g_took_back = ImGui::GetFrameCount();
    }
    ImGui::EndPopup();
}

// ---- "Show me how"

bool catpage::has_tutorial(const CatRow *r) { return (r->flags & CAT_F_TUTORIAL) && !(r->flags & CAT_F_AVAILABLE); }
void catpage::show_me(const CatRow *r) {
    if (!has_tutorial(r) || catalog_tutorial_open(g_row, r)) return;
    if (g_tab == TAB_SETTINGS) note(menu_text(UI_CAT_PAGE_TUT_UNREADABLE));   // under its button
    else catalog_page_note(menu_text(UI_CAT_PAGE_TUT_UNREADABLE));
}

// ---- keys the page takes itself (the window's are LB / RB and B; X, Y and the rest are here)

// The cursor on the tabs or on a piece of the action bar: the page's own (g_at).
static void cursor_keys(int row, const CatRow *r, const Bar &b, void (*toggle)(int)) {
    const bool left = pressed(ImGuiKey_GamepadDpadLeft, ImGuiKey_LeftArrow, true), right = pressed(ImGuiKey_GamepadDpadRight, ImGuiKey_RightArrow, true);
    const bool up = pressed(ImGuiKey_GamepadDpadUp, ImGuiKey_UpArrow), down = pressed(ImGuiKey_GamepadDpadDown, ImGuiKey_DownArrow), a = !g_a_held && pressed(ImGuiKey_GamepadFaceDown, ImGuiKey_Enter);
    int items[5], n = bar_items(r, b, items), at = 0;
    if (g_at == AT_BAR && !n) g_at = AT_TABS;   // what it was on has gone
    if (g_at == AT_TABS) {
        const int to = g_tab + (right ? 1 : 0) - (left ? 1 : 0);
        if (to != g_tab && to >= 0 && to < PAGE_TABS) tab_to(r, to);
        else if (down) {
            cursor_to(AT_BODY);
            if (g_tab == TAB_SETTINGS) g_focus_key[0] = 0, g_focus_new = g_focus_btn = true;
            else g_enter = true;
        } else if (up && n) cursor_to(AT_BAR), g_bar_at = items[0];
        else if (a && b.button && !b.button_greyed) do_button(row, r, b.button, toggle);
        return;
    }
    while (at < n && items[at] != g_bar_at) at++;
    if (at == n) at = 0;
    if (right && at + 1 < n) at++;
    if (left && at > 0) at--;
    g_bar_at = items[at];
    if (up && items[n - 1] == BAR_PAGE && g_bar_at != BAR_PAGE) cursor_to(AT_BAR), g_bar_at = BAR_PAGE;
    else if (down && g_bar_at == BAR_PAGE && n > 1) g_bar_at = items[0];
    else if (down) cursor_to(AT_TABS);
    else if (a && g_bar_at == BAR_PAGE) open_its_page(r);
    else if (a && g_bar_at == BAR_SWITCH) { if (toggle) toggle(row); }
    else if (a && g_bar_at == BAR_X) do_x(row, r, b.x);
    else if (a && g_bar_at == BAR_ACTION) do_button(row, r, b.button, toggle);
    else if (a && g_bar_at == BAR_REMOVE) ask_remove("");
}

static void page_keys(int row, const CatRow *r, void (*toggle)(int)) {
    g_link_hit = -1, g_back_hit = false;
    // Y is the page's (catalog_page_draw): asked for as its owner
    if (!ImGui::IsKeyDown(ImGuiKey_GamepadFaceLeft, g_owner_id) || g_remove_ask || popup_open()) g_hold_from = -1;
    if (popup_open()) {
        g_boxed = true;
        return;
    }
    const bool closed = g_boxed;   // a box of the page was up in the last frame
    if (g_boxed && (g_tab != TAB_SETTINGS || g_at != AT_BODY)) ImGui::SetNavCursorVisible(g_cursor_was);
    g_boxed = false, g_cursor_was = GImGui->NavCursorVisible;
    if (closed && pressed(ImGuiKey_GamepadFaceRight, ImGuiKey_Escape)) {   // Dear ImGui shut it before this frame: the press was the box's
        g_took_back = ImGui::GetFrameCount();
        return;
    }
    if (ImGui::GetIO().WantTextInput) return;
    a_hold_tick();
    if (g_remove_ask) {   // the remove question: LEFT / RIGHT choose, A takes, B is Cancel
        if (pressed(ImGuiKey_GamepadDpadLeft, ImGuiKey_LeftArrow) || pressed(ImGuiKey_GamepadDpadRight, ImGuiKey_RightArrow)) g_remove_sel ^= 1;
        if (pressed(ImGuiKey_GamepadFaceDown, ImGuiKey_Enter)) {
            if (g_remove_sel) do_remove(r);
            else g_remove_ask = false, rt_log("catalog: remove %s cancelled", r->id);
        }
        if (pressed(ImGuiKey_GamepadFaceRight, ImGuiKey_Escape)) {
            g_remove_ask = false;
            g_took_back = ImGui::GetFrameCount();
            rt_log("catalog: remove %s cancelled", r->id);
        }
        return;
    }
    // the right stick is the right pane's from anywhere: the pictures here, its scroll in right_pane
    if (const int step = stick_step()) {
        const int to = g_shot + step;
        if (to >= 0 && to < gallery_slots(r)) g_shot = to;
        g_pane_top = true;
    }
    if (stick_pressed() && !video_slot(r, g_shot)) g_full_ask = true;
    // X turns the mod on or off from anywhere on the page, installs one that is not here, or copies the address of one from another
    // site (the window says why when it can't)
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false) || (!g_a_held && ImGui::IsKeyPressed(ImGuiKey_Space, false) && !ImGui::GetIO().KeyCtrl)) {
        if (on_part()) {
            if (g_part.can) catalog_window_set_part(row, g_part.key, !g_part.on);
        } else if ((r->flags & CAT_F_AVAILABLE) && (r->flags & CAT_F_MANUAL)) {
            do_x(row, r, bar_of(r).x);
        } else if (toggle) toggle(row);
    }
    // LT / RT: the tabs
    const int tab = pressed(ImGuiKey_GamepadR2, ImGuiKey_C) ? 1 : pressed(ImGuiKey_GamepadL2, ImGuiKey_Z) ? -1 : 0;
    if (tab) {
        if (g_at == AT_BAR) g_at = AT_BODY;
        tab_to(r, (g_tab + tab + PAGE_TABS) % PAGE_TABS);
    }
    // View (M): More by, the grid with only this author's mods
    if (pressed(ImGuiKey_GamepadBack, ImGuiKey_M) && author_mods(r->author) > 1) {
        catalog_window_more_by(r->author);
        return;
    }
    // Y: held, Remove where it can go (a short press does nothing: among the cards Y is Search); else Show me how
    const Bar b = bar_of(r);
    const bool y = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, ImGuiInputFlags_None, g_owner_id);
    if (y && b.remove) g_hold_from = ImGui::GetTime();
    if (!b.remove) g_hold_from = -1;
    if ((g_hold_from >= 0 && ImGui::GetTime() - g_hold_from >= kHold) || (b.remove && ImGui::IsKeyPressed(ImGuiKey_Delete, false))) {
        ask_remove("");
        return;
    }
    if ((y && !b.remove) || (ImGui::IsKeyPressed(ImGuiKey_H, false) && !ImGui::GetIO().KeyCtrl)) show_me(r);
    if (g_tab == TAB_SETTINGS && g_at == AT_BODY) {   // there the D-pad and A are the rows'; UP on the first one goes to the tabs
        const bool up = pressed(ImGuiKey_GamepadDpadUp, ImGuiKey_UpArrow), above = above_page(), was = g_up_wait;
        g_up_wait = false;
        if (was && (GImGui->NavId == g_up_from || above)) cursor_to(AT_TABS);
        else if (up && above) (void)0;
        else if (up && g_body_nav) g_up_wait = GImGui->NavCursorVisible, g_up_from = GImGui->NavId;   // hidden (the mouse was used): it shows again first
        else if (up) ImGui::NavMoveRequestCancel(), cursor_to(AT_TABS);
        return;
    }
    if (above_page() && ImGui::GetFrameCount() - g_moved > 2) {   // the keys are its own; DOWN comes back
        if (pressed(ImGuiKey_GamepadDpadDown, ImGuiKey_DownArrow)) {
            int items[5];
            const int n = bar_items(r, b, items);
            cursor_to(n ? AT_BAR : AT_TABS), g_bar_at = !n ? BAR_NONE : items[n - 1] == BAR_PAGE ? BAR_PAGE : items[0];
        }
        return;
    }
    if (GImGui->NavCursorVisible) ImGui::SetNavCursorVisible(false);
    if (g_at != AT_BODY) return cursor_keys(row, r, b, toggle);
    const bool take = !g_a_held && pressed(ImGuiKey_GamepadFaceDown, ImGuiKey_Enter);
    if (!g_right) {
        if (take && g_stop == STOP_BACK) g_back_hit = true;
        else if (take && g_stop >= 0) {   // the works-with card under the cursor
            const int to = catalog_readme_partner(g_stop, g_tab == TAB_CHANGELOG);
            if (to >= 0) catalog_page_open(to);
        } else if (take && b.button && !b.button_greyed) do_button(row, r, b.button, toggle);   // the action bar's button
        else if (pressed(ImGuiKey_GamepadDpadRight, ImGuiKey_RightArrow)) g_right = true, g_right_item = 0;
        return;
    }
    // the right pane: LEFT / RIGHT the pictures (LEFT on the first: back), UP / DOWN its items, A takes one, B back
    if (g_right_item == 0) {
        if (pressed(ImGuiKey_GamepadDpadRight, ImGuiKey_RightArrow, true) && g_shot + 1 < gallery_slots(r)) g_shot++;
        if (pressed(ImGuiKey_GamepadDpadLeft, ImGuiKey_LeftArrow, true)) {
            if (g_shot > 0) g_shot--;
            else g_right = false;
        }
        if (take && !video_slot(r, g_shot)) g_full_ask = true;
    } else {
        if (pressed(ImGuiKey_GamepadDpadLeft, ImGuiKey_LeftArrow)) g_right = false;
        if (take) g_link_hit = g_right_item;
    }
    if (pressed(ImGuiKey_GamepadDpadDown, ImGuiKey_DownArrow, true) && g_right_item < g_right_links) g_right_item++;
    if (pressed(ImGuiKey_GamepadDpadUp, ImGuiKey_UpArrow, true) && g_right_item > 0) g_right_item--;
    if (pressed(ImGuiKey_GamepadFaceRight, ImGuiKey_Escape)) g_right = false, g_took_back = ImGui::GetFrameCount();
}

// ---- the page

// The right pane: the gallery, Compatibility, Performance. What doesn't fit scrolls (the right stick from anywhere on the page,
// the wheel) and leaves at the pane's edge bit by bit. The stick goes a row at a time, a row taller than PANE_STEP of the
// pane (the big picture) in several steps, and the pane eases there.
static void right_pane(int row, const CatRow *r, float scale, kit::CardCover (*cover_of)(const CatRow *)) {
    const float H = ImGui::GetWindowHeight(), sy = ImGui::GetScrollY();
    static int was_item = -1;
    static bool was_right;
    static int was_tab = -1;
    static char was_id[CAT_ID];
    static float pane_to = -1;   // where a step of the stick takes it, -1: it is there
    const float PANE_STEP = 0.4f;
    if ((g_right && g_right_item == 0 && (!was_right || was_item != 0)) || was_tab != g_tab || strcmp(was_id, r->id) || g_pane_top)
        ImGui::SetScrollY(0), pane_to = -1;   // back on the picture, another picture, another tab or another mod: the top, the big picture in view
    if (was_item != g_right_item || ImGui::GetIO().MouseWheel != 0) pane_to = -1;   // the cursor or the wheel moves it now
    g_pane_top = false, was_item = g_right_item, was_right = g_right, was_tab = g_tab;
    snprintf(was_id, sizeof was_id, "%s", r->id);
    // the right stick: a row down or up, repeating while held
    static double next_step;
    const float stick = ImGui::GetKeyData(ImGuiKey_GamepadRStickDown)->AnalogValue - ImGui::GetKeyData(ImGuiKey_GamepadRStickUp)->AnalogValue;
    const double now = ImGui::GetTime();
    const float side = ImGui::GetKeyData(ImGuiKey_GamepadRStickRight)->AnalogValue - ImGui::GetKeyData(ImGuiKey_GamepadRStickLeft)->AnalogValue;   // more: the pictures' (stick_step)
    if (fabsf(stick) > stick_at(0.4f) && fabsf(stick) > fabsf(side) && now >= next_step && !g_rows_prev.empty() && !popup_open()) {
        const float from = pane_to >= 0 ? pane_to : sy, most = H * PANE_STEP;
        float to = -1;
        if (stick > 0) {
            for (const RowSpan &s : g_rows_prev)
                if (s.top > from + 0.5f) { to = fminf(s.top, from + most); break; }
        } else if (from > 0) {
            to = 0;
            for (const RowSpan &s : g_rows_prev)
                if (s.top < from - 0.5f && s.top > g_rows_prev.front().top + 0.5f) to = s.top;
            to = fmaxf(to, from - most);
        }
        if (to >= 0) pane_to = fminf(to, ImGui::GetScrollMaxY());
        next_step = now + (next_step > now - 0.2 ? 0.12 : 0.3);
    } else if (fabsf(stick) <= stick_at(0.4f)) next_step = 0;
    if (pane_to >= 0) {   // ease there, a pixel a frame at least
        const float left = pane_to - sy, by = left * fminf(1.0f, ImGui::GetIO().DeltaTime * 18.0f);
        if (fabsf(left) <= 1.0f) ImGui::SetScrollY(pane_to), pane_to = -1;
        else ImGui::SetScrollY(sy + (fabsf(by) < 1.0f ? (left > 0 ? 1.0f : -1.0f) : by));
    }
    g_rows.clear();
    g_rec = true;
    gallery(row, r, scale, cover_of);
    ImGui::Dummy(ImVec2(0, px(6, scale)));
    compatibility(row, r, author_notes(scale), scale);
    performance(r, scale);
    g_rec = false;
    const float total = ImGui::GetCursorPosY();
    g_right_scrolls = total > H + 1.0f;
    g_rows_prev.swap(g_rows);
}

// Dear ImGui's cursor is on something of the page's own, shown or not (a click hides it). After the page is drawn.
static bool cursor_in_body(void) {
    const ImGuiWindow *w = GImGui->NavWindow;
    return GImGui->NavId && GImGui->NavIdIsAlive && w && ImGui::WindowRectRelToAbs((ImGuiWindow *)w, w->NavRectRel[GImGui->NavLayer]).Max.y > g_page_top + 1;
}

void catalog_page_draw(float scale, bool pad, float height, void (*toggle)(int row), kit::CardCover (*cover_of)(const CatRow *r)) {
    g_pad = pad;
    // the rows may have been built again: follow the mod by its id; gone (removed), back to the grid
    if (g_row < 0) return;
    const CatRow *r = cat_row(g_row);
    if (!r || strcmp(r->id, g_id)) {
        const int i = cat_find(g_id);
        if (i < 0) {
            catalog_page_close();
            return;
        }
        g_row = i, r = cat_row(i);
    }
    const int row = g_row;
    // here, not where it opens: the window has kept its list by now. Again when the rows change: an update may land while it is open
    if (g_opening) g_mark = r->flags & (CAT_F_NEW | CAT_F_UPDATED);
    if (g_opening || g_seen_gen != cat_generation()) cat_row_seen(row), g_seen_gen = cat_generation(), g_opening = false;
    g_owner_id = ImGui::GetID("##catalog_page_owner");
    g_page_top = ImGui::GetCursorScreenPos().y;
    ImGui::SetKeyOwner(ImGuiKey_GamepadFaceUp, g_owner_id);
    ImGui::SetKeyOwner(ImGuiKey_GamepadFaceLeft, g_owner_id, ImGuiInputFlags_LockUntilRelease);   // held, it is Dear ImGui's window list
    ImGui::SetKeyOwner(ImGuiKey_Space, g_owner_id);   // the keyboard's X (Space activates as Enter does)
    if (g_remove_ask && g_remove_part[0] && !part_setting(row, g_remove_part)) g_remove_ask = false;   // the part it asks about went
    if (!popup_open()) keep_keys();
    page_keys(row, r, toggle);
    if (g_row != row || g_row < 0) return;   // More by closed it, or a card opened another (drawn next frame)
    info_of(row, r);
    catalog_readme_load(row, r);
    g_stops.clear();
    const bool dot = catalog_readme_dot() && g_tab != TAB_CHANGELOG;
    ImGui::BeginChild("##catalog_page", ImVec2(0, height), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar);
    const float w = ImGui::GetContentRegionAvail().x, gap = px(30, scale), lw = floorf((w - gap) * 0.56f);
    ImGui::BeginChild("##left", ImVec2(lw, 0), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar);
    head(r, scale);
    action_bar(row, r, scale, toggle);
    chips(r, scale);
    page_tabs(r, dot, scale);
    if (g_body_tab != g_tab) g_scroll_to = -1;
    const bool rows = g_tab == TAB_SETTINGS;   // Dear ImGui's cursor goes through them
    ImGui::BeginChild("##tab_body", ImVec2(0, 0), ImGuiChildFlags_NavFlattened, rows ? 0 : ImGuiWindowFlags_NoNavInputs);
    if (g_body_tab != g_tab) ImGui::SetScrollY(0), g_body_tab = g_tab;
    if (g_at != AT_BODY) g_focus_new = g_focus_btn = false;   // no row takes the cursor from the tabs
    if (!rows) body_scroll(ImGui::GetWindowHeight());
    switch (g_tab) {
    case TAB_OVERVIEW:
        own_card(r, scale);
        if (!catalog_readme_overview(r, scale)) overview_card(r, scale);
        break;
    case TAB_SETTINGS: catalog_settings_body(row, r, scale); break;
    case TAB_CHANGELOG: versions_body(r, scale); break;
    default: credits_body(r, scale); break;
    }
    ImGui::EndChild();
    ImGui::EndChild();
    ImGui::SameLine(0, gap);
    ImGui::BeginChild("##right", ImVec2(0, 0), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoNavInputs);
    right_pane(row, r, scale, cover_of);
    ImGui::EndChild();
    ImGui::EndChild();
    if (g_right_item > g_right_links) g_right_item = g_right_links;
    g_body_nav = cursor_in_body();
    full_screen(row, r, scale, cover_of);
    if (catalog_tutorial_draw(scale, g_pad)) g_took_back = ImGui::GetFrameCount();
    catalog_settings_confirm(r, scale);
}

// The footer leaves out the later ones first when they don't fit, so the least needed stand last; Back always shows.
int catalog_page_hints(kit::Hint *out, int cap) {
    const CatRow *r = cat_row(g_row);
    if (!r) return 0;
    kit::Hint h[14];
    int n = 0;
    const Bar b = bar_of(r);
    const bool avail = (r->flags & CAT_F_AVAILABLE) != 0;
    const bool pictures = gallery_slots(r) > 1, large = !video_slot(r, g_shot);
    const auto x_hint = [&]() {   // what X does: the part under the cursor, the whole mod, or an available one's address or Install
        if (on_part()) {
            if (g_part.can) h[n++] = {"X", "Space", menu_text(UI_CAT_PN_HINT_PART)};
        } else if (b.x) h[n++] = {"X", "Space", x_word(b.x)};
        else if (!avail) h[n++] = {"X", "Space", menu_text((r->flags & CAT_F_PARTS) ? UI_CAT_PN_HINT_WHOLE : UI_CAT_PAGE_HINT_ON_OFF)};
        else if (b.button == BTN_INSTALL && !b.button_greyed && g_right) h[n++] = {"X", "Space", menu_text(UI_CAT_LIBRARY_HINT_INSTALL)};
    };
    const auto a_hint = [&]() {   // the action bar's button
        if (b.button && !b.button_greyed)
            h[n++] = {"A", "Enter", b.button == BTN_INSTALL ? menu_text(UI_CAT_LIBRARY_HINT_INSTALL)
                                    : b.button == BTN_RESTART ? menu_text(UI_CAT_JOB_HINT_RESTART) : button_label(b.button)};
    };
    // the right stick's, from anywhere on the page: a pad's alone, as the keyboard goes into the pane for them (RIGHT)
    const auto pane_hints = [&]() {
        if (g_pad && pictures) h[n++] = {"RS", "", menu_text(UI_CAT_MEDIA_HINT_PICTURES)};
        else if (g_pad && g_right_scrolls) h[n++] = {"RS", "", menu_text(UI_CAT_P_HINT_SCROLL)};
        else if (!g_pad && g_at == AT_BODY && g_tab != TAB_SETTINGS) h[n++] = {"", "Right", menu_text(UI_CAT_MEDIA_HINT_PICTURES)};
        if (g_pad && large) h[n++] = {"R3", "", menu_text(UI_CAT_P_HINT_FULL)};
    };
    if (g_remove_ask) {
        h[n++] = {"Left/Right", "Left/Right", menu_text(UI_CAT_P_HINT_CHOOSE)};
        h[n++] = {"A", "Enter", menu_text(g_remove_sel ? UI_MODS_REMOVE : UI_CAT_NO)};
    } else if (g_at != AT_BODY && !above_page()) {   // on the tabs, or on the action bar
        int items[5];
        const int many = bar_items(r, b, items);
        if (g_at == AT_TABS) {
            h[n++] = {"Left/Right", "Left/Right", menu_text(UI_CAT_P_HINT_TABS)};
            a_hint();
            x_hint();
        } else {
            if (many > 1) h[n++] = {"Left/Right", "Left/Right", menu_text(UI_CAT_P_HINT_CHOOSE)};
            if (g_bar_at == BAR_ACTION) a_hint();
            else if (many) h[n++] = {"A", "Enter", menu_text(g_bar_at == BAR_PAGE ? UI_CAT_JOB_OPEN_PAGE : g_bar_at == BAR_X ? b.x == X_OPEN ? UI_CAT_JOB_OPEN_PAGE : UI_CAT_GET_COPY : g_bar_at == BAR_REMOVE ? UI_MODS_REMOVE
                                                             : (r->flags & CAT_F_PARTS) ? UI_CAT_PN_HINT_WHOLE : UI_CAT_PAGE_HINT_ON_OFF)};
            h[n++] = {"LT/RT", "Z/C", menu_text(UI_CAT_P_HINT_TABS)};
        }
        pane_hints();
    } else if (g_right) {   // the right pane's own
        if (pictures && !g_right_item) h[n++] = {"Left/Right", "Left/Right", menu_text(UI_CAT_MEDIA_HINT_PICTURES)};
        else if (pictures && g_pad) h[n++] = {"RS", "", menu_text(UI_CAT_MEDIA_HINT_PICTURES)};
        if (g_right_item && g_right_opens) h[n++] = {"A", "Enter", menu_text(UI_CAT_P_HINT_OPEN)};
        else if (!g_right_item && large) h[n++] = {"A", "Enter", menu_text(UI_CAT_P_HINT_FULL)};
        h[n++] = {"LT/RT", "Z/C", menu_text(UI_CAT_P_HINT_TABS)};
        x_hint();
        if (g_pad && g_right_item && large) h[n++] = {"R3", "", menu_text(UI_CAT_P_HINT_FULL)};
        if (g_right_scrolls) h[n++] = {"RS", "Wheel", menu_text(UI_CAT_P_HINT_SCROLL)};
    } else {
        if (g_tab == TAB_SETTINGS && (!avail || in_parts(r)) && (g_has_rows || cursor_shown()))   // no settings: only while the cursor is on a button
            h[n++] = {"A", "Enter", in_parts(r) && g_row_word ? g_row_word : menu_text(g_has_rows ? UI_CAT_PAGE_HINT_CHANGE : UI_CAT_P_HINT_CHOOSE)};
        else if (g_stop == STOP_BACK) {
            static char word[CAT_LABEL + CAT_VERSION];
            if (!cat_library_busy(NULL, 0) && cat_back_label(r, word, sizeof word)) h[n++] = {"A", "Enter", word};
        } else if (g_stop >= 0) h[n++] = {"A", "Enter", menu_text(UI_CAT_P_HINT_OPEN)};
        else if (g_tab != TAB_SETTINGS) a_hint();
        x_hint();
        h[n++] = {"LT/RT", "Z/C", menu_text(UI_CAT_P_HINT_TABS)};
        if (b.remove) h[n++] = {"Y", "Del", remove_word()};
        if (has_tutorial(r) && !(b.remove && g_pad)) h[n++] = {"Y", "H", menu_text(UI_CAT_PAGE_HINT_SHOW_ME)};
        pane_hints();
        if (g_tab != TAB_SETTINGS) h[n++] = {"LS", "PgUp/PgDn", menu_text(UI_CAT_P_HINT_SCROLL)};
        if (g_tab == TAB_OVERVIEW && catalog_readme_jumps()) h[n++] = {"Up/Down", "Up/Down", menu_text(UI_CAT_P_HINT_SECTIONS)};
        static char more_by[160];
        if (author_mods(r->author) > 1) {   // as long as the author's name, and a click on the byline does it too
            snprintf(more_by, sizeof more_by, menu_text(UI_CAT_P_HINT_MORE_BY), r->author);
            h[n++] = {"View", "M", more_by};
        }
    }
    h[n++] = {"B", "Esc", menu_text(g_remove_ask ? UI_CAT_NO : UI_CAT_HINT_BACK)};   // LB / RB are in the strip over the page, with the mods they lead to
    if (n > cap) h[cap - 1] = h[n - 1], n = cap;
    for (int i = 0; i < n; i++) out[i] = h[i];
    return n;
}
