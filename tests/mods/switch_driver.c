// Mods turned on and off through the real mod thread (runtime/mods.c), started with none on: tests/mods/test_switch.py. argv: the mods folder,
// then "needed" for a start with a mod on whose library is not there yet and that another one needs.
#include "mods.h"
#include "mod_engine.h"
#include "platform/platform.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern int test_there;
extern void (*test_wake)(void);
#ifdef _WIN32   // Linux has these in platform_stub.c
const char rt_game_name[] = "standalone";
int rt_mod_menu_capable(void) { return 0; }
int rt_native_ui_capable(void) { return 0; }
static void (*switched)(void);
void modlib_on_switch(void (*fn)(void)) { switched = fn; }
void test_switched(void) { if (switched) switched(); }
int mod_in_play(const char *dir) { (void)dir; return 1; }
#define setenv(name, value, over) _putenv_s(name, value)
#else
void test_switched(void);
#endif
static int started, stopped;
void rt_log(const char *fmt, ...) {
    va_list ap;
    char line[1024];
    va_start(ap, fmt), vsnprintf(line, sizeof line, fmt, ap), va_end(ap);
    if (strstr(line, "started in play")) __atomic_add_fetch(&started, 1, __ATOMIC_SEQ_CST);
    if (strstr(line, "stopped in play")) __atomic_add_fetch(&stopped, 1, __ATOMIC_SEQ_CST);
}
static void there(int v) { __atomic_store_n(&test_there, v, __ATOMIC_SEQ_CST); }
static void on(const char *root, const char *ids) {
    char path[4200];
    snprintf(path, sizeof path, "%s/enabled.txt", root);
    FILE *f = fopen(path, "wb");
    for (; *ids; ids++) fputc(*ids == ' ' ? '\n' : *ids, f);
    fclose(f);
    test_switched();
}
// Until so many have started and stopped, ms at most; how long that took, -1 when it did not come.
static int until(int starts, int stops, int ms) {
    const uint64_t t = plat_now_ms();
    while (plat_now_ms() - t < (uint64_t)ms) {
        if (__atomic_load_n(&started, __ATOMIC_SEQ_CST) == starts && __atomic_load_n(&stopped, __ATOMIC_SEQ_CST) == stops) return (int)(plat_now_ms() - t);
        plat_sleep_ms(2);
    }
    return -1;
}
#define WANT(what) do { if (!(what)) return printf("FAIL line %d: %s (%d started, %d stopped)\n", __LINE__, #what, started, stopped), 1; } while (0)

// An engine whose library (made: mod_engine.h) this test makes.
static int made, opened, hello;
static int e_made(const ModPackage *p) { (void)p; return __atomic_load_n(&made, __ATOMIC_SEQ_CST); }
static void *e_open(const ModPackage *p, ModEngineAsk ask, void *mod, char *why, size_t cap) {
    (void)p, (void)ask, (void)mod;
    if (e_made(p) <= 0) return snprintf(why, cap, "no library"), NULL;
    return opened++, &hello;
}
static int e_start(void *s, char *why, size_t cap) { (void)s, (void)why, (void)cap; return 1; }
static int e_call(void *s, int on, const ModGameEvent *e, uint32_t seq, char *why, size_t cap) { (void)s, (void)on, (void)e, (void)seq, (void)why, (void)cap; return 1; }
static int e_hears(void *s, int on) { (void)s, (void)on; return 0; }
static int e_changed(void *s) { (void)s; return 0; }
static size_t e_memory(void *s) { (void)s; return 0; }
static void e_close(void *s) { (void)s; }

static int needed(const char *root) {
    static const ModEngine engine = {e_open, e_start, e_call, e_hears, e_changed, e_memory, e_close, e_made};
    static const int before[] = {0, -1};   // being made, can't be made
    mod_runtime_engine(&engine);
    __atomic_store_n(&made, before[root[strlen(root) - 1] == '1'], __ATOMIC_SEQ_CST);
    there(made ? 1 : -1);
    rt_mods_start();
    plat_sleep_ms(300);
    WANT(!opened && until(0, 0, 1) >= 0);
    __atomic_store_n(&made, 1, __ATOMIC_SEQ_CST), there(1), test_switched();   // as the maker says
    WANT(until(1, 0, 3000) >= 0 && opened == 1);
    rt_mods_shutdown();
    return puts("switches ok"), 0;
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[2], "needed") && !setenv("XCX_MOD_DIR", argv[1], 1)) return needed(argv[1]);
    if (argc != 2 || setenv("XCX_MOD_DIR", argv[1], 1)) return 2;
    rt_mods_start();
    on(argv[1], "a");
    WANT(until(1, 0, 3000) >= 0);                  // the first one makes the thread
    on(argv[1], ""); WANT(until(1, 1, 3000) >= 0);
    there(0), on(argv[1], "a b");                  // their rules take 2 s, and events wake the thread all the time
    for (const uint64_t t = plat_now_ms(); plat_now_ms() - t < 2000; plat_sleep_ms(2)) test_wake();
    WANT(until(1, 1, 1) >= 0);
    there(1); WANT(until(3, 1, 1000) >= 0);
    there(0), on(argv[1], "a b c");                // rules that never come in: it starts without, after 5 s
    WANT(until(3, 1, 4000) >= 0 && (plat_sleep_ms(4000), until(3, 1, 1) >= 0));
    WANT(until(4, 1, 3000) >= 0);
    there(-1), on(argv[1], "a b c d");             // its library takes longer than that
    plat_sleep_ms(6500); WANT(until(4, 1, 1) >= 0);
    there(1); WANT(until(5, 1, 2500) >= 0);
    there(-1), on(argv[1], "a b c d e"), plat_sleep_ms(100);
    rt_mods_shutdown();                            // while one waits
    on(argv[1], "");                               // after the end: nothing
    return puts("switches ok"), 0;
}
