// The platform side of the freeze report and the start-up check for a run that ended without a report, on the real
// platform file (runtime/platform/linux.c or win32.c, built with the rest of the game left out):
//   - plat_thread_list names a thread plat_thread_new started while it runs, and drops it once it has ended, also when
//     it ended by ExitThread inside its function (Windows);
//   - plat_thread_stack reads a blocked thread's return addresses, the innermost ones in this program (Windows; Linux
//     says 0, which the report shows as "stack not readable here");
//   - plat_process_start_time gives this process a start moments ago;
//   - plat_crash_records answers without crashing: 0 or more records on Windows (the Application event log can be read
//     by any user), -1 on Linux (no record a game can read);
//   - `crash_watch_check exit <file>`: plat_exit runs the hook plat_exit_hook set before the process ends (the hook
//     writes the file; tests/crash_watch_test.py checks it is there);
//   - `crash_watch_check break <file>` (Windows): Ctrl+Break on its own console ends the process through Windows'
//     default handler, past plat_exit, and the hook still runs (plat_exit_hook's console handler).
// Built and run by tests/crash_watch_test.py.
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "platform/platform.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <stdbool.h>
#include <time.h>
#endif

// the rest of the game's one call into the platform file's exit path
int cfg_bool(const char *name) { (void)name; return 0; }   // platform/linux.c font lookup
void rt_mods_shutdown(void) {}

static int failures, checks;
#define CHECK(cond, ...)                                                                                              \
    do {                                                                                                              \
        checks++;                                                                                                     \
        if (!(cond)) {                                                                                                \
            failures++;                                                                                               \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                               \
            printf(__VA_ARGS__);                                                                                      \
            printf("\n");                                                                                             \
        }                                                                                                             \
    } while (0)

static const char *exit_file;
static void exit_hook(void) {
    FILE *f = fopen(exit_file, "w");
    if (f) fputs("hook ran\n", f), fclose(f);
}

static volatile int32_t release, started;
static void blocked_main(void *arg) {
    (void)arg;
    plat_xchg32(&started, 1);
    while (!plat_cas32(&release, 0, 0)) plat_sleep_ms(5);   // a thread waiting, as one in a freeze report would be
}

#ifdef _WIN32
static void exiting_main(void *arg) {
    (void)arg;
    ExitThread(0);
}
#endif

static int find(const char *name, uint32_t *id) {
    static uint32_t ids[PLAT_THREAD_REG];
    static char names[PLAT_THREAD_REG][32];
    int n = plat_thread_list(ids, names, PLAT_THREAD_REG, NULL);
    for (int i = 0; i < n; i++)
        if (!strcmp(names[i], name)) {
            if (id) *id = ids[i];
            return 1;
        }
    return 0;
}

static void record(const char *text, void *ctx) {
    (*(int *)ctx)++;
    printf("  record: %s\n", text);
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "exit")) {
        exit_file = argv[2];
        plat_exit_hook(exit_hook);
        plat_exit(0);
    }
#ifdef _WIN32
    if (argc == 3 && !strcmp(argv[1], "break")) {
        exit_file = argv[2];
        plat_exit_hook(exit_hook);
        AllocConsole();   // a console of its own when started without one (a CI runner)
        if (!GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, GetCurrentProcessId())) return 4;
        Sleep(10000);   // the default handler ends the process before this ends; the event goes to this process group only
                        // (started with CREATE_NEW_PROCESS_GROUP), not the console the test runs in
        return 3;
    }
#endif
    PlatThread *t = plat_thread_new(blocked_main, NULL, "freeze probe");
    CHECK(t != NULL, "plat_thread_new failed");
    for (int i = 0; i < 400 && !plat_cas32(&started, 0, 0); i++) plat_sleep_ms(5);
    plat_sleep_ms(20);
    uint32_t id = 0;
    CHECK(find("freeze probe", &id), "plat_thread_list does not name the running thread");
    uintptr_t frames[16];
    int n = id ? plat_thread_stack(id, frames, 16) : 0;
#ifdef _WIN32
    uintptr_t base = 0;
    char mod[128] = "";
    int ours = 0;
    for (int i = 0; i < n; i++)
        if (plat_module_of(frames[i], mod, sizeof mod, &base) && base == plat_exe_base()) ours = 1;
    CHECK(n >= 2, "plat_thread_stack read %d frames of a blocked thread", n);
    CHECK(ours, "no frame of the blocked thread is in this program (%d frames)", n);
    CHECK(plat_thread_stack(plat_thread_id(), frames, 16) == 0, "plat_thread_stack reads its own thread");
#else
    CHECK(n == 0, "plat_thread_stack read %d frames on Linux, which has no way", n);
#endif
    printf("thread list and stack: %d frames\n", n);
    plat_xchg32(&release, 1);
    plat_thread_join(t);
    plat_sleep_ms(20);
    CHECK(!find("freeze probe", NULL), "plat_thread_list still names a thread that ended");
#ifdef _WIN32
    // a thread ended by ExitThread inside its function (as a guest thread's ExitThread does) never returns to the
    // platform's thread start: its slot must still be given back
    PlatThread *x = plat_thread_new(exiting_main, NULL, "exit probe");
    CHECK(x != NULL, "plat_thread_new failed");
    if (x) plat_thread_join(x);
    plat_sleep_ms(20);
    CHECK(!find("exit probe", NULL), "plat_thread_list still names a thread ended by ExitThread");
#endif

    int64_t now = (int64_t)(plat_unix_time_ns() / 1000000000ull);
    int seen = 0;
    int r = plat_crash_records(plat_process_id(), now - 3600, now, record, &seen);   // this process has not ended
#ifdef _WIN32
    CHECK(r >= 0 && r == seen, "plat_crash_records: %d (%d records)", r, seen);
#else
    CHECK(r == -1, "plat_crash_records on Linux: %d", r);
#endif
    printf("crash records for this process: %d\n", r);

    // the start time that tells a running pid from a reused one: this process started moments ago
    int64_t began = plat_process_start_time(plat_process_id());
    CHECK(began <= now + 1 && began >= now - 120, "plat_process_start_time of this process: %lld (now %lld)",
          (long long)began, (long long)now);
    printf("this process started %lld s ago\n", (long long)(now - began));
    printf("crash_watch_check: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
