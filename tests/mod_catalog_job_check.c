// The library's jobs in a player's words (runtime/mod_catalog_job.c), on rows and a library status of its own, for
// tests/mod_catalog_job_test.py. Texts are their id's place in their block and their arguments, so a check names what
// was said, not how. Prints "ok" and returns 0, or names the checks that failed and returns 1.
#include <stdio.h>
#include <string.h>

#include "mod_catalog_job.c"

static CatRow rows[4];
static ModLibStatus lib;
static const char *lang = "ru";
static char asked[80];

int cat_count(void) { return 4; }
const CatRow *cat_row(int i) { return i >= 0 && i < 4 ? &rows[i] : NULL; }
int cat_find(const char *id) {
    for (int i = 0; i < 4; i++)
        if (rows[i].id[0] && !strcmp(rows[i].id, id)) return i;
    return -1;
}
int cat_mod_name(const char *id, char *out, size_t cap) {
    const int i = cat_find(id);
    snprintf(out, cap, "%s", i < 0 ? "" : rows[i].name);
    return i >= 0;
}
const char *cat_source_name(int source) { return source == CAT_SRC_NEXUS ? "Nexus Mods" : "GameBanana"; }
int cat_version_matches(const char *version, const char *range) { return !strcmp(range, version); }
void modlib_status(ModLibStatus *s) { *s = lib; }
void modlib_install(const char *id) { snprintf(asked, sizeof asked, "install %s", id); }
void modlib_remove(const char *id) { snprintf(asked, sizeof asked, "remove %s", id); }
static const char *damaged;
static int left_why = MOD_JOURNAL_DAMAGED;
int mod_journal_damaged_at(int n, char id[65]) { return damaged && !n && snprintf(id, 65, "%s", damaged) ? left_why : 0; }
void modlib_back(const char *id) { snprintf(asked, sizeof asked, "back %s", id); }
void modlib_unwait(const char *id) { snprintf(asked, sizeof asked, "unwait %s", id); }
void modlib_remove_group(const char *id) { snprintf(asked, sizeof asked, "remove group %s", id); }
int cat_part_id(int row, const char *part, char *out, size_t cap) { return row == 3 && !strcmp(part, "probe") && snprintf(out, cap, "pack.probe") > 0; }
void modlib_refresh(void) { snprintf(asked, sizeof asked, "refresh"); }
const char *menu_lang(void) { return lang; }
const char *menu_text(UiTextId id) {
    switch (id) {
    case UI_CAT_JOB_UPDATE: return "has %s, you %s";
    case UI_CAT_JOB_UPDATE_ONLY: return "has %s";
    case UI_CAT_QUEUE_DAMAGED: return "damaged";
    case UI_CAT_QUEUE_TOUCHED: return "touched";
    case UI_CAT_QUEUE_WITH: return "with";
    case UI_CAT_QUEUE_LOST: return "lost";
    case UI_CAT_QUEUE_BACK_PLAIN: return "use it";
    case UI_CAT_QUEUE_STAY: return "stay on %s";
    case UI_CAT_QUEUE_STAY_PLAIN: return "stay";
    case UI_CAT_QUEUE_WAITS_BACK: return "goes back to %s";
    case UI_CAT_QUEUE_WAITS_BACK_PLAIN: return "goes back";
    case UI_CAT_JOB_WAITS_UPDATE: return "came %s";
    case UI_CAT_JOB_WAITS_UPDATE_PLAIN: return "came";
    case UI_CAT_JOB_WAITS_SETTING: return "setting";
    case UI_CAT_JOB_NEED_PLAIN: return "need";
    case UI_CAT_JOB_NEED_LIBRARY: return "need, library";
    case UI_CAT_JOB_NEED_SITE: return "need, from %s";
    case UI_CAT_JOB_NEED_UNMET: return "need, can't run";
    case UI_CAT_JOB_NEED_VERSION: return "need, library has %s";
    case UI_CAT_JOB_NEED_NOWHERE: return "need, nowhere";
    case UI_CAT_JOB_NEED_TOO_NEW: return "need, too new";
    case UI_CAT_JOB_NEED_OFFLINE: return "need, offline";
    case UI_CAT_LIBRARY_FAILED: return "failed: %s";
    case UI_CAT_JOB_WHY_KEPT_YOURS: return "kept yours";
    case UI_CAT_JOB_WHY_SAME_ID: return "same id";
    case UI_CAT_ORDER_WHY_LUA_LIMIT: return "only %d";
    case UI_CAT_WHY_COOP_ROOM: return "leave the room";
    case UI_CAT_JOB_WHY_SCRIPT: return "runs code of its own";
    case UI_CAT_JOB_CANT_INSTALL: return "not installed.";
    case UI_CAT_JOB_CANT_UPDATE: return "not updated.";
    case UI_CAT_JOB_CANT_REMOVE: return "not removed.";
    case UI_CAT_JOB_IN_ENGLISH: return "Why: %s";
    default: break;
    }
    static char t[24];
    snprintf(t, sizeof t, "text %d", (int)id);
    return t;
}

static int failed;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s (line %d)\n", what, __LINE__); failed = 1; } } while (0)
#define SAYS(got, want) do { if (strcmp(got, want)) { printf("FAIL line %d: \"%s\", not \"%s\"\n", __LINE__, got, want); failed = 1; } } while (0)

static void finished(const char *id, int outcome, const char *message) {
    memset(&lib, 0, sizeof lib);
    lib.index_ok = 1, lib.last_outcome = outcome;
    snprintf(lib.last_id, sizeof lib.last_id, "%s", id);
    snprintf(lib.last_message, sizeof lib.last_message, "%s", message);
}

static const char *need(const char *id, const char *range) {
    static char both[500];
    char name[CAT_NAME], text[300];
    CatDep d = {0};
    snprintf(d.id, sizeof d.id, "%s", id), snprintf(d.name, sizeof d.name, "%s", id), snprintf(d.range, sizeof d.range, "%s", range);
    d.state = CAT_DEP_MISSING;
    cat_missing_need(&d, name, sizeof name, text, sizeof text);
    snprintf(both, sizeof both, "%s: %s", name, text);
    return both;
}

int main(void) {
    char t[400];
    CatJob job;
    strcpy(rows[0].id, "potato"), strcpy(rows[0].name, "Potato"), strcpy(rows[0].version, "0.9");
    strcpy(rows[1].id, "hello"), strcpy(rows[1].name, "Hello"), strcpy(rows[1].version, "1.2"), rows[1].flags = CAT_F_AVAILABLE;
    strcpy(rows[2].id, "far"), strcpy(rows[2].name, "Far Pack"), strcpy(rows[2].version, "1"), rows[2].flags = CAT_F_AVAILABLE | CAT_F_MANUAL;
    strcpy(rows[2].homepage, "https://www.nexusmods.com/x/mods/10"), rows[2].source = CAT_SRC_NEXUS;
    strcpy(rows[3].id, "pack"), strcpy(rows[3].name, "Pack"), rows[3].flags = CAT_F_PARTS;

    // an update to be had names both versions
    CHECK(!cat_update_line(&rows[0], t, sizeof t) && !t[0], "no update, no line");
    rows[0].flags = CAT_F_UPDATE, strcpy(rows[0].update_version, "1.0");
    CHECK(cat_update_line(&rows[0], t, sizeof t), "an update has a line");
    SAYS(t, "has 1.0, you 0.9");
    rows[0].version[0] = 0;
    cat_update_line(&rows[0], t, sizeof t);
    SAYS(t, "has 1.0");
    strcpy(rows[0].version, "0.9");

    // what waits besides the switch; the update first
    CHECK(!cat_waits_line(&rows[0], t, sizeof t), "nothing waits");
    rows[0].waits = CAT_WAITS_SWITCH;
    CHECK(!cat_waits_line(&rows[0], t, sizeof t) && !t[0], "the switch has its own words");
    rows[0].waits |= CAT_WAITS_SETTING;
    cat_waits_line(&rows[0], t, sizeof t);
    SAYS(t, "setting");
    rows[0].waits |= CAT_WAITS_UPDATE;
    cat_waits_line(&rows[0], t, sizeof t);
    SAYS(t, "came 0.9");

    // the version before: the button for it, and for staying while another waits
    rows[0].waits = 0;
    CHECK(!cat_back_label(&rows[0], t, sizeof t) && !t[0], "none is kept, no button");
    rows[0].kept = 1;   // its version has no number
    CHECK(cat_back_label(&rows[0], t, sizeof t), "kept");
    SAYS(t, "use it");
    cat_back_press(&rows[0]);
    SAYS(asked, "back potato");
    rows[0].waits = CAT_WAITS_UPDATE | CAT_WAITS_QUEUED, strcpy(rows[0].wait_version, "1.0");
    cat_waits_line(&rows[0], t, sizeof t);
    SAYS(t, "came 1.0");   // the one that comes, not the one that runs
    cat_back_label(&rows[0], t, sizeof t);
    SAYS(t, "stay on 0.9");
    cat_back_press(&rows[0]);
    SAYS(asked, "unwait potato");
    rows[0].waits |= CAT_WAITS_BACK, strcpy(rows[0].wait_version, "0.8");
    cat_waits_line(&rows[0], t, sizeof t);
    SAYS(t, "goes back to 0.8");
    rows[0].wait_version[0] = 0;
    cat_waits_line(&rows[0], t, sizeof t);
    SAYS(t, "goes back");
    rows[0].flags |= CAT_F_PARTS;
    CHECK(!cat_back_label(&rows[0], t, sizeof t), "an entry in parts has no one version before");
    rows[0].flags &= ~CAT_F_PARTS, rows[0].waits = 0, rows[0].kept = 0;

    // a need that is not installed: whether the library has it
    lib.index_ok = 1;
    SAYS(need("hello", ""), "Hello: need, library");
    SAYS(need("hello", "1.2"), "Hello: need, library");
    SAYS(need("hello", "2"), "Hello: need, library has 1.2");
    SAYS(need("far", ""), "Far Pack: need, from Nexus Mods");
    strcpy(rows[1].unmet, "globe");
    SAYS(need("hello", ""), "Hello: need, can't run");
    rows[1].unmet[0] = 0;
    SAYS(need("ghost", ""), "ghost: need, nowhere");
    lib.index_ok = 0;
    SAYS(need("ghost", ""), "ghost: need, offline");
    lib.state = MODLIB_LOADING;
    SAYS(need("ghost", ""), "ghost: need");   // still read: nothing is known yet

    // the site of a page
    cat_row_site(&rows[2], t, sizeof t);
    SAYS(t, "Nexus Mods");
    rows[2].source = CAT_SRC_IMPORTED, strcpy(rows[2].homepage, "https://www.example.org:8/mods?x=1");
    cat_row_site(&rows[2], t, sizeof t);
    SAYS(t, "example.org");
    strcpy(rows[2].homepage, "http://example.org");
    cat_row_site(&rows[2], t, sizeof t);
    SAYS(t, "");
    // where the browser goes, not what stands before an @ or after a backslash
    strcpy(rows[2].homepage, "https://nexusmods.com:x@example.org/nexusmods.com");
    cat_row_site(&rows[2], t, sizeof t);
    SAYS(t, "example.org");
    strcpy(rows[2].homepage, "https://example.org\\@www.nexusmods.com/");
    cat_row_site(&rows[2], t, sizeof t);
    SAYS(t, "example.org");
    // a part's own page: said only when it is on another site
    static const struct { const char *page, *site; } parts[] = {
        {"https://www.nexusmods.com/x/mods/10?tab=files", ""}, {"https://NexusMods.com/x", ""}, {"https://example.org/x", "example.org"},
        {"https://www.nexusmods.com@example.org/x", "example.org"}, {"https://nexusmods.com.example.org", "nexusmods.com.example.org"}, {"", ""}};
    strcpy(rows[2].homepage, "https://www.nexusmods.com/x/mods/10");
    for (unsigned i = 0; i < sizeof parts / sizeof *parts; i++) {
        cat_part_site(&rows[2], parts[i].page, t, sizeof t);
        SAYS(t, parts[i].site);
    }

    // a failed job says what could not be done in the menu's language, then the library's words; in English those alone
    finished("hello", MODLIB_DONE_FAILED, "Hello was not installed: no room.");
    lib.last_kind = MODLIB_JOB_INSTALL;
    CHECK(cat_row_job(1, &job) == CAT_JOB_FAILED, "failed");
    SAYS(job.why, "not installed. Why: Hello was not installed: no room.");
    CHECK(cat_row_job(0, &job) == CAT_JOB_NONE && !job.why[0], "another row's failure");
    lang = "en";
    cat_row_job(1, &job);
    SAYS(job.why, "Hello was not installed: no room.");
    lang = "ru";
    finished("potato", MODLIB_DONE_FAILED, "");
    lib.last_kind = MODLIB_JOB_UPDATE;
    cat_row_job(0, &job);
    SAYS(job.why, "not updated.");

    // a mod with an update to be had that is being removed is not updating
    cat_job_remove(&rows[0]);
    SAYS(asked, "remove potato");
    memset(&lib, 0, sizeof lib);
    lib.state = MODLIB_WORKING, strcpy(lib.job, "potato"), lib.job_kind = MODLIB_JOB_REMOVE;
    CHECK(cat_row_job(0, &job) == CAT_JOB_REMOVING && job.progress < 0, "removing");
    finished("potato", MODLIB_DONE_FAILED, "x");
    lib.last_kind = MODLIB_JOB_REMOVE;
    cat_row_job(0, &job);
    SAYS(job.why, "not removed. Why: x");
    memset(&lib, 0, sizeof lib);
    lib.state = MODLIB_WORKING, strcpy(lib.job, "potato"), lib.done = 1, lib.total = 4;
    lib.job_kind = MODLIB_JOB_UPDATE;
    CHECK(cat_row_job(0, &job) == CAT_JOB_UPDATING && job.progress == 0.25f, "then updating");
    lib.job_kind = MODLIB_JOB_INSTALL;   // another mod's folder has its id
    CHECK(cat_row_job(0, &job) == CAT_JOB_INSTALLING, "an installed row another mod takes the place of");
    cat_job_remove(&rows[3]);
    SAYS(asked, "remove group pack");
    const int had = rows[3].setting_count;
    rows[3].setting_count = 2, asked[0] = 0;
    CHECK(!cat_job_remove_part(3, "gone") && !cat_job_remove_part(9, "probe") && !asked[0], "no such part");
    CHECK(cat_job_remove_part(3, "probe"), "one part");
    SAYS(asked, "remove pack.probe");
    rows[3].setting_count = 1;
    CHECK(cat_job_remove_part(3, "probe"), "the last part");
    SAYS(asked, "remove group pack");
    rows[3].setting_count = had;

    // every reason has a sentence of its own, and no English
    for (int w = MODLIB_WHY_OFFLINE; w < MODLIB_WHY_OTHER; w++) {
        char a[400], c[400];
        cat_why_text(w, CAT_JOB_INSTALLING, "English", a, sizeof a);
        CHECK(a[0] && !strstr(a, "English") && strcmp(a, "text 0"), "a reason's sentence");
        for (int v = MODLIB_WHY_OFFLINE; v < w; v++) {
            cat_why_text(v, 0, "", c, sizeof c);
            CHECK(strcmp(a, c), "not another's");
        }
    }
    cat_why_text(MODLIB_WHY_LUA_LIMIT, 0, "", t, sizeof t);
    CHECK(strstr(t, "64") != NULL, "the limit's number");
    cat_why_text(MODLIB_WHY_NONE, 0, "English", t, sizeof t);
    SAYS(t, "");
    cat_why_text(MODLIB_WHY_COOP_ROOM, 0, "", t, sizeof t);
    SAYS(t, "leave the room");
    cat_why_text(MODLIB_WHY_SCRIPT, 0, "", t, sizeof t);
    SAYS(t, "runs code of its own");
    // one this file does not know yet
    cat_why_text(MODLIB_WHY_SCRIPT + 1, CAT_JOB_UPDATING, "English", t, sizeof t);
    SAYS(t, "not updated. Why: English");

    // the library's reason reaches the row; what the player kept is no failure, and a question is nothing to report
    char want[400];
    finished("hello", MODLIB_DONE_FAILED, "English");
    lib.last_reason = MODLIB_WHY_CHECKSUM;
    cat_why_text(MODLIB_WHY_CHECKSUM, 0, "", want, sizeof want);
    CHECK(cat_row_job(1, &job) == CAT_JOB_FAILED, "a checksum failed");
    SAYS(job.why, want);
    char full[420];
    snprintf(full, sizeof full, "failed: %s", want);
    CHECK(cat_job_line(&job, t, sizeof t) == 1, "a failure is a caution");
    SAYS(t, full);
    for (int k = 0; k < 2; k++) {
        lib.last_reason = k ? MODLIB_WHY_SAME_ID : MODLIB_WHY_KEPT_YOURS;
        CHECK(cat_row_job(1, &job) == CAT_JOB_LEFT && job.why[0] && !strstr(job.why, "English"), "left as it was");
        CHECK(cat_job_line(&job, t, sizeof t) == 0, "the player's answer is no caution");   // and no "That didn't work"
        SAYS(t, k ? "same id" : "kept yours");
        CHECK(cat_row_job(0, &job) == CAT_JOB_NONE && !cat_job_line(&job, t, sizeof t) && !t[0], "no line on another row");
    }
    finished("hello", MODLIB_DONE_ASKED, "English");
    CHECK(cat_row_job(1, &job) == CAT_JOB_NONE && !job.why[0], "the player is being asked");

    // the list itself
    memset(&lib, 0, sizeof lib);
    lib.index_ok = 1;
    CHECK(cat_library_state() == CAT_LIBRARY_OK, "read");
    cat_library_offline_text(t, sizeof t);
    SAYS(t, "");
    lib.index_ok = 0;
    static const int unread[] = {MODLIB_WHY_NONE, MODLIB_WHY_OFFLINE, MODLIB_WHY_OTHER};
    for (int k = 0; k < 3; k++) lib.index_reason = unread[k], failed |= cat_library_state() != CAT_LIBRARY_OFFLINE;
    CHECK(!failed, "not read: offline");
    cat_library_offline_text(want, sizeof want);
    lib.index_reason = MODLIB_WHY_LIST_TOO_NEW;
    CHECK(cat_library_state() == CAT_LIBRARY_TOO_NEW, "a later format");
    cat_library_offline_text(t, sizeof t);
    CHECK(t[0] && strcmp(t, want), "said as such");
    SAYS(need("ghost", ""), "ghost: need, too new");
    lib.state = MODLIB_LOADING;
    CHECK(cat_library_state() == CAT_LIBRARY_READING, "read again: the old reason doesn't count");
    // a version that waited for this start and was damaged
    memset(&lib, 0, sizeof lib), damaged = "hello";
    CHECK(cat_row_job(1, &job) == CAT_JOB_FAILED && job.why[0], "the row says it");
    CHECK(cat_row_job(0, &job) == CAT_JOB_NONE, "not another's");
    static const struct { int why; const char *text; } kLeft[] = {
        {MOD_JOURNAL_DAMAGED, "damaged"}, {MOD_JOURNAL_TOUCHED, "touched"}, {MOD_JOURNAL_WITH, "with"}, {MOD_JOURNAL_LOST, "lost"}};
    for (int i = 0; i < 4; i++) {
        left_why = kLeft[i].why, cat_row_job(1, &job);
        SAYS(job.why, kLeft[i].text);
    }
    damaged = NULL;

    if (!failed) printf("ok\n");
    return failed;
}
