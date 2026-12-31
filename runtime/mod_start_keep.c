// A setup of the mods kept in one file: see mod_start_keep.h.
#include "mod_start_keep.h"

#include "platform/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEEP_FILES 1100            // two of each list and settings file of 256 mods, and some
#define KEEP_FILE_MAX (256 << 10)
#define KEEP_MAX (16 << 20)

int keep_add(Keep *k, const char *name, const char *text, size_t n) {
    if (k->n >= KEEP_FILES || strlen(name) >= sizeof k->f->name || strpbrk(name, "\r\n") || n > KEEP_FILE_MAX) return 0;
    KeepFile *f = (KeepFile *)realloc(k->f, (size_t)(k->n + 1) * sizeof *f);
    if (!f) return 0;
    k->f = f;
    f += k->n;
    memset(f, 0, sizeof *f);
    snprintf(f->name, sizeof f->name, "%s", name);
    if (text) {
        if (!(f->text = (char *)malloc(n + 1))) return 0;
        memcpy(f->text, text, n);
        f->text[n] = 0;
        f->n = n;
    }
    k->n++;
    return 1;
}

const KeepFile *keep_get(const Keep *k, const char *name) {
    for (int i = 0; i < k->n; i++)
        if (!strcmp(k->f[i].name, name)) return &k->f[i];
    return NULL;
}

int keep_set(Keep *k, const char *name, const char *text, size_t n) {
    KeepFile *f = (KeepFile *)keep_get(k, name);
    char *t = f && text && n <= KEEP_FILE_MAX ? (char *)malloc(n + 1) : NULL;
    if (!f || (text && !t)) return 0;
    if (t) memcpy(t, text, n), t[n] = 0;
    free(f->text);
    f->text = t, f->n = t ? n : 0;
    return 1;
}

void keep_drop(Keep *k, const char *name) {
    KeepFile *f = (KeepFile *)keep_get(k, name);
    if (!f) return;
    free(f->text);
    memmove(f, f + 1, (size_t)(k->f + k->n - (f + 1)) * sizeof *f);
    k->n--;
}

void keep_free(Keep *k) {
    for (int i = 0; i < k->n; i++) free(k->f[i].text);
    free(k->f);
    memset(k, 0, sizeof *k);
}

int keep_write(const char *path, const Keep *k) {
    size_t cap = 128, len = 0;
    for (int i = 0; i < k->n; i++) cap += k->f[i].n + sizeof k->f->name + 40;
    char *t = cap <= KEEP_MAX ? (char *)malloc(cap) : NULL;
    if (!t) return 0;
    len += (size_t)snprintf(t, cap, "xcx mod setup 1 %llu\n", (unsigned long long)k->stamp);
    for (int i = 0; i < k->n; i++) {
        const KeepFile *f = &k->f[i];
        len += (size_t)snprintf(t + len, cap - len, "file %d %s\n", f->text ? (int)f->n : -1, f->name);
        if (f->n) memcpy(t + len, f->text, f->n);
        len += f->n;
        t[len++] = '\n';
    }
    len += (size_t)snprintf(t + len, cap - len, "end %d\n", k->n);
    const int ok = plat_file_write_atomic(path, t, len);
    free(t);
    return ok;
}

int keep_read(const char *path, Keep *k) {
    memset(k, 0, sizeof *k);
    const int64_t size = plat_file_size(path);
    if (size <= 0 || size > KEEP_MAX) return 0;
    uint64_t n = 0;
    char *t = (char *)plat_file_read(path, &n), *p = t, *end = t + n;   // NUL after the bytes
    static const char head[] = "xcx mod setup 1 ";
    int ok = 0;
    if (t && !strncmp(p, head, sizeof head - 1)) {
        k->stamp = strtoull(p + sizeof head - 1, &p, 10);
        while (*p == '\n' && ++p < end) {
            if (!strncmp(p, "end ", 4)) {
                ok = strtol(p + 4, NULL, 10) == k->n;
                break;
            }
            if (strncmp(p, "file ", 5)) break;
            const long bytes = strtol(p + 5, &p, 10);
            char *line = strchr(p, '\n');
            if (*p != ' ' || !line || bytes < -1 || bytes > end - line - 1) break;
            *line = 0;
            if (!keep_add(k, p + 1, bytes < 0 ? NULL : line + 1, bytes < 0 ? 0 : (size_t)bytes)) break;
            p = line + 1 + (bytes < 0 ? 0 : bytes);
        }
    }
    free(t);
    if (!ok) keep_free(k);
    return ok;
}
