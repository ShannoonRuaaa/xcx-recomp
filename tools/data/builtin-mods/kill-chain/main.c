// Kill Chain's counter under the mini-map, and its break. The counting and the chests' bonus are rules in mod.json.
#include "mod_api.h"
static const struct { uint32_t from, bonus; } LEVELS[] = {{0, 0}, {5, 5}, {10, 10}, {20, 15}, {35, 20}};
enum { N = sizeof LEVELS / sizeof *LEVELS };
typedef struct { uint32_t kind, count, level_ms; } Chain;

static uint32_t level_of(uint32_t n) {
    uint32_t l = 0;
    while (l + 1 < N && n >= LEVELS[l + 1].from) l++;
    return l;
}
static char *put(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *num(char *p, uint32_t v) {
    char d[10];
    int n = 0;
    do d[n++] = (char)('0' + v % 10); while (v /= 10);
    while (n) *p++ = d[--n];
    return p;
}

// ---- The counter
static const uint32_t TIER[N] = {0xe8f6ff00, 0x46a8e900, 0xac972a00, 0xda5ce300, 0xe1784800};   // the item rarity colors
enum { W = 240, H = 68, BREAK_MS = 750 };   // the box; the counter sits at its right end, the level-up line reaches left
static const float BW = 112, BH = 40, SLANT = 10, L = W - 112;

static uint32_t fade(uint32_t rgb, float a) { return (rgb & 0xffffff00) | (uint32_t)a; }   // a: 0 to 255
static uint32_t rgb(float r, float g, float b) { return (uint32_t)r << 24 | (uint32_t)g << 16 | (uint32_t)b << 8; }
static float part(uint32_t color, int i) { return (float)(color >> (24 - 8 * i) & 255); }

static float sine(float x) {
    x *= 0.15915494f, x -= __builtin_floorf(x + 0.5f);                          // turns, -0.5 to 0.5
    const float y = 8 * x - 16 * x * __builtin_fabsf(x);                        // a parabola, then its error taken off
    return y * (0.775f + 0.225f * __builtin_fabsf(y));
}
static float cosine(float x) { return sine(x + 1.5707963f); }
static float power(float x, float p) {   // for x in 0 to 1
    if (x <= 0) return 0;
    union { float f; uint32_t u; } v = {x};
    const float e = (float)((int)(v.u >> 23) - 127);
    v.u = (v.u & 0x7fffff) | 0x3f800000;
    const float z = (v.f - 1) / (v.f + 1), z2 = z * z;
    const float t = p * (e + 2.8853900f * z * (1 + z2 * (0.33333333f + z2 * (0.2f + z2 * 0.14285714f))));   // p * log2 x
    if (t < -60) return 0;
    const float w = __builtin_floorf(t), g = (t - w) * 0.69314718f;
    v.u = (uint32_t)((int)w + 127) << 23;
    return v.f * (1 + g * (1 + g * (0.5f + g * (0.16666667f + g * (0.041666667f + g * (0.0083333333f + g * 0.0013888889f))))));
}

static void counter(const Chain *s, uint32_t ms) {
    static float lit;   // from frame to frame: this instance is the drawing's own
    static uint32_t lit_at;
    const uint32_t l = level_of(s->count), color = TIER[l] | 255;
    const int top = l == N - 1;
    panel(top ? PANEL_STARS : PANEL_DARK, L, 0, BW, BH, SLANT);
    // lit while the target would add to the chain, in and out over 0.15 s
    const uint32_t gap = ms - lit_at;
    const float step = lit_at && gap < 250 ? (float)gap / 150 : 1, to = target() == s->kind ? 1 : 0;
    lit_at = ms;
    lit = lit < to ? (lit + step > 1 ? 1 : lit + step) : lit > to ? (lit - step < 0 ? 0 : lit - step) : lit;
    if (lit > 0) quad(L, BH, L + SLANT, 0, W, 0, W, BH, fade(color, 255 * lit * (top ? 0.22f : 0.30f)), fade(top ? 0xffe2c400 : color, 255 * lit), 2, 0);
    text_n("{counter}", 9, L + SLANT + 6, 4, 13, 0, 0x7edbe5ff, 0);
    char t[48];
    const uint32_t n = (uint32_t)(num(t, s->count) - t);
    if (top) text_n(t, n, W - 8 + 1.5f, BH / 2 + 1.5f, 30, 0, 0x000000aa, RIGHT | MIDDLE | NUMERALS);
    text_n(t, n, W - 8, BH / 2, 30, 0, top ? 0xffeee0ff : color, RIGHT | MIDDLE | NUMERALS);
    bar(L + SLANT, BH + 3, BW - SLANT, 3, top ? 1 : (float)(s->count - LEVELS[l].from) / (float)(LEVELS[l + 1].from - LEVELS[l].from), color);
    // for 4 s after a level is reached
    const int32_t past = (int32_t)(ms - s->level_ms);
    const float since = past > 0 ? (float)past / 1000 : 0;
    if (since < 4) {
        const float a = since > 3.5f ? (4 - since) / 0.5f : 1;
        const uint32_t m = (uint32_t)(put(num(put(t, "{level-up} +"), LEVELS[l].bonus), "%") - t);
        text_n(t, m, W + 1, BH + 11, 14, 0, fade(0, 150 * a), RIGHT);
        text_n(t, m, W, BH + 10, 14, 0, fade(color, 255 * a), RIGHT);
    }
}

// The break: the box flashes in its level's color, a crack runs through it and it falls apart in three slanted pieces that drift,
// tilt and fade, the number dimming on the right one. t: 0 to 1.
typedef struct { float x, y, ox, oy, sin, cos; } Turn;
static float tx(const Turn *r, float x, float y) { return r->x + r->ox + (x - r->x) * r->cos - (y - r->y) * r->sin; }
static float ty(const Turn *r, float x, float y) { return r->y + r->oy + (x - r->x) * r->sin + (y - r->y) * r->cos; }
static void turned(const Turn *r, const float p[8], uint32_t fill, uint32_t line, float width) {
    quad(tx(r, p[0], p[1]), ty(r, p[0], p[1]), tx(r, p[2], p[3]), ty(r, p[2], p[3]), tx(r, p[4], p[5]), ty(r, p[4], p[5]),
         tx(r, p[6], p[7]), ty(r, p[6], p[7]), fill, line, width, 0);
}
static void breaks(uint32_t count, float t) {
    const uint32_t l = level_of(count), color = TIER[l];
    const int top = l == N - 1;
    const float c1t = L + 0.33f * BW, c1b = L + 0.24f * BW, c2t = L + 0.55f * BW, c2b = L + 0.65f * BW;   // two cracks that lean apart
    const float piece[3][8] = {{L, BH, L + SLANT, 0, c1t, 0, c1b, BH}, {c1b, BH, c1t, 0, c2t, 0, c2b, BH}, {c2b, BH, c2t, 0, W, 0, W, BH}};
    const float apart = t < 0.08f ? 0 : 1 - power(1 - (t - 0.08f) / 0.92f, 2.2f), a = t < 0.3f ? 1 : 1 - (t - 0.3f) / 0.7f;
    static const float dx[3] = {-20, 2, 18}, dy[3] = {12, 18, 9}, tilt[3] = {-0.20f, 0.10f, 0.17f};
    for (int k = 0; k < 3; k++) {
        const float *p = piece[k], angle = tilt[k] * apart;
        const Turn r = {(p[0] + p[2] + p[4] + p[6]) / 4, (p[1] + p[3] + p[5] + p[7]) / 4, dx[k] * apart, dy[k] * apart, sine(angle), cosine(angle)};
        turned(&r, p, top ? fade(0x22100c00, 225 * a) : fade(0x0e111a00, 190 * a), 0, 0);
        for (int j = 0; top && j < 2; j++) {   // a star or two that keep twinkling
            const float x = r.x + (j ? 6 : -7), y = (j ? 0.72f : 0.28f) * BH, d = 0.8f;
            const float tw = 0.55f + 0.45f * sine(t * BREAK_MS / 1000 * 9 + (float)(k * 2 + j));
            turned(&r, (const float[8]){x - d, y - d, x + d, y - d, x + d, y + d, x - d, y + d}, fade(0xfff4e800, 255 * tw * a), 0, 0);
        }
        turned(&r, p, 0, fade(color, (top ? 230 : 200) * a), 1.2f);
        if (k < 2) continue;
        char s[12];
        const uint32_t n = (uint32_t)(num(s, count) - s), base = top ? 0xffeee000 : color;
        const float g = apart * 0.8f, x = W - 8, y = BH / 2;
        const uint32_t dim = rgb(part(base, 0) + (110 - part(base, 0)) * g, part(base, 1) + (116 - part(base, 1)) * g, part(base, 2) + (128 - part(base, 2)) * g);
        text_n(s, n, tx(&r, x + 1.5f, y + 1.5f), ty(&r, x + 1.5f, y + 1.5f), 30, angle, fade(0, 170 * a * a), RIGHT | MIDDLE | NUMERALS);
        text_n(s, n, tx(&r, x, y), ty(&r, x, y), 30, angle, fade(dim, 255 * a * a), RIGHT | MIDDLE | NUMERALS);
    }
    if (t < 0.7f) {   // shards thrown off at the cracks' ends
        static const float dir[6][2] = {{-0.6f, -1}, {0.4f, -1.1f}, {-0.3f, -1}, {0.8f, -0.9f}, {-0.7f, 1}, {0.6f, 1}};
        static const uint8_t second[6] = {0, 0, 1, 1, 0, 1};
        const float u = 1 - t / 0.7f, a2 = u * u;
        for (int j = 0; j < 6; j++) {
            const int up = dir[j][1] < 0;
            const float d = (float)(10 + 3 * j) * (1 - a2), s = 1.6f + (float)(j & 1);
            const float x = (second[j] ? (up ? c2t : c2b) : (up ? c1t : c1b)) + dir[j][0] * d, y = (up ? 0 : BH) + dir[j][1] * d;
            quad(x - s, y + s, x + s * 0.4f, y - s, x + s, y + s * 0.6f, x + s, y + s * 0.6f, fade(color, 240 * a2), 0, 0, 0);
        }
    }
    if (t < 0.22f) {   // the flash, a ring of it swelling out, and the white cracks the pieces part along
        const float f = t < 0.06f ? 1 : 1 - (t - 0.06f) / 0.16f, r = part(color, 0), g = part(color, 1), b = part(color, 2);
        quad(L, BH, L + SLANT, 0, W, 0, W, BH, fade(rgb(r + (255 - r) / 2, g + (255 - g) / 2, b + (255 - b) / 2), 225 * f), 0, 0, 0);
        const float mx = L + BW / 2, my = BH / 2, gx = 1 + (1 - f) * 8 / (BW / 2), gy = 1 + (1 - f) * 8 / my;
        quad(mx + (L - mx) * gx, my + my * gy, mx + (L + SLANT - mx) * gx, my - my * gy, mx + (W - mx) * gx, my - my * gy,
             mx + (W - mx) * gx, my + my * gy, 0, fade(color, 255 * f), 2, 0);
        for (int k = 0; k < 2; k++) {
            const float xt = k ? c2t : c1t, xb = k ? c2b : c1b;
            quad(xt, 0, xt + (xb - xt) * 0.35f + 3, BH * 0.35f, xt + (xb - xt) * 0.65f - 3, BH * 0.65f, xb, BH, 0, fade(0xffffff00, 255 * f), 1.6f, OPEN);
        }
    }
}

uint32_t MOD_EXPORT(draw)(uint32_t ms) {
    static uint32_t level, level_ms, breaks_seen, broke_ms, broke;   // what this instance saw at its last call
    const uint32_t count = value("chain"), l = level_of(count), b = value("breaks");
    if (l > level) level_ms = ms;
    level = l;
    if (b > breaks_seen) broke = value("broke"), broke_ms = ms;
    else if (b < breaks_seen) broke = 0;   // another save
    breaks_seen = b;
    const uint32_t past = ms - broke_ms;
    if (l) {
        const Chain c = {value("kind"), count, level_ms};
        broke = 0;
        box(UNDER_MINIMAP, W, H);
        counter(&c, ms);
        return 1;
    }
    if (!broke || past >= BREAK_MS) return broke = 0;
    box(UNDER_MINIMAP, W, H);
    breaks(broke, (float)past / BREAK_MS);
    return 1;
}
