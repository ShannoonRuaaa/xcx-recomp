// Making mods' libraries in the background (wasm_make.h).
#include "wasm_make.h"
#include "host.h"
#include "mod_in_play.h"
#include "mod_json.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "wasm_key.h"
#include "wasm_kit.h"
#include "wasm_lib.h"
#include "wasm_setup.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FILE_MAX = 1 << 20, WHY = 300, NOTES = 100 };   // FILE_MAX: as wasm_check.c's; NOTES: libraries kept, the newest

enum { NEW, MAKING, MADE, FAILED };
typedef struct Module {
    struct Module *next;
    char path[1300], sha[65], why[WHY];
    int64_t size, mtime;
    int state, look;   // look: made, and its compiler is still to be compared
    int late;          // its library was not there when it was asked for: this run goes on without the mod
} Module;
static PlatMutex lock = PLAT_MUTEX_INIT;
static Module *modules;      // under lock; never freed: a few files
static int running, ending;  // a worker runs (written under lock); the game ends
static int makes;            // 0: nothing is made in this run

static void (*on_end)(void);   // wasm_make_init's; set before the first library
static int stopping(void) { return __atomic_load_n(&ending, __ATOMIC_ACQUIRE); }

// ---- mods-built/ after a run that ended in the middle, or another version of the game: work folders of processes that are gone, notes this
// game can't use, the oldest past NOTES (of this PC's, and as many of all others'), and libraries no note names.
typedef struct { char name[WASM_NOTE_NAME], lib[80]; int64_t mtime; } Note;
typedef struct { const char *dir; Note *notes; int n, others; } Sweep;

static int sweep_work(const char *name, int kind, uint64_t size, void *ctx) {
    Sweep *s = ctx;
    char path[1300];
    unsigned pid;
    long long began;
    (void)size;
    if (kind != PLAT_FS_DIR || sscanf(name, "work-%u-%lld", &pid, &began) != 2) return 1;
    // one of this process is from before a restart, which on Linux keeps the process: no work has begun yet
    const long long at = plat_process_start_time(pid);   // on Linux from the clock, which may have been set right since
    if (pid != plat_process_id() && at >= began - 2 && at <= began + 2) s->others = 1;
    else if (snprintf(path, sizeof path, "%s/%s", s->dir, name) < (int)sizeof path) wasm_build_remove(path);
    return 1;
}
static int is_hex64(const char *s) { return strspn(s, "0123456789abcdef") == 64; }
static int is_note(const char *s) { return is_hex64(s) && s[64] == '-' && strspn(s + 65, "0123456789abcdef") == 16 && !strcmp(s + 81, "." WASM_LIB_EXT ".json"); }
static int sweep_notes(const char *name, int kind, uint64_t size, int64_t mtime, void *ctx) {
    Sweep *s = ctx;
    char path[1300], builder[80];
    uint64_t n = 0;
    if (kind != PLAT_FS_FILE || !is_note(name) || size > 4096) return 1;
    if (snprintf(path, sizeof path, "%s/%s", s->dir, name) >= (int)sizeof path) return 1;
    char *text = (char *)plat_file_read(path, &n);
    Note *more = text ? realloc(s->notes, (size_t)(s->n + 1) * sizeof *more) : NULL;
    if (more) {
        s->notes = more, more += s->n;
        if (json_copy(text, n, "builder", builder, sizeof builder) && !strcmp(builder, wasm_kit_hash()) && json_copy(text, n, "library", more->lib, sizeof more->lib))
            snprintf(more->name, sizeof more->name, "%s", name), more->mtime = mtime, s->n++;
        else plat_fs_unlink(path);
    } else s->others = 1;   // not known, so what it names stays
    free(text);
    return 1;
}
static int sweep_libs(const char *name, int kind, uint64_t size, void *ctx) {
    const Sweep *s = ctx;
    char path[1300];
    (void)size;
    if (kind != PLAT_FS_FILE || !is_hex64(name) || strcmp(name + 64, "." WASM_LIB_EXT)) return 1;
    for (int i = 0; i < s->n; i++)
        if (!strcmp(s->notes[i].lib, name)) return 1;
    if (snprintf(path, sizeof path, "%s/%s", s->dir, name) < (int)sizeof path) plat_fs_unlink(path);   // one that another copy of the game has loaded stays
    return 1;
}
static int in_use(const char *note) {   // of a mod that is on now: it stays, however old
    int used = 0;
    plat_mutex_lock(&lock);
    for (const Module *m = modules; m && !used; m = m->next) used = !strncmp(m->sha, note, 64);
    plat_mutex_unlock(&lock);
    return used;
}
static int newer(const void *a, const void *b) {
    const int64_t x = ((const Note *)a)->mtime, y = ((const Note *)b)->mtime;
    return (x < y) - (x > y);
}
// made: this run made a library, so there may be too many now. Not at a start: which mods are on is not all known then.
static void sweep(const char *dir, int made) {
    Sweep s = {.dir = dir};
    plat_fs_list(dir, sweep_work, &s);
    if (made && !s.others) plat_fs_list_stat(dir, sweep_notes, &s);   // else another copy of the game is at work: its library has no note for a moment
    if (made && !s.others) {
        if (s.n) qsort(s.notes, (size_t)s.n, sizeof *s.notes, newer);
        int kept = 0, seen[2] = {0};
        char ours[WASM_NOTE_NAME];
        if (!s.n || !wasm_key_note(s.notes[0].name, ours)) snprintf(ours, sizeof ours, "%64s", "");   // no key: none is
        for (int i = 0; i < s.n; i++) {
            char path[1300];
            const int mine = !strcmp(s.notes[i].name + 64, ours + 64);
            if (seen[mine]++ < NOTES || in_use(s.notes[i].name)) s.notes[kept++] = s.notes[i];
            else if (snprintf(path, sizeof path, "%s/%s", dir, s.notes[i].name) < (int)sizeof path) plat_fs_unlink(path);
        }
        s.n = kept;
        plat_fs_list(dir, sweep_libs, &s);
    }
    free(s.notes);
}

// ---- The worker
typedef struct {
    char game[1000], unpacked[1300];   // unpacked: where an AppImage's programs go, for as long as this worker runs
    WasmSetup setup;
    int found, ready;                  // found: -1 before the first look, else WASM_SETUP_*
} Worker;

static int say(char *why, const char *text) { return snprintf(why, WHY, "%s", text), 0; }

#define NO_ROOM "There is not enough space on the disk to make this mod ready."
#define BROKEN "XCX Setup's files on this PC do not work, so this mod can't be made ready. Get XCX Setup again."

// Setup's place. AppImages that have no wasm2c are remembered by their ids in mods-built/setup-old.txt: only unpacking hundreds of MB shows it.
static void find_setup(Worker *w) {
    char path[1300];
    uint64_t n = 0;
    snprintf(path, sizeof path, "%s/setup-old.txt", wasm_lib_dir());
    char *old = (char *)plat_file_read(path, &n);
    w->found = wasm_setup_find(w->game, old ? old : "", &w->setup);
    free(old);
}

static void remember_old(const char *id) {
    char path[1300], all[1000];
    uint64_t n = 0;
    snprintf(path, sizeof path, "%s/setup-old.txt", wasm_lib_dir());
    char *old = (char *)plat_file_read(path, &n);
    const int len = snprintf(all, sizeof all, "%s\n%.800s", id, old ? old : "");
    free(old);
    plat_file_write_atomic(path, all, (size_t)len);
}

// An AppImage's programs. 0: with why; else w->found says how it went.
static int unpack(Worker *w, char *why) {
    const uint32_t pid = plat_process_id();
    snprintf(w->unpacked, sizeof w->unpacked, "%s/work-%u-%lld-setup", wasm_lib_dir(), pid, (long long)plat_process_start_time(pid));   // a name sweep_work knows
    for (int tries = 0; w->found == WASM_SETUP_OK && w->setup.packed; tries++) {
        if (tries == 4) return w->found = WASM_SETUP_OLD, 1;
        plat_file_mkdir_p(w->unpacked);
        if (!plat_dir_exists(w->unpacked)) return say(why, "This mod can't be made ready: its folder for libraries can't be written to.");
        // four times its size, as for a Setup the update unpacks: the disk is not filled up under the running game
        const int64_t left = plat_disk_free(wasm_lib_dir()), size = plat_file_size(w->setup.from);
        if (left >= 0 && size > 0 && left / 4 < size) return wasm_build_remove(w->unpacked), say(why, NO_ROOM);
        const int got = wasm_setup_unpack(&w->setup, w->unpacked, stopping);
        if (got == WASM_SETUP_OK) return w->ready = 1;
        const int room = wasm_build_room(wasm_lib_dir());
        wasm_build_remove(w->unpacked);
        if (!room) return say(why, NO_ROOM);
        if (got != WASM_SETUP_OLD || stopping()) return w->found = WASM_SETUP_BROKEN, 1;   // may be this moment's fault: looked at again by the next worker
        remember_old(w->setup.tools.id);
        find_setup(w);   // a newer one may lie elsewhere
    }
    return 1;
}

static int ready_tools(Worker *w, char *why) {
    if (w->found < 0) find_setup(w);
    if (w->found == WASM_SETUP_OK && w->setup.packed && !w->ready && !unpack(w, why)) return 0;
    if (w->found == WASM_SETUP_BROKEN) return say(why, BROKEN);
    if (w->found == WASM_SETUP_NONE) return say(why, "The game needs XCX Setup's files to make this mod ready, and did not find them. Get the newest XCX Setup and run it once, then switch the mod off and on.");
    if (w->found == WASM_SETUP_OLD) return say(why, "This mod needs a newer XCX Setup: the one on this PC can't make it ready.");
    return w->ready = 1;
}

static int make(Worker *w, const char *path, const char sha[65], char *why) {
    char now[65];
    uint64_t n = 0;
    const int64_t size = plat_file_size(path);
    uint8_t *data = size > 0 && size <= FILE_MAX ? plat_file_read(path, &n) : NULL;
    if (data) wasm_hash(data, n, now);
    if (!data || strcmp(now, sha)) return free(data), say(why, "This mod's file changed while the game was reading it. Switch the mod off and on.");
    if (!wasm_build_takes(data, n, why, WHY)) return free(data), 0;   // needs no tool, and an AppImage's take a while to unpack
    const int got = ready_tools(w, why) ? wasm_build_bytes(data, n, wasm_lib_dir(), &w->setup.tools, stopping, why, WHY) : 0;
    free(data);
    if (got == WASM_BUILD_TOOLS) return w->found = WASM_SETUP_BROKEN, say(why, BROKEN);
    if (!got) return 0;
    // what the game will do with it, before the mod counts as ready
    const WasmModApi *api;
    const char *bad = "";
    void *lib = wasm_lib_open(sha, &api, &bad);
    plat_lib_close(lib);
    return lib ? 1 : say(why, "This mod's code was compiled, but the library does not load on this PC.");
}

// Whether a library that is there was made with another compiler than Setup's now. It is fit to use, so the mod stays on meanwhile, and
// nothing is said when a new one can't be made. One that the new compiler refuses is tried at each start: rare, and the log says so.
static int other_compiler(Worker *w, const char sha[65]) {
    char path[1300], was[80], called[WASM_NOTE_NAME];
    uint64_t n = 0;
    if (w->found < 0) find_setup(w);
    if (w->found != WASM_SETUP_OK || !wasm_key_note(sha, called) || snprintf(path, sizeof path, "%s/%s", wasm_lib_dir(), called) >= (int)sizeof path) return 0;
    char *text = (char *)plat_file_read(path, &n);
    const int other = text && json_copy(text, n, "compiler", was, sizeof was) && strcmp(was, w->setup.tools.id);
    free(text);
    return other;
}

static const char *brief(const char *path) {   // for the log: <mod>/<file>
    const char *at = path + strlen(path);
    for (int seps = 0; at > path; at--)
        if ((at[-1] == '/' || at[-1] == '\\') && ++seps == 2) break;
    return at;
}

static void worker(void *none);
static void begin(Module *m) {   // under lock
    __atomic_store_n(&running, plat_thread_spawn(worker, NULL, "xcx-wasm-make", 8 << 20), __ATOMIC_RELEASE);   // the mods are judged on it, tables merged: as romfs_mods_premerge
    if (!running && m->state == NEW) m->state = FAILED, say(m->why, "The game could not start making this mod ready. Restart the game.");
}

static void worker(void *none) {
    static int swept;   // one worker at a time
    int made = 0;
    Worker *w = calloc(1, sizeof *w);
    char path[1300], sha[65], why[WHY], *cut = NULL;
    (void)none;
    plat_thread_priority(PLAT_PRIO_BELOW_NORMAL);
    if (w && plat_exe_path(w->game, sizeof w->game) && (cut = plat_last_sep(w->game))) *cut = 0, w->found = -1;
    if (cut && !swept) sweep(wasm_lib_dir(), 0), swept = 1;
    plat_mutex_lock(&lock);
    for (;;) {
        Module *m = modules;
        while (m && m->state != NEW && !m->look) m = m->next;
        if (!m || stopping()) break;
        const int again = m->state != NEW;   // it has a library already
        snprintf(path, sizeof path, "%s", m->path), memcpy(sha, m->sha, sizeof sha);
        if (!again) m->state = MAKING;
        m->look = 0;
        plat_mutex_unlock(&lock);

        int ok = 1;
        why[0] = 0;
        if (!cut) ok = again || say(why, "The PC is out of memory.");
        else if (again ? other_compiler(w, sha) : !wasm_lib_there(sha)) {
            const uint64_t t0 = plat_now_ms();
            ok = make(w, path, sha, why);
            made |= ok;
            if (ok) rt_log("wasm mods: %s: made ready in %.1f s", brief(path), (double)(plat_now_ms() - t0) / 1000);
            else if (!stopping()) rt_log("wasm mods: %s: %s%s", brief(path), again ? "not made again with the new compiler: " : "", why);
        }

        plat_mutex_lock(&lock);
        const int same = !again && !stopping() && m->state == MAKING && !strcmp(m->sha, sha);   // else the file is another by now: asked for anew
        if (same) m->state = ok ? MADE : FAILED, snprintf(m->why, sizeof m->why, "%s", why);
        plat_mutex_unlock(&lock);
        if (same) {
            romfs_mods_reload(), romfs_mods_check_files();   // the mods are judged again, now
            if (on_end) on_end();                            // then their scripts
        }
        plat_mutex_lock(&lock);
    }
    plat_mutex_unlock(&lock);
    if (w && w->unpacked[0]) wasm_build_remove(w->unpacked);
    if (made && !stopping()) sweep(wasm_lib_dir(), 1);
    free(w);
    plat_mutex_lock(&lock);
    __atomic_store_n(&running, 0, __ATOMIC_RELEASE);
    for (Module *m = modules; m && !stopping(); m = m->next)   // asked for while the lock was free
        if (m->state == NEW || m->look) { begin(m); break; }
    plat_mutex_unlock(&lock);
}

// ---- What the list of mods asks
static Module *known(const char *path) {
    Module *m = modules;
    while (m && strcmp(m->path, path)) m = m->next;
    return m;
}

// The .wasm files a mod.json names, plain file names (mod_package.c and mod_draw.c say what is wrong with any other): its script's and the one
// that draws, and its page's ("menu"); any may be the same. How many.
enum { WASM_FILES = 3 };
static int files_of(const char *dir, char paths[WASM_FILES][1300]) {
    static const char *const keys[] = {"script", "draw", "screen"};
    char name[64], json[1300];
    uint64_t n = 0;
    int files = 0;
    if (snprintf(json, sizeof json, "%s/mod.json", dir) >= (int)sizeof json) return 0;
    char *text = (char *)plat_file_read(json, &n);
    for (int k = 0; text && k < WASM_FILES; k++) {
        size_t in = n;
        const char *from = strcmp(keys[k], "screen") ? text : json_object(text, n, "menu", &in);
        const size_t len = from && json_copy(from, in, keys[k], name, sizeof name) ? strlen(name) : 0;
        if (len <= 5 || strcmp(name + len - 5, ".wasm") || strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789_-") != len - 5) continue;
        int is_new = snprintf(paths[files], 1300, "%s/%s", dir, name) < 1300;
        for (int i = 0; i < files; i++) is_new &= !!strcmp(paths[i], paths[files]);
        files += is_new;
    }
    free(text);
    return files;
}

// One file's part of state. Any thread; a file is read again only when its size or date changed.
static int file_state(const char *path, char *why, size_t cap) {
    char sha[65] = "", no[WHY] = "";
    int64_t size = 0, mtime = 0;
    if (!plat_file_stat(path, &size, &mtime)) return snprintf(why, cap, "The mod's .wasm file is missing."), 2;
    plat_mutex_lock(&lock);
    Module *m = known(path);
    const int same = m && m->size == size && m->mtime == mtime;
    plat_mutex_unlock(&lock);
    int now = NEW;
    if (!same) {   // read without the lock: another thread may ask meanwhile
        uint64_t n = 0;
        uint8_t *data = size > 0 && size <= FILE_MAX ? plat_file_read(path, &n) : NULL;
        if (data) {
            wasm_hash(data, n, sha), now = wasm_lib_there(sha) ? MADE : NEW;
            if (now == NEW && !makes && !wasm_build_takes(data, n, no, sizeof no)) now = FAILED;   // what can be told without making it
        } else now = FAILED, snprintf(no, sizeof no, "%s", size > FILE_MAX ? "This mod's .wasm file is larger than 1 MB, the most the game takes." : "This mod's .wasm file can't be read.");
        free(data);
    }
    plat_mutex_lock(&lock);
    m = known(path);
    if (!same) {
        if (!m && (m = calloc(1, sizeof *m))) snprintf(m->path, sizeof m->path, "%s", path), m->next = modules, modules = m;
        if (m && (m->size != size || m->mtime != mtime || strcmp(m->sha, sha))) {
            m->size = size, m->mtime = mtime, m->state = now, m->look = now == MADE;
            memcpy(m->sha, sha, sizeof sha), memcpy(m->why, no, sizeof no);
            m->late |= now != MADE;
        }
    }
    if (m && (m->state == NEW || m->look) && makes && !running && !stopping()) begin(m);
    now = m ? m->state : FAILED;
    const int late = m && m->late;
    snprintf(why, cap, "%s", !m ? "The PC is out of memory." : now == NEW || now == MAKING ? makes ? "the game is still making it ready for this PC" : "the game makes it ready for this PC at its next start" : now == MADE && late ? "it is ready and is used from the next start of the game" : m->why);
    plat_mutex_unlock(&lock);
    return now == MADE ? late ? 3 : 0 : now == FAILED ? 2 : 1;
}

// RomfsModsBuilder's state (romfs_mods.h): the mod comes in when each of its files is ready, and one that can't be is what counts.
static int state(const char *dir, char *why, size_t cap) {
    static const int weight[] = {0, 2, 3, 1};   // of the answers: failed, then being made, then made too late for this run
    char paths[WASM_FILES][1300], one[WHY + 100];
    int worst = 0;
    if (cap) why[0] = 0;
    for (int i = 0, n = files_of(dir, paths); i < n; i++) {
        const int now = file_state(paths[i], one, sizeof one);
        if (weight[now] > weight[worst]) worst = now, snprintf(why, cap, "%s", one);
    }
    if (worst == 3 && mod_in_play(dir)) return snprintf(why, cap, "%s", ""), 0;   // nothing of it was read at the start, so it is not half in
    return worst;
}

static void again(const char *dir) {
    char paths[WASM_FILES][1300];
    const int n = files_of(dir, paths);
    plat_mutex_lock(&lock);
    for (int i = 0; i < n; i++) {
        Module *m = known(paths[i]);
        if (m && m->state == FAILED) m->mtime = -1, m->sha[0] = 0;   // as a file never seen
    }
    plat_mutex_unlock(&lock);
}

void wasm_make_init(int on, void (*ended)(void)) {
    on_end = ended;
    static const RomfsModsBuilder b = {state, again};
    makes = on;
    romfs_mods_builder(&b);
}

void wasm_make_stop(void) {
    __atomic_store_n(&ending, 1, __ATOMIC_RELEASE);
    const uint64_t end = plat_now_ms() + 1000;
    while (__atomic_load_n(&running, __ATOMIC_ACQUIRE) && plat_now_ms() < end) plat_sleep_ms(5);
}
