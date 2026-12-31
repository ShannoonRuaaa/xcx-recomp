// The mod catalog's restart bar model (runtime/mod_catalog_restart.c) on rows of its own and fake seams: which rows
// wait for the next start, Restart now, and the wait for a save. Built and run by tests/mod_catalog_restart_test.py.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "mod_catalog_restart.c"

// ---- what the model calls: rows of this test, and the platform calls the watch thread would make
static CatRow rows[6];
static int row_count;
int cat_count(void) { return row_count; }
const CatRow *cat_row(int i) { return i >= 0 && i < row_count ? &rows[i] : NULL; }
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
}
void plat_sleep_ms(uint32_t ms) { (void)ms; }
int plat_thread_spawn(PlatThreadFn fn, void *arg, const char *name, size_t stack) {
    (void)fn, (void)arg, (void)name, (void)stack;
    return 0;
}
// the real seams, never reached: the test sets its own
int rt_restart_game(void) { return 0; }
int32_t fs_save_commits(void) { return 0; }
int fs_save_busy(void) { return 0; }
int romfs_game_in_world(void) { return 0; }
int mod_boot_wish(int wish) { (void)wish; return 0; }

// ---- the fake seams
static int restarts, restart_ok = 1, watches, watch_ok = 1;
static int32_t commits;
static int busy, world = 1;
static int wish, wish_ok = 1, wish_at_restart;   // the next start's wish as mod-start.txt would have it
static int f_wish(int w) { if (wish_ok) wish = w; return wish_ok; }
static int f_restart(void) { restarts++, wish_at_restart = wish; return restart_ok; }
static int cancel_at_look;   // the player cancels between the look at the saves and the restart
static int32_t f_commits(void) { if (cancel_at_look) cat_restart_cancel(); return commits; }
static int f_busy(void) { return busy; }
static int f_world(void) { return world; }
static int f_watch(void) { watches++; return watch_ok; }
static const CatRestartSeams fakes = {f_restart, f_commits, f_busy, f_world, f_watch, f_wish};

static int failures;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, what); failures++; } } while (0)

static void reset(void) {
    plat_xchg32(&g_state, CAT_RESTART_IDLE);
    plat_xchg32(&g_watching, 0);
    wish = wish_at_restart = 0, wish_ok = 1;
    restarts = watches = 0, restart_ok = watch_ok = 1, commits = 0, busy = 0, world = 1, cancel_at_look = 0;
}

int main(void) {
    cat_restart_set_seams(&fakes);
    // rows: which wait for the next start
    memset(rows, 0, sizeof rows);
    row_count = 6;
    rows[0].applies = CAT_APPLIES_RESTART, rows[0].flags = CAT_F_PENDING | CAT_F_DATA, rows[0].waits = CAT_WAITS_SWITCH;   // a data mod turned on
    rows[1].applies = CAT_APPLIES_RESTART;                                              // not changed
    rows[2].applies = CAT_APPLIES_LOAD, rows[2].flags = CAT_F_PENDING;                  // next load of a save: no restart
    rows[3].applies = CAT_APPLIES_LOAD, rows[3].waits = CAT_WAITS_SETTING;   // a setting read at start, whatever the row's applies
    rows[4].applies = CAT_APPLIES_RESTART, rows[4].flags = CAT_F_AVAILABLE, rows[4].waits = CAT_WAITS_SWITCH;   // not installed
    rows[5].applies = CAT_APPLIES_AREA, rows[5].flags = CAT_F_PENDING;
    rows[1].flags = CAT_F_UPDATE;   // an update to be had, not one that came
    int got[4] = {-1, -1, -1, -1};
    CHECK(cat_restart_pending(got, 4) == 2 && got[0] == 0 && got[1] == 3, "rows 0 and 3 wait for the next start");
    CHECK(cat_restart_pending(got, 1) == 2 && got[0] == 0, "the count past cap");
    CHECK(cat_restart_pending(NULL, 0) == 2, "no rows array");
    CHECK(!cat_row_waits_for_start(NULL), "no row");
    rows[1].waits = CAT_WAITS_UPDATE;   // updated while it is on, nothing else changed
    CHECK(cat_restart_pending(got, 4) == 3 && got[1] == 1, "an updated mod counts");

    // Restart now: once
    reset();
    CHECK(cat_restart_now() == CAT_RESTART_STARTED && restarts == 1, "Restart now starts");
    CHECK(cat_restart_now() == CAT_RESTART_STARTED && restarts == 1, "a second press starts nothing more");
    CHECK(cat_restart_after_save() == CAT_RESTART_STARTED && restarts == 1, "nor the wait once started");
    // a failed start: said, and may be tried again
    reset();
    restart_ok = 0;
    CHECK(cat_restart_now() == CAT_RESTART_FAILED && cat_restart_state() == CAT_RESTART_FAILED, "failed start");
    restart_ok = 1;
    CHECK(cat_restart_now() == CAT_RESTART_STARTED && restarts == 2, "tried again after a failure");

    // at the title: the wait restarts at once
    reset();
    world = 0;
    CHECK(cat_restart_after_save() == CAT_RESTART_STARTED && restarts == 1 && watches == 0, "at the title: at once");

    reset();
    world = 0, busy = 1;
    CHECK(cat_restart_after_save() == CAT_RESTART_WAIT_SAVE && watches == 1 && restarts == 0, "at the title with a save being written: waits");
    busy = 0;
    CHECK(cat_restart_watch_step() == 0 && restarts == 1, "and restarts once it is written");

    // in the world: waits for the next save
    reset();
    commits = 7;
    CHECK(cat_restart_after_save() == CAT_RESTART_WAIT_SAVE && watches == 1 && restarts == 0, "armed");
    CHECK(cat_restart_after_save() == CAT_RESTART_WAIT_SAVE && watches == 1, "armed twice: one thread");
    CHECK(cat_restart_watch_step() == 1 && restarts == 0, "no save yet: waits");
    busy = 1;
    commits = 8;
    CHECK(cat_restart_watch_step() == 1 && restarts == 0, "a save committed but more being written: waits");
    busy = 0;
    CHECK(cat_restart_watch_step() == 0 && restarts == 1 && cat_restart_state() == CAT_RESTART_STARTED, "after the save");

    // canceled while it waits
    reset();
    CHECK(cat_restart_after_save() == CAT_RESTART_WAIT_SAVE, "armed again");
    cat_restart_cancel();
    CHECK(cat_restart_state() == CAT_RESTART_IDLE, "canceled");
    commits = 3;
    CHECK(cat_restart_watch_step() == 0 && restarts == 0, "the thread ends without a restart");

    // canceled just as the save is seen
    reset();
    CHECK(cat_restart_after_save() == CAT_RESTART_WAIT_SAVE, "armed for the last moment");
    commits = 1, cancel_at_look = 1;
    CHECK(cat_restart_watch_step() == 0 && restarts == 0 && cat_restart_state() == CAT_RESTART_IDLE, "canceled at the last moment");

    // back to the title while it waits: restarts
    reset();
    CHECK(cat_restart_after_save() == CAT_RESTART_WAIT_SAVE, "armed in the world");
    world = 0, busy = 1;
    CHECK(cat_restart_watch_step() == 1 && restarts == 0, "back at the title with a save being written: waits");
    busy = 0;
    CHECK(cat_restart_watch_step() == 0 && restarts == 1, "back at the title: restarts");

    // no thread for the wait: says so, nothing waits
    reset();
    watch_ok = 0;
    CHECK(cat_restart_after_save() == CAT_RESTART_FAILED && restarts == 0, "no thread: failed, no restart");
    cat_restart_cancel();
    CHECK(cat_restart_state() == CAT_RESTART_IDLE, "a failure clears on cancel");

    // into a start without mods, or back into one with them: the wish is written as the restart begins, never before
    reset();
    CHECK(cat_restart_now_into(-1) == CAT_RESTART_STARTED && wish_at_restart == -1, "back into a start with mods");
    reset();
    CHECK(cat_restart_after_save_into(1) == CAT_RESTART_WAIT_SAVE && cat_restart_into() == 1 && wish == 0, "waits, nothing written");
    commits = 1;
    CHECK(cat_restart_watch_step() == 0 && restarts == 1 && wish_at_restart == 1, "after the save: without mods");
    reset();
    CHECK(cat_restart_after_save_into(1) == CAT_RESTART_WAIT_SAVE, "armed without mods");
    cat_restart_cancel();   // "Don't restart"
    CHECK(wish == 0, "canceled: the next start is the usual one");
    CHECK(cat_restart_after_save() == CAT_RESTART_WAIT_SAVE && cat_restart_into() == 0, "a usual restart after it");
    commits = 2;
    CHECK(cat_restart_watch_step() == 0 && restarts == 1 && wish_at_restart == 0, "it has the mods");
    reset();
    CHECK(cat_restart_after_save() == CAT_RESTART_WAIT_SAVE && cat_restart_after_save_into(1) == CAT_RESTART_WAIT_SAVE && watches == 1 &&
              cat_restart_into() == 1, "a wait goes into what was asked for last");
    reset();
    restart_ok = 0;
    CHECK(cat_restart_now_into(1) == CAT_RESTART_FAILED && wish_at_restart == 1 && wish == 0, "a failed restart takes the wish back");
    reset();
    wish_ok = 0;
    CHECK(cat_restart_now_into(1) == CAT_RESTART_FAILED && restarts == 0, "no wish written: no restart, which would have the mods");

    // the rule alone
    CHECK(!cat_restart_due(1, 1, 0, 1), "no new save");
    CHECK(cat_restart_due(1, 2, 0, 1), "a new save");
    CHECK(!cat_restart_due(1, 2, 1, 1), "still writing");
    CHECK(cat_restart_due(1, 1, 0, 0), "at the title");
    CHECK(!cat_restart_due(1, 1, 1, 0), "at the title, still writing");

    if (failures) return 1;
    printf("ok\n");
    return 0;
}
