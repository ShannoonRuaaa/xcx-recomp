// runtime/wasm_draw.c on its own, for tests/wasm_draw_test.py: what a wasm mod draws, with values a hostile one would send.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../runtime/wasm_draw.c"

static int fails;
#define CHECK(x) do { if (!(x)) fails++, printf("line %d: %s\n", __LINE__, #x); } while (0)

static const char *name(const char *n, void *user) {
    (void)user;
    static char longest[300];
    memset(longest, 'x', sizeof longest - 1);
    return !strcmp(n, "counter") ? "Cha\xc3\xaene" : !strcmp(n, "long") ? longest : !strcmp(n, "bad") ? "a\xff" : !strcmp(n, "") ? "empty" : NULL;
}
static char out[WASM_TEXT_OUT];
static const char *one(const WasmShape *s) {
    WasmDrawFrame f = {0};
    return wasm_draw_shape(&f, s, name, NULL, out);
}
static WasmShape text_of(const char *s, uint32_t n) {
    WasmShape k = {.what = WASM_SHAPE_TEXT, .v = {1, 2, 13, 0}, .len = n};
    memcpy(k.text, s, n < sizeof k.text ? n : sizeof k.text);
    return k;
}
#define TEXT(s) text_of(s, sizeof s - 1)

static uint32_t seed = 12345;
static uint32_t rnd(void) { return seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5; }

int main(void) {
    const float bad[] = {NAN, -NAN, INFINITY, -INFINITY, 1e30f, -1e30f, 1001, -1001, 3.4e38f};
    // the box
    CHECK(!wasm_draw_box(&(WasmBox){0, 240, 68}) && !wasm_draw_box(&(WasmBox){0, WASM_BOX_W, WASM_BOX_H}));
    CHECK(wasm_draw_box(NULL) && wasm_draw_box(&(WasmBox){1, 240, 68}) && wasm_draw_box(&(WasmBox){~0u, 240, 68}));
    CHECK(wasm_draw_box(&(WasmBox){0, 0, 68}) && wasm_draw_box(&(WasmBox){0, 240, -5}) && wasm_draw_box(&(WasmBox){0, WASM_BOX_W + 1, 68}));
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) CHECK(wasm_draw_box(&(WasmBox){0, bad[i], 68}) && wasm_draw_box(&(WasmBox){0, 240, bad[i]}));
    // every number of every shape, with every bad value
    const WasmShape good[] = {{.what = WASM_SHAPE_PANEL, .v = {128, 0, 112, 40, 10}}, {.what = WASM_SHAPE_QUAD, .v = {0, 40, 10, 0, 112, 0, 112, 40, 2}},
                              TEXT("Abc"), {.what = WASM_SHAPE_BAR, .v = {0, 43, 102, 3, 0.5f}}};
    const int numbers[] = {5, 9, 4, 5};
    for (int k = 0; k < WASM_SHAPE_KINDS; k++) {
        CHECK(!one(&good[k]));
        for (int i = 0; i < numbers[k]; i++)
            for (size_t j = 0; j < sizeof bad / sizeof *bad; j++) {
                WasmShape s = good[k];
                s.v[i] = bad[j];
                CHECK(one(&s));
            }
        WasmShape s = good[k];
        s.style = 0xffffffff;
        if (k != WASM_SHAPE_BAR) CHECK(one(&s));   // it has no style
    }
    for (uint32_t what = WASM_SHAPE_KINDS; what; what = what < 1000 ? what + 1 : what < 0x80000000u ? what * 2 : 0) CHECK(one(&(WasmShape){.what = what}));
    // sizes and shares
    WasmShape s = good[WASM_SHAPE_BAR];
    s.v[4] = 1.01f; CHECK(one(&s)); s.v[4] = -0.01f; CHECK(one(&s)); s.v[4] = 0; CHECK(!one(&s)); s.v[4] = 1; CHECK(!one(&s));
    s.v[2] = -1; CHECK(one(&s)); s.v[2] = 500; CHECK(one(&s));
    s = good[WASM_SHAPE_PANEL]; s.v[4] = 113; CHECK(one(&s));
    s = good[WASM_SHAPE_QUAD]; s.v[8] = 9; CHECK(one(&s)); s.v[8] = -1; CHECK(one(&s));
    s = TEXT("a"); s.v[2] = 5; CHECK(one(&s)); s.v[2] = 61; CHECK(one(&s)); s.v[2] = 0; CHECK(one(&s));
    s = TEXT("a"); s.style = WASM_TEXT_CENTER | WASM_TEXT_RIGHT; CHECK(one(&s)); s.style = WASM_TEXT_STYLES; CHECK(one(&s));
    s.style = WASM_TEXT_RIGHT | WASM_TEXT_MIDDLE; CHECK(!one(&s)); s.style |= WASM_TEXT_NUMERALS; CHECK(!one(&s));
    // texts
    s = TEXT(""); CHECK(!one(&s) && !*out);
    s = TEXT("{counter} +5%"); CHECK(!one(&s) && !strcmp(out, "Cha\xc3\xaene +5%"));
    s = TEXT("a{counter}{counter}"); CHECK(!one(&s) && !strcmp(out, "aCha\xc3\xaene" "Cha\xc3\xaene"));
    s = TEXT("{none} {counter"); CHECK(!one(&s) && !strcmp(out, "{none} {counter"));
    s = TEXT("{}{"); CHECK(!one(&s) && !strcmp(out, "empty{"));
    s = TEXT("{coun\0er}"); CHECK(one(&s) && !*out);
    s = TEXT("{long}"); CHECK(one(&s) && !*out);
    s = TEXT("{bad}"); CHECK(one(&s) && !*out);
    s = TEXT("\xe3\x81\x82 \xf0\x9f\x98\x80"); CHECK(!one(&s));
    const char *const broken[] = {"\xff", "a\x80", "\xc3", "\xc3(", "\xc0\xaf", "\xc1\x81", "\xe0\x80\x80", "\xe0\x9f\xbf", "\xed\xa0\x80", "\xf0\x80\x80\x80", "\xf0\x8f\xbf\xbf",
                                  "\xf4\x90\x80\x80", "\xf5\x80\x80\x80", "\xe3\x81", "\xf0\x9f\x98", "a\nb", "a\tb", "\x1b[31m", "\x7f", "\xc2\x85", "\xe2\x80\xae", "\xe2\x80\xa8", "\xe2\x81\xa6"};
    for (size_t i = 0; i < sizeof broken / sizeof *broken; i++) { s = text_of(broken[i], (uint32_t)strlen(broken[i])); CHECK(one(&s) && !*out); }
    s = TEXT("a\0b"); CHECK(one(&s));
    char full[64]; memset(full, 'a', 64);
    s = text_of(full, 64); CHECK(!one(&s) && strlen(out) == 64);
    s.len = 65; CHECK(one(&s)); s.len = 0xffffffff; CHECK(one(&s));
    full[63] = (char)0xe3; s = text_of(full, 64); CHECK(one(&s));   // cut in a character
    char braces[64]; memset(braces, '{', 64);
    s = text_of(braces, 64); CHECK(!one(&s) && strlen(out) == 64);
    // painting: small shapes are not in the way, 64 of the largest are
    WasmDrawFrame f = {0};
    int drawn = 0;
    for (int i = 0; i < WASM_MOD_SHAPES; i++) drawn += !wasm_draw_shape(&f, &good[i % WASM_SHAPE_KINDS], name, NULL, out);
    CHECK(drawn == WASM_MOD_SHAPES);
    f = (WasmDrawFrame){0}, drawn = 0;
    for (int i = 0; i < WASM_MOD_SHAPES; i++) drawn += !wasm_draw_shape(&f, &(WasmShape){.what = WASM_SHAPE_QUAD, .v = {-1000, -1000, 1000, -1000, 1000, 1000, -1000, 1000, 0}}, name, NULL, out);
    CHECK(drawn >= 4 && drawn <= WASM_AREA);
    // anything at all: what is let through is in the ranges the overlay counts on
    static const float nice[] = {0, 1, -1, 13, 40, 112, 0.5f, 320, 180, 999.5f, -999.5f};
    int through = 0;
    for (int i = 0; i < 3000000; i++) {
        WasmShape r;
        for (size_t k = 0; k < sizeof r / 4; k++) { const uint32_t v = rnd(); memcpy((char *)&r + 4 * k, &v, 4); }
        if (rnd() & 7) r.what %= WASM_SHAPE_KINDS;
        if (rnd() & 7) r.style &= 15;
        if (rnd() & 7) r.len %= 65;
        if (rnd() & 7) for (int k = 0; k < 9; k++) r.v[k] = nice[rnd() % 11];
        if (rnd() & 1) for (int k = 0; k < 64; k++) r.text[k] = "{}counterlongbad \xc3\xae"[(uint8_t)r.text[k] % 19];
        f = (WasmDrawFrame){0};
        memset(out, 'z', sizeof out);
        const char *why = wasm_draw_shape(&f, &r, name, NULL, out);
        const char *end = memchr(out, 0, sizeof out);
        if (!end) { CHECK(!"a text without an end"); break; }
        for (size_t at = 0, k; out[at]; at += k)
            if (!(k = wasm_draw_character((const char *)out + at, (size_t)(end - out) - at))) { CHECK(!"a text that is none"); break; }
        if (why) continue;
        through++;
        int fine = r.what < WASM_SHAPE_KINDS && f.area >= 0 && f.area <= (float)WASM_AREA * WASM_BOX_W * WASM_BOX_H;
        for (int k = 0; fine && k < numbers[r.what]; k++) fine = fabsf(r.v[k]) <= WASM_REACH;
        if (!fine) { CHECK(!"let through out of range"); break; }
    }
    CHECK(through > 50000);   // enough of them were good
    printf("%d fails, %d of 3000000 random shapes let through\n", fails, through);
    return fails != 0;
}
