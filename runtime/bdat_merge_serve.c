// The game side of the BDAT merge (bdat_merge.h, bdat_merge_serve): the game's own copy of a file read from its
// archive, the merged file kept in <profile>/bdat-merge/, and status lines for the F1 Mods tab.
//
// The archive: sts.arh holds 'arh2', the entry count, the alignment and a 0, then per entry the XXH64 (seed 0) of
// its path ("/bdat/common.bdat"), its stored size and its unpacked size; the entries' data follows each other in
// sts.ard, each starting at a multiple of the alignment. A stored entry that starts with 'xbc1' is packed: type (3 =
// zstd), unpacked size, packed size, 32 more bytes, then the data.
//
// The merged file is named after a SHA-256 of the game's copy and the mods' copies in order, so a set of inputs is
// merged once and a change to any of them (a mod update, another order) makes a new file. Older merges of the same
// game file are deleted. Next to the file, <file>.txt lists the mods, one line per event (bdat_merge.h) and, last,
// the summary, which a later start shows again when it reuses the file. <key with / as _>.quick lets a start whose
// inputs have the same sizes and times find that file without reading them ("the quick check", below).
//
// bdat_merge_prepare makes the merge of a list changed while the game runs, ahead of the next start (romfs_mods.c,
// romfs_mods_next): the same file, report and quick note, so that start finds it, but its status lines and tags go
// to a report of their own, and the files this run serves are kept.
#include "bdat_merge.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>

#include <zstd.h>

#include "fs.h"
#include "mod_ids.h"
#include "mod_variants.h"
#include "host.h"
#include "romfs_mods.h"
#include "sha256.h"
#include "platform/platform.h"

#define VERSION "bdat-merge 30"   // part of the cache name and the quick key: a change to the merge rules, or to when a
                                 // lone file needs a merge, makes new files and notes
#define GIMK_VERSION "gimk-merge 5"   // the same for placement files (bdat_merge_serve_whole) alone
#define LOG_NOTES 20             // event lines in the log per merge; the report file has all of them
#define STATUS_CAP 48
#define STATUS_EVENTS 8          // left-out and caveat lines per merge in the Mods tab; the report has all

// One data table merge at a time. Also held to write or delete a file in the cache folder, so nothing a merge is making
// there is deleted under it.
static PlatMutex lock = PLAT_MUTEX_INIT;
// One placement file at a time (bdat_merge_serve_whole), apart from the data tables' lock: a placement file is opened
// at a map load, which must not wait for a data table merge made ahead below normal priority.
static PlatMutex whole_lock = PLAT_MUTEX_INIT;
static PlatMutex arh_lock = PLAT_MUTEX_INIT;  // the archive index's one read (game_stored); read-only after it
static uint8_t *arh;
static uint64_t arh_size;
static int arh_state;                        // 0 not read, 1 read, -1 missing

// ---- XXH64, seed 0 (the archive's path hash), after the xxHash specification
#define P1 0x9E3779B185EBCA87ull
#define P2 0xC2B2AE3D27D4EB4Full
#define P3 0x165667B19E3779F9ull
#define P4 0x85EBCA77C2B2AE63ull
#define P5 0x27D4EB2F165667C5ull
static uint64_t rotl(uint64_t x, int r) { return (x << r) | (x >> (64 - r)); }
static uint64_t rd64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t round64(uint64_t acc, uint64_t in) { return rotl(acc + in * P2, 31) * P1; }
static uint64_t merge64(uint64_t h, uint64_t v) { return (h ^ round64(0, v)) * P1 + P4; }

static uint64_t xxh64(const uint8_t *d, size_t n) {
    size_t i = 0;
    uint64_t h;
    if (n >= 32) {
        uint64_t v[4] = {P1 + P2, P2, 0, (uint64_t)0 - P1};
        for (; i + 32 <= n; i += 32)
            for (int k = 0; k < 4; k++) v[k] = round64(v[k], rd64(d + i + 8 * k));
        h = rotl(v[0], 1) + rotl(v[1], 7) + rotl(v[2], 12) + rotl(v[3], 18);
        for (int k = 0; k < 4; k++) h = merge64(h, v[k]);
    } else {
        h = P5;
    }
    h += n;
    for (; i + 8 <= n; i += 8) h = rotl(h ^ round64(0, rd64(d + i)), 27) * P1 + P4;
    if (i + 4 <= n) {
        h = rotl(h ^ (uint64_t)rd32(d + i) * P1, 23) * P2 + P3;
        i += 4;
    }
    for (; i < n; i++) h = rotl(h ^ d[i] * P5, 11) * P1;
    h ^= h >> 33;
    h *= P2;
    h ^= h >> 29;
    h *= P3;
    return h ^ (h >> 32);
}

// ---- the game's copy

// n bytes at off of RomFS file name (all of it for n == UINT64_MAX) into a new buffer; NULL on failure.
static uint8_t *rom_read(const char *mount, const char *name, uint64_t off, uint64_t n, uint64_t *got) {
    char path[512];
    uint64_t h;
    snprintf(path, sizeof path, "%s:/%s", mount, name);
    if (romfs_open(&h, path, FS_OPEN_READ)) return NULL;
    int64_t size = 0;
    uint8_t *p = NULL;
    if (!romfs_size(&size, h) && size >= 0 && off <= (uint64_t)size) {
        if (n == UINT64_MAX || n > (uint64_t)size - off) n = (uint64_t)size - off;
        uint64_t done = 0;
        if (n < (1ull << 31) && (p = malloc(n ? n : 1)) && romfs_read(&done, h, (int64_t)off, p, n) == 0 && done == n) {
            *got = n;
        } else {
            free(p);
            p = NULL;
        }
    }
    romfs_close(h);
    return p;
}

// The game's copy as it is stored in sts.ard (packed or not) into a new buffer; NULL with the reason in why.
static uint8_t *game_stored(const char *mount, const char *key, size_t *n, char *why, size_t cap) {
    plat_mutex_lock(&arh_lock);
    if (!arh_state) {
        arh = rom_read(mount, "sts.arh", 0, UINT64_MAX, &arh_size);
        arh_state = arh && arh_size >= 16 && !memcmp(arh, "arh2", 4) && 16 + 16ull * rd32(arh + 4) <= arh_size &&
                    rd32(arh + 8) && !(rd32(arh + 8) & (rd32(arh + 8) - 1)) ? 1 : -1;
    }
    plat_mutex_unlock(&arh_lock);
    if (arh_state < 0) {
        snprintf(why, cap, "the game's archive index sts.arh can't be read");
        return NULL;
    }
    char path[1100];
    int len = snprintf(path, sizeof path, "/%s", key);
    uint64_t want = xxh64((const uint8_t *)path, (size_t)len), off = 0, align = rd32(arh + 8);
    uint32_t count = rd32(arh + 4);
    for (uint32_t k = 0; k < count; k++) {
        const uint8_t *e = arh + 16 + 16ull * k;
        uint32_t stored = rd32(e + 8);
        if (rd64(e) != want) {
            off += (stored + align - 1) & ~(align - 1);
            continue;
        }
        uint64_t got = 0;
        uint8_t *p = rom_read(mount, "sts.ard", off, stored, &got);
        if (!p || got != stored) {
            free(p);
            snprintf(why, cap, "the game's %s can't be read from sts.ard", key);
            return NULL;
        }
        *n = got;
        return p;
    }
    snprintf(why, cap, BDAT_GAME_NO "%s", key);
    return NULL;
}

// The bases of placement files the game lacks (bdat_merge_add_gimk_base): added by one caller at a time (the region
// sets once the game's data is loaded), while serves may already run: a slot is filled before the count that
// publishes it is raised, and a serve reads the count first.
#define GIMK_BASES 4
static BdatGimkBaseFn gimk_base[GIMK_BASES];
static int ngimk_base;
void bdat_merge_add_gimk_base(BdatGimkBaseFn fn) {
    int k = __atomic_load_n(&ngimk_base, __ATOMIC_ACQUIRE);
    for (int i = 0; i < k; i++)
        if (gimk_base[i] == fn) return;
    if (!fn || k == GIMK_BASES) {
        if (fn) rt_log("bdat merge: more than %d makers of placement file bases; one more is not used", GIMK_BASES);
        return;
    }
    gimk_base[k] = fn;
    __atomic_store_n(&ngimk_base, k + 1, __ATOMIC_RELEASE);
}

// The base of key from the first maker that has one; NULL when none has.
static uint8_t *gimk_base_of(const char *key, size_t *n) {
    int k = __atomic_load_n(&ngimk_base, __ATOMIC_ACQUIRE);
    uint8_t *b = NULL;
    for (int i = 0; i < k && !b; i++) b = gimk_base[i](key, n);
    return b;
}

// The game's stored copy p (game_stored, freed here) unpacked into a new buffer; NULL with the reason in why.
static uint8_t *game_unpack(uint8_t *p, size_t got, const char *key, size_t *n, char *why, size_t cap) {
    if (got < 48 || memcmp(p, "xbc1", 4)) {
        *n = got;
        return p;
    }
    uint32_t type = rd32(p + 4), un = rd32(p + 8), packed = rd32(p + 12);
    uint8_t *out = type == 3 && packed <= got - 48 && un < (1u << 30) ? malloc(un ? un : 1) : NULL;
    size_t r = out ? ZSTD_decompress(out, un, p + 48, packed) : 0;
    free(p);
    if (!out || ZSTD_isError(r) || r != un) {
        free(out);
        snprintf(why, cap, "the game's %s can't be unpacked (type %u)", key, type);
        return NULL;
    }
    *n = un;
    return out;
}

// The game's own copy of RomFS file key (unpacked), for sim_text.c; NULL with the reason in why.
uint8_t *bdat_game_copy(const char *mount, const char *key, size_t *n, char *why, size_t cap) {
    size_t got = 0;
    uint8_t *p = game_stored(mount, key, &got, why, cap);
    return p ? game_unpack(p, got, key, n, why, cap) : NULL;
}

// ---- status lines and events

// What each merge said, for the F1 Mods tab: its status lines and, per mod and file, its changes left out, its
// caveats, whether it adds nothing, how many of its tables are alike and how many raster cells it painted (the tag
// on the mod's row; a tag is also the button that opens the mod's lines). Report 0 is of
// the merges this run serves, report 1 of those made ahead for the next start. Guarded by text_lock, held only to
// copy lines in or out, so the menu never waits for a merge.
typedef struct { char id[65], key[64]; int left, caveats, nothing, alike, changed, raster; unsigned painted; } ModTag;
#define OVERLAP_CAP 512   // "overlap" lines kept per report (pairs of mods and tables)
#define REPORT_FILES 48   // the data tables and the placement files of the zones visited (one each)
#define TAG_CAP 2048      // a mod in a merged file each: 256 mods in 8 files
typedef struct {
    char status[STATUS_CAP][320];
    int kind[STATUS_CAP], nstatus;
    ModTag tags[TAG_CAP];
    int ntags;
    char files[REPORT_FILES][2500];   // the report files of its merges, for bdat_merge_mod_lines; one per game file
    char file_keys[REPORT_FILES][128];
    int nfiles;
    BdatOverlap overlaps[OVERLAP_CAP];   // its "overlap" lines (bdat_merge_overlaps)
    int noverlaps;
} Report;
static Report reports[2];
static PlatMutex text_lock = PLAT_MUTEX_INIT;
// The report of the merge in progress on this thread: 0 this run's, 1 the next start's (a merge made ahead). Per
// thread, since a placement file may be combined beside a data table merge; only the serving thread reads it.
static _Thread_local int target;

// kind 0: a summary line; 1: a change left out; 2: a caveat; 3: a mod that adds nothing; 4: one partly alike. The oldest lines go first when the list is full.
static void add_status(int kind, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void add_status(int kind, const char *fmt, ...) {
    char line[320];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    plat_mutex_lock(&text_lock);
    Report *r = &reports[target];
    if (r->nstatus == STATUS_CAP) {   // a summary line of a placement file goes first, then any summary, then the oldest
        int i = 0;
        while (i < STATUS_CAP && (r->kind[i] || strncmp(r->status[i], "gimmick/", 8))) i++;
        if (i == STATUS_CAP)
            for (i = 0; i < STATUS_CAP && r->kind[i];) i++;
        if (i == STATUS_CAP) i = 0;
        memmove(r->status + i, r->status + i + 1, sizeof r->status[0] * (STATUS_CAP - 1 - i));
        memmove(r->kind + i, r->kind + i + 1, sizeof r->kind[0] * (STATUS_CAP - 1 - i));
        r->nstatus--;
    }
    r->kind[r->nstatus] = kind;
    memcpy(r->status[r->nstatus++], line, sizeof line);
    plat_mutex_unlock(&text_lock);
}

static int report_status(const Report *r, int i, char *out, size_t cap, int *kind) {
    plat_mutex_lock_shared(&text_lock);
    int ok = i >= 0 && i < r->nstatus;
    if (ok) {
        snprintf(out, cap, "%s", r->status[i]);
        if (kind) *kind = r->kind[i];
    }
    plat_mutex_unlock_shared(&text_lock);
    return ok;
}

int bdat_merge_status(int i, char *out, size_t cap, int *kind) { return report_status(&reports[0], i, out, cap, kind); }
int bdat_merge_next_status(int i, char *out, size_t cap, int *kind) {
    return report_status(&reports[1], i, out, cap, kind);
}

void bdat_merge_next_clear(void) {
    plat_mutex_lock(&text_lock);
    reports[1].nstatus = reports[1].ntags = reports[1].nfiles = reports[1].noverlaps = 0;
    plat_mutex_unlock(&text_lock);
}

// What an earlier serve of key said (its status lines, its mods' tags, its report file): dropped before key is served
// again, as a placement file is after the mods are switched, so its lines and counts stand once.
static void forget_key(const char *key) {
    size_t kl = strlen(key);
    plat_mutex_lock(&text_lock);
    Report *r = &reports[target];
    int w = 0;
    for (int i = 0; i < r->nstatus; i++)
        if (strncmp(r->status[i], key, kl) || strncmp(r->status[i] + kl, ": ", 2)) {
            if (w != i) {
                memcpy(r->status[w], r->status[i], sizeof r->status[0]);
                r->kind[w] = r->kind[i];
            }
            w++;
        }
    r->nstatus = w;
    w = 0;
    for (int i = 0; i < r->ntags; i++)
        if (strcmp(r->tags[i].key, key)) r->tags[w++] = r->tags[i];
    r->ntags = w;
    w = 0;
    for (int i = 0; i < r->noverlaps; i++)
        if (strcmp(r->overlaps[i].key, key)) r->overlaps[w++] = r->overlaps[i];
    r->noverlaps = w;
    w = 0;
    for (int i = 0; i < r->nfiles; i++)
        if (strcmp(r->file_keys[i], key)) {
            if (w != i) {
                memcpy(r->files[w], r->files[i], sizeof r->files[0]);
                memcpy(r->file_keys[w], r->file_keys[i], sizeof r->file_keys[0]);
            }
            w++;
        }
    r->nfiles = w;
    plat_mutex_unlock(&text_lock);
}

// Under text_lock (exclusive).
static ModTag *tag_of(const char *id, const char *key) {
    Report *r = &reports[target];
    for (int i = 0; i < r->ntags; i++)
        if (!strcmp(r->tags[i].id, id) && !strcmp(r->tags[i].key, key)) return &r->tags[i];
    if (r->ntags == TAG_CAP) {
        static int full_logged;
        if (!full_logged) {
            full_logged = 1;
            rt_log("bdat merge: more than %d mod tags; the Mods tab leaves out %s's", TAG_CAP, key);
        }
        return NULL;
    }
    ModTag *t = &r->tags[r->ntags++];
    memset(t, 0, sizeof *t);
    snprintf(t->id, sizeof t->id, "%s", id);
    snprintf(t->key, sizeof t->key, "%s", key);
    return t;
}

// The mod of the longest label s starts with that end is followed by (a label may hold ": " itself); -1 when none.
static int label_at(const char *s, const char *end, char (*label)[160], int n, size_t *len) {
    int who = -1;
    size_t best = 0, el = strlen(end);
    for (int k = 0; k < n; k++) {
        size_t ll = strlen(label[k]);
        if (ll > best && !strncmp(s, label[k], ll) && !strncmp(s + ll, end, el)) {
            who = k;
            best = ll;
        }
    }
    *len = best;
    return who;
}

// An "overlap: <lower>: with <higher>: table <hash>[ <name>]: N same, M differ, <fp> <fp>[, column <hash>]" line onto
// r's overlaps; under text_lock (exclusive).
static void add_overlap(Report *r, const char *key, const char *rest, const BdatModFiles *mods, char (*label)[160],
                        int n) {
    size_t ll;
    int lo = label_at(rest, ": with ", label, n, &ll);
    if (lo < 0) return;
    rest += ll + 7;
    int hi = label_at(rest, ": table ", label, n, &ll);
    if (hi < 0 || lo == hi) return;
    rest += ll + 8;
    BdatOverlap o;
    memset(&o, 0, sizeof o);
    char *e;
    o.table = (uint32_t)strtoul(rest, &e, 16);
    if (e == rest) return;
    const char *colon = strstr(e, ": ");
    if (!colon) return;
    if (*e == ' ') snprintf(o.name, sizeof o.name, "%.*s", (int)(colon - e - 1), e + 1);
    unsigned long long fhi, flo;
    int used = 0;
    if (sscanf(colon + 2, "%u same, %u differ, %llx %llx%n", &o.same, &o.differ, &fhi, &flo, &used) != 4) return;
    o.fhi = fhi, o.flo = flo;
    unsigned col;
    if (sscanf(colon + 2 + used, ", column %x", &col) == 1) o.col = col;
    snprintf(o.lo, sizeof o.lo, "%s", mods[lo].id);
    snprintf(o.hi, sizeof o.hi, "%s", mods[hi].id);
    snprintf(o.lo_name, sizeof o.lo_name, "%s", label[lo]);
    snprintf(o.hi_name, sizeof o.hi_name, "%s", label[hi]);
    snprintf(o.key, sizeof o.key, "%s", key);
    if (r->noverlaps < OVERLAP_CAP) r->overlaps[r->noverlaps++] = o;
    else {
        static int full_logged;
        if (!full_logged && (full_logged = 1))
            rt_log("bdat merge: more than %d overlaps of mods; the catalog leaves out the rest", OVERLAP_CAP);
    }
}

// The events of one merge (its report's lines, "<kind>: <mod>: ...") onto the tags of the mods that took part. Mods are
// named by label in events, and a label may hold ": " itself, so the longest label the line starts with is its mod.
static void tag_events(const char *key, const char *text, const BdatModFiles *mods, char (*label)[160], int n) {
    plat_mutex_lock(&text_lock);
    {   // the overlaps of the latest merge of key stand for it
        Report *r = &reports[target];
        int w = 0;
        for (int i = 0; i < r->noverlaps; i++)
            if (strcmp(r->overlaps[i].key, key)) r->overlaps[w++] = r->overlaps[i];
        r->noverlaps = w;
        for (const char *p = text; p && *p;) {
            const char *e = strchr(p, '\n');
            if (!strncmp(p, "overlap: ", 9)) {
                char line[1200];
                size_t len = e ? (size_t)(e - p) : strlen(p);
                if (len < sizeof line) {
                    memcpy(line, p + 9, len - 9);
                    line[len - 9] = 0;
                    if (len > 9 && line[len - 10] == '\r') line[len - 10] = 0;
                    add_overlap(r, key, line, mods, label, n);
                }
            }
            p = e ? e + 1 : NULL;
        }
    }
    for (int k = 0; k < n; k++) {   // the latest merge of a file stands for it (a placement file is served again
        ModTag *t = tag_of(mods[k].id, key);   // after the mods are switched)
        if (t) {
            t->left = t->caveats = t->nothing = t->alike = t->changed = t->raster = 0;
            t->painted = 0;
        }
    }
    static const char *const kinds[] = {"left out: ", "caveat: ", "adds nothing: ", "partly alike: ", "raster: "};
    for (const char *p = text; p && *p;) {
        const char *e = strchr(p, '\n');
        for (int x = 0; x < (int)(sizeof kinds / sizeof *kinds); x++) {
            size_t kl = strlen(kinds[x]);
            if (strncmp(p, kinds[x], kl)) continue;
            const char *rest = p + kl;
            int who = -1;
            size_t best = 0;
            for (int k = 0; k < n; k++) {
                size_t ll = strlen(label[k]);
                if (ll > best && !strncmp(rest, label[k], ll) && !strncmp(rest + ll, ": ", 2)) {
                    who = k;
                    best = ll;
                }
            }
            ModTag *t = who >= 0 ? tag_of(mods[who].id, key) : NULL;
            if (!t) break;
            if (x == 0) t->left++;
            else if (x == 1) t->caveats++;
            else if (x == 2) t->nothing = 1;
            else if (x == 3) sscanf(rest + best + 2, "%d of the %d", &t->alike, &t->changed);
            // "raster: <mod>: N cell(s) painted"
            else if (sscanf(rest + best + 2, "%u cell", &t->painted) == 1) t->raster = 1;
            break;
        }
        p = e ? e + 1 : NULL;
    }
    plat_mutex_unlock(&text_lock);
}

// other (may be NULL): the report the files that are no data tables are taken from, r's being left out.
static int report_tag(const Report *r, const Report *other, const char *id, char *out, size_t cap, int *flags) {
    enum { FILES = 64 };
    static _Thread_local ModTag tags[FILES];   // id's alone
    int ntags = 0;
    plat_mutex_lock_shared(&text_lock);
    for (int x = 0; x < 2; x++) {
        const Report *from = x ? other : r;
        for (int i = 0; from && i < from->ntags && ntags < FILES; i++)
            if (!strcmp(from->tags[i].id, id) && (!other || !strncmp(from->tags[i].key, "bdat/", 5) == !x))
                tags[ntags++] = from->tags[i];
    }
    plat_mutex_unlock_shared(&text_lock);
    int files = 0, nothing = 1, f = 0;
    size_t w = 0;
    out[0] = 0;
    for (int i = 0; i < ntags; i++)
        if (!strcmp(tags[i].id, id)) {
            files++;
            nothing &= tags[i].nothing;
        }
    if (files && nothing) {
        snprintf(out, cap, "adds nothing");
        f |= BDAT_TAG_ADDS_NOTHING;
    } else {
        int said = 0;   // files with something to say about it: their names go in front once there are several
        for (int i = 0; i < ntags; i++)
            said += !strcmp(tags[i].id, id) && (tags[i].left || tags[i].caveats || tags[i].alike || tags[i].raster);
        for (int i = 0; i < ntags && w < cap; i++) {
            const ModTag *t = &tags[i];
            if (strcmp(t->id, id) || !(t->left || t->caveats || t->alike || t->raster)) continue;
            char part[160];
            int pn = 0;
            if (t->left) pn += snprintf(part + pn, sizeof part - (size_t)pn, "%s%d left out", pn ? ", " : "", t->left);
            if (t->caveats)
                pn += snprintf(part + pn, sizeof part - (size_t)pn, "%s%d caveat%s", pn ? ", " : "", t->caveats,
                               t->caveats == 1 ? "" : "s");
            if (t->alike)
                pn += snprintf(part + pn, sizeof part - (size_t)pn, "%s%d/%d tables alike", pn ? ", " : "", t->alike,
                               t->changed);
            if (t->raster)   // also 0: a mod whose cells all went to higher mods, or whose copy is the game's
                pn += snprintf(part + pn, sizeof part - (size_t)pn, "%s%u cell%s painted", pn ? ", " : "", t->painted,
                               t->painted == 1 ? "" : "s");
            const char *base = strrchr(t->key, '/');
            base = base ? base + 1 : t->key;
            int bl = (int)strcspn(base, ".");
            if (said > 1) w += (size_t)snprintf(out + w, cap - w, "%s%.*s: %s", w ? "; " : "", bl, base, part);
            else w += (size_t)snprintf(out + w, cap - w, "%s%s", w ? "; " : "", part);
            f |= (t->left ? BDAT_TAG_LEFT_OUT : 0) | (t->caveats ? BDAT_TAG_CAVEAT : 0);
        }
    }
    if (flags) *flags = f;
    return out[0] != 0;
}

static int report_overlaps(const Report *r, BdatOverlap *out, int cap) {
    plat_mutex_lock_shared(&text_lock);
    int n = r->noverlaps < cap ? r->noverlaps : cap;
    if (n > 0) memcpy(out, r->overlaps, (size_t)n * sizeof *out);
    plat_mutex_unlock_shared(&text_lock);
    return n > 0 ? n : 0;
}
int bdat_merge_overlaps(BdatOverlap *out, int cap) { return report_overlaps(&reports[0], out, cap); }
int bdat_merge_next_overlaps(BdatOverlap *out, int cap) { return report_overlaps(&reports[1], out, cap); }

int bdat_merge_mod_tag(const char *id, char *out, size_t cap, int *flags) {
    return report_tag(&reports[0], NULL, id, out, cap, flags);
}
int bdat_merge_next_mod_tag(const char *id, char *out, size_t cap, int *flags) {
    return report_tag(&reports[1], NULL, id, out, cap, flags);
}
int bdat_merge_ahead_mod_tag(const char *id, char *out, size_t cap, int *flags) {
    return report_tag(&reports[1], &reports[0], id, out, cap, flags);
}

typedef struct { char *text; size_t n, cap; int lines, quiet; const char *key; } Notes;   // quiet: a check, no log

static void add_line(Notes *s, const char *line) {
    size_t len = strlen(line);
    if (s->n + len + 2 > s->cap) {
        size_t cap = s->cap ? s->cap * 2 : 4096;
        while (cap < s->n + len + 2) cap *= 2;
        char *t = realloc(s->text, cap);
        if (!t) return;
        s->text = t;
        s->cap = cap;
    }
    memcpy(s->text + s->n, line, len);
    s->n += len;
    s->text[s->n++] = '\n';
    s->text[s->n] = 0;
}

static void on_note(void *ctx, const char *line) {
    Notes *s = ctx;
    if (s->quiet || !strncmp(line, "overlap: ", 9)) {}   // overlaps are for the catalog: the report has them
    else if (s->lines++ < LOG_NOTES) rt_log("bdat merge: %s: %s", s->key, line);
    else if (s->lines == LOG_NOTES + 1) rt_log("bdat merge: %s: more in the report file", s->key);
    add_line(s, line);
}

// The left-out and caveat lines of a report (one event per line), up to STATUS_EVENTS, into the status lines; then
// up to STATUS_EVENTS of its mods that add nothing or are partly alike, so those never push a left-out change out of
// view.
static void status_events(const char *key, const char *text) {
    int more = 0;
    for (int pass = 0; pass < 2; pass++) {
        int shown = 0;
        for (const char *p = text; p && *p;) {
            const char *e = strchr(p, '\n');
            size_t n = e ? (size_t)(e - p) : strlen(p);
            int kind = !strncmp(p, "left out: ", 10) ? 1 : !strncmp(p, "caveat: ", 8) ? 2 :
                       !strncmp(p, "adds nothing: ", 14) ? 3 : !strncmp(p, "partly alike: ", 14) ? 4 : 0;
            if (kind && (kind >= 3) == pass) {
                if (shown < STATUS_EVENTS) {
                    add_status(kind, "%s: %.*s", key, (int)n, p);
                    shown++;
                } else {
                    more++;
                }
            }
            p = e ? e + 1 : NULL;
        }
    }
    if (more) add_status(0, "%s: %d more in the report", key, more);
}

// ---- the cache

typedef struct { const char *suffix; const char *keep, *also; char dir[2100]; } Prune;   // also: "" none

// One of this game file's merges: "<32 hex digits>-<flat>" with nothing after it, ".txt" (its report), ".sum" (its
// check) or a temporary file a write left (".<...>.tmp", from a process ended in the middle of a merge); or a
// temporary file of the quick note; or "game-<flat>", the copy of the game's own file earlier builds served when a
// merge of JSON tables failed (now the archive serves it); or "empty-<flat>", the empty base served when a file the
// game lacks couldn't be combined. Only the exact form: another file's key that ends like this one
// never matches.
static int merge_file_of(const char *name, const char *flat) {
    size_t f = strlen(flat);
    if (!strncmp(name, "game-", 5) && !strcmp(name + 5, flat)) return 1;
    if (!strncmp(name, "empty-", 6) && !strcmp(name + 6, flat)) return 1;
    if (!strncmp(name, flat, f) && !strncmp(name + f, ".quick.", 7)) return strlen(name) > 4 && !strcmp(name + strlen(name) - 4, ".tmp");
    for (int i = 0; i < 32; i++)
        if (!isxdigit((unsigned char)name[i])) return 0;
    if (name[32] != '-' || strncmp(name + 33, flat, f)) return 0;
    const char *rest = name + 33 + f;
    size_t r = strlen(rest);
    return !*rest || !strcmp(rest, ".txt") || !strcmp(rest, ".sum") ||
           (rest[0] == '.' && r > 4 && !strcmp(rest + r - 4, ".tmp"));
}

static int prune_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Prune *p = ctx;
    int kept = 0;
    for (int i = 0; i < 2; i++) {
        const char *keep = i ? p->also : p->keep;
        size_t k = strlen(keep);
        kept |= k && !strncmp(name, keep, k) && (!name[k] || !strcmp(name + k, ".txt") || !strcmp(name + k, ".sum"));
    }
    if (kind == PLAT_FS_FILE && merge_file_of(name, p->suffix) && !kept) {
        char path[2400];
        snprintf(path, sizeof path, "%s/%s", p->dir, name);
        plat_file_delete(path);   // may fail while the game still has it open; then the next merge deletes it
    }
    return 1;
}

// Deletes the merges of this game file (flat: its key with / as _) in dir other than keep (a file name).
static void prune(const char *dir, const char *flat, const char *keep, const char *also) {
    Prune p = {flat, keep, also, ""};
    snprintf(p.dir, sizeof p.dir, "%s", dir);
    plat_fs_list(dir, prune_entry, &p);
}

static void hex(const uint8_t *d, int n, char *out) {
    for (int i = 0; i < n; i++) sprintf(out + 2 * i, "%02x", d[i]);
}

// The status line of a merge: what was done and how much didn't go to plan.
// lacking: the merge kept what the mod's whole tables lack or have from an older version (it said "kept: ").
static void summary_line(char *out, size_t cap, int n, const BdatSummary *s, char (*label)[160], int lacking) {
    if (s->file_mode == BDAT_FILE_COPIED && n == 1 && lacking && !s->left_out) {
        snprintf(out, cap, "%s's tables put in, the game's own kept where the mod's are older or lack something (no other mod changes this file)", label[0]);
        return;
    }
    if (s->file_mode == BDAT_FILE_COPIED && n == 1 && s->left_out)
        snprintf(out, cap, "%s's tables put in, %d left out (no other mod changes this file)", label[0], s->left_out);
    else if (s->file_mode == BDAT_FILE_COPIED && n == 1)
        snprintf(out, cap, "%s's tables put in (no other mod changes this file)", label[0]);
    else if (s->file_mode == BDAT_FILE_COPIED)
        snprintf(out, cap, "only %s's copy is used (the other mods' copies can't be)", label[s->file_mod]);
    else if (s->file_mode == BDAT_FILE_WHOLE)
        snprintf(out, cap, "%s's whole copy is used (it has another list of tables)", label[s->file_mod]);
    else {
        int w = snprintf(out, cap, "%d mods merged: %d table%s from several mods, %d settled by priority, %d change%s "
                         "left out, %d caveat%s", n, s->tables_merged, s->tables_merged == 1 ? "" : "s", s->priority,
                         s->left_out, s->left_out == 1 ? "" : "s", s->caveats, s->caveats == 1 ? "" : "s");
        if (s->adds_nothing && w > 0 && (size_t)w < cap)
            snprintf(out + w, cap - (size_t)w, ", %d mod%s adding nothing", s->adds_nothing,
                     s->adds_nothing == 1 ? "" : "s");
    }
}

// What a mod is called in events: the name in its library.ini (mods/<id>/library.ini, written by the mod managers;
// for a part of a mod, "<mod>: <part>"), else its id.
static void label_of(const char *id, char *out, size_t cap) {
    snprintf(out, cap, "%s", id);
    const char *dir = romfs_mods_dir();
    char path[4200];
    if (!dir || snprintf(path, sizeof path, "%s/%s/library.ini", dir, id) >= (int)sizeof path) return;
    uint64_t n = 0;
    char *text = (char *)plat_file_read(path, &n);
    for (char *p = text; p && p < text + n;) {
        char *e = memchr(p, '\n', (size_t)(text + n - p)), *end = e ? e : text + n, *q = p;
        while (q < end && (*q == ' ' || *q == '\t')) q++;
        if (end - q > 4 && !strncmp(q, "name", 4)) {
            q += 4;
            while (q < end && (*q == ' ' || *q == '\t')) q++;
            if (q < end && *q == '=') {
                q++;
                while (q < end && (*q == ' ' || *q == '\t')) q++;
                char *v = end;
                while (v > q && (v[-1] == ' ' || v[-1] == '\t' || v[-1] == '\r')) v--;
                if (v > q) snprintf(out, cap, "%.*s", (int)(v - q), q);
                break;
            }
        }
        p = e ? e + 1 : NULL;
    }
    free(text);
}

// The file name of a host path without its folders and .json.
static void stem_of(const char *path, char *out, size_t cap) {
    const char *slash = strrchr(path, '/'), *back = strrchr(path, '\\');
    const char *f = slash && (!back || slash > back) ? slash + 1 : back ? back + 1 : path;
    size_t n = strlen(f);
    if (n > 5 && !strcmp(f + n - 5, ".json")) n -= 5;
    if (n >= cap) n = cap - 1;
    memcpy(out, f, n);
    out[n] = 0;
}

// ---- rows named without a number (runtime/mod_ids.h, mod_ids_rows_waiting)

// What a serve keeps per mod: on the heap (free with free), as it is over 100 KB and a merge runs on whichever thread
// opens the file.
typedef struct {
    BdatInput in[BDAT_MODS_MAX];
    uint8_t *data[BDAT_MODS_MAX];      // its whole copy
    uint64_t size[BDAT_MODS_MAX];
    BdatJson *json[BDAT_MODS_MAX];     // its JSON tables, or the raster's paint files
    int njson[BDAT_MODS_MAX];
    BdatId *ids[BDAT_MODS_MAX];
    int nids[BDAT_MODS_MAX];
    BdatSetting *sets[BDAT_MODS_MAX];
    int nsets[BDAT_MODS_MAX];
    int unnamed[BDAT_MODS_MAX], english[BDAT_MODS_MAX];
    BdatGimkEdits edits[BDAT_MODS_MAX];
    char label[BDAT_MODS_MAX][160];
    char own_ids[BDAT_MODS_MAX][64];
} PerMod;

int bdat_merge_settle_rows(const char *mount, const char *key, const BdatModFiles *mods, int n, uint32_t *tables,
                           uint32_t *ends_out, int *nt, int cap) {
    if (n < 1 || n > BDAT_MODS_MAX || !mount || !key) return 0;
    uint32_t wait[256], t[256];
    int nwait = 0;
    for (int k = 0; k < n; k++) {
        int c = mod_ids_rows_waiting(mods[k].id, t, 256);
        for (int i = 0; i < c; i++) {
            int have = 0;
            for (int x = 0; x < nwait && !have; x++) have = wait[x] == t[i];
            if (!have && nwait < 256) wait[nwait++] = t[i];
        }
    }
    if (!nwait) return 1;
    PerMod *pm = calloc(1, sizeof *pm);
    if (!pm) return 0;
    char why[400];
    size_t stored_n = 0, game_n = 0;
    uint8_t *stored = game_stored(mount, key, &stored_n, why, sizeof why);
    uint8_t *game = stored ? game_unpack(stored, stored_n, key, &game_n, why, sizeof why) : NULL;   // takes stored
    if (!game) {
        rt_log("bdat merge: %s: where its tables end is not known (%s): rows named there without an id wait", key, why);
        free(pm);
        return 0;
    }
    // each mod's copy as serve reads it: its full copy and its JSON tables (an English one standing in for another
    // language only when it is a table of only some rows, as in serve)
    BdatInput *in = pm->in;
    char (*own_ids)[64] = pm->own_ids;
    BdatJson **json = pm->json;
    BdatId **ids = pm->ids;
    uint8_t **full = pm->data;
    uint8_t *counts = calloc((size_t)n * (size_t)nwait, 1);
    uint32_t ends[256];
    int ok = counts != NULL;
    for (int k = 0; k < n && ok; k++) {
        int nids = 0, nj = 0;
        uint64_t sz = 0;
        ids[k] = mod_ids_of(mods[k].id, &nids);
        mod_ids_id_of(mods[k].id, own_ids[k]);
        if (mods[k].full && !(full[k] = plat_file_read(mods[k].full, &sz))) {
            rt_log("bdat merge: %s: %s's copy could not be read: where its tables end is not known", key, mods[k].id);
            ok = 0;
        }
        in[k] = (BdatInput){full[k], (size_t)sz, mods[k].id, NULL, 0, ids[k], nids, 0, own_ids[k]};
        if (mods[k].njson && !(json[k] = calloc((size_t)mods[k].njson, sizeof *json[k]))) ok = 0;
        for (int x = 0; ok && x < mods[k].njson; x++) {
            uint64_t jn = 0;
            uint8_t *d = plat_file_read(mods[k].json[x], &jn);
            if (!d) continue;   // as serve: a table that can't be read is left out
            if (x >= mods[k].njson - mods[k].nfallback && !bdat_json_is_patch(d, (size_t)jn)) {
                free(d);
                continue;
            }
            char *stem = malloc(300);
            if (!stem) {
                free(d);
                ok = 0;
                break;
            }
            stem_of(mods[k].json[x], stem, 300);
            json[k][nj++] = (BdatJson){stem, d, (size_t)jn, x >= mods[k].njson - mods[k].nfallback};
        }
        in[k].json = json[k];
        in[k].njson = nj;
        for (int x = 0; ok && x < nwait; x++)
            counts[(size_t)k * (size_t)nwait + (size_t)x] = !mod_ids_declares_rows(mods[k].id, wait[x]);
    }
    BdatInput base = {game, game_n, "game", NULL, 0, NULL, 0};
    if (ok && (ok = bdat_merge_row_ends(&base, in, n, wait, nwait, counts, ends)))
        for (int x = 0; x < nwait; x++) {   // the largest end over every file that holds the table (languages)
            int i = 0;
            while (i < *nt && tables[i] != wait[x]) i++;
            if (i == *nt) {
                if (*nt == cap) continue;
                tables[i] = wait[x];
                ends_out[i] = 0;
                (*nt)++;
            }
            if (ends[x] > ends_out[i]) ends_out[i] = ends[x];
        }
    if (!ok) rt_log("bdat merge: %s: where its tables end could not be found: rows named there without an id get no "
                    "number", key);
    for (int k = 0; k < n; k++) {
        for (int x = 0; json[k] && x < in[k].njson; x++) {
            free((void *)json[k][x].stem);
            free((void *)json[k][x].data);
        }
        free(json[k]);
        free(full[k]);
        free(ids[k]);
    }
    free(pm);
    free(counts);
    free(game);
    return ok;
}

// After a merge made ahead (keep): the ones made ahead before it go, or switching mods on and off would leave one each.
// The one this run serves stays; when it can't be told (more files than the report keeps), nothing goes. text_lock is
// held until they are deleted: a serve without lock reports its file and then looks whether it is there (cached_claim).
static void prune_ahead(const char *dir, const char *flat, const char *keep, const char *key) {
    char mine[300] = "";
    plat_mutex_lock_shared(&text_lock);
    int full = reports[0].nfiles == REPORT_FILES;
    for (int i = 0; i < reports[0].nfiles; i++)
        if (!strcmp(reports[0].file_keys[i], key)) {
            const char *slash = strrchr(reports[0].files[i], '/');
            snprintf(mine, sizeof mine, "%s", slash ? slash + 1 : reports[0].files[i]);
        }
    size_t n = strlen(mine);
    int named = n > 4 && !strcmp(mine + n - 4, ".txt");
    if (named) mine[n - 4] = 0;
    if (named || (!n && !full)) prune(dir, flat, keep, mine);   // (none: this run serves no merge of key)
    plat_mutex_unlock_shared(&text_lock);
}

// A merge made before (file, its report next to it) served again: its report's last line is the summary, the lines
// before it the events, which go to the status lines and the per-mod tags as when it was made.
// The report file of a merge served (or made ahead) into the report of the merge in progress.
// The report of a merge of key: in place of an earlier one of the same file (the latest stands for it).
static void note_report(const char *key, const char *path) {
    plat_mutex_lock(&text_lock);
    Report *r = &reports[target];
    int i = 0;
    while (i < r->nfiles && strcmp(r->file_keys[i], key)) i++;
    if (i < REPORT_FILES) {
        snprintf(r->files[i], sizeof r->files[0], "%s", path);
        snprintf(r->file_keys[i], sizeof r->file_keys[0], "%s", key);
        if (i == r->nfiles) r->nfiles++;
    } else {
        static int full_logged;
        if (!full_logged && (full_logged = 1))
            rt_log("bdat merge: more than %d merged files; the Mods tab's details leave out %s", REPORT_FILES, key);
    }
    plat_mutex_unlock(&text_lock);
}

static void reuse(const char *key, const char *file, const char *how, const BdatModFiles *mods, char (*label)[160],
                  int n) {
    char report[2500];
    snprintf(report, sizeof report, "%s.txt", file);
    note_report(key, report);
    uint64_t rn = 0;
    char *text = (char *)plat_file_read(report, &rn);
    char *last = NULL;
    if (text) {
        char *t = realloc(text, rn + 1);
        if (t) {
            text = t;
            text[rn] = 0;
            while (rn && (text[rn - 1] == '\n' || text[rn - 1] == '\r')) text[--rn] = 0;
            last = strrchr(text, '\n');
        }
    }
    rt_log("bdat merge: %s: the merge made before, %s (%s)%s", key, how, file, target ? ", for the next start" : "");
    add_status(0, "%s: %s (as before)", key, last ? last + 1 : "merged");
    if (last) {
        *last = 0;
        status_events(key, text);
        tag_events(key, text, mods, label, n);
    }
    free(text);
}

// ---- the quick check
//
// Finding the merge made before by its name means reading and hashing every mod's copy: at 50 whole-file mods most
// of a start's 270 ms. So <profile>/bdat-merge/<key with / as _>.quick holds a key made only of what can be seen
// without reading them (each mod's id, and each of its files' path, size, last-write time, change time and identity
// on its volume; the game's stored copy, hashed with XXH64 instead of unpacked) and the name of the merged file that
// key gave. A copy tool can carry a file's size and last-write time over to a changed file, but not its change time
// or identity (plat_file_identity), so a changed mod file gives another key. A file on a file system not known to keep
// both (FAT, exFAT, network shares: plat_file_identity lists the ones that do) gives no quick key at all, so its inputs
// are read and hashed every start. The same key and that file still there, and still the
// file that was written (cached_ok): it is served without reading the mods. Anything else (a file replaced, one
// added, another order, a game update): the inputs are read and hashed as before, and the quick file is written again.

static int quick_file(Sha256 *s, const char *path) {
    int64_t v[2];
    uint64_t id[4];
    if (!plat_file_stat(path, &v[0], &v[1]) || !plat_file_identity(path, id)) return 0;
    sha256_update(s, path, strlen(path) + 1);
    sha256_update(s, v, sizeof v);
    sha256_update(s, id, sizeof id);
    return 1;
}

// <merged file>.sum: its size and XXH64, written after it. A merged file found again (by the quick key or by its
// name) is served only when it still has both; a file cut short, changed or left by an older build is merged again.
static int write_sum(const char *file, const uint8_t *data, size_t n) {
    char path[2600], line[64];
    int w = snprintf(line, sizeof line, "%zu %016llx\n", n, (unsigned long long)xxh64(data, n));
    return snprintf(path, sizeof path, "%s.sum", file) < (int)sizeof path && w > 0 &&
           plat_file_write_atomic(path, line, (size_t)w);
}

static int cached_ok(const char *file) {
    char path[2600], line[64] = "";
    if (snprintf(path, sizeof path, "%s.sum", file) >= (int)sizeof path) return 0;
    uint64_t sn = 0, n = 0;
    char *sum = (char *)plat_file_read(path, &sn);
    if (sum && sn < sizeof line) memcpy(line, sum, (size_t)sn);
    free(sum);
    unsigned long long want_n = 0, want_h = 0;
    if (sscanf(line, "%llu %llx", &want_n, &want_h) != 2 || plat_file_size(file) != (int64_t)want_n) return 0;
    uint8_t *data = plat_file_read(file, &n);
    int ok = data && n == want_n && xxh64(data, (size_t)n) == want_h;
    free(data);
    return ok;
}

// cached_ok for this run's serve without lock: a merge made ahead meanwhile deletes what this run doesn't report as
// served (prune_ahead), so the file is reported before it is looked at. One deleted just before is then not found.
static int cached_claim(const char *key, const char *file) {
    char report[2500];
    snprintf(report, sizeof report, "%s.txt", file);
    note_report(key, report);
    return cached_ok(file);
}

// The numbers a mod was given (runtime/mod_ids.c), as they go into both cache keys: another hand-out, another merge.
static void hash_ids(Sha256 *s, const BdatId *ids, int n) {
    for (int i = 0; i < n; i++) {
        uint32_t v[6] = {ids[i].kind, ids[i].has_local, ids[i].local, ids[i].number, ids[i].table, (uint32_t)ids[i].nrefs};
        sha256_update(s, v, sizeof v);
        sha256_update(s, ids[i].name, strlen(ids[i].name) + 1);
        // made of mod.json's id, which is in neither key, and taken or not by what other mods declare
        sha256_update(s, ids[i].label, sizeof ids[i].label);
        sha256_update(s, &ids[i].label_taken, 1);
        if (ids[i].nrefs) sha256_update(s, ids[i].refs, (size_t)ids[i].nrefs * 2 * sizeof *ids[i].refs);
        // which flag a "@setting:" cell names
        if (ids[i].answer) sha256_update(s, ids[i].answer, strlen(ids[i].answer) + 1);
    }
    sha256_update(s, "|", 1);
}

// The "@setting:" values of a mod's settings page (runtime/mod_state.c, mod_state_setting_values;
// docs/mod-settings.md) are inputs as its files are: another value is another merge, in both keys.
static void hash_settings(Sha256 *s, const BdatSetting *v, int n) {
    for (int i = 0; i < n; i++) {
        int32_t x[3] = {v[i].value, v[i].lo, v[i].hi};
        sha256_update(s, v[i].name, strlen(v[i].name) + 1);
        sha256_update(s, x, sizeof x);
    }
    if (n) sha256_update(s, "|", 1);   // none: the key a mod without settings always had
}

// 1 when mod id has no mod.json: its added rows get a caveat (BdatInput.loose).
static int loose(const char *id) {
    char path[1300];
    const char *dir = romfs_mods_dir();
    return dir && snprintf(path, sizeof path, "%s/%s/mod.json", dir, id) < (int)sizeof path && !plat_file_exists(path);
}

// unnamed: per mod, whether it has no mod.json, and own_ids its mod.json's id, which keys of its rows are made of (both
// NULL where the files don't depend on them: placement files).
// The quick key as 32 hex digits in out; 0 when a file can't be seen (then there's no quick check).
static int quick_key(const char *rules, const char *key, const uint8_t *stored, size_t stored_n,
                     const BdatModFiles *mods, int n, BdatId *const *ids, const int *nids, const int *unnamed,
                     char (*own_ids)[64], BdatSetting *const *sets, const int *nsets, char out[33]) {
    Sha256 s;
    uint8_t d[32];
    uint64_t g[2] = {xxh64(stored, stored_n), stored_n};
    sha256_init(&s);
    sha256_update(&s, rules, strlen(rules) + 1);
    sha256_update(&s, key, strlen(key) + 1);
    sha256_update(&s, g, sizeof g);
    for (int k = 0; k < n; k++) {
        sha256_update(&s, mods[k].id, strlen(mods[k].id) + 1);
        if (!mods[k].full) sha256_update(&s, "-", 1);
        else if (!quick_file(&s, mods[k].full)) return 0;
        for (int x = 0; x < mods[k].njson; x++)
            if (!quick_file(&s, mods[k].json[x])) return 0;
        hash_ids(&s, ids[k], nids[k]);
        if (unnamed) sha256_update(&s, unnamed[k] ? "l" : "m", 1);
        if (own_ids) sha256_update(&s, own_ids[k], strlen(own_ids[k]) + 1);
        if (sets) hash_settings(&s, sets[k], nsets[k]);
    }
    sha256_final(&s, d);
    hex(d, 16, out);
    return 1;
}

// ---- each mod's work at the same time
//
// An uncached merge's time is mostly per mod and each mod's work needs only its own files and the game's copy:
// reading and hashing its copies here, putting in its JSON tables and comparing its tables with the game's in
// bdat_merge. So that runs on up to 8 threads, the calling one among them: one fewer than the logical processors, or
// all of them on a CPU with 4 or fewer (the game waits for this file anyway, and one thread fewer of 2 is none to
// help). A merge made ahead for the next start (bdat_merge_prepare) runs while the game plays, so it takes half the
// logical processors, at most 4, below normal priority: a little slower, out of the game's way. Whatever the order the
// work finishes in, its results and notes are taken in priority order afterwards, so the merged file and the report
// are the same as one after another.

typedef struct {
    void (*fn)(void *ctx, int i);
    void *ctx;
    int n;
    atomic_int next;
} Pool;

static void pool_run(void *arg) {
    Pool *p = arg;
    for (int i; (i = atomic_fetch_add(&p->next, 1)) < p->n;) p->fn(p->ctx, i);
}

static void parallel_for(int n, void (*fn)(void *ctx, int i), void *ctx) {
    uint32_t cpus = plat_cpu_count();
    int want = cpus <= 4 ? (int)cpus : (int)cpus - 1;   // a small CPU: all of it, as the game waits for this file
    if (want > 8) want = 8;
    if (target) want = cpus / 2 > 4 ? 4 : cpus / 2 < 1 ? 1 : (int)(cpus / 2);   // ahead, while the game plays
    if (want > n) want = n;
    Pool p = {fn, ctx, n, 0};
    PlatThread *t[8];
    int nt = 0;
    for (int i = 1; i < want; i++)
        if ((t[nt] = plat_thread_new(pool_run, &p, "bdat merge"))) {
            if (target) plat_thread_set_priority(t[nt], PLAT_PRIO_BELOW_NORMAL);
            nt++;
        }
    pool_run(&p);   // a thread that didn't start leaves its share to the others
    for (int i = 0; i < nt; i++) plat_thread_join(t[i]);
}

// A mod's copies read and hashed: its full copy into data[k] (SHA-256 in d_full[k], of "" when it has none) and its
// readable JSON tables into json[k] (SHA-256 of each in d_json[k]); the ones that can't be read marked to be noted.
typedef struct {
    const BdatModFiles *mods;
    uint8_t **data;
    uint64_t *size;
    BdatJson **json;
    int *njson;
    // per mod, one entry per JSON table it has (read_mod allocates them; any number of tables)
    char (*stems[BDAT_MODS_MAX])[128];
    uint8_t (*d_json[BDAT_MODS_MAX])[32];
    uint8_t *json_bad[BDAT_MODS_MAX];
    uint8_t d_full[BDAT_MODS_MAX][32];
    uint8_t full_bad[BDAT_MODS_MAX], oom[BDAT_MODS_MAX];
} Reads;

static void read_mod(void *ctx, int k) {
    Reads *r = ctx;
    const BdatModFiles *m = &r->mods[k];
    if (m->full && !(r->data[k] = plat_file_read(m->full, &r->size[k]))) {
        r->full_bad[k] = 1;
        return;
    }
    sha256(r->data[k] ? r->data[k] : (const uint8_t *)"", r->data[k] ? r->size[k] : 0, r->d_full[k]);
    if (m->njson && (!(r->json[k] = calloc((size_t)m->njson, sizeof *r->json[k])) ||
                     !(r->stems[k] = calloc((size_t)m->njson, sizeof *r->stems[k])) ||
                     !(r->d_json[k] = calloc((size_t)m->njson, sizeof *r->d_json[k])) ||
                     !(r->json_bad[k] = calloc((size_t)m->njson, 1)))) {
        r->oom[k] = 1;
        return;
    }
    for (int x = 0; x < m->njson; x++) {
        uint64_t sz = 0;
        uint8_t *p = plat_file_read(m->json[x], &sz);
        stem_of(m->json[x], r->stems[k][x], sizeof r->stems[k][x]);
        if (!p) {
            r->json_bad[k][x] = 1;
            continue;
        }
        sha256(p, (size_t)sz, r->d_json[k][r->njson[k]]);
        r->json[k][r->njson[k]++] = (BdatJson){r->stems[k][x], p, (size_t)sz, 0};
    }
}

// Each mod's name for the lines (label_of); two mods of the same name: the later one also named by its id, so their
// lines stay apart.
static void labels_of(const BdatModFiles *mods, int n, char (*label)[160]) {
    for (int k = 0; k < n; k++) label_of(mods[k].id, label[k], sizeof label[k]);
    for (int k = 1; k < n; k++)
        for (int j = 0; j < k; j++)
            if (!strcmp(label[k], label[j])) {
                char t[160];
                snprintf(t, sizeof t, "%.*s (%s)", (int)(sizeof t - 70), label[k], mods[k].id);
                snprintf(label[k], sizeof label[k], "%s", t);
                break;
            }
}

// bdat_merge_serve, or with next bdat_merge_prepare: into report 1, and the older merges are kept (this run serves one).
// next CHECK (bdat_merge_check): the same reads and the same merge, made in memory only; nothing is written, reported
// or reused, and the answer goes to out (CHECK_FITS, CHECK_REFUSED with the first change left out in out, or
// CHECK_UNKNOWN when the game's copy can't be read now).
#define CHECK 2
// The name in a quick note (quick_key) for "the mod's own file": one mod's whole file that lacks nothing of the game's.
#define OWN_FILE "="
#define OWN_NOTE_MIN (1u << 20)   // bytes of the mod's file from which such a note is written

// lock, for what a lone file served without it leaves in the cache folder. This run's serve only tries: the game waits
// for the file, and a prune or a note not made now is made at a later start. A merge made ahead (next) waits.
static int lock_to_tidy(int next) {
    if (!next) return plat_mutex_trylock(&lock);
    plat_mutex_lock(&lock);
    return 1;
}

enum { CHECK_BUSY = -2, CHECK_UNKNOWN = -1, CHECK_REFUSED = 0, CHECK_FITS = 1 };
static int serve(const char *mount, const char *key, const BdatModFiles *mods, int n, char *out, size_t cap, int next) {
    if (n < 1 || n > BDAT_MODS_MAX || !mount || !key) return next == CHECK ? CHECK_UNKNOWN : 0;
    const RtConfig *cfg = rt_config();
    if (!cfg || !cfg->profile) return next == CHECK ? CHECK_UNKNOWN : 0;
    PerMod *pm = calloc(1, sizeof *pm);
    if (!pm) return next == CHECK ? CHECK_UNKNOWN : 0;
    int check = next == CHECK, verdict = CHECK_UNKNOWN, raster = !strcmp(key, BDAT_RASTER_KEY);
    // One mod's whole file and nothing else: merged only when it lacks something of the game's (docs/bdat-merge.md,
    // "What a whole table lacks") or its numbers have to be put in; else its own file is served as it is.
    int only = n == 1 && mods[0].full && !mods[0].njson && !raster;
    // lock is held for the whole merge, one at a time. A merge made ahead (bdat_merge_prepare) runs below normal
    // priority and can hold it for a while, and the game opens tables also while it plays (a scene's text with the
    // scene). So a lone mod's file (only) is looked up and compared before the lock is taken, with nothing shared but
    // the cache folder's files, which are replaced whole (lock_to_tidy), and the reports (text_lock). Only one that
    // needs a merge, and files of several mods, wait for a merge ahead of any file: a priority inversion, accepted as a
    // merge ahead runs only after the mods' list changed. Placement files, opened at map loads, take whole_lock instead
    // (bdat_merge_serve_whole). A check runs on whichever thread looks at the mods list (a game file open, the Mods
    // tab), so it doesn't wait for a merge ahead: it says busy and is asked again.
    int locked = !only || check;
    if (check && !plat_mutex_trylock(&lock)) {
        if (cap) snprintf(out, cap, "another merge is running");
        free(pm);
        return CHECK_BUSY;
    }
    if (!check && locked) plat_mutex_lock(&lock);
    target = check ? 0 : next;   // a check reports nowhere
    int ok = 0, full = -1, noted = 0;
    char why[400] = "";
    uint8_t *game = NULL, *merged = NULL, *stored = NULL;
    Reads *reads = NULL;
    uint8_t **data = pm->data;
    uint64_t *size = pm->size;
    BdatJson **json = pm->json;
    int *njson = pm->njson, *nids = pm->nids, *nsets = pm->nsets;
    BdatId **ids = pm->ids;
    BdatSetting **sets = pm->sets;
    char (*label)[160] = pm->label;
    labels_of(mods, n, label);
    size_t game_n = 0, merged_n = 0, stored_n = 0;
    Notes notes = {.key = key, .quiet = check};
    uint64_t t0 = plat_now_ms();
    struct { char dir[2100]; } pr;
    char name[300], flat[256], file[2400], report[2500], quick[2400], qkey[33] = "";
    snprintf(flat, sizeof flat, "%s", key);
    for (char *c = flat; *c; c++)
        if (*c == '/' || *c == '\\') *c = '_';
    snprintf(pr.dir, sizeof pr.dir, "%s/bdat-merge", cfg->profile);
    snprintf(quick, sizeof quick, "%s/%s.quick", pr.dir, flat);
    for (int k = 0; full < 0 && k < n; k++)
        if (mods[k].full) full = k;   // not merged: the caller serves this mod's whole copy
    char (*own_ids)[64] = pm->own_ids;
    for (int k = 0; k < n; k++) {
        ids[k] = mod_ids_of(mods[k].id, &nids[k]);   // the numbers each was given
        mod_ids_id_of(mods[k].id, own_ids[k]);
        // its "@setting:" values: only JSON tables can name them, so a whole copy alone keeps its keys
        if (!raster && mods[k].njson) sets[k] = mod_state_setting_values(mods[k].id, &nsets[k]);
    }
    if (!(stored = game_stored(mount, key, &stored_n, why, sizeof why))) {
        // the game has no such file: a mod's whole copy is served as it is (it fits); tables alone have nothing to go on
        if (!check && n == 1 && mods[0].full && !mods[0].njson && !raster && strlen(mods[0].full) < cap &&
            !strncmp(why, BDAT_GAME_NO, sizeof BDAT_GAME_NO - 1)) {
            snprintf(out, cap, "%s", mods[0].full);
            ok = 1;
        }
        if (check && !strncmp(why, BDAT_GAME_NO, sizeof BDAT_GAME_NO - 1))
            verdict = full >= 0 ? CHECK_FITS : CHECK_REFUSED;
        goto done;
    }
    int *unnamed = pm->unnamed;
    for (int k = 0; k < n; k++) unnamed[k] = loose(mods[k].id);
    int plain = !check && only && !mod_ids_moved(mods[0].id, MOD_IDS_ANY);
    if (!check && quick_key(VERSION, key, stored, stored_n, mods, n, ids, nids, unnamed, own_ids, sets, nsets, qkey)) {
        // "<quick key> <merged file name>": the same inputs as then, and its file still there
        uint64_t qn = 0;
        char *q = (char *)plat_file_read(quick, &qn), *nl = q ? strchr(q, '\n') : NULL;
        if (nl) *nl = 0;
        if (plain && q && qn > 33 && !strcmp(q + 33, OWN_FILE) && !memcmp(q, qkey, 32) && strlen(mods[0].full) < cap) {
            snprintf(out, cap, "%s", mods[0].full);
            ok = 1;
        } else if (q && qn > 34 && !memcmp(q, qkey, 32) && q[32] == ' ' && !strchr(q + 33, '/') &&
                   !strchr(q + 33, '\\') &&
                   snprintf(file, sizeof file, "%s/%s", pr.dir, q + 33) < (int)cap &&
                   (locked || next ? cached_ok(file) : cached_claim(key, file))) {
            snprintf(out, cap, "%s", file);
            ok = 1;
            reuse(key, file, "inputs unchanged", mods, label, n);
            if (!next && (locked || (locked = lock_to_tidy(next))))
                prune(pr.dir, flat, q + 33, "");   // a merge made ahead and then not used
        }
        noted = q != NULL;
        free(q);
        if (ok) goto done;
    }
    if (plain) {
        uint64_t own_n = 0;
        uint8_t *own = plat_file_read(mods[0].full, &own_n);
        BdatLacks lacks = {0};
        game = game_unpack(stored, stored_n, key, &game_n, why, sizeof why);   // takes stored
        stored = NULL;
        BdatInput g = {.data = game, .size = game_n, .name = "game"},
                  m = {.data = own, .size = (size_t)own_n, .name = label[0], .ids = ids[0], .nids = nids[0], .id = own_ids[0]};
        int told = game && own && bdat_merge_lacks(&g, &m, &lacks, NULL, NULL);
        free(own);
        if (!told || !(lacks.rows || lacks.whole_tables || lacks.columns || lacks.old)) {
            // (a file that can't be read as tables is the mod's to answer for, as every file of only one mod is)
            if (strlen(mods[0].full) >= cap) goto done;
            snprintf(out, cap, "%s", mods[0].full);
            ok = 1;
            int note = told && qkey[0] && own_n >= OWN_NOTE_MIN;
            if ((!noted && !note) || !(locked = lock_to_tidy(next))) goto done;
            if (noted && !next) prune(pr.dir, flat, OWN_FILE, "");   // merges of before, with other mods or an older file
            // a small file is looked at again quicker than a note of it is worth
            if (note) {
                char line[64];
                int w = snprintf(line, sizeof line, "%s " OWN_FILE "\n", qkey);
                plat_file_mkdir_p(pr.dir);
                plat_file_write_atomic(quick, line, (size_t)w);
            } else {
                plat_file_delete(quick);
            }
            goto done;
        }
    }
    if (!locked) {
        uint64_t t = plat_now_ms();
        plat_mutex_lock(&lock);
        locked = 1;
        t0 += plat_now_ms() - t;   // the wait is no part of the merge's time
    }
    // the first line names every mod for the reader; then one "mod: <id> <label>" line each, by which
    // bdat_merge_mod_lines finds a mod's lines (a name may hold "; ", and two mods may share one)
    size_t hcap = strlen(key) + 64 + (size_t)n * (sizeof label[0] + 2);
    char *head = malloc(hcap);
    if (!head) goto done;
    size_t hn = (size_t)snprintf(head, hcap, "%s merged from, highest priority first:", key);
    for (int k = 0; k < n; k++) hn += (size_t)snprintf(head + hn, hcap - hn, "%s %s", k ? ";" : "", label[k]);
    add_line(&notes, head);
    free(head);
    for (int k = 0; k < n; k++) {
        char line[260];
        snprintf(line, sizeof line, "mod: %s %s", mods[k].id, label[k]);
        add_line(&notes, line);
    }
    for (int k = 0; k < n; k++) {   // the numbers each was given (docs/mod-ids.md), the moved ones by name
        if (!nids[k]) continue;
        char line[700];
        int moved = 0;
        size_t w = 0;
        for (int i = 0; i < nids[k]; i++) moved += ids[k][i].has_local && ids[k][i].local != ids[k][i].number;
        w += (size_t)snprintf(line, sizeof line, "numbers: %s: %d given, %d moved", label[k], nids[k], moved);
        for (int i = 0, shown = 0; i < nids[k] && w < sizeof line; i++) {
            const BdatId *e = &ids[k][i];
            if (!e->has_local || e->local == e->number) continue;
            if (shown++ == 6) {
                w += (size_t)snprintf(line + w, sizeof line - w, ", ...");
                break;
            }
            w += (size_t)snprintf(line + w, sizeof line - w, "%s %s \"%.60s\" %u -> %u", shown == 1 ? ":" : ",",
                                  bdat_id_kind_name(e->kind), e->name, e->local, e->number);
        }
        add_line(&notes, line);
    }
    // every mod's copies read and hashed (at the same time when there are threads), then taken in priority order as
    // if one after another: a copy that can't be read ends it, and its notes come in order
    if (!(reads = calloc(1, sizeof *reads))) goto done;
    *reads = (Reads){.mods = mods, .data = data, .size = size, .json = json, .njson = njson};
    parallel_for(n, read_mod, reads);
    for (int k = 0; k < n; k++) {
        if (reads->full_bad[k]) {
            snprintf(why, sizeof why, "%s's copy can't be read", label[k]);
            if (check) {   // the mod's own file, empty or unreadable: it doesn't fit as it is
                verdict = CHECK_REFUSED;
                snprintf(why, sizeof why, "the mod's copy can't be read, or is empty");
            }
            goto done;
        }
        if (reads->oom[k]) goto done;
        for (int x = 0; x < mods[k].njson; x++)
            if (reads->json_bad[k][x]) {
                char line[400];
                snprintf(line, sizeof line, "left out: %s: its %s %s.json can't be read", label[k],
                         raster ? "paint file" : "table", reads->stems[k][x]);
                for (char *c = line; *c; c++)   // a file name can't start a line of its own in the report
                    if ((unsigned char)*c < 0x20) *c = ' ';
                on_note(&notes, line);
            }
    }
    // A language's text file: a mod's English tables standing in where it has none of that language's (the last
    // nfallback of its json; runtime/romfs_mods.c, gather). Only tables of only some rows stand in: a whole table would
    // put English in every row of the language's table. Each gets an "english: <mod>: <table>: ..." line, a kind the
    // Mods tab's status and tags pass over; the ones left out leave json[k] (and their digests with them).
    int *english = pm->english;
    for (int k = 0; k < n; k++) {
        int c = 0, w = 0;
        for (int x = 0; x < mods[k].njson; x++) {
            if (reads->json_bad[k][x]) continue;
            BdatJson e = json[k][c];
            uint8_t d_e[32];
            memcpy(d_e, reads->d_json[k][c], 32);
            c++;
            if (x >= mods[k].njson - mods[k].nfallback) {
                int patch = bdat_json_is_patch(e.data, e.size);
                char line[400];
                snprintf(line, sizeof line, "english: %s: %s: %s", label[k], e.stem,
                         patch ? "its rows from bdat/us/, as it has no copy of this table in this language"
                               : "not used: only a table of only some rows (\"patch\": true) stands in for another "
                                 "language, as a whole table would put English in every row");
                for (char *ch = line; *ch; ch++)   // a file name can't start a line of its own in the report
                    if ((unsigned char)*ch < 0x20) *ch = ' ';
                add_line(&notes, line);
                if (!patch) {
                    free((void *)e.data);
                    continue;
                }
                e.english = 1;
                english[k]++;
            }
            memcpy(reads->d_json[k][w], d_e, 32);
            json[k][w++] = e;
        }
        njson[k] = w;
    }
    if (!game) game = game_unpack(stored, stored_n, key, &game_n, why, sizeof why);   // takes stored
    stored = NULL;
    if (!game) goto done;

    // the file name: <first 16 bytes of SHA-256(version, game copy, per mod its id, full copy and JSON tables)>-<key
    // with / as _> (a check writes and reuses nothing, so it needs none)
    if (!check) {
        Sha256 s;
        uint8_t d[32];
        sha256_init(&s);
        sha256_update(&s, VERSION, sizeof VERSION);
        sha256(game, game_n, d);
        sha256_update(&s, d, 32);
        for (int k = 0; k < n; k++) {
            sha256_update(&s, mods[k].id, strlen(mods[k].id) + 1);
            sha256_update(&s, data[k] ? "f" : "-", 1);
            sha256_update(&s, reads->d_full[k], 32);   // read_mod: SHA-256 of the full copy ("" when none)
            for (int x = 0; x < njson[k]; x++) {
                sha256_update(&s, json[k][x].stem, strlen(json[k][x].stem) + 1);
                sha256_update(&s, reads->d_json[k][x], 32);
            }
            // English tables standing in (only then, so other merges keep their names): the same bytes as a mod's own
            // copy, but another report
            if (english[k]) {
                sha256_update(&s, "e", 1);
                sha256_update(&s, &english[k], sizeof english[k]);
            }
            hash_ids(&s, ids[k], nids[k]);
            sha256_update(&s, unnamed[k] ? "l" : "m", 1);
            sha256_update(&s, own_ids[k], strlen(own_ids[k]) + 1);
            hash_settings(&s, sets[k], nsets[k]);
        }
        sha256_final(&s, d);
        hex(d, 16, name);
        name[32] = '-';
        snprintf(name + 33, sizeof name - 33, "%s", flat);
        snprintf(file, sizeof file, "%s/%s", pr.dir, name);
        snprintf(report, sizeof report, "%s.txt", file);
    }
    if (!check && strlen(file) >= cap) goto done;
    if (!check && cached_ok(file)) {
        snprintf(out, cap, "%s", file);
        ok = 1;
        reuse(key, file, "found by its inputs' contents", mods, label, n);
        if (!next) prune(pr.dir, flat, name, "");
        goto quick_note;
    }

    BdatInput base = {game, game_n, "game", NULL, 0, NULL, 0}, *in = pm->in;
    for (int k = 0; k < n; k++)
        in[k] = (BdatInput){data[k], (size_t)size[k], label[k], json[k], njson[k], ids[k], nids[k], unnamed[k],
                            own_ids[k], sets[k], nsets[k]};
    BdatSummary sum;
    char line[400];
    if (raster) {   // the world raster: whole copies' changed cells and paint files (docs/region-paint.md)
        if (!(merged = bdat_raster_combine(&base, in, n, bdat_raster_names_from_ids, in, &merged_n, on_note, &notes, why, sizeof why))) {
            if (check) verdict = CHECK_REFUSED;   // no raster or paint of the mod's could be used
            goto done;
        }
        int used = 0;   // the mods with a "raster: " line: those whose copy or paint was used
        for (const char *p = notes.text; p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL)
            used += !strncmp(p, "raster: ", 8);
        snprintf(line, sizeof line, "%d mod%s painted on the game's raster", used, used == 1 ? "" : "s");
    } else {
        bdat_merge_set_parallel(parallel_for);
        if (!(merged = bdat_merge(&base, in, n, &merged_n, &sum, on_note, &notes, why, sizeof why))) {
            if (check) verdict = CHECK_REFUSED;
            goto done;
        }
        summary_line(line, sizeof line, n, &sum, label,
                     notes.text && (!strncmp(notes.text, "kept: ", 6) || strstr(notes.text, "\nkept: ")));
    }
    if (check) {
        // a change left out is a change of the mod's that this game's file can't take (a row or a table it doesn't
        // have, a value of another shape), or a name of the mod's with no number (one its mod.json doesn't declare,
        // or the numbers ran out): either way the mod would be used in part. A mod left out whole keeps its numbers
        // (romfs_mods_numbered), so this doesn't change with its verdict.
        verdict = CHECK_FITS;
        int left = 0;
        for (const char *p = notes.text; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL) {
            const char *e = strchr(p, '\n');
            size_t len = e ? (size_t)(e - p) : strlen(p);
            if (len < 10 || memcmp(p, "left out: ", 10)) continue;
            char l[400];
            snprintf(l, sizeof l, "%.*s", (int)(len < sizeof l - 1 ? len : sizeof l - 1), p);
            // what its whole tables lack of the game's and can't get back is no change of the mod's: that is all used
            if (strstr(l, ": its whole table is used without ") || strstr(l, ": its whole file is used without ")) continue;
            const char *what = l + 10;   // "<mod's label>: ...": the mod is the one asked about
            size_t ll = strlen(label[0]);
            if (!strncmp(what, label[0], ll) && !strncmp(what + ll, ": ", 2)) what += ll + 2;
            if (!left++) snprintf(why, sizeof why, "%s", what);
        }
        if (left) {
            verdict = CHECK_REFUSED;
            if (left > 1) {
                size_t w = strlen(why);
                snprintf(why + w, sizeof why - w, " (and %d more)", left - 1);
            }
        }
        goto done;
    }
    plat_file_mkdir_p(pr.dir);
    if (!plat_file_write_atomic(file, merged, merged_n) || !write_sum(file, merged, merged_n)) {
        snprintf(why, sizeof why, "%s can't be written", file);
        goto done;
    }
    add_line(&notes, line);
    plat_file_write_atomic(report, notes.text, notes.n);
    note_report(key, report);
    if (!next) prune(pr.dir, flat, name, "");
    else prune_ahead(pr.dir, flat, name, key);
    snprintf(out, cap, "%s", file);
    ok = 1;
    rt_log("bdat merge: %s: %s, in %llu ms%s (report %s)", key, line, (unsigned long long)(plat_now_ms() - t0),
           next ? ", for the next start" : "", report);
    add_status(0, "%s: %s", key, line);
    status_events(key, strchr(notes.text, '\n') ? strchr(notes.text, '\n') + 1 : "");
    tag_events(key, strchr(notes.text, '\n') ? strchr(notes.text, '\n') + 1 : "", mods, label, n);
quick_note:
    if (qkey[0]) {   // the next start with these inputs finds this file without reading them
        char line[400];
        int w = snprintf(line, sizeof line, "%s %s\n", qkey, name);
        if (w > 0 && (size_t)w < sizeof line) plat_file_write_atomic(quick, line, (size_t)w);
    }
done:
    // (not when the raster was made but couldn't be written: its lines would claim cells for a file not served, so
    // its left-out lines go too; the status line then says it couldn't be written, and the next start tries again)
    if (!check && !ok && raster && !merged && notes.text && strchr(notes.text, '\n')) {
        // no mod's raster or paint could be used: why each was left out, in the Mods tab's lines and the mods' tags
        // (there is no report file, as nothing was made)
        status_events(key, strchr(notes.text, '\n') + 1);
        tag_events(key, strchr(notes.text, '\n') + 1, mods, label, n);
    }
    for (int k = 0; !check && !ok && k < n; k++)
        for (int i = 0; i < nids[k]; i++)
            if (ids[k][i].has_local && ids[k][i].local != ids[k][i].number &&
                (!raster || ids[k][i].kind == BDAT_ID_REGION)) {   // the raster holds only region ids
                // the game reads this mod's own numbers here, while the mod state keys it by the numbers given
                rt_log("bdat merge: %s: %s's numbers that moved are not in the file served (the mod state uses the "
                       "numbers given)", key, label[k]);
                break;
            }
    if (check) {
        if (verdict == CHECK_REFUSED && !why[0]) snprintf(why, sizeof why, "the game has no such file");
        snprintf(out, cap, "%s", why);
    } else if (!ok && full >= 0) {
        rt_log("bdat merge: %s: not merged (%s); %s's whole file is used", key, why[0] ? why : "no room for the path",
               label[full]);
        add_status(1, "%s: not merged (%s); %s's whole file is used", key, why, label[full]);
    } else if (!ok) {
        // only JSON tables, and they can't be put in: nothing served, so romfs_mods.c's romfs_mod_declines doesn't
        // claim the file and the game reads its own copy from the archive
        rt_log("bdat merge: %s: not merged (%s); the game's own copy is used", key,
               why[0] ? why : "no room for the path");
        add_status(1, "%s: not merged (%s); the game's own copy is used", key, why);
    }
    if (locked) plat_mutex_unlock(&lock);
    for (int k = 0; k < n; k++) {
        free(data[k]);
        free(ids[k]);
        free(sets[k]);
        for (int x = 0; x < njson[k]; x++) free((void *)json[k][x].data);
        free(json[k]);
        if (reads) {
            free(reads->stems[k]);
            free(reads->d_json[k]);
            free(reads->json_bad[k]);
        }
    }
    free(reads);
    free(stored);
    free(game);
    free(merged);
    free(notes.text);
    free(pm);
    return check ? verdict : ok;
}

int bdat_merge_check(const char *mount, const char *key, const BdatModFiles *mod, char *why, size_t cap) {
    if (why && cap) why[0] = 0;
    char tmp[600] = "";
    int v = serve(mount, key, mod, 1, tmp, sizeof tmp, CHECK);
    if (why && cap) snprintf(why, cap, "%s", tmp);
    return v;
}

int bdat_merge_serve(const char *mount, const char *key, const BdatModFiles *mods, int n, char *out, size_t cap) {
    return serve(mount, key, mods, n, out, cap, 0);
}

int bdat_merge_prepare(const char *mount, const char *key, const BdatModFiles *mods, int n) {
    char out[4096];
    return serve(mount, key, mods, n, out, sizeof out, 1);
}

// ---- one mod's lines, for the Mods tab's details under its row

int bdat_merge_mod_lines(const char *id, int next, char (*out)[320], int *kinds, int cap) {
    char (*files)[2500] = malloc(sizeof reports[0].files), mine[160];   // a copy, read without the lock
    struct { char label[160], id[65]; } *who_is = malloc(BDAT_MODS_MAX * sizeof *who_is);   // the mods of one report
    if (!files || !who_is) {
        free(files);
        free(who_is);
        return 0;
    }
    plat_mutex_lock_shared(&text_lock);
    const Report *r = &reports[next ? 1 : 0];
    int nf = r->nfiles;
    memcpy(files, r->files, sizeof reports[0].files);
    plat_mutex_unlock_shared(&text_lock);
    label_of(id, mine, sizeof mine);
    // ("raster: <mod>: N cell(s) painted", the raster's count per mod, listed as plain information)
    static const char *const kind_names[] = {"priority: ", "left out: ", "caveat: ", "adds nothing: ", "partly alike: ",
                                             "raster: "};
    static const int kind_of[] = {0, 1, 2, 3, 4, 0};
    int got = 0;
    for (int f = 0; f < nf && got < cap; f++) {
        uint64_t n = 0;
        char *text = (char *)plat_file_read(files[f], &n), *t;
        if (!text || !(t = realloc(text, n + 1))) {
            free(text);
            continue;
        }
        text = t;
        text[n] = 0;
        // the first line: "<key> merged from, highest priority first: ..."; then "mod: <id> <label>" per mod (serve)
        char key[256] = "";
        int nl = 0;
        char *nl1 = strchr(text, '\n');
        if (nl1) *nl1 = 0;
        const char *first = strstr(text, " merged from, highest priority first: ");
        if (first) snprintf(key, sizeof key, "%.*s", (int)(first - text), text);
        for (const char *p = nl1 ? nl1 + 1 : NULL; p && !strncmp(p, "mod: ", 5) && nl < BDAT_MODS_MAX;) {
            const char *e = strchr(p, '\n'), *sp = strchr(p + 5, ' ');
            size_t len = e ? (size_t)(e - p) : strlen(p);
            if (sp && sp < p + len && (size_t)(sp - p - 5) < sizeof who_is[0].id) {
                snprintf(who_is[nl].id, sizeof who_is[0].id, "%.*s", (int)(sp - p - 5), p + 5);
                snprintf(who_is[nl].label, sizeof who_is[0].label, "%.*s", (int)strcspn(sp + 1, "\r\n"), sp + 1);
                nl++;
            }
            p = e ? e + 1 : NULL;
        }
        // this mod's label in this merge: by its id where the report names the mods by id (a mod not among them took no
        // part, and another mod of the same name must not lend it its lines); in a report from before the "mod:" lines,
        // by its name, with the labels taken from the first line
        const char *me = NULL;
        for (int l = 0; l < nl; l++)
            if (!strcmp(who_is[l].id, id)) me = who_is[l].label;
        if (!nl && first) {
            for (const char *p = first + strlen(" merged from, highest priority first: "); *p && nl < BDAT_MODS_MAX;) {
                const char *e = strstr(p, "; ");
                size_t len = e ? (size_t)(e - p) : strcspn(p, "\r");
                who_is[nl].id[0] = 0;
                snprintf(who_is[nl++].label, sizeof who_is[0].label, "%.*s", (int)len, p);
                if (!e) break;
                p = e + 2;
            }
            me = mine;
        }
        if (!me) {
            free(text);
            continue;
        }
        for (char *p = nl1 ? nl1 + 1 : NULL; p && *p && got < cap;) {
            char *e = strchr(p, '\n');
            if (e) *e = 0;
            if (e && e > p && e[-1] == '\r') e[-1] = 0;
            for (int k = 0; k < (int)(sizeof kind_names / sizeof *kind_names); k++) {
                size_t kl = strlen(kind_names[k]);
                if (strncmp(p, kind_names[k], kl)) continue;
                // its mod: the longest label the rest starts with, as in tag_events (a label may hold ": ")
                const char *rest = p + kl, *who = NULL;
                size_t best = 0;
                for (int l = 0; l < nl; l++) {
                    size_t ll = strlen(who_is[l].label);
                    if (ll > best && !strncmp(rest, who_is[l].label, ll) && !strncmp(rest + ll, ": ", 2)) {
                        who = who_is[l].label;
                        best = ll;
                    }
                }
                if (who && !strcmp(who, me)) {
                    snprintf(out[got], 320, "%s: %s", key, p);
                    if (kinds) kinds[got] = kind_of[k];
                    got++;
                }
                break;
            }
            p = e ? e + 1 : NULL;
        }
        free(text);
    }
    free(files);
    free(who_is);
    return got;
}

// ---- a zone's placement files (gimmick/<zone>/arrangement_*.gimk): each mod's JSON records put on its copy, then
// the copies combined (bdat_gimk_apply, bdat_gimk_combine; docs/placement-files.md)

// The zone of gimmick/<zone>/...: its folder's decimal number; 0 when it is not one (a line in the log then: the
// game's zones are numbers, so only a mod zone's folder can be another name).
static uint32_t zone_of(const char *key) {
    const char *p = strncmp(key, "gimmick/", 8) ? NULL : key + 8;
    uint64_t z = 0;
    int ok = p && *p >= '0' && *p <= '9';
    for (; ok && *p >= '0' && *p <= '9'; p++)
        ok = (z = z * 10 + (uint64_t)(*p - '0')) <= 0xFFFFFFFFu;
    if (ok && *p == '/') return (uint32_t)z;
    if (!strncmp(key, "gimmick/", 8))
        rt_log("bdat merge: %s: the zone folder is not a number; a new 20-byte label gets zone 0", key);
    return 0;
}

int bdat_merge_serve_whole(const char *mount, const char *key, const BdatModFiles *mods, int n, char *out,
                           size_t cap) {
    if (n < 1 || n > BDAT_MODS_MAX || !mount || !key) return 0;
    const RtConfig *cfg = rt_config();
    if (!cfg || !cfg->profile) return 0;
    PerMod *pm = calloc(1, sizeof *pm);
    if (!pm) return 0;
    uint64_t t0 = plat_now_ms();   // before the lock: a wait for another placement file counts too
    plat_mutex_lock(&whole_lock);
    target = 0;   // this run's lines (a merge made ahead on this thread may have set it)
    forget_key(key);   // an earlier serve of it (before the mods were switched) said what no longer holds
    int ok = 0;
    char why[400] = "", dir[2100], file[2400], report[2500], name[300], flat[256], quick[2400];
    char (*label)[160] = pm->label;
    char qkey[33] = "";
    uint8_t **data = pm->data, *game = NULL, *combined = NULL, *stored = NULL, *empty = NULL;
    uint64_t *size = pm->size;
    BdatId **ids = pm->ids;
    int *nids = pm->nids;
    size_t game_n = 0, stored_n = 0, combined_n = 0, empty_n = 0;
    Notes notes = {.key = key};
    snprintf(flat, sizeof flat, "%s", key);
    for (char *c = flat; *c; c++)
        if (*c == '/' || *c == '\\') *c = '_';
    snprintf(dir, sizeof dir, "%s/bdat-merge", cfg->profile);
    snprintf(quick, sizeof quick, "%s/%s.quick", dir, flat);
    BdatGimkEdits *edits = pm->edits;
    uint32_t zone = zone_of(key);
    for (int k = 0; k < n; k++) edits[k].zone = zone;
    labels_of(mods, n, label);
    for (int k = 0; k < n; k++) ids[k] = mod_ids_of(mods[k].id, &nids[k]);   // for "@row:<name>" in a spawn group
    // the same inputs as at an earlier start (the quick key, as for the data tables): its file, unread mods
    if (!(stored = game_stored(mount, key, &stored_n, why, sizeof why))) {
        // not in the game's archive (a mod zone's file, a mod region set's): the base its maker gives, if any; a read
        // error stays one
        if (strncmp(why, "the game has no ", 16) || !(stored = gimk_base_of(key, &stored_n))) goto done;
        rt_log("bdat merge: %s: no game copy; an empty base (%zu bytes)", key, stored_n);
        add_status(0, "%s: no game copy; an empty base", key);
        // kept for the end: when nothing can be combined and no mod has a whole copy, the base itself is served, so
        // the file the archive was told a mod has opens (with no objects) instead of being missing
        int whole = 0;
        for (int k = 0; k < n; k++) whole |= mods[k].full != NULL;
        if (!whole && (empty = malloc(stored_n))) {
            memcpy(empty, stored, stored_n);
            empty_n = stored_n;
        }
    }
    if (quick_key(GIMK_VERSION, key, stored, stored_n, mods, n, ids, nids, NULL, NULL, NULL, NULL, qkey)) {
        uint64_t qn = 0;
        char *q = (char *)plat_file_read(quick, &qn), *nl = q ? strchr(q, '\n') : NULL;
        if (nl) *nl = 0;
        if (q && qn > 34 && !memcmp(q, qkey, 32) && q[32] == ' ' && !strchr(q + 33, '/') && !strchr(q + 33, '\\') &&
            snprintf(file, sizeof file, "%s/%s", dir, q + 33) < (int)cap && cached_ok(file)) {
            snprintf(out, cap, "%s", file);
            ok = 1;
            reuse(key, file, "inputs unchanged", mods, label, n);
            prune(dir, flat, q + 33, "");
        }
        free(q);
        if (ok) goto done;
    }
    for (int k = 0; k < n; k++)
        if (mods[k].full && !(data[k] = plat_file_read(mods[k].full, &size[k]))) {
            snprintf(why, sizeof why, "%s's copy can't be read", label[k]);
            goto done;
        }
    game = game_unpack(stored, stored_n, key, &game_n, why, sizeof why);   // takes stored
    stored = NULL;
    if (!game) goto done;
    // a header as a merged table's report has (its mods, then a "mod: <id> <label>" line each), for the Mods tab
    {
        char head[2400];
        size_t hn = (size_t)snprintf(head, sizeof head, "%s merged from, highest priority first:", key);
        for (int k = 0; k < n && hn < sizeof head; k++)
            hn += (size_t)snprintf(head + hn, sizeof head - hn, "%s %s", k ? ";" : "", label[k]);
        add_line(&notes, head);
        for (int k = 0; k < n; k++) {
            char line[260];
            snprintf(line, sizeof line, "mod: %s %s", mods[k].id, label[k]);
            add_line(&notes, line);
        }
    }
    // a mod's records and spawn groups (its JSON files in the file's folder), for bdat_gimk_build; a file that can't be
    // read stops the combine (as a data table's), one that can't be used is left out with a line (its other files
    // kept). A group may leave out "like" only on a copy with no groups (the JSON goes on the mod's copy, else the
    // game's); elsewhere one without it leaves out its JSON file alone, not all of the mod's records.
    for (int k = 0; k < n; k++)
        edits[k].no_groups = data[k] ? bdat_gimk_group_count(data[k], (size_t)size[k]) <= 0
                                     : bdat_gimk_group_count(game, game_n) <= 0;
    for (int k = 0; k < n; k++)
        for (int x = 0; x < mods[k].njson; x++) {
            uint64_t jn = 0;
            uint8_t *j = plat_file_read(mods[k].json[x], &jn);
            const char *base = mods[k].json[x];
            for (const char *c = base; *c; c++)
                if (*c == '/' || *c == '\\') base = c + 1;
            if (!j) {
                snprintf(why, sizeof why, "%s's %s can't be read", label[k], base);
                goto done;
            }
            char w[300] = "", line[600];
            int bad = bdat_gimk_records_json(j, (size_t)jn, ids[k], nids[k], &edits[k], w, sizeof w) < 0;
            free(j);
            if (bad) {
                snprintf(line, sizeof line, "left out: %s: its %s: %s", label[k], base, w);
                on_note(&notes, line);
            }
        }
    // the file name: SHA-256 of the rules, the game's copy and per mod its id, its copy, its JSON files and its numbers
    Sha256 s;
    uint8_t d[32];
    sha256_init(&s);
    sha256_update(&s, GIMK_VERSION, sizeof GIMK_VERSION);
    sha256(game, game_n, d);
    sha256_update(&s, d, 32);
    for (int k = 0; k < n; k++) {
        sha256_update(&s, mods[k].id, strlen(mods[k].id) + 1);
        sha256(data[k] ? data[k] : (const uint8_t *)"", data[k] ? (size_t)size[k] : 0, d);
        sha256_update(&s, d, 32);
        sha256_update(&s, &edits[k].nrec, sizeof edits[k].nrec);   // what its JSON files ask for, as read
        if (edits[k].nrec) sha256_update(&s, edits[k].rec, (size_t)edits[k].nrec * sizeof *edits[k].rec);
        sha256_update(&s, &edits[k].ngrp, sizeof edits[k].ngrp);
        if (edits[k].ngrp) sha256_update(&s, edits[k].grp, (size_t)edits[k].ngrp * sizeof *edits[k].grp);
        hash_ids(&s, ids[k], nids[k]);
    }
    if (notes.text) sha256_update(&s, notes.text, notes.n);   // its header and the JSON files left out, and why
    sha256_final(&s, d);
    hex(d, 16, name);
    name[32] = '-';
    snprintf(name + 33, sizeof name - 33, "%s", flat);
    snprintf(file, sizeof file, "%s/%s", dir, name);
    snprintf(report, sizeof report, "%s.txt", file);
    if (strlen(file) >= cap) {
        snprintf(why, sizeof why, "no room for the path");
        goto done;
    }
    if (cached_ok(file)) {
        snprintf(out, cap, "%s", file);
        ok = 1;
        reuse(key, file, "found by its inputs' contents", mods, label, n);
        prune(dir, flat, name, "");
        goto quick_note;
    }
    BdatInput base = {game, game_n, "game", NULL, 0, NULL, 0}, *in = pm->in;
    for (int k = 0; k < n; k++) in[k] = (BdatInput){data[k], (size_t)size[k], label[k], NULL, 0, ids[k], nids[k]};
    if (!(combined = bdat_gimk_build(&base, in, edits, n, &combined_n, on_note, &notes, why, sizeof why))) goto done;
    plat_file_mkdir_p(dir);
    if (!plat_file_write_atomic(file, combined, combined_n) || !write_sum(file, combined, combined_n)) {
        snprintf(why, sizeof why, "%s can't be written", file);
        goto done;
    }
    // its lines, then a summary as the last line (as a merged table's report: reuse() reads it back)
    char summary[300];
    int sn = snprintf(summary, sizeof summary, "%s: combined from %d mod%s", key, n, n == 1 ? "" : "s");
    if (sn > 0 && (size_t)sn < sizeof summary) add_line(&notes, summary);
    plat_file_write_atomic(report, notes.text ? notes.text : "", notes.n);
    note_report(key, report);
    prune(dir, flat, name, "");
    snprintf(out, cap, "%s", file);
    ok = 1;
    rt_log("bdat merge: %s: combined from %d mod%s, in %llu ms (report %s)", key, n, n == 1 ? "" : "s",
           (unsigned long long)(plat_now_ms() - t0), report);
    add_status(0, "%s: combined from %d mod%s", key, n, n == 1 ? "" : "s");
    {   // the lines after the header, as a merged table's
        const char *body = notes.text && strchr(notes.text, '\n') ? strchr(notes.text, '\n') + 1 : "";
        status_events(key, body);
        tag_events(key, body, mods, label, n);
    }
quick_note:
    if (qkey[0]) {   // the next start with these inputs finds this file without reading them
        char line[400];
        int w = snprintf(line, sizeof line, "%s %s\n", qkey, name);
        if (w > 0 && (size_t)w < sizeof line) plat_file_write_atomic(quick, line, (size_t)w);
    }
done:
    if (!ok && empty) {
        // a file the game lacks, with a base and no mod's whole copy, that couldn't be combined (records all refused,
        // a JSON file unreadable, the combined file unwritable): its empty base, so the file the archive was told a mod
        // has opens. Written only when the file there differs (the name is fixed and a game may hold it open); when it
        // can't be written either, nothing is served
        snprintf(file, sizeof file, "%s/empty-%s", dir, flat);
        plat_file_mkdir_p(dir);
        uint64_t had_n = 0;
        uint8_t *had = strlen(file) < cap ? plat_file_read(file, &had_n) : NULL;
        int same = had && had_n == empty_n && !memcmp(had, empty, empty_n);
        free(had);
        if (strlen(file) < cap && (same || plat_file_write_atomic(file, empty, empty_n))) {
            snprintf(out, cap, "%s", file);
            ok = 1;
            rt_log("bdat merge: %s: placement file not combined (%s); the empty base is used (no objects of its kind)",
                   key, why);
            add_status(1, "%s: not combined (%s); empty", key, why);
            const char *body = notes.text && strchr(notes.text, '\n') ? strchr(notes.text, '\n') + 1 : "";
            status_events(key, body);   // the records left out, and why, for the Mods tab as after a combine
            tag_events(key, body, mods, label, n);
        }
    }
    if (!ok) {
        rt_log("bdat merge: %s: placement file not combined (%s); the highest mod's whole copy, or else the game's, is "
               "used", key, why);
        add_status(1, "%s: not combined (%s)", key, why);
    }
    plat_mutex_unlock(&whole_lock);
    for (int k = 0; k < n; k++) {
        free(data[k]);
        free(ids[k]);
        bdat_gimk_edits_free(&edits[k]);
    }
    free(stored);
    free(game);
    free(combined);
    free(empty);
    free(notes.text);
    free(pm);
    return ok;
}
