// See mod_oldver.h.
#include "mod_oldver.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "bdat_merge.h"
#include "fs.h"
#include "mod_files.h"
#include "mod_found.h"
#include "mod_library.h"
#include "mod_name.h"
#include "mod_read.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "ui_text.h"

void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

// Rows from which on an update of the game is the likely reason, in at least two tables: the game's updates up to 2.0.0 added 112 rows to
// six tables of common.bdat, and no table or column. A mod's author who drops a row or two, or one table's end, stays below it.
#define OLD_ROWS 20
#define OLD_TABLES 2

// ---- the files

typedef struct { char *key, *host; int json; uint64_t size; int64_t mtime; } Entry;   // key: the data table file's, "bdat/us/common_ms.bdat"
typedef struct { Entry *v; int n, cap, bad, depth; char key[600], host[4400]; } Walk;

// The n first letters of a in any case are b (lowercase).
static int same(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++)
        if ((a[i] >= 'A' && a[i] <= 'Z' ? a[i] + 32 : a[i]) != b[i]) return 0;
    return 1;
}
static int ends(const char *s, const char *tail) {
    const size_t n = strlen(s), k = strlen(tail);
    return n > k && same(s + n - k, tail, k);
}

static int add(Walk *w, const char *key, int json, uint64_t size, int64_t mtime) {
    if (w->n == w->cap) {
        const int cap = w->cap ? w->cap * 2 : 64;
        Entry *more = realloc(w->v, (size_t)cap * sizeof *more);
        if (!more) return w->bad = 1, 0;
        w->v = more, w->cap = cap;
    }
    Entry *e = &w->v[w->n];
    *e = (Entry){strdup(key), strdup(w->host), json, size, mtime};
    if (!e->key || !e->host) return free(e->key), free(e->host), w->bad = 1, 0;
    w->n++;
    return 1;
}

static int walk_entry(const char *name, int kind, uint64_t size, int64_t mtime, void *ctx) {
    Walk *w = ctx;
    const size_t k = strlen(w->key), h = strlen(w->host), n = strlen(name);
    if (k + n + 8 > sizeof w->key || h + n + 2 > sizeof w->host) return 1;
    w->host[h] = '/';
    memcpy(w->host + h + 1, name, n + 1);
    w->key[k] = '/';
    for (size_t i = 0; i <= n; i++) w->key[k + 1 + i] = name[i] >= 'A' && name[i] <= 'Z' ? (char)(name[i] + 32) : name[i];
    if (kind == PLAT_FS_DIR && w->depth < 8) {
        w->depth++;
        plat_fs_list_stat(w->host, walk_entry, w);
        w->depth--;
    } else if (kind == PLAT_FS_FILE && ends(w->key, ".bdat")) {
        add(w, w->key, 0, size, mtime);
    } else if (kind == PLAT_FS_FILE && ends(w->key, ".json")) {   // bdat/<file>/<table>.json is a table of bdat/<file>.bdat
        memcpy(w->key + k, ".bdat", 6);
        if (strcmp(w->key, "bdat.bdat")) add(w, w->key, 1, size, mtime);
    }
    w->key[k] = w->host[h] = 0;
    return !w->bad;
}

static int bdat_entry(const char *name, int kind, uint64_t size, int64_t mtime, void *ctx) {
    (void)size, (void)mtime;
    Walk *w = ctx;
    if (kind != PLAT_FS_DIR || strlen(name) != 4 || !same(name, "bdat", 4)) return 1;
    const size_t h = strlen(w->host);
    if (h + 6 > sizeof w->host) return 1;
    snprintf(w->host + h, sizeof w->host - h, "/%s", name);
    strcpy(w->key, "bdat");
    plat_fs_list_stat(w->host, walk_entry, w);
    w->host[h] = 0;
    return !w->bad;
}

static int by_key(const void *a, const void *b) {
    const Entry *x = a, *y = b;
    const int k = strcmp(x->key, y->key);
    return k ? k : x->json != y->json ? x->json - y->json : strcmp(x->host, y->host);
}

static void walk(Walk *w, const char *folder) {
    if (snprintf(w->host, sizeof w->host, "%s/romfs", folder) >= (int)sizeof w->host) return;
    plat_fs_list_stat(w->host, bdat_entry, w);
    if (w->n) qsort(w->v, (size_t)w->n, sizeof *w->v, by_key);
}

static void walk_free(Walk *w) {
    for (int i = 0; i < w->n; i++) free(w->v[i].key), free(w->v[i].host);
    free(w->v);
}

// ---- what they lack

// A file's name without its language: the nine text files of one name have the same rows, and a mod with all nine lacks a row once.
static void plain_key(const char *key, char *out, size_t cap) {
    const char *s = key + 5;   // past "bdat/"
    const int language = s[0] && s[1] && s[2] == '/';
    snprintf(out, cap, "%s%s", language ? "*" : "", language ? s + 2 : s);
}

typedef struct { char key[600]; BdatLacks l; } Found;
typedef struct { Found *v; int n, cap; } Founds;

static void found(Founds *f, const char *key, const BdatLacks *l) {
    char plain[600];
    plain_key(key, plain, sizeof plain);
    int i = 0;
    while (i < f->n && strcmp(f->v[i].key, plain)) i++;
    if (i < f->n) {   // the same file in another language or another part: the worst of them
        BdatLacks *was = &f->v[i].l;
        if (l->rows > was->rows) was->rows = l->rows, was->tables = l->tables;
        if (l->whole_tables > was->whole_tables) was->whole_tables = l->whole_tables;
        if (l->columns > was->columns) was->columns = l->columns;
        if (l->lost > was->lost) was->lost = l->lost;
        return;
    }
    if (f->n == f->cap) {
        const int cap = f->cap ? f->cap * 2 : 16;
        Found *more = realloc(f->v, (size_t)cap * sizeof *more);
        if (!more) return;
        f->v = more, f->cap = cap;
    }
    snprintf(f->v[f->n].key, sizeof f->v[0].key, "%s", plain);
    f->v[f->n++].l = *l;
}

// One data table file of one folder: e[0..n) are its whole copy, if it has one, and its JSON tables.
static void look_file(const Entry *e, int n, Founds *out, int (*going)(void *ctx), void *ctx) {
    BdatInput mod = {.name = "mod"};
    BdatJson *json = calloc((size_t)n, sizeof *json);
    uint8_t **bytes = calloc((size_t)n, sizeof *bytes);
    int whole = 0, ok = json && bytes;
    for (int i = 0; ok && i < n; i++) {
        uint64_t size = 0;
        if (!(bytes[i] = plat_file_read(e[i].host, &size))) continue;
        if (!e[i].json) {
            mod.data = bytes[i], mod.size = (size_t)size, whole = 1;
        } else {   // some rows of a table too: "$remove" in one says that a row the whole table lacks is gone on purpose
            const char *base = strrchr(e[i].host, '/') + 1;
            char *stem = strdup(base);
            if (!stem) { ok = 0; break; }
            stem[strlen(stem) - 5] = 0;
            json[mod.njson++] = (BdatJson){.stem = stem, .data = bytes[i], .size = (size_t)size};
            whole |= !bdat_json_is_patch(bytes[i], (size_t)size);
        }
    }
    mod.json = json;
    if (ok && whole) {
        char why[200];
        size_t size = 0;
        uint8_t *game = bdat_game_copy(romfs_mount_name(), e->key, &size, why, sizeof why);
        const BdatInput base = {.data = game, .size = size, .name = "game"};
        BdatLacks l = {0};
        if (game && !(mod.data && !mod.njson && mod.size == size && !memcmp(mod.data, game, size)) && bdat_merge_lacks(&base, &mod, &l, going, ctx) &&
            (l.rows || l.whole_tables || l.columns || l.lost))
            found(out, e->key, &l);
        free(game);
    }
    for (int i = 0; json && i < mod.njson; i++) free((char *)json[i].stem);
    for (int i = 0; bytes && i < n; i++) free(bytes[i]);
    free(bytes);
    free(json);
}

// Tables as JSON are read whole in this process, which takes some 50 times their size: a few KB of a zip can hold as much of them as
// a mod is allowed. Past this nothing is said of the mod.
#define JSON_MAX ((uint64_t)8 << 20)

static int look(const Walk *w, Founds *f, int (*going)(void *ctx), void *ctx) {
    uint64_t json = 0;
    for (int i = 0; i < w->n; i++) json += w->v[i].json ? w->v[i].size : 0;
    if (json > JSON_MAX) return 1;
    for (int i = 0, k; i < w->n; i = k) {
        for (k = i + 1; k < w->n && !strcmp(w->v[k].key, w->v[i].key);) k++;
        if (going && !going(ctx)) return 0;
        look_file(&w->v[i], k - i, f, going, ctx);
    }
    return !going || going(ctx);   // ended within the last file
}

static void sum(const Founds *f, ModOldver *out) {
    for (int i = 0; i < f->n; i++) {
        const BdatLacks *l = &f->v[i].l;
        out->rows += l->rows, out->tables += l->tables, out->whole += l->whole_tables + l->columns, out->lost += l->lost;
    }
}

void mod_oldver_look(const char *const *folders, int n, ModOldver *out, int (*going)(void *ctx), void *ctx) {
    memset(out, 0, sizeof *out);
    Founds f = {0};
    int ok = 1;
    for (int i = 0; i < n && ok; i++) {
        Walk *w = calloc(1, sizeof *w);
        if (!w) break;
        walk(w, folders[i]);
        ok = look(w, &f, going, ctx);
        walk_free(w);
        free(w);
    }
    if (ok) sum(&f, out);
    free(f.v);
}

// ---- a newer version

typedef struct { const ModName *mine; const char *but; ModName best; char name[96]; int any; } Newer;

static int newer_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Newer *l = ctx;
    const char *dot = strrchr(name, '.');
    if (kind != PLAT_FS_FILE || !dot || (l->but && !strcmp(name, l->but))) return 1;
    char end[5] = "", title[96];
    for (int i = 0; i < 4 && dot[1 + i]; i++) end[i] = dot[1 + i] >= 'A' && dot[1 + i] <= 'Z' ? (char)(dot[1 + i] + 32) : dot[1 + i];
    if (strcmp(end, "zip") && strcmp(end, "rar") && strcmp(end, "7z")) return 1;
    mod_file_title(name, title);
    ModName *n = malloc(sizeof *n);
    if (!n) return 0;
    mod_name_read(title, n);
    if (!strcmp(n->stem, l->mine->stem) && mod_name_order(n, l->mine) > 0 && (!l->any || mod_name_order(n, &l->best) > 0))
        l->best = *n, l->any = 1, snprintf(l->name, sizeof l->name, "%s", title);
    free(n);
    return 1;
}

static void name_with(const char *name, const char *version, ModName *out) {
    char s[200];
    mod_name_read(name, out);
    if (out->version[0] || !version || !version[0]) return;
    snprintf(s, sizeof s, "%s v%s", name, version);
    mod_name_read(s, out);
}

void mod_oldver_newer(const char *name, const char *version, const char *but, ModOldver *out) {
    out->newer = MOD_OLDVER_NEWER_NONE, out->newer_name[0] = 0;
    ModName mine, theirs;
    name_with(name, version, &mine);
    if (!mine.stem[0]) return;
    ModLibView *v = calloc(1, sizeof *v);
    if (v) {   // the library first: its files are checked
        modlib_snapshot(v);
        for (int i = 0; i < v->count && !out->newer; i++) {
            const ModLibRow *r = &v->rows[i];
            if (!r->in_library || r->unmet[0]) continue;
            name_with(r->name, r->version, &theirs);
            if (strcmp(theirs.stem, mine.stem) || mod_name_order(&theirs, &mine) <= 0) continue;
            out->newer = MOD_OLDVER_NEWER_LIBRARY;
            snprintf(out->newer_name, sizeof out->newer_name, "%.70s%s%.23s", r->name, r->version[0] ? " " : "", r->version);
        }
        free(v);
    }
    char from[1024];
    if (out->newer || !mod_found_folder(from, sizeof from)) return;
    Newer l = {.mine = &mine, .but = but};
    plat_fs_list(from, newer_entry, &l);
    if (l.any) out->newer = MOD_OLDVER_NEWER_DOWNLOADS, memcpy(out->newer_name, l.name, sizeof out->newer_name);
}

// ---- a file that isn't installed yet

#define TABLES_MAX ((uint64_t)512 << 20)   // past it nothing is said

static int empty_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    char *path = ctx;
    const size_t n = strlen(path);
    if (n + strlen(name) + 2 > 4400) return 1;
    if (name[0]) snprintf(path + n, 4400 - n, "/%s", name);   // "": the folder itself
    if (kind == PLAT_FS_DIR) {
        plat_fs_list(path, empty_entry, path);
        plat_fs_rmdir(path);
    } else {
        plat_fs_unlink(path);   // a link itself, not what it points to
    }
    path[n] = 0;
    return 1;
}

// A folder a killed game left in the temporary one; another game's that runs is minutes old at most. It gets a name of ours first: in a
// folder all users share only its owner can do that, so another user's, who could put a link in it meanwhile, is left alone.
static int left_entry(const char *name, int kind, uint64_t size, int64_t mtime, void *ctx) {
    (void)size;
    unsigned a, b;
    int n = 0;
    char path[4400], ours[1200];
    if (kind != PLAT_FS_DIR || sscanf(name, "xcx-tables-%u-%u%n", &a, &b, &n) != 2 || name[n]) return 1;
    if ((int64_t)time(NULL) - plat_file_time_unix(mtime) < 6 * 3600) return 1;
    if (a == plat_process_id()) return 1;   // a new name for it would be the one it has
    snprintf(path, sizeof path, "%s/%s", (const char *)ctx, name);
    snprintf(ours, sizeof ours, "%s/xcx-tables-%u-%u", (const char *)ctx, plat_process_id(), plat_thread_id());
    if (plat_fs_rename(path, ours, 0) != PLAT_FS_OK) return 1;
    snprintf(path, sizeof path, "%s", ours);
    empty_entry("", PLAT_FS_DIR, 0, path);
    return 1;
}

typedef struct { int (*tick)(uint64_t done, void *ctx); void *ctx; } Tick;
static int tick_on(void *ctx) {
    const Tick *t = ctx;
    return !t->tick || t->tick(0, t->ctx);
}

void mod_oldver_file(const ModFile *f, ModOldver *out, int (*tick)(uint64_t done, void *ctx), void *ctx) {
    static PlatMutex one = PLAT_MUTEX_INIT;   // the last file's answer: going back to the list and choosing it again asks nothing
    static struct { char path[4200], top[1024]; int64_t size, mtime; ModOldver o; } last;
    memset(out, 0, sizeof *out);
    ModArchivePick *picks = f->read && f->layout.npicks ? malloc((size_t)f->layout.npicks * sizeof *picks) : NULL;
    if (!picks) return;
    int n = 0;
    uint64_t bytes = 0, json = 0;
    for (int i = 0; i < f->layout.npicks; i++) {
        const ModArchivePick *p = &f->layout.picks[i];
        if (!same(p->target, "romfs/bdat/", 11) || (!ends(p->target, ".bdat") && !ends(p->target, ".json"))) continue;
        bytes += (uint64_t)f->list.entry[p->entry].size, picks[n++] = *p;
        if (ends(p->target, ".json")) json += (uint64_t)f->list.entry[p->entry].size;
    }
    int known = 0;
    plat_mutex_lock(&one);
    if (n && !strcmp(last.path, f->path) && !strcmp(last.top, f->layout.top) && last.size == f->size && last.mtime == f->mtime) *out = last.o, known = 1;
    plat_mutex_unlock(&one);
    if (n && !known && bytes <= TABLES_MAX && json <= JSON_MAX) {
        static char tmp[1024];   // (its folders are told apart by the thread)
        char folder[4400] = "";
        ModArchiveError err = {0};
        Tick t = {tick, ctx};
        const uint64_t from = plat_now_ms();
        plat_mutex_lock(&one);
        const int have_tmp = tmp[0] || (plat_temp_dir(tmp, sizeof tmp) && (plat_fs_list_stat(tmp, left_entry, tmp), 1));
        plat_mutex_unlock(&one);
        if (have_tmp) snprintf(folder, sizeof folder, "%s/xcx-tables-%u-%u", tmp, plat_process_id(), plat_thread_id());
        if (folder[0] && plat_fs_mkdir(folder) == PLAT_FS_OK) {
            const char *const folders[] = {folder};
            const int ok = mod_archive_unpack(f->path, &f->list, picks, n, folder, tick, ctx, &err);
            if (ok) mod_oldver_look(folders, 1, out, tick_on, &t);
            empty_entry("", PLAT_FS_DIR, 0, folder);
            if (ok && tick_on(&t)) {
                plat_mutex_lock(&one);
                snprintf(last.path, sizeof last.path, "%s", f->path), snprintf(last.top, sizeof last.top, "%s", f->layout.top);
                last.size = f->size, last.mtime = f->mtime, last.o = *out;
                plat_mutex_unlock(&one);
            }
            rt_log("mod tables: a file with %d data table files lacks %d rows in %d tables, %d tables or columns, %d can't be kept (%u ms)%s", n, out->rows,
                   out->tables, out->whole, out->lost, (unsigned)(plat_now_ms() - from), ok ? "" : ": not unpacked");
        }
    }
    free(picks);
    if (!out->rows && !out->whole && !out->lost) return;
    const char *base = f->path;
    for (const char *p = f->path; *p; p++)
        if (*p == '/' || *p == '\\') base = p + 1;
    mod_oldver_newer(f->row.name, f->row.version, base, out);
}

// ---- the lines

int mod_oldver_is_old(const ModOldver *o) { return o->rows >= OLD_ROWS && o->tables >= OLD_TABLES; }

int mod_oldver_line(const ModOldver *o, int i, char *out, size_t cap) {
    if (cap) out[0] = 0;
    if (!o->rows && !o->whole && !o->lost) return 0;
    const int kept = o->lost ? 0 : o->rows;   // how many of them are rows isn't told, so "kept" is only said when all are
    if (mod_oldver_is_old(o) && i-- == 0) return snprintf(out, cap, menu_text(kept ? UI_CAT_OLDVER_KEPT : UI_CAT_OLDVER_OLD), kept), 1;
    if (!mod_oldver_is_old(o) && !o->lost && i-- == 0)
        return snprintf(out, cap, menu_text(o->whole ? UI_CAT_OLDVER_PARTS : o->rows == 1 ? UI_CAT_OLDVER_ONE : UI_CAT_OLDVER_FEW), o->rows), 1;
    if (o->lost && i-- == 0) return snprintf(out, cap, "%s", menu_text(UI_CAT_OLDVER_LOST)), 1;
    if (o->newer && i == 0) {
        char name[200];
        mod_read_text(name, sizeof name, o->newer_name);
        return snprintf(out, cap, menu_text(o->newer == MOD_OLDVER_NEWER_LIBRARY ? UI_CAT_OLDVER_LIBRARY : UI_CAT_OLDVER_DOWNLOADS), name), 1;
    }
    return 0;
}

// ---- the mod on screen

enum { FOLDERS_MAX = 64, KEPT = 32 };
typedef struct { char id[FOLDERS_MAX][132]; int n; } Ask;
static PlatMutex lock = PLAT_MUTEX_INIT;
static PlatCond wake;
static int started;
static Ask *asked;               // guarded, as all below
static unsigned ask_no, done_no; // the last one asked for, and the last one answered
static unsigned mod_no, told_no; // the same, but another number only for another mod: asked again about one, its look goes on and its answer stays
static ModOldver answer;
static struct { uint64_t mark; ModOldver o; } kept[KEPT];   // the worker's
static int nkept;

static int still(void *ctx) {
    plat_mutex_lock(&lock);
    const int on = *(const unsigned *)ctx == mod_no;
    plat_mutex_unlock(&lock);
    return on;
}

static uint64_t mark_add(uint64_t h, const void *p, size_t n) {   // FNV-1a
    for (const uint8_t *b = p; n--; b++) h = (h ^ *b) * 0x100000001B3ull;
    return h;
}

static void answer_for(const Ask *a, unsigned mod, ModOldver *o) {
    const char *const root = romfs_mods_dir();
    uint64_t mark = 0xCBF29CE484222325ull;
    Walk *w = calloc((size_t)a->n + 1, sizeof *w);
    memset(o, 0, sizeof *o);
    if (!w || !root || !root[0]) return free(w);
    for (int i = 0; i < a->n; i++) {
        char folder[4300];
        snprintf(folder, sizeof folder, "%s/%s", root, a->id[i]);
        walk(&w[i], folder);
        for (int k = 0; k < w[i].n; k++) {
            const Entry *e = &w[i].v[k];
            mark = mark_add(mark, e->host, strlen(e->host) + 1);
            mark = mark_add(mark_add(mark, &e->size, sizeof e->size), &e->mtime, sizeof e->mtime);
        }
    }
    int at = 0;
    while (at < nkept && at < KEPT && kept[at].mark != mark) at++;
    if (at < nkept && at < KEPT) {
        *o = kept[at].o;
    } else {
        Founds f = {0};
        const uint64_t from = plat_now_ms();
        int ok = 1, files = 0;
        for (int i = 0; i < a->n && ok; i++) ok = look(&w[i], &f, still, &mod), files += w[i].n;
        if (ok) {
            sum(&f, o);
            kept[nkept % KEPT].mark = mark, kept[nkept % KEPT].o = *o;
            if (++nkept == 2 * KEPT) nkept = KEPT;
            if (files)
                rt_log("mod tables: %s lacks %d rows in %d tables, %d tables or columns, %d can't be kept (%d files, %u ms)", a->id[0], o->rows, o->tables,
                       o->whole, o->lost, files, (unsigned)(plat_now_ms() - from));
        }
        free(f.v);
    }
    for (int i = 0; i < a->n; i++) walk_free(&w[i]);
    free(w);
    if (!o->rows && !o->whole && !o->lost) return;
    ModLibView *v = calloc(1, sizeof *v);   // where a newer one is: looked for each time
    if (!v) return;
    modlib_snapshot(v);
    for (int i = 0; i < v->count; i++) {
        const ModLibRow *r = &v->rows[i];
        if (strcmp(r->id, a->id[0]) && strcmp(r->group, a->id[0])) continue;
        mod_oldver_newer(r->group[0] ? r->group_name : r->name, r->have_version, NULL, o);
        break;
    }
    free(v);
}

static void worker(void *arg) {
    Ask *mine = arg;
    plat_thread_priority(-1);
    plat_mutex_lock(&lock);
    for (;;) {
        while (done_no == ask_no) plat_cond_wait(&wake, &lock);
        const unsigned no = ask_no, mod = mod_no;
        *mine = *asked;
        plat_mutex_unlock(&lock);
        ModOldver o;
        answer_for(mine, mod, &o);
        plat_mutex_lock(&lock);
        if (mod == mod_no) answer = o, done_no = no, told_no = mod;
    }
}

void mod_oldver_show(const char (*ids)[132], int n) {
    if (!started) {
        Ask *mine = calloc(1, sizeof *mine);
        if (!asked) asked = calloc(1, sizeof *asked);
        plat_cond_init(&wake);
        if (mine && asked) started = plat_thread_spawn(worker, mine, "mod tables", 0);
        if (!started) return free(mine);
    }
    plat_mutex_lock(&lock);
    if (n > FOLDERS_MAX) n = FOLDERS_MAX;
    int same = mod_no && asked->n == n;
    for (int i = 0; same && i < n; i++) same = !strcmp(asked->id[i], ids[i]);
    asked->n = n;
    memcpy(asked->id, ids, (size_t)n * sizeof asked->id[0]);
    if (!same) mod_no++;
    ask_no++;
    plat_cond_signal(&wake);
    plat_mutex_unlock(&lock);
}

int mod_oldver_shown(ModOldver *out) {
    plat_mutex_lock(&lock);
    const int ok = started && mod_no && told_no == mod_no;
    if (ok) *out = answer;
    plat_mutex_unlock(&lock);
    return ok;
}
