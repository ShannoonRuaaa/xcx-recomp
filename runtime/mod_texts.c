// Any mod's folder texts by name (mod_texts.h). Readers need no lock: a set is whole before it is shown and never changes. When the
// files are others (a mod was updated) a new set takes its place, and the old one stays in memory for who still reads it.
#include "mod_texts.h"
#include "folder_json.h"
#include "folder_text.h"
#include "host.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char folder[65];
    uint64_t files;   // a hash of what was read
    FolderTexts t;
} Set;
static Set *sets[MOD_TEXTS_MODS];
static int nsets;
static uint32_t version;
static PlatMutex lock;
enum { FILE_BYTES = 256 * 1024 };   // folder_text.c's limit

static int by_name(const void *a, const void *b) { return strcmp(((const FolderTextUse *)a)->name, ((const FolderTextUse *)b)->name); }

static uint64_t hash_files(const char *folder) {
    static const char *const files[] = {"en", "ja", "fr", "de", "it", "es", "ko", "zh-Hans", "zh-Hant", "words"};   // docs/mod-folders.md
    char path[PLAT_PATH_MAX];
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
        uint64_t n = 0;
        if (snprintf(path, sizeof path, "%s/%s/text/%s.json", romfs_mods_dir(), folder, files[i]) >= (int)sizeof path) continue;
        const int64_t have = plat_file_size(path);
        uint8_t *b = have > 0 && have <= FILE_BYTES ? plat_file_read(path, &n) : NULL;
        for (uint64_t k = 0; b && k < n; k++) h = (h ^ b[k]) * 1099511628211ull;
        h = (h ^ n) * 1099511628211ull;
        free(b);
    }
    return h;
}

static int read_names(const char *folder, FolderTextUse *use) {
    char path[PLAT_PATH_MAX], key[64];
    uint64_t size = 0;
    int n = 0, over = 0;
    if (snprintf(path, sizeof path, "%s/%s/text/en.json", romfs_mods_dir(), folder) >= (int)sizeof path) return 0;
    const int64_t have = plat_file_size(path);
    char *s = have > 0 && have <= FILE_BYTES ? (char *)plat_file_read(path, &size) : NULL;
    if (!s) return 0;
    FolderJson j = folder_json(s, (size_t)size);
    for (folder_json_open(&j, '{'); folder_json_member(&j, key, sizeof key);) {
        if (strcmp(key, "texts")) { folder_json_skip(&j); continue; }
        if (!folder_json_opens(&j, '{')) continue;
        while (folder_json_member(&j, key, sizeof key)) {
            folder_json_skip(&j);
            if (n == MOD_TEXTS_NAMES) over++;
            else if (key[0] && (use[n].name = strdup(key))) n++;
        }
    }
    folder_json_end(&j);
    if (over) rt_log("mod texts: %s: %d names left out: %d at most", folder, over, MOD_TEXTS_NAMES);
    free(s);
    qsort(use, (size_t)n, sizeof *use, by_name);
    return n;
}

static int find(const char *folder) {   // its place, -1 for none
    for (int i = __atomic_load_n(&nsets, __ATOMIC_ACQUIRE) - 1; i >= 0; i--)
        if (!strcmp(__atomic_load_n(&sets[i], __ATOMIC_ACQUIRE)->folder, folder)) return i;
    return -1;
}

int mod_texts_load(const char *folder) {
    plat_mutex_lock(&lock);
    const int at = find(folder);
    const uint64_t files = hash_files(folder);
    int n = at < 0 ? 0 : sets[at]->t.n;
    if (at < 0 && nsets == MOD_TEXTS_MODS) rt_log("mod texts: %s: no texts: %d folders at most until the next start", folder, MOD_TEXTS_MODS);
    else if (at < 0 || sets[at]->files != files) {
        FolderTextUse *use = calloc(MOD_TEXTS_NAMES, sizeof *use);
        Set *s = calloc(1, sizeof *s);
        if (use && s) {
            n = read_names(folder, use);
            snprintf(s->folder, sizeof s->folder, "%s", folder);
            s->files = files;
            s->t = (FolderTexts){s->folder, FOLDER_TEXT_GAME, use, n, NULL};
            if (n) folder_texts_load(&s->t);
            __atomic_store_n(&sets[at < 0 ? nsets : at], s, __ATOMIC_RELEASE);
            if (at < 0) __atomic_store_n(&nsets, nsets + 1, __ATOMIC_RELEASE);
            __atomic_fetch_add(&version, 1, __ATOMIC_RELEASE);
            rt_log("mod texts: %s: %d texts", folder, n);
        } else free(use), free(s);
    }
    plat_mutex_unlock(&lock);
    return n;
}

const char *mod_texts_get(const char *folder, const char *name) {
    const int at = find(folder);
    const Set *s = at < 0 ? NULL : __atomic_load_n(&sets[at], __ATOMIC_ACQUIRE);
    const FolderTextUse key = {name, NULL};
    const FolderTextUse *u = s && s->t.n ? bsearch(&key, s->t.use, (size_t)s->t.n, sizeof key, by_name) : NULL;
    const char *t = u ? folder_text(&s->t, (int)(u - s->t.use)) : NULL;
    return t && t != u->name ? t : NULL;   // the bare name stands for a text that can't be used
}

uint32_t mod_texts_version(void) { return __atomic_load_n(&version, __ATOMIC_ACQUIRE) + folder_texts_version(); }

const char *mod_texts_each(int i) {
    const int n = __atomic_load_n(&nsets, __ATOMIC_ACQUIRE);
    for (int k = 0; k < n; k++) {
        const Set *s = __atomic_load_n(&sets[k], __ATOMIC_ACQUIRE);
        if (i < s->t.n) return folder_text(&s->t, i);
        i -= s->t.n;
    }
    return NULL;
}
