// The checks on what a wasm mod draws (wasm_draw.h).
#include "wasm_draw.h"
#include <string.h>

// False for NaN and the infinities too: every comparison with NaN is false.
static int within(float v, float lo, float hi) { return v >= lo && v <= hi; }
static int near_box(const float *v, int n) {
    for (int i = 0; i < n; i++)
        if (!within(v[i], -WASM_REACH, WASM_REACH)) return 0;
    return 1;
}

const char *wasm_draw_box(const WasmBox *b) {
    if (!b) return "no box asked for";
    if (b->anchor != WASM_ANCHOR_MINIMAP) return "a box at a place the game does not have";
    if (!within(b->w, 1, WASM_BOX_W) || !within(b->h, 1, WASM_BOX_H)) return "a box of a size the game does not allow";
    return NULL;
}

// Bytes of the character at s, 0 when it isn't one: cut short, overlong, a surrogate, past U+10FFFF, a control character, or
// one that turns the direction of the text around it.
size_t wasm_draw_character(const char *text, size_t n) {
    const unsigned char *s = (const unsigned char *)text;
    if (!n) return 0;
    if (s[0] < 0x80) return s[0] >= 0x20 && s[0] != 0x7f;
    const size_t len = s[0] >= 0xf0 ? 4 : s[0] >= 0xe0 ? 3 : 2;
    if (s[0] < 0xc2 || s[0] > 0xf4 || len > n) return 0;
    uint32_t c = s[0] & (0x7fu >> len);
    for (size_t i = 1; i < len; i++) {
        if ((s[i] & 0xc0) != 0x80) return 0;
        c = c << 6 | (s[i] & 0x3f);
    }
    if (c < 0xa0 || (len == 3 && c < 0x800) || (len == 4 && c < 0x10000) || (c >= 0xd800 && c < 0xe000) || c > 0x10ffff) return 0;
    if ((c >= 0x200e && c <= 0x200f) || (c >= 0x2028 && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069)) return 0;
    return len;
}

// n bytes at s after what is in out; 0 when they are no text or don't fit.
static int append(char *out, size_t *o, const char *s, size_t n) {
    for (size_t i = 0, k; i < n; i += k) {
        k = wasm_draw_character(s + i, n - i);
        if (!k || *o + k >= WASM_TEXT_OUT) return 0;
        memcpy(out + *o, s + i, k), *o += k;
    }
    out[*o] = 0;
    return 1;
}

static const char *fill_in(const WasmShape *s, WasmDrawName name, void *user, char *out) {
    size_t o = 0;
    out[0] = 0;
    if (s->len > WASM_MOD_TEXT) return "a text that is too long";
    for (size_t i = 0; i < s->len;) {
        const char *end = s->text[i] == '{' && name ? memchr(s->text + i, '}', s->len - i) : NULL;
        const char *word = NULL;
        size_t n = 1;
        if (end) {
            char id[WASM_MOD_TEXT];
            n = (size_t)(end - (s->text + i)) + 1;
            memcpy(id, s->text + i + 1, n - 2), id[n - 2] = 0;
            word = strlen(id) == n - 2 ? name(id, user) : NULL;
        } else {
            while (i + n < s->len && s->text[i + n] != '{') n++;
        }
        if (!append(out, &o, word ? word : s->text + i, word ? strlen(word) : n)) {
            out[0] = 0;
            return "a text that is not UTF-8, has control characters or is too long";
        }
        i += n;
    }
    return NULL;
}

static float least(float a, float b) { return a < b ? a : b; }
static float most(float a, float b) { return a > b ? a : b; }

// What a rectangle paints once it is cut at the bleed around the largest box: the overlay cuts at the mod's own box, which is
// no larger.
static float painted(float x0, float y0, float x1, float y1) {
    const float w = least(x1, WASM_BOX_W + WASM_BLEED) - most(x0, -WASM_BLEED), h = least(y1, WASM_BOX_H + WASM_BLEED) - most(y0, -WASM_BLEED);
    return w > 0 && h > 0 ? w * h : 0;
}

const char *wasm_draw_shape(WasmDrawFrame *f, const WasmShape *s, WasmDrawName name, void *user, char text[WASM_TEXT_OUT]) {
    static const int numbers[WASM_SHAPE_KINDS] = {5, 9, 4, 5};
    const float *v = s->v;
    text[0] = 0;
    if (s->what >= WASM_SHAPE_KINDS) return "a shape the game does not have";
    if (!near_box(v, numbers[s->what])) return "a number that is not one, or far outside the box";
    float area;
    if (s->what == WASM_SHAPE_QUAD) {
        if (s->style > WASM_QUAD_OPEN) return "a style the game does not have";
        if (!within(v[8], 0, WASM_LINE_MAX)) return "a line of a width the game does not draw";
        float lo[2] = {v[0], v[1]}, hi[2] = {v[0], v[1]};
        for (int i = 2; i < 8; i++) lo[i & 1] = least(lo[i & 1], v[i]), hi[i & 1] = most(hi[i & 1], v[i]);
        area = painted(lo[0] - v[8], lo[1] - v[8], hi[0] + v[8], hi[1] + v[8]);
    } else if (s->what == WASM_SHAPE_TEXT) {
        if (s->style >= WASM_TEXT_STYLES || (s->style & 3) == 3) return "a style the game does not have";
        if (!within(v[2], WASM_SIZE_MIN, WASM_SIZE_MAX)) return "a text of a size the game does not draw";
        const char *why = fill_in(s, name, user, text);
        if (why) return why;
        // its characters are at most about as wide as high
        area = least((float)strlen(text) * v[2] * v[2], painted(-WASM_REACH, -WASM_REACH, WASM_REACH, WASM_REACH));
    } else {
        if (!within(v[2], 0, WASM_BOX_W + 2 * WASM_BLEED) || !within(v[3], 0, WASM_BOX_H + 2 * WASM_BLEED)) return "a shape of a size the game does not draw";
        if (s->what == WASM_SHAPE_PANEL && s->style >= WASM_PANELS) return "a style the game does not have";
        if (s->what == WASM_SHAPE_PANEL && !within(v[4], 0, v[2])) return "a panel with more slant than width";
        if (s->what == WASM_SHAPE_BAR && !within(v[4], 0, 1)) return "a bar with a share outside 0 to 1";
        area = painted(v[0], v[1], v[0] + v[2], v[1] + v[3]);
        if (s->what == WASM_SHAPE_PANEL && s->style == WASM_PANEL_STARS) area *= 4;   // its nebula: circles over each other
    }
    if (f->area + area > (float)WASM_AREA * WASM_BOX_W * WASM_BOX_H) return "more painted than a frame allows";
    f->area += area;
    return NULL;
}
