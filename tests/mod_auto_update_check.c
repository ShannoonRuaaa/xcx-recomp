// A look of runtime/mod_auto_update.c on a made-up mods folder and library, for tests/mod_auto_update_test.py. The library's code and what
// stands in for the rest of the game are tests/mod_library_scan.c's, linked in (its main is scan_main there).
//
//   mod_auto_update_check.exe <record file> <unix time>
//   mod_auto_update_check.exe would <folder>          what the next start says of it, and what the game does now, with no library made of any .wasm yet
//   mod_auto_update_check.exe wanted <driven: 0|1>    whether such a start has updates by themselves
//
// Prints the log ("log ..."), the addresses asked for ("fetched ...") and, at the end, the installed mods as the catalog would show them
// ("row <id> <version> <waits><version that waits> <update> <on>").
//   XCX_TEST_SETTING=off          Check for updates is off: ends once the thread has only waited for a while ("only waited")
//   XCX_TEST_OFF_WHEN=<file>      it is turned off once there is such a file
//   XCX_TEST_PLAYER=<end of an address>|<install, remove, back, stay, on or off> <id>    the player does that while such a file downloads,
//                                 once; "setting off" turns Check for updates off; with "put" for the address: just before the update is put in
//                                 its place for the next start
//   XCX_TEST_UNREADABLE=<text>    what the game looks at can't be read, for a mod whose mod.json has the text
//   XCX_TEST_REFUSED=<text>       the mod state refuses a mod.json that has the text
//   XCX_TEST_OFFLINE_FIRST=1      the catalog was opened before, without a connection; what it says of that, before and after ("menu ...")
//   XCX_TEST_CATALOG=1            says at the end what the look ahead of the data tables knows, before and after the catalog is opened
//   XCX_TEST_KILL=<end of an address>    the game ends then
#include "../runtime/platform/platform.h"
static void test_sleep(unsigned ms);
#define plat_sleep_ms test_sleep
#include "../runtime/host.h"
#include "../runtime/romfs_mods.h"
#define rt_world_loaded() 1
static void test_event(const char *at);
static int test_would(const char *folder, char *why, size_t cap, int *later);
#define romfs_mods_would test_would
#include "../runtime/mod_library.h"
static int test_put(const char (*ids)[65], int n) {
    test_event("put");
    return modlib_quiet_wait(ids, n);
}
#define modlib_quiet_wait test_put
static const char *test_refuses(const char *id) {   // it reads every file of the mod
    printf("read %s\n", id);
    return modlib_quiet_refuses(id);
}
#define modlib_quiet_refuses test_refuses
#include "../runtime/mod_auto_update.c"
#undef plat_sleep_ms
#undef rt_world_loaded
#undef romfs_mods_would
#undef modlib_quiet_wait
#undef modlib_quiet_refuses
#include "ui_text.h"

extern void (*test_on_fetch)(const char *url);
static int64_t g_now;
static int g_sleeps;

static void test_sleep(unsigned ms) {
    if (upd_check_off() && ++g_sleeps > 200) puts("only waited"), exit(0);
    plat_sleep_ms(ms > 5 ? 5 : ms);
}
int64_t upd_now(void) { return g_now; }
static int g_off;
bool upd_check_off(void) {
    const char *when = getenv("XCX_TEST_OFF_WHEN");
    if (when && plat_file_exists(when)) g_off = 1;
    return g_off;
}
bool upd_launcher(void) { return getenv("RECOMPLAUNCHER") != NULL; }
void upd_installed(char *out, size_t n) { const char *v = getenv("XCX_TEST_GAME"); snprintf(out, n, "%s", v ? v : "0.4.0"); }
int rt_second_copy(void) { return getenv("XCX_TEST_SECOND") != NULL; }
int test_key_set(const char *name) { return getenv(name) != NULL; }
const char *test_key(const char *name) { return getenv(name); }
int gfx_shader_prepare_progress(int64_t *done, int64_t *total) { *done = *total = 0; return 0; }
int cat_builtin_picture(const char *name, const unsigned char **data, size_t *size) { (void)name, (void)data, (void)size; return 0; }
int cat_remote_path(const char *id, const char *rel, char *out, size_t cap) { (void)id, (void)rel, (void)out, (void)cap; return 0; }
int cat_source_file(int row, const char *rel, char *out, size_t cap) { (void)row, (void)rel, (void)out, (void)cap; return 0; }
const CatRow *cat_row(int i) { (void)i; return NULL; }
const char *menu_text(UiTextId id) { (void)id; return ""; }

static int ends(const char *s, const char *tail, size_t m) { return strlen(s) >= m && !strncmp(s + strlen(s) - m, tail, m); }
static int test_would(const char *folder, char *why, size_t cap, int *later) {
    char path[4300];
    const char *word = getenv("XCX_TEST_UNREADABLE");
    const int no = romfs_mods_would(folder, why, cap, later);
    snprintf(path, sizeof path, "%s/%s/mod.json", romfs_mods_dir(), folder);
    char *text = word ? (char *)plat_file_read(path, &(uint64_t){0}) : NULL;
    if (text && strstr(text, word)) *later = 1;
    free(text);
    return no;
}
int mod_manifest_look(const char *folder, ModManifest *m) {
    char path[4300];
    const char *word = getenv("XCX_TEST_REFUSED");
    (void)m;
    snprintf(path, sizeof path, "%s/%s/mod.json", romfs_mods_dir(), folder);
    char *text = (char *)plat_file_read(path, &(uint64_t){0});
    const int read = !text ? 0 : word && strstr(text, word) ? -1 : 1;
    free(text);
    return read;
}
static int not_made(const char *dir, char *why, size_t cap) {   // RomfsModsBuilder's state
    snprintf(why, cap, "%s is still being made ready", dir);
    return 1;
}
static RomfsModsWaits g_waits;
void test_next_waits(RomfsModsWaits fn) { g_waits = fn; }   // mod_library.c's romfs_mods_next_waits
static void on_fetch(const char *url) {
    const char *kill = getenv("XCX_TEST_KILL");
    if (kill && ends(url, kill, strlen(kill))) fflush(stdout), _Exit(77);
    test_event(url);
}
static void test_event(const char *url) {
    static int done;
    const char *player = getenv("XCX_TEST_PLAYER"), *cut = player ? strchr(player, '|') : NULL;
    if (!cut || done || !ends(url, player, (size_t)(cut - player))) return;
    done = 1;
    char verb[16], id[65];
    sscanf(cut + 1, "%15s %64s", verb, id);
    printf("player %s %s\n", verb, id);
    if (!strcmp(verb, "setting")) g_off = 1;
    else if (!strcmp(verb, "on") || !strcmp(verb, "off")) modlib_set_enabled(id, verb[1] == 'n');
    else if (!strcmp(verb, "install")) {
        char one[1][65];
        snprintf(one[0], sizeof one[0], "%s", id);
        printf("taken %d\n", modlib_install_set((const char (*)[65])one, 1) != 0);
    } else if (!strcmp(verb, "remove")) modlib_remove(id);
    else if (!strcmp(verb, "back")) modlib_back(id);
    else if (!strcmp(verb, "stay")) modlib_unwait(id);
}

static void catalog_read(void) {   // as the catalog, until its reading of the list is over
    ModLibStatus st;
    do modlib_status(&st), plat_sleep_ms(5); while (st.state != MODLIB_IDLE);
    printf("menu %d \"%s\"\n", st.index_reason, st.last_message);
}
static void set_env(const char *name, const char *value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    mod_boot_off_now = getenv("XCX_TEST_WITHOUT") != NULL;
    if (!strcmp(argv[1], "wanted")) return printf("wanted %d\n", wanted(atoi(argv[2]))), 0;
    if (!strcmp(argv[1], "would")) {
        static const RomfsModsBuilder maker = {.state = not_made};
        char why[ROMFS_MOD_WHY];
        int later;
        romfs_mods_builder(&maker);
        const int next = romfs_mods_would(argv[2], why, sizeof why, &later), now = romfs_mods_unmet(argv[2], why, sizeof why);
        return printf("next %d now %d\n", next, now == ROMFS_MOD_BUILDING), 0;
    }
    test_on_fetch = on_fetch;
    g_off = getenv("XCX_TEST_SETTING") != NULL;
    settle_seconds = 2;
    g_now = atoll(argv[2]);
    Record *r = calloc(1, sizeof *r);
    snprintf(r->path, sizeof r->path, "%s", argv[1]);
    char *serve = strdup(getenv("XCX_TEST_SERVE"));
    if (getenv("XCX_TEST_OFFLINE_FIRST")) set_env("XCX_TEST_SERVE", "nowhere"), catalog_read(), set_env("XCX_TEST_SERVE", serve);
    watch(r);
    if (getenv("XCX_TEST_OFFLINE_FIRST")) catalog_read();
    ModLibRow *row;
    if (getenv("XCX_TEST_CATALOG")) {
        RomfsModsWait waits[8];
        static ModLibView v;
        printf("catalog %d", g_waits != NULL);
        modlib_snapshot(&v);
        const int n = g_waits ? g_waits(waits, 8, NULL) : 0;
        for (int i = 0; i < n; i++) printf(" %s", waits[i].folder);
        puts("");
        catalog_read();
    }
    while (!modlib_quiet_begin(NULL)) plat_sleep_ms(5);   // the player's job is over
    int any;
    if (getenv("XCX_TEST_PLAYER")) modlib_quiet_look(&any);   // what the catalog would read next
    modlib_quiet_end();
    const int n = modlib_quiet_rows(&row);
    for (int i = 0; i < n; i++)
        if (row[i].installed) printf("row %s %s %d%s %d %d\n", row[i].id, row[i].have_version, row[i].waits, row[i].wait_version, row[i].update, row[i].enabled);
    free(row);
    return 0;
}
