// Battle Spoils, the mod battle-spoils (its folder: docs/mod-folders.md). XCX_BATTLE_SPOILS (streamlined, or original for off) in
// the environment overrides its switch. While it is on ("Streamlined"; off is "Original", the game as it is) the loot is taken
// without showing the Battle Spoils window (the hooks are recomp/battle_spoils.py's, for the 2.0.0 build). The window's
// object still loads and runs its first step (main+0x79c830 step 1: reads the spoils, locks the input). Its opening
// animation is skipped, and at step 2 the game's own pieces run at once: for each chest "next chest" (main+0x60af78)
// and "open it" (main+0x79f320, which also counts the gold ones), then Take All's hand-over (main+0x79f0c0) and what
// follows it (main+0x79e590, main+0x40e600), then step 21, the window's own closing. What was taken is kept for the
// panel that lists it (spoils_list.h, ui/spoils_panel.cpp).
#include "folder_text.h"
#include "game_field.h"
#include "host.h"
#include "mod_state.h"
#include "mod_switch.h"
#include "ov.h"
#include "platform/platform.h"
#include "spoils_list.h"
#include "stack_size.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

extern const char rt_game_name[];

enum {
    STEP = 0x79c60, PIECE = 0x90, ITEMS = 0x38e0, ITEM = 0xc8, N_ITEMS = 0x79b80, MENU = 0x1dfb608,
    NEXT_CHEST = 0x60af78, OPEN_CHEST = 0x79f320, GIVE = 0x79f0c0, AFTER = 0x79e590, DONE = 0x40e600,
    CLOSING = 21, MAX_CHESTS = 32, TEXT = 0x3de0e4, TABLE_LISTS = 0x2705c80, RECORDS = (N_ITEMS - ITEMS) / ITEM,
    C_GROUPS = 0x14508, C_GROUP = 0x1040, C_RECS = 0x1038, C_REC = 0x178, C_N = 0x168, C_TAKEN = 0x170,
    MAX_GROUPS = C_GROUPS / C_GROUP, MAX_RECS = (C_RECS - 0x10) / C_REC, MAX_ENTRIES = (C_N - 8) / 32, TABLES = 24,
    G_DATA = 0x1dc1408, BOX_STACKS = 0x69000, BOX_END = 0x72e00, PRIME = 4, LEGENDARY = 5, MATERIAL = 26, PRECIOUS = 29,
    CHESTS = 0x1f7ac48, LINES = 64, SHOWN = SPOILS_SHOWN, PASSED = 3, DELAY_MS = 500, IN_MS = 250, HOLD_MS = 500,
    OUT_MS = 450, STEP_MS = 800, MIN_RUN_MS = 2400, AWAY_MS = 150, BACK_MS = 250,
    G_FLAGS = 0x1df5960, TRAVEL = 0x80000, FULL_BAG = 0x400, LAND_FRAMES = 6, SCREEN_OBJ = 0x1fefb70, SCREEN_MENU = 4,
    EVENT_STATE = 0x1fefaf4, EVENT_CUTSCENE = 2,
};

static int on;
static uint64_t base;

// "Sold" is ours: the game only has whole notices of a sale. In the game's language, from the mod's folder.
#define SPOILS_TEXTS(X) X(T_SOLD, "sold", NULL)
enum { SPOILS_TEXTS(FOLDER_TEXT_ID) T_COUNT };
static const FolderTextUse uses[T_COUNT] = {SPOILS_TEXTS(FOLDER_TEXT_USE)};
static FolderTexts texts = {"battle-spoils", FOLDER_TEXT_GAME, uses, T_COUNT, NULL};

int rt_battle_spoils_on(void) { return __atomic_load_n(&on, __ATOMIC_ACQUIRE); }
int rt_battle_spoils_available(void) {   // the build the hooks are for
    static int is = -1;
    if (is < 0) is = !strcmp(rt_game_name, "2.0.0");
    return is;
}

// The mod's settings page: how long a line stays, which lines there are, which gear has a card. The present's thread
// reads them, the game's uses them for the lines a fight adds (list_show), so a change counts from the next loot.
enum { LIST_NONE, LIST_NO_MATERIALS, LIST_ALL };
enum { CARD_NONE, CARD_PRIME, CARD_ALL };
static const struct { float time; uint32_t most_ms; } paces[] = {{0.6f, 12000}, {1, 20000}, {1.75f, 35000}};   // brief, normal, long
static int pace = 1, listed = LIST_ALL, cards = CARD_ALL;

static int choice(const ModSwitch *mod, const char *field, const char *const options[3], int def) {
    char all[48], v[16];
    snprintf(all, sizeof all, "%s|%s|%s", options[0], options[1], options[2]);
    mod_switch_choice(mod, field, NULL, all, options[def], v, sizeof v);
    for (int i = 0; i < 3; i++)
        if (!strcmp(v, options[i])) return i;
    return def;
}

static void choices_read(const ModSwitch *mod) {
    static const char *const times[3] = {"brief", "normal", "long"}, *const items[3] = {"none", "no_materials", "all"},
                      *const gear[3] = {"off", "prime", "all"};
    static uint32_t ver;
    static int read;
    const uint32_t now = mod_switch_choices_version();   // before the choices: a change in between is read at the next call
    if (read && now == ver) return;
    const int p = choice(mod, "time", times, 1), l = choice(mod, "items", items, LIST_ALL), g = choice(mod, "cards", gear, CARD_ALL);
    if (p != pace || l != listed || g != cards) rt_log("battle spoils: time %s, items %s, cards %s", times[p], items[l], gear[g]);
    __atomic_store_n(&pace, p, __ATOMIC_RELAXED);
    __atomic_store_n(&listed, l, __ATOMIC_RELAXED);
    __atomic_store_n(&cards, g, __ATOMIC_RELAXED);
    ver = now, read = 1;
}

static void coming_read(uint64_t m);
static void glyphs_read(void);
static void list_hold(int hold, uint32_t loads);
static int field_hidden(void);
static uint64_t shown_at, held_at;   // below: the list's start and when it began to wait (0: none)

void rt_battle_spoils_update(void) {
    static ModSwitch mod = {.feature = "battle-spoils", .env = "XCX_BATTLE_SPOILS", .on_words = "streamlined"};
    if (!base) {
        const RtLoaded *m = rt_battle_spoils_available() ? ldr_module(0) : NULL;
        if (!m) return;
        base = m->base;
    }
    static int read;   // in the world: the game's text is in since the title; the load hides the font being made
    if (__atomic_load_n(&on, __ATOMIC_ACQUIRE)) {
        coming_read(base + CHESTS);
        if (!read && rt_world_loaded()) read = 1, glyphs_read();
    }
    if (__atomic_load_n(&on, __ATOMIC_RELAXED) || shown_at || held_at) list_hold(field_hidden(), mod_state_loads());
    const int want = mod_switch_on(&mod);
    if (want) choices_read(&mod);   // before on: the first fight has them
    if (want == on) return;
    static int loaded;
    if (!loaded) loaded = 1, folder_texts_load(&texts);   // on comes only once, so before the panel or its font asks for them
    rt_log("battle spoils: %s", want ? "streamlined" : "original");
    __atomic_store_n(&on, want, __ATOMIC_RELEASE);
}

// What one fight gave, equal lines as one with a count: one line per item name and rarity, and per set of
// battle traits.
typedef struct { char name[96]; uint32_t n, word, price, sold, credits, ms; int rarity, key, icon; RtSpoilsGear gear; } Line;
static Line list[LINES];
static int n_list, n_more;

// The list shown instead (ui/spoils_panel.cpp). It starts DELAY_MS after the take: a fade in, a hold of HOLD_MS on the
// first line before the reel moves (on top of that line's own time), each line for its time (ms) and a fade out. A line
// has STEP_MS, a key item or a legendary twice that. A short list takes at least MIN_RUN_MS; what is still to come, at
// most 20 s. The setting "time" makes all three shorter or longer (paces). A fight won while it is up adds its lines at
// the bottom and its totals to the header's; lines long past go.
static Line shown[SHOWN];
static int n_shown, shown_batch;
static uint32_t all_items, all_sold, all_credits, all_keys;
// shown_at: ms the panel starts on its own clock (list_now), 0 none
static char shown_lock;     // the game's thread adds, the overlay's reads; both only copy under it

static void lock(void) { while (__atomic_test_and_set(&shown_lock, __ATOMIC_ACQUIRE)) {} }
static void unlock(void) { __atomic_clear(&shown_lock, __ATOMIC_RELEASE); }

// The panel waits while the field is away (a load or a fast travel, the map or a menu, the sale when the bag is full,
// a cutscene): it goes, its clock stands still, and it comes back where it was. Another save loaded: the list goes.
static uint64_t back_at, held_ms;   // when it last came back (held_at: since when it waits); how long it ever waited

static uint64_t list_now(void) { return (held_at ? held_at : plat_now_ms()) - held_ms; }

static void list_hold(int hold, uint32_t loads) {
    static uint32_t seen;
    lock();
    uint64_t now = plat_now_ms();
    if (hold && !held_at) held_at = now;
    else if (!hold && held_at) held_ms += now - held_at, held_at = 0, back_at = now;
    if (loads != seen) seen = loads, shown_at = 0;
    unlock();
}

static float list_there(void) {   // 1 up, 0 away
    uint64_t now = plat_now_ms(), t = now - (held_at ? held_at : back_at);
    float f = held_at ? 1 - (float)t / AWAY_MS : back_at ? (float)t / BACK_MS : 1;
    return f < 0 ? 0 : f > 1 ? 1 : f;
}

static int field_hidden(void) {
    uint64_t f = *(volatile uint64_t *)(base + G_FLAGS), s = *(volatile uint64_t *)(base + SCREEN_OBJ);
    return (f && *(volatile uint32_t *)(f + 0x10) & (TRAVEL | FULL_BAG)) ||
           (s && *(volatile uint32_t *)(s + 0xb0) == SCREEN_MENU) ||
           *(volatile uint32_t *)(base + EVENT_STATE) >= EVENT_CUTSCENE || movie_playing();
}

// gear stays long enough to read its card: longer with each trait
static float line_weight(const Line *l) {
    float w = l->key || l->rarity >= LEGENDARY ? 2.0f : 1.0f;
    float card = l->gear.known ? 1.5f + 0.5f * (float)l->gear.traits : 0;
    return card > w ? card : w;
}

// A line's time before the whole list is fitted. The Sold tag comes in over 0.4 s: such a line gets STEP_MS or more here.
static float line_ms(const Line *l, float time) {
    float ms = line_weight(l) * STEP_MS * time;
    return l->sold && ms < STEP_MS ? STEP_MS : ms;
}

static int line_material(const Line *l) { return (l->word >> 13 & 63) == MATERIAL; }

static uint32_t run_ms(void) {
    uint32_t t = 0;
    for (int i = 0; i < n_shown; i++) t += shown[i].ms;
    return t;
}

// The chests of a fight that still goes on: the game makes an enemy's when it falls and hands them over when the battle
// ends. The header counts them from then on; their lines come with the hand-over, which then counts them itself. The
// manager m (main+0x1f7ac48): a group of 0x1040 bytes per enemy, their number at +0x14508; in a group records of 0x178
// bytes from +0x10, their number at +0x1038; in a record entries of 32 bytes from +8 (the item's type in bits 0-7),
// their number at +0x168, and a byte at +0x170 once it is taken.
static uint32_t coming_items, coming_keys;
static int coming_taken;   // the chests there are were taken: not counted again until they are gone

static void coming_read(uint64_t m) {
    uint32_t items = 0, keys = 0;
    uint64_t groups = *(volatile uint64_t *)(m + C_GROUPS);   // the game's room: 20 groups of 11 records of 11 entries
    for (uint64_t g = 0; g < groups && g < MAX_GROUPS; g++) {
        uint64_t at = m + g * C_GROUP, recs = *(volatile uint64_t *)(at + C_RECS);
        for (uint64_t r = 0; r < recs && r < MAX_RECS; r++) {
            uint64_t rec = at + 0x10 + r * C_REC, n = *(volatile uint64_t *)(rec + C_N);
            if (*(volatile uint8_t *)(rec + C_TAKEN)) continue;
            for (uint64_t e = 0; e < n && e < MAX_ENTRIES; e++)
                items++, keys += (*(volatile uint32_t *)(rec + 8 + e * 32) & 0xff) == PRECIOUS;
        }
    }
    lock();
    if (!groups) coming_taken = 0;
    if (coming_taken) items = keys = 0;
    int more = items > coming_items;
    coming_items = items, coming_keys = keys;
    unlock();
    if (more) rt_log("battle spoils: %u item(s) to come", items);
}

static int shown_live(uint64_t now) { return shown_at && now < shown_at + IN_MS + HOLD_MS + run_ms() + OUT_MS; }

static int same_line(const Line *a, const Line *b) {
    return a->rarity == b->rarity && !strcmp(a->name, b->name) && !memcmp(&a->gear, &b->gear, sizeof a->gear);
}

// This fight's lines (list) onto the panel, but for those the settings leave out: they only count in the header. A fight
// with none to show brings no panel up, and leaves the lines and the time of one that is up as they are.
static void list_show(uint32_t items) {
    static Line now_in[LINES];
    const int which = __atomic_load_n(&listed, __ATOMIC_RELAXED), card = __atomic_load_n(&cards, __ATOMIC_RELAXED),
              speed = __atomic_load_n(&pace, __ATOMIC_RELAXED);
    uint32_t sold = 0, credits = 0, keys = 0;
    int n = 0;
    for (int i = 0; i < n_list; i++) {
        const Line *l = &list[i];
        sold += l->sold, credits += l->credits, keys += l->key ? l->n : 0;
        if (which == LIST_NONE || (which == LIST_NO_MATERIALS && line_material(l))) continue;
        now_in[n] = *l;
        // no card: the line is as any other, and pieces that only differ in what the card says share one
        if (card == CARD_NONE || (card == CARD_PRIME && l->rarity < PRIME)) memset(&now_in[n].gear, 0, sizeof now_in[n].gear);
        n++;
    }
    lock();
    uint64_t now = list_now();
    const int live = shown_live(now);
    coming_items = coming_keys = 0, coming_taken = 1;
    if (!live) all_items = all_sold = all_credits = all_keys = 0;
    all_items += items, all_sold += sold, all_credits += credits, all_keys += keys;
    if (!n) {
        shown_batch += live;
        unlock();
        rt_log("battle spoils: none of %d line(s) listed", n_list);
        return;
    }
    int k = -1;   // the line in focus
    if (live) {
        int64_t t = (int64_t)(now - shown_at) - IN_MS - HOLD_MS;
        for (k = 0; k + 1 < n_shown && t >= (int64_t)shown[k].ms; k++) t -= shown[k].ms;
        if (t > (int64_t)shown[k].ms) shown[k].ms = (uint32_t)t;   // fading out already: the first new line follows now
        int gone = k - PASSED;
        if (gone > 0) {
            for (int i = 0; i < gone; i++) shown_at += shown[i].ms;
            memmove(shown, shown + gone, (size_t)(n_shown - gone) * sizeof *shown);
            n_shown -= gone, k = PASSED;
        }
    } else {
        n_shown = 0;
        shown_at = now + DELAY_MS;
    }
    for (int i = 0; i < n; i++) {
        const Line *l = &now_in[i];
        int j = k + 1;   // the same item still to come: one line
        while (j < n_shown && !same_line(&shown[j], l)) j++;
        if (j == SHOWN) continue;
        if (j == n_shown) shown[n_shown++] = *l;
        else shown[j].n += l->n, shown[j].sold += l->sold, shown[j].credits += l->credits;
    }
    const float time = paces[speed].time, most = (float)paces[speed].most_ms, least = MIN_RUN_MS * time;
    float sum = 0;
    for (int i = k + 1; i < n_shown; i++) sum += line_ms(&shown[i], time);
    float f = sum > most ? most / sum : k < 0 && sum < least && sum > 0 ? least / sum : 1;
    for (int i = k + 1; i < n_shown; i++) shown[i].ms = (uint32_t)(line_ms(&shown[i], time) * f);
    shown_batch++;
    const uint32_t to_go = (uint32_t)(shown_at + IN_MS + HOLD_MS + run_ms() + OUT_MS - now);
    unlock();
    rt_log("battle spoils: %d of %d line(s) listed, %u ms to go", n, n_list, to_go);
}

int rt_spoils_list_live(void) {
    lock();
    int live = shown_live(list_now()) && list_there() > 0;   // waiting to start counts as live
    unlock();
    return live;
}

int rt_spoils_list_view(RtSpoilsView *v, RtSpoilsLine *l, int max) {
    lock();
    uint64_t now = list_now();
    float there = list_there();
    int up = shown_live(now) && now >= shown_at && there > 0;
    if (up) {
        *v = (RtSpoilsView){.t_ms = (uint32_t)(now - shown_at), .len_ms = IN_MS + HOLD_MS + run_ms() + OUT_MS,
                            .in_ms = IN_MS, .hold_ms = HOLD_MS, .out_ms = OUT_MS, .there = there, .lines = n_shown,
                            .batch = shown_batch, .items = all_items + coming_items, .sold = all_sold,
                            .sold_credits = all_credits, .keys = all_keys + coming_keys};
        for (int i = 0; l && i < n_shown && i < max; i++) {
            const Line *f = &shown[i];
            memcpy(l[i].name, f->name, sizeof l[i].name);
            l[i].count = f->n, l[i].sold = f->sold, l[i].credits = f->credits;
            l[i].rarity = f->rarity, l[i].key = f->key, l[i].icon = f->icon, l[i].ms = f->ms;
            l[i].gear = f->gear;
        }
    }
    unlock();
    return up;
}

// Key items first, then legendaries, then the rest, each in the order they came. A full list gives up its last ordinary
// line for one of the first two. Materials the settings leave out come last, so they never take another item's line.
static int list_rank(const Line *l) {
    if (line_material(l) && __atomic_load_n(&listed, __ATOMIC_RELAXED) == LIST_NO_MATERIALS) return 3;
    return l->key ? 0 : l->rarity >= LEGENDARY ? 1 : 2;
}

static void list_add(const char *name, int rarity, uint32_t word, uint32_t price, int key, int icon,
                     const RtSpoilsGear *gear) {
    static const RtSpoilsGear none;
    if (!gear) gear = &none;
    for (int i = 0; i < n_list; i++)
        if (list[i].rarity == rarity && !strncmp(list[i].name, name, sizeof list[i].name - 1) &&
            !memcmp(&list[i].gear, gear, sizeof *gear)) {
            list[i].n++;
            return;
        }
    const Line one = {.word = word, .key = key, .rarity = rarity};
    int rank = list_rank(&one), at = 0;
    if (n_list == LINES) {
        if (rank >= list_rank(&list[LINES - 1])) { n_more++; return; }
        n_more += (int)list[--n_list].n;
    }
    while (at < n_list && list_rank(&list[at]) <= rank) at++;
    memmove(&list[at + 1], &list[at], (size_t)(n_list - at) * sizeof list[0]);
    memset(&list[at], 0, sizeof list[at]);
    snprintf(list[at].name, sizeof list[at].name, "%s", name);
    list[at].rarity = rarity;
    list[at].word = word;
    list[at].price = price;
    list[at].key = key;
    list[at].icon = icon;
    list[at].gear = *gear;
    list[at].n = 1;
    n_list++;
}

// How many of each line's stacked item (types 20-31: materials and the like) the box holds now: its entry's count,
// bits 19-26 as the game's own add reads it (main+0x13d0c4), in one pass over the box. The bits above are not part of
// it: 31 is set once the item was looked at, the others are not traced. 0 for gear or an item not held.
static void held(uint64_t gd, uint32_t *had) {
    for (int i = 0; i < n_list; i++) had[i] = 0;
    if (!gd) return;
    for (uint32_t o = BOX_STACKS; o < BOX_END; o += 4) {
        uint32_t e = *(volatile uint32_t *)(gd + o);
        if (!(e & 0x7ffff)) continue;
        for (int i = 0; i < n_list; i++) {
            uint32_t w = list[i].word, t = w >> 13 & 63;
            if (t >= 20 && t <= 31 && (e & 0x7ffff) == (w & 0x7ffff) && (e >> 19 & 255) > had[i]) had[i] = e >> 19 & 255;
        }
    }
}

static uint64_t rd64(uint64_t a) { return *(volatile uint64_t *)a; }
static uint32_t rd32(uint64_t a) { return *(volatile uint32_t *)a; }

// The panel's words, the game's own in the player's language: rows of its text tables (a table's name hash, a row id).
// The loaded tables are in three lists at main+0x2705c80, {count, pointer to {first, last} of {hash, table} pairs}.
static const struct { uint32_t table, row; } words_at[SPOILS_WORDS] = {
    [SPOILS_TITLE] = {0xd4ee20d2, 2774}, [SPOILS_ITEMS] = {0xd4ee20d2, 5392},
    [SPOILS_KEYS] = {0xd4ee20d2, 867}, [SPOILS_KEY] = {0xd4ee20d2, 1194}, [SPOILS_LEGENDARY] = {0xd4ee20d2, 1181},
    [SPOILS_PRIME] = {0xd4ee20d2, 1182}, [SPOILS_UNIQUE] = {0xd4ee20d2, 1183}, [SPOILS_RARE] = {0xd4ee20d2, 1184},
    [SPOILS_COMMON] = {0xd4ee20d2, 1185}, [SPOILS_ATTACK] = {0xd4ee20d2, 2529}, [SPOILS_DEFENSE] = {0xd4ee20d2, 2535},
    [SPOILS_LV] = {0xd4ee20d2, 2533},
};
static char words[SPOILS_WORDS][64];   // filled before the list is shown

const char *rt_spoils_list_word(int w) { return w >= 0 && w < SPOILS_WORDS ? words[w] : ""; }

// A text table by its name's hash, from the three lists the game's own text lookup (main+0x3de0e4) takes its tables
// from. sim_tables.c (sim_table_number) looks through the data tables' list instead, which these are not read from.
static uint64_t table_of(uint32_t hash) {
    for (int l = 0; l < 3; l++) {
        uint64_t at = base + TABLE_LISTS + 16 * (uint64_t)l, range = rd64(at) ? rd64(at + 8) : 0;
        if (!range) continue;
        for (uint64_t p = rd64(range), end = rd64(range + 8); p < end; p += 16)
            if (rd32(p) == hash) return rd64(p + 8);
    }
    return 0;
}

// The characters the panel may show that the overlay's own font (Latin, Cyrillic) lacks, for the overlay to add from a
// system font: those of the game's own names, about a thousand in Japanese or Chinese, the French oe. Read once from
// the text tables the names come from, and from any other table an item's name turns out to come from.
static uint32_t glyphs[SPOILS_GLYPH_WORDS], glyphs_gen;

static void glyphs_text(const char *s, size_t n) {   // gathered apart, then added under the lock in one go
    static uint32_t found[SPOILS_GLYPH_WORDS];   // the step's thread and the present both come here: one at a time
    static char busy;
    while (__atomic_test_and_set(&busy, __ATOMIC_ACQUIRE)) {}
    uint32_t more = 0;
    memset(found, 0, sizeof found);
    for (size_t i = 0; i + 1 < n; i++) {
        const uint8_t *u = (const uint8_t *)s + i;
        uint32_t c = 0;
        if ((u[0] & 0xe0) == 0xc0 && (u[1] & 0xc0) == 0x80) c = (u[0] & 0x1fu) << 6 | (u[1] & 0x3fu), i += 1;
        else if ((u[0] & 0xf0) == 0xe0 && i + 2 < n && (u[1] & 0xc0) == 0x80 && (u[2] & 0xc0) == 0x80)
            c = (u[0] & 0xfu) << 12 | (u[1] & 0x3fu) << 6 | (u[2] & 0x3fu), i += 2;
        if (c < 0x100 || (c >= 0x400 && c < 0x530) || (c >= 0x2010 && c < 0x2028) || (c >= 0xd800 && c < 0xf900))
            continue;
        found[c / 32] |= 1u << c % 32, more = 1;
    }
    if (more) {
        lock();
        for (int w = 0; w < SPOILS_GLYPH_WORDS; w++)
            if (found[w] & ~glyphs[w]) glyphs[w] |= found[w], more = 2;
        if (more == 2) glyphs_gen++;
        unlock();
    }
    __atomic_clear(&busy, __ATOMIC_RELEASE);
}

// A text table (BDAT version 4): all its strings lie in one block. Called from the present (glyphs_read) and from the
// window's step (take), so the tables already read are kept under the lock.
static void glyphs_table(uint64_t t) {
    static uint64_t seen[TABLES];
    static int n_seen;
    if (!t || rd32(t) != 0x54414442) return;
    lock();
    int i = 0;
    while (i < n_seen && seen[i] != t) i++;
    int add = i == n_seen && n_seen < TABLES;
    if (add) seen[n_seen++] = t;
    unlock();
    if (i == TABLES) rt_log("battle spoils: %d text tables read already, no more", TABLES);
    if (!add) return;
    glyphs_text((const char *)(uintptr_t)(t + rd32(t + 40)), rd32(t + 44));
}

static void glyphs_read(void) {
    // The name tables of what a chest can hold (WPN_PcList_ms, AMR_PcList_ms, AMR_DlList_ms, WPN_DlList_ms,
    // ITM_MaterialList_ms, ITM_PreciousList_ms, ITM_BattleItem_ms, ITM_RareRscList_ms), gear's battle traits
    // (BattleSkill_ms, BattleSkill_DL_ms) and the menus' words (menu_program_ms), so the font is made once, behind
    // the load, not as the panel opens after a fight.
    static const uint32_t names[] = {0x1d7d9d73, 0xf6c72a5b, 0xdded5056, 0x9351ce85, 0x8d588d4b, 0x4452c8d7,
                                     0xa157a54a, 0xc2f5bb08, 0xe052d48f, 0xd0dbccab, 0xd4ee20d2};
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) glyphs_table(table_of(names[i]));
    const char *sold = folder_text(&texts, T_SOLD);
    glyphs_text(sold, strlen(sold));
}

uint32_t rt_spoils_list_glyphs(uint32_t *bits) {
    lock();
    uint32_t gen = glyphs_gen;
    if (bits) memcpy(bits, glyphs, sizeof glyphs);
    unlock();
    return gen;
}

// Read at the first fight (the language is set for the whole run); written under the lock before the first list is
// shown, so the overlay, which reads them only while a list is up, never sees them change.
static void words_read(Cpu *c) {
    if (words[SPOILS_TITLE][0]) return;
    const char *now = ov_language();
    char got[SPOILS_WORDS][sizeof words[0]];
    for (int w = 0; w < SPOILS_WORDS; w++) {
        uint64_t t = words_at[w].table ? table_of(words_at[w].table) : 0;
        uint64_t s = t ? rt_call(c, base + TEXT, 2, t, (uint64_t)words_at[w].row) : 0;
        snprintf(got[w], sizeof got[w], "%s", s ? (const char *)s : "");
    }
    snprintf(got[SPOILS_SOLD], sizeof got[SPOILS_SOLD], "%s", folder_text(&texts, T_SOLD));
    lock();
    memcpy(words, got, sizeof words);
    unlock();
    rt_log("battle spoils: the panel's words read (%s)", now ? now : "?");
}

// A number from a loaded table (BDAT version 4): the row with id row, the column with the name hash col. 0 when the
// table isn't laid out as this expects or has no such row or column.
static int table_cell(uint64_t t, uint32_t row, uint32_t col) {
    static const uint8_t size[] = {0, 1, 2, 4, 1, 2, 4};   // by type: u8 u16 u32 i8 i16 i32; other types are only skipped
    static const uint8_t skip[] = {0, 1, 2, 4, 1, 2, 4, 4, 4, 4, 1, 4, 1, 2};
    if (!t || rd32(t) != 0x54414442) return 0;   // "BDAT"
    uint32_t cols = rd32(t + 8), rows = rd32(t + 12), first = rd32(t + 16), defs = rd32(t + 24), at = rd32(t + 32),
             len = rd32(t + 36), names = rd32(t + 40), off = 0;
    if (row < first || row - first >= rows || cols > 300) return 0;
    for (uint32_t i = 0; i < cols; i++) {
        const uint8_t *d = (const uint8_t *)(uintptr_t)(t + defs + 3ull * i);
        if (d[0] >= sizeof skip) return 0;
        if (rd32(t + names + (d[1] | (uint32_t)d[2] << 8)) == col) {
            uint32_t v = 0;
            if (d[0] >= sizeof size || off + size[d[0]] > len) return 0;
            memcpy(&v, (const void *)(uintptr_t)(t + at + (uint64_t)(row - first) * len + off), size[d[0]]);
            return d[0] == 4 ? (int8_t)v : d[0] == 5 ? (int16_t)v : (int)v;
        }
        off += skip[d[0]];
    }
    return 0;
}

static void text_row(Cpu *c, uint32_t table, uint32_t row, char *out, size_t cap) {
    uint64_t t = row ? table_of(table) : 0, s = t ? rt_call(c, base + TEXT, 2, t, (uint64_t)row) : 0;
    snprintf(out, cap, "%s", s ? (const char *)s : "");
}

// A battle trait's amount, from its BTL_Enhance row: the effect's kind, its chance and its two parameters. Which of
// them the game's own description of the trait names, and as what, goes by the kind. "" for an effect without a number.
static void trait_amount(int kind, int chance, int p1, int p2, char *out, size_t cap) {
    static const struct { uint8_t kinds[16]; const char *sign; int from; const char *unit; } how[] = {
        {{1, 43}, "+", 2, ""}, {{2, 4, 46, 89}, "+", 2, "%"}, {{9, 10, 12, 35, 47, 49, 55, 62, 70, 72, 108, 141, 142}, "+", 1, ""},
        {{6, 7, 19, 28, 34, 36, 52, 61, 66, 67, 71, 106, 107, 111}, "+", 1, "%"},
        {{8, 11, 15, 18, 41, 42, 45, 64, 65, 76, 83}, "-", 1, "%"}, {{91}, "-", 2, "%"},
        {{32, 33, 74}, "", 0, "%"}, {{68, 95}, "", 1, "%"},   // a chance
        {{14}, "+", 1, " m"}, {{50, 80}, "+", 1, " s"}, {{79}, "+", 2, " s"}};
    *out = 0;
    for (size_t i = 0; kind > 0 && i < sizeof how / sizeof *how; i++)
        for (int j = 0; j < 16 && how[i].kinds[j]; j++)
            if (how[i].kinds[j] == kind)
                snprintf(out, cap, "%s%d%s", how[i].sign, how[i].from == 0 ? chance : how[i].from == 1 ? p1 : p2, how[i].unit);
}

// A piece of gear's card: its item type (1-5 ground armor, 6-7 ground weapons, 10-14 Skell armor, 15-19 Skell weapons),
// its row in that kind's table and its battle traits (rows of the ground or the Skell trait table, 0 none).
static void gear_read(Cpu *c, uint32_t type, uint32_t id, const uint16_t traits[SPOILS_TRAITS], RtSpoilsGear *g) {
    enum { UI_TEXT = 0xd4ee20d2, C_NAME = 0x25efa387, C_LEVEL = 0x96909221, C_DAMAGE = 0x1e689e67, C_DEFENSE = 0xf5797de2,
           C_WEIGHT = 0x64d99e5c, C_KIND = 0x56553282, C_EFFECT = 0x8ad512bf,
           E_KIND = 0x79f23513, E_CHANCE = 0x641e85bb, E_P1 = 0xc77651a3, E_P2 = 0xb5da0338 };
    memset(g, 0, sizeof *g);
    int skell = type >= 10, armor = skell ? type <= 14 : type <= 5;
    if (!type || type > 19 || type == 8 || type == 9) return;
    uint64_t t = table_of(skell ? armor ? 0xfa62ea66 : 0x36797290 : armor ? 0x69a6c37f : 0x6820913c);
    g->level = table_cell(t, id, C_LEVEL);
    if (g->level <= 0) return;
    g->known = 1;
    g->armor = armor;
    g->value = table_cell(t, id, armor ? C_DEFENSE : C_DAMAGE);
    // the game's names of the kinds lie in a row: Light, Medium, Heavy, BLADE, Skell ... Wear; Light to Heavy Armor;
    // the ground weapons; the five places a Skell weapon goes (the game's own pick: main+0x402244)
    uint32_t kind = (uint32_t)table_cell(t, id, armor ? C_WEIGHT : C_KIND), kinds = armor ? skell ? 3 : 6 : skell ? 5 : 13;
    if (kind >= 1 && kind <= kinds)
        text_row(c, UI_TEXT, (armor ? skell ? 3972 : 4300 : skell ? 3930 : 3917) + kind, g->type, sizeof g->type);
    uint64_t tt = table_of(skell ? 0xad2731cf : 0xb6c0c2f8), te = table_of(0x183c80ae);   // the traits, their effects
    for (int i = 0; i < SPOILS_TRAITS; i++) {
        uint32_t tr = traits[i] & 0xfff;
        if (!tr) continue;
        char *out = g->trait[g->traits];
        text_row(c, skell ? 0xd0dbccab : 0xe052d48f, (uint32_t)table_cell(tt, tr, C_NAME), out, sizeof g->trait[0]);
        if (!*out) continue;
        uint32_t e = (uint32_t)table_cell(tt, tr, C_EFFECT);
        trait_amount(table_cell(te, e, E_KIND), table_cell(te, e, E_CHANCE), table_cell(te, e, E_P1), table_cell(te, e, E_P2),
                     g->amount[g->traits], sizeof g->amount[0]);
        g->traits++;
    }
}

// Of n more copies of an item of type ty, how many the game sells: those past a full stack. Stacked kinds only; precious
// items (29, 30) never. A stack already past it (held since the mod was on) loses nothing.
static uint32_t copies_sold(uint32_t ty, uint32_t had, uint32_t n) {
    const uint32_t most = stack_size_of(ty), got = had + n;
    const uint32_t over = got > most && ty >= 20 && ty != 29 && ty != 30 ? got - most : 0;
    return over > n ? n : over;
}

static void take(Cpu *c, uint64_t win) {
    uint64_t piece = win + PIECE;
    int chests = 0;
    while (chests < MAX_CHESTS && (rt_call(c, base + NEXT_CHEST, 1, piece) & 1)) {
        rt_call(c, base + OPEN_CHEST, 1, win);
        chests++;
    }
    uint32_t n = rd32(win + N_ITEMS);
    rt_log("battle spoils: %d chest(s), %u item(s)", chests, n);
    n_list = n_more = 0;
    for (uint32_t i = 0; i < n && i < RECORDS; i++) {
        uint64_t r = win + ITEMS + (uint64_t)i * ITEM;
        uint32_t w = rd32(r + 0x80), kind = rd32(r + 0x28);
        // kind 1 and 2: a text table and its row; main+0x3de0e4 gives the string in the game's language
        uint64_t s = kind == 1 || kind == 2 ? rt_call(c, base + TEXT, 2, rd64(r), rd64(r + 8)) : 0;
        // +0x64: its icon, a cell of the game's item icon sheet (main+0x549f4c picks it by the item's type and row)
        // +0x60: the rarity, 1 Common, 2 Rare, 3 Unique, 4 Prime (gear: by its number of battle traits, 0-3;
        // main+0x401fe8) or 5 Intergalactic (some Skell gear, by its table); the window's row picks its colored bar
        // "lay01".."lay05" by it
        uint32_t rare = rd32(r + 0x60);
        int key = (w >> 13 & 63) == PRECIOUS;   // type 29: precious (key) items
        // +0x8c: for gear, its three battle traits, u16 each
        RtSpoilsGear gear;
        gear_read(c, w >> 13 & 63, w & 0x1fff, (const uint16_t *)(uintptr_t)(r + 0x8c), &gear);
        if (s) glyphs_table(rd64(r));
        if (s) list_add((const char *)s, rare >= 1 && rare <= 5 ? (int)rare : 1, w, rd32(r + 0x68), key, (int)(rd32(r + 0x64) & 0xffff),
                          &gear);
    }
    // what the box holds before the hand-over: past a full stack (99, or Bigger Item Stacks) the game sells the copies
    uint64_t gd = rd64(base + G_DATA);
    uint32_t had[LINES];
    held(gd, had);
    uint64_t some_left = rt_call(c, base + GIVE, 2, win, 0ull);
    // copies sold: what went over a full stack, at the record's price (+0x68; Fleecy Fur 10, matching the funds' rise, which
    // comes later, by battle step 0)
    for (int i = 0; i < n_list; i++) {
        list[i].sold = copies_sold(list[i].word >> 13 & 63, had[i], list[i].n);
        list[i].credits = list[i].sold * list[i].price;
    }
    for (int i = 0; i < n_list; i++)
        if (list[i].sold)
            rt_log("battle spoils: sold %u of item %u:%u for %u (had %u)", list[i].sold, list[i].word >> 13 & 63,
                   list[i].word & 0x1fff, list[i].credits, had[i]);
    words_read(c);
    glyphs_read();   // tables met only now (loaded late): the ones read already are passed over
    if (n_list) list_show(n);
    rt_log("battle spoils: given (%llu)", (unsigned long long)some_left & 1);
}

// The hand-over only queues the items; they are in the bag some frames later. The game waits that long too (step 10,
// for the layout), because what follows looks at the bag: gear that doesn't fit its list opens the game's "Your
// inventory is full" screen, and step 21 stands still until enough is sold there. So the window goes to step 21 at once
// and is held there for LAND_FRAMES before that look, a step it already waits in. A count of the window's steps, not a
// check of the bag: nothing tells when the last add event is handled. The step runs once a game frame, and in our runs
// six were enough for the full-bag screen to open right after the fight with every item counted (not traced further).
static void finish(Cpu *c, uint64_t win) {
    rt_call(c, base + AFTER, 1, win);
    uint64_t menu = rd64(base + MENU);
    if (menu) rt_call(c, base + DONE, 2, menu, 0ull);
    rt_log("battle spoils: looked at the bag");
}

// 1: the step is not run this frame.
// The switch as a window found it (at its step 1, before that step's calls) holds for the whole window, so a switch
// in the menu while one is up neither takes the loot from a window already drawn nor plays a closing it never opened.
static int window_on;

int rt_battle_spoils_step(Cpu *c) {
    static int landing;   // frames left before the look at the bag; runs out even if the mod is turned off
    uint64_t win = c->x[0];
    uint32_t s = rd32(win + STEP);
    if (s <= 1) {   // a new window: a landing left by one that went mid-way is dropped
        landing = 0;
        __atomic_store_n(&window_on, __atomic_load_n(&on, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
    }
    if (s && !__atomic_load_n(&window_on, __ATOMIC_ACQUIRE)) field_spoils_seen();   // the player sees it
    if (s <= 1) return 0;
    if (!landing && !__atomic_load_n(&window_on, __ATOMIC_ACQUIRE)) return 0;
    if (s != 2 && !(s == CLOSING && landing)) {
        landing = 0;
        return 0;
    }
    if (s == CLOSING && --landing) return 1;
    uint64_t x[19], lr = c->x[30];
    __uint128_t v[32];
    memcpy(x, c->x, sizeof x);
    memcpy(v, c->v, sizeof v);
    if (s == 2) take(c, win), *(volatile uint32_t *)(win + STEP) = CLOSING, landing = LAND_FRAMES;
    else finish(c, win);
    memcpy(c->x, x, sizeof x);
    memcpy(c->v, v, sizeof v);
    c->x[30] = lr;
    return s == 2;   // after the look, step 21 runs as in the game
}

// The layout's opening at step 1 and its closing at steps 19, 21 and 22: not played.
int rt_battle_spoils_open(Cpu *c) {
    if (!__atomic_load_n(&window_on, __ATOMIC_ACQUIRE)) return 0;
    uint64_t from = c->x[30] - base;
    return from == 0x79c95c || from == 0x79cde8 || from == 0x79ce30;
}

// The window's step 1 hides the HUD (main+0x40f4a4 with 1, after main+0x40d4fc) and its end shows it again: with no
// window to see, that only made the minimap and names blink. Not called from there; the end's call is left alone.
int rt_battle_spoils_hud(Cpu *c) {
    if (!__atomic_load_n(&window_on, __ATOMIC_ACQUIRE)) return 0;
    uint64_t from = c->x[30] - base;
    return from == 0x79c8d8 || from == 0x79c8e4;
}

// "Still moving?" at step 23, before the window goes: no.
int rt_battle_spoils_busy(Cpu *c) {
    if (!__atomic_load_n(&window_on, __ATOMIC_ACQUIRE) || c->x[30] - base != 0x79ce40) return 0;
    c->x[0] = 0;
    return 1;
}
