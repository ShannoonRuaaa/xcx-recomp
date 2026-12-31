// The mod catalog's restart bar, its model (mod_catalog_restart.h).
#include "mod_catalog_restart.h"

#include <stddef.h>

#include "platform/platform.h"

int rt_restart_game(void);          // main.c (host.h)
int32_t fs_save_commits(void);      // fs_host.c (fs.h)
int fs_save_busy(void);
int romfs_game_in_world(void);      // romfs_mods.c
int mod_boot_wish(int wish);        // mod_boot.c
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

// How often the wait for a save looks: a save takes a second or more to write, and the restart after it is no hurry.
#define WATCH_MS 250

int cat_row_waits_for_start(const CatRow *r) {
    return r && r->waits && !(r->flags & CAT_F_AVAILABLE);
}

int cat_restart_pending(int *rows, int cap) {
    int n = 0;
    for (int i = 0; i < cat_count(); i++)
        if (cat_row_waits_for_start(cat_row(i))) {
            if (rows && n < cap) rows[n] = i;
            n++;
        }
    return n;
}

static volatile int32_t g_state;          // CAT_RESTART_*
static volatile int32_t g_armed_commits;  // fs_save_commits when the wait was armed
static volatile int32_t g_watching;       // the watch thread runs
static volatile int32_t g_into;           // cat_restart_into

static int start_watch_thread(void);
static const CatRestartSeams kReal = {rt_restart_game, fs_save_commits, fs_save_busy, romfs_game_in_world, start_watch_thread, mod_boot_wish};
static const CatRestartSeams *g_seams = &kReal;

void cat_restart_set_seams(const CatRestartSeams *s) { g_seams = s ? s : &kReal; }

int cat_restart_state(void) { return plat_cas32(&g_state, 0, 0); }

// The restart itself, on the thread that set the state to STARTED, so it runs once.
static int start(const char *why) {
    const int into = cat_restart_into(), ok = (!into || g_seams->wish(into)) && g_seams->restart_game();
    rt_log("catalog: restart %s (%s)", ok ? "started" : "failed", why);
    if (!ok) {
        if (into) g_seams->wish(0);
        plat_xchg32(&g_state, CAT_RESTART_FAILED);
    }
    return ok ? CAT_RESTART_STARTED : CAT_RESTART_FAILED;
}

// Asked for on the menu's thread. A second call (the bar pressed while the wait fires) does nothing.
static int restart(const char *why) {
    const int32_t was = cat_restart_state();
    if (was == CAT_RESTART_STARTED || plat_cas32(&g_state, CAT_RESTART_STARTED, was) != was) return cat_restart_state();
    return start(why);
}

int cat_restart_into(void) { return plat_cas32(&g_into, 0, 0); }

int cat_restart_now_into(int into) {
    if (cat_restart_state() != CAT_RESTART_STARTED) plat_xchg32(&g_into, into);
    return restart("Restart now");
}
int cat_restart_now(void) { return cat_restart_now_into(0); }

int cat_restart_due(int32_t armed_commits, int32_t commits, int save_busy, int in_world) {
    if (save_busy) return 0;                     // never while a save is being written
    return !in_world || commits != armed_commits;   // back at the title nothing is left to lose; else a save was written
}

int cat_restart_after_save(void) { return cat_restart_after_save_into(0); }
int cat_restart_after_save_into(int into) {
    const int32_t st = cat_restart_state();
    if (st == CAT_RESTART_STARTED) return st;
    plat_xchg32(&g_into, into);   // a wait that is on goes into what was asked for last
    if (st == CAT_RESTART_WAIT_SAVE) return st;
    if (!g_seams->in_world() && !g_seams->save_busy()) return restart("at the title");
    plat_xchg32(&g_armed_commits, g_seams->save_commits());
    plat_xchg32(&g_state, CAT_RESTART_WAIT_SAVE);
    rt_log("catalog: restart waits for the next save (%d written so far)", (int)plat_cas32(&g_armed_commits, 0, 0));
    if (plat_cas32(&g_watching, 1, 0) == 0 && !g_seams->start_watch()) {   // no thread: say so, nothing waits
        plat_xchg32(&g_watching, 0);
        plat_xchg32(&g_state, CAT_RESTART_FAILED);
        rt_log("catalog: restart after a save: the wait could not be started");
    }
    return cat_restart_state();
}

void cat_restart_cancel(void) {
    if (plat_cas32(&g_state, CAT_RESTART_IDLE, CAT_RESTART_WAIT_SAVE) == CAT_RESTART_WAIT_SAVE)
        rt_log("catalog: restart after a save canceled");
    else plat_cas32(&g_state, CAT_RESTART_IDLE, CAT_RESTART_FAILED);   // a failure note goes when asked again
}

int cat_restart_watch_step(void) {
    if (cat_restart_state() != CAT_RESTART_WAIT_SAVE) return 0;
    const int world = g_seams->in_world();
    if (!cat_restart_due(plat_cas32(&g_armed_commits, 0, 0), g_seams->save_commits(), g_seams->save_busy(), world))
        return 1;
    // only out of the wait: one canceled since the look above stays canceled
    if (plat_cas32(&g_state, CAT_RESTART_STARTED, CAT_RESTART_WAIT_SAVE) == CAT_RESTART_WAIT_SAVE)
        start(world ? "after a save" : "back at the title");
    return 0;
}

static void watch(void *arg) {
    (void)arg;
    for (;;) {
        while (cat_restart_watch_step()) plat_sleep_ms(WATCH_MS);
        plat_xchg32(&g_watching, 0);
        // armed again between the last look and the line above: that wait found this thread still running, so it
        // started none; this one keeps watching for it
        if (cat_restart_state() != CAT_RESTART_WAIT_SAVE || plat_cas32(&g_watching, 1, 0) != 0) return;
    }
}

static int start_watch_thread(void) { return plat_thread_spawn(watch, NULL, "catalog restart", 0); }
