// An install with everything it needs (runtime/mod_catalog_need.c) and the installs one after the other
// (runtime/mod_catalog_queue.c), on made-up rows and a made-up library, for tests/mod_catalog_queue_test.py. Texts are their
// id's name in short and their arguments. Prints "ok" and returns 0, or names the checks that failed and returns 1.
#include "../runtime/mod_catalog.c"
#include "mod_catalog_fixture.c"
#include "../runtime/mod_catalog_version.c"
#include "../runtime/mod_catalog_deps.c"
#include "../runtime/mod_catalog_job.c"
#include "../runtime/mod_catalog_need.c"
#include "../runtime/mod_catalog_queue.c"
#include "../runtime/mod_catalog_many.c"
#include "mod_ids.h"

static int failed;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s (line %d)\n", what, __LINE__); failed = 1; } } while (0)
#define SAYS(got, want) do { if (strcmp(got, want)) { printf("FAIL line %d: \"%s\", not \"%s\"\n", __LINE__, got, want); failed = 1; } } while (0)

// ---- texts
static const char *lang = "ru";
const char *menu_lang(void) { return lang; }
const char *menu_text(UiTextId id) {
    switch (id) {
    case UI_CAT_QUEUE_CANT_VERSION: return "is %s, %s needs %s";
    case UI_CAT_QUEUE_CANT_CLASH: return "%s needed, %s wants %s";
    case UI_CAT_QUEUE_KEEPS_OLD: return "%s wants %s";
    case UI_CAT_QUEUE_CANT_TOGETHER: return "not with %s";
    case UI_CAT_QUEUE_CANT_MANY: return "too many";
    case UI_CAT_QUEUE_NO_NOWHERE: return "not listed there";
    case UI_CAT_QUEUE_NO_VERSION: return "has %s, not %s";
    case UI_CAT_QUEUE_NO_OFF: return "turns off %s";
    case UI_CAT_P_NEEDS_FIRST: return "wants %s";
    case UI_CAT_QUEUE_NO_UNMET: return "can't run";
    case UI_CAT_QUEUE_NO_SITE: return "from %s";
    case UI_CAT_QUEUE_GONE: return "%s gone, %s: %s";
    case UI_CAT_QUEUE_LEFT_OFF: return "%s off: %s";
    case UI_CAT_QUEUE_WHY_MORE: return "changes more";
    case UI_CAT_JOB_NEED_NOWHERE: return "nowhere";
    case UI_CAT_JOB_NEED_PLAIN: return "elsewhere";
    case UI_CAT_JOB_NEED_SITE: return "site";
    case UI_CAT_JOB_NEED_UNMET: return "unmet";
    case UI_CAT_JOB_NEED_VERSION: return "library has %s";
    case UI_CAT_JOB_WHY_SPACE: return "disk full";
    case UI_CAT_JOB_WHY_OFFLINE: return "offline";
    case UI_CAT_JOB_WHY_IN_USE: return "in use";
    case UI_CAT_JOB_WHY_KEPT_YOURS: return "kept yours";
    case UI_CAT_JOB_WHY_NOT_LISTED: return "not listed";
    case UI_CAT_ORDER_WHY_LUA_LIMIT: return "only %d";
    case UI_CAT_QUEUE_WHY_FILES: return "only %d of files";
    case UI_CAT_REFUSED_WHY: return "refused";
    case UI_CAT_FILE_GONE: return "gone";
    case UI_CAT_QUEUE_SAME_FILE: return "%s: that file already";
    case UI_CAT_NEED_MISSING: return "missing %s%s";
    default: return "%s";
    }
}

// ---- the library
static ModLibStatus lib;
static ModLibSetStatus set;
static char asked[400];        // the ids of the last modlib_install_set
static int sets, stops, asks;
static int64_t room = -1;
static const char *page_of, *page_needs;   // the index's page of page_of: it needs page_needs
void rt_log(const char *fmt, ...) { (void)fmt; }
void modlib_status(ModLibStatus *s) { *s = lib; }
int mod_journal_damaged_at(int n, char id[65]) { (void)n, (void)id; return 0; }
void modlib_set_status(ModLibSetStatus *s) { *s = set; }
int modlib_ask(ModLibAsk *q) { (void)q; return asks; }
static int no_job;   // 1: refused while idle, 2: refused because another job got in first
int modlib_install_set(const char (*ids)[65], int n) {
    if (no_job == 2) lib.state = MODLIB_WORKING;
    if (lib.state != MODLIB_IDLE || no_job) return 0;
    asked[0] = 0;
    for (int i = 0; i < n; i++) snprintf(asked + strlen(asked), sizeof asked - strlen(asked), "%s%s", i ? " " : "", ids[i]);
    memset(&set, 0, sizeof set);
    set.state = MODLIB_SET_RUNNING, set.n = n, snprintf(set.id, sizeof set.id, "%s", ids[0]);
    lib.state = MODLIB_WORKING;
    return set.serial = ++sets;
}
// the player's own files (mod_files.c, mod_catalog_found.c)
static int tidied, file_failed;
int mod_files_install(ModFile *files, int n) {
    char ids[8][65];
    for (int i = 0; i < n; i++) snprintf(ids[i], 65, "%s", files[i].row.id);
    return modlib_install_set((const char (*)[65])ids, n);
}
int mod_files_failed(ModFileError *err, char name[96]) {
    memset(err, 0, sizeof *err), name[0] = 0;
    err->archive = MOD_AR_DAMAGED;
    return file_failed;
}
void mod_files_tidy(void) { tidied++; }
void cat_file_why(const ModFileError *e, char *out, size_t cap) { snprintf(out, cap, "file %d", e->archive); }
static int stopped;   // the serial of the last modlib_stop
void modlib_stop(int serial) { stops++, stopped = serial; }
void modlib_install(const char *id) { (void)id; }
void modlib_remove(const char *id) { (void)id; }
void modlib_remove_group(const char *id) { (void)id; }
int cat_part_id(int row, const char *part, char *out, size_t cap) { (void)row, (void)part, (void)out, (void)cap; return 0; }
void modlib_refresh(void) {}
static int refusal;
static char refused_id[CAT_ID];   // turning it on is refused
int modlib_refusal(void) { const int r = refusal; refusal = 0; return r; }
int modlib_page(const char *id, char *out, size_t cap) { return page_of && !strcmp(id, page_of) ? snprintf(out, cap, "{}") > 0 : 0; }
int cat_card_json(CatRow *r, const char *json, size_t n, const char *lang, CatWarn warn, void *ctx) {
    (void)json, (void)n, (void)lang, (void)warn, (void)ctx;
    snprintf(r->needs[0].id, CAT_ID, "%s", page_needs);
    return r->need_count = 1;
}
const char *cat_saves_sentence(const CatRow *r) { return !r->saves_which ? NULL : r->saves_text[0] ? r->saves_text : r->saves_which == MOD_SAVES_EVERY ? "every save" : "new games"; }
static struct { const char *id, *text; int which, no_card; } disk[4];   // what the placed files say, where the rows don't have it yet
int cat_saves_placed(const char *id, CatRow *r) {
    for (int i = 0; i < 4; i++)
        if (disk[i].id && !strcmp(disk[i].id, id)) return r->saves_which = disk[i].which, snprintf(r->saves_text, sizeof r->saves_text, "%s", disk[i].text), disk[i].no_card ? 2 : 1;
    return 0;
}
static int saves_box;   // the question before a save loads is up
int saves_need_asking(int *slot) { (void)slot; return saves_box; }
static const char *list_needs;   // the list's "requires" of core
int modlib_requires(const char *id, char out[MODLIB_REQUIRES_CAP]) {
    out[0] = 0;
    if (list_needs && !strcmp(id, "core")) snprintf(out, MODLIB_REQUIRES_CAP, "requires=%s\n", list_needs);
    return out[0] != 0;
}
void cat_card_ini(CatRow *r, const char *ini, size_t n, CatWarn warn, void *ctx) { (void)warn, (void)ctx; snprintf(r->needs[r->need_count++].id, CAT_ID, "%.*s", (int)n - 10, ini + 9); }
const char *cat_source_name(int source) { (void)source; return "site"; }
const char *romfs_mods_dir(void) { return "mods"; }
static int listed;             // romfs-enabled.txt: f0, f1, ...
static const char *listed_too;   // and one more
int romfs_mods_priority(char (*ids)[65], int cap) {
    int n = 0;
    for (; n < listed && n < cap; n++) snprintf(ids[n], 65, "f%d", n);
    if (listed_too && n < cap) snprintf(ids[n++], 65, "%s", listed_too);
    return n;
}
int64_t plat_disk_free(const char *path) { (void)path; return room; }

// ---- collections (mod_catalog_collections.c): one, and what was noted for it
static CatCollection shelf = {.id = "cams"};
static char noted[400];
static int watched, watched_off;   // the second: with "other" here and off
int cat_collection_count(void) { return 1; }
const CatCollection *cat_collection(int i) { return i ? NULL : &shelf; }
void cat_collection_notes_watch(void) {
    const int other = cat_find("other");
    watched++, watched_off += other >= 0 && !(cat_row(other)->flags & CAT_F_AVAILABLE) && !cat_row(other)->on;
}
void cat_id_list_add(CatIdList *l, const char *id) { snprintf(l->id[l->count++], CAT_ID, "%s", id); }
void cat_collection_notes_add(const CatCollection *c, const char (*ids)[CAT_ID], int n) {
    for (int i = 0; i < n; i++)
        snprintf(noted + strlen(noted), sizeof noted - strlen(noted), "%s:%s%s ", c->id, ids[i], cat_row(cat_find(ids[i]))->on ? "" : "(off)");
}

static int source_take(CatRow *r, int *n, CatSetting *s, int *ns) { (void)r, (void)n, (void)s, (void)ns; return 0; }
static int source_set_on(const CatRow *r, int on) {
    if (!on || strcmp(r->id, refused_id)) return 0;
    refusal = MODLIB_WHY_LUA_LIMIT;
    return -1;
}

static CatRow *mine(const char *id, const char *version, int on);
static int parts_set[8];       // what source_set_part last did with each setting
static int source_part(const char *id) {   // the parts are "kit.a" and so on: the settings of kit
    for (int i = 0; i < g_setting_count; i++)
        if (!strncmp(id, "kit.", 4) && !strcmp(id + 4, g_settings[i].key)) return i;
    return -1;
}
static int source_set_part(int row, const char *part, int on) {
    for (int i = 0; i < g_setting_count; i++)
        if (g_settings[i].row == row && !strcmp(g_settings[i].key, part)) return parts_set[i] = on, strcmp(part, refused_id) ? 0 : -1;
    return -1;
}
int cat_set_part(int row, const char *part, int on) { return source_set_part(row, part, on); }

// ---- rows
// An entry in parts, a on and b off, and what the source finds out about the needs.
static void kit(void) {
    CatRow *k = mine("kit", "1", 1);
    k->flags |= CAT_F_PARTS;
    snprintf(k->homepage, sizeof k->homepage, "https://example.org/kit");
    memset(g_settings, 0, CAT_SETTINGS_MAX * sizeof *g_settings), memset(parts_set, 0, sizeof parts_set);
    g_setting_count = 2;
    for (int i = 0; i < 2; i++) {
        CatSetting *s = &g_settings[i];
        s->row = cat_find("kit");
        snprintf(s->key, sizeof s->key, "%c", 'a' + i), snprintf(s->label, sizeof s->label, "Part %c", 'A' + i);
        snprintf(s->stored, sizeof s->stored, "b:%d", !i), snprintf(s->version, sizeof s->version, "%d", 3 + i);
    }
}
static void find_parts(void) {
    for (int i = 0; i < g_count; i++)
        for (int d = 0; d < g_rows[i].need_count; d++)
            cat_dep_find_part(&g_rows[i].needs[d], g_rows, g_count, cat_setting(source_part(g_rows[i].needs[d].id)));
}
static CatRow *add(const char *id, const char *version, unsigned flags) {
    CatRow *r = &g_rows[g_count++];
    memset(r, 0, sizeof *r);
    snprintf(r->id, sizeof r->id, "%s", id), snprintf(r->name, sizeof r->name, "%s", id), snprintf(r->version, sizeof r->version, "%s", version);
    r->flags = flags | CAT_F_DATA, r->size = 10;
    return r;
}
static CatRow *avail(const char *id, const char *version) { return add(id, version, CAT_F_AVAILABLE); }
static CatRow *mine(const char *id, const char *version, int on) { CatRow *r = add(id, version, 0); r->on = on; return r; }
static CatRow *update(const char *id, const char *version, const char *to, int on) {
    CatRow *r = mine(id, version, on);
    r->flags |= CAT_F_UPDATE, snprintf(r->update_version, sizeof r->update_version, "%s", to);
    return r;
}
static void dep(CatDep *list, int *n, const char *id, const char *range) {
    snprintf(list[*n].id, CAT_ID, "%s", id), snprintf(list[(*n)++].range, CAT_VERSION, "%s", range);
}
static void needs(const char *who, const char *id, const char *range) { CatRow *r = &g_rows[cat_find(who)]; dep(r->needs, &r->need_count, id, range); }
static void clashes_with(const char *who, const char *id) { CatRow *r = &g_rows[cat_find(who)]; dep(r->conflicts, &r->conflict_count, id, ""); }
static CatRow *row(const char *id) { return &g_rows[cat_find(id)]; }
static void clear(void) {
    memset(g_rows, 0, CAT_MODS_MAX * sizeof *g_rows), g_count = g_setting_count = 0;
    memset(&lib, 0, sizeof lib), memset(&set, 0, sizeof set);
    lib.index_ok = 1, room = -1, page_of = NULL, refusal = 0, refused_id[0] = 0, sets = stops = asks = 0, asked[0] = 0;
    count = behind = 0, said[0] = 0, stopped = 0, saves_box = 0;
    memset(disk, 0, sizeof disk);
}

// ---- the plan
static CatGetPlan plan;
// "+a ^b c" : a comes, b is updated, c turns on; then "-d" for each that goes off
static const char *of(const char *id) {
    static char out[600];
    out[0] = 0;
    if (!cat_get_plan(cat_find(id), &plan)) {
        snprintf(out, sizeof out, "! %s: %s", plan.cant_name, plan.cant_why);
        return out;
    }
#define PUT(...) snprintf(out + strlen(out), sizeof out - strlen(out), __VA_ARGS__)
    for (int i = 0; i < plan.n; i++) PUT("%s%s%s", i ? " " : "", plan.item[i].act == CAT_GET_INSTALL ? "+" : plan.item[i].act == CAT_GET_UPDATE ? "^" : "", plan.item[i].id);
    for (int i = 0; i < plan.off_n; i++) PUT(" -%s", plan.off[i]);
    return out;
}

static void plans(void) {
    clear();
    avail("pack", "1.3"), avail("core", "2.0"), avail("cam", "1.1");
    SAYS(of("pack"), "+pack");
    CHECK(plan.fetch == 1 && plan.bytes == 10, "one mod alone");
    needs("pack", "core", ">=2"), needs("pack", "cam", ""), needs("cam", "core", "");
    SAYS(of("pack"), "+core +cam +pack");   // a shared need once, needs first
    CHECK(plan.fetch == 3 && plan.bytes == 30, "all three are counted");
    row("cam")->size = 0;
    SAYS(of("pack"), "+core +cam +pack");
    CHECK(!plan.bytes, "a size that isn't known makes no sum");
    needs("core", "pack", ""), needs("core", "core", "");   // a circle, and a mod that needs itself
    SAYS(of("pack"), "+core +cam +pack");

    // what is here
    clear();
    avail("pack", "1"), mine("on", "1", 1), mine("off", "1", 0), mine("deep", "1", 0);
    needs("pack", "on", ""), needs("pack", "off", ""), needs("off", "deep", "");
    SAYS(of("pack"), "deep off +pack");
    CHECK(plan.fetch == 1, "nothing but the mod is downloaded");
    mine("lacks", "1", 0), avail("more", "1"), needs("lacks", "more", "");
    SAYS(of("lacks"), "+more lacks");   // a mod that is here and lacks its need

    // what can't be had
    clear();
    avail("pack", "1"), avail("hand", "1"), avail("newer", "1"), avail("old", "1.0");
    row("hand")->flags |= CAT_F_MANUAL, snprintf(row("newer")->unmet, 64, "needs");
    needs("pack", "ghost", "");
    SAYS(of("pack"), "! ghost: nowhere");
    snprintf(row("pack")->needs[0].id, CAT_ID, "hand");
    SAYS(of("pack"), "! hand: elsewhere");
    snprintf(row("pack")->needs[0].id, CAT_ID, "newer");
    SAYS(of("pack"), "! newer: unmet");
    snprintf(row("pack")->needs[0].id, CAT_ID, "old"), snprintf(row("pack")->needs[0].range, CAT_VERSION, ">=2");
    SAYS(of("pack"), "! old: library has 1.0");
    SAYS(of("hand"), "! hand: elsewhere");
    clear();
    avail("pack", "1"), avail("mid", "1"), needs("pack", "mid", ""), needs("mid", "ghost", "");
    SAYS(of("pack"), "! ghost: nowhere");   // further down
    clear();
    avail("pack", "1"), mine("sick", "1", 0), needs("pack", "sick", "");
    row("sick")->dep_applied = 1, row("sick")->own_health = CAT_HEALTH_BLOCKED, snprintf(row("sick")->own_why, CAT_LINE, "too old");
    SAYS(of("pack"), "! sick: too old");
    clear();
    avail("pack", "1"), room = 5;
    SAYS(of("pack"), "! pack: disk full");
    CHECK(!cat_get_plan(-1, &plan), "no row");

    // versions
    clear();
    avail("pack", "1"), update("core", "1.0", "2.0", 1), needs("pack", "core", ">=2");
    SAYS(of("pack"), "^core +pack");
    SAYS(plan.item[0].version, "2.0");
    page_of = "core", page_needs = "base", avail("base", "1");
    SAYS(of("pack"), "+base ^core +pack");   // what the update needs, as the library's list says
    list_needs = "lamp", avail("lamp", "1");
    SAYS(of("pack"), "+base +lamp ^core +pack");   // the list itself names one more
    page_of = NULL;
    SAYS(of("pack"), "+lamp ^core +pack");
    list_needs = NULL;
    mine("user", "1", 0), needs("user", "core", "1.x");
    SAYS(of("pack"), "! core: 2.0 needed, user wants 1.0");
    clear();
    avail("pack", "1"), avail("mid", "1"), update("core", "1.0", "2.0", 0);
    needs("pack", "core", ""), needs("pack", "mid", ""), needs("mid", "core", ">=2");   // the second one needs the newer one
    SAYS(of("pack"), "^core +mid +pack");
    snprintf(row("pack")->needs[0].range, CAT_VERSION, "1.x");
    SAYS(of("pack"), "! core: is 2.0, pack needs 1.x");
    clear();
    avail("pack", "1"), mine("core", "1.0", 1), needs("pack", "core", ">=2");
    SAYS(of("pack"), "! core: is 1.0, pack needs 2");

    // clashes
    clear();
    avail("pack", "1"), avail("core", "1"), mine("rival", "1", 1), mine("fan", "1", 1), mine("asleep", "1", 0);
    needs("pack", "core", ""), needs("fan", "rival", ""), clashes_with("rival", "core"), clashes_with("core", "asleep");
    SAYS(of("pack"), "+core +pack -fan -rival");
    clashes_with("pack", "core");
    CHECK(of("pack")[0] == '!', "two that can't be on together");

    // limits
    clear();
    avail("pack", "1");
    for (int i = 0; i < CAT_GET_MAX; i++) {
        char id[16];
        snprintf(id, sizeof id, "n%d", i);
        avail(id, "1");
        needs(i ? asked : "pack", id, "");   // a chain
        snprintf(asked, sizeof asked, "%s", id);
    }
    SAYS(of("pack"), "! pack: too many");
    clear();
    avail("pack", "1")->flags |= CAT_F_LUA;
    for (int i = 0; i < MOD_LIMIT; i++) mine("s", "1", 1)->flags |= CAT_F_LUA, snprintf(g_rows[g_count - 1].id, CAT_ID, "s%d", i);
    SAYS(of("pack"), "+pack");
    CHECK(plan.on_why[0], "one script too many: it can be installed, not turned on");
    clashes_with("pack", "s3");
    of("pack");
    CHECK(!plan.on_why[0], "one goes off for it");

    // the mods of game files, by the lines of their list
    clear();
    avail("pack", "1")->flags |= CAT_F_DATA, avail("core", "1")->flags |= CAT_F_DATA, needs("pack", "core", "");
    mine("f3", "1", 1)->flags |= CAT_F_DATA;
    listed = ROMFS_MODS_MAX - 2;
    of("pack");
    CHECK(!plan.on_why[0], "room for both");
    listed++;
    SAYS(of("pack"), "+core +pack");
    SAYS(plan.on_why, "only 256 of files");
    listed_too = "core", listed--;
    of("pack");
    CHECK(!plan.on_why[0], "one of them has its line already");
    listed_too = NULL, listed++;
    clashes_with("pack", "f3");
    SAYS(of("pack"), "+core +pack -f3");
    CHECK(!plan.on_why[0], "one goes off for them");
    clear();
    avail("pack", "1")->flags = CAT_F_AVAILABLE | CAT_F_LUA;
    listed = ROMFS_MODS_MAX + 5;
    of("pack");
    CHECK(!plan.on_why[0], "a script has no line there");
    listed = 0;
}

// ---- the queue
static CatQueueStatus st;
#define KNOWN(id) (!(row(id)->flags & CAT_F_NEW))
static uint64_t now;
static int tick(void) { cat_queue_tick(now += 10); return cat_queue_status(&st); }
static int ask(const char *id, int turn_on) { return cat_get_plan(cat_find(id), &plan) && cat_queue_add(&plan, turn_on); }
static const char *runs;   // the mod that runs: its new version waits for the next start
static void lib_ends(int state, int why) {
    set.state = state, set.why = why, lib.state = MODLIB_IDLE;
    if (state != MODLIB_SET_DONE) return;
    char all[400], *p = all;
    snprintf(all, sizeof all, "%s ", asked);
    for (char *e; (e = strchr(p, ' ')); p = e + 1) {   // in the folder now, off
        *e = 0;
        CatRow *r = row(p);
        if (runs && !strcmp(r->id, runs) && r->flags & CAT_F_UPDATE)
            r->waits = CAT_WAITS_UPDATE | CAT_WAITS_QUEUED, memcpy(r->wait_version, r->update_version, sizeof r->wait_version);
        else if (r->flags & CAT_F_UPDATE) memcpy(r->version, r->update_version, sizeof r->version);
        r->flags &= ~(CAT_F_AVAILABLE | CAT_F_UPDATE);
    }
}
static void three(void) {
    clear();
    avail("pack", "1"), avail("core", "1"), avail("cam", "1"), avail("other", "1");
    needs("pack", "core", ""), needs("pack", "cam", ""), needs("other", "core", "");
}
static const char *note_of(void) {
    static char t[CAT_QUEUE_NOTE];
    int plain;
    if (!cat_queue_note(t, sizeof t, &plain)) t[0] = 0;
    return t;
}

static void queued(void) {
    three();
    CHECK(tick() == CAT_QUEUE_IDLE && !cat_queue_plan(), "nothing to do");
    row("pack")->flags |= CAT_F_NEW, row("core")->flags |= CAT_F_NEW, row("other")->flags |= CAT_F_NEW;
    CHECK(ask("pack", 1) && tick() == CAT_QUEUE_WORKING, "it starts");
    CHECK(!KNOWN("pack"), "NEW until it is here");
    SAYS(asked, "core cam pack");
    CHECK(st.at == 1 && st.n == 3, "1 of 3");
    SAYS(st.name, "core");
    set.at = 1, set.done = 3, set.total = 9, snprintf(set.id, sizeof set.id, "cam");
    CHECK(tick() == CAT_QUEUE_WORKING && st.at == 2 && st.done == 3 && st.total == 9, "2 of 3");
    SAYS(st.name, "cam");
    CHECK(cat_queue_waits("pack") && !cat_queue_waits("cam") && !cat_queue_waits("other"), "what waits");
    CHECK(ask("pack", 0) && count == 1, "asked for twice: once");
    CHECK(ask("other", 0) && tick() == CAT_QUEUE_WORKING && st.n == 5 && cat_queue_waits("other"), "another one waits its turn");
    lib_ends(MODLIB_SET_DONE, 0);
    CHECK(tick() == CAT_QUEUE_PLACED && !row("pack")->on, "placed, not on yet");
    tick();
    CHECK(row("pack")->on && row("core")->on && row("cam")->on, "all three are on");
    CHECK(KNOWN("pack") && KNOWN("core") && !KNOWN("other"), "what the player installed is not NEW");
    tick();
    SAYS(asked, "other");   // what it needs came with the first
    CHECK(st.at == 4 && st.n == 4, "4 of 4");
    lib_ends(MODLIB_SET_DONE, 0);
    tick(), tick();
    CHECK(tick() == CAT_QUEUE_IDLE && !row("other")->on, "installed only: it stays off");
    CHECK(KNOWN("other"), "nor one that stays off");
    SAYS(note_of(), "");

    three();   // the library has something else to do, or has a question open
    lib.state = MODLIB_WORKING;
    ask("pack", 0), tick();
    CHECK(!sets && st.state == CAT_QUEUE_WORKING, "it waits for the library");
    lib.state = MODLIB_IDLE, asks = 1, tick();
    CHECK(!sets, "a question isn't dropped");
    asks = 0, tick();
    CHECK(sets == 1, "then it starts");
    set.state = MODLIB_SET_ASKED, lib.state = MODLIB_IDLE, asks = 1, tick(), tick();
    CHECK(sets == 1 && count == 1, "it waits for the answer");
    lib_ends(MODLIB_SET_FAILED, MODLIB_WHY_KEPT_YOURS), snprintf(set.id, sizeof set.id, "core"), asks = 0, tick();
    CHECK(!count && !row("pack")->on, "the player kept their own: the install is over");
    SAYS(note_of(), "core: kept yours");
    SAYS(note_of(), "");
}

static void fails(void) {
    three();
    ask("pack", 1), ask("other", 0), tick();
    set.at = 1, set.ready = 1;
    lib_ends(MODLIB_SET_FAILED, MODLIB_WHY_OFFLINE);
    CHECK(tick() == CAT_QUEUE_FAILED && st.fetched && st.ready == 1 && st.of == 3, "it stands still");
    SAYS(st.name, "cam");
    SAYS(st.why, "offline");
    tick(), tick();
    CHECK(sets == 1, "nothing starts before the answer");
    cat_queue_answer(CAT_QUEUE_YES), tick();
    CHECK(sets == 2 && !stops, "tried again, with what was downloaded kept");
    SAYS(asked, "core cam pack");
    lib_ends(MODLIB_SET_FAILED, MODLIB_WHY_IN_USE);
    CHECK(tick() == CAT_QUEUE_FAILED && !st.fetched, "it failed while placing");
    cat_queue_answer(CAT_QUEUE_NO), tick();
    CHECK(stops == 1 && sets == 3, "given up: the next one goes on");
    SAYS(asked, "core other");

    three();   // cancel
    ask("pack", 1), ask("other", 1), tick();
    cat_queue_cancel();
    CHECK(stops == 1 && count == 1, "what waited is gone");
    lib_ends(MODLIB_SET_STOPPED, MODLIB_WHY_STOPPED), tick();
    CHECK(tick() == CAT_QUEUE_IDLE && sets == 1, "canceled");
    ask("pack", 1), tick(), cat_queue_cancel();
    lib_ends(MODLIB_SET_DONE, 0), tick(), tick();
    CHECK(!count && !row("pack")->on, "too late to cancel: here, and off");
    three();
    lib.state = MODLIB_WORKING, ask("pack", 1), tick(), cat_queue_cancel();
    CHECK(!count && !sets, "canceled before it started");
}

static void others_jobs(void) {
    three();   // another install of the library's: not the queue's to stop, nor its outcome
    lib.state = MODLIB_WORKING, set.state = MODLIB_SET_RUNNING, set.serial = 0;
    ask("pack", 1), tick(), cat_queue_cancel();
    CHECK(!count && !stopped, "Cancel stops nothing of another's");
    lib.state = MODLIB_IDLE, ask("pack", 1), tick(), lib_ends(MODLIB_SET_DONE, 0);
    set.serial = 0, set.state = MODLIB_SET_FAILED, set.why = MODLIB_WHY_OFFLINE;   // over, and another failed since
    CHECK(tick() == CAT_QUEUE_WORKING, "a failure of another's");
    tick(), tick(), tick();
    CHECK(!count && row("pack")->on && sets == 1, "ours was done: it turns on");

    three();   // asked for again while the canceled one still ends
    ask("pack", 1), tick(), cat_queue_cancel();
    CHECK(cat_queue_status(&st) == CAT_QUEUE_WORKING && st.canceled && !cat_queue_waits("pack"), "it is ending");
    CHECK(ask("pack", 0) && count == 2 && cat_queue_waits("pack"), "the new one waits");
    lib_ends(MODLIB_SET_FAILED, MODLIB_WHY_OFFLINE), tick();   // the library's word crossed the Cancel
    CHECK(count == 1 && tick() == CAT_QUEUE_WORKING && sets == 2, "no failure box, and the new one starts");
}

static void changes(void) {
    three();   // the list changed while it waited
    lib.state = MODLIB_WORKING;
    ask("pack", 1), tick();
    avail("late", "1"), needs("cam", "late", "");
    lib.state = MODLIB_IDLE;
    CHECK(tick() == CAT_QUEUE_CHANGED && !sets && cat_queue_plan()->fetch == 4, "more is needed: asked again");
    cat_queue_answer(CAT_QUEUE_YES), tick();
    SAYS(asked, "core late cam pack");
    lib_ends(MODLIB_SET_DONE, 0), tick(), tick();
    CHECK(!row("pack")->on, "Install only was the later answer");

    three();
    lib.state = MODLIB_WORKING, ask("pack", 1), tick();
    needs("cam", "ghost", ""), lib.state = MODLIB_IDLE, tick();
    CHECK(!count && !sets, "it can't be had any more");
    SAYS(note_of(), "pack gone, ghost: nowhere");

    three();   // what turning on would change besides
    mine("rival", "1", 0), clashes_with("rival", "core");
    ask("pack", 1), tick();
    row("rival")->on = 1;   // turned on meanwhile
    lib_ends(MODLIB_SET_DONE, 0), tick(), tick();
    CHECK(!row("pack")->on && !row("core")->on && row("rival")->on, "nothing the question didn't list");
    SAYS(note_of(), "pack off: changes more");
    three();
    mine("rival", "1", 1), clashes_with("rival", "core");
    ask("pack", 1), tick(), lib_ends(MODLIB_SET_DONE, 0), tick(), tick();
    CHECK(row("pack")->on && !row("rival")->on, "what it listed goes off");
    three();   // a need the list didn't know shows once it is here
    ask("pack", 1), tick(), lib_ends(MODLIB_SET_DONE, 0), needs("core", "ghost", ""), tick(), tick();
    CHECK(!row("pack")->on && !row("cam")->on, "it stays off");
    SAYS(note_of(), "pack off: missing ghost");

    three();   // the list of scripts is full: the mod it needs is refused, so neither goes on
    static const CatSource source = {.take = source_take, .set_on = source_set_on, .part = source_part, .set_part = source_set_part};
    g_source = &source;
    ask("pack", 1), tick(), lib_ends(MODLIB_SET_DONE, 0), snprintf(refused_id, sizeof refused_id, "cam"), tick(), tick();
    CHECK(!row("pack")->on && !row("core")->on, "a refused need");
    SAYS(note_of(), "pack off: cam: only 64");
    three(), ask("pack", 1), tick(), lib_ends(MODLIB_SET_DONE, 0), snprintf(refused_id, sizeof refused_id, "pack"), tick(), tick();
    SAYS(note_of(), "pack off: only 64");
    three(), mine("rival", "1", 1), clashes_with("rival", "core");   // refused after another went off for it: that one is back
    ask("pack", 1), tick(), lib_ends(MODLIB_SET_DONE, 0), snprintf(refused_id, sizeof refused_id, "pack"), tick(), tick();
    CHECK(!row("pack")->on && !row("core")->on && row("rival")->on, "all as it was");
    g_source = NULL;

    three();   // the question before a save loads is up: the rows stay as it read them
    ask("pack", 1), tick(), lib_ends(MODLIB_SET_DONE, 0), saves_box = 1, tick(), now += ROWS_MS, tick(), tick();
    CHECK(count == 1 && !row("pack")->on, "it waits for the box");
    saves_box = 0, tick();
    CHECK(!count && row("pack")->on, "then it goes on");

    three();   // the rows never show it
    ask("pack", 1), tick();
    set.state = MODLIB_SET_DONE, lib.state = MODLIB_IDLE, tick(), tick();
    CHECK(count == 1, "it waits for the rows");
    now += ROWS_MS, tick();
    CHECK(!count, "not for ever");
    SAYS(note_of(), "pack off: refused");

    three();   // an update as a need, and a mod that is here
    row("core")->flags &= ~CAT_F_AVAILABLE, row("core")->flags |= CAT_F_UPDATE, row("core")->on = 1;
    snprintf(row("core")->update_version, CAT_VERSION, "2"), snprintf(row("pack")->needs[0].range, CAT_VERSION, ">=2");
    row("pack")->flags &= ~CAT_F_AVAILABLE;
    CHECK(ask("pack", 1), "a mod that is here and lacks something");
    tick();
    SAYS(asked, "core cam");
    lib_ends(MODLIB_SET_DONE, 0), tick(), tick();
    CHECK(row("pack")->on && row("cam")->on && !strcmp(row("core")->version, "2"), "updated, and on");
    CHECK(ask("pack", 1) && !count, "nothing left to do");
    row("pack")->on = 0;
    CHECK(ask("pack", 0) && !count && ask("pack", 1) && count, "nothing to download, only to turn on");
    CHECK(tick() == CAT_QUEUE_PLACED && st.at <= st.n, "no 1 of 0");
    tick();
    CHECK(!count && row("pack")->on, "it is on");

    three();
    for (int i = 0; i < CAT_QUEUE_MAX + 1; i++) {
        char id[16];
        snprintf(id, sizeof id, "q%d", i), avail(id, "1");
        CHECK(ask(id, 0) == (i < CAT_QUEUE_MAX), "a full queue takes no more");
    }
    CHECK(note_of()[0], "and says so");
}

// ---- one part of an entry in parts
static void one_part(void) {
    static const CatSource source = {.take = source_take, .set_on = source_set_on, .part = source_part, .set_part = source_set_part};
    g_source = &source;
    clear(), avail("pack", "1"), kit();
    needs("pack", "kit.a", ">=3"), find_parts();
    SAYS(of("pack"), "+pack");   // on already, at the part's version, not the entry's
    snprintf(row("pack")->needs[0].id, CAT_ID, "kit.b"), find_parts();
    SAYS(of("pack"), "kit.b +pack");   // off, though its entry is on
    SAYS(plan.item[0].name, "kit: Part B");
    SAYS(plan.item[0].version, "4");
    snprintf(row("pack")->needs[0].range, CAT_VERSION, ">=9");
    SAYS(of("pack"), "! kit: Part B: is 4, pack needs 9");
    snprintf(row("pack")->needs[0].id, CAT_ID, "kit.z"), row("pack")->needs[0].range[0] = 0, find_parts();
    SAYS(of("pack"), "! kit: z: site");   // the entry is here without it: its page has it
    page_of = "core", page_needs = "kit.b", avail("base", "1"), update("core", "1", "2", 1), needs("base", "core", ">=2");
    SAYS(of("base"), "kit.b ^core +base");   // a need only the library's page of the update names

    clear(), avail("pack", "1"), avail("kit", "1")->flags |= CAT_F_MANUAL;
    snprintf(row("kit")->homepage, sizeof row("kit")->homepage, "https://example.org/kit");
    needs("pack", "kit.a", ""), find_parts();
    SAYS(of("pack"), "! kit: a: site");
    SAYS(plan.cant_id, "kit");   // the row with the address

    // the rows' own rules, and turning on with the part alone
    static CatPlan on;
    clear(), mine("user", "1", 0), kit(), mine("fan", "1", 1);
    needs("user", "kit.b", ""), needs("fan", "kit.a", ""), find_parts(), cat_deps_apply(g_rows, g_count);
    CHECK(row("user")->needs[0].state == CAT_DEP_OFF && row("fan")->needs[0].state == CAT_DEP_MET && !row("fan")->health, "off and met");
    cat_plan_toggle(cat_find("user"), 1, &on);
    CHECK(!on.blocked[0] && on.turn_on_count == 1 && on.turn_on[0] == cat_find("kit") && on.turn_on_part[0] == 2, "only that part");
    char called[CAT_NAME * 2];
    cat_plan_name(on.turn_on[0], on.turn_on_part[0], called, sizeof called);
    SAYS(called, "kit: Part B");
    cat_plan_name(on.turn_on[0], 0, called, sizeof called);
    SAYS(called, "kit");
    CHECK(!cat_plan_switch(&on, 0, 1) && parts_set[1] && !strcmp(g_settings[1].stored, "b:1"), "it goes on");
    CHECK(row("user")->needs[0].state == CAT_DEP_MET, "the need is met at once");
    CHECK(!cat_plan_toggle(cat_find("user"), 1, &on), "nothing else to do");
    CHECK(!cat_set_on_part(0, 0) && row("kit")->on && row("fan")->health == CAT_HEALTH_BLOCKED, "the other part off: the entry stays on, its user is told");
    CHECK(!cat_set_on_part(1, 0) && !row("kit")->on, "no part on: the entry is off");
    row("kit")->on = 1;
    cat_plan_toggle(cat_find("kit"), 0, &on);
    CHECK(on.turn_off_count == 1 && on.turn_off[0] == cat_find("fan"), "the entry off takes along what needs a part of it");
    int by[4];
    CHECK(cat_needed_by(cat_find("kit"), by, 4) == 2, "who needs a part needs the entry");
    snprintf(g_settings[1].held_by, CAT_ID, "a"), find_parts();
    CHECK(row("user")->needs[0].part_state == CAT_PART_ON, "held by a part that is on");
    CHECK(cat_part_needed_by(cat_find("kit"), "b", by, 4) == 1 && by[0] == cat_find("user"), "who needs that part");
    CHECK(cat_part_needed_by(cat_find("kit"), "a", by, 4) == 2, "and who needs a part it holds");
    CHECK(!cat_part_needed_by(cat_find("kit"), "z", by, 4), "no such part, nobody");

    // through the queue, and taken back when the mod is refused
    for (int refuse = 0; refuse < 2; refuse++) {
        clear(), avail("pack", "1"), kit(), needs("pack", "kit.b", ""), find_parts();
        CHECK(ask("pack", 1) && count == 1, "asked");
        tick();
        SAYS(asked, "pack");
        lib_ends(MODLIB_SET_DONE, 0), find_parts();
        if (refuse) snprintf(refused_id, sizeof refused_id, "pack");
        tick(), tick();
        CHECK(row("pack")->on == !refuse && parts_set[1] == !refuse && row("kit")->on, "the part goes on with the mod, or neither");
    }
    refused_id[0] = 0, g_source = NULL, g_setting_count = 0;
}

// ---- several in one question
static CatGetMany many;
static CatCollectionPlan on_plan;
static void shelf_of(const char *id, const char *range) {
    CatCollectionMod *m = &shelf.mods[shelf.mod_count++];
    snprintf(m->id, sizeof m->id, "%s", id), snprintf(m->range, sizeof m->range, "%s", range);
}
static const char *rows_of(const int *rows, int n) {
    static char t[400];
    t[0] = 0;
    for (int i = 0; i < n; i++) snprintf(t + strlen(t), sizeof t - strlen(t), "%s%s", i ? " " : "", cat_row(rows[i])->id);
    return t;
}
static void finish(void) {
    for (int i = 0; count && i < 100; i++) {
        tick();
        if (set.state != MODLIB_SET_RUNNING) continue;
        lib_ends(MODLIB_SET_DONE, 0);
        if (page_of && !row(page_of)->need_count) needs(page_of, page_needs, "");   // the new version's own card
    }
}

static void for_a_collection(void) {
    three();
    mine("was", "1", 1), avail("old", "1"), mine("rival", "1", 1), avail("foe", "1"), clashes_with("foe", "rival");
    mine("half", "1", 0), avail("lens", "1"), needs("half", "lens", "");
    memset(&shelf, 0, sizeof shelf), snprintf(shelf.id, sizeof shelf.id, "cams");
    shelf_of("was", ""), shelf_of("pack", ""), shelf_of("other", ""), shelf_of("old", ">=2"), shelf_of("ghost", ""), shelf_of("foe", ""), shelf_of("half", "");
    memset(&on_plan, 0, sizeof on_plan);   // as cat_collection_plan makes it
    for (int i = 1; i < 6; i++) on_plan.missing[on_plan.missing_count++] = i;
    on_plan.skipped[on_plan.skipped_count++] = cat_find("half"), snprintf(on_plan.skipped_why[0], CAT_LINE, "lacks lens");
    cat_collection_get(&shelf, &on_plan, &many);
    SAYS(rows_of(many.row, many.n), "pack other half");
    SAYS(rows_of(many.comes, many.comes_n), "core cam pack other lens");   // what two of them need counts once
    CHECK(many.bytes == 50, "the size of all");
    CHECK(on_plan.missing_count == 3 && on_plan.missing[0] == 3 && on_plan.missing[2] == 5, "a wrong version, one that is nowhere and one that turns a mod off stay out");
    CHECK(!on_plan.skipped_count, "what it lacks is in the library");
    CHECK(!strncmp(on_plan.missing_why[0], "has 1, not ", 11), on_plan.missing_why[0]);
    SAYS(on_plan.missing_why[1], "not listed there");
    SAYS(on_plan.missing_why[2], "turns off rival");
    noted[0] = 0, watched = 0;
    CHECK(cat_get_many_add(&many, &shelf) == 3 && count == 3, "each an install of its own");
    finish();
    CHECK(row("pack")->on && row("other")->on && row("half")->on && row("rival")->on, "all on, nothing off");
    SAYS(noted, "cams:core cams:cam cams:pack cams:other cams:lens cams:half ");
    static CatIdList went_on;
    char of_it[CAT_ID];
    CHECK(cat_queue_collection_on(of_it, &went_on) && went_on.count == 6 && !strcmp(of_it, "cams"), "all that went on, for the tab to name");
    CHECK(!cat_queue_collection_on(of_it, &went_on), "told once");
    CHECK(watched == 3, "older notes are looked at before each");

    // what goes on with the same yes counts as on: one that is here, and one from the library
    three(), mine("here", "1", 0), avail("foe", "1"), clashes_with("foe", "here"), avail("late", "1"), clashes_with("cam", "late");
    shelf.mod_count = 0, memset(&on_plan, 0, sizeof on_plan);
    shelf_of("here", ""), shelf_of("foe", ""), shelf_of("pack", ""), shelf_of("late", "");
    on_plan.turn_on[on_plan.turn_on_count++] = cat_find("here");
    for (int i = 1; i < 4; i++) on_plan.missing[on_plan.missing_count++] = i;
    cat_collection_get(&shelf, &on_plan, &many);
    SAYS(rows_of(many.row, many.n), "pack");
    CHECK(on_plan.missing_count == 2 && on_plan.missing[0] == 1 && on_plan.missing[1] == 3, "the two that clash stay out");
    SAYS(on_plan.missing_why[0], "turns off here");
    SAYS(on_plan.missing_why[1], "turns off cam");

    three(), mine("lens", "1", 1), needs("pack", "lens", "");   // a need that was on, and one that is refused
    static const CatSource source = {.take = source_take, .set_on = source_set_on};
    g_source = &source, noted[0] = 0;
    ask("other", 0), cat_get_plan(cat_find("pack"), &plan), cat_queue_add_for(&plan, 1, "cams");
    snprintf(refused_id, sizeof refused_id, "pack"), finish();
    SAYS(noted, "");
    refused_id[0] = 0, ask("pack", 1), finish();
    CHECK(row("pack")->on, "asked for by itself later");
    SAYS(noted, "");
    g_source = NULL;
}

// A mod that waits in the queue already goes on for the collection that asks for it, unless the player had asked for it to go on.
static void collection_of_queued(void) {
    static const CatSource source = {.take = source_take, .set_on = source_set_on};
    g_source = &source;
    for (int by_hand = 0; by_hand < 2; by_hand++) {
        CatIdList on;
        char of_it[CAT_ID];
        three(), noted[0] = 0;
        CHECK(cat_get_plan(cat_find("other"), &plan) && cat_queue_add(&plan, by_hand) && cat_queue_add_for(&plan, 1, "cams") && count == 1, "queued once");
        finish();
        CHECK(row("other")->on, "on");
        SAYS(noted, by_hand ? "" : "cams:core cams:other ");
        cat_queue_collection_on(of_it, &on);
    }
    // installed again from its own page after a collection had it on: the notes see it here and off before it goes on
    three(), watched_off = 0;
    CHECK(ask("other", 1), "by hand alone");
    finish();
    CHECK(row("other")->on && watched_off, "an older note lets go of it");
    g_source = NULL;
}

// Needs of needs of needs: followed so far that a chain of any length can't use up the stack.
static void deep_needs(void) {
    for (int n = 40; n <= 400; n += 360) {
        clear();
        for (int i = 0; i < n; i++) {
            char id[16], next[16];
            snprintf(id, sizeof id, "link%d", i), snprintf(next, sizeof next, "link%d", i + 1);
            if (i) mine(id, "1", 1);   // all but the first are here and on
            else avail(id, "1");
            if (i < n - 1) needs(id, next, "");
        }
        const int can = cat_get_plan(cat_find("link0"), &plan);
        CHECK(n == 40 ? can && plan.n == 1 : !can && plan.cant_id[0], n == 40 ? "a long chain is followed" : "an endless one is refused");
    }
}

// ---- a setup
static CatDiff diff;
static void differs(int kind, const char *id) {   // as cat_profile_diff makes it, by kind
    diff.e = realloc(diff.e, (size_t)(diff.count + 1) * sizeof *diff.e);
    CatDiffEntry *e = &diff.e[diff.count++];
    memset(e, 0, sizeof *e);
    e->kind = kind, e->row = kind == CATD_NOT_INSTALLED ? -1 : cat_find(id);
    snprintf(e->id, sizeof e->id, "%s", id), snprintf(e->name, sizeof e->name, "%s", id);
}
static const char *kinds_of(int kind) {   // its ids, each with its why
    static char t[600];
    t[0] = 0;
    for (int i = 0; i < diff.count; i++)
        if (diff.e[i].kind == kind) snprintf(t + strlen(t), sizeof t - strlen(t), "%s%s%s%s", t[0] ? "; " : "", diff.e[i].id, diff.e[i].why[0] ? ": " : "", diff.e[i].why);
    return t;
}
static char ordered[300];   // what the load order was set to, and how often
static int orders;
static int source_set_order(const char (*ids)[CAT_ID], int n) {
    ordered[0] = 0, orders++;
    for (int i = 0; i < n; i++) snprintf(ordered + strlen(ordered), sizeof ordered - strlen(ordered), "%s%s", i ? " " : "", ids[i]);
    return 1;
}
static void for_a_setup(void) {
    static CatProfileMod mods[] = {{.id = "pack", .version = "1.4", .on = 1}, {.id = "other", .on = 1}, {.id = "old", .version = "2.0", .on = 1}, {.id = "ghost", .on = 1},
                                   {.id = "foe", .on = 1}, {.id = "gang", .on = 1}, {.id = "site", .on = 1}, {.id = "new", .on = 1}, {.id = "deep", .on = 1}, {.id = "half", .on = 1},
                                   {.id = "user", .on = 1}};
    static char order_of[3][CAT_ID] = {"other", "pack", "was"};
    CatProfile p = {.mods = mods, .mod_count = sizeof mods / sizeof *mods, .order = order_of, .order_count = 3};
    three();
    avail("old", "1.7"), avail("foe", "1"), avail("gang", "1"), avail("site", "1")->flags |= CAT_F_MANUAL, snprintf(avail("new", "1")->unmet, 64, "needs");
    snprintf(row("site")->homepage, sizeof row("site")->homepage, "https://example.org/x");
    mine("rival", "1", 1), mine("stays", "1", 1), clashes_with("foe", "rival"), clashes_with("gang", "stays");
    avail("deep", "1"), needs("deep", "ghost", "");
    mine("half", "1", 0), avail("lens", "1"), needs("half", "lens", ""), mine("user", "1", 0), needs("user", "half", ""), mine("was", "1", 1);
    diff.count = 0;
    differs(CATD_BLOCKED, "half"), snprintf(diff.e[0].to, CAT_NAME, "lens");
    differs(CATD_TURN_ON, "half"), differs(CATD_TURN_ON, "user"), differs(CATD_TURN_OFF, "rival");
    static const char *const gone[] = {"pack", "other", "old", "ghost", "foe", "gang", "site", "new", "deep"};
    for (int i = 0; i < 9; i++) differs(CATD_NOT_INSTALLED, gone[i]);
    cat_profile_get(&p, &diff, &many);
    SAYS(rows_of(many.row, many.n), "half pack other foe user");
    SAYS(kinds_of(CATD_INSTALL), "lens; core; cam; pack; other; foe");
    SAYS(kinds_of(CATD_BLOCKED), "");
    SAYS(kinds_of(CATD_TURN_ON), "half; user");
    SAYS(kinds_of(CATD_NOT_INSTALLED), "old: has 1.7, not 2.x; ghost: not listed there; gang: turns off stays; site: from example.org; new: can't run; deep: wants ghost: nowhere");
    for (int i = 1; i < diff.count; i++) CHECK(diff.e[i - 1].kind <= diff.e[i].kind, "grouped by kind");
    CHECK(many.bytes == 60, "the size of all");

    // the mods of game files, with and without them; what the setup turns off makes room
    char why[200];
    listed = ROMFS_MODS_MAX - 3, listed_too = "rival";
    CHECK(!cat_profile_over(&diff, NULL, why, sizeof why) && cat_profile_over(&diff, &many, why, sizeof why), why);
    listed = 0, listed_too = NULL;

    // applied, then installed: each goes on, and those the order names take their places
    static const CatSource source = {.take = source_take, .set_on = source_set_on, .set_order = source_set_order};
    g_source = &source, orders = 0;
    row("rival")->on = 0;   // cat_profile_apply_but
    CHECK(cat_get_many_add_setup(&many, &p) == 5 && count == 5, "each an install of its own");
    finish();
    CHECK(row("half")->on && row("user")->on && row("pack")->on && row("other")->on && row("foe")->on && row("stays")->on && !row("rival")->on, "all on");
    CHECK(orders == 2 && !order_n, "once for each that the order names, and none is kept after");
    SAYS(ordered, "other pack was");
    SAYS(note_of(), "");

    // two that clash with what goes on with the setup, here or from the library, stay out
    three(), mine("here", "1", 0), avail("foe", "1"), clashes_with("foe", "here"), avail("late", "1"), clashes_with("cam", "late");
    diff.count = 0, differs(CATD_TURN_ON, "here");
    static const char *const three_of[] = {"foe", "pack", "late"};
    for (int i = 0; i < 3; i++) differs(CATD_NOT_INSTALLED, three_of[i]);
    CatProfile clash = {0};
    cat_profile_get(&clash, &diff, &many);
    SAYS(rows_of(many.row, many.n), "pack");
    SAYS(kinds_of(CATD_NOT_INSTALLED), "foe: turns off here; late: turns off cam");

    // one that is here and needs such a one: the same reason
    three(), mine("here", "1", 0), avail("foe", "1"), clashes_with("foe", "here"), mine("half", "1", 0), needs("half", "foe", "");
    diff.count = 0, differs(CATD_TURN_ON, "here"), differs(CATD_BLOCKED, "half"), snprintf(diff.e[1].to, CAT_NAME, "foe");
    cat_profile_get(&clash, &diff, &many);
    SAYS(kinds_of(CATD_BLOCKED), "half: turns off here");
    CHECK(!many.n, "nothing is offered");

    // rows built again between the question and the answer: the ids count
    three(), diff.count = 0, differs(CATD_NOT_INSTALLED, "other"), cat_profile_get(&p, &diff, &many);
    const CatRow last = *row("other");
    memmove(&g_rows[1], &g_rows[0], (size_t)(g_count - 1) * sizeof *g_rows), g_rows[0] = last;
    CHECK(cat_get_many_add_setup(&many, &p) == 1, "still there");
    SAYS(the_mod(&queue[0])->id, "other");
    cat_queue_cancel();
    CHECK(!order_n, "nor after a cancel");

    // it clashes with a mod that should have gone off and didn't: asked, not done
    three(), mine("rival", "1", 1), clashes_with("other", "rival");
    diff.count = 0, differs(CATD_TURN_OFF, "rival"), differs(CATD_NOT_INSTALLED, "other"), cat_profile_get(&p, &diff, &many);
    CHECK(cat_get_many_add_setup(&many, &p) == 1 && tick() == CAT_QUEUE_CHANGED, "a question of its own");
    cat_queue_answer(CAT_QUEUE_NO);
    g_source = NULL;

    // the library isn't there
    clear(), diff.count = 0, differs(CATD_NOT_INSTALLED, "pack");
    lib.index_ok = 0;
    cat_profile_get(&p, &diff, &many);
    CHECK(!many.n && diff.e[0].why[0] && strcmp(diff.e[0].why, "not listed there"), diff.e[0].why);
    // nothing is missing: nothing is planned
    three(), mine("half", "1", 0), avail("lens", "1"), diff.count = 0, differs(CATD_TURN_ON, "half"), cat_profile_get(&p, &diff, &many);
    CHECK(!many.n && diff.count == 1, "as it was");
    free(diff.e), memset(&diff, 0, sizeof diff);
}

// Another setup, "Before" or All off ends what the earlier setup still waits for; what the player asked for by hand stays.
static void setup_ends(void) {
    static CatProfileMod mods[] = {{.id = "pack", .version = "1.4", .on = 1}, {.id = "other", .on = 1}, {.id = "foe", .on = 1}};
    static char order_of[2][CAT_ID] = {"other", "pack"};
    static const CatSource source = {.take = source_take, .set_on = source_set_on, .set_order = source_set_order};
    CatProfile p = {.mods = mods, .mod_count = 3, .order = order_of, .order_count = 2};
    for (int started = 0; started < 2; started++) {
        three(), avail("foe", "1"), g_source = &source, orders = 0;
        diff.count = 0, differs(CATD_NOT_INSTALLED, "pack"), differs(CATD_NOT_INSTALLED, "other"), differs(CATD_NOT_INSTALLED, "foe");
        cat_profile_get(&p, &diff, &many);
        CHECK(cat_get_many_add_setup(&many, &p) == 3 && order_n == 2, "queued");
        CHECK(cat_get_plan(cat_find("other"), &plan) && cat_queue_add(&plan, 1) && count == 3, "one of them by hand too");
        if (started) tick();   // the first is downloading
        const int stops_were = stops;
        CHECK(cat_queue_end_setup() == 2, "two end, not the one asked for by hand");
        CHECK(!order_n && stops == stops_were + 1, "its order is gone, and its download is stopped");
        if (started) CHECK(count == 2 && queue[0].canceled && !strcmp(mod_id(&queue[1]), "other"), "the one that runs waits for the library's last word");
        finish();
        CHECK(!row("pack")->on && row("other")->on && !row("foe")->on && !orders, "only the one asked for by hand goes on");
        CHECK(!count, "and nothing waits");
    }
    // asked for by hand to be installed only, then wanted by a setup that ends: installed, and off
    three();
    CHECK(cat_get_plan(cat_find("other"), &plan) && cat_queue_add(&plan, 0) && cat_queue_add_setup(&plan) && count == 1, "one install");
    cat_queue_end_setup(), finish();
    CHECK(!(row("other")->flags & CAT_F_AVAILABLE) && !row("other")->on, "here, and off as asked");
    // and with the setup still there it goes on
    three();
    CHECK(cat_get_plan(cat_find("other"), &plan) && cat_queue_add(&plan, 0) && cat_queue_add_setup(&plan), "again");
    finish();
    CHECK(row("other")->on, "the setup wants it on");
    g_source = NULL;
}

static void updates(void) {
    int left[8], n;
    three();
    update("shades", "1.0", "1.1", 1), update("quiet", "1", "2", 0), update("hand", "1", "2", 1)->flags |= CAT_F_MANUAL;
    update("base", "1", "2", 1), mine("fan", "1", 1), needs("fan", "base", "1.x");
    page_of = "shades", page_needs = "core";
    CHECK(!cat_get_update(cat_find("base"), &plan), "another mod works only with the old one");
    SAYS(plan.cant_why, "fan wants 1");
    CHECK(cat_get_update(cat_find("fan"), &plan) && !plan.n, "none to have");
    cat_updates_get(&many, left, &n);
    SAYS(rows_of(many.row, many.n), "shades quiet");
    SAYS(rows_of(many.comes, many.comes_n), "shades quiet");
    CHECK(n == 1 && left[0] == cat_find("base") && many.bytes == 20, "what is left, and the size");
    CHECK(cat_get_many_add(&many, NULL) == 2, "both");
    CHECK(tick() == CAT_QUEUE_CHANGED && cat_queue_plan()->fetch == 2, "what the new version needs besides is asked about at its turn");
    cat_queue_answer(CAT_QUEUE_YES), finish();
    SAYS(row("shades")->version, "1.1");
    SAYS(row("quiet")->version, "2");
    CHECK(row("shades")->on && row("core")->on && !row("quiet")->on && row("base")->on, "each on or off as it was");
    SAYS(note_of(), "");

    three(), update("shades", "1.0", "1.1", 1);   // more is needed by its turn: asked again, and it stays an update
    lib.state = MODLIB_WORKING, cat_get_update(cat_find("shades"), &plan), cat_queue_add(&plan, 1), tick();
    page_of = "shades", page_needs = "core", lib.state = MODLIB_IDLE;
    CHECK(tick() == CAT_QUEUE_CHANGED, "asked again");
    cat_queue_answer(CAT_QUEUE_YES), finish();
    CHECK(row("core")->on && row("shades")->on, "what a mod that is on needs goes on");
    page_of = NULL;

    three(), update("shades", "1.0", "1.1", 0);   // the same for one that is off: only the downloads are asked about
    mine("core", "1", 0), mine("fan", "1", 1), clashes_with("fan", "core");
    lib.state = MODLIB_WORKING, cat_get_update(cat_find("shades"), &plan), cat_queue_add(&plan, 0), tick();
    avail("lamp", "1"), needs("core", "lamp", ""), page_of = "shades", page_needs = "core", lib.state = MODLIB_IDLE;
    CHECK(tick() == CAT_QUEUE_CHANGED && !cat_queue_plan()->off_n && cat_queue_plan()->n == cat_queue_plan()->fetch, "nothing goes on or off with it");
    cat_queue_answer(CAT_QUEUE_YES), finish();
    CHECK(!row("shades")->on && !row("core")->on && row("fan")->on, "and nothing did");
    page_of = NULL;

    three(), update("shades", "1.0", "1.1", 1);   // it came another way meanwhile
    lib.state = MODLIB_WORKING, cat_get_update(cat_find("shades"), &plan), cat_queue_add(&plan, 1), tick();
    row("shades")->flags &= ~CAT_F_UPDATE, lib.state = MODLIB_IDLE, tick();
    CHECK(!count && !sets, "nothing left to do");

    three(), update("shades", "1.0", "1.1", 1);   // it runs: the row keeps its version and needs, and what the new one needs goes on
    runs = page_of = "shades", page_needs = "core";
    cat_get_update(cat_find("shades"), &plan), cat_queue_add(&plan, 1), finish();
    SAYS(row("shades")->version, "1.0");
    CHECK(row("shades")->on && row("core")->on && row("shades")->waits, "what the version that waits needs is on");
    SAYS(note_of(), "");
    page_of = NULL;

    // a mod that needs the version that waits: it goes on, for the next start has both
    three(), update("shades", "1.0", "1.1", 1), avail("new", "1"), needs("new", "shades", ">=1.1"), runs = "shades";
    CHECK(ask("new", 1), "an update as a need");
    finish();
    SAYS(row("shades")->version, "1.0");
    CHECK(row("new")->on && row("shades")->waits, "on, with the need still waiting");
    SAYS(note_of(), "");
    runs = NULL;

    // the player went back from the library's version: Update all leaves it, its own button doesn't
    three(), update("shades", "1.0", "1.1", 1), row("shades")->kept = 1, strcpy(row("shades")->kept_version, "1.1");
    cat_updates_get(&many, left, &n);
    CHECK(!many.n && !n && cat_get_update(cat_find("shades"), &plan) && plan.n == 1 && cat_update_went_back(row("shades")), "not by Update all");
    strcpy(row("shades")->update_version, "1.2"), cat_updates_get(&many, left, &n);
    CHECK(many.n == 1 && !cat_update_went_back(row("shades")), "a newer one again");
}

// The library takes no job: the queue waits while it is busy, and says so when it isn't.
static void takes_no_job(void) {
    CatQueueStatus s;
    clear();
    avail("mod", "3"), avail("next", "1");
    ask("mod", 1), ask("next", 1);
    no_job = 2, tick();
    CHECK(cat_queue_status(&s) == CAT_QUEUE_WORKING, "busy after all: it waits");
    lib.state = MODLIB_IDLE, no_job = 1, tick();
    CHECK(cat_queue_status(&s) == CAT_QUEUE_FAILED && s.why[0], "idle: it is told, and not tried for ever");
    no_job = 0, cat_queue_answer(CAT_QUEUE_YES), tick();
    SAYS(asked, "mod");
    lib_ends(MODLIB_SET_FAILED, MODLIB_WHY_OTHER), tick(), no_job = 1, cat_queue_answer(CAT_QUEUE_YES), tick();
    CHECK(cat_queue_status(&s) == CAT_QUEUE_FAILED, "refused when tried again");
    no_job = 0, cat_queue_answer(CAT_QUEUE_NO), tick();
    SAYS(asked, "next");
}

// ---- the player's own files
static const char *other_file = "";   // the end of their names
static const char *one_file, *picked = "";   // the file whatever the id, and the version picked in it
// The files of an entry the player downloaded: "a>b" is part a, which holds b; "" the mod itself.
static int own(const char *entry, const char *const *parts, int n, int act, int turn_on) {
    memset(&plan, 0, sizeof plan);
    ModFile *files = calloc((size_t)n, sizeof *files);
    for (int i = 0; i < n; i++) {
        const int k = (int)strcspn(parts[i], ">");
        CatGetItem *it = &plan.item[plan.n++];
        snprintf(it->id, sizeof it->id, "%s%s%.*s", entry, k ? "." : "", k, parts[i]);
        snprintf(it->version, sizeof it->version, "%s", act == CAT_GET_UPDATE ? "9" : "3");
        it->act = act, plan.fetch++;
        snprintf(files[i].path, sizeof files[i].path, "downloads/%s%s", one_file ? one_file : it->id, other_file);
        snprintf(files[i].layout.top, sizeof files[i].layout.top, "%s", picked);
        snprintf(files[i].row.id, 65, "%s", it->id), snprintf(files[i].row.part, 65, "%.*s", k, parts[i]);
        if (parts[i][k]) snprintf(files[i].row.includes, sizeof files[i].row.includes, "%s", parts[i] + k + 1);
    }
    return cat_queue_add_files(&plan, turn_on, entry, "The mod", files);
}
static void own_files(void) {
    static const CatSource source = {.take = source_take, .set_on = source_set_on, .part = source_part, .set_part = source_set_part};
    g_source = &source;
    clear();   // one file
    avail("hand", "3")->flags |= CAT_F_MANUAL;
    const int tidy = tidied;
    CHECK(own("hand", (const char *const[]){""}, 1, CAT_GET_INSTALL, 1) && cat_queue_waits("hand"), "it waits");
    CHECK(own("hand", (const char *const[]){""}, 1, CAT_GET_INSTALL, 1) && count == 1, "twice: once");
    SAYS(note_of(), "The mod: that file already");
    CHECK(tick() == CAT_QUEUE_WORKING && !cat_queue_waits("hand"), "it starts");
    SAYS(asked, "hand");
    lib_ends(MODLIB_SET_DONE, 0), tick(), tick();
    CHECK(row("hand")->on && !count && tidied == tidy + 1, "here, on, and the files are let go");
    SAYS(note_of(), "");

    clear();   // parts: the one that holds the others goes on alone
    avail("kit", "3")->flags |= CAT_F_MANUAL;
    own("kit", (const char *const[]){"b", "a>b,c"}, 2, CAT_GET_INSTALL, 1), tick();
    SAYS(asked, "kit.b kit.a");
    set.state = MODLIB_SET_DONE, lib.state = MODLIB_IDLE;
    tick();
    CHECK(tick() == CAT_QUEUE_PLACED, "the rows don't show it yet");
    g_count = 0, kit(), snprintf(g_settings[0].stored, 4, "b:0"), g_settings[1].version[0] = '3';
    tick();
    CHECK(!count && parts_set[0] == 1 && !parts_set[1], "a is on, b in it");
    SAYS(note_of(), "");

    clear(), kit();   // the same, both apart, and one is refused
    snprintf(g_settings[0].stored, 4, "b:0"), snprintf(refused_id, sizeof refused_id, "b");
    own("kit", (const char *const[]){"a", "b"}, 2, CAT_GET_INSTALL, 1), tick();
    set.state = MODLIB_SET_DONE, lib.state = MODLIB_IDLE;
    tick(), tick();
    CHECK(!count && parts_set[0] == 1, "a is on");
    CHECK(strstr(note_of(), "Part B: refused") != NULL, "why b isn't");

    clear(), kit();   // installed only
    own("kit", (const char *const[]){"b"}, 1, CAT_GET_INSTALL, 0), tick();
    set.state = MODLIB_SET_DONE, lib.state = MODLIB_IDLE;
    tick(), tick();
    CHECK(!count && !parts_set[1], "it stays off");

    clear(), kit();   // an update: it waits for the new version, and turns nothing on
    own("kit", (const char *const[]){"b"}, 1, CAT_GET_UPDATE, 1), tick();
    set.state = MODLIB_SET_DONE, lib.state = MODLIB_IDLE;
    tick();
    CHECK(tick() == CAT_QUEUE_PLACED, "the old version still shows");
    snprintf(g_settings[1].version, sizeof g_settings[1].version, "9"), tick();
    CHECK(!count && !parts_set[1], "updated, as it was");

    clear(), kit();   // two parts, one file after the other: both come, before the first has started and while it runs
    snprintf(g_settings[0].stored, 4, "b:0");
    own("kit", (const char *const[]){"a"}, 1, CAT_GET_INSTALL, 1);
    CHECK(own("kit", (const char *const[]){"b"}, 1, CAT_GET_INSTALL, 0) && count == 2, "the second waits");
    tick();
    SAYS(asked, "kit.a");
    CHECK(own("kit", (const char *const[]){"b"}, 1, CAT_GET_INSTALL, 1) && count == 2 && queue[1].turn_on, "the same one again only turns on");
    SAYS(note_of(), "The mod: that file already");
    set.state = MODLIB_SET_DONE, lib.state = MODLIB_IDLE;
    tick(), tick(), tick();
    SAYS(asked, "kit.b");
    set.state = MODLIB_SET_DONE, lib.state = MODLIB_IDLE;
    tick(), tick();
    CHECK(!count && parts_set[0] == 1 && parts_set[1] == 1, "both are on");

    clear();   // two mods whose names give the same id
    avail("mod", "3")->flags |= CAT_F_MANUAL;
    own("mod", (const char *const[]){""}, 1, CAT_GET_INSTALL, 1), other_file = " 2";
    CHECK(own("mod", (const char *const[]){""}, 1, CAT_GET_INSTALL, 1) && count == 2, "another file of that id waits too");
    SAYS(note_of(), "");
    other_file = "";

    clear();   // the screen gives an unknown file an id of its own each time: the file decides
    avail("mod", "3")->flags |= CAT_F_MANUAL, avail("mod-2", "3")->flags |= CAT_F_MANUAL;
    one_file = "a.zip", picked = "Red";
    own("mod", (const char *const[]){""}, 1, CAT_GET_INSTALL, 1);
    CHECK(own("mod-2", (const char *const[]){""}, 1, CAT_GET_INSTALL, 1) && count == 1, "the same file under another id: once");
    SAYS(note_of(), "The mod: that file already");
    picked = "Blue";
    CHECK(own("mod-2", (const char *const[]){""}, 1, CAT_GET_INSTALL, 1) && count == 2, "another version out of it is another mod");
    SAYS(note_of(), "");
    one_file = NULL, picked = "";

    clear(), avail("mod", "3")->flags |= CAT_F_MANUAL;   // the library takes no job
    own("mod", (const char *const[]){""}, 1, CAT_GET_INSTALL, 1), no_job = 1, tick();
    CHECK(cat_queue_status(&st) == CAT_QUEUE_FAILED && st.why[0], "told, and not tried for ever");
    no_job = 0, cat_queue_answer(CAT_QUEUE_YES), tick();
    SAYS(asked, "mod");

    clear();   // a damaged file
    avail("hand", "3")->flags |= CAT_F_MANUAL;
    own("hand", (const char *const[]){""}, 1, CAT_GET_INSTALL, 1), tick();
    file_failed = 1, lib_ends(MODLIB_SET_FAILED, MODLIB_WHY_BAD_FILE);
    CHECK(tick() == CAT_QUEUE_FAILED && !st.fetched, "it stands still, and nothing was downloaded");
    SAYS(st.why, "file 3");
    file_failed = 0, cat_queue_answer(CAT_QUEUE_YES), tick();
    CHECK(sets == 2, "tried again with the same file");
    lib_ends(MODLIB_SET_FAILED, MODLIB_WHY_IN_USE), tick();
    SAYS(st.why, "in use");
    cat_queue_answer(CAT_QUEUE_NO);
    CHECK(!count && tick() == CAT_QUEUE_IDLE, "given up");

    own("hand", (const char *const[]){""}, 1, CAT_GET_INSTALL, 1), tick();   // canceled, with one that waits
    own("other", (const char *const[]){""}, 1, CAT_GET_INSTALL, 1), cat_queue_cancel();
    lib_ends(MODLIB_SET_STOPPED, MODLIB_WHY_STOPPED), tick();
    CHECK(!count, "canceled");
    CHECK(!cat_queue_add_files(&plan, 1, "hand", "The mod", NULL) && !count, "the file is gone");
    SAYS(note_of(), "The mod: gone");
}

// What a mod says about saves is said before it goes on. One whose word the question didn't have is installed, and stays off with it.
static void says(const char *id, int which, const char *text) {
    CatRow *r = row(id);
    r->saves_which = which, snprintf(r->saves_text, sizeof r->saves_text, "%s", text);
}
static void placed(void) { tick(), lib_ends(MODLIB_SET_DONE, 0), tick(); }   // the rows show it from here on
static void one_unknown_file(int turn_on) {
    clear(), own("mod", (const char *const[]){""}, 1, CAT_GET_INSTALL, turn_on), tick();
    set.state = MODLIB_SET_DONE, lib.state = MODLIB_IDLE, tick(), mine("mod", "3", 0);
}
static void saves_said(void) {
    one_unknown_file(1), says("mod", MOD_SAVES_EVERY, ""), tick();   // a file nobody knows
    CHECK(!count && !row("mod")->on, "installed, and off");
    SAYS(note_of(), "The mod off: every save");
    one_unknown_file(1), tick();
    CHECK(!count && row("mod")->on, "one that says nothing goes on");
    SAYS(note_of(), "");
    one_unknown_file(0), says("mod", MOD_SAVES_EVERY, ""), tick();
    CHECK(!count && !row("mod")->on, "Install only");
    SAYS(note_of(), "");
    char longest[CAT_SAVES_TEXT];
    memset(longest, 'x', sizeof longest), longest[sizeof longest - 1] = 0;
    one_unknown_file(1), says("mod", MOD_SAVES_NEW, longest), tick();
    CHECK(strlen(note_of()) == strlen("The mod off: ") + sizeof longest - 1, "the longest text is told whole");

    // one of the library, by its row
    static const struct { int page, here; const char *page_text, *here_text; int on; } cases[] = {
        {MOD_SAVES_EVERY, MOD_SAVES_EVERY, "", "", 1}, {MOD_SAVES_EVERY, MOD_SAVES_EVERY, "camps", "camps", 1},
        {MOD_SAVES_EVERY, MOD_SAVES_EVERY, "camps", "", 1}, {MOD_SAVES_EVERY, MOD_SAVES_NONE, "camps", "", 1},
        {MOD_SAVES_NONE, MOD_SAVES_EVERY, "", "", 0}, {MOD_SAVES_NEW, MOD_SAVES_EVERY, "", "", 0}, {MOD_SAVES_EVERY, MOD_SAVES_EVERY, "", "camps", 0},
    };
    for (int files = 0; files < 2; files++)
        for (int i = 0; i < (int)(sizeof cases / sizeof *cases); i++) {
            clear(), avail("hand", "3"), says("hand", cases[i].page, cases[i].page_text);
            if (files) own("hand", (const char *const[]){""}, 1, CAT_GET_INSTALL, 1);
            else ask("hand", 1);
            placed(), says("hand", cases[i].here, cases[i].here_text), tick();
            CHECK(!count && row("hand")->on == cases[i].on, "on only when the question said it");
            char want[64] = "";
            if (!cases[i].on) snprintf(want, sizeof want, "%s off: %s", files ? "The mod" : "hand", cat_saves_sentence(row("hand")));
            SAYS(note_of(), want);
        }

    clear(), mine("hand", "3", 1), own("hand", (const char *const[]){""}, 1, CAT_GET_INSTALL, 1);   // the same file again, for a mod that is on
    placed(), says("hand", MOD_SAVES_EVERY, ""), tick();
    CHECK(!count && row("hand")->on, "on as it was");
    SAYS(note_of(), "");
    clear(), avail("hand", "3"), lib.state = MODLIB_WORKING, own("hand", (const char *const[]){""}, 1, CAT_GET_INSTALL, 0);
    says("hand", MOD_SAVES_EVERY, ""), own("hand", (const char *const[]){""}, 1, CAT_GET_INSTALL, 1), note_of();
    lib.state = MODLIB_IDLE, placed(), tick();
    CHECK(row("hand")->on, "the same file picked again while it waits: that question counts");

    for (int on = 0; on < 2; on++) {   // a mod that is here is replaced: its row is still the old one's
        clear(), mine("hand", "3", on), own("hand", (const char *const[]){""}, 1, CAT_GET_INSTALL, 1);
        disk[0].id = "hand", disk[0].which = MOD_SAVES_EVERY, disk[0].text = "camps", placed(), tick();
        CHECK(!count && row("hand")->on == on, "by the new files");
        SAYS(note_of(), on ? "" : "The mod off: camps");
    }
    for (int more = 0; more < 2; more++) {   // files without a card: the question had the library's words
        clear(), avail("hand", "3"), says("hand", MOD_SAVES_EVERY, "camps"), ask("hand", 1), placed();
        disk[0].id = "hand", disk[0].which = more ? MOD_SAVES_NEW : MOD_SAVES_EVERY, disk[0].text = "tents", disk[0].no_card = 1, tick();
        CHECK(row("hand")->on == !more, "without a card only which saves counts");
        note_of();
    }
    for (int more = 0; more < 2; more++) {   // the menu language changes under way
        clear(), avail("hand", "3"), says("hand", MOD_SAVES_EVERY, "camps"), ask("hand", 1), placed();
        lang = "en", says("hand", more ? MOD_SAVES_NEW : MOD_SAVES_EVERY, "tents"), tick(), lang = "ru";
        CHECK(row("hand")->on == !more, "the same words in another language");
        note_of();
    }

    // what it needs
    three(), ask("pack", 1), placed(), says("core", MOD_SAVES_EVERY, ""), tick();
    CHECK(!row("pack")->on && !row("core")->on && !row("cam")->on, "nothing goes on");
    SAYS(note_of(), "pack off: core: every save");
    three(), says("core", MOD_SAVES_EVERY, ""), ask("pack", 1), placed(), tick();
    CHECK(row("pack")->on && row("core")->on, "the question had it");
    three(), says("cam", MOD_SAVES_EVERY, ""), ask("pack", 1), placed(), says("cam", 0, ""), says("core", MOD_SAVES_EVERY, ""), tick();
    CHECK(!row("pack")->on, "another mod's word is not this one's");
    three(), ask("pack", 1), row("core")->flags &= ~CAT_F_AVAILABLE, row("core")->on = 1, placed(), says("core", MOD_SAVES_EVERY, ""), tick();
    CHECK(row("pack")->on, "one that is on already asks nothing");
    note_of();

    // Install only first, and turned on by a later yes: that question counts
    three(), lib.state = MODLIB_WORKING, ask("pack", 0), says("pack", MOD_SAVES_EVERY, ""), ask("pack", 1);
    lib.state = MODLIB_IDLE, placed(), tick();
    CHECK(row("pack")->on, "told by the second one");
    three(), lib.state = MODLIB_WORKING, ask("pack", 1), tick();
    avail("late", "1"), says("late", MOD_SAVES_EVERY, ""), needs("cam", "late", ""), lib.state = MODLIB_IDLE;
    CHECK(tick() == CAT_QUEUE_CHANGED, "more is needed: asked again");
    cat_queue_answer(CAT_QUEUE_YES_ON), placed(), tick();
    CHECK(row("pack")->on && row("late")->on, "told by the queue's own question");
    three(), says("pack", MOD_SAVES_EVERY, ""), cat_get_plan(cat_find("pack"), &plan), cat_queue_add_setup(&plan), placed(), tick();
    CHECK(row("pack")->on, "told by a setup's");
    three(), cat_get_plan(cat_find("pack"), &plan), cat_queue_add_setup(&plan), placed(), says("pack", MOD_SAVES_EVERY, ""), tick();
    CHECK(!row("pack")->on, "not told by a setup's");
    note_of();

    for (int setup = 0; setup < 3; setup++) {   // the box of a collection or a setup doesn't name a need that is here and off
        three(), row("core")->flags &= ~CAT_F_AVAILABLE, says("core", MOD_SAVES_EVERY, ""), cat_get_plan(cat_find("pack"), &plan);
        if (setup) cat_queue_add_setup(&plan);
        else cat_queue_add_for(&plan, 1, "cams");
        if (setup == 2) row("core")->on = 1;   // it is one of the setup's
        placed(), tick();
        CHECK(!count && row("pack")->on == (setup == 2), "a need the box didn't name");
        SAYS(note_of(), setup == 2 ? "" : "pack off: core: every save");
    }

    // the update of a mod that is on goes on as it is, with what the new version needs
    three(), update("shades", "1.0", "1.1", 1), runs = page_of = "shades", page_needs = "core";
    cat_get_update(cat_find("shades"), &plan), cat_queue_add(&plan, 1), placed();
    needs("shades", "core", ""), says("shades", MOD_SAVES_EVERY, ""), says("core", MOD_SAVES_EVERY, ""), tick();
    CHECK(!count && row("shades")->on && row("core")->on, "an update of a mod that is on");
    SAYS(note_of(), "");
    runs = page_of = NULL;

    // parts: the entry's row speaks for them
    static const CatSource source = {.take = source_take, .set_on = source_set_on, .part = source_part, .set_part = source_set_part};
    g_source = &source;
    for (int told = 0; told < 2; told++) {
        clear(), avail("kit", "3");
        if (told) says("kit", MOD_SAVES_NEW, "");
        own("kit", (const char *const[]){"a", "b"}, 2, CAT_GET_INSTALL, 1), tick();
        set.state = MODLIB_SET_DONE, lib.state = MODLIB_IDLE, tick();
        g_count = 0, kit(), snprintf(g_settings[0].stored, 4, "b:0"), row("kit")->on = 0, says("kit", MOD_SAVES_NEW, ""), tick();
        CHECK(!count && parts_set[0] == told && parts_set[1] == told, "parts go on only when the question said it");
        SAYS(note_of(), told ? "" : "Part A, Part B off: new games");
    }
    for (int i = 0; i < 4; i++) {   // the entry is on, with what it says told; a says nothing, b the same, another thing, or nothing its row knows of
        clear(), kit(), snprintf(g_settings[0].stored, 4, "b:0");
        if (i < 3) says("kit", MOD_SAVES_NEW, "");
        disk[0].id = "kit.a", disk[0].text = "", disk[1].id = "kit.b", disk[1].text = "", disk[1].which = i == 0 ? MOD_SAVES_NEW : i == 1 ? MOD_SAVES_EVERY : i == 2 ? 0 : MOD_SAVES_NEW;
        own("kit", (const char *const[]){"b", "a"}, 2, CAT_GET_INSTALL, 1), tick();
        set.state = MODLIB_SET_DONE, lib.state = MODLIB_IDLE, tick(), tick();
        CHECK(!count && parts_set[0] == 1 && parts_set[1] == (i == 0 || i == 2), "each part by its own word");
        SAYS(note_of(), i == 1 ? "Part B off: every save" : i == 3 ? "Part B off: new games" : "");
    }
    for (int news = 0; news < 2; news++) {   // a mod needs a part of an entry that is on, and the install brought that part anew
        clear(), avail("pack", "1"), kit(), needs("pack", "kit.b", ""), find_parts(), ask("pack", 1), tick();
        for (int i = 0; i < queue[0].plan.n; i++)
            if (!strcmp(queue[0].plan.item[i].id, "kit.b")) queue[0].plan.item[i].act = CAT_GET_UPDATE;
        disk[0].id = "kit.b", disk[0].which = news ? MOD_SAVES_EVERY : 0, disk[0].text = "camps";
        lib_ends(MODLIB_SET_DONE, 0), find_parts(), tick(), tick();
        CHECK(!count && row("pack")->on == !news && parts_set[1] == !news, "a needed part by its new files");
        if (news) CHECK(strstr(note_of(), "camps") != NULL, "with its sentence");
    }
    clear(), kit(), says("kit", MOD_SAVES_NEW, ""), snprintf(g_settings[1].stored, 4, "b:1");   // a part that is on, placed again
    disk[0].id = "kit.b", disk[0].which = MOD_SAVES_EVERY, disk[0].text = "camps";
    own("kit", (const char *const[]){"b"}, 1, CAT_GET_INSTALL, 1), tick();
    set.state = MODLIB_SET_DONE, lib.state = MODLIB_IDLE, tick(), tick();
    CHECK(!count, "done");
    SAYS(note_of(), "");
    clear(), kit(), says("kit", MOD_SAVES_EVERY, "");   // another part, updated
    own("kit", (const char *const[]){"a"}, 1, CAT_GET_UPDATE, 1), tick();
    set.state = MODLIB_SET_DONE, lib.state = MODLIB_IDLE, tick();
    snprintf(g_settings[0].version, sizeof g_settings[0].version, "9"), says("kit", MOD_SAVES_NEW, ""), tick();
    CHECK(!count && row("kit")->on && !parts_set[0], "an updated part stays as it was");
    SAYS(note_of(), "");
    g_source = NULL;
}

int main(void) {
    if (!rows_room()) return 2;
    plans();
    queued();
    fails();
    others_jobs();
    changes();
    one_part();
    for_a_collection();
    collection_of_queued();
    deep_needs();
    for_a_setup();
    setup_ends();
    updates();
    takes_no_job();
    own_files();
    saves_said();
    if (!failed) puts("ok");
    return failed;
}
