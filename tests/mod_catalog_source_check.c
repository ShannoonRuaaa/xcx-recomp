// The list of mods as the game builds it (runtime/mod_catalog_source.c) over made-up mod folders, for
// tests/mod_catalog_card_test.py. Built with the real card reader, store, query, dump, settings pages (mod_page.c,
// mod_data_pages.c, mod_settings.c) and platform layer; the mod library, the data mods' lists and the menu texts are stubs fed
// by the test:
//
//   mod_catalog_source_check <mods folder> <settings folder> <lang> [command ...]
//
// <mods folder>/lib.tsv holds the library's rows, one per line, tab separated:
//   id kind enabled builtin over_limit group name author version description description_zh_hans
//   [group_name source part includes homepage library part_names]   (library: letters, L in the library's index, U an
//   update there, M listed but not installed from here (manual), W a newer version on its own page, S<bytes> its download's
//   size, H<version> the installed copy's version, last)
// Commands, in order:
//   lua:<id>:<status>:<diagnostic>   publish a Lua mod's view (status: the MOD_* number) before the first look
//   unmet:<id>:<why>                 romfs_mods_unmet says the mod is left out
//   unmet-is:<n>                     with this answer (ROMFS_MOD_..., 1 when not said)
//   rules-off:<id>                   the mod's rules were left out
//   nohooks                          a game build without the 2.0.0 hooks (rt_target_lines_available: 0)
//   offline                          before the first look: the library's list can't be read, only what is installed is there
//   list                             it arrives: wait for the set
//   late:<ms>                        with offline: it arrives this long after the first look, the library loading until then
//   nomem:<n>                        the n-th large allocation from here on fails (1 the first)
//   install                          cat_source_install alone, then "rows <count>": once there are some (30 s at most), or
//                                    after asking for 500 ms when it said there is no memory
//   idle:<ms>                        nobody asks for so long: "idle waits=<timed waits of the list's thread in it, after the
//                                    first 3.5 s>"; then a change, which the next asking has to show
//   dump                             cat_dump_start, as the boot calls it, and its log lines; the first command, alone.
//                                    "dump off" when it didn't start the list (XCX_CATALOG_DUMP is not set)
//   rows                             every row and setting, a line each
//   switch:<id>:<0|1>                the library turns the mod on or off (as the Mods tab does); waits for the next set
//   set:<id>:<0|1>                   cat_set_on: "set <result>", then the rows with it when it was taken
//   full:<id>, stuck:<id>, on        turning the mod on, or off, is refused from here on; "on <ids>", what the library has on
//   install:<id>                     the library installs a listed mod, off (as the Mods tab does); waits for the set
//   update:<id>:<version>            the library replaced the mod's folder: its library.ini and version, on / off as it was
//   show, quit                       the catalog's window opens (cat_showing); the game closes (cat_at_quit)
//   page:<id>                        the player knows the mod, as the window says of one they switch (cat_row_seen): "page <1 the rows changed>"
//   saved:<id>                       waits until the record of known mods on the disk has the mod: "saved <0|1>"
//   pageset:<id>:<field>:<n>         mod_data_page_set, then how the rows follow: "pageset <set> soon=<within 2 s>"
//   search:<text>                    "search <ids of cat_query's rows>" and "settings <keys>"
//   has:<text>:<query>               "has <0|1>" (cat_text_has)
//   @<file>                          the commands in a UTF-8 file, one per line (Windows' argv is not UTF-8)
// The environment's OURS=<ids, spaces between> are the marked mods (builtin_mods_moved), OURS_MISSING how many
// have no folder.
#include "../runtime/mod_catalog_source.h"
#include "../runtime/mod_fetch.h"
#include "../runtime/mod_data_pages.h"
#include "../runtime/mod_ids.h"
#include "../runtime/mod_library.h"
#include "../runtime/mod_state.h"
#include "../runtime/mod_settings.h"
#include "../runtime/platform/platform.h"
#include "../runtime/romfs_mods.h"
#include "../runtime/test_hooks.h"
#include "../runtime/ui_text.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static PlatMutex out_lock = PLAT_MUTEX_INIT;
static int dump_seen, no_memory, log_lines;   // under out_lock: the dump's first line came, "out of memory" was said, lines so far
void rt_log(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    plat_mutex_lock(&out_lock);
    printf("log ");
    vprintf(fmt, a);
    printf("\n");
    fflush(stdout);
    log_lines++;
    if (!strncmp(fmt, "catalog dump:", 13)) dump_seen = 1;
    if (strstr(fmt, "out of memory")) no_memory = 1;
    plat_mutex_unlock(&out_lock);
    va_end(a);
}
void rt_fatal(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vfprintf(stderr, fmt, a);
    va_end(a);
    exit(2);
}
void rt_mods_shutdown(void) {}

// ---- stubs
static char mods[1024], lang[16] = "en";
static char settings_dir[1024];
static ModLibView lib;
static int offline;
static uint64_t late_ms, first_look_ms;   // late:<ms>
static PlatMutex lib_lock = PLAT_MUTEX_INIT;
static char unmet_id[65], unmet_why[ROMFS_MOD_WHY];
static void field(char **p, char *out, size_t cap) {
    char *tab = strchr(*p, '\t');
    size_t n = tab ? (size_t)(tab - *p) : strcspn(*p, "\r\n");
    snprintf(out, cap, "%.*s", (int)n, *p);
    *p += n + (tab ? 1 : 0);
    for (char *e = strstr(out, "\\n"); e; e = strstr(e, "\\n")) {   // "\n" in the file: a line break
        *e = '\n';
        memmove(e + 1, e + 2, strlen(e + 2) + 1);
    }
}
static void read_lib(void) {
    char path[1200];
    snprintf(path, sizeof path, "%s/lib.tsv", mods);
    uint64_t n = 0;
    char *text = (char *)plat_file_read(path, &n);
    for (char *line = text; line && *line && lib.count < MODLIB_ROWS;) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        ModLibRow *r = &lib.rows[lib.count++];
        char num[8];
        char *p = line;
        field(&p, r->id, sizeof r->id);
        field(&p, r->kind, sizeof r->kind);
        field(&p, num, sizeof num), r->enabled = atoi(num);
        field(&p, num, sizeof num), r->builtin = atoi(num);
        field(&p, num, sizeof num), r->over_limit = atoi(num);
        field(&p, r->group, sizeof r->group);
        field(&p, r->name, sizeof r->name);
        field(&p, r->author, sizeof r->author);
        field(&p, r->version, sizeof r->version);
        field(&p, r->description, sizeof r->description);
        field(&p, r->description_zh_hans, sizeof r->description_zh_hans);
        field(&p, r->group_name, sizeof r->group_name);
        field(&p, r->source, sizeof r->source);
        field(&p, r->part, sizeof r->part);
        field(&p, r->includes, sizeof r->includes);
        field(&p, r->homepage, sizeof r->homepage);
        char libf[32];
        field(&p, libf, sizeof libf);
        r->in_library = strchr(libf, 'L') != NULL;
        r->update = strchr(libf, 'U') != NULL;
        r->page_update = strchr(libf, 'W') != NULL;
        r->manual = strchr(libf, 'M') != NULL;
        if (strchr(libf, 'S')) r->size = strtoull(strchr(libf, 'S') + 1, NULL, 10);
        field(&p, r->part_names, sizeof r->part_names);
        r->installed = strcmp(r->kind, "-") != 0;   // kind "-": in the library, not installed
        if (!r->installed && r->in_library) snprintf(r->kind, sizeof r->kind, "romfs");
        if (r->installed) memcpy(r->have_version, r->version, sizeof r->have_version);   // the one version column: the installed copy's too
        if (strchr(libf, 'H')) snprintf(r->have_version, sizeof r->have_version, "%s", strchr(libf, 'H') + 1);   // H<version>: the installed copy's own, last
        snprintf(path, sizeof path, "%s/%s.unmet", mods, r->id);   // what this game lacks for it
        char *lacks = (char *)plat_file_read(path, &n);
        if (lacks) snprintf(r->unmet, sizeof r->unmet, "%s", lacks);
        free(lacks);
        line = nl ? nl + 1 : NULL;
    }
    free(text);
    for (int i = 0; i < lib.count; i++) lib.index_ok |= lib.rows[i].in_library;
    lib.generation = 1;
}
static void arrive_locked(void) {
    if (!first_look_ms) first_look_ms = plat_now_ms();
    if (offline && late_ms && plat_now_ms() - first_look_ms >= late_ms) offline = 0, lib.generation++;
}
void modlib_status(ModLibStatus *s) {
    memset(s, 0, sizeof *s);
    plat_mutex_lock(&lib_lock);
    arrive_locked();
    s->state = offline && late_ms ? MODLIB_LOADING : MODLIB_IDLE;
    s->index_ok = !offline;
    s->generation = lib.generation;
    plat_mutex_unlock(&lib_lock);
}
// The linker sends the other files' calls here (--wrap).
static int nomem, large;
void *__real_calloc(size_t n, size_t size);
void *__wrap_calloc(size_t n, size_t size) {
    if (n * size >= 1 << 20 && nomem && ++large == nomem) return NULL;
    return __real_calloc(n, size);
}
static int timed_waits;
int __real_plat_cond_wait_ns(PlatCond *c, PlatMutex *m, uint64_t ns);
int __wrap_plat_cond_wait_ns(PlatCond *c, PlatMutex *m, uint64_t ns) {
    __atomic_add_fetch(&timed_waits, 1, __ATOMIC_RELAXED);
    return __real_plat_cond_wait_ns(c, m, ns);
}
void modlib_snapshot(ModLibView *v) {
    plat_mutex_lock(&lib_lock);
    arrive_locked();
    *v = lib;
    v->state = offline && late_ms ? MODLIB_LOADING : MODLIB_IDLE;
    if (offline) {
        v->count = v->index_ok = 0;
        for (int i = 0; i < lib.count; i++)
            if (lib.rows[i].installed) v->rows[v->count++] = lib.rows[i];
    }
    plat_mutex_unlock(&lib_lock);
}
const char *mod_fetch_ex(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx, FetchJob *job) {
    (void)url, (void)path, (void)max, (void)progress, (void)ctx;
    return "offline";
}
int modlib_requires(const char *id, char out[MODLIB_REQUIRES_CAP]) {   // <id>.requires in the mods folder
    char path[1200];
    snprintf(path, sizeof path, "%s/%s.requires", mods, id);
    uint64_t n = 0;
    char *text = (char *)plat_file_read(path, &n);
    snprintf(out, MODLIB_REQUIRES_CAP, "%s", text ? text : "");
    free(text);
    return out[0] != 0;
}
int modlib_page(const char *id, char *out, size_t cap) {   // <id>.page in the mods folder
    char path[1200];
    snprintf(path, sizeof path, "%s/%s.page", mods, id);
    uint64_t n = 0;
    char *text = (char *)plat_file_read(path, &n);
    snprintf(out, cap, "%s", text ? text : "");
    free(text);
    return out[0] != 0;
}
static int set_enabled(const char *id, int on) {
    int found = 0;
    plat_mutex_lock(&lib_lock);
    for (int i = 0; i < lib.count; i++)
        if (!strcmp(lib.rows[i].id, id)) lib.rows[i].enabled = on, found = 1;
    lib.generation++;
    plat_mutex_unlock(&lib_lock);
    return found;
}
static char full_at[65], stuck[65];   // full:<id>, stuck:<id>: this one can't be turned on, or off
int modlib_set_enabled(const char *id, int on) { return strcmp(id, on ? full_at : stuck) && set_enabled(id, on); }
int romfs_mods_priority(char (*ids)[65], int cap) {
    int n = 0;
    plat_mutex_lock(&lib_lock);
    for (int i = 0; i < lib.count && n < cap; i++)
        if (!strcmp(lib.rows[i].kind, "romfs") && lib.rows[i].enabled) snprintf(ids[n++], 65, "%s", lib.rows[i].id);
    plat_mutex_unlock(&lib_lock);
    return n;
}
// runtime/mod_state.c's: "globe" is a feature that is off here, "row-keys" is on, this game has no WebAssembly and no answers
int mod_capability_state(const char *name) {
    return !strcmp(name, "globe") ? MOD_CAP_OFF : !strcmp(name, "row-keys") ? MOD_CAP_ON : !strcmp(name, "wasm-mods") || !strncmp(name, "answer-", 7) ? MOD_CAP_LACKS : MOD_CAP_UNKNOWN;
}
static int unmet_is = 1;
int romfs_mods_unmet(const char *id, char *why, size_t cap) {
    if (strcmp(id, unmet_id)) return 0;
    snprintf(why, cap, "%s", unmet_why);
    return unmet_is;
}
uint32_t romfs_mods_generation(void) { return 1; }
// rules-off:<id>: the mod's rules were left out (mod_rules.c)
static char rules_off[65];
int mod_status_rules_off(const char *id, char *out, size_t cap) {
    if (!rules_off[0] || strcmp(id, rules_off)) return 0;
    snprintf(out, cap, "Its rules are off");
    return 1;
}
const char *mod_whole_game_version(void) { return "2.0.0"; }
const char *romfs_mods_dir(void) { return mods; }
static int no_hooks;
// No built-in mod bytes here (runtime/builtin_mods.c): a built-in row's card is its folder's mod.json.
int builtin_mods_file(const char *id, const char *path, const unsigned char **data, size_t *size) {
    (void)id; (void)path; (void)data; (void)size;
    return 0;
}
int builtin_mods_game_files(const char *id) { return !strcmp(id, "classic"); }   // classic-ui: a feature's switch only
int builtin_mods_moved(const char *id) {
    char all[400], one[80];
    snprintf(all, sizeof all, " %s ", getenv("OURS") ? getenv("OURS") : "");
    snprintf(one, sizeof one, " %s ", id);
    return strstr(all, one) != NULL;
}
int builtin_mods_missing(void) { return getenv("OURS_MISSING") ? atoi(getenv("OURS_MISSING")) : 0; }
int rt_target_lines_available(void) { return !no_hooks; }
#ifndef XCX_NO_TEST_HOOKS
int g_test_hooks = 1;
#endif
int test_key_set(const char *name) { return getenv(name) != NULL; }
void cat_dump_start(void);
const char *menu_lang(void) { return lang; }
const char *menu_text(UiTextId id) {
    int fr = !strcmp(lang, "fr");
    switch (id) {
    case UI_MENU_TARGET_LINES: return fr ? "Lignes de visée" : "Target Lines";
    case UI_MENU_NEEDS_GAME_200: return "Needs game version 2.0.0.";
    case UI_MENU_ON: return fr ? "Activé" : "On";
    case UI_MENU_OFF: return fr ? "Désactivé" : "Off";
    case UI_MODS_NEEDS: return "On, not loaded: needs %s";
    case UI_MODS_BUILDING: return "being made ready";
    case UI_MODS_READY: return "from the next start";
    case UI_MODS_UNBUILT: return "On, not loaded. %s";
    case UI_MODS_STATE_LUA_LIMIT: return "On, but not running: only 64 script mods run at once";
    // what mods need of each other, as runtime/ui_text.c has it in English
    case UI_CAT_NEED_MISSING: return "Needs %s: not installed";
    case UI_CAT_NEED_HAS: return "Needs %s: has %s";
    case UI_CAT_NEED_BAD_RANGE: return "Needs %s: unreadable version range";
    case UI_CAT_NEED_OFF: return "Needs %s: turned off";
    case UI_CAT_NEED_CANT_RUN: return "Needs %s, which can't run";
    case UI_CAT_CONFLICT: return "Conflicts with %s";
    // ranges in words
    case UI_CAT_VERSION_GE: return "%s or later";
    case UI_CAT_VERSION_GT: return "newer than %s";
    case UI_CAT_VERSION_LE: return "%s or earlier";
    case UI_CAT_VERSION_LT: return "before %s";
    case UI_CAT_VERSION_FROM_BEFORE: return "%s or later, before %s";
    case UI_CAT_VERSION_FROM_TO: return "%s to %s";
    case UI_CAT_VERSION_SERIES: return "any %s";
    case UI_CAT_LIBRARY_NEWER: return "It needs a newer version.";
    case UI_CAT_LIBRARY_INCLUDES: return "Includes: %s.";
    case UI_CAT_LIBRARY_GROUP_TAG: return "%d parts, each turned on or off by itself.";
    case UI_CAT_LIBRARY_GROUP_TAG_ONE: return "%d part, turned on or off by itself.";
    case UI_CAT_LIBRARY_PART_DESC: return fr ? "Une partie de %s." : "One part of %s.";
    case UI_CAT_LIBRARY_SRC_BUILTIN: return "Included";
    case UI_CAT_LIBRARY_SRC_NEXUS: return "Nexus Mods";
    case UI_CAT_LIBRARY_SRC_GAMEBANANA: return "GameBanana";
    case UI_CAT_LIBRARY_SRC_IMPORTED: return "Imported";
    case UI_CAT_LIBRARY_LIBRARY: return "Mod library";
    default: return "?";
    }
}

const char *ui_text_in(const char *code, UiTextId id) {
    (void)code;   // English
    if (id == UI_MENU_TARGET_LINES) return "Target Lines";
    if (id == UI_CAT_LIBRARY_PART_DESC) return "One part of %s.";
    return id == UI_MENU_ON ? "On" : id == UI_MENU_OFF ? "Off" : menu_text(id);
}

// ---- output
static void list(char *out, size_t cap, const char (*items)[CAT_PATH], int n) {
    out[0] = 0;
    for (int i = 0; i < n; i++) snprintf(out + strlen(out), cap - strlen(out), "%s%s", i ? "," : "", items[i]);
}
static const char *dep_list(const CatDep *d, int n) {
    static char out[1200];
    out[0] = 0;
    for (int i = 0; i < n; i++)
        snprintf(out + strlen(out), sizeof out - strlen(out), "%s%s(%s)%s=%d", i ? "," : "", d[i].id, d[i].range,
                 d[i].name, d[i].state);
    return out;
}
static void print_rows(void) {
    plat_mutex_lock(&out_lock);
    for (int i = 0; i < cat_count(); i++) {
        const CatRow *r = cat_row(i);
        char tags[400] = "", shots[900], points[1200] = "", flags[24] = "";
        for (int t = 0; t < r->tag_count; t++) snprintf(tags + strlen(tags), sizeof tags - strlen(tags), "%s%s", t ? "," : "", r->tags[t]);
        list(shots, sizeof shots, r->shots, r->shot_count);
        for (int p = 0; p < r->point_count; p++) snprintf(points + strlen(points), sizeof points - strlen(points), "%s%s", p ? ";" : "", r->points[p]);
        static const char letters[] = "BLNSUD?PTRAGVM";   // ... REMOVABLE, AVAILABLE, PARTS, UPDATE, MANUAL
        for (int b = 0; b < 14; b++)
            if (r->flags & 1u << b) snprintf(flags + strlen(flags), sizeof flags - strlen(flags), "%c", letters[b]);
        if (r->flags & CAT_F_UPDATE_PAGE) strcat(flags, "W");
        if (r->flags & CAT_F_UPDATED) strcat(flags, "Y");
        char cats[200] = "";   // every category the row lists, primary first
        CatCategory cl[CAT_CATEGORY_COUNT];
        for (int c = 0, nc = cat_row_categories(r, cl); c < nc; c++)
            snprintf(cats + strlen(cats), sizeof cats - strlen(cats), "%s%s", c ? "," : "", cat_category_id(cl[c]));
        printf("row %s|%s|%s|%s|%s|%s|cat=%s|cats=%s|tags=%s|cover=%s|icon=%s|shots=%s|hue=%d|motif=%d|docs=%s|source=%s|support=%s|"
               "maker=%d|flags=%s|scope=%d|coop=%d|applies=%d|on=%d|health=%d:%s|needs=%s|",
               r->id, r->name, r->author, r->version, r->tagline, r->tagline_en, cat_category_id(r->category), cats, tags,
               r->cover, r->icon, shots, r->hue, r->motif, r->link_docs, r->link_source, r->link_support, r->maker, flags, r->scope,
               r->coop, r->applies, r->on, r->health, r->health_why, dep_list(r->needs, r->need_count));
        printf("conflicts=%s|rank=%d|settings=%d|parts=%d|added=%d|points=%s|src=%d|home=%s|size=%llu|unmet=%s|making=%d|fyi=%s\n",
               dep_list(r->conflicts, r->conflict_count), r->load_rank, r->setting_count, r->parts, r->added > 0, points,
               r->source, r->homepage, (unsigned long long)r->size, r->unmet, r->making, r->fyi);
    }
    for (int i = 0; i < cat_setting_count(); i++) {
        const CatSetting *c = cat_setting(i);
        char desc[CAT_DESC * 2];   // one line: a description's line breaks written as backslash n
        size_t dn = 0;
        for (const char *d = c->desc; *d && dn + 3 < sizeof desc; d++)
            if (*d == '\n') desc[dn++] = '\\', desc[dn++] = 'n';
            else desc[dn++] = *d;
        desc[dn] = 0;
        printf("set %s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s%s%s%s\n", cat_row(c->row)->id, c->key, c->label, desc, c->aliases,
               c->value, c->label_en, c->desc_en, c->aliases_en, c->stored, c->def, *c->held_by ? "|" : "",
               *c->held_by ? "held:" : "", c->held_by);
    }
    fflush(stdout);
    plat_mutex_unlock(&out_lock);
}

// Calls cat_refresh as the menu does each frame until a set newer than gen arrives (5 s at most).
static int next_set(uint64_t gen) {
    for (int i = 0; i < 250; i++) {
        cat_refresh();
        if (cat_generation() != gen) return 1;
        plat_sleep_ms(20);
    }
    printf("timeout\n");
    return 0;
}

// After several changes in a row: the worker may publish a set between them, so wait until no new set comes for 300 ms.
static void settle(void) {
    for (int i = 0, quiet = 0; i < 250 && quiet < 15; i++) {
        const uint64_t g = cat_generation();
        plat_sleep_ms(20);
        cat_refresh();
        quiet = cat_generation() == g ? quiet + 1 : 0;
    }
}

// One command; 0 done, 1 failed (a timeout), 2 not understood.
static int installed;
static int run_one(char *a) {
    if (!strncmp(a, "lua:", 4)) {
        ModView v;
        memset(&v, 0, sizeof v);
        char *id = a + 4, *st = strchr(id, ':'), *diag = st ? strchr(st + 1, ':') : NULL;
        if (!st || !diag) return 2;
        *st = *diag = 0;
        snprintf(v.id, sizeof v.id, "%s", id);
        snprintf(v.name, sizeof v.name, "%s", id);
        v.status = atoi(st + 1);
        snprintf(v.diagnostic, sizeof v.diagnostic, "%s", diag + 1);
        mod_ui_publish(&v);
        return 0;
    }
    if (!strncmp(a, "rules-off:", 10)) {
        snprintf(rules_off, sizeof rules_off, "%s", a + 10);
        return 0;
    }
    if (!strncmp(a, "unmet-is:", 9)) {   // from now on, with a new set
        unmet_is = atoi(a + 9);
        return 0;
    }
    if (!strncmp(a, "unmet:", 6)) {
        char *c = strchr(a + 6, ':');
        if (!c) return 2;
        *c = 0;
        snprintf(unmet_id, sizeof unmet_id, "%s", a + 6);
        snprintf(unmet_why, sizeof unmet_why, "%s", c + 1);
        return 0;
    }
    if (!strcmp(a, "nohooks")) {
        no_hooks = 1;
        return 0;
    }
    if (!strcmp(a, "offline")) {
        offline = 1;
        return 0;
    }
    if (!strncmp(a, "late:", 5)) {
        late_ms = strtoull(a + 5, NULL, 10);
        return 0;
    }
    if (!strncmp(a, "nomem:", 6)) {
        nomem = atoi(a + 6);
        return 0;
    }
    if (!strcmp(a, "install")) {
        cat_source_install();
        for (int i = 0; i < (no_memory ? 25 : 1500) && !cat_count(); i++) cat_refresh(), plat_sleep_ms(20);
        printf("rows %d\n", cat_count());
        return 0;
    }
    if (a[0] == '@') {   // commands from a file
        uint64_t n = 0;
        char *text = (char *)plat_file_read(a + 1, &n);
        int r = text ? 0 : 2;
        for (char *line = text; !r && line && *line;) {
            char *nl = strchr(line, '\n');
            if (nl) *nl = 0;
            if (*line) r = run_one(line);
            line = nl ? nl + 1 : NULL;
        }
        free(text);
        return r;
    }
    if (!strcmp(a, "dump")) {
        cat_dump_start();
        if (!getenv("XCX_CATALOG_DUMP")) {   // nobody asked: no source, so asking for rows brings none
            const uint64_t gen = cat_generation();
            for (int i = 0; i < 30; i++) cat_refresh(), plat_sleep_ms(20);
            printf("dump %s\n", cat_generation() == gen && !log_lines ? "off" : "on");
            return 0;
        }
        for (int i = 0, quiet = 0, last = -1; i < 1500 && quiet < 15; i++) {   // until its last line is 300 ms old
            plat_sleep_ms(20);
            plat_mutex_lock(&out_lock);
            quiet = dump_seen && log_lines == last ? quiet + 1 : 0;
            last = log_lines;
            plat_mutex_unlock(&out_lock);
        }
        return 0;
    }
    if (!installed) {   // the first command that looks at rows starts the source
        cat_source_install();
        installed = 1;
        if (!next_set(cat_generation())) return 1;
    }
    if (!strcmp(a, "rows")) {
        print_rows();
    } else if (!strncmp(a, "switch:", 7)) {
        char *c = strchr(a + 7, ':');
        if (!c) return 2;
        *c = 0;
        const uint64_t gen = cat_generation();
        if (!set_enabled(a + 7, atoi(c + 1)) || !next_set(gen)) return 1;
        settle();
    } else if (!strncmp(a, "set:", 4)) {
        char *c = strchr(a + 4, ':');
        if (!c) return 2;
        *c = 0;
        const uint64_t gen = cat_generation();
        const int r = cat_set_on(cat_find(a + 4), atoi(c + 1));
        printf("set %d\n", r);
        if (!r && !next_set(gen)) return 1;
        settle();
    } else if (!strncmp(a, "full:", 5)) {
        snprintf(full_at, sizeof full_at, "%s", a + 5);
    } else if (!strncmp(a, "stuck:", 6)) {
        snprintf(stuck, sizeof stuck, "%s", a + 6);
    } else if (!strcmp(a, "on")) {
        plat_mutex_lock(&lib_lock);
        printf("on");
        for (int i = 0; i < lib.count; i++)
            if (lib.rows[i].enabled) printf(" %s", lib.rows[i].id);
        printf("\n");
        plat_mutex_unlock(&lib_lock);
    } else if (!strncmp(a, "install:", 8)) {
        const uint64_t gen = cat_generation();
        plat_mutex_lock(&lib_lock);
        for (int i = 0; i < lib.count; i++) {
            ModLibRow *r = &lib.rows[i];
            if (!strcmp(r->id, a + 8)) r->installed = 1, memcpy(r->have_version, r->version, sizeof r->have_version);
        }
        lib.generation++;
        plat_mutex_unlock(&lib_lock);
        if (!next_set(gen)) return 1;
        settle();
    } else if (!strncmp(a, "update:", 7)) {
        char *c = strchr(a + 7, ':'), path[1200], text[80];
        if (!c) return 2;
        *c = 0;
        snprintf(path, sizeof path, "%s/%s/library.ini", mods, a + 7);
        const int len = snprintf(text, sizeof text, "version=%s\n", c + 1);
        if (!plat_file_write(path, text, (size_t)len)) return 1;
        const uint64_t gen = cat_generation();
        plat_mutex_lock(&lib_lock);
        for (int i = 0; i < lib.count; i++)
            if (!strcmp(lib.rows[i].id, a + 7)) snprintf(lib.rows[i].have_version, sizeof lib.rows[i].have_version, "%s", c + 1);
        lib.generation++;
        plat_mutex_unlock(&lib_lock);
        if (!next_set(gen)) return 1;
        settle();
    } else if (!strncmp(a, "page:", 5)) {
        const uint64_t gen = cat_generation();
        cat_row_seen(cat_find(a + 5));
        printf("page %d\n", cat_generation() != gen);
    } else if (!strncmp(a, "saved:", 6)) {
        char path[1200], line[80];
        snprintf(path, sizeof path, "%s/mod-catalog-seen.txt", settings_dir);
        snprintf(line, sizeof line, "\n%s\t", a + 6);
        int there = 0;
        for (int i = 0; i < 250 && !there; i++) {
            uint64_t n = 0;
            char *text = (char *)plat_file_read(path, &n);
            there = text && strstr(text, line);   // plat_file_read ends it with a 0
            free(text);
            if (!there) plat_sleep_ms(20);
        }
        printf("saved %d\n", there);
    } else if (!strcmp(a, "show")) {
        cat_showing();
    } else if (!strcmp(a, "quit")) {
        cat_at_quit();
    } else if (!strncmp(a, "pageset:", 8)) {
        char *c = strchr(a + 8, ':'), *d = c ? strchr(c + 1, ':') : NULL;
        if (!d) return 2;
        *c = *d = 0;
        if (!next_set(cat_generation())) return 1;   // start right after a regular refresh, 3 s before the next one
        const uint64_t from = plat_now_ms();
        const int ok = mod_data_page_set(a + 8, c + 1, atoi(d + 1), 1);
        if (!next_set(cat_generation())) return 1;
        printf("pageset %d soon=%d\n", ok, plat_now_ms() - from < 2000);
    } else if (!strncmp(a, "idle:", 5)) {
        const uint64_t gen = cat_generation(), ms = strtoull(a + 5, NULL, 10);
        plat_sleep_ms(3500);
        const int before = __atomic_load_n(&timed_waits, __ATOMIC_RELAXED);
        plat_sleep_ms(ms > 3500 ? ms - 3500 : 0);
        printf("idle waits=%d\n", __atomic_load_n(&timed_waits, __ATOMIC_RELAXED) - before);
        if (!set_enabled(lib.rows[0].id, !lib.rows[0].enabled) || !next_set(gen)) return 1;
        settle();
    } else if (!strcmp(a, "list")) {
        const uint64_t gen = cat_generation();
        plat_mutex_lock(&lib_lock);
        offline = 0, lib.generation++;
        plat_mutex_unlock(&lib_lock);
        if (!next_set(gen)) return 1;
        settle();
    } else if (!strncmp(a, "search:", 7)) {
        CatFilter f;
        memset(&f, 0, sizeof f);
        f.category = -1;
        snprintf(f.query, sizeof f.query, "%s", a + 7);
        int rows[CAT_MODS_MAX], n = cat_query(&f, CAT_SORT_NAME, rows, CAT_MODS_MAX), keys[64];
        printf("search");
        for (int k = 0; k < n; k++) printf(" %s", cat_row(rows[k])->id);
        int m = cat_search_settings(a + 7, keys, 64);
        printf("\nsettings");
        for (int k = 0; k < m && k < 64; k++) printf(" %s", cat_setting(keys[k])->key);
        printf("\n");
    } else if (!strncmp(a, "has:", 4)) {
        char *c = strchr(a + 4, ':');
        if (!c) return 2;
        *c = 0;
        printf("has %d\n", cat_text_has(a + 4, c + 1));
    } else return 2;
    fflush(stdout);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    snprintf(mods, sizeof mods, "%s", argv[1]);
    snprintf(lang, sizeof lang, "%s", argv[3]);
    mod_data_pages_root(mods);
    snprintf(settings_dir, sizeof settings_dir, "%s", argv[2]);
    mod_settings_directory(argv[2]);
    char seen[1100];   // the record of known mods, in the test's folder instead of beside the program
    snprintf(seen, sizeof seen, "%s/mod-catalog-seen.txt", argv[2]);
    cat_source_seen_file(seen);
    read_lib();
    for (int i = 4; i < argc; i++) {
        int r = run_one(argv[i]);
        if (r) {
            printf("command failed (%d): %s\n", r, argv[i]);
            return r;
        }
    }
    fflush(stdout);
    return 0;
}
