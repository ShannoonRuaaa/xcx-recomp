// Collections of the mod catalog (mod_catalog_collections.h): a list of mods, from <mod>/collections/<id>.json, and the
// catalog's own two, made from the rows: "TechnoOerba's Core Experience" (our mods marked core, builtin_mods.c) and "Classic
// Xenoblade X" (every Classic mod). Turning one on only adds; turning it off again is mod_catalog_collection_off.c.
#include "mod_catalog_collections.h"
#include "mod_catalog_collection_off.h"
#include "mod_catalog_deps.h"
#include "mod_catalog_card.h"   // cat_card_path_ok
#include "platform/platform.h"
#include "text_clean.h"
#include "ui_text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static CatCollection *g_shelves;    // CATC_MAX entries, allocated at the first use
static int g_shelf_count;

static unsigned hue_of(const char *id) {
    uint32_t h = 2166136261u;
    for (; *id; id++) h = (h ^ (unsigned char)*id) * 16777619u;
    return h % 360;
}
// A picture's path as a card gives one (mod_catalog_paths.c; there is
// no WebP decoder, so a .webp cover is dropped with a log line and the drawn pattern shows).
static int picture_ok(const char *p) {
    const char *dot = strrchr(p, '.');
    if (dot && !strcmp(dot, ".webp")) {
        rt_log("[catalog] collection cover %s: only .png or .jpg are read (WebP has no decoder); the drawn pattern shows\n", p);
        return 0;
    }
    return cat_card_path_ok(p);
}

static int lists(const CatCollection *c, const char *id) {
    for (int i = 0; i < c->mod_count; i++)
        if (!strcmp(c->mods[i].id, id)) return 1;
    return 0;
}

// An id is compared, logged and shown as it is: one with characters that a text can't have is refused.
static int clean_id(const char *id) {
    char t[CAT_ID];
    cat_text_copy(t, sizeof t, id);
    text_clean(t, 0);
    return !strcmp(t, id);
}

int cat_collection_parse(const char *json, size_t len, const char *lang, CatCollection *out, char *err, size_t cap) {
    memset(out, 0, sizeof *out);
    CatJson *root = cat_json_parse(json, len, err, cap);
    if (!root) return 0;
    const char *why = NULL;
    const CatJson *format = cat_json_get(root, "format"), *mods = cat_json_get(root, "mods");
    cat_json_string(root, "id", out->id, sizeof out->id);
    cat_json_string(root, "name", out->name, sizeof out->name);
    cat_json_string(root, "author", out->author, sizeof out->author);
    cat_json_string(root, "pitch", out->pitch, sizeof out->pitch);
    text_clean(out->name, 0), text_clean(out->author, 0), text_clean(out->pitch, 0);   // one line each, as a card's texts
    if (!format || format->type != CATJ_NUMBER || format->num != CATC_FORMAT) why = "not \"format\": 1";
    else if (!out->id[0]) why = "no \"id\"";
    else if (!clean_id(out->id)) why = "an \"id\" that is no id";
    else if (!out->name[0]) why = "no \"name\"";
    else if (!mods || mods->type != CATJ_ARRAY || !mods->child) why = "no \"mods\" list";
    for (const CatJson *e = why ? NULL : mods->child; e && !why; e = e->next) {
        CatCollectionMod m = {{0}, {0}};
        if (e->type == CATJ_STRING) cat_text_copy(m.id, sizeof m.id, e->str);
        else {
            cat_json_string(e, "id", m.id, sizeof m.id);
            // as in a card's "depends": a version that is there but can't be used never means any version
            const CatJson *v = cat_json_get(e, "version");
            char clean[CAT_VERSION];
            cat_json_string(e, "version", m.range, sizeof m.range);
            memcpy(clean, m.range, sizeof clean);
            text_clean(clean, 0);
            if (v && (v->type != CATJ_STRING || strcmp(v->str, clean))) snprintf(m.range, sizeof m.range, "?");
        }
        if (!m.id[0]) why = "a mod with no \"id\"";
        else if (!clean_id(m.id)) why = "a mod with an \"id\" that is no id";
        else if (lists(out, m.id)) continue;   // named twice: the first entry counts
        else if (out->mod_count >= CATC_MODS) why = "too many mods";
        else out->mods[out->mod_count++] = m;
    }
    if (!why) {
        char t[CAT_LINE];
        const CatJson *tr = cat_json_get(cat_json_get(root, "text"), lang);
        if (cat_json_string(tr, "name", t, sizeof t) && (text_clean(t, 0), t[0])) cat_text_copy(out->name, sizeof out->name, t);
        if (cat_json_string(tr, "pitch", t, sizeof t)) text_clean(t, 0), cat_text_copy(out->pitch, sizeof out->pitch, t);
        char cover[CAT_PATH];
        if (cat_json_string(root, "cover", cover, sizeof cover) && picture_ok(cover))
            cat_text_copy(out->cover, sizeof out->cover, cover);
        const CatJson *hue = cat_json_get(root, "hue");
        out->hue = hue && hue->type == CATJ_NUMBER && hue->num >= 0 && hue->num < 360 ? (int)hue->num : (int)hue_of(out->id);
    }
    cat_json_free(root);
    if (why) {
        if (err && cap) snprintf(err, cap, "%s", why);
        memset(out, 0, sizeof *out);
        return 0;
    }
    return 1;
}

void cat_collections_reset(void) { g_shelf_count = 0; }

typedef struct { char name[CATC_PER_MOD][128]; int count, more; } Files;
static int collect(const char *name, void *ctx) {
    Files *f = ctx;
    if (strlen(name) >= sizeof f->name[0]) return 1;
    // Keep the first CATC_PER_MOD by name, whatever order the folder lists them in.
    int at = f->count;
    while (at && strcmp(name, f->name[at - 1]) < 0) at--;
    if (f->count == CATC_PER_MOD) f->more = 1;
    if (at == CATC_PER_MOD) return 1;
    for (int i = (f->count < CATC_PER_MOD ? f->count : CATC_PER_MOD - 1); i > at; i--)
        memcpy(f->name[i], f->name[i - 1], sizeof f->name[0]);
    cat_text_copy(f->name[at], sizeof f->name[0], name);
    if (f->count < CATC_PER_MOD) f->count++;
    return 1;
}
// Why the file just read, the one after the last listed, is not to be listed; NULL when it is.
static const char *not_listed(const char *mod_id) {
    const char *id = g_shelves[g_shelf_count].id;
    if (!strcmp(id, CATC_CORE_ID) || !strcmp(id, CATC_CLASSIC_ID)) return "its id belongs to one of the catalog's own collections";
    for (int i = 0; i < g_shelf_count; i++)
        if (!strcmp(g_shelves[i].id, id) && !strcmp(g_shelves[i].from_mod, mod_id)) return "another file of the mod has its id";
    return NULL;
}
void cat_collections_add_folder(const char *mod_id, const char *folder) {
    if (!g_shelves && !(g_shelves = calloc(CATC_MAX, sizeof *g_shelves))) return;
    char dir[1100], path[1300], err[128];
    if (snprintf(dir, sizeof dir, "%s/collections", folder) >= (int)sizeof dir || !plat_dir_exists(dir)) return;
    Files files = {0};
    plat_file_list(dir, ".json", collect, &files);
    if (files.more) rt_log("[catalog] %s: only %d collection files are read\n", mod_id, CATC_PER_MOD);
    for (int i = 0; i < files.count; i++) {
        if (g_shelf_count >= CATC_MAX - CATC_OWN) {
            rt_log("[catalog] more than %d collections: the rest are not listed\n", CATC_MAX - CATC_OWN);
            return;
        }
        uint64_t size = 0;
        snprintf(path, sizeof path, "%s/%s", dir, files.name[i]);
        uint8_t *data = plat_file_read(path, &size);
        CatCollection *c = &g_shelves[g_shelf_count];
        const int read = data && cat_collection_parse((const char *)data, (size_t)size, menu_lang(), c, err, sizeof err);
        const char *why = read ? not_listed(mod_id) : data ? err : "the file is empty or unreadable";
        if (!why) {
            if (c->cover[0]) {   // looked for once, here: the tab draws the pattern for a cover that isn't there
                snprintf(path, sizeof path, "%s/%s", folder, c->cover);
                if (plat_file_size(path) <= 0) c->cover[0] = 0;
            }
            cat_text_copy(c->from_mod, sizeof c->from_mod, mod_id);
            cat_text_copy(c->folder, sizeof c->folder, folder);
            g_shelf_count++;
        } else {
            rt_log("[catalog] %s: collection %s not read: %s\n", mod_id, files.name[i], why);
        }
        free(data);
    }
}

static int by_owner(const void *a, const void *b) {
    const CatCollection *x = a, *y = b;
    const int c = strcmp(x->from_mod, y->from_mod);
    return c ? c : strcmp(x->id, y->id);
}
static int shelf_by_name(const void *a, const void *b) {
    const CatCollection *x = a, *y = b;
    if (x->computed != y->computed) return x->computed - y->computed;
    const int c = strcmp(x->name, y->name);
    return c ? c : strcmp(x->id, y->id);
}
// Members of the catalog's own collections. Core: one of ours that we call core (CAT_F_CORE), never somebody's mod folder of the
// same id. Classic: by category, whatever its id, or by the "classic." id.
static int is_core(const CatRow *r) { return (r->flags & CAT_F_CORE) != 0; }
static int is_classic(const CatRow *r) { return r->category == CAT_CATEGORY_CLASSIC || !strncmp(r->id, "classic.", 8); }

// One of the catalog's own collections, made from the rows; not listed when it would be empty. hue: the drawn cover's (Core: teal; Classic: the Wii U's warm gold).
static void add_computed(const char *id, UiTextId name, UiTextId pitch, int hue, int order, int (*member)(const CatRow *)) {
    if (g_shelf_count >= CATC_MAX) return;
    CatCollection *c = &g_shelves[g_shelf_count];
    memset(c, 0, sizeof *c);
    for (int j = 0; j < cat_count() && c->mod_count < CATC_MODS; j++)
        if (member(cat_row(j))) cat_text_copy(c->mods[c->mod_count++].id, sizeof c->mods[0].id, cat_row(j)->id);
    if (!c->mod_count) return;
    c->computed = order;
    cat_text_copy(c->id, sizeof c->id, id);
    cat_text_copy(c->name, sizeof c->name, menu_text(name));
    cat_text_copy(c->pitch, sizeof c->pitch, menu_text(pitch));
    c->hue = hue;
    g_shelf_count++;
}

void cat_collections_finish(void) {
    if (!g_shelves && !(g_shelves = calloc(CATC_MAX, sizeof *g_shelves))) return;
    int files = 0;   // run again when only the rows changed: the catalog's own are made anew
    for (int i = 0; i < g_shelf_count; i++) {
        if (g_shelves[i].computed) continue;
        if (files != i) g_shelves[files] = g_shelves[i];
        files++;
    }
    g_shelf_count = files;
    // Two collections with one id: the first by mod id wins.
    qsort(g_shelves, (size_t)g_shelf_count, sizeof *g_shelves, by_owner);
    int kept = 0;
    for (int i = 0; i < g_shelf_count; i++) {
        int first = -1;
        for (int k = 0; k < kept && first < 0; k++)
            if (!strcmp(g_shelves[k].id, g_shelves[i].id)) first = k;
        if (first < 0) {
            if (kept != i) g_shelves[kept] = g_shelves[i];
            kept++;
        } else {
            rt_log("[catalog] collection %s of %s is not listed: %s has one with that id\n", g_shelves[i].id,
                   g_shelves[i].from_mod, g_shelves[first].from_mod);
        }
    }
    g_shelf_count = kept;
    // The catalog's own collections, computed from the rows so a new member joins by itself: Core Experience first,
    // Classic last (computed holds the order).
    add_computed(CATC_CORE_ID, UI_CAT_SHELF_CORE_NAME, UI_CAT_SHELF_CORE_PITCH, 186, 1, is_core);
    add_computed(CATC_CLASSIC_ID, UI_CAT_SHELF_CLASSIC_NAME, UI_CAT_SHELF_CLASSIC_PITCH, 38, 2, is_classic);
    qsort(g_shelves, (size_t)g_shelf_count, sizeof *g_shelves, shelf_by_name);
}

typedef struct { const char *dir; } Scan;
static int scan_one(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    const Scan *s = ctx;
    if (kind != PLAT_FS_DIR || name[0] == '.') return 1;   // the installers' own folders (.install-*, .old-*), as mod_library.c
    char folder[1024], path[1100], id[CAT_ID];
    if (snprintf(folder, sizeof folder, "%s/%s", s->dir, name) >= (int)sizeof folder) return 1;
    snprintf(path, sizeof path, "%s/collections", folder);
    if (!plat_dir_exists(path)) return 1;   // most mods have none: their mod.json isn't read
    cat_text_copy(id, sizeof id, name);
    snprintf(path, sizeof path, "%s/mod.json", folder);
    uint64_t n = 0;
    uint8_t *data = plat_file_read(path, &n);
    if (data) {
        CatJson *j = cat_json_parse((const char *)data, (size_t)n, NULL, 0);
        char own[CAT_ID];
        if (cat_json_string(j, "id", own, sizeof own)) cat_text_copy(id, sizeof id, own);
        cat_json_free(j);
        free(data);
    }
    cat_collections_add_folder(id, folder);
    return 1;
}
void cat_collections_scan(const char *mods_dir) {
    cat_collections_reset();
    Scan s = {mods_dir};
    if (mods_dir && mods_dir[0]) plat_fs_list(mods_dir, scan_one, &s);
    cat_collections_finish();
}

int cat_collection_count(void) { return g_shelf_count; }
const CatCollection *cat_collection(int i) { return i >= 0 && i < g_shelf_count ? &g_shelves[i] : NULL; }

// ---- turning one on
static int planned(const CatCollectionPlan *p, int row, int part) {
    for (int i = 0; i < p->turn_on_count; i++)
        if (p->turn_on[i] == row && (!part || p->turn_on_part[i] == part)) return 1;
    return 0;
}
// A conflict between row and a row already in the plan (cat_plan_toggle only knows the mods that are on now).
static int clashes(const CatCollectionPlan *p, int row) {
    for (int i = 0; i < p->turn_on_count; i++)
        if (cat_rows_clash(row, p->turn_on[i])) return p->turn_on[i];
    return -1;
}
// Add row and what it needs to the plan, needs first. 0 with why when it can't turn on without turning something off.
static int add(CatCollectionPlan *p, int row, char *why, size_t cap) {
    if (cat_row(row)->on || planned(p, row, 0)) return 1;
    CatPlan t;
    cat_plan_toggle(row, 1, &t);
    if (t.blocked[0]) { cat_text_copy(why, cap, t.blocked); return 0; }
    if (t.turn_off_count) {
        snprintf(why, cap, menu_text(UI_CAT_PLAN_CONFLICTS), cat_row(t.turn_off[0])->name);
        return 0;
    }
    for (int i = 0; i <= t.turn_on_count; i++) {   // what it needs (needs first), then the mod itself
        const int r = i < t.turn_on_count ? t.turn_on[i] : row, part = i < t.turn_on_count ? t.turn_on_part[i] : 0;
        if (planned(p, r, part) || p->turn_on_count >= CATC_PLAN) continue;
        const int other = clashes(p, r);
        if (other >= 0) {
            snprintf(why, cap, menu_text(UI_CAT_PLAN_CONFLICTS), cat_row(other)->name);
            return 0;
        }
        p->turn_on_part[p->turn_on_count] = part;
        p->turn_on[p->turn_on_count++] = r;
    }
    return 1;
}
int cat_collection_row(const CatCollection *c, int i) {
    const int row = cat_find_installed(c->mods[i].id);
    return row >= 0 && cat_version_matches(cat_row(row)->version, c->mods[i].range) == 1 ? row : -1;
}
int cat_collection_other_version(const CatCollection *c, int i) {
    return cat_find_installed(c->mods[i].id) >= 0 && cat_collection_row(c, i) < 0;
}
void cat_collection_mod_text(const CatCollection *c, int i, char *out, size_t cap) {
    const CatRow *r = cat_row(cat_find(c->mods[i].id));   // the library's name when it is only there
    const char *name = r ? r->name : c->mods[i].id;
    if (cat_collection_row(c, i) >= 0) snprintf(out, cap, "%s", name);
    else if (cat_collection_other_version(c, i)) {
        char has[CAT_VERSION + 64];
        snprintf(has, sizeof has, menu_text(UI_CAT_PLAN_HAS_VERSION), r->version);
        snprintf(out, cap, "%s: %s", name, has);
    } else snprintf(out, cap, menu_text(UI_CAT_SETUP_NOT_INSTALLED_ID), name);
}
void cat_collection_plan(const CatCollection *c, CatCollectionPlan *plan) {
    memset(plan, 0, sizeof *plan);
    for (int i = 0; i < c->mod_count; i++) {
        const int row = cat_collection_row(c, i);
        if (row < 0) {
            plan->missing[plan->missing_count++] = i;
            continue;
        }
        const int before = plan->turn_on_count;
        char why[CAT_WHY] = "";
        if (!add(plan, row, why, sizeof why)) {
            plan->turn_on_count = before;   // nothing it needed goes on by itself
            cat_text_copy(plan->skipped_why[plan->skipped_count], CAT_WHY, why);
            plan->skipped[plan->skipped_count++] = row;
        }
    }
}
static int listed(const CatIdList *l, const char *id) {
    for (int i = 0; i < l->count; i++)
        if (!strcmp(l->id[i], id)) return 1;
    return 0;
}
void cat_id_list_add(CatIdList *l, const char *id) {
    if (l->count < (int)(sizeof l->id / sizeof *l->id) && !listed(l, id)) cat_text_copy(l->id[l->count++], CAT_ID, id);
}
// Does row need one that was refused, and is it still off?
static int lacks(int row, const unsigned char *refused) {
    const CatRow *r = cat_row(row);
    for (int i = 0; i < r->need_count; i++) {
        const CatDep *n = &r->needs[i];
        const int j = cat_dep_row(n);
        if (j >= 0 && refused[j] && (!cat_row(j)->on || (n->entry[0] && n->part_state != CAT_PART_ON))) return 1;
    }
    return 0;
}
int cat_collection_apply(const CatCollection *c, CatCollectionDone *d) {
    memset(d, 0, sizeof *d);
    CatCollectionPlan *plan = malloc(sizeof *plan);
    if (!plan) return 0;
    cat_collection_notes_watch();   // a mod turned off since is out of the older notes before this turns it on again
    cat_collection_plan(c, plan);
    for (int i = 0; i < c->mod_count; i++) {
        const int row = cat_collection_row(c, i);
        if (row >= 0 && cat_row(row)->on) cat_id_list_add(&d->already, c->mods[i].id);
        else if (row < 0) cat_id_list_add(cat_collection_other_version(c, i) ? &d->other : &d->missing, c->mods[i].id);
    }
    for (int i = 0; i < plan->skipped_count; i++) cat_id_list_add(&d->cannot, cat_row(plan->skipped[i])->id);
    unsigned char refused[CAT_MODS_MAX] = {0};
    for (int i = 0; i < plan->turn_on_count; i++) {   // what is needed comes first
        const int row = plan->turn_on[i];
        const CatRow *r = cat_row(row);
        if (lacks(row, refused)) {
            cat_id_list_add(&d->cannot, r->id), refused[row] = 1;
            continue;
        }
        if (plan->turn_on_part[i]) {   // an entry that was on by another part isn't the collection's to turn off again
            const int was = r->on;
            if (cat_set_on_part(plan->turn_on_part[i] - 1, 1)) cat_id_list_add(&d->cannot, r->id), refused[row] = 1;
            else if (!was) cat_id_list_add(&d->turned, r->id);
            continue;
        }
        if (r->on) continue;
        // its answer 0 also means "queued", so the row says whether it changed
        if (cat_set_on(row, 1) == 0 && r->on) cat_id_list_add(&d->turned, r->id);
        else cat_id_list_add(&d->cannot, r->id), refused[row] = 1;
    }
    free(plan);
    cat_collection_notes_add(c, (const char (*)[CAT_ID])d->turned.id, d->turned.count);
    return d->turned.count;
}

// ---- saying how it went
// Adds "Not installed: Far grass, ghost-mod" to out, after a separator when something is there. Nothing for no ids.
static void say_ids(char *out, size_t cap, UiTextId text, const char *const *ids, int n, int brief) {
    if (!n) return;
    char first[CATP_MISSING_NAMED][CAT_NAME], names[CATP_MISSING_NAMED * (CAT_NAME + 2) + 64];
    if (brief) snprintf(names, sizeof names, "%d", n);
    else {
        for (int i = 0; i < n && i < CATP_MISSING_NAMED; i++) {
            const CatRow *r = cat_row(cat_find(ids[i]));   // the library's name when it is only there
            cat_text_copy(first[i], CAT_NAME, r && r->name[0] ? r->name : ids[i]);
        }
        cat_names_text(first, n, n, names, sizeof names);
    }
    char part[sizeof names + 96];
    snprintf(part, sizeof part, menu_text(text), names);
    const size_t at = strlen(out), gap = at ? strlen(menu_text(UI_CAT_COLL_BETWEEN)) : 0;
    if (at + gap >= cap) return;
    if (gap) memcpy(out + at, menu_text(UI_CAT_COLL_BETWEEN), gap + 1);
    cat_text_copy(out + at + gap, cap - at - gap, part);
}
static int ids_of(const CatIdList *l, const char **out) {
    for (int i = 0; i < l->count; i++) out[i] = l->id[i];
    return l->count;
}
void cat_collection_done_text(const CatCollectionDone *d, int brief, char *line1, size_t cap1, char *line2, size_t cap2) {
    const char *done[CATC_PLAN + CATC_MODS], *undone[2 * (CATC_PLAN + CATC_MODS)], *ids[CATC_PLAN + CATC_MODS];
    int turned = 0, cannot = ids_of(&d->cannot, undone);
    for (int i = 0; i < d->turned.count; i++) {
        const int row = cat_find_installed(d->turned.id[i]);
        if ((row >= 0 && cat_row(row)->on) != d->off) done[turned++] = d->turned.id[i];
        else undone[cannot++] = d->turned.id[i];
    }
    if (line1 && cap1) {
        line1[0] = 0;
        if (turned) say_ids(line1, cap1, d->off ? UI_CAT_COLL_TURNED_OFF : UI_CAT_COLL_TURNED, done, turned, brief);
        else cat_text_copy(line1, cap1, menu_text(d->off ? UI_CAT_COLL_NOTHING_OFF : UI_CAT_COLL_NOTHING));
    }
    if (line2 && cap2) {
        line2[0] = 0;
        say_ids(line2, cap2, d->off ? UI_CAT_COLL_STILL_ON : UI_CAT_COLL_ALREADY, ids, ids_of(&d->already, ids), brief);
        say_ids(line2, cap2, UI_CAT_COLL_MISSING, ids, ids_of(&d->missing, ids), brief);
        say_ids(line2, cap2, UI_CAT_COLL_OTHER, ids, ids_of(&d->other, ids), brief);
        say_ids(line2, cap2, d->off ? UI_CAT_COLL_CANNOT_OFF : UI_CAT_COLL_CANNOT, undone, cannot, brief);
    }
}
