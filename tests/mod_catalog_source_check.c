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
//   update there, M listed but not installed from here (manual), W a newer version on its own page, O its files are on its own page, S<bytes> its download's
//   size, Q version 9 takes its place at the next start, B version 8, the one before, does, K version 8 is kept,
//   H<version> the installed copy's version, last)
// Commands, in order:
//   lua:<id>:<status>:<diagnostic>   publish a Lua mod's view (status: the MOD_* number, with an a before it: a part of it is read at start) before the first look
//   unmet:<id>:<why>                 romfs_mods_unmet says the mod is left out
//   unmet-is:<n>                     with this answer (ROMFS_MOD_..., 1 when not said)
//   parts:<n>                        the mod of unmet has files the game makes, n of 7 parts done (7: they are there); :next after it: turned on now,
//                                    it comes in with the next start
//   tag:<id>:<flags>:<text>          bdat_merge_mod_tag's verdict
//   lap:<lo>:<hi>:<key>:<table hex>:<name>:<same>:<differ>:<fhi hex>:<flo hex>[:<column hex>]
//                                    an overlap of the merges (bdat_merge_overlaps), its names the ids; again for the
//                                    same pair, key and table replaces it (a mod's values changed)
//   clashes:<id>                     "clash <other>|<setting>|<wins>|<acked>|<differ>|<winner>" per clash of the row
//   ack:<id>:<n>:<0|1>               acknowledge (1) or undo (0) clash n of the row: "ack <written>", then a new set
//   acks                             "acks <the file's lines, ; between>"
//   next:<0 same|1 checking|2 made ahead>   what romfs_mods_next says, and a new set
//   ahead                            the overlaps so far are of the merge made ahead, not this run's
//   unknown:<id>                     nothing can say yet what the next start's tables make of it (romfs_mods_next_unknown)
//   in-play                          whether the tables of the next start are asked for with the menu closed, and open
//   rules-off:<id>                   the mod's rules were left out
//   nohooks                          a game build without the 2.0.0 hooks (rt_target_lines_available: 0)
//   offline                          before the first look: the library's list can't be read, only what is installed is there
//   list                             it arrives: wait for the set
//   late:<ms>                        with offline: it arrives this long after the first look, the library loading until then
//   facts                            "facts <id>|<perf>|<perf_deck>|<T tutorial, S save safe, C core>" a row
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
//   again:<id>                       cat_again: "again <result> <CatRow.again after it>"
//   part:<row>:<key>:<0|1>           cat_set_on_part: "part <result>"
//   left                             "left out <cat_left_out>", "listed <ids>"
//   names:<id>[,<id>...]             "named <id> <1|0> <cat_mod_name>", and "part <id> <key>" for a part
//   pageput:<id>:<field>:<n>         mod_data_page_set alone, without pageset's waits for a regular refresh: "pageput <set>"
//   load                             "load <ids of cat_load_order>"
//   place:<id>[,<id>...]             cat_load_order_set with them: "placed <its answer>"
//   settings:<id>                    "settings <id> <cat_page> <its fields>"
//   search:<text>                    "search <ids of cat_query's rows>" and "settings <keys>"
//   has:<text>:<query>               "has <0|1>" (cat_text_has)
//   snbad:<id>:<why>                 the runtime's reader leaves that mod's "saves_need" out for <why> ("-": refuses mod.json)
//   saves                            "saves <id>|<which>|<sentence>" of every row that has one
//   @<file>                          the commands in a UTF-8 file, one per line (Windows' argv is not UTF-8)
// The environment's NO_FILES=<id> is a mod without game files. OURS=<ids, spaces between> are the marked mods (builtin_mods_moved), OURS_MISSING how many
// have no folder, CORE=<id> the one marked core (builtin_mods_core).
#include "../runtime/bdat_merge.h"
#include "../runtime/mod_catalog_attention.h"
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
static char unmet_id[65], unmet_why[ROMFS_MOD_WHY], tag_id[65], tag_text[200];
static int tag_flags;
static char sn_id[65], sn_why[200];
int mod_manifest_look(const char *folder, ModManifest *m) {   // the runtime's reader: every declaration fine but snbad's
    m->saves_which = MOD_SAVES_EVERY;
    if (strcmp(folder, sn_id)) return 1;
    m->saves_which = MOD_SAVES_NONE;
    snprintf(m->saves_bad, sizeof m->saves_bad, "%s", sn_why);
    return strcmp(sn_why, "-") ? 1 : -1;
}
void mod_manifest_free(ModManifest *m) { (void)m; }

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
        r->no_files = getenv("NO_FILES") && !strcmp(getenv("NO_FILES"), r->id);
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
        if (strchr(libf, 'Q')) r->waits = MODLIB_WAITS_UPDATE, snprintf(r->wait_version, sizeof r->wait_version, "9");
        if (strchr(libf, 'B')) r->waits = MODLIB_WAITS_BACK, snprintf(r->wait_version, sizeof r->wait_version, "8");
        if (strchr(libf, 'K')) r->kept = 1, snprintf(r->kept_version, sizeof r->kept_version, "8");
        r->page_update = strchr(libf, 'W') != NULL;
        r->manual = strchr(libf, 'M') != NULL;
        if (strchr(libf, 'N')) r->no_files = 1;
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
int modlib_listed(const char *id, uint64_t size, ModLibListed *out, int cap) {   // <id>.listed: it has files on its own page
    char path[1200];
    snprintf(path, sizeof path, "%s/%s.listed", mods, id);
    (void)size, (void)out;
    return cap > 0 && plat_fs_kind(path) == PLAT_FS_FILE;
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
void modlib_install(const char *id) {   // as the library does it: the mod arrives in the folder, off
    plat_mutex_lock(&lib_lock);
    for (int i = 0; i < lib.count; i++)
        if (!strcmp(lib.rows[i].id, id)) {
            lib.rows[i].installed = 1, lib.rows[i].enabled = 0;
            memcpy(lib.rows[i].have_version, lib.rows[i].version, sizeof lib.rows[i].have_version);
        }
    lib.generation++;
    plat_mutex_unlock(&lib_lock);
}
static int order_reversed;   // the load order the other way round ("order:reverse")
int romfs_mods_priority(char (*ids)[65], int cap) {
    int n = 0;
    plat_mutex_lock(&lib_lock);
    for (int i = 0; i < lib.count && n < cap; i++)
        if (!strcmp(lib.rows[i].kind, "romfs") && lib.rows[i].enabled) snprintf(ids[n++], 65, "%s", lib.rows[i].id);
    plat_mutex_unlock(&lib_lock);
    if (order_reversed)
        for (int i = 0; i < n / 2; i++) {
            char t[65];
            memcpy(t, ids[i], 65), memcpy(ids[i], ids[n - 1 - i], 65), memcpy(ids[n - 1 - i], t, 65);
        }
    return n;
}
static char at_start[16][65];   // the list the game started with ("order:start")
static int at_start_n;
int romfs_mods_start_rank(const char *id) {
    for (int i = 0; i < at_start_n; i++)
        if (!strcmp(at_start[i], id)) return i;
    return -1;
}
// The stub's list is the library's rows: their order is the order.
int romfs_mods_set_order(const char (*ids)[65], int count) {
    static ModLibRow put[64];
    int at[64], n = 0, k = 0, moved = 0;
    plat_mutex_lock(&lib_lock);
    for (int i = 0; i < lib.count && n < 64; i++)
        for (int a = 0; a < count; a++)
            if (lib.rows[i].enabled && !strcmp(lib.rows[i].kind, "romfs") && !strcmp(lib.rows[i].id, ids[a])) at[n++] = i;
    for (int a = 0; a < count; a++)
        for (int i = 0; i < n; i++)
            if (!strcmp(lib.rows[at[i]].id, ids[a])) put[k++] = lib.rows[at[i]];
    for (int i = 0; i < n; i++) moved |= strcmp(lib.rows[at[i]].id, put[i].id) != 0, lib.rows[at[i]] = put[i];
    lib.generation += moved;
    plat_mutex_unlock(&lib_lock);
    return moved ? 1 : -1;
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
static int parts = -1, next_start;
int romfs_mods_making(const char *id, RomfsMaking *out) {
    *out = (RomfsMaking){.made = parts == 7, .busy = parts != 7, .done = parts, .total = 7, .next_start = next_start};
    return parts >= 0 && !strcmp(id, unmet_id);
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
static BdatOverlap laps[16];
static int nlaps;
int bdat_merge_overlaps(BdatOverlap *out, int cap) {
    int n = nlaps < cap ? nlaps : cap;
    memcpy(out, laps, (size_t)n * sizeof *out);
    return n;
}
// next:<0 same|1 checking|2 made ahead>: what romfs_mods_next says; ahead: the laps so far are of the merge made ahead
static int next_is;
static char next_unknown_id[65];
static int next_asked;   // each asking may start a merge
int romfs_mods_next(void) { __atomic_add_fetch(&next_asked, 1, __ATOMIC_RELAXED); return __atomic_load_n(&next_is, __ATOMIC_ACQUIRE); }
static int menu_open = 1;
int menu_is_open(void) { return __atomic_load_n(&menu_open, __ATOMIC_ACQUIRE); }
int romfs_mods_next_unknown(const char *id) { return !strcmp(id, next_unknown_id); }
int romfs_mods_in_tables(const char *id) { return strcmp(id, "old-weather") != 0; }
static BdatOverlap laps2[16];
static int nlaps2;
int bdat_merge_next_overlaps(BdatOverlap *out, int cap) {
    int n = nlaps2 < cap ? nlaps2 : cap;
    memcpy(out, laps2, (size_t)n * sizeof *out);
    return n;
}
int bdat_merge_ahead_mod_tag(const char *id, char *out, size_t cap, int *flags) {
    (void)id; (void)out; (void)cap; (void)flags;
    return 0;
}
int bdat_merge_mod_tag(const char *id, char *out, size_t cap, int *flags) {
    if (strcmp(id, tag_id)) return 0;
    snprintf(out, cap, "%s", tag_text);
    *flags = tag_flags;
    return 1;
}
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
int builtin_mods_core(const char *id) { return getenv("CORE") && !strcmp(id, getenv("CORE")); }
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
    case UI_MODS_MAKING: return "made: %d of %d";
    case UI_MODS_READY: return "from the next start";
    case UI_MODS_ROOM: return "after the co-op room";
    case UI_MODS_UNBUILT: return "On, not loaded. %s";
    case UI_MODS_STATE_LUA_LIMIT: return "On, but not running: only 64 script mods run at once";
    case UI_CAT_LEFT_OUT: return "Some of its changes are left out (%s).";
    case UI_CAT_CLASH_FYI_SAME: return "Makes some of the same changes as %s: nothing to do.";
    case UI_CAT_CLASH_FYI_SAME_MORE: return "Makes some of the same changes as %s and other mods: nothing to do.";
    case UI_CAT_CLASH_FYI_ALL: return "%s already makes every change it makes: nothing to do.";
    case UI_CAT_CLASH_FYI_ALL_ABOVE: return "A mod above it already makes every change it makes: nothing to do.";
    case UI_CAT_CLASH_LOSES: return "%s sets %s differently and wins (above it in Load order).";
    case UI_CAT_CLASH_WINS: return "%s sets %s differently; this mod wins (above it in Load order).";
    case UI_CAT_CLASH_MANY: return "Other mods set some of the same values differently (%d): see Settings.";
    case UI_CAT_CLASH_TABLE: return "table %s of %s";
    case UI_CAT_CLASH_ACKED: return "Acknowledged: %s wins over %s (%s).";
    // setting names (a few)
    case UI_CAT_TABLE_SQUAD_REWARDS: return fr ? "récompenses des missions" : "squad mission rewards";
    case UI_CAT_TABLE_SQUAD_CREDITS: return fr ? "crédits des missions" : "credits from squad missions";
    case UI_CAT_TABLE_ONLINE_MISSIONS: return "online missions";
    case UI_CAT_TABLE_TEXTS: return "%s (texts)";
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
    case UI_CAT_LIBRARY_TWEAKS_NAME: return fr ? "Retouches de Fhav6X" : "Fhav6X's Tweaks";
    case UI_CAT_LIBRARY_TWEAKS_P1: return "P1";
    case UI_CAT_LIBRARY_TWEAKS_P2: return "P2";
    case UI_CAT_LIBRARY_TWEAKS_P3: return "P3";
    case UI_CAT_BUNDLE_OLD_DATA: return "Old data.";
    case UI_CAT_BUNDLE_OLD_DATA_ON: return "Old data: turn it off.";
    case UI_CAT_BUNDLE_PART_PROBE: return fr ? "Sondes modifi\u00e9es" : "";
    case UI_CAT_BUNDLE_PART_ALL: case UI_CAT_BUNDLE_PART_TREASURE: case UI_CAT_BUNDLE_PART_TIMEATTACK:
    case UI_CAT_BUNDLE_PART_APPENDAGES: case UI_CAT_BUNDLE_PART_MULTIGUNS: case UI_CAT_BUNDLE_PART_MISSIONS: return "";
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
        if (r->flags & CAT_F_OWN_PAGE) strcat(flags, "O");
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
        printf("conflicts=%s|rank=%d|settings=%d|parts=%d|added=%d|points=%s|src=%d|home=%s|size=%llu|waits=%u|unmet=%s|making=%d|again=%d|unsure=%d|fyi=%s\n",
               dep_list(r->conflicts, r->conflict_count), r->load_rank, r->setting_count, r->parts, r->added > 0, points,
               r->source, r->homepage, (unsigned long long)r->size, r->waits, r->unmet, r->making, r->again, r->unsure, r->fyi);
        if (r->cheat_parts[0]) printf("cheats %s|%s\n", r->id, r->cheat_parts);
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
        if (c->whole) printf("whole %s|%s\n", cat_row(c->row)->id, c->key);
        if (c->waits) printf("comes %s|%s|%s>%s\n", cat_row(c->row)->id, c->key, c->version, cat_part_version_next(c));
    }
    for (int i = 0; i < cat_count(); i++) {
        const CatRow *r = cat_row(i);
        if (r->kept || r->wait_version[0]) printf("versions %s|%s>%s|%d %s\n", r->id, r->version, cat_version_next(r), r->kept, r->kept_version);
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
        v.at_start = st[1] == 'a';
        v.status = atoi(st + 1 + v.at_start);
        snprintf(v.diagnostic, sizeof v.diagnostic, "%s", diag + 1);
        mod_ui_publish(&v);
        return 0;
    }
    if (!strncmp(a, "next:", 5)) {   // and the rows made anew for it
        uint64_t gen = cat_generation();
        __atomic_store_n(&next_is, atoi(a + 5), __ATOMIC_RELEASE);
        return installed && !next_set(gen) ? 1 : 0;
    }
    if (!strcmp(a, "in-play")) {   // the menu closed while something still asks for the rows (an install's end does), then open again
        for (int open = 0; open < 2; open++) {
            __atomic_store_n(&menu_open, open, __ATOMIC_RELEASE);
            for (int i = 0; i < 12; i++) {
                if (i == 2) __atomic_store_n(&next_asked, 0, __ATOMIC_RELAXED);   // what it was at when the menu closed is over
                cat_refresh(), plat_sleep_ms(100);
            }
            printf("menu %s: the next start's tables were%s asked for\n", open ? "open" : "closed", __atomic_load_n(&next_asked, __ATOMIC_RELAXED) ? "" : " not");
        }
        return 0;
    }
    if (!strncmp(a, "unknown:", 8)) {
        snprintf(next_unknown_id, sizeof next_unknown_id, "%s", a + 8);
        return 0;
    }
    if (!strncmp(a, "ahead", 5)) {   // the overlaps so far are the merge's made ahead, not this run's
        memcpy(laps2, laps, sizeof laps2), nlaps2 = nlaps, nlaps = 0;
        return 0;
    }
    if (!strncmp(a, "tag:", 4)) {
        char *c = strchr(a + 4, ':'), *d = c ? strchr(c + 1, ':') : NULL;
        if (!d) return 2;
        *c = *d = 0;
        snprintf(tag_id, sizeof tag_id, "%s", a + 4);
        tag_flags = atoi(c + 1);
        snprintf(tag_text, sizeof tag_text, "%s", d + 1);
        return 0;
    }
    if (!strncmp(a, "lap:", 4)) {
        char *f[9];
        f[0] = a + 4;
        for (int i = 1; i < 9; i++)
            if (!(f[i] = strchr(f[i - 1], ':'))) return 2;
            else *f[i]++ = 0;
        BdatOverlap o;
        memset(&o, 0, sizeof o);
        snprintf(o.lo, sizeof o.lo, "%s", f[0]), snprintf(o.lo_name, sizeof o.lo_name, "%s", f[0]);
        snprintf(o.hi, sizeof o.hi, "%s", f[1]), snprintf(o.hi_name, sizeof o.hi_name, "%s", f[1]);
        snprintf(o.key, sizeof o.key, "%s", f[2]);
        o.table = (uint32_t)strtoul(f[3], NULL, 16);
        snprintf(o.name, sizeof o.name, "%s", f[4]);
        o.same = (unsigned)atoi(f[5]), o.differ = (unsigned)atoi(f[6]);
        char *col = strchr(f[8], ':');   // the optional column: every value set differently is in it
        if (col) *col++ = 0, o.col = (uint32_t)strtoul(col, NULL, 16);
        o.fhi = strtoull(f[7], NULL, 16), o.flo = strtoull(f[8], NULL, 16);
        int i = 0;
        while (i < nlaps && !(laps[i].table == o.table && !strcmp(laps[i].lo, o.lo) && !strcmp(laps[i].hi, o.hi) &&
                              !strcmp(laps[i].key, o.key)))
            i++;
        if (i == nlaps && nlaps < 16) nlaps++;
        if (i < nlaps) laps[i] = o;
        plat_sleep_ms(600);   // the attention's read of the overlaps is older than its half second
        return 0;
    }
    if (!strncmp(a, "rules-off:", 10)) {
        snprintf(rules_off, sizeof rules_off, "%s", a + 10);
        return 0;
    }
    if (!strncmp(a, "parts:", 6)) {
        parts = atoi(a + 6), next_start = !!strstr(a, ":next");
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
    if (!strncmp(a, "snbad:", 6)) {
        char *c = strchr(a + 6, ':');
        if (!c) return 2;
        *c = 0;
        snprintf(sn_id, sizeof sn_id, "%s", a + 6);
        snprintf(sn_why, sizeof sn_why, "%s", c + 1);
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
    } else if (!strcmp(a, "saves")) {
        for (int i = 0; i < cat_count(); i++) {
            const CatRow *r = cat_row(i);
            if (r->saves_which || r->saves_text[0]) printf("saves %s|%d|%s\n", r->id, r->saves_which, r->saves_text);
        }
    } else if (!strncmp(a, "switch:", 7)) {
        char *c = strchr(a + 7, ':');
        if (!c) return 2;
        *c = 0;
        const uint64_t gen = cat_generation();
        if (!set_enabled(a + 7, atoi(c + 1)) || !next_set(gen)) return 1;
        settle();
    } else if (!strncmp(a, "again:", 6)) {
        const int row = cat_find(a + 6), r = cat_again(row);
        printf("again %d %d\n", r, row >= 0 && cat_row(row)->again);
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
    } else if (!strcmp(a, "order:start")) {
        at_start_n = romfs_mods_priority(at_start, 16);
    } else if (!strcmp(a, "order:reverse")) {
        order_reversed = !order_reversed;
    } else if (!strcmp(a, "order")) {
        printf("order waits=%d\n", cat_load_order_waits());
    } else if (!strcmp(a, "load")) {
        static char ids[CAT_MODS_MAX][CAT_ID];
        const int n = cat_load_order(ids, CAT_MODS_MAX);
        printf("load");
        for (int i = 0; i < n; i++) printf(" %s", ids[i]);
        printf("\n");
    } else if (!strncmp(a, "place:", 6)) {
        static char ids[16][CAT_ID];
        int n = 0;
        for (char *id = strtok(a + 6, ","); id && n < 16; id = strtok(NULL, ",")) snprintf(ids[n++], CAT_ID, "%s", id);
        printf("placed %d\n", cat_load_order_set((const char (*)[CAT_ID])ids, n));
    } else if (!strncmp(a, "settings:", 9)) {
        static ModView page;
        const int row = cat_find(a + 9), got = cat_page(row, &page);
        printf("settings %s %d %d\n", a + 9, got, got ? page.field_count : 0);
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
    } else if (!strncmp(a, "pageput:", 8)) {
        char *c = strchr(a + 8, ':'), *d = c ? strchr(c + 1, ':') : NULL;
        if (!d) return 2;
        *c = *d = 0;
        const uint64_t gen = cat_generation();
        printf("pageput %d\n", mod_data_page_set(a + 8, c + 1, atoi(d + 1), 1));
        if (!next_set(gen)) return 1;
        settle();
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
    } else if (!strncmp(a, "part:", 5)) {
        char *c = strchr(a + 5, ':'), *d = c ? strchr(c + 1, ':') : NULL;
        if (!d) return 2;
        *c = *d = 0;
        const uint64_t gen = cat_generation();
        const int row = cat_find(a + 5);
        int r = -2;
        for (int i = 0; i < cat_setting_count(); i++)
            if (cat_setting(i)->row == row && !strcmp(cat_setting(i)->key, c + 1)) r = cat_set_on_part(i, atoi(d + 1));
        printf("part %d\n", r);
        if (!r && !next_set(gen)) return 1;
        settle();
    } else if (!strcmp(a, "left")) {
        printf("left out %d\n", cat_left_out());
        printf("listed");
        for (int i = 0; i < cat_count(); i++)
            if (cat_row(i)->flags & CAT_F_LISTED) printf(" %s", cat_row(i)->id);
        printf("\n");
    } else if (!strncmp(a, "names:", 6)) {
        for (const char *p = a + 6; *p;) {
            char id[CAT_ID], name[CAT_NAME + CAT_LABEL + 2], back[CAT_ID];
            const size_t n = strcspn(p, ",");
            snprintf(id, sizeof id, "%.*s", (int)n, p);
            p += n + (p[n] == ',');
            const int known = cat_mod_name(id, name, sizeof name), at = cat_part_setting(id);
            printf("named %s %d %s\n", id, known, name);
            if (at < 0) continue;
            const CatSetting *s = cat_setting(at);
            printf("part %s %s back=%s row=%d\n", id, s->key, cat_part_id(s->row, s->key, back, sizeof back) ? back : "-", cat_folded_row(id) == s->row);
        }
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
    } else if (!strcmp(a, "facts")) {
        for (int i = 0; i < cat_count(); i++) {
            const CatRow *r = cat_row(i);
            printf("facts %s|%s|%s|%s%s%s\n", r->id, r->perf, r->perf_deck, r->flags & CAT_F_TUTORIAL ? "T" : "", r->saves_safe ? "S" : "",
                   r->flags & CAT_F_CORE ? "C" : "");
        }
    } else if (!strncmp(a, "has:", 4)) {
        char *c = strchr(a + 4, ':');
        if (!c) return 2;
        *c = 0;
        printf("has %d\n", cat_text_has(a + 4, c + 1));
    } else if (!strncmp(a, "clashes:", 8)) {
        CatClash c[16];
        int n = cat_attention_clashes(a + 8, c, 16);
        for (int i = 0; i < n; i++)
            printf("clash %s|%s|%d|%d|%u|%s\n", c[i].other, c[i].setting, c[i].wins, c[i].acked, c[i].differ,
                   c[i].winner_name);
    } else if (!strncmp(a, "ack:", 4)) {
        char *c = strchr(a + 4, ':'), *d = c ? strchr(c + 1, ':') : NULL;
        if (!d) return 2;
        *c = *d = 0;
        CatClash list[16];
        int n = cat_attention_clashes(a + 4, list, 16), k = atoi(c + 1);
        if (k < 0 || k >= n) return 2;
        uint64_t gen = cat_generation();
        printf("ack %d\n", cat_attention_ack(&list[k], atoi(d + 1)));
        if (!next_set(gen)) return 1;
    } else if (!strcmp(a, "acks")) {
        char path[1200];
        snprintf(path, sizeof path, "%s/mod-catalog-acks.txt", settings_dir);
        uint64_t n = 0;
        char *text = (char *)plat_file_read(path, &n);
        printf("acks ");
        for (uint64_t i = 0; text && i < n; i++) putchar(text[i] == '\n' ? ';' : text[i]);
        printf("\n");
        free(text);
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
    char acks[1200];
    snprintf(acks, sizeof acks, "%s/mod-catalog-acks.txt", argv[2]);
    cat_attention_ack_file(acks);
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
