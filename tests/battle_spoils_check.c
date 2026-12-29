// runtime/battle_spoils.c with mod_switch.c, for tests/battle_spoils_test.py: the mod's switch and the window's hooks, and the
// panel's list: what goes first, what shares a line, what a full list gives up, a second fight's loot. No game files.
#include <stdio.h>
#include <stdlib.h>
#include "../runtime/mod_switch.c"
#include "../runtime/mod_carry_rows.c"
#include "../runtime/battle_spoils.c"
#include "../runtime/stack_size.c"
static int seen_up;   // the window told as up (game_field.c)
void field_spoils_seen(void) { seen_up++; }

const char rt_game_name[] = GAME;
static int fails;
static const char *setting = "original", *env_word;   // the mod: on for "streamlined"; the environment's word, NULL for none
static unsigned version;
static int there = 1;
static RtLoaded module;

int cfg_from_env(const char *name) { return !strcmp(name, "XCX_BATTLE_SPOILS") && env_word; }
const char *cfg_get(const char *name) { return cfg_from_env(name) ? env_word : NULL; }
static int bigger;   // Bigger Item Stacks is on
int mod_state_feature(const char *feature, char *owner, size_t cap) {
    (void)owner, (void)cap;
    if (!strcmp(feature, "stack-size")) return bigger;
    return !strcmp(feature, "battle-spoils") && !strcmp(setting, "streamlined");
}
uint32_t mod_state_features_version(void) { return version; }
static uint32_t pages;   // the mod's settings page: its version and its three choices, NULL for a page not read
static const char *chosen[3];
uint32_t mod_data_pages_version(void) { return pages; }
const char *romfs_mods_dir(void) { return "mods"; }
int plat_fs_kind(const char *path) { return (void)path, PLAT_FS_MISSING; }
int mod_data_page_value(const char *folder, const char *field, int *type, int *value, char *option, size_t cap) {
    static const char *const fields[3] = {"time", "items", "cards"};
    for (int i = 0; i < 3; i++)
        if (!strcmp(folder, "battle-spoils") && !strcmp(field, fields[i]) && chosen[i])
            return *type = MOD_ENUM, *value = 0, snprintf(option, cap, "%s", chosen[i]), 1;
    return 0;
}
static int loads, on_at_load;   // the folder's texts: read once, before the feature is on for the overlay
int folder_texts_load(FolderTexts *t) { return (void)t, loads++, on_at_load |= rt_battle_spoils_on(), 0; }
const char *folder_text(const FolderTexts *t, int i) { return t->use[i].name; }
const RtLoaded *ldr_module(int i) { return i == 0 && there ? &module : NULL; }
static uint64_t now_ms = 1000;
uint64_t plat_now_ns(void) { return now_ms * 1000000u; }
const char *ov_language(void) { return "en-US"; }
uint32_t mod_state_loads(void) { return 0; }
int movie_playing(void) { return 0; }
int rt_world_loaded(void) { return 0; }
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
    if (!rt_spoils_list_view(&V, L, SHOWN) || V.items != 129 || V.lines > SHOWN - 10 || V.len_ms - V.t_ms > paces[1].most_ms + 3000 ||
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

// Copies sold: only those past a full stack, at the game's 99 and at Bigger Item Stacks' 255 (2.0.0 only).
static void sold(void) {
    static const struct { int bigger; uint32_t ty, had, n, sold; } t[] = {
        {0, 26, 98, 5, 4}, {0, 26, 99, 5, 5}, {0, 26, 94, 5, 0}, {0, 26, 200, 5, 5},   // 200: held since the mod was on
        {1, 26, 98, 5, 0}, {1, 26, 253, 5, 3}, {1, 26, 250, 5, 0}, {1, 26, 255, 5, 5},
        {1, 29, 255, 5, 0}, {0, 1, 99, 5, 0}};   // precious items and gear are never sold
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
        if (t[i].bigger && !rt_stack_size_available()) continue;
        bigger = t[i].bigger, version++;
        const uint32_t got = copies_sold(t[i].ty, t[i].had, t[i].n);
        if (got != t[i].sold) fails++, printf("FAIL sold: %u + %u of type %u, mod %d: %u, wanted %u\n", t[i].had, t[i].n, t[i].ty, bigger, got, t[i].sold);
    }
    bigger = 0, version++;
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

// The mod's own settings, through its page: what each choice does to a fight's lines, their times and cards.
static void choose(const char *time, const char *items, const char *gear) {
    chosen[0] = time, chosen[1] = items, chosen[2] = gear, pages++, rt_battle_spoils_update();
    now_ms += 600000;   // whatever was up is over
}
static void loot(const char *name, int rarity, uint32_t type, int key, int traits, uint32_t sold) {
    RtSpoilsGear g = {.known = traits >= 0, .level = 10, .traits = traits < 0 ? 0 : traits};
    for (int i = 0; i < g.traits; i++) snprintf(g.trait[i], sizeof g.trait[i], "trait %d", i);
    list_add(name, rarity, type << 13 | 1, 10, key, 0, traits >= 0 ? &g : NULL);
    for (int i = 0; i < n_list; i++)
        if (sold && !strcmp(list[i].name, name)) list[i].sold = sold, list[i].credits = 10 * sold;
}
static void haul(void) {   // 7 items: a key item, an Intergalactic and a Rare gun, the Rare one again with other traits, two materials
    n_list = n_more = 0;
    loot("fur", 1, MATERIAL, 0, -1, 0), loot("gun", 2, 6, 0, 1, 0), loot("gun", 2, 6, 0, 2, 0), loot("blade", LEGENDARY, 15, 0, 3, 0);
    loot("prime", PRIME, 6, 0, 3, 0), loot("letter", 1, PRECIOUS, 1, -1, 0), loot("ore", 1, MATERIAL, 0, -1, 1);
    list_show(7), now_ms += DELAY_MS;
}
static void times(const char *what, int n, const uint32_t *ms) {
    for (int i = 0; i < n; i++)
        if (L[i].ms + 1 < ms[i] || L[i].ms > ms[i] + 1) fails++, printf("FAIL %s: row %d (%s) %u ms, wanted %u\n", what, i, L[i].name, L[i].ms, ms[i]);
}
static int card_count(void) {
    int n = 0;
    for (int i = 0; i < V.lines; i++) n += L[i].gear.known;
    return n;
}
static void choices(void) {
    if (!rt_battle_spoils_available()) return;   // never on: never read
    set("streamlined");
    // the page not read, unknown choices and the defaults: all as before there were settings
    static const char *const same[3][3] = {{NULL, NULL, NULL}, {"quick", "", "x"}, {"normal", "all", "all"}};
    for (int i = 0; i < 3; i++) {
        choose(same[i][0], same[i][1], same[i][2]), haul(), panel("defaults", 7, 7, 1);
        times("defaults", 7, (const uint32_t[]){1600, 2400, 800, 1600, 2000, 2400, 800});
        if (card_count() != 4 || V.sold != 1 || V.sold_credits != 10) fails++, printf("FAIL defaults: %d cards, %u sold\n", card_count(), V.sold);
    }
    choose("brief", "all", "all"), haul(), panel("brief", 7, 7, 1);   // the line with a sold copy keeps its 0.8 s
    times("brief", 7, (const uint32_t[]){960, 1440, 480, 960, 1200, 1440, 800});
    choose("long", "all", "all"), haul(), panel("long", 7, 7, 1);
    times("long", 7, (const uint32_t[]){2800, 4200, 1400, 2800, 3500, 4200, 1400});
    // the shortest and the longest list at each
    static const struct { const char *time; uint32_t least, most; } ends[] = {{"brief", 1440, 12000}, {"normal", 2400, 20000}, {"long", 4200, 35000}};
    for (int i = 0; i < 3; i++) {
        choose(ends[i].time, "all", "all"), fight(1, (const char *const[]){"a"}), now_ms += DELAY_MS;
        panel("short", 1, 1, 0), times("short", 1, &ends[i].least);
        now_ms += 600000, n_list = n_more = 0;
        char b[16];
        for (int j = 0; j < LINES; j++) snprintf(b, sizeof b, "item %d", j), add(b, 1, 0);
        list_show(LINES), now_ms += DELAY_MS, panel("long list", LINES, LINES, 0);
        uint32_t run = V.len_ms - IN_MS - HOLD_MS - OUT_MS;
        if (run > ends[i].most || run + LINES < ends[i].most) fails++, printf("FAIL long list: %s, %u ms\n", ends[i].time, run);
    }

    choose("normal", "all", "prime"), haul(), panel("prime", 6, 7, 1), row("prime", 3, "gun", 2);   // the two Rare guns look the same now
    times("prime", 6, (const uint32_t[]){1600, 2400, 800, 800, 2400, 800});
    if (card_count() != 2 || !L[1].gear.known || L[3].gear.known) fails++, printf("FAIL prime: %d cards\n", card_count());
    choose("normal", "all", "off"), haul(), panel("no cards", 6, 7, 1);
    times("no cards", 6, (const uint32_t[]){1600, 1600, 800, 800, 800, 800});
    if (card_count()) fails++, printf("FAIL no cards: %d\n", card_count());

    choose("normal", "no_materials", "all"), haul(), panel("no materials", 5, 7, 1);
    row("no materials", 0, "letter", 1), row("no materials", 1, "blade", 1);
    for (int i = 0; i < V.lines; i++)
        if (!strcmp(L[i].name, "fur") || !strcmp(L[i].name, "ore")) fails++, puts("FAIL no materials: one is listed");
    if (V.sold != 1 || V.sold_credits != 10) fails++, puts("FAIL no materials: the sold copy isn't counted");
    // more materials while it is up, also as it fades: the counts go up, nothing else moves
    for (int i = 0; i < 2; i++) {
        uint32_t len = V.len_ms, items = V.items, sold = V.sold;
        int batch = V.batch;
        if (i) now_ms = shown_at + V.len_ms - 100;
        n_list = n_more = 0, loot("fur", 1, MATERIAL, 0, -1, 2), list_show(3);
        panel("materials join", 5, items + 3, 1);
        if (V.len_ms != len || V.sold != sold + 2 || V.batch == batch) fails++, printf("FAIL materials join: %u ms, %u sold\n", V.len_ms, V.sold);
    }
    now_ms += 600000, n_list = n_more = 0, loot("fur", 1, MATERIAL, 0, -1, 0), list_show(1);   // nothing else: no panel at all
    if (rt_spoils_list_live()) fails++, puts("FAIL no materials: a panel for a fight that gave only those");
    now_ms += DELAY_MS;
    if (rt_spoils_list_view(&V, L, SHOWN)) fails++, puts("FAIL no materials: an empty panel");
    haul(), panel("after it", 5, 7, 1);   // and its count isn't carried over
    n_list = n_more = 0;   // a full list: materials that aren't shown give up their lines first
    char b[16];
    for (int i = 0; i < LINES; i++) snprintf(b, sizeof b, "mat %d", i), loot(b, i ? 1 : LEGENDARY, MATERIAL, 0, -1, 0);
    loot("gun", 1, 6, 0, 0, 0), count("full of materials", LINES, 1), want("full of materials", 0, "gun", 1);

    choose("normal", "none", "all"), haul();
    if (rt_spoils_list_live() || rt_spoils_list_view(&V, L, SHOWN)) fails++, puts("FAIL none: a panel");
    choose("normal", "all", "all"), haul();   // a change while a list is up: its lines keep their times and cards
    chosen[0] = "long", chosen[2] = "off", pages++, rt_battle_spoils_update();
    panel("changed while up", 7, 7, 1), times("changed while up", 7, (const uint32_t[]){1600, 2400, 800, 1600, 2000, 2400, 800});
    if (card_count() != 4) fails++, puts("FAIL changed while up: a card went");
    chosen[0] = "brief", rt_battle_spoils_update();   // no new version: not read
    if (pace != 2) fails++, puts("FAIL read without a change");
    choose(NULL, NULL, NULL), set("original"), n_list = n_more = 0;
}

static void settings(void) {
    const int has = rt_battle_spoils_available();
    module.base = (uint64_t)(uintptr_t)calloc(1, 0x2800000);
    if (!module.base) { fails++, puts("FAIL: no memory"); return; }
    hooks("before the first present", 0);
    setting = "streamlined", there = 0;   // the mod is on, the module not loaded yet
    rt_battle_spoils_update(), hooks("no module yet", 0);
    there = 1, rt_battle_spoils_update(), hooks("on from the start", has);
    if (loads != has || on_at_load) fails++, printf("FAIL texts: read %d times, on %d\n", loads, on_at_load);
    env_word = "original", set("streamlined"), hooks("the environment turns it off", 0);
    env_word = "take_all", set("streamlined"), hooks("an old word", 0);
    env_word = "streamlined", set("original"), hooks("the environment turns it on", has);
    env_word = NULL;
    set("original"), hooks("original", 0);
    set("streamlined"), hooks("streamlined", has);
    setting = "original", rt_battle_spoils_update(), hooks("no new version", has);   // not a change: not read
    set("original");
    if (loads != has) fails++, printf("FAIL texts: read %d times\n", loads);
}

int main(void) {
    settings();
    choices();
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
    printf("battle spoils %s: %d failing\n", GAME, fails);
    return fails != 0;
}
