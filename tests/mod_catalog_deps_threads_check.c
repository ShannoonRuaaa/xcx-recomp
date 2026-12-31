// cat_deps_apply (runtime/mod_catalog_deps.h) on several threads at once, each with a list of mods of its own, for
// tests/mod_catalog_deps_test.py. In the game the list is built on one thread while the menu's switches mods in its copy.
#include "mod_catalog_deps.h"
#include "ui_text.h"

#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

// no list here: what a switch brings along is tests/mod_catalog_deps_check.c's
int cat_count(void) { return 0; }
const CatRow *cat_row(int i) { return (void)i, NULL; }
int cat_find(const char *id) { return (void)id, -1; }
int cat_setting_count(void) { return 0; }
const CatSetting *cat_setting(int i) { return (void)i, NULL; }
int cat_set_on(int row, int on) { return (void)row, (void)on, -1; }
int cat_set_on_part(int part, int on) { return (void)part, (void)on, -1; }

const char *menu_text(UiTextId id) {
    switch (id) {
    case UI_CAT_NEED_MISSING: return "missing %s";
    case UI_CAT_NEED_OFF: return "off %s";
    case UI_CAT_NEED_CANT_RUN: return "stuck on %s";
    case UI_CAT_CONFLICT: return "clash %s";
    default: return "?";
    }
}

enum { LISTS = 4, GROUPS = 12, GROUP = 7, ROWS = GROUPS * GROUP, CALLS = 3000 };
typedef struct {
    CatRow rows[CAT_MODS_MAX];   // as many as the game's lists have room for
    struct {
        int health, state;
        char why[CAT_WHY];
    } want[ROWS];
    int wrong;
} List;
static List lists[LISTS];

static CatRow *mod(List *l, int at, int list, int group, char what) {
    CatRow *r = &l->rows[at];
    snprintf(r->id, sizeof r->id, "%c-%d-%d", what, group, list);
    snprintf(r->name, sizeof r->name, "%s", r->id);
    snprintf(r->version, sizeof r->version, "1.0.0");
    r->on = 1;
    return r;
}
static void name_dep(CatDep *d, int list, int group, char what) { snprintf(d->id, sizeof d->id, "%c-%d-%d", what, group, list); }

// Every group: a needs b, b needs c, c needs one that is not there; d and e clash; f needs g, which is off. Each list has them in an
// order of its own, so a row number of one list is another mod in the next.
static void make(List *l, int list) {
    static const int step[LISTS] = {5, 11, 13, 17};   // none shares a factor with ROWS: every mod once
    for (int i = 0; i < ROWS; i++) {
        const int k = i * step[list] % ROWS, group = k / GROUP;
        const char what = (char)('a' + k % GROUP);
        CatRow *r = mod(l, i, list, group, what);
        if (what <= 'c' || what == 'f') name_dep(&r->needs[r->need_count++], list, group, what == 'c' ? 'x' : (char)(what + 1));
        if (what == 'd') name_dep(&r->conflicts[r->conflict_count++], list, group, 'e');
        if (what == 'g') r->on = 0;
    }
}

static int state(const CatRow *r) { return r->need_count ? r->needs[0].state : r->conflict_count ? r->conflicts[0].state : -1; }

static atomic_int go;
static void *caller(void *arg) {
    List *l = arg;
    while (!atomic_load(&go)) sched_yield();
    for (int c = 0; c < CALLS; c++) {
        for (int i = 0; i < ROWS; i++) {   // nothing left of the call before
            CatRow *r = &l->rows[i];
            r->health = -1, r->health_why[0] = 0;
            if (r->need_count) r->needs[0].state = -1;
            if (r->conflict_count) r->conflicts[0].state = -1;
        }
        int ok = cat_deps_apply(l->rows, ROWS) == 0;
        for (int i = 0; i < ROWS; i++)
            ok &= l->rows[i].health == l->want[i].health && state(&l->rows[i]) == l->want[i].state && !strcmp(l->rows[i].health_why, l->want[i].why);
        l->wrong += !ok;
    }
    return NULL;
}

int main(void) {
    pthread_t t[LISTS];
    for (int i = 0; i < LISTS; i++) {   // what each says with no other thread about
        make(&lists[i], i);
        cat_deps_apply(lists[i].rows, ROWS);
        int blocked = 0, notes = 0;
        for (int k = 0; k < ROWS; k++) {
            const CatRow *r = &lists[i].rows[k];
            blocked += r->health == CAT_HEALTH_BLOCKED, notes += r->health == CAT_HEALTH_NOTE;
            lists[i].want[k].health = r->health, lists[i].want[k].state = state(r);
            snprintf(lists[i].want[k].why, CAT_WHY, "%s", r->health_why);
        }
        if (blocked != 4 * GROUPS || notes != 2 * GROUPS) return printf("list %d: %d blocked, %d notes\n", i, blocked, notes), 2;
    }
    for (int i = 0; i < LISTS; i++)
        if (pthread_create(&t[i], NULL, caller, &lists[i])) return 3;
    atomic_store(&go, 1);
    for (int i = 0; i < LISTS; i++) pthread_join(t[i], NULL);
    for (int i = 0; i < LISTS; i++) printf("list %d: %d wrong\n", i, lists[i].wrong);
    return 0;
}
