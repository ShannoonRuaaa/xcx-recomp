// The checks on a mod's page (wasm_page.h).
#include "wasm_page.h"
#include "wasm_draw.h"
#include <string.h>

enum { NAME = 96, PARTS = 8, DEEP = 4 };   // a name's length, the parts one takes, names inside names

typedef struct {
    char *out;
    size_t n;
    WasmPageName name;
    void *user;
    const char *why;
} Fill;

static int put(Fill *f, const char *s, size_t n, int ours) {   // ours: from the game or a text it has looked through, so it may hold buttons
    static const char *const bad = "a text that is not UTF-8, has control characters or is too long";
    for (size_t i = 0, k; i < n; i += k) {
        const unsigned char c = (unsigned char)s[i];
        k = c == '\n' || (ours && c && c < WASM_CHARS) ? 1 : wasm_draw_character(s + i, n - i);
        if (!k || f->n + k >= WASM_PAGE_OUT) return f->why = bad, 0;
        memcpy(f->out + f->n, s + i, k), f->n += k;
    }
    return 1;
}

static size_t closing(const char *s, size_t n) {   // of the brace at s, 0 for none
    int deep = 0;
    for (size_t i = 0; i < n; i++)
        if (s[i] == '{') deep++;
        else if (s[i] == '}' && !--deep) return i;
    return 0;
}

static int button(const char *name) {
    static const char *const k[WASM_CHARS] = {[WASM_CHAR_A] = "a", [WASM_CHAR_B] = "b", [WASM_CHAR_X] = "x", [WASM_CHAR_Y] = "y",
        [WASM_CHAR_L] = "l", [WASM_CHAR_R] = "r", [WASM_CHAR_PLUS] = "plus", [WASM_CHAR_MINUS] = "minus"};
    for (int i = 1; !strncmp(name, "button.", 7) && i < WASM_CHARS; i++)
        if (!strcmp(name + 7, k[i])) return i;
    return 0;
}

// The end of the %s, %d or the like at s (a '%'), NULL when it is none.
static const char *conversion(const char *s) {
    s++;
    s += strspn(s, "-+ #0123456789.");
    s += strspn(s, "hlz");
    return *s && strchr("diuxXcsfeg", *s) ? s + 1 : NULL;
}

static int fill(Fill *f, const char *s, size_t n, int deep);

static int word(Fill *f, const char *s, size_t n, int deep) {   // what is between two braces: 1 put, 0 too long or bad, -1 no such name
    struct { const char *s; size_t n; } part[PARTS];
    int parts = 0, open = 0;
    size_t len = n;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '{') open++;
        else if (s[i] == '}') open--;
        else if (s[i] == '|' && !open) {
            if (len == n) len = i;
            else part[parts - 1].n = (size_t)(s + i - part[parts - 1].s);
            if (parts == PARTS) return -1;
            part[parts].s = s + i + 1, part[parts].n = n - i - 1, parts++;
        }
    }
    char id[NAME];
    if (!len || len >= sizeof id || memchr(s, 0, len)) return -1;
    memcpy(id, s, len), id[len] = 0;
    const char b[2] = {(char)button(id), 0};
    if (b[0]) return put(f, b, 1, 1);
    const char *t = f->name ? f->name(id, f->user) : NULL;
    if (!t) return -1;
    if (!parts) return put(f, t, strlen(t), 1);
    // its parts can name other texts, which would take the place of this one: it is kept meanwhile
    char text[WASM_PAGE_OUT];
    const size_t size = strlen(t);
    if (size >= sizeof text) return f->why = "a text that is too long", 0;
    memcpy(text, t, size + 1), t = text;
    for (int k = 0; *t;) {
        const char *end = *t == '%' ? conversion(t) : NULL;
        if (*t == '%' && t[1] == '%') {
            if (!put(f, "%", 1, 1)) return 0;
            t += 2;
        } else if (end) {
            if (k < parts && !fill(f, part[k].s, part[k].n, deep + 1)) return 0;
            k++, t = end;
        } else {
            const size_t run = 1 + strcspn(t + 1, "%");
            if (!put(f, t, run, 1)) return 0;
            t += run;
        }
    }
    return 1;
}

static int fill(Fill *f, const char *s, size_t n, int deep) {
    for (size_t i = 0; i < n;) {
        const size_t end = s[i] == '{' && deep < DEEP ? closing(s + i, n - i) : 0;
        if (end) {
            const int r = word(f, s + i + 1, end - 1, deep);
            if (!r) return 0;
            if (r > 0) { i += end + 1; continue; }
        }
        size_t run = end ? end + 1 : 1;   // a name there is none of stays as it was written
        while (i + run < n && s[i + run] != '{') run++;
        if (!put(f, s + i, run, 0)) return 0;
        i += run;
    }
    return 1;
}

const char *wasm_page_text(const char *s, size_t n, WasmPageName name, void *user, char out[WASM_PAGE_OUT]) {
    Fill f = {out, 0, name, user, NULL};
    out[0] = 0;
    if (n > WASM_PAGE_ONE) return "a text that is too long";
    if (!fill(&f, s, n, 0)) return out[0] = 0, f.why;
    out[f.n] = 0;
    return NULL;
}

// False for NaN and the infinities too: every comparison with NaN is false.
static int within(float v, float lo, float hi) { return v >= lo && v <= hi; }
static float least(float a, float b) { return a < b ? a : b; }
static float most(float a, float b) { return a > b ? a : b; }
static float painted(float x0, float y0, float x1, float y1) {   // of the page, which the overlay cuts at
    const float w = least(x1, WASM_PAGE_W) - most(x0, 0), h = least(y1, WASM_PAGE_H) - most(y0, 0);
    return w > 0 && h > 0 ? w * h : 0;
}

const char *wasm_page_shape(WasmPageFrame *f, const WasmPageShape *s, const char *text, WasmPageName name, void *user, char out[WASM_PAGE_OUT]) {
    // how many of v each has, and which of them (from, to) is a size: 0 or more
    static const struct { uint8_t n, from, to; } form[WASM_PAGE_KINDS] = {
        [WASM_SHAPE_PANEL] = {5, 2, 4}, [WASM_SHAPE_QUAD] = {9, 9, 9}, [WASM_SHAPE_TEXT] = {4, 4, 4}, [WASM_SHAPE_BAR] = {5, 2, 4},
        [WASM_PAGE_RECT] = {5, 2, 4}, [WASM_PAGE_LINE] = {5, 5, 5}, [WASM_PAGE_CIRCLE] = {4, 2, 3}, [WASM_PAGE_CLIP] = {4, 2, 4},
        [WASM_PAGE_PIECE] = {4, 2, 4}, [WASM_PAGE_FIT] = {4, 3, 4}, [WASM_PAGE_PARA] = {5, 3, 5}};
    static const uint8_t line_at[WASM_PAGE_KINDS] = {[WASM_SHAPE_QUAD] = 8, [WASM_PAGE_RECT] = 4, [WASM_PAGE_LINE] = 4, [WASM_PAGE_CIRCLE] = 3};
    const float *v = s->v;
    out[0] = 0;
    if (s->what >= WASM_PAGE_KINDS) return "a shape the game does not have";
    for (int i = 0; i < form[s->what].n; i++)
        if (!within(v[i], i >= form[s->what].from && i < form[s->what].to ? 0 : -WASM_PAGE_REACH, WASM_PAGE_REACH)) return "a number that is not one, or far outside the page";
    const float line = line_at[s->what] ? v[line_at[s->what]] : 0;
    if (!within(line, 0, WASM_PAGE_LINE_MAX)) return "a line of a width the game does not draw";
    if (s->len) {
        const char *why = wasm_page_text(text + s->at, s->len, name, user, out);
        if (why) return why;
        const uint32_t bytes = (uint32_t)strlen(out);
        if (bytes > WASM_PAGE_FILLED - f->bytes) return "more text than a frame allows, with the names filled in";
        f->bytes += bytes;
    }
    float area = painted(v[0], v[1], v[0] + v[2], v[1] + v[3]);   // most have x y w h
    switch (s->what) {
    case WASM_SHAPE_QUAD: {
        if (s->style > WASM_QUAD_OPEN) return "a style the game does not have";
        float lo[2] = {v[0], v[1]}, hi[2] = {v[0], v[1]};
        for (int i = 2; i < 8; i++) lo[i & 1] = least(lo[i & 1], v[i]), hi[i & 1] = most(hi[i & 1], v[i]);
        area = painted(lo[0] - line, lo[1] - line, hi[0] + line, hi[1] + line);
        break;
    }
    case WASM_SHAPE_TEXT: case WASM_PAGE_FIT: case WASM_PAGE_PARA:
        if (s->what != WASM_PAGE_PARA && (s->style >= WASM_TEXT_NUMERALS || (s->style & 3) == 3)) return "a style the game does not have";
        if (!within(v[2], WASM_PAGE_SIZE_MIN, WASM_PAGE_SIZE_MAX)) return "a text of a size the game does not draw";
        area = least((float)strlen(out) * v[2] * v[2], (float)WASM_PAGE_W * WASM_PAGE_H);   // its characters are at most about as wide as high
        break;
    case WASM_SHAPE_PANEL:
        if (s->style >= WASM_PANELS) return "a style the game does not have";
        if (!within(v[4], 0, v[2])) return "a panel with more slant than width";
        if (s->style == WASM_PANEL_STARS) area *= 4;   // its nebula: circles over each other
        break;
    case WASM_SHAPE_BAR: if (!within(v[4], 0, 1)) return "a bar with a share outside 0 to 1"; break;
    case WASM_PAGE_RECT: area = painted(v[0] - line, v[1] - line, v[0] + v[2] + line, v[1] + v[3] + line); break;
    case WASM_PAGE_LINE: area = 2 * (WASM_PAGE_W + WASM_PAGE_H) * line; break;
    case WASM_PAGE_CIRCLE: area = painted(v[0] - v[2] - line, v[1] - v[2] - line, v[0] + v[2] + line, v[1] + v[2] + line); break;
    case WASM_PAGE_PIECE: if (s->style >= WASM_PIECES) return "a piece the game does not have"; break;
    case WASM_PAGE_HINT: if (s->style >= WASM_BUTTONS) return "a button the game does not have"; area = 0; break;
    case WASM_PAGE_CLIP: case WASM_PAGE_CRUMB: case WASM_PAGE_NOTE: area = 0; break;
    }
    if (f->area + area > (float)WASM_PAGE_AREA * WASM_PAGE_W * WASM_PAGE_H) return "more painted than a frame allows";
    f->area += area;
    return NULL;
}
