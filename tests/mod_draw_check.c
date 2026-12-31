// runtime/mod_draw.c with its neighbors played here: the mods' list, their rules' values and settings, and the libraries. Files
// are real, under the folder given: tests/mod_draw_test.py makes them.
#include "../runtime/mod_draw.c"
#include "../runtime/wasm_lib.c"
#include "../runtime/sha256.h"
#include "../runtime/mod_store.h"
#include <stdarg.h>
static int fails;
#define WANT(ok, ...) do { if (!(ok)) { fails++; printf("line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static char said[1 << 16], root[1000];
void rt_log(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    const size_t n = strlen(said);
    vsnprintf(said + n, sizeof said - n - 1, fmt, a);
    strcat(said, "\n");
    va_end(a);
}
static int heard(const char *s) { const int y = strstr(said, s) != NULL; said[0] = 0; return y; }

static const char *on[4];
static uint32_t gen = 1, loads = 1, rules_v = 1, pages_v = 1, chain[4], big = 1;
static int nvalues = 1, lines;
void mod_status_set(const char *id, UiTextId text, const int32_t *args, int n) { (void)id, (void)args, (void)n; lines += text == UI_MODS_STATUS_NOT_DRAWN; }
const char *romfs_mods_dir(void) { static char d[1100]; snprintf(d, sizeof d, "%s/mods", root); return d; }
int romfs_mods_enabled(char (*ids)[65], int cap) { int n = 0; for (int i = 0; i < 4 && n < cap; i++) if (on[i]) snprintf(ids[n++], 65, "%s", on[i]); return n; }
uint32_t romfs_mods_generation(void) { return gen; }
static uint32_t switches;
uint32_t mod_state_switches(void) { return switches; }
uint32_t mod_state_save_loads(void) { return loads; }
int mod_ids_id_of(const char *folder, char out[64]) { snprintf(out, 64, "%s", folder); return 1; }
uint32_t mod_rules_version(void) { return rules_v; }
static int asked;
int mod_rules_values(const char *owner, ModRulesValues *out) {
    asked++;
    memset(out, 0, sizeof *out), strcpy(out->name[0], "chain"), out->v[0] = chain[owner[0] - 'a'];
    return nvalues;
}
int mod_rules_text(const char *owner, const char *name, char *out, size_t cap) { snprintf(out, cap, "%s's %s", owner, name); return !strcmp(name, "label"); }
uint32_t mod_data_pages_version(void) { return pages_v; }
int mod_data_page(const char *folder, ModView *out) {
    (void)folder;
    out->field_count = 1, strcpy(out->fields[0].id, "big"), out->fields[0].value = (int)big, out->fields[0].next_start = 0;
    return 1;
}
static uint32_t shown_v;   // what a's logic shows: one byte, its number
uint32_t mod_wasm_shows(void) { return shown_v; }
int mod_wasm_shown(const char *id, uint32_t *version, uint8_t bytes[WASM_MOD_STATE], uint32_t *n) {
    if (strcmp(id, "a") || *version == shown_v) return 0;
    return *version = shown_v, bytes[0] = (uint8_t)shown_v, *n = 1, 1;
}

// What the mods share: the letter of the mod is its store
struct ModStore { int users; uint32_t shares; };
static ModStore stores[26];
static uint32_t shares;
ModStore *mod_store_open(const char *id) { ModStore *s = &stores[id[0] - 'a']; return s->users++, s; }
void mod_store_close(ModStore *s) { if (s) s->users--; }
void mod_store_answer(void *s, const WasmKeepAsk *k, uint32_t *out) { (void)s, (void)k, (void)out; }
uint32_t mod_store_shares(void) { return shares; }
uint32_t mod_store_shares_of(const ModStore *s) { return s ? s->shares : 0; }
static void keeper(int side, WasmKeepAnswer answer, void *mod) {
    const ModStore *s = mod;
    WANT(side == WASM_MOD_DRAWS && answer == mod_store_answer && s && s->users > 0, "started without its store");
}

// The player's target: the enemy (its address here is its family), looked up how often.
static uint64_t foe;
static int looks, unread;
uint64_t battle_actor_leader(void) { return 1; }
int battle_actor_target(uint64_t act, uint64_t *out) { looks++; return act == 1 && !(unread & 1) && (*out = foe, 1); }
int battle_actor_family(uint64_t act, uint32_t *out) { return act && !(unread & 2) && (*out = (uint32_t)act, 1); }

// The files, as the platform reads them.
static int files_read;
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    files_read++;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *b = calloc(1, 1 << 21);
    *size = fread(b, 1, 1 << 21, f);
    fclose(f);
    return b;
}
int64_t plat_file_size(const char *path) { uint64_t n; uint8_t *b = plat_file_read(path, &n); free(b); return b ? (int64_t)n : -1; }
const char *wasm_kit_hash(void) { return "this one"; }
int wasm_key_signed(const char *sha, const char *note, size_t n) { (void)sha, (void)note, (void)n; return 1; }   // tests/mod_wasm_test.py has the key
int wasm_key_note(const char *sha, char name[WASM_NOTE_NAME]) { return snprintf(name, WASM_NOTE_NAME, "%s." WASM_LIB_EXT ".json", sha) < WASM_NOTE_NAME; }
void wasm_hash(const void *p, size_t n, char out[65]) {
    uint8_t h[32];
    sha256(p, n, h);
    for (int i = 0; i < 32; i++) snprintf(out + 2 * i, 3, "%02x", h[i]);
}
void plat_once(PlatOnce *o, void (*fn)(void *arg), void *arg) { if (!o->state) o->state = 1, fn(arg); }
int plat_exe_path(char *out, size_t cap) { return snprintf(out, cap, "%s/xcx.exe", root) > 0; }

// A library's file here is one letter, the module it plays: a and b draw, l never ends, o is from an older game.
typedef struct { WasmModFeed feed; int starts, dead, open, draws, state, ended; uint32_t ms; const char *missed; } Fake;
static Fake fake[256];
static WasmBox box = {0, 100, 60};
static WasmShape shape;
static int play(int w, uint32_t ms, int *stay) {
    Fake *f = &fake[w];
    f->draws++, f->ms = ms;
    if (f->dead) return WASM_MOD_NOT_LIVE;
    if (w == 'l') return f->dead = 1, WASM_MOD_OUT_OF_STEPS;
    static char made_up[16];
    f->missed = f->feed.settings[0] == 3 ? "small" : f->feed.settings[0] == 4 ? (snprintf(made_up, sizeof made_up, "n%u", ms), made_up) : NULL;
    *stay = f->feed.nvalues && f->feed.values[0] > 0;
    return 0;
}
static int no_box;
static int shapes_of(const WasmBox **b, const WasmShape **s) { *b = no_box ? NULL : &box, *s = &shape; return 1; }
static uint32_t steps_of(int side) { (void)side; return 77; }
#define MODULE(w, ABI) \
    static int start_##w(int side, uint32_t steps) { (void)steps; fake[(int)*#w].starts++, fake[(int)*#w].dead = 0; return side != WASM_MOD_DRAWS; } \
    static void end_##w(int side) { fake[(int)*#w].ended += side == WASM_MOD_DRAWS; } \
    static const char *missed_##w(int side) { (void)side; return fake[(int)*#w].missed; } \
    static int draw_##w(uint32_t ms, const WasmModFeed *feed, const uint8_t *st, uint32_t len, uint32_t steps, int *stay) { \
        (void)steps, fake[(int)*#w].state = len ? st[0] : -1; fake[(int)*#w].feed = *feed; return play(*#w, ms, stay); } \
    static const WasmModApi *api_##w(void) { \
        static const WasmModApi a = {.abi = ABI, .size = sizeof a, .start = start_##w, .end = end_##w, .missed = missed_##w, .draw = draw_##w, \
                                     .shapes = shapes_of, .steps_used = steps_of, .keep_host = keeper}; return &a; }
MODULE(a, WASM_MOD_ABI) MODULE(b, WASM_MOD_ABI) MODULE(l, WASM_MOD_ABI) MODULE(o, WASM_MOD_ABI - 1)
void *plat_lib_open(const char *path) {
    uint64_t n;
    uint8_t *b = plat_file_read(path, &n);
    Fake *f = &fake[b[0]];
    free(b);
    f->open++;
    return f;
}
void *plat_lib_sym(void *lib, const char *name) {
    if (!lib || strcmp(name, "wasm_mod_api")) return NULL;
    const long w = (Fake *)lib - fake;
    return w == 'a' ? (void *)api_a : w == 'b' ? (void *)api_b : w == 'l' ? (void *)api_l : (void *)api_o;
}
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
int plat_module_of(uintptr_t addr, char *name, size_t cap, uintptr_t *base) { return (void)name, (void)cap, *base = addr, 1; }
void plat_lib_close(void *lib) { if (lib) ((Fake *)lib)->open--; }

static const WasmBox *b;
static const WasmShape *s;
static int n;
static int frame(int i, uint64_t ms) { return mod_draw_frame(i, ms, &b, &s, &n); }

int main(int argc, char **argv) {
    (void)argc;
    snprintf(root, sizeof root, "%s", argv[1]);
    WANT(!mod_draw_wants() && !mod_draw_count() && !mod_draw_boxes(), "a mod out of nothing");
    // refused, each with its reason and nothing loaded
    static const struct { const char *mod, *why; } bad[] = {
        {"plain", ""}, {"no-requires", "it needs \"requires\""}, {"bad-name", "is the name of a .wasm file"}, {"gone", "is not there"},
        {"not-built", "has not made it ready"}, {"other-library", "not the one that was built"}, {"bad-note", "damaged"}, {"far-note", "damaged"},
        {"older-builder", "has not made it ready"},
        {"old", "another version of the game"}};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        on[0] = bad[i].mod, gen++, said[0] = 0;
        WANT(!mod_draw_wants() && !mod_draw_count(), "%s: there", bad[i].mod);
        if (*bad[i].why) WANT(heard(bad[i].why), "%s: said %s", bad[i].mod, said);
        else WANT(!said[0], "%s: said %s", bad[i].mod, said);
        WANT(lines == !!*bad[i].why, "%s: %d lines in the Mods tab", bad[i].mod, lines);
        lines = 0;
    }
    for (int i = 0; i < 256; i++) WANT(!fake[i].open, "library %c is still open", i);

    // two mods and one that never ends: the values of each, asleep with nothing to show
    on[0] = "a", on[1] = "loops", on[2] = "b", gen++;
    WANT(mod_draw_wants() && mod_draw_count() == 3 && mod_draw_boxes(), "%d mods", mod_draw_count());
    WANT(!frame(0, 5) && !frame(1, 5) && !frame(2, 5) && heard("loops: stopped: its draw used more steps than it may (77 steps)") && lines == 1, "first frame");
    WANT(!mod_draw_wants(), "asleep with nothing to show");
    asked = 0;
    for (int i = 0; i < 100; i++) mod_draw_wants();
    WANT(!asked && fake['a'].draws == 1, "asleep, and asked %d times", asked);
    rules_v++;
    WANT(!mod_draw_wants() && asked == 3, "another mod's rules ran: read, and nothing changed");
    WANT(fake['a'].state == -1, "shown nothing yet, got %d", fake['a'].state);
    shown_v++;
    WANT(mod_draw_wants() && !frame(0, 8) && !frame(2, 8) && fake['a'].state == 1 && fake['b'].draws == 1, "a's logic showed something");
    WANT(!mod_draw_wants(), "asleep again");
    fake['a'].draws = 1, stores[0].shares++, shares++;
    WANT(mod_draw_wants() && !frame(0, 8) && !frame(2, 8) && fake['a'].draws == 2 && fake['b'].draws == 1, "a part of a shared something");
    WANT(!mod_draw_wants(), "asleep after it");
    shares++;
    WANT(!mod_draw_wants(), "a mod that does not draw shared something");
    chain[0] = 5, rules_v++;
    WANT(mod_draw_wants() && frame(0, 9) && b == &box && n == 1 && fake['a'].feed.values[0] == 5 && fake['a'].ms == 9, "a's value came");
    WANT(!frame(1, 9) && !frame(2, 9) && fake['b'].draws == 1 && fake['l'].draws == 1, "the others were asked too");
    chain[1] = 7, rules_v++, mod_draw_wants();
    WANT(frame(0, 10) && frame(2, 10) && fake['b'].feed.values[0] == 7 && fake['a'].feed.values[0] == 5, "both");
    big = 3, pages_v++, mod_draw_wants();
    WANT(frame(0, 11) && fake['a'].feed.settings[0] == 3 && !strcmp(fake['a'].feed.setting_names[0], "big") && heard("asks for \"small\""), "a setting");
    WANT(frame(0, 12) && !heard("asks for"), "said twice");
    big = 4, pages_v++, mod_draw_wants();
    for (uint64_t ms = 100; ms < 200; ms++) WANT(frame(0, ms), "a new name each frame");
    int said_lines = 0;
    for (const char *c = said; *c; c++) said_lines += *c == '\n';
    WANT(said_lines == 8 && heard("asks for more names"), "100 names, %d lines", said_lines);   // 7 after "small", and that there are more
    big = 3, pages_v++, mod_draw_wants(), no_box = 1;
    WANT(!frame(0, 200) && !frame(0, 201) && !strcmp(said, "mod draw: a: left out of its box: all of it: draw returned 1 without a call of box()\n"), "no box: %s", said);
    no_box = 0, said[0] = 0, pages_v++, mod_draw_wants();
    int i0 = 0, i2 = 2;
    WANT(!strcmp(mod_draw_text("label", &i0), "a's label") && !strcmp(mod_draw_text("label", &i2), "b's label") && !mod_draw_text("x", &i0), "texts");
    // the target's family, looked up every 100 ms for all the boxes together
    foe = 600, looks = 0;
    WANT(frame(0, 1000) && frame(2, 1000) && fake['a'].feed.target == 600 && fake['b'].feed.target == 600 && looks == 1, "a target: %u, %d looks", fake['a'].feed.target, looks);
    foe = 700;
    WANT(frame(0, 1099) && fake['a'].feed.target == 600 && looks == 1 && frame(0, 1100) && fake['a'].feed.target == 700 && looks == 2, "another target");
    foe = 0;
    WANT(frame(0, 1200) && !fake['a'].feed.target, "no target");
    foe = 700, frame(0, 1300), unread = 1;
    WANT(frame(0, 1400) && !fake['a'].feed.target, "it can't be read");
    unread = 0, frame(0, 1500), unread = 2;
    WANT(frame(0, 1600) && !fake['a'].feed.target, "its family can't be read");
    unread = 0, looks = 0;
    for (uint64_t ms = 2000; ms < 2100; ms++) mod_draw_frame(1, ms, &b, &s, &n);
    WANT(!looks, "looked up for a mod that is not asked");
    // a load: the stopped one starts again, the others go on as they are
    loads++;
    WANT(mod_draw_wants() && fake['l'].starts == 2 && fake['a'].starts == 1 && !frame(1, 13) && heard("loops: stopped"), "a load");
    const int read = files_read;
    lines = 0, switches++, mod_draw_wants();
    WANT(files_read == read, "%d files read again for a line", files_read - read);
    WANT(lines == 1 && fake['l'].starts == 2, "another mod switched: %d lines for the one that is stopped", lines);
    // off and on again
    on[1] = NULL, gen++, mod_draw_wants();
    WANT(mod_draw_count() == 2 && !fake['l'].open && fake['l'].ended == 1 && !fake['a'].ended && fake['a'].open == 1 && fake['b'].open == 1 && fake['a'].starts == 1 && frame(1, 14), "one off");
    on[1] = "same-as-a", gen++, said[0] = 0, mod_draw_wants();
    WANT(mod_draw_count() == 2 && heard("the same file as a's"), "one library for two mods");
    // the same two the other way round: the one that has the library keeps it
    on[0] = "same-as-a", on[1] = "a", gen++, said[0] = 0, mod_draw_wants();
    WANT(mod_draw_count() == 2 && heard("same-as-a: not drawn: its module is the same file as a's") && fake['a'].open == 1 && fake['a'].starts == 1, "the other way round");
    mod_draw_left_out(0, "x"), mod_draw_left_out(0, "x"), mod_draw_left_out(1, "x");
    WANT(!strcmp(said, "mod draw: a: left out of its box: x\nmod draw: b: left out of its box: x\n"), "left out: %s", said);
    on[0] = on[1] = on[2] = NULL, gen++;
    WANT(!mod_draw_wants() && !mod_draw_boxes() && !fake['a'].open && !fake['b'].open, "all off");
    for (int i = 0; i < 26; i++) WANT(!stores[i].users, "the store of %c is still open", 'a' + i);

    // rules that have not loaded yet: the mod waits for its values
    nvalues = -1, fake['a'].draws = 0, on[0] = "a", gen++;
    WANT(!mod_draw_wants() && !frame(0, 15) && !fake['a'].draws, "asked before its values were there");
    nvalues = 1, rules_v++;
    WANT(mod_draw_wants() && frame(0, 16), "its values came");
    nvalues = 0, rules_v++, fake['a'].draws = 0, mod_draw_wants(), frame(0, 16);
    WANT(fake['a'].draws == 1 && !fake['a'].feed.nvalues, "rules with no values at all");
    nvalues = 1, rules_v++;
    // a load where they come a frame later than the load is seen
    loads++, nvalues = -1, rules_v++;
    WANT(!mod_draw_wants() && !frame(0, 17), "asked with the last save's values");
    nvalues = 1, rules_v++;
    WANT(mod_draw_wants() && frame(0, 18), "the new save's values came");
    on[0] = NULL, gen++, mod_draw_wants();

    char buf[80];
    WANT(!strcmp(wasm_stop_text(WASM_MOD_TOO_MANY_SHAPES, buf, sizeof buf), "drew more than 64 shapes") && WASM_MOD_SHAPES == 64 && WASM_MOD_STATE == 256 &&
         !strcmp(wasm_stop_text(WASM_MOD_SHOWS_TOO_MUCH, buf, sizeof buf), "gave show more than 256 bytes"), "a stop without its reason");
    float top = MOD_DRAW_TOP;
    WANT(mod_draw_place(&top, 24) && top == 336 && mod_draw_place(&top, 180) && top == 526 && !mod_draw_place(&top, 40) && top == 526 && mod_draw_place(&top, 30),
         "places: %g", top);
    printf("%s: %d failure(s)\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
