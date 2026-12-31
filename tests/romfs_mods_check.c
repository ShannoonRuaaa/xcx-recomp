// runtime/romfs_mods.c's "what changed since start-up" on its own, for tests/romfs_mods_test.py, which makes a mods
// folder (XCX_MOD_DIR) with mods a and b, each with a copy of bdat/x.bdat, both on. The game reading the table is
// romfs_mod_file; the Mods tab looking at the files is romfs_mods_check_files. Placement files (gimmick/...) are
// claimed only when the combine (a stub here) serves one, or a mod has the file whole. Checks that mod files are looked at
// only after a list change and when the Mods tab asks (never on the game's own timer), that one look serves every
// row, that the catalog's romfs_mods_next waits until the files have stayed put, and that a merge made
// ahead isn't made again and again. Then the rules between file patches and whole copies (the test's mods hold f/...; a above b), the other parts'
// claims on the archive's lookups (twenty parts, any number; asked when no mod has a file, and when no mod has any file
// at all), the world raster's paint files, and which avatar_beard_hooks_built is linked (ROMFS_CHECK_BEARD_HOOKS=1:
// tests/romfs_mods_test.py links the check with the one gen.py writes into main_table.c). Prints "ok <checks>" or a FAIL line per check that fails.
#include <stdarg.h>
#include "../runtime/romfs_mods.c"

static char logged[65536];   // every log line since the check last cleared it, one per line
// the last of the log's lines about patches of placement files
static char gimk_patch_line[600];
void rt_log(const char *fmt, ...) {
    char line[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (strstr(line, "patch(es) of placement files")) snprintf(gimk_patch_line, sizeof gimk_patch_line, "%s", line);
    size_t used = strlen(logged);
    if (used + strlen(line) + 2 < sizeof logged) {
        strcat(logged, line);
        strcat(logged, "\n");
    }
}
void rt_mods_shutdown(void) {}   // the platform file's exit path
// the test hooks are off here (XCX_ROMFS_TRACE's call sits behind TEST_HOOKS_ON())
int g_test_hooks;
void test_romfs_trace(const char *key) { (void)key; }

// No game archive: data tables two mods have are served from the top mod, as when they can't be merged. What the
// last call was asked to merge is kept, for the raster's checks.
static char served_key[200], served_json[4][2][300];
static int served, served_n, served_full[4], served_njson[4], served_nfallback[4];   // served: calls so far
int bdat_merge_serve(const char *mount, const char *key, const BdatModFiles *mods, int n, char *out, size_t cap) {
    (void)mount; (void)out; (void)cap;
    served++;
    snprintf(served_key, sizeof served_key, "%s", key);
    served_n = n;
    for (int k = 0; k < n && k < 4; k++) {
        served_full[k] = mods[k].full != NULL;
        served_njson[k] = mods[k].njson;
        served_nfallback[k] = mods[k].nfallback;
        for (int x = 0; x < mods[k].njson && x < 2; x++)
            snprintf(served_json[k][x], sizeof served_json[k][x], "%s", mods[k].json[x]);
    }
    return 0;
}
// Requirements (runtime/mod_state.c's mod_requires_unmet) stand in: mod needy needs "globe", on while globe_on; mod
// badlist's requires is not a list of names (2, whatever is on).
static int globe_on, caps_late;   // caps_late: the boot hasn't registered the build's capabilities yet
int mod_capabilities_ready(void) { return !caps_late; }
int mod_requires_unmet(const char *folder, char *why, size_t cap) {
    int unmet = !strcmp(folder, "badlist") ? 2 : !strcmp(folder, "needy") && !globe_on;
    if (why && cap) snprintf(why, cap, "%s", unmet == 1 ? "globe" : "");
    return unmet;
}
extern int looks, in_room, room_opens, room_gap, for_coop;   // tests/mod_room_stub.c: a co-op room, and a mod that isn't for co-op, alone
static int maker_says, again_asked;
static int maker_state(const char *dir, char *why, size_t cap) {
    const int s = strstr(dir, "/made") ? maker_says : 0;
    snprintf(why, cap, "%s", s == 1 ? "wait" : s ? "it is broken" : "");
    return s;
}
static void maker_again(const char *dir) { again_asked += strstr(dir, "/made") != NULL; }
// Numbers (runtime/mod_strict.c's mod_strict_refused) stand in: mod numbered has one; mod waits needs the game's tables
// to tell, which are there once game_there is set.
static int game_there, strict_asked, slow;   // slow: 1 takes a while over mod waits; 2 it is at it
int mod_strict_refused(const char *folder, char *why, size_t cap, int *later) {
    int bad = !strcmp(folder, "numbered") || (!strcmp(folder, "waits") && game_there);
    strict_asked++;
    if (slow && !strcmp(folder, "waits")) {
        __atomic_store_n(&slow, 2, __ATOMIC_RELEASE);   // being looked at
        plat_sleep_ms(200);
    }
    if (later) *later = !strcmp(folder, "waits") && !game_there;
    if (why && cap) snprintf(why, cap, "%s", bad ? "mod.json: region \"isle\": leave \"id\" out" : "");
    return bad;
}
// All or nothing (runtime/mod_whole.c's mod_whole_refused) stands in: mod oldgame names another game version; mod
// unfit is all or nothing with a file that doesn't fit, which only a look at its files (the rebuild's) tells.
static int whole_files_asked;
const char *mod_whole_game_version(void) { return "2.0.0"; }
int mod_whole_reason(int unmet, const char *why, char *out, size_t cap) {   // as runtime/mod_whole.c says it
    if (unmet == ROMFS_MOD_VERSION) snprintf(out, cap, "made for game version %s; this game is 2.0.0", why);
    else if (unmet == ROMFS_MOD_UNFIT) snprintf(out, cap, "all or nothing, and not all of it fits: %s", why);
    else if (unmet == ROMFS_MOD_BUILDING || unmet == ROMFS_MOD_UNBUILT || unmet == ROMFS_MOD_ROOM) snprintf(out, cap, "%s", why);
    else return 0;
    return 1;
}
int mod_whole_refused(const char *folder, char *why, size_t cap, int *later, int files) {
    if (later) *later = 0;
    whole_files_asked += files && !strcmp(folder, "unfit");
    int v = !strcmp(folder, "oldgame") ? MOD_WHOLE_VERSION : files && !strcmp(folder, "unfit") ? MOD_WHOLE_FILES : 0;
    if (why && cap) snprintf(why, cap, "%s", v == MOD_WHOLE_VERSION ? "9.9.9"
                                             : v ? "romfs/a/b.dat.xpatch: made from another copy of the file" : "");
    return v;
}
// Placement files: combined (a made-up path) only for the location file, as if the others could not be; what the
// combine was given is kept for the checks.
static int whole_calls, whole_n, whole_full, whole_json;
static char whole_key[200], whole_file[300];   // the key asked for, and the first JSON file given
int bdat_merge_serve_whole(const char *mount, const char *key, const BdatModFiles *mods, int n, char *out,
                           size_t cap) {
    (void)mount;
    whole_calls++;
    whole_n = n;
    whole_full = whole_json = 0;
    snprintf(whole_key, sizeof whole_key, "%s", key);
    snprintf(whole_file, sizeof whole_file, "%s", n && mods[0].njson ? mods[0].json[0] : "");
    for (int k = 0; k < n; k++) {
        whole_full += mods[k].full != NULL;
        whole_json += mods[k].njson;
    }
    if (!strstr(key, "locationdata")) return 0;
    snprintf(out, cap, "combined/%s", key);
    return 1;
}
// No mod.json hand-out here (runtime/mod_ids.c): only moved_mod's numbers move, of the kinds asked last.
static const char *moved_mod;
static uint32_t moved_asked;
int mod_ids_moved(const char *mod, uint32_t kinds) {
    moved_asked = kinds;
    return moved_mod && !strcmp(mod, moved_mod) && (kinds >> BDAT_ID_REGION & 1u);
}
// Region sets by name: mods a and b both call one "ashen"; a's got 20000, b's 20001.
int mod_ids_set_of(uint32_t number, char *folder, size_t fcap, char *name, size_t ncap) {
    if (number != 20000 && number != 20001) return 0;
    snprintf(folder, fcap, "%s", number == 20000 ? "a" : "b");
    snprintf(name, ncap, "ashen");
    return 1;
}
void mod_ids_sets_start(void) {}
// Variants (runtime/mod_state.c's mod_state_variants) stand in: mods va's and vb's picked ones,
// "<folder>[,<folder>...]" in mod.json's order; "!" one can't be used (judge left the mod out, so here only a mod.json changed since).
static const char *picked;
int mod_state_variants(const char *folder, char (*romfs)[MOD_VARIANT_PATH], int cap, char *why, size_t wcap) {
    if (why && wcap) why[0] = 0;
    if ((strcmp(folder, "va") && strcmp(folder, "vb")) || !picked) return 0;
    if (!strcmp(picked, "!")) {
        snprintf(why, wcap, "variant variants/hard: its settings page has no field level");
        return -1;
    }
    int n = 0;
    for (const char *p = picked; *p && n < cap;) {
        const char *e = strchr(p, ',');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        snprintf(romfs[n++], MOD_VARIANT_PATH, "%.*s", (int)len, p);
        p += len + (e != NULL);
    }
    return n;
}
int mod_state_variant_dir(const char *dir, const char *folder, const char *romfs) {
    char path[1400];
    snprintf(path, sizeof path, "%s/%s/%s", dir, folder, romfs);
    return plat_fs_kind(path) == PLAT_FS_DIR;
}
// No row waits for where its table ends here (runtime/mod_ids.c, mod_ids_rows_waiting): nothing is settled.
int mod_ids_rows_waiting(const char *mod, uint32_t *tables, int cap) {
    (void)mod; (void)tables; (void)cap;
    return 0;
}
uint32_t bdat_merge_name_hash(const char *s, size_t n) {
    (void)s; (void)n;
    return 0;
}
int bdat_merge_settle_rows(const char *mount, const char *key, const BdatModFiles *mods, int n, uint32_t *tables,
                           uint32_t *ends_out, int *nt, int cap) {
    (void)mount; (void)key; (void)mods; (void)n; (void)tables; (void)ends_out; (void)nt; (void)cap;
    return 1;
}
// A setting read at the start (runtime/mod_state.c): mod a's "level", 1 at this start, setting_now at the next.
static int setting_now = 1;
static _Thread_local int asks_next;
void mod_state_ask_next(int on) { asks_next = on; }
BdatSetting *mod_state_setting_values(const char *folder, int *n) {
    *n = !strcmp(folder, "a");
    BdatSetting *v = *n ? malloc(sizeof *v) : NULL;
    if (v) *v = (BdatSetting){"level", asks_next ? setting_now : 1, 0, 9};
    return v;
}
static uint32_t pages_version;
uint32_t mod_data_pages_version(void) { return pages_version; }
// The versions that wait (runtime/mod_library.c): b's, in .queue/<waits>/b.
static const char *waits;
static uint64_t waits_stamp;
static int waiting(RomfsModsWait *out, int cap, uint64_t *stamp) {
    if (stamp) *stamp = waits_stamp;
    if (!waits || !out || !cap) return 0;
    snprintf(out->id, sizeof out->id, "b");
    snprintf(out->folder, sizeof out->folder, ".queue/%s/b", waits);
    out->mark = 1;
    return 1;
}
static int prepared;   // merges made ahead (romfs_mods_next)
static int prepare_slow;   // each takes a while
static int preparing;      // how many have begun
static char prepare_said[600];   // the last one's mods, "<id>=<its whole copy, below the mods folder> " each, and the setting
int bdat_merge_prepare(const char *mount, const char *key, const BdatModFiles *mods, int n) {
    (void)mount; (void)key;
    __atomic_add_fetch(&preparing, 1, __ATOMIC_RELEASE);
    size_t w = 0;
    for (int k = 0; k < n && w < sizeof prepare_said; k++)
        w += (size_t)snprintf(prepare_said + w, sizeof prepare_said - w, "%s=%s ", mods[k].id,
                              mods[k].full ? mods[k].full + strlen(romfs_mods_dir()) + 1 : "-");
    int ns = 0;
    BdatSetting *v = mod_state_setting_values("a", &ns);
    if (v && w < sizeof prepare_said) snprintf(prepare_said + w, sizeof prepare_said - w, "level %d", v->value);
    free(v);
    if (prepare_slow) plat_sleep_ms(400);
    __atomic_add_fetch(&prepared, 1, __ATOMIC_RELAXED);
    return 1;
}
void bdat_merge_next_clear(void) {}

int cfg_bool(const char *name) { (void)name; return 0; }
void cfg_set(const char *name, const char *value) { (void)name; (void)value; }
int cfg_save(void) { return 1; }
static const char *mounted = "rom";   // "": the game has not mounted its RomFS yet
const char *romfs_mount_name(void) { return mounted; }
// simulated online's own text file (sim_text.c): not one this test looks up
int sim_text_wanted(const char *key) { (void)key; return 0; }
int sim_text_language(const char *key) { (void)key; return -1; }
int sim_text_serve(const char *key, const char *mount, const char *base, char *out, size_t cap) {
    (void)key; (void)mount; (void)base; (void)out; (void)cap;
    return 0;
}
int map_overlay_claims(const char *key) { (void)key; return 0; }   // no map pieces in this test
// File patches (runtime/file_patch.c) stand in: one whose key holds "fail" can't be served (made from another copy);
// the others serve "patched:<mod>:<key>". The lower patches left out of the last call are kept.
static int patch_lower = -1, patch_fails;   // patch_fails: every patch can't be served
void file_patch_forget(void) {}
int file_patch_serve(const char *key, const char *patch_host, const char *mod, int lower, char *out, size_t cap) {
    (void)patch_host;
    patch_lower = lower;
    if (patch_fails || strstr(key, "fail")) return 0;
    snprintf(out, cap, "patched:%s:%s", mod, key);
    return 1;
}

static int checks, failures;
static void verify(int yes, const char *what) {
    ++checks;
    if (!yes) {
        ++failures;
        printf("FAIL %s\n", what);
    }
}

#define PART(n) static int part##n(const char *key) { return !strcmp(key, "part" #n); }
PART(0) PART(1) PART(2) PART(3) PART(4) PART(5) PART(6) PART(7) PART(8) PART(9)
PART(10) PART(11) PART(12) PART(13) PART(14) PART(15) PART(16) PART(17) PART(18) PART(19)
// the game asking the archive for a file
static void asks(const char *path) { romfs_mod_declines(77, (uint64_t)(uintptr_t)path); }

static int (*const parts[])(const char *) = {part0, part1, part2, part3, part4, part5, part6, part7, part8, part9,
                                             part10, part11, part12, part13, part14, part15, part16, part17, part18,
                                             part19};

static void put(const char *rel, const char *text) {   // a file under the mods folder, written whole
    char path[4200];
    snprintf(path, sizeof path, "%s/%s", getenv("XCX_MOD_DIR"), rel);
    char *slash = strrchr(path, '/');   // its folder made first (the raster's paint files are in new ones)
    *slash = 0;
    plat_file_mkdir_p(path);
    *slash = '/';
    plat_file_write_atomic(path, text, strlen(text));
}

static void reads_another_file(void *arg) {
    char out[ROMFS_MOD_PATH_CAP];
    (void)arg;
    romfs_mod_file("rom:/f/nobodys.bin", out, sizeof out);
}
static void game_reads(void) {   // the game opening a file now and then: maybe_reload's 0.5 s check runs at once
    char out[ROMFS_MOD_PATH_CAP];
    __atomic_store_n(&next_check_ms, 0, __ATOMIC_RELAXED);
    romfs_mod_file("rom:/bdat/x.bdat", out, sizeof out);
}

static void wait_merge(void) {
    for (int i = 0; i < 500 && __atomic_load_n(&ahead_busy, __ATOMIC_ACQUIRE); i++) plat_sleep_ms(10);
}

// ---- many mods on at once: the first ROMFS_MODS_MAX of the list count, one past them is left out and said so

static int list_has(const char *text) {   // romfs-enabled.txt holds exactly text
    char path[4200];
    uint64_t n = 0;
    snprintf(path, sizeof path, "%s/romfs-enabled.txt", getenv("XCX_MOD_DIR"));
    char *got = (char *)plat_file_read(path, &n);
    int same = got && n == strlen(text) && !memcmp(got, text, (size_t)n);
    free(got);
    return same;
}

static int status_has(const char *line) {
    char path[4200];
    uint64_t n = 0;
    snprintf(path, sizeof path, "%s/mod-status.txt", getenv("XCX_MOD_DIR"));
    char *got = (char *)plat_file_read(path, &n);
    int has = got && strstr(got, line) != NULL;
    free(got);
    return has;
}

// The list with mods 1 to n on, "m001" the top one, comments among them; without the mod skip (0: none).
static void many_list(char *text, size_t cap, int n, int skip) {
    size_t w = (size_t)snprintf(text, cap, "# the top mod wins\n");
    for (int k = 1; k <= n; k++) {
        if (k % 50 == 0) w += (size_t)snprintf(text + w, cap - w, "# after %d\n", k - 1);
        if (k != skip) w += (size_t)snprintf(text + w, cap - w, "m%03d\n", k);
    }
}

static void many_mods(void) {
    static char ids[2 * ROMFS_MODS_MAX][65], text[LIST_CAP * 2], want[LIST_CAP];
    char out[ROMFS_MOD_PATH_CAP], rel[200], why[200];
    enum { MOST = ROMFS_MODS_MAX, ALL = MOST + 1 };
    for (int k = 1; k <= ALL; k++) {
        snprintf(rel, sizeof rel, "m%03d/romfs/many/own%03d.bin", k, k);
        put(rel, "own");
        snprintf(rel, sizeof rel, "m%03d/romfs/many/shared.bin", k);
        put(rel, "shared");
        snprintf(rel, sizeof rel, "m%03d/romfs/bdat/many.bdat", k);
        put(rel, "a table");
    }
    static const int counts[] = {32, 33, 64, 65, MOST, ALL};
    for (size_t c = 0; c < sizeof counts / sizeof *counts; c++) {
        int n = counts[c], loaded = n < MOST ? n : MOST;
        char what[120];
        many_list(text, sizeof text, n, 0);
        put("romfs-enabled.txt", text);
        logged[0] = 0;
        romfs_mods_reload();
        game_reads();
        int own = 0;
        for (int k = 1; k <= n; k++) {
            char path[80], tail[80];
            snprintf(path, sizeof path, "rom:/many/own%03d.bin", k);
            snprintf(tail, sizeof tail, "/m%03d/romfs/many/own%03d.bin", k, k);
            own += romfs_mod_file(path, out, sizeof out) && ends(out, tail);
        }
        snprintf(what, sizeof what, "%d mods on: the own file of each of the first %d is served, not of more", n, loaded);
        verify(own == loaded, what);
        snprintf(what, sizeof what, "%d mods on: the top one's shared file is served", n);
        verify(romfs_mod_file("rom:/many/shared.bin", out, sizeof out) && ends(out, "/m001/romfs/many/shared.bin"), what);
        snprintf(what, sizeof what, "%d mods on: a merged file is made from every loaded one", n);
        verify(romfs_mod_file("rom:/bdat/many.bdat", out, sizeof out) && served_n == loaded, what);
        int m = romfs_mods_enabled(ids, 2 * MOST), order_ok = m == loaded;
        for (int k = 0; k < m; k++) order_ok &= atoi(ids[k] + 1) == k + 1;
        snprintf(what, sizeof what, "%d mods on: the loaded ones, in the list's order", n);
        verify(order_ok, what);
        m = romfs_mods_priority(ids, 2 * MOST);
        order_ok = m == n;
        for (int k = 0; k < m; k++) order_ok &= atoi(ids[k] + 1) == k + 1;
        snprintf(what, sizeof what, "%d mods on: the Mods tab lists every one, in order", n);
        verify(order_ok, what);
        snprintf(what, sizeof what, "%d mods on: the list's text is untouched", n);
        verify(list_has(text), what);
        snprintf(what, sizeof what, "%d mods on: only one past the most is left out, and the log says so", n);
        verify(!strstr(logged, "left out") == (n <= MOST), what);
    }
    // the 257th: its verdict, the log, mod-status.txt
    verify(romfs_mods_unmet("m256", why, sizeof why) == 0 && romfs_mods_unmet("m257", why, sizeof why) == ROMFS_MOD_OVER &&
               strstr(why, "256 mods of game files are on above it") && !romfs_mods_not_applied(ROMFS_MOD_OVER),
           "the last of the first 256 is loaded, the next one's verdict says why it is not");
    verify(strstr(logged, "romfs mods: m257 left out: 256 mods of game files are on above it, the most at once") != NULL,
           "the log names it");
    verify(status_has("m256\tapplied\t\n") && status_has("m257\tleft out\t256 mods of game files are on above it, the most at once\n"),
           "mod-status.txt has both");
    verify(romfs_mods_unmet("not-listed", NULL, 0) == 0, "a mod that is not on is not past the most");
    // turned off and on again: the place comes back, the comments stay, and the 257th is loaded meanwhile
    many_list(want, sizeof want, ALL, 200);
    verify(romfs_mods_set("m200", 0) && list_has(want), "one turned off: its line alone goes");
    game_reads();
    verify(romfs_mod_file("rom:/many/own257.bin", out, sizeof out) && !romfs_mods_unmet("m257", NULL, 0) &&
               !romfs_mod_file("rom:/many/own200.bin", out, sizeof out),
           "one turned off above it: the 257th is loaded");
    verify(!status_has("left out"), "and mod-status.txt no longer names it");
    verify(romfs_mods_set("m200", 1) == 1 && romfs_mods_priority(ids, 2 * MOST) == ALL && !strcmp(ids[199], "m200"),
           "turned on again: back in its place");
    // a profile's order: the named mods share out the lines they have; comments and the others keep theirs
    {
        static const char want_order[][65] = {"m004", "not-listed", "m002", "m001", "m004"};
        put("romfs-enabled.txt", "# top\nm001\nm002\n# between\nm003\nm002\nm004\n");
        verify(romfs_mods_set_order(want_order, 5) == 1 && list_has("# top\nm004\nm002\n# between\nm003\nm002\nm001\n"),
               "a profile's order: into the lines those mods had, of one listed twice the first");
        verify(romfs_mods_set_order(want_order, 5) == -1, "in that order already: nothing written");
        verify(romfs_mods_start_rank("not-listed") == -1, "a mod that wasn't on at the start has no place in that list");
        verify(romfs_mods_set_order(want_order, 0) == -1, "no order: nothing written");
    }
    // moved to a place, in one write: the others keep their order, comments their lines
    {
        static const char start[] = "# top\nm001\nm002\n# between\ngone\nm003\nm004\n";   // "gone": no folder in mods/
        put("romfs-enabled.txt", start);
        verify(romfs_mods_move_to("m003", 0) == 1 && list_has("# top\nm003\nm001\n# between\nm002\ngone\nm004\n"), "moved to the top");
        verify(strstr(logged, "romfs mods: m003 moved from place 4 to 1 in the priority list from the menu\n") != NULL, "the log says from where to where");
        verify(romfs_mods_move_to("m003", 3) == 1 && list_has(start), "and back: the list is as it was, the mod that isn't installed too");
        verify(romfs_mods_move_to("m001", 4) == 1 && list_has("# top\nm002\ngone\n# between\nm003\nm004\nm001\n"), "moved to the end");
        verify(romfs_mods_priority(ids, 2 * MOST) == 5 && !strcmp(ids[1], "gone") && !strcmp(ids[4], "m001"), "the places are those the page lists");
        verify(romfs_mods_move_to("m001", 4) == -1 && romfs_mods_move_to("m001", 99) == -1 && romfs_mods_move_to("m002", -3) == -1,
               "there already, or past an end it stands at: nothing written");
        verify(romfs_mods_move_to("m005", 0) == -1 && list_has("# top\nm002\ngone\n# between\nm003\nm004\nm001\n"),
               "a mod that is not listed any more: nothing written");
        put("romfs-enabled.txt", "m001\nm002\nm001\nm003\nm004\n");
        verify(romfs_mods_move_to("m001", 3) == 1 && romfs_mods_priority(ids, 2 * MOST) == 4 && !strcmp(ids[0], "m002") &&
                   !strcmp(ids[1], "m003") && !strcmp(ids[2], "m004") && !strcmp(ids[3], "m001"),
               "a mod listed twice lands where it was put");
        put("romfs-enabled.txt", "m001\n");
        verify(romfs_mods_move_to("m001", 1) == -1, "one mod: nowhere to go");
    }
    // moved up past one: that one is the 257th now
    put("romfs-enabled.txt", text);
    verify(romfs_mods_move_to("m257", 255) == 1, "the 257th moved up");
    game_reads();
    verify(!romfs_mods_unmet("m257", NULL, 0) && romfs_mods_unmet("m256", NULL, 0) == ROMFS_MOD_OVER,
           "it is loaded, and the one it passed is not");
    // a mod left out for its own reason, and a line listed twice: the first counts among the first 256, the second doesn't
    size_t w = (size_t)snprintf(text, sizeof text, "badlist\nm001\nm001\n");
    for (int k = 2; k <= MOST; k++) w += (size_t)snprintf(text + w, sizeof text - w, "m%03d\n", k);
    put("romfs-enabled.txt", text);
    game_reads();
    verify(romfs_mods_enabled(ids, 2 * MOST) == MOST - 1 && !strcmp(ids[MOST - 2], "m255") &&
               !romfs_mods_unmet("m255", NULL, 0) && romfs_mods_unmet("m256", NULL, 0) == ROMFS_MOD_OVER &&
               romfs_mods_unmet("badlist", NULL, 0) == 2,
           "a mod left out for its own reason keeps its place among the 256, a repeated line takes none");
    // a list longer than is read ends at its last whole line, said in the log
    w = (size_t)snprintf(text, sizeof text, "m001\n");
    while (w < LIST_CAP - 3) w += (size_t)snprintf(text + w, sizeof text - w, "# %.*s\n", LIST_CAP - 3 - w > 200 ? 200 : (int)(LIST_CAP - 3 - w),
        "------------------------------------------------------------------------------------------------------------------"
        "--------------------------------------------------------------------------------------------------------");
    snprintf(text + w, sizeof text - w, "m002\nm003\n");
    put("romfs-enabled.txt", text);
    logged[0] = 0;
    game_reads();
    verify(romfs_mods_enabled(ids, 2 * MOST) == 1 && romfs_mod_file("rom:/many/own001.bin", out, sizeof out) &&
               !romfs_mod_file("rom:/many/own002.bin", out, sizeof out) && strstr(logged, "is longer than 32768 bytes"),
           "a list longer than is read: its last whole line within that ends it");
    put("romfs-enabled.txt", "b\n");
    game_reads();
}

int main(void) {
    game_reads();   // start-up: the game reads bdat/x.bdat, which a and b both have
    verify(nstarted == 1, "the table the game read is followed");
    verify(!romfs_mods_tables_changed() && !romfs_mod_changed("a"), "nothing changed at start-up");

    // a list change (by hand, Setup or the library, the menu closed) is looked at by the game's own check at once, and
    // so is putting it back
    put("romfs-enabled.txt", "b\na\n");
    game_reads();
    verify(romfs_mods_tables_changed() == 1, "another order is a change, seen without the Mods tab");
    put("romfs-enabled.txt", "a\nb\n");
    game_reads();
    verify(romfs_mods_tables_changed() == 0, "and the order put back is none");

    // a's copy updated on disk: the game's own checks don't look at mod files, only the Mods tab does
    put("a/romfs/bdat/x.bdat", "a's copy, updated and longer");
    game_reads();
    game_reads();
    verify(!romfs_mods_tables_changed(), "with the menu closed, no mod file is looked at");
    romfs_mods_check_files();
    verify(romfs_mods_tables_changed() == 1, "the Mods tab's look sees the update");
    verify(romfs_mod_changed("a") == 1 && romfs_mod_changed("b") == 0, "and which mod it was, from that one look");

    // what the next start's tables will be, for the mod catalog (romfs_mods_next)
    put("a/romfs/bdat/x.bdat", "a's copy as at the start?");
    game_reads();
    wait_merge();
    romfs_mods_check_files();
    romfs_mods_next_waits(waiting);
#define SETTLE() plat_sleep_ms(NEXT_MS + CHECK_MS)
#define MADE() (romfs_mods_next(), SETTLE(), romfs_mods_next(), wait_merge(), romfs_mods_next())
    int q = prepared;
    verify(MADE() == ROMFS_NEXT_MADE && prepared == q + 1, "changed files: the next start's tables are made ahead unasked");
    verify(romfs_mods_next() == ROMFS_NEXT_MADE && MADE() == ROMFS_NEXT_MADE && prepared == q + 1, "and once");
    verify(!strcmp(prepare_said, "a=a/romfs/bdat/x.bdat b=b/romfs/bdat/x.bdat level 1"), prepare_said);
    // several changes in a row: one merge, of the last
    for (int i = 0; i < 5; i++) {
        put("romfs-enabled.txt", i & 1 ? "a\nb\n" : "b\na\n");
        __atomic_store_n(&next_check_ms, 0, __ATOMIC_RELAXED);
        // back in the order the merge ahead was made for, that one holds at once
        verify(romfs_mods_next() == (i & 1 ? ROMFS_NEXT_MADE : ROMFS_NEXT_CHECKING), "a changed list is not known yet");
        plat_sleep_ms(50);
    }
    wait_merge();
    verify(prepared == q + 1, "no merge while the list still changes");
    verify(MADE() == ROMFS_NEXT_MADE && prepared == q + 2, "one merge for all of it");
    verify(!strncmp(prepare_said, "b=b/", 4), "in the last order");
    // a version of b waits: its files are the ones, though nothing in the list changed
    put(".queue/ready/b/romfs/BDAT/x.bdat", "b's next copy");
    put(".queue/ready/b/romfs/f/other.bin", "no table");
    waits = "ready", waits_stamp++;
    verify(romfs_mods_next() == ROMFS_NEXT_CHECKING, "a version that waits is not known yet");
    verify(MADE() == ROMFS_NEXT_MADE && prepared == q + 3, "merged with the version that waits");
    verify(!strcmp(prepare_said, "b=.queue/ready/b/romfs/BDAT/x.bdat a=a/romfs/bdat/x.bdat level 1"), prepare_said);
    waits = NULL, waits_stamp++;
    verify(MADE() == ROMFS_NEXT_MADE && !strncmp(prepare_said, "b=b/", 4), "called off: its own files again");
    // a setting the next start reads
    setting_now = 4, pages_version++;
    verify(MADE() == ROMFS_NEXT_MADE && strstr(prepare_said, "level 4"), "with the value the next start takes");
    setting_now = 1, pages_version++;
    // a mod turned off while the merge runs: what it made is not taken for the list as it is now
    put("romfs-enabled.txt", "a\nb\n");
    __atomic_store_n(&next_check_ms, 0, __ATOMIC_RELAXED);
    romfs_mods_next();
    SETTLE();
    prepare_slow = 1;
    const int begun = preparing;
    verify(romfs_mods_next() == ROMFS_NEXT_CHECKING, "the merge has started");
    // its thread has the list by now, however long a busy machine kept it from starting
    for (int i = 0; i < 1000 && __atomic_load_n(&preparing, __ATOMIC_ACQUIRE) == begun; i++) plat_sleep_ms(10);
    put("romfs-enabled.txt", "a\n");
    __atomic_store_n(&next_check_ms, 0, __ATOMIC_RELAXED);
    verify(romfs_mods_next() == ROMFS_NEXT_CHECKING, "still running, and changed under it");
    wait_merge();
    verify(romfs_mods_next() == ROMFS_NEXT_CHECKING, "what it made was of another list");
    prepare_slow = 0;
    int one = prepared;
    verify(MADE() == ROMFS_NEXT_MADE && (prepared == one || !strncmp(prepare_said, "a=a/romfs/bdat/x.bdat level", 27)),
           "made again, for the one mod left (whether one mod's file is merged is the merge's to say)");
    verify(romfs_mods_in_tables("a") && !romfs_mods_in_tables("b"), "only a loaded mod with tables is in them");
    mod_boot_off_now = 1;
    verify(romfs_mods_next() == ROMFS_NEXT_LATER, "a start without mods merges nothing");
    mod_boot_off_now = 0;
    put("romfs-enabled.txt", "a\nb\n");
    __atomic_store_n(&next_check_ms, 0, __ATOMIC_RELAXED);
    romfs_mods_next_waits(NULL);
    game_reads();

    // placement files (a has gimmick/1501's location and npc files whole, b their records as JSON, and records for
    // 1502's npc file that no mod has whole): claimed only with a file to serve
    char out[ROMFS_MOD_PATH_CAP];
    int got = romfs_mod_file("rom:/gimmick/1501/arrangement_locationdata.gimk", out, sizeof out);
    verify(got && !strcmp(out, "combined/gimmick/1501/arrangement_locationdata.gimk"), "a placement file is combined");
    verify(whole_n == 2 && whole_full == 1 && whole_json == 1, "from a's whole copy and b's records");
    int calls = whole_calls;
    romfs_mod_file("rom:/gimmick/1501/arrangement_locationdata.gimk", out, sizeof out);
    verify(whole_calls == calls, "and served from the memo at the next open");
    got = romfs_mod_file("rom:/gimmick/1501/arrangement_npcpopdata.gimk", out, sizeof out);
    verify(got && strstr(out, "a/romfs/gimmick/1501/arrangement_npcpopdata.gimk"), "one not combined is a's whole copy");
    got = romfs_mod_file("rom:/gimmick/1502/arrangement_npcpopdata.gimk", out, sizeof out);
    verify(!got && whole_n == 1 && whole_json == 1, "records alone, not combined: not claimed (the game's own copy)");
    static const char p1[] = "rom:/gimmick/1501/arrangement_locationdata.gimk",
                      p2[] = "rom:/gimmick/1502/arrangement_npcpopdata.gimk";
    uint64_t list = (uint64_t)(uintptr_t)"archive";
    verify(romfs_mod_declines(list, (uint64_t)(uintptr_t)p1) != list, "the archive is told a combined one is a mod's");
    verify(romfs_mod_declines(list, (uint64_t)(uintptr_t)p2) == list, "and keeps one that can't be served");
    got = romfs_mod_file("rom:/gimmick/1501/arrangement_locationdata/r.json", out, sizeof out);
    verify(got && strstr(out, "b/romfs/gimmick/1501/arrangement_locationdata/r.json"), "a records file is a mod's file");
    // a table only a has (bdat/y.bdat): given to the merge too, once, which keeps what it lacks of the game's; when that
    // gives nothing, a's own copy is served all the same
    int s0 = served;
    verify(romfs_mod_file("rom:/bdat/y.bdat", out, sizeof out) && strstr(out, "y.bdat") && served == s0 + 1,
           "a lone mod's table is given to the merge, and its own copy served when the merge gives nothing");
    verify(romfs_mod_file("rom:/bdat/y.bdat", out, sizeof out) && strstr(out, "y.bdat") && served == s0 + 1,
           "and only once");
    int p0 = prepared;
    romfs_mods_premerge();
    wait_merge();
    verify(prepared == p0 + 2, "a merge made ahead covers the lone mod's table too");
    // a placement file's patch: served as any file's while no combine runs; left out of one, and named in the log at
    // the list's rebuild: a's patch of 1501's location file (combined above from a's whole copy and b's records; in
    // one mod the patch would win) and a's patch of 1504's item file (a and b have it whole, no records)
    got = romfs_mod_file("rom:/gimmick/1503/arrangement_npcpopdata.gimk", out, sizeof out);
    verify(got && !strcmp(out, "patched:a:gimmick/1503/arrangement_npcpopdata.gimk"),
           "a placement file no mod combines takes a mod's patch");
    // (this check's combine makes only location files: 1504's fails, as a real one can)
    // region sets by name: each mod's gimmick/@ashen/ answers for the number its "ashen" was given, and only its own
    got = romfs_mod_file("rom:/gimmick/20000/arrangement_locationdata.gimk", out, sizeof out);
    verify(got && !strcmp(out, "combined/gimmick/20000/arrangement_locationdata.gimk") && whole_n == 1 &&
               whole_json == 1 && !strcmp(whole_key, "gimmick/20000/arrangement_locationdata.gimk") &&
               strstr(whole_file, "a/romfs/gimmick/@ashen/arrangement_locationdata/r.json"),
           "a set's records are combined under its number");
    got = romfs_mod_file("rom:/gimmick/20001/arrangement_locationdata.gimk", out, sizeof out);
    verify(got && whole_n == 1 && strstr(whole_file, "b/romfs/gimmick/@ashen/arrangement_locationdata/r.json"),
           "another mod's set of the same name is its own");
    verify(romfs_mod_file("gimmick/20001/arrangement_tboxpopdata.gimk", NULL, 0) == 1 &&
               romfs_mod_file("gimmick/20000/arrangement_tboxpopdata.gimk", NULL, 0) == 0,
           "a file only one of the two sets has is only that one's");
    got = romfs_mod_file("rom:/gimmick/20001/arrangement_tboxpopdata.gimk", out, sizeof out);
    verify(got && strstr(out, "b/romfs/gimmick/@ashen/arrangement_tboxpopdata.gimk"), "a whole file of a set is served");
    verify(romfs_mod_file("gimmick/20002/arrangement_tboxpopdata.gimk", NULL, 0) == 0 &&
               romfs_mod_file("gimmick/30000/arrangement_tboxpopdata.gimk", NULL, 0) == 1,
           "a number no name has is none, and a folder by number is served as before");
    uint32_t sets[4];
    verify(romfs_mods_set_folders(sets, 4) == 1 && sets[0] == 30000, "only folders by number count as numbers in use");
    got = romfs_mod_file("rom:/gimmick/1504/arrangement_itempopdata.gimk", out, sizeof out);
    verify(got && whole_n == 2 && strstr(out, "a/romfs/gimmick/1504/arrangement_itempopdata.gimk"),
           "two mods' whole copies go to the combine; when it fails, the top whole copy, not the patch beside it");
    verify(strstr(gimk_patch_line, "2 file patch(es) of placement files not used") &&
               strstr(gimk_patch_line, "gimmick/1501/arrangement_locationdata.gimk.xpatch") &&
               strstr(gimk_patch_line, "gimmick/1504/arrangement_itempopdata.gimk.xpatch"),
           "the patches of combined placement files are named in the log");
    // file patches against whole copies, a above b: the higher mod's file wins whichever kind it is; in one mod the
    // patch wins; a patch that can't be served leaves the next whole copy, or the game's own when there is none
    verify(romfs_mod_file("rom:/f/whole.bin", out, sizeof out) && ends(out, "/a/romfs/f/whole.bin"),
           "a higher mod's whole copy wins over a lower mod's patch");
    verify(romfs_mod_file("rom:/f/p.bin", out, sizeof out) && !strcmp(out, "patched:a:f/p.bin") && patch_lower == 0,
           "a higher mod's patch wins over a lower mod's whole copy");
    verify(romfs_mod_file("rom:/f/both.bin", out, sizeof out) && !strcmp(out, "patched:a:f/both.bin"),
           "a mod with both a patch and a whole copy gets its patch used");
    verify(romfs_mod_file("rom:/f/two.bin", out, sizeof out) && !strcmp(out, "patched:a:f/two.bin") && patch_lower == 1,
           "of two mods' patches the top one is used and the lower one counted");
    verify(romfs_mod_file("rom:/f/fail.bin", out, sizeof out) && ends(out, "/b/romfs/f/fail.bin"),
           "a patch that can't be served leaves the lower mod's whole copy");
    verify(!romfs_mod_file("rom:/f/failonly.bin", out, sizeof out),
           "a patch that can't be served and no whole copy: the game's own copy");
    // the archive's claim (romfs_mod_declines asks lookup without a buffer) agrees with the open
    verify(lookup("f/fail.bin", NULL, 0, NULL) && lookup("f/p.bin", NULL, 0, NULL),
           "claimed: a patch that can't be served above a whole copy, and one that can");
    verify(!lookup("f/failonly.bin", NULL, 0, NULL), "not claimed: a patch that can't be served and no whole copy");

    // other parts' claims: any number of them, a part added twice kept once
    verify(!claimed_also("part0"), "no claim before any part is added");
    for (int i = 0; i < 20; i++) romfs_mods_claim_also(parts[i]);
    romfs_mods_claim_also(parts[4]);
    romfs_mods_claim_also(NULL);
    int all = 1, nodes = 0;
    for (int i = 0; i < 20; i++) {
        char key[16];
        snprintf(key, sizeof key, "part%d", i);
        all &= claimed_also(key);
    }
    for (Claim *c = claims_head; c; c = c->next) nodes++;
    verify(all, "each of twenty parts claims its file");
    verify(nodes == 20, "a part added twice is kept once");
    verify(!claimed_also("part20") && !claimed_also(""), "a file no part serves is not claimed");
    char k1[1026] = "part3", k2[1026] = "part20";
    verify(declines_key(k1, 77) == (uint64_t)(uintptr_t)k1 && !k1[6], "a part's file no mod has is claimed and listed");
    size_t had = nfiles;
    nfiles = 0;
    verify(declines_key(k1, 77) == (uint64_t)(uintptr_t)k1, "with no mod file at all, a part's file is claimed");
    verify(declines_key(k2, 77) == 77, "with no mod file at all, a file no part serves is the game's");
    nfiles = had;

    // the world raster (docs/region-paint.md): both mods' paint files of the same name are kept, each its own; a mod
    // with only paint files has the raster; the raster goes to the merge with each mod's whole copy and paint files
    // a patch of the raster while nothing is painted (no paint files, one whole copy at most): a file patch as any
    put("a/romfs/zone/zone0001.atr.xpatch", "a's patch of the raster");
    romfs_mods_reload();
    game_reads();
    verify(romfs_mod_file("rom:/zone/zone0001.atr", out, sizeof out) && !strcmp(out, "patched:a:zone/zone0001.atr"),
           "a patch of the raster with nothing painted is used as any file patch");
    // that patch can't be served: b's whole copy below goes the raster's own way, painted when its regions moved
    put("b/romfs/zone/zone0001.atr", "b's whole raster");
    patch_fails = 1;
    moved_mod = "b";
    served_key[0] = 0;
    romfs_mods_reload();
    game_reads();
    verify(romfs_mod_file("rom:/zone/zone0001.atr", out, sizeof out) && strstr(out, "/b/romfs/zone/zone0001.atr") &&
               !strcmp(served_key, "zone/zone0001.atr") && moved_asked == 1u << BDAT_ID_REGION,
           "a raster patch not served: the copy below is painted for its moved regions (asked for regions only)");
    patch_fails = 0;
    moved_mod = NULL;
    // then paint files and a second mod's whole copy: painted, and a's patch is not used
    put("a/romfs/zone/zone0001/land.json", "{\"runs\": []}");
    put("b/romfs/zone/zone0001/land.json", "{\"runs\": [[0, 0, 1, 24]]}");
    put("b/romfs/zone/zone0001/sea.json", "{\"runs\": []}");
    put("b/romfs/zone/zone0001/deeper/x.json", "{\"runs\": []}");   // not one of the raster's paint files
    put("b/romfs/zone/zone0001.atr", "b's whole raster");
    romfs_mods_reload();
    game_reads();
    plat_mutex_lock_shared(&lock);
    verify(lookup("zone/zone0001.atr", NULL, 0, NULL) == 1, "the raster is a mod file");
    plat_mutex_unlock_shared(&lock);
    out[0] = 0;
    got = romfs_mod_file("rom:/zone/zone0001.atr", out, sizeof out);
    verify(!strcmp(served_key, "zone/zone0001.atr") && served_n == 2, "the raster is merged from both mods");
    verify(!served_full[0] && served_njson[0] == 1 && strstr(served_json[0][0], "/a/romfs/zone/zone0001/land.json"),
           "a: its paint file, no whole copy");
    verify(served_full[1] && served_njson[1] == 2 && strstr(served_json[1][0], "/b/romfs/zone/zone0001/") &&
               strstr(served_json[1][1], "/b/romfs/zone/zone0001/"),
           "b: its whole copy and both its paint files, its own land.json among them");
    verify(got && strstr(out, "/b/romfs/zone/zone0001.atr"), "not merged (no game archive): b's whole copy is served");
    // only paint files: a mod file still, and without the merge nothing is served (the game's own raster is read)
    put("romfs-enabled.txt", "a\n");
    game_reads();
    plat_mutex_lock_shared(&lock);
    verify(lookup("zone/zone0001.atr", NULL, 0, NULL) == 1, "a mod with only paint files has the raster");
    plat_mutex_unlock_shared(&lock);
    verify(!romfs_mod_file("rom:/zone/zone0001.atr", out, sizeof out), "unmerged paint alone serves no file");

    // at the title or in the world, from the files the game asks for
    scene = 0;
    asks("gimmick/1501/arrangement_npcpopdata.gimk");
    verify(!rt_world_loaded() && !romfs_mods_world_loads(), "not in the world before the title and the world's files");
    asks("ev/title/a.bin");
    verify(romfs_mods_at_title() && !rt_world_loaded(), "the title's scene: at the title");
    asks("gimmick/1501/arrangement_npcpopdata.gimk");
    verify(!rt_world_loaded(), "at the title a map's gimmick file alone is not the world");
    asks("gimmick/world_info.bin");
    verify(rt_world_loaded() && romfs_mods_world_loads() == 1, "the world's information: in the world");
    asks("gimmick/1501/arrangement_npcpopdata.gimk");
    asks("map/mapcoli/a.bin");
    verify(rt_world_loaded() && romfs_mods_world_loads() == 1, "a fast travel's files: the same world");
    romfs_mods_load_started();
    verify(!rt_world_loaded() && romfs_mods_at_title(), "the menu's Load: not in the world");
    asks("chr/np/np009001.wismt");
    verify(!rt_world_loaded(), "other files don't end that");
    asks("gimmick/1501/arrangement_npcpopdata.gimk");
    verify(rt_world_loaded() && romfs_mods_world_loads() == 2, "in the same area only the map's gimmick files are read: a new world");
    asks("gimmick/1501/arrangement_npcpopdata.gimk");
    verify(romfs_mods_world_loads() == 2, "a fast travel after it is the same world");
    romfs_mods_load_started();
    asks("map/mapcoli/a.bin");
    asks("gimmick/1601/arrangement_npcpopdata.gimk");
    verify(rt_world_loaded() && romfs_mods_world_loads() == 3, "a Load into another area counts once");
    romfs_mods_load_started();
    asks("ev/title/a.bin");
    asks("gimmick/1501/arrangement_npcpopdata.gimk");
    verify(!rt_world_loaded(), "a Load that ends at the title leaves nothing behind");

    // English text standing in for a language's (gather): a has English names, help and 18 more tables (past the JSON
    // list's first growth), a Japanese help of its own and a whole French file; b English names only
    for (int t = 0; t < 18; t++) {
        char rel[80];
        snprintf(rel, sizeof rel, "a/romfs/bdat/us/common_ms/t%02d.json", t);
        put(rel, "{}");
    }
    put("a/romfs/bdat/us/common_ms/name.json", "{}");
    put("a/romfs/bdat/us/common_ms/help.json", "{}");
    put("a/romfs/bdat/jp/common_ms/help.json", "{}");
    put("a/romfs/bdat/fr/common_ms.bdat", "a's French text");
    put("b/romfs/bdat/us/common_ms/name.json", "{}");
    put("romfs-enabled.txt", "a\nb\n");
    game_reads();
    int before = served;
    romfs_mod_file("rom:/bdat/jp/common_ms.bdat", out, sizeof out);
    verify(served == before + 1 && !strcmp(served_key, "bdat/jp/common_ms.bdat") && served_n == 2,
           "Japanese text is merged from both mods' English tables");
    verify(served_njson[0] == 20 && served_nfallback[0] == 19 && strstr(served_json[0][0], "/bdat/jp/common_ms/help.json") &&
               strstr(served_json[0][1], "/bdat/us/common_ms/name.json"),
           "a's own Japanese table first, its 19 other English tables after it, marked as standing in");
    verify(served_njson[1] == 1 && served_nfallback[1] == 1 && strstr(served_json[1][0], "/bdat/us/common_ms/name.json"),
           "b's English names stand in");
    romfs_mod_file("rom:/bdat/fr/common_ms.bdat", out, sizeof out);
    verify(served == before + 2 && served_full[0] && served_njson[0] == 0 && served_nfallback[0] == 0,
           "a whole French copy of a's own: none of its English tables");
    verify(served_njson[1] == 1 && served_nfallback[1] == 1, "b's English names stand in for French all the same");
    romfs_mod_file("rom:/bdat/ge/common_ms.bdat", out, sizeof out);
    verify(served_njson[0] == 20 && served_nfallback[0] == 20, "German: all 20 of a's English tables");
    romfs_mod_file("rom:/bdat/us/common_ms.bdat", out, sizeof out);
    verify(served == before + 4 && served_njson[0] == 20 && served_nfallback[0] == 0 && served_nfallback[1] == 0,
           "English itself: the mods' own tables, none standing in");
    plat_mutex_lock_shared(&lock);
    verify(fallbacks("bdat/xx/common_ms.bdat") == 0 && fallbacks("bdat/us/common_ms.bdat") == 0 &&
               fallbacks("bdat/jp/common_ms.bdat") == 20 && fallbacks("bdat/fr/common_ms.bdat") == 1,
           "English stands in only for the eight other language folders");
    plat_mutex_unlock_shared(&lock);
    verify(!romfs_mod_file("rom:/bdat/xx/common_ms.bdat", out, sizeof out) && served == before + 4,
           "a folder that is no language gets nothing");

    // a mod whose requirement is unmet is left out as if turned off: its files aren't served and the loaded mods leave
    // it out, while the list (the Mods tab's) keeps it; met again after a reload (a capability switched on), it is back
    char ids[ROMFS_MODS_MAX][65];
    // the start's first look, before the build's capabilities are registered: no verdict yet, so the log gives none
    put("romfs-enabled.txt", "a\nneedy\nb\nbadlist\n");
    caps_late = 1;
    logged[0] = 0;
    game_reads();
    verify(strstr(logged, "romfs mods: needy waits: needs globe") && !strstr(logged, "needy left out") && !strstr(logged, "unknown to this build"),
           "before the capabilities are registered the log says the mod waits, not that the build lacks something");
    verify(strstr(logged, "romfs mods: badlist left out: its mod.json's requires is not a list of names") != NULL,
           "a mistake in the mod is one at that look too");
    verify(!romfs_mod_file("rom:/f/needy_only.bin", out, sizeof out), "a mod that waits is not served");
    caps_late = 0;
    romfs_mods_reload();   // as mod_capabilities_publish does; the list is the same
    logged[0] = 0;
    game_reads();
    verify(strstr(logged, "romfs mods: needy left out: needs globe (unknown to this build, or off)") != NULL,
           "the log says which mod is left out and what it needs");
    put("romfs-enabled.txt", "a\nneedy\nb\n");
    game_reads();
    verify(!romfs_mod_file("rom:/f/needy_only.bin", out, sizeof out), "an unmet mod's file is not served");
    verify(romfs_mods_enabled(ids, ROMFS_MODS_MAX) == 2 && !strcmp(ids[0], "a") && !strcmp(ids[1], "b"),
           "the loaded mods leave the unmet one out");
    verify(romfs_mods_priority(ids, ROMFS_MODS_MAX) == 3 && !strcmp(ids[1], "needy"),
           "the list still holds it in its place");
    char why[200];
    verify(romfs_mods_unmet("needy", why, sizeof why) == 1 && !strcmp(why, "globe") &&
               romfs_mods_unmet("a", why, sizeof why) == 0,
           "the rebuild's verdicts, with what is missing");
    globe_on = 1;   // the requirement met now, but no rebuild yet: every reader keeps the file map's verdict
    verify(romfs_mods_unmet("needy", NULL, 0) == 1 && romfs_mods_enabled(ids, ROMFS_MODS_MAX) == 2,
           "until the next rebuild, the loaded mods are those the file map has");
    // a mod listed since the last rebuild is asked directly
    put("romfs-enabled.txt", "a\nneedy\nb\nbadlist\n");
    verify(romfs_mods_unmet("badlist", NULL, 0) == 2, "a mod the last rebuild did not see: its mod.json is asked");
    put("romfs-enabled.txt", "a\nneedy\nb\n");
    romfs_mods_reload();
    game_reads();
    verify(romfs_mod_file("rom:/f/needy_only.bin", out, sizeof out) &&
               ends(out, "/needy/romfs/f/needy_only.bin"),
           "met again after a reload: its file is served");
    verify(romfs_mods_enabled(ids, ROMFS_MODS_MAX) == 3 && !strcmp(ids[1], "needy"), "and it is loaded in its place");
    // a requires that is not a list of names: left out whatever is on, with its own log line
    put("romfs-enabled.txt", "badlist\na\n");
    logged[0] = 0;
    game_reads();
    verify(!romfs_mod_file("rom:/f/badlist_only.bin", out, sizeof out),
           "a mod whose requires is no list is not served");
    verify(romfs_mods_enabled(ids, ROMFS_MODS_MAX) == 1 && !strcmp(ids[0], "a"), "nor loaded");
    verify(strstr(logged, "romfs mods: badlist left out: its mod.json's requires is not a list of names") != NULL,
           "and the log says why in its own words");
    // the build's facial hair hooks, which runtime/boot.c sets the creator's capabilities by, are the ones linked: the
    // runtime library's weak copy, or the generated side's
    const char *want = getenv("ROMFS_CHECK_BEARD_HOOKS");
    verify(avatar_beard_hooks_built() == (want && !strcmp(want, "1")), "the build's facial hair hooks are the ones linked");

    // a mod that numbers what it adds: left out the same way, with the file and the fix
    // a mod whose .wasm is made into a library first (runtime/wasm_make.c stands in): left out whole meanwhile and after a failure, with its
    // numbers kept; asked again when the player turns it on. Made after the game read its tables: out until the next start, so that no table of it
    // is served beside another that was read without it
    static const RomfsModsBuilder maker = {maker_state, maker_again};
    romfs_mods_builder(&maker);
    put("romfs-enabled.txt", "made\na\n");
    static const struct { int state, unmet; const char *said; } steps[] = {{1, ROMFS_MOD_BUILDING, "made left out: "}, {2, ROMFS_MOD_UNBUILT, "made not applied: "}, {3, ROMFS_MOD_READY, "made left out: "}, {0, 0, ""}};
    for (int k = 0; k < 4; k++) {
        maker_says = steps[k].state, logged[0] = 0;
        romfs_mods_reload(), romfs_mods_check_files();
        char ids2[ROMFS_MODS_MAX][65];
        verify(romfs_mods_unmet("made", why, sizeof why) == steps[k].unmet && (!k == !!strstr(why, "wait") || k > 1), "what the maker says is the mod's answer");
        verify(!!romfs_mod_file("rom:/f/made_only.bin", out, sizeof out) == (k == 3), "its files are served when the maker lets it in, not before");
        verify(strstr(logged, steps[k].said) != NULL, "the log says so");
        verify(romfs_mods_numbered(ids2, ROMFS_MODS_MAX) == 2 && romfs_mods_enabled(ids2, ROMFS_MODS_MAX) == (k == 3 ? 2 : 1), "it keeps its numbers while it is left out");
    }
    verify(!again_asked && romfs_mods_set("made", 0) && !again_asked && romfs_mods_set("made", 1) && again_asked == 1, "turned on by the player: tried again");
    maker_says = 2, romfs_mods_reload(), romfs_mods_check_files();   // off and on before the list was looked at: the same list, and judged again
    maker_says = 0;
    verify(romfs_mods_set("made", 0) && romfs_mods_set("made", 1), "off and on");
    verify(asked == answered && !romfs_mods_unmet("made", why, sizeof why), "a switch is read at once: the answer is the new one");
    maker_says = 2, romfs_mods_reload();   // an update is read at the next look
    verify(asked != answered && !romfs_mods_unmet("made", why, sizeof why), "the answer is still the one before");
    verify(romfs_mods_settled() && romfs_mods_unmet("made", why, sizeof why) == ROMFS_MOD_UNBUILT, "asked to settle, it is the new one");
    maker_says = 0, romfs_mods_reload(), romfs_mods_check_files();
    romfs_mods_builder(NULL);
    // a mod that isn't for co-op and is on the list when a room is on: out until the room is over, then in with no change of the list
    char ids3[ROMFS_MODS_MAX][65];
    in_room = 1;
    put("romfs-enabled.txt", "alone\na\n");
    verify(romfs_mods_unmet("alone", why, sizeof why) == ROMFS_MOD_ROOM, "out before the list was looked at too");
    logged[0] = 0;
    game_reads();
    verify(romfs_mods_unmet("alone", why, sizeof why) == ROMFS_MOD_ROOM && strstr(logged, "alone left out: it isn't for co-op"), "left out, and the log says why");
    verify(looks == 1, "and the script host is told, once");
    verify(!romfs_mod_file("rom:/f/alone_only.bin", out, sizeof out) && romfs_mods_enabled(ids3, ROMFS_MODS_MAX) == 1 && romfs_mods_numbered(ids3, ROMFS_MODS_MAX) == 2,
           "its files are not served; it keeps its numbers");
    const uint32_t in_it = romfs_mods_generation();
    game_reads();
    verify(romfs_mods_generation() == in_it, "and it is not looked at over and over");
    in_room = 0;
    verify(romfs_mods_settled() && romfs_mods_generation() != in_it && !romfs_mods_unmet("alone", why, sizeof why), "the room is over: it comes in");
    verify(romfs_mod_file("rom:/f/alone_only.bin", out, sizeof out), "with its files");
    // it is in when a room is asked for: a look at the mods meanwhile leaves it in, and the room is refused for it
    in_room = 1;
    put("romfs-enabled.txt", "a\nalone\nb\n");
    game_reads();
    put("romfs-enabled.txt", "b\na\nalone\n");
    game_reads();
    verify(!romfs_mods_unmet("alone", why, sizeof why) && romfs_mod_file("rom:/f/alone_only.bin", out, sizeof out), "in before the room: it stays in");
    in_room = 0;
    put("romfs-enabled.txt", "a\nalone\nb\n");
    room_opens = 2;   // after alone was judged
    game_reads();
    verify(in_room, "the room opened during the look");
    game_reads();
    verify(!romfs_mods_unmet("alone", why, sizeof why), "in before the room that opened during a look: it stays in");
    in_room = 0;
    for_coop = 1;   // its files change, and change back in a room
    put("romfs-enabled.txt", "a\nb\nalone\n");
    game_reads();
    in_room = 1;
    for_coop = 0;
    put("romfs-enabled.txt", "a\nalone\nb\n");
    game_reads();
    verify(romfs_mods_unmet("alone", why, sizeof why) == ROMFS_MOD_ROOM, "it was let in as one for co-op: out");
    for (int k = 1; k <= 8; k++) {   // one room ends and the next is on, at each look at it in turn
        put("romfs-enabled.txt", "a\n");
        game_reads();
        room_gap = k;
        put("romfs-enabled.txt", "a\nalone\n");
        game_reads();
        game_reads();
        room_gap = 0;
        verify(romfs_mods_unmet("alone", why, sizeof why) == ROMFS_MOD_ROOM, "no way in between two rooms");
    }
    in_room = 0;
    // the room opens after the mod was let in and before the map says so: looked at again, and out
    put("romfs-enabled.txt", "a\n");
    game_reads();
    put("romfs-enabled.txt", "a\nalone\n");
    room_opens = 2;   // one look for each mod
    game_reads();
    verify(in_room, "the room opened during the look");
    game_reads();
    verify(romfs_mods_unmet("alone", why, sizeof why) == ROMFS_MOD_ROOM, "the next look has it out");
    looks = 0;
    put("romfs-enabled.txt", "a\n");
    game_reads();
    verify(looks == 1, "taken off the list while it waits: the script host is told");
    in_room = 0;
    put("romfs-enabled.txt", "numbered\na\n");
    logged[0] = 0;
    game_reads();
    verify(!romfs_mod_file("rom:/f/numbered_only.bin", out, sizeof out), "a numbered mod's file is not served");
    verify(romfs_mods_enabled(ids, ROMFS_MODS_MAX) == 1 && !strcmp(ids[0], "a"), "nor is the mod loaded");
    verify(romfs_mods_priority(ids, ROMFS_MODS_MAX) == 2 && !strcmp(ids[0], "numbered"), "the list still holds it");
    verify(romfs_mods_unmet("numbered", why, sizeof why) == ROMFS_MOD_NUMBERED && strstr(why, "leave \"id\" out"),
           "the verdict with the fix");
    verify(strstr(logged, "romfs mods: numbered left out: what a mod adds must go by name alone: "
                          "mod.json: region \"isle\": leave \"id\" out") != NULL, "and the log says it");
    // all or nothing: a mod made for another game version, and one with a file that doesn't fit, are left out whole
    // with the reason; the file look happens at the rebuild, and a reader asking about a mod no rebuild judged only
    // reads its mod.json
    put("romfs-enabled.txt", "oldgame\nunfit\na\n");
    logged[0] = 0;
    whole_files_asked = 0;
    game_reads();
    verify(!romfs_mod_file("rom:/f/unfit_only.bin", out, sizeof out), "an unfit mod's file is not served");
    verify(!romfs_mod_file("rom:/f/oldgame_only.bin", out, sizeof out), "nor one for another game version");
    verify(romfs_mods_enabled(ids, ROMFS_MODS_MAX) == 1 && !strcmp(ids[0], "a"), "neither is loaded");
    verify(romfs_mods_priority(ids, ROMFS_MODS_MAX) == 3, "the list still holds both");
    verify(romfs_mods_unmet("unfit", why, sizeof why) == ROMFS_MOD_UNFIT && strstr(why, "b.dat.xpatch"),
           "the unfit verdict with its file");
    verify(romfs_mods_unmet("oldgame", why, sizeof why) == ROMFS_MOD_VERSION && strstr(why, "9.9.9"),
           "the version verdict");
    verify(whole_files_asked >= 1, "the rebuild looked at the unfit mod's files");
    verify(strstr(logged, "romfs mods: unfit not applied: all or nothing, and not all of it fits: romfs/a/b.dat.xpatch") != NULL &&
           strstr(logged, "romfs mods: oldgame not applied: made for game version 9.9.9; this game is ") != NULL, "and the log says both");
    whole_files_asked = 0;
    verify(!romfs_mods_unmet("unfit-later", why, sizeof why) && !whole_files_asked,
           "a mod no rebuild judged: no file look from a reader");
    // a mod that needs something and has a number: what it needs is said, its files aren't looked at
    globe_on = 0;
    strict_asked = 0;
    put("romfs-enabled.txt", "needy\n");
    game_reads();
    verify(romfs_mods_unmet("needy", why, sizeof why) == 1 && !strict_asked, "an unmet requirement comes first");
    // a mod that can't be told yet is loaded until the game's files are there, and then looked at again, once
    put("romfs-enabled.txt", "waits\na\n");
    mounted = "";
    game_reads();
    verify(romfs_mods_enabled(ids, ROMFS_MODS_MAX) == 2, "before the game's files are mounted: not left out yet");
    uint32_t before_mount = romfs_mods_generation();
    game_reads();
    verify(romfs_mods_generation() == before_mount, "and not looked at again while they aren't");
    mounted = "rom";
    game_there = 1;
    {   // the first file read after that, whenever the list was last looked at (no wait for the next look)
        __atomic_store_n(&next_check_ms, plat_now_ms() + 100000, __ATOMIC_RELAXED);
        slow = 1;
        PlatThread *first = plat_thread_new(reads_another_file, NULL, "reader");
        for (int i = 0; i < 2000 && __atomic_load_n(&slow, __ATOMIC_ACQUIRE) != 2; i++) plat_sleep_ms(1);
        verify(!romfs_mod_file("rom:/f/waits_only.bin", out, sizeof out),
               "a read while another thread looks at the mod waits for the verdict");
        plat_thread_join(first);
        slow = 0;
    }
    verify(romfs_mods_enabled(ids, ROMFS_MODS_MAX) == 1 && romfs_mods_unmet("waits", NULL, 0) == ROMFS_MOD_NUMBERED,
           "once they are, the mod is left out");
    before_mount = romfs_mods_generation();
    game_reads();
    verify(romfs_mods_generation() == before_mount, "with the list unchanged, nothing is looked at again");

    // variants (docs/mod-settings.md, "Variants"): the picked ones' files win over romfs/'s, an earlier one's over a
    // later one's; romfs/'s other files are served as ever. A JSON table of a variant stands in for romfs/'s of that name.
    put("va/romfs/f/v.bin", "base");
    put("va/romfs/f/base_only.bin", "base");
    put("va/variants/hard/f/v.bin", "hard");
    put("va/variants/hard/f/hard_only.bin", "hard");
    put("va/variants/easy/f/v.bin", "easy");
    put("va/romfs/bdat/vz/t.json", "{}");
    put("va/romfs/bdat/vz/u.json", "{}");
    put("va/variants/hard/bdat/vz/t.json", "{}");
    put("romfs-enabled.txt", "va\n");
    picked = NULL;
    game_reads();
    verify(romfs_mod_file("rom:/f/v.bin", out, sizeof out) && ends(out, "/va/romfs/f/v.bin") &&
               !romfs_mod_file("rom:/f/hard_only.bin", out, sizeof out),
           "a variant not picked: romfs/ alone");
    picked = "variants/hard";
    romfs_mods_reload();
    game_reads();
    verify(romfs_mod_file("rom:/f/v.bin", out, sizeof out) && ends(out, "/va/variants/hard/f/v.bin"),
           "the picked variant's file wins over romfs/'s");
    verify(romfs_mod_file("rom:/f/base_only.bin", out, sizeof out) && ends(out, "/va/romfs/f/base_only.bin") &&
               romfs_mod_file("rom:/f/hard_only.bin", out, sizeof out) && ends(out, "/va/variants/hard/f/hard_only.bin"),
           "romfs/'s other files and the variant's own are served");
    verify(strstr(logged, "romfs mods: va: variant variants/hard used") != NULL, "the log says which variant is used");
    {
        BdatModFiles in[MOD_CAP];
        int ok = 1, merge = 0, nin = gather("bdat/vz.bdat", in, &ok, &merge);
        int hard = 0, base = 0;
        for (int x = 0; nin == 1 && x < in[0].njson; x++) {
            hard += strstr(in[0].json[x], "/va/variants/hard/bdat/vz/t.json") != NULL;
            base += strstr(in[0].json[x], "/va/romfs/bdat/vz/u.json") != NULL;
        }
        verify(nin == 1 && in[0].njson == 2 && hard == 1 && base == 1,
               "a variant's JSON table stands in for romfs/'s of its name; the others stay, one copy each");
        free_gathered(in, nin);
    }
    picked = "variants/easy,variants/hard";
    romfs_mods_reload();
    game_reads();
    verify(romfs_mod_file("rom:/f/v.bin", out, sizeof out) && ends(out, "/va/variants/easy/f/v.bin") &&
               romfs_mod_file("rom:/f/hard_only.bin", out, sizeof out),
           "two picked: the earlier one's file wins, the later one's own are served");
    put("va/variants/extra/f/extra_only.bin", "extra");
    picked = "variants/easy,variants/hard,variants/extra";
    romfs_mods_reload();
    game_reads();
    verify(romfs_mod_file("rom:/f/v.bin", out, sizeof out) && ends(out, "/va/variants/easy/f/v.bin") &&
               romfs_mod_file("rom:/f/hard_only.bin", out, sizeof out) &&
               romfs_mod_file("rom:/f/extra_only.bin", out, sizeof out) &&
               ends(out, "/va/variants/extra/f/extra_only.bin"),
           "three picked: each one's own files served, the first one's wins");
    picked = "!";
    logged[0] = 0;
    romfs_mods_reload();
    game_reads();
    verify(!romfs_mod_file("rom:/f/v.bin", out, sizeof out) &&
               !romfs_mod_file("rom:/f/base_only.bin", out, sizeof out) &&
               strstr(logged, "va not applied: a variant can't be used: variant variants/hard") != NULL,
           "variants that can't be read since judge: the mod left out, said in the log");
    // a mod whose files are all a variant's: no romfs/ folder
    put("vb/variants/only/f/vb_only.bin", "only");
    put("romfs-enabled.txt", "vb\n");
    picked = "variants/only";
    romfs_mods_reload();
    game_reads();
    verify(romfs_mod_file("rom:/f/vb_only.bin", out, sizeof out) && ends(out, "/vb/variants/only/f/vb_only.bin"),
           "a mod without romfs/: its picked variant is served");
    picked = NULL;

    // a chart's files (runtime/far_zone.c): every mod's copy, case folded as every mod file is, paint files in key
    // order, a deeper file none of them; and none while the list is not the one the game started with
    put("a/romfs/Zone/Chart.JSON", "{}");
    put("a/romfs/zone/Chart/B.json", "{}");
    put("a/romfs/zone/chart/a.json", "{}");
    put("a/romfs/zone/chart/deep/x.json", "{}");
    put("a/romfs/zone/chart/notes.txt", "");
    put("b/romfs/zone/chart/a.json", "{}");
    romfs_mods_restore_list();   // the list as the game started with it
    {   // each mod's place in that list
        char ids[4][65];
        const int on = romfs_mods_priority(ids, 4);
        int same = on > 0;
        for (int k = 0; k < on; k++) same &= romfs_mods_start_rank(ids[k]) == k;
        verify(same, "the places in the list the game started with");
        char *kept = start_list, by_hand[] = "# mine\r\na \r\n not a mod\r\nb";   // one an editor wrote
        start_list = by_hand;
        verify(!romfs_mods_start_rank("a") && romfs_mods_start_rank("b") == 1 && romfs_mods_start_rank("c") == -1,
               "a list written by hand: as the loader reads its lines");
        start_list = kept;
    }
    romfs_mods_reload();
    game_reads();
    {
        RomfsChartMod m[ROMFS_MODS_MAX];
        int n = romfs_mods_chart(m, ROMFS_MODS_MAX);
        verify(n == 2 && !strcmp(m[0].id, "a") && !strcmp(m[1].id, "b"), "a chart's files: every mod that has any");
        verify(n == 2 && m[0].manifest && ends(m[0].manifest, "/Chart.JSON") && !m[1].manifest,
               "the manifest in any letter case, and none for a mod without one");
        verify(n == 2 && m[0].npaint == 2 && ends(m[0].paint[0], "/a.json") && ends(m[0].paint[1], "/B.json") &&
                   m[1].npaint == 1 && strstr(m[1].paint[0], "/b/romfs/") && ends(m[1].paint[0], "/a.json"),
               "the paint files directly in the folder, in key order, each mod's own copy");
        romfs_mods_chart_free(m, n > 0 ? n : 0);
        n = romfs_mods_chart(m, 1);
        verify(n == 1 && !strcmp(m[0].id, "a"), "a cap of one gives the top mod");
        romfs_mods_chart_free(m, n > 0 ? n : 0);
        put("romfs-enabled.txt", "b\na\n");
        game_reads();
        verify(romfs_mods_chart(m, ROMFS_MODS_MAX) == -2, "none with the list changed since start-up");
        romfs_mods_restore_list();
        game_reads();
    }

    many_mods();

    if (!failures) printf("ok %d\n", checks);
    return failures;
}
