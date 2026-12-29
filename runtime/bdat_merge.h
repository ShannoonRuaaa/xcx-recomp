// Merging the BDAT data tables of several game-file mods (runtime/bdat_merge.c; runtime/romfs_mods.c calls it). The
// rules: docs/bdat-merge.md.
#pragma once
#include <stddef.h>
#include <stdint.h>

// One table of a mod as bdat-toolset writes it with -f json (bdat/<file>/<table>.json in the mod's folder).
typedef struct {
    const char *stem;     // the file name without .json: the table's name, or "<8 hex digits>" (its hash)
    const uint8_t *data;
    size_t size;
    int english;          // 1: an English table standing in for another language's (BdatModFiles.nfallback)
} BdatJson;

// A number handed out to a mod (runtime/mod_ids.c; docs/mod-ids.md): what its mod.json calls it, the number its own
// files use (if any) and the one it was given. The merge puts the given numbers in before anything is compared:
// '@kind:name' in a JSON table's integer cells and "table" name, the local number in the cells known to hold one of
// that kind, and a region's FLD_FieldNameList row or a new row at the row id it was given.
enum { BDAT_ID_REGION, BDAT_ID_FLAG, BDAT_ID_REWARD, BDAT_ID_ROW, BDAT_ID_SITE, BDAT_ID_SET, BDAT_ID_KINDS };
#define BDAT_FIELD_NAMES 0x97991FA4u   // FLD_FieldNameList: a region's row is its id
#define BDAT_VEIN 0xF63C8049u          // FnetVeinList: a FrontierNav site's row is its number
#define BDAT_LOCATIONS 0xD12FB959u     // FLD_Location: a location's id is its row id, its key its label's hash
// A kind's name, as mod.json, '@kind:name' cells, the records file and the lines say it ("?" for no kind).
static inline const char *bdat_id_kind_name(int kind) {
    static const char *const names[] = {"region", "flag", "reward", "row", "site", "set"};
    _Static_assert(sizeof names / sizeof names[0] == BDAT_ID_KINDS, "a name for every BDAT_ID_ kind");
    return kind >= 0 && kind < BDAT_ID_KINDS ? names[kind] : "?";
}
typedef struct {
    uint8_t kind;           // BDAT_ID_*
    uint8_t has_local;      // local is the number the mod's own files use
    const char *name;
    uint32_t local, number;
    uint32_t table;         // BDAT_ID_ROW: the name hash of its table
    const uint32_t *refs;   // BDAT_ID_ROW: (table, column) name hash pairs whose cells hold its row id
    int nrefs;
    char label[16];         // BDAT_ID_ROW of BDAT_LOCATIONS: the location's label (bdat_label_of); "" for other names
    uint8_t label_taken;    // another location of an enabled mod has that label's key: every "@label:" of it is refused
    // BDAT_ID_FLAG: its mod.json "answer" (NULL or "": none). A cell "@setting:<field>[=<option>]" is the flag whose
    // answer is that text (docs/mod-settings.md, "Conditions that follow a setting")
    const char *answer;
} BdatId;

// 1 for a name ("@label:<name>") that stands for a location: a declared row of BDAT_LOCATIONS.
static inline int bdat_is_location(int kind, uint32_t table) { return kind == BDAT_ID_ROW && table == BDAT_LOCATIONS; }

// The label of the location mod names name (a row of BDAT_LOCATIONS in its mod.json), for "@label:<name>": "L_" and 13
// characters (A-Z, 2-7) of the 64-bit FNV-1a hash of "<mod>/<name>", 15 in all: the game's own labels leave the last of
// an entry's 16 bytes 0. Never changed: it is the same in every build, so nothing keeps it.
static inline void bdat_label_of(const char *mod, const char *name, char out[16]) {
    uint64_t h = 0xcbf29ce484222325ull;
    const char *part[3] = {mod, "/", name};   // a mod id has no '/', so no two (mod, name) pairs read alike
    for (int i = 0; i < 3; i++)
        for (const char *s = part[i]; *s; s++) h = (h ^ (uint8_t)*s) * 0x100000001b3ull;
    out[0] = 'L';
    out[1] = '_';
    for (int i = 14; i >= 2; i--, h >>= 5) out[i] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567"[h & 31];
    out[15] = 0;
}

// A setting of the mod's own settings page that its JSON tables may name in a number cell, "@setting:<name>"
// (docs/mod-settings.md, "Table values from a setting"): a field that applies at the next start, or one of its options.
// name: "<field>" (a bool's 0 or 1, an integer's value, an enum's option index) or "<field>=<option>" (1 when it holds
// that option, else 0; a bool's options are true and false). value: what it holds at this start; lo..hi: every value it
// can hold, all of which must fit the cell's column, so another choice on the page can't make the cell refuse.
typedef struct {
    const char *name;
    int32_t value, lo, hi;
} BdatSetting;

typedef struct {
    const uint8_t *data;  // the whole file; NULL for a mod that has only JSON tables of it
    size_t size;
    const char *name;     // for events: a mod id, "game"
    const BdatJson *json; // tables in place of the file's (or the game's) own; any order
    int njson;
    const BdatId *ids;    // the numbers it was given; none: nothing is moved (its JSON names are then undeclared)
    int nids;
    int loose;            // 1: the mod has no mod.json (a caveat says which rows it adds by number)
    const char *id;       // its mod.json's "id", which the keys of the rows it adds by name are made of (bdat_row_key);
                          // NULL or "": none
    const BdatSetting *settings;   // what "@setting:<name>" cells of its JSON tables may name (none: such a cell is
    int nsettings;                 // left out with the reason); bdat_merge_serve.c takes them from mod_state.c
} BdatInput;

// A name as the game's tables and bdat-toolset write it: "<8 hex digits>" is the hash itself, anything else its
// murmur3 (seed 0).
uint32_t bdat_merge_name_hash(const char *s, size_t n);

// The key of a row the mod of that mod.json id adds under name (n bytes): the hash of "<mod>/<name>", as a key written
// that way by hand. Never changed: files that give such a key by hand and by name mean one row.
uint32_t bdat_row_key(const char *mod, const char *name, size_t n);

// Where tables' rows end, for the rows a mod.json names without a number (runtime/mod_ids.c, docs/mod-ids.md): for
// each tables[t], the row id past the last row of the game's copy (base) and of every mods[k] copy that
// counts[k * nt + t] marks, each copy as the merge makes it (its JSON tables in its full copy, or in the game's), into
// ends[t]; 0 when the game's copy has no such table. 0 when the game's copy can't be read.
int bdat_merge_row_ends(const BdatInput *base, const BdatInput *mods, int n, const uint32_t *tables, int nt,
                        const uint8_t *counts, uint32_t *ends);

// What a mod's whole tables lack of the game's (docs/bdat-merge.md, "What a whole table lacks"): a mod made for an older
// version of the game, or by a tool that dropped something. The merge keeps it from the game's copy, all but "lost".
typedef struct {
    int rows;           // the game's rows its whole tables lack, but those it removes ("$remove") or gave another key
    int tables;         // the tables those rows are in
    int whole_tables;   // the game's tables its whole file lacks altogether (their rows are not in rows)
    int columns;        // the game's columns its whole tables lack
    int lost;           // of all of these, what can't be kept: the mod's table is used without it
    int in_game;        // the rows the game has in the tables it has whole, for a share
    int old;            // tables of its whole file that are an older version's (BdatOldTable), unchanged; rows and columns
                        // they lack are in the numbers above
} BdatLacks;
// mod: as bdat_merge takes it, a whole file, JSON tables or both; tables of only some rows lack nothing, and a JSON
// table that can't be used counts for nothing. 0 when the game's file or the mod's can't be read. Nothing is kept and
// no lock is taken, so it can be asked of a file before it is installed, from any thread, also during a merge.
// going (may be NULL): asked now and then while tables that are far apart are compared; 0 ends it, and so the answer is 0.
int bdat_merge_lacks(const BdatInput *game, const BdatInput *mod, BdatLacks *out, int (*going)(void *ctx), void *ctx);

// A table of common.bdat as an older version of the game had it, where a later one changed it (runtime/bdat_old_tables.h). A
// mod's whole file that has it unchanged is made from that version: the merge uses the game's own table in its place
// (docs/bdat-merge.md, "Tables of an older version").
typedef struct {
    uint32_t table;     // its name's hash
    uint16_t version;   // 101 for 1.0.1; the newest one with this content
    uint64_t sum;       // of what it holds (bdat_merge_sums)
} BdatOldTable;
// For the tests, whose tables are made up: another list. Not while something is merged.
void bdat_merge_set_old(const BdatOldTable *v, int n);
// Each table of a data table file and its sum, for making the list (tests/bdat_merge_check.c, sums). 0 when it can't be read.
int bdat_merge_sums(const uint8_t *file, size_t n, void (*each)(void *ctx, uint32_t table, uint64_t sum), void *ctx);

// Region ids past the game's that the game's zone table (gimmick/world_info.bin) keys story versions of its zones by: a
// mod region given one would load that version's placement files, so none is handed out.
#define BDAT_REGION_RESERVED(v) ((v) == 80 || (v) == 90 || (v) == 100)
// A region id only a region a mod adds can have: past the game's 24, within a byte, and none of those.
static inline int bdat_region_is_new(int64_t v) { return v >= 24 && v <= 255 && !BDAT_REGION_RESERVED(v); }

// The first number of the mods' ranges for the other kinds, as mod_ids.h and mod_state.h have them (asserted in
// mod_ids.c: this file stands alone in its tests).
#define BDAT_SITE_NEW 110
#define BDAT_REWARD_NEW 0x8000
#define BDAT_FLAG_NEW 0xC000
#define BDAT_FLAG_NONE 0xFFFF

// What a mod with a mod.json may not number or key by hand (runtime/mod_strict.c; docs/mod-ids.md, "Only names for what
// a mod adds"), in one of its files. id is the mod's, which the keys it may write start with ("" or NULL: not known).
// key is the file's place in its romfs folder, in lower case but for a JSON table's name: a data table
// (bdat/common.bdat), a JSON table (bdat/common/<table>.json), placement records
// (gimmick/<zone>/arrangement_<x>/<any>.json) or a paint file (zone/zone0001/<any>.json, or a chart's
// zone/chart/<any>.json). 1 when the file says the number of something the mod adds, where and what to write instead in
// why; 0 when not, and for a file that can't be read as its kind (the merge leaves it out with a line).
// game gives the game's own copy of a data table file or a placement file, unpacked, kept until this returns (NULL:
// can't be read now, and what only the game's file can tell is then let through; a size of 0: the game has no such
// file). Asked only where a number, a key or a label written by hand needs it: never for a mod that writes names alone.
typedef const uint8_t *(*BdatGameFile)(void *ctx, const char *key, size_t *n);
int bdat_strict_file(const char *key, const uint8_t *data, size_t size, const char *id, BdatGameFile game, void *ctx,
                     char *why, size_t cap);

// For tests/bdat_merge_check.c: mod's entries of an ids file ({mod: [{kind, name, local, number, table, refs, answer}]}, as
// the check command line takes it) as one malloc'd block (free it); NULL when it has none or can't be read.
BdatId *bdat_merge_ids_from_json(const uint8_t *data, size_t size, const char *mod, int *n);

enum { BDAT_FILE_MERGED, BDAT_FILE_COPIED, BDAT_FILE_WHOLE };

typedef struct {
    int tables_changed;   // tables at least one mod changes
    int tables_merged;    // of those, merged from two or more mods
    int tables_whole;     // changed by several but taken whole from the top one (an opaque change)
    int priority;         // events: values or rows two mods changed, settled by priority
    int left_out;         // events: a mod's change not used
    int caveats;          // events: used, but may not behave as its mod expects
    int adds_nothing;     // events: a mod whose every changed table a higher mod has alike
    int partly_alike;     // events: a mod some of whose changed tables a higher mod has alike
    int file_mode;        // BDAT_FILE_*: merged; one mod's file as it is (the others can't be used); the top mod's
                          // whole file (it has another list of tables)
    int file_mod;         // the mod of BDAT_FILE_COPIED / BDAT_FILE_WHOLE, else -1
} BdatSummary;

// One line per event: "priority: ...", "left out: <mod>: ...", "caveat: <mod>: ...", "adds nothing: <mod>: ...",
// "partly alike: <mod>: ..."; and, no events, "patched: <mod>: ..." for the rows of other mods it changes and
// "kept: <mod>: ..." for what its whole tables lack of the game's, or have from an older version, and the game keeps
// (bdat_merge_lacks); and, no event either, per mod that changes some of the same values of a merged table as the one
// whose are used, "overlap: <lower mod>: with <higher mod>: table <8 hex digits>[ <its name from a JSON table of
// either>]: N same, M differ, <16 hex digits> <16 hex digits>[, column <8 hex digits>]": how many of those values the two
// set alike and how many differently (the higher one's are used), a fingerprint of each one's values there, the higher
// one's first, and the column's name hash when every value they set differently is in that one column (for the mod
// catalog: mod_catalog_attention.c).
typedef void (*BdatNote)(void *ctx, const char *line);

// Runs fn(ctx, i) for every i in [0, n), in any order and possibly at the same time; returns when all have returned.
// bdat_merge runs each mod's own work (its JSON tables put in, its file read, its tables compared with the game's)
// through it. This file has no threads of its own, so a caller with threads gives one (runtime/bdat_merge_serve.c);
// NULL, the default, runs them one after another. The result and the events are the same either way.
typedef void (*BdatParallelFor)(int n, void (*fn)(void *ctx, int i), void *ctx);
void bdat_merge_set_parallel(BdatParallelFor f);

// ---- placement files (gimmick/<zone>/arrangement_*.gimk; runtime/gimk_merge.c; docs/placement-files.md)

// A zone's placement file of every mod in mods (highest priority first) combined label by label onto the game's. NULL,
// with the reason in why, when the game's file isn't one this reads, the top mod's isn't, or no mod's can be used.
// Lines as bdat_merge's ("left out: ...").
uint8_t *bdat_gimk_combine(const BdatInput *game, const BdatInput *mods, int n, size_t *out_n, BdatNote note, void *ctx,
                           char *why, size_t cap);

// What a mod's JSON files for one placement file ask for (romfs/gimmick/<zone>/arrangement_<x>/<any>.json):
// records by label (files whose labels are names), and spawn groups (the enemy spawn file, whose labels are groups).
// set bits of a record: f[0..8] (x, y, z, rx, ry, rz, the three sizes), then BDAT_GIMK_KIND, BDAT_GIMK_LIKE,
// BDAT_GIMK_TYPE and BDAT_GIMK_ZONE.
#define BDAT_GIMK_KIND (1u << 9)
#define BDAT_GIMK_LIKE (1u << 10)
#define BDAT_GIMK_TYPE (1u << 11)
#define BDAT_GIMK_ZONE (1u << 12)
#define BDAT_GIMK_NO_LIKE 0xFFFFFFFFu   // a spawn group's like when the JSON gives none
#define BDAT_GIMK_WORDS 38   // a spawn group's 32-bit words (152 bytes)
typedef struct {      // hashed whole for the cache's key (runtime/bdat_merge_serve.c): no pointers
    char label[17];   // a record by label; "" for a spawn group's point
    uint8_t made;     // 1: label was made of a location's name ("@label:<name>"); 0: as the JSON gives it
    int index;        // the record of that label it changes, from 0; -1: every one
    int group;        // a spawn group's point: its group in BdatGimkEdits.grp; -1 otherwise
    uint32_t set;
    float f[9];
    uint32_t kind, like;   // like: the file's record a new one is a copy of (default: its last)
    uint32_t type;         // the u32 at +44
    uint32_t zone;         // a new 20-byte label's +16 (the zone whose item or NPC list it is a row of)
} BdatGimkRec;
typedef struct {
    char name[33];    // the author's name for it, for the lines only
    uint32_t like;    // the group it is a copy of (its entry, and its first point for each point); BDAT_GIMK_NO_LIKE
    int nenemies;     // 0..3 (row, rate) pairs in words 0..5; 0: the copied group's
    uint8_t has[BDAT_GIMK_WORDS];   // words set: the enemies, count, level, and "words"
    uint32_t word[BDAT_GIMK_WORDS];
} BdatGimkGroup;
typedef struct {
    BdatGimkRec *rec;
    int nrec;
    BdatGimkGroup *grp;
    int ngrp;
    uint32_t zone;    // the file's zone (gimmick/<zone>/...): a new 20-byte label's +16 in a file with no labels
    int no_groups;    // set before reading: 1 when the copy the edits go on has no spawn groups (an empty enemy base,
                      // bdat_gimk_group_count <= 0), so a group may leave out "like"; 0: one without it is refused
} BdatGimkEdits;
// The spawn groups (labels) of an enemy spawn file ('GMEP'); -1 when b is not one this reads.
int bdat_gimk_group_count(const uint8_t *b, size_t n);
// Whether placement file b, whose labels are names, has label (16 bytes at most): 1 or 0; -1 when b is not one this
// reads or its labels are not names.
int bdat_gimk_has_label(const uint8_t *b, size_t n, const char *label);
// The records and groups of one such file added to *into (several files of one mod go into one); "@row:<name>" in an
// enemy's row is the number ids gave that row (runtime/mod_ids.c), "@label:<name>" in a label the one ids give that
// location. 0, or -1 with the reason in why (into unchanged).
int bdat_gimk_records_json(const uint8_t *data, size_t n, const BdatId *ids, int nids, BdatGimkEdits *into, char *why,
                           size_t cap);
void bdat_gimk_edits_free(BdatGimkEdits *e);
// base (the mod's whole copy, or the game's) with the edits put on: a label's records get the fields an object gives,
// a new label is added with a record placed as given, a spawn group is added with its points. The mod's copy for
// bdat_gimk_combine (malloc'd); NULL with the reason in why.
uint8_t *bdat_gimk_apply(const uint8_t *base, size_t n, const BdatGimkEdits *e, size_t *out_n, char *why, size_t cap);
// The whole of it, for the serve and the test driver: each mod's edits (edits[k], none when NULL or empty) put on its
// copy (mods[k].data, or the game's when NULL), then the copies combined. Edits that can't be put on are left out with
// a line ("left out: <mod>: its records: ..."), the mod's whole copy still combined if it has one. NULL with the
// reason in why when nothing can be combined.
uint8_t *bdat_gimk_build(const BdatInput *game, const BdatInput *mods, const BdatGimkEdits *edits, int n,
                         size_t *out_n, BdatNote note, void *ctx, char *why, size_t cap);

// base: the game's own file. mods: their copies of it, highest priority first (romfs-enabled.txt order), n >= 1.
// Returns the merged file (malloc'd, size in *out_n), or NULL with the reason in why when nothing can be merged (the
// game's copy can't be read, or no mod's can). A mod whose copy can't be used is left out and reported.
uint8_t *bdat_merge(const BdatInput *base, const BdatInput *mods, int n, size_t *out_n, BdatSummary *sum,
                    BdatNote note, void *ctx, char *why, size_t why_cap);

// Every table of data rebuilt by the merger's writer, for the round-trip check (tests/bdat_merge_check.c): the
// count of tables whose rebuilt bytes differ from the file's own, or -1 when data isn't a file it reads.
int bdat_rewrite_check(const uint8_t *data, size_t size);

// The game's own copy of RomFS file key from its archive, unpacked (malloc'd, size in *n); NULL with the reason in
// why, which starts with BDAT_GAME_NO when the archive has no such file. mount: the RomFS mount. For runtime/sim_text.c.
#define BDAT_GAME_NO "the game has no "
// What a mod with a mod.json writes in place of a region set by number (runtime/mod_strict.c, bdat_strict_file).
#define BDAT_STRICT_SET_FIX                                                                                            \
    "write \"set\": \"<name>\" on its region in mod.json and put the set's files in romfs/gimmick/@<name>/"
uint8_t *bdat_game_copy(const char *mount, const char *key, size_t *n, char *why, size_t cap);

// Whether a JSON table is a table of only some rows ({"patch": true, ...}; docs/bdat-merge.md). For the English
// tables standing in for another language's text (bdat_merge_serve.c): only those may, as a whole table would put
// English in every row.
int bdat_json_is_patch(const uint8_t *data, size_t size);

// The most mods one file is merged from, no fewer than can be on (runtime/romfs_mods.h, ROMFS_MODS_MAX). Arrays of this
// many small entries (up to some 50 bytes each) may stand on a thread's stack, where a merge takes some 25 KB with
// them; anything larger goes on the heap.
#define BDAT_MODS_MAX 256

// One enabled mod's files for a data table: its full copy (host path, or NULL) and its bdat-toolset JSON tables.
typedef struct {
    const char *id;
    const char *full;
    const char *const *json;   // host paths of <table>.json files
    int njson;
    // the last nfallback of json are English tables (bdat/us/<file>/<table>.json) standing in for a language's text file
    // where the mod has no copy of its own (runtime/romfs_mods.c, gather); the merge report names them
    int nfallback;
} BdatModFiles;

// For runtime/romfs_mods.c: the host path of the merged copy of RomFS file key ("bdat/common.bdat") made from the
// enabled mods' files mods[0..n) (highest priority first), the base read from the game's archive on mount. Made once
// per set of inputs and kept in <profile>/bdat-merge/. When it can't be merged and no mod has a full copy, the game's
// own copy is written there and served. 0 when nothing is served: the caller serves the top mod's full copy.
int bdat_merge_serve(const char *mount, const char *key, const BdatModFiles *mods, int n, char *out, size_t cap);

// The merge bdat_merge_serve would make from mods, made now for the next start (the list changed while the game runs;
// runtime/romfs_mods.c, romfs_mods_premerge): kept in the same place, so that start uses it without merging, and the
// files this run serves are kept. What it said goes to the next-start lines and tags (bdat_merge_next_status,
// bdat_merge_next_mod_tag), which bdat_merge_next_clear empties. 1 when a file was made or found.
int bdat_merge_prepare(const char *mount, const char *key, const BdatModFiles *mods, int n);
// One mod's files for key merged the same way, in memory only, for an all-or-nothing mod's check before it is let in
// (runtime/mod_whole.c): 1 when every change of it is used, 0 when one is left out (the first and how many more in
// why), -1 when it can't be told (the game's copy can't be read; why says so), -2 when another merge is running (asked
// again later). Nothing is written or reported.
int bdat_merge_check(const char *mount, const char *key, const BdatModFiles *mod, char *why, size_t cap);
// Rows a mod.json names without a number wait for where their tables end (runtime/mod_ids.h): for data table key,
// where each waiting table it holds ends now, from the game's copy and mods' copies (as bdat_merge_serve reads them):
// each table into tables[0..*nt) (up to cap) with the larger of its end there and in ends_out. runtime/romfs_mods.c
// calls it for every file that holds such a table before the first merge (one file's cells name rows of another, a
// place name's text; a text table has a copy per language), then tells the hand-out (mod_ids_rows_end) once.
// 0 when it can't be done.
int bdat_merge_settle_rows(const char *mount, const char *key, const BdatModFiles *mods, int n, uint32_t *tables,
                           uint32_t *ends_out, int *nt, int cap);
// The same for a zone's placement file (gimmick/<zone>/arrangement_*.gimk): each mod's JSON records put on its whole
// copy or the game's (bdat_gimk_apply), then the copies combined (bdat_gimk_combine). Kept in <profile>/bdat-merge/
// like a merged table. 0 when it can't be made: the caller serves the top mod's whole copy, or the game reads its own.
int bdat_merge_serve_whole(const char *mount, const char *key, const BdatModFiles *mods, int n, char *out,
                           size_t cap);

// The base of a placement file the game doesn't have (a mod zone's, a mod region's set), for bdat_merge_serve_whole:
// key is the served key (gimmick/<folder>/arrangement_<kind>.gimk); returns the file unpacked, malloc'd (the serve
// frees it), or NULL when it has none for key. Added once a boot by whatever makes such folders (up to 4; one caller at
// a time, serves may already run), asked in the order added until one answers; with none answering, such a file is not
// combined. When a file with a base and no mod's whole copy can't be combined, the base itself is served (empty),
// unless it can't be written either.
typedef uint8_t *(*BdatGimkBaseFn)(const char *key, size_t *n);
void bdat_merge_add_gimk_base(BdatGimkBaseFn fn);
// An empty placement file whose label section has magic ('GMIP', 'GMLD', ...): the 'SPT ' header, a GIMK section with
// no records and a label section with no entries (48 bytes, malloc'd; NULL when out of memory). Its entry size follows
// from the magic (docs/placement-files.md, "An empty base").
uint8_t *bdat_gimk_empty(const char magic[4], size_t *n);
void bdat_merge_next_clear(void);

// What this run's merges said about mod id, for its row in the Mods tab: "adds nothing" when it adds nothing to any
// file it is in, else its changes left out, caveats and tables alike ("2 left out, 13/22 tables alike"), per file
// ("common: ...; common_ms: ...") when it has lines in several. 0 when there is nothing to say. *flags: BDAT_TAG_*.
enum { BDAT_TAG_LEFT_OUT = 1, BDAT_TAG_CAVEAT = 2, BDAT_TAG_ADDS_NOTHING = 4 };
int bdat_merge_mod_tag(const char *id, char *out, size_t cap, int *flags);
int bdat_merge_next_mod_tag(const char *id, char *out, size_t cap, int *flags);   // of the merges made for the next start
// The same for what the next start will say: its data tables by the merges made ahead, the files that aren't made ahead
// (the raster, placement files) by this run's.
int bdat_merge_ahead_mod_tag(const char *id, char *out, size_t cap, int *flags);

// The lines of this run's merges (next 0) or of those made for the next start (next 1) that are about mod id, read
// from their report files: values it won or lost by priority, its changes left out, its caveats, and whether it adds
// nothing or is partly alike, each as "<file>: <line>" into out (*kinds: as bdat_merge_status, priority lines 0). The
// count, up to cap. For the Mods tab's details under the mod's row.
int bdat_merge_mod_lines(const char *id, int next, char (*out)[320], int *kinds, int cap);

// The overlaps of this run's merges (the "overlap" lines of their reports): mods by id. Up to cap into out; the count.
typedef struct {
    char lo[65], hi[65];   // the mod with the lower priority and the one above it, whose values are used
    char lo_name[96], hi_name[96];   // their names as the report gives them
    char key[64];          // the game file ("bdat/common.bdat")
    uint32_t table;        // the table's name hash
    char name[48];         // its name, when a JSON table of either mod gives it; "" otherwise
    uint32_t col;          // the column's name hash when every value set differently is in that column; 0 otherwise
    unsigned same, differ; // values both set alike, and set differently
    uint64_t fhi, flo;     // fingerprints of the higher and the lower mod's values there
} BdatOverlap;
int bdat_merge_overlaps(BdatOverlap *out, int cap);
int bdat_merge_next_overlaps(BdatOverlap *out, int cap);   // of the merges made for the next start

// Line i (from 0) of what the merges did this run, for the F1 Mods tab; 0 past the last. *kind: 0 a summary line,
// 1 a change left out, 2 a caveat, 3 a mod that adds nothing (a higher one has all its changes), 4 a mod partly alike.
int bdat_merge_status(int i, char *out, size_t cap, int *kind);
int bdat_merge_next_status(int i, char *out, size_t cap, int *kind);   // of the merges made for the next start

// ---- the world raster (zone/zone0001.atr) and region paint files (docs/region-paint.md)
//
// The raster: a 32-byte header ('zatr', ..., u16 width at +20, u16 height at +22), then one region id byte per 10 m
// cell, row by row. A region mod paints its land with paint files instead of shipping the game's whole raster: JSON,
// {"runs": [[row, col, len, region], ...]}, each run len cells of row from col on, region a number 0..255 or
// "@region:<name>"; next to the raster in the mod's folder (zone/zone0001/<any>.json).

#define BDAT_RASTER_KEY "zone/zone0001.atr"
#define BDAT_RASTER_HEAD 32
#define BDAT_PAINT_MAX (64u << 20)   // the largest paint file read, in bytes
#define BDAT_RASTER_PAINT_MAX 256    // a mod's paint files used per raster, the first in name order

// The region number to paint for mod (its index in the combine's mods), where mods are given numbers (mod ids): for a
// name ("@region:<name>"), the number it was given: 1, or 0 when it has none; for a number (name NULL, *number the
// one the mod's files use, in a paint file or its whole copy), the one it was given, or 0 to keep it. NULL as a whole
// (no mod ids): numbers are painted as they are, and a paint file that names a region is left out.
typedef int (*BdatRegionName)(void *ctx, int mod, const char *name, uint32_t *number);

// A BdatRegionName from the mods' own BdatInput.ids (ctx: the mods array given to bdat_raster_combine): a name is the
// region its mod.json declares, a number the local one of a region it was given another for (the first such entry).
int bdat_raster_names_from_ids(void *ctx, int mod, const char *name, uint32_t *number);

typedef struct {
    uint32_t cells;     // cells painted (a run's cells inside the raster)
    uint32_t outside;   // runs, or parts of runs, past the raster's edge: not painted
} BdatPaintCount;

// Paints one paint file (json, size bytes) onto cells, width x height region bytes row by row. owner (may be NULL):
// per cell the mark of the input that painted it last; a cell another input painted with another region adds one to
// lost[that mark - 1]. names, nctx, mod: for "@region:" values. 1 painted (counts in *count), 0 nothing painted and
// the reason in why (the file isn't a paint file or is over BDAT_PAINT_MAX, a value is out of range, a name has no
// number). For any raster with this cell layout: the world raster, or another with its own size.
int bdat_raster_paint(uint8_t *cells, uint32_t width, uint32_t height, const uint8_t *json, size_t size,
                      BdatRegionName names, void *nctx, int mod, uint16_t *owner, uint16_t mark, uint32_t *lost,
                      BdatPaintCount *count, char *why, size_t cap);

// The layers of mods (highest priority first) on a raster's cells (w x h region bytes, row by row), lowest priority
// first so a higher mod's cell wins: per mod its whole copy's changed cells against base (a world raster's file; NULL:
// a chart, which has no whole copies), then its paint files (its json) in the order of their names without ".json".
// Notes (what: "raster" or "chart") say what each mod painted and what was left out, one line each. Returns how many
// mods' layers were used, or -1 (out of memory, or n past the mods it takes). bdat_raster_combine uses it.
int bdat_raster_layers(uint8_t *cells, uint32_t w, uint32_t h, const BdatInput *base, const BdatInput *mods, int n,
                       BdatRegionName names, void *nctx, const char *what, BdatNote note, void *ctx);

// A far raster's manifest (zone/chart.json, runtime/far_zone.c): {"origin": [x0, z0], "cell": c, "size": [w, h]},
// at most CHART_MANIFEST_MAX bytes, c 1..CHART_CELL_MAX meters, w and h 1..CHART_SIDE_MAX and at most CHART_CELLS_MAX
// cells (one byte each, so the chart stays under 16 MiB). 1 read, 0 not (the reason in why).
#define CHART_MANIFEST_MAX 4096u
#define CHART_CELL_MAX 1000u
#define CHART_SIDE_MAX 16384u
#define CHART_CELLS_MAX (16u << 20)
int bdat_chart_manifest(const uint8_t *json, size_t size, double origin[2], uint32_t *cell, uint32_t *width,
                        uint32_t *height, char *why, size_t cap);

// The world raster of every mod in mods (highest priority first) put on the game's (base): per mod, lowest priority
// first, the cells its whole copy changes (if it has one), then its paint files (the json of its BdatInput, in name
// order), so a higher mod's cell wins. Returns the raster (malloc'd, size in *out_n), or NULL with the reason in why
// when no mod's can be used. Lines as bdat_merge's ("raster: <mod>: N cell(s) painted", "left out: ...").
uint8_t *bdat_raster_combine(const BdatInput *base, const BdatInput *mods, int n, BdatRegionName names, void *nctx,
                             size_t *out_n, BdatNote note, void *ctx, char *why, size_t cap);
