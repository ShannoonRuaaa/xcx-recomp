// The game's reading of the mods folder (runtime/mod_library.c: normalise and rescan) on its own, for
// tests/mods_manager_test.py, which compares it with XCX Setup's (installer/mods.py). Prints one line per note
// ("note <error> <text>") and per mod row ("row <id> <kind> <name>"). With XCX_MOD_SCAN_ON=<id> it turns that mod on as
// the Mods tab does and prints the outcome ("message <error> <text>"). With an id and a game path, it also turns that
// mod on and asks runtime/romfs_mods.c for the path ("lookup <found> <host path>"). With XCX_MOD_INDEX, it reads that
// index as modlib_authors does and prints the Credits tab's mod authors ("authors <state>", then "author <author>|<mod name>").
// With XCX_MODLIB_SCRIPT it reads the index as the Mods tab does, prints its entries ("entry <id> <kind> <unmet>|<cover>|
// <pictures>", "page <id> <JSON>") and runs the steps ("message <error> <text>" and "last <id> <outcome> <reason>" after
// each). Steps of its own: "switch-on <id>" and "switch-off <id>" are the menu's switch ("switched <id> <0|1>"), "start <id>" its
// Install, on the library's thread ("during <reason>" while a file downloads). XCX_TEST_FREE: the bytes free on the disk.
// XCX_TEST_BREAK: "busy:<name>" a folder of that name can't be renamed, "fail:<name>" for no known reason, "full:<name>" no file of
// that name can be written.
//
// For tests/mod_library_keep_test.py: a question an install leaves is printed ("ask <why> <text>"), "replace <id>" and
// "cancel <id>" in the script answer it; "update <id>" is a row that offers one. XCX_TEST_VERSIONS=<file>: pairs of versions, a tab
// between, one pair a line ("newer <0|1>" each). XCX_TEST_STALE: the library's list is index-4.old.json the first time it is read.
// XCX_TEST_CLEANUP: what the first reading of a run does to an interrupted install; XCX_TEST_PUT_BACK: what the start of the game does. XCX_TEST_BREAK: "fail:<n>" the nth rename of
// a folder fails ("fail:<n>+" the one after it too), "crash:<n>" the process ends there (exit 77), "full:<name>" no file of that name can be written, "kill:<n>" the
// process ends at the nth change to the disk of any kind (exit 77; a write leaves half its file). XCX_TEST_HOLD=<path>: that file
// is held open for the whole run, as a game reading it does. "flush:<name>" a file of that name can't be put on the disk,
// "flush-late:<name>" not at first, "scan:<name>" another program
// holds it for 30 ms once it is there, "late:<name>" a list of that name can't be written the first three times, "again:<name>" the
// same after it was written once, with catalog.txt never written, "kept:<name>" a file of that name can't be deleted,
// "stuck:<start>[,<start>]" no folder whose name starts so can be renamed, "flush-stop:<n>" the player cancels as the n-th file is flushed; "flushes <n>" with a start: how many were tried.
// "read-stop:<name>": the player cancels as the first block of a file of that name is read ("reads <n>": blocks of it), "unpack-stop:<name>" as it is written out of its archive.
// "room on", "room off" and "room late" are the co-op room for the steps after them.
// XCX_TEST_LISTED=<start>: when "stuck:" first refuses a folder, those whose names start so are gone, as XCX Setup's listing deletes them.
//
//   mod_library_scan.exe                      the mods folder is XCX_MOD_DIR
//   mod_library_scan.exe <id> rom:/<path>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform/platform.h"
static int broken(const char *how, const char *path) {
    const char *b = getenv("XCX_TEST_BREAK"), *name = strrchr(path, '/');
    const size_t n = strlen(how);
    return b && name && !strncmp(b, how, n) && !strcmp(b + n, name + 1);
}
static int killed(void) {   // the process ends at this change to the disk
    static int nth, at = -1;
    if (at < 0) {
        const char *b = getenv("XCX_TEST_BREAK");
        at = b && !strncmp(b, "kill:", 5) ? atoi(b + 5) : 0;
    }
    return at && ++nth == at;
}
#define KILL_HERE() do { if (killed()) fflush(stdout), _Exit(77); } while (0)
static int test_unlink(const char *path) { KILL_HERE(); return broken("kept:", path) ? PLAT_FS_BUSY : plat_fs_unlink(path); }
static int test_rmdir(const char *path) { KILL_HERE(); return plat_fs_rmdir(path); }
static void test_mkdir_p(const char *path) { KILL_HERE(); plat_file_mkdir_p(path); }
static char refused[4400];
static void listed_by_setup(const char *path);
// A refused folder is refused for good, so nobody waits for it; a file held for a moment is waited for.
static void test_sleep_ms(unsigned ms) { if (!refused[0]) plat_sleep_ms(ms); }
static int test_rename(const char *from, const char *to, int durable) {
    static int nth;   // refused: of the folder refused last: refused again at once when it is tried again, as one the game still reads is
    KILL_HERE();
    const char *b = getenv("XCX_TEST_BREAK"), *n = b ? strchr(b, ':') : NULL;
    if (refused[0] && !strcmp(refused, from)) return PLAT_FS_BUSY;
    refused[0] = 0;
    const char *name = strrchr(from, '/') + 1;
    for (const char *at = b && !strncmp(b, "stuck:", 6) ? b + 6 : NULL; at; at = strchr(at, ',') ? strchr(at, ',') + 1 : NULL)
        if (!strncmp(name, at, strcspn(at, ","))) {
            snprintf(refused, sizeof refused, "%s", from);
            listed_by_setup(from);
            return PLAT_FS_BUSY;
        }
    if (n && n[1] >= '0' && n[1] <= '9' && plat_fs_kind(from) != PLAT_FS_FILE &&
        (++nth == atoi(n + 1) || (strchr(n, '+') && nth == atoi(n + 1) + 1))) {
        if (!strncmp(b, "crash:", 6)) fflush(stdout), _Exit(77);
        snprintf(refused, sizeof refused, "%s", from);
        return PLAT_FS_BUSY;
    }
    return broken("busy:", from) ? PLAT_FS_BUSY : broken("fail:", from) ? PLAT_FS_ERROR : plat_fs_rename(from, to, durable);
}
static int test_write(const char *path, const void *data, size_t n) {
    if (killed()) plat_file_write(path, data, n / 2), fflush(stdout), _Exit(77);
    if (!broken("full:", path)) return plat_file_write(path, data, n);
    plat_file_write(path, data, n / 2);   // what a full disk leaves
    return 0;
}
static int test_write_atomic(const char *path, const void *data, size_t n) {
    KILL_HERE();
    static int late;
    if (broken("late:", path) && late++ < 3) return 0;
    static int again;   // the first write works, the next three don't, and catalog.txt can't be written
    if (broken("again:", path) && again++ % 4) return 0;
    if (getenv("XCX_TEST_BREAK") && !strncmp(getenv("XCX_TEST_BREAK"), "again:", 6) && strstr(path, "/catalog.txt")) return 0;
    return !broken("full:", path) && plat_file_write_atomic(path, data, n);
}
static int64_t test_disk_free(const char *path) {
    const char *left = getenv("XCX_TEST_FREE");
    return left ? atoll(left) : plat_disk_free(path);
}
static void cancel(void);
static int flushes;
static void scanner(void *f) {   // another program reads a file that was just written
    plat_sleep_ms(30);
    if (f) plat_file_close(f);
}
static int test_flush(const char *path) {
    flushes++;
    const char *b = getenv("XCX_TEST_BREAK");
    if (b && !strncmp(b, "flush-stop:", 11) && flushes == atoi(b + 11)) return cancel(), 1;   // by number: the disk lists the files in any order
    static int scanned;
    if (broken("scan:", path) && !scanned++) plat_thread_spawn(scanner, plat_file_open(path), "scanner", 0), plat_sleep_ms(2);
    static int held;
    return !broken("flush:", path) && !(broken("flush-late:", path) && held++ < 3) && plat_file_flush(path);
}
static int reads;
static PlatFile *watched;
static PlatFile *test_open(const char *path) {
    PlatFile *f = plat_file_open(path);
    if (f && broken("read-stop:", path)) watched = f;
    return f;
}
static int64_t test_pread(PlatFile *f, void *buf, size_t n, uint64_t at) {
    if (f == watched && f && !reads++) cancel();
    return plat_file_pread(f, buf, n, at);
}
static void test_close(PlatFile *f) {
    if (f == watched) watched = NULL;
    plat_file_close(f);
}
#define plat_file_open test_open
#define plat_file_pread test_pread
#define plat_file_close test_close
#define plat_file_flush test_flush
#define plat_sleep_ms test_sleep_ms
#define plat_fs_rename test_rename
#define plat_fs_unlink test_unlink
#define plat_fs_rmdir test_rmdir
#define plat_file_mkdir_p test_mkdir_p
#define plat_file_write test_write
#define plat_file_write_atomic test_write_atomic
#define plat_disk_free test_disk_free
#include "../runtime/mod_mark.c"
#include "../runtime/mod_journal.c"
#include "../runtime/mod_library.c"
#include "../runtime/mod_ids.h"   // MOD_VARIANT_PATH, for the variants stub

static int listed_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)kind; (void)size;
    char path[4400];
    if (!strncmp(name, getenv("XCX_TEST_LISTED"), strlen(getenv("XCX_TEST_LISTED")))) join(path, sizeof path, ctx, name), rm_tree(path);
    return 1;
}
static void listed_by_setup(const char *path) {
    static int done;
    char dir[4400];
    snprintf(dir, sizeof dir, "%s", path);
    *strrchr(dir, '/') = 0;
    if (getenv("XCX_TEST_LISTED") && !done++) plat_fs_list(dir, listed_entry, dir);
}

// XCX_TEST_STOP_AT=<words>: the player cancels when the library logs a line with these words, once.
static void cancel(void) {
    ModLibSetStatus s;
    modlib_set_status(&s);
    modlib_stop(s.serial);
}
void rt_log(const char *fmt, ...) {
    static int done;
    if (getenv("XCX_TEST_LOG")) {   // everything the log would have
        va_list va;
        va_start(va, fmt);
        printf("log "), vprintf(fmt, va), printf("\n");
        va_end(va);
        return;
    }
    const char *at = getenv("XCX_TEST_STOP_AT");
    if (at && !done && strstr(fmt, at)) done = 1, cancel();
    if (strstr(fmt, "looking at the")) {   // a start that takes a moment says so first
        va_list va;
        va_start(va, fmt);
        vprintf(fmt, va), printf("\n");
        va_end(va);
    }
}
void rt_mods_shutdown(void) {}
// XCX_TEST_SWITCHES: the safe start hears of a change, and whether the data mods were read again since the one before ("heard 0").
static uint32_t read_before;
void mod_safestart_switched(void) {
    const uint32_t now = romfs_mods_generation();
    if (getenv("XCX_TEST_SWITCHES")) printf("heard %d\n", now != read_before);
    read_before = now;
}
// A co-op room (runtime/online_route.c stands behind mod_room_on) and what a mod's folder says of co-op, from its mod.json. The steps "room on",
// "room off", and "room late": one that opens right after the next look at it, as while a switch is under way.
static int room, room_looks;
int mod_room_on(void) { return room == 1 || (room == 2 && room_looks++); }
int mod_room_never(const char *folder) {
    char path[4300];
    uint64_t n = 0;
    snprintf(path, sizeof path, "%s/%s/mod.json", getenv("XCX_MOD_DIR"), folder);
    char *text = (char *)plat_file_read(path, &n);
    const int never = text && strstr(text, "\"coop\": \"never\"");
    free(text);
    return never;
}
// runtime/mod_state.c's: this game has every capability but these
int mod_capability_on(const char *name) { return strcmp(name, "globe") && strcmp(name, "from-the-future"); }
void (*test_on_fetch)(const char *url);   // tests/mod_auto_update_check.c
const char *mod_fetch(const char *url, const char *path, uint64_t max, void (*progress)(uint64_t, uint64_t, void *),
                      void *ctx) {
    // XCX_TEST_SERVE: a folder that stands in for the library's address; without it nothing is reached
    (void)progress; (void)ctx;
    const char *served = getenv("XCX_TEST_SERVE");
    if (!served || strncmp(url, LIBRARY, sizeof LIBRARY - 1)) return "offline";
    if (!test_on_fetch) {   // it would begin the catalog's own first look
        ModLibStatus st;
        modlib_status(&st);
        printf("during %d\n", st.last_reason);
        printf("kinds during %d %d\n", st.job_kind, st.last_kind);
    }
    char from[4200];
    snprintf(from, sizeof from, "%s/%s", served, url + sizeof LIBRARY - 1);
    printf("fetched %s\n", url + sizeof LIBRARY - 1);
    static int stale, lists;   // XCX_TEST_ONE_LIST: the list is out of reach after its first reading, as when the connection is gone
    if (strstr(url, "index") && getenv("XCX_TEST_ONE_LIST") && lists++) return "offline";
    if (getenv("XCX_TEST_STALE") && strstr(from, "index-4.json") && !stale++) strcpy(strstr(from, "index-4.json"), "index-4.old.json");
    uint64_t n = 0;
    uint8_t *data = plat_file_read(from, &n);
    const char *err = !data ? "HTTP 404" : n > max ? "the file is larger than the library says"
                    : !plat_file_write(path, data, n) ? "not written" : NULL;
    free(data);
    return err;
}
// XCX_TEST_STOP=<name>: the player cancels while a file whose address ends so downloads. XCX_TEST_UNSERVED=<name>: it is out of reach the
// first time.
static int ends(const char *s, const char *tail) {
    const size_t n = strlen(s), m = tail ? strlen(tail) : 0;
    return m && n >= m && !strcmp(s + n - m, tail);
}
const char *mod_fetch_ex(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx, FetchJob *job) {
    static int missed;
    if (test_on_fetch) test_on_fetch(url);
    if (ends(url, getenv("XCX_TEST_STOP"))) cancel();
    if (job && job->stop && *job->stop) return MOD_FETCH_STOPPED;
    if (ends(url, getenv("XCX_TEST_UNSERVED")) && !missed++) return "offline";
    const char *err = mod_fetch(url, path, max, progress, ctx);
    if (!err) progress(max, max, ctx);
    return err;
}
_Thread_local const volatile int *mod_zip_stop;
// One entry, as large as XCX_TEST_UNPACKED says; weak, as a test may link the real mod_zip.c.
__attribute__((weak)) const char *mod_zip_walk(const uint8_t *zip, size_t n, int (*each)(const ModZipItem *item, void *ctx), int (*put)(const uint8_t *data, size_t n, void *ctx), void *ctx) {
    (void)zip, (void)put;
    const char *size = getenv("XCX_TEST_UNPACKED");
    each(&(ModZipItem){0, "a", size ? strtoull(size, NULL, 10) : n, 0}, ctx);
    return NULL;
}
static const char *unpack_lines(const uint8_t *zip, size_t n, const char *dir, int game_only) {
    // no archive: for each file a line with its size and its path, then its bytes
    for (const uint8_t *p = zip, *end = zip + n; p < end;) {
        char rel[256], path[4400];
        int size, at;
        if (sscanf((const char *)p, "%d %255[^\n]%n", &size, rel, &at) != 2) return "not in this test";
        snprintf(path, sizeof path, "%s/%s", dir, rel);
        int taken = !game_only || !strncmp(rel, "romfs/", 6);
        for (size_t i = 0; i < sizeof MOD_ZIP_BESIDE / sizeof *MOD_ZIP_BESIDE; i++) taken |= !strncmp(rel, MOD_ZIP_BESIDE[i], strlen(MOD_ZIP_BESIDE[i]));
        if (!taken) { p += at + 1 + size; continue; }
        *strrchr(path, '/') = 0;
        plat_file_mkdir_p(path);
        snprintf(path, sizeof path, "%s/%s", dir, rel);
        if (broken("unpack-stop:", path)) cancel();
        if (mod_zip_stop && *mod_zip_stop) return "stopped";
        if (!plat_file_write(path, p + at + 1, (size_t)size)) return "not written";
        p += at + 1 + size;
    }
    return NULL;
}
const char *mod_zip_unpack_romfs(const uint8_t *zip, size_t n, const char *dir) { return unpack_lines(zip, n, dir, 0); }
const char *mod_zip_unpack_game_files(const uint8_t *zip, size_t n, const char *dir) { return unpack_lines(zip, n, dir, 1); }
// No game archive here: data tables two mods have are served from the top mod, as when they can't be merged.
#include "../runtime/bdat_merge.h"
int bdat_merge_serve(const char *mount, const char *key, const BdatModFiles *mods, int n, char *out, size_t cap) {
    (void)mount; (void)key; (void)mods; (void)n; (void)out; (void)cap;
    return 0;
}

int bdat_merge_serve_whole(const char *mount, const char *key, const BdatModFiles *mods, int n, char *out,
                           size_t cap) {   // nor placement files
    (void)mount; (void)key; (void)mods; (void)n; (void)out; (void)cap;
    return 0;
}
// No built-in mods here (runtime/builtin_mods.c).
int builtin_mods_waiting(const char *id) { (void)id; return 0; }
int builtin_mods_moved(const char *id) { return !strcmp(id, "target-lines"); }   // one of our ids
int builtin_mods_ships(const char *id) { return builtin_mods_moved(id); }
int builtin_mods_ours(const char *id) {   // but the one XCX_MOD_SCAN_OURS names
    const char *ours = getenv("XCX_MOD_SCAN_OURS");
    return ours && !strcmp(ours, id);
}
int builtin_mods_file(const char *id, const char *path, const unsigned char **data, size_t *size) {
    (void)id; (void)path; (void)data; (void)size;
    return 0;
}
// No mod.json hand-out here (runtime/mod_ids.c): no mod's numbers move.
int mod_ids_moved(const char *mod, uint32_t kinds) {
    (void)mod;
    (void)kinds;
    return 0;
}
int mod_ids_set_of(uint32_t number, char *folder, size_t fcap, char *name, size_t ncap) {   // nor a region set's
    (void)number;
    (void)folder;
    (void)fcap;
    (void)name;
    (void)ncap;
    return 0;
}
void mod_ids_sets_start(void) {}
int mod_ids_rows_waiting(const char *mod, uint32_t *tables, int cap) {
    (void)mod;
    (void)tables;
    (void)cap;
    return 0;
}
void mod_ids_rows_end(const uint32_t *tables, const uint32_t *ends, int n, uint32_t gen) {
    (void)tables;
    (void)ends;
    (void)n;
    (void)gen;
}
uint32_t bdat_merge_name_hash(const char *s, size_t n) {
    (void)s;
    (void)n;
    return 0;
}
int bdat_merge_settle_rows(const char *mount, const char *key, const BdatModFiles *mods, int n, uint32_t *tables,
                           uint32_t *ends_out, int *nt, int cap) {
    (void)mount;
    (void)key;
    (void)mods;
    (void)n;
    (void)tables;
    (void)ends_out;
    (void)nt;
    (void)cap;
    return 1;
}
// nor a merge made ahead for the next start
// No requirements here (runtime/mod_state.c's mod_requires_unmet): every mod on is loaded.
int mod_capabilities_ready(void) { return 1; }
int mod_requires_unmet(const char *folder, char *why, size_t cap) {
    char path[4300];
    snprintf(path, sizeof path, "%s/%s/mod.json", romfs_mods_dir(), folder);
    char *text = getenv("XCX_TEST_LACKS") ? (char *)plat_file_read(path, &(uint64_t){0}) : NULL;   // but the one named there, for a mod whose mod.json has the word
    const int lacks = text && strstr(text, getenv("XCX_TEST_LACKS"));
    free(text);
    if (why && cap) snprintf(why, cap, "%s", lacks ? getenv("XCX_TEST_LACKS") : "");
    return lacks;
}
// nor any mod checked for numbers (runtime/mod_strict.c)
int mod_strict_refused(const char *folder, char *why, size_t cap, int *later) {
    (void)folder; (void)why; (void)cap;
    if (later) *later = 0;
    return 0;
}
// nor any mod all or nothing (runtime/mod_whole.c)
const char *mod_whole_game_version(void) { return "2.0.0"; }
int mod_whole_reason(int unmet, const char *why, char *out, size_t cap) {
    (void)unmet, (void)why, (void)out, (void)cap;
    return 0;
}
int mod_whole_refused(const char *folder, char *why, size_t cap, int *later, int files) {
    (void)folder; (void)files;
    if (why && cap) why[0] = 0;
    if (later) *later = 0;
    return 0;
}
// nor variants (runtime/mod_state.c)
// No settings pages here (runtime/mod_state.c, runtime/mod_data_pages.c): no value the next start would take otherwise.
void mod_state_ask_next(int on) { (void)on; }
BdatSetting *mod_state_setting_values(const char *folder, int *n) {
    (void)folder;
    *n = 0;
    return NULL;
}
uint32_t mod_data_pages_version(void) { return 0; }
int mod_state_variants(const char *folder, char (*romfs)[MOD_VARIANT_PATH], int cap, char *why, size_t wcap) {
    (void)folder, (void)romfs, (void)cap;
    if (why && wcap) why[0] = 0;
    return 0;
}
int mod_state_variant_dir(const char *dir, const char *folder, const char *romfs) {
    (void)dir, (void)folder, (void)romfs;
    return 0;
}
int bdat_merge_prepare(const char *mount, const char *key, const BdatModFiles *mods, int n) {
    (void)mount; (void)key; (void)mods; (void)n;
    return 0;
}
void bdat_merge_next_clear(void) {}
// the test hooks are off here (XCX_ROMFS_TRACE's call sits behind TEST_HOOKS_ON())
int g_test_hooks;
void test_romfs_trace(const char *key) { (void)key; }

// no xcx.ini: merging automatically stays off
#include "../runtime/cfg.h"
int cfg_bool(const char *name) { (void)name; return 0; }
void cfg_set(const char *name, const char *value) { (void)name; (void)value; }
int cfg_save(void) { return 1; }

const char *romfs_mount_name(void) { return "rom"; }
// romfs_mods.c's diagnostics (XCX_TRACE=fs) call into the runtime; never on in this test.
const char *cfg_get(const char *name) { (void)name; return NULL; }
void fs_trace(const char *what, const char *path) { (void)what; (void)path; }
const RtLoaded *ldr_module(int i) { (void)i; return NULL; }
int ldr_count(void) { return 0; }
const char *ldr_describe(uint64_t a, char *buf, int n) { (void)a; (void)n; return buf; }
Cpu *kern_cpu(void) { return NULL; }
// simulated online's own text file (sim_text.c): not one this test looks up
int sim_text_wanted(const char *key) { (void)key; return 0; }
void sim_text_note_key(const char *key) { (void)key; }
int sim_text_language(const char *key) { (void)key; return -1; }
int sim_text_serve(const char *key, const char *mount, const char *base, char *out, size_t cap) {
    (void)key; (void)mount; (void)base; (void)out; (void)cap;
    return 0;
}
int map_overlay_claims(const char *key) { (void)key; return 0; }   // no map pieces in this test
void file_patch_forget(void) {}
int file_patch_serve(const char *key, const char *patch_host, const char *mod, int lower, char *out, size_t cap) {
    (void)key, (void)patch_host, (void)mod, (void)lower, (void)out, (void)cap;
    return 0;   // no file patches in this test
}

static void print_ask(void) {
    ModLibAsk a;
    static const char *const why[] = {"", "other", "hand", "changed", "unknown"};
    if (modlib_ask(&a)) printf("ask %s %s %s|%s %s %s\n", why[a.why], a.name, a.version, a.old_name, a.old_author, a.old_version);
}

// The files of start-files: "bad..." can't be read, "odd..." is no mod, "stop..." is canceled meanwhile.
static const char *fill(void *ctx, int i, const char *staged, int *why) {
    const char *id = ((ModLibRow *)ctx)[i].id;
    char path[4300];
    printf("fill %s\n", id);
    if (!strncmp(id, "bad", 3)) return *why = MODLIB_WHY_BAD_FILE, "the archive is damaged";
    if (!strncmp(id, "stop", 4)) {
        ModLibSetStatus s;
        modlib_set_status(&s);
        modlib_stop(s.serial);
        printf("stopping %d\n", modlib_stopping());
    }
    modlib_progress(1, 2);
    snprintf(path, sizeof path, "%s/%s", staged, strncmp(id, "odd", 3) ? "romfs" : "stuff");
    plat_file_mkdir_p(path);
    snprintf(path + strlen(path), sizeof path - strlen(path), "/file.txt");
    return plat_file_write(path, id, strlen(id)) ? NULL : "not written";
}

static int good(const char *parent, const char *id) {   // by the mod's id first, as mod_safestart_ran_good: two mods can have the same mark
    const char *g = getenv("XCX_TEST_GOOD");
    const size_t n = strlen(id);
    return g && !strncmp(g, id, n) && g[n] == ' ' && strtoull(g + n, NULL, 16) == mod_mark(parent, id);
}

static int print_folder(const char *name, int kind, uint64_t size, void *ctx) {   // what a start has in the mods folder before it reads the mods
    (void)size, (void)ctx;
    if (kind == PLAT_FS_DIR && name[0] != '.') printf("at start %s\n", name);
    return 1;
}

int main(int argc, char **argv) {
    if (getenv("XCX_TEST_VERSIONS")) {
        char *text = (char *)plat_file_read(getenv("XCX_TEST_VERSIONS"), &(uint64_t){0});
        for (char *p = text, *e; p && (e = strchr(p, '\n')); p = e + 1) {
            *e = 0;
            char *tab = strchr(p, '\t');
            *tab = 0;
            printf("newer %d\n", version_newer(p, tab + 1));
        }
        return 0;
    }
    // XCX_TEST_START: the start of the game first (mod_journal.h): "swap", or "finish" in a run that begins no change. XCX_TEST_GOOD=<id> <mark, hex>:
    // the mod, and the mark of its version, that ran in the last good start
    const char *begin = getenv("XCX_TEST_START");
    mod_journal_good(good);
    mod_journal_whole(modlib_version_whole);
    if (getenv("XCX_TEST_VERSIONS_MAX")) g_versions_max = strtoull(getenv("XCX_TEST_VERSIONS_MAX"), NULL, 10);   // bytes the kept versions may take
    if (begin) {
        const uint64_t from = plat_now_ms();
        mod_journal_start(root(), !strcmp(begin, "swap"), modlib_placed), modlib_put_back(), mod_journal_runs(root());
        printf("start took %llu\n", (unsigned long long)(plat_now_ms() - from));
        plat_fs_list(root(), print_folder, NULL);
        char id[65];
        for (int i = 0, why; (why = mod_journal_damaged_at(i, id)); i++) printf("left %s %d\n", id, why);
    }
    const char *hold = getenv("XCX_TEST_HOLD");
    if (hold && !plat_file_open(hold)) printf("not held\n");   // never closed
    if (getenv("XCX_TEST_PUT_BACK")) modlib_put_back();   // the start of the game
    if (getenv("XCX_TEST_CLEANUP")) cleanup(0);
    normalise();
    rescan();
    for (int i = 0; i < view.nnotes; i++) printf("note %d %s\n", view.notes[i].error, view.notes[i].text);
    ModLibNote copy[MODLIB_NOTES];
    int copied = 0;
    uint64_t seen = 0;
    started = 1;   // no library thread
    if (!modlib_notes(copy, &copied, &seen) || modlib_notes(copy, &copied, &seen)) printf("the notes are not copied once\n");
    for (int i = 0; i < copied; i++) printf("what %d|%s|%s\n", copy[i].kind, copy[i].name, copy[i].more);
    started = 0;
    for (int i = 0; i < view.count; i++) printf("row %s %s %s\n", view.rows[i].id, view.rows[i].kind, view.rows[i].name);
    for (int i = 0; i < view.count; i++) if (view.rows[i].over_limit) printf("over %s\n", view.rows[i].id);
    for (int i = 0; i < view.count; i++) if (view.rows[i].builtin) printf("ours %s, no files %d\n", view.rows[i].id, view.rows[i].no_files);
    printf("hidden %d\n", view.hidden);
    if (getenv("XCX_MOD_SCAN_INSTALL")) {   // from the library: refused, or a job of its own thread
        modlib_install(getenv("XCX_MOD_SCAN_INSTALL"));
        printf("install %d %s\n", started, view.message);
    }
    if (getenv("XCX_MOD_INDEX")) {
        authors_thread(NULL);
        printf("authors %d\n", authors_view.state);
        for (int i = 0; i < authors_view.count; i++)
            printf("author %s|%s\n", authors_view.rows[i].author, authors_view.rows[i].name);
    }
    if (getenv("XCX_MODLIB_SCRIPT")) {
        started = 1;   // read here: modlib_status starts no reading of its own
        load_index();
        printf("index %d %s\n", view.index_ok, view.message);
        printf("index reason %d\n", index_reason);
        for (int i = 0; i < index_count; i++) {
            const ModLibRow *r = &index_entries[i].row;
            static char page[PAGE_MAX + 1];
            printf("entry %s %s %d %s|%s|%d\n", r->id, r->kind, r->manual, r->unmet, r->cover.url, r->gallery_count);
            if (r->cover.url[0]) printf("cover %s %llu %s\n", r->id, (unsigned long long)r->cover.size, r->cover.sha256);
            if (r->no_files) printf("nofiles %s\n", r->id);
            if (modlib_page(r->id, page, sizeof page)) printf("page %s %s\n", r->id, page);
            char requires[MODLIB_REQUIRES_CAP];
            if (modlib_requires(r->id, requires)) printf("needs %s %s", r->id, requires);
        }
        char steps[1024];
        snprintf(steps, sizeof steps, "%s", getenv("XCX_MODLIB_SCRIPT"));
        for (char *s = strtok(steps, ";"); s; s = strtok(NULL, ";")) {
            char verb[16] = "", id[65] = "";
            sscanf(s, " %15s %64s", verb, id);
            if (!strcmp(verb, "listed")) {   // the rows with the library's list read
                rescan();
                for (int i = 0; i < view.count; i++) printf("listed %s %d %d%d\n", view.rows[i].id, view.rows[i].page_update, view.rows[i].update, view.rows[i].manual);
            }
            else if (!strcmp(verb, "changes")) {   // changes <id>: where its CHANGELOG.md is, and its size
                ModLibFile f;
                if (modlib_file(id, "CHANGELOG.md", &f)) printf("changes %s %llu %s\n", f.url, (unsigned long long)f.size, f.sha256);
                else printf("changes none\n");
            }
            else if (!strncmp(verb, "switch-", 7)) {
                printf("switched %s %d\n", id, modlib_set_enabled(id, !strcmp(verb, "switch-on")));
                printf("refusal %d\n", modlib_refusal());
                printf("read once %d\n", modlib_refusal());
            }
            else if (!strcmp(verb, "room")) room = !strcmp(id, "on") ? 1 : !strcmp(id, "late") ? 2 : 0, room_looks = 0;
            else if (!strcmp(verb, "about")) {
                rescan();
                for (int i = 0; i < view.count; i++)
                    if (!strcmp(view.rows[i].id, id)) printf("about %s|%s\n", id, view.rows[i].description);
            }
            else if (!strcmp(verb, "waits")) {
                rescan();
                for (int i = 0; i < view.count; i++) {
                    const ModLibRow *r = &view.rows[i];
                    if (r->installed) printf("waits %s %s %d%s %d%s %d on %d\n", r->id, r->have_version, r->waits, r->wait_version, r->kept, r->kept_version, r->update, r->enabled);
                }
            }
            else if (!strcmp(verb, "mark")) printf("mark %s %llx\n", id, (unsigned long long)mod_mark(root(), id));
            else if (!strcmp(verb, "part")) {   // what library.ini says of a part of an entry
                rescan();
                for (int i = 0; i < view.count; i++)
                    if (!strcmp(view.rows[i].id, id)) printf("part %s|%s|%s|%s\n", id, view.rows[i].group, view.rows[i].part, view.rows[i].includes);
            }
            else if (!strncmp(verb, "start", 5)) {   // on the library's thread, as the menu does it
                ModLibStatus st;
                if (!strcmp(verb, "start-remove")) modlib_remove(id);
                else if (!strcmp(verb, "start-group")) modlib_remove_group(id);
                else if (!strcmp(verb, "start-list")) modlib_refresh();
                else if (!strcmp(verb, "start-yes") || !strcmp(verb, "start-no")) modlib_answer(verb[6] == 'y');
                else if (!strcmp(verb, "start-stop")) cancel();
                else if (!strcmp(verb, "start-set")) {   // start-set <a>,<b>,...: a set
                    char ids[MODLIB_SET_MAX][65] = {""}, all[1024] = "";
                    int n = 0;
                    sscanf(s, " %*s %1023s", all);
                    for (char *p = all, *e; p && n < MODLIB_SET_MAX; p = e ? e + 1 : NULL) {
                        e = strchr(p, ',');
                        snprintf(ids[n++], 65, "%.*s", e ? (int)(e - p) : 64, p);
                    }
                    printf("set started %d\n", modlib_install_set((const char (*)[65])ids, n) != 0);
                }
                else if (!strcmp(verb, "start-files")) {   // start-files <a>,<b>,...: mods this program has the files of
                    static ModLibRow rows[MODLIB_SET_MAX];
                    int n = 0;
                    memset(rows, 0, sizeof rows);
                    for (char *at = id, *next; at && n < MODLIB_SET_MAX; at = next, n++) {
                        ModLibRow *r = &rows[n];
                        if ((next = strchr(at, ','))) *next++ = 0;
                        snprintf(r->id, sizeof r->id, "%s", at), snprintf(r->name, sizeof r->name, "The %s", at);
                        strcpy(r->kind, "romfs"), strcpy(r->version, "3"), strcpy(r->source, "archive");
                        if (!strchr(at, '.')) continue;   // <entry>.<part>
                        snprintf(r->group, sizeof r->group, "%.*s", (int)strcspn(at, "."), at);
                        snprintf(r->part, sizeof r->part, "%s", strchr(at, '.') + 1);
                        strcpy(r->group_name, "An\nentry"), memset(r->includes, 'i', sizeof r->includes - 1);
                    }
                    printf("files started %d\n", modlib_install_files(rows, n, fill, rows) != 0);
                }
                else modlib_install(id);
                modlib_status(&st);
                if (st.state != MODLIB_IDLE) printf("kinds started %d %d\n", st.job_kind, st.last_kind);
                do plat_sleep_ms(2), modlib_status(&st); while (st.state != MODLIB_IDLE);
            } else run_script(s);
            print_ask();
            ModLibSetStatus ss;
            modlib_set_status(&ss);
            printf("set %d at %d of %d %s %d\n", ss.state, ss.at, ss.n, ss.id, ss.why);
            if (ss.stays) printf("stays %d\n", ss.stays);
            printf("message %d %s\n", view.message_error, view.message);
            printf("last %s %d %d\n", last_id, last_outcome, last_reason);
            printf("kinds after %d %d\n", job_kind, last_kind);
        }
        rescan();
        printf("not listed %d\n", view.hidden);
        for (int i = 0; i < view.count; i++) if (view.rows[i].update) printf("update %s\n", view.rows[i].id);
        for (int i = 0; i < view.count; i++)
            printf("after %s %s %d %d\n", view.rows[i].id, view.rows[i].kind, view.rows[i].installed, view.rows[i].enabled);
    }
    if (getenv("XCX_MOD_PARSE3")) {   // parse_index on that format 3 file: "parts <id>|<part names>" per entry, and
        // "texts <id>|<name>|<author>|<version>|<description>|<its files: name, file, description>...", "\n" as "/"
        uint64_t n = 0;
        char *text = (char *)plat_file_read(getenv("XCX_MOD_PARSE3"), &n);
        static Entry parsed[MODLIB_ROWS];
        int over, m = text ? parse_index(text, (size_t)n, parsed, MODLIB_ROWS, 3, &over) : -1;
        printf("parsed %d\n", m);
        for (int i = 0; i < m; i++) {
            const ModLibRow *r = &parsed[i].row;
            printf("parts %s|%s\n", r->id, r->part_names);
            char texts[4096];
            int at = snprintf(texts, sizeof texts, "%s|%s|%s|%s|%.500s", r->id, r->name, r->author, r->version, r->description);
            for (int k = 0; k < parsed[i].nown && at < 3000; k++)
                at += snprintf(texts + at, sizeof texts - (size_t)at, "|%s|%s|%s", parsed[i].own[k].name, parsed[i].own[k].file, parsed[i].own[k].description);
            for (char *c = texts; *c; c++) *c = *c == '\n' ? '/' : *c;
            printf("texts %s\n", texts);
            printf("pics %s|%s|%d", r->id, r->cover.url, r->gallery_count);
            for (int k = 0; k < r->gallery_count; k++) printf("|%s", r->gallery[k].url);
            printf("\n");
        }
    }
    if (getenv("XCX_MOD_SCAN_ON")) {   // turns that mod on as the Mods tab does: the outcome line, and enabled.txt after
        set_enabled_now(getenv("XCX_MOD_SCAN_ON"), 1);
        printf("message %d %s\n", view.message_error, view.message);
        printf("refusal %d\n", modlib_refusal());
    }
    if (flushes) printf("flushes %d\n", flushes);
    if (reads) printf("reads %d\n", reads);
    if (argc > 2) {
        char out[4200] = "";
        romfs_mods_set(argv[1], 1);
        int found = romfs_mod_file(argv[2], out, sizeof out);
        printf("lookup %d %s\n", found, out);
    }
    return 0;
}
