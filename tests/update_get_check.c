// runtime/update_get.c on its own, for tests/update_get_test.py: the in-game update's download and switch as a state
// machine. Packages are local files (file:<path>, the test feed's way) or a stubbed mod_fetch_ex; argv[1] is a folder
// with the test's zips (made by the .py), argv[2] an empty scratch folder standing in for <game folder>.
// The download, the checksum, the unpack, cancel, offline, no room, a damaged package, a ready package found again at the
// next start, the old packages' cleanup, the helper's command line at quit, a failed install that must not run again,
// a dropped package, and result.json. Windows unpacks the zip; Linux only puts the AppImage in place, so the unpack's
// own checks run on Windows only.
// Prints "FAIL file:line: expr" per failed check and "ok <n> checks" at the end; exit 1 on any failure.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/update_check.c"

// the helper is never really started: its command line is recorded
static char started_exe[600], started_args[2400], started_cwd[600];
static int started;
static int test_start_detached(const char *exe, const char *const *args, const char *cwd);
// the free space the room check sees: -1 the real disk's
static int64_t g_test_free = -1;
static int64_t test_disk_free(const char *path) { return g_test_free >= 0 ? g_test_free : plat_disk_free(path); }
// the background build's helper: never really started either; the test says when it ends and with what
static PlatProc *test_proc_start(const char *exe, const char *const *args, const char *cwd, int low);
static int test_proc_done(PlatProc *p, int *code);
static void test_proc_free(PlatProc *p);
#define plat_start_detached test_start_detached
#define plat_disk_free test_disk_free
#define plat_proc_start test_proc_start
#define plat_proc_done test_proc_done
#define plat_proc_free test_proc_free
#include "../runtime/update_get.c"
#undef plat_start_detached
#undef plat_disk_free
#undef plat_proc_start
#undef plat_proc_done
#undef plat_proc_free

#ifdef _WIN32
#define setenv(k, v, o) _putenv_s(k, v)
#define unsetenv(k) _putenv_s(k, "")
#endif

const char rt_port_version[] = "0.2.0+973c626";

// ---- stubs for what update_check.c and update_get.c reach
static const char *g_check_setting = "";   // XCX_UPDATE_CHECK as the player set it
static const char *g_tests_setting = "0";  // XCX_UPDATE_TEST_BUILDS
const char *cfg_value(const char *name) {
    return !strcmp(name, "XCX_UPDATE_CHECK") ? g_check_setting : !strcmp(name, "XCX_UPDATE_TEST_BUILDS") ? g_tests_setting : "";
}
int cfg_bool(const char *name) { return strcmp(cfg_value(name), "0") != 0; }   // as cfg.c
unsigned cfg_version(void) { return 1; }
static int g_verbose;
void rt_log(const char *fmt, ...) {
    if (!g_verbose) return;
    va_list a;
    va_start(a, fmt);
    vprintf(fmt, a);
    va_end(a);
    printf("\n");
}
void rt_mods_shutdown(void) {}
void coop_couch_plain(void) {}
static int restart_started;
int rt_restart_started(void) { return restart_started; }
int rt_restart_claim(void) { return restart_started ? 0 : (restart_started = 1); }
void rt_restart_release(void) { restart_started = 0; }
static int restarts;
int rt_restart_game(void) { restarts++; return 1; }

// mod_fetch is not used here; mod_fetch_ex (the packages, and update_check.c's list from an https feed) stands for a
// server: "https://offline/" cannot be reached, "https://refused/" answers 404, "https://copy/<path>" serves the local
// file at <path>.
const char *mod_fetch(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx) {
    (void)url; (void)path; (void)max; (void)progress; (void)ctx;
    return "not used";
}
const char *mod_fetch_ex(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx,
                         FetchJob *job) {
    (void)max;
    if (job) { job->status = 0; job->ratelimit_left = -1; job->local = job->unreachable = false; }
    if (!strncmp(url, "https://offline/", 16)) {
        if (job) job->unreachable = true;
        return "the server could not be reached; check the internet connection";
    }
    if (!strncmp(url, "https://refused/", 16)) {
        if (job) job->status = 404;
        return "the file is no longer at its link";
    }
    if (job) job->status = 200;
    if (!strncmp(url, "https://copy/", 13)) {
        uint64_t n;
        uint8_t *d = plat_file_read(url + 13, &n);
        if (!d) return "the download failed";
        plat_file_write(path, d, n);
        if (progress) progress(n, n, ctx);
        free(d);
        return NULL;
    }
    return "the download failed";
}

static int g_start_fails;   // the helper's start fails (as a missing or blocked program would)
static int test_start_detached(const char *exe, const char *const *args, const char *cwd) {
    if (g_start_fails) return 0;
    started++;
    snprintf(started_exe, sizeof started_exe, "%s", exe);
    snprintf(started_cwd, sizeof started_cwd, "%s", cwd ? cwd : "");
    started_args[0] = 0;
    for (const char *const *a = args; a && *a; a++) {
        strncat(started_args, *a, sizeof started_args - strlen(started_args) - 2);
        strncat(started_args, "|", sizeof started_args - strlen(started_args) - 1);
    }
    return 1;
}

static char stage_args[2400], stage_cwd[600];
static int stage_starts, stage_low, stage_running, stage_exit_code;
static int g_stage_start_fails;
// a slow start (an antivirus scanning the new exe): the start waits while this is set
static volatile int g_stage_start_gate;
static uint32_t g_tick_thread, g_start_thread;   // the thread that ticks, and the one the last start ran on
static volatile int g_start_reached, g_start_passed;   // the start began, and went past the gate
static PlatProc *test_proc_start(const char *exe, const char *const *args, const char *cwd, int low) {
    (void)exe;
    g_start_thread = plat_thread_id();
    g_start_reached = 1;
    while (g_stage_start_gate) plat_sleep_ms(2);
    g_start_passed = 1;
    if (g_stage_start_fails) return NULL;
    stage_starts++;
    stage_low = low;
    stage_running = 1;
    snprintf(stage_cwd, sizeof stage_cwd, "%s", cwd ? cwd : "");
    stage_args[0] = 0;
    for (const char *const *a = args; a && *a; a++) {
        strncat(stage_args, *a, sizeof stage_args - strlen(stage_args) - 2);
        strncat(stage_args, "|", sizeof stage_args - strlen(stage_args) - 1);
    }
    static int token;
    return (PlatProc *)&token;
}
static int test_proc_done(PlatProc *p, int *code) {
    (void)p;
    if (stage_running) return 0;
    if (code) *code = stage_exit_code;
    return 1;
}
static void test_proc_free(PlatProc *p) { (void)p; }

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static char g_in[1024], g_game[1024];

static void sha_of(const char *path, char out[65]) {
    uint64_t n = 0;
    uint8_t *d = plat_file_read(path, &n);
    uint8_t h[32];
    sha256(d ? d : (const uint8_t *)"", d ? (size_t)n : 0, h);
    for (int i = 0; i < 32; i++) snprintf(out + 2 * i, 3, "%02x", h[i]);
    free(d);
}
static uint64_t size_of(const char *path) {
    uint64_t n = 0;
    uint8_t *d = plat_file_read(path, &n);
    free(d);
    return d ? n : 0;
}

// A release 0.2.1 with one asset: name, url, the digest of the file at digest_of (NULL: no digest) and its size.
static UpdAsset g_a;
static UpdRelease g_r;
static void release(const char *name, const char *url, const char *digest_of, uint64_t size) {
    memset(&g_a, 0, sizeof g_a);
    memset(&g_r, 0, sizeof g_r);
    snprintf(g_a.name, sizeof g_a.name, "%s", name);
    snprintf(g_a.url, sizeof g_a.url, "%s", url);
    if (digest_of) sha_of(digest_of, g_a.sha256);
    g_a.size = size;
    snprintf(g_r.tag, sizeof g_r.tag, "v0.2.1");
    snprintf(g_r.version, sizeof g_r.version, "0.2.1");
    g_r.asset_count = 1;
    g_r.assets = &g_a;
}

// Back to a fresh start of the game: update_get.c's state as at boot (the update folder is looked at again).
static void reboot(void) {
    for (int i = 0; i < 500; i++) {   // a cleanup thread from the last start ends first
        plat_mutex_lock(&g_upg_mu);
        bool busy = g_upg_running || g_upg_cleaners || g_stage_starting;
        plat_mutex_unlock(&g_upg_mu);
        if (!busy) break;
        plat_sleep_ms(10);
    }
    plat_mutex_lock(&g_upg_mu);
    memset(&g_upg_st, 0, sizeof g_upg_st);
    g_upg_tried[0] = 0;
    g_upg_restart_asked = false;
    g_upg_scanned = false;
    restart_started = 0;
    g_upg_stop = 0;
    g_stage_proc = NULL;
    g_stage_starting = false;
    g_stage_run_ver[0] = g_stage_ver[0] = 0;
    g_stage_stop_sent = g_stage_done_new = g_rollback_kept = g_rollback_asked = false;
    g_stage_next_ms = g_stage_retry_ms = 0;
    g_stage_busy = 0;
    g_stage_stop_ok = g_stage_run_jobs = false;
    g_stage_result_was = -1;
    g_stage_drop_ver[0] = 0;
    g_stage_purge = g_withdrawn_new = false;
    g_rollback_known = -1;
    plat_mutex_unlock(&g_upg_mu);
    stage_running = 0;
}

// The background build's helper, started on a thread of its own, has been started (or failed to); not while the test
// holds a slow start.
static void wait_started(void) {
    if (g_stage_start_gate) return;
    for (int i = 0; i < 2500; i++) {
        plat_mutex_lock(&g_upg_mu);
        bool starting = g_stage_starting;
        plat_mutex_unlock(&g_upg_mu);
        if (!starting) return;
        plat_sleep_ms(2);
    }
    printf("FAIL %s:%d: the helper's start did not end within 5 s\n", __FILE__, __LINE__);
    fails++;
}

// Waits up to 5 s for a flag a start thread sets.
static bool wait_flag(volatile int *flag) {
    for (int i = 0; i < 2500 && !*flag; i++) plat_sleep_ms(2);
    return *flag != 0;
}

// One look of the background build, now (its own pace is twice a second).
static UpgStatus tick(bool at_title) {
    plat_mutex_lock(&g_upg_mu);
    g_stage_next_ms = 0;
    plat_mutex_unlock(&g_upg_mu);
    g_tick_thread = plat_thread_id();
    upg_stage_tick(at_title);
    wait_started();
    return upg_status();
}

// The helper that runs ends with code.
static void stage_ends(int code) {
    stage_running = 0;
    stage_exit_code = code;
}

static UpgStatus wait_settled(void) {
    UpgStatus st = upg_status();
    for (int i = 0; i < 3000; i++) {
        plat_mutex_lock(&g_upg_mu);
        bool busy = g_upg_running || g_upg_cleaners;
        plat_mutex_unlock(&g_upg_mu);
        st = upg_status();
        if (!busy) break;
        plat_sleep_ms(10);
    }
    return st;
}

static bool exists(const char *rel) {
    char p[2048];
    snprintf(p, sizeof p, "%s/update/%s", g_game, rel);
    return plat_fs_kind(p) != PLAT_FS_MISSING;
}

static void in(char *out, size_t n, const char *file) { snprintf(out, n, "%s/%s", g_in, file); }

#ifdef _WIN32
#define ASSET "XCX-Setup-0.2.1-windows.zip"
#define OTHER_ASSET "XCX-Setup-0.2.1-x86_64.AppImage"
#define HELPER "python/python.exe"
#else
#define ASSET "XCX-Setup-0.2.1-x86_64.AppImage"
#define OTHER_ASSET "XCX-Setup-0.2.1-windows.zip"
#define HELPER "XCX-Setup.AppImage"
#endif

static void put(const char *rel, const char *text) {
    char p[2048];
    snprintf(p, sizeof p, "%s/update/%s", g_game, rel);
    char *slash = strrchr(p, '/');
    *slash = 0;
    plat_file_mkdir_p(p);
    *slash = '/';
    plat_file_write(p, text, strlen(text));
}

// A package left ready for version v by an earlier run (what the worker leaves).
static void ready_package(const char *v) {
    char rel[200];
    snprintf(rel, sizeof rel, "setup-%s/" HELPER, v);
    put(rel, "stand-in");
    snprintf(rel, sizeof rel, "setup-%s/" UPG_READY_FILE, v);
    put(rel, "{\"version\":\"x\",\"asset\":\"x\",\"sha256\":\"x\"}\n");
    char p[2048];   // not started from yet
    snprintf(p, sizeof p, "%s/update/setup-%s/" UPG_STARTED_FILE, g_game, v);
    plat_fs_unlink(p);
}

// result.json as installer/update.py writes it, after a short wait so its time is later than what came before.
static void helper_result(bool ok, const char *to, const char *error, int code) {
    plat_sleep_ms(30);
    char t[600];
    snprintf(t, sizeof t, "{\n \"ok\": %s,\n \"action\": \"apply-update\",\n \"from\": \"0.2.0\",\n \"to\": \"%s\",\n"
                          " \"error\": \"%s\",\n \"params\": {},\n \"intact\": true,\n \"exit\": %d,\n"
                          " \"finished\": \"x\"\n}\n", ok ? "true" : "false", to, error, code);
    put("result.json", t);
}

static void remove_result(void) {
    char p[2048];
    snprintf(p, sizeof p, "%s/update/result.json", g_game);
    plat_fs_unlink(p);
}

// ---- a release withdrawn after its download: real checks of a stand-in list (XCX_UPDATE_FEED), up to the quit

// The list: "tag day" per entry, "!" before a tag marks a pre-release. v0.2.1 (or whatever tag has the "0.2.1" version)
// carries the good package.
static void list_is(const char *const *e, int n) {
    Buf b = {0};
    b_str(&b, "[");
    for (int i = 0; i < n; i++) {
        char tag[64], day[32];
        const bool pre = e[i][0] == '!';
        if (sscanf(e[i] + pre, "%63s %31s", tag, day) != 2) { printf("FAIL list entry %s\n", e[i]); fails++; continue; }
        if (i) b_str(&b, ",");
        b_str(&b, "{\"tag_name\":"); b_json(&b, tag);
        b_str(&b, pre ? ",\"prerelease\":true" : ",\"prerelease\":false");
        b_str(&b, ",\"draft\":false,\"created_at\":\""); b_str(&b, day);
        b_str(&b, "T10:00:00Z\",\"published_at\":\""); b_str(&b, day);
        b_str(&b, "T11:00:00Z\",\"assets\":[");
        if (!strcmp(ver_bare(tag), "0.2.1")) {
            char file[1100], sha[65], url[1200];
            in(file, sizeof file, "good.zip");
            sha_of(file, sha);
            snprintf(url, sizeof url, "file:%s", file);
            b_str(&b, "{\"name\":\"" ASSET "\",\"browser_download_url\":"); b_json(&b, url);
            b_str(&b, ",\"size\":"); b_num(&b, (long long)size_of(file));
            b_str(&b, ",\"digest\":\"sha256:"); b_str(&b, sha); b_str(&b, "\"}");
        }
        b_str(&b, "]}");
    }
    b_str(&b, "]");
    put("../list.json", b.p);
    free(b.p);
}

// The title screen's check, to its end.
static UpdStatus check(void) {
    upd_title_screen();
    for (int i = 0; i < 1000; i++) {
        plat_mutex_lock(&g_mu);
        bool busy = g_checking;
        plat_mutex_unlock(&g_mu);
        if (!busy) break;
        plat_sleep_ms(5);
    }
    return upd_status();
}

// A new start of the game for the check too: what it knows comes from the state file again.
static void new_run(void) {
    reboot();
    plat_mutex_lock(&g_mu);
    list_free(&g_rel);
    memset(&g_page, 0, sizeof g_page);
    g_checked_at = g_attempt_at = g_saved_attempt = 0;
    g_failed = g_loaded = false;
    g_list_gen++;
    gen_bump();
    plat_mutex_unlock(&g_mu);
}

static const char *const k_with[] = {"v0.2.1 2026-12-23", "v0.2.0 2026-12-16", "v0.1.23 2026-12-03"};
static const char *const k_gone[] = {"v0.2.0 2026-12-16", "v0.1.23 2026-12-03"};
#define LIST(l) list_is(l, (int)(sizeof l / sizeof *l))

// 0.2.1 found by a check, downloaded and ready; staged: built in the background too.
static void got_021(bool staged) {
    new_run();
    LIST(k_with);
    UpdStatus u = check();
    CHECK(u.count == 1 && !strcmp(u.newer[0].version, "0.2.1"));
    if (u.count == 1) upg_start(&u.newer[0]);
    CHECK(wait_settled().state == UPG_READY);
    if (!staged) return;
    CHECK(tick(true).stage == UPG_STAGE_BUILDING);
#ifdef _WIN32
    put("staged/xcx.exe", "new build");
#else
    put("staged/xcx", "new build");
#endif
    put("staged/" UPG_STAGE_MARK, "{\"staged\": \"0.2.1+abc\"}");
    stage_ends(0);
    CHECK(tick(true).stage == UPG_STAGE_STAGED);
}

// The game quits: whether Setup's helper starts.
static bool installs(void) {
    started = 0;
    restart_started = 0;
    upg_at_quit();
    wait_settled();
    return started == 1;
}

static void clear_update(void) {
    for (int i = 0; i < 2; i++) {
        char p[2048];
        snprintf(p, sizeof p, "%s/update/%s", g_game, i ? "staged" : "setup-0.2.1");
        upg_rm_tree(p);
    }
}

static const char *at(const char *name) {
    static char p[2048];
    snprintf(p, sizeof p, "%s/update/%s", g_game, name);
    return p;
}

static void test_withdrawn(void) {
    char feed[1200], v[32];
    snprintf(feed, sizeof feed, "%s/list.json", g_game);
    setenv("XCX_UPDATE_FEED", feed, 1);
    snprintf(g_dir, sizeof g_dir, "%s", g_upg_dir);

    // still listed at the next check: it installs, by a rebuild or by the swap
    for (int staged = 0; staged < 2; staged++) {
        got_021(staged);
        check();
        CHECK(tick(true).state == UPG_READY);
        CHECK(installs() && strstr(started_args, staged ? "--apply-staged|" : "--apply-update|"));
        clear_update();
    }

    // gone from the list: the package goes, with its background build, the quit installs nothing, and the player is told once
    for (int staged = 0; staged < 2; staged++) {
        got_021(staged);
        LIST(k_gone);
        CHECK(check().state == UPD_CURRENT);
        tick(true);
        UpgStatus st = wait_settled();
        CHECK(st.state == UPG_IDLE && st.error == UPG_ERR_NONE);
        CHECK(!strcmp(st.withdrawn, "0.2.1"));
        CHECK(!exists("setup-0.2.1") && !exists("staged") && !exists("staged.old"));
        CHECK(!installs());
        CHECK(upg_withdrawn_take(v, sizeof v) && !strcmp(v, "0.2.1") && !upg_withdrawn_take(v, sizeof v));
        CHECK(upg_withdrawn(v, sizeof v) && !strcmp(v, "0.2.1"));
        new_run();   // nothing of it at the next start either
        CHECK(upg_status().state == UPG_IDLE && !installs());
        clear_update();
    }

    // the quit comes before the next look, and after Restart and update: nothing installs, and the game comes back
    got_021(true);
    LIST(k_gone);
    check();
    CHECK(!installs() && !exists("setup-0.2.1") && !exists("staged"));
    clear_update();
    got_021(false);
    CHECK(upg_restart_now());
    LIST(k_gone);
    check();
    CHECK(tick(true).state == UPG_READY);   // the quit decides
    CHECK(!upg_withdrawn(v, sizeof v));
    restarts = 0;
    CHECK(!installs() && restarts == 1);
    clear_update();

    // while its background build runs: that is asked to stop, and both folders go once it has
    got_021(false);
    CHECK(tick(true).stage == UPG_STAGE_BUILDING);
    put("staged/part.obj", "half a build");
    LIST(k_gone);
    check();
    CHECK(tick(true).state == UPG_IDLE && exists("stage.stop") && exists("staged") && !exists("setup-0.2.1/" UPG_READY_FILE));
    started = 0;
    upg_at_quit();
    CHECK(started == 0);
    CHECK(exists("staged.drop"));
    stage_ends(5);
    tick(true);
    wait_settled();
    CHECK(!exists("setup-0.2.1") && !exists("staged") && !exists("staged.drop"));
    clear_update();

    // the game is gone before that helper ended, and it had just finished: the next start removes its build
    got_021(true);
    put("staged.drop", "");
    upg_rm_tree(at("setup-0.2.1"));
    new_run();
    upg_status();
    wait_settled();
    CHECK(!exists("staged") && !exists("staged.drop") && !exists("staged.old"));

    // so does one left without its mark, which Setup would refuse to build into; one with a mark goes on
    put("staged/part.obj", "half a build");
    new_run();
    upg_status();
    wait_settled();
    CHECK(!exists("staged"));
    put("staged/" UPG_STAGE_MARK, "{}");
    new_run();
    upg_status();
    wait_settled();
    CHECK(exists("staged"));
    clear_update();

    // the staging can't be moved aside: it still does not count as built, and goes
    got_021(true);
    put("staged.old/x", "x");
    LIST(k_gone);
    check();
    tick(true);
    CHECK(wait_settled().state == UPG_IDLE && !exists("staged") && !installs());
    upg_rm_tree(at("staged.old"));
    clear_update();

    // while it downloads: the download stops
    new_run();
    LIST(k_with);
    UpdStatus u = check();
    setenv("XCX_UPDATE_TEST_SLOW_MS", "400", 1);
    CHECK(u.count == 1 && upg_start(&u.newer[0]));
    LIST(k_gone);
    check();
    tick(true);
    CHECK(wait_settled().state == UPG_IDLE && !exists("setup-0.2.1") && !exists("download"));
    CHECK(upg_withdrawn(v, sizeof v));
    setenv("XCX_UPDATE_TEST_SLOW_MS", "0", 1);

    // listed again: offered as usual, no longer called withdrawn, and installs
    LIST(k_with);
    u = check();
    CHECK(!upg_withdrawn(v, sizeof v));
    CHECK(u.count == 1 && upg_start(&u.newer[0]));
    CHECK(wait_settled().state == UPG_READY && installs());
    clear_update();

    // found ready at the next start: a check there that no longer lists it drops it
    got_021(true);
    new_run();
    CHECK(upg_status().state == UPG_READY && !strcmp(upg_status().created, "2026-12-23T10:00:00Z"));
    LIST(k_gone);
    check();
    tick(true);
    CHECK(wait_settled().state == UPG_IDLE && !installs());
    clear_update();

    // marked a pre-release on GitHub: pulled as well, the game offers none
    got_021(false);
    static const char *const pre[] = {"!v0.2.1 2026-12-23", "v0.2.0 2026-12-16"};
    LIST(pre);
    check();
    tick(true);
    CHECK(wait_settled().state == UPG_IDLE && !installs());
    clear_update();

    // a newer release took its place on the list: dropped all the same, and that one is offered
    got_021(false);
    static const char *const next[] = {"v0.2.2 2026-12-24", "v0.2.0 2026-12-16"};
    LIST(next);
    CHECK(check().count == 1);
    tick(true);
    CHECK(wait_settled().state == UPG_IDLE && !installs());
    clear_update();

    // ---- none of these is a withdrawn release: the package stays, and installs
    static const char *const answers[] = {"offline", "403", "429", "404", "500", "502"};
    for (int i = 0; i < 6; i++) {
        got_021(false);
        LIST(k_gone);   // what the list would say
        setenv("XCX_UPDATE_FEED_ANSWER", answers[i], 1);
        CHECK(check().failed);
        CHECK(tick(true).state == UPG_READY);
        new_run();      // and at the next start, the check failing again
        CHECK(check().failed);
        CHECK(tick(true).state == UPG_READY && installs());
        unsetenv("XCX_UPDATE_FEED_ANSWER");
        clear_update();
    }
    static const char *const broken[] = {
        "", "[{\"tag_name\":\"v0.2.0\",\"created_at\":\"2026-12-16T10:00:00Z\"},", "<html>busy</html>", "{\"message\":\"x\"}",
        "[]",                                                                         // an empty list
        "[{\"tag_name\":\"v0.2.0\",\"created_at\":\"2026-12-16T10:00:00Z\"},{}]",     // an entry without its tag
        "[{\"tag_name\":\"v0.2.0\",\"created_at\":\"2026-12-16T10:00:00Z\"},null]",
        "[{\"tag_name\":\"v0.2.0\"},{\"tag_name\":\"v0.1.23\",\"created_at\":\"soon\"}]"};   // no dates to place it by
    for (int i = 0; i < 8; i++) {
        got_021(false);
        put("../list.json", broken[i]);
        check();
        CHECK(tick(true).state == UPG_READY && installs());
        clear_update();
    }

    // no check in this run: the list the last run saved, from before the release or after it, is no answer
    got_021(false);
    LIST(k_gone);
    check();        // saved without it, and the game ends before anything looks
    new_run();
    upd_init();
    CHECK(upd_status().state == UPD_CURRENT);
    CHECK(tick(true).state == UPG_READY && installs());
    clear_update();

    // it only moved past the page's end: every entry there is newer, or from its own day
    got_021(false);
    static char many[30][40];
    static const char *page[30];
    for (int i = 0; i < 30; i++) {
        snprintf(many[i], sizeof many[i], "!v0.2.1-try%d 2026-12-%02d", 30 - i, i > 27 ? 23 : 24);
        page[i] = many[i];
    }
    list_is(page, 30);
    CHECK(!check().failed);
    CHECK(tick(true).state == UPG_READY && installs());
    clear_update();
    // a full page that reaches back past it: gone
    got_021(false);
    snprintf(many[29], sizeof many[29], "v0.2.0 2026-12-16");
    list_is(page, 30);
    check();
    tick(true);
    CHECK(wait_settled().state == UPG_IDLE && !installs());
    clear_update();

    // a package without its release's date (0.3.0-rc1 wrote none): not judged by its absence
    ready_package("0.2.1");
    new_run();
    LIST(k_gone);
    check();
    CHECK(tick(true).state == UPG_READY && installs());
    clear_update();

    // a test build whose release came out since: the list still has it, though the game no longer offers it
    g_tests_setting = "1";
    got_021(false);
    clear_update();
    ready_package("0.3.0-rc2");
    new_run();
    static const char *const out[] = {"v0.3.0 2027-01-06", "!test-0.3.0-rc2 2027-01-04", "v0.2.0 2026-12-16"};
    LIST(out);
    CHECK(check().count == 1);
    CHECK(tick(true).state == UPG_READY && installs());
    g_tests_setting = "0";
    wait_settled();
    {
        char p[2048];
        snprintf(p, sizeof p, "%s/update/setup-0.3.0-rc2", g_game);
        upg_rm_tree(p);
    }

    // the same version published again with another file: Update replaces the package, and the build made from the first
    // file is not taken for the new one's
    got_021(true);
    plat_mutex_lock(&g_upg_mu);
    snprintf(g_upg_st.sha256, sizeof g_upg_st.sha256, "%064d", 0);   // as a mark from the first upload
    plat_mutex_unlock(&g_upg_mu);
    u = upd_status();
    CHECK(u.count == 1 && upg_start(&u.newer[0]));
    CHECK(wait_settled().state == UPG_READY && !exists("staged"));
    CHECK(installs() && strstr(started_args, "--apply-update|"));
    clear_update();

    // the same after Don't install, which keeps the build: the next Update does not take it for its own
    got_021(true);
    upg_cancel();
    wait_settled();
    CHECK(exists("staged") && !exists("setup-0.2.1"));
    u = upd_status();
    CHECK(u.count == 1 && upg_start(&u.newer[0]));
    CHECK(wait_settled().state == UPG_READY && !exists("staged"));
    CHECK(installs() && strstr(started_args, "--apply-update|"));
    clear_update();

    // a staging whose removal the end of the game cut off: the next start removes it
    put("staged.old/xcx.exe", "x");
    new_run();
    upg_status();
    wait_settled();
    CHECK(!exists("staged.old"));

    unsetenv("XCX_UPDATE_FEED");
    unsetenv("XCX_UPDATE_TEST_SLOW_MS");
    new_run();
}

int main(int argc, char **argv) {
    if (argc < 3) { printf("usage: update_get_check <inputs> <game folder>\n"); return 2; }
    g_verbose = getenv("UPG_VERBOSE") != NULL;
    if (g_verbose) setvbuf(stdout, NULL, _IONBF, 0);   // a hang shows where it stopped
    snprintf(g_in, sizeof g_in, "%s", argv[1]);
    snprintf(g_game, sizeof g_game, "%s", argv[2]);
    snprintf(g_upg_dir, sizeof g_upg_dir, "%s/update", g_game);   // update_get.c's folder (update_check.c's g_dir is its own)
    plat_file_mkdir_p(g_upg_dir);
    unsetenv("RECOMPLAUNCHER");
    char good[1100], bad[1100], big[1100], noexe[1100], url[1200];
    in(good, sizeof good, "good.zip");     // XCX-Setup/python/python.exe and two more files
    in(bad, sizeof bad, "notzip.zip");     // not a zip at all
    in(big, sizeof big, "big.zip");        // 4 MB, for the stop
    in(noexe, sizeof noexe, "noexe.zip");  // a zip without python/python.exe

    // ---- which asset, and whether the button is offered
    release(ASSET, "https://copy/x", good, 10);
    CHECK(upg_asset(&g_r) == &g_a);
    CHECK(upg_offered(&g_r));
    g_a.sha256[0] = 0;   // no digest: nothing to check it by
    CHECK(!upg_asset(&g_r) && !upg_offered(&g_r));
    release(OTHER_ASSET, "https://copy/x", good, 10);
    CHECK(!upg_asset(&g_r));   // not this system's
    release(ASSET, "https://copy/x", good, UPG_MAX_ASSET + 1);
    CHECK(!upg_asset(&g_r));   // listed bigger than any package can be
    release("../" ASSET, "https://copy/x", good, 10);
    CHECK(!upg_asset(&g_r));   // a name that is a path
    release("sub\\" ASSET, "https://copy/x", good, 10);
    CHECK(!upg_asset(&g_r));
    release(ASSET, "https://copy/x", good, 10);
    setenv("RECOMPLAUNCHER", "1", 1);
    __atomic_store_n(&g_launcher, -1, __ATOMIC_RELEASE);
    CHECK(!upg_offered(&g_r));
    CHECK(!upg_start(&g_r));
    unsetenv("RECOMPLAUNCHER");
    __atomic_store_n(&g_launcher, -1, __ATOMIC_RELEASE);
    CHECK(upg_status().state == UPG_IDLE);

    // ---- offline: nothing changes, a clear state
    release(ASSET, "https://offline/" ASSET, good, size_of(good));
    CHECK(upg_start(&g_r));
    UpgStatus st = wait_settled();
    CHECK(st.state == UPG_FAILED && st.error == UPG_ERR_OFFLINE);
    CHECK(!exists("setup-0.2.1") && !exists("setup-0.2.1.part") && !exists("download"));

    // ---- the server refuses: a download error
    release(ASSET, "https://refused/x", good, size_of(good));
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_FAILED && st.error == UPG_ERR_DOWNLOAD);

    // ---- a wrong checksum: the file goes, nothing is unpacked
    snprintf(url, sizeof url, "file:%s", good);
    release(ASSET, url, bad, size_of(good));   // the digest of another file
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_FAILED && st.error == UPG_ERR_CHECKSUM);
    CHECK(!exists("setup-0.2.1") && !exists("setup-0.2.1.part") && !exists("download"));
    // the size the release lists is wrong: the same
    release(ASSET, url, good, size_of(good) + 1);
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_FAILED && st.error == UPG_ERR_CHECKSUM);

    // ---- no room on the disk: refused before anything is written
    release(ASSET, url, good, size_of(good));
    g_test_free = 1000;
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_FAILED && st.error == UPG_ERR_DISK && st.need > UPG_BUILD_ROOM);
    CHECK(!exists("download"));
    g_test_free = -1;

#ifdef _WIN32
    // ---- a package that is not a zip, and one without Setup's python
    snprintf(url, sizeof url, "file:%s", bad);
    release(ASSET, url, bad, size_of(bad));
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_FAILED && st.error == UPG_ERR_DAMAGED);
    CHECK(!exists("setup-0.2.1.part") && !exists("setup-0.2.1"));
    snprintf(url, sizeof url, "file:%s", noexe);
    release(ASSET, url, noexe, size_of(noexe));
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_FAILED && st.error == UPG_ERR_DAMAGED);
    CHECK(!exists("setup-0.2.1.part") && !exists("setup-0.2.1"));
#else
    (void)noexe;
#endif

    // ---- cancel while it downloads: back to idle, nothing left
    setenv("XCX_UPDATE_TEST_SLOW_MS", "40", 1);   // 64 steps of 64 KB, 40 ms each
    snprintf(url, sizeof url, "file:%s", big);
    release(ASSET, url, big, size_of(big));
    CHECK(upg_start(&g_r));
    CHECK(!upg_start(&g_r));   // one at a time
    plat_sleep_ms(300);
    st = upg_status();
    CHECK(st.state == UPG_DOWNLOADING && st.done > 0 && st.done < st.total && st.total == size_of(big));
    upg_cancel();
    st = wait_settled();
    CHECK(st.state == UPG_IDLE && st.error == UPG_ERR_CANCELLED);
    CHECK(!exists("download") && !exists("setup-0.2.1"));
    // ---- a test build while Offer test builds goes off: it stops too, but not under the launcher (nothing is touched there)
    snprintf(g_r.tag, sizeof g_r.tag, "test-0.3.0-rc1");
    snprintf(g_r.version, sizeof g_r.version, "0.3.0-rc1");
    g_tests_setting = "1";
    CHECK(upg_start(&g_r));
    plat_sleep_ms(200);
    CHECK(tick(true).state == UPG_DOWNLOADING && !g_upg_stop);
    g_tests_setting = "0";
    setenv("RECOMPLAUNCHER", "1", 1);
    __atomic_store_n(&g_launcher, -1, __ATOMIC_RELEASE);
    tick(true);
    CHECK(!g_upg_stop);
    unsetenv("RECOMPLAUNCHER");
    __atomic_store_n(&g_launcher, -1, __ATOMIC_RELEASE);
    tick(true);
    st = wait_settled();
    CHECK(st.state == UPG_IDLE && st.error == UPG_ERR_CANCELLED);
    CHECK(!exists("download") && !exists("setup-0.3.0-rc1"));
    unsetenv("XCX_UPDATE_TEST_SLOW_MS");

    // ---- the whole way: download, check, unpack (the top folder dropped), ready
    snprintf(url, sizeof url, "file:%s", good);
    release(ASSET, url, good, size_of(good));
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_READY && st.error == UPG_ERR_NONE && !strcmp(st.version, "0.2.1"));
    CHECK(!strcmp(st.sha256, g_a.sha256));
    CHECK(exists("setup-0.2.1/" HELPER) && exists("setup-0.2.1/" UPG_READY_FILE));
#ifdef _WIN32
    CHECK(exists("setup-0.2.1/installer/update.py") && !exists("setup-0.2.1/XCX-Setup"));
#endif
    CHECK(!exists("download") && !exists("setup-0.2.1.part"));
    CHECK(!upg_start(&g_r));   // ready already
    CHECK(upg_restart_now());

    // ---- at quit: Setup's update mode, waiting for this process, relaunching
    restart_started = 1;   // F1's Restart started a copy: no helper
    upg_at_quit();
    CHECK(started == 0);
    restart_started = 0;
    g_check_setting = "off";   // the window (and Don't install) can't be reached: nothing installs
    upg_at_quit();
    CHECK(started == 0 && restart_started == 0);
    g_check_setting = "";
    setenv("RECOMPLAUNCHER", "1", 1);   // never under the launcher
    __atomic_store_n(&g_launcher, -1, __ATOMIC_RELEASE);
    upg_at_quit();
    CHECK(started == 0);
    unsetenv("RECOMPLAUNCHER");
    __atomic_store_n(&g_launcher, -1, __ATOMIC_RELEASE);
    upg_at_quit();
    CHECK(started == 1);
    CHECK(restart_started == 1);   // F1's Restart can't start a copy now
    CHECK(strstr(started_exe, "update/setup-0.2.1/" HELPER) != NULL);
    char want[2400];
#ifdef _WIN32
    const char *extract = "";
#else
    const char *extract = upg_fuse_usable() ? "" : "--appimage-extract-and-run|";
#endif
    snprintf(want, sizeof want, "%s-m|installer|--apply-update|--dest|%s|--wait-pid|%u|--relaunch|", extract, g_game,
             plat_process_id());
    CHECK(!strcmp(started_args, want));
    if (strcmp(started_args, want)) printf("  args %s\n  want %s\n", started_args, want);
    CHECK(strstr(started_cwd, "update/setup-0.2.1") != NULL);
    CHECK(exists("setup-0.2.1/" UPG_STARTED_FILE) && !exists("setup-0.2.1/" UPG_READY_FILE));

    // ---- the helper still runs (no result.json yet) when the game starts again: not ready, nothing removed
    reboot();
    st = upg_status();
    CHECK(st.state == UPG_IDLE);
    wait_settled();
    CHECK(exists("setup-0.2.1/" HELPER));
    started = 0;
    upg_at_quit();
    CHECK(started == 0);

    // ---- the install failed (it needs the game files): the package goes, the window says why, no quit retries it
    helper_result(false, "0.2.1", "update.needs_game_files", 3);
    reboot();
    st = upg_status();
    CHECK(st.state == UPG_IDLE);
    wait_settled();
    CHECK(!exists("setup-0.2.1"));
    char rv[32], re[64];
    int rc = 0;
    CHECK(upg_last_failure(rv, sizeof rv, re, sizeof re, &rc) && !strcmp(rv, "0.2.1") && rc == 3 &&
          !strcmp(re, "update.needs_game_files"));
    upg_at_quit();
    CHECK(started == 0);
    // one that stopped before it read the package names no version: the package it was started from does
    remove_result();
    reboot();
    ready_package("0.2.1");
    plat_sleep_ms(30);
    upg_at_quit();
    CHECK(started == 1);
    helper_result(false, "", "update.game_running", 2);
    reboot();
    CHECK(upg_status().state == UPG_IDLE);
    CHECK(upg_last_failure(rv, sizeof rv, re, sizeof re, &rc) && !strcmp(rv, "0.2.1") && rc == 2);
    wait_settled();
    CHECK(!exists("setup-0.2.1"));
    // the version is installed now (a later Setup run by hand): nothing to say
    g_upg_installed_test = "0.2.1";
    CHECK(!upg_last_failure(rv, sizeof rv, re, sizeof re, &rc));
    g_upg_installed_test = NULL;
    helper_result(true, "0.2.1+abc", "", 0);
    CHECK(!upg_last_failure(rv, sizeof rv, re, sizeof re, &rc));
    remove_result();
    reboot();   // a start with nothing tried and no result: nothing to say
    upg_status();
    CHECK(!upg_last_failure(rv, sizeof rv, re, sizeof re, &rc));

    // ---- the next start finds a ready package again; older ready ones, old and unfinished ones go
    started = 0;
    ready_package("0.2.1");
    ready_package("0.2.2");
    ready_package("0.2.0");                     // a version this game has
    put("setup-0.1.9/python/x", "x");           // an old package
    put("setup-0.2.3.part/x", "x");             // an unpack that never finished, or a drop
    put("setup-0.2.4/x", "x");                  // neither ready nor started
    put("download/x.part", "x");
    reboot();
    st = upg_status();
    CHECK(st.state == UPG_READY && !strcmp(st.version, "0.2.2"));
    wait_settled();
    CHECK(!exists("setup-0.2.1") && !exists("setup-0.2.0") && !exists("setup-0.1.9") && !exists("setup-0.2.3.part") &&
          !exists("setup-0.2.4") && !exists("download"));
    CHECK(exists("setup-0.2.2/" HELPER));
    // a release candidate: a later one and the release count as newer, its own and earlier ones go
    {
        static const char *const turns[][2] = {{"0.3.0-rc2", "0.3.0-rc1"}, {"0.3.0", "0.3.0-rc2"}};
        for (int i = 0; i < 2; i++) {
            char dir[64];
            ready_package(turns[i][0]);
            ready_package(turns[i][1]);
            g_upg_installed_test = "0.3.0-rc1";
            reboot();
            g_upg_installed_test = "0.3.0-rc1";
            st = upg_status();
            CHECK(st.state == UPG_READY && !strcmp(st.version, turns[i][0]));
            wait_settled();
            snprintf(dir, sizeof dir, "setup-%s", turns[i][1]);
            CHECK(!exists(dir));
        }
        CHECK(upg_plain_version("0.3.0-rc10") && !upg_plain_version("0.3.0-rc") && !upg_plain_version("0.3.0-rc1/x") &&
              !upg_plain_version("-rc1") && !upg_plain_version("0.3.0-rc1-rc2") && !upg_plain_version("0.3.0-dev"));
        g_upg_installed_test = NULL;
        char p2[2048];
        snprintf(p2, sizeof p2, "%s/update/setup-0.3.0", g_game);
        upg_rm_tree(p2);
        ready_package("0.2.2");
        reboot();
        upg_status();
        wait_settled();
    }
    // the Setup that built this game in place, with no earlier build kept: it stays while xcx-install.json names it, and no other does
    static const char *const names[] = {"{\"setup\": \"%s/update/setup-0.2.0\"}", "{\"setup\": \"C:\\\\g\\\\update\\\\setup-0.2.0\"}",
        "{\"setup\": \"%s/update/setup-0.2.0/XCX-Setup.AppImage\"}", "{\"setup\": \"%s/update/setup-0.2.01\"}", "{\"paths\": \"%s/update/setup-0.2.0\"}"};
    for (int i = 0; i < 5; i++) {
        char text[2300];
        snprintf(text, sizeof text, names[i], g_game);
        put("../xcx-install.json", text);
        put("setup-0.2.0/x", "x"), put("setup-0.1.9/x", "x");
        reboot();
        upg_status();
        wait_settled();
        CHECK(exists("setup-0.2.0") == (i < 3) && !exists("setup-0.1.9"));
    }
    put("../xcx-install.json", "{}");
    // Update for another release replaces the ready one
    release(ASSET, url, good, size_of(good));
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_READY && !strcmp(st.version, "0.2.1") && !exists("setup-0.2.2"));
    // the same version published again with another file: Update is taken, and replaces it
    CHECK(!upg_start(&g_r));
    plat_mutex_lock(&g_upg_mu);
    snprintf(g_upg_st.sha256, sizeof g_upg_st.sha256, "%064d", 0);   // as a mark from the first upload
    plat_mutex_unlock(&g_upg_mu);
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_READY && !strcmp(st.sha256, g_a.sha256) && exists("setup-0.2.1/" HELPER));
    // the installed version is that one now (the update went through): nothing to do, the package goes
    g_upg_installed_test = "0.2.1";
    reboot();
    st = upg_status();
    CHECK(st.state == UPG_IDLE);
    upg_at_quit();
    CHECK(started == 0);
    wait_settled();
    CHECK(!exists("setup-0.2.1"));
    g_upg_installed_test = NULL;

    // ---- a start mark with no answer for longer than any helper runs: tried, and the window says so
    ready_package("0.2.1");
    put("setup-0.2.1/" UPG_STARTED_FILE, "{\"started_s\":1000}\n");   // 1970, beside a ready mark: the start counts
    reboot();
    CHECK(upg_status().state == UPG_IDLE);
    CHECK(upg_last_failure(rv, sizeof rv, re, sizeof re, &rc) && !strcmp(rv, "0.2.1") && rc == -1 && !re[0]);
    wait_settled();
    CHECK(!exists("setup-0.2.1"));

    // ---- Restart and update, and the helper can't start: the game starts again instead of staying closed
    ready_package("0.2.1");
    reboot();
    CHECK(upg_restart_now());
    g_start_fails = 1;
    restarts = 0;
    upg_at_quit();
    CHECK(started == 0 && restarts == 1 && restart_started == 0);
    CHECK(exists("setup-0.2.1/" UPG_READY_FILE) && !exists("setup-0.2.1/" UPG_STARTED_FILE));   // still ready
    g_start_fails = 0;
    reboot();   // a quit that was not Restart and update: no restart
    CHECK(upg_status().state == UPG_READY);
    g_start_fails = 1;
    upg_at_quit();
    CHECK(restarts == 1);
    g_start_fails = 0;
    upg_cancel();
    wait_settled();

    // ---- a ready package the player drops: out of use at once (a quit right after can't bring it back), then gone
    reboot();
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_READY);
    upg_cancel();
    CHECK(!exists("setup-0.2.1"));
    st = wait_settled();
    CHECK(st.state == UPG_IDLE && !exists("setup-0.2.1.part"));
    upg_at_quit();
    CHECK(started == 0);
    reboot();
    CHECK(upg_status().state == UPG_IDLE);

    // ---- Skip this version: a ready package goes and nothing installs at quit; with none, nothing changes
    upg_skipped("v0.2.1");
    st = upg_status();
    CHECK(st.state == UPG_IDLE && st.error == UPG_ERR_NONE);
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_READY);
    upg_skipped("v0.2.1");
    CHECK(!exists("setup-0.2.1"));
    wait_settled();
    upg_at_quit();
    CHECK(started == 0);
    // a running download stops
    setenv("XCX_UPDATE_TEST_SLOW_MS", "50", 1);
    snprintf(url, sizeof url, "file:%s", big);
    release(ASSET, url, big, size_of(big));
    CHECK(upg_start(&g_r));
    upg_skipped("v0.2.1");
    st = wait_settled();
    CHECK(st.state == UPG_IDLE && !exists("setup-0.2.1"));
    unsetenv("XCX_UPDATE_TEST_SLOW_MS");
    // a stop that comes after the worker's last look at it: the package it just put in place goes too
    ready_package("0.2.1");
    reboot();
    CHECK(upg_status().state == UPG_READY);
    g_upg_running = true;
    upg_skipped("v0.2.1");
    CHECK(exists("setup-0.2.1"));
    upg_finish(UPG_READY, UPG_ERR_NONE, NULL, 0);
    CHECK(!exists("setup-0.2.1"));
    st = wait_settled();
    CHECK(st.state == UPG_IDLE && st.error == UPG_ERR_CANCELLED);
    upg_at_quit();
    CHECK(started == 0);
    snprintf(url, sizeof url, "file:%s", good);
    release(ASSET, url, good, size_of(good));
    reboot();

    // ---- a ready package that lost its program: Restart and update does not close the game
    ready_package("0.2.1");
    char p[2048];
    snprintf(p, sizeof p, "%s/update/setup-0.2.1/" HELPER, g_game);
    reboot();
    CHECK(upg_status().state == UPG_READY);
    plat_fs_unlink(p);
    CHECK(!upg_restart_now());
    st = wait_settled();
    CHECK(st.state == UPG_FAILED && st.error == UPG_ERR_DAMAGED && !exists("setup-0.2.1"));

    // ---- the background build (piece 3): at the title it starts by itself, lowest priority, watching this game
    reboot();
    remove_result();
    ready_package("0.2.1");
    char exe_rel[64];
#ifdef _WIN32
    snprintf(exe_rel, sizeof exe_rel, "staged/xcx.exe");
#else
    snprintf(exe_rel, sizeof exe_rel, "staged/xcx");
#endif
    stage_starts = 0;
    st = tick(false);   // in the world: a ready package waits there
    CHECK(st.state == UPG_READY && st.stage == UPG_STAGE_WAITING && stage_starts == 0);
    put(UPG_STAGE_STOP, "stop\n");   // an old stop file: removed before the start
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING && stage_starts == 1 && stage_low == 1 && !exists(UPG_STAGE_STOP));
    snprintf(want, sizeof want, "%s-m|installer|--stage|%s/staged|--dest|%s|--watch-pid|%u|", extract, g_upg_dir, g_game,
             plat_process_id());
    CHECK(!strcmp(stage_args, want));
    if (strcmp(stage_args, want)) printf("  args %s\n  want %s\n", stage_args, want);
    CHECK(strstr(stage_cwd, "update/setup-0.2.1") != NULL);
    // its progress, from the end of Setup's progress lines
    put("progress.txt", "progress 0 Check\nprogress 0.250 Lift\nwarning: x\nprogress 0.400 Compile\n");
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING && st.stage_frac > 0.39f && st.stage_frac < 0.41f && stage_starts == 1);
    // ... also while Setup still has the file open for writing (on Windows a read handle must share writing, and a
    // stat of the folder entry reports a stale size)
    {
        char pp[2048];
        snprintf(pp, sizeof pp, "%s/update/progress.txt", g_game);
        FILE *w = fopen(pp, "ab");
        CHECK(w != NULL);
        if (w) {
            fputs("progress 0.450 Compile\n", w);
            fflush(w);
            st = tick(true);
            CHECK(st.stage_frac > 0.44f && st.stage_frac < 0.46f);
            fclose(w);
        }
        // a build resumed after a stop counts from its own start again: the window never goes back
        put("progress.txt", "progress 0.050 Compile\n");
        st = tick(true);
        CHECK(st.stage_frac > 0.44f && st.stage_frac < 0.46f);
    }
    // a save is loaded: it is asked to stop, and stops (cancelled); nothing starts again in the world
    st = tick(false);
    CHECK(exists(UPG_STAGE_STOP) && st.stage == UPG_STAGE_BUILDING);
    stage_ends(5);
    st = tick(false);
    CHECK(st.stage == UPG_STAGE_WAITING && stage_starts == 1);
    CHECK(st.stage_frac > 0.44f && st.stage_frac < 0.46f);   // the paused build says how far it got
    st = tick(false);
    CHECK(stage_starts == 1);
    // the player keeps it going: it resumes with fewer jobs
    upg_stage_keep(true);
    st = tick(false);
    CHECK(st.stage == UPG_STAGE_BUILDING && st.stage_kept && stage_starts == 2 && !exists(UPG_STAGE_STOP));
    char jobs[32];
    snprintf(jobs, sizeof jobs, "|--jobs|%u|", (unsigned)UPG_STAGE_GAME_JOBS());
    CHECK(strstr(stage_args, jobs) != NULL);
    st = tick(false);
    CHECK(!exists(UPG_STAGE_STOP));   // kept: not stopped in the world
    // it finishes: staged, told once, and the quit swaps it in (seconds)
    put("staged/" UPG_STAGE_MARK, "{\n \"dest\": \"x\",\n \"staged\": \"0.2.1+abc\",\n \"finished\": \"x\"\n}\n");
    put(exe_rel, "exe");
    stage_ends(0);
    st = tick(false);
    CHECK(st.stage == UPG_STAGE_STAGED && st.stage_frac == 1.0f);
    char dv[32] = "";
    CHECK(upg_stage_take_done(dv, sizeof dv) && !strcmp(dv, "0.2.1"));
    CHECK(!upg_stage_take_done(dv, sizeof dv));
    st = tick(true);
    CHECK(stage_starts == 2);   // built: nothing more to start
    // Restart and update: the ticks until the game closes keep it built, and the quit swaps it in
    CHECK(upg_restart_now());
    st = tick(false);
    CHECK(st.stage == UPG_STAGE_STAGED);
    started = 0;
    upg_at_quit();
    CHECK(started == 1);
    snprintf(want, sizeof want, "%s-m|installer|--apply-staged|%s/staged|--dest|%s|--wait-pid|%u|--relaunch|", extract,
             g_upg_dir, g_game, plat_process_id());
    CHECK(!strcmp(started_args, want));
    if (strcmp(started_args, want)) printf("  args %s\n  want %s\n", started_args, want);
    // a start that finds it built (an earlier run): staged at once, no build
    reboot();
    ready_package("0.2.1");
    stage_starts = 0;
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_STAGED && stage_starts == 0);
    CHECK(!upg_stage_take_done(dv, sizeof dv));   // not built in this run: no card
    // a mark for another version is not this build
    put("staged/" UPG_STAGE_MARK, "{\"staged\": \"0.2.0\"}");
    reboot();
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING && stage_starts == 1);
    // busy (another helper still ends): waits before the next try
    stage_ends(2);
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_WAITING && stage_starts == 1);
    st = tick(true);
    CHECK(stage_starts == 1);
    // busy again: the wait doubles (a helper that holds the lock for long is not asked every 10 s)
    uint64_t first = g_stage_retry_ms - plat_now_ms();
    g_stage_retry_ms = 0;
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING && stage_starts == 2);
    stage_ends(2);
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_WAITING && g_stage_retry_ms - plat_now_ms() > first + 5000);
    upg_stage_keep(false);   // a press clears the wait
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING && stage_starts == 3);
    // the build fails: no more tries, and the quit rebuilds in place (piece 2's way)
    stage_ends(4);
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_FAILED && st.stage_exit == 4);
    st = tick(true);
    CHECK(stage_starts == 3);
    started = 0;
    restart_started = 0;
    upg_at_quit();
    CHECK(started == 1 && strstr(started_args, "|--apply-update|") != NULL);
    // an exit code that can't be known: the helper's result.json for the stage says
    reboot();
    ready_package("0.2.1");
    put("staged/" UPG_STAGE_MARK, "{}");
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING);
    put("result.json", "{\"ok\": false, \"action\": \"stage\", \"to\": \"0.2.1\", \"error\": \"update.needs_game_files\", \"exit\": 3}");
    stage_ends(-1);
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_FAILED && st.stage_exit == 3);
    char rv2[32], re2[64];
    int rc2 = 0;
    CHECK(!upg_last_failure(rv2, sizeof rv2, re2, sizeof re2, &rc2));   // a build's own result is no failed install
    remove_result();
    // a stop nobody asked for (5): tried again later, not at once
    reboot();
    ready_package("0.2.1");
    st = tick(true);
    int s0 = stage_starts;
    stage_ends(5);
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_WAITING && stage_starts == s0 && g_stage_retry_ms > plat_now_ms());
    // a refusal with its reason (2, and a result.json this run wrote): failed, no more tries
    g_stage_retry_ms = 0;
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING && stage_starts == s0 + 1);
    plat_sleep_ms(20);
    put("result.json", "{\"ok\": false, \"action\": \"stage\", \"error\": \"update.swap_pending\", \"exit\": 2}");
    stage_ends(2);
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_FAILED && stage_starts == s0 + 1);
    // an earlier run's result.json is not this helper's answer: no exit code and no answer is tried again later
    reboot();
    ready_package("0.2.1");
    put("result.json", "{\"ok\": false, \"action\": \"stage\", \"error\": \"update.needs_game_files\", \"exit\": 3}");
    plat_sleep_ms(20);
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING);
    stage_ends(-1);
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_WAITING && g_stage_retry_ms > plat_now_ms());
    // busy (2) while an earlier game's build, still ending, wrote its own stop after this start: still busy
    g_stage_retry_ms = 0;
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING);
    plat_sleep_ms(20);
    put("result.json", "{\"ok\": false, \"action\": \"stage\", \"error\": \"update.cancelled\", \"exit\": 5}");
    stage_ends(2);
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_WAITING);
    remove_result();
    // busy too often: failed, so the quit takes the long way
    CHECK(g_stage_busy == 2);   // the two above
    for (int i = 2; i <= UPG_STAGE_BUSY_MAX; i++) {   // retried UPG_STAGE_BUSY_MAX times; the end after that fails
        CHECK(st.stage == UPG_STAGE_WAITING);
        g_stage_retry_ms = 0;
        st = tick(true);
        CHECK(st.stage == UPG_STAGE_BUILDING);
        stage_ends(2);
        st = tick(true);
    }
    CHECK(st.stage == UPG_STAGE_FAILED);
    // a build that ended just before the quit, before the tick looked: swapped in all the same
    reboot();
    ready_package("0.2.1");
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING);
    put("staged/" UPG_STAGE_MARK, "{\"staged\": \"0.2.1+abc\"}");
    put(exe_rel, "exe");
    started = 0;
    upg_at_quit();
    CHECK(started == 1 && strstr(started_args, "--apply-staged") != NULL);
    put("staged/" UPG_STAGE_MARK, "{}");
    // kept going, but started at the title with every job: in the world it starts again with --jobs
    reboot();
    ready_package("0.2.1");
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING && !strstr(stage_args, "--jobs"));
    upg_stage_keep(true);
    st = tick(false);
    CHECK(exists(UPG_STAGE_STOP));
    stage_ends(5);
    st = tick(false);
    CHECK(st.stage == UPG_STAGE_BUILDING && strstr(stage_args, "--jobs") != NULL);
    stage_ends(5);
    upg_stage_keep(false);
    // dropped while it builds: asked to stop at once, the package out of use; its folder, which the helper runs
    // from, goes once the helper ended; nothing starts again
    reboot();
    ready_package("0.2.1");
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING);
    upg_cancel();
    CHECK(exists(UPG_STAGE_STOP));
    CHECK(exists("setup-0.2.1/" HELPER) && !exists("setup-0.2.1/" UPG_READY_FILE));
    plat_mutex_lock(&g_upg_mu);
    CHECK(g_upg_cleaners == 1);   // a download of 0.2.1 again meanwhile waits for the folder to go
    plat_mutex_unlock(&g_upg_mu);
    stage_ends(5);
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_NONE);
    wait_settled();
    CHECK(!exists("setup-0.2.1"));
    // Skip this version while it builds: the same, and nothing installs at the quit
    ready_package("0.2.1");
    reboot();
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING);
    upg_skipped("v0.2.1");
    CHECK(exists(UPG_STAGE_STOP) && !exists("setup-0.2.1/" UPG_READY_FILE));
    stage_ends(5);
    int skip_starts = stage_starts;
    st = tick(true);
    CHECK(st.state == UPG_IDLE && st.stage == UPG_STAGE_NONE && stage_starts == skip_starts);
    wait_settled();
    CHECK(!exists("setup-0.2.1"));
    started = 0;
    upg_at_quit();
    CHECK(started == 0);
    // Skip this version once it is built (staged), and in the moment between the build's end and the look that sees it:
    // no swap at the quit, though the built files stay, and none after a restart
    for (int seen = 0; seen < 2; seen++) {
        ready_package("0.2.1");
        reboot();
        st = tick(true);
        CHECK(st.stage == UPG_STAGE_BUILDING);
        put("staged/" UPG_STAGE_MARK, "{\"staged\": \"0.2.1+abc\"}");
        put(exe_rel, "exe");
        stage_ends(0);
        if (seen) {
            st = tick(true);
            CHECK(st.stage == UPG_STAGE_STAGED);
        }
        upg_skipped("v0.2.1");
        started = 0;
        upg_at_quit();
        CHECK(started == 0 && exists("staged/" UPG_STAGE_MARK));
        st = tick(true);
        CHECK(st.state == UPG_IDLE && st.stage == UPG_STAGE_NONE);
        wait_settled();
        CHECK(!exists("setup-0.2.1"));
        reboot();
        st = tick(true);
        upg_at_quit();
        CHECK(started == 0 && st.state == UPG_IDLE && st.stage == UPG_STAGE_NONE);
        put("staged/" UPG_STAGE_MARK, "{}");   // not a finished build, for what follows
    }
    // a skipped test build leaves a ready release alone; a skipped release takes its own ready candidate along
    ready_package("0.2.1");
    reboot();
    CHECK(upg_status().state == UPG_READY);
    upg_skipped("test-0.3.0-rc1");
    CHECK(upg_status().state == UPG_READY && exists("setup-0.2.1/" UPG_READY_FILE));
    upg_skipped("v0.2.2");
    wait_settled();
    CHECK(upg_status().state == UPG_IDLE && !exists("setup-0.2.1"));
    g_tests_setting = "1";
    ready_package("0.3.0-rc2");
    reboot();
    upg_skipped("test-0.3.0-rc1");
    CHECK(upg_status().state == UPG_READY);
    upg_skipped("v0.3.0");
    wait_settled();
    CHECK(upg_status().state == UPG_IDLE && !exists("setup-0.3.0-rc2"));
    // off after Restart and update was pressed: nothing installs, and the game still comes back
    ready_package("0.3.0-rc1");
    reboot();
    CHECK(upg_status().state == UPG_READY && upg_restart_now());
    g_tests_setting = "0";
    tick(true);
    CHECK(upg_status().state == UPG_READY);
    started = restarts = 0;
    upg_at_quit();
    CHECK(started == 0 && restarts == 1);
    g_tests_setting = "1";
    // Offer test builds off again: a ready test build is not installed at a quit, and the next look removes it
    ready_package("0.3.0-rc1");
    g_tests_setting = "1";
    reboot();
    st = tick(true);
    CHECK(st.state == UPG_READY && !strcmp(st.version, "0.3.0-rc1") && st.stage == UPG_STAGE_BUILDING);
    g_tests_setting = "0";
    started = 0;
    upg_at_quit();
    CHECK(started == 0 && exists("setup-0.3.0-rc1/" UPG_READY_FILE));
    tick(true);
    stage_ends(0);   // its folder goes once the build that runs from it has stopped
    tick(true);
    st = wait_settled();
    CHECK(st.state == UPG_IDLE && st.stage == UPG_STAGE_NONE && !exists("setup-0.3.0-rc1"));
    // the check off, or RecompLauncher: no build
    reboot();
    ready_package("0.2.1");
    stage_starts = 0;
    g_check_setting = "off";
    st = tick(true);
    CHECK(stage_starts == 0);
    g_check_setting = "";
    // the helper can't start: failed, the quit rebuilds instead
    g_stage_start_fails = 1;
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_FAILED && st.stage_exit == -1 && stage_starts == 0);
    g_stage_start_fails = 0;
    // a slow start (Setup's program scanned as it starts): not on the ticking thread and not under the lock, so the
    // frame that ticks and asks for the status goes on meanwhile; one start only
    reboot();
    ready_package("0.2.1");
    stage_starts = 0;
    g_start_reached = g_start_passed = 0;
    g_stage_start_gate = 1;
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING && stage_starts == 0);
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING && stage_starts == 0);
    CHECK(wait_flag(&g_start_reached) && g_start_thread != g_tick_thread);
    // the start goes on while the lock is held: it does not run under it
    plat_mutex_lock(&g_upg_mu);
    g_stage_start_gate = 0;
    CHECK(wait_flag(&g_start_passed));
    plat_mutex_unlock(&g_upg_mu);
    wait_started();
    CHECK(stage_starts == 1);
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING && stage_starts == 1);
    stage_ends(5);
    st = tick(true);
    // stepped aside while still starting (into the world without a press): asked to stop, and it stops once started
    reboot();
    ready_package("0.2.1");
    g_stage_start_gate = 1;
    st = tick(true);
    st = tick(false);
    CHECK(exists(UPG_STAGE_STOP));
    g_stage_start_gate = 0;
    wait_started();
    stage_ends(5);
    st = tick(false);
    CHECK(st.stage == UPG_STAGE_WAITING);
    // dropped while still starting: its folder goes once it ended
    reboot();
    ready_package("0.2.1");
    g_stage_start_gate = 1;
    st = tick(true);
    upg_cancel();
    CHECK(exists(UPG_STAGE_STOP) && exists("setup-0.2.1/" HELPER));
    g_stage_start_gate = 0;
    wait_started();
    stage_ends(5);
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_NONE);
    wait_settled();
    CHECK(!exists("setup-0.2.1"));
    // and one that fails to start after it was dropped: the folder goes all the same
    reboot();
    ready_package("0.2.1");
    g_stage_start_gate = 1;
    g_stage_start_fails = 1;
    st = tick(true);
    upg_cancel();
    g_stage_start_gate = 0;
    wait_started();
    g_stage_start_fails = 0;
    wait_settled();
    CHECK(!exists("setup-0.2.1"));
    plat_mutex_lock(&g_upg_mu);
    CHECK(!g_stage_starting && !g_stage_proc && !g_upg_cleaners && !g_stage_drop_ver[0]);
    plat_mutex_unlock(&g_upg_mu);
    // the game quits while the helper still starts: asked to stop, and the quit rebuilds the long way
    reboot();
    ready_package("0.2.1");
    g_stage_start_gate = 1;
    st = tick(true);
    CHECK(st.stage == UPG_STAGE_BUILDING);
    started = 0;
    restart_started = 0;
    upg_at_quit();
    CHECK(started == 1 && strstr(started_args, "|--apply-update|") != NULL);
    CHECK(exists(UPG_STAGE_STOP));
    g_stage_start_gate = 0;
    wait_started();
    stage_ends(5);
    upg_cancel();   // dropped (Don't install): its folder goes once the end is seen, and nothing starts again
    s0 = stage_starts;
    tick(true);
    wait_settled();
    plat_mutex_lock(&g_upg_mu);
    CHECK(!g_stage_proc && !g_stage_starting && !g_upg_cleaners);
    plat_mutex_unlock(&g_upg_mu);
    CHECK(stage_starts == s0 && !exists("setup-0.2.1"));
    // an install the last switch failed: the window says so as for piece 2's
    helper_result(false, "0.2.1", "update.swap_failed", 4);
    plat_mutex_lock(&g_upg_mu);
    plat_mutex_unlock(&g_upg_mu);
    {
        char t[400];
        snprintf(t, sizeof t, "{\"ok\": false, \"action\": \"apply-staged\", \"to\": \"0.2.1\", \"error\": "
                              "\"update.swap_failed\", \"exit\": 4}");
        put("result.json", t);
    }
    CHECK(upg_last_failure(rv2, sizeof rv2, re2, sizeof re2, &rc2) && !strcmp(rv2, "0.2.1") && rc2 == 4);
    remove_result();
    upg_cancel();
    wait_settled();

    // ---- a background build stopped as the game quit answers after the quit's start mark: no "tried" from that
    reboot();
    ready_package("0.2.1");
    started = 0;
    upg_at_quit();
    CHECK(started == 1);
    plat_sleep_ms(30);
    put("result.json", "{\"ok\": false, \"action\": \"stage\", \"to\": \"0.2.1\", \"error\": \"update.cancelled\", \"exit\": 5}");
    reboot();
    CHECK(upg_status().state == UPG_IDLE);
    CHECK(!upg_last_failure(rv2, sizeof rv2, re2, sizeof re2, &rc2));
    wait_settled();
    CHECK(exists("setup-0.2.1/" HELPER));   // left alone: the helper may still run from it
    remove_result();
    {
        char p2[2048];
        snprintf(p2, sizeof p2, "%s/update/setup-0.2.1", g_game);
        upg_rm_tree(p2);
    }

    // ---- going back one version: the switch kept the old build and its Setup stays
    reboot();
    g_upg_installed_test = "0.2.1";
    ready_package("0.2.1");   // the Setup that made the switch (marks and all)
    put("setup-0.2.1/" UPG_STARTED_FILE, "{\"started_s\":1000}\n");
    char v0[32] = "";
    CHECK(!upg_rollback_offered(v0, sizeof v0));   // nothing kept yet: that Setup goes
    wait_settled();
    CHECK(!exists("setup-0.2.1"));
    ready_package("0.2.1");
    put("previous/manifest.json", "{\n \"names\": [\"xcx.exe\"],\n \"release\": \"0.2.0+973c626\",\n"
                                  " \"replaced_by\": \"0.2.1+abc\",\n \"swapped\": \"x\"\n}\n");
    reboot();
    CHECK(upg_status().state == UPG_IDLE);
    CHECK(upg_rollback_offered(v0, sizeof v0) && !strcmp(v0, "0.2.0"));
    CHECK(upg_last_failure(rv2, sizeof rv2, re2, sizeof re2, &rc2) == false);   // the kept Setup is no failed install
    wait_settled();
    CHECK(exists("setup-0.2.1/" HELPER));
    started = 0;
    upg_at_quit();
    CHECK(started == 0);   // not asked: nothing at quit
    CHECK(upg_rollback_now());
    upg_at_quit();
    CHECK(started == 1);
    snprintf(want, sizeof want, "%s-m|installer|--rollback|--dest|%s|--wait-pid|%u|--relaunch|", extract, g_game,
             plat_process_id());
    CHECK(!strcmp(started_args, want));
    if (strcmp(started_args, want)) printf("  args %s\n  want %s\n", started_args, want);
    CHECK(strstr(started_cwd, "update/setup-0.2.1") != NULL);
    // a going back that failed for a passing reason (the game still ran): offered again
    put("result.json", "{\"ok\": false, \"action\": \"rollback\", \"error\": \"update.game_running\", \"exit\": 2}");
    reboot();
    g_upg_installed_test = "0.2.1";
    CHECK(upg_rollback_offered(v0, sizeof v0));
    // a going back Setup refused (the kept build made for other game files): not offered again
    put("result.json", "{\"ok\": false, \"action\": \"rollback\", \"error\": \"update.previous_stale\", \"exit\": 4}");
    reboot();
    g_upg_installed_test = "0.2.1";
    CHECK(!upg_rollback_offered(v0, sizeof v0));
    remove_result();
    reboot();
    g_upg_installed_test = "0.2.1";
    CHECK(upg_rollback_offered(v0, sizeof v0));
    // a kept build from another switch (stale), or none to go back to: not offered
    reboot();
    put("previous/manifest.json", "{\"release\": \"0.2.0\", \"replaced_by\": \"0.1.9\"}");
    CHECK(!upg_rollback_offered(v0, sizeof v0));
    reboot();
    put("previous/manifest.json", "{\"release\": \"0.2.2\", \"replaced_by\": \"0.2.1\"}");
    CHECK(!upg_rollback_offered(v0, sizeof v0));
    // the release over its candidate: going back names the candidate
    reboot();
    ready_package("0.3.0");
    put("previous/manifest.json", "{\"release\": \"0.3.0-rc1+973c626\", \"replaced_by\": \"0.3.0+abc1234\"}");
    g_upg_installed_test = "0.3.0";
    CHECK(upg_rollback_offered(v0, sizeof v0) && !strcmp(v0, "0.3.0-rc1"));
    {
        char p2[2048];
        snprintf(p2, sizeof p2, "%s/update/setup-0.3.0", g_game);
        upg_rm_tree(p2);
    }
    // after going back (0.2.0 installed): the newer Setup (started from, as the switch left it) is no package of ours
    // any more and goes, quietly: no "the install did not finish"
    {
        char p2[2048];
        snprintf(p2, sizeof p2, "%s/update/setup-0.2.1/" UPG_READY_FILE, g_game);
        plat_fs_unlink(p2);
    }
    put("setup-0.2.1/" UPG_STARTED_FILE, "{\"started_s\":1000}\n");
    plat_sleep_ms(30);
    put("result.json", "{\"ok\": true, \"action\": \"rollback\", \"from\": \"0.2.1\", \"to\": \"0.2.0\", \"error\": \"\", \"exit\": 0}");
    reboot();
    put("previous/manifest.json", "{\"release\": \"0.2.1\", \"replaced_by\": \"0.2.0\"}");
    g_upg_installed_test = "0.2.0";
    CHECK(!upg_rollback_offered(v0, sizeof v0));
    CHECK(upg_status().state == UPG_IDLE);
    CHECK(!upg_last_failure(rv2, sizeof rv2, re2, sizeof re2, &rc2));
    wait_settled();
    CHECK(!exists("setup-0.2.1"));
    g_upg_installed_test = NULL;
    remove_result();
    {
        char p2[2048];
        snprintf(p2, sizeof p2, "%s/update/previous", g_game);
        upg_rm_tree(p2);
        snprintf(p2, sizeof p2, "%s/update/staged", g_game);
        upg_rm_tree(p2);
    }

    test_withdrawn();

    // ---- through the network path (mod_fetch_ex)
    reboot();
    snprintf(url, sizeof url, "https://copy/%s", good);
    release(ASSET, url, good, size_of(good));
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_READY && exists("setup-0.2.1/" HELPER));

    printf("%s %d checks\n", fails ? "FAILED" : "ok", checks);
    return fails ? 1 : 0;
}
