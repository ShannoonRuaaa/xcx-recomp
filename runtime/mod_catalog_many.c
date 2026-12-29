// Every update asked for in one question (mod_catalog_many.h).
#include "mod_catalog_many.h"

#include <stdio.h>
#include <string.h>

#include "mod_catalog_queue.h"

static CatGetPlan g_one;   // the plan of the mod being looked at
static int g_unknown;      // a size isn't known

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

int cat_get_many_add(const CatGetMany *m) {
    int taken = 0;
    for (int i = 0; i < m->n; i++) {
        const int row = cat_find(m->id[i]);
        if (row < 0 || !cat_get_update(row, &g_one) || !g_one.n) continue;
        only_itself();
        taken += cat_queue_add(&g_one, cat_row(row)->on);
    }
    return taken;
}
