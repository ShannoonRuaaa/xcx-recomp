// The plan of an install (mod_catalog_need.h).
#include "mod_catalog_need.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_catalog_deps.h"
#include "mod_catalog_job.h"
#include "mod_catalog_source.h"
#include "mod_catalog_withdrawn.h"
#include "mod_library.h"
#include "mod_settings.h"   // MOD_LIMIT
#include "platform/platform.h"
#include "romfs_mods.h"
#include "ui_text.h"

_Static_assert(CAT_GET_MAX == MODLIB_SET_MAX, "the library places a plan in one install");

// How deep needs are followed: gather_needs holds a mod's needs on the stack (some 9 KB a level).
#define DEEP 48

typedef struct {
    CatGetPlan *plan;
    int depth;
    unsigned char seen[CAT_MODS_MAX];   // walked: a cycle or a shared need is listed once
    unsigned char renew[CAT_MODS_MAX];  // the installed version doesn't fit, the library's does
    int again;                          // renew grew: what was walked before may need something else now
} Gather;

static int here(const CatRow *r) { return !(r->flags & CAT_F_AVAILABLE); }

// The version row has once the plan is done.
static const char *version_after(const Gather *w, int row) {
    return w->renew[row] ? cat_row(row)->update_version : cat_version_next(cat_row(row));
}

static int stop(CatGetPlan *p, const char *id, const char *name, const char *why) {
    snprintf(p->cant_id, sizeof p->cant_id, "%s", id);
    snprintf(p->cant_name, sizeof p->cant_name, "%s", name);
    snprintf(p->cant_why, sizeof p->cant_why, "%s", why);
    return 0;
}

// What a row will need: an update may need other mods than the version that is here, and the library's list says so.
static int needs_after(const Gather *w, int row, CatDep out[CAT_NEEDS]) {
    const CatRow *r = cat_row(row);
    int n = r->need_count;
    memcpy(out, r->needs, sizeof r->needs);
    if (!w->renew[row]) return n;
    enum { PAGE = 65537 };
    char *json = malloc(PAGE), requires[MODLIB_REQUIRES_CAP];
    CatRow *page = calloc(1, sizeof *page);
    int known = json && page && modlib_page(r->id, json, PAGE) && cat_card_json(page, json, strlen(json), "en", NULL, NULL);
    if (page && modlib_requires(r->id, requires)) cat_card_ini(page, requires, strlen(requires), NULL, NULL), known = 1;
    if (known) {
        n = page->need_count;
        memcpy(out, page->needs, sizeof page->needs);
    }
    free(page);
    free(json);
    return n;
}

// An installed mod, not part of the plan's changes, that needs row as it is and not as it would be; -1 none.
static int needs_the_old(const Gather *w, int row) {
    const CatRow *r = cat_row(row);
    for (int i = 0; i < cat_count(); i++) {
        const CatRow *o = cat_row(i);
        if (i == row || !here(o) || w->renew[i]) continue;
        for (int d = 0; d < o->need_count; d++)
            if (!strcmp(o->needs[d].id, r->id) && cat_dep_matches(&o->needs[d], cat_version_next(r)) == 1 &&
                cat_dep_matches(&o->needs[d], r->update_version) != 1) return i;
    }
    return -1;
}

// Why name, which is here at version, doesn't do for d, an entry of the mod user.
static void wrong_version(const CatDep *d, const char *name, const char *version, const char *user, char *out, size_t cap) {
    char words[CAT_LINE], label[CAT_NAME + CAT_LINE];
    cat_range_words(d->range, words, sizeof words);
    snprintf(label, sizeof label, "%s%s%s", name, words[0] ? " " : "", words);
    if (cat_dep_matches(d, version) < 0) snprintf(out, cap, menu_text(UI_CAT_NEED_BAD_RANGE), label);
    else if (!version[0]) snprintf(out, cap, menu_text(UI_CAT_NEED_NO_VERSION), label);
    else snprintf(out, cap, menu_text(UI_CAT_QUEUE_CANT_VERSION), version, user, words);
}

static int walk(Gather *w, int row);
static int gather_needs(Gather *w, int row);

// One thing row needs that is one part of an entry in parts, whose row is j: here already or not to be had, for the game downloads no parts.
static int walk_part(Gather *w, int row, int j, const CatDep *d) {
    CatGetPlan *p = w->plan;
    char name[CAT_NAME], why[400];
    if (!here(cat_row(j)) || d->part_state == CAT_PART_GONE) {
        cat_missing_need(d, name, sizeof name, why, sizeof why);
        return stop(p, d->entry, name, why);
    }
    if (cat_dep_matches(d, d->part_version) != 1) {
        wrong_version(d, d->name, d->part_version, cat_row(row)->name, why, sizeof why);
        return stop(p, d->entry, d->name, why);
    }
    if (!w->seen[j] && !gather_needs(w, j)) return 0;
    if (d->part_state == CAT_PART_ON) return 1;
    for (int i = 0; i < p->n; i++)
        if (!strcmp(p->item[i].id, d->id)) return 1;
    if (p->n == CAT_GET_MAX) return stop(p, d->entry, d->name, menu_text(UI_CAT_QUEUE_CANT_MANY));
    CatGetItem *it = &p->item[p->n++];
    memset(it, 0, sizeof *it);
    snprintf(it->id, sizeof it->id, "%s", d->id);
    snprintf(it->name, sizeof it->name, "%s", d->name);
    snprintf(it->version, sizeof it->version, "%s", d->part_version);
    it->act = CAT_GET_ON;
    return 1;
}

// One thing row needs. 0 when it can't be had.
static int walk_need(Gather *w, int row, const CatDep *d) {
    CatGetPlan *p = w->plan;
    char name[CAT_NAME], why[400];
    CatDep part = *d;   // a page read for the plan (needs_after) knows only ids
    cat_dep_find_part(&part, cat_row(0), cat_count(), cat_setting(cat_part_setting(d->id)));
    const int j = cat_dep_row(&part);
    const CatRow *r = cat_row(j);
    if (j == row) return 1;
    if (part.entry[0]) return walk_part(w, row, j, &part);
    if (!r || (!here(r) && ((r->flags & CAT_F_MANUAL) || r->unmet[0] || cat_dep_matches(d, r->version) != 1))) {
        cat_missing_need(d, name, sizeof name, why, sizeof why);
        return stop(p, d->id, name, why);
    }
    if (cat_dep_matches(d, version_after(w, j)) != 1) {
        const int renews = here(r) && !w->renew[j] && (r->flags & CAT_F_UPDATE) && cat_dep_matches(d, r->update_version) == 1;
        if (!renews) {
            wrong_version(d, r->name, version_after(w, j), cat_row(row)->name, why, sizeof why);
            return stop(p, r->id, r->name, why);
        }
        const int old = needs_the_old(w, j);
        if (old >= 0) {
            snprintf(why, sizeof why, menu_text(UI_CAT_QUEUE_CANT_CLASH), r->update_version, cat_row(old)->name, r->version);
            return stop(p, r->id, r->name, why);
        }
        w->renew[j] = 1, w->again = 1;
    }
    return w->seen[j] || walk(w, j);
}

// Everything row needs into the plan.
static int gather_needs(Gather *w, int row) {
    if (w->depth == DEEP) return stop(w->plan, cat_row(row)->id, cat_row(row)->name, menu_text(UI_CAT_QUEUE_CANT_MANY));
    CatGetPlan *p = w->plan;
    const CatRow *r = cat_row(row);
    w->seen[row] = 1;
    if (here(r) && !w->renew[row] && (r->dep_applied ? r->own_health : CAT_HEALTH_OK) == CAT_HEALTH_BLOCKED)
        return stop(p, r->id, r->name, r->own_why);
    CatDep needs[CAT_NEEDS];
    const int n = needs_after(w, row, needs);
    int ok = 1;
    w->depth++;
    for (int d = 0; ok && d < n; d++) ok = walk_need(w, row, &needs[d]);
    w->depth--;
    return ok;
}

// Row and everything it needs into the plan, needs first.
static int walk(Gather *w, int row) {
    CatGetPlan *p = w->plan;
    const CatRow *r = cat_row(row);
    if (!gather_needs(w, row)) return 0;
    const int act = !here(r) ? CAT_GET_INSTALL : w->renew[row] ? CAT_GET_UPDATE : CAT_GET_ON;
    if (act == CAT_GET_ON && r->on) return 1;
    if (p->n == CAT_GET_MAX) return stop(p, r->id, r->name, menu_text(UI_CAT_QUEUE_CANT_MANY));
    CatGetItem *it = &p->item[p->n++];
    snprintf(it->id, sizeof it->id, "%s", r->id);
    snprintf(it->name, sizeof it->name, "%s", r->name);
    snprintf(it->version, sizeof it->version, "%s", version_after(w, row));
    it->size = act == CAT_GET_ON ? 0 : r->size;
    it->act = act;
    return 1;
}

static int lists(const Gather *w, int a, int b) {
    const CatRow *r = cat_row(a);
    for (int c = 0; c < r->conflict_count; c++)
        if (!strcmp(r->conflicts[c].id, cat_row(b)->id) && cat_dep_clashes(&r->conflicts[c], version_after(w, b))) return 1;
    return 0;
}
static int clash(const Gather *w, int a, int b) { return a != b && (lists(w, a, b) || lists(w, b, a)); }

static void put_off(CatGetPlan *p, int row) {
    const char *id = cat_row(row)->id;
    for (int i = 0; i < p->off_n; i++)
        if (!strcmp(p->off[i], id)) return;
    if (p->off_n < CAT_GET_MAX) snprintf(p->off[p->off_n++], CAT_ID, "%s", id);
}

// What turning everything in w->seen on does to the mods that are on. 0 when two of them can't be on together.
static int clashes(Gather *w) {
    CatGetPlan *p = w->plan;
    for (int i = 0; i < cat_count(); i++) {
        if (!w->seen[i]) continue;
        for (int k = 0; k < cat_count(); k++) {
            if (!clash(w, i, k)) continue;
            char why[400];
            if (w->seen[k]) {
                snprintf(why, sizeof why, menu_text(UI_CAT_QUEUE_CANT_TOGETHER), cat_row(k)->name);
                return stop(p, cat_row(i)->id, cat_row(i)->name, why);
            }
            if (!cat_row(k)->on) continue;
            static CatPlan with;   // what needs the one that goes off goes with it
            cat_plan_toggle(k, 0, &with);
            for (int o = 0; o < with.turn_off_count; o++)
                if (!w->seen[with.turn_off[o]]) put_off(p, with.turn_off[o]);
            put_off(p, k);
        }
    }
    return 1;
}

// How many parts go on with an entry in parts that is off (mod_catalog_source.c, set_on): the one that holds the others, else all
// that are still offered.
static int parts_going_on(int row) {
    int n = 0;
    for (int i = 0; i < cat_setting_count(); i++) {
        const CatSetting *s = cat_setting(i);
        if (s->row != row) continue;
        const int offered = !cat_withdrawn(cat_row(row)->id, s->key);
        if (s->whole) return offered;
        n += offered;
    }
    return n;
}

// Whether the mods of game files would be more than the game loads at once with the rows in on (part: 1 + the setting of the one
// part that is meant, 0 the whole row; NULL: whole rows) on and those in off off. The game counts the lines of its list, whatever
// they turn out to hold, and a mod turned on goes last: it would be the one left out.
int cat_files_over(const int *on, const int *part, int on_n, const int *off, int off_n, char *why, size_t cap) {
    const int most = CAT_MODS_MAX * 2;
    char (*ids)[65] = malloc((size_t)most * sizeof *ids);
    if (cap) why[0] = 0;
    if (!ids) return 0;
    const int n = romfs_mods_priority(ids, most);
    int more = 0, less = 0;
    for (int i = 0; i < on_n; i++) {
        const CatRow *r = cat_row(on[i]);
        const int one = part ? part[i] : 0;
        int listed = !r || !(r->flags & CAT_F_DATA);
        for (int k = 0; k < n && !listed; k++) listed = one ? cat_part_setting(ids[k]) == one - 1 : !strcmp(ids[k], r->id);
        if (!listed) more += !one && (r->flags & CAT_F_PARTS) ? parts_going_on(on[i]) : 1;
    }
    for (int k = 0; k < n; k++) {   // of an entry in parts, its parts
        const int s = cat_part_setting(ids[k]), row = s >= 0 ? cat_setting(s)->row : cat_find(ids[k]);
        for (int i = 0; i < off_n; i++)
            if (off[i] == row) { less++; break; }
    }
    free(ids);
    if (!more || n + more - less <= ROMFS_MODS_MAX) return 0;
    snprintf(why, cap, menu_text(UI_CAT_QUEUE_WHY_FILES), ROMFS_MODS_MAX);
    return 1;
}

static void files_in(CatGetPlan *p) {
    int on[CAT_GET_MAX], part[CAT_GET_MAX], off[CAT_GET_MAX];
    for (int i = 0; i < p->n; i++) {
        const int s = cat_part_setting(p->item[i].id);
        on[i] = s >= 0 ? cat_setting(s)->row : cat_find(p->item[i].id), part[i] = s + 1;
    }
    for (int i = 0; i < p->off_n; i++) off[i] = cat_find(p->off[i]);
    cat_files_over(on, part, p->n, off, p->off_n, p->on_why, sizeof p->on_why);
}

static int make_plan(int row, CatGetPlan *plan, int update) {
    static Gather w;
    const CatRow *r = cat_row(row);
    memset(&w, 0, sizeof w);
    w.plan = plan;
    if (update) {
        memset(plan, 0, sizeof *plan);
        const int old = needs_the_old(&w, row);
        if (old >= 0) {
            char why[400];
            snprintf(why, sizeof why, menu_text(UI_CAT_QUEUE_KEEPS_OLD), cat_row(old)->name, r->version);
            return stop(plan, r->id, r->name, why);
        }
        w.renew[row] = 1;
    }
    do {
        memset(plan, 0, sizeof *plan);
        memset(w.seen, 0, sizeof w.seen);
        w.again = w.depth = 0;
        if (!r) return 0;
        if (!here(r) && ((r->flags & CAT_F_MANUAL) || r->unmet[0])) {   // its own page says how to get it, or why not
            CatDep self = {0};
            char name[CAT_NAME], why[400];
            snprintf(self.id, sizeof self.id, "%s", r->id);
            cat_missing_need(&self, name, sizeof name, why, sizeof why);
            return stop(plan, r->id, name, why);
        }
        if (!walk(&w, row)) return 0;
    } while (w.again);
    if (!clashes(&w)) return 0;

    int lua = 0, known = 1;
    for (int i = 0; i < cat_count(); i++) {   // the scripts that would run
        const CatRow *o = cat_row(i);
        lua += (o->flags & CAT_F_LUA) && (o->on || w.seen[i]);
    }
    for (int i = 0; i < plan->off_n; i++) lua -= (cat_row(cat_find(plan->off[i]))->flags & CAT_F_LUA) != 0;
    if (lua > MOD_LIMIT) cat_why_text(MODLIB_WHY_LUA_LIMIT, CAT_JOB_NONE, "", plan->on_why, sizeof plan->on_why);
    else files_in(plan);
    for (int i = 0; i < plan->n; i++) {
        if (plan->item[i].act == CAT_GET_ON) continue;
        plan->fetch++;
        plan->bytes += plan->item[i].size;
        known &= plan->item[i].size != 0;
    }
    const char *dir = romfs_mods_dir();
    const int64_t room = plan->fetch && dir ? plat_disk_free(dir) : -1;
    if (room >= 0 && (uint64_t)room < plan->bytes) {
        char why[400];
        cat_why_text(MODLIB_WHY_SPACE, CAT_JOB_INSTALLING, "", why, sizeof why);
        return stop(plan, r->id, r->name, why);
    }
    if (!known) plan->bytes = 0;
    return 1;
}

int cat_get_plan(int row, CatGetPlan *plan) { return make_plan(row, plan, 0); }

int cat_get_update(int row, CatGetPlan *plan) {
    const CatRow *r = cat_row(row);
    memset(plan, 0, sizeof *plan);
    if (!r) return 0;
    return here(r) && (r->flags & CAT_F_UPDATE) ? make_plan(row, plan, 1) : 1;
}

void cat_get_only_fetched(CatGetPlan *p) {
    int n = 0;
    for (int i = 0; i < p->n; i++)
        if (p->item[i].act != CAT_GET_ON) p->item[n++] = p->item[i];
    p->n = n, p->off_n = 0, p->on_why[0] = 0;
}
