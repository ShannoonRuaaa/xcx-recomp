// The mod runtime with Lua and WebAssembly mods side by side on made-up game events, for tests/mod_wasm_test.py.
//   check <mods folder> <events> <seed> [author seed]
//   (XCX_CHECK_EARLY=1: the game has not started yet when the mods do)
//   check <mods folder> again <times>          the runtime started and stopped so often: how much memory stays behind
// What each mod does to the game is counted: a line a mod with its calls and a hash of them in order.
#include "mod_runtime.c"
#include "mod_store.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "wasm_kit.h"
#include "wasm_lib.h"
#include <stdarg.h>
#include <time.h>

static struct { char id[65]; unsigned calls; uint64_t hash; } done[MOD_LIMIT];
static void did(const char *owner, const char *what, uint32_t a, uint32_t b) {
    int i = 0;
    while (done[i].id[0] && strcmp(done[i].id, owner)) i++;
    if (!done[i].id[0]) snprintf(done[i].id, sizeof done[i].id, "%s", owner), done[i].hash = 0xcbf29ce484222325ull;
    char line[200];
    const int n = snprintf(line, sizeof line, "%s %u %u", what, a, b);
    for (int k = 0; k < n; k++) done[i].hash = (done[i].hash ^ (uint8_t)line[k]) * 0x100000001b3ull;
    done[i].calls++;
}

// ---- The game side (mod_game.h)
static const char *const kinds[] = {"", "enemy.defeated", "save.loaded", "zone.entered", "fast.traveled", "party.wiped", "zone.moved", "city.entered", "chest.dropped"};
enum { DEFEAT = 1, LOAD, ZONE, TRAVEL, WIPE, CHEST = 8, KINDS };
static uint32_t rng, seqs[KINDS], clock_ms;
static long left;
int mod_game_kind(const char *name) {
    for (int i = 1; i < KINDS; i++) if (!strcmp(kinds[i], name)) return i;
    return 0;
}
void mod_game_want(int kind) { (void)kind; }
uint64_t mod_game_now_ns(void) { return (uint64_t)(clock_ms += 40) * 1000000u; }
void mod_game_set_wake(void (*w)(void)) { (void)w; }
void mod_game_delivered(const ModGameEvent *e) { (void)e; }
int mod_game_take(ModGameEvent *e) {
    if (!left) return 0;
    left--;
    rng ^= rng << 13, rng ^= rng >> 17, rng ^= rng << 5;
    const uint32_t r = rng % 1000;
    memset(e, 0, sizeof *e);
    e->kind = r < 800 ? DEFEAT : r < 900 ? CHEST : r < 960 ? TRAVEL : r < 975 ? ZONE : r < 990 ? WIPE : LOAD;
    snprintf(e->name, sizeof e->name, "%s", kinds[e->kind]);
    e->seq = ++seqs[e->kind], e->fired_ns = (uint64_t)(clock_ms += 10) * 1000000u;
    if (e->kind == DEFEAT) e->n = 4, strcpy(e->field[3], "own"), e->value[3] = r % 9 != 0, strcpy(e->field[0], "row"), strcpy(e->field[1], "family"), strcpy(e->field[2], "kind"), e->value[0] = 2000 + r, e->value[1] = 600 + r % 40, e->value[2] = 700 + r % 37;
    if (e->kind == CHEST) e->n = 2, strcpy(e->field[0], "row"), strcpy(e->field[1], "rank"), e->value[0] = 2000 + r, e->value[1] = 1 + r % 3;
    if (e->kind == ZONE) e->n = 2, strcpy(e->field[0], "zone"), strcpy(e->field[1], "from"), e->value[0] = 1500 + r % 7, e->value[1] = 1500;
    return 1;
}
int mod_game_flag(const char *o, const char *name, uint32_t v) { return did(o, name, v, 1), 1; }
int mod_game_give(const char *o, uint32_t t, uint32_t id, uint32_t n) { return did(o, "give", t * 10000 + id, n), 1; }
int mod_game_toast(const char *o, const char *text) { return did(o, text, 0, 2), 1; }
int mod_game_tutorial(const char *o) { return did(o, "tutorial", 0, 3), 1; }
int mod_game_flag_get(const char *o, const char *name, uint32_t *v) { return (void)o, *v = 7, !strcmp(name, "badge"); }
int mod_game_value_get(const char *o, const char *name, uint32_t *v) { return (void)o, *v = 3, !strcmp(name, "kills"); }
int mod_game_saved_version(const char *o, char *out, int cap) { return (void)o, (void)out, (void)cap, 0; }
static int unmet, ready;   // ready: the game has started (main)
int romfs_mods_unmet(const char *id, char *why, size_t cap) { return (void)id, snprintf(why, cap, "%s", unmet ? "the reason" : ""), unmet; }
int mod_game_there(const char *o) { return (void)o, 1; }
int mod_game_loaded(ModGameEvent *e) { return (void)e, 0; }
int mod_game_features_known(void) { return ready; }
int mod_game_let_in(const char *o) { return strcmp(o, "refused") != 0; }
uint32_t mod_game_let_in_generation(void) { return 1; }
int mod_game_question(const char *name) { return !strcmp(name, "chest-bonus"); }
int mod_game_answer(const char *o, const char *name, uint32_t v) { return (void)o, (void)v, mod_game_question(name) ? 1 : -1; }
void mod_game_answers_drop(const char *o) { (void)o; }
// Feats: a Lua script's alone (tests/mods has them)
int mod_game_feats_declare(const char *o, const ModFeatSet *s, char *err, size_t cap) { return (void)o, (void)s, (void)err, (void)cap, 0; }
void mod_game_feats_drop(const char *o) { (void)o; }
int mod_game_feat(const char *o, const char *id, int raise, uint32_t v) { return (void)o, (void)id, (void)raise, (void)v, 0; }

// ---- The game has started: 0 until the mods have (main)

int mod_capabilities_ready(void) { return ready; }

// ---- What the mods keep, in one save that lives as long as this runs (mod_state.h)
#include "mod_state.h"
static struct { char owner[65], name[96]; uint32_t v; } held[5000];
static int nheld;
int mod_state_same_play(void) { return 1; }
int rt_world_loaded(void) { return 1; }
int mod_state_on(void) { return 1; }
int mod_state_owner_on(const char *o) { return (void)o, 1; }
uint32_t mod_state_loads(void) { return seqs[LOAD]; }
uint32_t mod_state_save_loads(void) { return seqs[LOAD]; }
static int held_at(const char *o, const char *name) {
    int i = 0;
    while (i < nheld && (strcmp(held[i].owner, o) || strcmp(held[i].name, name))) i++;
    return i;
}
int mod_state_value(const char *o, const char *name, uint32_t *v) { const int i = held_at(o, name); return i < nheld ? *v = held[i].v, 1 : 0; }
void mod_state_set_value(const char *o, const char *name, uint32_t v) {
    const int i = held_at(o, name);
    if (i == nheld) snprintf(held[i].owner, sizeof held[i].owner, "%s", o), snprintf(held[i].name, sizeof held[i].name, "%s", name), nheld++;
    held[i].v = v;
}
int mod_state_count_values(const char *o, const char *prefix) {
    int n = 0;
    for (int i = 0; i < nheld; i++) n += !strcmp(held[i].owner, o) && !strncmp(held[i].name, prefix, strlen(prefix));
    return n;
}

// ---- The mod's page: "power" is a slider that goes from 1 to 2 halfway, "way" a list on its second choice, "loud" is on, and "later" is 5 now and 6
// from the next start on
static uint32_t pages = 1;
uint32_t mod_data_pages_version(void) { return pages; }
int mod_data_page(const char *folder, ModView *v) {
    (void)folder;
    memset(v, 0, sizeof *v), v->field_count = 4;
    strcpy(v->fields[0].id, "power"), v->fields[0].type = MOD_INTEGER, v->fields[0].value = (int)pages;
    strcpy(v->fields[1].id, "way"), v->fields[1].type = MOD_ENUM, v->fields[1].value = 1;
    strcpy(v->fields[2].id, "loud"), v->fields[2].type = MOD_BOOL, v->fields[2].value = 1;
    strcpy(v->fields[3].id, "later"), v->fields[3].type = MOD_INTEGER, v->fields[3].next_start = 1, v->fields[3].start_value = 5, v->fields[3].value = 6;
    return 1;
}

// The same page as Lua sees it.
static int declared(const char *mod) { return (void)mod, 1; }
static int page_value(const char *mod, const char *field, int *type, int *value, char *option, size_t cap) {
    ModView v;
    mod_data_page(mod, &v), (void)option, (void)cap;
    if (strcmp(field, "power")) return 0;
    return *type = MOD_INTEGER, *value = v.fields[0].value, 1;
}
void rt_mods_shutdown(void) {}
static void report(const char *s) { puts(s); }
static int never(void) { return 0; }
static double now(void) { struct timespec t; timespec_get(&t, TIME_UTC); return (double)t.tv_sec * 1e9 + (double)t.tv_nsec; }
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
static long long taken(void) {   // bytes this process has from the PC
    PROCESS_MEMORY_COUNTERS c = {.cb = sizeof c};
    return K32GetProcessMemoryInfo(GetCurrentProcess(), &c, sizeof c) ? (long long)c.PagefileUsage : 0;
}
#else
#include <unistd.h>
static long long taken(void) {
    long long all = 0, data = 0;
    FILE *f = fopen("/proc/self/statm", "r");
    if (f && fscanf(f, "%lld %*d %*d %*d %*d %lld", &all, &data) != 2) data = 0;
    if (f) fclose(f);
    return data * sysconf(_SC_PAGESIZE);
}
#endif
static void quiet(const char *s) { (void)s; }
static int again(const char *mods, int times) {
    long long before = 0;
    int ran = 0;
    for (int i = -10; i < times; i++) {   // the first ones fill what is kept for good
        if (!i) before = taken();
        ModPlan *plan = mod_packages_read(mods, quiet);
        if (!plan) return 1;
        ModRuntime *rt = mod_runtime_start(plan, quiet, never);
        for (int k = 0; k < rt->count; k++) ran += i >= 0 && rt->states[k].initialized;
        mod_runtime_stop(rt), mod_packages_free(plan);
    }
    return printf("again: %d started, %lld KB left\n", ran, (taken() - before) >> 10), 0;
}

// ---- Every mod turned off and on again while the runtime goes on, n times, with 200 events in between
static void in_play(ModPlan *p) { for (int i = 0; i < p->count; i++) p->mods[i].in_play = 1; }
static int how_many(const ModRuntime *rt) { int n = 0; for (int k = 0; k < rt->count; k++) n += rt->states[k].initialized && !rt->states[k].failed; return n; }
static unsigned calls_now(void) { unsigned n = 0; for (int k = 0; k < MOD_LIMIT; k++) n += done[k].calls; return n; }
static void switches(ModRuntime *rt, const char *root, int n) {
    double worst = 0;
    int on = 0, off = 0;
    for (int i = 0; i < 2 * n; i++) {
        ModPlan *next = i & 1 ? mod_packages_look(root, report) : calloc(1, sizeof *next);
        in_play(next);
        const double t = now();
        if (mod_runtime_switch(rt, next, 0)) puts("switches: some wait");
        if (now() - t > worst) worst = now() - t;
        if (i & 1) on += how_many(rt) == next->count; else off += !how_many(rt);
        mod_packages_free(next);
        const unsigned before = calls_now();
        left = 200;
        while (mod_runtime_actions(rt, never)) {}
        if ((calls_now() == before) == (i & 1)) puts("switches: heard while off, or nothing while on");
    }
    printf("switches: all on %d times, all off %d times, slowest %.1f ms\n", on, off, worst / 1e6);
}

// ---- A start with the library of one mod not made yet: LATE is its note, which is away until the end of the "build"
static void look(ModRuntime *rt, const char *root, const char *what, int wait) {
    ModPlan *now = mod_packages_look(root, report);
    in_play(now);
    printf("late: %s: %d wait\n", what, mod_runtime_switch(rt, now, wait));
    mod_packages_free(now);
}
static void late(const char *root, const char *note) {
    char away[4200];
    snprintf(away, sizeof away, "%s.away", note);
    if (rename(note, away)) exit(6);
    ModPlan *plan = mod_packages_read(root, report);
    in_play(plan);
    for (int i = 0; i < plan->count; i++)   // as mods.c, hold_back
        if (!mod_runtime_made(&plan->mods[i])) plan->mods[i].enabled = 0, plan->mods[i].rejected = 1, printf("late: %s held back\n", plan->mods[i].id);
    ModRuntime *rt = mod_runtime_start(plan, report, never);
    while (mod_runtime_event(rt, never)) {}
    unmet = ROMFS_MOD_BUILDING, look(rt, root, "being made", 1);
    if (getenv("LATE_FAILS")) unmet = ROMFS_MOD_UNBUILT, look(rt, root, "can't be made", 1);
    if (rename(away, note)) exit(6);
    if (!getenv("LATE_FAILS")) unmet = 0, look(rt, root, "made", 1);
    left = 200;
    while (mod_runtime_actions(rt, never)) {}
    for (int i = 0; i < MOD_LIMIT && done[i].id[0]; i++) printf("did: %s %u calls\n", done[i].id, done[i].calls);
    mod_runtime_stop(rt), mod_packages_free(plan);
}

// ---- A fault of the system inside the library of the running mod CRASH: a handler reads the event's fields from address 8
static uintptr_t library_base;
static void crashed(const PlatCrash *x) {
    const char *mod = wasm_lib_mod(x->rip - x->offset);
    printf("crash: %s in %s, the mod is %s\n", x->what, x->module ? x->module : "the game", mod ? mod : "not known");
    fflush(stdout), plat_exit(0);
}
static void crash(const ModPlan *p, const char *id) {
    for (int i = 0; i < p->count; i++) {
        if (strcmp(p->mods[i].id, id)) continue;
        char sha[65], name[128];
        const WasmModApi *api;
        const char *why;
        wasm_hash(p->mods[i].source, p->mods[i].source_size, sha);
        void *lib = wasm_lib_open(sha, id, &api, &why);
        if (!lib || !plat_module_of((uintptr_t)api, name, sizeof name, &library_base)) exit(7);
        if (getenv("CRASH_CLOSED")) {   // nothing crashes: the second open is over, the mod's own goes on
            wasm_lib_close(wasm_lib_open(sha, "another-mod", &api, &why), "another-mod");   // the same file in another mod: it takes only its own entry
            wasm_lib_close(lib, id);
            return;
        }
        plat_crash_hook(crashed);
        for (int h = 0; api->handlers[h]; h++) api->call(h, (const uint32_t *)8, 200000);
    }
    exit(8);
}

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    if (!strcmp(argv[2], "again")) return mod_wasm_init(), mod_page_hooks(declared, page_value), again(argv[1], atoi(argv[3]));
    setvbuf(stdout, NULL, _IOFBF, 1 << 16);
    const long events = atol(argv[2]);
    rng = (uint32_t)atoi(argv[3]) * 2654435761u | 1;
    if (argc > 4) mod_runtime_author((unsigned)atoi(argv[4]));
    mod_wasm_init(), mod_page_hooks(declared, page_value);
    if (getenv("LATE")) return ready = 1, late(argv[1], getenv("LATE")), 0;
    ModPlan *plan = mod_packages_read(argv[1], report);
    if (!plan) return puts("no runtime"), 0;
    in_play(plan);
    ready = !getenv("XCX_CHECK_EARLY");
    ModRuntime *rt = mod_runtime_start(plan, report, never);
    while (mod_runtime_event(rt, never)) {}
    ready = 1;
    if (getenv("CRASH")) crash(plan, getenv("CRASH"));
    const char *owner = wasm_lib_mod(library_base);
    if (library_base) printf("library: %s\n", owner ? owner : "nobody's");
    double worst = 0;
    const double t0 = now();
    for (int half = 0; half < 2; half++) {
        left = events / 2;
        for (int idle = 0; idle < 64;) {
            const double t = now();
            idle = mod_runtime_actions(rt, never) ? 0 : idle + 1;
            const double took = now() - t;
            if (took > worst) worst = took;
        }
        pages = 2;   // a setting changes
        mod_runtime_actions(rt, never);
    }
    printf("time: %.0f ns an event, slowest batch %.0f us\n", (now() - t0) / (double)(events ? events : 1), worst / 1000);
    for (int i = 0; i < MOD_LIMIT && done[i].id[0]; i++)
        printf("did: %s %u calls %016llx\n", done[i].id, done[i].calls, (unsigned long long)done[i].hash);
    if (getenv("SWITCHES")) switches(rt, argv[1], atoi(getenv("SWITCHES")));
    for (int i = 0; i < nheld; i++) printf("held: %s %s %u\n", held[i].owner, held[i].name, held[i].v);
    for (int off = 0; off < 2; off++) {   // what a script showed last, as mod_draw.c asks for it; then with the scripts gone
        static const char *const ids[] = {"show", "show-stops"};
        for (int i = 0; i < 2; i++) {
            uint32_t version = 0, n = 0, heard = 0;
            uint8_t bytes[WASM_MOD_STATE];
            const int some = mod_wasm_shown(ids[i], &version, bytes, &n), again = mod_wasm_shown(ids[i], &version, bytes, &n);
            if (n == sizeof heard) memcpy(&heard, bytes, sizeof heard);
            if (!i) {   // what its parts share, as its drawing reads it
                ModStore *s = mod_store_open("zone-tally");
                uint32_t got[2] = {0}, size = 0;
                mod_store_answer(s, &(WasmKeepAsk){.what = WASM_ASK_SHARED, .side = WASM_MOD_DRAWS, .len = 5, .name = "tally", .to = (uint8_t *)got, .n = sizeof got}, &size);
                printf("tally: %d %u %u %u\n", off, size, got[0], got[1]);
                mod_store_close(s);
            }
            if (some) printf("shown: %s %d %u %u %d\n", ids[i], off, n, heard, again);
        }
        if (!off) mod_runtime_stop(rt), mod_packages_free(plan);
        if (!off && library_base) printf("library: %s\n", wasm_lib_mod(library_base) ? "still somebody's" : "nobody's");
    }
    return 0;
}
