// Numbers handed out to content mods (runtime/mod_ids.c, docs/mod-ids.md): a mod's mod.json names the region ids, mod
// flags, survey reward indices, new rows and region sets it adds; the recomp gives each name a number no other enabled
// mod has, keeps it across starts in <profile>/mod-ids.txt, and the data table merge (runtime/bdat_merge.c) and the mod
// state (runtime/mod_state.c) use the numbers given.
#pragma once
#include "bdat_merge.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define MOD_ID_NAME 96     // a name's bytes, with its NUL
#define MOD_ID_SPOT 160    // a region's "after"/"before" value's bytes, with its NUL ("<mod id>/<name>" at most)
#define MOD_ID_REFS 8      // (table, column) pairs a row may name
#define MOD_ID_DECLS 4096  // entries one mod.json may declare (the rest are left out, logged)
#define MOD_ID_ANSWER 64   // a flag's "answer", with its NUL (mod_state.h, "Answered and heard flags")

// FrontierNav site numbers handed out: a site's number is its FnetVeinList row, and the game's FrontierNav manager
// holds 144 sites (rows 0-143; the game's own are 0-109).
#define MOD_SITE_FIRST 110u
#define MOD_SITE_LAST 143u
// The highest site row a mod's own copy may use (its local number, moved to a handed-out one): the site table's
// link columns are a byte.
#define MOD_SITE_LOCAL_LAST 255u

// Region sets (docs/regions.md, "Region sets"): a set's number is the folder its placement files are served under
// (gimmick/<number>/) and the zone its item list is named by (Litemlist<number>). The game's own go up to 10000. A
// mod may still pick one itself (MOD_SET_FIRST to MOD_SET_LAST); the ones handed out stay under 0x8000, so a set's
// number in a data table is never one of the mods' rewards (0x8000 up) or flags (0xC000 up).
#define MOD_SET_FIRST 20000u
#define MOD_SET_LAST 59999u
#define MOD_SET_GIVEN_LAST 32767u
// The set number of a file's key gimmick/<number>/<file> when it is one a set may have, *file the rest from its "/";
// 0 for any other key.
static inline uint32_t mod_set_of_key(const char *key, const char **file) {
    if (strncmp(key, "gimmick/", 8)) return 0;
    uint32_t v = 0;
    const char *p = key + 8;
    for (; *p >= '0' && *p <= '9' && v <= MOD_SET_LAST; p++) v = v * 10 + (uint32_t)(*p - '0');
    *file = p;
    return *p == '/' && p - key == 13 && v >= MOD_SET_FIRST && v <= MOD_SET_LAST ? v : 0;
}

// One thing a mod.json names (kind: BDAT_ID_*).
typedef struct {
    uint8_t kind, has_local;
    char name[MOD_ID_NAME];
    uint32_t local;            // the number the mod's own files use for it
    uint32_t type;             // a flag's type (the game's flag test's first argument)
    char answer[MOD_ID_ANSWER];   // a flag the runtime answers: its "answer" ("": a flag kept in the mod state)
    uint32_t table;            // a row: its table's name hash
    // a row without a number of its own (no "id"): the first row id it may be given, past the game's rows of its table
    // and every row other mods add there without declaring rows of that table (mod_ids_rows_end); 0 not known yet
    uint32_t end;
    uint32_t refs[2 * MOD_ID_REFS];
    int nrefs;
} ModIdDecl;

// A region's place in the map's lists (runtime/region_order.c): one per region of a mod.json, in its order.
typedef struct {
    char name[MOD_ID_NAME];    // the region's name (its ModIdDecl's; "#<id>" for a bare number)
    char spot[MOD_ID_SPOT];    // the neighbor its "after" or "before" names ("" none)
    char set[MOD_ID_NAME];     // the region set its "set" names ("" none), a BDAT_ID_SET entry of the same mod
    uint32_t fixed;            // a region under 24 (ModManifest.fixed): its id; else UINT32_MAX (a number handed out)
    uint8_t before;            // 1: "before" it
} ModIdPlace;

#define MOD_MANIFEST_FEATURES 8   // features a mod.json may name (mod_state_feature)
#define MOD_OPTION_VALUES 16      // numbers one option may hold
#define MOD_OPTIONS 32            // options a mod.json may give its features

// One option a mod gives a feature it names ("options": {"<feature>": {"<key>": 0.85 | [..] | null}}): n numbers in
// v (a single number is one; null is none, n = 0).
// A value "@setting:<field>" or "@setting:<field>=<option>" names a field of the mod's own settings page instead
// (runtime/mod_data_pages.h): setting holds "<field>" or "<field>=<option>", page the mod's folder, and the value is
// looked up when the feature asks (mod_state_option).
typedef struct {
    char feature[64], key[32];
    int n;
    double v[MOD_OPTION_VALUES];
    char setting[132], page[65];
} ModFeatureOption;
#define MOD_MANIFEST_VARIANTS 8   // variants a mod.json may name
#define MOD_VARIANT_PATH 100      // a variant's folder: a path in the mod's folder, at most 99 bytes
// A variant (docs/mod-settings.md, "Variants"): another folder of the mod's files, laid out as romfs/ is, used on top of
// romfs/ while a setting of its page holds ("when": "<field>=<option>", or "<field>=true|false" for a bool).
typedef struct {
    char when[132], romfs[MOD_VARIANT_PATH];
} ModVariant;
#define MOD_MANIFEST_REGIONS 16   // regions a mod.json may name
#define MOD_MANIFEST_VERSIONS 8   // game versions a mod.json may name

// "saves_need" (docs/mod-state.md, "Saves that need a mod"): which saves need the mod that declares it
enum { MOD_SAVES_NONE = 0, MOD_SAVES_EVERY, MOD_SAVES_NEW, MOD_SAVES_MARKED };
#define MOD_SAVES_TEXT 400        // its "text", with its NUL

typedef struct {
    char id[64], version[32];
    char name[96];             // the top-level "name" as written, "" when there is none (or one the mod state can't keep)
    int script;                // 1: a top-level "script" names a .lua file (runtime/mod_package.c, json_manifest)
    // "saves_need": MOD_SAVES_*, the flag of MOD_SAVES_MARKED, and the text as written (JSON escapes kept). One this
    // build can't use leaves saves_which at MOD_SAVES_NONE, with why in saves_bad ("" when fine or not there)
    int saves_which;
    char saves_flag[MOD_ID_NAME], saves_text[MOD_SAVES_TEXT], saves_bad[200];
    char features[MOD_MANIFEST_FEATURES][64];
    int nfeatures;
    ModFeatureOption *options; // malloc'd: "options" (mod_state_option)
    int noptions;
    ModIdDecl *decls;          // malloc'd
    int n;
    // regions under 24 (rows of the game's region list a mod takes, docs/regions.md): used as they are, never
    // handed out
    uint32_t fixed[MOD_MANIFEST_REGIONS];
    int nfixed;
    ModIdPlace *places;        // malloc'd (MOD_MANIFEST_REGIONS of them) once the file has a region; NULL none
    int nplaces;
    // the first number the file gives something the mod adds, and what to write instead ("" none): such a mod is left
    // out whole (runtime/mod_strict.c)
    char numbered[200];
    // "all_or_nothing": true: every file of the mod fits the game's or none of it is used (runtime/mod_whole.c); -1
    // when it is neither true nor false: the mod is then left out
    int all_or_nothing;
    // "game_versions": the game versions the mod is made for ("1.0.1", "2.0.0"); none listed: any. -1 when it is there
    // but not a list of such strings: the mod is then left out, as for a requires that is not a list of names
    char game_versions[MOD_MANIFEST_VERSIONS][12];
    int ngame_versions;
    // "variants": the folders used on top of romfs/ while their setting holds (runtime/mod_state.c, mod_state_variants).
    // A "variants" this build can't read leaves the mod out (runtime/mod_whole.c): variants_bad says why, "" when fine
    ModVariant variants[MOD_MANIFEST_VARIANTS];
    int nvariants;
    char variants_bad[160];
    int quiet;   // mod_manifest_look: no log lines
} ModManifest;

// runtime/mod_state.c: mods/<folder>/mod.json read (the one reader of that file). 1 read, 0 the mod has none, -1 it
// breaks a rule (logged; nothing of it is used). Free with mod_manifest_free.
int mod_manifest_read(const char *folder, ModManifest *m);
// The same without the log lines, for a look before the mod is let in (what is left out is logged when it is used).
int mod_manifest_look(const char *folder, ModManifest *m);
void mod_manifest_free(ModManifest *m);

// The hand-out for the enabled mods as romfs_mods.c lists them now (made again when its generation changes).
// The number the entry (kind BDAT_ID_*, name) of the mod whose mod.json "id" is mod was given: 1, or 0
// when it has none (not declared, or no number was free).
int mod_ids_number(const char *mod, int kind, const char *name, uint32_t *out);
// Makes the hand-out now if the mods changed since the last one: callers that hold a lock others wait on (the mod
// state's) call it first, so the reads and the records file's write happen outside that lock. mod_ids_number makes
// one only when there is none yet (the mod state's first start, which may come from a flag call under its lock: once
// per run, a few milliseconds); a later change is picked up by the caller's next refresh.
void mod_ids_refresh(void);
// Which hand-out the numbers are from (0 before the first; another value after each one: the enabled mods changed, or
// rows waiting for their table's end got numbers): the mod state reloads its manifests when the numbers it read were
// from another one.
uint32_t mod_ids_generation(void);

// Rows a mod.json names without an "id" (docs/mod-ids.md, "Names in place of numbers") are numbered from where their
// table ends: past the game's rows and past every row an enabled mod adds there without declaring rows of that table
// (an older mod without a mod.json: its rows keep their ids). Only the data table merge sees those copies, so each such
// row waits for it: the tables of rows of the mod in folder mod (NULL: of every enabled mod) still waiting, up to cap
// into tables; how many.
int mod_ids_rows_waiting(const char *mod, uint32_t *tables, int cap);
// 1 when the mod.json of the mod in folder mod declares a row of table (its copy of that table doesn't count for the
// table's end: its rows are numbered).
int mod_ids_declares_rows(const char *mod, uint32_t table);
// Where tables[i] ends now (ends[i]; 0 skipped: not in the file merged): the rows waiting for it are handed out from
// there (a larger end found later only moves the start for rows still waiting). Hands out again when an end is new.
// gen: romfs_mods_generation() the ends were found for; they are dropped when the mods have changed since.
// MOD_IDS_END_UNKNOWN: no file says where the table ends (no mod has a JSON table of it, or the file could not be
// read): its rows get no number, with a line.
#define MOD_IDS_END_UNKNOWN UINT32_MAX
void mod_ids_rows_end(const uint32_t *tables, const uint32_t *ends, int n, uint32_t gen);

// Everything the mod in folder mod (its id in romfs-enabled.txt) was given, as the data table merge takes it: one
// malloc'd block (free it), NULL when none (*n = 0).
BdatId *mod_ids_of(const char *mod, int *n);
// The "id" of the mod.json of the enabled mod in mods/<folder>, also when it names nothing or a mod higher in the list
// has the same one; "" in out and 0 when it has no mod.json, or one that can't be used.
int mod_ids_id_of(const char *folder, char out[64]);
// 1 when one of the numbers of the mod in folder mod, of the kinds in the mask kinds (1 << BDAT_ID_*; MOD_IDS_ANY for
// all), is not the one its own files use: its data tables (any kind) or its world raster (regions) must be rewritten
// even when it is the only mod that has them.
#define MOD_IDS_ANY 0xFFFFFFFFu
int mod_ids_moved(const char *mod, uint32_t kinds);
// The regions of the mods' mod.json files that have a number (one handed out, or their own under 24), in Mod priority
// order (highest first), each mod's in its mod.json order: up to cap of them into out; how many. The strings are
// copied under the hand-out's lock, so a hand-out on another thread can't change them under the caller.
typedef struct {
    uint32_t number;
    char mod[64];              // the mod's id (mod.json's, ModManifest.id)
    char name[MOD_ID_NAME];    // the region's name
    char spot[MOD_ID_SPOT];    // its "after"/"before" value ("" none)
    char set[MOD_ID_NAME];     // the region set it names ("" none)
    uint32_t set_number;       // that set's number (0: none, or it got none)
    int before;
} ModIdRegion;
int mod_ids_regions(ModIdRegion *out, int cap);
// The region sets are the ones the game started with: its tables in memory hold their numbers, and a mod turned on or
// off meanwhile can change the hand-out. Keeps them, once: the loader calls it when the game reads its first data
// table, and later calls do nothing.
void mod_ids_sets_start(void);
// The regions that name a set, as kept (mod_ids_regions' order and fields). Keeps them when nothing has yet.
int mod_ids_region_sets(ModIdRegion *out, int cap);
// Whose region set number is, as kept (before that, as handed out): 1 with the enabled mod's folder (its name in
// romfs-enabled.txt) and the set's name, whose files are that mod's romfs/gimmick/@<name>/; 0 when number was handed
// out to no set.
int mod_ids_set_of(uint32_t number, char *folder, size_t fcap, char *name, size_t ncap);
// The folder (its name in romfs-enabled.txt) of the enabled mod whose mod.json id is mod, into out: 1, or 0 and "" when
// no enabled mod.json has that id (or the folder doesn't fit cap).
int mod_ids_folder(const char *mod, char *out, size_t cap);
// Line i (from 0) of what the hand-out did, for the Mods tab; 0 past the
// last: first a line per mod ("ashen-shoal: regions 24, 25; 46 flag(s), ...; 0 moved from its own number(s)"), then
// one per number moved or name that got none. *kind: 0 nothing moved, 1 moved, 2 a name that got none.
int mod_ids_status(int i, char *out, size_t cap, int *kind);

// ---- the rules alone (tests/mod_state_test.py drives them through tests/mod_state_check.c)
typedef struct {
    char mod[64];
    uint8_t kind;
    uint32_t table;
    char name[MOD_ID_NAME];
    uint32_t number;
    char other[16];   // kind 0xFF: a kind this build doesn't know, its word; the record is written back as it was
} ModIdRecord;

typedef void (*ModIdLog)(void *ctx, int kind, const char *line);
// The hand-out: mods[0..n) highest priority first with their declarations; recs (the file's records, *nrecs of them,
// room for cap) updated in place: a name with a record keeps its number while no one else holds it, the rest get their
// own number when free, else the first free one of their kind; when a kind runs out, the oldest records of mods that
// are off give theirs back. sets[0..nsets): the region set numbers mods picked themselves, which no name gets (one
// recorded with such a number gets another). numbers[i][d] gets the number of mods[i].decls[d]
// (UINT32_MAX: none). 0 when out of room.
int mod_ids_assign(const ModManifest *mods, int n, const uint32_t *sets, int nsets, ModIdRecord *recs, int *nrecs,
                   int cap, uint32_t **numbers, ModIdLog log, void *ctx);
// The labels of the mods' locations (bdat_label_of): taken[i][d] = 1 for an entry whose label's key (its 32-bit hash,
// what the game finds a location by) an entry before it has, in priority order, each with a line; every "@label:" of it
// is refused, so the later location is left out rather than shown with the other's name. 0 when out of memory (taken
// is then as it was). An entry without a number (numbers, as mod_ids_assign gives them) has no label: it takes none.
int mod_ids_labels(const ModManifest *mods, int n, uint32_t *const *numbers, uint8_t **taken, ModIdLog log, void *ctx);
// The records file: one line per record ("<kind> <table hex or -> <number> <mod> <name>"), # comments.
// *bad: the lines that are not comments and don't read as a record.
int mod_ids_parse(const char *text, size_t len, ModIdRecord *recs, int cap, int *bad);
char *mod_ids_format(const ModIdRecord *recs, int n);   // malloc'd text
