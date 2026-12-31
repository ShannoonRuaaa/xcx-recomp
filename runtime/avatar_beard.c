// Mustache and Beard styles in the character creator (avatar_beard.h; docs/character-creator-beards.md).
//
// A head's facial hair is a set of named components: higeUA to higeUD for the Mustache, higeDA to higeDD for the Beard.
// The model controller's facial-hair loop (main+0x32c8a4) sets their floats to 1 or 0 from two bits of the avatar
// record, and the creator's Mustache and Beard grids have two items each (none, the face's own). The head mod that
// tools/beard_mod.py builds gives each of the seven male heads one more component per style (higeU<n>, higeD<n>) and a
// manifest with the style counts. While that mod is on (its mod.json names AVATAR_BEARD_FEATURE), this file
//   - makes each grid one item per style long, each item and category row with the picture of its style on the face
//     being edited (avatar_beard_icons.c; without the pictures the extra items show the game's icon of the second item),
//   - keeps the picked item and the item under the cursor (the game keeps only on or off),
//   - switches on exactly the components of those items on the creator's avatar,
//   - keeps the picks in <profile>/facial-hair.txt, keyed by a hash of the look in the avatar record, so a saved avatar
//     loaded in the creator gets its styles back.
//   - in the field, gives the player's own avatar the styles of its record's line in that file (player_model.c says
//     which model is the player's).
//   - says which model draws which styles, so that runtime/avatar_beard_fit.c moves them by the player's own values.
// Every other model keeps the game's own components and has the numbered ones off: they start at 1 and the game never
// sets them. Without the mod there are no numbered components and every hook leaves the game's values alone, as they
// do while its feature is off.
#include "avatar_beard.h"
#include "avatar_beard_fit.h"
#include "avatar_beard_icons.h"
#include "avatar_hair.h"
#include "avatar_record.h"
#include "coop_facial.h"
#include "creator_ui.h"
#include "flag_store.h"
#include "host.h"
#include "mod_state.h"
#include "player_model.h"
#include "romfs_mods.h"
#include "test_hooks.h"
#include "platform/platform.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAIN_BASE 0x7000000000ull
#define HIGE_CALLER (MAIN_BASE + 0x76d814)   // return address of the creator's category list's HigeType question
#define UI_TAB 0x5fc          // u16: the creator's tab (below 3: the gender and base selection; 5: Hair)
#define TAB_AVATAR_DATA 10    // the tab word while the Save/Load Avatar Data window is up (every editing tab opens it)
#define UI_MUSTACHE 0x714     // u32: the Mustache grid's picked item; the record loader sets it to 0 or 1 (record bit 5)
#define UI_BEARD 0x718        // u32: the Beard grid's picked item (record bit 6)
#define UI_FOCUS 0x758        // u32: 1 while the grid has the focus
#define UI_RECORD 0xac        // the avatar record the creator edits
#define GRID_CURSOR 0xc       // u32 of the grid widget (creator_ui.h CREATOR_UI_GRID)
#define GRID_ITEMS 0x850      // u64 begin and end of the grid's 12-byte items
#define CTL_DIRTY 0x2c0       // u32 of the model controller: bit 2 runs its facial-hair loop again
#define LOOK_FLAGS (0x57 - RECORD_LOOK)   // the look's byte with bit 5 Mustache on, bit 6 Beard on
#define KIND_MUSTACHE 8       // the category list's kinds
#define KIND_BEARD 9
#define GRID_BEARD 8          // the grid item loop's kind of the Beard grid (7 is the Mustache's; recomp/avatar_beard.py)
#define ICON_MUSTACHE 7       // the icon kinds of the two, in the struct the cell lookup reads
#define ICON_BEARD 8
#define MALE_FACES 7          // base faces 0 to 6 (MNU_AvatarCharList)
#define COMP_ARRAY 0x10       // the component finder: its entries' array, and at [finder]+0x74 their count
#define COMP_COUNT 0x74
#define COMP_STRIDE 0xb0
#define COMP_VALUE 0xa4       // the float of an entry
#define COMP_MAX 256
#define EDIT_BYTES 6          // a loaded record whose look differs from the last in at most this many bytes is the player's edit
                              // (a slider step changes one or two); more is another avatar or a preset

// XCX_BEARD_TRACE (runtime/cfg_rows/test_avatar_beard.inc): log what the hooks see.
static int verbose(void) {
    static int v = -1;
    if (!TEST_HOOKS_ON()) return 0;
    if (v < 0) v = test_key_set("XCX_BEARD_TRACE");
    return v;
}

// ---- the manifest: the style counts of the served head mod

static const uint32_t max_style[2] = {AVATAR_BEARD_MAX_MUSTACHES, AVATAR_BEARD_MAX_BEARDS};
static uint32_t n_style[2];     // [0] Mustache, [1] Beard: the installed mod's counts, 0 without the mod
static uint64_t styles_hash;    // the manifest's styles line: which donor is at each style number; 0 without the line
typedef AvatarBeardBones BoneTable[MALE_FACES][2][AVATAR_BEARD_MAX_BEARDS];   // [face][0 Mustache, 1 Beard][style - 1]; bones 0: not named
static BoneTable style_bones;   // the manifest's fit lines
static int pictured;            // the pictures show the installed styles (avatar_beard_icons_match)
static PlatMutex probe_lock;    // one thread reads the manifest at a time: the game's threads and the file lookups ask
static uint32_t probed = ~0u;   // romfs_mods_generation() when the manifest was last looked for

#define MANIFEST_NAME "facial-hair-styles.txt"
#define MANIFEST_MAGIC "xcx-facial-hair-styles"
#define MANIFEST_VERSION 1
#define MANIFEST_HEAD "chr/fc/fc111002.wimdo"   // a head file of the mod; the manifest sits beside its romfs folder
#define MANIFEST_TAIL "/romfs/" MANIFEST_HEAD

// A fit line, "fit <head> <U|D><style> <bones> <first> <last> <x> <y> <z>": the bones a style hangs on (AvatarBeardBones). A
// line that is no such line leaves the style without them, like a line that is not there.
static void manifest_fit(const char *line, BoneTable t) {
    static const char *const heads[MALE_FACES] = {"fc111002", "fc121001", "fc121002", "fc121003", "fc131001", "fc131002", "fc131003"};   // by base face
    char head[9], kind, extra;
    unsigned style, bones, first, last;
    int x, y, z;
    if (sscanf(line, "fit %8s %c%1u %4u %4u %4u %5d %5d %5d %c", head, &kind, &style, &bones, &first, &last, &x, &y, &z, &extra) != 9) return;
    int beard = kind == 'D';
    if ((!beard && kind != 'U') || !style || style > max_style[beard] || first > last || last >= bones) return;
    for (int f = 0; f < MALE_FACES; f++)
        if (!strcmp(head, heads[f])) t[f][beard][style - 1] = (AvatarBeardBones){(uint16_t)bones, (uint16_t)first, (uint16_t)last, (int16_t)x, (int16_t)y, (int16_t)z};
}

// The version line, the counts, the styles line ("styles <16 hex digits>", the first 8 bytes of the SHA-256 of the
// donor head names; docs/facial-hair-mod.md, "The manifest") and the fit lines. The version line comes first, after blank lines and
// comments at most; a file without it is refused. Every other line (a mesh line of any length, a comment) is skipped.
// 0, with the reason in *why, when the file can't be used.
static int manifest_read(const char *path, uint32_t out[2], uint64_t *hash, BoneTable bones, const char **why) {
    FILE *f = fopen(path, "r");
    if (!f) {
        *why = "cannot be opened";
        return 0;
    }
    char line[80];
    long got[2] = {0, 0};
    int ok = 1, versioned = 0;
    while (ok && fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        int whole = !n || line[n - 1] == '\n' || feof(f);
        if (!whole) {   // longer than any line read here
            int ch;
            while ((ch = fgetc(f)) != EOF && ch != '\n') {}
        }
        char key[32], num[17], extra;
        if (!versioned) {
            size_t lead = strspn(line, " \t\r\n");
            if (whole && (!line[lead] || line[lead] == '#')) continue;   // a blank line or a comment
            if (!whole || sscanf(line, "%31s %11[0-9] %c", key, num, &extra) != 2 || strcmp(key, MANIFEST_MAGIC)) {
                *why = "does not start with its version line";
                ok = 0;
            } else if (strtol(num, NULL, 10) != MANIFEST_VERSION) {
                *why = "has a format version this build does not know";
                ok = 0;
            }
            versioned = 1;
            continue;
        }
        if (!whole) continue;
        if (sscanf(line, "styles %16[0-9a-f] %c", num, &extra) == 1 && strlen(num) == 16) {
            *hash = strtoull(num, NULL, 16);
            continue;
        }
        manifest_fit(line, bones);
        if (sscanf(line, "%31s %11[-0-9] %c", key, num, &extra) != 2) continue;
        long v = strtol(num, NULL, 10);
        if (!strcmp(key, "upper")) {
            got[0] = v;
        } else if (!strcmp(key, "lower")) {
            got[1] = v;
        }
    }
    if (ok && ferror(f)) {
        *why = "cannot be read";
        ok = 0;
    }
    fclose(f);
    if (ok && !versioned) *why = "does not start with its version line";
    if (!ok || !versioned) return 0;
    for (int i = 0; i < 2; i++) {
        long v = got[i] < 0 ? 0 : got[i] > (long)max_style[i] ? (long)max_style[i] : got[i];
        if (v != got[i]) rt_log("avatar beard: %s: %s %ld is limited to %ld", path, i ? "lower" : "upper", got[i], v);
        out[i] = (uint32_t)v;
    }
    return 1;
}

static int tail_is(const char *s, const char *tail) {   // the file systems' case of the mod's names may differ
    size_t n = strlen(s), t = strlen(tail);
    if (n < t) return 0;
    for (size_t i = 0; i < t; i++) {
        char a = s[n - t + i], b = tail[i];
        if (a != b && !(a >= 'A' && a <= 'Z' && a - 'A' + 'a' == b)) return 0;
    }
    return 1;
}

static void manifest_probe(void) {
    uint32_t was[2] = {n_style[0], n_style[1]};
    uint64_t was_hash = styles_hash;
    n_style[0] = n_style[1] = 0;
    styles_hash = 0;
    memset(style_bones, 0, sizeof style_bones);
    pictured = 0;
    char path[ROMFS_MOD_PATH_CAP];
    const char *why = NULL;
    if (romfs_mod_file(MANIFEST_HEAD, path, sizeof path)) {
        if (tail_is(path, MANIFEST_TAIL)) {
            memcpy(path + strlen(path) - (sizeof MANIFEST_TAIL - 1), "/" MANIFEST_NAME, sizeof "/" MANIFEST_NAME);   // shorter than what it replaces
            uint64_t hash = 0;
            if (manifest_read(path, n_style, &hash, style_bones, &why)) styles_hash = hash;
            else memset(style_bones, 0, sizeof style_bones);
            pictured = avatar_beard_icons_match(n_style[0], n_style[1], styles_hash);
        } else {
            why = "is not beside a romfs folder";
        }
    }
    static int said_no_hash;   // once a run: a mod built before the styles line, or by another tool
    if (!why && n_style[0] + n_style[1] && !styles_hash && !said_no_hash) {
        said_no_hash = 1;
        rt_log("avatar beard: %s has no styles line: saved picks are worn whatever styles they were picked from", MANIFEST_NAME);
    }
    static const BoneTable none;
    static int said_no_bones;   // once a run: a mod built before the fit lines
    if (!why && n_style[0] + n_style[1] && !memcmp(style_bones, none, sizeof none) && !said_no_bones) {
        said_no_bones = 1;
        rt_log("avatar beard: the facial hair mod was built by an older version of XCX Recomp (%s): build it again with tools/beard_mod.py, "
               "for the mod.json that turns the rows on and the lines that your own size, position and tilt for a mustache or beard need", path);
    }
    if (n_style[0] == was[0] && n_style[1] == was[1] && styles_hash == was_hash && !why) return;
    if (why) rt_log("avatar beard: the head mod's %s %s: the Mustache and Beard grids are the game's", MANIFEST_NAME, why);
    else if (n_style[0] + n_style[1]) rt_log("avatar beard: %u Mustache and %u Beard styles, styles %016llx (%s)", n_style[0], n_style[1], (unsigned long long)styles_hash, path);
    else rt_log("avatar beard: no facial hair styles installed: the Mustache and Beard grids are the game's");
}

// Whether a head mod with styles is served and an enabled mod names AVATAR_BEARD_FEATURE. The manifest is read again
// when the enabled mods change. The feature is asked every time and never kept with it: runtime/mod_state.c reads the
// mods' mod.json again up to half a second after that change, so a kept answer could be the old list's. Without a head
// mod's styles nothing is asked.
static int feature_on(void) {
    uint32_t gen = romfs_mods_generation();
    if (gen != __atomic_load_n(&probed, __ATOMIC_ACQUIRE)) {
        plat_mutex_lock(&probe_lock);
        if (gen != probed) {
            manifest_probe();
            __atomic_store_n(&probed, gen, __ATOMIC_RELEASE);
        }
        plat_mutex_unlock(&probe_lock);
    }
    return n_style[0] + n_style[1] > 0 && mod_state_feature(AVATAR_BEARD_FEATURE, NULL, 0);
}

int avatar_beard_installed(uint32_t n[2], uint64_t *styles) {
    int on = feature_on();
    plat_mutex_lock(&probe_lock);
    n[0] = n_style[0];
    n[1] = n_style[1];
    *styles = styles_hash;
    plat_mutex_unlock(&probe_lock);
    return on;
}

int avatar_beard_bones(uint32_t face, int beard, uint32_t style, AvatarBeardBones *out) {
    if (!feature_on() || face >= MALE_FACES || !style || style > max_style[!!beard]) return 0;
    plat_mutex_lock(&probe_lock);
    *out = style_bones[face][!!beard][style - 1];
    plat_mutex_unlock(&probe_lock);
    return out->bones != 0;
}

// The grid (0 Mustache, 1 Beard) shows our pictures: the sheet the game has is ours and of the installed styles.
static int pictures(int beard) { return avatar_beard_icons_on(beard) && pictured; }

// ---- the picks file: <profile>/facial-hair.txt
//
// The first line is SIDE_HEAD, then one line "<record key> <Mustache style> <Beard style> <styles>" per avatar, the line
// used the longest time ago first. The key and the styles are 16 hex digits; the styles are the manifest's styles line
// when the picks were made (0: not known). A version 1 file (SIDE_HEAD_1, lines without the styles) is read as lines of
// unknown styles and written as version 2. A line whose styles are another list than the installed mod's keeps its
// picks, and the avatar wears nothing until the player picks again. A file this build can't read whole (another first
// line, more lines than SIDE_MAX, a read error) is left as it is: nothing is written to it for the rest of the run.
//
// Changes go to the table, and the file is written once nothing changed for SIDE_IDLE ticks (the creator's update),
// when the creator closes (avatar_beard_present, each present) and when the game exits (avatar_beard_flush). A line the
// file may have is never renamed: a saved game can hold that record. An edit of it adds a line, and SIDE_MAX bounds the
// file; only a line this visit added and that was not written since (a slider dragged) is renamed.
#define SIDE_NAME "facial-hair.txt"
#define SIDE_HEAD "xcx-facial-hair-sidecar 2"
#define SIDE_HEAD_1 "xcx-facial-hair-sidecar 1"
#define SIDE_MAX 512
#define SIDE_IDLE 60          // ticks (60 Hz) without a change before the file is written
typedef struct { uint64_t key, styles; uint8_t st[2], written; } SideLine;   // written: the file may have the line
static SideLine side[SIDE_MAX];
static int side_n;
static enum { SIDE_UNREAD, SIDE_READ, SIDE_REFUSED } side_state;
static uint64_t own_key;      // the line this creator visit added or renamed last: an edit of that record may rename it
// The table's lock. It is not recursive, so each holder takes it once and calls nothing that takes it again:
// avatar_beard_pick and edited around their side_put, apply_record for its whole body (the creator's thread changes the
// table), side_flush around the file's write (a present or the exit), and field_picks around its side_find (the field's
// read). No other lock is taken while it is held.
static PlatMutex side_lock;
static int side_dirty;        // atomic: the table has changes the file does not have
static uint64_t side_changed; // frame_step_ticks() of the last change (the creator's thread alone)

static int side_path(char *out, size_t cap) {
    const char *dir = rt_config()->profile;
    return dir && snprintf(out, cap, "%s/" SIDE_NAME, dir) < (int)cap;
}

static void side_refuse(const char *path, const char *why) {
    side_state = SIDE_REFUSED;
    side_n = 0;
    rt_log("avatar beard: %s %s: it is left as it is, and the picks of this run are not kept", path, why);
}

// One line of ours: "<key> <Mustache style> <Beard style>", then the styles (16 hex digits) or nothing (version 1).
static int side_parse(const char *line, unsigned long long *k, unsigned *a, unsigned *b, unsigned long long *h) {
    int n = 0;
    if (sscanf(line, "%16llx %u %u%n", k, a, b, &n) != 3) return 0;
    const char *p = line + n + strspn(line + n, " \t");
    *h = 0;
    size_t d = strspn(p, "0123456789abcdef");
    if (d == 16) {
        *h = strtoull(p, NULL, 16);
        p += d;
    } else if (d) {
        return 0;
    }
    return !p[strspn(p, " \t\r\n")];
}

static void side_load(void) {
    if (side_state != SIDE_UNREAD) return;
    side_state = SIDE_READ;
    char path[ROMFS_MOD_PATH_CAP];
    if (!side_path(path, sizeof path)) return;
    FILE *f = fopen(path, "r");
    if (!f) {
        if (errno != ENOENT) side_refuse(path, "cannot be read");
        return;
    }
    char line[64];
    if (fgets(line, sizeof line, f)) line[strcspn(line, "\r\n")] = 0;
    else line[0] = 0;
    if (strcmp(line, SIDE_HEAD) && strcmp(line, SIDE_HEAD_1)) {
        fclose(f);
        side_refuse(path, "does not start with \"" SIDE_HEAD "\" or \"" SIDE_HEAD_1 "\"");
        return;
    }
    int skipped = 0;
    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        if (n && line[n - 1] != '\n' && !feof(f)) {   // longer than a line of ours
            int ch;
            while ((ch = fgetc(f)) != EOF && ch != '\n') {}
            skipped++;
            continue;
        }
        unsigned long long k, h;
        unsigned a, b;
        if (!side_parse(line, &k, &a, &b, &h) || a > max_style[0] || b > max_style[1]) {
            skipped += strspn(line, " \t\r\n") != n;   // blank lines are not counted
            continue;
        }
        if (side_n == SIDE_MAX) {
            fclose(f);
            side_refuse(path, "has more lines than this build keeps");
            return;
        }
        side[side_n++] = (SideLine){k, h, {(uint8_t)a, (uint8_t)b}, 1};
    }
    if (ferror(f)) {   // a read error partway: the lines after it are not known, so the file is not ours to rewrite
        fclose(f);
        side_refuse(path, "cannot be read");
        return;
    }
    fclose(f);
    rt_log("avatar beard: %d lines read from %s%s", side_n, path, skipped ? " (some lines were not ours and are dropped at the next write)" : "");
}

// Under side_lock. Every line counts as written afterwards, also when the write failed: the file may have it.
static void side_save(void) {
    char path[ROMFS_MOD_PATH_CAP];
    if (side_state != SIDE_READ || !side_path(path, sizeof path)) return;
    static char buf[sizeof SIDE_HEAD + SIDE_MAX * 40];   // a line is at most 16 + 1 + 1 + 1 + 1 + 1 + 16 + 1 characters
    int n = snprintf(buf, sizeof buf, SIDE_HEAD "\n");
    for (int i = 0; i < side_n; i++) {
        n += snprintf(buf + n, sizeof buf - (size_t)n, "%016llx %u %u %016llx\n", (unsigned long long)side[i].key, side[i].st[0],
                      side[i].st[1], (unsigned long long)side[i].styles);
        side[i].written = 1;
    }
    if (!plat_file_write_atomic(path, buf, (size_t)n)) rt_log("avatar beard: cannot write %s", path);
}

// The table changed (under side_lock, on the creator's thread): the file is written once it stays so for SIDE_IDLE.
static void side_mark(void) {
    side_changed = frame_step_ticks();
    __atomic_store_n(&side_dirty, 1, __ATOMIC_RELEASE);
}

static void side_flush(void) {
    plat_mutex_lock(&side_lock);
    if (__atomic_exchange_n(&side_dirty, 0, __ATOMIC_ACQ_REL)) side_save();
    plat_mutex_unlock(&side_lock);
}

void avatar_beard_present(void) {
    if (__atomic_load_n(&side_dirty, __ATOMIC_ACQUIRE) && !creator_ui()) side_flush();
}

void avatar_beard_flush(void) {
    if (__atomic_load_n(&side_dirty, __ATOMIC_ACQUIRE)) side_flush();
}

static int side_find(uint64_t key) {
    side_load();
    for (int i = 0; i < side_n; i++)
        if (side[i].key == key) return i;
    return -1;
}

// Line i's picks were made from another list of styles than the installed mod's (both known).
static int side_stale(int i) { return side[i].styles && styles_hash && side[i].styles != styles_hash; }

// Line i is the one used last now: it moves to the end. Its new index.
static int side_touch(int i) {
    SideLine l = side[i];
    memmove(side + i, side + i + 1, sizeof side[0] * (size_t)(side_n - 1 - i));
    side[side_n - 1] = l;
    return side_n - 1;
}

// The picks of the record key (under side_lock), from the installed mod's list of styles. prev is the record loaded
// before it: when key is an edit of prev (a slider step, a color) and prev's line is one this visit added and the file
// does not have yet, that line is renamed to key, so a slider drag keeps one line. Any other edit adds a line: a line
// the file may have is never renamed. A line of another list of styles (side_stale) changes only with a pick.
static void side_put(uint64_t key, unsigned up, unsigned low, uint64_t prev, int pick) {
    int i = side_find(key);
    if (side_state != SIDE_READ || (i >= 0 && !pick && side_stale(i))) return;
    int changed = 0, j;
    if (i < 0 && prev && prev == own_key && (j = side_find(prev)) >= 0 && !side[j].written) {
        i = j;
        side[i].key = key;
        own_key = key;
        changed = 1;
    }
    if (i < 0) {
        if (!up && !low) return;   // nothing to keep
        if (side_n == SIDE_MAX) {
            rt_log("avatar beard: %s has %d lines: the one of record %016llx, used the longest time ago, is dropped", SIDE_NAME, SIDE_MAX, (unsigned long long)side[0].key);
            memmove(side, side + 1, sizeof side[0] * (SIDE_MAX - 1));
            side_n--;
        }
        i = side_n++;
        side[i] = (SideLine){key, styles_hash, {0, 0}, 0};
        own_key = key;
        changed = 1;
    }
    changed |= side[i].st[0] != up || side[i].st[1] != low || side[i].styles != styles_hash;
    side[i].st[0] = (uint8_t)up;
    side[i].st[1] = (uint8_t)low;
    side[i].styles = styles_hash;
    side_touch(i);
    if (!changed) return;
    side_mark();
    if (verbose()) rt_log("avatar beard: %s %016llx -> Mustache %u, Beard %u (%d lines)", SIDE_NAME, (unsigned long long)key, up, low, side_n);
}

// FNV-1a of the record's look without its two on/off bits. The name stays out: it is empty in a new game's creator and
// typed later. So does what follows the look: the level and the EXP change in play.
static uint64_t record_key(uint64_t rec) {
    uint64_t h = 1469598103934665603ull;
    for (int i = 0; i < RECORD_LOOK_BYTES; i++) {
        uint8_t b = (uint8_t)LD8(rec + RECORD_LOOK + i);
        if (i == LOOK_FLAGS) b &= (uint8_t)~0x60;
        h = (h ^ b) * 1099511628211ull;
    }
    return h;
}

// ---- the creator's state (the creator's own thread: its update, its loader and its pick handler)

static uint32_t st[2];                   // the picked items: [0] Mustache, [1] Beard (0 none; item n is style n)
static int hov[2] = {-1, -1};            // the item under a grid's cursor while that grid has the focus, else -1
static uint32_t shown[2] = {~0u, ~0u};   // the items the creator's avatar was last told to draw
static uint8_t last_look[RECORD_LOOK_BYTES];   // the look the picks belong to
static int have_rec;
static int preset_pending = 1;           // the base selection was up and no avatar was loaded since: the next record
                                         // that differs from the base's is the preset the player chose
static uint64_t last_key;                // the key of the record loaded, picked for or edited last
static uint64_t ui_key;                  // the key of the creator's own record at the last update, 0 before any
static uint64_t styled_ctl;              // the model controller of the creator's avatar, noted by the update
static __thread uint64_t cur_ctl;        // the controller whose facial-hair loop runs on this thread: set at each loop's
                                         // entry and never cleared, since the loop's exit has no hook (that needs another
                                         // verified site in recomp/avatar_beard.py). A facial-hair component set outside a
                                         // loop on this thread counts as the last loop's controller's, which is styled as
                                         // the creator's avatar only while the creator is up (creator_ui).

static int was_off;                      // the feature was off at an update or a load, and nothing followed the creator since
static int guessed;                      // the feature came on at a look without a line: st is what the face wears by itself, not
                                         // a pick: nothing is written until the next pick or a look with a line

static uint32_t face_of(uint64_t ui) { return LD32(ui + CREATOR_UI_FACE); }
static uint32_t eff(int i) { return hov[i] >= 0 ? (uint32_t)hov[i] : st[i]; }   // what the avatar draws: the cursor's, else the pick

// The style a face's head draws as its own (the donor lists of tools/beard_mod.py: the mustaches of faces 3 to 6 are
// styles 1 to 4, the beards of faces 1 to 6 are styles 1 to 6). A face with none of its own (face 0) gets style 1.
static uint32_t native_style(uint32_t face, int beard) {
    static const uint8_t mustache[MALE_FACES] = {0, 0, 0, 1, 2, 3, 4}, beards[MALE_FACES] = {0, 1, 2, 3, 4, 5, 6};
    uint32_t n = face < MALE_FACES ? (beard ? beards[face] : mustache[face]) : 0;
    return n ? n : 1;
}

uint32_t avatar_beard_count(uint64_t ui, int kind, uint32_t real) {
    if (real != 2 || !feature_on() || face_of(ui) >= MALE_FACES) return real;
    return 1 + n_style[kind == GRID_BEARD];
}

uint32_t avatar_beard_item(uint64_t ui, int kind, uint32_t index, uint32_t cur, uint64_t vec) {
    if (index < 2 || !feature_on() || face_of(ui) >= MALE_FACES) return cur;
    uint64_t b = LD64(vec), e = LD64(vec + 8);
    if (e < b + 8) return cur;
    // With pictures each item has an id of its own, from the first on (item n: style n), which the cell lookup turns
    // into the style's picture; without, the game's second id: every style item looks like the face's own.
    return pictures(kind == GRID_BEARD) ? LD32(b) + index : LD32(b + 4);
}

// Entry of the cell lookup of an icon id (x0: {u32 id, u16 kind}). Mustache and Beard ids are 1 (none) and 1 + style,
// asked for by the grid's items and by the category row (1 + the picked item). Without pictures the game's table answers,
// and it has ids 1 and 2 only: a style past the first is asked as 2, the sample picture its grid item shows. Every
// caller builds x0's struct for this one call.
int avatar_beard_icon_cell(Cpu *c) {
    uint64_t s = c->x[0];
    if (!s) return 0;
    uint32_t kind = LD16(s + 4);
    if (kind != ICON_MUSTACHE && kind != ICON_BEARD) return 0;
    int beard = kind == ICON_BEARD;
    if (!feature_on()) return 0;
    if (!pictures(beard)) {
        if (LD32(s) > 2) ST32(s, 2);
        return 0;
    }
    uint64_t ui = creator_ui();
    if (!ui) return 0;
    uint32_t face = face_of(ui), id = LD32(s);
    if (face >= MALE_FACES || !id || id > n_style[beard] + 1) return 0;
    uint32_t cell = avatar_beard_icons_cell(beard, face, id - 1);
    if (verbose()) rt_log("avatar beard: picture: face %u %s %u -> cell %u", face, beard ? "Beard" : "Mustache", id - 1, cell);
    c->x[0] = cell;
    return 1;
}

// The avatar the picks belonged to was left: nothing is known of the next one.
static void forget(void) {
    st[0] = st[1] = 0;
    hov[0] = hov[1] = -1;
    have_rec = 0;
    preset_pending = 1;
    last_key = own_key = ui_key = 0;
    guessed = 0;
}

// A Mustache or Beard grid has the focus: the creator's record may hold the preview of the item under the cursor.
static int on_facial_grid(uint64_t ui) {
    if (LD16(ui + UI_TAB) != 5 || LD32(ui + UI_FOCUS) != 1 || !LD64(ui + CREATOR_UI_GRID)) return 0;
    uint32_t kind = creator_ui_kind(ui);
    return kind == KIND_MUSTACHE || kind == KIND_BEARD;
}

// The first call with the feature on after it was off. The picks stay with the look last known; 1 when rec is another
// look, which the caller then loads as a saved avatar: with that look's own picks, and no line written for it.
static int switched_on(uint64_t ui, uint64_t rec) {
    if (!was_off) return 0;
    was_off = 0;
    hov[0] = hov[1] = -1;
    shown[0] = shown[1] = ~0u;   // the game may have set the head's components while the feature was off
    const int same = have_rec && face_of(ui) < MALE_FACES && record_key(rec) == last_key;   // also in a creator opened again
    ui_key = 0;   // the update notes the record's look afresh: no edit is read from before
    if (!same && (LD16(ui + UI_TAB) < 3 || face_of(ui) >= MALE_FACES)) {
        forget();
        return 0;
    }
    return !same;
}

static void apply_record(uint64_t ui, uint64_t rec, int saved);

void avatar_beard_pick(uint64_t ui, int upper, uint32_t index) {
    if (!feature_on() || face_of(ui) >= MALE_FACES) return;
    if (switched_on(ui, ui + UI_RECORD)) apply_record(ui, ui + UI_RECORD, 1);
    int i = upper ? 0 : 1;
    st[i] = index <= n_style[i] ? index : 0;
    guessed = 0;
    rt_log("avatar beard: %s item %u picked", upper ? "Mustache" : "Beard", st[i]);
    uint64_t key = record_key(ui + UI_RECORD);
    plat_mutex_lock(&side_lock);
    side_put(key, st[0], st[1], last_key, 1);
    plat_mutex_unlock(&side_lock);
    last_key = key;
}

void avatar_beard_loaded(uint64_t ui, uint64_t rec) {
    if (!feature_on()) {
        was_off = 1;
        return;
    }
    if (face_of(ui) >= MALE_FACES || (was_off && on_facial_grid(ui))) return;   // see avatar_beard_tick
    apply_record(ui, rec, switched_on(ui, rec));
}

// The picks that go with the record rec, of a male face. saved: it is a saved avatar whatever came before it, for a look
// found when the feature comes on.
static void apply_record(uint64_t ui, uint64_t rec, int saved) {
    uint32_t face = face_of(ui);
    const int found = saved;
    plat_mutex_lock(&side_lock);
    uint8_t cur[RECORD_LOOK_BYTES];
    for (int i = 0; i < RECORD_LOOK_BYTES; i++) cur[i] = (uint8_t)LD8(rec + RECORD_LOOK + i);
    uint8_t flags = cur[LOOK_FLAGS];
    int diff = 0;
    if (have_rec)
        for (int i = 0; i < RECORD_LOOK_BYTES; i++) diff += cur[i] != last_look[i] && i != LOOK_FLAGS;
    uint64_t key = record_key(rec);
    uint32_t tab = LD16(ui + UI_TAB);
    // A record that differs in a few bytes is the player editing. One loaded at the base selection, or the first after
    // it, is the preset the player chose: it starts with what the record says, never with what an earlier visit left in
    // the file. Any other record that differs in more bytes is a saved avatar the file may know, or the same avatar with
    // another hairstyle or hair color, which keeps the picks. While the cursor is on a grid item the game loads preview
    // records of its own; those are never another avatar. What the Save/Load Avatar Data window loads is a saved avatar
    // whatever came before it: the preset before may have been the last record loaded, and a slot with the same face
    // differs from that preset in no more bytes than an edit does.
    saved |= tab == TAB_AVATAR_DATA;
    int preset = !saved && (tab < 3 || !have_rec || preset_pending);
    int hovering = hov[0] >= 0 || hov[1] >= 0;
    int fresh = saved || !have_rec || (diff > EDIT_BYTES && !hovering) || (guessed && !hovering && side_find(key) >= 0);
    int k = fresh && !preset ? side_find(key) : -1;
    uint8_t known[2] = {0, 0};
    int stale = 0;   // the saved avatar's picks are from another list of styles: kept, and nothing is worn
    if (k >= 0) {
        int last = side_touch(k);
        stale = side_stale(last);
        if (stale) {
            rt_log("avatar beard: record %016llx loaded: its picks were made from styles %016llx, the mod has %016llx: they "
                   "stay in %s, and the avatar wears none until a style is picked", (unsigned long long)key,
                   (unsigned long long)side[last].styles, (unsigned long long)styles_hash, SIDE_NAME);
        } else {
            memcpy(known, side[last].st, sizeof known);
            if (!side[last].styles && styles_hash) {   // a line of unknown styles is the installed mod's from now on
                side[last].styles = styles_hash;
                side_mark();
            }
        }
        if (k != last) side_mark();   // the file keeps the order lines are dropped in
        own_key = 0;
    }
    if (saved || (fresh && diff > EDIT_BYTES && tab >= 3)) preset_pending = 0;
    int keep = fresh && !preset && !saved && k < 0 && have_rec;
    uint64_t prev = last_key;
    if (fresh && !keep) guessed = found && k < 0;
    if (fresh) {
        for (int i = 0; i < 2; i++) st[i] = k >= 0 ? known[i] : keep ? st[i] : 0;
        if (keep && !guessed) side_put(key, st[0], st[1], 0, 0);
        if (verbose() || (k >= 0 && !stale))
            rt_log("avatar beard: record %016llx loaded (%d bytes differ): %s, Mustache %u, Beard %u", (unsigned long long)key, diff,
                   k >= 0 ? "its picks were kept" : keep ? "the same avatar" : saved ? "no line" : "a preset", st[0], st[1]);
    }
    memcpy(last_look, cur, sizeof cur);
    have_rec = 1;
    last_key = key;
    for (int i = 0; i < 2; i++) {
        int on = flags >> (5 + i) & 1;
        if (!on && !hovering) st[i] = 0;
        else if (on && !st[i] && !hovering && fresh && !stale) st[i] = known[i] ? known[i] : native_style(face, i);   // "on" with no style yet
        if (st[i] > n_style[i]) st[i] = n_style[i];
        if (!hovering) ST32(ui + (i ? UI_BEARD : UI_MUSTACHE), st[i]);
    }
    if (!hovering && !fresh && !guessed) side_put(key, st[0], st[1], prev, 0);
    if (verbose())
        rt_log("avatar beard: record %016llx flags %#x, fresh %d, hovering %d -> Mustache %u, Beard %u", (unsigned long long)key, flags, fresh, hovering, st[0], st[1]);
    plat_mutex_unlock(&side_lock);
}

// XCX_BEARD_TRACE: what the hooks were asked and what they cost (one thread at a time asks: the counts are a guide)
static struct { unsigned components, creator, field, loops, keys; uint64_t ns; unsigned since; } calls;

// ---- the field: the player's own avatar
//
// The game data object keeps the player's avatar record GD_PLAYER_RECORD bytes in, in the layout the creator edits, so
// its key finds the line the creator wrote for it. While that line has a style, a male avatar's head is styled with it
// when player_model.c says its model is the player's own. Without one no model is asked about and every numbered
// component stays off, as on any other model. A line whose picks were made from another list of styles than the
// installed mod's (side_stale) wears nothing here either, as in the creator.

typedef struct {
    uint64_t at;     // frame_step_ticks() + 1 of the last read, 0 before any
    uint32_t word;   // what it found: Mustache | Beard << 8, 0 when the record has no line or no style
} FieldRead;
static FieldRead field_read;        // the facial-hair loops'
static FieldRead field_told;        // avatar_beard_picked's, which the co-op controller asks at each update: a loop does not get
                                    // its older word. It can wait for the picks file's write, as a loop can (side_lock)

static uint32_t field_picks(FieldRead *r) {
    uint64_t now = frame_step_ticks(), at = __atomic_load_n(&r->at, __ATOMIC_RELAXED);
    if (at && now + 1 - at < FIELD_READ_GAP) return __atomic_load_n(&r->word, __ATOMIC_RELAXED);
    __atomic_store_n(&r->at, now + 1, __ATOMIC_RELAXED);
    uint64_t gd = LD64(MAIN_BASE + GAME_DATA), key = gd ? record_key(gd + GD_PLAYER_RECORD) : 0;
    uint32_t w = 0;
    if (verbose()) calls.keys += gd != 0;
    if (gd) {
        plat_mutex_lock(&side_lock);
        int i = side_find(key);
        if (i >= 0 && !side_stale(i)) w = side[i].st[0] | (uint32_t)side[i].st[1] << 8;
        plat_mutex_unlock(&side_lock);
    }
    static uint64_t logged_key = 1;
    if (verbose() && key != logged_key) {
        logged_key = key;
        rt_log("avatar beard: the player's record is %016llx: Mustache %u, Beard %u", (unsigned long long)key, w & 0xff, w >> 8);
    }
    __atomic_store_n(&r->word, w, __ATOMIC_RELAXED);
    return w;
}

static __thread uint64_t asked_ctl;   // the controller this thread's facial-hair loop asked about, and the answer
static __thread int asked;

// ---- test hooks: the plan line "facialhair" (runtime/test_avatar.c)
#define TEST_STYLES 0x10000u   // test_styles is set: the player wears it instead of the picks file's line, also 0, 0
#define TEST_CTLS 32           // the controllers of the newest facial-hair loops, so the line can have them run again
static uint32_t test_styles;   // atomic: 0, or TEST_STYLES | Mustache | Beard << 8
static uint64_t test_ctls[TEST_CTLS];   // atomic each
static unsigned test_next;

static void test_note_ctl(uint64_t ctl) {   // at each loop entry, on the game's thread
    for (int i = 0; i < TEST_CTLS; i++)
        if (__atomic_load_n(&test_ctls[i], __ATOMIC_RELAXED) == ctl) return;
    unsigned k = __atomic_fetch_add(&test_next, 1, __ATOMIC_RELAXED) % TEST_CTLS;
    __atomic_store_n(&test_ctls[k], ctl, __ATOMIC_RELAXED);
}

// The male base face the player's record names, MALE_FACES when it names none (a female face, or no save loaded).
static uint32_t field_face(void) {
    uint64_t gd = LD64(MAIN_BASE + GAME_DATA);
    uint32_t face = gd ? LD16(gd + GD_PLAYER_RECORD + RECORD_FACE) - MALE_FACE_ROW : MALE_FACES;
    return face < MALE_FACES ? face : MALE_FACES;
}

// Mustache | Beard << 8 of the player's avatar in the field: its line of the picks file, or what a test plan put in place.
static uint32_t field_word_now(FieldRead *r) {
    uint32_t w = field_picks(r);
    if (TEST_HOOKS_ON()) {
        uint32_t t = __atomic_load_n(&test_styles, __ATOMIC_RELAXED);
        if (t) w = t;
    }
    return w;
}

int avatar_beard_worn(uint32_t *face, uint32_t style[2]) {
    if (!feature_on()) return 0;
    uint64_t ui = creator_ui();
    uint32_t w = ui ? 0 : field_word_now(&field_read);
    *face = ui ? face_of(ui) : field_face();
    for (int i = 0; i < 2; i++) style[i] = ui ? eff(i) : w >> 8 * i & 0xff;
    return *face < MALE_FACES;
}

int avatar_beard_picked(uint32_t style[2], uint64_t *styles) {
    uint32_t n[2], w;
    style[0] = style[1] = 0;
    *styles = 0;
    if (!avatar_beard_installed(n, styles) || !*styles) return 0;
    w = field_face() < MALE_FACES ? field_word_now(&field_told) : 0;
    for (int i = 0; i < 2; i++) style[i] = (w >> 8 * i & 0xff) <= n[i] ? w >> 8 * i & 0xff : 0;
    return 1;
}

int avatar_beard_redraw(uint64_t ctl) {
    return ctl && mem_alias_or32_if(ctl + CTL_DIRTY, 4u, ctl + CTL_FLAGS, AVATAR_MASK, AVATAR_MALE);
}

// The styles the model of the running facial-hair loop draws as the player's own: 1 with them in want.
static int field_styled(uint32_t want[2]) {
    uint32_t w = field_word_now(&field_read);
    if (!w || (LD32(cur_ctl + CTL_FLAGS) & AVATAR_MASK) != AVATAR_MALE) return 0;
    if (asked_ctl != cur_ctl) {
        asked_ctl = cur_ctl;
        asked = player_model_is_players(cur_ctl);
        if (verbose()) rt_log("avatar beard: controller %#llx is the player's: %d (tick %llu)", (unsigned long long)cur_ctl, asked, (unsigned long long)frame_step_ticks());
    }
    if (asked != PLAYER_MODEL_YES) return 0;
    want[0] = w & 0xff;
    want[1] = w >> 8 & 0xff;
    return 1;
}

int avatar_beard_test_styles(unsigned mustache, unsigned beard, int *redrawn) {
    *redrawn = 0;
    if (!feature_on() || mustache > n_style[0] || beard > n_style[1]) return 0;
    __atomic_store_n(&test_styles, TEST_STYLES | mustache | beard << 8, __ATOMIC_RELAXED);
    // The player's models run their facial-hair loop again: the dirty bit the creator's update sets for its avatar. A
    // freed model's controller reads as no avatar, or its pages are gone, and one the game built since has its own loop.
    for (int i = 0; i < TEST_CTLS; i++) {
        uint64_t ctl = __atomic_load_n(&test_ctls[i], __ATOMIC_RELAXED);
        uint32_t flags;
        if (!ctl || !mem_alias_read(ctl + CTL_FLAGS, &flags, sizeof flags) || (flags & AVATAR_MASK) != AVATAR_MALE) continue;
        if (player_model_is_players(ctl) != PLAYER_MODEL_YES) continue;
        __atomic_fetch_or((uint32_t *)(uintptr_t)(ctl + CTL_DIRTY), 4u, __ATOMIC_RELAXED);
        ++*redrawn;
    }
    return 1;
}

// ---- the head's components

static int hige_at(uint64_t name) {   // the name starts with "hige"
    return LD8(name) == 'h' && LD8(name + 1) == 'i' && LD8(name + 2) == 'g' && LD8(name + 3) == 'e';
}
static uint32_t style_at(uint64_t name, int *beard) {   // higeU<n> or higeD<n> (one digit, 1 to 9): n, else 0
    uint8_t k = (uint8_t)LD8(name + 4), d = (uint8_t)LD8(name + 5);
    if ((k != 'U' && k != 'D') || d < '1' || d > '9' || LD8(name + 6)) return 0;
    *beard = k == 'D';
    return d - '0';
}

static void trace_calls(void) {
    unsigned now = (unsigned)frame_step_ticks();
    if (now - calls.since < 600) return;
    rt_log("avatar beard: in the last %u ticks: %u facial-hair loops, %u component sets (%u on the creator's avatar, %u on the player's, %llu us), %u record keys",
           now - calls.since, calls.loops, calls.components, calls.creator, calls.field, (unsigned long long)(calls.ns / 1000), calls.keys);
    PlayerModelCounts m = player_model_counts();
    rt_log("avatar beard: player model: %u questions, %u looks, %u not known again without a look (%u us, %u pages, %u request reads, holders up to %u KiB from their controller, %u controllers with two holders that disagree); %u holders kept, %u of them the player's",
           m.questions, m.looks, m.unknowns, m.look_us, m.pages, m.reads, m.far_kib, m.clashes, m.holders, m.players);
    calls.components = calls.creator = calls.field = calls.loops = calls.keys = 0;
    calls.ns = 0;
    calls.since = now;
}

void avatar_beard_ctl(Cpu *c) {
    cur_ctl = c->x[0];
    asked_ctl = 0;
    if (verbose()) calls.loops++;
    if (TEST_HOOKS_ON()) test_note_ctl(cur_ctl);
    if ((LD32(cur_ctl + CTL_FLAGS) & AVATAR_MASK) == AVATAR_MALE) coop_facial_loop(cur_ctl);
    avatar_hair_field_ctl(cur_ctl);   // the hair fit in the field learns the player's models from the same loop
}

// Every time the game sets one of the head's facial-hair components, the head's whole list is set: on the creator's
// avatar each numbered component is 1 only for the item picked or under the cursor, on the player's own avatar in the
// field only for its picks, and the game's own are 0; on any other model the numbered ones are 0 and the game's own are
// left to it.
static void component(Cpu *c);
void avatar_beard_component(Cpu *c) {
    if (!verbose()) {
        component(c);
        return;
    }
    uint64_t t0 = plat_now_ns();
    component(c);
    calls.ns += plat_now_ns() - t0;
}

static void component(Cpu *c) {
    uint64_t finder = c->x[0], def = LD64(finder), arr = LD64(finder + COMP_ARRAY);
    uint32_t index = (uint32_t)c->x[1], count = def ? LD32(def + COMP_COUNT) : 0;
    if (index >= count || index >= COMP_MAX || !arr) return;
    uint64_t name = LD64(arr + (uint64_t)index * COMP_STRIDE);
    if (!name || !hige_at(name)) return;
    uint64_t ui = cur_ctl && cur_ctl == styled_ctl ? creator_ui() : 0;
    const int on = feature_on(), creator = ui && on;
    uint32_t want[2] = {eff(0), eff(1)};
    int field = !creator && cur_ctl && on && field_styled(want);
    // A co-op partner's model draws what the partner's game told, without this player's own values of a style, which a
    // model of the player's at this address may have had. A head that was loaded without the mod keeps the game's own.
    int partner = !creator && !field && cur_ctl && coop_facial_worn(cur_ctl, on, want);
    if (partner) {
        avatar_beard_fit_undressed(cur_ctl);
        int numbered = 0, beard;
        for (uint32_t i = 0; i < count && i < COMP_MAX && !numbered; i++) {
            uint64_t nm = LD64(arr + (uint64_t)i * COMP_STRIDE);
            numbered = nm && hige_at(nm) && style_at(nm, &beard);
        }
        partner = numbered;
    }
    int styled = creator || field || partner;
    if (creator || field) avatar_beard_fit_dressed(cur_ctl, creator ? face_of(ui) : field_face(), want);
    if (verbose()) {
        calls.components++;
        calls.creator += (unsigned)creator;
        calls.field += (unsigned)field;
        trace_calls();
    }
    for (uint32_t i = 0; i < count && i < COMP_MAX; i++) {
        uint64_t e = arr + (uint64_t)i * COMP_STRIDE, nm = LD64(e);
        if (!nm || !hige_at(nm)) continue;
        int beard = 0;
        uint32_t n = style_at(nm, &beard);
        if (!styled && !n) continue;
        float v = styled && n && n == want[beard] ? 1.0f : 0.0f;
        uint32_t bits;
        memcpy(&bits, &v, sizeof bits);
        ST32(e + COMP_VALUE, bits);
        if (i == index) memcpy(&c->v[0], &v, sizeof v);   // the value the setter is about to store
    }
}

int avatar_beard_hige(Cpu *c) {
    if (c->x[30] != HIGE_CALLER || !feature_on()) return 0;
    uint32_t face = LD32(c->x[0]);
    if (face >= MALE_FACES) return 0;
    if (verbose()) rt_log("avatar beard: face %u has both facial hair rows", face);
    c->x[0] = 2;
    return 1;
}

// ---- the creator UI's update

// Most rows of the Eyes, Makeup and body tabs (the pupils, a color) write the creator's record without its record
// loader, so avatar_beard_loaded never sees that look. The update compares the record itself: a look that changed since
// the last update and that the loader did not bring is the player's edit, and the picks go with it. What the Avatar Data
// window copies into the record is the loader's to judge.
static void edited(uint64_t ui, uint32_t tab) {
    uint64_t key = record_key(ui + UI_RECORD), prev = ui_key;
    ui_key = key;
    if (!prev || key == prev || key == last_key || !have_rec || tab == TAB_AVATAR_DATA) return;
    plat_mutex_lock(&side_lock);
    const int known = guessed && side_find(key) >= 0;
    if (!guessed) side_put(key, st[0], st[1], prev, 0);
    plat_mutex_unlock(&side_lock);
    if (known) {   // the edit led back to a look with picks of its own
        apply_record(ui, ui + UI_RECORD, 1);
        return;
    }
    for (int i = 0; i < RECORD_LOOK_BYTES; i++) last_look[i] = (uint8_t)LD8(ui + UI_RECORD + RECORD_LOOK + i);
    last_key = key;
    if (verbose()) rt_log("avatar beard: record %016llx edited -> Mustache %u, Beard %u", (unsigned long long)key, st[0], st[1]);
}

static int grid_items(uint64_t g) {
    uint64_t b = LD64(g + GRID_ITEMS), e = LD64(g + GRID_ITEMS + 8);
    return e > b && (e - b) % 12 == 0 ? (int)((e - b) / 12) : 0;
}

void avatar_beard_tick(uint64_t ui) {
    if (!ui) return;
    if (__atomic_load_n(&side_dirty, __ATOMIC_ACQUIRE) && frame_step_ticks() - side_changed >= SIDE_IDLE) side_flush();
    if (!feature_on()) {
        was_off = 1;
        // an avatar left while the feature is off takes its picks with it
        if (have_rec && (LD16(ui + UI_TAB) < 3 || face_of(ui) >= MALE_FACES)) forget();
        return;
    }
    // Switched on with the cursor on a facial hair item, the look can't be told from a preview: nothing is done until the
    // cursor leaves the grid (a pick settles it too).
    if (was_off && on_facial_grid(ui)) return;
    if (switched_on(ui, ui + UI_RECORD)) apply_record(ui, ui + UI_RECORD, 1);
    uint32_t tab = LD16(ui + UI_TAB);
    if (tab < 3) {   // back at the gender or base selection: the picks belonged to the avatar that was left
        if (st[0] || st[1] || have_rec) rt_log("avatar beard: back at the base selection: the picks are cleared");
        forget();
        return;
    }
    if (face_of(ui) >= MALE_FACES) {
        hov[0] = hov[1] = -1;
        ui_key = 0;
        return;
    }
    styled_ctl = creator_ui_ctl(ui);
    // The game builds the grids' check mark and cursor from these words, and its record loader sets them to 0 or 1 on
    // every apply (and a preview leaves them so): they always carry the picked item.
    if (LD32(ui + UI_MUSTACHE) != st[0]) ST32(ui + UI_MUSTACHE, st[0]);
    if (LD32(ui + UI_BEARD) != st[1]) ST32(ui + UI_BEARD, st[1]);
    int h[2] = {-1, -1};
    static int grid_focused, cursor_fixes;   // a facial-hair grid had the focus on the last update; updates left to move its cursor
    int on_grid = 0;
    uint64_t g = LD64(ui + CREATOR_UI_GRID);
    uint32_t kind = tab == 5 && LD32(ui + UI_FOCUS) == 1 && g ? creator_ui_kind(ui) : 0;
    if (kind == KIND_MUSTACHE || kind == KIND_BEARD) {
        int beard = kind == KIND_BEARD, cur = (int)LD32(g + GRID_CURSOR), n = grid_items(g);
        on_grid = 1;
        if (!grid_focused) cursor_fixes = 4;
        if (cursor_fixes > 0) {   // the game opens the grid on item 1 when anything is worn: the cursor goes to the worn item
            cursor_fixes--;
            if (st[beard] > 0 && (int)st[beard] < n && cur != (int)st[beard]) {
                ST32(g + GRID_CURSOR, st[beard]);
                cur = (int)st[beard];
            }
        }
        if (cur >= 0 && cur < n) h[beard] = cur;
    }
    grid_focused = on_grid;
    hov[0] = h[0];
    hov[1] = h[1];
    if (h[0] < 0 && h[1] < 0) edited(ui, tab);
    // A hairstyle or hair color change builds the avatar again with a new controller, whose first facial-hair loop ran
    // before this update knew it: the new controller counts as a change, so the loop runs again.
    static uint64_t last_ctl;
    if (styled_ctl != last_ctl) {
        last_ctl = styled_ctl;
        shown[0] = shown[1] = ~0u;
    }
    if (eff(0) != shown[0] || eff(1) != shown[1]) {
        shown[0] = eff(0);
        shown[1] = eff(1);
        // one atomic or: the game's own threads set and clear the controller's other dirty bits
        if (styled_ctl) __atomic_fetch_or((uint32_t *)(uintptr_t)(styled_ctl + CTL_DIRTY), 4u, __ATOMIC_RELAXED);
        if (verbose()) rt_log("avatar beard: the avatar draws Mustache %u, Beard %u (picked %u, %u; cursor %d, %d)", shown[0], shown[1], st[0], st[1], hov[0], hov[1]);
    }
}
