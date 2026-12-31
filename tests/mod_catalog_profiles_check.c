// Profiles of the mod catalog (runtime/mod_catalog_profiles.h) on the catalog's fixture,
// for tests/mod_catalog_profiles_test.py. argv[1]: an empty directory. Prints "ok" and returns 0, or names the checks
// that failed and returns 1.
#include "../runtime/mod_catalog.c"
#include "mod_catalog_fixture.c"
#include "../runtime/mod_catalog_category.c"
#include "../runtime/mod_catalog_query.c"
#include "../runtime/mod_catalog_version.c"
#include "../runtime/mod_catalog_deps.c"
#include "../runtime/mod_catalog_profiles.c"
#include "../runtime/mod_settings.h"
static int g_refusal;   // read once, as mod_library.c has it
int modlib_refusal(void) { const int r = g_refusal; g_refusal = 0; return r; }
#include "mod_catalog_profiles_texts.h"   // menu_text with the real English texts, written by the .py

#include <stdarg.h>

void rt_log(const char *fmt, ...) { va_list a; va_start(a, fmt); vprintf(fmt, a); va_end(a); }
void rt_mods_shutdown(void) {}   // plat_exit (platform/win32.c) calls it
const char *menu_lang(void) { return "fr"; }

static int failed;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s (line %d)\n", what, __LINE__); failed = 1; } } while (0)

static void setting(const char *mod, const char *key, const char *stored, const char *def) {
    for (int i = 0; i < g_setting_count; i++)
        if (!strcmp(g_rows[g_settings[i].row].id, mod) && !strcmp(g_settings[i].key, key)) {
            cat_text_copy(g_settings[i].stored, sizeof g_settings[i].stored, stored);
            cat_text_copy(g_settings[i].def, sizeof g_settings[i].def, def);
            return;
        }
    CHECK(0, "the fixture has that setting");
}
static void fresh(void) {
    cat_use_fixture();
    setting("tailwind", "enabled", "true", "true");
    setting("tailwind", "starter", "auto", "auto");
    setting("tailwind", "camera", "stay", "stay");
    setting("tailwind", "fired", "big", "small");
    setting("gear-labels", "against", "leader", "leader");
}
static int on_count(void) {
    int n = 0;
    for (int i = 0; i < cat_count(); i++) n += cat_row(i)->on;
    return n;
}
static int is_on(const char *id) { return cat_row(cat_find(id))->on; }
static const CatDiffEntry *find_entry(const CatDiff *d, int kind, const char *id) {
    for (int i = 0; i < d->count; i++)
        if (d->e[i].kind == kind && !strcmp(d->e[i].id, id)) return &d->e[i];
    return NULL;
}
static void write_file(const char *path, const char *text) { CHECK(plat_file_write(path, text, strlen(text)), "write"); }

static void test_files(const char *tmp) {
    char dir[600];
    snprintf(dir, sizeof dir, "%s/mod-profiles", tmp);
    cat_profiles_directory(dir);
    CHECK(cat_profiles_reload() == 0 && !cat_profile(0), "with no folder, none: the build has no profiles of its own");

    fresh();
    CatProfile p;
    CHECK(cat_profile_from_rows(&p, "My \"setup\" \\ 1") && p.mod_count == 9, "the current set: the nine mods on");
    cat_text_copy(p.note, sizeof p.note, "line one\nline two");
    CHECK(cat_profile_save(&p) && !strcmp(p.id, "my-setup-1") && strlen(p.saved) == 10, "save makes an id and a date");
    CHECK(cat_profile_count() == 1, "the saved one is listed");
    const int at = cat_profile_find("my-setup-1");
    CHECK(at == 0 && !strcmp(cat_profile(at)->name, p.name) && !strcmp(cat_profile(at)->note, p.note), "round trip: texts");
    char *a = cat_profile_write(&p), *b = cat_profile_write(cat_profile(at));
    CHECK(a && b && !strcmp(a, b), "round trip: the whole profile");
    free(a), free(b);

    CatProfile again = {0};
    cat_text_copy(again.name, sizeof again.name, "my setup 1");
    CHECK(cat_profile_save(&again) && !strcmp(again.id, "my-setup-1-2"), "a second one gets its own id");
    CHECK(cat_profile_delete("my-setup-1-2") && cat_profile_count() == 1, "delete");
    CatProfile outside = {0};
    cat_text_copy(outside.id, sizeof outside.id, "../x");
    CHECK(!cat_profile_save(&outside), "an id cannot leave the folder");

    char path[700];
    snprintf(path, sizeof path, "%s/broken.json", dir);
    write_file(path, "{ \"format\": 1, \"mods\": [ ");
    CHECK(cat_profiles_reload() == 1, "a broken file is skipped");
    cat_profile_free(&p);
}

static void test_parse(void) {
    static const char *const bad[] = {
        "", "[]", "{\"mods\":[]}", "{\"format\":2,\"mods\":[]}", "{\"format\":1}",
        "{\"format\":1,\"mods\":[{\"on\":true}]}", "{\"format\":1,\"mods\":[{\"id\":\"a\"}]}",
        "{\"format\":1,\"mods\":[{\"id\":\"a\",\"on\":true},{\"id\":\"a\",\"on\":true}]}",
        "{\"format\":1,\"mods\":[{\"id\":\"a\",\"on\":true,\"settings\":{\"x\":1}}]}", "{\"format\":1,\"mods\":[]} x",
        "{\"format\":1,\"mods\":[],\"order\":\"a\"}", "{\"format\":1,\"mods\":[],\"order\":[1]}", "{\"format\":1,\"mods\":[],\"order\":[\"\"]}",
        "{\"format\":1,\"mods\":[[[[[[[[[[[[[[[[[[[[[[[[1]]]]]]]]]]]]]]]]]]]]]]]]}",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        CatProfile p;
        char err[128];
        CHECK(!cat_profile_parse(bad[i], strlen(bad[i]), &p, err, sizeof err) && err[0], bad[i]);
    }
    CatProfile p;
    char err[128];
    const char *ok = "\xef\xbb\xbf{\"format\":1,\"name\":\"\\u041c\\u043e\\u0434 \\ud83d\\ude00\",\"later\":{},"
                     "\"mods\":[{\"id\":\"a\",\"on\":false}]}";
    CHECK(cat_profile_parse(ok, strlen(ok), &p, err, sizeof err) && p.mod_count == 1 && !p.mods[0].on &&
          !strcmp(p.name, "\xd0\x9c\xd0\xbe\xd0\xb4 \xf0\x9f\x98\x80"), "a BOM, escapes and unknown keys");
    cat_profile_free(&p);
}

static CatProfile custom(void) {
    CatProfile p = {0};
    cat_profile_add_mod(&p, "tailwind", "1.0.0", 1);
    cat_profile_add_setting(&p, "camera", "follow");
    cat_profile_add_mod(&p, "far-grass", "", 1);
    cat_profile_add_mod(&p, "step-counter", "1.2.0", 0);
    cat_profile_add_mod(&p, "photo-plus", "1.3.0", 1);
    cat_profile_add_mod(&p, "classic.enemy-index", "1.0.0", 1);
    cat_profile_add_mod(&p, "fp-camera", "2.0.0", 1);
    cat_profile_add_mod(&p, "ghost-mod", "1.0.0", 1);
    cat_profile_add_mod(&p, "free-camera-core", "1.0.0", 1);
    cat_profile_add_mod(&p, "pose-kit", "", 0);
    return p;
}

static void test_diff_and_apply(void) {
    fresh();
    CatProfile p = custom();
    CatDiff d;
    CHECK(cat_profile_diff(&p, &d), "diff");
    CHECK(cat_diff_count(&d, CATD_TURN_ON) == 3, "turns on: far-grass, photo-plus, enemy index");
    CHECK(cat_diff_count(&d, CATD_TURN_OFF) == 6, "turns off: every mod on and not listed as on");
    CHECK(find_entry(&d, CATD_TURN_OFF, "step-counter") && !find_entry(&d, CATD_TURN_OFF, "fp-camera"),
          "a mod at another major version is left as it is");
    CHECK(cat_diff_count(&d, CATD_SETTING) == 2, "camera as listed, the unlisted 'fired' back to its default");
    const CatDiffEntry *e = find_entry(&d, CATD_SETTING, "tailwind");
    CHECK(e && !strcmp(e->key, "camera") && !strcmp(e->from, "stay") && !strcmp(e->to, "follow"), "the setting line");
    CHECK(cat_diff_count(&d, CATD_NEXT_START) == 3 && find_entry(&d, CATD_NEXT_START, "classic.enemy-index") && !cat_diff_count(&d, CATD_NEXT_LOAD),
          "next start: the one turned on and the two restart mods turned off");
    CHECK(cat_diff_count(&d, CATD_NOT_INSTALLED) == 1 && find_entry(&d, CATD_NOT_INSTALLED, "ghost-mod"), "missing");
    e = find_entry(&d, CATD_OTHER_VERSION, "fp-camera");
    CHECK(e && !strcmp(e->from, "0.9.0") && !strcmp(e->to, "2.0.0"), "other major version");
    e = find_entry(&d, CATD_BLOCKED, "photo-plus");
    CHECK(cat_diff_count(&d, CATD_BLOCKED) == 1 && e && !strcmp(e->to, "Pose Kit"), "a need the profile leaves off");
    for (int i = 1; i < d.count; i++) CHECK(d.e[i - 1].kind <= d.e[i].kind, "grouped by kind");
    // the order the player reads: would block, turns on, turns off, settings, waits, not installed, other version
    CHECK(CATD_BLOCKED < CATD_TURN_ON && CATD_TURN_ON < CATD_TURN_OFF && CATD_TURN_OFF < CATD_SETTING &&
          CATD_SETTING < CATD_NEXT_LOAD && CATD_NEXT_LOAD < CATD_NEXT_START && CATD_NEXT_START < CATD_NOT_INSTALLED && CATD_NOT_INSTALLED < CATD_OTHER_VERSION,
          "kind order");
    CHECK(d.e[0].kind == CATD_BLOCKED && d.e[d.count - 1].kind == CATD_OTHER_VERSION, "blocked first, version last");
    CHECK(!strcmp(menu_text(cat_diff_heading(CATD_BLOCKED)), "Will be blocked") &&
          !strcmp(menu_text(cat_diff_heading(CATD_NEXT_LOAD)), "Waits for the next load") &&
          !strcmp(menu_text(cat_diff_heading(CATD_NEXT_START)), "Waits for the next start of the game") &&
          !strcmp(menu_text(cat_diff_heading(CATD_NOT_INSTALLED)), "Not installed"), "headings follow the kinds");
    char line[300];
    cat_diff_line(e, line, sizeof line);
    CHECK(!strcmp(line, "Photo Mode Plus: needs Pose Kit"), line);
    cat_diff_line(find_entry(&d, CATD_SETTING, "tailwind"), line, sizeof line);
    CHECK(strstr(line, "stay -> follow") != NULL, line);
    CHECK(!strcmp(menu_text(cat_diff_heading(CATD_TURN_ON)), "Turns on"), "headings");
    cat_diff_free(&d);
    // one that a load of a save is enough for (none of the test rows is)
    CatRow *steps = (CatRow *)cat_row(cat_find("step-counter"));
    const int applies = steps->applies;
    steps->applies = CAT_APPLIES_LOAD;
    CHECK(cat_profile_diff(&p, &d) && cat_diff_count(&d, CATD_NEXT_LOAD) == 1 && find_entry(&d, CATD_NEXT_LOAD, "step-counter") &&
          cat_diff_count(&d, CATD_NEXT_START) == 3 && !find_entry(&d, CATD_NEXT_START, "step-counter"), "the two waits apart");
    cat_diff_free(&d);
    steps->applies = applies;

    CatApplyResult r;
    CHECK(cat_profile_apply(&p, &r), "apply");
    CHECK(r.turned_on == 3 && r.turned_off == 6 && !r.failed, "apply counts");
    CHECK(is_on("tailwind") && is_on("far-grass") && is_on("photo-plus") && is_on("fp-camera") && !is_on("step-counter") &&
          !is_on("long-days") && !is_on("mira-weather"), "the rows after apply");
    CHECK(r.count == 2 && !strcmp(r.s[0].mod, "tailwind"), "the settings for the caller");
    cat_apply_result_free(&r);
    cat_profile_free(&p);

    // Everything off (the "Turn all mods off" button), then a set with a chain of needs: they go on needs first.
    fresh();
    const CatProfile none = {0};
    CHECK(cat_profile_apply(&none, &r) && r.turned_off == 9 && !r.count && on_count() == 0,
          "a profile that lists nothing turns everything off and changes no setting");
    cat_apply_result_free(&r);
    CatProfile q = {0};
    cat_profile_add_mod(&q, "photo-plus", "", 1);
    cat_profile_add_mod(&q, "pose-kit", "", 1);
    cat_profile_add_mod(&q, "free-camera-core", "", 1);
    CHECK(cat_profile_apply(&q, &r) && r.turned_on == 3 && !r.failed, "needs first");
    cat_apply_result_free(&r);
    cat_profile_free(&q);
    // needs it doesn't list are part of it while it doesn't say otherwise: they go on, stay on, and keep their settings
    CHECK(cat_profile_apply(&none, &r), "all off");
    cat_apply_result_free(&r);
    memset(&q, 0, sizeof q);
    cat_profile_add_mod(&q, "photo-plus", "", 1);
    CHECK(cat_profile_diff(&q, &d) && find_entry(&d, CATD_TURN_ON, "pose-kit") && !cat_diff_count(&d, CATD_BLOCKED) && !find_entry(&d, CATD_SETTING, "pose-kit"), "an unlisted need goes on");
    cat_diff_free(&d);
    CHECK(cat_profile_apply(&q, &r) && is_on("pose-kit") && is_on("photo-plus") && !r.failed && !r.kept, "both on");
    cat_apply_result_free(&r);
    CHECK(cat_profile_diff(&q, &d) && !cat_diff_count(&d, CATD_TURN_OFF) && !cat_diff_count(&d, CATD_TURN_ON) && !cat_diff_count(&d, CATD_BLOCKED), "applied again: nothing changes");
    cat_diff_free(&d);
    cat_profile_free(&q);
}

// Apply keeps a way back: the rolling "Before ..." profile (cat_profile_keep_before).
static void test_before(const char *tmp) {
    char dir[600];
    snprintf(dir, sizeof dir, "%s/mod-profiles-before", tmp);
    cat_profiles_directory(dir);
    fresh();
    cat_profiles_reload();
    CHECK(cat_profile_count() == 0 && cat_profile_find(CATP_BEFORE_ID) < 0, "no rolling profile yet");
    const CatProfile none = {0};
    CatProfile before;
    CHECK(cat_profile_from_rows(&before, "Before All mods off") && before.mod_count == 9, "the setup now");
    CatApplyResult r;
    CHECK(cat_profile_apply(&none, &r) && on_count() == 0, "all off");
    cat_apply_result_free(&r);
    CHECK(cat_profile_keep_before(&before, "Saved before you applied All mods off") && cat_profile_count() == 1, "kept, listed");
    int at = cat_profile_find(CATP_BEFORE_ID);
    CHECK(at == 0 && !strcmp(cat_profile(at)->name, "Before All mods off") &&
          !strcmp(cat_profile(at)->note, "Saved before you applied All mods off") && cat_profile(at)->mod_count == 9,
          "the profile holds the old setup");
    // a later apply replaces it: one rolling profile
    CatProfile second;
    CHECK(cat_profile_from_rows(&second, "Before Test run") && second.mod_count == 0, "the setup after that");
    CHECK(cat_profile_keep_before(&second, "x") && cat_profile_count() == 1, "replaced, not added");
    CHECK(!strcmp(cat_profile(cat_profile_find(CATP_BEFORE_ID))->name, "Before Test run"), "the newer one");
    // the way back: applying the kept setup turns the nine mods on again
    fresh();
    CHECK(cat_profile_from_rows(&before, "Before All mods off"), "the setup again");
    cat_profile_keep_before(&before, "n");
    CHECK(cat_profile_apply(&none, &r) && on_count() == 0, "all off again");
    cat_apply_result_free(&r);
    CHECK(cat_profile_apply(cat_profile(cat_profile_find(CATP_BEFORE_ID)), &r) && is_on("step-counter") && is_on("tailwind") && on_count() >= 8, "the way back (a mod that needs one not installed stays off)");
    cat_apply_result_free(&r);
}

static int same_canonical(const CatProfile *a, const CatProfile *b) {
    char *x = cat_profile_canonical(a), *y = cat_profile_canonical(b);
    const int same = x && y && !strcmp(x, y);
    free(x), free(y);
    return same;
}

// Files from before our features had folders: their xcx.ini settings under today's names.
static void test_old_settings(void) {
    static const char old[] =
        "{\"format\":1,\"name\":\"old\",\"mods\":["
        "{\"id\":\"battle-spoils\",\"version\":\"1.1.0\",\"on\":true,\"settings\":{\"XCX_BATTLE_SPOILS\":\"streamlined\"}},"
        "{\"id\":\"target-lines\",\"version\":\"1.0.0\",\"on\":true,\"settings\":{\"XCX_TARGET_LINES\":\"on_you\"}},"
        "{\"id\":\"other\",\"on\":true,\"settings\":{\"XCX_TARGET_LINES\":\"all\"}}]}";
    static const char want[] = "battle-spoils@1.1\nother@0.0:XCX_TARGET_LINES=all\ntarget-lines@1.0:arcs=e%3aon_you\n";
    fresh();
    CatProfile p, q = {0};
    char err[128] = "";
    CHECK(cat_profile_parse(old, strlen(old), &p, err, sizeof err), err);
    char *text = cat_profile_canonical(&p);
    CHECK(text && !strcmp(text, want), text);
    free(text);
    cat_profile_free(&p);
    cat_profile_add_mod(&q, "target-lines", "", 1);
    CHECK(cat_profile_add_setting(&q, "XCX_TARGET_LINES", "enemies") && q.setting_count == 1 && !strcmp(q.settings[0].key, "arcs") &&
          !strcmp(q.settings[0].value, "e:enemies"), "under today's name");
    CHECK(cat_profile_add_setting(&q, "XCX_TARGET_LINES", "all") && q.setting_count == 1 && !strcmp(q.settings[0].value, "e:enemies"),
          "today's name is there already: it stays");
    cat_profile_free(&q);
    cat_profile_add_mod(&q, "target-lines", "", 1);
    CHECK(cat_profile_add_setting(&q, "XCX_TARGET_LINES", "off") && cat_profile_add_setting(&q, "XCX_TARGET_LINES", "999") &&
          !q.setting_count, "off and an unknown value: nothing to keep");
    cat_profile_free(&q);
}

// A file from before profiles kept the settings files of their mods: read as before, and the same set code made.
static void test_golden(void) {
    static const char file[] =
        "{\"format\":1,\"id\":\"evening\",\"name\":\"Evening\",\"note\":\"\",\"saved\":\"2026-11-30\",\"mods\":["
        "{\"id\":\"tailwind\",\"version\":\"1.4.0\",\"on\":true,\"settings\":{\"camera\":\"follow\",\"starter\":\"auto\"}},"
        "{\"id\":\"photo-plus\",\"version\":\"1.3.0\",\"on\":true,\"settings\":{\"speed\":\"i:5\"}},"
        "{\"id\":\"ghost-mod\",\"version\":\"2.1.0\",\"on\":true},{\"id\":\"step-counter\",\"version\":\"1.2.0\",\"on\":false}],"
        "\"order\":[\"tailwind\",\"ghost-mod\"]}";
    static const char set_code[] = "XCX-AH0D-1S67";
    fresh();
    CatProfile p;
    char err[128] = "", set[CAT_SET_CODE];
    CHECK(cat_profile_parse(file, strlen(file), &p, err, sizeof err), err);
    CHECK(cat_profile_set_code(&p, set) && !strcmp(set, set_code), set);
    cat_profile_free(&p);
}

// The game's source as the rows see it (mod_catalog_source.c set_on): turning on a mod that is only in the library starts
// its install and answers 0, and the row stays off. Nothing here may start one. The limit ends a loop that never does.
static int installs;
static int lib_set_on(const CatRow *r, int on) {
    if (on && (r->flags & CAT_F_AVAILABLE) && ++installs > 1000) {
        printf("FAIL the same install was started 1000 times: the loop never ends\n");
        fflush(stdout);
        exit(1);
    }
    return 0;
}
static int no_take(CatRow *rows, int *n, CatSetting *settings, int *ns) {
    (void)rows, (void)n, (void)settings, (void)ns;
    return 0;
}
static const CatSource kLibrary = {.take = no_take, .set_on = lib_set_on};
// A library that refuses every change (too many Lua mods, a list that can't be written).
static int refusals;
static int refuse_set_on(const CatRow *r, int on) {
    (void)r, (void)on;
    if (++refusals > 1000) {
        printf("FAIL the same change was refused 1000 times: the loop never ends\n");
        fflush(stdout);
        exit(1);
    }
    g_refusal = refusals == 2 ? MODLIB_WHY_FILES_LIMIT : refusals == 3 ? MODLIB_WHY_LUA_LIMIT : 0;
    return -1;
}
static const CatSource kRefuses = {.take = no_take, .set_on = refuse_set_on};
static void only_in_library(const char *id) {
    CatRow *r = &g_rows[cat_find(id)];
    r->flags |= CAT_F_AVAILABLE, r->on = 0;
}

// Every row refuses: the loop ends, and each change counts as failed, none as made.
static void test_refused(void) {
    fresh();
    cat_source_use(&kRefuses);
    refusals = 0, g_refusal = MODLIB_WHY_IN_USE;   // left by a switch before this
    CatProfile p = {0};
    static const char *const ids[] = {"tailwind", "pose-kit", "photo-plus", "far-grass"};
    for (int i = 0; i < 4; i++) cat_profile_add_mod(&p, ids[i], "", 1);
    CatDiff d;
    CHECK(cat_profile_diff(&p, &d), "diff");
    const int on = cat_diff_count(&d, CATD_TURN_ON), off = cat_diff_count(&d, CATD_TURN_OFF), before = on_count();
    cat_diff_free(&d);
    CHECK(on >= 2 && off >= 1, "something to turn on and off");
    CatApplyResult r;
    CHECK(cat_profile_apply(&p, &r), "apply ends when every row refuses");
    CHECK(!r.turned_on && !r.turned_off && r.failed == on + off && r.failed_id[0], "all of them failed");
    CHECK(r.why == MODLIB_WHY_FILES_LIMIT && r.why_name[0], "the first reason the library gave, with its mod");
    CHECK(on_count() == before && !r.missing, "and nothing changed");
    cat_apply_result_free(&r);
    cat_profile_free(&p);

    cat_source_use(NULL);
    fresh();
}

// The library refuses one mod: what needs it stays off too, at any depth; the rest goes on.
static int keep_out_pose_kit(const CatRow *r, int on) {
    if (!on || strcmp(r->id, "pose-kit")) return 0;
    g_refusal = MODLIB_WHY_FILES_LIMIT;
    return -1;
}
static const CatSource kKeepsOut = {.take = no_take, .set_on = keep_out_pose_kit};
static void test_need_refused(void) {
    fresh();
    static const char *const ids[] = {"far-grass", "photo-plus", "pose-kit", "classic.enemy-index"};
    CatProfile p = {0};
    for (int i = 0; i < 4; i++) {
        CatRow *r = &g_rows[cat_find(ids[i])];
        r->on = 0, r->need_count = 0, r->health = CAT_HEALTH_OK;
        if (i < 2) memset(r->needs, 0, sizeof r->needs), cat_text_copy(r->needs[0].id, CAT_ID, ids[i + 1]), r->need_count = 1;
        cat_profile_add_mod(&p, ids[i], "", 1);
    }
    cat_deps_apply(g_rows, g_count);
    cat_source_use(&kKeepsOut);
    CatApplyResult r;
    CHECK(cat_profile_apply(&p, &r) && !is_on("pose-kit"), "it is refused");
    CHECK(!is_on("photo-plus") && !is_on("far-grass"), "none goes on without what it needs, at any depth");
    CHECK(is_on("classic.enemy-index") && r.turned_on == 1 && r.failed == 3, "the rest does, and each that stays off counts");
    CHECK(r.why == MODLIB_WHY_FILES_LIMIT && !strcmp(r.why_name, cat_row(cat_find("pose-kit"))->name), "the reason is told of the one refused");
    cat_apply_result_free(&r);
    // two that need each other, one of them refused, whichever of them comes first in the list
    for (int other = 0; other < 2; other++) {
        const char *const with = other ? "photo-plus" : "far-grass";
        for (int i = 0; i < 4; i++) g_rows[cat_find(ids[i])].on = 0, g_rows[cat_find(ids[i])].need_count = 0;
        CatRow *a = &g_rows[cat_find(with)], *b = &g_rows[cat_find("pose-kit")];
        memset(a->needs, 0, sizeof a->needs), memset(b->needs, 0, sizeof b->needs);
        cat_text_copy(a->needs[0].id, CAT_ID, b->id), cat_text_copy(b->needs[0].id, CAT_ID, a->id), a->need_count = b->need_count = 1;
        cat_deps_apply(g_rows, g_count);
        CHECK(cat_profile_apply(&p, &r) && !is_on("pose-kit") && !is_on(with), "neither of a circle");
        CHECK(is_on(other ? "far-grass" : "photo-plus") && r.turned_on == 2 && r.failed == 2, "the others are on, and the two count");
        cat_apply_result_free(&r);
    }
    // tried before what it needs, as that lacks a mod the profile has off
    for (int i = 0; i < 4; i++) g_rows[cat_find(ids[i])].on = 0, g_rows[cat_find(ids[i])].need_count = 0;
    CatRow *kit = &g_rows[cat_find("pose-kit")];
    g_rows[cat_find("tailwind")].on = 0;
    memset(kit->needs, 0, sizeof kit->needs), cat_text_copy(kit->needs[0].id, CAT_ID, "tailwind"), kit->need_count = 1;
    for (int i = 0; i < 2; i++) {
        CatRow *y = &g_rows[cat_find(ids[i])];
        memset(y->needs, 0, sizeof y->needs), cat_text_copy(y->needs[0].id, CAT_ID, "pose-kit"), y->need_count = 1;
    }
    cat_profile_add_mod(&p, "tailwind", "", 0);
    cat_deps_apply(g_rows, g_count);
    CHECK(cat_profile_apply(&p, &r) && !is_on("photo-plus") && !is_on("far-grass") && !is_on("pose-kit"), "off again");
    CHECK(is_on("classic.enemy-index") && r.turned_on == 1 && r.failed == 3, "each once");
    cat_apply_result_free(&r);
    cat_profile_free(&p);
    cat_source_use(NULL);
    fresh();
}

// A profile with mods the library has and this PC does not: the rest is applied, no download starts.
static void test_not_installed(void) {
    fresh();
    cat_source_use(&kLibrary);
    installs = 0;
    only_in_library("far-grass"), only_in_library("pose-kit");
    cat_deps_apply(g_rows, g_count);
    CatProfile p = {0};
    cat_profile_add_mod(&p, "tailwind", "", 1);
    cat_profile_add_setting(&p, "camera", "follow");
    cat_profile_add_mod(&p, "far-grass", "", 1);
    cat_profile_add_mod(&p, "classic.enemy-index", "", 1);
    cat_profile_add_mod(&p, "photo-plus", "", 1);   // installed, but needs pose-kit
    cat_profile_add_mod(&p, "pose-kit", "", 1);
    cat_profile_add_mod(&p, "ghost-mod", "", 1);
    cat_profile_add_order(&p, "far-grass"), cat_profile_add_order(&p, "tailwind"), cat_profile_add_order(&p, "classic.enemy-index");
    CatDiff d;
    CHECK(cat_profile_diff(&p, &d), "diff");
    const CatDiffEntry *e = find_entry(&d, CATD_NOT_INSTALLED, "far-grass");
    CHECK(e && e->row == -1 && !strcmp(e->name, cat_row(cat_find("far-grass"))->name), "in the library only: not installed, by its name");
    CHECK(cat_diff_count(&d, CATD_NOT_INSTALLED) == 3 && find_entry(&d, CATD_NOT_INSTALLED, "ghost-mod"), "as one the library has not got");
    CHECK(!find_entry(&d, CATD_TURN_ON, "far-grass") && !find_entry(&d, CATD_NEXT_LOAD, "far-grass") && !find_entry(&d, CATD_NEXT_START, "far-grass") &&
          !find_entry(&d, CATD_ORDER, "far-grass") && !find_entry(&d, CATD_SETTING, "far-grass"), "and nothing else");
    CHECK(find_entry(&d, CATD_BLOCKED, "photo-plus") && !find_entry(&d, CATD_BLOCKED, "pose-kit"), "what needs it would be blocked");
    cat_diff_free(&d);

    CatApplyResult r;
    CHECK(cat_profile_apply(&p, &r), "apply ends");
    CHECK(!installs, "no download starts by itself");
    CHECK(is_on("tailwind") && is_on("classic.enemy-index") && !is_on("step-counter") && !is_on("far-grass") && !is_on("pose-kit"), "the rest is applied");
    CHECK(r.turned_on == 1 && r.failed == 1 && !strcmp(r.failed_id, "photo-plus"), "only what turned on is counted");
    CHECK(r.count >= 1 && !strcmp(r.s[0].mod, "tailwind"), "the settings of the rest");
    // what the player is told: the names of what is missing, the library's where it has them
    char said[320], small[72];
    CHECK(r.missing == 3, "how many are not installed");
    cat_apply_message(&r, "Mine", 0, said, sizeof said);
    CHECK(!strcmp(said, "Applied \"Mine\". Not installed, so left out: Far grass, Pose Kit, ghost-mod."), said);
    cat_apply_message(&r, "Mine", r.failed, said, sizeof said);
    CHECK(strstr(said, "not be made. Not installed, so left out: Far grass") != NULL, said);
    r.missing = 5;
    cat_apply_message(&r, "Mine", 0, said, sizeof said);
    CHECK(strstr(said, "Far grass, Pose Kit, ghost-mod and 2 more.") != NULL, said);
    cat_names_text(r.missing_name, 5, 5, small, 24);
    CHECK(!strcmp(small, "Far grass and 4 more"), small);   // no room for the second
    r.missing = 0;
    cat_apply_message(&r, "Mine", 0, said, sizeof said);
    CHECK(!strcmp(said, "Applied \"Mine\"."), said);
    cat_apply_result_free(&r);
    cat_profile_free(&p);

    // the same as the way back (cat_profile_keep_before) once a mod of it is gone
    fresh();
    CatProfile before;
    CHECK(cat_profile_from_rows(&before, "Before"), "the setup now");
    fresh();
    cat_source_use(&kLibrary);
    only_in_library("step-counter");
    for (int k = 0; k < g_count; k++) g_rows[k].on = 0;
    cat_deps_apply(g_rows, g_count);
    CHECK(cat_profile_apply(&before, &r) && !installs && !is_on("step-counter") && is_on("tailwind") && is_on("long-days"), "the way back");
    cat_apply_result_free(&r);
    cat_profile_free(&before);
    cat_source_use(NULL);
    fresh();
}

static void test_set_code(void) {
    fresh();
    CatProfile p = {0};
    cat_profile_add_mod(&p, "tailwind", "1.4.0", 1);
    cat_profile_add_setting(&p, "starter", "auto");      // the default: left out
    cat_profile_add_setting(&p, "fired", "big");
    cat_profile_add_setting(&p, "camera", "a,b=c%d");    // the format's own characters
    cat_profile_add_mod(&p, "long-days", "", 1);        // no version: the installed one
    cat_profile_add_mod(&p, "step-counter", "1.2.0", 0);        // off: not listed
    char *text = cat_profile_canonical(&p);
    CHECK(text && !strcmp(text, "long-days@1.2\ntailwind@1.4:camera=a%2cb%3dc%25d,fired=big\n"), text);
    free(text);
    char set[CAT_SET_CODE], other[CAT_SET_CODE];
    CHECK(cat_profile_set_code(&p, set) && strlen(set) == 13 && !strncmp(set, "XCX-", 4) && set[8] == '-', set);
    cat_set_code("abc", other);
    CHECK(!strcmp(other, "XCX-Q9W1-DFWF"), other);   // SHA-256 of "abc" begins ba 78 16 bf 8f

    cat_profile_free(&p);
}

// The load order in a profile, its file, its set code, the diff and an apply. The fixture's mods with game files that are on
// get the ranks here.
static void rank(const char *id, int on, int load_rank) {
    CatRow *r = &g_rows[cat_find(id)];
    r->on = on, r->load_rank = load_rank;
}
static void three_ranked(void) {
    fresh();
    for (int i = 0; i < g_count; i++) g_rows[i].load_rank = 0;
    rank("tailwind", 1, 2), rank("step-counter", 1, 5), rank("long-days", 1, 7), rank("far-grass", 0, 9);
}
static int order_is(const char *want) {
    char ids[CAT_MODS_MAX][CAT_ID], text[600] = "";
    const int n = cat_load_order(ids, CAT_MODS_MAX);
    for (int i = 0; i < n; i++) snprintf(text + strlen(text), sizeof text - strlen(text), "%s%s", i ? "," : "", ids[i]);
    if (strcmp(text, want)) printf("order %s\n", text);
    return !strcmp(text, want);
}
static void order_lines(const CatProfile *p, char *out, size_t cap) {
    CatDiff d;
    out[0] = 0;
    CHECK(cat_profile_diff(p, &d), "diff");
    for (int i = 0; i < d.count; i++) {
        char line[300];
        if (d.e[i].kind != CATD_ORDER) continue;
        cat_diff_line(&d.e[i], line, sizeof line);
        snprintf(out + strlen(out), cap - strlen(out), "%s;", line);
    }
    cat_diff_free(&d);
}
static void test_order(void) {
    three_ranked();
    CatProfile p, q;
    CatApplyResult r;
    char err[128], text[600], set[CAT_SET_CODE], other[CAT_SET_CODE];
    CHECK(order_is("tailwind,step-counter,long-days"), "the fixture's order: the mods that are on, by rank");
    CHECK(cat_profile_from_rows(&p, "x") && p.order_count == 3 && !strcmp(p.order[0], "tailwind"), "the setup now has it");
    order_lines(&p, text, sizeof text);
    CHECK(!text[0], "the order as it is: nothing to say");

    char *file = cat_profile_write(&p);
    CHECK(file && strstr(file, "\"order\": [\"tailwind\", \"step-counter\", \"long-days\"]"), file);
    CHECK(cat_profile_parse(file, strlen(file), &q, err, sizeof err) && q.order_count == 3 && same_canonical(&p, &q), "file round trip");
    cat_profile_free(&q);
    free(file);

    // the same mods another way round: another set code, a diff, and an apply that puts them so
    cat_profile_set_code(&p, set);
    memcpy(p.order[0], "long-days\0", 10), memcpy(p.order[2], "tailwind\0", 9);
    CHECK(cat_profile_set_code(&p, other) && strcmp(set, other), "another order is another set code");
    order_lines(&p, text, sizeof text);
    CHECK(!strcmp(text, "1. Long Days;2. Step Counter;3. Tailwind;"), text);
    CHECK(cat_profile_apply(&p, &r) && !r.turned_on && !r.turned_off && cat_profile_apply_order(&p), "applied");
    cat_apply_result_free(&r);
    CHECK(order_is("long-days,step-counter,tailwind") && cat_row(cat_find("long-days"))->load_rank == 2 &&
          cat_row(cat_find("tailwind"))->load_rank == 7, "in that order, in the places they had");
    cat_profile_free(&p);

    // a mod that turns on: last by itself, so only another place for it is said
    three_ranked();
    CHECK(cat_profile_from_rows(&p, "x") && cat_profile_add_mod(&p, "far-grass", "", 1) >= 0 && cat_profile_add_order(&p, "far-grass"), "one more");
    order_lines(&p, text, sizeof text);
    CHECK(!text[0], "turned on and last: nothing to say");
    p.order_count = 0;
    static const char *const ids[] = {"tailwind", "far-grass", "ghost-mod", "step-counter", "long-days"};
    for (int i = 0; i < 5; i++) CHECK(cat_profile_add_order(&p, ids[i]), "an order");
    CHECK(cat_profile_add_order(&p, "step-counter") && p.order_count == 5, "one that is there already stays where it is");
    order_lines(&p, text, sizeof text);
    CHECK(!strncmp(text, "1. Tailwind;2. ", 14) && strstr(text, ";3. Step Counter;4. Long Days;") && !strstr(text, "ghost"), text);
    CHECK(cat_profile_apply(&p, &r) && r.turned_on == 1 && cat_profile_apply_order(&p) &&
          order_is("tailwind,far-grass,step-counter,long-days"), "turned on and put in its place");
    cat_apply_result_free(&r);
    cat_profile_free(&p);

    // no order (a file without one): the order now is left alone
    three_ranked();
    CHECK(cat_profile_from_rows(&p, "x"), "the setup");
    p.order_count = 0;
    order_lines(&p, text, sizeof text);
    CHECK(!text[0] && cat_profile_apply_order(&p) && order_is("tailwind,step-counter,long-days"), "without an order nothing moves");
    cat_profile_free(&p);

    // one mod with game files, or a mod the profile has off: no order worth a line in the text the set code is made from
    memset(&q, 0, sizeof q);
    cat_profile_add_mod(&q, "tailwind", "1.4.0", 1), cat_profile_add_mod(&q, "step-counter", "1.2.0", 0);
    cat_profile_add_order(&q, "tailwind"), cat_profile_add_order(&q, "step-counter");
    char *canon = cat_profile_canonical(&q);
    CHECK(canon && !strcmp(canon, "tailwind@1.4\n"), canon);
    free(canon);
    cat_profile_free(&q);
    fresh();
}

// One name, one profile: finding it whatever its case, saving over it, giving one another name.
// A file from elsewhere: as many settings as a mod can have, and one more, which refuses the file.
static void test_many_settings(void) {
    char *text = malloc(64 * (CATP_SETTINGS_MAX + 2)), err[128];
    for (int more = 0; more < 2; more++) {
        size_t at = (size_t)sprintf(text, "{\"format\":1,\"mods\":[{\"id\":\"a\",\"on\":true,\"settings\":{");
        for (int i = 0; i < CATP_SETTINGS_MAX + more; i++) at += (size_t)sprintf(text + at, "%s\"s%d\":\"i:1\"", i ? "," : "", i);
        at += (size_t)sprintf(text + at, "}}]}");
        CatProfile p;
        const int got = cat_profile_parse(text, at, &p, err, sizeof err);
        CHECK((got != 0) == !more, "the limit of settings of one mod");
        if (got) cat_profile_free(&p);
    }
    free(text);
}

static void test_names(const char *tmp) {
    char dir[600], path[800];
    snprintf(dir, sizeof dir, "%s/mod-profiles-names", tmp);
    cat_profiles_directory(dir);
    plat_file_mkdir_p(dir);
    snprintf(path, sizeof path, "%s/evening.json", dir);
    write_file(path, "{\"format\":1,\"id\":\"evening\",\"name\":\"\xd0\x92\xd0\xb5\xd1\x87\xd0\xb5\xd1\x80 One\",\"note\":\"mine\",\"saved\":\"2025-01-02\","
                     "\"mods\":[{\"id\":\"step-counter\",\"on\":true,\"settings\":{\"x\":\"b:1\"}}],\"order\":[\"step-counter\",\"tailwind\"]}");
    snprintf(path, sizeof path, "%s/%s.json", dir, CATP_BEFORE_ID);
    write_file(path, "{\"format\":1,\"name\":\"Before One\",\"mods\":[]}");
    CHECK(cat_profiles_reload() == 2, "two files");
    const int at = cat_profile_find_name("\xd0\xb2\xd0\x95\xd0\xa7\xd0\xb5\xd1\x80 oNE");
    CHECK(at >= 0 && !strcmp(cat_profile(at)->id, "evening"), "found whatever its case, Cyrillic too");
    CHECK(cat_profile_find_name("\xd0\x92\xd0\xb5\xd1\x87\xd0\xb5\xd1\x80") < 0 && cat_profile_find_name("") < 0, "not by a part of it");
    CHECK(cat_profile_find_name("Before One") < 0, "the rolling one is nobody's name");
    static const char *const devices[][2] = {{"Con", "con-2"}, {"LPT1", "lpt1-2"}, {"Lpt", "lpt"}, {"Console", "console"}};
    for (int i = 0; i < 4; i++) {
        CatProfile dev = {0};
        cat_text_copy(dev.name, sizeof dev.name, devices[i][0]);
        CHECK(cat_profile_save(&dev) && cat_profile_find(devices[i][1]) >= 0, devices[i][1]);
        cat_profile_free(&dev);
        CHECK(cat_profile_delete(devices[i][1]), "deleted again");
    }

    // saved over: the same file, the new setup
    fresh();
    CatProfile p;
    CHECK(cat_profile_from_rows(&p, "\xd0\xb2\xd0\xb5\xd1\x87\xd0\xb5\xd1\x80 one"), "the setup now");
    cat_text_copy(p.id, sizeof p.id, "evening");
    CHECK(cat_profile_save(&p) && cat_profile_count() == 2, "replaced, not added");
    const CatProfile *q = cat_profile(cat_profile_find("evening"));
    CHECK(q && q->mod_count == 9 && strcmp(q->saved, "2025-01-02") > 0, "the new setup, with today's date");
    cat_profile_free(&p);

    // spaces around a name are not part of it, a Japanese keyboard's wide one too; only spaces is no name
    CHECK(cat_profile_from_rows(&p, " \xe3\x80\x80\t Two  words \xc2\xa0\xe3\x80\x80 "), "with spaces around");
    CHECK(cat_profile_save(&p) && !strcmp(p.name, "Two  words") && !strcmp(p.id, "two-words"), "saved without them");
    CHECK(cat_profile_find("two-words") >= 0 && !strcmp(cat_profile(cat_profile_find("two-words"))->name, "Two  words"), "and so in the file");
    CHECK(cat_profile_find_name("\xe3\x80\x80two  WORDS ") == cat_profile_find("two-words"), "found with them");
    CHECK(cat_profile_find_name(" \xe3\x80\x80 ") < 0, "spaces find nothing");
    cat_profile_free(&p);
    CHECK(cat_profile_rename("two-words", " \xe3\x80\x80 ") == CATP_RENAME_FAILED, "no rename to only spaces");
    CHECK(cat_profile_rename("two-words", "  evening ONE\xe3\x80\x80") == CATP_RENAME_OK &&
          !strcmp(cat_profile(cat_profile_find("two-words"))->name, "evening ONE"), "renamed without them");
    CHECK(cat_profile_delete("two-words") && cat_profile_from_rows(&p, " \xe3\x80\x80"), "a name of only spaces");
    const int had = cat_profile_count();
    CHECK(!cat_profile_save(&p) && cat_profiles_reload() == had && !p.id[0], "is not saved");
    cat_profile_free(&p);
    // one written by hand with a space at its end is still found by its name
    snprintf(path, sizeof path, "%s/hand.json", dir);
    write_file(path, "{\"format\":1,\"name\":\"By hand \",\"mods\":[]}");
    cat_profiles_reload();
    CHECK(cat_profile_find_name("by hand") == cat_profile_find("hand") && cat_profile_find("hand") >= 0, "a file's own spaces");
    CHECK(cat_profile_delete("hand"), "gone again");

    // a name that would make the rolling one's id gets another, so no apply writes over it
    CHECK(cat_profile_delete(CATP_BEFORE_ID) && cat_profile_from_rows(&p, "Before apply!") && cat_profile_save(&p), "a name like the rolling one's id");
    CHECK(!strcmp(p.id, "before-apply-2") && cat_profile_find_name("before APPLY!") >= 0, p.id);
    cat_profile_free(&p);
    CatProfile kept = {0};
    CHECK(cat_profile_from_rows(&kept, "Before X") && cat_profile_keep_before(&kept, "n") && cat_profile_find_name("Before apply!") >= 0, "still there after an apply");

    // as many as there is room for: a new one is refused and not lost, one that is there can be saved over and renamed, and the rolling one has its place
    CHECK(cat_profile_delete(CATP_BEFORE_ID), "without it");
    char n[24];
    for (int i = cat_profile_count(); i < CATP_MAX; i++) {
        CHECK(!cat_profiles_full(), "room");
        snprintf(n, sizeof n, "a%02d", i);
        CHECK(cat_profile_from_rows(&p, n) && cat_profile_save(&p), n);
        cat_profile_free(&p);
    }
    CHECK(cat_profiles_full() && cat_profile_count() == CATP_MAX && cat_profile_from_rows(&p, "Zed"), "full");
    snprintf(path, sizeof path, "%s/zed.json", dir);
    CHECK(!cat_profile_save(&p) && !plat_file_exists(path), "no more: said, and nothing written");
    cat_text_copy(p.id, sizeof p.id, "a10"), cat_text_copy(p.name, sizeof p.name, "a10");
    CHECK(cat_profile_save(&p) && cat_profile_rename("a10", "b10") == CATP_RENAME_OK, "saved over, renamed");
    cat_profile_free(&p);
    CHECK(cat_profile_from_rows(&kept, "Before X") && cat_profile_keep_before(&kept, "n") && cat_profile_find(CATP_BEFORE_ID) >= 0 &&
          cat_profile_count() == CATP_MAX + 1, "the way back beside them");
    write_file(path, "{\"format\":1,\"name\":\"Zed\",\"mods\":[]}");
    CHECK(cat_profiles_reload() == CATP_MAX + 1 && cat_profile_find(CATP_BEFORE_ID) >= 0, "and with a file too many");
    plat_file_delete(path), cat_profiles_reload();
    for (int i = 0; i < CATP_MAX; i++) {
        snprintf(n, sizeof n, "a%02d", i);
        cat_profile_delete(n);
    }
    cat_profile_delete("before-apply-2");

    // another name: the file and the date stay
    snprintf(path, sizeof path, "%s/evening.json", dir);
    write_file(path, "{\"format\":1,\"id\":\"evening\",\"name\":\"Evening\",\"note\":\"mine\",\"saved\":\"2025-01-02\","
                     "\"mods\":[{\"id\":\"step-counter\",\"on\":true,\"settings\":{\"x\":\"b:1\"}}],\"order\":[\"step-counter\",\"tailwind\"]}");
    snprintf(path, sizeof path, "%s/other.json", dir);
    write_file(path, "{\"format\":1,\"name\":\"Other\",\"mods\":[]}");
    cat_profiles_reload();
    CHECK(cat_profile_rename("evening", "OTHER") == CATP_RENAME_USED, "a name in use is refused");
    CHECK(!strcmp(cat_profile(cat_profile_find("evening"))->name, "Evening"), "and nothing changed");
    CHECK(cat_profile_rename("evening", "Late drive") == CATP_RENAME_OK && cat_profile_count() == 3, "renamed");
    q = cat_profile(cat_profile_find("evening"));
    CHECK(q && !strcmp(q->name, "Late drive") && !strcmp(q->saved, "2025-01-02") && !strcmp(q->note, "mine") && q->mod_count == 1 &&
          q->setting_count == 1 && q->order_count == 2, "the rest of it is as it was");
    CHECK(cat_profile_rename("evening", "late DRIVE") == CATP_RENAME_OK, "its own name in other letters");
    CHECK(cat_profile_rename("evening", "") == CATP_RENAME_FAILED && cat_profile_rename("ghost", "x") == CATP_RENAME_FAILED &&
          cat_profile_rename(CATP_BEFORE_ID, "Mine") == CATP_RENAME_FAILED, "no name, no profile, the rolling one");
}

// Going back keeps the setup in use in its place, so going back again returns to it.
static void test_back_and_forth(const char *tmp) {
    char dir[600], name[CAT_NAME], note[CAT_LINE];
    snprintf(dir, sizeof dir, "%s/mod-profiles-swap", tmp);
    cat_profiles_directory(dir);
    cat_profiles_reload();
    fresh();
    CatProfile old = {0};
    cat_profile_add_mod(&old, "tailwind", "", 1);
    cat_profile_before_texts("evening", "Evening", name, sizeof name, note, sizeof note);
    CHECK(!strcmp(name, "Before Evening") && !strcmp(note, "Saved before you applied \"Evening\""), name);
    cat_text_copy(old.name, sizeof old.name, name);
    CHECK(cat_profile_keep_before(&old, note), "a way back to tailwind alone");
    for (int round = 0; round < 3; round++) {
        const CatProfile *back = cat_profile(cat_profile_find(CATP_BEFORE_ID));
        cat_profile_before_texts(back->id, back->name, name, sizeof name, note, sizeof note);
        CHECK(!strcmp(name, "Before going back") && !strcmp(note, "Saved before you went back"), name);
        CatProfile now;
        CatApplyResult r;
        const int was = on_count();
        CHECK(cat_profile_from_rows(&now, name) && cat_profile_apply(back, &r), "back");
        cat_apply_result_free(&r);
        CHECK(cat_profile_keep_before(&now, note) && cat_profile_count() == 1, "one rolling profile");
        CHECK(is_on("tailwind") && (round % 2 ? on_count() > 1 : on_count() == 1), "the other setup");
        CHECK(cat_profile(0)->mod_count == was, "and the one it was");
    }
}

// Settings of a script mod that did not start in this run: the page is not known, only its file (runtime/mod_settings.c).
static void lua_status(const char *id, int status) {
    static ModView v;
    memset(&v, 0, sizeof v);
    snprintf(v.id, sizeof v.id, "%s", id);
    v.status = status;
    mod_ui_publish(&v);
}
static void settings_file(const char *tmp, const char *id, char *out, size_t cap) {
    char path[800];
    uint64_t n = 0;
    snprintf(path, sizeof path, "%s/mod-settings/%s.ini", tmp, id);
    uint8_t *t = plat_file_read(path, &n);
    snprintf(out, cap, "%.*s", (int)n, t ? (const char *)t : "");
    free(t);
}
// A script that starts as soon as its mod is on reads its settings file then: the setup's values are in it before the switch.
static const char *switch_tmp;
static char at_switch[600];
static int on_switch(const CatRow *r, int on) {
    if (on && !strcmp(r->id, "photo-plus")) settings_file(switch_tmp, "photo-plus", at_switch, sizeof at_switch);
    return 0;
}
static void test_at_once(const char *tmp) {
    static const CatSource source = {.set_on = on_switch};
    const CatSource *const was = g_source;
    const char *const file = "version=1\nspeed=i:2\n";
    char dir[700], path[900], said[600];
    snprintf(dir, sizeof dir, "%s/mod-settings", tmp);
    plat_file_mkdir_p(dir);
    mod_ui_reset(dir);
    fresh();
    CatRow *plus = &g_rows[cat_find("photo-plus")];
    for (int i = 0; i < g_setting_count; i++)
        if (&g_rows[g_settings[i].row] == plus) memmove(&g_settings[i], &g_settings[i + 1], (size_t)(--g_setting_count - i) * sizeof *g_settings), i--;
    plus->applies = CAT_APPLIES_LIVE, plus->on = 0, plus->need_count = 0, plus->health = CAT_HEALTH_OK;
    snprintf(path, sizeof path, "%s/photo-plus.ini", dir);
    write_file(path, file);
    switch_tmp = tmp, g_source = &source;

    CatProfile p = {0}, back;
    cat_profile_from_rows(&p, "Mine");
    cat_profile_add_mod(&p, "photo-plus", "", 1), cat_profile_add_setting(&p, "speed", "i:5");
    CatDiff d;
    CHECK(cat_profile_diff(&p, &d) && cat_diff_count(&d, CATD_SETTING_START) == 1 && !cat_diff_count(&d, CATD_SETTING_LATER) &&
          !cat_diff_count(&d, CATD_NEXT_START), "nothing of it waits for a restart");
    CHECK(!strcmp(menu_text(cat_diff_heading(CATD_SETTING_START)), menu_text(cat_diff_heading(CATD_SETTING))), "its heading");
    cat_diff_free(&d);
    CHECK(cat_profile_before(&back, "Before", &p), "the way back");
    CatApplyResult r;
    CHECK(cat_profile_apply(&p, &r) && plus->on && !r.failed && !r.later && !r.count, "applied");
    CHECK(!strcmp(at_switch, "version=1\nspeed=i:5\n"), at_switch);
    cat_apply_message(&r, "Mine", 0, said, sizeof said);
    CHECK(!strcmp(said, "Applied \"Mine\"."), said);
    cat_apply_result_free(&r), cat_profile_free(&p);

    // the same with a setup's own copy of the file
    at_switch[0] = 0, plus->on = 0;
    CatProfileMod *m = NULL;
    for (int i = 0; i < back.mod_count; i++)
        if (!strcmp(back.mods[i].id, "photo-plus")) m = &back.mods[i];
    CHECK(m != NULL && back.file_count == 1, "it is in the way back, with its file");
    if (m) m->on = 1;
    CHECK(cat_profile_apply(&back, &r) && plus->on && !r.failed, "back");
    CHECK(!strcmp(at_switch, file), at_switch);
    cat_apply_result_free(&r), cat_profile_free(&back);
    g_source = was;
    plat_file_delete(path);
}

static void test_later(const char *tmp) {
    char dir[700], path[900], text[600], said[600];
    snprintf(dir, sizeof dir, "%s/mod-settings", tmp);
    plat_file_mkdir_p(dir);
    mod_ui_reset(dir);
    fresh();
    // the fixture gives it a page; one that has not run has none
    for (int i = 0; i < g_setting_count; i++)
        if (!strcmp(g_rows[g_settings[i].row].id, "photo-plus")) {
            memmove(&g_settings[i], &g_settings[i + 1], (size_t)(--g_setting_count - i) * sizeof *g_settings);
            i--;
        }
    lua_status("photo-plus", MOD_DISABLED);
    g_rows[cat_find("photo-plus")].applies = CAT_APPLIES_RESTART;   // a script that only a start of the game sets up
    lua_status("step-counter", MOD_LOADED);
    g_rows[cat_find("step-counter")].flags |= CAT_F_LUA;
    snprintf(path, sizeof path, "%s/photo-plus.ini", dir);
    write_file(path, "version=1\nspeed=i:2\nlens=e:wide\n");

    CatProfile p = {0};
    for (int i = 0; i < cat_count(); i++)
        if (cat_row(i)->on || !strcmp(cat_row(i)->id, "photo-plus") || !strcmp(cat_row(i)->id, "pose-kit")) {
            cat_profile_add_mod(&p, cat_row(i)->id, "", 1);
            if (!strcmp(cat_row(i)->id, "tailwind")) cat_profile_add_setting(&p, "fired", "big");
            if (!strcmp(cat_row(i)->id, "photo-plus")) cat_profile_add_setting(&p, "start_speed", "i:5"), cat_profile_add_setting(&p, "speed", "i:2");
        }
    CatDiff d;
    CHECK(cat_profile_diff(&p, &d), "diff");
    CHECK(cat_diff_count(&d, CATD_SETTING_LATER) == 2 && !cat_diff_count(&d, CATD_SETTING), "the new value, and one the profile does not have");
    char line[300] = "";
    for (int i = 0; i < d.count; i++) {
        const CatDiffEntry *e = &d.e[i];
        if (e->kind != CATD_SETTING_LATER) continue;
        cat_diff_line(e, line, sizeof line);
        if (!strcmp(e->key, "start_speed")) CHECK(!strcmp(e->from, "") && !strcmp(line, "Photo Mode Plus: Start speed: i:5"), line);
        else CHECK(!strcmp(e->key, "lens") && !strcmp(line, "Photo Mode Plus: Lens: e:wide -> default"), line);
    }
    CHECK(!strcmp(menu_text(cat_diff_heading(CATD_SETTING_LATER)), "Changes settings after a restart"), "its heading");
    cat_diff_free(&d);

    CatApplyResult r;
    CHECK(cat_profile_apply(&p, &r) && is_on("photo-plus") && !r.failed, "apply");
    CHECK(!r.count && r.later == 2 && r.later_mods == 1 && !strcmp(r.later_name[0], "Photo Mode Plus"), "nothing for the caller to write; later: one mod");
    settings_file(tmp, "photo-plus", text, sizeof text);
    CHECK(!strcmp(text, "version=1\nstart_speed=i:5\nspeed=i:2\n"), text);
    snprintf(path, sizeof path, "%s/photo-plus.ini.bak", dir);
    CHECK(plat_file_exists(path), "the file that lost a value is kept beside it");
    cat_apply_message(&r, "Mine", 0, said, sizeof said);
    CHECK(!strcmp(said, "Applied \"Mine\". Used after a restart: the settings of Photo Mode Plus."), said);
    r.missing = 1;
    cat_text_copy(r.missing_name[0], CAT_NAME, "Far grass");
    cat_apply_message(&r, "Mine", 0, said, sizeof said);
    CHECK(!strcmp(said, "Applied \"Mine\". Not installed, so left out: Far grass. Used after a restart: the settings of Photo Mode Plus."), said);
    cat_apply_result_free(&r);
    CHECK(cat_profile_diff(&p, &d) && !cat_diff_count(&d, CATD_SETTING_LATER), "applied: no difference left");
    cat_diff_free(&d);

    // saving it and an apply elsewhere keep the values
    CatProfile now;
    CHECK(cat_profile_from_rows(&now, "now"), "the setup now");
    char *canon = cat_profile_canonical(&now);
    CHECK(canon && strstr(canon, "photo-plus@1.3:speed=i%3a2,start_speed=i%3a5\n"), canon);
    snprintf(path, sizeof path, "%s/photo-plus.ini", dir);
    plat_file_delete(path);
    CHECK(cat_profile_apply(&now, &r) && r.later == 2, "applied again");
    cat_apply_result_free(&r);
    settings_file(tmp, "photo-plus", text, sizeof text);
    CHECK(strstr(text, "start_speed=i:5\n") && strstr(text, "\nspeed=i:2\n"), text);
    free(canon);
    cat_profile_free(&now);

    // a profile that has the mod but no setting of it: the file stays as it is
    CatProfile bare = {0};
    cat_profile_add_mod(&bare, "photo-plus", "", 1);
    CHECK(cat_profile_diff(&bare, &d) && !cat_diff_count(&d, CATD_SETTING_LATER), "nothing changes");
    cat_diff_free(&d);
    // and the message says so
    CHECK(cat_profile_apply(&bare, &r) && r.kept == 1 && !r.later, "its own settings stay");
    cat_apply_message(&r, "Mine", 0, said, sizeof said);
    CHECK(!strcmp(said, "Applied \"Mine\". Photo Mode Plus: your own settings were kept."), said);
    r.kept = 5, r.missing = 1, r.later_mods = 1;
    for (int i = 1; i < CATP_MISSING_NAMED; i++) cat_text_copy(r.kept_name[i], CAT_NAME, i == 1 ? "Step Counter" : "Tailwind");
    cat_text_copy(r.missing_name[0], CAT_NAME, "Far grass");
    cat_text_copy(r.later_name[0], CAT_NAME, "Pose Kit");
    cat_apply_message(&r, "Mine", 0, said, sizeof said);
    CHECK(!strcmp(said, "Applied \"Mine\". Not installed, so left out: Far grass. Used after a restart: the settings of Pose Kit. "
                        "Photo Mode Plus, Step Counter, Tailwind and 2 more: your own settings were kept."), said);
    for (int i = 0; i < 5; i++) cat_apply_kept_off(&r, i < 3 ? "Night Script" : "Pose Kit");   // one call a setting, a mod's in a row
    CHECK(r.off == 2, "each mod once");
    r.kept = r.missing = r.later_mods = 0;
    cat_apply_message(&r, "Mine", 0, said, sizeof said);
    CHECK(!strcmp(said, "Applied \"Mine\". Saved for when they are on again: the settings of Night Script, Pose Kit."), said);
    // the longest names, in every language: every sentence to its end
    char full[CAT_APPLY_SAID], wide[CAT_NAME];
    for (int i = 0; i + 1 < CAT_NAME; i += 2) memcpy(wide + i, "\xd0\x96", 2);
    wide[CAT_NAME - 1] = 0;
    for (int i = 0; i < CATP_MISSING_NAMED; i++)
        memcpy(r.kept_name[i], wide, CAT_NAME), memcpy(r.missing_name[i], wide, CAT_NAME), memcpy(r.later_name[i], wide, CAT_NAME), memcpy(r.off_name[i], wide, CAT_NAME);
    r.kept = r.missing = r.later_mods = r.off = 99;
    for (text_language = 0; text_language < TEXT_LANGUAGES; text_language++) {
        const char *last = strstr(menu_text(UI_CAT_ORDER_KEPT), "%s") + 2;
        cat_apply_message(&r, wide, 99, full, sizeof full);
        CHECK(strlen(full) > strlen(last) && !strcmp(full + strlen(full) - strlen(last), last), full);
    }
    text_language = 0;
    cat_apply_result_free(&r);
    cat_profile_free(&bare);
    // nothing to say: listed as off, at another major version, not turned on, or a file without a value
    cat_profile_add_mod(&bare, "photo-plus", "", 0);
    CHECK(cat_profile_apply(&bare, &r) && !r.kept, "off");
    cat_apply_result_free(&r), cat_profile_free(&bare);
    cat_profile_add_mod(&bare, "photo-plus", "9.0.0", 1);
    CHECK(cat_profile_apply(&bare, &r) && !r.kept, "left as it is: another version");
    cat_apply_result_free(&r), cat_profile_free(&bare);
    CatRow *plus = &g_rows[cat_find("photo-plus")];
    const int health = plus->health;
    plus->health = CAT_HEALTH_BLOCKED;
    cat_profile_add_mod(&bare, "photo-plus", "", 1);
    CHECK(cat_profile_apply(&bare, &r) && !is_on("photo-plus") && r.failed && !r.kept, "refused");
    cat_apply_result_free(&r);
    plus->health = health;
    char own[600];
    settings_file(tmp, "photo-plus", own, sizeof own);
    snprintf(path, sizeof path, "%s/photo-plus.ini", dir);
    write_file(path, "version=1\n");
    CHECK(cat_profile_apply(&bare, &r) && is_on("photo-plus") && !r.kept, "no value in the file");
    cat_apply_result_free(&r);
    plat_file_delete(path);
    CHECK(cat_profile_apply(&bare, &r) && !r.kept, "no file");
    cat_apply_result_free(&r);
    write_file(path, own);
    cat_profile_free(&bare);

    // values nobody could store are changes that could not be made: a line break would add a line of its own
    CatProfile bad = {0};
    cat_profile_add_mod(&bad, "photo-plus", "", 1);
    cat_profile_add_setting(&bad, "speed", "i:3\nstart_speed=i:9");
    cat_profile_add_setting(&bad, "lens", "e:tele");
    CHECK(cat_profile_apply(&bad, &r) && r.failed == 1 && r.later >= 1, "one refused");
    cat_apply_result_free(&r);
    settings_file(tmp, "photo-plus", text, sizeof text);
    CHECK(!strstr(text, "i:9") && strstr(text, "lens=e:tele\n"), text);
    cat_profile_free(&bad);

    // more than a settings file takes: nothing is written, and all of it counts as not made
    CatProfile much = {0};
    cat_profile_add_mod(&much, "photo-plus", "", 1);
    char key[32], value[CAT_NAME] = "e:";
    memset(value + 2, 'x', sizeof value - 3);
    for (int i = 0; i < 60; i++) snprintf(key, sizeof key, "k%d", i), cat_profile_add_setting(&much, key, value);
    char before[600];
    settings_file(tmp, "photo-plus", before, sizeof before);
    CHECK(cat_profile_apply(&much, &r), "apply ends");
    if (r.failed < 60) printf("failed %d later %d settings %d on %d\n", r.failed, r.later, much.setting_count, is_on("photo-plus"));
    CHECK(r.failed >= 60 && !r.later, "too much for the file");
    cat_apply_result_free(&r);
    settings_file(tmp, "photo-plus", text, sizeof text);
    CHECK(!strcmp(text, before), "the file as it was");
    cat_profile_free(&much);

    // mods that aren't here: their values wait in their files, whatever is installed for them; one without values, and one that is off,
    // leave theirs alone
    CatProfile far = {0};
    cat_profile_add_mod(&far, "not-here", "1.2", 1);
    cat_profile_add_setting(&far, "speed", "i:7"), cat_profile_add_setting(&far, "list", "e:auto"), cat_profile_add_setting(&far, "XCX_OLD", "1");
    cat_profile_add_mod(&far, "nor-this", "", 1);
    cat_profile_add_mod(&far, "off-there", "", 0);
    cat_profile_add_setting(&far, "speed", "i:7");
    snprintf(path, sizeof path, "%s/not-here.ini", dir);
    write_file(path, "version=1\nspeed=i:1\nmine=i:3\n");
    snprintf(path, sizeof path, "%s/nor-this.ini", dir);
    write_file(path, "version=1\nspeed=i:1\n");
    static const char coming[1][CAT_ID] = {"not-here"};
    CHECK(cat_profile_apply_but(&far, coming, 1, &r) && r.missing == 1 && !strcmp(r.missing_name[0], "nor-this") && !r.failed, "the one on its way is not missing");
    cat_apply_result_free(&r);
    settings_file(tmp, "not-here", text, sizeof text);
    CHECK(!strcmp(text, "version=1\nspeed=i:7\nlist=e:auto\n"), text);
    snprintf(path, sizeof path, "%s/not-here.ini.bak", dir);
    CHECK(plat_file_exists(path), "the values it had are kept beside it");
    settings_file(tmp, "nor-this", text, sizeof text);
    CHECK(!strcmp(text, "version=1\nspeed=i:1\n"), text);
    snprintf(path, sizeof path, "%s/off-there.ini", dir);
    CHECK(!plat_file_exists(path), "off in the setup: nothing written");
    cat_profile_free(&far);

    // ids in a profile's file that would lead out of the folder: nothing written
    static const char *const out_of_it[] = {"../outside", "..\\outside2", "/outside3", "x:outside4"};
    for (int i = 0; i < 4; i++) {
        const ModStoredValue v = {"speed", "i:7"};
        CHECK(mod_settings_replace(out_of_it[i], &v, 1) == -1, out_of_it[i]);
    }
    CatProfile stray = {0};
    cat_profile_add_mod(&stray, "../outside", "", 1), cat_profile_add_setting(&stray, "speed", "i:7");
    cat_profile_apply(&stray, &r);
    cat_apply_result_free(&r), cat_profile_free(&stray);
    // settings for a mod that isn't here, which can't be kept (a folder has the file's name): they count
    snprintf(path, sizeof path, "%s/no-room.ini", dir);
    plat_file_mkdir_p(path);
    CatProfile lost = {0};
    cat_profile_add_mod(&lost, "no-room", "", 1), cat_profile_add_setting(&lost, "speed", "i:7"), cat_profile_add_setting(&lost, "far", "i:2");
    CHECK(cat_profile_apply(&lost, &r) && r.missing == 1, "applied without it");
    const int with = r.failed;
    cat_apply_result_free(&r), plat_fs_rmdir(path);
    CHECK(cat_profile_apply(&lost, &r) && with == r.failed + 2, "settings that could not be kept are said");
    cat_apply_result_free(&r), cat_profile_free(&lost), plat_file_delete(path);
    snprintf(path, sizeof path, "%s/outside.ini", tmp);
    CHECK(!plat_file_exists(path), "a setup wrote outside the settings folder");

    // a mod whose page is known: a value for a setting it no longer has could not be used, unless its file has it so already
    CatProfile gone = {0};
    cat_profile_add_mod(&gone, "tailwind", "", 1);
    cat_profile_add_setting(&gone, "removed", "b:1");
    cat_profile_add_mod(&gone, "step-counter", "", 1);
    cat_profile_add_setting(&gone, "removed", "b:1");
    CHECK(cat_profile_apply(&gone, &r) && r.failed == 2, "two settings that are gone");
    cat_apply_result_free(&r);
    snprintf(path, sizeof path, "%s/tailwind.ini", dir);
    write_file(path, "version=1\nremoved=b:1\n");
    CHECK(cat_profile_apply(&gone, &r) && r.failed == 1, "one of them is in the file, kept for the mod's other version");
    cat_apply_result_free(&r);
    cat_profile_free(&gone);
    cat_profile_free(&p);
    mod_ui_reset(NULL);
    fresh();
}

// Applying a setup and then "Before": every settings file is byte for byte what it was, of a mod that is on, one that is off and one
// that isn't installed; also when the game was closed in between.
static const char *const kKept[] = {"photo-plus", "pose-kit", "not-here", "had-none"};
static const char *const kBytes[] = {"version=1\r\nspeed=i:2\r\nlens=e:wide\r\nold=s:x\r\n", "version=1\n\npose=i:4\n", "version=1\nmine=i:3\nspeed=i:1", ""};
static void kept_files(const char *tmp) {
    for (int i = 0; i < 4; i++) {
        char path[900];
        snprintf(path, sizeof path, "%s/mod-settings/%s.ini", tmp, kKept[i]);
        if (kBytes[i][0]) write_file(path, kBytes[i]);
        else plat_file_delete(path);
    }
}
static void same_files(const char *tmp, const char *what, int same) {
    int as_was = 0;
    for (int i = 0; i < 4; i++) {
        char text[600], path[900];
        settings_file(tmp, kKept[i], text, sizeof text);
        snprintf(path, sizeof path, "%s/mod-settings/%s.ini", tmp, kKept[i]);
        const int ok = !strcmp(text, kBytes[i]) && plat_file_exists(path) == (kBytes[i][0] != 0);
        if (same && !ok) printf("%s is now: %s\n", kKept[i], text);
        as_was += ok;
    }
    CHECK(as_was == (same ? 4 : 0), what);
}
static void test_way_back(const char *tmp) {
    char dir[700];
    CatApplyResult r;
    CatDiff d;
    snprintf(dir, sizeof dir, "%s/mod-profiles-way-back", tmp);
    cat_profiles_directory(dir);
    cat_profiles_reload();
    snprintf(dir, sizeof dir, "%s/mod-settings", tmp);
    plat_file_mkdir_p(dir);
    mod_ui_reset(dir);
    fresh();
    for (int k = 0; k < 2; k++)   // two scripts that have not run: one is on, one is off
        for (int i = 0; i < g_setting_count; i++)
            if (!strcmp(g_rows[g_settings[i].row].id, kKept[k])) {
                memmove(&g_settings[i], &g_settings[i + 1], (size_t)(--g_setting_count - i) * sizeof *g_settings);
                i--;
            }
    lua_status("photo-plus", MOD_DISABLED), lua_status("pose-kit", MOD_DISABLED);
    g_rows[cat_find("photo-plus")].flags |= CAT_F_LUA, g_rows[cat_find("pose-kit")].flags |= CAT_F_LUA;
    g_rows[cat_find("photo-plus")].on = 1, g_rows[cat_find("pose-kit")].on = 0;
    g_rows[cat_find("tailwind")].on = 0;   // off, with a page
    setting("tailwind", "camera", "follow", "stay");
    kept_files(tmp);
    CatProfile p = {0}, copy, before;
    for (int i = 0; i < 4; i++) {
        cat_profile_add_mod(&p, kKept[i], "", 1);
        cat_profile_add_setting(&p, "speed", "i:7");
    }
    cat_profile_add_mod(&p, "tailwind", "", 0);
    CHECK(cat_profile_diff(&p, &d) && find_entry(&d, CATD_SETTING_LATER, "not-here") && find_entry(&d, CATD_SETTING_LATER, "not-here")->row == -1 &&
          !find_entry(&d, CATD_SETTING_LATER, "had-none"), "the box says that the kept settings of a mod that isn't here change");
    cat_diff_free(&d);
    const int pose_on = is_on("pose-kit");
    for (int again = 0; again < 3; again++) {
        CHECK(cat_profile_before(&before, "Before p", &p), "the way back holds everything");
        const char *camera = value_in(&before, mod_of(&before, "tailwind"), "camera");
        CHECK(camera && !strcmp(camera, "follow") && !mod_of(&before, "tailwind")->on, "the values of a mod that is off, too");
        CHECK(cat_profile_keep_first(&before, "n", &p), "saved first");
        CHECK(cat_profile_apply(&p, &r), "applied");
        cat_apply_result_free(&r);
        CHECK(!cat_profile_files_back(&p, 0) && cat_profile_kept(), "p has no files of its own");
        same_files(tmp, "the setup's values are in all four", 0);
        cat_profiles_reload();   // the game was closed here
        const int at = cat_profile_find(CATP_BEFORE_ID);
        CHECK(at >= 0 && cat_profile_copy(cat_profile(at), &copy), "there after a restart");
        CHECK(cat_profile_diff(&copy, &d) && find_entry(&d, CATD_SETTING_LATER, "not-here"), "the box says so of the way back too");
        cat_diff_free(&d);
        CHECK(cat_profile_before(&before, "Before before", &copy) && cat_profile_keep_first(&before, "n", &copy), "and a way back from that");
        if (again == 1) {   // closed before it was applied: the first way back still stands
            cat_profiles_reload();
            CHECK(cat_profile_count() == 1 && !strcmp(cat_profile(0)->name, "Before p"), "a kill loses no way back");
        }
        CHECK(cat_profile_apply(&copy, &r), "back");
        cat_apply_result_free(&r);
        CHECK(!cat_profile_files_back(&copy, 0) && cat_profile_kept(), "the files too");
        same_files(tmp, "byte for byte as they were", 1);
        CHECK(is_on("photo-plus") && is_on("pose-kit") == pose_on, "on and off as they were");
        CHECK(cat_profile_count() == 1 && !strcmp(cat_profile(0)->name, "Before before"), "the two have swapped");
        cat_profile_free(&copy);
    }
    // a settings folder that can't be written: said, before anything is applied
    snprintf(dir, sizeof dir, "%s/mod-profiles-no-folder", tmp);
    write_file(dir, "a file");
    cat_profiles_directory(dir);
    CHECK(cat_profile_before(&before, "Before p", &p) && !cat_profile_keep_first(&before, "n", &p), "it can't be saved");
    cat_profile_free(&p);
    mod_ui_reset(NULL);
    fresh();
}

// A mod that is on and not in the setup, but needed by one the setup has the library bring, stays on; one that is off goes on and is named.
static void test_needed_by_library(void) {
    CatDiff d;
    fresh();
    CatProfile p = {0};
    const int lib = cat_find("photo-plus"), kit = cat_find("pose-kit");
    g_rows[lib].on = 0, g_rows[lib].flags |= CAT_F_AVAILABLE, g_rows[lib].unmet[0] = 0;
    cat_profile_add_mod(&p, "photo-plus", "", 1);
    for (int on = 0; on < 2; on++) {
        g_rows[kit].on = on;
        CHECK(cat_profile_diff(&p, &d), "diff");
        const CatDiffEntry *e = find_entry(&d, CATD_TURN_ON, "pose-kit");
        CHECK(!find_entry(&d, CATD_TURN_OFF, "pose-kit"), "never said to go off");
        CHECK(on ? !e : e && !strcmp(e->to, "needed"), "named as going on");
        cat_diff_free(&d);
    }
    cat_profile_add_mod(&p, "pose-kit", "", 0);
    CHECK(cat_profile_diff(&p, &d) && find_entry(&d, CATD_TURN_OFF, "pose-kit"), "the setup's own word is off");
    cat_diff_free(&d);
    cat_profile_free(&p);
    fresh();
}

// The game around the settings files, with the real runtime/mod_settings.c: two script mods and two with a page in mod.json, one of
// each here from the first, one of each only after the setup brought it. A page is read at a start, and saved by whoever has it.
enum { G_SCRIPT, G_DATA, G_NEW_SCRIPT, G_NEW_DATA, G_MODS };
static const char *const kGame[G_MODS] = {"photo-plus", "mira-weather", "fp-camera", "sharper-skells"};
static const char *const kFirst[G_MODS] = {"version=1\r\nspeed=i:2\r\nlens=e:wide\r\nold=s:x\r\n", "version=1\n\nlens=e:wide\npace=i:4\n", "version=1\nspeed=i:3", ""};
static struct { ModView view; int here, page, wrote; } game[G_MODS];   // wrote: a script that has run, and saved its page
// "speed" was "pace" in an older version of each (mod_was).
static ModWas *was_open(const ModView *page, int quiet) { (void)quiet; return (ModWas *)page; }
static void was_close(ModWas *w) { (void)w; }
static int was_value(const ModWas *w, const ModView *page, int field, const char *key, const char *text, int *value, int *fits) {
    (void)w;
    if (strcmp(key, "pace") || strcmp(page->fields[field].id, "speed") || strncmp(text, "i:", 2)) return 0;
    return *value = atoi(text + 2), *fits = 1;
}
static int was_named(const ModWas *w, const char *key) { return (void)w, !strcmp(key, "pace"); }
static const ModSettingsNames kWas = {.open = was_open, .close = was_close, .value = was_value, .named = was_named};
static int g_script(int i) { return i == G_SCRIPT || i == G_NEW_SCRIPT; }
static int game_page(const CatRow *r, ModView *out) {
    for (int i = 0; i < G_MODS; i++)
        if (!strcmp(kGame[i], r->id) && game[i].page) return *out = game[i].view, 1;
    return 0;
}
static const CatSource kGameSource = {.take = no_take, .set_on = lib_set_on, .page = game_page};
static void stored_text(const ModField *f, int v, char *out) {
    if (f->type == MOD_ENUM) snprintf(out, CAT_NAME, "e:%s", f->options[v].id);
    else snprintf(out, CAT_NAME, "i:%d", v);
}
static void game_rows(void) {   // the settings as the pages have them now
    for (int i = 0; i < G_MODS; i++) {
        const int row = cat_find(kGame[i]);
        g_rows[row].flags = (g_script(i) ? CAT_F_LUA : CAT_F_DATA) | (game[i].here ? 0 : CAT_F_AVAILABLE);
        g_rows[row].need_count = g_rows[row].conflict_count = 0;
        if (g_script(i)) g_rows[row].applies = CAT_APPLIES_RESTART;
        for (int s = 0; s < g_setting_count; s++)
            if (g_settings[s].row == row) memmove(&g_settings[s], &g_settings[s + 1], (size_t)(--g_setting_count - s) * sizeof *g_settings), s--;
        for (int f = 0; game[i].page && f < game[i].view.field_count; f++) {
            CatSetting *c = &g_settings[g_setting_count++];
            memset(c, 0, sizeof *c);
            c->row = row;
            cat_text_copy(c->key, sizeof c->key, game[i].view.fields[f].id);
            stored_text(&game[i].view.fields[f], game[i].view.fields[f].value, c->stored);
            stored_text(&game[i].view.fields[f], game[i].view.fields[f].default_value, c->def);
        }
    }
}
static void game_start(const char *dir) {
    mod_ui_reset(dir);
    for (int i = 0; i < G_MODS; i++) {
        ModView *v = &game[i].view;
        const CatRow *r = cat_row(cat_find(kGame[i]));
        memset(v, 0, sizeof *v);
        snprintf(v->id, sizeof v->id, "%s", kGame[i]);
        game[i].page = game[i].here && (!g_script(i) || r->on);
        game[i].wrote |= game[i].page && g_script(i);
        v->status = game[i].page ? MOD_LOADED : MOD_DISABLED;
        if (game[i].page) {
            v->field_count = 2;
            v->fields[0] = (ModField){.id = "speed", .type = MOD_INTEGER, .minimum = 1, .maximum = 9, .value = 1, .default_value = 1};
            v->fields[1] = (ModField){.id = "lens", .type = MOD_ENUM, .maximum = 1, .option_count = 2, .options = {{.id = "near"}, {.id = "wide"}}};
            mod_settings_load(v);
        }
        if (g_script(i) && game[i].here) mod_ui_publish(v);
    }
    game_rows();
}
// p applied as ui/catalog_profiles_tab.cpp does, "Before" kept first. The count of what failed.
static int game_apply(const CatProfile *p) {
    CatProfile before;
    CatApplyResult r;
    CHECK(cat_profile_before(&before, "Before", p) && cat_profile_keep_first(&before, "n", p), "the way back is kept");
    CHECK(cat_profile_apply(p, &r), "applied");
    int failed_n = r.failed + cat_profile_files_back(p, 1);
    for (int k = 0; k < r.count; k++)
        for (int i = 0; i < G_MODS; i++)
            for (int f = 0; !strcmp(r.s[k].mod, kGame[i]) && f < game[i].view.field_count; f++) {
                ModField *x = &game[i].view.fields[f];
                char have[CAT_NAME];
                if (strcmp(x->id, r.s[k].key)) continue;
                for (int v = x->minimum; v <= x->maximum; v++) {
                    stored_text(x, v, have);
                    if (!strcmp(have, r.s[k].value)) x->value = v;
                }
                mod_settings_save(&game[i].view);
                if (g_script(i)) mod_ui_publish(&game[i].view);
            }
    failed_n += cat_profile_files_back(p, 0);
    cat_apply_result_free(&r);
    CHECK(cat_profile_kept(), "the new way back is in its place");
    game_rows();
    return failed_n;
}
typedef struct { char text[G_MODS][600], values[G_MODS][80]; int there[G_MODS], page[G_MODS]; } GameState;
static void state_of(const char *tmp, GameState *s) {
    memset(s, 0, sizeof *s);
    for (int i = 0; i < G_MODS; i++) {
        char path[900];
        settings_file(tmp, kGame[i], s->text[i], sizeof s->text[i]);
        snprintf(path, sizeof path, "%s/mod-settings/%s.ini", tmp, kGame[i]);
        s->there[i] = plat_file_exists(path);
        s->page[i] = game[i].page;
        // what a start would read from the file, page or not; and what a page has now
        ModView v = {.field_count = 2, .fields = {{.id = "speed", .type = MOD_INTEGER, .minimum = 1, .maximum = 9, .default_value = 1},
                                                  {.id = "lens", .type = MOD_ENUM, .maximum = 1, .option_count = 2, .options = {{.id = "near"}, {.id = "wide"}}}}};
        mod_settings_page_from(&v, s->there[i] ? s->text[i] : NULL);
        snprintf(s->values[i], sizeof s->values[i], "%d %d", v.fields[0].value, v.fields[1].value);
        if (game[i].page) {
            char page[80];
            snprintf(page, sizeof page, "%d %d", game[i].view.fields[0].value, game[i].view.fields[1].value);
            if (strcmp(page, s->values[i])) printf("%s: page %s, file %s\n", kGame[i], page, s->values[i]);
            CHECK(!strcmp(page, s->values[i]), "a page says what its file says");
        }
    }
}
// The same settings, byte for byte; of a script that has written its page the values, and the lines that aren't the page's.
static void same_state(const GameState *want, const GameState *is, const char *what) {
    for (int i = 0; i < G_MODS; i++) {
        const int ok = !strcmp(want->values[i], is->values[i]) &&
                       (game[i].wrote ? !strstr(want->text[i], "old=s:x") || strstr(is->text[i], "old=s:x") : want->there[i] == is->there[i] && !strcmp(want->text[i], is->text[i]));
        if (!ok) printf("%s was [%s] %s, is [%s] %s\n", kGame[i], want->values[i], want->text[i], is->values[i], is->text[i]);
        CHECK(ok, what);
    }
}
static int before_now(CatProfile *copy) {
    cat_profiles_reload();
    const int at = cat_profile_find(CATP_BEFORE_ID);
    return at >= 0 && cat_profile_copy(cat_profile(at), copy);
}
static void game_first(const char *tmp, char *dir, size_t cap) {
    fresh();
    cat_source_use(&kGameSource);
    snprintf(dir, cap, "%s/mod-settings", tmp);
    plat_file_mkdir_p(dir);
    for (int i = 0; i < G_MODS; i++) {
        char path[900];
        snprintf(path, sizeof path, "%s/%s.ini", dir, kGame[i]);
        plat_file_delete(path);
        if (kFirst[i][0]) write_file(path, kFirst[i]);
        game[i].here = i < G_NEW_SCRIPT, game[i].wrote = 0;
        g_rows[cat_find(kGame[i])].on = i == G_DATA;
    }
    game_start(dir);
}
static void test_round_trip(const char *tmp) {
    char dir[700];
    CatProfile p = {0}, back;
    CatDiff d;
    snprintf(dir, sizeof dir, "%s/mod-profiles-round", tmp);
    cat_profiles_directory(dir);
    cat_text_copy(p.id, sizeof p.id, "setup");
    mod_settings_names(&kWas);
    for (int i = 0; i < G_MODS; i++) cat_profile_add_mod(&p, kGame[i], "", 1), cat_profile_add_setting(&p, "speed", "i:7");
    for (int starts = 0; starts < 2; starts++)        // the game is started again after each apply
        for (int comes = 0; comes < 2; comes++) {     // the setup's mods come in between
            static GameState mine, setup, now;
            game_first(tmp, dir, sizeof dir);
            state_of(tmp, &mine);
            game_apply(&p);
            if (comes) game[G_NEW_SCRIPT].here = game[G_NEW_DATA].here = 1, g_rows[cat_find(kGame[2])].on = g_rows[cat_find(kGame[3])].on = 1;
            if (starts || comes) game_start(dir);
            state_of(tmp, &setup);
            for (int i = 0; i < G_MODS; i++) CHECK(setup.values[i][0] == '7', "the setup's value is in");
            for (int turn = 0; turn < 4; turn++) {   // "Before", "Before" again, ...
                CHECK(before_now(&back), "there is a way back");
                CHECK(cat_profile_diff(&back, &d), "diff");
                for (int i = 0; i < G_MODS; i++) CHECK(find_entry(&d, CATD_SETTING, kGame[i]) || find_entry(&d, CATD_SETTING_LATER, kGame[i]), "the box says that its settings change");
                cat_diff_free(&d);
                CHECK(!game_apply(&back), "all of it could be put back");
                cat_profile_free(&back);
                state_of(tmp, &now);
                same_state(turn & 1 ? &setup : &mine, &now, turn & 1 ? "the setup's again" : "the player's own again");
                if (starts) game_start(dir), state_of(tmp, &now), same_state(turn & 1 ? &setup : &mine, &now, "also after a start");
            }
        }

    // a file of version 1 is no file of version 2: left alone, said in the box, counted
    static GameState was, now;
    game_first(tmp, dir, sizeof dir);
    g_rows[cat_find(kGame[G_SCRIPT])].on = 1;   // one is on, one is off
    g_rows[cat_find(kGame[G_DATA])].on = 0;
    game_start(dir);
    game_apply(&p);
    cat_text_copy(g_rows[cat_find(kGame[G_SCRIPT])].version, CAT_VERSION, "9.0.0");
    cat_text_copy(g_rows[cat_find(kGame[G_DATA])].version, CAT_VERSION, "9.0.0");
    state_of(tmp, &was);
    CHECK(before_now(&back) && cat_profile_diff(&back, &d), "diff");
    for (int i = 0; i < G_NEW_SCRIPT; i++)
        CHECK(find_entry(&d, CATD_OTHER_VERSION, kGame[i]) && !find_entry(&d, CATD_SETTING, kGame[i]), "said to be another version");
    cat_diff_free(&d);
    CHECK(game_apply(&back) == 2, "two that could not be put back");
    cat_profile_free(&back);
    state_of(tmp, &now);
    for (int i = 0; i < G_NEW_SCRIPT; i++) CHECK(!strcmp(was.text[i], now.text[i]) && !strcmp(was.values[i], now.values[i]), "another version's settings stay");

    // the same settings in other bytes: those come back too
    static GameState other;
    game_first(tmp, dir, sizeof dir);
    game_apply(&p);
    CHECK(before_now(&back) && !game_apply(&back), "back");
    cat_profile_free(&back);
    char path[900];
    snprintf(path, sizeof path, "%s/%s.ini", dir, kGame[G_DATA]);
    write_file(path, "version=1\nspeed=i:7\n\nlens=e:near\n");   // what the setup wrote, by hand
    game_start(dir);
    state_of(tmp, &other);
    CHECK(before_now(&back) && !game_apply(&back), "the setup's");
    cat_profile_free(&back);
    state_of(tmp, &now);
    CHECK(!strcmp(now.values[G_DATA], other.values[G_DATA]) && strcmp(now.text[G_DATA], other.text[G_DATA]), "the same values, not the same bytes");
    CHECK(before_now(&back) && !game_apply(&back), "and back");
    cat_profile_free(&back);
    state_of(tmp, &now);
    same_state(&other, &now, "byte for byte");

    // a page that could not be written: its file is older, so there is no way back to keep
    game_first(tmp, dir, sizeof dir);
    game[G_DATA].view.persistence_dirty = 1;
    CHECK(!cat_profile_before(&back, "Before", &p), "not from a file that is older than the page");

    // an entry in parts that isn't here has its parts for settings: no file is made for it
    game_first(tmp, dir, sizeof dir);
    g_rows[cat_find(kGame[G_NEW_DATA])].flags |= CAT_F_LISTS_PARTS;
    CatApplyResult r;
    CHECK(cat_profile_apply(&p, &r), "applied");
    cat_apply_result_free(&r);
    state_of(tmp, &now);
    CHECK(now.values[G_NEW_SCRIPT][0] == '7' && !now.there[G_NEW_DATA], "no settings file for an entry in parts");
    cat_profile_free(&p);
    cat_source_use(NULL);
    mod_settings_names(NULL);
    mod_ui_reset(NULL);
    fresh();
}

// What a mod of the setup needs that is one part of an entry: the entry stays on when the part is. And what only a mod that won't come
// needs is not turned on for it, nor off.
static void test_needs_of_what_comes(void) {
    CatDiff d;
    CatApplyResult r;
    CatProfile p = {0};
    fresh();
    CatRow *user = &g_rows[cat_find("photo-plus")], *kit = &g_rows[cat_find("pose-kit")];
    cat_profile_add_mod(&p, "photo-plus", "", 1);
    user->on = kit->on = 1, user->need_count = 1;
    CatDep *need = &user->needs[0];
    const CatDep whole = *need;
    cat_text_copy(need->entry, sizeof need->entry, "pose-kit"), cat_text_copy(need->id, sizeof need->id, "pose-kit.part");
    for (int on = 0; on < 2; on++) {
        need->part_state = on ? CAT_PART_ON : CAT_PART_OFF;
        CHECK(cat_profile_diff(&p, &d) && (find_entry(&d, CATD_TURN_OFF, "pose-kit") == NULL) == on, "the entry of a part that is needed and on stays");
        cat_diff_free(&d);
    }
    *need = whole, user->need_count = 2;   // the second is pose-kit
    user->on = 0, user->flags |= CAT_F_AVAILABLE, user->unmet[0] = 0;
    for (int on = 0; on < 2; on++)
        for (int comes = 0; comes < 2; comes++) {
            kit->on = on;
            CHECK(cat_profile_diff_but(&p, (const char (*)[CAT_ID])user->id, comes, &d), "diff");
            CHECK((find_entry(&d, CATD_TURN_ON, "pose-kit") == NULL) == (on || !comes), "turned on only for one that comes");
            cat_diff_free(&d);
            CHECK(cat_profile_apply_but(&p, (const char (*)[CAT_ID])user->id, comes, &r) && is_on("pose-kit") == (on || comes), "and so it is applied");
            cat_apply_result_free(&r);
        }
    cat_profile_free(&p);
    fresh();
}

int main(int argc, char **argv) {
    if (!rows_room()) return 2;
    if (argc != 2) return 2;
    test_parse();
    test_files(argv[1]);
    test_diff_and_apply();
    test_before(argv[1]);
    test_many_settings();
    test_names(argv[1]);
    test_back_and_forth(argv[1]);
    test_at_once(argv[1]);
    test_later(argv[1]);
    test_way_back(argv[1]);
    test_needed_by_library();
    test_round_trip(argv[1]);
    test_needs_of_what_comes();
    test_old_settings();
    test_golden();
    test_not_installed();
    test_refused();
    test_need_refused();
    test_set_code();
    test_order();
    if (!failed) printf("ok\n");
    return failed;
}
