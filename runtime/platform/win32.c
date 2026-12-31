#include "../mods.h"
// Windows implementation of platform.h: CreateThread, QueryPerformanceCounter, high-resolution waitable timers,
// SRW locks and condition variables.
#include <fcntl.h>
#include <io.h>
#include <signal.h>
#include <stdio.h>
#include <windows.h>
#include <intrin.h>
#include <bcrypt.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#include <shellapi.h>
#include <timeapi.h>
#include <tlhelp32.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <ctype.h>
#include <wctype.h>

#include "platform.h"

_Static_assert(sizeof(PlatMutex) == sizeof(SRWLOCK), "PlatMutex holds an SRWLOCK");
_Static_assert(sizeof(PlatCond) == sizeof(CONDITION_VARIABLE), "PlatCond holds a CONDITION_VARIABLE");

// ---- threads

struct PlatThread {
    HANDLE h;
    PlatThreadFn fn;
    void *arg;
    char name[32];
};

// The running threads plat_thread_new* started (plat_thread_list): a slot is taken by its id, given back when the thread
// ends. The slot is given back from a fiber-local value's callback, which Windows runs at every thread end: a return
// from thread_main, and an ExitThread from deep inside the thread's function as well, which never returns here.
static struct { volatile LONG id; char name[32]; } thread_reg[PLAT_THREAD_REG];
static volatile LONG thread_reg_missed;   // running threads that found every slot taken
static DWORD thread_reg_fls = FLS_OUT_OF_INDEXES;

#define REG_MISSED ((void *)(intptr_t)-1)   // the thread's fiber-local value when it found no slot; else slot + 1

static void WINAPI thread_reg_release(void *v) {
    if (v == REG_MISSED) InterlockedDecrement(&thread_reg_missed);
    else if (v) InterlockedExchange(&thread_reg[(intptr_t)v - 1].id, 0);
}

__attribute__((constructor)) static void thread_reg_init(void) { thread_reg_fls = FlsAlloc(thread_reg_release); }

static DWORD WINAPI thread_main(LPVOID p) {
    PlatThread *t = p;
    LONG id = (LONG)GetCurrentThreadId();
    int slot = -1;
    if (thread_reg_fls != FLS_OUT_OF_INDEXES) {   // no index: nothing would give a slot back, so none is taken
        for (int i = 0; i < PLAT_THREAD_REG && slot < 0; i++)
            if (!thread_reg[i].id && !InterlockedCompareExchange(&thread_reg[i].id, -1, 0)) slot = i;
        if (slot >= 0) {
            memcpy(thread_reg[slot].name, t->name, sizeof t->name);
            InterlockedExchange(&thread_reg[slot].id, id);
        } else {
            InterlockedIncrement(&thread_reg_missed);
        }
        FlsSetValue(thread_reg_fls, slot >= 0 ? (void *)(intptr_t)(slot + 1) : REG_MISSED);
    }
    t->fn(t->arg);
    return 0;   // the thread's end runs thread_reg_release
}

int plat_thread_list(uint32_t *ids, char (*names)[32], int max, int *unlisted) {
    if (unlisted) *unlisted = (int)thread_reg_missed;
    int n = 0;
    for (int i = 0; i < PLAT_THREAD_REG && n < max; i++) {
        LONG id = thread_reg[i].id;
        if (id <= 0) continue;
        ids[n] = (uint32_t)id;
        memcpy(names[n], thread_reg[i].name, 32);
        if (thread_reg[i].id != id) continue;   // ended and the slot retaken
        names[n][31] = 0;
        n++;
    }
    return n;
}

// The thread is suspended only to read its registers and copy its stack from Rsp up (at most STACK_COPY bytes, read
// with ReadProcessMemory, which fails instead of faulting). The unwind then runs on the copy after ResumeThread: the
// live stack may have moved on by then, and the unwinder reads memory without a guard. Rsp, and Rbp where it points
// into the copied range, are moved into the copy; a frame that needs a register outside the copy ends the walk. Nothing
// runs while the thread is suspended that could wait on a lock it holds (heap, loader, function tables).
#define STACK_COPY (128u << 10)
#define STACK_SLACK (64u << 10)   // zeros past the copy: a frame read past its end finds return address 0 and stops
static unsigned char stack_copy[STACK_COPY + STACK_SLACK];

typedef LONG(NTAPI *NtQueryInformationThreadFn)(HANDLE, int, PVOID, ULONG, PULONG);
typedef struct {   // THREAD_BASIC_INFORMATION (ThreadBasicInformation = 0)
    LONG exit_status;
    PVOID teb;
    PVOID client_id[2];
    ULONG_PTR affinity;
    LONG priority, base_priority;
} ThreadBasicInfo;

static int thread_stack_base(HANDLE h, uint64_t *base) {
    static NtQueryInformationThreadFn query;
    if (!query) query = (NtQueryInformationThreadFn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"),
                                                                           "NtQueryInformationThread");
    ThreadBasicInfo tbi;
    if (!query || query(h, 0, &tbi, sizeof tbi, NULL) < 0 || !tbi.teb) return 0;
    NT_TIB tib;   // the TEB starts with the NT_TIB: StackBase, StackLimit
    if (!plat_mem_read((uint64_t)(uintptr_t)tbi.teb, &tib, sizeof tib)) return 0;
    *base = (uint64_t)(uintptr_t)tib.StackBase;
    return 1;
}

int plat_thread_stack(uint32_t tid, uintptr_t *frames, int max) {
    if (tid == GetCurrentThreadId()) return 0;
    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
    if (!h) return 0;
    uint64_t top = 0;
    CONTEXT ctx = {.ContextFlags = CONTEXT_FULL};
    size_t len = 0;
    // a thread id ended and taken by a thread of another process: not ours to suspend
    int ok = GetProcessIdOfThread(h) == GetCurrentProcessId() && thread_stack_base(h, &top) &&
             SuspendThread(h) != (DWORD)-1;
    if (ok) {
        ok = GetThreadContext(h, &ctx) && ctx.Rsp && ctx.Rsp < top;
        if (ok) {
            len = top - ctx.Rsp < STACK_COPY ? (size_t)(top - ctx.Rsp) : STACK_COPY;
            len &= ~(size_t)7;
            ok = len && plat_mem_read(ctx.Rsp, stack_copy, len);
        }
        ResumeThread(h);
    }
    CloseHandle(h);
    if (!ok) return 0;
    memset(stack_copy + len, 0, sizeof stack_copy - len);
    uint64_t lo = ctx.Rsp, hi = ctx.Rsp + len, copy = (uint64_t)(uintptr_t)stack_copy, end = copy + len;
#define IN_STACK(v) ((v) >= lo && (v) < hi)
#define IN_COPY(v) ((v) >= copy && (v) < end)
    ctx.Rsp += copy - lo;
    ctx.Rbp = IN_STACK(ctx.Rbp) ? ctx.Rbp + (copy - lo) : 0;
    int n = 0;
    while (n < max && ctx.Rip && IN_COPY(ctx.Rsp)) {
        frames[n++] = (uintptr_t)ctx.Rip;
        DWORD64 base;
        PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(ctx.Rip, &base, NULL);
        if (!f) {   // a leaf function: the return address is on top of the stack
            ctx.Rip = *(DWORD64 *)(uintptr_t)ctx.Rsp;
            ctx.Rsp += 8;
            continue;
        }
        // UNWIND_INFO's byte 3, low nibble: the frame register (0 none, 5 Rbp); the unwind starts from it
        unsigned frame_reg = *(const unsigned char *)(uintptr_t)(base + f->UnwindData + 3) & 15;
        if (frame_reg && (frame_reg != 5 || !IN_COPY(ctx.Rbp))) break;
        void *hd;
        DWORD64 est, sp = ctx.Rsp;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, ctx.Rip, f, &ctx, &hd, &est, NULL);
        if (ctx.Rsp <= sp) break;   // no progress: a broken chain
        if (IN_STACK(ctx.Rbp)) ctx.Rbp += copy - lo;   // restored from a stack slot: the thread's own address
    }
#undef IN_STACK
#undef IN_COPY
    return n;
}

PlatThread *plat_thread_new(PlatThreadFn fn, void *arg, const char *name) {
    return plat_thread_new_ex(fn, arg, name, 0);
}

PlatThread *plat_thread_new_ex(PlatThreadFn fn, void *arg, const char *name, size_t stack) {
    PlatThread *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->fn = fn;
    t->arg = arg;
    t->h = CreateThread(NULL, !stack ? PLAT_STACK_DEFAULT : stack < PLAT_STACK_MIN ? PLAT_STACK_MIN : stack, thread_main, t,
                        CREATE_SUSPENDED | STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (!t->h) { free(t); return NULL; }
    if (name) {
        snprintf(t->name, sizeof t->name, "%s", name);
        wchar_t w[64];
        if (MultiByteToWideChar(CP_UTF8, 0, name, -1, w, 64)) SetThreadDescription(t->h, w);
    }
    ResumeThread(t->h);
    return t;
}

// ExitThread runs the DLL thread-detach and TLS callbacks (the UCRT frees its per-thread data there); the system frees
// the stack.
void plat_thread_exit(void) { ExitThread(0); }

void plat_thread_join(PlatThread *t) {
    WaitForSingleObject(t->h, INFINITE);
    CloseHandle(t->h);
    free(t);
}

int plat_thread_join_ns(PlatThread *t, uint64_t ns) {
    uint64_t ms = (ns + 999999) / 1000000;
    if (WaitForSingleObject(t->h, ms >= INFINITE ? INFINITE - 1 : (DWORD)ms) != WAIT_OBJECT_0) return 0;
    CloseHandle(t->h);
    free(t);
    return 1;
}

// The thread keeps using t->fn and t->arg, so the struct stays allocated (a few bytes per detached thread).
void plat_thread_detach(PlatThread *t) {
    CloseHandle(t->h);
    t->h = NULL;
}

int plat_cpu_cores(uint64_t *all, uint64_t *first) {
    DWORD_PTR proc, sys;
    *all = *first = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys)) return 0;
    *all = proc;
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, NULL, &len);
    SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *buf = len ? malloc(len) : NULL;
    int cores = 0;
    if (buf && GetLogicalProcessorInformationEx(RelationProcessorCore, buf, &len))
        for (DWORD off = 0; off < len;) {
            SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *e = (void *)((char *)buf + off);
            KAFFINITY m = e->Processor.GroupMask[0].Mask & proc;
            if (e->Processor.GroupMask[0].Group == 0 && m) *first |= m & -m, cores++;   // the lowest of the core's
            off += e->Size;
        }
    free(buf);
    return cores;
}

int plat_process_affinity(uint64_t mask) { return SetProcessAffinityMask(GetCurrentProcess(), (DWORD_PTR)mask) != 0; }

uint64_t plat_thread_cpu_ns(uint32_t tid) {
    HANDLE th = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, tid);
    FILETIME a, b, k, u;
    uint64_t ns = 0;
    if (th && GetThreadTimes(th, &a, &b, &k, &u))
        ns = (((uint64_t)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((uint64_t)u.dwHighDateTime << 32 | u.dwLowDateTime)) *
             100;
    if (th) CloseHandle(th);
    return ns;
}

// GetThreadTimes advances in clock ticks (~15.6 ms), too coarse for one frame. QueryThreadCycleTime counts the
// thread's CPU cycles; on the invariant time-stamp counter every x86-64-v3 CPU has, those are counter ticks, turned
// into ns with the counter's rate, measured once against the performance counter over 20 ms (flight_init calls this
// first for that). Handles stay open in a small table without a lock: the flight recorder (render thread) is the one
// caller.
uint64_t plat_thread_busy_ns(uint32_t tid) {
    static struct { uint32_t tid; HANDLE h; } tab[8];
    static double ns_per_cycle;
    if (!tid) return 0;
    if (!ns_per_cycle) {
        LARGE_INTEGER f, a, b;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&a);
        uint64_t c0 = __rdtsc();
        do QueryPerformanceCounter(&b); while ((double)(b.QuadPart - a.QuadPart) < f.QuadPart * 0.02);
        uint64_t c1 = __rdtsc();
        ns_per_cycle = (double)(b.QuadPart - a.QuadPart) * 1e9 / (double)f.QuadPart / (double)(c1 - c0);
    }
    HANDLE h = NULL;
    for (int i = 0; i < 8 && !h; i++) {
        if (tab[i].tid == tid) h = tab[i].h;
        else if (!tab[i].tid) {
            if (!(h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, tid))) return 0;
            tab[i].tid = tid, tab[i].h = h;
        }
    }
    ULONG64 cyc = 0;
    return h && QueryThreadCycleTime(h, &cyc) ? (uint64_t)(cyc * ns_per_cycle) : 0;
}

// ---- thread interruption: SuspendThread, Get/SetThreadContext, ResumeThread.
struct PlatIntr {
    CONTEXT ctx;   // first: CONTEXT wants 16-byte alignment
    HANDLE h;
};

PlatIntr *plat_intr_self(void) {
    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_QUERY_INFORMATION,
                          FALSE, GetCurrentThreadId());
    PlatIntr *t = h ? _aligned_malloc(sizeof *t, 16) : NULL;
    if (!t) {
        if (h) CloseHandle(h);
        return NULL;
    }
    t->h = h;
    return t;
}

void plat_intr_free(PlatIntr *t) {
    if (!t) return;
    CloseHandle(t->h);
    _aligned_free(t);
}

int plat_intr_stop(PlatIntr *t, uint64_t *rip, uint64_t *rsp) {
    if (SuspendThread(t->h) == (DWORD)-1) return 0;
    memset(&t->ctx, 0, sizeof t->ctx);
    t->ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;   // set back whole, so the kernel restores every GPR
    if (!GetThreadContext(t->h, &t->ctx)) {
        ResumeThread(t->h);
        return 0;
    }
    *rip = t->ctx.Rip;
    *rsp = t->ctx.Rsp;
    return 1;
}

int plat_intr_resume(PlatIntr *t, uint64_t to) {
    int ok = 1;
    if (to) {
        t->ctx.Rip = to;
        ok = SetThreadContext(t->h, &t->ctx) != 0;
    }
    ResumeThread(t->h);
    return ok;
}

// ---- fibers: Windows fibers with FIBER_FLAG_FLOAT_SWITCH (the MXCSR and x87 control word switch with them).
struct PlatFiber {
    void *h;
    void (*fn)(void *arg);
    void *arg;
};

static __thread PlatFiber self_fiber;

PlatFiber *plat_fiber_self(void) {
    self_fiber.h = ConvertThreadToFiberEx(NULL, FIBER_FLAG_FLOAT_SWITCH);
    return self_fiber.h ? &self_fiber : NULL;
}

void plat_fiber_unself(void) {
    ConvertFiberToThread();
    self_fiber.h = NULL;
}

static void WINAPI fiber_start(void *p) {
    PlatFiber *f = p;
    f->fn(f->arg);
}

PlatFiber *plat_fiber_new(size_t stack, void (*fn)(void *arg), void *arg) {
    PlatFiber *f = malloc(sizeof *f);
    if (!f) return NULL;
    f->fn = fn, f->arg = arg;
    f->h = CreateFiberEx(0x10000, stack, FIBER_FLAG_FLOAT_SWITCH, fiber_start, f);
    if (!f->h) {
        free(f);
        return NULL;
    }
    return f;
}

void plat_fiber_switch(PlatFiber *to) { SwitchToFiber(to->h); }

void plat_fiber_free(PlatFiber *f) {
    if (!f) return;
    DeleteFiber(f->h);
    free(f);
}

int plat_thread_spawn(PlatThreadFn fn, void *arg, const char *name, size_t stack) {
    PlatThread *t = plat_thread_new_ex(fn, arg, name, stack);
    if (t) plat_thread_detach(t);
    return t != NULL;
}

uint64_t plat_thread_affinity(PlatThread *t, uint64_t mask) {
    return (uint64_t)SetThreadAffinityMask(t ? t->h : GetCurrentThread(), (DWORD_PTR)mask);
}

// The CPU sets of the highest efficiency class (the P-cores of a hybrid CPU), found once. Windows numbers the classes
// from 0 (the most efficient, slowest cores) up; a CPU with one kind of core reports class 0 for all of them.
static ULONG fast_sets[256];
static ULONG fast_n = ~0u;
// Windows 10 functions, looked up at run time: the headers declare them only for a newer _WIN32_WINNT than ours.
typedef BOOL(WINAPI *CpuSetInfoFn)(SYSTEM_CPU_SET_INFORMATION *, ULONG, ULONG *, HANDLE, ULONG);
typedef BOOL(WINAPI *ThreadCpuSetsFn)(HANDLE, const ULONG *, ULONG);
typedef BOOL(WINAPI *ProcessInfoFn)(HANDLE, PROCESS_INFORMATION_CLASS, void *, DWORD);
static ThreadCpuSetsFn set_thread_cpu_sets;

static FARPROC kernel32_fn(const char *name) { return GetProcAddress(GetModuleHandleW(L"kernel32.dll"), name); }

static void fast_sets_find(void) {
    ULONG len = 0;
    fast_n = 0;
    CpuSetInfoFn info = (CpuSetInfoFn)(void *)kernel32_fn("GetSystemCpuSetInformation");
    set_thread_cpu_sets = (ThreadCpuSetsFn)(void *)kernel32_fn("SetThreadSelectedCpuSets");
    if (!info || !set_thread_cpu_sets) return;
    info(NULL, 0, &len, GetCurrentProcess(), 0);
    char *buf = len ? malloc(len) : NULL;
    if (!buf || !info((SYSTEM_CPU_SET_INFORMATION *)buf, len, &len, GetCurrentProcess(), 0)) {
        free(buf);
        return;
    }
    int lo = 255, hi = -1;
    for (ULONG at = 0; at < len; at += ((SYSTEM_CPU_SET_INFORMATION *)(buf + at))->Size) {
        const SYSTEM_CPU_SET_INFORMATION *s = (const void *)(buf + at);
        if (s->Type != CpuSetInformation) continue;
        if (s->CpuSet.EfficiencyClass < lo) lo = s->CpuSet.EfficiencyClass;
        if (s->CpuSet.EfficiencyClass > hi) hi = s->CpuSet.EfficiencyClass;
    }
    if (hi > lo)
        for (ULONG at = 0; at < len && fast_n < sizeof fast_sets / sizeof *fast_sets;
             at += ((SYSTEM_CPU_SET_INFORMATION *)(buf + at))->Size) {
            const SYSTEM_CPU_SET_INFORMATION *s = (const void *)(buf + at);
            if (s->Type == CpuSetInformation && s->CpuSet.EfficiencyClass == hi && !s->CpuSet.Parked)
                fast_sets[fast_n++] = s->CpuSet.Id;
        }
    free(buf);
}

uint32_t plat_thread_prefer_fast_cores(void) {
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    BOOL pending;
    if (InitOnceBeginInitialize(&once, 0, &pending, NULL) && pending) {
        fast_sets_find();
        InitOnceComplete(&once, 0, NULL);
    }
    if (!fast_n || !set_thread_cpu_sets(GetCurrentThread(), fast_sets, fast_n)) return 0;
    return fast_n;
}

void plat_power_full_speed(void) {
    // ControlMask names the policies the process sets itself; a zero StateMask turns each of them off.
    PROCESS_POWER_THROTTLING_STATE p = {PROCESS_POWER_THROTTLING_CURRENT_VERSION,
                                        PROCESS_POWER_THROTTLING_EXECUTION_SPEED |
                                            PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION,
                                        0};
    ProcessInfoFn set = (ProcessInfoFn)(void *)kernel32_fn("SetProcessInformation");
    if (set) set(GetCurrentProcess(), ProcessPowerThrottling, &p, sizeof p);
}

// Laptops with two GPUs: the NVIDIA (Optimus) and AMD (PowerXpress) drivers read these exports of the exe and start it
// on the dedicated GPU, which then also lists first for Vulkan (vk_device.c picks a discrete GPU when it sees one).
__declspec(dllexport) DWORD NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;

uint32_t plat_cpu_count(void) {
    DWORD n = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    return n ? (uint32_t)n : 1;
}

// PLAT_PRIO_* are the THREAD_PRIORITY_* values.
void plat_thread_priority(int prio) { SetThreadPriority(GetCurrentThread(), prio); }
void plat_thread_set_priority(PlatThread *t, int prio) { SetThreadPriority(t->h, prio); }
int plat_thread_priority_get(void) { return GetThreadPriority(GetCurrentThread()); }

void plat_yield(void) { SwitchToThread(); }

// ---- time

static uint64_t qpc_freq(void) {
    static uint64_t freq;
    if (!freq) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        freq = (uint64_t)f.QuadPart;
    }
    return freq;
}

uint64_t plat_counter(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (uint64_t)t.QuadPart;
}

uint64_t plat_counter_hz(void) { return qpc_freq(); }

// The default timer tick is 15.6 ms; a 1 ms wait would cost a full tick.
void plat_timer_1ms(void) { timeBeginPeriod(1); }

static PlatScale qpc_ns;   // set before main, so no thread reads it half written

__attribute__((constructor)) static void qpc_ns_init(void) { qpc_ns = plat_scale(1000000000u, qpc_freq()); }

uint64_t plat_now_ns(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return plat_scaled(qpc_ns, (uint64_t)t.QuadPart);
}

// A high-resolution waitable timer per sleeping thread (Windows 10 1803+; one handle per thread, kept until exit)
// wakes within about 0.1-0.5 ms; the last PLAT_SPIN_NS are spent yielding so the deadline is met closely.
// Without that timer kind, Sleep(1) granularity applies.
#define PLAT_SPIN_NS 300000u

static __thread HANDLE sleep_timer;
static __thread int sleep_timer_tried;

void plat_wait_ns(uint64_t ns) {
    if (!sleep_timer_tried) {
        sleep_timer_tried = 1;
        sleep_timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    }
    LARGE_INTEGER due = {.QuadPart = -(LONGLONG)(ns / 100)};   // relative, 100 ns units
    if (!due.QuadPart) due.QuadPart = -1;
    if (sleep_timer && SetWaitableTimerEx(sleep_timer, &due, 0, NULL, NULL, NULL, 0))
        WaitForSingleObject(sleep_timer, INFINITE);
    else Sleep((DWORD)((ns + 999999) / 1000000));
}

void plat_sleep_ns(uint64_t ns) {
    uint64_t end = plat_now_ns() + ns;
    if (ns > PLAT_SPIN_NS) plat_wait_ns(ns - PLAT_SPIN_NS);
    while (plat_now_ns() < end) SwitchToThread();
}

void plat_sleep_ms(uint32_t ms) { Sleep(ms); }

// ---- locks and condition variables

void plat_mutex_init(PlatMutex *m) { InitializeSRWLock((PSRWLOCK)m); }
void plat_mutex_lock(PlatMutex *m) { AcquireSRWLockExclusive((PSRWLOCK)m); }
int plat_mutex_trylock(PlatMutex *m) { return TryAcquireSRWLockExclusive((PSRWLOCK)m) != 0; }
void plat_mutex_unlock(PlatMutex *m) { ReleaseSRWLockExclusive((PSRWLOCK)m); }

void plat_mutex_lock_shared(PlatMutex *m) { AcquireSRWLockShared((PSRWLOCK)m); }
int plat_mutex_trylock_shared(PlatMutex *m) { return TryAcquireSRWLockShared((PSRWLOCK)m) != 0; }
void plat_mutex_unlock_shared(PlatMutex *m) { ReleaseSRWLockShared((PSRWLOCK)m); }

void plat_cond_init(PlatCond *c) { InitializeConditionVariable((PCONDITION_VARIABLE)c); }
void plat_cond_wait(PlatCond *c, PlatMutex *m) { SleepConditionVariableSRW((PCONDITION_VARIABLE)c, (PSRWLOCK)m, INFINITE, 0); }

int plat_cond_wait_ns(PlatCond *c, PlatMutex *m, uint64_t ns) {
    uint64_t ms = (ns + 999999) / 1000000;
    DWORD to = ms >= INFINITE ? INFINITE - 1 : (DWORD)ms;
    return SleepConditionVariableSRW((PCONDITION_VARIABLE)c, (PSRWLOCK)m, to, 0) ? 1 : GetLastError() != ERROR_TIMEOUT;
}

void plat_cond_signal(PlatCond *c) { WakeConditionVariable((PCONDITION_VARIABLE)c); }
void plat_cond_broadcast(PlatCond *c) { WakeAllConditionVariable((PCONDITION_VARIABLE)c); }

// ---- files

// ---- local channel (platform.h plat_ipc_*): a byte-mode named pipe the other program created
struct PlatIpc { HANDLE h; };

PlatIpc *plat_ipc_connect(const char *name) {
    wchar_t w[512];
    if (!MultiByteToWideChar(CP_UTF8, 0, name, -1, w, 512)) return NULL;
    for (int tries = 0; tries < 3; tries++) {   // busy: the other side has a spare instance coming up
        HANDLE h = CreateFileW(w, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            PlatIpc *c = malloc(sizeof *c);
            if (!c) { CloseHandle(h); return NULL; }
            c->h = h;
            return c;
        }
        if (GetLastError() != ERROR_PIPE_BUSY || !WaitNamedPipeW(w, 500)) return NULL;
    }
    return NULL;
}

int plat_ipc_write(PlatIpc *c, const void *buf, size_t n) {
    const char *p = buf;
    while (n) {
        DWORD done = 0;
        if (!WriteFile(c->h, p, n > 65536 ? 65536 : (DWORD)n, &done, NULL) || !done) return 0;
        p += done;
        n -= done;
    }
    return 1;
}

int64_t plat_ipc_read(PlatIpc *c, void *buf, size_t cap) {
    DWORD avail = 0, got = 0;
    if (!PeekNamedPipe(c->h, NULL, 0, NULL, &avail, NULL)) return -1;
    if (!avail) return 0;
    if (!ReadFile(c->h, buf, avail < cap ? avail : (DWORD)cap, &got, NULL)) return -1;
    return got;
}

void plat_ipc_close(PlatIpc *c) {
    if (!c) return;
    CloseHandle(c->h);
    free(c);
}

static int widen(const char *s, wchar_t *w, int cap) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, w, cap);
    if (!n) w[0] = 0;
    return n;
}

#define WPATH 2048

int plat_file_exists(const char *path) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return 0;
    DWORD a = GetFileAttributesW(w);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

int plat_dir_exists(const char *path) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return 0;
    DWORD a = GetFileAttributesW(w);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

int plat_full_path(const char *path, char *out, size_t cap) {
    wchar_t w[WPATH], full[WPATH];
    if (!widen(path, w, WPATH)) return 0;
    DWORD n = GetFullPathNameW(w, WPATH, full, NULL);
    if (!n || n >= WPATH) return 0;
    return WideCharToMultiByte(CP_UTF8, 0, full, -1, out, (int)cap, NULL, NULL) != 0;
}

void plat_file_mkdir_p(const char *path) {
    wchar_t tmp[WPATH];
    if (!widen(path, tmp, WPATH)) return;
    // The folder itself first: it is usually there already. Every call is a metadata operation that the volume serves
    // one at a time across all threads (~13,000 a second on a 7800X3D), so walking the whole path on each call took
    // half of the shader preparation's file system time (gfx_shader: two calls per translated shader).
    if (CreateDirectoryW(tmp, NULL) || GetLastError() == ERROR_ALREADY_EXISTS) return;
    for (wchar_t *p = tmp + 1; *p; p++) {
        if (*p == L'\\' || *p == L'/') {
            wchar_t c = *p;
            *p = 0;
            CreateDirectoryW(tmp, NULL);
            *p = c;
        }
    }
    CreateDirectoryW(tmp, NULL);
}

typedef struct {
    const char *path;
    uint64_t *size;
    uint8_t *data;
} FileRead;

static void CALLBACK read_second(PTP_CALLBACK_INSTANCE instance, void *arg, PTP_WORK work) {
    (void)instance;
    (void)work;
    FileRead *r = arg;
    r->data = plat_file_read(r->path, r->size);
}

uint8_t *plat_file_read_pair(const char *first, uint64_t *first_size, const char *second, uint64_t *second_size,
                             uint8_t **other) {
    FileRead r = {second, second_size, NULL};
    PTP_WORK work = CreateThreadpoolWork(read_second, &r, NULL);
    if (work) SubmitThreadpoolWork(work);
    uint8_t *data = plat_file_read(first, first_size);
    if (work) {
        // Both paths and the result belong to the caller. Join even when the first read failed.
        WaitForThreadpoolWorkCallbacks(work, FALSE);
        CloseThreadpoolWork(work);
    } else if (data) r.data = plat_file_read(second, second_size);
    *other = r.data;
    return data;
}

uint8_t *plat_file_read(const char *path, uint64_t *size) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return NULL;
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER sz;
    uint8_t *buf = NULL;
    if (GetFileSizeEx(h, &sz) && sz.QuadPart > 0 && sz.QuadPart < (1ll << 30)) {
        buf = malloc((size_t)sz.QuadPart + 1);
        DWORD got = 0;
        if (buf && (!ReadFile(h, buf, (DWORD)sz.QuadPart, &got, NULL) || got != sz.QuadPart)) {
            free(buf);
            buf = NULL;
        }
        if (buf) {
            buf[sz.QuadPart] = 0;
            *size = (uint64_t)sz.QuadPart;
        }
    }
    CloseHandle(h);
    return buf;
}

int plat_file_write(const char *path, const void *data, size_t n) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return 0;
    HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    DWORD put = 0;
    int ok = WriteFile(h, data, (DWORD)n, &put, NULL) && put == n;
    CloseHandle(h);
    return ok;
}

PlatAppend *plat_append_open(const char *path) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return NULL;
    HANDLE h = CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    return h == INVALID_HANDLE_VALUE ? NULL : (PlatAppend *)h;
}

void plat_append_close(PlatAppend *f) {
    if (f) CloseHandle((HANDLE)f);
}

int plat_append_write(PlatAppend *f, const void *data, size_t n) {
    // Offset and OffsetHigh all ones: WriteFile appends at the end of the file, atomically against other writers.
    OVERLAPPED o = {.Offset = 0xffffffff, .OffsetHigh = 0xffffffff};
    DWORD put = 0;
    return WriteFile((HANDLE)f, data, (DWORD)n, &put, &o) && put == n;
}

int plat_file_replace(const char *from, const char *to) {
    wchar_t a[WPATH], b[WPATH];
    if (!widen(from, a, WPATH) || !widen(to, b, WPATH)) return 0;
    return MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

int plat_file_write_shared(const char *path, const void *data, size_t n) { return plat_file_write(path, data, n); }

int plat_file_write_atomic(const char *path, const void *data, size_t n) {
    char tmp[WPATH + 48];
    wchar_t a[WPATH], b[WPATH];
    int len = snprintf(tmp, sizeof tmp, "%s.%u.%u.tmp", path, (unsigned)GetCurrentProcessId(), (unsigned)GetCurrentThreadId());
    if (len < 0 || len >= (int)sizeof tmp || !widen(tmp, a, WPATH) || !widen(path, b, WPATH)) return 0;
    HANDLE h = CreateFileW(a, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    DWORD put = 0;
    int ok = WriteFile(h, data, (DWORD)n, &put, NULL) && put == n && FlushFileBuffers(h);
    CloseHandle(h);
    if (ok && MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return 1;
    DeleteFileW(a);
    return 0;
}

int plat_file_flush(const char *path) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return 0;
    HANDLE h = CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int ok = FlushFileBuffers(h) != 0;
    CloseHandle(h);
    return ok;
}

int plat_file_sync(FILE *f) { return !fflush(f) && !_commit(_fileno(f)); }

void plat_file_delete(const char *path) {
    wchar_t w[WPATH];
    if (widen(path, w, WPATH)) DeleteFileW(w);
}

int plat_file_truncate(const char *path, uint64_t size) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return 0;
    HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER at = {.QuadPart = (LONGLONG)size};
    int ok = SetFilePointerEx(h, at, NULL, FILE_BEGIN) && SetEndOfFile(h);
    CloseHandle(h);
    return ok;
}

int64_t plat_file_size(const char *path) {
    wchar_t w[WPATH];
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!widen(path, w, WPATH) || !GetFileAttributesExW(w, GetFileExInfoStandard, &d)) return -1;
    return (int64_t)(((uint64_t)d.nFileSizeHigh << 32) | d.nFileSizeLow);
}

int64_t plat_file_time_unix(int64_t mtime_ns) {   // ns since 1601, which take all 64 bits
    return (int64_t)((uint64_t)mtime_ns - 11644473600000000000ull) / 1000000000;
}

int plat_file_stat(const char *path, int64_t *size, int64_t *mtime_ns) {
    wchar_t w[WPATH];
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!widen(path, w, WPATH) || !GetFileAttributesExW(w, GetFileExInfoStandard, &d)) return 0;
    *size = (int64_t)(((uint64_t)d.nFileSizeHigh << 32) | d.nFileSizeLow);
    *mtime_ns = (int64_t)((((uint64_t)d.ftLastWriteTime.dwHighDateTime << 32) | d.ftLastWriteTime.dwLowDateTime) * 100u);
    return 1;
}

int plat_file_identity(const char *path, uint64_t id[4]) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return 0;
    HANDLE h = CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    FILE_BASIC_INFO b;
    // FILE_ID_INFO and FileIdInfo (18) by hand: the headers declare them only for a Windows 8 target
    struct { ULONGLONG VolumeSerialNumber; BYTE FileId[16]; } fid;
    BY_HANDLE_FILE_INFORMATION bh;
    // Only NTFS and ReFS are known to keep a change time and a file id a copy tool can't carry over; FAT and exFAT
    // (USB sticks, SD cards) may report the last-write time as the change time and an id from the directory entry,
    // so there a file overwritten in place with its size and dates kept would look the same. A network share reports
    // the server's name for its file system (Samba says NTFS) and may give the write time as the change time, so a
    // handle with a remote protocol (FileRemoteProtocolInfo, class 13, answers only for those) is never trusted, nor
    // one the handle's own NT path puts under the multiple UNC provider (\Device\Mup\, where every network redirector
    // registers), for third-party redirectors that answer no remote protocol. The handle, not the path string, so a
    // mods folder linked to a share is caught too.
    wchar_t fs[16] = L"", nt[WPATH];
    union { BYTE b[512]; ULONGLONG align; } remote;
    DWORD ntlen = GetFinalPathNameByHandleW(h, nt, WPATH, VOLUME_NAME_NT);
    int ok = ntlen > 0 && ntlen < WPATH && _wcsnicmp(nt, L"\\Device\\Mup\\", 12) &&
             !GetFileInformationByHandleEx(h, (FILE_INFO_BY_HANDLE_CLASS)13, &remote, sizeof remote) &&
             GetVolumeInformationByHandleW(h, NULL, 0, NULL, NULL, NULL, fs, 16) &&
             (!_wcsicmp(fs, L"NTFS") || !_wcsicmp(fs, L"ReFS")) &&
             GetFileInformationByHandleEx(h, FileBasicInfo, &b, sizeof b) && b.ChangeTime.QuadPart != 0;
    if (ok) {
        id[0] = (uint64_t)b.ChangeTime.QuadPart;
        if (GetFileInformationByHandleEx(h, (FILE_INFO_BY_HANDLE_CLASS)18, &fid, sizeof fid)) {   // 128-bit ids (ReFS)
            memcpy(&id[1], fid.FileId, 16);
            id[3] = fid.VolumeSerialNumber;
        } else if (GetFileInformationByHandle(h, &bh)) {
            id[1] = ((uint64_t)bh.nFileIndexHigh << 32) | bh.nFileIndexLow;
            id[2] = 0;
            id[3] = bh.dwVolumeSerialNumber;
        } else {
            ok = 0;
        }
    }
    CloseHandle(h);
    return ok && (id[1] || id[2]);
}

int plat_file_set_readonly(const char *path, int on) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return 0;
    DWORD a = GetFileAttributesW(w);
    if (a == INVALID_FILE_ATTRIBUTES) return 0;
    return SetFileAttributesW(w, on ? a | FILE_ATTRIBUTE_READONLY : a & ~(DWORD)FILE_ATTRIBUTE_READONLY) != 0;
}

int plat_file_list(const char *dir, const char *ext, int (*cb)(const char *name, void *ctx), void *ctx) {
    wchar_t wd[WPATH], we[64], pat[WPATH + 64];
    if (!widen(dir, wd, WPATH) || !widen(ext, we, 64)) return 0;
    swprintf(pat, WPATH + 64, L"%ls\\*%ls", wd, we);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        char name[1024];
        if (!WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, sizeof name, NULL, NULL)) continue;
        if (!cb(name, ctx)) break;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return 1;
}

// ---- virtual memory: VirtualAlloc reservations, MEM_WRITE_WATCH for the watched ones.

int plat_mem_reserve(uint64_t addr, uint64_t n, int watch) {
    void *p = VirtualAlloc((void *)(uintptr_t)addr, n, MEM_RESERVE | (watch ? MEM_WRITE_WATCH : 0), PAGE_NOACCESS);
    if (p && p != (void *)(uintptr_t)addr) {
        VirtualFree(p, 0, MEM_RELEASE);
        p = NULL;
    }
    return p != NULL;
}

void *plat_mem_alloc(size_t n) { return VirtualAlloc(NULL, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); }

int plat_mem_commit(uint64_t addr, size_t n) {
    return VirtualAlloc((void *)(uintptr_t)addr, n, MEM_COMMIT, PAGE_READWRITE) != NULL;
}

// Decommitted pages come back zeroed when committed again.
int plat_mem_decommit(uint64_t addr, uint64_t n) { return VirtualFree((void *)(uintptr_t)addr, n, MEM_DECOMMIT) != 0; }

int plat_mem_protect(uint64_t addr, uint64_t n, int prot) {
    DWORD old;
    DWORD p = prot == PLAT_PROT_RW ? PAGE_READWRITE : prot == PLAT_PROT_READ ? PAGE_READONLY : PAGE_NOACCESS;
    return VirtualProtect((void *)(uintptr_t)addr, n, p, &old) != 0;
}

int plat_mem_state(uint64_t addr, uint64_t limit, uint64_t *end) {
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery((void *)(uintptr_t)addr, &mbi, sizeof mbi)) {
        *end = limit;
        return PLAT_MEM_FREE;
    }
    uint64_t e = (uint64_t)(uintptr_t)mbi.BaseAddress + mbi.RegionSize;
    *end = e < limit ? e : limit;
    if (mbi.State == MEM_RESERVE) return PLAT_MEM_RESERVED;
    if (mbi.State != MEM_COMMIT) return PLAT_MEM_FREE;
    DWORD p = mbi.Protect & 0xff;
    return p == PAGE_READWRITE ? PLAT_PROT_RW : p == PAGE_READONLY ? PLAT_PROT_READ : PLAT_PROT_NONE;
}

// Adapted from LAS Recomp runtime/platform/windows.c:40-63 @ da35b83 (MIT, Copyright (c) 2026 Peiikai): GetWriteWatch
// with the reset flag.
uint64_t plat_mem_written(uint64_t addr, uint64_t n, uint64_t *pages, uint64_t max, int reset) {
    if (!max || !n) return 0;
    ULONG_PTR got = (ULONG_PTR)max;
    DWORD gran;
    _Static_assert(sizeof(PVOID) == sizeof(uint64_t), "page addresses are written straight into a uint64_t array");
    if (GetWriteWatch(reset ? WRITE_WATCH_FLAG_RESET : 0, (void *)(uintptr_t)addr, (SIZE_T)n, (PVOID *)pages, &got,
                      &gran))
        return UINT64_MAX;
    return got;
}

static int (*fault_hook)(uint64_t addr);

// A write access violation (ExceptionInformation[0] == 1) goes to the hook; registered first, before the crash handler.
static LONG CALLBACK fault_veh(EXCEPTION_POINTERS *ep) {
    const EXCEPTION_RECORD *er = ep->ExceptionRecord;
    if (er->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || er->NumberParameters < 2 || er->ExceptionInformation[0] != 1)
        return EXCEPTION_CONTINUE_SEARCH;
    return fault_hook((uint64_t)er->ExceptionInformation[1]) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}

void plat_mem_fault_hook(int (*fn)(uint64_t addr)) {
    fault_hook = fn;
    AddVectoredExceptionHandler(1, fault_veh);
}

static void (*crash_fn)(const PlatCrash *c);

// The crash report runs once: crash_fn ends the process. The report is static, not on the stack, as a stack overflow
// leaves the handler little room; a second thread that crashes meanwhile waits for the first to end the process.
static PlatCrash crash_report;
static volatile LONG crash_claimed;

static PlatCrash *crash_claim(void) {
    if (InterlockedExchange(&crash_claimed, 1)) Sleep(INFINITE);
    return &crash_report;
}

// The name a DLL records for itself in its export directory ("amdvlk64.dll"). Read from its mapped headers, not through
// the loader, whose lock another thread may hold when the process crashes.
static const char *image_name(const char *base) {
    const IMAGE_NT_HEADERS64 *nt = (const void *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    const IMAGE_DATA_DIRECTORY *d = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!d->VirtualAddress || !d->Size) return "unnamed module";
    return base + ((const IMAGE_EXPORT_DIRECTORY *)(base + d->VirtualAddress))->Name;
}

// The return addresses on the crashed thread's stack, innermost first, with their modules: unwinds the faulting context
// with the x64 unwind tables; a function without a table entry (a leaf, or address 0 after a call through a null
// pointer) has its return address on top of the stack. The walk stops at return address 0 (the thread's first frame)
// and when the stack pointer leaves the thread's stack, so a damaged stack ends it instead of faulting. A driver can
// nest deeper than the report holds, so frames in other modules stop being kept after the first 12 (counted in
// frames_left_out) and the frames in this executable, which name the host call that ran into the driver, still fit.
#if _WIN32_WINNT < 0x0602   // the headers declare it for Windows 8 and later only; every Windows the game runs on has it
WINBASEAPI VOID WINAPI GetCurrentThreadStackLimits(PULONG_PTR low, PULONG_PTR high);
#endif

static void frames_of(const CONTEXT *at, PlatCrash *x) {
    enum { MAX = sizeof x->frames / sizeof *x->frames, OTHER_MAX = 12 };
    static CONTEXT c;   // static: see crash_report
    c = *at;
    ULONG_PTR low, high;
    GetCurrentThreadStackLimits(&low, &high);
    void *exe = GetModuleHandleW(NULL);
    int other = 0;
    for (int i = 0; i < 256 && x->nframes < MAX && (c.Rip || !i) && c.Rsp >= low && c.Rsp + 8 <= high; i++) {
        DWORD64 img;
        RUNTIME_FUNCTION *fe = RtlLookupFunctionEntry(c.Rip, &img, NULL);
        if (fe) {
            void *data;
            DWORD64 frame;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, img, c.Rip, fe, &c, &data, &frame, NULL);
        } else {
            c.Rip = *(const DWORD64 *)c.Rsp;
            c.Rsp += 8;
        }
        if (!c.Rip) break;
        void *base = NULL;
        RtlPcToFileHeader((void *)(uintptr_t)c.Rip, &base);
        if (base != exe && other++ >= OTHER_MAX) {
            x->frames_left_out++;
            continue;
        }
        int n = x->nframes++;
        x->frames[n] = (uintptr_t)c.Rip;
        x->frame_module[n] = base == exe ? NULL : base ? image_name(base) : "";
        x->frame_offset[n] = (uintptr_t)c.Rip - (uintptr_t)base;
    }
}

static const char *exception_name(DWORD code) {
    return code == EXCEPTION_ACCESS_VIOLATION      ? "access violation"
         : code == EXCEPTION_ILLEGAL_INSTRUCTION   ? "illegal instruction"
         : code == EXCEPTION_INT_DIVIDE_BY_ZERO    ? "integer division by zero"
         : code == EXCEPTION_PRIV_INSTRUCTION      ? "privileged instruction"
         : code == EXCEPTION_STACK_OVERFLOW        ? "stack overflow"
         : code == EXCEPTION_IN_PAGE_ERROR         ? "in-page error"
                                                   : NULL;
}

static LONG CALLBACK crash_veh(EXCEPTION_POINTERS *ep) {
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    const char *what = exception_name(code);
    if (!what) return EXCEPTION_CONTINUE_SEARCH;
    uintptr_t rip = (uintptr_t)ep->ContextRecord->Rip;
    MODULEINFO mi;
    if (!GetModuleInformation(GetCurrentProcess(), GetModuleHandleW(NULL), &mi, sizeof mi) ||
        rip - (uintptr_t)mi.lpBaseOfDll >= mi.SizeOfImage)
        return EXCEPTION_CONTINUE_SEARCH;   // not our code: leave it to the handler that expects it
    PlatCrash *c = crash_claim();
    *c = (PlatCrash){what, (uint32_t)code, rip, rip - (uintptr_t)mi.lpBaseOfDll, -1, 0};
    if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2)
        c->access = (int)ep->ExceptionRecord->ExceptionInformation[0], c->addr = ep->ExceptionRecord->ExceptionInformation[1];
    if (code != EXCEPTION_STACK_OVERFLOW) frames_of(ep->ContextRecord, c);
    crash_fn(c);
    return EXCEPTION_CONTINUE_SEARCH;
}

// abort() and an invalid parameter to a C runtime function raise no exception: the C runtime ends the process with
// 0xc0000409 after calling the SIGABRT or invalid-parameter handler. The report names the host frames in this
// executable; the innermost is the caller of abort (assert) or of the C runtime function. Skipped frames: this function
// and the handler that called it.
__attribute__((noinline)) static void crash_from_runtime(const char *what, uint32_t code) {
    PlatCrash *c = crash_claim();
    *c = (PlatCrash){what, code, 0, 0, -1, 0};
    void *f[62];
    USHORT n = RtlCaptureStackBackTrace(2, 62, f, NULL);
    MODULEINFO mi;
    if (GetModuleInformation(GetCurrentProcess(), GetModuleHandleW(NULL), &mi, sizeof mi)) {
        uintptr_t base = (uintptr_t)mi.lpBaseOfDll;
        for (USHORT i = 0; i < n && c->nframes < (int)(sizeof c->frames / sizeof *c->frames); i++)
            if ((uintptr_t)f[i] - base < mi.SizeOfImage) {
                c->frame_offset[c->nframes] = (uintptr_t)f[i] - base;
                c->frames[c->nframes++] = (uintptr_t)f[i];
            }
        if (c->nframes) c->rip = c->frames[0], c->offset = c->rip - base;
    }
    crash_fn(c);
}

// MSVC's C++ throw (0xe06d7363) passes the thrown object in ExceptionInformation[1], its ThrowInfo in [2] and the image
// base the ThrowInfo's 32-bit offsets are relative to in [3] (magic 0x19930520..0x19930522 in [0]). The ThrowInfo lists
// the types a catch may match, the thrown type first; each type descriptor holds a vtable pointer, a spare pointer and
// the decorated name. A std::exception keeps its what() text in the pointer right after its vtable pointer (MSVC's
// __std_exception_data). Every read is checked: the exception may come from a damaged heap.
typedef struct { uint32_t attributes; int32_t unwind, forward_compat, catchable_types; } CxxThrowInfo;
typedef struct { uint32_t properties; int32_t type, this_mdisp, this_pdisp, this_vdisp, size, copy; } CxxCatchableType;

// Copies the string at p into buf (cut to n - 1 characters), checking each page before reading it; NULL when the first
// byte cannot be read.
static const char *copy_cstr(uintptr_t p, char *buf, size_t n) {
    size_t i = 0;
    for (; p && i + 1 < n; i++) {
        if ((!i || !((p + i) & 4095)) && !plat_mem_readable(p + i, 1)) break;
        if (!(buf[i] = ((const char *)p)[i])) return buf;
    }
    buf[i] = 0;
    return i ? buf : NULL;
}

static void cxx_info(const EXCEPTION_RECORD *er, PlatCrash *x) {
    if (er->NumberParameters < 4 || er->ExceptionInformation[0] - 0x19930520u > 2) return;
    uintptr_t obj = er->ExceptionInformation[1], info = er->ExceptionInformation[2],
              base = er->ExceptionInformation[3];
    if (!info || !plat_mem_readable(info, sizeof(CxxThrowInfo))) return;
    const CxxThrowInfo *ti = (const void *)info;
    uintptr_t arr = base + (uintptr_t)(intptr_t)ti->catchable_types;
    if (!ti->catchable_types || !plat_mem_readable(arr, 4)) return;
    int32_t n = *(const int32_t *)arr;
    if (n <= 0 || n > 64 || !plat_mem_readable(arr + 4, 4u * (uint64_t)n)) return;
    static char type[128], what[256];   // the crash report runs once: crash_fn ends the process
    int exception = 0;
    for (int32_t i = 0; i < n; i++) {
        uintptr_t ct = base + (uintptr_t)(intptr_t)((const int32_t *)(arr + 4))[i];
        if (!plat_mem_readable(ct, sizeof(CxxCatchableType))) continue;
        uintptr_t td = base + (uintptr_t)(intptr_t)((const CxxCatchableType *)ct)->type;
        char name[64];
        if (!copy_cstr(td + 16, i ? name : type, i ? sizeof name : sizeof type))   // past vtable and spare pointers
            continue;
        if (!i) x->cxx_type = type;
        if (!strcmp(i ? name : type, ".?AVexception@std@@")) exception = 1;
    }
    if (exception && obj && plat_mem_readable(obj + 8, 8))
        x->cxx_what = copy_cstr(*(const uintptr_t *)(obj + 8), what, sizeof what);
}

// The last-chance filter: an exception no handler took, in any module. crash_veh reports faults in this executable as
// they happen; this one catches the rest, which would end the process with no report: a fault in a GPU driver's own
// thread or in a driver call (vkQueueSubmit, vkAllocateMemory), a C++ exception a library let escape, a call through a
// null pointer (rip 0, outside every module). Windows calls it only after every handler declined, so the exceptions
// drivers raise and catch themselves never get here; it costs nothing until a crash.
static LONG WINAPI crash_filter(EXCEPTION_POINTERS *ep) {
    const EXCEPTION_RECORD *er = ep->ExceptionRecord;
    DWORD code = er->ExceptionCode;
    uintptr_t rip = (uintptr_t)ep->ContextRecord->Rip;
    const char *what = exception_name(code);
    if (!what)
        what = code == EXCEPTION_BREAKPOINT ? "breakpoint"
             : code == 0xe06d7363u          ? "C++ exception"
             : code == 0xc0000374u          ? "heap corruption"   // STATUS_HEAP_CORRUPTION
                                            : "unhandled exception";
    PlatCrash *c = crash_claim();
    *c = (PlatCrash){what, (uint32_t)code, rip, 0, -1, 0};
    if (code == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2)
        c->access = (int)er->ExceptionInformation[0], c->addr = er->ExceptionInformation[1];
    void *base = NULL;
    RtlPcToFileHeader((void *)rip, &base);
    uintptr_t exe = (uintptr_t)GetModuleHandleW(NULL);
    c->offset = rip - (uintptr_t)base;
    if (!base) c->module = "";
    else if ((uintptr_t)base != exe) c->module = image_name(base);
    if (code != EXCEPTION_STACK_OVERFLOW) frames_of(ep->ContextRecord, c);
    if (code == 0xe06d7363u) cxx_info(er, c);
    crash_fn(c);
    return EXCEPTION_CONTINUE_SEARCH;
}

static void abort_signal(int sig) { crash_from_runtime("abort", (uint32_t)sig); }

static void invalid_parameter(const wchar_t *expr, const wchar_t *func, const wchar_t *file, unsigned line,
                              uintptr_t reserved) {
    (void)expr, (void)func, (void)file, (void)line, (void)reserved;   // NULL and 0 in the release C runtime
    crash_from_runtime("invalid parameter to a C runtime function", 0xc0000417u);   // STATUS_INVALID_CRUNTIME_PARAMETER
}

void plat_crash_hook(void (*fn)(const PlatCrash *c)) {
    crash_fn = fn;
    AddVectoredExceptionHandler(0, crash_veh);
    SetUnhandledExceptionFilter(crash_filter);   // replaces the C runtime's filter; crash_fn never returns
    signal(SIGABRT, abort_signal);
    _set_invalid_parameter_handler(invalid_parameter);
}

int plat_backtrace(uintptr_t *frames, int max, int skip) {
    void *f[62];
    USHORT n = RtlCaptureStackBackTrace((ULONG)skip + 1, max < 62 ? (ULONG)max : 62, f, NULL);
    for (USHORT i = 0; i < n; i++) frames[i] = (uintptr_t)f[i];
    return n;
}

// A fresh process gets a fresh layout: Windows places DLLs, heaps and thread stacks at random addresses. The parent
// waits and exits with the child's code.
void plat_reexec(void) {
    fflush(stdout);
    fflush(stderr);
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    wchar_t *cmd = _wcsdup(GetCommandLineW());   // CreateProcessW may write its command line
    if (!cmd || !CreateProcessW(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        fprintf(stderr, "FATAL: re-running the process failed (error %lu)\n", GetLastError());
        ExitProcess(70);
    }
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 70;
    GetExitCodeProcess(pi.hProcess, &code);
    ExitProcess(code);
}

// Whether environment entry e ("NAME=value") is named name, up to name's end or its own '=' (ASCII, case-insensitive as
// Windows compares them).
static int env_named(const wchar_t *e, const char *name) {
    size_t i = 0;
    for (; name[i] && name[i] != '='; i++)
        if (towupper(e[i]) != (wchar_t)toupper((unsigned char)name[i])) return 0;
    return e[i] == L'=';
}

// Whether process h runs as the same user with the same rights as this one. A process started under another gets that
// one's rights: a game run as administrator from Explorer would come back without them. 0 when it can't tell.
static int same_rights(HANDLE h) {
    HANDLE proc[2] = {GetCurrentProcess(), h};
    static union { TOKEN_USER user; TOKEN_MANDATORY_LABEL label; BYTE room[256]; } user[2], level[2];
    TOKEN_ELEVATION up[2];
    for (int i = 0; i < 2; i++) {
        HANDLE t;
        DWORD n;
        if (!OpenProcessToken(proc[i], TOKEN_QUERY, &t)) return 0;
        const int ok = GetTokenInformation(t, TokenUser, &user[i], sizeof user[i], &n) &&
                       GetTokenInformation(t, TokenIntegrityLevel, &level[i], sizeof level[i], &n) &&
                       GetTokenInformation(t, TokenElevation, &up[i], sizeof up[i], &n);
        CloseHandle(t);
        if (!ok) return 0;
    }
    return EqualSid(user[0].user.User.Sid, user[1].user.User.Sid) && !up[0].TokenIsElevated == !up[1].TokenIsElevated &&
           EqualSid(level[0].label.Label.Sid, level[1].label.Label.Sid);
}

// The process the copy of plat_restart is started under: this process's parent, or the first one up the line that
// is not this program (an address-space retry, plat_reexec, leaves a waiting copy of the game as the parent, and that
// one ends with this process). Whoever started the game then sees the copy as its own child: a launcher waiting on
// it, Steam, or the test network, which counts a job's games by its process tree (a copy left without a parent would
// look like a game started outside it). NULL when there is none to use: it ended, its id was reused by a process
// started after this one, it can't be opened for that, or it
// has other rights (same_rights): the copy then has no parent.
// Called once per restart, on one thread (the paths are static: 64 KB each).
static HANDLE parent_for_copy(void) {
    static wchar_t self[32768], path[32768];
    DWORD n = GetModuleFileNameW(NULL, self, (DWORD)(sizeof self / sizeof *self));
    if (!n || n >= sizeof self / sizeof *self) return NULL;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return NULL;
    DWORD pid = GetCurrentProcessId();
    HANDLE child = GetCurrentProcess(), found = NULL;
    for (int depth = 0; depth < 8; depth++) {
        FILETIME child_created, created, x0, x1, x2;
        if (!GetProcessTimes(child, &child_created, &x0, &x1, &x2)) break;
        PROCESSENTRY32W pe = {.dwSize = sizeof pe};
        DWORD parent = 0;
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
            if (pe.th32ProcessID == pid) {
                parent = pe.th32ParentProcessID;
                break;
            }
        HANDLE h = parent ? OpenProcess(PROCESS_CREATE_PROCESS | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, parent) : NULL;
        if (!h) break;
        DWORD code = 0;
        // a parent id names the parent only while that process started before its child: ids are reused
        if (!GetExitCodeProcess(h, &code) || code != STILL_ACTIVE || !GetProcessTimes(h, &created, &x0, &x1, &x2) ||
            CompareFileTime(&created, &child_created) > 0) {
            CloseHandle(h);
            break;
        }
        DWORD len = (DWORD)(sizeof path / sizeof *path);
        if (QueryFullProcessImageNameW(h, 0, path, &len) && !_wcsicmp(path, self)) {   // a copy of this program: up one
            if (child != GetCurrentProcess()) CloseHandle(child);
            child = h;
            pid = parent;
            continue;
        }
        if (same_rights(h)) found = h;
        else CloseHandle(h);
        break;
    }
    if (child != GetCurrentProcess()) CloseHandle(child);
    CloseHandle(snap);
    return found;
}

int plat_restart(const char *const *set, const char *const *drop) {
    // the exe by its own path: the command line's first word may be relative or unquoted
    wchar_t exe[32768];
    DWORD n = GetModuleFileNameW(NULL, exe, (DWORD)(sizeof exe / sizeof *exe));
    if (!n || n >= sizeof exe / sizeof *exe) return 0;
    // the copy's environment block: this process's, less drop and set's names, plus set
    wchar_t *cur = GetEnvironmentStringsW();
    if (!cur) return 0;
    wchar_t wset[4096];   // set's entries, each with its terminator
    size_t set_n = 0;
    for (const char *const *s = set; s && *s; s++) {
        int len = MultiByteToWideChar(CP_UTF8, 0, *s, -1, wset + set_n, (int)(sizeof wset / sizeof *wset - set_n));
        if (!len) {
            FreeEnvironmentStringsW(cur);
            return 0;
        }
        set_n += (size_t)len;
    }
    size_t total = 0;
    for (const wchar_t *e = cur; *e; e += wcslen(e) + 1) total += wcslen(e) + 1;
    wchar_t *block = malloc((total + set_n + 2) * sizeof *block), *w = block;
    for (const wchar_t *e = cur; block && *e; e += wcslen(e) + 1) {
        int skip = 0;
        for (const char *const *s = set; s && *s && !skip; s++) skip = env_named(e, *s);
        for (const char *const *d = drop; d && *d && !skip; d++) skip = env_named(e, *d);
        if (skip) continue;
        size_t len = wcslen(e) + 1;
        memcpy(w, e, len * sizeof *w);
        w += len;
    }
    FreeEnvironmentStringsW(cur);
    if (!block) return 0;
    memcpy(w, wset, set_n * sizeof *w);
    w += set_n;
    *w++ = 0;
    if (w == block + 1) *w = 0;   // an empty block still needs its two terminators
    STARTUPINFOEXW si = {.StartupInfo.cb = sizeof si};
    PROCESS_INFORMATION pi;
    wchar_t *cmd = _wcsdup(GetCommandLineW());   // CreateProcessW may write its command line
    // under this process's parent (parent_for_copy) when there is one; without it when Windows refuses that
    HANDLE parent = parent_for_copy();
    SIZE_T attr_size = 0;
    if (parent) InitializeProcThreadAttributeList(NULL, 1, 0, &attr_size);
    LPPROC_THREAD_ATTRIBUTE_LIST attrs = attr_size ? malloc(attr_size) : NULL;
    if (attrs && !InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size)) {
        free(attrs);
        attrs = NULL;
    }
    if (attrs && !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_PARENT_PROCESS, &parent, sizeof parent, NULL, NULL)) {
        DeleteProcThreadAttributeList(attrs);
        free(attrs);
        attrs = NULL;
    }
    int ok = 0, under_parent = 0;
    if (cmd && attrs) {
        si.lpAttributeList = attrs;
        // CREATE_NO_WINDOW: a console program started under another process would join that one's console, which Windows
        // can't give it here: it created the process and ended it before its first line (0xC0000142), and no game came
        // back. A hidden console of its own always works.
        ok = under_parent = CreateProcessW(exe, cmd, NULL, NULL, FALSE,
                                           CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
                                           block, NULL, &si.StartupInfo, &pi) != 0;
        // The copy waits for this process, so one that is gone already failed to start: again without the parent. The
        // game is closing anyway, so half a second more is no matter.
        if (ok && WaitForSingleObject(pi.hProcess, 500) == WAIT_OBJECT_0) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            ok = under_parent = 0;
        }
    }
    if (cmd && !ok) {
        STARTUPINFOW plain = {.cb = sizeof plain};
        ok = CreateProcessW(exe, cmd, NULL, NULL, FALSE, CREATE_UNICODE_ENVIRONMENT, block, NULL, &plain, &pi);
    }
    if (attrs) {
        DeleteProcThreadAttributeList(attrs);
        free(attrs);
    }
    if (parent) CloseHandle(parent);
    free(cmd);
    free(block);
    if (ok) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    return ok ? 1 + under_parent : 0;
}

int plat_wait_process_exit(uint32_t pid, uint32_t ms) {
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!h) return 1;   // gone already
    DWORD r = WaitForSingleObject(h, ms);
    CloseHandle(h);
    return r == WAIT_OBJECT_0;
}

int64_t plat_process_start_time(uint32_t pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return -1;
    FILETIME created, ended, k, u;
    DWORD code = 0;
    int ok = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE && GetProcessTimes(h, &created, &ended, &k, &u);
    CloseHandle(h);
    if (!ok) return -1;
    uint64_t t = (uint64_t)created.dwHighDateTime << 32 | created.dwLowDateTime;   // 100 ns since 1601
    return (int64_t)((t - 116444736000000000ull) / 10000000ull);
}

int plat_mem_read(uint64_t addr, void *out, size_t n) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), (const void *)(uintptr_t)addr, out, n, &got) && got == n;
}

// A range of up to 16 pages is checked by reading one byte of each page, as on Linux. VirtualQuery works out RegionSize by
// walking the page table to the end of the region, and in the guest heap (one large committed region) a call takes about
// 0.5 ms; the button icon checks (appendage_glyph.c) ask for a few hundred small ranges a frame. A read fails on
// uncommitted and no-access pages. Larger ranges (whole textures, vk_texture.c) keep the query, which covers them in one call.
int plat_mem_readable(uint64_t addr, uint64_t n) {
    uint64_t end = addr + (n ? n : 1);
    if (end < addr) return 0;   // a range past the top of the address space (a -1 pointer)
    if (n <= 16 * 4096) {
        uint8_t b;
        for (uint64_t a = addr; a < end; a = (a | 4095) + 1)
            if (!plat_mem_read(a, &b, 1)) return 0;
        return 1;
    }
    for (uint64_t a = addr; a < end;) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((void *)(uintptr_t)a, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return 0;
        if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
        a = (uint64_t)(uintptr_t)mbi.BaseAddress + mbi.RegionSize;
        if (a >= end) return 1;
    }
    return 1;
}

void *plat_aligned_alloc(size_t size, size_t align) { return _aligned_malloc(size, align); }
void plat_aligned_free(void *p) { _aligned_free(p); }

// ---- process

#ifdef XCX_PGO_GEN
// compiler-rt's profile runtime (an instrumented build, tools/build_game.py --pgo gen), as TotK PC Recomp does it. It
// writes its counters from an atexit handler, which ExitProcess skips; __llvm_profile_dump writes them once and makes
// later writes no-ops.
int __llvm_profile_dump(void);
int __llvm_profile_write_file(void);
void __llvm_profile_reset_counters(void);

// A long played session must not lose its counts to a crash: every minute the counters are added to the .profraw (the
// file merges, -fprofile-generate's %m) and zeroed. Counts taken between the write and the reset are lost.
static DWORD WINAPI pgo_flush_thread(void *arg) {
    (void)arg;
    for (;;) {
        Sleep(60 * 1000);
        if (__llvm_profile_write_file() == 0) __llvm_profile_reset_counters();
    }
}

__attribute__((constructor)) static void pgo_flush_start(void) {
    HANDLE h = CreateThread(NULL, 0, pgo_flush_thread, NULL, 0, NULL);
    if (h) CloseHandle(h);
}
#endif

static void (*volatile exit_hook)(void);

void plat_exit_hook_run(void) {
    void (*hook)(void) = exit_hook;
    if (hook) hook();
}

// Ctrl+C, Ctrl+Break and closing the console end the process from Windows' default handler, past plat_exit: the hook
// runs here first, then the default handler goes on (FALSE). Log-off and shutdown reach a process with windows as
// WM_ENDSESSION instead (gfx_window_win.c).
static BOOL WINAPI exit_console_ctrl(DWORD type) {
    (void)type;
    plat_exit_hook_run();
    return FALSE;
}

void plat_exit_hook(void (*fn)(void)) {
    exit_hook = fn;
    SetConsoleCtrlHandler(exit_console_ctrl, TRUE);
}

void plat_exit(int code) {
#ifdef XCX_PGO_GEN
    __llvm_profile_dump();
#endif
    if (!code) rt_mods_shutdown();
    plat_exit_hook_run();   // after the mods' shutdown: a hang in it that the player ends still counts
    fflush(stdout);
    fflush(stderr);
    ExitProcess((UINT)code);
}

// _putenv_s, not SetEnvironmentVariableA: getenv reads the C runtime's copy of the environment, which only the CRT's
// own calls update. An empty value removes the variable.
int plat_setenv(const char *name, const char *value) { return _putenv_s(name, value ? value : "") == 0; }

uint32_t plat_process_id(void) { return GetCurrentProcessId(); }

void plat_fail_fast(void) {
    __fastfail(7);   // FAST_FAIL_FATAL_APP_EXIT
    __builtin_unreachable();
}

void plat_kill_self(void) {
    TerminateProcess(GetCurrentProcess(), 1);
    __builtin_unreachable();
}

// ---- the Application event log (plat_crash_records), through wevtapi.dll loaded on first use (no link dependency).
// Events 1000 and 1002 name the process (exe name and id); 1001 is kept when its report id is a matched 1000's or
// 1002's. Windows Error Reporting writes them a few seconds after the end, so a start right after it may find none yet:
// accepted, the report then says the log holds nothing.
typedef HANDLE(WINAPI *EvtQueryFn)(HANDLE, LPCWSTR, LPCWSTR, DWORD);
typedef BOOL(WINAPI *EvtNextFn)(HANDLE, DWORD, HANDLE *, DWORD, DWORD, DWORD *);
typedef BOOL(WINAPI *EvtRenderFn)(HANDLE, HANDLE, DWORD, DWORD, PVOID, DWORD *, DWORD *);
typedef BOOL(WINAPI *EvtCloseFn)(HANDLE);

// The texts of the first max <Data> elements of an event's XML (EvtRenderEventXml), UTF-8, at most cap bytes each, in
// one pass; "" for an empty or missing one. Values with markup characters come escaped (&amp; and so on), which a report
// can show as they are.
static void evt_data(const char *xml, char (*d)[128], int max) {
    for (int i = 0; i < max; i++) d[i][0] = 0;
    const char *p = strstr(xml, "<EventData>");
    for (int i = 0; p && i < max && (p = strstr(p, "<Data")); i++) {
        const char *open_end = strchr(p, '>');
        if (!open_end) return;
        if (open_end[-1] == '/') {   // <Data/>: empty
            p = open_end + 1;
            continue;
        }
        const char *close = strstr(open_end, "</Data>");
        if (!close) return;
        size_t k = (size_t)(close - open_end - 1);
        if (k >= sizeof d[i]) k = sizeof d[i] - 1;
        memcpy(d[i], open_end + 1, k);
        d[i][k] = 0;
        p = close + 7;
    }
}

// A process id field in hex, as "0x1d48" or "1d48" (the form differs between Windows versions and events).
static int same_pid(const char *s, uint32_t pid) {
    char *end;
    unsigned long v = strtoul(s, &end, 16);   // strtoul skips a leading 0x itself in base 16
    return *s && !*end && v == pid;
}

static int evt_has_path(const char *s) { return strchr(s, '\\') || strchr(s, '/') || strchr(s, ':'); }

int plat_crash_records(uint32_t pid, int64_t from, int64_t to, void (*line)(const char *text, void *ctx), void *ctx) {
    HMODULE m = LoadLibraryW(L"wevtapi.dll");
    if (!m) return -1;
    int found = -1;
    HANDLE r = NULL;
    enum { WXML = 32768, XML = 65536 };   // an event's XML is a few KB; once per start, so from the heap
    wchar_t *wxml = malloc(WXML * sizeof *wxml);
    char *xml = malloc(XML);
    EvtQueryFn q = (EvtQueryFn)(void *)GetProcAddress(m, "EvtQuery");
    EvtNextFn next = (EvtNextFn)(void *)GetProcAddress(m, "EvtNext");
    EvtRenderFn render = (EvtRenderFn)(void *)GetProcAddress(m, "EvtRender");
    EvtCloseFn close = (EvtCloseFn)(void *)GetProcAddress(m, "EvtClose");
    struct tm a, b;
    if (!q || !next || !render || !close || !wxml || !xml || !plat_gmtime(from, &a) || !plat_gmtime(to, &b)) goto done;
    wchar_t xpath[400];
    swprintf(xpath, 400,
             L"*[System[(EventID=1000 or EventID=1001 or EventID=1002) and TimeCreated[@SystemTime>='%04d-%02d-%02dT"
             L"%02d:%02d:%02d.000Z' and @SystemTime<='%04d-%02d-%02dT%02d:%02d:%02d.999Z']]]",
             a.tm_year + 1900, a.tm_mon + 1, a.tm_mday, a.tm_hour, a.tm_min, a.tm_sec, b.tm_year + 1900, b.tm_mon + 1,
             b.tm_mday, b.tm_hour, b.tm_min, b.tm_sec);
    r = q(NULL, L"Application", xpath, 0x1 /* EvtQueryChannelPath */);
    if (!r) goto done;
    found = 0;
    wchar_t exe_w[WPATH];
    char exe[260] = "xcx.exe";
    if (GetModuleFileNameW(NULL, exe_w, WPATH)) {
        const wchar_t *base = wcsrchr(exe_w, L'\\');
        WideCharToMultiByte(CP_UTF8, 0, base ? base + 1 : exe_w, -1, exe, sizeof exe, NULL, NULL);
    }
    // event 1000's report id (one per crash of that process) and the 1001 records waiting to be matched to one
    char rids[4][64];
    int nrid = 0, npend = 0;
    static struct { char text[1024], rid[64]; } pend[8];
    HANDLE ev[16];
    DWORD got = 0;
    while (next(r, 16, ev, 2000, 0, &got) && got) {
        for (DWORD i = 0; i < got; i++) {
            DWORD used = 0, props = 0;
            int ok = render(NULL, ev[i], 1 /* EvtRenderEventXml */, WXML * sizeof *wxml, wxml, &used, &props);
            close(ev[i]);
            if (!ok || !WideCharToMultiByte(CP_UTF8, 0, wxml, -1, xml, XML, NULL, NULL)) continue;
            const char *idp = strstr(xml, "<EventID");
            idp = idp ? strchr(idp, '>') : NULL;
            int id = idp ? atoi(idp + 1) : 0;
            const char *tp = strstr(xml, "SystemTime='");
            char when[24] = "?";
            if (tp) snprintf(when, sizeof when, "%.19s", tp + 12);
            char d[20][128], text[1024];
            evt_data(xml, d, 20);
            if (id == 1000 && !_stricmp(d[0], exe) && same_pid(d[8], pid)) {
                // AppName, AppVersion, AppTimeStamp, ModuleName, ModuleVersion, ModuleTimeStamp, ExceptionCode,
                // FaultingOffset, ProcessId, ProcessCreationTime, AppPath, ModulePath, IntegratorReportId, ...
                snprintf(text, sizeof text, "Application Error (event 1000) at %s UTC: exception 0x%s in %s %s at offset %s",
                         when, d[6], evt_has_path(d[3]) ? "?" : d[3], d[4], d[7]);
                if (nrid < 4 && d[12][0]) snprintf(rids[nrid++], sizeof rids[0], "%s", d[12]);
            } else if (id == 1002 && !_stricmp(d[0], exe) && same_pid(d[2], pid)) {
                // AppName, AppVersion, ProcessId, StartTime, TerminationTime, AppPath, ReportId, ...
                snprintf(text, sizeof text, "Application Hang (event 1002) at %s UTC: the window stopped responding and "
                         "was closed", when);
                if (nrid < 4 && d[6][0]) snprintf(rids[nrid++], sizeof rids[0], "%s", d[6]);
            } else if (id == 1001 && !_stricmp(d[5], exe) && npend < 8 && d[19][0]) {
                // Bucket, BucketType, EventName, Response, CabId, P1 (the application) .. P10, ..., ReportId (19). It
                // names no process: kept for its 1000's IntegratorReportId, which names the same report.
                int n = snprintf(pend[npend].text, sizeof pend[0].text, "Windows Error Reporting (event 1001) at %s UTC: %s",
                                 when, d[2]);
                for (int k = 6; k < 13 && n < (int)sizeof pend[0].text - 140; k++)   // P2-P8; paths left out
                    if (d[k][0] && !evt_has_path(d[k]))
                        n += snprintf(pend[npend].text + n, sizeof pend[0].text - (size_t)n, ", P%d %s", k - 4, d[k]);
                snprintf(pend[npend++].rid, sizeof pend[0].rid, "%s", d[19]);
                continue;
            } else {
                continue;
            }
            line(text, ctx);
            found++;
        }
        got = 0;
    }
    for (int i = 0; i < npend; i++)
        for (int k = 0; k < nrid; k++)
            if (!_stricmp(pend[i].rid, rids[k])) {
                line(pend[i].text, ctx);
                found++;
                break;
            }
    close(r);
done:
    free(wxml);
    free(xml);
    FreeLibrary(m);
    return found;
}

static uint64_t ft64(FILETIME f) { return (uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime; }

uint64_t plat_process_cpu_ns(void) {
    FILETIME cr, ex, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &cr, &ex, &k, &u)) return 0;
    return (ft64(k) + ft64(u)) * 100;
}

uint64_t plat_process_uptime_ns(void) {
    FILETIME cr, ex, k, u, now;
    if (!GetProcessTimes(GetCurrentProcess(), &cr, &ex, &k, &u)) return 0;
    GetSystemTimeAsFileTime(&now);
    return ft64(now) > ft64(cr) ? (ft64(now) - ft64(cr)) * 100 : 0;
}

uint64_t plat_unix_time_ns(void) {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    return (ft64(now) - 116444736000000000ull) * 100;   // FILETIME counts 100 ns from 1601
}

void plat_local_time(struct tm *out) {
    time_t t = time(NULL);
    localtime_s(out, &t);
}

int plat_localtime(int64_t unix_s, struct tm *out) {
    time_t t = (time_t)unix_s;
    return !localtime_s(out, &t);
}

int plat_gmtime(int64_t unix_s, struct tm *out) {
    time_t t = (time_t)unix_s;
    return !gmtime_s(out, &t);
}

long plat_tz_west(void) {
    long west = 0;
    _tzset();
    _get_timezone(&west);
    return west;
}

int plat_run_self(const char *env_name, const char *env_value, char *out, size_t cap, uint32_t timeout_ms) {
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE rd, wr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = {.cb = sizeof si, .dwFlags = STARTF_USESTDHANDLES, .hStdInput = GetStdHandle(STD_INPUT_HANDLE),
                       .hStdOutput = wr, .hStdError = wr};
    PROCESS_INFORMATION pi;
    wchar_t *cmdline = _wcsdup(GetCommandLineW());
    SetEnvironmentVariableA(env_name, env_value);
    BOOL ok = cmdline && CreateProcessW(NULL, cmdline, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi);
    SetEnvironmentVariableA(env_name, NULL);
    free(cmdline);
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        return -1;
    }
    size_t len = 0;
    DWORD got;
    char sink[512];
    while (len + 1 < cap && ReadFile(rd, out + len, (DWORD)(cap - 1 - len), &got, NULL) && got) len += got;
    if (cap) out[len] = 0;
    while (ReadFile(rd, sink, sizeof sink, &got, NULL) && got) {}
    CloseHandle(rd);
    if (WaitForSingleObject(pi.hProcess, timeout_ms ? timeout_ms : INFINITE) != WAIT_OBJECT_0)
        TerminateProcess(pi.hProcess, 1), WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)code;
}

int plat_random(void *out, size_t n) {
    return BCryptGenRandom(NULL, out, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

// FILE_FLAG_OVERLAPPED handles: a read names its offset, and each thread waits on an event of its own, so concurrent
// reads on one handle do not share the file pointer or the event.
PlatFile *plat_file_open(const char *path) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return NULL;
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, NULL);
    return h == INVALID_HANDLE_VALUE ? NULL : (PlatFile *)h;
}

PlatFile *plat_file_open_shared(const char *path) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return NULL;
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, NULL);
    return h == INVALID_HANDLE_VALUE ? NULL : (PlatFile *)h;
}

PlatFile *plat_file_open_live(const char *path) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return NULL;
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, NULL);
    return h == INVALID_HANDLE_VALUE ? NULL : (PlatFile *)h;
}

PlatFile *plat_file_open_unbuffered(const char *path) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return NULL;
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED | FILE_FLAG_NO_BUFFERING, NULL);
    return h == INVALID_HANDLE_VALUE ? NULL : (PlatFile *)h;
}

void plat_file_close(PlatFile *f) {
    if (f) CloseHandle((HANDLE)f);
}

int64_t plat_file_pread(PlatFile *f, void *buf, uint32_t n, uint64_t off) {
    static __thread HANDLE ev;
    if (!ev && !(ev = CreateEventW(NULL, TRUE, FALSE, NULL))) return -1;
    OVERLAPPED ov = {.Offset = (DWORD)off, .OffsetHigh = (DWORD)(off >> 32), .hEvent = ev};
    DWORD got = 0;
    if (ReadFile((HANDLE)f, buf, n, &got, &ov)) return got;
    DWORD e = GetLastError();
    if (e == ERROR_IO_PENDING) {
        if (GetOverlappedResult((HANDLE)f, &ov, &got, TRUE)) return got;
        e = GetLastError();
    }
    return e == ERROR_HANDLE_EOF ? 0 : e == ERROR_NOACCESS ? -2 : -1;
}

int plat_file_id(PlatFile *f, PlatFileId *out) {
    BY_HANDLE_FILE_INFORMATION i;
    if (!GetFileInformationByHandle((HANDLE)f, &i)) return 0;
    *out = (PlatFileId){i.dwVolumeSerialNumber, (uint64_t)i.nFileIndexHigh << 32 | i.nFileIndexLow,
                        (uint64_t)i.nFileSizeHigh << 32 | i.nFileSizeLow,
                        (uint64_t)i.ftLastWriteTime.dwHighDateTime << 32 | i.ftLastWriteTime.dwLowDateTime,
                        (uint64_t)i.ftCreationTime.dwHighDateTime << 32 | i.ftCreationTime.dwLowDateTime};
    return 1;
}

const void *plat_file_map(PlatFile *f) {
    HANDLE map = CreateFileMappingW((HANDLE)f, NULL, PAGE_READONLY, 0, 0, NULL);
    const void *v = map ? MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0) : NULL;
    if (map) CloseHandle(map);   // the view keeps the mapping alive
    return v;
}

static _Thread_local DWORD fs_os_error;

unsigned plat_fs_os_error(void) { return fs_os_error; }

static int fs_err(DWORD e) {
    fs_os_error = e;
    switch (e) {
    case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: case ERROR_DIRECTORY: return PLAT_FS_NOT_FOUND;
    case ERROR_FILE_EXISTS: case ERROR_ALREADY_EXISTS: return PLAT_FS_EXISTS;
    case ERROR_DIR_NOT_EMPTY: return PLAT_FS_NOT_EMPTY;
    case ERROR_ACCESS_DENIED: case ERROR_SHARING_VIOLATION: return PLAT_FS_BUSY;
    default: return PLAT_FS_ERROR;
    }
}

int plat_fs_kind(const char *path) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return PLAT_FS_MISSING;
    DWORD a = GetFileAttributesW(w);
    if (a == INVALID_FILE_ATTRIBUTES) return PLAT_FS_MISSING;
    return a & FILE_ATTRIBUTE_REPARSE_POINT ? PLAT_FS_LINK : a & FILE_ATTRIBUTE_DIRECTORY ? PLAT_FS_DIR : PLAT_FS_FILE;
}

int plat_fs_mkdir(const char *path) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return PLAT_FS_ERROR;
    return CreateDirectoryW(w, NULL) ? PLAT_FS_OK : fs_err(GetLastError());
}

int plat_fs_rmdir(const char *path) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return PLAT_FS_ERROR;
    return RemoveDirectoryW(w) ? PLAT_FS_OK : fs_err(GetLastError());
}

int plat_fs_unlink(const char *path) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return PLAT_FS_ERROR;
    DWORD a = GetFileAttributesW(w);
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_READONLY))
        SetFileAttributesW(w, a & ~(DWORD)FILE_ATTRIBUTE_READONLY);
    return DeleteFileW(w) ? PLAT_FS_OK : fs_err(GetLastError());
}

int plat_fs_rename(const char *from, const char *to, int durable) {
    wchar_t a[WPATH], b[WPATH];
    if (!widen(from, a, WPATH) || !widen(to, b, WPATH)) return PLAT_FS_ERROR;
    return MoveFileExW(a, b, durable ? MOVEFILE_WRITE_THROUGH : 0) ? PLAT_FS_OK : fs_err(GetLastError());
}

int plat_fs_replace(const char *from, const char *to) {
    wchar_t a[WPATH], b[WPATH];
    if (!widen(from, a, WPATH) || !widen(to, b, WPATH)) return PLAT_FS_ERROR;
    return MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ? PLAT_FS_OK : fs_err(GetLastError());
}

int plat_fs_link(const char *existing, const char *path) {
    wchar_t a[WPATH], b[WPATH];
    if (!widen(existing, a, WPATH) || !widen(path, b, WPATH)) return PLAT_FS_ERROR;
    return CreateHardLinkW(b, a, NULL) ? PLAT_FS_OK : fs_err(GetLastError());
}

int plat_fs_links(const char *path) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return 0;
    HANDLE f = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    BY_HANDLE_FILE_INFORMATION fi;
    int links = f != INVALID_HANDLE_VALUE && GetFileInformationByHandle(f, &fi) ? (int)fi.nNumberOfLinks : 0;
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    return links;
}

// NTFS journals directory entries; flushing the directory handle is as far as Windows goes.
void plat_fs_sync_dir(const char *path) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) return;
    HANDLE h = CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(h);
        CloseHandle(h);
    }
}

int plat_fs_list(const char *dir, int (*cb)(const char *name, int kind, uint64_t size, void *ctx), void *ctx) {
    wchar_t wd[WPATH], pat[WPATH + 4];
    if (!widen(dir, wd, WPATH)) return PLAT_FS_ERROR;
    swprintf(pat, WPATH + 4, L"%ls\\*", wd);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return fs_err(GetLastError());
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        char name[1024];
        if (!WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, sizeof name, NULL, NULL)) continue;
        DWORD a = fd.dwFileAttributes;
        int kind = a & FILE_ATTRIBUTE_REPARSE_POINT ? PLAT_FS_LINK : a & FILE_ATTRIBUTE_DIRECTORY ? PLAT_FS_DIR
                                                                                                   : PLAT_FS_FILE;
        if (!cb(name, kind, (uint64_t)fd.nFileSizeHigh << 32 | fd.nFileSizeLow, ctx)) break;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return PLAT_FS_OK;
}

int plat_fs_list_stat(const char *dir, int (*cb)(const char *name, int kind, uint64_t size, int64_t mtime_ns, void *ctx),
                      void *ctx) {
    wchar_t wd[WPATH], pat[WPATH + 4];
    if (!widen(dir, wd, WPATH)) return PLAT_FS_ERROR;
    swprintf(pat, WPATH + 4, L"%ls\\*", wd);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(pat, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return fs_err(GetLastError());
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        char name[1024];
        if (!WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, sizeof name, NULL, NULL)) continue;
        DWORD a = fd.dwFileAttributes;
        int kind = a & FILE_ATTRIBUTE_REPARSE_POINT ? PLAT_FS_LINK : a & FILE_ATTRIBUTE_DIRECTORY ? PLAT_FS_DIR
                                                                                                   : PLAT_FS_FILE;
        int64_t t = (int64_t)(((uint64_t)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime) * 100;
        if (!cb(name, kind, kind == PLAT_FS_FILE ? (uint64_t)fd.nFileSizeHigh << 32 | fd.nFileSizeLow : 0, t, ctx)) {
            FindClose(h);
            return PLAT_FS_OK;
        }
    } while (FindNextFileW(h, &fd));
    DWORD e = GetLastError();
    FindClose(h);
    return e == ERROR_NO_MORE_FILES ? PLAT_FS_OK : fs_err(e);
}

int64_t plat_open_files_max(void) { return 0; }   // handles: no per-process limit a mod's files come near

static PlatFile *fs_open(const char *path, DWORD access, DWORD share, DWORD how, int *err) {
    wchar_t w[WPATH];
    if (!widen(path, w, WPATH)) {
        if (err) *err = PLAT_FS_ERROR;
        return NULL;
    }
    HANDLE h = CreateFileW(w, access, share, NULL, how, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        if (err) *err = fs_err(GetLastError());
        return NULL;
    }
    return (PlatFile *)h;
}

PlatFile *plat_fs_open(const char *path, int write, int *err) {
    return fs_open(path, GENERIC_READ | (write ? GENERIC_WRITE : 0),
                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, OPEN_EXISTING, err);
}

PlatFile *plat_fs_create(const char *path, int *err) { return fs_open(path, GENERIC_WRITE, 0, CREATE_NEW, err); }

int64_t plat_file_pwrite(PlatFile *f, const void *buf, uint32_t n, uint64_t off) {
    static __thread HANDLE ev;
    if (!ev && !(ev = CreateEventW(NULL, TRUE, FALSE, NULL))) return -1;
    OVERLAPPED ov = {.Offset = (DWORD)off, .OffsetHigh = (DWORD)(off >> 32), .hEvent = ev};
    DWORD put = 0;
    if (WriteFile((HANDLE)f, buf, n, &put, &ov)) return put;
    if (GetLastError() == ERROR_IO_PENDING && GetOverlappedResult((HANDLE)f, &ov, &put, TRUE)) return put;
    return -1;
}

int plat_file_set_size(PlatFile *f, uint64_t size) {
    FILE_END_OF_FILE_INFO eof = {.EndOfFile.QuadPart = (LONGLONG)size};
    return SetFileInformationByHandle((HANDLE)f, FileEndOfFileInfo, &eof, sizeof eof) ? PLAT_FS_OK
                                                                                      : fs_err(GetLastError());
}

int plat_file_fsync(PlatFile *f) { return FlushFileBuffers((HANDLE)f) != 0; }

// A byte far past any real end of file: Windows byte-range locks are mandatory, so the lock must not cover data.
#define FILE_LOCK_HIGH 0x7fffffffu

// Tried without waiting, then again after a yield or a 1 ms sleep until timeout_ms: a waiting request cannot be given
// up cleanly, and the holders keep the lock for one append. The handle is overlapped (fs_open), so a request a network
// redirector answers later (ERROR_IO_PENDING) is waited for here, with FAIL_IMMEDIATELY at once, before ov goes away.
int plat_file_lock(PlatFile *f, uint32_t timeout_ms) {
    static __thread HANDLE ev;
    if (!ev && !(ev = CreateEventW(NULL, TRUE, FALSE, NULL))) return PLAT_LOCK_TIMEOUT;
    uint64_t until = plat_now_ms() + timeout_ms;
    for (int tries = 0;; tries++) {
        OVERLAPPED ov = {.Offset = 0, .OffsetHigh = FILE_LOCK_HIGH, .hEvent = ev};
        DWORD n, e = 0;
        if (LockFileEx((HANDLE)f, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &ov)) return PLAT_LOCK_OK;
        e = GetLastError();
        if (e == ERROR_IO_PENDING) {
            if (GetOverlappedResult((HANDLE)f, &ov, &n, TRUE)) return PLAT_LOCK_OK;
            e = GetLastError();
        }
        if (e == ERROR_NOT_SUPPORTED || e == ERROR_INVALID_FUNCTION) return PLAT_LOCK_NONE;
        if (e != ERROR_LOCK_VIOLATION || plat_now_ms() >= until) return PLAT_LOCK_TIMEOUT;
        if (tries < 16) SwitchToThread();
        else Sleep(1);
    }
}

void plat_file_unlock(PlatFile *f) {
    OVERLAPPED ov = {.Offset = 0, .OffsetHigh = FILE_LOCK_HIGH};
    UnlockFileEx((HANDLE)f, 0, 1, 0, &ov);
}

int plat_downloads_dir(char *out, size_t cap) {
    static const GUID downloads = {0x374de290, 0x123f, 0x4565, {0x91, 0x64, 0x39, 0xc4, 0x92, 0x5e, 0x46, 0x7b}};   // FOLDERID_Downloads
    typedef HRESULT(WINAPI *KnownFolderFn)(const GUID *, DWORD, HANDLE, PWSTR *);
    typedef void(WINAPI *TaskMemFreeFn)(LPVOID);
    if (cap) out[0] = 0;
    HMODULE shell = LoadLibraryExW(L"shell32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32), ole = LoadLibraryExW(L"ole32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    KnownFolderFn get = shell ? (KnownFolderFn)(void *)GetProcAddress(shell, "SHGetKnownFolderPath") : NULL;
    TaskMemFreeFn give_back = ole ? (TaskMemFreeFn)(void *)GetProcAddress(ole, "CoTaskMemFree") : NULL;
    PWSTR w = NULL;
    int ok = 0;
    if (get && give_back) {
        // 0x4000: KF_FLAG_DONT_VERIFY, no wait for a network drive that is away
        ok = SUCCEEDED(get(&downloads, 0x4000, NULL, &w)) && w && WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL) > 1;
        give_back(w);
    }
    if (!ok && cap) out[0] = 0;
    if (ole) FreeLibrary(ole);
    if (shell) FreeLibrary(shell);
    return ok;
}

int plat_temp_dir(char *out, size_t cap) {
    wchar_t w[MAX_PATH + 1];
    DWORD n = GetTempPathW(MAX_PATH + 1, w);
    if (!n || n > MAX_PATH) return 0;
    while (n && (w[n - 1] == L'\\' || w[n - 1] == L'/')) w[--n] = 0;
    return WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL) != 0;
}

uintptr_t plat_exe_base(void) { return (uintptr_t)GetModuleHandleW(NULL); }

int plat_module_of(uintptr_t addr, char *name, size_t cap, uintptr_t *base) {
    HMODULE m = NULL;
    wchar_t w[WPATH];
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)addr, &m) ||
        !m || !GetModuleFileNameW(m, w, WPATH))
        return 0;
    const wchar_t *n = wcsrchr(w, L'\\') ? wcsrchr(w, L'\\') + 1 : w;
    *base = (uintptr_t)m;
    return WideCharToMultiByte(CP_UTF8, 0, n, -1, name, (int)cap, NULL, NULL) != 0;
}

int plat_exe_path(char *out, size_t cap) {
    wchar_t w[WPATH];
    DWORD n = GetModuleFileNameW(NULL, w, WPATH);
    if (!n || n >= WPATH) return 0;
    return WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL) != 0;
}

size_t plat_getenv(const char *name, char *out, size_t cap) {
    wchar_t wn[256], v[WPATH];
    if (!widen(name, wn, 256)) return 0;
    DWORD n = GetEnvironmentVariableW(wn, v, WPATH);
    if (!n || n >= WPATH) return 0;
    int m = WideCharToMultiByte(CP_UTF8, 0, v, -1, out, (int)cap, NULL, NULL);
    return m ? (size_t)m - 1 : 0;
}

uint32_t plat_thread_id(void) { return GetCurrentThreadId(); }

static void narrow(const wchar_t *w, char *out, size_t cap) {
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL)) out[0] = 0;
}

void plat_identity(PlatIdentity *o) {
    memset(o, 0, sizeof *o);
    wchar_t w[WPATH];
    DWORD n = 256;
    if (GetUserNameW(w, &n)) narrow(w, o->user, sizeof o->user);
    // the display name of the account (a Microsoft account's full name); secur32 loaded here, as nothing else needs it
    typedef BOOLEAN (WINAPI *UserNameEx)(int format, wchar_t *name, ULONG *size);
    void *sec = plat_lib_open("secur32.dll");
    UserNameEx ex = sec ? (UserNameEx)plat_lib_sym(sec, "GetUserNameExW") : NULL;
    ULONG un = WPATH;
    if (ex && ex(3 /* NameDisplay */, w, &un)) narrow(w, o->full_name, sizeof o->full_name);
    n = WPATH;
    if (GetComputerNameExW(ComputerNameNetBIOS, w, &n)) narrow(w, o->computer, sizeof o->computer);
    n = WPATH;
    if (GetComputerNameExW(ComputerNameDnsHostname, w, &n)) narrow(w, o->host, sizeof o->host);
    n = GetEnvironmentVariableW(L"USERPROFILE", w, WPATH);
    if (n && n < WPATH) {
        narrow(w, o->home, sizeof o->home);
        wchar_t s[WPATH];
        DWORD k = GetShortPathNameW(w, s, WPATH);
        if (k && k < WPATH && wcscmp(s, w)) narrow(s, o->home_short, sizeof o->home_short);
    }
}

uint32_t plat_char_lower(uint32_t cp) {
    if (cp < 0x80) return cp >= 'A' && cp <= 'Z' ? cp + 32 : cp;
    if (cp >= 0x10000) return cp;   // outside the BMP: as it is
    static uint16_t memo[65536];    // 0: not asked yet; a benign race writes the same value
    uint16_t m = __atomic_load_n(&memo[cp], __ATOMIC_RELAXED);
    if (m) return m;
    wchar_t in = (wchar_t)cp, out = 0;
    if ((cp >= 0xd800 && cp < 0xe000) ||
        LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, &in, 1, &out, 1, NULL, NULL, 0) != 1)
        out = in;
    __atomic_store_n(&memo[cp], (uint16_t)out, __ATOMIC_RELAXED);
    return out;
}

const char *plat_ui_language(void) {
    static char tag[LOCALE_NAME_MAX_LENGTH];
    static int done;
    if (!done) {
        wchar_t w[LOCALE_NAME_MAX_LENGTH];
        LCID lcid = GetUserDefaultUILanguage();
        int n = LCIDToLocaleName(lcid, w, LOCALE_NAME_MAX_LENGTH, 0);
        if (n <= 0 || !WideCharToMultiByte(CP_UTF8, 0, w, -1, tag, sizeof tag, NULL, NULL)) tag[0] = 0;
        done = 1;
    }
    return tag;
}

const char *plat_user_locale(void) {
    static char tag[LOCALE_NAME_MAX_LENGTH];
    static int done;
    if (!done) {
        wchar_t w[LOCALE_NAME_MAX_LENGTH];
        size_t i = 0;
        if (GetUserDefaultLocaleName(w, LOCALE_NAME_MAX_LENGTH))
            for (; w[i] && w[i] < 0x80 && i + 1 < sizeof tag; i++) tag[i] = (char)w[i];
        tag[i] = 0;
        done = 1;
    }
    return tag;
}

int plat_font_path(const char *lang, char *out, size_t cap, int use_fontconfig, int *face) {
    (void)use_fontconfig;
    *face = 0;
    static const struct { const char *lang; const wchar_t *files[3]; } fonts[] = {
        {"ja", {L"YuGothM.ttc", L"meiryo.ttc", L"msgothic.ttc"}},
        {"ko", {L"malgun.ttf", L"gulim.ttc", NULL}},
        {"zh-Hans", {L"msyh.ttc", L"simsun.ttc", NULL}},
        {"zh-Hant", {L"msjh.ttc", L"mingliu.ttc", NULL}},
    };
    wchar_t dir[MAX_PATH], w[WPATH];
    UINT n = GetWindowsDirectoryW(dir, MAX_PATH);
    if (!n || n >= MAX_PATH) return 0;
    for (size_t i = 0; i < sizeof fonts / sizeof *fonts; i++) {
        if (strcmp(fonts[i].lang, lang)) continue;
        for (int k = 0; k < 3 && fonts[i].files[k]; k++) {
            swprintf(w, WPATH, L"%ls\\Fonts\\%ls", dir, fonts[i].files[k]);
            DWORD a = GetFileAttributesW(w);
            if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY))
                return WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL) != 0;
        }
    }
    return 0;
}

int plat_os_version(char *out, size_t cap) {
    // GetVersionEx reports the version the manifest asks for; ntdll's RtlGetVersion the real one
    typedef LONG(WINAPI * RtlGetVersion_t)(OSVERSIONINFOW *);
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    RtlGetVersion_t get = nt ? (RtlGetVersion_t)(void *)GetProcAddress(nt, "RtlGetVersion") : NULL;
    OSVERSIONINFOW v = {.dwOSVersionInfoSize = sizeof v};
    if (!get || get(&v) != 0) return 0;
    DWORD ubr = 0, size = sizeof ubr;   // the update build revision, the number after the build
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"UBR", RRF_RT_REG_DWORD,
                     NULL, &ubr, &size) != ERROR_SUCCESS)
        ubr = 0;
    snprintf(out, cap, ubr ? "Windows %lu.%lu.%lu.%lu" : "Windows %lu.%lu.%lu", v.dwMajorVersion, v.dwMinorVersion,
             v.dwBuildNumber, ubr);
    return 1;
}

int plat_stderr_path(char *out, size_t cap) {
    HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
    wchar_t w[WPATH];
    if (!h || h == INVALID_HANDLE_VALUE || GetFileType(h) != FILE_TYPE_DISK) return 0;
    DWORD n = GetFinalPathNameByHandleW(h, w, WPATH, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!n || n >= WPATH) return 0;
    const wchar_t *p = wcsncmp(w, L"\\\\?\\", 4) ? w : w + 4;   // the \\?\ prefix
    return WideCharToMultiByte(CP_UTF8, 0, p, -1, out, (int)cap, NULL, NULL) != 0;
}

// ---- desktop

int plat_clipboard_set(const char *utf8) {
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    if (n <= 0) return 0;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)n * sizeof(wchar_t));
    if (!mem) return 0;
    wchar_t *w = GlobalLock(mem);
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, n);
    GlobalUnlock(mem);
    // A clipboard opened without a window gets no owner, and SetClipboardData may then fail: a message-only window of
    // the calling thread owns it for the call.
    HWND owner = CreateWindowExW(0, L"STATIC", NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
    int ok = 0;
    if (OpenClipboard(owner)) {
        ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, mem) != NULL;
        CloseClipboard();
    }
    if (owner) DestroyWindow(owner);
    if (!ok) GlobalFree(mem);   // after a successful SetClipboardData the system owns it
    return ok;
}

// Opens a folder or a link (arg: its UTF-16 text, freed here) through the shell. ShellExecuteW may hand the request to
// COM objects (a shell extension, a browser's protocol handler), so Microsoft asks for COM on the calling thread first,
// apartment-threaded with OLE1 DDE off. ole32 is looked up at run time: the runtime and the tests that build this file
// then need no extra library to link.
typedef HRESULT(WINAPI *CoInitializeExFn)(LPVOID, DWORD);
typedef void(WINAPI *CoUninitializeFn)(void);
static DWORD WINAPI shell_open_main(void *arg) {
    HMODULE ole = LoadLibraryExW(L"ole32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    CoInitializeExFn init = ole ? (CoInitializeExFn)(void *)GetProcAddress(ole, "CoInitializeEx") : NULL;
    CoUninitializeFn uninit = ole ? (CoUninitializeFn)(void *)GetProcAddress(ole, "CoUninitialize") : NULL;
    HRESULT hr = init ? init(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE) : E_FAIL;
    ShellExecuteW(NULL, L"open", arg, NULL, NULL, SW_SHOWNORMAL);
    if (SUCCEEDED(hr) && uninit) uninit();
    if (ole) FreeLibrary(ole);
    free(arg);
    return 0;
}

int plat_open_folder(const char *path) {
    wchar_t *w = malloc(WPATH * sizeof *w);
    if (!w || !widen(path, w, WPATH)) return free(w), 0;
    DWORD a = GetFileAttributesW(w);
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY)) return free(w), 0;
    // the shell can take a while to answer: not on the caller's thread (the present path)
    HANDLE t = CreateThread(NULL, 0, shell_open_main, w, 0, NULL);
    if (!t) return free(w), 0;
    CloseHandle(t);
    return 1;
}

int plat_left_shift_down(void) { return (GetAsyncKeyState(VK_LSHIFT) & 0x8000) != 0; }

// A link the menu offers (the update window's Release page): https only, opened by the shell on a thread of its own
// as the folder is.
int plat_open_url(const char *url) {
    if (strncmp(url, "https://", 8)) return 0;
    wchar_t *w = malloc(WPATH * sizeof *w);
    if (!w || !widen(url, w, WPATH)) return free(w), 0;
    HANDLE t = CreateThread(NULL, 0, shell_open_main, w, 0, NULL);
    if (!t) return free(w), 0;
    CloseHandle(t);
    return 1;
}

// ---- dynamic libraries

void *plat_lib_open(const char *name) {
    wchar_t w[WPATH];
    if (!widen(name, w, WPATH)) return NULL;
    int bare = !wcschr(w, L'\\') && !wcschr(w, L'/');
    return (void *)LoadLibraryExW(w, NULL, bare ? LOAD_LIBRARY_SEARCH_SYSTEM32 : 0);
}

void *plat_lib_sym(void *lib, const char *name) { return lib ? (void *)GetProcAddress((HMODULE)lib, name) : NULL; }
void plat_lib_close(void *lib) { if (lib) FreeLibrary((HMODULE)lib); }
int plat_lib_path(void *lib, char *out, size_t cap) {
    wchar_t w[WPATH];
    DWORD n = lib ? GetModuleFileNameW((HMODULE)lib, w, WPATH) : 0;
    if (!n || n >= WPATH) return 0;
    return WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL) != 0;
}

// ---- machine load: GetSystemTimes for the CPU, PDH (pdh.dll, loaded on first use) for the thermal zones and the GPU
// engine and adapter memory counters that Task Manager reads.

typedef PDH_STATUS(WINAPI *PdhOpenQueryW_t)(LPCWSTR, DWORD_PTR, PDH_HQUERY *);
typedef PDH_STATUS(WINAPI *PdhAddEnglishCounterW_t)(PDH_HQUERY, LPCWSTR, DWORD_PTR, PDH_HCOUNTER *);
typedef PDH_STATUS(WINAPI *PdhCollectQueryData_t)(PDH_HQUERY);
typedef PDH_STATUS(WINAPI *PdhGetFormattedCounterArrayW_t)(PDH_HCOUNTER, DWORD, LPDWORD, LPDWORD,
                                                           PPDH_FMT_COUNTERVALUE_ITEM_W);
typedef PDH_STATUS(WINAPI *PdhCloseQuery_t)(PDH_HQUERY);
static struct {
    INIT_ONCE once;
    PdhOpenQueryW_t open;
    PdhAddEnglishCounterW_t add;
    PdhCollectQueryData_t collect;
    PdhGetFormattedCounterArrayW_t get;
    PdhCloseQuery_t close;
} pdh = {INIT_ONCE_STATIC_INIT};

static BOOL CALLBACK pdh_load(INIT_ONCE *o, void *p, void **c) {
    (void)o, (void)p, (void)c;
    HMODULE l = plat_lib_open("pdh.dll");
    if (!l) return TRUE;
    pdh.add = (PdhAddEnglishCounterW_t)(void *)GetProcAddress(l, "PdhAddEnglishCounterW");
    pdh.collect = (PdhCollectQueryData_t)(void *)GetProcAddress(l, "PdhCollectQueryData");
    pdh.get = (PdhGetFormattedCounterArrayW_t)(void *)GetProcAddress(l, "PdhGetFormattedCounterArrayW");
    pdh.close = (PdhCloseQuery_t)(void *)GetProcAddress(l, "PdhCloseQuery");
    PdhOpenQueryW_t open = (PdhOpenQueryW_t)(void *)GetProcAddress(l, "PdhOpenQueryW");
    if (pdh.add && pdh.collect && pdh.get && pdh.close) pdh.open = open;   // open set: all of them are there
    return TRUE;
}

// One PDH query with its wildcard counters ("\Object(*)\Counter"). A query whose open failed stays NULL.
typedef struct { PDH_HQUERY q; PDH_HCOUNTER c[2]; } PdhQuery;

static void pdh_query(PdhQuery *pq, const wchar_t *c0, const wchar_t *c1) {
    InitOnceExecuteOnce(&pdh.once, pdh_load, NULL, NULL);
    pq->q = NULL;
    if (!pdh.open || pdh.open(NULL, 0, &pq->q) != ERROR_SUCCESS) {
        pq->q = NULL;
        return;
    }
    if (pdh.add(pq->q, c0, 0, &pq->c[0]) != ERROR_SUCCESS) pq->c[0] = NULL;
    if (!c1 || pdh.add(pq->q, c1, 0, &pq->c[1]) != ERROR_SUCCESS) pq->c[1] = NULL;
    if (!pq->c[0] && !pq->c[1]) {
        pdh.close(pq->q);
        pq->q = NULL;
    }
}

// The counter's instances as a malloc'd array (free it), *count of them; NULL when there is no valid data yet (a rate
// counter needs two collections).
static PDH_FMT_COUNTERVALUE_ITEM_W *pdh_items(PDH_HCOUNTER c, DWORD *count) {
    DWORD size = 0;
    *count = 0;
    if (!c || pdh.get(c, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &size, count, NULL) != PDH_MORE_DATA || !size) return NULL;
    PDH_FMT_COUNTERVALUE_ITEM_W *items = malloc(size);
    if (items && pdh.get(c, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &size, count, items) == ERROR_SUCCESS) return items;
    free(items);
    *count = 0;
    return NULL;
}

struct PlatLoad {
    uint64_t idle, kernel, user, proc;   // the previous call's times; kernel 0 before the first
    PdhQuery thermal, gpu;               // gpu: engine utilisation, adapter dedicated memory
    wchar_t luid[40];                    // "luid_0x<high>_0x<low>" of the adapter, lower case; empty for any
};

PlatLoad *plat_load_open(const uint8_t *gpu_luid) {
    PlatLoad *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    if (gpu_luid) {   // Vulkan's deviceLUID is the LUID struct's memory: LowPart, then HighPart
        uint32_t lo, hi;
        memcpy(&lo, gpu_luid, 4);
        memcpy(&hi, gpu_luid + 4, 4);
        swprintf(l->luid, sizeof l->luid / sizeof *l->luid, L"luid_0x%08x_0x%08x", hi, lo);
    }
    pdh_query(&l->thermal, L"\\Thermal Zone Information(*)\\Temperature", NULL);
    pdh_query(&l->gpu, L"\\GPU Engine(*)\\Utilization Percentage", L"\\GPU Adapter Memory(*)\\Dedicated Usage");
    return l;
}

void plat_load_close(PlatLoad *l) {
    if (!l) return;
    if (l->thermal.q) pdh.close(l->thermal.q);
    if (l->gpu.q) pdh.close(l->gpu.q);
    free(l);
}

void plat_cpu_load(PlatLoad *l, float *total_pct, float *proc_pct, float *temp_c) {
    *total_pct = *proc_pct = *temp_c = -1;
    if (!l) return;
    FILETIME idle, kern, user, cr, ex, pk, pu;
    if (GetSystemTimes(&idle, &kern, &user) && GetProcessTimes(GetCurrentProcess(), &cr, &ex, &pk, &pu)) {
        uint64_t i = ft64(idle), k = ft64(kern), u = ft64(user), p = ft64(pk) + ft64(pu);
        uint64_t total = (k - l->kernel) + (u - l->user);   // kernel time includes idle time
        if (l->kernel && total) {
            *total_pct = 100.0f * (float)(total - (i - l->idle)) / (float)total;
            *proc_pct = 100.0f * (float)(p - l->proc) / (float)total;
        }
        l->idle = i, l->kernel = k, l->user = u, l->proc = p;
    }
    // the firmware's ACPI zones, near the CPU on most boards; the exact package temperature needs a kernel driver
    DWORD n;
    PDH_FMT_COUNTERVALUE_ITEM_W *it;
    if (l->thermal.q && pdh.collect(l->thermal.q) == ERROR_SUCCESS && (it = pdh_items(l->thermal.c[0], &n))) {
        for (DWORD i = 0; i < n; i++) {   // the hottest zone, in kelvin
            double c = it[i].FmtValue.doubleValue - 273.15;
            if (it[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA && c > *temp_c && c < 150) *temp_c = (float)c;
        }
        free(it);
    }
}

// The adapter part of an instance name, "luid_0x..._0x...", lower case, into out (40 wide characters).
static void inst_luid(const wchar_t *name, wchar_t *out) {
    const wchar_t *p = wcsstr(name, L"luid_");
    size_t n = 0;
    while (p && p[n] && n < 26 && n < 39) out[n] = (wchar_t)towlower(p[n]), n++;   // luid_0x%08x_0x%08x: 26
    out[n] = 0;
}

void plat_gpu_load(PlatLoad *l, float *load_pct, float *game_pct, float *vram_used_mb) {
    *load_pct = *game_pct = *vram_used_mb = -1;
    if (!l || !l->gpu.q || pdh.collect(l->gpu.q) != ERROR_SUCCESS) return;
    // Engine instances: "pid_<n>_luid_0x.._0x.._phys_<n>_eng_<n>_engtype_<type>". Per adapter and engine type the
    // processes' shares add up; the load is the busiest engine type. game: the same over this process's instances, so
    // other processes' work (the compositor's, another game's) shows apart from the game's.
    enum { TYPES = 32 };
    struct { wchar_t luid[40], type[32]; double sum, game; } t[TYPES];
    int nt = 0;
    wchar_t self[24];
    int self_n = swprintf(self, sizeof self / sizeof *self, L"pid_%lu_", (unsigned long)GetCurrentProcessId());
    DWORD n;
    PDH_FMT_COUNTERVALUE_ITEM_W *it = pdh_items(l->gpu.c[0], &n);
    for (DWORD i = 0; it && i < n; i++) {
        if (it[i].FmtValue.CStatus != PDH_CSTATUS_VALID_DATA) continue;
        wchar_t lu[40];
        inst_luid(it[i].szName, lu);
        if (l->luid[0] && wcscmp(lu, l->luid)) continue;
        const wchar_t *ty = wcsstr(it[i].szName, L"engtype_");
        ty = ty ? ty + 8 : L"";
        int k = 0;
        while (k < nt && (wcscmp(t[k].luid, lu) || wcsncmp(t[k].type, ty, 31))) k++;
        if (k == nt) {
            if (nt == TYPES) continue;
            wcscpy(t[k].luid, lu);
            wcsncpy(t[k].type, ty, 31);
            t[k].type[31] = 0;
            t[k].sum = t[k].game = 0;
            nt++;
        }
        t[k].sum += it[i].FmtValue.doubleValue;
        if (self_n > 0 && !wcsncmp(it[i].szName, self, (size_t)self_n)) t[k].game += it[i].FmtValue.doubleValue;
    }
    free(it);
    for (int k = 0; k < nt; k++) {
        if (t[k].sum > *load_pct) *load_pct = (float)(t[k].sum > 100 ? 100 : t[k].sum);
        if (t[k].game > *game_pct) *game_pct = (float)(t[k].game > 100 ? 100 : t[k].game);
    }
    // Adapter memory instances: "luid_0x.._0x.._phys_<n>", bytes. Without a LUID: the adapter that uses the most.
    it = pdh_items(l->gpu.c[1], &n);
    double sum = 0, best = -1;
    for (DWORD i = 0; it && i < n; i++) {
        if (it[i].FmtValue.CStatus != PDH_CSTATUS_VALID_DATA) continue;
        wchar_t lu[40];
        inst_luid(it[i].szName, lu);
        if (l->luid[0] ? !wcscmp(lu, l->luid) : 0) sum += it[i].FmtValue.doubleValue;
        if (it[i].FmtValue.doubleValue > best) best = it[i].FmtValue.doubleValue;
    }
    if (it && (l->luid[0] ? sum > 0 : best >= 0)) *vram_used_mb = (float)((l->luid[0] ? sum : best) / 1048576.0);
    free(it);
}

uint64_t plat_memory_available(uint64_t *commit) {
    MEMORYSTATUSEX ms = {.dwLength = sizeof ms};
    *commit = 0;
    if (!GlobalMemoryStatusEx(&ms)) return 0;
    uint64_t left = ms.ullAvailPageFile;
    // A launcher can cap this process below what GlobalMemoryStatusEx reports for the system.
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION job;
    if (QueryInformationJobObject(NULL, JobObjectExtendedLimitInformation, &job, sizeof job, NULL) &&
        (job.BasicLimitInformation.LimitFlags & JOB_OBJECT_LIMIT_PROCESS_MEMORY)) {
        PROCESS_MEMORY_COUNTERS_EX pm;
        if (!GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pm, sizeof pm)) return 0;
        uint64_t cap = job.ProcessMemoryLimit > pm.PrivateUsage ? job.ProcessMemoryLimit - pm.PrivateUsage : 0;
        if (cap < left) left = cap;
    }
    *commit = left;
    return ms.ullAvailPhys;
}

void plat_mem_info(float *used_mb, float *total_mb, float *proc_mb) {
    *used_mb = *total_mb = *proc_mb = -1;
    MEMORYSTATUSEX ms = {.dwLength = sizeof ms};
    if (GlobalMemoryStatusEx(&ms)) {
        *total_mb = (float)(ms.ullTotalPhys >> 20);
        *used_mb = (float)((ms.ullTotalPhys - ms.ullAvailPhys) >> 20);
    }
    PROCESS_MEMORY_COUNTERS pmc;
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc)) *proc_mb = (float)(pmc.WorkingSetSize >> 20);
}

void plat_process_memory(uint64_t *resident, uint64_t *private_bytes) {
    PROCESS_MEMORY_COUNTERS_EX pm = {.cb = sizeof pm};
    *resident = *private_bytes = 0;
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pm, sizeof pm))
        *resident = pm.WorkingSetSize, *private_bytes = pm.PrivateUsage;
}

// ---- child processes

struct PlatChild {
    HANDLE proc, in, out;                                  // in: our write end, out: our read end
};

PlatChild *plat_child_start(const char *exe, const char *arg, uint32_t *err) {
    wchar_t we[WPATH], wa[256] = L"", cmd[WPATH + 300];
    if (err) *err = 0;
    if (!widen(exe, we, WPATH) || (arg && !widen(arg, wa, 256))) return NULL;
    swprintf(cmd, WPATH + 300, arg ? L"\"%ls\" %ls" : L"\"%ls\"", we, wa);
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE in_r, in_w, out_r, out_w;
    // Pipes are created and handed out one child at a time: a child started meanwhile would inherit the other pipe
    // ends and keep them open after their owner closed them.
    static SRWLOCK spawn = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&spawn);
    if (!CreatePipe(&in_r, &in_w, &sa, 0)) return ReleaseSRWLockExclusive(&spawn), NULL;
    if (!CreatePipe(&out_r, &out_w, &sa, 0)) {
        CloseHandle(in_r), CloseHandle(in_w);
        return ReleaseSRWLockExclusive(&spawn), NULL;
    }
    SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
    STARTUPINFOW si = {.cb = sizeof si, .dwFlags = STARTF_USESTDHANDLES, .hStdInput = in_r, .hStdOutput = out_w,
                       .hStdError = nul != INVALID_HANDLE_VALUE ? nul : out_w};
    PROCESS_INFORMATION pi;
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    DWORD e = GetLastError();
    CloseHandle(in_r);
    CloseHandle(out_w);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    ReleaseSRWLockExclusive(&spawn);
    if (!ok) {
        CloseHandle(in_w), CloseHandle(out_r);
        if (err) *err = e;
        return NULL;
    }
    CloseHandle(pi.hThread);
    PlatChild *c = malloc(sizeof *c);
    if (!c) {
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hProcess), CloseHandle(in_w), CloseHandle(out_r);
        return NULL;
    }
    c->proc = pi.hProcess, c->in = in_w, c->out = out_r;
    return c;
}

void plat_child_stop(PlatChild *c) {
    if (!c) return;
    CloseHandle(c->in);
    CloseHandle(c->out);
    TerminateProcess(c->proc, 1);
    WaitForSingleObject(c->proc, 5000);   // it is gone a moment later, and only then are the files it had open free to delete
    CloseHandle(c->proc);
    free(c);
}

void plat_child_kill(PlatChild *c) { TerminateProcess(c->proc, 1); }

// Nothing on Windows: its priority classes are strict, so a below-normal translator gets almost no CPU while the game
// and anything else keep the cores busy (the background pass ran about ten times slower on a loaded PC), and a game
// draw that needs the shader it holds would wait with it. The pass's own threads already run below the game's.
void plat_child_lower(PlatChild *c) { (void)c; }
int plat_child_lowers(void) { return 0; }

int plat_child_finish(PlatChild *c, uint32_t ms) {
    if (!c) return -1;
    CloseHandle(c->in);
    DWORD code = (DWORD)-1;
    if (WaitForSingleObject(c->proc, ms) == WAIT_OBJECT_0) {
        GetExitCodeProcess(c->proc, &code);
    } else {
        TerminateProcess(c->proc, 1);
        WaitForSingleObject(c->proc, 5000);   // as in plat_child_stop
    }
    if (c->out != INVALID_HANDLE_VALUE) CloseHandle(c->out);
    CloseHandle(c->proc);
    free(c);
    return (int)code;
}

int plat_child_write(PlatChild *c, const void *data, size_t n) {
    DWORD put = 0;
    return WriteFile(c->in, data, (DWORD)n, &put, NULL) && put == n;
}

long plat_child_read(PlatChild *c, void *buf, size_t cap) {
    DWORD got = 0;
    if (!ReadFile(c->out, buf, (DWORD)cap, &got, NULL)) return -1;
    return (long)got;
}

// An anonymous pipe has no timed read: ask what is there, every 2 ms.
long plat_child_read_for(PlatChild *c, void *buf, size_t cap, uint32_t ms) {
    for (uint64_t end = GetTickCount64() + ms;;) {
        DWORD there = 0;
        if (!PeekNamedPipe(c->out, NULL, 0, NULL, &there, NULL)) return -1;   // closed, and all of it read
        if (there) return plat_child_read(c, buf, cap);
        if (GetTickCount64() >= end) return PLAT_CHILD_QUIET;
        Sleep(2);
    }
}

int plat_helper_process(uint64_t memory_bytes) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _setmode(0, _O_BINARY);
    _setmode(1, _O_BINARY);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY,
                                               .ProcessMemoryLimit = (SIZE_T)memory_bytes};
    HANDLE job = CreateJobObjectW(NULL, NULL);   // kept until the process ends
    return job && SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li) &&
           AssignProcessToJobObject(job, GetCurrentProcess());
}

// Appends one argument to a command line, quoted the way CommandLineToArgvW and the C runtime split it: backslashes
// count only before a quote, where they are doubled.
static size_t cmd_append(wchar_t *cmd, size_t at, size_t cap, const wchar_t *a) {
    int quote = !*a || wcspbrk(a, L" \t\"") != NULL;
    if (at && at < cap) cmd[at++] = L' ';
    if (quote && at < cap) cmd[at++] = L'"';
    for (const wchar_t *p = a;; p++) {
        size_t bs = 0;
        while (*p == L'\\') p++, bs++;
        size_t times = !*p ? (quote ? 2 * bs : bs) : *p == L'"' ? 2 * bs + 1 : bs;
        for (size_t i = 0; i < times && at < cap; i++) cmd[at++] = L'\\';
        if (!*p) break;
        if (at < cap) cmd[at++] = *p;
    }
    if (quote && at < cap) cmd[at++] = L'"';
    return at;
}

// plat_start_detached and plat_proc_start: the process handle into *proc when proc is given (else closed); low starts
// it at IDLE_PRIORITY_CLASS.
static int start_detached(const char *exe, const char *const *args, const char *cwd, int low, HANDLE *proc) {
    enum { CAP = 32768 };   // CreateProcessW's limit for a command line
    wchar_t *cmd = malloc(CAP * sizeof *cmd), wexe[WPATH], wcwd[WPATH], wa[WPATH];
    if (!cmd || !widen(exe, wexe, WPATH) || (cwd && !widen(cwd, wcwd, WPATH))) return free(cmd), 0;
    size_t at = cmd_append(cmd, 0, CAP, wexe);
    for (const char *const *a = args; a && *a; a++) {
        if (!widen(*a, wa, WPATH)) return free(cmd), 0;
        at = cmd_append(cmd, at, CAP, wa);
    }
    if (at >= CAP) return free(cmd), 0;
    cmd[at] = 0;
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    // CREATE_NO_WINDOW: a console program (python.exe) gets no console window; the game it starts makes its own window.
    // Out of the game's job first: a launcher's job that ends its processes when the game ends would end this one
    // too. A job that forbids leaving it refuses that (access denied); then it starts inside the job.
    DWORD flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | (low ? IDLE_PRIORITY_CLASS : 0);
    BOOL ok = CreateProcessW(wexe, cmd, NULL, NULL, FALSE, flags | CREATE_BREAKAWAY_FROM_JOB, NULL, cwd ? wcwd : NULL,
                             &si, &pi);
    if (!ok && GetLastError() == ERROR_ACCESS_DENIED)
        ok = CreateProcessW(wexe, cmd, NULL, NULL, FALSE, flags, NULL, cwd ? wcwd : NULL, &si, &pi);
    free(cmd);
    if (!ok) return 0;
    CloseHandle(pi.hThread);
    if (proc) *proc = pi.hProcess;
    else CloseHandle(pi.hProcess);
    return 1;
}

int plat_start_detached(const char *exe, const char *const *args, const char *cwd) {
    return start_detached(exe, args, cwd, 0, NULL);
}

struct PlatProc {
    HANDLE h;
};

PlatProc *plat_proc_start(const char *exe, const char *const *args, const char *cwd, int low) {
    PlatProc *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    if (!start_detached(exe, args, cwd, low, &p->h)) return free(p), NULL;
    return p;
}

int plat_proc_done(PlatProc *p, int *code) {
    if (WaitForSingleObject(p->h, 0) != WAIT_OBJECT_0) return 0;
    DWORD c = 1;
    GetExitCodeProcess(p->h, &c);
    // an exception or a kill ends a process with an NTSTATUS (0xC0000005 and the like): one plain failure code
    if (code) *code = c > 255 ? 255 : (int)c;
    return 1;
}

void plat_proc_free(PlatProc *p) {
    if (!p) return;
    CloseHandle(p->h);
    free(p);
}

int64_t plat_disk_free(const char *path) {
    wchar_t w[WPATH];
    ULARGE_INTEGER avail;
    if (!widen(path, w, WPATH) || !GetDiskFreeSpaceExW(w, &avail, NULL, NULL)) return -1;
    return (int64_t)avail.QuadPart;
}
