// Map regions past the world raster (docs/region-paint.md, "Past the world map"). The game finds which map region a
// point is in with main+0x18108c (x0 = the world raster object: cells at +8, width and height at +16 and +20; x1 = the
// point, x at +0 and z at +8): one byte per 10 m cell, centered on the world's origin, and a point outside the raster
// reads its edge cell. Without a chart, land a mod places far from Mira (the globe's pole chart around x 40 km) takes
// whatever region the nearest edge cell holds.
//
// A mod gives such land its regions with a second raster of its own placement, a "chart": zone/chart.json in the mod
// says where it lies ({"origin": [x0, z0], "cell": c, "size": [w, h]}: cell (0, 0)'s corner in meters, the cell in
// meters, the size in cells), and paint files in the world raster's own format (zone/chart/<any>.json, runs of [row,
// col, len, region], region a number or "@region:<name>") paint it. A cell no mod paints holds 0. The manifest of the
// highest mod that has one is used. Every other mod's paint files are put on it with the world raster's rules
// (bdat_raster_layers: lowest priority first, each mod's files by name, numbers from mod ids), unless that mod has a
// zone/chart.json of its own that is not the one in use: its runs are for another place.
//
// At the entry of main+0x18108c (recomp/regions.py FAR_ZONE) region_far_zone answers for a point outside the world
// raster that falls on a painted chart cell whose region this boot set up (region_known), and leaves every other point
// to the game: inside the world raster the game's answer never changes. The chart is built once a boot when the world
// loads and the far regions are decided (far_zone_prepare from regions.c far_setup; a lookup past the world raster
// before that builds it there), from the file map's copies of the mods' chart files (romfs_mods_chart): every mod file
// is found that way, case folded, no links followed, as strict mode judged them. Its regions are the ones the game
// started with, so with the mods list changed since start-up there is no chart this boot, with a line; a mod's files
// changed with the list unchanged are read as they are then. XCX_FAR_ZONE=0 (far_zone in xcx.ini) turns it off.
#include "regions.h"
#include "bdat_merge.h"
#include "cfg.h"
#include "host.h"
#include "mod_ids.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    double x0, z0;
    uint32_t cell, w, h;
    uint8_t *cells;   // w x h, row by row (row = z)
} Chart;

static PlatMutex lock = PLAT_MUTEX_INIT;
static Chart *chart;     // the chart; NULL when no mod has one
static int built;        // 1 once it was built (or found to be none)
static int off = -1;     // XCX_FAR_ZONE=0, read once
static uint32_t seen[2][8]; // regions logged, [0] answered or not painted, [1] not set up: each once a boot

// A line for the log with no control characters: a file name or a reason quoting a paint file can't start a line of
// its own (a fake "far zone:" or "regions:" line).
static void say(const char *line) {
    char buf[700];
    snprintf(buf, sizeof buf, "%s", line);
    for (char *c = buf; *c; c++)
        if ((unsigned char)*c < 0x20) *c = ' ';
    rt_log("far zone: %s", buf);
}

static void note(void *ctx, const char *line) {
    (void)ctx;
    say(line);
}

// A mod's zone/chart.json: 1 read (into o, cell, w, h), -1 not a manifest (the reason logged).
static int manifest(const RomfsChartMod *m, double o[2], uint32_t *cell, uint32_t *w, uint32_t *h) {
    char why[300], line[500];
    int64_t fs = plat_file_size(m->manifest);
    uint64_t size = 0;
    uint8_t *data = fs >= 0 && fs <= CHART_MANIFEST_MAX ? plat_file_read(m->manifest, &size) : NULL;
    int ok = data && bdat_chart_manifest(data, (size_t)size, o, cell, w, h, why, sizeof why);
    free(data);
    if (!ok) {
        snprintf(line, sizeof line, "mod %s: left out of the chart: its zone/chart.json %s", m->id,
                 !data ? "can't be read or is not a short JSON file" : why);
        say(line);
    }
    return ok ? 1 : -1;
}

// A mod's paint files, as bdat_raster_layers takes them and as the world raster's are read: in key order, one that
// can't be read left out alone with a line, until BDAT_RASTER_PAINT_MAX are read (the rest left out with the world
// raster's line). 0 out of memory.
static int read_paint(const RomfsChartMod *m, BdatJson **out, int *n) {
    char line[600];
    *out = NULL, *n = 0;
    if (!m->npaint) return 1;
    BdatJson *v = calloc(BDAT_RASTER_PAINT_MAX, sizeof *v);
    if (!v) return 0;
    for (int k = 0; k < m->npaint; k++) {
        if (*n == BDAT_RASTER_PAINT_MAX) {
            snprintf(line, sizeof line, "left out: %s: paint files past its first %d", m->id, BDAT_RASTER_PAINT_MAX);
            say(line);
            break;
        }
        const char *path = m->paint[k], *slash = strrchr(path, '/'), *name = slash ? slash + 1 : path;
        size_t len = strlen(name);
        int64_t fs = plat_file_size(path);
        uint64_t got = 0;
        uint8_t *data = len > 5 && fs >= 0 && (uint64_t)fs <= BDAT_PAINT_MAX ? plat_file_read(path, &got) : NULL;
        if (!data) {
            char why[40];
            if (len <= 5) snprintf(why, sizeof why, "it has no name");
            else if (fs > (int64_t)BDAT_PAINT_MAX)
                snprintf(why, sizeof why, "it is bigger than %u MiB", BDAT_PAINT_MAX >> 20);
            else snprintf(why, sizeof why, "it can't be read");
            snprintf(line, sizeof line, "left out: %s: paint file %s: %s", m->id, name, why);
            say(line);
            continue;
        }
        char *stem = malloc(len - 4);
        if (!stem) {
            free(data);
            *out = v;
            return 0;
        }
        memcpy(stem, name, len - 5);
        stem[len - 5] = 0;
        v[(*n)++] = (BdatJson){.stem = stem, .data = data, .size = (size_t)got};
    }
    *out = v;
    return 1;
}

static void free_paint(BdatJson *v, int n) {
    for (int k = 0; k < n; k++) {
        free((void *)v[k].stem);
        free((void *)v[k].data);
    }
    free(v);
}

static Chart *build(void) {
    uint64_t t0 = plat_now_ms();
    RomfsChartMod *mods = calloc(ROMFS_MODS_MAX, sizeof *mods);
    int n = mods ? romfs_mods_chart(mods, ROMFS_MODS_MAX) : -1;
    if (n == -2) {
        say("no chart this boot: the mods list changed since the game started, and its regions are the ones it started "
            "with (it applies at the next start)");
        free(mods);
        return NULL;
    }
    if (n < 0) {
        say("no chart this boot: out of memory");
        free(mods);
        return NULL;
    }
    int has[ROMFS_MODS_MAX];   // per mod: 1 a manifest, 0 none, -1 a bad one
    double o[ROMFS_MODS_MAX][2];
    uint32_t cell[ROMFS_MODS_MAX], w[ROMFS_MODS_MAX], h[ROMFS_MODS_MAX];
    char line[400];
    int top = -1;
    for (int i = 0; i < n; i++) {
        has[i] = mods[i].manifest ? manifest(&mods[i], o[i], &cell[i], &w[i], &h[i]) : 0;
        if (has[i] == 1 && top < 0) top = i;   // the highest mod with a manifest
    }
    Chart *c = top < 0 ? NULL : calloc(1, sizeof *c);
    if (top >= 0 && (!c || !(c->cells = calloc((size_t)w[top] * h[top], 1)))) {
        rt_log("far zone: no chart this boot: no memory for %ux%u cells", w[top], h[top]);
        free(c);
        c = NULL;
    }
    if (!c) {
        romfs_mods_chart_free(mods, n);
        free(mods);
        return NULL;
    }
    c->x0 = o[top][0], c->z0 = o[top][1], c->cell = cell[top], c->w = w[top], c->h = h[top];
    snprintf(line, sizeof line, "chart of mod %s: %ux%u cells of %u m from (%.1f, %.1f)", mods[top].id, c->w, c->h,
             c->cell, c->x0, c->z0);
    say(line);
    BdatInput in[ROMFS_MODS_MAX];
    memset(in, 0, sizeof in);
    int oom = 0;
    for (int i = 0; i < n && !oom; i++) {
        in[i].name = mods[i].id;
        if (i != top && (has[i] < 0 || (has[i] > 0 && !(o[i][0] == c->x0 && o[i][1] == c->z0 && cell[i] == c->cell &&
                                                         w[i] == c->w && h[i] == c->h)))) {
            snprintf(line, sizeof line, "mod %s: left out of the chart: its own zone/chart.json is %s", mods[i].id,
                     has[i] < 0 ? "not a manifest" : "not the one in use");
            say(line);
            continue;
        }
        BdatJson *v;
        int nv;
        if (!read_paint(&mods[i], &v, &nv)) oom = 1;   // in[i] takes what was read, freed below
        in[i].json = v, in[i].njson = nv;
        if (!oom) in[i].ids = mod_ids_of(mods[i].id, &in[i].nids);
    }
    int used = oom ? -1 : bdat_raster_layers(c->cells, c->w, c->h, NULL, in, n, bdat_raster_names_from_ids, in,
                                             "chart", note, NULL);
    for (int i = 0; i < n; i++) {
        free_paint((BdatJson *)in[i].json, in[i].njson);
        free((void *)in[i].ids);
    }
    romfs_mods_chart_free(mods, n);
    free(mods);
    if (used < 0) {
        rt_log("far zone: no chart this boot: out of memory while painting it");
        free(c->cells);
        free(c);
        return NULL;
    }
    size_t painted = 0, all = (size_t)c->w * c->h;
    for (size_t k = 0; k < all; k++) painted += c->cells[k] != 0;
    rt_log("far zone: chart ready, %zu of %zu cell(s) painted by %d mod(s), in %llu ms", painted, all, used,
           (unsigned long long)(plat_now_ms() - t0));
    return c;
}

static Chart *current(void) {
    if (__atomic_load_n(&built, __ATOMIC_ACQUIRE)) return chart;
    plat_mutex_lock(&lock);
    if (!built) {
        chart = build();
        __atomic_store_n(&built, 1, __ATOMIC_RELEASE);
    }
    plat_mutex_unlock(&lock);
    return chart;
}

static int is_off(void) {
    int o = __atomic_load_n(&off, __ATOMIC_RELAXED);
    if (o < 0) {   // as regions.c tables_off: only "0" turns it off
        const char *v = cfg_get("XCX_FAR_ZONE");
        __atomic_store_n(&off, o = v && !strcmp(v, "0"), __ATOMIC_RELAXED);
    }
    return o;
}

void far_zone_prepare(void) {
    if (!is_off()) current();
}

// The world raster's cell for v as main+0x18108c finds it, unclamped: the coordinate truncated to whole meters, then
// divided by 10 toward zero, plus half the size (an arithmetic shift, the game's rounding). The game's conversion
// gives 0 for NaN (the center cell, inside), and a coordinate too large to convert is outside here (-1).
static int64_t game_cell(float v, int32_t size) {
    if (v != v) v = 0;
    if (!(v > -2e9f && v < 2e9f)) return -1;
    int32_t m = (int32_t)v;
    return (int64_t)(m / 10) + ((size + (size < 0)) >> 1);
}

int region_far_zone(Cpu *c) {
    if (is_off()) return 0;
    uint64_t r = c->x[0], p = c->x[1];
    if (!r || !p || !LD64(r + 8)) return 0;
    int32_t w = (int32_t)LD32(r + 16), h = (int32_t)LD32(r + 20);
    uint32_t xb = (uint32_t)LD32(p), zb = (uint32_t)LD32(p + 8);
    float x, z;
    memcpy(&x, &xb, 4);
    memcpy(&z, &zb, 4);
    int64_t col = game_cell(x, w), row = game_cell(z, h);
    if (col >= 0 && col < w && row >= 0 && row < h) return 0;   // inside the world raster: the game's answer
    Chart *ch = current();
    if (!ch) return 0;
    double fc = floor(((double)x - ch->x0) / ch->cell), fr = floor(((double)z - ch->z0) / ch->cell);
    if (!(fc >= 0 && fc < ch->w && fr >= 0 && fr < ch->h)) return 0;
    uint8_t v = ch->cells[(size_t)fr * ch->w + (size_t)fc];
    int known = v && region_known(v);
    // Each region once a boot as answered and once as not set up (a lookup before the world load set the far regions
    // up, then one after), for tests and bug reports: the lookup has many callers (missions, the minimap, the region
    // writer), so logging every change could log several lines a frame.
    uint32_t bit = 1u << (v & 31), *s = &seen[v && !known][v >> 5];
    if (!(__atomic_load_n(s, __ATOMIC_RELAXED) & bit) && !(__atomic_fetch_or(s, bit, __ATOMIC_RELAXED) & bit))
        rt_log("far zone: (%.0f, %.0f) is chart cell %.0f, %.0f: region %u%s", x, z, fc, fr, v,
               !v ? " (not painted: the game's edge cell)"
                  : known ? "" : " (not set up this boot: the game's edge cell)");
    if (!known) return 0;   // not painted, or a region the game has no slot for: the edge cell, as before
    c->x[0] = v;
    return 1;
}
