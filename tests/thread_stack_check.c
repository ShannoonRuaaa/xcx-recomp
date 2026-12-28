// plat_thread_new_ex's stack size, on the real platform file (runtime/platform/linux.c or win32.c, built with the rest
// of the game left out): a request below PLAT_STACK_MIN gets PLAT_STACK_MIN, 0 gets PLAT_STACK_DEFAULT and a larger
// request is kept. Each thread asks the system how much stack it was given and how much of it is left to use.
// The second number is the one that matters on Linux: glibc takes the program's thread-locals out of every thread's
// stack. The game's are about 117 KB, so this program has a block of that size too. Without the minimum a 64 KB thread
// doesn't start here, and a 128 KB one starts with almost nothing left.
// Built and run by tests/thread_stack_test.py.
#ifndef _WIN32
#define _GNU_SOURCE
#else
#define _WIN32_WINNT 0x0A00   // GetCurrentThreadStackLimits
#endif
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "platform/platform.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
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

#define TLS_BYTES (117u << 10)
static _Thread_local volatile char tls_block[TLS_BYTES];   // as big as the game's thread-locals on Linux

typedef struct {
    size_t stack;   // what the thread was given, as the system reports it
    size_t left;    // from this thread's first own frame down to the end of its stack
} Probe;

static void probe_main(void *arg) {
    Probe *p = arg;
    volatile char here = 0;
    uintptr_t lo = 0;
    tls_block[0] = tls_block[TLS_BYTES - 1] = 1;   // used, so the block is linked in
#ifdef _WIN32
    ULONG_PTR a, b;
    GetCurrentThreadStackLimits(&a, &b);
    lo = a;
    p->stack = (size_t)(b - a);
#else
    pthread_attr_t a;
    void *base = NULL;
    if (pthread_getattr_np(pthread_self(), &a)) return;
    pthread_attr_getstack(&a, &base, &p->stack);
    pthread_attr_destroy(&a);
    lo = (uintptr_t)base;
#endif
    p->left = (size_t)((uintptr_t)&here - lo);
}

static Probe run(size_t request) {
    Probe p = {0};
    PlatThread *t = plat_thread_new_ex(probe_main, &p, "stack check", request);
    CHECK(t != NULL, "a thread asking for %zu bytes did not start", request);
    if (t) plat_thread_join(t);
    return p;
}

int main(void) {
    // Windows reports the committed-plus-reserved range, which rounds to whole pages; Linux gives a page-sized request exactly.
    const size_t slack = 64u << 10;
    // thread-locals, glibc's own thread data and the frames above the probe's
    const size_t taken = TLS_BYTES + (32u << 10);
    size_t requests[] = {1, 64u << 10, 128u << 10, 256u << 10, PLAT_STACK_MIN - 1};
    for (unsigned i = 0; i < sizeof requests / sizeof *requests; i++) {
        Probe p = run(requests[i]);
        CHECK(p.stack >= PLAT_STACK_MIN, "asked for %zu bytes, got %zu (minimum %u)", requests[i], p.stack, PLAT_STACK_MIN);
        CHECK(p.stack <= PLAT_STACK_MIN + slack, "asked for %zu bytes, got %zu: more than the minimum", requests[i], p.stack);
        CHECK(p.left >= PLAT_STACK_MIN - taken, "asked for %zu bytes, %zu left to use", requests[i], p.left);
    }
    Probe d = run(0);
    CHECK(d.stack >= PLAT_STACK_DEFAULT && d.stack <= PLAT_STACK_DEFAULT + slack, "0 gave %zu, not the default %u", d.stack,
          PLAT_STACK_DEFAULT);
    Probe big = run(PLAT_STACK_DEFAULT * 2);
    CHECK(big.stack >= PLAT_STACK_DEFAULT * 2 && big.stack <= PLAT_STACK_DEFAULT * 2 + slack, "a larger request was changed: %zu",
          big.stack);
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
