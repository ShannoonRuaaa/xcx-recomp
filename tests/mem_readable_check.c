// plat_mem_readable on the real platform file (runtime/platform/linux.c or win32.c, built with the rest of the game
// left out): memory the program owns is readable, a null page is not, and a range that runs past the top of the address
// space is not either: without that check a -1 pointer plus its length wraps to a small end, the page loop never runs
// and the range counts as readable, so the caller's read faults.
// Built and run by tests/mem_readable_test.py.
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/sysinfo.h>
#endif
#include "platform/platform.h"

#ifndef _WIN32
#include <stdbool.h>
// the one SDL call linux.c makes
bool SDL_SetClipboardText(const char *text) { (void)text; return true; }
#endif

// the rest of the game's one call into the platform file's exit path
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

int main(void) {
    uint64_t commit = 0, physical = plat_memory_available(&commit);
#ifdef _WIN32
    MEMORYSTATUSEX ms = {.dwLength = sizeof ms};
    CHECK(GlobalMemoryStatusEx(&ms), "no system memory limits");
    CHECK(physical && physical <= ms.ullTotalPhys, "invalid available RAM");
    CHECK(commit && commit <= ms.ullTotalPageFile, "invalid available commit");
#else
    struct sysinfo si = {0};
    CHECK(sysinfo(&si) == 0, "no system memory limits");
    CHECK(physical && physical <= (uint64_t)si.totalram * si.mem_unit, "invalid MemAvailable");
    CHECK(commit == physical, "Linux uses MemAvailable for both limits");
#endif

    static uint8_t small[256];
    size_t big_n = 1u << 20;   // past 16 pages: win32.c's VirtualQuery path
    uint8_t *big = malloc(big_n);
    CHECK(big != NULL, "no buffer");
    uint64_t s = (uint64_t)(uintptr_t)small, b = (uint64_t)(uintptr_t)big;

    CHECK(plat_mem_readable(s, sizeof small), "a static buffer is not readable");
    CHECK(plat_mem_readable(s, 0), "a zero-length range in a static buffer is not readable");
    CHECK(plat_mem_readable(b, big_n), "a 1 MB heap buffer is not readable");
    CHECK(!plat_mem_readable(0, 16), "the null page is readable");

    // ranges that wrap past the top of the address space, small and large
    const uint64_t top = UINT64_MAX;
    CHECK(!plat_mem_readable(top, 0x30), "a -1 pointer with 0x30 bytes is readable");
    CHECK(!plat_mem_readable(top, 0), "a -1 pointer with no length is readable");
    CHECK(!plat_mem_readable(top - 7, 16), "a range ending 8 bytes past the top is readable");
    CHECK(!plat_mem_readable(top - 4095, 4096), "a range ending exactly at the top is readable");
    CHECK(!plat_mem_readable(top - 15, 17 * 4096), "a large range that wraps is readable");
    CHECK(!plat_mem_readable(b, UINT64_MAX), "a real pointer with a length that wraps is readable");

    free(big);
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
