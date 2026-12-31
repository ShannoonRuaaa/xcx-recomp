// "Add a player on this PC" (coop_couch.h). The second copy is this same executable, started with a folder of its own
// (couch_dir): cfg.c reads its xcx.ini there, main.c its log and its save. What the first game decides for it (the
// room, the half of the screen, the controller) goes on its command line, which wins over that xcx.ini.
#include "coop_couch.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "coop_addon.h"
#include "gfx.h"
#include "host.h"
#include "input.h"
#include "mod_boot.h"
#include "mod_catalog_running.h"
#include "pad_choice.h"
#include "platform/platform.h"
#include "test_hooks.h"
#include "ui/menu.h"

void coop_couch_env(void) {
    if (!coop_couch_split()) return;   // no setting is read yet
    plat_setenv("XCX_OUTPUT_RES", getenv("XCX_COUCH_SPLIT"));
    plat_setenv("XCX_ONLINE_MODE", "coop");
    plat_setenv("XCX_COOP_ADDON", "1");
    plat_setenv("XCX_COOP_NETWORK", "0");
    plat_setenv("XCX_COOP_START", "create");
}

void coop_couch_plain(void) {
    if (!coop_couch_split()) return;
    static const char *const names[] = {COUCH_ENV_NAMES};
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) plat_setenv(names[i], NULL);
}

// The second player's folder: their settings, save and log. In their own copy, the one the first game named. Made by
// coop_couch_lock or coop_couch_init, before any other thread asks.
static const char *couch_dir(void) {
    static char made[PLAT_PATH_MAX * 2];
    if (made[0]) return made;
    const char *dir = coop_couch_guest() ? getenv("XCX_COUCH_DIR") : cfg_get("XCX_COUCH_PLAYER");
    if (dir && *dir && (coop_couch_guest() || dir[0] == '/' || dir[0] == '\\' || dir[1] == ':')) {
        snprintf(made, sizeof made, "%s", dir);
        return made;
    }
    // beside the profile folder, or for a relative couch_player in the executable's, as the other folders' settings
    char path[PLAT_PATH_MAX * 2];
    if (!dir || !*dir) snprintf(path, sizeof path, "%s", rt_config()->profile);
    else if (!plat_exe_path(path, sizeof path)) path[0] = 0;
    size_t n = strlen(path);
    while (n && (path[n - 1] == '/' || path[n - 1] == '\\')) path[--n] = 0;
    char *cut = plat_last_sep(path);
    if (cut) cut[1] = 0;
    else path[0] = 0;
    snprintf(made, sizeof made, "%s%s", path, dir && *dir ? dir : "player2");
    return made;
}

// The second player's game holds a lock on a file in its folder for as long as it runs: two games never play one save,
// and the first game sees one that its player restarted, a process nobody here started. A file system without locks
// (PLAT_LOCK_NONE) keeps no such promise; there the window tells.
enum { COUCH_LOCK_MS = 10000, COUCH_EXIT_TAKEN = 3 };   // its exit code when another game has the folder
static int folder_lock(uint32_t wait_ms, PlatFile **held) {
    char path[PLAT_PATH_MAX * 2 + 16];
    snprintf(path, sizeof path, "%s/running.lock", couch_dir());
    PlatFile *f = plat_fs_open(path, 1, NULL);
    if (!f && held) {   // made, then opened: Windows lets nobody else open the handle that made it
        PlatFile *made = plat_fs_create(path, NULL);
        if (made) plat_file_close(made);
        f = plat_fs_open(path, 1, NULL);
    }
    if (!f) return PLAT_LOCK_NONE;
    int got = plat_file_lock(f, wait_ms);
    if (got == PLAT_LOCK_OK && held) return *held = f, got;
    if (got == PLAT_LOCK_OK) plat_file_unlock(f);
    plat_file_close(f);
    return got;
}

// The second copy, in the first game: the process it started, or one that holds the folder. The menu asks each frame.
enum { COUCH_LOOK_MS = 500 };
static PlatMutex copy_lock = PLAT_MUTEX_INIT;
static PlatProc *copy;             // under copy_lock, as the two below
static uint64_t copy_look;         // when the folder was last asked
static int copy_held;              // and its answer
static atomic_uint room_port;

static int copy_runs(void) {
    plat_mutex_lock(&copy_lock);
    int code = 0, runs = copy && !plat_proc_done(copy, &code);
    if (copy && !runs) {
        rt_log("couch: the second player's game ended%s", code == COUCH_EXIT_TAKEN ? ": another game plays its save" : "");
        plat_proc_free(copy);
        copy = NULL;
    }
    const uint64_t now = plat_now_ms();
    if (!runs && (!copy_look || now - copy_look >= COUCH_LOOK_MS)) {
        int got = folder_lock(0, NULL);
        copy_held = got == PLAT_LOCK_TIMEOUT || (got == PLAT_LOCK_NONE && gfx_window_other_half());
        copy_look = now;
    }
    runs = runs || copy_held;
    plat_mutex_unlock(&copy_lock);
    return runs;
}

int coop_couch_blocked(void) {
    if (coop_couch_guest()) return COUCH_THERE;
    if (coop_couch_split() && atomic_load(&room_port)) return copy_runs() ? COUCH_THERE : COUCH_OK;   // the room is up
    if (coop_couch_split()) return online_kept_out(ONLINE_COOP) ? COUCH_KEPT_OUT : COUCH_THERE;
    if (!gfx_window_can_split()) return COUCH_NO_SPLIT;
    if (!sim_online_available()) return COUCH_GAME;
    if (online_ext_on()) return COUCH_IN_ROOM;
    return cat_coop_kept_out_next() ? COUCH_KEPT_OUT : COUCH_OK;   // adding one restarts the game: what runs then counts too
}

static atomic_int failed;
int coop_couch_failed(void) { return atomic_load(&failed); }

static int first_time(void);
static int own_folder(void);

int coop_couch_add(void) {
    int mw, mh, w, h, x, y;
    if (coop_couch_blocked() || coop_couch_split()) return 0;
    atomic_store(&failed, COUCH_NO_START);
    if (!gfx_window_monitor_size(&mw, &mh) || mh < 2 || !gfx_window_monitor_at(&x, &y)) return 0;
    if (sscanf(cfg_value("XCX_OUTPUT_RES"), "%dx%d", &w, &h) != 2) h = 1080;
    // half the height the player chose, in the shape of half the screen: about the pixels of one game for the two
    h = h / 2 < 360 ? 360 : h / 2 & ~1;
    w = (int)((int64_t)h * mw / (mh / 2)) & ~1;
    if (w > 7680) h = (int)((int64_t)h * 7680 / w) & ~1, w = 7680;
    char size[32];
    snprintf(size, sizeof size, "%dx%d", w < 640 ? 640 : w, h);
    if (own_folder()) {
        atomic_store(&failed, COUCH_OWN_FOLDER);
        return 0;
    }
    if (!first_time()) {
        atomic_store(&failed, COUCH_NO_COPY);
        return 0;
    }
    char at[32];
    snprintf(at, sizeof at, "%d,%d", x, y);
    rt_log("couch: adding a player: restarting into the top half at %s", size);
    if (!rt_restart_split(size, at)) return 0;
    atomic_store(&failed, COUCH_DONE);
    return 1;
}

static atomic_int on_keys;       // this game's player chose the keyboard and mouse
static atomic_int gives_focus;   // the other game's did, and this one's a controller

int coop_couch_takes_focus(void) { return !coop_couch_guest() || atomic_load(&on_keys); }

static PlatMutex pads_lock = PLAT_MUTEX_INIT;   // reading the file and taking what it says, in one

static void pads_path(char *out, size_t cap) {
    snprintf(out, cap, "%s/controllers.txt", couch_dir());
}

// The controllers the first game kept: this game's to input.c. Nothing kept: input.c goes by its settings.
static int pads_read_locked(void) {
    char path[PLAT_PATH_MAX], line[2][PAD_CHOICE_MAX];
    pads_path(path, sizeof path);
    uint64_t size = 0;
    char *text = (char *)plat_file_read(path, &size);
    if (!text) return 0;
    int ok = 0;
    // two lines; an editor may have left CR LF, or no end to the last one
    const char *at = text, *end = text + size;
    for (int i = 0; i < 2; i++) {
        size_t n = 0;
        while (at + n < end && at[n] != '\n') n++;
        const char *next = at + n + (at + n < end);
        if (n && at[n - 1] == '\r') n--;
        if (!n || n >= sizeof line[i]) break;
        snprintf(line[i], sizeof line[i], "%.*s", (int)n, at);
        at = next;
        ok = i;
    }
    free(text);
    int guest = coop_couch_guest();
    if (!ok) return 0;
    atomic_store(&gives_focus, pad_choice_gives_focus(line[guest], line[!guest]));
    atomic_store(&on_keys, !strcmp(line[guest], PAD_CHOICE_KEYBOARD));
    input_pad_choose(line[guest], line[!guest]);
    return 1;
}
static int pads_read(void) {
    plat_mutex_lock(&pads_lock);
    int ok = pads_read_locked();
    plat_mutex_unlock(&pads_lock);
    return ok;
}

int coop_couch_gives_focus(void) {   // not while this game's controller is gone: its keys are then the only way to F1
    return coop_couch_half() && pads_read() && atomic_load(&gives_focus) && input_pad_here();
}

unsigned coop_couch_first(void) {
    const char *first = coop_couch_guest() ? getenv("XCX_COUCH_FIRST") : NULL;
    return first ? (unsigned)strtoul(first, NULL, 10) : 0;
}

int coop_couch_pads(const char *top, const char *bottom) {
    if (coop_couch_guest()) return 0;
    if (!coop_couch_split() && own_folder()) {
        atomic_store(&failed, COUCH_OWN_FOLDER);
        return 0;
    }
    char path[PLAT_PATH_MAX], text[PAD_CHOICE_MAX * 2 + 4];
    plat_file_mkdir_p(couch_dir());
    pads_path(path, sizeof path);
    int n = snprintf(text, sizeof text, "%s\n%s\n", top, bottom), ok = 0;
    for (int i = 0; i < 5 && !ok; i++)   // the second copy may be reading it
        if (!(ok = plat_file_write_atomic(path, text, (size_t)n))) plat_sleep_ms(20);
    rt_log("couch: controllers: top %s, bottom %s%s", top, bottom, ok ? "" : " (could not be kept)");
    if (coop_couch_split()) {
        if (ok) pads_read();
    } else {
        atomic_store(&failed, ok ? COUCH_DONE : COUCH_NO_COPY);
    }
    return ok;
}

static int line_couch(const char *args, uint64_t frame) {   // test plan: "couch add"; nothing in the restarted game
    (void)frame;
    if (strstr(args, "front")) {   // "couch front": what decides who has the keyboard
        int gives = coop_couch_gives_focus();
        rt_log("couch: front: the other half's window %s, gives the keyboard %d, keys off %d, controller here %d",
               gfx_window_other_half() ? "found" : "NOT found", gives, input_keys_off(), input_pad_here());
        return 0;
    }
    if (strstr(args, "drop")) {   // "couch drop": the room ends as on the way to the title
        coop_addon_give_up("the test plan's couch drop");
        return 0;
    }
    if (strstr(args, "reopen")) {   // "couch reopen": the row, once the second game has ended
        rt_log("couch: reopen: blocked %d, started %d", coop_couch_blocked(), coop_couch_reopen());
        return 0;
    }
    if (strstr(args, "restart")) {   // "couch restart": this game starts itself again, once (the plan runs again too)
        char mark[PLAT_PATH_MAX * 2 + 16];
        snprintf(mark, sizeof mark, "%s/restarted", couch_dir());
        if (!plat_file_exists(mark) && plat_file_write(mark, "1", 1)) rt_log("couch: restart: %d", rt_restart_game());
        return 0;
    }
    if (strstr(args, "pick")) {   // "couch pick": the prompt that asks for the controllers, then the same
        if (!coop_couch_split()) menu_pads_prompt();
        return 0;
    }
    if (!coop_couch_split() && !coop_couch_add()) rt_log("couch: the player could not be added");
    return 0;
}

static void follow_main(void *arg) {
    uint32_t first = (uint32_t)(uintptr_t)arg;
    while (!plat_wait_process_exit(first, 500)) pads_read();   // the first game may choose again
    rt_log("couch: the first game (process %u) ended: closing", first);
    for (;; plat_sleep_ms(200)) gfx_window_request_close();   // does nothing before the window is there
}

void coop_couch_lock(void) {
    static PlatFile *held;   // until the process ends
    if (!coop_couch_guest()) return;
    plat_file_mkdir_p(couch_dir());
    if (folder_lock(COUCH_LOCK_MS, &held) != PLAT_LOCK_TIMEOUT) return;
    fprintf(stderr, "couch: another game plays the save in %s; exiting\n", couch_dir());   // the log is that game's
    fflush(stderr);
    plat_exit(COUCH_EXIT_TAKEN);
}

void coop_couch_init(void) {
    if (TEST_HOOKS_ON()) test_plan_op("couch", line_couch);
    couch_dir();
    if (coop_couch_half()) pads_read();
    if (!coop_couch_guest()) return;
    unsigned first = coop_couch_first();
    rt_log("couch: this is the second player's game, started by process %u", first);
    if (first) plat_thread_spawn(follow_main, (void *)(uintptr_t)first, "couch follow", 0);
}

// What else a save goes by, beside it in the profile folder: the numbers of the mods it knows, and names and picks of its
// own. Not every profile has them.
static const char *const beside[] = {"mod-ids.txt", "facial-hair.txt", "save-pages.txt"};

static int copy_small(const char *from_dir, const char *to_dir, const char *name) {
    char from[PLAT_PATH_MAX * 3], to[PLAT_PATH_MAX * 3];
    snprintf(from, sizeof from, "%s/%s", from_dir, name);
    snprintf(to, sizeof to, "%s/%s", to_dir, name);
    if (!plat_file_exists(from)) return 1;
    if (!plat_file_size(from)) return plat_file_write_atomic(to, "", 0);   // save_pages.c leaves one empty
    uint64_t size = 0;
    uint8_t *bytes = plat_file_read(from, &size);
    int ok = bytes && plat_file_write_atomic(to, bytes, (size_t)size);
    free(bytes);
    return ok;
}

// The second player's save: a copy of the first player's, unless they have one. A copy cut short is made again (the
// folder gets its name last). 0 when it could not be made, and nothing is left of it; else *made says whether it is new.
static int copy_save(const char *own, const char *save, const char *half, int *made) {
    char to[PLAT_PATH_MAX * 3], from[PLAT_PATH_MAX * 3];
    *made = 0;
    if (plat_dir_exists(save)) return 1;
    fs_host_remove_folder(half);   // a copy cut short
    plat_file_mkdir_p(half);
    snprintf(from, sizeof from, "%s/account.uid", own);
    int ok = plat_file_exists(from) && copy_small(own, half, "account.uid");
    for (size_t i = 0; ok && i < sizeof beside / sizeof *beside; i++) ok = copy_small(own, half, beside[i]);
    snprintf(from, sizeof from, "%s/save", own);
    snprintf(to, sizeof to, "%s/save", half);
    if (ok && plat_dir_exists(from)) ok = fs_host_copy_folder(from, to);
    ok = ok && fs_host_move_folder(half, save);
    if (!ok) fs_host_remove_folder(half);
    rt_log("couch: the second player's save %s", ok ? "starts as a copy of this one" : "could not be copied: not added");
    return *made = ok;
}

// 1 when couch_player names this game's own folder.
static int own_folder(void) {
    const char *dir = couch_dir();
    char theirs[PLAT_PATH_MAX * 3], own[PLAT_PATH_MAX * 3];
    snprintf(theirs, sizeof theirs, "%s/profile/account.uid", dir);
    snprintf(own, sizeof own, "%s/account.uid", rt_config()->profile);
    int same = fs_host_same_file(own, theirs);
    snprintf(theirs, sizeof theirs, "%s/xcx.ini", dir);
    same = same || fs_host_same_file(cfg_path(), theirs);
    if (same) rt_log("couch: %s holds this player's own save or settings: not added", dir);
    return same;
}

// The second player's first time: a copy of the first player's save and settings to start from, theirs from then on. 0
// when either could not be made; the save is then taken back, for a later try to copy what is there by then.
static int first_time(void) {
    const char *dir = couch_dir();
    char save[PLAT_PATH_MAX * 3], half[PLAT_PATH_MAX * 3], ini[PLAT_PATH_MAX * 3];
    plat_file_mkdir_p(dir);
    snprintf(save, sizeof save, "%s/profile", dir);
    snprintf(half, sizeof half, "%s/profile-copy", dir);
    int made;
    if (!copy_save(rt_config()->profile, save, half, &made)) return 0;
    snprintf(ini, sizeof ini, "%s/xcx.ini", dir);
    if (plat_file_exists(ini) || !plat_file_exists(cfg_path())) return 1;
    uint64_t size = 0;
    uint8_t *bytes = plat_file_read(cfg_path(), &size);
    int ok = bytes ? plat_file_write_atomic(ini, bytes, (size_t)size) : !plat_file_size(cfg_path());
    free(bytes);
    if (ok) return 1;
    rt_log("couch: the settings could not be copied: not added");
    // its name goes first: a save half removed is never taken for theirs
    if (!made) return 0;
    if (fs_host_move_folder(save, half)) fs_host_remove_folder(half);
    else rt_log("couch: the copied save could not be taken back: it stays for the next try");
    return 0;
}

static int copy_start(unsigned port) {
    const char *dir = couch_dir();
    char size[48], exe[PLAT_PATH_MAX * 2], own[PLAT_PATH_MAX * 2 + 16], save[PLAT_PATH_MAX * 2 + 16], room[32], first[32];
    size_t n = plat_exe_path(exe, sizeof exe);
    if (!n || n >= sizeof exe) return 0;
    plat_file_mkdir_p(dir);
    snprintf(own, sizeof own, "COUCH_DIR=%s", dir);
    snprintf(save, sizeof save, "%s/profile", dir);
    snprintf(room, sizeof room, "COOP_START=%u", port);
    snprintf(first, sizeof first, "COUCH_FIRST=%u", plat_process_id());
    const char *args[32];
    int k = 0;
#define SET(v) (args[k++] = "--set", args[k++] = (v))
    SET(own);
    SET(first);
    SET(room);
    SET("ONLINE_MODE=coop");
    SET("COOP_ADDON=1");
    snprintf(size, sizeof size, "OUTPUT_RES=%s", cfg_value("XCX_OUTPUT_RES"));
    SET(size);
#undef SET
    if (mod_boot_without_mods()) args[k++] = "--no-mods";   // both play with the same mods: none
    args[k++] = "--exefs", args[k++] = rt_config()->exefs;
    args[k++] = "--romfs", args[k++] = rt_config()->romfs;
    args[k++] = "--profile", args[k++] = save;
    args[k] = NULL;
    plat_mutex_lock(&copy_lock);
    plat_proc_free(copy);
    copy = plat_proc_start(exe, args, NULL, 0);
    const int ok = copy != NULL;
    plat_mutex_unlock(&copy_lock);
    atomic_store(&failed, ok ? COUCH_DONE : COUCH_NO_START);
    rt_log("couch: the second player's game %s (room on port %u)", ok ? "started" : "could not be started", port);
    return ok;
}

void coop_couch_room(unsigned port) {
    if (!coop_couch_split()) return;
    if (!atomic_load(&room_port)) copy_start(port);   // a room made again: the second game comes back to it by itself
    atomic_store(&room_port, port);                   // (coop_addon.c)
}

int coop_couch_reopen(void) {
    return coop_couch_split() && !coop_couch_blocked() && copy_start(atomic_load(&room_port));
}
