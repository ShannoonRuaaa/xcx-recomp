// runtime/update_check.c on its own, for tests/update_check_test.py: the JSON reader, version compare, release
// filtering, skip, the critical marker, digests, the launcher refusal, due logic and the state file, against a
// release list we wrote by hand (tests/update_check/feed.json, shaped like the GitHub API's). argv[1] is that folder,
// argv[2] an empty scratch folder standing in for the game folder's update/. mod_fetch_ex is a stub that copies the feed;
// the other release lists the checks need are written into the scratch folder as they go.
// Prints "FAIL file:line: expr" per failed check and "ok <n> checks" at the end; exit 1 on any failure.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Allocation counting for the big-feed check: the reader's calls to malloc, calloc and realloc add up here.
// g_fail_realloc makes realloc fail (the state file's text running out of memory).
static size_t g_alloc_bytes;
static int g_fail_realloc;
static void *cnt_malloc(size_t n) { g_alloc_bytes += n; return malloc(n); }
static void *cnt_calloc(size_t n, size_t m) { g_alloc_bytes += n * m; return calloc(n, m); }
static void *cnt_realloc(void *p, size_t n) { g_alloc_bytes += n; return g_fail_realloc ? NULL : realloc(p, n); }
#define malloc cnt_malloc
#define calloc cnt_calloc
#define realloc cnt_realloc

#include "../runtime/update_check.c"

#undef malloc
#undef calloc
#undef realloc

#ifdef _WIN32
#define setenv(k, v, o) _putenv_s(k, v)
#define unsetenv(k) _putenv_s(k, "")
#endif

const char rt_port_version[] = "0.2.0+973c626";

// ---- stubs for what update_check.c reaches
static char cfg_check[16], cfg_wn[4], cfg_tests[4];
const char *cfg_value(const char *name) {
    if (!strcmp(name, "XCX_UPDATE_CHECK")) return cfg_check[0] ? cfg_check : "daily";
    if (!strcmp(name, "XCX_WHATS_NEW")) return cfg_wn[0] ? cfg_wn : "1";
    if (!strcmp(name, "XCX_UPDATE_TEST_BUILDS")) return cfg_tests[0] ? cfg_tests : "0";
    return "";
}
int cfg_bool(const char *name) { return strcmp(cfg_value(name), "0") != 0; }   // as cfg.c
// XCX_UPDATE_FEED is read from the environment (plat_getenv), as in the game; NULL or "" unsets it.
static void set_feed(const char *v) {
    if (v && *v) setenv("XCX_UPDATE_FEED", v, 1);
    else unsetenv("XCX_UPDATE_FEED");
}
static unsigned cfg_ver = 1;
unsigned cfg_version(void) { return cfg_ver; }
void rt_log(const char *fmt, ...) { (void)fmt; }
void rt_mods_shutdown(void) {}

// The stub plays GitHub: fetch_status answers (200 with the canned file), fetch_left is X-RateLimit-Remaining;
// fetch_fail: no answer at all, fetch_local: a failure on this computer, fetch_broken: a 200 that broke off.
static char fetch_src[1100], fetch_url[600];
static int fetch_calls;
static int fetch_fail, fetch_local, fetch_broken;
static int fetch_status = 200, fetch_left = -1;
const char *mod_fetch_ex(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx,
                         FetchJob *ans) {
    (void)max; (void)progress; (void)ctx;
    fetch_calls++;
    snprintf(fetch_url, sizeof fetch_url, "%s", url);
    *ans = (FetchJob){0};
    ans->ratelimit_left = -1;
    if (fetch_local) { ans->local = true; return MOD_FETCH_NOT_SAVED; }
    if (fetch_fail) return "the server could not be reached; check the internet connection";
    ans->ratelimit_left = fetch_left;
    ans->status = fetch_status;
    if (fetch_status != 200) return fetch_status == 404 ? "the file is no longer at its link" : "the server refused the download";
    if (fetch_broken) return "the download broke off";
    uint64_t n; uint8_t *d = plat_file_read(fetch_src, &n);
    if (!d) return "no canned file";
    plat_file_write(path, d, n);
    free(d);
    return NULL;
}

static int64_t fake_now = 1800000000;
static int64_t clock_fn(void) { return fake_now; }

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void wait_done(void) {
    for (int i = 0; i < 500; i++) {
        if (!upd_status().checking) break;
        plat_sleep_ms(10);
    }
    for (int i = 0; i < 500; i++) {   // and the state file is written
        plat_mutex_lock(&g_mu);
        bool busy = g_dirty || g_writer;
        plat_mutex_unlock(&g_mu);
        if (!busy) return;
        plat_sleep_ms(10);
    }
}

// A fresh session: the module forgets everything in memory (the state file stays).
static void wait_writer(void) {   // the state file's writer and reader threads have finished
    for (int i = 0; i < 500; i++) {
        plat_mutex_lock(&g_mu);
        bool busy = g_dirty || g_writer || g_loading;
        plat_mutex_unlock(&g_mu);
        if (!busy) return;
        plat_sleep_ms(10);
    }
}

static void start_session(const char *own) {   // own: the installed version, NULL for rt_port_version
    wait_writer();
    g_launcher = -1;
    plat_mutex_lock(&g_mu);
    list_free(&g_rel);
    g_inited = g_checking = g_failed = g_loaded = g_loading = false;
    g_checked_at = g_fail_at = g_attempt_at = g_saved_attempt = 0;
    g_fail_kind = UPD_FAIL_NONE;
    g_error[0] = g_skipped[0][0] = g_skipped[1][0] = g_card[0][0] = g_card[1][0] = 0;
    upd_installed_override = own;
    g_gen++;
    plat_mutex_unlock(&g_mu);
    upd_init();
}
static void new_session(void) { start_session(NULL); }

static bool loaded_now(void) {
    plat_mutex_lock(&g_mu);
    bool l = g_loaded;
    plat_mutex_unlock(&g_mu);
    return l;
}
static bool wait_loaded(void) {   // the state file read by its own thread (the setting turned on in the session)
    for (int i = 0; i < 500 && !loaded_now(); i++) plat_sleep_ms(10);
    return loaded_now();
}

static void write_text(const char *path, const char *text) { plat_file_write(path, text, strlen(text)); }
static uint8_t *read_all(const char *path) {   // the file as a C string, NULL when missing
    uint64_t n = 0;
    uint8_t *d = plat_file_read(path, &n);
    if (!d) return NULL;
    uint8_t *z = realloc(d, (size_t)n + 1);
    if (!z) { free(d); return NULL; }
    z[n] = 0;
    return z;
}

// One release as the API gives it (no assets), for the lists written below.
static void rel_json(Buf *b, const char *tag, const char *body, bool first) {
    char t[512];
    snprintf(t, sizeof t, "%s{\"tag_name\":\"%s\",\"name\":\"%s\",\"draft\":false,\"prerelease\":false,"
             "\"published_at\":\"2026-12-01T00:00:00Z\",\"body\":\"%s\",\"assets\":[]}", first ? "" : ",", tag, tag, body);
    b_str(b, t);
}

// A check of the list at path through the test feed (a fresh session on state-test.json); the snapshot after it.
static UpdStatus check_list(const char *path) {
    set_feed(path);
    new_session();
    upd_check_now();
    wait_done();
    return upd_status();
}

static void test_versions(void) {
    CHECK(upd_version_cmp("0.2.0", "0.2.0") == 0);
    CHECK(upd_version_cmp("0.2.0+973c626", "0.2.0") == 0);
    CHECK(upd_version_cmp("v0.2.0", "0.2.0+abc") == 0);
    // a candidate comes before its release and after the release before it; its number is a number, not text
    CHECK(upd_version_cmp("0.3.0-rc1", "0.3.0") < 0 && upd_version_cmp("0.3.0", "0.3.0-rc9") > 0);
    CHECK(upd_version_cmp("0.3.0-rc2", "0.3.0-rc1") > 0 && upd_version_cmp("0.3.0-rc10", "0.3.0-rc9") > 0);
    CHECK(upd_version_cmp("0.3.0-rc1", "0.2.9") > 0 && upd_version_cmp("0.3.0-rc1+973c626", "0.3.0-rc1") == 0);
    CHECK(upd_version_cmp("test-0.3.0-rc2", "0.3.0-rc2") == 0 && upd_version_cmp("test-0.3.0-rc2", "v0.3.0") < 0);
    CHECK(upd_version_cmp("0.3.0-dev+973c626", "0.3.0") == 0 && upd_version_cmp("0.3.0-rcx", "0.3.0") == 0);
    static const char *const trims[][2] = {{"0.3.0-rc1+973c626", "0.3.0-rc1"}, {"0.3.0+973c626", "0.3.0"},
                                           {"0.3.0-dev+973c626", "0.3.0"}, {"0.3.0-rc1", "0.3.0-rc1"}, {"unknown", "unknown"}};
    for (int i = 0; i < 5; i++) {
        char v[32];
        snprintf(v, sizeof v, "%s", trims[i][0]);
        upd_version_trim(v);
        CHECK(!strcmp(v, trims[i][1]));
    }
    CHECK(upd_version_cmp("0.2.1", "0.2.0") > 0);
    CHECK(upd_version_cmp("0.2.0", "0.10.0") < 0);          // numeric, not text
    CHECK(upd_version_cmp("0.10.0", "0.9.9") > 0);
    CHECK(upd_version_cmp("1.0", "0.99.99") > 0);
    CHECK(upd_version_cmp("0.2", "0.2.0") == 0);            // missing parts are 0
    CHECK(upd_version_cmp("0.2.0.1", "0.2.0") > 0);
    CHECK(upd_version_cmp("junk", "0.0.0") == 0);
    CHECK(tag_is_stable("v0.2.1") && tag_is_stable("0.2.1"));
    CHECK(!tag_is_stable("test-0.2.0-rc3") && !tag_is_stable("v0.2.1-rc1") && !tag_is_stable("v0.2.x") && !tag_is_stable(""));
}

// Which releases a game takes, by its own version and Offer test builds: "tag tag ..." newest first.
static void sees(const char *own, const char *feed, const char *want) {
    char got[256] = "";
    upd_installed_override = own;
    JNode *root = j_parse(feed, strlen(feed));
    RelList l = {0};
    CHECK(root && list_from_json(root, &l));
    for (int i = 0; i < l.n; i++) if (upd_takes(l.v[i].tag)) snprintf(got + strlen(got), sizeof got - strlen(got), "%s%s", got[0] ? " " : "", l.v[i].tag);
    CHECK(!strcmp(got, want));
    if (strcmp(got, want)) printf("  %s sees [%s], not [%s]\n", own, got, want);
    list_free(&l);
    j_free(root);
    upd_installed_override = NULL;
}
static void test_candidates(void) {
#define REL(tag, pre) "{\"tag_name\":\"" tag "\",\"prerelease\":" pre "}"
    const char *before = "[" REL("test-0.3.0-rc2", "true") "," REL("test-0.3.0-rc1", "true") "," REL("test-0.4.0-rc1", "true") ","
        REL("test-0.3.0-fix7", "true") "," REL("v0.2.2", "true") "," REL("v0.2.1", "false") "]";
    sees("0.3.0-rc1+973c626", before, "test-0.3.0-rc2 test-0.3.0-rc1 v0.2.1");
    sees("0.2.1+973c626", before, "v0.2.1");      // a player on a release never sees a candidate
    sees("0.3.0-dev+973c626", before, "v0.2.1");
    sees("unknown", before, "v0.2.1");
    const char *after = "[" REL("test-0.3.0-rc2", "true") "," REL("v0.3.0", "false") "," REL("v0.2.1", "false") "]";
    sees("0.3.0-rc1", after, "v0.3.0 v0.2.1");    // the release replaces its candidates
    sees("0.3.0", after, "v0.3.0 v0.2.1");
    snprintf(cfg_tests, sizeof cfg_tests, "1");   // Offer test builds: every candidate no release has replaced
    sees("0.2.1+973c626", before, "test-0.4.0-rc1 test-0.3.0-rc2 test-0.3.0-rc1 v0.2.1");
    sees("0.3.0-rc1", before, "test-0.4.0-rc1 test-0.3.0-rc2 test-0.3.0-rc1 v0.2.1");
    sees("0.2.1", after, "v0.3.0 v0.2.1");
    cfg_tests[0] = 0;
#undef REL
}

static void test_json(void) {
    const char *t = "{\"a\": [1, 2.5, -3, true, false, null, \"x\\u00e9\\ud83d\\ude00\\n\"], \"b\": {\"c\": \"d\"}, \"e\": 18446744073709551615}";
    JNode *r = j_parse(t, strlen(t));
    CHECK(r && r->type == J_OBJ);
    const JNode *a = j_get(r, "a");
    CHECK(a && a->type == J_ARR && a->n == 7);
    CHECK(a->kids[0].is_uint && a->kids[0].u == 1);
    CHECK(a->kids[1].num == 2.5 && !a->kids[1].is_uint);
    CHECK(a->kids[2].num == -3);
    CHECK(a->kids[3].type == J_BOOL && a->kids[3].b && !a->kids[4].b);
    CHECK(a->kids[5].type == J_NULL);
    CHECK(!strcmp(a->kids[6].s, "x\xC3\xA9\xF0\x9F\x98\x80\n"));
    CHECK(!strcmp(j_str(j_get(r, "b"), "c"), "d"));
    CHECK(j_get(r, "e")->u == 18446744073709551615ull);
    CHECK(!j_get(r, "missing"));
    j_free(r);
    const char *bad[] = {"", "{", "[1,]", "{\"a\" 1}", "[1] x", "\"abc", "\"\\q\"", "\"\\ud83d\"", "tru", "{\"a\":}", "[1 2]"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) { JNode *x = j_parse(bad[i], strlen(bad[i])); CHECK(!x); j_free(x); }
    char deep[200];
    memset(deep, '[', 100); memset(deep + 100, ']', 100);
    CHECK(!j_parse(deep, 200));                              // deeper than 32
    CHECK(has_critical_marker("x <!-- xcx: critical --> y") && has_critical_marker("<!--xcx:critical-->"));
    CHECK(!has_critical_marker("<!-- xcx: other -->") && !has_critical_marker("critical") && !has_critical_marker(NULL));
    // the window shows the notes down to the window's end marker, and all of them without one
    char *pn = window_notes("## New\n- A thing\n\n## For contributors\n- CI\n\n<!-- xcx: window end -->\n<details>");
    CHECK(pn && !strcmp(pn, "## New\n- A thing\n\n## For contributors\n- CI"));
    free(pn);
    pn = window_notes("- A thing <!-- xcx: critical -->\n");
    CHECK(pn && !strcmp(pn, "- A thing <!-- xcx: critical -->\n"));
    free(pn);
    CHECK(!window_notes("\n<!--xcx:window end-->\n- CI") && !window_notes("") && !window_notes(NULL));
    char hex[65];
    digest_hex("sha256:ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef0123456789", hex);
    CHECK(!strcmp(hex, "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789"));
    digest_hex("sha256:short", hex); CHECK(!hex[0]);
    digest_hex("md5:00", hex); CHECK(!hex[0]);
    digest_hex(NULL, hex); CHECK(!hex[0]);
}

static void test_filtering_and_fields(const char *dir) {
    char p[1100]; snprintf(p, sizeof p, "%s/feed.json", dir);
    uint64_t n; uint8_t *d = plat_file_read(p, &n);
    CHECK(d);
    if (!d) return;
    JNode *root = j_parse((const char *)d, (size_t)n);
    free(d);
    RelList l;
    CHECK(root && list_from_json(root, &l));
    j_free(root);
    // draft v0.9.0, pre-release v0.2.2 and test-0.2.0-rc3 are dropped; newest first
    CHECK(l.n == 4);
    if (l.n == 4) {
        CHECK(!strcmp(l.v[0].tag, "v0.3.0") && !strcmp(l.v[1].tag, "v0.2.1") && !strcmp(l.v[2].tag, "v0.2.0") && !strcmp(l.v[3].tag, "v0.1.9"));
        CHECK(!strcmp(l.v[0].version, "0.3.0") && !strcmp(l.v[0].name, "Version 0.3.0"));
        CHECK(!strcmp(l.v[0].published, "2026-12-20T10:00:00Z"));
        CHECK(l.v[0].critical && !l.v[1].critical);
        CHECK(l.v[0].notes && strstr(l.v[0].notes, "\xC3\xA9 \xF0\x9F\x98\x80") && strstr(l.v[0].notes, "\"quoted\" line\\path"));
        CHECK(l.v[2].notes == NULL);                          // an empty body
        CHECK(l.v[0].asset_count == 2);                       // the http asset is dropped
        CHECK(!strcmp(l.v[0].assets[0].name, "XCX-Setup-0.3.0-windows.zip") && l.v[0].assets[0].size == 123456789);
        CHECK(!strcmp(l.v[0].assets[0].sha256, "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789"));
        CHECK(!l.v[0].assets[1].sha256[0]);
        CHECK(l.v[1].asset_count == 1 && !l.v[1].assets[0].sha256[0]);   // md5 digests are not used
    }
    list_free(&l);
}

// The check thread is done (checking is false), without waiting for any writer thread: a failure's state file must
// already be on disk then.
static void wait_checking(void) {
    for (int i = 0; i < 500 && upd_status().checking; i++) plat_sleep_ms(10);
}
static bool file_has_now(const char *path, const char *needle) {
    uint8_t *d = read_all(path);
    bool has = d && strstr((char *)d, needle);
    free(d);
    return has;
}

static bool file_has(const char *path, const char *needle) {
    wait_writer();
    uint8_t *d = read_all(path);
    bool has = d && strstr((char *)d, needle);
    free(d);
    return has;
}

// The last check's outcome in the snapshot and the state file, the one-minute limit on Check now (an hour after
// GitHub's limit), a skipped release in the snapshot, and the test feed's stand-in answers.
static void test_outcomes(const char *feed, const char *scratch) {
    char real_state[1100], test_state[1100];
    path_of(real_state, sizeof real_state, "state.json");
    path_of(test_state, sizeof test_state, "state-test.json");
    wait_writer();
    plat_file_delete(real_state);
    plat_file_delete(test_state);
    set_feed(NULL);
    fetch_fail = fetch_local = fetch_broken = 0;
    fetch_status = 200;
    fetch_left = -1;
    snprintf(fetch_src, sizeof fetch_src, "%s", feed);

    // A good check: the outcome and its start are saved.
    new_session();
    fake_now += 2 * 86400;
    int c0 = fetch_calls;
    upd_title_screen(); wait_done();
    UpdStatus st = upd_status();
    CHECK(fetch_calls == c0 + 1 && st.state == UPD_AVAILABLE && !st.failed);
    CHECK(st.fail == UPD_FAIL_NONE && st.attempt_at == fake_now);
    CHECK(file_has(real_state, "\"last_result\":\"ok\""));
    char la[64];
    snprintf(la, sizeof la, "\"last_attempt\":%lld", (long long)fake_now);
    CHECK(file_has(real_state, la));

    // Check now: at most once a minute after the last check started; the snapshot carries the time.
    int c1 = fetch_calls;
    CHECK(!upd_check_now() && fetch_calls == c1);             // the check above just ran
    CHECK(upd_check_now_wait() == UPD_CHECK_NOW_GAP && upd_status().check_now_at == fake_now + UPD_CHECK_NOW_GAP);
    fake_now += 59;
    CHECK(upd_check_now_wait() == 1 && !upd_check_now());
    fake_now += 1;
    CHECK(upd_check_now_wait() == 0 && upd_check_now());
    wait_done();
    CHECK(fetch_calls == c1 + 1);
    // a title screen's check counts too
    fake_now += 86400 + 1;
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == c1 + 2 && !upd_check_now());
    // a clock set back: the minute is not stretched
    fake_now -= 3600;
    CHECK(upd_check_now_wait() == 0);
    fake_now += 3600;
    // off: no check, whatever the minute says
    snprintf(cfg_check, sizeof cfg_check, "off");
    cfg_ver++;
    fake_now += UPD_CHECK_NOW_GAP;
    CHECK(!upd_check_now() && fetch_calls == c1 + 2 && upd_status().state == UPD_OFF);
    cfg_check[0] = 0;
    cfg_ver++;

    // Each failure says why; the known list still decides the state; the outcome is saved and read back.
    struct { int fail, local, broken, status, left; UpdFail kind; const char *name; } cases[] = {
        {1, 0, 0, 200, -1, UPD_FAIL_OFFLINE, "offline"},
        {0, 1, 0, 200, -1, UPD_FAIL_LOCAL, "local"},
        {0, 0, 1, 200, -1, UPD_FAIL_BAD_LIST, "bad_list"},     // an answer that broke off
        {0, 0, 0, 403, 0, UPD_FAIL_RATE_LIMIT, "rate_limited"},
        {0, 0, 0, 429, -1, UPD_FAIL_RATE_LIMIT, "rate_limited"},
        {0, 0, 0, 403, 12, UPD_FAIL_GITHUB, "github"},         // a 403 with requests left is no rate limit
        {0, 0, 0, 500, -1, UPD_FAIL_GITHUB, "github"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        fetch_fail = cases[i].fail;
        fetch_local = cases[i].local;
        fetch_broken = cases[i].broken;
        fetch_status = cases[i].status;
        fetch_left = cases[i].left;
        fake_now += UPD_RETRY;                                // past any hold the case before left
        CHECK(upd_check_now()); wait_checking();
        char want[64];
        snprintf(want, sizeof want, "\"last_result\":\"%s\"", cases[i].name);
        CHECK(file_has_now(real_state, want));               // written by the check thread before it was done
        wait_done();
        st = upd_status();
        CHECK(st.failed && st.fail == cases[i].kind && st.state == UPD_AVAILABLE && st.error[0]);
        // Check now waits the minute, or the hour after GitHub's limit
        bool rate = cases[i].kind == UPD_FAIL_RATE_LIMIT;
        CHECK(upd_check_now_wait() == (rate ? UPD_RETRY : UPD_CHECK_NOW_GAP));
        fake_now += UPD_CHECK_NOW_GAP;
        CHECK(rate ? upd_check_now_wait() == UPD_RETRY - UPD_CHECK_NOW_GAP && !upd_check_now() : upd_check_now_wait() == 0);
        wait_done();
        fake_now -= UPD_CHECK_NOW_GAP;
        int64_t attempt = fake_now;
        new_session();
        st = upd_status();
        CHECK(st.failed && st.fail == cases[i].kind && st.attempt_at == attempt && st.error[0]);
        if (rate) CHECK(upd_check_now_wait() == UPD_RETRY);  // the hour holds across a restart too
        fake_now += UPD_CHECK_NOW_GAP;
    }
    // after GitHub's limit the next start waits the hour; after other failures it checks at once
    fetch_fail = fetch_local = fetch_broken = 0;
    fetch_status = 200;
    fetch_left = -1;
    fake_now += 86400;                                        // due again
    c1 = fetch_calls;
    upd_title_screen(); wait_done();                          // the saved failure is "github": checks
    CHECK(fetch_calls == c1 + 1 && !upd_status().failed);
    CHECK(file_has(real_state, "\"last_result\":\"ok\"") && file_has(real_state, "\"last_error\":\"\""));
    fetch_status = 403;
    fetch_left = 0;
    fake_now += 86400;
    upd_title_screen(); wait_done();
    CHECK(upd_status().fail == UPD_FAIL_RATE_LIMIT);
    new_session();
    fetch_status = 200;
    fetch_left = -1;
    c1 = fetch_calls;
    fake_now += 600;
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == c1 && upd_status().fail == UPD_FAIL_RATE_LIMIT);   // GitHub's limit holds back
    fake_now += 3600;
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == c1 + 1 && !upd_status().failed);

    // A saved failure without a start time (an edited file) is not shown; an older state file without the outcome keys
    // reads as no failure and no attempt.
    {
        char t[512];
        snprintf(t, sizeof t, "{\"last_check\":0,\"last_attempt\":0,\"last_result\":\"offline\",\"releases\":[]}");
        write_text(real_state, t);
        new_session();
        st = upd_status();
        CHECK(!st.failed && st.attempt_at == 0 && st.state == UPD_IDLE);
        snprintf(t, sizeof t, "{\"last_check\":%lld,\"skipped\":\"\",\"card_shown\":\"\",\"releases\":[]}", (long long)fake_now);
        write_text(real_state, t);
        new_session();
        st = upd_status();
        CHECK(!st.failed && st.attempt_at == 0 && st.fail == UPD_FAIL_NONE && st.state == UPD_CURRENT);
    }

    // A newer release the player skipped: up to date, with that release named.
    new_session();
    fake_now += 86400;
    upd_title_screen(); wait_done();
    CHECK(upd_status().state == UPD_AVAILABLE && upd_status().skipped[0] == 0);
    upd_skip("v0.3.0");
    st = upd_status();
    CHECK(st.state == UPD_CURRENT && !strcmp(st.skipped, "0.3.0"));
    // with nothing newer (or a version without a number) no release is called skipped, whatever was skipped once
    upd_installed_override = "0.3.0";
    plat_mutex_lock(&g_mu); g_gen++; plat_mutex_unlock(&g_mu);
    st = upd_status();
    CHECK(st.state == UPD_CURRENT && st.skipped[0] == 0);
    upd_installed_override = "unknown";
    plat_mutex_lock(&g_mu); g_gen++; plat_mutex_unlock(&g_mu);
    CHECK(upd_status().skipped[0] == 0);
    upd_installed_override = NULL;
    plat_mutex_lock(&g_mu); g_gen++; plat_mutex_unlock(&g_mu);
    wait_writer();
    plat_file_delete(real_state);

    // The test feed's stand-in answers (a local file): offline and the limit fail as GitHub would, through the same rule.
    {
        set_feed(feed);
        new_session();
        fake_now += UPD_CHECK_NOW_GAP;
        upd_title_screen(); wait_done();
        CHECK(upd_status().state == UPD_AVAILABLE);
        setenv("XCX_UPDATE_FEED_ANSWER", "offline", 1);
        fake_now += UPD_CHECK_NOW_GAP;
        upd_title_screen(); wait_done();
        CHECK(upd_status().fail == UPD_FAIL_OFFLINE);
        setenv("XCX_UPDATE_FEED_ANSWER", "429", 1);
        fake_now += UPD_CHECK_NOW_GAP;
        upd_title_screen(); wait_done();
        CHECK(upd_status().fail == UPD_FAIL_RATE_LIMIT);
        setenv("XCX_UPDATE_FEED_ANSWER", "403", 1);
        fake_now += UPD_CHECK_NOW_GAP;
        upd_title_screen(); wait_done();
        CHECK(upd_status().fail == UPD_FAIL_RATE_LIMIT);
        setenv("XCX_UPDATE_FEED_ANSWER", "502", 1);
        fake_now += UPD_CHECK_NOW_GAP;
        upd_title_screen(); wait_done();
        CHECK(upd_status().fail == UPD_FAIL_GITHUB);
        setenv("XCX_UPDATE_FEED_ANSWER", "200", 1);           // the file is read, as a good answer brings it
        fake_now += UPD_CHECK_NOW_GAP;
        upd_title_screen(); wait_done();
        CHECK(!upd_status().failed && upd_status().state == UPD_AVAILABLE);
        unsetenv("XCX_UPDATE_FEED_ANSWER");
        set_feed(NULL);
        (void)scratch;
    }
}

// ---- What's new: the install's notes, the version match and the once-per-version record
static void wn_reset(void) {
    wn_free(&g_wn);
    wn_earlier_drop();
    g_wn_loaded = false;
    g_wn_due = 0;
}
static bool seen_is(const char *name, const char *want) {   // the record file (written on a thread) says want
    char path[1200];
    snprintf(path, sizeof path, "%s/%s", g_dir, name);
    for (int i = 0; i < 300; i++) {
        uint64_t n = 0;
        char *d = (char *)plat_file_read(path, &n);
        bool ok = d && n == strlen(want) + 1 && !memcmp(d, want, strlen(want)) && d[n - 1] == '\n';
        free(d);
        if (ok) return true;
        plat_sleep_ms(10);
    }
    return false;
}
static void test_whats_new(const char *root) {
    char notes[1200], seen[1200], test_notes[1200];
    g_wn_root = root;
    snprintf(notes, sizeof notes, "%s/whats-new.json", root);
    snprintf(seen, sizeof seen, "%s/whats-new-seen.txt", g_dir);
    snprintf(test_notes, sizeof test_notes, "%s/wn-test.json", root);
    plat_file_mkdir_p(g_dir);
    const char *good =
        "{\"version\":\"0.2.0\",\"highlights\":["
        "{\"title\":\"Faster loads\",\"text\":\"Streaming starts early.\",\"setting\":\"\",\"picture\":\"\"},"
        "{\"title\":\"HDR\",\"text\":\"On every screen.\",\"setting\":\"XCX_HDR\",\"picture\":\"hdr.png\"},"
        "{\"title\":\"\",\"text\":\"no title: left out\"},"
        "{\"title\":\"Bad key\",\"text\":\"x\",\"setting\":\"XCX_hdr\"},"
        "{\"title\":\"Fourth\",\"text\":\"past the three a release may pick\",\"setting\":\"XCX_BLOOM\"}],"
        "\"sections\":[{\"name\":\"Graphics\",\"lines\":[\"Shadows are sharper\",\"Grass bends\"]},"
        "{\"name\":\"Empty\",\"lines\":[]},{\"name\":\"Mods\",\"lines\":[\"Mods can add notices\"]}],"
        "\"contributors\":[\"WarpedEdge\",\"Fainted93\",\"\",7]}";
    write_text(notes, good);
    remove(seen);

    // first start ever on 0.2.0 with notes: due; the window's seen call records it
    wn_reset();
    upd_whats_new_init(false);
    const UpdWhatsNew *wn = upd_whats_new();
    CHECK(wn && !strcmp(wn->version, "0.2.0"));
    CHECK(wn && !wn->notice.title[0] && !wn->also_count);   // notes without the two
    CHECK(wn && wn->highlight_count == 3);
    CHECK(wn && !strcmp(wn->highlight[1].setting, "XCX_HDR"));
    CHECK(wn && wn->highlight[2].setting[0] == 0);   // not a settings key: no Try it
    CHECK(wn && !strcmp(wn->highlight[2].title, "Bad key"));   // the fourth highlight is cut, not the third
    CHECK(wn && wn->people_count == 2 && !strcmp(wn->people[1], "Fainted93"));
    CHECK(wn && wn->notes && !strcmp(wn->notes, "## Graphics\n- Shadows are sharper\n- Grass bends\n\n## Mods\n- Mods can add notices\n"));
    CHECK(upd_whats_new_due());
    snprintf(cfg_wn, sizeof cfg_wn, "0");
    CHECK(!upd_whats_new_due());   // turned off before the title screen
    cfg_wn[0] = 0;
    upd_whats_new_seen();
    CHECK(!upd_whats_new_due());
    CHECK(seen_is("whats-new-seen.txt", "0.2.0"));

    // a notice (its setting is dropped, it has no button), many small items and mods, and nothing else
    {
        char many[8192];
        int k = snprintf(many, sizeof many, "{\"version\":\"0.2.0\",\"notice\":{\"title\":\"Keep it\",\"text\":\"Your folder.\","
                                            "\"setting\":\"XCX_HDR\"},\"also\":[");
        for (int i = 0; i < 60; i++)
            k += snprintf(many + k, sizeof many - k, "%s{\"title\":\"A%d\",\"text\":\"t\",\"setting\":\"XCX_HDR\",\"opens\":\"catalog\"}", i ? "," : "", i);
        // a mod among them goes with the mods, unless they have it; one with no id, no name or a repeated one is left out
        k += snprintf(many + k, sizeof many - k, ",{\"title\":\"Old\",\"text\":\"line\",\"opens\":\"mod:old\"},{\"title\":\"Again\",\"text\":\"x\",\"opens\":\"mod:a\"},"
                                                "{\"title\":\"Last\",\"text\":\"t\"}],\"mods\":[{\"id\":\"a\",\"name\":\"A\",\"tagline\":\"does\",\"author\":\"Me\",\"cover\":\"p/c.jpg\",\"category\":[\"battle\",4,\"classic\",\"visuals\"],"
                                                "\"text\":{\"de\":{\"name\":\"D\",\"tagline\":\"tut\"},\"xx\":7}},{\"id\":\"b\"},{\"name\":\"B\"},7,{\"id\":\"a\",\"name\":\"A2\"}");
        for (int i = 0; i < 40; i++) k += snprintf(many + k, sizeof many - k, ",{\"id\":\"m%d\",\"name\":\"M%d\"}", i, i);
        snprintf(many + k, sizeof many - k, "]}");
        write_text(notes, many);
        wn_reset();
        upd_whats_new_init(false);
        const UpdWhatsNew *w = upd_whats_new();
        CHECK(w && !strcmp(w->notice.title, "Keep it") && !strcmp(w->notice.text, "Your folder.") && !w->notice.setting[0]);
        CHECK(w && w->also_count == 61 && !strcmp(w->also[59].title, "A59") && !strcmp(w->also[60].title, "Last") && !w->also[60].opens[0] && !w->highlight_count);
        CHECK(w && !strcmp(w->also[0].setting, "XCX_HDR") && !strcmp(w->also[0].opens, "catalog"));
        CHECK(w && w->mod_count == 42 && !strcmp(w->mod[0].name, "A") && !strcmp(w->mod[0].author, "Me") && !strcmp(w->mod[0].cover, "p/c.jpg"));
        CHECK(w && w->mod[0].text_count == 1 && !strcmp(w->mod[0].text[0].lang, "de") && !strcmp(w->mod[0].text[0].tagline, "tut"));
        CHECK(w && !strcmp(w->mod[40].id, "m39") && !strcmp(w->mod[41].id, "old") && !strcmp(w->mod[41].name, "Old") && !strcmp(w->mod[41].tagline, "line"));
        CHECK(w && !strcmp(w->mod[0].category[0], "battle") && !strcmp(w->mod[0].category[1], "classic") && !w->mod[1].category[0][0]);
        // what each contributor did goes by the name; one not among the contributors is left out
        write_text(notes, "{\"version\":\"0.2.0\",\"mods\":[{\"id\":\"a\",\"name\":\"A\"}],\"contributors\":[\"Ann\",\"Bob\",\"Cy\",\"Dee\"],"
                          "\"credits\":[{\"name\":\"Bob\",\"text\":\"Water\"},{\"name\":\"Dee\",\"text\":\"Grass\"},{\"name\":\"Cy\",\"github\":\"cy99\"},{\"name\":\"Zed\",\"text\":\"x\"},7]}");
        wn_reset();
        upd_whats_new_init(false);
        w = upd_whats_new();
        CHECK(w && w->people_count == 4 && !w->done[0][0] && !strcmp(w->done[1], "Water") && !w->done[2][0] && !strcmp(w->done[3], "Grass") && !strcmp(w->github[2], "cy99") && !w->github[1][0]);
        write_text(notes, "{\"version\":\"0.2.0\",\"mods\":[{\"id\":\"a\",\"name\":\"A\"}]}");
        wn_reset();
        upd_whats_new_init(false);
        CHECK(upd_whats_new() && upd_whats_new()->mod_count == 1);   // new mods alone are something to show
        write_text(notes, "{\"version\":\"0.2.0\",\"notice\":{\"title\":\"Keep it\",\"text\":\"t\"}}");
        wn_reset();
        upd_whats_new_init(false);
        CHECK(upd_whats_new() && upd_whats_new()->notice.title[0]);   // a notice alone is something to show
        write_text(notes, good);
    }

    // earlier releases' notes: newest first whatever their order in the file; a broken one, a candidate, a repeated one,
    // one with nothing in it and one that isn't older are each left out alone; skipped counts those after the record
    {
        #define WN_ONE(v) "{\"version\":\"" v "\",\"highlights\":[{\"title\":\"T" v "\",\"text\":\"t\"}]}"
        const char *with = "{\"version\":\"0.2.0\",\"highlights\":[{\"title\":\"T\",\"text\":\"t\"}],\"earlier\":["
                           WN_ONE("0.1.8") "," WN_ONE("0.1.10") ",7,{\"version\":3},{\"version\":\"0.1.7\"}," WN_ONE("0.1.10") ","
                           WN_ONE("0.1.9-rc1") "," WN_ONE("0.2.0") "," WN_ONE("0.3.0") "," WN_ONE("0.1.9") "]}";
        const struct { const char *seen; int skipped; } starts[] = {{"0.1.8\n", 2}, {"0.1.10\n", 0}, {"0.1.0\n", 3}, {"0.2.0\n", 0},
                                                                    {"0.4.0\n", 0}, {"what\n", 0}, {NULL, 0}};
        write_text(notes, with);
        for (size_t i = 0; i < sizeof starts / sizeof *starts; i++) {
            if (starts[i].seen) write_text(seen, starts[i].seen);
            else remove(seen);
            wn_reset();
            upd_whats_new_init(false);
            CHECK(upd_whats_new_at(0) == upd_whats_new() && upd_whats_new() && !strcmp(upd_whats_new()->version, "0.2.0"));
            CHECK(upd_whats_new_at(1) && !strcmp(upd_whats_new_at(1)->version, "0.1.10"));
            CHECK(upd_whats_new_at(2) && !strcmp(upd_whats_new_at(2)->version, "0.1.9"));
            CHECK(upd_whats_new_at(3) && !strcmp(upd_whats_new_at(3)->highlight[0].title, "T0.1.8") && !upd_whats_new_at(4));
            CHECK(upd_whats_new_skipped() == starts[i].skipped);
        }
        char many[4096];
        int k = snprintf(many, sizeof many, "{\"version\":\"0.2.0\",\"highlights\":[{\"title\":\"T\",\"text\":\"t\"}],\"earlier\":[");
        for (int i = 1; i <= UPD_WN_EARLIER + 2; i++)   // oldest first: the newest eight stay
            k += snprintf(many + k, sizeof many - k, "%s{\"version\":\"0.1.%d\",\"sections\":[{\"name\":\"A\",\"lines\":[\"x\"]}]}", i > 1 ? "," : "", i);
        snprintf(many + k, sizeof many - k, "]}");
        write_text(notes, many);
        wn_reset();
        upd_whats_new_init(false);
        CHECK(upd_whats_new_at(1) && !strcmp(upd_whats_new_at(1)->version, "0.1.10") && upd_whats_new_at(1)->notes);
        CHECK(upd_whats_new_at(UPD_WN_EARLIER) && !strcmp(upd_whats_new_at(UPD_WN_EARLIER)->version, "0.1.3") && !upd_whats_new_at(UPD_WN_EARLIER + 1));
        // with nothing for the installed version the window doesn't open by itself, but the earlier notes can be read
        write_text(notes, "{\"version\":\"0.2.0\",\"earlier\":[" WN_ONE("0.1.9") "]}");
        remove(seen);
        wn_reset();
        upd_whats_new_init(false);
        CHECK(!upd_whats_new() && !upd_whats_new_due() && seen_is("whats-new-seen.txt", "0.2.0"));
        CHECK(upd_whats_new_at(0) && !strcmp(upd_whats_new_at(0)->version, "0.1.9") && !upd_whats_new_at(1) && !upd_whats_new_at(-1));
        // a file of another version is left alone whole
        write_text(notes, "{\"version\":\"0.1.99\",\"earlier\":[" WN_ONE("0.1.9") "]}");
        wn_reset();
        upd_whats_new_init(false);
        CHECK(!upd_whats_new() && !upd_whats_new_at(0));
        write_text(notes, good);
        write_text(seen, "0.2.0\n");
    }

    // the next start of the same version: not due
    wn_reset();
    upd_whats_new_init(false);
    CHECK(upd_whats_new() && !upd_whats_new_due());

    // an update from 0.1.23: due again
    write_text(seen, "0.1.23\n");
    wn_reset();
    upd_whats_new_init(false);
    CHECK(upd_whats_new_due());

    // What's new off at start: not due, and the version is remembered, so turning it on later shows nothing old
    snprintf(cfg_wn, sizeof cfg_wn, "0");
    write_text(seen, "0.1.23\n");
    wn_reset();
    upd_whats_new_init(false);
    CHECK(!upd_whats_new_due() && seen_is("whats-new-seen.txt", "0.2.0"));
    cfg_wn[0] = 0;

    // notes left from another version: not shown, the version remembered
    write_text(notes, "{\"version\":\"0.1.9\",\"highlights\":[],\"sections\":[],\"contributors\":[]}");
    write_text(seen, "0.1.9\n");
    wn_reset();
    upd_whats_new_init(false);
    CHECK(!upd_whats_new() && !upd_whats_new_due() && seen_is("whats-new-seen.txt", "0.2.0"));

    // broken or missing notes: nothing
    write_text(notes, "{\"version\":");
    write_text(seen, "0.1.9\n");
    wn_reset();
    upd_whats_new_init(false);
    CHECK(!upd_whats_new() && !upd_whats_new_due());
    remove(notes);
    wn_reset();
    upd_whats_new_init(false);
    CHECK(!upd_whats_new());

    // a test's notes file: read whatever version it names, recorded in its own file
    write_text(test_notes, "{\"version\":\"9.9.9\",\"highlights\":[{\"title\":\"T\",\"text\":\"t\"}]}");
    write_text(seen, "0.1.9\n");
    setenv("XCX_WHATS_NEW_TEST", test_notes, 1);
    wn_reset();
    upd_whats_new_init(false);
    CHECK(upd_whats_new() && !strcmp(upd_whats_new()->version, "9.9.9") && upd_whats_new()->notes == NULL);
    CHECK(upd_whats_new_due());
    upd_whats_new_seen();
    CHECK(seen_is("whats-new-seen-test.txt", "0.2.0"));
    CHECK(seen_is("whats-new-seen.txt", "0.1.9"));   // the player's record is untouched
    unsetenv("XCX_WHATS_NEW_TEST");

    // limits: no highlights and one contributor; 65 contributors keep 64; a name past its field is cut, not dropped;
    // a version too long is no version; a record with CRLF reads as its version
    write_text(notes, "{\"version\":\"0.2.0\",\"highlights\":[],\"sections\":[{\"name\":\"Mods\",\"lines\":[\"x\"]}],"
                      "\"contributors\":[\"Solo\"]}");
    write_text(seen, "0.2.0\r\n");
    wn_reset();
    upd_whats_new_init(false);
    CHECK(upd_whats_new() && upd_whats_new()->highlight_count == 0 && upd_whats_new()->people_count == 1);
    CHECK(!upd_whats_new_due());   // "0.2.0\r\n" is this version
    {
        char big[4096];
        int k = snprintf(big, sizeof big, "{\"version\":\"0.2.0\",\"highlights\":[{\"title\":\"T\",\"text\":"
                         "\"Set `coop_addon = 1` in **xcx.ini**, see [the docs](https://x.test/a)\"}],\"contributors\":[");
        for (int i = 0; i < 65; i++)
            k += snprintf(big + k, sizeof big - k, "%s\"%s%d\"", i ? "," : "", i ? "P" : "AVeryLongDisplayNameWithAHandle(someone-long)", i);
        snprintf(big + k, sizeof big - k, "]}");
        write_text(notes, big);
        wn_reset();
        upd_whats_new_init(false);
        const UpdWhatsNew *w = upd_whats_new();
        CHECK(w && w->people_count == UPD_WN_PEOPLE);
        CHECK(w && strlen(w->people[0]) == sizeof w->people[0] - 1 && !strncmp(w->people[0], "AVeryLong", 9));
        CHECK(w && !strcmp(w->people[UPD_WN_PEOPLE - 1], "P63"));
        CHECK(w && !strcmp(w->highlight[0].text, "Set `coop_addon = 1` in **xcx.ini**, see [the docs](https://x.test/a)"));   // kept as written: the window draws it plain
    }
    write_text(notes, "{\"version\":\"0.2.0-a-very-long-suffix-past-32-chars\"}");
    wn_reset();
    upd_whats_new_init(false);
    CHECK(!upd_whats_new());
    // notes with no highlights and no changes (a release of Internal changes only): nothing to show, the version recorded
    write_text(notes, "{\"version\":\"0.2.0\",\"highlights\":[],\"sections\":[],\"contributors\":[\"A\"]}");
    write_text(seen, "0.1.9\n");
    wn_reset();
    upd_whats_new_init(false);
    CHECK(!upd_whats_new() && !upd_whats_new_due() && seen_is("whats-new-seen.txt", "0.2.0"));

    // a driven start (--seconds, an input script, a test key): not due and the player's record untouched
    write_text(notes, "{\"version\":\"0.2.0\",\"highlights\":[{\"title\":\"T\",\"text\":\"t\"}]}");
    write_text(seen, "0.1.9\n");
    wn_reset();
    upd_whats_new_init(true);
    CHECK(!upd_whats_new_due());
    plat_sleep_ms(50);
    CHECK(seen_is("whats-new-seen.txt", "0.1.9"));

    // a switch to a built release swaps whats-new.json with the build (installer/update.py) and leaves update/ alone:
    // the new version's notes show once, and so do the old one's after Go back
    static const char *const swaps[][2] = {{"0.2.0", "0.2.1"}, {"0.2.1", "0.2.0"}};
    for (size_t i = 0; i < sizeof swaps / sizeof *swaps; i++) {
        char text[120], line[16];
        snprintf(text, sizeof text, "{\"version\":\"%s\",\"highlights\":[{\"title\":\"T\",\"text\":\"t\"}]}", swaps[i][1]);
        write_text(notes, text);
        snprintf(line, sizeof line, "%s\n", swaps[i][0]);
        write_text(seen, line);
        upd_installed_override = swaps[i][1];
        wn_reset();
        upd_whats_new_init(false);
        CHECK(upd_whats_new() && !strcmp(upd_whats_new()->version, swaps[i][1]) && upd_whats_new_due());
        upd_whats_new_seen();
        CHECK(seen_is("whats-new-seen.txt", swaps[i][1]));
        wn_reset();
        upd_whats_new_init(false);
        CHECK(upd_whats_new() && !upd_whats_new_due());   // the next start is quiet
    }

    // a release candidate is a version of its own: 0.3.0's notes never show on 0.3.0-rc1 or the other way round,
    // and the final release after its candidate is a first start again
    upd_installed_override = "0.3.0-rc1+abc1234";
    write_text(notes, "{\"version\":\"0.3.0\",\"highlights\":[{\"title\":\"T\",\"text\":\"t\"}]}");
    write_text(seen, "0.2.0\n");
    wn_reset();
    upd_whats_new_init(false);
    CHECK(!upd_whats_new() && !upd_whats_new_due() && seen_is("whats-new-seen.txt", "0.3.0-rc1"));
    write_text(notes, "{\"version\":\"0.3.0-rc1\",\"highlights\":[{\"title\":\"T\",\"text\":\"t\"}]}");
    write_text(seen, "0.2.0\n");
    wn_reset();
    upd_whats_new_init(false);
    CHECK(upd_whats_new() && upd_whats_new_due());
    upd_whats_new_seen();
    CHECK(seen_is("whats-new-seen.txt", "0.3.0-rc1"));
    upd_installed_override = "0.3.0+def5678";
    wn_reset();
    upd_whats_new_init(false);
    CHECK(!upd_whats_new() && !upd_whats_new_due());   // the candidate's notes on the final release
    write_text(notes, "{\"version\":\"0.3.0\",\"highlights\":[{\"title\":\"T\",\"text\":\"t\"}]}");
    write_text(seen, "0.3.0-rc1\n");
    wn_reset();
    upd_whats_new_init(false);
    CHECK(upd_whats_new() && upd_whats_new_due());
    upd_installed_override = NULL;

    wn_reset();
    g_wn_root = NULL;
}

int main(int argc, char **argv) {
    if (argc < 3) { printf("usage: update_check_check <feed folder> <scratch folder>\n"); return 2; }
    char feed[1100]; snprintf(feed, sizeof feed, "%s/feed.json", argv[1]);
    snprintf(g_dir, sizeof g_dir, "%s/update", argv[2]);
    upd_clock = clock_fn;
    unsetenv("RECOMPLAUNCHER");
    set_feed(NULL);

    test_versions(); test_candidates();
    test_json();
    test_filtering_and_fields(argv[1]);

    // The launcher: no state, no thread, no network, no files.
    setenv("RECOMPLAUNCHER", "1", 1);
    g_launcher = -1;
    upd_init(); upd_title_screen(); upd_check_now(); upd_skip("v0.3.0");
    CHECK(upd_status().state == UPD_LAUNCHER);
    CHECK(fetch_calls == 0 && !plat_dir_exists(g_dir));
    unsetenv("RECOMPLAUNCHER");
    g_launcher = -1;

    // Setting off.
    snprintf(cfg_check, sizeof cfg_check, "off");
    cfg_ver++;
    upd_title_screen();
    CHECK(upd_status().state == UPD_OFF && fetch_calls == 0);
    snprintf(cfg_check, sizeof cfg_check, "Off");                 // the word in any case
    cfg_ver++;
    CHECK(upd_status().state == UPD_OFF);
    snprintf(cfg_check, sizeof cfg_check, "0");                   // any other word is Daily, as the docs say
    cfg_ver++;
    CHECK(upd_status().state != UPD_OFF);
    cfg_check[0] = 0;
    cfg_ver++;
    CHECK(upd_status().state != UPD_OFF);

    // Before any check: idle, nothing on disk.
    new_session();
    CHECK(upd_status().state == UPD_IDLE && upd_status().newer == NULL);

    // A check through the real feed address (the stub plays GitHub): daily due logic.
    snprintf(fetch_src, sizeof fetch_src, "%s", feed);
    upd_title_screen();
    wait_done();
    CHECK(fetch_calls == 1 && !strcmp(fetch_url, UPD_FEED_URL));
    UpdStatus st = upd_status();
    CHECK(st.state == UPD_AVAILABLE && st.count == 2 && st.checked_at == fake_now);
    if (st.count == 2) {
        CHECK(!strcmp(st.newer[0].tag, "v0.3.0") && !strcmp(st.newer[1].tag, "v0.2.1"));
        CHECK(st.newer[0].critical && st.newer[0].assets && st.newer[0].asset_count == 2);
        CHECK(st.newer[0].notes && strstr(st.newer[0].notes, "A thing"));
    }
    CHECK(plat_dir_exists(g_dir));
    {   // the temp download is gone, the state file is there
        char p[1100]; path_of(p, sizeof p, "feed.tmp"); CHECK(!plat_file_exists(p));
        path_of(p, sizeof p, "state.json"); CHECK(plat_file_exists(p));
    }
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == 1);                                  // not due again the same day
    fake_now += 3600 * 23;
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == 1);
    fake_now += 3600 * 2;
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == 2);                                  // over a day
    fake_now += UPD_CHECK_NOW_GAP;                            // Check now waits a minute after the last check
    upd_check_now(); wait_done();
    CHECK(fetch_calls == 3);                                  // asked: checks even though not due

    // A new session reads the state file: the answer is there without any network.
    new_session();
    st = upd_status();
    CHECK(st.state == UPD_AVAILABLE && st.count == 2 && fetch_calls == 3);
    CHECK(st.newer && st.newer[0].notes && strstr(st.newer[0].notes, "A thing") && st.newer[0].critical);
    CHECK(st.newer && !strcmp(st.newer[0].assets[0].sha256, "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789"));
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == 3);                                  // still the same day

    // Off costs nothing at start-up: upd_init leaves the state file unread. Turned on in the session, the file is read
    // by a thread of its own (upd_status runs on the render thread), and the saved answer shows once it is done.
    snprintf(cfg_check, sizeof cfg_check, "off");
    cfg_ver++;
    new_session();
    plat_mutex_lock(&g_mu);
    bool touched = g_loaded || g_loading || g_rel.n;
    plat_mutex_unlock(&g_mu);
    CHECK(!touched && upd_status().state == UPD_OFF);
    cfg_check[0] = 0;
    cfg_ver++;
    upd_status();
    CHECK(wait_loaded());
    st = upd_status();
    CHECK(st.state == UPD_AVAILABLE && st.count == 2 && fetch_calls == 3);

    // Skip: that release and older stay quiet, a newer one shows again; survives a restart.
    upd_skip("v0.2.1");
    CHECK(upd_is_skipped("v0.2.1") && upd_is_skipped("v0.2.0") && !upd_is_skipped("v0.3.0"));
    st = upd_status();
    CHECK(st.state == UPD_AVAILABLE && st.count == 2);        // 0.3.0 is not skipped
    upd_skip("v0.3.0");
    st = upd_status();
    CHECK(st.state == UPD_CURRENT && st.count == 0 && st.newer == NULL);
    upd_skip("v0.1.0");                                       // an older skip never lowers it
    CHECK(upd_is_skipped("v0.3.0"));
    new_session();
    CHECK(upd_is_skipped("v0.3.0") && upd_status().state == UPD_CURRENT);
    // a newer release than the skipped one shows again
    plat_mutex_lock(&g_mu); copy_str(g_skipped[0], sizeof g_skipped[0], "v0.2.5"); g_gen++; plat_mutex_unlock(&g_mu);
    CHECK(upd_status().state == UPD_AVAILABLE);
    plat_mutex_lock(&g_mu); g_skipped[0][0] = 0; g_gen++; g_dirty = true; plat_mutex_unlock(&g_mu); state_flush();

    // The title card: once per version, a newer tag is due again, kept in the state file.
    CHECK(upd_card_due("v0.3.0"));
    upd_card_shown("v0.3.0");
    CHECK(!upd_card_due("v0.3.0") && !upd_card_due("v0.2.1") && upd_card_due("v0.3.1"));
    new_session();
    CHECK(!upd_card_due("v0.3.0") && upd_card_due("v0.3.1"));

    // The test feed: a local file, checked at every title screen; the download is not used. Its state lives in
    // state-test.json: the player's state.json (here with the card for v0.3.0 shown) is neither read nor written.
    char real_state[1100], test_state[1100];
    path_of(real_state, sizeof real_state, "state.json");
    path_of(test_state, sizeof test_state, "state-test.json");
    uint8_t *real_before = read_all(real_state);
    CHECK(real_before && strstr((char *)real_before, "\"card_shown\":\"v0.3.0\""));
    set_feed(feed);
    new_session();
    CHECK(upd_card_due("v0.3.0"));                            // the real file's card is not read
    int before = fetch_calls;
    upd_title_screen(); wait_done();
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == before && upd_status().state == UPD_AVAILABLE);
    upd_card_shown("v0.3.0");
    upd_skip("v0.2.1");
    wait_writer();
    {   // two checks happened: the clock did not move, so only a feed override could have allowed the second
        uint8_t *d = read_all(test_state);
        CHECK(d && strstr((char *)d, "\"last_check\":") && strstr((char *)d, "v0.3.0") && !strstr((char *)d, "v0.9.0"));
        CHECK(d && strstr((char *)d, "\"skipped\":\"v0.2.1\""));
        free(d);
        uint8_t *after = read_all(real_state);
        CHECK(after && real_before && !strcmp((char *)after, (char *)real_before));
        free(after);
    }
    free(real_before);
    // an https feed override goes through mod_fetch with that URL
    set_feed("https://example.test/feed.json");
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == before + 1 && !strcmp(fetch_url, "https://example.test/feed.json"));
    set_feed(NULL);
    new_session();                                            // the player's state again
    CHECK(!upd_card_due("v0.3.0") && !upd_is_skipped("v0.2.1"));

    // Failures: the answer is FAILED with a reason, the last good list stays, and the title screen waits before it retries.
    fake_now += 3 * 86400;
    fetch_fail = 1;
    int c0 = fetch_calls;
    upd_title_screen(); wait_done();
    st = upd_status();
    CHECK(st.failed && st.error[0] && fetch_calls == c0 + 1 && st.fail == UPD_FAIL_OFFLINE);
    CHECK(st.state == UPD_AVAILABLE && st.count == 2);        // the known list still shows (offline plate)
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == c0 + 1);
    fake_now += 3601;
    fetch_fail = 0;
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == c0 + 2 && upd_status().state == UPD_AVAILABLE && !upd_status().failed);

    // Garbage in the feed and in the state file.
    char junk[1100]; snprintf(junk, sizeof junk, "%s/junk.json", argv[2]);
    plat_file_write(junk, "{\"not\":\"a list\"}", 16);
    set_feed(junk);
    fake_now += UPD_CHECK_NOW_GAP;
    upd_check_now(); wait_done();
    CHECK(upd_status().failed && upd_status().fail == UPD_FAIL_BAD_LIST);
    set_feed(NULL);
    {
        char p[1100]; path_of(p, sizeof p, "state.json");
        wait_writer();
        plat_file_write(p, "{oops", 5);
        new_session();
        CHECK(upd_status().state == UPD_IDLE);
    }

    // A build without a version number ("unknown") cannot compare: no plate, whatever the list says.
    set_feed(feed);                                           // through the next part: its new session reads state-test.json
    new_session();
    upd_check_now(); wait_done();
    CHECK(upd_status().state == UPD_AVAILABLE);
    upd_installed_override = "unknown";
    plat_mutex_lock(&g_mu); g_gen++; plat_mutex_unlock(&g_mu);
    CHECK(upd_status().state == UPD_CURRENT && upd_status().count == 0);

    // A check running or failing does not hide what is already known: the saved list shows at once.
    new_session();
    st = upd_status();
    CHECK(st.state == UPD_AVAILABLE);
    plat_mutex_lock(&g_mu); g_checking = true; g_gen++; plat_mutex_unlock(&g_mu);
    st = upd_status();
    CHECK(st.checking && st.state == UPD_AVAILABLE && st.count == 2);
    plat_mutex_lock(&g_mu); g_checking = false; g_gen++; plat_mutex_unlock(&g_mu);
    set_feed(NULL);

    // The same answer comes from the cache until something changes.
    UpdStatus s1 = upd_status(), s2 = upd_status();
    CHECK(s1.newer == s2.newer && s1.state == s2.state);

    // Release lists of other shapes, each through the test feed.
    {
        char lp[1100];
        snprintf(lp, sizeof lp, "%s/list.json", argv[2]);
        wait_writer();
        plat_file_delete(test_state);                         // no skip left from the test feed's part above
        // empty: a good answer with nothing in it
        write_text(lp, "[]");
        st = check_list(lp);
        CHECK(!st.failed && st.state == UPD_CURRENT && st.count == 0 && !st.newer && !st.critical);
        // exactly one release newer than 0.2.0
        Buf b = {0};
        b_str(&b, "[");
        rel_json(&b, "v0.2.1", "One fix.", true);
        rel_json(&b, "v0.2.0", "", false);
        b_str(&b, "]");
        write_text(lp, b.p);
        free(b.p);
        st = check_list(lp);
        CHECK(st.state == UPD_AVAILABLE && st.count == 1 && st.newer && !strcmp(st.newer[0].tag, "v0.2.1") && !st.critical);
        uint32_t gen1 = st.list_gen;
        // the critical marker on an older newer release marks the whole update, and says which release it is
        b = (Buf){0};
        b_str(&b, "[");
        rel_json(&b, "v0.3.0", "Features.", true);
        rel_json(&b, "v0.2.1", "<!-- xcx: critical -->Save fix.", false);
        rel_json(&b, "v0.1.0", "<!-- xcx: critical -->Older than ours.", false);
        b_str(&b, "]");
        write_text(lp, b.p);
        free(b.p);
        st = check_list(lp);
        CHECK(st.state == UPD_AVAILABLE && st.count == 2 && !st.newer[0].critical);
        CHECK(st.critical == &st.newer[1] && !strcmp(st.critical->tag, "v0.2.1"));
        CHECK(st.list_gen != gen1);                           // a new list: the notes are laid out again
        // what is below the window's end marker stays out of the window; a critical marker down there still counts
        b = (Buf){0};
        b_str(&b, "[");
        rel_json(&b, "v0.2.1", "Save fix.\\n\\n<!-- xcx: window end -->\\nFaster checks.<!-- xcx: critical -->", true);
        b_str(&b, "]");
        write_text(lp, b.p);
        free(b.p);
        st = check_list(lp);
        CHECK(st.count == 1 && st.newer && st.newer[0].notes && !strcmp(st.newer[0].notes, "Save fix."));
        CHECK(st.critical == &st.newer[0]);
        new_session();                                        // the same from the state file, which keeps the whole body
        st = upd_status();
        CHECK(st.count == 1 && st.newer && st.newer[0].notes && !strcmp(st.newer[0].notes, "Save fix."));
        CHECK(st.newer && st.critical == &st.newer[0]);
        // GitHub's line ends, and a marker in each of several releases: each one's notes end at its own
        b = (Buf){0};
        b_str(&b, "[");
        rel_json(&b, "v0.2.3", "Three.\\r\\n\\r\\n<!-- xcx: window end -->\\r\\nCI", true);
        rel_json(&b, "v0.2.2", "<!-- xcx: window end -->CI", false);
        rel_json(&b, "v0.2.1", "One.<!-- xcx: window end -->CI<!-- xcx: window end -->", false);
        b_str(&b, "]");
        write_text(lp, b.p);
        free(b.p);
        st = check_list(lp);
        CHECK(st.count == 3 && st.newer && st.newer[0].notes && !strcmp(st.newer[0].notes, "Three."));
        CHECK(st.count == 3 && !st.newer[1].notes && st.newer[2].notes && !strcmp(st.newer[2].notes, "One."));
        // more than UPD_KEEP stable releases: the newest 30 are kept
        b = (Buf){0};
        b_str(&b, "[");
        for (int i = 0; i < 35; i++) { char t[24]; snprintf(t, sizeof t, "v1.%d.0", i); rel_json(&b, t, "", i == 0); }
        b_str(&b, "]");
        write_text(lp, b.p);
        free(b.p);
        st = check_list(lp);
        CHECK(st.state == UPD_AVAILABLE && st.count == UPD_KEEP);
        CHECK(st.count == UPD_KEEP && !strcmp(st.newer[0].tag, "v1.34.0") && !strcmp(st.newer[UPD_KEEP - 1].tag, "v1.5.0"));
        // a tag whose version would not fit UpdRelease.version is dropped (tag and version never disagree)
        b = (Buf){0};
        b_str(&b, "[");
        rel_json(&b, "v100000000.100000000.100000000.100", "", true);   // the version is 33 characters
        rel_json(&b, "v100000000.100000000.100000000.10", "", false);   // 32: one too many for the buffer
        rel_json(&b, "v100000000.100000000.100000000.1", "", false);    // 31: fits
        b_str(&b, "]");
        write_text(lp, b.p);
        free(b.p);
        st = check_list(lp);
        CHECK(st.count == 1 && !strcmp(st.newer[0].version, "100000000.100000000.100000000.1"));
        set_feed(NULL);
    }

    // A release title with control characters: one line (a line break would spill below the card).
    {
        const char *t = "{\"tag_name\":\"v0.4.0\",\"name\":\"Two\\nlines\\tand a tab\",\"body\":\"\","
                        "\"assets\":[{\"name\":\"a\",\"browser_download_url\":\"https://x.test/a\",\"size\":-5},"
                        "{\"name\":\"b\",\"browser_download_url\":\"https://x.test/b\",\"size\":1e300},"
                        "{\"name\":\"c\",\"browser_download_url\":\"https://x.test/c\",\"size\":18446744073709551615},"
                        "{\"name\":\"d\",\"browser_download_url\":\"https://x.test/d\",\"size\":2.0e3}]}";
        JNode *j = j_parse(t, strlen(t));
        UpdRelease r;
        CHECK(j && rel_from_json(j, &r));
        CHECK(!strcmp(r.name, "Two lines and a tab"));
        // sizes that are negative, not representable or past the state file's signed field count as unknown
        CHECK(r.asset_count == 4 && r.assets[0].size == 0 && r.assets[1].size == 0 && r.assets[2].size == 0);
        CHECK(r.asset_count == 4 && r.assets[3].size == 2000);
        rel_free(&r);
        j_free(j);
    }

    // Text cut to a buffer ends at a character boundary, never inside a UTF-8 sequence.
    {
        char out[8];
        copy_str(out, 4, "a\xC3\xA9\xC3\xA9");   // "aéé": 3 bytes fit, "aé" is whole
        CHECK(!strcmp(out, "a\xC3\xA9"));
        copy_str(out, 3, "a\xC3\xA9\xC3\xA9");   // 2 bytes fit: the é would be cut, so "a"
        CHECK(!strcmp(out, "a"));
        copy_str(out, 5, "\xF0\x9F\x98\x80x");   // the 4-byte emoji fits exactly
        CHECK(!strcmp(out, "\xF0\x9F\x98\x80"));
        copy_str(out, 4, "\xF0\x9F\x98\x80x");
        CHECK(!out[0]);
    }

    // Out of memory while the state file's text is built: no text, so no cut-off file is written.
    {
        plat_mutex_lock(&g_mu);
        g_fail_realloc = 1;
        size_t n = 0;
        char *t = state_serialize(&n);
        g_fail_realloc = 0;
        char *ok = state_serialize(&n);
        plat_mutex_unlock(&g_mu);
        CHECK(!t && ok && n > 0);
        free(t);
        free(ok);
    }

    // A damaged state file: a last_check that is not finite, negative or absurd counts as never (a check is due),
    // and a last_check whose list does not parse is not taken.
    {
        const char *rel = "[{\"tag_name\":\"v0.3.0\",\"name\":\"x\",\"body\":\"b\",\"assets\":[]}]";
        const char *times[] = {"1e999", "-5", "1e300", "253402300800"};
        for (size_t i = 0; i < sizeof times / sizeof *times; i++) {
            char t[256];
            snprintf(t, sizeof t, "{\"last_check\":%s,\"skipped\":\"\",\"card_shown\":\"\",\"releases\":%s}", times[i], rel);
            write_text(real_state, t);
            new_session();
            plat_mutex_lock(&g_mu);
            int64_t c = g_checked_at;
            int n = g_rel.n;
            plat_mutex_unlock(&g_mu);
            CHECK(c == 0 && n == 1);
        }
        char t[256];
        snprintf(t, sizeof t, "{\"last_check\":%lld,\"skipped\":\"\",\"card_shown\":\"\",\"releases\":\"no list\"}",
                 (long long)fake_now);
        write_text(real_state, t);
        new_session();
        plat_mutex_lock(&g_mu);
        int64_t c = g_checked_at;
        plat_mutex_unlock(&g_mu);
        CHECK(c == 0 && upd_status().state == UPD_IDLE);
        snprintf(t, sizeof t, "{\"last_check\":%lld,\"skipped\":\"\",\"card_shown\":\"\",\"releases\":%s}", (long long)fake_now, rel);
        write_text(real_state, t);
        new_session();
        CHECK(upd_status().state == UPD_AVAILABLE && upd_status().checked_at == fake_now);
    }

    // A real-size feed: 30 releases with long bodies and several assets each. The reader's allocations stay near the
    // size of the text (a buffer per string sized to the rest of the input would ask for gigabytes).
    {
        Buf big = {0};
        b_str(&big, "[");
        for (int i = 0; i < 30; i++) {
            char head[256];
            snprintf(head, sizeof head, "%s{\"tag_name\":\"v1.%d.0\",\"name\":\"Release %d\",\"draft\":false,\"prerelease\":false,"
                     "\"published_at\":\"2026-12-01T00:00:00Z\",\"body\":\"", i ? "," : "", i, i);
            b_str(&big, head);
            for (int k = 0; k < 400; k++) b_str(&big, "- A line of release notes with some words in it \\u00e9 and \\\"quotes\\\".\\n");
            b_str(&big, "\",\"assets\":[");
            for (int k = 0; k < 6; k++) {
                char as[400];
                snprintf(as, sizeof as, "%s{\"name\":\"asset-%d.zip\",\"size\":12345,\"browser_download_url\":\"https://example.test/a%d/%d.zip\","
                         "\"digest\":\"sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\",\"uploader\":{\"login\":\"x\",\"id\":1}}",
                         k ? "," : "", k, i, k);
                b_str(&big, as);
            }
            b_str(&big, "]}");
        }
        b_str(&big, "]");
        g_alloc_bytes = 0;
        JNode *r = j_parse(big.p, big.n);
        size_t used = g_alloc_bytes;
        CHECK(r && r->type == J_ARR && r->n == 30);
        CHECK(used < big.n * 4);
        printf("big feed: %zu bytes of text, %zu bytes requested\n", big.n, used);
        RelList l;
        CHECK(list_from_json(r, &l) && l.n == 30 && l.v[0].asset_count == 6);
        list_free(&l);
        j_free(r);
        free(big.p);
    }

    // A candidate's list and its skips through the state file; the next version reads the list a candidate wrote.
    {
        const char *rc = "[{\"tag_name\":\"test-0.3.0-rc2\",\"prerelease\":true},"
                         "{\"tag_name\":\"v0.2.1\",\"prerelease\":false}]";
        char list[1100];
        snprintf(list, sizeof list, "%s/candidates.json", argv[2]);
        write_text(list, rc);
        set_feed(list);
        start_session("0.3.0-rc1+973c626");
        upd_check_now(); wait_done();
        for (int i = 0; i < 2; i++) {                         // as checked, then as read back from the file
            st = upd_status();
            CHECK(st.state == UPD_AVAILABLE && st.count == 1 && st.newer && !strcmp(st.newer->tag, "test-0.3.0-rc2"));
            start_session("0.3.0-rc1+973c626");
        }
        static const char *const others[] = {"0.3.0-rc2+def5678", "0.3.0", "0.2.1"};
        for (int i = 0; i < 3; i++) {
            start_session(others[i]);
            CHECK(upd_status().state == UPD_CURRENT && upd_status().count == 0);
        }
        start_session("0.3.0-rc1+973c626");
        upd_skip("test-0.3.0-rc2");
        start_session("0.3.0-rc1+973c626");
        CHECK(upd_is_skipped("test-0.3.0-rc2") && !upd_is_skipped("test-0.3.0-rc3") && !upd_is_skipped("v0.3.0"));
        CHECK(upd_status().state == UPD_CURRENT);
        set_feed(NULL);
        new_session();
    }

    // Offer test builds on a release: it acts at once on the list already read, and a skipped or shown candidate never
    // quiets the release under it, nor the other way round.
    {
        char list[1100];
        snprintf(list, sizeof list, "%s/test-builds.json", argv[2]);
        write_text(list, "[{\"tag_name\":\"test-0.4.0-rc1\",\"prerelease\":true,\"body\":\"rc\"},"
                         "{\"tag_name\":\"v0.3.1\",\"prerelease\":false,\"body\":\"fix\"}]");
        set_feed(list);
        char state[1200];
        path_of(state, sizeof state, "state-test.json");
        plat_file_delete(state);
        start_session("0.3.0");
        upd_check_now(); wait_done();
        st = upd_status();
        CHECK(st.state == UPD_AVAILABLE && st.count == 1 && !strcmp(st.newer->tag, "v0.3.1"));
        const uint32_t off_gen = st.list_gen;
        const int calls = fetch_calls;
        snprintf(cfg_tests, sizeof cfg_tests, "1"); cfg_ver++;
        st = upd_status();
        CHECK(st.state == UPD_AVAILABLE && st.count == 2 && !strcmp(st.newer[0].tag, "test-0.4.0-rc1") && !strcmp(st.newer[1].tag, "v0.3.1"));
        CHECK(st.count == 2 && !strcmp(st.newer[0].notes, "rc") && !strcmp(st.newer[1].notes, "fix"));
        CHECK(st.list_gen != off_gen && fetch_calls == calls);
        upd_card_shown("test-0.4.0-rc1");
        CHECK(!upd_card_due("test-0.4.0-rc1") && upd_card_due("v0.3.1") && upd_card_due("test-0.4.0-rc2"));
        upd_skip("test-0.4.0-rc1");
        for (int i = 0; i < 2; i++) {                         // at once, then as read back from the file
            st = upd_status();
            CHECK(st.state == UPD_AVAILABLE && st.count == 1 && !strcmp(st.newer->tag, "v0.3.1") && !st.skipped[0]);
            CHECK(upd_is_skipped("test-0.4.0-rc1") && !upd_is_skipped("v0.3.1") && !upd_is_skipped("v0.4.0"));
            CHECK(!upd_card_due("test-0.4.0-rc1") && upd_card_due("v0.3.1"));
            start_session("0.3.0");
        }
        // the title card: the candidate's takes the release under it along; a release that comes out later has its own
        wait_writer();
        plat_file_delete(state);
        write_text(list, "[{\"tag_name\":\"test-0.4.0-rc1\",\"prerelease\":true},{\"tag_name\":\"v0.3.1\",\"prerelease\":false}]");
        start_session("0.3.0");
        upd_check_now(); wait_done();
        st = upd_status();
        const UpdRelease *card = upd_card_take(&st);
        CHECK(card && !strcmp(card->tag, "test-0.4.0-rc1") && !upd_card_take(&st));
        write_text(list, "[{\"tag_name\":\"test-0.4.0-rc1\",\"prerelease\":true},{\"tag_name\":\"v0.3.2\",\"prerelease\":false},"
                         "{\"tag_name\":\"v0.3.1\",\"prerelease\":false}]");
        start_session("0.3.0");
        upd_check_now(); wait_done();
        st = upd_status();
        card = upd_card_take(&st);
        CHECK(st.count == 3 && !strcmp(st.newer->tag, "test-0.4.0-rc1") && card && !strcmp(card->tag, "v0.3.2") && !upd_card_take(&st));
        upd_skip("test-0.4.0-rc1");
        upd_skip("v0.3.2");
        g_card[0][0] = 0;                                     // a skipped release has no card under a later candidate
        write_text(list, "[{\"tag_name\":\"test-0.4.0-rc2\",\"prerelease\":true},{\"tag_name\":\"v0.3.2\",\"prerelease\":false}]");
        fake_now += UPD_CHECK_NOW_GAP;
        CHECK(upd_check_now()); wait_done();
        upd_card_shown("test-0.4.0-rc2");
        st = upd_status();
        CHECK(st.count == 2 && upd_card_due("v0.3.2") && !upd_card_take(&st));
        upd_skip("test-0.4.0-rc2");
        CHECK(upd_skip_covers("v0.3.2", "0.3.1") && upd_skip_covers("v0.4.0", "0.4.0-rc1") && !upd_skip_covers("test-0.4.0-rc1", "0.3.1"));
        st = upd_status();
        CHECK(st.state == UPD_CURRENT && !strcmp(st.skipped, "0.4.0-rc2"));
        cfg_tests[0] = 0; cfg_ver++;
        st = upd_status();
        CHECK(st.state == UPD_CURRENT && !strcmp(st.skipped, "0.3.2"));   // off: the candidate is not even named
        set_feed(NULL);
        new_session();
    }

    test_outcomes(feed, argv[2]);
    test_whats_new(argv[2]);

    if (fails) { printf("%d of %d checks failed\n", fails, checks); return 1; }
    printf("ok %d checks\n", checks);
    return 0;
}
