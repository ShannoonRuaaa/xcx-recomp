// Interface of the host runtime: guest memory, modules, kernel, IPC, file system and boot.
//
// Guest addresses are host addresses. Every guest-visible region lies below 2^39 (IPC buffer descriptors carry 39
// address bits). Fixed parts of the guest address map:
//   modules           MOD_<X>_BASE from layout.h, from 0x70_0000_0000
//   kernel region     RT_KERNEL_BASE, 256 MiB: TLR, TLS blocks, host objects the guest reads (mem_kernel_alloc)
//   host functions    RT_HOSTFN_BASE, 1 MiB, never accessible: synthetic addresses of host functions
// The stack, heap and alias regions are placed at start-up (mem_layout).
#pragma once
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "cpu.h"
#include "dispatch.h"

// ---- logging and results
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // "[host] <msg>\n" to the log, one write
// The log is stderr plus, in a game run, logs\xcx.log next to xcx.exe, unless stderr is a file that has the log
// (log_place.h, main.c log_open).
// rt_logf and rt_log_raw write to both without the prefix and the newline: crash reports, fatal errors, guest output.
void rt_logf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void rt_vlogf(const char *fmt, va_list ap);
void rt_log_raw(const char *p, size_t n);
const char *rt_log_path(void);                  // the log file, NULL when this run writes none
// The calling thread prefers the fast cores of a hybrid CPU (plat_thread_prefer_fast_cores) unless XCX_FAST_CORES=0.
// The guest threads, the present thread and the replay thread call it as they start; the shader and pipeline workers
// keep every core. The first call logs what it found.
void rt_fast_cores(void);
// Where a crash report goes: crash.txt beside the log (logs\crash.txt in a game run); NULL when unknown. main.c's
// crash handler and rt_fatal write it: the report of the log (the fault, the lifted function, guest registers and
// call chain, host frames) and the log's last lines before it. Each crash moves the earlier reports on to crash.1.txt ..
// crash.<RT_CRASH_KEEP - 1>.txt (the oldest is dropped).
const char *rt_crash_report_path(void);
int64_t rt_hung_before(void);   // main.c: when the run before this one started, if it hung until it was ended (run_marker.h), else 0
int64_t rt_run_start(void);     // main.c: when this one did, Unix seconds, as its run marker says; 0 without one
void rt_start_stopped(int is);  // main.c: this start shows no frame for so long that it must have hung (1), or goes on after all (0)
// boot.c: how far this start is, for the watch until the first frame. SHADERS: the wait for shaders, which may take minutes.
enum { START_MODS = 1, START_BOOT, START_SHADERS, START_GAME };
void rt_start_watch(void);      // begins it, at START_MODS
void rt_start_at(int phase);
int rt_second_copy(void);   // main.c: 1 when the game already ran in this folder as this one started
#define RT_CRASH_KEEP 8
// The path of the i-th report, newest first: 0 crash.txt, 1 crash.1.txt, ...; 0 when there is no crash folder.
int rt_crash_report_nth(int i, char *out, size_t cap);
// rt_fatal's report (main.c): msg, the guest state of the calling thread and its host frames, to the log and the crash
// report; ends the process with exit code 70.
_Noreturn void rt_crash_fatal(const char *msg);
enum { RT_TRACE_SVC = 1, RT_TRACE_HOSTCALL = 2, RT_TRACE_IPC = 4, RT_TRACE_FS = 8, RT_TRACE_GFX = 16, RT_TRACE_PERF = 32,
       RT_TRACE_SCHED = 64, RT_TRACE_AUDIO = 128, RT_TRACE_PRESENT = 256 };
extern unsigned rt_trace;                       // from XCX_TRACE=svc,host,ipc,fs,gfx,perf,sched,audio,present (or all)
// prof_win.c: XCX_PROFILE=<path> sampling profiler; XCX_TRACE=perf frame timing (waits of the render thread)
// PERF_TEX: texture uploads on the render thread (deswizzle, staging)
enum { PERF_PACE, PERF_FENCE, PERF_DRAIN, PERF_PIPE, PERF_XLATE, PERF_TEX, PERF_N };
void prof_start(void);
void prof_write(void);                          // idempotent; boot.c calls it before _exit
uint64_t perf_begin(void);                      // start time of a wait; pair with perf_end
void perf_end(int kind, uint64_t t0);           // counts render-thread time only
void perf_replay(uint64_t t0);                  // replay (NVN -> Vulkan recording) time on any thread, waits inside it included
void perf_replay_thread(void);                  // the calling thread replays for the render thread: perf_end counts its waits
void perf_main_thread(void);                    // the calling thread is the guest main thread (XCX_PROFILE_MAIN)
// Events per 60-frame window: graphics pipelines finished by the background workers, draws skipped while pending,
// first texture uploads and re-uploads after CPU writes, draws skipped while a shader translates in the background,
// draws that waited for their pending pipeline and got it, draws into a target the previous frame did not render that
// waited for their pending shader or pipeline instead of being skipped (vk_exec_draw.c prepare_draw). The rest feed only
// the flight recorder (flight.c): graphics pipelines created on any thread, texture images created, images created at an
// address where a live image of another descriptor already starts, write-backs done and skipped because the CPU
// rewrote the storage after the GPU render (vk_texture.c vk_texture_write_back).
enum { PERF_CNT_PIPE_ASYNC, PERF_CNT_PIPE_SKIP, PERF_CNT_TEX_UP, PERF_CNT_TEX_REUP, PERF_CNT_SHADER_SKIP,
       PERF_CNT_PIPE_WAIT, PERF_CNT_ONESHOT_WAIT, PERF_CNT_PIPE_BUILT, PERF_CNT_TEX_NEW, PERF_CNT_TEX_ALIAS,
       PERF_CNT_WB, PERF_CNT_WB_SKIP, PERF_CNT_N };
void perf_count(int kind);
void perf_present(uint64_t frame);
void perf_summary_flush(void);                  // prints the frame-time summary of the running period (exit); the 60 s lines come from perf_present
void gfx_exit_log(void);                        // back end's lines for the exit summary (weak no-op in prof_win.c)
void perf_gpu_wait(uint64_t t0);                // a wait for a GPU fence ended (any thread; the render thread's also counts as PERF_FENCE)
// GPU side of the 60-frame perf line, filled by the graphics back end when it set perf_gpu_stats. gpu_ns: GPU busy time
// since the previous call (timestamp queries, overlaps counted once), have_gpu 0 when the device has no timestamps.
typedef struct {
    int have_gpu, have_vram, vram_exact;
    uint64_t gpu_ns, gpu_parts, gpu_missed;     // busy time, submission parts timed, parts left untimed
    uint64_t vram_used, vram_budget;
} PerfGpu;
extern void (*perf_gpu_stats)(PerfGpu *out);
// The performance overlay (perfmon.c): mode 0 off, 1 fps, 2 full. While it is on, perf_present hands every frame to
// perfmon_frame; full also takes the event counts (perf_count) and the GPU timestamps as XCX_TRACE=perf does.
void perf_set_overlay(int mode);
int perf_gpu_timing(void);                      // GPU timestamps wanted: XCX_TRACE=perf or the full overlay
void perf_gpu_busy(uint64_t ns);                // GPU busy time of a timed submission part (vk_sync.c, any thread)
uint64_t perf_gpu_busy_total(void);             // its running total (the overlay's GPU time per frame)
void perf_present_gpu(uint64_t ns);             // GPU time of one present command buffer (gfx_present.c)
uint64_t perf_present_gpu_total(void);          // its running total (the overlay's present time per frame)
#define RT_RESULT(module, desc) ((uint32_t)(module) | ((uint32_t)(desc) << 9))
void rt_sha256(const void *p, size_t n, uint8_t out[32]);   // BCrypt; fatal if the provider fails

// ---- guest address map (fixed part)
#define RT_ADDRESS_LIMIT (1ull << 39)
#define RT_KERNEL_BASE 0x7010000000ull
#define RT_KERNEL_SIZE 0x10000000ull
#define RT_HOSTFN_BASE 0x7020000000ull
#define RT_HOSTFN_SIZE 0x100000ull

// ---- AAPCS64 argument access for host functions (section 2.2)
static inline uint64_t arg_x(const Cpu *c, int i) { return i < 8 ? c->x[i] : LD64(c->sp + 8 * (uint64_t)(i - 8)); }
static inline void *arg_p(const Cpu *c, int i) { return (void *)(uintptr_t)arg_x(c, i); }
static inline float arg_s(const Cpu *c, int i) { uint32_t b = (uint32_t)c->v[i]; float f; memcpy(&f, &b, 4); return f; }
static inline double arg_d(const Cpu *c, int i) { uint64_t b = (uint64_t)c->v[i]; double d; memcpy(&d, &b, 8); return d; }
static inline void ret_x(Cpu *c, uint64_t v) { c->x[0] = v; }
static inline void ret_s(Cpu *c, float f) { uint32_t b; memcpy(&b, &f, 4); c->v[0] = b; }
static inline void ret_d(Cpu *c, double d) { uint64_t b; memcpy(&b, &d, 8); c->v[0] = b; }

// ---- host functions (hostfn.c)
// Every host function is a GuestFn at a synthetic address RT_HOSTFN_BASE + 16*i. It runs on the calling guest thread,
// may clobber x0-x18, v0-v7, v16-v31, must preserve x19-x29, sp, v8-v15, tpidr, and returns to the guest BL site with
// a C return. On entry c->pc holds the function's own synthetic address.
typedef struct { const char *name; GuestFn fn; } RtHostEntry;
#define RT_CAT2(a, b) a##b
#define RT_CAT(a, b) RT_CAT2(a, b)
// File-scope declarations; fn must be declared before. The loader binds them by symbol name. The entries of every
// object file meet in one section per kind, which hostfn.c walks: on PE/COFF ".ovr$m", which the linker sorts between
// hostfn.c's ".ovr$a" and ".ovr$z" markers; on ELF "xcx_ovr", which the linker brackets with __start_xcx_ovr and
// __stop_xcx_ovr.
#ifdef _WIN32
#define RT_HOST_SECTION(kind) section("." #kind "$m")
#else
#define RT_HOST_SECTION(kind) section("xcx_" #kind)
#endif
#define HOST_OVERRIDE(sym, fn) /* replaces sym in every GOT/GLOB_DAT/ABS64 of every module */                  \
    __attribute__((used, RT_HOST_SECTION(ovr))) static const RtHostEntry RT_CAT(rt_ovr_, __COUNTER__) = {sym, fn}
#define HOST_OBSERVER(sym, fn) /* JUMP_SLOT only; fn calls rt_original(c) */                                    \
    __attribute__((used, RT_HOST_SECTION(obs))) static const RtHostEntry RT_CAT(rt_obs_, __COUNTER__) = {sym, fn}
uint64_t hostfn_register(const char *name, GuestFn fn);    // synthetic address; before hostfn_seal only. The same
                                                           // (name, fn) pair returns the same address
GuestFn hostfn_override(const char *name);                 // NULL if none
GuestFn hostfn_observer(const char *name);                 // NULL if none
void hostfn_add_override(const char *name, GuestFn fn);    // an override outside the linker table (probes); before
                                                           // ldr_load
const char *hostfn_name(uint64_t addr);                    // name registered at a synthetic address, NULL if none
void hostfn_seal(void);                                    // build the dispatch table (rt_dispatch_init over every
                                                           // linked module); idempotent; registration ends here
uint64_t hostfn_calls(void);                               // host-function calls so far, all threads
void hostfn_report(void);                                  // call count per host function to stderr, busiest first
int hostfn_table_size(int observers);                      // linked HOST_OVERRIDE (0) / HOST_OBSERVER (1) entries
const char *hostfn_table_name(int observers, int i);       // symbol of linked entry i, NULL past the end
uint64_t rt_original(Cpu *c);                              // inside an observer: call the guest definition with the
                                                           // current x0..x7, return x0. Uses c->pc, so call it before
                                                           // anything that changes c->pc (rt_call restores it)
uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...);         // host -> guest, section 2.3. n <= 8 arguments, each read
                                                           // as uint64_t: cast every argument. Seals the dispatch
                                                           // table on first use. Sets x30 = RT_RET_HOST, restores
                                                           // x30 and pc, returns x0. Does not touch sp
#define RT_RET_HOST 0x70200ff000ull                        // x30 sentinel inside the host-function window; a jump to
                                                           // it is a named fatal

// ---- guest memory (memory.c)
typedef struct { uint64_t base, size; } RtRange;
typedef struct { RtRange aslr, stack, heap, alias, kernel, hostfn; uint64_t pool; } RtGuestLayout;
typedef struct { uint64_t base, size; uint32_t state, attr, perm, ipc, device, pad; } RtMemoryInfo;   // Horizon layout
void mem_init(void);                                       // reserve every region; on a collision re-run the process
                                                           // (up to 20 times, XCX_REEXEC), then fatal
const RtGuestLayout *mem_layout(void);
uint32_t mem_set_heap_size(uint64_t size, uint64_t *addr);                      // 0x01
uint32_t mem_set_permission(uint64_t a, uint64_t n, uint32_t perm);             // 0x02
uint32_t mem_set_attribute(uint64_t a, uint64_t n, uint32_t mask, uint32_t at); // 0x03
uint32_t mem_map(uint64_t dst, uint64_t src, uint64_t n);                       // 0x04
uint32_t mem_unmap(uint64_t dst, uint64_t src, uint64_t n);                     // 0x05
uint32_t mem_query(uint64_t a, RtMemoryInfo *out);                              // 0x06
uint32_t mem_map_physical(uint64_t a, uint64_t n);                              // 0x2C
uint32_t mem_unmap_physical(uint64_t a, uint64_t n);                            // 0x2D
// The mapped pages of the alias region in [lo, hi), as runs: fn(ctx, start, bytes) is called with the memory lock held,
// so no page of a run is unmapped or decommitted until fn returns. The lock is let go between runs of at most a few
// thousand pages, so the game's MapPhysicalMemory and UnmapPhysicalMemory wait for one run at most; fn must not call
// any mem_* function and should only read. Moved thread stacks are left out.
void mem_alias_runs(uint64_t lo, uint64_t hi, void (*fn)(void *ctx, uint64_t a, uint64_t n), void *ctx);
// Copies n bytes at a when every page of them is mapped in the alias region (not a moved thread stack); 0 otherwise.
int mem_alias_read(uint64_t a, void *out, size_t n);
// Sets bits in the u32 at a while the u32 at guard, masked, is value, both in one mapped page or two of the alias region:
// 1, or 0 with nothing written. For an object the game may have freed: no page is unmapped between the check and the write.
int mem_alias_or32_if(uint64_t a, uint32_t bits, uint64_t guard, uint32_t mask, uint32_t value);
int mem_info(uint32_t id, uint64_t *out);                  // GetInfo memory ids 2-7, 12-17, 21, 22, 28; 0 if not a memory id
void *mem_kernel_alloc(uint64_t size, uint64_t align);     // zeroed, guest-visible, in the kernel region; align <= 64 KiB
uint64_t mem_written_pages(uint64_t addr, uint64_t size, uint64_t *pages, uint64_t max);
                                                           // GetWriteWatch(RESET): fills pages[] (4 KiB addresses)
                                                           // with the pages of [addr, addr+size) written since the
                                                           // last call, returns their count (at most max; a page
                                                           // past max stays reported next time). The range must lie
                                                           // inside the stack/heap block or the alias region
                                                           // (write watch); otherwise returns UINT64_MAX
uint64_t mem_written_peek(uint64_t addr, uint64_t size, uint64_t *pages, uint64_t max);
                                                           // the same without the reset: the bits stay for the next
                                                           // mem_written_pages (verify checks only)
int mem_freeze(uint64_t a);                                // makes the 2 MiB region at a (2 MiB aligned, watched,
                                                           // committed PAGE_READWRITE) read-only until a write or
                                                           // mem_thaw thaws it; 1 frozen (or already), 0 refused
int mem_frozen(uint64_t a);                                // the 2 MiB region of a is frozen: no page in it changed
                                                           // since its freeze
void mem_thaw(uint64_t a, uint64_t n);                     // makes the frozen regions over [a, a+n) writable again;
                                                           // before a kernel write (file read) into guest memory
void mem_write_fault_note(uint64_t a);                     // a write fault at a that another handler takes (main.c's
                                                           // XCX_WATCH): the thaw or copy-on-write save memory.c's own
                                                           // fault hook would make, so its tracking holds
#ifdef _WIN32
int rt_watch_arm(const char *spec);   // main.c: the XCX_WATCH watchpoint on <hex>|alias+<hex>|main+<hex>; 0: refused, logged
#endif
uint32_t mem_unmapped(uint64_t a, uint64_t n, uint32_t *seen);
                                                           // 1 when pages of [a, a+n) were decommitted (heap shrink,
                                                           // UnmapPhysicalMemory, stack moves) or made read-only or
                                                           // no-access since *seen (0: never asked), then *seen = now
void mem_freeze_stats(uint64_t *frozen, uint64_t *freezes, uint64_t *fault_thaws, uint64_t *other_thaws);
                                                           // regions frozen now; freezes and thaws since the last call
// Copy-on-write snapshots (memory.c, "copy-on-write blocks"): the async replay reads guest memory as of a submission.
// Submissions are numbered by mem_cow_begin. A block protected at submission p and written at q keeps a copy of its
// bytes valid for submissions p..q until the replay is done with q.
void mem_cow_init(int blk_shift, uint64_t arena_bytes);   // 0 arena: off
int mem_cow_on(void);
int mem_cow_blk_shift(void);
uint64_t mem_cow_arena_bytes(void);
uint32_t mem_cow_begin(void);                              // game thread, at a submit: its number; holds the lock
void mem_cow_protect(uint64_t lo, uint64_t hi);            // between begin and end: the whole blocks of [lo, hi)
void mem_cow_end(void);                                    // releases idle regions, drops the lock
void mem_cow_done(uint32_t s);                             // replay: submission s recorded; its copies may go
// Replay, recording submission s: n bytes at a (inside one block) as of s into dst. Returns 2 when they came from a
// saved copy, 1 from a block still protected since s or earlier, 0 live (not protected: as before, read late).
// *when is the plat_now_ns time the bytes are from: the save's, else now.
int mem_cow_read(uint64_t a, uint64_t n, uint32_t s, void *dst, uint64_t *when);
uint64_t mem_cow_oldest(void);                             // the plat_now_ns time of the oldest saved copy held, else now
void mem_cow_stats(uint64_t out[15]);                      // protects, faults, saves, overflows, releases, protected
                                                           // blocks now, saves held now, fault ns; protect pass: lock
                                                           // wait, state and protect ns, protect calls, state calls,
                                                           // the longest pass ns; blocks skipped in a thaw hold; since the last call
void mem_kernel_free(void *p, uint64_t size);              // TLR/TLS reuse after thread exit

// ---- modules (loader.c)
typedef struct {
    const char *name; uint64_t base, size, text_end, data_off;   // text_end, data_off: offsets from base
    uint64_t init, init_array, init_array_size, ctor_flag;  // absolute guest addresses; init_array_size in bytes
} RtLoaded;
void ldr_load(const char *exefs_dir);                      // load, relocate (overrides applied), seal; once
int ldr_count(void);
const RtLoaded *ldr_module(int i);                         // order: main, subsdk0, sdk
uint64_t ldr_symbol(const char *name);                     // exported definition, 0 if none
uint64_t ldr_plt_stub(const char *module, const char *name); // PLT stub whose GOT slot holds name, 0 if none
const char *ldr_describe(uint64_t a, char *buf, int n);    // "main+0x1234 (symbol+0x10)", "host <name>", or the address
uint8_t *ldr_read_verified(const char *dir, const char *file, size_t *len);   // whole file, SHA-256 checked against
                                                           // modules.c (fatal on mismatch); free() it

// Written by tools/build_game.py into build/<version>/modules.c.
typedef struct { const char *file, *sha256; } RtFileHash;
extern const RtFileHash rt_exefs_sha256[];                 // tools/data/expected-<version>.json "exefs_sha256"
extern const int rt_exefs_sha256_count;
extern const char rt_default_exefs[], rt_default_romfs[], rt_default_profile[];
extern const char rt_port_version[];                       // VERSION at the build's root: 0.1.0, 0.1.0+973c626 in a release

// ---- kernel (kernel.c)
typedef struct RtThread RtThread;
Cpu *kern_cpu(void);                                       // current guest thread's Cpu, NULL on host threads
uint32_t kern_main_thread(Cpu **cpu);                      // main thread object and Cpu for the calling host thread
                                                           // (main.npdm: 1 MiB stack at the top of the stack region,
                                                           // priority 44, core 0); on the main thread: its handle
void kern_main_stack(uint64_t *base, uint64_t *size);      // the main thread's stack, size 0 before kern_main_thread;
                                                           // svc.c reports it to QueryMemory, memory.c does not know it
void kern_run_on_guest_main(void (*fn)(Cpu *c));           // start the guest main host thread, run fn there, join
int kern_core_away(void);                                  // give the virtual core up around a blocking host wait
void kern_core_back(int *away);
void kern_checkpoint(void);                                // preemption point, at every SVC and indirect call
// A preempt request is pending for the thread (Cpu.thread): its RtThread starts with the flag (kernel.c).
static inline int kern_preempt_pending(const void *thread) { return __atomic_load_n((const int *)thread, __ATOMIC_RELAXED); }
// Set once before guest threads start (XCX_CORE_DIAG, XCX_ASYNC_PREEMPT): host calls (hostfn.c) and SVCs (svc.c) count their depth in
// the thread's second int, so the kernel knows whether a core owner runs game code at the top level.
extern int kern_host_track;
static inline int *kern_host_depth(void *thread) { return (int *)thread + 1; }
void kern_host_left(void *thread);                         // back at depth 0 with a preempt request pending
int kern_core_diag_on(void);                               // XCX_CORE_DIAG
void kern_core_diag_frame(uint64_t frame, uint64_t interval_ns);   // perf_present, every present (also logs the
                                                           // asynchronous preemption counters)
void kern_sched_report(uint64_t frame);                    // XCX_TRACE=sched: per-thread time split, on present
void kern_hang_dump(void);                                 // XCX_HANG_DUMP: every guest thread's wait and call chain
int kern_freeze_dump(void (*out)(const char *line));        // the freeze report's guest threads; 0: lock held
void rt_freeze_report(unsigned secs);                       // main.c: crash.txt of kind freeze, game left running
void rt_freeze_recovered(unsigned secs);                    // main.c: frames came back after a freeze report
void rt_freeze_again(unsigned secs);                        // main.c: no frame again after that: a line in the report and the run marker
void rt_freeze_watch_hold(int on);                         // boot.c: 1/0 around a wait for the player (not a freeze)
uint32_t kern_handle_new(int kind, void *obj);             // kind: KERN_SESSION or KERN_TMEM (ipc.c)
void *kern_handle_get(uint32_t h, int kind);
void kern_handle_close(uint32_t h);                        // CloseHandle from the host side, any thread; fatal on a
                                                           // bad handle
enum { KERN_SESSION = 4, KERN_TMEM = 5 };
uint32_t kern_event_new(void);                             // writable handle
uint32_t kern_event_readable(uint32_t writable);
void kern_event_signal(uint32_t writable);
void kern_bind_system_event(Cpu *c, uint64_t ev, int autoclear);   // guest thread only
void kern_signal_system_event(uint64_t ev);                // any thread
int kern_svc(Cpu *c, uint32_t imm);                        // thread/sync SVCs; 1 if handled
uint64_t kern_now_ns(void);
int oe_suspended(void);              // ov_system.c: the game is out of focus (suspended, as under the console's HOME menu)
void oe_clock_init(void);            // ov_system.c: capture process start for GetProgramTotalActiveTime()
uint64_t oe_clock_ns(void);          // ov_system.c: kern_now_ns less the time spent out of focus
uint64_t oe_suspended_ns(void);      // ov_system.c: cumulative ns spent suspended out of focus
void oe_wait_resumed(void);          // ov_system.c: block a frame boundary while out of focus (caller must release core)
void oe_wait_focus(void);            // ov_system.c: block a background/audio thread while out of focus (releases core while waiting)
void audio_out_suspend(int on);      // ov_audio_out.c: pause every started AudioOut stream while out of focus
int audio_out_device_channels(void);   // ov_audio_out.c: 2 or 6, what the output device reports (speaker_setup)
extern uint64_t rt_guest_start_ns;   // kern_now_ns when the guest started (boot.c), 0 before
typedef struct { uint64_t svcs, threads, host_calls; } RtStats;
RtStats rt_stats(void);                                    // host_calls: hostfn_calls()

// ---- IPC (ipc.c)
int ipc_svc(Cpu *c, uint32_t imm);                         // 0x15, 0x1F, 0x21, 0x22; 1 if handled
void ipc_handle_closed(int kind, void *obj);               // CloseHandle on a KERN_SESSION/KERN_TMEM handle

// ---- file system (romfs.c / fs_host.c)
void fs_init(void);                                        // idempotent; paths from rt_config()

// ---- account (ov_system.c)
void account_uid(uint64_t out[2]);                         // the local user's nn::account::Uid {lo, hi}, persistent in
                                                           // <profile>/account.uid; fs_host.c names save data after it

// ---- movies (ov_movie.c)
void movie_tick(Cpu *c);                                   // at every present, on the presenting guest thread: hands
                                                           // decoded movie frames over when due, signals their events
int movie_playing(void);                                   // a pre-rendered movie plays (ov_movie.c)
void voice_lang_init(void);                               // after rt_patches_init: the voice patch sets of XCX_VOICE_LANG
void voice_lang_tick(void);                               // at every present: XCX_VOICE_LANG sets the game's voice option
// ---- game resolution (resolution.c): XCX_OUTPUT_RES, XCX_RENDER_SCALE
uint64_t res_heap_extra_bytes(void);                       // added to the application pool (mem_init), 16 MiB steps
int res_output_fits(unsigned w, unsigned h);               // 1 when output size fits inside the guest's < 2 GiB GPU root heap
void res_pool_check(uint64_t app_pool, uint64_t def_pool); // mem_init: validate explicit XCX_APP_POOL against planned RT growth
void res_pool_bad(const char *val);                        // mem_init: defer invalid XCX_APP_POOL fatal until res_init()
float res_ui_fit(void);                                    // horizontal scale of the interface, 1 at 16:9 or narrower
void res_init(void);                                       // after rt_patches_init: the patch page and the sets
void res_sizes(unsigned out[2], unsigned scene[2]);      // the output and scene sizes in effect (the game's own
                                                           // until res_init switched the sets on)
// ---- code patches (patches.c) and the frame step (frame_rate.c)
void rt_patches_init(void);                                // after ldr_load: switches from the environment, the patch
                                                           // page committed; logs the sets
void rt_aniso_init(void);                                   // after patches: initializes the anisotropic filtering level
void rt_aniso_update(void);                                 // at every present: applies a changed live menu setting
int rt_patch_set(const char *name);                        // index of a set of generated patches.h, -1 if absent
int rt_patch_enabled(int set);                             // the set is on (0 for -1)
void rt_patch_switch(int set, int on);                     // at run time (live settings): each site takes the new code
                                                           // the next time it runs
void *rt_patch_page(void);                                 // the page the patched code reads (NULL without the table)
void rt_grass_init(void);                                  // after rt_patches_init: XCX_GRASS_DISTANCE (grass.c)
void rt_grass_update(void);                                // at every present: applies a changed grass distance
int rt_grass_available(void);                              // the grass patch set exists (the 2.0.0 update)
float rt_grass_scale(void);                                // Grass distance as applied (1 before the first update)
int rt_grass_bend_available(void);                         // XCX_GRASS_BEND works on this game version (grass_bend.c)
void rt_objlod_update(void);                               // at every present: XCX_OBJECT_LOD_RANGE (objlod.c)
int rt_objlod_available(void);                             // the 2.0.0 update's map object settings were found
// the automatic object detail range (objlod.c): its state for the menu; 0 when Auto is not in effect
int rt_objlod_status(float *now_m, float *max_m, float *busy_ms, float *budget_ms);
uint64_t perf_last_frame(uint64_t *interval_ns, uint64_t *pace_ns);   // perf.c: the last frame's interval and pacing wait
void rt_crowd_init(void);                                  // after rt_patches_init: XCX_CROWD_DISTANCE (crowd.c)
void rt_crowd_update(void);                                // at every present: applies a changed crowd distance
int rt_crowd_available(void);                              // the crowd patch set exists (the 2.0.0 update)
// The Effects rows can apply on this game build (the 2.0.0 update; vk_exec_draw.c): the menu grays them otherwise, and
// the depth of field and the water reflections stay off whatever xcx.ini or the environment says (vk_bokeh.c read_setting,
// vk_water_hist.c vk_water_on).
int rt_effects_available(void);
// Simulated online (sim_online.c): the 2.0.0 update's online play with no server.
void sim_online_init(void);                                // after rt_patches_init, before hostfn_seal
int rt_world_loaded(void);   // romfs_mods.c: 1 in the world after the title screen; 0 at the title and before either
int sim_online_joined(void);                                // the player is in a squad
int sim_online_connected(void);                             // logged in (Connect to Server) or in a squad
int sim_online_available(void);                             // this build has the sim_online patch set (2.0.0)
int sim_online_active(void);                                // the set is on this run (Online mode)
int sim_online_pending(void);                               // a change of the row waits (for the title or the next start)
int sim_online_prompt_on(void);                             // the load's online prompt is ours (patch set online_prompt)
void sim_online_prompt_off(const char *why);                // ... the game's two choices instead
uint64_t sim_online_load_squad(void);                       // the squad screen an online choice at the load's prompt opened, else 0
void sim_online_poll(void);                                 // sim_online_on_input: the members, leaving, the test keys
void sim_online_on_input(Cpu *c);                          // every controller read (ov_input.c npad_states)
// Who owns each Online option: the Online mode row fills a table of owners; the game's own code, us (the
// simulation), or an external add-on such as co-op.
enum { ONLINE_OFF, ONLINE_SIMULATED, ONLINE_COOP, ONLINE_HYBRID };
enum { OWN_GAME, OWN_SIM, OWN_EXT };
enum { OPT_CONNECT, OPT_QUICK, OPT_FRIENDS, OPT_CREATE, OPT_PASSCODE, OPT_MEMBERS, OPT_SOCIAL, OPT_FEED, OPT_TASKS,
       OPT_NEMESIS, OPT_SCOUT, OPT_COUNT };
int online_mode(void);                                      // the mode in effect this run (ONLINE_*)
int online_owner(int opt);                                  // OWN_* of an OPT_* option
int sim_owns(int opt);                                      // we answer that option this run
int online_coop_available(void);                            // a co-op add-on registered (online_route.c)
int online_kept_out(int mode);                              // a mod that runs is not for this ONLINE_* mode: no room is made or joined in it
int online_addon_serves_squad(void);                        // it serves Quick Assignment and squad tasks (online_route.c)
// A co-op add-on (docs/sim-online/coop.md): one call at start, before the Online mode applies (from its mod's load, or
// native code before rt_boot); a later call is logged and ignored. The mode then routes to the add-on only the options
// it registered; the squad screen's card hooks (jmars125/xcx-recomp#420) reach its handlers through online_addon().
// Play with Friends, Create Private Squad and Play in Private Squad need friends, create and join: an option whose
// handler is NULL is left out (logged) and stays with the mode's other owner. name must outlive the run. create and
// join answer 2 (pending) while they are still setting up or connecting. The card hooks then wait for the add-on's answer:
// online_addon_report(wait, ONLINE_ADDON_OK, NULL) once the squad is up, or online_addon_report(wait, ONLINE_ADDON_FAILED, text) when it
// is not. Only that report ends the wait. An add-on that only starts its session (online_ext_session(1)) and reports nothing
// gets the game's failure window after 20 seconds. online_ext_session tells the game about the squad; it is not the answer.
// create, join, friends and leave run on the game's UI thread, inside the squad screen hook: return at once and hand slow work to
// your own thread.
typedef struct {
    unsigned size;                                     // sizeof(OnlineAddon) as the add-on built it, so the struct can grow
    const char *name;                                  // for the log
    unsigned options;                                  // 1u << OPT_* for each Online option served
    int  (*create)(char *passcode, int passcode_cap);  // the create card: 1 = created, 0 = failed, 2 = pending; the buffer holds ONLINE_ADDON_PASSCODE_MAX characters and a NUL
    int  (*join)(const char *passcode);                // the join card: 1 = joined, 0 = failed, 2 = pending; the passcode the player typed, or "" when the add-on's session is already up (online_ext_on): then it is no passcode to look up, answer 1 (that session) or 0
    int  (*friends)(void);                             // Play with Friends: 1 = session started
    void (*leave)(void);                               // drop the pending create or join: called once when its wait times out, and by the details screen's Leave button
    const char *credit;                                // who built it, for Online mode Co-op's credit line in the F1
                                                       // menu: GitHub names joined by "|", the lead first; copied,
                                                       // under 128 bytes (credits.h credit_set). NULL: the row file's
                                                       // line stands
    unsigned flags;                                    // ONLINE_ADDON_* bits; read only when size covers it, 0 for an add-on built without it
    void (*start)(void);                               // the Start button of the details screen; read only when size covers it and ONLINE_ADDON_DETAILS is set
} OnlineAddon;
// flags: the add-on has a details screen. After its create or join answered OK, the game's own details screen opens (when the Online mode
// routes the card to the add-on); its Start button calls `start` and its Leave button calls `leave`. Bits this build does not know are
// dropped at registration. Like create, join, friends and leave, `start` runs on the game's UI thread, inside the details screen hook: return at once.
// The screen shows what the add-on answered with (online_addon_report_details below); create's passcode buffer and join's typed text are
// shown when the handler returns 1 and the add-on reports nothing more.
enum { ONLINE_ADDON_DETAILS = 1 };
// The longest passcode: what the player may type for join (letters, digits and hyphens, entered with the recomp's own text entry, not the
// game's keyboard) and what create's buffer holds. One cap for both.
enum { ONLINE_ADDON_PASSCODE_MAX = 64 };
int online_addon_register(const OnlineAddon *addon);        // 1 = accepted; reads only the fields that fit in size
const OnlineAddon *online_addon(void);                      // the registered add-on (fields it lacked are zero), or NULL
// A toast with the add-on's own words (1 to 72 bytes of UTF-8 without control characters, one line), shown by the game's own toast
// while the squad screen is open (mod_native_ui.c). It is shown only when it fits the toast row in the game's language (46 bytes in
// English, up to 72 in others: runtime/message_text.h); a longer one is dropped and logged. 1 when accepted; 0 when no add-on is registered or the text is not valid. The latest
// request wins while one has not been shown yet.
int online_addon_toast(const char *text);
// The add-on's answer to a pending create or join (mod_native_ui.c): ONLINE_ADDON_OK when the squad is up, ONLINE_ADDON_FAILED when it
// is not. Every create or join opens a wait with a number. online_addon_wait() is the number of the open wait, 0 when none is open; read it
// inside create or join, which run right after the wait opens, on the same thread, and pass it back to online_addon_report. Only a wait
// that is open and has no answer yet takes one, once, so a late answer of an attempt that timed out cannot settle a retry. text, only
// with ONLINE_ADDON_FAILED, may be NULL: the words of the failure window (1 to 134 bytes of UTF-8 without control characters but
// newlines; a spare row with room for it in the game's language holds it, 52 bytes or more in every language); without it, or when
// no row has room, the game's own failure text is shown. 1 when accepted; 0 when no add-on is registered, wait is 0, the text is not valid
// for the answer, or when no wait is open or it already has its answer.
enum { ONLINE_ADDON_FAILED = 0, ONLINE_ADDON_OK = 1 };
unsigned online_addon_wait(void);
int online_addon_report(unsigned wait, int ok, const char *text);
// The answer with what the details screen shows (an add-on with ONLINE_ADDON_DETAILS; its create or join returned 2): the same numbered wait as
// online_addon_report, once, and it is the OK answer. 1 when accepted; 0 when the add-on has no details screen, wait is 0, closed or answered, or a
// field is not valid. passcode: 1 to ONLINE_ADDON_PASSCODE_MAX letters, digits or hyphens, or NULL for none (the field is then empty or shows `field`).
// A passcode longer than ONLINE_ADDON_FIELD_MAX does not fit the screen's passcode field: the field shows `field` (or stays empty) and the whole
// passcode is copied to the clipboard for the player. mode: ONLINE_ADDON_MODE_*, DEFAULT for the mode the card implies (created, joined).
// field: ONLINE_ADDON_FIELD_MAX characters of UTF-8 at most (ONLINE_ADDON_FIELD_BYTES bytes). label replaces the label of the timer:
// UTF-8 of at most ONLINE_ADDON_LABEL_BYTES bytes, written when it fits the label row in the game's language (13 bytes in English, up
// to 24 in others), else the label is left empty. status replaces its countdown: printable ASCII, ONLINE_ADDON_STATUS_MAX characters at
// most. NULL leaves the screen's own. A mod (Lua) keeps to printable ASCII and ONLINE_ADDON_LABEL_MAX for all three.
enum { ONLINE_ADDON_MODE_DEFAULT = -1, ONLINE_ADDON_MODE_CREATED = 0, ONLINE_ADDON_MODE_JOINED = 1, ONLINE_ADDON_MODE_IN_SQUAD = 2 };
enum { ONLINE_ADDON_FIELD_MAX = 6, ONLINE_ADDON_LABEL_MAX = 13, ONLINE_ADDON_STATUS_MAX = 8, ONLINE_ADDON_FIELD_BYTES = 24,
       ONLINE_ADDON_LABEL_BYTES = 24 };
typedef struct { const char *passcode; int mode; const char *field, *label, *status; } OnlineAddonDetails;
int online_addon_report_details(unsigned wait, const OnlineAddonDetails *details);
int online_addon_details_status(const char *status);        // changes the countdown text while the screen is open; 1 when accepted, 0 when no screen is open (or the text is not valid)
// The passcode of the add-on's session that is up, when it changed after the details screen showed one (a room made again): the in-squad
// details screen shows it from then on. "" forgets it. Anything but letters, digits and hyphens, up to ONLINE_ADDON_PASSCODE_MAX, is left out.
void online_addon_session_passcode(const char *passcode);
int online_mode_setting(void);                              // online_route.c: the Online mode as set (ONLINE_*), for the menu row
void online_route_close(void);                             // online_route.c: no patch set on this game build: Off
int online_route_apply(void);                               // online_route.c, at start and on each change: fill the table; 1 = an option is ours
int online_mode_uses_sim(int mode);                         // simulated online serves an option in that mode (online_route.c)
enum { SESSION_NONE, SESSION_SIM, SESSION_EXT };
int online_session(void);                                   // who holds the squad session now (SESSION_*)
void online_ext_session(int on);                            // an external owner's session began (1) or ended (0)
int online_ext_on(void);                                    // an external owner's session is on, whatever online_session says
unsigned online_ext_generation(void);                       // which session of the add-on this is: one more each time one begins; a value kept for a session is the same only while that session is the one on
// The answer table for the game's online checks (session_answers.c, docs/sim-online/coop.md): while online_ext_on,
// owners' rows answer a check (the main offset of the function asked) per caller (the return address as a main
// offset); no row = the game's own answer. The session test main+0x45e710 is asked through it by its entry hook.
enum { SESSION_KEEP = -1, SESSION_DOWN = 0, SESSION_UP = 1 };
enum { SESSION_ROW_OWN_CALLS = 1 };                         // the row answers only calls its owner made (tried first)
enum { SESSION_TEST_CHECK = 0x45e710 };                     // the session test, "is a play session up?"
int session_answer_owner(const char *name);                 // an owner id (the same for the same name), -1 when full
// when(c, site): the call's registers and stack as the hook sees them; 0 = the row doesn't apply to this call.
int session_answer_row(int owner, uint32_t check, uint32_t site, int answer, int (*when)(Cpu *c, uint32_t site),
                       unsigned flags, const char *why);
int session_answer_for(Cpu *c, uint32_t check, uint32_t site, const char **who);   // SESSION_* and whose row it is
// A hook on check asks here, at its entry: the answer for this call (its caller from x30), logged once per caller,
// owner and answer; SESSION_KEEP while no add-on's session is on, or when no row applies.
int session_answer_call(Cpu *c, uint32_t check);
void session_answers_hold(int on);                          // the game's own play session is up (1) or has ended (0): the
                                                            // rows answer until then, also after online_ext_session(0)
void session_answers_log(void);                             // the rows, in the log
int session_answers_on(void);                               // an add-on's session is on or held: the rows answer now
// Party entries held by a co-op add-on (party_slots.c): entries 0..PARTY_SLOTS-1 of the party at game data +0x1b5dc.
enum { PARTY_SLOTS = 4 };
int party_slot_hold(unsigned mask);                         // hold exactly these entries (bits 0-3; listeners told first); 0 = bad mask
void party_slot_release(void);                              // no entry held
int party_slot_reserved(int slot);                          // entry slot is held
unsigned party_slots_reserved(void);                        // the held set, bit s for entry s
int party_slot_listen(void (*fn)(int slot, int reserved));  // told of each entry held (1) or freed (0); 0 = no room
void party_slots_reset(void);                               // back at the title: every entry released
int sim_text_wanted(const char *key);                       // sim_text.c: key is a text file our lines go in (NULL: any)
#define SIM_TEXT_LANGS 9                                    // sim_text.c: the game's language folders, one text file each
int sim_text_language(const char *key);                     // sim_text.c: 0..SIM_TEXT_LANGS-1 for a file ours, else -1
int sim_text_serve(const char *key, const char *mount, const char *base, char *out, size_t cap);
int sim_text_prompt_ready(void);                            // ... with every row of the load's online prompt in
int sim_text_tried(void);                                   // ... the game asked for it and it was made or not
int sim_text_is_ours(const char *host);                     // ... host is that file (fs_host.c)
void sim_text_note_read(void *buf, int64_t off, uint64_t n);  // ... a read of it into guest memory (fs_host.c)
void sim_text_refresh(void);                                // ... the Online mode changed in the run: the rows follow
void sim_text_poll(void);                                   // ... every controller read (sim_online_poll)
const char *sim_text_mount(void);                           // sim_text.c: the RomFS mount its text file came from
// The squad's BLADEs (sim_roster.c the pool and the squad, sim_build.c what each has played to, sim_looks.c looks)
int sim_roster_squad(const char **names, int *divs, int *ids, int cap);   // sim_roster.c: the squad now
void sim_roster_look_key(int id, uint64_t *key, int *sex_hint);   // sim_roster.c: a BLADE's look seed, name hint
double sim_roster_days(void);                               // sim_roster.c: days since the roster was made (levels grow)
void sim_build_name_traits(int id, unsigned *lv, int *quote);   // sim_build.c: what a BLADE's name follows
int sim_build_level(int id);                                // sim_build.c: a BLADE's level
int sim_build_arrived(int id);                              // sim_build.c: 1 once a BLADE is on Mira (latecomers)
void sim_build_init(Cpu *c);                                // sim_build.c: read class, gear, arts, comment tables (once)
void sim_build_put(uint8_t *block, uint64_t key);           // sim_build.c: level, class, gear, arts, profile into a record
int sim_build_ready(void);                                  // sim_build.c: the tables were read and look right
int sim_looks_ready(void);                                  // sim_looks.c: the creator's lists were read
void sim_looks_init(Cpu *c);                                // sim_looks.c: read the creator's lists (once, in the world)
void sim_look_put(uint8_t *avatar, uint64_t key, int sex_hint);   // sim_looks.c: a BLADE's look into its avatar block
unsigned sim_table_cell(Cpu *c, unsigned table, const char *col, unsigned id);   // sim_tables.c: a game table cell
unsigned sim_table_number(uint32_t hash);                   // sim_tables.c: a table's list number by name hash, or ~0u
void squad_local_poll(Cpu *c);                              // squad_local.c: the squad tasks, every controller read
// sim_roster.c: the squad mates' part of the running squad task (squad_local.c)
int sim_roster_contribute(double dt, uint64_t task, const unsigned left[5], const int kind[5], const unsigned tough[5],
                          unsigned add[5]);
void frame_step_init(void);                                // after rt_patches_init: initializes patch-page clocks and frame limit
int frame_rate_paced(void);                                // XCX: the game runs at the frame limit (frame_rate.c)
int frame_rate_unlock_disabled(void);                      // XCX 2.0.0: xcx60 unlock was disabled at boot
uint64_t frame_step_cap_ns(void);                          // shortest frame in ns for the active frame limit
double frame_step_limit_hz(void);                         // the frame rate the limit gives (overlay); 0 unknown
// Restarts the game (Restart now in the Mod Catalog and on F1 > Mods), then closes the window as Quit game does. On
// Windows a copy is started that waits for this process to end; on Linux this process starts the game again once it has
// closed (plat_restart). 0 when that could not be done (nothing is closed then). Runs once: later calls do nothing and
// return 1.
int rt_restart_game(void);
// The same, into a game split with a second player (coop_couch.c): size is the picture for its half, "<w>x<h>", and
// at a point of the monitor it opens on, "<x>,<y>".
int rt_restart_split(const char *size, const char *at);
int fs_host_same_file(const char *a, const char *b);   // fs_host.c: 1 when both are one file, by any path or link
int fs_host_move_folder(const char *from, const char *to);   // fs_host.c: tried for up to 2 s while in use; 1 when done
int fs_host_copy_folder(const char *src, const char *dst);   // fs_host.c: a folder and all in it to dst, which must not exist; 1 when done
void fs_host_remove_folder(const char *path);   // fs_host.c: a folder and all in it; links go, not what they lead to
// 1 once rt_restart_game has begun a restart (the Restart buttons are disabled from then on).
int rt_restart_started(void);
// 1 when nothing has started a copy yet, and from now on nothing will (the Restart buttons are disabled): the in-game
// update takes the quit for Setup's helper, which starts the game again itself. 0 when a restart is under way.
int rt_restart_claim(void);
void rt_restart_release(void);   // gives a claim back (what took it started nothing)
int64_t frame_step_world_us(void);                         // game time since the first present, -1 before
uint64_t frame_step_ticks(void);                           // game time since the first present in 60 Hz ticks (input scripts)
// In-launch A/B measurement: XCX_AB=<seconds> splits the world clock (frame_step_world_us) into blocks of that much
// game time in the order A B B A (repeated); rt_ab() is 1 in the B blocks, 0 in A blocks, before the world clock and
// without XCX_AB. rt_knob(name, def) reads the switch
// XCX_<name> once per call (def when unset): 0 off, 2 for "ab" (on in the B blocks only), 1 for anything else;
// callers keep it and test it with RT_KNOB_ON. The perf line counts the B frames of its window (tools/ab_summary.py
// compares the windows that are wholly A or wholly B).
int rt_ab(void);
int rt_knob(const char *name, const char *def);
int rt_knob_n(const char *name, int def);
#define RT_KNOB_ON(mode) ((mode) == 2 ? rt_ab() : (mode))
void frame_step_game_tick(void);                           // main simulation thread: advance the shared 30 Hz pulse at page[+0x90]
void frame_step_present(uint64_t display_ns, int interval); // nvnQueuePresentTexture: the frame's display time and
                                                           // present interval (60 Hz ticks)
// ---- Battle results (battle_results.c): XCX_BATTLE_RESULTS
void rt_battle_results_update(void);                       // every present
int rt_battle_results_available(void);                     // this game build has the hooks (the 2.0.0 update)
// ---- Battle spoils (battle_spoils.c): the mod battle-spoils
void rt_battle_spoils_update(void);                        // every present
int rt_battle_spoils_available(void);                      // this game build has the hooks (the 2.0.0 update)
int rt_battle_spoils_on(void);                             // Streamlined, on a build with the hooks
// ---- battle music (battle_music.c): XCX_BATTLE_MUSIC
void rt_battle_music_update(void);                         // every present
void rt_field_update(void);                                // game_field.c: every present, the field's HUD state
void rt_feats_update(void);                                // feats.c: every present, the records and their notices
int rt_battle_music_available(void);                       // this game build has the hook (the 2.0.0 update)
// ---- day length (day_length.c): XCX_DAY_LENGTH, the game clock's speed
void rt_day_length_update(void);                           // every present
int rt_day_length_state(void);                             // 0 not this game build, 2 the clock didn't read as one, 1 on
double rt_day_length_hours(void);                          // the time of day in hours [0, 24), -1 without the clock
void rt_dawn_dusk_init(void);                              // after rt_patches_init: its four sets off, page neutral
void rt_dawn_dusk_update(void);                            // every present: Dawn and dusk, Night darkness (dawn_dusk.c)
void rt_water_clock(void);                                 // at every present: the hour for the water's sky map (vk_water_hist.c)

// ---- boot (boot.c, main.c)
typedef struct { const char *exefs, *romfs, *profile; int boot; double seconds; const char *shot, *gpu;
                 int scripted; } RtConfig;
                                                           // romfs: directory with romfs.bin and index.json;
                                                           // frames: --frames N (0 = no limit); shot: --shot
                                                           // PATH; gpu: XCX_GPU; scripted: a driven start
                                                           // (--seconds, an input script or a test key)
const RtConfig *rt_config(void);
void rt_boot_event(const char *what, Cpu *c, const char *detail);   // "nvn" ends --boot
void rt_boot(void);                                        // boot.c

// ---- play time (playtime.c): how long the player has spent in the game, across runs, in <profile>/playtime.txt
void playtime_init(void);                                  // reads the total, then counts on its thread (not a scripted run)
void playtime_save(void);                                  // at exit beside prof_write
int playtime_get(uint64_t *total_s, uint64_t *session_s);  // the totals in seconds; 0 while the counter is off

// Modes of xcx.exe. main.c has run mem_init and parsed the paths; each mode calls ldr_load itself if it needs the
// modules, registers its host functions, then seals (hostfn_seal, or implicitly at the first rt_call). Return the
// process exit code.
int probe_playtime(void);                                  // playtime.c
int probe_cheats(void);                                    // cheat_probe.c
int probe_cfg(void);                                       // cfg_probe.c
int probe_loader(void), probe_kernel(void), probe_ipc(void), probe_services(void), probe_fs(void);
int probe_gfx_abi(void);                                   // gfx_abi_probe.c
int probe_vkdevice(void);                                 // vk_device.c
int probe_nvn(void), probe_nvn_tex(void);                  // nvn_probe.c, nvn_tex_probe.c
int probe_window(void);                                    // gfx_window_probe.c
int probe_shader(void);                                    // gfx_shader.c
int probe_vkmem(void), probe_vkexec(void);                                 // tex_probe.c, vk_exec_probe.c
int probe_movie(void);                                     // movie_probe.c: host VP9 movie::Decoder on one RomFS movie

// ---- Discord Rich Presence (discord_rpc.c)
void discord_init(void);                                   // the presence thread (idle while XCX_DISCORD_RPC is off)
int probe_discord(void);                                   // discord_rpc.c
int vk_pipeline_prepare_shaders(void);                     // vk_pipeline.c: --prepare-shaders (tools/prepare_shaders.py)
int vk_pipeline_warm_shaders(void);                        // vk_pipeline.c: --warm-shaders (tools/build_game.py)
