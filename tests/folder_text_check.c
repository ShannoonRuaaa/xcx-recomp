// runtime/folder_text.c, folder_json.c and tutorials_mod.c for tests/folder_text_test.py, on real files and with the text
// tables of the game made up at the address the game keeps them.
//   folder_text_check ours <mods dir> <Switch language code> <id>   one of our folders: prints what its tutorial says, before
//                                                                  and after the game's words can be read, and its texts in
//                                                                  three menu languages, for the test to compare
//   folder_text_check rest <empty dir>                              everything else, on files written there
// The features' text lists, ui_text.c and the platform files are linked. Prints "ok" last and exits 0.
#include <stdarg.h>
#include <stdio.h>
#ifdef _WIN32
#include <windows.h>
#else   // (_GNU_SOURCE: folder_text_test.py gives it to every file it builds)
#include <sys/mman.h>
#endif
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
// What is freed is wiped at once, so reading it afterwards fails here, whatever the C library leaves in it.
static void wiped_free(void *p) {
#ifdef _WIN32
    if (p) memset(p, 0xdd, _msize(p));
#else
    if (p) memset(p, 0xdd, malloc_usable_size(p));
#endif
    __asm__ volatile("" : : "r"(p) : "memory");   // or the compiler drops the wipe, as nothing reads it before the free
    free(p);
}
#define free wiped_free
#include "../runtime/folder_json.c"
#include "../runtime/folder_text.c"
#include "../runtime/tutorials_mod.c"
#include "feats.h"
#define Set ModSet   // one file with folder_text.c
#define sets mod_sets
#define lock mod_lock
#include "../runtime/mod_texts.c"
#undef Set
#undef sets
#undef lock

const char rt_game_name[] = "2.0.0";
static const char *root = "", *game_code = "en-US", *menu = "en";
static unsigned cfg_v = 1;
const char *romfs_mods_dir(void) { return root; }
const char *ov_language(void) { return __atomic_load_n(&game_code, __ATOMIC_RELAXED); }
const char *menu_lang(void) { return __atomic_load_n(&menu, __ATOMIC_RELAXED); }
unsigned cfg_version(void) { return cfg_v; }
const char *cfg_value(const char *name) { (void)name; return ""; }   // ui_text.c
void rt_mods_shutdown(void) {}                                       // plat_exit

static int fails;
#define WANT(x, ...) do { if (!(x)) fails++, printf("line %d: %s: ", __LINE__, #x), printf("" __VA_ARGS__), puts(""); } while (0)

static char logged[1 << 16];
void rt_log(const char *fmt, ...) {
    const size_t n = strlen(logged);
    va_list a;
    va_start(a, fmt);
    vsnprintf(logged + n, sizeof logged - n - 2, fmt, a);
    va_end(a);
    strcat(logged, "\n");
}
static int times(const char *what) {
    int n = 0;
    for (const char *p = logged; (p = strstr(p, what)); p++) n++;
    return n;
}

static const Tutorial *added;
static int nadded, npics;
static char pic_name[16][41];
static size_t pic_size[16];
void tutorials_add(const Tutorial *t) { added = t, nadded++; }
void tutorials_picture(const char *name, const unsigned char *jpeg, size_t n) {
    WANT(jpeg[0] == 0xff && strlen(name) <= 40);
    snprintf(pic_name[npics], 41, "%s", name), pic_size[npics++] = n;
}

// ---- the game's tables
#define LISTS 0x7002705c80ull
static uint8_t *mem;   // the page of the lists, and room after them
static size_t mem_at = 0x2000;
static void map_game(void) {
    const uint64_t at = 0x7002700000ull;
#ifdef _WIN32
    mem = VirtualAlloc((void *)at, 0x20000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    mem = mmap((void *)at, 0x20000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
#endif
    if ((uint64_t)(uintptr_t)mem != at) puts("the game's addresses are taken"), exit(2);
    mem += 0x10000;
}
static void put32(uint64_t at, uint32_t v) { memcpy((void *)(uintptr_t)at, &v, 4); }
static void put64(uint64_t at, uint64_t v) { memcpy((void *)(uintptr_t)at, &v, 8); }
static uint64_t take(size_t n) {
    const uint64_t at = (uint64_t)(uintptr_t)mem + mem_at;
    mem_at += (n + 15) & ~(size_t)15;
    return at;
}
// A table of 3 columns (id, a number, the text) and two rows more than the words need; words[] with this hash hold theirs,
// the others "?".
typedef struct { uint32_t table, row; const char *text; } TableWord;
static uint64_t text_table(uint32_t hash, const TableWord *w, int n) {
    enum { CO = 48, RO = 64, LEN = 10 };
    uint32_t lo = ~0u, hi = 0, sl = 16;
    for (int i = 0; i < n; i++)
        if (w[i].table == hash) lo = w[i].row < lo ? w[i].row : lo, hi = w[i].row > hi ? w[i].row : hi, sl += (uint32_t)strlen(w[i].text) + 1;
    const uint32_t rows = hi - lo + 4, first = lo - 2, so = RO + rows * LEN;
    const uint64_t t = take(so + sl);
    const uint32_t head[12] = {0x54414442, 0x3004, 3, rows, first, 0, CO, 0, RO, LEN, so, sl};
    memcpy((void *)(uintptr_t)t, head, sizeof head);
    static const uint8_t cols[9] = {9, 0, 0, 2, 4, 0, 7, 8, 0};   // type, u16 name
    memcpy((void *)(uintptr_t)(t + CO), cols, 9);
    put32(t + so, 1), put32(t + so + 4, 2), put32(t + so + 8, 0xDBAF43F0u), put32(t + so + 12, '?');
    for (uint32_t r = 0; r < rows; r++) put32(t + RO + (uint64_t)r * LEN + 6, 12);
    uint32_t at = 16;
    for (int i = 0; i < n; i++)
        if (w[i].table == hash) {
            strcpy((char *)(uintptr_t)(t + so + at), w[i].text);
            put32(t + RO + (uint64_t)(w[i].row - first) * LEN + 6, at), at += (uint32_t)strlen(w[i].text) + 1;
        }
    return t;
}
static void game_words_at(const TableWord *w, int n) {
    const uint64_t list = take(16), pairs = take(16 * (size_t)n);
    int np = 0;
    for (int i = 0; i < n; i++) {
        int seen = 0;
        for (int k = 0; k < i; k++) seen |= w[k].table == w[i].table;
        if (!seen) put32(pairs + 16 * (uint64_t)np, w[i].table), put64(pairs + 16 * (uint64_t)np++ + 8, text_table(w[i].table, w, n));
    }
    put64(list, pairs), put64(list + 8, pairs + 16 * (uint64_t)np);
    put64(LISTS + 16 + 8, list), put64(LISTS + 16, 1);
}
static void game_tables(const char *nla, const char *travel) {
    game_words_at((TableWord[]){{0x4801B5D9, 205, nla}, {0xA72ADBD0, 254, travel}}, 2);
}

// ---- our folders: printed as <what>\x1f<text>\x1e, for the test, which reads the same files itself
static FolderTexts *const ours_texts[] = {&feats_texts, &feats_row_text};
static void say(const char *what, const char *k, const char *text) { printf("%s%s\x1f%s\x1e", what, k, text ? text : "(none)"); }

static void ours(const char *id) {
    WANT(tutorials_from_mod(id, 0) == 1 && !nadded && npics > 0, "%s", logged);
    const int pics = npics;
    WANT(tutorials_from_mod(id, 1) == 1 && tutorials_from_mod(id, 1) == 1 && nadded == 1 && npics == pics);
    if (!added) return;
    WANT(!strcmp(added->owner, id) && added->npages == pics);
    say("tutorial", "", added->id);
    for (int with_tables = 0; with_tables < 2; with_tables++) {   // before the game has loaded its text, and after
        // markup and an outer space, as the game's rows have them
        static const TableWord words[] = {{0x4801B5D9, 205, "Word of NLA"}, {0xA72ADBD0, 254, "[ST:space ]Word of travel "}, {0xA72ADBD0, 147, "Word of awards"}};
        if (with_tables) game_words_at(words, 3);
        for (int i = 0; i <= added->npages; i++) {
            char k[8];
            snprintf(k, sizeof k, " %d", i);
            say(with_tables ? "words" : "english", k, added->tr(i ? added->page[i - 1].text : added->title));
        }
    }
    static const char *const menus[] = {"en", "zh-Hans", "de"};
    for (size_t t = 0; t < sizeof ours_texts / sizeof *ours_texts; t++)
        for (int k = 0; k < 3 && !strcmp(ours_texts[t]->mod, id); k++) {
            menu = menus[k], cfg_v++;
            WANT(!folder_texts_load(ours_texts[t]), "%s", logged);
            folder_texts_poll();
            for (int i = 0; i < ours_texts[t]->n; i++) {
                char name[80];
                const int row = ours_texts[t]->language == FOLDER_TEXT_GAME;
                snprintf(name, sizeof name, " %s %s", row ? "game" : menu, ours_texts[t]->use[i].name);
                say("text", name, folder_text(ours_texts[t], i));
            }
        }
    WANT(!strstr(logged, "left out") && !strstr(logged, "not used") && !strstr(logged, "can't"), "%s", logged);
}

// ---- made-up folders
static void file(const char *rel, const char *s) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", root, rel);
    char *cut = strrchr(path, '/');
    *cut = 0, plat_file_mkdir_p(path), *cut = '/';
    WANT(plat_file_write(path, s, strlen(s)), "%s", path);
}
static void texts_file(const char *mod, const char *lang, const char *members) {
    static char s[600 * 1024];
    char rel[128];
    snprintf(rel, sizeof rel, "%s/text/%s.json", mod, lang);
    snprintf(s, sizeof s, "{\"format\": 1, \"texts\": {%s}}", members);
    file(rel, s);
}

// A word's name is capitals, digits and '_', so a word can't stand where a conversion is: "{%s}" with a word "%s" had the right
// conversions before its words were filled in and one fewer after.
static void word_names(void) {
    static const FolderTextUse use[] = {{"a", "%s %d"}, {"b", "%d"}, {"c", "%d"}};
    static FolderTexts t = {"words", FOLDER_TEXT_MENU, use, 3, NULL};
    texts_file("words", "en", "\"a\": \"{%s} x%d\", \"b\": \"{A_1} x%d\", \"c\": \"{low} x%d\"");
#define W(name) "\"" name "\": {\"table\": \"00000001\", \"row\": 205, \"en\": \"word\"}"
    file("words/text/words.json", "{\"format\": 1, \"words\": {" W("%s") "," W("A_1") "," W("low") "," W("") "," W("A23456789012345678901234567890123") "}}");
    WANT(folder_texts_load(&t) == 0);
    WANT(!strcmp(folder_text(&t, 0), "{%s} x%d"), "%s", folder_text(&t, 0));   // as it is: both conversions there
    WANT(!strcmp(folder_text(&t, 1), "word x%d") && !strcmp(folder_text(&t, 2), "{low} x%d"));
    WANT(times("words.json: {%s}") == 1 && times("words.json: {low}") == 1 && times("words.json: {A2345") == 1, "%s", logged);
}

// The words are in the language of the start: the first list may load after the player picked another.
static void words_of_the_start(void) {
    folder_texts_start();
    game_code = "ja";
    WANT(!strcmp(lang_of_words(), "en"), "%s", lang_of_words());
    game_code = "en-US";
}

static void every_fallback(void) {
    static const FolderTextUse use[] = {{"a", "%d %s"}, {"b", ""}, {"c", NULL}, {NULL, NULL}, {"gone", "%d"}, {"n", "%d"}, {"w", "%d"}, {"star", "%d"}};
    enum { N = sizeof use / sizeof *use };
    static FolderTexts t = {"m", FOLDER_TEXT_MENU, use, N, NULL};
    texts_file("m", "en", "\"a\": \"x%d of %s, 5%%\", \"b\": \"100%%\", \"c\": \"5% {BTN_A}{BTN_Y}{BTN_PLUS}{BTN_MINUS} {NOPE}\", \"n\": \"x%n\","
                          "\"w\": \"{PCT} x%d\", \"star\": \"%*d\", \"unused\": \"x\"");
    texts_file("m", "fr", "\"a\": \"%s x%d\", \"b\": \"50%\", \"c\": \"fr\\u00e9 \\ud83d\\ude00\\n\"");
    texts_file("m", "de", "\"a\": \"de %d %s\", \"b\": \"a\\u0002\", \"c\": \"\\ud83d\"");
    texts_file("m", "it", "\"a\": \"it %d %s\"} , \"x\": {");   // two commas' worth of nonsense stays valid JSON
    file("m/text/words.json", "{\"format\": 1, \"words\": {\"PCT\": {\"table\": \"4801B5D9\", \"row\": 205, \"en\": \"9% word\"}, \"BAD\": {\"row\": 1}}}");
    WANT(!strcmp(folder_text(&t, 0), "a") && folder_texts_version() == 0);
    WANT(folder_texts_load(&t) == 3, "%d", folder_texts_load(&t));   // gone, n, star
    WANT(folder_texts_load(&t) == 3 && folder_texts_version() == 1);
    const char *en_a = folder_text(&t, 0);
    WANT(!strcmp(en_a, "x%d of %s, 5%%") && !strcmp(folder_text(&t, 1), "100%%"));
    WANT(!strcmp(folder_text(&t, 2), "5% \001\002\003\004 {NOPE}") && !strcmp(folder_text(&t, 3), ""));
    WANT(!strcmp(folder_text(&t, 4), "gone") && !strcmp(folder_text(&t, 5), "n") && !strcmp(folder_text(&t, 7), "star"));
    WANT(!strcmp(folder_text(&t, 6), "9%% word x%d"), "%s", folder_text(&t, 6));   // a word's % in a format
    WANT(!strcmp(folder_text(&t, N), "") && !strcmp(folder_text(&t, -1), "") && !strcmp(folder_text(NULL, 0), ""));

    menu = "fr", cfg_v++, folder_texts_poll();
    WANT(!strcmp(folder_text(&t, 0), en_a) && !strcmp(folder_text(&t, 1), "100%%"));   // other conversions, a lone %
    WANT(!strcmp(folder_text(&t, 2), "fr\xc3\xa9 \xf0\x9f\x98\x80\n"));
    WANT(!folder_text_in(&t, "fr", 0) && !folder_text_in(&t, "fr", 4) && !strcmp(folder_text_in(&t, "de", 0), "de %d %s"));
    WANT(!folder_text_in(&t, "../en", 0) && !folder_text_in(&t, "xx", 0) && !folder_text_in(&t, NULL, 0) && !folder_text_in(&t, "en", N));
    menu = "de", cfg_v++, folder_texts_poll();
    WANT(!strcmp(folder_text(&t, 0), "de %d %s") && !strcmp(folder_text(&t, 1), "100%%") && !strncmp(folder_text(&t, 2), "5%", 2));
    const uint32_t v = folder_texts_version();
    cfg_v++, folder_texts_poll(), folder_texts_poll();
    WANT(folder_texts_version() == v);   // another setting changed
    menu = "en", cfg_v++, folder_texts_poll();
    WANT(folder_text(&t, 0) == en_a);    // the same array again, nothing read
    menu = "nl", cfg_v++, folder_texts_poll();
    WANT(folder_text(&t, 0) == en_a);    // a menu language the folders don't have
    WANT(times("no text \"gone\"") == 1 && times("not in fr, English") == 1 && times("{BAD}") >= 1 && times("{NOPE}") >= 1, "%s", logged);

    // the game's words come later: read by the poll, in texts of the game's language only
    menu = "en", cfg_v++, folder_texts_poll();
    game_tables("50% NLA", "Travel");
    for (int i = 0; i < 40 && folder_text(&t, 0) == en_a && strncmp(folder_text(&t, 6), "50", 2); i++) plat_sleep_ms(20), folder_texts_poll();
    WANT(!strcmp(folder_text(&t, 6), "50%% NLA x%d"), "%s", folder_text(&t, 6));
    WANT(!strcmp(en_a, "x%d of %s, 5%%"));   // what was given out is still there
    game_code = "ja", cfg_v++, folder_texts_poll();   // the menu's change of the game's language: the loaded words stay English
    WANT(!strcmp(folder_text(&t, 6), "50%% NLA x%d"));
    game_code = "en-US", menu = "fr", cfg_v++, folder_texts_poll();
    WANT(!strcmp(folder_text(&t, 6), "9%% word x%d"), "%s", folder_text(&t, 6));
    menu = "en", cfg_v++;
}

static void broken_files(void) {
    static char big[300 * 1024], deep[400], many[200 * 1024];
    memset(big, ' ', sizeof big - 1), memcpy(big, "{\"format\": 1, \"texts\": {\"a\": \"x\"}}", sizeof "{\"format\": 1, \"texts\": {\"a\": \"x\"}}" - 1);
    memset(deep, '[', 100), memset(deep + 100, ']', 100);
    char nested[512];
    snprintf(nested, sizeof nested, "{\"format\": 1, \"more\": %s, \"texts\": {\"a\": \"x\"}}", deep);
    size_t n = (size_t)sprintf(many, "{\"format\": 1, \"texts\": {\"a\": \"x\"");
    for (int i = 0; i < 5000; i++) n += (size_t)sprintf(many + n, ",\"t%d\": \"x\"", i);
    sprintf(many + n, "}}");
    const char *const bad[] = {big, nested, many, "", "{", "[]", "null", "{\"format\": 1, \"texts\": {\"a\": \"x\"}", "{\"format\": 1, \"texts\": {\"a\": \"x\"}} x",
        "{\"format\": 2, \"texts\": {\"a\": \"x\"}}", "{\"texts\": {\"a\": \"x\"}}", "{\"format\": 1, \"texts\": {\"a\": \"x\",}}",
        "{\"format\": 1, \"texts\": {\"a\" \"x\"}}", "{\"format\": 1, \"texts\": {\"a\": \"x}}", "{\"format\": 1, \"texts\": {\"a\": \"\\q\"}}",
        "{\"format\": 1, \"texts\": {\"a\": \"\\u12\"}}", "{\"format\": 1, \"texts\": {\"a\": \"x\ny\"}}", "{\"format\": 1, \"texts\": {\"a\": 5}}",
        "{\"format\": 1, \"texts\": {\"a\": null}}", "{\"format\": 1, \"texts\": [\"a\"]}", "{\"format\": 1, \"texts\": {\"a\": \"\xff\"}}", "{\"format\": 1, \"texts\": {\"a\": \"\"}}",
        "{\"format\": 1, \"texts\": {\"a\": \"\\u0000\"}}"};
    static const FolderTextUse use[] = {{"a", NULL}};
    static FolderTexts t[64];
    static char id[64][8];
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        char rel[64];
        snprintf(id[i], sizeof id[i], "bad%d", (int)i);
        snprintf(rel, sizeof rel, "%s/text/en.json", id[i]);
        file(rel, bad[i]);
        t[i] = (FolderTexts){id[i], FOLDER_TEXT_GAME, use, 1, NULL};
        WANT(folder_texts_load(&t[i]) == 1 && !strcmp(folder_text(&t[i], 0), "a"), "%d: %.60s", (int)i, bad[i]);
    }
    static FolderTexts none = {"no-such-folder", FOLDER_TEXT_ROWS, use, 1, NULL};
    WANT(folder_texts_load(&none) == 1 && !folder_text_in(&none, "en", 0));
    static char longer[3000];   // one text too long: that one alone is missing
    memset(longer, 'x', sizeof longer - 1);
    static char members[4000];
    snprintf(members, sizeof members, "\"a\": \"%s\", \"b\": \"fine\"", longer);
    texts_file("long", "en", members);
    static const FolderTextUse two[] = {{"a", NULL}, {"b", NULL}};
    static FolderTexts l = {"long", FOLDER_TEXT_GAME, two, 2, NULL};
    WANT(folder_texts_load(&l) == 1 && !strcmp(folder_text(&l, 1), "fine"));
}

// ---- tutorials
static void jpeg(const char *rel, int w, int h, int marker) {   // marker + 0x100: cut off before its end
    const uint8_t d[] = {0xff, 0xd8, 0xff, 0xe0, 0, 4, 1, 1, 0xff, (uint8_t)marker, 0, 11, 8, (uint8_t)(h >> 8), (uint8_t)h, (uint8_t)(w >> 8), (uint8_t)w, 1, 1, 0x11, 1, 0xff, 0xd9};
    char path[1024];
    file(rel, "x");
    snprintf(path, sizeof path, "%s/%s", root, rel);
    WANT(plat_file_write(path, d, sizeof d - (marker > 0xff)));
}
static void manifest(const char *mod, const char *tutorial) {
    char rel[64], s[4096];
    snprintf(rel, sizeof rel, "%s/mod.json", mod);
    snprintf(s, sizeof s, "{\"id\": \"%s\", \"card\": {\"points\": [\"a\", 1.5, true]}%s%s}\n", mod, tutorial ? ", \"tutorial\": " : "", tutorial ? tutorial : "");
    file(rel, s);
}
static void tutorials(void) {
    nadded = npics = 0;
    char text[1200], x[600];
    memset(x, 'x', 505), x[505] = 0;
    snprintf(text, sizeof text, "\"title\": \"T\", \"one\": \"50%% {BTN_A} {BTN_Y} {BTN_PLUS} {BTN_MINUS}\", \"cut\": \"%s\\u00e9\\u00e9\\u00e9\\u00e9\"", x);
    texts_file("tut", "en", text);
    texts_file("tut", "fr", "\"title\": \"Tf\"");
    jpeg("tut/tutorial/1.jpg", 704, 400, 0xc0), jpeg("tut/tutorial/small.jpg", 700, 400, 0xc0), jpeg("tut/tutorial/prog.jpg", 704, 400, 0xc2);
    jpeg("tut/outside.jpg", 704, 400, 0xc0), jpeg("tut/tutorial/half.jpg", 704, 400, 0x1c0);
#define P(pic, text) "{\"picture\": \"" pic "\", \"text\": \"" text "\"}"
    manifest("tut", "{\"id\": \"tut\", \"tab\": \"menu\", \"title\": \"title\", \"more\": [1, {}], \"pages\": [" P("tutorial/1.jpg", "one") ","
             P("tutorial/1.jpg", "gone") "," P("tutorial/none.jpg", "cut") "," P("tutorial/small.jpg", "one") "," P("tutorial/prog.jpg", "one") "," P("tutorial/half.jpg", "one") ","
             P("outside.jpg", "one") "," P("tutorial/../outside.jpg", "one") ", 5]}");
    WANT(tutorials_from_mod("tut", 1) == 1 && nadded == 1 && added->npages == 7 && added->category == TUTORIAL_MENU, "%s", logged);
    WANT(npics == 1 && added->page[0].picture && !strcmp(added->page[0].picture, pic_name[0]));
    for (int i = 1; i < 7; i++) WANT(!added->page[i].picture);
    WANT(!strcmp(added->tr(added->page[0].text), "50% [ST:icon p1=a ] [ST:icon p1=y ] [ST:icon p1=pls ] [ST:icon p1=mns ]"));
    const char *cut = added->tr(added->page[1].text);
    WANT(strlen(cut) == 511 && !memcmp(cut + 505, "\xc3\xa9\xc3\xa9\xc3\xa9", 6));   // a character whole
    WANT(!strcmp(added->tr(added->title), "T") && !added->tr("title"));
    game_code = "fr-CA", cfg_v++, folder_texts_poll();
    WANT(!strcmp(added->tr(added->title), "Tf") && !strncmp(added->tr(added->page[0].text), "50%", 3));
    game_code = "en-US", cfg_v++;

    static const char *const none[] = {NULL, "5", "{}", "{\"id\": \"A B\", \"tab\": \"menu\", \"title\": \"title\", \"pages\": [" P("", "one") "]}",
        "{\"id\": \"t\", \"tab\": \"other\", \"title\": \"title\", \"pages\": [" P("", "one") "]}",
        "{\"id\": \"t\", \"tab\": \"menu\", \"title\": \"title\", \"pages\": []}",
        "{\"id\": \"t\", \"tab\": \"menu\", \"title\": \"title\", \"pages\": [" P("", "gone") "]}",
        "{\"id\": \"t\", \"tab\": \"menu\", \"title\": \"title\", \"pages\": [" P("", "one") "]"};   // the last: mod.json broken
    static char id[8][8];
    for (int i = 0; i < 8; i++) {
        snprintf(id[i], sizeof id[i], "none%d", i);
        texts_file(id[i], "en", "\"title\": \"T\", \"one\": \"1\"");
        manifest(id[i], none[i]);
        WANT(!tutorials_from_mod(id[i], 1) && !tutorials_from_mod(id[i], 1) && times(id[i]) >= 1, "%d", i);
    }
    WANT(nadded == 1 && !tutorials_from_mod("no-such-folder", 1) && !tutorials_from_mod(NULL, 1));
    texts_file("nine", "en", "\"title\": \"T\", \"one\": \"1\"");
#define P1 P("", "one")
    manifest("nine", "{\"id\": \"nine\", \"tab\": \"field\", \"title\": \"title\", \"pages\": [" P1 "," P1 "," P1 "," P1 "," P1 "," P1 "," P1 "," P1 "," P1 "]}");
    WANT(tutorials_from_mod("nine", 1) == 1 && added->npages == 8);

    // a player's mod: its id is its own whatever it says, its texts and pictures come from its folder
    int at_start = -1;
    texts_file("Theirs", "en", "\"title\": \"The\\u202Eirs\", \"one\": \"1\"");   // the mark that turns text around is taken out
    manifest("Theirs", "{\"id\": \"kill_chain\", \"opens\": \"start\", \"tab\": \"fields\", \"title\": \"title\", \"pages\": [" P1 "]}");
    const int before = nadded, loaded = nmods;
    for (int i = 0; i < 3; i++) WANT(!tutorials_from_folder("Theirs", "their.mod", &at_start));
    WANT(times("Theirs: no tutorial: no such \"tab\"") == 1 && nadded == before, "said once: %s", logged);
    manifest("Theirs", "{\"id\": \"kill_chain\", \"opens\": \"start\", \"tab\": \"field\", \"title\": \"title\", \"pages\": [" P1 "]}");
    for (int i = 0; i < 2; i++) WANT(tutorials_from_folder("Theirs", "their.mod", &at_start) && at_start == 1, "mended: %s", logged);
    WANT(nadded == before + 1 && nmods == loaded + 1 && !strcmp(added->id, "mod.their.mod") && !strcmp(added->owner, "their.mod") &&
         !strcmp(added->folder, "Theirs") && !strcmp(added->tr(added->title), "Theirs"));
    manifest("Later", "{\"opens\": \"soon\", \"tab\": \"field\", \"title\": \"title\", \"pages\": [" P1 "]}");
    texts_file("Later", "en", "\"title\": \"T\", \"one\": \"1\"");
    WANT(tutorials_from_folder("Later", "later", &at_start) && !at_start && times("not \"soon\"") == 1, "%s", logged);
}

// The pages for the mod catalog's own viewer: nothing registered, the menu's language, the same names refused.
static void views(void) {
    const int adds = nadded, pics = npics;
    TutorialView v;
    menu = "en", cfg_v++, folder_texts_poll();
    WANT(tutorial_view("tut", &v) == 7 && !strcmp(tutorial_view_text(&v, -1), "T"));
    WANT(!strcmp(tutorial_view_text(&v, 0), "50% \001 \002 \003 \004") && !strcmp(v.picture[0], "tutorial/1.jpg"));
    WANT(strlen(tutorial_view_text(&v, 1)) > 511 && !strcmp(v.picture[1], "tutorial/none.jpg"));   // gone: left out; the viewer sees that the file is
    WANT(!v.picture[5][0] && !v.picture[6][0] && !strcmp(tutorial_view_text(&v, 6), tutorial_view_text(&v, 0)));   // outside the folder
    TutorialView again;
    WANT(tutorial_view("tut", &again) == 7 && again.texts == v.texts);   // its texts are kept
    menu = "fr", cfg_v++, folder_texts_poll();
    WANT(!strcmp(tutorial_view_text(&v, -1), "Tf") && !strncmp(tutorial_view_text(&v, 0), "50%", 3));
    menu = "en", cfg_v++, folder_texts_poll();
    WANT(tutorial_view("nine", &v) == 8 && !v.picture[0][0]);
    static const char *const none[] = {"none0", "none1", "none2", "none5", "none6", "none7", "no-such-folder", "", NULL};
    for (size_t i = 0; i < sizeof none / sizeof *none; i++) WANT(!tutorial_view(none[i], &v) && !v.npages, "%d", (int)i);
    manifest("tut", "{\"id\": \"tut\", \"tab\": \"menu\", \"title\": \"gone\", \"pages\": [" P("tutorial/1.jpg", "title") "]}");   // an update
    WANT(tutorial_view("tut", &v) == 1 && !strcmp(tutorial_view_text(&v, 0), "T") && !tutorial_view_text(&v, -1));
    WANT(nadded == adds && npics == pics);
}

// ---- readers while the language changes
static const FolderTextUse race_use[] = {{"a", "%d"}, {"b", "%d"}};
static FolderTexts race = {"race", FOLDER_TEXT_MENU, race_use, 2, NULL};
static int stop, wrong, reads;
static void reader(void *arg) {   // arg: the English text, given out before the language ever changed; it stays good
    const char *held = arg;
    while (!__atomic_load_n(&stop, __ATOMIC_ACQUIRE)) {
        const char *s = folder_text(&race, 0), *in = folder_text_in(&race, "it", 1);
        char out[32];
        snprintf(out, sizeof out, s, 7);
        if (strcmp(out, "en 7") && strcmp(out, "de 7") && strcmp(out, "it 7")) __atomic_add_fetch(&wrong, 1, __ATOMIC_RELAXED);
        if (strcmp(held, "en %d") || !in || strcmp(in, "it b %d")) __atomic_add_fetch(&wrong, 1, __ATOMIC_RELAXED);
        __atomic_add_fetch(&reads, 1, __ATOMIC_RELAXED);
    }
}
static void two_readers(void) {
    static const char *const langs[] = {"en", "de", "it"};
    for (int i = 0; i < 3; i++) {
        char s[64];
        snprintf(s, sizeof s, "\"a\": \"%s %%d\", \"b\": \"%s b %%d\"", langs[i], langs[i]);
        texts_file("race", langs[i], s);
    }
    folder_texts_load(&race);
    // (taken here: a reader may start only after the first changes below)
    void *held = (void *)(uintptr_t)folder_text(&race, 0);
    PlatThread *t[2] = {plat_thread_new(reader, held, "reader 1"), plat_thread_new(reader, held, "reader 2")};
    // a second, and on until both counts are over 1000: the lock is not fair, and this loop takes it right back
    const uint64_t end = plat_now_ms() + 1000, last = end + 29000;
    int changes = 0;
    while (plat_now_ms() < end || ((__atomic_load_n(&reads, __ATOMIC_RELAXED) <= 1000 || changes <= 1000) && plat_now_ms() < last))
        __atomic_store_n(&menu, langs[++changes % 3], __ATOMIC_RELAXED), cfg_v++, folder_texts_poll();
    __atomic_store_n(&stop, 1, __ATOMIC_RELEASE);
    plat_thread_join(t[0]), plat_thread_join(t[1]);
    WANT(!wrong && reads > 1000 && changes > 1000, "%d wrong of %d reads, %d changes", wrong, reads, changes);
}

// Any mod's texts by their names, read from its file (runtime/mod_texts.c)
static void by_their_names(void) {
    const char *was = game_code;
    char mod[16];
    game_code = "en-US", cfg_v++, folder_texts_poll();
    WANT(mod_texts_load("no-texts") == 0 && !mod_texts_get("no-texts", "a") && !mod_texts_get("never", "a"));
    texts_file("named", "en", "\"b\": \"Bee\", \"a\": \"%d of %d\", \"bad\": 3");
    texts_file("named", "de", "\"b\": \"Biene\"");
    const uint32_t before = mod_texts_version();
    WANT(mod_texts_load("named") == 3 && mod_texts_version() != before);
    const char *bee = mod_texts_get("named", "b");
    WANT(bee && !strcmp(bee, "Bee") && !strcmp(mod_texts_get("named", "a"), "%d of %d"));
    WANT(!mod_texts_get("named", "c") && !mod_texts_get("named", "bad"), "a name without a text that can be used");
    game_code = "de", cfg_v++, folder_texts_poll();
    WANT(!strcmp(mod_texts_get("named", "b"), "Biene") && !strcmp(mod_texts_get("named", "a"), "%d of %d"), "what German lacks is English");
    game_code = "en-US", cfg_v++, folder_texts_poll();
    // read again only when the files are others; what was given out stays good
    const uint32_t same = mod_texts_version();
    WANT(mod_texts_load("named") == 3 && mod_texts_version() == same);
    texts_file("named", "en", "\"b\": \"Wasp\", \"new\": \"New\"");
    WANT(mod_texts_load("named") == 2 && mod_texts_version() != same && !strcmp(mod_texts_get("named", "b"), "Wasp") && !strcmp(mod_texts_get("named", "new"), "New"));
    WANT(!mod_texts_get("named", "a") && !strcmp(bee, "Bee"));
    // every text of every folder, once
    int all = 0;
    while (mod_texts_each(all)) all++;
    WANT(all == 2, "%d", all);
    // more names than a folder may have, and more folders
    char *many = calloc(1, 40000);
    for (int i = 0, at = 0; i < MOD_TEXTS_NAMES + 5; i++) at += sprintf(many + at, "%s\"n%d\": \"%d\"", i ? ", " : "", i, i);
    texts_file("many", "en", many), free(many), logged[0] = 0;
    WANT(mod_texts_load("many") == MOD_TEXTS_NAMES && times("5 names left out") == 1 && mod_texts_get("many", "n1023") && !mod_texts_get("many", "n1024"));
    for (int i = 0; i < MOD_TEXTS_MODS; i++) {
        snprintf(mod, sizeof mod, "m%d", i);
        texts_file(mod, "en", "\"a\": \"A\"");
        WANT(mod_texts_load(mod) == (i < MOD_TEXTS_MODS - 3), "%s", mod);   // three were there
    }
    WANT(times("16 folders at most") == 3 && !mod_texts_get("m15", "a") && mod_texts_get("m12", "a"));
    game_code = was, cfg_v++, folder_texts_poll();
}

int main(int argc, char **argv) {
    if (argc < 3 || (strcmp(argv[1], "rest") && argc < 5)) return 2;
    root = argv[2];
    map_game();
    if (!strcmp(argv[1], "ours")) game_code = argv[3], ours(argv[4]);
    else words_of_the_start(), every_fallback(), word_names(), broken_files(), tutorials(), views(), by_their_names(), two_readers();
    puts(fails ? "FAIL" : "ok");
    return fails != 0;
}
