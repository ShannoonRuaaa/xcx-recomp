// runtime/battle_spoils.c on its own, for tests/battle_spoils_test.py: the setting and the window's hooks, and the
// panel's list: what goes first, what shares a line, what a full list gives up, a second fight's loot. No game files.
#include <stdio.h>
#include <stdlib.h>
#include "../runtime/battle_spoils.c"
static int seen_up;   // the window told as up (game_field.c)
void field_spoils_seen(void) { seen_up++; }

const char rt_game_name[] = GAME;
static int fails;
static const char *setting = "original";
static unsigned version;
static int there = 1;
static RtLoaded module;

const char *cfg_value(const char *name) { return strcmp(name, "XCX_BATTLE_SPOILS") ? "" : setting; }
unsigned cfg_version(void) { return version; }
const RtLoaded *ldr_module(int i) { return i == 0 && there ? &module : NULL; }
static uint64_t now_ms = 1000;
uint64_t plat_now_ns(void) { return now_ms * 1000000u; }
const char *ov_language(void) { return "en-US"; }
uint32_t mod_state_loads(void) { return 0; }
int movie_playing(void) { return 0; }
int rt_world_loaded(void) { return 0; }
static uint32_t most = STACK_SIZE_GAME;   // what the bag takes of one item now
uint32_t stack_size_of(uint32_t type) { return (void)type, most; }
void rt_log(const char *fmt, ...) { (void)fmt; }
static uint64_t calls[32];   // the game's functions called, main+offset
static int n_calls;
uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    (void)c, (void)n;
    if (n_calls < 32) calls[n_calls++] = fn - base;
    return 0;
}

static void add(const char *name, int rarity, int key) { list_add(name, rarity, 0, 0, key, 0, NULL); }
static void want(const char *what, int i, const char *name, uint32_t n) {
    if (i >= n_list || strcmp(list[i].name, name) || list[i].n != n)
        fails++, printf("FAIL %s: line %d is %s x%u, wanted %s x%u\n", what, i, i < n_list ? list[i].name : "(none)",
                        i < n_list ? list[i].n : 0, name, n);
}
static void count(const char *what, int lines, int more) {
    if (n_list != lines || n_more != more) fails++, printf("FAIL %s: %d lines, %d more, wanted %d, %d\n", what, n_list, n_more, lines, more);
}

// A second fight's loot while the first one's list is up.
static RtSpoilsLine L[SHOWN];
static RtSpoilsView V;
static void panel(const char *what, int lines, unsigned items, unsigned keys) {
    if (!rt_spoils_list_view(&V, L, SHOWN) || V.lines != lines || V.items != items || V.keys != keys)
        fails++, printf("FAIL %s: %d lines, %u items, %u key items, wanted %d, %u, %u\n", what, V.lines, V.items, V.keys, lines, items, keys);
}
static void row(const char *what, int i, const char *name, unsigned n) {
    if (strcmp(L[i].name, name) || L[i].count != n) fails++, printf("FAIL %s: row %d is %s x%u\n", what, i, L[i].name, L[i].count);
}
static void fight(int n, const char *const *names) {
    n_list = n_more = 0;
    for (int i = 0; i < n; i++) add(names[i], 1, names[i][0] == '!');
    list_show((uint32_t)n);
}
static void chained(void) {
    fight(4, (const char *const[]){"a", "b", "c", "d"});
    if (!rt_spoils_list_live() || rt_spoils_list_view(&V, NULL, 0)) fails++, puts("FAIL chained: up before its delay");
    now_ms += DELAY_MS;
    panel("first", 4, 4, 0);
    now_ms += IN_MS + HOLD_MS + STEP_MS + 100;   // on b
    fight(4, (const char *const[]){"a", "d", "!key", "e"});
    panel("joined", 7, 8, 1);   // a is past: a new line; d is to come: one line with two
    row("joined", 1, "b", 1), row("joined", 3, "d", 2), row("joined", 4, "!key", 1), row("joined", 5, "a", 1), row("joined", 6, "e", 1);
    if (V.t_ms != IN_MS + HOLD_MS + STEP_MS + 100 || L[1].ms != STEP_MS) fails++, puts("FAIL joined: the line in focus moved");
    now_ms = shown_at + V.len_ms - 100;   // fading out
    fight(1, (const char *const[]){"f"});
    panel("in the fade", 5, 9, 1), row("in the fade", 4, "f", 1);   // three passed lines stay, then e, then f
    uint32_t before = 0;
    for (int i = 0; i < 4; i++) before += L[i].ms;
    if (V.t_ms - IN_MS - HOLD_MS != before) fails++, puts("FAIL in the fade: the new line doesn't follow at once");
    for (int i = 0; i < 40; i++) {   // fight after fight: it never falls far behind and never fills up
        char b[3][16];
        const char *n[3] = {b[0], b[1], b[2]};
        for (int j = 0; j < 3; j++) snprintf(b[j], 16, "x%d.%d", i, j);
        fight(3, n), now_ms += 500;
    }
    if (!rt_spoils_list_view(&V, L, SHOWN) || V.items != 129 || V.lines > SHOWN - 10 || V.len_ms - V.t_ms > MAX_RUN_MS + 3000 ||
        strcmp(L[V.lines - 1].name, "x39.2"))
        fails++, printf("FAIL many: %u items, %d lines, %u ms to go\n", V.items, V.lines, V.len_ms - V.t_ms);
    now_ms += 60000;
    if (rt_spoils_list_live()) fails++, puts("FAIL many: never ends");
    fight(1, (const char *const[]){"g"}), now_ms += DELAY_MS;
    panel("anew", 1, 1, 0);
    if (V.len_ms != IN_MS + HOLD_MS + MIN_RUN_MS + OUT_MS) fails++, puts("FAIL anew: a short list's length");
}

// An enemy falls while the battle goes on: its items count at once, and once only when they are handed over.
static void coming(void) {
    static uint64_t mem[0x14510 / 8 + 1];
    uint8_t *m = (uint8_t *)mem;
    uint64_t at = (uint64_t)(uintptr_t)m, one = 1, two = 2, three = 3;
    now_ms += 600000;
    fight(2, (const char *const[]){"a", "b"}), coming_read(at), now_ms += DELAY_MS + 100;
    panel("before", 2, 2, 0);
    memcpy(m + 0x14508, &one, 8), memcpy(m + 0x1038, &one, 8), memcpy(m + 0x10 + 0x168, &three, 8);
    m[0x10 + 8] = 26, m[0x10 + 8 + 32] = PRECIOUS, m[0x10 + 8 + 64] = 6;
    coming_read(at), coming_read(at);
    panel("one fell", 2, 5, 1);
    memcpy(m + 0x14508, &two, 8), memcpy(m + 0x1040 + 0x1038, &one, 8), memcpy(m + 0x1040 + 0x10 + 0x168, &two, 8);
    coming_read(at), panel("another fell", 2, 7, 1);
    fight(5, (const char *const[]){"c", "!d", "e", "f", "g"}), coming_read(at);
    panel("handed over", 7, 7, 1);
    memset(mem, 0, sizeof mem), coming_read(at), panel("chests gone", 7, 7, 1);
    memcpy(m + 0x14508, &one, 8), memcpy(m + 0x1038, &one, 8), memcpy(m + 0x10 + 0x168, &two, 8);
    coming_read(at), panel("the next fight", 7, 9, 1);
    memset(mem, 0, sizeof mem), coming_read(at), now_ms += 60000;
}

// A fast travel while the list is up: it goes, waits and comes back where it was; a loaded save drops it.
static void away(void) {
    fight(4, (const char *const[]){"a", "b", "c", "d"}), now_ms += DELAY_MS + IN_MS + HOLD_MS + STEP_MS + 100;
    rt_spoils_list_view(&V, L, SHOWN);
    uint32_t at = V.t_ms;
    list_hold(1, 0), now_ms += AWAY_MS / 2;
    if (!rt_spoils_list_view(&V, L, SHOWN) || V.t_ms != at || V.there >= 1) fails++, puts("FAIL away: going");
    now_ms += 30000, list_hold(1, 0);
    if (rt_spoils_list_view(&V, L, SHOWN) || rt_spoils_list_live()) fails++, puts("FAIL away: still up");
    fight(1, (const char *const[]){"e"});   // a battle that ended as the travel began
    list_hold(0, 0), now_ms += BACK_MS;
    panel("back", 5, 5, 0), row("back", 4, "e", 1);
    if (V.t_ms != at + BACK_MS || V.there < 1) fails++, printf("FAIL back: at %u, was at %u\n", V.t_ms, at);
    list_hold(1, 0), now_ms += 5000, list_hold(0, 1), now_ms += BACK_MS;
    if (rt_spoils_list_live()) fails++, puts("FAIL away: up in another save");
}

// The window's step 2: the items handed over once, some frames for them to land, then what looks at the bag and the
// window's closing; also when the setting goes back to Original in between.
static void window_starts(void);
static void hand_over(void) {
    static uint64_t main_[0x2706000 / 8];
    uint8_t *win = calloc(1, N_ITEMS + 8);
    Cpu *c = calloc(1, sizeof *c);
    uint64_t was = base, menu = 1;
    uint32_t two = 2, step;
    base = (uint64_t)(uintptr_t)main_, on = 0, n_calls = 0;
    memcpy((uint8_t *)main_ + MENU, &menu, 8);
    c->x[0] = (uint64_t)(uintptr_t)win;
    window_starts(), on = 1, memcpy(win + STEP, &two, 4);   // switched on while the game's window is up: it stays
    if (rt_battle_spoils_step(c) || n_calls) fails++, puts("FAIL hand-over: a window begun at Original taken");
    if (!seen_up) fails++, puts("FAIL a window the player sees, not told as up");
    seen_up = 0;
    window_starts(), on = 0;   // switched off after step 1: this window is still ours
    if (rt_battle_spoils_step(c) != 1) fails++, puts("FAIL hand-over: step 2 ran");
    if (seen_up) fails++, puts("FAIL a window nobody sees told as up");
    memcpy(&step, win + STEP, 4);
    int gave = 0;
    for (int i = 0; i < n_calls; i++) gave += calls[i] == GIVE, fails += calls[i] == AFTER || calls[i] == DONE;
    if (gave != 1 || step != CLOSING) fails++, printf("FAIL hand-over: given %d times, step %u\n", gave, step);
    on = 0, n_calls = 0;   // back to Original meanwhile: the wait and the look still happen
    for (int i = 1; i < LAND_FRAMES; i++)
        if (rt_battle_spoils_step(c) != 1 || n_calls) fails++, printf("FAIL hand-over: frame %d\n", i);
    if (rt_battle_spoils_step(c) || n_calls != 2 || calls[0] != AFTER || calls[1] != DONE)
        fails++, printf("FAIL hand-over: the look, %d calls\n", n_calls);
    n_calls = 0;
    if (rt_battle_spoils_step(c) || n_calls) fails++, puts("FAIL hand-over: step 21 held again");
    window_starts(), memcpy(win + STEP, &two, 4);
    if (rt_battle_spoils_step(c) || n_calls) fails++, puts("FAIL hand-over: the next window at Original");
    on = 1, window_starts(), memcpy(win + STEP, &two, 4);   // taken, then gone while landing
    if (rt_battle_spoils_step(c) != 1) fails++, puts("FAIL hand-over: not taken");
    on = 0, n_calls = 0, window_starts(), memcpy(win + STEP, &two, 4);
    if (rt_battle_spoils_step(c) || n_calls) fails++, puts("FAIL hand-over: a landing carried into a window at Original");
    base = was, shown_at = 0;
    free(win), free(c);
}

// What the box holds of each line's stacked item, in one pass: the largest stack counts, gear and the other kinds
// outside 20-31 count none, an item not held counts none, and the bits above a count (31: looked at) are no part of
// it; three lines, so no pair is special.
static void box(void) {
    uint8_t *gd = calloc(1, BOX_END);
    const uint32_t fur = 20u << 13 | 7, ore = 21u << 13 | 9, gun = 1u << 13 | 7, meat = 20u << 13 | 11;
    const uint32_t at[][2] = {{0, fur | 95u << 19}, {4, fur | 40u << 19}, {8, gun | 3u << 19},
                              {0x9d00, ore | 99u << 19 | 0x88000000u}};
    for (size_t i = 0; i < sizeof at / sizeof *at; i++) memcpy(gd + BOX_STACKS + at[i][0], &at[i][1], 4);
    n_list = 4;
    list[0].word = fur, list[1].word = gun, list[2].word = ore, list[3].word = meat;
    uint32_t had[LINES];
    held((uint64_t)(uintptr_t)gd, had);
    if (had[0] != 95 || had[1] || had[2] != 99 || had[3])
        fails++, printf("FAIL box: %u %u %u %u, wanted 95 0 99 0\n", had[0], had[1], had[2], had[3]);
    held(0, had);
    if (had[0] || had[2]) fails++, puts("FAIL box: counts with no box");
    n_list = 0, free(gd);
}

// Copies sold: only those past a full stack, at the game's 99 and at Bigger Item Stacks' 255.
static void sold(void) {
    static const struct { uint32_t most, ty, had, n, sold; } t[] = {
        {99, 26, 98, 5, 4}, {99, 26, 99, 5, 5}, {99, 26, 94, 5, 0}, {99, 26, 200, 5, 5},   // 200: held since the mod was on
        {255, 26, 98, 5, 0}, {255, 26, 253, 5, 3}, {255, 26, 250, 5, 0}, {255, 26, 255, 5, 5},
        {255, 29, 255, 5, 0}, {99, 1, 99, 5, 0}};   // precious items and gear are never sold
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
        most = t[i].most;
        const uint32_t got = copies_sold(t[i].ty, t[i].had, t[i].n);
        if (got != t[i].sold) fails++, printf("FAIL sold: %u + %u of type %u at %u: %u, wanted %u\n", t[i].had, t[i].n, t[i].ty, most, got, t[i].sold);
    }
    most = STACK_SIZE_GAME;
}

// Which characters the overlay's font needs from a system font.
static void characters(void) {
    static uint32_t bits[SPOILS_GLYPH_WORDS];
    const char *s = "Melee \xc3\xa9 \xd0\x96 \xe2\x86\x91 \xe5\x89\xa3 \xe5\x89";   // Latin-1, Cyrillic, an arrow, a kanji, one cut short
    glyphs_text(s, strlen(s));
    int n = 0;
    uint32_t gen = rt_spoils_list_glyphs(bits);
    for (int c = 0; c < 0x10000; c++) n += bits[c / 32] >> c % 32 & 1;
    if (n != 2 || !(bits[0x2191 / 32] >> 0x2191 % 32 & 1) || !(bits[0x5263 / 32] >> 0x5263 % 32 & 1)) fails++, printf("FAIL characters: %d\n", n);
    glyphs_text(s, strlen(s));
    if (!gen || rt_spoils_list_glyphs(NULL) != gen) fails++, puts("FAIL characters: again");
}

// Which of the window's calls the hooks answer: only those told by their return address, and only at Streamlined. The
// module is a block of memory that stands for the game's: all zero, so no chests and nothing over the field.
static void window_starts(void) {   // a window's step 1: the setting it keeps
    static uint8_t w[STEP + 4];
    uint32_t one = 1;
    memcpy(w + STEP, &one, 4);
    Cpu c = {0};
    c.x[0] = (uint64_t)(uintptr_t)w;
    if (rt_battle_spoils_step(&c)) fails++, puts("FAIL step 1 answered");
}
static void hooks(const char *what, int live) {
    window_starts();
    static const struct { int (*f)(Cpu *); uint64_t from; } calls[] = {
        {rt_battle_spoils_open, 0x79c95c}, {rt_battle_spoils_open, 0x79cde8}, {rt_battle_spoils_open, 0x79ce30},
        {rt_battle_spoils_hud, 0x79c8d8}, {rt_battle_spoils_hud, 0x79c8e4}, {rt_battle_spoils_busy, 0x79ce40}};
    for (size_t i = 0; i < sizeof calls / sizeof *calls; i++)
        for (int off = 0; off <= 4; off += 4) {
            Cpu c = {0};
            c.x[0] = 1, c.x[30] = module.base + calls[i].from + (uint64_t)off;
            int got = calls[i].f(&c), wanted = live && !off;
            if (got != wanted || c.x[0] != (wanted && calls[i].f == rt_battle_spoils_busy ? 0 : 1))
                fails++, printf("FAIL %s: hook %d, %d bytes on: %d, wanted %d\n", what, (int)i, off, got, wanted);
        }
}
static void set(const char *v) { setting = v, version++, rt_battle_spoils_update(); }
static void settings(void) {
    const int has = rt_battle_spoils_available();
    module.base = (uint64_t)(uintptr_t)calloc(1, 0x2800000);
    if (!module.base) { fails++, puts("FAIL: no memory"); return; }
    hooks("before the first present", 0);
    setting = "streamlined", there = 0;   // a value from the ini, the module not loaded yet
    rt_battle_spoils_update(), hooks("no module yet", 0);
    there = 1, rt_battle_spoils_update(), hooks("from the ini", has);
    set("take_all"), hooks("an old word", 0);
    set("original"), hooks("original", 0);
    set("streamlined"), hooks("streamlined", has);
    setting = "original", rt_battle_spoils_update(), hooks("no new version", has);   // not a change: not read
    set("original");
}

int main(void) {
    settings();
    hand_over();
    box();
    sold();
    characters();
    chained();
    coming();
    away();
    n_list = n_more = 0;
    char b[16];
    add("fur", 1, 0), add("gun", LEGENDARY, 0), add("letter", 1, 1), add("fur", 1, 0), add("blade", LEGENDARY, 0), add("map", 1, 1), add("meat", 4, 0);   // a Prime is no legendary
    count("order", 6, 0);
    want("order", 0, "letter", 1), want("order", 1, "map", 1), want("order", 2, "gun", 1), want("order", 3, "blade", 1);
    want("order", 4, "fur", 2), want("order", 5, "meat", 1);

    n_list = n_more = 0;
    add("gun", 1, 0), add("gun", LEGENDARY, 0);   // one name at two rarities: the legendary keeps its own line
    count("rarities", 2, 0), want("rarities", 0, "gun", 1);
    if (list[0].rarity != LEGENDARY) fails++, puts("FAIL rarities: the legendary is not first");

    n_list = n_more = 0;
    for (int i = 0; i < LINES; i++) snprintf(b, sizeof b, "item %d", i), add(b, 1, 0);
    snprintf(b, sizeof b, "item %d", LINES - 1), add(b, 1, 0);   // the last line holds two
    add("fur", 1, 0), count("full", LINES, 1);
    add("gun", LEGENDARY, 0), count("full, a legendary", LINES, 3), want("full, a legendary", 0, "gun", 1);
    add("letter", 1, 1), count("full, a key item", LINES, 4), want("full, a key item", 0, "letter", 1);
    want("full, a key item", 1, "gun", 1), want("full, a key item", 2, "item 0", 1);

    n_list = n_more = 0;
    for (int i = 0; i < LINES; i++) snprintf(b, sizeof b, "key %d", i), add(b, 1, 1);
    add("gun", LEGENDARY, 0), add("key x", 1, 1), count("all key items", LINES, 2);
    snprintf(b, sizeof b, "key %d", LINES - 1), want("all key items", LINES - 1, b, 1);

    // gear: one line only for the same battle traits, and a longer look with each
    RtSpoilsGear g0 = {.known = 1, .level = 10}, g2 = {.known = 1, .level = 10, .traits = 2, .trait = {"Max HP Up XX", "Max TP Up I"}};
    n_list = n_more = 0;
    list_add("gun", 1, 0, 0, 0, 0, &g0), list_add("gun", 1, 0, 0, 0, 0, &g0),
        list_add("gun", 1, 0, 0, 0, 0, &g2), add("fur", 1, 0);
    count("gear", 3, 0), want("gear", 0, "gun", 2), want("gear", 1, "gun", 1);
    if (!(line_weight(&list[1]) > line_weight(&list[0]) && line_weight(&list[0]) > line_weight(&list[2]))) fails++, puts("FAIL gear: how long a line stays");

    static const struct { int kind, chance, p1, p2; const char *want; } gives[] = {
        {1, 100, 5, 150, "+150"}, {2, 100, 5, 25, "+25%"}, {41, 100, 100, 0, "-100%"}, {32, 50, 18, 4, "50%"}, {68, 100, 20, 0, "20%"},
        {14, 100, 25, 0, "+25 m"}, {79, 100, 23, 20, "+20 s"}, {66, 100, 50, 0, "+50%"}, {73, 100, 18, 0, ""}, {0, 0, 0, 0, ""}, {200, 1, 1, 1, ""}};
    for (unsigned i = 0; i < sizeof gives / sizeof *gives; i++) {
        char got[12];
        trait_amount(gives[i].kind, gives[i].chance, gives[i].p1, gives[i].p2, got, sizeof got);
        if (strcmp(got, gives[i].want)) fails++, printf("FAIL amount %u: %s, wanted %s\n", i, got, gives[i].want);
    }

    static const char *const said[][2] = {{"en-US", "Sold"}, {"de", "Verkauft"}, {"fr-CA", "Vendu"}, {"es-419", "Vendido"},
                                          {"pt", "Vendido"}, {"ru", "Sold"}, {NULL, "Sold"}};
    for (unsigned i = 0; i < sizeof said / sizeof *said; i++)
        if (strcmp(word_sold(said[i][0]), said[i][1])) fails++, printf("FAIL sold %u: %s\n", i, word_sold(said[i][0]));
    printf("battle spoils %s: %d failing\n", GAME, fails);
    return fails != 0;
}
