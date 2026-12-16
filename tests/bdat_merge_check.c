// Command-line driver for runtime/bdat_merge.c, for tests/bdat_merge_test.py and for checks against real files.
//   bdat_merge_check ispatch FILE                     1 when FILE is a JSON table of only some rows, else 0
//   bdat_merge_check rewrite FILE...                rebuild every table, print how many differ from the file's own
//   bdat_merge_check merge BASE OUT MOD...            merge (mods highest priority first), print the notes and counts
//                                                     --loose=NAME: NAME has no mod.json; --id=NAME:ID: the id in it
//                                                     when it isn't NAME; --english=NAME:TABLE: its TABLE.json is an
//                                                     English one standing in for another language's
//   bdat_merge_check gimk GAME OUT MOD...             a zone's placement files: each mod's JSON records put on its
//                                                     copy (or the game's), then combined (runtime/gimk_merge.c)
//   bdat_merge_check paint BASE OUT [@NAME=N...] MOD...   the world raster: mods' whole copies (name=file.atr) and
//                                                     paint files (name=file.json) put on BASE; @NAME=N gives region
//                                                     NAME number N for every mod (none given: no names are known);
//                                                     --ids=FILE instead: the numbers handed out, as for merge
//   bdat_merge_check ends BASE TABLES MOD...          where tables end (bdat_merge_row_ends): TABLES as hex hashes
//                                                     joined by ',', MOD as for merge; --declares=NAME:HEX leaves
//                                                     that mod's copy of that table out; prints "end <hex> <row id>"
//   bdat_merge_check chart FILE                       a chart manifest (zone/chart.json, bdat_chart_manifest): prints
//                                                     "chart X0 Z0 CELL W H" or "unmergeable <why>" (exit 2)
// Exit status: 0 done, 2 the files can't be merged (the reason printed), 1 a usage or I/O error.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bdat_merge.h"

static uint8_t *slurp(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = len >= 0 ? malloc((size_t)len + 1) : NULL;
    if (p && fread(p, 1, (size_t)len, f) != (size_t)len) {
        free(p);
        p = NULL;
    }
    fclose(f);
    *n = (size_t)len;
    return p;
}

static void print_note(void *ctx, const char *line) {
    (void)ctx;
    printf("note %s\n", line);
}

// gimk GAME OUT [--ids=FILE] [--zone=N] name=file.gimk|name=records.json ...: a mod's priority is where its name first
// appears; its .json files are put on its .gimk copy if it has one, else on the game's. --zone: the file's zone, as the
// serve takes it from the file's folder (a new 20-byte label's zone in a file with no labels).
static int gimk_main(int argc, char **argv) {
    BdatInput game = {0}, mods[64] = {{0}};
    static const uint8_t *json[64][32];
    static size_t json_n[64][32];
    static const char *json_name[64][32];
    int njson[64] = {0}, n = 0;
    const uint8_t *ids = NULL;
    size_t ids_n = 0;
    uint32_t zone = 0;
    game.name = "game";
    if (!(game.data = slurp(argv[2], &game.size))) return 1;
    for (int a = 4; a < argc; a++) {
        const char *p = argv[a], *eq = strchr(p, '=');
        if (!strncmp(p, "--ids=", 6)) {
            if (!(ids = slurp(p + 6, &ids_n))) return 1;
            continue;
        }
        if (!strncmp(p, "--zone=", 7)) {   // a decimal number as a folder name has it, else refused
            uint64_t z = 0;
            const char *c = p + 7;
            for (; *c >= '0' && *c <= '9' && z <= 0xFFFFFFFFu; c++) z = z * 10 + (uint64_t)(*c - '0');
            if (c == p + 7 || *c || z > 0xFFFFFFFFu) {
                printf("bad --zone: %s\n", p + 7);
                return 1;
            }
            zone = (uint32_t)z;
            continue;
        }
        if (!eq) return 1;
        int k = 0;
        while (k < n && (strlen(mods[k].name) != (size_t)(eq - p) || strncmp(mods[k].name, p, (size_t)(eq - p)))) k++;
        if (k == n) {
            if (n == 64) return 1;
            char *name = malloc((size_t)(eq - p) + 1);
            memcpy(name, p, (size_t)(eq - p));
            name[eq - p] = 0;
            mods[n++].name = name;
        }
        size_t pl = strlen(eq + 1), sz = 0;
        const uint8_t *d = slurp(eq + 1, &sz);
        if (!d) return 1;
        if (pl > 5 && !strcmp(eq + 1 + pl - 5, ".json")) {
            if (njson[k] == 32) return 1;
            const char *slash = strrchr(eq + 1, '/'), *bs = strrchr(eq + 1, '\\');
            json_name[k][njson[k]] = slash > bs ? slash + 1 : bs ? bs + 1 : eq + 1;
            json[k][njson[k]] = d;
            json_n[k][njson[k]++] = sz;
        } else {
            mods[k].data = d;
            mods[k].size = sz;
        }
    }
    for (int k = 0; ids && k < n; k++) mods[k].ids = bdat_merge_ids_from_json(ids, ids_n, mods[k].name, &mods[k].nids);
    // what the serve does (bdat_merge_serve_whole): each mod's JSON files read into its edits (one that can't be used
    // left out with a line), then bdat_gimk_build
    static BdatGimkEdits edits[64];
    for (int k = 0; k < n; k++) {
        edits[k].zone = zone;
        edits[k].no_groups = mods[k].data ? bdat_gimk_group_count(mods[k].data, mods[k].size) <= 0
                                          : bdat_gimk_group_count(game.data, game.size) <= 0;
    }
    for (int k = 0; k < n; k++)
        for (int x = 0; x < njson[k]; x++) {
            char w[400] = "";
            if (bdat_gimk_records_json(json[k][x], json_n[k][x], mods[k].ids, mods[k].nids, &edits[k], w, sizeof w) < 0)
                printf("note left out: %s: its %s: %s\n", mods[k].name, json_name[k][x], w);
        }
    size_t out_n = 0;
    char why[512];
    uint8_t *out = bdat_gimk_build(&game, mods, edits, n, &out_n, print_note, NULL, why, sizeof why);
    if (!out) {
        printf("unmergeable %s\n", why);
        return 2;
    }
    FILE *f = fopen(argv[3], "wb");
    if (!f || fwrite(out, 1, out_n, f) != out_n) return 1;
    fclose(f);
    return 0;
}

// paint: the region names given on the command line (@NAME=N), the same for every mod; each ask is printed with the
// mod's index, so a test sees which mod asked
static char region_names[64][80];
static uint32_t region_numbers[64];
static int region_count;
static int region_name(void *ctx, int mod, const char *name, uint32_t *number) {
    (void)ctx;
    if (!name) {   // a number of the mod's own files: @#N=M gives N the number M
        char own[16];
        snprintf(own, sizeof own, "#%u", *number);
        for (int i = 0; i < region_count; i++)
            if (!strcmp(region_names[i], own)) {
                *number = region_numbers[i];
                return 1;
            }
        return 0;
    }
    printf("name %d %s\n", mod, name);
    for (int i = 0; i < region_count; i++)
        if (!strcmp(region_names[i], name)) {
            *number = region_numbers[i];
            return 1;
        }
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 5 && !strcmp(argv[1], "gimk")) return gimk_main(argc, argv);
    if (argc == 4 && !strcmp(argv[1], "gimk-empty") && strlen(argv[2]) == 4) {   // gimk-empty MAGIC OUT
        size_t n = 0;
        uint8_t *b = bdat_gimk_empty(argv[2], &n);
        FILE *f = b ? fopen(argv[3], "wb") : NULL;
        if (!f || fwrite(b, 1, n, f) != n) return 1;
        fclose(f);
        free(b);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "ispatch")) {   // ispatch FILE: 1 for a table of only some rows, else 0
        size_t n;
        uint8_t *p = slurp(argv[2], &n);
        if (!p) return 1;
        printf("ispatch %d\n", bdat_json_is_patch(p, n));
        free(p);
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "rewrite")) {
        for (int i = 2; i < argc; i++) {
            size_t n;
            uint8_t *p = slurp(argv[i], &n);
            if (!p) return 1;
            printf("rewrite %s %d\n", argv[i], bdat_rewrite_check(p, n));
            free(p);
        }
        return 0;
    }
    if (argc >= 5 && (!strcmp(argv[1], "merge") || !strcmp(argv[1], "ends"))) {
        // name=file.bdat (the mod's full copy) or name=Table.json (one of its tables), any number per name; a mod's
        // priority is where its name first appears
        BdatInput base = {0}, mods[64] = {{0}};
        static BdatJson json[64][256];
        int n = 0;
        const uint8_t *ids = NULL;   // --ids=FILE: the numbers handed out, per mod ({mod: [entry, ...]})
        size_t ids_n = 0;
        base.name = "game";
        if (!(base.data = slurp(argv[2], &base.size))) return 1;
        for (int a = 4; a < argc; a++) {
            const char *p = argv[a], *eq = strchr(p, '=');
            if (!strncmp(p, "--ids=", 6)) {
                if (!(ids = slurp(p + 6, &ids_n))) return 1;
                continue;
            }
            // ends' --declares and a mod with no mod.json: read below, once the mods are known
            if (!strncmp(p, "--declares=", 11) || !strncmp(p, "--loose=", 8) || !strncmp(p, "--id=", 5) ||
                !strncmp(p, "--english=", 10))
                continue;
            if (!eq) return 1;
            char *name = malloc((size_t)(eq - p) + 1);
            memcpy(name, p, (size_t)(eq - p));
            name[eq - p] = 0;
            p = eq + 1;
            int k = 0;
            while (k < n && strcmp(mods[k].name, name)) k++;
            if (k == n) {
                if (n == 64) return 1;
                mods[n].name = mods[n].id = name;
                mods[n].json = json[n];
                n++;
            }
            size_t len = strlen(p), sz;
            const uint8_t *data = slurp(p, &sz);
            if (!data) return 1;
            if (len > 5 && !strcmp(p + len - 5, ".json")) {
                if (mods[k].njson == 256) return 1;
                const char *slash = strrchr(p, '/'), *back = strrchr(p, '\\');
                const char *file = slash && (!back || slash > back) ? slash + 1 : back ? back + 1 : p;
                char *stem = malloc(strlen(file) - 4);
                memcpy(stem, file, strlen(file) - 5);
                stem[strlen(file) - 5] = 0;
                json[k][mods[k].njson++] = (BdatJson){stem, data, sz, 0};
            } else {
                mods[k].data = data;
                mods[k].size = sz;
            }
        }
        for (int k = 0; ids && k < n; k++) mods[k].ids = bdat_merge_ids_from_json(ids, ids_n, mods[k].name, &mods[k].nids);
        for (int a = 4; a < argc; a++)   // --loose=MOD: one with no mod.json
            for (int k = 0; k < n; k++)
                if (!strncmp(argv[a], "--loose=", 8) && !strcmp(argv[a] + 8, mods[k].name)) mods[k].loose = 1;
        for (int a = 4; a < argc; a++) {   // --english=MOD:TABLE: its TABLE.json is an English one standing in
            const char *colon = strncmp(argv[a], "--english=", 10) ? NULL : strchr(argv[a] + 10, ':');
            for (int k = 0; colon && k < n; k++)
                for (int x = 0; x < mods[k].njson; x++)
                    if (strlen(mods[k].name) == (size_t)(colon - argv[a] - 10) &&
                        !memcmp(mods[k].name, argv[a] + 10, strlen(mods[k].name)) && !strcmp(json[k][x].stem, colon + 1))
                        json[k][x].english = 1;
        }
        for (int a = 4; a < argc; a++) {   // --id=MOD:ID: its mod.json's id, where it isn't its name ("": none)
            const char *colon = strncmp(argv[a], "--id=", 5) ? NULL : strchr(argv[a] + 5, ':');
            for (int k = 0; colon && k < n; k++)
                if (strlen(mods[k].name) == (size_t)(colon - argv[a] - 5) &&
                    !memcmp(mods[k].name, argv[a] + 5, strlen(mods[k].name)))
                    mods[k].id = colon + 1;
        }
        if (!strcmp(argv[1], "ends")) {   // argv[3]: the tables
            uint32_t tables[64], ends[64];
            static uint8_t counts[64 * 64];
            int nt = 0;
            for (const char *q = argv[3]; *q && nt < 64;) {
                char *end;
                tables[nt++] = (uint32_t)strtoul(q, &end, 16);
                q = *end == ',' ? end + 1 : end;
            }
            memset(counts, 1, sizeof counts);
            for (int a = 4; a < argc; a++) {
                const char *colon = strncmp(argv[a], "--declares=", 11) ? NULL : strchr(argv[a] + 11, ':');
                if (!colon) continue;
                size_t len = (size_t)(colon - argv[a] - 11);
                uint32_t h = (uint32_t)strtoul(colon + 1, NULL, 16);
                for (int k = 0; k < n; k++)
                    for (int t = 0; t < nt; t++)
                        if (strlen(mods[k].name) == len && !memcmp(mods[k].name, argv[a] + 11, len) && tables[t] == h)
                            counts[k * nt + t] = 0;
            }
            if (!bdat_merge_row_ends(&base, mods, n, tables, nt, counts, ends)) return 2;
            for (int t = 0; t < nt; t++) printf("end %08X %u\n", tables[t], ends[t]);
            return 0;
        }
        size_t out_n = 0;
        BdatSummary s;
        char why[512];
        uint8_t *out = bdat_merge(&base, mods, n, &out_n, &s, print_note, NULL, why, sizeof why);
        if (!out) {
            printf("unmergeable %s\n", why);
            return 2;
        }
        FILE *f = fopen(argv[3], "wb");
        if (!f || fwrite(out, 1, out_n, f) != out_n) return 1;
        fclose(f);
        char file[100] = "merged";
        if (s.file_mode != BDAT_FILE_MERGED)
            snprintf(file, sizeof file, "%s:%s", s.file_mode == BDAT_FILE_WHOLE ? "whole" : "copied",
                     mods[s.file_mod].name);
        printf("summary changed=%d merged=%d whole=%d priority=%d leftout=%d caveat=%d nothing=%d alike=%d file=%s\n", s.tables_changed,
               s.tables_merged, s.tables_whole, s.priority, s.left_out, s.caveats,
               s.adds_nothing, s.partly_alike, file);
        return 0;
    }
    if (argc >= 5 && !strcmp(argv[1], "paint")) {
        BdatInput base = {0}, mods[64] = {{0}};
        static BdatJson json[64][256];
        int n = 0;
        const uint8_t *ids = NULL;   // --ids=FILE: the numbers handed out, per mod ({mod: [entry, ...]})
        size_t ids_n = 0;
        base.name = "game";
        if (!(base.data = slurp(argv[2], &base.size))) return 1;
        for (int a = 4; a < argc; a++) {
            const char *p = argv[a], *eq = strchr(p, '=');
            if (!strncmp(p, "--ids=", 6)) {
                if (!(ids = slurp(p + 6, &ids_n))) return 1;
                continue;
            }
            if (!eq) return 1;
            if (p[0] == '@') {
                if (region_count == 64) return 1;
                snprintf(region_names[region_count], sizeof region_names[0], "%.*s", (int)(eq - p - 1), p + 1);
                region_numbers[region_count++] = (uint32_t)strtoul(eq + 1, NULL, 10);
                continue;
            }
            char *name = malloc((size_t)(eq - p) + 1);
            memcpy(name, p, (size_t)(eq - p));
            name[eq - p] = 0;
            p = eq + 1;
            int k = 0;
            while (k < n && strcmp(mods[k].name, name)) k++;
            if (k == n) {
                if (n == 64) return 1;
                mods[n].name = name;
                mods[n].json = json[n];
                n++;
            }
            size_t len = strlen(p), sz;
            const uint8_t *data = slurp(p, &sz);
            if (!data) return 1;
            if (len > 5 && !strcmp(p + len - 5, ".json")) {
                if (mods[k].njson == 256) return 1;
                const char *slash = strrchr(p, '/'), *back = strrchr(p, '\\');
                const char *file = slash && (!back || slash > back) ? slash + 1 : back ? back + 1 : p;
                char *stem = malloc(strlen(file) - 4);
                memcpy(stem, file, strlen(file) - 5);
                stem[strlen(file) - 5] = 0;
                json[k][mods[k].njson++] = (BdatJson){stem, data, sz, 0};
            } else {
                mods[k].data = data;
                mods[k].size = sz;
            }
        }
        for (int k = 0; ids && k < n; k++) mods[k].ids = bdat_merge_ids_from_json(ids, ids_n, mods[k].name, &mods[k].nids);
        size_t out_n = 0;
        char why[512];
        BdatRegionName names = region_count ? region_name : ids ? bdat_raster_names_from_ids : NULL;
        uint8_t *out = bdat_raster_combine(&base, mods, n, names, region_count ? NULL : mods, &out_n, print_note,
                                           NULL, why, sizeof why);
        if (!out) {
            printf("unmergeable %s\n", why);
            return 2;
        }
        FILE *f = fopen(argv[3], "wb");
        if (!f || fwrite(out, 1, out_n, f) != out_n) return 1;
        fclose(f);
        printf("done\n");
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "chart")) {
        size_t n;
        uint8_t *data = slurp(argv[2], &n);
        double o[2];
        uint32_t cell, w, h;
        char why[300];
        if (!data) return 1;
        if (!bdat_chart_manifest(data, n, o, &cell, &w, &h, why, sizeof why)) {
            printf("unmergeable %s\n", why);
            return 2;
        }
        printf("chart %g %g %u %u %u\n", o[0], o[1], cell, w, h);
        return 0;
    }
    fprintf(stderr, "usage: bdat_merge_check rewrite FILE... | merge BASE OUT MOD... | paint BASE OUT MOD... | "
                    "chart FILE\n");
    return 1;
}
