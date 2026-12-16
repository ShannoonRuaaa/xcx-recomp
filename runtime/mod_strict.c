// Only names for what a mod adds (docs/mod-ids.md, "Only names for what a mod adds").
//
// Two authors who never heard of each other pick the same free numbers. Names can't clash: each is the mod's own, and
// the recomp numbers them per installation (runtime/mod_ids.c). That holds only when no mod brings a number of its own
// past it, so a mod with a mod.json is checked before it is loaded, and one that numbers something it adds is left out
// whole, with the file and the fix in the log and the Mods tab. Half a region mod would be worse than none: a region
// without its hexagons, a save on land that is another mod's.
//
// Numbers of things the game has are fine anywhere: editing or removing its rows, taking over one of its regions
// ("game" in mod.json), its zones and enemies. So each rule here looks for a number only a new thing can have, and
// files that could hold one are read for it rather than refused by name:
// - mod.json: "id", "index", "refs", a bare number for a region (mod_manifest_read notes them as it reads);
// - data tables, placement records and paint files (the world raster's and a chart's): bdat_strict_file;
// - the region map (zone/zone0001.atr) as a whole copy or a file patch: cells of a region past the game's. Cells moved
//   between the game's own regions are let through;
// - the zone table (gimmick/world_info.bin) the same: rows past the game's, or one for a region past the game's;
// - a region set by number: an FLD_RegionSet table (bdat_strict_file) or a gimmick/<number>/ folder (20000 to 59999;
//   the game's zones are below). A set is named in mod.json and its files are in gimmick/@<set>/;
// - a whole placement file in a named set's folder: a set is a mod's own, and its records as JSON say everything it
//   can hold, with names for what the mod adds;
// - a new location whose label is written by hand, not made of a name ("@label:<name>"): a location table row added
//   with one (bdat_strict_file), or a record of a location file with a label that is no location of the game's (in
//   neither the game's file for its zone nor its location table);
// - a row added to a table of the game's with a key written by hand that doesn't start with the mod's id: two mods with
//   one key lose a row (bdat_strict_file; docs/mod-ids.md, "Row keys").
// What a number means in a model, a script or the map isn't known, so those files aren't looked at (map pieces hold no
// region ids). Two label gaps are accepted: a whole placement file of a game zone may add labels of its own (whole
// placement files of the game's zones are allowed; the location's row is still checked), and a whole copy of the
// table file may give a spare row of the game's a new key (its rows aren't compared by key). A set's item list named
// by its hash, not spelled (Litemlist<number>), isn't told either.
//
// A mod without a mod.json is an older one: nothing here applies, and the merge has a caveat for the rows it adds.
#include "mod_strict.h"
#include "bdat_merge.h"
#include "file_patch.h"
#include "fs.h"
#include "host.h"
#include "mod_ids.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The game's files (data tables and placement files) the checks of one mod's files read, unpacked: kept for the mod's
// other files. A key past key[] is not read: the file is let through (no game file has such a long name).
#define GAME_FILES 4
typedef struct { char key[128]; uint8_t *data; size_t size; } GameFile;
typedef struct { GameFile f[GAME_FILES]; int n, later; } Game;

static const uint8_t *game_file(void *ctx, const char *key, size_t *n) {
    Game *g = ctx;
    const char *mount = romfs_mount_name();
    int i = 0;
    while (i < g->n && strcmp(g->f[i].key, key)) i++;
    if (i == g->n && (!mount || !*mount)) {
        g->later = 1;
        return NULL;
    }
    GameFile f = {0};
    if (strlen(key) >= sizeof f.key) return NULL;
    if (i < g->n) {
        f = g->f[i];
    } else {
        char why[300];
        snprintf(f.key, sizeof f.key, "%s", key);
        f.data = bdat_game_copy(mount, key, &f.size, why, sizeof why);
        if (!f.data && !strncmp(why, BDAT_GAME_NO, sizeof BDAT_GAME_NO - 1)) {
            f.data = malloc(1);   // none at all: a size of 0 (a zone without the file: every label in it is new)
            f.size = 0;
        } else if (!f.data) {
            rt_log("mods: %s: the game's copy can't be read (%s): what mods add to it is not looked at", key, why);
        }
        if (g->n == GAME_FILES) free(g->f[i = 0].data);
    }
    // the last one asked for goes to the end, and the first gives way when there is no room (a mod with text in every
    // language): a file check asks for three at most, so none it still reads is given up
    if (i < g->n) {
        memmove(&g->f[i], &g->f[i + 1], sizeof g->f[0] * (size_t)(g->n - i - 1));
        g->n--;
    }
    g->f[g->n++] = f;
    *n = f.size;
    return f.data;
}

static uint32_t rd32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

// The first new region among the cells of a whole copy of the region map, or among the bytes a patch of it adds (the
// game's own map has none past 23, so one can't come from the bytes a patch copies); 0 none.
static uint32_t map_region(const uint8_t *p, size_t n, int patch) {
    if (!patch) {
        for (size_t i = BDAT_RASTER_HEAD; i < n; i++)
            if (bdat_region_is_new(p[i])) return p[i];
        return 0;
    }
    for (size_t i = 32; i < n;) {   // docs/file-patches.md, "Layout": 1 copies (offset, length), 2 adds (length, bytes)
        if (p[i] == 1) {
            i += 9;
            continue;
        }
        if (p[i] != 2 || n - i < 5) return 0;   // damaged: not used when it is read
        size_t len = rd32(p + i + 1);
        i += 5;
        for (size_t e = len < n - i ? i + len : n; i < e; i++)
            if (bdat_region_is_new(p[i])) return p[i];
    }
    return 0;
}

// The zone table: a 16-byte header, "WIFO" with a u16 and its row count (a u16) and 8 bytes more, then 1620-byte rows that
// start with their region. The game's has 31.
#define ZONES_ROWS 31u
#define ZONES_ROW 1620u
// The first new region a patch of it writes into a row's region (a u32 below 256: its low byte); 0 none.
static uint32_t zones_patch_region(const uint8_t *p, size_t n) {
    uint64_t at = 0;   // where in the result the next bytes go
    for (size_t i = 32; i < n;) {   // the ops, as in map_region
        if (p[i] == 1 && n - i >= 9) {
            at += rd32(p + i + 5);
            i += 9;
            continue;
        }
        if (p[i] != 2 || n - i < 5) return 0;
        size_t len = rd32(p + i + 1);
        i += 5;
        if (len > n - i) len = n - i;
        for (size_t b = 0; b < len; b++) {
            uint64_t to = at + b;
            if (to < 32 || (to - 32) % ZONES_ROW || !bdat_region_is_new(p[i + b])) continue;
            int rest = 0;   // the region's other bytes, as far as these bytes go
            for (size_t k = 1; k < 4 && b + k < len; k++) rest |= p[i + b + k];
            if (!rest) return p[i + b];
        }
        at += len;
        i += len;
    }
    return 0;
}

static int zones_bad(const uint8_t *p, size_t n, int patch, char *why, size_t cap) {
    uint32_t rows = 0, region = 0;
    if (patch) {   // what it makes: longer than the game's is more rows
        uint32_t size = n >= 32 ? rd32(p + 20) : 0;
        rows = size > 32 ? (size - 32) / ZONES_ROW : 0;
        region = zones_patch_region(p, n);
    } else {
        rows = n >= 32 ? (uint32_t)((n - 32) / ZONES_ROW) : 0;
        for (uint32_t i = 0; i < rows && !region; i++)
            if (bdat_region_is_new(rd32(p + 32 + (size_t)i * ZONES_ROW))) region = rd32(p + 32 + (size_t)i * ZONES_ROW);
    }
    if (region) snprintf(why, cap, "a row for region %u; a region's own objects are its region set's", region);
    else if (rows > ZONES_ROWS) snprintf(why, cap, "adds rows; a region's own objects are its region set's");
    return region || rows > ZONES_ROWS;
}

static int ends(const char *s, const char *tail) {
    size_t n = strlen(s), t = strlen(tail);
    return n >= t && !strcmp(s + n - t, tail);
}

// gimmick/@<a set's name>/...
static int in_named_set(const char *key) { return !strncmp(key, "gimmick/@", 9) && strchr(key + 9, '/'); }

typedef struct {
    Game game;
    char id[64];                    // the mod's, "" when its mod.json can't be read
    char host[1400], key[1024];
    size_t hlen, klen, root;        // root: where the mod's romfs folder ends in host
    int bad;                        // files with a number
    char first[1024], why[300];     // the first of them by name, so the line doesn't depend on the folder's order
    char shown[1024];               // its path as the mod has it (a key is in lower case)
} Walk;

static void look(Walk *w) {
    const char *key = w->key;
    int json = ends(key, ".json"), patch = ends(key, FILE_PATCH_EXT), bad = 0;
    int table = !strncmp(key, "bdat/", 5) && (json || ends(key, ".bdat"));
    int records = json && !strncmp(key, "gimmick/", 8) &&
                  (strstr(key, "/arrangement_enemypopdata/") || strstr(key, "/arrangement_locationdata/"));
    int paint = json && ((!strncmp(key, "zone/zone0001/", 14) && !strchr(key + 14, '/')) ||
                         (!strncmp(key, "zone/chart/", 11) && !strchr(key + 11, '/')));   // world raster, chart
    int map = !strcmp(key, BDAT_RASTER_KEY) || !strcmp(key, BDAT_RASTER_KEY FILE_PATCH_EXT);
    int zones = !strcmp(key, "gimmick/world_info.bin") || !strcmp(key, "gimmick/world_info.bin" FILE_PATCH_EXT);
    char why[300] = "";
    const char *file;
    uint32_t set = mod_set_of_key(key, &file);   // the folder of a set by number, as the mod loader tells one
    if (set) {
        snprintf(why, sizeof why, "a region set by number (gimmick/%u/); " BDAT_STRICT_SET_FIX, set);
        bad = 1;
    } else if (in_named_set(key) && (ends(key, ".gimk") || ends(key, ".gimk" FILE_PATCH_EXT))) {
        int whole = ends(key, ".gimk");
        size_t n = strlen(key) - (whole ? 5 : 5 + sizeof FILE_PATCH_EXT - 1);
        const char *slash = strrchr(key, '/');
        snprintf(why, sizeof why, "%s in a region set; write its records as JSON in %.*s/",
                 whole ? "a whole file" : "a patch of a placement file", (int)(key + n - slash - 1), slash + 1);
        bad = 1;
    } else if (table || records || paint || map || zones) {
        uint64_t size = 0;
        uint8_t *p = plat_file_read(w->host, &size);
        uint32_t region = 0;
        if (!p) return;   // the reader that uses it says so
        if (map) {
            if ((region = map_region(p, (size_t)size, patch)))
                snprintf(why, sizeof why, "holds region %u by number; paint it with a paint file "
                                           "(zone/zone0001/<any>.json)", region);
            bad = region != 0;
        } else if (zones) {
            bad = zones_bad(p, (size_t)size, patch, why, sizeof why);
        } else {
            // a JSON table's file name is its table's, letter case included
            char named[sizeof w->key];
            const char *slash = strrchr(key, '/'), *name = strrchr(w->host, '/');
            snprintf(named, sizeof named, "%s", key);
            if (json) memcpy(named + (slash - key), name, strlen(name) - 5);
            bad = bdat_strict_file(named, p, (size_t)size, w->id, game_file, &w->game, why, sizeof why);
        }
        free(p);
    }
    if (!bad) return;
    if (!w->bad++ || strcmp(key, w->first) < 0) {
        snprintf(w->first, sizeof w->first, "%s", key);
        snprintf(w->shown, sizeof w->shown, "%s", w->host + w->root + 1);
        snprintf(w->why, sizeof w->why, "%s", why);
    }
}

// runtime/romfs_mods.c walks the same folder into its map; this walk is for one mod before it is let in.
static int entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Walk *w = ctx;
    size_t n = strlen(name), hl = w->hlen, kl = w->klen;
    if (!n || !strcmp(name, ".") || !strcmp(name, "..") || hl + n + 2 >= sizeof w->host || kl + n + 2 >= sizeof w->key)
        return 1;
    w->host[hl] = '/';
    memcpy(w->host + hl + 1, name, n + 1);
    if (kl) w->key[kl] = '/';
    char *k = w->key + (kl ? kl + 1 : 0);
    for (size_t i = 0; i <= n; i++) k[i] = (char)tolower((unsigned char)name[i]);
    w->hlen = hl + 1 + n;
    w->klen = (kl ? kl + 1 : 0) + n;
    // only the folders with files it looks at (a mod's map pieces or models can be thousands of files)
    if (kind == PLAT_FS_DIR) {
        if (kl || !strcmp(w->key, "bdat") || !strcmp(w->key, "gimmick") || !strcmp(w->key, "zone"))
            plat_fs_list(w->host, entry, w);
    } else if (kind == PLAT_FS_FILE) {
        look(w);
    }
    w->hlen = hl;
    w->klen = kl;
    w->host[hl] = 0;
    w->key[kl] = 0;
    return 1;
}

static int mod_json(const char *dir, const char *folder) {
    char path[1300];
    return snprintf(path, sizeof path, "%s/%s/mod.json", dir, folder) < (int)sizeof path && plat_file_exists(path);
}

int mod_strict_refused(const char *folder, char *why, size_t cap, int *later) {
    if (why && cap) why[0] = 0;
    if (later) *later = 0;
    const char *dir = romfs_mods_dir();
    if (!dir || !folder) return 0;
    ModManifest m;
    char id[64] = "";
    int read = mod_manifest_look(folder, &m);
    if (!read && !mod_json(dir, folder)) return 0;   // one that is there and can't be read: its files are looked at
    if (read == 1) {
        int bad = m.numbered[0] != 0;
        snprintf(id, sizeof id, "%s", m.id);
        if (bad && why) snprintf(why, cap, "mod.json: %s", m.numbered);
        mod_manifest_free(&m);
        if (bad) return 1;
    }
    Walk *w = calloc(1, sizeof *w);
    if (!w) return 0;
    snprintf(w->id, sizeof w->id, "%s", id);
    w->hlen = (size_t)snprintf(w->host, sizeof w->host, "%s/%s/romfs", dir, folder);
    w->root = w->hlen;
    if (w->hlen < sizeof w->host && plat_fs_kind(w->host) == PLAT_FS_DIR) plat_fs_list(w->host, entry, w);
    int bad = w->bad;
    if (bad && why) {
        size_t long_by = strlen(w->shown) > 120 ? strlen(w->shown) - 120 : 0;   // the end of it says which file
        int n = snprintf(why, cap, "romfs/%s%s: %s", long_by ? "..." : "", w->shown + long_by, w->why);
        if (bad > 1 && n > 0 && (size_t)n < cap)
            snprintf(why + n, cap - (size_t)n, " (and %d more file%s)", bad - 1, bad == 2 ? "" : "s");
    }
    if (later) *later = !bad && w->game.later;
    for (int i = 0; i < w->game.n; i++) free(w->game.f[i].data);
    free(w);
    return bad != 0;
}
