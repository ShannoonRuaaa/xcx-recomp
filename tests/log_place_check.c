// `log_place_check <file> [mode]`: writes to <file> where runtime/log_place.h puts the log of this run, a game's or
// (mode) another one's: "none", "stderr <folder>" or "own <folder>". Built and run by tests/log_place_test.py with the
// real platform file of its system.
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include "log_place.h"

// What the platform file and log_place.h call in the rest of the game. upd_launcher as in update_check.c.
void rt_mods_shutdown(void) {}
bool upd_launcher(void) {
    const char *e = getenv("RECOMPLAUNCHER");
    return e && *e;
}

int main(int argc, char **argv) {
    char dir[PLAT_PATH_MAX * 3] = "";
    FILE *f = argc > 1 ? fopen(argv[1], "wb") : NULL;
    if (!f) return 2;
    LogPlace p = log_place(argc < 3, dir, sizeof dir);
    if (p == LOG_PLACE_NONE) fputs("none", f);
    else fprintf(f, "%s %s", p == LOG_PLACE_OWN ? "own" : "stderr", dir);
    // no room for "/logs", and none for any path
    LogPlace small = log_place(argc < 3, dir, 4);
    fclose(f);
    return small == LOG_PLACE_NONE ? 0 : 3;
}
