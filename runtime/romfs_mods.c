// Loose RomFS mod files in place of sts.ard entries, switchable while the game runs.
//
// Layout, under the mods folder of runtime/mods.c (XCX_MOD_DIR, else "mods" beside xcx.exe):
//   romfs-enabled.txt      one mod id per line, '#' starts a comment; earlier lines win when two mods have a file
//   <id>/romfs/<path>      a file that replaces (or adds) the game file <path>, e.g. <id>/romfs/chr/np/np009001.wimdo
//
// The archive device (sts.arh/sts.ard) keeps a list of paths it declines, which the game then opens as loose
// rom:/<path> files (recomp/romfs_mods.py). Where the archive reads that list for a path, romfs_mod_declines hands it
// a list holding just that path when an enabled mod has it; the game's open of rom:/<path> then reaches fs_host.c,
// which asks romfs_mod_file for the mod's copy.
//
// The list file is read again at most twice a second, and the file map is rebuilt when its bytes change, so a mod
// manager switches mods by rewriting romfs-enabled.txt. A changed mod applies to files the game opens after that;
// what it has already loaded stays until it loads the file again.
//
// Data tables (bdat/*.bdat) are merged instead (runtime/bdat_merge.c, docs/bdat-merge.md): the copies of every enabled
// mod that has the file, whole or some of its tables as bdat-toolset JSON (bdat/<file>/<table>.json, as
// bdat/common/ITM_BeaconList.json for bdat/common.bdat), also when it is only one mod's and lacks something of the
// game's. The map keeps every enabled mod's copy of such files in
// priority order, and the first open of the data table after a rebuild asks bdat_merge_serve for the merged file,
// which then stands in for the top mod's copy. When it can't be merged, the top mod's copy is served as before (or,
// with only JSON tables, the game's own copy). The game reads most of them once, at start-up (a scene's text is read
// with the scene), so a list changed later can be merged ahead for the next start (romfs_mods_premerge). The world raster (zone/zone0001.atr) goes the same way: its
// mods' whole copies and paint files (zone/zone0001/<any>.json) are painted on the game's raster (docs/region-paint.md).
//
// A zone's placement files (gimmick/<zone>/arrangement_*.gimk) are combined the same way (docs/placement-files.md):
// when two or more enabled mods have the file, or any has records for it as JSON
// (gimmick/<zone>/arrangement_<x>/<any>.json). The game opens them at map loads; the combine runs when the archive
// asks whether a mod has the file, so one that can't be made leaves the game reading its own.
//
// A mod region's set (docs/regions.md, "Region sets") is a folder the mod names, <id>/romfs/gimmick/@<set>/, which the
// game opens as gimmick/<number>/, the number the set was given (runtime/mod_ids.c): the map keeps its files as
// gimmick/@<id>/<set>/..., so two mods' sets of one name stay apart, and lookup_from turns the number into that key.
//
// A mod can also ship <id>/romfs/<path>.xpatch, a patch of the game's own copy of <path> (runtime/file_patch.c,
// docs/file-patches.md). lookup decides between patches and whole copies: the higher mod's file wins whichever kind it
// is, in one mod the patch wins, and only the top mod's patch is used (the lower ones are kept in the map to be counted
// in the log). When the patch can't be used, the whole copy below it is served, or the game reads its own. A placement
// file that is combined takes no patch.
//
// A mod whose mod.json requires a capability this build doesn't have, or has off, or whose requires is not a list of
// names (mod_requires_unmet, runtime/mod_state.c), is left out wherever the enabled mods are read here (the file map,
// romfs_mods_enabled), as if it were turned off: it stays in romfs-enabled.txt and in the Mods tab's list
// (romfs_mods_priority), which says why. So is a mod that gives something it adds a number of its own
// (mod_strict_refused, runtime/mod_strict.c). Each rebuild decides once per mod (romfs_mods_unmet), and everything that
// reads the enabled mods uses that verdict until the next one.
#include "mod_boot.h"
#include "mod_data_pages.h"
#include "mod_id_rule.h"
#include "mod_ids.h"
#include "mod_room.h"
#include "mods.h"
#include "mod_state.h"
#include "mod_variants.h"
#include "mod_strict.h"
#include "romfs_mods.h"
#include "mod_whole.h"
#include "file_patch.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bdat_merge.h"
#include "cfg.h"
#include "fs.h"
#include "host.h"
#include "map_overlay.h"
#include "platform/platform.h"
#include "test_hooks.h"

// Whether this build has the character creator's hooks, Mustache and Beard and hairstyles alike (both are lifted from the
// same verified main). runtime/boot.c sets the capabilities creator-hairstyles and creator-facial-hair by it. gen.py writes a strong copy returning 1 into the main_table.c of
// a build lifted from the verified 2.0.0 main (recomp/avatar_beard.py TABLE_TEXT), which the
// install step compiles next to the generated code. This weak copy answers for every other build, and is the one the
// runtime library has: tools/build_game.py --make-runtime-lib builds it before any game is lifted.
__attribute__((weak)) int avatar_beard_hooks_built(void) { return 0; }

#define LIST_CAP ROMFS_LIST_BYTES   // bytes of romfs-enabled.txt
#define MOD_CAP ROMFS_MODS_MAX      // enabled mods
_Static_assert(MOD_CAP <= BDAT_MODS_MAX, "a file is merged from every enabled mod's copy");
#define CHECK_MS 500           // how often the list file is read again
#define SIG_CAP (MOD_CAP * 76)  // table_inputs: per mod "<id>#<8 hex>,"; 19 KB, so on the heap
#define LINE_CAP 512           // lines of romfs-enabled.txt the menu's switches keep
#define LINE_LEN 1024          // and the longest one, comments included (longer: the list isn't rewritten)
#define NEXT_MS 700            // romfs_mods_next: how long a change stays put before its merge starts (quick ones are one)

// key: lowercase game path without a leading '/'. host: the top mod's copy. For a data table or a JSON table that
// several mods have: every copy and its mod's id (alts[0] == host).
typedef struct {
    char *key, *host;
    char **alts, **ids;
    int nalts;
} ModFile;

// A data table merged since the last rebuild: its key and the file served for it (NULL: none).
typedef struct { char *key, *path; } Merged;
// data tables (a mod may bring the text file of every scene, over a thousand), the raster, and a zone's placement files
// for every zone with mods
#define MERGED_CAP 2048
#define STARTED_CAP 64         // data table files the game has read, the first ones, with or without a mod's copy

static PlatMutex lock = PLAT_MUTEX_INIT;   // guards files / nfiles (shared for lookups)
static ModFile *files;
static size_t nfiles;
static uint64_t files_gen;                 // counts rebuilds, so a merge made for an older map is not kept
static char order[MOD_CAP][65];            // the enabled mods with a romfs folder, highest priority first
static int norder;
static size_t npatches;                    // file patches (<path>.xpatch) in the map: none, no patch lookup per open
static Merged merged[MERGED_CAP];
static int nmerged;
// The data tables the game has read (those of start-up come first) and the mods each was made from, in priority order
// ("a,b,"), kept across rebuilds: the game reads most of them only once, at start-up, so a later list that would make
// them otherwise needs a restart.
static Merged started[STARTED_CAP];
static int nstarted;
static char start_mount[64];               // the mount the game read them from
// The merges made ahead (romfs_mods_premerge): each data table of started and its mods then, as in started.
static Merged ahead[STARTED_CAP];
static int nahead, ahead_busy;
static uint64_t changed_at;                // when the list or a mod's files last changed; under check_lock (atomic
                                           // all the same: cheap, and safe if a reader without it is ever added)
static char cur_list[LIST_CAP + 1];        // the list text the map was built from; under lock
static char *start_list;                   // the list text when the game read its first data table; under lock
static size_t list_whole_lines(char *text, size_t n);
static int stale_now(void);
static int ahead_state(void);
static void refresh_sigs(void);
static __thread int looked_here;   // refresh_sigs ran on this thread since check() cleared it
static PlatMutex check_lock = PLAT_MUTEX_INIT;
static char root[4096];
static int root_state;                     // 0 not looked up, 1 found, -1 none
static char list_seen[LIST_CAP + 1];
static int64_t list_len_seen = -2;         // -2: never read
static uint32_t asked, answered;           // the rebuilds asked for (ask_rebuild), and the last one the map holds
static uint64_t next_check_ms;
static int claim_logs;
static int in_world = -1;                  // romfs_game_in_world: -1 not known yet, 0 at the title, 1 in the world

static int mods_root(void) {
    if (root_state) return root_state > 0;
    root_state = -1;
    const char *configured = cfg_get("XCX_MOD_DIR");   // the environment first, then xcx.ini, then mods beside xcx.exe
    if (configured && *configured) {
        // A missing drive must not send catalog installs or script mods to a different folder.
#ifdef _WIN32
        int absolute = (isalpha((unsigned char)configured[0]) && configured[1] == ':' &&
                        (configured[2] == '/' || configured[2] == '\\')) ||
                       !strncmp(configured, "\\\\", 2) || !strncmp(configured, "//", 2);
#else
        int absolute = configured[0] == '/';
#endif
        if (!absolute || strlen(configured) >= sizeof root - 64 || !plat_dir_exists(configured)) {
            rt_log("mods: cannot use XCX_MOD_DIR '%s', expected an existing absolute folder", configured);
            return 0;
        }
        strcpy(root, configured);
    } else {
        if (!plat_exe_path(root, sizeof root - 64)) return 0;
        char *slash = strrchr(root, '/'), *back = strrchr(root, '\\');
        if (back && (!slash || back > slash)) slash = back;
        if (!slash) return 0;
        strcpy(slash + 1, "mods");
    }
    root_state = 1;
    return 1;
}

typedef struct {
    ModFile *v;
    size_t n, cap;
    char host[4096];
    size_t hlen;
    char key[1024];
    size_t klen;
    const char *id;                        // the mod being walked
    int made;                              // in the files the game made for it (romfs_mods_builder)
    int tables;                            // only the data tables (bdat/): the next start's view
    uint32_t *slots;                       // v by key: index + 1, 0 empty; a power of two of them, at most half full
    size_t nslots;
} Walk;

static int ends(const char *s, const char *tail) {
    size_t n = strlen(s), t = strlen(tail);
    return n > t && !strcmp(s + n - t, tail);
}

// A zone's placement file (gimmick/<zone>/arrangement_*.gimk), or (tail ".json") a file of its records in its folder.
static int in_gimmick(const char *key, const char *tail) {
    return !strncmp(key, "gimmick/", 8) && strstr(key, "/arrangement_") && ends(key, tail);
}
static int is_gimk(const char *key) { return in_gimmick(key, ".gimk"); }

// The world raster (which map region each cell is), and its paint files (zone/zone0001/<any>.json): every mod's
// copy and paint is put on the game's raster (bdat_raster_combine, docs/region-paint.md).
static int is_raster(const char *key) { return !strcmp(key, BDAT_RASTER_KEY); }
static int is_paint(const char *key) {
    return !strncmp(key, "zone/zone0001/", 14) && !strchr(key + 14, '/') && ends(key, ".json");
}
// A chart's manifest and paint files (zone/chart.json, zone/chart/<any>.json), for runtime/far_zone.c: the game never
// reads them.
#define CHART_KEY "zone/chart.json"
static int is_chart(const char *key) {
    return !strcmp(key, CHART_KEY) ||
           (!strncmp(key, "zone/chart/", 11) && !strchr(key + 11, '/') && ends(key, ".json"));
}

// Files of which every mod's copy is kept, not only the top one's: a data table (bdat/....bdat) or a table of one as
// bdat-toolset JSON (bdat/.../<table>.json), which are merged, a placement file or a file of its records
// (gimmick/<zone>/arrangement_<x>/<any>.json), which are combined, the raster and its paint files, which are painted,
// a chart's manifest and paint files (each mod's are read by runtime/far_zone.c), and a file patch (<path>.xpatch), of
// which only the top one is used but the lower ones are counted for the log.
static int keeps_every_copy(const char *key) {
    return (!strncmp(key, "bdat/", 5) && strlen(key) > 10 && (ends(key, ".bdat") || ends(key, ".json"))) ||
           is_gimk(key) || in_gimmick(key, ".json") || is_raster(key) || is_paint(key) || is_chart(key) ||
           ends(key, FILE_PATCH_EXT);
}

// The mod id of a host path <root>/<id>/romfs/..., into id; a version that waits for the next start is in
// <root>/.queue/<ready or back>/<id>/ (runtime/mod_journal.h).
static void id_of(const char *host, char *id, size_t cap) {
    size_t r = strlen(root);
    const char *p = strlen(host) > r ? host + r + 1 : host;
    if (!strncmp(p, ".queue/", 7) && strchr(p + 7, '/')) p = strchr(p + 7, '/') + 1;
    const char *e = strchr(p, '/');
    size_t n = e ? (size_t)(e - p) : strlen(p);
    if (n >= cap) n = cap - 1;
    memcpy(id, p, n);
    id[n] = 0;
}

// Another mod's copy of a data table the map already has, after the earlier mods' copies.
static int add_alt(ModFile *f, const char *host, const char *id) {
    char **a = realloc(f->alts, (size_t)(f->nalts + 2) * sizeof *a), **d;
    if (!a) return 0;
    f->alts = a;
    if (!(d = realloc(f->ids, (size_t)(f->nalts + 2) * sizeof *d))) return 0;
    f->ids = d;
    if (!f->nalts) {
        char first[80];
        id_of(f->host, first, sizeof first);
        a[0] = f->host;
        d[0] = strdup(first);
        f->nalts = 1;
    }
    a[f->nalts] = strdup(host);
    d[f->nalts] = strdup(id);
    f->nalts++;
    return 1;
}

static void free_file(ModFile *f) {
    for (int i = 1; i < f->nalts; i++) free(f->alts[i]);
    for (int i = 0; i < f->nalts; i++) free(f->ids[i]);
    free(f->alts);
    free(f->ids);
    free(f->key);
    free(f->host);
}

// gimmick/@<set>/...: the mod's id goes in front of the set's name (the top of this file), in w->key. 0 when the key has
// no room for it (the file is then left out, as one with too long a path is).
static int set_key(Walk *w) {
    size_t il = strlen(w->id), n = strlen(w->key);
    if (n + il + 2 > sizeof w->key) return 0;
    memmove(w->key + 9 + il + 1, w->key + 9, n - 9 + 1);
    memcpy(w->key + 9, w->id, il);
    w->key[9 + il] = '/';
    return 1;
}

// 1 when the last copy f has is of mod id: one of its variants had the file, which stands in for its romfs/ copy.
static int last_of(const ModFile *f, const char *id) {
    if (f->nalts) return !strcmp(f->ids[f->nalts - 1], id);
    char first[80];
    id_of(f->host, first, sizeof first);
    return !strcmp(first, id);
}

static uint32_t fnv(uint32_t h, const void *p, size_t n) {
    for (const uint8_t *b = p; n--; b++) h = (h ^ *b) * 16777619u;
    return h;
}

// The slot of key in w->slots: the one with its entry, or the empty one it goes in.
static size_t slot_of(const Walk *w, const char *key) {
    size_t s = fnv(2166136261u, key, strlen(key)) & (w->nslots - 1);
    while (w->slots[s] && strcmp(w->v[w->slots[s] - 1].key, key)) s = (s + 1) & (w->nslots - 1);
    return s;
}

static int add_file(Walk *w) {
    if (w->made && keeps_every_copy(w->key)) return 1;   // those are found by their mod's folder, which made files are not in
    if (2 * (w->n + 1) > w->nslots) {   // twice the slots, every entry placed again
        size_t n = w->nslots ? w->nslots * 2 : 1024;
        uint32_t *slots = calloc(n, sizeof *slots);
        if (!slots) return 0;
        free(w->slots);
        w->slots = slots;
        w->nslots = n;
        for (size_t i = 0; i < w->n; i++) slots[slot_of(w, w->v[i].key)] = (uint32_t)i + 1;
    }
    size_t slot = slot_of(w, w->key);
    if (w->slots[slot]) {   // an earlier mod's file wins, and in a mod, its variant's over romfs/ (rebuild walks it first)
        ModFile *f = &w->v[w->slots[slot] - 1];
        return keeps_every_copy(w->key) && !last_of(f, w->id) ? add_alt(f, w->host, w->id) : 1;
    }
    if (w->n == w->cap) {
        size_t cap = w->cap ? w->cap * 2 : 256;
        ModFile *v = realloc(w->v, cap * sizeof *v);
        if (!v) return 0;
        w->v = v;
        w->cap = cap;
    }
    memset(&w->v[w->n], 0, sizeof w->v[w->n]);
    w->v[w->n].key = strdup(w->key);
    w->v[w->n].host = strdup(w->host);
    if (!w->v[w->n].key || !w->v[w->n].host) return 0;
    w->slots[slot] = (uint32_t)++w->n;
    return 1;
}

static int walk_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Walk *w = ctx;
    size_t n = strlen(name), hl = w->hlen, kl = w->klen;
    if (!n || !strcmp(name, ".") || !strcmp(name, "..") || hl + n + 2 >= sizeof w->host ||
        kl + n + 2 >= sizeof w->key)
        return 1;   // skipped; plat_fs_list goes on while the callback returns nonzero
    w->host[hl] = '/';
    memcpy(w->host + hl + 1, name, n + 1);
    if (kl) w->key[kl] = '/';
    char *k = w->key + (kl ? kl + 1 : 0);
    for (size_t i = 0; i <= n; i++) k[i] = (char)tolower((unsigned char)name[i]);
    w->hlen = hl + 1 + n;
    w->klen = (kl ? kl + 1 : 0) + n;
    if (w->tables && !kl && strcmp(w->key, "bdat")) {
        // nothing the next start's tables are made from
    } else if (kind == PLAT_FS_DIR) plat_fs_list(w->host, walk_entry, w);
    else if (kind == PLAT_FS_FILE) {
        char key[sizeof w->key];
        size_t klen = w->klen;
        memcpy(key, w->key, klen + 1);
        if (strncmp(w->key, "gimmick/@", 9) || set_key(w)) add_file(w);
        else rt_log("romfs mods: %s: %s left out: its path is too long", w->id, key);
        memcpy(w->key, key, klen + 1);
        w->klen = klen;
    }
    w->hlen = hl;
    w->klen = kl;
    w->host[hl] = 0;
    w->key[kl] = 0;
    return 1;
}

static int by_key(const void *a, const void *b) { return strcmp(((const ModFile *)a)->key, ((const ModFile *)b)->key); }

static int valid_id(const char *id, size_t n) { return mod_id_valid(id, n); }

// the map's lookups, defined below
static ModFile *find(const char *key);
static void json_range(const char *key, size_t *lo, size_t *hi);
static int is_json_of(const char *key, size_t prefix);

// Rebuilds the file map from the list file's text (NUL-terminated).
// Bumped at each rebuild (the enabled list changed, or a mod was updated in place), under lock with the new map: a part
// that sees the new number and then looks a file up (lookup takes lock) gets the new map's answer, never the old one's.
static uint32_t generation;

static const RomfsModsBuilder *builder;
void romfs_mods_builder(const RomfsModsBuilder *b) { __atomic_store_n(&builder, b, __ATOMIC_RELEASE); }

static const RomfsModsBuilder *builder_of(const char *id, char dir[4200]) {
    const RomfsModsBuilder *b = __atomic_load_n(&builder, __ATOMIC_ACQUIRE);
    return b && snprintf(dir, 4200, "%s/%s", root, id) < 4200 ? b : NULL;
}
int romfs_mods_making(const char *id, RomfsMaking *out) {
    char dir[4200];
    const RomfsModsBuilder *b = id && valid_id(id, strlen(id)) && mods_root() ? builder_of(id, dir) : NULL;
    return b && b->making ? b->making(dir, out) : 0;
}
void romfs_mods_unmake(const char *id, const char *now) {
    char dir[4200];
    const RomfsModsBuilder *b = id && valid_id(id, strlen(id)) && mods_root() ? builder_of(id, dir) : NULL;
    if (b && b->unmake) b->unmake(dir, now);
}

// Why the mod in folder id is left out: mod_requires_unmet's answer (1, 2) with what it needs in why, or
// ROMFS_MOD_NUMBERED with the file, the number and the fix (mod_strict_refused; a mod that needs something the build
// lacks is told that first); 0 loaded. *later: as mod_strict_refused's.
// Then, for a mod that is all or nothing or names its game versions (runtime/mod_whole.c), ROMFS_MOD_VERSION or
// ROMFS_MOD_UNFIT, or for any mod ROMFS_MOD_VARIANTS (its variants can't be used); its files are looked at only with
// files (the rebuild: mod_whole.h says why). Last, for a mod let in so far, ROMFS_MOD_BUILDING, _UNBUILT or _READY.
static int judge_files(const char *id, char *why, size_t cap, int *later, int files) {
    if (later) *later = 0;
    int unmet = mod_requires_unmet(id, why, cap);
    if (unmet) return unmet;
    if (mod_strict_refused(id, why, cap, later)) return ROMFS_MOD_NUMBERED;
    int wait = 0, whole = mod_whole_refused(id, why, cap, &wait, files);
    if (later) *later |= wait;
    return romfs_mods_unmet_of(whole);
}
static int judge(const char *id, char *why, size_t cap, int *later, int files) {
    const int unmet = judge_files(id, why, cap, later, files);
    const RomfsModsBuilder *b = __atomic_load_n(&builder, __ATOMIC_ACQUIRE);
    char dir[4200];
    if (unmet || !b || (size_t)snprintf(dir, sizeof dir, "%s/%s", root, id) >= sizeof dir) return unmet;
    const int built = b->state(dir, why, cap);
    return built == 1 ? ROMFS_MOD_BUILDING : built == 3 ? ROMFS_MOD_READY : built ? ROMFS_MOD_UNBUILT : 0;
}

// A co-op room (mod_room.h): the runtime library has these stand in where nothing else says (tests); the game has online_route.c's and
// mod_catalog_running.c's.
__attribute__((weak)) int mod_room_on(void) { return 0; }
__attribute__((weak)) int mod_room_never(const char *folder) { return (void)folder, 0; }
__attribute__((weak)) void rt_mods_look_again(void) {}   // runtime/mods.c

// judge's answer for this run, where a mod it lets in may still have to wait for a co-op room to be over: ROMFS_MOD_ROOM. The next start
// (next_view) has no room.
static int judge_now(const char *id, char *why, size_t cap, int *later, int files) {
    const int unmet = judge(id, why, cap, later, files);
    if (unmet || !mod_room_keeps_out(id)) return unmet;
    if (why && cap) snprintf(why, cap, "it isn't for co-op, and a co-op room is on");
    return ROMFS_MOD_ROOM;
}
int romfs_mods_would(const char *folder, char *why, size_t cap, int *later) { return judge_files(folder, why, cap, later, 0); }

// The verdicts of the last rebuild (judge's answer and reason for each mod it looked at), so
// every reader of the enabled mods and the Mods tab agree with the file map until the next rebuild; judged under
// check_lock while the list is walked, published under lock with the map.
#define JUDGED_CAP MOD_CAP
// later: judged again soon. was_in: it isn't for co-op and was let in with no room on, so it keeps rooms out and none puts it out
typedef struct { char id[65]; int unmet, later, was_in; char why[ROMFS_MOD_WHY]; } Judged;
static Judged judging[JUDGED_CAP], judged[JUDGED_CAP];
static int njudging, njudged;
#define OVER_WHY "%d mods of game files are on above it, the most at once"   // why a mod past MOD_CAP is left out
// Whether a mod that isn't for co-op was in before there was a room. A look at the mods between a card's question and its answer must not
// put it out: the room would open, with what the game read of it at the start still in use. Under check_lock, as rebuild.
static int in_before_room(const char *id) {
    for (int i = 0; i < njudged; i++)
        if (!strcmp(judged[i].id, id)) return !judged[i].unmet && judged[i].was_in;
    return 0;
}

static int room_waits;    // a mod is left out for a co-op room: looked at again when that is over (room_over)
static int judge_again;   // a mod's verdict needs the game's tables, which the last rebuild came too early for

// mods/mod-status.txt: each enabled mod's verdict at the last look at the list, for XCX-Setup (installer/mods.py),
// which shows it beside the mod while the game isn't running. One line per mod, tab-separated:
// <folder> <applied | not applied | left out | checking> <reason, or nothing>. "not applied": all or nothing, or made
// for another game version (runtime/mod_whole.c), or no library can be made of its .wasm; "left out": a requirement
// unmet, a number it gives (mod_strict.c), or its library is being made or was too late for this run; "checking": its files are looked at once the game's archive is mounted. Written only when it changed,
// and only once a mod is not applied (or the file is there already): with every mod applied there's nothing to say.
// over: the nover mods past MOD_CAP, a line each (NULL: none).
static void write_status(const Judged *j, int n, const char *over, int nover) {
    size_t cap = 200 + (size_t)n * (sizeof j->id + sizeof j->why + 120) + (size_t)nover * 200;
    if (mod_boot_without_mods()) return;   // the file keeps what the last start with mods said
    char *text = malloc(cap), path[4200];
    if (!text) return;
    size_t w = (size_t)snprintf(text, cap, "# Written by xcx.exe at each look at romfs-enabled.txt: mod, state, reason\n");
    for (int i = 0; i < n && w < cap; i++) {
        const char *state = romfs_mods_not_applied(j[i].unmet) ? "not applied"
                          : j[i].unmet ? "left out" : j[i].later ? "checking" : "applied";
        char why[ROMFS_MOD_WHY + 120];
        if (mod_whole_reason(j[i].unmet, j[i].why, why, sizeof why))
            ;
        else if (j[i].unmet == ROMFS_MOD_NUMBERED)
            snprintf(why, sizeof why, "it numbers what it adds instead of naming it: %s", j[i].why);
        else if (j[i].unmet == 2)
            snprintf(why, sizeof why, "its mod.json's requires is not a list of names");
        else if (j[i].unmet)
            snprintf(why, sizeof why, "needs %s", j[i].why);
        else
            why[0] = 0;
        for (char *c = why; *c; c++)   // one line per mod
            if (*c == '\t' || *c == '\n' || *c == '\r') *c = ' ';
        w += (size_t)snprintf(text + w, cap - w, "%s\t%s\t%s\n", j[i].id, state, why);
    }
    for (const char *p = over; p && *p && w < cap;) {
        int len = (int)strcspn(p, "\n");
        w += (size_t)snprintf(text + w, cap - w, "%.*s\tleft out\t" OVER_WHY "\n", len, p, MOD_CAP);
        p += len + (p[len] == '\n');
    }
    if (w >= cap) w = cap - 1;
    snprintf(path, sizeof path, "%s/mod-status.txt", root);
    int any = nover > 0;
    for (int i = 0; i < n && !any; i++) any = j[i].unmet != 0;   // "checking" before the mount is no news
    uint64_t had_n = 0;
    uint8_t *had = plat_file_read(path, &had_n);
    int same = had && had_n == w && !memcmp(had, text, w);
    if (!same && (any || had) && !plat_file_write_atomic(path, text, w)) rt_log("romfs mods: %s can't be written", path);
    free(had);
    free(text);
}

static void ask_rebuild(void);

// Under check_lock.
static void rebuild(const char *list) {
    Walk w = {0};
    int mods = 0;
    char line[256];
    static char ids[MOD_CAP][65];
    njudging = 0;
    int again = 0, room = 0;
    char *over = NULL;   // the mods past MOD_CAP, "<id>\n" each
    size_t over_len = 0;
    int nover = 0;
    for (const char *p = list; *p;) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n && p[n - 1] == '\r') n--;
        if (n && n < sizeof line && p[0] != '#') {
            memcpy(line, p, n);
            line[n] = 0;
            int valid = valid_id(line, n), dup = 0;
            for (int i = 0; valid && i < njudging && !dup; i++) dup = !strcmp(judging[i].id, line);
            if (dup) {   // listed twice: its first line counts
                if (!e) break;
                p = e + 1;
                continue;
            }
            if (valid && njudging == JUDGED_CAP) {   // past the most at once: named in the log and in mod-status.txt
                int known = 0;
                for (const char *o = over; o && *o && !known; o += strcspn(o, "\n") + 1)
                    known = !strncmp(o, line, n) && o[n] == '\n';
                char *more = known ? NULL : realloc(over, over_len + n + 2);
                if (more) {
                    over = more;
                    over_len += (size_t)snprintf(over + over_len, n + 2, "%s\n", line);
                    if (nover++ < 16) rt_log("romfs mods: %s left out: " OVER_WHY, line, MOD_CAP);
                }
                if (!e) break;
                p = e + 1;
                continue;
            }
            char why[ROMFS_MOD_WHY];
            int later = 0, unmet = valid ? judge_now(line, why, sizeof why, &later, 1) : 0;
            const int was_in = (!unmet || unmet == ROMFS_MOD_ROOM) && in_before_room(line);   // also when the room opens later in this look
            if (was_in) unmet = 0;
            again |= later;
            room |= unmet == ROMFS_MOD_ROOM;
            if (valid) {
                Judged *j = &judging[njudging++];
                memcpy(j->id, line, n + 1);
                j->unmet = unmet;
                j->later = later;
                j->was_in = was_in;
                snprintf(j->why, sizeof j->why, "%s", unmet ? why : "");
            }
            char reason[ROMFS_MOD_WHY + 120];
            if (mod_whole_reason(unmet, why, reason, sizeof reason)) {
                rt_log("romfs mods: %s %s: %s", line, romfs_mods_not_applied(unmet) ? "not applied" : "left out", reason);
            } else if (unmet == ROMFS_MOD_NUMBERED) {
                rt_log("romfs mods: %s left out: what a mod adds must go by name alone: %s", line, why);
            } else if (unmet == 2) {
                rt_log("romfs mods: %s left out: its mod.json's requires is not a list of names", line);
            } else if (unmet) {
                rt_log("romfs mods: %s left out: needs %s (unknown to this build, or off)", line, why);
            } else if (valid) {
                // the variants that hold at this start (docs/mod-settings.md, "Variants"), each a folder laid out as
                // romfs/ is, walked before it: their files win over its, an earlier variant's over a later's. judge
                // left the mod out when one can't be used, so -1 here is a mod.json changed since: left out too.
                char vars[MOD_MANIFEST_VARIANTS + 1][MOD_VARIANT_PATH], vwhy[300];
                int nv = mod_state_variants(line, vars, MOD_MANIFEST_VARIANTS, vwhy, sizeof vwhy);
                int len = snprintf(w.host, sizeof w.host, "%s/%s/romfs", root, line);
                int base = len > 0 && (size_t)len < sizeof w.host && plat_fs_kind(w.host) == PLAT_FS_DIR;
                char made[1300], built[4200];
                const RomfsModsBuilder *b = builder_of(line, built);
                const int has_made = nv >= 0 && b && b->files && b->files(built, made, sizeof made);
                if (nv < 0) {
                    rt_log("romfs mods: %s not applied: a variant can't be used: %s", line, vwhy);
                } else if (base || nv > 0 || has_made) {   // romfs/ may be missing when every file is a variant's
                    snprintf(vars[nv], sizeof vars[nv], "romfs");
                    w.id = line;
                    for (int v = 0; v <= nv; v++) {
                        len = snprintf(w.host, sizeof w.host, "%s/%s/%s", root, line, vars[v]);
                        w.hlen = (size_t)len;
                        w.klen = 0;
                        w.key[0] = 0;
                        if (v < nv ? !mod_state_variant_dir(root, line, vars[v]) : !base) continue;   // judge says so
                        if (v < nv) rt_log("romfs mods: %s: variant %s used", line, vars[v]);
                        plat_fs_list(w.host, walk_entry, &w);
                    }
                    if (has_made) {   // last: a file of the mod's own wins over one made for it
                        w.hlen = (size_t)snprintf(w.host, sizeof w.host, "%s/romfs", made);
                        w.klen = 0, w.key[0] = 0, w.made = 1;
                        plat_fs_list(w.host, walk_entry, &w);
                        w.made = 0;
                    }
                    memcpy(ids[mods], line, n + 1);
                    mods++;
                } else {
                    char json[4300];
                    snprintf(json, sizeof json, "%s/%s/mod.json", root, line);
                    if (plat_fs_kind(json) == PLAT_FS_FILE) rt_log("romfs mods: %s: data or rules alone, no files of the game's", line);
                    else rt_log("romfs mods: %s has no romfs folder", line);
                }
            } else {
                rt_log("romfs mods: romfs-enabled.txt has an invalid id");
            }
        }
        if (!e) break;
        p = e + 1;
    }
    free(w.slots);
    if (w.n) qsort(w.v, w.n, sizeof *w.v, by_key);
    plat_mutex_lock(&lock);
    snprintf(cur_list, sizeof cur_list, "%s", list);
    ModFile *old = files;
    size_t nold = nfiles;
    files = w.v;
    nfiles = w.n;
    __atomic_add_fetch(&generation, 1, __ATOMIC_RELAXED);
    npatches = 0;
    for (size_t i = 0; i < w.n; i++) npatches += (size_t)ends(w.v[i].key, FILE_PATCH_EXT);
    size_t table_patches = 0;
    for (size_t i = 0; i < w.n; i++) table_patches += (size_t)ends(w.v[i].key, ".bdat" FILE_PATCH_EXT);
    // patches of placement files that are combined (a mod has records for the file, or two have it whole): lookup
    // serves them only while no combine runs, so the ones left out are known here, once per list
    size_t gimk_patches = 0;
    char gimk_names[400] = "";
    int gimk_more = 0;
    for (size_t i = 0; i < w.n; i++) {
        const char *pk = w.v[i].key;
        size_t n = strlen(pk);
        if (n <= sizeof FILE_PATCH_EXT - 1 || !ends(pk, ".gimk" FILE_PATCH_EXT)) continue;
        char key[1100];
        if (n - (sizeof FILE_PATCH_EXT - 1) >= sizeof key) continue;
        memcpy(key, pk, n - (sizeof FILE_PATCH_EXT - 1));
        key[n - (sizeof FILE_PATCH_EXT - 1)] = 0;
        if (!is_gimk(key)) continue;
        ModFile *g = find(key);
        size_t lo = 0, hi = 0, nj = 0;
        json_range(key, &lo, &hi);
        for (size_t j = lo; j < hi; j++) nj += (size_t)is_json_of(files[j].key, strlen(key) - 4);
        if (!nj && !(g && g->nalts >= 2)) continue;
        size_t len = strlen(gimk_names);
        if (!gimk_more && len + n + 2 < sizeof gimk_names)
            snprintf(gimk_names + len, sizeof gimk_names - len, "%s%s", len ? ", " : "", pk);
        else gimk_more = 1;   // the count says how many; the line names what fits
        gimk_patches++;
    }
    files_gen++;
    int held = room;   // now, or until this look
    for (int i = 0; i < njudged; i++) held |= judged[i].unmet == ROMFS_MOD_ROOM;
    memcpy(judged, judging, (size_t)njudging * sizeof *judged);
    njudged = njudging;
    __atomic_store_n(&judge_again, again, __ATOMIC_RELEASE);
    __atomic_store_n(&room_waits, room, __ATOMIC_RELEASE);
    memcpy(order, ids, sizeof order);
    norder = mods;
    int ngone = nmerged;
    Merged *gone = malloc((size_t)(ngone ? ngone : 1) * sizeof *gone);
    if (!gone) ngone = 0;   // out of memory: the old paths are not given back
    if (ngone) memcpy(gone, merged, (size_t)ngone * sizeof *gone);
    nmerged = 0;
    file_patch_forget();   // patched files too, before any lookup sees the new map: the next open uses its patches
    plat_mutex_unlock(&lock);
    for (int i = 0; i < ngone; i++) {
        free(gone[i].key);
        free(gone[i].path);
    }
    free(gone);
    for (size_t i = 0; i < nold; i++) free_file(&old[i]);
    free(old);
    // the script host reads the lists only when told to: from here on it knows of the script that waits, and starts it when the room is over,
    // or that it is off the list again
    if (held) rt_mods_look_again();
    // a room that opened after a mod was let in and before the map said so didn't see it (mod_room.h): judged again. One that opens from here on
    // sees the map as it is now: what is in and isn't for co-op keeps it out
    const int room_now = mod_room_on();
    for (int i = 0; i < njudging; i++) {
        if (judging[i].unmet) continue;
        const int never = mod_room_never(judging[i].id);
        if (never == judging[i].was_in) continue;
        if (room_now) {
            if (never) ask_rebuild();
            continue;
        }
        plat_mutex_lock(&lock);
        judged[i].was_in = never;
        plat_mutex_unlock(&lock);
    }
    write_status(judging, njudging, over, nover);
    free(over);
    if (nover) rt_log("romfs mods: %d mod%s left out: at most %d are on at once, the first ones of romfs-enabled.txt", nover,
                      nover == 1 ? "" : "s", MOD_CAP);
    rt_log("romfs mods: %d mod%s, %zu file%s", mods, mods == 1 ? "" : "s", w.n, w.n == 1 ? "" : "s");
    if (table_patches)   // lookup puts patches only on files that aren't data tables
        rt_log("romfs mods: %zu file patch(es) of data tables not used: data tables are merged instead (bdat-merge.md)",
               table_patches);
    if (gimk_patches)   // and none on a placement file that is combined
        rt_log("romfs mods: %zu file patch(es) of placement files not used: those files are combined from whole copies "
               "and records (placement-files.md): %s%s", gimk_patches, gimk_names, gimk_more ? ", ..." : "");
}

// The mods left out for a co-op room come in now that it is over: judged again at the next check.
static void room_over(void) {
    if (__atomic_load_n(&room_waits, __ATOMIC_ACQUIRE) && !mod_room_on() && __atomic_exchange_n(&room_waits, 0, __ATOMIC_ACQ_REL)) ask_rebuild();
}

// Reads romfs-enabled.txt again when CHECK_MS passed, and rebuilds when it changed. One thread checks at a time;
// the others go on with the current map. look (the Mods tab's refresh): also look at the mod files.
// Nothing is merged here: the game's own reads come this way, in play too (romfs_mods_next does it, for the catalog).
static void check(int look) {
    room_over();
    uint64_t now = plat_now_ms();
    int timed = now >= __atomic_load_n(&next_check_ms, __ATOMIC_RELAXED);
    // A mod waits for the game's files: looked at again as soon as they are there, before a table is served. A thread
    // that opens a file meanwhile waits for that look: with the map as it was, a table of the mod could still be
    // served, and the game reads its tables once.
    const char *mount = romfs_mount_name();
    int again = __atomic_load_n(&judge_again, __ATOMIC_ACQUIRE) && mount && *mount;
    if (again) {
        plat_mutex_lock(&check_lock);
        again = __atomic_load_n(&judge_again, __ATOMIC_RELAXED);   // 0: the thread waited for has looked
        if (!again && !timed && !look) {
            plat_mutex_unlock(&check_lock);
            return;
        }
    } else if ((!timed && !look) || !plat_mutex_trylock(&check_lock)) {
        return;
    }
    int due = again || timed;
    looked_here = 0;
    if (due) __atomic_store_n(&next_check_ms, now + CHECK_MS, __ATOMIC_RELAXED);
    if (due && mods_root()) {
        const uint32_t ask = __atomic_load_n(&asked, __ATOMIC_ACQUIRE);   // before the list is read
        char path[4200];
        static char buf[LIST_CAP + 2];   // under check_lock
        snprintf(path, sizeof path, "%s/romfs-enabled.txt", root);
        int64_t len = -1;
        PlatFile *f = mod_boot_without_mods() ? NULL : plat_file_open(path);   // without mods: as if there were no list
        if (f) {
            len = plat_file_pread(f, buf, LIST_CAP + 1, 0);
            plat_file_close(f);
        }
        if (len < 0) len = -1;
        buf[len > 0 ? len : 0] = 0;
        int cut = len > LIST_CAP;
        if (cut) len = (int64_t)list_whole_lines(buf, (size_t)len);
        if (again || ask != __atomic_load_n(&answered, __ATOMIC_RELAXED) || len != list_len_seen || (len > 0 && memcmp(buf, list_seen, (size_t)len))) {
            if (cut) rt_log("romfs mods: romfs-enabled.txt is longer than %d bytes; the lines past them are not read", LIST_CAP);
            memcpy(list_seen, buf, (size_t)(len > 0 ? len : 0) + 1);
            list_len_seen = len;
            if (len >= 0 || nfiles) rebuild(buf);
            __atomic_store_n(&changed_at, now, __ATOMIC_RELAXED);
            refresh_sigs();   // the files of the list as it is now (a list change is rare: this is no timer)
        }
        __atomic_store_n(&answered, ask, __ATOMIC_RELEASE);
    }
    if (look && !looked_here) refresh_sigs();
    plat_mutex_unlock(&check_lock);
}

static void maybe_reload(void) { check(0); }
// Rebuilt from the list at the next check even when its bytes are the same.
static void ask_rebuild(void) {
    __atomic_add_fetch(&asked, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&next_check_ms, 0, __ATOMIC_RELAXED);
}

// romfs-enabled.txt's n bytes, NUL-terminated: past LIST_CAP, cut after the last whole line within it. The length kept.
static size_t list_whole_lines(char *text, size_t n) {
    if (n <= LIST_CAP) return n;
    n = LIST_CAP;
    while (n && text[n - 1] != '\n') n--;
    text[n] = 0;
    return n;
}

// A file map to look in: the one of this run (live, under lock), or the one the next start will have (next_view).
typedef struct {
    ModFile *files;
    size_t n;
    char (*order)[65];
    int norder;
} View;
static View live(void) { return (View){files, nfiles, order, norder}; }

// The entry for key, or NULL.
static ModFile *find_in(const View *v, const char *key) {
    size_t lo = 0, hi = v->n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        int d = strcmp(v->files[mid].key, key);
        if (!d) return &v->files[mid];
        if (d < 0) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}

// The entry for key in this run's map, or NULL; under lock.
static ModFile *find(const char *key) {
    View v = live();
    return find_in(&v, key);
}

// Where the name of a JSON file of key starts in its key: past "<key without its extension>/".
static size_t json_prefix(const char *key) {
    const char *dot = strrchr(key, '.');
    return (size_t)((dot ? dot : key + strlen(key)) - key) + 1;
}

// The entries of key's JSON files (bdat/common.bdat: bdat/common/<table>.json; zone/zone0001.atr:
// zone/zone0001/<paint>.json), as [*lo, *hi).
static void json_range_in(const View *v, const char *key, size_t *lo, size_t *hi) {
    char prefix[1100];
    size_t n = json_prefix(key) - 1;   // without the extension (".bdat", ".gimk", ".atr")
    *lo = *hi = 0;
    if (n + 2 > sizeof prefix) return;
    memcpy(prefix, key, n);
    prefix[n++] = '/';
    prefix[n] = 0;
    size_t a = 0, b = v->n;
    while (a < b) {
        size_t mid = (a + b) / 2;
        if (strcmp(v->files[mid].key, prefix) < 0) a = mid + 1;
        else b = mid;
    }
    *lo = a;
    while (a < v->n && !strncmp(v->files[a].key, prefix, n)) a++;
    *hi = a;
}

// The same in this run's map; under lock.
static void json_range(const char *key, size_t *lo, size_t *hi) {
    View v = live();
    json_range_in(&v, key, lo, hi);
}

static int is_json_of(const char *key, size_t prefix) {   // directly in the table's folder, a .json
    return !strchr(key + prefix, '/') && ends(key, ".json");
}

// Mod id's copy among an entry's copies, or NULL.
static const char *copy_of(const ModFile *f, const char *id) {
    char top[80];
    if (f->nalts < 2) {
        id_of(f->host, top, sizeof top);
        return strcmp(top, id) ? NULL : f->host;
    }
    for (int i = 0; i < f->nalts; i++)
        if (!strcmp(f->ids[i], id)) return f->alts[i];
    return NULL;
}

// English text standing in for a language's: the game reads one text file per run, its language's
// (bdat/<folder>/common_ms.bdat), so a mod's JSON tables under bdat/us/ alone would show nothing in another language.
// For a language file key (bdat/<folder>/<name>.bdat, folder one of the eight beside us), the same file under bdat/us/
// into us; 0 for any other key, us itself included.
static int lang_fallback_key(const char *key, char *us, size_t cap) {
    static const char folders[][3] = {"jp", "fr", "ge", "it", "sp", "kr", "cn", "tw"};
    if (strncmp(key, "bdat/", 5) || !ends(key, ".bdat") || key[7] != '/' || strchr(key + 8, '/')) return 0;
    for (size_t i = 0; i < sizeof folders / sizeof *folders; i++)
        if (!strncmp(key + 5, folders[i], 2)) return (size_t)snprintf(us, cap, "bdat/us/%s", key + 8) < cap;
    return 0;
}

// Whether mod id has its own copy of key's JSON table named name (bdat/<folder>/common_ms/<name>).
static int own_json(const View *v, const char *key, const char *name, const char *id) {
    char k[1100];
    size_t pre = json_prefix(key);
    if ((size_t)snprintf(k, sizeof k, "%.*s/%s", (int)(pre - 1), key, name) >= sizeof k) return 1;
    ModFile *f = find_in(v, k);
    return f && copy_of(f, id);
}

// Whether the English copy f (bdat/us/<name>/<table>.json, prefix the length of bdat/us/<name>/) stands in for mod
// id's table of language file key: the mod has the English table, no whole copy of key and no copy of that table of
// its own. Per table: a mod that translated some tables keeps English for the rest.
static int stands_in(const View *v, const char *key, const ModFile *f, size_t prefix, const char *id) {
    ModFile *whole = find_in(v, key);
    return is_json_of(f->key, prefix) && copy_of(f, id) && !(whole && copy_of(whole, id)) &&
           !own_json(v, key, f->key + prefix, id);
}

// How many English tables stand in for a language file key's, over every enabled mod; under lock.
static size_t fallbacks(const char *key) {
    char us[1100];
    if (!lang_fallback_key(key, us, sizeof us)) return 0;
    size_t lo = 0, hi = 0, pre = json_prefix(us), n = 0;
    json_range(us, &lo, &hi);
    View v = live();
    for (int m = 0; m < norder; m++)
        for (size_t i = lo; i < hi; i++) n += (size_t)stands_in(&v, key, &files[i], pre, order[m]);
    return n;
}

// A file's path, size and last-write time into h: an updated copy (same mod, same place) changes it. Less than the
// start-up check uses (bdat_merge_serve.c's quick key adds the change time and the file's identity, which takes a
// handle per file): a copy tool that keeps a file's size and dates gives no restart line here, and the next start still
// merges it again. One cheap stat per file is what the Mods tab can afford once a second.
static uint32_t stamp(uint32_t h, const char *path) {
    int64_t v[2] = {0, 0};
    plat_file_stat(path, &v[0], &v[1]);
    return fnv(fnv(h, path, strlen(path)), v, sizeof v);
}

static int gather(const char *key, BdatModFiles *in, int *ok, int *merge);
static int gather_in(const View *v, const char *key, BdatModFiles *in, int *ok, int *merge);
static void free_gathered(BdatModFiles *in, int nin);

// The mods of a table as gather gave them, each with a stamp of its files ("a#1f2e3d4c,b#...,") into sig. Reads only
// the copies of the paths, so it runs without the map's lock.
static void sig_of(const BdatModFiles *in, int nin, char *sig, size_t cap) {
    size_t n = 0;
    sig[0] = 0;
    for (int m = 0; m < nin; m++) {
        uint32_t h = 2166136261u;
        if (!in[m].id) continue;   // gather ran out of memory for it (its *ok 0): left out, so it reads as a change
        if (in[m].full) h = stamp(h, in[m].full);
        for (int x = 0; x < in[m].njson; x++)
            if (in[m].json[x]) h = stamp(h, in[m].json[x]);
        if (n + strlen(in[m].id) + 11 <= cap) n += (size_t)snprintf(sig + n, cap - n, "%s#%08x,", in[m].id, h);
    }
}

// The enabled mods that have a copy of data table key or JSON tables of it, highest priority first, each with a stamp
// of those files: what the table would be made from now. Under the map's lock (it looks at every file: boot, and the
// merge made ahead; the menu's checks go through refresh_sigs, which looks at them without the lock).
static void table_inputs(const char *key, char *sig, size_t cap) {
    BdatModFiles in[MOD_CAP];
    int ok = 1, merge = 0;
    int nin = gather(key, in, &ok, &merge);
    sig_of(in, nin, sig, cap);
    free_gathered(in, nin);
}

// What each data table the game read would be made from now, as last looked at: indexed as started[], NULL while
// nothing was looked at since start-up (then: as at start-up). Mod files are looked at only after the list changes
// (maybe_reload's rebuild), after an update (romfs_mods_reload, which rebuilds too) and when the Mods tab asks
// (romfs_mods_check_files), never on a timer: with the menu closed, nothing here touches a mod file.
static char *cur_sig[STARTED_CAP];
static uint64_t sig_at[STARTED_CAP];           // when that look began: an older one never replaces a newer one
static PlatMutex sig_lock = PLAT_MUTEX_INIT;   // guards cur_sig and sig_at

// Whether table i's signature as last looked at is sig; under the map's lock (for started[]).
static int sig_is(int i, const char *sig) {
    plat_mutex_lock(&sig_lock);
    int same = !strcmp(cur_sig[i] ? cur_sig[i] : started[i].path ? started[i].path : "", sig);
    plat_mutex_unlock(&sig_lock);
    return same;
}

// Sets table key's signature from a look that began at ns (plat_now_ns; a merge made ahead is one look too); 1 when it
// differs from before. A look that began before the stored one is dropped: the Mods tab's look and a merge made ahead
// can finish in either order. Under the map's lock.
static int set_sig(const char *key, const char *sig, uint64_t ns) {
    for (int i = 0; i < nstarted; i++)
        if (!strcmp(started[i].key, key)) {
            char *copy = strdup(sig);
            if (!copy) return 0;
            plat_mutex_lock(&sig_lock);
            int differs = 0;
            if (ns >= sig_at[i]) {
                const char *was = cur_sig[i] ? cur_sig[i] : started[i].path ? started[i].path : "";
                differs = strcmp(was, sig) != 0;
                free(cur_sig[i]);
                cur_sig[i] = copy;
                sig_at[i] = ns;
                copy = NULL;
            }
            plat_mutex_unlock(&sig_lock);
            free(copy);
            return differs;
        }
    return 0;
}

// Looks at every mod file of every data table the game read, once for all of them: the paths copied under the map's
// lock, the files looked at after it is released, so a slow disk never holds up the game's lookups. A change from
// what was seen last restarts romfs_mods_next's wait, so a file still being written isn't merged half done.
static void refresh_sigs(void) {
    plat_mutex_lock_shared(&lock);
    int n = nstarted;
    plat_mutex_unlock_shared(&lock);
    int changed = 0;
    char *sig = n ? malloc(SIG_CAP) : NULL;
    for (int i = 0; sig && i < n; i++) {
        BdatModFiles in[MOD_CAP];
        int ok = 1, merge = 0;
        uint64_t t = plat_now_ns();
        plat_mutex_lock_shared(&lock);
        const char *key = started[i].key;   // started[] entries stay for the run
        int nin = gather(key, in, &ok, &merge);
        plat_mutex_unlock_shared(&lock);
        sig_of(in, nin, sig, SIG_CAP);
        free_gathered(in, nin);
        plat_mutex_lock_shared(&lock);
        changed |= set_sig(key, sig, t);
        plat_mutex_unlock_shared(&lock);
    }
    free(sig);
    if (changed) __atomic_store_n(&changed_at, plat_now_ms(), __ATOMIC_RELAXED);
    looked_here = 1;
}

// A copy of path onto a JSON list (*json, *n of *cap); 0 when out of memory.
static int push_json(const char ***json, int *n, int *cap, const char *path) {
    if (*n == *cap) {
        const char **g = realloc(*json, (size_t)(*cap ? *cap * 2 : 16) * sizeof **json);
        if (!g) return 0;
        *json = g;
        *cap = *cap ? *cap * 2 : 16;
    }
    return ((*json)[(*n)++] = strdup(path)) != NULL;
}

// Per enabled mod with a copy of data table key or JSON tables of it, in priority order: those files as in[] (the
// count), with copies of the paths (in in[] itself: each mod's id, full copy and JSON list) for the caller to free with free_gathered; any number of JSON tables. *merge: 1
// when they are to be merged (JSON tables, or two or more full copies).
static int gather_in(const View *v, const char *key, BdatModFiles *in, int *ok, int *merge) {
    ModFile *f = find_in(v, key);
    size_t lo = 0, hi = 0, pre = json_prefix(key), ulo = 0, uhi = 0, upre = 0;
    int nin = 0, full = 0, json_any = 0;
    char us[1100];
    json_range_in(v, key, &lo, &hi);
    if (lang_fallback_key(key, us, sizeof us)) {   // a language's text file: the mods' English tables where they have none
        json_range_in(v, us, &ulo, &uhi);
        upre = json_prefix(us);
    }
    *ok = 1;
    for (int m = 0; m < v->norder; m++) {
        const char *copy_full = f ? copy_of(f, v->order[m]) : NULL;
        const char **json = NULL;
        int njson = 0, cap = 0;
        for (size_t i = lo; i < hi && *ok; i++) {
            const char *p = is_json_of(v->files[i].key, pre) ? copy_of(&v->files[i], v->order[m]) : NULL;
            if (p && !push_json(&json, &njson, &cap, p)) *ok = 0;
        }
        int own = njson;   // the English ones after the mod's own (BdatModFiles nfallback)
        for (size_t i = ulo; i < uhi && *ok; i++)
            if (stands_in(v, key, &v->files[i], upre, v->order[m]) && !push_json(&json, &njson, &cap, copy_of(&v->files[i], v->order[m])))
                *ok = 0;
        if (!copy_full && !njson) {
            free(json);
            continue;
        }
        char *id = strdup(v->order[m]), *copy = copy_full ? strdup(copy_full) : NULL;
        if (!id || (copy_full && !copy)) *ok = 0;
        in[nin++] = (BdatModFiles){id, copy, json, njson, njson - own};
        full += copy_full != NULL;
        json_any |= njson > 0;
    }
    *merge = json_any || full >= 2;
    return nin;
}

// The same of this run's map; under its lock.
static int gather(const char *key, BdatModFiles *in, int *ok, int *merge) {
    View v = live();
    return gather_in(&v, key, in, ok, merge);
}

static void free_gathered(BdatModFiles *in, int nin) {
    for (int i = 0; i < nin; i++) {
        for (int x = 0; x < in[i].njson; x++) free((void *)in[i].json[x]);
        free((void *)in[i].json);
        free((void *)in[i].id);
        free((void *)in[i].full);
    }
}

// A data table file the game reads (most at start-up, a scene's text with the scene), kept in started with the mods it would be made
// from now: none when the game reads its own copy from the archive, so a mod for it turned on later still reads as a
// change. mount: the RomFS mount, for merges made ahead. Without the lock.
static void note_table(const char *key, const char *mount) {
    plat_mutex_lock_shared(&lock);
    int known = 0;
    for (int i = 0; i < nstarted; i++) known |= !strcmp(started[i].key, key);
    int need = !known || (!start_mount[0] && mount && *mount);
    plat_mutex_unlock_shared(&lock);
    if (!need) return;
    plat_mutex_lock(&lock);
    if (!start_mount[0] && mount && strlen(mount) < sizeof start_mount) snprintf(start_mount, sizeof start_mount, "%s", mount);
    known = 0;
    for (int i = 0; i < nstarted; i++) known |= !strcmp(started[i].key, key);
    if (!start_list) start_list = strdup(cur_list);   // the list the game started with, for romfs_mods_restore_list
    if (!known && nstarted < STARTED_CAP && (started[nstarted].key = strdup(key))) {
        char *sig = malloc(SIG_CAP);
        if (sig) table_inputs(key, sig, SIG_CAP);
        started[nstarted].path = sig ? strdup(sig) : NULL;
        free(sig);
        nstarted++;
    } else if (!known && nstarted == STARTED_CAP) {
        rt_log("romfs mods: more than %d data table files read; %s isn't followed for the restart line", STARTED_CAP, key);
    }
    plat_mutex_unlock(&lock);
}

// A file merged from the enabled mods' files: a data table, or the raster.
static int is_table(const char *key) { return (!strncmp(key, "bdat/", 5) && ends(key, ".bdat")) || is_raster(key); }

// Where the mod of a host path stands in the priority list (0 = top); norder for none. Under lock.
static int rank_of(const char *host) {
    char id[80];
    id_of(host, id, sizeof id);
    for (int i = 0; i < norder; i++)
        if (!strcmp(order[i], id)) return i;
    return norder;
}

// Rows a mod.json names without an id wait for where their tables end (runtime/mod_ids.h, mod_ids_rows_waiting), and
// a table's cells may name rows of another file ("@row:" a place name's text): so before the first data table is
// merged, every file that holds a waiting table is looked at (bdat_merge_settle_rows), whichever file the game opens
// first. The files: those a mod's JSON tables of that table belong to (a row says "$name" only in a JSON table).
// Once per rebuild of the map; a table no such file holds keeps waiting (its rows get no number).
// The ends of a table are the largest over its files (each language's copy may hold rows an older mod added), told to
// the hand-out once. settle_lock: one look at a time; taken before the map's lock and the hand-out's. A premerge
// (below-normal priority) can hold it while the game thread waits in lookup_from, also for a scene's text while the game
// plays: an accepted inversion, as it takes a list changed since the last look, to mods with rows that wait for a number,
// and is held only to read the files that hold them, not for a merge.
static PlatMutex settle_lock = PLAT_MUTEX_INIT;
static uint64_t settled_gen = UINT64_MAX;          // the files_gen looked at (under settle_lock)

// 1 when the JSON file at host path p is one of table's (its name, or the 8 hex digits of its hash).
static int json_names_table(const char *p, uint32_t table) {
    const char *slash = strrchr(p, '/'), *back = strrchr(p, '\\');
    const char *f = slash && (!back || slash > back) ? slash + 1 : back ? back + 1 : p;
    size_t n = strlen(f) > 5 ? strlen(f) - 5 : 0;   // without ".json"
    uint32_t v = 0;
    size_t hex = 0;   // 8 hex digits and nothing else, as the merge reads a table's file name (bdat_merge.c, table_of)
    for (; n == 8 && hex < 8 && isxdigit((unsigned char)f[hex]); hex++) {
        int c = tolower((unsigned char)f[hex]);
        v = v << 4 | (uint32_t)(isdigit(c) ? c - '0' : c - 'a' + 10);
    }
    if (hex == 8 && v == table) return 1;
    return n && bdat_merge_name_hash(f, n) == table;
}

static void settle_rows(const char *mount) {
    uint32_t t[256];
    int nt = mod_ids_rows_waiting(NULL, t, 256);
    if (!nt) return;
    plat_mutex_lock(&settle_lock);
    static char keys[64][1100];
    int nk = 0;
    plat_mutex_lock_shared(&lock);
    uint64_t gen = files_gen;
    uint32_t mods_gen = __atomic_load_n(&generation, __ATOMIC_RELAXED);   // the mods the ends are found for (a rebuild
                                                                           // bumps it with files_gen, under the lock)
    for (size_t i = 0; gen != settled_gen && i < nfiles; i++) {
        const ModFile *f = &files[i];
        const char *slash = strrchr(f->key, '/');
        if (strncmp(f->key, "bdat/", 5) || !ends(f->key, ".json") || !slash || slash - f->key < 6) continue;
        int hit = 0;
        for (int x = 0; x < nt && !hit; x++)
            for (int a = 0; a < (f->nalts < 2 ? 1 : f->nalts) && !hit; a++)
                hit = json_names_table(f->nalts < 2 ? f->host : f->alts[a], t[x]);
        if (!hit) continue;
        char k[1100];   // bdat/common/<table>.json: bdat/common.bdat
        if (snprintf(k, sizeof k, "%.*s.bdat", (int)(slash - f->key), f->key) >= (int)sizeof k) continue;
        int have = 0;
        for (int x = 0; x < nk && !have; x++) have = !strcmp(keys[x], k);
        if (!have && nk == 64) rt_log("bdat merge: more than 64 data table files hold rows named without an id; %s is "
                                      "not looked at", k);
        if (!have && nk < 64) snprintf(keys[nk++], sizeof keys[0], "%s", k);
    }
    // the same file in another language folder (bdat/<lang>/<file>.bdat): a text table's JSON in one language stands in
    // for the others, and a mod's whole copy of another language's file may add rows there too
    for (size_t i = 0, k0 = (size_t)nk; gen != settled_gen && i < nfiles; i++) {
        const char *fk = files[i].key, *rest = strncmp(fk, "bdat/", 5) ? NULL : strchr(fk + 5, '/');
        if (!rest || !ends(fk, ".bdat") || strchr(rest + 1, '/')) continue;
        int same = 0, have = 0;
        for (size_t x = 0; x < k0 && !same; x++) {
            const char *r2 = strchr(keys[x] + 5, '/');
            same = r2 && !strcmp(r2, rest);
        }
        for (int x = 0; x < nk && !have; x++) have = !strcmp(keys[x], fk);
        if (same && !have && nk < 64) snprintf(keys[nk++], sizeof keys[0], "%s", fk);
    }
    plat_mutex_unlock_shared(&lock);
    uint32_t et[256], ee[256];
    int ne = 0;
    // a file that could not be read (a copy locked a moment by another program) is looked at once more, before any
    // table is merged, and only then do its tables count as not known
    for (int attempt = 0, failed = 1; attempt < 2 && failed; attempt++) {
        if (attempt) plat_sleep_ms(250);
        ne = failed = 0;
        for (int i = 0; i < nk; i++) {
            BdatModFiles in[MOD_CAP];
            int ok = 1, merge = 0, nin = 0;
            plat_mutex_lock_shared(&lock);
            if (files_gen == gen) nin = gather(keys[i], in, &ok, &merge);
            plat_mutex_unlock_shared(&lock);
            if (ok && nin && !bdat_merge_settle_rows(mount, keys[i], in, nin, et, ee, &ne, 256)) failed = 1;
            free_gathered(in, nin);
        }
    }
    // a waiting table no file said the end of: its rows get no number, which the hand-out says (MOD_IDS_END_UNKNOWN)
    for (int x = 0; x < nt && gen != settled_gen; x++) {
        int have = 0;
        for (int i = 0; i < ne && !have; i++) have = et[i] == t[x] && ee[i];
        if (!have && ne < 256) {
            int i = 0;
            while (i < ne && et[i] != t[x]) i++;
            et[i] = t[x];
            ee[i] = MOD_IDS_END_UNKNOWN;
            if (i == ne) ne++;
        }
    }
    if (ne) mod_ids_rows_end(et, ee, ne, mods_gen);
    settled_gen = gen;
    plat_mutex_unlock(&settle_lock);
}

// The host path of the mod file for key (lowercase, no leading '/'), copied to out; 0 when no enabled mod has it.
// mount (the RomFS mount name; NULL when only asking whether a mod has the file) lets a data table be merged.
// The kinds of handed-out numbers (runtime/mod_ids.h) whose moves make one mod's copy of key need rewriting: a data table
// holds any kind, the raster only region ids.
static uint32_t moved_kinds(const char *key) { return is_raster(key) ? 1u << BDAT_ID_REGION : MOD_IDS_ANY; }

// The map's key for a file of a named set (the top of this file) asked for by the set's number, into out; 0 when key is
// no such file. Asks the hand-out, so without the map's lock.
static int named_set_key(const char *key, char *out, size_t cap) {
    char mod[65], name[MOD_ID_NAME];
    const char *file;
    uint32_t set = mod_set_of_key(key, &file);
    return set && set <= MOD_SET_GIVEN_LAST && mod_ids_set_of(set, mod, sizeof mod, name, sizeof name) &&
           (size_t)snprintf(out, cap, "gimmick/@%s/%s%s", mod, name, file) < cap;
}

int romfs_mods_set_folders(uint32_t *out, int cap) {
    int n = 0;
    plat_mutex_lock_shared(&lock);
    for (size_t i = 0; i < nfiles; i++) {   // by key: a folder's files stand together
        const char *file;
        uint32_t set = mod_set_of_key(files[i].key, &file);
        if (!set || set > MOD_SET_GIVEN_LAST || (n && out[n - 1] == set)) continue;
        if (n == cap) {
            rt_log("romfs mods: more than %d region sets by number; the numbers of the rest may be given to others", cap);
            break;
        }
        out[n++] = set;
    }
    plat_mutex_unlock_shared(&lock);
    return n;
}

static int lookup_from(const char *key, char *out, size_t cap, const char *mount, int patches);
static int lookup_mods(const char *key, char *out, size_t cap, const char *mount) {
    return lookup_from(key, out, cap, mount, 1);
}

// lookup_mods; patches 0: not through a file patch of key (the raster's, when it couldn't be served)
static int lookup_from(const char *key, char *out, size_t cap, const char *mount, int patches) {
    if (mount && out && is_table(key)) {
        note_table(key, mount);   // the game reading a data table
        settle_rows(mount);       // rows named without an id: numbered before any table names them
        mod_ids_sets_start();     // the region sets this run uses: the numbers these tables hold
    }
    // a named set's file: at is its key in the map (key, the numbered one the game opens, stays the served file's)
    // (whose number it is doesn't change once the game has read a data table, so a rebuilt map needs no second look)
    char named[1100];
    const char *at = named_set_key(key, named, sizeof named) ? named : key;
    plat_mutex_lock_shared(&lock);
    ModFile *f = find(at);
    size_t lo = 0, hi = 0, nj = 0;
    int gimk = is_gimk(key), table = is_table(key) || gimk;
    if (table) {   // a data table's JSON tables, a placement file's records, the raster's paint files (<file>/<any>.json)
        json_range(at, &lo, &hi);
        for (size_t i = lo; i < hi; i++) nj += (size_t)is_json_of(files[i].key, json_prefix(at));
        nj += fallbacks(key);   // a language's text file: English tables of mods with none of their own (gather)
    }
    // a placement file is combined when a mod has records for it or two mods have it whole, and the raster is painted
    // only from paint files or two or more whole copies; otherwise either is a file like any other, which a file patch
    // can change
    int combine = gimk && (nj || (f && f->nalts >= 2)), painted = is_raster(key) && (nj || (f && f->nalts >= 2));
    if ((!table || (gimk && !combine) || (is_raster(key) && !painted)) && npatches && patches) {
        // A file patch (<key>.xpatch, docs/file-patches.md): the top mod's patch put on the game's own copy, unless a
        // higher mod has the whole file
        char pk[1100];
        ModFile *pf = (size_t)snprintf(pk, sizeof pk, "%s" FILE_PATCH_EXT, at) < sizeof pk ? find(pk) : NULL;
        if (pf && (!f || rank_of(pf->host) <= rank_of(f->host))) {
            // made here also when asked only whether a mod has the file (the archive's claim): a file claimed must
            // then open, and one that can't be patched is left to a lower mod's whole copy or the game's own
            char host[ROMFS_MOD_PATH_CAP], id[80], got[ROMFS_MOD_PATH_CAP] = "";
            int lower = pf->nalts > 1 ? pf->nalts - 1 : 0;
            snprintf(host, sizeof host, "%s", pf->host);
            id_of(pf->host, id, sizeof id);
            if (f) snprintf(got, sizeof got, "%s", f->host);
            plat_mutex_unlock_shared(&lock);
            char made[ROMFS_MOD_PATH_CAP];
            if (file_patch_serve(key, host, id, lower, made, sizeof made)) snprintf(got, sizeof got, "%s", made);
            // the raster's patch not served: its whole copy below goes the raster's own way (its moved region ids)
            else if (f && is_raster(key)) return lookup_from(key, out, cap, mount, 0);
            if (!got[0]) return 0;
            if (!out) return 1;
            if (strlen(got) >= cap) return 0;
            strcpy(out, got);
            return 1;
        }
    }
    if (!f && !nj) {
        plat_mutex_unlock_shared(&lock);
        return 0;
    }
    int merge = table && (nj || f->nalts >= 2);
    // one mod's copy of a data table goes to the merge too, which keeps what it lacks of the game's (docs/bdat-merge.md,
    // "What a whole table lacks") and gives back the mod's own file when that is nothing
    merge |= table && !gimk && !is_raster(key) && mount && out;
    if (table && !merge && mount && out && !gimk) {   // (no number is moved in a placement file)
        // one mod's raster: painted when one of its numbers moved (mod_ids_moved; runtime/mod_ids.c), asked outside the
        // map's lock (the hand-out reads the enabled mods' mod.json files)
        char one[80];
        id_of(f->host, one, sizeof one);
        uint64_t asked = files_gen;
        plat_mutex_unlock_shared(&lock);
        int moved = mod_ids_moved(one, moved_kinds(key));
        plat_mutex_lock_shared(&lock);
        if (files_gen != asked) {   // the map was rebuilt meanwhile: the answer may be another mod's; asked again
            plat_mutex_unlock_shared(&lock);
            return lookup_from(key, out, cap, mount, patches);
        }
        merge = moved;
    }
    if (!merge || !mount || !out) {
        // A table to merge, opened before the RomFS is mounted (no game copy to merge onto): the top mod's whole copy,
        // or the archive's when only JSON mods change it. Said once, since the merge waits for the mount.
        static int premount_logged;
        if (merge && out && !mount && !__atomic_exchange_n(&premount_logged, 1, __ATOMIC_RELAXED))
            rt_log("romfs mods: %s opened before the RomFS is mounted; %s", key,
                   f ? "the top mod's whole copy is used, unmerged" : "the game's own copy is used");
        // asked only whether a mod has the file: yes. Asked for its path: only when it fits, so a caller never opens a
        // buffer nothing was copied into
        int ok = !out || (f && strlen(f->host) < cap);
        if (out && ok) strcpy(out, f->host);
        plat_mutex_unlock_shared(&lock);
        return ok;
    }
    for (int i = 0; i < nmerged; i++)
        if (!strcmp(merged[i].key, key)) {
            int ok = merged[i].path && strlen(merged[i].path) < cap;
            if (ok) strcpy(out, merged[i].path);
            plat_mutex_unlock_shared(&lock);
            return ok;
        }
    // the first open since the rebuild: merged outside the map's lock, from copies of the paths, per mod in priority
    // order its full copy (if any) and its JSON tables
    uint64_t gen = files_gen;
    BdatModFiles in[MOD_CAP];
    int ok = 1, many = 0;
    int nin = gather(at, in, &ok, &many);
    (void)many;   // decided above, from the map as the game reads it
    ModFile *pf = painted && npatches ? find(BDAT_RASTER_KEY FILE_PATCH_EXT) : NULL;
    if (pf)   // painted cells are taken from whole copies and paint files, not from patches (docs/region-paint.md)
        rt_log("romfs mods: %s: its file patches (%d mod%s) are not used: the raster is painted from whole copies and "
               "paint files", key, pf->nalts > 1 ? pf->nalts : 1, pf->nalts > 1 ? "s" : "");
    plat_mutex_unlock_shared(&lock);
    // the merge gets the caller's room for the path: one that doesn't fit is "not merged (no room for the path)" in
    // serve, which then leaves the top mod's whole copy below, instead of a merge made and then not served
    char path[ROMFS_MOD_PATH_CAP];
    ok = ok && (gimk ? bdat_merge_serve_whole(mount, key, in, nin, path, cap < sizeof path ? cap : sizeof path)
                     : bdat_merge_serve(mount, key, in, nin, path, cap < sizeof path ? cap : sizeof path));
    const char *served = ok ? path : NULL;
    for (int i = 0; !served && i < nin; i++) served = in[i].full;   // not merged: the top mod's whole copy
    if (served && strlen(served) < cap) strcpy(out, served);
    else served = NULL;
    plat_mutex_lock(&lock);
    int known = 0;
    for (int i = 0; i < nmerged; i++) known |= !strcmp(merged[i].key, key);
    static int memo_full_logged;
    if (files_gen == gen && !known && nmerged == MERGED_CAP &&
        !__atomic_exchange_n(&memo_full_logged, 1, __ATOMIC_RELAXED))
        rt_log("romfs mods: more than %d merged files; %s is looked up in the merge cache at each open", MERGED_CAP,
               key);
    if (files_gen == gen && !known && nmerged < MERGED_CAP) {
        merged[nmerged].key = strdup(key);
        merged[nmerged].path = served ? strdup(served) : NULL;
        if (merged[nmerged].key) nmerged++;
    }
    plat_mutex_unlock(&lock);
    free_gathered(in, nin);
    return served != NULL;
}

// lookup_mods, except for the text files simulated online puts its own lines in (sim_text.c, one per game language):
// each made once per run from the copy the game would otherwise read (a mod's or the mods' merge, else the game's own)
// and served in its place.
static int lookup(const char *key, char *out, size_t cap, const char *mount) {
    int lang = sim_text_language(key);
    if (lang < 0) return lookup_mods(key, out, cap, mount);
    static PlatMutex sim_lock = PLAT_MUTEX_INIT;
    static char served[SIM_TEXT_LANGS][ROMFS_MOD_PATH_CAP];
    static int state[SIM_TEXT_LANGS];   // per language: 0 not made yet, 1 made, -1 failed (the usual copy is served)
    // Asked only whether a file stands in for the game's: ours does, unless making it failed.
    if (!mount || !out)
        return __atomic_load_n(&state[lang], __ATOMIC_RELAXED) >= 0 || lookup_mods(key, out, cap, mount);
    plat_mutex_lock(&sim_lock);
    if (!state[lang]) {
        char base[ROMFS_MOD_PATH_CAP];
        int has = lookup_mods(key, base, sizeof base, mount);
        __atomic_store_n(&state[lang],
                         sim_text_serve(key, mount, has ? base : NULL, served[lang], sizeof served[lang]) ? 1 : -1,
                         __ATOMIC_RELAXED);
    }
    size_t len = state[lang] > 0 ? strlen(served[lang]) : cap;
    int ok = len < cap;
    if (ok) memcpy(out, served[lang], len + 1);
    plat_mutex_unlock(&sim_lock);
    return ok ? 1 : lookup_mods(key, out, cap, mount);
}

// key from a game path: drops a "<mount>:" prefix and leading slashes, lowercases.
static int make_key(const char *path, char *key, size_t cap) {
    const char *colon = strchr(path, ':');
    if (colon) path = colon + 1;
    while (*path == '/' || *path == '\\') path++;
    size_t n = strlen(path);
    if (!n || n >= cap) return 0;
    for (size_t i = 0; i <= n; i++) key[i] = path[i] == '\\' ? '/' : (char)tolower((unsigned char)path[i]);
    return 1;
}

// A printable guest C string at p (at least 2 characters), copied to out; 0 when there is none.
static int guest_string(uint64_t p, char *out, size_t cap) {
    if (!p || !plat_mem_readable(p, 1)) return 0;
    size_t n = 0;
    for (; n < cap - 1; n++) {
        if (n && ((p + n) & 0xfff) == 0 && !plat_mem_readable(p + n, 1)) return 0;
        unsigned char ch = *(const unsigned char *)(uintptr_t)(p + n);
        if (!ch) break;
        if (ch < 32 || ch >= 127) return 0;
        out[n] = (char)ch;
    }
    out[n] = 0;
    return n >= 2 && n < cap - 1;
}

// The scene, from what the game loads: the title screen's scene (ev/title/) at boot and at each
// return to the title; the world's map information and collision once a save is loaded or a new game started.
// One word, so a reader never sees one half changed without the other: bit 0 is set while the last of those was a
// title file; the rest counts the world files loaded after a title file (one per load of the world), times two.
static uint32_t scene;
uint32_t romfs_mods_scene(void) { return __atomic_load_n(&scene, __ATOMIC_RELAXED); }
int romfs_mods_at_title(void) { return (int)(romfs_mods_scene() & 1); }
uint32_t romfs_mods_world_loads(void) { return romfs_mods_scene() >> 1; }
// The menu's Load runs fld_continue, which loads the world again: that ends the "at the title" this sets. A save in the
// area the game was in finds the map information and the collision still in memory, and only the map's own gimmick files
// are read again, so those count too until the load has ended.
static int menu_load;
void romfs_mods_load_started(void) {
    __atomic_or_fetch(&scene, 1, __ATOMIC_RELEASE);   // first: a file read in between must not use menu_load up
    __atomic_store_n(&menu_load, 1, __ATOMIC_RELEASE);
}
int romfs_mods_menu_loading(void) { return __atomic_load_n(&menu_load, __ATOMIC_ACQUIRE); }
// 1 once a save is loaded (or a new game started): the world's files were read after the title screen's. 0 at the
// title and before the game has read either (romfs_game_in_world counts that "not known yet" as in the world). One read
// of the scene word, so the count and the title bit are from the same moment.
int rt_world_loaded(void) {
    uint32_t s = romfs_mods_scene();
    return (s >> 1) && !(s & 1);
}

// The other parts' claims (romfs_mods_claim_also): a list that only grows, pushed at its head with a compare-and-swap.
// Parts add themselves at boot or when they first have something to serve while game threads may be walking the list
// in romfs_mod_declines, so a walker sees either the old head or a complete node. Nodes are never freed. There is no
// limit: a part past a fixed count would be left out, and every file it serves with it. The check for a part already
// added isn't atomic with the push: two threads adding the same part at once can add it twice, and its claim is then
// only asked twice.
typedef struct Claim {
    int (*claims)(const char *key);
    struct Claim *next;
} Claim;
static Claim *claims_head;
void romfs_mods_claim_also(int (*claims)(const char *key)) {
    if (!claims) return;
    for (Claim *c = __atomic_load_n(&claims_head, __ATOMIC_ACQUIRE); c; c = c->next)
        if (c->claims == claims) return;
    Claim *n = malloc(sizeof *n);
    if (!n) {
        rt_log("romfs mods: no memory for another part's claims on file lookups");
        return;
    }
    n->claims = claims;
    n->next = __atomic_load_n(&claims_head, __ATOMIC_ACQUIRE);
    while (!__atomic_compare_exchange_n(&claims_head, &n->next, n, 1, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {}
}
static int claimed_also(const char *key) {
    for (Claim *c = __atomic_load_n(&claims_head, __ATOMIC_ACQUIRE); c; c = c->next)
        if (c->claims(key)) return 1;
    return 0;
}

// A file no mod has that another part serves (claimed_also): one is ended as the archive's list (a second zero) and
// claimed. Claimed each time its panel, minimap or list loads: logged a few times on a count of its own, so a long
// session keeps the mods' own claim lines.
static int claimed_by_part(char *one) {
    if (!claimed_also(one)) return 0;
    static uint32_t also_logs;
    if (__atomic_fetch_add(&also_logs, 1, __ATOMIC_RELAXED) < 6) rt_log("romfs mods: %s served by the runtime for mods", one);
    one[strlen(one) + 1] = 0;
    return 1;
}

static uint64_t declines_key(char *one, uint64_t list);

uint64_t romfs_mod_declines(uint64_t list, uint64_t path) {
    maybe_reload();
    // One entry, then the empty string that ends the list. Thread-local: the archive walks it right away on this thread.
    static __thread char one[1026];
    char raw[1024];
    if (!guest_string(path, raw, sizeof raw) || !make_key(raw, one, sizeof one - 1)) return list;
    if (TEST_HOOKS_ON()) test_romfs_trace(one);   // XCX_ROMFS_TRACE (test_traces.c)
    // A data table is noted even when the game reads its own copy (no mod has it, or no mod is on): the restart line
    // and a merge made ahead then know the game read it.
    if (is_table(one)) note_table(one, romfs_mount_name());
    // In the world or at the title screen, from what the game loads (a file trace of boot, a save loaded, Return to
    // Title): the world's map information and collision come only once a save is loaded or a new game started, and
    // the title's scene (ev/title/) at boot and at each return to the title.
    if (!strncmp(one, "ev/title/", 9)) {
        __atomic_store_n(&in_world, 0, __ATOMIC_RELAXED);
        __atomic_or_fetch(&scene, 1, __ATOMIC_RELAXED);
        __atomic_store_n(&menu_load, 0, __ATOMIC_RELAXED);
    } else if (!strcmp(one, "gimmick/world_info.bin") || !strncmp(one, "map/mapcoli/", 12) ||
               (__atomic_load_n(&menu_load, __ATOMIC_ACQUIRE) && !strncmp(one, "gimmick/", 8) && strstr(one, "/arrangement_"))) {
        __atomic_store_n(&in_world, 1, __ATOMIC_RELAXED);
        __atomic_store_n(&menu_load, 0, __ATOMIC_RELAXED);
        uint32_t s = __atomic_load_n(&scene, __ATOMIC_RELAXED);   // at the title: off it, one world load more
        while ((s & 1) && !__atomic_compare_exchange_n(&scene, &s, s + 1, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
    }
    // The world map's files, when an enabled mod has map pieces: served by runtime/map_overlay.c (map_overlay_claims),
    // ahead of any mod's whole copy, a higher mod's too: a whole header can't be combined with pieces, and the pieces of
    // every enabled mod (that one's included) are what the served file is built from
    if (map_overlay_claims(one)) {
        one[strlen(one) + 1] = 0;
        return (uint64_t)(uintptr_t)one;
    }
    return declines_key(one, list);
}

// romfs_mod_declines past the map pieces, on the key one: a mod's file, or another part's claim, or list (the game's).
static uint64_t declines_key(char *one, uint64_t list) {
    // with no mod file at all, only the other parts' claims and our own text can take it (a mod of minimap tiles alone
    // has no RomFS file)
    if (!__atomic_load_n(&nfiles, __ATOMIC_RELAXED) && !sim_text_wanted(one))
        return claimed_by_part(one) ? (uint64_t)(uintptr_t)one : list;
    if (is_table(one) || is_gimk(one)) {
        // A data table or placement file is claimed only once there is a file to serve for it: the merge (or the
        // reuse of one made before) runs here, before the game is told to open its rom:/ path. When nothing can be
        // served (the profile can't be written, a path too long, out of memory, JSON before the RomFS is mounted), the
        // game reads its own copy from the archive instead of finding no file at all.
        // the same room the open takes the path in (fs_host.c's open_file, PATH_CAP): a path that fits here but not
        // there would be claimed and then not opened
        char host[ROMFS_MOD_PATH_CAP];
        const char *mount = romfs_mount_name();
        if (!lookup(one, host, sizeof host, mount && *mount ? mount : NULL)) return list;
    } else if (!lookup(one, NULL, 0, NULL)) {
        return claimed_by_part(one) ? (uint64_t)(uintptr_t)one : list;
    }
    one[strlen(one) + 1] = 0;
    if (__atomic_fetch_add(&claim_logs, 1, __ATOMIC_RELAXED) < 64) rt_log("romfs mods: %s from %s", one, sim_text_wanted(one) ? "simulated online" : "a mod");
    return (uint64_t)(uintptr_t)one;
}

int romfs_mod_file(const char *path, char *out, size_t cap) {
    maybe_reload();
    if (!path || (!__atomic_load_n(&nfiles, __ATOMIC_RELAXED) && !sim_text_wanted(NULL))) return 0;
    char key[1024], mount[64] = "";
    const char *colon = strchr(path, ':');
    if (colon && (size_t)(colon - path) < sizeof mount) {
        memcpy(mount, path, (size_t)(colon - path));
        mount[colon - path] = 0;
    }
    if (!make_key(path, key, sizeof key)) return 0;
    if (!__atomic_load_n(&nfiles, __ATOMIC_RELAXED) && !sim_text_wanted(key)) return 0;   // no mods: only our text
    return lookup(key, out, cap, *mount ? mount : NULL);
}

// ---- switching, for the F1 menu (runtime/mod_library.c) ------------------------------------------------------------------------------------------

int romfs_mods_unmet(const char *id, char *why, size_t cap) {
    if (why && cap) why[0] = 0;
    if (!id) return 0;
    int unmet = -1;
    plat_mutex_lock_shared(&lock);
    for (int i = 0; i < njudged && unmet < 0; i++)
        if (!strcmp(judged[i].id, id)) {
            unmet = judged[i].unmet;
            if (why && cap) snprintf(why, cap, "%s", judged[i].why);
        }
    if (unmet < 0 && njudged == MOD_CAP) {   // a full list: a mod on it that was not judged is past the most at once
        size_t il = strlen(id);
        for (const char *p = cur_list; *p && unmet < 0;) {
            size_t len = strcspn(p, "\n"), end = len;
            while (end && (p[end - 1] == '\r' || p[end - 1] == ' ')) end--;
            if (end == il && !memcmp(p, id, il)) unmet = ROMFS_MOD_OVER;
            p += len + (p[len] == '\n');
        }
        if (unmet == ROMFS_MOD_OVER && why && cap) snprintf(why, cap, OVER_WHY, MOD_CAP);
    }
    plat_mutex_unlock_shared(&lock);
    // a mod the last rebuild did not look at (the list changed since, or before the first look): its mod.json now
    return unmet >= 0 ? unmet : judge_now(id, why, cap, NULL, 0);
}

// The ids romfs-enabled.txt lists, in its order, each once; with loaded, the first MOD_CAP of them without those left out
// (romfs_mods_unmet); with loaded 2, those left out whole (all or nothing, or without the library of their .wasm) stay in.
static int read_enabled(char (*ids)[65], int cap, int loaded) {
    char path[4200];
    snprintf(path, sizeof path, "%s/romfs-enabled.txt", root);
    uint64_t size = 0;
    char *text = (char *)plat_file_read(path, &size);
    if (text) list_whole_lines(text, (size_t)size);
    int n = 0, nseen = 0;
    const char *seen[MOD_CAP];   // the first ids listed, those left out too, as rebuild counts them
    size_t seen_len[MOD_CAP];
    for (char *p = text; p && *p && n < cap && (!loaded || nseen < MOD_CAP);) {
        char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        while (len && (p[len - 1] == '\r' || p[len - 1] == ' ')) len--;
        if (p[0] != '#' && valid_id(p, len)) {
            int dup = 0;
            for (int i = 0; i < nseen && !dup; i++) dup = seen_len[i] == len && !memcmp(seen[i], p, len);
            for (int i = MOD_CAP; i < n && !dup; i++) dup = strlen(ids[i]) == len && !memcmp(ids[i], p, len);
            if (!dup) {
                if (nseen < MOD_CAP) {
                    seen[nseen] = p;
                    seen_len[nseen++] = len;
                }
                memcpy(ids[n], p, len);
                ids[n][len] = 0;
                int unmet = loaded ? romfs_mods_unmet(ids[n], NULL, 0) : 0;
                if (!unmet || (loaded == 2 && (unmet == ROMFS_MOD_UNFIT || unmet == ROMFS_MOD_VARIANTS || unmet == ROMFS_MOD_BUILDING || unmet == ROMFS_MOD_UNBUILT || unmet == ROMFS_MOD_READY || unmet == ROMFS_MOD_ROOM))) n++;
            }
        }
        if (!e) break;
        p = e + 1;
    }
    free(text);
    return n;
}

const char *romfs_mods_dir(void) { return mods_root() ? root : NULL; }

// Which mods run: none in a start without mods (mod_boot.h). romfs_mods_priority and the switches below are the player's
// own list, which stays as it is.
int romfs_mods_enabled(char (*ids)[65], int cap) {
    return mods_root() && !mod_boot_without_mods() ? read_enabled(ids, cap, 1) : 0;
}
int romfs_mods_numbered(char (*ids)[65], int cap) {
    return mods_root() && !mod_boot_without_mods() ? read_enabled(ids, cap, 2) : 0;
}
uint32_t romfs_mods_generation(void) { return __atomic_load_n(&generation, __ATOMIC_RELAXED); }

void romfs_mods_reload(void) {
    __atomic_add_fetch(&generation, 1, __ATOMIC_RELAXED);
    ask_rebuild();
}

int romfs_mods_settled(void) {
    room_over();
    if (__atomic_load_n(&asked, __ATOMIC_ACQUIRE) != __atomic_load_n(&answered, __ATOMIC_ACQUIRE)) romfs_mods_check_files();
    return __atomic_load_n(&asked, __ATOMIC_ACQUIRE) == __atomic_load_n(&answered, __ATOMIC_ACQUIRE);
}

// ---- the list file as lines, for the menu's switches
//
// A mod turned off from the menu while the game runs is remembered with the mods that were on above it, so turning it
// on again in the same run puts it back where it was. Any other mod turned on (new, on before a restart, or never on)
// goes last, at the lowest priority: it shouldn't win over everything at once, and the player moves it up if it
// should. Comment lines stay as they are.

char *romfs_mods_list_text(const char *path, uint64_t *size, int *bad) {
    char *text = (char *)plat_file_read(path, size), one;
    *bad = 0;
    if (text || plat_fs_kind(path) == PLAT_FS_MISSING) return text;
    PlatFile *f = plat_file_open(path);   // plat_file_read gives nothing for an empty file too
    *bad = !f || plat_file_pread(f, &one, 1, 0) != 0;
    if (f) plat_file_close(f);
    return NULL;
}

static int read_lines(char (*lines)[LINE_LEN], int cap) {
    char path[4200];
    snprintf(path, sizeof path, "%s/romfs-enabled.txt", root);
    uint64_t size = 0;
    int bad;
    char *text = romfs_mods_list_text(path, &size, &bad);
    if (bad) {   // not an empty list: written anew it would turn everything else off
        rt_log("romfs mods: romfs-enabled.txt can't be read; the menu leaves it as it is");
        return -1;
    }
    int n = 0;
    for (char *p = text; p && *p;) {
        char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        while (len && (p[len - 1] == '\r' || p[len - 1] == ' ')) len--;
        if (len >= LINE_LEN || (len && n == cap)) {   // a line or a list it can't keep whole: not rewritten at all
            rt_log("romfs mods: romfs-enabled.txt has %s; the menu leaves it as it is",
                   len >= LINE_LEN ? "a line too long to keep" : "more lines than it keeps");
            free(text);
            return -1;
        }
        if (len) {
            memcpy(lines[n], p, len);
            lines[n++][len] = 0;
        }
        if (!e) break;
        p = e + 1;
    }
    free(text);
    return n;
}

static int write_lines(char (*lines)[LINE_LEN], int n) {
    char *text = malloc(LIST_CAP), path[4200];
    size_t len = 0;
    if (!text) return 0;
    // the whole list or nothing: a list that doesn't fit is left as it is, as read_lines does
    for (int i = 0; i < n; i++) {
        size_t l = strlen(lines[i]);
        if (len + l + 1 > LIST_CAP) {
            rt_log("romfs mods: romfs-enabled.txt would be longer than %d bytes; the menu leaves it as it is",
                   LIST_CAP);
            free(text);
            return 0;
        }
        memcpy(text + len, lines[i], l);
        text[len + l] = '\n';
        len += l + 1;
    }
    plat_file_mkdir_p(root);
    snprintf(path, sizeof path, "%s/romfs-enabled.txt", root);
    int ok = plat_file_write_atomic(path, text, len);
    for (int i = 0; i < 20 && !ok; i++) plat_sleep_ms(5), ok = plat_file_write_atomic(path, text, len);   // a thread may be reading it, as in mod_library.c
    free(text);
    __atomic_store_n(&next_check_ms, 0, __ATOMIC_RELAXED);   // the next file lookup reads the new list
    return ok;
}

// Mods turned off from the menu this run: each with the mods that were on above it then, nearest first.
typedef struct { char id[65]; char (*above)[65]; int nabove; } OffPlace;   // above: on the heap
static OffPlace places[MOD_CAP];
static int nplaces;
static PlatMutex place_lock = PLAT_MUTEX_INIT;

static int is_mod_line(const char *line) { return line[0] != '#' && valid_id(line, strlen(line)); }

int romfs_mods_set(const char *id, int on) {
    if (!mods_root() || !id || !valid_id(id, strlen(id))) return 0;
    char dir[4200];
    const RomfsModsBuilder *b = builder_of(id, dir);
    if (b && on) b->again(dir);
    char (*lines)[LINE_LEN] = malloc((LINE_CAP + 1) * sizeof *lines);
    int n = lines ? read_lines(lines, LINE_CAP) : -1, at = -1, k = 0;
    if (n < 0) {
        free(lines);
        return 0;
    }
    for (int i = 0; i < n; i++) {   // its own line out (where it was kept in at)
        if (!strcmp(lines[i], id)) {
            if (at < 0) at = k;
        } else {
            if (k != i) memcpy(lines[k], lines[i], sizeof lines[k]);
            k++;
        }
    }
    n = k;
    plat_mutex_lock(&place_lock);
    int p = 0;
    while (p < nplaces && strcmp(places[p].id, id)) p++;
    if (!on && at >= 0) {   // remember the mods on above it, for turning it on again this run
        if (p == nplaces && nplaces < MOD_CAP) places[nplaces++] = (OffPlace){0};
        char (*above)[65] = p < nplaces && at ? malloc((size_t)at * sizeof *above) : NULL;
        if (p < nplaces) {
            OffPlace *o = &places[p];
            snprintf(o->id, sizeof o->id, "%s", id);
            free(o->above);
            o->above = above;
            o->nabove = 0;
            for (int i = at - 1; i >= 0 && above; i--)
                if (is_mod_line(lines[i])) snprintf(o->above[o->nabove++], 65, "%s", lines[i]);
        }
    } else if (on && at < 0) {
        at = n;   // not remembered: last, the lowest priority
        if (p < nplaces) {   // remembered: right below the nearest mod that was above it and is still on, else first
            at = 0;
            while (at < n && !is_mod_line(lines[at])) at++;   // first: above the first mod, below leading comments
            int found = 0;
            for (int a = 0; a < places[p].nabove && !found; a++)
                for (int i = 0; i < n; i++)
                    if (!strcmp(lines[i], places[p].above[a])) {
                        at = i + 1;
                        found = 1;
                        break;
                    }
            free(places[p].above);
            places[p] = places[--nplaces];
        }
    }
    plat_mutex_unlock(&place_lock);
    if (on) {   // back in (at its old line when it was on already)
        memmove(lines[at + 1], lines[at], sizeof lines[0] * (size_t)(n - at));
        snprintf(lines[at], sizeof lines[at], "%s", id);
        n++;
    }
    int ok = write_lines(lines, n);
    free(lines);
    if (ok && !on && b && b->off) b->off(dir);
    if (ok) {   // read it now: a feature that follows its mod live must not wait until the game opens a file
        ask_rebuild();   // also for a list that is as it was at the last look: a mod turned off and on at once is judged again
        plat_mutex_lock(&check_lock);   // another thread's look, which may have read the list before: over first
        plat_mutex_unlock(&check_lock);
        // Another thread may get in between: its look is over too when this returns. It reads the new list, unless it had
        // found before the change that none was due: then once more. A few times at most: others may go on asking.
        for (int i = 0; i < 4 && (!i || __atomic_load_n(&asked, __ATOMIC_ACQUIRE) != __atomic_load_n(&answered, __ATOMIC_ACQUIRE)); i++) {
            maybe_reload();
            plat_mutex_lock(&check_lock);
            plat_mutex_unlock(&check_lock);
        }
    }
    rt_log("romfs mods: %s turned %s from the menu%s", id, on ? "on" : "off", ok ? "" : " (the list could not be written)");
    return ok;
}

// The "<id>#<stamp>," entry of id in a table_inputs signature into out ("" when id isn't in it).
static void sig_entry(const char *sig, const char *id, char *out, size_t cap) {
    size_t il = strlen(id);
    out[0] = 0;
    for (const char *p = sig; p && *p;) {
        const char *e = strchr(p, ',');
        if (!strncmp(p, id, il) && p[il] == '#') {
            snprintf(out, cap, "%.*s", (int)(e ? e - p : (long)strlen(p)), p);
            return;
        }
        p = e ? e + 1 : NULL;
    }
}

int romfs_mod_changed(const char *id) {
    maybe_reload();
    int how = 0;
    plat_mutex_lock_shared(&lock);
    for (int i = 0; i < nstarted && how != 1; i++) {
        char a[96] = "", b[96] = "";
        const char *then = started[i].path ? started[i].path : "";
        plat_mutex_lock(&sig_lock);   // read in place: the Mods tab asks this for every mod at each refresh
        if (cur_sig[i] && strcmp(cur_sig[i], then)) {
            sig_entry(then, id, a, sizeof a);
            sig_entry(cur_sig[i], id, b, sizeof b);
        }
        plat_mutex_unlock(&sig_lock);
        if (b[0] && !a[0]) how = 2;
        else if (a[0] && b[0] && strcmp(a, b)) how = 1;
    }
    plat_mutex_unlock_shared(&lock);
    return how;
}

int romfs_game_in_world(void) { return __atomic_load_n(&in_world, __ATOMIC_RELAXED) != 0; }   // unknown counts as in

int romfs_mods_start_rank(const char *id) {
    int at = -1, n = 0;
    const size_t len = strlen(id);
    plat_mutex_lock_shared(&lock);
    for (const char *p = start_list; p && *p && at < 0;) {
        const size_t line = strcspn(p, "\r\n");
        size_t w = line;   // as read_enabled takes a line
        while (w && p[w - 1] == ' ') w--;
        if (w == len && !strncmp(p, id, len)) at = n;
        n += *p != '#' && valid_id(p, w);
        p += line;
        p += strspn(p, "\r\n");
    }
    plat_mutex_unlock_shared(&lock);
    return at;
}

int romfs_mods_list_changed(void) {
    maybe_reload();
    plat_mutex_lock_shared(&lock);
    int changed = start_list && strcmp(start_list, cur_list) != 0;
    plat_mutex_unlock_shared(&lock);
    return changed;
}

_Static_assert(MOD_CAP <= ROMFS_MODS_MAX, "romfs_mods_chart gives every loaded mod");
int romfs_mods_chart(RomfsChartMod *out, int cap) {
    if (!mods_root()) return 0;
    maybe_reload();
    plat_mutex_lock_shared(&lock);
    if (start_list && strcmp(start_list, cur_list)) {
        plat_mutex_unlock_shared(&lock);
        return -2;
    }
    BdatModFiles in[MOD_CAP];
    int ok = 1, merge = 0, nin = gather(CHART_KEY, in, &ok, &merge), n = 0;
    plat_mutex_unlock_shared(&lock);
    for (int i = 0; i < nin && ok; i++) {
        if (n == cap) break;
        RomfsChartMod *m = &out[n++];
        memset(m, 0, sizeof *m);
        snprintf(m->id, sizeof m->id, "%s", in[i].id);
        m->manifest = in[i].full ? strdup(in[i].full) : NULL;
        m->paint = in[i].njson ? calloc((size_t)in[i].njson, sizeof *m->paint) : NULL;
        if ((in[i].full && !m->manifest) || (in[i].njson && !m->paint)) ok = 0;
        for (int k = 0; ok && k < in[i].njson; k++)
            if ((m->paint[m->npaint++] = strdup(in[i].json[k])) == NULL) ok = 0;
    }
    free_gathered(in, nin);
    if (!ok) {
        romfs_mods_chart_free(out, n);
        return -1;
    }
    return n;
}

void romfs_mods_chart_free(RomfsChartMod *m, int n) {
    for (int i = 0; i < n; i++) {
        for (int k = 0; k < m[i].npaint; k++) free(m[i].paint[k]);
        free(m[i].paint);
        free(m[i].manifest);
        memset(&m[i], 0, sizeof m[i]);
    }
}

int romfs_mods_restore_list(void) {
    if (!mods_root()) return 0;
    plat_mutex_lock_shared(&lock);
    char *text = start_list ? strdup(start_list) : NULL;
    plat_mutex_unlock_shared(&lock);
    if (!text) return 0;
    char path[4200];
    snprintf(path, sizeof path, "%s/romfs-enabled.txt", root);
    int ok = plat_file_write_atomic(path, text, strlen(text));
    free(text);
    rt_log("romfs mods: the list put back as the game started with it from the menu%s",
           ok ? "" : " (the list could not be written)");
    __atomic_store_n(&next_check_ms, 0, __ATOMIC_RELAXED);
    return ok;
}

int romfs_mods_tables_changed(void) {
    maybe_reload();
    return stale_now();
}

void romfs_mods_check_files(void) {
    if (!mods_root()) return;
    // one look at a time, and not inside a rebuild: a game thread holding check_lock is rebuilding or looking right
    // now, so the menu keeps what it has rather than wait for it (the next refresh looks)
    check(1);
}

static int stale_now(void) {
    plat_mutex_lock_shared(&lock);
    int changed = 0;
    for (int i = 0; !changed && i < nstarted; i++) changed = !started[i].path || !sig_is(i, started[i].path);
    plat_mutex_unlock_shared(&lock);
    return changed;
}

// ---- merging ahead for the next start
//
// The next start's data tables can differ from this run's for three reasons: the list or a mod's files changed (the
// signatures above: stale_now), another version of a mod waits to change places with the one that runs (mod_journal.h),
// or a setting read at the start has another value. The last two are in next_other: 0 when neither is so, else a number
// that is another one for other versions or values. Looked at by romfs_mods_next alone, and only when the list, a
// settings page or the journal changed since.

static RomfsModsWaits waits_fn;
void romfs_mods_next_waits(RomfsModsWaits fn) { waits_fn = fn; }

static PlatMutex next_lock = PLAT_MUTEX_INIT;   // guards what next_look keeps
static uint64_t next_seen[3];
static int next_looked;
static uint32_t next_other;                     // atomic
static uint32_t ahead_other;                    // next_other as the merge made ahead was made for; under lock
static char next_unknown[64][65];               // the mods that merge says nothing of; under lock
static int nnext_unknown;

// The values of mod id's next-start settings, as this run has them or as the next one will.
static uint32_t settings_sig(const char *id, int next) {
    int n = 0;
    mod_state_ask_next(next);
    BdatSetting *v = mod_state_setting_values(id, &n);
    mod_state_ask_next(0);
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++) h = fnv(fnv(h, v[i].name, strlen(v[i].name) + 1), &v[i].value, sizeof v[i].value);
    free(v);
    return h;
}

static void next_look(void) {
    uint64_t now[3] = {romfs_mods_generation(), mod_data_pages_version(), 0};
    if (waits_fn) waits_fn(NULL, 0, &now[2]);
    plat_mutex_lock(&next_lock);
    if (!next_looked || memcmp(now, next_seen, sizeof now)) {
        next_looked = 1;
        memcpy(next_seen, now, sizeof now);
        static char ids[MOD_CAP][65];                 // under next_lock, both
        static RomfsModsWait w[ROMFS_MODS_WAITS];
        plat_mutex_lock_shared(&lock);
        int n = njudged;
        for (int i = 0; i < n; i++) memcpy(ids[i], judged[i].id, sizeof ids[i]);
        plat_mutex_unlock_shared(&lock);
        int nw = waits_fn ? waits_fn(w, ROMFS_MODS_WAITS, NULL) : 0, any = 0;
        uint32_t h = 2166136261u;
        for (int i = 0; i < n; i++) {
            for (int k = 0; k < nw; k++)
                if (!strcmp(w[k].id, ids[i])) {
                    h = fnv(fnv(fnv(h, w[k].id, strlen(w[k].id) + 1), w[k].folder, strlen(w[k].folder) + 1), &w[k].mark,
                            sizeof w[k].mark);
                    any = 1;
                }
            uint32_t then = settings_sig(ids[i], 1);
            if (then != settings_sig(ids[i], 0)) h = fnv(fnv(h, ids[i], strlen(ids[i]) + 1), &then, sizeof then), any = 1;
        }
        uint32_t is = any ? h | 1u : 0;
        if (__atomic_exchange_n(&next_other, is, __ATOMIC_ACQ_REL) != is)
            __atomic_store_n(&changed_at, plat_now_ms(), __ATOMIC_RELAXED);
    }
    plat_mutex_unlock(&next_lock);
}

// The data tables' files as the next start will find them, from the list as it was last read: a mod with a version that
// waits by that version's folder, variants by the values its settings have now. w is the walk to free (free_walk). A mod
// whose next version can't be told (it would be left out, or its variants can't be looked at while it isn't in its place)
// is in neither, but among unknown.
static View next_view(Walk *w, char (*unknown)[65], int *nunknown, int cap) {
    static RomfsModsWait waits[ROMFS_MODS_WAITS];   // one merge ahead at a time, these three
    static char ids[MOD_CAP][65];
    static uint8_t left[MOD_CAP];
    int nw = waits_fn ? waits_fn(waits, ROMFS_MODS_WAITS, NULL) : 0, n = 0;
    memset(w, 0, sizeof *w);
    w->tables = 1;
    plat_mutex_lock_shared(&lock);
    int nj = njudged;
    for (int i = 0; i < nj; i++) memcpy(ids[i], judged[i].id, sizeof ids[i]), left[i] = judged[i].unmet != 0;
    plat_mutex_unlock_shared(&lock);
    for (int i = 0; i < nj; i++) {
        char id[65], why[ROMFS_MOD_WHY], vars[MOD_MANIFEST_VARIANTS + 1][MOD_VARIANT_PATH];
        const char *folder = NULL;
        memcpy(id, ids[i], sizeof id);
        for (int k = 0; k < nw; k++)
            if (!strcmp(waits[k].id, id)) folder = waits[k].folder;
        if (!folder && left[i]) continue;
        int nv = folder && judge(folder, why, sizeof why, NULL, 0) ? -1
               : mod_state_variants(folder ? folder : id, vars, MOD_MANIFEST_VARIANTS, why, sizeof why);
        if (nv < 0) {
            if (*nunknown < cap) memcpy(unknown[(*nunknown)++], id, sizeof id);
            continue;
        }
        if (!folder) folder = id;
        snprintf(vars[nv], sizeof vars[nv], "romfs");
        w->id = id;
        for (int v = 0; v <= nv; v++) {
            int len = snprintf(w->host, sizeof w->host, "%s/%s/%s", root, folder, vars[v]);
            if (len <= 0 || (size_t)len >= sizeof w->host) continue;
            if (v < nv ? !mod_state_variant_dir(root, folder, vars[v]) : plat_fs_kind(w->host) != PLAT_FS_DIR) continue;
            w->hlen = (size_t)len;
            w->klen = 0;
            w->key[0] = 0;
            plat_fs_list(w->host, walk_entry, w);
        }
        memmove(ids[n++], id, sizeof id);
    }
    if (w->n) qsort(w->v, w->n, sizeof *w->v, by_key);
    return (View){w->v, w->n, ids, n};
}

static void free_walk(Walk *w) {
    for (size_t i = 0; i < w->n; i++) free_file(&w->v[i]);
    free(w->v);
    free(w->slots);
}

static void premerge_run(void *arg) {
    (void)arg;
    plat_thread_priority(PLAT_PRIO_BELOW_NORMAL);   // the game plays meanwhile; bdat_merge_serve's helpers match it
    maybe_reload();
    char keys[STARTED_CAP][1024], mount[64];
    plat_mutex_lock_shared(&lock);
    int nk = 0;
    for (int i = 0; i < nstarted; i++)
        if (strlen(started[i].key) < sizeof keys[0]) snprintf(keys[nk++], sizeof keys[0], "%s", started[i].key);
    snprintf(mount, sizeof mount, "%s", start_mount);
    plat_mutex_unlock_shared(&lock);
    bdat_merge_next_clear();
    // what this merge is made for, read before its files are: a change meanwhile is another number (ahead_state)
    uint32_t other = __atomic_load_n(&next_other, __ATOMIC_ACQUIRE);
    Walk *walk = other ? malloc(sizeof *walk) : NULL;
    char unknown[64][65];
    int nunknown = 0;
    View next = {0};
    mod_state_ask_next(1);   // on this thread: the merge takes the values the next start will
    if (walk) next = next_view(walk, unknown, &nunknown, 64);
    if (mount[0]) settle_rows(mount);   // the rows of the next start's mods named without an id (lookup_from)
    Merged done[STARTED_CAP];
    int nd = 0;
    uint64_t t0 = plat_now_ms();
    char *sig = malloc(SIG_CAP);
    for (int k = 0; sig && k < nk; k++) {
        BdatModFiles in[MOD_CAP];
        int ok = 1, merge = 0;
        uint64_t t = plat_now_ns();
        plat_mutex_lock_shared(&lock);
        int nin = gather(keys[k], in, &ok, &merge);
        plat_mutex_unlock_shared(&lock);
        // what this merge is made from is a look at the files too, taken from the copies of the paths without the
        // map's lock (this thread runs below normal priority); ahead_state compares it with the newest look, and a
        // look that began earlier doesn't replace it (set_sig), so the merge can't seem out of date and be made
        // again and again
        sig_of(in, nin, sig, SIG_CAP);
        plat_mutex_lock_shared(&lock);
        set_sig(keys[k], sig, t);
        plat_mutex_unlock_shared(&lock);
        if (walk) {
            free_gathered(in, nin);
            nin = gather_in(&next, keys[k], in, &ok, &merge);
        }
        // as the next start would: merged where a mod has something to merge, one mod's copy too (what it lacks of the
        // game's is kept; its raster only when a number moved); else the game's own
        if (ok && (merge || (nin == 1 && (!is_raster(keys[k]) || mod_ids_moved(in[0].id, moved_kinds(keys[k]))))) &&
            mount[0])
            bdat_merge_prepare(mount, keys[k], in, nin);
        free_gathered(in, nin);
        done[nd].key = strdup(keys[k]);
        done[nd].path = strdup(sig);
        nd++;
    }
    free(sig);
    if (walk) free_walk(walk);
    free(walk);
    mod_state_ask_next(0);
    rt_log("romfs mods: %d data table%s merged ahead for the next start, in %llu ms", nd, nd == 1 ? "" : "s",
           (unsigned long long)(plat_now_ms() - t0));
    plat_mutex_lock(&lock);
    Merged gone[STARTED_CAP];
    int ngone = nahead;
    memcpy(gone, ahead, sizeof gone);
    memcpy(ahead, done, sizeof done);
    nahead = nd;
    ahead_other = other;
    memcpy(next_unknown, unknown, sizeof next_unknown);
    nnext_unknown = nunknown;
    plat_mutex_unlock(&lock);
    for (int i = 0; i < ngone; i++) {
        free(gone[i].key);
        free(gone[i].path);
    }
    __atomic_store_n(&ahead_busy, 0, __ATOMIC_RELEASE);
}

int romfs_mods_premerge(void) {
    plat_mutex_lock_shared(&lock);
    int any = nstarted > 0 && start_mount[0];
    plat_mutex_unlock_shared(&lock);
    int idle = 0;
    if (!any || !__atomic_compare_exchange_n(&ahead_busy, &idle, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) return 0;
    // bdat_merge_serve keeps several hundred KB of paths on its stack
    if (!plat_thread_spawn(premerge_run, NULL, "bdat premerge", 8u << 20)) {
        __atomic_store_n(&ahead_busy, 0, __ATOMIC_RELEASE);
        return 0;
    }
    return 1;
}

int romfs_mods_premerge_state(void) {
    if (__atomic_load_n(&ahead_busy, __ATOMIC_ACQUIRE)) return 1;
    maybe_reload();
    return ahead_state();
}

int romfs_mods_next(void) {
    if (mod_boot_without_mods()) return ROMFS_NEXT_LATER;
    maybe_reload();
    next_look();
    plat_mutex_lock_shared(&lock);
    int any = nstarted > 0 && start_mount[0];
    plat_mutex_unlock_shared(&lock);
    if (!any) return ROMFS_NEXT_CHECKING;
    if (!__atomic_load_n(&next_other, __ATOMIC_ACQUIRE) && !stale_now()) return ROMFS_NEXT_SAME;
    int state = ahead_state();
    if (state == 2) return ROMFS_NEXT_MADE;
    if (!state && plat_now_ms() - __atomic_load_n(&changed_at, __ATOMIC_RELAXED) >= NEXT_MS) romfs_mods_premerge();
    return ROMFS_NEXT_CHECKING;
}

int romfs_mods_next_unknown(const char *id) {
    int is = 0;
    plat_mutex_lock_shared(&lock);
    for (int i = 0; i < nnext_unknown && !is; i++) is = !strcmp(next_unknown[i], id);
    plat_mutex_unlock_shared(&lock);
    return is;
}

int romfs_mods_in_tables(const char *id) {
    int is = 0;
    plat_mutex_lock_shared(&lock);
    for (size_t i = 0; i < nfiles && !is; i++) is = !strncmp(files[i].key, "bdat/", 5) && copy_of(&files[i], id) != NULL;
    plat_mutex_unlock_shared(&lock);
    return is;
}

static int ahead_state(void) {
    if (__atomic_load_n(&ahead_busy, __ATOMIC_ACQUIRE)) return 1;
    plat_mutex_lock_shared(&lock);
    int same = nahead > 0 && nahead >= nstarted && ahead_other == __atomic_load_n(&next_other, __ATOMIC_ACQUIRE);
    for (int i = 0; same && i < nahead; i++) {
        int now = 0;
        for (int j = 0; j < nstarted && ahead[i].key && ahead[i].path && !now; j++)
            now = !strcmp(started[j].key, ahead[i].key) && sig_is(j, ahead[i].path);
        same = now;
    }
    plat_mutex_unlock_shared(&lock);
    return same ? 2 : 0;
}

int romfs_mods_priority(char (*ids)[65], int cap) {
    if (!mods_root() || cap <= 0) return 0;
    return read_enabled(ids, cap, 0);
}

int romfs_mods_move_to(const char *id, int place) {
    if (!mods_root() || !id) return 0;
    char (*lines)[LINE_LEN] = malloc(LINE_CAP * sizeof *lines);
    int n = lines ? read_lines(lines, LINE_CAP) : -1, slot[LINE_CAP], nslots = 0, from = -1;
    if (n < 0) {
        free(lines);
        return 0;
    }
    for (int i = 0; i < n; i++) {   // the lines that count: of a mod listed twice the first
        int first = is_mod_line(lines[i]);
        for (int j = 0; j < nslots && first; j++) first = strcmp(lines[slot[j]], lines[i]) != 0;
        if (first && !strcmp(lines[i], id)) from = nslots;
        if (first) slot[nslots++] = i;
    }
    if (place >= nslots) place = nslots - 1;
    if (place < 0) place = 0;
    if (from < 0 || from == place) {   // not listed any more, or there already: nothing written
        free(lines);
        return -1;
    }
    for (int k = from; k != place; k += place > from ? 1 : -1)
        memcpy(lines[slot[k]], lines[slot[k + (place > from ? 1 : -1)]], LINE_LEN);
    snprintf(lines[slot[place]], LINE_LEN, "%s", id);
    int keep = 0;   // another line of it, now above the one that is meant, would count instead: it goes
    for (int i = 0; i < n; i++) {
        if (i != slot[place] && !strcmp(lines[i], id)) continue;
        if (keep != i) memcpy(lines[keep], lines[i], LINE_LEN);
        keep++;
    }
    int ok = write_lines(lines, keep);
    free(lines);
    rt_log("romfs mods: %s moved from place %d to %d in the priority list from the menu%s", id, from + 1, place + 1,
           ok ? "" : " (the list could not be written)");
    __atomic_store_n(&next_check_ms, 0, __ATOMIC_RELAXED);
    return ok;
}

int romfs_mods_set_order(const char (*ids)[65], int count) {
    if (!mods_root() || !ids) return 0;
    char (*lines)[LINE_LEN] = malloc(LINE_CAP * sizeof *lines);
    int n = lines ? read_lines(lines, LINE_CAP) : -1, slot[LINE_CAP], nslots = 0, k = 0, moved = 0;
    if (n < 0) {
        free(lines);
        return 0;
    }
    for (int i = 0; i < n; i++) {   // the lines the named mods take up now; of a mod listed twice the first counts
        int named = 0;
        for (int a = 0; is_mod_line(lines[i]) && a < count && !named; a++) named = !strcmp(lines[i], ids[a]);
        for (int j = 0; j < nslots && named; j++) named = strcmp(lines[slot[j]], lines[i]) != 0;
        if (named) slot[nslots++] = i;
    }
    char (*put)[65] = malloc(((size_t)nslots + 1) * sizeof *put);
    for (int a = 0; put && a < count && k < nslots; a++) {
        int listed = 0, before = 0;
        for (int i = 0; i < nslots; i++) listed |= !strcmp(lines[slot[i]], ids[a]);
        for (int i = 0; i < k; i++) before |= !strcmp(put[i], ids[a]);
        if (listed && !before) snprintf(put[k++], sizeof put[0], "%s", ids[a]);
    }
    for (int i = 0; put && i < k; i++) {
        if (!strcmp(lines[slot[i]], put[i])) continue;
        moved = 1;
        snprintf(lines[slot[i]], sizeof lines[0], "%s", put[i]);
    }
    int ok = !put ? 0 : moved ? write_lines(lines, n) : -1;
    free(put);
    free(lines);
    if (moved)
        rt_log("romfs mods: %d mods put in a profile's order%s", nslots, ok ? "" : " (the list could not be written)");
    return ok;
}
