// Mod state: what game-file mods add that must last, in a file of its own beside the game's save, never in it.
//
// The game's save holds a fixed set of flags and marks, and every bit of it already means something to the game. A
// mod that borrowed some (a spare flag, a claimed-reward bit past the game's) would clash with another mod borrowing
// the same, could run out (the claimed-reward block has 320 bits), and would leave traces in the save that the game
// without the mod reads as its own. So mod state lives here instead (docs/mod-state.md):
//
// - Flags: every flag id from MOD_FLAG_FIRST up (but MOD_FLAG_NONE), of any type, belongs to mods. The game's flag
//   test and set (main+0xc96d0, main+0xc94a0; recomp/mod_state.py) ask mod_flag_get / mod_flag_set first; for such an
//   id the value comes from and goes to this state, and the game's flag storage is never read or written for it.
// - Survey rewards: a SEG_ExploreReward row whose flag_index is MOD_REWARD_FIRST or more keeps its claimed mark here
//   (the grant, main+0x561b90, tests and sets it through mod_reward_test / mod_reward_claim).
// - Names, not numbers: each mod says, in mod.json at the top of its folder, which of those ids it uses and what they
//   are called; the state stores (mod id, name) -> value, so the numbers may change between versions of a mod:
//     { "id": "ashen-shoal", "version": "1", "regions": [ { "name": "ashen-reef" }, ... ],
//       "flags":   [ { "name": "discovered/ashen-reef", "type": 1 }, ... ],
//       "rewards": [ { "name": "ashen-reef/5" }, ... ] }
//   An id in the mods' range that no enabled mod declares is kept under the owner "_undeclared".
// - The Collectopedia: its "registered" and "reward paid" flags are 8555 + a collectible row and 8855 + a reward row,
//   ranges that touch, so a mod's rows past the game's (300 collectibles, 115 rewards) get flags here instead
//   (mod_collect_flag, mod_collect_reward_flag), named by the mod's "rows" of ITM_CollectList and collepediareward:
//   "collect/<name>" and "collect-reward/<name>" among its flags.
// - The file: <save>/mods/state-<slot>.json, one per save slot (gamedata01, ..., gamedataa), written into the save's
//   working copy right before each Commit for every slot the game wrote since the last one (fs_host.c), so it is
//   committed, backed up and copied with the save files themselves. It records the save's own time (the game data
//   object, +0x95688); when the game loads a slot, its file is used once the loaded game data holds that same time,
//   so a file left from an older save in that slot is never applied. JSON with keys in a fixed order and a checksum;
//   a file whose checksum fails is not used.
// - A mod that is off keeps its part of the file untouched (its section is copied into every later file), so turning
//   it on again brings its progress back; this holds when mods are switched while the game runs, too. Parts of the
//   file this runtime doesn't know are kept as they are.
// - A save time that changes with no load or save behind it (a New Game) starts an empty state; values the game set
//   after the change began are kept.
// - Leaving a mod's land: the file records the player's region and the last position outside every mod region
//   ("regions" in mod.json). A save made on a mod's land and loaded with that mod off would put the player in the
//   sea or a void; the party is moved to that last position instead.
// - FrontierNav sites of mods ("sites" in mod.json): the game saves a site's state (found, its probe) in its own save
//   data by site number, and a mod's site may have another number in another start (mod-ids.txt lost, another
//   computer's records). So the file records every mod site by mod id and name, with its number and its bytes in that
//   save; a load puts the bytes at the number the site has now (apply_sites), and a number whose recorded site is
//   elsewhere now goes back to "not found": a site never gets another site's state. The game reads its site table once,
//   at start-up, so the sites and their numbers are the ones of the start, whatever mods are switched later.
//
// - For the runtime (mod_state.h, "Runtime values and features"): a mod's mod.json may name features ("features":
//   ["example.extra-rules"]) that runtime code turns on while that mod is enabled, and runtime code keeps
//   numbers of its own per save ("values" in a section): under such a mod's id (dormant with the mod, like its flags),
//   or under a runtime owner that is always read (mod_state_owner).
//
// XCX_MOD_STATE=0 turns it all off (mod ids then reach the game's storage, as without this file).
#include "mod_state.h"
#include "mod_ids.h"
#include "cfg.h"
#include "dispatch.h"
#include "fs.h"
#include "host.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAIN_BASE 0x7000000000ull
#define GAMEDATA_PTR (MAIN_BASE + 0x1DC1408ull)   // the game data object (null until a save is loaded)
#define GD_SAVE_TIME 0x95688u                     // the save's time, Unix seconds (u32)
#define GD_POSITION 0x95560u                      // the party's positions, vec4 16 bytes apart; the first is the player
#define GD_FN_SITES 0x9A204u                      // the FrontierNav sites' states, SITE_BYTES per FnetVeinList row: byte
                                                  // 0 signed, -2 not found, 0 found, above 0 its probe
#define SITE_BYTES 3u
#define SITES_SIZE (SITE_BYTES * (MOD_SITE_LAST + 1))
#define REGION_PTR (MAIN_BASE + 0x1df5968ull)     // the current region: *(this) + 0xb0
#define LEADER_POS (MAIN_BASE + 0x1f97ea0ull)     // a copy of the party leader's position, rewritten every frame
#define STATE_FORMAT 1
#define LOAD_WAIT_MS 60000    // how long a slot the game read may wait for the loaded game data to hold its save time
#define NEW_GAME_MS 2000      // how long a save time must differ, with no save behind it, to count as another save
#define SAMPLE_MS 500         // between samples of the spot outside mod land, and checks of the enabled mods
#define MAX_REGIONS MOD_MANIFEST_REGIONS   // regions per mod in mod.json
#define MAX_FEATURES 8      // features per mod in mod.json
#define MAX_OWNERS 8        // runtime owners (mod_state_owner)

// K_COLLECT / K_COLLECT_REWARD: a mod's ITM_CollectList / collepediareward row (Decl.id = the row), whose
// Collectopedia flag is kept here under the owner's flags (mod_collect_flag)
enum { K_FLAG, K_REWARD, K_VALUE, K_COLLECT, K_COLLECT_REWARD };
#define TABLE_COLLECT 0xF18610CAu          // ITM_CollectList (murmur3 of the name)
#define TABLE_COLLECT_REWARD 0x8EDE4A54u   // collepediareward
typedef struct { char owner[64], name[96]; uint8_t kind; uint32_t type, id; } Decl;   // a mod.json entry
typedef struct {
    char id[64], version[32], features[MAX_FEATURES][64];
    uint32_t regions[MAX_REGIONS];
    int nregions, nfeatures;
} Mod;
typedef struct { char owner[64], name[96]; uint32_t value, gen; uint8_t runtime; } Value;   // runtime: a K_VALUE
typedef struct { char owner[64]; char *raw; } Raw;                                    // a section kept as it is

// A mod's FrontierNav site: its number, and (in a save's records) its bytes in that save
typedef struct { char owner[64], name[96]; uint32_t number; uint8_t state[SITE_BYTES]; } Site;

static PlatMutex lock = PLAT_MUTEX_INIT;
static int off = -1, ready;
static Mod *mods;
static int nmods, capmods;
static Decl *decls;
static int ndecls, capdecls;
static Value *vals;
static int nvals, capvals;
static Raw *raws;               // sections of mods that are off, and parts this runtime doesn't know (owner "")
static int nraws, capraws;
static Site *sites;             // the mods' sites in the game's site table: those of the start (sites_known)
static int nsites, capsites, sites_known;
static Site *site_recs;         // the sites the loaded state records, of mods that are off too
static int nsite_recs, capsite_recs;
static uint8_t sites_loaded[SITES_SIZE];        // the site states as the load brought them, before apply_sites
static uint32_t sites_loaded_time;              // the save time of that save
static int sites_moved;         // apply_sites changed them: again when the game loads the same save once more
static char *enabled_list;      // romfs-enabled.txt as the mods were last read from it
static uint32_t manifests_ids;  // mod_ids_generation() when they were read (their numbers)
static uint32_t stamp;          // the save time the state belongs to
static uint32_t gen;            // bumped when the state may be replaced; values set later survive the replacement
static int have_player;
static uint32_t player_region;
static char player_owner[64];
static float last_outside[3];
static int have_outside;
static char written[8][MOD_STATE_SLOT_MAX];     // slots written since the last Commit
static int nwritten;
static char pending[MOD_STATE_SLOT_MAX];        // a slot the game read whose state waits for the game data to hold its save time
static int pending_known;       // its file was read: pending_want = its save time (0: no usable file)
static uint32_t list_gen;       // romfs_mods_generation() the enabled mods were last read at
static uint32_t pending_want;
// The slots read at the title (it reads them all, often within a frame): the one the game then holds need not be the
// last. They stay until LOAD_WAIT_MS after the title, or a read in the world.
static struct { char name[MOD_STATE_SLOT_MAX]; int known; uint32_t want; } listed[16];
static int nlisted;
static uint64_t listed_until;   // plat_now_ms until which they may still load
static uint32_t listed_world;   // the world load they were read for (stamp_world_now() then)
static uint64_t load_until;     // plat_now_ms until which a slot the game read may still load (load_gen: its generation)
static uint32_t load_gen;
static uint64_t differ_since;   // plat_now_ms at which the game data's save time began to differ from stamp (0: equal)
static uint64_t next_sample;
static uint32_t differ_gen;
static int held;                // the state is the one of the save the game holds
static int pending_title;       // the slot was read at the title screen (a load), not in the world (the save screen)
static uint32_t sites_world;    // romfs_mods_world_loads() while reapply_sites may move the sites again (arm_sites)
static uint32_t applied_world;  // the world load a slot's state was last applied for (stamp_world_now() then)
static uint32_t stamp_world;    // the world load stamp belongs to (stamp_world_now() when it was taken)
static int differ_title;        // the game data's save time left the stamp at the title: another save, not a fast travel
static int was_title;           // the last update was at the title
// The slot read last, what became of it, and the stamp when it was read: the save a Load from the in-game menu loads
static char last_read[MOD_STATE_SLOT_MAX];
static enum { READ_WAITING, READ_NO_FILE, READ_APPLIED, READ_HELD } read_outcome;
static uint32_t read_stamp;
static int force_apply;         // apply the pending slot even when it is the save held (the menu loads it again)
static int sample_outside;      // the last sample was outside mod land, at sample_pos
static float sample_pos[3];
static char save_dir[1100];
static char runtime_owners[MAX_OWNERS][64];   // mod_state_owner: sections always read, whatever mods are on
static int nruntime_owners;
static uint32_t loads;          // bumped whenever the state is replaced (mod_state_loads)
static uint32_t switches;       // bumped when the enabled mods change (mod_state_switches)
static _Thread_local uint32_t cur_reward;   // the mod reward row this thread's grant tested last (0: a game row)

static int enabled(void) {
    int o = __atomic_load_n(&off, __ATOMIC_RELAXED);
    if (o < 0) {
        const char *v = cfg_get("XCX_MOD_STATE");
        o = v && !strcmp(v, "0");
        __atomic_store_n(&off, o, __ATOMIC_RELAXED);
    }
    return !o;
}

// The world load a stamp taken now belongs to: the current one in the world; at the title, the one about to load. The
// game puts the newest save's data in place by itself at start-up, before it has read the title's files (scene 0): that
// is the first world load, the one Continue makes.
static uint32_t stamp_world_now(void) {
    uint32_t s = romfs_mods_scene();
    return s ? (s >> 1) + (s & 1) : 1;
}

// In the world the stamp belongs to, with no title screen since. (Scene 0 for good: the game's files are not followed.)
static int same_world(void) {
    uint32_t s = romfs_mods_scene();
    return s ? s == stamp_world * 2 : stamp_world == 1;
}

static void *grow(void *p, int *cap, int need, size_t size) {
    if (need <= *cap) return p;
    int c = *cap ? *cap * 2 : 16;
    while (c < need) c *= 2;
    void *q = realloc(p, (size_t)c * size);
    if (!q) rt_fatal("mod state: out of memory");
    *cap = c;
    return q;
}

// ---- a small JSON reader (what mod.json and our own files hold)
#define JSON_DEPTH 32   // nesting the reader follows; deeper is a format error (no stack overflow on hostile files)
typedef struct { const char *p, *end; int bad, depth; } J;
static void jws(J *j) {
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\n' || *j->p == '\r' || *j->p == '\t')) j->p++;
}
static int jlit(J *j, char ch) {
    jws(j);
    if (j->p < j->end && *j->p == ch) { j->p++; return 1; }
    return 0;
}
// A string: [*s, *s + *n) are its raw bytes (escapes as written: names are compared as written).
static int jstr(J *j, const char **s, int *n) {
    jws(j);
    if (j->p >= j->end || *j->p != '"') return j->bad = 1, 0;
    const char *b = ++j->p;
    while (j->p < j->end && *j->p != '"') j->p += *j->p == '\\' && j->p + 1 < j->end ? 2 : 1;
    if (j->p >= j->end) return j->bad = 1, 0;
    *s = b, *n = (int)(j->p - b);
    j->p++;
    return 1;
}
static void jskip(J *j);
static void jskip_body(J *j, char close) {
    if (++j->depth > JSON_DEPTH) { j->bad = 1; return; }
    if (jlit(j, close)) { j->depth--; return; }
    do {
        if (close == '}') {
            const char *s; int n;
            if (!jstr(j, &s, &n) || !jlit(j, ':')) { j->bad = 1; return; }
        }
        jskip(j);
    } while (!j->bad && jlit(j, ','));
    if (!jlit(j, close)) j->bad = 1;
    j->depth--;
}
static void jskip(J *j) {
    jws(j);
    if (j->p >= j->end) { j->bad = 1; return; }
    char ch = *j->p;
    if (ch == '"') { const char *s; int n; jstr(j, &s, &n); }
    else if (ch == '{') { j->p++; jskip_body(j, '}'); }
    else if (ch == '[') { j->p++; jskip_body(j, ']'); }
    else {
        const char *b = j->p;
        while (j->p < j->end && !strchr(",}] \n\r\t", *j->p)) j->p++;
        if (j->p == b) j->bad = 1;
    }
}
// A whole number from 0 to 0xffffffff (all ours are); anything else is a format error.
static uint32_t jnum(J *j) {
    jws(j);
    uint64_t v = 0;
    const char *b = j->p;
    while (j->p < j->end && *j->p >= '0' && *j->p <= '9' && v <= 0xffffffffull) v = v * 10 + (uint64_t)(*j->p++ - '0');
    if (j->p == b || v > 0xffffffffull || (j->p < j->end && strchr(".eE-+", *j->p))) { j->bad = 1; return 0; }
    return (uint32_t)v;
}
// A float as written by putf("%.3f").
static float jfloat(J *j) {
    jws(j);
    char buf[48];
    int n = 0;
    while (j->p < j->end && n < 47 && strchr("+-0123456789.eE", *j->p)) buf[n++] = *j->p++;
    buf[n] = 0;
    char *e;
    double v = strtod(buf, &e);
    if (!n || *e) j->bad = 1;
    return (float)v;
}
// Copies a string's bytes; 0 (and the copy cut) when it doesn't fit.
static int jcopy(char *out, size_t cap, const char *s, int n) {
    int fits = n < (int)cap;
    if (!fits) n = (int)cap - 1;
    memcpy(out, s, (size_t)n);
    out[n] = 0;
    return fits;
}
// A name or id the file can hold as written: no control characters, quotes or backslashes (UTF-8 is fine), not empty.
static int plain(const char *s, int n) {
    if (n <= 0) return 0;
    for (int i = 0; i < n; i++)
        if ((unsigned char)s[i] < 0x20 || s[i] == '"' || s[i] == '\\' || s[i] == 0x7f) return 0;
    return 1;
}
// A mod id: the rule of the mods folder's ids (runtime/romfs_mods.c): lower case letters, digits, '.', '_', '-'.
static int mod_id_ok(const char *s, int n) {
    if (n <= 0 || n > 63 || s[0] < 'a' || s[0] > 'z') return 0;
    for (int i = 0; i < n; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || (s[i] && strchr("._-", s[i])))) return 0;
    return 1;
}
static int jeq(const char *s, int n, const char *lit) { return (int)strlen(lit) == n && !memcmp(s, lit, (size_t)n); }
// Iterates an object's members: call with j->p just after '{'; *key/*kn is set, j->p at the value. 0 at the end.
static int jmember(J *j, int *first, const char **key, int *kn) {
    if (*first) {
        *first = 0;
        if (jlit(j, '}')) return 0;
    } else if (!jlit(j, ',')) {
        if (!jlit(j, '}')) j->bad = 1;
        return 0;
    }
    if (jstr(j, key, kn) && jlit(j, ':')) return 1;
    j->bad = 1;   // a member that is not "key": (a missing colon, a key that is no string) is not JSON
    return 0;
}

// ---- writing JSON
typedef struct { char *b; size_t n, cap; } Out;
static void put(Out *o, const char *s, size_t n) {
    if (o->n + n + 1 > o->cap) {
        o->cap = (o->n + n + 1) * 2 + 1024;
        o->b = realloc(o->b, o->cap);
        if (!o->b) rt_fatal("mod state: out of memory");
    }
    memcpy(o->b + o->n, s, n);
    o->n += n;
    o->b[o->n] = 0;
}
static void puts_(Out *o, const char *s) { put(o, s, strlen(s)); }
static void putf(Out *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void putf(Out *o, const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0) put(o, buf, (size_t)(n < (int)sizeof buf ? n : (int)sizeof buf - 1));
}
// Names and ids hold no quote, backslash or control character (plain, mod_id_ok), so they are written as they are.
static void put_str(Out *o, const char *s) {
    puts_(o, "\"");
    puts_(o, s);
    puts_(o, "\"");
}
static uint64_t fnv64(const char *s, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; i++) h = (h ^ (uint8_t)s[i]) * 0x100000001b3ull;
    return h;
}
static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

// ---- mods and what they declare
static const Mod *mod_on(const char *id) {
    for (int i = 0; i < nmods; i++)
        if (!strcmp(mods[i].id, id)) return &mods[i];
    return NULL;
}
static int runtime_owner(const char *id) {
    for (int i = 0; i < nruntime_owners; i++)
        if (!strcmp(runtime_owners[i], id)) return 1;
    return 0;
}
// An owner whose section is read as values: an enabled mod, or a runtime owner.
static int owner_on(const char *id) { return mod_on(id) || runtime_owner(id); }
static const Decl *decl_of(uint8_t kind, uint32_t type, uint32_t id) {
    for (int i = 0; i < ndecls; i++)
        if (decls[i].kind == kind && decls[i].id == id && (kind == K_REWARD || decls[i].type == type)) return &decls[i];
    return NULL;
}

// ---- mod.json: what a mod declares (docs/mod-state.md, docs/mod-ids.md); the one reader of that file
//   { "id": "ashen-shoal", "version": "2",
//     "regions": [ { "name": "ashen-reef", "set": "ashen" }, { "name": "old-harbor", "game": 20 }, ... ],
//     "flags":   [ { "name": "discovered/ashen-reef", "type": 1 }, ... ],
//     "rewards": [ { "name": "ashen-reef/5" }, ... ],
//     "rows":    [ { "table": "FLD_NameCondition", "name": "cond/ashen-reef" }, ... ],
//     "sites":   [ { "name": "fn/ashen-shoal" }, ... ] }                          (FrontierNav sites)
//   Every number is handed out, and the row the mod's tables add for a name says "$name" (docs/mod-ids.md). "game" is
//   the number of a game region (under 24) the mod takes; "set" names the region set its field objects are in. The
//   numbers older files gave ("id", "index", "refs", a bare number for a region) are still read, for the line that
//   says what to write instead: the first of them is kept in ModManifest.numbered, and the mod loader leaves such a
//   mod out (runtime/mod_strict.c).

// The first number the file gives something the mod adds.
static void numbered(ModManifest *m, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void numbered(ModManifest *m, const char *fmt, ...) {
    if (m->numbered[0]) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m->numbered, sizeof m->numbered, fmt, ap);
    va_end(ap);
}

// A log line about the file being read, unless this is only a look (mod_manifest_look).
static void say(const ModManifest *m, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void say(const ModManifest *m, const char *fmt, ...) {
    if (m->quiet) return;
    char line[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    rt_log("%s", line);
}

static int add_decl(ModManifest *m, int *cap, const ModIdDecl *d, const char *folder) {
    if (m->n >= MOD_ID_DECLS) {   // past the cap: said once (m->n one over it; mod_manifest_read puts it back)
        if (m->n == MOD_ID_DECLS)
            say(m, "mods: %s/mod.json: %s \"%s\" and every later entry left out (%d entries at most)", folder,
                   bdat_id_kind_name(d->kind), d->name, MOD_ID_DECLS);
        m->n = MOD_ID_DECLS + 1;
        return 1;
    }
    for (int i = 0; i < m->n; i++)
        if (m->decls[i].kind == d->kind && m->decls[i].table == d->table && d->has_local && m->decls[i].has_local &&
            m->decls[i].local == d->local) {
            // one number of its files for two names: the second would move it, and every use of it with it
            say(m, "mods: %s/mod.json: %s \"%s\" left out: its number %u is \"%s\"'s too", folder,
                   bdat_id_kind_name(d->kind), d->name, d->local, m->decls[i].name);
            return 1;
        }
    for (int i = 0; i < m->n; i++)
        if (m->decls[i].kind == d->kind && !strcmp(m->decls[i].name, d->name)) {   // a row's in any table: '@row:'
            say(m, "mods: %s/mod.json: a second %s \"%s\" left out", folder, bdat_id_kind_name(d->kind), d->name);
            return 1;
        }
    m->decls = grow(m->decls, cap, m->n + 1, sizeof *m->decls);
    m->decls[m->n++] = *d;
    return 1;
}

// A region's place in the lists (its "after"/"before") and its set, kept for every region the manifest keeps, in mod.json
// order.
static void add_place(ModManifest *m, const char *name, const char *spot, int before, const char *set,
                      uint32_t fixed) {
    if (m->nplaces >= MOD_MANIFEST_REGIONS) return;   // the regions themselves are capped at the same count
    if (!m->places && !(m->places = malloc(MOD_MANIFEST_REGIONS * sizeof *m->places))) return;
    ModIdPlace *p = &m->places[m->nplaces++];
    snprintf(p->name, sizeof p->name, "%s", name);
    snprintf(p->spot, sizeof p->spot, "%s", spot);
    snprintf(p->set, sizeof p->set, "%s", set);
    p->fixed = fixed;
    p->before = (uint8_t)before;
}

// The region set a region names (its "set"), as a name to hand a number out to: once for the regions that share it.
static void add_set(ModManifest *m, int *cap, const char *set, const char *folder) {
    if (!set[0]) return;
    ModIdDecl d;
    memset(&d, 0, sizeof d);
    d.kind = BDAT_ID_SET;
    snprintf(d.name, sizeof d.name, "%s", set);
    for (int i = 0; i < m->n && i < MOD_ID_DECLS; i++)
        if (m->decls[i].kind == BDAT_ID_SET && !strcmp(m->decls[i].name, set)) return;
    add_decl(m, cap, &d, folder);
}

void mod_manifest_free(ModManifest *m) {
    free(m->decls);
    m->decls = NULL;
    m->n = 0;
    free(m->places);
    m->places = NULL;
    m->nplaces = 0;
}

static int manifest_read(const char *folder, ModManifest *m, int quiet) {
    char path[1300];
    memset(m, 0, sizeof *m);
    m->quiet = quiet;
    if (snprintf(path, sizeof path, "%s/%s/mod.json", romfs_mods_dir(), folder) >= (int)sizeof path) return 0;
    uint64_t size = 0;
    uint8_t *text = plat_file_read(path, &size);
    if (!text) return 0;   // a mod without mod.json: nothing of its own in the mod state
    snprintf(m->id, sizeof m->id, "%s", folder);
    int folder_long = strlen(folder) >= sizeof m->id, renamed = 0;   // romfs_mods.c allows one byte more
    J j = {(const char *)text, (const char *)text + size, 0, 0};
    const char *k, *s; int kn, n, first = 1, long_name = 0, bad_name = 0, cap = 0, nregions = 0;
    if (!jlit(&j, '{')) j.bad = 1;
    while (!j.bad && jmember(&j, &first, &k, &kn)) {
        int kind = jeq(k, kn, "regions") ? BDAT_ID_REGION : jeq(k, kn, "flags") ? BDAT_ID_FLAG
                 : jeq(k, kn, "rewards") ? BDAT_ID_REWARD : jeq(k, kn, "rows") ? BDAT_ID_ROW
                 : jeq(k, kn, "sites") ? BDAT_ID_SITE : -1;
        if (jeq(k, kn, "id") && jstr(&j, &s, &n)) {
            renamed = 1;
            bad_name |= !mod_id_ok(s, n);
            long_name |= !jcopy(m->id, sizeof m->id, s, n);
        } else if (jeq(k, kn, "version") && jstr(&j, &s, &n)) {
            bad_name |= n && !plain(s, n);
            long_name |= !jcopy(m->version, sizeof m->version, s, n);
        } else if (jeq(k, kn, "features") && jlit(&j, '[')) {
            if (jlit(&j, ']')) continue;
            do {
                if (!jstr(&j, &s, &n)) break;
                bad_name |= !mod_id_ok(s, n);
                if (m->nfeatures < MOD_MANIFEST_FEATURES)
                    long_name |= !jcopy(m->features[m->nfeatures++], sizeof m->features[0], s, n);
                else say(m, "mods: %s/mod.json: a feature left out (%d features at most)", folder, MOD_MANIFEST_FEATURES);
            } while (!j.bad && jlit(&j, ','));
            if (!j.bad && !jlit(&j, ']')) j.bad = 1;
        } else if (jeq(k, kn, "all_or_nothing")) {
            jws(&j);
            if (j.end - j.p >= 4 && !memcmp(j.p, "true", 4)) m->all_or_nothing = 1, j.p += 4;
            else if (j.end - j.p >= 5 && !memcmp(j.p, "false", 5)) m->all_or_nothing = 0, j.p += 5;
            else m->all_or_nothing = -1, jskip(&j);   // neither: runtime/mod_whole.c leaves the mod out, and the
                                                      // file's other keys are still read
        } else if (jeq(k, kn, "game_versions")) {
            // a list of "<major>.<minor>.<patch>" strings; anything else is kept as -1 (runtime/mod_whole.c then
            // leaves the mod out), never read as "any version"
            jws(&j);
            const char *at = j.p;
            int ok = jlit(&j, '[');
            m->ngame_versions = 0;
            if (ok && !jlit(&j, ']')) {
                do {
                    if (!jstr(&j, &s, &n) || n < 5 || n >= (int)sizeof m->game_versions[0] ||
                        m->ngame_versions >= MOD_MANIFEST_VERSIONS) {
                        ok = 0;
                        break;
                    }
                    for (int i = 0; i < n && ok; i++) ok = (s[i] >= '0' && s[i] <= '9') || s[i] == '.';
                    if (ok) jcopy(m->game_versions[m->ngame_versions++], sizeof m->game_versions[0], s, n);
                } while (ok && jlit(&j, ','));
                if (ok && !jlit(&j, ']')) ok = 0;
            }
            if (!ok) {
                m->ngame_versions = -1;
                j.bad = 0;
                j.p = at;
                jskip(&j);   // the value as a whole, so the file's other keys are still read
            }
        } else if (kind >= 0 && jlit(&j, '[')) {
            if (jlit(&j, ']')) continue;
            do {
                ModIdDecl d;
                memset(&d, 0, sizeof d);
                d.kind = (uint8_t)kind;
                char spot[MOD_ID_SPOT] = "", set[MOD_ID_NAME] = "";   // a region's "after"/"before", "set" (add_place)
                int spot_before = 0;
                int has_table = 0, game = 0;
                const char *key = NULL;   // the number it gives: "id", "index" or "refs"
                jws(&j);
                if (kind == BDAT_ID_REGION && j.p < j.end && *j.p != '{') {   // an old file: the region's number only
                    d.local = jnum(&j);
                    d.has_local = 1;
                    snprintf(d.name, sizeof d.name, "#%u", d.local);
                    if (d.local < 24) numbered(m, "region %u has no name; write {\"name\": \"<name>\", \"game\": %u}", d.local,
                                               d.local);
                    else numbered(m, "region %u has a number and no name; write {\"name\": \"<name>\"}", d.local);
                } else {
                    const char *k2; int kn2, f2 = 1;
                    if (!jlit(&j, '{')) { j.bad = 1; break; }
                    while (!j.bad && jmember(&j, &f2, &k2, &kn2)) {
                        if (jeq(k2, kn2, "name") && jstr(&j, &s, &n)) {
                            bad_name |= !plain(s, n) || s[0] == ' ' || s[n - 1] == ' ';   // the records file's rule
                            long_name |= !jcopy(d.name, sizeof d.name, s, n);
                        } else if (kind == BDAT_ID_REGION && (jeq(k2, kn2, "after") || jeq(k2, kn2, "before"))) {
                            // its neighbor in the panels' lists (runtime/region_order.c): a game region's key, a
                            // region of this mod by name, or "<mod id>/<name>"; the last of after/before counts. Only
                            // a hint for the lists: a value that can't be one is left out with a log line, and the
                            // rest of the file is read as usual
                            int is_before = jeq(k2, kn2, "before"), ok = 0;
                            jws(&j);
                            if (j.p < j.end && *j.p == '"') {
                                // "" says no neighbor (the region goes at the end)
                                ok = jstr(&j, &s, &n) && (!n || (plain(s, n) && s[0] != ' ' && s[n - 1] != ' ' &&
                                                                 n < (int)sizeof spot));
                                if (ok) {
                                    jcopy(spot, sizeof spot, s, n);
                                    spot_before = is_before;
                                }
                            } else {
                                jskip(&j);   // a number, null, an object: not a name
                            }
                            if (!ok && !j.bad)
                                say(m, "mods: %s/mod.json: a region's \"%s\" left out: not a name (a string of at "
                                       "most %d bytes without quotes, backslashes or spaces at its ends)", folder,
                                       is_before ? "before" : "after", MOD_ID_SPOT - 1);
                        } else if (kind == BDAT_ID_REGION && jeq(k2, kn2, "set")) {
                            // the region set of the mod's own its field objects are in (docs/regions.md, "Region
                            // sets"). The name is a folder's too (romfs/gimmick/@<set>/), so it is held to the mod
                            // ids' letters and ends in no dot (Windows drops it); any other value is left out with
                            // a log line, the region kept
                            jws(&j);
                            int ok = 0;
                            if (j.p < j.end && *j.p == '"') ok = jstr(&j, &s, &n) && mod_id_ok(s, n) && s[n - 1] != '.';
                            else jskip(&j);
                            if (ok) jcopy(set, sizeof set, s, n);
                            else if (!j.bad)
                                say(m, "mods: %s/mod.json: a region's \"set\" left out: not a set's name (lower case "
                                    "letters, digits, '.', '_' and '-', a letter first, no '.' last, at most 63)", folder);
                        } else if (kind == BDAT_ID_FLAG && jeq(k2, kn2, "type")) {
                            d.type = jnum(&j);
                        } else if (jeq(k2, kn2, kind == BDAT_ID_REWARD ? "index" : "id")) {
                            d.local = jnum(&j);
                            d.has_local = 1;
                            key = kind == BDAT_ID_REWARD ? "index" : "id";
                        } else if (kind == BDAT_ID_REGION && jeq(k2, kn2, "game")) {
                            d.local = jnum(&j);
                            d.has_local = game = 1;
                        } else if (kind == BDAT_ID_ROW && jeq(k2, kn2, "table") && jstr(&j, &s, &n)) {
                            bad_name |= !plain(s, n);
                            d.table = bdat_merge_name_hash(s, (size_t)n);
                            has_table = 1;
                            // a region's or a site's row is its number: those tables' rows are "regions" and "sites"
                            if (d.table == BDAT_FIELD_NAMES || d.table == BDAT_VEIN) has_table = -1;
                        } else if (kind == BDAT_ID_ROW && jeq(k2, kn2, "refs") && jlit(&j, '[')) {
                            if (!key) key = "refs";
                            if (jlit(&j, ']')) continue;
                            do {
                                if (!jstr(&j, &s, &n)) break;
                                const char *dot = NULL;
                                for (int c = 0; c < n; c++)
                                    if (s[c] == '.') dot = s + c;
                                if (!dot || dot == s || dot == s + n - 1 || d.nrefs == MOD_ID_REFS) {
                                    say(m, "mods: %s/mod.json: row ref \"%.*s\" left out (Table.column, at most %d)",
                                           folder, n, s, MOD_ID_REFS);
                                    continue;
                                }
                                d.refs[2 * d.nrefs] = bdat_merge_name_hash(s, (size_t)(dot - s));
                                d.refs[2 * d.nrefs + 1] = bdat_merge_name_hash(dot + 1, (size_t)(s + n - dot - 1));
                                d.nrefs++;
                            } while (!j.bad && jlit(&j, ','));
                            if (!j.bad && !jlit(&j, ']')) j.bad = 1;
                        } else {
                            jskip(&j);
                        }
                    }
                }
                if (j.bad) break;
                if (key && kind == BDAT_ID_REGION && d.local < 24)
                    numbered(m, "region \"%s\": write \"game\": %u instead of \"id\" to take over a game region", d.name,
                             d.local);
                else if (key)
                    numbered(m, "%s \"%s\": leave \"%s\" out, its name is enough", bdat_id_kind_name(kind), d.name, key);
                if (game && d.local >= 24) {
                    say(m, "mods: %s/mod.json: region \"%s\" left out: \"game\" is the number of a game region, 0 to 23",
                           folder, d.name);
                    continue;
                }
                // a region's, a site's and a row's id, when it has one, is where they are in the mod's own files (its
                // region row, the raster's bytes, its site's row, its row), moved to the number handed out. Without
                // one, its row in the mod's tables says "$name" (docs/mod-ids.md, "Names in place of numbers")
                if (has_table < 0) {
                    say(m, "mods: %s/mod.json: row \"%s\" left out: FLD_FieldNameList and FnetVeinList rows are "
                           "declared as regions and sites", folder, d.name);
                    continue;
                }
                if (!d.name[0] || (kind == BDAT_ID_ROW && !has_table)) {
                    say(m, "mods: %s/mod.json: a %s left out: no name%s", folder, bdat_id_kind_name(kind),
                           kind == BDAT_ID_ROW ? " or table" : "");
                    continue;
                }
                if (kind == BDAT_ID_REGION && d.has_local && d.local < 24) {
                    // a row of the game's region list without a hexagon table (docs/regions.md): the mod's as it is
                    if (m->nfixed + nregions < MAX_REGIONS) {
                        m->fixed[m->nfixed++] = d.local;
                        add_place(m, d.name, spot, spot_before, set, d.local);
                        add_set(m, &cap, set, folder);
                    } else say(m, "mods: %s/mod.json: region %u left out (%d regions at most)", folder, d.local,
                                MAX_REGIONS);
                    continue;
                }
                if (d.has_local && kind != BDAT_ID_ROW &&
                    (kind == BDAT_ID_REGION ? d.local > 255
                     : kind == BDAT_ID_SITE ? d.local < MOD_SITE_FIRST || d.local > MOD_SITE_LOCAL_LAST
                     : kind == BDAT_ID_FLAG ? !MOD_IS_FLAG(d.local) : d.local < MOD_REWARD_FIRST || d.local > 0xffff)) {
                    // a number of the game's (or none at all): moving it would rewrite the game's own values
                    say(m, "mods: %s/mod.json: %s \"%s\" (%u) left out: a number outside the mods' range", folder,
                           bdat_id_kind_name(kind), d.name, d.local);
                    continue;
                }
                if (kind == BDAT_ID_REGION && m->nfixed + nregions >= MAX_REGIONS) {
                    say(m, "mods: %s/mod.json: region \"%s\" left out (%d regions at most)", folder, d.name, MAX_REGIONS);
                    continue;
                }
                nregions += kind == BDAT_ID_REGION;
                int had = m->n;
                add_decl(m, &cap, &d, folder);
                if (kind == BDAT_ID_REGION && m->n == had + 1 && m->n <= MOD_ID_DECLS) {
                    add_place(m, d.name, spot, spot_before, set, UINT32_MAX);
                    add_set(m, &cap, set, folder);
                }
            } while (!j.bad && jlit(&j, ','));
            if (!j.bad && !jlit(&j, ']')) j.bad = 1;
        } else {
            jskip(&j);
        }
    }
    free(text);
    if (m->n > MOD_ID_DECLS) m->n = MOD_ID_DECLS;
    long_name |= folder_long && !renamed;   // its id cut short: only when mod.json's "id" names it otherwise
    if (j.bad || long_name || bad_name) {
        say(m, "mods: %s/mod.json: %s; the mod's saved state is kept but not used", folder,
               j.bad ? "not readable as JSON" : long_name ? "a name or id is longer than the mod state keeps"
                     : "an id that is not lower case letters, digits, '.', '_' or '-', or a name with a quote, "
                       "backslash or control character");
        mod_manifest_free(m);
        return -1;
    }
    return 1;
}
int mod_manifest_read(const char *folder, ModManifest *m) { return manifest_read(folder, m, 0); }
int mod_manifest_look(const char *folder, ModManifest *m) { return manifest_read(folder, m, 1); }

// Region e of mod id was given number num: the discovery flag the region gets when its region row names none (type 1,
// 0xFE00 + num: runtime/regions.c region_flag) is the mod's "discovered/<region>", as if its mod.json declared it. The
// region keeps it under another number, and the next region given this number doesn't start found. A flag the mod
// declares by that name is this one too: they share the value (docs/mod-state.md says so).
static void region_found_flag(const char *id, const ModIdDecl *e, uint32_t num) {
    Decl d = {{0}, {0}, K_FLAG, 1, MOD_REGION_FOUND(num)};
    snprintf(d.owner, sizeof d.owner, "%s", id);
    if (snprintf(d.name, sizeof d.name, "discovered/%s", e->name) >= (int)sizeof d.name) {
        rt_log("mods: %s's region \"%s\": its name is too long for its discovery flag's name; a flag its row doesn't "
               "name is kept by number under _undeclared", id, e->name);
        return;
    }
    decls = grow(decls, &capdecls, ndecls + 1, sizeof *decls);
    decls[ndecls++] = d;
}

static void read_manifest(const char *folder) {
    ModManifest mf;
    if (mod_manifest_read(folder, &mf) != 1) return;
    Mod m;
    memset(&m, 0, sizeof m);
    snprintf(m.id, sizeof m.id, "%s", mf.id);
    snprintf(m.version, sizeof m.version, "%s", mf.version);
    if (mod_on(m.id)) {
        rt_log("mods: %s/mod.json: id %s is another enabled mod's; this one's state is left out", folder, m.id);
        mod_manifest_free(&mf);
        return;
    }
    for (int i = 0; i < mf.nfeatures && m.nfeatures < MAX_FEATURES; i++)
        snprintf(m.features[m.nfeatures++], sizeof m.features[0], "%s", mf.features[i]);
    int before = ndecls, found = 0;
    for (int i = 0; i < mf.nfixed && m.nregions < MAX_REGIONS; i++) m.regions[m.nregions++] = mf.fixed[i];
    // the numbers the hand-out gave (runtime/mod_ids.c): every number here is the mod's own
    for (int i = 0; i < mf.n; i++) {
        const ModIdDecl *e = &mf.decls[i];
        uint32_t num;
        if (e->kind == BDAT_ID_ROW && (e->table == TABLE_COLLECT || e->table == TABLE_COLLECT_REWARD)) {
            // a collectible or a Collectopedia reward of the mod's: its flag lives here, by the row's name
            int reward = e->table == TABLE_COLLECT_REWARD;
            if (!mod_ids_number(m.id, BDAT_ID_ROW, e->name, &num)) {
                // a row named without an id waits for the merge of its table (mod_ids_rows_end), which reads the
                // manifests again once it has its number
                if (!e->has_local) continue;
                rt_log("mods: %s's row \"%s\" was given no number: its Collectopedia marks are kept by number under "
                       "_undeclared", m.id, e->name);
                continue;
            }
            // a game row keeps the game's flags; row numbers are 16-bit, so the second test only guards the id's room
            if (num <= (reward ? MOD_COLLECT_GAME_REWARDS : MOD_COLLECT_GAME_ROWS) || num > 0xffff) continue;
            Decl d = {{0}, {0}, (uint8_t)(reward ? K_COLLECT_REWARD : K_COLLECT), 0, num};
            snprintf(d.owner, sizeof d.owner, "%s", m.id);
            if (snprintf(d.name, sizeof d.name, "%s/%s", reward ? "collect-reward" : "collect", e->name) >=
                (int)sizeof d.name) {
                rt_log("mods: %s's row \"%s\": its name is too long for its Collectopedia marks' names; they are "
                       "kept by number under _undeclared", m.id, e->name);
                continue;
            }
            decls = grow(decls, &capdecls, ndecls + 1, sizeof *decls);
            decls[ndecls++] = d;
            continue;
        }
        if (e->kind == BDAT_ID_SITE) {
            if (sites_known || !mod_ids_number(m.id, BDAT_ID_SITE, e->name, &num) || num < MOD_SITE_FIRST ||
                num > MOD_SITE_LAST) continue;
            Site st = {{0}, {0}, num, {0}};
            snprintf(st.owner, sizeof st.owner, "%s", m.id);
            snprintf(st.name, sizeof st.name, "%s", e->name);
            sites = grow(sites, &capsites, nsites + 1, sizeof *sites);
            sites[nsites++] = st;
            continue;
        }
        if (e->kind == BDAT_ID_ROW || e->kind == BDAT_ID_SET) continue;   // in no save (rows: the merge's alone)
        if (e->kind != BDAT_ID_REGION &&
            (!strncmp(e->name, "collect/", 8) || !strncmp(e->name, "collect-reward/", 15))) {
            // the names of the Collectopedia marks of the mod's rows (above): a flag or reward of that name would share
            // their stored value
            rt_log("mods: %s's %s \"%s\" is not kept by its name (names starting with collect/ and collect-reward/ "
                   "are the Collectopedia marks' own): its values are kept by number under _undeclared", m.id,
                   bdat_id_kind_name(e->kind), e->name);
            continue;
        }
        if (e->kind == BDAT_ID_REWARD && !strncmp(e->name, "discovered/", 11)) {
            // a region's discovery flag (region_found_flag) would share its stored value: claimed once the region is found
            rt_log("mods: %s's reward \"%s\" is not kept by its name (names starting with discovered/ are the regions' "
                   "discovery flags' own): its mark is kept by number under _undeclared", m.id, e->name);
            continue;
        }
        if (!mod_ids_number(m.id, e->kind, e->name, &num)) {
            rt_log("mods: %s's %s \"%s\" left out: it was given no number", m.id, bdat_id_kind_name(e->kind), e->name);
            continue;
        }
        if (e->kind == BDAT_ID_REGION) {
            if (m.nregions < MAX_REGIONS) m.regions[m.nregions++] = num;
            int n = ndecls;
            region_found_flag(m.id, e, num);
            found += ndecls - n;
            continue;
        }
        Decl d = {{0}, {0}, (uint8_t)(e->kind == BDAT_ID_REWARD ? K_REWARD : K_FLAG), e->type, num};
        snprintf(d.owner, sizeof d.owner, "%s", m.id);
        snprintf(d.name, sizeof d.name, "%s", e->name);
        // the hand-out never gives one number twice; a number of the other flag storage's kind is still one number
        int clash = 0;
        for (int k2 = 0; k2 < ndecls && !clash; k2++)
            clash = decls[k2].kind == d.kind && decls[k2].id == d.id && (d.kind == K_REWARD || decls[k2].type == d.type);
        if (clash) {
            rt_log("mods: %s's %s uses number %u, already another mod's; left out", d.owner, d.name, d.id);
            continue;
        }
        decls = grow(decls, &capdecls, ndecls + 1, sizeof *decls);
        decls[ndecls++] = d;
    }
    mod_manifest_free(&mf);
    rt_log("mods: %s (%s, version %s): %d flag(s) and reward(s) in the mod state, %d region(s), %d feature(s)", m.id,
           folder, m.version[0] ? m.version : "-", ndecls - before - found, m.nregions, m.nfeatures);
    mods = grow(mods, &capmods, nmods + 1, sizeof *mods);
    mods[nmods++] = m;
}

// The enabled mods, as runtime/romfs_mods.c reads romfs-enabled.txt (the same ids, the same rules), one per line,
// then the mods' generation (bumped when one is updated in place): the key the manifests were read for.
static char *read_enabled_list(void) {
    static char ids[ROMFS_MODS_MAX][65];
    int n = romfs_mods_enabled(ids, ROMFS_MODS_MAX);
    Out o = {0};
    for (int i = 0; i < n; i++) {
        puts_(&o, ids[i]);
        puts_(&o, "\n");
    }
    putf(&o, "#%u", romfs_mods_generation());
    return o.b;
}

static void load_manifests(const char *list) {
    nmods = ndecls = 0;
    __atomic_store_n(&manifests_ids, mod_ids_generation(), __ATOMIC_RELAXED);
    if (!list) return;
    char *copy = strdup(list), *save = NULL;
    if (!copy) rt_fatal("mod state: out of memory");
    for (char *line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save))
        if (*line != '#') read_manifest(line);
    free(copy);
}

static void init_once(void) {
    if (ready) return;
    ready = 1;
    enabled_list = read_enabled_list();
    load_manifests(enabled_list);
    sites_known = 1;   // the game's site table is merged right after, from the same list, and never read again
}

// ---- stored values
// The stored value of (owner, name) among the game's flags and marks (runtime 0) or the runtime's values (1); NULL
// when none. The two never share an entry, so a value named like one of the mod's flags stays apart from it.
static Value *val_of(const char *owner, const char *name, int runtime) {
    for (int i = 0; i < nvals; i++)
        if (vals[i].runtime == runtime && !strcmp(vals[i].owner, owner) && !strcmp(vals[i].name, name)) return &vals[i];
    return NULL;
}
// g: the generation it was set in (the game's sets: the current one; values read from a file: 0, older than any load).
static void val_put(const char *owner, const char *name, int runtime, uint32_t v, uint32_t g) {
    Value *e = val_of(owner, name, runtime);
    if (!e) {
        vals = grow(vals, &capvals, nvals + 1, sizeof *vals);
        e = &vals[nvals++];
        snprintf(e->owner, sizeof e->owner, "%s", owner);
        snprintf(e->name, sizeof e->name, "%s", name);
        e->runtime = (uint8_t)runtime;
    }
    e->value = v;
    e->gen = g;
}
static void val_set(const char *owner, const char *name, int runtime, uint32_t v) {
    val_put(owner, name, runtime, v, gen);
}

// The (owner, name) of a mod id: its declaration, or "_undeclared" with the number, so nothing a mod sets is lost.
static void name_of(uint8_t kind, uint32_t type, uint32_t id, char owner[64], char name[96]) {
    if (kind == K_FLAG && id >= MOD_COLLECT_FLAG(0) && id < MOD_COLLECT_SET) {   // a mod row's Collectopedia mark
        int reward = id >= MOD_COLLECT_REWARD(0);
        uint32_t row = id - (reward ? MOD_COLLECT_REWARD(0) : MOD_COLLECT_FLAG(0));
        const Decl *d = decl_of(reward ? K_COLLECT_REWARD : K_COLLECT, 0, row);
        if (d) {
            snprintf(owner, 64, "%s", d->owner);
            snprintf(name, 96, "%s", d->name);
        } else {
            snprintf(owner, 64, "_undeclared");
            snprintf(name, 96, "%s/%u", reward ? "collect-reward" : "collect", row);
        }
        return;
    }
    const Decl *d = decl_of(kind, type, id);
    if (d) {
        snprintf(owner, 64, "%s", d->owner);
        snprintf(name, 96, "%s", d->name);
        return;
    }
    snprintf(owner, 64, "_undeclared");
    if (kind == K_REWARD) snprintf(name, 96, "reward/%u", id);
    else snprintf(name, 96, "flag/%u/%u", type, id);
    static int logged;
    if (logged < 8) {
        logged++;
        rt_log("mods: %s is in the mods' range but no enabled mod declares it (kept under _undeclared)", name);
    }
}

static void keep_raw(const char *owner, const char *s, size_t n) {
    raws = grow(raws, &capraws, nraws + 1, sizeof *raws);
    raws[nraws].raw = malloc(n + 1);
    if (!raws[nraws].raw) rt_fatal("mod state: out of memory");
    memcpy(raws[nraws].raw, s, n);
    raws[nraws].raw[n] = 0;
    snprintf(raws[nraws].owner, sizeof raws[nraws].owner, "%s", owner);
    nraws++;
}
static void drop_raw(int i) {
    free(raws[i].raw);
    raws[i] = raws[--nraws];
}

// Drops the stored values older than generation g, and the kept sections.
static void clear_state(uint32_t g) {
    int n = 0;
    for (int i = 0; i < nvals; i++)
        if (vals[i].gen >= g) vals[n++] = vals[i];
    nvals = n;
    while (nraws) drop_raw(nraws - 1);
    nsite_recs = 0;
    have_player = 0;   // the spot outside mod land stays: it is where the player was this session, not the save's
    player_owner[0] = 0;
}

// Anything of any mod: a mod with a mod.json, a stored value, a kept section or a site (the lock held, or the present
// thread).
static int active(void) { return nmods || nvals || nraws || nsites || nsite_recs; }

// ---- the game's hooks
int mod_flag_get(Cpu *c) {
    uint32_t id = (uint32_t)c->x[1];
    if (!MOD_IS_FLAG(id) || !enabled()) return 0;
    if (id == MOD_COLLECT_SET) {   // a mod's Collectopedia row at the game's checks over its own rows: set
        c->x[0] = 1;
        return 1;
    }
    char owner[64], name[96];
    plat_mutex_lock(&lock);
    init_once();
    name_of(K_FLAG, (uint32_t)c->x[0], id, owner, name);
    Value *v = val_of(owner, name, 0);
    c->x[0] = v ? v->value : 0;
    plat_mutex_unlock(&lock);
    return 1;
}

int mod_flag_set(Cpu *c) {
    uint32_t id = (uint32_t)c->x[1];
    if (!MOD_IS_FLAG(id) || !enabled()) return 0;
    if (id == MOD_COLLECT_SET) {   // only the game's checks over all rows form it, and they only test: nothing to keep
        c->x[8] = 1;
        return 1;
    }
    char owner[64], name[96];
    plat_mutex_lock(&lock);
    init_once();
    name_of(K_FLAG, (uint32_t)c->x[0], id, owner, name);
    Value *v = val_of(owner, name, 0);
    uint32_t old = v ? v->value : 0;
    c->x[8] = old;   // the game's function leaves the old value in x8
    val_set(owner, name, 0, (uint32_t)c->x[2]);
    plat_mutex_unlock(&lock);
    if (id >= MOD_COLLECT_FLAG(0) && id < MOD_COLLECT_SET && old != (uint32_t)c->x[2])   // a mod row's Collectopedia mark: rare, worth a line
        rt_log("mods: Collectopedia mark %s/%s = %u (kept in the mod state)", owner, name, (unsigned)(uint32_t)c->x[2]);
    return 1;
}

// The Collectopedia's flag ids as the game formed them (base + row): a mod row's moves past 0xFFFF, where only the
// flag hooks above answer. With the mod state off they stay as the game made them, as without this file.
uint64_t mod_collect_flag(uint64_t id) {
    uint32_t v = (uint32_t)id;
    if (v <= MOD_COLLECT_BASE + MOD_COLLECT_GAME_ROWS || v - MOD_COLLECT_BASE > 0xffff || !enabled()) return id;
    return MOD_COLLECT_FLAG(v - MOD_COLLECT_BASE);
}
uint64_t mod_collect_flag_game_only(uint64_t id) {
    uint64_t v = mod_collect_flag(id);
    return v == id ? id : MOD_COLLECT_SET;
}
uint64_t mod_collect_reward_flag_game_only(uint64_t id) {
    uint64_t v = mod_collect_reward_flag(id);
    return v == id ? id : MOD_COLLECT_SET;
}
uint64_t mod_collect_reward_flag(uint64_t id) {
    uint32_t v = (uint32_t)id;
    if (v <= MOD_COLLECT_REWARD_BASE + MOD_COLLECT_GAME_REWARDS || v - MOD_COLLECT_REWARD_BASE > 0xffff || !enabled())
        return id;
    return MOD_COLLECT_REWARD(v - MOD_COLLECT_REWARD_BASE);
}

static int collect_row_cmp(const void *a, const void *b) {
    const ModCollectRow *x = a, *y = b;
    int c = strcmp(x->owner, y->owner);
    return c ? c : strcmp(x->name, y->name);
}

int mod_collect_rows(ModCollectRow *out, int cap) {
    if (!enabled()) return 0;
    int n = 0, total = 0;
    plat_mutex_lock(&lock);
    init_once();
    for (int i = 0; i < ndecls; i++) {
        if (decls[i].kind != K_COLLECT) continue;
        total++;
        if (!out || n >= cap) continue;
        ModCollectRow *r = &out[n++];
        memset(r, 0, sizeof *r);
        snprintf(r->owner, sizeof r->owner, "%s", decls[i].owner);
        snprintf(r->name, sizeof r->name, "%s", decls[i].name + strlen("collect/"));
        r->row = decls[i].id;
    }
    if (n) {
        // the held values, in one pass over the stored values: a row found by (owner, name) in the sorted rows
        static const char *const prefix[3] = {MOD_COLLECT_HELD, MOD_COLLECT_HELD_B, MOD_COLLECT_HELD_C};
        qsort(out, (size_t)n, sizeof *out, collect_row_cmp);
        for (int i = 0; i < nvals; i++) {
            if (!vals[i].runtime || strncmp(vals[i].name, "held", 4)) continue;
            for (int k = 0; k < 3; k++) {
                size_t pl = strlen(prefix[k]);
                if (strncmp(vals[i].name, prefix[k], pl)) continue;
                ModCollectRow key;
                snprintf(key.owner, sizeof key.owner, "%s", vals[i].owner);
                snprintf(key.name, sizeof key.name, "%s", vals[i].name + pl);
                ModCollectRow *r = bsearch(&key, out, (size_t)n, sizeof *out, collect_row_cmp);
                if (r) r->held[k] = vals[i].value;
                break;
            }
        }
    }
    plat_mutex_unlock(&lock);
    return out ? n : total;
}

void mod_reward_begin(void) { cur_reward = 0; }

uint64_t mod_reward_test(uint64_t index, uint64_t word, uint64_t mask) {
    cur_reward = 0;
    if (index < MOD_REWARD_FIRST || index > 0xffff || !enabled()) return word;
    cur_reward = (uint32_t)index;
    char owner[64], name[96];
    plat_mutex_lock(&lock);
    init_once();
    name_of(K_REWARD, 0, cur_reward, owner, name);
    Value *v = val_of(owner, name, 0);
    uint64_t r = v && v->value ? mask : 0;
    plat_mutex_unlock(&lock);
    return r;
}

uint64_t mod_reward_claim(uint64_t word, uint64_t at) {
    if (!cur_reward) return word;
    char owner[64], name[96];
    plat_mutex_lock(&lock);
    name_of(K_REWARD, 0, cur_reward, owner, name);
    val_set(owner, name, 0, 1);
    plat_mutex_unlock(&lock);
    rt_log("mods: survey reward %s/%s claimed (kept in the mod state)", owner, name);
    cur_reward = 0;
    // the game stores the result back to `at`: read it last, so the store keeps what the word holds right now
    return LD32(at);
}

// ---- writing a state file
static int is_reward_value(const char *owner, const char *name) {
    for (int d = 0; d < ndecls; d++)
        if (!strcmp(decls[d].owner, owner) && !strcmp(decls[d].name, name)) return decls[d].kind == K_REWARD;
    return !strcmp(owner, "_undeclared") && !strncmp(name, "reward/", 7);
}

static void write_values(Out *o, const char *owner, uint8_t kind, int indent) {
    // names in order; a value is a flag or a reward by its name's declaration, else by its form
    char **names = NULL;
    int n = 0, cap = 0;
    for (int i = 0; i < nvals; i++) {
        if (strcmp(vals[i].owner, owner) || vals[i].runtime != (kind == K_VALUE)) continue;
        if (kind != K_VALUE && is_reward_value(owner, vals[i].name) != (kind == K_REWARD)) continue;
        names = grow(names, &cap, n + 1, sizeof *names);
        names[n++] = vals[i].name;
    }
    qsort(names, (size_t)n, sizeof *names, cmp_str);
    puts_(o, "{");
    for (int i = 0; i < n; i++) {
        putf(o, "%s\n%*s", i ? "," : "", indent + 2, "");
        put_str(o, names[i]);
        putf(o, ": %u", val_of(owner, names[i], kind == K_VALUE)->value);
    }
    if (n) putf(o, "\n%*s", indent, "");
    puts_(o, "}");
    free(names);
}

// One mod's section: { "flags": {...}, "rewards": {...}, "version": "..." }, at the indent of its key.
static void write_section(Out *o, const char *owner, const char *version, int indent) {
    putf(o, "{\n%*s\"flags\": ", indent + 2, "");
    write_values(o, owner, K_FLAG, indent + 2);
    putf(o, ",\n%*s\"rewards\": ", indent + 2, "");
    write_values(o, owner, K_REWARD, indent + 2);
    int any = 0;   // "values" only when there are some: a mod without them gets the file it always had
    for (int i = 0; i < nvals && !any; i++) any = vals[i].runtime && !strcmp(vals[i].owner, owner);
    if (any) {
        putf(o, ",\n%*s\"values\": ", indent + 2, "");
        write_values(o, owner, K_VALUE, indent + 2);
    }
    putf(o, ",\n%*s\"version\": ", indent + 2, "");
    put_str(o, version);
    putf(o, "\n%*s}", indent, "");
}

// The owners with something to write, sorted: enabled mods, stored values' owners, kept sections.
static int owners(char ***out) {
    char **own = NULL;
    int n = 0, cap = 0;
    for (int i = 0; i < nmods + nvals + nraws; i++) {
        const char *o = i < nmods ? mods[i].id : i < nmods + nvals ? vals[i - nmods].owner : raws[i - nmods - nvals].owner;
        int seen = !*o;
        for (int k = 0; k < n && !seen; k++) seen = !strcmp(own[k], o);
        if (seen) continue;
        own = grow(own, &cap, n + 1, sizeof *own);
        own[n++] = (char *)o;
    }
    qsort(own, (size_t)n, sizeof *own, cmp_str);
    *out = own;
    return n;
}

// ---- FrontierNav sites
static Site *site_of(Site *list, int n, const char *owner, const char *name) {
    for (int i = 0; i < n; i++)
        if (!strcmp(list[i].owner, owner) && !strcmp(list[i].name, name)) return &list[i];
    return NULL;
}
static int cmp_site(const void *a, const void *b) {
    const Site *x = a, *y = b;
    int c = strcmp(x->owner, y->owner);
    return c ? c : strcmp(x->name, y->name);
}

// "sites": { "mods": { "<mod id>": { "<name>": [number, its bytes], ... }, ... }, "save_time": ... }: the sites of the
// game's table with their bytes in the game data, then the records of the others (mods off at the start) as they were.
// Without any, nothing. The save time is there a second time for a build that doesn't know this part and copies it into
// a later save's file: those records are not that save's (read_sites).
static void write_sites(Out *o, uint64_t gd, uint32_t save_time) {
    Site *list = NULL;
    int n = 0, cap = 0;
    for (int i = 0; i < nsites; i++) {
        list = grow(list, &cap, n + 1, sizeof *list);
        list[n] = sites[i];
        for (uint32_t b = 0; b < SITE_BYTES; b++)
            list[n].state[b] = LD8(gd + GD_FN_SITES + SITE_BYTES * sites[i].number + b);
        n++;
    }
    for (int i = 0; i < nsite_recs; i++) {
        if (site_of(sites, nsites, site_recs[i].owner, site_recs[i].name)) continue;
        list = grow(list, &cap, n + 1, sizeof *list);
        list[n++] = site_recs[i];
    }
    if (!n) return;
    qsort(list, (size_t)n, sizeof *list, cmp_site);
    puts_(o, "  \"sites\": {\n    \"mods\": {");
    for (int i = 0; i < n; i++) {
        int same = i && !strcmp(list[i].owner, list[i - 1].owner);
        if (!same) {
            puts_(o, i ? "\n      },\n      " : "\n      ");
            put_str(o, list[i].owner);
            puts_(o, ": {");
        }
        puts_(o, same ? ",\n        " : "\n        ");
        put_str(o, list[i].name);
        putf(o, ": [%u, %u, %u, %u]", list[i].number, list[i].state[0], list[i].state[1], list[i].state[2]);
    }
    putf(o, "\n      }\n    },\n    \"save_time\": %u\n  },\n", save_time);
    free(list);
}

// One mod's sites: { "<name>": [number, its bytes], ... }
static void read_mod_sites(J *j, const char *owner) {
    const char *k; int kn, first = 1;
    if (!jlit(j, '{')) { j->bad = 1; return; }
    while (!j->bad && jmember(j, &first, &k, &kn)) {
        Site st;
        memset(&st, 0, sizeof st);
        snprintf(st.owner, sizeof st.owner, "%s", owner);
        if (!jcopy(st.name, sizeof st.name, k, kn) || !jlit(j, '[')) { j->bad = 1; return; }
        st.number = jnum(j);
        for (uint32_t b = 0; b < SITE_BYTES && !j->bad; b++) {
            uint32_t v = jlit(j, ',') ? jnum(j) : 256;
            if (v > 255) j->bad = 1;
            st.state[b] = (uint8_t)v;
        }
        if (!jlit(j, ']')) j->bad = 1;
        if (j->bad || site_of(site_recs, nsite_recs, owner, st.name)) continue;
        site_recs = grow(site_recs, &capsite_recs, nsite_recs + 1, sizeof *site_recs);
        site_recs[nsite_recs++] = st;
    }
}

// The file's "sites" part into the records; none when they are another save's than save_time.
static void read_sites(J *j, uint32_t save_time) {
    const char *k; int kn, first = 1;
    uint32_t t = 0;
    if (!jlit(j, '{')) { j->bad = 1; return; }
    while (!j->bad && jmember(j, &first, &k, &kn)) {
        if (jeq(k, kn, "save_time")) t = jnum(j);
        else if (jeq(k, kn, "mods")) {
            const char *mk; int mkn, mfirst = 1;
            if (!jlit(j, '{')) { j->bad = 1; return; }
            while (!j->bad && jmember(j, &mfirst, &mk, &mkn)) {
                char owner[64];
                if (!jcopy(owner, sizeof owner, mk, mkn)) { j->bad = 1; return; }
                read_mod_sites(j, owner);
            }
        } else jskip(j);
    }
    if (t != save_time) nsite_recs = 0;
}

// The loaded save's mod sites to the numbers they have now, in the game data, before the world loads (the FrontierNav
// manager is set up from these bytes then; nothing of the game reads them earlier, so no lock of the game's is
// needed). A site's bytes come from its record. A number a record names goes back to "not found" unless a recorded
// site has it now. Numbers no record names keep what the save holds: a save without records is left as it is.
static void apply_sites(uint64_t gd) {
    uint8_t now[SITES_SIZE], want[SITES_SIZE];
    for (uint32_t i = 0; i < SITES_SIZE; i++) want[i] = now[i] = LD8(gd + GD_FN_SITES + i);
    // The save's own bytes are seen at its first load only: after Return to Title the game data still holds this save
    // with the sites moved (and what was played since) until the game loads it again.
    uint32_t t = LD32(gd + GD_SAVE_TIME);
    if (t != sites_loaded_time) {
        memcpy(sites_loaded, now, sizeof now);
        sites_loaded_time = t;
    }
    for (int i = 0; i < nsite_recs; i++) {
        uint32_t n = site_recs[i].number;
        if (n < MOD_SITE_FIRST || n > MOD_SITE_LAST) continue;
        memset(&want[SITE_BYTES * n], 0, SITE_BYTES);
        want[SITE_BYTES * n] = 0xfe;
    }
    for (int i = 0; i < nsites; i++) {
        const Site *r = site_of(site_recs, nsite_recs, sites[i].owner, sites[i].name);
        if (!r) continue;
        memcpy(&want[SITE_BYTES * sites[i].number], r->state, SITE_BYTES);
        if (r->number != sites[i].number)
            rt_log("mods: FrontierNav site %s/%s was number %u in this save and is %u now: its state moves with it",
                   r->owner, r->name, r->number, sites[i].number);
    }
    sites_moved = memcmp(want, sites_loaded, SITES_SIZE) != 0;
    int emptied = 0;
    for (uint32_t i = 0; i < SITES_SIZE; i++) {
        if (want[i] == now[i]) continue;
        ST8(gd + GD_FN_SITES + i, want[i]);
        emptied += i % SITE_BYTES == 0 && want[i] == 0xfe && sites_loaded[i] != 0xfe;
    }
    if (emptied)
        rt_log("mods: %d FrontierNav site number(s) go back to not found: the site whose state they held has another "
               "number now, or its mod is off", emptied);
}

// Lets reapply_sites move the sites again until the world loads, when the held save is in the game data before its world:
// at the title, or at start-up before the title's files (scene 0). In the world the game has its sites; bytes put back
// there are not moved (a sentinel no world load count reaches).
static void arm_sites(void) {
    uint32_t s = romfs_mods_scene();
    sites_world = !s || (s & 1) ? s >> 1 : UINT32_MAX;
}

// While armed (arm_sites), until the world loads: the title screen can load the same save again (it loads the newest one by
// itself before the player picks), which puts the save's own bytes back, at the old numbers. Those exact bytes back
// are moved again. A New Game's bytes (every site not found) are never taken for them; a save that found no site of
// the game's or of a mod that was on looks the same, and is moved once only.
static void reapply_sites(uint64_t gd) {
    if (!sites_moved || romfs_mods_world_loads() != sites_world || LD32(gd + GD_SAVE_TIME) != stamp) return;
    int found = 0;
    for (uint32_t i = 0; i < SITES_SIZE; i++) {
        if (LD8(gd + GD_FN_SITES + i) != sites_loaded[i]) return;
        found |= i % SITE_BYTES == 0 && sites_loaded[i] != 0xfe;
    }
    if (found) apply_sites(gd);
}

static char *state_text(uint64_t gd, uint32_t save_time, const char *slot) {
    Out o = {0};
    putf(&o, "{\n  \"format\": %d,\n  \"mods\": {", STATE_FORMAT);
    char **own;
    int n = owners(&own);
    for (int i = 0; i < n; i++) {
        const Raw *kept = NULL;
        for (int r = 0; r < nraws; r++)
            if (!strcmp(raws[r].owner, own[i])) kept = &raws[r];
        puts_(&o, i ? ",\n    " : "\n    ");
        put_str(&o, own[i]);
        puts_(&o, ": ");
        const Mod *m = mod_on(own[i]);
        if (kept && !owner_on(own[i])) puts_(&o, kept->raw);   // a mod that is off: its section as it was
        else write_section(&o, own[i], m ? m->version : "", 4);
    }
    free(own);
    puts_(&o, n ? "\n  },\n" : "},\n");
    puts_(&o, "  \"player\": {");
    if (have_player) {
        putf(&o, "\"region\": %u, \"owner\": ", player_region);
        put_str(&o, player_owner);
        if (have_outside)
            putf(&o, ", \"last_outside\": [%.3f, %.3f, %.3f]", last_outside[0], last_outside[1], last_outside[2]);
    }
    puts_(&o, "},\n");
    putf(&o, "  \"save_time\": %u,\n", save_time);
    write_sites(&o, gd, save_time);
    puts_(&o, "  \"slot\": ");
    put_str(&o, slot);
    puts_(&o, ",\n");
    for (int r = 0; r < nraws; r++)
        if (!raws[r].owner[0]) {   // a top-level part this runtime doesn't know, kept
            puts_(&o, "  ");
            puts_(&o, raws[r].raw);
            puts_(&o, ",\n");
        }
    puts_(&o, "  \"written_by\": ");
    put_str(&o, "xcx-recomp mod state");
    puts_(&o, ",\n");
    putf(&o, "  \"checksum\": \"%016llx\"\n}\n", (unsigned long long)fnv64(o.b, o.n));
    return o.b;
}

static int is_mod_region(uint32_t region, char owner[64]) {
    for (int i = 0; i < nmods; i++)
        for (int k = 0; k < mods[i].nregions; k++)
            if (mods[i].regions[k] == region) {
                if (owner) snprintf(owner, 64, "%s", mods[i].id);
                return 1;
            }
    return 0;
}

static uint32_t current_region(void) {
    uint64_t p = LD64(REGION_PTR);
    return p ? LD32(p + 0xb0) : 0;
}

int mod_state_slot_file(const char *name) {
    return !strncmp(name, "gamedata", 8) && strlen(name) < sizeof written[0] && !strchr(name, '.') &&
           !strchr(name, '/') && !strchr(name, '\\');
}

void mod_state_slot_written(const char *name) {
    if (!mod_state_slot_file(name)) return;
    plat_mutex_lock(&lock);
    int seen = 0;
    for (int i = 0; i < nwritten && !seen; i++) seen = !strcmp(written[i], name);
    if (!seen && nwritten < (int)(sizeof written / sizeof *written)) snprintf(written[nwritten++], sizeof written[0], "%s", name);
    plat_mutex_unlock(&lock);
}

static char *checked_text(const char *path, uint64_t *size, uint32_t *time, int replacing);

void mod_state_before_commit(const char *work_root) {
    if (!enabled()) return;
    uint64_t gd = LD64(GAMEDATA_PTR);
    plat_mutex_lock(&lock);
    init_once();
    if (!gd || !nwritten || !active()) {   // no slot written, or nothing of any mod: no file
        nwritten = 0;
        plat_mutex_unlock(&lock);
        return;
    }
    uint32_t t = LD32(gd + GD_SAVE_TIME);
    float pos[3];
    for (int i = 0; i < 3; i++) {
        uint32_t bits = LD32(gd + GD_POSITION + 4 * (uint32_t)i);
        memcpy(&pos[i], &bits, 4);
    }
    player_region = current_region();
    player_owner[0] = 0;
    int pos_ok = pos[0] == pos[0] && pos[1] == pos[1] && pos[2] == pos[2];
    if (!is_mod_region(player_region, player_owner) && pos_ok) {   // (else: the last spot sampled outside)
        memcpy(last_outside, pos, sizeof pos);
        have_outside = 1;
    }
    have_player = 1;
    stamp = t;
    stamp_world = stamp_world_now();
    held = 1;
    differ_since = 0;
    // The texts under the lock, the files after it. Written plainly (no flush): this is the working copy, which the
    // Commit then copies and flushes itself (fs_host.c), and a flush here would hold up the game's save.
    char slots[8][MOD_STATE_SLOT_MAX], *texts[8];
    int n = nwritten, on_land = player_owner[0] != 0;
    for (int i = 0; i < n; i++) {
        memcpy(slots[i], written[i], sizeof slots[i]);
        texts[i] = state_text(gd, t, written[i]);
    }
    nwritten = 0;
    plat_mutex_unlock(&lock);
    char dir[1200], path[1300];
    snprintf(dir, sizeof dir, "%s/mods", work_root);
    plat_file_mkdir_p(dir);
    for (int i = 0; i < n; i++) {
        snprintf(path, sizeof path, "%s/state-%s.json", dir, slots[i]);
        uint64_t size;
        uint32_t time;
        if (plat_file_exists(path)) free(checked_text(path, &size, &time, 1));   // one it can't read is set aside
        int ok = plat_file_write(path, texts[i], strlen(texts[i]));
        free(texts[i]);
        rt_log("mods: state of %s (save of %u) %s%s", slots[i], t, ok ? "written" : "NOT written (write failed)",
               on_land ? "; the player is on a mod's land" : "");
    }
}

// ---- reading a state file
static void read_values(J *j, const char *owner, int runtime) {
    const char *k; int kn, first = 1;
    if (!jlit(j, '{')) { j->bad = 1; return; }
    while (!j->bad && jmember(j, &first, &k, &kn)) {
        char name[96];
        if (!jcopy(name, sizeof name, k, kn)) { j->bad = 1; return; }
        uint32_t v = jnum(j);
        if (!j->bad && !val_of(owner, name, runtime))   // what the game set since the load wins
            val_put(owner, name, runtime, v, 0);
    }
}

// A mod's section { "flags": ..., "rewards": ..., ... } into stored values.
static void read_section(J *j, const char *owner) {
    const char *fk; int fkn, first = 1;
    if (!jlit(j, '{')) { j->bad = 1; return; }
    while (!j->bad && jmember(j, &first, &fk, &fkn)) {
        if (jeq(fk, fkn, "flags") || jeq(fk, fkn, "rewards")) read_values(j, owner, 0);
        else if (jeq(fk, fkn, "values")) read_values(j, owner, 1);
        else jskip(j);   // version, and parts a newer runtime added: rebuilt per mod
    }
}

// The file's text when its checksum checks, else NULL; *time = its save_time (0 when absent).
static char *checked_text(const char *path, uint64_t *size, uint32_t *time, int replacing) {
    char *text = (char *)plat_file_read(path, size);
    if (!text) return NULL;
    char *t = realloc(text, *size + 1);   // NUL-terminated for sscanf (before any pointer into it is taken)
    if (!t) rt_fatal("mod state: out of memory");
    text = t;
    text[*size] = 0;
    const char *ck = NULL;
    for (const char *p = text; p + 11 <= text + *size; p++)
        if (!memcmp(p, "\"checksum\":", 11)) ck = p;
    unsigned long long want = 0;
    const char *fmt = strstr(text, "\n  \"format\": ");
    if (!ck || sscanf(ck, "\"checksum\": \"%16llx\"", &want) != 1 || ck < text + 2 ||
        fnv64(text, (size_t)(ck - 2 - text)) != want || !fmt || strtoul(fmt + 13, NULL, 10) > STATE_FORMAT) {
        // Damaged (a hand edit voids the checksum) or written by a newer runtime: not used, and set aside before a save
        // replaces it. Until then it stays where it is, so a newer runtime still finds it.
        const char *why = fmt && strtoul(fmt + 13, NULL, 10) > STATE_FORMAT
                              ? "written by a newer version of the mod state" : "the checksum does not match";
        static int said;   // (the title and the save screens look at every slot)
        if (replacing) {
            char bad[1400];
            snprintf(bad, sizeof bad, "%s.bad", path);
            rt_log("mods: %s: %s; %s", path, why, plat_file_replace(path, bad) ? "kept as .bad" : "could not be kept as .bad");
        } else if (__atomic_fetch_add(&said, 1, __ATOMIC_RELAXED) < 8) {
            rt_log("mods: %s: %s; not used", path, why);
        }
        free(text);
        return NULL;
    }
    *time = 0;
    const char *st = strstr(text, "\n  \"save_time\": ");
    if (st) *time = (uint32_t)strtoul(st + 16, NULL, 10);
    return text;
}

// Replaces the state with the file's (values the game set since generation g stay). 1 when it was read.
static int read_state(const char *path, uint32_t g) {
    uint64_t size = 0;
    uint32_t t;
    char *text = checked_text(path, &size, &t, 0);
    if (!text) return 0;
    clear_state(g);
    J j = {text, text + size, 0, 0};   // the checksum covers what comes before its own line
    const char *k; int kn, first = 1;
    if (!jlit(&j, '{')) j.bad = 1;
    while (!j.bad && jmember(&j, &first, &k, &kn)) {
        const char *start = k - 1;
        if (jeq(k, kn, "mods")) {
            const char *mk; int mkn, mfirst = 1;
            if (!jlit(&j, '{')) { j.bad = 1; break; }
            while (!j.bad && jmember(&j, &mfirst, &mk, &mkn)) {
                char owner[64];
                if (!jcopy(owner, sizeof owner, mk, mkn)) { j.bad = 1; break; }
                jws(&j);
                const char *body = j.p;
                if (!owner_on(owner) && strcmp(owner, "_undeclared")) {   // off: kept as it is
                    jskip(&j);
                    if (!j.bad) keep_raw(owner, body, (size_t)(j.p - body));
                    continue;
                }
                read_section(&j, owner);
            }
        } else if (jeq(k, kn, "player")) {
            const char *pk, *s; int pkn, n, pfirst = 1;
            if (!jlit(&j, '{')) { j.bad = 1; break; }
            while (!j.bad && jmember(&j, &pfirst, &pk, &pkn)) {
                if (jeq(pk, pkn, "region")) player_region = jnum(&j), have_player = 1;
                else if (jeq(pk, pkn, "owner") && jstr(&j, &s, &n)) jcopy(player_owner, sizeof player_owner, s, n);
                else if (jeq(pk, pkn, "last_outside") && jlit(&j, '[')) {
                    for (int i = 0; i < 3 && !j.bad; i++) {
                        if (i && !jlit(&j, ',')) j.bad = 1;
                        last_outside[i] = jfloat(&j);
                    }
                    if (!jlit(&j, ']')) j.bad = 1;
                    have_outside = !j.bad;
                } else jskip(&j);
            }
        } else if (jeq(k, kn, "sites")) {
            read_sites(&j, t);
        } else if (jeq(k, kn, "format") || jeq(k, kn, "save_time") || jeq(k, kn, "slot") ||
                   jeq(k, kn, "written_by") || jeq(k, kn, "checksum")) {
            jskip(&j);
        } else {
            jskip(&j);
            if (!j.bad) keep_raw("", start, (size_t)(j.p - start));
        }
    }
    free(text);
    if (j.bad) {
        rt_log("mods: %s: not readable; not used", path);
        clear_state(g);
        return 0;
    }
    return 1;
}

// A slot the game read: its state file is applied once the game data holds the file's save time (the load has
// filled it). Reading a slot without loading it (or a file from an older save in that slot) never matches, and the
// candidate is dropped after LOAD_WAIT_MS.
static uint32_t slot_file_time(const char *slot) {   // the save time in a slot's state file (0: no usable file)
    char path[1300];
    snprintf(path, sizeof path, "%s/mods/state-%s.json", save_dir, slot);
    uint64_t size;
    uint32_t want = 0;
    char *text = save_dir[0] && plat_file_exists(path) ? checked_text(path, &size, &want, 0) : NULL;
    if (!text) want = 0;
    free(text);
    return want;
}

static void know_pending(void) {   // the pending slot's file save time, read once per load
    if (!pending_known) pending_want = slot_file_time(pending);
    pending_known = 1;
}

// The save the game holds is one the title listed: that slot is the one to apply (apply_pending leaves the state alone
// when it was already applied for this load of the world).
static void take_listed(uint32_t now) {
    if (romfs_mods_at_title()) listed_until = plat_now_ms() + LOAD_WAIT_MS;
    else if (plat_now_ms() >= listed_until) nlisted = 0;
    if (listed_world != stamp_world_now()) nlisted = 0;   // an earlier title's: this one reads the slots again
    int hit = -1;
    for (int i = 0; i < nlisted; i++) {
        if (!listed[i].known) listed[i].want = slot_file_time(listed[i].name), listed[i].known = 1;
        if (listed[i].want && listed[i].want == now) hit = i;   // (the last read of them, if two have the same time)
    }
    if (hit < 0) return;
    snprintf(pending, sizeof pending, "%s", listed[hit].name);
    pending_want = now;
    pending_known = pending_title = 1;
}

static void apply_pending(uint64_t gd) {
    uint32_t now = LD32(gd + GD_SAVE_TIME);
    char path[1300];
    snprintf(path, sizeof path, "%s/mods/state-%s.json", save_dir, pending);
    know_pending();
    if (!pending_want) {   // no usable file: nothing to wait for (a save without one starts empty, below)
        pending[0] = 0;
        read_outcome = READ_NO_FILE;
        return;
    }
    if (now != pending_want) {
        if (plat_now_ms() >= load_until) pending[0] = 0;
        return;
    }
    if (held && now == stamp && !force_apply && !(pending_title && stamp_world_now() != applied_world)) {
        // The save the game already holds: read in the world (its save screen lists the slots by reading them whole),
        // or read again while the same load is still at the title. The state in memory is the newer; nothing to load.
        pending[0] = 0;
        read_outcome = READ_HELD;
        return;
    }
    held = 1;
    read_outcome = READ_APPLIED;
    force_apply = 0;
    applied_world = stamp_world_now();
    arm_sites();
    int ok = read_state(path, load_gen);
    if (ok) apply_sites(gd);
    else clear_state(load_gen);
    loads++;
    stamp = now;
    stamp_world = stamp_world_now();
    differ_since = 0;
    int nmod = 0;
    for (int i = 0; i < nvals; i++) nmod += strcmp(vals[i].owner, "_undeclared") != 0;
    rt_log("mods: %s (save of %u) loaded: %s (%d value(s), %d kept part(s))", pending, now,
           ok ? "its mod state read" : "its mod state file is unreadable; none used", nmod, nraws);
    // On the land of a mod that is off now: to the last position outside every mod region.
    if (ok && have_player && player_owner[0] && !mod_on(player_owner)) {
        if (have_outside) {
            for (int p = 0; p < 4; p++)
                for (int i = 0; i < 3; i++) {
                    uint32_t bits;
                    memcpy(&bits, &last_outside[i], 4);
                    ST32(gd + GD_POSITION + 16 * (uint32_t)p + 4 * (uint32_t)i, bits);
                }
            rt_log("mods: the save was made on %s's land (region %u) and that mod is off: the party goes to the last "
                   "spot outside mod land, %.1f %.1f %.1f", player_owner, player_region, last_outside[0],
                   last_outside[1], last_outside[2]);
        } else {
            rt_log("mods: the save was made on %s's land (region %u), that mod is off, and no spot outside mod land "
                   "is known", player_owner, player_region);
        }
    }
    pending[0] = 0;
}

// The enabled mods changed while the game runs (list = romfs-enabled.txt now): a mod switched off keeps its section
// as it was, one switched on gets its kept section back as values.
static void follow_enabled_list(char *list) {
    // the same list, read with the numbers it has now (a first read from a flag call may have had older ones)
    if (((!list && !enabled_list) || (list && enabled_list && !strcmp(list, enabled_list))) &&
        __atomic_load_n(&manifests_ids, __ATOMIC_RELAXED) == mod_ids_generation()) {
        free(list);
        return;
    }
    Out o = {0};
    for (int i = 0; i < nmods; i++) {   // the mods on until now: each one's section, in case it went off
        o.n = 0;
        write_section(&o, mods[i].id, mods[i].version, 4);
        keep_raw(mods[i].id, o.b, o.n);
    }
    free(o.b);
    free(enabled_list);
    enabled_list = list;
    load_manifests(list);
    // One kept section per owner, the newest (the sections just written come last).
    for (int i = 0; i < nraws; i++)
        for (int k = i + 1; k < nraws; k++)
            if (raws[i].owner[0] && !strcmp(raws[k].owner, raws[i].owner)) {
                free(raws[i].raw);
                memmove(&raws[i], &raws[i + 1], (size_t)(nraws - i - 1) * sizeof *raws);
                nraws--;
                i--;
                break;
            }
    for (int i = 0; i < nraws; i++) {
        if (!raws[i].owner[0]) continue;
        if (!owner_on(raws[i].owner)) {   // off: its values now live in the kept section only
            int n = 0;
            for (int v = 0; v < nvals; v++)
                if (strcmp(vals[v].owner, raws[i].owner)) vals[n++] = vals[v];
            nvals = n;
            continue;
        }
        char owner[64];   // on: the kept section back to values
        snprintf(owner, sizeof owner, "%s", raws[i].owner);
        J j = {raws[i].raw, raws[i].raw + strlen(raws[i].raw), 0, 0};
        read_section(&j, owner);
        free(raws[i].raw);
        memmove(&raws[i], &raws[i + 1], (size_t)(nraws - i - 1) * sizeof *raws);
        nraws--;
        i--;
    }
    loads++;   // a feature may have come or gone with its values
    switches++;
    rt_log("mods: the enabled mods changed: %d with a mod.json", nmods);
}

void mod_state_set_save_dir(const char *root) {
    plat_mutex_lock(&lock);
    snprintf(save_dir, sizeof save_dir, "%s", root);
    plat_mutex_unlock(&lock);
}

void mod_state_save_read(const char *name) {
    if (!mod_state_slot_file(name) || !enabled()) return;
    plat_mutex_lock(&lock);
    snprintf(pending, sizeof pending, "%s", name);
    snprintf(last_read, sizeof last_read, "%s", name);
    read_outcome = READ_WAITING;
    read_stamp = stamp;
    force_apply = 0;
    pending_title = romfs_mods_at_title();
    pending_known = 0;
    int at = 0;
    if (!pending_title) nlisted = 0;   // the save and load screens: the slot read last is the one
    while (at < nlisted && strcmp(listed[at].name, name)) at++;
    if (pending_title) {   // to the end of the list; a full one drops the slot read longest ago (the game has four)
        if (at == (int)(sizeof listed / sizeof *listed)) at = 0;
        if (at < nlisted) memmove(&listed[at], &listed[at + 1], (size_t)(--nlisted - at) * sizeof *listed);
        snprintf(listed[nlisted].name, sizeof listed->name, "%s", name);
        listed[nlisted++].known = 0;
        listed_until = plat_now_ms() + LOAD_WAIT_MS;
        listed_world = stamp_world_now();
    }
    load_until = plat_now_ms() + LOAD_WAIT_MS;
    load_gen = ++gen;   // values the game sets from now on belong to the save it loads
    int log = active();
    plat_mutex_unlock(&lock);
    if (log) rt_log("mods: %s read to its end (its mod state applies when the game holds that save's time)", name);
}

void mod_state_menu_load(void) {
    // The world loads again, as after the title: until its files load, a moved save time is not followed, and
    // simulated online (runtime/sim_online.c, sim_online_poll) leaves its squad, with mod state off too.
    romfs_mods_load_started();
    if (!enabled()) return;
    plat_mutex_lock(&lock);
    // The save loaded is the slot the Load screen read last (it reads the chosen slot again after listing them all).
    if (read_outcome == READ_WAITING && pending[0]) {   // (pending is then the slot read last)
        know_pending();
        if (!pending_want) pending[0] = 0, read_outcome = READ_NO_FILE;
    }
    int had = active(), cleared = 0;
    if (read_outcome == READ_NO_FILE) {   // a save without a state file: the state starts empty now
        clear_state(load_gen);
        loads++;
        uint64_t gd = LD64(GAMEDATA_PTR);
        if (gd) stamp = LD32(gd + GD_SAVE_TIME);
        held = 1;
        stamp_world = stamp_world_now();
        differ_since = 0;
        cleared = had;
    } else if (read_outcome == READ_APPLIED) {
        // its state was applied while the Load screen was up: it belongs to the new world
        stamp_world = applied_world = stamp_world_now();
        arm_sites();   // (applied in the world, before the request ended: until the new world loads, as after the title)
    } else if (read_outcome == READ_HELD) {
        // the save held, loaded again: its file is applied again, as the game drops what wasn't saved
        snprintf(pending, sizeof pending, "%s", last_read);
        pending_known = 0;
        pending_title = 0;
        force_apply = 1;
        load_until = plat_now_ms() + LOAD_WAIT_MS;
    } else if (stamp != read_stamp) {
        // still waiting for the save's time: a time followed since the read was the loaded save's, not a fast travel
        stamp = read_stamp;
        differ_since = 0;
    }
    char slot[MOD_STATE_SLOT_MAX];
    snprintf(slot, sizeof slot, "%s", last_read);
    plat_mutex_unlock(&lock);
    if (cleared) rt_log("mods: %s loaded from the in-game menu without a mod state file: the mod state starts empty", slot);
}

void mod_state_update(void) {
    if (!enabled()) return;
    uint64_t now_ms = plat_now_ms();
    int sample = now_ms >= next_sample;
    if (sample) next_sample = now_ms + SAMPLE_MS;
    uint32_t g = romfs_mods_generation();   // the enabled mods changed (romfs_mods.c read the list): read them again
    // or the hand-out gave numbers since the manifests were read (rows that waited for their table's end: a merge)
    int renumbered = sample && mod_ids_generation() != __atomic_load_n(&manifests_ids, __ATOMIC_RELAXED);
    // (read outside the lock the flag calls wait on)
    char *list = sample && (g != list_gen || renumbered) ? read_enabled_list() : NULL;
    if (list) {
        // the hand-out's reads and write outside the lock the game's flag calls wait on; not when only the numbers
        // moved: that hand-out is done (the serial moves after it)
        if (g != list_gen) mod_ids_refresh();
        list_gen = g;
    }
    plat_mutex_lock(&lock);
    init_once();
    uint64_t gd = LD64(GAMEDATA_PTR);
    if (list) follow_enabled_list(list);
    if (sample && active()) {
        // Twice a second in the world: the leader's position while outside every mod region, the spot to go back to.
        // A sample counts once the next one is outside too: right after a warp or a fast travel the position is the
        // new one while the current region is still the old one.
        int outside = 0;
        float pos[3];
        if (gd && nmods && !is_mod_region(current_region(), NULL)) {
            for (int i = 0; i < 3; i++) {
                uint32_t bits = LD32(LEADER_POS + 4 * (uint64_t)i);
                memcpy(&pos[i], &bits, 4);
            }
            outside = pos[0] == pos[0] && pos[1] == pos[1] && pos[2] == pos[2] && (pos[0] != 0 || pos[2] != 0);
        }
        if (outside && sample_outside) {
            memcpy(last_outside, sample_pos, sizeof sample_pos);
            have_outside = 1;
        }
        sample_outside = outside;
        if (outside) memcpy(sample_pos, pos, sizeof pos);
    }
    int title = romfs_mods_at_title();
    if (gd && nlisted) take_listed(LD32(gd + GD_SAVE_TIME));
    if (gd && pending[0]) apply_pending(gd);
    if (!title && pending_title) pending[0] = 0;   // out of the title the list has the late ones: hold nothing else off
    if (gd && !title && held && LD32(gd + GD_SAVE_TIME) == stamp && stamp_world != stamp_world_now() && !pending[0]) {
        // In the world again after a title screen, with the save held before it, and no state file applied for it there:
        // its slot was only read before the title's first file (those reads end with the newest save), or it has none
        // (made before its first mod, say). What wasn't saved went with the title either way.
        if (stamp && last_read[0] && slot_file_time(last_read) == stamp) {
            snprintf(pending, sizeof pending, "%s", last_read);
            pending_want = stamp;
            pending_known = pending_title = 1;
            apply_pending(gd);
        } else {
            int had = active();
            clear_state(load_gen);
            loads++;
            stamp_world = stamp_world_now();
            if (had) rt_log("mods: no mod state file was read for the save of %u: the mod state starts empty", stamp);
        }
    }
    if (gd && title && held && LD32(gd + GD_SAVE_TIME) == stamp && stamp_world != stamp_world_now()) {
        // At the title with the save held before it back in the game data, its state not applied at this title (its slot
        // was only read before the title's first file, or not at all): its sites are moved again if the game puts the
        // save's own bytes back before the world loads, rather than by the file applied in the world after the title
        // (the block above).
        arm_sites();
    }
    if (gd) reapply_sites(gd);
    if (gd) {
        // A save time that differs with no save behind it: the game holds a save this state isn't for (one loaded
        // without a mod state file, or a New Game). After NEW_GAME_MS of that, without a save being
        // written, the state starts empty; what the game set since the load began (or since the difference began)
        // stays. A save the game is writing ends the difference at its Commit. Another save is only reached through
        // the title screen: in the world with no title since, the difference is the game's own (a fast travel).
        uint32_t now = LD32(gd + GD_SAVE_TIME);
        if (now == stamp) differ_title = 0;
        else if (title || was_title) differ_title = 1;   // (or between the last update there and this one)
        // (a load at the title whose file waits for the game data to hold its save time holds this off: a slow load
        // must not clear the state the file then brings)
        if (now == stamp || fs_save_busy() || nwritten || (pending[0] && pending_title)) {
            differ_since = 0;
        } else if (!differ_since) {
            differ_since = now_ms ? now_ms : 1;
            differ_gen = now_ms < load_until ? load_gen : ++gen;
        } else if (now_ms - differ_since >= NEW_GAME_MS && held && same_world() && !differ_title) {
            // In the world, with no title screen since the state became this save's: the game moved its own save time
            // (a fast travel re-stamps it). The same play goes on: the state follows the new time and keeps its values.
            // A time that moved at the title is another save or a New Game picked there, not this.
            static int said;
            if (active() && said++ < 4)
                rt_log("mods: the save time moved in the world (%u -> %u): the mod state follows", stamp, now);
            stamp = now;
            differ_since = 0;
        } else if (now_ms - differ_since >= NEW_GAME_MS) {
            int had = active();
            clear_state(differ_gen);
            loads++;
            if (had) rt_log("mods: the game holds another save (time %u, the state was for %u): the mod state starts empty", now,
                   stamp);
            stamp = now;
            stamp_world = stamp_world_now();
            held = 1;
            differ_since = 0;
        }
    }
    was_title = title;
    plat_mutex_unlock(&lock);
}

// ---- runtime values and features (mod_state.h)
int mod_state_on(void) { return enabled(); }

void mod_state_owner(const char *id) {
    if (!id || !mod_id_ok(id, (int)strlen(id))) return;   // (may run before the settings are read)
    plat_mutex_lock(&lock);
    if (!runtime_owner(id) && nruntime_owners < MAX_OWNERS)
        snprintf(runtime_owners[nruntime_owners++], sizeof runtime_owners[0], "%s", id);
    plat_mutex_unlock(&lock);
}

// ---- Requirements: the runtime's capabilities, and the mods that need them
#define CAPS_MAX 32
static PlatMutex caps_lock = PLAT_MUTEX_INIT;
static char caps[CAPS_MAX][64];
static int caps_on[CAPS_MAX], ncaps;
static int caps_published;   // mod_capabilities_publish has run: a later switch writes the file again

// mods/capabilities.txt: every capability registered, with on or off, for XCX Setup's Mods window (installer/mods.py,
// read_capabilities), which can't know what a build has. Written whole through a temp file and a rename.
static PlatMutex caps_file_lock = PLAT_MUTEX_INIT;
static void caps_write(void) {
    const char *dir = romfs_mods_dir();
    char path[1300];
    if (!dir || snprintf(path, sizeof path, "%s/capabilities.txt", dir) >= (int)sizeof path) return;
    int kind = plat_fs_kind(dir);   // a folder, or a link to one (mods moved to another drive)
    if (kind != PLAT_FS_DIR && kind != PLAT_FS_LINK) return;   // no mods folder: no mod to show, none made for this
    static const char head[] = "# The capabilities this build registered, on or off (mod.json \"requires\", docs/mod-state.md),\n"
                               "# written by the game for XCX Setup's Mods window.\n";
    char text[sizeof head + CAPS_MAX * (sizeof caps[0] + 5)];   // a line: name, space, "off", newline
    plat_mutex_lock(&caps_file_lock);
    size_t n = sizeof head - 1;
    memcpy(text, head, n);
    plat_mutex_lock(&caps_lock);
    for (int i = 0; i < ncaps; i++) {
        int w = snprintf(text + n, sizeof text - n, "%s %s\n", caps[i], caps_on[i] ? "on" : "off");
        if (w < 0 || (size_t)w >= sizeof text - n) break;   // can't happen with the sizes above; never past the end
        n += (size_t)w;
    }
    plat_mutex_unlock(&caps_lock);
    // a reader without share-delete (XCX Setup, a virus scanner) makes the rename fail for a moment: try again
    int ok = 0;
    for (int tries = 0; !ok && tries < 5; tries++) {
        if (tries) plat_sleep_ms(20);
        ok = plat_file_write_atomic(path, text, n);
    }
    if (!ok) rt_log("mods: %s NOT written (write failed)", path);
    plat_mutex_unlock(&caps_file_lock);
}

// Written at every start, even unchanged: Setup takes a file older than the game's exe for another build's.
void mod_capabilities_publish(void) {
    plat_mutex_lock(&caps_lock);
    caps_published = 1;
    plat_mutex_unlock(&caps_lock);
    caps_write();
}

void mod_capabilities_builtin(void) {
    mod_capability_set("row-keys", 1);   // the keys of added rows made of names (docs/mod-ids.md, "Row keys")
}

void mod_capability_set(const char *name, int on) {
    if (!name || !mod_id_ok(name, (int)strlen(name)) || strlen(name) >= sizeof caps[0]) {
        rt_log("mods: capability \"%s\" not registered: not a valid name", name ? name : "");
        return;
    }
    on = !!on;
    int changed = 0, added = 0;
    plat_mutex_lock(&caps_lock);
    int i = 0;
    while (i < ncaps && strcmp(caps[i], name)) i++;
    if (i == ncaps && ncaps < CAPS_MAX) {   // a new name: unknown counted as off, so only a new one that is on changes
        snprintf(caps[ncaps], sizeof caps[0], "%s", name);
        caps_on[ncaps++] = on;
        changed = on;
        added = 1;
    } else if (i < ncaps && caps_on[i] != on) {
        caps_on[i] = on;
        changed = 1;
    }
    int published = caps_published;
    plat_mutex_unlock(&caps_lock);
    if (i >= CAPS_MAX) {
        rt_log("mods: capability %s not registered: %d at most (mods that require it stay left out)", name, CAPS_MAX);
        return;
    }
    if (added || changed) rt_log("mods: capability %s %s", name, on ? "on" : "off");
    if ((added || changed) && published) caps_write();   // registered or switched after boot: Setup sees it too
    if (changed) {
        // data tables and map pieces are read at start-up: a switch later reaches them at the next start (the Mods
        // tab shows its restart line), so a capability is best registered before the game opens its first file
        romfs_mods_reload();   // the mods that need it come in or go out at the next look at the list
    }
}

int mod_capability_on(const char *name) {
    int on = 0;
    plat_mutex_lock(&caps_lock);
    for (int i = 0; i < ncaps; i++)
        if (!strcmp(caps[i], name)) on = caps_on[i];
    plat_mutex_unlock(&caps_lock);
    return on;
}

static void why_add(char *why, size_t cap, size_t *used, const char *s, int n) {
    if (!why || !cap || *used >= cap) return;
    int w = snprintf(why + *used, cap - *used, "%s%.*s", *used ? ", " : "", n, s);
    if (w > 0) *used += (size_t)w;
    if (*used >= cap) *used = cap - 1;
}

// Only "requires" of mods/<folder>/mod.json, without a word in the log: romfs_mods.c asks at each look at the list
// and logs the mods it leaves out; the mod state's own reading of the file reports a file that is not JSON.
// A requires that is there but not a list of names counts against the mod too (2): a mistake there must not load the
// mod on a build that lacks what it needs.
int mod_requires_unmet(const char *folder, char *why, size_t cap) {
    if (why && cap) why[0] = 0;
    const char *dir = romfs_mods_dir();
    char path[1300];
    if (!dir || !folder || snprintf(path, sizeof path, "%s/%s/mod.json", dir, folder) >= (int)sizeof path) return 0;
    uint64_t size = 0;
    uint8_t *text = plat_file_read(path, &size);
    if (!text) return 0;
    J j = {(const char *)text, (const char *)text + size, 0, 0};
    if (size >= 3 && text[0] == 0xEF && text[1] == 0xBB && text[2] == 0xBF) j.p += 3;   // a UTF-8 byte order mark
    const char *k, *s;
    int kn, n, first = 1, unmet = 0, bad = 0, seen = 0;
    size_t used = 0;
    if (!jlit(&j, '{')) j.bad = 1;
    while (!j.bad && !unmet && !bad && jmember(&j, &first, &k, &kn)) {
        if (!jeq(k, kn, "requires")) {
            jskip(&j);
            continue;
        }
        seen = 1;
        int ok = jlit(&j, '[');
        if (ok && !jlit(&j, ']')) {
            do {
                if (!jstr(&j, &s, &n)) {
                    ok = 0;
                    break;
                }
                char name[64];
                if (n >= 64 || !mod_id_ok(s, n)) {   // no build registers such a name (escapes count as written)
                    ok = 0;
                    break;
                }
                snprintf(name, sizeof name, "%.*s", n, s);
                if (mod_capability_on(name)) continue;
                unmet = 1;   // unknown to this build, or off
                why_add(why, cap, &used, s, n);
            } while (jlit(&j, ','));
            if (ok && !jlit(&j, ']')) ok = 0;
        }
        if (!ok) bad = 1;
    }
    // not JSON before its requires: counted as a requires that is not a list when the text names one anywhere, so a
    // mistake elsewhere in the file never loads the mod either; with no requires in it, loaded (the mod state reports
    // the file where it reads it)
    static const char key[] = "\"requires\"";
    for (uint64_t i = 0; j.bad && !seen && !bad && i + sizeof key - 1 <= size; i++)
        bad = !memcmp(text + i, key, sizeof key - 1);
    free(text);
    if (bad && why && cap) why[0] = 0;
    return bad ? 2 : unmet;
}

int mod_state_feature(const char *feature, char *owner, size_t cap) {
    if (!enabled() || !feature) return 0;
    int found = 0;
    plat_mutex_lock(&lock);
    init_once();
    for (int i = 0; i < nmods && !found; i++)   // mods in priority order: the top one that names it
        for (int k = 0; k < mods[i].nfeatures && !found; k++)
            if (!strcmp(mods[i].features[k], feature)) {
                found = 1;
                if (owner && cap) snprintf(owner, cap, "%s", mods[i].id);
            }
    plat_mutex_unlock(&lock);
    return found;
}

int mod_state_value(const char *owner, const char *name, uint32_t *v) {
    if (!enabled()) return 0;
    plat_mutex_lock(&lock);
    const Value *e = owner && name ? val_of(owner, name, 1) : NULL;
    int ok = e != NULL;
    if (ok && v) *v = e->value;
    plat_mutex_unlock(&lock);
    return ok;
}

void mod_state_set_value(const char *owner, const char *name, uint32_t v) {
    if (!owner || !name || !enabled() || !plain(name, (int)strlen(name)) || strlen(name) >= 96) return;
    plat_mutex_lock(&lock);
    init_once();
    if (owner_on(owner)) {
        Value *e = val_of(owner, name, 1);
        if (!e || e->value != v) val_set(owner, name, 1, v);
    }
    plat_mutex_unlock(&lock);
}

uint32_t mod_state_loads(void) {
    plat_mutex_lock(&lock);
    uint32_t n = loads;
    plat_mutex_unlock(&lock);
    return n;
}

uint32_t mod_state_switches(void) {
    plat_mutex_lock(&lock);
    uint32_t n = switches;
    plat_mutex_unlock(&lock);
    return n;
}

int mod_state_current(void) {
    if (!enabled()) return 0;
    uint64_t gd = LD64(GAMEDATA_PTR);
    plat_mutex_lock(&lock);
    int cur = gd && held && LD32(gd + GD_SAVE_TIME) == stamp && !(pending[0] && pending_title) && !differ_since;
    plat_mutex_unlock(&lock);
    return cur;
}
