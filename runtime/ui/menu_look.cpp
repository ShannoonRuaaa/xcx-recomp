// The F1 menu's look (menu_look.h): the shapes the game's menus are built from, as ImGui polygons.
#include <float.h>
#include <math.h>

#include "imgui.h"
#include "imgui_internal.h"   // NavCursorVisible

#include "ui/menu_look.h"

#include <stdio.h>
#include <string.h>

extern "C" {
#include "cfg.h"
}

namespace look {

static bool g_game = true;   // the style of this frame (latch)

void latch(void) {
    static unsigned ver = ~0u;
    unsigned v = cfg_version();
    if (v == ver) return;
    ver = v;
    g_game = strcmp(cfg_value("XCX_MENU_STYLE"), "classic") != 0;
}

bool on(void) { return g_game; }

static void cut_rect(ImDrawList *dl, ImVec2 a, ImVec2 b, float c) {
    c = fminf(c, fminf(b.x - a.x, b.y - a.y) * 0.5f);
    dl->PathLineTo(ImVec2(a.x + c, a.y));
    dl->PathLineTo(ImVec2(b.x, a.y));
    dl->PathLineTo(ImVec2(b.x, b.y - c));
    dl->PathLineTo(ImVec2(b.x - c, b.y));
    dl->PathLineTo(ImVec2(a.x, b.y));
    dl->PathLineTo(ImVec2(a.x, a.y + c));
}

void plate(ImDrawList *dl, ImVec2 a, ImVec2 b, float cut, ImU32 col) {
    cut_rect(dl, a, b, cut);
    dl->PathFillConvex(col);
}

void rim(ImDrawList *dl, ImVec2 a, ImVec2 b, float cut, ImU32 col, float th) {
    // the stroke is centred on the path: half a width in, so the outline stays inside the rectangle
    float h = th * 0.5f;
    cut_rect(dl, ImVec2(a.x + h, a.y + h), ImVec2(b.x - h, b.y - h), fmaxf(cut - h * 0.6f, 0));
    dl->PathStroke(col, ImDrawFlags_Closed, th);
}

void cursor(ImDrawList *dl, ImVec2 a, ImVec2 b, float cut, float scale) {
    float th = fmaxf(roundf(2 * scale), 1.5f);
    plate(dl, a, b, cut, kRim);
    plate(dl, ImVec2(a.x + th, a.y + th), ImVec2(b.x - th, b.y - th), fmaxf(cut - th * 0.6f, 0), kCursor);
}

void row_plate(ImDrawList *dl, ImVec2 a, ImVec2 b, float cut, float scale, bool selected, bool hovered) {
    if (selected) cursor(dl, a, b, cut, scale);
    else plate(dl, a, b, cut, hovered ? kPlateHover : kPlate);
}

void slant(ImDrawList *dl, ImVec2 a, ImVec2 b, float s, ImU32 col) {
    dl->PathLineTo(ImVec2(a.x + s, a.y));
    dl->PathLineTo(ImVec2(b.x, a.y));
    dl->PathLineTo(ImVec2(b.x - s, b.y));
    dl->PathLineTo(ImVec2(a.x, b.y));
    dl->PathFillConvex(col);
}

void slant_rim(ImDrawList *dl, ImVec2 a, ImVec2 b, float s, ImU32 col, float th) {
    // the stroke is centred on the path: inset by half a width top and bottom, and along the slant by the slant's share
    float h = th * 0.5f, k = s / fmaxf(b.y - a.y, 1.0f) * h;
    dl->PathLineTo(ImVec2(a.x + s - k + h, a.y + h));
    dl->PathLineTo(ImVec2(b.x - h, a.y + h));
    dl->PathLineTo(ImVec2(b.x - s + k - h, b.y - h));
    dl->PathLineTo(ImVec2(a.x + h, b.y - h));
    dl->PathStroke(col, ImDrawFlags_Closed, th);
}

void title_tab(ImDrawList *dl, ImVec2 a, ImVec2 b, float s, ImU32 col) {
    dl->PathLineTo(a);
    dl->PathLineTo(ImVec2(b.x, a.y));
    dl->PathLineTo(ImVec2(b.x - s, b.y));
    dl->PathLineTo(ImVec2(a.x, b.y));
    dl->PathFillConvex(col);
}

float group_head(ImDrawList *dl, ImVec2 p, float w, const char *name, float scale) {
    float fs = ImGui::GetFontSize(), h = roundf(fs * 1.5f), cy = roundf(p.y + h * 0.5f);
    float pw = roundf(22 * scale), ph = fmaxf(roundf(7 * scale), 3);
    dl->AddRectFilled(ImVec2(p.x + 2 * scale, cy - ph * 0.5f), ImVec2(p.x + 2 * scale + pw, cy + ph * 0.5f), kPill);
    float tx = p.x + 2 * scale + pw + roundf(12 * scale);
    dl->AddText(ImVec2(tx, cy - fs * 0.5f), kLabel, name);
    float lx = tx + ImGui::CalcTextSize(name).x + roundf(16 * scale);
    if (lx < p.x + w) dl->AddLine(ImVec2(lx, cy), ImVec2(p.x + w, cy), IM_COL32(126, 219, 229, 70), 1.0f);
    return h;
}

// a cap's text size, height and width: a disc as wide as high, a box wide enough for its name
static void cap_size(const char *t, float scale, bool round, float *fs, float *tw, float *h, float *w) {
    *fs = ImGui::GetFontSize() * 0.62f;
    *tw = ImGui::GetFont()->CalcTextSizeA(*fs, FLT_MAX, 0, t).x;
    *h = roundf(ImGui::GetFontSize() * 1.05f);
    *w = round ? *h : fmaxf(*h * 1.15f, *tw + roundf(12 * scale));
}

static ButtonArt g_art;   // none in the headless tests: plain caps
void button_art(ButtonArt draw) { g_art = draw; }

// The player's icons for the button named t, or for the two of a pair ("LB/RB"), from x; returns their width, 0 when one has
// no icon. dl NULL measures.
static float art_cap(ImDrawList *dl, float x, float cy, const char *t, float scale) {
    if (!g_art) return 0;
    char name[2][16];
    const bool whole = g_art(NULL, t, ImVec2(), ImVec2());   // "Up/Down" is one icon
    const char *slash = whole ? NULL : strchr(t, '/');
    const size_t n0 = slash ? (size_t)(slash - t) : strlen(t);
    if (n0 >= sizeof name[0] || (slash && strlen(slash + 1) >= sizeof name[1])) return 0;
    memcpy(name[0], t, n0), name[0][n0] = 0;
    if (slash) snprintf(name[1], sizeof name[1], "%s", slash + 1);
    const int n = slash ? 2 : 1;
    for (int i = 0; i < n; i++)
        if (!g_art(NULL, name[i], ImVec2(), ImVec2())) return 0;
    const float h = roundf(ImGui::GetFontSize() * 1.3f), gap = roundf(3 * scale), y = roundf(cy - h * 0.5f);   // the icons have a margin of their own
    if (dl)
        for (int i = 0; i < n; i++) {
            const float ax = roundf(x) + i * (h + gap);
            g_art(dl, name[i], ImVec2(ax, y), ImVec2(ax + h, y + h));
        }
    return n * h + (n - 1) * gap;
}

static float plain_cap(ImDrawList *dl, float x, float cy, const char *t, float scale, bool round) {
    ImFont *font = ImGui::GetFont();
    float fs, tw, h, w;
    cap_size(t, scale, round, &fs, &tw, &h, &w);
    if (!dl) return w;
    ImVec2 a(x, roundf(cy - h * 0.5f)), b(x + w, a.y + h);
    if (round) dl->AddCircleFilled(ImVec2(x + w * 0.5f, cy), h * 0.5f, kCap);
    else dl->AddRectFilled(a, b, kCap, roundf(4 * scale));
    dl->AddText(font, fs, ImVec2(x + (w - tw) * 0.5f, cy - fs * 0.55f), kCapText, t);
    return w;
}

float cap(ImDrawList *dl, float x, float cy, const char *t, float scale, bool round) {
    const float w = art_cap(dl, x, cy, t, scale);
    return w > 0 ? w : plain_cap(dl, x, cy, t, scale, round);
}
float cap_width(const char *t, float scale, bool round) { return cap(NULL, 0, 0, t, scale, round); }

float right_stick_cap(ImDrawList *dl, float x, float cy, float scale) {
    static const char *const names[] = {"RSV", "RS"};
    for (const char *name : names)   // the stick with its arrows, else the stick alone
        if (const float w = art_cap(dl, x, cy, name, scale)) return w;
    const float w = plain_cap(dl, x, cy, "R", scale, true);
    if (!dl) return w;
    const float mx = x + w * 0.5f, r = w * 0.5f + fmaxf(roundf(2 * scale), 1), k = roundf(w * 0.2f);
    dl->AddTriangleFilled(ImVec2(mx, cy - r - k), ImVec2(mx + k, cy - r), ImVec2(mx - k, cy - r), kCap);
    dl->AddTriangleFilled(ImVec2(mx, cy + r + k), ImVec2(mx - k, cy + r), ImVec2(mx + k, cy + r), kCap);
    return w;
}
float right_stick_cap_width(float scale) { return right_stick_cap(NULL, 0, 0, scale); }

// a chip's parts: half its slant, the space beside the content, the gap before the arrowhead, the arrowhead (as wide as
// half its height) and the label's width
struct ChipParts { float half, pad, gap, arrow, label; };
static ChipParts chip_parts(const char *t, float fs) {
    return {roundf(fs * 0.2f), roundf(fs * 0.6f), roundf(fs * 0.3f), roundf(fs * 0.32f),
            ceilf(ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, t).x)};
}

ImVec2 chip_size(const char *t, float fs) {
    const ChipParts p = chip_parts(t, fs);
    return ImVec2(2 * (p.half + p.pad) + p.label + p.gap + p.arrow, 2 * roundf(fs * 0.85f));
}

void chip(ImDrawList *dl, ImVec2 a, const char *t, float fs, bool on) {
    const ChipParts p = chip_parts(t, fs);
    const ImVec2 size = chip_size(t, fs);
    a = ImVec2(roundf(a.x), roundf(a.y));
    slant(dl, a, ImVec2(a.x + size.x, a.y + size.y), 2 * p.half, on ? kRim : kLabel);
    const float x = a.x + p.half + p.pad, cy = a.y + size.y * 0.5f, ax = x + p.label + p.gap;
    dl->AddText(ImGui::GetFont(), fs, ImVec2(x, roundf(cy - fs * 0.5f)), kCapText, t);
    dl->AddTriangleFilled(ImVec2(ax, cy - p.arrow), ImVec2(ax + p.arrow, cy), ImVec2(ax, cy + p.arrow), kCapText);
}

bool button(const char *label, ImVec2 size, float scale) {
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));   // the plate itself shows the selection
    ImVec2 a = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton(label, size, ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    bool hov = ImGui::IsItemHovered(), foc = ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible;
    ImVec2 b(a.x + size.x, a.y + size.y);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    row_plate(dl, a, b, roundf(10 * scale), scale, foc, hov || ImGui::IsItemActive());
    const char *end = ImGui::FindRenderedTextEnd(label);
    ImVec2 ts = ImGui::CalcTextSize(label, end);
    dl->AddText(ImVec2(roundf(a.x + (size.x - ts.x) * 0.5f), roundf(a.y + (size.y - ts.y) * 0.5f)), kText, label, end);
    return clicked;
}

// ---- where a line of CJK text may break

static bool is_cjk(unsigned c) {
    return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0xF900 && c <= 0xFAFF) ||
           (c >= 0xFF00 && c <= 0xFFEF) || (c >= 0x20000 && c <= 0x2FA1F);
}
// No line starts with these (closing punctuation, full width and Western), and none ends with an opening bracket.
static bool no_line_start(unsigned c) {
    static const unsigned k[] = {0x3001, 0x3002, 0xFF0C, 0xFF0E, 0xFF1A, 0xFF1B, 0xFF01, 0xFF1F, 0xFF09, 0x300D, 0x300F,
                                 0x3011, 0x3009, 0x300B, 0x201D, 0x2019, 0x30FC, ',', '.', ':', ';', '!', '?', ')'};
    for (unsigned x : k)
        if (c == x) return true;
    return false;
}
static bool no_line_end(unsigned c) { return c == 0xFF08 || c == 0x300C || c == 0x300E || c == 0x3010 || c == 0x3008 || c == 0x300A || c == 0x201C || c == '('; }

static unsigned next_char(const char *s, const char *end, const char **next) {
    unsigned c = 0;
    const int n = ImTextCharFromUtf8(&c, s, end);
    *next = s + (n > 0 ? n : 1);
    return c;
}

bool cjk_break(unsigned prev, unsigned c) {
    return c != ' ' && prev != ' ' && (is_cjk(c) || is_cjk(prev)) && !no_line_start(c) && !no_line_end(prev);
}

static float wrap_text(ImDrawList *dl, ImVec2 o, float width, float size, ImU32 col, const char *text, float *widest_out) {
    ImFont *f = ImGui::GetFont();
    const float scale = size / f->FontSize;
    const char *s = text, *end = text + strlen(text);
    int lines = 0;
    float widest = 0;
    if (s == end) lines = 1;
    while (s < end) {
        // one line: walk on while it fits, remembering the last place a break may go
        const char *p = s, *brk = NULL, *brk_next = NULL;   // the line ends at brk; the next starts at brk_next
        float w = 0;
        unsigned prev = 0;
        bool hard = false;
        while (p < end) {
            const char *q;
            const unsigned c = next_char(p, end, &q);
            if (c == '\n') { brk = p, brk_next = q, hard = true; break; }
            if (c == ' ') brk = p, brk_next = q;   // at a space: the space goes with neither line
            else if (p > s && cjk_break(prev, c))
                brk = p, brk_next = p;               // between two characters, one of them CJK
            const float cw = f->GetCharAdvance((ImWchar)(c <= 0xFFFF ? c : 0xFFFD)) * scale;
            if (w + cw > width && p > s && c != ' ') {
                if (!brk || brk <= s) brk = brk_next = p;   // nothing to break at: cut the word here
                break;
            }
            w += cw, prev = c, p = q;
        }
        if (p >= end && !hard) brk = brk_next = end;
        const char *le = brk;
        while (le > s && le[-1] == ' ') le--;
        if (dl) dl->AddText(f, size, ImVec2(o.x, o.y + lines * size), col, s, le);
        widest = fmaxf(widest, f->CalcTextSizeA(size, FLT_MAX, 0, s, le).x);
        lines++;
        if (hard && brk_next >= end) lines++;   // a text ending in '\n' has an empty last line
        s = brk_next;
        if (!hard) while (s < end && *s == ' ') s++;   // a line never starts with the space it broke at
    }
    if (widest_out) *widest_out = widest;
    return lines * size;
}

float draw_wrapped(ImDrawList *dl, ImVec2 o, float width, float size, ImU32 col, const char *text) {
    return text ? wrap_text(dl, o, fmaxf(width, size), size, col, text, NULL) : 0;
}

void text_wrapped(const char *text) {
    if (!text) return;
    const float size = ImGui::GetFontSize(), width = fmaxf(ImGui::GetContentRegionAvail().x, size);
    float widest = 0;
    // one item, as ImGui's own wrapped text (lines a font height apart, no item spacing between them)
    const float h = wrap_text(ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(), width, size,
                              ImGui::GetColorU32(ImGuiCol_Text), text, &widest);
    ImGui::Dummy(ImVec2(widest, h));
}

}   // namespace look
