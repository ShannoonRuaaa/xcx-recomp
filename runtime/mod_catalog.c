// The list of mods as its reader has it (mod_catalog.h): the published set, copied from a source (mod_catalog_source.h). In the
// game the source is mod_catalog_source.c (the mods folder, the library, the Lua runtime, the data mods); without one there
// are no rows and no memory is held. Plain C: no platform calls, so tests build it alone. Everything here runs on the reader's thread.
#include "mod_catalog_deps.h"
#include "mod_catalog_source.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static CatRow *g_rows;             // CAT_MODS_MAX and CAT_SETTINGS_MAX of them, from the first source on
static CatSetting *g_settings;
static int g_count, g_setting_count;
static uint64_t g_generation;
static const CatSource *g_source;

// 1 when there is room for the published set.
static int rows_room(void) {
    if (!g_rows) g_rows = calloc(CAT_MODS_MAX, sizeof *g_rows);
    if (!g_settings) g_settings = calloc(CAT_SETTINGS_MAX, sizeof *g_settings);
    return g_rows && g_settings;
}

int cat_source_use(const CatSource *s) {
    g_source = s && rows_room() ? s : NULL;
    return !s || g_source;
}

void cat_refresh(void) {
    int n = 0, ns = 0;
    if (!g_source || !g_source->take(g_rows, &n, g_settings, &ns)) return;
    g_count = n < 0 ? 0 : n > CAT_MODS_MAX ? CAT_MODS_MAX : n;
    g_setting_count = ns < 0 ? 0 : ns > CAT_SETTINGS_MAX ? CAT_SETTINGS_MAX : ns;
    g_generation++;
}

uint64_t cat_generation(void) { return g_generation; }
int cat_count(void) { return g_count; }
const CatRow *cat_row(int i) { return i >= 0 && i < g_count ? &g_rows[i] : 0; }
int cat_setting_count(void) { return g_setting_count; }
const CatSetting *cat_setting(int i) { return i >= 0 && i < g_setting_count ? &g_settings[i] : 0; }

int cat_find(const char *id) {
    for (int i = 0; id && i < g_count; i++)
        if (!strcmp(g_rows[i].id, id)) return i;
    return -1;
}

int cat_find_installed(const char *id) {
    const int row = cat_find(id);
    return row >= 0 && (g_rows[row].flags & CAT_F_AVAILABLE) ? -1 : row;
}

void cat_row_seen(int row) {
    if (row < 0 || row >= g_count) return;
    if (g_source && g_source->row_seen) g_source->row_seen(row);
    if (!(g_rows[row].flags & (CAT_F_NEW | CAT_F_UPDATED))) return;
    g_rows[row].flags &= ~(unsigned)(CAT_F_NEW | CAT_F_UPDATED);
    g_generation++;
}

int cat_source_file(int row, const char *rel, char *out, size_t cap) {
    if (out && cap) out[0] = 0;
    if (!g_source || !g_source->file || row < 0 || row >= g_count) return 0;
    return g_source->file(&g_rows[row], rel, out, cap);
}

int cat_part_setting(const char *mod_id) { return g_source && g_source->part ? g_source->part(mod_id) : -1; }

int cat_page(int row, ModView *out) {
    return g_source && g_source->page && row >= 0 && row < g_count && g_source->page(&g_rows[row], out);
}

int cat_mod_name(const char *mod_id, char *out, size_t cap) {
    const int part = cat_part_setting(mod_id), row = part >= 0 ? g_settings[part].row : cat_find(mod_id);
    if (cap) out[0] = 0;
    if (row < 0) return 0;
    snprintf(out, cap, "%s%s%s", g_rows[row].name, part >= 0 ? ": " : "", part >= 0 ? g_settings[part].label : "");
    return 1;
}

// Turns the row on or off through the source (a test without one: only the copy changes), then shows the change in
// the copy at once; the source's next set confirms it (or puts it back, when its list could not be written).
int cat_set_on(int row, int on) {
    if (row < 0 || row >= g_count) return -1;
    CatRow *r = &g_rows[row];
    if (r->on == !!on) return 0;
    if (r->flags & CAT_F_AVAILABLE)   // not installed: turning on starts the install; the row stays as it is until the
        return on && g_source && g_source->set_on ? g_source->set_on(r, 1) : -1;   // rows come back with it installed (off)
    if (on && r->health == CAT_HEALTH_BLOCKED) return -1;
    if (g_source && (!g_source->set_on || g_source->set_on(r, !!on) < 0)) return -1;
    r->on = !!on;
    for (int i = 0; !on && (r->flags & CAT_F_PARTS) && i < g_setting_count; i++)   // off is every part off
        if (g_settings[i].row == row) snprintf(g_settings[i].stored, sizeof g_settings[i].stored, "b:0");
    const int waits = !(on && r->builds);   // its files are made first: that is nothing to restart for, and the source's next set says so
    if (waits && r->applies >= CAT_APPLIES_LOAD) r->flags ^= CAT_F_PENDING;   // back to where it was clears the pending mark
    // A mod in parts has the bit while any part waits, and some may have waited before this: it stays set until the source
    // counts them again.
    if (waits && r->applies == CAT_APPLIES_RESTART) r->waits = r->flags & CAT_F_PARTS ? r->waits | CAT_WAITS_SWITCH : r->waits ^ CAT_WAITS_SWITCH;
    cat_deps_apply(g_rows, g_count);   // dependencies on it follow
    g_generation++;
    return 0;
}

int cat_again(int row) {
    if (row < 0 || row >= g_count || !g_rows[row].again || !g_source || !g_source->set_on || g_source->set_on(&g_rows[row], 1) < 0) return -1;
    g_rows[row].again = 0;   // the button goes at once; the source's next set says how it stands
    g_generation++;
    return 0;
}

// ---- the load order
static int by_rank(const void *a, const void *b) {
    return g_rows[*(const int *)a].load_rank - g_rows[*(const int *)b].load_rank;
}
int cat_load_order(char (*ids)[CAT_ID], int cap) {
    if (g_source) return g_source->order ? g_source->order(ids, cap) : 0;
    static int at[CAT_MODS_MAX];
    int n = 0;
    for (int i = 0; i < g_count; i++)
        if (g_rows[i].on && g_rows[i].load_rank) at[n++] = i;
    qsort(at, (size_t)n, sizeof *at, by_rank);
    if (n > cap) n = cap;
    for (int i = 0; i < n; i++) memcpy(ids[i], g_rows[at[i]].id, CAT_ID);
    return n;
}
int cat_load_order_waits(void) { return g_source && g_source->order_waits ? g_source->order_waits() : 0; }
int cat_load_order_set(const char (*ids)[CAT_ID], int n) {
    if (g_source) return g_source->set_order ? g_source->set_order(ids, n) != 0 : 1;
    static int at[CAT_MODS_MAX], rank[CAT_MODS_MAX];   // the named rows and the places they take up between them
    int k = 0;
    for (int i = 0; i < n && k < CAT_MODS_MAX; i++) {
        const int row = cat_find(ids[i]);
        if (row >= 0 && g_rows[row].on && g_rows[row].load_rank) at[k++] = row;
    }
    for (int i = 0; i < k; i++) {
        int j = i;
        for (; j && rank[j - 1] > g_rows[at[i]].load_rank; j--) rank[j] = rank[j - 1];
        rank[j] = g_rows[at[i]].load_rank;
    }
    for (int i = 0; i < k; i++) g_rows[at[i]].load_rank = rank[i];
    g_generation++;
    return 1;
}

int cat_set_on_part(int part, int on) {
    if (part < 0 || part >= g_setting_count || !(g_rows[g_settings[part].row].flags & CAT_F_PARTS)) return -1;
    CatSetting *s = &g_settings[part];
    CatRow *r = &g_rows[s->row];
    if (on && !strcmp(s->stored, "b:1")) return 0;   // an off is always written: cat_set_on may have turned this part on with the row
    if (g_source && (!g_source->set_part || g_source->set_part(s->row, s->key, !!on) < 0)) return -1;
    snprintf(s->stored, sizeof s->stored, "b:%d", !!on);
    r->on = 0;
    for (int i = 0; i < g_setting_count; i++) r->on |= g_settings[i].row == s->row && !strcmp(g_settings[i].stored, "b:1");
    for (int i = 0; i < g_count; i++)
        for (int d = 0; d < g_rows[i].need_count; d++) {
            CatDep *dep = &g_rows[i].needs[d];
            if (!strcmp(dep->entry, r->id) && !strcmp(dep->part, s->key) && dep->part_state != CAT_PART_GONE)
                dep->part_state = on || s->held_by[0] ? CAT_PART_ON : CAT_PART_OFF;
        }
    cat_deps_apply(g_rows, g_count);
    g_generation++;
    return 0;
}
