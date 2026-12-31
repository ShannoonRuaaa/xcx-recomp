// Pages mods open from the game's menu (mod_screen.h).
#include "mod_screen.h"
#include "host.h"
#include "input.h"
#include "mod_events.h"
#include "mod_feed.h"
#include "mod_ids.h"
#include "mod_json.h"
#include "mod_rules.h"
#include "mod_screen_row.h"
#include "mod_state.h"
#include "mod_status.h"
#include "mod_store.h"
#include "mod_texts.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "wasm_kit.h"
#include "wasm_lib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { STEPS = 100000, START_STEPS = 1000000, FILE_MAX = 1 << 20, PRESSES = 32, ROWS = MOD_ROWS_INTEL };
#define LOG "mod screen: "

typedef struct {
    int list;
    char id[64], folder[65], file[64], label[96];
} Row;

static int no_overlay;           // it could not be set up: nothing would show a page
static void let_go(void);

// ---- The rows (the menu's thread)
static const char *const lists[MOD_LISTS] = {[MOD_LIST_INTEL] = "intel"};
static Row rows[ROWS];
static int nrows;

static int count_of(const Row *all, int n, int list) {
    int k = 0;
    for (int i = 0; i < n; i++) k += all[i].list == list;
    return k;
}

// A folder's row, when the n rows before it leave room for one: 1. 0: it has none, and *why says why it can't have the one it asks for.
static int read_row(const char *folder, const Row *all, int n, Row *r, const char **why) {
    static const int room[MOD_LISTS] = {[MOD_LIST_INTEL] = MOD_ROWS_INTEL};
    char path[1300];
    uint64_t size = 0;
    *why = NULL;
    if (snprintf(path, sizeof path, "%s/%s/mod.json", romfs_mods_dir(), folder) >= (int)sizeof path) return 0;
    char *text = (char *)plat_file_read(path, &size);
    if (!text) return 0;
    *r = (Row){.list = -1};
    ModScreenRow at;
    if (mod_screen_row_read(text, size, &at, why) && count_of(all, n, at.list) == room[at.list]) *why = "that list has no room for another row";
    const int asked = at.list >= 0;
    free(text);
    if (!asked || *why) return 0;
    r->list = at.list;
    memcpy(r->label, at.label, sizeof r->label), memcpy(r->file, at.file, sizeof r->file);
    snprintf(r->folder, sizeof r->folder, "%s", folder);
    mod_ids_id_of(folder, r->id);
    return 1;
}

void mod_screen_rows_update(void) {
    static uint32_t gen = ~0u, switches;
    static char on[ROMFS_MODS_MAX][65];
    const uint32_t g = romfs_mods_generation(), s = mod_state_switches();
    if (g == gen && s == switches) return;
    gen = g, switches = s, nrows = 0;
    const int n = romfs_mods_enabled(on, ROMFS_MODS_MAX);
    for (int i = 0; i < n; i++) {
        Row r;
        const char *why;
        if (!read_row(on[i], rows, nrows, &r, &why)) continue;
        mod_texts_load(on[i]);
        rt_log(LOG "%s: a row in %s", r.id, lists[r.list]);
        rows[nrows++] = r;
    }
}

// The mods that get no row, told on the Mods tab: on the overlay's thread, as that tab is there before the game's menu is.
void mod_screen_watch(void) {
    static uint32_t gen = ~0u, switches, loads;
    static char on[ROMFS_MODS_MAX][65];
    static int noff;             // the first ones of on
    const uint32_t g = romfs_mods_generation(), s = mod_state_switches(), l = mod_state_save_loads();
    if (g == gen && s == switches && l == loads) return;
    const int listed = g != gen;
    if (listed) {
        Row all[ROWS], r;
        int count = 0;
        const int n = romfs_mods_enabled(on, ROMFS_MODS_MAX);
        noff = 0;
        for (int i = 0; i < n; i++) {
            const char *why;
            if (read_row(on[i], all, count, &r, &why)) { all[count++] = r; continue; }
            if (!why) continue;
            rt_log(LOG "%s/mod.json: \"menu\" has no row: %s", on[i], why);
            if (noff != i) memcpy(on[noff], on[i], sizeof on[0]);
            noff++;
        }
    }
    gen = g, switches = s, loads = l;
    for (int i = 0; i < noff; i++) mod_status_set(on[i], UI_MODS_STATUS_NO_ROW, NULL, 0);   // a line is one save's, and a switch takes it away
}

static Row *row_of(int list, int i) {
    for (int k = 0; k < nrows; k++)
        if (rows[k].list == list && !i--) return &rows[k];
    return NULL;
}
int mod_screen_rows(int list) { return __atomic_load_n(&no_overlay, __ATOMIC_ACQUIRE) ? 0 : count_of(rows, nrows, list); }

const char *mod_screen_label(int list, int i) {
    const Row *r = row_of(list, i);
    if (!r) return "";
    const size_t n = strlen(r->label);
    char name[sizeof r->label];
    if (r->label[0] != '{' || r->label[n - 1] != '}') return r->label;
    snprintf(name, sizeof name, "%.*s", (int)n - 2, r->label + 1);
    const char *t = mod_texts_get(r->folder, name);
    return t ? t : r->label;
}

// ---- The page's state
enum { P_LEFT = 1 << 12, P_UP = 1 << 13, P_RIGHT = 1 << 14, P_DOWN = 1 << 15, P_DIRS = P_LEFT | P_UP | P_RIGHT | P_DOWN, P_B = 2,
       P_ANY = 0xcf | 3 << 10 | P_DIRS /* what a page hears: A B X Y, L R, plus and minus, the arrows */ };
#define STALE_NS 500000000ull    // the menu stopped asking for this long: it went away under us
#define LEAVE_NS 1500000000ull   // B held this long leaves a page that does not answer to it
#define FADE 0.1f
enum { STALE_FRAMES = 30 };

static PlatMutex lock;           // now_row, opened, press, npress
static Row now_row;              // the page that is up
static uint32_t opened;          // another number each time one opens
static struct { uint32_t down, held; } press[PRESSES];
static int npress;
static int up, unasked;
static uint64_t opened_ns, tick_ns;

int mod_screen_up(void) { return __atomic_load_n(&up, __ATOMIC_ACQUIRE); }

// The pad (the game's thread)
static int armed, held_ticks;    // armed: every button was let go since the page opened (the A that chose it)
static uint32_t was;
static uint64_t repeat_ns, b_ns;

void mod_screen_open(int list, int i) {
    const Row *r = row_of(list, i);
    if (!r || mod_screen_up() || __atomic_load_n(&no_overlay, __ATOMIC_ACQUIRE)) return;
    const uint64_t now = plat_now_ns();
    armed = 0, held_ticks = 0, was = ~0u, b_ns = 0;
    __atomic_store_n(&opened_ns, now, __ATOMIC_RELAXED), __atomic_store_n(&tick_ns, now, __ATOMIC_RELAXED);
    __atomic_store_n(&unasked, 0, __ATOMIC_RELAXED);
    plat_mutex_lock(&lock);
    now_row = *r, opened++, npress = 0;
    plat_mutex_unlock(&lock);
    rt_log(LOG "%s: open", r->id);
    if (!__atomic_exchange_n(&up, 1, __ATOMIC_ACQ_REL)) input_block(1);
}

void mod_screen_close(void) {
    if (__atomic_exchange_n(&up, 0, __ATOMIC_ACQ_REL)) input_block(0), rt_log(LOG "closed");   // the game reads nothing until every button is up again
}

void mod_screen_no_overlay(void) {
    __atomic_store_n(&no_overlay, 1, __ATOMIC_RELEASE);
    let_go(), mod_screen_close();
}

extern int menu_is_open(void);   // ui/menu.h, which needs Vulkan's headers
int mod_screen_tick(void) {
    if (!mod_screen_up()) return 0;
    const uint64_t now = plat_now_ns();
    __atomic_store_n(&tick_ns, now, __ATOMIC_RELAXED), __atomic_store_n(&unasked, 0, __ATOMIC_RELAXED);
    if (menu_is_open()) {   // F1 has the pad, and what closes it is not for the page: heard again once every button was let go
        armed = 0, held_ticks = 0, was = ~0u, b_ns = 0;
        return 1;
    }
    uint64_t pad = 0;
    int32_t lx = 0, ly = 0, rx, ry;
    input_poll_ui(&pad, &lx, &ly, &rx, &ry);
    uint32_t b = (uint32_t)pad & P_ANY;
    enum { DEAD = 16000 };   // the left stick works as the D-pad
    if (lx < -DEAD) b |= P_LEFT;
    if (lx > DEAD) b |= P_RIGHT;
    if (ly > DEAD) b |= P_UP;
    if (ly < -DEAD) b |= P_DOWN;
    if (!b) armed = 1;
    uint32_t down = b & ~was;
    // a held direction repeats after 0.35 s and at least 12 ticks, then every 0.08 s: the tick count keeps a short press that spans a
    // hitch from repeating
    held_ticks = b & P_DIRS ? held_ticks + 1 : 0;
    int again = 0;
    if (down & P_DIRS) repeat_ns = now + 350000000ull, held_ticks = 1;
    else if (b & P_DIRS && was != ~0u && now >= repeat_ns && held_ticks >= 12) down |= b & P_DIRS, repeat_ns = now + 80000000ull, again = 1;
    was = b;
    if (!(b & P_B)) b_ns = 0;   // before armed: a stick that never rests must not take the way out
    else if (!b_ns) b_ns = now;
    else if (now - b_ns >= LEAVE_NS) {
        rt_log(LOG "B was held: the page is left");
        mod_screen_close();
        return 0;
    }
    if (!armed) return 1;
    if (down) {
        plat_mutex_lock(&lock);
        // presses wait while the frames are slow, as many as the queue holds; repeats that no frame has taken yet don't pile up
        if (npress < PRESSES && !(again && npress)) press[npress].down = down, press[npress++].held = b;
        plat_mutex_unlock(&lock);
    }
    return mod_screen_up();
}

// ---- What the menu asks of a row, on its thread
int mod_screen_answer(int list, int i, uint32_t op) {
    enum { OP_SHOWN, OP_NO = 3, OP_ENDED, OP_CHOOSE = 6 };
    if (op == OP_SHOWN) return row_of(list, i) != NULL;
    if (op == OP_CHOOSE) mod_screen_open(list, i);
    if (op == OP_ENDED) return !mod_screen_tick();
    return op != OP_NO;   // as the plain rows answer
}

// ---- The module (the overlay's thread)
enum { TOOK = 500 };
static struct {
    void *lib;
    const WasmModApi *api;
    ModStore *store;             // what it keeps and shares
    uint32_t opened;             // the opening it was loaded for
    Row row;
    ModFeed feed;
    uint32_t rules, pages;
    int missed;                  // a name it asked for in vain was logged
    const char *left[8];         // reasons shapes were left out, logged once each
    uint32_t took[TOOK], frames; // of the frames: how many took so long, in steps of 10 us
    uint32_t steps, shapes;      // the most of a frame
    uint64_t began, painting;    // ns: when this frame's calls began; the painting of all frames so far
} mod;

int mod_screen_live(void) { return mod_screen_up() || mod.lib; }

// What the page cost, for its author: the module's calls, and the painting of what they asked for.
static void say_cost(void) {
    uint32_t n = 0, half = 0, slow = 0;
    if (mod.frames < 60) return;
    for (int i = 0; i < TOOK; i++) {
        n += mod.took[i];
        if (!half && n * 2 >= mod.frames) half = (uint32_t)i + 1;
        if (!slow && n * 100ull >= mod.frames * 99ull) slow = (uint32_t)i + 1;
    }
    rt_log(LOG "%s: %u frames, half of them under %u us, 99 of 100 under %u%s us; painting %u us; at most %u steps and %u shapes", mod.row.id, mod.frames, half * 10, slow * 10,
           slow == TOOK ? " or more" : "", (uint32_t)(mod.painting / 1000 / mod.frames), mod.steps, mod.shapes);
}

static void let_go(void) {
    if (mod.lib) say_cost();
    if (mod.api) mod.api->end(WASM_MOD_SCREEN);
    wasm_lib_close(mod.lib, mod.row.id);
    mod_store_close(mod.store);
    mod.lib = NULL, mod.api = NULL, mod.store = NULL;   // called every frame while no page is up
}

static void close_ours(void) {   // not a page that was closed and another opened while this one ran
    plat_mutex_lock(&lock);
    const int ours = mod.opened == opened;
    plat_mutex_unlock(&lock);
    if (ours) mod_screen_close();
}

// The page ends for a reason that is not the player's: said where they look.
static void fail(const char *why) {
    char text[MOD_ACT_TEXT];
    rt_log(LOG "%s: its page is closed: %s", mod.row.id, why);
    mod_status_set(mod.row.folder, UI_MODS_STATUS_PAGE_STOPPED, NULL, 0);
    snprintf(text, sizeof text, ui_text(UI_MODS_PAGE_STOPPED), mod.row.id);
    mod_action_toast(mod.row.id, text);
    let_go();
    close_ours();
}
static void stopped(const char *what, int code) {
    char text[80], why[160];
    snprintf(why, sizeof why, "its %s %s (%u steps, %u us)", what, code == WASM_MOD_TOO_MANY_SHAPES ? "drew more than 1,024 shapes or 32 KB of text" : wasm_stop_text(code, text, sizeof text), mod.api->steps_used(WASM_MOD_SCREEN),
             (uint32_t)((plat_now_ns() - mod.began) / 1000));
    fail(why);
}

static int load(WasmPageMeasure measure) {
    char path[1300], sha[65];
    uint64_t n = 0;
    const char *why = NULL;
    mod.missed = 0, memset(mod.left, 0, sizeof mod.left), memset(mod.took, 0, sizeof mod.took), mod.frames = mod.steps = mod.shapes = 0, mod.painting = 0;
    snprintf(path, sizeof path, "%s/%s/%s", romfs_mods_dir(), mod.row.folder, mod.row.file);
    const int64_t size = plat_file_size(path);
    uint8_t *wasm = size > 0 && size <= FILE_MAX ? plat_file_read(path, &n) : NULL;
    if (!wasm) return fail("its .wasm file is not there, can't be read or is larger than 1 MB"), 0;
    wasm_hash(wasm, n, sha);
    free(wasm);
    mod.lib = wasm_lib_open(sha, mod.row.id, &mod.api, &why);
    if (!mod.lib) mod.api = NULL;
    if (!mod.api) return fail(why), 0;
    if (!mod.api->screen) return fail("its module has no page (screen_open, screen_input and screen_draw)"), 0;
    mod.rules = mod_rules_version() - 1, mod.pages = mod_data_pages_version() - 1;
    mod.api->screen_host(measure, NULL);
    mod.store = mod_store_open(mod.row.id);
    mod.api->keep_host(WASM_MOD_SCREEN, mod_store_answer, mod.store);
    mod.began = plat_now_ns();
    const int code = mod.api->start(WASM_MOD_SCREEN, START_STEPS);
    if (code) return stopped("start", code), 0;
    return 1;
}

// Whether the page's mod is still on: looked up when the list of mods is another one.
static int still_on(int fresh) {
    static char on[ROMFS_MODS_MAX][65];
    static uint32_t gen;
    const uint32_t g = romfs_mods_generation();
    if (g == gen && !fresh) return 1;
    gen = g;
    for (int i = romfs_mods_enabled(on, ROMFS_MODS_MAX) - 1; i >= 0; i--)
        if (!strcmp(on[i], mod.row.folder)) return 1;
    return 0;
}

int mod_screen_frame(WasmPageMeasure measure, ModScreenFrame *out) {
    static WasmPage page;
    const int showing = mod_screen_up();
    if (!showing) return let_go(), 0;
    const uint64_t now = plat_now_ns(), gap = now - __atomic_load_n(&tick_ns, __ATOMIC_RELAXED);
    // The menu was closed or replaced while the page was up. Time alone isn't enough: a hitch stops the menu and the drawing alike.
    const int left_behind = __atomic_add_fetch(&unasked, 1, __ATOMIC_RELAXED) > STALE_FRAMES && gap > STALE_NS && gap < 1ull << 62;
    if (left_behind) {
        rt_log(LOG "the menu stopped asking %.2f s ago", (double)gap / 1e9);
        let_go(), mod_screen_close();
        return 0;
    }
    uint32_t down[PRESSES], held[PRESSES];
    plat_mutex_lock(&lock);
    const int n = npress, fresh = !mod.api || mod.opened != opened;
    for (int i = 0; i < n; i++) down[i] = press[i].down, held[i] = press[i].held;
    npress = 0;
    const Row row = now_row;
    const uint32_t opening = opened;
    plat_mutex_unlock(&lock);
    if (fresh) let_go(), mod.row = row, mod.opened = opening;
    if (!still_on(fresh)) {
        rt_log(LOG "%s: its page is closed: the mod was turned off", mod.row.id);
        let_go(), mod_screen_close();
        return 0;
    }
    if (fresh && !load(measure)) return 0;
    const uint32_t r = mod_rules_version(), p = mod_data_pages_version();
    if (r != mod.rules) mod.rules = r, mod_feed_values(&mod.feed, mod.row.id);
    if (p != mod.pages) mod.pages = p, mod_feed_settings(&mod.feed, mod.row.folder);
    const WasmModFeed feed = mod_feed(&mod.feed);
    // one limit of steps for all of a frame: its opening, its presses, its drawing
    int64_t left = STEPS;
    mod.began = plat_now_ns();
    for (int i = fresh ? -1 : 0; i <= n; i++) {
        const int what = i < 0 ? WASM_SCREEN_OPEN : i < n ? WASM_SCREEN_INPUT : WASM_SCREEN_DRAW;
        const uint32_t a = i >= 0 && i < n ? down[i] : (uint32_t)(now / 1000000);
        const int code = mod.api->screen(what, a, what == WASM_SCREEN_INPUT ? held[i] : 0, &feed, (uint32_t)left, &page);
        if (code) return stopped(what == WASM_SCREEN_OPEN ? "screen_open" : what == WASM_SCREEN_INPUT ? "screen_input" : "screen_draw", code), 0;
        if (page.close) return let_go(), close_ours(), 0;
        left -= mod.api->steps_used(WASM_MOD_SCREEN);
        if (left < 1) left = 1;
    }
    const char *name = mod.api->missed(WASM_MOD_SCREEN);
    if (name && !mod.missed) mod.missed = 1, rt_log(LOG "%s: its page asks for \"%s\", which is neither a value of its rules nor a setting of its page: 0", mod.row.id, name);
    const uint64_t took = (plat_now_ns() - mod.began) / 10000;
    mod.took[took < TOOK ? took : TOOK - 1]++, mod.frames++;
    if ((uint32_t)(STEPS - left) > mod.steps) mod.steps = (uint32_t)(STEPS - left);
    if ((uint32_t)page.n > mod.shapes) mod.shapes = (uint32_t)page.n;
    const float t = (float)(now - __atomic_load_n(&opened_ns, __ATOMIC_RELAXED)) / 1e9f;
    out->page = &page, out->alpha = t < FADE ? t / FADE : 1;   // the game's pages fade in over about 100 ms
    return 1;
}

void mod_screen_painted(uint64_t ns) { mod.painting += ns; }

void mod_screen_left_out(const char *why) {
    for (size_t k = 0; k < sizeof mod.left / sizeof mod.left[0]; k++) {
        if (mod.left[k] == why) return;
        if (mod.left[k]) continue;
        mod.left[k] = why;
        rt_log(LOG "%s: left out of its page: %s", mod.row.id, why);
        return;
    }
}

const char *mod_screen_text(const char *name, void *user) {
    (void)user;
    return mod_texts_get(mod.row.folder, name);
}
