// Snapshot of translated shader pairs from preparation or background work. The index and file
// belong to the process, like the translator identity. Positional reads let preparation and draws share it.
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform/platform.h"
#include "sha256.h"

#define SHADER_OUTPUT_FILE "shader-outputs.pack"
#define OUTPUT_LIMIT (16u << 20)

typedef struct {
    uint8_t key[32];
    uint64_t offset;
    uint32_t spv, json;
    uint8_t digest[32];
} ShaderOutput;
_Static_assert(sizeof(ShaderOutput) == 80, "shader output index record");

typedef struct { char magic[8]; uint32_t count, stride; } OutputHeader;

typedef struct {
    PlatFile *file;
    ShaderOutput *entries;
    uint32_t count;
} ShaderOutputs;

static int output_compare(const void *key, const void *entry) {
    return memcmp(key, ((const ShaderOutput *)entry)->key, 32);
}

// Called once, before any shader lookup. A missing or damaged snapshot leaves the loose cache in use.
static void outputs_open(ShaderOutputs *out, const char *path) {
    PlatFile *f = plat_file_open_shared(path);
    if (!f) return;
    PlatFileId id;
    OutputHeader h;
    ShaderOutput *entries = NULL;
    if (!plat_file_id(f, &id) || plat_file_pread(f, &h, sizeof h, 0) != sizeof h ||
        memcmp(h.magic, "XCXOUT01", 8) || !h.count || h.count > 524288 || h.stride != sizeof *entries) goto bad;
    uint32_t bytes = h.count * sizeof *entries;
    uint64_t next = sizeof h + bytes;
    if (next > id.size || !(entries = malloc(bytes)) || plat_file_pread(f, entries, bytes, sizeof h) != bytes) goto bad;
    for (uint32_t i = 0; i < h.count; i++) {
        const ShaderOutput *e = entries + i;
        if ((i && memcmp(e[-1].key, e->key, 32) >= 0) || e->offset != next || e->spv < 20 || e->spv % 4 ||
            !e->json || e->spv > OUTPUT_LIMIT || e->json > OUTPUT_LIMIT - e->spv) goto bad;
        next += e->spv + e->json;
    }
    if (next != id.size) goto bad;
    *out = (ShaderOutputs){f, entries, h.count};
    return;
bad:
    free(entries);
    plat_file_close(f);
}

static void output_digest(const ShaderOutput *e, const uint8_t *pair, uint8_t digest[32]) {
    // Cover the key and lengths too. A corrupted index must not substitute another valid program.
    Sha256 hash;
    sha256_init(&hash);
    sha256_update(&hash, e, offsetof(ShaderOutput, digest));
    sha256_update(&hash, pair, e->spv + e->json);
    sha256_final(&hash, digest);
}

static int output_fetch(const ShaderOutputs *out, const ShaderOutput *e, uint8_t *pair) {
    uint32_t bytes = e->spv + e->json;
    if (plat_file_pread(out->file, pair, bytes, e->offset) != bytes) return 0;
    uint8_t digest[32];
    output_digest(e, pair, digest);
    return !memcmp(digest, e->digest, sizeof digest);
}

static int output_lookup(ShaderOutputs *out, const uint8_t key[32], uint8_t **spv, uint64_t *spv_size,
                        uint8_t **json, uint64_t *json_size) {
    if (!out->count) return 0;
    const ShaderOutput *e = bsearch(key, out->entries, out->count, sizeof *e, output_compare);
    if (!e) return 0;
    uint8_t *pair = malloc(e->spv + e->json);
    if (!pair) return 0;
    int ok = output_fetch(out, e, pair);
    if (!ok) return free(pair), 0;
    uint8_t *text = malloc(e->json + 1);
    if (!text) return free(pair), 0;
    memcpy(text, pair + e->spv, e->json);
    text[e->json] = 0;
    uint8_t *code = realloc(pair, e->spv);
    *spv = code ? code : pair;
    *spv_size = e->spv;
    *json = text;
    *json_size = e->json;
    return 1;
}

// A draw can use the loose files during publication instead of waiting on a rename or a disk flush.
static PlatMutex output_lock = PLAT_MUTEX_INIT;
static int outputs_read(ShaderOutputs *out, const uint8_t key[32], uint8_t **spv, uint64_t *spv_size,
                        uint8_t **json, uint64_t *json_size) {
    if (!plat_mutex_trylock_shared(&output_lock)) return 0;
    int ok = output_lookup(out, key, spv, spv_size, json, json_size);
    plat_mutex_unlock_shared(&output_lock);
    return ok;
}

static void key_hex(const uint8_t key[32], char out[65]) {
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) out[i * 2] = hex[key[i] >> 4], out[i * 2 + 1] = hex[key[i] & 15];
    out[64] = 0;
}

// Collect sizes from the directory listing, ignoring links and incomplete pairs. No file opens until
// the index fits. Shader keys include the translator identity and all translation inputs.
typedef struct {
    const char *dir;
    ShaderOutput *items;
    uint32_t n, cap;
    int failed;
} OutputList;

static int output_list(const char *name, int kind, uint64_t size, int64_t mtime, void *ctx) {
    OutputList *l = ctx;
    // A quit can interrupt the detached writer. Leave other live writers and unrelated files alone.
    unsigned pid, tid;
    int end = 0;
    if (kind == PLAT_FS_FILE && !strncmp(name, SHADER_OUTPUT_FILE ".", sizeof SHADER_OUTPUT_FILE) &&
        sscanf(name, SHADER_OUTPUT_FILE ".%u.%u.tmp%n", &pid, &tid, &end) == 2 && end && !name[end] && pid &&
        plat_wait_process_exit(pid, 0)) {
        char tmp[1200];
        snprintf(tmp, sizeof tmp, "%s/" SHADER_OUTPUT_FILE ".%u.%u.tmp", l->dir, pid, tid);
        if (!strcmp(tmp + strlen(l->dir) + 1, name)) plat_file_delete(tmp);
    }
    if (kind != PLAT_FS_FILE || !size || size > OUTPUT_LIMIT || strlen(name) < 68) return 1;
    int code = !strcmp(name + 64, ".spv");
    if (code ? size < 20 || size % 4 : strcmp(name + 64, ".res.json")) return 1;
    ShaderOutput e = {0};
    for (int i = 0; i < 64; i++) {
        const char *digits = "0123456789abcdef", *p = strchr(digits, name[i]);
        if (!p) return 1;
        e.key[i / 2] = (uint8_t)(e.key[i / 2] * 16 + (p - digits));
    }
    if (code) e.spv = (uint32_t)size;
    else e.json = (uint32_t)size;
    if (l->n == l->cap) {
        uint32_t cap = l->cap ? 2 * l->cap : 1024;
        ShaderOutput *v = cap <= 2 * 524288 ? realloc(l->items, cap * sizeof *v) : NULL;
        if (!v) return l->failed = 1, 0;
        l->items = v, l->cap = cap;
    }
    l->items[l->n++] = e;
    return 1;
}

typedef struct {
    const char *dir;
    const ShaderOutputs *old;
    PlatFile *dst;
    ShaderOutput *entries;
    int32_t count;
    int background;
    volatile int32_t next, failed;
} OutputWriter;

// Each key names immutable translator output. Reuse verified pairs instead of reopening thousands of
// loose files to add a few new shaders. A damaged entry is recovered from the original files.
static int output_copy(OutputWriter *w, ShaderOutput *e, uint8_t *pair) {
    const ShaderOutputs *old = w->old;
    const ShaderOutput *prev = old->count ? bsearch(e->key, old->entries, old->count, sizeof *prev, output_compare) : NULL;
    if (prev && prev->spv == e->spv && prev->json == e->json && output_fetch(old, prev, pair)) return 1;
    char hex[65], path[1152];
    key_hex(e->key, hex);
    for (int part = 0; part < 2; part++) {
        snprintf(path, sizeof path, "%s/%s%s", w->dir, hex, part ? ".res.json" : ".spv");
        PlatFile *src = plat_file_open_shared(path);
        PlatFileId id;
        uint32_t n = part ? e->json : e->spv;
        int ok = src && plat_file_id(src, &id) && id.size == n &&
                 plat_file_pread(src, pair + (part ? e->spv : 0), n, 0) == n;
        if (src) plat_file_close(src);
        if (!ok) return 0;
    }
    return 1;
}

static void output_worker(void *arg) {
    OutputWriter *w = arg;
    while (!w->failed) {
        int32_t i = plat_inc32(&w->next) - 1;
        if (i >= w->count) break;
        // Low CPU priority alone still lets a steady stream of file opens compete with draws.
        // Yield between small groups in play. Command-line preparation can use the full drive.
        if (w->background && i && i % 4 == 0) plat_sleep_ms(8);
        ShaderOutput *e = w->entries + i;
        uint32_t bytes = e->spv + e->json;
        uint8_t *pair = malloc(bytes);
        int ok = pair && output_copy(w, e, pair);
        if (ok) {
            output_digest(e, pair, e->digest);
            ok = plat_file_pwrite(w->dst, pair, bytes, e->offset) == bytes;
        }
        free(pair);
        if (!ok) plat_xchg32(&w->failed, 1);
    }
}

// Publish only a complete snapshot. Keep the loose cache usable on a full disk, a concurrent sweep or
// an interrupted write. Count complete new keys across sessions, including files never loaded this run.
#define OUTPUT_BATCH 256
static int outputs_pack(const char *dir, ShaderOutputs *previous, int background) {
    char path[1152], tmp[1200];
    if (strlen(dir) >= 1024) return -1;
    snprintf(path, sizeof path, "%s/" SHADER_OUTPUT_FILE, dir);
    int kind = plat_fs_kind(path);
    if (kind != PLAT_FS_MISSING) {
        if (kind != PLAT_FS_FILE) return -1;
        char magic[8];
        PlatFile *old = plat_file_open_shared(path);
        if (!old) return -1;
        int own = plat_file_pread(old, magic, 8, 0) == 8 && !memcmp(magic, "XCXOUT01", 8);
        plat_file_close(old);
        if (!own) return -1;
    }
    OutputList l = {.dir = dir};
    if (plat_fs_list_stat(dir, output_list, &l) != PLAT_FS_OK || l.failed) return free(l.items), -1;
    if (!l.n) return free(l.items), 0;
    qsort(l.items, l.n, sizeof *l.items, output_compare);
    uint32_t n = 0;
    for (uint32_t i = 1; i < l.n; i++) {
        ShaderOutput a = l.items[i - 1], b = l.items[i];
        if (memcmp(a.key, b.key, 32)) continue;
        a.spv += b.spv;
        a.json += b.json;
        if (a.spv && a.json && a.spv + a.json <= OUTPUT_LIMIT) l.items[n++] = a;
    }
    if (!n) return free(l.items), 0;
    if (background && previous->count) {
        uint32_t added = 0;
        for (uint32_t i = 0; i < n && added < OUTPUT_BATCH; i++)
            if (!bsearch(l.items[i].key, previous->entries, previous->count, sizeof *l.items, output_compare))
                added++;
        if (added < OUTPUT_BATCH) return free(l.items), 0;
    }
    OutputHeader h = {"XCXOUT01", n, sizeof *l.items};
    uint32_t bytes = n * sizeof *l.items;
    uint64_t pos = sizeof h + bytes;
    snprintf(tmp, sizeof tmp, "%s.%u.%u.tmp", path, plat_process_id(), plat_thread_id());
    PlatFile *dst = plat_fs_create(tmp, NULL);
    if (!dst) return free(l.items), -1;
    for (uint32_t i = 0; i < n; i++) {
        ShaderOutput *e = l.items + i;
        e->offset = pos;
        pos += e->spv + e->json;
    }
    // Allocate the final length once. Workers write disjoint ranges, leaving the header until last.
    OutputWriter w = {dir, previous, dst, l.items, (int32_t)n, background, 0, 0};
    if (plat_file_set_size(dst, pos) == PLAT_FS_OK) {
        PlatThread *workers[5];
        int count = 0;
        uint32_t limit = plat_cpu_count();
        while (!background && n >= 128 && count < 5 && count + 1u < limit) {
            PlatThread *t = plat_thread_new_ex(output_worker, &w, "shader pack", PLAT_STACK_MIN);
            if (!t) break;
            workers[count++] = t;
        }
        output_worker(&w);
        while (count) plat_thread_join(workers[--count]);
    } else w.failed = 1;
    int ok = !w.failed && plat_file_pwrite(dst, &h, sizeof h, 0) == sizeof h &&
         plat_file_pwrite(dst, l.items, bytes, sizeof h) == bytes && plat_file_fsync(dst);
    free(l.items);
    plat_file_close(dst);
    if (!ok) return plat_file_delete(tmp), -1;
    // Windows can refuse replacement with an open reader. Close it only once the new pack is durable.
    // Reopen the previous version if publication fails. No other writer runs in this process.
    plat_mutex_lock(&output_lock);
    if (previous->file) plat_file_close(previous->file);
    free(previous->entries);
    *previous = (ShaderOutputs){0};
    ok = kind == PLAT_FS_MISSING ? plat_fs_rename(tmp, path, 1) == PLAT_FS_OK : plat_file_replace(tmp, path);
    outputs_open(previous, path);
    plat_mutex_unlock(&output_lock);
    if (!ok) plat_file_delete(tmp);
    return ok ? (int)n : -1;
}
