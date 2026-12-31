// runtime/mod_catalog_running.c and mod_catalog_known.c for tests/mod_catalog_running_test.py: whether a mod in the catalog's Cheats
// category runs, or one that is not for co-op. The card reader is the real one; the mods' lists, the Lua host and the loader's verdicts are
// fed here.
#include "../runtime/builtin_mods.h"
#include "../runtime/mod_catalog_known.h"
#include "../runtime/mod_catalog_running.h"
#include "../runtime/mod_catalog_source.h"
#include "../runtime/mod_in_play.h"
#include "../runtime/mod_room.h"
#include "../runtime/mod_settings.h"
#include "../runtime/platform/platform.h"
#include "../runtime/romfs_mods.h"
#include "../runtime/ui_text.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed, checks, reads;
#define CHECK(c) (checks++, (c) ? (void)0 : (void)(failed++, printf("line %d: %s\n", __LINE__, #c)))

#define CHEATS "{\"card\": {\"category\": \"cheats\"}}"
#define SECOND "{\"card\": {\"category\": [\"gear\", \"cheats\"]}, \"settings\": {\"a\": [1, {}]}}"
#define PLAIN "{\"card\": {\"category\": [\"gear\", \"battle\"]}}"
#define NEVER "{\"coop\": \"never\"}"
#define NEVER_RULES "{\"coop\": \"never\", \"logic\": [{}]}"
#define RULES "{\"logic\": [{}], \"card\": {\"category\": \"cheats\"}}"

// ---- the mods folder and the lists
static struct { const char *id, *json; int on, unmet, changed; } mods[] = {
    {"first", CHEATS, 0, 0, 0}, {"second", SECOND, 0, 0, 0}, {"plain", PLAIN, 0, 0, 0}, {"rules", RULES, 0, 0, 0},
    {"lua", CHEATS, 0, 0, 0},   {"lua-plain", PLAIN, 0, 0, 0}, {"lua-off", CHEATS, 0, 0, 0},
    {"never", NEVER, 0, 0, 0},  {"never-rules", NEVER_RULES, 0, 0, 0}, {"lua-never", NEVER, 0, 0, 0},
    {"by-hand", PLAIN, 0, 0, 0}, {"entry.part", PLAIN, 0, 0, 0}, {"fhav6x-tweaks.probe", PLAIN, 0, 0, 0},
    {"fhav6x-tweaks.multiguns", PLAIN, 0, 0, 0},
};
#define N ((int)(sizeof mods / sizeof *mods))
static uint32_t gen = 1;
static uint64_t clock_ms = 5000;
uint64_t plat_now_ns(void) { return clock_ms * 1000000u; }
static int list_changed;
static int at(const char *id) {
    for (int i = 0; i < N; i++)
        if (!strcmp(mods[i].id, id)) return i;
    abort();
}
static void set(const char *id, int on) { mods[at(id)].on = on, gen++; }

uint32_t romfs_mods_generation(void) { return gen; }
int romfs_mods_list_changed(void) { return list_changed; }
int romfs_mod_changed(const char *id) { return mods[at(id)].changed; }
const char *romfs_mods_dir(void) { return "M"; }
static const char *emptied;   // its game files were deleted by hand since
int mod_in_play(const char *dir) { return strstr(dir, "rules") || (emptied && strstr(dir, emptied)); }   // the two with rules alone
// mod_catalog_paths.c asks these for a picture; no test here does
int cat_source_file(int row, const char *rel, char *out, size_t cap) { return (void)row, (void)rel, (void)out, (void)cap, 0; }
int cat_remote_path(const char *id, const char *rel, char *out, size_t cap) { return (void)id, (void)rel, (void)out, (void)cap, 0; }
int romfs_mods_unmet(const char *id, char *why, size_t cap) {
    if (why && cap) *why = 0;
    return mods[at(id)].unmet;
}
int romfs_mods_enabled(char (*ids)[65], int cap) {
    int n = 0;
    for (int i = 0; i < N && n < cap; i++)
        if (mods[i].on && !mods[i].unmet) snprintf(ids[n++], 65, "%s", mods[i].id);
    return n;
}
// files beside the mod.json files, and one mod whose files can't be read
static struct { char path[200]; const char *text; int64_t size; } files[8];
static const char *unreadable;
static int held;   // enabled.txt can't be read
static void file_is(int i, const char *path, const char *text) {
    snprintf(files[i].path, sizeof files[i].path, "M/%s", path);
    files[i].text = text, files[i].size = text ? (int64_t)strlen(text) : 0;
    gen++;
}
int plat_file_stat(const char *path, int64_t *size, int64_t *mtime) {
    for (int i = 0; i < 8; i++)
        if (files[i].text && !strcmp(files[i].path, path)) return *size = files[i].size, *mtime = 1, 1;
    return 0;
}
int plat_fs_kind(const char *path) {
    for (int i = 0; i < 8; i++)
        if (files[i].text && !strncmp(files[i].path, path, strlen(path)) && files[i].path[strlen(path)] == '/') return PLAT_FS_DIR;
    return PLAT_FS_MISSING;
}
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    char id[65] = "";
    reads++;
    if (held && strstr(path, "/enabled.txt")) return NULL;
    for (int i = 0; i < 8; i++)
        if (files[i].text && !strcmp(files[i].path, path)) return *size = (uint64_t)files[i].size, (uint8_t *)strcpy(malloc((size_t)files[i].size + 1), files[i].text);
    if (sscanf(path, "M/%64[^/]/mod.json", id) != 1 || !strstr(path, "/mod.json") || (unreadable && !strcmp(id, unreadable))) return NULL;
    const char *json = mods[at(id)].json;
    *size = strlen(json);
    return (uint8_t *)strcpy(malloc(strlen(json) + 1), json);
}
int builtin_mods_file(const char *id, const char *path, const unsigned char **data, size_t *size) {
    (void)id, (void)path, (void)data, (void)size;
    return 0;
}

// ---- the Lua mods that started
static const char *lua_ids[4];
static int lua_count;
static uint64_t lua_changes;
uint64_t mod_ui_changes(void) { return lua_changes; }
static int lua_waits;   // the scripts are on and haven't started
int mod_ui_started(const char *id) { return (void)id, !lua_waits; }
int mod_ui_running(char (*ids)[65], int cap) {
    for (int i = 0; i < lua_count && i < cap; i++) snprintf(ids[i], 65, "%s", lua_ids[i]);
    return lua_count;
}

// ---- the row store the card reader's files name: never asked here
int cat_count(void) { return 0; }
const CatRow *cat_row(int i) { (void)i; return NULL; }
int cat_setting_count(void) { return 0; }
const CatSetting *cat_setting(int i) { (void)i; return NULL; }
const char *menu_text(UiTextId id) { (void)id; return ""; }

// the by-hand test's file has the listed hash when it says so
static int known_file;
void sha256(const void *data, size_t n, uint8_t out[32]) {
    static const char hex[] = "6dda32a8d6faa2eccaa42f9a2c92b207e0d3b931b50a404a3cce1bacdb574933";
    (void)data, (void)n;
    for (int i = 0; i < 32; i++) sscanf(hex + 2 * i, "%2hhx", &out[i]);
    if (!known_file) out[0] ^= 1;
}

static int logged;
void rt_log(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vprintf(fmt, a);
    va_end(a);
    putchar('\n');
    logged++;
}

static void card_reader(void) {
    static const struct { const char *json; int cheats, live; } t[] = {
        {CHEATS, 1, 0}, {SECOND, 1, 0}, {PLAIN, 0, 0}, {RULES, 1, 1},
        {"\xef\xbb\xbf" CHEATS, 1, 0},                                       // a byte order mark
        {"{\"card\": {\"category\": \"cheats\"}, \"features\": [\"a.b\"]}", 1, 1},
        {"{\"card\": {\"category\": \"cheats\"}, \"features\": [ ]}", 1, 0},
        {"{\"card\": {\"category\": \"cheats\"}", 0, 0},                      // not whole JSON: a plain card
        {"{\"card\": {\"category\": \"cheats\"}} x", 0, 0},
        {"{\"card\": {\"tags\": [\"cheats\"], \"x\": {\"category\": \"cheats\"}}}", 0, 0},
        {"{\"category\": \"cheats\", \"card\": 3}", 0, 0},                    // outside the card
        {"{\"card\": {\"category\": [\"nope\", 3, \"cheats\"]}}", 1, 0},
        {"{\"card\": {\"category\": \"Cheats\"}}", 0, 0},                     // ids are lower case, as the filter reads them
        {"[]", 0, 0}, {"", 0, 0},
    };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
        int live = 7;
        const int got = (int)cat_card_traits(t[i].json, strlen(t[i].json), &live);
        if (got != t[i].cheats || live != t[i].live) printf("card %d: %d %d\n", (int)i, got, live);
        CHECK(got == t[i].cheats && live == t[i].live);
        // the same answer as the catalog's own card reader
        static CatRow r;
        cat_card_defaults(&r, "x");
        const int read = cat_card_json(&r, t[i].json, strlen(t[i].json), "en", NULL, NULL);
        CHECK(got == (read && (r.cats >> CAT_CATEGORY_CHEATS & 1u)));
    }
    int live = 7;
    CHECK(!cat_card_traits(NULL, 0, &live) && !live);
    CHECK(cat_card_traits(NEVER_RULES, strlen(NEVER_RULES), &live) == CAT_TRAIT_NO_COOP && live);
    // "coop": any word but "shared", "local" and "never" stays unknown
    static const struct { const char *json; int coop; } c[] = {{"{\"coop\": \"both\"}", CAT_COOP_UNKNOWN}, {"{\"coop\": \"shared\"}", CAT_COOP_BOTH},
        {"{\"coop\": \"local\"}", CAT_COOP_LOCAL}, {"{\"coop\": \"all\"}", CAT_COOP_UNKNOWN}, {"{}", CAT_COOP_UNKNOWN},
        {"{\"coop\": \"never\"}", CAT_COOP_NEVER}, {"{\"coop\": \"nevermore\"}", CAT_COOP_UNKNOWN}, {"{\"coop\": \"\\u0001\"}", CAT_COOP_UNKNOWN},
        {"{\"coop\": 3}", CAT_COOP_UNKNOWN}, {"{\"card\": {\"coop\": \"never\"}}", CAT_COOP_UNKNOWN}};
    for (size_t i = 0; i < sizeof c / sizeof *c; i++) {
        static CatRow r;
        cat_card_defaults(&r, "x");
        CHECK(cat_card_json(&r, c[i].json, strlen(c[i].json), "en", NULL, NULL) && r.coop == c[i].coop);
        CHECK((cat_card_traits(c[i].json, strlen(c[i].json), &live) == CAT_TRAIT_NO_COOP) == (c[i].coop == CAT_COOP_NEVER));
    }
}

int main(int argc, char **argv) {
    const char *what = argc > 1 ? argv[1] : "";
    if (!strcmp(what, "cards")) card_reader();
    else if (!strcmp(what, "data")) {   // game-file mods
        mods[at("plain")].on = 1;
        CHECK(!cat_cheats_running());
        int r = reads;
        for (int i = 0; i < 100; i++) CHECK(!cat_cheats_running());
        CHECK(reads == r);   // polled: no file read again
        set("first", 1);     // the tables are not read yet: this is what the game starts with
        CHECK(cat_cheats_running() && logged == 1);
        set("first", 0);
        CHECK(!cat_cheats_running());
        set("second", 1);    // its second category
        CHECK(cat_cheats_running());
        mods[at("second")].unmet = 1, gen++;   // left out
        CHECK(!cat_cheats_running());
        mods[at("second")].unmet = 0, gen++;
        CHECK(cat_cheats_running());
        list_changed = 1, set("second", 0);    // turned off after the tables were read: they stay
        CHECK(cat_cheats_running());
    } else if (!strcmp(what, "waits")) {   // turned on while the game runs
        CHECK(!cat_cheats_running());
        mods[at("first")].changed = 2;
        list_changed = 1, set("first", 1);     // all of it waits for the next start
        CHECK(!cat_cheats_running());
        mods[at("rules")].changed = 2;
        set("rules", 1);                       // its rules work at once
        CHECK(cat_cheats_running());
        set("rules", 0);
        CHECK(!cat_cheats_running());
        mods[at("second")].changed = 0;
        set("second", 1);                      // no data table: its files are used from now on
        CHECK(cat_cheats_running());
        set("second", 0);
        CHECK(!cat_cheats_running());
    } else if (!strcmp(what, "lua")) {
        lua_ids[0] = "lua-plain", lua_ids[1] = "lua", lua_count = 2;   // lua-off is not among the started ones
        CHECK(cat_cheats_running());
        mods[at("lua")].unmet = 1, gen++;      // its mod.json is left out: the script changes nothing
        CHECK(!cat_cheats_running());
        mods[at("lua")].unmet = 0, gen++;
        CHECK(cat_cheats_running());
    } else if (!strcmp(what, "lua-off")) {     // switched on for the next start, or past the limit: not started
        lua_ids[0] = "lua-plain", lua_count = 1;
        CHECK(!cat_cheats_running());
        gen++;                                 // the lists have lua-off, and its script doesn't run
        CHECK(!cat_cheats_running());
    } else if (!strcmp(what, "lua-play")) {    // scripts start and stop while the game runs, after the lists changed
        lua_ids[0] = "lua-plain", lua_count = 1;
        CHECK(!cat_cheats_running());
        gen++;
        CHECK(!cat_cheats_running());          // not started yet
        lua_ids[1] = "lua", lua_count = 2, lua_changes++;
        CHECK(cat_cheats_running() && logged == 1);
        int r = reads;
        for (int i = 0; i < 100; i++) lua_changes++, CHECK(cat_cheats_running());
        CHECK(reads == r);                     // the same scripts: no file read again
        mods[at("lua")].json = PLAIN, gen++;   // its file is edited while it runs
        CHECK(cat_cheats_running());
        lua_count = 1, lua_changes++;
        CHECK(!cat_cheats_running());
        lua_count = 2, lua_changes++;          // started again, now without the category
        CHECK(!cat_cheats_running());
        mods[at("lua-plain")].json = CHEATS, gen++;   // an update in play: a stop and a start in one look
        CHECK(cat_cheats_running());
    } else if (!strcmp(what, "unread")) {      // a card that can't be read says nothing, and stops nothing
        unreadable = "first";
        mods[at("first")].on = 1, mods[at("second")].on = 1;
        CHECK(cat_cheats_running());
        set("second", 0);
        CHECK(!cat_cheats_running());
    } else if (!strcmp(what, "coop")) {        // game-file mods
        CHECK(!cat_coop_kept_out() && !cat_coop_kept_out_next());
        set("first", 1);                       // Cheats is another matter
        CHECK(cat_cheats_running() && !cat_coop_kept_out() && !cat_coop_kept_out_next());
        set("first", 0), set("never", 1);      // on at the start
        CHECK(cat_coop_kept_out() && cat_coop_kept_out_next() && !cat_cheats_running());
        int r = reads;
        CHECK(mod_room_never("never") && mod_room_never("lua-never") && !mod_room_never("first") && !mod_room_never("plain"));   // on or off
        file_is(2, ".install-new/mod.json", NEVER), file_is(3, ".install-new/library.ini", "id = new\n");
        CHECK(mod_room_never(".install-new"));   // an update that is not in its place yet
        CHECK(cat_coop_kept_out());
        r = reads;
        for (int i = 0; i < 100; i++) CHECK(cat_coop_kept_out());
        CHECK(reads == r);                     // asked every frame: no file read again
        list_changed = 1, set("never", 0);     // turned off during play: it still runs
        CHECK(cat_coop_kept_out());
        list_changed = 0, set("never", 1);     // on again, as at the start, but its folder has no game files now
        emptied = "never", gen++;
        CHECK(cat_coop_kept_out());
        list_changed = 1, set("never", 0);
        CHECK(cat_coop_kept_out());            // the game still has what it read
    } else if (!strcmp(what, "coop-in-play")) {   // on at the start, and all of it switches in play
        set("rules", 1), set("never-rules", 1);
        CHECK(cat_coop_kept_out() && cat_cheats_running());
        list_changed = 1, set("plain", 1);     // another mod's switch changes nothing of it
        CHECK(cat_coop_kept_out() && cat_cheats_running());
        set("never-rules", 0);
        CHECK(!cat_coop_kept_out() && !cat_coop_kept_out_next() && cat_cheats_running());
        set("rules", 0);
        CHECK(!cat_cheats_running());
    } else if (!strcmp(what, "coop-waits")) {
        CHECK(!cat_coop_kept_out());
        mods[at("never")].changed = 2;
        list_changed = 1, set("never", 1);     // turned on during play: from the next start
        CHECK(!cat_coop_kept_out() && cat_coop_kept_out_next());
        set("never", 0);
        CHECK(!cat_coop_kept_out_next());
        mods[at("never-rules")].changed = 2;
        set("never-rules", 1);                 // its rules work at once
        CHECK(cat_coop_kept_out());
        set("never", 0), set("never-rules", 0);
    } else if (!strcmp(what, "coop-lua-waits")) {   // a script that is on, but starts with the game
        CHECK(!cat_coop_kept_out_next());
        file_is(0, "enabled.txt", "# kept\nlua-plain\r\nlua-never \n");
        CHECK(!cat_coop_kept_out() && cat_coop_kept_out_next());
        int r = reads;
        CHECK(cat_coop_kept_out_next() && reads == r);          // nothing read again within a second
        files[0].text = "lua-plain\n", files[0].size = 10;      // turned off; that alone counts up nothing
        clock_ms += 1000;
        CHECK(!cat_coop_kept_out_next());
        file_is(0, "enabled.txt", "lua-never\n");
        mods[at("lua-never")].unmet = 1, gen++;                 // left out by its mod.json: it won't start
        CHECK(!cat_coop_kept_out_next());
        mods[at("lua-never")].unmet = 0, gen++;
        CHECK(cat_coop_kept_out_next());
        held = 1, clock_ms += 1000;                             // the list is there and can't be read: as it last was
        CHECK(cat_coop_kept_out_next());
        held = 0, files[0].text = NULL, clock_ms += 1000;       // no list
        CHECK(!cat_coop_kept_out_next());
    } else if (!strcmp(what, "coop-lua")) {    // by mod.json, and by mod.ini
        lua_ids[0] = "lua-never", lua_count = 1;
        CHECK(cat_coop_kept_out());
        lua_count = 0, lua_changes++;
        CHECK(!cat_coop_kept_out());
        file_is(0, "lua-plain/mod.ini", "id=lua-plain\napi=1\ncoop=never\n");
        lua_ids[0] = "lua-plain", lua_count = 1, lua_changes++;
        CHECK(cat_coop_kept_out());
        mods[at("lua-plain")].unmet = ROMFS_MOD_ROOM, lua_changes++;   // a room is asked for while it runs, and its view changed: it runs on
        CHECK(cat_coop_kept_out());
        lua_waits = 1, lua_changes++;                                  // one that the room keeps out doesn't stop the room
        CHECK(!cat_coop_kept_out());
        file_is(1, "enabled.txt", "lua-plain\n");
        clock_ms += 1000;
        CHECK(cat_coop_kept_out_next());                               // it runs at the next start
    } else if (!strcmp(what, "coop-known")) {
        set("fhav6x-tweaks.multiguns", 1);     // by its folder's name, with no library.ini
        CHECK(cat_coop_kept_out() && !cat_cheats_running());
        set("fhav6x-tweaks.multiguns", 0), set("fhav6x-tweaks.probe", 1);
        CHECK(cat_coop_kept_out() && cat_cheats_running());
        set("fhav6x-tweaks.probe", 0), set("entry.part", 1);
        static const struct { const char *ini; int out, cheats; } t[] = {
            {"name = X\nsource = library\n", 0, 0},
            {"name = X\nsource = library\ncoop = never\n", 1, 0},                         // written at the install from the library's entry
            {"group = fhav6x-tweaks\r\npart = all\r\n", 1, 1},                           // the folder has another name
            {"group = fhav6x-tweaks\npart = missions\nincludes = \n", 1, 0},
            {"source = https://www.nexusmods.com/xenobladechroniclesx/mods/10\n", 1, 0},   // a part we don't know
            {"source = https://nexusmods.com/xenobladechroniclesx/mods/10?tab=files\n", 1, 0},
            {"source = https://www.nexusmods.com/xenobladechroniclesx/mods/101\n", 0, 0},
            {"source = https://example.org/nexusmods.com/xenobladechroniclesx/mods/10\n", 0, 0},
            {"name = Mine\nkind = romfs\nsource = merge\n", 1, 0},                       // it may hold one
            {"", 0, 0},
        };
        for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
            file_is(0, "entry.part/library.ini", t[i].ini);
            if (cat_coop_kept_out() != t[i].out || cat_cheats_running() != t[i].cheats) printf("library.ini %d\n", (int)i);
            CHECK(cat_coop_kept_out() == t[i].out && cat_cheats_running() == t[i].cheats);
        }
        char names[CAT_LINE];
        cat_known_parts("fhav6x-tweaks", CAT_TRAIT_CHEATS, names, sizeof names);
        CHECK(!strcmp(names, "Probe tweak, Treasure sensor up"));   // All tweaks is not offered
        cat_known_parts("fhav6x-tweaks", CAT_TRAIT_CHEATS, names, 14);
        CHECK(!strcmp(names, "Probe tweak"));
        cat_known_parts("other", CAT_TRAIT_CHEATS, names, sizeof names);
        CHECK(!names[0] && !cat_known_entry("other") && cat_known_entry("fhav6x-tweaks") == (CAT_TRAIT_CHEATS | CAT_TRAIT_NO_COOP));
    } else if (!strcmp(what, "coop-by-hand")) {
        static char body[24005];               // the size of the probe part's file, other bytes: a table of somebody else's
        memset(body, ' ', 24004);
        file_is(0, "by-hand/romfs/bdat/common/ITM_BeaconList.json", body);
        set("by-hand", 1);
        CHECK(!cat_coop_kept_out() && !cat_cheats_running());
        int r = reads;
        gen++;
        CHECK(!cat_coop_kept_out() && reads - r <= 3);   // mod.json, mod.ini, library.ini: the big file was looked at once
        known_file = 1;
        file_is(0, "by-hand/romfs/mod/bdat/common/ITM_BeaconList.json", body);   // the other layout, and now the listed file
        CHECK(cat_coop_kept_out() && cat_cheats_running());
    } else if (!strcmp(what, "coop-unread")) {   // a mod nobody can read doesn't close co-op, one that can be still does
        unreadable = "plain";
        set("plain", 1);
        CHECK(!cat_coop_kept_out());
        set("never", 1);
        CHECK(cat_coop_kept_out());
    } else return 2;
    printf("%s: %d checks, %d failed\n", what, checks, failed);
    return failed != 0;
}
