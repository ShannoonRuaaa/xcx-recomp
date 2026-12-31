// The safe start's check (runtime/mod_safestart.c) on a folder of its own: tests/mod_safestart_test.py builds and runs
// it with that folder as its argument. The game parts the check calls at start-up are stubs here.
#include <setjmp.h>
#include <stdint.h>
#include <string.h>
#include "../runtime/mod_journal.h"
#include "../runtime/mod_start_keep.h"
#include "../runtime/platform/platform.h"

// The game ended by another program in the middle of a start: after the cut_at-th thing it did to the disk (0: before the first).
static jmp_buf cut_back;
static int cut_at = -1, cut_steps;
static int step(int r) {
    if (cut_at >= 0 && ++cut_steps > cut_at) cut_at = -1, longjmp(cut_back, 1);
    return r;
}
static int disk_full;   // 1: nothing can be written any more, but files can be deleted; 2: a folder that is read-only, where that fails as well
#define plat_file_write_atomic(p, t, n) (step(0), !disk_full && plat_file_write_atomic(p, t, n))
#define plat_file_delete(p) (step(0), disk_full < 2 ? plat_file_delete(p) : (void)0)
#define plat_file_replace(a, b) (step(0), disk_full < 2 && plat_file_replace(a, b))
#define keep_write(p, k) (step(0), !disk_full && keep_write(p, k))
#define mod_journal_put(m, i, n) (step(0), disk_full ? 0 : mod_journal_put(m, i, n))
#define mod_journal_swap(m, i, p) (step(0), disk_full < 2 ? mod_journal_swap(m, i, p) : 0)

// A file another program holds: it is there, and can't be read. By the end of its path, NULL none.
static const char *held;
static int is_held(const char *path) {
    const size_t n = strlen(path), h = held ? strlen(held) : 0;
    return h && n >= h && !strcmp(path + n - h, held);
}
static uint8_t *(*const real_read)(const char *, uint64_t *) = plat_file_read;
static uint8_t *read_or_held(const char *path, uint64_t *size) { return is_held(path) ? NULL : real_read(path, size); }
#define plat_file_read read_or_held

static int failures;
#define CHECK_ASK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

static uint64_t clock_at;   // not 0: the clock stands still there
#define plat_unix_time_ns() (clock_at ? clock_at : plat_unix_time_ns())
#include "../runtime/mod_safestart.c"
#include "../runtime/mod_boot.c"
#include "../runtime/run_marker.h"
#include "../runtime/freeze_count.h"

#include <stdarg.h>

int g_test_hooks;
void rt_log(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    printf("log: ");
    vprintf(fmt, a);
    printf("\n");
    va_end(a);
}
void rt_mods_shutdown(void) {}   // plat_exit (platform/win32.c) calls it
static const char *boot_crash;
const char *rt_crash_report_path(void) { return boot_crash; }
static int second_copy;
int rt_second_copy(void) { return second_copy; }
static int64_t hung_before, run_start;
int64_t rt_hung_before(void) { return hung_before; }
int64_t rt_run_start(void) { return run_start; }
static int watched;
void rt_start_watch(void) { watched++; }
const RtConfig *rt_config(void) { static const RtConfig c; return &c; }
void menu_fonts_again(void) {}
static int asks, answer;   // the question: how often it was asked, and what the player does: 1 without mods, 0 as usual, -1 Esc, -2 no window
static int menu_up;
int gfx_window_ask(int (*waits)(void)) {
    asks++;
    if (answer == -2) return 0;
    CHECK_ASK(waits() && mod_boot_asks() && menu_up);
    if (answer == -1) menu_up = 0;
    else mod_boot_answer(answer);
    CHECK_ASK(!waits() && !mod_boot_asks());
    mod_boot_answer(1);   // a second one changes nothing
    return 1;
}
static const char *boot_mods;
const char *romfs_mods_dir(void) { return boot_mods; }
int rt_world_loaded(void) { return 0; }
static int restarts, restart_fails;
int rt_restart_game(void) { return restart_fails ? 0 : ++restarts; }
int menu_is_open(void) { return menu_up; }
void menu_toggle(void) { menu_up = !menu_up; }
const char *gfx_window_present_mode(void) { return ""; }
char *romfs_mods_list_text(const char *path, uint64_t *size, int *bad) {
    *bad = is_held(path);
    return *bad ? NULL : (char *)plat_file_read(path, size);
}
static int reloads, rereads, page_rereads;
void mod_data_pages_reread(void) { page_rereads++; }
static void (*unsaved)(void);   // a change on a settings page that isn't in its file yet
void mod_data_pages_flush(void) { if (unsaved) unsaved(); unsaved = NULL; }
void romfs_mods_reload(void) { reloads++; }
void modlib_reread_enabled(void) { rereads++; }
static int placed, changed_copy;
static void placed_lists(const char *id);
void modlib_placed(const char *id, int back) { (void)back, placed++, placed_lists(id); }
int modlib_changed_copy(const char *id) { (void)id; return changed_copy; }
int modlib_version_whole(const char *dir) { (void)dir; return 1; }
void modlib_put_back(void) {}
static int safe_start_key;
int test_key_set(const char *name) { return safe_start_key && !strcmp(name, "XCX_SAFE_START"); }

static void (*saved_hook)(const char *id, const ModView *page);
void mod_settings_on_save(void (*fn)(const char *id, const ModView *page)) { saved_hook = fn; }

int builtin_mods_ships(const char *id) { return !strcmp(id, "ours"); }

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

static char dir[1024], mods[1100], state[1100], crash[1100], settings[1100];

static void put(const char *name, const char *text) {
    char p[1300];
    snprintf(p, sizeof p, "%s/%s", mods, name);
    plat_file_write_atomic(p, text, strlen(text));
}
static char *get(const char *name) {
    char p[1300];
    snprintf(p, sizeof p, "%s/%s", mods, name);
    uint64_t n = 0;
    char *t = (char *)plat_file_read(p, &n);
    return t ? t : strdup("");
}
static int same(const char *name, const char *want) {
    char *t = get(name);
    const int ok = !strcmp(t, want);
    if (!ok) printf("  %s is \"%s\", not \"%s\"\n", name, t, want);
    free(t);
    return ok;
}
// What another version of a mod with a script can do to the lists: on in the data mods' too, at their end (mod_library.c modlib_placed).
static int placed_turns_on;
static void placed_lists(const char *id) {
    if (!placed_turns_on) return;
    char *t = get("romfs-enabled.txt"), line[80], more[600];
    snprintf(line, sizeof line, "%s\n", id);
    snprintf(more, sizeof more, "%s%s", t, line);
    if (!strstr(t, line)) put("romfs-enabled.txt", more);
    free(t);
}
// Written as a player or the game does, some time after the file it replaces: files are told apart by time and size, and Linux
// stamps them with the time of the last timer tick, so two written within a few milliseconds can have the same one.
static void put_later(const char *path, const char *text) {
    int64_t size, was = 0, is = 0;
    plat_file_stat(path, &size, &was);
    for (int i = 0; i < 1000; i++) {
        plat_file_write_atomic(path, text, strlen(text));
        if (!plat_file_stat(path, &size, &is) || is != was) return;
        plat_sleep_ms(1);
    }
}
static int disk_full_now(int how) { const int was = disk_full; disk_full = how; return was; }
// a crash report of kind written now (after every start below, which are made to have begun a minute ago)
static void crash_report(const char *kind) {
    char t[200];
    snprintf(t, sizeof t, "version line\nXCX Recomp crash report, now\nKind: %s\nLog: xcx.log\n\nFATAL: test\n", kind);
    const int was = disk_full_now(0);
    put_later(crash, t);
    disk_full = was;
}
static int64_t now(void) { return (int64_t)(plat_unix_time_ns() / 1000000000ull); }
static int without;   // the start runs without mods, as the last ones crashed
static int start_asked(int asked) {   // 1: there is an offer
    SafeStartPaths p = {mods, state, crash, now() - 60, settings, 0};
    SafeStartOffer o;
    without = mod_safestart_run(&p, asked);
    return mod_safestart_offer(&o);
}
static int start(void) { return start_asked(SAFESTART_USUAL); }
static void settle(void) {
    SafeStartPaths p = {mods, state, crash, 0, settings, 0};
    mod_safestart_settled(&p);
}
// The mods were switched while that run goes on: 1 when it is written down.
static int switched(void) {
    SafeStartPaths p = {mods, state, crash, 0, settings, 0};
    return mod_safestart_record(&p);
}

// mods/<id>/<file>, below folders that are made
static void mod_file(const char *id, const char *file, const char *text) {
    char p[1300];
    snprintf(p, sizeof p, "%s/%s/%s", mods, id, file);
    char *s = strrchr(p, '/');
    *s = 0;
    plat_file_mkdir_p(p);
    *s = '/';
    put_later(p, text);
}
static void lists(const char *lua, const char *romfs, const char *native) {
    put("enabled.txt", lua), put("romfs-enabled.txt", romfs), put("providers-enabled.txt", native);
}

// Mods that were on and changed since the last good start (an update, or an author's edit).
static void updated_mods(void) {
    SafeStartOffer o;
    mod_file("script", "mod.ini", "id=script\nname=Script Mod\nversion=1.0\n");
    mod_file("script", "main.lua", "return {}");
    mod_file("data", "mod.json", "{\"id\": \"data\", \"name\": \"Data Mod\", \"version\": \"1.0\"}");
    mod_file("data", "romfs/bdat/deep/a.bin", "one");
    mod_file("ours", "mod.json", "{\"id\": \"ours\"}");
    lists("script\n", "data\nscript\nours\n", "script:script.native\n");
    CHECK(!start());
    settle();

    // a new version: its files differ, the lists don't. Every entry of the mod goes off, the others stay.
    mod_file("script", "mod.ini", "id=script\nname=Script Mod\nversion=1.1\n");
    mod_file("script", "main.lua", "return {broken}");
    CHECK(!start());
    crash_report("crash");
    CHECK(start());
    CHECK(mod_safestart_offer(&o) && !o.off.count && o.updated.count == 1 && !strcmp(o.updated.name[0], "Script Mod"));
    CHECK(same("enabled.txt", ""));
    CHECK(same("romfs-enabled.txt", "data\nours\n"));
    CHECK(same("providers-enabled.txt", ""));
    CHECK(mod_safestart_answer(0) == 1);
    CHECK(same("romfs-enabled.txt", "data\nscript\nours\n"));
    CHECK(!start());   // back on, and it crashes again: offered again
    crash_report("crash");
    CHECK(start());
    CHECK(mod_safestart_answer(0) == 1);
    CHECK(!start());
    settle();          // or it runs: the new version is the good one
    CHECK(!start());
    crash_report("crash");
    CHECK(!start());
    settle();

    // an author's edit deep in the folder, the version and the size as they were
    plat_sleep_ms(30);
    mod_file("data", "romfs/bdat/deep/a.bin", "two");
    CHECK(!start());
    crash_report("crash");
    CHECK(start());
    CHECK(mod_safestart_offer(&o) && !o.off.count && o.updated.count == 1 && !strcmp(o.updated.name[0], "Data Mod"));
    CHECK(mod_safestart_answer(0) == 1);
    CHECK(!start());
    settle();

    // changed again since the crash (the author's fix, a newer version): it gets its chance first
    mod_file("data", "romfs/bdat/deep/a.bin", "broken");
    CHECK(!start());
    crash_report("crash");
    mod_file("data", "romfs/bdat/deep/a.bin", "mended it");
    CHECK(!start());
    CHECK(same("romfs-enabled.txt", "data\nscript\nours\n"));
    settle();

    // no change of the mod: what the managers note in library.ini, an editor's and Explorer's own files, and a mod that
    // comes with the game (the game writes its folder after this check)
    mod_file("data", "library.ini", "version = 1.0\n");
    CHECK(!start());
    settle();
    mod_file("data", "library.ini", "version = 1.0\ncontent = 0123456789abcdef\n");
    mod_file("script", "library.ini", "version = 1.1\ncontent = 0123456789abcdef\n");
    mod_file("script", ".git/index", "status");
    mod_file("script", "Thumbs.db", "pictures");
    mod_file("ours", "mod.json", "{\"id\": \"ours\", \"version\": \"2.0\"}");
    CHECK(!start());
    crash_report("crash");
    CHECK(!start());
    CHECK(same("enabled.txt", "script\n") && same("romfs-enabled.txt", "data\nscript\nours\n"));
    settle();

    // one mod turned on and another updated: both go off
    mod_file("fresh", "mod.json", "{\"id\": \"fresh\", \"name\": \"Fresh Mod\"}");
    mod_file("script", "main.lua", "return {broken again}");
    put("romfs-enabled.txt", "data\nscript\nours\nfresh\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start());
    CHECK(mod_safestart_offer(&o) && o.off.count == 1 && o.updated.count == 1);
    CHECK(!strcmp(o.off.name[0], "Fresh Mod") && !strcmp(o.updated.name[0], "Script Mod"));
    CHECK(same("romfs-enabled.txt", "data\nours\n"));
    CHECK(mod_safestart_answer(1) == 1);
    settle();
}

// Mods with a .wasm. The game makes a library of it, which runs as code of its own, so one that is wrong can end the game.
static void wasm_mods(void) {
    SafeStartOffer o;
    const char *const other = "{\"id\": \"other\", \"name\": \"Other Mod\", \"script\": \"main.wasm\", \"api\": 2}";
    const char *const runs = "{\"id\": \"runs\", \"name\": \"Running Mod\", \"script\": \"main.wasm\", \"api\": 2}";
    mod_file("other", "mod.json", other), mod_file("other", "main.wasm", "module one");
    mod_file("runs", "mod.json", runs), mod_file("runs", "main.wasm", "module one");
    lists("", "data\n", "");
    CHECK(!start());
    settle();

    // two turned on at the last start: both off again, by name
    lists("runs\n", "data\nother\nruns\n", "");
    CHECK(!start());
    crash_report("crash");
    CHECK(start() && mod_safestart_offer(&o) && o.off.count == 2 && !o.updated.count);
    CHECK(!strcmp(o.off.name[0], "Running Mod") && !strcmp(o.off.name[1], "Other Mod"));
    CHECK(same("enabled.txt", "") && same("romfs-enabled.txt", "data\n"));
    CHECK(mod_safestart_answer(1) == 1);

    // turned on while the game runs, the library made then, and the game crashed as it was loaded, early in the run
    CHECK(!start());
    lists("", "data\nother\n", "");
    CHECK(switched());
    crash_report("crash");
    CHECK(start() && !without && mod_safestart_offer(&o) && o.off.count == 1 && !strcmp(o.off.name[0], "Other Mod"));
    CHECK(same("romfs-enabled.txt", "data\n"));
    CHECK(mod_safestart_answer(1) == 1);

    // the same after the run had gone well: what it began with stays the good setup
    CHECK(!start());
    settle();
    lists("", "data\nother\n", "");
    CHECK(switched());
    crash_report("crash");
    CHECK(start() && mod_safestart_offer(&o) && o.off.count == 1 && !strcmp(o.off.name[0], "Other Mod"));
    CHECK(mod_safestart_answer(1) == 1);

    // updated: only its module differs, by its bytes and not by its size
    lists("runs\n", "data\nruns\n", "");
    CHECK(!start());
    settle();
    mod_file("runs", "main.wasm", "module two");
    CHECK(!start());
    crash_report("crash");
    CHECK(start() && mod_safestart_offer(&o) && !o.off.count && o.updated.count == 1 && !strcmp(o.updated.name[0], "Running Mod"));
    CHECK(same("enabled.txt", "") && same("romfs-enabled.txt", "data\n"));
    CHECK(mod_safestart_answer(1) == 1);

    // a module past its limits is stopped by the game, which goes on: no report, so nothing changes
    lists("runs\n", "data\nruns\n", "");
    CHECK(!start());
    CHECK(!start() && !without && same("enabled.txt", "runs\n"));
    settle();

    // after an update of the game every library is made anew while the setup is as it was: a crash is counted, no mod is blamed, and
    // the second leads to a start without mods
    CHECK(!start());
    crash_report("crash");
    CHECK(!start() && !without && same("enabled.txt", "runs\n"));
    crash_report("crash");
    CHECK(!start() && without && same("enabled.txt", "runs\n"));
    settle();
    CHECK(!start() && !without);
    settle();
}

// mod-start.txt as the build before wrote it, without anything about the mods' files.
static void old_state(void) {
    char t[1200];
    int64_t time, size;
    crash_report("crash");
    report_now(crash, &time, &size);
    lists("script\n", "data\n", "");
    // that start is still "starting" and a crash came after it (the report it saw was another one)
    snprintf(t, sizeof t, "# head\nstart %lld\nstate starting\nreport %lld %lld\nnow lua script\nnow romfs data\n"
             "good-set\ngood lua script\ngood romfs data\n", (long long)(now() - 100), (long long)time - 5, (long long)size);
    plat_file_write_atomic(state, t, strlen(t));
    CHECK(!start());   // nothing to compare the files with: no offer
    CHECK(same("enabled.txt", "script\n") && same("romfs-enabled.txt", "data\n"));
    crash_report("crash");
    CHECK(!start() && without);   // the second in a row
    settle();                     // which says nothing about the mods
    CHECK(!start() && !without);
    settle();
    mod_file("data", "romfs/bdat/deep/a.bin", "from here on it does");
    CHECK(!start());
    crash_report("crash");
    CHECK(start());
    CHECK(mod_safestart_answer(1) == 1);
}

static void kept_file(const char *what, char *out) { snprintf(out, 1300, "%s/mod-start/%s.txt", dir, what); }
static void set_put(const char *id, const char *text) {   // NULL: no such file
    char p[1300];
    snprintf(p, sizeof p, "%s/%s.ini", settings, id);
    if (text) plat_file_write_atomic(p, text, strlen(text));
    else plat_file_delete(p);
}
static int set_is(const char *id, const char *want) {
    char p[1300];
    snprintf(p, sizeof p, "%s/%s.ini", settings, id);
    uint64_t n = 0;
    char *t = (char *)plat_file_read(p, &n);
    const int ok = want ? t && !strcmp(t, want) : !t;
    if (!ok) printf("  %s.ini is \"%s\"\n", id, t ? t : "(none)");
    free(t);
    return ok;
}
// Two data mods on and good.
static void good_start(void) {
    mod_file("one", "mod.json", "{\"id\": \"one\", \"name\": \"Mod One\"}");
    mod_file("two", "mod.json", "{\"id\": \"two\", \"name\": \"Mod Two\"}");
    mod_file("new", "mod.json", "{\"id\": \"new\", \"name\": \"New Mod\"}");
    lists("", "one\ntwo\n", "");
    put("cheats-enabled.txt", "one\tFly\n");
    set_put("one", "speed=1\n"), set_put("two", NULL), set_put("new", NULL);
    start();
    mod_safestart_answer(1);
    settle();
    CHECK(!start() && !without);
}
static void run_loads(void) {
    SafeStartPaths p = {mods, state, crash, 0, settings, 0};
    mod_safestart_loading(&p);
}

// Row by row: what the next start is after one, two, three crashes, and what starts between that did not crash change.
static void crash_table(void) {
    SafeStartOffer o;
    // nothing changed: the first crash is only counted; the second leads to a start without mods
    good_start();
    crash_report("crash");
    CHECK(!start() && !without);
    crash_report("crash");
    CHECK(!start() && without);
    // that one goes well: the mods are back, and one more crash is again one in a row
    settle();
    CHECK(!start() && !without);
    crash_report("crash");
    CHECK(!start() && without);
    // that one crashes too, no save loading yet: the mods again, and they are probably not the cause
    crash_report("crash");
    CHECK(start() && !without && mod_safestart_offer(&o) && o.kind == SAFESTART_BARE);
    CHECK(mod_safestart_answer(1) == 1);
    CHECK(!start() && !without);   // closed: said once
    crash_report("crash");
    CHECK(!start() && without);
    // the same crash after a save began to load: a save can need its mods, so nothing is ruled out
    run_loads();
    crash_report("crash");
    CHECK(start() && !without && mod_safestart_offer(&o) && o.kind == SAFESTART_BARE_LOADING);
    CHECK(mod_safestart_answer(0) == 1);   // nothing to put back
    CHECK(same("romfs-enabled.txt", "one\ntwo\n"));
    // a start with mods that went well clears the count
    settle();
    CHECK(!start());
    crash_report("crash");
    CHECK(!start() && !without);
    // "Restart with mods" after two crashes is with mods, whatever the count says
    crash_report("crash");
    CHECK(!start_asked(SAFESTART_WITH) && !without);
    crash_report("crash");
    CHECK(!start() && without);
    // a change of the setup starts the count afresh
    good_start();
    crash_report("crash");
    CHECK(!start() && !without);
    put("romfs-enabled.txt", "one\n");
    crash_report("crash");
    CHECK(!start() && !without);
    crash_report("crash");   // the first with the new setup: back to the good one
    CHECK(start() && !without && mod_safestart_offer(&o) && o.on.count == 1 && !strcmp(o.on.name[0], "Mod Two"));
    CHECK(same("romfs-enabled.txt", "one\ntwo\n"));
    crash_report("crash");   // which crashes as well
    CHECK(!start() && without);
    // the way back is still open at the next start with mods
    settle();
    CHECK(start() && mod_safestart_offer(&o) && o.kind == SAFESTART_BACK && o.on.count == 1);
    CHECK(mod_safestart_answer(0) == 1 && same("romfs-enabled.txt", "one\n"));

    // without mods by hand after the first crash: nothing is touched there, the good setup comes back at the start after it
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(!start_asked(SAFESTART_WITHOUT) && !without);
    CHECK(same("romfs-enabled.txt", "one\ntwo\nnew\n"));
    settle();   // it does not become the good one
    CHECK(start() && mod_safestart_offer(&o) && o.off.count == 1 && !strcmp(o.off.name[0], "New Mod"));
    CHECK(same("romfs-enabled.txt", "one\ntwo\n"));
    CHECK(mod_safestart_answer(1) == 1);
    // the only crash was one without mods: no word about the mods
    good_start();
    start_asked(SAFESTART_WITHOUT);
    crash_report("crash");
    CHECK(!start() && !without);
}

static void set_now(void) { set_put("one", "speed=4\n"); }
static void settings_and_order(void) {
    SafeStartOffer o;
    // a setting alone
    good_start();
    set_put("one", "speed=900\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start() && mod_safestart_offer(&o) && o.settings.count == 1 && !strcmp(o.settings.name[0], "Mod One"));
    CHECK(!o.off.count && !o.on.count && !o.updated.count && !o.order && !o.cheats);
    CHECK(set_is("one", "speed=1\n") && same("romfs-enabled.txt", "one\ntwo\n"));
    page_rereads = 0;
    CHECK(mod_safestart_answer(0) == 1 && set_is("one", "speed=900\n") && page_rereads == 1);   // or the open page would save the old values over them
    // a value changed after the crash and not saved yet: it is the player's newest, so it stays
    good_start();
    set_put("one", "speed=900\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start());
    unsaved = set_now, page_rereads = 0;
    CHECK(mod_safestart_answer(0) == 0 && set_is("one", "speed=4\n") && !page_rereads);
    // a settings file that wasn't there: gone again, and back with the undo
    good_start();
    set_put("two", "level=3\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start() && set_is("two", NULL) && mod_safestart_offer(&o) && !strcmp(o.settings.name[0], "Mod Two"));
    CHECK(mod_safestart_answer(0) == 1 && set_is("two", "level=3\n"));
    // the load order alone, the cheats, and a mod turned off since
    good_start();
    put("romfs-enabled.txt", "two\none\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start() && mod_safestart_offer(&o) && o.order && !o.off.count && !o.on.count && !o.settings.count);
    CHECK(same("romfs-enabled.txt", "one\ntwo\n") && mod_safestart_answer(1) == 1);
    good_start();
    put("cheats-enabled.txt", "one\tFly\none\tCrash\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start() && mod_safestart_offer(&o) && o.cheats && !o.order && !o.off.count);
    CHECK(same("cheats-enabled.txt", "one\tFly\n") && mod_safestart_answer(0) == 1);
    CHECK(same("cheats-enabled.txt", "one\tFly\none\tCrash\n"));
    // a cheat on for one start goes out of the list by itself: no change by the player, and nothing to put back
    good_start();
    put("cheats-enabled.txt", "one\tFly\none\tOnce\tsession\n");
    CHECK(!start());
    put("cheats-enabled.txt", "one\tFly\n");
    crash_report("crash");
    CHECK(!start() && !without);
    crash_report("crash");
    CHECK(!start() && without);
    // everything at once; the settings of a mod that is new stay with it
    good_start();
    set_put("one", "speed=2\n"), set_put("new", "x=1\n");
    put("romfs-enabled.txt", "new\ntwo\none\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start() && mod_safestart_offer(&o) && o.off.count == 1 && o.settings.count == 1 && o.order);
    CHECK(set_is("one", "speed=1\n") && set_is("new", "x=1\n"));
    // the undo leaves alone what the player has changed since
    set_put("one", "speed=5\n");
    CHECK(mod_safestart_answer(0) == 0);
    CHECK(set_is("one", "speed=5\n") && same("romfs-enabled.txt", "new\ntwo\none\n"));
    // a mod deleted since the good start does not come back into the list
    good_start();
    char p[1300];
    snprintf(p, sizeof p, "%s/two/mod.json", mods);
    plat_file_delete(p);
    snprintf(p, sizeof p, "%s/two", mods);
    plat_fs_rmdir(p);
    put("romfs-enabled.txt", "one\nnew\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start() && mod_safestart_offer(&o) && o.off.count == 1 && !o.on.count);
    CHECK(same("romfs-enabled.txt", "one\n") && mod_safestart_answer(1) == 1);
}

// "Back to the last setup that worked": what a press says, and the start after it.
static int good_is(void) {
    SafeStartPaths p = {mods, state, crash, 0, settings, 0};
    return mod_safestart_good_state(&p);
}
static void back_on_request(void) {
    SafeStartOffer o;
    char undo[1300];
    kept_file("undo", undo);
    plat_file_delete(state);
    CHECK(good_is() == SAFESTART_GOOD_NONE);
    good_start();
    CHECK(good_is() == SAFESTART_GOOD_SAME);
    put("romfs-enabled.txt", "new\ntwo\n"), set_put("one", "speed=3\n");
    CHECK(good_is() == SAFESTART_GOOD_OTHER);
    CHECK(same("romfs-enabled.txt", "new\ntwo\n") && !plat_file_exists(undo));   // the look changes nothing
    // no crash at all: everything back, with its own words, also at a start after it, and the same undo
    CHECK(start_asked(SAFESTART_GOOD) && !without && mod_safestart_offer(&o) && o.kind == SAFESTART_ASKED);
    CHECK(o.off.count == 1 && o.on.count == 1 && o.settings.count == 1);
    CHECK(same("romfs-enabled.txt", "one\ntwo\n") && set_is("one", "speed=1\n") && good_is() == SAFESTART_GOOD_SAME);
    CHECK(start() && mod_safestart_offer(&o) && o.kind == SAFESTART_ASKED);
    CHECK(mod_safestart_answer(0) == 1 && same("romfs-enabled.txt", "new\ntwo\n") && set_is("one", "speed=3\n") && !plat_file_exists(undo));
    CHECK(!start());
    // out of a start without mods, which crashed twice before: the setup, no word about those crashes, the count from zero
    crash_report("crash");
    CHECK(start() && mod_safestart_offer(&o) && o.kind == SAFESTART_BACK);
    crash_report("crash");
    CHECK(!start() && without);
    put("romfs-enabled.txt", "new\n");
    crash_report("crash");
    CHECK(start_asked(SAFESTART_GOOD) && !without && mod_safestart_offer(&o) && o.kind == SAFESTART_ASKED);
    CHECK(same("romfs-enabled.txt", "one\ntwo\n") && mod_safestart_answer(1) == 1);
    crash_report("crash");   // the good setup crashes as well: once, then without mods
    CHECK(!start() && !without);
    crash_report("crash");
    CHECK(!start() && without);
    // a name in another language is not the mod's: without one at the top it is the id
    good_start();
    mod_file("new", "mod.json", "{\"id\": \"new\", \"card\": {\"text\": {\"ru\": {\"name\": \"Other\"}}}}");
    put("romfs-enabled.txt", "new\none\ntwo\n");
    CHECK(start_asked(SAFESTART_GOOD) && mod_safestart_offer(&o) && !strcmp(o.off.name[0], "new") && !strcmp(o.off.id[0], "new"));
    CHECK(mod_safestart_answer(1) == 1);
    // nothing differs any more at that start: no box
    good_start();
    CHECK(!start_asked(SAFESTART_GOOD) && !without && !plat_file_exists(undo));
}

// The undo over a restart, and damaged or missing files.
static void kept_files(void) {
    SafeStartOffer o;
    char undo[1300], good[1300], now_file[1300];
    kept_file("undo", undo), kept_file("good", good), kept_file("now", now_file);
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n"), set_put("one", "speed=7\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start());
    // closed without an answer, twice; it even went well once: the changes can still be had
    CHECK(start() && mod_safestart_offer(&o) && o.off.count == 1 && !strcmp(o.off.name[0], "New Mod") && o.settings.count == 1);
    settle();
    CHECK(start() && mod_safestart_answer(0) == 1);
    CHECK(same("romfs-enabled.txt", "one\ntwo\nnew\n") && set_is("one", "speed=7\n") && !plat_file_exists(undo));
    CHECK(!start() && !without);
    crash_report("crash");   // and crash again: back again
    CHECK(start() && same("romfs-enabled.txt", "one\ntwo\n"));
    // kept: never asked again
    CHECK(mod_safestart_answer(1) == 1 && !plat_file_exists(undo));
    CHECK(!start());
    // the player has changed everything it wrote: nothing left to offer
    put("romfs-enabled.txt", "one\ntwo\nnew\n"), set_put("one", "speed=1\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start());
    put("romfs-enabled.txt", "two\n");
    CHECK(!start() && !plat_file_exists(undo));

    // the good setup's file damaged: the lists' entries in mod-start.txt still say what was turned on since
    good_start();
    plat_file_write_atomic(good, "xcx mod setup 1 5\nfile 900 romfs-enabled.txt\none\n", 48);
    put("romfs-enabled.txt", "two\none\nnew\n"), set_put("one", "speed=7\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start() && mod_safestart_offer(&o) && o.off.count == 1 && !o.settings.count && !o.order);
    CHECK(same("romfs-enabled.txt", "two\none\n") && set_is("one", "speed=7\n"));
    CHECK(mod_safestart_answer(1) == 1);
    // another start's file is not taken for the good one
    good_start();
    Keep k;
    CHECK(keep_read(good, &k));
    k.stamp++;
    CHECK(keep_write(good, &k));
    keep_free(&k);
    put("romfs-enabled.txt", "two\none\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(!start() && same("romfs-enabled.txt", "two\none\n"));   // the order isn't known, no mod is new
    // no way back can be written (a folder is in its place): nothing is changed
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(!start());
    crash_report("crash");
    plat_file_mkdir_p(undo);
    CHECK(!start() && same("romfs-enabled.txt", "one\ntwo\nnew\n"));
    plat_fs_rmdir(undo);

    // the file itself: every cut of it reads as none, bytes come back as they were
    memset(&k, 0, sizeof k);
    k.stamp = 77;
    CHECK(keep_add(&k, "a", "x\r\nfile 3 b\nend 1\n", 19) && keep_add(&k, "gone", NULL, 0) && keep_add(&k, "empty", "", 0));
    CHECK(!keep_add(&k, "two\nlines", "", 0) && k.n == 3);
    CHECK(keep_write(now_file, &k));
    uint64_t n = 0;
    char *text = (char *)plat_file_read(now_file, &n);
    Keep back;
    CHECK(keep_read(now_file, &back) && back.stamp == 77 && back.n == 3 && back.f[0].n == 19 && !memcmp(back.f[0].text, k.f[0].text, 19));
    CHECK(!keep_get(&back, "gone")->text && !strcmp(keep_get(&back, "empty")->text, "") && !keep_get(&back, "b"));
    keep_free(&back), keep_free(&k);
    for (size_t cut = 1; cut + 1 < n; cut++) {
        plat_file_write_atomic(now_file, text, cut);
        if (keep_read(now_file, &back)) printf("FAIL: cut at %d reads\n", (int)cut), failures++, keep_free(&back);
    }
    free(text);
}

static int boot(int no_mods, int driven);
static char *state_text(void) {
    uint64_t n = 0;
    char *t = (char *)plat_file_read(state, &n);
    return t ? t : strdup("");
}
// Which starts keep a record: not one that ends by itself, nor a second copy of the game; one without mods does.
static void records(void) {
    int why;
    snprintf(g_state_path, sizeof g_state_path, "%s", state);
    g_test_hooks = 1, safe_start_key = 1, boot_mods = mods, boot_crash = crash;
    good_start();
    CHECK(!boot(0, 0));
    char *before = state_text(), *after;
    crash_report("crash");
    CHECK(!boot(0, 1) && !boot(1 - 1, 1));
    after = state_text();
    CHECK(!strcmp(before, after));
    free(after);
    second_copy = 1;
    CHECK(mod_safestart_wish_set(state, 1) && !boot(0, 0));   // the wish is the other copy's, too
    CHECK(mod_safestart_wish_take(state) == 1);
    after = state_text();
    CHECK(!strcmp(before, after));
    free(after), free(before);
    second_copy = 0;
    CHECK(!boot(0, 0));   // the crash above, counted
    crash_report("crash");
    CHECK(boot(0, 0) && mod_boot_box(&why) && why == MOD_BOOT_CRASHES);
    crash_report("crash");
    CHECK(!boot(0, 0) && mod_boot_box_due() == 2 && g_offer.kind == SAFESTART_BARE);
    CHECK(mod_safestart_answer(1) && mod_boot_box_due() == 1);
    crash_report("crash");
    CHECK(mod_boot_wish(-1) && !boot(0, 0));   // "Restart with mods" wins over the count
    // "Back to the last setup that worked": the wish, over --no-mods and the key, for one start
    good_start();
    put("romfs-enabled.txt", "new\n");
    CHECK(mod_boot_wish(MOD_WISH_GOOD) && !boot(1, 0) && mod_boot_box_due() == 2 && g_offer.kind == SAFESTART_ASKED && g_pad_done);
    CHECK(same("romfs-enabled.txt", "one\ntwo\n") && mod_safestart_wish_take(state) == 0 && mod_safestart_answer(1));
    safe_start_key = 0, boot_mods = boot_crash = NULL;
}

// One start as main.c makes it (runtime/mod_boot.c): 1 when it runs without mods.
static int boot(int no_mods, int driven) {
    mod_boot_off_now = 0, g_box = 0, g_why = 0, g_safe_offered = 0, g_pad_done = 1, g_pad_first = g_pad_since = 0;
    mod_boot_begin(no_mods, driven);
    return mod_boot_without_mods();
}
static void without_mods(void) {
    int why;
    snprintf(g_state_path, sizeof g_state_path, "%s", state);   // else the file beside this test's exe
    g_test_hooks = 1;   // the keyboard of who runs the test counts for nothing
    CHECK(mod_boot_decide(0, 0, 0) == MOD_BOOT_NORMAL && mod_boot_decide(0, 0, 1) == MOD_BOOT_KEY);
    CHECK(mod_boot_decide(0, 1, 0) == MOD_BOOT_ARG && mod_boot_decide(1, 0, 0) == MOD_BOOT_WISH);
    CHECK(mod_boot_decide(MOD_WISH_GOOD, 1, 1) == MOD_BOOT_NORMAL && mod_boot_decide(-1, 1, 1) == MOD_BOOT_NORMAL);   // "Restart with mods" wins over all the rest

    put("enabled.txt", "good\n");
    CHECK(!start());
    settle();
    uint64_t n = 0;
    char *before = (char *)plat_file_read(state, &n), *after;
    CHECK(!boot(0, 0) && !mod_boot_box(&why) && !mod_boot_box_due());
    // --no-mods: neither the lists nor the start record change (test boots leave it alone), nor does the good set (crash_table)
    CHECK(boot(1, 0) && mod_boot_box(&why) && why == MOD_BOOT_ARG && mod_boot_box_due() == 2);
    after = (char *)plat_file_read(state, &n);
    CHECK(before && after && !strcmp(before, after));
    free(after);
    mod_boot_box_answered();
    CHECK(!mod_boot_box(&why) && mod_boot_box_due() == 1);
    CHECK(boot(1, 1) && !mod_boot_box(&why) && !mod_boot_box_due());   // ends by itself: no box

    // the wish: one start, then gone, the rest of the file as it was; with mods over a --no-mods that comes again
    CHECK(mod_boot_restart(1) == 1 && restarts == 1);
    CHECK(boot(0, 0) && mod_boot_box(&why) && why == MOD_BOOT_WISH);
    after = (char *)plat_file_read(state, &n);
    CHECK(before && after && !strcmp(before, after));
    free(after);
    CHECK(!boot(0, 0));
    CHECK(mod_boot_restart(0) == 1 && !boot(1, 0));
    CHECK(boot(1, 0));
    // the wish outlasts the good mark a start still running writes, and goes when the restart fails
    CHECK(!start());
    CHECK(mod_safestart_wish_set(state, 1));
    settle();
    CHECK(mod_safestart_wish_take(state) == 1 && mod_safestart_wish_take(state) == 0);
    restart_fails = 1;
    CHECK(!mod_boot_restart(1) && mod_safestart_wish_take(state) == 0);
    restart_fails = 0;
    // no file yet; and a file that can't be written (a folder is in its place)
    char p[1300];
    snprintf(p, sizeof p, "%s/none.txt", dir);
    CHECK(!mod_safestart_wish_take(p) && !plat_file_exists(p));
    CHECK(mod_safestart_wish_set(p, 1) && mod_safestart_wish_take(p) == 1);
    CHECK(!mod_safestart_wish_set(mods, 1) && !mod_safestart_wish_take(mods));

    // L and R: held long enough, soon enough, in a start with mods
    restarts = 0;
    g_pad_done = 0, g_pad_first = g_pad_since = 0;
    mod_boot_pad(1ull << 6);
    mod_boot_pad(PAD_L_R);
    CHECK(!restarts && !g_pad_done);
    g_pad_since -= PAD_HOLD_MS;
    mod_boot_pad(PAD_L_R | 1);
    CHECK(restarts == 1 && g_pad_done && mod_safestart_wish_take(state) == 1);
    g_pad_done = 0, g_pad_since = 0, g_pad_first = plat_now_ms() - PAD_WAIT_MS - 1;
    mod_boot_pad(0);
    CHECK(g_pad_done);
    // a refused save is said once
    mod_boot_save_refused();
    CHECK(mod_boot_take_save_refused() && !mod_boot_take_save_refused());
    free(before);
    mod_boot_off_now = 0;
}

// An updated mod whose version from the good start is kept (mod_journal.h).
static int exists(const char *name) {
    char p[1300];
    snprintf(p, sizeof p, "%s/%s", mods, name);
    return plat_fs_kind(p) != PLAT_FS_MISSING;
}
static uint64_t good_mark[2];
static int ran_good(const char *parent, const char *id) { return mod_mark(parent, id) == good_mark[!strcmp(id, "two")]; }
static void next_version(const char *id, const char *text) {   // as an update leaves it
    char from[1300], to[1300], old[1300];
    snprintf(from, sizeof from, "%s/%s", mods, id), snprintf(old, sizeof old, "%s/.was-%s-1", mods, id);
    snprintf(to, sizeof to, "%s/.versions/%s", mods, id);
    plat_fs_rename(from, old, 0);
    mod_journal_keep(mods, old, id);
    mod_file(id, "main.lua", text);
    CHECK(exists(id) && plat_fs_kind(to) == PLAT_FS_DIR);
}
static int start_swaps(void) {   // mod_boot_begin's order
    mod_journal_start(mods, 1, modlib_placed);
    return start();
}
static void versions_before(void) {
    SafeStartOffer o;
    mod_journal_good(ran_good);
    mod_file("one", "main.lua", "one 1.0"), mod_file("two", "main.lua", "two 1.0");
    lists("one\ntwo\n", "", "");
    CHECK(!start_swaps());
    settle();
    good_mark[0] = mod_mark(mods, "one"), good_mark[1] = mod_mark(mods, "two");

    next_version("one", "one 1.1"), next_version("two", "two 1.1 with more");
    CHECK(!start_swaps());
    crash_report("crash");
    placed = 0;
    CHECK(start_swaps());   // both go back and stay on, nothing goes off
    CHECK(mod_safestart_offer(&o) && o.back.count == 2 && !o.updated.count && !o.off.count && placed == 2);
    CHECK(same("one/main.lua", "one 1.0") && same("two/main.lua", "two 1.0") && same("enabled.txt", "one\ntwo\n"));
    CHECK(same(".versions/one/main.lua", "one 1.1") && same(".versions/two/main.lua", "two 1.1 with more"));
    CHECK(start_swaps());   // no answer yet: the same offer at the next start
    CHECK(mod_safestart_offer(&o) && o.back.count == 2);

    disk_full = 1;
    CHECK(mod_safestart_answer(0) == -1);   // nothing is back, and it says so
    disk_full = 0;
    CHECK(start_swaps() && mod_safestart_offer(&o) && o.back.count == 2);

    // "Put my changes back": they run, so at the next start
    CHECK(mod_safestart_answer(0) == 1);
    CHECK(same("one/main.lua", "one 1.0"));
    CHECK(!start_swaps());
    CHECK(same("one/main.lua", "one 1.1") && same("two/main.lua", "two 1.1 with more") && same(".versions/one/main.lua", "one 1.0"));
    crash_report("crash");
    CHECK(start_swaps() && same("one/main.lua", "one 1.0"));   // it crashes again: back again
    CHECK(mod_safestart_answer(1) == 1);
    CHECK(!start_swaps());
    settle();

    // an update asked for since the crash is one more change: it gets its chance
    next_version("one", "one 1.2");
    CHECK(!start_swaps());
    crash_report("crash");
    char ready[1300];
    snprintf(ready, sizeof ready, "%s/.install-one", mods);
    mod_file(".install-one", "main.lua", "one 1.3, mended");
    const ModJournalItem item = {"one", ready, 0};
    CHECK(mod_journal_put(mods, &item, 1));
    CHECK(!start_swaps() && same("one/main.lua", "one 1.3, mended") && same(".versions/one/main.lua", "one 1.0"));   // the good one stays kept
    crash_report("crash");
    changed_copy = 1;   // the player has changed 1.3: theirs is kept where nothing deletes it
    CHECK(start_swaps() && same("one/main.lua", "one 1.0") && same(".previous/one/main.lua", "one 1.3, mended") && !exists(".versions/one"));
    changed_copy = 0;
    CHECK(mod_safestart_answer(0) == 0);   // not among the versions any more
    CHECK(!start_swaps() && same("one/main.lua", "one 1.0"));
    settle();

    // the player's wish for the last setup that worked; Put back calls off nothing else
    next_version("two", "two 1.4");
    CHECK(!start_swaps());
    SafeStartPaths p = {mods, state, crash, 0, settings, 0};
    CHECK(mod_safestart_good_state(&p) == SAFESTART_GOOD_OTHER);
    CHECK(start_asked(SAFESTART_GOOD) && mod_safestart_offer(&o) && o.kind == SAFESTART_ASKED && o.back.count == 1);
    CHECK(same("two/main.lua", "two 1.0") && mod_safestart_good_state(&p) == SAFESTART_GOOD_SAME);
    CHECK(mod_safestart_answer(1) == 1);

    // the version from then is there, but can't change places: off, as without one
    next_version("two", "two 1.5"), next_version("one", "one 1.5");
    CHECK(!start_swaps());
    crash_report("crash");
    char lock[1300];
    int err;
    snprintf(lock, sizeof lock, "%s/.queue/lock", mods);
    PlatFile *f = plat_fs_open(lock, 1, &err);
    CHECK(f && plat_file_lock(f, 100) == PLAT_LOCK_OK);
    CHECK(start() && mod_safestart_offer(&o) && !o.back.count && o.updated.count == 2);
    if (f) plat_file_unlock(f), plat_file_close(f);
    CHECK(same("enabled.txt", "") && same("one/main.lua", "one 1.5") && exists(".versions/one"));
    CHECK(mod_safestart_answer(0) == 1 && same("enabled.txt", "one\ntwo\n"));
    mod_journal_good(NULL);
}

// A second time the setup is put back while the first has no answer: "Put my changes back" leads to before the first.
static void put_back_twice(void) {
    SafeStartOffer o;
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n"), set_put("one", "speed=7\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start() && same("romfs-enabled.txt", "one\ntwo\n"));   // no answer
    settle();
    put("romfs-enabled.txt", "two\n"), put("cheats-enabled.txt", "one\tFly\none\tCrash\n");   // and another change, which crashes too
    CHECK(start());
    crash_report("crash");
    CHECK(start() && mod_safestart_offer(&o) && o.kind == SAFESTART_BACK && !strcmp(o.off.name[0], "New Mod"));
    CHECK(o.off.count == 1 && !o.on.count && o.settings.count == 1 && o.cheats);
    CHECK(same("romfs-enabled.txt", "one\ntwo\n") && set_is("one", "speed=1\n") && same("cheats-enabled.txt", "one\tFly\n"));
    CHECK(start());   // the same at the next start
    CHECK(mod_safestart_answer(0) == 1 && same("romfs-enabled.txt", "one\ntwo\nnew\n") && set_is("one", "speed=7\n"));
    CHECK(same("cheats-enabled.txt", "one\tFly\none\tCrash\n"));

    // on request after a crash, and a setting the player has changed since the first time: theirs now
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n"), set_put("one", "speed=7\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start());
    set_put("one", "speed=8\n");
    CHECK(start());
    settle();   // speed=8 is part of the good setup from here on
    put("romfs-enabled.txt", "two\n");
    CHECK(start_asked(SAFESTART_GOOD) && mod_safestart_offer(&o) && o.kind == SAFESTART_ASKED && o.off.count == 1 && !o.settings.count);
    CHECK(mod_safestart_answer(0) == 1 && same("romfs-enabled.txt", "one\ntwo\nnew\n") && set_is("one", "speed=8\n"));

    // a second time that leads a list back to what it was before the first: no change any more, the rest still is one
    good_start();
    put("romfs-enabled.txt", "two\n"), set_put("one", "speed=7\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start());
    put("romfs-enabled.txt", "two\n");
    CHECK(start());
    settle();   // "two" went well this time
    put("romfs-enabled.txt", "one\n");
    CHECK(start_asked(SAFESTART_GOOD) && same("romfs-enabled.txt", "two\n") && mod_safestart_offer(&o));
    CHECK(!o.on.count && !o.off.count && o.settings.count == 1);
    CHECK(start() && mod_safestart_offer(&o) && !o.on.count && !o.off.count && o.settings.count == 1);
    CHECK(mod_safestart_answer(0) == 1 && same("romfs-enabled.txt", "two\n") && set_is("one", "speed=7\n"));

    // a second time with nothing to do leaves the first's as it was
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start() && start_asked(SAFESTART_GOOD));
    CHECK(mod_safestart_answer(0) == 1 && same("romfs-enabled.txt", "one\ntwo\nnew\n"));

    // a mod that went back to its kept version the first time still does so in the undo
    mod_journal_good(ran_good);
    mod_file("one", "main.lua", "one 1.0"), mod_file("two", "main.lua", "two 1.0");
    good_start();
    good_mark[0] = mod_mark(mods, "one"), good_mark[1] = mod_mark(mods, "two");
    next_version("one", "one 2.0");
    CHECK(!start_swaps());
    crash_report("crash");
    CHECK(start_swaps() && mod_safestart_offer(&o) && o.back.count == 1 && same("one/main.lua", "one 1.0"));
    settle();
    next_version("two", "two 2.0 with more"), put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(start_swaps());
    crash_report("crash");
    CHECK(start_swaps() && mod_safestart_offer(&o) && o.back.count == 2 && o.off.count == 1 && same("two/main.lua", "two 1.0"));
    CHECK(mod_safestart_answer(0) == 1 && same("romfs-enabled.txt", "one\ntwo\nnew\n"));
    CHECK(!start_swaps() && same("one/main.lua", "one 2.0") && same("two/main.lua", "two 2.0 with more"));
    mod_journal_good(NULL);
}

// The start ended at every step of putting the setup back: the next one ends with the whole of it, the offer, and the count.
static int start_cut(int asked, int at) {   // 1: it got to the end
    cut_steps = 0, cut_at = at;
    if (setjmp(cut_back)) return 0;
    mod_journal_start(mods, asked != SAFESTART_GOOD, modlib_placed);
    start_asked(asked);
    cut_at = -1;
    return 1;
}
static void put_back_cut(int asked, int next, int older, int turns_on) {
    int at = 0, whole = 0;
    mod_journal_good(ran_good);
    for (; !whole && at < 60; at++) {
        SafeStartOffer o;
        const int before = failures;
        placed_turns_on = 0;
        mod_file("one", "main.lua", "one 1.0"), mod_file("two", "main.lua", "two 1.0");
        good_start();
        put("enabled.txt", "one\n");
        CHECK(!start());
        settle();
        good_mark[0] = mod_mark(mods, "one"), good_mark[1] = mod_mark(mods, "two");
        if (older) {
            set_put("two", "level=9\n");
            CHECK(!start());
            crash_report("crash");
            CHECK(start());
            settle();
        }
        next_version("one", "one 2.0"), next_version("two", "two 2.0 with more");
        if (!turns_on) put("romfs-enabled.txt", "new\ntwo\none\n");
        put("enabled.txt", "one\nnew\n"), set_put("one", "speed=7\n");
        start_swaps();
        if (asked == SAFESTART_USUAL) crash_report("crash");
        placed_turns_on = turns_on;
        whole = start_cut(asked, at);
        mod_safestart_reset();
        mod_journal_start(mods, next == SAFESTART_USUAL, modlib_placed);
        if (next == SAFESTART_WITHOUT) {
            CHECK(!start_asked(next));
            settle();
            mod_journal_start(mods, 1, modlib_placed);
        }
        // a cut before anything was done to the disk is a start that never was; one on request lost its wish with it
        const int offered = start();
        const int never = asked == SAFESTART_GOOD && at == 0;
        CHECK(!never || offered == older);
        if (!never) {
            CHECK(offered && !without && mod_safestart_offer(&o) && o.kind == (asked == SAFESTART_GOOD ? SAFESTART_ASKED : SAFESTART_BACK));
            CHECK(o.off.count == 1 && !strcmp(o.off.name[0], "New Mod") && o.back.count == 2 && o.settings.count == 1 + older);
            CHECK(same("romfs-enabled.txt", "one\ntwo\n") && same("enabled.txt", "one\n") && set_is("one", "speed=1\n") && set_is("two", NULL));
            CHECK(same("one/main.lua", "one 1.0") && same("two/main.lua", "two 1.0"));
            placed_turns_on = 0;
            CHECK(mod_safestart_answer(0) == 1);
            CHECK(same("romfs-enabled.txt", turns_on ? "one\ntwo\n" : "new\ntwo\none\n") && same("enabled.txt", "one\nnew\n"));
            CHECK(set_is("one", "speed=7\n") && set_is("two", older ? "level=9\n" : NULL));
            CHECK(!start_swaps() && same("one/main.lua", "one 2.0") && same("two/main.lua", "two 2.0 with more"));
        }
        if (failures != before) printf("  with the end at step %d (asked %d, then %d, older %d, on %d)\n", at, asked, next, older, turns_on);
        put("enabled.txt", ""), mod_safestart_answer(1), start(), mod_safestart_answer(1), settle();
    }
    placed_turns_on = 0;
    printf("%d steps\n", at);
    CHECK(whole && at > 8);
    mod_journal_good(NULL);
}
// How the crashes count after such an end: this is still the first; the next is the second, and leads to a start without mods.
static void crashes_after_a_cut(void) {
    int whole = 0;
    for (int at = 0; !whole && at < 60; at++) {
        good_start();
        put("romfs-enabled.txt", "new\none\n"), set_put("one", "speed=7\n");
        CHECK(!start());
        crash_report("crash");
        whole = start_cut(SAFESTART_USUAL, at);
        mod_safestart_reset();
        CHECK(start() && !without && same("romfs-enabled.txt", "one\ntwo\n"));
        crash_report("crash");
        CHECK(!start() && without);
        settle();
        CHECK(start() && mod_safestart_answer(1) == 1);
        settle();
    }
}

// A put-back that ends the game each time isn't tried for ever: the fourth start runs, without mods, and the way back is still there.
static void put_back_never_ends(void) {
    int stuck = 0;
    for (int at = 1; at < 8; at++) {   // the later the cut, the less is left to do for the next start, which then gets through
        SafeStartOffer o;
        int cuts = 0;
        good_start();
        put("romfs-enabled.txt", "new\none\n"), set_put("one", "speed=7\n");
        CHECK(!start());
        for (int i = 0; i < 3; i++) {
            crash_report("crash");
            cuts += !start_cut(SAFESTART_USUAL, at);
            mod_safestart_reset();
        }
        if (cuts < 3) {
            settle(), mod_safestart_answer(1), start(), mod_safestart_answer(1), settle();
            continue;
        }
        stuck++;
        crash_report("crash");
        CHECK(!start() && without);
        settle();
        CHECK(!start() || (mod_safestart_offer(&o) && o.kind == SAFESTART_BACK));
        CHECK(!without);
        crash_report("crash");
        CHECK(!start() && without);   // the next crash with mods: without them again
        settle();
        mod_safestart_answer(1), start(), mod_safestart_answer(1), settle();
    }
    printf("%d cuts that come back\n", stuck);
    CHECK(stuck >= 2);
    // two that ended for another reason, then one that gets through: put back as ever
    good_start();
    put("romfs-enabled.txt", "new\none\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(!start_cut(SAFESTART_USUAL, 3));
    mod_safestart_reset();
    CHECK(!start_cut(SAFESTART_USUAL, 3));
    mod_safestart_reset();
    CHECK(start() && !without && same("romfs-enabled.txt", "one\ntwo\n"));
    settle(), mod_safestart_answer(1);
}

// The run marker of the run before (main.c run_marker_check): which ends count as a crash.
static int marker_crashed(const char *text, int records) {
    const RunMarker m = run_marker_read(text);
    return run_marker_crashed(&m, records);
}
static void ends(void) {
    const RunMarker m = run_marker_read("pid 4242\nstart 1700000000\nfreeze recovered\n");
    CHECK(m.pid == 4242 && m.start == 1700000000 && m.froze && m.recovered);
    const char *plain = "pid 1\nstart 2\n", *frozen = "pid 1\nstart 2\nfreeze\n", *back = "pid 1\nstart 2\nfreeze recovered\n";
    CHECK(!marker_crashed(plain, 0) && !marker_crashed(plain, -1) && marker_crashed(plain, 1));
    CHECK(marker_crashed(frozen, 0) && marker_crashed(frozen, -1) && marker_crashed(frozen, 1));
    CHECK(!marker_crashed(back, 0) && !marker_crashed(back, -1) && marker_crashed(back, 1));   // recovered, then ended by hand; or crashed
    CHECK(!marker_crashed(NULL, -2) && marker_crashed(NULL, 1));   // an empty marker
}

// The watch's looks, a second apart, and what the run marker would say (boot.c freeze_watch, main.c).
static void freezes(void) {
    FreezeCount c = {.seen = 100};
    const char *mark = "";
    int64_t frame = 100;
    for (int i = 1; i <= 62; i++) {
        const int frozen = (i > 5 && i <= 25) || i > 40;   // frozen, recovered, frozen again until the end
        if (!frozen) frame += 1000;
        const int is = freeze_look(&c, frame, 1000, 0, 15000);
        if (is == FREEZE_BEGAN) mark = "freeze\n";
        if (is == FREEZE_ENDED) mark = "freeze recovered\n";
        CHECK((is == FREEZE_BEGAN) == (i == 20 || i == 55) && (is == FREEZE_ENDED) == (i == 26));
        if (i == 50) CHECK(!marker_crashed(mark, 0));
    }
    CHECK(marker_crashed(mark, 0));
    // out of focus, and the PC asleep: no freeze
    memset(&c, 0, sizeof c);
    for (int i = 0; i < 60; i++) CHECK(freeze_look(&c, 0, 1000, i % 10 == 9, 15000) == FREEZE_NOTHING);
    CHECK(freeze_look(&c, 0, 3600000, 0, 15000) == FREEZE_NOTHING);
}

// A start that hangs before its first frame (boot.c start_watch): each part of the start has its own time, the wait for shaders none.
static void start_hangs(void) {
    FreezeCount c = {.seen = START_MODS};
    for (int i = 0; i < 29; i++) CHECK(freeze_look(&c, START_MODS, 500, 0, 15000) == FREEZE_NOTHING);
    CHECK(freeze_look(&c, START_MODS, 500, 0, 15000) == FREEZE_BEGAN);
    CHECK(freeze_look(&c, START_BOOT, 500, 0, 60000) == FREEZE_ENDED);   // only slow: the marker is taken back
    for (int i = 0; i < 119; i++) CHECK(freeze_look(&c, START_BOOT, 500, 0, 60000) == FREEZE_NOTHING);
    for (int i = 0; i < 1000; i++) CHECK(freeze_look(&c, START_SHADERS, 500, 1, 60000) == FREEZE_NOTHING);
    for (int i = 0; i < 119; i++) CHECK(freeze_look(&c, START_GAME, 500, 0, 60000) == FREEZE_NOTHING);
}

// Which ends of a run are a hang (main.c run_marker_check).
static int marker_hung(const char *text, int crash, int hung) {
    const RunMarker m = run_marker_read(text);
    return run_marker_hung(&m, crash, hung);
}
static void hung_ends(void) {
    const char *plain = "pid 1\nstart 2\n", *stopped = "pid 1\nstart 2\nstart stopped\n", *frozen = "pid 1\nstart 2\nfreeze\n",
               *back = "pid 1\nstart 2\nfreeze recovered\n";
    CHECK(!marker_hung(NULL, 0, 0) && !marker_hung(plain, 0, 0) && !marker_hung(back, 0, 0));   // ended early, or while it ran
    CHECK(marker_hung(stopped, 0, 0) && marker_hung(frozen, 0, 0) && marker_hung(plain, 0, 1));
    CHECK(!marker_hung(plain, 1, 0) && !marker_hung(frozen, 1, 0) && !marker_hung(stopped, 1, 1));   // a crash is what ended it
    CHECK(!marker_crashed(stopped, 0) && run_marker_read(stopped).start == 2);
}

// What a normal exit leaves (main.c run_marker_clear): nothing, or the marker moved aside when no frame came at that moment.
static long long left(const char *text, int frozen) {
    char path[4200], aside[4300];
    snprintf(path, sizeof path, "%s.running", state);
    run_marker_aside(path, aside, sizeof aside);
    CHECK(plat_file_write(path, text, strlen(text)));
    run_marker_leave(path, aside, frozen);
    CHECK(!plat_file_exists(path) && plat_file_exists(aside) == frozen);   // never a run marker: that would read as a crash
    run_marker_leave(path, aside, frozen);   // a second hook changes nothing
    const long long start = run_marker_take_aside(aside);
    CHECK(!plat_file_exists(aside) && !run_marker_take_aside(aside));   // once
    return start;
}
static void closed_ends(void) {
    CHECK(!left("pid 1\nstart 2\n", 0) && !left("pid 1\nstart 2\nfreeze recovered\n", 0));   // closed while it ran, or again after a freeze
    CHECK(left("pid 1\nstart 2\nfreeze\n", 1) == 2 && left("pid 1\nstart 3\nstart stopped\n", 1) == 3);
    CHECK(!left("pid 1\nstart 2\nfreeze recovered\n", 1));   // its frames came back as it was closed
}

// The question after a start that hung (mod_boot.h). Each start as main.c makes it; the marker of the one before by hand.
static int64_t run_no;
static int next_start(int hung, int says) {   // 1: it asked; mod_boot_without_mods() has the outcome
    hung_before = hung ? run_start : 0;
    run_start = 1800000000 + ++run_no;
    asks = watched = 0, answer = says;
    boot(0, 0);
    CHECK(!menu_up && watched == !mod_boot_without_mods());
    return asks;
}
static void asks_after_a_hang(void) {
    int why;
    snprintf(g_state_path, sizeof g_state_path, "%s", state);
    g_test_hooks = 1, safe_start_key = 1, boot_mods = mods, boot_crash = crash;
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(!next_start(0, 1) && !next_start(0, 1));   // a normal end, a closed window, one ended early
    CHECK(next_start(1, 0) && !mod_boot_without_mods() && !mod_boot_box_due());   // as usual: the lists stay, nothing else is said
    CHECK(next_start(1, -1) && !mod_boot_without_mods());   // it hung again: asked again; Esc
    CHECK(next_start(1, -2) && !mod_boot_without_mods());   // no window for it
    CHECK(same("romfs-enabled.txt", "one\ntwo\nnew\n"));
    CHECK(next_start(1, 1) && mod_boot_without_mods() && !mod_boot_box(&why) && why == MOD_BOOT_HUNG);   // and no second box
    CHECK(same("romfs-enabled.txt", "one\ntwo\nnew\n"));
    CHECK(!next_start(1, 1) && !mod_boot_without_mods());   // that one hung without mods: they aren't what to ask about
    // the report run_marker_check writes of a frozen run's end is no crash
    crash_report("ended without a report");
    CHECK(next_start(1, 0) && !mod_boot_without_mods() && !mod_boot_box_due());
    CHECK(same("romfs-enabled.txt", "one\ntwo\nnew\n"));
    // but a crash is one, also when the run had hung: no question, the good setup is back, and its undo outlasts a hang
    crash_report("crash");
    CHECK(!next_start(1, 1) && mod_boot_box_due() == 2 && same("romfs-enabled.txt", "one\ntwo\n"));
    CHECK(next_start(1, 0) && mod_boot_box_due() == 2 && g_offer.kind == SAFESTART_BACK);
    // the count: that crash, a hang, a crash again = the second in a row
    crash_report("crash");
    CHECK(!next_start(0, 0) && mod_boot_without_mods() && mod_boot_box(&why) && why == MOD_BOOT_CRASHES);
    CHECK(!next_start(0, 0));
    CHECK(mod_safestart_answer(1));
    // an offer that has no answer yet outlasts a hang and either answer to its question
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(!next_start(0, 0));
    crash_report("crash");
    CHECK(!next_start(0, 0) && mod_boot_box_due() == 2 && same("romfs-enabled.txt", "one\ntwo\n"));
    CHECK(next_start(1, 1) && mod_boot_without_mods());
    CHECK(!next_start(0, 0) && mod_boot_box_due() == 2 && g_offer.kind == SAFESTART_BACK && same("romfs-enabled.txt", "one\ntwo\n"));
    CHECK(next_start(1, 0) && mod_boot_box_due() == 2);
    CHECK(mod_safestart_answer(0) == 1 && same("romfs-enabled.txt", "one\ntwo\nnew\n"));   // and "Put my changes back" still does
    // nothing that a start without mods would leave out: no list, or one that names a mod that is gone. Each of the three lists counts
    good_start();
    CHECK(!next_start(0, 0));
    lists("", "", "");
    CHECK(!next_start(1, 1) && !mod_boot_without_mods());
    lists("", "gone\n", "");
    CHECK(!next_start(1, 1));
    lists("one\n", "", "");
    CHECK(next_start(1, 0));
    lists("", "", "two:lib\n");
    CHECK(next_start(1, 0));
    // a start that went well, then hung: it played, so no question
    good_start();
    CHECK(!next_start(0, 0));
    mod_safestart_settled(&g_paths);
    CHECK(!next_start(1, 1));
    // the hung run was another one than the start on record (a test run in between); a wish, --no-mods, a driven start, a second copy, a test boot
    hung_before = 77, run_start++, asks = 0;
    CHECK(!boot(0, 0) && !asks);
    hung_before = run_start;
    CHECK(boot(1, 0) && !asks);   // --no-mods; it is the start on record now, without mods
    CHECK(!next_start(0, 0));
    hung_before = run_start;
    CHECK(!boot(0, 1) && !asks);
    second_copy = 1;
    CHECK(!boot(0, 0) && !asks);
    // and it asks nothing of the first copy's next start: neither its rows nor L and R
    mod_boot_pad(PAD_L_R);
    plat_sleep_ms(PAD_HOLD_MS + 50);
    const int before = restarts;
    mod_boot_pad(PAD_L_R);
    CHECK(mod_boot_shared() && !mod_boot_wish(MOD_WISH_WITHOUT) && !mod_boot_restart(1) && !mod_boot_restart(0) && restarts == before);
    CHECK(boot(1, 0) && !mod_boot_box_due());   // --no-mods from the first player's game: no box that could only fail
    second_copy = 0, safe_start_key = 0;
    CHECK(!boot(0, 0) && !asks);
    safe_start_key = 1;
    CHECK(mod_boot_wish(MOD_WISH_WITH) && !boot(0, 0) && !asks);
    hung_before = run_start = 0, safe_start_key = 0, boot_mods = boot_crash = NULL;
    mod_boot_off_now = 0;
}

// A file of the setup that is there but can't be read at one start.
static void held_files(void) {
    static const char *const file[] = {"romfs-enabled.txt", "enabled.txt", "cheats-enabled.txt", "mod-settings/one.ini"};
    SafeStartOffer o;
    for (int i = 0; i < 4; i++) {
        const int before = failures;
        // a start that goes well: what it had isn't taken for the good setup
        good_start();
        settle();
        held = file[i];
        CHECK(!start() && !without);
        settle();
        held = NULL;
        CHECK(!start() && !without);
        put("romfs-enabled.txt", "one\ntwo\nnew\n"), set_put("one", "speed=7\n");
        CHECK(!start());
        crash_report("crash");
        // the start after a crash: as it is, and the next one puts the good setup back
        held = file[i];
        CHECK(!start() && !without);
        held = NULL;
        CHECK(same("romfs-enabled.txt", "one\ntwo\nnew\n") && set_is("one", "speed=7\n") && same("cheats-enabled.txt", "one\tFly\n"));
        CHECK(start() && mod_safestart_offer(&o) && o.off.count == 1 && same("romfs-enabled.txt", "one\ntwo\n") && set_is("one", "speed=1\n"));
        // the offer waits over such a start; the undo waits when its file can't be read
        held = i == 3 ? file[3] : file[0];
        CHECK(!start());
        held = NULL;
        CHECK(start());
        held = i == 3 ? file[3] : file[0];
        CHECK(mod_safestart_answer(0) == -1);
        held = NULL;
        CHECK(same("romfs-enabled.txt", "one\ntwo\n") && set_is("one", "speed=1\n"));
        CHECK(start() && mod_safestart_answer(0) == 1 && same("romfs-enabled.txt", "one\ntwo\nnew\n") && set_is("one", "speed=7\n"));
        // two crashes, the second in such a start: without mods
        good_start();
        crash_report("crash");
        held = file[i];
        CHECK(!start() && !without);
        crash_report("crash");
        CHECK(!start() && without);
        held = NULL;
        settle();
        if (failures != before) printf("  with %s held\n", file[i]);
    }
    // mod-start.txt and undo.txt themselves: nothing is lost, and nothing half done passes for done
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(!start());
    crash_report("crash");
    held = "mod-start.txt";
    CHECK(!mod_safestart_wish_set(state, 1) && !mod_safestart_wish_take(state));
    CHECK(!start());
    held = NULL;
    settle();   // of a start that isn't written down
    CHECK(!start_cut(SAFESTART_USUAL, 2));   // ends while it puts the setup back
    held = "undo.txt";
    CHECK(!start());
    held = NULL;
    CHECK(start() && mod_safestart_offer(&o) && o.off.count == 1 && same("romfs-enabled.txt", "one\ntwo\n"));
    CHECK(mod_safestart_answer(0) == 1 && same("romfs-enabled.txt", "one\ntwo\nnew\n"));
}

// Nothing can be written: a crash can't be counted, so the start after it has no mods, until there is room again.
static void cannot_write(int how) {
    good_start();
    disk_full = how;
    CHECK(!start() && !without);   // no crash: as ever
    disk_full = 0;
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(!start());
    crash_report("crash");
    disk_full = how;
    for (int i = 0; i < 3; i++) CHECK(!start() && without);
    CHECK(!start_asked(SAFESTART_WITH) && !without);   // unless they are asked for
    CHECK(!mod_safestart_wish_set(state, 1));          // "Restart without mods" says that it can't
    disk_full = 0;
    CHECK(same("romfs-enabled.txt", "one\ntwo\nnew\n"));   // nothing half done
    CHECK(start() && !without && same("romfs-enabled.txt", "one\ntwo\n"));
    disk_full = how;
    CHECK(mod_safestart_answer(0) == -1);
    disk_full = 0;
    CHECK(same("romfs-enabled.txt", "one\ntwo\n"));
    CHECK(start() && mod_safestart_answer(1) == 1);
    settle();
    // from after a start that went well on: the record says so for good, and no crash after it is in it
    good_start(), settle();
    disk_full = how;
    CHECK(!start() && !without);
    crash_report("freeze");
    CHECK(!start() && !without);
    for (int i = 0; i < 3; i++) {
        if (!i) crash_report("crash");
        else disk_full = 0, put_later(crash, ""), disk_full = how;   // a full disk can leave an empty report
        CHECK(!start() && without);
    }
    disk_full = 0;
    CHECK(!start());
    settle();
    // from a start without mods on
    good_start();
    CHECK(!start_asked(SAFESTART_WITHOUT));
    disk_full = how;
    crash_report("crash");
    for (int i = 0; i < 3; i++) CHECK(!start() && without);
    disk_full = 0;
    settle();
    // room again while a start goes on whose record wasn't written: the crashed setup on record doesn't become the good one
    for (int asked = 0; asked < 2; asked++) {
        good_start(), settle();
        put("romfs-enabled.txt", "one\ntwo\nnew\n");
        CHECK(!start());
        crash_report("crash");
        disk_full = how;
        start_asked(asked ? SAFESTART_WITH : SAFESTART_USUAL);
        CHECK(asked ? !without : without);
        disk_full = 0;
        settle();
        CHECK(start() && !without && same("romfs-enabled.txt", "one\ntwo\n"));
        CHECK(mod_safestart_answer(1) == 1);
        settle();
    }
    // a run without mods whose record wasn't written: a mod switched in it never runs, so it isn't written down as if it did
    good_start(), settle();
    disk_full = how;
    start_asked(SAFESTART_WITHOUT);
    disk_full = 0;
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(!switched());
}
// Files of ours that hold something else (a disk error, an edit): the game starts, with the player's own lists.
static void damaged_files(void) {
    static const char *const junk[] = {"", "\n\n", "start\nstate starting\ncrashes 99999999999999999999\ntries -5\nnow lua\nmark now\n",
                                       "start 1\nstate starting\nreport 0 0\ntries 4000\ngood-set\ngood romfs ../../x\nnow romfs \n", "\x01\xff\xfe{]\"no end"};
    char *big = (char *)malloc(300001);
    memset(big, 'n', 300000), big[300000] = 0;
    for (int i = 0; i < 6; i++)
        for (int what = 0; what < 4; what++) {
            static const char *const file[] = {"now", "good", "undo"};
            char p[1300];
            const char *t = i < 5 ? junk[i] : big;
            good_start();
            if (what < 3) kept_file(file[what], p);
            else snprintf(p, sizeof p, "%s", state);
            crash_report("crash");
            plat_file_write_atomic(p, t, strlen(t));
            start();
            CHECK(same("romfs-enabled.txt", "one\ntwo\n"));
            settle();
            start(), mod_safestart_answer(1), settle();
            CHECK(!start() && !without && same("romfs-enabled.txt", "one\ntwo\n"));   // and it is as before from the next good start on
            settle();
        }
    free(big);
}

// The menu asks for the good state while the watch thread names the kept files.
static volatile int32_t asking;
static void ask_often(void *arg) {
    (void)arg;
    while (__atomic_load_n(&asking, __ATOMIC_SEQ_CST)) good_is();
    __atomic_store_n(&asking, -1, __ATOMIC_SEQ_CST);
}
static void menu_and_watch(void) {
    char want[4400], got[4400];
    int wrong = 0;
    good_start();
    kept_path("now", want, sizeof want);
    __atomic_store_n(&asking, 1, __ATOMIC_SEQ_CST);
    CHECK(plat_thread_spawn(ask_often, NULL, "menu", PLAT_STACK_MIN));
    for (const uint64_t end = plat_now_ms() + 1500; plat_now_ms() < end;) kept_path("now", got, sizeof got), wrong += strcmp(want, got) != 0;
    __atomic_store_n(&asking, 0, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&asking, __ATOMIC_SEQ_CST) != -1) plat_sleep_ms(5);
    if (wrong) printf("  %d wrong paths\n", wrong);
    CHECK(!wrong);
}

// ---- mods switched while the game runs
static void apart(void) { plat_sleep_ms(30); }   // two files get different times
static int tuned(const char *id, const char *text, const ModView *page) {   // a setting saved in play: 1 when the record has it
    SafeStartPaths p = {mods, state, crash, 0, settings, 0};
    set_put(id, text);
    return mod_safestart_setting(&p, id, page);
}
static int only_off(const char *name) {
    SafeStartOffer o;
    return mod_safestart_offer(&o) && o.kind == SAFESTART_BACK && o.off.count == 1 && !strcmp(o.off.name[0], name) && !o.on.count && !o.updated.count && !o.back.count;
}
static void switches_in_play(void) {
    SafeStartOffer o;
    // turned on, before the run had gone well and after: the first start has the good setup back
    for (int after = 0; after < 2; after++) {
        good_start();
        if (after) settle();
        put("romfs-enabled.txt", "one\ntwo\nnew\n");
        CHECK(switched() && !switched());   // the setup on record: nothing is written
        crash_report("crash");
        CHECK(start() && !without && only_off("New Mod") && same("romfs-enabled.txt", "one\ntwo\n"));
        CHECK(mod_safestart_answer(1) == 1);
    }
    // the crash comes once that run has gone well again: no crash at start, as before
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(switched());
    settle();
    crash_report("crash");
    CHECK(!start() && !without && same("romfs-enabled.txt", "one\ntwo\nnew\n"));
    // and it proved nothing: a mod that waited for this start and crashes it goes
    crash_report("crash");
    CHECK(start() && only_off("New Mod"));
    CHECK(mod_safestart_answer(1) == 1);
    // a setup not proven yet, and a switch in its first minute: it doesn't become the good one
    good_start();
    put("romfs-enabled.txt", "one\nnew\n");
    CHECK(!start());
    put("romfs-enabled.txt", "one\n");
    CHECK(switched());
    settle();
    CHECK(!start());
    crash_report("crash");
    CHECK(start() && same("romfs-enabled.txt", "one\ntwo\n") && mod_safestart_answer(1) == 1);
    // a second switch in the same run, the mod that was turned on first off again
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(switched());
    put("romfs-enabled.txt", "one\nnew\n");
    CHECK(switched());
    crash_report("crash");
    CHECK(start() && mod_safestart_offer(&o) && o.off.count == 1 && o.on.count == 1 && same("romfs-enabled.txt", "one\ntwo\n"));
    CHECK(mod_safestart_answer(0) == 1 && same("romfs-enabled.txt", "one\nnew\n"));
    // turned off again before the crash: what runs is the good setup, so nothing is put back, and the crash is counted
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(switched());
    put("romfs-enabled.txt", "one\ntwo\n");
    CHECK(switched());
    crash_report("crash");
    CHECK(!start() && !without);
    crash_report("crash");
    CHECK(!start() && without);
    settle();
    // turned off by the player after the crash, before the next start: the player already acted
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(switched());
    crash_report("crash");
    apart();
    put("romfs-enabled.txt", "one\nnew\n");
    CHECK(!start() && !without && same("romfs-enabled.txt", "one\nnew\n"));
    // an update of a mod that is on
    good_start();
    mod_file("two", "mod.json", "{\"id\": \"two\", \"name\": \"Mod Two\", \"version\": \"2.0\"}");
    CHECK(switched());
    crash_report("crash");
    CHECK(start() && mod_safestart_offer(&o) && o.updated.count == 1 && !o.off.count && !strcmp(o.updated.name[0], "Mod Two"));
    CHECK(mod_safestart_answer(1) == 1);
    // a normal quit, one the player asked to restart, a run another program ended: no report, so no crash; a freeze is none either
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(switched() && !start() && !without && same("romfs-enabled.txt", "one\ntwo\nnew\n"));
    put("romfs-enabled.txt", "one\nnew\n");
    CHECK(switched());
    crash_report("freeze");
    CHECK(!start() && !without && same("romfs-enabled.txt", "one\nnew\n"));
    // a start without mods, and one whose files can't be read: nothing comes in, or nothing is known
    good_start();
    CHECK(!start_asked(SAFESTART_WITHOUT));
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(!switched());
    good_start();
    held = "enabled.txt";
    CHECK(!start());
    held = NULL;
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(!switched());
    good_start();
    held = "romfs-enabled.txt";
    CHECK(!switched());
    held = NULL;
    // the game is ending: what its other threads still switch is not written over the crash
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(switched());
    crash_report("crash");
    put("enabled.txt", "good\n");
    CHECK(!switched());
    good_start();
}
// Mods of a setup go on one after the other. The third ends the game, which may have the fourth in the lists by then.
static void switches_cut(void) {
    static const char *const id[] = {"b1", "b2", "b3", "b4", "b5"};
    SafeStartOffer o;
    for (int i = 0; i < 5; i++) {
        char t[80];
        snprintf(t, sizeof t, "{\"id\": \"%s\", \"name\": \"Batch %d\"}", id[i], i + 1);
        mod_file(id[i], "mod.json", t);
    }
    for (int listed = 3; listed <= 4; listed++) {
        char t[80] = "one\ntwo\n";
        good_start();
        settle();
        for (int i = 0; i < listed; i++) {
            strcat(strcat(t, id[i]), "\n");
            put("romfs-enabled.txt", t);
            if (i < 3) CHECK(switched());
        }
        apart();
        crash_report("crash");
        CHECK(start() && !without && mod_safestart_offer(&o) && o.off.count == listed && !o.on.count);
        for (int i = 0; i < listed; i++) CHECK(!strcmp(o.off.id[i], id[i]));
        CHECK(same("romfs-enabled.txt", "one\ntwo\n"));
        CHECK(mod_safestart_answer(1) == 1);
    }
    // the run ends inside a write, at each step of it: whole files, and the next start has the good setup or the player's
    for (int k = 0, cut = 1; cut; k++) {
        good_start();
        put("romfs-enabled.txt", "one\ntwo\nb1\n");
        CHECK(switched());
        put("romfs-enabled.txt", "one\ntwo\nb1\nb2\n");
        cut_at = k, cut_steps = 0;
        if (!setjmp(cut_back)) switched(), cut = 0;
        cut_at = -1;
        g_state_lock = (PlatMutex)PLAT_MUTEX_INIT;   // the cut run held it
        apart();
        crash_report("crash");
        CHECK(start() && mod_safestart_offer(&o) && o.off.count == 2 && same("romfs-enabled.txt", "one\ntwo\n"));
        CHECK(mod_safestart_answer(1) == 1);
        CHECK(k < 20);
    }
    good_start();
}
// A mod that is on and did not run, as the game still makes files for it (wasm_make_waits): the start says nothing about it.
static int waiting;
static int waits(void) { return waiting; }
static void waits_for_its_files(void) {
    mod_safestart_waits(waits);
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    waiting = 1;
    CHECK(!start());
    settle();
    waiting = 0;
    CHECK(!start());   // the first with the mod in it
    crash_report("crash");
    CHECK(start() && !without && only_off("New Mod") && same("romfs-enabled.txt", "one\ntwo\n"));
    CHECK(mod_safestart_answer(1) == 1);
    // it went well: the good setup from then on
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    waiting = 1;
    CHECK(!start());
    settle();
    waiting = 0;
    CHECK(!start());
    settle();
    CHECK(!start());
    crash_report("crash");
    CHECK(!start() && !without && same("romfs-enabled.txt", "one\ntwo\nnew\n"));
    settle();
    mod_safestart_waits(NULL);
}
static void settings_in_play(void) {
    SafeStartOffer o;
    static ModView page;
    snprintf(page.id, sizeof page.id, "new");
    page.field_count = 2;
    snprintf(page.fields[0].id, sizeof page.fields[0].id, "speed"), snprintf(page.fields[1].id, sizeof page.fields[1].id, "size");
    page.fields[1].next_start = 1;
    // turned on, its slider moved, crash: the first start has the good setup back
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(switched());
    page.fields[0].value = 5;
    CHECK(tuned("new", "version=1\nspeed=i:5\nsize=i:0\n", &page));
    page.fields[0].value = 6;
    CHECK(tuned("new", "version=1\nspeed=i:6\nsize=i:0\n", &page));
    CHECK(!tuned("new", "version=1\nspeed=i:6\nsize=i:0\n", &page));   // as it is on record
    crash_report("crash");
    CHECK(start() && !without && only_off("New Mod") && same("romfs-enabled.txt", "one\ntwo\n"));
    CHECK(mod_safestart_answer(1) == 1);
    // one that waits for a restart changes nothing: its first start comes, as before
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(switched());
    CHECK(tuned("new", "version=1\nspeed=i:6\nsize=i:0\n", &page));
    CHECK(!tuned("new", "version=1\nspeed=i:6\nsize=i:3\n", &page));
    crash_report("crash");
    CHECK(!start() && !without);
    settle();
    // of a mod that isn't on, and in a run that has gone well: nothing
    good_start();
    CHECK(!tuned("new", "version=1\nspeed=i:1\n", NULL));
    settle();
    CHECK(!tuned("one", "speed=2\n", NULL));
    // of a mod of the good setup, whose own setting crashed it: the setting goes back. The settle time goes on
    good_start();
    CHECK(tuned("one", "speed=900\n", NULL));
    crash_report("crash");
    CHECK(start() && mod_safestart_offer(&o) && o.settings.count == 1 && set_is("one", "speed=1\n"));
    CHECK(mod_safestart_answer(1) == 1);
    good_start();
    CHECK(tuned("one", "speed=3\n", NULL));
    settle();   // the run went well: the good setup is the one it began with
    set_put("one", "speed=4\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start() && set_is("one", "speed=1\n") && mod_safestart_answer(1) == 1);
    good_start();
}
// An undo.txt that something else wrote or damaged: a settings file no setup has is left out of the offer.
static void odd_settings_names(void) {
    static const char *const names[] = {"put/settings/", "put/settings/x", "put/settings/abc", "put/settings/.ini", "put/settings/one.txt", "put/settings/two.ini"};
    Keep k = {0};
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) CHECK(keep_add(&k, names[i], "a=1\n", 4));
    offer_from(&k);
    CHECK(g_offer.settings.count == 1 && !strcmp(g_offer.settings.name[0], "Mod Two"));
    keep_free(&k);
    mod_safestart_reset();
}
static void switches_with_an_undo(void) {
    SafeStartOffer o;
    char undo[1300];
    kept_file("undo", undo);
    good_start();
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start() && only_off("New Mod"));   // no answer
    put("romfs-enabled.txt", "one\n");
    CHECK(switched() && plat_file_exists(undo));
    crash_report("crash");
    CHECK(start() && mod_safestart_offer(&o) && same("romfs-enabled.txt", "one\ntwo\n"));
    CHECK(mod_safestart_answer(0) == 1 && same("romfs-enabled.txt", "one\ntwo\nnew\n"));   // what there was before the first
    good_start();
}
// The calls as the game makes them.
static void switches_of_the_game(void) {
    snprintf(g_state_path, sizeof g_state_path, "%s", state);
    g_test_hooks = 1, safe_start_key = 0, boot_mods = mods, boot_crash = crash;
    good_start();
    g_recorded = 0;
    CHECK(!boot(0, 0));   // a test run without the key keeps no record
    char *before = state_text(), *after;
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    mod_safestart_switched();
    after = state_text();
    CHECK(!strcmp(before, after));
    free(before), free(after);
    good_start();
    safe_start_key = 1;
    CHECK(!boot(0, 0) && saved_hook && g_watching);
    put("romfs-enabled.txt", "one\ntwo\nnew\n");
    plat_mutex_lock(&g_state_lock);   // the watch looks between the switch and this check
    CHECK(record_switch(&g_paths));
    plat_mutex_unlock(&g_state_lock);
    set_put("new", "speed=9\n");
    saved_hook("new", NULL);
    crash_report("crash");
    CHECK(!boot(0, 0) && g_offer.kind == SAFESTART_BACK && g_offer.off.count == 1 && same("romfs-enabled.txt", "one\ntwo\n"));
    // "Put my changes back": the mod that crashed comes in again, so that is a switch too
    CHECK(mod_safestart_answer(0) == 1 && same("romfs-enabled.txt", "one\ntwo\nnew\n"));
    crash_report("crash");
    CHECK(!boot(0, 0) && g_offer.kind == SAFESTART_BACK && same("romfs-enabled.txt", "one\ntwo\n"));
    CHECK(mod_safestart_answer(1) == 1);
    safe_start_key = 0, boot_mods = boot_crash = NULL, g_recorded = 0;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    snprintf(dir, sizeof dir, "%s", argv[1]);
    snprintf(mods, sizeof mods, "%s/mods", dir);
    snprintf(state, sizeof state, "%s/mod-start.txt", dir);
    snprintf(crash, sizeof crash, "%s/crash.txt", dir);
    snprintf(settings, sizeof settings, "%s/mod-settings", dir);
    plat_file_mkdir_p(settings);
    plat_file_mkdir_p(mods);
    char p[1300];
    snprintf(p, sizeof p, "%s/badlua", mods);
    plat_file_mkdir_p(p);
    snprintf(p, sizeof p, "%s/badlua/mod.ini", mods);
    plat_file_write_atomic(p, "id=badlua\nname=Broken Lua Test\n", 31);
    snprintf(p, sizeof p, "%s/baddata", mods);
    plat_file_mkdir_p(p);
    snprintf(p, sizeof p, "%s/baddata/mod.json", mods);
    plat_file_write_atomic(p, "{\"id\": \"baddata\", \"name\": \"Broken Data Test\", \"version\": \"1.0\"}", 63);
    SafeStartOffer o;

    // the first start: nothing to compare with; it settles, so its lists are the good set
    put("enabled.txt", "# Lua mods\ngood\n");
    put("romfs-enabled.txt", "tweaks\r\n");
    CHECK(!start());
    settle();
    // no crash and no change: nothing
    crash_report("crash");   // an old report: before the next start (the starts begin a minute ago, it is now)
    CHECK(!start());
    settle();

    // two mods turned on, then a crash at start: the next start turns both off, the rest of the lists as they were
    put("enabled.txt", "# Lua mods\ngood\nbadlua\n");
    put("romfs-enabled.txt", "tweaks\r\nbaddata\nbadlua\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start());
    CHECK(mod_safestart_offer(&o) && o.kind == SAFESTART_BACK && o.off.count == 2 && !o.updated.count && !o.on.count && !o.order && !o.cheats);
    CHECK(!strcmp(o.off.name[0], "Broken Lua Test") && !strcmp(o.off.name[1], "Broken Data Test"));
    CHECK(same("enabled.txt", "# Lua mods\ngood\n"));
    CHECK(same("romfs-enabled.txt", "tweaks\n"));
    // "Turn them back on": the lists exactly as they were
    CHECK(mod_safestart_answer(0) == 1);
    CHECK(!mod_safestart_offer(&o));
    CHECK(same("enabled.txt", "# Lua mods\ngood\nbadlua\n"));
    CHECK(same("romfs-enabled.txt", "tweaks\r\nbaddata\nbadlua\n"));
    CHECK(reloads == 1 && rereads == 1 && !page_rereads);

    // the next start begins with them (their Lua side waited for it) and crashes again: offered again; kept off
    CHECK(!start());
    crash_report("crash");
    CHECK(start());
    CHECK(mod_safestart_answer(1) == 1);
    CHECK(same("romfs-enabled.txt", "tweaks\n"));
    // the start without them crashes too: the second in a row, so the next one runs without mods; the lists stay
    crash_report("ended without a report");
    CHECK(!start() && without);
    CHECK(same("enabled.txt", "# Lua mods\ngood\n"));
    CHECK(!start() && !without);

    // a native library line turned on for a Lua mod that was on: named by its Lua mod
    settle();
    put("providers-enabled.txt", "good:good.native\n");
    CHECK(!start());
    crash_report("crash");
    CHECK(start());
    CHECK(mod_safestart_offer(&o) && o.off.count == 1 && !strcmp(o.off.name[0], "good"));
    CHECK(same("providers-enabled.txt", ""));
    CHECK(same("enabled.txt", "# Lua mods\ngood\n"));
    // a list changed meanwhile is left as the player made it
    put("providers-enabled.txt", "good:by.hand\n");
    CHECK(mod_safestart_answer(0) == 0);
    CHECK(same("providers-enabled.txt", "good:by.hand\n"));

    // not crashes at start: a freeze report, a run ended by another program (no report), a run the player closed
    put("providers-enabled.txt", "");
    settle();
    put("enabled.txt", "good\nbadlua\n");
    CHECK(!start());
    crash_report("freeze");
    CHECK(!start());
    CHECK(!start());   // no report after that start: closed, or ended from outside
    CHECK(same("enabled.txt", "good\nbadlua\n"));
    // a crash, but the lists changed before the next start: the player already acted
    crash_report("crash");
    put("enabled.txt", "good\n");
    CHECK(!start());
    // a crash after the start had gone well (in the world for a minute) is not a crash at start
    put("enabled.txt", "good\nbadlua\n");
    CHECK(!start());
    settle();
    crash_report("crash");
    CHECK(!start());
    CHECK(same("enabled.txt", "good\nbadlua\n"));

    put("enabled.txt", ""), settle();
    updated_mods();
    wasm_mods();
    versions_before();
    old_state();
    crash_table();
    settings_and_order();
    back_on_request();
    kept_files();
    put_back_twice();
    for (int older = 0; older < 2; older++) {
        put_back_cut(SAFESTART_USUAL, SAFESTART_USUAL, older, 0);
        put_back_cut(SAFESTART_USUAL, SAFESTART_WITHOUT, older, 0);
        put_back_cut(SAFESTART_GOOD, SAFESTART_USUAL, older, 0);
    }
    put_back_cut(SAFESTART_USUAL, SAFESTART_USUAL, 0, 1);
    crashes_after_a_cut();
    put_back_never_ends();
    ends();
    freezes();
    start_hangs();
    hung_ends();
    closed_ends();
    asks_after_a_hang();
    held_files();
    cannot_write(1);   // a full disk
    cannot_write(2);   // a read-only folder, with logs that can be written
    damaged_files();
    menu_and_watch();
    records();
    without_mods();
    switches_in_play();
    switches_cut();
    waits_for_its_files();
    settings_in_play();
    clock_at = plat_unix_time_ns();   // Windows moves it in steps, and all of this can fall into one
    settings_in_play();
    clock_at = 0;
    switches_with_an_undo();
    odd_settings_names();
    switches_of_the_game();

    if (failures) printf("%d failed\n", failures);
    else printf("ok\n");
    return failures != 0;
}
