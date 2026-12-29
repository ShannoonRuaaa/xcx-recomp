// runtime/feats.c on its own, for tests/feats_test.py: the tiers, counting with the mod on or off, the per-save values the mod
// state keeps (dates per tier, the seen mark), a load bringing them back, and the Feats screen's open and close with
// the game's input blocked meanwhile. Then mods' feats through the real mod_feats.c: declared, counted, kept per save under
// the mod's id, gone with the mod and back with it, and unharmed by its updates. No game files.
#include <stdio.h>
#include "../runtime/feats.c"
#include "../runtime/feats_text.c"
#include "../runtime/mod_feats.c"
#include "../runtime/mod_feats_text.c"

static int on_setting, fails, current = 1, build_ok = 1, screen_busy_now;
static uint32_t loads, switches;
static int screen_block = -1;   // the last input_screen call
static struct { char name[96]; uint32_t v; } vals[256];
static int nvals;

// the mod's switch (mod_switch.c, tests/target_lines_test.py): asked with its id, its old key and that key's on word
int mod_switch_on(ModSwitch *s) { return !strcmp(s->feature, "feats") && !strcmp(s->env, "XCX_FEATS") && !strcmp(s->on_words, "1") && on_setting; }
static int texts_read;
int folder_texts_load(FolderTexts *t) { texts_read += t == &feats_texts || t == &feats_row_text; return 0; }
uint32_t mod_state_loads(void) { return loads + switches; }
uint32_t mod_state_save_loads(void) { return loads; }
static uint32_t forgets;
uint32_t mod_state_forgets(void) { return forgets; }
int mod_state_current(void) { return current; }
void mod_state_owner(const char *id) { (void)id; }
int mod_state_value(const char *owner, const char *name, uint32_t *v) {
    (void)owner;
    for (int i = 0; i < nvals; i++)
        if (!strcmp(vals[i].name, name)) return *v = vals[i].v, 1;
    return 0;
}
void mod_state_set_value(const char *owner, const char *name, uint32_t v) {
    (void)owner;
    for (int i = 0; i < nvals; i++)
        if (!strcmp(vals[i].name, name)) { vals[i].v = v; return; }
    if (nvals < 256) snprintf(vals[nvals].name, sizeof vals[0].name, "%s", name), vals[nvals++].v = v;
}
int rt_world_loaded(void) { return 0; }   // the sampling part needs the game; not run here
static uint64_t now_ms = 5000;
uint64_t kern_now_ns(void) { return now_ms * 1000000; }
void rt_log(const char *fmt, ...) { (void)fmt; }
const RtLoaded *ldr_module(int i) { (void)i; return NULL; }
uint32_t mem_query(uint64_t a, RtMemoryInfo *out) { (void)a; (void)out; return 1; }   // nothing mapped: guest reads stay off
uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) { (void)c, (void)fn, (void)n; return 0; }
uint64_t battle_actor_leader(void) { return 0; }
int cfg_int(const char *name) { (void)name; return 0; }
int battle_actors_available(void) { return build_ok; }
static int notice_now;
int field_hud_away(void) { return screen_busy_now; }
int field_notice_up(void) { return notice_now; }
static int toast_now;
int mod_toast_now(char *out, int cap, uint64_t *at_ms) { (void)out, (void)cap, (void)at_ms; return toast_now; }
static const char *off_mod = "";   // a script mod switched off since the start, as mod_rules.c has read it
static uint32_t rules_read;
int mod_rules_mod_off(const char *owner) { return !strcmp(owner, off_mod); }
uint32_t mod_rules_mods_generation(void) { return rules_read; }
void input_screen(int open) { screen_block = open; }
const char *ui_text_in(const char *lang, UiTextId id) { (void)lang; return id == UI_MENU_MOVED_DESC ? "%u / %u beaten" : "game text"; }
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
static uint32_t generation;
static const char *left_out_mod = "";
uint32_t romfs_mods_generation(void) { return generation; }
int romfs_mods_unmet(const char *id, char *why, size_t cap) { (void)why, (void)cap; return !strcmp(id, left_out_mod); }
// texts of a mod's folder: English and German files, and what the menu's language shows
static const char *menu = "en";
const char *menu_lang(void) { return menu; }
const char *folder_text(const FolderTexts *t, int i) { (void)t; return i ? "shown desc" : "shown"; }
const char *folder_text_in(const FolderTexts *t, const char *lang, int i) {
    (void)t;
    return !strcmp(lang, "en") ? (i ? "en desc" : "en name") : !strcmp(lang, "de") && !i ? "de name" : NULL;
}
static uint32_t val(const char *name) { uint32_t v = 0; return mod_state_value("feats", name, &v) ? v : 0xffffffffu; }

#define WANT(cond, ...) do { if (!(cond)) fails++, printf("FAIL line %d: ", __LINE__), printf(__VA_ARGS__), puts(""); } while (0)

// The present at a time: the cards move on.
static void at_ms(uint64_t t) { now_ms = t, rt_feats_update(); }
// Two features with feats of their own, the second sorted before the first.
static int chain_shown = 1;
static int chain_is_shown(void) { return chain_shown; }
static const FeatDef chain_defs[] = {
    {.name = "chain", .title = UI_MENU_TARGET_LINES, .desc = UI_MENU_MOVED_DESC, .goals = {10, 25, 50, 100}},
    {.name = "top_chests", .title = UI_MENU_TARGET_LINES, .desc = UI_MENU_MOVED_DESC, .goals = {1, 10, 50, 100}}};
static const FeatGroup chain_group = {.id = "chain", .title = UI_MENU_TARGET_LINES, .order = 20, .shown = chain_is_shown, .defs = chain_defs, .n = 2};
static const FeatDef late_defs[] = {{.name = "late", .title = UI_MENU_MOVED, .desc = UI_MENU_MOVED_DESC, .goals = {1, 2, 3, 4}}};
static const FeatGroup late_group = {.id = "late", .title = UI_MENU_MOVED, .order = 10, .defs = late_defs, .n = 1};
static int CHAIN = -1;

static void folder_names(void) {
    // the game's own group: its numbers in the folder's list are the right names
    static const char *const own[MINE][2] = {{"feat.tyrants", "feat.tyrants.desc"}, {"feat.distance", "feat.distance.desc"},
                                             {"feat.overdrive", "feat.overdrive.desc"}};
    for (int i = 0; i < MINE; i++)
        WANT(defs[i].texts == &feats_texts && !strcmp(uses[defs[i].title].name, own[i][0]) && !strcmp(uses[defs[i].desc].name, own[i][1]), "%s", own[i][0]);
    WANT(!strcmp(uses[defs[DISTANCE].part_title[FOOT]].name, "part.foot") && !strcmp(uses[defs[DISTANCE].part_title[SKELL]].name, "part.skell") &&
         !strcmp(uses[defs[DISTANCE].part_title[FLIGHT]].name, "part.flight") && game_group.texts == &feats_texts &&
         !strcmp(uses[game_group.title].name, "group.general"), "the parts and the heading");
    static FolderTexts t = {"m", FOLDER_TEXT_MENU, NULL, 2, NULL};
    static const FeatDef d = {.name = "f", .texts = &t, .title = 0, .desc = 1, .part = {"p"}, .part_title = {1}};
    static const FeatGroup g = {.id = "f", .texts = &t, .title = 0, .defs = &d, .n = 1};
    WANT(!strcmp(feats_name_in(&d, "en"), "en name"), "before the texts are loaded: %s", feats_name_in(&d, "en"));
    t.now = (const char *const *)&t;   // loaded
    WANT(!strcmp(feats_name_in(&d, "en"), "shown") && !strcmp(feats_desc_in(&d, "en"), "shown desc") &&
         !strcmp(feats_section_in(&g, "en"), "shown") && !strcmp(feats_part_in(&d, 0, "en"), "shown desc"), "the menu's language");
    WANT(!strcmp(feats_name_in(&d, "de"), "de name") && !strcmp(feats_desc_in(&d, "de"), "en desc") &&
         !strcmp(feats_section_in(&g, "fr"), "en name"), "another language, else English");
    WANT(!strcmp(feats_name_in(&chain_defs[0], "de"), "game text"), "a feat with the menu's own texts");

    // one-line cards: asked for, refused, or by how many there are; the heading's total
    FeatGroup c = {.id = "c", .title = UI_MENU_TARGET_LINES, .total = UI_MENU_MOVED_DESC};
    WANT(!feats_compact(&c, FEATS_FULL_MAX) && feats_compact(&c, FEATS_FULL_MAX + 1), "by their number");
    c.compact = 1;
    WANT(feats_compact(&c, 1), "asked for");
    c.compact = -1;
    WANT(!feats_compact(&c, 50), "refused");
    char of[48];
    feats_total_in(&c, 5, 12, of, sizeof of, "en");
    WANT(!strcmp(of, "5 / 12 beaten"), "the total: %s", of);
    c.total = UI_MENU_TARGET_LINES;   // a text without the numbers
    feats_total_in(&c, 5, 12, of, sizeof of, "en");
    WANT(!strcmp(of, "5 / 12"), "a total without its numbers: %s", of);
    c.total = 0;
    feats_total_in(&c, 0, 3, of, sizeof of, "fr");
    WANT(!strcmp(of, "0 / 3"), "no total text: %s", of);
}

// ---- Mods' feats
static ModFeatSet mod_set;   // large
static void set_text(ModFeatText *t, const char *lang, const char *s) { mod_feats_text(t, lang, strlen(lang), s, strlen(s), MOD_FEAT_DESC_MAX); }
static const ModFeatSet *a_set(const char *title, int n, const char *const *ids) {
    memset(&mod_set, 0, sizeof mod_set);
    set_text(&mod_set.title, "en", title);
    mod_set.n = n;
    for (int i = 0; i < n; i++) {
        ModFeat *f = &mod_set.feat[i];
        snprintf(f->id, sizeof f->id, "%s", ids[i]);
        set_text(&f->name, "en", ids[i]), set_text(&f->name, "de", "Name"), set_text(&f->desc, "en", "What it counts.");
        for (int k = 0; k < FEAT_TIERS; k++) f->goals[k] = 2u << k;   // 2 4 8 16
    }
    return &mod_set;
}
static int declare(const char *owner, int source, const char *title, int n, const char *const *ids) {
    char err[200];
    const int ok = mod_feats_declare(owner, source, a_set(title, n, ids), err, sizeof err);
    if (!ok) printf("declare %s: %s\n", owner, err);
    return ok;
}
// Where a mod's feat is on the wall; -1 when it isn't.
static int on_wall(const char *name) {
    int w[FEATS_MAX];
    const int n = feats_wall(w, FEATS_MAX);
    for (int k = 0; k < n; k++)
        if (!strcmp(feats_get(w[k])->def->name, name)) return w[k];
    return -1;
}

static void mod_tests(void) {
    static const char *const two[] = {"hunts", "streak"}, *const one[] = {"hunts"}, *const other[] = {"walks"};
    nvals = 0, build_ok = 1, on_setting = 1, loads++, current = 1, rt_feats_update();
    const int before = atomic_load(&nfeats);

    char err[200];
    WANT(!mod_feats_report("zed.mod", "hunts", 0, 1), "a report before a declaration");
    ModFeatSet bad = *a_set("Zed", 2, two);
    bad.feat[1].goals[2] = bad.feat[1].goals[1];
    WANT(!mod_feats_declare("zed.mod", MOD_FEATS_SCRIPT, &bad, err, sizeof err) && strstr(err, "goals"), "goals: %s", err);
    bad = *a_set("Zed", 2, two), strcpy(bad.feat[1].id, "hunts");
    WANT(!mod_feats_declare("zed.mod", MOD_FEATS_SCRIPT, &bad, err, sizeof err) && strstr(err, "twice"), "twice: %s", err);
    bad = *a_set("Zed", 1, one), strcpy(bad.feat[0].id, "Has/Slash");
    WANT(!mod_feats_declare("zed.mod", MOD_FEATS_SCRIPT, &bad, err, sizeof err), "a bad id");

    WANT(declare("zed.mod", MOD_FEATS_SCRIPT, "Zed", 2, two) && declare("abc.mod", MOD_FEATS_JSON, "Abc", 1, other), "declare");
    WANT(atomic_load(&nfeats) == before, "on the screen before the present's update");
    rt_feats_update();
    const int hunts = on_wall("zed.mod/hunts"), streak = on_wall("zed.mod/streak"), walks = on_wall("abc.mod/walks");
    WANT(hunts >= 0 && streak >= 0 && walks >= 0 && atomic_load(&nfeats) == before + 3, "the mods' feats");
    int w[FEATS_MAX];
    const int shown = feats_wall(w, FEATS_MAX);
    WANT(w[shown - 3] == walks && w[shown - 2] == hunts, "mods' sections after the game's, by id");
    WANT(!strcmp(feats_section_in(feats_get(hunts)->group, "en"), "Zed") &&
         !strcmp(feats_name_in(feats_get(hunts)->def, "de-AT"), "Name") &&
         !strcmp(feats_name_in(feats_get(hunts)->def, "fr"), "hunts") &&
         !strcmp(feats_desc_in(feats_get(hunts)->def, "it"), "What it counts."), "texts");
    WANT(*feats_name_in(feats_get(mine + TYRANTS)->def, "en"), "the game's own names");

    // counts: added up and the best kept, at the update, saved under the mod's id, with a tier's notice
    at_ms(400000);
    WANT(mod_feats_report("zed.mod", "hunts", 0, 2) && mod_feats_report("zed.mod", "hunts", 0, 1) &&
         mod_feats_report("zed.mod", "streak", 1, 9) && mod_feats_report("zed.mod", "streak", 1, 5), "reports");
    WANT(!mod_feats_report("zed.mod", "walks", 0, 1) && !mod_feats_report("abc.mod", "hunts", 0, 1), "another mod's feat");
    at_ms(400100);
    WANT(feats_get(hunts)->value == 3 && feats_get(hunts)->tier == 1 && feats_get(streak)->value == 9 && feats_get(streak)->tier == 3,
         "counted: %u %u", feats_get(hunts)->value, feats_get(streak)->value);
    WANT(val("zed.mod/hunts") == 3 && val("zed.mod/hunts.tier") == 1 && val("zed.mod/streak.at3") != 0xffffffffu, "kept");
    at_ms(400600);
    WANT(feats_notice(NULL, NULL, NULL) == hunts, "no notice");
    at_ms(400700);
    WANT(feats_get(hunts)->value == 3, "counted twice");

    // a report made under one save never lands in another
    mod_feats_report("zed.mod", "hunts", 0, 5);
    loads++, rt_feats_update(), rt_feats_update();
    WANT(feats_get(hunts)->value == 3 && val("zed.mod/hunts") == 3, "a count crossed a load");
    // a load still under way: the count waits for the save's state
    loads++, current = 0, rt_feats_update();
    mod_feats_report("zed.mod", "hunts", 0, 1);
    rt_feats_update();
    WANT(val("zed.mod/hunts") == 3, "counted during a load");
    current = 1, rt_feats_update();
    WANT(feats_get(hunts)->value == 4 && val("zed.mod/hunts") == 4, "the waiting count: %u", feats_get(hunts)->value);

    // the mod goes: off the screen, its records stay with the save; back: they are there again
    mod_feats_drop("zed.mod", MOD_FEATS_SCRIPT), rt_feats_update();
    WANT(on_wall("zed.mod/hunts") < 0 && on_wall("abc.mod/walks") == walks, "a mod that is gone");
    WANT(!mod_feats_report("zed.mod", "hunts", 0, 1) && val("zed.mod/hunts") == 4, "its records went");
    loads++, rt_feats_update();
    declare("zed.mod", MOD_FEATS_SCRIPT, "Zed again", 1, one), rt_feats_update();
    WANT(on_wall("zed.mod/hunts") == hunts && on_wall("zed.mod/streak") < 0 && feats_get(hunts)->value == 4 &&
         atomic_load(&nfeats) == before + 3, "back");
    WANT(!strcmp(feats_section_in(feats_get(hunts)->group, "en"), "Zed again"), "the new title");
    WANT(!feats_get(hunts)->group->compact, "compact without being asked");
    ModFeatSet slim = *a_set("Zed again", 1, one);
    slim.compact = 1;
    WANT(mod_feats_declare("zed.mod", MOD_FEATS_SCRIPT, &slim, err, sizeof err), "declare compact: %s", err);
    rt_feats_update();
    WANT(feats_get(hunts)->group->compact == 1, "a mod's compact section");
    // mod.json's declaration counts over the script's
    declare("zed.mod", MOD_FEATS_JSON, "From mod.json", 2, two), rt_feats_update();
    WANT(on_wall("zed.mod/streak") == streak && feats_get(streak)->value == 9 &&
         !strcmp(feats_section_in(feats_get(hunts)->group, "en"), "From mod.json"), "mod.json first");
    mod_feats_drop("zed.mod", MOD_FEATS_JSON), rt_feats_update();
    WANT(on_wall("zed.mod/streak") < 0 && on_wall("zed.mod/hunts") == hunts, "the script's again");
    // a script whose data mod is left out has no section
    left_out_mod = "zed.mod", generation++, rt_feats_update();
    WANT(on_wall("zed.mod/hunts") < 0, "a left out mod's feats");
    left_out_mod = "", generation++, rt_feats_update();
    WANT(on_wall("zed.mod/hunts") == hunts, "let in again");
    // one switched off in the Mods tab: gone once the rules have read the mods, a frame after the switch
    generation++, rt_feats_update(), off_mod = "zed.mod", rules_read++, rt_feats_update();
    WANT(on_wall("zed.mod/hunts") < 0 && val("zed.mod/hunts") == 4, "a mod switched off");
    off_mod = "", rules_read++, rt_feats_update();
    WANT(on_wall("zed.mod/hunts") == hunts, "switched on again");

    // a mod that arrives with the save loaded reads its records at once
    mod_state_set_value("feats", "late.mod/hunts", 7), mod_state_set_value("feats", "late.mod/hunts.tier", 2);
    declare("late.mod", MOD_FEATS_JSON, "Late", 1, one), rt_feats_update();
    const int late = on_wall("late.mod/hunts");
    WANT(late >= 0 && feats_get(late)->value == 7 && feats_get(late)->tier == 2, "records read late");

    // "Forget this save's data": Feats' own empties the book, and nothing held goes back into the state
    at_ms(500000);
    feats_set(mine + TYRANTS, 5), feats_add_part(mine + DISTANCE, FOOT, 70);
    nvals = 0, forgets++;
    feats_add(mine + TYRANTS, 1), feats_add_part(mine + DISTANCE, FOOT, 1), mod_feats_report("late.mod", "hunts", 0, 1);   // before the next update
    WANT(!nvals, "%d values went back before the records were read", nvals);
    feats_view(mine + TYRANTS), at_ms(500600);
    WANT(!feats_get(mine + TYRANTS)->value && !feats_get(mine + TYRANTS)->tier && !feats_get(mine + TYRANTS)->at[0] &&
         !feats_get(mine + DISTANCE)->part[FOOT] && !feats_get(hunts)->value && val("tyrants") == 0xffffffffu, "forgotten");
    WANT(feats_get(late)->value <= 1 && feats_notice(NULL, NULL, NULL) == -1, "another mod's, and a card for what is gone");
    feats_add(mine + TYRANTS, 1);
    WANT(val("tyrants") == 1 && val("tyrants.tier") == 0, "the next count: %u", val("tyrants"));
    // another mod's data forgotten: the book and a card that waits stay
    at_ms(510000), feats_set(mine + TYRANTS, 5), forgets++, at_ms(510600);
    WANT(feats_get(mine + TYRANTS)->value == 5 && feats_notice(NULL, NULL, NULL) == mine + TYRANTS, "another mod's Forget");
    // counted just before its mod was switched off: kept, without a card
    at_ms(520000);
    const uint32_t had = feats_get(late)->value;
    mod_feats_report("late.mod", "hunts", 0, 6), mod_feats_drop("late.mod", MOD_FEATS_JSON), at_ms(520600);
    WANT(on_wall("late.mod/hunts") < 0 && val("late.mod/hunts") == had + 6 && feats_notice(NULL, NULL, NULL) == -1, "the last count: %u", val("late.mod/hunts"));
    declare("late.mod", MOD_FEATS_JSON, "Late", 1, one), rt_feats_update();

    // the limits: 16 mods, 64 feats between them
    static const char *const eight[] = {"a", "b", "c", "d", "e", "f", "g", "h"};
    int took = 0;
    for (int i = 0; i < 20; i++) {
        char owner[16];
        snprintf(owner, sizeof owner, "many%02d", i);
        took += mod_feats_declare(owner, MOD_FEATS_JSON, a_set("Many", 8, eight), err, sizeof err);
    }
    WANT(took == (MOD_FEATS_ALL - 4) / 8 && strstr(err, "no room"), "limits: %d, %s", took, err);
    rt_feats_update();
    WANT(atomic_load(&nfeats) <= FEATS_MAX, "past the feats' room");
}
// ---- Updates: the game is closed, a mod's next version is put in, and the save loads again
// feats.c as at a start: nothing declared and nothing read. What the mod state keeps (vals) stays.
static void restart(void) {
    atomic_store(&nfeats, 0), ngroups = nmod_sections = nmod_defs = 0;
    memset(feats, 0, sizeof feats), memset(mod_sections, 0, sizeof mod_sections), memset(mod_defs, 0, sizeof mod_defs);
    mods_generation = ~0u;
    mine = feats_add_group(&game_group);
    loads++, current = 0;
}
// The mod's version of this start, with these goals (NULL: 2 4 8 16), and the save's load after it.
static void starts_with(const char *title, int n, const char *const *ids, const uint32_t *goals) {
    static ModFeatSet set;
    char err[200];
    mod_feats_drop("up.mod", MOD_FEATS_JSON);
    restart();
    set = *a_set(title, n, ids);
    for (int i = 0; i < n && goals; i++) memcpy(set.feat[i].goals, goals, sizeof set.feat[i].goals);
    WANT(mod_feats_declare("up.mod", MOD_FEATS_JSON, &set, err, sizeof err), "%s: %s", title, err);
    rt_feats_update();
    current = 1, rt_feats_update();
}
static void counted(const char *id, uint32_t by) {
    WANT(mod_feats_report("up.mod", id, 0, by), "no feat %s", id);
    rt_feats_update();
}
// A feat's whole record: the count, the tier, the tier seen on the screen and the first tiers' dates (100, 101, ...).
static int record_is(const char *name, uint32_t value, uint32_t tier, uint32_t seen, int dates) {
    const int i = on_wall(name);
    if (i < 0) return 0;
    const Feat *f = feats_get(i);
    int ok = f->value == value && f->tier == tier && f->seen == seen;
    for (int t = 0; t < dates; t++) ok = ok && f->at[t] == 100u + (uint32_t)t;
    return ok;
}

static void update_tests(void) {
    static const char *const v1[] = {"hunts", "streak"}, *const v2[] = {"walks", "hunts", "streak"}, *const v3[] = {"hunts"};
    for (int o = 0; o < 20; o++) {   // the limits' mods make room
        char owner[16];
        snprintf(owner, sizeof owner, "many%02d", o), mod_feats_drop(owner, MOD_FEATS_JSON);
    }
    nvals = 0, on_setting = 1, build_ok = 1;
    starts_with("One", 2, v1, NULL);
    counted("hunts", 9), counted("streak", 5);
    WANT(record_is("up.mod/hunts", 9, 3, 0, 0) && record_is("up.mod/streak", 5, 2, 0, 0), "the first version's counts");
    feats_view(on_wall("up.mod/hunts")), rt_feats_update();
    for (int t = 0; t < 3; t++) {   // dates of its own, so a new one would show
        char n[32];
        snprintf(n, sizeof n, "up.mod/hunts.at%d", t + 1), mod_state_set_value("feats", n, 100u + (uint32_t)t);
    }

    // a feat more, before the old ones
    starts_with("Two", 3, v2, NULL);
    WANT(record_is("up.mod/hunts", 9, 3, 3, 3) && record_is("up.mod/streak", 5, 2, 0, 0), "a feat added: the old records");
    WANT(record_is("up.mod/walks", 0, 0, 0, 0) && !feats_get(on_wall("up.mod/walks"))->at[0], "a feat added: the new one");
    counted("walks", 2), counted("streak", 1);

    // two feats fewer, played and saved, then the version before again
    starts_with("Three", 1, v3, NULL);
    WANT(record_is("up.mod/hunts", 9, 3, 3, 3) && on_wall("up.mod/streak") < 0 && on_wall("up.mod/walks") < 0, "feats dropped");
    WANT(!mod_feats_report("up.mod", "streak", 0, 1), "a count for a dropped feat");
    counted("hunts", 1);
    WANT(val("up.mod/streak") == 6 && val("up.mod/walks") == 2, "a dropped feat's record went");
    starts_with("Two", 3, v2, NULL);
    WANT(record_is("up.mod/hunts", 10, 3, 3, 3) && record_is("up.mod/streak", 6, 2, 0, 0) && record_is("up.mod/walks", 2, 1, 0, 0),
         "the version before again");

    // higher goals: 10 is now under every one of them; lower ones: the tier follows at the next count
    static const uint32_t high[FEAT_TIERS] = {50, 60, 70, 80}, low[FEAT_TIERS] = {1, 2, 3, 4};
    starts_with("High", 1, v3, high);
    WANT(record_is("up.mod/hunts", 10, 3, 3, 3), "higher goals: the load");
    counted("hunts", 1);
    WANT(record_is("up.mod/hunts", 11, 3, 3, 3) && val("up.mod/hunts.tier") == 3, "higher goals: a tier earned stays");
    starts_with("High", 1, v3, high);
    WANT(record_is("up.mod/hunts", 11, 3, 3, 3), "higher goals: the next load");
    starts_with("Low", 1, v3, low);
    WANT(record_is("up.mod/hunts", 11, 3, 3, 3), "lower goals: the load");
    counted("hunts", 1);
    WANT(record_is("up.mod/hunts", 12, 4, 3, 3) && feats_get(on_wall("up.mod/hunts"))->at[3] > 103, "lower goals: the next count");
    mod_feats_drop("up.mod", MOD_FEATS_JSON);

    // a feature's feat gains a part: the total and the old part stay, the new one starts at 0
    static const FeatDef before = {.name = "trip", .title = UI_MENU_TARGET_LINES, .desc = UI_MENU_TARGET_LINES, .goals = {10, 20, 30, 40},
                                   .part = {"foot"}, .part_title = {UI_MENU_TARGET_LINES}};
    static const FeatDef after = {.name = "trip", .title = UI_MENU_TARGET_LINES, .desc = UI_MENU_TARGET_LINES, .goals = {10, 20, 30, 40},
                                  .part = {"foot", "boat"}, .part_title = {UI_MENU_TARGET_LINES, UI_MENU_TARGET_LINES}};
    static const FeatGroup old_group = {.id = "trips", .title = UI_MENU_TARGET_LINES, .order = 5, .defs = &before, .n = 1};
    static const FeatGroup new_group = {.id = "trips", .title = UI_MENU_TARGET_LINES, .order = 5, .defs = &after, .n = 1};
    restart();
    int trip = feats_add_group(&old_group);
    current = 1, rt_feats_update();
    feats_add_part(trip, 0, 15);
    restart();
    trip = feats_add_group(&new_group);
    current = 1, rt_feats_update();
    const Feat *f = feats_get(trip);
    WANT(f->value == 15 && f->tier == 1 && f->at[0] && f->part[0] == 15 && f->part[1] == 0, "a part added: %u %u %u", f->value, f->part[0], f->part[1]);
    feats_add_part(trip, 1, 6);
    WANT(f->value == 21 && f->tier == 2 && f->part[0] == 15 && f->part[1] == 6 && val("trip.foot") == 15 && val("trip.boat") == 6,
         "a part added: the next count");
}
#define TOP (CHAIN + 1)
static void defeat(uint32_t chain) { feats_raise(CHAIN, chain); }

int main(void) {
    static const uint32_t g[FEAT_TIERS] = {10, 25, 50, 100};
    WANT(feats_tier_of(g, 0) == 0 && feats_tier_of(g, 9) == 0 && feats_tier_of(g, 10) == 1 && feats_tier_of(g, 49) == 2 &&
         feats_tier_of(g, 100) == 4 && feats_tier_of(g, 1000) == 4, "tiers");

    CHAIN = feats_add_group(&chain_group);   // before the first save
    WANT(CHAIN == 0 && feats_add_group(&chain_group) == 0, "the same group twice");

    // off: the records count and are kept with the save, dates and all, and nothing is shown
    rt_feats_update();
    defeat(30);
    WANT(!feats_on() && feats_counting() && !texts_read, "off");
    WANT(feats_get(CHAIN)->value == 30 && val("chain") == 30 && val("chain.tier") == 2 && val("chain.at2") != 0xffffffffu,
         "not counted while off");
    at_ms(now_ms + 500);
    WANT(feats_notice(NULL, NULL, NULL) == -1, "a card while off");
    // turned on later: the record is there, NEW on the screen, and no card comes for what is past
    on_setting = 1, switches++, rt_feats_update();
    WANT(feats_on() && texts_read == 2, "its texts were read %d times", texts_read);
    at_ms(now_ms + 5000);
    WANT(feats_on() && feats_get(CHAIN)->value == 30 && feats_get(CHAIN)->tier == 2 && !feats_get(CHAIN)->seen,
         "the record from before");
    WANT(feats_notice(NULL, NULL, NULL) == -1, "a card for a tier earned while off");

    nvals = 0, loads++, rt_feats_update();   // a save without feats
    defeat(9);
    WANT(feats_get(CHAIN)->value == 9 && feats_get(CHAIN)->tier == 0 && feats_notice(NULL, NULL, NULL) == -1, "9");
    defeat(12);
    at_ms(now_ms + 500);
    WANT(feats_get(CHAIN)->tier == 1 && feats_notice(NULL, NULL, NULL) == CHAIN, "tier 1 and its notice");
    uint32_t got = 0;
    WANT(feats_notice(NULL, NULL, &got) == CHAIN && got == 12, "the card's record: %u", got);
    defeat(5);   // a shorter chain keeps the longest
    WANT(feats_get(CHAIN)->value == 12, "longest lost");
    uint32_t v = 0;
    WANT(mod_state_value("feats", "chain", &v) && v == 12, "chain not kept: %u", v);
    WANT(mod_state_value("feats", "chain.tier", &v) && v == 1, "tier not kept");
    // the date of each tier: tier 1's now, the others not yet (not written)
    WANT(feats_get(CHAIN)->at[0] && val("chain.at1") == feats_get(CHAIN)->at[0], "tier 1 date");
    WANT(!feats_get(CHAIN)->at[1] && val("chain.at2") == 0xffffffffu, "tier 2 dated early");
    // NEW until the screen's cursor rests on it; viewing keeps seen = tier with the save
    WANT(feats_get(CHAIN)->seen == 0 && feats_get(CHAIN)->tier > feats_get(CHAIN)->seen, "new");
    feats_view(CHAIN), rt_feats_update();
    WANT(feats_get(CHAIN)->seen == 1 && val("chain.seen") == 1, "seen not kept: %u", val("chain.seen"));
    feats_view(mine + TYRANTS), rt_feats_update();   // nothing earned: nothing to clear
    WANT(feats_get(mine + TYRANTS)->seen == 0, "seen past the tier");
    // two tiers at once share a date; the card is NEW again
    defeat(30);
    WANT(feats_get(CHAIN)->tier == 2 && feats_get(CHAIN)->at[1] && val("chain.at2") == feats_get(CHAIN)->at[1] &&
         feats_get(CHAIN)->seen == 1, "tier 2");
    defeat(55);
    WANT(feats_get(CHAIN)->tier == 3 && feats_get(CHAIN)->at[2] && !feats_get(CHAIN)->at[3], "tier 3");

    // another save: its values come back, nothing of the last one stays
    nvals = 0;
    mod_state_set_value("feats", "chain", 60), mod_state_set_value("feats", "chain.tier", 3);
    mod_state_set_value("feats", "chain.at", 777), mod_state_set_value("feats", "chain.seen", 3);   // an older save: one date
    loads++, rt_feats_update();
    WANT(feats_get(CHAIN)->value == 60 && feats_get(CHAIN)->tier == 3 && feats_notice(NULL, NULL, NULL) == -1, "load");
    WANT(feats_get(CHAIN)->at[0] == 777 && !feats_get(CHAIN)->at[1] && feats_get(CHAIN)->seen == 3,
         "old date as tier 1's: %u", feats_get(CHAIN)->at[0]);
    WANT(feats_get(mine + TYRANTS)->tier == 0 && feats_get(mine + TYRANTS)->seen == 0, "the last save's values stayed");
    // the screen: a request opens it while on with a save; the game's input is blocked until it closes
    feats_screen_request(), rt_feats_update();
    WANT(feats_screen_up() && screen_block == 1, "screen not up");
    feats_screen_request(), rt_feats_update();   // a second request while up changes nothing
    WANT(feats_screen_up() && screen_block == 1, "second request");
    feats_screen_close();
    WANT(!feats_screen_up() && screen_block == 0, "screen not closed");
    feats_screen_request(), rt_feats_update(), switches++, rt_feats_update();   // another mod turned on: the same save
    WANT(feats_screen_up() && feats_get(CHAIN)->value == 60, "a mod's switch closed the screen");
    feats_screen_close(), screen_block = -1, feats_screen_close();
    WANT(screen_block == -1, "closed twice");
    feats_screen_request(), rt_feats_update();
    loads++, rt_feats_update();   // another save loads: the screen goes
    WANT(!feats_screen_up() && screen_block == 0, "screen up over another save");
    on_setting = 0, feats_screen_request(), rt_feats_update();
    WANT(!feats_screen_up(), "screen while off");
    on_setting = 1, rt_feats_update();
    defeat(61);
    WANT(feats_get(CHAIN)->value == 61 && feats_get(CHAIN)->tier == 3, "61");
    // during a load (the state not the save's yet) nothing counts
    loads++, current = 0, rt_feats_update();
    defeat(99);
    WANT(mod_state_value("feats", "chain", &v) && v == 61, "counted during a load");
    // the wall: the game's own section first, then by order; a group that is off is not there, its records are
    {
        int w[FEATS_MAX];
        current = 1, rt_feats_update();
        WANT(feats_wall(w, FEATS_MAX) == 5 && w[0] == mine && w[2] == mine + 2 && w[3] == CHAIN && w[4] == TOP, "wall");
        WANT(feats_wall(w, 2) == 2, "wall past its room");
        mod_state_set_value("feats", "late", 2), mod_state_set_value("feats", "late.tier", 2);
        const int late = feats_add_group(&late_group);   // added with the save loaded: its values are read at once
        WANT(late == 5 && feats_get(late)->value == 2 && feats_get(late)->tier == 2, "a group added late");
        WANT(feats_wall(w, FEATS_MAX) == 6 && w[3] == late && w[4] == CHAIN, "order");
        chain_shown = 0;
        WANT(feats_wall(w, FEATS_MAX) == 4 && w[3] == late, "a group that is off");
        uint32_t was = feats_get(CHAIN)->value;
        defeat(was + 50);
        WANT(feats_get(CHAIN)->value == was + 50 && val("chain") == was + 50, "its records stopped");
        at_ms(now_ms + 1000);
        WANT(feats_notice(NULL, NULL, NULL) == -1, "a card for a feature that is off");
        chain_shown = 1;
        // the distance and its parts
        feats_add_part(mine + DISTANCE, FLIGHT, 30), feats_add_part(mine + DISTANCE, FOOT, 12);
        WANT(feats_get(mine + DISTANCE)->value == 42 && val("distance") == 42 && val("distance.flight") == 30 && val("distance.foot") == 12, "parts");
        // what counts as traveled: steps of the same actor, whole meters, the rest carried on
        {
            const float a[3] = {10, 0, 0}, b[3] = {13, 4, 0}, near[3] = {13.6f, 4, 0}, far[3] = {13.6f, 4, 130};
            WANT(traveled(7, a) == 0, "the first place");
            WANT(traveled(7, b) == 5, "3 along and 4 up");
            WANT(traveled(7, near) == 0 && traveled(7, b) == 1, "0.6 m and 0.6 m");
            WANT(traveled(9, a) == 0 && traveled(9, a) == 0, "another actor: a Skell, a load");
            WANT(traveled(0, b) == 0 && traveled(0, a) == 0 && traveled(9, b) == 0, "nobody there");
            WANT(traveled(9, far) == 0 && traveled(9, far) == 0, "a warp");
        }
        feats_set(-1, 5), feats_add(FEATS_MAX, 5), feats_add_part(mine + DISTANCE, FEAT_PARTS, 5);   // nobody's
        WANT(feats_get(mine + DISTANCE)->value == 42, "a part that isn't there");
        feats_set(mine + OVERDRIVE, 5), feats_add(mine + OVERDRIVE, UINT32_MAX);
        WANT(feats_get(mine + OVERDRIVE)->value == UINT32_MAX, "wrapped");
        nvals = 0, loads++, current = 0, rt_feats_update();
    }
    // the game menu's Feats row waits while the screen is asked for or up; a request during a load ends with no screen
    WANT(!feats_screen_pending(), "a request nobody made");
    feats_screen_request();
    WANT(feats_screen_pending(), "asked for, not pending");
    rt_feats_update();
    WANT(!feats_screen_pending() && !feats_screen_up(), "a screen during a load");
    current = 1, rt_feats_update(), feats_screen_request(), rt_feats_update();
    WANT(feats_screen_pending() && feats_screen_up(), "no screen");
    feats_screen_close(), rt_feats_update();
    WANT(!feats_screen_pending(), "pending after it closed");
    WANT(!feats_tips_take(), "Related Tips nobody asked for");
    feats_tips_request();
    WANT(feats_tips_take() && !feats_tips_take(), "Related Tips taken once");

    // the notice queue: tiers earned close together show 5 s each in turn, in the order earned, each 0.5 s after its tier
    // at the earliest
    {
        uint64_t at;
        uint32_t tier;
        current = 1, loads++, at_ms(90000);   // a load drops what was queued
        at_ms(95000);
        WANT(feats_notice(NULL, NULL, NULL) == -1, "a notice survived a load");
        at_ms(100000);
        feats_set(mine + TYRANTS, 60);   // tyrants tiers 1 and 2 at once: one card, tier 2
        feats_set(mine + OVERDRIVE, 10);   // and another feat's tier on the same frame
        at_ms(100499);
        WANT(feats_notice(NULL, NULL, NULL) == -1, "no lead");
        at_ms(100500);
        WANT(feats_notice(&at, &tier, NULL) == mine + TYRANTS && at == 100500 && tier == 2, "first card %llu %u",
             (unsigned long long)at, tier);
        at_ms(102000);
        feats_set(mine + TYRANTS, 125);   // tier 3 a little later
        at_ms(105499);
        WANT(feats_notice(&at, &tier, NULL) == mine + TYRANTS && tier == 2, "first card cut short");
        at_ms(105500);
        WANT(feats_notice(&at, &tier, NULL) == mine + OVERDRIVE && at == 105500 && tier == 1, "second card: at %llu",
             (unsigned long long)at);
        at_ms(110500);
        WANT(feats_notice(&at, &tier, NULL) == mine + TYRANTS && at == 110500 && tier == 3, "third card: tier %u", tier);
        at_ms(115500);
        WANT(feats_notice(NULL, NULL, NULL) == -1, "a card after the queue");

        // the map, a menu or a cutscene: the card waits; one that had just come up steps back and comes again in full
        at_ms(200000);
        feats_set(mine + OVERDRIVE, 100);
        screen_busy_now = 1, at_ms(200500), at_ms(230000);
        WANT(feats_notice(NULL, NULL, NULL) == -1, "a card over the game's screen");
        screen_busy_now = 0, at_ms(230100);
        WANT(feats_notice(&at, &tier, NULL) == mine + OVERDRIVE && at == 230100 && tier == 2, "the card that waited");
        screen_busy_now = 1, at_ms(231000);
        WANT(feats_notice(NULL, NULL, NULL) == -1, "the card stayed up");
        screen_busy_now = 0, at_ms(240000);
        WANT(feats_notice(&at, &tier, NULL) == mine + OVERDRIVE && at == 240000 && tier == 2, "the card did not come again");
        screen_busy_now = 1, at_ms(243500);   // most of it seen: done
        screen_busy_now = 0, at_ms(250000);
        WANT(feats_notice(NULL, NULL, NULL) == -1, "a card seen came again");

        // the game's own notice: the card waits while one is up
        at_ms(260000);
        feats_set(mine + OVERDRIVE, 250);
        notice_now = 1, at_ms(261000), at_ms(265000);
        WANT(feats_notice(NULL, NULL, NULL) == -1, "a card over the game's notice");
        notice_now = 0, at_ms(267400);
        WANT(feats_notice(&at, &tier, NULL) == mine + OVERDRIVE && at == 267400 && tier == 3, "after the game's notice");

        // more than the ring holds: the newest four come, in order
        at_ms(300000);
        feats_set(mine + OVERDRIVE, 500), feats_set(mine + TYRANTS, 250), feats_set(TOP, 1), feats_set(mine + DISTANCE, 50000);
        feats_set(mine + DISTANCE, 500000);
        at_ms(300500);
        WANT(feats_notice(&at, &tier, NULL) == mine + TYRANTS && tier == 4, "ring");
        at_ms(305500), at_ms(310500), at_ms(315500);
        WANT(feats_notice(&at, &tier, NULL) == mine + DISTANCE && at == 315500 && tier == 2, "ring end");
        at_ms(320500);
        WANT(feats_notice(NULL, NULL, NULL) == -1, "past the ring");

        // a mod's toast in the same corner: the same
        at_ms(321000);
        feats_set(mine + DISTANCE, 2000000);
        toast_now = 1, at_ms(322000), at_ms(325000);
        WANT(feats_notice(NULL, NULL, NULL) == -1, "a card over a mod's toast");
        toast_now = 0, at_ms(325100);
        WANT(feats_notice(&at, &tier, NULL) == mine + DISTANCE && at == 325100 && tier == 3, "after the mod's toast");
        at_ms(330200);

        // turned off: what waits goes; another game build: the switch does nothing
        feats_set(mine + DISTANCE, 5000000);
        on_setting = 0, at_ms(331000), on_setting = 1, at_ms(332000);
        WANT(feats_notice(NULL, NULL, NULL) == -1, "a card after turning it off");
        build_ok = 0, at_ms(333000);
        defeat(2000);
        WANT(!feats_on() && !feats_counting() && feats_get(CHAIN)->value != 2000, "on on another game build");
    }

    folder_names();
    mod_tests();
    update_tests();
    printf("%s: %d failure(s)\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
