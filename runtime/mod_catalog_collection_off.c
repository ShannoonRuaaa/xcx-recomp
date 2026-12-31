// Turning a collection off, and the notes of which mods it turned on (mod_catalog_collection_off.h).
#include "mod_catalog_collection_off.h"
#include "platform/platform.h"
#include "test_hooks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

typedef struct {
    char id[CAT_ID], from[CAT_ID];   // the collection, and the mod that ships it ("" the catalog's own)
    char (*mods)[CAT_ID];
    int count, cap;
} CollNote;
static CollNote *g_coll_notes;
static int g_coll_count, g_coll_cap;
static int g_coll_read;              // the file was looked at
static int g_coll_keep_file;         // it is a newer build's, or couldn't be read: not ours to write over
static uint64_t g_coll_seen;         // the rows' generation the watch last looked at
static int g_coll_looked;
static char g_coll_path[1100];

static void notes_clear(void) {
    for (int i = 0; i < g_coll_count; i++) free(g_coll_notes[i].mods);
    free(g_coll_notes);
    g_coll_notes = NULL;
    g_coll_count = g_coll_cap = 0;
}
void cat_collection_notes_file(const char *path) {
    notes_clear();
    cat_text_copy(g_coll_path, sizeof g_coll_path, path);
    g_coll_read = g_coll_keep_file = g_coll_looked = 0;
}
static const char *notes_path(void) {
    char exe[1000];
    if (!g_coll_path[0] && TEST_HOOKS_ON() && test_key("XCX_CATALOG_NOTES")) cat_text_copy(g_coll_path, sizeof g_coll_path, test_key("XCX_CATALOG_NOTES"));
    if (!g_coll_path[0] && plat_exe_path(exe, sizeof exe)) {
        char *cut = exe + strlen(exe);
        while (cut > exe && cut[-1] != '/' && cut[-1] != '\\') cut--;
        *cut = 0;
        snprintf(g_coll_path, sizeof g_coll_path, "%smod-collections.json", exe);
    }
    return g_coll_path;
}

static CollNote *note_find(const char *id, const char *from) {
    for (int i = 0; i < g_coll_count; i++)
        if (!strcmp(g_coll_notes[i].id, id) && !strcmp(g_coll_notes[i].from, from)) return &g_coll_notes[i];
    return NULL;
}
static CollNote *note_make(const char *id, const char *from) {
    CollNote *n = note_find(id, from);
    if (n) return n;
    if (g_coll_count == g_coll_cap) {
        const int cap = g_coll_cap ? g_coll_cap * 2 : 8;
        CollNote *more = realloc(g_coll_notes, (size_t)cap * sizeof *more);
        if (!more) return NULL;
        g_coll_notes = more, g_coll_cap = cap;
    }
    n = &g_coll_notes[g_coll_count++];
    memset(n, 0, sizeof *n);
    cat_text_copy(n->id, sizeof n->id, id);
    cat_text_copy(n->from, sizeof n->from, from);
    return n;
}
static int note_has(const CollNote *n, const char *mod) {
    for (int i = 0; i < n->count; i++)
        if (!strcmp(n->mods[i], mod)) return 1;
    return 0;
}
// 1 when mod is new in the note.
static int note_put(CollNote *n, const char *mod) {
    if (!mod[0] || note_has(n, mod)) return 0;
    if (n->count == n->cap) {
        const int cap = n->cap ? n->cap * 2 : 16;
        char (*more)[CAT_ID] = realloc(n->mods, (size_t)cap * sizeof *more);
        if (!more) return 0;
        n->mods = more, n->cap = cap;
    }
    cat_text_copy(n->mods[n->count++], CAT_ID, mod);
    return 1;
}
static void drop_empty_notes(void) {
    int kept = 0;
    for (int i = 0; i < g_coll_count; i++) {
        if (g_coll_notes[i].count) g_coll_notes[kept++] = g_coll_notes[i];
        else free(g_coll_notes[i].mods);
    }
    g_coll_count = kept;
}

// ---- the file
static const char *notes_take(const CatJson *root) {   // NULL, or why the file is no good
    const CatJson *format = cat_json_get(root, "format"), *list = cat_json_get(root, "collections");
    if (!format || format->type != CATJ_NUMBER) return "no \"format\" number";
    if (format->num > CATN_FORMAT) {
        g_coll_keep_file = 1;
        return "a newer format than this build reads";
    }
    if (!list || list->type != CATJ_ARRAY) return "no \"collections\" list";
    for (const CatJson *e = list->child; e; e = e->next) {
        const CatJson *id = cat_json_get(e, "id"), *from = cat_json_get(e, "from"), *mods = cat_json_get(e, "mods");
        if (!id || id->type != CATJ_STRING || !id->str[0] || !from || from->type != CATJ_STRING || !mods ||
            mods->type != CATJ_ARRAY) return "a collection without \"id\", \"from\" or \"mods\"";
        CollNote *n = note_make(id->str, from->str);
        for (const CatJson *m = n ? mods->child : NULL; m; m = m->next) {
            if (m->type != CATJ_STRING) return "a mod that is no text";
            note_put(n, m->str);
        }
    }
    return NULL;
}
static void notes_read(void) {
    if (g_coll_read) return;
    g_coll_read = 1;
    const char *path = notes_path();
    if (!path[0] || !plat_file_exists(path)) return;
    uint64_t size = 0;
    uint8_t *data = plat_file_read(path, &size);
    char err[128] = "";
    const char *why = NULL;
    if (!data) {
        why = "it can't be read";
        g_coll_keep_file = plat_file_size(path) != 0;   // an empty one is only damaged
    } else {
        CatJson *root = cat_json_parse((const char *)data, (size_t)size, err, sizeof err);
        why = root ? notes_take(root) : err;
        cat_json_free(root);
    }
    free(data);
    if (why) {
        rt_log("[catalog] mod-collections.json: %s; no notes of what collections turned on\n", why);
        notes_clear();
    }
    drop_empty_notes();
}
static void notes_write(void) {
    if (g_coll_keep_file) {
        rt_log("[catalog] mod-collections.json is left as it is: the notes last until the game closes\n");
        return;
    }
    size_t cap = 64, at = 0;
    char quoted[CAT_ID * 6 + 3];
    for (int i = 0; i < g_coll_count; i++) cap += 64 + (size_t)(g_coll_notes[i].count + 2) * (sizeof quoted + 2);
    char *text = malloc(cap);
    int ok = text != NULL;
    if (ok) {
        at += (size_t)snprintf(text + at, cap - at, "{\n  \"format\": %d,\n  \"collections\": [", CATN_FORMAT);
        for (int i = 0; i < g_coll_count; i++) {
            const CollNote *n = &g_coll_notes[i];
            cat_json_quote(n->id, quoted, sizeof quoted);
            at += (size_t)snprintf(text + at, cap - at, "%s\n    { \"id\": %s", i ? "," : "", quoted);
            cat_json_quote(n->from, quoted, sizeof quoted);
            at += (size_t)snprintf(text + at, cap - at, ", \"from\": %s, \"mods\": [", quoted);
            for (int m = 0; m < n->count; m++) {
                cat_json_quote(n->mods[m], quoted, sizeof quoted);
                at += (size_t)snprintf(text + at, cap - at, "%s%s", m ? ", " : "", quoted);
            }
            at += (size_t)snprintf(text + at, cap - at, "] }");
        }
        at += (size_t)snprintf(text + at, cap - at, "\n  ]\n}\n");
        ok = notes_path()[0] && plat_file_write_atomic(notes_path(), text, at);
    }
    free(text);
    if (!ok) rt_log("[catalog] mod-collections.json can't be written: the notes last until the game closes\n");
}

// ---- what is asked of them
void cat_collection_notes_add(const CatCollection *c, const char (*ids)[CAT_ID], int n) {
    notes_read();
    int added = 0;
    CollNote *note = NULL;
    for (int i = 0; i < n; i++) {
        const int row = cat_find_installed(ids[i]);
        if (row < 0 || !cat_row(row)->on) continue;
        if (!note && !(note = note_make(c->id, c->from_mod))) return;
        added += note_put(note, ids[i]);
    }
    if (added) notes_write();
}
void cat_collection_notes_skip(void) { g_coll_looked = 1, g_coll_seen = cat_generation(); }
void cat_collection_notes_watch(void) {
    if (g_coll_looked && g_coll_seen == cat_generation()) return;
    g_coll_looked = 1, g_coll_seen = cat_generation();
    notes_read();
    int dropped = 0;
    for (int i = 0; i < g_coll_count; i++) {
        CollNote *n = &g_coll_notes[i];
        int kept = 0;
        for (int m = 0; m < n->count; m++) {
            const int row = cat_find_installed(n->mods[m]);
            if (row >= 0 && !cat_row(row)->on) continue;
            if (kept != m) memcpy(n->mods[kept], n->mods[m], CAT_ID);
            kept++;
        }
        dropped += n->count - kept;
        n->count = kept;
    }
    if (!dropped) return;
    drop_empty_notes();
    rt_log("[catalog] collections: %d noted mods were turned off since\n", dropped);
    notes_write();
}
int cat_collection_noted(const CatCollection *c, char (*out)[CAT_ID], int cap) {
    notes_read();
    const CollNote *n = note_find(c->id, c->from_mod);
    for (int i = 0; n && i < n->count && i < cap; i++) memcpy(out[i], n->mods[i], CAT_ID);
    return n ? n->count : 0;
}
int cat_collection_is_on(const CatCollection *c) {
    notes_read();
    const CollNote *n = note_find(c->id, c->from_mod);
    for (int i = 0; n && i < n->count; i++)
        if (cat_find_installed(n->mods[i]) >= 0) return 1;
    int on = 0;
    for (int i = 0; i < c->mod_count; i++) {
        const int row = cat_collection_row(c, i);
        if (row < 0) continue;
        if (!cat_row(row)->on) return 0;
        on = 1;
    }
    return on;
}

// ---- turning one off
// Another collection than c that the player turned on and that lists the mod of this row, or -1.
static int also_in(const CatCollection *c, int row) {
    for (int k = 0; k < cat_collection_count(); k++) {
        const CatCollection *o = cat_collection(k);
        if ((!strcmp(o->id, c->id) && !strcmp(o->from_mod, c->from_mod)) || !note_find(o->id, o->from_mod)) continue;
        for (int i = 0; i < o->mod_count; i++)
            if (cat_collection_row(o, i) == row) return k;
    }
    return -1;
}
static int row_needs(int row, int needed) {
    const CatRow *r = cat_row(row);
    for (int d = 0; d < r->need_count; d++)
        if (cat_dep_row(&r->needs[d]) == needed) return 1;
    return 0;
}
// A mod that is on, isn't going off and needs this one, or -1.
static int kept_by(int row, const unsigned char *goes) {
    for (int i = 0; i < cat_count(); i++)
        if (i != row && cat_row(i)->on && !goes[i] && row_needs(i, row)) return i;
    return -1;
}
static int needed_in(int row, const unsigned char *goes) {
    for (int i = 0; i < cat_count(); i++)
        if (i != row && goes[i] && row_needs(i, row)) return 1;
    return 0;
}
void cat_collection_plan_off(const CatCollection *c, CatCollectionOff *p) {
    memset(p, 0, sizeof *p);
    notes_read();
    const CollNote *note = note_find(c->id, c->from_mod);
    p->noted = note != NULL;
    const int all = !note && cat_collection_is_on(c);
    unsigned char goes[CAT_MODS_MAX] = {0}, seen[CAT_MODS_MAX] = {0};
    int rows[CAT_MODS_MAX], n = 0;
    for (int i = 0; i < c->mod_count; i++) {   // its own first, then what they needed
        const int row = cat_collection_row(c, i);
        if (row >= 0 && cat_row(row)->on && !seen[row]) seen[row] = 1, goes[row] = (unsigned char)all, rows[n++] = row;
    }
    for (int i = 0; note && i < note->count; i++) {
        const int row = cat_find_installed(note->mods[i]);
        if (row < 0 || !cat_row(row)->on) continue;
        goes[row] = 1;
        if (!seen[row]) seen[row] = 1, rows[n++] = row;
    }
    int also[CAT_MODS_MAX];
    for (int i = 0; i < n; i++) {
        also[i] = also_in(c, rows[i]);
        if (also[i] >= 0) goes[rows[i]] = 0;
    }
    for (int again = 1; again;) {   // what a mod that stays needs stays too; mods only ever leave, so it ends
        again = 0;
        for (int i = 0; i < n; i++)
            if (goes[rows[i]] && kept_by(rows[i], goes) >= 0) goes[rows[i]] = 0, again = 1;
    }
    for (int i = 0; i < n; i++) {
        if (goes[rows[i]]) continue;
        CatCollectionStay s = {rows[i], CATN_BEFORE, -1};
        if (also[i] >= 0) s.why = CATN_ALSO_IN, s.who = also[i];
        else if ((s.who = kept_by(rows[i], goes)) >= 0) s.why = CATN_NEEDED_BY;
        p->stays[p->stays_count++] = s;
    }
    for (;;) {   // what no other one needs goes next; of mods that need each other, the first
        int next = -1;
        for (int i = 0; i < n; i++) {
            if (!goes[rows[i]]) continue;
            const int free_now = !needed_in(rows[i], goes);
            if (next < 0 || free_now) next = rows[i];
            if (free_now) break;
        }
        if (next < 0) break;
        goes[next] = 0, p->turn_off[p->turn_off_count++] = next;
    }
}

int cat_collection_apply_off(const CatCollection *c, CatCollectionDone *d) {
    memset(d, 0, sizeof *d);
    d->off = 1;
    CatCollectionOff *p = malloc(sizeof *p);
    if (!p) return 0;
    cat_collection_notes_watch();
    cat_collection_plan_off(c, p);
    unsigned char refused[CAT_MODS_MAX] = {0};
    int turned = 0;
    for (int i = 0; i < p->stays_count; i++) cat_id_list_add(&d->already, cat_row(p->stays[i].row)->id);
    for (int i = 0; i < p->turn_off_count; i++) {
        const int row = p->turn_off[i];
        // one that a refused mod needs stays with it
        if (!needed_in(row, refused) && cat_set_on(row, 0) == 0 && !cat_row(row)->on) cat_id_list_add(&d->turned, cat_row(row)->id), turned++;
        else cat_id_list_add(&d->cannot, cat_row(row)->id), refused[row] = 1;
    }
    if (p->noted) {
        for (int i = 0; i < p->stays_count; i++) {
            const CatCollectionStay s = p->stays[i];
            const CatCollection *o = s.why == CATN_ALSO_IN ? cat_collection(s.who) : NULL;
            if (!o || !note_has(note_find(c->id, c->from_mod), cat_row(s.row)->id)) continue;   // on before: nobody's
            CollNote *to = note_make(o->id, o->from_mod);   // may move the notes: c's is looked up each time
            if (to) note_put(to, cat_row(s.row)->id);
        }
        CollNote *note = note_find(c->id, c->from_mod);
        int kept = 0;
        for (int m = 0; m < note->count; m++) {
            const int row = cat_find_installed(note->mods[m]);
            if (row < 0 || !refused[row]) continue;
            if (kept != m) memcpy(note->mods[kept], note->mods[m], CAT_ID);
            kept++;
        }
        note->count = kept;
        drop_empty_notes();
        notes_write();
    }
    free(p);
    return turned;
}
