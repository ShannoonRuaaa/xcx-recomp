// The archives a player may install from: see mod_file_list.h.
#include "mod_file_list.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_found.h"
#include "platform/platform.h"
#include "romfs_mods.h"

void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#define LOOK_MS 3000
#define SHOWN_MS 1000
#define TABLES_MS 800     // how long a file that was read waits for what its data tables say
#define NAMES_MAX 1024   // archives of a folder that are told apart by their dates

static PlatMutex lock = PLAT_MUTEX_INIT;
static PlatCond wake;
static int started, again;
static uint64_t shown;
static ModFileItem *last;   // of the last look
static int nlast = -1;
static unsigned last_gen;

// ---- a look (the worker's)

typedef struct { char name[512]; uint64_t size; int64_t mtime; int in_mods; } Entry;
typedef struct { Entry *e; int n, in_mods; } Names;

static int archive_name(const char *name) {
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name) return 0;
    char end[5] = "";
    for (int i = 0; i < 4 && dot[1 + i]; i++) end[i] = dot[1 + i] >= 'A' && dot[1 + i] <= 'Z' ? (char)(dot[1 + i] + 32) : dot[1 + i];
    return !strcmp(end, "zip") || !strcmp(end, "rar") || !strcmp(end, "7z");
}

static int newest(const void *a, const void *b) {
    const Entry *x = a, *y = b;
    return x->mtime != y->mtime ? x->mtime < y->mtime ? 1 : -1 : strcmp(x->name, y->name);
}

static int entry(const char *name, int kind, uint64_t size, int64_t mtime, void *ctx) {
    Names *l = ctx;
    if (kind != PLAT_FS_FILE || !size || name[0] == '.' || !archive_name(name) || strlen(name) >= sizeof l->e->name) return 1;
    if (l->n == NAMES_MAX) {   // the older half goes
        qsort(l->e, (size_t)l->n, sizeof *l->e, newest);
        l->n /= 2;
    }
    Entry *e = &l->e[l->n++];
    snprintf(e->name, sizeof e->name, "%s", name);
    e->size = size, e->mtime = mtime, e->in_mods = l->in_mods;
    return 1;
}

static int kind_of(const char *path, int *held) {
    char head[8] = "";
    PlatFile *f = plat_file_open_shared(path);
    if (!f) {
        const char last = (char)(path[strlen(path) - 1] | 32);
        return *held = 1, last == 'p' ? MOD_FILE_IS_ZIP : last == 'r' ? MOD_FILE_IS_RAR : MOD_FILE_IS_SEVEN;
    }
    const int64_t n = plat_file_pread(f, head, sizeof head, 0);
    plat_file_close(f);
    if (n >= 4 && !memcmp(head, "PK", 2)) return MOD_FILE_IS_ZIP;
    if (n >= 7 && !memcmp(head, "Rar!\x1a\x07", 6)) return MOD_FILE_IS_RAR;
    if (n >= 6 && !memcmp(head, "7z\xbc\xaf\x27\x1c", 6)) return MOD_FILE_IS_SEVEN;
    return MOD_FILE_IS_NONE;
}

static int going(uint64_t done, void *ctx) {
    (void)done, (void)ctx;
    plat_mutex_lock(&lock);
    const int on = plat_now_ms() - shown < SHOWN_MS;
    plat_mutex_unlock(&lock);
    return on;
}

// Fills out from what the folders hold; before: the look before, whose answers still hold for a file that hasn't changed.
// The number of files, -1 when it was left early.
static int look(Names *l, ModFileItem *out, const ModFileItem *before, int nbefore) {
    char from[1024];
    const char *const dirs[] = {mod_found_folder(from, sizeof from) ? from : "", romfs_mods_dir()};
    l->n = 0;
    for (l->in_mods = 0; l->in_mods < 2; l->in_mods++)
        if (dirs[l->in_mods] && dirs[l->in_mods][0]) plat_fs_list_stat(dirs[l->in_mods], entry, l);
    qsort(l->e, (size_t)l->n, sizeof *l->e, newest);
    ModFile *f = malloc(sizeof *f);
    int n = 0;
    for (int i = 0; f && i < l->n && n < MOD_FILE_LIST_MAX; i++) {
        ModFileItem *it = &out[n];
        memset(it, 0, sizeof *it);
        if (snprintf(it->path, sizeof it->path, "%s/%s", dirs[l->e[i].in_mods], l->e[i].name) >= (int)sizeof it->path) continue;
        snprintf(it->name, sizeof it->name, "%s", l->e[i].name);
        it->size = l->e[i].size, it->mtime = plat_file_time_unix(l->e[i].mtime), it->in_mods = l->e[i].in_mods;
        n++;
        int same = 0;
        for (int k = 0; k < nbefore && !same; k++)
            if (!before[k].held && before[k].size == it->size && before[k].mtime == it->mtime && !strcmp(before[k].path, it->path)) *it = before[k], same = 1;
        if (same) continue;
        it->is = kind_of(it->path, &it->held);
        if (it->is == MOD_FILE_IS_NONE || it->held) continue;
        if (!mod_file_know(f, it->path, going, NULL)) it->held = 1;
        else if (f->sha256[0]) it->listed = 1, it->game_files = f->game_files, it->row = f->row;
        if (!going(0, NULL)) n = -1;
        if (n < 0) break;
    }
    free(f);
    return n;
}

static void worker(void *arg) {
    Names *l = arg;
    plat_thread_priority(PLAT_PRIO_BELOW_NORMAL);   // a large download takes a core for a while
    ModFileItem *now = calloc(MOD_FILE_LIST_MAX, sizeof *now), *before = calloc(MOD_FILE_LIST_MAX, sizeof *before);
    int nbefore = 0, some = now && before;
    plat_mutex_lock(&lock);
    for (;;) {
        while (!some || plat_now_ms() - shown >= SHOWN_MS) plat_cond_wait(&wake, &lock);
        if (again) nbefore = 0;   // the library's list or the mods here may be others now
        again = 0;
        plat_mutex_unlock(&lock);
        const int n = look(l, now, before, nbefore);
        plat_mutex_lock(&lock);
        if (n >= 0) {
            if (n != nlast || memcmp(last, now, (size_t)n * sizeof *now)) {
                memcpy(last, now, (size_t)n * sizeof *now);
                int listed = 0;
                for (int i = 0; i < n; i++) listed += now[i].listed;
                nlast = n, last_gen++;
                rt_log("mod files: %d archives to install from, %d of the library's", n, listed);
            }
            ModFileItem *const t = before;
            before = now, now = t, nbefore = n;
        }
        const uint64_t until = plat_now_ms() + LOOK_MS;
        for (uint64_t now_ms; !again && (now_ms = plat_now_ms()) < until;) plat_cond_wait_ms(&wake, &lock, (uint32_t)(until - now_ms) + 1);
    }
}

// ---- the menu's side

void mod_file_list_show(void) {
    if (!started) {
        Names *l = calloc(1, sizeof *l);
        if (l) l->e = malloc(NAMES_MAX * sizeof *l->e);
        if (!last) last = calloc(MOD_FILE_LIST_MAX, sizeof *last);
        plat_cond_init(&wake);
        if (l && l->e && last) started = plat_thread_spawn(worker, l, "mod files list", 0);
        if (!started) {
            if (l) free(l->e);
            free(l);
            return;
        }
    }
    plat_mutex_lock(&lock);
    const uint64_t now = plat_now_ms();
    const int turn = now - shown >= SHOWN_MS;
    shown = now;
    if (turn) again = 1, plat_cond_signal(&wake);
    plat_mutex_unlock(&lock);
}

static struct { char path[sizeof ((ModFileItem *)0)->path]; uint64_t size; int64_t mtime; } failed[8];   // the last few
static int nfailed;

int mod_file_list_has_failed(const ModFileItem *it) {
    for (int i = 0; i < 8; i++)   // a download that has gone on since is another file, also when its size was set at the start
        if (failed[i].size == it->size && failed[i].mtime == it->mtime && it->path[0] && !strcmp(failed[i].path, it->path)) return 1;
    return 0;
}
void mod_file_list_failed(const ModFileItem *it) {
    if (mod_file_list_has_failed(it)) return;
    const int i = nfailed++ % 8;
    snprintf(failed[i].path, sizeof failed[i].path, "%s", it->path);
    failed[i].size = it->size, failed[i].mtime = it->mtime;
}

void mod_file_list_again(void) {
    memset(failed, 0, sizeof failed);
    if (!started) return;
    plat_mutex_lock(&lock);
    again = 1;
    plat_cond_signal(&wake);
    plat_mutex_unlock(&lock);
}

int mod_file_list(const ModFileItem **items) {
    static ModFileItem *taken;
    static int n = -1;
    static unsigned gen;
    if (!taken) taken = calloc(MOD_FILE_LIST_MAX, sizeof *taken);
    *items = taken;
    if (!taken || !last) return -1;
    plat_mutex_lock(&lock);
    if (gen != last_gen && nlast >= 0) memcpy(taken, last, (size_t)nlast * sizeof *last), n = nlast, gen = last_gen;
    plat_mutex_unlock(&lock);
    return n;
}

// ---- the picked file

typedef struct { int serial; char path[1100], top[1024]; int has_top; ModFile *f; } Read;
static PlatMutex read_lock = PLAT_MUTEX_INIT;
static int serial, state;        // of the file asked for last
static ModFile *was_read;
static ModFileError read_err;
static ModFile *looked_at;       // was_read while the reader still looks at its tables, else NULL: then the reader frees the file, whoever lets go of it
static uint64_t read_at;
static ModOldver tables;

static int wanted(uint64_t done, void *ctx) {
    (void)done;
    const Read *r = ctx;
    plat_mutex_lock(&read_lock);
    const int on = r->serial == serial;
    plat_mutex_unlock(&read_lock);
    return on;
}

static void reader(void *arg) {
    Read *r = arg;
    plat_thread_priority(PLAT_PRIO_BELOW_NORMAL);
    ModFileError err = {0};
    int ok = mod_file_know(r->f, r->path, wanted, r);
    if (!ok) err.archive = MOD_AR_OPEN;
    else ok = mod_file_read(r->f, r->has_top ? r->top : NULL, wanted, r, &err);
    if (ok) mod_file_twins(r->f, wanted, r);
    ModFile *look_at = NULL;
    plat_mutex_lock(&read_lock);
    if (r->serial == serial) {
        state = ok ? MOD_FILE_READ : err.layout == MOD_LAYOUT_SEVERAL ? MOD_FILE_READ_SEVERAL : MOD_FILE_READ_FAILED;
        was_read = r->f, r->f = NULL;
        read_err = err;
        memset(&tables, 0, sizeof tables);
        if (ok) looked_at = look_at = was_read, read_at = plat_now_ms();
        rt_log("mod files: %s: %s", was_read->row.id, ok ? "read" : mod_file_error_text(&err));
    }
    plat_mutex_unlock(&read_lock);
    if (look_at) {
        ModOldver o;
        mod_oldver_file(look_at, &o, wanted, r);
        plat_mutex_lock(&read_lock);
        if (looked_at == look_at) tables = o, looked_at = NULL;
        else r->f = look_at;
        plat_mutex_unlock(&read_lock);
    }
    if (r->f) mod_file_free(r->f), free(r->f);
    free(r);
}

void mod_file_list_drop(void) {
    plat_mutex_lock(&read_lock);
    serial++;
    state = MOD_FILE_READ_NONE;
    if (was_read && was_read != looked_at) mod_file_free(was_read), free(was_read);
    was_read = looked_at = NULL;
    plat_mutex_unlock(&read_lock);
}

void mod_file_list_read(const char *path, const char *top) {
    Read *r = calloc(1, sizeof *r);
    if (r) r->f = calloc(1, sizeof *r->f);
    if (r && r->f) {
        snprintf(r->path, sizeof r->path, "%s", path);
        if (top) snprintf(r->top, sizeof r->top, "%s", top), r->has_top = 1;   // before the drop: it may be one of the choices freed there
    }
    mod_file_list_drop();
    plat_mutex_lock(&read_lock);
    state = MOD_FILE_READING;
    if (r && r->f) r->serial = serial;
    if (!r || !r->f || !plat_thread_spawn(reader, r, "mod file read", 0)) {
        if (r) free(r->f);
        free(r);
        memset(&read_err, 0, sizeof read_err);
        read_err.archive = MOD_AR_MEMORY, state = MOD_FILE_READ_FAILED;
    }
    plat_mutex_unlock(&read_lock);
}

int mod_file_list_reading(const ModFile **f, ModFileError *err) {
    plat_mutex_lock(&read_lock);
    const int s = state == MOD_FILE_READ && looked_at && plat_now_ms() - read_at < TABLES_MS ? MOD_FILE_READING : state;
    if (f) *f = was_read;
    if (err) *err = read_err;
    plat_mutex_unlock(&read_lock);
    return s;
}

int mod_file_list_old_version(ModOldver *out) {
    plat_mutex_lock(&read_lock);
    *out = tables;
    const int known = !looked_at;
    plat_mutex_unlock(&read_lock);
    return known;
}

ModFile *mod_file_list_take(void) {
    ModFile *f = NULL;
    plat_mutex_lock(&read_lock);
    if (state == MOD_FILE_READ && looked_at) {   // a copy without the lists: those stay the reader's, which stops now
        if ((f = malloc(sizeof *f))) {
            *f = *was_read;
            memset(&f->list, 0, sizeof f->list), memset(&f->layout, 0, sizeof f->layout);
            memcpy(f->layout.top, was_read->layout.top, sizeof f->layout.top);
            was_read = looked_at = NULL, state = MOD_FILE_READ_NONE, serial++;
        }
    } else if (state == MOD_FILE_READ) {
        f = was_read, was_read = NULL, state = MOD_FILE_READ_NONE;
    }
    plat_mutex_unlock(&read_lock);
    if (f) mod_file_forget(f);
    return f;
}
