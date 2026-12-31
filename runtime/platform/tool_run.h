// Runs a tool we don't trust with much (a compiler on a stranger's code) and reads what it prints: a time and a memory limit
// that also hold what it starts, low priority, no window, none of our open files and next to nothing of our environment, which is
// what it has over plat_proc_start and plat_run_self.
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    const char *exe;            // full path
    const char *const *args;    // ends with NULL, without exe
    const char *dir;            // where it runs, and its temporary folder
    uint32_t ms;
    uint64_t memory;            // bytes a process
    int (*stop)(void);          // asked while it runs; NULL: never
} ToolRun;

enum { TOOL_TOO_LONG = -1, TOOL_STOPPED = -2, TOOL_NOT_STARTED = -3 };
// Its exit code (0 to 255; 128 and the signal for one ended by it, on Windows 130 when the user's session ends), or one of the above. What it printed (both streams) is in out, cut to cap and ended with a 0. No
// process of it is left when this returns. Should the game end first, Windows ends it too; on Linux the time limit and 5 s, counted
// in processor time, do.
int tool_run(const ToolRun *t, char *out, size_t cap);
