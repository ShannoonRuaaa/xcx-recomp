// The list of mods on its fixture (runtime/mod_catalog.h), for tests/mod_catalog_test.py: the rows, the filters, sort, and
// the search over names and settings. Prints "ok" and returns 0, or names the checks that failed and returns 1.
#include "../runtime/mod_catalog.c"
#include "mod_catalog_fixture.c"
#include "../runtime/mod_catalog_category.c"
#include "../runtime/mod_catalog_query.c"
#include "../runtime/mod_catalog_deps.c"
#include "mod_catalog_deps_stub.h"   // menu_text: a category's name, for the search

#include <stdio.h>

static int failed;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s (line %d)\n", what, __LINE__); failed = 1; } } while (0)

static int ids_are(const int *rows, int n, const char *const *want, int wn) {
    if (n != wn) return 0;
    for (int i = 0; i < n; i++)
        if (strcmp(cat_row(rows[i])->id, want[i])) return 0;
    return 1;
}

int main(void) {
    cat_use_fixture();
    CHECK(cat_count() == 15, "fixture has 15 rows");
    CHECK(cat_find("tailwind") == 0 && cat_find("nope") == -1, "cat_find");
    CHECK(cat_row(15) == NULL && cat_row(-1) == NULL, "rows out of range");
    for (int i = 0; i < cat_count(); i++) {
        const CatRow *r = cat_row(i);
        CHECK(r->id[0] && r->name[0] && r->tagline[0] && r->author[0], "every row has id, name, tagline, author");
        CHECK(r->motif >= 0 && r->motif < CAT_MOTIF_COUNT, "motif in range");
        CHECK(!(r->flags & CAT_F_SETTINGS) == !r->setting_count, "settings flag matches setting count");
    }
    CHECK(cat_category_of("quality-of-life") == CAT_CATEGORY_QOL && cat_category_of("x") == CAT_CATEGORY_OTHER,
          "category ids");
    CHECK(!strcmp(cat_category_id(CAT_CATEGORY_BATTLE), "battle"), "category id of battle");
    // 13 categories, every id round-trips; the older ids still land somewhere sensible
    CHECK(CAT_CATEGORY_COUNT == 13, "thirteen categories");
    for (int k = 0; k < CAT_CATEGORY_COUNT; k++)
        CHECK(cat_category_of(cat_category_id((CatCategory)k)) == (CatCategory)k, "category id round trip");
    CHECK(cat_category_of("progress") == CAT_CATEGORY_STORY && cat_category_of("content") == CAT_CATEGORY_EXPLORATION,
          "old progress and content ids map to Missions & Story and Exploration");
    CHECK(cat_category_of("cheats") == CAT_CATEGORY_CHEATS && cat_category_of("characters") == CAT_CATEGORY_CHARACTERS &&
          cat_category_of("gear") == CAT_CATEGORY_GEAR && cat_category_of("audio") == CAT_CATEGORY_AUDIO &&
          cat_category_of("interface") == CAT_CATEGORY_INTERFACE, "new category ids");

    // chips
    CHECK(cat_chip_count(CAT_CHIP_OURS) == 9 && cat_chip_count(CAT_CHIP_COMMUNITY) == 6, "maker chips");
    CHECK(cat_chip_count(CAT_CHIP_ATTENTION) == 3, "attention chip: two notes and one block");

    int rows[CAT_MODS_MAX];
    CatFilter f = {0};
    f.category = -1;
    CHECK(cat_query(&f, CAT_SORT_NAME, rows, CAT_MODS_MAX) == 15, "no filter shows all");
    f.chips = CAT_CHIP_OURS | CAT_CHIP_ON;
    int n = cat_query(&f, CAT_SORT_NAME, rows, CAT_MODS_MAX);
    static const char *const ours_on[] = {"gear-labels", "long-days", "step-counter", "storm-watch", "tailwind"};
    CHECK(ids_are(rows, n, ours_on, 5), "chips stack: ours and on, by name");
    f.chips = 0;
    f.category = CAT_CATEGORY_CLASSIC;
    CHECK(cat_query(&f, CAT_SORT_NAME, rows, CAT_MODS_MAX) == 2, "category filter");
    {   // a row listing two categories matches either, and counts under both
        CatRow two;
        CatCategory out[CAT_CATEGORY_COUNT];
        memset(&two, 0, sizeof two);
        two.category = CAT_CATEGORY_GEAR, two.cats = 1u << CAT_CATEGORY_GEAR | 1u << CAT_CATEGORY_QOL;
        CHECK(cat_row_in(&two, CAT_CATEGORY_GEAR) && cat_row_in(&two, CAT_CATEGORY_QOL) && !cat_row_in(&two, CAT_CATEGORY_BATTLE),
              "two categories: in both, in no other");
        CHECK(cat_row_categories(&two, out) == 2 && out[0] == CAT_CATEGORY_GEAR && out[1] == CAT_CATEGORY_QOL, "primary first");
        two.cats = 0, two.category = CAT_CATEGORY_AUDIO;   // a row never given a list: its primary category alone
        CHECK(cat_row_in(&two, CAT_CATEGORY_AUDIO) && !cat_row_in(&two, CAT_CATEGORY_OTHER) && cat_row_categories(&two, out) == 1,
              "no list: the primary one");
    }
    f.category = -1;
    {   // one author however it is spelled (case and spaces), and the byline's initials
        CHECK(cat_same_author("Vela Ferrante", "vela ferrante ") && cat_same_author(" A  B", "ab"), "same author: case and spaces");
        CHECK(!cat_same_author("Vela", "Velas") && !cat_same_author("", "x") && cat_same_author("", " "), "same author: different names");
        char in[16];
        cat_author_initials("Vela Ferrante", in, sizeof in);
        CHECK(!strcmp(in, "VF"), "initials: two words");
        cat_author_initials("TechnoOerba", in, sizeof in);
        CHECK(!strcmp(in, "TO"), "initials: one word and its capital");
        cat_author_initials("threethan", in, sizeof in);
        CHECK(!strcmp(in, "T"), "initials: one lower-case word");
        cat_author_initials("  xcx_recomp", in, sizeof in);
        CHECK(!strcmp(in, "XR"), "initials: _ splits words, leading spaces skipped");
        cat_author_initials("\xd0\x98\xd0\xb2\xd0\xb0\xd0\xbd \xd0\x9f\xd0\xb5\xd1\x82\xd1\x80\xd0\xbe\xd0\xb2", in, sizeof in);
        CHECK(!strcmp(in, "\xd0\x98\xd0\x9f"), "initials: whole UTF-8 letters");
        cat_author_initials("Ab Cd", in, 2);
        CHECK(!strcmp(in, "A"), "initials: a letter that doesn't fit is left out");
        cat_author_initials("", in, sizeof in);
        CHECK(!in[0], "initials: empty name");
        strcpy(f.author, "A TEXTURE modder");
        CHECK(cat_query(&f, CAT_SORT_NAME, rows, CAT_MODS_MAX) == 1, "author filter ignores case and spaces");
    }
    strcpy(f.author, "a texture modder");
    CHECK(cat_query(&f, CAT_SORT_NAME, rows, CAT_MODS_MAX) == 1, "author filter");
    f.author[0] = 0;

    // search: names, taglines, settings and their aliases
    strcpy(f.query, "FOV");
    n = cat_query(&f, CAT_SORT_NAME, rows, CAT_MODS_MAX);
    CHECK(n == 1 && !strcmp(cat_row(rows[0])->id, "fp-camera"), "search finds a mod by a setting's alias");
    strcpy(f.query, "camera");
    n = cat_query(&f, CAT_SORT_NAME, rows, CAT_MODS_MAX);
    CHECK(n == 4, "search 'camera': fp-camera, photo-plus, free-camera-core (names), tailwind (setting)");
    n = cat_query(&f, CAT_SORT_DEFAULT, rows, CAT_MODS_MAX);
    CHECK(n == 4 && !strcmp(cat_row(rows[1])->id, "free-camera-core") && !strcmp(cat_row(rows[2])->id, "tailwind"),
          "default: the mods called so first, even a library, then those that only mention it");
    int hits[16];
    CHECK(cat_search_settings("miles", hits, 16) == 1 && !strcmp(cat_setting(hits[0])->key, "units"),
          "settings search by alias");
    CHECK(cat_search_settings("", hits, 16) == 0, "empty search finds no settings");
    f.query[0] = 0;

    // sort
    n = cat_query(&f, CAT_SORT_DEFAULT, rows, CAT_MODS_MAX);
    CHECK(!strcmp(cat_row(rows[0])->id, "mira-weather"), "default: blocked first");
    CHECK(!strcmp(cat_row(rows[1])->id, "fp-camera"), "default: then on, by name");
    CHECK((cat_row(rows[n - 1])->flags & CAT_F_LIBRARY) && (cat_row(rows[n - 2])->flags & CAT_F_LIBRARY),
          "default: library rows last");
    cat_query(&f, CAT_SORT_RECENT, rows, CAT_MODS_MAX);
    CHECK(!strcmp(cat_row(rows[0])->id, "fp-camera"), "recent: newest first");
    {   // Default goes by a mod's state, never by who made it: every author swapped, the order stays
        int before[CAT_MODS_MAX];
        char author[CAT_MODS_MAX][CAT_AUTHOR];
        const int all = cat_query(&f, CAT_SORT_DEFAULT, before, CAT_MODS_MAX);
        for (int i = 0; i < cat_count(); i++) {
            CatRow *r = (CatRow *)cat_row(i);
            memcpy(author[i], r->author, sizeof author[i]);
            snprintf(r->author, sizeof r->author, "%s", strcmp(author[i], "TechnoOerba") ? "TechnoOerba" : "someone else");
            r->maker = r->maker == CAT_MAKER_OURS ? CAT_MAKER_COMMUNITY : CAT_MAKER_OURS;
        }
        cat_query(&f, CAT_SORT_DEFAULT, rows, CAT_MODS_MAX);
        CHECK(!memcmp(before, rows, (size_t)all * sizeof *rows), "default: the author changes nothing");
        for (int i = 0; i < cat_count(); i++) {
            CatRow *r = (CatRow *)cat_row(i);
            memcpy(r->author, author[i], sizeof author[i]);
            r->maker = r->maker == CAT_MAKER_OURS ? CAT_MAKER_COMMUNITY : CAT_MAKER_OURS;
        }
    }
    cat_query(&f, CAT_SORT_ATTENTION, rows, CAT_MODS_MAX);
    CHECK(cat_row(rows[0])->health == CAT_HEALTH_BLOCKED, "attention: blocked first");
    CHECK(cat_query(&f, CAT_SORT_NAME, rows, 3) == 15, "cap limits the output, not the count");

    // the Source filter, the Available chip, Available rows after the installed ones
    CHECK(cat_row_source(cat_row(cat_find("step-counter"))) == CAT_SRC_BUILTIN, "a built-in feature's source is Included");
    CHECK(cat_row_source(cat_row(cat_find("fp-camera"))) == CAT_SRC_IMPORTED, "a folder mod with no source is Imported");
    f = (CatFilter){0};
    f.category = -1;
    f.sources = 1u << CAT_SRC_BUILTIN;
    int builtin = 0;
    for (int i = 0; i < cat_count(); i++) builtin += (cat_row(i)->flags & CAT_F_BUILTIN) != 0;
    CHECK(cat_query(&f, CAT_SORT_NAME, rows, CAT_MODS_MAX) == builtin, "source filter: built in");
    f.sources = 1u << CAT_SRC_IMPORTED;
    CHECK(cat_query(&f, CAT_SORT_NAME, rows, CAT_MODS_MAX) == 15 - builtin, "source filter: imported");
    CatRow *fp = (CatRow *)cat_row(cat_find("fp-camera"));
    fp->source = CAT_SRC_NEXUS;
    f.sources = 1u << CAT_SRC_NEXUS | 1u << CAT_SRC_GAMEBANANA;
    n = cat_query(&f, CAT_SORT_NAME, rows, CAT_MODS_MAX);
    CHECK(n == 1 && rows[0] == cat_find("fp-camera"), "source filter: a mask of sites");
    CatRow *orig_src = (CatRow *)cat_row(cat_find("step-counter"));
    orig_src->source = CAT_SRC_GAMEBANANA;
    CHECK(cat_row_source(orig_src) == CAT_SRC_BUILTIN, "built in wins over a source");
    // an Available row (the flag set here on a fixture row: mod_catalog_source.c builds the real ones)
    CatRow *av = (CatRow *)cat_row(cat_find("mira-weather"));   // blocked and on in the fixture
    const int on_before = cat_chip_count(CAT_CHIP_ON), att_before = cat_chip_count(CAT_CHIP_ATTENTION);
    av->flags |= CAT_F_AVAILABLE;
    CHECK(cat_chip_count(CAT_CHIP_AVAILABLE) == 1, "available chip counts it");
    CHECK(cat_chip_count(CAT_CHIP_ON) == on_before - 1, "on chip never counts an Available row");
    CHECK(cat_chip_count(CAT_CHIP_ATTENTION) == att_before - 1, "attention chip never counts an Available row");
    f = (CatFilter){0};
    f.category = -1;
    for (int sort = 0; sort < CAT_SORT_COUNT; sort++) {
        n = cat_query(&f, (CatSort)sort, rows, CAT_MODS_MAX);
        CHECK(n == 15 && rows[n - 1] == cat_find("mira-weather"), "every sort puts Available rows last");
    }
    f.chips = CAT_CHIP_AVAILABLE;
    n = cat_query(&f, CAT_SORT_DEFAULT, rows, CAT_MODS_MAX);
    CHECK(n == 1 && rows[0] == cat_find("mira-weather"), "the available chip shows them alone");
    av->flags &= ~(unsigned)CAT_F_AVAILABLE;

    // switching: the fixture's stand-in for the real source
    CatPlan plan;
    const int photo = cat_find("photo-plus"), weather = cat_find("mira-weather");
    CHECK(cat_plan_toggle(photo, 1, &plan) == 1 && plan.turn_on_count == 1 && !strcmp(cat_row(plan.turn_on[0])->id, "pose-kit"),
          "turning on lists the needed mod that is off");
    CHECK(cat_plan_toggle(weather, 1, &plan) == 1 && plan.blocked[0], "a missing need blocks");
    const uint64_t gen = cat_generation();
    CHECK(cat_set_on(photo, 1) == 0 && cat_row(photo)->on && cat_generation() != gen, "a switch changes the row");
    CatRow *r = (CatRow *)cat_row(photo);   // a mod whose switch waits for the next start
    r->applies = CAT_APPLIES_RESTART, r->flags = 0, r->waits = 0;
    CHECK(cat_set_on(photo, 0) == 0 && r->waits == CAT_WAITS_SWITCH, "turned off: waits");
    CHECK(cat_set_on(photo, 1) == 0 && !r->waits, "turned back: nothing waits");
    r->builds = 1, cat_set_on(photo, 0), r->waits = 0, r->flags &= ~(unsigned)CAT_F_PENDING;
    CHECK(cat_set_on(photo, 1) == 0 && !r->waits && !(r->flags & CAT_F_PENDING), "a mod whose files are made first has nothing to restart for");
    r->builds = 0;
    r->flags = CAT_F_PARTS, r->waits = CAT_WAITS_SWITCH;   // in parts, one of them turned off before and waiting
    CHECK(cat_set_on(photo, 0) == 0 && r->waits == CAT_WAITS_SWITCH, "a mod in parts goes on waiting when the rest is turned off");
    CHECK(cat_set_on(-1, 1) == -1 && cat_set_on(cat_count(), 1) == -1, "no such row");

    // a mod in parts: off is every part off, so one of them can go on again alone
    int part[2], np = 0;
    for (int i = 0; i + 1 < cat_setting_count() && np < 2; i++)
        if (g_settings[i].row == g_settings[i + 1].row) part[0] = i, part[1] = i + 1, np = 2;
    CHECK(np == 2, "the fixture has a mod with two settings");
    CatRow *pack = (CatRow *)cat_row(g_settings[part[0]].row);
    pack->flags |= CAT_F_PARTS, pack->on = 1, pack->health = CAT_HEALTH_OK;
    for (int i = 0; i < 2; i++) strcpy(g_settings[part[i]].stored, "b:1");
    CHECK(cat_set_on(g_settings[part[0]].row, 0) == 0 && !strcmp(g_settings[part[1]].stored, "b:0"), "off: no part is on");
    CHECK(cat_set_on_part(part[1], 1) == 0 && pack->on && !strcmp(g_settings[part[0]].stored, "b:0"), "one part on again, not the other");

    if (!failed) printf("ok\n");
    return failed;
}
