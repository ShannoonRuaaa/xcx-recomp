// Collections of the mod catalog (runtime/mod_catalog_collections.h) on the catalog's fixture: reading their files, the catalog's
// own two, what turning one on would do and does. For tests/mod_catalog_collections_test.py. argv[1]: an empty directory. Prints
// "ok" and returns 0, or names the checks that failed and returns 1.
#include "../runtime/mod_catalog.c"
#include "mod_catalog_fixture.c"
#include "../runtime/mod_catalog_category.c"
#include "../runtime/mod_catalog_query.c"
#include "../runtime/mod_catalog_version.c"
#include "../runtime/mod_catalog_deps.c"
#include "../runtime/mod_catalog_text.c"
#include "../runtime/mod_catalog_paths.c"
// where a picture is on disk is nothing this asks
int cat_builtin_picture(const char *name, const unsigned char **data, size_t *size) { (void)name, (void)data, (void)size; return 0; }
int cat_remote_path(const char *id, const char *rel, char *out, size_t cap) { (void)id, (void)rel, (void)out, (void)cap; return 0; }
#include "../runtime/mod_catalog_collections.c"
#include "../runtime/mod_catalog_collection_off.c"
#include "mod_catalog_collections_texts.h"   // menu_text with the real texts of language text_language, written by the .py

#include <stdarg.h>

void rt_log(const char *fmt, ...) { va_list a; va_start(a, fmt); vprintf(fmt, a); va_end(a); }
void rt_mods_shutdown(void) {}   // plat_exit (platform/win32.c) calls it
const char *menu_lang(void) { return "fr"; }
int g_test_hooks;
const char *test_key(const char *name) { (void)name; return NULL; }

static CatCollectionDone done;   // of the last collection turned on
static int failed;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s (line %d)\n", what, __LINE__); failed = 1; } } while (0)

static void fresh(void) {
    cat_use_fixture();
    g_rows[cat_find("step-counter")].flags |= CAT_F_CORE, g_rows[cat_find("long-days")].flags |= CAT_F_CORE;
}
static int on_count(void) {
    int n = 0;
    for (int i = 0; i < cat_count(); i++) n += cat_row(i)->on;
    return n;
}
static int is_on(const char *id) { return cat_row(cat_find(id))->on; }
static void write_file(const char *path, const char *text) { CHECK(plat_file_write(path, text, strlen(text)), "write"); }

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
    return -1;
}
static const CatSource kRefuses = {.take = no_take, .set_on = refuse_set_on};
static void only_in_library(const char *id) {
    CatRow *r = &g_rows[cat_find(id)];
    r->flags |= CAT_F_AVAILABLE, r->on = 0;
}

// Every row refuses: turning one on ends, each change counts as failed, none as made.
static void test_refused(void) {
    fresh();
    cat_source_use(&kRefuses);
    refusals = 0;
    static const char *const ids[] = {"tailwind", "pose-kit", "photo-plus", "far-grass", "ghost-mod"};
    const int before = on_count();
    CatCollection c = {0};
    CatCollectionPlan plan;
    for (int i = 0; i < 5; i++) cat_text_copy(c.mods[c.mod_count++].id, sizeof c.mods[0].id, ids[i]);
    cat_collection_plan(&c, &plan);
    CHECK(!cat_collection_apply(&c, &done) && plan.turn_on_count >= 2 && done.cannot.count == plan.turn_on_count && on_count() == before,
          "a collection: all of them failed");
    CHECK(!cat_collection_noted(&c, NULL, 0), "and none is noted");
    char said[320], left[320], want[320];
    cat_collection_done_text(&done, 1, said, sizeof said, left, sizeof left);
    snprintf(want, sizeof want, "Already on: 1. Not installed: 1. Couldn't turn on: %d", plan.turn_on_count);
    CHECK(!strcmp(said, "Nothing was turned on."), said);
    CHECK(!strcmp(left, want), left);
    cat_collection_done_text(&done, 0, NULL, 0, left, sizeof left);
    CHECK(strstr(left, "Not installed: ghost-mod. Couldn't turn on: ") != NULL, left);
    cat_source_use(NULL);
    fresh();
}

static void mod_folder(const char *mods, const char *id, const char *file, const char *text) {
    char path[800];
    snprintf(path, sizeof path, "%s/%s/collections", mods, id);
    plat_file_mkdir_p(path);
    snprintf(path, sizeof path, "%s/%s/collections/%s", mods, id, file);
    write_file(path, text);
}

static const CatCollection *collection(const char *id) {
    for (int i = 0; i < cat_collection_count(); i++)
        if (!strcmp(cat_collection(i)->id, id)) return cat_collection(i);
    return NULL;
}

static void test_collections(const char *tmp) {
    fresh();
    cat_collections_scan(NULL);
    CHECK(cat_collection_count() == 2, "the fixture: only the catalog's own two collections, no shelf per author");
    {   // Core Experience: our mods marked core (CAT_F_CORE; builtin_mods.c), first of the computed ones
        const CatCollection *core = collection(CATC_CORE_ID);
        int want = 0;
        for (int i = 0; i < cat_count(); i++) want += (cat_row(i)->flags & CAT_F_CORE) != 0;
        CHECK(core && core->computed == 1 && !strcmp(core->name, "TechnoOerba's Core Experience") && core->pitch[0] &&
              core->mod_count == want && want >= 2, "Core Experience holds every core feature");
        int days = 0, steps = 0, others = 0;
        for (int i = 0; core && i < core->mod_count; i++) {
            const int day = !strcmp(core->mods[i].id, "long-days"), step = !strcmp(core->mods[i].id, "step-counter");
            days += day, steps += step, others += !day && !step;
        }
        CHECK(days == 1 && steps == 1 && !others, "the marked ones, each once; no other mod of ours, and no Classic one");
        CHECK(cat_collection(0) == core, "before Classic");
        // somebody's mod folder that has the id of a core one has no mark (mod_catalog_source.c): it isn't a member
        const int row = cat_find("step-counter");
        const unsigned old = cat_row(row)->flags;
        ((CatRow *)cat_row(row))->flags &= ~CAT_F_CORE;
        cat_collections_scan(NULL);
        CHECK(collection(CATC_CORE_ID)->mod_count == want - 1, "a mod folder named like a core one is not a member");
        ((CatRow *)cat_row(row))->flags = old;
        cat_collections_scan(NULL);
    }
    const CatCollection *c = collection(CATC_CLASSIC_ID);
    int classic = 0;
    for (int i = 0; i < cat_count(); i++)
        classic += cat_row(i)->category == CAT_CATEGORY_CLASSIC || !strncmp(cat_row(i)->id, "classic.", 8);
    CHECK(c && c->computed && !strcmp(c->name, "Classic Xenoblade X") && c->pitch[0] && c->mod_count == classic &&
          classic >= 2, "Classic Xenoblade X holds every Classic row");
    for (int i = 0; i < c->mod_count; i++)
        CHECK(cat_find(c->mods[i].id) >= 0, "each member is a row");
    CHECK(!collection("everything-by-technooerba") && !collection("everything-by-a-community-modder"),
          "no Everything-by shelves");

    char mods[600], path[800];
    snprintf(mods, sizeof mods, "%s/mods", tmp);
    mod_folder(mods, "b-mod", "mine.json",
               "{\"format\":1,\"id\":\"cameras\",\"name\":\"Cameras\",\"author\":\"a community modder\","
               "\"pitch\":\"Look around.\",\"cover\":\"card/c.jpg\",\"hue\":12,"
               "\"mods\":[\"photo-plus\",{\"id\":\"tailwind\",\"version\":\">=9\"},\"ghost\",\"mira-weather\"],"
               "\"text\":{\"fr\":{\"name\":\"Cam\\u00e9ras\"}}}");
    mod_folder(mods, "b-mod", "bad-1.json", "{\"format\":1,\"id\":\"x\"}");
    mod_folder(mods, "b-mod", "bad-2.json", "not json");
    mod_folder(mods, "b-mod", "webp.json",
               "{\"format\":1,\"id\":\"webp-shelf\",\"name\":\"W\",\"cover\":\"card/w.webp\",\"mods\":[\"step-counter\"]}");
    mod_folder(mods, "a-mod", "dup.json",
               "{\"format\":1,\"id\":\"cameras\",\"name\":\"First\",\"cover\":\"../x.webp\",\"mods\":[\"step-counter\"]}");
    snprintf(path, sizeof path, "%s/b-mod/card", mods);
    plat_file_mkdir_p(path);
    snprintf(path, sizeof path, "%s/b-mod/card/c.jpg", mods);
    write_file(path, "a picture");
    static const char *const five[] = {"1.json", "2.json", "3.json", "4.json", "5.json"};
    for (int i = 0; i < 5; i++) {
        char text[200];
        snprintf(text, sizeof text, "{\"format\":1,\"id\":\"c%d\",\"name\":\"C%d\",\"mods\":[\"step-counter\"]}", i, i);
        mod_folder(mods, "c-mod", five[4 - i], text);
    }
    // folders the installers keep beside the mods: not mods, so no shelves of theirs
    static const char *const kept[] = {".old-b-mod", ".install-b-mod", ".previous"};
    for (int i = 0; i < 3; i++) {
        char text[200];
        snprintf(text, sizeof text, "{\"format\":1,\"id\":\"kept%d\",\"name\":\"K\",\"mods\":[\"step-counter\"]}", i);
        mod_folder(mods, kept[i], "k.json", text);
    }
    snprintf(path, sizeof path, "%s/c-mod/mod.json", mods);
    write_file(path, "{\"id\":\"zz-renamed\"}");
    cat_collections_scan(mods);
    CHECK(collection("cameras") && !strcmp(collection("cameras")->name, "First") &&
          !strcmp(collection("cameras")->from_mod, "a-mod") && !collection("cameras")->cover[0],
          "one id twice: the first by mod id; a bad picture path is dropped");
    CHECK(collection("c4") && collection("c1") && !collection("c0"), "four files a mod, the first by name");
    CHECK(!strcmp(collection("c4")->from_mod, "zz-renamed"), "the mod's id from mod.json");
    CHECK(collection(CATC_CLASSIC_ID) && collection("cameras"), "Classic stays next to the shipped ones");
    CHECK(!collection("x"), "a file with no name is not read");
    CHECK(!collection("kept0") && !collection("kept1") && !collection("kept2"), "nor a folder whose name starts with a dot");
    CHECK(collection("webp-shelf") && !collection("webp-shelf")->cover[0], "a .webp cover is dropped: the drawn pattern");
    {   // the rules of a card: no device names, and a version that can't be used never means any version
        static const char odd[] = "{\"format\":1,\"id\":\"odd\",\"name\":\"O\",\"cover\":\"card/con.png\",\"mods\":["
            "{\"id\":\"a\"},{\"id\":\"b\",\"version\":\">=1\"},{\"id\":\"c\",\"version\":2},"
            "{\"id\":\"d\",\"version\":\">=1.0.0, <2.0.0, <3.0.0, <4.0.0, <5\"},{\"id\":\"e\",\"version\":\"1\\u200b\"}]}";
        CatCollection o;
        char err[160];
        CHECK(cat_collection_parse(odd, sizeof odd - 1, "en", &o, err, sizeof err) && o.mod_count == 5 && !o.cover[0], "read, without the cover");
        CHECK(cat_version_matches("1.0.0", o.mods[0].range) == 1 && cat_version_matches("1.0.0", o.mods[1].range) == 1, "ranges that can be used");
        for (int i = 2; i < 5; i++) CHECK(cat_version_matches("1.0.0", o.mods[i].range) < 0, "a range that can't");
    }

    {   // texts are one line, a mod named twice counts once, and the format is a whole number
        static const char two[] = "{\"format\":1,\"id\":\"two\",\"name\":\"A\\nB\",\"author\":\"C\\u202eD\",\"pitch\":\"E\\tF\",\"mods\":[\"a\",{\"id\":\"b\"},\"a\"]}";
        CatCollection o;
        char err[160];
        CHECK(cat_collection_parse(two, sizeof two - 1, "en", &o, err, sizeof err) && o.mod_count == 2, "each mod once");
        CHECK(!strpbrk(o.name, "\n\t") && !strstr(o.author, "\xe2\x80\xae") && !strpbrk(o.pitch, "\n\t"), "nothing that breaks or turns a line");
        static const char odd[] = "{\"format\":1.9,\"id\":\"two\",\"name\":\"A\",\"mods\":[\"a\"]}";
        CHECK(!cat_collection_parse(odd, sizeof odd - 1, "en", &o, err, sizeof err) && strstr(err, "format"), "format 1.9 isn't 1");
        static const char *const no_good[] = {"{\"format\":1,\"id\":\"a\\nb\",\"name\":\"N\",\"mods\":[\"m\"]}",
            "{\"format\":1,\"id\":\"a\",\"name\":\"N\",\"mods\":[\"m\\nx\"]}", "{\"format\":1,\"id\":\"a\",\"name\":\"\\u0001\",\"mods\":[\"m\"]}"};
        for (int i = 0; i < 3; i++)
            CHECK(!cat_collection_parse(no_good[i], strlen(no_good[i]), "en", &o, err, sizeof err) && strstr(err, i < 2 ? "no id" : "name"), err);
    }
    {   // what a file can't take: the ids of the catalog's own, or one another file of its mod has; and the places of its own ones
        char many[600];
        snprintf(many, sizeof many, "%s/many", tmp);
        mod_folder(many, "a", "1.json", "{\"format\":1,\"id\":\"" CATC_CORE_ID "\",\"name\":\"Mine\",\"mods\":[\"ghost\"]}");
        mod_folder(many, "a", "2.json", "{\"format\":1,\"id\":\"twin\",\"name\":\"One\",\"cover\":\"card/none.jpg\",\"mods\":[\"ghost\"]}");
        mod_folder(many, "a", "3.json", "{\"format\":1,\"id\":\"twin\",\"name\":\"Two\",\"mods\":[\"ghost\"]}");
        cat_collections_scan(many);
        CHECK(collection(CATC_CORE_ID) && collection(CATC_CORE_ID)->computed, "Core Experience stays ours");
        CHECK(collection("twin") && !strcmp(collection("twin")->name, "One"), "the first file by name");
        CHECK(!collection("twin")->cover[0], "a cover that isn't there: the drawn pattern");
        for (int i = 0; i < CATC_MAX; i++) {
            char id[16], text[160];
            snprintf(id, sizeof id, "m%d", i);
            snprintf(text, sizeof text, "{\"format\":1,\"id\":\"c%d\",\"name\":\"C\",\"mods\":[\"ghost\"]}", i);
            mod_folder(many, id, "1.json", text);
        }
        cat_collections_scan(many);
        CHECK(cat_collection_count() == CATC_MAX && collection(CATC_CORE_ID) && collection(CATC_CLASSIC_ID), "however many mods bring");
    }

    char file[800];
    snprintf(file, sizeof file, "%s/a-mod/collections/dup.json", mods);
    plat_file_delete(file);
    cat_collections_scan(mods);
    c = collection("cameras");
    CHECK(c && !strcmp(c->name, "Cam\xc3\xa9ras") && c->hue == 12 &&
          !strcmp(c->cover, "card/c.jpg") && c->mod_count == 4, "a shipped one, translated");
    CHECK(!c->computed && cat_collection(cat_collection_count() - 1)->computed &&
          !strcmp(cat_collection(cat_collection_count() - 1)->id, CATC_CLASSIC_ID), "shipped ones first, Classic last");
    // a new Classic mod joins by itself (by category, whatever its id), and a shipped file can't be shadowed
    {
        const int before = collection(CATC_CLASSIC_ID)->mod_count;
        const int row = cat_find("tailwind");
        const CatCategory old = cat_row(row)->category;
        ((CatRow *)cat_row(row))->category = CAT_CATEGORY_CLASSIC;
        cat_collections_scan(mods);
        CHECK(collection(CATC_CLASSIC_ID)->mod_count == before + (old == CAT_CATEGORY_CLASSIC ? 0 : 1), "a Classic category joins");
        ((CatRow *)cat_row(row))->category = old;
        // only the rows changed: its members follow, and no file is read
        const int all = cat_collection_count();
        snprintf(file, sizeof file, "%s/b-mod/collections/mine.json", mods);
        plat_file_delete(file);
        cat_collections_finish();
        CHECK(collection(CATC_CLASSIC_ID)->mod_count == before && cat_collection_count() == all && collection("cameras"), "made anew by itself");
        c = collection("cameras");
    }

    // turning it on only adds: what the listed mods need first, the rest listed as not turned on
    CatCollection cameras = *c;
    cat_set_on(cat_find("mira-weather"), 0);
    const int before = on_count();
    CatCollectionPlan plan;
    cat_collection_plan(&cameras, &plan);
    CHECK(plan.turn_on_count == 2 && plan.turn_on[0] == cat_find("pose-kit") && plan.turn_on[1] == cat_find("photo-plus"),
          "what it needs first");
    CHECK(plan.missing_count == 2 && plan.missing[0] == 1 && plan.missing[1] == 2, "wrong version and not installed");
    CHECK(plan.skipped_count == 1 && plan.skipped[0] == cat_find("mira-weather") && plan.skipped_why[0][0],
          "a blocked mod is skipped with why");
    CHECK(cat_collection_apply(&cameras, &done) == 2 && done.cannot.count == 1 && on_count() == before + 2 && is_on("tailwind"), "apply only adds");

    // a conflict with a mod that is on: skipped, never turned off
    fresh();
    CatRow *grass = &g_rows[cat_find("far-grass")];
    grass->conflict_count = 1;
    cat_text_copy(grass->conflicts[0].id, sizeof grass->conflicts[0].id, "step-counter");
    CatCollection one = {0};
    one.mod_count = 1;
    cat_text_copy(one.mods[0].id, sizeof one.mods[0].id, "far-grass");
    cat_collection_plan(&one, &plan);
    CHECK(plan.turn_on_count == 0 && plan.skipped_count == 1 && strstr(plan.skipped_why[0], "Step Counter"), "conflict: skipped");
    CHECK(cat_collection_apply(&one, &done) == 0 && done.cannot.count == 1 && is_on("step-counter"), "nothing is turned off");

    // two of its own mods that clash, and a conflict with another version only
    cat_set_on(cat_find("step-counter"), 0);
    cat_text_copy(one.mods[one.mod_count++].id, sizeof one.mods[0].id, "step-counter");
    cat_collection_plan(&one, &plan);
    CHECK(plan.turn_on_count == 1 && plan.skipped_count == 1, "only the first of two that clash");
    cat_text_copy(grass->conflicts[0].range, sizeof grass->conflicts[0].range, "<0.0.1");
    cat_collection_plan(&one, &plan);
    CHECK(plan.turn_on_count == 2 && !plan.skipped_count, "a conflict with an older version is none");

    // a mod that is only in the library: not installed, never counted as turned on, and no download starts
    fresh();
    cat_source_use(&kLibrary);
    installs = 0;
    only_in_library("far-grass"), only_in_library("pose-kit");
    cat_deps_apply(g_rows, g_count);
    CatCollection lib = {0};
    static const char *const ids[] = {"far-grass", "classic.enemy-index", "photo-plus", "ghost-mod", "tailwind"};
    for (int i = 0; i < 5; i++) cat_text_copy(lib.mods[lib.mod_count++].id, sizeof lib.mods[0].id, ids[i]);
    cat_text_copy(lib.mods[4].range, sizeof lib.mods[4].range, ">=9");
    cat_collection_plan(&lib, &plan);
    CHECK(plan.turn_on_count == 1 && plan.turn_on[0] == cat_find("classic.enemy-index"), "only the installed one turns on");
    CHECK(plan.missing_count == 3 && plan.missing[0] == 0 && plan.missing[1] == 3 && plan.missing[2] == 4, "the library's, the unknown one, the old one");
    CHECK(plan.skipped_count == 1 && plan.skipped[0] == cat_find("photo-plus") && strstr(plan.skipped_why[0], "Pose Kit"),
          "one that needs a mod that is not installed");
    CHECK(cat_collection_apply(&lib, &done) == 1 && done.cannot.count == 1 && !installs && is_on("classic.enemy-index") && !is_on("far-grass"), "what really turned on, no download");
    char said[320];
    cat_collection_mod_text(&lib, 0, said, sizeof said);
    CHECK(!strcmp(said, "Far grass (not installed)"), said);
    cat_collection_mod_text(&lib, 3, said, sizeof said);
    CHECK(!strcmp(said, "ghost-mod (not installed)"), said);
    cat_collection_mod_text(&lib, 4, said, sizeof said);
    CHECK(!strcmp(said, "Tailwind: has 1.4.0"), said);   // installed: not called missing
    CHECK(!cat_collection_other_version(&lib, 0) && cat_collection_other_version(&lib, 4), "missing, or another version");
    char left[320];
    cat_collection_done_text(&done, 0, said, sizeof said, left, sizeof left);
    CHECK(!strcmp(said, "Turned on: Enemy Index (Classic)"), said);
    CHECK(!strcmp(left, "Not installed: Far grass, ghost-mod. Another version: Tailwind. Couldn't turn on: Photo Mode Plus"), left);
    cat_source_use(NULL);
    fresh();
}

int main(int argc, char **argv) {
    if (!rows_room()) return 2;
    if (argc != 2) return 2;
    char notes[600];
    snprintf(notes, sizeof notes, "%s/mod-collections.json", argv[1]);
    cat_collection_notes_file(notes);
    test_refused();
    test_collections(argv[1]);
    if (!failed) printf("ok\n");
    return failed;
}
