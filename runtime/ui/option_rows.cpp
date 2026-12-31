// Two-pane settings pages (option_rows.h): rows on the left, the selected or hovered row's description on the right.
//
// Adapted from SavageWindRecomp's runtime/ui/option_rows.mm (https://github.com/Revivedx/SavageWindRecomp @
// 575ad88e02f9a89a9a885d90039d48af33c982f4, MIT, Copyright (c) 2026 Revivedx and the Savage Wind Recomp contributors,
// Copyright (c) 2026 Peiikai): the row look, the two panes, the left / right stepping and the hold speed-up. The rows
// read and write cfg keys instead of a settings struct, take their text from the menu catalog (menu_text), and show
// the default, "after restart" and environment notes; the text field, radio and on-screen keyboard rows are not ported.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"   // SetKeyOwner, SetFocusID, NavCursorVisible

#include "ui/menu_look.h"
#include "ui/option_rows.h"
#include "test_hooks.h"

extern "C" {
#include "cfg.h"
#include "credits.h"
#include "platform/platform.h"
#include "ui_text.h"
// host.h pulls in cpu.h, which is C only: the one function needed from it, as declared there.
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int menu_pad_last(void);   // ui/menu.h, which needs Vulkan's headers
}

// The accent (arrows, the selection) and the gray of rows that cannot change: the menu's own, or with the Menu style
// Game the game menus' label cyan and gray (menu_look.h).
static ImU32 accent(void) { return look::on() ? look::kLabel : IM_COL32(90, 220, 245, 255); }
static ImU32 grey(void) { return look::on() ? look::kDisabled : IM_COL32(100, 112, 122, 255); }
static const ImU32 kDim = IM_COL32(140, 158, 170, 255);

static float g_scale = 1;
static bool g_focus_req, g_take_first;   // opt_focus_first: requested / this page's first row takes it
static char g_focus_key[64];             // opt_focus_key: the row that takes the cursor when it is next drawn
static ImGuiID g_key_id;                 // the row opt_focus_key found last, and in which frame
static int g_key_frame;
static bool g_held;                      // the last row's left / right has been held a while (steppers go faster)
static float g_bottom;                   // opt_reserve_bottom: kept free under the panes
static bool g_disable_next;              // opt_disable_next: the next row is greyed out with g_disable_note
static UiTextId g_disable_note;
static char g_disable_raw[512];          // opt_disable_next_raw: the caller's note ("" none: g_disable_note)
static bool g_disable_quiet;             // opt_disable_next_quiet: the note in the description only, no line under the label
static bool g_row_current;               // opt_row_current
static bool g_indent_next;               // opt_indent_next: the next row is a sub-row
static const char *g_hint_next;           // opt_hint_next: the line under the next row's label
static bool g_mark_next, g_mark_flip;    // opt_mark_next: the next row takes a mark; X / right-click asked to flip it
static const char *g_mark_note;          // opt_mark_next: shown under the next row's value (NULL none)
static unsigned g_choice_greyed;         // opt_choice_disabled_next: the next choice row's values that can't be picked
static char g_choice_why[160];           // and why, under a greyed value
static const char *const *g_credit_names_next;   // opt_choice_credit_names_next: NULL, the names the row shows
// The greyed value the player stepped onto (shown, not written) and its row's key; idx -1 none. Dropped when that row
// loses the cursor (g_row_focused: the last row() had it).
static struct { char key[64]; int idx; } g_preview = {"", -1};
static bool g_row_focused;
// The rows of this frame's page: how many, which one has the controller / keyboard cursor (-1 none) and its id, and the
// row that had it last frame (opt_end scrolls to the page's ends when the cursor arrives on its first or last row).
static int g_rows, g_cursor_row;
static ImGuiID g_cursor_id, g_cursor_last;

// The description pane: this frame's hovered and selected rows, the page's first row, and the last one shown.
// 4096 bytes: a cheat's description names every cheat it is one choice with (each weather cheat's names the other
// seven), and a cut value or label is added under it whole
// credit: who built the row, drawn dimmed under the text (credits.h; empty for a row without a credit line).
struct Desc { char text[4096]; char credit[320]; };
static Desc g_hover, g_focus, g_first, g_shown;
static const char *g_page_desc;   // opt_desc: this frame's text of an item the page draws itself, NULL none

// disabled: the note of a row opt_disable_next greyed out, else NULL.
static const char *g_own_label, *g_own_desc;   // opt_row_text: this row's own text in place of its UiTextIds

// opt_choice_list's row: its values and their names, and the value shown, so the credit line can name a value that has
// a credit of its own (Online mode's Co-op). n 0 outside such a row.
static struct { const char *const *values, *const *names; int n; const char *value; } g_choice;

static const char *value_name(const char *value, void *) {
    for (int i = 0; i < g_choice.n; i++)
        if (!strcmp(g_choice.values[i], value)) return g_choice.names[i];
    return value;
}

// The credit line of key's row at the value shown (credits.h credit_text), in the menu's language.
static void credit_line(const char *key, char *out, size_t cap) {
    const CreditWords w = {menu_text(UI_CREDIT_ADDED), menu_text(UI_CREDIT_PART), menu_text(UI_CREDIT_BASED),
                           menu_text(UI_CREDIT_AND), menu_text(UI_CREDIT_SEP)};
    credit_text(key, g_choice.n ? g_choice.value : NULL, value_name, NULL, &w, out, cap);
}

static void desc_set(Desc &d, UiTextId desc, const char *key, const CfgMeta *m, const char *disabled) {
    credit_line(key, d.credit, sizeof d.credit);
    int n = snprintf(d.text, sizeof d.text, "%s", g_own_desc ? g_own_desc : menu_text(desc));
    if (n < 0 || n >= (int)sizeof d.text) return;
    if (disabled)
        snprintf(d.text + n, sizeof d.text - n, "\n\n%s", disabled);
    else if (cfg_from_env(key))
        snprintf(d.text + n, sizeof d.text - n, "\n\n%s %s", menu_text(UI_MENU_SET_BY_ENV), key);
    else if (m && !m->live)
        snprintf(d.text + n, sizeof d.text - n, "\n\n%s", menu_text(UI_MENU_AFTER_RESTART));
}

void opt_focus_first(void) { g_focus_req = true; }

void opt_desc(UiTextId desc, bool hovered) {
    if (hovered || !g_page_desc) g_page_desc = menu_text(desc);
}

void opt_focus_key(const char *key) { snprintf(g_focus_key, sizeof g_focus_key, "%s", key); }

bool opt_focus_pending(void) { return g_focus_key[0] != 0; }

const char *opt_focus_wanted(void) { return g_focus_key; }

bool opt_take_focus_first(void) {
    bool asked = g_focus_req;
    g_focus_req = false;
    if (asked) ImGui::NavMoveRequestCancel();   // as opt_begin does for its first row
    return asked;
}

// The item just drawn took opt_focus_key's cursor (found) or did so a frame or two ago. A page drawn for the first time
// has no height yet and can't scroll, so the row is scrolled to again in the next two frames.
static void key_row_scroll(bool found) {
    const ImGuiID id = ImGui::GetItemID();
    if (found) g_key_id = id, g_key_frame = ImGui::GetFrameCount();
    else if (id == g_key_id && ImGui::GetFrameCount() - g_key_frame <= 2) ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
}

void opt_keep_cursor(void) {
    if (!ImGui::IsWindowAppearing()) return;
    ImGuiContext *g = ImGui::GetCurrentContext();
    g->NavInitRequest = false;
    g->NavInitResult.ID = 0;
}

void opt_reserve_bottom(float h) { g_bottom = h; }

void opt_disable_next(UiTextId note) {
    g_disable_next = true;
    g_disable_note = note;
    g_disable_raw[0] = 0;
}

void opt_disable_next_raw(const char *note) {
    g_disable_next = true;
    snprintf(g_disable_raw, sizeof g_disable_raw, "%s", note ? note : "");
}

void opt_disable_next_quiet(const char *note) {
    opt_disable_next_raw(note);
    g_disable_quiet = true;
}

bool opt_row_current(void) { return g_row_current; }

void opt_indent_next(void) { g_indent_next = true; }

void opt_hint_next(UiTextId hint) { g_hint_next = menu_text(hint); }

void opt_choice_credit_names_next(const char *const *names) { g_credit_names_next = names; }

void opt_choice_disabled_next(unsigned greyed, const char *why) {
    g_choice_greyed = greyed;
    snprintf(g_choice_why, sizeof g_choice_why, "%s", why ? why : "");
}

void opt_mark_next(const char *note) {
    g_mark_next = true;
    g_mark_note = note;
}

bool opt_mark_flipped(void) { return g_mark_flip; }

static void geom_page(const char *id);   // test hooks: XCX_MENU_GEOM

void opt_begin(const char *id, float scale) {
    if (TEST_HOOKS_ON()) geom_page(id);
    g_scale = scale;
    g_take_first = g_focus_req;
    g_focus_req = false;
    if (g_take_first) ImGui::NavMoveRequestCancel();   // this frame's move goes to the first row instead
    g_hover.text[0] = g_focus.text[0] = g_first.text[0] = 0;
    g_hover.credit[0] = g_focus.credit[0] = g_first.credit[0] = 0;
    g_rows = 0, g_cursor_row = -1, g_cursor_id = 0;
    ImVec2 avail = ImGui::GetContentRegionAvail();
    avail.y -= g_bottom;
    ImGui::PushID(id);
    ImGui::BeginChild("##rows", ImVec2(avail.x * 0.58f, avail.y), ImGuiChildFlags_NavFlattened);
    // whole pixels, as a row's height (row()): a fraction made the page longer with every row scrolled out at 1440 lines, so
    // a jump to the last row stopped short of the end and cut it off
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, roundf(5 * scale)));
}

void opt_end(void) {
    ImGui::PopStyleVar();
    // Moving the cursor scrolls just far enough to show the row, which leaves the text above the first row (a page's
    // note, a heading) or under the last one (the Cheats tab's build id) out of view at the ends of the list: arriving on
    // the first or last row scrolls the whole way. Only on arrival, so the mouse wheel still scrolls freely after it.
    if (g_cursor_id && g_cursor_id != g_cursor_last) {
        if (g_cursor_row == 0) ImGui::SetScrollY(0);
        else if (g_cursor_row == g_rows - 1) ImGui::SetScrollY(ImGui::GetScrollMaxY());
    }
    g_cursor_last = g_cursor_id;
    ImGui::EndChild();
    // the hovered row (mouse) wins, else the page's own item (opt_desc), else the selected row (controller), else the last
    // shown, else the first row
    if (g_hover.text[0]) g_shown = g_hover;
    else if (g_page_desc) snprintf(g_shown.text, sizeof g_shown.text, "%s", g_page_desc), g_shown.credit[0] = 0;
    else if (g_focus.text[0]) g_shown = g_focus;
    else if (!g_shown.text[0]) g_shown = g_first;
    g_page_desc = nullptr;
    ImGui::SameLine(0, 0);
    ImVec2 p = ImGui::GetCursorScreenPos(), avail = ImGui::GetContentRegionAvail();
    avail.y -= g_bottom;
    float gap = 24 * g_scale;
    ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x + gap * 0.5f, p.y), ImVec2(p.x + gap * 0.5f, p.y + avail.y),
                                        look::on() ? IM_COL32(126, 219, 229, 50) : IM_COL32(90, 220, 245, 110), 1.0f);
    ImGui::SetCursorScreenPos(ImVec2(p.x + gap, p.y));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14 * g_scale, 6 * g_scale));
    ImGui::BeginChild("##desc", ImVec2(0, avail.y), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoNav);
    ImGui::PopStyleVar();
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(g_shown.text);
    if (g_shown.credit[0]) {   // who built it, set off from the description
        ImGui::Dummy(ImVec2(0, 4 * g_scale));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(kDim));
        ImGui::TextUnformatted(g_shown.credit);
        ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
    ImGui::PopID();
}

// What a row shows besides its label.
struct RowView {
    const char *value;   // right side; "" for none
    bool is_default;     // the value is the setting's default: the "default" mark, the value not highlighted
    bool arrows;         // a stepper: < value >, the arrows click too
    const char *note;    // under the value instead of the "default" mark; NULL for none
    bool column;         // the value sits in the fixed value column (steppers and toggles), else right-aligned
    bool dim = false;    // the value is one that can't be picked (opt_choice_disabled_next): drawn greyed
};

// The value column of a stepper or toggle row of width w: the same width on every row, so the arrows of all rows line up
// and stay put while the value changes.
static float value_column(float w, float fs) { return floorf(fmaxf(w * 0.32f, fs * 6.0f)); }

// The size (at most fs, at least min_scale x fs) at which t fits in room, and its width there (*tw: still more than
// room when it doesn't fit at min_scale). Smaller in steps: the width does not scale exactly with the size (glyph
// advances are rounded per size), so one proportional guess can come out a few pixels too wide.
static float fit_size(ImFont *font, float fs, float room, const char *t, float min_scale, float *tw) {
    float size = fs;
    *tw = font->CalcTextSizeA(size, FLT_MAX, 0, t).x;
    while (*tw > room && size > fs * min_scale) {
        size = fmaxf(size * fminf(0.97f, room / *tw), fs * min_scale);
        *tw = font->CalcTextSizeA(size, FLT_MAX, 0, t).x;
    }
    return size;
}

// t in [x0, x0 + room] on the line at y (font size fs), centred (a value) or left-aligned (a label): too wide for the
// room, it is drawn smaller, down to min_scale, and below that cut short with "...". Returns true when it was cut, so the
// row can show it whole in the description pane.
static float g_shrink_size, g_shrink_width;   // test hooks: the last shrink_text's size (over fs) and drawn width

static bool shrink_text(ImDrawList *dl, float x0, float room, float y, float fs, ImU32 col, const char *t, bool centred,
                        float min_scale = 0.75f) {
    ImFont *font = ImGui::GetFont();
    float tw, size = fit_size(font, fs, room, t, min_scale, &tw);
    float ty = y + (fs - size) * 0.6f;   // a smaller size sits on about the same baseline
    if (TEST_HOOKS_ON()) g_shrink_size = size / fs, g_shrink_width = tw;   // XCX_MENU_GEOM
    if (tw <= room) {
        dl->AddText(font, size, ImVec2(centred ? x0 + (room - tw) * 0.5f : x0, ty), col, t);
        return false;
    }
    float dots = font->CalcTextSizeA(size, FLT_MAX, 0, "...").x;
    if (room < dots) return true;   // not even the dots fit (a very narrow window): nothing, the pane shows it
    // the cut: as much as fits before the dots (one measurement that stops there), back to a whole UTF-8 character and
    // without trailing spaces
    const char *end = t;
    font->CalcTextSizeA(size, room - dots, 0, t, NULL, &end);
    char buf[256];
    size_t n = (size_t)(end - t);
    if (n > sizeof buf - 4) n = sizeof buf - 4;
    while (n > 0 && ((unsigned char)t[n] & 0xC0) == 0x80) n--;
    while (n > 0 && t[n - 1] == ' ') n--;
    memcpy(buf, t, n);
    memcpy(buf + n, "...", 4);
    tw = font->CalcTextSizeA(size, FLT_MAX, 0, buf).x;
    if (TEST_HOOKS_ON()) g_shrink_width = tw;
    dl->AddText(font, size, ImVec2(centred ? x0 + (room - tw) * 0.5f : x0, ty), col, buf);
    return true;
}

// ---- test hooks (test_hooks.h): the value column as drawn (XCX_MENU_GEOM log lines, opt_row_arrow for the plan's click)
struct RowGeom {
    char key[64];
    bool arrows;
    float lx, rx, aw, cy;   // the left arrow's left edge, the right arrow's, the arrow width, their middle line
    int frame;              // ImGui frame it was drawn in
    uint32_t logged;        // hash of the last logged line; 0 none on this page yet
};
enum { GEOM_MAX = 256 };
static RowGeom g_geom[GEOM_MAX];
static int g_ngeom;
static char g_geom_page[32];
static char g_geom_line[512];   // geom_note's half of the row's line, finished by geom_label
static char g_geom_value[256];

static bool geom_on(void) {
    static int on = -1;
    if (on < 0) on = test_key_set("XCX_MENU_GEOM");   // set as every test key is (test_hooks.c)
    return on;
}

static RowGeom *geom_slot(const char *key, bool add) {
    for (int i = 0; i < g_ngeom; i++)
        if (!strcmp(g_geom[i].key, key)) return &g_geom[i];
    if (!add) return NULL;
    if (g_ngeom >= GEOM_MAX) {
        static int told;
        if (!told++) rt_log("menu: row geom: more than %d rows; the others are not logged", GEOM_MAX);
        return NULL;
    }
    RowGeom *g = &g_geom[g_ngeom++];
    memset(g, 0, sizeof *g);
    snprintf(g->key, sizeof g->key, "%s", key);
    return g;
}

// A page started (opt_begin): with the log on, every row of the new page logs its line again.
static void geom_page(const char *id) {
    if (!geom_on() || !strcmp(id, g_geom_page)) return;
    snprintf(g_geom_page, sizeof g_geom_page, "%s", id);
    for (int i = 0; i < g_ngeom; i++) g_geom[i].logged = 0;
    rt_log("menu: row geom page %s", id[0] == '#' && id[1] == '#' ? id + 2 : id);
}

static void geom_note(const char *key, bool arrows, float lx, float rx, float aw, float vl, float vr, float cy,
                      const char *value, float size, float width, bool cut, bool sel, bool desc, bool sub) {
    RowGeom *g = geom_slot(key, true);
    if (!g) return;
    g->arrows = arrows, g->lx = lx, g->rx = rx, g->aw = aw, g->cy = cy, g->frame = ImGui::GetFrameCount();
    // x only (scrolling moves y), so a line is logged when something a test checks changes
    snprintf(g_geom_line, sizeof g_geom_line, "arrows %s %.1f %.1f column %.1f %.1f size %.0f width %.1f cut %d sel %d "
             "desc %d sub %d", arrows ? "yes" : "no", lx, rx + aw, vl, vr, size * 100, width, cut, sel, desc, sub);
    snprintf(g_geom_value, sizeof g_geom_value, "%s", value);
}

// The label half: its size, width and room, cut or not, whether the description shows it whole; logs the whole line.
static void geom_label(const char *key, float size, float width, bool cut, float room, bool desc) {
    RowGeom *g = geom_slot(key, false);
    if (!g || !g_geom_line[0]) return;
    char line[768];
    snprintf(line, sizeof line, "%s label %.0f %.1f %.1f %d %d value '%s'", g_geom_line, size * 100, width, room, cut, desc,
             g_geom_value);
    g_geom_line[0] = 0;
    uint32_t h = 2166136261u;
    for (const char *s = line; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u;
    if (!h) h = 1;
    if (h == g->logged) return;
    g->logged = h;
    rt_log("menu: row geom %s: %s", key, line);
}

bool opt_row_arrow(const char *key, int dir, float *x, float *y) {
    const RowGeom *g = geom_slot(key, false);
    if (!g || !g->arrows || g->frame < ImGui::GetFrameCount() - 1) return false;
    *x = dir < 0 ? g->lx + g->aw * 0.5f : g->rx + g->aw * 0.5f;
    *y = g->cy;
    return true;
}

// One row: draws it, handles A / click and left / right while selected. Returns 2 (A / click), -1 / +1 (left / right) or
// 0; always 0 for a row the environment fixes (greyed out, still selectable so its description shows).
static int row(const char *key, UiTextId label, UiTextId desc, const RowView &v) {
    const CfgMeta *m = cfg_meta(key);
    const char *disabled = !g_disable_next ? NULL : g_disable_raw[0] ? g_disable_raw : menu_text(g_disable_note);
    g_disable_next = false;
    const char *hint = g_hint_next;
    g_hint_next = NULL;
    const bool quiet = disabled && g_disable_quiet;   // the page says why once
    g_disable_quiet = false;
    bool off = disabled || cfg_from_env(key) != 0;
    ImGui::PushID(key);
    float indent = g_indent_next ? 30 * g_scale : 0;   // a sub-row: inset, joined to the row above by a connector
    g_indent_next = false;
    if (indent) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + indent);
    ImVec2 p = ImGui::GetCursorScreenPos();
    // h whole pixels: ImGui truncates cursor positions, which rounds a fractional height the other way above the window's
    // top (negative y), so the page grew a pixel per row scrolled out and a row scrolled to the bottom was cut off
    float fs = ImGui::GetFontSize(), w = ImGui::GetContentRegionAvail().x, h = floorf(fs * 2.2f);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));   // the row's own border shows the selection
    bool clicked = ImGui::InvisibleButton("##row", ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    bool to_key = g_focus_key[0] && !strcmp(key, g_focus_key);
    if (g_take_first || to_key) {
        ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
        ImGui::SetNavCursorVisible(true);
        if (g_take_first) ImGui::SetScrollY(0);   // the page's top: text and a heading above the first row show
        else ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);   // as a cursor move would (the last row whole)
        g_take_first = false;
        if (to_key) g_focus_key[0] = 0;
    }
    key_row_scroll(to_key);
    bool hov = ImGui::IsItemHovered(), foc = ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible;
    g_row_current = hov || foc;
    int step = clicked && !off ? 2 : 0;
    bool mark = g_mark_next && !off;
    g_mark_next = false;
    g_mark_flip = mark && ((foc && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false)) ||
                           (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)));
    // X is ImGui's text input key, which activates the selected row as A does: the row owns it while it takes a mark
    if (mark && foc) ImGui::SetKeyOwner(ImGuiKey_GamepadFaceUp, ImGui::GetItemID());
    g_held = false;
    if (foc && !off) {
        // the left stick arrives as the D-pad (menu.cpp pad_events)
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft) || ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) step = -1;
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight) || ImGui::IsKeyPressed(ImGuiKey_RightArrow)) step = 1;
        static const ImGuiKey steps[] = {ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight, ImGuiKey_LeftArrow,
                                         ImGuiKey_RightArrow};
        for (ImGuiKey k : steps) {
            if (ImGui::GetKeyData(k)->DownDuration > 1.0f) g_held = true;
            // left and right belong to the row (navigation would otherwise move sideways into the description pane)
            ImGui::SetKeyOwner(k, ImGui::GetItemID());
        }
    }
    g_row_focused = foc;
    if (foc) {
        desc_set(g_focus, desc, key, m, disabled);
        g_cursor_row = g_rows, g_cursor_id = ImGui::GetItemID();
    }
    g_rows++;
    if (hov) desc_set(g_hover, desc, key, m, disabled);
    if (!g_first.text[0]) desc_set(g_first, desc, key, m, disabled);

    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *font = ImGui::GetFont();
    float r = roundf(10 * g_scale), pad = 16 * g_scale, small = fs * 0.72f;
    if (indent) {   // from under the row above (its bottom edge, the spacing above this row) to this row's left edge
        float cx = p.x - indent * 0.5f, top = p.y - ImGui::GetStyle().ItemSpacing.y, mid = p.y + h * 0.5f;
        ImU32 lc = look::on() ? IM_COL32(126, 219, 229, 90) : IM_COL32(90, 220, 245, 150);
        dl->AddLine(ImVec2(cx, top), ImVec2(cx, mid), lc, 1.5f * g_scale);
        dl->AddLine(ImVec2(cx, mid), ImVec2(p.x, mid), lc, 1.5f * g_scale);
    }
    // the game's list rows: a slate plate with cut corners; the cursor a cyan rim around a teal fill. A row the
    // environment fixes keeps its plate and shows the rim alone, dimmed, so the cursor is seen without a lit row.
    ImVec2 pe(p.x + w, p.y + h);
    if (!look::on()) {   // the menu's own look: a rounded box, outlined in the accent when selected
        float rr = 9 * g_scale;
        dl->AddRectFilled(p, pe, hov || foc ? IM_COL32(255, 255, 255, 22) : IM_COL32(0, 0, 0, 40), rr);
        dl->AddRect(p, pe, hov || foc ? (off ? IM_COL32(90, 220, 245, 120) : accent()) : IM_COL32(255, 255, 255, off ? 18 : 38),
                    rr, 0, hov || foc ? 2.0f : 1.0f);
    } else if (off && (hov || foc)) {
        look::plate(dl, p, pe, r, look::kPlate);
        look::rim(dl, p, pe, r, IM_COL32(45, 247, 251, 120), fmaxf(roundf(2 * g_scale), 1.5f));
    } else {
        look::row_plate(dl, p, pe, r, g_scale, foc, hov);
    }
    float ty = p.y + fs * 0.25f, ny = p.y + fs * 1.3f;   // the label line and the note line under it
    float right = p.x + w - pad;                         // the value's right edge
    float value_left = right;
    float note_x = 0, note_room = 0;                     // the value column, for the note under the value
    ImU32 vc = off || v.dim ? grey() : v.is_default ? IM_COL32(195, 212, 222, 255) : IM_COL32(255, 255, 255, 255);
    if (v.column && v.value[0]) {
        // < value >, or a toggle's value without the arrows, in the fixed column (value_column): the arrows are drawn
        // (the font has no arrow glyphs) at the same place on every row, and a click on one steps
        float aw = fs * 0.42f, gap = fs * 0.55f, cy = ty + fs * 0.52f, col = value_column(w + indent, fs);   // a sub-row's too
        float rx = right - aw, vr = rx - gap, vl = vr - col, lx = vl - gap - aw;
        if (v.arrows) {
            ImU32 ac = off ? grey() : !look::on() ? (hov || foc ? accent() : IM_COL32(160, 178, 190, 255)) : foc ? look::kRim : accent();
            dl->AddTriangleFilled(ImVec2(lx, cy), ImVec2(lx + aw, cy - aw * 0.75f), ImVec2(lx + aw, cy + aw * 0.75f), ac);
            dl->AddTriangleFilled(ImVec2(rx + aw, cy), ImVec2(rx, cy - aw * 0.75f), ImVec2(rx, cy + aw * 0.75f), ac);
            if (clicked && !off) {
                float mx = ImGui::GetIO().MousePos.x;
                if (mx >= lx - gap && mx <= lx + aw + gap) step = -1;
                else if (mx >= rx - gap && mx <= rx + aw + gap) step = 1;
            }
        }
        bool vcut = shrink_text(dl, vl, col, ty, fs, vc, v.value, true);
        if (vcut) {   // cut short: the description pane shows it whole
            Desc *shown[] = {hov ? &g_hover : NULL, foc ? &g_focus : NULL};
            for (Desc *d : shown) {
                if (!d) continue;
                size_t n = strlen(d->text);
                snprintf(d->text + n, sizeof d->text - n, "\n\n%s", v.value);
            }
        }
        note_x = vl, note_room = col;
        // a toggle's label may run up to its value's text: no arrows there, and On / Off is short
        value_left = v.arrows ? lx : vl + (col - fminf(col, ImGui::CalcTextSize(v.value).x)) * 0.5f;
        if (TEST_HOOKS_ON() && geom_on()) {   // XCX_MENU_GEOM (logged by geom_label once the label is drawn)
            const Desc &d = hov ? g_hover : g_focus;
            bool desc = (hov || foc) && strstr(d.text, v.value) != NULL;
            // g_shrink_*: the value's size from the shrink_text call above (nothing in between draws shrunk text)
            geom_note(key, v.arrows, lx, rx, aw, vl, vr, cy, v.value, g_shrink_size, g_shrink_width, vcut, hov || foc, desc,
                      indent > 0);
        }
    } else if (v.value[0]) {   // a button's value, right-aligned
        float vx = right - ImGui::CalcTextSize(v.value).x;
        dl->AddText(ImVec2(vx, ty), vc, v.value);
        value_left = vx;
    }
    // the label, as the value: smaller down to 75 % when it is too long for the room before the value, then cut with
    // "..."; the description pane shows a cut one whole
    const char *ltext = g_own_label ? g_own_label : menu_text(label);
    bool lcut = shrink_text(dl, p.x + pad, value_left - fs * 0.6f - (p.x + pad), ty, fs,
                            off ? grey() : look::on() ? look::kText : IM_COL32(230, 242, 250, 255), ltext, false);
    if (lcut) {
        Desc *shown[] = {hov ? &g_hover : NULL, foc ? &g_focus : NULL};
        for (Desc *d : shown) {
            if (!d) continue;
            size_t n = strlen(d->text);
            snprintf(d->text + n, sizeof d->text - n, "\n\n%s", ltext);
        }
    }
    if (TEST_HOOKS_ON() && geom_on() && v.column && v.value[0]) {   // XCX_MENU_GEOM
        const Desc &d = hov ? g_hover : g_focus;
        geom_label(key, g_shrink_size, g_shrink_width, lcut, value_left - fs * 0.6f - (p.x + pad),
                   (hov || foc) && strstr(d.text, ltext));
    }
    const char *note = quiet           ? NULL
                     : disabled        ? disabled
                     : off             ? menu_text(UI_MENU_SET_BY_ENV)
                     : m && !m->live ? menu_text(UI_MENU_AFTER_RESTART)
                                     : hint;
    // The line under the label and the value: the row's note on the left, the value's under the value. Each keeps to its
    // own room: a value's note too long for the column takes the whole line when nothing else is on it, and what still
    // does not fit is cut with "..." and whole in the description pane.
    const char *vnote = note_room <= 0 ? NULL : v.note ? v.note : v.is_default ? menu_text(UI_MENU_DEFAULT_MARK) : NULL;
    const ImU32 vnc = v.note ? IM_COL32(220, 170, 100, 255) : kDim;
    float left = p.x + pad, note_end = right;
    bool vncut = false;
    if (vnote && !note && font->CalcTextSizeA(small, FLT_MAX, 0, vnote).x > note_room) {
        vncut = shrink_text(dl, left, note_end - left, ny, small, vnc, vnote, false, 0.9f);
    } else if (vnote) {
        vncut = shrink_text(dl, note_x, note_room, ny, small, vnc, vnote, true, 0.9f);
        note_end = note_x - fs * 0.6f;
    }
    if (note) shrink_text(dl, left, note_end - left, ny, small, off ? IM_COL32(200, 150, 90, 255) : kDim, note, false, 0.9f);   // the pane has it
    if (vncut) {
        Desc *shown[] = {hov ? &g_hover : NULL, foc ? &g_focus : NULL};
        for (Desc *d : shown) {
            if (!d || strstr(d->text, vnote)) continue;   // the description says it already
            size_t n = strlen(d->text);
            snprintf(d->text + n, sizeof d->text - n, "\n\n%s", vnote);
        }
    }
    ImGui::PopID();
    return off ? 0 : step;
}

// ---- writing a setting: at once in memory (live settings follow), to xcx.ini a moment later (opt_save_tick)
static uint64_t g_save_at;   // plat_now_ns deadline of the pending write; 0 none
static bool g_save_logged;

static void apply(const char *key, const char *value) {
    if (*value) {
        cfg_set(key, value);
    } else {   // the automatic choice: the key unset, its line removed from xcx.ini
        const char *k = key;
        cfg_reset(&k, 1);
    }
    opt_save_soon();
}

void opt_save_soon(void) { g_save_at = plat_now_ns() + 400000000ull; }

int opt_save_tick(int force) {
    if (!g_save_at || (!force && plat_now_ns() < g_save_at)) return g_save_at != 0;
    g_save_at = 0;
    if (!cfg_save() && !g_save_logged) {
        g_save_logged = true;
        rt_log("menu: could not write xcx.ini; the changed settings hold for this session");
    }
    return 0;
}

// ---- rows

bool opt_toggle(const char *key, UiTextId label, UiTextId desc, bool inverted) {
    const CfgMeta *m = cfg_meta(key);
    bool set = cfg_bool(key) != 0, def = m && strcmp(m->def, "0") != 0;
    bool on = set != inverted;   // what the row shows
    RowView v = {menu_text(on ? UI_MENU_ON : UI_MENU_OFF), set == def, false, NULL, true};
    if (!row(key, label, desc, v)) return false;   // any step flips it
    apply(key, set ? "0" : "1");
    return true;
}

bool opt_row_text(const char *id, const char *label, const char *desc, bool on) {
    g_own_label = label;
    g_own_desc = desc;
    const char *note = g_mark_next ? g_mark_note : NULL;
    g_mark_note = NULL;
    RowView v = {menu_text(on ? UI_MENU_ON : UI_MENU_OFF), false, false, note, true};
    int step = row(id, UI_MENU_ON, UI_MENU_ON, v);
    g_own_label = g_own_desc = NULL;
    return step != 0;   // any step flips it
}

int opt_choice_text(const char *id, const char *label, const char *desc, const char *const *names, int n, int cur) {
    if (n <= 0) return -1;
    if (cur < 0 || cur >= n) cur = 0;
    g_own_label = label;
    g_own_desc = desc;
    const char *note = g_mark_next ? g_mark_note : NULL;
    g_mark_note = NULL;
    RowView v = {names[cur], false, true, note, true};   // no "default" mark, as the on / off rows of cheats
    int step = row(id, UI_MENU_ON, UI_MENU_ON, v);
    g_own_label = g_own_desc = NULL;
    if (!step) return -1;
    int nv = step == 2 ? (cur + 1) % n   // A / click: the next value, round to the first
           : cur + step < 0 ? 0 : cur + step >= n ? n - 1 : cur + step;   // left / right stop at the ends
    return nv == cur ? -1 : nv;
}

void opt_text_raw(const char *text) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextDisabled("%s", text);
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
}

bool opt_button(const char *id, UiTextId label, UiTextId desc, const char *value) {
    RowView v = {value ? value : "", false, false, NULL, false};
    return row(id, label, desc, v) == 2;   // A or a click; left and right do nothing
}

bool opt_button_text(const char *id, const char *label, const char *desc, const char *value) {
    g_own_label = label;
    g_own_desc = desc;
    RowView v = {value, false, false, NULL, false};
    const int step = row(id, UI_MENU_ON, UI_MENU_ON, v);
    g_own_label = g_own_desc = NULL;
    return step == 2;
}

static bool g_on_moved;
bool opt_on_moved(void) {
    const bool on = g_on_moved;
    g_on_moved = false;
    return on;
}

bool opt_moved(const char *id, const char *name, const char *where, const char *desc) {
    ImGui::PushID(id);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float fs = ImGui::GetFontSize(), w = ImGui::GetContentRegionAvail().x, h = floorf(fs * 1.6f), pad = 16 * g_scale;
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    const bool pressed = ImGui::InvisibleButton("##row", ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    const bool to_key = g_focus_key[0] && !strcmp(id, g_focus_key);
    if (to_key) {
        ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
        ImGui::SetNavCursorVisible(true);
        ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
        g_focus_key[0] = 0;
    }
    key_row_scroll(to_key);
    const bool hov = ImGui::IsItemHovered(), foc = ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible;
    g_row_current = hov || foc;
    g_own_desc = desc;
    if (foc) desc_set(g_focus, UI_MENU_ON, id, NULL, NULL), g_cursor_row = g_rows, g_cursor_id = ImGui::GetItemID();
    if (hov) desc_set(g_hover, UI_MENU_ON, id, NULL, NULL);
    g_own_desc = NULL;
    g_on_moved |= foc;
    g_rows++;

    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *font = ImGui::GetFont();
    const ImVec2 pe(p.x + w, p.y + h);
    if (hov || foc) {
        if (look::on()) look::row_plate(dl, p, pe, roundf(8 * g_scale), g_scale, foc, hov);
        else {
            dl->AddRectFilled(p, pe, IM_COL32(255, 255, 255, 22), 9 * g_scale);
            dl->AddRect(p, pe, accent(), 9 * g_scale, 0, 2.0f);
        }
    }
    const float cy = p.y + h * 0.5f, x = p.x + pad;
    float right = pe.x - pad;
    if (hov || foc) {   // the button that opens it
        const bool on_pad = menu_pad_last() != 0;
        const char *cap = on_pad ? "A" : "Enter";
        right -= look::cap_width(cap, g_scale, on_pad);
        look::cap(dl, right, cy, cap, g_scale, on_pad);
        right -= 10 * g_scale;
    }
    // smaller than a setting, on one line; both shrink together where a language needs more room
    char gap[] = "   ";
    float ns = fs * 0.92f, ws = fs * 0.80f;
    const float nw = font->CalcTextSizeA(ns, FLT_MAX, 0, name).x + font->CalcTextSizeA(ns, FLT_MAX, 0, gap).x,
                ww = font->CalcTextSizeA(ws, FLT_MAX, 0, where).x;
    const float k = fminf(1.0f, fmaxf(0.6f, (right - x) / (nw + ww)));
    ns *= k, ws *= k;
    dl->PushClipRect(p, ImVec2(right, pe.y), true);
    dl->AddText(font, ns, ImVec2(x, roundf(cy - ns * 0.5f)), hov || foc ? look::kText : look::on() ? look::kTabText : IM_COL32(195, 212, 222, 255), name);
    dl->AddText(font, ws, ImVec2(x + nw * k, roundf(cy - ws * 0.5f)), hov || foc ? accent() : kDim, where);
    dl->PopClipRect();
    ImGui::PopID();
    return pressed;
}

void opt_group(UiTextId title) { opt_group_raw(menu_text(title)); }

void opt_scale(float scale) { g_scale = scale; }

void opt_section(const char *title) {
    if (look::on()) opt_group_raw(title);
    else ImGui::SeparatorText(title);
}

void opt_group_raw(const char *title) {
    // the game's list heading: a teal pill, the name in label cyan, a thin line to the end of the row
    ImGui::Dummy(ImVec2(0, roundf(6 * g_scale)));
    if (!look::on()) {
        ImGui::TextColored(ImVec4(0.35f, 0.86f, 0.96f, 1), "%s", title);
        return;
    }
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    ImGui::Dummy(ImVec2(w, look::group_head(ImGui::GetWindowDrawList(), p, w, title, g_scale)));
}

void opt_text(UiTextId text, bool warn) {
    ImGui::PushTextWrapPos(0);
    if (warn) ImGui::TextColored(ImVec4(0.95f, 0.66f, 0.40f, 1), "%s", menu_text(text));
    else ImGui::TextUnformatted(menu_text(text));
    ImGui::PopTextWrapPos();
}

bool opt_choice_list(const char *key, UiTextId label, const char *const *values, const char *const *names, int n,
                     UiTextId desc, int cur, const char *note) {
    const CfgMeta *m = cfg_meta(key);
    const char *now = cfg_value(key);
    // The automatic choice (an empty value) while the player has not set the key, also when a device profile gives it a
    // value (cfg_get): showing the profile's value instead would make A, which steps to the automatic choice, land on
    // the same value again, and the row could never reach the rest of its values that way.
    if (cur < 0 && !cfg_is_set(key))
        for (int i = 0; i < n; i++)
            if (!values[i][0]) cur = i;
    if (cur < 0)
        for (int i = 0; i < n; i++)
            if (!strcmp(values[i], now)) cur = i;
    int def = -1;
    for (int i = 0; m && i < n; i++)
        if (!strcmp(values[i], m->def)) def = i;
    // opt_choice_disabled_next: a greyed value the player stepped onto is shown in place of the setting's, with why
    unsigned greyed = g_choice_greyed;
    g_choice_greyed = 0;
    bool mine = !strcmp(g_preview.key, key);
    if (mine && (!greyed || g_preview.idx < 0 || g_preview.idx >= n || !(greyed >> g_preview.idx & 1))) {
        g_preview.idx = -1;
        mine = false;
    }
    int shown = mine ? g_preview.idx : cur;
    bool dim = shown >= 0 && shown < 32 && (greyed >> shown & 1);
    RowView v = {shown >= 0 ? names[shown] : now, !mine && cur == def, true, mine ? g_choice_why : note, true};
    v.dim = dim;
    g_choice = {values, g_credit_names_next ? g_credit_names_next : names, n, shown >= 0 ? values[shown] : now};
    g_credit_names_next = nullptr;
    int step = row(key, label, desc, v);
    g_choice.n = 0;
    if (mine && !g_row_focused) g_preview.idx = -1;   // the cursor left the row: back to the setting's value
    if (!step || n <= 0) return false;
    int nv;
    if (shown < 0) nv = 0;
    else if (step == 2) nv = (shown + 1) % n;             // A / click: the next value, round to the first
    else nv = shown + step < 0 ? 0 : shown + step >= n ? n - 1 : shown + step;   // left / right stop at the ends
    if (nv < 32 && (greyed >> nv & 1) && nv != cur) {      // can't be picked: show it, write nothing
        snprintf(g_preview.key, sizeof g_preview.key, "%s", key);
        g_preview.idx = nv;
        return false;
    }
    g_preview.idx = -1;
    if (nv == cur) return false;
    apply(key, values[nv]);
    return true;
}

bool opt_choice(const char *key, UiTextId label, const UiTextId *names, int n, UiTextId desc, const char *note) {
    enum { MAX = 32 };
    const CfgMeta *m = cfg_meta(key);
    const char *values[MAX], *shown[MAX];
    char buf[256];
    int k = 0;
    if (m && !m->def[0]) values[k++] = "";   // the automatic choice
    snprintf(buf, sizeof buf, "%s", m && m->values ? m->values : "");
    for (char *s = buf, *e; *s && k < MAX; s = e) {
        e = strchr(s, '|');
        if (e) *e++ = 0;
        else e = s + strlen(s);
        values[k++] = s;
    }
    if (n > k) n = k;
    for (int i = 0; i < n; i++) shown[i] = menu_text(names[i]);
    return opt_choice_list(key, label, values, shown, n, desc, -1, note);
}

int opt_number_text(const char *id, const char *label, const char *desc, int lo, int hi, int cur) {
    char shown[16];
    snprintf(shown, sizeof shown, "%d", cur);
    g_own_label = label;
    g_own_desc = desc;
    const char *note = g_mark_next ? g_mark_note : NULL;
    g_mark_note = NULL;
    RowView v = {shown, false, true, note, true};
    const int step = row(id, UI_MENU_ON, UI_MENU_ON, v);
    g_own_label = g_own_desc = NULL;
    if (!step) return cur;
    if (step == 2) return cur < hi ? cur + 1 : lo;   // A / click past the top goes round; left / right stop at the ends
    const long long range = (long long)hi - lo;
    const long long by = !g_held || range <= 40 ? 1 : range / 200 > 10 ? range / 200 : 10;   // held: faster over a long range
    const long long nv = cur + step * by;
    return nv < lo ? lo : nv > hi ? hi : (int)nv;
}
bool opt_slider(const char *key, UiTextId label, float lo, float hi, UiTextId desc, float step, const char *fmt) {
    const CfgMeta *m = cfg_meta(key);
    double v = cfg_double(key), def = m ? strtod(m->def, NULL) : lo;
    char shown[48];
    snprintf(shown, sizeof shown, fmt, v);
    RowView rv = {shown, fabs(v - def) < step * 0.01, true, NULL, true};
    int s = row(key, label, desc, rv);
    if (!s) return false;
    int steps = g_held && (hi - lo) > 40 * step ? 10 : 1;   // held: ten steps at a time over a long range
    double n = round(v / step) * step + (s == 2 ? step : s * step * steps);
    if (s == 2 && n > hi + step * 0.01) n = lo;   // A / click past the top goes round; left / right stop at the ends
    n = n < lo ? lo : n > hi ? hi : n;
    if (fabs(n - v) < step * 0.01) return false;
    char out[32];
    if (step >= 1) snprintf(out, sizeof out, "%d", (int)lround(n));
    else snprintf(out, sizeof out, "%g", round(n / step) * step);
    apply(key, out);
    return true;
}

// ---- binding rows (the remapping rows of the Controls tab): a label and its cells, each its own nav item

// Text centred (left-aligned when centred is false) in [x0, x1] on a row from y to y + h, at the font size or smaller so
// a long name ("Cliquez sur le bouton droit du bâton") fits; under 65 % it is clipped instead.
static void fit_text(ImDrawList *dl, float x0, float x1, float y, float h, ImU32 col, const char *t, bool centred,
                     float size = 1.0f) {
    ImFont *font = ImGui::GetFont();
    float room = x1 - x0, tw, fs = fit_size(font, ImGui::GetFontSize() * size, room, t, 0.65f, &tw);
    float x = centred && tw < room ? x0 + (room - tw) * 0.5f : x0;
    ImVec4 clip(x0, y, x1, y + h);
    dl->AddText(font, fs, ImVec2(x, y + (h - fs) * 0.5f), col, t, NULL, 0, &clip);
}

// The label column and the cells first..last of a binding row of width w, two cells wide. The controller's single
// cell is where a row of two has its first, as near its label.
static void bind_columns(float x, float w, int first, int last, float cx[3], float *cw) {
    float lw = floorf(w * 0.4f), gap = floorf(8 * g_scale);
    *cw = floorf((w - lw - gap * 2) / 2);
    for (int c = first; c <= last; c++) cx[c] = x + lw + gap + (c - first) * (*cw + gap);
}

void opt_bind_header(const UiTextId cols[3], int first, int last) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x, cx[3], cw, fs = ImGui::GetFontSize() * 0.8f;
    bind_columns(p.x, w, first, last, cx, &cw);
    ImFont *font = ImGui::GetFont();
    for (int c = first; c <= last; c++) {
        const char *t = menu_text(cols[c]);
        float tw = font->CalcTextSizeA(fs, FLT_MAX, 0, t).x;
        ImGui::GetWindowDrawList()->AddText(font, fs, ImVec2(cx[c] + (cw - tw) * 0.5f, p.y), kDim, t);
    }
    ImGui::Dummy(ImVec2(w, floorf(fs * 1.2f)));
}

int opt_bind_row(const char *key, const char *label, const char *sub, UiTextId desc, const char *const cells[3], int first,
                 int last, const char *note) {
    const char *disabled = !g_disable_next ? NULL : g_disable_raw[0] ? g_disable_raw : menu_text(g_disable_note);
    g_disable_next = g_disable_quiet = false;
    ImGui::PushID(key);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float fs = ImGui::GetFontSize(), w = ImGui::GetContentRegionAvail().x, h = floorf(fs * (sub ? 2.4f : 1.9f)), cx[3], cw;
    bind_columns(p.x, w, first, last, cx, &cw);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    float r = look::on() ? roundf(8 * g_scale) : 8 * g_scale, pad = 6 * g_scale;
    const float lx = p.x + 16 * g_scale, lr = cx[first] - fs * 0.3f, top = floorf(h * 0.08f);
    fit_text(dl, lx, lr, sub ? p.y + top : p.y, sub ? floorf(h * 0.5f) : h, disabled ? grey() : IM_COL32(230, 242, 250, 255),
             label, false);
    if (sub) fit_text(dl, lx, lr, p.y + floorf(h * 0.52f), floorf(h * 0.4f), disabled ? grey() : kDim, sub, false, 0.78f);
    int result = -1;
    bool row_foc = false, row_hov = false;
    for (int c = first; c <= last; c++) {
        ImVec2 a(cx[c], p.y), b(cx[c] + cw, p.y + h);
        const char *t = cells[c] && cells[c][0] ? cells[c] : "-";
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(c);
        ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));   // the cell's own border shows the selection
        bool clicked = ImGui::InvisibleButton("##cell", ImVec2(cw, h), ImGuiButtonFlags_EnableNav);
        ImGui::PopStyleColor();
        char id[80];
        snprintf(id, sizeof id, "%s#%d", key, c);
        bool to_key = g_focus_key[0] && !strcmp(id, g_focus_key);
        if (g_take_first || to_key) {
            ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
            ImGui::SetNavCursorVisible(true);
            if (g_take_first) ImGui::SetScrollY(0);
            else ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
            g_take_first = false;
            if (to_key) g_focus_key[0] = 0;
        }
        key_row_scroll(to_key);
        bool hov = ImGui::IsItemHovered(), foc = ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible;
        row_foc |= foc;
        row_hov |= hov;
        if (clicked && !disabled) result = c;
        if (foc && !disabled &&
            (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false) ||
             ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false)))
            result = 10 + c;
        if (look::on() && disabled && (hov || foc)) {   // the rim alone, dimmed, as row() draws it
            look::plate(dl, a, b, r, look::kPlate);
            look::rim(dl, a, b, r, IM_COL32(45, 247, 251, 120), fmaxf(roundf(2 * g_scale), 1.5f));
        } else if (look::on()) {
            look::row_plate(dl, a, b, r, g_scale, foc, hov);
        } else {
            dl->AddRectFilled(a, b, hov || foc ? IM_COL32(255, 255, 255, 22) : IM_COL32(0, 0, 0, 40), r);
            dl->AddRect(a, b, hov || foc ? (disabled ? IM_COL32(90, 220, 245, 120) : accent())
                                         : IM_COL32(255, 255, 255, disabled ? 18 : 38), r, 0, hov || foc ? 2.0f : 1.0f);
        }
        fit_text(dl, a.x + pad, b.x - pad, a.y, h, disabled ? grey() : IM_COL32(255, 255, 255, 255), t, true);
        ImGui::PopID();
    }
    char k[64];
    snprintf(k, sizeof k, "XCX_%s", key);
    g_row_current = row_hov || row_foc;
    if (row_foc) desc_set(g_focus, desc, k, NULL, disabled);
    if (row_hov) desc_set(g_hover, desc, k, NULL, disabled);
    if (!g_first.text[0]) desc_set(g_first, desc, k, NULL, disabled);
    if (note && (row_foc || row_hov)) {   // e.g. what moved here, after the description
        Desc &d = row_hov ? g_hover : g_focus;
        size_t n = strlen(d.text);
        snprintf(d.text + n, sizeof d.text - n, "\n\n%s", note);
    }
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(w, h));
    ImGui::PopID();
    return result;
}
