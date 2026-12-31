// What the catalog remembers of a collection that was turned on, which mods go off with it (runtime/mod_catalog_collection_off.h),
// and what it says after turning one on or off (cat_collection_done_text), on made rows, for tests/mod_catalog_collection_off_test.py. argv[1]: an
// empty directory. Prints "ok" and returns 0, or names the checks that failed and returns 1.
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

static char logged[4096];   // everything logged since the last fresh()
void rt_log(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    const size_t n = strlen(logged);
    vsnprintf(logged + n, sizeof logged - n, fmt, a);
    va_end(a);
}
void rt_mods_shutdown(void) {}   // plat_exit (platform/win32.c) calls it
const char *menu_lang(void) { return "en"; }
int g_test_hooks;
const char *test_key(const char *name) { (void)name; return NULL; }

static int failed;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s (line %d)\n", what, __LINE__); failed = 1; } } while (0)
#define SAYS(got, want) do { if (strcmp(got, want)) { printf("FAIL '%s', want '%s' (line %d)\n", got, want, __LINE__); failed = 1; } } while (0)

static char file[700];
static CatCollectionDone done;

static CatRow *add_row(const char *id, int on) {
    CatRow *r = &g_rows[g_count++];
    snprintf(r->id, sizeof r->id, "%s", id);
    snprintf(r->name, sizeof r->name, "%s", id);
    snprintf(r->version, sizeof r->version, "1.0.0");
    r->on = on;
    return r;
}
static void need(CatRow *r, const char *id) { snprintf(r->needs[r->need_count++].id, CAT_ID, "%s", id); }
static CatRow *row(const char *id) { return &g_rows[cat_find(id)]; }
static void set(const char *id, int on) { CHECK(cat_set_on(cat_find(id), on) == 0, id); }
static void apply_deps(void) { cat_deps_apply(g_rows, g_count); g_generation++; }

// The mods "was" (on), "lib", "pose" (needs lib), "photo", "gone" (only in the library), all but was off; no notes, no file.
static void fresh(void) {
    memset(g_rows, 0, CAT_MODS_MAX * sizeof *g_rows);
    g_count = g_setting_count = 0;
    g_source = NULL;
    add_row("was", 1), add_row("lib", 0), need(add_row("pose", 0), "lib"), add_row("photo", 0);
    add_row("gone", 0)->flags |= CAT_F_AVAILABLE;
    apply_deps();
    plat_file_delete(file);
    cat_collection_notes_file(file);
    logged[0] = 0;
}
static CatCollection shelf(const char *id, const char *from, const char *mods) {   // mods: ids with a space between
    CatCollection c = {0};
    cat_text_copy(c.id, sizeof c.id, id), cat_text_copy(c.from_mod, sizeof c.from_mod, from);
    char t[1024];
    snprintf(t, sizeof t, "%s", mods);
    for (char *m = strtok(t, " "); m; m = strtok(NULL, " ")) cat_text_copy(c.mods[c.mod_count++].id, CAT_ID, m);
    return c;
}
static const char *noted(const CatCollection *c) {
    static char ids[CATC_PLAN][CAT_ID], out[2048];
    const int n = cat_collection_noted(c, ids, CATC_PLAN);
    out[0] = 0;
    for (int i = 0; i < n; i++) snprintf(out + strlen(out), sizeof out - strlen(out), "%s%s", i ? " " : "", ids[i]);
    return out;
}
static void restart(void) { cat_collection_notes_file(file); }   // what was read is forgotten
static void write_text(const char *text) { CHECK(plat_file_write(file, text, strlen(text)), "write"); restart(); logged[0] = 0; }
static int file_is(const char *text) {
    uint64_t n = 0;
    uint8_t *d = plat_file_read(file, &n);
    const int same = d && n == strlen(text) && !memcmp(d, text, (size_t)n);
    free(d);
    return same;
}

static void what_is_noted(void) {
    fresh();
    const CatCollection c = shelf("cameras", "b-mod", "was pose photo gone ghost"), same_id = shelf("cameras", "a-mod", "was pose photo");
    CHECK(!cat_collection_is_on(&c) && !cat_collection_noted(&c, NULL, 0) && !plat_file_exists(file), "nothing at first");
    CHECK(cat_collection_apply(&c, &done) == 3, "three go on");
    SAYS(noted(&c), "lib pose photo");   // what the mods needed too; not the one that was on, or the ones not there
    CHECK(cat_collection_is_on(&c), "it is on");
    restart();
    SAYS(noted(&c), "lib pose photo");
    CHECK(!cat_collection_noted(&same_id, NULL, 0), "a collection of the same id from another mod has no note");
    char one[1][CAT_ID];
    CHECK(cat_collection_noted(&c, one, 1) == 3 && !strcmp(one[0], "lib"), "how many there are, whatever the room");

    // on, though not all of its mods are; without a note that takes all of them
    set("photo", 0);
    CHECK(cat_collection_is_on(&c) && !cat_collection_is_on(&same_id), "on by its note, or by all its mods");

    // again with nothing left: no second note, and one with nothing to note makes no file
    fresh();
    const CatCollection had = shelf("had", "", "was");
    CHECK(!cat_collection_apply(&had, &done) && !cat_collection_noted(&had, NULL, 0) && !plat_file_exists(file), "nothing turned on: no note");
    CHECK(cat_collection_is_on(&had), "but on: all of its mods are");

    // only what is really on, whatever the caller says
    fresh();
    static const char said[][CAT_ID] = {"was", "photo", "gone", "ghost"};
    cat_collection_notes_add(&c, said, 4);
    SAYS(noted(&c), "was");

    // the rest of it later joins the note; another collection has its own
    fresh();
    const CatCollection part = shelf("cameras", "b-mod", "photo"), other = shelf("other", "", "photo pose");
    cat_collection_apply(&part, &done);
    cat_collection_apply(&other, &done);
    cat_collection_apply(&c, &done);
    add_row("new", 0);
    apply_deps();
    const CatCollection longer = shelf("cameras", "b-mod", "photo new");
    cat_collection_apply(&longer, &done);
    restart();
    SAYS(noted(&c), "photo new");
    SAYS(noted(&other), "lib pose");

    // ids that need quoting come back whole
    fresh();
    const CatCollection odd = shelf("a\"b\\c\n\x01", "x\"y", "photo");
    cat_collection_apply(&odd, &done);
    restart();
    SAYS(noted(&odd), "photo");
}

static void turned_off_since(void) {
    fresh();
    const CatCollection c = shelf("c", "", "pose photo"), d = shelf("d", "", "photo");
    cat_collection_apply(&c, &done);
    cat_collection_notes_watch();
    SAYS(noted(&c), "lib pose photo");
    set("photo", 0);
    cat_collection_notes_watch();
    set("photo", 1);
    cat_collection_notes_watch();
    SAYS(noted(&c), "lib pose");   // turned on again, it is the player's own
    restart();
    SAYS(noted(&c), "lib pose");

    // a safe start turned one off and the player turned it back on: rows from in between don't count, later ones do
    row("pose")->on = 0;
    apply_deps();
    cat_collection_notes_skip();
    cat_collection_notes_watch();
    SAYS(noted(&c), "lib pose");
    row("pose")->on = 1;
    apply_deps();
    cat_collection_notes_watch();
    SAYS(noted(&c), "lib pose");

    // one that is not installed stays, and goes once it is back, off
    row("pose")->flags |= CAT_F_AVAILABLE, row("pose")->on = 0;
    apply_deps();
    cat_collection_notes_watch();
    SAYS(noted(&c), "lib pose");
    row("pose")->flags &= ~CAT_F_AVAILABLE;
    apply_deps();
    cat_collection_notes_watch();
    SAYS(noted(&c), "lib");
    set("lib", 0);
    cat_collection_notes_watch();
    CHECK(!cat_collection_noted(&c, NULL, 0) && !cat_collection_is_on(&c), "an empty note goes away");
    CHECK(file_is("{\n  \"format\": 1,\n  \"collections\": [\n  ]\n}\n"), "from the file too");

    // off, with nobody looking, then on through another collection: that one's
    fresh();
    cat_collection_apply(&c, &done);
    set("photo", 0);
    cat_collection_apply(&d, &done);
    SAYS(noted(&c), "lib pose");
    SAYS(noted(&d), "photo");
}

static void bad_files(void) {
    static const char *const bad[] = {
        "", "{ \"format\": 1, \"coll", "[]", "{\"collections\":[]}", "{\"format\":1}", "{\"format\":1,\"collections\":[1]}",
        "{\"format\":1,\"collections\":[{\"id\":\"c\",\"mods\":[\"photo\"]}]}",
        "{\"format\":1,\"collections\":[{\"id\":\"c\",\"from\":\"\",\"mods\":[\"photo\"]},{\"id\":\"d\",\"from\":\"\",\"mods\":[1]}]}",
    };
    const CatCollection c = shelf("c", "", "was photo");
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        fresh();
        write_text(bad[i]);
        CHECK(!cat_collection_noted(&c, NULL, 0) && !cat_collection_is_on(&c), bad[i]);
        CHECK(strstr(logged, "mod-collections.json"), "it is logged");
        CHECK(cat_collection_apply(&c, &done) == 1, "and in nobody's way");
        restart();
        SAYS(noted(&c), "photo");   // written anew
    }
    fresh();
    restart();
    CHECK(!cat_collection_noted(&c, NULL, 0) && !logged[0], "no file yet: nothing to log");

    // a newer build's file: no notes from it, and it stays as it is
    static const char newer[] = "{\"format\":2,\"collections\":[{\"id\":\"c\",\"from\":\"\",\"mods\":[\"photo\"]}],\"more\":1}";
    fresh();
    write_text(newer);
    CHECK(!cat_collection_noted(&c, NULL, 0) && strstr(logged, "newer format"), "a newer format is not read");
    CHECK(cat_collection_apply(&c, &done) == 1, "the change is made");
    SAYS(noted(&c), "photo");
    CHECK(file_is(newer), "the newer build's file is left alone");
}

static void cannot_write(const char *tmp) {
    fresh();
    char nowhere[700];
    snprintf(nowhere, sizeof nowhere, "%s/no-such-folder/mod-collections.json", tmp);
    cat_collection_notes_file(nowhere);
    const CatCollection c = shelf("c", "", "photo");
    CHECK(cat_collection_apply(&c, &done) == 1 && row("photo")->on, "the change stands");
    CHECK(strstr(logged, "can't be written") != NULL, "it is logged");
    SAYS(noted(&c), "photo");   // until the game closes
    char line1[400], line2[400];
    cat_collection_done_text(&done, 0, line1, sizeof line1, line2, sizeof line2);
    SAYS(line1, "Turned on: photo");
    SAYS(line2, "");
}

static void is_on(void) {
    fresh();
    const CatCollection none = shelf("n", "", "gone ghost"), some = shelf("s", "", "was photo"), one = shelf("o", "", "was gone ghost");
    CHECK(!cat_collection_is_on(&none), "none of its mods is installed: not on");
    CHECK(!cat_collection_is_on(&some) && cat_collection_is_on(&one), "all that are installed");
    CatCollection old = shelf("v", "", "was");
    cat_text_copy(old.mods[0].range, sizeof old.mods[0].range, ">=9");
    CHECK(!cat_collection_is_on(&old), "at a version it doesn't take: not its mod");
}

// A source that takes the change of "photo", then puts the row back with its next set (a list that couldn't be written).
static int takes(const CatRow *r, int on) { (void)r, (void)on; return 0; }
static int puts_back(CatRow *rows, int *n, CatSetting *settings, int *ns) {
    (void)settings;
    *n = g_count, *ns = 0;
    rows[cat_find("photo")].on = 0;
    return 1;
}
static const CatSource kPutsBack = {.take = puts_back, .set_on = takes};

static void result(void) {
    char one[1200], two[1200];
    fresh();
    CatCollection c = shelf("c", "", "was pose photo gone ghost lib bad old");
    add_row("bad", 0)->health = CAT_HEALTH_BLOCKED;
    add_row("old", 0);
    cat_text_copy(row("gone")->name, CAT_NAME, "Gone Far");
    cat_text_copy(c.mods[7].range, sizeof c.mods[7].range, ">=9");
    apply_deps();
    CHECK(cat_collection_apply(&c, &done) == 3, "three");
    cat_collection_done_text(&done, 0, one, sizeof one, two, sizeof two);
    SAYS(one, "Turned on: lib, pose, photo");
    SAYS(two, "Already on: was. Not installed: Gone Far, ghost. Another version: old. Couldn't turn on: bad");
    cat_collection_done_text(&done, 1, one, sizeof one, two, sizeof two);
    SAYS(one, "Turned on: 3");
    SAYS(two, "Already on: 1. Not installed: 2. Another version: 1. Couldn't turn on: 1");
    cat_collection_done_text(&done, 0, NULL, 0, two, 24);   // either line alone, and no more than there is room for
    SAYS(two, "Already on: was. Not in");
    cat_collection_apply(&c, &done);
    cat_collection_done_text(&done, 0, one, sizeof one, two, sizeof two);
    SAYS(one, "Nothing was turned on.");
    SAYS(two, "Already on: was, pose, photo and 1 more. Not installed: Gone Far, ghost. Another version: old. Couldn't turn on: bad");

    // taken, then put back: it says so, and the note lets go of it
    fresh();
    cat_source_use(&kPutsBack);
    c = shelf("c", "", "pose photo");
    CHECK(cat_collection_apply(&c, &done) == 3, "taken");
    cat_collection_done_text(&done, 0, one, sizeof one, two, sizeof two);
    SAYS(one, "Turned on: lib, pose, photo");
    SAYS(two, "");
    cat_refresh();
    cat_collection_notes_watch();
    cat_collection_done_text(&done, 0, one, sizeof one, two, sizeof two);
    SAYS(one, "Turned on: lib, pose");
    SAYS(two, "Couldn't turn on: photo");
    SAYS(noted(&c), "lib pose");
    cat_source_use(NULL);

    // each language with 0, 1, 3 and 9 names of the full length, of 2-byte characters: whole characters, all of it there
    static const int counts[] = {0, 1, 3, 9};
    for (text_language = 0; text_language < TEXT_LANGUAGES; text_language++)
        for (int k = 0; k < 4; k++) {
            fresh();
            char ids[200] = "";
            for (int i = 0; i < counts[k]; i++) {
                char id[8];
                snprintf(id, sizeof id, "m%d", i);
                CatRow *r = add_row(id, 0);
                r->name[0] = (char)('a' + i);
                for (int b = 1; b + 1 < CAT_NAME - 1; b += 2) memcpy(r->name + b, "\xd0\x96", 2);
                r->name[CAT_NAME - 2] = 0;
                snprintf(ids + strlen(ids), sizeof ids - strlen(ids), "%s ", id);
            }
            apply_deps();
            const CatCollection many = shelf("many", "", ids);
            CHECK(cat_collection_apply(&many, &done) == counts[k], "all of them");
            cat_collection_done_text(&done, 0, one, sizeof one, two, sizeof two);
            int named = 0;
            for (int i = 0; i < counts[k]; i++) named += strstr(one, row(done.turned.id[i])->name) != NULL;
            CHECK(named == (counts[k] > 3 ? 3 : counts[k]) && !strstr(one, "%"), one);
            CHECK((counts[k] == 9) == (strstr(one, "6") != NULL), one);   // "and 6 more"
            CHECK(!counts[k] == !strcmp(one, menu_text(UI_CAT_COLL_NOTHING)) && !two[0], one);
            cat_collection_done_text(&done, 0, one, 60, NULL, 0);
            size_t at = strlen(one);
            while (at && ((unsigned char)one[at - 1] & 0xc0) == 0x80) at--;
            const unsigned char lead = at ? (unsigned char)one[at - 1] : 0;
            CHECK(strlen(one) - at + 1 == (size_t)(lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1), "no half character at the cut");
        }
    text_language = 0;
}

// ---- turning one off
static CatCollectionOff off;
static void shelves(const CatCollection *a, const CatCollection *b) {   // the ones the tab lists
    if (!g_shelves) g_shelves = calloc(CATC_MAX, sizeof *g_shelves);
    g_shelf_count = 0;
    if (a) g_shelves[g_shelf_count++] = *a;
    if (b) g_shelves[g_shelf_count++] = *b;
}
static const char *goes(const CatCollection *c) {   // the ids that would go off, in order
    static char out[2048];
    cat_collection_plan_off(c, &off);
    out[0] = 0;
    for (int i = 0; i < off.turn_off_count; i++) snprintf(out + strlen(out), sizeof out - strlen(out), "%s%s", i ? " " : "", cat_row(off.turn_off[i])->id);
    return out;
}
static const char *stays(void) {   // the ones that stay, and why, of the last goes()
    static const char *const kWhy[] = {"also", "needed", "before"};
    static char out[2048];
    out[0] = 0;
    for (int i = 0; i < off.stays_count; i++) {
        const CatCollectionStay s = off.stays[i];
        snprintf(out + strlen(out), sizeof out - strlen(out), "%s%s:%s%s%s", i ? " " : "", cat_row(s.row)->id, kWhy[s.why], s.who < 0 ? "" : "=",
                 s.who < 0 ? "" : s.why == CATN_ALSO_IN ? cat_collection(s.who)->id : cat_row(s.who)->id);
    }
    return out;
}
static const char *is_on_now(void) {
    static char out[2048];
    out[0] = 0;
    for (int i = 0; i < g_count; i++)
        if (g_rows[i].on) snprintf(out + strlen(out), sizeof out - strlen(out), "%s%s", out[0] ? " " : "", g_rows[i].id);
    return out;
}

static void only_what_it_turned_on(void) {
    char one[600], two[600];
    for (int reopened = 0; reopened < 2; reopened++) {   // the second time the game was closed in between
        fresh();
        add_row("mine", 1);
        apply_deps();
        const CatCollection c = shelf("c", "m", "was mine pose photo gone ghost");
        shelves(&c, NULL);
        CHECK(cat_collection_apply(&c, &done) == 3, "on");
        if (reopened) restart();
        SAYS(goes(&c), "pose photo lib");   // what needs others first
        SAYS(stays(), "was:before mine:before");
        CHECK(off.noted, "by its note");
        CHECK(cat_collection_apply_off(&c, &done) == 3, "three go");
        SAYS(is_on_now(), "was mine");
        cat_collection_done_text(&done, 0, one, sizeof one, two, sizeof two);
        SAYS(one, "Turned off: pose, photo, lib");
        SAYS(two, "Still on: was, mine");
        cat_collection_done_text(&done, 1, one, sizeof one, two, sizeof two);
        SAYS(one, "Turned off: 3");
        SAYS(two, "Still on: 2");
        CHECK(!cat_collection_noted(&c, NULL, 0) && !cat_collection_is_on(&c), "it is off");
        // so a second press doesn't walk on to the player's own
        SAYS(goes(&c), "");
        CHECK(!cat_collection_apply_off(&c, &done), "nothing");
        SAYS(is_on_now(), "was mine");
        restart();
        CHECK(!cat_collection_noted(&c, NULL, 0), "the note is gone from the file too");
        cat_collection_notes_watch();
        CHECK(cat_collection_apply(&c, &done) == 3 && row("pose")->on, "and on again is the way back");
    }
}

static void shared_with_another(void) {
    fresh();
    const CatCollection a = shelf("a", "", "photo was"), b = shelf("b", "", "photo pose");
    shelves(&a, &b);
    cat_collection_apply(&a, &done);
    SAYS(goes(&a), "photo");   // b lists it, but was never turned on
    cat_collection_apply(&b, &done);
    SAYS(goes(&a), "");
    SAYS(stays(), "photo:also=b was:before");
    CHECK(!cat_collection_apply_off(&a, &done) && row("photo")->on, "it stays");
    CHECK(!cat_collection_noted(&a, NULL, 0), "a's note went");
    restart();
    SAYS(noted(&b), "lib pose photo");
    SAYS(goes(&b), "photo pose lib");
    CHECK(cat_collection_apply_off(&b, &done) == 3, "and goes with b");
    SAYS(is_on_now(), "was");

    // one the player had on before stays the player's, though the other collection lists it
    fresh();
    const CatCollection d = shelf("d", "", "was photo"), e = shelf("e", "", "was pose");
    shelves(&d, &e);
    cat_collection_apply(&d, &done), cat_collection_apply(&e, &done);
    SAYS(goes(&d), "photo");
    SAYS(stays(), "was:also=e");
    cat_collection_apply_off(&d, &done), cat_collection_apply_off(&e, &done);
    SAYS(is_on_now(), "was");

    // the other one's mod is gone, or lists it at a version that isn't there: nobody else has it
    fresh();
    shelves(&a, &b);
    cat_collection_apply(&a, &done), cat_collection_apply(&b, &done);
    shelves(&a, NULL);
    SAYS(goes(&a), "photo");
    CatCollection old = b;
    cat_text_copy(old.mods[0].range, sizeof old.mods[0].range, ">=9");
    shelves(&a, &old);
    SAYS(goes(&a), "photo");
    CatCollection same = b;   // of another mod, under a's id: another collection
    cat_text_copy(same.id, CAT_ID, "a"), cat_text_copy(same.from_mod, CAT_ID, "x");
    cat_collection_notes_add(&same, (const char (*)[CAT_ID])row("pose")->id, 1);
    shelves(&a, &same);
    SAYS(goes(&a), "");
}

static void needed_by_others(void) {
    fresh();
    need(add_row("user", 1), "mid");
    need(add_row("mid", 0), "photo");
    row("user")->on = 0;
    apply_deps();
    const CatCollection c = shelf("c", "", "mid pose");
    shelves(&c, NULL);
    cat_collection_apply(&c, &done);
    SAYS(goes(&c), "mid pose photo lib");
    set("user", 1);   // the player's, outside the collection: needs mid, and photo through it
    SAYS(goes(&c), "pose lib");
    SAYS(stays(), "mid:needed=user photo:needed=mid");
    const CatCollection turned = shelf("c", "", "photo mid pose");   // whatever the order they are listed in
    SAYS(goes(&turned), "pose lib");
    CHECK(cat_collection_apply_off(&c, &done) == 2, "two");
    SAYS(is_on_now(), "was photo user mid");
    CHECK(row("user")->health != CAT_HEALTH_BLOCKED, "nothing breaks");
    set("user", 0);
    CHECK(!cat_collection_is_on(&c), "what stayed is the player's own from then on");

    // two that need each other both go
    fresh();
    need(add_row("x", 0), "y"), need(add_row("y", 0), "x"), need(row("photo"), "x");
    apply_deps();
    const CatCollection pair = shelf("p", "", "photo x");
    shelves(&pair, NULL);
    CHECK(cat_collection_apply(&pair, &done) == 3, "all three on");
    SAYS(goes(&pair), "photo x y");
    CHECK(cat_collection_apply_off(&pair, &done) == 3, "all three off");
}

static void the_players_choice(void) {
    fresh();
    const CatCollection c = shelf("c", "", "photo pose");
    shelves(&c, NULL);
    cat_collection_apply(&c, &done);
    set("photo", 0);
    cat_collection_notes_watch();
    set("photo", 1);
    SAYS(goes(&c), "pose lib");
    SAYS(stays(), "photo:before");

    // a changed setting doesn't make it the player's own, and is kept
    fresh();
    cat_collection_apply(&c, &done);
    CatSetting *s = &g_settings[g_setting_count++];
    memset(s, 0, sizeof *s);
    s->row = cat_find("photo"), row("photo")->setting_count = 1;
    snprintf(s->stored, sizeof s->stored, "b:1");
    g_generation++;
    CHECK(cat_collection_apply_off(&c, &done) == 3 && !row("photo")->on, "it goes");
    SAYS(g_settings[0].stored, "b:1");

    // the collection's file lists other mods by now: the note decides
    fresh();
    cat_collection_apply(&c, &done);
    const CatCollection newer = shelf("c", "", "was");
    shelves(&newer, NULL);
    SAYS(goes(&newer), "photo pose lib");
    SAYS(stays(), "was:before");
}

static void without_a_note(void) {
    static const char *const files[] = {
        NULL, "{ \"format\": 1, \"coll", "{\"format\":2,\"collections\":[{\"id\":\"c\",\"from\":\"m\",\"mods\":[\"photo\"]}]}",
        "{\"format\":1,\"collections\":[{\"id\":\"c\",\"from\":\"other\",\"mods\":[\"photo\"]}]}",
    };
    const CatCollection c = shelf("c", "m", "was photo");
    for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
        fresh();
        shelves(&c, NULL);
        if (files[i]) write_text(files[i]);
        SAYS(goes(&c), "");   // only some on: it is not on, and nothing is offered
        SAYS(stays(), "was:before");
        row("photo")->on = 1;
        apply_deps();
        SAYS(goes(&c), "was photo");
        CHECK(!off.noted && !off.stays_count, "all of them, and it says so");
        CHECK(cat_collection_apply_off(&c, &done) == 2, "both");
        if (i == 2) CHECK(file_is(files[2]), "a newer build's file stays");
    }
    // the other reasons hold without one too
    fresh();
    const CatCollection d = shelf("d", "", "was lib photo"), e = shelf("e", "", "photo pose");
    shelves(&d, &e);
    cat_collection_apply(&e, &done);
    CHECK(cat_collection_is_on(&d), "on by all its mods");
    SAYS(goes(&d), "was");
    SAYS(stays(), "lib:needed=pose photo:also=e");
    cat_collection_apply_off(&d, &done);
    SAYS(noted(&e), "photo lib pose");
}

static void not_there(void) {
    fresh();
    const CatCollection c = shelf("c", "", "was photo pose gone ghost");
    shelves(&c, NULL);
    cat_collection_apply(&c, &done);
    row("photo")->flags |= CAT_F_AVAILABLE, row("photo")->on = 0;   // removed since
    apply_deps();
    SAYS(goes(&c), "pose lib");
    SAYS(stays(), "was:before");
    CHECK(cat_collection_is_on(&c), "still on");
    CHECK(cat_collection_apply_off(&c, &done) == 2 && done.turned.count == 2, "only what is there counts");
    CHECK(!cat_collection_noted(&c, NULL, 0) && !cat_collection_is_on(&c), "the removed one holds no note back");
    // everything it turned on was removed: it isn't on
    fresh();
    const CatCollection one = shelf("o", "", "was photo pose");
    cat_collection_notes_add(&one, (const char (*)[CAT_ID])row("was")->id, 1);
    CHECK(cat_collection_is_on(&one), "on by its note");
    row("was")->flags |= CAT_F_AVAILABLE, row("was")->on = 0;
    apply_deps();
    cat_collection_notes_watch();
    CHECK(cat_collection_noted(&one, NULL, 0) == 1 && !cat_collection_is_on(&one), "a note of removed mods alone doesn't make it on");
}

static int refuses_lib_user(const CatRow *r, int on) { return !on && !strcmp(r->id, "pose") ? -1 : 0; }
static int photo_is_back(CatRow *rows, int *n, CatSetting *settings, int *ns) {
    (void)settings;
    *n = g_count, *ns = 0;
    rows[cat_find("photo")].on = 1;
    return 1;
}
static const CatSource kRefuses = {.take = photo_is_back, .set_on = refuses_lib_user};

// The switch takes no "lib" (too many script mods, or its list can't be written).
static int refuses_lib(const CatRow *r, int on) { return on && !strcmp(r->id, "lib") ? -1 : 0; }
static int no_change(CatRow *rows, int *n, CatSetting *settings, int *ns) { return (void)rows, (void)n, (void)settings, (void)ns, 0; }
static const CatSource kNoLib = {.take = no_change, .set_on = refuses_lib};
static void needed_one_refused(void) {
    char one[600], two[600];
    fresh();
    need(add_row("hat", 0), "pose");
    apply_deps();
    const CatCollection c = shelf("c", "", "hat pose photo");
    cat_source_use(&kNoLib);
    CHECK(cat_collection_apply(&c, &done) == 1 && row("photo")->on, "only photo");
    CHECK(!row("lib")->on && !row("pose")->on && !row("hat")->on, "none goes on without what it needs, at any depth");
    cat_collection_done_text(&done, 0, one, sizeof one, two, sizeof two);
    SAYS(one, "Turned on: photo");
    SAYS(two, "Couldn't turn on: lib, pose, hat");
    SAYS(noted(&c), "photo");
    cat_source_use(NULL);
}

static void refused(void) {
    char one[600], two[600];
    fresh();
    const CatCollection c = shelf("c", "", "was pose photo");
    shelves(&c, NULL);
    cat_collection_apply(&c, &done);
    cat_source_use(&kRefuses);
    CHECK(cat_collection_apply_off(&c, &done) == 1, "only photo");
    CHECK(row("pose")->on && row("lib")->on && row("pose")->health != CAT_HEALTH_BLOCKED, "what a refused one needs stays with it");
    cat_collection_done_text(&done, 0, one, sizeof one, two, sizeof two);
    SAYS(one, "Turned off: photo");
    SAYS(two, "Still on: was. Couldn't turn off: pose, lib");
    SAYS(noted(&c), "lib pose");   // for another try
    CHECK(cat_collection_is_on(&c), "it still counts as on");
    cat_refresh();   // the source's next set has photo on again
    cat_collection_done_text(&done, 0, one, sizeof one, two, sizeof two);
    SAYS(one, "Nothing was turned off.");
    SAYS(two, "Still on: was. Couldn't turn off: pose, lib, photo");
    cat_source_use(NULL);

    // the notes can't be written: the change stands
    fresh();
    cat_collection_apply(&c, &done);
    char nowhere[760];
    snprintf(nowhere, sizeof nowhere, "%s/x/y", file);
    cat_text_copy(g_coll_path, sizeof g_coll_path, nowhere);
    CHECK(cat_collection_apply_off(&c, &done) == 3 && strstr(logged, "can't be written"), "off, and logged");
    CHECK(!cat_collection_is_on(&c), "off for this run");
}

static void off_words(void) {
    static const int counts[] = {0, 1, 3, 9};
    char one[1200], two[1200];
    for (text_language = 0; text_language < TEXT_LANGUAGES; text_language++)
        for (int k = 0; k < 4; k++) {
            fresh();
            memset(&done, 0, sizeof done);
            done.off = 1;
            for (int i = 0; i < counts[k]; i++) {
                char id[8];
                snprintf(id, sizeof id, "x%d", i), cat_id_list_add(&done.turned, id), add_row(id, 0);
                snprintf(id, sizeof id, "y%d", i), cat_id_list_add(&done.already, id), add_row(id, 1);
            }
            cat_collection_done_text(&done, 0, one, sizeof one, two, sizeof two);
            CHECK(!counts[k] == !strcmp(one, menu_text(UI_CAT_COLL_NOTHING_OFF)) && !counts[k] == !two[0], one);
            CHECK((counts[k] == 9) == (strstr(one, "6") != NULL) && (counts[k] == 9) == (strstr(two, "6") != NULL), two);
            CHECK(!strchr(one, '%') && !strchr(two, '%') && !strstr(one, "x3") && !strstr(two, "y3"), one);
            if (counts[k]) CHECK(strstr(one, "x0") && strstr(two, "y0") && strcmp(one, two), one);
        }
    text_language = 0;
}

// A mod that needs one part of an entry in parts: that part goes on, and the entry is the collection's only when it was off.
static void needs_a_part(void) {
    for (int was = 0; was < 2; was++) {
        fresh();
        const int kit = g_count;
        add_row("kit", was)->flags |= CAT_F_PARTS;
        memset(g_settings, 0, 2 * sizeof *g_settings), g_setting_count = 2;
        for (int i = 0; i < 2; i++) {
            g_settings[i].row = kit, snprintf(g_settings[i].key, CAT_ID, "%c", 'a' + i);
            snprintf(g_settings[i].stored, sizeof g_settings[i].stored, "b:%d", was && !i);
        }
        CatRow *user = add_row("user", 0);
        need(user, "kit.b"), cat_dep_find_part(&user->needs[0], g_rows, g_count, &g_settings[1]), apply_deps();
        const CatCollection c = shelf("tools", "", "user");
        CHECK(cat_collection_apply(&c, &done) == (was ? 1 : 2) && row("user")->on && row("kit")->on, "the mod and what it needs");
        CHECK(!strcmp(g_settings[1].stored, "b:1") && (g_settings[0].stored[2] == '1') == was, "only the part it needs");
        SAYS(noted(&c), was ? "user" : "kit user");
    }
}

int main(int argc, char **argv) {
    if (!rows_room()) return 2;
    if (argc != 2) return 2;
    snprintf(file, sizeof file, "%s/mod-collections.json", argv[1]);
    what_is_noted();
    turned_off_since();
    bad_files();
    cannot_write(argv[1]);
    is_on();
    result();
    only_what_it_turned_on();
    shared_with_another();
    needed_by_others();
    the_players_choice();
    without_a_note();
    not_there();
    refused();
    needed_one_refused();
    needs_a_part();
    off_words();
    if (!failed) printf("ok\n");
    return failed;
}
