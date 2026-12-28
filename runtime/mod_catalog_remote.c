// The library's pictures of its mods (mod_catalog_remote.h).
#include "mod_catalog_remote.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_catalog.h"
#include "mod_fetch.h"
#include "platform/platform.h"
#include "sha256.h"

typedef struct {
    char id[CAT_ID];
    ModLibPicture cover;
    ModLibPicture gallery[CAT_SHOTS];
    int count;
} Entry;

static Entry *g_e;              // CAT_MODS_MAX entries, made on first use (about 1.5 MB; only rows with the index's pictures use it)
static int g_n;
static PlatMutex g_lock = PLAT_MUTEX_INIT;   // the source's thread writes, the menu thread reads

void cat_remote_set(const char *id, const ModLibPicture *cover, const ModLibPicture *gallery, int gallery_count) {
    if (!id || !*id || ((!cover || !cover->url[0]) && gallery_count <= 0)) return;   // nothing to fetch: no entry
    plat_mutex_lock(&g_lock);
    if (!g_e) g_e = (Entry *)calloc(CAT_MODS_MAX, sizeof *g_e);
    Entry *e = NULL;
    for (int i = 0; g_e && i < g_n && !e; i++)
        if (!strcmp(g_e[i].id, id)) e = &g_e[i];
    if (!e && g_e && g_n < CAT_MODS_MAX) e = &g_e[g_n++];
    if (e) {
        memset(e, 0, sizeof *e);
        snprintf(e->id, sizeof e->id, "%s", id);
        if (cover) e->cover = *cover;
        for (int i = 0; i < gallery_count && e->count < CAT_SHOTS; i++)
            e->gallery[e->count++] = gallery[i];
    }
    plat_mutex_unlock(&g_lock);
}

// The cache folder beside xcx.exe, made when missing.
static int cache_dir(char *out, size_t cap) {
    if (!plat_exe_path(out, cap)) return 0;
    char *s = strrchr(out, '/'), *b = strrchr(out, '\\');
    if (b && (!s || b > s)) s = b;
    if (!s) return 0;
    *s = 0;
    const size_t n = strlen(out);
    if (snprintf(out + n, cap - n, "/catalog-cache") >= (int)(cap - n)) return 0;
    if (!plat_dir_exists(out)) plat_fs_mkdir(out);
    return 1;
}

int cat_remote_path(const char *id, const char *rel, char *out, size_t cap) {
    if (out && cap) out[0] = 0;
    if (!id || !rel || !out || !cap) return 0;
    int which = -1;   // -1 the cover, 0.. the gallery
    if (strcmp(rel, CAT_REMOTE_COVER)) {
        int k = 0;
        if (sscanf(rel, "remote-%d.jpg", &k) != 1 || k < 1 || k > CAT_SHOTS) return 0;
        which = k - 1;
    }
    ModLibPicture pic = {0};
    plat_mutex_lock(&g_lock);
    for (int i = 0; g_e && i < g_n; i++)
        if (!strcmp(g_e[i].id, id)) {
            if (which < 0) pic = g_e[i].cover;
            else if (which < g_e[i].count) pic = g_e[i].gallery[which];
            break;
        }
    plat_mutex_unlock(&g_lock);
    char dir[PLAT_PATH_MAX];
    if (!pic.url[0] || !cache_dir(dir, sizeof dir)) return 0;
    uint64_t h = 1469598103934665603ull;   // FNV-1a of the URL: one file per picture, shared by entries that share it
    for (const char *p = pic.url; *p; p++) h = (h ^ (uint8_t)*p) * 1099511628211ull;
    return snprintf(out, cap, "%s%s/%016llx.img|%llu|%s|%s", CAT_FETCH_PREFIX, dir, (unsigned long long)h,
                    (unsigned long long)pic.size, pic.sha256, pic.url) < (int)cap;
}

int cat_remote_split(const char *path, char *buf, size_t cap, ModLibPicture *pic) {
    const size_t k = strlen(CAT_FETCH_PREFIX);
    if (!path || strncmp(path, CAT_FETCH_PREFIX, k) || snprintf(buf, cap, "%s", path + k) >= (int)cap) return 0;
    char *size = strchr(buf, '|'), *sha = size ? strchr(size + 1, '|') : NULL, *url = sha ? strchr(sha + 1, '|') : NULL;
    if (!url) return 0;
    *size++ = 0, *sha++ = 0, *url++ = 0;
    memset(pic, 0, sizeof *pic);
    pic->size = strtoull(size, NULL, 10);
    snprintf(pic->sha256, sizeof pic->sha256, "%s", sha);
    snprintf(pic->url, sizeof pic->url, "%s", url);
    return 1;
}

// Whether file is the picture: its size first, so another file is not read for nothing.
static int is_picture(const char *file, const ModLibPicture *pic) {
    if (plat_file_size(file) != (int64_t)pic->size) return 0;
    uint64_t n = 0;
    uint8_t *data = (uint8_t *)plat_file_read(file, &n), d[32];
    if (!data) return 0;
    sha256(data, (size_t)n, d);
    free(data);
    char hex[65];
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    return n == pic->size && !strcmp(hex, pic->sha256);
}

// ---- the folder's size
uint64_t cat_remote_cache_max = 256u << 20;
typedef struct { char name[32]; uint64_t size; int64_t time; } Cached;
typedef struct { Cached *v; int n, cap; uint64_t total; } Cache;

// "<16 hex digits>.img", or its ".part" that a crash left: the only names the cache gives.
static int cache_name(const char *s) {
    if (strspn(s, "0123456789abcdef") != 16) return 0;
    return !strcmp(s + 16, ".img") || !strcmp(s + 16, ".img.part");
}

static int cached(const char *name, int kind, uint64_t size, int64_t time, void *ctx) {
    Cache *c = (Cache *)ctx;
    if (kind != PLAT_FS_FILE || !cache_name(name)) return 1;
    if (c->n == c->cap) {
        Cached *v = (Cached *)realloc(c->v, (size_t)(c->cap + 256) * sizeof *v);
        if (!v) return 0;
        c->v = v, c->cap += 256;
    }
    Cached *e = &c->v[c->n++];
    snprintf(e->name, sizeof e->name, "%s", name);
    e->size = size, e->time = time;
    c->total += size;
    return 1;
}

static int older(const void *a, const void *b) {
    const Cached *x = (const Cached *)a, *y = (const Cached *)b;
    return x->time != y->time ? x->time < y->time ? -1 : 1 : strcmp(x->name, y->name);
}

// Holds the folder of file, which was just fetched and stays, to cat_remote_cache_max.
static void trim(const char *file) {
    char path[PLAT_PATH_MAX];
    snprintf(path, sizeof path, "%s", file);
    char *s = strrchr(path, '/'), *b = strrchr(path, '\\');
    if (b && (!s || b > s)) s = b;
    if (!s) return;
    *s = 0;
    const char *keep = file + (s - path) + 1;
    Cache c = {0};
    plat_fs_list_stat(path, cached, &c);
    if (c.total > cat_remote_cache_max) {
        qsort(c.v, (size_t)c.n, sizeof *c.v, older);
        const size_t at = strlen(path);
        for (int i = 0; i < c.n && c.total > cat_remote_cache_max; i++) {
            if (!strcmp(c.v[i].name, keep) || snprintf(path + at, sizeof path - at, "/%s", c.v[i].name) >= (int)(sizeof path - at)) continue;
            if (plat_fs_unlink(path) == PLAT_FS_OK) c.total -= c.v[i].size;
        }
    }
    free(c.v);
}

const char *cat_remote_fetch(const char *file, const ModLibPicture *pic, uint64_t max, const volatile int *stop) {
    if (pic->size > max) return "it is larger than the catalog shows";
    if (is_picture(file, pic)) return NULL;
    char part[PLAT_PATH_MAX];
    if (snprintf(part, sizeof part, "%s.part", file) >= (int)sizeof part) return "its path is too long";
    FetchJob job = {.stop = stop};
    const char *why = mod_fetch_ex(pic->url, part, pic->size, NULL, NULL, &job);
    if (!why && !is_picture(part, pic)) why = "it is not the file the library lists: size or SHA-256 differ";
    if (!why && plat_fs_replace(part, file) != PLAT_FS_OK) why = "it could not be saved";
    if (why) plat_fs_unlink(part);
    else trim(file);
    return why;
}
