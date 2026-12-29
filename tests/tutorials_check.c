// runtime/tutorials.c on its own, for tests/tutorials_test.py. The game's memory is a buffer of the test's: the three
// lists of (hash, table) pairs, the game data's New Tips Screen byte and the window manager's pointer. The three tip
// tables are made here in the game's table layout (BDAT version 4: a header, the columns, the index from a row's id
// to its place, the rows, the strings), with made-up rows. Checked, in this order:
// - tables that aren't laid out as expected are refused before anything is written;
// - with no tutorial, nothing changes and no file is written;
// - the pictures: names and limits, written at boot, a write that fails, a file an earlier run left, the paths served;
// - with one, two and three tutorials: the longer copies (old rows, index and strings intact, our rows after them with
//   the right cells and references, pictures that can't be served left out), made by the first mark question, again
//   when the game loads a table anew (also one with more rows of its own) or a tutorial joins later;
// - what tutorials_add refuses;
// - the shown and read marks answered for our rows only, and written only when they change;
// - the first-time opening with the player's settings and a save still loading, every register a hook keeps across the
//   game's call, Gameplay Tips on our row;
// - another build than 2.0.0 does nothing;
// - a rebuild that fails gives the game its own tables back.
// No game files. Prints "ok" and exits 0.
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *game;   // the game's memory, from main+0 to past the table lists
#define TUTORIALS_MAIN ((uint64_t)(uintptr_t)game)
#define rt_game_name (*test_game)   // the build's name, which the test changes
#include "../runtime/tutorials.c"

static const char v200[] = "2.0.0", v121[] = "1.2.1";
const char (*test_game)[] = &v200;
static int sets, fails, tips_on = 1, state_on = 1, current = 1, write_ok = 1, claim_calls, owners;
static int (*claim)(const char *key);

#define CHECK(x, ...) do { if (!(x)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

static char last_log[256];
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_log, sizeof last_log, fmt, ap);
    va_end(ap);
}
int cfg_bool(const char *name) { return strcmp(name, "XCX_TUTORIALS") ? 0 : tips_on; }
void *mem_kernel_alloc(uint64_t size, uint64_t align) {
    (void)align;
    return calloc(1, (size_t)size);   // calloc's 16 is all the copies need
}
void mem_kernel_free(void *p, uint64_t size) { (void)size; free(p); }
void romfs_mods_claim_also(int (*claims)(const char *key)) { claim = claims, claim_calls++; }

// ---- the mod state: a few (owner, name, value)
static struct { char owner[32], name[96]; uint32_t v; } kept[16];
static int nkept;
int mod_state_on(void) { return state_on; }
int mod_state_current(void) { return current; }
static const char *off = "";   // the mod that is off
int mod_state_owner_on(const char *owner) { return strcmp(owner, off) != 0; }
void mod_state_owner(const char *id) { (void)id; owners++; }
int mod_state_value(const char *owner, const char *name, uint32_t *v) {
    for (int i = 0; i < nkept && state_on; i++)
        if (!strcmp(kept[i].owner, owner) && !strcmp(kept[i].name, name)) return *v = kept[i].v, 1;
    return 0;
}
void mod_state_set_value(const char *owner, const char *name, uint32_t v) {
    sets++;
    if (!state_on) return;
    int i = 0;
    while (i < nkept && (strcmp(kept[i].owner, owner) || strcmp(kept[i].name, name))) i++;
    if (i == nkept) nkept++, snprintf(kept[i].owner, sizeof kept[i].owner, "%s", owner),
                    snprintf(kept[i].name, sizeof kept[i].name, "%s", name);
    kept[i].v = v;
}
static uint32_t kept_value(const char *owner, const char *name) {
    uint32_t v = 0;
    mod_state_value(owner, name, &v);
    return v;
}

// ---- the game's calls: the window manager
static uint64_t last_fn, last_arg, opens, calls;
static int tip_up;
uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    va_list ap;
    va_start(ap, n);
    uint64_t manager = va_arg(ap, uint64_t), arg = va_arg(ap, uint64_t);
    va_end(ap);
    CHECK(n == 2 && manager == LD64(UI_MANAGER), "a call to the game without the manager");
    for (int i = 0; i < 19; i++) c->x[i] = 0xdead;   // the game's code changes the caller-saved registers
    for (int i = 0; i < 32; i++) c->v[i] = 0xdead;
    c->x[30] = 0xdead, c->nzcv = 0x60000000;
    calls++, last_fn = fn, last_arg = arg;
    if (fn == F_TIP_OPEN) opens++, tip_up = 1;
    if (fn == F_TIP_ENDED) return !tip_up;
    if (fn == F_LIST_UP) return 1;
    return 0;
}

// ---- the profile and its files
static RtConfig config = {.profile = "prof"};
const RtConfig *rt_config(void) { return &config; }
static struct { char path[1100]; uint8_t data[4096]; size_t n; } files[8];
static int nfiles, writes;
static int file_at(const char *path) {
    for (int i = 0; i < nfiles; i++)
        if (!strcmp(files[i].path, path)) return i;
    return -1;
}
void plat_file_mkdir_p(const char *path) { (void)path; }
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    int i = file_at(path);
    if (i < 0) return NULL;
    uint8_t *b = malloc(files[i].n + 1);
    memcpy(b, files[i].data, files[i].n), b[files[i].n] = 0, *size = files[i].n;
    return b;
}
int plat_file_write_atomic(const char *path, const void *data, size_t n) {
    writes++;
    if (!write_ok || strstr(path, "pic_bad") || n > sizeof files[0].data) return 0;   // pic_bad's folder is read-only
    int i = file_at(path);
    if (i < 0) i = nfiles++, snprintf(files[i].path, sizeof files[i].path, "%s", path);
    memcpy(files[i].data, data, n), files[i].n = n;
    return 1;
}

// ---- tables in the game's layout
static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static void wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

typedef struct { uint8_t type; uint32_t name; } Col;
enum { MAX_STR = 512 };
// A table of rc rows from base: cell (r, c) is value(r, c) (a string's text for type 7). Row ids 0x1000 * (r + 1).
static uint8_t *table(const Col *cols, int cc, uint32_t rc, uint32_t base, uint32_t (*value)(uint32_t r, int c),
                      const char *(*text)(uint32_t r, int c)) {
    uint32_t rl = 0;
    for (int c = 0; c < cc; c++) rl += (uint32_t)cell_size(cols[c].type);
    uint32_t co = 48, ho = (co + 3 * (uint32_t)cc + 3) & ~3u, ro = ho + 8 * rc, so = ro + rc * rl;
    uint8_t *t = calloc(1, so + MAX_STR);
    memcpy(t, "BDAT", 4);
    uint32_t h[12] = {0, 0x3004, (uint32_t)cc, rc, base, 0, co, ho, ro, rl, so, 0};
    uint32_t end = 1;   // the strings: a 0 first, then the columns' name hashes, then the string cells
    for (int c = 0; c < cc; c++) {
        t[co + 3 * c] = cols[c].type;
        uint16_t nm = (uint16_t)end;
        memcpy(t + co + 3 * c + 1, &nm, 2);
        wr32(t + so + end, cols[c].name);
        end += 4;
    }
    for (uint32_t r = 0; r < rc; r++) {
        wr32(t + ho + 8 * r, 0x1000 * (r + 1)), wr32(t + ho + 8 * r + 4, r);
        uint8_t *row = t + ro + r * rl;
        for (int c = 0; c < cc; c++) {
            uint32_t v = c ? value(r, c) : 0x1000 * (r + 1);
            if (cols[c].type == 7) {
                const char *s = text(r, c);
                memcpy(t + so + end, s, strlen(s) + 1);
                v = end, end += (uint32_t)strlen(s) + 1;
            }
            memcpy(row, &v, (size_t)cell_size(cols[c].type));
            row += cell_size(cols[c].type);
        }
    }
    h[11] = end;
    memcpy(t + 4, &h[1], 44);
    return t;
}

// A cell of a table by row number (base + place) and column name; a string's text in *s.
static int cell(uint64_t t, uint32_t row, uint32_t name, uint32_t *v, const char **s) {
    const uint8_t *in = (const uint8_t *)(uintptr_t)t;
    uint32_t cc = rd32(in + 8), base = rd32(in + 16), co = rd32(in + 24), ro = rd32(in + 32), rl = rd32(in + 36),
             so = rd32(in + 40), off = 0;
    for (uint32_t c = 0; c < cc; c++) {
        uint16_t nm;
        memcpy(&nm, in + co + 3 * c + 1, 2);
        uint8_t ty = in[co + 3 * c];
        if (rd32(in + so + nm) == name) {
            *v = 0;
            memcpy(v, in + ro + (row - base) * rl + off, (size_t)cell_size(ty));
            if (s) *s = ty == 7 ? (const char *)in + so + *v : NULL;
            return 1;
        }
        off += (uint32_t)cell_size(ty);
    }
    return 0;
}
static uint32_t num(uint64_t t, uint32_t row, uint32_t name) {
    uint32_t v = 0xffffffff;
    cell(t, row, name, &v, NULL);
    return v;
}
static const char *str(uint64_t t, uint32_t row, uint32_t name) {
    uint32_t v;
    const char *s = NULL;
    return cell(t, row, name, &v, &s) ? s : "(no column)";
}
static uint32_t rows_of(uint64_t t) { return rd32((const uint8_t *)(uintptr_t)t + 12); }

// Every row reachable through the index by its id, the index sorted, and the first rows as in the old table.
static void index_ok(uint64_t t, const uint8_t *old, const char *what) {
    const uint8_t *in = (const uint8_t *)(uintptr_t)t;
    uint32_t rc = rd32(in + 12), ho = rd32(in + 28), ro = rd32(in + 32), rl = rd32(in + 36);
    for (uint32_t i = 0; i < rc; i++) {
        uint32_t id = rd32(in + ho + 8 * i), at = rd32(in + ho + 8 * i + 4);
        CHECK(!i || rd32(in + ho + 8 * i - 8) < id, "%s: the index isn't sorted at %u", what, i);
        CHECK(at < rc && rd32(in + ro + at * rl) == id, "%s: index entry %u doesn't lead to its row", what, i);
    }
    uint32_t orc = rd32(old + 12), oro = rd32(old + 32);
    CHECK(!memcmp(in + ro, old + oro, (size_t)orc * rl), "%s: the game's rows changed", what);
}

static const Col tip_cols[] = {{9, 0x11111111}, {1, C_OPERATION}, {1, C_CATEGORY}, {1, C_LAYOUT}, {2, 0x0DEC588C},
                               {2, C_ORDER}, {2, C_TITLE}, {2, 0x8C58BABA}, {2, C_FIRST}, {2, C_LAST}, {2, 0x7E5E1569}};
static const Col page_cols[] = {{9, 0x22222222}, {7, C_IMAGE}, {2, C_CONTENT}};
static const Col text_cols[] = {{9, 0x33333333}, {1, C_STYLE}, {7, C_TEXT}};
static uint32_t tip_value(uint32_t r, int c) { return c == 4 ? 10 + r : c == 5 ? r : c == 6 ? 1 + r : 0; }
static uint32_t page_value(uint32_t r, int c) { (void)c; return 1 + r; }
static uint32_t text_value(uint32_t r, int c) { (void)c; return r ? 128 : 21; }
static const char *page_text(uint32_t r, int c) { (void)c; return r == 2 ? "game_pic" : ""; }
static const char *text_text(uint32_t r, int c) {
    (void)c;
    static char b[8][24];
    snprintf(b[r & 7], 24, "game text %u", r);
    return b[r & 7];
}

enum { GAME_TIPS = 3, GAME_PAGES = 5, GAME_TEXTS = 6, BASE = 1 };
static uint8_t *lists[TABLE_LIST_COUNT];   // the game's lists of (hash, table) pairs, one of ours in each
static uint8_t *game_table[NT];

static uint64_t now_table(int i) { return LD64((uint64_t)(uintptr_t)lists[i] + 24); }   // the second pair
static void put(int i, const uint8_t *t) {   // the game loads table i anew
    uint64_t p = (uint64_t)(uintptr_t)t;
    memcpy(lists[i] + 24, &p, 8);
}

static void put_tables(void) {
    game_table[T_TIPS] = table(tip_cols, 11, GAME_TIPS, BASE, tip_value, NULL);
    game_table[T_PAGES] = table(page_cols, 3, GAME_PAGES, BASE, page_value, page_text);
    game_table[T_TEXT] = table(text_cols, 3, GAME_TEXTS, BASE, text_value, text_text);
    for (int l = 0; l < TABLE_LIST_COUNT; l++) {
        uint8_t *pairs = calloc(3, 16), *range = calloc(1, 16);
        wr32(pairs, 0x99999999);   // another table first
        wr32(pairs + 16, table_hash[l]);
        uint64_t first = (uint64_t)(uintptr_t)pairs, last = first + 32;
        memcpy(range, &first, 8), memcpy(range + 8, &last, 8);
        lists[l] = pairs;
        put(l, game_table[l]);
        uint64_t count = 2, r = (uint64_t)(uintptr_t)range;
        memcpy(game + 0x2705c80 + 16 * l, &count, 8), memcpy(game + 0x2705c80 + 16 * l + 8, &r, 8);
    }
}

static const char *upper(const char *s) {   // the "language" of these tutorials; its texts stay valid
    static char b[16][128];
    static int k;
    for (int i = 0; i < k; i++)
        if (!strcasecmp(b[i], s)) return b[i];
    if (k == 16) return NULL;   // the English then
    char *o = b[k++];
    size_t i = 0;
    for (; s[i] && i < 127; i++) o[i] = (char)toupper((unsigned char)s[i]);
    o[i] = 0;
    return o;
}

static const Tutorial tut_a = {"owner_a", "alpha", "Alpha title", TUTORIAL_MENU, 2,
                               {{"pic_a", "first page\nline two"}, {"pic_missing", "second page"}}, upper, NULL};
static const Tutorial tut_b = {"owner_b", "beta", "Beta title", TUTORIAL_COMBAT, 1, {{"pic_bad", "only page"}}, NULL, NULL};
static const Tutorial tut_c = {"owner_b", "gamma", "Gamma title", TUTORIAL_FIELD, 1, {{NULL, "late page"}}, NULL, NULL};
static const unsigned char jpeg[] = {0xff, 0xd8, 0xff, 0xe0, 1, 2, 3, 0xff, 0xd9};

static void check_refused(void) {
    Row r = {0x5555, {{C_STYLE, 1, 0}, {0xabcdef01, 2, 0}}, 2};   // a column the table doesn't have
    uint8_t *t = table(text_cols, 3, 2, BASE, text_value, text_text);
    uint64_t a = (uint64_t)(uintptr_t)t;
    CHECK(!longer(a, &r, 1), "a row with a column the table lacks was taken");
    r.n = 1;
    CHECK(longer(a, &r, 1), "a good row was refused");
    r.id = 0x2000;   // the game's second row's id
    CHECK(!longer(a, &r, 1), "a row with an id the table has was taken");
    r.id = 0x5555;
    t[0] = 'X';
    CHECK(!longer(a, &r, 1), "a table without its magic was taken");
    t[0] = 'B';
    t[48] = 7;   // the first column isn't the id hash
    CHECK(!longer(a, &r, 1), "a table without an id column was taken");
    t[48] = 9;
    uint32_t rl = rd32(t + 36);
    wr32(t + 36, rl - 1);   // the columns are wider than a row
    CHECK(!longer(a, &r, 1), "columns wider than the row were taken");
    wr32(t + 36, rl);
    t[48 + 3] = 14;   // a column type this doesn't know
    CHECK(!longer(a, &r, 1), "an unknown column type was taken");
    t[48 + 3] = 1;
    uint16_t far = 0xfff0;
    memcpy(t + 48 + 4, &far, 2);   // a column name past the strings
    CHECK(!longer(a, &r, 1), "a column name past the strings was read");
}

// No tutorial: nothing is made, answered or written. The claim stands for pictures that come later.
static void check_empty(void) {
    Cpu c = {0};
    c.x[0] = 2;
    CHECK(!rt_tutorial_mark(&c, 1, 1) && c.x[0] == 2, "a mark answered with no tutorial");
    rt_tutorials_tables();
    CHECK(now_table(T_TIPS) == (uint64_t)(uintptr_t)game_table[T_TIPS], "the tables changed with no tutorial");
    CHECK(!tutorials_file("rom:/ui/stream/us/pic_a.wilay", NULL, 0), "a picture served with none");
    tutorials_init();
    CHECK(claim_calls == 1 && !claim("ui/stream/us/pic_a.wilay") && !writes, "written with no picture, or not claimed");
    pics_written = 0;   // the boot below registers pictures, as a build with features does
}

static void check_pictures(void) {
    tutorials_picture("pic_a", jpeg, sizeof jpeg);
    tutorials_picture("pic_bad", jpeg, sizeof jpeg);
    const char *bad[] = {"a_name_longer_than_the_forty_bytes_kept_for_it", "Pic_up", "pic-a", "", "con", "com1", NULL};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        last_log[0] = 0;
        tutorials_picture(bad[i], jpeg, sizeof jpeg);
        CHECK(strstr(last_log, "left out"), "picture %s taken or not logged", bad[i] ? bad[i] : "NULL");
    }
    tutorials_picture("pic_c", NULL, 0);
    CHECK(npics == 2, "%d pictures kept", npics);
    tutorials_init();
    CHECK(claim && claim("ui/stream/us/pic_a.wilay"), "the pictures' claim wasn't made");
    CHECK(writes == 2 && pics[0].ok && !pics[1].ok, "written at boot: %d, ok %d %d", writes, pics[0].ok, pics[1].ok);
    tutorials_picture("pic_late", jpeg, sizeof jpeg);
    CHECK(npics == 3 && writes == 3 && claim("ui/stream/us/pic_late.wilay"), "a picture that came after tutorials_init");

    char out[1100];
    CHECK(claim("ui/stream/us/pic_a.wilay"), "the claim doesn't own pic_a");
    CHECK(tutorials_file("rom:/ui/stream/fr/pic_a.wilay", out, sizeof out) && !strcmp(out, "prof/tutorials/pic_a.wilay"),
          "pic_a's host path: %s", out);
    CHECK(tutorials_file("/UI/Stream\\us\\PIC_A.WILAY", NULL, 0), "pic_a in another case or with backslashes");
    CHECK(!tutorials_file("rom:/ui/stream/us/pic_bad.wilay", NULL, 0), "a picture that couldn't be written was served");
    CHECK(!tutorials_file("rom:/ui/stream/us/pic_a.wilayx", NULL, 0) && !tutorials_file("rom:/ui/stream/us/pic_.wilay", NULL, 0) &&
          !tutorials_file("rom:/ui/other/pic_a.wilay", NULL, 0) && !tutorials_file("rom:/ui/stream/us/pic_c.wilay", NULL, 0) &&
          !tutorials_file("rom:/ui/str", NULL, 0),
          "a path that isn't one of ours was taken");
    CHECK(!tutorials_file("rom:/ui/stream/us/pic_a.wilay", out, 10), "a path into a buffer too small");

    int f = file_at("prof/tutorials/pic_a.wilay");
    const uint8_t *w = f >= 0 ? files[f].data : (const uint8_t *)"";
    CHECK(f >= 0 && files[f].n == 0xe0 + sizeof jpeg, "pic_a's file");
    CHECK(f >= 0 && !memcmp(w, "LAHD", 4) && rd32(w + 200) == 0xe0 && rd32(w + 204) == sizeof jpeg &&
          rd32(w + 208) == 704 && rd32(w + 212) == 396 && rd32(w + 220) == 400 && !memcmp(w + 0xe0, jpeg, sizeof jpeg),
          "the header or the JPEG");
    // the next run: the file from this one is the same, so it stays; a changed or shorter one is written again
    CHECK(picture_write(0) && writes == 3, "the same file written again");
    files[f].data[files[f].n - 1] ^= 1;
    CHECK(picture_write(0) && writes == 4 && files[f].data[files[f].n - 1] == 0xd9, "a changed file kept");
    files[f].n -= 1;
    CHECK(picture_write(0) && writes == 5 && files[f].n == 0xe0 + sizeof jpeg, "a shorter file kept");
    config.profile = NULL;
    CHECK(!picture_write(0) && writes == 5, "written without a profile");
    config.profile = "prof";
}

static void check_tables(void) {
    Cpu c = {0};
    tutorials_add(&tut_a);
    CHECK(ntuts == 1 && owners == 1, "alpha: %d tutorials, %d owners", ntuts, owners);
    c.x[0] = 2;   // the System row's red dot asks about a game tip: the tables are made first
    CHECK(!rt_tutorial_mark(&c, 1, 0) && c.x[0] == 2, "a game tip's mark was answered");
    CHECK(tip_first == BASE + GAME_TIPS, "the first tutorial is row %d", tip_first);
    uint64_t tips = now_table(T_TIPS), pages = now_table(T_PAGES), texts = now_table(T_TEXT);
    CHECK(rows_of(tips) == GAME_TIPS + 1 && rows_of(pages) == GAME_PAGES + 2 && rows_of(texts) == GAME_TEXTS + 3,
          "one tutorial: rows %u %u %u", rows_of(tips), rows_of(pages), rows_of(texts));
    index_ok(tips, game_table[T_TIPS], "tips with one");

    tutorials_add(&tut_b);   // a second, later: made again
    c.x[0] = 2;
    rt_tutorial_mark(&c, 1, 0);
    tips = now_table(T_TIPS), pages = now_table(T_PAGES), texts = now_table(T_TEXT);
    CHECK(tips != (uint64_t)(uintptr_t)game_table[T_TIPS], "the tips table wasn't replaced");
    CHECK(rows_of(tips) == GAME_TIPS + 2 && rows_of(pages) == GAME_PAGES + 3 && rows_of(texts) == GAME_TEXTS + 5,
          "rows %u %u %u", rows_of(tips), rows_of(pages), rows_of(texts));
    index_ok(tips, game_table[T_TIPS], "tips");
    index_ok(pages, game_table[T_PAGES], "pages");
    index_ok(texts, game_table[T_TEXT], "texts");
    CHECK(!strcmp(str(pages, 3, C_IMAGE), "game_pic") && !strcmp(str(texts, 4, C_TEXT), "game text 3"),
          "the game's strings: %s, %s", str(pages, 3, C_IMAGE), str(texts, 4, C_TEXT));
    CHECK(num(tips, 2, 0x0DEC588C) == 11, "the game's tip lost its save flag");

    // alpha: tip 4, its title text 7, pages 6 and 7 with texts 8 and 9; beta: tip 5, title 10, page 8 with text 11
    uint32_t a = (uint32_t)tip_first, b = a + 1;
    CHECK(num(tips, a, C_CATEGORY) == TUTORIAL_MENU && num(tips, b, C_CATEGORY) == TUTORIAL_COMBAT, "categories");
    CHECK(num(tips, a, C_OPERATION) == 0 && num(tips, a, C_LAYOUT) == 0 && num(tips, a, 0x0DEC588C) == 0 &&
          num(tips, a, 0x8C58BABA) == 0 && num(tips, a, 0x7E5E1569) == 0, "alpha's flag, advisor or next isn't 0");
    CHECK(num(tips, a, C_ORDER) == ORDER_FIRST && num(tips, b, C_ORDER) == ORDER_FIRST + 1, "sort order");
    CHECK(num(tips, a, C_TITLE) == 7 && num(tips, a, C_FIRST) == 6 && num(tips, a, C_LAST) == 7, "alpha's rows %u %u %u",
          num(tips, a, C_TITLE), num(tips, a, C_FIRST), num(tips, a, C_LAST));
    CHECK(num(tips, b, C_TITLE) == 10 && num(tips, b, C_FIRST) == 8 && num(tips, b, C_LAST) == 8, "beta's rows %u %u %u",
          num(tips, b, C_TITLE), num(tips, b, C_FIRST), num(tips, b, C_LAST));
    CHECK(!strcmp(str(texts, 7, C_TEXT), "ALPHA TITLE") && num(texts, 7, C_STYLE) == STYLE_TITLE, "alpha's title");
    CHECK(!strcmp(str(texts, 8, C_TEXT), "FIRST PAGE\nLINE TWO") && num(texts, 8, C_STYLE) == STYLE_PAGE, "alpha page 1");
    CHECK(!strcmp(str(texts, 10, C_TEXT), "Beta title") && !strcmp(str(texts, 11, C_TEXT), "only page"), "beta's texts");
    CHECK(!strcmp(str(pages, 6, C_IMAGE), "pic_a") && num(pages, 6, C_CONTENT) == 8, "alpha page 1's row");
    CHECK(!strcmp(str(pages, 7, C_IMAGE), "") && num(pages, 7, C_CONTENT) == 9, "alpha page 2: an unregistered picture");
    CHECK(!strcmp(str(pages, 8, C_IMAGE), "") && num(pages, 8, C_CONTENT) == 11, "beta's page: a picture not written");

    rt_tutorials_tables();   // nothing changed: the same copies
    CHECK(now_table(T_TIPS) == tips && now_table(T_TEXT) == texts, "made again for nothing");

    // the game loads its text table anew: all three are made again from the game's
    uint8_t *fresh = table(text_cols, 3, GAME_TEXTS, BASE, text_value, text_text);
    put(T_TEXT, fresh);
    rt_tutorials_tables();
    CHECK(now_table(T_TEXT) != (uint64_t)(uintptr_t)fresh && rows_of(now_table(T_TEXT)) == GAME_TEXTS + 5,
          "the reloaded texts: %u rows", rows_of(now_table(T_TEXT)));
    CHECK(rows_of(now_table(T_TIPS)) == GAME_TIPS + 2, "the tips copied from our copy: %u rows", rows_of(now_table(T_TIPS)));
    index_ok(now_table(T_TEXT), fresh, "reloaded texts");

    // the game loads a tips table with a row more (a mod's): the row our first one had is the game's now
    uint8_t *four = table(tip_cols, 11, GAME_TIPS + 1, BASE, tip_value, NULL);
    put(T_TIPS, four);
    game_table[T_TIPS] = four;
    c.x[0] = (uint64_t)a;
    CHECK(!rt_tutorial_mark(&c, 1, 1) && c.x[0] == a, "the game's new tip answered as ours");
    CHECK(tip_first == (int)a + 1 && rows_of(now_table(T_TIPS)) == GAME_TIPS + 1 + 2, "after the longer tips: row %d, %u rows",
          tip_first, rows_of(now_table(T_TIPS)));
    index_ok(now_table(T_TIPS), four, "the longer tips");

    // a feature turned on later adds its tutorial: made again with three
    tutorials_add(&tut_c);
    rt_tutorials_tables();
    tips = now_table(T_TIPS);
    CHECK(rows_of(tips) == GAME_TIPS + 1 + 3 && num(tips, (uint32_t)tip_first + 2, C_CATEGORY) == TUTORIAL_FIELD,
          "gamma joined: %u rows", rows_of(tips));
    CHECK(rows_of(now_table(T_PAGES)) == GAME_PAGES + 4 && rows_of(now_table(T_TEXT)) == GAME_TEXTS + 7, "gamma's rows");
    index_ok(tips, four, "tips with gamma");
}

static void check_add_refused(void) {
    static const Tutorial dup = {"owner_b", "beta", "Again", TUTORIAL_COMBAT, 1, {{NULL, "page"}}, NULL, NULL};
    static const Tutorial tab = {"owner_b", "tab", "Advice tab", 4, 1, {{NULL, "page"}}, NULL, NULL};
    static const Tutorial notitle = {"owner_b", "notitle", NULL, TUTORIAL_FIELD, 1, {{NULL, "page"}}, NULL, NULL};
    static const Tutorial notext = {"owner_b", "notext", "No text", TUTORIAL_FIELD, 2, {{NULL, "page"}, {NULL, NULL}}, NULL, NULL};
    static const Tutorial noid = {"owner_b", "", "No id", TUTORIAL_FIELD, 1, {{NULL, "page"}}, NULL, NULL};
    static const Tutorial pages = {"owner_b", "nine", "Too long", TUTORIAL_FIELD, TUTORIAL_PAGES + 1, {{0}}, NULL, NULL};
#define ID86 "id_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"
    static const Tutorial longid = {"owner_b", ID86 "y", "Long id", TUTORIAL_FIELD, 1, {{NULL, "page"}}, NULL, NULL};
    CHECK(sizeof ID86 - 1 == 86, "ID86 is %zu bytes", sizeof ID86 - 1);
    const Tutorial *bad[] = {&dup, &tab, &notitle, &notext, &noid, &pages, &longid};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        last_log[0] = 0;
        tutorials_add(bad[i]);
        CHECK(ntuts == 3 && strstr(last_log, "left out"), "tutorial %zu taken or not logged", i);
    }
}

static void check_marks(void) {
    Cpu c = {0};
    c.x[0] = (uint64_t)tip_first + 3;   // past ours
    CHECK(!rt_tutorial_mark(&c, 1, 0), "a row past ours was answered");
    c.x[0] = (uint64_t)tip_first;
    CHECK(rt_tutorial_mark(&c, 1, 0) && c.x[0] == 0, "alpha shown before anything");
    c.x[0] = (uint64_t)tip_first;
    CHECK(rt_tutorial_mark(&c, 1, 1) && c.x[0] == 1, "alpha's shown mark not set");
    CHECK(kept_value("owner_a", "tutorial/alpha") == 1, "alpha's mark not kept: %u", kept_value("owner_a", "tutorial/alpha"));
    int before = sets;
    c.x[0] = (uint64_t)tip_first;
    CHECK(rt_tutorial_mark(&c, 1, 1) && c.x[0] == 1 && sets == before, "a mark already there was written again");
    c.x[0] = (uint64_t)tip_first;
    CHECK(rt_tutorial_mark(&c, 2, 0) && c.x[0] == 0, "alpha read before it was");
    c.x[0] = (uint64_t)tip_first;
    rt_tutorial_mark(&c, 2, 1);
    CHECK(kept_value("owner_a", "tutorial/alpha") == 3 && tutorial_seen("alpha") && !tutorial_seen("beta"), "marks after read");
    CHECK(!tutorial_seen("nobody"), "an unknown id seen");
}

static void check_opening(void) {
    uint8_t *gd = calloc(1, 0x100), *manager = calloc(1, 16);
    uint64_t g = (uint64_t)(uintptr_t)gd, m = (uint64_t)(uintptr_t)manager;
    memcpy(game + 0x1dc1408, &g, 8), memcpy(game + 0x1dc1410, &m, 8);
    Cpu c = {0};
    for (int i = 0; i < 31; i++) c.x[i] = 100 + (uint64_t)i;
    for (int i = 0; i < 32; i++) c.v[i] = 200 + (__uint128_t)i;
    c.nzcv = 0x20000000;

    tips_on = 0, gd[OPT_TIP_WINDOW] = 1;   // the test setting: listed only
    CHECK(!tutorial_first(&c, "beta") && opens == 0 && tutorial_seen("beta"), "XCX_TUTORIALS=0 opened or didn't list");
    tips_on = 1, gd[OPT_TIP_WINDOW] = 0;   // the game's New Tips Screen off: listed only
    CHECK(!tutorial_first(&c, "gamma") && opens == 0 && tutorial_seen("gamma"), "New Tips Screen off opened or didn't list");
    CHECK(!tutorial_first(&c, "beta"), "shown before, opened again");

    nkept = 0, gd[OPT_TIP_WINDOW] = 1;   // a new save: nothing shown
    current = 0;                         // ... still loading: its marks aren't in yet
    int before = sets;
    CHECK(!tutorial_first(&c, "beta") && !tutorial_seen("beta") && opens == 0 && sets == before,
          "opened or marked while the save was loading");
    current = 1;
    CHECK(tutorial_first(&c, "beta") && opens == 1 && last_fn == F_TIP_OPEN && last_arg == (uint64_t)tip_first + 1,
          "beta's first time: opens %llu, row %llu", (unsigned long long)opens, (unsigned long long)last_arg);
    int kept_regs = c.nzcv == 0x20000000;
    for (int i = 0; i < 31; i++) kept_regs &= c.x[i] == 100 + (uint64_t)i;
    for (int i = 0; i < 32; i++) kept_regs &= c.v[i] == 200 + (__uint128_t)i;
    CHECK(kept_regs, "a hook's registers weren't put back after the game's call");
    CHECK(tutorial_showing(&c), "the window that is up isn't showing");
    CHECK(!tutorial_first(&c, "alpha") && opens == 1 && !tutorial_seen("alpha"), "opened or marked over a tip that is up");
    tip_up = 0;
    CHECK(!tutorial_first(&c, "beta") && opens == 1, "beta opened a second time");
    CHECK(!tutorial_first(&c, "nobody"), "an unknown id opened");

    CHECK(tutorial_list_open(&c, "gamma") && last_fn == F_LIST_OPEN && last_arg == (uint64_t)tip_first + 2,
          "Gameplay Tips on gamma: row %llu", (unsigned long long)last_arg);
    CHECK(tutorial_list_showing(&c), "Gameplay Tips isn't showing");

    // without the mod state (XCX_MOD_STATE=0) the marks hold for the run only
    state_on = 0;
    memset(here, 0, sizeof here);
    CHECK(!tutorial_seen("alpha"), "alpha seen without the state");
    CHECK(tutorial_first(&c, "alpha") && tutorial_seen("alpha"), "alpha not kept for the run");
    tip_up = 0, state_on = 1;
}

// Another build than 2.0.0: the addresses aren't its, so nothing calls the game or keeps a mark.
static void check_other_build(void) {
    Cpu c = {0};
    uint64_t was_calls = calls;
    int kept_before = nkept, sets_before = sets;
    test_game = &v121;
    nkept = 0;
    CHECK(!tutorial_first(&c, "beta") && !tutorial_seen("beta") && !tutorial_showing(&c) &&
          !tutorial_list_open(&c, "beta") && !tutorial_list_showing(&c), "an answer on another build");
    CHECK(calls == was_calls && nkept == 0 && sets == sets_before, "the game called or a mark kept on another build");
    test_game = &v200;
    nkept = kept_before;
}

// A player's mod: a tutorial of its own while it is on; off, the game's screens are told it was never shown.
static void check_folder(void) {
    static const Tutorial theirs = {"their.id", "mod.their.id", "Theirs", TUTORIAL_FIELD, 1, {{"pic_late", "page"}}, NULL, "their-folder"};
    Cpu c = {0};
    const int was = owners;
    tutorials_add(&theirs);
    CHECK(ntuts == 4 && owners == was, "added, and no owner made for it");
    off = "their.id";
    CHECK(!tutorial_there("mod.their.id") && !tutorial_first(&c, "mod.their.id") && !tutorial_list_open(&c, "mod.their.id"), "opened while its mod is off");
    off = "";
    CHECK(tutorial_there("mod.their.id") && !tutorial_seen("mod.their.id") && tutorial_first(&c, "mod.their.id"), "not opened: %s", last_log);
    c.x[0] = (uint64_t)(tip_first + 3);
    CHECK(rt_tutorial_mark(&c, 1, 0) && c.x[0] == 1 && kept_value("their.id", "tutorial/mod.their.id") == 1, "its mark");
    off = "their.id", c.x[0] = (uint64_t)(tip_first + 3);
    CHECK(rt_tutorial_mark(&c, 1, 0) && c.x[0] == 0, "listed while its mod is off");
    c.x[0] = (uint64_t)(tip_first + 3);
    CHECK(rt_tutorial_mark(&c, 2, 1) && kept_value("their.id", "tutorial/mod.their.id") == 1, "marked while its mod is off");
    off = "";
    CHECK(tutorial_seen("mod.their.id") && !tutorial_first(&c, "mod.their.id"), "again after off and on");
}

// The 65th tutorial has no room.
static void check_full(void) {
    static Tutorial more[TUTORIALS_MAX];
    static char ids[TUTORIALS_MAX][8];
    for (int i = 0; i < TUTORIALS_MAX; i++) {
        snprintf(ids[i], sizeof ids[i], "more%d", i);
        more[i] = (Tutorial){"owner_b", ids[i], "More", TUTORIAL_SYSTEM, 1, {{NULL, "page"}}, NULL, NULL};
        last_log[0] = 0;
        tutorials_add(&more[i]);
    }
    CHECK(ntuts == TUTORIALS_MAX && strstr(last_log, "no room"), "%d tutorials, last: %s", ntuts, last_log);
}

// A rebuild that fails (here the game's reloaded texts leave no row numbers for ours) gives the game its own tables.
static void check_failed_rebuild(void) {
    Cpu c = {0};
    uint8_t *texts = table(text_cols, 3, GAME_TEXTS, 0x10000 - GAME_TEXTS, text_value, text_text);
    put(T_TEXT, texts);
    c.x[0] = (uint64_t)tip_first;
    CHECK(!rt_tutorial_mark(&c, 1, 0), "a mark answered after a failed rebuild");
    CHECK(tip_first == -1 && now_table(T_TIPS) == (uint64_t)(uintptr_t)game_table[T_TIPS] &&
          now_table(T_PAGES) == (uint64_t)(uintptr_t)game_table[T_PAGES] && now_table(T_TEXT) == (uint64_t)(uintptr_t)texts,
          "the game's tables weren't given back");
    nkept = 0;
    uint64_t was = opens;
    CHECK(!tutorial_first(&c, "beta") && opens == was && !tutorial_seen("beta"), "opened or marked after a failed rebuild");
}

int main(void) {
    game = calloc(1, 0x2705c80 + 64);
    if (!game) return printf("no memory\n"), 1;
    check_refused();
    put_tables();
    check_empty();
    check_pictures();
    check_tables();
    check_add_refused();
    check_marks();
    check_opening();
    check_folder();
    check_other_build();
    check_full();
    check_failed_rebuild();
    if (fails) return printf("%d failed\n", fails), 1;
    puts("ok");
    return 0;
}
