#include "mod_archive.h"
#include "mod_boot.h"
#include "mod_catalog_ask.h"
#include "mod_check.h"
#include "mod_auto_update.h"
#include "mods.h"
#include "mod_wasm.h"
#include "wasm_lib.h"
#include "wasm_make.h"
#include "mod_data_pages.h"
// xcx.exe entry: reserves the guest address space, parses the command line and runs one mode.
//
//   xcx.exe [--exefs DIR] [--romfs DIR] [--profile DIR] [--set KEY=VALUE]... [--fullscreen | --windowed] <mode>
//     --set KEY=VALUE   a setting of xcx.ini (any case, XCX_ optional), as if the environment set XCX_KEY:
//                       it wins over xcx.ini (cfg.c cfg_args); repeatable; an unknown key stops with exit 2
//     --fullscreen, --windowed    --set FULLSCREEN=1, --set FULLSCREEN=0
//     --help            this list on stdout, exit 0
//     --selftest        layout, dispatch table and host-function registry; needs no game files
//     --probe-loader    load and relocate the modules, check them against the measured XCX 2.0.0 values
//     --probe-kernel, --probe-ipc, --probe-services, --probe-fs    host probes
//     --probe-gfx-abi   NVN object layouts against nvn.h's reserved sizes; needs no game files
//     --probe-nvn, --probe-nvn-tex, --probe-window, --probe-shader, --probe-vkmem, --probe-vkexec    graphics probes
//     --probe-movie     host VP9 movie::Decoder on one RomFS movie; skips without game data
//     --probe-mask      the bug report's masking (pii_mask.c) of the file XCX_PROBE_MASK_IN to stdout; the comma-
//                       separated XCX_PROBE_MASK_NAMES are masked as user names too; needs no game files
//     --probe-discord   the Discord Rich Presence exchange (discord_rpc.c) once, without the game and without the
//                       setting being on; skips without a Discord client
//     --probe-playtime  play time (playtime.c): its file's parsing, a missing, a valid and a damaged file, the
//                       periodic save and the tick's cap; needs no game files
//     --boot            run the game to the first NVN call
//     --seconds S       run the game (implies --boot's start-up) until the world clock (game time since the first
//                       present) passed S seconds, then exit 0 at that present
//     --shot PNG        with --seconds: save that frame; env XCX_GPU=null|vulkan selects the back end
//     (no mode)         run the game
//
// Also here: the runtime services the generated code calls besides rt_dispatch and rt_svc (rt_brk, rt_udf,
// rt_ticks, the function profiler hook), logging, SHA-256, and the crash reporter (a vectored exception handler that
// names the lifted function, the guest registers and the guest frame-pointer chain).
#include <ctype.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "coop_addon.h"
#include "coop_couch.h"
#include "host.h"
#include "platform/platform.h"
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif
#include "sha256.h"
#include "bug_report.h"
#include "creator_layout.h"
#include "creator_modify.h"
#include "pii_mask.h"
#include "mod_safestart.h"
#include "plan_log.h"
#include "run_marker.h"
#include "state_log.h"
#include "test_hooks.h"
#include "mod_whole.h"
#include "romfs_mods.h"
#include "update_check.h"

#define MAX_MODULES 16

// ---- logging, tracing, hashing
unsigned rt_trace;

// Log file. A game run whose stderr is not a file already (started from Explorer, a shortcut or a console) also
// writes its log to logs\xcx.log next to xcx.exe, so a player has one to attach to a report; run_game.py and
// `2> file` keep their own file. Each start moves the earlier logs to xcx.1.log .. xcx.4.log. A file stops at 64 MiB
// (XCX_TRACE can write that much). Lines from before log_open wait in a static buffer: mem_init runs first so that
// nothing else lands in the guest address space, and an earlier open would put the CRT's heap there.
#define LOG_KEEP 5
#define LOG_CAP (64ull << 20)
enum { LOG_EARLY, LOG_FILE, LOG_OFF };
static int g_log_state;
static PlatAppend *g_log_file;
static char g_log_path[PLAT_PATH_MAX * 3];
static char g_log_early[32768];
static size_t g_log_early_n;
static uint64_t g_log_bytes;
static char g_crash_path[PLAT_PATH_MAX * 3 + 16];   // rt_crash_report_path; set by log_open

// The last 64 KiB written to the log, for the crash report's "last log lines": a ring every write copies into. Lines
// of threads that write at once may interleave in it; the report is for reading, so that is fine.
#define LOG_TAIL (64u << 10)
static char g_log_tail[LOG_TAIL];
static uint64_t g_log_tail_at;

static void tail_put(const char *p, size_t n) {
    if (n > LOG_TAIL) p += n - LOG_TAIL, n = LOG_TAIL;
    uint64_t at = __atomic_fetch_add(&g_log_tail_at, n, __ATOMIC_RELAXED);
    size_t o = (size_t)(at % LOG_TAIL), first = n < LOG_TAIL - o ? n : LOG_TAIL - o;
    memcpy(g_log_tail + o, p, first);
    memcpy(g_log_tail, p + first, n - first);
}

void rt_log_raw(const char *p, size_t n) {
    if (TEST_HOOKS_ON()) test_plan_log_feed(p, n);   // a plan's log: condition (before the file's size cap)
    fwrite(p, 1, n, stderr);
    tail_put(p, n);
    int state = __atomic_load_n(&g_log_state, __ATOMIC_ACQUIRE);
    if (state == LOG_EARLY) {
        size_t at = __atomic_fetch_add(&g_log_early_n, n, __ATOMIC_RELAXED);
        if (at + n <= sizeof g_log_early) memcpy(g_log_early + at, p, n);
    } else if (state == LOG_FILE) {
        uint64_t at = __atomic_fetch_add(&g_log_bytes, n, __ATOMIC_RELAXED);
        if (at + n <= LOG_CAP) {
            plat_append_write(g_log_file, p, n);
        } else if (at <= LOG_CAP) {   // the first write past the cap says so, once
            static const char cut[] = "[host] log: the file reached 64 MiB, the rest of this run goes to stderr only\n";
            plat_append_write(g_log_file, cut, sizeof cut - 1);
        }
    }
}

void rt_vlogf(const char *fmt, va_list ap) {
    char buf[2048];
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    if (n > 0) rt_log_raw(buf, n < (int)sizeof buf ? (size_t)n : sizeof buf - 1);
}

void rt_logf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    rt_vlogf(fmt, ap);
    va_end(ap);
}

void rt_log(const char *fmt, ...) {
    char buf[2048];
    int n = snprintf(buf, sizeof buf, "[host] ");
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(buf + n, sizeof buf - n - 1, fmt, ap);
    va_end(ap);
    n = k < 0 ? n : n + k < (int)sizeof buf - 1 ? n + k : (int)sizeof buf - 2;
    buf[n++] = '\n';
    rt_log_raw(buf, n);
}

void rt_fast_cores(void) {
    static int on = -1, logged;
    if (on < 0) on = cfg_bool("XCX_FAST_CORES");
    uint32_t n = on ? plat_thread_prefer_fast_cores() : 0;
    if (!__atomic_exchange_n(&logged, 1, __ATOMIC_RELAXED))
        rt_log(!on ? "cpu: fast cores off (fast_cores = 0)"
               : n ? "cpu: hybrid CPU: the game's threads prefer the %u logical processors of its fastest cores"
                   : "cpu: one kind of core: every thread may run on any of them", n);
}

const char *rt_log_path(void) {
    return __atomic_load_n(&g_log_state, __ATOMIC_ACQUIRE) == LOG_FILE ? g_log_path : NULL;
}

const char *rt_crash_report_path(void) { return g_crash_path[0] ? g_crash_path : NULL; }

int rt_crash_report_nth(int i, char *out, size_t cap) {
    if (!g_crash_path[0] || snprintf(out, cap, "%s", g_crash_path) >= (int)cap) return 0;
    if (!i) return 1;
    size_t n = strlen(out);   // ".../crash.txt" -> ".../crash.<i>.txt"
    if (n < 4) return 0;
    out[n - 4] = 0;
    return snprintf(out + n - 4, cap - (n - 4), ".%d.txt", i) < (int)(cap - (n - 4));
}

// Opens the log file for a game run (game = 1) and writes the buffered lines to it; anything else drops them. Runs on
// the main thread before the boot starts other threads.
static void log_open(int game) {
    char dir[PLAT_PATH_MAX * 3], from[PLAT_PATH_MAX * 3 + 16], to[PLAT_PATH_MAX * 3 + 16];
    char *cut = NULL;
    if (game && !plat_stderr_path(dir, sizeof dir) && plat_exe_path(dir, sizeof dir)) {
        cut = plat_last_sep(dir);
        char *f = strrchr(dir, '/');
        if (f > cut) cut = f;
    }
    const char *couch = getenv("XCX_COUCH_DIR");   // the second player's copy logs into its own folder (coop_couch.c)
    if (game && couch && *couch) {
        snprintf(dir, sizeof dir, "%s", couch);
        cut = dir + strlen(dir);
    }
    if (cut && (size_t)(cut - dir) + sizeof "/logs" <= sizeof dir) {
        strcpy(cut, "/logs");
        plat_file_mkdir_p(dir);
        for (int i = LOG_KEEP - 1; i > 0; i--) {   // xcx.3.log -> xcx.4.log, ..., xcx.log -> xcx.1.log
            if (i > 1) snprintf(from, sizeof from, "%s/xcx.%d.log", dir, i - 1);
            else snprintf(from, sizeof from, "%s/xcx.log", dir);
            snprintf(to, sizeof to, "%s/xcx.%d.log", dir, i);
            if (plat_file_exists(from)) plat_file_replace(from, to);
        }
        snprintf(g_log_path, sizeof g_log_path, "%s/xcx.log", dir);
        g_log_file = plat_append_open(g_log_path);
        snprintf(g_crash_path, sizeof g_crash_path, "%s/crash.txt", dir);
    } else if (plat_stderr_path(dir, sizeof dir) && (cut = plat_last_sep(dir))) {   // run_game.py, `2> file`
        *cut = 0;
        snprintf(g_crash_path, sizeof g_crash_path, "%s/crash.txt", dir);
    }
    if (!g_log_file) {
        __atomic_store_n(&g_log_state, LOG_OFF, __ATOMIC_RELEASE);
        return;
    }
    size_t n = __atomic_load_n(&g_log_early_n, __ATOMIC_RELAXED);
    if (n > sizeof g_log_early) n = sizeof g_log_early;
    plat_append_write(g_log_file, g_log_early, n);
    g_log_bytes = n;
    __atomic_store_n(&g_log_state, LOG_FILE, __ATOMIC_RELEASE);
    rt_log("log: %s", g_log_path);
}

static void parse_trace(void) {
    const char *e = cfg_get("XCX_TRACE");   // no default: nothing is traced when unset
    if (!e) return;
    static const struct { const char *name; unsigned bit; } names[] = {
        {"svc", RT_TRACE_SVC}, {"host", RT_TRACE_HOSTCALL}, {"ipc", RT_TRACE_IPC}, {"fs", RT_TRACE_FS},
        {"gfx", RT_TRACE_GFX}, {"perf", RT_TRACE_PERF}, {"sched", RT_TRACE_SCHED}, {"audio", RT_TRACE_AUDIO},
        {"present", RT_TRACE_PRESENT}, {"all", ~0u}};
    for (const char *p = e; *p;) {
        size_t n = strcspn(p, ",");
        int known = 0;
        for (unsigned i = 0; i < sizeof names / sizeof *names; i++)
            if (strlen(names[i].name) == n && !strncmp(p, names[i].name, n)) rt_trace |= names[i].bit, known = 1;
        if (!known && n) rt_log("XCX_TRACE: unknown item '%.*s' (svc, host, ipc, fs, gfx, perf, sched, audio, present, all)", (int)n, p);
        p += n + (p[n] == ',');
    }
}

void rt_sha256(const void *p, size_t n, uint8_t out[32]) { sha256(p, n, out); }

// ---- configuration
static RtConfig cfg;
const RtConfig *rt_config(void) { return &cfg; }

// ---- runtime services the generated code calls (cpu.h)
volatile int g_fnprof = 0;
// FN_ENTER calls this at every lifted function's entry while g_fnprof is set: only a test plan's fnrec window sets it
// (test_traces.c), so it is reached only with the test hooks on.
void fnprof_hit(uint64_t addr, uint64_t lr, uint64_t x0) { test_fnrec_hit(addr, lr, x0); }

void rt_brk(Cpu *c, uint32_t imm, uint64_t pc) {
    char at[128], lr[128];
    rt_fatal("brk #%#x at %s (lr %s)", imm, ldr_describe(pc, at, sizeof at), ldr_describe(c->x[30], lr, sizeof lr));
}

void rt_udf(Cpu *c, uint64_t pc) {
    char at[128], lr[128];
    rt_fatal("undefined instruction at %s (lr %s)", ldr_describe(pc, at, sizeof at),
             ldr_describe(c->x[30], lr, sizeof lr));
}

// CNTPCT_EL0: the Switch counter runs at 19.2 MHz. The scale is set before main, so no thread reads it half written.
static PlatScale tick_scale;

__attribute__((constructor)) static void tick_scale_init(void) { tick_scale = plat_scale(19200000u, plat_counter_hz()); }

uint64_t rt_ticks(void) { return plat_scaled(tick_scale, plat_counter()); }

// ---- crash reporter
typedef struct { uintptr_t host; uint64_t guest; } FnRev;
static FnRev *fn_rev;
static uint64_t fn_rev_n;

static int by_host(const void *a, const void *b) {
    uintptr_t x = ((const FnRev *)a)->host, y = ((const FnRev *)b)->host;
    return x < y ? -1 : x > y;
}

// The lifted function that contains a host code address, by the nearest function start below it.
static uint64_t lifted_function(uintptr_t rip) {
    if (!fn_rev) {
        static RtModule mods[MAX_MODULES];
        int n = rt_linked_modules(mods, MAX_MODULES);
        uint64_t total = 0;
        for (int i = 0; i < n; i++) total += mods[i].count;
        fn_rev = malloc((total ? total : 1) * sizeof *fn_rev);
        if (!fn_rev) return 0;
        for (int i = 0; i < n; i++)
            for (uint64_t k = 0; k < mods[i].count; k++)
                fn_rev[fn_rev_n++] = (FnRev){(uintptr_t)mods[i].fns[k], mods[i].addrs[k]};
        qsort(fn_rev, fn_rev_n, sizeof *fn_rev, by_host);
    }
    // The lifted code is one range with the host code after it; an address above the last function start is taken for
    // host code, which costs only the last function's body.
    if (!fn_rev_n || rip > fn_rev[fn_rev_n - 1].host) return 0;
    uint64_t lo = 0, hi = fn_rev_n;
    while (lo < hi) {
        uint64_t mid = (lo + hi) / 2;
        if (fn_rev[mid].host <= rip) lo = mid + 1;
        else hi = mid;
    }
    return lo ? fn_rev[lo - 1].guest : 0;
}

static int readable(uint64_t a, uint64_t n) { return plat_mem_readable(a, n); }

#ifdef _WIN32
// XCX_WATCH=<hex guest address>|alias+<hex offset>: a debugging write watchpoint on 4 bytes (alias+: an offset in the
// alias region, whose base is chosen at start-up; a plan's watch line also takes main+<hex offset>, in the game's main
// module). A thread makes the page that holds them read-only once it is committed and writable. A write to the page
// that does not cover the 4 bytes is let through: the page is made writable for that one instruction (the trap flag),
// then read-only again in the single-step exception that follows it. The first 16 writes that reach them are logged
// with the lifted function and the guest call chain, and let through the same way; then the page stays writable. The
// thread puts the protection back when the runtime made the page writable again (memory.c thaws and copy-on-write,
// alias views mapped again). A test plan's "watch" line arms it on an address found while running (test_traces.c,
// rt_watch_arm).
// Accepted gaps (docs/testing.md "Debug traces"): another thread's write during one thread's one-instruction window
// goes through unseen, or is logged as that thread's write when it started up to 31 bytes before the 4 bytes; writes in
// the millisecond before the thread puts the protection back go through unseen.
static volatile uint64_t watch_page, watch_addr;
static volatile LONG watch_hits, watch_armed, watch_open;   // watch_open: threads inside a let-through write
static __thread int watch_step;   // this thread's let-through write: put the protection back at its single-step
// A write that starts before the 4 bytes reaches them only if it is long enough: its single-step compares them with
// their value before it (this thread's), and logs it as a hit when they changed.
static __thread int watch_check;
static __thread uint32_t watch_before;
static __thread uint64_t watch_at, watch_rip;

static DWORD WINAPI watch_thread(void *arg) {
    (void)arg;
    int told_wait = 0;
    while (watch_hits < 16) {
        MEMORY_BASIC_INFORMATION mbi;
        DWORD old;
        int q = VirtualQuery((void *)(uintptr_t)watch_page, &mbi, sizeof mbi) && mbi.State == MEM_COMMIT;
        // Only a page the game can write, so the watch never makes code, read-only data or a no-access page writable.
        // Read-only and frozen by memory.c (mem_frozen) counts too: the fault then goes through its bookkeeping first.
        int writable = q && (mbi.Protect == PAGE_READWRITE || (mbi.Protect == PAGE_READONLY && mem_frozen(watch_page)));
        if (!watch_armed) {
            if (writable && VirtualProtect((void *)(uintptr_t)watch_page, 4096, PAGE_READONLY, &old)) {
                rt_logf("watch: armed on %#llx\n", (unsigned long long)watch_addr);
                watch_armed = 1;
            } else if (!told_wait++) {
                rt_logf("watch: %#llx is not in a committed, writable page yet; armed once it is\n",
                        (unsigned long long)watch_addr);
            }
        } else if (q && mbi.Protect == PAGE_READWRITE && !watch_open &&
                   VirtualProtect((void *)(uintptr_t)watch_page, 4096, PAGE_READONLY, &old)) {
            static int told;
            if (told++ < 4) rt_logf("watch: the page was made writable again; armed again\n");
        }
        Sleep(watch_armed ? 1 : 50);
    }
    return 0;
}

// Lets the faulting write through: writable for one instruction, then the single-step exception arms the page again.
// 0 when the page can't be made writable (decommitted meanwhile): the fault goes on to the crash handler.
static int watch_let_through(EXCEPTION_POINTERS *ep) {
    DWORD old;
    // open before the page is writable, so the watch thread can't re-arm it in between (once per thread and step)
    int first = !watch_step;
    if (first) InterlockedIncrement(&watch_open);
    if (!VirtualProtect((void *)(uintptr_t)watch_page, 4096, PAGE_READWRITE, &old)) {
        if (first) InterlockedDecrement(&watch_open);
        watch_check = 0;
        return 0;
    }
    ep->ContextRecord->EFlags |= 0x100;
    watch_step = 1;
    return 1;
}

// A hit: the write, the host instruction and the lifted function it is in, the host and guest call chains (this thread's,
// at the write or at the single-step right after it).
static void watch_log(uint64_t at, uint64_t rip) {
    char d[160];
    uint64_t f = lifted_function((uintptr_t)rip);
    rt_logf("watch: write %#llx from host xcx.exe rip %p, lifted f_%llx = %s\n", (unsigned long long)at,
            (void *)(uintptr_t)rip, (unsigned long long)f, f ? ldr_describe(f, d, sizeof d) : "?");
    void *bt[24];
    USHORT nbt = RtlCaptureStackBackTrace(0, 24, bt, NULL);
    uintptr_t exe = (uintptr_t)GetModuleHandleW(NULL);
    for (USHORT i = 0; i < nbt; i++)
        if ((uintptr_t)bt[i] - exe < (256u << 20)) rt_logf("  host xcx.exe+%#llx\n", (unsigned long long)((uintptr_t)bt[i] - exe));
    Cpu *c = kern_cpu();
    if (c) {
        rt_logf("  lr %s\n", ldr_describe(c->x[30], d, sizeof d));
        uint64_t fp = c->x[29];
        for (int n = 0; n < 12 && fp && !(fp & 7) && readable(fp, 16); n++) {
            uint64_t next = LD64(fp), lr = LD64(fp + 8);
            rt_logf("  guest frame %2d: %s\n", n, ldr_describe(lr, d, sizeof d));
            if (next <= fp || next - fp > (64u << 20)) break;
            fp = next;
        }
    }
    fflush(stderr);
    InterlockedIncrement(&watch_hits);
}

static int watch_hit(EXCEPTION_POINTERS *ep) {
    EXCEPTION_RECORD *r = ep->ExceptionRecord;
    if (r->ExceptionCode == EXCEPTION_SINGLE_STEP && watch_step) {
        DWORD old;
        MEMORY_BASIC_INFORMATION mbi;
        watch_step = 0;
        // read-only again first, so other threads' writes fault while this one is logged
        if (watch_hits < 16) VirtualProtect((void *)(uintptr_t)watch_page, 4096, PAGE_READONLY, &old);
        if (watch_check && VirtualQuery((void *)(uintptr_t)watch_page, &mbi, sizeof mbi) && mbi.State == MEM_COMMIT &&
            (mbi.Protect == PAGE_READONLY || mbi.Protect == PAGE_READWRITE)) {   // (still mapped: the read can't fault)
            uint32_t now;
            memcpy(&now, (const void *)(uintptr_t)watch_addr, 4);
            if (now != watch_before && watch_hits < 16) {
                watch_log(watch_at, watch_rip);
                if (watch_hits >= 16) VirtualProtect((void *)(uintptr_t)watch_page, 4096, PAGE_READWRITE, &old);
            }
        }
        watch_check = 0;
        InterlockedDecrement(&watch_open);
        return 1;
    }
    if (!watch_page || r->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || r->NumberParameters < 2 ||
        r->ExceptionInformation[0] != 1 || (r->ExceptionInformation[1] & ~4095ull) != watch_page)
        return 0;
    // After the 16th logged write the watch is over: faults on the page are memory.c's (a later freeze or copy-on-write).
    // A page that is not read-only now (made no-access meanwhile) is not let through either: its writes go on to the
    // crash handler as they would without the watch.
    MEMORY_BASIC_INFORMATION mbi;
    if (watch_hits >= 16 || !VirtualQuery((void *)(uintptr_t)watch_page, &mbi, sizeof mbi) ||
        mbi.Protect != PAGE_READONLY)
        return 0;
    uint64_t at = r->ExceptionInformation[1];
    // This handler runs ahead of memory.c's (it was added later, both first): what memory.c does for a write to a frozen
    // region or a copy-on-write block happens here first, so its tracking holds.
    mem_write_fault_note(at);
    // Which writes reach the 4 bytes: one that starts on them always does. One that starts up to 31 bytes before them
    // (a store of up to 32 bytes: one ymm store, as memset, memcpy and the lifted DC ZVA make) does when it is long
    // enough, which the fault doesn't say: its single-step checks whether they changed. Any other write to the page is
    // another variable's.
    if (at - watch_addr < 4) {
        watch_log(at, ep->ContextRecord->Rip);
    } else if (watch_addr - at <= 31) {
        memcpy(&watch_before, (const void *)(uintptr_t)watch_addr, 4);
        watch_at = at, watch_rip = ep->ContextRecord->Rip, watch_check = 1;
    }
    return watch_let_through(ep);
}

// Windows diagnostics: the XCX_WATCH watchpoint ahead of the crash hook (platform/win32.c), which would take its writes
// for crashes; behind it, a log line naming the module of a fault outside our code that nothing resolved, as an
// unhandled one ends the process with no other trace.
static LONG CALLBACK watch_handler(EXCEPTION_POINTERS *ep) {
    return watch_hit(ep) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}

// Parses the hex number at s: 1 with *v set when it is one, followed by nothing but blanks.
static int watch_hex(const char *s, uint64_t *v) {
    char *end;
    if (!isxdigit((unsigned char)*s)) return 0;
    *v = strtoull(s, &end, 16);
    while (*end == ' ' || *end == '\t') end++;
    return !*end;
}

// XCX_WATCH at start-up, or a test plan's watch line: one watchpoint per run. 0 when refused (logged). Plan lines run
// in the present, after the modules are loaded, so main+ is known there; main+ takes the module's data, not its code.
int rt_watch_arm(const char *spec) {
    static LONG started;
    uint64_t off, a = 0;
    if (!strncmp(spec, "alias+", 6)) {
        const RtRange *al = &mem_layout()->alias;
        if (watch_hex(spec + 6, &off) && off < al->size && al->size - off >= 4) a = al->base + off;
    } else if (!strncmp(spec, "main+", 5)) {
        const RtLoaded *m = ldr_count() > 0 ? ldr_module(0) : NULL;
        if (!m) {
            rt_logf("watch: %s: the game is not loaded yet (a plan's watch line can use main+)\n", spec);
            return 0;
        }
        if (watch_hex(spec + 5, &off) && off >= m->data_off && off < m->size && m->size - off >= 4) a = m->base + off;
    } else if (watch_hex(spec, &off) && off && off < RT_ADDRESS_LIMIT - 4) {
        a = off;
    }
    if (!a || (a & 4095) > 4092) {
        rt_logf("watch: '%s' is not a guest address, alias+<hex offset> or main+<hex offset> in the module's data, "
                "with its 4 bytes in one page\n", spec);
        return 0;
    }
    if (InterlockedExchange(&started, 1)) {
        rt_logf("watch: one watchpoint per run; %#llx is on, %#llx not watched\n", (unsigned long long)watch_addr,
                (unsigned long long)a);
        return 0;
    }
    watch_addr = a, watch_page = a & ~4095ull;
    AddVectoredExceptionHandler(1, watch_handler);
    HANDLE t = CreateThread(NULL, 0, watch_thread, NULL, 0, NULL);
    if (!t) {
        rt_logf("watch: no thread to arm it (%lu)\n", (unsigned long)GetLastError());
        return 0;
    }
    CloseHandle(t);
    return 1;
}

static LONG CALLBACK diag_handler(EXCEPTION_POINTERS *ep) {
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION &&
        code != EXCEPTION_INT_DIVIDE_BY_ZERO && code != EXCEPTION_PRIV_INSTRUCTION && code != EXCEPTION_STACK_OVERFLOW &&
        code != EXCEPTION_IN_PAGE_ERROR)
        return EXCEPTION_CONTINUE_SEARCH;
    uintptr_t rip = (uintptr_t)ep->ContextRecord->Rip;
    HMODULE self = GetModuleHandleW(NULL);
    MODULEINFO mi;
    if (!GetModuleInformation(GetCurrentProcess(), self, &mi, sizeof mi) || rip - (uintptr_t)mi.lpBaseOfDll >= mi.SizeOfImage) {
        // Not our code: leave it to the handler that expects it, but name the module, as an unhandled one ends the
        // process with no other trace. First-chance exceptions a DLL handles itself land here too, so only the first
        // few are logged.
        static volatile LONG foreign;
        if (InterlockedIncrement(&foreign) <= 20) {
            HMODULE m = NULL;
            wchar_t name[MAX_PATH] = L"?";
            if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   (LPCWSTR)rip, &m))
                GetModuleFileNameW(m, name, MAX_PATH);
            const wchar_t *base = wcsrchr(name, L'\\');
            Cpu *gc = kern_cpu();
            char d[160];
            rt_logf("exception %#lx in %ls+%#llx (thread %lu%s%s)%s%#llx\n", code, base ? base + 1 : name,
                    (unsigned long long)(rip - (uintptr_t)m), GetCurrentThreadId(), gc ? ", guest lr " : "",
                    gc ? ldr_describe(gc->x[30], d, sizeof d) : "",
                    code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2 ? ", address " : "",
                    code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2
                        ? (unsigned long long)ep->ExceptionRecord->ExceptionInformation[1] : 0ull);
            fflush(stderr);
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

// The crash report: each line goes to the log (stderr and logs\xcx.log) and to crash.txt (rt_crash_report_path),
// which a player can attach on its own; the bug report zip of the menu carries it too.
static PlatAppend *g_crash_file;
// Set when a crash took crash.txt over from a report still running (crash_claim): only that thread writes from then on,
// and the report's thread, if it resumes, writes nothing more and closes nothing.
static volatile uint32_t g_crash_owner;

static int crash_writer(void) { return !g_crash_owner || g_crash_owner == plat_thread_id(); }

static void crash_out(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void crash_out(const char *fmt, ...) {
    if (!crash_writer()) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if (n >= (int)sizeof buf) n = sizeof buf - 1;
    rt_log_raw(buf, (size_t)n);
    if (g_crash_file) plat_append_write(g_crash_file, buf, (size_t)n);
}

static void crash_file_only(const char *p, size_t n) {
    if (g_crash_file && n && crash_writer()) plat_append_write(g_crash_file, p, n);
}

// Opens crash.txt and writes its head: what it is (kind: "crash", "freeze", "ended without a report"), the version, the
// time and the log it belongs to (log NULL: this run's).
static char g_tail_copy[LOG_TAIL];   // the log tail as it was at crash_begin, oldest first: a long report would
                                     // overwrite the ring
static size_t g_tail_have;           // its length
static int g_tail_cut;               // the ring had wrapped: the copy's first line is a piece

static void crash_begin(const char *kind, const char *log) {
    if (!log) {   // this run's report: keep the lines before it (another run's report reads that run's log instead)
        uint64_t total = __atomic_load_n(&g_log_tail_at, __ATOMIC_RELAXED);
        size_t have = total < LOG_TAIL ? (size_t)total : LOG_TAIL, from = (size_t)((total - have) % LOG_TAIL),
               first = have < LOG_TAIL - from ? have : LOG_TAIL - from;
        memcpy(g_tail_copy, g_log_tail + from, first);
        memcpy(g_tail_copy + first, g_log_tail, have - first);
        g_tail_have = have;
        g_tail_cut = total > LOG_TAIL;
    }
    const char *path = rt_crash_report_path();
    if (!path) return;
    char dir[sizeof g_crash_path];
    snprintf(dir, sizeof dir, "%s", path);
    char *cut = plat_last_sep(dir);
    if (cut) *cut = 0, plat_file_mkdir_p(dir);
    char from[sizeof g_crash_path + 16], to[sizeof g_crash_path + 16];
    for (int i = RT_CRASH_KEEP - 1; i > 0; i--)   // crash.6.txt -> crash.7.txt, ..., crash.txt -> crash.1.txt
        if (rt_crash_report_nth(i - 1, from, sizeof from) && rt_crash_report_nth(i, to, sizeof to) &&
            plat_file_exists(from))
            plat_file_replace(from, to);
    if (g_crash_file) plat_append_close(g_crash_file);   // a freeze report kept open for its "recovered" line
    g_crash_file = plat_append_open(path);
    if (!g_crash_file) return;
    char line[PLAT_PATH_MAX * 3 + 512];
    struct tm t;
    plat_local_time(&t);
    bug_report_version_line(line, sizeof line);
    int n = snprintf(line + strlen(line), sizeof line - strlen(line),
                     "\nXCX Recomp crash report, %04d-%02d-%02d %02d:%02d:%02d local time\nKind: %s\nLog: %s\n\n",
                     t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, kind,
                     log ? log : rt_log_path() ? rt_log_path() : "stderr");
    (void)n;
    crash_file_only(line, strlen(line));
}

static void crash_line(const char *s) { crash_file_only(s, strlen(s)); }   // crash.txt only

// Where the last CRASH_TAIL_LINES lines of text[0, have) begin; cut: the first line is a piece (skipped).
#define CRASH_TAIL_LINES 80
static size_t tail_start(const char *text, size_t have, int cut) {
    size_t start = 0;
    if (cut)
        while (start < have && text[start++] != '\n') {}
    size_t at = have;
    for (int lines = 0; at > start && lines <= CRASH_TAIL_LINES; at--)
        if (text[at - 1] == '\n' && ++lines > CRASH_TAIL_LINES) break;
    return at < start ? start : at;
}

// The log's last lines before the report (crash_begin) into crash.txt under head; the log has them already.
static void crash_tail(const char *head) {
    size_t at = tail_start(g_tail_copy, g_tail_have, g_tail_cut);
    crash_file_only(head, strlen(head));
    crash_file_only(g_tail_copy + at, g_tail_have - at);
}

// The log's last lines and the game state, then a line in the log that tells the player where the report is. Ends the
// process.
_Noreturn static void crash_end(int code) {
    crash_tail("\nThe last lines of the log before the crash:\n");
    state_log_crash(crash_line);   // the game state and its last changes (state_log.c)
    if (g_crash_file)
        rt_logf("[host] crash: the report is in %s. Attach it to a bug report, or after a restart use F1 > Advanced > "
                "Make a bug report, which packs it with the logs.\n", rt_crash_report_path());
    fflush(stderr);
    plat_exit(code);
}

// The guest side of the crashed thread: the registers, the host function a guest call entered, and the guest call
// chain by the frame-pointer chain (x29).
static void crash_guest(void) {
    char d[160];
    Cpu *c = kern_cpu();
    if (!c) {
        crash_out("  not on a guest thread\n");
        return;
    }
    crash_out("guest registers:\n");
    for (int i = 0; i < 31; i++)
        crash_out("  x%-2d %016llx%s", i, (unsigned long long)c->x[i], i % 4 == 3 ? "\n" : "");
    const char *hf = hostfn_name(c->pc);   // a crash inside a host function: c->pc is its synthetic address
    crash_out("  sp  %016llx\n  pc  %016llx%s%s  lr %s\n", (unsigned long long)c->sp, (unsigned long long)c->pc,
              hf ? " host function " : "", hf ? hf : "", ldr_describe(c->x[30], d, sizeof d));
    crash_out("guest call chain:\n");
    uint64_t fp = c->x[29];
    for (int n = 0; n < 32 && fp && !(fp & 7) && readable(fp, 16); n++) {
        uint64_t next = LD64(fp), lr = LD64(fp + 8);
        crash_out("  guest frame %2d: %s\n", n, ldr_describe(lr, d, sizeof d));
        if (next <= fp || next - fp > (64u << 20)) break;
        fp = next;
    }
}

// One host return address: its module and offset, and for this executable the lifted function it is in.
static void crash_host_frame(int i, uintptr_t pc, const char *module, uintptr_t offset) {
    char d[160];
    if (module) {
        const char *mod = wasm_lib_mod(pc - offset);
        crash_out("  host frame %2d: %s+%#llx%s%s\n", i, *module ? module : "outside every module", (unsigned long long)offset,
                  mod ? " in the mod " : "", mod ? mod : "");
        return;
    }
    uint64_t g = lifted_function(pc);
    if (g) crash_out("  host frame %2d: xcx+%#llx in lifted function f_%llx = %s\n", i, (unsigned long long)offset,
                     (unsigned long long)g, ldr_describe(g, d, sizeof d));
    else crash_out("  host frame %2d: xcx+%#llx\n", i, (unsigned long long)offset);
}

// Host return addresses: module and offset each (crash_host_frame).
static void crash_host_frames(const uintptr_t *frames, int n) {
    uintptr_t exe = plat_exe_base();
    for (int i = 0; i < n; i++) {
        char name[128];
        uintptr_t base = 0;
        if (plat_module_of(frames[i], name, sizeof name, &base))
            crash_host_frame(i, frames[i], base == exe ? NULL : name, frames[i] - base);
        else
            crash_host_frame(i, frames[i], "", frames[i]);
    }
}

// Who writes crash.txt: 0 nobody, 1 a crash (for good: the process ends), 2 a report the game survives (a freeze, the
// start-up check), for a moment. A crash during such a report waits for it, so the two never mix, and takes over
// when the report's own thread crashed or the report has not ended within 3 s (it may be what hangs): the crash is
// written to a new crash.txt, and the report's file is left open to its thread.
static volatile int32_t g_crash_busy;
static volatile uint32_t g_report_tid;   // the thread of the report that holds 2

// logs\running (the run marker, run_marker_check below); emptied, it is neither written nor removed any more
static char g_marker_path[sizeof g_crash_path + 16];

static int crash_claim(void) {
    for (int waited = 0;; waited += 10) {
        int32_t was = 0;
        if (__atomic_compare_exchange_n(&g_crash_busy, &was, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return 1;
        if (was != 2) return 0;   // a crash is being reported already (as before: the caller exits)
        if (g_report_tid == plat_thread_id() || waited >= 3000) {
            if (__atomic_compare_exchange_n(&g_crash_busy, &was, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                g_crash_owner = plat_thread_id();
                g_crash_file = NULL;   // the report's file stays open: its thread may be writing to it now
                return 1;
            }
            continue;
        }
        plat_sleep_ms(10);
    }
}

static int report_claim(void) {
    int32_t was = 0;
    if (!__atomic_compare_exchange_n(&g_crash_busy, &was, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return 0;
    g_report_tid = plat_thread_id();
    return 1;
}

static void report_release(void) {
    int32_t was = 2;
    g_report_tid = 0;
    __atomic_compare_exchange_n(&g_crash_busy, &was, 0, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

static void crash_handler(const PlatCrash *x) {
    if (!crash_claim()) plat_exit(71);
    char d[160];
    uintptr_t rip = x->rip;
    crash_begin("crash", NULL);
    crash_out("FATAL: %s (%#x) at host %p (", x->what, x->code, (void *)rip);
    if (x->module && !*x->module) crash_out("outside every module)");
    else crash_out("%s+%#llx)", x->module ? x->module : "xcx", (unsigned long long)x->offset);
    if (x->access >= 0)
        crash_out(", %s address %#llx", x->access == 1 ? "writing" : x->access == 8 ? "executing" : "reading",
                  (unsigned long long)x->addr);
    crash_out("\n");
    const char *mod = x->module ? wasm_lib_mod(rip - x->offset) : NULL;
    if (mod) crash_out("  in the code of the mod %s\n", mod);
    if (x->cxx_type)
        crash_out("  C++ type %s%s%s\n", x->cxx_type, x->cxx_what ? ", what(): " : "", x->cxx_what ? x->cxx_what : "");
    uint64_t f = x->module ? 0 : lifted_function(rip);
    if (f) crash_out("  in lifted function f_%llx = %s\n", (unsigned long long)f, ldr_describe(f, d, sizeof d));
    crash_guest();
    if (x->nframes) crash_out("host stack:\n");
    for (int i = 0; i < x->nframes; i++) crash_host_frame(i, x->frames[i], x->frame_module[i], x->frame_offset[i]);
    if (x->frames_left_out) crash_out("  (%d frames in other modules left out)\n", x->frames_left_out);
    crash_end(71);
}

_Noreturn void rt_crash_fatal(const char *msg) {
    if (!crash_claim()) plat_exit(70);
    crash_begin("crash", NULL);
    crash_out("FATAL: %s\n", msg);
    crash_guest();
    uintptr_t frames[32];
    int n = plat_backtrace(frames, 32, 2);   // past rt_crash_fatal and its caller, rt_fatal
    if (n) crash_out("host stack:\n");
    crash_host_frames(frames, n);
    crash_end(70);
}

// ---- the run marker: a run that ends without a report or a clean exit leaves it behind
// logs\running, beside crash.txt, written at the start of a game run: its process id and start time, and "freeze" or
// "freeze recovered" once the run wrote a freeze report, or "start stopped" (rt_start_stopped). Every exit the game makes itself goes through plat_exit, which
// removes it (the guest's ExitProcess, closing the window, the end of a --seconds run, our own crash report), and so do
// the ends the OS makes on purpose (plat_exit_hook: Ctrl+C, the console closed, log-off, SIGHUP). What leaves it behind
// is an end nothing in the process saw: a fail-fast (heap corruption 0xc0000374, a failed security check 0xc0000409: no
// exception handler runs), another program ending the game (a launcher's Stop, Task Manager), or Windows closing a
// window that stopped responding. The next start reports it when the OS recorded that end or the run was still frozen, and
// otherwise only logs it: an end by another program is on purpose, not a crash (run_marker_check).
static int64_t g_run_start;
static int g_second_copy;   // another copy ran in this folder when this one started (run_marker_check)
int rt_second_copy(void) { return g_second_copy; }
static int64_t g_hung_before;   // run_marker_check
int64_t rt_hung_before(void) { return g_hung_before; }
int64_t rt_run_start(void) { return g_marker_path[0] ? g_run_start : 0; }
static volatile int32_t g_exiting;   // the marker is gone for good: a report written meanwhile must not bring it back

static char g_marker_aside[sizeof g_marker_path + 8];
static volatile int32_t g_marker_frozen;   // the state last written says that no frame comes

static void run_marker_clear(void) {
    __atomic_store_n(&g_exiting, 1, __ATOMIC_SEQ_CST);
    if (g_marker_path[0]) run_marker_leave(g_marker_path, g_marker_aside, __atomic_load_n(&g_marker_frozen, __ATOMIC_SEQ_CST));
}

// What every exit runs (plat_exit_hook). The room first: its other members are told at once.
static void exit_hook(void) {
    coop_addon_exit();
    run_marker_clear();
    wasm_make_stop();
}

// state: "", "start stopped", "freeze" or "freeze recovered". Written whole or not at all (a hard reset right after must not leave a
// cut file); if the process began to exit meanwhile, the marker goes again.
static void run_marker_write(const char *state) {
    __atomic_store_n(&g_marker_frozen, !strcmp(state, "freeze") || !strcmp(state, "start stopped"), __ATOMIC_SEQ_CST);
    if (!g_marker_path[0] || __atomic_load_n(&g_exiting, __ATOMIC_SEQ_CST)) return;
    char text[96];
    int n = snprintf(text, sizeof text, "pid %u\nstart %lld\n%s%s", plat_process_id(), (long long)g_run_start, state,
                     *state ? "\n" : "");
    plat_file_write_atomic(g_marker_path, text, (size_t)n);
    if (__atomic_load_n(&g_exiting, __ATOMIC_SEQ_CST)) plat_file_delete(g_marker_path);
}

// What the OS recorded about the run before (plat_crash_records), one line per record, kept until run_marker_check
// knows whether there is a report to write.
static char g_records[4096];
static size_t g_records_len;

static void report_record(const char *text, void *ctx) {
    (void)ctx;
    int n = snprintf(g_records + g_records_len, sizeof g_records - g_records_len, "%s\n", text);
    if (n > 0) g_records_len += (size_t)n < sizeof g_records - g_records_len ? (size_t)n : sizeof g_records - g_records_len - 1;
}

// Whether the log at path is the run of process pid: each run's log names its process early on ("run marker: pid N",
// run_marker_check). A log another program's run left (tools/run_game.py writes its own) or no log at all: 0.
static int log_names_pid(PlatFile *f, int64_t len, unsigned pid) {
    static char head[64 << 10];
    int64_t got = len > 0 ? plat_file_pread(f, head, (uint32_t)(len < (int64_t)sizeof head - 1 ? len : (int64_t)sizeof head - 1), 0) : 0;
    if (got <= 0) return 0;
    head[got] = 0;
    char key[40];
    int k = snprintf(key, sizeof key, "run marker: pid %u", pid);
    for (const char *p = head; (p = strstr(p, key)); p += k)
        if (p[k] < '0' || p[k] > '9') return 1;
    return 0;
}

// A marker from the run before: crash.txt of kind "ended without a report" with what the OS recorded about that process
// (plat_crash_records) and the last lines of its log (xcx.1.log, which log_open just made of it). Then this run's marker.
static void run_marker_check(void) {
    const char *crash = rt_crash_report_path();
    if (!crash) return;
    snprintf(g_marker_path, sizeof g_marker_path, "%s", crash);
    char *cut = plat_last_sep(g_marker_path);
    if (!cut) {
        g_marker_path[0] = 0;
        return;
    }
    snprintf(cut + 1, sizeof g_marker_path - (size_t)(cut + 1 - g_marker_path), "running");   // in place of crash.txt
    g_run_start = (int64_t)(plat_unix_time_ns() / 1000000000ull);
    run_marker_aside(g_marker_path, g_marker_aside, sizeof g_marker_aside);
    g_hung_before = run_marker_take_aside(g_marker_aside);
    if (g_hung_before) rt_log("crash: the run before this one was closed while it showed no frame");
    uint64_t size = 0;
    char *old = (char *)plat_file_read(g_marker_path, &size);   // NULL for an empty one, which is a leftover too
    if ((old || plat_file_exists(g_marker_path)) && report_claim()) {
        const RunMarker mark = run_marker_read(old);
        const unsigned pid = mark.pid;
        const long long start = mark.start;
        // that process still runs: a second copy started in this folder, and the first one's run goes on. A process id
        // is soon reused, so the process found must also have started when the marker says (a few seconds before it)
        int64_t began = pid && pid != plat_process_id() ? plat_process_start_time(pid) : -1;
        if (began >= 0 && start && began <= start + 2 && began >= start - 120) {
            rt_log("crash: the game in this folder is running already (process %u); its run marker stays", pid);
            report_release();
            free(old);
            g_second_copy = 1;
            g_marker_path[0] = 0;   // this copy neither writes nor removes the other's marker
            return;
        }
        // A report only with a sign of a crash (run_marker.h). Without one, another program ended the game on purpose:
        // only a log line, since a report would read every such stop as a crash.
        g_records_len = 0;
        g_records[0] = 0;
        int n = pid && start ? plat_crash_records(pid, start - 5, g_run_start, report_record, NULL) : -2;
        // a start that hung makes the next one ask (mod_boot.h); events 1000 and 1002 as plat_crash_records names them
        if (run_marker_hung(&mark, strstr(g_records, "(event 1000)") != NULL, strstr(g_records, "(event 1002)") != NULL))
            g_hung_before = start;
        if (!run_marker_crashed(&mark, n)) {
#ifdef _WIN32
            const char *why = n == -2 ? "its run marker held no process id"
                            : n < 0   ? "the Application event log could not be read"
                                      : "the Application event log holds nothing about it";
#else
            const char *why = n == -2 ? "its run marker held no process id" : "this platform keeps no record of it";
#endif
            rt_log("crash: the run before this one (process %u) ended without a report or a normal exit, and %s: taken "
                   "as ended by another program (a launcher's Stop, Task Manager), so no crash.txt%s", pid, why,
                   mark.stopped ? "; it had shown no frame for too long" : mark.recovered ? "; it had frozen before and recovered from that" : "");
            report_release();
            free(old);
            rt_log("run marker: pid %u", plat_process_id());
            run_marker_write("");
            return;
        }
        char prev_log[sizeof g_log_path + 16] = "";
        if (rt_log_path()) {
            snprintf(prev_log, sizeof prev_log, "%s", rt_log_path());
            char *c = plat_last_sep(prev_log);
            if (c) snprintf(c + 1, sizeof prev_log - (size_t)(c + 1 - prev_log), "xcx.1.log");
            else prev_log[0] = 0;
        }
        PlatFile *f = prev_log[0] ? plat_file_open(prev_log) : NULL;
        int64_t len = f ? plat_file_size(prev_log) : -1;
        int own_log = f && pid && log_names_pid(f, len, pid);
        crash_begin("ended without a report", own_log ? "xcx.1.log (the run before this one)" : "not kept");
        struct tm t = {0};
        char when[40] = "an unknown time";
        if (start && plat_localtime(start, &t))
            snprintf(when, sizeof when, "%04d-%02d-%02d %02d:%02d:%02d local time", t.tm_year + 1900, t.tm_mon + 1,
                     t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
        crash_out("ENDED WITHOUT A REPORT: the run before this one (process %u, started %s) ended without a crash report "
                  "and without a normal exit.\n", pid, when);
        crash_line("That happens when Windows ends the game at once (a fail-fast, such as heap corruption 0xc0000374 or a "
                   "failed security check 0xc0000409, which no crash handler sees), or when Windows closes a window that "
                   "stopped responding. A frozen game ended from Task Manager gets this report too.\n");
        if (mark.recovered) crash_line("That run wrote a freeze report earlier and recovered from it: crash.1.txt.\n");
        else if (mark.froze) crash_line("That run wrote a freeze report and was still frozen when it ended: crash.1.txt.\n");
        crash_out("What the system recorded about that process:\n");
        for (char *r = g_records, *e; *r && (e = strchr(r, '\n')); r = e + 1) crash_out("  %.*s\n", (int)(e - r), r);
        if (n == -2) crash_out("  not looked up: the run marker held no process id (an empty or damaged file)\n");
#ifdef _WIN32
        else if (n < 0) crash_out("  the Application event log could not be read\n");
        else if (!n)
            crash_out("  nothing in the Application event log (an end by another program; Windows Error Reporting may "
                      "also add its records a few seconds after the end)\n");
#else
        else if (n <= 0) crash_out("  nothing: this platform keeps no record of it that the game can read\n");
#endif
        if (own_log && len > 0) {
            static char buf[LOG_TAIL];
            uint64_t from = (uint64_t)len > LOG_TAIL ? (uint64_t)len - LOG_TAIL : 0;
            int64_t got = plat_file_pread(f, buf, (uint32_t)((uint64_t)len - from), from);
            if (got > 0) {
                size_t at = tail_start(buf, (size_t)got, from > 0);
                crash_line("\nThe last lines of that run's log (xcx.1.log):\n");
                crash_file_only(buf + at, (size_t)got - at);
            }
        } else {
            crash_line(!pid ? "\nThat run's log is not known (the run marker held no process id).\n"
                       : f  ? "\nThat run's log was not kept: xcx.1.log is another run's (a tool's run writes its own log).\n"
                            : "\nThat run's log was not kept: there is no xcx.1.log.\n");
        }
        if (f) plat_file_close(f);
        if (crash_writer()) {   // not when a crash took crash.txt over meanwhile
            plat_append_close(g_crash_file);
            g_crash_file = NULL;
        }
        rt_log("crash: the run before this one ended without a report; what is known is in %s", crash);
        report_release();
    }
    free(old);
    rt_log("run marker: pid %u", plat_process_id());   // names this run in its log, for the next start's check
    run_marker_write("");
}

void rt_start_stopped(int is) { run_marker_write(is ? "start stopped" : ""); }

// ---- the freeze report (boot.c freeze_watch): no frame for a while with the window visible and in focus. The game
// is left running; the report stays open for the line saying it recovered.
static PlatAppend *g_freeze_file;

static void crash_text(const char *s) { crash_out("%s", s); }

#define FREEZE_FRAMES 16
void rt_freeze_report(unsigned secs) {
    if (!report_claim()) return;
    crash_begin("freeze", NULL);
    crash_out("FREEZE: no frame presented for %u s while the window was visible and in focus. The game is left running; "
              "this report is written once per run.\n", secs);
    crash_out("guest threads:\n");
    kern_freeze_dump(crash_text);
    static uint32_t ids[PLAT_THREAD_REG];
    static char names[PLAT_THREAD_REG][32];
    int unlisted = 0, n = plat_thread_list(ids, names, PLAT_THREAD_REG, &unlisted);
    crash_out("host threads (%d):\n", n);
    for (int i = 0; i < n; i++) {
        uintptr_t frames[FREEZE_FRAMES];
        int self = ids[i] == plat_thread_id(), k = self ? 0 : plat_thread_stack(ids[i], frames, FREEZE_FRAMES);
        crash_out(" %s (thread %u)%s\n", names[i][0] ? names[i] : "unnamed", ids[i],
                  self ? ": this report's own" : k ? "" : ": stack not readable here");
        crash_host_frames(frames, k);
        if (k == FREEZE_FRAMES) crash_out("  (deeper frames not read)\n");
    }
    if (unlisted) crash_out(" (%d more threads not listed: the list holds %d)\n", unlisted, PLAT_THREAD_REG);
    crash_tail("\nThe last lines of the log before the report:\n");
    if (crash_writer()) g_freeze_file = g_crash_file;
    rt_log("freeze: no frame for %u s; a report is in %s (the game keeps running)", secs,
           rt_crash_report_path() ? rt_crash_report_path() : "the log");
    run_marker_write("freeze");
    report_release();
}

// The line added to the freeze report, when it is still this run's last one, and the run marker's state.
static void freeze_note(const char *line, const char *state) {
    if (!report_claim()) return;
    if (g_crash_file && g_crash_file == g_freeze_file) crash_file_only(line, strlen(line));
    run_marker_write(state);
    report_release();
}
// A freeze after one the game came back from: the report is written once per run, but the run is frozen again when it ends in it.
void rt_freeze_again(unsigned secs) {
    rt_log("freeze: no frame for %u s, again; the report is of the first time", secs);
    char line[96];
    snprintf(line, sizeof line, "\nFrozen again later: no frame for %u s.\n", secs);
    freeze_note(line, "freeze");
}
void rt_freeze_recovered(unsigned secs) {
    rt_log("freeze: frames presented again, recovered after %u s", secs);
    char line[96];
    snprintf(line, sizeof line, "\nRecovered after %u s: frames were presented again.\n", secs);
    freeze_note(line, "freeze recovered");
}

// ---- self-test: layout, dispatch table, host-function registry, without game files
static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("  FAIL: " __VA_ARGS__); putchar('\n'); } } while (0)

static double now_s(void) { return (double)plat_now_ns() / 1e9; }

static volatile int host_probe_hits;
static void host_probe(Cpu *c) { host_probe_hits++; c->x[0] = 42; }

// The level this build was compiled for (build_game.py --cpu).
static void check_cpu(void) {
    __builtin_cpu_init();
#ifdef __AVX2__
    int ok = __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma") && __builtin_cpu_supports("bmi2");
    const char *level = "x86-64-v3 (AVX2, FMA, BMI2)";
#else
    int ok = __builtin_cpu_supports("sse4.2") && __builtin_cpu_supports("popcnt");
    const char *level = "x86-64-v2 (SSE4.2, POPCNT)";
#endif
    printf("cpu: %s %s\n", level, ok ? "present" : "MISSING");
    CHECK(ok, "the lifted code is built for %s", level);
}

// Layout: ascending, no overlap, below 2^39, and inside the window mem_init reserved.
static void check_layout(void) {
    const RtLayoutEntry *lay = rt_layout;
    int n = rt_layout_count;
    printf("layout: %d modules\n", n);
    for (int i = 0; i < n; i++) {
        printf("  %-8s base %#llx  size %#10llx  end %#llx\n", lay[i].name, (unsigned long long)lay[i].base,
               (unsigned long long)lay[i].size, (unsigned long long)(lay[i].base + lay[i].size));
        CHECK(lay[i].size > 0, "%s has size 0", lay[i].name);
        CHECK(lay[i].base % 0x10000 == 0, "%s base is not 64 KiB aligned", lay[i].name);
        CHECK(lay[i].base + lay[i].size <= RT_KERNEL_BASE, "%s reaches into the kernel region", lay[i].name);
        if (i) {
            CHECK(lay[i].base > lay[i - 1].base, "%s base is not above %s", lay[i].name, lay[i - 1].name);
            CHECK(lay[i - 1].base + lay[i - 1].size <= lay[i].base, "%s overlaps %s", lay[i - 1].name, lay[i].name);
        }
        uint64_t end;
        int ours = plat_mem_state(lay[i].base, lay[i].base + 1, &end) == PLAT_MEM_RESERVED;
        CHECK(ours, "%s is not inside the reserved module window", lay[i].name);
    }
    const RtGuestLayout *g = mem_layout();
    printf("guest memory: aslr %#llx+%#llx stack %#llx heap %#llx alias %#llx+%#llx kernel %#llx host functions %#llx\n",
           (unsigned long long)g->aslr.base, (unsigned long long)g->aslr.size, (unsigned long long)g->stack.base,
           (unsigned long long)g->heap.base, (unsigned long long)g->alias.base, (unsigned long long)g->alias.size,
           (unsigned long long)g->kernel.base, (unsigned long long)g->hostfn.base);
    CHECK(g->alias.base + g->alias.size <= lay[0].base && g->heap.base + g->heap.size <= g->alias.base,
          "guest regions overlap");
}

// Every function start dispatches to its own function. The word after a start (unless that is a start too), a
// misaligned address and the word below the module dispatch to nothing.
static void check_modules(const RtModule *mods, int n) {
    uint64_t total = 0;
    for (int i = 0; i < n; i++) {
        const RtModule *m = &mods[i];
        const RtLayoutEntry *l = NULL;
        for (int k = 0; k < rt_layout_count; k++)
            if (!strcmp(rt_layout[k].name, m->name)) l = &rt_layout[k];
        CHECK(l && l->base == m->base && l->size == m->size, "%s: linked base/size differ from the layout", m->name);

        uint64_t bad = 0, bad_neg = 0;
        for (uint64_t k = 0; k < m->count; k++) {
            uint64_t a = m->addrs[k];
            if (rt_dispatch_lookup(a) != m->fns[k] && bad++ < 5)
                printf("  FAIL: %s_fn_addrs[%llu] %#llx does not dispatch to its function\n", m->name,
                       (unsigned long long)k, (unsigned long long)a);
            int next_is_start = k + 1 < m->count && m->addrs[k + 1] == a + 4;
            if ((!next_is_start && rt_dispatch_lookup(a + 4)) || rt_dispatch_lookup(a + 2)) bad_neg++;
        }
        if (rt_dispatch_lookup(m->base - 4)) bad_neg++;
        failures += bad > 0;
        CHECK(!bad_neg, "%s: %llu addresses that are not function starts dispatch to a function", m->name,
              (unsigned long long)bad_neg);
        uint64_t lo = m->count ? m->addrs[0] : 0, hi = m->count ? m->addrs[m->count - 1] : 0;
        printf("  %-8s %8llu functions, first %#llx, last %#llx: %s\n", m->name, (unsigned long long)m->count,
               (unsigned long long)lo, (unsigned long long)hi, bad || bad_neg ? "FAIL" : "ok");
        total += m->count;
    }
    printf("  total    %8llu functions\n", (unsigned long long)total);
}

static void bench(const RtModule *mods, int n) {
    uint64_t total = 0, sink = 0;
    double t0 = now_s();
    for (int i = 0; i < n; i++) {
        for (uint64_t k = 0; k < mods[i].count; k++) sink += (uintptr_t)rt_dispatch_lookup(mods[i].addrs[k]);
        total += mods[i].count;
    }
    double dt = now_s() - t0;
    __asm__ volatile("" ::"r"(sink));
    if (total) printf("lookup: %.1f ns per function start (address order)\n", dt * 1e9 / (double)total);
}

// Memory SVCs without modules: heap, physical memory in the alias region, a stack move, QueryMemory, GetInfo.
static void check_memory(void) {
    const RtGuestLayout *g = mem_layout();
    RtMemoryInfo q;
    uint64_t heap = 0, v = 0;
    int before = failures;
    CHECK(mem_set_heap_size(0x400000, &heap) == 0 && heap == g->heap.base, "SetHeapSize 4 MiB");
    memset((void *)(uintptr_t)heap, 0xAB, 0x400000);
    mem_query(heap + 0x1000, &q);
    CHECK(q.base == heap && q.size == 0x400000 && q.state == 5 && q.perm == 3, "QueryMemory on the heap");
    CHECK(mem_set_heap_size(0x300000, &heap) != 0, "SetHeapSize accepts a size that is not a 2 MiB multiple");

    uint64_t a = g->alias.base + 0x100000;
    CHECK(mem_map_physical(a, 0x10000) == 0, "MapPhysicalMemory");
    ST64(a + 0x8000, 0x1234);
    CHECK(mem_map_physical(a - 0x4000, 0x20000) == 0 && LD64(a + 0x8000) == 0x1234,
          "MapPhysicalMemory over a mapped range lost its contents");
    mem_query(a, &q);
    CHECK(q.base == a - 0x4000 && q.size == 0x20000 && q.state == 5, "QueryMemory on mapped alias pages");
    mem_info(7, &v);
    CHECK(v == 0x400000 + 0x20000, "GetInfo 7 (used memory) %#llx", (unsigned long long)v);

    uint64_t stack = g->stack.base + 0x100000;
    ST64(a + 8, 0x99);
    CHECK(mem_map(stack, a, 0x4000) == 0 && LD64(stack + 8) == 0x99, "MapMemory alias -> stack did not copy");
    ST64(stack + 0x10, 0x5678);
    mem_query(stack, &q);
    CHECK(q.base == stack && q.size == 0x4000 && q.state == 0xB, "QueryMemory on a moved stack");
    mem_query(a, &q);
    CHECK(q.base == a && q.state == 5 && q.perm == 0, "QueryMemory on a moved stack's source");
    CHECK(mem_unmap_physical(a, 0x4000) != 0, "UnmapPhysicalMemory under a moved stack");
    CHECK(mem_unmap(stack, a, 0x4000) == 0 && LD64(a + 0x10) == 0x5678, "UnmapMemory did not copy the stack back");

    CHECK(mem_unmap_physical(a - 0x4000, 0x20000) == 0, "UnmapPhysicalMemory");
    const char *grace = cfg_get("XCX_PHYS_GRACE_MS");   // memory.c alias_map: a late read sees the old contents
    if (!grace || atoi(grace) > 0)
        CHECK(LD64(a + 0x10) == 0x5678, "unmapped physical memory is not readable in its grace period");
    mem_query(a, &q);
    CHECK(q.state == 0 && q.base == g->alias.base && q.size == g->alias.size, "QueryMemory on the free alias region");
    CHECK(mem_map_physical(a, 0x1000) == 0 && LD64(a + 0x10) == 0 && mem_unmap_physical(a, 0x1000) == 0,
          "remapped physical memory is not zeroed");
    CHECK(mem_map_physical(a, (g->pool & ~0xfffull) + 0x100000ull) == 0x10801,
          "MapPhysicalMemory beyond the pool is not LimitReached");
    mem_query(RT_HOSTFN_BASE + 0x40, &q);
    CHECK(q.state == 0x10 && q.base == RT_HOSTFN_BASE, "QueryMemory on the host-function window");
    mem_query(g->alias.base + g->alias.size + 0x1000, &q);
    CHECK(q.state == 3 && q.base == g->alias.base + g->alias.size, "QueryMemory on host memory");
    CHECK(mem_set_heap_size(0, &heap) == 0, "SetHeapSize 0");
    printf("memory: heap, physical memory, stack move, QueryMemory, GetInfo: %s\n", failures > before ? "FAIL" : "ok");
}

static int selftest(void) {
    static RtModule mods[MAX_MODULES];
    int n = rt_linked_modules(mods, MAX_MODULES);

    check_cpu();
    check_layout();
    uint64_t probe = hostfn_register("<selftest probe>", host_probe);

    double t0 = now_s();
    hostfn_seal();
    double dt = now_s() - t0;
    RtDispatchStats s = rt_dispatch_stats();
    printf("dispatch: %d modules linked, table covers %#llx-%#llx: %llu slots, %.1f MiB reserved, built in %.0f ms\n",
           n, (unsigned long long)s.lo, (unsigned long long)s.hi, (unsigned long long)s.slots,
           (double)s.table_bytes / (1 << 20), dt * 1e3);
    check_modules(mods, n);
    CHECK(s.functions > 0, "no functions linked");
    Cpu *c = plat_aligned_alloc(sizeof(Cpu), 64);
    memset(c, 0, sizeof *c);
    rt_fpcr_threshold(c);
    uint64_t r = rt_call(c, probe, 1, (uint64_t)7);
    CHECK(rt_dispatch_lookup(probe) && r == 42 && host_probe_hits == 1 && c->x[30] == 0,
          "a registered host function does not dispatch through rt_call");
    CHECK(!rt_dispatch_lookup(probe + 16), "an unregistered host-function address dispatches");
    CHECK(rt_dispatch_lookup(RT_RET_HOST), "the rt_call return sentinel is not registered");
    plat_aligned_free(c);
    bench(mods, n);

    void *k1 = mem_kernel_alloc(0x200, 16), *k2 = mem_kernel_alloc(0x2000, 0x1000);
    CHECK((uintptr_t)k1 - RT_KERNEL_BASE < RT_KERNEL_SIZE && !((uintptr_t)k2 & 0xFFF) && k1 != k2,
          "kernel-region allocation");
    mem_kernel_free(k1, 0x200);
    CHECK(mem_kernel_alloc(0x200, 16) == k1, "a freed kernel-region block is not reused");
    check_memory();

    float used, total, proc;
    plat_mem_info(&used, &total, &proc);
    if (proc >= 0) printf("process: working set %.0f MiB\n", proc);
    printf("selftest: %s (%d failures)\n", failures ? "FAILED" : "passed", failures);
    return failures ? 1 : 0;
}

static int probe_mask(void) {
    char in[PLAT_PATH_MAX], names[1024];
    if (!plat_getenv("XCX_PROBE_MASK_IN", in, sizeof in)) {
        fprintf(stderr, "probe-mask: set XCX_PROBE_MASK_IN to the file to mask\n");
        return 2;
    }
    uint64_t n = 0;
    uint8_t *text = plat_file_read(in, &n);
    PiiMask *m = bug_report_masker();
    if (!text || !m) {
        fprintf(stderr, "probe-mask: cannot read %s\n", in);
        return 2;
    }
    if (plat_getenv("XCX_PROBE_MASK_NAMES", names, sizeof names))
        for (char *p = strtok(names, ","); p; p = strtok(NULL, ",")) pii_mask_name(m, p);
    size_t k = 0;
    uint8_t *out = pii_mask_text(m, text, (size_t)n, &k);
    if (out) fwrite(out, 1, k, stdout);
    free(out);
    free(text);
    pii_mask_free(m);
    return out ? 0 : 1;
}

static const char USAGE[] =
    "usage: %s [options] [mode]\n"
    "\n"
    "options:\n"
    "  --set KEY=VALUE   a setting of xcx.ini (xcx.ini.example lists them; any case, XCX_ optional) for this run, with\n"
    "                    the priority of the environment variable XCX_KEY: it wins over xcx.ini. Repeatable.\n"
    "  --fullscreen      --set FULLSCREEN=1\n"
    "  --windowed        --set FULLSCREEN=0\n"
    "  --no-mods         this one start without any mod; the mods, their settings and the saves stay as they are\n"
    "  --exefs DIR, --romfs DIR, --profile DIR\n"
    "                    the game's ExeFS, RomFS and save folders (default: exefs/, romfs/, profile/ beside the exe)\n"
    "  --mod-catalog     open the mod catalog on Collections once, at the title screen\n"
    "  --help            this text\n"
    "\n"
    "modes (none: play the game):\n"
    "  --seconds S [--shot PNG]   play until S seconds of game time, then exit (optionally saving that frame)\n"
    "  --boot                     run the game to the first NVN call\n"
    "  --selftest | --probe-loader | --probe-cfg | --probe-cheats | --probe-kernel | --probe-ipc | --probe-services |\n"
    "  --probe-fs | --probe-gfx-abi | --probe-nvn | --probe-nvn-tex | --probe-window | --probe-shader | --probe-vkmem |\n"
    "  --probe-vkexec | --probe-vkdevice | --probe-movie | --probe-mask | --probe-playtime | --probe-discord |\n"
    "  --prepare-shaders |\n"
    "  --warm-shaders             checks and set-up steps (runtime/main.c)\n"
    "  --check-mods               as a start does with the mods (built-in mods put in place, numbers handed out to the\n"
    "                             profile), check every mod that is on and is all or nothing, names its game versions or\n"
    "                             has a .wasm against this game's files; exit 1 when one would not be applied, 2 when one can't be\n"
    "                             told yet\n"
    "  --check-mod FOLDER         look for mistakes in one mod's folder, for its author: a line for each one found, with its\n"
    "                             place in the file. Has to come first, and needs no game files; exit 1 when there is an\n"
    "                             error, 2 when the folder holds no mod\n";

static int usage(const char *argv0) {
    fprintf(stderr, USAGE, argv0);
    return 2;
}

// Paths for a moved or copied folder (a Setup install moved to another drive, tools/package_build.py). Per path:
// XCX_EXEFS, XCX_ROMFS, XCX_PROFILE_DIR (environment or xcx.ini), else the folder next to xcx.exe (exefs, romfs,
// profile) if it exists, else the path baked in at build time. A relative value is relative to xcx.exe's folder. The
// Setup puts profile/ next to xcx.exe, so its saves follow the folder wherever it goes. A build copied to another
// machine can name a drive that machine lacks: a profile folder that cannot be made at the baked path goes next to
// xcx.exe instead.
static char pp_exefs[PLAT_PATH_MAX * 2], pp_romfs[PLAT_PATH_MAX * 2], pp_profile[PLAT_PATH_MAX * 2];

static const char *portable_path(const char *dir, const char *var, const char *sub, const char *must, char *out, size_t cap,
                                 const char *fallback) {
    const char *e = cfg_get(var);
    if (e && *e) {
        int abs_path = e[0] == '\\' || e[0] == '/' || e[1] == ':';
        if (abs_path) snprintf(out, cap, "%s", e);
        else snprintf(out, cap, "%s/%s", dir, e);
        return out;
    }
    char probe[PLAT_PATH_MAX * 3];
    snprintf(out, cap, "%s/%s", dir, sub);
    if (!must) return plat_dir_exists(out) ? out : fallback;   // the folder itself (profile: may still be empty)
    snprintf(probe, sizeof probe, "%s/%s", out, must);
    return plat_file_exists(probe) ? out : fallback;
}

static void portable_paths(RtConfig *c) {
    char exe[PLAT_PATH_MAX * 2];
    int n = plat_exe_path(exe, sizeof exe);
    char *cut = n && n < sizeof exe ? plat_last_sep(exe) : NULL;
    if (!cut) return;
    *cut = 0;
    c->exefs = portable_path(exe, "XCX_EXEFS", "exefs", "main.npdm", pp_exefs, sizeof pp_exefs, c->exefs);
    c->romfs = portable_path(exe, "XCX_ROMFS", "romfs", "romfs.bin", pp_romfs, sizeof pp_romfs, c->romfs);
    c->profile = portable_path(exe, "XCX_PROFILE_DIR", "profile", NULL, pp_profile, sizeof pp_profile, c->profile);
}

// After the command line: a path given there or in XCX_PROFILE_DIR is the player's own and stays as it is.
// The folder in use goes to the log, so a report of missing saves shows where the game looked (issue #247).
static void profile_fallback(RtConfig *c) {
    if (c->profile == rt_default_profile && *pp_profile) {
        plat_file_mkdir_p(c->profile);
        if (!plat_dir_exists(c->profile)) {
            rt_log("cfg: cannot use the profile folder %s: using %s", c->profile, pp_profile);
            c->profile = pp_profile;
        }
    }
    rt_log("cfg: profile folder %s", c->profile);
}

// rt_restart_game: the copy started for a restart waits up to this long for the game it replaces to close.
#define RESTART_WAIT_MS 120000

void gfx_window_request_close(void);   // ui/menu.h (C++)

// Set once a restart has started a copy: a second press while the window closes (which takes a while: the save
// flush, the pipeline cache) would start a second copy waiting on the same process, and two games on one save.
static atomic_int restart_started;

int rt_restart_started(void) { return atomic_load(&restart_started); }

int rt_restart_claim(void) {
    int expect = 0;
    return atomic_compare_exchange_strong(&restart_started, &expect, 1);
}

void rt_restart_release(void) { atomic_store(&restart_started, 0); }

static int restart_game(const char *split, const char *at) {
    int expect = 0;
    if (!atomic_compare_exchange_strong(&restart_started, &expect, 1)) return 1;   // under way already
    char after[48], couch[64], where[64];
    snprintf(after, sizeof after, "XCX_RESTART_AFTER=%u", plat_process_id());
    snprintf(couch, sizeof couch, "XCX_COUCH_SPLIT=%s", split ? split : "");
    snprintf(where, sizeof where, "XCX_COUCH_AT=%s", at ? at : "");
    const char *const set[] = {after, split ? couch : NULL, where, NULL};
    // XCX_REEXEC counts this process's own address-space retries (memory.c): the copy starts its count afresh
    // a game that ran split (coop_couch_env) restarts as an ordinary one
    static const char *const drop[] = {"XCX_REEXEC", COUCH_ENV_NAMES, NULL};
    static const char *const drop_plain[] = {"XCX_REEXEC", NULL};
    // Linux adds nothing of set (plat_restart): the same process has nothing to wait for, and a game splits on Windows only
    int ok = plat_restart(set, coop_couch_split() ? drop : drop_plain);
    rt_log("restart: %s", ok == 3 ? "the game starts again in this process once the window has closed"
                          : ok == 2 ? "a new copy waits for this one to close (under this game's parent)"
                          : ok ? "a new copy waits for this one to close" : "the new copy could not be started");
    if (ok) gfx_window_request_close();
    else atomic_store(&restart_started, 0);   // nothing started: the button may be tried again
    return ok;
}

int rt_restart_game(void) { return restart_game(NULL, NULL); }
int rt_restart_split(const char *size, const char *at) { return restart_game(size, at); }

// How a mod's library went (wasm_make.h). One made just now lets its mod come in, maybe long after it was turned on.
static void mod_made(int now) {
    if (now) mod_safestart_came();
    rt_mods_look_again();
}

int main(int argc, char **argv) {
    // The archive reader (mod_archive.h): the game started this copy to open one archive. Before everything else: it
    // needs no guest memory, settings, log or window, and it must not wait for a game that restarts.
    if (argc == 2 && !strcmp(argv[1], MOD_ARCHIVE_ARG)) return mod_archive_serve();
    if (argc >= 2 && !strcmp(argv[1], MOD_CHECK_ARG)) return mod_check_run(argc == 3 ? argv[2] : NULL);   // mod_check.h: needs nothing below
    // A restart from the menu (rt_restart_game): wait for the game this replaces to close, before anything here
    // claims memory, files or the window.
    const char *after = getenv("XCX_RESTART_AFTER");
    if (after && *after) {
        uint32_t old = (uint32_t)strtoul(after, NULL, 10);
        plat_setenv("XCX_RESTART_AFTER", NULL);
        if (old && !plat_wait_process_exit(old, RESTART_WAIT_MS)) {
            fprintf(stderr, "restart: the game being restarted (process %u) did not close; not starting\n", old);
#ifdef _WIN32
            // said where the player sees it: this copy has no window yet, and nothing else would say why it didn't start
            MessageBoxW(NULL, L"The game being restarted did not close within two minutes, so the new copy did not "
                        L"start. Close the old window if it is still open, then start the game again.",
                        L"XCX Recomp: restart", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
#endif
            return 1;
        }
    }
    // Before mem_init, which reads xcx.ini: --set and its short forms become environment variables (cfg.c cfg_args)
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            printf(USAGE, argv[0]);
            return 0;
        }
    if (!cfg_args(&argc, argv)) return 2;
    coop_couch_env();   // the same way: what a game split with a second player needs
    mem_init();   // first: claim the guest address space before anything else can land there; reads xcx.ini
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
#ifdef _WIN32
    const char *watch = cfg_get("XCX_WATCH");
    if (watch && *watch) rt_watch_arm(watch);
#else
    const char *watch = cfg_get("XCX_WATCH");
    if (watch && *watch) rt_log("watch: the XCX_WATCH watchpoint is Windows only; %s not watched", watch);
#endif
    plat_crash_hook(crash_handler);
#ifdef _WIN32
    AddVectoredExceptionHandler(0, diag_handler);
#endif
    oe_clock_init();
    parse_trace();
    prof_start();
    // Timed guest waits (kernel.c block_inner) sleep in whole milliseconds; at the default 15.6 ms tick a 1 ms wait
    // costs a full tick. XCX_TIMER_1MS=0 keeps the default for comparison.
    if (cfg_bool("XCX_TIMER_1MS")) plat_timer_1ms();
    plat_power_full_speed();   // before the window exists: Windows would slow a hidden or background game
    cfg = (RtConfig){.exefs = rt_default_exefs, .romfs = rt_default_romfs, .profile = rt_default_profile,
                     .gpu = cfg_get("XCX_GPU")};
    portable_paths(&cfg);   // command-line paths below still win
    if (cfg.gpu && strcmp(cfg.gpu, "null") && strcmp(cfg.gpu, "vulkan")) {
        rt_logf("XCX_GPU must be null or vulkan, not '%s'\n", cfg.gpu);
        return 2;
    }
    const char *mode = NULL;
    int no_mods = 0;   // --no-mods: also for a launcher or an installer to pass (mod_boot.h)
    for (int i = 1; i < argc; i++) {
        const char **path = !strcmp(argv[i], "--exefs") ? &cfg.exefs : !strcmp(argv[i], "--romfs") ? &cfg.romfs
                          : !strcmp(argv[i], "--profile") ? &cfg.profile : NULL;
        if (path) {
            if (++i == argc) return usage(argv[0]);
            *path = argv[i];
        } else if (!strcmp(argv[i], "--seconds")) {
            char *end;
            if (++i == argc) return usage(argv[0]);
            double s = strtod(argv[i], &end);
            if (*end || !(s > 0) || s > 1e6) return usage(argv[0]);
            cfg.seconds = s;
        } else if (!strcmp(argv[i], "--shot")) {
            if (++i == argc) return usage(argv[0]);
            cfg.shot = argv[i];
        } else if (!strcmp(argv[i], "--mod-catalog")) {
            catalog_ask();   // the catalog opens on Collections once, at the title screen (mod_catalog_ask.h)
        } else if (!strcmp(argv[i], "--no-mods")) {
            no_mods = 1;
        } else if (!mode && !strncmp(argv[i], "--", 2)) {
            mode = argv[i];
        } else {
            return usage(argv[0]);
        }
    }
    if (cfg.shot && !cfg.seconds) return usage(argv[0]);
    if (cfg.seconds && mode) return usage(argv[0]);
    if (!mode) coop_couch_lock();
    log_open(!mode);
    plat_exit_hook(exit_hook);
    if (!mode) run_marker_check();   // after log_open: the logs have moved, xcx.1.log is the run before
    test_hooks_init();   // after the settings and the log: whether any test key is set (test_hooks.h)
    if (TEST_HOOKS_ON() && test_key_set("XCX_TEST_CREATOR_LAYOUT")) creator_layout_want(1);   // docs/creator-layout.md
    mod_safestart_waits(wasm_make_waits);
    wasm_make_init(!mode, mode ? NULL : mod_made);   // makes mods with a .wasm ready for this PC; before anything looks at the mods
    creator_modify_init();   // the creator's Modify row needs the 8-row list while the hairstyles mod is on
    if (!mode) {
        profile_fallback(&cfg);
        cfg.boot = cfg.seconds > 0;   // --seconds starts the game like --boot, with its checkpoints
        // after run_marker_check, before anything reads the mods: whether this start has any, and the safe start (mod_boot.h)
        mod_boot_begin(no_mods, cfg.seconds > 0 || cfg.shot);
        mod_data_pages_install();   // before the Lua mods: their register asks whether a mod.json has the page
        upd_init();   // the update check's state file (update_check.c); the check itself waits for the title screen
        // A driven start (--seconds, an input script, a test key) is not play: it shows play time but adds nothing, and
        // neither shows nor records What's new, so the player still gets it at their own first start.
        const char *input_script = cfg_get("XCX_INPUT_SCRIPT");
        cfg.scripted = cfg.seconds > 0 || TEST_HOOKS_ON() || (input_script && *input_script);
        playtime_init();   // playtime.c: read the total for the Game tab now, then count for as long as the game plays
        if (!coop_couch_guest())   // the first game shows it
            upd_whats_new_init(cfg.scripted);
        discord_init();   // discord_rpc.c: the presence thread (idle while XCX_DISCORD_RPC is off)
        if (cfg_bool("XCX_MOD_AUTHOR_MODE")) rt_mods_author((unsigned)plat_now_ns() | 1u);   // its seed: in the log
        mod_wasm_init();   // mods whose script is a .wasm
        if (!cfg.shot && !cfg.seconds) rt_mods_start();
        mod_auto_update_start(cfg.seconds > 0 || cfg.shot);
        rt_start_at(START_BOOT);
        coop_couch_init();
        coop_addon_init();   // after the mods (an add-on a mod registered keeps the place), before the Online mode applies
        rt_boot();
        coop_addon_close();   // a guest that returns; every other end of the run leaves in exit_hook
        rt_mods_shutdown();
        run_marker_clear();
        return 0;
    }
    if (!strcmp(mode, "--selftest")) return selftest();
    if (!strcmp(mode, "--probe-loader")) return probe_loader();
    if (!strcmp(mode, "--probe-cfg")) return probe_cfg();
    if (!strcmp(mode, "--probe-cheats")) return probe_cheats();
    if (!strcmp(mode, "--probe-kernel")) return probe_kernel();
    if (!strcmp(mode, "--probe-ipc")) return probe_ipc();
    if (!strcmp(mode, "--probe-services")) return probe_services();
    if (!strcmp(mode, "--probe-fs")) return probe_fs();
    if (!strcmp(mode, "--probe-gfx-abi")) return probe_gfx_abi();
    if (!strcmp(mode, "--probe-nvn")) return probe_nvn();
    if (!strcmp(mode, "--probe-nvn-tex")) return probe_nvn_tex();
    if (!strcmp(mode, "--probe-window")) return probe_window();
    if (!strcmp(mode, "--probe-shader")) return probe_shader();
    if (!strcmp(mode, "--probe-vkmem")) return probe_vkmem();
    if (!strcmp(mode, "--probe-vkexec")) return probe_vkexec();
    if (!strcmp(mode, "--probe-vkdevice")) return probe_vkdevice();
    if (!strcmp(mode, "--probe-movie")) return probe_movie();
    if (!strcmp(mode, "--probe-mask")) return probe_mask();
    if (!strcmp(mode, "--probe-discord")) return probe_discord();
    if (!strcmp(mode, "--probe-playtime")) return probe_playtime();
    if (!strcmp(mode, "--prepare-shaders")) return vk_pipeline_prepare_shaders();
    if (!strcmp(mode, "--warm-shaders")) return vk_pipeline_warm_shaders();
    if (!strcmp(mode, "--check-mods")) {   // as a start: its numbers come from the profile the game uses
        profile_fallback(&cfg);
        mod_data_pages_install();   // a mod's variants and "@setting:" table values read its settings page
        return mod_whole_check_all();
    }
    if (!strcmp(mode, "--boot")) {
        cfg.boot = 1;
        mod_data_pages_install();   // as a start: mod.json pages, which variants and "@setting:" cells read
        rt_boot();
        return 0;
    }
    return usage(argv[0]);
}
