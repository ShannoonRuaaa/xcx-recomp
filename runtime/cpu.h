// Adapted from LAS Recomp runtime/cpu.h @ da35b83 (MIT, Copyright (c) 2026 Peiikai).
// Guest CPU state and helpers used by recompiled code.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct __attribute__((aligned(16))) Cpu {
    // x0-x30, then sp at 248 in x[31]'s slot: generated code addresses the Cpu from c + 128 (rt_cpu_rebase), so every
    // general register and sp sit within an 8-bit displacement. x[31] is sp; a copy of c->x copies sp too.
    union {
        uint64_t x[32];
        struct { uint64_t xlo_[31]; uint64_t sp; };   // 248
    };
    uint64_t _pad_sp;        // 256: sp's old slot, kept so pc and every later offset stay as they were
    uint64_t pc;             // 264: target for indirect dispatch
    uint64_t nzcv;           // 272: flags in bits 31..28
    uint64_t tpidr;          // 280
    uint64_t tpidrro;        // 288
    uint64_t excl_addr;      // 296
    uint64_t excl_val;       // 304
    void *thread;            // 312: runtime thread object
    uint64_t fpcr;           // 320: guest FPCR/FPSR (portable FP/SIMD lowering only; the asm path uses the host's)
    uint64_t fpsr;           // 328
    uint64_t excl_val_hi;    // 336: upper half of a 128-bit exclusive pair (LDXP/LDAXP of two X registers)
    uint64_t _pad0;          // 344
    float fp_th_s[4];        // 352: FP result check threshold, every lane (rt_fpcr_threshold, runtime/simd_fp.h FOKT)
    double fp_th_d[2];       // 368
    __uint128_t fp_arg[3];   // 384: operands of a vector FP op handed to its slow path (runtime/simd_fp.h FN(vredo))
    uint8_t _pad[512 - 432];
    __uint128_t v[32];       // 512
} Cpu;

_Static_assert(offsetof(Cpu, sp) == 248 && offsetof(Cpu, sp) == offsetof(Cpu, x[31]), "sp");
_Static_assert(offsetof(Cpu, pc) == 264, "pc");
_Static_assert(offsetof(Cpu, nzcv) == 272, "nzcv");
_Static_assert(offsetof(Cpu, fpcr) == 320, "fpcr");
_Static_assert(offsetof(Cpu, fpsr) == 328, "fpsr");
_Static_assert(offsetof(Cpu, fp_th_s) == 352 && offsetof(Cpu, fp_th_d) == 368, "fp_th");
_Static_assert(offsetof(Cpu, fp_arg) == 384, "fp_arg");
_Static_assert(offsetof(Cpu, v) == 512, "v");

typedef void (*GuestFn)(Cpu *);

// The Cpu pointer a generated function works with (recomp/gen.py fn_head: `Cpu *const c = rt_cpu_rebase(c_);`). It is
// the same address, but clang sees it only as an opaque c_ + 128 minus 128, so it keeps c_ + 128 in a register and
// reaches fields 0..255 (x0-x30, sp) with an 8-bit displacement instead of a 32-bit one: 3 bytes less per access.
// Callers still pass and receive the plain pointer. (Based on TotK Recomp.)
static inline __attribute__((always_inline)) Cpu *rt_cpu_rebase(Cpu *p) {
    char *b = (char *)p + 128;
    __asm__("" : "+r"(b));
    return (Cpu *)(b - 128);
}

// ---- runtime services (runtime/*.c)
int rt_mod_menu_select(uint64_t controller);
void rt_mod_menu_install(uint64_t controller);
void rt_mod_menu_invalidate(void);
int rt_mod_menu_row(Cpu *c);
int rt_mod_screen_row(Cpu *c);
uint64_t rt_mod_menu_label(uint64_t view,uint64_t level,uint64_t visible,uint64_t message);
uint64_t rt_mod_menu_message(uint64_t view,uint64_t level,uint64_t span,uint64_t offset,uint64_t original);
int rt_battle_results_ask(Cpu *c);             // battle_results.c: 1 = answered "is a notice still up" for the game
int rt_battle_results_hold(Cpu *c);            // 1 = this notice piece stands still this frame
int rt_battle_spoils_step(Cpu *c);             // battle_spoils.c: the spoils window without showing it
int rt_battle_spoils_open(Cpu *c);
int rt_battle_spoils_busy(Cpu *c);
int rt_battle_spoils_hud(Cpu *c);
void rt_watch_family(Cpu *c);                // game_watch.c: the game counts a defeat for the enemy's family (x0)
void rt_watch_dying(uint64_t part);          // game_watch.c: the enemy (its battle part) whose defeat is reported next
void rt_field_defeat(Cpu *c);                 // game_field.c: the game reported a defeated enemy (w1 = its row)
void rt_field_chest(uint32_t enemy, uint32_t rank);   // game_field.c: a defeated enemy (its row) leaves a chest of that rank
void rt_watch_jump(Cpu *c);                  // game_watch.c: the game asks for a map jump (x0 = the request)
int rt_feats_row(Cpu *c);                     // feats_tutorial.c: the menu asks the Feats row; 1 = answered
void rt_chest_roll(Cpu *c);                  // chest_roll.c: before the rank roll of a defeated enemy's chest (w2 = bonus)
void rt_field_notice(Cpu *c);                 // game_field.c: the game's own notice window updates (x0)
void rt_battle_music_pick(Cpu *c);             // battle_music.c: before the game picks the music layer to play
void rt_battle_music_lock(Cpu *c, int start);  // battle_music.c: before a battle lock starts or ends
int rt_battle_music_overdrive(Cpu *c);         // battle_music.c: before Overdrive's theme plays; 1 = skip it
void rt_squad_position_step(Cpu *c);           // squad_position.c: a fighter's battle step (x1 its AI object)
int rt_squad_position_queue(Cpu *c);           // squad_position.c: before the AI's queue-an-action function; 1 = held
void rt_squad_position_move(uint64_t mover);  // squad_position.c: before the AI mover's update (x0)
void rt_file_cancel_check(uint64_t holder);   // file_cancel.c: a file holder may only cancel its own read
void rt_load_menu_update(uint64_t menu);   // load_menu.c: the main menu's Data row (Save and Load)
int rt_load_menu_handler(Cpu *c);
int rt_load_menu_label(Cpu *c);
void rt_coop_controller_update(Cpu *c, uint64_t controller);   // coop_game.c: the co-op session's step
int rt_coop_start_host(Cpu *c);         // coop_start.c, the co-op session's start: 1 = answered, as in the next five
int rt_coop_start_join(Cpu *c);
int rt_coop_start_config(Cpu *c);
int rt_coop_start_connection(Cpu *c);
void rt_coop_start_left(Cpu *c);       // and a station that left it
int rt_coop_start_over(Cpu *c);         // and its end at the title
int rt_coop_topic_allocator(Cpu *c);    // coop_topic.c, its messages
int rt_coop_topic_subscribe(Cpu *c);
int rt_coop_topic_publish(Cpu *c);
int rt_coop_player_read(Cpu *c);        // coop_players.c, the players in the world
int rt_coop_skell_read(Cpu *c);         // coop_players.c, the players' Skells
int rt_coop_skell_set(Cpu *c, unsigned at, unsigned n);
void rt_coop_skell_event(Cpu *c);       // coop_players.c, a Skell's events before it stands
void rt_coop_skell_ai_event(Cpu *c);    // coop_players.c, an AI-driven Skell's local events (11f)
int rt_coop_skell_copy_target(Cpu *c);  // coop_players.c, a companion Skell copy's set-target call (11f)
int rt_coop_record_queue(Cpu *c);
int rt_coop_behaviour_move(Cpu *c);   // coop_players.c: a behaviour's movement input, left out for a companion's copy
int rt_coop_record_publish(Cpu *c);   // main+0x4579b0: the action pool's batches go to its publisher (coop_players.c)
void rt_coop_player_dressed(Cpu *c);
void rt_coop_save(Cpu *c);
int rt_coop_member_free(Cpu *c);
void rt_coop_map_travel(Cpu *c);       // main+0x128bc0: a fast travel, noted when the map asks for it (coop_world.c)
void rt_coop_lift(Cpu *c);             // main+0x38fdc8: a lift platform's update (coop_lift.c)
int rt_coop_boss_condition(Cpu *c);    // main+0x383cd0: a spawner's condition method (coop_bosses.c)
void rt_coop_boss_requested(Cpu *c);   // main+0x3835a4: a spawner is asked for its enemies (coop_bosses.c)
void rt_coop_enemy_spawners(Cpu *c);  // main+0x382a10: a placement's update of one spawner (coop_enemies.c)
int rt_coop_enemy_placement(Cpu *c);   // main+0x383e40: a placement's spawning update (coop_enemies.c)
int rt_coop_enemy_spawn(Cpu *c);       // main+0x384c60: an enemy's spawn (coop_enemies.c)
void rt_coop_enemy_body(Cpu *c);       // main+0xfcc90: an enemy body's factory
void rt_coop_enemy_placed(Cpu *c);     // main+0x384f70: a placement's set-up of the body it spawned
void rt_coop_enemy_counted(Cpu *c);   // main+0x1f0a30: an actor's battle counter changes
void rt_coop_enemy_defeated(Cpu *c);  // after main+0x1a426c's call: a copy this game fought, defeated
int rt_coop_spoils_hold(Cpu *c);      // main+0x41e638 from the Battle Spoils window: its pause of the enemies
void rt_coop_record_station(Cpu *c);   // after main+0x45eb50 for a character: the station a record about it goes to (coop_players.c)
void rt_coop_spoils_asked(Cpu *c);     // after main+0x6984c's call: a battle's end has asked for that window
void rt_coop_spoils_closing(Cpu *c);   // before main+0x79f238's call: that window's closing clears the list of spoils
void rt_coop_spoils_due(Cpu *c);       // main+0x40a58c: a battle's end asks for that window when the list has spoils
int rt_coop_battle_over(Cpu *c);       // main+0xf30e0 from main+0x698a8: a battle's end gives its pause back
int rt_coop_enemy_engage(Cpu *c);     // main+0x52050 from main+0x4cd10: the owner's player beside who it fights
void rt_coop_enemy_read(Cpu *c);       // main+0x43b77c: an enemy object's step after a read
int rt_coop_member_pick(Cpu *c);       // main+0x89d2bc: a press on the Active Members screen (coop_players.c)
int rt_coop_member_place(Cpu *c);      // main+0x123890: the command that places a party member (coop_players.c)
void rt_tutorials_tables(void);                // tutorials.c: our tips in the game's tip tables
int rt_tutorial_mark(Cpu *c, uint32_t bits, int set);
int rt_session_test(Cpu *c);            // session_answers.c: 1 = answered the game's session test (x0) for its caller
int rt_sim_connected(Cpu *c);          // sim_online.c: 1 = answered the game's "connected?" (x0) for its receiver and caller
void rt_dev_warp_frame(Cpu *c);         // dev_warp.c: makes XCX_DEV_WARP's and requested warps, on the game thread
void rt_dev_console_command(Cpu *c);    // dev_warp.c: logs the barracks console's opening behind TEST_HOOKS_ON() (main+0x3f2cb0)
void rt_dev_state_load(Cpu *c);         // dev_state.c: applies XCX_DEV_STATE before a load's accepted list is copied
void dev_grant_frame(Cpu *c);           // dev_grant.c: XCX_DEV_GRANT's grants, from rt_dev_warp_frame behind TEST_HOOKS_ON()
void fight_lab_frame(Cpu *c);           // fight_lab.c: the plan line "lab"'s changes, the same way
void test_avatar_frame(Cpu *c);         // test_avatar.c: the calls of the plan lines "face" and "hair", the same way
int rt_render_job(Cpu *c);                 // render_lists.c: the render job and its command lists against the slot flip
void rt_render_list_open(Cpu *c);
void rt_render_list_close(Cpu *c);
int rt_render_list_flip(Cpu *c);
int rt_render_list_free(Cpu *c);       // render_lists.c: a free from another thread waits while a list is open
int rt_map_objects_frame(Cpu *c);       // render_lists.c: the map objects' frame step waits for their manager
void rt_layout_files_setup(Cpu *c);     // layout_files.c: a layout node keeps its layout file until it is destroyed
void rt_layout_files_destroy(Cpu *c);
int rt_layout_files_release(Cpu *c);
void rt_layout_files_update(Cpu *c);
// Entry hook of the native Online screens (recomp/native_ui.py). Nonzero: the call is answered (result in x0) and the
// generated function returns at once.
int rt_native_ui_hook(unsigned id, Cpu *c);
// Whether an add-on owns a squad screen card, read again each time sim_online.c fills the routing table (native_ui_adapter.c).
void rt_native_ui_route_read(void);
// The card the squad screen's cursor starts on (native_ui_adapter.c): in Co-op the first one the add-on serves, else 0.
unsigned rt_native_ui_first_card(void);
void rt_dispatch(Cpu *c);                 // call function at c->pc
void rt_spin_gate(Cpu *c, uint64_t head);  // a pass of a spin wait loop (kernel.c, recomp/patches.py `spin`)
void rt_svc(Cpu *c, uint32_t imm, uint64_t pc);
void rt_brk(Cpu *c, uint32_t imm, uint64_t pc) __attribute__((noreturn));
void rt_udf(Cpu *c, uint64_t pc) __attribute__((noreturn));
uint64_t rt_ticks(void);

// The FP fast paths of runtime/simd_fp.h test FPCR.RMode and the result in one compare: a result is good when its
// magnitude differs from c->fp_th_*. In round-to-nearest the threshold is the smallest normal, so NaN and +-smallest
// normal fail as before; under a directed RMode it is NaN, both compares are unordered and every result goes through
// the redo path, which rounds in the FPCR mode. It must follow every change of c->fpcr: rt_fpcr_sync sets it (rt_call,
// fiber resume, MSR FPCR all run it before guest code), and so does code that creates a Cpu or copies fpcr into one.
// A zeroed threshold is wrong, not merely slow: it passes +-smallest normal. (Based on TotK Recomp.)
static inline void rt_fpcr_threshold(Cpu *c) {
    int directed = (c->fpcr & (3u << 22)) != 0;
    for (int i = 0; i < 4; i++) c->fp_th_s[i] = directed ? __builtin_nanf("") : 0x1p-126f;
    for (int i = 0; i < 2; i++) c->fp_th_d[i] = directed ? __builtin_nan("") : 0x1p-1022;
}

#if defined(__aarch64__)
static inline uint64_t rt_get_fpcr(void) { uint64_t v; __asm__ volatile("mrs %0, fpcr" : "=r"(v)); return v; }
static inline uint64_t rt_get_fpsr(void) { uint64_t v; __asm__ volatile("mrs %0, fpsr" : "=r"(v)); return v; }
static inline void rt_set_fpcr(uint64_t v) { __asm__ volatile("msr fpcr, %0" :: "r"(v)); }
static inline void rt_set_fpsr(uint64_t v) { __asm__ volatile("msr fpsr, %0" :: "r"(v)); }
static inline void rt_fpcr_sync(Cpu *c) { rt_fpcr_threshold(c); }
#else
// Host FP state is not the guest's here: code lifted with --simd=c keeps FPCR/FPSR in Cpu (c->fpcr, zeroed
// with the Cpu), so the host-side reset in thread start-up has nothing to do.
static inline uint64_t rt_get_fpcr(void) { return 0; }
static inline uint64_t rt_get_fpsr(void) { return 0; }
static inline void rt_set_fpcr(uint64_t v) { (void)v; }
static inline void rt_set_fpsr(uint64_t v) { (void)v; }
// The MXCSR of a host thread running guest code mirrors c->fpcr: FTZ|DAZ = FPCR.FZ, RC = nearest (FPCR.RMode takes
// the slow paths of runtime/simd.h, which switch RC around one operation). The FP helpers rely on it without checking,
// so it is set wherever FPCR or the host FP context changes: MSR FPCR (recomp/lifter.py), rt_call (thread and fiber
// entry, host code calling guest code), fiber resume (runtime/kernel.c fiber_resumed; fibers keep their own MXCSR).
// It also sets the FP result check threshold (rt_fpcr_threshold).
static inline void rt_fpcr_sync(Cpu *c) {
    rt_fpcr_threshold(c);
    unsigned cur = __builtin_ia32_stmxcsr();
    unsigned want = (cur & ~0xE040u) | (c->fpcr & (1u << 24) ? 0x8040u : 0);   // FTZ 0x8000, DAZ 0x40, RC 0x6000
    if (cur != want) __builtin_ia32_ldmxcsr(want);
}
#endif

// ---- memory: guest addresses are host addresses
typedef uint16_t __attribute__((aligned(1), may_alias)) u16u;
typedef uint32_t __attribute__((aligned(1), may_alias)) u32u;
typedef uint64_t __attribute__((aligned(1), may_alias)) u64u;
typedef uint8_t __attribute__((may_alias)) u8a;

// Function-entry profiler (runtime/fnprof.c, LARECOMP_FNPROF): one predictable branch per call when off.
extern volatile int g_fnprof;
void fnprof_hit(uint64_t addr, uint64_t lr, uint64_t x0);
#define FN_ENTER(a) do { if (__builtin_expect(g_fnprof, 0)) fnprof_hit(a, c->x[30], c->x[0]); } while (0)

#define LD8(a)  (*(const u8a *)(uintptr_t)(a))
#define LD16(a) (*(const u16u *)(uintptr_t)(a))
#define LD32(a) (*(const u32u *)(uintptr_t)(a))
#define LD64(a) (*(const u64u *)(uintptr_t)(a))
#define ST8(a, v)  (*(u8a *)(uintptr_t)(a) = (uint8_t)(v))
#define ST16(a, v) (*(u16u *)(uintptr_t)(a) = (uint16_t)(v))
#define ST32(a, v) (*(u32u *)(uintptr_t)(a) = (uint32_t)(v))
#define ST64(a, v) (*(u64u *)(uintptr_t)(a) = (uint64_t)(v))

// ---- exclusive monitor (emulated with compare-and-swap)
#define EXCL(N, T)                                                                         \
    static inline uint64_t ldx##N(Cpu *c, uint64_t a) {                                    \
        T v = __atomic_load_n((T *)(uintptr_t)a, __ATOMIC_ACQUIRE);                        \
        c->excl_addr = a;                                                                  \
        c->excl_val = v;                                                                   \
        return v;                                                                          \
    }                                                                                      \
    static inline uint32_t stx##N(Cpu *c, uint64_t a, uint64_t v) {                        \
        if (c->excl_addr != a) return 1;                                                   \
        c->excl_addr = ~0ull;                                                              \
        T expected = (T)c->excl_val;                                                       \
        return !__atomic_compare_exchange_n((T *)(uintptr_t)a, &expected, (T)v, 0,         \
                                            __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);           \
    }                                                                                      \
    static inline uint64_t lda##N(uint64_t a) {                                            \
        return __atomic_load_n((T *)(uintptr_t)a, __ATOMIC_ACQUIRE);                       \
    }                                                                                      \
    static inline void stl##N(uint64_t a, uint64_t v) {                                    \
        __atomic_store_n((T *)(uintptr_t)a, (T)v, __ATOMIC_RELEASE);                       \
    }
EXCL(8, uint8_t)
EXCL(16, uint16_t)
EXCL(32, uint32_t)
EXCL(64, uint64_t)

// Exclusive pair of two X registers: one 16-byte-aligned 128-bit access (cmpxchg16b; x86-64-v3 has CX16).
// A pair of two W registers is a 64-bit exclusive and uses ldx64/stx64.
static inline __uint128_t ldxp128(Cpu *c, uint64_t a) {
    __uint128_t v = __atomic_load_n((__uint128_t *)(uintptr_t)a, __ATOMIC_ACQUIRE);
    c->excl_addr = a;
    c->excl_val = (uint64_t)v;
    c->excl_val_hi = (uint64_t)(v >> 64);
    return v;
}
static inline uint32_t stxp128(Cpu *c, uint64_t a, uint64_t lo, uint64_t hi) {
    if (c->excl_addr != a) return 1;
    c->excl_addr = ~0ull;
    __uint128_t expected = ((__uint128_t)c->excl_val_hi << 64) | c->excl_val;
    __uint128_t v = ((__uint128_t)hi << 64) | lo;
    return !__atomic_compare_exchange_n((__uint128_t *)(uintptr_t)a, &expected, v, 0, __ATOMIC_SEQ_CST,
                                        __ATOMIC_SEQ_CST);
}

// ---- LSE atomics (ARMv8.1; the A57 lacks them, the SDK carries them behind a CPU feature check).
// Add, clear, xor, set and swap map to __atomic builtins in the lifter; min/max need a CAS loop. Return the old value.
#define ATOMIC_MINMAX(N, T, S)                                                             \
    static inline T atomic_smax##N(uint64_t a, T v) {                                      \
        T o = __atomic_load_n((T *)(uintptr_t)a, __ATOMIC_RELAXED);                        \
        while (!__atomic_compare_exchange_n((T *)(uintptr_t)a, &o, (S)o > (S)v ? o : v, 1, \
                                            __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {}        \
        return o;                                                                          \
    }                                                                                      \
    static inline T atomic_smin##N(uint64_t a, T v) {                                      \
        T o = __atomic_load_n((T *)(uintptr_t)a, __ATOMIC_RELAXED);                        \
        while (!__atomic_compare_exchange_n((T *)(uintptr_t)a, &o, (S)o < (S)v ? o : v, 1, \
                                            __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {}        \
        return o;                                                                          \
    }                                                                                      \
    static inline T atomic_umax##N(uint64_t a, T v) {                                      \
        T o = __atomic_load_n((T *)(uintptr_t)a, __ATOMIC_RELAXED);                        \
        while (!__atomic_compare_exchange_n((T *)(uintptr_t)a, &o, o > v ? o : v, 1,       \
                                            __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {}        \
        return o;                                                                          \
    }                                                                                      \
    static inline T atomic_umin##N(uint64_t a, T v) {                                      \
        T o = __atomic_load_n((T *)(uintptr_t)a, __ATOMIC_RELAXED);                        \
        while (!__atomic_compare_exchange_n((T *)(uintptr_t)a, &o, o < v ? o : v, 1,       \
                                            __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {}        \
        return o;                                                                          \
    }
ATOMIC_MINMAX(8, uint8_t, int8_t)
ATOMIC_MINMAX(16, uint16_t, int16_t)
ATOMIC_MINMAX(32, uint32_t, int32_t)
ATOMIC_MINMAX(64, uint64_t, int64_t)

// ---- flags (packed NZCV in bits 31..28)
#define FLAG_N(c) (((c)->nzcv >> 31) & 1)
#define FLAG_Z(c) (((c)->nzcv >> 30) & 1)
#define FLAG_C(c) (((c)->nzcv >> 29) & 1)
#define FLAG_V(c) (((c)->nzcv >> 28) & 1)
#define COND_EQ(c) (FLAG_Z(c))
#define COND_NE(c) (!FLAG_Z(c))
#define COND_CS(c) (FLAG_C(c))
#define COND_CC(c) (!FLAG_C(c))
#define COND_MI(c) (FLAG_N(c))
#define COND_PL(c) (!FLAG_N(c))
#define COND_VS(c) (FLAG_V(c))
#define COND_VC(c) (!FLAG_V(c))
#define COND_HI(c) (FLAG_C(c) && !FLAG_Z(c))
#define COND_LS(c) (!(FLAG_C(c) && !FLAG_Z(c)))
#define COND_GE(c) (FLAG_N(c) == FLAG_V(c))
#define COND_LT(c) (FLAG_N(c) != FLAG_V(c))
#define COND_GT(c) (!FLAG_Z(c) && FLAG_N(c) == FLAG_V(c))
#define COND_LE(c) (!(!FLAG_Z(c) && FLAG_N(c) == FLAG_V(c)))

#define MKFLAGS(n, z, cy, v) \
    (((uint64_t)(n) << 31) | ((uint64_t)(z) << 30) | ((uint64_t)(cy) << 29) | ((uint64_t)(v) << 28))

static inline uint64_t adds64(Cpu *c, uint64_t a, uint64_t b) {
    uint64_t r = a + b;
    c->nzcv = MKFLAGS(r >> 63, r == 0, r < a, ((a ^ r) & (b ^ r)) >> 63);
    return r;
}
static inline uint64_t subs64(Cpu *c, uint64_t a, uint64_t b) {
    uint64_t r = a - b;
    c->nzcv = MKFLAGS(r >> 63, r == 0, a >= b, ((a ^ b) & (a ^ r)) >> 63);
    return r;
}
static inline uint32_t adds32(Cpu *c, uint32_t a, uint32_t b) {
    uint32_t r = a + b;
    c->nzcv = MKFLAGS(r >> 31, r == 0, r < a, ((a ^ r) & (b ^ r)) >> 31);
    return r;
}
static inline uint32_t subs32(Cpu *c, uint32_t a, uint32_t b) {
    uint32_t r = a - b;
    c->nzcv = MKFLAGS(r >> 31, r == 0, a >= b, ((a ^ b) & (a ^ r)) >> 31);
    return r;
}
static inline uint64_t logic64(Cpu *c, uint64_t r) { c->nzcv = MKFLAGS(r >> 63, r == 0, 0, 0); return r; }
static inline uint32_t logic32(Cpu *c, uint32_t r) { c->nzcv = MKFLAGS(r >> 31, r == 0, 0, 0); return r; }

#define ADC_IMPL(N, S)                                                                     \
    static inline uint##N##_t adc##N(Cpu *c, uint##N##_t a, uint##N##_t b) {               \
        return a + b + (uint##N##_t)FLAG_C(c);                                             \
    }                                                                                      \
    static inline uint##N##_t sbc##N(Cpu *c, uint##N##_t a, uint##N##_t b) {               \
        return a - b - 1 + (uint##N##_t)FLAG_C(c);                                         \
    }                                                                                      \
    static inline uint##N##_t adcs##N(Cpu *c, uint##N##_t a, uint##N##_t b) {              \
        uint##N##_t cin = FLAG_C(c), r = a + b + cin;                                      \
        int carry = cin ? r <= a : r < a;                                                  \
        c->nzcv = MKFLAGS(r >> (N - 1), r == 0, carry, ((a ^ r) & (b ^ r)) >> (N - 1));    \
        return r;                                                                          \
    }                                                                                      \
    static inline uint##N##_t sbcs##N(Cpu *c, uint##N##_t a, uint##N##_t b) {              \
        return adcs##N(c, a, (uint##N##_t)~b);                                             \
    }
ADC_IMPL(64, )
ADC_IMPL(32, )

// ---- function-local flags (recomp/flags.py)
// Generated functions keep NZCV in a local Flags F, never in c->nzcv. A definition of a known kind stores its
// operands (a - b, a + b, or a logic result in a); fc_<kind>(&F, CC_xx) computes a condition from them, so a compare
// and its branch become one host compare. F.nz holds the packed form for definitions only known packed (CCMP, FCMP,
// MSR, ADCS) and for readers that several kinds of definition reach. Every helper is always inlined with a constant
// condition, so F stays in registers and only the condition's own arithmetic remains.
typedef struct { uint64_t a, b, nz; } Flags;
enum { CC_EQ, CC_NE, CC_CS, CC_CC, CC_MI, CC_PL, CC_VS, CC_VC, CC_HI, CC_LS, CC_GE, CC_LT, CC_GT, CC_LE };
#define CPU_FL static inline __attribute__((always_inline))

CPU_FL int fl_cond(int cc, int n, int z, int cy, int v) {
    switch (cc) {
    case CC_EQ: return z;
    case CC_NE: return !z;
    case CC_CS: return cy;
    case CC_CC: return !cy;
    case CC_MI: return n;
    case CC_PL: return !n;
    case CC_VS: return v;
    case CC_VC: return !v;
    case CC_HI: return cy && !z;
    case CC_LS: return !cy || z;
    case CC_GE: return n == v;
    case CC_LT: return n != v;
    case CC_GT: return !z && n == v;
    default: return z || n != v;
    }
}

// Subtract (SUBS, CMP): conditions as host compares of the operands.
#define FL_SUB(N, U, S)                                                                    \
    CPU_FL U fsub##N(Flags *f, U a, U b) { f->a = a; f->b = b; return (U)(a - b); }            \
    CPU_FL int fc_sub##N(const Flags *f, int cc) {                                             \
        U a = (U)f->a, b = (U)f->b, r = (U)(a - b);                                        \
        switch (cc) {                                                                      \
        case CC_EQ: return a == b;                                                         \
        case CC_NE: return a != b;                                                         \
        case CC_CS: return a >= b;                                                         \
        case CC_CC: return a < b;                                                          \
        case CC_MI: return (S)r < 0;                                                       \
        case CC_PL: return (S)r >= 0;                                                      \
        case CC_VS: return (S)((a ^ b) & (a ^ r)) < 0;                                     \
        case CC_VC: return (S)((a ^ b) & (a ^ r)) >= 0;                                    \
        case CC_HI: return a > b;                                                          \
        case CC_LS: return a <= b;                                                         \
        case CC_GE: return (S)a >= (S)b;                                                   \
        case CC_LT: return (S)a < (S)b;                                                    \
        case CC_GT: return (S)a > (S)b;                                                    \
        default: return (S)a <= (S)b;                                                      \
        }                                                                                  \
    }                                                                                      \
    CPU_FL uint64_t nz_sub##N(U a, U b) {                                                      \
        U r = (U)(a - b);                                                                  \
        return MKFLAGS((S)r < 0, r == 0, a >= b, (S)((a ^ b) & (a ^ r)) < 0);              \
    }                                                                                      \
    CPU_FL uint64_t fnz_sub##N(const Flags *f) { return nz_sub##N((U)f->a, (U)f->b); }
FL_SUB(64, uint64_t, int64_t)
FL_SUB(32, uint32_t, int32_t)

// Add (ADDS, CMN) and logic results (ANDS, TST, BICS): conditions from N, Z, C, V.
#define FL_ADD(N, U, S)                                                                    \
    CPU_FL U fadd##N(Flags *f, U a, U b) { f->a = a; f->b = b; return (U)(a + b); }            \
    CPU_FL uint64_t nz_add##N(U a, U b) {                                                      \
        U r = (U)(a + b);                                                                  \
        return MKFLAGS((S)r < 0, r == 0, r < a, (S)((a ^ r) & (b ^ r)) < 0);               \
    }                                                                                      \
    CPU_FL int fc_add##N(const Flags *f, int cc) {                                             \
        U a = (U)f->a, b = (U)f->b, r = (U)(a + b);                                        \
        return fl_cond(cc, (S)r < 0, r == 0, r < a, (S)((a ^ r) & (b ^ r)) < 0);           \
    }                                                                                      \
    CPU_FL uint64_t fnz_add##N(const Flags *f) { return nz_add##N((U)f->a, (U)f->b); }         \
    CPU_FL U flogic##N(Flags *f, U r) { f->a = r; return r; }                                  \
    CPU_FL int fc_logic##N(const Flags *f, int cc) {                                           \
        U r = (U)f->a;                                                                     \
        return fl_cond(cc, (S)r < 0, r == 0, 0, 0);                                        \
    }                                                                                      \
    CPU_FL uint64_t fnz_logic##N(const Flags *f) { return MKFLAGS((S)f->a < 0, (U)f->a == 0, 0, 0); }
FL_ADD(64, uint64_t, int64_t)
FL_ADD(32, uint32_t, int32_t)

// Packed flags.
CPU_FL int fc_nz(const Flags *f, int cc) {
    return fl_cond(cc, f->nz >> 31 & 1, f->nz >> 30 & 1, f->nz >> 29 & 1, f->nz >> 28 & 1);
}
CPU_FL uint64_t fnz_nz(const Flags *f) { return f->nz; }

// ADC, SBC, ADCS, SBCS with the carry in from F.
#define FL_ADC(N, U)                                                                       \
    CPU_FL U adc##N##f(int cin, U a, U b) { return (U)(a + b + (U)cin); }                      \
    CPU_FL U sbc##N##f(int cin, U a, U b) { return (U)(a - b - 1 + (U)cin); }                  \
    CPU_FL U adcs##N##f(Flags *f, int cin, U a, U b) {                                         \
        U r = (U)(a + b + (U)cin);                                                         \
        int carry = cin ? r <= a : r < a;                                                  \
        f->nz = MKFLAGS(r >> (N - 1), r == 0, carry, ((a ^ r) & (b ^ r)) >> (N - 1));      \
        return r;                                                                          \
    }                                                                                      \
    CPU_FL U sbcs##N##f(Flags *f, int cin, U a, U b) { return adcs##N##f(f, cin, a, (U)~b); }
FL_ADC(64, uint64_t)
FL_ADC(32, uint32_t)
#undef CPU_FL

// ---- bit ops
#define ROR64(v, r) ((uint64_t)(v) >> ((r) & 63) | (uint64_t)(v) << ((64 - ((r) & 63)) & 63))
#define ROR32(v, r) ((uint32_t)(v) >> ((r) & 31) | (uint32_t)(v) << ((32 - ((r) & 31)) & 31))
static inline uint64_t clz64(uint64_t v) { return v ? __builtin_clzll(v) : 64; }
static inline uint32_t clz32(uint32_t v) { return v ? __builtin_clz(v) : 32; }
static inline uint64_t cls64(uint64_t v) { return clz64(v ^ (uint64_t)((int64_t)v >> 1)) - 1; }
static inline uint32_t cls32(uint32_t v) { return clz32(v ^ (uint32_t)((int32_t)v >> 1)) - 1; }
static inline uint64_t rbit64(uint64_t v) { return __builtin_bitreverse64(v); }
static inline uint32_t rbit32(uint32_t v) { return __builtin_bitreverse32(v); }
static inline uint32_t rev16_32(uint32_t v) { return ((v & 0x00ff00ffu) << 8) | ((v >> 8) & 0x00ff00ffu); }
static inline uint64_t rev16_64(uint64_t v) {
    return ((v & 0x00ff00ff00ff00ffull) << 8) | ((v >> 8) & 0x00ff00ff00ff00ffull);
}
static inline uint64_t rev32_64(uint64_t v) {
    return ((uint64_t)__builtin_bswap32((uint32_t)v)) | ((uint64_t)__builtin_bswap32((uint32_t)(v >> 32)) << 32);
}
static inline uint64_t udiv64(uint64_t a, uint64_t b) { return b ? a / b : 0; }
static inline uint32_t udiv32(uint32_t a, uint32_t b) { return b ? a / b : 0; }
static inline uint64_t sdiv64(uint64_t a, uint64_t b) {
    if (!b) return 0;
    if ((int64_t)a == INT64_MIN && (int64_t)b == -1) return a;
    return (uint64_t)((int64_t)a / (int64_t)b);
}
static inline uint32_t sdiv32(uint32_t a, uint32_t b) {
    if (!b) return 0;
    if ((int32_t)a == INT32_MIN && (int32_t)b == -1) return a;
    return (uint32_t)((int32_t)a / (int32_t)b);
}

// Portable FP/SIMD helpers for code lifted with --simd=c (default off AArch64; gen.py includes simd.h itself
// in that mode, so AArch64 hosts can build it too).
#if !defined(__cplusplus) && !defined(__aarch64__)
#include "simd.h"
#endif
