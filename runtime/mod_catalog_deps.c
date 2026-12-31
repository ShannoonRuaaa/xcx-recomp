// What mods need of each other (mod_catalog_deps.h): the state of every depends / conflicts entry, and the health that
// follows.
#include "mod_catalog_deps.h"
#include "ui_text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// After an snprintf into a fixed field: drop a UTF-8 character the cut left in half.
static void trim_utf8(char *s) {
    size_t len = strlen(s), i = len;
    while (i && (s[i - 1] & 0xC0) == 0x80) i--;
    if (!i) return;
    const unsigned char lead = (unsigned char)s[i - 1];
    const size_t want = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    if (len - (i - 1) < want) s[i - 1] = 0;
}

// The rows by id, so a set of CAT_MODS_MAX rows with all their entries is looked up in a moment.
typedef struct {
    const char *id;
    int row;
} IdRow;
static int by_id(const void *a, const void *b) {
    const IdRow *x = a, *y = b;
    const int c = strcmp(x->id, y->id);
    return c ? c : x->row - y->row;
}
static void sort_ids(const CatRow *rows, int n, IdRow *order) {
    for (int i = 0; i < n; i++) order[i] = (IdRow){rows[i].id, i};
    qsort(order, (size_t)n, sizeof *order, by_id);
}
// The row with this id, installed or listed as Available, -1 when there is none.
static int find_in(int n, const IdRow *order, const char *id) {
    int lo = 0, hi = n;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (strcmp(order[mid].id, id) < 0) lo = mid + 1;
        else hi = mid;
    }
    return lo < n && !strcmp(order[lo].id, id) ? order[lo].row : -1;
}

// A row listed as Available (in the mod library, not installed) counts as not installed here.
static int if_here(const CatRow *rows, int j) { return j >= 0 && !(rows[j].flags & CAT_F_AVAILABLE) ? j : -1; }

// The same for the row that answers a depends entry: for a part, its entry's while the part itself is here.
static int if_there(const CatRow *rows, int j, const CatDep *d) {
    return d->entry[0] && d->part_state == CAT_PART_GONE ? -1 : if_here(rows, j);
}
static const char *need_version(const CatRow *r, const CatDep *d) { return d->entry[0] ? d->part_version : cat_version_next(r); }
static int need_on(const CatRow *r, const CatDep *d) { return r->on && (!d->entry[0] || d->part_state == CAT_PART_ON); }

void cat_dep_find_part(CatDep *d, const CatRow *rows, int n, const CatSetting *s) {
    d->entry[0] = d->part[0] = d->part_version[0] = 0, d->part_state = CAT_PART_GONE;
    int row = s ? s->row : -1;
    for (int i = 0; i < n && !s; i++) {
        const size_t k = strlen(rows[i].id);
        if (!strcmp(rows[i].id, d->id)) return;
        if ((rows[i].flags & (CAT_F_PARTS | CAT_F_MANUAL)) && !strncmp(rows[i].id, d->id, k) && d->id[k] == '.' && d->id[k + 1]) row = i;
    }
    if (row < 0 || row >= n) return;
    snprintf(d->entry, sizeof d->entry, "%s", rows[row].id);
    if (s) {
        snprintf(d->part, sizeof d->part, "%s", s->key);
        snprintf(d->part_version, sizeof d->part_version, "%s", cat_part_version_next(s));
        d->part_state = !strcmp(s->stored, "b:1") || s->held_by[0] ? CAT_PART_ON : CAT_PART_OFF;
    } else snprintf(d->part, sizeof d->part, "%s", d->id + strlen(rows[row].id) + 1);
    char name[2 * CAT_NAME + CAT_ID + 4];
    snprintf(name, sizeof name, "%s: %s", rows[row].name, s ? s->label : d->part);
    snprintf(d->name, sizeof d->name, "%.*s", (int)sizeof d->name - 1, name);
    trim_utf8(d->name);
}

// What to call the mod an entry names, rows[j]: its name when it is installed or the library lists it (j >= 0), else the id.
static const char *name_of(const CatRow *rows, int j, const char *id) {
    return j >= 0 && rows[j].name[0] ? rows[j].name : id;
}

// CAT_DEP_MET / OFF / MISSING / WRONG_VERSION of one depends entry whose mod is rows[j] (j < 0: not installed).
static int need_state(const CatRow *rows, int j, const CatDep *d) {
    if (j < 0) return CAT_DEP_MISSING;
    if (cat_dep_matches(d, need_version(&rows[j], d)) < 1) return CAT_DEP_WRONG_VERSION;
    return need_on(&rows[j], d) ? CAT_DEP_MET : CAT_DEP_OFF;
}

static int lists_conflict(const CatRow *a, const CatRow *b) {
    for (int c = 0; c < a->conflict_count; c++)
        if (!strcmp(a->conflicts[c].id, b->id) && cat_dep_clashes(&a->conflicts[c], cat_version_next(b))) return 1;
    return 0;
}

static int in_conflict(const CatRow *a, const CatRow *b) {
    return a != b && (lists_conflict(a, b) || lists_conflict(b, a));
}

int cat_rows_clash(int a, int b) { return in_conflict(cat_row(a), cat_row(b)); }

// CAT_WHY holds the longest of these whole: a name, a range in words and a version.
static void say(char out[CAT_WHY], UiTextId id, const char *a, const char *b) {
    snprintf(out, CAT_WHY, menu_text(id), a, b);
}

// The reason an entry gives that is missing (version NULL) or at a wrong version, with the mod as "Weather Core 1.2 or
// later", or just its name when any version will do.
static void unmet_reason(char out[CAT_WHY], const CatDep *d, const char *name, const char *version) {
    char words[CAT_LINE], label[CAT_NAME + CAT_LINE];
    cat_range_words(d->range, words, sizeof words);
    snprintf(label, sizeof label, "%s%s%s", name, words[0] ? " " : "", words);
    if (!version) say(out, UI_CAT_NEED_MISSING, label, "");
    else if (cat_dep_matches(d, version) < 0) say(out, UI_CAT_NEED_BAD_RANGE, label, "");
    else if (!version[0]) say(out, UI_CAT_NEED_NO_VERSION, label, "");
    else say(out, UI_CAT_NEED_HAS, label, version);
}

// What one call works with. Two threads call at once (the rows' own and the menu's), so each call has its own, and off the
// stack: about 250 KB, most of it the reasons.
typedef struct {
    // stuck: can't run whatever is turned on (missing, wrong version, or blocked by itself).
    // broken: can't run as things stand (stuck, or on with something it needs off or broken).
    unsigned char stuck[CAT_MODS_MAX], broken[CAT_MODS_MAX];
    int dep_health[CAT_MODS_MAX];
    IdRow order[CAT_MODS_MAX];
    int need_row[CAT_MODS_MAX][CAT_NEEDS];   // the row of each depends entry's mod, -1: not installed
    int clash[CAT_MODS_MAX];                 // the first row that is on and conflicts with this one, n: none
    char dep_why[CAT_MODS_MAX][CAT_WHY];
} Tables;

int cat_deps_apply(CatRow *rows, int n) {
    Tables *t = malloc(sizeof *t);
    if (!t) return -1;
    unsigned char *const stuck = t->stuck, *const broken = t->broken;
    int *const dep_health = t->dep_health, *const clash = t->clash, (*const need_row)[CAT_NEEDS] = t->need_row;
    IdRow *const order = t->order;
    char (*const dep_why)[CAT_WHY] = t->dep_why;
    if (n > CAT_MODS_MAX) n = CAT_MODS_MAX;
    sort_ids(rows, n, order);
    for (int i = 0; i < n; i++) clash[i] = n;

    for (int i = 0; i < n; i++) {
        CatRow *r = &rows[i];
        if (!r->dep_applied) {
            r->own_health = r->health;
            memcpy(r->own_why, r->health_why, sizeof r->own_why);
            r->dep_applied = 1;
        }
        dep_health[i] = CAT_HEALTH_OK;
        dep_why[i][0] = 0;
        stuck[i] = r->own_health == CAT_HEALTH_BLOCKED;

        const CatDep *off = 0;
        for (int d = 0; d < r->need_count; d++) {
            CatDep *dep = &r->needs[d];
            const int listed = find_in(n, order, cat_dep_row_id(dep)), j = need_row[i][d] = if_there(rows, listed, dep);
            if (!dep->entry[0]) snprintf(dep->name, sizeof dep->name, "%s", name_of(rows, listed, dep->id));
            dep->state = need_state(rows, j, dep);
            if ((dep->state == CAT_DEP_MISSING || dep->state == CAT_DEP_WRONG_VERSION) &&
                dep_health[i] != CAT_HEALTH_BLOCKED) {
                dep_health[i] = CAT_HEALTH_BLOCKED;
                stuck[i] = 1;
                unmet_reason(dep_why[i], dep, dep->name, j < 0 ? NULL : need_version(&rows[j], dep));
            }
            if (dep->state == CAT_DEP_OFF && r->on && !off) off = dep;
        }
        if (off && dep_health[i] != CAT_HEALTH_BLOCKED) {
            dep_health[i] = CAT_HEALTH_BLOCKED;
            say(dep_why[i], UI_CAT_NEED_OFF, off->name, "");
        }
        broken[i] = stuck[i] || dep_health[i] == CAT_HEALTH_BLOCKED;

        for (int c = 0; c < r->conflict_count; c++) {
            CatDep *con = &r->conflicts[c];
            const int listed = find_in(n, order, con->id), j = if_here(rows, listed);
            snprintf(con->name, sizeof con->name, "%s", name_of(rows, listed, con->id));
            if (j < 0) con->state = CAT_DEP_MISSING;
            else if (!cat_dep_clashes(con, cat_version_next(&rows[j]))) con->state = CAT_DEP_MET;
            else con->state = rows[j].on ? CAT_DEP_CONFLICT_ON : CAT_DEP_OFF;
            if (con->state == CAT_DEP_CONFLICT_ON && r->on && j != i) {   // said on both, whichever lists it
                if (j < clash[i]) clash[i] = j;
                if (i < clash[j]) clash[j] = i;
            }
        }
    }

    // What a needed mod can't do, the mods that need it can't either: spread until nothing changes (a cycle ends
    // because the flags only ever go from 0 to 1).
    for (int changed = 1; changed;) {
        changed = 0;
        for (int i = 0; i < n; i++) {
            const CatRow *r = &rows[i];
            for (int d = 0; d < r->need_count; d++) {
                const int j = need_row[i][d];
                if (j < 0) continue;
                const int now_stuck = stuck[j] && !stuck[i];
                const int now_broken = (stuck[j] || (r->on && broken[j])) && !broken[i];
                if (!now_stuck && !now_broken) continue;
                stuck[i] |= stuck[j];
                broken[i] = 1;
                if (dep_health[i] != CAT_HEALTH_BLOCKED) {
                    dep_health[i] = CAT_HEALTH_BLOCKED;
                    say(dep_why[i], UI_CAT_NEED_CANT_RUN, rows[j].name, "");
                }
                changed = 1;
            }
        }
    }

    for (int i = 0; i < n; i++) {
        CatRow *r = &rows[i];
        if (dep_health[i] == CAT_HEALTH_OK && clash[i] < n) {
            dep_health[i] = CAT_HEALTH_NOTE;
            say(dep_why[i], UI_CAT_CONFLICT, rows[clash[i]].name, "");
        }
        const int use_deps = dep_health[i] != CAT_HEALTH_OK && dep_health[i] >= r->own_health;
        r->health = use_deps ? dep_health[i] : r->own_health;
        memcpy(r->health_why, use_deps ? dep_why[i] : r->own_why, sizeof r->health_why);
    }
    free(t);
    return 0;
}

// ---- the plan

typedef struct {
    CatPlan *plan;
    unsigned char seen[CAT_MODS_MAX];     // rows already walked, so a cycle or a shared need is listed once
    unsigned char listed[CAT_MODS_MAX];   // rows already in turn_off
} Walk;

// The setting of row's part with this key, or -1.
static int part_setting_of(int row, const char *key) {
    for (int i = 0; i < cat_setting_count(); i++)
        if (cat_setting(i)->row == row && !strcmp(cat_setting(i)->key, key)) return i;
    return -1;
}
// Once each; an entry that is off comes on with one of its parts.
static void list_on(CatPlan *p, int row, int part) {
    for (int i = 0; i < p->turn_on_count; i++)
        if (p->turn_on[i] == row && (!part || p->turn_on_part[i] == part)) return;
    if (p->turn_on_count == CAT_MODS_MAX) return;
    p->turn_on_part[p->turn_on_count] = part;
    p->turn_on[p->turn_on_count++] = row;
}

// Turning on: everything row needs, deepest first, so turning them on in order never leaves one without its needs.
static void walk_needs(Walk *w, int row) {
    const CatRow *r = cat_row(row);
    w->seen[row] = 1;
    for (int d = 0; d < r->need_count; d++) {
        const CatDep *dep = &r->needs[d];
        int j = dep->entry[0] && dep->part_state == CAT_PART_GONE ? -1 : cat_dep_row(dep);
        if (j >= 0 && (cat_row(j)->flags & CAT_F_AVAILABLE)) j = -1;   // in the library, not installed
        if (j < 0 || cat_dep_matches(dep, need_version(cat_row(j), dep)) < 1) {
            if (w->plan->blocked[0]) continue;
            unmet_reason(w->plan->blocked, dep, j < 0 || dep->entry[0] ? (dep->name[0] ? dep->name : dep->id) : cat_row(j)->name,
                         j < 0 ? NULL : need_version(cat_row(j), dep));
            continue;
        }
        if (!w->seen[j]) walk_needs(w, j);
        else if (!dep->entry[0]) continue;
        if (!need_on(cat_row(j), dep)) list_on(w->plan, j, dep->entry[0] ? 1 + part_setting_of(j, dep->part) : 0);
    }
}

// Turning off: the mods on that need row, those that need them first.
static void walk_dependents(Walk *w, int row) {
    const char *id = cat_row(row)->id;
    w->seen[row] = 1;
    for (int i = 0; i < cat_count(); i++) {
        const CatRow *o = cat_row(i);
        if (w->seen[i] || !o->on) continue;
        for (int d = 0; d < o->need_count; d++)
            if (!strcmp(cat_dep_row_id(&o->needs[d]), id)) {
                walk_dependents(w, i);
                if (!w->listed[i]) {
                    w->listed[i] = 1;
                    w->plan->turn_off[w->plan->turn_off_count++] = i;
                }
                break;
            }
    }
}

int cat_plan_on(const int *rows, int n, CatPlan *plan) {
    memset(plan, 0, sizeof *plan);
    Walk w = {.plan = plan};
    unsigned char asked[CAT_MODS_MAX] = {0};
    for (int i = 0; i < n; i++) {
        if (!cat_row(rows[i])) continue;
        asked[rows[i]] = 1;
        if (!w.seen[rows[i]]) walk_needs(&w, rows[i]);
    }
    int kept = 0;   // one asked for that another needs isn't listed
    for (int i = 0; i < plan->turn_on_count; i++)
        if (plan->turn_on_part[i] || !asked[plan->turn_on[i]]) {
            plan->turn_on_part[kept] = plan->turn_on_part[i];
            plan->turn_on[kept++] = plan->turn_on[i];
        }
    plan->turn_on_count = kept;

    // Everything in w.seen will be on afterwards. A blocked one, or two that conflict, stop the change.
    unsigned char closure[CAT_MODS_MAX];
    memcpy(closure, w.seen, sizeof closure);
    for (int i = 0; i < cat_count() && !plan->blocked[0]; i++) {
        if (!closure[i]) continue;
        const CatRow *r = cat_row(i);
        const int own = r->dep_applied ? r->own_health : r->health;
        if (own == CAT_HEALTH_BLOCKED) {
            const char *why = r->dep_applied ? r->own_why : r->health_why;
            if (asked[i] && n == 1) snprintf(plan->blocked, sizeof plan->blocked, "%s", why[0] ? why : r->name);
            else say(plan->blocked, UI_CAT_NEED_CANT_RUN, r->name, "");
            break;
        }
        for (int j = i + 1; j < cat_count(); j++)
            if (closure[j] && in_conflict(r, cat_row(j))) {
                say(plan->blocked, UI_CAT_CONFLICT_BOTH, r->name, cat_row(j)->name);
                break;
            }
    }
    if (plan->blocked[0]) {
        plan->turn_on_count = 0;
        return 1;
    }

    // Mods on that conflict with any of them turn off, and so does whatever needs those.
    for (int k = 0; k < cat_count(); k++) {
        const CatRow *o = cat_row(k);
        if (!o->on || closure[k] || w.listed[k]) continue;
        for (int i = 0; i < cat_count(); i++)
            if (closure[i] && in_conflict(cat_row(i), o)) {
                memcpy(w.seen, closure, sizeof w.seen);   // never list what is being turned on
                walk_dependents(&w, k);
                if (!w.listed[k]) {
                    w.listed[k] = 1;
                    plan->turn_off[plan->turn_off_count++] = k;
                }
                break;
            }
    }
    return plan->turn_on_count || plan->turn_off_count;
}

int cat_plan_toggle(int row, int on, CatPlan *plan) {
    if (on) return cat_plan_on(&row, 1, plan);
    memset(plan, 0, sizeof *plan);
    if (!cat_row(row)) return 0;
    Walk w = {.plan = plan};
    walk_dependents(&w, row);
    return plan->turn_off_count > 0;
}

int cat_plan_switch(const CatPlan *plan, int i, int on) {
    return plan->turn_on_part[i] ? cat_set_on_part(plan->turn_on_part[i] - 1, on) : cat_set_on(plan->turn_on[i], on);
}

void cat_plan_name(int row, int part, char *out, size_t cap) {
    const CatRow *r = cat_row(row);
    const CatSetting *s = part ? cat_setting(part - 1) : 0;
    if (!cap) return;
    snprintf(out, cap, "%s%s%s", r ? r->name : "", s ? ": " : "", s ? s->label : "");
    trim_utf8(out);
}

int cat_dep_row(const CatDep *d) { return cat_find(cat_dep_row_id(d)); }

// ---- who needs a mod
static int needed_before(int a, int b) {   // the ones that are on first, then by name, whatever the case
    const CatRow *x = cat_row(a), *y = cat_row(b);
    if (!x->on != !y->on) return x->on;
    for (const char *p = x->name, *q = y->name;; p++, q++) {
        const int c = *p >= 'A' && *p <= 'Z' ? *p + 32 : (unsigned char)*p, d = *q >= 'A' && *q <= 'Z' ? *q + 32 : (unsigned char)*q;
        if (c != d) return c < d;
        if (!c) return strcmp(x->id, y->id) < 0;
    }
}
// Whether d is met by this part of row: it is the part, or one that this part holds.
static int by_part(int row, const char *part, const CatDep *d) {
    if (!strcmp(d->part, part)) return 1;
    for (int i = 0; i < cat_setting_count(); i++) {
        const CatSetting *s = cat_setting(i);
        if (s->row == row && !strcmp(s->key, d->part)) return !strcmp(s->held_by, part);
    }
    return 0;
}
int cat_needed_by(int row, int *out, int cap) { return cat_part_needed_by(row, 0, out, cap); }
int cat_part_needed_by(int row, const char *part, int *out, int cap) {
    if (!cat_row(row)) return 0;
    unsigned char seen[CAT_MODS_MAX] = {0};
    int found[CAT_MODS_MAX], n = 0;
    seen[row] = 1;
    for (int k = -1; k < n; k++) {   // the mod itself, then each one found, once: a cycle ends
        const char *id = cat_row(k < 0 ? row : found[k])->id;
        for (int i = 0; i < cat_count(); i++) {
            const CatRow *r = cat_row(i);
            if (seen[i] || (r->flags & CAT_F_AVAILABLE)) continue;
            for (int d = 0; d < r->need_count && !seen[i]; d++)
                if (!strcmp(cat_dep_row_id(&r->needs[d]), id) && (k >= 0 || !part || by_part(row, part, &r->needs[d]))) seen[i] = 1, found[n++] = i;
        }
    }
    for (int i = 1; i < n; i++) {
        const int f = found[i];
        int at = i;
        for (; at && needed_before(f, found[at - 1]); at--) found[at] = found[at - 1];
        found[at] = f;
    }
    for (int i = 0; i < n && i < cap; i++) out[i] = found[i];
    return n;
}
