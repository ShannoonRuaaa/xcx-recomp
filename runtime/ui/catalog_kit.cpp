// The mod catalog's UI kit (catalog_kit.h): window, box, chips, slanted buttons, badges, cards and their grid, in
// the F1 menu's level-2 look. Shapes only, as menu_look.cpp: every edge is straight, drawn as anti-aliased polygons;
// a card with no cover picture shows a drawn pattern (cover_pattern) in its mod's hue.
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"   // NavCursorVisible

#include "ui/catalog_kit.h"
#include "ui/catalog_mods_off.h"   // the word for a mod that is on
#include "ui/menu_look.h"

extern "C" {
#include "mod_catalog_restart.h"   // cat_row_waits_for_start
#include "ui_text.h"
int menu_pad_last(void);   // ui/menu.h, which needs Vulkan's headers
}

namespace kit {

ImU32 health_dot(const CatRow &r) {
    return r.health == CAT_HEALTH_BLOCKED ? kHealthBlocked : r.health == CAT_HEALTH_NOTE ? kHealthNote : r.unsure || r.making ? kDim : kHealthOk;
}

static float px(float v, float scale) { return roundf(v * scale); }

// ---- the window

bool window_begin(const char *id, const char *title, const char *crumb, float scale) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    // the game's own menus hide the field's HUD; over a live game the margin is plain black (at 246 of 255 the party levels and
    // the toggle pill still read through it) so no HUD shows past the window's edges
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), ds, IM_COL32(0, 0, 0, 255));
    const float mx = fmaxf(ds.x * 0.02f, px(24, scale)), my = fmaxf(ds.y * 0.03f, px(24, scale));
    ImGui::SetNextWindowPos(ImVec2(mx, my), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(ds.x - 2 * mx, ds.y - 2 * my), ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));   // the body is drawn below, with its cut corners
    bool shown = ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                               ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                                               ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    if (!shown) return false;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 a = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize(), b(a.x + sz.x, a.y + sz.y);
    look::plate(dl, a, b, px(18, scale), look::kBody);
    const float th = px(40, scale), slant = px(26, scale);
    ImVec2 ts = ImGui::CalcTextSize(title);
    const float tw = px(26, scale) + ts.x + px(46, scale);
    look::title_tab(dl, a, ImVec2(a.x + tw, a.y + th), slant, look::kTitleTab);
    dl->AddText(ImVec2(a.x + px(26, scale), roundf(a.y + (th - ts.y) * 0.5f)), look::kText, title);
    dl->AddLine(ImVec2(a.x, a.y + th - 0.5f), ImVec2(b.x, a.y + th - 0.5f), look::kRule, 1.0f);
    for (int i = 0; i < 3; i++)   // the ring marks after the title, as the game's window headers have
        dl->AddCircle(ImVec2(a.x + tw + px(14 + 13 * i, scale), a.y + th * 0.5f), 3.5f * scale, IM_COL32(126, 219, 229, 115), 12, 1.0f);
    if (crumb && *crumb) {
        ImFont *f = ImGui::GetFont();
        const float fs = ImGui::GetFontSize() * 0.8f, cw = f->CalcTextSizeA(fs, FLT_MAX, 0, crumb).x;
        dl->AddText(f, fs, ImVec2(b.x - px(22, scale) - cw, roundf(a.y + (th - fs) * 0.5f)), kDim, crumb);
    }
    ImGui::SetCursorPosY(th + px(12, scale));
    return true;
}

void window_end(void) { ImGui::End(); }

// ---- the box

bool box_begin(const char *id, float width, float scale, ImU32 border) {
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(ds.x * 0.5f, ds.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(fminf(ds.x * 0.9f, px(width, scale)), 0), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(ds.x, ds.y * 0.92f));
    const ImVec4 plate(27 / 255.0f, 29 / 255.0f, 37 / 255.0f, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, plate);   // what a modal's plate is drawn with
    ImGui::PushStyleColor(ImGuiCol_WindowBg, plate);
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, ImVec4(0, 0, 0, 0.72f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(border));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(36, scale), px(28, scale)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 1.0f);
    const bool up = ImGui::BeginPopupModal(id, NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                                         ImGuiWindowFlags_NoSavedSettings);
    if (!up) ImGui::PopStyleVar(6), ImGui::PopStyleColor(4);
    // its first answer is the cursor's from the start: with the cursor hidden (the mouse hides it) the first A would only
    // show it. The A that opened the box can't answer it, held or not: a press counts in the frame it begins
    else if (ImGui::IsWindowAppearing()) ImGui::SetNavCursorVisible(true);
    return up;
}

// A button of the bar at the right end of a..b: the cursor's plate when it is on it, its A cap (Enter) then. Returns
// whether it was pressed. disabled: drawn dim, never pressed.
bool bar_button(const char *id, const char *label, ImVec2 a, ImVec2 b, float scale, bool disabled, bool main) {
    ImGui::SetCursorScreenPos(a);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    ImGui::BeginDisabled(disabled);
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(b.x - a.x, b.y - a.y), ImGuiButtonFlags_EnableNav);
    ImGui::EndDisabled();
    ImGui::PopStyleColor();
    const bool foc = !disabled && ImGui::IsItemFocused() && GImGui->NavCursorVisible, hov = !disabled && ImGui::IsItemHovered();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    look::row_plate(dl, a, b, px(8, scale), scale, foc || (main && !disabled), hov);
    if (foc || (main && !disabled)) look::rim(dl, a, b, px(8, scale), look::kRim, 2.0f * scale);
    const bool pad = pad_last();
    const char *cap = pad ? "A" : "Enter";
    const float cw = foc ? look::cap_width(cap, scale, pad) + px(8, scale) : 0;
    const ImVec2 ts = ImGui::CalcTextSize(label);
    const float x = roundf((a.x + b.x - ts.x - cw) * 0.5f), cy = (a.y + b.y) * 0.5f;
    if (foc) look::cap(dl, x, cy, cap, scale, pad);
    dl->AddText(ImVec2(x + cw, roundf(cy - ts.y * 0.5f)), disabled ? kDim : look::kText, label);
    return pressed && !disabled;
}

// The width a bar button needs for label (with its cap shown).
float bar_button_width(const char *label, float scale) {
    return ImGui::CalcTextSize(label).x + look::cap_width(pad_last() ? "A" : "Enter", scale, pad_last()) + px(44, scale);
}

void box_end(void) {
    ImGui::EndPopup();
    ImGui::PopStyleVar(6);
    ImGui::PopStyleColor(4);
}

bool subtabs(const char *const *names, int n, int *sel, float scale, bool pad) {
    if (n <= 0) return false;
    const int was = *sel;
    const bool typing = ImGui::GetIO().WantTextInput;
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) || (!typing && ImGui::IsKeyPressed(ImGuiKey_E, false))) *sel = (*sel + 1) % n;
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) || (!typing && ImGui::IsKeyPressed(ImGuiKey_Q, false))) *sel = (*sel + n - 1) % n;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float bw = ImGui::GetContentRegionAvail().x, bh = px(42, scale), cy = p.y + bh * 0.5f;
    dl->AddRectFilled(p, ImVec2(p.x + bw, p.y + bh), look::kBand);
    const char *l = pad ? "LB" : "Q", *r = pad ? "RB" : "E";
    const float lw = look::cap_width(l, scale, false), rw = look::cap_width(r, scale, false), edge = px(14, scale);
    look::cap(dl, p.x + edge, cy, l, scale, false);
    look::cap(dl, p.x + bw - edge - rw, cy, r, scale, false);
    const float x0 = p.x + edge * 2 + lw, x1 = p.x + bw - edge * 2 - rw, step = (x1 - x0) / n, s = px(14, scale);
    for (int i = 0; i < n; i++) {
        const ImVec2 ta(roundf(x0 + step * i + px(4, scale)), p.y + px(5, scale)), tb(roundf(x0 + step * (i + 1) - px(4, scale)), p.y + bh - px(5, scale));
        ImGui::SetCursorScreenPos(ta);
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##subtab", ImVec2(tb.x - ta.x, tb.y - ta.y))) *sel = i;
        const bool hov = ImGui::IsItemHovered();
        ImGui::PopID();
        if (i == *sel) {
            look::slant(dl, ta, tb, s, look::kTabOn);
            dl->AddRectFilled(ImVec2(ta.x, tb.y - px(3, scale)), ImVec2(tb.x - s, tb.y), look::kRim);
        } else if (hov) {
            look::slant(dl, ta, tb, s, look::kPlateHover);
        }
        const ImVec2 ts = ImGui::CalcTextSize(names[i]);
        dl->AddText(ImVec2(roundf((ta.x + tb.x - ts.x) * 0.5f), roundf(cy - ts.y * 0.5f)), i == *sel ? look::kText : look::kTabText, names[i]);
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + bh + px(10, scale)));
    ImGui::Dummy(ImVec2(0, 0));
    return *sel != was;
}

bool choice(const char *label, float scale, bool first, float width, bool caution) {
    const float w = px(width, scale), h = px(46, scale);
    ImGui::SetCursorPosX(roundf((ImGui::GetWindowWidth() - w) * 0.5f));
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    if (first) ImGui::SetItemDefaultFocus();
    const bool pressed = ImGui::InvisibleButton(label, ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    if (first && ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere(-1);
    const bool foc = ImGui::IsItemFocused() && GImGui->NavCursorVisible, hov = ImGui::IsItemHovered();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (foc) {
        dl->AddRectFilled(a, b, IM_COL32(18, 77, 84, 255));
        const float k = px(10, scale), t = fmaxf(2.0f, 2 * scale);
        const ImU32 c = look::kRim;
        dl->AddRectFilled(a, ImVec2(a.x + k, a.y + t), c), dl->AddRectFilled(a, ImVec2(a.x + t, a.y + k), c);
        dl->AddRectFilled(ImVec2(b.x - k, a.y), ImVec2(b.x, a.y + t), c), dl->AddRectFilled(ImVec2(b.x - t, a.y), ImVec2(b.x, a.y + k), c);
        dl->AddRectFilled(ImVec2(a.x, b.y - t), ImVec2(a.x + k, b.y), c), dl->AddRectFilled(ImVec2(a.x, b.y - k), ImVec2(a.x + t, b.y), c);
        dl->AddRectFilled(ImVec2(b.x - k, b.y - t), b, c), dl->AddRectFilled(ImVec2(b.x - t, b.y - k), b, c);
    } else if (hov) {
        dl->AddRectFilled(a, b, look::kPlateHover);
    }
    const char *end = ImGui::FindRenderedTextEnd(label);
    const ImVec2 ts = ImGui::CalcTextSize(label, end);
    dl->AddText(ImVec2(roundf(a.x + (w - ts.x) * 0.5f), roundf(a.y + (h - ts.y) * 0.5f)), caution ? kCaution : look::kText, label, end);
    return pressed;
}

void centered(const char *text, ImU32 col) {
    const float w = ImGui::GetContentRegionAvail().x, left = ImGui::GetCursorPosX();
    ImFont *f = ImGui::GetFont();
    const char *end = text + strlen(text);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(col));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0));   // the lines of one text
    do {   // each line by itself: a wrapped text stays in the middle too
        const char *nl = (const char *)memchr(text, '\n', (size_t)(end - text)), *stop = nl ? nl : end;
        const char *e = f->CalcWordWrapPositionA(ImGui::GetFontSize() / f->FontSize, text, stop, w);
        if (e == text && e < stop) e++;
        const float tw = ImGui::CalcTextSize(text, e).x;
        ImGui::SetCursorPosX(left + (tw < w ? roundf((w - tw) * 0.5f) : 0));
        const char *next = e;
        while (next < stop && *next == ' ') next++;
        if (next == stop && nl) next = nl + 1;
        if (next >= end) ImGui::PopStyleVar();
        ImGui::TextUnformatted(text, e);
        text = next;
    } while (text < end);
    ImGui::PopStyleColor();
}

void rule(float scale) {
    ImGui::Spacing();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 c = ImGui::GetCursorScreenPos();
    dl->AddLine(ImVec2(c.x, c.y), ImVec2(c.x + ImGui::GetContentRegionAvail().x, c.y), look::kRule, 1.0f);
    ImGui::Dummy(ImVec2(0, px(10, scale)));
}

bool cancelled(void) {
    return ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
}

// ---- pieces

// The focus state of the item just submitted: the nav cursor shows on it (pad or keys), not a mouse click's focus.
static bool nav_focused(void) { return ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible; }

bool chip(const char *label, int count, bool on, float scale) {
    char num[16] = "";
    if (count >= 0) snprintf(num, sizeof num, "%d", count);
    const ImVec2 ls = ImGui::CalcTextSize(label, ImGui::FindRenderedTextEnd(label)), ns = ImGui::CalcTextSize(num);
    const float s = px(6, scale), padx = px(12, scale), gap = count >= 0 ? px(7, scale) : 0;
    const ImVec2 size(padx * 2 + s + ls.x + gap + ns.x, ImGui::GetFrameHeight());
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + size.x, a.y + size.y);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));   // the chip itself shows the cursor
    const bool pressed = ImGui::InvisibleButton(label, size, ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    const bool hov = ImGui::IsItemHovered(), foc = nav_focused();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    look::slant(dl, a, b, s, foc ? look::kCursor : on ? kChipOn : hov ? look::kPlateHover : look::kPlate);
    if (foc) look::slant_rim(dl, a, b, s, look::kRim, 2.0f * scale);
    else if (on) look::slant_rim(dl, a, b, s, look::kRim, 1.0f);
    const float ty = roundf(a.y + (size.y - ls.y) * 0.5f);
    dl->AddText(ImVec2(a.x + padx + s * 0.5f, ty), on || foc ? look::kText : look::kTabText, label, ImGui::FindRenderedTextEnd(label));
    if (count >= 0) dl->AddText(ImVec2(a.x + padx + s * 0.5f + ls.x + gap, ty), look::kLabel, num);
    return pressed;
}

bool slant_button(const char *label, ImVec2 size, float scale, bool caution) {
    const char *end = ImGui::FindRenderedTextEnd(label);
    const ImVec2 ts = ImGui::CalcTextSize(label, end);
    const float s = px(10, scale);
    if (size.x <= 0) size.x = ts.x + px(36, scale) + s;
    if (size.y <= 0) size.y = ImGui::GetFrameHeight();
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + size.x, a.y + size.y);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    const bool pressed = ImGui::InvisibleButton(label, size, ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    // inside BeginDisabled: the plate and the text greyed (the colors here are drawn, so ImGui's own dimming misses them)
    const bool off = (GImGui->LastItemData.ItemFlags & ImGuiItemFlags_Disabled) != 0;
    const bool hov = !off && (ImGui::IsItemHovered() || ImGui::IsItemActive()), foc = nav_focused();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    look::slant(dl, a, b, s, foc ? look::kCursor : hov ? look::kPlateHover : off ? IM_COL32(46, 56, 72, 80) : look::kPlate);
    if (foc) look::slant_rim(dl, a, b, s, off ? IM_COL32(45, 247, 251, 120) : look::kRim, 2.0f * scale);
    dl->AddText(ImVec2(roundf(a.x + (size.x - ts.x) * 0.5f), roundf(a.y + (size.y - ts.y) * 0.5f)),
                off ? look::kDisabled : caution ? kCaution : look::kText, label, end);
    return pressed && !off;   // Dear ImGui lets the pad press a disabled button its cursor is on
}

// ---- the pick list

static int g_pick_frame = -10;        // the last frame a pick list was open
static ImGuiID g_pick_refocus;        // the button whose list just closed: the cursor goes back on it
static int g_pick_refocus_frames;

bool pick_list_open(void) { return g_pick_frame >= ImGui::GetFrameCount() - 1; }

bool pick_list(const char *id, const char *shown, const PickItem *items, int n, int *sel, float scale) {
    char label[224];
    snprintf(label, sizeof label, "%s###pick_btn_%s", shown, id);
    const bool pressed = slant_button(label, ImVec2(0, 0), scale);
    const ImGuiID bid = ImGui::GetItemID();
    const ImVec2 ba = ImGui::GetItemRectMin(), bb = ImGui::GetItemRectMax();
    if (g_pick_refocus == bid && g_pick_refocus_frames > 0) {   // tried for a few frames: the popup's own focus restore runs too
        ImGui::SetFocusID(bid, ImGui::GetCurrentWindow());
        ImGui::SetNavCursorVisible(true);
        if (--g_pick_refocus_frames == 0) g_pick_refocus = 0;
    }
    char pid[96];
    snprintf(pid, sizeof pid, "##pick_%s", id);
    if (pressed) ImGui::OpenPopup(pid);
    // the list: as wide as the button or its longest choice, ten rows at most (it scrolls past them)
    const float rh = ImGui::GetFrameHeight(), gap = px(2, scale), padv = px(6, scale), padx = px(6, scale);
    float w = bb.x - ba.x;
    for (int i = 0; i < n; i++) {
        char num[16] = "";
        if (items[i].count >= 0) snprintf(num, sizeof num, "%d", items[i].count);
        w = fmaxf(w, ImGui::CalcTextSize(items[i].label).x + ImGui::CalcTextSize(num).x + px(64, scale) + padx * 2);
    }
    const int shown_rows = n < 10 ? n : 10;
    const float h = shown_rows * rh + (shown_rows - 1) * gap + padv * 2;
    ImGui::SetNextWindowPos(ImVec2(ba.x, bb.y + px(4, scale)), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(27 / 255.0f, 29 / 255.0f, 37 / 255.0f, 1.0f));   // the box's body
    ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(kBoxRim));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padx, padv));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, gap));
    bool picked = false;
    ImGuiStorage *st = ImGui::GetStateStorage();
    const bool was_open = st->GetBool(bid, false);
    if (ImGui::BeginPopup(pid, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoTitleBar)) {
        g_pick_frame = ImGui::GetFrameCount();
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const bool appearing = ImGui::IsWindowAppearing();
        const float iw = ImGui::GetContentRegionAvail().x;
        for (int i = 0; i < n; i++) {
            ImGui::PushID(i);
            if (appearing && i == *sel) ImGui::SetKeyboardFocusHere();
            const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + iw, a.y + rh);
            ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
            const bool hit = ImGui::InvisibleButton("##choice", ImVec2(iw, rh), ImGuiButtonFlags_EnableNav);
            ImGui::PopStyleColor();
            if (appearing && i == *sel) ImGui::SetScrollHereY(0.5f);
            const bool foc = nav_focused(), hov = ImGui::IsItemHovered();
            look::row_plate(dl, a, b, px(8, scale), scale, foc, hov);
            const float cy = (a.y + b.y) * 0.5f;
            const ImVec2 ts = ImGui::CalcTextSize(items[i].label);
            const bool empty = items[i].count == 0;   // a choice that holds nothing: greyed, still there (and pickable)
            dl->AddText(ImVec2(a.x + px(14, scale), roundf(cy - ts.y * 0.5f)),
                        empty ? look::kDisabled : i == *sel ? look::kLabel : look::kText, items[i].label);
            if (items[i].count >= 0) {
                char num[16];
                snprintf(num, sizeof num, "%d", items[i].count);
                const float nw = ImGui::CalcTextSize(num).x;
                dl->AddText(ImVec2(b.x - px(14, scale) - nw, roundf(cy - ts.y * 0.5f)), empty ? look::kDisabled : look::kLabel, num);
            }
            ImGui::PopID();
            if (hit) {
                picked = i != *sel;
                *sel = i;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    const bool open_now = ImGui::IsPopupOpen(pid);
    if (was_open && !open_now) {   // closed: by a pick, B, Esc or a click elsewhere
        g_pick_refocus = bid, g_pick_refocus_frames = 3;
        g_pick_frame = ImGui::GetFrameCount();
    }
    st->SetBool(bid, open_now);
    return picked;
}

static unsigned next_char(const char *s, const char *end, const char **next) {
    unsigned c = 0;
    const int n = ImTextCharFromUtf8(&c, s, end);
    *next = s + (n > 0 ? n : 1);
    return c;
}

// A check mark in the square of side s at p.
static void check_mark(ImDrawList *dl, ImVec2 p, float s, ImU32 col, float th) {
    dl->PathLineTo(ImVec2(p.x + s * 0.12f, p.y + s * 0.52f));
    dl->PathLineTo(ImVec2(p.x + s * 0.40f, p.y + s * 0.80f));
    dl->PathLineTo(ImVec2(p.x + s * 0.88f, p.y + s * 0.22f));
    dl->PathStroke(col, 0, th);
}

float badge_width(const char *text, float scale, bool on) {
    const float fs = ImGui::GetFontSize() * 0.72f;
    return ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, text).x + px(6, scale) * 2 + (on ? fs + px(3, scale) : 0);
}

float badge(ImDrawList *dl, ImVec2 p, const char *text, float scale, ImU32 col, bool on) {
    const float fs = ImGui::GetFontSize() * 0.72f, w = badge_width(text, scale, on);
    float x = p.x + px(6, scale);
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + fs + px(6, scale)), kBadge);
    if (on) check_mark(dl, ImVec2(x, p.y + px(3, scale)), fs, look::kLabel, fmaxf(1.5f, 2.0f * scale)), x += fs + px(3, scale);
    dl->AddText(ImGui::GetFont(), fs, ImVec2(x, p.y + px(3, scale)), col ? col : kDim, text);
    return w;
}

bool link_row(const char *id, const char *text, ImU32 col, float scale) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const bool pad = pad_last();
    const char *cap = pad ? "A" : "Enter";
    const float w = ImGui::GetContentRegionAvail().x, rh = ImGui::GetFrameHeight(), capw = look::cap_width(cap, scale, pad);
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + rh);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    const bool open = ImGui::InvisibleButton(id, ImVec2(w, rh), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    const bool foc = ImGui::IsItemFocused() && GImGui->NavCursorVisible;
    look::row_plate(dl, a, b, px(8, scale), scale, foc, ImGui::IsItemHovered());
    const float cy = (a.y + b.y) * 0.5f;
    dl->AddCircleFilled(ImVec2(a.x + px(16, scale), cy), px(5, scale), col, 16);
    dl->PushClipRect(a, ImVec2(b.x - capw - px(28, scale), b.y), true);
    dl->AddText(ImVec2(a.x + px(30, scale), roundf(cy - ImGui::GetFontSize() * 0.5f)), col, text);
    dl->PopClipRect();
    look::cap(dl, b.x - capw - px(12, scale), cy, cap, scale, pad);
    return open;
}

float on_mark_height(float scale) { return roundf(ImGui::GetFontSize()) + px(4, scale); }

float on_mark(ImDrawList *dl, ImVec2 p, float scale) {
    const UiTextId word = catalog_mods_off_on();
    const bool runs = word == UI_MENU_ON;
    ImFont *f = ImGui::GetFont();
    const float h = on_mark_height(scale), fs = ImGui::GetFontSize() * 0.72f;
    const float tw = runs ? 0 : f->CalcTextSizeA(fs, FLT_MAX, 0, menu_text(word)).x + px(8, scale);
    const ImVec2 a(roundf(p.x - h - tw), p.y), b(a.x + h + tw, p.y + h);
    dl->AddRectFilled(ImVec2(a.x - px(2, scale), a.y - px(2, scale)), ImVec2(b.x + px(2, scale), b.y + px(2, scale)), IM_COL32(8, 12, 18, 210));   // on a bright cover too
    dl->AddRectFilled(a, b, runs ? kOnFill : IM_COL32(8, 12, 18, 255));
    dl->AddRect(a, b, look::kLabel, 0, 0, 1.0f);
    const float in = roundf(h * 0.16f);
    check_mark(dl, ImVec2(a.x + in, a.y + in), h - in * 2, runs ? look::kText : look::kLabel, fmaxf(2.0f, 3.2f * scale));
    if (!runs) dl->AddText(f, fs, ImVec2(a.x + h, roundf(a.y + (h - fs) * 0.5f)), look::kLabel, menu_text(word));
    return b.x - a.x;
}

// HSL (degrees, 0-1, 0-1) to a color.
static ImU32 hsl(float h, float s, float l, int alpha) {
    const float c = (1 - fabsf(2 * l - 1)) * s, hp = fmodf(h, 360.0f) / 60.0f, x = c * (1 - fabsf(fmodf(hp, 2.0f) - 1));
    float r = 0, g = 0, b = 0;
    if (hp < 1) r = c, g = x;
    else if (hp < 2) r = x, g = c;
    else if (hp < 3) g = c, b = x;
    else if (hp < 4) g = x, b = c;
    else if (hp < 5) r = x, b = c;
    else r = c, b = x;
    const float m = l - c / 2;
    return IM_COL32((int)((r + m) * 255), (int)((g + m) * 255), (int)((b + m) * 255), alpha);
}

// Noise: a repeatable number in [0, 1) for (a, b, seed).
static float noise(int a, int b, int seed) {
    const double x = sin((a + 1.0) * (b + 7.0) * (seed + 3.0) * 12.9898) * 43758.5453;
    return (float)(x - floor(x));
}

void cover_pattern(ImDrawList *dl, ImVec2 a, ImVec2 b, int hue, int motif, int seed) {
    const float W = b.x - a.x, H = b.y - a.y, u = W / 400.0f;   // drawn in 400 x 220
    auto P = [&](float x, float y) { return ImVec2(a.x + x * u, a.y + y * (H / 220.0f)); };
    const ImU32 c = hsl((float)hue, 0.7f, 0.62f, 255), c2 = hsl((float)hue, 0.7f, 0.70f, 64);
    dl->PushClipRect(a, b, true);
    dl->AddRectFilledMultiColor(a, b, hsl((float)hue, 0.35f, 0.16f, 255), hsl((float)hue + 30, 0.35f, 0.10f, 255),
                                hsl((float)hue + 30, 0.40f, 0.07f, 255), hsl((float)hue, 0.30f, 0.12f, 255));
    const float lw = fmaxf(1.0f, 1.5f * u);
    switch (motif) {
    case CAT_MOTIF_GRID:
        for (int i = 1; i < 10; i++) dl->AddLine(P(i * 40.0f, 0), P(i * 40.0f, 220), c2, lw);
        for (int i = 1; i < 6; i++) dl->AddLine(P(0, i * 40.0f), P(400, i * 40.0f), c2, lw);
        for (int i = 0; i < 6; i++) dl->AddRectFilled(P(40.0f * (int)(noise(i, 1, seed) * 9) + 6, 40.0f * (int)(noise(i, 2, seed) * 5) + 6),
                                                      P(40.0f * (int)(noise(i, 1, seed) * 9) + 34, 40.0f * (int)(noise(i, 2, seed) * 5) + 34), c);
        break;
    case CAT_MOTIF_MEDAL:
        for (int i = 0; i < 4; i++) dl->AddCircle(P(200, 110), (70 - i * 14) * u, i ? c2 : c, 48, 2 * lw);
        for (int i = 0; i < 5; i++) {
            const float t = i * 1.2566f - 1.5708f;
            dl->AddLine(P(200, 110), P(200 + cosf(t) * 50, 110 + sinf(t) * 50), c, 2 * lw);
        }
        break;
    case CAT_MOTIF_CHAIN:
        for (int i = 0; i < 7; i++) dl->AddCircle(P(40.0f + i * 54, 110 + (i % 2 ? 12.0f : -12.0f)), 30 * u, i % 3 ? c2 : c, 32, 4 * lw);
        break;
    case CAT_MOTIF_RINGS:
        for (int i = 0; i < 9; i++) dl->AddCircle(P(noise(i, 3, seed) * 400, noise(i, 4, seed) * 220), (10 + noise(i, 5, seed) * 50) * u, i % 3 ? c2 : c, 40, 2 * lw);
        break;
    case CAT_MOTIF_NET:
        for (int i = 0; i < 14; i++) {
            const ImVec2 p = P(noise(i, 1, seed) * 400, noise(i, 2, seed) * 220), q = P(noise(i + 1, 1, seed) * 400, noise(i + 1, 2, seed) * 220);
            dl->AddLine(p, q, c2, lw);
            dl->AddCircleFilled(p, 4 * u, c);
        }
        break;
    case CAT_MOTIF_BARS:
        for (int i = 0; i < 16; i++) {
            const float h = 30 + noise(i, 6, seed) * 150;
            dl->AddRectFilled(P(10.0f + i * 24.5f, 220 - h), P(26.0f + i * 24.5f, 220), i % 4 ? c2 : c);
        }
        break;
    case CAT_MOTIF_GRASS:
        for (int i = 0; i < 90; i++) {
            const float x = noise(i, 5, seed) * 400, h = 20 + noise(i, 6, seed) * 60, bend = noise(i, 7, seed) * 16 - 8;
            dl->AddBezierQuadratic(P(x, 220), P(x + 4, 220 - h / 2), P(x + bend, 220 - h), i % 5 ? c2 : c, 2 * lw);
        }
        break;
    case CAT_MOTIF_PEAKS:
        for (int i = 0; i < 5; i++) {
            const float x = i * 90.0f - 20, top = 60 + noise(i, 8, seed) * 60;
            dl->AddTriangleFilled(P(x, 220), P(x + 70, top), P(x + 150, 220), i % 2 ? c2 : hsl((float)hue, 0.5f, 0.35f, 255));
            dl->AddTriangleFilled(P(x + 56, top + 22), P(x + 70, top), P(x + 84, top + 22), c);
        }
        break;
    case CAT_MOTIF_EYE:
        dl->AddEllipse(P(200, 110), ImVec2(110 * u, 52 * u), c, 0, 48, 3 * lw);
        dl->AddCircleFilled(P(200, 110), 34 * u, c2);
        dl->AddCircleFilled(P(200, 110), 14 * u, c);
        break;
    case CAT_MOTIF_RAIN:
    default:
        for (int i = 0; i < 70; i++) {
            const float x = noise(i, 8, seed) * 400, y = noise(i, 9, seed) * 220;
            dl->AddLine(P(x, y), P(x - 8, y + 22), i % 6 ? c2 : c, lw);
        }
        break;
    }
    dl->PopClipRect();
}

// The card's shape: a rectangle with its bottom-right corner cut (as the game's party cards).
static void card_path(ImDrawList *dl, ImVec2 a, ImVec2 b, float c) {
    dl->PathLineTo(a);
    dl->PathLineTo(ImVec2(b.x, a.y));
    dl->PathLineTo(ImVec2(b.x, b.y - c));
    dl->PathLineTo(ImVec2(b.x - c, b.y));
    dl->PathLineTo(ImVec2(a.x, b.y));
}

float card_height(float w, float scale) {
    const float F = ImGui::GetFontSize();
    // cover, name, two lines of pitch, the badge line
    return roundf(w * 9.0f / 16.0f) + px(10, scale) + F + px(4, scale) + F * 0.82f * 2 + px(2, scale) + px(10, scale) + F * 0.72f + px(6, scale) + px(12, scale);
}

void names_line(const int *rows, const int *parts, int n, ImU32 col) {
    char line[640] = "", more[64];
    size_t k = 0;
    for (int i = 0; i < n; i++) {
        char name[CAT_NAME * 2];
        cat_plan_name(rows[i], parts ? parts[i] : 0, name, sizeof name);
        if (k + strlen(name) + 2 >= sizeof line - sizeof more) {   // whole names only, and how many there are besides
            snprintf(more, sizeof more, menu_text(UI_CAT_AND_MORE), n - i);
            snprintf(line + k, sizeof line - k, " %s", more);
            break;
        }
        if (name[0]) k += (size_t)snprintf(line + k, sizeof line - k, "%s%s", k ? ", " : "", name);
    }
    centered(line, col ? col : look::kText);
}

double read_secs(const char *text, double least) {
    int letters = 0;
    for (const char *c = text; *c; c++) letters += (*c & 0xc0) != 0x80;
    return fmax(least, letters / 15.0);
}

const char *megabytes(uint64_t bytes, char out[24]) {
    const double v = (double)bytes / 1048576.0;
    if (v >= 9.95) snprintf(out, 24, "%.0f", v);
    else snprintf(out, 24, "%.1f", v < 0.1 && bytes ? 0.1 : v);
    const size_t n = strlen(out);
    if (n > 2 && !strcmp(out + n - 2, ".0")) out[n - 2] = 0;
    return out;
}

void fit_text(ImDrawList *dl, ImFont *f, float fs, ImVec2 p, ImU32 col, const char *text, float w) {
    if (f->CalcTextSizeA(fs, FLT_MAX, 0, text).x <= w) {
        dl->AddText(f, fs, p, col, text);
        return;
    }
    const float dots = f->CalcTextSizeA(fs, FLT_MAX, 0, "...").x;
    const char *end = text;
    while (*end) {
        const char *next = end + 1;
        while ((*next & 0xC0) == 0x80) next++;   // whole UTF-8 characters
        if (f->CalcTextSizeA(fs, FLT_MAX, 0, text, next).x + dots > w) break;
        end = next;
    }
    dl->AddText(f, fs, p, col, text, end);
    dl->AddText(f, fs, ImVec2(p.x + f->CalcTextSizeA(fs, FLT_MAX, 0, text, end).x, p.y), col, "...");
}

int neighbors(const char *before, const char *here, const char *after, const char *place, float scale, bool pad) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *f = ImGui::GetFont();
    const float F = ImGui::GetFontSize();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float bw = ImGui::GetContentRegionAvail().x, bh = px(42, scale), cy = p.y + bh * 0.5f;
    dl->AddRectFilled(p, ImVec2(p.x + bw, p.y + bh), look::kBand);
    const char *l = pad ? "LB" : "Q", *r = pad ? "RB" : "E";
    const float lw = look::cap_width(l, scale, false), rw = look::cap_width(r, scale, false), edge = px(14, scale);
    if (before) look::cap(dl, p.x + edge, cy, l, scale, false);
    if (after) look::cap(dl, p.x + bw - edge - rw, cy, r, scale, false);
    const float x0 = p.x + edge * 2 + lw, x1 = p.x + bw - edge * 2 - rw, side = (x1 - x0) * 0.29f, s = px(14, scale);
    const float left[4] = {x0, x0 + side, x1 - side, x1};
    const char *names[3] = {before, here, after};
    int hit = 0;
    for (int i = 0; i < 3; i++) {
        if (!names[i]) continue;
        const ImVec2 ta(roundf(left[i] + px(4, scale)), p.y + px(5, scale)), tb(roundf(left[i + 1] - px(4, scale)), p.y + bh - px(5, scale));
        if (i == 1) {
            look::slant(dl, ta, tb, s, look::kTabOn);
            dl->AddRectFilled(ImVec2(ta.x, tb.y - px(3, scale)), ImVec2(tb.x - s, tb.y), look::kRim);
        } else {   // the mouse's: a pad has LB and RB, and its cursor stays on the page
            ImGui::SetCursorScreenPos(ta);
            ImGui::PushID(i);
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
            if (ImGui::InvisibleButton("##beside", ImVec2(tb.x - ta.x, tb.y - ta.y))) hit = i - 1;
            ImGui::PopItemFlag();
            if (ImGui::IsItemHovered()) look::slant(dl, ta, tb, s, look::kPlateHover);
            ImGui::PopID();
        }
        const float gap = px(12, scale), pw = i == 1 && place[0] ? ImGui::CalcTextSize(place).x + gap : 0;
        const float room = tb.x - ta.x - s * 2 - pw, nw = fminf(ImGui::CalcTextSize(names[i]).x, room);
        const float x = roundf((ta.x + tb.x - nw - pw) * 0.5f), y = roundf(cy - F * 0.5f);
        fit_text(dl, f, F, ImVec2(x, y), i == 1 ? look::kText : look::kTabText, names[i], room);
        if (pw > 0) dl->AddText(ImVec2(roundf(x + nw + gap), y), look::kLabel, place);
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + bh + px(10, scale)));
    ImGui::Dummy(ImVec2(0, 0));
    return hit;
}

// text in at most two lines of w at size fs: broken at the last space that fits, or between two CJK characters (a
// word longer than the line is cut anywhere), the second line cut with "..." when the rest doesn't fit.
void fit_text2(ImDrawList *dl, ImFont *f, float fs, ImVec2 p, float line, ImU32 col, const char *text, float w) {
    if (f->CalcTextSizeA(fs, FLT_MAX, 0, text).x <= w) {
        dl->AddText(f, fs, p, col, text);
        return;
    }
    const char *stop = text + strlen(text), *end = text, *brk = NULL;
    unsigned prev = 0;
    while (end < stop) {
        const char *next;
        const unsigned c = next_char(end, stop, &next);
        if (end > text && look::cjk_break(prev, c)) brk = end;   // may break before this character
        if (f->CalcTextSizeA(fs, FLT_MAX, 0, text, next).x > w) break;
        if (c == ' ') brk = end;
        prev = c, end = next;
    }
    const char *cut = brk && brk > text ? brk : end;
    dl->AddText(f, fs, p, col, text, cut);
    while (*cut == ' ') cut++;
    fit_text(dl, f, fs, ImVec2(p.x, p.y + line), col, cut, w);
}

static CardCover (*g_cover_of)(const CatRow *r);
void set_cover_source(CardCover (*cover_of)(const CatRow *r)) { g_cover_of = cover_of; }

static void (*g_state_of)(const CatRow *r, CardState *s);
void set_state_source(void (*state_of)(const CatRow *r, CardState *s)) { g_state_of = state_of; }

// A small plate of text over a cover (rim 0: none); returns its width, which tag_width tells before.
static float tag_width(const char *text, float scale) {
    return ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize() * 0.72f, FLT_MAX, 0, text).x + px(10, scale);
}
static float cover_tag(ImDrawList *dl, ImVec2 a, const char *text, ImU32 fill, ImU32 rim, float scale) {
    const float fs = ImGui::GetFontSize() * 0.72f, w = tag_width(text, scale);
    const ImVec2 b(a.x + w, a.y + fs + px(6, scale));
    dl->AddRectFilled(a, b, fill);
    if (rim) dl->AddRect(a, b, rim, 0, 0, 1.0f);
    dl->AddText(ImGui::GetFont(), fs, ImVec2(a.x + px(5, scale), a.y + px(3, scale)), look::kText, text);
    return w;
}

void card_draw(ImDrawList *dl, const CatRow *r, ImVec2 a, float w, float scale, bool focused, bool hovered) {
    CardState st;
    if (r->flags & CAT_F_AVAILABLE) st.tag = CARD_TAG_GET, snprintf(st.tag_text, sizeof st.tag_text, "%s", menu_text(UI_CAT_INSTALL));
    if (g_state_of) g_state_of(r, &st);
    ImFont *f = ImGui::GetFont();
    const float F = ImGui::GetFontSize(), h = card_height(w, scale), cut = px(16, scale), pad = px(10, scale);
    const ImVec2 b(a.x + w, a.y + h);
    card_path(dl, a, b, cut);
    dl->PathFillConvex(focused ? look::kCursor : hovered ? look::kPlateHover : look::kPlate);
    // the cover: the picture (set_cover_source) or the drawn pattern, dimmed while the mod is off
    const ImVec2 ca(a.x, a.y), cb(b.x, a.y + roundf(w * 9.0f / 16.0f));
    const CardCover cov = g_cover_of ? g_cover_of(r) : CardCover{};
    if (cov.tex) dl->AddImage(cov.tex, ca, cb, cov.uv0, cov.uv1);
    else cover_pattern(dl, ca, cb, r->hue, r->motif, (int)(r->added + 7u * (unsigned)r->id[0]));
    const bool avail = (r->flags & CAT_F_AVAILABLE) != 0;   // in the library, not installed: drawn quiet
    if (!r->on || avail) dl->AddRectFilled(ca, cb, IM_COL32(0, 0, 0, avail ? 150 : 110));
    dl->AddRectFilled(ca, ImVec2(ca.x + px(6, scale), cb.y), r->maker == CAT_MAKER_OURS ? kMakerOurs : kMakerCommunity);
    float right_tag = cb.x;   // where what is at the top right starts
    if (st.tag != CARD_TAG_SWITCH) {   // top right: "Install", where to get it, or what the library does with it
        const ImU32 tc = st.tag == CARD_TAG_GET ? look::kLabel : st.tag == CARD_TAG_JOB ? look::kText : look::kDisabled;
        const char *t = st.tag_text;
        const float fs = F * 0.72f, tw = f->CalcTextSizeA(fs, FLT_MAX, 0, t).x;
        const ImVec2 ta(cb.x - tw - px(18, scale), ca.y + px(8, scale)), tb(cb.x - px(8, scale), ta.y + fs + px(6, scale));
        dl->AddRectFilled(ta, tb, IM_COL32(8, 12, 18, 230));
        if (st.tag != CARD_TAG_WAIT) dl->AddRect(ta, tb, look::kLabel, 0, 0, 1.0f);
        dl->AddText(f, fs, ImVec2(ta.x + px(5, scale), ta.y + px(3, scale)), tc, t);
        right_tag = ta.x;
    } else if (r->on) {
        right_tag -= px(8, scale) + on_mark(dl, ImVec2(cb.x - px(8, scale), ca.y + px(8, scale)), scale);
    }
    if (st.progress >= 0) {   // along the cover's lower edge, past the maker bar
        const ImVec2 pa(ca.x + px(6, scale), cb.y - px(6, scale));
        dl->AddRectFilled(pa, cb, IM_COL32(8, 12, 18, 230));
        dl->AddRectFilled(pa, ImVec2(pa.x + (cb.x - pa.x) * fminf(st.progress, 1), cb.y), look::kLabel);
    }
    // top left, past the maker bar: NEW or UPDATED, then Update available, with its version while there is room
    const float tag_at = ca.x + px(14, scale), tag_end = right_tag - px(8, scale);
    const bool is_new = (r->flags & CAT_F_NEW) != 0, update = (r->flags & (CAT_F_UPDATE | CAT_F_UPDATE_PAGE)) != 0 && st.tag == CARD_TAG_SWITCH;
    const char *mark = is_new || (r->flags & CAT_F_UPDATED) ? menu_text(is_new ? UI_CAT_NEW : UI_CAT_UPDATED) : "";
    if (tag_at + tag_width(mark, scale) > tag_end) mark = "";   // never over the tag at the right
    char upd[CAT_VERSION + 64] = "";
    if (update) {
        const float room = tag_end - tag_at, beside = mark[0] ? tag_width(mark, scale) + px(6, scale) : 0;
        if (r->update_version[0]) snprintf(upd, sizeof upd, menu_text(UI_CAT_GRID_UPDATE_TO), r->update_version);
        if (!upd[0] || beside + tag_width(upd, scale) > room) snprintf(upd, sizeof upd, "%s", menu_text(UI_CAT_GRID_UPDATE));
        if (beside + tag_width(upd, scale) > room) mark = "";   // the one that is still there after its page was opened
    }
    float left = tag_at;
    if (mark[0]) left += cover_tag(dl, ImVec2(left, ca.y + px(8, scale)), mark, is_new ? kHealthBlocked : kUpdatedFill, is_new ? 0 : look::kLabel, scale) + px(6, scale);
    if (upd[0]) cover_tag(dl, ImVec2(left, ca.y + px(8, scale)), upd, kUpdateFill, kUpdateRim, scale);   // the page's Update button's green
    // name, pitch
    float y = cb.y + pad;
    const float tw = w - pad * 2;
    fit_text(dl, f, F, ImVec2(a.x + pad, y), look::kText, r->name, tw);
    y += F + px(4, scale);
    fit_text2(dl, f, F * 0.82f, ImVec2(a.x + pad, y), F * 0.82f + px(2, scale), st.line[0] ? st.line_col : kDim, st.line[0] ? st.line : r->making ? menu_text(UI_CAT_P_MAKING) : r->tagline, tw);
    y += F * 0.82f * 2 + px(2, scale) + px(10, scale);
    // badges, while they fit beside the health dot: what players filter and sort by (up to two categories, then the author),
    // then what the card needs of the player now
    enum { AUTHOR = 2, SHOWN = 5 };
    struct { char text[48]; ImU32 col; int drop; } badges[SHOWN];   // drop: when the row is too wide 1 goes first, then 2
    int nb = 0;
    const auto add = [&](const char *text, ImU32 col, int drop) {
        snprintf(badges[nb].text, sizeof badges[nb].text, "%s", text);
        badges[nb].col = col, badges[nb++].drop = drop;
    };
    CatCategory cats[CAT_CATEGORY_COUNT];
    const int nc = cat_row_categories(r, cats);
    for (int k = 0; k < nc && k < 2; k++) add(menu_text((UiTextId)(UI_CAT_CATEGORY_OTHER + cats[k])), 0, k);
    if (r->author[0]) add(r->author, 0, AUTHOR);
    const bool at_start = cat_row_waits_for_start(r) != 0;
    if (!avail && ((r->flags & CAT_F_PENDING) || at_start))
        add(menu_text(at_start || r->applies == CAT_APPLIES_RESTART ? UI_CAT_PAGE_NEXT_START : UI_CAT_BADGE_NEXT_LOAD), kHealthNote, 0);
    int lacks = 0;
    for (int d = 0; d < r->need_count; d++) lacks += r->needs[d].state == CAT_DEP_MISSING || r->needs[d].state == CAT_DEP_WRONG_VERSION;
    if (lacks && !avail) {
        char needs[48];
        snprintf(needs, sizeof needs, menu_text(UI_CAT_BADGE_NEEDS), lacks);
        add(needs, kHealthBlocked, 0);
    }
    const float dot = px(5, scale), end = b.x - cut - dot * 2 - px(6, scale), bfs = F * 0.72f;
    float x = a.x + pad, wide[SHOWN], total = 0;
    bool keep[SHOWN];
    for (int i = 0; i < nb; i++)
        wide[i] = f->CalcTextSizeA(bfs, FLT_MAX, 0, badges[i].text).x + px(12, scale), keep[i] = true, total += wide[i] + px(5, scale);
    for (int rank = 1; rank <= AUTHOR && x + total > end; rank++)
        for (int i = 0; i < nb; i++)
            if (badges[i].drop == rank) keep[i] = false, total -= wide[i] + px(5, scale);
    for (int i = 0; i < nb; i++) {
        if (!keep[i]) continue;
        if (x + wide[i] > end) break;
        x += badge(dl, ImVec2(x, y), badges[i].text, scale, badges[i].col) + px(5, scale);
    }
    if (!avail)   // nothing of it runs
        dl->AddCircleFilled(ImVec2(b.x - cut - dot - px(4, scale), y + (bfs + px(6, scale)) * 0.5f), dot, health_dot(*r), 16);   // before the cut corner
    if (st.away) {   // the filter no longer lists it: dimmed as a whole, and it says so on its cover
        card_path(dl, a, b, cut);
        dl->PathFillConvex(IM_COL32(15, 18, 26, 105));
        const char *t = menu_text(UI_CAT_GRID_AWAY);
        const float fs = F * 0.72f, aw = f->CalcTextSizeA(fs, FLT_MAX, 0, t).x;
        const ImVec2 ta(ca.x + px(14, scale), cb.y - fs - px(16, scale));
        dl->AddRectFilled(ta, ImVec2(ta.x + aw + px(10, scale), ta.y + fs + px(6, scale)), IM_COL32(8, 12, 18, 230));
        dl->AddText(f, fs, ImVec2(ta.x + px(5, scale), ta.y + px(3, scale)), kDim, t);
    }
    if (focused) {
        card_path(dl, ImVec2(a.x + scale, a.y + scale), ImVec2(b.x - scale, b.y - scale), cut);
        dl->PathStroke(look::kRim, ImDrawFlags_Closed, 2.0f * scale);
    }
}

// ---- the grid

static int g_take_cursor;   // frames left for grid_take_cursor
static bool g_take_focus;   // for the card of *focus, not the first one
void grid_take_cursor(bool focused) { g_take_cursor = 8, g_take_focus = focused; }

GridEvent grid(const char *id, const int *rows, int n, int *focus, float min_w, float height, float scale, const GridRows *list) {
    GridEvent ev = {GRID_NONE, -1};
    const float gap = px(14, scale), avail = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize;
    const int cols = list ? 1 : avail >= min_w ? (int)((avail + gap) / (min_w + gap)) : 1;
    const float w = floorf((avail - gap * (cols - 1)) / cols), card_h = card_height(w, scale);
    ImGui::BeginChild(id, ImVec2(0, height), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_None);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    int want = -1;   // the card the focus should go to this frame (the first time, or after the order changed)
    static int g_last_focus = -2;
    static int g_drawn_frame = -10;   // the last frame the grid was drawn
    static bool g_had_cursor;         // a card had the cursor in that frame
    // also when the focused card left the list (a filter or a search took it out), so the cursor is never on nothing;
    // not while a text field has the keyboard (typing a search must keep it), and not while the cursor is on a control
    // over the grid (a chip, a pick list: it stays there after a pick), unless the grid wasn't drawn last frame:
    // whatever had the cursor then is gone (the no-match screen's Clear button)
    bool present = false;
    for (int i = 0; i < n && !present; i++) present = rows[i] == *focus;
    const bool fresh = g_drawn_frame < ImGui::GetFrameCount() - 1;
    if (*focus != g_last_focus || (!ImGui::GetIO().WantTextInput && (fresh || (!present && g_had_cursor)))) {
        for (int i = 0; i < n; i++)
            if (rows[i] == *focus) want = i;
        if (want < 0 && n) want = 0;
    } else if (!present && n) {
        *focus = rows[0];   // the cursor stays where it is; the grid's own cursor row follows the list quietly
    }
    int take = -1;
    if (g_take_cursor > 0 && n) {   // grid_take_cursor: the first card, or the one of *focus
        take = 0;
        for (int i = 0; g_take_focus && i < n; i++)
            if (rows[i] == *focus) take = i;
        want = take;
        g_take_cursor--;
        ImGui::SetNavCursorVisible(true);
    }
    // under a box or a pick list the cursor is in there: taking it would leave the box deaf to A
    if (ImGui::IsPopupOpen((const char *)NULL, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) want = -1;
    g_drawn_frame = ImGui::GetFrameCount();
    int now = -1;
    float y = o.y;
    for (int i = 0; i < n; i++) {
        const CatRow *r = cat_row(rows[i]);
        if (!r) continue;
        const float h = list ? list->height(rows[i], w, scale) : card_h;
        const ImVec2 a(o.x + (i % cols) * (w + gap), list ? y : o.y + (i / cols) * (h + gap));
        y += h;
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(r->id);   // the mod's, not the row's number: the cursor stays on its mod when the rows are built anew
        ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));   // the card draws its own rim
        if (i == want) ImGui::SetKeyboardFocusHere();
        const bool pressed = ImGui::InvisibleButton("##card", ImVec2(w, h), ImGuiButtonFlags_EnableNav | ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        ImGui::PopStyleColor();
        const bool hov = ImGui::IsItemHovered(), foc = ImGui::IsItemFocused();
        if (foc) now = rows[i];
        if (pressed) ev = {ImGui::IsMouseReleased(ImGuiMouseButton_Right) ? GRID_TOGGLE : GRID_OPEN, rows[i]};
        // X on a Switch pad is ImGui's FaceUp (ui/menu.cpp pad_keys), which ImGui also counts as activating the item: the
        // toggle wins over the open the press above reported
        if (foc && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false) || ImGui::IsKeyPressed(ImGuiKey_Space, false)))
            ev = {GRID_TOGGLE, rows[i]};
        ImGui::PopID();
        if (!ImGui::IsRectVisible(a, ImVec2(a.x + w, a.y + h))) continue;
        if (list) list->draw(dl, rows[i], a, w, scale, foc && ImGui::GetCurrentContext()->NavCursorVisible, hov);
        else card_draw(dl, r, a, w, scale, foc && ImGui::GetCurrentContext()->NavCursorVisible, hov);
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, list ? y : o.y + ((n + cols - 1) / cols) * (card_h + gap)));
    ImGui::Dummy(ImVec2(0, 0));
    ImGui::EndChild();
    if (now >= 0) *focus = now;
    if (take >= 0 && now == rows[take]) g_take_cursor = 0;   // it has it: done
    g_had_cursor = now >= 0;
    ev.cursor = now >= 0 && ImGui::GetCurrentContext()->NavCursorVisible ? now : -1;
    g_last_focus = *focus;
    return ev;
}

// ---- footer

// A face button's cap is a disc, a shoulder's or a key's a box.
static bool round_cap(const char *c, bool pad) { return pad && c[0] && !c[1]; }

void footer(const Hint *hints, int n, float scale, bool pad, float right) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    const ImGuiStyle &st = ImGui::GetStyle();
    const float fh = ImGui::GetFrameHeight(), y = wp.y + ws.y - st.WindowPadding.y - fh, cy = y + fh * 0.5f;
    dl->AddLine(ImVec2(wp.x + st.WindowPadding.x * 0.7f, y - px(6, scale)), ImVec2(wp.x + ws.x - st.WindowPadding.x * 0.7f, y - px(6, scale)),
                IM_COL32(126, 219, 229, 64), 1.0f);
    const float gap = px(22, scale), room = ws.x - st.WindowPadding.x * 2 - right;
    float used = -gap;
    uint32_t out = 0;   // the hints left out, a bit each
    auto width = [&](int i) {
        const char *c = pad ? hints[i].pad : hints[i].key;
        return (c[0] ? look::cap_width(c, scale, round_cap(c, pad)) + px(7, scale) : 0) + ImGui::CalcTextSize(hints[i].word).x + gap;
    };
    for (int i = 0; i < n; i++) used += width(i);
    while (used > room) {
        int drop = -1;
        for (int i = 0; i < n - 1; i++)
            if (!(out >> i & 1) && (drop < 0 || hints[i].spare >= hints[drop].spare)) drop = i;
        if (drop < 0) break;
        out |= 1u << drop, used -= width(drop);
    }
    float x = wp.x + st.WindowPadding.x;
    for (int i = 0; i < n; i++) {
        if (out >> i & 1) continue;
        const char *c = pad ? hints[i].pad : hints[i].key;
        if (c[0]) x += look::cap(dl, x, cy, c, scale, round_cap(c, pad)) + px(7, scale);
        const ImVec2 ts = ImGui::CalcTextSize(hints[i].word);
        dl->AddText(ImVec2(x, roundf(cy - ts.y * 0.5f)), c[0] ? look::kText : kDim, hints[i].word);
        x += ts.x + gap;
    }
}

bool pad_last(void) { return menu_pad_last() != 0; }

}   // namespace kit
