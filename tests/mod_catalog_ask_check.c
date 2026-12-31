// When --mod-catalog opens the catalog (runtime/mod_catalog_ask.c): tests/mod_catalog_ask_test.py builds and runs this.
#include "../runtime/mod_catalog_ask.c"

#include <stdarg.h>
#include <stdio.h>

void rt_log(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vprintf(fmt, a);
    printf("\n");
    va_end(a);
}
void rt_mods_shutdown(void) {}   // plat_exit (platform/win32.c) calls it

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

static uint64_t now;
// a start of the game with the option
static void start(void) {
    g_ask = false, g_title_at = 0, now = 50000;
    plat_setenv("XCX_MOD_CATALOG_ASKED", NULL);
    catalog_ask();
}
// ms with a frame every 100 ms: whether it opened
static bool run(bool title, bool busy, unsigned ms) {
    for (const uint64_t end = now + ms; now < end; now += 100)
        if (catalog_ask_tick(now, title, busy)) return true;
    return false;
}

int main(void) {
    CHECK(!catalog_ask_waits() && !run(true, false, 60000));   // not asked for

    start();
    CHECK(!run(false, false, 20000) && !run(true, false, 900));   // the logos and the first load, then the title screen settles
    CHECK(run(true, false, 300) && !catalog_ask_waits());
    CHECK(!run(true, false, 60000));                              // once

    start();
    CHECK(!run(true, true, 30000));                               // What's new first, then the catalog in the same start
    CHECK(run(true, false, 300));

    start();                                                      // the player went into the game instead: not at a later title screen
    CHECK(!run(true, true, 3000) && !run(false, false, 1000) && !catalog_ask_waits() && !run(true, false, 60000));

    start();
    catalog_ask();                                                // given twice
    CHECK(run(true, false, 3000));
    catalog_ask();                                                // the restarted game: the same command line and environment
    CHECK(!catalog_ask_waits() && !run(true, false, 60000));

    printf(failures ? "%d failed\n" : "all good\n", failures);
    return failures != 0;
}
