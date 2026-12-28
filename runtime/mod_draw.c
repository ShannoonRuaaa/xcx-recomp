// Mods that draw (mod_draw.h).
//
// The values. The rules run on the game's threads and this on the overlay's. Read one by one, two values could be from both sides
// of a defeat, so a draw sees a copy of all of them made in one go (mod_rules_values).
#include "mod_draw.h"
#include "battle_actors.h"
#include "host.h"
#include "mod_data_pages.h"
#include "mod_events.h"
#include "mod_ids.h"
#include "mod_json.h"
#include "mod_rules.h"
#include "mod_state.h"
#include "mod_status.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "mod_wasm.h"
#include "wasm_kit.h"
#include "wasm_lib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { STEPS = 10000, START_STEPS = 1000000, FILE_MAX = 1 << 20 };   // a draw's; a module's own start code's; the file's, as wasm_check.c's

typedef struct {
    char id[64], folder[65], sha[65];   // sha: of its .wasm
    void *lib;
    const WasmModApi *api;
    int live, awake;    // live: not stopped. awake: asked at the next frame
    int rules;          // its mod.json has "logic": it is not asked before its values are there (they load with the save)
    int nvals, nsets;
    ModRulesValues vals;
    char set_name[MOD_FIELD_MAX][65];
    uint32_t set[MOD_FIELD_MAX];
    uint8_t shown[WASM_MOD_STATE];   // what its logic gave last with show (mod_wasm.h)
    uint32_t nshown, showed;
    const char *left[16];   // reasons its shapes were left out, logged once each: more than wasm_draw.c has
    char missed[8][65];    // names it asked for that it has no value or setting of, logged once each; past these one line says there are more
    int nmissed;
} DrawMod;
static DrawMod mods[MOD_DRAW_MAX];
static int nmods;
static char off[ROMFS_MODS_MAX][65];   // folders of the ones that asked to draw and don't: their rows in the Mods tab say so
static int noff;

static void not_drawn(const char *folder) {
    if (noff < ROMFS_MODS_MAX) snprintf(off[noff++], sizeof off[0], "%s", folder);
}

// The module a mod's mod.json names, read: its hash in sha. 1 found, 0 the mod draws nothing, -1 it has a mistake (said).
static int module_of(const char *folder, char sha[65], int *rules) {
    char path[1300], name[64];
    uint64_t n = 0;
    if (snprintf(path, sizeof path, "%s/%s/mod.json", romfs_mods_dir(), folder) >= (int)sizeof path) return 0;
    char *text = (char *)plat_file_read(path, &n);
    if (!text) return 0;
    const int has = json_has(text, n, "draw"), named = has && json_copy(text, n, "draw", name, sizeof name);
    // without "requires" an older game would run the rules and show nothing: the mod must say what it needs. "wasm-mods" is not enough:
    // it was there before "draw" was
    const int needs = json_lists(text, text + n, "requires", "wasm-draw");
    *rules = json_has(text, n, "logic");
    free(text);
    if (!has) return 0;
    const size_t len = named ? strlen(name) : 0;
    int ok = len > 5 && len < sizeof name && !strcmp(name + len - 5, ".wasm");
    for (size_t i = 0; ok && i + 5 < len; i++)
        ok = (name[i] >= 'a' && name[i] <= 'z') || (name[i] >= '0' && name[i] <= '9') || name[i] == '_' || name[i] == '-';
    if (!ok || !needs) {
        rt_log("mod draw: %s/mod.json: not drawn: %s", folder,
               !ok ? "\"draw\" is the name of a .wasm file in the mod's folder (a-z, 0-9, _ and -)" : "it needs \"requires\": [\"wasm-draw\"]");
        return -1;
    }
    snprintf(path, sizeof path, "%s/%s/%s", romfs_mods_dir(), folder, name);
    const int64_t size = plat_file_size(path);
    uint8_t *wasm = size > 0 && size <= FILE_MAX ? plat_file_read(path, &n) : NULL;
    if (!wasm) {
        rt_log("mod draw: %s: not drawn: %s is not there, can't be read or is larger than 1 MB", folder, name);
        return -1;
    }
    wasm_hash(wasm, n, sha);
    free(wasm);
    return 1;
}

static void start(DrawMod *m) {
    const int code = m->api->start(WASM_MOD_DRAWS, START_STEPS);
    m->live = m->awake = !code;
    char text[80];
    if (!code) return;
    rt_log("mod draw: %s: its module %s at its start: no box until a save loads", m->id, wasm_stop_text(code, text, sizeof text));
    mod_status_set(m->folder, UI_MODS_STATUS_NOT_DRAWN, NULL, 0);
}

static void let_go(DrawMod *m) {
    if (m->api) m->api->end(WASM_MOD_DRAWS);
    plat_lib_close(m->lib), m->lib = NULL;
}

static int open_mod(DrawMod *m, const DrawMod *next, int count) {
    const char *why;
    for (const DrawMod *o = next; o < next + count; o++)   // the system loads one file once: the two would share one memory
        if (o->lib && !strcmp(o->sha, m->sha)) {
            rt_log("mod draw: %s: not drawn: its module is the same file as %s's", m->id, o->id);
            return 0;
        }
    m->lib = wasm_lib_open(m->sha, &m->api, &why);
    if (m->lib && !m->api->draw) why = "its module has no draw", m->api = NULL;
    if (m->lib && m->api) {
        start(m);
        if (m->live) rt_log("mod draw: %s: on", m->id);
        return 1;
    }
    rt_log("mod draw: %s: not drawn: %s", m->id, why);
    plat_lib_close(m->lib);
    return 0;
}

static void read_mods(void) {
    static char folders[ROMFS_MODS_MAX][65];
    static DrawMod next[MOD_DRAW_MAX];
    const int n = romfs_mods_enabled(folders, ROMFS_MODS_MAX);
    int count = 0;
    noff = 0;
    for (int i = 0; i < n; i++) {
        DrawMod m = {0};
        const int found = module_of(folders[i], m.sha, &m.rules);
        if (found < 0) not_drawn(folders[i]);
        if (found <= 0) continue;
        if (count == MOD_DRAW_MAX) {
            rt_log("mod draw: %s: not drawn: %d mods at most", folders[i], MOD_DRAW_MAX);
            not_drawn(folders[i]);
            continue;
        }
        snprintf(m.folder, sizeof m.folder, "%s", folders[i]);
        mod_ids_id_of(folders[i], m.id);
        next[count++] = m;
    }
    // the ones that stay keep their library and its memory; the rest are let go before any other is loaded
    for (int i = 0; i < nmods; i++) {
        int k = 0;
        while (k < count && (strcmp(next[k].id, mods[i].id) || strcmp(next[k].sha, mods[i].sha))) k++;
        if (k < count && !next[k].lib) { const int has = next[k].rules; next[k] = mods[i], next[k].rules = has; }
        else let_go(&mods[i]), rt_log("mod draw: %s: off", mods[i].id);
    }
    nmods = 0;
    for (int i = 0; i < count; i++) {
        if (next[i].lib || open_mod(&next[i], next, count)) mods[nmods++] = next[i];
        else not_drawn(next[i].folder);
    }
}

static void read_settings(DrawMod *m) {
    static ModView page;
    m->nsets = 0;
    if (mod_data_page(m->folder, &page) != 1) return;
    for (int i = 0; i < page.field_count && i < MOD_FIELD_MAX; i++) {
        const ModField *f = &page.fields[i];
        snprintf(m->set_name[m->nsets], sizeof m->set_name[0], "%s", f->id);
        m->set[m->nsets++] = (uint32_t)(f->next_start ? f->start_value : f->value);   // on or off: 1 or 0; a choice: its place in the list, from 0
    }
}

static int due(const DrawMod *m) { return m->live && m->awake && (m->nvals >= 0 || !m->rules); }

static int boxes;   // mods that draw are on
int mod_draw_boxes(void) { return __atomic_load_n(&boxes, __ATOMIC_RELAXED); }

int mod_draw_wants(void) {
    static uint32_t gen = ~0u, switches, loads, rules, pages, shows;
    const uint32_t g = romfs_mods_generation(), s = mod_state_switches(), l = mod_state_save_loads();
    const uint32_t r = mod_rules_version(), p = mod_data_pages_version(), w = mod_wasm_shows();   // before the reads they stand for
    // a switch counts twice: the list is new, and a little later the mods' state is read again, which takes the lines in the Mods tab away
    const int listed = g != gen, said = listed || s != switches, loaded = l != loads;
    if (listed) gen = g, read_mods(), __atomic_store_n(&boxes, nmods > 0, __ATOMIC_RELAXED);
    switches = s;
    for (int i = 0; i < noff && (said || loaded); i++) mod_status_set(off[i], UI_MODS_STATUS_NOT_DRAWN, NULL, 0);   // a line is one save's
    if (!nmods) {
        loads = l;
        return 0;
    }
    const int new_rules = said || loaded || r != rules, new_pages = said || p != pages;
    int any = 0;
    for (int i = 0; i < nmods; i++) {
        DrawMod *m = &mods[i];
        if (loaded && !m->live) start(m);
        if (said && !m->live) mod_status_set(m->folder, UI_MODS_STATUS_NOT_DRAWN, NULL, 0);   // the switch took the last line away
        if (new_rules) {
            static uint32_t was[MOD_RULES_VALUES];
            const int had = m->nvals;
            memcpy(was, m->vals.v, sizeof was);
            m->nvals = mod_rules_values(m->id, &m->vals);
            if (loaded || had != m->nvals || (had > 0 && memcmp(was, m->vals.v, (size_t)had * sizeof was[0]))) m->awake = 1;
        }
        if (new_pages) read_settings(m), m->awake = 1;
        if ((listed || w != shows) && mod_wasm_shown(m->id, &m->showed, m->shown, &m->nshown)) m->awake = 1;
        if (due(m)) any = 1;
    }
    loads = l, rules = r, pages = p, shows = w;
    return any;
}

int mod_draw_count(void) { return nmods; }

// A name the draw asked for that is not there. A module can make up a new one each frame: the log gets a few.
static void miss(DrawMod *m, const char *name) {
    enum { KEEP = sizeof m->missed / sizeof m->missed[0] };
    for (int k = 0; k < m->nmissed && k < KEEP; k++)
        if (!strcmp(m->missed[k], name)) return;
    if (m->nmissed > KEEP) return;
    if (m->nmissed++ == KEEP) {
        rt_log("mod draw: %s: it asks for more names that its mod.json does not have", m->id);
        return;
    }
    snprintf(m->missed[m->nmissed - 1], sizeof m->missed[0], "%s", name);
    rt_log("mod draw: %s: it asks for \"%s\", which its mod.json does not have: 0", m->id, name);
}

// The family of the enemy the player has targeted. A few reads of the game's memory, so not every frame, and only while a box is asked for.
static uint32_t target_family(uint64_t now_ms) {
    enum { LOOK_MS = 100 };
    static uint64_t looked;
    static uint32_t family;
    if (looked && now_ms - looked < LOOK_MS) return family;
    looked = now_ms;
    uint64_t foe = 0;
    if (!battle_actor_target(battle_actor_leader(), &foe) || !battle_actor_family(foe, &family)) family = 0;
    return family;
}

int mod_draw_frame(int i, uint64_t now_ms, const WasmBox **box, const WasmShape **shapes, int *n) {
    DrawMod *m = &mods[i];
    if (!due(m)) return 0;
    const WasmModFeed feed = {.nvalues = m->nvals > 0 ? (uint32_t)m->nvals : 0, .nsettings = (uint32_t)m->nsets, .values = m->vals.v, .settings = m->set, .target = target_family(now_ms),
                              .value_names = (const char (*)[48])m->vals.name, .setting_names = (const char (*)[65])m->set_name};
    int stay = 0;
    const int code = m->api->draw((uint32_t)now_ms, &feed, m->shown, m->nshown, STEPS, &stay);
    if (code) {
        m->live = 0;
        char text[80];
        rt_log("mod draw: %s: stopped: its draw %s (%u steps): its box is gone until a save loads; its rules go on", m->id,
               wasm_stop_text(code, text, sizeof text), m->api->steps_used(WASM_MOD_DRAWS));
        mod_status_set(m->folder, UI_MODS_STATUS_NOT_DRAWN, NULL, 0);
        return 0;
    }
    const char *missed = m->api->missed();
    if (missed) miss(m, missed);
    m->awake = stay;
    if (!stay) return 0;
    *n = m->api->shapes(box, shapes);
    if (!*box) mod_draw_left_out(i, "all of it: draw returned 1 without a call of box()");
    return *box != NULL;
}

void mod_draw_left_out(int i, const char *why) {
    for (size_t k = 0; k < sizeof mods[i].left / sizeof mods[i].left[0]; k++) {
        if (mods[i].left[k] == why) return;
        if (mods[i].left[k]) continue;
        mods[i].left[k] = why;
        rt_log("mod draw: %s: left out of its box: %s", mods[i].id, why);
        return;
    }
}

const char *mod_draw_text(const char *name, void *i) {
    static char text[MOD_ACT_TEXT];
    return mod_rules_text(mods[*(const int *)i].id, name, text, sizeof text) ? text : NULL;
}

int mod_draw_place(float *top, float h) {
    if (*top + h > MOD_DRAW_BOTTOM) return 0;
    *top += h + MOD_DRAW_GAP;
    return 1;
}
