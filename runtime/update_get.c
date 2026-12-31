// In-game updates, the download and the switch: update_get.h says what it does and which files it keeps. One worker
// thread at a time does the slow parts (download, checksum, unpack, removing old packages); the screens only read
// upg_status snapshots, and nothing here touches the network on the main or render thread.
#include "update_get.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif
#include "coop_couch.h"
#include "host.h"
#include "mod_fetch.h"
#include "mod_json.h"
#include "mod_zip.h"
#include "platform/platform.h"
#include "sha256.h"

#define UPG_PATH 4400
#define UPG_READY_FILE "xcx-ready.json"       // in a package that is whole and checked: it installs at the next quit
#define UPG_STARTED_FILE "xcx-started.json"   // written, with the time, as the game starts the helper from it
// A started package with no answer from its helper (result.json) counts as tried after this long: the helper was
// refused (another helper ran) or ended without writing (killed, power cut). Its longest run is a 10 minute wait for
// the game and a rebuild of some minutes.
#define UPG_HELPER_SECONDS (2 * 3600)
// Room the update needs on the game's disk, besides the download: the unpacked package (Windows: about 3.7 times the
// zip, so 4) and the helper's rebuild (the new exe and its build files before the old ones go).
#define UPG_UNPACK_FACTOR 4
#define UPG_BUILD_ROOM ((uint64_t)2 << 30)
#define UPG_MAX_ASSET ((uint64_t)2 << 30)   // a package the release lists bigger than this is refused (no size: the cap)
#define UPG_BUF (1 << 16)                    // bytes per read when copying a test file and computing the checksum
// The background build: Setup's --stage into update/staged, its mark, and the file that asks it to stop
// (installer/update.py StageWatch). The game removes the stop file before each start.
#define UPG_STAGE_DIR "staged"
#define UPG_STAGE_GONE "staged.old"   // a staging on its way out: removed on a thread, or by the next start
#define UPG_STAGE_DROP "staged.drop"  // there while the staging waits for its helper to end before it goes: a game
                                      // that quits first leaves the removal to the next start
#define UPG_STAGE_MARK "xcx-stage.json"
#define UPG_STAGE_STOP "stage.stop"
#define UPG_STAGE_LOOK_MS 500     // upg_stage_tick looks this often
#define UPG_STAGE_BUSY_MS 10000   // after "busy" (another helper still ends), the next try waits this long,
                                  // doubled for each busy end in a row up to 32 times (about 5 minutes)
#define UPG_STAGE_NO_START (-1000)   // upg_stage_ended_locked's code for a helper that could not be started
#define UPG_STAGE_BUSY_MAX 8      // tries again after a busy end, in a row; the next one counts as failed (~20 min)
// Jobs for a build the player keeps going in the world: a quarter of the logical processors, at least one (a Steam
// Deck: 2 of 8). The helper also runs at the lowest priority, so the game's threads come first; fewer jobs keep the
// memory, the caches and the heat it adds small too. At the title screen Setup picks (cores and memory).
static unsigned upg_stage_game_jobs(void) { unsigned n = plat_cpu_count() / 4; return n > 1 ? n : 1; }
#define UPG_STAGE_GAME_JOBS() upg_stage_game_jobs()

static PlatMutex g_upg_mu;
static UpgStatus g_upg_st;          // under g_upg_mu
// The player stopped the work that runs. Set under g_upg_mu, read by the worker between reads without it: a stale read
// only means one more 64 KB step before it stops.
static volatile int g_upg_stop;
static bool g_upg_running;          // a download worker runs (under g_upg_mu)
static int g_upg_cleaners;          // threads removing old or dropped packages (under g_upg_mu): a download waits for 0
static char g_upg_tried[32];        // the start found this version's install ended without it (under g_upg_mu)
static bool g_upg_restart_asked;    // Restart and update closed the game (under g_upg_mu): a quit that can't start the
                                    // helper restarts the game instead of leaving it closed
static bool g_upg_scanned;          // the update folder was looked at for a ready package (under g_upg_mu)
static UpdAsset g_upg_asset;        // the package the worker fetches
static char g_upg_dir[UPG_PATH];    // <game>/update; tests set it first
static const char *g_upg_installed_test;   // tests: the installed version instead of rt_port_version
// The background build (all under g_upg_mu; the stage fields of g_upg_st are its public side)
static PlatProc *g_stage_proc;      // the --stage helper this run started, while it runs
static bool g_stage_starting;       // a thread is starting that helper (upg_stage_spawn_thread): it counts as running
static char g_stage_run_ver[32];    // the version that helper builds
static char g_stage_ver[32];        // the version g_upg_st.stage is about ("" = look again)
static bool g_stage_stop_sent;      // the helper that runs was asked to stop
static bool g_stage_stop_ok;        // and the stop file was written (else each look tries again)
static bool g_stage_run_jobs;       // that helper got --jobs (started in the world)
static int64_t g_stage_result_was;  // result.json's last write as the helper started (-1: none): unchanged = not its own
static char g_stage_drop_ver[32];   // dropped while its helper ran from that package: removed once it ended
static bool g_stage_purge;          // its staging goes too, once the helper ended (upg_stage_purge_locked)
static bool g_withdrawn_new;        // g_upg_st.withdrawn was set and the UI has not been told
static uint64_t g_stage_next_ms;    // upg_stage_tick's next look
static uint64_t g_stage_retry_ms;   // no start before this (after a busy refusal)
static unsigned g_stage_busy;       // busy ends in a row (UPG_STAGE_BUSY_MS)
static bool g_stage_done_new;       // a build finished in this run and the UI has not been told
static bool g_rollback_kept;        // the scan found update/previous/ and the Setup that made the switch (setup-<installed>)
static bool g_rollback_asked;       // Go back was pressed: the quit runs --rollback
static int g_rollback_known = -1;   // upg_rollback_offered's answer, worked out once per run (-1: not yet)
static char g_rollback_ver[32];     // and the kept version

// ---- small helpers

static void upg_dir_once(void) {
    if (!g_upg_dir[0]) upd_folder(g_upg_dir, sizeof g_upg_dir);
}

static void upg_have(char *out, size_t n) {
    if (g_upg_installed_test) snprintf(out, n, "%s", g_upg_installed_test);
    else upd_installed(out, n);
}

// Whether name ends with suffix, ignoring case.
static bool upg_ends_with(const char *name, const char *suffix) {
    size_t n = strlen(name), k = strlen(suffix);
    if (n < k) return false;
    for (size_t i = 0; i < k; i++) {
        char a = name[n - k + i], b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

// A version as it may appear in a folder name: digits and dots only ("0.2.1"), or with a candidate's number behind
// them ("0.3.0-rc2"); false for anything else.
static bool upg_plain_version(const char *v) {
    if (!*v || strlen(v) >= 32) return false;
    const char *c = v + strspn(v, "0123456789.");
    if (c > v && !strncmp(c, "-rc", 3) && c[3]) c += 3 + strspn(c + 3, "0123456789");
    return !*c;
}

static void upg_rm_dir(const char *path);
static int upg_rm_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    char p[UPG_PATH];
    if ((size_t)snprintf(p, sizeof p, "%s/%s", (const char *)ctx, name) >= sizeof p) return 1;
    if (kind == PLAT_FS_DIR) upg_rm_dir(p);
    else if (kind == PLAT_FS_LINK) { if (plat_fs_unlink(p)) plat_fs_rmdir(p); }   // a link itself, never what it points to
    else plat_fs_unlink(p);
    return 1;
}
// A folder the listing says is one: what is in it, then the folder.
static void upg_rm_dir(const char *path) {
    plat_fs_list(path, upg_rm_entry, (void *)path);
    plat_fs_rmdir(path);
}
// Removes a folder and everything in it (links are removed, not followed). Quiet: what can't go stays.
static void upg_rm_tree(const char *path) {
    int kind = plat_fs_kind(path);
    if (kind == PLAT_FS_MISSING) return;
    if (kind != PLAT_FS_DIR) { if (plat_fs_unlink(path)) plat_fs_rmdir(path); return; }
    upg_rm_dir(path);
}

static void upg_set(UpgState s, uint64_t done, uint64_t total) {
    plat_mutex_lock(&g_upg_mu);
    g_upg_st.state = s;
    g_upg_st.done = done;
    g_upg_st.total = total;
    plat_mutex_unlock(&g_upg_mu);
}

static void upg_drop_locked(const char *ver);
static void upg_finish(UpgState s, UpgError e, const char *detail, uint64_t need) {
    char dl[UPG_PATH];
    snprintf(dl, sizeof dl, "%s/download", g_upg_dir);
    plat_fs_rmdir(dl);   // the download's folder, when nothing is left in it
    plat_mutex_lock(&g_upg_mu);
    if (s == UPG_READY && g_upg_stop) {   // stopped after the worker's last look: the finished package goes all the same
        upg_drop_locked(g_upg_st.version);
        s = UPG_IDLE;
        e = UPG_ERR_CANCELLED;
    }
    g_upg_st.state = s;
    g_upg_st.error = e;
    g_upg_st.need = need;
    g_upg_running = false;
    char ver[sizeof g_upg_st.version];
    memcpy(ver, g_upg_st.version, sizeof ver);
    plat_mutex_unlock(&g_upg_mu);
    if (s == UPG_READY) rt_log("update: %s is ready; it installs when the game quits", ver);
    else if (e == UPG_ERR_CANCELLED) rt_log("update: stopped");
    else if (e) rt_log("update: the download of %s failed: %s", ver, detail ? detail : "");
}

// ---- the asset

const UpdAsset *upg_asset(const UpdRelease *r) {
    if (!r) return NULL;
    for (int i = 0; i < r->asset_count; i++) {
        const UpdAsset *a = &r->assets[i];
        if (!a->sha256[0] || !a->url[0]) continue;   // no digest: nothing to check it by, so not offered
        if (a->size > UPG_MAX_ASSET) continue;
        // the name becomes a file name in update/download/: never a path (GitHub's asset names have no slashes)
        if (!a->name[0] || a->name[0] == '.' || strpbrk(a->name, "/\\:")) continue;
#ifdef _WIN32
        if (strstr(a->name, "windows") && upg_ends_with(a->name, ".zip")) return a;
#else
        if (upg_ends_with(a->name, ".AppImage")) return a;
#endif
    }
    return NULL;
}

bool upg_offered(const UpdRelease *r) { return !upd_launcher() && upg_asset(r) && upg_plain_version(r->version); }

// ---- the download

typedef struct { uint64_t total; } UpgProg;
static void upg_on_progress(uint64_t done, uint64_t total, void *ctx) {
    UpgProg *p = ctx;
    upg_set(UPG_DOWNLOADING, done, total ? total : p->total);
}

// file:<path>, which update_check.c lets through only from a test feed (XCX_UPDATE_FEED): copied in 64 KB steps, so the
// progress and the stop work as for a real download. XCX_UPDATE_TEST_SLOW_MS waits that long after each step.
static const char *upg_copy_local(const char *src, const char *dst, uint64_t max, UpgProg *p, int *unreachable,
                                  uint8_t *buf) {
    PlatFile *in = plat_file_open(src);
    if (!in) { *unreachable = 1; return "the test file is missing"; }
    int ferr = 0;
    PlatFile *out = plat_fs_create(dst, &ferr);
    if (!out) { plat_file_close(in); return MOD_FETCH_WRITE_FAILED; }
    char slow_s[16] = "";
    plat_getenv("XCX_UPDATE_TEST_SLOW_MS", slow_s, sizeof slow_s);
    uint32_t slow = (uint32_t)strtoul(slow_s, NULL, 10);
    uint64_t off = 0;
    const char *err = NULL;
    for (;;) {
        if (g_upg_stop) { err = MOD_FETCH_STOPPED; break; }
        int64_t got = plat_file_pread(in, buf, UPG_BUF, off);
        if (got < 0) { err = "the test file could not be read"; break; }
        if (!got) break;
        if (off + (uint64_t)got > max) { err = MOD_FETCH_TOO_BIG; break; }
        if (plat_file_pwrite(out, buf, (uint32_t)got, off) != got) { err = MOD_FETCH_WRITE_FAILED; break; }
        off += (uint64_t)got;
        upg_on_progress(off, 0, p);
        if (slow) plat_sleep_ms(slow);
    }
    plat_file_close(in);
    plat_file_close(out);
    if (err) plat_fs_unlink(dst);
    return err;
}

static const char *upg_fetch(const char *url, const char *path, uint64_t max, UpgProg *p, int *unreachable,
                             uint8_t *buf) {
    *unreachable = 0;
    if (!strncmp(url, "file:", 5)) return upg_copy_local(url + 5, path, max, p, unreachable, buf);
    FetchJob job = {0};
    job.stop = &g_upg_stop;
    const char *err = mod_fetch_ex(url, path, max, upg_on_progress, p, &job);
    *unreachable = job.unreachable;
    return err;
}

// The SHA-256 of the file at path, as lower-case hex; its size into *size. False when it can't be read or was stopped.
static bool upg_file_sha(const char *path, char out[65], uint64_t *size, uint64_t total, uint8_t *buf) {
    PlatFile *f = plat_file_open(path);
    if (!f) return false;
    Sha256 s;
    sha256_init(&s);
    uint64_t off = 0;
    bool ok = true;
    for (;;) {
        if (g_upg_stop) { ok = false; break; }
        int64_t got = plat_file_pread(f, buf, UPG_BUF, off);
        if (got < 0) { ok = false; break; }
        if (!got) break;
        sha256_update(&s, buf, (size_t)got);
        off += (uint64_t)got;
        if (!(off & ((1u << 22) - 1))) upg_set(UPG_VERIFYING, off, total);   // every 4 MB
    }
    plat_file_close(f);
    if (!ok) return false;
    uint8_t d[32];
    sha256_final(&s, d);
    for (int i = 0; i < 32; i++) snprintf(out + 2 * i, 3, "%02x", d[i]);
    *size = off;
    return true;
}

#ifdef _WIN32   // only the Windows package is unpacked; the AppImage is put in place whole
static int upg_on_unpack(uint32_t done, uint32_t total, void *ctx) {
    (void)ctx;
    upg_set(UPG_UNPACKING, done, total);
    return !g_upg_stop;
}
#endif

static UpgError upg_fetch_error(const char *err, int unreachable) {
    if (!strcmp(err, MOD_FETCH_STOPPED)) return UPG_ERR_CANCELLED;
    if (unreachable) return UPG_ERR_OFFLINE;
    if (!strcmp(err, MOD_FETCH_WRITE_FAILED) || !strcmp(err, MOD_FETCH_NOT_SAVED)) return UPG_ERR_WRITE;
    if (!strcmp(err, MOD_FETCH_TOO_BIG)) return UPG_ERR_CHECKSUM;   // more bytes than the release lists
    return UPG_ERR_DOWNLOAD;
}

static void upg_work(uint8_t *buf);
static void upg_worker(void *arg) {
    (void)arg;
    uint8_t *buf = malloc(UPG_BUF);   // the copy's and the checksum's reads
    if (!buf) { upg_finish(UPG_FAILED, UPG_ERR_WRITE, "out of memory", 0); return; }
    upg_work(buf);
    free(buf);
}

static void upg_work(uint8_t *buf) {
    UpdAsset a = g_upg_asset;
    char ver[32], created[24], part[UPG_PATH], dl[UPG_PATH], out_part[UPG_PATH], out[UPG_PATH], file[UPG_PATH];
    plat_mutex_lock(&g_upg_mu);
    snprintf(ver, sizeof ver, "%s", g_upg_st.version);
    snprintf(created, sizeof created, "%s", g_upg_st.created);
    plat_mutex_unlock(&g_upg_mu);
    snprintf(dl, sizeof dl, "%s/download", g_upg_dir);
    snprintf(part, sizeof part, "%s/%s.part", dl, a.name);
    snprintf(out_part, sizeof out_part, "%s/setup-%s.part", g_upg_dir, ver);
    snprintf(out, sizeof out, "%s/setup-%s", g_upg_dir, ver);
    for (;;) {   // the start's cleanup (or a dropped package's removal) ends first: it may remove download/
        plat_mutex_lock(&g_upg_mu);
        bool cleaning = g_upg_cleaners > 0;
        plat_mutex_unlock(&g_upg_mu);
        if (!cleaning) break;
        if (g_upg_stop) { upg_finish(UPG_IDLE, UPG_ERR_CANCELLED, "stopped", 0); return; }
        plat_sleep_ms(50);
    }
    plat_file_mkdir_p(dl);
    // room first: the download, the unpacked package and the rebuild (an unknown free size does not stop it)
#ifdef _WIN32
    uint64_t need = a.size + a.size * UPG_UNPACK_FACTOR + UPG_BUILD_ROOM;
#else
    uint64_t need = a.size + UPG_BUILD_ROOM;
#endif
    int64_t free_b = plat_disk_free(g_upg_dir);
    if (free_b >= 0 && (uint64_t)free_b < need) {
        char d[160];
        snprintf(d, sizeof d, "%.1f GB free on the game's disk, %.1f GB needed", free_b / 1e9, need / 1e9);
        upg_finish(UPG_FAILED, UPG_ERR_DISK, d, need);
        return;
    }
    plat_fs_unlink(part);
    upg_rm_tree(out_part);
    UpgProg p = {a.size};
    upg_set(UPG_DOWNLOADING, 0, a.size);
    rt_log("update: downloading %s (%llu bytes)", a.name, (unsigned long long)a.size);
    int unreachable = 0;
    const char *err = upg_fetch(a.url, part, a.size ? a.size : UPG_MAX_ASSET, &p, &unreachable, buf);
    if (err) {
        plat_fs_unlink(part);
        UpgError e = upg_fetch_error(err, unreachable);
        upg_finish(e == UPG_ERR_CANCELLED ? UPG_IDLE : UPG_FAILED, e, err, 0);
        return;
    }
    upg_set(UPG_VERIFYING, 0, a.size);
    char got[65];
    uint64_t got_size = 0;
    if (!upg_file_sha(part, got, &got_size, a.size, buf)) {
        plat_fs_unlink(part);
        if (g_upg_stop) upg_finish(UPG_IDLE, UPG_ERR_CANCELLED, "stopped", 0);
        else upg_finish(UPG_FAILED, UPG_ERR_WRITE, "the download could not be read back", 0);
        return;
    }
    if (strcmp(got, a.sha256) || (a.size && got_size != a.size)) {
        plat_fs_unlink(part);
        char d[160];
        snprintf(d, sizeof d, "SHA-256 %.16s... (%llu bytes), the release lists %.16s... (%llu bytes)", got,
                 (unsigned long long)got_size, a.sha256, (unsigned long long)a.size);
        upg_finish(UPG_FAILED, UPG_ERR_CHECKSUM, d, 0);
        return;
    }
    rt_log("update: %s matches the release's SHA-256", a.name);
    if (plat_fs_mkdir(out_part)) { plat_fs_unlink(part); upg_finish(UPG_FAILED, UPG_ERR_WRITE, "the update folder could not be made", 0); return; }
#ifdef _WIN32
    upg_set(UPG_UNPACKING, 0, 0);
    uint64_t zsize = 0;
    uint8_t *zip = plat_file_read(part, &zsize);
    err = !zip ? "the download could not be read back" : mod_zip_unpack_all(zip, (size_t)zsize, out_part, 1, upg_on_unpack, NULL);
    plat_fs_unlink(part);
    if (err) {
        free(zip);
        upg_rm_tree(out_part);
        UpgError e = !zip                                ? UPG_ERR_WRITE
                     : !strcmp(err, MOD_ZIP_STOPPED)      ? UPG_ERR_CANCELLED
                     : !strcmp(err, MOD_ZIP_WRITE_FAILED) ? UPG_ERR_WRITE
                                                          : UPG_ERR_DAMAGED;
        upg_finish(e == UPG_ERR_CANCELLED ? UPG_IDLE : UPG_FAILED, e, err, 0);
        return;
    }
    free(zip);
    snprintf(file, sizeof file, "%s/python/python.exe", out_part);
    if (plat_fs_kind(file) != PLAT_FS_FILE) {
        upg_rm_tree(out_part);
        upg_finish(UPG_FAILED, UPG_ERR_DAMAGED, "the package has no python/python.exe", 0);
        return;
    }
#else
    snprintf(file, sizeof file, "%s/XCX-Setup.AppImage", out_part);
    if (plat_fs_rename(part, file, 1) || chmod(file, 0755)) {
        plat_fs_unlink(part);
        upg_rm_tree(out_part);
        upg_finish(UPG_FAILED, UPG_ERR_WRITE, "the package could not be put in place", 0);
        return;
    }
#endif
    char ready[400];
    int n = snprintf(ready, sizeof ready, "{\"version\":\"%s\",\"asset\":\"%s\",\"sha256\":\"%s\",\"created\":\"%s\"}\n", ver, a.name,
                     a.sha256, created);
    snprintf(file, sizeof file, "%s/" UPG_READY_FILE, out_part);
    // an older try of the same version that never became ready, or one dropped or tried before (a helper that still
    // ran from it, which needs the player to start the game during the rebuild, keeps the files it has open)
    upg_rm_tree(out);
    if (!plat_file_write_atomic(file, ready, (size_t)n) || plat_fs_rename(out_part, out, 1)) {
        upg_rm_tree(out_part);
        upg_finish(UPG_FAILED, UPG_ERR_WRITE, "the package could not be put in place", 0);
        return;
    }
    upg_finish(UPG_READY, UPG_ERR_NONE, NULL, 0);
}

// ---- the update folder at start: a ready package, an install that did not finish, and the leftovers

#define UPG_OLD_MAX 32   // folders removed per start; past that, the rest go at later starts

typedef struct {
    // the newest ready package newer than the installed version, its digest and its release's created_at
    char ready[32], ready_sha[65], ready_created[24];
    char tried[32];                  // the newest package whose install ended without bringing it
    char old[UPG_OLD_MAX][48];       // folders to remove
    int nold;
    char have[32];
    bool result;                     // the helper has written result.json
    int64_t result_ns;               // when (plat_file_stat's time: compared with other such times only)
    bool rolled_back;                // result.json is a rollback that went through: the newer packages are no failures
    bool previous;                   // update/previous/ holds the build the last switch replaced (Setup's rollback)
    bool kept_setup;                 // and setup-<installed>, the Setup that made the switch, stays for going back
} UpgScan;

static void upg_scan_old(UpgScan *s, const char *name) {
    if (s->nold < UPG_OLD_MAX) snprintf(s->old[s->nold++], sizeof s->old[0], "%s", name);
}

// The digest and the release's date xcx-ready.json records (the worker writes it, in the one shape below); "" when one
// can't be read (0.3.0-rc1 wrote no date).
static void upg_ready_read(const char *file, char out[65], char created[24]) {
    out[0] = created[0] = 0;
    uint64_t n = 0;
    char *t = (char *)plat_file_read(file, &n);
    if (!t) return;
    char *z = realloc(t, n + 1);
    if (!z) { free(t); return; }
    z[n] = 0;
    const char *p = strstr(z, "\"sha256\":\"");
    if (p && strlen(p + 10) >= 64) snprintf(out, 65, "%.64s", p + 10);
    p = strstr(z, "\"created\":\"");
    if (p) snprintf(created, 24, "%.*s", (int)strcspn(p + 11, "\""), p + 11);
    free(z);
}

// Whether xcx-install.json names update/setup-<ver> as the Setup that built this game (installer/state.py, "setup"). Only the end of the path
// is compared: it is ASCII, so the text has it as it is, with a \\ for each \ on Windows.
static bool upg_setup_recorded(const char *ver) {
    char f[UPG_PATH], dir[64];
    snprintf(f, sizeof f, "%s/../xcx-install.json", g_upg_dir);
    uint64_t n = 0;
    char *t = (char *)plat_file_read(f, &n);
    if (!t) return false;
    const char *s = json_at(t, t + n, "setup"), *end = t + n;
    const size_t len = (size_t)snprintf(dir, sizeof dir, "setup-%s", ver);
    bool found = false;
    if (s && *s == '"')
        for (s++; s < end && *s != '"' && !found; s++)
            found = (size_t)(end - s) > len && !memcmp(s, dir, len) && strchr("\"/\\", s[len]) && strchr("/\\", s[-1]);
    free(t);
    return found;
}

static int upg_scan_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    UpgScan *s = ctx;
    if (kind == PLAT_FS_DIR && !strcmp(name, UPG_STAGE_GONE)) { upg_scan_old(s, name); return 1; }
    if (kind != PLAT_FS_DIR || strncmp(name, "setup-", 6) || strlen(name) >= sizeof s->old[0]) return 1;
    char v[48];
    snprintf(v, sizeof v, "%s", name + 6);
    bool part = upg_ends_with(v, ".part");
    if (part) v[strlen(v) - 5] = 0;
    if (!upg_plain_version(v)) return 1;
    if (!part && s->previous && !upd_version_cmp(v, s->have)) {
        // the Setup whose switch brought this version: kept while the build it replaced is (it runs --rollback)
        s->kept_setup = true;
        return 1;
    }
    // This game was built in place by that Setup, with no earlier build to go back to: mods are made ready with it (wasm_setup.c)
    if (!part && !upd_version_cmp(v, s->have) && upg_setup_recorded(v)) return 1;
    if (part || upd_version_cmp(v, s->have) <= 0) {   // an unfinished download or drop, or a version this game has
        upg_scan_old(s, name);
        return 1;
    }
    char f[UPG_PATH];
    snprintf(f, sizeof f, "%s/%s/" UPG_STARTED_FILE, g_upg_dir, name);
    int64_t fsize = 0, started_ns = 0;
    if (plat_file_stat(f, &fsize, &started_ns)) {
        // The game started its helper at a quit (this mark counts before a ready mark left beside it), and this version
        // is still not installed. When the helper has written result.json since, or nothing has come for longer than
        // any helper runs, the install ended without it: the package goes, and the window says so. Before that the
        // helper may still run (it rebuilds for minutes), so the package stays as it is; it is not ready, so no quit
        // starts it again.
        char mark[64] = "";
        uint64_t n = 0;
        char *t = (char *)plat_file_read(f, &n);
        if (t) snprintf(mark, sizeof mark, "%.*s", (int)(n < sizeof mark ? n : sizeof mark - 1), t);
        free(t);
        const char *at = strstr(mark, "\"started_s\":");
        uint64_t started_s = at ? strtoull(at + 12, NULL, 10) : 0;
        uint64_t now_s = plat_unix_time_ns() / 1000000000u;
        if ((s->result && s->result_ns > started_ns) || now_s > started_s + UPG_HELPER_SECONDS) {
            upg_scan_old(s, name);
            // the player went back from this version after it was installed: no failure of the install
            if (s->rolled_back && s->result_ns > started_ns) return 1;
            if (!s->tried[0] || upd_version_cmp(v, s->tried) > 0) snprintf(s->tried, sizeof s->tried, "%s", v);
        }
        return 1;
    }
    snprintf(f, sizeof f, "%s/%s/" UPG_READY_FILE, g_upg_dir, name);
    if (plat_fs_kind(f) == PLAT_FS_FILE) {   // ready: the newest one counts, older ready ones go
        if (!s->ready[0] || upd_version_cmp(v, s->ready) > 0) {
            if (s->ready[0]) {
                char prev[48];
                snprintf(prev, sizeof prev, "setup-%s", s->ready);
                upg_scan_old(s, prev);
            }
            snprintf(s->ready, sizeof s->ready, "%s", v);
            upg_ready_read(f, s->ready_sha, s->ready_created);
        } else {
            upg_scan_old(s, name);
        }
        return 1;
    }
    upg_scan_old(s, name);   // a folder with neither mark is no package of ours to keep
    return 1;
}

static void upg_cleanup_thread(void *arg) {
    UpgScan *s = arg;
    for (int i = 0; i < s->nold; i++) {
        char p[UPG_PATH];
        snprintf(p, sizeof p, "%s/%s", g_upg_dir, s->old[i]);
        rt_log("update: removing %s", s->old[i]);
        upg_rm_tree(p);
    }
    char dl[UPG_PATH];
    snprintf(dl, sizeof dl, "%s/download", g_upg_dir);
    upg_rm_tree(dl);   // only .part files live there, and nothing downloads while this runs
    free(s);
    plat_mutex_lock(&g_upg_mu);
    g_upg_cleaners--;
    plat_mutex_unlock(&g_upg_mu);
}

static void upg_stage_purge_locked(void);
static bool upg_stage_marked(const char *ver);

// Once per run, before the first answer: a package left ready by an earlier run, an install that ended without its
// version, and what is left of finished updates. Cheap (one folder listing); the removal runs on a thread, which spawn
// false (at quit) leaves for the next start. Called with g_upg_mu held.
static void upg_scan_locked(bool spawn) {
    if (g_upg_scanned) return;
    g_upg_scanned = true;
    if (upd_launcher()) return;
    upg_dir_once();
    UpgScan *s = calloc(1, sizeof *s);
    if (!s) return;
    upg_have(s->have, sizeof s->have);
    char f[UPG_PATH];
    snprintf(f, sizeof f, "%s/result.json", g_upg_dir);
    int64_t fsize = 0;
    s->result = plat_file_stat(f, &fsize, &s->result_ns) != 0;
    UpdHelperResult hr;
    bool known = s->result && upd_helper_result(f, &hr);
    // a background build's own answer is no answer about an install: one stopped as the game quit writes it after the
    // start mark, while the helper that quit started may still run from the package
    if (known && !strcmp(hr.action, "stage")) s->result = false;
    s->rolled_back = known && hr.ok && !strcmp(hr.action, "rollback");
    snprintf(f, sizeof f, "%s/previous/manifest.json", g_upg_dir);
    s->previous = plat_fs_kind(f) == PLAT_FS_FILE;
    plat_fs_list(g_upg_dir, upg_scan_entry, s);
    g_rollback_kept = s->kept_setup;
    snprintf(g_upg_tried, sizeof g_upg_tried, "%s", s->tried);
    if (s->tried[0]) rt_log("update: the install of %s did not finish (update/result.json)", s->tried);
    if (s->ready[0] && g_upg_st.state == UPG_IDLE) {
        g_upg_st.state = UPG_READY;
        snprintf(g_upg_st.version, sizeof g_upg_st.version, "%s", s->ready);
        snprintf(g_upg_st.sha256, sizeof g_upg_st.sha256, "%s", s->ready_sha);
        snprintf(g_upg_st.created, sizeof g_upg_st.created, "%s", s->ready_created);
        rt_log("update: %s is ready from an earlier run; it installs when the game quits", s->ready);
    }
    snprintf(f, sizeof f, "%s/download", g_upg_dir);
    if (spawn && (s->nold || plat_fs_kind(f) == PLAT_FS_DIR) && !g_upg_running) {
        g_upg_cleaners++;
        if (!plat_thread_spawn(upg_cleanup_thread, s, "update-clean", 0)) { g_upg_cleaners--; free(s); }
    } else {
        free(s);
    }
    // a staging whose removal an earlier run did not finish. Setup writes the mark first, so one without it is no build
    // that can go on, and Setup would refuse the folder
    if (!spawn || g_stage_proc || g_stage_starting) return;
    snprintf(f, sizeof f, "%s/" UPG_STAGE_DROP, g_upg_dir);
    bool drop = plat_fs_kind(f) != PLAT_FS_MISSING;
    snprintf(f, sizeof f, "%s/" UPG_STAGE_DIR, g_upg_dir);
    if (!drop && plat_fs_kind(f) == PLAT_FS_DIR) {
        snprintf(f, sizeof f, "%s/" UPG_STAGE_DIR "/" UPG_STAGE_MARK, g_upg_dir);
        drop = plat_fs_kind(f) == PLAT_FS_MISSING;
    }
    if (drop) upg_stage_purge_locked();
}

static void upg_drop_thread(void *arg) {
    char *path = arg;
    upg_rm_tree(path);
    free(path);
    plat_mutex_lock(&g_upg_mu);
    g_upg_cleaners--;
    plat_mutex_unlock(&g_upg_mu);
}

// Takes the package of ver out of use at once: renamed to setup-<ver>.part, which every start removes, so a quit
// before the removal ends can't bring it back as ready (where the rename fails, its ready mark goes first). Then
// removed on a thread. Called with g_upg_mu held.
static void upg_stage_stop_locked(void);

static void upg_drop_locked(const char *ver) {
    upg_dir_once();
    char from[UPG_PATH];
    snprintf(from, sizeof from, "%s/setup-%s", g_upg_dir, ver);
    if ((g_stage_proc || g_stage_starting) && !strcmp(g_stage_run_ver, ver)) {
        // its background build runs from that folder (its Python, its working folder): asked to stop, the package
        // no longer offered (its ready mark goes), and the folder removed once the helper ended
        // (upg_stage_ended_locked); a game that quits first leaves it to the next start's cleanup
        char mark[UPG_PATH];
        snprintf(mark, sizeof mark, "%s/" UPG_READY_FILE, from);
        plat_fs_unlink(mark);
        snprintf(g_stage_drop_ver, sizeof g_stage_drop_ver, "%s", ver);
        g_upg_cleaners++;   // a download of the same version (Update again) waits until the folder went
        upg_stage_stop_locked();
        rt_log("update: the ready package of %s was dropped (its folder once its background build stopped)", ver);
        return;
    }
    char *gone = malloc(UPG_PATH);
    if (gone) snprintf(gone, UPG_PATH, "%s.part", from);
    if (!gone || plat_fs_kind(gone) != PLAT_FS_MISSING || plat_fs_rename(from, gone, 0)) {
        char mark[UPG_PATH];
        snprintf(mark, sizeof mark, "%s/" UPG_READY_FILE, from);
        plat_fs_unlink(mark);
        if (gone) snprintf(gone, UPG_PATH, "%s", from);
    }
    rt_log("update: the ready package of %s was dropped", ver);
    if (!gone) return;
    g_upg_cleaners++;
    if (!plat_thread_spawn(upg_drop_thread, gone, "update-drop", 0)) { g_upg_cleaners--; free(gone); }
}

// Takes the background build's staging out of use: a later package of the same version must not find a build made from
// this one's files (upg_stage_marked goes by the version alone). At once, or when the helper that builds into it has
// ended. Called with g_upg_mu held.
static void upg_stage_purge_locked(void) {
    upg_dir_once();
    char from[UPG_PATH], f[UPG_PATH];
    snprintf(f, sizeof f, "%s/" UPG_STAGE_DROP, g_upg_dir);
    g_stage_purge = g_stage_proc || g_stage_starting;
    if (g_stage_purge) {
        plat_file_write_atomic(f, "", 0);
        return;
    }
    plat_fs_unlink(f);
    snprintf(from, sizeof from, "%s/" UPG_STAGE_DIR, g_upg_dir);
    if (plat_fs_kind(from) == PLAT_FS_MISSING) return;
    char *gone = malloc(UPG_PATH);
    if (gone) snprintf(gone, UPG_PATH, "%s/" UPG_STAGE_GONE, g_upg_dir);
    if (!gone || plat_fs_kind(gone) != PLAT_FS_MISSING || plat_fs_rename(from, gone, 0)) {
        // it can't be moved (a file in it is open): without its mark no build counts as finished, and the next start
        // removes what the thread could not (upg_scan_locked)
        snprintf(f, sizeof f, "%s/" UPG_STAGE_MARK, from);
        plat_fs_unlink(f);
        if (gone) snprintf(gone, UPG_PATH, "%s", from);
    }
    if (!gone) return;
    g_upg_cleaners++;
    if (!plat_thread_spawn(upg_drop_thread, gone, "update-drop", 0)) { g_upg_cleaners--; free(gone); }
}

// Drops the download or the ready package whose release was withdrawn. Called with g_upg_mu held.
static void upg_withdraw_locked(void) {
    // the same release listed again: it can be installed after all, and Update offers it
    if (g_upg_st.withdrawn[0] && !upd_withdrawn(g_upg_st.withdrawn, g_upg_st.created)) g_upg_st.withdrawn[0] = 0;
    if ((g_upg_st.state != UPG_READY && !(g_upg_running && !g_upg_stop)) || upd_launcher() ||
        !upd_withdrawn(g_upg_st.version, g_upg_st.created)) return;
    rt_log("update: %s was withdrawn: GitHub's list no longer offers it, so it does not install", g_upg_st.version);
    snprintf(g_upg_st.withdrawn, sizeof g_upg_st.withdrawn, "%s", g_upg_st.version);
    g_withdrawn_new = true;
    if (g_upg_running) {   // the worker sees it between reads and removes its files
        g_upg_stop = 1;
    } else {
        upg_drop_locked(g_upg_st.version);
        upg_stage_stop_locked();
        g_upg_st.state = UPG_IDLE;
        g_upg_st.error = UPG_ERR_NONE;
    }
    upg_stage_purge_locked();
}

// ---- the background build: small readers of Setup's files

static bool upg_game_dir(char *game, size_t n);
static void upg_helper_exe(const char *setup, char *exe, size_t n);
static const char **upg_helper_args(const char **args, const char *const *action);

// A file's text, NUL-terminated (heap); NULL when it can't be read or is over max bytes.
static char *upg_read_text(const char *path, uint64_t max) {
    uint64_t n = 0;
    char *t = (char *)plat_file_read(path, &n);
    if (!t || n > max) { free(t); return NULL; }
    char *z = realloc(t, n + 1);
    if (!z) { free(t); return NULL; }
    z[n] = 0;
    return z;
}

// The string value of "key" in a small JSON file Setup writes (json.dumps: `"key": "value"`), into out; "" when it is
// missing or not a string. Our own files only: escapes are copied as their character, which is all a version needs.
static void upg_json_str(const char *text, const char *key, char *out, size_t n) {
    out[0] = 0;
    char pat[48];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = text ? strstr(text, pat) : NULL;
    if (!p) return;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p++ != ':') return;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p++ != '"') return;
    size_t k = 0;
    for (; *p && *p != '"' && k + 1 < n; p++) {
        if (*p == '\\' && p[1]) p++;
        out[k++] = *p;
    }
    out[k] = 0;
}

// update/staged holds a finished build of ver for this install: its mark names ver as staged (Setup writes that last,
// after the build) and the exe is there. Setup checks the rest (the install, its game files) at --apply-staged.
static bool upg_stage_marked(const char *ver) {
    char f[UPG_PATH], staged[48];
    snprintf(f, sizeof f, "%s/" UPG_STAGE_DIR "/" UPG_STAGE_MARK, g_upg_dir);
    char *t = upg_read_text(f, 1 << 16);
    upg_json_str(t, "staged", staged, sizeof staged);
    free(t);
    if (!staged[0] || upd_version_cmp(staged, ver)) return false;
#ifdef _WIN32
    snprintf(f, sizeof f, "%s/" UPG_STAGE_DIR "/xcx.exe", g_upg_dir);
#else
    snprintf(f, sizeof f, "%s/" UPG_STAGE_DIR "/xcx", g_upg_dir);
#endif
    return plat_fs_kind(f) == PLAT_FS_FILE;
}

// How far the build is, from the last `progress <0 to 1> <text>` line Setup wrote to update/progress.txt (its
// launcher lines: steps done plus the share of the step that runs). Only the file's end is read. -1 when none.
// Setup still writes the file: plat_file_open_live, and the size from the handle (a stat lags on Windows).
static float upg_stage_progress(void) {
    char f[UPG_PATH];
    snprintf(f, sizeof f, "%s/progress.txt", g_upg_dir);
    PlatFile *pf = plat_file_open_live(f);
    if (!pf) return -1;
    PlatFileId id;
    if (!plat_file_id(pf, &id) || !id.size) {
        plat_file_close(pf);
        return -1;
    }
    char buf[1025];
    uint64_t off = id.size > 1024 ? id.size - 1024 : 0;
    int64_t got = plat_file_pread(pf, buf, 1024, off);
    plat_file_close(pf);
    if (got <= 0) return -1;
    buf[got] = 0;
    float frac = -1;
    char *from = buf;
    if (off > 0) {   // the read began inside a line: from the next whole one
        char *nl = strchr(buf, '\n');
        from = nl ? nl + 1 : buf + got;
    }
    for (char *p = from; (p = strstr(p, "progress ")); p += 9)
        if (p == from || p[-1] == '\n') frac = strtof(p + 9, NULL);
    return frac < 0 ? -1 : frac > 1 ? 1 : frac;
}

// Asks the helper that runs to stop (installer/update.py StageWatch): it ends its tools and exits as cancelled.
// Called with g_upg_mu held.
// A stop file that could not be written is tried again at each look (the helper also stops when the game ends).
static void upg_stage_stop_locked(void) {
    // a helper still starting reads the file as it begins: the start removed the last one before it, under the lock
    if ((!g_stage_proc && !g_stage_starting) || (g_stage_stop_sent && g_stage_stop_ok)) return;
    upg_dir_once();
    char f[UPG_PATH];
    snprintf(f, sizeof f, "%s/" UPG_STAGE_STOP, g_upg_dir);
    g_stage_stop_ok = plat_file_write_atomic(f, "stop\n", 5);
    if (!g_stage_stop_sent)
        rt_log("update: the background build of %s steps aside%s", g_stage_run_ver,
               g_stage_stop_ok ? "" : " (the stop file could not be written yet; it is tried again)");
    g_stage_stop_sent = true;
}

// What upg_stage_spawn_thread needs to start the helper, copied while g_upg_mu is held.
typedef struct {
    char setup[UPG_PATH], game[UPG_PATH], exe[UPG_PATH], staged[UPG_PATH], pid[16], jobs[16], ver[32];
    bool in_world;
} UpgStageStart;

static void upg_stage_ended_locked(int code, uint64_t now);

// Starts the helper outside g_upg_mu: creating a process can take long (an antivirus scan of a new exe, a slow disk),
// and the overlay's frame takes that lock for its status. A start that fails ends the build as failed.
static void upg_stage_spawn_thread(void *arg) {
    UpgStageStart *a = arg;
    const char *action[] = {"--stage", a->staged, "--dest", a->game, "--watch-pid", a->pid,
                            a->in_world ? "--jobs" : NULL, a->jobs, NULL};
    const char *args[16];
    PlatProc *proc = plat_proc_start(a->exe, upg_helper_args(args, action), a->setup, 1);
    plat_mutex_lock(&g_upg_mu);
    g_stage_starting = false;
    if (proc) {
        g_stage_proc = proc;
    } else {
        rt_log("update: the background build of %s could not be started; it installs at quit by a rebuild", a->ver);
        upg_stage_ended_locked(UPG_STAGE_NO_START, plat_now_ms());
    }
    plat_mutex_unlock(&g_upg_mu);
    free(a);
}

// Starts Setup's --stage from the ready package (in_world: with fewer jobs) on a thread of its own. Called with
// g_upg_mu held.
static void upg_stage_start_locked(bool in_world) {
    UpgStageStart *a = calloc(1, sizeof *a);
    char stop[UPG_PATH];
    const char *ver = g_upg_st.version;
    if (!a) {
        g_upg_st.stage = UPG_STAGE_FAILED;
        g_upg_st.stage_exit = -1;
        rt_log("update: the background build of %s can't start: out of memory", ver);
        return;
    }
    snprintf(a->setup, sizeof a->setup, "%s/setup-%s", g_upg_dir, ver);
    upg_helper_exe(a->setup, a->exe, sizeof a->exe);
    if (!upg_game_dir(a->game, sizeof a->game) || plat_fs_kind(a->exe) != PLAT_FS_FILE) {
        free(a);
        g_upg_st.stage = UPG_STAGE_FAILED;   // the quit's rebuild drops a package without its program, as before
        g_upg_st.stage_exit = -1;
        rt_log("update: the background build of %s can't start: the package has no program to run it", ver);
        return;
    }
    snprintf(stop, sizeof stop, "%s/" UPG_STAGE_STOP, g_upg_dir);
    plat_fs_unlink(stop);   // an earlier stop's, read already
    if (plat_fs_kind(stop) != PLAT_FS_MISSING) {   // the helper would stop at once, again and again
        g_upg_st.stage = UPG_STAGE_FAILED;
        g_upg_st.stage_exit = -1;
        rt_log("update: the background build of %s can't start: %s can't be removed", ver, stop);
        free(a);
        return;
    }
    char prog[UPG_PATH];   // the last run's progress, until the new one writes its own
    snprintf(prog, sizeof prog, "%s/progress.txt", g_upg_dir);
    plat_fs_unlink(prog);
    snprintf(a->staged, sizeof a->staged, "%s/" UPG_STAGE_DIR, g_upg_dir);
    snprintf(a->pid, sizeof a->pid, "%u", plat_process_id());
    snprintf(a->jobs, sizeof a->jobs, "%u", (unsigned)UPG_STAGE_GAME_JOBS());
    snprintf(a->ver, sizeof a->ver, "%s", ver);
    a->in_world = in_world;
    {   // compared as plat_file_stat gives it, whose clock differs by system (Windows counts from 1601)
        char rf[UPG_PATH];
        int64_t rsize = 0, rtime = 0;
        snprintf(rf, sizeof rf, "%s/result.json", g_upg_dir);
        g_stage_result_was = plat_file_stat(rf, &rsize, &rtime) ? rtime : -1;
    }
    g_stage_stop_sent = g_stage_stop_ok = false;
    g_stage_run_jobs = in_world;
    g_stage_starting = true;
    if (!plat_thread_spawn(upg_stage_spawn_thread, a, "update-stage", 0)) {
        g_stage_starting = false;
        free(a);
        g_upg_st.stage = UPG_STAGE_FAILED;
        g_upg_st.stage_exit = -1;
        rt_log("update: the background build of %s could not be started; it installs at quit by a rebuild", ver);
        return;
    }
    snprintf(g_stage_run_ver, sizeof g_stage_run_ver, "%s", ver);
    g_upg_st.stage = UPG_STAGE_BUILDING;
    if (g_upg_st.stage_frac < 0) g_upg_st.stage_frac = 0;
    if (in_world) rt_log("update: building %s in the background while the game runs (%u jobs, lowest priority)", ver,
                         (unsigned)UPG_STAGE_GAME_JOBS());
    else rt_log("update: building %s in the background at the title screen (lowest priority)", ver);
}

// The helper ended with code (-1: unknown). Its result.json counts only when written after it started: busy and a
// refused command line write none, and the file may still hold an earlier run's answer. Called with g_upg_mu held.
static void upg_stage_ended_locked(int code, uint64_t now) {
    char f[UPG_PATH];
    snprintf(f, sizeof f, "%s/result.json", g_upg_dir);
    UpdHelperResult r;
    int64_t size = 0, mtime = 0;
    // this helper's own answer: written since it started, by a --stage, with the exit code it ended with (a build
    // from an earlier game that still ended after this start writes one too, with its own code)
    bool fresh = code != UPG_STAGE_NO_START && plat_file_stat(f, &size, &mtime) && mtime != g_stage_result_was &&
                 upd_helper_result(f, &r) && !strcmp(r.action, "stage") && (code < 0 || r.exit == code);
    if (code < 0 && fresh) code = r.exit;   // no exit code (a Linux whose game ignores SIGCHLD): its own record
    bool same = g_upg_st.state == UPG_READY && !strcmp(g_stage_run_ver, g_upg_st.version);
    g_stage_run_ver[0] = 0;
    if (g_stage_drop_ver[0]) {   // dropped while it ran from that package: its folder goes now
        char v[32];
        snprintf(v, sizeof v, "%s", g_stage_drop_ver);
        g_stage_drop_ver[0] = 0;
        g_upg_cleaners--;   // counted from the drop on (upg_drop_locked), so a download of it meanwhile waited
        upg_drop_locked(v);
    }
    if (g_stage_purge) upg_stage_purge_locked();
    if (!same) {   // built for a package dropped or replaced since: the new one is looked at afresh
        g_stage_ver[0] = 0;
        return;
    }
    if (upg_stage_marked(g_upg_st.version)) {   // also a build that ended right as it was asked to stop
        g_stage_busy = 0;
        g_upg_st.stage = UPG_STAGE_STAGED;
        g_upg_st.stage_frac = 1;
        g_stage_done_new = true;
        rt_log("update: %s is built; it switches in seconds when the game quits", g_upg_st.version);
    } else if (code == UPG_STAGE_NO_START) {   // the helper's program could not be started at all
        g_upg_st.stage = UPG_STAGE_FAILED;
        g_upg_st.stage_exit = -1;
    } else if (code == 5 && g_stage_stop_sent) {   // stopped, as asked
        g_stage_busy = 0;
        g_upg_st.stage = UPG_STAGE_WAITING;
        rt_log("update: the background build of %s stopped; it resumes where it stopped", g_upg_st.version);
    } else if ((code == 5 || code == 2 || code < 0) && !(code == 2 && fresh) && g_stage_busy < UPG_STAGE_BUSY_MAX) {
        // another helper still held the lock (2 with no result of its own), a stop nobody asked for (5), or no
        // answer: tried again later, each time twice as late
        g_upg_st.stage = UPG_STAGE_WAITING;
        g_stage_retry_ms = now + ((uint64_t)UPG_STAGE_BUSY_MS << (g_stage_busy < 5 ? g_stage_busy : 5));
        g_stage_busy++;
        rt_log("update: the background build of %s did not run (Setup exit %d); it tries again later",
               g_upg_st.version, code);
    } else {   // failed, refused for good (2 with its reason in result.json), or busy too often
        g_upg_st.stage = UPG_STAGE_FAILED;
        g_upg_st.stage_exit = code;
        rt_log("update: the background build of %s failed (Setup exit %d, update/result.json); it installs at quit by "
               "a rebuild instead", g_upg_st.version, code);
    }
}

// ---- the calls

void upg_scan(void) {
    plat_mutex_lock(&g_upg_mu);
    upg_scan_locked(true);
    plat_mutex_unlock(&g_upg_mu);
}

UpgStatus upg_status(void) {
    plat_mutex_lock(&g_upg_mu);
    upg_scan_locked(true);
    UpgStatus st = g_upg_st;
    plat_mutex_unlock(&g_upg_mu);
    if (st.state != UPG_READY) st.stage = UPG_STAGE_NONE, st.stage_frac = 0, st.stage_kept = false;
    return st;
}

bool upg_start(const UpdRelease *r) {
    const UpdAsset *a = upg_asset(r);
    if (!a || upd_launcher() || !upg_plain_version(r->version)) return false;
    plat_mutex_lock(&g_upg_mu);
    upg_scan_locked(true);
    bool same = g_upg_st.state == UPG_READY && !strcmp(g_upg_st.version, r->version) &&
                (!g_upg_st.sha256[0] || !strcmp(g_upg_st.sha256, a->sha256));
    if (g_upg_running || same) {
        plat_mutex_unlock(&g_upg_mu);
        return false;
    }
    // a package ready for another release (an older one, or this version published again with another file) goes:
    // only the one asked for installs at quit
    if (g_upg_st.state == UPG_READY) upg_drop_locked(g_upg_st.version);
    // a build of this version from an earlier download (replaced here, or dropped by Don't install before): the release
    // may list another file by now, and the build would be taken for the new one's
    if (upg_stage_marked(r->version) || ((g_stage_proc || g_stage_starting) && !strcmp(g_stage_run_ver, r->version)))
        upg_stage_purge_locked();
    g_upg_running = true;
    g_withdrawn_new = false;
    g_upg_stop = 0;
    g_upg_asset = *a;
    memset(&g_upg_st, 0, sizeof g_upg_st);
    g_upg_st.state = UPG_DOWNLOADING;
    g_upg_st.total = a->size;
    snprintf(g_upg_st.version, sizeof g_upg_st.version, "%s", r->version);
    snprintf(g_upg_st.sha256, sizeof g_upg_st.sha256, "%s", a->sha256);
    snprintf(g_upg_st.created, sizeof g_upg_st.created, "%s", r->created);
    plat_mutex_unlock(&g_upg_mu);
    upg_dir_once();
    if (!plat_thread_spawn(upg_worker, NULL, "update-get", 0)) {
        upg_finish(UPG_FAILED, UPG_ERR_WRITE, "the download thread did not start", 0);
        return false;
    }
    return true;
}

void upg_cancel(void) {
    plat_mutex_lock(&g_upg_mu);
    if (g_upg_running) {   // the worker sees it between reads and ends as UPG_IDLE / cancelled
        g_upg_stop = 1;
        plat_mutex_unlock(&g_upg_mu);
        rt_log("update: stop asked");
        return;
    }
    // the player does not want it: the package goes, and nothing runs at quit; a background build of it stops (its
    // staging stays for Setup: the next --stage goes on with it, an --apply-update or Update on this version removes it)
    if (g_upg_st.state == UPG_READY) upg_drop_locked(g_upg_st.version);
    upg_stage_stop_locked();
    g_upg_st.state = UPG_IDLE;
    g_upg_st.error = UPG_ERR_CANCELLED;
    plat_mutex_unlock(&g_upg_mu);
}

bool upg_withdrawn(char *version, size_t n) {
    plat_mutex_lock(&g_upg_mu);
    upg_scan_locked(true);
    if (!g_upg_restart_asked) upg_withdraw_locked();
    bool w = g_upg_st.withdrawn[0] != 0;
    if (w) snprintf(version, n, "%s", g_upg_st.withdrawn);
    plat_mutex_unlock(&g_upg_mu);
    return w;
}

bool upg_withdrawn_take(char *version, size_t n) {
    plat_mutex_lock(&g_upg_mu);
    bool w = g_withdrawn_new && g_upg_st.withdrawn[0];
    if (w) snprintf(version, n, "%s", g_upg_st.withdrawn);
    g_withdrawn_new = false;
    plat_mutex_unlock(&g_upg_mu);
    return w;
}

void upg_skipped(const char *tag) {
    const UpgStatus st = upg_status();
    const UpgState s = st.state;
    if (!upd_skip_covers(tag, st.version)) return;
    if (s == UPG_DOWNLOADING || s == UPG_VERIFYING || s == UPG_UNPACKING || s == UPG_READY) upg_cancel();
}

// The program that runs the ready package's update mode, into exe.
static void upg_helper_exe(const char *setup, char *exe, size_t n) {
#ifdef _WIN32
    snprintf(exe, n, "%s/python/python.exe", setup);
#else
    snprintf(exe, n, "%s/XCX-Setup.AppImage", setup);   // AppRun: -m installer runs Setup's command line
#endif
}

#ifndef _WIN32
// The AppImage mounts itself through FUSE. Where that can't work (no /dev/fuse, or no fusermount on PATH, as in some
// containers) its runtime is asked to unpack itself into a temporary folder and run from there instead.
static bool upg_fuse_usable(void) {
    if (access("/dev/fuse", R_OK | W_OK)) return false;
    char path[4096];
    if (plat_getenv("PATH", path, sizeof path) <= 0) return false;
    char *save = NULL;
    for (char *dir = strtok_r(path, ":", &save); dir; dir = strtok_r(NULL, ":", &save)) {
        char f[4200];
        snprintf(f, sizeof f, "%s/fusermount3", dir);
        if (!access(f, X_OK)) return true;
        snprintf(f, sizeof f, "%s/fusermount", dir);
        if (!access(f, X_OK)) return true;
    }
    return false;
}
#endif

bool upg_restart_now(void) {
    UpgStatus st = upg_status();
    if (st.state != UPG_READY) return false;
    char setup[UPG_PATH], exe[UPG_PATH];
    snprintf(setup, sizeof setup, "%s/setup-%s", g_upg_dir, st.version);
    upg_helper_exe(setup, exe, sizeof exe);
    if (plat_fs_kind(exe) != PLAT_FS_FILE) {   // the package lost its program: the game would close and not come back
        plat_mutex_lock(&g_upg_mu);
        upg_drop_locked(st.version);
        g_upg_st.state = UPG_FAILED;
        g_upg_st.error = UPG_ERR_DAMAGED;
        plat_mutex_unlock(&g_upg_mu);
        rt_log("update: the ready package of %s has no %s; it was dropped", st.version, exe);
        return false;
    }
    plat_mutex_lock(&g_upg_mu);
    g_upg_restart_asked = true;
    plat_mutex_unlock(&g_upg_mu);
    rt_log("update: restart to install %s", st.version);
    return true;
}

// The helper could not start after Restart and update closed the game: the game starts again as F1's Restart would,
// so the player is not left without it.
static void upg_restart_instead(void) {
    plat_mutex_lock(&g_upg_mu);
    bool asked = g_upg_restart_asked;
    plat_mutex_unlock(&g_upg_mu);
    if (!asked) return;
    rt_restart_release();
    rt_restart_game();
}

// The game folder: the folder above update/, keeping the separator of a root. False when g_upg_dir has no parent.
static bool upg_game_dir(char *game, size_t n) {
    upg_dir_once();
    snprintf(game, n, "%s", g_upg_dir);
    char *sep = plat_last_sep(game);
    if (!sep) return false;
    sep[sep == game || sep[-1] == ':' ? 1 : 0] = 0;
    return true;
}

// The helper's arguments into args (room for 16): Linux's FUSE fallback, then -m installer, then the action's own
// (NULL-terminated). Returns args.
static const char **upg_helper_args(const char **args, const char *const *action) {
    int k = 0;
#ifndef _WIN32
    if (!upg_fuse_usable()) args[k++] = "--appimage-extract-and-run";   // the runtime takes it; AppRun sees the rest
#endif
    args[k++] = "-m";
    args[k++] = "installer";
    for (int i = 0; action[i]; i++) {   // the callers' longest action is 9 entries: a longer one is a bug
        if (k >= 15) {
            rt_log("update: internal: too many helper arguments; the last ones are left out");
            break;
        }
        args[k++] = action[i];
    }
    args[k] = NULL;
    return args;
}

// Going back (upg_rollback_now): the kept Setup's --rollback as the game closes. No start mark (that marks a package's
// install): a rollback that fails says so in result.json and the log, and the game it relaunches is the one that was there.
static void upg_rollback_at_quit(void) {
    if (!rt_restart_claim()) {
        rt_log("update: a restart is under way; going back waits for the next quit");
        return;
    }
    char have[32], setup[UPG_PATH], game[UPG_PATH], exe[UPG_PATH], pid[16];
    upg_have(have, sizeof have);
    snprintf(setup, sizeof setup, "%s/setup-%s", g_upg_dir, have);
    if (!upg_game_dir(game, sizeof game)) { upg_restart_instead(); return; }
    snprintf(pid, sizeof pid, "%u", plat_process_id());
    upg_helper_exe(setup, exe, sizeof exe);
    const char *action[] = {"--rollback", "--dest", game, "--wait-pid", pid, "--relaunch", NULL};
    const char *args[16];
    coop_couch_plain();   // the helper starts the game again as an ordinary one
    int ok = plat_start_detached(exe, upg_helper_args(args, action), setup);
    rt_log("update: %s", ok ? "going back: Setup swaps the kept version in as the game closes"
                            : "Setup could not be started to go back");
    if (!ok) upg_restart_instead();
}

void upg_at_quit(void) {
    if (upd_launcher()) return;
    plat_mutex_lock(&g_upg_mu);
    upg_scan_locked(false);   // a quit before the first title screen: no cleanup thread that the exit would cut off
    UpgStatus st = g_upg_st;
    bool rollback = g_rollback_asked;
    // a background build that runs ends with the game (it watches this process too); asked now, it lets go of
    // helper.lock sooner for the helper started below (which also waits a while for it)
    upg_stage_stop_locked();
    plat_mutex_unlock(&g_upg_mu);
    if (rollback) {
        upg_rollback_at_quit();
        return;
    }
    if (st.state != UPG_READY) return;
    char have[32];
    upg_have(have, sizeof have);
    if (upd_version_cmp(st.version, have) <= 0) return;
    if (upd_check_off()) {   // the window, and its Don't install, can't be reached with the check off
        rt_log("update: Check for updates is off; %s stays ready and installs once it is on again", st.version);
        return;
    }
    if (!upd_takes(st.version)) {   // Offer test builds went off just now; the next look (upg_stage_tick) removes it
        rt_log("update: %s is a test build and Offer test builds is off: it does not install", st.version);
        upg_restart_instead();
        return;
    }
    if (upd_withdrawn(st.version, st.created)) {   // a check that ended after the last look (upg_stage_tick)
        plat_mutex_lock(&g_upg_mu);
        upg_withdraw_locked();
        plat_mutex_unlock(&g_upg_mu);
        upg_restart_instead();
        return;
    }
    if (!rt_restart_claim()) {   // F1's Restart already started a copy: two games would race the helper
        rt_log("update: a restart is under way; %s installs at the next quit", st.version);
        return;
    }
    char setup[UPG_PATH], game[UPG_PATH], exe[UPG_PATH], pid[16], ready[UPG_PATH], started[UPG_PATH],
        staged[UPG_PATH];
    snprintf(setup, sizeof setup, "%s/setup-%s", g_upg_dir, st.version);
    if (!upg_game_dir(game, sizeof game)) { upg_restart_instead(); return; }
    snprintf(pid, sizeof pid, "%u", plat_process_id());
    upg_helper_exe(setup, exe, sizeof exe);
    // Built in the background: a swap of seconds. Otherwise (still building, never started, or the build failed)
    // Setup's update mode rebuilds in place; it also removes the unfinished staging.
    snprintf(staged, sizeof staged, "%s/" UPG_STAGE_DIR, g_upg_dir);
    const char *swap[] = {"--apply-staged", staged, "--dest", game, "--wait-pid", pid, "--relaunch", NULL};
    const char *update[] = {"--apply-update", "--dest", game, "--wait-pid", pid, "--relaunch", NULL};
    // a build that finished in the last half second is swapped in too (the tick has not looked yet)
    const bool fast = st.stage == UPG_STAGE_STAGED || (st.stage == UPG_STAGE_BUILDING && upg_stage_marked(st.version));
    const char *args[16];
    upg_helper_args(args, fast ? swap : update);
    // Marked as started, with the time, before it starts: the next start then knows this package was tried, and never
    // offers it as ready again (a failed install would otherwise run again at every quit). Its result.json says how it
    // ended. The ready mark goes once the helper runs; the start mark counts first where both are left.
    snprintf(ready, sizeof ready, "%s/" UPG_READY_FILE, setup);
    snprintf(started, sizeof started, "%s/" UPG_STARTED_FILE, setup);
    char mark[64];
    int n = snprintf(mark, sizeof mark, "{\"started_s\":%llu}\n",
                     (unsigned long long)(plat_unix_time_ns() / 1000000000u));
    if (!plat_file_write_atomic(started, mark, (size_t)n)) {
        rt_log("update: the package of %s could not be marked as started; it stays ready", st.version);
        upg_restart_instead();
        return;
    }
    coop_couch_plain();
    int ok = plat_start_detached(exe, args, setup);
    plat_fs_unlink(ok ? ready : started);
    if (!ok) rt_log("update: Setup's update mode could not be started; the update stays ready");
    else if (fast) rt_log("update: the background build of %s is swapped in as the game closes (seconds)", st.version);
    else rt_log("update: Setup's update mode starts as the game closes; the game comes back when it is done");
    if (!ok) upg_restart_instead();
}

bool upg_last_failure(char *version, size_t vn, char *err, size_t en, int *exit_code) {
    if (upd_launcher()) return false;
    upg_dir_once();
    char path[UPG_PATH], have[32], v[40];
    snprintf(path, sizeof path, "%s/result.json", g_upg_dir);
    char tried[32];
    plat_mutex_lock(&g_upg_mu);
    snprintf(tried, sizeof tried, "%s", g_upg_tried);
    plat_mutex_unlock(&g_upg_mu);
    upg_have(have, sizeof have);
    UpdHelperResult r;
    // the actions that take the install to a release: a background build's own result (stage) or a rollback is not one
    bool answered = upd_helper_result(path, &r) && (!strcmp(r.action, "apply-update") || !strcmp(r.action, "apply-staged"));
    if (answered && r.ok) return false;   // the last update went through
    if (answered) {
        // the helper names the release it was taking the install to; one that stopped before it knew leaves "" (the
        // scan then knows which package it was started from)
        snprintf(v, sizeof v, "%s", r.to[0] ? r.to : tried);
        char *plus = strchr(v, '+');   // "0.2.1+c146dd572" shows as 0.2.1
        if (plus) *plus = 0;
        // only an install that did not bring a newer version; once that version is in (a later Setup run), nothing
        if (v[0] && upd_version_cmp(v, have) > 0) {
            snprintf(version, vn, "%s", v);
            if (en) snprintf(err, en, "%s", r.error);
            *exit_code = r.exit;
            return true;
        }
    }
    // a package tried with no failure of its own on record (its helper was refused, or ended without writing one)
    if (!tried[0] || upd_version_cmp(tried, have) <= 0) return false;
    snprintf(version, vn, "%s", tried);
    if (en) err[0] = 0;
    *exit_code = -1;
    return true;
}

// ---- the background build and going back: the calls

void upg_stage_tick(bool at_title) {
    uint64_t now = plat_now_ms();
    plat_mutex_lock(&g_upg_mu);
    if (now < g_stage_next_ms) {
        plat_mutex_unlock(&g_upg_mu);
        return;
    }
    g_stage_next_ms = now + UPG_STAGE_LOOK_MS;
    upg_scan_locked(true);
    // Offer test builds was turned off: a test build on its way or ready goes, as with Skip this version, since the window
    // no longer shows it and so could not say no to it
    if ((g_upg_st.state == UPG_READY || (g_upg_running && !g_upg_stop)) && !upd_launcher() && !g_upg_restart_asked &&
        !upd_takes(g_upg_st.version)) {
        rt_log("update: %s is a test build and Offer test builds is off: removed", g_upg_st.version);
        plat_mutex_unlock(&g_upg_mu);
        upg_cancel();
        return;
    }
    if (!g_upg_restart_asked) upg_withdraw_locked();   // after Restart and update the quit looks
    char have[32];
    upg_have(have, sizeof have);
    // a ready package for a newer release, which the quit will install (so not with the check off, nor after Restart
    // and update or Go back were pressed: the game closes then)
    const bool want = g_upg_st.state == UPG_READY && !upd_launcher() && !upd_check_off() && !g_upg_restart_asked &&
                      !g_rollback_asked && upd_version_cmp(g_upg_st.version, have) > 0;
    if (g_stage_proc || g_stage_starting) {
        int code = -1;
        if (g_stage_proc && plat_proc_done(g_stage_proc, &code)) {
            plat_proc_free(g_stage_proc);
            g_stage_proc = NULL;
            upg_stage_ended_locked(code, now);
        } else if (!want || strcmp(g_stage_run_ver, g_upg_st.version) || (!at_title && !g_upg_st.stage_kept) ||
                   (!at_title && !g_stage_run_jobs)) {
            // dropped, replaced, or into the world without the player's press; or kept going but started at the
            // title with every job: it stops, and the next look starts it again with --jobs
            upg_stage_stop_locked();
        } else {
            float f = upg_stage_progress();
            // never back: a build resumed after a stop counts its own steps from the start again
            if (f > g_upg_st.stage_frac) g_upg_st.stage_frac = f;
        }
    }
    if (!want) {
        // the game closes after Restart and update or Go back: the state stays for upg_at_quit, which swaps a finished
        // build in (cleared, the quit would rebuild a finished build the long way)
        if (!g_stage_proc && !g_stage_starting && !g_upg_restart_asked && !g_rollback_asked)
            g_upg_st.stage = UPG_STAGE_NONE, g_stage_ver[0] = 0;
        plat_mutex_unlock(&g_upg_mu);
        return;
    }
    if (strcmp(g_stage_ver, g_upg_st.version)) {   // a package newly ready (this run or an earlier one): built already?
        snprintf(g_stage_ver, sizeof g_stage_ver, "%s", g_upg_st.version);
        g_upg_st.stage_kept = false;
        g_upg_st.stage_exit = 0;
        g_upg_st.stage_frac = 0;
        g_upg_st.stage = upg_stage_marked(g_upg_st.version) ? UPG_STAGE_STAGED : UPG_STAGE_WAITING;
        if (g_upg_st.stage == UPG_STAGE_STAGED) rt_log("update: %s was built in the background earlier", g_upg_st.version);
    }
    if (!g_stage_proc && !g_stage_starting && g_upg_st.stage == UPG_STAGE_WAITING && now >= g_stage_retry_ms &&
        (at_title || g_upg_st.stage_kept))
        upg_stage_start_locked(!at_title);
    plat_mutex_unlock(&g_upg_mu);
}

void upg_stage_keep(bool on) {
    plat_mutex_lock(&g_upg_mu);
    bool was = g_upg_st.stage_kept;
    g_upg_st.stage_kept = on && g_upg_st.state == UPG_READY;
    g_stage_next_ms = 0;   // the next tick acts on it
    g_stage_retry_ms = 0;
    g_stage_busy = 0;
    plat_mutex_unlock(&g_upg_mu);
    if (was != on) rt_log("update: keep building while playing: %s", on ? "yes" : "no");
}

bool upg_stage_take_done(char *version, size_t n) {
    plat_mutex_lock(&g_upg_mu);
    bool done = g_stage_done_new && g_upg_st.state == UPG_READY && g_upg_st.stage == UPG_STAGE_STAGED;
    if (done) snprintf(version, n, "%s", g_upg_st.version);
    g_stage_done_new = false;
    plat_mutex_unlock(&g_upg_mu);
    return done;
}

// Worked out from the files: the kept build's manifest and the Setup that made the switch (a few small reads).
static bool upg_rollback_look(char *version, size_t n) {
    // the kept build's release, and that the switch kept it from this build (Setup refuses a stale one anyway)
    char f[UPG_PATH], rel[48], by[48], have[32], setup[UPG_PATH], exe[UPG_PATH];
    snprintf(f, sizeof f, "%s/previous/manifest.json", g_upg_dir);
    char *t = upg_read_text(f, 1 << 16);
    upg_json_str(t, "release", rel, sizeof rel);
    upg_json_str(t, "replaced_by", by, sizeof by);
    free(t);
    upg_have(have, sizeof have);
    upd_version_trim(rel);   // "0.2.0+973c626" shows as 0.2.0
    if (!upg_plain_version(rel) || !by[0] || upd_version_cmp(by, have) || upd_version_cmp(rel, have) >= 0) return false;
    snprintf(setup, sizeof setup, "%s/setup-%s", g_upg_dir, have);
    upg_helper_exe(setup, exe, sizeof exe);
    if (plat_fs_kind(exe) != PLAT_FS_FILE) return false;
    // a going back Setup refused because the kept build can't be used (made for other game files, or gone) is not
    // offered again: each press would only close and start the game. Other failures (stopped, the game still
    // running, the save backup) may pass next time: still offered.
    snprintf(f, sizeof f, "%s/result.json", g_upg_dir);
    UpdHelperResult r;
    if (upd_helper_result(f, &r) && !strcmp(r.action, "rollback") && !r.ok &&
        (!strcmp(r.error, "update.previous_stale") || !strcmp(r.error, "update.no_previous")))
        return false;
    snprintf(version, n, "%s", rel);
    return true;
}

bool upg_rollback_offered(char *version, size_t n) {
    if (upd_launcher()) return false;
    plat_mutex_lock(&g_upg_mu);
    upg_scan_locked(true);
    // once per run: only a helper changes these files, and it runs after the game closes (the menu asks every frame)
    if (g_rollback_known < 0) {
        g_rollback_known = g_rollback_kept && upg_rollback_look(g_rollback_ver, sizeof g_rollback_ver);
        if (g_rollback_known) rt_log("update: %s is kept; the update window offers going back to it", g_rollback_ver);
    }
    bool ok = g_rollback_known > 0;
    if (ok) snprintf(version, n, "%s", g_rollback_ver);
    plat_mutex_unlock(&g_upg_mu);
    return ok;
}

bool upg_rollback_now(void) {
    char v[32];
    if (!upg_rollback_offered(v, sizeof v)) return false;
    plat_mutex_lock(&g_upg_mu);
    g_rollback_asked = true;
    g_upg_restart_asked = true;   // a quit that can't start the helper starts the game again
    upg_stage_stop_locked();
    plat_mutex_unlock(&g_upg_mu);
    rt_log("update: restart to go back to %s", v);
    return true;
}
