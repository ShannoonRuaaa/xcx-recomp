// runtime/wasm_page.c on its own, for tests/wasm_page_test.py: what a mod's page may hold, with values a hostile one would send.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../runtime/wasm_draw.c"
#undef within
#define within page_within
#define least page_least
#define most page_most
#define painted page_painted
#include "../runtime/wasm_page.c"

static int fails;
#define CHECK(x) do { if (!(x)) fails++, printf("line %d: %s\n", __LINE__, #x); } while (0)

static const char *name(const char *n, void *user) {
    (void)user;
    static char longest[WASM_PAGE_OUT + 10];
    memset(longest, 'x', sizeof longest - 1);
    return !strcmp(n, "hero") ? "Cha\xc3\xaene" : !strcmp(n, "opens-at") ? "Opens at Lv. %d" : !strcmp(n, "two") ? "%s, then %-3.2s" : !strcmp(n, "half") ? "100%% of %s"
         : !strcmp(n, "long") ? longest : !strcmp(n, "bad") ? "a\xff" : !strcmp(n, "press") ? "Press \001" : !strcmp(n, "lines") ? "a\nb" : !strcmp(n, "raw") ? "50% off"
         : !strcmp(n, "self") ? "{self}" : NULL;
}
static char out[WASM_PAGE_OUT];
static const char *fill_of(const char *s) { return wasm_page_text(s, strlen(s), name, NULL, out) ? NULL : out; }
static int is(const char *s, const char *want) {
    const char *got = fill_of(s);
    const int ok = got && !strcmp(got, want);
    if (!ok) printf("%s: \"%s\", not \"%s\"\n", s, got ? got : "(refused)", want);
    return ok;
}
static const char *one(const WasmPageShape *s, const char *text) {
    WasmPageFrame f = {0};
    return wasm_page_shape(&f, s, text, name, NULL, out);
}
static uint32_t seed = 12345;
static uint32_t rnd(void) { return seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5; }

static const char *long_name(const char *name, void *user) {
    static char t[1001];
    (void)user;
    memset(t, 'l', 1000);
    return strcmp(name, "x") ? NULL : t;
}
// A short name can stand for a long text: what a frame's texts are with the names filled in has an end of its own.
static void filled(void) {
    WasmPageFrame f = {0};
    char out[WASM_PAGE_OUT];
    int n = 0;
    const WasmPageShape one = {.what = WASM_PAGE_NOTE, .len = 3};
    while (!wasm_page_shape(&f, &one, "{x}", long_name, NULL, out) && n < 1000) n++;
    CHECK(n == WASM_PAGE_FILLED / 1000);
    CHECK(strstr(wasm_page_shape(&f, &one, "{x}", long_name, NULL, out), "more text"));
    CHECK(!wasm_page_shape(&f, &one, "abc", long_name, NULL, out));   // a short one still fits
}

int main(void) {
    filled();
    // names, their parts, names in parts
    CHECK(is("plain", "plain") && is("", "") && is("{hero}!", "Cha\xc3\xaene!") && is("{opens-at|20}", "Opens at Lv. 20") && is("{two|a|bc}.", "a, then bc."));
    CHECK(is("{two|{hero}|{opens-at|7}}", "Cha\xc3\xaene, then Opens at Lv. 7") && is("{half|{hero}}", "100% of Cha\xc3\xaene"));
    CHECK(is("{raw}", "50% off") && is("{opens-at}", "Opens at Lv. %d") && is("{opens-at|}", "Opens at Lv. ") && is("{two|a}", "a, then "));
    CHECK(is("{button.a}{press}{button.minus}", "\001Press \001\004") && is("{lines}\nc", "a\nb\nc") && is("{self}", "{self}"));
    // what is no name stays as it is written
    CHECK(is("{nobody}", "{nobody}") && is("{nobody|{hero}}", "{nobody|{hero}}") && is("{", "{") && is("a}b", "a}b") && is("{{hero}", "{Cha\xc3\xaene") && is("{}", "{}") && is("{|}", "{|}"));
    CHECK(is("{two|1|2|3|4|5|6|7|8|9}", "{two|1|2|3|4|5|6|7|8|9}") && is("{button.z}", "{button.z}"));
    CHECK(!fill_of("{long}") && !out[0] && !fill_of("{bad}") && !fill_of("a\xff") && !fill_of("\001") && !fill_of("a\tb") && !fill_of("\xe2\x80\xae") && !fill_of("{two|\002|b}"));
    char many[WASM_PAGE_ONE + 2];
    memset(many, 'a', sizeof many - 1), many[sizeof many - 1] = 0;
    CHECK(!fill_of(many));
    many[WASM_PAGE_ONE] = 0;
    CHECK(fill_of(many));
    for (int i = 0; i < WASM_PAGE_ONE; i++) many[i] = "{two|"[i % 5];   // braces without end
    CHECK(fill_of(many));
    // every number of every shape, with every bad value
    const float bad[] = {NAN, -NAN, INFINITY, -INFINITY, 1e30f, -1e30f, 4001, -4001, 3.4e38f};
    static const WasmPageShape good[WASM_PAGE_KINDS] = {
        {.v = {1, 2, 112, 40, 10}}, {.v = {0, 40, 10, 0, 112, 0, 112, 40, 2}}, {.v = {1, 2, 13, 0}, .len = 3}, {.v = {0, 43, 102, 3, 0.5f}}, {.v = {1, 2, 3, 4, 1}}, {.v = {1, 2, 3, 4, 1}},
        {.v = {1, 2, 3, 1}}, {.v = {1, 2, 3, 4}}, {.v = {1, 2, 3, 4}, .len = 3}, {.v = {1, 2, 13, 40}, .len = 3}, {.v = {1, 2, 13, 40, 18}, .len = 3},
        {.len = 3}, {.len = 3}, {.len = 3}};
    static const int numbers[WASM_PAGE_KINDS] = {5, 9, 4, 5, 5, 5, 4, 4, 4, 4, 5, 0, 0, 0};
    for (uint32_t k = 0; k < WASM_PAGE_KINDS; k++) {
        WasmPageShape s = good[k];
        s.what = k;
        CHECK(!one(&s, "abc"));
        for (int i = 0; i < numbers[k]; i++)
            for (size_t j = 0; j < sizeof bad / sizeof *bad; j++) {
                WasmPageShape t = s;
                t.v[i] = bad[j];
                CHECK(one(&t, "abc"));
            }
        if (s.len) CHECK(one(&s, "a\xff ") && !out[0]);
        s.style = ~0u;
        if (k == WASM_SHAPE_PANEL || k == WASM_SHAPE_QUAD || k == WASM_SHAPE_TEXT || k == WASM_PAGE_FIT || k == WASM_PAGE_PIECE || k == WASM_PAGE_HINT) CHECK(one(&s, "abc"));
        s.style = WASM_TEXT_NUMERALS;   // a box's font: a page has it not
        if (k == WASM_SHAPE_TEXT || k == WASM_PAGE_FIT) CHECK(one(&s, "abc"));
    }
    for (uint32_t what = WASM_PAGE_KINDS; what; what = what < 1000 ? what + 1 : what < 0x80000000u ? what * 2 : 0) CHECK(one(&(WasmPageShape){.what = what}, ""));
    WasmPageShape s = {.what = WASM_PAGE_RECT, .v = {0, 0, -1, 5}};
    CHECK(one(&s, ""));
    s.v[2] = 5, s.v[4] = 41;
    CHECK(one(&s, ""));
    // what a frame may paint
    WasmPageFrame f = {0};
    int full = 0;
    s = (WasmPageShape){.what = WASM_PAGE_RECT, .v = {-100, -100, 4000, 4000}};
    while (full < 100 && !wasm_page_shape(&f, &s, "", name, NULL, out)) full++;
    CHECK(full == WASM_PAGE_AREA);
    // anything at all
    int through = 0;
    for (int i = 0; i < 2000000; i++) {
        WasmPageShape r;
        char text[24];
        for (size_t k = 0; k < sizeof r / 4; k++) ((uint32_t *)&r)[k] = rnd();
        r.what = rnd() % (WASM_PAGE_KINDS + 1), r.style = rnd() % 12, r.at = 0, r.len = rnd() % sizeof text;
        for (int k = 0; k < 9; k++) if (rnd() % 8) r.v[k] = (float)(rnd() % 1000) / 7;
        for (size_t k = 0; k < sizeof text; k++) text[k] = rnd() % 3 ? "{}|abhero%\n"[rnd() % 11] : (char)rnd();
        if (one(&r, text)) continue;
        through++;
        for (size_t at = 0, k; at < strlen(out); at += k)
            if (!(k = (unsigned char)out[at] == '\n' || (unsigned char)out[at] < WASM_CHARS ? 1 : wasm_draw_character(out + at, strlen(out) - at))) { CHECK(!"a text that is none"); break; }
    }
    printf("%d fails, %d of 2000000 random shapes let through\n", fails, through);
    return fails != 0 || through < 1000;
}
