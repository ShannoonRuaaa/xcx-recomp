// See mod_language.h.
#include "mod_language.h"
#include <stdio.h>
#include <string.h>

#include "ov.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "ui_text.h"

static const char folders[MOD_LANGS][3] = {"us", "jp", "fr", "sp", "ge", "it", "cn", "tw", "kr"};

static int same(const char *a, const char *b, size_t n) {   // b lowercase
    for (size_t i = 0; i < n; i++)
        if ((a[i] >= 'A' && a[i] <= 'Z' ? a[i] + 32 : a[i]) != b[i]) return 0;
    return 1;
}

void mod_language_add(ModLanguages *l, const char *path) {
    if (!same(path, "romfs/bdat/", 11)) return;
    path += 11;
    const size_t n = strlen(path);
    if (n < 4 || path[2] != '/') return;
    for (int i = 0; i < MOD_LANGS; i++) {
        if (!same(path, folders[i], 2)) continue;
        // a table as JSON in the English folder stands in for the other languages (romfs_mods.c, lang_fallback_key)
        if (i == MOD_LANG_EN && n > 5 && same(path + n - 5, ".json", 5)) l->any = 1;
        else l->langs |= 1u << i;
    }
}

typedef struct { ModLanguages *l; char dir[4400]; char path[600]; } Walk;

// Everything below bdat/<folder>/: one file of a kind says all, but for the English one, where JSON tables and whole files differ.
static int file_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Walk *w = ctx;
    const size_t at = strlen(w->path), d = strlen(w->dir), n = strlen(name);
    if (at + n + 2 > sizeof w->path || d + n + 2 > sizeof w->dir) return 1;
    snprintf(w->path + at, sizeof w->path - at, "/%s", name);
    if (kind == PLAT_FS_FILE) {
        mod_language_add(w->l, w->path);
    } else if (kind == PLAT_FS_DIR) {
        snprintf(w->dir + d, sizeof w->dir - d, "/%s", name);
        plat_fs_list(w->dir, file_entry, w);
        w->dir[d] = 0;
    }
    const int done = w->l->any || (w->l->langs && !same(w->path, "romfs/bdat/us/", 14));
    w->path[at] = 0;
    return !done;
}

static int folder_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Walk *w = ctx;
    if (kind != PLAT_FS_DIR || strlen(name) != 2) return 1;
    const size_t d = strlen(w->dir);
    ModLanguages one = {0}, *all = w->l;
    if (d + 4 > sizeof w->dir) return 1;
    snprintf(w->dir + d, sizeof w->dir - d, "/%s", name);
    snprintf(w->path, sizeof w->path, "romfs/bdat/%s", name);
    w->l = &one;
    plat_fs_list(w->dir, file_entry, w);
    w->l = all, w->dir[d] = 0;
    all->langs |= one.langs, all->any |= one.any;
    return !all->any && !(all->langs & (all->langs - 1));
}

static int bdat_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Walk *w = ctx;
    if (kind != PLAT_FS_DIR || strlen(name) != 4 || !same(name, "bdat", 4)) return 1;
    const size_t d = strlen(w->dir);
    if (d + 6 > sizeof w->dir) return 1;
    snprintf(w->dir + d, sizeof w->dir - d, "/%s", name);
    plat_fs_list(w->dir, folder_entry, w);
    w->dir[d] = 0;
    return 1;
}

void mod_language_add_mod(ModLanguages *l, const char *id) {
    Walk w = {.l = l};
    const char *root = romfs_mods_dir();
    if (!root || !root[0] || snprintf(w.dir, sizeof w.dir, "%s/%s/romfs", root, id) >= (int)sizeof w.dir) return;
    plat_fs_list(w.dir, bdat_entry, &w);
}

// The bdat folder of the language the game shows its texts in (the system language of overrides.c).
static const char *game_folder(void) {
    static const char *const map[][2] = {{"ja", "jp"},      {"ko", "kr"}, {"zh-CN", "cn"}, {"zh-Hans", "cn"}, {"zh-TW", "tw"},
                                         {"zh-Hant", "tw"}, {"fr", "fr"}, {"fr-CA", "fr"}, {"de", "ge"},      {"it", "it"},
                                         {"es", "sp"},      {"es-419", "sp"}, {"nl", "sp"}, {"pt", "sp"}};
    const char *code = ov_language();
    for (size_t i = 0; code && i < sizeof map / sizeof *map; i++)
        if (!strcmp(code, map[i][0])) return map[i][1];
    return "us";
}

int mod_language_line(const ModLanguages *l, char *out, size_t cap) {
    if (cap) out[0] = 0;
    if (l->any || !l->langs || (l->langs & (l->langs - 1))) return 0;
    int i = 0;
    while (!(l->langs >> i & 1)) i++;
    if (!strcmp(folders[i], game_folder())) return 0;
    static const UiTextId names[MOD_LANGS] = {UI_CAT_LANG_EN, UI_CAT_LANG_JA, UI_CAT_LANG_FR, UI_CAT_LANG_ES, UI_CAT_LANG_DE,
                                              UI_CAT_LANG_IT, UI_CAT_LANG_ZH_HANS, UI_CAT_LANG_ZH_HANT, UI_CAT_LANG_KO};
    snprintf(out, cap, menu_text(UI_CAT_LANG_LINE), menu_text(names[i]));
    return 1;
}
