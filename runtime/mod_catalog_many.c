// Installs of several mods asked for in one question (mod_catalog_many.h).
#include "mod_catalog_many.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_catalog_deps.h"
#include "mod_catalog_job.h"
#include "mod_catalog_queue.h"
#include "ui_text.h"

static CatGetPlan g_one;   // the plan of the mod being looked at
static int g_unknown;      // a size isn't known
static int g_goes[CAT_MODS_MAX], g_goes_n;   // the rows that go on with a collection or a setup, as far as it is planned
static int g_rival;        // the one of them that the mod being looked at clashes with, or -1

static int comes(const CatGetMany *m, int row) {
    for (int i = 0; i < m->comes_n; i++)
        if (m->comes[i] == row) return 1;
    return 0;
}

// g_one is the plan of row: adds it. 0 when there is no room.
static int put(CatGetMany *m, int row) {
    if (m->n == CAT_MANY_MAX || m->comes_n + g_one.fetch > CAT_MANY_COMES) return 0;
    snprintf(m->id[m->n], sizeof *m->id, "%s", cat_row(row)->id);
    m->row[m->n++] = row;
    for (int i = 0; i < g_one.n; i++) {
        const CatGetItem *it = &g_one.item[i];
        const int k = it->act == CAT_GET_ON ? -1 : cat_find(it->id);
        if (k < 0 || comes(m, k)) continue;
        m->comes[m->comes_n++] = k;
        m->bytes += it->size;
        g_unknown |= !it->size;
    }
    return 1;
}

static int has(const CatDiff *d, int kind, const char *id) {
    for (int i = 0; d && i < d->count; i++)
        if (d->e[i].kind == kind && (!id || !strcmp(d->e[i].id, id))) return 1;
    return 0;
}

// The first mod g_one turns off that doesn't go off anyway, by the setup d is of; NULL none.
static const char *goes_off_too(const CatDiff *d) {
    for (int i = 0; i < g_one.off_n; i++)
        if (!has(d, CATD_TURN_OFF, g_one.off[i])) return g_one.off[i];
    return NULL;
}

static void goes(int row) {
    for (int i = 0; i < g_goes_n; i++)
        if (g_goes[i] == row) return;
    if (row >= 0 && g_goes_n < CAT_MODS_MAX) g_goes[g_goes_n++] = row;
}
// What g_one turns on, against all that goes on already: cat_get_plan only knows the mods that are on now. By the versions that
// are here: with an update in g_one that ends the clash the mod is still left out, and can be installed from its own page.
static int rival(void) {
    for (int i = 0; i < g_one.n; i++) {
        const int row = cat_find(g_one.item[i].id);
        for (int k = 0; row >= 0 && k < g_goes_n; k++)
            if (cat_rows_clash(row, g_goes[k])) return g_goes[k];
    }
    return -1;
}
// Row can be had and turned on, with something to download and nothing that goes off besides. d: the setup it is for, or NULL.
static int helps(CatGetMany *m, int row, const CatDiff *d) {
    g_rival = -1;
    if (row < 0 || !cat_get_plan(row, &g_one) || !g_one.fetch || goes_off_too(d)) return 0;
    // what stops it from going on is counted from the mods that are on now: a setup that turns some off may make the room
    if (g_one.on_why[0] && !has(d, CATD_TURN_OFF, NULL)) return 0;
    if ((g_rival = rival()) >= 0 || !put(m, row)) return 0;
    for (int i = 0; i < g_one.n; i++) goes(cat_find(g_one.item[i].id));
    return 1;
}

// Why helps said no to the mod id, asked for at range; fits: its row in the library is at such a version, and g_one is its plan.
static void why_not(const char *id, const char *range, int fits, const CatDiff *d, char *out, size_t cap) {
    const CatRow *r = cat_row(cat_find(id));
    char site[CAT_LINK] = "", needs[200];
    const int lib = cat_library_state();
    if (!r) {
        snprintf(out, cap, "%s", menu_text(lib == CAT_LIBRARY_OK ? UI_CAT_QUEUE_NO_NOWHERE : lib == CAT_LIBRARY_OFFLINE ? UI_CAT_QUEUE_NO_OFFLINE
                                           : lib == CAT_LIBRARY_TOO_NEW ? UI_CAT_QUEUE_NO_TOO_NEW : UI_CAT_QUEUE_NO_READING));
    } else if (!fits) {
        char words[CAT_LINE];
        cat_range_words(range, words, sizeof words);
        snprintf(out, cap, menu_text(UI_CAT_QUEUE_NO_VERSION), r->version, words);
    } else if (r->flags & CAT_F_MANUAL && (cat_row_site(r, site, sizeof site), site[0])) {
        snprintf(out, cap, menu_text(UI_CAT_QUEUE_NO_SITE), site);
    } else if ((r->flags & CAT_F_AVAILABLE) && r->unmet[0]) {
        snprintf(out, cap, "%s", menu_text(UI_CAT_QUEUE_NO_UNMET));
    } else if (g_one.cant_id[0] && !strcmp(g_one.cant_id, id)) {
        snprintf(out, cap, "%s", g_one.cant_why);
    } else if (g_one.cant_id[0]) {
        snprintf(needs, sizeof needs, menu_text(UI_CAT_P_NEEDS_FIRST), g_one.cant_name);
        snprintf(out, cap, "%s: %s", needs, g_one.cant_why);
    } else if (g_rival >= 0) {
        snprintf(out, cap, menu_text(UI_CAT_QUEUE_NO_OFF), cat_row(g_rival)->name);
    } else if (goes_off_too(d)) {
        snprintf(out, cap, menu_text(UI_CAT_QUEUE_NO_OFF), cat_row(cat_find(goes_off_too(d)))->name);
    } else {
        snprintf(out, cap, "%s", g_one.on_why[0] ? g_one.on_why : menu_text(UI_CAT_QUEUE_FULL));
    }
}

void cat_collection_get(const CatCollection *c, CatCollectionPlan *plan, CatGetMany *out) {
    memset(out, 0, sizeof *out);
    g_unknown = g_goes_n = 0;
    for (int i = 0; i < plan->turn_on_count; i++) goes(plan->turn_on[i]);
    int kept = 0;
    for (int i = 0; i < plan->missing_count; i++) {
        const CatCollectionMod *mod = &c->mods[plan->missing[i]];
        const int row = cat_find(mod->id);
        const CatRow *r = cat_row(row);
        // one that is here at another version stays as it is: the player may have it so for a reason
        const int fits = r && (r->flags & CAT_F_AVAILABLE) && cat_version_matches(r->version, mod->range) == 1;
        if (fits && helps(out, row, NULL)) continue;
        plan->missing[kept] = plan->missing[i];
        char *why = plan->missing_why[kept++];
        why[0] = 0;
        if (!r || (r->flags & CAT_F_AVAILABLE)) why_not(mod->id, mod->range, fits, NULL, why, sizeof *plan->missing_why);
    }
    plan->missing_count = kept, kept = 0;
    for (int i = 0; i < plan->skipped_count; i++) {
        if (helps(out, plan->skipped[i], NULL)) continue;
        plan->skipped[kept] = plan->skipped[i];
        if (kept != i) memcpy(plan->skipped_why[kept], plan->skipped_why[i], sizeof *plan->skipped_why);
        kept++;
    }
    plan->skipped_count = kept;
    if (g_unknown) out->bytes = 0;
}

// The major version a setup has the mod at, as a range; "" any.
static void major_of(const CatProfile *p, const char *id, char range[CAT_VERSION]) {
    unsigned v[3];
    range[0] = 0;
    for (int i = 0; i < p->mod_count; i++)
        if (!strcmp(p->mods[i].id, id) && cat_version_parse(p->mods[i].version, v)) snprintf(range, CAT_VERSION, "%u.x", v[0]);
}

static int asked_for(const CatGetMany *m, const char *id) {
    for (int i = 0; i < m->n; i++)
        if (!strcmp(m->id[i], id)) return 1;
    return 0;
}

void cat_profile_get(const CatProfile *p, CatDiff *d, CatGetMany *out) {
    memset(out, 0, sizeof *out);
    g_unknown = g_goes_n = 0;
    if (!has(d, CATD_NOT_INSTALLED, NULL) && !has(d, CATD_BLOCKED, NULL)) return;
    for (int i = 0; i < d->count; i++)
        if (d->e[i].kind == CATD_TURN_ON) goes(d->e[i].row);
    for (int i = 0; i < d->count; i++) {
        CatDiffEntry *e = &d->e[i];
        char range[CAT_VERSION];
        e->why[0] = 0;
        if (e->kind == CATD_NOT_INSTALLED) {
            const int row = cat_find(e->id);
            major_of(p, e->id, range);
            const int fits = row >= 0 && cat_version_matches(cat_row(row)->version, range) == 1;
            if (!fits || !helps(out, row, d)) why_not(e->id, range, fits, d, e->why, sizeof e->why);
        } else if (e->kind == CATD_BLOCKED && !asked_for(out, e->id) && !helps(out, e->row, d)) {
            // to names the need; the plan may have stopped further down
            const char *off = g_rival >= 0 ? cat_row(g_rival)->name : goes_off_too(d) ? cat_row(cat_find(goes_off_too(d)))->name : NULL;
            if (g_one.cant_id[0]) snprintf(e->why, sizeof e->why, strcmp(g_one.cant_name, e->to) ? "%s: %s" : "%.0s%s", g_one.cant_name, g_one.cant_why);
            else if (g_one.fetch && off) snprintf(e->why, sizeof e->why, menu_text(UI_CAT_QUEUE_NO_OFF), off);
            else if (g_one.fetch) snprintf(e->why, sizeof e->why, "%s", g_one.on_why[0] ? g_one.on_why : menu_text(UI_CAT_QUEUE_FULL));
        }
    }
    // one that is here and whose needs are, but further down something comes first
    for (int i = 0; i < d->count; i++)
        if (d->e[i].kind == CATD_TURN_ON && cat_row(d->e[i].row)->need_count && !asked_for(out, d->e[i].id)) (void)helps(out, d->e[i].row, d);
    if (g_unknown) out->bytes = 0;

    CatDiffEntry *all = calloc((size_t)(d->count + out->comes_n) + 1, sizeof *all);   // grouped by kind as before
    if (!all) {   // then nothing is offered
        memset(out, 0, sizeof *out);
        return;
    }
    int n = 0;
    for (int late = 0; late < 2; late++) {
        for (int i = 0; i < d->count; i++) {
            const CatDiffEntry *e = &d->e[i];
            if ((e->kind > CATD_INSTALL) != late) continue;
            if ((e->kind == CATD_NOT_INSTALLED || e->kind == CATD_BLOCKED) && asked_for(out, e->id)) continue;
            all[n++] = *e;
        }
        for (int i = 0; !late && i < out->comes_n; i++, n++) {
            all[n].kind = CATD_INSTALL, all[n].row = out->comes[i];
            snprintf(all[n].id, sizeof all[n].id, "%s", cat_row(out->comes[i])->id);
            snprintf(all[n].name, sizeof all[n].name, "%s", cat_row(out->comes[i])->name);
        }
    }
    const int room = d->count + out->comes_n + 1;
    free(d->e);
    d->e = all, d->count = n, d->cap = room;
}

int cat_profile_over(const CatDiff *d, const CatGetMany *m, char *why, size_t cap) {
    static int on[CAT_MODS_MAX + CAT_MANY_COMES], off[CAT_MODS_MAX];
    int on_n = 0, off_n = 0;
    for (int i = 0; i < d->count; i++) {
        const CatDiffEntry *e = &d->e[i];
        if (e->kind == CATD_TURN_ON && on_n < CAT_MODS_MAX) on[on_n++] = e->row;
        if (e->kind == CATD_TURN_OFF && off_n < CAT_MODS_MAX) off[off_n++] = e->row;
    }
    for (int i = 0; m && i < m->comes_n; i++) on[on_n++] = m->comes[i];
    return cat_files_over(on, NULL, on_n, off, off_n, why, cap);
}

// Leaves the mod alone in g_one, as what the player says yes to.
static void only_itself(void) {
    const CatGetItem it = g_one.item[g_one.n - 1];
    memset(&g_one, 0, sizeof g_one);
    g_one.item[0] = it, g_one.n = g_one.fetch = 1, g_one.bytes = it.size;
}

int cat_update_went_back(const CatRow *r) {
    return (r->flags & CAT_F_UPDATE) && r->kept && r->kept_version[0] && !strcmp(r->kept_version, r->update_version);
}

void cat_updates_get(CatGetMany *out, int *left, int *left_n) {
    memset(out, 0, sizeof *out);
    g_unknown = *left_n = 0;
    for (int i = 0; i < cat_count(); i++) {
        const CatRow *r = cat_row(i);
        if ((r->flags & (CAT_F_UPDATE | CAT_F_AVAILABLE | CAT_F_MANUAL)) != CAT_F_UPDATE) continue;
        if (cat_update_went_back(r)) continue;
        if (!cat_get_update(i, &g_one)) left[(*left_n)++] = i;
        else only_itself(), put(out, i);
    }
    if (g_unknown) out->bytes = 0;
}

int cat_get_many_add(const CatGetMany *m, const CatCollection *collection) {
    int taken = 0;
    for (int i = 0; i < m->n; i++) {
        const int row = cat_find(m->id[i]);
        if (row < 0 || !(collection ? cat_get_plan(row, &g_one) : cat_get_update(row, &g_one)) || !g_one.n) continue;
        if (!collection) only_itself();
        taken += cat_queue_add_for(&g_one, collection || cat_row(row)->on, collection ? collection->id : "");
    }
    return taken;
}

int cat_get_many_add_setup(const CatGetMany *m, const CatProfile *p) {
    int taken = 0;
    for (int i = 0; i < m->n; i++) {
        const int row = cat_find(m->id[i]);
        if (row < 0 || !cat_get_plan(row, &g_one) || !g_one.n) continue;
        g_one.off_n = 0;   // the setup has turned off what it does: any other is a question of its own (CAT_QUEUE_CHANGED)
        taken += cat_queue_add_setup(&g_one);
    }
    if (taken) cat_queue_order((const char (*)[CAT_ID])p->order, p->order_count);
    return taken;
}
