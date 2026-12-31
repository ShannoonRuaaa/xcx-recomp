// The mod library in game: the same index, folder layout and checks as XCX Setup's Mods window (installer/mods.py),
// so a mod installed in either one shows in the other.
//
//   mods/<id>/romfs/...      a game-file mod (runtime/romfs_mods.c), on when listed in romfs-enabled.txt
//   mods/<id>/mod.ini ...    a Lua mod (runtime/mod_package.c), listed in catalog.txt, on when in enabled.txt
//   mods/<id>/mod.json       ... naming a "script" (and no mod.ini): a Lua mod too, whose data and rules are a game-file
//                            mod's, so turning it on or off writes enabled.txt and romfs-enabled.txt (script_mod)
//   mods/<id>/mod.json       ... naming no script, without mod.ini and romfs/: a mod of data or rules alone, on when
//                            listed in romfs-enabled.txt as a game-file mod is (data_only)
//   mods/<id>/library.ini    name, author, version and kind of a mod either manager installed
//   mods/<id>/mod.json       ... alone, naming no script: a mod of settings, rules or collections, on when listed in
//                            romfs-enabled.txt (data_only)
//   mods/<id>/mod.json       cheats/, card/ and the rest of MOD_ROOT: what the game reads from a mod's own folder
//                            (MOD_ROOT, mod_zip.h), from beside the romfs folder of a zip, or of a mod unpacked by hand
//   mods/<anything else>     a mod unpacked there by hand, moved to mods/<id>/romfs when the library is read (normalise)
//
//   mods/.previous/<id>/     a folder an install replaced that nobody else has: put there by hand, changed after its
//                            install, or another mod's (the player said yes to that); <id>~<time> when there is one. Never read, never deleted.
//
// Jobs run one at a time on a thread of their own: the index download, an install (download, size and SHA-256
// check, unpack into mods/.install-<id>, then a rename to mods/<id>) or a removal. The menu reads a copy of the
// state under the lock and never waits on the network.
//
// XCX_MOD_INDEX: the index to read instead of the library's (format 2 or 4), an https URL or a local file.
// XCX_MOD_TEST_FILES=1 also lets the index give file: URLs, and takes the files of a local index's hosted mods from the
// folder it is in, so tests install from disk; XCX_MOD_TEST_PACE=<ms>: each of those takes that long, like a download.
// XCX_MODLIB_SCRIPT="install <id>; on <id>; off <id>; remove <id>; back <id>; unwait <id>; ...": steps the library thread runs, in order,
// once the index was first read (the Mods tab starts that), each logged with its outcome; for tests that cannot
// click. "replace <id>" and "cancel <id>" answer the question an install left (modlib_ask).
#include "mod_library.h"
#include "mod_id_rule.h"
#include "mod_internal.h"
#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "host.h"
#include "mod_fetch.h"
#include "mod_zip.h"
#include "builtin_mods.h"
#include "coop_couch.h"
#include "mod_boot.h"
#include "mod_journal.h"
#include "mod_safestart.h"
#include "mod_json.h"
#include "mod_room.h"
#include "mod_state.h"
#include "mod_version.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "sha256.h"
#include "text_clean.h"

#define LIBRARY "https://raw.githubusercontent.com/jmars125/xcx-recomp-mods/main/"
#define INDEX_FORMAT 2
#define INDEX_PAGES 4                  // index-4.json: every entry, with its page and what it needs from the game
#define INSTALL_WAYS 3                 // the entries of index-4.json this build can install: "install" up to this. 2: a hosted mod
                                       // may also bring .wasm files, texts and a tutorial's pictures (package_name). 3: and has its
                                       // game files in a zip on its own page ("zip"; mod_zip_unpack_game_files)
#define INDEX_MAX (64u << 20)          // bytes of a list: MODLIB_ROWS entries with the largest page and files fit.
#define ZIP_MAX ((uint64_t)1 << 30)   // a download the game unpacks in memory
#define PACKAGE_FILES 64               // files of a mod hosted in the library
#define PACKAGE_MAX ((uint64_t)16 << 20)   // their bytes together
#define WASM_MAX ((uint64_t)1 << 20)   // bytes of a .wasm (wasm_check.c, FILE_MAX)
#define PAGE_MAX 65536                 // bytes of an entry's "about"
#define PART_NAMES 16

typedef struct { char name[97]; char sha256[65]; uint64_t size; } PackageFile;
typedef struct { char id[33], name[96], description[400], file[160], page[400], sha256[65], includes[400]; uint64_t size; } OwnPageFile;   // description: a part's
typedef struct {
    ModLibRow row;
    char url[400], sha256[65], path[128];
    int has_zip;                           // "zip" is there, the game files of a hosted mod (way 3): 1, or -1 when it says no file the game can fetch
    char zip_url[400], zip_sha256[65];
    uint64_t zip_size;
    char download[16], archive[16];   // "manual" / "zip", "rar": entries of index format 3 this list can't install
    int has_parts;
    int way;                               // "install"; 1 for an entry without one
    int later;                             // "install" is a way this build doesn't know: nothing else of it is judged
    int nparts;
    char pnames[PART_NAMES][64];   // the names of an entry's parts (those that don't hold the others), as the index spells them
    int nfiles;
    PackageFile *files;   // a hosted mod's (heap)
    int nown;
    OwnPageFile *own;     // modlib_listed (heap)
    char *requires;       // modlib_requires (heap); NULL for none
    char *page;           // its page, a mod.json-shaped object as the index spells it (heap)
} Entry;

static PlatMutex lock = PLAT_MUTEX_INIT;
static Entry index_entries[MODLIB_ROWS];
static int index_count, index_over;   // over: entries of the list past MODLIB_ROWS
static ModLibView view;          // the published view (rows rebuilt by rescan)
static int started, busy;
static char last_id[65];         // the last install, update or removal (modlib_status), under lock
static int last_outcome, last_reason, index_reason;   // MODLIB_DONE_*, MODLIB_WHY_* (ModLibStatus)
static int job_kind, last_kind;  // MODLIB_JOB_*, under lock
static ModLibAsk ask;            // the question the last install left, under lock; ask.why is also read without it
typedef struct { ModLibFill fill; void *ctx; ModLibRow rows[]; } Given;   // modlib_install_files
// The install under way, or the last one: a mod and what it needs, what is needed first; under lock. Only the library's thread
// changes it while busy.
typedef struct {
    Given *given;                     // its mods come from the caller; NULL: from the library
    int serial, stays;                // ModLibSetStatus
    int n, keep, state, at, why;      // keep: what was downloaded stays after a failure, for another try. state: MODLIB_SET_*
    char id[MODLIB_SET_MAX][65];
    char files[MODLIB_SET_MAX][65];   // downloaded, checked and in mods/.install-<id>: entry_files of what it is; else ""
    unsigned char yes[MODLIB_SET_MAX];   // the player said Replace to what must_ask found
    char message[400];
} InstallSet;
static InstallSet set, set_before;   // set_before: the one it took the place of, whose downloads go
static volatile int stop_asked;      // modlib_stop
// Updates by themselves (mod_auto_update.c, "quiet" below) are no job: nothing shows them. A job that starts asks them to stop and
// waits until they have let go.
static int quiet_on;                 // under lock
static volatile int quiet_stop;
static _Thread_local int on_quiet;   // this thread is theirs
static int (*quiet_may)(void);       // 0: they are not wanted any more; asked before each request, at each block of one and between the steps
static volatile int *stop_sign(void) { return on_quiet ? &quiet_stop : &stop_asked; }
// Cancel ends the hashing and unpacking of a download too, not only its transfer (mod_zip_stop). Set from an install's start until its
// mods go to their places: from there on nothing is cut short. An update by itself has it from modlib_quiet_begin to _end.
static int canceled(void) { return mod_zip_stop && *mod_zip_stop; }
// reason: MODLIB_WHY_NONE unless outcome is MODLIB_DONE_FAILED
static void set_last(const char *id, int outcome, int reason) {
    plat_mutex_lock(&lock);
    snprintf(last_id, sizeof last_id, "%s", id);
    last_outcome = outcome;
    last_reason = reason;
    if (job_kind) last_kind = job_kind;   // a Cancel comes after its job, which keeps its kind
    plat_mutex_unlock(&lock);
}

static void publish_locked(void) { view.generation++; }

static int message_of_index;         // under lock: it is about reading the list
static void set_message(int error, const char *fmt, const char *a, const char *b) {
    if (on_quiet) return;
    plat_mutex_lock(&lock);
    message_of_index = 0;
    snprintf(view.message, sizeof view.message, fmt, a ? a : "", b ? b : "");
    view.message_error = error;
    publish_locked();
    plat_mutex_unlock(&lock);
}

static int valid_id(const char *id) { return mod_id_valid(id, strlen(id)); }

static int valid_sha(const char *s) {
    if (strlen(s) != 64) return 0;
    for (int i = 0; i < 64; i++)
        if (!isdigit((unsigned char)s[i]) && !(s[i] >= 'a' && s[i] <= 'f')) return 0;
    return 1;
}

// ---- JSON: just enough to read the index (objects, arrays, strings, numbers, true/false/null)

typedef struct { const char *p, *end; int bad; } Json;

static void ws(Json *j) {
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\n' || *j->p == '\r' || *j->p == '\t')) j->p++;
}

static int eat(Json *j, char c) {
    ws(j);
    if (j->p < j->end && *j->p == c) {
        j->p++;
        return 1;
    }
    return 0;
}

static int hex4(const char *p, unsigned *v) {
    *v = 0;
    for (int i = 0; i < 4; i++) {
        int c = p[i], d = isdigit(c) ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
        if (d < 0) return 0;
        *v = *v << 4 | (unsigned)d;
    }
    return 1;
}

static void one_line(char *s) { text_clean(s, 0); }

// A string into out (UTF-8, cut at cap - 1 bytes on a character boundary); out may be NULL to skip it.
static int string(Json *j, char *out, size_t cap) {
    if (!eat(j, '"')) return j->bad = 1, 0;
    size_t n = 0;
    while (j->p < j->end && *j->p != '"') {
        unsigned c = (unsigned char)*j->p++;
        char enc[4];
        int len = 1;
        enc[0] = (char)c;
        if (c == '\\') {
            if (j->p >= j->end) break;
            char e = *j->p++;
            if (e == 'u') {
                unsigned u;
                if (j->end - j->p < 4 || !hex4(j->p, &u)) return j->bad = 1, 0;
                j->p += 4;
                if (u >= 0xd800 && u < 0xdc00 && j->end - j->p >= 6 && j->p[0] == '\\' && j->p[1] == 'u') {
                    unsigned lo;
                    if (hex4(j->p + 2, &lo) && lo >= 0xdc00 && lo < 0xe000) {
                        u = 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00);
                        j->p += 6;
                    }
                }
                if (u < 0x80) enc[0] = (char)u;
                else if (u < 0x800) { enc[0] = (char)(0xc0 | u >> 6); enc[1] = (char)(0x80 | (u & 63)); len = 2; }
                else if (u < 0x10000) {
                    enc[0] = (char)(0xe0 | u >> 12); enc[1] = (char)(0x80 | (u >> 6 & 63));
                    enc[2] = (char)(0x80 | (u & 63)); len = 3;
                } else {
                    enc[0] = (char)(0xf0 | u >> 18); enc[1] = (char)(0x80 | (u >> 12 & 63));
                    enc[2] = (char)(0x80 | (u >> 6 & 63)); enc[3] = (char)(0x80 | (u & 63)); len = 4;
                }
            } else {
                enc[0] = e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e == 'b' ? '\b' : e == 'f' ? '\f' : e;
            }
        } else if (c < 0x20) {
            return j->bad = 1, 0;
        }
        if (out && n + (size_t)len < cap) {
            memcpy(out + n, enc, (size_t)len);
            n += (size_t)len;
        }
    }
    if (out) {
        while (n && ((unsigned char)out[n - 1] & 0xc0) == 0x80 && n + 4 > cap) n--;   // a cut character
        if (n && (unsigned char)out[n - 1] >= 0xc0) n--;
        out[n] = 0;
    }
    if (j->p >= j->end) return j->bad = 1, 0;
    j->p++;
    return 1;
}

// A number without its fraction; one past 64 bits is the largest there is.
static int number(Json *j, uint64_t *v) {
    ws(j);
    if (j->p >= j->end || !isdigit((unsigned char)*j->p)) return 0;
    uint64_t x = 0;
    while (j->p < j->end && isdigit((unsigned char)*j->p)) {
        const uint64_t d = (uint64_t)(*j->p++ - '0');
        x = x > (UINT64_MAX - d) / 10 ? UINT64_MAX : x * 10 + d;
    }
    while (j->p < j->end && strchr(".eE+-0123456789", *j->p)) j->p++;
    *v = x;
    return 1;
}

static void skip(Json *j, int depth) {
    ws(j);
    if (j->p >= j->end || depth > 32) { j->bad = 1; return; }
    char c = *j->p;
    if (c == '"') { string(j, NULL, 0); return; }
    if (c == '{' || c == '[') {
        char close = c == '{' ? '}' : ']';
        j->p++;
        if (eat(j, close)) return;
        do {
            if (c == '{') {
                if (!string(j, NULL, 0) || !eat(j, ':')) { j->bad = 1; return; }
            }
            skip(j, depth + 1);
        } while (!j->bad && eat(j, ','));
        if (!eat(j, close)) j->bad = 1;
        return;
    }
    while (j->p < j->end && !strchr(",}] \n\r\t", *j->p)) j->p++;   // a number, true, false or null
}

static void entry_free(Entry *e) {
    free(e->files);
    free(e->own);
    free(e->page);
    free(e->requires);
    e->files = NULL, e->own = NULL, e->page = e->requires = NULL, e->nfiles = e->nown = 0;
}

static int at_string(Json *j) {
    ws(j);
    return j->p < j->end && *j->p == '"';
}

// {"name", "size", "sha256"}. Anything else is a file without a name, which no entry installs: a later way to install may
// spell its files differently, and the rest of the list is still read.
static void package_file(Json *j, PackageFile *f) {
    memset(f, 0, sizeof *f);
    if (!eat(j, '{')) { skip(j, 2); return; }
    if (eat(j, '}')) return;
    do {
        char key[32];
        if (!string(j, key, sizeof key) || !eat(j, ':')) { j->bad = 1; return; }
        if (!strcmp(key, "name") && at_string(j)) {
            char name[sizeof f->name + 1];   // one longer: a name that would be cut is no name
            if (string(j, name, sizeof name) && strlen(name) < sizeof f->name) strcpy(f->name, name);
        } else if (!strcmp(key, "sha256") && at_string(j)) string(j, f->sha256, sizeof f->sha256);
        else if (!strcmp(key, "size")) { if (!number(j, &f->size)) skip(j, 2); }
        else skip(j, 2);
    } while (!j->bad && eat(j, ','));
    if (!eat(j, '}')) j->bad = 1;
}

static void package_files(Json *j, Entry *e) {
    if (!eat(j, '[')) { skip(j, 1); return; }
    if (eat(j, ']')) return;
    if (!e->files && !(e->files = calloc(PACKAGE_FILES, sizeof *e->files))) { j->bad = 1; return; }
    do {
        PackageFile f;
        package_file(j, &f);
        if (e->nfiles < PACKAGE_FILES) e->files[e->nfiles++] = f;
        else e->nfiles = PACKAGE_FILES + 1;   // too many: the entry is refused
    } while (!j->bad && eat(j, ','));
    if (!eat(j, ']')) j->bad = 1;
}

// A path of the library's own below a mod's folder: lower case a-z 0-9 _ . - and /, no part starting with a dot.
static int plain_path(const char *s) {
    if (!*s || *s == '/' || s[strlen(s) - 1] == '/') return 0;
    for (size_t i = 0; s[i]; i++) {
        if (!islower((unsigned char)s[i]) && !isdigit((unsigned char)s[i]) && !strchr("_./-", s[i])) return 0;
        if ((!i || s[i - 1] == '/') && (s[i] == '.' || s[i] == '/')) return 0;
    }
    return 1;
}

static int ends_with(const char *s, const char *tail) {
    size_t n = strlen(s), k = strlen(tail);
    return n > k && !strcmp(s + n - k, tail);
}

static int is_picture(const char *name) {
    return plain_path(name) && (ends_with(name, ".png") || ends_with(name, ".jpg"));
}

// A WebAssembly module in the package's root, with a name the game takes (mod_package.c, mod_draw.c, mod_screen_row.h).
static int is_wasm(const char *name) {
    const size_t n = strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789_-");
    return n >= 1 && n <= 58 && !strcmp(name + n, ".wasm");
}

// text/<language>.json and text/words.json (folder_text.c), and tutorial/<name>.jpg (tutorials_mod.c)
static int is_text_or_tutorial(const char *name) {
    if (!strncmp(name, "tutorial/", 9)) {
        const size_t n = strspn(name + 9, "abcdefghijklmnopqrstuvwxyz0123456789_-");
        return n >= 1 && !strcmp(name + 9 + n, ".jpg");
    }
    if (strncmp(name, "text/", 5) || !ends_with(name, ".json")) return 0;
    const char *lang = name + 5;
    const size_t n = strlen(lang) - 5;
    char spelled[9];
    if (!strcmp(lang, "words.json")) return 1;
    return n <= 8 && mod_root_lang(lang, n, spelled) && !strncmp(lang, spelled, n);
}

// Whether a mod hosted in the library may bring a file of this name: its manifest, its script and what its page uses, in
// the one spelling the game opens. way: its entry's "install".
static int package_name(const char *name, int way) {
    if (way >= 2 && (is_wasm(name) || is_text_or_tutorial(name))) return 1;
    static const char *const whole[] = {"mod.ini", "mod.json", "main.lua", "info.ini", "LICENSE", "LICENSE.txt"};
    static const char *const docs[] = {"README.md", "README.*.md", "CHANGELOG.md", "CHANGELOG.*.md"};
    for (size_t i = 0; i < sizeof whole / sizeof *whole; i++)
        if (!strcmp(name, whole[i])) return 1;
    char spelled[MOD_ROOT_NAME];
    for (size_t i = 0; i < sizeof docs / sizeof *docs; i++)
        if (mod_root_name(docs[i], name, spelled)) return !strcmp(name, spelled);
    if (!strncmp(name, "pictures/", 9) || !strncmp(name, "card/", 5)) return is_picture(name);
    return !strncmp(name, "collections/", 12) && plain_path(name) && !strchr(name + 12, '/') && ends_with(name, ".json");
}

// An entry's "parts": an array of objects; each part's name (else its id) is kept, the other keys skipped. A part that
// lists others ("includes": the "All" part) is not named: it only repeats them.
static void parts(Json *j, Entry *e) {
    e->has_parts = 1;
    if (!eat(j, '[')) { skip(j, 1); return; }
    if (eat(j, ']')) return;
    do {
        char name[64] = "", id[64] = "";
        int holds = 0;
        if (!eat(j, '{')) { skip(j, 2); continue; }
        if (!eat(j, '}')) {
            do {
                char key[32];
                if (!string(j, key, sizeof key) || !eat(j, ':')) { j->bad = 1; return; }
                if (!strcmp(key, "name")) { ws(j); if (j->p < j->end && *j->p == '"') string(j, name, sizeof name); else skip(j, 2); }
                else if (!strcmp(key, "id")) { ws(j); if (j->p < j->end && *j->p == '"') string(j, id, sizeof id); else skip(j, 2); }
                else if (!strcmp(key, "includes")) {
                    ws(j);
                    if (j->p < j->end && *j->p == '[') {   // the index's list of part ids: an empty one holds none
                        const char *q = j->p + 1;
                        while (q < j->end && strchr(" \n\r\t", *q)) q++;
                        holds = q < j->end && *q != ']';
                    } else if (j->p < j->end && *j->p == '"') {
                        holds = j->p + 1 < j->end && j->p[1] != '"';
                    } else holds = 1;
                    skip(j, 2);
                }
                else skip(j, 2);
            } while (!j->bad && eat(j, ','));
            if (!eat(j, '}')) { j->bad = 1; return; }
        }
        const char *n = name[0] ? name : id;
        if (n[0] && !holds && e->nparts < PART_NAMES) snprintf(e->pnames[e->nparts++], sizeof e->pnames[0], "%s", n);
    } while (!j->bad && eat(j, ','));
    if (!eat(j, ']')) j->bad = 1;
}

// The part names joined with ", " into the row, each without the entry's own name in front ("Tweaks mod: Earlier
// missions" -> "Earlier missions"); cut at a whole name, with "..." when they don't all fit.
static void join_parts(Entry *e) {
    ModLibRow *r = &e->row;
    size_t k = strlen(r->name), used = 0, cap = sizeof r->part_names;
    r->part_names[0] = 0;
    for (int i = 0; i < e->nparts; i++) {
        const char *n = e->pnames[i];
        if (k && !strncmp(n, r->name, k) && (n[k] == ':' || n[k] == ' ')) {
            n += k;
            while (*n == ':' || *n == ' ' || *n == '-') n++;
        }
        if (!*n) n = e->pnames[i];
        size_t m = strlen(n), sep = i ? 2 : 0;
        if (used + sep + m + 4 > cap) { if (used) strcpy(r->part_names + used, "..."); return; }
        snprintf(r->part_names + used, cap - used, "%s%s", i ? ", " : "", n);
        used += sep + m;
    }
}

// A picture of the library's, with what its file must be. Its hash is in the address, so a new picture under the same name
// has another address. 0 when it isn't one.
static int picture_of(const char *path, const PackageFile *f, ModLibPicture *out) {
    memset(out, 0, sizeof *out);
    if (!plain_path(path) || !is_picture(f->name) || !valid_sha(f->sha256) || !f->size) return 0;
    if (snprintf(out->url, sizeof out->url, "%s%s/%s?v=%.12s", LIBRARY, path, f->name, f->sha256) >= (int)sizeof out->url) {
        out->url[0] = 0;
        return 0;
    }
    memcpy(out->sha256, f->sha256, sizeof out->sha256);
    out->size = f->size;
    return 1;
}

// "pictures": the pictures of a mod that is not installed, {"path": "mods/<id>", "cover": file, "gallery":
// [file, ...]}. Only pictures the library holds: nothing here can name another server.
static void pictures(Json *j, ModLibRow *r) {
    char path[128] = "";
    PackageFile cover = {0}, shots[8];
    int n = 0;
    if (!eat(j, '{')) { skip(j, 2); return; }
    if (eat(j, '}')) return;
    do {
        char key[32];
        if (!string(j, key, sizeof key) || !eat(j, ':')) { j->bad = 1; return; }
        ws(j);
        if (!strcmp(key, "path") && j->p < j->end && *j->p == '"') string(j, path, sizeof path);
        else if (!strcmp(key, "cover") && j->p < j->end && *j->p == '{') package_file(j, &cover);
        else if (!strcmp(key, "gallery") && eat(j, '[')) {
            if (eat(j, ']')) continue;
            do {
                PackageFile f;
                package_file(j, &f);
                if (n < 8) shots[n++] = f;
            } while (!j->bad && eat(j, ','));
            if (!eat(j, ']')) j->bad = 1;
        } else skip(j, 2);
    } while (!j->bad && eat(j, ','));
    if (!eat(j, '}')) j->bad = 1;
    if (j->bad) return;
    picture_of(path, &cover, &r->cover);
    // the captions on the page go by place, so one that can't be used ends the gallery rather than moving the others
    for (r->gallery_count = 0; r->gallery_count < n; r->gallery_count++)
        if (!picture_of(path, &shots[r->gallery_count], &r->gallery[r->gallery_count])) break;
}

// "needs": capabilities of the game (mod_state.h); the first one this game doesn't have is kept.
static void needs(Json *j, ModLibRow *r) {
    if (!eat(j, '[')) { skip(j, 2); snprintf(r->unmet, sizeof r->unmet, "needs"); return; }
    if (eat(j, ']')) return;
    do {
        char name[64];
        ws(j);
        if (j->p >= j->end || *j->p != '"') { skip(j, 2); snprintf(r->unmet, sizeof r->unmet, "needs"); continue; }
        if (string(j, name, sizeof name) && !r->unmet[0] && !mod_capability_on(name))
            snprintf(r->unmet, sizeof r->unmet, "%s", *name ? name : "needs");
    } while (!j->bad && eat(j, ','));
    if (!eat(j, ']')) j->bad = 1;
}

static void entry_requires(Json *j, Entry *e) {
    char lines[MODLIB_REQUIRES_CAP] = "";
    size_t n = 0;
    if (!eat(j, '[')) { skip(j, 2); return; }
    if (eat(j, ']')) return;
    do {
        char id[65];
        if (!at_string(j)) { skip(j, 2); continue; }
        if (string(j, id, sizeof id) && valid_id(id) && n + sizeof id + 11 < sizeof lines)
            n += (size_t)snprintf(lines + n, sizeof lines - n, "requires=%s\n", id);
    } while (!j->bad && eat(j, ','));
    if (!eat(j, ']')) j->bad = 1;
    if (n && !e->requires && (e->requires = malloc(n + 1))) memcpy(e->requires, lines, n + 1);
}

// ---- the files of an entry the player downloads from its own page, by the rules of installer/mods.py, usable_parts

static int part_id_ok(const char *id) {
    size_t n = strlen(id);
    if (!n || n > 32 || !islower((unsigned char)id[0])) return 0;
    for (size_t i = 0; i < n; i++)
        if (!islower((unsigned char)id[i]) && !isdigit((unsigned char)id[i]) && id[i] != '-') return 0;
    return 1;
}

static int own_text(Json *j, char *out, size_t cap) {
    if (at_string(j)) return string(j, out, cap);
    skip(j, 2);
    return 0;
}

static int own_size(Json *j, uint64_t *v) {   // a whole number above 0
    ws(j);
    const char *from = j->p;
    if (!number(j, v)) { skip(j, 2); return 0; }
    int ok = *v > 0 && j->p - from < 19;
    while (from < j->p) ok &= isdigit((unsigned char)*from++) != 0;
    return ok;
}

// The address must be complete to be of use: one cut to the field is emptied, and the player gets the entry's homepage.
static int own_address(Json *j, char *out, size_t cap) {
    const int ok = own_text(j, out, cap) && !strncmp(out, "https://", 8);
    if (strlen(out) + 1 >= cap) out[0] = 0;
    return ok;
}

// One part, an object; whether nothing it needs is missing or wrong.
static int own_part(Json *j, OwnPageFile *f) {
    int id = 0, name = 0, page = 0, size = 0, includes = 1;
    memset(f, 0, sizeof *f);
    if (!eat(j, '{')) { skip(j, 2); return 0; }
    if (eat(j, '}')) return 0;
    do {
        char key[32], text[65];
        if (!string(j, key, sizeof key) || !eat(j, ':')) { j->bad = 1; return 0; }
        if (!strcmp(key, "id")) {
            id = own_text(j, text, sizeof text) && part_id_ok(text);
            if (id) strcpy(f->id, text);
        } else if (!strcmp(key, "name")) name = own_text(j, f->name, sizeof f->name) && f->name[strspn(f->name, " \n\r\t")];
        else if (!strcmp(key, "description")) own_text(j, f->description, sizeof f->description);
        else if (!strcmp(key, "file")) own_text(j, f->file, sizeof f->file);
        else if (!strcmp(key, "page")) page = own_address(j, f->page, sizeof f->page);
        else if (!strcmp(key, "sha256")) own_text(j, f->sha256, sizeof f->sha256);
        else if (!strcmp(key, "size")) size = own_size(j, &f->size);
        else if (!strcmp(key, "includes")) {
            f->includes[0] = 0;
            if (!(includes = eat(j, '['))) { skip(j, 2); continue; }
            if (eat(j, ']')) continue;
            do {
                const size_t n = strlen(f->includes);
                if (!own_text(j, text, sizeof text)) includes = 0;
                else if (n + strlen(text) + 2 <= sizeof f->includes) snprintf(f->includes + n, sizeof f->includes - n, "%s%s", n ? "," : "", text);
            } while (!j->bad && eat(j, ','));
            if (!eat(j, ']')) j->bad = 1;
        } else skip(j, 2);
    } while (!j->bad && eat(j, ','));
    if (!eat(j, '}')) j->bad = 1;
    one_line(f->name), one_line(f->file), text_clean(f->description, 1);
    name = name && f->name[strspn(f->name, " ")];
    for (char *c = f->sha256; *c; c++) *c = (char)tolower((unsigned char)*c);
    return !j->bad && id && name && page && size && includes && valid_sha(f->sha256);
}

// Reads the entry's files: its parts (the text of "parts"), else the one file the entry itself describes. All or none.
static void own_files(Entry *e, Json parts_text, OwnPageFile *whole, int whole_ok) {
    int n = 0, ok = !strcmp(e->download, "manual") && !strcmp(e->row.kind, "romfs") && valid_id(e->row.id) && !e->nfiles;
    if (!ok) return;
    if (!parts_text.p) {
        for (int i = 0; i < 65; i++) whole->sha256[i] = (char)tolower((unsigned char)e->sha256[i]);
        ok = whole_ok && valid_sha(whole->sha256) && (e->own = malloc(sizeof *e->own));
        if (ok) e->own[n++] = *whole;
    } else {
        Json *j = &parts_text;
        ok = eat(j, '[') && !eat(j, ']');
        if (ok) do {
            OwnPageFile *more = n < MODLIB_LISTED ? realloc(e->own, (size_t)(n + 1) * sizeof *more) : NULL;
            if (more) e->own = more;
            ok = more && own_part(j, &more[n]) && strlen(e->row.id) + 1 + strlen(more[n].id) <= 64;
            for (int i = 0; ok && i < n; i++) ok = strcmp(more[i].id, more[n].id) != 0;
            n++;
        } while (ok && eat(j, ','));
    }
    if (ok) { e->nown = n; return; }
    free(e->own);
    e->own = NULL;
}

static int fetchable(const char *url) {
    return !strncmp(url, "https://", 8) || (!strncmp(url, "file:", 5) && getenv("XCX_MOD_TEST_FILES"));
}

// "zip", the game files of a hosted mod: {"url", "sha256", "size"}, all three.
static void entry_zip(Json *j, Entry *e) {
    int size_ok = 0, sha_ok = 0, url_ok = 0;
    e->has_zip = -1;
    if (!eat(j, '{')) { skip(j, 2); return; }
    if (!eat(j, '}')) {
        do {
            char key[32];
            if (!string(j, key, sizeof key) || !eat(j, ':')) { j->bad = 1; return; }
            if (!strcmp(key, "url")) url_ok = own_text(j, e->zip_url, sizeof e->zip_url) && strlen(e->zip_url) + 1 < sizeof e->zip_url;
            else if (!strcmp(key, "sha256")) sha_ok = own_text(j, e->zip_sha256, sizeof e->zip_sha256) && valid_sha(e->zip_sha256);
            else if (!strcmp(key, "size")) size_ok = own_size(j, &e->zip_size) && e->zip_size <= ZIP_MAX;
            else skip(j, 3);
        } while (!j->bad && eat(j, ','));
        if (!eat(j, '}')) j->bad = 1;
    }
    if (url_ok && sha_ok && size_ok && fetchable(e->zip_url)) e->has_zip = 1;
}

static void entry(Json *j, Entry *e) {
    Json parts_text = {0};
    OwnPageFile whole = {0};
    int page_ok = 0, size_ok = -1;   // -1: no size
    memset(e, 0, sizeof *e);
    e->way = 1;
    if (!eat(j, '{')) { j->bad = 1; return; }
    if (eat(j, '}')) return;
    do {
        char key[32];
        if (!string(j, key, sizeof key) || !eat(j, ':')) { j->bad = 1; return; }
        ModLibRow *r = &e->row;
#define STR(k, field) else if (!strcmp(key, k)) { ws(j); if (j->p < j->end && *j->p == '"') string(j, field, sizeof field); else skip(j, 2); }
        if (0) {}
        STR("id", r->id) STR("kind", r->kind) STR("name", r->name) STR("author", r->author)
        STR("description", r->description) STR("notes", r->notes) STR("homepage", r->homepage)
        STR("version", r->version) STR("url", e->url) STR("sha256", e->sha256) STR("path", e->path)
        STR("download", e->download) STR("archive", e->archive)
        else if (!strcmp(key, "gamefiles")) {   // "no"
            char v[8] = "";
            if (at_string(j)) string(j, v, sizeof v);
            else skip(j, 2);
            r->no_files = !strcmp(v, "no");
        }
        else if (!strcmp(key, "parts")) {
            ws(j);
            const Json from = *j;
            parts(j, e);
            if (from.p < j->end && *from.p != 'n') parts_text = from, parts_text.end = j->p;   // null: none
        }
        else if (!strcmp(key, "file")) own_text(j, whole.file, sizeof whole.file);
        else if (!strcmp(key, "page")) page_ok = own_address(j, whole.page, sizeof whole.page);
        else if (!strcmp(key, "zip")) entry_zip(j, e);
        else if (!strcmp(key, "pictures")) pictures(j, r);
        else if (!strcmp(key, "needs")) needs(j, r);
        else if (!strcmp(key, "requires")) entry_requires(j, e);
        else if (!strcmp(key, "install")) {
            uint64_t way = 0;
            ws(j);
            const char *from = j->p;
            int known = number(j, &way);
            if (!known) skip(j, 2);
            while (known && from < j->p) known = isdigit((unsigned char)*from++) != 0;   // a whole number
            e->later = !known || way > INSTALL_WAYS;
            e->way = e->later ? 0 : (int)way;
            if (e->later) snprintf(r->unmet, sizeof r->unmet, "install");
        } else if (!strcmp(key, "about")) {
            ws(j);
            const char *from = j->p;
            skip(j, 2);
            size_t n = (size_t)(j->p - from);
            if (!j->bad && !e->page && *from == '{' && n <= PAGE_MAX && (e->page = malloc(n + 1))) {
                memcpy(e->page, from, n);
                e->page[n] = 0;
            }
        }
        else if (!strcmp(key, "size")) size_ok = own_size(j, &r->size);
        else if (!strcmp(key, "files")) package_files(j, e);
        else skip(j, 2);
#undef STR
    } while (!j->bad && eat(j, ','));
    if (!eat(j, '}')) j->bad = 1;
    join_parts(e);
    ModLibRow *r = &e->row;   // whoever wrote the entry: its texts are shown, and written into library.ini
    one_line(r->name), one_line(r->author), one_line(r->version), one_line(r->homepage), one_line(r->part_names), one_line(whole.file);
    text_clean(r->description, 1), text_clean(r->notes, 1);
    whole.size = e->row.size;
    if (!j->bad && size_ok) own_files(e, parts_text, &whole, page_ok && size_ok > 0);
}

// Whether the files of a mod hosted in the library are ones it may bring, and make a mod: a mod.ini or a mod.json, and a
// script for a script mod only (kind "lua"): main.lua, or a .wasm, which goes with a mod.json alone. One in a mod of kind
// "romfs" draws or has a page.
static int package_ok(const Entry *e) {
    char want[80];
    snprintf(want, sizeof want, "mods/%s", e->row.id);
    if (!e->nfiles || e->nfiles > PACKAGE_FILES || strcmp(e->path, want)) return 0;
    int ini = 0, json = 0, lua = 0, wasm = 0;
    uint64_t total = 0;
    for (int i = 0; i < e->nfiles; i++) {
        const PackageFile *f = &e->files[i];
        if (!package_name(f->name, e->way) || !valid_sha(f->sha256) || f->size > (is_wasm(f->name) ? WASM_MAX : PACKAGE_MAX)) return 0;
        for (int k = 0; k < i; k++)
            if (!strcmp(e->files[k].name, f->name)) return 0;
        ini |= !strcmp(f->name, "mod.ini"), json |= !strcmp(f->name, "mod.json"), lua |= !strcmp(f->name, "main.lua");
        wasm |= is_wasm(f->name);
        total += f->size;
    }
    if (total > PACKAGE_MAX || (wasm && (ini || !json))) return 0;
    return !strcmp(e->row.kind, "lua") ? (lua || wasm) && (ini || json) : json && !ini && !lua;
}

// A hosted mod: its files, and from way 3 on, and only then, the zip with its game files. A row then says that it changes some.
static int hosted_ok(const Entry *e) {
    if (e->url[0] || (e->way == 3 ? e->has_zip != 1 || e->row.no_files : e->has_zip)) return 0;
    for (int i = 0; e->has_zip && i < e->nfiles; i++)
        if (!strcmp(e->files[i].name, "mod.ini")) return 0;   // only a mod described by its mod.json is on as a script and as game files at once
    return package_ok(e);
}

// Whether an entry is complete enough to install, by the rules of installer/mods.py. This list installs a mod hosted in
// the library (its files, one by one, and its game files from a zip) and one zip per mod, which it unpacks itself (mod_zip.c), so it refuses what only
// XCX Setup installs: a mod downloaded from its own page ("download": "manual"), a mod in parts, and an archive other
// than zip.
static int usable(const Entry *e) {
    const ModLibRow *r = &e->row;
    if (!valid_id(r->id)) return 0;
    if (!strcmp(r->kind, "lua") || (!strcmp(r->kind, "romfs") && (e->nfiles || e->way == 3))) return hosted_ok(e);
    if (!strcmp(r->kind, "romfs"))
        return !e->download[0] && !e->has_parts && !e->has_zip && (!e->archive[0] || !strcmp(e->archive, "zip")) &&
               valid_sha(e->sha256) && r->size && fetchable(e->url);
    return 0;
}

// An entry only a newer game installs ("install"). It is listed with that reason whatever its kind and files are, since
// this build can't know what a later way brings.
static int from_later(const Entry *e) { return e->later && valid_id(e->row.id); }

// An entry this list can't install (downloaded from its own page, in parts, or a rar) but can point to, with its homepage.
static int pointable(const Entry *e) {
    return valid_id(e->row.id) && !strncmp(e->row.homepage, "https://", 8) && !usable(e) &&
           (e->download[0] || e->has_parts || e->archive[0]);
}

static void entries_free(Entry *e, int n) {
    for (int i = 0; i < n; i++) entry_free(&e[i]);
}

// Parses an index of the given format (2: index.json, the entries this list installs; 3: index-3.json, of which only
// the entries it can't install are kept, as manual; 4: index-4.json, both); the count of entries kept, or -1 when the
// format is not that. The caller frees them (entries_free); after -1 there is nothing to free. *over: the entries past cap.
static int parse_index_into(const char *text, size_t n, Entry *out, int cap, uint64_t want, int *kept, int *over) {
    Json j = {text, text + n, 0};
    uint64_t format = 0;
#define count (*kept)
    int saw_mods = 0;
    if (!eat(&j, '{')) return -1;
    if (!eat(&j, '}')) {
        do {
            char key[32];
            if (!string(&j, key, sizeof key) || !eat(&j, ':')) return -1;
            if (!strcmp(key, "format")) { if (!number(&j, &format)) skip(&j, 1); }
            else if (!strcmp(key, "mods")) {
                saw_mods = 1;
                if (!eat(&j, '[')) return -1;
                if (!eat(&j, ']')) {
                    do {
                        Entry e;
                        entry(&j, &e);
                        if (j.bad) { entry_free(&e); return -1; }
                        int dup = 0;
                        for (int i = 0; i < count; i++) dup |= !strcmp(out[i].row.id, e.row.id);
                        const int later = want == INDEX_PAGES && from_later(&e);
                        int own = want != 3 && (later || usable(&e));   // this list installs it, or a newer game's does
                        if ((own || (want != 2 && pointable(&e))) && !dup && count == cap) {
                            ++*over;
                            entry_free(&e);
                        } else if ((own || (want != 2 && pointable(&e))) && !dup) {
                            e.row.in_library = 1;
                            if (!e.row.size || e.has_zip == 1) {   // hosted: its files together
                                e.row.size = e.zip_size;
                                for (int i = 0; i < e.nfiles; i++) e.row.size += e.files[i].size;
                            }
                            e.row.manual = !own;
                            if (later && strcmp(e.row.kind, "lua") && strcmp(e.row.kind, "romfs"))
                                strcpy(e.row.kind, "romfs"), e.row.no_files = 1;   // one of the two the rows know, claiming nothing
                            out[count++] = e;
                        } else entry_free(&e);
                    } while (eat(&j, ','));
                    if (!eat(&j, ']')) return -1;
                }
            } else skip(&j, 1);
        } while (!j.bad && eat(&j, ','));
        if (!eat(&j, '}')) return -1;
    }
    return !j.bad && saw_mods && format == want ? count : -1;
}
#undef count

static int parse_index(const char *text, size_t n, Entry *out, int cap, uint64_t want, int *over) {
    int kept = 0;
    *over = 0;
    const int got = parse_index_into(text, n, out, cap, want, &kept, over);
    if (got < 0) entries_free(out, kept);
    return got;
}

// ---- the mods folder

static const char *root(void) { return romfs_mods_dir(); }

static void join(char *out, size_t cap, const char *a, const char *b) { snprintf(out, cap, "%s/%s", a, b); }

// The ids of a list file (enabled.txt, catalog.txt, romfs-enabled.txt) in order; the count.
static int read_list(const char *file, char (*ids)[65], int cap) {
    char path[4200];
    join(path, sizeof path, root(), file);
    uint64_t size = 0;
    char *text = (char *)plat_file_read(path, &size);
    int n = 0;
    for (char *p = text, *e; p && *p && n < cap; p = e ? e + 1 : NULL) {
        e = strchr(p, '\n');
        if (e) *e = 0;
        size_t len = strlen(p);
        while (len && (p[len - 1] == '\r' || p[len - 1] == ' ')) p[--len] = 0;
        if (p[0] == '#' || !valid_id(p)) continue;
        int dup = 0;
        for (int i = 0; i < n; i++) dup |= !strcmp(ids[i], p);
        if (!dup) snprintf(ids[n++], 65, "%s", p);
    }
    free(text);
    return n;
}

// Writes a list with id (on) or without it (off), through a rename so the game never reads half a list. Other lines stay
// as they are, comments included, and so does id's own when it is on already: romfs-enabled.txt's order decides which mod
// wins, so an update keeps its place. One turned on goes last, as romfs_mods_set puts it (docs/bdat-merge.md, "The report").
static int write_list(const char *file, const char *id, int on) {
    char path[4200];
    join(path, sizeof path, root(), file);
    // The most its reader takes: romfs_mods.c reads ROMFS_LIST_BYTES of romfs-enabled.txt, and
    // mod_package.c refuses an enabled.txt or catalog.txt over MOD_LIST_BYTES. A mod turned on that would make the list
    // longer is refused and the list left as it is; taking one out only shortens it, so that is refused only when the
    // list doesn't fit here at all.
    char *text = (char *)malloc(MOD_LIST_BYTES);   // heap: the Lua lists are longer than a stack should hold
    if (!text) return 0;
    size_t cap = !on ? MOD_LIST_BYTES : !strcmp(file, "romfs-enabled.txt") ? ROMFS_LIST_BYTES : MOD_LIST_BYTES;
    _Static_assert(ROMFS_LIST_BYTES <= MOD_LIST_BYTES, "text holds either list");
    uint64_t size = 0;
    int bad, there = 0;
    char *old = romfs_mods_list_text(path, &size, &bad);
    if (bad) {   // not an empty list: written anew it would turn everything else off
        free(text);
        rt_log("mod library: %s can't be read; left as it is", path);
        return 0;
    }
    size_t len = 0;
    int fits = 1;
    for (char *p = old, *e; fits && p && *p; p = e ? e + 1 : NULL) {
        e = strchr(p, '\n');
        if (e) *e = 0;
        size_t n = strlen(p);
        while (n && (p[n - 1] == '\r' || p[n - 1] == ' ')) p[--n] = 0;
        const int its = !strcmp(p, id);
        if (!n || (its && (!on || there))) continue;
        there |= its;
        if (len + n + 1 > cap) fits = 0;
        else {
            memcpy(text + len, p, n);
            text[len + n] = '\n';
            len += n + 1;
        }
    }
    free(old);
    size_t il = strlen(id);
    if (fits && on && !there) {
        if (len + il + 1 > cap) fits = 0;
        else {
            memcpy(text + len, id, il);
            text[len + il] = '\n';
            len += il + 1;
        }
    }
    if (!fits) {   // the whole list or nothing, as romfs_mods.c's write_lines
        free(text);
        rt_log("mod library: %s would be longer than its reader takes (%zu bytes); left as it is", file, cap);
        return 0;
    }
    plat_file_mkdir_p(root());
    int ok = plat_file_write_atomic(path, text, len);
    for (int i = 0; i < 20 && !ok; i++) plat_sleep_ms(5), ok = plat_file_write_atomic(path, text, len);   // the mods' thread may be reading it
    free(text);
    return ok;
}

// The Lua mods the game runs at once (mod_internal.h, MOD_LIMIT): mod_package.c's mod_packages_read runs the first
// LUA_ON_MAX in enabled.txt and leaves the rest off. Turning on one more is refused here (set_enabled_now) as in XCX
// Setup (installer/mods.py, set_enabled); a list edited by hand past it gets a note naming the ones left off.
#define LUA_ON_MAX MOD_LIMIT
#define LUA_ON_TEXT_(n) #n
#define LUA_ON_TEXT_OF(n) LUA_ON_TEXT_(n)
#define LUA_ON_TEXT LUA_ON_TEXT_OF(MOD_LIMIT)   // "64", for the messages
#define FILES_ON_TEXT LUA_ON_TEXT_OF(ROMFS_MODS_MAX)
#define LIST_IDS (MOD_LIST_BYTES / 66 + 1)   // the most ids a Lua list file holds (each a line of at most 65 bytes)
typedef char ListIds[LIST_IDS][65];
// The ids of a list file in a buffer of its own (heap: LIST_IDS ids are too many for a thread's stack); NULL: no memory.
static ListIds *list_ids(const char *file, int *n) {
    ListIds *ids = (ListIds *)malloc(sizeof *ids);
    *n = ids ? read_list(file, *ids, LIST_IDS) : 0;
    return ids;
}
// The note on the Lua mods past LUA_ON_MAX. It sits with the folder notes in view.notes and is rebuilt whenever the
// rows' marks are (mark_over_limit_locked), so it never names a mod turned off since. A list too long for the note
// ends in "and N more".
static void over_note_locked(const ListIds *ids, int n) {
    int k = 0;
    for (int i = 0; i < view.nnotes; i++)
        if (view.notes[i].kind != MODLIB_NOTE_SCRIPTS_LIMIT) view.notes[k++] = view.notes[i];
    view.nnotes = k;
    const int over = n > LUA_ON_MAX ? n - LUA_ON_MAX : 0;
    if (!over || k == MODLIB_NOTES) return;
    char names[200] = "", more[32] = "";
    int named = 0;
    for (int i = LUA_ON_MAX; i < n; i++) {
        const size_t l = strlen(names);
        if (l + strlen((*ids)[i]) + 2 >= sizeof names) break;
        snprintf(names + l, sizeof names - l, "%s%s", l ? ", " : "", (*ids)[i]);
        named++;
    }
    ModLibNote *e = &view.notes[view.nnotes++];
    e->error = 1, e->kind = MODLIB_NOTE_SCRIPTS_LIMIT;
    if (named < over) {
        snprintf(more, sizeof more, " and %d more", over - named);
        snprintf(e->name, sizeof e->name, "%s, +%d", names, over - named);
    } else snprintf(e->name, sizeof e->name, "%s", names);
    snprintf(e->more, sizeof e->more, "%s", LUA_ON_TEXT);
    snprintf(e->text, sizeof e->text, "Only " LUA_ON_TEXT " script mods run at once, and more are turned on: %s%s stay%s off until others are turned off.",
             names, more, over == 1 ? "s" : "");
}

// Marks the Lua rows that are on but past the LUA_ON_MAX the game runs (over_limit), for the Mods tab to say so
// instead of "On", and rebuilds the note naming them. Called with the lock held, after the rows' on states change.
static void mark_over_limit_locked(void) {
    int n;
    ListIds *ids = list_ids("enabled.txt", &n);
    for (int i = 0; i < view.count; i++) {
        ModLibRow *r = &view.rows[i];
        r->over_limit = 0;
        if (strcmp(r->kind, "lua") || !r->installed || !r->enabled) continue;
        for (int k = LUA_ON_MAX; k < n; k++) r->over_limit |= !strcmp((*ids)[k], r->id);
    }
    over_note_locked(ids, n);
    free(ids);
}

static int in_list(const char *file, const char *id) {
    int n, found = 0;
    ListIds *ids = list_ids(file, &n);
    for (int i = 0; i < n && !found; i++) found = !strcmp((*ids)[i], id);
    free(ids);
    return found;
}

static void ini_value(const char *text, const char *key, char *out, size_t cap) {
    size_t kl = strlen(key);
    for (const char *p = text; p && *p;) {
        while (*p == ' ' || *p == '\t') p++;
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        if (len > kl && !strncmp(p, key, kl)) {
            const char *v = p + kl, *end = p + len;
            while (v < end && (*v == ' ' || *v == '\t')) v++;
            if (v < end && *v == '=') {
                for (v++; v < end && (*v == ' ' || *v == '\t'); v++) {}
                while (end > v && (end[-1] == '\r' || end[-1] == ' ')) end--;
                if (end > v && (size_t)(end - v) < cap) {
                    memcpy(out, v, (size_t)(end - v));
                    out[end - v] = 0;
                }
                return;
            }
        }
        if (!e) break;
        p = e + 1;
    }
}

// ---- mods put in the folder by hand
//
// A player unpacks a mod's download into mods/ as it comes: a folder named after the mod ("Unburger Patch"), the
// Switch SD card layout (atmosphere/contents/<title id>/romfs, <title id>/romfs, contents/<title id>/romfs) or a bare
// romfs/. normalise moves each such folder to mods/<id>/romfs, the one layout romfs_mods.c reads, and keeps a line
// for the Mods tab on each folder it moved or left alone. installer/mods.py, normalise, follows the same rules, so
// XCX Setup and the game agree on the result.

#define TITLE_ID "0100453019aa8000"   // Xenoblade Chronicles X: Definitive Edition
#define SEARCH_DEPTH 4                 // folders below the top one in which a romfs folder is looked for
#define TOP_NAMES 1024                 // entries of mods/ looked at: every mod's folder (ROMFS_MODS_MAX can be on) and the lists

static ModLibNote notes[MODLIB_NOTES];
static int nnotes;

static void note(int kind, const char *fmt, const char *a, const char *b) {
    if (nnotes < MODLIB_NOTES) {
        ModLibNote *e = &notes[nnotes++];
        snprintf(e->text, sizeof e->text, fmt, a, b ? b : "");
        e->error = kind != MODLIB_NOTE_MOVED, e->kind = kind;
        snprintf(e->more, sizeof e->more, "%s", b ? b : "");
        size_t n = strlen(a);
        if (n >= sizeof e->name)   // whole UTF-8 characters
            for (n = sizeof e->name - 1; n && ((unsigned char)a[n] & 0xC0) == 0x80;) n--;
        memcpy(e->name, a, n), e->name[n] = 0;
    }
    char line[sizeof notes[0].text];
    snprintf(line, sizeof line, fmt, a, b ? b : "");
    rt_log("mod library: %s", line);
}

static int is_title_id(const char *s, size_t n) {
    if (n != 16) return 0;
    for (size_t i = 0; i < n; i++)
        if (!isxdigit((unsigned char)s[i])) return 0;
    return 1;
}

// The mod id made from a folder name: ASCII letters and digits lowercased, '.' and '_' kept, anything else a '-'
// (one for a run), 'mod-' in front when it does not start with a letter, at most 64 characters. installer/mods.py,
// slug, is the same.
static void slug(const char *text, char out[65]) {
    char s[300];
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p && n < sizeof s - 1; p++) {
        char c = *p < 0x80 && (isalnum(*p) || *p == '.' || *p == '_') ? (char)tolower(*p) : '-';
        if (c == '-' && n && s[n - 1] == '-') continue;
        s[n++] = c;
    }
    s[n] = 0;
    char *b = s;
    while (*b && strchr("-._", *b)) b++;
    size_t len = strlen(b);
    while (len && strchr("-._", b[len - 1])) b[--len] = 0;
    char t[310];
    if (len && islower((unsigned char)b[0]) && !mod_id_device(b, len)) snprintf(t, sizeof t, "%s", b);
    else snprintf(t, sizeof t, len ? "mod-%s" : "mod", b);
    t[64] = 0;
    len = strlen(t);
    while (len && strchr("-._", t[len - 1])) t[--len] = 0;
    memcpy(out, t, len + 1);
}

// The romfs folders nearest below a top folder: best is their depth, count how many, found the first one's path.
typedef struct { char path[4200]; size_t base; int best, count; char found[4200]; } Find;

static void find_in(Find *f);
static int find_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Find *f = ctx;
    if (kind != PLAT_FS_DIR) return 1;
    size_t len = strlen(f->path), n = strlen(name);
    if (len + n + 2 >= sizeof f->path) return 1;
    int depth = 0;   // folders below the top one, this one included
    for (const char *p = f->path + f->base; *p; p++) depth += *p == '/';
    depth++;
    f->path[len] = '/';
    memcpy(f->path + len + 1, name, n + 1);
    if (!strcasecmp(name, "romfs")) {
        if (depth < f->best) { f->best = depth; f->count = 0; }
        if (depth == f->best && f->count++ == 0) snprintf(f->found, sizeof f->found, "%s", f->path);
    } else if (depth < f->best && depth < SEARCH_DEPTH) {
        find_in(f);
    }
    f->path[len] = 0;
    return 1;
}
static void find_in(Find *f) { plat_fs_list(f->path, find_entry, f); }

typedef struct { int n; char *name[TOP_NAMES]; } Tops;

static int top_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)kind; (void)size;
    Tops *t = ctx;
    if (name[0] == '.') return 1;   // the managers' own (kept_path)
    return t->n < TOP_NAMES && (t->name[t->n] = strdup(name)) != NULL ? (t->n++, 1) : 0;
}

static int by_str(const void *a, const void *b) {
    const char *const *x = a, *const *y = b;
    return strcmp(*x, *y);
}

typedef struct { int n, mod; char first[260]; } Count;
static int count_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Count *c = ctx;
    if (!c->n++) snprintf(c->first, sizeof c->first, "%s", name);
    c->mod = c->n == 1 && kind == PLAT_FS_DIR && !strcasecmp(name, "mod");
    return 1;
}

// Whether romfs holds just a folder named mod: the XCXDE mod loader's layout, romfs/mod/<game path>.
static int is_loader(const char *romfs, char first[260]) {
    Count c = {0};
    plat_fs_list(romfs, count_entry, &c);
    if (first) memcpy(first, c.first, sizeof c.first);
    return c.n == 1 && c.mod;
}

static int exists(const char *path) { return plat_fs_kind(path) != PLAT_FS_MISSING; }

// base, or base-2, base-3 ...: the first id not taken in the mods folder. The folder itself (same name but for
// case) does not count, so on a file system that ignores case "Uncensor" becomes "uncensor".
static void free_id(const char *base, const char *folder, char out[65]) {
    char path[4300];
    snprintf(out, 65, "%s", base);
    for (int n = 2; n < 1000; n++) {
        snprintf(path, sizeof path, "%s/%s", root(), out);
        // not an id of ours either, also while our folder is missing: XCX Setup puts it back there
        if (!builtin_mods_moved(out) && (!exists(path) || (folder && !strcasecmp(out, folder)))) return;
        char suffix[8];
        int sl = snprintf(suffix, sizeof suffix, "-%d", n);
        snprintf(out, 65, "%.*s%s", 64 - sl, base, suffix);
    }
}

// Renames a mod's folder, PLAT_FS_OK or why not. A file in it may be read just now, by the game or by a virus scanner that looks at
// what was written, which is over in a moment: it gets up to a second. On the library's thread only.
#define RENAME_TRIES 40
static int rename_folder(const char *from, const char *to, int durable) {
    for (int i = 0;; i++) {
        const int how = plat_fs_rename(from, to, durable);
        if (how == PLAT_FS_OK || how == PLAT_FS_EXISTS || how == PLAT_FS_NOT_FOUND || i == RENAME_TRIES) return how;
        plat_sleep_ms(25);
    }
}
// A time for the name of a folder that was moved aside (ms since 1970): a later one is higher, also in another run of the game.
static uint64_t stamp(void) {
    static uint64_t last;
    const uint64_t now = plat_unix_time_ns() / 1000000u;
    return last = now > last ? now : last + 1;
}
static int move(const char *from, const char *to) { return plat_fs_rename(from, to, 1) == PLAT_FS_OK; }

// Whether a folder of the mods folder holds cheat files, in one of the places cheats.c (load_mod) reads them from:
// the game lists its cheats in the Cheats tab, and the Mods tab leaves it alone. installer/mods.py, has_cheats, is
// the same.
static int has_cheats(const char *top) {
    static const char *const places[] = {"cheats", "atmosphere/contents/0100453019AA8000/cheats",
                                         "contents/0100453019AA8000/cheats", "0100453019AA8000/cheats"};
    char path[4400];
    for (int i = 0; i < 4; i++) {
        snprintf(path, sizeof path, "%s/%s", top, places[i]);
        if (plat_fs_kind(path) == PLAT_FS_DIR) return 1;
    }
    return 0;
}

// Whether a folder is a Lua mod described by its mod.json (mod_package.c, json_manifest): no mod.ini, and a mod.json
// whose top-level "script" names a .lua or .wasm file (mod_json.h, the Lua host's own reader). Only that member is looked for; the
// Lua host checks the rest when it starts. installer/mods.py, script_mod, is the same.
static int script_mod(const char *top) {
    char path[4400];
    snprintf(path, sizeof path, "%s/mod.ini", top);
    if (plat_fs_kind(path) == PLAT_FS_FILE) return 0;
    snprintf(path, sizeof path, "%s/mod.json", top);
    const int64_t on_disk = plat_file_size(path);
    if (on_disk < 0 || on_disk > 65536) return 0;   // looked at before it is read: a huge file costs nothing
    uint64_t size = 0;
    char *text = (char *)plat_file_read(path, &size);
    const int yes = text && size <= 65536 && memchr(text, 0, size) == NULL && json_names_script(text, (size_t)size);
    free(text);
    return yes;
}

// Whether a folder is a mod without files of the game's, such as one of rules alone (docs/mod-logic.md, docs/mod-folders.md):
// a mod.json that names no script, no mod.ini, and no romfs folder below it (one normalise could not use: its note says why).
// installer/mods.py, data_only, is the same.
static int data_only(const char *top) {
    char path[4400];
    snprintf(path, sizeof path, "%s/mod.ini", top);
    if (plat_fs_kind(path) == PLAT_FS_FILE) return 0;
    snprintf(path, sizeof path, "%s/mod.json", top);
    if (plat_fs_kind(path) != PLAT_FS_FILE || script_mod(top)) return 0;
    snprintf(path, sizeof path, "%s/romfs", top);
    if (plat_fs_kind(path) == PLAT_FS_LINK) return 0;   // files the game won't read, not a mod without any
    Find f = {.best = SEARCH_DEPTH + 1};
    snprintf(f.path, sizeof f.path, "%s", top);
    f.base = strlen(top);
    find_in(&f);
    return !f.count;
}

// Whether a folder's mod.json names a module that draws, or a page.
static int draws(const char *top) {
    char path[4400];
    snprintf(path, sizeof path, "%s/mod.json", top);
    uint64_t size = 0;
    char *text = plat_file_size(path) > 0 ? (char *)plat_file_read(path, &size) : NULL;
    const int yes = text && json_names_module(text, (size_t)size);
    free(text);
    return yes;
}

// The names in a folder of one MOD_ROOT entry (one per language for an entry with a '*'), each with its spelling in the
// mod's folder (want): of several names for one spelling the exact one, else the first in sorted order.
#define ROOT_LANGS 32   // more languages of one file than the menu has: the rest stay where they are
typedef struct { char want[MOD_ROOT_NAME], name[260]; } RootName;
typedef struct { const char *entry; int n; RootName at[ROOT_LANGS]; } RootFind;

static int root_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)kind; (void)size;
    RootFind *f = ctx;
    char want[MOD_ROOT_NAME];
    if (!mod_root_name(f->entry, name, want)) return 1;
    int i = 0;
    while (i < f->n && strcmp(f->at[i].want, want)) i++;
    if (i == ROOT_LANGS) return 1;
    RootName *r = &f->at[i];
    if (i == f->n) {
        f->n++;
        memcpy(r->want, want, sizeof want);
    } else if (!strcmp(r->name, want) || (strcmp(name, want) && strcmp(name, r->name) > 0)) {
        return 1;   // as installer/mods.py lift_root_files picks
    }
    snprintf(r->name, sizeof r->name, "%s", name);
    return 1;
}

// Moves the MOD_ROOT entries from the folder that holds a mod's romfs folder (romfs minus its last part) to the mod's
// folder (that folder itself: a name in another case gets the game's spelling), where nothing of that name is yet.
// Runs before the romfs folder moves (and, for a folder named after the mod, before it is renamed), so a failure (0)
// leaves the romfs folder where the next listing finds it again and retries. installer/mods.py, lift_root_files,
// does the same.
static int lift_root_files(const char *romfs, const char *final) {
    char old[4300], src[4600], dst[4400];
    size_t n = strlen(romfs);
    if (n < 6 || n - 6 >= sizeof old) return 1;   // not reached: the callers' paths are shorter
    memcpy(old, romfs, n - 6);   // without "/romfs"
    old[n - 6] = 0;
    for (size_t i = 0; i < sizeof MOD_ROOT / sizeof *MOD_ROOT; i++) {
        size_t len = strlen(MOD_ROOT[i]);
        int dir = MOD_ROOT[i][len - 1] == '/';
        RootFind f;
        f.entry = MOD_ROOT[i], f.n = 0;
        if (plat_fs_list(old, root_entry, &f) != PLAT_FS_OK) return 0;   // as Python's iterdir raising
        for (int k = 0; k < f.n; k++) {
            snprintf(src, sizeof src, "%s/%s", old, f.at[k].name);
            snprintf(dst, sizeof dst, "%s/%s", final, f.at[k].want);
            if (plat_fs_kind(src) == (dir ? PLAT_FS_DIR : PLAT_FS_FILE) && !exists(dst) && !move(src, dst)) return 0;
        }
    }
    return 1;
}

static void device_note(const char *name) {
    note(MODLIB_NOTE_NAME, "\"%s\" in the mods folder is not read: Windows keeps that name for a device. Give the folder another one.%s", name, NULL);
}

// One entry of the mods folder; see the comment above.
static void normalise_one(const char *name, int kind) {
    char top[4200], romfs[4200], path[4300], first[260];
    join(top, sizeof top, root(), name);
    size_t rl = strlen(root());
    if (kind == PLAT_FS_FILE) {
        size_t n = strlen(name);
        if (n > 4 && !strcasecmp(name + n - 4, ".zip"))
            note(MODLIB_NOTE_ARCHIVE, "%s in the mods folder is not read: unpack it there, or add it with Add zip in XCX Setup.%s",
                 name, NULL);
        return;
    }
    if (kind != PLAT_FS_DIR || builtin_mods_waiting(name)) return;   // ours, not the mod yet: as if it weren't there
    snprintf(path, sizeof path, "%s/mod.ini", top);
    if (plat_fs_kind(path) == PLAT_FS_FILE) {
        if (mod_id_device(name, strlen(name))) device_note(name);
        else if (!valid_id(name))
            note(MODLIB_NOTE_NAME, "\"%s\" in the mods folder is not read: a script mod's folder name may have only lowercase letters, "
                    "digits, '.', '_' and '-'.%s", name, NULL);
        return;
    }
    int bare = !strcasecmp(name, "romfs");
    if (bare) {
        snprintf(romfs, sizeof romfs, "%s", top);
    } else {
        Find f = {.best = SEARCH_DEPTH + 1};
        snprintf(f.path, sizeof f.path, "%s", top);
        f.base = strlen(top);
        find_in(&f);
        if (!f.count) {
            if (has_cheats(top)) return;   // a folder of cheats only is the Cheats tab's (cheats.c), not a mod
            if (script_mod(top)) {         // a Lua mod described by its mod.json: left where it is
                if (mod_id_device(name, strlen(name))) device_note(name);
                else if (!valid_id(name))
                    note(MODLIB_NOTE_NAME, "\"%s\" in the mods folder is not read: a script mod's folder name may have only lowercase "
                            "letters, digits, '.', '_' and '-'.%s", name, NULL);
                return;
            }
            if (data_only(top)) {          // a mod of settings, rules or collections alone: the same
                if (mod_id_device(name, strlen(name))) device_note(name);
                else if (!valid_id(name))
                    note(MODLIB_NOTE_NAME, "\"%s\" in the mods folder is not read: a mod's folder name may have only lowercase "
                            "letters, digits, '.', '_' and '-'.%s", name, NULL);
                return;
            }
            note(MODLIB_NOTE_NO_MOD, "\"%s\" in the mods folder is not read: it has no romfs folder, mod.json or mod.ini.%s", name, NULL);
            return;
        }
        if (f.count > 1) {
            note(MODLIB_NOTE_TWO_ROMFS, "\"%s\" in the mods folder is not read: it has more than one romfs folder. Put each mod in a "
                    "folder of its own.%s", name, NULL);
            return;
        }
        snprintf(romfs, sizeof romfs, "%s", f.found);
    }
    const char *rel = romfs + rl + 1;   // name/.../romfs
    for (const char *p = rel; *p;) {
        size_t n = strcspn(p, "/");
        char part[17];
        if (is_title_id(p, n) && (memcpy(part, p, 16), part[16] = 0, strcasecmp(part, TITLE_ID))) {
            note(MODLIB_NOTE_OTHER_GAME, "\"%s\" in the mods folder is not read: it is made for another game (title ID %s).", name, part);
            return;
        }
        p += n + (p[n] == '/');
    }
    const char *inner = strchr(rel, '/');   // the romfs below the top folder: "/.../romfs", or NULL when bare
    if (valid_id(name) && inner && !strcmp(inner, "/romfs") && !is_loader(romfs, NULL)) return;   // already right
    int generic = bare || !strcasecmp(name, "atmosphere") || !strcasecmp(name, "contents") ||
                  is_title_id(name, strlen(name));
    char id[65], base[65], final[4200], dst[4300];
    if (generic) free_id("romfs-mod", NULL, id);
    else if (valid_id(name)) snprintf(id, sizeof id, "%s", name);
    else { slug(name, base); free_id(base, name, id); }
    join(final, sizeof final, root(), id);
    snprintf(dst, sizeof dst, "%s/romfs", final);
    int made = 0, ok;
    if (bare) {
        ok = (made = plat_fs_mkdir(final) == PLAT_FS_OK) && move(top, dst);
    } else if (generic) {
        snprintf(path, sizeof path, "%s/%s", final, name);
        char from[4400];
        snprintf(from, sizeof from, "%s/%s", final, rel);
        ok = (made = plat_fs_mkdir(final) == PLAT_FS_OK) && move(top, path) && lift_root_files(from, final) &&
             move(from, dst);
    } else {
        snprintf(path, sizeof path, "%s%s", top, inner);
        ok = lift_root_files(path, top) && (!strcmp(id, name) || move(top, final));   // before the rename: a failure
        if (ok && strcmp(inner, "/romfs")) {                                           // keeps the player's name
            snprintf(path, sizeof path, "%s%s", final, inner);
            ok = move(path, dst);
        }
    }
    if (ok && is_loader(dst, first)) {
        char tmp[4300], mod[4600];
        snprintf(tmp, sizeof tmp, "%s/.romfs-loader", final);
        snprintf(mod, sizeof mod, "%s/%s", tmp, first);
        ok = move(dst, tmp) && move(mod, dst) && plat_fs_rmdir(tmp) == PLAT_FS_OK;
    }
    if (!ok) {
        char detail[32];
        snprintf(detail, sizeof detail, "error %u", plat_fs_os_error());
        if (made) plat_fs_rmdir(final);   // only while still empty
        note(MODLIB_NOTE_NOT_MOVED, "\"%s\" in the mods folder could not be moved to the layout the game reads: %s", name, detail);
        return;
    }
    snprintf(path, sizeof path, "%s/library.ini", final);
    if (!exists(path)) {
        char text[400];
        int n = snprintf(text, sizeof text, "name = %.90s\nauthor = \nversion = \nkind = romfs\nsource = folder\n",
                         generic ? id : name);
        plat_file_write(path, text, (size_t)n);
    }
    note(MODLIB_NOTE_MOVED, "\"%s\" in the mods folder is now the mod %s. Turn it on to use it.", name, id);
}

// Runs on the library thread, which alone writes notes; the view gets a copy.
static void normalise(void) {
    nnotes = 0;
    Tops t = {0};
    if (root()) plat_fs_list(root(), top_entry, &t);
    qsort(t.name, (size_t)t.n, sizeof t.name[0], by_str);   // the order installer/mods.py goes in
    for (int i = 0; i < t.n; i++) {
        char path[4200];
        join(path, sizeof path, root(), t.name[i]);
        normalise_one(t.name[i], plat_fs_kind(path));
        free(t.name[i]);
    }
    plat_mutex_lock(&lock);
    memcpy(view.notes, notes, sizeof notes);
    view.nnotes = nnotes;
    mark_over_limit_locked();   // and the note on Lua mods past the limit
    for (int i = 0; i < view.nnotes; i++)
        if (view.notes[i].kind == MODLIB_NOTE_SCRIPTS_LIMIT) rt_log("mod library: %s", view.notes[i].text);
    publish_locked();
    plat_mutex_unlock(&lock);
}

// What a mod's own mod.json says at its top level, and its card's author; else its mod.ini. Fields it doesn't say stay.
static void manifest_says(const char *dir, char name[96], char author[64], char version[MODLIB_VERSION]) {
    char path[4400], n[96] = "", a[64] = "", v[MODLIB_VERSION] = "", card[64] = "";
    snprintf(path, sizeof path, "%s/mod.json", dir);
    uint64_t size = 0;
    const int64_t on_disk = plat_file_size(path);
    char *text = on_disk >= 0 && on_disk <= 1 << 20 ? (char *)plat_file_read(path, &size) : NULL;
    if (text) {
        Json j = {text, text + size, 0};
        int ok = eat(&j, '{');
        if (ok && !eat(&j, '}')) {
            do {
                char key[32];
                if (!string(&j, key, sizeof key) || !eat(&j, ':')) { j.bad = 1; break; }
                if (!strcmp(key, "name") && at_string(&j)) string(&j, n, sizeof n);
                else if (!strcmp(key, "author") && at_string(&j)) string(&j, a, sizeof a);
                else if (!strcmp(key, "version") && at_string(&j)) string(&j, v, sizeof v);
                else if (!strcmp(key, "card") && eat(&j, '{')) {
                    if (eat(&j, '}')) continue;
                    do {
                        if (!string(&j, key, sizeof key) || !eat(&j, ':')) { j.bad = 1; break; }
                        if (!strcmp(key, "author") && at_string(&j)) string(&j, card, sizeof card);
                        else skip(&j, 2);
                    } while (!j.bad && eat(&j, ','));
                    if (!eat(&j, '}')) j.bad = 1;
                } else skip(&j, 1);
            } while (!j.bad && eat(&j, ','));
            if (!eat(&j, '}')) j.bad = 1;
        }
        if (!ok || j.bad) n[0] = a[0] = v[0] = card[0] = 0;   // not JSON: it says nothing, as in Setup
        free(text);
    } else {
        snprintf(path, sizeof path, "%s/mod.ini", dir);
        if ((text = plat_file_size(path) <= 65536 ? (char *)plat_file_read(path, &size) : NULL)) {
            ini_value(text, "name", n, sizeof n);
            ini_value(text, "author", a, sizeof a);
            ini_value(text, "version", v, sizeof v);
            free(text);
        }
    }
    if (!a[0]) memcpy(a, card, sizeof a);
    if (!name[0]) memcpy(name, n, sizeof n);
    if (!author[0]) memcpy(author, a, sizeof a);
    if (!version[0]) memcpy(version, v, sizeof v);
}

// ---- whose files a mod folder holds
//
// An install ends library.ini with "content = <SHA-256>" of the files it put in the folder but library.ini (copy_digest). A folder that
// still has those files can be downloaded again, so an update may delete it. Any other one may be somebody's only copy: it is
// replaced on the player's yes alone, and kept (mods/.previous).

typedef struct { char *rel; char sha[65]; } CopyFile;
typedef struct { CopyFile *at; int n, cap, bad; size_t base; char path[4400]; } Copy;

static int file_sha(const char *path, char out[65], uint64_t *size);

static void sha_text(const uint8_t d[32], char out[65]) {
    for (int i = 0; i < 32; i++) snprintf(out + 2 * i, 3, "%02x", d[i]);
}

static int copy_entry(const char *name, int kind, uint64_t size, int64_t mtime, void *ctx) {
    (void)size, (void)mtime;
    Copy *c = ctx;
    const size_t len = strlen(c->path), n = strlen(name);
    if (len + n + 2 > sizeof c->path || c->n > 1 << 20 || canceled()) return c->bad = 1, 0;
    c->path[len] = '/';
    memcpy(c->path + len + 1, name, n + 1);
    if (kind == PLAT_FS_DIR) {
        if (plat_fs_list_stat(c->path, copy_entry, c) != PLAT_FS_OK) c->bad = 1;
    } else if (kind != PLAT_FS_FILE) {
        c->bad = 1;   // a link: no install makes one
    } else if ((len + 1 != c->base || strcasecmp(name, "library.ini")) && strcasecmp(name, "Thumbs.db") && strcasecmp(name, "desktop.ini") && strcasecmp(name, ".DS_Store")) {
        if (c->n == c->cap) {
            const int cap = c->cap ? 2 * c->cap : 64;
            CopyFile *more = realloc(c->at, (size_t)cap * sizeof *more);
            if (!more) return c->bad = 1, 0;
            c->at = more, c->cap = cap;
        }
        CopyFile *f = &c->at[c->n];
        uint64_t bytes;
        if (!(f->rel = strdup(c->path + c->base))) return c->bad = 1, 0;
        c->n++;
        if (!file_sha(c->path, f->sha, &bytes)) c->bad = 1;
    }
    c->path[len] = 0;
    return !c->bad;
}

static int by_rel(const void *a, const void *b) { return strcmp(((const CopyFile *)a)->rel, ((const CopyFile *)b)->rel); }

// The mod's files in the order of their paths; NULL without memory.
static Copy *copy_read(const char *dir) {
    Copy *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    snprintf(c->path, sizeof c->path, "%s", dir);
    c->base = strlen(c->path) + 1;
    if (plat_fs_list_stat(c->path, copy_entry, c) != PLAT_FS_OK) c->bad = 1;
    if (c->n) qsort(c->at, (size_t)c->n, sizeof *c->at, by_rel);
    return c;
}
static void copy_free(Copy *c) {
    for (int i = 0; c && i < c->n; i++) free(c->at[i].rel);
    if (c) free(c->at);
    free(c);
}

// The SHA-256 over the mod's files in the order of their paths: path, 0, the file's SHA-256, a newline each. Its library.ini
// is the managers' and the desktop's files are nobody's: neither counts.
// 0 when something in it can't be read or is no plain file.
static int copy_digest(const char *dir, char out[65]) {
    Copy *c = copy_read(dir);
    if (!c) return 0;
    Sha256 s;
    sha256_init(&s);
    for (int i = 0; i < c->n; i++) {
        sha256_update(&s, (const uint8_t *)c->at[i].rel, strlen(c->at[i].rel) + 1);
        sha256_update(&s, (const uint8_t *)c->at[i].sha, 64);
        sha256_update(&s, (const uint8_t *)"\n", 1);
    }
    uint8_t d[32];
    sha256_final(&s, d);
    sha_text(d, out);
    const int ok = !c->bad;
    copy_free(c);
    return ok;
}

int modlib_version_whole(const char *dir) {
    char path[4400], content[80] = "", now[65];
    snprintf(path, sizeof path, "%s/library.ini", dir);
    uint64_t size = 0;
    int bad;
    char *ini = romfs_mods_list_text(path, &size, &bad);
    if (bad) return -1;
    if (ini) ini_value(ini, "content", content, sizeof content);
    free(ini);
    if (!content[0]) return 0;   // an install ends with it
    return copy_digest(dir, now) ? !strcmp(now, content) : -1;
}

static int linkish(const char *source) { return !strcmp(source, "library") || !strncmp(source, "http", 4); }

// MODLIB_ASK_NONE when dir is not there or holds what an install put there and nobody changed since; else why a player has
// to be asked before it goes. source (200 bytes) gets library.ini's.
static int copy_why(const char *dir, char *source) {
    source[0] = 0;
    const int kind = plat_fs_kind(dir);
    if (kind == PLAT_FS_MISSING) return MODLIB_ASK_NONE;
    if (kind != PLAT_FS_DIR) return MODLIB_ASK_HAND;   // a link to a working copy
    char path[4400], content[80] = "", now[65];
    snprintf(path, sizeof path, "%s/library.ini", dir);
    uint64_t size = 0;
    char *ini = (char *)plat_file_read(path, &size);
    if (!ini) return MODLIB_ASK_HAND;
    ini_value(ini, "content", content, sizeof content);
    ini_value(ini, "source", source, 200);
    free(ini);
    if (content[0]) return copy_digest(dir, now) && !strcmp(now, content) ? MODLIB_ASK_NONE : MODLIB_ASK_CHANGED;
    // installed by a manager from before "content"
    return linkish(source) || !strcmp(source, "zip") || !strcmp(source, "rar") || !strcmp(source, "archive")
               ? MODLIB_ASK_UNKNOWN : MODLIB_ASK_HAND;
}

// The same text but for case, spaces and punctuation.
static int same_words(const char *a, const char *b) {
    for (;;) {
        while (*a && (unsigned char)*a < 0x80 && !isalnum((unsigned char)*a)) a++;
        while (*b && (unsigned char)*b < 0x80 && !isalnum((unsigned char)*b)) b++;
        const int x = (unsigned char)*a < 0x80 ? tolower((unsigned char)*a) : *a;
        const int y = (unsigned char)*b < 0x80 ? tolower((unsigned char)*b) : *b;
        if (x != y) return 0;
        if (!x) return 1;
        a++, b++;
    }
}

// What library.ini's "source" says of a mod: its page, else where its files are from.
static const char *comes_from(const ModLibRow *r) { return r->homepage[0] ? r->homepage : r->source[0] ? r->source : "library"; }

// Whether dir holds another mod than r, by what its own files say; q gets the old mod's name, author and version. Hashes nothing.
static int other_mod(const ModLibRow *r, const char *dir, ModLibAsk *q) {
    char source[200] = "", path[4400];
    int other = 0;
    snprintf(path, sizeof path, "%s/library.ini", dir);
    uint64_t size = 0;
    char *ini = (char *)plat_file_read(path, &size);
    if (ini) {
        ini_value(ini, "source", source, sizeof source);
        ini_value(ini, "name", q->old_name, sizeof q->old_name);
        ini_value(ini, "author", q->old_author, sizeof q->old_author);
        ini_value(ini, "version", q->old_version, sizeof q->old_version);
        free(ini);
    }
    char own[96] = "";
    manifest_says(dir, own, q->old_author, q->old_version);
    // a folder by hand may be called by its own name only, which says no more than the id
    int bare = (!source[0] || !strcmp(source, "folder")) && same_words(q->old_name, r->id);
    if (own[0] && (!q->old_name[0] || bare)) memcpy(q->old_name, own, sizeof own), bare = 0;
    const char *from = comes_from(r);
    if (!r->same_mod && !(linkish(source) && !strcmp(source, from))) {   // from the same listing it is the same mod, whatever it is called now
        const int name = q->old_name[0] && r->name[0] && !bare, author = q->old_author[0] && r->author[0];
        const int same_name = q->old_name[0] && same_words(q->old_name, r->name), same_author = author && same_words(q->old_author, r->author);
        const int listings = !strncmp(source, "http", 4) && !strncmp(from, "http", 4);
        other = (name && !same_name) || (author && !same_author) || (listings && !(same_name && same_author));
    }
    return other;
}

static int of_a_file(const char *source) { return !strcmp(source, "zip") || !strcmp(source, "rar") || !strcmp(source, "archive"); }

// Whether the mod in dir has to be asked about before r takes its place; q gets the question.
static int must_ask(const ModLibRow *r, const char *dir, ModLibAsk *q) {
    char source[200] = "";
    memset(q, 0, sizeof *q);
    if (plat_fs_kind(dir) == PLAT_FS_MISSING) return 0;
    q->why = copy_why(dir, source);
    if (other_mod(r, dir, q)) q->why = MODLIB_ASK_OTHER;
    // a file the library doesn't know and a mod of the library's are two, whatever they are called
    const char *from = comes_from(r);
    if (!r->same_mod && ((of_a_file(from) && linkish(source)) || (linkish(from) && of_a_file(source)))) q->why = MODLIB_ASK_OTHER;
    if (!q->old_name[0]) snprintf(q->old_name, sizeof q->old_name, "%s", r->id);
    snprintf(q->id, sizeof q->id, "%s", r->id);
    snprintf(q->name, sizeof q->name, "%s", r->name);
    snprintf(q->version, sizeof q->version, "%s", r->version);
    return q->why != MODLIB_ASK_NONE;
}

typedef struct { ModLibRow *rows; int n, cap, over; } Scan;   // over: mods past cap, not listed

// An "includes" too long for a row is left out (ini_value): the log says so once for each part, up to 16 of them.
static void includes_left_out(const char *ini, const char *id) {
    static char said[16][65];
    const size_t cap = strlen(ini) + 1;   // whatever its length
    char *any = (char *)calloc(1, cap);
    if (any) ini_value(ini, "includes", any, cap);
    const int there = any && any[0];
    free(any);
    if (!there) return;
    int i = 0;
    while (i < 16 && said[i][0] && strcmp(said[i], id)) i++;
    if (i == 16 || said[i][0]) return;
    snprintf(said[i], sizeof said[i], "%s", id);
    rt_log("mod library: %s: \"includes\" in library.ini is over %d bytes; left out", id, (int)sizeof((ModLibRow *)0)->includes - 1);
}

static int scan_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Scan *s = ctx;
    if (kind != PLAT_FS_DIR || !valid_id(name) || builtin_mods_waiting(name)) return 1;
    char dir[4200], path[4300];
    join(dir, sizeof dir, root(), name);
    ModLibRow r = {0};
    snprintf(r.id, sizeof r.id, "%s", name);
    snprintf(path, sizeof path, "%s/romfs", dir);
    const int has_romfs = plat_fs_kind(path) == PLAT_FS_DIR;
    if (has_romfs) snprintf(r.kind, sizeof r.kind, "romfs");
    snprintf(path, sizeof path, "%s/mod.ini", dir);
    if (!r.kind[0] && plat_fs_kind(path) == PLAT_FS_FILE) strcpy(r.kind, "lua");
    if (!r.kind[0] && script_mod(dir)) strcpy(r.kind, "lua");
    if (!r.kind[0] && data_only(dir)) strcpy(r.kind, "romfs");
    if (!r.kind[0]) return 1;
    if (s->n >= s->cap) {   // counted, so the tab can say some are not listed
        s->over++;
        return 1;
    }
    snprintf(r.name, sizeof r.name, "%s", name);
    snprintf(path, sizeof path, "%s/library.ini", dir);
    uint64_t sz = 0;
    char *ini = (char *)plat_file_read(path, &sz);
    if (ini) {
        ini_value(ini, "name", r.name, sizeof r.name);
        ini_value(ini, "author", r.author, sizeof r.author);
        ini_value(ini, "version", r.version, sizeof r.version);
        ini_value(ini, "group", r.group, sizeof r.group);
        ini_value(ini, "group_name", r.group_name, sizeof r.group_name);
        ini_value(ini, "part", r.part, sizeof r.part);
        ini_value(ini, "includes", r.includes, sizeof r.includes);
        if (!r.includes[0]) includes_left_out(ini, name);
        one_line(r.name), one_line(r.author), one_line(r.version), one_line(r.group_name);   // the file is the player's to edit
        if (!r.name[0]) snprintf(r.name, sizeof r.name, "%s", name);
        if (!valid_id(r.group)) r.group[0] = 0;
        ini_value(ini, "source", r.source, sizeof r.source);
        // A mod's own description (a built-in's, or one installed by hand), for when the library has none.
        ini_value(ini, "description", r.description, sizeof r.description);
        ini_value(ini, "description.zh-Hans", r.description_zh_hans, sizeof r.description_zh_hans);
        text_clean(r.description, 1), text_clean(r.description_zh_hans, 1);
        free(ini);
    }
    if (!r.description[0]) {   // the library's text of a mod installed from it, for when the list can't be read
        snprintf(path, sizeof path, "%s/info.ini", dir);
        char *info = (char *)plat_file_read(path, &sz);
        if (info) ini_value(info, "description", r.description, sizeof r.description);
        text_clean(r.description, 1);
        free(info);
    }
    if (!r.version[0]) {   // a folder by hand: its own word
        char name[96] = "-", author[64] = "-";
        manifest_says(dir, name, author, r.version);
    }
    r.no_files = !strcmp(r.kind, "romfs") && !has_romfs;
    r.builtin = builtin_mods_ours(name);   // this build's own, not a copy or somebody else's mod under its id
    r.installed = 1;
    r.enabled = in_list(!strcmp(r.kind, "romfs") ? "romfs-enabled.txt" : "enabled.txt", name);
    s->rows[s->n++] = r;
    return 1;
}

// The version of a mod's folder: library.ini's, else its own word.
static void version_of(const char *in, const char *id, char out[MODLIB_VERSION]) {
    char dir[4200], path[4300], name[96] = "-", author[64] = "-";
    snprintf(dir, sizeof dir, "%s/%s/%s", root(), in, id);
    snprintf(path, sizeof path, "%s/library.ini", dir);
    uint64_t size = 0;
    char *ini = (char *)plat_file_read(path, &size);
    out[0] = 0;
    if (ini) ini_value(ini, "version", out, MODLIB_VERSION);
    free(ini);
    if (!out[0]) manifest_says(dir, name, author, out);
}
// What waits for the next start, and the versions before.
static void other_versions(ModLibRow *rows, int n) {
    static ModJournalLine line[MOD_JOURNAL_MAX];
    char path[4300];
    const int lines = mod_journal_lines(root(), line, MOD_JOURNAL_MAX);
    join(path, sizeof path, root(), ".versions");
    const int kept = exists(path);
    for (int i = 0; i < n && (lines || kept); i++) {
        ModLibRow *r = &rows[i];
        for (int k = 0; k < lines; k++)
            if (!strcmp(line[k].id, r->id)) {
                r->waits = line[k].back ? MODLIB_WAITS_BACK : MODLIB_WAITS_UPDATE;
                version_of(line[k].back ? ".queue/back" : ".queue/ready", r->id, r->wait_version);
            }
        snprintf(path, sizeof path, "%s/.versions/%s", root(), r->id);
        if (kept && !r->builtin && exists(path)) r->kept = 1, version_of(".versions", r->id, r->kept_version);
    }
}
// Whether the library's version is news to the copy here, or to the one that waits.
static int news_to(const char *version, const ModLibRow *have) {
    if (have->builtin || have->waits == MODLIB_WAITS_BACK) return 0;
    return version_newer(version, have->waits && have->wait_version[0] ? have->wait_version : have->version);
}

static int by_name(const void *a, const void *b) {
    const ModLibRow *x = a, *y = b;
    return strcasecmp(x->name, y->name);
}

// The view's rows from the index and the folder: library entries first, then mods only on disk.
static unsigned switches;   // counts the mods switched, under the lock
static void rescan(void) {
    static ModLibRow have[MODLIB_ROWS];
    Scan s;
    plat_mutex_lock(&lock);
    for (unsigned seen = switches + 1; seen != switches;) {   // a mod switched while this read the lists would show as it was before: read again
        seen = switches;
        plat_mutex_unlock(&lock);
        s = (Scan){have, 0, MODLIB_ROWS, 0};
        if (root()) plat_fs_list(root(), scan_entry, &s), other_versions(have, s.n);
        plat_mutex_lock(&lock);
    }
    static ModLibRow rows[MODLIB_ROWS];
    int n = 0;
    int hidden = s.over + index_over;
    for (int i = 0; i < index_count; i++) {
        if (n >= MODLIB_ROWS) {
            hidden++;
            continue;
        }
        ModLibRow r = index_entries[i].row;
        int in_parts = 0;
        for (int k = 0; k < s.n; k++)
            if (!strcmp(have[k].id, r.id)) {
                r.installed = 1;
                memcpy(r.kind, have[k].kind, sizeof r.kind);   // the copy here is switched by what it is, not by what an update makes it
                r.enabled = have[k].enabled;
                r.update = news_to(r.version, &have[k]);
                r.waits = have[k].waits, r.kept = have[k].kept;
                memcpy(r.wait_version, have[k].wait_version, sizeof r.wait_version);
                memcpy(r.kept_version, have[k].kept_version, sizeof r.kept_version);
                memcpy(r.have_version, have[k].version, sizeof r.have_version);
                r.builtin = have[k].builtin;
                r.no_files = have[k].no_files;
                memcpy(r.source, have[k].source, sizeof r.source);
                memcpy(r.group, have[k].group, sizeof r.group);
                memcpy(r.group_name, have[k].group_name, sizeof r.group_name);
                memcpy(r.part, have[k].part, sizeof r.part);
                memcpy(r.includes, have[k].includes, sizeof r.includes);
                if (!r.description[0]) memcpy(r.description, have[k].description, sizeof r.description);
                memcpy(r.description_zh_hans, have[k].description_zh_hans, sizeof r.description_zh_hans);
                have[k].id[0] = 0;   // joined
            }
        // an entry in parts (index-3.json) is installed when any of its parts is: the parts are listed, not it
        for (int k = 0; r.manual && !r.installed && k < s.n; k++)
            if (!strcmp(have[k].group, r.id)) in_parts = 1, have[k].page_update = news_to(r.version, &have[k]);
        if (in_parts) continue;
        if (r.manual && r.installed) r.page_update = r.update, r.update = r.manual = 0;   // here: a mod like any other
        rows[n++] = r;
    }
    for (int k = 0; k < s.n; k++)
        if (have[k].id[0]) {
            if (n < MODLIB_ROWS) {
                memcpy(have[k].have_version, have[k].version, sizeof have[k].have_version);
                rows[n++] = have[k];
            }
            else hidden++;
        }
    qsort(rows, (size_t)n, sizeof *rows, by_name);
    memcpy(view.rows, rows, (size_t)n * sizeof *rows);
    view.count = n;
    if (hidden && hidden != view.hidden) rt_log("mod library: %d mods not listed (the list holds %d)", hidden, MODLIB_ROWS);
    view.hidden = hidden;
    mark_over_limit_locked();
    publish_locked();
    plat_mutex_unlock(&lock);
}

// Deletes a directory tree below the mods folder; links are removed, never followed.
static int rm_entry(const char *name, int kind, uint64_t size, void *ctx);
static void rm_tree(const char *path) {
    int kind = plat_fs_kind(path);
    if (kind == PLAT_FS_DIR) {
        plat_fs_list(path, rm_entry, (void *)path);
        plat_fs_rmdir(path);
    } else if (kind != PLAT_FS_MISSING) {
        plat_fs_unlink(path);
    }
}
static int rm_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)kind; (void)size;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return 1;
    char path[4200];
    join(path, sizeof path, (const char *)ctx, name);
    rm_tree(path);
    return 1;
}

// ---- jobs

static uint64_t bytes_before, bytes_all;   // of the mod being downloaded: its files before this one, and all of them
static void progress(uint64_t done, uint64_t total, void *ctx) {
    (void)ctx;
    if (on_quiet) return (void)modlib_quiet_stopped();
    plat_mutex_lock(&lock);
    view.done = bytes_before + done;
    view.total = bytes_all ? bytes_all : total;
    publish_locked();
    plat_mutex_unlock(&lock);
}

// The reason (MODLIB_WHY_*) of the error an install step just returned: err, with *why set. Only the library's thread
// installs and reads lists, so one is enough.
static int job_why;
static const char *fail(int why, const char *err) {
    job_why = why;
    return err;
}

// Why a file of about need bytes could not be written to the mods folder.
static int write_why(uint64_t need) {
    const int64_t left = plat_disk_free(root());
    return left >= 0 && (uint64_t)left < need + (16 << 20) ? MODLIB_WHY_SPACE : MODLIB_WHY_CANT_WRITE;
}

// Why mod_fetch failed.
static int fetch_why(const char *err, uint64_t need) {
    if (!strcmp(err, MOD_FETCH_STOPPED)) return MODLIB_WHY_STOPPED;
    if (!strcmp(err, MOD_FETCH_TOO_BIG)) return MODLIB_WHY_CHECKSUM;
    if (!strcmp(err, MOD_FETCH_NOT_SAVED) || !strcmp(err, MOD_FETCH_WRITE_FAILED)) return write_why(need);
    return !strcmp(err, MOD_FETCH_NO_CURL) ? MODLIB_WHY_OTHER : MODLIB_WHY_OFFLINE;
}

// A file: URL of the test hook copied to path; NULL on success.
static const char *fetch_any(const char *url, const char *path, uint64_t max) {
    if (on_quiet && modlib_quiet_stopped()) return fail(MODLIB_WHY_STOPPED, MOD_FETCH_STOPPED);
    if (!strncmp(url, "file:", 5) && getenv("XCX_MOD_TEST_FILES")) {
        uint64_t size = 0;
        uint8_t *data = plat_file_read(url + 5, &size);
        const char *pace = getenv("XCX_MOD_TEST_PACE");
        if (data && pace)   // as a download that takes time: it reports how far it is and can be stopped
            for (uint64_t ms = 0, all = (uint64_t)atoi(pace); ms < all; ms += 20) {
                if (*stop_sign()) return free(data), fail(MODLIB_WHY_STOPPED, MOD_FETCH_STOPPED);
                progress(size * ms / all, size, NULL);
                plat_sleep_ms(20);
            }
        const char *err = !data ? "the test file is missing" : size > max ? MOD_FETCH_TOO_BIG
                        : !plat_file_write(path, data, size) ? MOD_FETCH_WRITE_FAILED : NULL;
        free(data);
        return err ? fail(fetch_why(err, max), err) : NULL;
    }
    FetchJob job = {.stop = stop_sign()};
    const char *err = mod_fetch_ex(url, path, max, progress, NULL, &job);
    return err ? fail(fetch_why(err, max), err) : NULL;
}

// The SHA-256 of a file and its size; 0 when it cannot be read.
static int file_sha(const char *path, char out[65], uint64_t *size) {
    PlatFile *f = plat_file_open(path);
    if (!f) return 0;
    static __thread uint8_t buf[1 << 16];
    Sha256 s;
    sha256_init(&s);
    uint64_t off = 0;
    for (;;) {
        int64_t got = plat_file_pread(f, buf, sizeof buf, off);
        if (got < 0 || canceled()) { plat_file_close(f); return 0; }
        if (!got) break;
        sha256_update(&s, buf, (size_t)got);
        off += (uint64_t)got;
    }
    plat_file_close(f);
    uint8_t d[32];
    sha256_final(&s, d);
    sha_text(d, out);
    *size = off;
    return 1;
}

// Downloads url to path and checks it against the library's size and SHA-256; NULL on success.
static const char *fetch_checked(const char *url, const char *path, uint64_t size, const char *sha) {
    plat_fs_unlink(path);
    const char *err = fetch_any(url, path, size);
    if (err) return err;
    char got[65];
    uint64_t got_size = 0;
    if (!file_sha(path, got, &got_size)) return fail(MODLIB_WHY_OTHER, "the download could not be read back");
    if (got_size != size || strcmp(got, sha))
        return fail(MODLIB_WHY_CHECKSUM, "the download is not the file the library lists (size or SHA-256 differ); the "
                                         "author may have uploaded a new version");
    return NULL;
}

// Where the library's own files are: GitHub, or for a test with a local index the folder that index is in.
static const char *library_base(void) {
    static char base[4200];
    const char *index = getenv("XCX_MOD_INDEX");
    if (!getenv("XCX_MOD_TEST_FILES") || !index || !*index || !strncmp(index, "https://", 8)) return LIBRARY;
    snprintf(base, sizeof base, "file:%s", index);
    char *a = strrchr(base, '/'), *b = strrchr(base, '\\');
    if (b && (!a || b > a)) a = b;
    snprintf(a ? a + 1 : base, 8, a ? "" : "file:./");
    return base;
}

static int add_size(const ModZipItem *item, void *ctx) {
    *(uint64_t *)ctx += item->size;
    return 0;
}
// Whether the disk takes need more bytes in an update by itself, with some left over: the game may save at any moment, and nobody asked for this.
#define QUIET_SPARE ((uint64_t)256 << 20)
static int quiet_room(uint64_t need) {
    const int64_t left = plat_disk_free(root());
    return left < 0 || (uint64_t)left >= need + QUIET_SPARE;
}
#define NO_ROOM "the disk doesn't have enough room"

// A zip of the list, checked and unpacked into staged by one of the two in mod_zip.h.
typedef const char *Unpack(const uint8_t *zip, size_t size, const char *folder);
static const char *zip_job(const char *url, uint64_t size, const char *sha, const char *staged, Unpack *unpack) {
    char path[4300];
    snprintf(path, sizeof path, "%s.zip", staged);
    const char *err = fetch_checked(url, path, size, sha);
    if (!err) {
        uint64_t got = 0, unpacked = 0;
        uint8_t *zip = plat_file_read(path, &got);
        if (zip && on_quiet) mod_zip_walk(zip, (size_t)got, add_size, NULL, &unpacked);   // a zip it doesn't like is the unpacking's to refuse
        err = !zip ? "the download could not be read back" : on_quiet && !quiet_room(unpacked) ? NO_ROOM : unpack(zip, (size_t)got, staged);
        if (err) fail(!zip || !strcmp(err, MOD_ZIP_NO_MEMORY) ? MODLIB_WHY_OTHER
                      : !strcmp(err, MOD_ZIP_NOT_WRITTEN) ? write_why(size) : !strcmp(err, MOD_ZIP_SCRIPT) ? MODLIB_WHY_SCRIPT : MODLIB_WHY_BAD_FILE, err);
        free(zip);
    }
    plat_fs_unlink(path);
    return err;
}

static const char *install_job(const Entry *e, const char *staged) {
    const ModLibRow *r = &e->row;
    char path[4300], romfs[4300];
    join(romfs, sizeof romfs, staged, "romfs");
    if (!e->nfiles) {
        if (r->size > ZIP_MAX) return fail(MODLIB_WHY_OTHER, "the mod is too large to install in game; use XCX Setup's Mods button");
        const char *err = zip_job(e->url, r->size, e->sha256, staged, mod_zip_unpack_romfs);
        if (!err) {
            // programs come from the library itself: a mod.json that names one would be a mod without it
            if (plat_fs_kind(romfs) != PLAT_FS_DIR && (!data_only(staged) || draws(staged)))
                err = fail(draws(staged) || script_mod(staged) ? MODLIB_WHY_SCRIPT : MODLIB_WHY_BAD_FILE, "the zip has a script, a drawing or a page and no game files");
            else if (script_mod(staged) || draws(staged))
                err = fail(MODLIB_WHY_SCRIPT, MODLIB_NAMES_PROGRAM);
        }
        return err;
    }
    for (int i = 0; i < e->nfiles; i++) {
        const PackageFile *f = &e->files[i];
        char url[4600];
        snprintf(url, sizeof url, "%s%s/%s", library_base(), e->path, f->name);
        snprintf(path, sizeof path, "%s/%s", staged, f->name);
        char *cut = strrchr(path, '/');   // pictures/ and the like
        *cut = 0;
        plat_file_mkdir_p(path);
        *cut = '/';
        const char *err = fetch_checked(url, path, f->size, f->sha256);
        if (err) return err;
        if (!on_quiet) bytes_before += f->size;
    }
    if (e->has_zip) {   // last, since it is the large one; no name of a hosted file is one of what it holds (package_name), so neither writes over the other
        const char *err = zip_job(e->zip_url, e->zip_size, e->zip_sha256, staged, mod_zip_unpack_game_files);
        if (err) return err;
        if (!on_quiet) bytes_before += e->zip_size;
    }
    // the manifest is what makes it the kind the list says: the switch writes other lists for each
    snprintf(path, sizeof path, "%s/mod.ini", staged);
    const int lua = !strcmp(r->kind, "lua"), ini = plat_fs_kind(path) == PLAT_FS_FILE;
    if (e->has_zip ? ini || plat_fs_kind(romfs) != PLAT_FS_DIR || lua != script_mod(staged) : lua ? !ini && !script_mod(staged) : !data_only(staged))
        return fail(MODLIB_WHY_BAD_FILE, "its mod.json is not what the library says");
    return NULL;
}

// Mod i's files from the caller (modlib_install_files), which have to make it the kind its row says.
static const char *fill_job(int i, const char *staged) {
    int why = MODLIB_WHY_NONE;
    const char *err = set.given->fill(set.given->ctx, i, staged, &why);
    if (stop_asked) return fail(MODLIB_WHY_STOPPED, MOD_FETCH_STOPPED);
    if (err) return fail(why ? why : MODLIB_WHY_OTHER, err);
    char path[4300];
    snprintf(path, sizeof path, "%s/romfs", staged);
    const int romfs = plat_fs_kind(path) == PLAT_FS_DIR;
    snprintf(path, sizeof path, "%s/mod.ini", staged);
    if (!strcmp(set.given->rows[i].kind, "lua") ? !romfs && (plat_fs_kind(path) == PLAT_FS_FILE || script_mod(staged))
                                                 : romfs || (data_only(staged) && !draws(staged)))   // programs come from the library itself
        return NULL;
    return fail(MODLIB_WHY_BAD_FILE, "its files are not a mod's of that kind");
}

// Whether the library's entry for the mod r, or the one it is a part of, says "coop": "never" in its "about". The installed copy keeps
// that in its library.ini, for a mod whose own files don't say it (mod_catalog_known.h).
static int listed_no_coop(const ModLibRow *r) {
    char *page = malloc(PAGE_MAX + 1), word[8] = "";
    if (page && modlib_page(r->group[0] ? r->group : r->id, page, PAGE_MAX + 1)) {
        Json j = {page, page + strlen(page), 0};
        char key[32];
        if (eat(&j, '{') && !eat(&j, '}')) do {
            if (!string(&j, key, sizeof key) || !eat(&j, ':')) break;
            if (!strcmp(key, "coop") && at_string(&j)) string(&j, word, sizeof word);
            else skip(&j, 2);
        } while (!j.bad && eat(&j, ','));
    }
    free(page);
    return !strcmp(word, "never");
}

// library.ini of the mod in staged, which has all its other files; 0 when it can't be written whole. zip: the SHA-256 of the zip a hosted
// mod has its game files from, else NULL.
static int write_library_ini(const char *staged, const ModLibRow *row, const char *zip) {
    char text[2048], path[4300], content[65];
    if (!copy_digest(staged, content)) return 0;
    ModLibRow *r = malloc(sizeof *r);
    if (!r) return 0;
    *r = *row;
    one_line(r->name), one_line(r->author), one_line(r->version), one_line(r->homepage), one_line(r->source),
        one_line(r->group), one_line(r->group_name), one_line(r->part), one_line(r->includes);   // a newline would start a key of its own
    int n = snprintf(text, sizeof text, "name = %s\nauthor = %s\nversion = %s\nkind = %s\nsource = %s\n", r->name, r->author,
                     r->version, r->kind, comes_from(r));
    if (r->group[0])   // a part of an entry, as XCX Setup writes one
        n += snprintf(text + n, sizeof text - (size_t)n, "group = %s\ngroup_name = %s\npart = %s\nincludes = %s\n", r->group,
                      r->group_name[0] ? r->group_name : r->group, r->part, r->includes);
    if (listed_no_coop(r)) n += snprintf(text + n, sizeof text - (size_t)n, "coop = never\n");
    if (zip) n += snprintf(text + n, sizeof text - (size_t)n, "zip = %s\n", zip);
    n += snprintf(text + n, sizeof text - (size_t)n, "content = %s\n", content);
    free(r);
    snprintf(path, sizeof path, "%s/library.ini", staged);
    return plat_file_write(path, text, (size_t)n);
}

// All of a staged mod is on the disk, not only in memory: what follows are renames, and after a power cut a folder may have its new name
// with files that are empty.
typedef struct { const char *dir; int ok; } FlushWalk;
static int flush_entry(const char *name, int kind, uint64_t size, void *ctx);
static int flush_tree(const char *dir) {
    FlushWalk at = {dir, 1};
    if (plat_fs_list(dir, flush_entry, &at) != PLAT_FS_OK) at.ok = 0;
    plat_fs_sync_dir(dir);
    return at.ok;
}
// A virus scanner may hold a file that was just written: it gets its time, until the player cancels.
#define FLUSH_TRIES 20
static int flush_file(const char *path) {
    for (int i = 0; !*stop_sign(); i++) {
        if (plat_file_flush(path)) return 1;
        if (i == FLUSH_TRIES) break;
        plat_sleep_ms(100);
    }
    return 0;
}
static int flush_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    FlushWalk *at = ctx;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return 1;
    char *path = malloc(4400);
    if (!path || snprintf(path, 4400, "%s/%s", at->dir, name) >= 4400 || !(kind == PLAT_FS_DIR ? flush_tree(path) : flush_file(path))) at->ok = 0;
    free(path);
    return at->ok;
}

typedef struct { int type; char id[65]; } Job;
enum { JOB_INDEX, JOB_INSTALL, JOB_DROP, JOB_REMOVE, JOB_REMOVE_GROUP, JOB_BACK, JOB_UNWAIT };   // INSTALL: set; DROP: the downloads it keeps go

// ---- the library's mod authors, for the F1 menu's Credits tab (modlib_authors)
// Every entry of the library's index-4.json (index-3.json of a library without one), which also lists the mods only XCX Setup installs (downloaded from their
// own page, or in parts): each mod's name and author, in the library's order. They are read on a thread of their own,
// once per run, into the user's temporary directory: the Credits tab never waits on the library's jobs, never holds
// them up, and never touches the mods folder. A test's XCX_MOD_INDEX (a local file or an https URL) is read instead.
// The project's own example mods (author "XCX Recomp") are left out: the tab thanks the authors whose mods it lists.
static ModLibAuthors authors_view;     // the published list (under lock)
static int authors_running;
static uint64_t authors_tried_ms;
#define AUTHORS_RETRY_MS 30000         // an unreachable library is asked again this long after, while the tab is open

// The authors of an index of format 2, 3 or 4 into out; their count, or -1 when it can't be read.
static int parse_authors(const char *text, size_t n, ModLibAuthor *out, int cap) {
    Json j = {text, text + n, 0};
    uint64_t format = 0;
    int count = 0, saw_mods = 0;
    if (!text || !eat(&j, '{')) return -1;
    if (!eat(&j, '}')) {
        do {
            char key[32];
            if (!string(&j, key, sizeof key) || !eat(&j, ':')) return -1;
            if (!strcmp(key, "format")) { if (!number(&j, &format)) skip(&j, 1); }
            else if (!strcmp(key, "mods")) {
                saw_mods = 1;
                if (!eat(&j, '[')) return -1;
                if (!eat(&j, ']')) {
                    do {
                        Entry e;
                        entry(&j, &e);
                        entry_free(&e);
                        if (j.bad) return -1;
                        ModLibRow *r = &e.row;
                        one_line(r->author);
                        one_line(r->name);
                        int keep = r->author[0] && r->name[0] && strcmp(r->author, MODLIB_EXAMPLES_AUTHOR);
                        for (int i = 0; keep && i < count; i++)
                            keep = strcmp(out[i].author, r->author) || strcmp(out[i].name, r->name);
                        if (keep && count == cap) {   // past the list's size: said in the log, not dropped silently
                            rt_log("mod library: more than %d mods name an author; the Credits tab lists the first %d",
                                   cap, cap);
                            keep = 0;
                        }
                        if (keep) {
                            memcpy(out[count].author, r->author, sizeof out[count].author);
                            memcpy(out[count].name, r->name, sizeof out[count].name);
                            count++;
                        }
                    } while (eat(&j, ','));
                    if (!eat(&j, ']')) return -1;
                }
            } else skip(&j, 1);
        } while (!j.bad && eat(&j, ','));
        if (!eat(&j, '}')) return -1;
    }
    return !j.bad && saw_mods && (format == 2 || format == 3 || format == INDEX_PAGES) ? count : -1;
}

// Downloads (or, for a test, reads) the index and parses its authors; their count, or -1.
static int fetch_authors(ModLibAuthor *got, int cap) {
    const char *source = getenv("XCX_MOD_INDEX");
    char *text = NULL;
    uint64_t size = 0;
    if (source && *source && strncmp(source, "https://", 8)) {
        text = (char *)plat_file_read(source, &size);
    } else {
        char dir[4096], name[64], path[4200];
        if (!plat_temp_dir(dir, sizeof dir)) return -1;
        snprintf(name, sizeof name, "xcx-mod-authors-%llu.json", (unsigned long long)plat_now_ns());
        join(path, sizeof path, dir, name);
        const char *err = mod_fetch(source && *source ? source : LIBRARY "index-4.json", path, INDEX_MAX, NULL, NULL);
        if (err && !(source && *source)) err = mod_fetch(LIBRARY "index-3.json", path, INDEX_MAX, NULL, NULL);
        if (!err) text = (char *)plat_file_read(path, &size);
        plat_fs_unlink(path);
        if (err) rt_log("mod library: the authors for the Credits tab could not be read (%s)", err);
    }
    int n = text ? parse_authors(text, (size_t)size, got, cap) : -1;
    free(text);
    return n;
}

static void authors_thread(void *arg) {
    (void)arg;
    static ModLibAuthor got[MODLIB_AUTHORS];
    int n = fetch_authors(got, MODLIB_AUTHORS);
    plat_mutex_lock(&lock);
    if (n >= 0) {
        memcpy(authors_view.rows, got, (size_t)n * sizeof *got);
        authors_view.count = n;
        authors_view.state = 1;
    } else {
        authors_view.state = -1;
    }
    authors_view.generation++;
    authors_running = 0;
    plat_mutex_unlock(&lock);
}

// A list of the library's.
static const char *fetch_list(const char *url, const char *path) {
    if (!on_quiet) return mod_fetch(url, path, INDEX_MAX, NULL, NULL);
    if (modlib_quiet_stopped()) return MOD_FETCH_STOPPED;
    FetchJob job = {.stop = &quiet_stop};
    return mod_fetch_ex(url, path, INDEX_MAX, progress, NULL, &job);
}

// index-3.json's entries this list can't install, added after the n of index.json that it does not repeat (XCX_MOD_INDEX3:
// a local file or https URL instead, for tests; with a local XCX_MOD_INDEX and no XCX_MOD_INDEX3, none). Failing to
// read it costs only those entries: the count added.
static int load_manual(Entry *parsed, int n, int room, int *over) {
    const char *index = getenv("XCX_MOD_INDEX"), *source = getenv("XCX_MOD_INDEX3");
    if ((!source || !*source) && index && *index && strncmp(index, "https://", 8)) return 0;
    char *text = NULL;
    uint64_t size = 0;
    if (source && *source && strncmp(source, "https://", 8)) {
        text = (char *)plat_file_read(source, &size);
    } else {
        char path[4200];
        join(path, sizeof path, root(), ".index-3.json");
        plat_fs_unlink(path);
        if (!fetch_list(source && *source ? source : LIBRARY "index-3.json", path))
            text = (char *)plat_file_read(path, &size);
        plat_fs_unlink(path);
    }
    static Entry manual[MODLIB_ROWS];
    int past, m = text ? parse_index(text, (size_t)size, manual, MODLIB_ROWS, 3, &past) : -1;
    free(text);
    int added = 0;
    for (int i = 0; i < m; i++) {
        int dup = 0;
        for (int k = 0; k < n; k++) dup |= !strcmp(parsed[k].row.id, manual[i].row.id);
        if (!dup && added < room) {
            parsed[n + added++] = manual[i];
            continue;
        }
        *over += !dup;
        entry_free(&manual[i]);
    }
    if (m >= 0) *over += past;
    if (m < 0) rt_log("mod library: index-3.json not read; mods only XCX Setup installs are not listed");
    return added;
}

// The entries just read, in place of the ones before.
static void take_index(const Entry *parsed, int n, int over) {
    plat_mutex_lock(&lock);
    entries_free(index_entries, index_count);   // no install is running: this is the one job
    memcpy(index_entries, parsed, (size_t)n * sizeof *parsed);
    index_count = n, index_over = over;
    view.index_ok = 1;
    plat_mutex_unlock(&lock);
    if (over) rt_log("mod library: %d mods of the library are not listed: the list holds %d", over, MODLIB_ROWS);
}

int modlib_page(const char *id, char *out, size_t cap) {
    if (!out || !cap) return 0;
    out[0] = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; id && i < index_count; i++)
        if (!strcmp(index_entries[i].row.id, id) && index_entries[i].page)
            if (snprintf(out, cap, "%s", index_entries[i].page) >= (int)cap) out[0] = 0;   // cut: not JSON any more
    plat_mutex_unlock(&lock);
    return out[0] != 0;
}

int modlib_requires(const char *id, char out[MODLIB_REQUIRES_CAP]) {
    out[0] = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; id && i < index_count; i++)
        if (!strcmp(index_entries[i].row.id, id) && index_entries[i].requires) snprintf(out, MODLIB_REQUIRES_CAP, "%s", index_entries[i].requires);
    plat_mutex_unlock(&lock);
    return out[0] != 0;
}

int modlib_file(const char *id, const char *name, ModLibFile *out) {
    const char *base = library_base();
    int found = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; id && i < index_count && !found; i++) {
        const Entry *e = &index_entries[i];
        if (strcmp(e->row.id, id)) continue;
        for (int k = 0; k < e->nfiles && !found; k++) {
            if (strcmp(e->files[k].name, name)) continue;
            found = snprintf(out->url, sizeof out->url, "%s%s/%s", base, e->path, name) < (int)sizeof out->url;
            snprintf(out->sha256, sizeof out->sha256, "%s", e->files[k].sha256);
            out->size = e->files[k].size;
        }
    }
    plat_mutex_unlock(&lock);
    return found;
}

// Whether text is a list of a later format than this build reads, and not one that is damaged.
static int index_too_new(const char *text, size_t n) {
    if (!text) return 0;
    Json j = {text, text + n, 0};
    uint64_t format = 0;
    if (!eat(&j, '{')) return 0;
    do {
        char key[32];
        if (!string(&j, key, sizeof key) || !eat(&j, ':')) return 0;
        if (strcmp(key, "format")) skip(&j, 1);
        else return number(&j, &format) && format > INDEX_PAGES;
    } while (!j.bad && eat(&j, ','));
    return 0;
}

static _Thread_local int quiet_reason;
static void set_index_reason(int reason) {
    quiet_reason = reason;
    if (on_quiet && reason != MODLIB_WHY_NONE) return;   // the menu didn't ask
    plat_mutex_lock(&lock);
    if (reason == MODLIB_WHY_NONE && message_of_index) view.message[0] = 0, view.message_error = message_of_index = 0;
    index_reason = reason;
    publish_locked();
    plat_mutex_unlock(&lock);
}

// index-4.json, which holds every entry: the count, or -1 when the library has none yet or it can't be read (load_index
// then reads the two older lists).
static int load_pages(Entry *parsed, int *too_new, int *over) {
    *too_new = *over = 0;
    const char *source = getenv("XCX_MOD_INDEX");
    if (source && *source) return -1;
    char path[4200];
    uint64_t size = 0;
    plat_file_mkdir_p(root());
    join(path, sizeof path, root(), ".index-4.json");
    plat_fs_unlink(path);
    char *text = NULL;
    const char *err = fetch_list(LIBRARY "index-4.json", path);
    if (!err) text = (char *)plat_file_read(path, &size);
    plat_fs_unlink(path);
    int n = text ? parse_index(text, (size_t)size, parsed, MODLIB_ROWS, INDEX_PAGES, over) : -1;
    *too_new = n < 0 && index_too_new(text, (size_t)size);
    free(text);
    if (n < 0) rt_log("mod library: index-4.json not read (%s); reading the older lists", err ? err : "not a list this build knows");
    return n;
}

// 1 when the list was read.
static void index_said(void) {
    plat_mutex_lock(&lock);
    if (!on_quiet) message_of_index = 1;
    plat_mutex_unlock(&lock);
}
static int load_index(void) {
    static Entry parsed[MODLIB_ROWS];
    int too_new, over, n = load_pages(parsed, &too_new, &over);
    if (n >= 0) {
        take_index(parsed, n, over);
        set_index_reason(MODLIB_WHY_NONE);
        rt_log("mod library: %d mods", n);
        return 1;
    }
    const char *source = getenv("XCX_MOD_INDEX");
    char *text = NULL;
    uint64_t size = 0;
    const char *err = NULL;
    int why = MODLIB_WHY_NONE;
    if (source && *source && strncmp(source, "https://", 8)) {
        text = (char *)plat_file_read(source, &size);
        if (!text) err = "the index file is missing", why = MODLIB_WHY_OFFLINE;   // it stands in for the server
    } else {
        char path[4200];
        plat_file_mkdir_p(root());
        join(path, sizeof path, root(), ".index.json");
        plat_fs_unlink(path);
        err = fetch_list(source && *source ? source : LIBRARY "index.json", path);
        if (err) why = fetch_why(err, 0) == MODLIB_WHY_OFFLINE ? MODLIB_WHY_OFFLINE : MODLIB_WHY_OTHER;
        else text = (char *)plat_file_read(path, &size);
        plat_fs_unlink(path);
        if (!err && !text) err = "the index could not be read back", why = MODLIB_WHY_OTHER;
    }
    n = err ? -1 : parse_index(text, (size_t)size, parsed, MODLIB_ROWS, INDEX_FORMAT, &over);
    if (n >= 0) n += load_manual(parsed, n, MODLIB_ROWS - n, &over);
    else if (!err && source && *source) n = parse_index(text, (size_t)size, parsed, MODLIB_ROWS, INDEX_PAGES, &over);
    if (n < 0 && !err) too_new |= index_too_new(text, (size_t)size), why = MODLIB_WHY_OTHER;
    free(text);
    if (n >= 0) take_index(parsed, n, over);
    set_index_reason(n >= 0 ? MODLIB_WHY_NONE : too_new ? MODLIB_WHY_LIST_TOO_NEW : why);
    if (err) {
        set_message(1, "The mod library could not be reached (%s); installed mods are listed and can still be "
                       "switched.%s", err, "");
        index_said();
        rt_log("mod library: %s", err);
    } else if (n < 0) {
        set_message(1, "The mod library has a format this build does not know; a newer XCX Recomp release reads it.%s%s",
                    NULL, NULL);
        index_said();
    } else {
        rt_log("mod library: %d mods", n);
    }
    return n >= 0;
}

static void (*on_switch)(void);   // modlib_on_switch; set before the first change
void modlib_on_switch(void (*fn)(void)) { on_switch = fn; }
static void changed(void) { if (on_switch) on_switch(); }
// Once the lists and files are written. The safe start hears of it first: what comes in with the reload may end the game.
static void files_changed(void) { mod_safestart_switched(), romfs_mods_reload(); }

// The mods that went back to an older version, by the player or the safe start, or whose update was called off: none of them is updated by
// itself until the player updates it again. In .versions, as it is about those; it outlives them, for the oldest go when there are too many.
#define WENT_BACK ".versions/went-back.txt"
// A line is the id and the version it is to stay on: with another one there (XCX Setup puts mods in as well) the line says nothing any more.
// -1 when the file can't be read.
static int went_back(const char *id, char version[MODLIB_VERSION]) {
    char path[4200];
    uint64_t size = 0;
    int found = 0, bad;
    join(path, sizeof path, root(), WENT_BACK);
    char *text = romfs_mods_list_text(path, &size, &bad), *save = NULL;
    if (bad) return -1;
    const size_t n = strlen(id);
    for (char *l = text ? strtok_r(text, "\r\n", &save) : NULL; l && !found; l = strtok_r(NULL, "\r\n", &save))
        if (!strncmp(l, id, n) && l[n] == ' ') snprintf(version, MODLIB_VERSION, "%s", l + n + 1), found = 1;
    free(text);
    return found;
}
static void mark_back(const char *id, int on) {
    char path[4200], now[MODLIB_VERSION], was[MODLIB_VERSION], line[80 + MODLIB_VERSION] = "";
    const int had = went_back(id, was);
    version_of(".", id, now);
    if (had < 0) return rt_log("mod library: " WENT_BACK " can't be read; that %s went back is not noted", id);   // written anew it would lose the others
    if (on ? had && !strcmp(was, now) : !had) return;
    if (on) snprintf(line, sizeof line, "%s %s\n", id, now);
    join(path, sizeof path, root(), ".versions");
    plat_file_mkdir_p(path);
    join(path, sizeof path, root(), WENT_BACK);
    uint64_t size = 0;
    int bad;
    char *text = romfs_mods_list_text(path, &size, &bad), *out = bad ? NULL : malloc((size_t)size + sizeof line + 2);
    const size_t n = strlen(id);
    size_t len = 0;
    for (char *p = text, *e; out && p && *p; p = e) {   // the others' lines as they are
        e = p + strcspn(p, "\n");
        e += *e == '\n';
        if (!strncmp(p, id, n) && p[n] == ' ') continue;
        memcpy(out + len, p, (size_t)(e - p)), len += (size_t)(e - p);
        if (out[len - 1] != '\n') out[len++] = '\n';
    }
    if (out) memcpy(out + len, line, strlen(line)), len += strlen(line);
    if (!out || !plat_file_write_atomic(path, out, len)) rt_log("mod library: that %s went back could not be noted", id);
    free(text), free(out);
}
// Whether the version kept of id is newer than the one in its place (or: not older, with missing for none kept).
static int kept_newer(const char *id, int or_same, int missing) {
    char dir[4300], now[MODLIB_VERSION], kept[MODLIB_VERSION];
    snprintf(dir, sizeof dir, "%s/.versions/%s", root(), id);
    if (!exists(dir)) return missing;
    version_of(".", id, now), version_of(".versions", id, kept);
    return or_same ? !version_newer(now, kept) : version_newer(kept, now);
}

// A script mod, by its folder: catalog.txt names those.
static int scripts_only(const char *dir) {
    char path[4300];
    snprintf(path, sizeof path, "%s/romfs", dir);
    if (plat_fs_kind(path) == PLAT_FS_DIR) return 0;
    snprintf(path, sizeof path, "%s/mod.ini", dir);
    return plat_fs_kind(path) == PLAT_FS_FILE || script_mod(dir);
}

// Whether a list names id; -1 when it can't be read.
static int listed(const char *file, const char *id) {
    char path[4200];
    uint64_t size = 0;
    int bad;
    join(path, sizeof path, root(), file);
    free(romfs_mods_list_text(path, &size, &bad));
    return bad ? -1 : in_list(file, id);
}

// id in a list or not in it; 0 when that can't be written. wait: up to a quarter of a second for a file another program holds (on
// the library's thread only).
static int list_set(const char *file, const char *id, int on, int wait) {
    for (int i = 0;; i++) {
        if (listed(file, id) == on || write_list(file, id, on)) return 1;
        if (!wait || i == 10) return 0;
        plat_sleep_ms(25);
    }
}

// The lists fit mods/<id> as it is now: another version may bring the mod in another form, which is switched in other lists
// (set_enabled_now), and on stays on. 0 when one could not be written: then what says so, the copy the update moved aside, has to
// stay, and the next cleanup does this again. So a list the mod joins is written before one it leaves: it is always in one.
static int now_placed(const char *id, int wait) {
    char dir[4200];
    join(dir, sizeof dir, root(), id);
    const int both = script_mod(dir), alone = scripts_only(dir);
    if (alone && !list_set("catalog.txt", id, 1, wait)) return 0;
    const int script = listed("enabled.txt", id), files = listed("romfs-enabled.txt", id);
    if (script < 0 || files < 0) return 0;
    if (!script && !files) return 1;
    const int want_script = both || alone, want_files = both || !alone;
    return (!want_script || list_set("enabled.txt", id, 1, wait)) && (!want_files || list_set("romfs-enabled.txt", id, 1, wait)) &&
           (want_script || list_set("enabled.txt", id, 0, wait)) && (want_files || list_set("romfs-enabled.txt", id, 0, wait));
}

// There is no mods/<id> any more: no list names it. 0 when one still does.
static int now_gone(const char *id, int wait) {
    static const char *const lists[] = {"romfs-enabled.txt", "enabled.txt", "catalog.txt"};
    int ok = 1;
    for (int i = 0; i < 3; i++) ok &= list_set(lists[i], id, 0, wait);
    return ok;
}

void modlib_placed(const char *id, int back) {
    // back is also how a mod goes forward again to the version it went back from. By the versions, as a start that was cut off says it twice.
    mark_back(id, back && kept_newer(id, 1, 1));
    if (!now_placed(id, 0)) rt_log("mod library: the lists of %s could not be written", id);
}

// Folders of mods/ whose name starts with a dot are nobody's mod. An install and a removal use these, and XCX Setup the same
// but for the first:
//   .install-<id>        a mod being downloaded or unpacked: deleted, whoever's it is. XCX Setup's are .setup-install-<random>, which
//                        nothing here touches: it may be filling one, and it deletes those a day old itself.
//   .was-<id>-<ms>       the copy an update moved out of the way: goes back when mods/<id> is missing (the update stopped between
//                        its two renames), else it is the version before when it is an install nobody changed (mod_journal.h), or kept
//   .keep-<id>-<ms>      the same for a folder the player was asked about: goes back, or is kept
//   .gone-<id>-<ms>      a removal, maybe half deleted: deleted, never put back, and no older .was- or .keep- of its id goes back
//                        either. While one of those can't be moved it stays, to say so.
//   .del-<id>-<ms>       a copy nobody needs, maybe half deleted: deleted, and says nothing about its id
//   .previous/<id>       a kept folder, whole. Nothing here deletes or replaces one: when the name is taken, the next goes to
//   .previous/<id>~<time>   (no id has a ~)
//   .queue/, .versions/  mod_journal.h's
// Before these, both an update and a removal used .old-<id>-<ms>, and XCX Setup's updates .old-<id> (cleanup_old).

static void keep_folder(const char *path, const char *id, int aside) { mod_journal_keep_own(root(), path, id, aside); }

// Deletes a folder nobody needs. It is renamed to .del- first: half of one under its old name, left by a close of the game or by
// a file another program has open, would pass for a copy somebody changed, and be kept. Not renamed, it stays whole for the next start.
static void discard(const char *path, const char *id) {
    char del[4300];
    snprintf(del, sizeof del, "%s/.del-%s-%llu", root(), id, (unsigned long long)stamp());
    if (rename_folder(path, del, 0) == PLAT_FS_OK) rm_tree(del);
}

// The folder an install moved out of the way, with the new one in place; asked: the player was asked about it.
static void settle(const char *path, const char *id, int asked) {
    char source[200];
    if (!asked && copy_why(path, source) == MODLIB_ASK_NONE) mod_journal_keep(root(), path, id);
    else keep_folder(path, id, 0);
}
// The same for a mod that was removed since: there is no version before.
static void settle_gone(const char *path, const char *id, int asked) {
    char source[200];
    if (!asked && copy_why(path, source) == MODLIB_ASK_NONE) discard(path, id);
    else keep_folder(path, id, 0);
}

static void installed_message(const char *id, int error, const char *fmt, const char *a, const char *b, int outcome,
                              int reason) {
    set_message(error, fmt, a, b);
    set_last(id, outcome, reason);
}

// 0 when the list has no such mod; *why is then MODLIB_WHY_NOT_LISTED, or why there is no list to say so.
static int find_entry_row(const char *id, Entry *e, int *why) {
    int found = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; i < index_count; i++)
        if (!strcmp(index_entries[i].row.id, id)) { *e = index_entries[i]; found = 1; }   // its files stay the list's
    *why = view.index_ok ? MODLIB_WHY_NOT_LISTED : index_reason == MODLIB_WHY_OFFLINE ? MODLIB_WHY_OFFLINE : MODLIB_WHY_OTHER;
    plat_mutex_unlock(&lock);
    return found;
}

// MODLIB_JOB_UPDATE when mods/<id> holds a copy of the mod that comes (given; NULL: the list's), else MODLIB_JOB_INSTALL.
static int install_kind(const char *id, const ModLibRow *given) {
    char dir[4200];
    ModLibRow have;
    Scan s = {&have, 0, 1, 0};
    join(dir, sizeof dir, root(), id);
    scan_entry(id, plat_fs_kind(dir), 0, &s);
    if (!s.n) return MODLIB_JOB_INSTALL;   // nothing there, or nothing the game reads as a mod
    Entry e;
    int why;
    ModLibAsk q = {0};
    if (given) return other_mod(given, dir, &q) ? MODLIB_JOB_INSTALL : MODLIB_JOB_UPDATE;
    return find_entry_row(id, &e, &why) && other_mod(&e.row, dir, &q) ? MODLIB_JOB_INSTALL : MODLIB_JOB_UPDATE;
}

static void set_job(int kind) {
    plat_mutex_lock(&lock);
    job_kind = kind;
    if (kind) last_kind = MODLIB_JOB_NONE;
    plat_mutex_unlock(&lock);
}

// The SHA-256 of what an entry's files must be: whether a list read again lists other ones.
static void entry_files(const Entry *e, char out[65]) {
    Sha256 s;
    sha256_init(&s);
    sha256_update(&s, (const uint8_t *)e->url, strlen(e->url) + 1);
    sha256_update(&s, (const uint8_t *)e->sha256, strlen(e->sha256) + 1);
    sha256_update(&s, (const uint8_t *)e->zip_url, strlen(e->zip_url) + 1);
    sha256_update(&s, (const uint8_t *)e->zip_sha256, strlen(e->zip_sha256) + 1);
    for (int i = 0; i < e->nfiles; i++) {
        sha256_update(&s, (const uint8_t *)e->files[i].name, strlen(e->files[i].name) + 1);
        sha256_update(&s, (const uint8_t *)e->files[i].sha256, 65);
    }
    uint8_t d[32];
    sha256_final(&s, d);
    sha_text(d, out);
}

static int put_ask(const ModLibRow *r, const char *dir) {
    ModLibAsk q;
    if (!must_ask(r, dir, &q) || stop_asked) return 0;
    installed_message(r->id, 0, "%s%s", "", "", MODLIB_DONE_ASKED, MODLIB_WHY_NONE);
    plat_mutex_lock(&lock);
    ask = q;
    publish_locked();
    plat_mutex_unlock(&lock);
    rt_log("mod library: %s: asking before %s (%s) is replaced", r->id, q.old_name, q.old_author);
    return 1;
}

static const ModLibRow *given_row(const InstallSet *w, int i) { return w->given ? &w->given->rows[i] : NULL; }

static void staged_path(const char *id, char out[4200]) { snprintf(out, 4200, "%s/.install-%s", root(), id); }

// The library's thread is at mod i of the set.
static void set_at(int i) {
    const int kind = install_kind(set.id[i], given_row(&set, i));
    plat_mutex_lock(&lock);
    set.at = i;
    job_kind = kind;
    last_kind = MODLIB_JOB_NONE;
    if (strcmp(view.job, set.id[i])) view.done = view.total = 0;   // the same mod again, as it goes to its place: its figures stay
    memcpy(view.job, set.id[i], sizeof view.job);
    publish_locked();
    plat_mutex_unlock(&lock);
}

// Deletes what the set has downloaded.
static void set_drop(InstallSet *w) {
    for (int i = 0; i < w->n; i++) {
        char staged[4200];
        if (!w->files[i][0]) continue;
        staged_path(w->id[i], staged);
        rm_tree(staged);
        w->files[i][0] = 0;
    }
}

// The set ends as state with the outcome installed_message just left; canceled in the meantime it neither asks nor has failed.
static void set_end(int state) {
    mod_zip_stop = NULL;
    if (state != MODLIB_SET_ASKED && (!set.keep || state != MODLIB_SET_FAILED)) set_drop(&set);
    plat_mutex_lock(&lock);
    const int stopped = stop_asked && (state == MODLIB_SET_ASKED || state == MODLIB_SET_FAILED);
    if (stopped) state = MODLIB_SET_STOPPED, last_reason = MODLIB_WHY_STOPPED, ask.why = MODLIB_ASK_NONE;
    set.state = state;
    set.why = last_reason;
    memcpy(set.message, view.message, sizeof set.message);
    publish_locked();
    plat_mutex_unlock(&lock);
    if (stopped) set_drop(&set);
}

// Ends a set that was canceled at mod i; 0 when it wasn't.
static int set_stopped(int i, const Entry *e) {
    if (!stop_asked) return 0;
    rt_log("mod library: %s not installed: %s", set.id[i], MOD_FETCH_STOPPED);
    installed_message(set.id[i], 0, "%s was not installed: %s.", e->row.name, MOD_FETCH_STOPPED, MODLIB_DONE_FAILED, MODLIB_WHY_STOPPED);
    set_end(MODLIB_SET_STOPPED);
    return 1;
}

// Mod i of the set as the caller gave it, or in the list as it is now, into e; 0 when it can't be
// installed (said). again: the list was read a second time.
static int set_entry(int i, Entry *e, int again) {
    const char *id = set.id[i];
    int why;
    if (set.given) memset(e, 0, sizeof *e), e->row = set.given->rows[i], e->row.manual = 0, e->row.unmet[0] = 0;
    else if (!find_entry_row(id, e, &why)) {
        installed_message(id, 1, again ? "%s was not installed: it is no longer in the mod library.%s"
                                       : "%s is not in the mod library.%s", id, NULL, MODLIB_DONE_FAILED, why);
        return 0;
    }
    if (builtin_mods_ships(id))   // its folder is ours: the next start would put it back
        installed_message(id, 1, "%s comes with XCX Recomp and is not installed from the library.%s", e->row.name, NULL,
                          MODLIB_DONE_FAILED, MODLIB_WHY_OTHER);
    else if (e->row.manual)   // its own page has the download
        installed_message(id, 1, "%s is downloaded from its own page: %s", e->row.name, e->row.homepage, MODLIB_DONE_FAILED,
                          MODLIB_WHY_OTHER_SITE);
    else if (e->row.unmet[0])
        installed_message(id, 1, "%s was not installed: it needs a newer XCX Recomp, or another version of the game (%s).",
                          e->row.name, e->row.unmet, MODLIB_DONE_FAILED, MODLIB_WHY_NEEDS_GAME);
    else return 1;
    return 0;
}

// Downloads mod i, or lets the caller fill it in, into its .install- folder, checked, with its library.ini; NULL on
// success. tried: the files an earlier list had for it and which failed, "" none.
static const char *set_fetch(int i, const Entry *e, const char *tried) {
    char staged[4200], files[65];
    staged_path(set.id[i], staged);
    entry_files(e, files);
    if (set.files[i][0] && !strcmp(set.files[i], files) && plat_fs_kind(staged) == PLAT_FS_DIR) return NULL;   // from the last try
    set.files[i][0] = 0;
    if (!strcmp(files, tried))
        return fail(job_why, "its files are not the ones the mod library lists, and the list, read again, still says "
                             "the same; try again later");
    rm_tree(staged);
    plat_file_mkdir_p(staged);
    bytes_before = 0, bytes_all = e->row.size;
    const char *err = set.given ? fill_job(i, staged) : install_job(e, staged);
    if (!err && !write_library_ini(staged, &e->row, e->has_zip ? e->zip_sha256 : NULL)) err = fail(write_why(0), "its library.ini could not be written; is the disk full?");
    if (!err && !flush_tree(staged)) err = fail(write_why(0), "its files could not be written to the disk");
    if (err) rm_tree(staged);
    else memcpy(set.files[i], files, sizeof files);
    return err;
}

typedef struct { char old[4300]; int had, waits; } Placed;   // waits: runs now, so it changes at the next start (mod_journal.h)

// Mod i is in its place for good: its old copy goes or is kept, and it is in the lists it belongs in.
static void set_placed(int i, const Entry *e, const Placed *at) {
    const char *id = set.id[i];
    set.files[i][0] = 0;
    mark_back(id, 0);
    // in this order: while the old copy is there, cleanup looks at the lists again
    if (at->had && now_placed(id, 1)) settle(at->old, id, set.yes[i]);
    else if (at->had) rt_log("mod library: the lists of %s could not be written; the next start does it", id);
    mod_journal_placed(root(), id);
    rt_log("mod library: installed %s %s", id, e->row.version);
}

static int aside_left(const char *id);

// Renames every mod of the set to its place, or none: a rename that is refused undoes the ones before it. What can't be undone
// either is whole all the same, and the next start's cleanup does the rest.
static int set_place(const Entry *e, Placed *at) {
    int i = 0;
    for (; i < set.n; i++) {
        if (at[i].waits) continue;
        const char *id = set.id[i];
        char staged[4200], dir[4200];
        staged_path(id, staged);
        join(dir, sizeof dir, root(), id);
        set_at(i);
        snprintf(at[i].old, sizeof at[i].old, "%s/.%s-%s-%llu", root(), set.yes[i] ? "keep" : "was", id, (unsigned long long)stamp());
        at[i].had = exists(dir);
        const int moved = at[i].had ? rename_folder(dir, at[i].old, 0) : PLAT_FS_OK;
        if (moved != PLAT_FS_OK) {
            installed_message(id, 1, "%s could not be updated: the game may be reading its files. Turn it off, restart the game "
                                     "and update it then.%s", e[i].row.name, NULL, MODLIB_DONE_FAILED,
                              moved == PLAT_FS_BUSY ? MODLIB_WHY_IN_USE : write_why(0));
            break;
        }
        // a new script mod is named before it is there: a close of the game after the rename leaves nothing that would do it
        const int shown = at[i].had || !scripts_only(staged) || list_set("catalog.txt", id, 1, 1);
        if (!shown || rename_folder(staged, dir, 1) != PLAT_FS_OK) {
            // the copy goes back where it was; when that fails too, the next start does it (cleanup)
            const int back = !at[i].had || rename_folder(at[i].old, dir, 0) == PLAT_FS_OK;
            if (!at[i].had && !aside_left(id)) now_gone(id, 1);   // a copy that waits to go back is on or off by the lists
            installed_message(id, 1, back ? "%s could not be put in the mods folder.%s"
                                          : "%s could not be put in the mods folder; the copy you had comes back at the next start.%s",
                              e[i].row.name, NULL, MODLIB_DONE_FAILED, write_why(0));
            break;
        }
    }
    if (i == set.n) return 1;
    set.stays = 0;
    while (i--) {
        if (at[i].waits) continue;
        char staged[4200], dir[4200];
        staged_path(set.id[i], staged);
        join(dir, sizeof dir, root(), set.id[i]);
        // the new copy stays, as it is whole, when it can't be moved, or when XCX Setup read the folder meanwhile, took the update
        // for done and deleted the old one
        if ((at[i].had && !exists(at[i].old)) || rename_folder(dir, staged, 0) != PLAT_FS_OK) {
            rt_log("mod library: %s stays installed: its folder could not be moved back, or its old copy is gone", set.id[i]);
            set_placed(i, &e[i], &at[i]);
            set.stays++;
        } else if (!at[i].had) {
            if (!aside_left(set.id[i])) now_gone(set.id[i], 1);
        } else if (rename_folder(at[i].old, dir, 0) != PLAT_FS_OK)
            rt_log("mod library: the copy of %s comes back at the next start", set.id[i]);
    }
    files_changed();   // also when every folder is back: the mods may have been read while one was away or new
    changed();
    return 0;
}

// Whether a copy of the mod's files taken now would pull them from under this run.
static int runs(const char *id) { return !mod_boot_without_mods() && mod_journal_ran(id); }

static int is_on(const char *id) { return in_list("enabled.txt", id) || in_list("romfs-enabled.txt", id); }

// Whether the downloaded version of a mod isn't for co-op and this game is in a room: put in its place it would start there.
static int room_refuses_staged(const char *id) {
    char folder[80];
    snprintf(folder, sizeof folder, ".install-%s", id);
    return mod_room_keeps_out(folder);
}

// The mods of the set that run now, or whose new version can't come in now: their new versions wait for the next start, as one group. After the others are placed, so what they
// need is there whatever cuts this off. 0 when they can't: then they stay as they are.
static int set_wait(const Entry *e, const Placed *at) {
    static char staged[MODLIB_SET_MAX][4200];
    ModJournalItem item[MODLIB_SET_MAX];
    int n = 0, first = 0;
    for (int i = set.n; i--;)
        if (at[i].waits) staged_path(set.id[i], staged[n]), item[n] = (ModJournalItem){set.id[i], staged[n], set.yes[i]}, n++, first = i;
    if (!n) return 1;
    if (!mod_journal_put(root(), item, n)) {
        installed_message(set.id[first], 1, "%s could not be updated: its new version could not be put in the mods folder.%s", e[first].row.name,
                          NULL, MODLIB_DONE_FAILED, write_why(0));
        return 0;
    }
    for (int i = 0; i < set.n; i++)
        if (at[i].waits) set.files[i][0] = 0, rt_log("mod library: %s %s waits for the next start", set.id[i], e[i].row.version);
    return 1;
}

// Installs the set: asks about every folder first, then downloads everything, then places it, all or nothing.
static void install_set(void) {
    static Entry e[MODLIB_SET_MAX];   // their files stay the list's
    static Placed at[MODLIB_SET_MAX];
    char tried[65] = "";
    set_drop(&set_before);
    mod_zip_stop = &stop_asked;   // until set_end, or the first mod goes to its place
    for (int again = 0, i;; again++) {
        uint64_t need = 0;
        for (i = 0; i < set.n; i++) {
            set_at(i);
            if (!set_entry(i, &e[i], again)) return set_end(MODLIB_SET_FAILED);
            if (set_stopped(i, &e[i])) return;
            char dir[4200];
            join(dir, sizeof dir, root(), set.id[i]);
            if (!set.yes[i] && put_ask(&e[i].row, dir)) return set_end(MODLIB_SET_ASKED);   // before anything is downloaded
            if (!set.files[i][0]) need += e[i].row.size;
        }
        const int64_t left = plat_disk_free(root());
        const char *err = NULL;
        if (left >= 0 && (uint64_t)left < need) i = 0, err = fail(MODLIB_WHY_SPACE, "the disk doesn't have enough room for the download");
        for (i = err ? set.n - 1 : 0; !err && i < set.n; i++) {
            set_at(i);
            if (set_stopped(i, &e[i])) return;
            err = set_fetch(i, &e[i], tried);
            if (err) break;
        }
        if (!err) break;
        if (set_stopped(i, &e[i])) return;
        rt_log("mod library: %s not installed: %s", set.id[i], err);
        // the list is read once a run and the files are the library's of today: a list it has moved on from is read again, once
        if ((job_why == MODLIB_WHY_OFFLINE || job_why == MODLIB_WHY_CHECKSUM) && !again && !set.given) {
            entry_files(&e[i], tried);
            rt_log("mod library: reading the list again for %s", set.id[i]);
            if (load_index()) continue;
        }
        installed_message(set.id[i], 1, "%s was not installed: %s.", e[i].row.name, err, MODLIB_DONE_FAILED, job_why);
        return set_end(MODLIB_SET_FAILED);
    }
    for (int i = 0; i < set.n; i++) {   // a folder came, or changed, while it downloaded
        char dir[4200];
        join(dir, sizeof dir, root(), set.id[i]);
        if (!set.yes[i] && put_ask(&e[i].row, dir)) return set_end(MODLIB_SET_ASKED);
        if (set_stopped(i, &e[i])) return;
        at[i].waits = exists(dir) && (runs(set.id[i]) || (is_on(set.id[i]) && room_refuses_staged(set.id[i])));
        at[i].had = at[i].waits;
    }
    mod_zip_stop = NULL;
    if (!set_place(e, at)) return set_end(MODLIB_SET_FAILED);
    int placed = 0;
    for (int i = 0; i < set.n; i++)
        if (!at[i].waits) set_placed(i, &e[i], &at[i]), placed++;
    if (!set_wait(e, at)) {
        set.stays = placed;
        if (placed) files_changed(), changed();
        return set_end(MODLIB_SET_FAILED);
    }
    files_changed();   // an updated mod that is on: its new files
    changed();
    const int last = set.n - 1;   // the mod that was asked for
    installed_message(set.id[last], 0, at[last].waits ? "%s is updated at the next start of the game.%s"
                      : at[last].had ? "Updated %s.%s" : "Installed %s. Turn it on below.%s", e[last].row.name, NULL,
                      at[last].had ? MODLIB_DONE_UPDATED : MODLIB_DONE_INSTALLED, MODLIB_WHY_NONE);
    set_end(MODLIB_SET_DONE);
}

// set becomes set_before, for another one; what the caller gave for the one before that is done with. want: the one that
// comes, which may be set again after its question.
static void let_go_for(const InstallSet *want) {
    if (set_before.given != set.given && (!want || set_before.given != want->given)) free(set_before.given);
    set_before = set;
}
static void let_go(void) { let_go_for(NULL); }

// One mod, on the library's own thread; yes: the player said Replace.
static void install(const char *id, int yes) {
    plat_mutex_lock(&lock);
    let_go();
    memset(&set, 0, sizeof set);
    stop_asked = 0;
    set.n = 1, set.state = MODLIB_SET_RUNNING;
    set.yes[0] = (unsigned char)yes;
    snprintf(set.id[0], sizeof set.id[0], "%s", id);
    plat_mutex_unlock(&lock);
    install_set();
}

// What installs and removals that were interrupted left in mods/ (the names above).
typedef struct { char name[160]; int timed; uint64_t ms; int dir; } Leftover;   // timed: ms is in the name
typedef struct { Leftover *at; int n, cap; } Leftovers;

static int leftover_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Leftovers *l = ctx;
    if (strncmp(name, ".was-", 5) && strncmp(name, ".keep-", 6) && strncmp(name, ".gone-", 6) && strncmp(name, ".del-", 5) &&
        strncmp(name, ".old-", 5) && strncmp(name, ".install-", 9)) return 1;
    if (strlen(name) >= sizeof l->at->name) return 1;
    if (l->n == l->cap) {
        const int cap = l->cap ? 2 * l->cap : 16;
        Leftover *at = realloc(l->at, (size_t)cap * sizeof *at);
        if (!at) return 0;
        l->at = at, l->cap = cap;
    }
    Leftover *e = &l->at[l->n++];
    snprintf(e->name, sizeof e->name, "%s", name);
    // a time has 5 digits at least, but .old-<id> is in doubt with any (cleanup_old)
    const char *id = strchr(name + 1, '-') + 1, *cut = strrchr(id, '-');
    const size_t digits = cut ? strspn(cut + 1, "0123456789") : 0;
    e->timed = digits && !cut[1 + digits] && (digits > 4 || name[1] == 'o');
    e->ms = e->timed ? strtoull(cut + 1, NULL, 10) : 0;
    e->dir = kind == PLAT_FS_DIR;
    return 1;
}

static int newest_first(const void *a, const void *b) {
    const uint64_t x = ((const Leftover *)a)->ms, y = ((const Leftover *)b)->ms;
    return x < y ? 1 : x > y ? -1 : strcmp(((const Leftover *)a)->name, ((const Leftover *)b)->name);
}

// The id in a leftover's name; 0 when there is none.
static int leftover_id(const Leftover *e, char id[160]) {
    snprintf(id, 160, "%s", strchr(e->name + 1, '-') + 1);
    if (e->timed) *strrchr(id, '-') = 0;
    return valid_id(id);
}

// Puts a copy back in its place; wait: rename_folder's.
static void put_back(const char *path, const char *dir, const char *id, int wait) {
    if ((wait ? rename_folder(path, dir, 1) : plat_fs_rename(path, dir, 1)) == PLAT_FS_OK)
        rt_log("mod library: %s is back: its update was interrupted", id);
    else return;
    if (wait) files_changed(), changed();   // the game runs already, and has read the mods without it
}

static int gone_since(const Leftovers *l, const char *id, uint64_t ms) {
    char of[160];
    for (int i = 0; i < l->n; i++)
        if (l->at[i].name[1] == 'g' && l->at[i].ms >= ms && leftover_id(&l->at[i], of) && !strcmp(of, id)) return 1;
    return 0;
}

// A copy that could go back to mods/<id> with the mod not there: an update's, or an older version's .old- in either reading
// (cleanup_old).
static int copy_of(const Leftover *e, const char *id) {
    char of[160];
    if (e->name[1] == 'o' && !strcmp(strchr(e->name + 1, '-') + 1, id)) return 1;
    return (e->name[1] == 'w' || e->name[1] == 'k' || e->name[1] == 'o') && leftover_id(e, of) && !strcmp(of, id);
}

// Whether a newer copy than the ith is still there, as it could not be moved: nothing older goes back in its place.
static int newer_held(const Leftovers *l, int i, const char *id) {
    char path[4400];
    // .old-<id> is of that id for sure, also when the id ends in digits, .old-<id>-<digits> maybe not
    const int plain = l->at[i].name[1] == 'o' && !strcmp(strchr(l->at[i].name + 1, '-') + 1, id);
    while (i--) {
        const Leftover *e = &l->at[i];
        join(path, sizeof path, root(), e->name);
        if (e->timed && !(plain && e->name[1] == 'o') && copy_of(e, id) && exists(path)) return 1;
    }
    return 0;
}

// Whether XCX Setup installed a mod under this id (mods/library.json).
static int setup_has(const char *id) {
    char path[4200];
    uint64_t size;
    join(path, sizeof path, root(), "library.json");
    char *text = (char *)plat_file_read(path, &size);
    const int has = text && json_at(text, text + size, id) != NULL;
    free(text);
    return has;
}

// .old-, of older versions. The game named the copy .old-<id>-<ms since the PC started>: an update's, whole, or a removal's, maybe
// half deleted. A removal took the mod off the lists before it moved the folder, so of a mod still on it is an update's. XCX Setup
// wrote .old-<id>, an update's, and an id may end in digits, so <x>-<digits> has two readings. The copy goes back where one of
// them names a mod that is on and missing, the whole name first; <x>-<digits> also when XCX Setup has it recorded, and
// <x> only when there is no .old-<x>, which is its copy then. Any other is kept, as nobody can tell whose it is.
static void cleanup_old(const Leftovers *l, int i, const char *path, int back) {
    const Leftover *e = &l->at[i];
    char id[160], dir[4200];
    const char *whole = strchr(e->name + 1, '-') + 1;
    const int cut_ok = leftover_id(e, id), whole_ok = valid_id(whole);
    join(dir, sizeof dir, root(), whole);
    // on after a removal: it was installed again since, as a removal leaves no list with the mod in it
    if (whole_ok && !exists(dir) && (is_on(whole) || (e->timed && setup_has(whole) && !gone_since(l, whole, 0)))) {
        if (!newer_held(l, i, whole)) put_back(path, dir, whole, !back);
        return;
    }
    if (!e->timed && whole_ok && exists(dir)) {   // the update was done
        if (!back) discard(path, whole);
        return;
    }
    char own[4400], name[170];
    join(dir, sizeof dir, root(), id);
    snprintf(name, sizeof name, ".old-%s", id);
    join(own, sizeof own, root(), name);
    if (e->timed && cut_ok && !exists(dir) && is_on(id) && !exists(own)) {
        if (!newer_held(l, i, id)) put_back(path, dir, id, !back);
    } else if (!back && (cut_ok || whole_ok)) keep_folder(path, cut_ok ? id : whole, 1);
}

// Whether id has one.
static int aside_left(const char *id) {
    Leftovers l = {0};
    int left = 0;
    plat_fs_list(root(), leftover_entry, &l);
    for (int i = 0; i < l.n; i++)
        left |= copy_of(&l.at[i], id);
    free(l.at);
    return left;
}

// back: only what the mods need before they are read, at the start of the game and without waiting: a copy that goes back to its
// place, and the lists. The rest can wait for the library. The second player's copy of the game (coop_couch.h) has the same mods
// folder, where the first game may be installing something: it leaves all of it alone.
static void cleanup(int back) {
    if (!root() || coop_couch_guest()) return;
    Leftovers l = {0};
    char path[4400], dir[4200], id[160];
    plat_fs_list(root(), leftover_entry, &l);
    if (l.n) qsort(l.at, (size_t)l.n, sizeof *l.at, newest_first);   // the newest copy is the one that goes back
    for (int i = 0; i < l.n; i++) {
        const Leftover *e = &l.at[i];
        const int was = e->name[1] == 'w', keep = e->name[1] == 'k';
        if (!was && !keep && e->name[1] != 'o') continue;
        join(path, sizeof path, root(), e->name);
        if (!was && !keep) {
            cleanup_old(&l, i, path, back);
            continue;
        }
        if (!leftover_id(e, id) || !e->timed) continue;
        join(dir, sizeof dir, root(), id);
        const int there = exists(dir);
        if (there && !now_placed(id, !back)) continue;   // the game may have ended before the lists were written
        if (!there && !gone_since(&l, id, e->ms)) {
            if (!newer_held(&l, i, id)) put_back(path, dir, id, !back);
            continue;
        }
        if (back) continue;
        if (there) settle(path, id, keep);
        else settle_gone(path, id, keep);
    }
    for (int i = 0; i < l.n; i++) {   // then the ones that never go back
        const Leftover *e = &l.at[i];
        if (e->name[1] != 'i' && e->name[1] != 'g' && e->name[1] != 'd') continue;
        join(path, sizeof path, root(), e->name);
        const size_t len = strlen(e->name);   // .install-<id>.zip: a download beside its folder
        if (!e->dir) {
            if (!back && len > 4 && !strcmp(e->name + len - 4, ".zip")) rm_tree(path);
            continue;
        }
        if (e->name[1] == 'd') {
            if (!back) rm_tree(path);
            continue;
        }
        const int gone = e->name[1] == 'g';
        if (gone) {
            if (!leftover_id(e, id)) id[0] = 0;
        } else snprintf(id, sizeof id, "%s", e->name + 9);   // no time in this one
        join(dir, sizeof dir, root(), id);
        const int left = valid_id(id) && aside_left(id);
        if (valid_id(id) && !exists(dir) && !left && !now_gone(id, !back)) continue;   // it stays, to say so
        if (!back && !(gone && left)) rm_tree(path);
    }
    free(l.at);
}

void modlib_put_back(void) { cleanup(1); }

static void remove_job(const char *id) {
    char dir[4200], old[4300];
    join(dir, sizeof dir, root(), id);
    if (plat_fs_kind(dir) != PLAT_FS_DIR) {
        set_message(1, "%s is not installed.%s", id, NULL);
        set_last(id, MODLIB_DONE_FAILED, MODLIB_WHY_OTHER);
        return;
    }
    // off first, so the game stops reading it. A close of the game before the rename leaves the mod whole and
    // off, or between the first two lists a mod.json's script on without its data
    static const char *const lists[] = {"romfs-enabled.txt", "enabled.txt", "catalog.txt"};
    char *was[3] = {0}, path[4200];
    uint64_t size[3];
    int off = 1, moved = PLAT_FS_OK;
    for (int i = 0; i < 3 && off; i++) {
        join(path, sizeof path, root(), lists[i]);
        if (listed(lists[i], id) == 1) was[i] = (char *)plat_file_read(path, &size[i]);
        off = list_set(lists[i], id, 0, 1);
    }
    const int why = off ? MODLIB_WHY_NONE : write_why(0);
    if (off) {
        files_changed();
        changed();
        // renamed first, so a file the game still has open cannot keep a half-deleted mod under its own name
        snprintf(old, sizeof old, "%s/.gone-%s-%llu", root(), id, (unsigned long long)stamp());
        moved = rename_folder(dir, old, 0);
        if (moved == PLAT_FS_OK) romfs_mods_unmake(id, old);   // what the game made for it goes too: its mod.json there says what that is
    }
    const int stays = !off || moved != PLAT_FS_OK;
    for (int i = 0; i < 3; i++) {
        join(path, sizeof path, root(), lists[i]);
        // on or off as it was, in its place in the order
        int back = !stays || !was[i] || listed(lists[i], id) != 0;
        for (int k = 0; !back && !(back = plat_file_write_atomic(path, was[i], (size_t)size[i])) && k < 10; k++) plat_sleep_ms(25);
        if (!back) rt_log("mod library: %s could not be written again: %s is off", lists[i], id);
        free(was[i]);
    }
    if (stays) {
        files_changed();
        changed();
        set_message(1, off ? "%s could not be removed: the game may still be reading it. Turn it off, restart the game "
                             "and remove it then.%s"
                           : "%s could not be removed: a list of mods could not be written (the log says why).%s", id, NULL);
        set_last(id, MODLIB_DONE_FAILED, !off ? why : moved == PLAT_FS_BUSY ? MODLIB_WHY_IN_USE : write_why(0));
        return;
    }
    // Only now: a mod that could not be removed keeps its version before and what waits for it. When this can't be done, or the game ends
    // here, the next start drops what waits: it is for the copy that is gone.
    if (!mod_journal_forget(root(), id)) rt_log("mod library: what waits for %s could not be cleared yet", id);
    Leftovers l = {0};   // an older copy of it that could not be moved then
    plat_fs_list(root(), leftover_entry, &l);
    if (l.n) qsort(l.at, (size_t)l.n, sizeof *l.at, newest_first);
    for (int i = 0; i < l.n; i++) {
        const Leftover *e = &l.at[i];
        if (!copy_of(e, id)) continue;
        join(path, sizeof path, root(), e->name);
        if (e->name[1] == 'o') cleanup_old(&l, i, path, 0);   // another mod's, going by the whole name, may go back
        else settle_gone(path, id, e->name[1] == 'k');
    }
    free(l.at);
    if (!aside_left(id)) rm_tree(old);   // what the game still holds open stays until the next cleanup
    char name[96];
    snprintf(name, sizeof name, "%s", id);
    plat_mutex_lock(&lock);
    for (int i = 0; i < view.count; i++)
        if (!strcmp(view.rows[i].id, id) && view.rows[i].name[0]) snprintf(name, sizeof name, "%s", view.rows[i].name);
    plat_mutex_unlock(&lock);
    set_message(0, "Removed %s.%s", name, NULL);
    set_last(id, MODLIB_DONE_REMOVED, MODLIB_WHY_NONE);
    rt_log("mod library: removed %s", id);
}

static void clear_ask(void) {
    plat_mutex_lock(&lock);
    ask.why = MODLIB_ASK_NONE;
    publish_locked();
    plat_mutex_unlock(&lock);
}

// The player said Cancel: the folder stays, and nothing failed but the install.
static void leave(const ModLibAsk *q) {
    clear_ask();
    set_message(0, "%s was left as it is.%s", q->old_name[0] ? q->old_name : q->id, NULL);
    set_last(q->id, MODLIB_DONE_FAILED, q->why == MODLIB_ASK_OTHER ? MODLIB_WHY_SAME_ID : MODLIB_WHY_KEPT_YOURS);
}

// The version before takes the mod's place, now or at the next start.
static void back_job(const char *id) {
    char dir[4200], name[96], source[200];
    join(dir, sizeof dir, root(), id);
    snprintf(name, sizeof name, "%s", id);
    plat_mutex_lock(&lock);
    for (int i = 0; i < view.count; i++)
        if (!strcmp(view.rows[i].id, id) && view.rows[i].name[0]) memcpy(name, view.rows[i].name, sizeof name);
    plat_mutex_unlock(&lock);
    char before[80];
    snprintf(before, sizeof before, ".versions/%s", id);
    const int waits = runs(id) || (is_on(id) && mod_room_keeps_out(before));   // looked at before it moves
    const ModJournalItem item = {id, NULL, copy_why(dir, source) != MODLIB_ASK_NONE};
    if (!mod_journal_put(root(), &item, 1))
        return installed_message(id, 1, "%s could not go back: the version before could not be moved.%s", name, NULL, MODLIB_DONE_FAILED, write_why(0));
    if (waits) {
        rt_log("mod library: %s goes back to the version before at the next start", id);
        return installed_message(id, 0, "%s goes back to the version before at the next start of the game.%s", name, NULL, MODLIB_DONE_UPDATED, MODLIB_WHY_NONE);
    }
    int back = mod_journal_swap(root(), id, modlib_placed);   // again for a moment: one that is refused is undone and still waits
    for (int i = 0; i < 20 && !back && !mod_journal_damaged(id); i++) plat_sleep_ms(5), back = mod_journal_swap(root(), id, modlib_placed);
    if (!back) {
        files_changed();   // the mods may have been read while a refused try had the folder away
        changed();
        if (mod_journal_damaged(id))
            return installed_message(id, 1, "%s could not go back: the version before was damaged. The one you have stays.%s", name, NULL, MODLIB_DONE_FAILED, MODLIB_WHY_OTHER);
        mod_journal_drop(root(), id);
        return installed_message(id, 1, "%s could not go back: the game may be reading its files.%s", name, NULL, MODLIB_DONE_FAILED, MODLIB_WHY_IN_USE);
    }
    files_changed();
    changed();
    installed_message(id, 0, "%s is back at the version before.%s", name, NULL, MODLIB_DONE_UPDATED, MODLIB_WHY_NONE);
}

static int set_enabled_now(const char *id, int on);

static void run_script(const char *script) {
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", script);
    for (char *step = buf, *next; step && *step; step = next) {
        next = strchr(step, ';');
        if (next) *next++ = 0;
        char verb[16] = "", id[65] = "";
        if (sscanf(step, " %15s %64s", verb, id) != 2 || !valid_id(id)) continue;
        if (!strcmp(verb, "install")) set_job(install_kind(id, NULL)), install(id, 0);
        else if (!strcmp(verb, "replace") || !strcmp(verb, "cancel")) {
            ModLibAsk q;
            if (!modlib_ask(&q) || strcmp(q.id, id)) continue;
            if (verb[0] == 'c') leave(&q), set_drop(&set);
            else clear_ask(), set_job(install_kind(id, NULL)), install(id, 1);
        }
        else if (!strcmp(verb, "remove")) set_job(MODLIB_JOB_REMOVE), remove_job(id);
        else if (!strcmp(verb, "back")) set_job(MODLIB_JOB_UPDATE), back_job(id);
        else if (!strcmp(verb, "unwait")) mod_journal_drop(root(), id);
        else if (!strcmp(verb, "on") || !strcmp(verb, "off")) {
            rescan();
            set_enabled_now(id, verb[1] == 'n');
            set_message(0, "%s %s", verb, id);
        } else continue;
        set_job(MODLIB_JOB_NONE);
        rescan();
        plat_mutex_lock(&lock);
        rt_log("mod library script: %s %s -> %s", verb, id, view.message);
        plat_mutex_unlock(&lock);
    }
}

static void cleanup_once(void) {   // once a run, before the first download
    static int cleaned;
    if (!cleaned++) cleanup(0);
}

static void job_thread(void *arg) {
    Job job = *(Job *)arg;
    free(arg);
    for (int quiet = 1; quiet;) {
        plat_mutex_lock(&lock);
        quiet = quiet_on;
        plat_mutex_unlock(&lock);
        if (quiet) plat_sleep_ms(2);
    }
    if (job.type == JOB_INDEX) {
        cleanup_once();
        normalise();
        rescan();
        load_index();
        static int scripted;
        const char *script = getenv("XCX_MODLIB_SCRIPT");
        if (script && !scripted++) {
            rescan();
            run_script(script);
        }
    } else if (job.type == JOB_INSTALL) {
        install_set();
    } else if (job.type == JOB_DROP) {
        set_drop(&set);
    } else if (job.type == JOB_BACK) {
        back_job(job.id);
    } else if (job.type == JOB_UNWAIT) {
        char dir[4200];
        snprintf(dir, sizeof dir, "%s/.queue/ready/%s", root(), job.id);
        const int update = exists(dir);
        if (mod_journal_drop(root(), job.id)) {
            if (update) mark_back(job.id, 1);   // "Stay on ...": the next look must not bring it again
        } else rt_log("mod library: what %s waits for could not be called off", job.id);
    } else if (job.type == JOB_REMOVE_GROUP) {   // every installed part of an entry, one after the other
        static char ids[MODLIB_ROWS][65];
        int n = 0;
        plat_mutex_lock(&lock);
        for (int i = 0; i < view.count; i++)
            if (view.rows[i].installed && !view.rows[i].builtin && !strcmp(view.rows[i].group, job.id))
                snprintf(ids[n++], sizeof ids[0], "%s", view.rows[i].id);
        plat_mutex_unlock(&lock);
        int failed = 0;   // the first part's MODLIB_WHY_* that could not go
        for (int i = 0; i < n; i++) {
            remove_job(ids[i]);
            plat_mutex_lock(&lock);
            if (!failed && last_outcome == MODLIB_DONE_FAILED) failed = last_reason;
            plat_mutex_unlock(&lock);
        }
        set_last(job.id, failed ? MODLIB_DONE_FAILED : MODLIB_DONE_REMOVED, failed);
    } else {
        remove_job(job.id);
    }
    rescan();
    plat_mutex_lock(&lock);
    busy = 0;
    job_kind = MODLIB_JOB_NONE;
    view.state = MODLIB_IDLE;
    view.job[0] = 0;
    view.done = view.total = 0;
    publish_locked();
    plat_mutex_unlock(&lock);
}

// want: JOB_INSTALL's set. 1 when the job started; 0 when the library is busy or has no folder.
static int next_waits(RomfsModsWait *out, int cap, uint64_t *stamp);
static int start(int type, const char *id, const InstallSet *want) {
    if (!root()) return 0;
    // read before the lock: it looks into the folder
    const int quiet = type == JOB_INDEX || type == JOB_DROP || type == JOB_UNWAIT;   // no job of a mod: the last one's outcome stays
    const int kind = quiet ? MODLIB_JOB_NONE : type == JOB_INSTALL ? install_kind(want->id[0], given_row(want, 0))
                     : type == JOB_BACK ? MODLIB_JOB_UPDATE : MODLIB_JOB_REMOVE;
    plat_mutex_lock(&lock);
    if (busy) { plat_mutex_unlock(&lock); return 0; }
    Job *job = calloc(1, sizeof *job);
    if (!job) { plat_mutex_unlock(&lock); return 0; }
    job->type = type;
    if (!quiet) ask.why = MODLIB_ASK_NONE;   // answered, or passed over for another job
    if (type == JOB_INSTALL) {
        id = want->id[0];
        let_go_for(want);
        set = *want;
        set.stays = 0;
        for (int i = 0; i < set.n; i++)   // another try: what was downloaded for the last one counts
            for (int k = 0; k < set_before.n && set.given == set_before.given; k++)
                if (!strcmp(set.id[i], set_before.id[k])) {
                    memcpy(set.files[i], set_before.files[k], sizeof set.files[i]);
                    set_before.files[k][0] = 0;
                }
        set.state = MODLIB_SET_RUNNING;
        stop_asked = 0;   // here, under the lock: a Cancel from now on is this install's
    } else if (!quiet && set.state == MODLIB_SET_ASKED) set.state = MODLIB_SET_FAILED;   // its question is gone
    snprintf(job->id, sizeof job->id, "%s", id ? id : "");
    busy = 1;
    quiet_stop = 1;
    if (!started) romfs_mods_next_waits(next_waits);
    started = 1;
    job_kind = kind;
    view.state = type == JOB_INDEX ? MODLIB_LOADING : MODLIB_WORKING;
    snprintf(view.job, sizeof view.job, "%s", job->id);
    view.done = view.total = 0;
    if (!quiet) view.message[0] = 0, last_reason = MODLIB_WHY_NONE, last_kind = MODLIB_JOB_NONE;
    publish_locked();
    plat_mutex_unlock(&lock);
    if (plat_thread_spawn(job_thread, job, "mod library", 0)) return 1;
    free(job);
    plat_mutex_lock(&lock);
    busy = 0;
    job_kind = MODLIB_JOB_NONE;
    view.state = MODLIB_IDLE;
    publish_locked();
    if (type == JOB_INSTALL) set.state = MODLIB_SET_FAILED, set.why = MODLIB_WHY_OTHER, set.given = NULL;   // the caller's again
    plat_mutex_unlock(&lock);
    return 0;
}

// ---- quiet: updates by themselves (mod_auto_update.c), on that file's thread, between modlib_quiet_begin and _end

int modlib_quiet_begin(int (*may)(void)) {
    if (!root()) return 0;
    plat_mutex_lock(&lock);
    const int ok = !busy && !quiet_on && ask.why == MODLIB_ASK_NONE;   // a question the player has open stays as it was asked
    if (ok) quiet_on = on_quiet = 1, quiet_stop = 0, quiet_may = may, mod_zip_stop = &quiet_stop;
    plat_mutex_unlock(&lock);
    return ok;
}
void modlib_quiet_end(void) {
    plat_mutex_lock(&lock);
    quiet_on = on_quiet = 0, mod_zip_stop = NULL;
    plat_mutex_unlock(&lock);
}
int modlib_quiet_stopped(void) {
    if (!quiet_stop && quiet_may && !quiet_may()) quiet_stop = 1;
    return quiet_stop;
}

// Where a new version is put together. No id has a ~, so it is nobody else's folder; what a killed game leaves of it goes with the next look
// or cleanup.
#define QUIET ".install-~"
static void quiet_path(const char *id, char out[4200]) { snprintf(out, 4200, "%s/" QUIET "%s", root(), id); }
static int quiet_leftover(const char *name, int kind, uint64_t size, void *ctx) {
    (void)kind, (void)size, (void)ctx;
    char path[4400];
    join(path, sizeof path, root(), name);
    if (!strncmp(name, QUIET, strlen(QUIET)) && name[strlen(QUIET)]) rm_tree(path);
    return 1;
}

const char *modlib_quiet_look(int *any) {
    char probe[4200];
    plat_fs_list(root(), quiet_leftover, NULL);   // not cleanup: that may put a mod back, which changes the game that is running
    rescan();
    *any = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; i < view.count; i++) *any |= view.rows[i].installed && !view.rows[i].builtin;
    const int read = view.index_ok;
    plat_mutex_unlock(&lock);
    if (!*any) return NULL;
    quiet_path("", probe);
    plat_file_mkdir_p(probe);
    if (plat_fs_kind(probe) != PLAT_FS_DIR) return "the mods folder can't be written to";
    plat_fs_rmdir(probe);
    if (!read && !load_index())
        return quiet_reason == MODLIB_WHY_OFFLINE ? "the library could not be reached" : quiet_reason == MODLIB_WHY_LIST_TOO_NEW
                   ? "the library's list is for a newer XCX Recomp" : "the library's list could not be read";
    rescan();
    return NULL;
}

int modlib_quiet_rows(ModLibRow **out) {
    plat_mutex_lock(&lock);
    const int n = view.count;
    if ((*out = malloc(((size_t)n + 1) * sizeof **out))) memcpy(*out, view.rows, (size_t)n * sizeof **out);
    plat_mutex_unlock(&lock);
    return *out ? n : 0;
}

const char *modlib_quiet_refuses(const char *id) {
    Entry e;
    int why;
    char dir[4200];
    ModLibAsk q;
    if (!find_entry_row(id, &e, &why)) return "the library doesn't list it any more";
    if (builtin_mods_ships(id)) return "it comes with XCX Recomp";
    if (e.row.manual) return "it is downloaded from its own page";
    if (e.row.unmet[0]) return "it needs a newer XCX Recomp";
    char stays[MODLIB_VERSION], now[MODLIB_VERSION];
    version_of(".", id, now);
    if ((went_back(id, stays) > 0 && !strcmp(stays, now)) || kept_newer(id, 0, 0)) return "the mod went back to this version, or was to stay on it";
    join(dir, sizeof dir, root(), id);
    return must_ask(&e.row, dir, &q) ? "its files were changed or put there by hand" : NULL;
}

int modlib_quiet_files(const char *id, char out[65]) {
    Entry e;
    int why;
    if (!find_entry_row(id, &e, &why)) return 0;
    entry_files(&e, out);
    return 1;
}

const char *modlib_quiet_fetch(const char *id, char dir[4200]) {
    Entry e;
    int why;
    quiet_path(id, dir);
    if (!find_entry_row(id, &e, &why)) return "the library doesn't list it any more";
    char stays[MODLIB_VERSION];
    if (went_back(id, stays) < 0) return WENT_BACK " can't be read";
    if (!quiet_room(2 * e.row.size)) return NO_ROOM;   // the archive and about what is in it; install_job knows more once it is here
    rm_tree(dir);
    plat_file_mkdir_p(dir);
    const char *err = install_job(&e, dir);
    if (!err && !write_library_ini(dir, &e.row, e.has_zip ? e.zip_sha256 : NULL)) err = "its library.ini could not be written";
    if (!err && !flush_tree(dir)) err = "its files could not be written to the disk";
    if (err) rm_tree(dir);
    return err;
}

int modlib_quiet_compare(const char *id, void (*see)(const char *rel, int before, int after, void *ctx), void *ctx) {
    char dir[4200], next[4200];
    join(dir, sizeof dir, root(), id);
    quiet_path(id, next);
    Copy *a = copy_read(dir), *b = copy_read(next);
    const int ok = a && b && !a->bad && !b->bad;
    for (int i = 0, k = 0; ok && (i < a->n || k < b->n);) {
        const int c = i == a->n ? 1 : k == b->n ? -1 : strcmp(a->at[i].rel, b->at[k].rel);
        if (c || strcmp(a->at[i].sha, b->at[k].sha)) see(c > 0 ? b->at[k].rel : a->at[i].rel, c <= 0, c >= 0, ctx);
        i += c <= 0, k += c >= 0;
    }
    copy_free(a), copy_free(b);
    return ok;
}

int modlib_quiet_on(ModLibRow *row, int n) {
    for (int k = 0; k < 2; k++) {
        char path[4200];
        uint64_t size;
        int bad, count;
        join(path, sizeof path, root(), k ? "romfs-enabled.txt" : "enabled.txt");
        free(romfs_mods_list_text(path, &size, &bad));
        ListIds *ids = bad ? NULL : list_ids(k ? "romfs-enabled.txt" : "enabled.txt", &count);
        if (!ids) return 0;
        for (int i = 0; i < n; i++) {
            if ((!strcmp(row[i].kind, "romfs")) != k) continue;
            row[i].enabled = 0;
            for (int l = 0; l < count && !row[i].enabled; l++) row[i].enabled = !strcmp((*ids)[l], row[i].id);
        }
        free(ids);
    }
    return 1;
}

int modlib_quiet_wait(const char (*ids)[65], int n) {
    char (*staged)[4200] = malloc((size_t)n * sizeof *staged);
    ModJournalItem item[MODLIB_SET_MAX];
    int ok = staged && n <= MODLIB_SET_MAX;
    for (int i = 0; ok && i < n; i++) {
        quiet_path(ids[i], staged[i]);
        item[i] = (ModJournalItem){ids[i], staged[i], 0};
        ok = !modlib_quiet_refuses(ids[i]);   // changed while it downloaded
    }
    ok = ok && !modlib_quiet_stopped() && mod_journal_put(root(), item, n);
    free(staged);
    if (ok) rescan();
    return ok;
}

void modlib_quiet_unwait(const char *id) {
    if (!mod_journal_drop(root(), id)) rt_log("mod library: what %s waits for could not be called off", id);
    rescan();
}

void modlib_quiet_drop(const char *id) {
    char dir[4200];
    quiet_path(id, dir);
    rm_tree(dir);
}

// What waits for the next start, for the look ahead at its data tables (romfs_mods.h, romfs_mods_next_waits).
static int next_waits(RomfsModsWait *out, int cap, uint64_t *stamp) {
    if (!root()) return 0;
    if (stamp) {   // the journal is written anew with each change
        char path[4300];
        int64_t v[2] = {0, 0};
        join(path, sizeof path, root(), ".queue/journal.txt");
        plat_file_stat(path, &v[0], &v[1]);
        *stamp = (uint64_t)v[1] * 31u + (uint64_t)v[0];
    }
    ModJournalLine *line = out && cap ? malloc(MOD_JOURNAL_MAX * sizeof *line) : NULL;
    const int n = line ? mod_journal_lines(root(), line, cap < MOD_JOURNAL_MAX ? cap : MOD_JOURNAL_MAX) : 0;
    for (int i = 0; i < n; i++) {
        snprintf(out[i].id, sizeof out[i].id, "%s", line[i].id);
        snprintf(out[i].folder, sizeof out[i].folder, "%s/%s", line[i].back ? ".queue/back" : ".queue/ready", line[i].id);
        // which copy of it waits: its library.ini's time, as one update may replace another that waited
        char path[4400];
        int64_t v[2] = {0, 0};
        snprintf(path, sizeof path, "%s/%s/library.ini", root(), out[i].folder);
        plat_file_stat(path, &v[0], &v[1]);
        out[i].mark = (uint64_t)v[1] * 31u + (uint64_t)v[0];
    }
    free(line);
    return n;
}

void modlib_snapshot(ModLibView *v) {
    if (!__atomic_load_n(&started, __ATOMIC_RELAXED)) start(JOB_INDEX, NULL, NULL);
    // the rows in use only, and only after a change: a full list is about 3.4 MB, and the Mods tab asks every frame
    const size_t at = offsetof(ModLibView, rows), past = at + sizeof view.rows;
    plat_mutex_lock(&lock);
    if (v->generation == view.generation) {
        plat_mutex_unlock(&lock);
        return;
    }
    memcpy(v, &view, at);
    memcpy(v->rows, view.rows, (size_t)view.count * sizeof *view.rows);
    memcpy((char *)v + past, (const char *)&view + past, sizeof view - past);
    plat_mutex_unlock(&lock);
}

int modlib_notes(ModLibNote *out, int *n, uint64_t *generation) {
    if (!__atomic_load_n(&started, __ATOMIC_RELAXED)) start(JOB_INDEX, NULL, NULL);
    plat_mutex_lock(&lock);
    const int changed = view.generation != *generation;
    if (changed) *generation = view.generation, *n = view.nnotes, memcpy(out, view.notes, (size_t)view.nnotes * sizeof *out);
    plat_mutex_unlock(&lock);
    return changed;
}

void modlib_refresh(void) { start(JOB_INDEX, NULL, NULL); }

void modlib_status(ModLibStatus *s) {
    if (!__atomic_load_n(&started, __ATOMIC_RELAXED)) start(JOB_INDEX, NULL, NULL);
    plat_mutex_lock(&lock);
    s->state = view.state;
    memcpy(s->job, view.job, sizeof s->job);
    s->done = view.done, s->total = view.total;
    s->index_ok = view.index_ok;
    memcpy(s->last_id, last_id, sizeof s->last_id);
    s->last_outcome = last_outcome;
    s->job_kind = job_kind;
    s->last_kind = last_kind;
    s->last_reason = last_reason;
    s->index_reason = index_reason;
    memcpy(s->last_message, view.message, sizeof s->last_message);
    s->generation = view.generation;
    plat_mutex_unlock(&lock);
}

void modlib_authors(ModLibAuthors *out) {
    plat_mutex_lock(&lock);
    uint64_t now = plat_now_ms();
    int go = !authors_running && authors_view.state != 1 &&
             (!authors_tried_ms || now - authors_tried_ms >= AUTHORS_RETRY_MS);
    if (go) {
        authors_running = 1;
        authors_tried_ms = now ? now : 1;
        authors_view.state = 0;
        authors_view.generation++;
    }
    if (out->generation != authors_view.generation) *out = authors_view;
    plat_mutex_unlock(&lock);
    if (go && !plat_thread_spawn(authors_thread, NULL, "mod authors", 0)) {
        plat_mutex_lock(&lock);
        authors_running = 0;
        authors_view.state = -1;
        authors_view.generation++;
        plat_mutex_unlock(&lock);
    }
}

void modlib_install(const char *id) {
    if (!id || !valid_id(id)) return;
    if (builtin_mods_ships(id)) {   // the id is ours, whosever folder is there now
        set_message(1, "%s comes with XCX Recomp and is not installed from the library.%s", id, NULL);
        return;
    }
    InstallSet one = {.n = 1};
    snprintf(one.id[0], sizeof one.id[0], "%s", id);
    start(JOB_INSTALL, NULL, &one);
}

static int serials;   // the menu thread's
int modlib_install_set(const char (*ids)[65], int n) {
    if (n < 1 || n > MODLIB_SET_MAX) return 0;
    InstallSet *want = calloc(1, sizeof *want);
    if (!want) return 0;
    want->n = n, want->keep = 1, want->serial = ++serials;
    int ok = 1;
    for (int i = 0; i < n && ok; i++) {
        ok = valid_id(ids[i]);
        for (int k = 0; k < i; k++) ok &= strcmp(ids[k], ids[i]) != 0;
        if (ok) snprintf(want->id[i], sizeof want->id[i], "%s", ids[i]);
    }
    ok = ok && start(JOB_INSTALL, NULL, want) ? want->serial : 0;
    free(want);
    return ok;
}

int modlib_install_files(const ModLibRow *rows, int n, ModLibFill fill, void *ctx) {
    if (n < 1 || n > MODLIB_SET_MAX || !fill) return 0;
    InstallSet *want = calloc(1, sizeof *want);
    Given *given = calloc(1, sizeof *given + (size_t)n * sizeof *rows);
    int ok = want && given;
    if (ok) {
        want->n = n, want->serial = ++serials, want->given = given;
        given->fill = fill, given->ctx = ctx;
        memcpy(given->rows, rows, (size_t)n * sizeof *rows);
    }
    for (int i = 0; i < n && ok; i++) {
        const ModLibRow *r = &rows[i];
        ok = valid_id(r->id) && r->name[0] && (!strcmp(r->kind, "romfs") || !strcmp(r->kind, "lua")) && (!r->group[0] || valid_id(r->group));
        for (int k = 0; k < i; k++) ok &= strcmp(rows[k].id, r->id) != 0;
        if (ok) snprintf(want->id[i], sizeof want->id[i], "%s", r->id);
    }
    ok = ok && start(JOB_INSTALL, NULL, want) ? want->serial : 0;
    if (!ok) free(given);
    free(want);
    return ok;
}
int modlib_listed(const char *id, uint64_t size, ModLibListed *out, int cap) {
    int n = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; i < index_count; i++) {
        const Entry *e = &index_entries[i];
        for (int k = 0; k < e->nown && n < cap && (!id || !strcmp(e->row.id, id)); k++) {
            const OwnPageFile *f = &e->own[k];
            if (size && f->size != size) continue;
            ModLibListed *l = &out[n++];
            memset(l, 0, sizeof *l);
            l->row = e->row;
            l->row.size = f->size;
            if (f->id[0]) {   // as installer/mods.py, install_part and part_name
                snprintf(l->row.id, sizeof l->row.id, "%s.%s", e->row.id, f->id);
                size_t at = (size_t)snprintf(l->row.name, sizeof l->row.name, "%s: %s", e->row.name[0] ? e->row.name : e->row.id, f->name);
                if (at >= sizeof l->row.name) {   // cut: whole letters only
                    for (at = sizeof l->row.name - 1; at && ((unsigned char)l->row.name[at - 1] & 0xc0) == 0x80; at--) {}
                    if (at && (unsigned char)l->row.name[at - 1] >= 0xc0) at--;
                    l->row.name[at] = 0;
                }
                snprintf(l->row.group, sizeof l->row.group, "%s", e->row.id);
                snprintf(l->row.group_name, sizeof l->row.group_name, "%s", e->row.name[0] ? e->row.name : e->row.id);
                snprintf(l->row.part, sizeof l->row.part, "%s", f->id);
                snprintf(l->row.includes, sizeof l->row.includes, "%s", f->includes);
                memcpy(l->row.description, f->description, sizeof l->row.description);
            } else if (!l->row.name[0]) snprintf(l->row.name, sizeof l->row.name, "%s", e->row.id);
            memcpy(l->sha256, f->sha256, sizeof l->sha256);
            memcpy(l->file, f->file, sizeof l->file);
            memcpy(l->page, f->page, sizeof l->page);
        }
        // The one archive of a mod the game downloads itself: the player may have fetched it in a browser (install_job says so of one that is
        // too large). The zip of a hosted mod is only its game files.
        if (size && size == (e->has_zip ? e->zip_size : e->row.size) && n < cap && !e->nown && (e->has_zip == 1 || (!e->nfiles && !strcmp(e->row.kind, "romfs") &&
            e->url[0] && valid_sha(e->sha256))) && valid_id(e->row.id) && (!id || !strcmp(e->row.id, id))) {
            ModLibListed *l = &out[n++];
            memset(l, 0, sizeof *l);
            l->row = e->row;
            if (!l->row.name[0]) snprintf(l->row.name, sizeof l->row.name, "%s", e->row.id);
            memcpy(l->sha256, e->has_zip ? e->zip_sha256 : e->sha256, sizeof l->sha256);
            l->game_files = e->has_zip;
        }
    }
    plat_mutex_unlock(&lock);
    return n;
}
int modlib_stopping(void) { return stop_asked; }
void modlib_progress(uint64_t done, uint64_t total) {
    plat_mutex_lock(&lock);
    view.done = done, view.total = total;
    plat_mutex_unlock(&lock);
}

void modlib_set_status(ModLibSetStatus *out) {
    plat_mutex_lock(&lock);
    out->serial = set.serial, out->state = set.state, out->n = set.n, out->at = set.at, out->why = set.why, out->stays = set.stays;
    memcpy(out->id, set.n ? set.id[set.at] : "", set.n ? sizeof out->id : 1);
    out->done = set.state == MODLIB_SET_RUNNING ? view.done : 0;
    out->total = set.state == MODLIB_SET_RUNNING ? view.total : 0;
    out->ready = 0;
    for (int i = 0; i < set.n; i++) out->ready += set.files[i][0] != 0;
    memcpy(out->message, set.message, sizeof out->message);
    plat_mutex_unlock(&lock);
}

void modlib_stop(int serial) {
    if (!serial) return;
    plat_mutex_lock(&lock);
    if (set.serial != serial) { plat_mutex_unlock(&lock); return; }
    const int running = set.state == MODLIB_SET_RUNNING, waits = set.state == MODLIB_SET_ASKED || set.state == MODLIB_SET_FAILED;
    if (running) stop_asked = 1;
    if (waits) {
        if (set.state == MODLIB_SET_ASKED) ask.why = MODLIB_ASK_NONE;
        set.state = MODLIB_SET_STOPPED;
        publish_locked();
    }
    plat_mutex_unlock(&lock);
    if (waits) start(JOB_DROP, NULL, NULL);   // busy: the next install's start drops them, or the next start of the game
}

int modlib_ask(ModLibAsk *out) {
    if (__atomic_load_n(&ask.why, __ATOMIC_RELAXED) == MODLIB_ASK_NONE) return 0;   // the menu asks every frame
    plat_mutex_lock(&lock);
    *out = ask;
    plat_mutex_unlock(&lock);
    return out->why != MODLIB_ASK_NONE;
}

void modlib_answer(int replace) {
    ModLibAsk q;
    if (!modlib_ask(&q)) return;
    rt_log("mod library: %s: %s", q.id, replace ? "replace" : "cancel");
    InstallSet *want = calloc(1, sizeof *want);
    if (!want) return;
    plat_mutex_lock(&lock);
    *want = set;
    plat_mutex_unlock(&lock);
    int of_set = 0;
    for (int i = 0; i < want->n; i++)
        if (!strcmp(want->id[i], q.id)) want->yes[i] = 1, of_set = 1;
    if (replace && of_set) start(JOB_INSTALL, NULL, want);   // on with the whole set; busy: the question stays
    else if (!replace) {
        leave(&q);
        plat_mutex_lock(&lock);
        set.state = MODLIB_SET_FAILED, set.why = last_reason;
        plat_mutex_unlock(&lock);
        start(JOB_DROP, NULL, NULL);
    }
    free(want);
}

void modlib_remove(const char *id) {
    if (!id || !valid_id(id)) return;
    if (builtin_mods_ours(id)) {   // shipped with the build: it can't be downloaded again (the button is grayed)
        rt_log("mods: %s is built in; it can be turned off, not removed", id);
        return;
    }
    start(JOB_REMOVE, id, NULL);
}

void modlib_back(const char *id) {
    if (id && valid_id(id)) start(JOB_BACK, id, NULL);
}
void modlib_unwait(const char *id) {
    if (id && valid_id(id)) start(JOB_UNWAIT, id, NULL);
}
void modlib_remove_group(const char *group) {
    if (group && valid_id(group)) start(JOB_REMOVE_GROUP, group, NULL);
}

int modlib_changed_copy(const char *id) {
    char dir[4200], source[200];
    join(dir, sizeof dir, root(), id);
    return copy_why(dir, source) != MODLIB_ASK_NONE;
}

void modlib_reread_enabled(void) {
    plat_mutex_lock(&lock);
    for (int i = 0; i < view.count; i++)
        if (view.rows[i].installed)
            view.rows[i].enabled = in_list(!strcmp(view.rows[i].kind, "romfs") ? "romfs-enabled.txt" : "enabled.txt",
                                           view.rows[i].id);
    switches++;
    mark_over_limit_locked();
    publish_locked();
    plat_mutex_unlock(&lock);
    mod_safestart_switched();
    changed();
}

static _Thread_local int refusal;   // modlib_refusal's: the library's own thread switches mods too

int modlib_refusal(void) {
    const int why = refusal;
    refusal = MODLIB_WHY_NONE;
    return why;
}

int modlib_set_enabled(const char *id, int on) {
    return id && valid_id(id) && root() && set_enabled_now(id, on);
}

// One of the two lists of what is on (enabled.txt, else romfs-enabled.txt) with id in it or not; 1 when it now says so.
static int set_listed(int scripts, const char *id, int on) {
    const int ok = scripts ? write_list("enabled.txt", id, on) : romfs_mods_set(id, on);
    return ok || in_list(scripts ? "enabled.txt" : "romfs-enabled.txt", id) == on;   // it may have said so before
}

static int room_refused(const char *id) {
    set_message(1, "%s stays off: it isn't for co-op. Turn it on after you leave the co-op room.%s", id, NULL);
    rt_log("mod library: %s stays off: it isn't for co-op, and a co-op room is on", id);
    refusal = MODLIB_WHY_COOP_ROOM;
    return 0;
}

static int set_enabled_now(const char *id, int on) {
    char kind[8] = "";   // copied: the view may change once the lock is dropped
    plat_mutex_lock(&lock);
    for (int i = 0; i < view.count; i++)
        if (!strcmp(view.rows[i].id, id) && view.rows[i].installed) memcpy(kind, view.rows[i].kind, sizeof kind);
    plat_mutex_unlock(&lock);
    if (!kind[0]) return 0;
    const int comes_on = on && !is_on(id);
    if (comes_on && mod_room_keeps_out(id)) return room_refused(id);
    char dir[4200];
    join(dir, sizeof dir, root(), id);
    if (on && (!strcmp(kind, "lua") || script_mod(dir)) && !in_list("enabled.txt", id)) {
        int n;
        ListIds *ids = list_ids("enabled.txt", &n);
        free(ids);
        if (!ids || n >= LUA_ON_MAX) {   // no memory to count them: refused too, never let past the limit
            set_message(1, "%s stays off: only " LUA_ON_TEXT " script mods can be on at once. Turn one off first.%s", id, NULL);
            refusal = MODLIB_WHY_LUA_LIMIT;
            return 0;
        }
    }
    if (on && (!strcmp(kind, "romfs") || script_mod(dir)) && !in_list("romfs-enabled.txt", id)) {
        char (*ids)[65] = malloc(ROMFS_MODS_MAX * sizeof *ids);
        const int full = !ids || romfs_mods_priority(ids, ROMFS_MODS_MAX) == ROMFS_MODS_MAX;
        free(ids);
        if (full) {
            set_message(1, "%s stays off: only " FILES_ON_TEXT " mods that change game files can be on at once. Turn one off first.%s", id, NULL);
            refusal = MODLIB_WHY_FILES_LIMIT;
            return 0;
        }
    }
    on = !!on;
    const int scripts = strcmp(kind, "romfs") != 0, was = in_list(scripts ? "enabled.txt" : "romfs-enabled.txt", id);
    int ok = set_listed(scripts, id, on);
    // a mod.json that names a script: the script (enabled.txt) and the data and rules (romfs) switch together, or not at all.
    // Off is off in both for any mod: a line another version left would turn it on again (now_placed)
    if (ok && (script_mod(dir) || (!on && in_list(scripts ? "romfs-enabled.txt" : "enabled.txt", id))) && !set_listed(!scripts, id, on)) {
        ok = 0;
        if (was != on && !set_listed(scripts, id, was)) rt_log("mod library: %s is only half turned %s", id, on ? "on" : "off");
    }
    if (!ok) {
        set_message(1, "%s could not be turned %s: its list of mods could not be written (the log says why).", id,
                    on ? "on" : "off");
        refusal = MODLIB_WHY_CANT_WRITE;
    }
    // a room that was opened meanwhile, and had no reason yet not to be (mod_room.h): off again. A line that stays all the same starts nothing
    // (ROMFS_MOD_ROOM)
    if (ok && comes_on && mod_room_keeps_out(id)) {
        if (!set_listed(scripts, id, 0) | (script_mod(dir) && !set_listed(!scripts, id, 0))) rt_log("mod library: %s could not be turned off again", id);
        ok = room_refused(id);
    }
    plat_mutex_lock(&lock);
    for (int i = 0; i < view.count; i++)
        if (!strcmp(view.rows[i].id, id) && ok) view.rows[i].enabled = on;
    switches++;
    mark_over_limit_locked();
    publish_locked();
    plat_mutex_unlock(&lock);
    mod_safestart_switched();   // before it starts: it may end the game
    changed();
    return ok;
}
