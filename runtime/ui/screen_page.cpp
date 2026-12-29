// Draws a mod's page (screen_page.h). Every number and text here comes from the mod: wasm_page_shape() says first whether it can be drawn.
// The look follows the full pages of the game's own menu.
#include "screen_page.h"
#include "mod_box.h"
#include "button_tiles.h"
#include <float.h>
#include <math.h>
#include <string.h>
#include <algorithm>

namespace {
struct Look {
    ImDrawList *dl;
    ImFont *f;
    float x, y, u, px, a;   // the page's corner in the picture, pixels a page's pixel is, a thin line's width, how far it has faded in
    uint64_t now_ms;
    ImVec2 at(float vx, float vy) const { return ImVec2(x + vx * u, y + vy * u); }
    ImU32 c(int r, int g, int b, float al = 1.0f) const { return IM_COL32(r, g, b, (int)(255 * al * a)); }
    ImU32 of(uint32_t rgba) const { return IM_COL32(rgba >> 24, rgba >> 16 & 255, rgba >> 8 & 255, (int)((rgba & 255) * a)); }
};

// ---- text: letters, and buttons between them (WASM_CHAR_*)
int symbol(char ch) {
    static const int s[WASM_CHARS] = {-1, SYM_A, SYM_Y, SYM_PLS, SYM_MNS, SYM_B, SYM_X, SYM_L, SYM_R};
    return ch > 0 && ch < WASM_CHARS ? s[(int)ch] : -1;
}
float button_width(float h, int sym) { return std::max(button_tile_width(sym, h), h); }

void button_at(const Look &p, float cx, float cy, float h, int sym) {
    if (button_tile_draw(p.dl, sym, cx, cy, h, p.c(255, 255, 255))) return;
    static const struct { int sym; uint8_t r, g, b, light; const char *s; } k[] = {
        {SYM_A, 70, 170, 70, 0, "A"}, {SYM_B, 200, 60, 60, 0, "B"}, {SYM_X, 60, 120, 210, 0, "X"}, {SYM_Y, 215, 180, 40, 0, "Y"},
        {SYM_PLS, 230, 236, 244, 1, "+"}, {SYM_MNS, 230, 236, 244, 1, "-"}, {SYM_L, 230, 236, 244, 1, "L"}, {SYM_R, 230, 236, 244, 1, "R"}};
    for (const auto &b : k) {
        if (b.sym != sym) continue;
        const float fs = h * 0.64f, w = p.f->CalcTextSizeA(fs, FLT_MAX, 0, b.s).x;
        if (sym == SYM_L || sym == SYM_R) p.dl->AddRectFilled(ImVec2(cx - h * 0.5f, cy - h * 0.38f), ImVec2(cx + h * 0.5f, cy + h * 0.38f), p.c(b.r, b.g, b.b), h * 0.19f);
        else p.dl->AddCircleFilled(ImVec2(cx, cy), h * 0.5f, p.c(b.r, b.g, b.b), 24);
        p.dl->AddText(p.f, fs, ImVec2(cx - w * 0.5f, cy - fs * 0.53f), b.light ? p.c(20, 26, 36) : p.c(255, 255, 255), b.s);
    }
}

float width(ImFont *f, float sz, const char *s, const char *e = nullptr) {   // of [s, e), or to the string's end
    float w = 0;
    if (!e) e = s + strlen(s);
    for (const char *q = s;; q++) {
        if (q < e && symbol(*q) < 0) continue;
        if (q > s) w += f->CalcTextSizeA(sz, FLT_MAX, 0, s, q).x;
        if (q >= e) return w;
        w += button_width(sz * 1.25f, symbol(*q));
        s = q + 1;
    }
}

// With the soft dark shadow the game's texts have.
void text_run(const Look &p, float x, float y, float sz, ImU32 col, const char *s, const char *e) {
    for (const char *q = s;; q++) {
        if (q < e && symbol(*q) < 0) continue;
        if (q > s) {
            p.dl->AddText(p.f, sz, ImVec2(x + p.px, y + p.px), p.c(0, 0, 0, 0.55f), s, q);
            p.dl->AddText(p.f, sz, ImVec2(x, y), col, s, q);
            x += p.f->CalcTextSizeA(sz, FLT_MAX, 0, s, q).x;
        }
        if (q >= e) return;
        const float bw = button_width(sz * 1.25f, symbol(*q));
        button_at(p, x + bw * 0.5f, y + sz * 0.5f, sz * 1.25f, symbol(*q));
        x += bw, s = q + 1;
    }
}
enum { LEFT, CENTER, RIGHT };
void text(const Look &p, float x, float y, float sz, ImU32 col, const char *s, int align = LEFT) {
    if (align) x -= width(p.f, sz, s) * (align == RIGHT ? 1.0f : 0.5f);
    text_run(p, x, y, sz, col, s, s + strlen(s));
}

// Cut with dots after the last whole character that leaves room for them. buf holds a filled text and the dots.
const char *cut(ImFont *f, float sz, const char *s, float w, char buf[WASM_PAGE_OUT + 4]) {
    if (width(f, sz, s) <= w) return s;
    const float room = w - f->CalcTextSizeA(sz, FLT_MAX, 0, "...").x;
    size_t lo = 0, hi = strlen(s);   // the longest that fits lies between: a page can hold many long ones, so halved rather than walked
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        while (mid > lo && (s[mid] & 0xC0) == 0x80) mid--;
        if (mid == lo) {   // one character between them
            mid = lo + 1;
            while ((s[mid] & 0xC0) == 0x80) mid++;
            if (mid > hi) break;
        }
        if (width(f, sz, s, s + mid) <= room) lo = mid;
        else {
            hi = mid - 1;
            while (hi > lo && (s[hi] & 0xC0) == 0x80) hi--;
        }
    }
    memcpy(buf, s, lo), memcpy(buf + lo, "...", 4);
    return buf;
}

unsigned next_char(const char **s) {   // the code point at *s, *s moved past it
    const unsigned char *p = (const unsigned char *)*s;
    unsigned c = *p++;
    int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    c &= more == 3 ? 0x07 : more == 2 ? 0x0F : more == 1 ? 0x1F : 0xFF;
    while (more-- && (*p & 0xC0) == 0x80) c = c << 6 | (*p++ & 0x3F);
    *s = (const char *)p;
    return c;
}
bool cjk(unsigned c) {
    return (c >= 0x2E80 && c < 0xA000) || (c >= 0xAC00 && c < 0xD7B0) || (c >= 0xF900 && c < 0xFB00) || (c >= 0xFF00 && c < 0xFFF0);
}
bool no_break_before(unsigned c) {   // closing marks stay on the line before (Japanese and Chinese line rules)
    static const unsigned k[] = {0x3001, 0x3002, 0xFF0C, 0xFF0E, 0xFF1A, 0xFF1B, 0xFF01, 0xFF1F, 0xFF09, 0x300D, 0x300F,
                                 0x3011, 0x3015, 0x30FC, 0x201D, ')', '.', ',', '!', '?', ':', ';'};
    for (unsigned x : k)
        if (c == x) return true;
    return false;
}
// A paragraph in lines at most maxw wide: they break at a space, or next to a CJK character. How many lines; p NULL only counts them.
int para(ImFont *f, const Look *p, float x, float y, float sz, ImU32 col, const char *s, float maxw, float lh) {
    int lines = 0;
    while (*s) {
        while (*s == ' ') s++;
        if (!*s) break;
        const char *q = s, *brk = nullptr, *end = nullptr, *from = s;
        unsigned prev = 0;
        float before = 0;   // the width of [s, from), so that a long line isn't measured from its start at each letter
        while (*q) {
            const char *here = q, *nx = q;
            const unsigned c = next_char(&nx);
            if (c == '\n') { end = here, q = nx; break; }
            if (here > s && (c == ' ' || ((cjk(c) || cjk(prev)) && !no_break_before(c) && prev != ' '))) brk = here;
            before += width(f, sz, from, nx), from = nx;
            if (before > maxw && here > s) { end = brk ? brk : here, q = end; break; }
            prev = c, q = nx;
        }
        if (!end) end = q;
        if (p) text_run(*p, x, y + (float)lines * lh, sz, col, s, end);
        lines++, s = q;
    }
    return lines;
}

// ---- the game's pieces
// A window: its title on a slate tab with a slanted right end over an orange rule, a near-black body.
void window(const Look &p, ImVec2 a, ImVec2 b, const char *title) {
    const float u = p.u, th = 24 * u, tab = a.x + width(p.f, 16 * u, title) + 44 * u;
    p.dl->AddRectFilled(ImVec2(a.x, a.y + th), b, p.c(8, 11, 16, 0.86f));
    p.dl->AddRectFilled(a, ImVec2(b.x, a.y + th), p.c(16, 20, 28, 0.70f));
    const ImVec2 q[4] = {a, ImVec2(tab, a.y), ImVec2(tab + th, a.y + th), ImVec2(a.x, a.y + th)};
    p.dl->AddConvexPolyFilled(q, 4, p.c(44, 50, 62));
    p.dl->AddLine(ImVec2(a.x, a.y + th), ImVec2(b.x, a.y + th), p.c(225, 120, 72, 0.95f), p.px);
    text(p, a.x + 14 * u, a.y + 4 * u, 16 * u, p.c(240, 244, 250), title);
    p.dl->AddLine(ImVec2(a.x, b.y), b, p.c(90, 100, 120, 0.6f), 3 * u);   // the base's lighter foot
}
// A popup: a darker see-through body, a thin cyan rim, broken at the top by the title.
void popup(const Look &p, ImVec2 a, ImVec2 b, const char *title) {
    const float u = p.u, fs = 17 * u, tw = width(p.f, fs, title);
    const ImU32 rim = p.c(110, 220, 235, 0.6f), top = p.c(110, 220, 235, 0.9f);
    p.dl->AddRectFilled(a, b, p.c(12, 16, 22, 0.94f));
    p.dl->AddLine(a, ImVec2(a.x, b.y), rim, p.px);
    p.dl->AddLine(ImVec2(b.x, a.y), b, rim, p.px);
    p.dl->AddLine(ImVec2(a.x, b.y), b, rim, p.px);
    p.dl->AddLine(a, ImVec2(a.x + 14 * u, a.y), top, p.px);
    p.dl->AddLine(ImVec2(a.x + 26 * u + tw, a.y), ImVec2(b.x, a.y), top, p.px);
    text(p, a.x + 20 * u, a.y - fs * 0.55f, fs, p.c(240, 246, 252), title);
}
// The game's cursor: a cyan outline over a teal fill, corner tabs top left and bottom right; gold while something is moved.
void cursor(const Look &p, ImVec2 a, ImVec2 b, bool grab) {
    const float t = 3 * p.u, l = 9 * p.u, pulse = 0.85f + 0.15f * sinf((float)(p.now_ms % 2000) / 1000.0f * 3.14159f);
    const ImU32 c = grab ? p.c(240, 200, 90, pulse) : p.c(90, 230, 240, pulse);
    p.dl->AddRectFilled(a, b, grab ? p.c(90, 70, 20, 0.55f) : p.c(20, 80, 88, 0.55f));
    p.dl->AddRect(a, b, c, 0, 0, 1.5f * p.px);
    p.dl->AddRectFilled(ImVec2(a.x - t, a.y - t), ImVec2(a.x + l, a.y), c);
    p.dl->AddRectFilled(ImVec2(a.x - t, a.y - t), ImVec2(a.x, a.y + l), c);
    p.dl->AddRectFilled(ImVec2(b.x - l, b.y), ImVec2(b.x + t, b.y + t), c);
    p.dl->AddRectFilled(ImVec2(b.x, b.y - l), ImVec2(b.x + t, b.y + t), c);
}
void check(const Look &p, ImVec2 a, ImVec2 b, bool on) {
    const float s = b.x - a.x, h = b.y - a.y, i = 2 * p.px;
    p.dl->AddRect(a, b, p.c(170, 190, 205, 0.9f), 0, 0, p.px);
    if (!on) return;
    p.dl->AddRectFilled(ImVec2(a.x + i, a.y + i), ImVec2(b.x - i, b.y - i), p.c(30, 110, 130, 0.9f));
    const ImVec2 m(a.x + s * 0.42f, a.y + h * 0.75f);
    p.dl->AddLine(ImVec2(a.x + s * 0.2f, a.y + h * 0.5f), m, p.c(150, 240, 250), i);
    p.dl->AddLine(m, ImVec2(a.x + s * 0.82f, a.y + h * 0.22f), p.c(150, 240, 250), i);
}
void tick(const Look &p, ImVec2 a, ImVec2 b) {
    const float s = b.x - a.x, h = b.y - a.y;
    const ImVec2 m(a.x + s * 0.38f, a.y + h * 0.9f);
    p.dl->AddLine(ImVec2(a.x, a.y + h * 0.55f), m, p.c(90, 230, 240), 2 * p.px);
    p.dl->AddLine(m, ImVec2(b.x, a.y + h * 0.1f), p.c(90, 230, 240), 2 * p.px);
}
void padlock(const Look &p, ImVec2 a, ImVec2 b) {
    const ImU32 c = p.c(150, 140, 110, 0.7f);
    const float cx = (a.x + b.x) * 0.5f, cy = (a.y + b.y) * 0.5f, s = (b.y - a.y) * 0.5f;
    p.dl->AddRect(a, b, p.c(90, 95, 105, 0.6f), 0, 0, p.px);
    p.dl->AddRectFilled(ImVec2(cx - s * 0.45f, cy - s * 0.05f), ImVec2(cx + s * 0.45f, cy + s * 0.55f), c);
    p.dl->PathArcTo(ImVec2(cx, cy - s * 0.05f), s * 0.3f, 3.14159f, 6.28318f, 12);
    p.dl->PathStroke(c, 0, 1.6f * p.px);
}
void piece(const Look &p, uint32_t which, ImVec2 a, ImVec2 b, const char *title) {
    switch (which) {
    case WASM_PIECE_WINDOW: window(p, a, b, title); break;
    case WASM_PIECE_POPUP: popup(p, a, b, title); break;
    case WASM_PIECE_CURSOR: case WASM_PIECE_GRAB: cursor(p, a, b, which == WASM_PIECE_GRAB); break;
    case WASM_PIECE_BOX: case WASM_PIECE_CHECKED: check(p, a, b, which == WASM_PIECE_CHECKED); break;
    case WASM_PIECE_TICK: tick(p, a, b); break;
    case WASM_PIECE_PADLOCK: padlock(p, a, b); break;
    case WASM_PIECE_BUTTON: if (symbol(title[0]) >= 0) button_at(p, (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, b.y - a.y, symbol(title[0])); break;
    }
}

// The backdrop of the game's own pages over all of the picture: navy, a lighter middle, faint rings, the lines at the head and the foot.
void backdrop(const Look &p, float W, float H) {
    const float u = p.u, h = 720 * u, ry = p.y + 30 * u, foot = p.y + h - 34 * u, mid = p.x + 1280 * u * 0.58f;
    p.dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), p.c(12, 20, 38));
    p.dl->AddCircleFilled(ImVec2(W * 0.5f, p.y + h * 0.55f), h * 0.75f, p.c(22, 36, 62, 0.45f), 64);
    for (int i = 1; i <= 9; i++) p.dl->AddCircle(p.at(1280 * 0.62f, 720 * 0.52f), h * 0.11f * (float)i, p.c(120, 170, 220, 0.05f), 96, p.px);
    p.dl->AddLine(ImVec2(0, ry), ImVec2(mid, ry), p.c(150, 200, 235, 0.55f), p.px);
    p.dl->AddLine(ImVec2(mid, ry), ImVec2(mid + 26 * u, ry - 26 * u), p.c(150, 200, 235, 0.55f), p.px);
    p.dl->AddLine(ImVec2(mid + 26 * u, ry - 26 * u), ImVec2(W, ry - 26 * u), p.c(150, 200, 235, 0.3f), p.px);
    p.dl->AddLine(ImVec2(0, foot), ImVec2(W, foot), p.c(150, 200, 235, 0.25f), p.px);
}

// The bar of buttons at the foot: from the right, Minus at the left. right: the next one's right end.
void hint(const Look &p, uint32_t button, const char *word, float *right) {
    static const int sym[WASM_BUTTONS] = {SYM_A, SYM_B, SYM_X, SYM_Y, SYM_L, SYM_R, SYM_PLS, SYM_MNS, -1};
    const float u = p.u, fs = 15 * u, h = 21 * u, y = p.y + 703 * u, tw = width(p.f, fs, word);
    const float bw = sym[button] < 0 ? h : button_width(h, sym[button]);
    float x = button == WASM_BUTTON_MINUS ? p.x + 24 * u + bw + 6 * u : *right - tw;
    text(p, x, y - fs * 0.5f, fs, p.c(240, 246, 252), word);
    x -= 6 * u + bw * 0.5f;
    if (sym[button] >= 0) button_at(p, x, y, h, sym[button]);
    else {   // left and right
        p.dl->AddCircleFilled(ImVec2(x, y), h * 0.5f, p.c(230, 236, 244), 24);
        text(p, x, y - fs * 0.45f, fs * 0.85f, p.c(20, 26, 36), "<>", CENTER);
    }
    if (button != WASM_BUTTON_MINUS) *right = x - bw * 0.5f - 24 * u;
}

struct Place { float x, y, u; };
Place place(float W, float H) {   // the largest 1280 x 720 in the middle
    const float u = std::min(W / 1280.0f, H / 720.0f);
    return {(W - 1280 * u) * 0.5f, (H - 720 * u) * 0.5f, u};
}
struct { ImFont *f; float u; WasmPageName name; uint32_t bytes; } g_measure;   // bytes: measured in this frame
}  // namespace

void screen_page_begin(ImFont *font, float W, float H, WasmPageName name) { g_measure = {font, place(W, H).u, name, 0}; }

float screen_page_measure(void *, int what, const char *s, uint32_t len, float size, float w, float line) {
    static char str[WASM_PAGE_OUT];
    if (!g_measure.f || !(size >= (float)WASM_PAGE_SIZE_MIN && size <= (float)WASM_PAGE_SIZE_MAX) || wasm_page_text(s, len, g_measure.name, nullptr, str)) return 0;
    if ((g_measure.bytes += (uint32_t)strlen(str)) > WASM_PAGE_FILLED) return 0;
    const float u = g_measure.u;
    if (what == WASM_MEASURE_WIDTH) return width(g_measure.f, size * u, str) / u;
    if (!(w >= 0 && w <= (float)WASM_PAGE_REACH) || !(line >= 0 && line <= (float)WASM_PAGE_REACH)) return 0;
    return (float)para(g_measure.f, nullptr, 0, 0, size * u, 0, str, w * u, 0) * line;
}

void screen_page_draw(ImDrawList *dl, ImFont *font, const WasmPage *page, float W, float H, float alpha, uint64_t now_ms, WasmPageName name, ScreenPageLeftOut left_out) {
    static char str[WASM_PAGE_OUT], note[WASM_PAGE_OUT], buf[WASM_PAGE_OUT + 4];
    const Place at = place(W, H);
    const Look p = {dl, font, at.x, at.y, at.u, std::max(at.u, 1.0f), alpha, now_ms};
    const float u = p.u;
    float hints = p.x + 1256 * u;
    WasmPageFrame frame = {};
    note[0] = 0;
    backdrop(p, W, H);
    const ImVec2 page0 = p.at(0, 0), page1 = p.at(1280, 720);
    dl->PushClipRect(page0, page1, true);
    int clips = 0;
    for (int i = 0; i < page->n; i++) {
        const WasmPageShape &s = page->shapes[i];
        const float *v = s.v;
        if (const char *why = wasm_page_shape(&frame, &s, page->text, name, nullptr, str)) {
            left_out(why);
            continue;
        }
        const ImVec2 a = p.at(v[0], v[1]), b = p.at(v[0] + v[2], v[1] + v[3]);
        switch (s.what) {
        case WASM_PAGE_RECT:
            if (s.color & 255) dl->AddRectFilled(a, b, p.of(s.color));
            if (s.line & 255 && v[4] > 0) dl->AddRect(a, b, p.of(s.line), 0, 0, v[4] * u);
            break;
        case WASM_PAGE_LINE: dl->AddLine(a, p.at(v[2], v[3]), p.of(s.color), v[4] * u); break;
        case WASM_PAGE_CIRCLE:
            if (s.color & 255) dl->AddCircleFilled(a, v[2] * u, p.of(s.color));
            if (s.line & 255 && v[3] > 0) dl->AddCircle(a, v[2] * u, p.of(s.line), 0, v[3] * u);
            break;
        case WASM_PAGE_CLIP:   // one at a time, always inside the page
            if (clips) dl->PopClipRect(), clips = 0;
            if (v[2] > 0) dl->PushClipRect(a, b, true), clips = 1;
            break;
        case WASM_PAGE_PIECE: piece(p, s.style, a, b, str); break;
        case WASM_SHAPE_TEXT: case WASM_PAGE_FIT: {
            const float sz = v[2] * u;
            if (s.what == WASM_SHAPE_TEXT && v[3] != 0) { mod_box_turned(dl, s.style, sz, v[3], p.of(s.color), str, a, font); break; }
            const char *t = s.what == WASM_PAGE_FIT ? cut(font, sz, str, v[3] * u, buf) : str;
            text(p, a.x, s.style & WASM_TEXT_MIDDLE ? a.y - sz * 0.5f : a.y, sz, p.of(s.color), t, s.style & WASM_TEXT_RIGHT ? RIGHT : s.style & WASM_TEXT_CENTER ? CENTER : LEFT);
            break;
        }
        case WASM_PAGE_PARA: para(font, &p, a.x, a.y, v[2] * u, p.of(s.color), str, v[3] * u, v[4] * u); break;
        case WASM_PAGE_CRUMB: text(p, p.x + 14 * u, p.y + 8 * u, 15 * u, p.c(232, 240, 248), str); break;
        case WASM_PAGE_HINT: hint(p, s.style, str, &hints); break;
        case WASM_PAGE_NOTE: memcpy(note, str, sizeof note); break;
        default: {   // panel, quad, bar: as in a box, whose own colors know nothing of a page coming up
            const int from = dl->VtxBuffer.Size;
            mod_box_shape(dl, s.what, s.style, v, p.of(s.color), p.of(s.line), p.x, p.y, u, now_ms);
            for (int k = from; alpha < 1 && s.what == WASM_SHAPE_PANEL && k < dl->VtxBuffer.Size; k++) {
                ImU32 &c = dl->VtxBuffer[k].col;
                c = (c & ~IM_COL32_A_MASK) | (ImU32)((float)(c >> IM_COL32_A_SHIFT & 255) * alpha) << IM_COL32_A_SHIFT;
            }
            break;
        }
        }
    }
    if (clips) dl->PopClipRect();
    dl->PopClipRect();
    if (note[0]) {   // over all: a dark band, rose text
        const float y = p.y + 340 * u;
        dl->AddRectFilled(ImVec2(0, y), ImVec2(W, y + 40 * u), p.c(6, 8, 12, 0.85f));
        text(p, W * 0.5f, y + 10 * u, 17 * u, p.c(240, 140, 150), note, CENTER);
    }
}
