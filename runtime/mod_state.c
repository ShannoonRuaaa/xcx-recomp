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
//   sea or a void; the party is moved to that last position instead, with its Skells. Past the game's own land the map
//   itself is asked, with or without a state file (leave_lost_land), as the loading screen would never end where it has
//   no land. A save with no such position starts at a landing in Primordia.
// - FrontierNav sites of mods ("sites" in mod.json): the game saves a site's state (found, its probe) in its own save
//   data by site number, and a mod's site may have another number in another start (mod-ids.txt lost, another
//   computer's records). So the file records every mod site by mod id and name, with its number and its bytes in that
//   save; a load puts the bytes at the number the site has now (apply_sites), and a number whose recorded site is
//   elsewhere now goes back to "not found": a site never gets another site's state. The game reads its site table once,
//   at start-up, so the sites and their numbers are the ones of the start, whatever mods are switched later.
// - Saves that need a mod ("saves_need" in mod.json): the file lists the mods its save needs, by id, with the name and
//   version to show ("needs"). The list only grows, and stays while a mod is off or deleted.
//
// - For the runtime (mod_state.h, "Runtime values and features"): a mod's mod.json may name features ("features":
//   ["example.extra-rules"]) that runtime code turns on while that mod is enabled, and runtime code keeps
//   numbers of its own per save ("values" in a section): under such a mod's id (dormant with the mod, like its flags),
//   or under a runtime owner that is always read (mod_state_owner).
//
// XCX_MOD_STATE=0 turns it all off (mod ids then reach the game's storage, as without this file).
#include "mod_boot.h"
#include "mod_state.h"
#include "mod_variants.h"
#include "mod_ids.h"
#include "mod_in_play.h"
#include "mod_safestart.h"
#include "mod_settings.h"
#include "cfg.h"
#include "dispatch.h"
#include "fs.h"
#include "host.h"
#include "map_overlay.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include <math.h>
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
#define WORLD_GOT (MAIN_BASE + 0x1d55148ull)      // the current world: [[this]] + 0x140 (the map jump, main+0x12f960)
#define LEADER_POS (MAIN_BASE + 0x1f97ea0ull)     // a copy of the party leader's position, rewritten every frame
#define STATE_FORMAT 1
#define LOAD_WAIT_MS 60000    // how long a slot the game read may wait for the loaded game data to hold its save time
#define NEW_GAME_MS 2000      // how long a save time must differ, with no save behind it, to count as another save
// Meters from the middle of the map, each way. With the game's own map a save loads at 10400 and never ends loading at
// 10600 (measured on all four sides): a spot to go back to lies within the first, and only a save past the second is
// moved because the map has no land there.
#define OWN_LAND 10400.0f
#define FAR_LAND 10600.0f
#define JUMP_M 200.0f         // a leader that moved farther than this between two samples jumped (a map jump, a warp)
#define ZERO_TIME_MS 500      // how long the save time must be 0 in the world to say a New Game (it is for ~40 s)
#define SETTLE_MS 10000       // how long after a jump or a load the current region may still be the old place's
#define SAMPLE_MS 500         // between samples of the spot outside mod land, and checks of the enabled mods
#define MAX_REGIONS MOD_MANIFEST_REGIONS   // regions per mod in mod.json
#define MAX_FEATURES 8      // features per mod in mod.json
#define MAX_OWNERS 8        // runtime owners (mod_state_owner)

// K_COLLECT / K_COLLECT_REWARD: a mod's ITM_CollectList / collepediareward row (Decl.id = the row), whose
// Collectopedia flag is kept here under the owner's flags (mod_collect_flag)
enum { K_FLAG, K_REWARD, K_VALUE, K_COLLECT, K_COLLECT_REWARD };
#define TABLE_COLLECT 0xF18610CAu          // ITM_CollectList (murmur3 of the name)
#define TABLE_COLLECT_REWARD 0x8EDE4A54u   // collepediareward
// a mod.json entry; answer: a flag the runtime answers (mod_state.h, "Answered and heard flags"), its answer's name
// in answer_names + 1, 0 for none
typedef struct { char owner[64], name[96]; uint8_t kind; uint32_t type, id, answer; } Decl;
typedef struct {
    char id[64], version[32], features[MAX_FEATURES][64];
    char folder[65];   // its folder in the mods folder: where its settings page is ("@setting:" answers)
    uint32_t regions[MAX_REGIONS];
    int nregions, nfeatures, noptions, capoptions;
    char name[96];             // shown for it: its mod.json's "name", else its id
    int script;                // its mod.json names a script, which must run too for the mod to run
    int in_play;               // all of it switches while the game runs (mod_in_play.h)
    int saves_which;           // MOD_SAVES_*: the saves that need it, and the flag that marks one
    char saves_flag[MOD_ID_NAME];
    ModFeatureOption *options;   // malloc'd: what mod.json's "options" gives the features it names
} Mod;
typedef struct { char owner[64], name[96]; uint32_t value, gen; uint8_t runtime; } Value;   // runtime: a K_VALUE
typedef struct { char owner[64]; char *raw; } Raw;                                    // a section kept as it is

// A mod's FrontierNav site: its number, and (in a save's records) its bytes in that save
// (forgot: its data was forgotten, mod_state_forget, while the game held the bytes in state)
typedef struct { char owner[64], name[96]; uint32_t number; uint8_t state[SITE_BYTES], forgot; } Site;

// A Lua mod (mods/enabled.txt, with a mod.ini) whose mod.json says which saves need it. Its data, if any, is not on, so it
// is none of the mods above.
typedef struct { char id[65], name[96], version[32]; int saves_which; } LuaNeed;

static PlatMutex lock = PLAT_MUTEX_INIT;
static int off = -1, ready;
static Mod *mods;
static int nmods, capmods;
static char start_ids[ROMFS_MODS_MAX][64];   // the mods on at the first read of the list: those the game started with
static int nstart_ids;
static void note_start(void);
static uint32_t needs_serial = 1;   // mod_state_needs_serial
static LuaNeed *lua_needs;      // every Lua mod looked at (read_lua_needs), those that need no save too
static int nlua_needs, caplua_needs;
static ModNeed *needs;          // the mods the save the state belongs to needs ("Saves that need a mod", below)
static int nneeds, capneeds;
static int needs_unsaved;       // the list is a New Game's that no save was written of yet
static uint32_t zero_world;     // the world load a New Game was seen in (0: none), and the one whose mods were noted
static uint32_t noted_world;
static uint64_t zero_since;     // plat_now_ms since when the save time is 0 in the world (0: it isn't)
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
static char committing[8][MOD_STATE_SLOT_MAX];  // those a Commit writes the state files of right now
static int ncommitting;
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
static float seen_pos[3];       // the leader at the last sample, and the world load it was in
static uint32_t seen_world;     // (romfs_mods_world_loads)
static int seen;
static float left_pos[3];       // the leader at a world load's first sample: the old world's, until it changes
static int arriving;
static uint64_t settle_until;   // plat_now_ms until which the current region may not be the leader's (a jump, a load)
static int loading;             // a save's state is applied, its world yet to load: the leader is still the old one
static uint32_t loading_world;  // the world load that was the current one then
static uint64_t loading_until;  // plat_now_ms when that ends without a world load seen, off the title
static uint32_t outside_time;   // the save time last_outside belongs to: of the state file read or written last
static float moved_to[3];       // where a load moved the party
static int moved;               // 1 a load moved the party, 2 it stands there (for the notice)
static int moved_waits;         // samples in the world since, with the party elsewhere
static uint32_t moved_time;     // the save time of the save it was
// Where the party goes when no spot outside mod land is known: FrontierNav site 106's landing in Primordia, reachable
// from the story's start.
static const float landmark[3] = {-3866.49f, 127.62f, 5675.54f};
static char save_dir[1100];
static char runtime_owners[MAX_OWNERS][64];   // mod_state_owner: sections always read, whatever mods are on
static int nruntime_owners;
static uint32_t loads;          // bumped whenever the state is replaced (mod_state_loads)
static uint32_t forgets;        // bumped by each mod_state_forget, once what it drops is gone (mod_state_forgets)
static uint32_t save_loads;     // the same for a save alone, not a change of the enabled mods (mod_state_save_loads)
static uint32_t switches;       // bumped when the enabled mods change (mod_state_switches). These two are read every frame, without the lock
static _Thread_local uint32_t cur_reward;   // the mod reward row this thread's grant tested last (0: a game row)

static void save_loaded(void) {   // under the lock
    loads++;
    __atomic_fetch_add(&save_loads, 1, __ATOMIC_RELEASE);
}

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
// Any finite JSON number (an option's value); anything else is a format error.
static double jdouble(J *j) {
    jws(j);
    char buf[48];
    int n = 0;
    while (j->p < j->end && n < 47 && strchr("+-0123456789.eE", *j->p)) buf[n++] = *j->p++;
    buf[n] = 0;
    char *e;
    double v = strtod(buf, &e);
    if (!n || *e || v != v || v > 1e300 || v < -1e300) j->bad = 1;
    if (j->p < j->end && strchr("+-0123456789.eE", *j->p)) j->bad = 1;   // longer than this reader takes
    return v;
}
// The literal null (an option a mod turns off).
static int jnull(J *j) {
    jws(j);
    if (j->end - j->p >= 4 && !memcmp(j->p, "null", 4)) { j->p += 4; return 1; }
    return 0;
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
    free(m->options);
    m->options = NULL;
    m->noptions = 0;
    free(m->places);
    m->places = NULL;
    m->nplaces = 0;
}

static int page_id_ok(const char *s, int n);
static ModSettingValue setting_value;   // runtime/mod_data_pages.c's mod_data_page_value, once installed
// "@setting:<field>" or "@setting:<field>=<option>" (s, n bytes), as an option value or a flag's answer names a field
// of the mod's own settings page. 1 when it has that shape.
static int setting_ok(const char *s, int n) {
    if (n <= 9 || memcmp(s, "@setting:", 9)) return 0;
    s += 9, n -= 9;
    int eq = 0;
    while (eq < n && s[eq] != '=') eq++;
    return page_id_ok(s, eq) && (eq == n || page_id_ok(s + eq + 1, n - eq - 1));
}
// A flag's "answer" (mod_state.h, "Answered and heard flags"): "never" (reads 0), "always" (reads 1), the name of
// an answer runtime code registers (mod_state_answer): the mod id rule with a '.' in it, "<feature>.<what>", or
// "@setting:<field>[=<option>]" (the mod's settings page, read at each test). Any other answer still makes the flag
// answered, reading 0 (manifest_read).
static int answer_ok(const char *s, int n) {
    if (jeq(s, n, "never") || jeq(s, n, "always") || setting_ok(s, n)) return 1;
    return mod_id_ok(s, n) && memchr(s, '.', (size_t)n) && s[n - 1] != '.';
}

// One option's value: a number, a list of up to MOD_OPTION_VALUES numbers, or null. 1 when read, 0 when the list was
// longer, -1 for any other value (j->bad may then be set; the caller skips the value). Further kinds of value (a
// string naming where the value comes from) go here.
static int read_option_value(J *j, ModFeatureOption *o) {
    int fits = 1;
    o->n = 0;
    if (jnull(j)) return 1;
    jws(j);
    if (j->p < j->end && *j->p != '[' && *j->p != '-' && (*j->p < '0' || *j->p > '9')) return -1;
    if (jlit(j, '[')) {
        if (jlit(j, ']')) return 1;
        do {
            double v = jdouble(j);
            if (o->n < MOD_OPTION_VALUES) o->v[o->n++] = v;
            else fits = 0;
        } while (!j->bad && jlit(j, ','));
        if (!j->bad && !jlit(j, ']')) j->bad = 1;
        return j->bad ? -1 : fits;
    }
    o->v[0] = jdouble(j);
    o->n = 1;
    return j->bad ? -1 : 1;
}

// A settings page's field or option id: the rule of runtime/mod_page.c id_ok, which allows 64 bytes.
static int page_id_ok(const char *s, int n) {
    if (n <= 0 || n > 64 || s[0] < 'a' || s[0] > 'z') return 0;
    for (int i = 0; i < n; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || (s[i] && strchr("._-", s[i])))) return 0;
    return 1;
}
// An option value "@setting:<field>" or "@setting:<field>=<option>": a field of the mod's own settings page, looked up
// when the feature asks (mod_state_option). 1 read, -1 any other string (j->p is then past it).
static int read_option_setting(J *j, ModFeatureOption *o, const char *folder) {
    const char *s;
    int n;
    if (!jstr(j, &s, &n) || !setting_ok(s, n) || !jcopy(o->setting, sizeof o->setting, s + 9, n - 9) ||
        !jcopy(o->page, sizeof o->page, folder, (int)strlen(folder))) return -1;
    o->n = 1;
    return 1;
}

// "options": {"<feature>": {"<key>": <value>, ...}, ...}: what the mod tunes in the features it names (read_manifest
// keeps those of features it names). The feature checks the values itself; here only their shape. Options are only
// tuning: one this build can't read is left out with a log line, and the rest of the file is read as usual. Only JSON
// that isn't JSON makes the file unreadable.
static void read_options(J *j, ModManifest *m, const char *folder) {
    const char *k, *s;
    int kn, n, first = 1;
    jws(j);
    if (!jlit(j, '{')) {
        jskip(j);
        if (!j->bad) say(m, "mods: %s/mod.json: \"options\" left out: not an object", folder);
        return;
    }
    while (!j->bad && jmember(j, &first, &k, &kn)) {
        char feature[64];
        int ok = mod_id_ok(k, kn) && jcopy(feature, sizeof feature, k, kn);
        jws(j);
        if (!ok || !jlit(j, '{')) {
            jskip(j);
            if (!j->bad)
                say(m, "mods: %s/mod.json: options for \"%.*s\" left out: %s", folder,
                    plain(k, kn) ? (kn < 64 ? kn : 64) : 0, k, ok ? "not an object" : "not a feature's id");
            continue;
        }
        int f2 = 1;
        while (!j->bad && jmember(j, &f2, &s, &n)) {
            ModFeatureOption o;
            memset(&o, 0, sizeof o);
            snprintf(o.feature, sizeof o.feature, "%s", feature);
            int key_ok = plain(s, n) && jcopy(o.key, sizeof o.key, s, n);
            J at = *j;
            jws(j);
            int r = !key_ok ? -1 : j->p < j->end && *j->p == '"' ? read_option_setting(j, &o, folder)
                                                                  : read_option_value(j, &o);
            if (r < 0) {
                *j = at;
                jskip(j);
                if (!j->bad)
                    say(m, "mods: %s/mod.json: option %s.%.*s left out: %s", folder, feature,
                        plain(s, n) ? (n < 32 ? n : 32) : 0, s,
                        key_ok ? "not a number, a list of numbers, null or \"@setting:<field>[=<option>]\"" : "a key of at most 31 bytes without "
                        "quotes, backslashes or control characters");
                continue;
            }
            if (!r) {
                say(m, "mods: %s/mod.json: option %s.%s left out (%d numbers at most)", folder, o.feature, o.key,
                    MOD_OPTION_VALUES);
                continue;
            }
            int same = 0;
            while (same < m->noptions && (strcmp(m->options[same].feature, o.feature) ||
                                          strcmp(m->options[same].key, o.key))) same++;
            if (same < m->noptions) {   // a key given twice: the last counts, as JSON readers take it
                m->options[same] = o;
                continue;
            }
            if (m->noptions >= MOD_OPTIONS) {
                say(m, "mods: %s/mod.json: option %s.%s left out (%d options at most)", folder, o.feature, o.key,
                    MOD_OPTIONS);
                continue;
            }
            ModFeatureOption *q = realloc(m->options, (size_t)(m->noptions + 1) * sizeof *q);
            if (!q) rt_fatal("mod state: out of memory");
            m->options = q;
            m->options[m->noptions++] = o;
        }
    }
}

// A variant's folder: "variants/" and 1 to 3 more parts, lower case letters, digits, '.', '_', '-', each starting with
// a letter or digit and not ending in '.' (Windows drops it), none a Windows device name (con, aux, com1 ...: Windows
// opens the device instead). Installers keep variants/ beside romfs/ (MOD_ROOT, runtime/mod_zip.h).
static int variant_path_ok(const char *s, int n) {
    if (n <= 9 || n >= MOD_VARIANT_PATH || memcmp(s, "variants/", 9)) return 0;
    int parts = 0;
    for (int i = 0; i < n;) {
        int e = i;
        while (e < n && s[e] != '/') e++;
        if (e == i || s[e - 1] == '.' || !((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9'))) return 0;
        for (int k = i; k < e; k++)
            if (!((s[k] >= 'a' && s[k] <= 'z') || (s[k] >= '0' && s[k] <= '9') || strchr("._-", s[k]))) return 0;
        int stem = 0;
        while (i + stem < e && s[i + stem] != '.') stem++;
        if ((stem == 3 && (!memcmp(s + i, "con", 3) || !memcmp(s + i, "prn", 3) || !memcmp(s + i, "aux", 3) ||
                           !memcmp(s + i, "nul", 3))) ||
            (stem == 4 && (!memcmp(s + i, "com", 3) || !memcmp(s + i, "lpt", 3)) && s[i + 3] >= '1' && s[i + 3] <= '9'))
            return 0;
        if (++parts > 4) return 0;
        i = e + 1;
        if (e < n && i == n) return 0;   // a trailing '/'
    }
    return 1;
}

// "variants": [{"when": "<field>=<option>", "romfs": "<folder>"}, ...] (docs/mod-settings.md, "Variants"). Anything this
// build can't read is kept in m->variants_bad and the value skipped as a whole: the mod is then left out
// (runtime/mod_whole.c), never used without the files it meant for a setting.
static void read_variants(J *j, ModManifest *m) {
    const char *at = (jws(j), j->p), *s, *k;
    int n, kn;
    char bad[160] = "";
    m->nvariants = 0;
    if (!jlit(j, '[')) snprintf(bad, sizeof bad, "it is not a list");
    else if (!jlit(j, ']')) {
        do {
            ModVariant v = {"", ""};
            int first = 1;
            if (m->nvariants >= MOD_MANIFEST_VARIANTS) {
                snprintf(bad, sizeof bad, "more than %d variants", MOD_MANIFEST_VARIANTS);
                break;
            }
            if (!jlit(j, '{')) {
                snprintf(bad, sizeof bad, "variant %d is not an object", m->nvariants + 1);
                break;
            }
            while (!bad[0] && !j->bad && jmember(j, &first, &k, &kn)) {
                if ((jeq(k, kn, "when") || jeq(k, kn, "romfs")) && jstr(j, &s, &n)) {
                    if (jeq(k, kn, "romfs") && variant_path_ok(s, n)) jcopy(v.romfs, sizeof v.romfs, s, n);
                    else if (jeq(k, kn, "romfs")) snprintf(bad, sizeof bad, "variant %d's romfs \"%.*s\" is not a folder "
                                                          "variants/<name> (lower case, at most 4 parts)",
                                                          m->nvariants + 1, n > 60 ? 60 : n, s);
                    else {
                        int eq = 0;
                        while (eq < n && s[eq] != '=') eq++;
                        if (eq < n && page_id_ok(s, eq) && page_id_ok(s + eq + 1, n - eq - 1)) jcopy(v.when, sizeof v.when, s, n);
                        else snprintf(bad, sizeof bad, "variant %d's when \"%.*s\" is not \"<field>=<option>\"",
                                      m->nvariants + 1, n > 60 ? 60 : n, s);
                    }
                } else if (kn > 2 && !memcmp(k, "x-", 2)) {
                    jskip(j);   // the author's own
                } else {
                    snprintf(bad, sizeof bad, "variant %d has \"%.*s\", which is not when or romfs", m->nvariants + 1,
                             kn > 40 ? 40 : kn, k);
                }
            }
            if (!bad[0] && !j->bad && (!v.when[0] || !v.romfs[0]))
                snprintf(bad, sizeof bad, "variant %d needs both when and romfs", m->nvariants + 1);
            if (!bad[0] && !j->bad) m->variants[m->nvariants++] = v;
        } while (!bad[0] && !j->bad && jlit(j, ','));
        if (!bad[0] && !j->bad && !jlit(j, ']')) j->bad = 1;
    }
    if (!bad[0] && j->bad) snprintf(bad, sizeof bad, "it is not a list of {\"when\", \"romfs\"} objects");
    if (bad[0]) {
        snprintf(m->variants_bad, sizeof m->variants_bad, "%s", bad);
        m->nvariants = 0;
        j->bad = 0;
        j->p = at;
        jskip(j);   // the value as a whole, so the file's other keys are still read
    }
}

// A string member of saves_need into out, as written; any other value is skipped. 1 when it was a string that fits.
static int need_string(J *j, char *out, size_t cap) {
    const char *s;
    int n;
    jws(j);
    if (j->p >= j->end || *j->p != '"') {
        jskip(j);
        return 0;
    }
    return jstr(j, &s, &n) && jcopy(out, cap, s, n);
}

// "saves_need": {"which": "every" | "new" | "marked" | "none", "flag": "<name>", "text": "..."}: which saves need this mod
// (docs/mod-state.md, "Saves that need a mod"). One this build can't use is left out with the reason in m->saves_bad, and
// the rest of the file is read as usual. That the flag is one of the mod's own is checked at the end of the file
// (check_saves_need): "flags" may come after it.
static void read_saves_need(J *j, ModManifest *m, const char *folder) {
    const char *k;
    char which[16] = "";
    int kn, first = 1, flag = 0;
    m->saves_which = MOD_SAVES_NONE;
    m->saves_flag[0] = m->saves_text[0] = m->saves_bad[0] = 0;
    if (!jlit(j, '{')) {
        jskip(j);
        snprintf(m->saves_bad, sizeof m->saves_bad, "it is not an object");
        return;
    }
    while (!j->bad && jmember(j, &first, &k, &kn)) {
        if (jeq(k, kn, "which")) {
            if (!need_string(j, which, sizeof which)) snprintf(which, sizeof which, "?");
        } else if (jeq(k, kn, "flag")) {
            flag = 1;
            if (!need_string(j, m->saves_flag, sizeof m->saves_flag)) m->saves_flag[0] = 0;
        } else if (jeq(k, kn, "text")) {
            if (need_string(j, m->saves_text, sizeof m->saves_text)) continue;
            m->saves_text[0] = 0;   // only words: the saves are kept safe without them
            if (!j->bad)
                say(m, "mods: %s/mod.json: the text of \"saves_need\" left out: not a string of at most %d bytes", folder,
                    MOD_SAVES_TEXT - 1);
        } else {
            jskip(j);
        }
    }
    int w = !strcmp(which, "every") ? MOD_SAVES_EVERY : !strcmp(which, "new") ? MOD_SAVES_NEW
            : !strcmp(which, "marked") ? MOD_SAVES_MARKED : MOD_SAVES_NONE;
    const int none = !strcmp(which, "none");   // the mod's word that saves keep working without it: only the catalog shows it
    if (!w && !none) snprintf(m->saves_bad, sizeof m->saves_bad, "its \"which\" is not \"every\", \"new\", \"marked\" or \"none\"");
    else if (w == MOD_SAVES_MARKED && !m->saves_flag[0])
        snprintf(m->saves_bad, sizeof m->saves_bad, "\"marked\" needs a \"flag\", one of the mod's own");
    else if (w != MOD_SAVES_MARKED && flag)
        snprintf(m->saves_bad, sizeof m->saves_bad, "a \"flag\" goes with \"marked\" only");
    else m->saves_which = w;
}

// The end of the file: the flag that marks a save must be one of the mod's own that the mod state keeps with the save.
static void check_saves_need(ModManifest *m, const char *folder) {
    if (m->saves_which == MOD_SAVES_MARKED) {
        const ModIdDecl *d = NULL;
        for (int i = 0; i < m->n && !d; i++)
            if (m->decls[i].kind == BDAT_ID_FLAG && !strcmp(m->decls[i].name, m->saves_flag)) d = &m->decls[i];
        if (!d) snprintf(m->saves_bad, sizeof m->saves_bad, "the mod declares no flag \"%.95s\"", m->saves_flag);
        else if (d->answer[0])
            snprintf(m->saves_bad, sizeof m->saves_bad, "flag \"%.95s\" has an answer, so no save keeps it", m->saves_flag);
        else if (!strncmp(d->name, "collect/", 8) || !strncmp(d->name, "collect-reward/", 15))
            snprintf(m->saves_bad, sizeof m->saves_bad, "flag \"%.95s\" is not kept by its name", m->saves_flag);
    }
    if (!m->saves_bad[0]) return;
    m->saves_which = MOD_SAVES_NONE;
    say(m, "mods: %s/mod.json: \"saves_need\" left out: %s", folder, m->saves_bad);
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
    if (size >= 3 && !memcmp(text, "\xEF\xBB\xBF", 3)) j.p += 3;   // a byte order mark, as Notepad writes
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
        } else if (jeq(k, kn, "options")) {
            read_options(&j, m, folder);
        } else if (jeq(k, kn, "variants")) {
            read_variants(&j, m);
        } else if (jeq(k, kn, "saves_need")) {
            read_saves_need(&j, m, folder);
        } else if (jeq(k, kn, "name")) {   // only shown: one the state file can't hold as written is as none
            if (!need_string(&j, m->name, sizeof m->name) || !plain(m->name, (int)strlen(m->name))) m->name[0] = 0;
        } else if (jeq(k, kn, "script")) {   // the Lua host reads it itself; here only that there is one
            char script[64];
            m->script = need_string(&j, script, sizeof script) && strlen(script) > 4 &&
                        !strcmp(script + strlen(script) - 4, ".lua");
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
                        } else if (kind == BDAT_ID_FLAG && jeq(k2, kn2, "answer")) {
                            // a flag the runtime answers, never stored. A value this build can't use still makes it
                            // one (it reads 0, as an answer nobody registered): kept as a plain flag, a value stored
                            // at its name or number could read 1 where the mod needs 0
                            jws(&j);
                            int is_str = j.p < j.end && *j.p == '"';
                            if (is_str && jstr(&j, &s, &n) && plain(s, n) && n < (int)sizeof d.answer)
                                jcopy(d.answer, sizeof d.answer, s, n);
                            else {
                                if (!is_str) jskip(&j);
                                snprintf(d.answer, sizeof d.answer, "?");   // no answer can be registered by this name
                            }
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
                if (d.answer[0] && !answer_ok(d.answer, (int)strlen(d.answer)) && plain(d.name, (int)strlen(d.name)))
                    say(m, "mods: %s/mod.json: flag \"%s\": its answer is not \"never\", \"always\", "
                        "\"<feature>.<name>\" or \"@setting:<field>[=<option>]\" (at most %d bytes); the flag reads 0 "
                        "and is never stored", folder, d.name, MOD_ID_ANSWER - 1);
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
    check_saves_need(m, folder);
    return 1;
}
int mod_manifest_read(const char *folder, ModManifest *m) { return manifest_read(folder, m, 0); }
int mod_manifest_look(const char *folder, ModManifest *m) { return manifest_read(folder, m, 1); }

// The answers the enabled mods' flags name (Decl.answer - 1), each once; logged: "nobody answers it" was said.
typedef struct { char name[MOD_ID_ANSWER]; uint8_t logged; } AnswerName;
static AnswerName *answer_names;
static int nanswer_names, capanswer_names;
static uint32_t answer_index(const char *name) {
    for (int i = 0; i < nanswer_names; i++)
        if (!strcmp(answer_names[i].name, name)) return (uint32_t)(i + 1);
    answer_names = grow(answer_names, &capanswer_names, nanswer_names + 1, sizeof *answer_names);
    AnswerName *a = &answer_names[nanswer_names++];
    snprintf(a->name, sizeof a->name, "%s", name);
    a->logged = 0;
    return (uint32_t)nanswer_names;
}

// Region e of mod id was given number num: the discovery flag the region gets when its region row names none (type 1,
// 0xFE00 + num: runtime/regions.c region_flag) is the mod's "discovered/<region>", as if its mod.json declared it. The
// region keeps it under another number, and the next region given this number doesn't start found. A flag the mod
// declares by that name is this one too: they share the value (docs/mod-state.md says so).
static void region_found_flag(const char *id, const ModIdDecl *e, uint32_t num) {
    Decl d = {{0}, {0}, K_FLAG, 1, MOD_REGION_FOUND(num), 0};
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
    snprintf(m.folder, sizeof m.folder, "%s", folder);
    snprintf(m.name, sizeof m.name, "%s", mf.name[0] ? mf.name : mf.id);
    snprintf(m.saves_flag, sizeof m.saves_flag, "%s", mf.saves_flag);
    m.saves_which = mf.saves_which;
    char path[1300];
    if (mf.script)   // with a mod.ini too the script is a package of its own, turned on by itself (mod_package.c)
        m.script = snprintf(path, sizeof path, "%s/%s/mod.ini", romfs_mods_dir(), folder) < (int)sizeof path && !plat_file_exists(path);
    m.in_play = snprintf(path, sizeof path, "%s/%s", romfs_mods_dir(), folder) < (int)sizeof path && mod_in_play(path);
    if (mod_on(m.id)) {
        rt_log("mods: %s/mod.json: id %s is another enabled mod's; this one's state is left out", folder, m.id);
        mod_manifest_free(&mf);
        return;
    }
    for (int i = 0; i < mf.nfeatures && m.nfeatures < MAX_FEATURES; i++)
        snprintf(m.features[m.nfeatures++], sizeof m.features[0], "%s", mf.features[i]);
    for (int i = 0; i < mf.noptions; i++) {
        int named = 0;
        for (int k = 0; k < m.nfeatures && !named; k++) named = !strcmp(m.features[k], mf.options[i].feature);
        if (!named) {
            rt_log("mods: %s/mod.json: option %s.%s left out: the mod doesn't name that feature", folder,
                   mf.options[i].feature, mf.options[i].key);
            continue;
        }
        m.options = grow(m.options, &m.capoptions, m.noptions + 1, sizeof *m.options);
        m.options[m.noptions++] = mf.options[i];
    }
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
            Decl d = {{0}, {0}, (uint8_t)(reward ? K_COLLECT_REWARD : K_COLLECT), 0, num, 0};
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
        if (e->kind != BDAT_ID_REGION && !(e->kind == BDAT_ID_FLAG && e->answer[0]) &&   // answered: never stored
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
        Decl d = {{0}, {0}, (uint8_t)(e->kind == BDAT_ID_REWARD ? K_REWARD : K_FLAG), e->type, num, 0};
        snprintf(d.owner, sizeof d.owner, "%s", m.id);
        snprintf(d.name, sizeof d.name, "%s", e->name);
        if (e->kind == BDAT_ID_FLAG && e->answer[0]) d.answer = answer_index(e->answer);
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
    int answered = 0, from_page = 0;
    for (int i = before; i < ndecls; i++) {
        answered += decls[i].answer != 0;
        from_page |= decls[i].answer && !strncmp(answer_names[decls[i].answer - 1].name, "@setting:", 9);
    }
    // a flag answered from the settings page: the page is read now, with the mods, not at the game's first test of it
    if (from_page && setting_value) setting_value(folder, "", NULL, NULL, NULL, 0);
    // a region's own discovery flag shares the value of a flag the mod declares by that name (region_found_flag): an
    // answer that flag has is the region flag's too
    for (int i = before; i < ndecls; i++)
        for (int k = before; k < ndecls && decls[i].kind == K_FLAG && !decls[i].answer; k++)
            if (k != i && decls[k].kind == K_FLAG && decls[k].answer && !strcmp(decls[k].name, decls[i].name))
                decls[i].answer = decls[k].answer;
    rt_log("mods: %s (%s, version %s): %d flag(s) and reward(s) in the mod state, %d region(s), %d feature(s), %d "
           "option(s), %d answered flag(s)", m.id, folder, m.version[0] ? m.version : "-",
           ndecls - before - found - answered, m.nregions, m.nfeatures, m.noptions, answered);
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

static uint32_t features_version;   // mod_state_features_version
static void read_manifests(const char *list) {
    for (int i = 0; i < nmods; i++) free(mods[i].options);
    nmods = ndecls = nanswer_names = 0;
    __atomic_store_n(&manifests_ids, mod_ids_generation(), __ATOMIC_RELAXED);
    if (!list) return;
    char *copy = strdup(list), *save = NULL;
    if (!copy) rt_fatal("mod state: out of memory");
    for (char *line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save))
        if (*line != '#') read_manifest(line);
    free(copy);
}
static void load_manifests(const char *list) {
    read_manifests(list);
    __atomic_add_fetch(&features_version, 1, __ATOMIC_RELEASE);   // after: who sees the new number gets the new answer
}
uint32_t mod_state_features_version(void) { return __atomic_load_n(&features_version, __ATOMIC_ACQUIRE); }

static void init_once(void) {
    if (ready) return;
    ready = 1;
    enabled_list = read_enabled_list();
    load_manifests(enabled_list);
    note_start();
    sites_known = 1;   // the game's site table is merged right after, from the same list, and never read again
}

// ---- stored values
// The stored value of (owner, name) among the game's flags and marks (runtime 0) or the runtime's values (1); NULL
// when none. The two never share an entry, so a value named like one of the mod's flags stays apart from it.
// Found by a hash of all three, as a mod may keep thousands: the game's flag tests, a load and a save each look up one after another.
static uint32_t *val_at;        // places in vals + 1, 0 a free one; a power of 2, never more than half full
static uint32_t val_places;
static int val_listed;          // 0: vals moved, so the places are made anew at the next look
static uint32_t val_hash(const char *owner, const char *name, int runtime) {
    uint32_t h = 2166136261u ^ (uint32_t)runtime;
    for (; *owner; owner++) h = (h ^ (uint8_t)*owner) * 16777619u;
    h = (h ^ 0xffu) * 16777619u;
    for (; *name; name++) h = (h ^ (uint8_t)*name) * 16777619u;
    return h ^ h >> 15;
}
static void val_list(int i) {
    uint32_t at = val_hash(vals[i].owner, vals[i].name, vals[i].runtime) & (val_places - 1);
    while (val_at[at]) at = (at + 1) & (val_places - 1);
    val_at[at] = (uint32_t)i + 1;
}
static Value *val_of(const char *owner, const char *name, int runtime) {
    if (!nvals) return NULL;
    if (!val_listed) {
        uint32_t places = 256;
        while (places < (uint32_t)nvals * 4) places *= 2;
        if (places != val_places) {
            free(val_at);
            if (!(val_at = malloc(places * sizeof *val_at))) rt_fatal("mod state: out of memory");
            val_places = places;
        }
        memset(val_at, 0, places * sizeof *val_at);
        for (int i = 0; i < nvals; i++) val_list(i);
        val_listed = 1;
    }
    for (uint32_t at = val_hash(owner, name, runtime) & (val_places - 1); val_at[at]; at = (at + 1) & (val_places - 1)) {
        Value *e = &vals[val_at[at] - 1];
        if (e->runtime == runtime && !strcmp(e->owner, owner) && !strcmp(e->name, name)) return e;
    }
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
        if (val_listed && (uint32_t)nvals * 2 <= val_places) val_list(nvals - 1);
        else val_listed = 0;
    }
    e->value = v;
    e->gen = g;
}
static void val_set(const char *owner, const char *name, int runtime, uint32_t v) {
    val_put(owner, name, runtime, v, gen);
}

// The (owner, name) of a mod id: its declaration (returned), or "_undeclared" with the number, so nothing a mod sets is
// lost (NULL).
static const Decl *name_of(uint8_t kind, uint32_t type, uint32_t id, char owner[64], char name[96]) {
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
        return NULL;   // a Collectopedia mark: never answered
    }
    const Decl *d = decl_of(kind, type, id);
    if (d) {
        snprintf(owner, 64, "%s", d->owner);
        snprintf(name, 96, "%s", d->name);
        return d;
    }
    snprintf(owner, 64, "_undeclared");
    if (kind == K_REWARD) snprintf(name, 96, "reward/%u", id);
    else snprintf(name, 96, "flag/%u/%u", type, id);
    static int logged;
    if (logged < 8) {
        logged++;
        rt_log("mods: %s is in the mods' range but no enabled mod declares it (kept under _undeclared)", name);
    }
    return NULL;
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
// The version each mod's section of the save that loaded last was written by (mod_state_saved_version), under lock.
enum { SAVED_VERSIONS = 64 };
static struct { char owner[64], version[32]; } saved_versions[SAVED_VERSIONS];
static int nsaved_versions;

static void clear_state(uint32_t g) {
    nsaved_versions = 0;
    int n = 0;
    for (int i = 0; i < nvals; i++)
        if (vals[i].gen >= g) vals[n++] = vals[i];
    nvals = n, val_listed = 0;
    while (nraws) drop_raw(nraws - 1);
    nsite_recs = 0;
    for (int i = 0; i < nsites; i++) sites[i].forgot = 0;
    nneeds = 0;
    needs_unsaved = 0;
    have_player = 0;   // the spot outside mod land stays: it is where the player was this session, not the save's
    player_owner[0] = 0;
}

// Anything of any mod: a mod with a mod.json, a stored value, a kept section or a site (the lock held, or the present
// thread).
static int active(void) { return nmods || nvals || nraws || nsites || nsite_recs || nneeds; }

// ---- saves that need a mod (docs/mod-state.md)
// "saves_need" of a mod's mod.json says which saves need it. The list lives in the slot's state file ("needs"), so it
// goes wherever the save goes. It is worked out as a save is written: what the save already needed, plus each running
// mod whose "which" applies. It only grows, and it stays while a mod is off or deleted.
static ModNeed *need_of(ModNeed *list, int n, const char *id) {
    for (int i = 0; i < n; i++)
        if (!strcmp(list[i].id, id)) return &list[i];
    return NULL;
}
// Puts a mod in a list, or gives it the name and version it has now.
static void need_put(ModNeed **list, int *n, int *cap, const char *id, const char *name, const char *version) {
    ModNeed *e = need_of(*list, *n, id);
    if (!e) {
        *list = grow(*list, cap, *n + 1, sizeof **list);
        e = &(*list)[(*n)++];
        snprintf(e->id, sizeof e->id, "%s", id);
    }
    snprintf(e->name, sizeof e->name, "%s", name);
    snprintf(e->version, sizeof e->version, "%s", version);
}

// The mods on now started with the game: noted from the first read of the list until the title's first file. The list can be
// read before the boot has registered every capability (a Lua mod's script asks for a flag, say), and a mod left out then
// but let in before the game's tables are read is one the game starts with.
static void note_start(void) {
    for (int i = 0; i < nmods; i++) {
        int known = nstart_ids >= ROMFS_MODS_MAX;
        for (int k = 0; k < nstart_ids && !known; k++) known = !strcmp(start_ids[k], mods[i].id);
        if (!known) snprintf(start_ids[nstart_ids++], sizeof start_ids[0], "%s", mods[i].id);
    }
}

// mods/enabled.txt, the Lua mods' own list, names the id.
static int lua_listed(const char *id) {
    char path[1300];
    uint64_t size;
    const char *dir = romfs_mods_dir();
    if (!dir || snprintf(path, sizeof path, "%s/enabled.txt", dir) >= (int)sizeof path) return 0;
    char *text = plat_file_exists(path) ? (char *)plat_file_read(path, &size) : NULL;
    int found = 0;
    for (const char *p = text; p && *p && !found; p += strspn(p, "\r\n")) {
        size_t n = strcspn(p, "\r\n"), k = n;
        while (k && (p[k - 1] == ' ' || p[k - 1] == '\t')) k--;
        found = k == strlen(id) && !memcmp(p, id, k);
        p += n;
    }
    free(text);
    return found;
}

// A Lua mod's script runs in this start; one stopped by a fault counts, as its mod is on until the next start. Until the
// Lua host has listed its mods, one that is on counts as running, so no save is said to miss it in the first seconds.
static int lua_runs(const char *id) {
    if (!mod_ui_host_started()) return lua_listed(id);
    int s = mod_ui_status(id);
    return s == MOD_LOADED || s == MOD_STARTING || s == MOD_FAULTED;
}
// A mod that is on (one of mods) runs: it was on when the game started, as its tables are read only then, or all of it
// switches in play. Its script, when it is one mod with it, must run too.
static int mod_runs(const Mod *m) {
    int in = m->in_play;
    for (int i = 0; i < nstart_ids && !in; i++) in = !strcmp(start_ids[i], m->id);
    return in && (!m->script || !mod_ui_host_started() || lua_runs(m->folder));
}
// A Lua package that is on by itself: with a mod.ini. (One described by its mod.json is on together with its data, so it
// is one of mods, or it is left out.) Reads the mods folder.
static int lua_alone(const char *id) {
    char ini[1300];
    const char *dir = romfs_mods_dir();
    return dir && lua_runs(id) && snprintf(ini, sizeof ini, "%s/%s/mod.ini", dir, id) < (int)sizeof ini &&
           plat_file_exists(ini);
}

// Reads the mod.json of the Lua mods that run and are none of mods, each once per start: the scripts are the start's.
// Without the lock held (it reads files).
static void read_lua_needs(void) {
    char ids[MOD_UI_MAX][65];
    int n = mod_ui_running(ids, MOD_UI_MAX);
    for (int i = 0; i < n; i++) {
        int known = 0;
        plat_mutex_lock(&lock);
        init_once();
        for (int k = 0; k < nmods && !known; k++) known = !strcmp(mods[k].folder, ids[i]);
        for (int k = 0; k < nlua_needs && !known; k++) known = !strcmp(lua_needs[k].id, ids[i]);
        plat_mutex_unlock(&lock);
        if (known) continue;
        LuaNeed e = {{0}, {0}, {0}, MOD_SAVES_NONE};
        snprintf(e.id, sizeof e.id, "%s", ids[i]);
        ModManifest mf;
        if (lua_alone(ids[i]) && mod_id_ok(ids[i], (int)strlen(ids[i])) && mod_manifest_read(ids[i], &mf) == 1) {
            snprintf(e.name, sizeof e.name, "%.95s", mf.name[0] ? mf.name : ids[i]);
            snprintf(e.version, sizeof e.version, "%s", mf.version);
            e.saves_which = mf.saves_which;
            if (e.saves_which == MOD_SAVES_MARKED) {   // flags are kept for the mods of romfs-enabled.txt only
                rt_log("mods: %s/mod.json: \"saves_need\" left out: the mod's flags are kept only while its data is on "
                       "(romfs-enabled.txt)", ids[i]);
                e.saves_which = MOD_SAVES_NONE;
            }
            mod_manifest_free(&mf);
        }
        plat_mutex_lock(&lock);
        lua_needs = grow(lua_needs, &caplua_needs, nlua_needs + 1, sizeof *lua_needs);
        lua_needs[nlua_needs++] = e;
        plat_mutex_unlock(&lock);
    }
}

// The flag that marks a save as this mod's is set now.
static int marked_now(const Mod *m) {
    if (m->saves_which != MOD_SAVES_MARKED) return 0;
    const Value *v = val_of(m->id, m->saves_flag, 0);
    return v && v->value;
}

// The running mods that need the save the game holds, into its list, the lock held (read_lua_needs before it). At a save:
// every, and marked with the flag set. new_game: new. A mod the list has already gets its name and version of now.
static void add_needs(int new_game) {
    for (int i = 0; i < nmods; i++) {
        const Mod *m = &mods[i];
        int add = new_game ? m->saves_which == MOD_SAVES_NEW : m->saves_which == MOD_SAVES_EVERY || marked_now(m);
        if ((add || need_of(needs, nneeds, m->id)) && mod_runs(m))
            need_put(&needs, &nneeds, &capneeds, m->id, m->name, m->version);
    }
    for (int i = 0; i < nlua_needs; i++) {
        const LuaNeed *m = &lua_needs[i];
        int add = m->saves_which == (new_game ? MOD_SAVES_NEW : MOD_SAVES_EVERY);
        if ((add || need_of(needs, nneeds, m->id)) && m->name[0] && !mod_on(m->id) && lua_runs(m->id))
            need_put(&needs, &nneeds, &capneeds, m->id, m->name, m->version);
    }
}

// A slot's data file as the list names it, "<size>-<fnv64>": the save is encrypted, so this is what ties the list to it.
// 1 read, 0 there is no such file, -1 it can't be read (id is then ""). Without the lock when a save is written: it
// reads the whole file (about 700 KB, 5 ms or less).
#define SLOT_ID 40
static int slot_id(const char *dir, const char *slot, char id[SLOT_ID]) {
    char path[1300];
    uint64_t size = 0;
    id[0] = 0;
    if (snprintf(path, sizeof path, "%s/sts/game/%s", dir, slot) >= (int)sizeof path) return -1;
    if (!plat_file_exists(path)) return 0;
    char *data = (char *)plat_file_read(path, &size);
    if (!data) return -1;
    snprintf(id, SLOT_ID, "%llu-%016llx", (unsigned long long)size, (unsigned long long)fnv64(data, (size_t)size));
    free(data);
    return 1;
}

// ---- answered and heard flags (mod_state.h)
// Mod flags: hooks that may answer or take any mod flag, and the answers mod.json's "answer" names. Registered at
// boot and only added to (under reg_lock, which only registrations take), so they are read without a lock.
#define MAX_FLAG_HOOKS 4
#define MAX_ANSWERS 16
#define MAX_GAME_FLAG_HOOKS 16
static PlatMutex reg_lock = PLAT_MUTEX_INIT;
static ModFlagGet flag_gets[MAX_FLAG_HOOKS];
static ModFlagSet flag_sets[MAX_FLAG_HOOKS];
static int nflag_hooks;
static struct { char name[MOD_ID_ANSWER]; ModFlagGet get; ModFlagSet set; } answers[MAX_ANSWERS];
static int nanswers;
// Game flags: by type and id. game_watch has a bit per id below MOD_FLAG_FIRST that a hook names, so the flag test of
// every other id (the game asks many each frame) costs one load.
static struct { uint32_t type, id; ModGameFlagGet get; ModGameFlagSet set; } game_hooks[MAX_GAME_FLAG_HOOKS];
static int ngame_hooks;
static uint8_t game_watch[MOD_FLAG_FIRST / 8];

int mod_state_flag_hook(ModFlagGet get, ModFlagSet set) {
    plat_mutex_lock(&reg_lock);
    int n = nflag_hooks, ok = n < MAX_FLAG_HOOKS;
    if (ok) {
        flag_gets[n] = get;
        flag_sets[n] = set;
        __atomic_store_n(&nflag_hooks, n + 1, __ATOMIC_RELEASE);
    }
    plat_mutex_unlock(&reg_lock);
    if (!ok) rt_log("mods: a flag hook left out (%d at most)", MAX_FLAG_HOOKS);
    return ok;
}

int mod_state_answer(const char *name, ModFlagGet get, ModFlagSet set) {
    int len = name ? (int)strlen(name) : 0;
    if (!len || !answer_ok(name, len) || !strcmp(name, "never") || !strcmp(name, "always")) {
        rt_log("mods: answer \"%s\" not registered: not <feature>.<name>, or a name of the mod state's own",
               name ? name : "");
        return 0;
    }
    plat_mutex_lock(&reg_lock);
    int n = nanswers, twice = 0;
    for (int i = 0; i < n && !twice; i++) twice = !strcmp(answers[i].name, name);
    int ok = !twice && n < MAX_ANSWERS;
    if (ok) {
        snprintf(answers[n].name, sizeof answers[n].name, "%s", name);
        answers[n].get = get;
        answers[n].set = set;
        __atomic_store_n(&nanswers, n + 1, __ATOMIC_RELEASE);
    }
    plat_mutex_unlock(&reg_lock);
    if (twice) rt_log("mods: answer \"%s\" registered twice; the first one counts", name);
    else if (!ok) rt_log("mods: answer \"%s\" not registered (%d at most)", name, MAX_ANSWERS);
    return ok;
}

int mod_state_game_flag_hook(uint32_t type, uint32_t id, ModGameFlagGet get, ModGameFlagSet set) {
    if (id >= MOD_FLAG_FIRST) {   // the mods' flags and the game's "no flag" (0xFFFF)
        rt_log("mods: game flag hook %u:%u left out: not a game flag", (unsigned)type, (unsigned)id);
        return 0;
    }
    plat_mutex_lock(&reg_lock);
    int n = ngame_hooks, ok = n < MAX_GAME_FLAG_HOOKS;
    if (ok) {
        game_hooks[n].type = type;
        game_hooks[n].id = id;
        game_hooks[n].get = get;
        game_hooks[n].set = set;
        __atomic_store_n(&ngame_hooks, n + 1, __ATOMIC_RELEASE);
        __atomic_fetch_or(&game_watch[id >> 3], (uint8_t)(1u << (id & 7)), __ATOMIC_RELEASE);
    }
    plat_mutex_unlock(&reg_lock);
    if (!ok) rt_log("mods: game flag hook %u:%u left out (%d at most)", (unsigned)type, (unsigned)id,
                    MAX_GAME_FLAG_HOOKS);
    return ok;
}

static int game_watched(uint32_t id) {
    return id < MOD_FLAG_FIRST && (__atomic_load_n(&game_watch[id >> 3], __ATOMIC_ACQUIRE) >> (id & 7) & 1);
}

// Copies a declared flag's answer name ("" none), the lock held; *say: 1 when no "nobody answers it" line was written
// for it yet (answer_said writes it).
static void answer_of_decl(const Decl *d, char answer[MOD_ID_ANSWER], int *say) {
    answer[0] = 0;
    *say = 0;
    if (!d || !d->answer || d->answer > (uint32_t)nanswer_names) return;
    snprintf(answer, MOD_ID_ANSWER, "%s", answer_names[d->answer - 1].name);
    *say = !answer_names[d->answer - 1].logged;
}
// One line per answer name (per read of the enabled mods): a flag's answer that no feature of this build registered.
static void answer_said(const char *owner, const char *name, const char *answer) {
    int first = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; i < nanswer_names; i++)
        if (!strcmp(answer_names[i].name, answer)) {
            first = !answer_names[i].logged;
            answer_names[i].logged = 1;
        }
    plat_mutex_unlock(&lock);
    if (!first) return;
    if (!strncmp(answer, "@setting:", 9))
        rt_log("mods: %s/%s: its answer \"%s\" names no field of the mod's settings page, or an =<option> its field "
               "doesn't take, or the page isn't available; it reads 0", owner, name, answer);
    else rt_log("mods: %s/%s: no feature of this build answers \"%s\"; it reads 0", owner, name, answer);
}

// A mod flag's answered value, without the lock held: a flag with an answer gets it; any other flag the hooks may
// answer. 1 when answered (*v set); *nobody: 1 when the answer is one no feature registered (it reads 0).
static int setting_flag(const char *owner, const char *answer, uint32_t *v);
static int flag_answer(const char *owner, const char *name, const char *answer, uint32_t *v, int *nobody) {
    *nobody = 0;
    if (answer[0]) {
        *v = 0;
        if (!strcmp(answer, "always")) *v = 1;
        else if (!strncmp(answer, "@setting:", 9)) *nobody = !setting_flag(owner, answer, v);
        else if (strcmp(answer, "never")) {
            int n = __atomic_load_n(&nanswers, __ATOMIC_ACQUIRE), i = 0;
            while (i < n && strcmp(answers[i].name, answer)) i++;
            uint32_t got = 0;
            if (i == n) *nobody = 1;
            else if (answers[i].get && answers[i].get(owner, name, &got)) *v = got;
        }
        return 1;
    }
    int n = __atomic_load_n(&nflag_hooks, __ATOMIC_ACQUIRE);
    for (int i = 0; i < n; i++) {
        uint32_t got = 0;   // a hook that declines leaves *v as it was
        if (flag_gets[i] && flag_gets[i](owner, name, &got)) {
            *v = got;
            return 1;
        }
    }
    return 0;
}
// The game sets a mod flag, without the lock held: an answered flag's value goes to its answer's set and is never
// stored; any other flag goes to the hooks, which may take it. 1 when it is not to be stored.
static int flag_hear(const char *owner, const char *name, const char *answer, uint32_t v) {
    if (answer[0]) {
        int n = __atomic_load_n(&nanswers, __ATOMIC_ACQUIRE);
        for (int i = 0; i < n; i++)
            if (!strcmp(answers[i].name, answer)) {
                if (answers[i].set) answers[i].set(owner, name, v);
                break;
            }
        return 1;
    }
    int n = __atomic_load_n(&nflag_hooks, __ATOMIC_ACQUIRE);
    for (int i = 0; i < n; i++)
        if (flag_sets[i] && flag_sets[i](owner, name, v)) return 1;
    return 0;
}

// A game flag's value as its type holds it: the game's flag test and set take the width in bits as the type (one array
// per width, runtime/dev_state.c), 1, 2, 4, 8, 16 or 32. Any other type is left as it is.
static uint32_t flag_width(uint32_t type, uint32_t v) {
    return type == 1 || type == 2 || type == 4 || type == 8 || type == 16 ? v & ((1u << type) - 1) : v;
}
// A game flag a hook names (game_watched): the first hook's answer, or the game's own value (0 returned).
static int game_flag_get(Cpu *c) {
    uint32_t type = (uint32_t)c->x[0], id = (uint32_t)c->x[1];
    int n = __atomic_load_n(&ngame_hooks, __ATOMIC_ACQUIRE);
    for (int i = 0; i < n; i++) {
        uint32_t v = 0;
        if (game_hooks[i].id == id && game_hooks[i].type == type && game_hooks[i].get &&
            game_hooks[i].get(type, id, &v)) {
            c->x[0] = flag_width(type, v);
            return 1;
        }
    }
    return 0;
}
// Every hook on it hears the value; the game's own set then runs as always (0), so the game keeps and notifies it.
static int game_flag_set(Cpu *c) {
    uint32_t type = (uint32_t)c->x[0], id = (uint32_t)c->x[1], v = (uint32_t)c->x[2];
    int n = __atomic_load_n(&ngame_hooks, __ATOMIC_ACQUIRE);
    for (int i = 0; i < n; i++)
        if (game_hooks[i].id == id && game_hooks[i].type == type && game_hooks[i].set) game_hooks[i].set(type, id, v);
    return 0;
}

// ---- the game's hooks
int mod_flag_get(Cpu *c) {
    uint32_t id = (uint32_t)c->x[1];
    if (!MOD_IS_FLAG(id)) return game_watched(id) ? game_flag_get(c) : 0;
    if (!enabled()) return 0;
    if (id == MOD_COLLECT_SET) {   // a mod's Collectopedia row at the game's checks over its own rows: set
        c->x[0] = 1;
        return 1;
    }
    char owner[64], name[96], answer[MOD_ID_ANSWER];
    uint32_t type = (uint32_t)c->x[0], v = 0;
    int say, nobody;
    plat_mutex_lock(&lock);
    init_once();
    answer_of_decl(name_of(K_FLAG, type, id, owner, name), answer, &say);
    if (!answer[0] && !__atomic_load_n(&nflag_hooks, __ATOMIC_ACQUIRE)) {   // a stored flag and no hooks: one lock
        Value *e = val_of(owner, name, 0);
        c->x[0] = e ? e->value : 0;
        plat_mutex_unlock(&lock);
        return 1;
    }
    plat_mutex_unlock(&lock);
    // the hooks run without the lock; a load or a switch of mods in between replaces the state, and the value is read
    // from the new one: the same as a test made just after it
    if (!flag_answer(owner, name, answer, &v, &nobody)) {
        plat_mutex_lock(&lock);
        Value *e = val_of(owner, name, 0);
        v = e ? e->value : 0;
        plat_mutex_unlock(&lock);
    } else if (nobody && say) {
        answer_said(owner, name, answer);
    }
    c->x[0] = v;
    return 1;
}

int mod_flag_set(Cpu *c) {
    uint32_t id = (uint32_t)c->x[1];
    if (!MOD_IS_FLAG(id)) return game_watched(id) ? game_flag_set(c) : 0;
    if (!enabled()) return 0;
    if (id == MOD_COLLECT_SET) {   // only the game's checks over all rows form it, and they only test: nothing to keep
        c->x[8] = 1;
        return 1;
    }
    char owner[64], name[96], answer[MOD_ID_ANSWER];
    uint32_t type = (uint32_t)c->x[0], v = (uint32_t)c->x[2], old = 0;
    int say, nobody;
    plat_mutex_lock(&lock);
    init_once();
    answer_of_decl(name_of(K_FLAG, type, id, owner, name), answer, &say);
    Value *e = val_of(owner, name, 0);
    old = e ? e->value : 0;
    int plain_flag = !answer[0] && !__atomic_load_n(&nflag_hooks, __ATOMIC_ACQUIRE);
    if (plain_flag) val_set(owner, name, 0, v);   // a stored flag and no hooks: one lock
    plat_mutex_unlock(&lock);
    if (!plain_flag) {
        flag_answer(owner, name, answer, &old, &nobody);   // the old value is what the test reads
        if (nobody && say) answer_said(owner, name, answer);
    }
    c->x[8] = old;   // the game's function leaves the old value in x8
    if (!plain_flag) {
        // the hooks run without the lock, so the store below is a second hold. Two threads setting one flag at once
        // may both see the same old value, as with the game's own flags (its set is not atomic either), and a load or
        // a switch of mods in between gets the value in the new state, as if it were set just after
        if (flag_hear(owner, name, answer, v)) return 1;
        plat_mutex_lock(&lock);
        val_set(owner, name, 0, v);
        plat_mutex_unlock(&lock);
    }
    if (id >= MOD_COLLECT_FLAG(0) && id < MOD_COLLECT_SET && old != v)   // a mod row's Collectopedia mark: rare, worth a line
        rt_log("mods: Collectopedia mark %s/%s = %u (kept in the mod state)", owner, name, (unsigned)v);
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
static const uint8_t NOT_FOUND[SITE_BYTES] = {0xfe};   // a site's bytes in a New Game
static int cmp_site(const void *a, const void *b) {
    const Site *x = a, *y = b;
    int c = strcmp(x->owner, y->owner);
    return c ? c : strcmp(x->name, y->name);
}

// The bytes site s (of the game's table) is saved with: the game's, or not found while they are still those that were
// forgotten (what is found after that counts again).
static void site_now(uint64_t gd, const Site *s, uint8_t out[SITE_BYTES]) {
    for (uint32_t b = 0; b < SITE_BYTES; b++) out[b] = LD8(gd + GD_FN_SITES + SITE_BYTES * s->number + b);
    if (s->forgot && !memcmp(out, s->state, SITE_BYTES)) memcpy(out, NOT_FOUND, SITE_BYTES);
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
        site_now(gd, &sites[i], list[n].state);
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

static int cmp_need(const void *a, const void *b) { return strcmp(((const ModNeed *)a)->id, ((const ModNeed *)b)->id); }

// "needs": { "mods": { "<mod id>": { "name": ..., "version": ... }, ... }, "save_time": ..., "slot_file": "" }; nothing for
// a save that needs no mod. The save time is there a second time for a build that doesn't know this part and copies it
// into a later save's file (needs_stale). Returns where slot_file's value goes (seal_text), 0 with no such part.
static size_t write_needs(Out *o, uint32_t save_time) {
    if (!nneeds) return 0;
    qsort(needs, (size_t)nneeds, sizeof *needs, cmp_need);
    puts_(o, "  \"needs\": {\n    \"mods\": {");
    for (int i = 0; i < nneeds; i++) {
        puts_(o, i ? ",\n      " : "\n      ");
        put_str(o, needs[i].id);
        puts_(o, ": {\"name\": ");
        put_str(o, needs[i].name);
        puts_(o, ", \"version\": ");
        put_str(o, needs[i].version);
        puts_(o, "}");
    }
    putf(o, "\n    },\n    \"save_time\": %u,\n    \"slot_file\": \"", save_time);
    size_t at = o->n;
    puts_(o, "\"\n  },\n");
    return at;
}

// A string member into out: 1 when it is a string the file can hold as written and it fits; any other value is skipped.
static int plain_member(J *j, char *out, size_t cap) {
    if (need_string(j, out, cap) && (!out[0] || plain(out, (int)strlen(out)))) return 1;
    out[0] = 0;
    return 0;
}

// The file's "needs" part into a list of its own (malloc'd in *list), its save time (0: none) and its slot_file.
// Members it doesn't know are skipped.
enum { NEEDS_READ_MAX = 1024 };   // mods read of one list: a save never has more on, and each is compared with those before it
static int read_needs(J *j, ModNeed **list, uint32_t *time, char slot_file[SLOT_ID]) {
    const char *k, *id, *f;
    int kn, idn, fn, first = 1, n = 0, cap = 0;
    *list = NULL;
    *time = 0;
    slot_file[0] = 0;
    if (!jlit(j, '{')) { jskip(j); return 0; }
    while (!j->bad && jmember(j, &first, &k, &kn)) {
        if (jeq(k, kn, "save_time")) *time = jnum(j);
        else if (jeq(k, kn, "slot_file")) plain_member(j, slot_file, SLOT_ID);
        else if (jeq(k, kn, "mods") && jlit(j, '{')) {
            int first_mod = 1;
            while (!j->bad && jmember(j, &first_mod, &id, &idn)) {
                ModNeed e = {{0}, {0}, {0}};
                int ok = mod_id_ok(id, idn) && jcopy(e.id, sizeof e.id, id, idn), first_field = 1;
                if (!jlit(j, '{')) jskip(j);   // the id decides: a need without its name is still one
                else while (!j->bad && jmember(j, &first_field, &f, &fn)) {
                    if (jeq(f, fn, "name")) plain_member(j, e.name, sizeof e.name);
                    else if (jeq(f, fn, "version")) plain_member(j, e.version, sizeof e.version);
                    else jskip(j);
                }
                if (ok && n < NEEDS_READ_MAX) need_put(list, &n, &cap, e.id, e.name[0] ? e.name : e.id, e.version);
            }
        } else jskip(j);
    }
    return n;
}

// Whether a file's list (time, slot_file) is not that of the data in its slot: written with the file's own save (file_time)
// but beside other data, so the slot was replaced by something else. Another save time than the file's: an older build
// wrote the file and carried the list along, and it counts.
static int needs_stale(const char *dir, const char *slot, uint32_t file_time, uint32_t time, const char *slot_file) {
    char now[SLOT_ID];
    if (time != file_time || !slot_file[0]) return 0;
    int r = slot_id(dir, slot, now);
    return !r || (r > 0 && strcmp(now, slot_file));   // (can't be read: nothing says it is stale)
}

// The end of a state file: slot_file's value put in at at (0: no needs), and the checksum over all of it.
static char *seal_text(Out *o, size_t at, const char *slot_file) {
    Out all = {0};
    if (at) {
        put(&all, o->b, at);
        puts_(&all, slot_file);
        put(&all, o->b + at, o->n - at);
        free(o->b);
    } else {
        all = *o;
    }
    putf(&all, "  \"checksum\": \"%016llx\"\n}\n", (unsigned long long)fnv64(all.b, all.n));
    return all.b;
}

// A slot's state file but its end (seal_text); *at: where slot_file's value goes, 0 when the save needs no mod.
static Out state_text(uint64_t gd, uint32_t save_time, const char *slot, size_t *at) {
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
    *at = write_needs(&o, save_time);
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
    return o;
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
// 1 in the world of Mira's map; an interior that is a world of its own (the Barracks) has its own coordinates.
static int on_mira(void) {
    uint64_t p = LD64(WORLD_GOT);
    p = p ? LD64(p) : 0;
    return !p || !LD32(p + 0x140);
}

static void leader_pos(float p[3]) {
    for (int i = 0; i < 3; i++) {
        uint32_t bits = LD32(LEADER_POS + 4 * (uint64_t)i);
        memcpy(&p[i], &bits, 4);
    }
}

static int own_land(const float p[3]) { return fabsf(p[0]) <= OWN_LAND && fabsf(p[2]) <= OWN_LAND; }
static int far_land(const float p[3]) { return fabsf(p[0]) > FAR_LAND || fabsf(p[2]) > FAR_LAND; }

// The eight places of a save, vec4s from GD_POSITION: the party of four on foot (the player first), then their Skells,
// 0 0 0 for one that isn't there. Piloting, the player is where their Skell is, and the place on foot stays where they
// got in.
#define PLACES 8
#define SKELLS 4   // the first of the Skells' places
static void get_place(uint64_t gd, int n, float p[3]) {
    for (int i = 0; i < 3; i++) {
        uint32_t bits = LD32(gd + GD_POSITION + 16 * (uint32_t)n + 4 * (uint32_t)i);
        memcpy(&p[i], &bits, 4);
    }
}
static void set_place(uint64_t gd, int n, const float p[3]) {
    for (int i = 0; i < 3; i++) {
        uint32_t bits;
        memcpy(&bits, &p[i], 4);
        ST32(gd + GD_POSITION + 16 * (uint32_t)n + 4 * (uint32_t)i, bits);
    }
}
static void party_pos(uint64_t gd, float p[3]) { get_place(gd, 0, p); }   // the player's position in the game data

static void note_moved(uint64_t gd) {   // the party goes to moved_to: for the notice
    moved_waits = 0;
    moved_time = LD32(gd + GD_SAVE_TIME);
    __atomic_store_n(&moved, 1, __ATOMIC_RELEASE);
}

// The party of the save the game data holds goes to the save's last spot outside mod land, or to the landmark when it
// has none on the game's own land. Its Skells come along, as in a fast travel; with lost (one per place) only those it
// says. The lock held, before the world loads. why starts the log line.
static void move_party(uint64_t gd, const int *lost, const char *why) {
    int known = have_outside && outside_time == LD32(gd + GD_SAVE_TIME) && own_land(last_outside);
    memcpy(moved_to, known ? last_outside : landmark, sizeof moved_to);
    for (int n = 0; n < PLACES; n++) {
        float p[3];
        get_place(gd, n, p);
        if (n < SKELLS || (lost ? lost[n] : p[0] != 0 || p[1] != 0 || p[2] != 0)) set_place(gd, n, moved_to);
    }
    note_moved(gd);
    rt_log("mods: %s: the party goes to %s, %.1f %.1f %.1f", why,
           known ? "the last spot outside mod land" : "Primordia (no spot outside mod land is known)", moved_to[0],
           moved_to[1], moved_to[2]);
}

// 1 when a save's place p is on land past the game's own that the map doesn't have now.
static int place_lost(const float p[3]) {
    return isfinite(p[0]) && isfinite(p[1]) && isfinite(p[2]) && far_land(p) && !map_overlay_can_load(p[0], p[2]);
}

// A save made past the game's own land loads only where the map, as it is now, has its first area and a navmesh tile;
// anywhere else the loading screen never ends, or a Skell falls out of the world. Such land is a mod's, and it goes
// with the mod, with its map pieces left out, or with navmesh grid 0 lost to another mod, so the map is asked, not the
// region's owner. With the player's own place lost the party moves; a member's or a Skell's alone (the player flew out
// there: their place on foot is where they got in) comes to the player's.
// Looked at while a load is under way (every present, as the game may put the save's own bytes back before the world
// loads) and needs no state file. Not before the game itself has asked for the map (the title screen does): the map is
// put together once per run, with the mods on at that time, and this must not make it earlier. Without the lock: it may
// read a mod's files.
static void leave_lost_land(void) {
    static float good[PLACES][3];   // the places last found to load, and the mods then: not asked again
    static uint32_t good_gen;
    static int have_good;
    uint64_t gd = LD64(GAMEDATA_PTR);
    if (!gd || !romfs_mods_at_title() || !map_overlay_asked()) return;
    float at[PLACES][3], now[PLACES][3];
    int far = 0, lost[PLACES], nlost = 0;
    for (int n = 0; n < PLACES; n++) {
        get_place(gd, n, at[n]);
        far |= far_land(at[n]);
    }
    if (!far) return;
    uint32_t g = romfs_mods_generation();
    plat_mutex_lock(&lock);
    int known = have_good && good_gen == g && !memcmp(good, at, sizeof at);
    plat_mutex_unlock(&lock);
    if (known) return;
    for (int n = 0; n < PLACES; n++) nlost += lost[n] = place_lost(at[n]);
    plat_mutex_lock(&lock);
    for (int n = 0; n < PLACES; n++) get_place(gd, n, now[n]);
    if (!memcmp(now, at, sizeof at)) {   // (else another save came in meanwhile: next time)
        if (!nlost) {
            memcpy(good, at, sizeof at);
            good_gen = g;
            have_good = 1;
        } else if (lost[0]) {
            char why[160];
            snprintf(why, sizeof why, "the save has the player at %.1f %.1f %.1f, where the map has no land now",
                     at[0][0], at[0][1], at[0][2]);
            move_party(gd, lost, why);
        } else {
            for (int n = 1; n < PLACES; n++)
                if (lost[n]) set_place(gd, n, at[0]);
            if (lost[SKELLS]) {   // the player's own Skell: they may be in it
                memcpy(moved_to, at[0], sizeof moved_to);
                note_moved(gd);
            }
            rt_log("mods: %d place(s) of the save's party are where the map has no land now: moved to the player's on "
                   "foot, %.1f %.1f %.1f", nlost, at[0][0], at[0][1], at[0][2]);
        }
    }
    plat_mutex_unlock(&lock);
}

int mod_state_take_moved(void) {
    int two = 2;
    return __atomic_compare_exchange_n(&moved, &two, 0, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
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
    mod_state_slots_changed();
}

uint32_t mod_state_needs_serial(void) { return __atomic_load_n(&needs_serial, __ATOMIC_ACQUIRE); }
void mod_state_slots_changed(void) {
    if (!__atomic_add_fetch(&needs_serial, 1, __ATOMIC_ACQ_REL)) __atomic_add_fetch(&needs_serial, 1, __ATOMIC_ACQ_REL);
}
// Whether slot's data is newer than its state file, or that file is being written: under lock.
static int slot_ahead(const char *slot) {
    for (int i = 0; i < nwritten; i++)
        if (!strcmp(written[i], slot)) return 1;
    for (int i = 0; i < ncommitting; i++)
        if (!strcmp(committing[i], slot)) return 1;
    return 0;
}

int mod_state_slot_writing(const char *slot) {
    plat_mutex_lock(&lock);
    int yes = slot_ahead(slot);
    plat_mutex_unlock(&lock);
    return yes;
}
int mod_state_save_dir(char *out, size_t cap) {
    plat_mutex_lock(&lock);
    int ok = save_dir[0] && snprintf(out, cap, "%s", save_dir) < (int)cap;
    plat_mutex_unlock(&lock);
    return ok;
}

static char *checked_text(const char *path, uint64_t *size, uint32_t *time, int replacing);
static char *patient_text(const char *path, uint64_t *size, uint32_t *time);

// A Commit takes the slots written so far, under lock; one written again from here on is the next Commit's. Until commit_done
// other threads leave their state files alone (slot_ahead): on Windows a reader in the middle would make the write fail.
static int commit_takes(char slots[8][MOD_STATE_SLOT_MAX]) {
    const int n = nwritten;
    memcpy(slots, written, sizeof written);
    memcpy(committing, written, sizeof written);
    ncommitting = n, nwritten = 0;
    return n;
}
static void commit_done(void) {
    plat_mutex_lock(&lock);
    ncommitting = 0;
    plat_mutex_unlock(&lock);
    mod_state_slots_changed();
}

// A slot got a save with nothing of any mod, so no state file is written for it. A file already there describes the save
// that was replaced. It is harmless without a list (its save time never matches again), but a list an older build carried
// into it counts whatever the slot holds (needs_stale) and would ask for its mods before the new save loads: such a file goes.
static void drop_old_list(const char *work_root, const char *slot) {
    char path[1300], slot_file[SLOT_ID];
    uint64_t size;
    uint32_t file_time, time;
    snprintf(path, sizeof path, "%s/mods/state-%s.json", work_root, slot);
    char *text = plat_file_exists(path) ? checked_text(path, &size, &file_time, 0) : NULL;
    if (!text) return;   // (one that can't be read lists nothing, and stays for the build that can read it)
    J j = {text, text + size, 0, 0};
    const char *k;
    int kn, first = 1, n = 0;
    if (!jlit(&j, '{')) j.bad = 1;
    while (!j.bad && !n && jmember(&j, &first, &k, &kn)) {
        ModNeed *list = NULL;
        if (jeq(k, kn, "needs")) n = read_needs(&j, &list, &time, slot_file);
        else jskip(&j);
        free(list);
    }
    free(text);
    if (!n) return;
    plat_file_delete(path);
    rt_log("mods: %s got a save that needs no mod: the state file of the one before %s", slot,
           plat_file_exists(path) ? "could NOT be deleted" : "is deleted");
}

void mod_state_before_commit(const char *work_root) {
    if (!enabled()) return;
    uint64_t gd = LD64(GAMEDATA_PTR);
    read_lua_needs();
    plat_mutex_lock(&lock);
    init_once();
    if (gd && nwritten) add_needs(0), needs_unsaved = 0;
    if (!gd || !nwritten || !active()) {   // no slot written, or nothing of any mod: no file
        char plain_slots[8][MOD_STATE_SLOT_MAX];
        const int n = commit_takes(plain_slots);
        plat_mutex_unlock(&lock);
        for (int i = 0; i < n; i++) drop_old_list(work_root, plain_slots[i]);
        commit_done();
        return;
    }
    uint32_t t = LD32(gd + GD_SAVE_TIME);
    float pos[3], at[3];
    party_pos(gd, pos);
    leader_pos(at);
    player_region = current_region();
    player_owner[0] = 0;
    // (in a Skell the place on foot is where they got in, and the region is of where they are now; NaN: not ok)
    int pos_ok = isfinite(pos[1]) && hypotf(pos[0] - at[0], pos[2] - at[2]) <= JUMP_M;
    if (!is_mod_region(player_region, player_owner) && pos_ok && on_mira() && own_land(pos) &&
        plat_now_ms() >= settle_until) {
        memcpy(last_outside, pos, sizeof pos);   // (else: the last spot sampled outside)
        have_outside = 1;
    }
    outside_time = t;
    have_player = 1;
    stamp = t;
    stamp_world = stamp_world_now();
    held = 1;
    differ_since = 0;
    // The texts under the lock, the files after it. Written plainly (no flush): this is the working copy, which the
    // Commit then copies and flushes itself (fs_host.c), and a flush here would hold up the game's save.
    char slots[8][MOD_STATE_SLOT_MAX];
    Out texts[8];
    size_t id_at[8];
    const int n = commit_takes(slots), on_land = player_owner[0] != 0;
    for (int i = 0; i < n; i++) texts[i] = state_text(gd, t, slots[i], &id_at[i]);
    plat_mutex_unlock(&lock);
    char dir[1200], path[1300];
    snprintf(dir, sizeof dir, "%s/mods", work_root);
    plat_file_mkdir_p(dir);
    for (int i = 0; i < n; i++) {
        snprintf(path, sizeof path, "%s/state-%s.json", dir, slots[i]);
        uint64_t size;
        uint32_t time;
        if (plat_file_exists(path)) free(checked_text(path, &size, &time, 1));   // one it can't read is set aside
        // The slot's data file is whole here: the game closed it before this Commit, writes to the working copy go
        // straight to the file, and the Commit copies that same file right after this (fs_host.c, save_commit).
        char id[SLOT_ID] = "";
        if (id_at[i]) slot_id(work_root, slots[i], id);
        char *text = seal_text(&texts[i], id_at[i], id);
        int ok = plat_file_write(path, text, strlen(text));
        for (int again = 0; !ok && again < 30; again++) {   // one that began to read before the slot was written is soon done
            plat_sleep_ms(10);
            ok = plat_file_write(path, text, strlen(text));
        }
        free(text);
        rt_log("mods: state of %s (save of %u) %s%s", slots[i], t, ok ? "written" : "NOT written (write failed)",
               on_land ? "; the player is on a mod's land" : "");
    }
    commit_done();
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
        else if (jeq(fk, fkn, "version")) {   // the mod's version when it was saved: save.loaded's saved_version
            const char *s; int n;
            if (!jstr(j, &s, &n)) { j->bad = 1; return; }
            int had = 0;   // a section read again (a mod switched back on) is the same save's
            for (int i = 0; i < nsaved_versions && !had; i++) had = !strcmp(saved_versions[i].owner, owner);
            if (!had && n && nsaved_versions < SAVED_VERSIONS && jcopy(saved_versions[nsaved_versions].version, sizeof saved_versions[0].version, s, n))
                snprintf(saved_versions[nsaved_versions].owner, sizeof saved_versions[0].owner, "%s", owner), nsaved_versions++;
        } else jskip(j);   // parts a newer runtime added: rebuilt per mod
    }
}

// The file's text when its checksum checks, else NULL; *time = its save_time (0 when absent).
enum { UNREAD = -1 };   // checked_text's *size when the file could not be read at all: another program may hold it for a moment
static char *checked_text(const char *path, uint64_t *size, uint32_t *time, int replacing) {
    char *text = (char *)plat_file_read(path, size);
    if (!text) return *size = plat_file_size(path) ? (uint64_t)UNREAD : 0, NULL;   // (an empty file gives NULL too)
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

// The same for a save that loads: a file another program holds for a moment is waited for. Taken for none, the state would start
// empty, and the slot's next save would write that over the file.
static char *patient_text(const char *path, uint64_t *size, uint32_t *time) {
    char *text = checked_text(path, size, time, 0);
    // An empty one is waited for as well: a program that copies files makes it so before it writes what belongs in it.
    for (int again = 0; !text && (!*size || *size == (uint64_t)UNREAD) && again < 30 && plat_file_exists(path); again++) {
        plat_sleep_ms(10);
        text = checked_text(path, size, time, 0);
    }
    if (!text && *size == (uint64_t)UNREAD) rt_log("mods: %s can't be read: another program holds it, or the disk fails", path);
    return text;
}

// Replaces the state with the file's (values the game set since generation g stay). 1 when it was read.
static int read_state(const char *path, const char *slot, uint32_t g) {
    uint64_t size = 0;
    uint32_t t;
    char *text = patient_text(path, &size, &t);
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
        } else if (jeq(k, kn, "needs")) {
            uint32_t need_time;
            char slot_file[SLOT_ID];
            free(needs);
            nneeds = capneeds = read_needs(&j, &needs, &need_time, slot_file);
            needs_unsaved = 0;
            int writing = 0;   // the game writes the slot right now: its data isn't the file's any more
            writing = slot_ahead(slot);
            if (nneeds && !writing && needs_stale(save_dir, slot, t, need_time, slot_file)) {
                rt_log("mods: %s holds another save than its state file was written with: the mods the file says it "
                       "needs don't count", slot);
                nneeds = 0;
            }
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
    char *text = save_dir[0] && plat_file_exists(path) ? patient_text(path, &size, &want) : NULL;
    if (!text) want = 0;
    free(text);
    return want;
}

static void know_pending(void) {   // the pending slot's file save time, read once per load
    if (!pending_known) pending_want = slot_file_time(pending);
    pending_known = 1;
}

static void start_loading(void) {   // a world loads for a save: until then the leader is the old world's
    loading = 1;
    loading_world = romfs_mods_world_loads();
    loading_until = plat_now_ms() + LOAD_WAIT_MS;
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
    if (romfs_mods_at_title() || !pending_title) start_loading();   // (else applied in its own world, after the title)
    arm_sites();
    int had_outside = have_outside;
    have_outside = 0;
    int ok = read_state(path, pending, load_gen);
    outside_time = ok && have_outside ? now : 0;   // (none in the file: the session's spot stays, for the next save)
    have_outside |= had_outside;
    if (ok) apply_sites(gd);
    else clear_state(load_gen);
    save_loaded();
    stamp = now;
    stamp_world = stamp_world_now();
    differ_since = 0;
    int nmod = 0;
    for (int i = 0; i < nvals; i++) nmod += strcmp(vals[i].owner, "_undeclared") != 0;
    rt_log("mods: %s (save of %u) loaded: %s (%d value(s), %d kept part(s))", pending, now,
           ok ? "its mod state read" : "its mod state file is unreadable; none used", nmod, nraws);
    // On the land of a mod that is off now: to the last position outside every mod region. Past the game's own land the
    // map decides instead (leave_lost_land): the ground may be another mod's, still there. A player who flew out there
    // has only their Skell past it.
    float pos[3], skell[3];
    party_pos(gd, pos);
    get_place(gd, SKELLS, skell);
    if (ok && have_player && player_owner[0] && !mod_on(player_owner) && !far_land(pos) && !far_land(skell)) {
        char why[160];
        snprintf(why, sizeof why, "the save was made on %s's land (region %u) and that mod is off", player_owner,
                 player_region);
        move_party(gd, NULL, why);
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
    // a mod whose flag marked the save since it was last written: once it is off its flag is in the kept section only,
    // where the next save's list would not see it
    ModNeed *marked = NULL;
    int nmarked = 0, capmarked = 0;
    for (int i = 0; i < nmods; i++)
        if (marked_now(&mods[i]) && mod_runs(&mods[i]))
            need_put(&marked, &nmarked, &capmarked, mods[i].id, mods[i].name, mods[i].version);
    free(enabled_list);
    enabled_list = list;
    load_manifests(list);
    if (!romfs_mods_scene()) note_start();
    for (int i = 0; i < nmarked; i++)
        if (!mod_on(marked[i].id))
            need_put(&needs, &nneeds, &capneeds, marked[i].id, marked[i].name, marked[i].version);
    free(marked);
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
            nvals = n, val_listed = 0;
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
    __atomic_fetch_add(&switches, 1, __ATOMIC_RELEASE);
    rt_log("mods: the enabled mods changed: %d with a mod.json", nmods);
}

void mod_state_set_save_dir(const char *root) {
    plat_mutex_lock(&lock);
    snprintf(save_dir, sizeof save_dir, "%s", root);
    plat_mutex_unlock(&lock);
    mod_state_slots_changed();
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
    mod_safestart_save_loads();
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
        save_loaded();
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
    start_loading();
    // its file now when the game data already holds it, not at the next present: leave_lost_land wants the save's own
    // spot
    uint64_t gd = LD64(GAMEDATA_PTR);
    if (gd && pending[0]) apply_pending(gd);
    char slot[MOD_STATE_SLOT_MAX];
    snprintf(slot, sizeof slot, "%s", last_read);
    plat_mutex_unlock(&lock);
    leave_lost_land();   // before the script that starts the load reads the position
    if (cleared) rt_log("mods: %s loaded from the in-game menu without a mod state file: the mod state starts empty", slot);
}

// A New Game, told from a save loaded without a state file: the save time is 0 from the pick of New Game until about 40 s
// later, when the game stamps a real one, and never for a loaded save. What it is at the title before anything is picked
// is not known, so it counts only in the world. 1 when the state is this New Game's (emptied of the save before, above)
// and its mods are not noted yet. The lock held.
static int new_game_due(uint32_t save_time, uint64_t now_ms) {
    uint32_t scene = romfs_mods_scene(), world = stamp_world_now();
    if (!scene || (scene & 1)) {   // at the title, on the way out of it, or not known
        zero_since = 0;
        return 0;
    }
    if (save_time) zero_since = 0;
    else if (!zero_since) zero_since = now_ms ? now_ms : 1;
    else if (now_ms - zero_since >= ZERO_TIME_MS) zero_world = world;
    if (zero_world != world || noted_world == world || pending[0]) return 0;
    if (!held && !stamp && !save_time) {   // the first game of a profile without saves: no state before it to empty
        held = 1;
        stamp_world = world;
        save_loaded();
    }
    return held && stamp == save_time && !differ_since && stamp_world == world;
}

// The mods that need the saves of a New Game started while they run. (Reads the Lua mods' mod.json, so without the lock.)
static void note_new_game(void) {
    read_lua_needs();
    plat_mutex_lock(&lock);
    noted_world = stamp_world;
    add_needs(1);
    needs_unsaved = 1;
    int n = nneeds;
    plat_mutex_unlock(&lock);
    rt_log("mods: a New Game: %d mod(s) its saves will need", n);
}

static int load_screen;   // the in-game menu's Load screen is up (set on the game thread)
void mod_state_load_screen(int up) { __atomic_store_n(&load_screen, up, __ATOMIC_RELEASE); }

// A save loads: the title goes with one in the game data. (The newest one is there at the title too, and its mod state can be applied
// there, but nobody has picked it yet. A New Game has no save time.) With the mod state off too.
static void save_from_title(void) {
    static int at_title;
    const int title = romfs_mods_at_title();
    const uint64_t gd = at_title && !title ? LD64(GAMEDATA_PTR) : 0;
    if (gd && LD32(gd + GD_SAVE_TIME)) mod_safestart_save_loads();
    at_title = title;
}

void mod_state_update(void) {
    save_from_title();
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
    }
    plat_mutex_lock(&lock);
    init_once();
    uint64_t gd = LD64(GAMEDATA_PTR);
    if (list) follow_enabled_list(list), __atomic_store_n(&list_gen, g, __ATOMIC_RELEASE);
    if (loading && (loading_world != romfs_mods_world_loads() || (!romfs_mods_at_title() && now_ms > loading_until)))
        loading = 0;
    if (sample && active() && !loading && !romfs_mods_at_title()) {
        // Twice a second in the world: the leader's position while outside every mod region, the spot to go back to.
        // A sample counts once the next one is outside too, and none within SETTLE_MS of a jump or a load: the
        // position is the new one while the current region is still the old one, for seconds after a fast travel. Past
        // the game's own land is never a spot to go back to: that land is some mod's, with or without a region.
        int outside = 0;
        float pos[3];
        leader_pos(pos);
        int there = gd && isfinite(pos[0]) && isfinite(pos[1]) && isfinite(pos[2]) && (pos[0] != 0 || pos[2] != 0);
        if (there) {
            uint32_t world = romfs_mods_world_loads();
            int jumped = seen && hypotf(pos[0] - seen_pos[0], pos[2] - seen_pos[2]) > JUMP_M;
            if (seen && seen_world != world) {
                arriving = !jumped;   // (a fast travel moves them before the world's files load)
                memcpy(left_pos, pos, sizeof pos);
            }
            if (!seen || arriving || jumped || seen_world != world) settle_until = now_ms + SETTLE_MS;
            if (memcmp(left_pos, pos, sizeof pos)) arriving = 0;   // there: the 10 s run from here, however long it took
            memcpy(seen_pos, pos, sizeof pos);
            seen_world = world;
            seen = 1;
        }
        if (there && nmods && now_ms >= settle_until)
            outside = !is_mod_region(current_region(), NULL) && on_mira() && own_land(pos);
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
            save_loaded();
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
        } else if (now_ms - differ_since >= NEW_GAME_MS && held && same_world() && !differ_title && now &&
                   (zero_world != stamp_world || noted_world == stamp_world)) {
            // (not a New Game's: a save time of 0, or one that was 0 in this world before the state became the game's)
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
            save_loaded();
            if (had) rt_log("mods: the game holds another save (time %u, the state was for %u): the mod state starts empty", now,
                   stamp);
            stamp = now;
            stamp_world = stamp_world_now();
            held = 1;
            differ_since = 0;
        }
    }
    int new_game = gd && new_game_due(LD32(gd + GD_SAVE_TIME), now_ms);
    was_title = title;
    if (__atomic_load_n(&moved, __ATOMIC_ACQUIRE) == 1 && gd && !title && sample) {
        float at[3];
        leader_pos(at);
        // another save than the one moved at the title was picked there: nothing to say. Else once the party stands
        // there, or never, when they are in a Skell elsewhere (a minute from the world's first file)
        if (LD32(gd + GD_SAVE_TIME) != moved_time) __atomic_store_n(&moved, 0, __ATOMIC_RELEASE);
        else if (hypotf(at[0] - moved_to[0], at[2] - moved_to[2]) < 50.0f)
            __atomic_store_n(&moved, 2, __ATOMIC_RELEASE);
        else if (!loading && ++moved_waits > 60000 / SAMPLE_MS) __atomic_store_n(&moved, 0, __ATOMIC_RELEASE);
    }
    plat_mutex_unlock(&lock);
    if (new_game) note_new_game();
    leave_lost_land();
}

// ---- runtime values and features (mod_state.h)
int mod_state_on(void) { return enabled(); }

void mod_state_owner(const char *id) {
    if (!id || !mod_id_ok(id, (int)strlen(id))) return;   // (may run before the settings are read)
    plat_mutex_lock(&lock);
    if (!runtime_owner(id) && nruntime_owners < MAX_OWNERS)
        snprintf(runtime_owners[nruntime_owners++], sizeof runtime_owners[0], "%s", id);
    // Registered after a save was loaded: its section, kept as text until now, back to values, or the next save would
    // write the section without them.
    for (int i = 0; owner_on(id) && i < nraws; i++) {
        if (strcmp(raws[i].owner, id)) continue;
        J j = {raws[i].raw, raws[i].raw + strlen(raws[i].raw), 0, 0};
        read_section(&j, id);
        free(raws[i].raw);
        memmove(&raws[i], &raws[i + 1], (size_t)(nraws - i - 1) * sizeof *raws);
        nraws--, i--;
        loads++;   // values came: who keeps them asks again
    }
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
    if (mod_boot_without_mods()) return;   // the mods folder stays as it is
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
    romfs_mods_reload();   // a look at the list before this one gave no verdict on what a mod needs (romfs_mods.c, rebuild)
    caps_write();
}

int mod_capabilities_ready(void) {
    plat_mutex_lock(&caps_lock);
    const int ready = caps_published;
    plat_mutex_unlock(&caps_lock);
    return ready;
}

void mod_capabilities_builtin(void) {
    mod_capability_set("row-keys", 1);   // the keys of added rows made of names (docs/mod-ids.md, "Row keys")
    mod_capability_set("flag-answers", 1);   // flags the runtime answers, and options (docs/mod-flag-answers.md)
    mod_capability_set("settings-pages", 1);   // settings pages in mod.json, "@setting:" options (docs/mod-settings.md)
    // flags answered by "@setting:", and "@setting:" in table cells (docs/mod-settings.md, "Conditions that follow a
    // setting")
    mod_capability_set("setting-flags", 1);
    mod_capability_set("row-like", 1);      // "$like" in tables of only some rows (docs/bdat-merge.md)
    mod_capability_set("row-remove", 1);    // "$remove" in tables of only some rows (docs/bdat-merge.md, "Removed rows")
    mod_capability_set("setting-variants", 1);   // variants and "@setting:" table values (docs/mod-settings.md)
    mod_capability_set("patch-names", 1);   // file patches that ask for a name's number (docs/file-patches.md)
    mod_capability_set("wasm-mods", 1);   // "script": "main.wasm" (docs/wasm-mods.md)
    mod_capability_set("mod-builds", 1);  // "build": files the game makes for a mod (docs/mod-builds.md)
    mod_capability_set("wasm-draw", 1);   // "draw": "main.wasm" (docs/wasm-mods.md, "Drawing")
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

int mod_capability_state(const char *name) {
    int state = MOD_CAP_UNKNOWN;
    plat_mutex_lock(&caps_lock);
    for (int i = 0; i < ncaps; i++)
        if (!strcmp(caps[i], name)) state = caps_on[i] ? MOD_CAP_ON : MOD_CAP_OFF;
    plat_mutex_unlock(&caps_lock);
    // what runs with the game's own code: no setting turns it on
    if (state != MOD_CAP_ON && (!strcmp(name, "wasm-mods") || !strcmp(name, "mod-rules") || !strcmp(name, "game-events") || !strcmp(name, "chest-events") || !strcmp(name, "mod-tutorials") || !strcmp(name, "mod-screens") || !strncmp(name, "answer-", 7)))
        state = MOD_CAP_LACKS;
    return state;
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

// The enabled mod that owns a feature: the top one in priority order that names it (NULL: none), the lock held.
static const Mod *feature_mod(const char *feature) {
    for (int i = 0; i < nmods; i++)
        for (int k = 0; k < mods[i].nfeatures; k++)
            if (!strcmp(mods[i].features[k], feature)) return &mods[i];
    return NULL;
}

int mod_state_feature(const char *feature, char *owner, size_t cap) {
    if (!enabled() || !feature) return 0;
    plat_mutex_lock(&lock);
    init_once();
    const Mod *m = feature_mod(feature);
    if (m && owner && cap) snprintf(owner, cap, "%s", m->id);
    plat_mutex_unlock(&lock);
    return m != NULL;
}

// An option naming a setting ("@setting:<field>[=<option>]"): its value now. A field alone gives a bool's 0 or 1, an
// integer's value or an enum's option index; "=<option>" gives 1 when the field holds that option (true or false for a
// bool), else 0. -1 (the feature's default) when the page or field is missing or doesn't fit, logged once.
void mod_state_setting_source(ModSettingValue value) { setting_value = value; }
// setting ("<field>" or "<field>=<option>") on the page of mod folder page, now: NULL with the value in *got, else why
// it can't be read.
static const char *setting_now(const char *page, const char *setting, double *got) {
    char field[65], want[65] = "", opt[65];
    const char *eq = strchr(setting, '=');
    snprintf(field, sizeof field, "%.*s", eq ? (int)(eq - setting) : 64, setting);
    if (eq) snprintf(want, sizeof want, "%s", eq + 1);
    int type, value;
    *got = 0;
    if (!setting_value || !setting_value(page, field, &type, &value, opt, sizeof opt))
        return "its settings page has no such field";
    if (!eq) *got = value;
    else if (type == MOD_ENUM) *got = !strcmp(opt, want);
    else if (type == MOD_BOOL && (!strcmp(want, "true") || !strcmp(want, "false"))) *got = value == !strcmp(want, "true");
    else return type == MOD_BOOL ? "a bool field takes =true or =false" : "an integer field takes no =<option>";
    return NULL;
}
// A flag answered by "@setting:..." (flag_answer, without the lock held): 1 with the field's value now in *v, 0 when
// the owner's page can't give it (the flag then reads 0).
// Each test reads the page anew (mod_data_page_value): no copy here that a change on the Mods tab would have to reach.
// The pages' lock is also held while the Mods tab looks at a shown mod's mod.json (a stat once a second, a read when it
// changed), so a test can wait on that look; accepted: tests of such flags are few, and the look is short.
static int setting_flag(const char *owner, const char *answer, uint32_t *v) {
    char folder[65] = "";
    plat_mutex_lock(&lock);
    const Mod *m = mod_on(owner);
    if (m) snprintf(folder, sizeof folder, "%s", m->folder);
    plat_mutex_unlock(&lock);
    double got;
    if (!folder[0] || setting_now(folder, answer + 9, &got)) return 0;
    *v = (uint32_t)(int32_t)got;   // an integer field below 0 reads as the flag's whole number would
    return 1;
}
static int setting_option(const ModFeatureOption *o, double *v, int cap) {
    double got;
    const char *why = setting_now(o->page, o->setting, &got);
    if (why) {
        static char said[16][200];
        static int nsaid;
        char line[200];
        snprintf(line, sizeof line, "%s/%s.%s", o->page, o->feature, o->key);
        int seen = 0, last = 0;   // last: the 16th; none after it are logged
        plat_mutex_lock(&lock);
        for (int i = 0; i < nsaid && !seen; i++) seen = !strcmp(said[i], line);
        if (!seen && nsaid < 16) snprintf(said[nsaid++], sizeof said[0], "%s", line), last = nsaid == 16;
        else seen = 1;
        plat_mutex_unlock(&lock);
        if (!seen) rt_log("mods: %s/mod.json: option %s.%s (\"@setting:%s\") left out: %s", o->page, o->feature, o->key,
                          o->setting, why);
        if (last) rt_log("mods: options left out after this one are not logged");
        return -1;
    }
    if (cap > 0) v[0] = got;
    return 1;
}

// ---- variants and "@setting:" table values (docs/mod-settings.md): what the game reads at the start, so they follow the
// value a next-start field had when this run started (ModField.start_value)

static ModPageSource page_source;   // runtime/mod_data_pages.c's mod_data_page, once installed
void mod_state_page_source(ModPageSource page) { page_source = page; }

static _Thread_local int ask_next;
void mod_state_ask_next(int on) { ask_next = on; }

// The mod's page into *v (malloc'd; NULL with the reason in why when it has none, or it is refused).
static ModView *page_of(const char *folder, char *why, size_t cap) {
    ModView *v = malloc(sizeof *v);
    if (!v) rt_fatal("mod state: out of memory");   // not "no page": that would leave a mod with variants out
    int r = page_source ? page_source(folder, v) : 0;
    if (r == 1) {
        for (int i = 0; ask_next && i < v->field_count; i++) v->fields[i].start_value = v->fields[i].value;
        return v;
    }
    if (why && cap) {
        if (r < 0) snprintf(why, cap, "its settings page is refused (%s)", v->diagnostic);
        else snprintf(why, cap, "its mod.json has no settings page");
    }
    free(v);
    return NULL;
}

// Whether the variant "when" ("<field>=<option>", "<field>=true|false") holds on page v (NULL: the mod has no page that
// can be used, page_why says why) at this start: 1, 0, or -1 when it can't be used (the reason in why).
static int variant_holds(const ModView *v, const char *page_why, const char *when, char *why, size_t cap) {
    char field[65] = "", opt[65] = "";
    const char *eq = strchr(when, '=');
    if (!eq || eq - when > 64 || strlen(eq + 1) > 64) {
        snprintf(why, cap, "when \"%s\" is not \"<field>=<option>\"", when);
        return -1;
    }
    if (!v) {
        snprintf(why, cap, "when \"%s\": %s", when, page_why);
        return -1;
    }
    snprintf(field, sizeof field, "%.*s", (int)(eq - when), when);
    snprintf(opt, sizeof opt, "%s", eq + 1);
    const ModField *f = NULL;
    for (int i = 0; i < v->field_count && !f; i++)
        if (!strcmp(v->fields[i].id, field)) f = &v->fields[i];
    int r = -1;
    if (!f) snprintf(why, cap, "when \"%s\": its settings page has no field %s", when, field);
    else if (!f->next_start)
        snprintf(why, cap, "when \"%s\": field %s applies live; a variant is read at the start, so its field says "
                 "\"applies\": \"next-start\"", when, field);
    else if (f->type == MOD_BOOL && (!strcmp(opt, "true") || !strcmp(opt, "false")))
        r = (f->start_value != 0) == !strcmp(opt, "true");
    else if (f->type == MOD_BOOL)
        snprintf(why, cap, "when \"%s\": bool field %s takes =true or =false", when, field);
    else if (f->type == MOD_ENUM) {
        for (int i = 0; i < f->option_count && r < 0; i++)
            if (!strcmp(f->options[i].id, opt)) r = f->start_value == i;
        if (r < 0) snprintf(why, cap, "when \"%s\": field %s has no option %s", when, field, opt);
    } else
        snprintf(why, cap, "when \"%s\": integer field %s can't pick a variant (a bool or an enum can)", when, field);
    return r;
}

int mod_state_variants(const char *folder, char (*romfs)[MOD_VARIANT_PATH], int cap, char *why, size_t wcap) {
    ModManifest m;
    if (why && wcap) why[0] = 0;
    if (mod_manifest_look(folder, &m) != 1) return 0;
    int n = 0;
    char line[300], page_why[300] = "";
    if (m.variants_bad[0]) {
        if (why && wcap) snprintf(why, wcap, "its mod.json's variants: %s", m.variants_bad);
        n = -1;
    }
    // once for them all. A mod.json caught while it is written reads as a refused page: the mod is left out for this
    // look, and the next look (runtime/romfs_mods.c, at each change of the file) reads it again.
    ModView *v = n >= 0 && m.nvariants ? page_of(folder, page_why, sizeof page_why) : NULL;
    for (int i = 0; n >= 0 && i < m.nvariants; i++) {
        int r = variant_holds(v, page_why, m.variants[i].when, line, sizeof line);
        if (r < 0) {
            if (why && wcap) snprintf(why, wcap, "variant %s: %s", m.variants[i].romfs, line);
            n = -1;
        } else if (r && n < cap) {
            snprintf(romfs[n++], MOD_VARIANT_PATH, "%s", m.variants[i].romfs);
        }
    }
    free(v);
    mod_manifest_free(&m);
    return n;
}

int mod_state_variant_dir(const char *dir, const char *folder, const char *romfs) {
    char path[1400];
    int len = snprintf(path, sizeof path, "%s/%s/%s", dir, folder, romfs);
    if (len <= 0 || (size_t)len >= sizeof path) return 0;
    for (int i = len - (int)strlen(romfs); i <= len; i++) {
        if (i < len && path[i] != '/') continue;
        char c = path[i];
        path[i] = 0;
        int kind = plat_fs_kind(path);
        path[i] = c;
        if (kind != PLAT_FS_DIR) return 0;
    }
    return 1;
}

BdatSetting *mod_state_setting_values(const char *folder, int *n) {
    *n = 0;
    ModView *v = page_of(folder, NULL, 0);
    if (!v) return NULL;
    int count = 0;
    for (int i = 0; i < v->field_count; i++) {
        const ModField *f = &v->fields[i];
        if (f->next_start) count += 1 + (f->type == MOD_BOOL ? 2 : f->type == MOD_ENUM ? f->option_count : 0);
    }
    enum { NAME = 132 };   // "<field>=<option>", 64 bytes each
    BdatSetting *out = count ? malloc((size_t)count * (sizeof *out + NAME)) : NULL;
    if (count && !out) rt_fatal("mod state: out of memory");   // not "no field": that would leave cells out
    char *names = out ? (char *)(out + count) : NULL;
    for (int i = 0; out && i < v->field_count; i++) {
        const ModField *f = &v->fields[i];
        if (!f->next_start) continue;   // a live field changes while the game runs; tables are read once
        int x = f->start_value;
#define PUT(val, lo, hi, ...)                                                                                          \
    do {                                                                                                               \
        char *nm = names + (size_t)*n * NAME;                                                                          \
        snprintf(nm, NAME, __VA_ARGS__);                                                                               \
        out[(*n)++] = (BdatSetting){nm, (val), (lo), (hi)};                                                            \
    } while (0)
        if (f->type == MOD_BOOL) {
            PUT(x != 0, 0, 1, "%s", f->id);
            PUT(x != 0, 0, 1, "%s=true", f->id);
            PUT(x == 0, 0, 1, "%s=false", f->id);
        } else if (f->type == MOD_ENUM) {
            PUT(x, 0, f->option_count - 1, "%s", f->id);
            for (int o = 0; o < f->option_count; o++) PUT(x == o, 0, 1, "%s=%s", f->id, f->options[o].id);
        } else {
            PUT(x, f->minimum, f->maximum, "%s", f->id);
        }
#undef PUT
    }
    free(v);
    if (!*n) {
        free(out);
        return NULL;
    }
    return out;
}

int mod_state_option(const char *feature, const char *key, double *v, int cap) {
    if (!enabled() || !feature || !key) return -1;
    int got = -1;
    ModFeatureOption setting;
    setting.setting[0] = 0;
    plat_mutex_lock(&lock);
    init_once();
    const Mod *m = feature_mod(feature);   // the mod that owns the feature: its options, or none
    for (int k = 0; m && k < m->noptions && got < 0; k++) {
        const ModFeatureOption *o = &m->options[k];
        if (strcmp(o->feature, feature) || strcmp(o->key, key)) continue;
        got = o->n;
        if (o->setting[0]) setting = *o;
        else for (int x = 0; x < o->n && x < cap; x++) v[x] = o->v[x];
    }
    plat_mutex_unlock(&lock);
    // looked up outside the state's lock: the page may read its mod.json the first time
    if (setting.setting[0]) got = setting_option(&setting, v, cap);
    return got;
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

int mod_state_count_values(const char *owner, const char *prefix) {
    const size_t len = strlen(prefix);
    int n = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; i < nvals; i++) n += vals[i].runtime && !strcmp(vals[i].owner, owner) && !strncmp(vals[i].name, prefix, len);
    plat_mutex_unlock(&lock);
    return n;
}

// ---- the mod catalog's "Forget this save's data" (mod_state.h); the lock held while it counts or drops
static int forget_locked(const char *owner, int drop) {
    int n = 0, k = 0;
    for (int i = 0; i < nvals; i++) {
        int mine = !strcmp(vals[i].owner, owner);
        n += mine && strcmp(vals[i].name, "logic/_seed");   // made again at once (runtime/mod_rules.c): nothing to forget
        if (!drop || !mine) vals[k++] = vals[i];
    }
    if (drop) nvals = k, val_listed = 0;
    for (int i = nraws - 1; i >= 0; i--)
        if (!strcmp(raws[i].owner, owner)) {
            n++;
            if (drop) drop_raw(i);
        }
    k = 0;
    for (int i = 0; i < nsite_recs; i++) {
        int mine = !strcmp(site_recs[i].owner, owner);
        // one in the game's table is counted below; one not found is nothing kept
        n += mine && memcmp(site_recs[i].state, NOT_FOUND, SITE_BYTES) && !site_of(sites, nsites, owner, site_recs[i].name);
        if (!drop || !mine) site_recs[k++] = site_recs[i];
    }
    if (drop) nsite_recs = k;
    const uint64_t gd = LD64(GAMEDATA_PTR);
    for (int i = 0; gd && i < nsites; i++) {   // the game holds these: the next save writes them as not found
        uint8_t now[SITE_BYTES];
        if (strcmp(sites[i].owner, owner)) continue;
        site_now(gd, &sites[i], now);
        if (!memcmp(now, NOT_FOUND, SITE_BYTES)) continue;
        n++;
        if (!drop) continue;
        memcpy(sites[i].state, now, SITE_BYTES);
        sites[i].forgot = 1;
    }
    return n;
}

int mod_state_has(const char *owner) {
    if (!owner || !*owner || !mod_state_current()) return 0;   // also off with XCX_MOD_STATE=0
    plat_mutex_lock(&lock);
    int n = forget_locked(owner, 0);
    plat_mutex_unlock(&lock);
    return n;
}

int mod_state_forget(const char *owner) {
    if (!owner || !*owner || !mod_state_current()) return 0;   // also off with XCX_MOD_STATE=0
    plat_mutex_lock(&lock);
    int n = forget_locked(owner, 1);
    __atomic_add_fetch(&forgets, 1, __ATOMIC_ACQ_REL);
    plat_mutex_unlock(&lock);
    rt_log("mod state: forgot %d entries of %s in this save", n, owner);
    return n;
}

int mod_state_slot_needs(const char *slot, ModNeed *out, int cap) {
    if (!enabled() || (slot && !mod_state_slot_file(slot))) return 0;
    ModNeed *list = NULL;
    char dir[sizeof save_dir], slot_file[SLOT_ID];
    int n = 0, mine = !slot;
    plat_mutex_lock(&lock);
    snprintf(dir, sizeof dir, "%s", save_dir);
    if (!mine) mine = slot_ahead(slot);
    if (mine) {   // the save in play, also in a slot it is being written to: its file is still the one before
        n = nneeds;
        for (int i = 0; i < n && i < cap; i++) out[i] = needs[i];
    }
    plat_mutex_unlock(&lock);
    if (mine || !dir[0]) return n;
    char path[1300];
    uint64_t size = 0;
    uint32_t file_time, time = 0;
    snprintf(path, sizeof path, "%s/mods/state-%s.json", dir, slot);
    char *text = plat_file_exists(path) ? checked_text(path, &size, &file_time, 0) : NULL;
    if (!text) return size == (uint64_t)UNREAD ? -1 : 0;
    J j = {text, text + size, 0, 0};
    const char *k;
    int kn, first = 1, seen = 0;
    if (!jlit(&j, '{')) j.bad = 1;
    while (!j.bad && !seen && jmember(&j, &first, &k, &kn)) {
        if ((seen = jeq(k, kn, "needs"))) n = read_needs(&j, &list, &time, slot_file);
        else jskip(&j);
    }
    if (n && (j.bad || needs_stale(dir, slot, file_time, time, slot_file))) n = 0;
    for (int i = 0; i < n && i < cap; i++) out[i] = list[i];
    free(list);
    free(text);
    return n;
}

int mod_state_slot_time(const char *slot, uint32_t *time) {
    char dir[sizeof save_dir], path[1300];
    uint64_t size;
    *time = 0;
    if (!mod_state_slot_file(slot) || !mod_state_save_dir(dir, sizeof dir)) return 0;
    snprintf(path, sizeof path, "%s/mods/state-%s.json", dir, slot);
    char *text = plat_file_exists(path) ? checked_text(path, &size, time, 0) : NULL;
    free(text);
    return text != NULL;
}

uint32_t mod_state_loaded_time(void) {
    const uint64_t gd = LD64(GAMEDATA_PTR);
    return gd ? LD32(gd + GD_SAVE_TIME) : 0;
}

int mod_state_mod_running(const char *id) {
    if (!id || !*id || !enabled()) return 0;
    plat_mutex_lock(&lock);
    init_once();
    const Mod *m = mod_on(id);
    int runs = m ? mod_runs(m) : -1;
    plat_mutex_unlock(&lock);
    return runs >= 0 ? runs : lua_alone(id);
}

int mod_state_needed(const char *id) {
    if (!id || !*id || !mod_state_current()) return 0;
    plat_mutex_lock(&lock);
    const Mod *m = mod_on(id);
    int yes = need_of(needs, nneeds, id) || (m && marked_now(m));
    plat_mutex_unlock(&lock);
    return yes;
}

int mod_state_play_needs(ModNeed *out, int cap, int *unsaved) {
    int n = 0;
    if (!mod_state_current()) return 0;
    plat_mutex_lock(&lock);
    for (int i = 0; i < nneeds; i++, n++)
        if (n < cap) out[n] = needs[i], unsaved[n] = needs_unsaved;
    for (int i = 0; i < nmods; i++) {
        if (need_of(needs, nneeds, mods[i].id) || !marked_now(&mods[i])) continue;
        if (n < cap) {
            snprintf(out[n].id, sizeof out[n].id, "%.63s", mods[i].id);
            snprintf(out[n].name, sizeof out[n].name, "%.95s", mods[i].name);
            snprintf(out[n].version, sizeof out[n].version, "%.31s", mods[i].version);
            unsaved[n] = 1;
        }
        n++;
    }
    plat_mutex_unlock(&lock);
    return n;
}

// The answer of a declared flag by owner and name ("" none), the lock held (mod_state_flag_value, ..._set_flag).
static void answer_of(const char *owner, const char *name, char answer[MOD_ID_ANSWER], int *say) {
    answer[0] = 0;
    *say = 0;
    for (int i = 0; i < ndecls; i++)
        if (decls[i].kind == K_FLAG && !strcmp(decls[i].owner, owner) && !strcmp(decls[i].name, name)) {
            answer_of_decl(&decls[i], answer, say);
            return;
        }
}

// A flag a mod's mod.json declares, by its owner and name there (runtime/mod_events.c, a mod's flag action): its type
// (the game's flag type, its bits) or 0 when the owner is off or declares no such flag.
int mod_state_read(uint32_t generation) { return !enabled() || __atomic_load_n(&list_gen, __ATOMIC_ACQUIRE) == generation; }

int mod_state_owner_on(const char *owner) {
    if (!owner || !enabled()) return 0;
    plat_mutex_lock(&lock);
    init_once();
    const int on = owner_on(owner);
    plat_mutex_unlock(&lock);
    return on;
}

uint32_t mod_state_flag_type(const char *owner, const char *name) {
    if (!owner || !name || !enabled()) return 0;
    uint32_t type = 0;
    plat_mutex_lock(&lock);
    init_once();
    for (int i = 0; i < ndecls && !type; i++)
        if (decls[i].kind == K_FLAG && !strcmp(decls[i].owner, owner) && !strcmp(decls[i].name, name) && owner_on(owner))
            type = decls[i].type;
    plat_mutex_unlock(&lock);
    return type;
}

// Such a flag's value now (0 until set); 1 when it is declared and on.
int mod_state_flag_value(const char *owner, const char *name, uint32_t *v) {
    if (!mod_state_flag_type(owner, name)) return 0;
    char answer[MOD_ID_ANSWER];
    uint32_t got = 0;
    int say, nobody;
    plat_mutex_lock(&lock);
    answer_of(owner, name, answer, &say);
    plat_mutex_unlock(&lock);
    if (flag_answer(owner, name, answer, &got, &nobody)) {
        if (nobody && say) answer_said(owner, name, answer);
    } else {
        plat_mutex_lock(&lock);
        const Value *e = val_of(owner, name, 0);
        got = e ? e->value : 0;
        plat_mutex_unlock(&lock);
    }
    if (v) *v = got;
    return 1;
}

// Sets such a flag as the game's flag set would (mod_flag_set): kept in the mod state under its owner and name. 1 when
// it is declared and on.
int mod_state_set_flag(const char *owner, const char *name, uint32_t v) {
    if (!mod_state_flag_type(owner, name)) return 0;
    char answer[MOD_ID_ANSWER];
    int say;
    plat_mutex_lock(&lock);
    answer_of(owner, name, answer, &say);
    plat_mutex_unlock(&lock);
    if (flag_hear(owner, name, answer, v)) return 1;
    plat_mutex_lock(&lock);
    val_set(owner, name, 0, v);
    plat_mutex_unlock(&lock);
    return 1;
}

uint32_t mod_state_loads(void) {
    plat_mutex_lock(&lock);
    uint32_t n = loads;
    plat_mutex_unlock(&lock);
    return n;
}

uint32_t mod_state_switches(void) {
    return __atomic_load_n(&switches, __ATOMIC_ACQUIRE);
}

int mod_state_saved_version(const char *owner, char *out, int cap) {
    int found = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; i < nsaved_versions && !found; i++)
        if (!strcmp(saved_versions[i].owner, owner)) found = 1, snprintf(out, (size_t)cap, "%s", saved_versions[i].version);
    plat_mutex_unlock(&lock);
    return found;
}

uint32_t mod_state_save_loads(void) {
    return __atomic_load_n(&save_loads, __ATOMIC_ACQUIRE);
}

uint32_t mod_state_forgets(void) {
    return __atomic_load_n(&forgets, __ATOMIC_ACQUIRE);
}

int mod_state_current(void) {
    if (!enabled()) return 0;
    uint64_t gd = LD64(GAMEDATA_PTR);
    plat_mutex_lock(&lock);
    int cur = gd && held && LD32(gd + GD_SAVE_TIME) == stamp && !(pending[0] && pending_title) && !differ_since;
    plat_mutex_unlock(&lock);
    return cur;
}

int mod_state_same_play(void) {
    if (!enabled()) return 0;
    uint64_t gd = LD64(GAMEDATA_PTR);
    plat_mutex_lock(&lock);
    uint32_t now = gd ? LD32(gd + GD_SAVE_TIME) : 0;
    int same = gd && held && !(pending[0] && pending_title);
    // A save time that moved: what mod_state_update asks before the state follows it (same_world is 0 at the title). With
    // the in-game Load screen up it is the picked save's, the last save's state still in place. Once that save's state is
    // applied, with the screen still up, the times are equal again: save.loaded fires then, and rules hear it. (So they are
    // for a save with no usable state file once the state has followed its time, until mod_state_menu_load clears it.)
    if (same && (now != stamp || differ_since))
        same = !was_title && !differ_title && same_world() && !__atomic_load_n(&load_screen, __ATOMIC_ACQUIRE);
    plat_mutex_unlock(&lock);
    return same;
}
