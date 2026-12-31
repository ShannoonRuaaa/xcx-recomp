// Where a run's log and crash.txt go (main.c log_open).
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/platform.h"
#include "update_check.h"

typedef enum {
    LOG_PLACE_NONE,     // nowhere: stderr is no file, and the run is no game or its folder is unknown
    LOG_PLACE_STDERR,   // dir holds the file stderr goes to, which is the log; crash.txt goes beside it
    LOG_PLACE_OWN,      // dir is the logs folder: xcx.log and crash.txt, whatever stderr is
} LogPlace;

// A game run (game = 1) writes logs\xcx.log next to xcx.exe, so a player has one to attach to a report, unless whoever
// started it sent stderr to a file to have the log there (run_game.py, `2> file`). RecompLauncher sends it to a file too,
// but one of its own, for a game that closes at once: the player's Logs button opens the game's logs folder.
static inline LogPlace log_place(int game, char *dir, size_t cap) {
    char *cut = NULL;
    const char *couch = getenv("XCX_COUCH_DIR");   // the second player's copy logs into its own folder (coop_couch.c)
    if (game && couch && *couch) {
        snprintf(dir, cap, "%s", couch);
        cut = dir + strlen(dir);
    } else if (game && (upd_launcher() || !plat_stderr_path(dir, cap)) && plat_exe_path(dir, cap)) {
        cut = plat_last_sep(dir);
        char *f = strrchr(dir, '/');
        if (f > cut) cut = f;
    }
    if (cut && (size_t)(cut - dir) + sizeof "/logs" <= cap) {
        strcpy(cut, "/logs");
        return LOG_PLACE_OWN;
    }
    if (!plat_stderr_path(dir, cap) || !(cut = plat_last_sep(dir))) return LOG_PLACE_NONE;
    *cut = 0;
    return LOG_PLACE_STDERR;
}
