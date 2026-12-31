// The builders a mod can name (mod_make.h).
#include "mod_make.h"
#include "host.h"
#include "mod_json.h"
#include "platform/platform.h"
#include "platform/tool_run.h"
#include "sha256.h"
#include "wasm_build.h"
#include "wasm_key.h"
#include "wasm_kit.h"
#include "wasm_lib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"   // the runtime builds as C17; clang has #embed in every mode
static const unsigned char beard_mod[] = {
#embed "../tools/beard_mod.py"
};
static const unsigned char beard_manifest[] = {
#embed "../tools/beard_manifest.py"
};
static const unsigned char game_paths[] = {
#embed "../installer/game_paths.py"
};
#pragma clang diagnostic pop

typedef struct { const char *path; const unsigned char *data; size_t n; } Script;   // data NULL: an empty file
typedef struct {
    const char *name;
    int format;                 // of what it makes: a result with another number is of no use to this game
    int parts;
    uint32_t ms;                // the longest it may take, at low priority beside the game
    uint64_t memory;
    const char *part_end;       // a file with this end is there when a part is done, in
    const char *part_dir;       // this folder of the result
    const Script *scripts;      // the first is run: --romfs <the game's romfs folder> --out <folder>
    const char *const *files;   // all it makes that is kept, below the folder
} Builder;

#define FC(name) "romfs/chr/fc/" name ".wimdo", "romfs/chr/fc/" name ".wismt"
static const Script beard_scripts[] = {
    {"tools/beard_mod.py", beard_mod, sizeof beard_mod},
    {"tools/beard_manifest.py", beard_manifest, sizeof beard_manifest},
    {"installer/game_paths.py", game_paths, sizeof game_paths},
    {"installer/__init__.py", NULL, 0},
    {0},
};
static const char *const beard_files[] = {   // tools/beard_manifest.py HEADS and MANIFEST_NAME (tests/mod_make_test.py)
    "facial-hair-styles.txt", FC("fc111002"), FC("fc121001"), FC("fc121002"), FC("fc121003"), FC("fc131001"), FC("fc131002"), FC("fc131003"), NULL,
};
static const Builder builders[] = {
    // Mustaches and beards for the character creator, by WarpedEdge (docs/facial-hair-mod.md)
    {"facial-hair", 1, 7, 900000, 1ull << 30, ".wismt", "romfs/chr/fc", beard_scripts, beard_files},
};
enum { COUNT = sizeof builders / sizeof *builders, FILE_CAP = 64 << 20, MOD_JSON_CAP = 1 << 20 };

static int done;   // atomic

int mod_make_of(const char *dir) {
    char path[1300], name[64];
    uint64_t n = 0;
    if (snprintf(path, sizeof path, "%s/mod.json", dir) >= (int)sizeof path) return MOD_MAKE_NONE;
    const int64_t size = plat_file_size(path);
    char *text = size > 0 && size <= MOD_JSON_CAP ? (char *)plat_file_read(path, &n) : NULL;
    const int has = text && json_has(text, n, "build"), got = has && json_copy(text, n, "build", name, sizeof name);
    free(text);
    if (!has) return MOD_MAKE_NONE;
    for (int b = 0; got && b < COUNT; b++)
        if (!strcmp(name, builders[b].name)) return b;
    return MOD_MAKE_UNKNOWN;
}
const char *mod_make_name(int b) { return builders[b].name; }
int mod_make_parts(int b) { return builders[b].parts; }
void mod_make_begin(void) { __atomic_store_n(&done, 0, __ATOMIC_RELEASE); }
int mod_make_done(void) { return __atomic_load_n(&done, __ATOMIC_ACQUIRE); }

// ---- names and notes
static int game_folder(char dir[1300]) {
    if (snprintf(dir, 1300, "%s", rt_config()->romfs) >= 1300) return 0;
    for (size_t n = strlen(dir); n > 1 && strchr("\\/", dir[n - 1]); n--) dir[n - 1] = 0;   // tool_run takes no argument that ends in a backslash
    return 1;
}
static int game_file(char path[1300], const char *name) {
    char dir[1300];
    return game_folder(dir) && snprintf(path, 1300, "%s/%s", dir, name) < 1300;
}

// What a result depends on: the scripts, and which game they read. The game's files are one image, whose size tells its versions apart; to read
// its 14 GB for a hash would take longer than to make the result.
static int key_of(int b, char key[65]) {
    const Builder *u = &builders[b];
    char path[1300], line[200];
    const int64_t size = game_file(path, "romfs.bin") ? plat_file_size(path) : -1;
    if (size <= 0) return 0;
    Sha256 s;
    uint8_t out[32];
    sha256_init(&s);
    for (const Script *f = u->scripts; f->path; f++) {
        sha256_update(&s, line, (size_t)snprintf(line, sizeof line, "%s %zu\n", f->path, f->n));
        if (f->n) sha256_update(&s, f->data, f->n);
    }
    sha256_update(&s, line, (size_t)snprintf(line, sizeof line, "%s %d %lld\n", u->name, u->format, (long long)size));
    sha256_final(&s, out);
    for (int i = 0; i < 32; i++) snprintf(key + 2 * i, 3, "%02x", out[i]);
    return 1;
}

// Which key of this PC's signs, 16 digits: users who share a game folder each have results of their own in it, side by side.
static int whose(char id[17]) {
    char sha[65], note[WASM_NOTE_NAME];
    memset(sha, '0', 64), sha[64] = 0;
    if (!wasm_key_note(sha, note)) return 0;
    memcpy(id, note + 65, 16), id[16] = 0;
    return 1;
}
static int folder_of(int b, char dir[1300]) {
    char key[65], id[17];
    return wasm_lib_dir()[0] && key_of(b, key) && whose(id) && snprintf(dir, 1300, "%s/%s-%.16s-%s", wasm_lib_dir(), builders[b].name, key, id) < 1300;
}
// 1 for the name of a folder this PC made with the builder, whichever version of it.
static int ours(int b, const char *id, const char *name) {
    const size_t n = strlen(builders[b].name);
    return !strncmp(name, builders[b].name, n) && name[n] == '-' && strspn(name + n + 1, "0123456789abcdef") == 16 && name[n + 17] == '-' && !strcmp(name + n + 18, id);
}

// One hash of all files with their names; 0 when one is missing or empty.
static int hash_files(int b, const char *dir, char out[65]) {
    Sha256 s;
    uint8_t sum[32];
    sha256_init(&s);
    for (const char *const *f = builders[b].files; *f; f++) {
        char path[1300], line[200];
        uint64_t n = 0;
        if (snprintf(path, sizeof path, "%s/%s", dir, *f) >= (int)sizeof path) return 0;
        const int64_t size = plat_file_size(path);
        uint8_t *data = size > 0 && size <= FILE_CAP ? plat_file_read(path, &n) : NULL;
        if (!data) return 0;
        sha256_update(&s, line, (size_t)snprintf(line, sizeof line, "%s %llu\n", *f, (unsigned long long)n));
        sha256_update(&s, data, n);
        free(data);
    }
    sha256_final(&s, sum);
    for (int i = 0; i < 32; i++) snprintf(out + 2 * i, 3, "%02x", sum[i]);
    return 1;
}

// Whether a folder holds a whole result of the builder that this PC made and this game can use.
static int whole(int b, const char *dir) {
    char path[1300], key[65], want[65], got[65], name[64], format[16];
    uint64_t n = 0;
    if (snprintf(path, sizeof path, "%s/made.json", dir) >= (int)sizeof path) return 0;
    const int64_t size = plat_file_size(path);
    char *note = size > 0 && size <= 4096 ? (char *)plat_file_read(path, &n) : NULL;
    const int ok = note && json_copy(note, n, "key", key, sizeof key) && strlen(key) == 64 && wasm_key_signed(key, note, n) &&
                   json_copy(note, n, "builder", name, sizeof name) && !strcmp(name, builders[b].name) &&
                   json_copy(note, n, "format", format, sizeof format) && atoi(format) == builders[b].format && json_copy(note, n, "files", want, sizeof want);
    free(note);
    return ok && hash_files(b, dir, got) && !strcmp(got, want);
}

typedef struct { int b, remove; const char *id; char keep[100], best[100]; int64_t date; } Look;
static int look_entry(const char *name, int kind, uint64_t size, int64_t mtime, void *ctx) {
    Look *l = ctx;
    char path[1300], of[120];
    const size_t n = strlen(name);
    const int note = kind == PLAT_FS_FILE && n > 7 && !strcmp(name + n - 7, ".failed");   // why it failed, of whichever version
    (void)size;
    if ((!note && kind != PLAT_FS_DIR) || snprintf(of, sizeof of, "%.*s", (int)(note ? n - 7 : n), name) >= (int)sizeof of) return 1;
    if (!ours(l->b, l->id, of) || !strcmp(of, l->keep) || snprintf(path, sizeof path, "%s/%s", wasm_lib_dir(), name) >= (int)sizeof path) return 1;
    if (note) {
        if (l->remove) plat_fs_unlink(path);
    } else if (l->remove) wasm_build_remove(path);
    else if ((!l->best[0] || mtime > l->date) && whole(l->b, path)) snprintf(l->best, sizeof l->best, "%s", name), l->date = mtime;
    return 1;
}

int mod_make_there(int b, char made[1300]) {
    char id[17];
    if (!folder_of(b, made)) return 0;
    if (whole(b, made)) return 1;
    Look l = {.b = b, .id = id};
    if (!whose(id)) return 0;
    snprintf(l.keep, sizeof l.keep, "%s", plat_last_sep(made) + 1);   // looked at already
    plat_fs_list_stat(wasm_lib_dir(), look_entry, &l);
    return l.best[0] && snprintf(made, 1300, "%s/%s", wasm_lib_dir(), l.best) < 1300 ? 2 : 0;
}

int mod_make_seen(int b) {
    char dir[1300];
    return folder_of(b, dir) && plat_dir_exists(dir);
}

typedef struct { int b, any; const char *id; } Any;
static int any_entry(const char *name, int kind, uint64_t size, void *ctx) {
    Any *a = ctx;
    (void)size;
    a->any = kind == PLAT_FS_DIR && ours(a->b, a->id, name);
    return !a->any;
}
int mod_make_any(int b) {
    char id[17];
    Any a = {.b = b, .id = id};
    if (wasm_lib_dir()[0] && whose(id)) plat_fs_list(wasm_lib_dir(), any_entry, &a);
    return a.any;
}

void mod_make_tidy(int b) {
    char id[17], dir[1300];
    Look l = {.b = b, .remove = 1, .id = id};
    if (!folder_of(b, dir) || !whose(id)) return;
    snprintf(l.keep, sizeof l.keep, "%s", plat_last_sep(dir) + 1);
    plat_fs_list_stat(wasm_lib_dir(), look_entry, &l);
}

void mod_make_remove(int b) {
    char id[17];
    Look l = {.b = b, .remove = 1, .id = id};
    if (wasm_lib_dir()[0] && whose(id)) plat_fs_list_stat(wasm_lib_dir(), look_entry, &l);
}

// ---- a failure, <folder>.failed
static int failed_path(int b, char path[1300]) {
    char dir[1300];
    return folder_of(b, dir) && snprintf(path, 1300, "%s.failed", dir) < 1300;
}
int mod_make_failed(int b, char *why, size_t cap) {
    char path[1300];
    uint64_t n = 0;
    if (cap) why[0] = 0;
    if (!failed_path(b, path)) return 0;
    const int64_t size = plat_file_size(path);
    char *text = size > 0 && size < 600 ? (char *)plat_file_read(path, &n) : NULL;
    if (!text) return 0;
    snprintf(why, cap, "%.*s", (int)strcspn(text, "\r\n"), text);
    free(text);
    return 1;
}
void mod_make_forget(int b) {
    char path[1300];
    if (failed_path(b, path)) plat_fs_unlink(path);
}

// ---- making it
#define NO_ROOM "There is not enough space on the disk to make this mod's files."
#define NO_WRITE "This mod's files can't be made: the game's folder mods-built can't be written to."
#define NO_KEY "This mod's files can't be made: the game can't keep its key for mods in your user folder."
#define NO_GAME "This mod's files can't be made: the game's own files were not found."
#define NO_START "XCX Setup's Python does not start on this PC, so this mod's files can't be made. Get XCX Setup again."
#define TOO_LONG "Making this mod's files took too long, so it was stopped."
#define TOOL_FAILED "Making this mod's files from your game files failed. The game's log says more."
#define HALVES "Making this mod's files from your game files did not give all of them."

static int say(char *why, size_t cap, const char *text) { return snprintf(why, cap, "%s", text), 0; }
static int no_write(char *why, size_t cap) { return say(why, cap, wasm_build_room(wasm_lib_dir()) ? NO_WRITE : NO_ROOM); }

static struct { const Builder *u; char dir[1300]; int (*stop)(void); uint64_t next; int n; } at;   // the one that runs: one worker
static int count_entry(const char *name, int kind, uint64_t size, void *ctx) {
    const size_t n = strlen(name), t = strlen(at.u->part_end);
    (void)ctx;
    if (kind == PLAT_FS_FILE && size && n > t && !strcmp(name + n - t, at.u->part_end)) at.n++;
    return 1;
}
static int watch(void) {   // asked every 10 ms while the tool runs
    const uint64_t now = plat_now_ms();
    if (now >= at.next) {
        at.next = now + 500, at.n = 0;
        plat_fs_list(at.dir, count_entry, NULL);
        __atomic_store_n(&done, at.n < at.u->parts ? at.n : at.u->parts, __ATOMIC_RELEASE);
    }
    return at.stop && at.stop();
}

static int put_scripts(const Builder *u, const char *work) {
    for (const Script *f = u->scripts; f->path; f++) {
        char path[1300], *cut;
        if (snprintf(path, sizeof path, "%s/%s", work, f->path) >= (int)sizeof path) return 0;
        cut = plat_last_sep(path), *cut = 0, plat_file_mkdir_p(path), *cut = '/';
        if (!plat_file_write(path, f->n ? (const void *)f->data : "", f->n)) return 0;
    }
    return 1;
}

static int sign(int b, const char *out) {
    char key[65], files[65], path[1300], note[600];
    if (!hash_files(b, out, files)) return 0;
    if (!key_of(b, key) || snprintf(path, sizeof path, "%s/made.json", out) >= (int)sizeof path) return -1;
    snprintf(note, sizeof note, "{\"builder\": \"%s\", \"key\": \"%s\", \"format\": \"%d\", \"files\": \"%s\"", builders[b].name, key, builders[b].format, files);
    const size_t n = wasm_key_sign(key, note, sizeof note);
    return n && plat_file_write(path, note, n) ? 1 : -1;
}

static int run(int b, const char *python, const char *work, const char *to, char *why, size_t cap) {
    const Builder *u = &builders[b];
    char script[1300], out[1300], said[4000], path[1300], game[1300];
    if (!game_folder(game)) return say(why, cap, NO_GAME);
    if (!put_scripts(u, work) || snprintf(script, sizeof script, "%s/%s", work, u->scripts[0].path) >= (int)sizeof script ||
        snprintf(out, sizeof out, "%s/out", work) >= (int)sizeof out || snprintf(at.dir, sizeof at.dir, "%s/%s", out, u->part_dir) >= (int)sizeof at.dir) return no_write(why, cap);
    // -B: nothing is written into Setup's folder. -s: the user's own Python packages are left out. utf8: what it prints may name any folder
    const char *const args[] = {"-B", "-s", "-X", "utf8", script, "--romfs", game,
                                "--out", out, NULL};
    const ToolRun t = {.exe = python, .args = args, .dir = work, .ms = u->ms, .memory = u->memory, .stop = watch};
    const int code = tool_run(&t, said, sizeof said);
    const int killed = code == 128 + 1 || code == 128 + 2 || code == 128 + 9 || code == 128 + 15;   // from outside: SIGHUP, SIGINT, SIGKILL, SIGTERM
    if (code == TOOL_STOPPED || (code && at.stop && at.stop())) return say(why, cap, "It was stopped.");
    if (code == TOOL_NOT_STARTED) return say(why, cap, NO_START);
    if (code) {
        if (!wasm_build_room(wasm_lib_dir())) return say(why, cap, NO_ROOM);
        const size_t n = strlen(said);   // a Python error's last lines say what it was
        rt_log("mods: the builder %s ended with %d: %s", u->name, code, n > 700 ? said + n - 700 : said);
        say(why, cap, code == TOOL_TOO_LONG ? TOO_LONG : TOOL_FAILED);
        // the same files would fail the same way at each start: not tried again until the player asks. One ended from outside is
        if (!killed && failed_path(b, path)) plat_file_write_atomic(path, why, strlen(why));
        return 0;
    }
    const int ok = sign(b, out);
    if (ok < 0) return no_write(why, cap);
    if (!ok) return say(why, cap, wasm_build_room(wasm_lib_dir()) ? HALVES : NO_ROOM);
    if (snprintf(path, sizeof path, "%s/mod.json", out) < (int)sizeof path) plat_fs_unlink(path);   // the tool's own: for a mod made by hand
    wasm_build_remove(to);   // one that was not whole
    for (int i = 0; plat_fs_rename(out, to, 0) != PLAT_FS_OK; i++) {   // on Windows a virus scanner can hold a new file for a moment
        if (i == 50) return no_write(why, cap);
        plat_sleep_ms(100);
    }
    return 1;
}

int mod_make_run(int b, const char *python, int (*stop)(void), char *why, size_t cap) {
    char work[1200], to[1300], path[1300];
    const uint32_t pid = plat_process_id();
    if (!game_file(path, "romfs.bin") || plat_file_size(path) <= 0) return say(why, cap, NO_GAME);
    if (!wasm_key_make()) return say(why, cap, NO_KEY);
    // a name wasm_make.c's sweep knows, so what a killed game leaves is cleared away at the next start
    if (!folder_of(b, to) || snprintf(work, sizeof work, "%s/work-%u-%lld-make", wasm_lib_dir(), pid, (long long)plat_process_start_time(pid)) >= (int)sizeof work) return say(why, cap, NO_WRITE);
    wasm_build_remove(work);
    plat_file_mkdir_p(work);
    if (!plat_dir_exists(work)) return no_write(why, cap);
    if (!wasm_build_room(wasm_lib_dir())) return wasm_build_remove(work), say(why, cap, NO_ROOM);
    at.u = &builders[b], at.stop = stop, at.next = 0;
    const int ok = run(b, python, work, to, why, cap);
    wasm_build_remove(work);
    if (ok) mod_make_forget(b), __atomic_store_n(&done, builders[b].parts, __ATOMIC_RELEASE);
    return ok;
}
