// What the catalog says and asks about saves that need a mod (runtime/mod_catalog_saves.h), for
// tests/mod_catalog_saves_test.py, on made rows. Which saves need which mod is a table here (saves_need_count); the
// words are runtime/ui_text.c's (the .py writes them into mod_catalog_saves_texts.h, in every menu language). Prints
// "ok" and returns 0, or names the checks that failed and returns 1.
#include "../runtime/mod_catalog.c"
#include "mod_catalog_fixture.c"
#include "../runtime/mod_catalog_version.c"
#include "../runtime/mod_catalog_deps.c"
#include "../runtime/mod_catalog_saves.c"

static const char *lang = "en";
const char *menu_lang(void) { return lang; }
#include "mod_catalog_saves_texts.h"

#include <stdio.h>

static int failed;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s (line %d)\n", what, __LINE__); failed = 1; } } while (0)

static struct { const char *needs[3]; } saves[8];
static int nsaves, asked;
static uint32_t serial = 1;
static uint64_t clock_ms = 1000;
uint64_t plat_now_ns(void) { return clock_ms * 1000000; }
int saves_need_count(int (*wanted)(const char *id, void *ctx), void *ctx) {
    int n = 0;
    asked++;
    for (int i = 0; i < nsaves; i++) {
        int hit = 0;
        for (int k = 0; k < 3 && saves[i].needs[k]; k++) hit |= wanted(saves[i].needs[k], ctx);
        n += hit;
    }
    return n;
}
uint32_t mod_state_needs_serial(void) { return serial; }
// a folded row "kit" with the parts kit-a and kit-b, keys "a" and "b"
static int part_of(const char *id) {
    for (int i = 0; !strncmp(id, "kit-", 4) && i < g_setting_count; i++)
        if (!strcmp(g_settings[i].key, id + 4)) return i;
    return -1;
}
int cat_part_id(int row, const char *part, char *out, size_t cap) {
    return strcmp(cat_row(row)->id, "kit") ? 0 : snprintf(out, cap, "kit-%s", part) < (int)cap;
}
static char part_set[16];
static int set_part(int row, const char *part, int on) { return snprintf(part_set, sizeof part_set, "%d %s %d", row, part, on), 0; }
static const CatSource source = {.set_part = set_part, .part = part_of};
int cat_row_waits_for_start(const CatRow *r) { return (r->flags & CAT_F_PENDING) != 0; }   // runtime/mod_catalog_restart.c

static int add(const char *id, int on, int which, const char *text) {
    CatRow *r = &g_rows[g_count++];
    snprintf(r->id, sizeof r->id, "%s", id);
    snprintf(r->name, sizeof r->name, "%s", id);
    r->on = on, r->saves_which = which;
    snprintf(r->saves_text, sizeof r->saves_text, "%s", text);
    return g_count - 1;
}
static void need(const char *a, const char *b) { saves[nsaves].needs[0] = a, saves[nsaves++].needs[1] = b; }

static void counts(int land, int kit) {
    CHECK(cat_saves_of(land) == 2, "land's saves");
    int before = asked;
    CHECK(cat_saves_of(land) == 2 && asked == before, "kept, not asked again each frame");
    need("land", NULL), serial++;
    CHECK(cat_saves_of(land) == 3, "a save written: asked again");
    nsaves--, clock_ms += 500;
    CHECK(cat_saves_of(land) == 2, "and after half a second");
    CHECK(cat_saves_of(kit) == 1, "a folded row counts its parts");
    CHECK(cat_saves_of_mod("kit-b") == 1 && !cat_saves_of_mod("kit-a") && !cat_saves_of_mod(""), "one part");
    int both[] = {land, kit};
    CHECK(cat_saves_of_rows(both, 2) == 3 && !cat_saves_of_rows(both, 0), "each save once");
}

static void asks(int land, int kit, int lib, int plain) {
    CatSavesAsk a;
    CHECK(!cat_saves_ask(&plain, 1, NULL, 0, &a) && !cat_saves_ask(NULL, 0, &plain, 1, &a), "nothing to say: no question");
    CHECK(cat_saves_ask(&lib, 1, NULL, 0, &a) && a.says_count == 1 && a.says[0] == lib && !a.saves, "on: its sentence");
    CHECK(!cat_saves_ask(&land, 1, NULL, 0, &a), "on already: said before");
    int on[] = {plain, lib};
    CHECK(cat_saves_ask(on, 2, NULL, 0, &a) && a.says_count == 1 && a.says[0] == lib, "also as another mod's need");
    CHECK(cat_saves_ask_files(lib, &a) && a.says_count == 1 && a.says[0] == lib && !cat_saves_ask_files(land, &a) && !cat_saves_ask_files(-1, &a), "the files of a mod");
    CatRow *k = &g_rows[kit];
    const CatRow was = *k;
    k->on = 1, k->flags |= CAT_F_PARTS, k->saves_which = MOD_SAVES_NEW;
    CHECK(!cat_saves_ask(&kit, 1, NULL, 0, &a) && cat_saves_ask_files(kit, &a) && a.says_count == 1 && a.says[0] == kit, "new parts of an entry that is on");
    k->on = 0;
    CHECK(cat_saves_ask_files(kit, &a) && a.says_count == 1, "off: said once");
    *k = was;
    CHECK(!cat_saves_ask(NULL, 0, &lib, 1, &a), "off with no save that needs it: no question");
    int off[] = {land, plain, kit};
    CHECK(cat_saves_ask(NULL, 0, off, 1, &a) && a.saves == 2 && a.mods == 1, "off with saves");
    CHECK(cat_saves_ask(NULL, 0, off, 3, &a) && a.saves == 3 && a.mods == 2, "several off, each save once");
}

static void diffs(int land, int kit, int lib) {
    CatDiffEntry e[4];
    memset(e, 0, sizeof e);
    CatDiff d = {e, 1, 4};
    CatSavesAsk a;
    e[0].kind = CATD_TURN_ON, e[0].row = lib;
    CHECK(cat_saves_ask_diff(&d, &a) && a.says_count == 1 && !a.saves, "a profile turns it on");
    e[1].kind = CATD_TURN_OFF, e[1].row = land, d.count = 2;
    CHECK(cat_saves_ask_diff(&d, &a) && a.says_count == 1 && a.saves == 2 && a.mods == 1, "one on, one off: one question");
    e[2].kind = CATD_SETTING, e[2].row = kit, d.count = 3;
    snprintf(e[2].key, sizeof e[2].key, "a"), snprintf(e[2].to, sizeof e[2].to, "b:0");
    CHECK(cat_saves_ask_diff(&d, &a) && a.saves == 2 && a.mods == 1, "a part no save needs");
    snprintf(e[2].key, sizeof e[2].key, "b");
    CHECK(cat_saves_ask_diff(&d, &a) && a.saves == 3 && a.mods == 2, "a part a save needs");
    snprintf(e[2].to, sizeof e[2].to, "b:1");
    CHECK(cat_saves_ask_diff(&d, &a) && a.saves == 2, "a part that turns on takes nothing away");
    e[3].kind = CATD_TURN_OFF, e[3].row = -1, d.count = 4;
    CHECK(cat_saves_ask_diff(&d, &a) && a.saves == 2, "a mod that isn't installed");
}

static void one_mod(int land, int kit) {
    int on = -1;
    CHECK(cat_saves_mod_row("land", &on) == land && on == 1, "a mod's row");
    CHECK(cat_saves_mod_row("gone", &on) == -1 && !on, "not installed");
    CHECK(cat_saves_mod_row("shelf", &on) == -1, "only in the library");
    CHECK(cat_saves_mod_row("kit-b", &on) == kit && !on, "a part that is off");
    CHECK(cat_saves_mod_row("kit-a", &on) == kit && on == 1, "a part that is on");
    cat_saves_mod_set("kit-b", 1);
    char want[16];
    snprintf(want, sizeof want, "%d b 1", kit);
    CHECK(!strcmp(part_set, want), part_set);
}

static ModNeed named(const char *id) {
    ModNeed m = {{0}, {0}, {0}};
    snprintf(m.id, sizeof m.id, "%s", id);
    return m;
}

// Turning on all that a save needs: rows a and b are off, b needs c (off), a conflicts with d (on), then a with b.
static void turning_on(int land, int shelf) {
    const int a = add("a", 0, 1, ""), b = add("b", 0, 1, ""), c = add("c", 0, 0, ""), d = add("d", 1, 0, "");
    g_rows[b].need_count = 1, snprintf(g_rows[b].needs[0].id, sizeof g_rows[b].needs[0].id, "c");
    g_rows[a].conflict_count = 1, snprintf(g_rows[a].conflicts[0].id, sizeof g_rows[a].conflicts[0].id, "d");
    CHECK(cat_saves_need_state("a") == CAT_NEED_OFF && cat_saves_need_state("gone") == CAT_NEED_GONE, "off, not installed");
    CHECK(cat_saves_need_state("shelf") == CAT_NEED_GONE && shelf >= 0, "only in the library");
    CHECK(cat_saves_need_state("land") == CAT_NEED_IDLE, "on, nothing waits");
    g_rows[land].flags |= CAT_F_PENDING, g_rows[land].applies = CAT_APPLIES_RESTART;
    CHECK(cat_saves_need_state("land") == CAT_NEED_WAITS, "on, waits for the next start");
    g_rows[land].flags &= ~CAT_F_PENDING;
    const ModNeed needs[] = {named("a"), named("b"), named("land"), named("gone")};
    static CatPlan p;
    cat_saves_plan(needs, 4, &p);
    CHECK(!p.blocked[0] && p.turn_on_count == 1 && p.turn_on[0] == c, "what the save's mods need comes on too");
    CHECK(p.turn_off_count == 1 && p.turn_off[0] == d, "what clashes with them goes off");
    const ModNeed chain[] = {named("b"), named("c")};
    cat_saves_plan(chain, 2, &p);
    CHECK(!p.turn_on_count && !p.blocked[0], "one the save needs itself isn't listed again");
    snprintf(g_rows[a].conflicts[0].id, sizeof g_rows[a].conflicts[0].id, "b");
    cat_saves_plan(needs, 4, &p);
    CHECK(!strcmp(p.blocked, "a and b conflict"), p.blocked);
    snprintf(g_rows[a].conflicts[0].id, sizeof g_rows[a].conflicts[0].id, "land");
    cat_saves_plan(needs, 4, &p);
    CHECK(p.blocked[0] && !p.turn_off_count, "nor does a mod of the save's go off for another");
    cat_saves_plan(needs + 3, 1, &p);
    CHECK(!p.blocked[0] && !p.turn_on_count && !p.turn_off_count, "none installed");
}

static void words(int land, int lib) {
    static const struct { const char *lang; int saves, mods; const char *start; } t[] = {
        {"en", 1, 1, "1 of your saves needs this mod. The game asks before it loads that save while the mod is off."},
        {"en", 3, 1, "3 of your saves need this mod. The game asks before it loads one of them while the mod is off."},
        {"en", 1, 2, "1 of your saves needs these mods."}, {"en", 5, 2, "5 of your saves need these mods."},
        {"en", 21, 1, "21 of your saves need this mod."},
    };
    char s[600];
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
        lang = t[i].lang;
        cat_saves_line(t[i].saves, t[i].mods, s, sizeof s);
        CHECK(!strncmp(s, t[i].start, strlen(t[i].start)), s);
    }
    lang = "en";
    CHECK(!strcmp(cat_saves_sentence(cat_row(land)), "Every save you make while this mod is on will need it."), "the catalog's own sentence");
    CHECK(!strcmp(cat_saves_sentence(cat_row(lib)), "Mine."), "the author's");
    CHECK(!cat_saves_sentence(cat_row(cat_find("plain"))) && !cat_saves_sentence(NULL), "none");
}

int main(void) {
    if (!cat_source_use(&source)) return 2;
    const int land = add("land", 1, 1, ""), plain = add("plain", 1, 0, ""), lib = add("lib", 0, 2, "Mine.");
    const int kit = add("kit", 1, 0, ""), shelf = add("shelf", 0, 0, "");
    g_rows[kit].flags |= CAT_F_PARTS, g_rows[shelf].flags |= CAT_F_AVAILABLE;
    for (int i = 0; i < 2; i++) {
        CatSetting *s = &g_settings[g_setting_count++];
        s->row = kit;
        snprintf(s->key, sizeof s->key, "%c", 'a' + i), snprintf(s->stored, sizeof s->stored, "b:%d", !i);
    }
    need("land", NULL), need("other", "land"), need("kit-b", NULL), need("gone", NULL);
    counts(land, kit);
    asks(land, kit, lib, plain);
    diffs(land, kit, lib);
    one_mod(land, kit);
    words(land, lib);
    turning_on(land, shelf);
    if (!failed) printf("ok\n");
    return failed;
}
