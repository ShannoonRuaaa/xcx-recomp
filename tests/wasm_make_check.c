// The game making mods ready (runtime/wasm_make.c) with the list of mods played here: tests/wasm_make_test.py makes the folders, runs
// one case a process and looks at what is left on the disk, once the worker is done (but for "stop"). Everything is beside this program, as
// beside the game.
#include "../runtime/wasm_make.c"
#include "../runtime/mod_in_play.h"
#include "../runtime/platform/platform.h"
#include "../runtime/romfs_mods.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int reloads, checks, ended, logged;
static const RomfsModsBuilder *asked;
void rt_log(const char *fmt, ...) {
    char line[4096];
    va_list a;
    va_start(a, fmt);
    vsnprintf(line, sizeof line, fmt, a);
    va_end(a);
    printf("log: %s\n", line);   // in one call: the worker logs while main prints its answers, which must start a line
    fflush(stdout);
    __atomic_add_fetch(&logged, 1, __ATOMIC_SEQ_CST);
}
void romfs_mods_reload(void) { __atomic_add_fetch(&reloads, 1, __ATOMIC_SEQ_CST); }
void romfs_mods_check_files(void) { __atomic_add_fetch(&checks, 1, __ATOMIC_SEQ_CST); }
static void at_end(void) { if (checks == __atomic_add_fetch(&ended, 1, __ATOMIC_SEQ_CST)) return; puts("ended before the list knew"); }
void romfs_mods_builder(const RomfsModsBuilder *b) { asked = b; }
void rt_mods_shutdown(void) {}

static double slowest;
static int state_of(const char *dir, char *why) {
    const uint64_t t0 = plat_now_ns();
    const int s = asked->state(dir, why, 300);
    const double ms = (double)(plat_now_ns() - t0) / 1e6;
    if (ms > slowest) slowest = ms;
    return s;
}

// A mod is ready before the lists are read again and the unpacked Setup is cleared away: the last of that is done when the worker is.
static int at_work(void) {
    plat_mutex_lock(&lock);   // one worker may start the next
    const int r = running;
    plat_mutex_unlock(&lock);
    return r;
}

// The words, done in turn (<mod>: a folder in mods/ beside this program):
//   look           (first) nothing is made in this run, as with --check-mods
//   ask:<mod>      one question, its answer printed
//   done:<mod>     asked until it is no longer being made
//   again:<mod>    switched on by the player
//   in_play:<mod>  whether it can be switched while the game runs
//   move:<a>:<b>   a file or folder put in another's place (the old one is moved away)
//   sleep:<ms>     and  stop  the game ends
//   logged:<n>     until the builder has written n lines, a minute at most
//   gone:<file>    until this file of mods-built/ is cleaned away, a minute at most: that comes after a mod is ready, and not once the game ends
int main(int argc, char **argv) {
    char mods[1100], dir[1200], to[1200], old[1300], why[300];
    if (!plat_exe_path(mods, sizeof mods - 5)) return 2;   // not an argument: Windows would turn its letters into '?'
    strcpy(plat_last_sep(mods), "/mods");
    wasm_make_init(strcmp(argc > 1 ? argv[1] : "", "look"), at_end);
    for (int i = 1; i < argc; i++) {
        char *what = argv[i], *name = strchr(what, ':');
        if (name) *name++ = 0;
        if (name) snprintf(dir, sizeof dir, "%s/%s", mods, name);
        if (!strcmp(what, "ask")) {
            const int s = state_of(dir, why);
            printf("%s %d %s\n", name, s, why);
        } else if (!strcmp(what, "done")) {
            const uint64_t end = plat_now_ms() + 90000;
            int s;
            while ((s = state_of(dir, why)) == 1 && plat_now_ms() < end) plat_sleep_ms(5);
            printf("%s %d %s\n", name, s, why);
        } else if (!strcmp(what, "again")) asked->again(dir);
        else if (!strcmp(what, "in_play")) printf("%s in play: %d\n", name, mod_in_play(dir));
        else if (!strcmp(what, "sleep")) plat_sleep_ms((uint32_t)atoi(name));
        else if (!strcmp(what, "move")) {
            char *b = strchr(name, ':');
            *b++ = 0;
            snprintf(dir, sizeof dir, "%s/%s", mods, name), snprintf(to, sizeof to, "%s/%s", mods, b);
            snprintf(old, sizeof old, "%s.old", to);
            plat_fs_rename(to, old, 0);
            printf("moved %d\n", plat_fs_rename(dir, to, 0) == PLAT_FS_OK);
        } else if (!strcmp(what, "stop")) {
            const uint64_t t0 = plat_now_ms();
            wasm_make_stop();
            printf("stopped in %d ms\n", (int)(plat_now_ms() - t0));
        } else if (!strcmp(what, "logged")) {
            const uint64_t end = plat_now_ms() + 60000;
            while (__atomic_load_n(&logged, __ATOMIC_SEQ_CST) < atoi(name) && plat_now_ms() < end) plat_sleep_ms(5);
        } else if (!strcmp(what, "gone")) {
            const uint64_t end = plat_now_ms() + 60000;
            snprintf(dir, sizeof dir, "%s/../mods-built/%s", mods, name);
            while (plat_file_size(dir) >= 0 && plat_now_ms() < end) plat_sleep_ms(5);
        }
        fflush(stdout);
    }
    for (const uint64_t end = plat_now_ms() + 60000; !stopping() && at_work(); plat_sleep_ms(5))
        if (plat_now_ms() > end) return puts("the worker does not end"), 3;
    printf("reloads %d checks %d ended %d slowest %.1f ms\n", reloads, checks, ended, slowest);
    return 0;
}
