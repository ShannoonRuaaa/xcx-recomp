// All or nothing (docs/mod-all-or-nothing.md).
//
// A mod is several files that only make sense together. When a game update changes one of the files it patches, the
// merge and the file patches leave that one change out and use the rest, each with a line in the log: a mod that hides
// a scene in one file and restores another in a second could end up with one half only. A mod whose mod.json says
// "all_or_nothing": true is therefore checked before it is let in, with the same code that uses its files later:
// - a file patch (<path>.xpatch): the game's copy is read and the patch put on it (file_patch_apply), as at its open;
// - the data tables a mod changes (bdat/<file>.bdat whole, bdat/<file>/<table>.json): merged with the game's copy
//   in memory (bdat_merge_check, the merge the game's open would make, with only this mod); a change it would leave
//   out refuses the mod, a name its mod.json doesn't declare too. While a name it declares has no number yet (a row
//   named without an id gets one at the first table open, once its table's end is known; a mod turned on while the
//   game runs gets its numbers at the next start), what the merge leaves out may be for that alone: the mod is let in
//   then, and judged at a later look. A mod left out keeps its numbers (romfs_mods_numbered);
// - placement records (gimmick/<zone>/arrangement_<x>/<any>.json): read and put on the game's copy
//   (bdat_gimk_records_json, bdat_gimk_apply), as the combine does;
// - the region raster and its paint files: merged as a data table is (bdat_merge_check).
// Whole copies of other files always fit. The mod is checked against the game's own files only: a mod that changes what
// another mod adds can't be all or nothing (docs/mod-all-or-nothing.md). A file that can't be looked at for a reason of
// the game's (out of memory, the game's copy can't be read) lets the mod in, with a line in the log: the merge at the
// file's open then says what it does. One refusal leaves the whole mod out for this start, as runtime/romfs_mods.c does
// for a requires that is unmet: none of its files are served, and its features read as off (the mod state lists only
// the mods that are let in). The switch stays on: the build that fits it again uses it with no clicks.
//
// "game_versions" names the game builds a mod is made for; on another one the mod is left out without looking at its
// files, so the line says the plainer reason.
//
// Changes that two mods make to the same value are settled by priority as for any mod: all or nothing is about the
// game's files, not about other mods.
#include "mod_whole.h"
#include "dev_warp.h"
#include "avatar_beard.h"
#include "avatar_hair.h"
#include "bdat_merge.h"
#include "builtin_mods.h"
#include "file_patch.h"
#include "fs.h"
#include "host.h"
#include "mod_ids.h"
#include "mod_rules.h"
#include "mod_menu.h"
#include "mod_state.h"
#include "mod_variants.h"
#include "platform/platform.h"
#include "rom_archive.h"
#include "romfs_mods.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const char rt_game_name[];   // the build's game version: "2.0.0" (tools/build_game.py)

// "" for a build that doesn't know (a test build): game_versions is then not looked at, since no answer would be right
const char *mod_whole_game_version(void) { return rt_game_name; }

static int ends(const char *s, const char *tail) {
    size_t n = strlen(s), t = strlen(tail);
    return n >= t && !strcmp(s + n - t, tail);
}

// ---- the mod's files

// key: its place in romfs/, lower case; host: its path; own: walked in this folder (0: romfs/'s, under a variant)
typedef struct { char *key, *host; int own; } Entry;
typedef struct {
    char host[4096], key[1024];   // as the file map's walk (runtime/romfs_mods.c): a path it serves is looked at
    size_t hlen, klen;
    Entry *v;
    int n, cap, oom, long_paths;
    uint64_t sig;   // the files' names, sizes and dates: a verdict is kept while they stay the same
} Walk;

static uint64_t fnv(uint64_t h, const void *p, size_t n) {
    const uint8_t *b = p;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

static int entry(const char *name, int kind, uint64_t size, int64_t mtime_ns, void *ctx) {
    Walk *w = ctx;
    size_t n = strlen(name), hl = w->hlen, kl = w->klen;
    if (!n || !strcmp(name, ".") || !strcmp(name, "..")) return 1;
    if (hl + n + 2 >= sizeof w->host || kl + n + 2 >= sizeof w->key) {
        w->long_paths++;   // the file map can't serve it either
        return 1;
    }
    w->host[hl] = '/';
    memcpy(w->host + hl + 1, name, n + 1);
    if (kl) w->key[kl] = '/';
    char *k = w->key + (kl ? kl + 1 : 0);
    for (size_t i = 0; i <= n; i++) k[i] = (char)tolower((unsigned char)name[i]);
    w->hlen = hl + 1 + n;
    w->klen = (kl ? kl + 1 : 0) + n;
    if (kind == PLAT_FS_DIR) {
        plat_fs_list_stat(w->host, entry, w);
    } else if (kind == PLAT_FS_FILE) {
        w->sig = fnv(fnv(fnv(w->sig, w->key, w->klen + 1), &size, sizeof size), &mtime_ns, sizeof mtime_ns);
        if (w->n == w->cap) {
            int cap = w->cap ? w->cap * 2 : 64;
            Entry *v = realloc(w->v, sizeof *v * (size_t)cap);
            if (!v) {
                w->oom = 1;
                goto out;
            }
            w->v = v;
            w->cap = cap;
        }
        Entry e = {strdup(w->key), strdup(w->host), 1};
        if (!e.key || !e.host) {
            free(e.key);
            free(e.host);
            w->oom = 1;
        } else {
            w->v[w->n++] = e;
        }
    }
out:
    w->hlen = hl;
    w->klen = kl;
    w->host[hl] = 0;
    w->key[kl] = 0;
    return 1;
}

static int by_key(const void *a, const void *b) { return strcmp(((const Entry *)a)->key, ((const Entry *)b)->key); }

// ---- what doesn't fit

typedef struct {
    int bad, later, unsure;   // later: the archive isn't mounted; unsure: a file couldn't be looked at (unsure_why)
    int short_of_numbers;     // a name the mod declares has no number yet: a merge's refusal can't be told from that
    char first[1024], why[400];   // the first file that doesn't fit by name, so the line doesn't depend on the order
    char unsure_why[400];
    const char *pass;             // the variant(s) whose files are looked at (over romfs/), NULL for romfs/ alone
    char first_pass[MOD_MANIFEST_VARIANTS * (MOD_VARIANT_PATH + 2)];   // first's
} Verdict;

static void cant_tell(Verdict *v, const char *file, const char *why) {
    if (!v->unsure++) snprintf(v->unsure_why, sizeof v->unsure_why, "romfs/%s: %s", file, why);
}

static void refuse(Verdict *v, const char *file, const char *why) {
    if (!v->bad++ || strcmp(file, v->first) < 0) {
        snprintf(v->first, sizeof v->first, "%s", file);
        snprintf(v->why, sizeof v->why, "%s", why);
        snprintf(v->first_pass, sizeof v->first_pass, "%s", v->pass ? v->pass : "");
    }
}

// A file patch, as file_patch_serve puts it on at the file's open.
static void check_patch(Verdict *v, const Entry *e) {
    size_t n = strlen(e->key) - (sizeof FILE_PATCH_EXT - 1);
    char key[1024];
    snprintf(key, sizeof key, "%.*s", (int)n, e->key);
    if (ends(key, ".bdat")) {   // never used: a data table is merged (romfs_mods.c's rebuild says so)
        refuse(v, e->key, "a file patch of a data table, which is merged from JSON tables instead");
        return;
    }
    uint64_t pn = 0;
    uint8_t *patch = plat_file_read(e->host, &pn);
    size_t sn = 0, rn = 0;
    int absent = 0;
    uint8_t *src = patch ? rom_archive_find(key, &sn, &absent) : NULL;
    char why[300] = "";
    if (!patch) {
        refuse(v, e->key, "the patch can't be read, or is empty");
    } else if (!src && absent) {
        refuse(v, e->key, "this game version has no such file");
    } else if (!src) {
        cant_tell(v, e->key, "the game's copy can't be read");   // mounted (look_files): a read that failed
    } else {
        uint8_t *res = file_patch_apply(patch, (size_t)pn, src, sn, &rn, why, sizeof why);
        if (!res) refuse(v, e->key, why);
        free(res);
    }
    free(src);
    free(patch);
}

// A data table file (or the raster) key, with the mod's whole copy full (or NULL) and its JSON tables json[0..nj).
static void check_table(Verdict *v, const char *mount, const char *id, const char *key, const char *full,
                        const char *const *json, int nj, const char *shown) {
    BdatModFiles m = {id, full, json, nj, 0};
    char why[600];
    int r = bdat_merge_check(mount, key, &m, why, sizeof why);
    // -2: another merge is running (the Mods tab's merge ahead, which doesn't change tables before a restart): told at
    // a later look, never waited for
    if (r < 0) cant_tell(v, shown, why);
    else if (!r && v->short_of_numbers) cant_tell(v, shown, "a name of the mod's has no number yet");
    else if (!r) refuse(v, shown, why);
}

// The records files of one placement file (gimmick/<zone>/arrangement_<x>.gimk), put on the game's copy as the
// combine does. A file the game doesn't have (a mod zone's) has nothing of the game's to miss.
static void check_records(Verdict *v, const char *mount, const char *id, const char *key, const Entry *json, int nj) {
    size_t gn = 0;
    char why[300] = "";
    uint8_t *game = bdat_game_copy(mount, key, &gn, why, sizeof why);
    if (!game) {
        if (strncmp(why, BDAT_GAME_NO, sizeof BDAT_GAME_NO - 1)) cant_tell(v, key, why);
        return;
    }
    BdatGimkEdits ed = {0};
    const char *p = key + 8;
    uint64_t z = 0;
    while (*p >= '0' && *p <= '9' && z <= 0xFFFFFFFFu) z = z * 10 + (uint64_t)(*p++ - '0');
    ed.zone = *p == '/' && z <= 0xFFFFFFFFu ? (uint32_t)z : 0;
    ed.no_groups = bdat_gimk_group_count(game, gn) <= 0;
    int nids = 0;
    BdatId *ids = mod_ids_of(id, &nids);
    for (int x = 0; x < nj; x++) {
        uint64_t n = 0;
        uint8_t *t = plat_file_read(json[x].host, &n);
        if (!t) {
            refuse(v, json[x].key, "can't be read");
            continue;
        }
        if (bdat_gimk_records_json(t, (size_t)n, ids, nids, &ed, why, sizeof why) < 0) {
            if (v->short_of_numbers) cant_tell(v, json[x].key, "a name of the mod's has no number yet");
            else refuse(v, json[x].key, why);
        }
        free(t);
    }
    size_t on = 0;
    uint8_t *out = ed.nrec || ed.ngrp ? bdat_gimk_apply(game, gn, &ed, &on, why, sizeof why) : NULL;
    if ((ed.nrec || ed.ngrp) && !out) {
        char shown[1100];
        snprintf(shown, sizeof shown, "%.*s/", (int)(strlen(key) - 5), key);
        refuse(v, shown, why);
    }
    free(out);
    bdat_gimk_edits_free(&ed);
    free(ids);
    free(game);
}

// The JSON files directly in folder prefix (bdat/<file>/), as the file map's gather takes them, from entry i on (the
// entries are sorted, so the folder's are one run): copied into *out (malloc'd, free it; NULL when none), their count;
// *end is the entry past the folder's. -1 out of memory.
static int json_run(const Walk *w, int i, const char *prefix, Entry **out, int *end) {
    size_t pl = strlen(prefix);
    int k = i, nj = 0;
    while (k < w->n && !strncmp(w->v[k].key, prefix, pl)) k++;
    *end = k;
    *out = NULL;
    for (int x = i; x < k; x++) nj += !strchr(w->v[x].key + pl, '/') && ends(w->v[x].key, ".json");
    if (!nj) return 0;
    if (!(*out = malloc(sizeof **out * (size_t)nj))) return -1;
    nj = 0;
    for (int x = i; x < k; x++)
        if (!strchr(w->v[x].key + pl, '/') && ends(w->v[x].key, ".json")) (*out)[nj++] = w->v[x];
    return nj;
}

// Under a variant (v->pass), only what the variant changes is looked at: a file patch of its own, a data table or a
// placement file one of whose files is its own. The rest was looked at with romfs/ alone, with the same answer.
static int look_files(const char *folder, Walk *w, Verdict *v) {
    const char *mount = romfs_mount_name();
    if (!mount || !*mount) {
        v->later = 1;
        return 1;
    }
    for (int i = 0; i < w->n; i++) {
        const Entry *e = &w->v[i];
        if (ends(e->key, FILE_PATCH_EXT) && (!v->pass || e->own)) check_patch(v, e);
    }
    // data tables: each file's whole copy with the tables in its folder, or the tables alone. The entries are sorted,
    // so "bdat/x.bdat" comes before "bdat/x/..."; a folder without a copy beside it is found by its tables.
    for (int i = 0; i < w->n; i++) {
        const Entry *e = &w->v[i];
        int table = !strncmp(e->key, "bdat/", 5) && ends(e->key, ".bdat");
        int raster = !strcmp(e->key, BDAT_RASTER_KEY);
        int lone = ends(e->key, ".json") &&
                   ((!strncmp(e->key, "bdat/", 5) && strchr(e->key + 5, '/')) || !strncmp(e->key, "zone/zone0001/", 14));
        char key[1100], prefix[1100];
        if (table || raster) {
            snprintf(key, sizeof key, "%s", e->key);
        } else if (lone) {
            const char *slash = strrchr(e->key, '/');
            // a table of a folder looked at already (at its first direct JSON; a folder inside it may sort between)
            size_t fl = (size_t)(slash - e->key) + 1;
            int seen = 0;
            for (int k = i - 1; k >= 0 && !strncmp(w->v[k].key, e->key, fl) && !seen; k--)
                seen = !strchr(w->v[k].key + fl, '/') && ends(w->v[k].key, ".json");
            if (seen) continue;
            snprintf(key, sizeof key, "%.*s.bdat", (int)(slash - e->key), e->key);
            if (!strncmp(e->key, "zone/zone0001/", 14)) {
                if (strchr(e->key + 14, '/')) continue;   // a paint file is directly in the folder
                snprintf(key, sizeof key, "%s", BDAT_RASTER_KEY);
            }
            // tables whose file has a whole copy were taken with it
            Entry find = {key, NULL};
            if (bsearch(&find, w->v, (size_t)w->n, sizeof *w->v, by_key)) continue;
        } else {
            continue;
        }
        snprintf(prefix, sizeof prefix, "%.*s/", (int)(strlen(key) - (ends(key, ".bdat") ? 5 : 4)), key);
        int start = i + (table || raster);
        while (start < w->n && strcmp(w->v[start].key, prefix) < 0) start++;
        Entry *run;
        int end, nj = json_run(w, start, prefix, &run, &end);
        const char **json = nj > 0 ? malloc(sizeof *json * (size_t)nj) : NULL;
        if (nj < 0 || (nj && !json)) {
            free(run);
            return 0;
        }
        int own = (table || raster) && e->own;
        for (int x = 0; x < nj; x++) json[x] = run[x].host, own |= run[x].own;
        if (!v->pass || own)
            check_table(v, mount, folder, key, table || raster ? e->host : NULL, json, nj, table || raster ? e->key : prefix);
        free(json);
        free(run);
    }
    // placement records: the JSON files of one arrangement folder go on its file together
    for (int i = 0; i < w->n;) {
        const Entry *e = &w->v[i];
        const char *a = !strncmp(e->key, "gimmick/", 8) ? strstr(e->key, "/arrangement_") : NULL;
        const char *slash = a ? strchr(a + 1, '/') : NULL;
        if (!slash || strchr(slash + 1, '/') || !ends(e->key, ".json") || e->key[8] == '@') {
            i++;
            continue;
        }
        char prefix[1100], key[1100];
        snprintf(prefix, sizeof prefix, "%.*s", (int)(slash + 1 - e->key), e->key);
        snprintf(key, sizeof key, "%.*s.gimk", (int)(slash - e->key), e->key);
        Entry *run;
        int end, nj = json_run(w, i, prefix, &run, &end);
        if (nj < 0) return 0;
        int own = 0;
        for (int x = 0; x < nj; x++) own |= run[x].own;
        if (!v->pass || own) check_records(v, mount, folder, key, run, nj);
        free(run);
        i = end;
    }
    return 1;
}

// A variant's files over romfs/'s (base, sorted): base's entries x has no file of added to x (copies), x sorted. 0 out of
// memory.
static int overlay(Walk *x, const Walk *base) {
    if (!x) return 0;
    if (x->n) qsort(x->v, (size_t)x->n, sizeof *x->v, by_key);
    int own = x->n;
    for (int i = 0; i < base->n; i++) {
        if (own && bsearch(&base->v[i], x->v, (size_t)own, sizeof *x->v, by_key)) continue;
        if (x->n == x->cap) {
            int cap = x->cap ? x->cap * 2 : 64;
            Entry *v = realloc(x->v, sizeof *v * (size_t)cap);
            if (!v) return 0;
            x->v = v;
            x->cap = cap;
        }
        Entry e = {strdup(base->v[i].key), strdup(base->v[i].host), 0};
        if (!e.key || !e.host) {
            free(e.key);
            free(e.host);
            return 0;
        }
        x->v[x->n++] = e;
    }
    if (x->n) qsort(x->v, (size_t)x->n, sizeof *x->v, by_key);
    return 1;
}

// The variants that hold at this start, together (an earlier one's file wins, as runtime/romfs_mods.c serves them): x
// gets the own files of each walk in from that x has no file of. 0 out of memory.
static int together(Walk *x, Walk *const *from, int n) {
    for (int k = 0; k < n; k++) {
        int had = x->n;
        if (had) qsort(x->v, (size_t)had, sizeof *x->v, by_key);
        for (int i = 0; i < from[k]->n; i++) {
            const Entry *f = &from[k]->v[i];
            if (!f->own || (had && bsearch(f, x->v, (size_t)had, sizeof *x->v, by_key))) continue;
            if (x->n == x->cap) {
                int cap = x->cap ? x->cap * 2 : 64;
                Entry *v = realloc(x->v, sizeof *v * (size_t)cap);
                if (!v) return 0;
                x->v = v;
                x->cap = cap;
            }
            Entry e = {strdup(f->key), strdup(f->host), 1};
            if (!e.key || !e.host) {
                free(e.key);
                free(e.host);
                return 0;
            }
            x->v[x->n++] = e;
        }
    }
    return 1;
}

static void free_walk(Walk *w) {
    for (int i = 0; w && i < w->n; i++) free(w->v[i].key), free(w->v[i].host);
    if (w) free(w->v);
    free(w);
}
static void free_walks(Walk *w, Walk **over, int n) {
    free_walk(w);
    for (int i = 0; i < n; i++) free_walk(over[i]);
}

// ---- verdicts kept per mod while its files stay the same (each rebuild of the file map asks again)

#define KEPT 32
typedef struct { char folder[65]; uint64_t sig; int verdict; char why[ROMFS_MOD_WHY]; } Kept;
static Kept kept[KEPT];
static int nkept, next_kept;
static PlatMutex kept_lock = PLAT_MUTEX_INIT;

static uint64_t stat_sig(uint64_t h, const char *path) {
    int64_t v[2] = {0, 0};
    plat_file_stat(path, &v[0], &v[1]);
    return fnv(h, v, sizeof v);
}

int mod_whole_refused(const char *folder, char *why, size_t cap, int *later, int files) {
    if (why && cap) why[0] = 0;
    if (later) *later = 0;
    const char *dir = romfs_mods_dir();
    if (!dir || !folder) return 0;
    ModManifest m;
    if (mod_manifest_look(folder, &m) != 1) return 0;   // none, or one the mod state can't use: as any mod
    int nv = m.ngame_versions, whole = m.all_or_nothing, listed = nv <= 0, decls = m.n;
    const char *ver = mod_whole_game_version();
    if (!*ver) listed = 1;   // a build that doesn't know its game version: any
    char named[120] = "";
    for (int i = 0; i < nv; i++) {
        listed |= !strcmp(m.game_versions[i], ver);
        size_t w = strlen(named);
        snprintf(named + w, sizeof named - w, "%s%s", i ? ", " : "", m.game_versions[i]);
    }
    // its variants (docs/mod-settings.md, "Variants"): kept for the file look below
    ModVariant vars[MOD_MANIFEST_VARIANTS];
    int nvars = m.nvariants;
    char vars_bad[sizeof m.variants_bad];
    memcpy(vars, m.variants, sizeof vars);
    memcpy(vars_bad, m.variants_bad, sizeof vars_bad);
    mod_manifest_free(&m);
    if (nv < 0) return MOD_WHOLE_VERSION;   // why stays empty: game_versions is not a list of versions
    if (!listed) {
        if (why && cap) snprintf(why, cap, "%s", named);   // the versions it names; mod_whole_game_version() is this one
        return MOD_WHOLE_VERSION;
    }
    if (whole < 0) {   // neither true nor false: never read as "partly is fine"
        if (why && cap) snprintf(why, cap, "its mod.json's all_or_nothing is neither true nor false");
        return MOD_WHOLE_FILES;
    }
    // A variant that can't be used leaves out any mod, all or nothing or not: a setting would pick files that aren't there
    // or a field that changes while the game runs. Asked at every look (the page may change), without the files.
    char held[MOD_MANIFEST_VARIANTS][MOD_VARIANT_PATH];
    int nheld = 0;
    if (nvars || vars_bad[0]) {
        char vwhy[ROMFS_MOD_WHY];
        if ((nheld = mod_state_variants(folder, held, MOD_MANIFEST_VARIANTS, vwhy, sizeof vwhy)) < 0) {
            if (why && cap) snprintf(why, cap, "%s", vwhy);
            return MOD_WHOLE_VARIANTS;
        }
    }
    for (int i = 0; i < nvars; i++) {
        if (!mod_state_variant_dir(dir, folder, vars[i].romfs)) {
            if (why && cap) snprintf(why, cap, "variant %s: the mod has no such folder", vars[i].romfs);
            return MOD_WHOLE_VARIANTS;
        }
    }
    if (!whole || !files) return 0;

    Walk *w = calloc(1, sizeof *w);
    if (!w) return 0;
    char path[1400];
    snprintf(path, sizeof path, "%s/%s/mod.json", dir, folder);
    w->sig = stat_sig(fnv(0xcbf29ce484222325ull, folder, strlen(folder) + 1), path);
    const char *mount = romfs_mount_name();
    w->sig = fnv(w->sig, mount ? mount : "", mount ? strlen(mount) : 0);
    w->hlen = (size_t)snprintf(w->host, sizeof w->host, "%s/%s/romfs", dir, folder);
    if (w->hlen < sizeof w->host && plat_fs_kind(w->host) == PLAT_FS_DIR) plat_fs_list_stat(w->host, entry, w);
    // every variant, each over romfs/ as a start that picks it serves them (its file in place of romfs/'s): a variant
    // whose files don't fit refuses the mod though it is not picked now, so picking it later can't. The ones that hold
    // at this start are also looked at together (below), which only another choice of two or more can change.
    Walk *over[MOD_MANIFEST_VARIANTS + 1] = {0};
    for (int i = 0; i < nvars; i++) {
        Walk *x = over[i] = calloc(1, sizeof *x);
        if (!x) {
            w->oom = 1;
            break;
        }
        x->hlen = (size_t)snprintf(x->host, sizeof x->host, "%s/%s/%s", dir, folder, vars[i].romfs);
        x->sig = fnv(0, vars[i].romfs, strlen(vars[i].romfs) + 1);
        if (x->hlen < sizeof x->host) plat_fs_list_stat(x->host, entry, x);
        w->sig = fnv(w->sig, &x->sig, sizeof x->sig);
        w->long_paths += x->long_paths;
        w->oom |= x->oom;
    }
    for (int i = 0; nheld > 1 && i < nheld; i++) w->sig = fnv(w->sig, held[i], strlen(held[i]) + 1);
    int files_n = w->n;
    for (int i = 0; i < nvars; i++) files_n += over[i] ? over[i]->n : 0;
    if (w->long_paths)
        rt_log("mods: %s: %d file(s) with a path too long to use, neither served nor looked at", folder, w->long_paths);
    if (!files_n) {   // no files of the game's to change (a mod of settings and features alone): it fits as it is
        free_walks(w, over, nvars);
        return 0;
    }
    // its own numbers (names may land elsewhere when the hand-out changes), not the other mods'
    int numbered = 0;
    if (decls) {
        BdatId *ids = mod_ids_of(folder, &numbered);
        for (int i = 0; i < numbered; i++) {
            const BdatId *e = &ids[i];
            uint32_t f[5] = {e->kind, e->number, e->local, e->table, (uint32_t)e->label_taken};
            w->sig = fnv(fnv(w->sig, f, sizeof f), e->name, strlen(e->name) + 1);
        }
        free(ids);
    }
    int verdict = -1;
    plat_mutex_lock(&kept_lock);
    for (int i = 0; i < nkept && verdict < 0; i++)
        if (!strcmp(kept[i].folder, folder) && kept[i].sig == w->sig) {
            verdict = kept[i].verdict;
            if (why && cap) snprintf(why, cap, "%s", kept[i].why);
        }
    plat_mutex_unlock(&kept_lock);
    if (verdict >= 0 || w->oom) {
        free_walks(w, over, nvars);
        return verdict > 0 ? verdict : 0;   // out of memory: as any mod (the merge says what it leaves out)
    }
    if (w->n) qsort(w->v, (size_t)w->n, sizeof *w->v, by_key);
    for (int i = 0; i < nvars && !w->oom; i++) w->oom = !overlay(over[i], w);
    // the variants this start picks, when two or more: together over romfs/, named "a and b" in the line
    int nover = nvars;
    char both[sizeof ((Verdict *)0)->first_pass] = "";
    if (nheld > 1 && !w->oom) {
        Walk *from[MOD_MANIFEST_VARIANTS];
        int nfrom = 0;
        for (int h = 0; h < nheld; h++)
            for (int i = 0; i < nvars; i++)
                if (!strcmp(held[h], vars[i].romfs)) {
                    from[nfrom++] = over[i];
                    size_t at = strlen(both);
                    snprintf(both + at, sizeof both - at, "%s%s", h ? " and " : "", held[h]);
                    break;
                }
        Walk *x = over[nover++] = calloc(1, sizeof *x);
        w->oom = !x || !together(x, from, nfrom) || !overlay(x, w);
    }
    if (w->oom) {
        free_walks(w, over, nover);
        return 0;
    }
    Verdict *v = calloc(1, sizeof *v);
    // short of numbers only while they can still come: rows waiting for their table's end (the first table open), or a
    // mod the current hand-out doesn't have (turned on while the game runs). A name that never gets one (a range run
    // out, a table no mod has, an id a mod higher in the list has) counts against the mod as any change left out.
    if (v && numbered < decls) {
        uint32_t waiting[8];
        char id[64];
        v->short_of_numbers = mod_ids_rows_waiting(folder, waiting, 8) > 0 || !mod_ids_id_of(folder, id);
    }
    uint64_t t0 = plat_now_ms();
    int looked = v && look_files(folder, w, v);
    for (int i = 0; looked && i < nover && !(i == nvars && v->bad); i++) {   // together: only what alone didn't say
        v->pass = i < nvars ? vars[i].romfs : both;
        looked = look_files(folder, over[i], v);
    }
    char line[ROMFS_MOD_WHY] = "";
    if (looked && v->bad) {
        size_t long_by = strlen(v->first) > 120 ? strlen(v->first) - 120 : 0;   // the end of it says which file
        int n = snprintf(line, sizeof line, "romfs/%s%s: %s", long_by ? "..." : "", v->first + long_by, v->why);
        if (v->first_pass[0] && n > 0 && (size_t)n < sizeof line)   // its file or romfs/'s, with that variant's
            n += snprintf(line + n, sizeof line - (size_t)n, " (with variant%s %s)",
                          strstr(v->first_pass, " and ") ? "s" : "", v->first_pass);
        if (v->bad > 1 && n > 0 && (size_t)n < sizeof line)
            snprintf(line + n, sizeof line - (size_t)n, " (and %d more file%s)", v->bad - 1, v->bad == 2 ? "" : "s");
    }
    verdict = looked && v->bad ? MOD_WHOLE_FILES : 0;
    int wait = looked && !v->bad && v->later;
    if (later) *later = wait;
    if (why && cap) snprintf(why, cap, "%s", line);
    if (looked && !wait) {
        rt_log("mods: %s is all or nothing: %s (%d file%s looked at in %llu ms)", folder,
               verdict      ? "a file doesn't fit this game, so none of it is used"
               : v->unsure ? "not told yet"
                           : "every file fits",
               files_n,
               files_n == 1 ? "" : "s", (unsigned long long)(plat_now_ms() - t0));
        if (!verdict && v->unsure)   // let in: the merge at the file's open says what it does
            rt_log("mods: %s: %d file(s) couldn't be looked at (%s); the mod is let in, and looked at again when the "
                   "mods change", folder, v->unsure, v->unsure_why);
        if (!verdict && v->unsure && why && cap) snprintf(why, cap, "%s", v->unsure_why);
        if (!verdict && v->unsure) goto unkept;   // not an answer: asked again at the next look
        plat_mutex_lock(&kept_lock);
        int at = -1;
        for (int i = 0; i < nkept && at < 0; i++)
            if (!strcmp(kept[i].folder, folder)) at = i;
        if (at < 0) at = nkept < KEPT ? nkept++ : (next_kept++ % KEPT);
        snprintf(kept[at].folder, sizeof kept[at].folder, "%s", folder);
        kept[at].sig = w->sig;
        kept[at].verdict = verdict;
        snprintf(kept[at].why, sizeof kept[at].why, "%s", line);
        plat_mutex_unlock(&kept_lock);
    unkept:;
    }
    free_walks(w, over, nover);
    free(v);
    return verdict;
}

// ---- the start notice

int mod_whole_notice(char *first, size_t cap) {
    if (first && cap) first[0] = 0;
    if (!romfs_mods_at_title() && !rt_world_loaded()) return -1;
    const char *dir = romfs_mods_dir();
    if (!dir) return 0;
    static uint64_t next;   // one that is still being made ready may fail yet: looked at again each second until none is
    if (plat_now_ms() < next) return -1;
    enum { SET = ROMFS_MODS_MAX * 66 + 64 };
    char (*ids)[65] = malloc(ROMFS_MODS_MAX * sizeof *ids), *set = malloc(SET);   // 17 KB each
    if (!ids || !set) {
        free(ids);
        free(set);
        return 0;
    }
    char one[65] = "";
    int n = romfs_mods_priority(ids, ROMFS_MODS_MAX), count = 0;
    size_t w = (size_t)snprintf(set, SET, "%s", rt_port_version);
    for (int i = 0; i < n; i++) {
        int v = romfs_mods_unmet(ids[i], NULL, 0);
        if (v == ROMFS_MOD_BUILDING) {
            free(ids);
            free(set);
            next = plat_now_ms() + 1000;
            return -1;
        }
        if (!romfs_mods_not_applied(v)) continue;
        if (!count++) snprintf(one, sizeof one, "%s", ids[i]);
        if (w < SET) w += (size_t)snprintf(set + w, SET - w, " %s", ids[i]);
    }
    free(ids);
    if (w >= SET) w = SET - 1;
    char path[4200];
    snprintf(path, sizeof path, "%s/mod-notice.txt", dir);
    uint64_t had_n = 0;
    uint8_t *had = plat_file_read(path, &had_n);
    int shown = had && had_n == w && !memcmp(had, set, w);
    if (!count) {   // every mod fits: a file left from a set that didn't is reset, so the next one that doesn't is told
        if (had && !shown && !plat_file_write_atomic(path, set, w)) rt_log("mods: %s can't be written", path);
        free(had);
        free(set);
        return 0;
    }
    free(had);
    if (!shown && !plat_file_write_atomic(path, set, w)) rt_log("mods: %s can't be written; the notice may show again", path);
    free(set);
    if (shown) return 0;
    rt_log("mods: %d mod%s not applied at this start (first %s): the start notice says so", count,
           count == 1 ? "" : "s", one);
    if (first && cap) snprintf(first, cap, "%s", one);
    return count;
}

// ---- the reason, as the log, mods/mod-status.txt and --check-mods say it

int mod_whole_reason(int unmet, const char *why, char *out, size_t cap) {
    if (!cap) return 0;
    if (unmet == ROMFS_MOD_VERSION && why && why[0])
        snprintf(out, cap, "made for game version %s; this game is %s", why, mod_whole_game_version());
    else if (unmet == ROMFS_MOD_VERSION)
        snprintf(out, cap, "its mod.json's game_versions is not a list of versions");
    else if (unmet == ROMFS_MOD_UNFIT)
        snprintf(out, cap, "all or nothing, and not all of it fits this game, so none of it is used: %s", why ? why : "");
    else if (unmet == ROMFS_MOD_VARIANTS)
        snprintf(out, cap, "a variant can't be used, so none of it is used: %s", why ? why : "");
    else if (unmet == ROMFS_MOD_BUILDING || unmet == ROMFS_MOD_UNBUILT || unmet == ROMFS_MOD_READY || unmet == ROMFS_MOD_ROOM)
        snprintf(out, cap, "%s", why ? why : "");
    else
        return 0;
    return 1;
}

// ---- xcx.exe --check-mods

int mod_whole_check_all(void) {
    builtin_mods_install();
    fs_init();
    if (romfs_mount("rom")) {
        printf("check-mods: the game's files can't be mounted\n");
        return 1;
    }
    if (!romfs_mods_dir()) {
        printf("check-mods: no mods folder\n");
        return 0;
    }
    mod_capabilities_builtin();   // as the boot registers them, so a mod's requires is judged as at a start
    // game events and actions for Lua mods: the 2.0.0 game, the build with the frame hook (docs/mod-logic.md)
    mod_capability_set("game-events", dev_warp_available());
    mod_capability_set("chest-events", dev_warp_available());   // chest.dropped and a defeat's "own", newer than the rest
    mod_capability_set("mod-tutorials", dev_warp_available());   // a mod's "tutorial" and what opens it (mod_tutorials.c)
    // rules in a mod.json's "logic" (runtime/mod_rules.c): they run on the same events
    mod_capability_set("mod-rules", dev_warp_available());
    // the questions the game asks mods ("tables" and "answers" in "logic", host.answer.set)
    mod_rules_capabilities(dev_warp_available());
    // "menu": a mod's page in the game's menu, in a build with the menu's hooks (docs/mod-screens.md)
    mod_capability_set("mod-screens", rt_mod_menu_capable());
    // the runtime's feature for every hairstyle in the character creator, in a build with its hooks (docs/character-creator.md)
    mod_capability_set(AVATAR_HAIR_FEATURE, avatar_beard_hooks_built());
    // and the one for Mustache and Beard styles (docs/character-creator-beards.md)
    mod_capability_set(AVATAR_BEARD_FEATURE, avatar_beard_hooks_built());
    // the mods that are on, as a start judges them: an off mod gets no numbers, so its names couldn't be checked
    static char ids[ROMFS_MODS_MAX][65];
    int n = romfs_mods_priority(ids, ROMFS_MODS_MAX), checked = 0, bad = 0, untold = 0;
    for (int i = 0; i < n; i++) {
        ModManifest m;
        if (mod_manifest_look(ids[i], &m) != 1) continue;
        int asks = m.all_or_nothing || m.ngame_versions || m.nvariants || m.variants_bad[0];
        mod_manifest_free(&m);
        char why[ROMFS_MOD_WHY], line[ROMFS_MOD_WHY + 200];
        int unmet = romfs_mods_unmet(ids[i], why, sizeof why);
        if (unmet == ROMFS_MOD_BUILDING && ++checked) {   // no library yet, and none is made here: its files are looked at all the same
            char unfit[ROMFS_MOD_WHY];
            const int v = asks ? mod_whole_refused(ids[i], unfit, sizeof unfit, NULL, 1) : 0;
            if (v && mod_whole_reason(romfs_mods_unmet_of(v), unfit, line, sizeof line))
                printf("not applied: %s: %s\n", ids[i], line);
            else
                printf("can't tell: %s: %s\n", ids[i], why);
            bad += v != 0;
            untold += !v;
            continue;
        }
        if (unmet == ROMFS_MOD_UNBUILT && ++checked && ++bad) {   // its .wasm (runtime/wasm_make.c)
            printf("not applied: %s: %s\n", ids[i], why);
            continue;
        }
        if (!asks) continue;
        if (unmet && !romfs_mods_not_applied(unmet)) {   // requires, numbers: a start's lines
            printf("left out at a start for another reason (the log of a start says why): %s\n", ids[i]);
            continue;
        }
        int later = 0, v = mod_whole_refused(ids[i], why, sizeof why, &later, 1);
        checked++;
        if (v && mod_whole_reason(romfs_mods_unmet_of(v), why, line, sizeof line))
            printf("not applied: %s: %s\n", ids[i], line);
        else if (why[0] && ++untold)   // let in, but a file couldn't be told (a name without its number yet: start once)
            printf("can't tell: %s: %s\n", ids[i], why);
        else
            printf("ok: %s\n", ids[i]);
        bad += v != 0;
    }
    printf("check-mods: %d mod%s checked on game version %s, %d not applied, %d can't tell (mods that are off are not "
           "checked)\n", checked, checked == 1 ? "" : "s",
           *mod_whole_game_version() ? mod_whole_game_version() : "(not known to this build)", bad, untold);
    return bad ? 1 : untold ? 2 : 0;
}
