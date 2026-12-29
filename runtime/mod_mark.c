// The mark of a mod's folder: see mod_mark.h. What says nothing about what the mod does is left out: library.ini (the mod managers'
// own notes: where the mod came from) and what editors, git and Explorer leave there. A link inside the folder counts as a name; what
// it leads to is not looked at.
#include "mod_mark.h"

#include "platform/platform.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#define MARK_DEPTH 16
typedef struct {
    char path[4400];
    size_t root, len;   // the mod's folder's length, and the current one's
    int depth, bad;
    uint64_t sum;       // over the files, in any order
} MarkWalk;
static uint64_t mark_mix(uint64_t h, const void *p, size_t n) {   // FNV-1a
    for (size_t i = 0; i < n; i++) h = (h ^ ((const unsigned char *)p)[i]) * 1099511628211ull;
    return h;
}
static int mark_entry(const char *name, int kind, uint64_t size, int64_t mtime, void *ctx) {
    MarkWalk *w = (MarkWalk *)ctx;
    if (name[0] == '.' || !strcasecmp(name, "Thumbs.db") || !strcasecmp(name, "desktop.ini") ||
        (!w->depth && !strcasecmp(name, "library.ini")))
        return 1;
    const size_t len = w->len, n = strlen(name);
    if (len + n + 2 > sizeof w->path || w->depth >= MARK_DEPTH) return w->bad = 1, 0;
    w->path[len] = '/';
    memcpy(w->path + len + 1, name, n + 1);
    if (kind == PLAT_FS_DIR) {
        w->len = len + 1 + n, w->depth++;
        if (plat_fs_list_stat(w->path, mark_entry, w) != PLAT_FS_OK) w->bad = 1;
        w->len = len, w->depth--;
    } else {
        uint64_t h = mark_mix(1469598103934665603ull, w->path + w->root, len + 1 + n - w->root);
        const int64_t about[3] = {kind, (int64_t)size, mtime};
        w->sum += mark_mix(h, about, sizeof about);
    }
    w->path[len] = 0;
    return !w->bad;
}

uint64_t mod_mark(const char *parent, const char *id) {
    if (!id[0] || id[0] == '.' || strpbrk(id, "/\\")) return 0;
    MarkWalk w = {0};
    const int n = snprintf(w.path, sizeof w.path, "%s/%s", parent, id);
    if (n < 0 || n >= (int)sizeof w.path) return 0;
    w.root = w.len = (size_t)n;
    if (plat_fs_list_stat(w.path, mark_entry, &w) != PLAT_FS_OK || w.bad) return 0;
    return w.sum ? w.sum : 1;
}
