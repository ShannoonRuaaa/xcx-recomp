// The logic of WebAssembly mods (mod_wasm.h), as an engine of the mod runtime (mod_engine.h).
#include "mod_wasm.h"
#include "mod_data_pages.h"
#include "mod_engine.h"
#include "mod_state.h"
#include "mod_store.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "wasm_kit.h"
#include "wasm_lib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { START_STEPS = 1000000 };   // of a module's own start code

typedef struct {
    char id[65], sha[65];
    void *lib;
    const WasmModApi *api;
    ModEngineAsk ask;
    void *mod;
    ModStore *store;
    int8_t handler[MOD_ON_ALL];   // its place in api->handlers, -1 none
    const char *refused;          // why the runtime said no in this call
    int early;                    // it was told that the game has not started
    int nsets;
    uint32_t pages, set[MOD_FIELD_MAX];
    char set_name[MOD_FIELD_MAX][65];
} Script;
static Script *scripts[MOD_LIMIT];

// ---- What each script showed last (show): made on the mod thread, read by the overlay's (mod_draw.c)
static struct { char id[65]; uint32_t n, version; uint8_t bytes[WASM_MOD_STATE]; } shown[MOD_LIMIT];
static PlatMutex show_lock = PLAT_MUTEX_INIT;
static uint32_t shows;   // moves with each: read without the lock
uint32_t mod_wasm_shows(void) { return __atomic_load_n(&shows, __ATOMIC_ACQUIRE); }
static void show(const char *id, const void *bytes, uint32_t n) {
    plat_mutex_lock(&show_lock);
    int i = 0;
    while (i < MOD_LIMIT && shown[i].id[0] && strcmp(shown[i].id, id)) i++;
    if (i == MOD_LIMIT && n)   // every place is taken: one of a mod that shows nothing, as one that was turned off
        for (i = 0; i < MOD_LIMIT && shown[i].n; i++) {}
    if (i < MOD_LIMIT && (shown[i].n != n || memcmp(shown[i].bytes, bytes, n))) {
        snprintf(shown[i].id, sizeof shown[i].id, "%s", id);
        memcpy(shown[i].bytes, bytes, n), shown[i].n = n;
        shown[i].version = __atomic_add_fetch(&shows, 1, __ATOMIC_RELEASE);
    }
    plat_mutex_unlock(&show_lock);
}
int mod_wasm_shown(const char *id, uint32_t *version, uint8_t bytes[WASM_MOD_STATE], uint32_t *n) {
    int other = 0;
    plat_mutex_lock(&show_lock);
    for (int i = 0; i < MOD_LIMIT && shown[i].id[0]; i++)
        if (!strcmp(shown[i].id, id) && shown[i].version != *version)
            memcpy(bytes, shown[i].bytes, shown[i].n), *n = shown[i].n, *version = shown[i].version, other = 1;
    plat_mutex_unlock(&show_lock);
    return other;
}

// ---- Settings: the page of the mod's mod.json. On or off: 1 or 0; a choice: its place in the list, from 0
static int settings_changed(void *script) {
    static ModView page;
    Script *s = script;
    const uint32_t version = mod_data_pages_version();   // before the read it stands for
    if (version == s->pages) return 0;
    s->pages = version;
    if (mod_data_page(s->id, &page) != 1) return 0;
    int n = 0, changed = 0;
    for (; n < page.field_count && n < MOD_FIELD_MAX; n++) {
        const ModField *f = &page.fields[n];
        const uint32_t v = (uint32_t)(f->next_start ? f->start_value : f->value);
        changed |= n >= s->nsets || strcmp(s->set_name[n], f->id) || s->set[n] != v;
        snprintf(s->set_name[n], sizeof s->set_name[n], "%s", f->id);
        s->set[n] = v;
    }
    changed |= n != s->nsets;
    s->nsets = n;
    return changed;
}

// ---- What the module asks for
static int answer(void *script, const WasmModAsk *k, uint32_t *out) {
    Script *s = script;
    if (k->what == WASM_ASK_SHOW) return show(s->id, k->text, k->len), 1;   // the library keeps len within WASM_MOD_STATE
    if (k->what == WASM_ASK_SETTING) {
        for (int i = 0; i < s->nsets; i++)
            if (strlen(s->set_name[i]) == k->len && !memcmp(s->set_name[i], k->text, k->len)) return *out = s->set[i], 1;
    }   // one the page does not have: the runtime says so
    // The mods start before the game has registered what it can do (rt_boot): until then every mod that requires something counts as left
    // out (mod_game_let_in), which each .wasm mod does. The log says so once here, instead of a refusal without a reason.
    const int game = k->what == WASM_ASK_FLAG || k->what == WASM_ASK_VALUE || k->what == WASM_ASK_SET_FLAG || k->what == WASM_ASK_GIVE || k->what == WASM_ASK_TOAST ||
                     k->what == WASM_ASK_TUTORIAL;
    if (game && !mod_capabilities_ready()) {
        static const char line[] = "asks for flags, values or actions before the game has started: 0 (wait for an event)";
        uint32_t none;
        if (!s->early++) s->ask(s->mod, &(WasmModAsk){.what = WASM_ASK_LOG, .text = line, .len = sizeof line - 1}, &none);
        return *out = 0, 1;
    }
    s->refused = s->ask(s->mod, k, out);
    return !s->refused;
}

static int stopped(const Script *s, int code, int steps, char *why, size_t cap) {
    char text[80];
    if (code == WASM_MOD_OUT_OF_STEPS) snprintf(why, cap, "step limit exceeded: %d %s", steps, steps == START_STEPS ? "at its start" : "an event");
    else if (code == WASM_MOD_REFUSED && s->refused) snprintf(why, cap, "%s", s->refused);
    else snprintf(why, cap, "%s", wasm_stop_text(code, text, sizeof text));
    return 0;
}

// ---- The engine
static int start(void *script, char *why, size_t cap) {
    Script *s = script;
    s->api->host(answer, s), s->api->keep_host(WASM_MOD_SCRIPT, mod_store_answer, s->store);
    settings_changed(s);
    const int code = s->api->start(WASM_MOD_SCRIPT, START_STEPS);
    return code ? stopped(s, code, START_STEPS, why, cap) : 1;
}

static int call(void *script, int on, const ModGameEvent *e, uint32_t seq, char *why, size_t cap) {
    static const char *const names[WASM_FIELDS] = {[WASM_FIELD_ROW] = "row", [WASM_FIELD_FAMILY] = "family", [WASM_FIELD_KIND] = "kind",
                                                   [WASM_FIELD_ZONE] = "zone", [WASM_FIELD_FROM] = "from", [WASM_FIELD_RANK] = "rank",
                                                   [WASM_FIELD_OWN] = "own"};
    Script *s = script;
    uint32_t fields[WASM_FIELDS] = {0};
    if (e) {
        fields[WASM_FIELD_SEQ] = seq, fields[WASM_FIELD_TIME] = (uint32_t)(e->fired_ns / 1000000u);
        for (int i = 0; i < e->n; i++)
            for (int k = 0; k < WASM_FIELDS; k++)
                if (names[k] && !strcmp(names[k], e->field[i])) fields[k] = e->value[i];
    }
    s->refused = NULL;
    const int code = s->api->call(s->handler[on], fields, MOD_WASM_STEPS);
    if (!code) return 1;
    return stopped(s, code, MOD_WASM_STEPS, why, cap);
}

static int hears(void *script, int on) { return ((const Script *)script)->handler[on] >= 0; }
static size_t memory(void *script) { return ((const Script *)script)->api->memory(WASM_MOD_SCRIPT); }

static void close_script(void *script) {
    Script *s = script;
    for (int i = 0; i < MOD_LIMIT; i++)
        if (scripts[i] == s) scripts[i] = NULL;
    show(s->id, "", 0);   // its drawing gets nothing from a script that is gone
    s->api->end(WASM_MOD_SCRIPT), wasm_lib_close(s->lib, s->id);
    mod_store_close(s->store);
    free(s);
}

// "on_enemy_defeated" is the handler of "enemy.defeated". -1: of nothing this build knows.
static int handler_of(const char *name) {
    static const struct { const char *name; int on; } own[] = {{"init", MOD_ON_INIT}, {"on_started", MOD_ON_STARTED}, {"on_settings_changed", MOD_ON_SETTINGS}};
    char event[32];
    for (int i = 0; i < 3; i++)
        if (!strcmp(name, own[i].name)) return own[i].on;
    if (strncmp(name, "on_", 3) || snprintf(event, sizeof event, "%s", name + 3) >= (int)sizeof event) return -1;
    char *dot = strchr(event, '_');
    if (dot) *dot = '.';
    const int kind = mod_game_kind(event);
    return kind ? MOD_ON_GAME + kind : -1;
}

static int made(const ModPackage *p) {
    char sha[65], why[ROMFS_MOD_WHY];
    wasm_hash(p->source, p->source_size, sha);
    return wasm_lib_there(sha) ? 1 : romfs_mods_unmet(p->id, why, sizeof why) == ROMFS_MOD_UNBUILT ? -1 : 0;
}

static void *open_script(const ModPackage *p, ModEngineAsk ask, void *mod, char *why, size_t cap) {
    Script *s = calloc(1, sizeof *s);
    const char *no = "out of memory";
    int at = 0;
    while (at < MOD_LIMIT && scripts[at]) at++;
    if (s && at < MOD_LIMIT) {
        snprintf(s->id, sizeof s->id, "%s", p->id);
        wasm_hash(p->source, p->source_size, s->sha);
        s->ask = ask, s->mod = mod, s->pages = ~0u;
        for (int i = 0; i < MOD_LIMIT; i++)   // the system loads one file once: the two would share one memory
            if (scripts[i] && !strcmp(scripts[i]->sha, s->sha)) {
                snprintf(why, cap, "its script is the same file as %s's", scripts[i]->id);
                free(s);
                return NULL;
            }
        s->lib = wasm_lib_open(s->sha, s->id, &s->api, &no);
    }
    if (!s || !s->lib) {
        char reason[ROMFS_MOD_WHY];
        if (s && !wasm_lib_there(s->sha) && romfs_mods_unmet(p->id, reason, sizeof reason) == ROMFS_MOD_UNBUILT) no = reason;
        snprintf(why, cap, "%s", no);
        free(s);
        return NULL;
    }
    s->store = mod_store_open(s->id);
    memset(s->handler, -1, sizeof s->handler);
    for (int i = 0; s->api->handlers[i]; i++) {
        const int on = handler_of(s->api->handlers[i]);
        if (on >= 0) s->handler[on] = (int8_t)i;
    }
    return scripts[at] = s;
}

void mod_wasm_init(void) {
    static const ModEngine engine = {open_script, start, call, hears, settings_changed, memory, close_script, made};
    mod_runtime_engine(&engine);
}
