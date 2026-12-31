// The downloaded files of a mod with a page of its own: see mod_found.h.
#include "mod_found.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_files.h"
#include "platform/platform.h"
#include "romfs_mods.h"

void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#define LOOK_MS 3000    // between two looks
#define SHOWN_MS 1000   // not asked for this long: off the screen
#define SEEN 64         // files of a look that are remembered to the next

static PlatMutex lock = PLAT_MUTEX_INIT;
static PlatCond wake;
static int started, again, folder_set;
static char want[65], downloads[1024];
static uint64_t shown;
static ModFound last;        // of the last look
static unsigned last_gen;

// ---- one look (the worker's)

typedef struct { char path[1100]; uint64_t size; int64_t mtime; } Seen;
typedef struct {
    ModFound out;
    ModLibListed *listed;
    int n;
    const char *dir;
    int in_mods, first;      // first: the first look at this entry
    Seen now[SEEN], before[SEEN];
    int nnow, nbefore;
    int unsure;              // a file may still be on its way: look again soon
} Look;

static int going(uint64_t done, void *ctx) {   // another mod is on screen, or none
    (void)done;
    const Look *l = ctx;
    plat_mutex_lock(&lock);
    const int on = !strcmp(want, l->out.entry) && plat_now_ms() - shown < SHOWN_MS;
    plat_mutex_unlock(&lock);
    return on;
}

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

// Whether name is the file want, or a browser's second copy of it, "file (1).rar".
static int same_name(const char *name, const char *file) {
    if (!file[0]) return 0;
    char s[512];
    if (snprintf(s, sizeof s, "%s", name) >= (int)sizeof s) return 0;
    char *dot = strrchr(s, '.');
    if (dot && dot > s + 3 && dot[-1] == ')') {
        char *p = dot - 2;
        while (p > s && *p >= '0' && *p <= '9') p--;
        if (p < dot - 2 && *p == '(' && p > s + 1 && p[-1] == ' ') memmove(p - 1, dot, strlen(dot) + 1);
    }
    const char *a = s, *b = file;
    while (*a && lower(*a) == lower(*b)) a++, b++;
    return !*a && !*b;
}

static int entry_file(const char *name, int kind, uint64_t size, int64_t mtime, void *ctx) {
    Look *l = ctx;
    if (kind != PLAT_FS_FILE || !size) return 1;
    int fits = 0, named = 0;
    for (int i = 0; i < l->n; i++) fits |= l->listed[i].row.size == size, named |= same_name(name, l->listed[i].file);
    if (!fits && !named) return 1;
    Seen s;
    if (snprintf(s.path, sizeof s.path, "%s/%s", l->dir, name) >= (int)sizeof s.path) return 1;
    s.size = size, s.mtime = mtime;
    int still = 0;
    for (int i = 0; i < l->nbefore && !still; i++) still = l->before[i].size == size && l->before[i].mtime == mtime && !strcmp(l->before[i].path, s.path);
    if (l->nnow < SEEN) l->now[l->nnow++] = s;
    int is = 0;
    if (fits && (still || l->first)) {
        ModFile *f = malloc(sizeof *f);
        if (f && mod_file_know(f, s.path, going, l) && f->sha256[0])
            for (int i = 0; i < l->n; i++) {
                ModFoundFile *o = &l->out.file[i];
                if (strcmp(l->listed[i].sha256, f->sha256)) continue;
                is = 1;
                if (o->state == MOD_FOUND_HERE) break;   // Downloads comes before the mods folder
                o->state = MOD_FOUND_HERE, o->in_mods = l->in_mods;
                snprintf(o->path, sizeof o->path, "%s", s.path);
                snprintf(o->name, sizeof o->name, "%s", name);
            }
        free(f);
    }
    if (is) return 1;
    if (!still) return l->unsure = 1;   // it may still grow
    for (int i = 0; i < l->n; i++) {
        ModFoundFile *o = &l->out.file[i];
        if (o->state != MOD_FOUND_NOT || !same_name(name, l->listed[i].file)) continue;
        o->state = MOD_FOUND_OTHER, o->in_mods = l->in_mods;
        snprintf(o->name, sizeof o->name, "%s", name);
    }
    return 1;
}

// Looks for the files of l->out.entry; 0 when it was left early.
static int look(Look *l, const char *from) {
    l->n = modlib_listed(l->out.entry, 0, l->listed, MODLIB_LISTED);
    l->nnow = l->unsure = 0;
    l->out.n = l->n;
    memset(l->out.file, 0, sizeof l->out.file);
    for (int i = 0; i < l->n; i++) snprintf(l->out.file[i].id, sizeof l->out.file[i].id, "%s", l->listed[i].row.id);
    const char *const dirs[] = {from, romfs_mods_dir()};
    for (int i = 0; i < 2 && l->n; i++) {
        if (!dirs[i] || !dirs[i][0]) continue;
        l->dir = dirs[i], l->in_mods = i;
        plat_fs_list_stat(dirs[i], entry_file, l);
    }
    memcpy(l->before, l->now, sizeof l->before);
    l->nbefore = l->nnow, l->first = 0;
    return going(0, l);
}

static void worker(void *arg) {
    Look *l = arg;
    plat_thread_priority(PLAT_PRIO_BELOW_NORMAL);   // a large download takes a core for a while
    plat_mutex_lock(&lock);
    for (;;) {
        while (!want[0] || plat_now_ms() - shown >= SHOWN_MS) plat_cond_wait(&wake, &lock);
        again = 0;
        if (strcmp(l->out.entry, want)) {
            memcpy(l->out.entry, want, sizeof want);
            l->first = 1, l->nbefore = 0;
        }
        char from[sizeof downloads];
        memcpy(from, downloads, sizeof from);
        plat_mutex_unlock(&lock);
        const int whole = look(l, from);
        plat_mutex_lock(&lock);
        if (whole && !strcmp(want, l->out.entry) && memcmp(&last, &l->out, sizeof last)) {
            last = l->out;
            last_gen++;
            int here = 0;
            for (int i = 0; i < last.n; i++) here += last.file[i].state == MOD_FOUND_HERE;
            rt_log("mod files: %s: %d of %d downloaded", last.entry, here, last.n);
        }
        const uint64_t until = plat_now_ms() + (l->unsure ? LOOK_MS / 3 : LOOK_MS);
        for (uint64_t now_ms; !again && !strcmp(want, l->out.entry) && (now_ms = plat_now_ms()) < until;)
            plat_cond_wait_ms(&wake, &lock, (uint32_t)(until - now_ms) + 1);
    }
}

// ---- the menu's side

void mod_found_downloads(const char *folder) {
    plat_mutex_lock(&lock);
    snprintf(downloads, sizeof downloads, "%s", folder);
    folder_set = 1;
    plat_mutex_unlock(&lock);
}

int mod_found_folder(char *out, size_t cap) {
    char dir[sizeof downloads];
    plat_mutex_lock(&lock);
    const int asked = folder_set;
    plat_mutex_unlock(&lock);
    if (!asked && plat_downloads_dir(dir, sizeof dir)) mod_found_downloads(dir);
    plat_mutex_lock(&lock);
    const int fits = snprintf(out, cap, "%s", downloads) < (int)cap;
    plat_mutex_unlock(&lock);
    return fits && out[0];
}

void mod_found_show(const char *entry) {
    if (!started) {
        Look *l = calloc(1, sizeof *l);
        if (l) l->listed = calloc(MODLIB_LISTED, sizeof *l->listed);
        if (!l || !l->listed) {
            free(l);
            return;
        }
        char dir[sizeof downloads];
        mod_found_folder(dir, sizeof dir);
        plat_cond_init(&wake);
        started = plat_thread_spawn(worker, l, "mod files look", 0);
        if (!started) {
            free(l->listed), free(l);
            return;
        }
    }
    plat_mutex_lock(&lock);
    const uint64_t now = plat_now_ms();
    const int turn = strcmp(want, entry) || now - shown >= SHOWN_MS;   // it comes on screen
    shown = now;
    if (turn) {
        snprintf(want, sizeof want, "%s", entry);
        again = 1;
        plat_cond_signal(&wake);
    }
    plat_mutex_unlock(&lock);
}

void mod_found_again(void) {
    if (!started) return;
    plat_mutex_lock(&lock);
    again = 1;
    plat_cond_signal(&wake);
    plat_mutex_unlock(&lock);
}

const ModFound *mod_found(const char *entry, unsigned *gen) {
    static ModFound taken;
    static unsigned taken_gen;
    plat_mutex_lock(&lock);
    if (taken_gen != last_gen) taken = last, taken_gen = last_gen;
    plat_mutex_unlock(&lock);
    if (gen) *gen = taken_gen;
    return taken.n && !strcmp(taken.entry, entry) ? &taken : NULL;
}
