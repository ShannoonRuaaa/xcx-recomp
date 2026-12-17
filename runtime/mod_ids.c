// Numbers handed out to content mods (docs/mod-ids.md).
//
// A content mod adds things the game finds by number: a map region (its id is a FLD_FieldNameList row id and a byte
// of the world raster), a mod flag (runtime/mod_state.c), a survey reward's claimed index, a new row of a table other
// tables point at by row id (a place name's text, a name condition), a region's set of field objects (a folder's number).
// Two authors who never heard of each other pick the same "free" numbers, and the data table merge would then take
// their rows for the same row. So a mod's mod.json names
// each such thing, and this file gives every name a number no other enabled mod has. (A mod that gives a number of its
// own is not loaded, runtime/mod_strict.c; what the rules below say of one a file uses was made for those.)
// - a name that has a number from an earlier start keeps it while no one else holds it, also when its mod was off in
//   between: numbers stay the same across starts, and turning one mod off never moves another's;
// - a new name gets the number its files use when that is free, else the first free one of its kind; mods higher in
//   priority are served first, so of two mods new to the records that picked the same numbers, the lower one moves
//   (a name already recorded keeps its number, whatever the priority);
// - a region's own number comes before a record of a mod that is off: other files (the zone table, placement files)
//   keep a mod's own region ids, so the mod that is on keeps its land; the one that is off moves when it comes back;
// - records of a mod that is on for names its mod.json no longer declares are dropped (a renamed name takes its
//   number back);
// - region ids 80, 90 and 100 are never handed out (the game's zone table, gimmick/world_info.bin, keys story
//   versions of its zones by them);
// - a region set never gets a number an enabled mod uses for a set of its own by number (a gimmick/<number>/ folder),
//   and one recorded with such a number gets another (it only names a folder and an item list);
// - the numbers are kept in <profile>/mod-ids.txt; when a kind runs out, the oldest records of mods that are off give
//   theirs back.
// The data table merge (runtime/bdat_merge.c) then moves each mod's numbers in its tables before they are combined,
// and the mod state keys its flags and rewards by the numbers given.
#include "mod_ids.h"
#include "cfg.h"
#include "host.h"
#include "mod_state.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint32_t ID_RANGE[BDAT_ID_KINDS][2] = {
    {24, 255},           // regions past the game's 24 segment slots (ids 0-23); the world raster holds a byte
    {MOD_FLAG_FIRST, 0xFDFF},              // mod flags (mod_state.h MOD_IS_FLAG), but for 0xFE00-0xFEFF: a mod
                                           // region's own discovery flag, 0xFE00 + its id (runtime/regions.c)
    {MOD_REWARD_FIRST, 0xFFFF},            // mod survey reward rows (a 16-bit flag_index)
    {0, 0xFFFF},         // rows: from the row's own number up (they come after the game's)
    {MOD_SITE_FIRST, MOD_SITE_LAST},       // FrontierNav sites: the FrontierNav manager's rows past the game's
    {MOD_SET_FIRST, MOD_SET_GIVEN_LAST},   // region sets: past the game's gimmick/ folders, under the rewards and flags
};

// the check for numbers a mod gives what it adds (bdat_merge.c strict_col) looks from the same ones up
_Static_assert(BDAT_SITE_NEW == MOD_SITE_FIRST && BDAT_REWARD_NEW == MOD_REWARD_FIRST && BDAT_FLAG_NEW == MOD_FLAG_FIRST &&
               BDAT_FLAG_NONE == MOD_FLAG_NONE, "the mods' ranges");

static int id_kind_of(const char *s, size_t n) {
    for (int k = 0; k < BDAT_ID_KINDS; k++)
        if (strlen(bdat_id_kind_name(k)) == n && !memcmp(bdat_id_kind_name(k), s, n)) return k;
    return -1;
}

// ---- the records file

// One line of the records file into *r: "<kind> <table> <number> <mod> <name>", the name the rest after one space, as
// written. 0 when it doesn't read so or holds a number outside its kind's range (a hand edit, a damaged file).
static int parse_line(const char *line, ModIdRecord *r) {
    char kind[16], table[16], num[16], mod[64], *end;
    int at = 0;
    if (sscanf(line, "%15s %15s %15s %63s%n", kind, table, num, mod, &at) != 4 || line[at] != ' ' || !line[at + 1])
        return 0;
    at++;
    int k = id_kind_of(kind, strlen(kind));
    unsigned long long v = strtoull(num, &end, 10);
    int known = k >= 0;   // a kind of a later build: kept as written, holding nothing here
    if (num[0] < '0' || num[0] > '9' || *end || v > 0xFFFFFFFFu ||
        (known && (v < ID_RANGE[k][0] || v > ID_RANGE[k][1])) || strlen(line + at) >= sizeof r->name)
        return 0;
    memset(r, 0, sizeof *r);
    snprintf(r->mod, sizeof r->mod, "%s", mod);
    if (!known) {
        snprintf(r->other, sizeof r->other, "%s", kind);
        r->kind = 0xFF;
        r->table = strcmp(table, "-") ? (uint32_t)strtoul(table, NULL, 16) : 0;
        r->number = (uint32_t)v;
        snprintf(r->name, sizeof r->name, "%s", line + at);
        return 1;
    }
    r->kind = (uint8_t)k;
    r->number = (uint32_t)v;
    r->table = k == BDAT_ID_ROW && strcmp(table, "-") ? (uint32_t)strtoul(table, NULL, 16) : 0;
    snprintf(r->name, sizeof r->name, "%s", line + at);
    return 1;
}

int mod_ids_parse(const char *text, size_t len, ModIdRecord *recs, int cap, int *bad) {
    int n = 0;
    *bad = 0;
    const char *p = text, *end = text + len;
    if (len >= 3 && !memcmp(p, "\xEF\xBB\xBF", 3)) p += 3;   // a byte order mark (an editor's)
    while (p < end && n < cap) {
        const char *nl = memchr(p, '\n', (size_t)(end - p)), *e = nl ? nl : end;
        char line[400];
        size_t ln = (size_t)(e - p);
        if (ln && p[ln - 1] == '\r') ln--;
        if (ln && p[0] != '#') {
            if (ln < sizeof line) {
                memcpy(line, p, ln);
                line[ln] = 0;
            }
            if (ln < sizeof line && parse_line(line, &recs[n])) n++;
            else (*bad)++;
        }
        p = nl ? nl + 1 : end;
    }
    return n;
}

char *mod_ids_format(const ModIdRecord *recs, int n) {
    size_t cap = 256 + (size_t)n * 200, w = 0;
    char *o = malloc(cap);
    if (!o) return NULL;
    w += (size_t)snprintf(o + w, cap - w, "# Numbers handed out to content mods (docs/mod-ids.md): kind, table, number, "
                                          "mod, name.\n# A name keeps its number for as long as it is listed here.\n");
    for (int i = 0; i < n; i++) {
        char table[12] = "-";
        int other = recs[i].kind == 0xFF;
        if (recs[i].kind == BDAT_ID_ROW || (other && recs[i].table))
            snprintf(table, sizeof table, "%08X", recs[i].table);
        const char *kind = other ? recs[i].other : bdat_id_kind_name(recs[i].kind);
        w += (size_t)snprintf(o + w, cap - w, "%s %s %u %s %s\n", kind, table, recs[i].number, recs[i].mod,
                              recs[i].name);
    }
    return o;
}

// ---- the rules

typedef struct { uint8_t *bits; } Taken;   // per (kind, table): numbers held, 65536 bits

static int same_key(const ModIdRecord *r, const char *mod, uint8_t kind, uint32_t table, const char *name) {
    return r->kind == kind && r->table == table && !strcmp(r->mod, mod) && !strcmp(r->name, name);
}

static void logf_(ModIdLog log, void *ctx, int kind, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void logf_(ModIdLog log, void *ctx, int kind, const char *fmt, ...) {
    if (!log) return;
    char line[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    log(ctx, kind, line);
}

// Whether no name may hold number v of kind: a region id the zone table uses, a set number a mod picked itself.
static int held_back(int kind, uint32_t v, const uint32_t *sets, int nsets) {
    if (kind == BDAT_ID_REGION) return BDAT_REGION_RESERVED(v);
    for (int i = 0; kind == BDAT_ID_SET && i < nsets; i++)
        if (sets[i] == v) return 1;
    return 0;
}

int mod_ids_assign(const ModManifest *mods, int n, const uint32_t *sets, int nsets, ModIdRecord *recs, int *nrecs,
                   int cap, uint32_t **numbers, ModIdLog log, void *ctx) {
    // the (kind, table) pairs the enabled mods declare, each with its bit set of numbers held (records of other pairs
    // hold nothing anyone here asks for); past 256 pairs a pair's names get none (said in pass 1)
    typedef struct { uint8_t kind; uint32_t table; uint8_t *bits; } Space;
    Space sp[256];
    int nsp = 0, ok = 0, nrow_sp = 0;
    int *holder = NULL;
    for (int i = 0; i < n; i++)
        for (int d = 0; d < mods[i].n; d++) {
            numbers[i][d] = UINT32_MAX;
            const ModIdDecl *e = &mods[i].decls[d];
            uint32_t table = e->kind == BDAT_ID_ROW ? e->table : 0;
            int have = 0;
            for (int s_ = 0; s_ < nsp && !have; s_++) have = sp[s_].kind == e->kind && sp[s_].table == table;
            // the kinds without a table are always made (below 256 whatever the rows' order); rows take the rest
            int room = e->kind != BDAT_ID_ROW || nrow_sp < 256 - (BDAT_ID_KINDS - 1);
            if (have || !room) continue;
            nrow_sp += e->kind == BDAT_ID_ROW;
            if (!(sp[nsp].bits = calloc(65536 / 8, 1))) goto done;
            sp[nsp].kind = e->kind;
            sp[nsp++].table = table;
        }
    // a mod that is on: its records of names it no longer declares go (a renamed name takes its number back)
    for (int r = 0; r < *nrecs;) {
        int on = -1, kept = 0;
        for (int i = 0; i < n && on < 0; i++)
            if (!strcmp(mods[i].id, recs[r].mod)) on = i;
        for (int d = 0; on >= 0 && d < mods[on].n && !kept; d++) {
            const ModIdDecl *e = &mods[on].decls[d];
            kept = same_key(&recs[r], mods[on].id, e->kind, e->kind == BDAT_ID_ROW ? e->table : 0, e->name);
        }
        if (on < 0 || kept || recs[r].kind == 0xFF) {
            r++;
            continue;
        }
        logf_(log, ctx, 0, "mod ids: %s: %s \"%s\" is no longer in its mod.json; %u is free again", recs[r].mod,
              bdat_id_kind_name(recs[r].kind), recs[r].name, recs[r].number);
        memmove(&recs[r], &recs[r + 1], (size_t)(*nrecs - r - 1) * sizeof *recs);
        (*nrecs)--;
    }
#define SPACE(K, T, OUT)                                                                                              \
    do {                                                                                                              \
        OUT = NULL;                                                                                                   \
        for (int s_ = 0; s_ < nsp; s_++)                                                                              \
            if (sp[s_].kind == (K) && sp[s_].table == (T)) OUT = sp[s_].bits;                                         \
    } while (0)
#define HAS(B, X) ((B)[(X) >> 3] >> ((X) & 7) & 1)
#define SET(B, X) ((B)[(X) >> 3] |= (uint8_t)(1u << ((X) & 7)))
#define CLR(B, X) ((B)[(X) >> 3] &= (uint8_t)~(1u << ((X) & 7)))
    // region ids the game's zone table keys story versions by (BDAT_REGION_RESERVED) and the set numbers mods picked
    // themselves are never handed out: marked taken before any record holds them, and a record of one (written before
    // it was kept back, or before that mod was on) is dropped, so its name gets a free number below
    {
        uint8_t *b;
        SPACE(BDAT_ID_REGION, 0, b);
        for (uint32_t v = ID_RANGE[BDAT_ID_REGION][0]; b && v <= ID_RANGE[BDAT_ID_REGION][1]; v++)
            if (BDAT_REGION_RESERVED(v)) SET(b, v);
        SPACE(BDAT_ID_SET, 0, b);
        for (int i = 0; b && i < nsets; i++)
            if (sets[i] <= 0xFFFF) SET(b, sets[i]);
        for (int r = 0; r < *nrecs;) {
            if (!held_back(recs[r].kind, recs[r].number, sets, nsets)) {
                r++;
                continue;
            }
            logf_(log, ctx, 1, "mod ids: %s's %s \"%s\" gives up %u (%s)", recs[r].mod,
                  bdat_id_kind_name(recs[r].kind), recs[r].name, recs[r].number,
                  recs[r].kind == BDAT_ID_REGION ? "the game's zone table uses it"
                                                 : "a mod has files in gimmick/ under that number");
            memmove(&recs[r], &recs[r + 1], (size_t)(*nrecs - r - 1) * sizeof *recs);
            (*nrecs)--;
        }
    }
    // who holds a number: the first record of it
    if (!(holder = malloc((size_t)(cap ? cap : 1) * sizeof *holder))) goto done;
    for (int r = 0; r < *nrecs; r++) {
        uint8_t *b;
        SPACE(recs[r].kind, recs[r].table, b);
        holder[r] = b && recs[r].number <= 0xFFFF && !HAS(b, recs[r].number);
        if (holder[r]) SET(b, recs[r].number);
    }
    // 1. a name with a record keeps its number (when that record is the number's holder)
    for (int i = 0; i < n; i++)
        for (int d = 0; d < mods[i].n; d++) {
            const ModIdDecl *e = &mods[i].decls[d];
            uint32_t table = e->kind == BDAT_ID_ROW ? e->table : 0;
            for (int r = 0; r < *nrecs; r++)
                if (holder[r] && same_key(&recs[r], mods[i].id, e->kind, table, e->name)) {
                    numbers[i][d] = recs[r].number;
                    break;
                }
        }
    // 2. the rest, highest priority first: its own number when free, else the first free one. Every name whose own
    // number is free keeps it first (pass 0, all mods), so a name that moves never pushes another name, of its own mod
    // or a lower one, off a number its files use (pass 1 hands out the rest)
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < n; i++)
        for (int d = 0; d < mods[i].n; d++) {
            const ModIdDecl *e = &mods[i].decls[d];
            if (numbers[i][d] != UINT32_MAX) continue;
            uint32_t table = e->kind == BDAT_ID_ROW ? e->table : 0, lo = ID_RANGE[e->kind][0], hi = ID_RANGE[e->kind][1];
            uint8_t *b;
            SPACE(e->kind, table, b);
            if (!b) {
                if (pass)
                    logf_(log, ctx, 2, "mod ids: %s: %s \"%s\" gets no number (the mods declare rows of more than %d "
                          "tables)", mods[i].id, bdat_id_kind_name(e->kind), e->name, 256 - BDAT_ID_KINDS + 1);
                continue;
            }
            // a row from its own number up: rows come after the game's, and a row's own number is past the game's last
            // row whenever its mod is right (the merge, which knows where that is, refuses one that isn't), so another
            // mod's wrong number never sends this one among the game's rows. A row without one from where its table
            // ends (ModIdDecl.end), and none while that is not known yet (it waits for the merge: mod_ids_rows_end)
            if (e->kind == BDAT_ID_ROW) {
                if (!e->has_local && !e->end) continue;
                if (!e->has_local && e->end == MOD_IDS_END_UNKNOWN) {
                    if (pass)
                        logf_(log, ctx, 2, "mod ids: %s: row \"%s\" gets no number (where table %08X ends is not "
                              "known: no mod has a JSON table of it, or its file could not be read)", mods[i].id,
                              e->name, e->table);
                    continue;
                }
                lo = e->has_local ? e->local : e->end;
            }
            uint32_t num = e->has_local ? e->local : UINT32_MAX;
            if (pass == 0 && e->kind == BDAT_ID_REGION && num >= lo && num <= hi && HAS(b, num)) {
                // a region's own number held by a record of a mod that is off: it gives way (see the top)
                for (int r = 0; r < *nrecs; r++) {
                    if (!holder[r] || recs[r].kind != BDAT_ID_REGION || recs[r].number != num) continue;
                    int on = 0;
                    for (int i2 = 0; i2 < n && !on; i2++) on = !strcmp(mods[i2].id, recs[r].mod);
                    if (on) break;
                    logf_(log, ctx, 1, "mod ids: %s's region \"%s\" gives %u to %s (its mod is off)", recs[r].mod,
                          recs[r].name, num, mods[i].id);
                    memmove(&recs[r], &recs[r + 1], (size_t)(*nrecs - r - 1) * sizeof *recs);
                    memmove(&holder[r], &holder[r + 1], (size_t)(*nrecs - r - 1) * sizeof *holder);
                    (*nrecs)--;
                    CLR(b, num);
                    break;
                }
            }
            int own_free = num != UINT32_MAX && num >= lo && num <= hi && !HAS(b, num);
            if (pass == 0 && !own_free) continue;
            if (!own_free) {
                num = UINT32_MAX;
                for (uint32_t x = lo; x <= hi && num == UINT32_MAX; x++)
                    if (!HAS(b, x)) num = x;
                if (num == UINT32_MAX) {
                    // run out: the oldest record of a mod that is off gives its number back
                    for (int r = 0; r < *nrecs && num == UINT32_MAX; r++) {
                        int on = 0;
                        for (int i2 = 0; i2 < n && !on; i2++) on = !strcmp(mods[i2].id, recs[r].mod);
                        if (on || recs[r].kind != e->kind || recs[r].table != table || !holder[r] || recs[r].number < lo ||
                            recs[r].number > hi)
                            continue;
                        num = recs[r].number;
                        logf_(log, ctx, 1, "mod ids: %s's %s \"%s\" gives back %u (its mod is off)", recs[r].mod,
                              bdat_id_kind_name(recs[r].kind), recs[r].name, num);
                        memmove(&recs[r], &recs[r + 1], (size_t)(*nrecs - r - 1) * sizeof *recs);
                        memmove(&holder[r], &holder[r + 1], (size_t)(*nrecs - r - 1) * sizeof *holder);
                        (*nrecs)--;
                        CLR(b, num);
                    }
                }
                if (num == UINT32_MAX) {
                    logf_(log, ctx, 2, "mod ids: %s: %s \"%s\" gets no number (none is free)", mods[i].id,
                          bdat_id_kind_name(e->kind), e->name);
                    continue;
                }
                if (e->has_local)
                    logf_(log, ctx, 1, "mod ids: %s: %s \"%s\" moves from %u to %u", mods[i].id,
                          bdat_id_kind_name(e->kind), e->name, e->local, num);
            }
            if (*nrecs >= cap) goto done;
            SET(b, num);
            numbers[i][d] = num;
            ModIdRecord rec = {{0}, e->kind, table, {0}, num, {0}};
            snprintf(rec.mod, sizeof rec.mod, "%s", mods[i].id);
            snprintf(rec.name, sizeof rec.name, "%s", e->name);
            holder[*nrecs] = 1;
            recs[(*nrecs)++] = rec;
        }
    ok = 1;
done:
    free(holder);
    for (int s = 0; s < nsp; s++) free(sp[s].bits);
    return ok;
#undef SPACE
#undef HAS
#undef SET
#undef CLR
}

// ---- the labels of the mods' locations (docs/mod-ids.md, "Labels of new locations")

int mod_ids_labels(const ModManifest *mods, int n, uint32_t *const *numbers, uint8_t **taken, ModIdLog log, void *ctx) {
    size_t total = 0, cap = 16;
    for (int i = 0; i < n; i++)
        for (int d = 0; d < mods[i].n; d++)
            total += bdat_is_location(mods[i].decls[d].kind, mods[i].decls[d].table);
    if (!total) return 1;
    while (cap < 2 * total) cap *= 2;
    typedef struct { uint32_t key; int mod, decl; } Slot;   // by key, open addressing; decl -1: free
    Slot *t = malloc(cap * sizeof *t);
    if (!t) return 0;
    for (size_t x = 0; x < cap; x++) t[x].decl = -1;
    for (int i = 0; i < n; i++)
        for (int d = 0; d < mods[i].n; d++) {
            const ModIdDecl *e = &mods[i].decls[d];
            if (!bdat_is_location(e->kind, e->table) || numbers[i][d] == UINT32_MAX) continue;
            char label[16];
            bdat_label_of(mods[i].id, e->name, label);
            uint32_t key = bdat_merge_name_hash(label, strlen(label));
            size_t x = key & (cap - 1);
            while (t[x].decl >= 0 && t[x].key != key) x = (x + 1) & (cap - 1);
            if (t[x].decl < 0) {
                t[x] = (Slot){key, i, d};
                continue;
            }
            const ModManifest *o = &mods[t[x].mod];
            if (t[x].mod == i && !strcmp(o->decls[t[x].decl].name, e->name)) continue;   // the name given twice
            taken[i][d] = 1;
            logf_(log, ctx, 2, "mod ids: %s: \"@label:%s\" can't be used: its key is that of %s's \"%s\"; give it "
                  "another name", mods[i].id, e->name, o->id, o->decls[t[x].decl].name);
        }
    free(t);
    return 1;
}

// ---- the enabled mods' hand-out

#define REC_CAP 16384
static PlatMutex ids_lock = PLAT_MUTEX_INIT;
static uint32_t ids_gen;            // romfs_mods_generation() the hand-out is for
static int ids_have;                // a hand-out was made
static int ids_again;               // set by mod_ids_rows_end: hand out again with the same mods
static uint32_t ids_serial;         // bumped by every hand-out; read without the lock (mod_ids_generation)
// Where the tables of rows without a number end, as the merges of this generation found them (mod_ids_rows_end)
#define ENDS_CAP 256
typedef struct { uint32_t table, end; } IdsEnd;
static IdsEnd ids_ends[ENDS_CAP];
static int ids_nends;
static ModManifest *ids_man;        // per enabled mod with a mod.json, priority order
static uint32_t **ids_nums;
static struct { char folder[65], id[64]; } ids_all[ROMFS_MODS_MAX];   // every enabled mod with a mod.json
static int ids_nall;
static uint8_t **ids_taken;     // 1: a location whose label's key another's has (mod_ids_labels)
static char (*ids_folder)[65];  // each one's folder (its id in romfs-enabled.txt, which mod.json's "id" may rename)
static int ids_nman;
static char (*ids_status)[200];
static int *ids_status_kind, ids_nstatus, ids_status_cap;

static void ids_on_log(void *ctx, int kind, const char *line) {
    (void)ctx;
    rt_log("%s", line);
    if (ids_nstatus == 511) {
        line = "more lines than the Mods tab shows: the log has them all";
        kind = 0;
    }
    if (ids_nstatus < 512) {
        if (ids_nstatus == ids_status_cap) {   // grown 64 lines at a time
            int c = ids_status_cap + 64;
            char (*s)[200] = realloc(ids_status, (size_t)c * sizeof *ids_status);
            if (s) ids_status = s;
            int *k = s ? realloc(ids_status_kind, (size_t)c * sizeof *ids_status_kind) : NULL;
            if (k) {
                ids_status_kind = k;
                ids_status_cap = c;
            }
        }
        if (ids_nstatus < ids_status_cap) {
            const char *t = !strncmp(line, "mod ids: ", 9) ? line + 9 : line;
            snprintf(ids_status[ids_nstatus], sizeof ids_status[0], "%s", t);
            ids_status_kind[ids_nstatus++] = kind;
        }
    }
}

static void ids_forget(void) {
    for (int i = 0; i < ids_nman; i++) {
        mod_manifest_free(&ids_man[i]);
        free(ids_nums[i]);
        free(ids_taken[i]);
    }
    free(ids_man);
    free(ids_nums);
    free(ids_taken);
    free(ids_folder);
    ids_folder = NULL;
    ids_man = NULL;
    ids_nums = NULL;
    ids_taken = NULL;
    ids_nman = 0;
    ids_nall = 0;
    ids_nstatus = 0;
}

// Made again when the mods changed (romfs_mods.c rebuilt its map: the enabled list changed, or a mod was updated in
// place, which bumps its generation): their mod.json files, the records, the hand-out, the records written back.
// Otherwise nothing is read: the callers ask on every data table open and for every declaration.
// 0 when nothing changed (ids_refresh_locked bumps the serial only after a hand-out that ran, numbers in place).
static int ids_hand_out(void) {
    uint32_t g = romfs_mods_generation();
    if (ids_have && g == ids_gen && !ids_again) return 0;
    if (!ids_have || g != ids_gen) ids_nends = 0;   // other mods: their copies end elsewhere
    ids_have = 1;
    ids_again = 0;
    ids_gen = g;
    ids_forget();
    static char ids[ROMFS_MODS_MAX][65];
    int n = romfs_mods_numbered(ids, ROMFS_MODS_MAX);
    ids_man = calloc((size_t)(n ? n : 1), sizeof *ids_man);
    ids_nums = calloc((size_t)(n ? n : 1), sizeof *ids_nums);
    ids_taken = calloc((size_t)(n ? n : 1), sizeof *ids_taken);
    ids_folder = calloc((size_t)(n ? n : 1), sizeof *ids_folder);
    if (!ids_man || !ids_nums || !ids_taken || !ids_folder) return 1;
    for (int i = 0; i < n; i++) {
        ModManifest m;
        if (mod_manifest_read(ids[i], &m) != 1) continue;
        snprintf(ids_all[ids_nall].folder, sizeof ids_all[0].folder, "%s", ids[i]);
        snprintf(ids_all[ids_nall++].id, sizeof ids_all[0].id, "%s", m.id);
        int dup = 0;
        for (int j = 0; j < ids_nman && !dup; j++) dup = !strcmp(ids_man[j].id, m.id);
        if (dup)
            rt_log("mod ids: %s/mod.json: id %s is a mod's higher in the list; this one gets no numbers", ids[i], m.id);
        if (dup || !(ids_nums[ids_nman] = malloc((size_t)(m.n ? m.n : 1) * sizeof **ids_nums)) ||
            !(ids_taken[ids_nman] = calloc((size_t)(m.n ? m.n : 1), 1))) {
            free(ids_nums[ids_nman]);
            ids_nums[ids_nman] = NULL;
            mod_manifest_free(&m);
            continue;
        }
        for (int d = 0; d < m.n; d++) {
            ids_nums[ids_nman][d] = UINT32_MAX;   // none until the hand-out runs
            for (int x = 0; x < ids_nends && m.decls[d].kind == BDAT_ID_ROW && !m.decls[d].has_local; x++)
                if (ids_ends[x].table == m.decls[d].table) m.decls[d].end = ids_ends[x].end;
        }
        snprintf(ids_folder[ids_nman], sizeof ids_folder[0], "%s", ids[i]);
        ids_man[ids_nman++] = m;
    }
    if (!ids_nman) return 1;
    const RtConfig *cfg = rt_config();
    char path[1200] = "";
    if (cfg && cfg->profile) snprintf(path, sizeof path, "%s/mod-ids.txt", cfg->profile);
    ModIdRecord *recs = malloc(REC_CAP * sizeof *recs);
    if (!recs) return 1;
    uint64_t size = 0;
    char *text = path[0] ? (char *)plat_file_read(path, &size) : NULL;
    int bad = 0, nrecs = text ? mod_ids_parse(text, (size_t)size, recs, REC_CAP, &bad) : 0;
    if (!text && path[0] && plat_file_exists(path) && plat_file_size(path) != 0) {   // (an empty one: no records)
        // there but not readable (locked, an I/O error): numbers from no records this run, and the file never written
        // over, so the numbers it keeps come back next time
        rt_log("mod ids: %s can't be read; this run hands out numbers without it and leaves it as it is", path);
        path[0] = 0;
    } else if (bad && path[0]) {
        // lines it can't read (a hand edit, a damaged file): kept as <file>.bad before the file is written again
        char badp[1300];
        snprintf(badp, sizeof badp, "%s.bad", path);
        rt_log("mod ids: %s: %d line(s) not read as records; the file as it was is kept as %s", path, bad, badp);
        if (!plat_file_write_atomic(badp, text, (size_t)size)) path[0] = 0;
    }
    if (nrecs == REC_CAP) {   // a file cut short here: never written back over (its later records would be lost)
        rt_log("mod ids: %s has %d records or more; only those are used, and the file is left as it is", path, REC_CAP);
        path[0] = 0;
    }
    // room for every name of the mods that are on: the oldest records of mods that are off go first
    int need = 0, dropped = 0;
    for (int i = 0; i < ids_nman; i++) need += ids_man[i].n;
    if (nrecs + need > REC_CAP)   // close: only the names without a record need one
        for (int i = 0; i < ids_nman; i++)
            for (int d = 0; d < ids_man[i].n; d++) {
                const ModIdDecl *e = &ids_man[i].decls[d];
                for (int r = 0; r < nrecs; r++)
                    if (same_key(&recs[r], ids_man[i].id, e->kind, e->kind == BDAT_ID_ROW ? e->table : 0, e->name)) {
                        need--;
                        break;
                    }
            }
    for (int r = 0; r < nrecs && nrecs + need > REC_CAP;) {
        int on = 0;
        for (int i = 0; i < ids_nman && !on; i++) on = !strcmp(ids_man[i].id, recs[r].mod);
        if (on) {
            r++;
            continue;
        }
        memmove(&recs[r], &recs[r + 1], (size_t)(nrecs - r - 1) * sizeof *recs);
        nrecs--;
        dropped++;
    }
    if (dropped)
        rt_log("mod ids: %d record(s) of mods that are off dropped to make room (%d at most)", dropped, REC_CAP);
    int read = nrecs, wrote = 0;
    uint32_t sets[256];   // the set numbers the mods' files use as they are
    int nsets = romfs_mods_set_folders(sets, 256);
    if (!mod_ids_assign(ids_man, ids_nman, sets, nsets, recs, &nrecs, REC_CAP, ids_nums, ids_on_log, NULL)) {
        // out of memory or room (REC_CAP records): the names handed out so far keep their numbers this run, the rest
        // get none (each said by the lines above as "gets no number" only when a range ran out)
        rt_log("mod ids: the hand-out stopped early (out of memory, or more than %d records in %s); some names got no "
               "number this run and the records are not written", REC_CAP, path[0] ? path : "(no profile)");
    } else {
        char *after = mod_ids_format(recs, nrecs);
        // written when it differs from the file as read (records changed, or lines it doesn't keep: comments, CRs,
        // lines kept in .bad), so an unchanged hand-out never rewrites it
        // (under ids_lock, which data table opens and the Mods tab wait on: a synced write of a few milliseconds, only
        // when the enabled mods changed and a number with them)
        if (after && path[0] && (!text || strcmp(text, after))) {
            wrote = plat_file_write_atomic(path, after, strlen(after)) != 0;
            if (!wrote) rt_log("mod ids: %s can't be written; the numbers given this run may differ next time", path);
        }
        free(after);
    }
    if (!mod_ids_labels(ids_man, ids_nman, ids_nums, ids_taken, ids_on_log, NULL))
        rt_log("mod ids: out of memory: the locations' labels are not checked against each other");
    for (int i = 0; i < ids_nman; i++)
        for (int d = 0; d < ids_man[i].n; d++) {
            const ModIdDecl *e = &ids_man[i].decls[d];
            if (!bdat_is_location(e->kind, e->table) || ids_taken[i][d] || ids_nums[i][d] == UINT32_MAX)
                continue;
            char label[16];
            bdat_label_of(ids_man[i].id, e->name, label);
            rt_log("mod ids: %s: \"@label:%s\" is %s", ids_man[i].id, e->name, label);
        }
    rt_log("mod ids: %d mod(s) with a mod.json; %s: %d record(s) read, %d now%s", ids_nman, path[0] ? path : "(no profile)",
           read, nrecs, wrote ? ", written" : "");
    free(text);
    free(recs);
    return 1;
}

// The serial moves once the numbers are in place: the mod state reads them again when it sees it move
// (runtime/mod_state.c, mod_state_update), and by then this hand-out no longer holds the lock.
static void ids_refresh_locked(void) {
    if (ids_hand_out()) __atomic_add_fetch(&ids_serial, 1, __ATOMIC_RELEASE);
}

static void ids_refresh(void) {
    plat_mutex_lock(&ids_lock);
    ids_refresh_locked();
    plat_mutex_unlock(&ids_lock);
}

void mod_ids_refresh(void) { ids_refresh(); }

// Without the lock: the mod state asks twice a second on the frame thread, and a hand-out in progress (a merge's)
// must not hold it up. 0 until the first hand-out (ids_serial starts at 0 and is bumped by each).
uint32_t mod_ids_generation(void) { return __atomic_load_n(&ids_serial, __ATOMIC_ACQUIRE); }

// By mod.json's id (the mod state's name for a mod) or by its folder (the mods list's and the merge's).
static int ids_find(const char *mod, int folder) {
    for (int i = 0; i < ids_nman; i++)
        if (!strcmp(folder ? ids_folder[i] : ids_man[i].id, mod)) return i;
    return -1;
}

int mod_ids_number(const char *mod, int kind, const char *name, uint32_t *out) {
    plat_mutex_lock(&ids_lock);
    if (!ids_have) ids_refresh_locked();   // a later change: the caller's next mod_ids_refresh (mod_ids.h)
    int i = ids_find(mod, 0), ok = 0;
    for (int d = 0; i >= 0 && d < ids_man[i].n && !ok; d++) {
        const ModIdDecl *e = &ids_man[i].decls[d];
        if (e->kind == kind && !strcmp(e->name, name) &&
            ids_nums[i][d] != UINT32_MAX) {
            *out = ids_nums[i][d];
            ok = 1;
        }
    }
    plat_mutex_unlock(&ids_lock);
    return ok;
}

int mod_ids_rows_waiting(const char *mod, uint32_t *tables, int cap) {
    ids_refresh();
    plat_mutex_lock(&ids_lock);
    int one = mod ? ids_find(mod, 1) : -1, n = 0;
    for (int i = mod ? one : 0; i >= 0 && i < ids_nman && (!mod || i == one); i++)
        for (int d = 0; d < ids_man[i].n; d++) {
            const ModIdDecl *e = &ids_man[i].decls[d];
            if (e->kind != BDAT_ID_ROW || e->has_local || e->end || ids_nums[i][d] != UINT32_MAX) continue;
            int have = 0;
            for (int x = 0; x < n && !have; x++) have = tables[x] == e->table;
            if (!have && n < cap) tables[n++] = e->table;
        }
    plat_mutex_unlock(&ids_lock);
    return n;
}

int mod_ids_declares_rows(const char *mod, uint32_t table) {
    plat_mutex_lock(&ids_lock);
    int i = ids_find(mod, 1), yes = 0;
    for (int d = 0; i >= 0 && d < ids_man[i].n && !yes; d++)
        yes = ids_man[i].decls[d].kind == BDAT_ID_ROW && ids_man[i].decls[d].table == table;
    plat_mutex_unlock(&ids_lock);
    return yes;
}

void mod_ids_rows_end(const uint32_t *tables, const uint32_t *ends, int n, uint32_t gen) {
    plat_mutex_lock(&ids_lock);
    ids_refresh_locked();
    if (gen != ids_gen) n = 0;   // found for other mods (the list changed while they were looked at): dropped
    int changed = 0;
    for (int i = 0; i < n; i++) {
        if (!ends[i]) continue;
        int x = 0;
        while (x < ids_nends && ids_ends[x].table != tables[i]) x++;
        if (x == ids_nends) {
            if (ids_nends == ENDS_CAP) {   // past 256 tables: their rows wait, with no number
                rt_log("mod ids: table %08X: rows named without an id get no number (mods name rows of more than %d "
                       "tables without one)", tables[i], ENDS_CAP);
                continue;
            }
            ids_ends[ids_nends++] = (IdsEnd){tables[i], 0};
        }
        uint32_t was = ids_ends[x].end;   // an end not known only stands where none is; a known one replaces it
        if (ends[i] == MOD_IDS_END_UNKNOWN ? !was : ends[i] > was || was == MOD_IDS_END_UNKNOWN) {
            if (ends[i] != MOD_IDS_END_UNKNOWN)
                rt_log("mod ids: table %08X: rows named without an id are numbered from row %u", tables[i], ends[i]);
            ids_ends[x].end = ends[i];
            changed = 1;
        }
    }
    if (changed) {
        ids_again = 1;
        ids_refresh_locked();
    }
    plat_mutex_unlock(&ids_lock);
}

int mod_ids_id_of(const char *folder, char out[64]) {
    ids_refresh();
    plat_mutex_lock(&ids_lock);
    out[0] = 0;
    for (int i = 0; i < ids_nall && !out[0]; i++)
        if (!strcmp(ids_all[i].folder, folder)) snprintf(out, 64, "%s", ids_all[i].id);
    plat_mutex_unlock(&ids_lock);
    return out[0] != 0;
}

BdatId *mod_ids_of(const char *mod, int *n) {
    ids_refresh();
    plat_mutex_lock(&ids_lock);
    BdatId *out = NULL;
    *n = 0;
    int i = ids_find(mod, 1);
    if (i >= 0 && ids_man[i].n) {
        // one block: the entries, their refs, their names
        size_t refs = 0, names = 0;
        for (int d = 0; d < ids_man[i].n; d++) {
            refs += (size_t)ids_man[i].decls[d].nrefs * 2;
            names += strlen(ids_man[i].decls[d].name) + 1;
        }
        size_t at_refs = (size_t)ids_man[i].n * sizeof *out, at_names = at_refs + refs * sizeof(uint32_t);
        uint8_t *blk = malloc(at_names + names);
        if (blk) {
            out = (BdatId *)blk;
            uint32_t *rp = (uint32_t *)(blk + at_refs);
            char *np = (char *)blk + at_names;
            for (int d = 0; d < ids_man[i].n; d++) {
                const ModIdDecl *e = &ids_man[i].decls[d];
                if (ids_nums[i][d] == UINT32_MAX) continue;   // no number: its names stay undeclared to the merge
                size_t ln = strlen(e->name) + 1;
                memcpy(np, e->name, ln);
                memcpy(rp, e->refs, (size_t)e->nrefs * 2 * sizeof *rp);
                out[(*n)++] = (BdatId){e->kind, e->has_local, np, e->local, ids_nums[i][d], e->table, rp, e->nrefs,
                                       {0}, ids_taken[i][d]};
                if (bdat_is_location(e->kind, e->table))
                    bdat_label_of(ids_man[i].id, e->name, out[*n - 1].label);
                np += ln;
                rp += e->nrefs * 2;
            }
            if (!*n) {
                free(blk);
                out = NULL;
            }
        }
    }
    plat_mutex_unlock(&ids_lock);
    return out;
}

int mod_ids_folder(const char *mod, char *out, size_t cap) {
    ids_refresh();
    plat_mutex_lock(&ids_lock);
    int i = ids_find(mod, 0), ok = i >= 0 && snprintf(out, cap, "%s", ids_folder[i]) < (int)cap;
    plat_mutex_unlock(&ids_lock);
    if (!ok && cap) out[0] = 0;
    return ok;
}

// The region sets as the game started with them (mod_ids_sets_start), under ids_lock; kept to the end of the run.
typedef struct {
    uint32_t number;
    char folder[65], name[MOD_ID_NAME];
} IdsSet;
static int kept;                    // taken
static IdsSet *kept_sets;
static int kept_nsets;
static ModIdRegion *kept_regions;   // the regions that name a set
static int kept_nregions;

int mod_ids_set_of(uint32_t number, char *folder, size_t fcap, char *name, size_t ncap) {
    if (!__atomic_load_n(&kept, __ATOMIC_ACQUIRE)) ids_refresh();
    plat_mutex_lock(&ids_lock);
    int ok = 0;
    for (int i = 0; i < kept_nsets && !ok; i++)
        ok = kept_sets[i].number == number && snprintf(folder, fcap, "%s", kept_sets[i].folder) < (int)fcap &&
             snprintf(name, ncap, "%s", kept_sets[i].name) < (int)ncap;
    for (int i = 0; !kept && i < ids_nman && !ok; i++)
        for (int d = 0; d < ids_man[i].n && !ok; d++)
            ok = ids_man[i].decls[d].kind == BDAT_ID_SET && ids_nums[i][d] == number &&
                 snprintf(folder, fcap, "%s", ids_folder[i]) < (int)fcap &&
                 snprintf(name, ncap, "%s", ids_man[i].decls[d].name) < (int)ncap;
    plat_mutex_unlock(&ids_lock);
    return ok;
}

// mod_ids_regions, under ids_lock; sets 1: only the regions that name a set
static int regions_locked(ModIdRegion *out, int cap, int sets) {
    int n = 0;
    for (int i = 0; i < ids_nman; i++)
        for (int k = 0; k < ids_man[i].nplaces && n < cap; k++) {
            const ModIdPlace *p = &ids_man[i].places[k];
            uint32_t num = p->fixed;
            if (sets && !p->set[0]) continue;
            for (int d = 0; d < ids_man[i].n && num == UINT32_MAX; d++) {
                const ModIdDecl *e = &ids_man[i].decls[d];
                if (e->kind == BDAT_ID_REGION && !strcmp(e->name, p->name)) {
                    if (ids_nums[i][d] == UINT32_MAX) break;   // it got no number: not a region of the game's
                    num = ids_nums[i][d];
                }
            }
            if (num == UINT32_MAX) continue;
            ModIdRegion *r = &out[n++];
            r->number = num;
            snprintf(r->mod, sizeof r->mod, "%s", ids_man[i].id);
            snprintf(r->name, sizeof r->name, "%s", p->name);
            snprintf(r->spot, sizeof r->spot, "%s", p->spot);
            snprintf(r->set, sizeof r->set, "%s", p->set);
            r->set_number = 0;
            for (int d = 0; p->set[0] && d < ids_man[i].n && !r->set_number; d++)
                if (ids_man[i].decls[d].kind == BDAT_ID_SET && !strcmp(ids_man[i].decls[d].name, p->set) &&
                    ids_nums[i][d] != UINT32_MAX)
                    r->set_number = ids_nums[i][d];
            r->before = p->before;
        }
    return n;
}

int mod_ids_regions(ModIdRegion *out, int cap) {
    ids_refresh();
    plat_mutex_lock(&ids_lock);
    int n = regions_locked(out, cap, 0);
    plat_mutex_unlock(&ids_lock);
    return n;
}

void mod_ids_sets_start(void) {
    if (__atomic_load_n(&kept, __ATOMIC_ACQUIRE)) return;
    ids_refresh();
    plat_mutex_lock(&ids_lock);
    int ns = 0, nr = 0;
    for (int i = 0; !kept && i < ids_nman; i++) {
        for (int k = 0; k < ids_man[i].nplaces; k++) nr += ids_man[i].places[k].set[0] != 0;
        for (int d = 0; d < ids_man[i].n; d++) ns += ids_man[i].decls[d].kind == BDAT_ID_SET;
    }
    if (ns && nr) {
        kept_sets = calloc((size_t)ns, sizeof *kept_sets);
        kept_regions = calloc((size_t)nr, sizeof *kept_regions);
        if (!kept_sets || !kept_regions) rt_log("mod ids: no memory for the regions' sets: none is used");
        else {
            kept_nregions = regions_locked(kept_regions, nr, 1);
            for (int i = 0; i < ids_nman; i++)
                for (int d = 0; d < ids_man[i].n; d++) {
                    if (ids_man[i].decls[d].kind != BDAT_ID_SET || ids_nums[i][d] == UINT32_MAX) continue;
                    IdsSet *k = &kept_sets[kept_nsets++];
                    k->number = ids_nums[i][d];
                    snprintf(k->folder, sizeof k->folder, "%s", ids_folder[i]);
                    snprintf(k->name, sizeof k->name, "%s", ids_man[i].decls[d].name);
                }
        }
    }
    __atomic_store_n(&kept, 1, __ATOMIC_RELEASE);
    plat_mutex_unlock(&ids_lock);
}

int mod_ids_region_sets(ModIdRegion *out, int cap) {
    mod_ids_sets_start();
    plat_mutex_lock(&ids_lock);
    int n = kept_nregions < cap ? kept_nregions : cap;
    if (n) memcpy(out, kept_regions, (size_t)n * sizeof *out);
    plat_mutex_unlock(&ids_lock);
    return n;
}

int mod_ids_moved(const char *mod, uint32_t kinds) {
    ids_refresh();
    plat_mutex_lock(&ids_lock);
    int i = ids_find(mod, 1), moved = 0;
    for (int d = 0; i >= 0 && d < ids_man[i].n; d++)
        moved |= (kinds >> ids_man[i].decls[d].kind & 1u) && ids_man[i].decls[d].has_local && ids_nums[i][d] != UINT32_MAX &&
                 ids_nums[i][d] != ids_man[i].decls[d].local;
    plat_mutex_unlock(&ids_lock);
    return moved;
}

int mod_ids_status(int i, char *out, size_t cap, int *kind) {
    plat_mutex_lock(&ids_lock);
    // first one line per mod with what it was given, then the moves and the names that got none
    int ok = 0;
    if (i < ids_nman) {
        int c[BDAT_ID_KINDS] = {0}, moved = 0;
        char regions[120] = "";
        size_t w = 0;
        for (int d = 0; d < ids_man[i].n; d++) {
            const ModIdDecl *e = &ids_man[i].decls[d];
            if (ids_nums[i][d] == UINT32_MAX) continue;
            c[e->kind]++;
            moved += e->has_local && ids_nums[i][d] != e->local;
            if (e->kind == BDAT_ID_REGION && w < sizeof regions - 8)
                w += (size_t)snprintf(regions + w, sizeof regions - w, "%s%u", w ? ", " : "", ids_nums[i][d]);
        }
        snprintf(out, cap, "%s: region%s %s; %d flag(s), %d reward(s), %d row(s), %d FrontierNav site(s), "
                 "%d region set(s); %d moved from its own number(s)", ids_man[i].id, c[BDAT_ID_REGION] == 1 ? "" : "s",
                 c[BDAT_ID_REGION] ? regions : "none", c[BDAT_ID_FLAG], c[BDAT_ID_REWARD], c[BDAT_ID_ROW],
                 c[BDAT_ID_SITE], c[BDAT_ID_SET], moved);
        *kind = moved ? 1 : 0;
        ok = 1;
    } else if (i - ids_nman < ids_nstatus) {
        snprintf(out, cap, "%s", ids_status[i - ids_nman]);
        *kind = ids_status_kind[i - ids_nman];
        ok = 1;
    }
    plat_mutex_unlock(&ids_lock);
    return ok;
}
