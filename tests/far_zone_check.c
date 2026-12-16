// Command-line driver for runtime/far_zone.c, for tests/far_zone_test.py: the real file with the rest of the runtime
// stubbed out.
//   far_zone_check X,Z...   asks the world raster's lookup (main+0x18108c, a 2000 x 2000 raster) about each point
//                           and prints "X,Z region N" (the chart answered) or "X,Z game" (left to the game), then
//                           "built 0|1"
// The environment says what the stubs answer:
//   XCX_MOD_DIR        the mods folder
//   XCX_TEST_MODS      the mods the game loaded, highest priority first, joined by ',' (romfs_mods_chart: each one's
//                      romfs/zone/chart.json and romfs/zone/chart/*.json, folder and file names in any case, in the
//                      order of their lower-case names, as the file map has them)
//   XCX_TEST_CHANGED   1: the mods list changed since start-up (romfs_mods_chart -2)
//   XCX_TEST_IDS       region numbers handed out: mod:name=number, joined by ',' (mod_ids_of)
//   XCX_TEST_UNKNOWN   regions this boot did not set up, joined by ',' (region_known: every other one is)
//   XCX_FAR_ZONE       the setting (cfg_get)
// The runtime's log lines are printed as "log <line>". With the argument "prepare" first, far_zone_prepare runs (the
// world load) before the points are asked.
#include "../runtime/far_zone.c"

#include <ctype.h>
#include <stdarg.h>

const char *cfg_get(const char *key) { return getenv(key); }

static int same_ci(const char *a, const char *b) {
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
    return !*a && !*b;
}

typedef struct {
    const char *want;
    int kind;
    char found[400];
    char (*names)[400];
    int n;
} Entry;

static int entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Entry *e = ctx;
    if (kind != e->kind) return 1;
    if (e->want) {
        if (same_ci(name, e->want)) snprintf(e->found, sizeof e->found, "%s", name);
        return 1;
    }
    size_t n = strlen(name);
    if (n > 5 && same_ci(name + n - 5, ".json")) {
        if (e->n == 400) {   // the stub's own limit: a test past it fails here rather than losing files
            fprintf(stderr, "far_zone_check: more than 400 paint files in one mod\n");
            exit(2);
        }
        snprintf(e->names[e->n++], 400, "%s", name);
    }
    return 1;
}

static int by_folded(const void *a, const void *b) {
    const char *x = a, *y = b;
    for (; *x && *y; x++, y++) {
        int d = tolower((unsigned char)*x) - tolower((unsigned char)*y);
        if (d) return d;
    }
    return (unsigned char)*x - (unsigned char)*y;
}

static char *child(const char *dir, const char *want, int kind) {
    Entry e = {want, kind, "", NULL, 0};
    plat_fs_list(dir, entry, &e);
    if (!e.found[0]) return NULL;
    size_t cap = strlen(dir) + strlen(e.found) + 2;
    char *p = malloc(cap);
    snprintf(p, cap, "%s/%s", dir, e.found);
    return p;
}

int romfs_mods_chart(RomfsChartMod *out, int cap) {
    const char *s = getenv("XCX_TEST_MODS"), *dir = getenv("XCX_MOD_DIR");
    if (getenv("XCX_TEST_CHANGED")) return -2;
    int n = 0;
    while (s && *s && n < cap) {
        const char *e = strchr(s, ',');
        char id[65], romfs[1000];
        snprintf(id, sizeof id, "%.*s", (int)(e ? (size_t)(e - s) : strlen(s)), s);
        s = e ? e + 1 : NULL;
        snprintf(romfs, sizeof romfs, "%s/%s/romfs", dir, id);
        char *zone = child(romfs, "zone", PLAT_FS_DIR);
        if (!zone) continue;
        RomfsChartMod *m = &out[n];
        memset(m, 0, sizeof *m);
        snprintf(m->id, sizeof m->id, "%s", id);
        m->manifest = child(zone, "chart.json", PLAT_FS_FILE);
        char *folder = child(zone, "chart", PLAT_FS_DIR);
        if (folder) {
            static char names[400][400];
            Entry en = {NULL, PLAT_FS_FILE, "", names, 0};
            plat_fs_list(folder, entry, &en);
            qsort(names, (size_t)en.n, sizeof names[0], by_folded);
            m->paint = calloc((size_t)en.n + 1, sizeof *m->paint);
            for (int k = 0; k < en.n; k++) {
                size_t pcap = strlen(folder) + strlen(names[k]) + 2;
                m->paint[k] = malloc(pcap);
                snprintf(m->paint[k], pcap, "%s/%s", folder, names[k]);
            }
            m->npaint = en.n;
            free(folder);
        }
        free(zone);
        if (m->manifest || m->npaint) n++;
    }
    return n;
}

void romfs_mods_chart_free(RomfsChartMod *m, int n) {
    for (int i = 0; i < n; i++) {
        for (int k = 0; k < m[i].npaint; k++) free(m[i].paint[k]);
        free(m[i].paint);
        free(m[i].manifest);
    }
}

BdatId *mod_ids_of(const char *mod, int *n) {
    const char *s = getenv("XCX_TEST_IDS");
    BdatId *v = calloc(16, sizeof *v);
    static char names[ROMFS_MODS_MAX][16][64];   // per mod (its index in the started list), so a later call keeps them
    static int calls;
    char (*mine)[64] = names[calls++ % ROMFS_MODS_MAX];
    *n = 0;
    while (v && s && *s && *n < 16) {
        char item[200];
        const char *e = strchr(s, ',');
        snprintf(item, sizeof item, "%.*s", (int)(e ? (size_t)(e - s) : strlen(s)), s);
        s = e ? e + 1 : NULL;
        char *colon = strchr(item, ':'), *eq = strchr(item, '=');
        if (!colon || !eq || strncmp(item, mod, (size_t)(colon - item)) || strlen(mod) != (size_t)(colon - item))
            continue;
        snprintf(mine[*n], sizeof mine[0], "%.*s", (int)(eq - colon - 1), colon + 1);
        v[*n] = (BdatId){.kind = BDAT_ID_REGION, .name = mine[*n], .number = (uint32_t)atoi(eq + 1)};
        (*n)++;
    }
    if (!*n) {
        free(v);
        return NULL;
    }
    return v;
}

int region_known(uint32_t id) {
    const char *s = getenv("XCX_TEST_UNKNOWN");
    while (s && *s) {
        if ((uint32_t)atoi(s) == id) return 0;
        s = strchr(s, ',');
        s = s ? s + 1 : NULL;
    }
    return 1;
}

void rt_mods_shutdown(void) {}   // platform exit's hook

void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("log ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

int main(int argc, char **argv) {
    static uint8_t cells[1];
    static uint8_t raster[24];                  // the game's raster object: cells at +8, width +16, height +20
    uint64_t cp = (uint64_t)(uintptr_t)cells;
    uint32_t side = 2000;
    memcpy(raster + 8, &cp, 8);
    memcpy(raster + 16, &side, 4);
    memcpy(raster + 20, &side, 4);
    static Cpu c;
    int first = 1;
    if (argc > 1 && !strcmp(argv[1], "prepare")) {
        far_zone_prepare();
        printf("prepared, built %d\n", built);
        first = 2;
    }
    for (int i = first; i < argc; i++) {
        float point[3] = {0};                   // x at +0, z at +8
        if (!strcmp(argv[i], "nan")) {
            point[0] = point[2] = NAN;
        } else if (sscanf(argv[i], "%f,%f", &point[0], &point[2]) != 2) {
            return 1;
        }
        c.x[0] = (uint64_t)(uintptr_t)raster;
        c.x[1] = (uint64_t)(uintptr_t)point;
        if (region_far_zone(&c))
            printf("%s region %llu\n", argv[i], (unsigned long long)c.x[0]);
        else
            printf("%s game\n", argv[i]);
    }
    printf("built %d\n", built);
    return 0;
}
