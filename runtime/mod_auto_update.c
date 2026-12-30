// Mods of the library that update by themselves (docs/mod-catalog-code.md, "Updates by themselves"): when to look, which updates may come
// without the player, and which have to come together. Finding, fetching, checking and placing them is mod_library.c's (modlib_quiet_*).
//
// All of it runs on one thread, below normal priority, and nothing of it reaches the running game: a new version only waits in mods/.queue.
#include "mod_auto_update.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "host.h"
#include "mod_boot.h"
#include "mod_catalog_card.h"
#include "mod_catalog_deps.h"
#include "mod_ids.h"
#include "mod_library.h"
#include "mod_read.h"
#include "mod_zip.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "shader_prepare.h"
#include "test_hooks.h"
#include "update_check.h"

#define DAY 86400
#define SETTLE 60            // seconds in the world before the look: the loading and its first pipelines are over
#define JSON_MAX (1u << 20)

// ---- what a version says about other mods

typedef struct { char id[CAT_ID], range[CAT_VERSION]; int bad; } Dep;
typedef struct { Dep need[CAT_NEEDS], clash[CAT_NEEDS]; int needs, clashes, unread; } Says;   // unread: a file of it could not be read now
typedef struct {
    char id[65], group[65];
    char here[MODLIB_VERSION], waits[MODLIB_VERSION], next[MODLIB_VERSION];   // waits: for the next start already; next: the library's
    int on, waiting, candidate;
    int in, staged;                                                          // of the updates looked at now; fetched
    Says now, soon;                                                          // soon: of next, or of the version that waits
} Mod;

static int matches(const Dep *d, const char *version) { return d->bad ? -1 : cat_version_matches(version, d->range); }
static int clashes(const Dep *d, const char *version) {
    unsigned v[3];
    return matches(d, version) != 0 || !cat_version_parse(version, v);
}
static int names(const Dep *d, const Mod *m) { return !strcmp(d->id, m->id) || (m->group[0] && !strcmp(d->id, m->group)); }

static int copy_deps(Dep *out, const CatDep *in, int n) {
    for (int i = 0; i < n; i++)
        memcpy(out[i].id, in[i].id, sizeof out[i].id), memcpy(out[i].range, in[i].range, sizeof out[i].range), out[i].bad = in[i].range_bad;
    return n;
}

// From a mod.json's and a mod.ini's text (either may be NULL) and what the library's list adds for listed (NULL: nothing).
static void says_of(Says *s, const char *id, const char *json, const char *ini, const char *listed) {
    char requires[MODLIB_REQUIRES_CAP];
    CatRow *r = calloc(1, sizeof *r);
    memset(s, 0, sizeof *s);
    if (!r) return;
    cat_card_defaults(r, id);
    if (json) cat_card_json(r, json, strlen(json), "en", NULL, NULL);
    if (ini) cat_card_ini(r, ini, strlen(ini), NULL, NULL);
    if (listed && modlib_requires(listed, requires)) cat_card_ini(r, requires, strlen(requires), NULL, NULL);
    s->needs = copy_deps(s->need, r->needs, r->need_count);
    s->clashes = copy_deps(s->clash, r->conflicts, r->conflict_count);
    free(r);
}
static void says_in(Says *s, const char *id, const char *dir, const char *listed) {
    char path[4300];
    size_t n;
    ModReadResult a, b;
    snprintf(path, sizeof path, "%s/mod.json", dir);
    char *json = mod_read_file(path, JSON_MAX, &n, &a);
    snprintf(path, sizeof path, "%s/mod.ini", dir);
    char *ini = mod_read_file(path, JSON_MAX, &n, &b);
    says_of(s, id, json, ini, listed);
    s->unread = a == MOD_READ_FAILED || b == MOD_READ_FAILED;
    free(json), free(ini);
}

// ---- which updates fit together

typedef struct { Mod *mod; ModLibRow *row; int n, rows, passing; char why[256]; } Mods;   // passing: why is about this moment only (failed below)

// Whether m will do for d at the next start. Without the update of m that waits too: one that is there only with it is left for a later day,
// as the two could not be made to change together any more.
static int does(const Mod *m, const Dep *d) {
    if (m->in) return matches(d, m->next) == 1;
    return matches(d, m->here) == 1 && (!m->waiting || matches(d, m->waits) == 1);
}
static const Dep *same_id(const Dep *list, int n, const char *id) {
    for (int i = 0; i < n; i++)
        if (!strcmp(list[i].id, id)) return &list[i];
    return NULL;
}
// Whether x's list (s) speaks against version v of m.
static int against(const Says *s, const Mod *m, const char *v) {
    for (int i = 0; i < s->clashes; i++)
        if (names(&s->clash[i], m) && clashes(&s->clash[i], v)) return 1;
    return 0;
}
// Whether the update of m, which is in, clashes with a version o may have at the next start, and the two don't clash already. The version
// that is here counts beside the one that waits, as a start may refuse that one.
static int new_clash(const Mod *m, const Mod *o) {
    if (against(&m->now, o, o->here) || against(&o->now, m, m->here)) return 0;
    if (o->in) return against(&m->soon, o, o->next) || against(&o->soon, m, m->next);
    return against(&m->soon, o, o->here) || against(&o->now, m, m->next) ||
           (o->waiting && (against(&m->soon, o, o->waits) || against(&o->soon, m, m->next)));
}
// A need of x that m meets as it is and no longer would.
static int needs_the_old(const Says *s, const Mod *m) {
    for (int i = 0; i < s->needs; i++)
        if (names(&s->need[i], m) && matches(&s->need[i], m->here) == 1 && matches(&s->need[i], m->next) != 1) return 1;
    return 0;
}

// Why the update of m can't come with the others that are in, or NULL. m is judged as if it were on, also when it is off: turned on, it
// has to work.
static const char *unfit(Mods *w, const Mod *m) {
    w->passing = 0;
    if (m->now.unread || m->soon.unread) return w->passing = 1, "what it needs can't be read now";
    for (int i = 0; i < m->soon.needs; i++) {
        const Dep *d = &m->soon.need[i];
        int met = 0;
        for (int k = 0; k < w->n && !met; k++) {
            const Mod *o = &w->mod[k];
            // one that is off will do only for a need the version here has too
            met = o != m && names(d, o) && does(o, d) && (o->on || same_id(m->now.need, m->now.needs, d->id));
        }
        if (!met) return snprintf(w->why, sizeof w->why, "it needs %s%s%s", d->id, d->range[0] ? " " : "", d->range), w->why;
    }
    for (int k = 0; k < w->n; k++) {
        const Mod *o = &w->mod[k];
        if (o == m) continue;
        if (o->now.unread || o->soon.unread) return snprintf(w->why, sizeof w->why, "what %s needs can't be read now", o->id), w->passing = 1, w->why;
        if (!o->in && (needs_the_old(&o->now, m) || (o->waiting && needs_the_old(&o->soon, m))))
            return snprintf(w->why, sizeof w->why, "%s needs the version that is here", o->id), w->why;
        if (o->on && new_clash(m, o)) return snprintf(w->why, sizeof w->why, "it doesn't go with %s, which is on", o->id), w->why;
    }
    return NULL;
}

// Whether the updates of a and b may have to come together: what one needs of the other is only right with the other's update.
static int linked(const Mod *a, const Mod *b) {
    for (int i = 0; i < a->soon.needs; i++)
        if (names(&a->soon.need[i], b) && matches(&a->soon.need[i], b->here) != 1) return 1;
    return needs_the_old(&a->now, b);
}

// ---- what a version keeps in saves

static const ModReadCaps CAPS = {JSON_MAX, 32, 100000};

static const char *const KEPT[] = {"flags", "regions", "rewards", "rows", "sites", "zones", "features"};   // of a mod.json: in the game by number

static const ModValue *member(const ModValue *object, const char *key) {
    const ModValue *v = mod_value_get(object, key);
    return v && (v->type == MOD_VALUE_LIST || v->type == MOD_VALUE_OBJECT) && !v->count ? NULL : v;   // an empty one says as much as none
}
static int same(const ModValue *a, const ModValue *b) {
    if (!a || !b) return a == b;
    if (a->type != b->type || a->count != b->count) return 0;
    if (a->type == MOD_VALUE_TEXT) return !strcmp(a->text, b->text);
    if (a->type == MOD_VALUE_BOOL) return a->i == b->i;
    if (a->type == MOD_VALUE_NUMBER) return a->number == b->number;
    const ModValue *y = b->child;
    for (const ModValue *x = a->child; x; x = x->next) {
        if (!same(x, a->type == MOD_VALUE_OBJECT ? mod_value_get(b, x->key) : y)) return 0;
        if (y) y = y->next;
    }
    return 1;
}
// Whether every value of a's rules that is kept with the save is one of b's as well.
static int keeps_as(const ModValue *a, const ModValue *b) {
    for (const ModValue *x = a ? a->child : NULL; x; x = x->next) {
        const char *keep = mod_value_text(mod_value_get(x, "keep"));
        if (keep && !strcmp(keep, "save") && !same(x, mod_value_get(b, x->key))) return 0;
    }
    return 1;
}
static int records_as(const ModValue *a, const ModValue *b) {   // the same for its feats: by id; more than any mod has are not looked through
    if (a && a->count > 4000) return 0;
    for (const ModValue *x = a ? a->child : NULL; x; x = x->next) {
        const char *id = mod_value_text(mod_value_get(x, "id"));
        int found = 0;
        for (const ModValue *y = b ? b->child : NULL; id && y && !found; y = y->next) {
            const char *other = mod_value_text(mod_value_get(y, "id"));
            found = other && !strcmp(id, other);
        }
        if (!found) return 0;
    }
    return 1;
}

static int gives(const ModValue *logic) {   // whether one of its rules gives an item, which a save keeps: "give <type> <id> <count>"
    static const char *const does[] = {"do", "else"};
    const ModValue *rules = mod_value_get(logic, "rules");
    for (const ModValue *r = rules ? rules->child : NULL; r; r = r->next)
        for (int i = 0; i < 2; i++) {
            const ModValue *list = mod_value_get(r, does[i]);
            for (const ModValue *a = list ? list->child : NULL; a; a = a->next) {
                const char *s = mod_value_text(a);
                if (s && !strncmp(s + strspn(s, " \t"), "give", 4)) return 1;
            }
        }
    return 0;
}
static int keeps(const ModValue *doc) {   // whether anything of the mod is kept with a save
    for (size_t i = 0; i < sizeof KEPT / sizeof *KEPT; i++)
        if (member(doc, KEPT[i])) return 1;
    const ModValue *logic = mod_value_get(doc, "logic"), *v = mod_value_get(logic, "values");
    return !keeps_as(v, NULL) || member(mod_value_get(logic, "feats"), "records") || gives(logic);
}

// Whether an object anywhere in v names a key twice: this file reads the first one, the game may use the last or both. One with very many keys counts
// as one too, as looking would take long.
static int says_twice(const ModValue *v) {
    int n = 0;
    for (const ModValue *x = v ? v->child : NULL; x; x = x->next) {
        if (v->type == MOD_VALUE_OBJECT) {
            if (++n > 4000) return 1;
            for (const ModValue *y = v->child; y != x; y = y->next)
                if (!strcmp(x->key, y->key)) return 1;
        }
        if (says_twice(x)) return 1;
    }
    return 0;
}
// Whether the logic of both does the same: all of it but its texts, and its feats, whose names may change (records_as).
static int logic_as(const ModValue *a, const ModValue *b) {
    for (const ModValue *x = a ? a->child : NULL; x; x = x->next)
        if (strcmp(x->key, "texts") && strcmp(x->key, "feats") && !same(member(a, x->key), member(b, x->key))) return 0;
    return 1;
}

static const char *saves_differ(const char *folder, const ModValue *was, const ModValue *is) {
    if (says_twice(was) || says_twice(is)) return "its mod.json names something twice, so nobody can tell what it keeps with a save";
    const char *a = mod_value_text(mod_value_get(was, "id")), *b = mod_value_text(mod_value_get(is, "id"));
    if (strcmp(a ? a : folder, b ? b : folder)) return "what it keeps with a save goes under another id";
    const ModValue *before = mod_value_get(was, "saves_need"), *after = mod_value_get(is, "saves_need");
    const char *which = mod_value_text(mod_value_get(after, "which"));
    if (after && (!which || strcmp(which, "none")) &&
        (!before || !same(mod_value_get(before, "which"), mod_value_get(after, "which")) || !same(mod_value_get(before, "flag"), mod_value_get(after, "flag"))))
        return "it changes which saves need it";
    for (size_t i = 0; i < sizeof KEPT / sizeof *KEPT; i++)
        if (!same(member(was, KEPT[i]), member(is, KEPT[i]))) return "it changes what it keeps with a save";
    const ModValue *x = mod_value_get(was, "logic"), *y = mod_value_get(is, "logic");
    const ModValue *v = mod_value_get(x, "values"), *w = mod_value_get(y, "values");
    const ModValue *f = mod_value_get(mod_value_get(x, "feats"), "records"), *g = mod_value_get(mod_value_get(y, "feats"), "records");
    if (!(keeps_as(v, w) && keeps_as(w, v) && records_as(f, g) && records_as(g, f))) return "it changes what it keeps with a save";
    // the rules write what is kept, with the numbers beside them: others may count it in another way
    return (keeps(was) || keeps(is)) && !(logic_as(x, y) && logic_as(y, x)) ? "it changes the rules for what it keeps with a save" : NULL;
}

// ---- one fetched version next to the one that is here

typedef struct { const char *dir, *next; const ModValue *was, *is; int new_script, plain, risky, unread, game; } Files;

static int ends_in(const char *s, const char *end) {
    const size_t n = strlen(s), m = strlen(end);
    return n >= m && !strcasecmp(s + n - m, end);
}
static int script(const char *rel) { return ends_in(rel, ".lua") || ends_in(rel, ".wasm") || !strcasecmp(rel, "mod.ini"); }
// Whether a script does, or may do, something a save keeps: sets a flag, gives an item, counts a feat, or brings an older version's flags up
// to date. A Lua script can give host.action another name, so the word alone counts; a .wasm always counts.
static int writes(Files *f, const char *dir, const char *rel) {
    char path[4400];
    size_t n = 0;
    ModReadResult r;
    if (ends_in(rel, ".wasm")) return 1;
    snprintf(path, sizeof path, "%s/%s", dir, rel);
    char *text = mod_read_file(path, 4 * JSON_MAX, &n, &r);
    int yes = !text;
    f->unread |= r == MOD_READ_FAILED || r == MOD_READ_MISSING;
    if (text) yes = strlen(text) != n || strstr(text, "saved_version") || strstr(text, "action") || strstr(text, "feats");
    free(text);
    return yes;
}
// A game file, by its place below romfs/ or a variant's folder. Models, sounds, movies, shaders, pictures and fonts hold nothing a save knows. Of
// tables, placements and zones a mod.json tells what is new (mod_strict.c looks at those only). Any other file, such as an event script, may do
// anything to a save.
static void game_file(Files *f, const char *at) {
    static const char *const harmless[] = {"chr/", "sound/", "movie/", "monolib/shader/", "ui/image/", "ui/font/"};
    static const char *const told[] = {"bdat/", "gimmick/", "zone/"};
    int fine = 0, tells = 0;
    for (size_t i = 0; i < sizeof harmless / sizeof *harmless; i++) fine |= !strncasecmp(at, harmless[i], strlen(harmless[i]));
    for (size_t i = 0; i < sizeof told / sizeof *told; i++) tells |= !strncasecmp(at, told[i], strlen(told[i]));
    f->game = 1;
    if (tells) f->plain = 1;
    else if (!fine) f->risky = 1;
}
// Each file that is not the same in both.
static void see(const char *rel, int before, int after, void *ctx) {
    Files *f = ctx;
    if ((ends_in(rel, ".lua") || ends_in(rel, ".wasm")) && ((before && writes(f, f->dir, rel)) || (after && writes(f, f->next, rel)))) f->risky = 1;
    if (!strncasecmp(rel, "cheats/", 7)) f->risky = 1;
    if (!strncasecmp(rel, "romfs/", 6)) game_file(f, rel + 6);
    if (!strncasecmp(rel, "variants/", 9)) {
        int named = 0;   // the folders the variants of either version name: any file in none of them is no game file yet, and may be one tomorrow
        for (int k = 0; k < 2; k++) {
            const ModValue *list = mod_value_get(k ? f->is : f->was, "variants");
            for (const ModValue *v = list ? list->child : NULL; v; v = v->next) {
                const char *at = mod_value_text(mod_value_get(v, "romfs"));
                const size_t n = at ? strlen(at) : 0;
                if (n && !strncasecmp(rel, at, n) && rel[n] == '/') game_file(f, rel + n + 1), named = 1;
            }
        }
        if (!named) f->game = f->risky = 1;
    }
    if (script(rel)) f->new_script |= after;
}

static int has_script(const char *dir);
static int script_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    char path[4400];
    int *found = ((void **)ctx)[1];
    if (kind == PLAT_FS_DIR && strcmp(name, ".") && strcmp(name, "..") && strcasecmp(name, "romfs") &&
        snprintf(path, sizeof path, "%s/%s", (const char *)((void **)ctx)[0], name) < (int)sizeof path) *found |= has_script(path);
    if (kind == PLAT_FS_FILE && script(name)) *found = 1;
    return !*found;
}
static int has_script(const char *dir) {
    int found = 0;
    void *ctx[2] = {(void *)dir, &found};
    plat_fs_list(dir, script_entry, ctx);
    return found;
}

// Why the version in next is not one that may come by itself, or NULL. Everything here is about this mod alone. *how: NOW, that is so at
// this moment only and may be otherwise another day; ALONE or OTHERS, whether another mod can change it.
enum { ALONE, OTHERS, NOW };
static const char *judge(const Mod *m, const char *dir, const char *next, char *why, size_t cap, int *how) {
    char a[4300], b[4300], need[ROMFS_MOD_WHY] = "";
    Files f = {.dir = dir, .next = next};
    ModReadResult ra, rb;
    snprintf(a, sizeof a, "%s/mod.json", dir), snprintf(b, sizeof b, "%s/mod.json", next);
    ModDoc *was = mod_doc_read(a, &CAPS, &ra, NULL), *is = mod_doc_read(b, &CAPS, &rb, NULL);
    const char *hold = NULL;
    f.was = mod_doc_root(was), f.is = mod_doc_root(is);
    *how = NOW;
    const int seen = modlib_quiet_compare(m->id, see, &f) && !f.unread;
    if (seen) *how = ALONE;
    if (!seen) hold = "its files can't be read now";
    else if (f.new_script && !has_script(dir)) hold = "it adds a script";
    else if ((!was && ra == MOD_READ_FAILED) || (!is && rb == MOD_READ_FAILED)) hold = "its mod.json can't be read now", *how = NOW;
    else if ((!was && ra != MOD_READ_MISSING) || (!is && rb != MOD_READ_MISSING)) hold = "its mod.json can't be read, so nobody can tell what it keeps with a save";
    else hold = saves_differ(m->id, mod_doc_root(was), mod_doc_root(is));
    const ModValue *whole = mod_value_get(mod_doc_root(is), "all_or_nothing");
    if (!hold && whole && !(whole->type == MOD_VALUE_BOOL && !whole->i) &&
        (f.game || !same(whole, mod_value_get(mod_doc_root(was), "all_or_nothing"))))
        hold = "it is used whole or not at all, and only a start can tell whether its files fit";
    // a mod.json names what the mod adds to the game (mod_strict.h); without one its tables may hold any number, and a save would know it
    if (!hold && (f.risky || (f.plain && !(was && is)))) hold = "nobody can tell what its new files do to a save";
    mod_doc_free(was), mod_doc_free(is);
    if (hold) return hold;

    const char *folder = strrchr(next, '/') + 1;
    ModManifest names;
    const int usable = mod_manifest_look(folder, &names);
    if (usable == 1) mod_manifest_free(&names);
    if (usable < 0) return "its mod.json can't be used, and its flags in a save would not be either";
    int later = 0, no = romfs_mods_would(folder, need, sizeof need, &later);
    if (!no) return later ? *how = NOW, "the game's files it changes can't be read now" : NULL;
    *how = OTHERS;
    snprintf(why, cap, "this game would leave it out%s%s", need[0] ? ": " : "", need);
    return why;
}

// ---- the record beside xcx.exe: when the library was last looked at, and which versions were fetched and left to the player, so that
// nobody downloads them again every day. A version is judged again when it, the one here or the game is another; with ' all', also when
// any other mod is, here or in the library.

#define HELD_MAX MODLIB_ROWS
typedef struct { char id[65]; int all; uint64_t key; } Held;
typedef struct { char path[4200]; int64_t look; Held held[HELD_MAX]; int n; } Record;

static uint64_t hash(uint64_t h, const char *s) {   // FNV-1a, the 0 too
    do h = (h ^ (unsigned char)*s) * 1099511628211u; while (*s++);
    return h;
}

static void record_read(Record *r) {
    uint64_t size = 0;
    char *text = (char *)plat_file_read(r->path, &size), *save = NULL;
    r->look = 0, r->n = 0;
    for (char *l = text ? strtok_r(text, "\r\n", &save) : NULL; l; l = strtok_r(NULL, "\r\n", &save)) {
        Held h = {0};
        char all[8] = "";
        if (sscanf(l, "look %" SCNd64, &r->look) == 1) continue;
        if (sscanf(l, "held %64s %" SCNx64 " %7s", h.id, &h.key, all) >= 2 && r->n < HELD_MAX) h.all = all[0] == 'a', r->held[r->n++] = h;
    }
    free(text);
}
static int record_write(const Record *r) {
    const size_t cap = 64 + (size_t)r->n * 100;
    char *text = malloc(cap);
    if (!text) return 0;
    size_t len = (size_t)snprintf(text, cap, "look %" PRId64 "\n", r->look);
    for (int i = 0; i < r->n; i++)
        len += (size_t)snprintf(text + len, cap - len, "held %s %" PRIx64 "%s\n", r->held[i].id, r->held[i].key, r->held[i].all ? " all" : "");
    const int ok = plat_file_write_atomic(r->path, text, len);
    free(text);
    return ok;
}

// ---- a look

typedef struct {
    Record *rec;
    char done[MODLIB_ROWS][65];   // of this look: waiting, held or failed
    int ndone, waits, held, failed;
    int broken;                   // of this group: one failed
} Look;

static uint64_t key_of(const Mods *w, const Mod *m, int all) {
    char files[65] = "", game[64];
    modlib_quiet_files(m->id, files);
    upd_installed(game, sizeof game);
    uint64_t h = hash(hash(hash(14695981039346656037u, files), m->here), game);
    for (int i = 0; all && i < w->n; i++) h = hash(hash(hash(hash(hash(h, w->mod[i].id), w->mod[i].here), w->mod[i].waits), w->mod[i].next), w->mod[i].on ? "on" : "");
    return h;
}
static int held_before(const Look *l, const Mods *w, const Mod *m) {
    for (int i = 0; i < l->rec->n; i++)
        if (!strcmp(l->rec->held[i].id, m->id)) return l->rec->held[i].key == key_of(w, m, l->rec->held[i].all);
    return 0;
}

static void finish(Look *l, Mod *m) {
    m->in = m->candidate = 0;
    if (m->staged) modlib_quiet_drop(m->id), m->staged = 0;
    if (l->ndone < MODLIB_ROWS) snprintf(l->done[l->ndone++], sizeof l->done[0], "%s", m->id);
}
// all: another mod may change the answer. Not noted next to one that failed: that one may be there tomorrow.
static void hold(Look *l, const Mods *w, Mod *m, const char *why, int all) {
    Record *r = l->rec;
    int i = 0;
    rt_log("mod updates: %s %s is left to the player: %s", m->id, m->next, why);
    while (i < r->n && strcmp(r->held[i].id, m->id)) i++;
    if (m->staged && !(all && l->broken)) {
        if (i == HELD_MAX) i = r->n = 0;   // mostly of mods that are long gone
        if (i == r->n) r->n++;
        snprintf(r->held[i].id, sizeof r->held[i].id, "%s", m->id);
        r->held[i].all = all, r->held[i].key = key_of(w, m, all);
        record_write(r);
    }
    l->held++;
    finish(l, m);
}
// Not today: tried again at the next daily look.
static void failed(Look *l, Mod *m, const char *why) {
    rt_log("mod updates: %s %s did not come, tried again another day: %s", m->id, m->next, why);
    l->failed++, l->broken = 1;
    finish(l, m);
}
// Until the updates that are in fit with each other and all the rest.
static void settle(Look *l, Mods *w) {
    for (int again = 1; again;) {
        again = 0;
        for (int i = 0; i < w->n; i++) {
            Mod *m = &w->mod[i];
            const char *why = m->in ? unfit(w, m) : NULL;
            if (!why) continue;
            if (w->passing) failed(l, m, why);
            else hold(l, w, m, why, 1);
            again = 1;
        }
    }
}

static Mods mods_now(const Look *l) {
    ModLibRow *row;
    const int n = modlib_quiet_rows(&row);
    Mods w = {.mod = calloc((size_t)n + 1, sizeof *w.mod), .row = row, .rows = n};
    char dir[4200], *page = malloc(65537);
    for (int i = 0; w.mod && page && i < n; i++) {
        const ModLibRow *r = &row[i];
        if (!r->installed) continue;
        Mod *m = &w.mod[w.n++];
        snprintf(m->id, sizeof m->id, "%s", r->id), snprintf(m->group, sizeof m->group, "%s", r->group);
        snprintf(m->here, sizeof m->here, "%s", r->have_version), snprintf(m->waits, sizeof m->waits, "%s", r->wait_version);
        snprintf(m->next, sizeof m->next, "%s", r->version);
        m->on = r->enabled, m->waiting = r->waits != MODLIB_WAITS_NOT;
        snprintf(dir, sizeof dir, "%s/%s", romfs_mods_dir(), r->id);
        says_in(&m->now, m->id, dir, NULL);
        if (m->waiting) {
            snprintf(dir, sizeof dir, "%s/.queue/%s/%s", romfs_mods_dir(), r->waits == MODLIB_WAITS_BACK ? "back" : "ready", r->id);
            says_in(&m->soon, m->id, dir, NULL);
        }
        m->candidate = r->update && !m->waiting && !r->builtin && !r->manual;
        for (int k = 0; k < l->ndone; k++) m->candidate &= strcmp(l->done[k], r->id) != 0;
        if (m->candidate) says_of(&m->soon, m->id, modlib_page(r->id, page, 65537) ? page : NULL, NULL, r->id);   // until it is here
    }
    free(page);
    return w;
}

// Which mods are on, as the lists say now: the player may have switched some since. 0: they can't be read.
static int look_again(Mods *w) {
    if (!modlib_quiet_on(w->row, w->rows)) return 0;
    for (int i = 0, k = 0; i < w->rows && k < w->n; i++)
        if (w->row[i].installed) w->mod[k++].on = w->row[i].enabled;
    return 1;
}

// The next update, with those it has to come with: all of them wait for the next start, or none. With the library held. 1: there may be
// more; 0: that was all. When a job of the player's came in between, what is begun is dropped, and is a candidate again.
static int one_group(Look *l) {
    Mods w = mods_now(l);
    char ids[MODLIB_SET_MAX][65], dir[4200], next[4200], why[ROMFS_MOD_WHY + 64];
    int n = 0, first = 0, more = 1;
    l->broken = 0;
    while (first < w.n && !w.mod[first].candidate) first++;
    if (first >= w.n) more = 0;
    else w.mod[first].in = 1;
    for (int again = more; again;) {
        again = 0;
        for (int i = 0; i < w.n; i++)
            for (int k = 0; k < w.n; k++)
                if (w.mod[i].in && !w.mod[k].in && w.mod[k].candidate && (linked(&w.mod[i], &w.mod[k]) || linked(&w.mod[k], &w.mod[i]))) w.mod[k].in = again = 1;
    }
    for (int i = 0; i < w.n && !modlib_quiet_stopped(); i++) {
        Mod *m = &w.mod[i];
        if (!m->in) continue;
        if (held_before(l, &w, m)) {   // said when it was fetched; asked first, as the rest reads every file of the mod
            l->held++, finish(l, m);
            continue;
        }
        const char *no = modlib_quiet_refuses(m->id);
        if (modlib_quiet_stopped()) break;
        if (no) hold(l, &w, m, no, 0);
    }
    if (!modlib_quiet_stopped()) settle(l, &w);
    for (int i = 0; i < w.n; i++) n += w.mod[i].in;
    for (int i = 0; n > MODLIB_SET_MAX && i < w.n; i++)
        if (w.mod[i].in) hold(l, &w, &w.mod[i], "too many mods would have to be updated together with it", 1);
    n = 0;
    for (int i = 0; i < w.n && !modlib_quiet_stopped(); i++) {
        Mod *m = &w.mod[i];
        if (!m->in) continue;
        const char *err = modlib_quiet_fetch(m->id, next);
        if (modlib_quiet_stopped()) {
            modlib_quiet_drop(m->id);
            break;
        }
        const int never = err && (!strcmp(err, MOD_ZIP_SCRIPT) || !strcmp(err, MODLIB_NAMES_PROGRAM));   // it won't be otherwise tomorrow
        if (err && !never) {
            failed(l, m, err);
            continue;
        }
        m->staged = 1;   // noted by hold, too
        if (never) {
            hold(l, &w, m, err, 0);
            continue;
        }
        snprintf(dir, sizeof dir, "%s/%s", romfs_mods_dir(), m->id);
        int how;
        const char *no = judge(m, dir, next, why, sizeof why, &how);
        if (modlib_quiet_stopped()) break;
        if (no && how == NOW) failed(l, m, no);
        else if (no) hold(l, &w, m, no, how == OTHERS);
        else says_in(&m->soon, m->id, next, m->id);
    }
    const int seen = look_again(&w);
    if (!modlib_quiet_stopped()) settle(l, &w);
    for (int i = 0; i < w.n; i++)
        if (w.mod[i].in) memcpy(ids[n++], w.mod[i].id, sizeof ids[0]);
    int put = n && seen && !modlib_quiet_stopped() && modlib_quiet_wait((const char (*)[65])ids, n);
    // Putting them there is file work, and no switch waits for that: one that was used meanwhile is seen here, and the updates it speaks
    // against are called off. A switch after this is one with an update that waits, as after any other update.
    int fits = !put || look_again(&w);
    for (int i = 0; put && fits && i < w.n; i++) fits = !w.mod[i].in || !unfit(&w, &w.mod[i]);
    if (put && !fits) modlib_quiet_unwait(ids[0]), put = 0;
    const int stopped = modlib_quiet_stopped();
    for (int i = 0; i < w.n; i++) {
        Mod *m = &w.mod[i];
        if (!m->in) continue;
        if (put) {
            rt_log("mod updates: %s %s waits for the next start", m->id, m->next);
            l->waits++, m->staged = 0;
        } else if (!stopped || !fits) {
            failed(l, m, !seen ? "the lists of the mods that are on can't be read" : !fits ? "a mod was switched meanwhile" : "it could not be put in the mods folder");
            continue;
        } else {
            if (m->staged) modlib_quiet_drop(m->id);
            continue;
        }
        finish(l, m);
    }
    free(w.mod), free(w.row);
    return more;
}

static int may(void) { return !upd_check_off(); }

// The whole look, once it is due. calm: 1 while the game has room for it.
static void look(Record *rec, int (*calm)(void)) {
    Look *l = calloc(1, sizeof *l);
    if (!l) return;
    l->rec = rec;
    for (int more = 1, read = 0; more;) {
        while (!calm() || !modlib_quiet_begin(may)) plat_sleep_ms(500);
        if (!read) {
            int any;
            const char *err = modlib_quiet_look(&any);
            if (err && !modlib_quiet_stopped()) rt_log("mod updates: %s; tried again at the next daily look", err);
            if (err || !any) {
                more = err && modlib_quiet_stopped();
                modlib_quiet_end();
                continue;
            }
            read = 1;
        }
        more = one_group(l);
        modlib_quiet_end();
        if (!more) rt_log("mod updates: looked at the library: %d wait for the next start, %d left to the player, %d failed", l->waits, l->held, l->failed);
    }
    free(l);
}

// ---- when

static int due(const Record *r, int64_t now) { return r->look <= 0 || r->look > now || now - r->look >= DAY; }

static int calm(void) {
    int64_t done, all;
    return rt_world_loaded() && !gfx_shader_prepare_progress(&done, &all) && !upd_check_off();
}

static int settle_seconds = SETTLE;

static void watch(void *arg) {
    Record *r = arg;
    int read = 0;
    plat_thread_priority(PLAT_PRIO_BELOW_NORMAL);
    for (int quiet = 0; quiet < settle_seconds; ) {
        plat_sleep_ms(1000);
        quiet = calm() ? quiet + 1 : 0;   // the setting counts from when it is changed: off, not even the record is read
        if (!quiet || read) continue;
        read = 1;
        record_read(r);
        if (!due(r, upd_now())) return free(r);
    }
    r->look = upd_now();   // before the look: one that fails or is cut off is tried again tomorrow, not at each start
    if (record_write(r)) look(r, calm);
    else rt_log("mod updates: %s can't be written, so the library is not looked at", r->path);
    free(r);
}

// Whether this start has such updates at all.
static int wanted(int driven) {
    const char *test = TEST_HOOKS_ON() && test_key_set("XCX_MOD_AUTO_UPDATE") ? test_key("XCX_MOD_AUTO_UPDATE") : NULL;
    if ((driven || TEST_HOOKS_ON()) && !test) return 0;
    if (test) settle_seconds = atoi(test) > 0 ? atoi(test) : 1;
    // RecompLauncher asks games not to look for updates themselves, and the setting is out of the player's hands there (upd_launcher).
    return !mod_boot_without_mods() && !rt_second_copy() && !upd_launcher() && romfs_mods_dir();
}

void mod_auto_update_start(int driven) {
    if (!wanted(driven)) return;
    Record *r = calloc(1, sizeof *r);
    char *s = r && plat_exe_path(r->path, sizeof r->path - 32) ? plat_last_sep(r->path) : NULL;
    if (s) strcpy(s + 1, "mod-auto-update.txt");
    if (!s || !plat_thread_spawn(watch, r, "mod updates", 8 << 20)) free(r);   // as romfs_mods_premerge: a mod's tables are looked at on it
}
