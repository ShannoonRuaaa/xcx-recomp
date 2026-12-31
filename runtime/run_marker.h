// What the run marker of the run before says (logs\running, written and read by main.c run_marker_check), and whether that run crashed:
// it ended without a report or a normal exit, or there would be no marker.
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/platform.h"

typedef struct {
    unsigned pid;       // 0: not known
    long long start;    // Unix seconds, 0: not known
    int froze;          // it wrote a freeze report
    int recovered;      // and showed frames again after it
    int stopped;        // it had shown no frame for so long that the start must have hung (boot.c start_watch)
} RunMarker;

static inline RunMarker run_marker_read(const char *text) {   // NULL: an empty file
    RunMarker m = {0, 0, 0, 0, 0};
    const char *p = text ? strstr(text, "pid ") : NULL;
    if (p) m.pid = (unsigned)strtoul(p + 4, NULL, 10);
    p = text ? strstr(text, "start ") : NULL;
    if (p) m.start = strtoll(p + 6, NULL, 10);
    m.froze = text && strstr(text, "freeze") != NULL;
    m.recovered = text && strstr(text, "freeze recovered") != NULL;
    m.stopped = text && strstr(text, "start stopped") != NULL;
    return m;
}

// records: how many records the system has of that end (plat_crash_records; none or not known: 0 or less). A crash is an end the system
// recorded (a fail-fast, a window Windows closed as not responding), or one in the middle of a freeze. Every other end is one by another
// program, on purpose (a launcher's Stop, Task Manager), also after a freeze the game came back from.
static inline int run_marker_crashed(const RunMarker *m, int records) {
    return records > 0 || (m->froze && !m->recovered);
}

// Whether that run hung until it was ended: in a freeze, before its first frame, or in a window Windows closed as not responding (hung).
// Not when the system recorded a crash (crash): then that is what ended it.
static inline int run_marker_hung(const RunMarker *m, int crash, int hung) {
    return !crash && (hung || m->stopped || (m->froze && !m->recovered));
}

// What a normal exit makes of the marker at path: it goes. But a run that showed no frame at that moment (frozen: a freeze, or a start
// that stopped) was closed because of that, by its window's X or Steam's Stop: its marker moves aside for the next start to find. That is
// no end without a report, so it isn't read as one. A rename and a delete only, as an exit may be in a signal handler.
static inline void run_marker_aside(const char *path, char *out, size_t cap) { snprintf(out, cap, "%s-frozen", path); }
static inline void run_marker_leave(const char *path, const char *aside, int frozen) {
    if (!frozen || !plat_file_replace(path, aside)) plat_file_delete(path);
}
// Takes such a marker: when that run started, 0 none.
static inline long long run_marker_take_aside(const char *aside) {
    uint64_t size = 0;
    char *text = (char *)plat_file_read(aside, &size);
    if (!text) return 0;
    const RunMarker m = run_marker_read(text);
    free(text);
    plat_file_delete(aside);
    return run_marker_hung(&m, 0, 0) ? m.start : 0;
}
