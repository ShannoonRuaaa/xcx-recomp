// NVN front end, command-buffer slice: command buffers, their memory, recording
// as op records (nvn_obj.h), recording copies behind command handles, and the submit-time resolution of deferred binds
// (nvn_submit_prepare, called by nvnQueueSubmitCommands in nvn_api_core.c). Ported from MacNativeGames
// games/totk/third_party/d2r_gfx/gfx/nvn/hle_nvn.c @ b75be8cf (MIT, Copyright (c) 2026 jhaizhou; origin d2r-mobile),
// lines 647-1062, 1261-1286, 1486-1760 and 1975-1990, and the *Deferred and memory-callback entry points of
// xcx_nvn_ext.c in the same directory. Metal, mach, the translation thread, Apple diagnostics, the per-frame
// statistics and the long-session sweeps (copy marks in control memory, texture pin sweep) dropped.
//
// Records are written into a growable host buffer per command buffer, never into the game's command memory: games hand
// the same command memory to several command buffers recording at once (budgeted for real NVN encodings), and our
// records are larger. The game's command and control memory is accounted only. EndRecording copies the finished
// recording into host memory; the handle is that copy (a flat OP_BEGIN ... OP_END sequence) and lives until the game
// adds the same control memory again. CallCommands and CopyCommands inline the called recording, so copies hold no
// OP_CALL or OP_JUMP.
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "appendage_glyph.h"
#include "host.h"
#include "layout.h"
#include "nvn_api.h"
#include "nvn_hmap.h"
#include "platform/platform.h"
#include "test_hooks.h"

#define CMD_MAGIC MAGIC('C', 'M', 'D', 'B')
#define COPY_MAGIC 0x59504f43444d43ull     // "CMDCOPY": prefix of a live recording copy
#define OP_RESERVE 24                       // room always kept at the end of the recording buffer
#define MIN_COMMAND_SIZE 512                // NVN_DEVICE_INFO_COMMAND_BUFFER_MIN_COMMAND_SIZE (nvn_api_core.c devinfo)
#define MIN_CONTROL_SIZE 256                // NVN_DEVICE_INFO_COMMAND_BUFFER_MIN_CONTROL_SIZE
#define CTL_PER_RECORDING 64                // control memory one recording is reported to use
#define COPY_PAGE_SHIFT 16                  // recording copy index granularity (release_copies)

static cmd_t *cmd_of(const Cpu *c) { return arg_p(c, 0); }

// ---------- memory callbacks
// NVN calls the game's memory callback when a recording needs command or control memory and none is left. Records
// live in host memory here, so the callback is called only where the hardware certainly would: a recording starts
// without any command memory, or ends without any control memory. It runs on the calling guest thread through
// rt_call; whatever memory it adds is accounted. Set{Command,Control}MemoryCallbackEnabled(false) suppress it.
enum { CB_NO_COMMAND = 1, CB_NO_CONTROL = 2 };
static PlatMutex cb_lock = PLAT_MUTEX_INIT;
static nvn_hmap cb_off = {.klen = 8};       // command buffer -> disabled callback kinds | 0x100

static unsigned cb_disabled(const cmd_t *o) {
    plat_mutex_lock_shared(&cb_lock);
    uintptr_t v = (uintptr_t)nvn_hm_get(&cb_off, &o);
    plat_mutex_unlock_shared(&cb_lock);
    return (unsigned)v & 0xff;
}

static void cb_set_disabled(const cmd_t *o, unsigned kind, int disabled) {
    plat_mutex_lock(&cb_lock);
    unsigned v = (unsigned)(uintptr_t)nvn_hm_get(&cb_off, &o) & 0xff;
    v = disabled ? v | kind : v & ~kind;
    if (v) nvn_hm_put(&cb_off, &o, (void *)(uintptr_t)(v | 0x100));
    else nvn_hm_del(&cb_off, &o);
    plat_mutex_unlock(&cb_lock);
}

static void memory_event(Cpu *c, cmd_t *o, int event, uint64_t min) {
    if (!o->cb || (cb_disabled(o) & (event == NVN_COMMAND_BUFFER_MEMORY_EVENT_OUT_OF_COMMAND_MEMORY ? CB_NO_COMMAND
                                                                                                     : CB_NO_CONTROL)))
        return;
    NVN_LOG("command buffer %p: memory callback %p (%s memory, %llu bytes)", (void *)o, (void *)o->cb,
            event == NVN_COMMAND_BUFFER_MEMORY_EVENT_OUT_OF_COMMAND_MEMORY ? "command" : "control",
            (unsigned long long)min);
    rt_call(c, (uint64_t)(uintptr_t)o->cb, 4, (uint64_t)(uintptr_t)o, (uint64_t)event, min,
            (uint64_t)(uintptr_t)o->cb_data);
}

// ---------- recording buffer
static void put_hdr(uint8_t *p, uint32_t op, uint32_t size) {
    op_hdr h = {op, size};
    memcpy(p, &h, sizeof h);
}

static void cmd_reserve(cmd_t *o, size_t need) {
    if (o->seg && o->cur + need + OP_RESERVE <= o->end) return;
    size_t used = o->seg ? (size_t)(o->cur - o->seg) : 0;
    size_t cap = o->seg ? (size_t)(o->end - o->seg) : 0;
    if (!cap) cap = 64 << 10;
    while (used + need + OP_RESERVE > cap) cap *= 2;
    uint8_t *b = realloc(o->seg, cap);
    if (!b) rt_fatal("nvn: command recording buffer of %zu bytes", cap);
    o->seg = b;
    o->cur = b + used;
    o->end = b + cap;
}

// Space for one record (header included); the header's op is filled by the caller.
static uint8_t *cmd_alloc(cmd_t *o, uint32_t size) {
    size = (size + 7) & ~7u;
    cmd_reserve(o, size);
    uint8_t *p = o->cur;
    o->cur += size;
    o->cmd_used += size;
    o->hw_used += size;
    o->last_rec = size;
    put_hdr(p, 0, size);
    return p;
}

// The game sums nvnCommandBufferGetCommandMemoryUsed over recordings to size resource heaps, so usage must be what the
// real NVN push-buffer encoding takes, not our record size. Known encodings (Maxwell methods, from a real recording):
// DrawElements 12 words, DrawElementsBaseVertex 11, BindVertexAttribState 1+16, BindVertexStreamState 16+n,
// BindVertexBuffer 6 words each.
static void hw_fix(cmd_t *o, size_t bytes) {
    o->hw_used += bytes;
    o->hw_used -= o->last_rec;
    o->last_rec = bytes;
}

// A zeroed payload of one record.
static void *rec(cmd_t *o, uint32_t op, size_t payload) {
    uint32_t sz = (uint32_t)((8 + payload + 7) & ~(size_t)7);
    uint8_t *p = cmd_alloc(o, sz);
    put_hdr(p, op, sz);
    memset(p + 8, 0, sz - 8);
    return p + 8;
}
#define REC(o, OP, T) ((T *)rec((o), (OP), sizeof(T)))
// Array-carrying binds take the prefix fields plus n elements; the replay reads only the first n.
#define RECN(o, OP, T, ARR, N) ((T *)rec((o), (OP), offsetof(T, ARR) + sizeof(((T *)0)->ARR[0]) * (size_t)(N)))

static void copy_view(view_t *dst, uint8_t *has, const NVNtextureView *v) {
    *has = v != NULL;
    if (v) *dst = *(const view_t *)v;
}

// ---------- texture and program pins
// Recordings refer to textures and programs by pointer, but the game may finalize or reuse an NVNtexture or
// NVNprogram after recording and before the submit (NVN itself captured only GPU state). Records therefore point at
// an immutable host copy per initialization serial. Programs also carry CPU-side 0x880-byte shader control sections
// that the guest may free right after Finalize/SetShaders, so those are copied and deduplicated by content too.
static PlatMutex pin_lock = PLAT_MUTEX_INIT;
static PlatMutex ctl_lock = PLAT_MUTEX_INIT;
static nvn_hmap pins = {.klen = 8};         // serial -> tex_t copy
static uint64_t prog_pin_count;

#define PROG_CONTROL_SIZE 0x880
typedef struct CtlNode { struct CtlNode *next; uint64_t hash; uint8_t bytes[PROG_CONTROL_SIZE]; } CtlNode;
static CtlNode **ctl_tab;
static uint32_t ctl_cap, ctl_n;

const void *nvn_pin_shader_control(const void *ctl) {
    if (!ctl) return NULL;
    uint64_t h = nvn_hm_hash(ctl, PROG_CONTROL_SIZE);
    plat_mutex_lock_shared(&ctl_lock);
    if (ctl_cap) {
        for (const CtlNode *n = ctl_tab[h & (ctl_cap - 1)]; n; n = n->next)
            if (n->hash == h && !memcmp(n->bytes, ctl, PROG_CONTROL_SIZE)) {
                plat_mutex_unlock_shared(&ctl_lock);
                return n->bytes;
            }
    }
    plat_mutex_unlock_shared(&ctl_lock);
    plat_mutex_lock(&ctl_lock);
    if (!ctl_cap) {
        ctl_cap = 2048;
        ctl_tab = calloc(ctl_cap, sizeof *ctl_tab);
        if (!ctl_tab) rt_fatal("nvn: out of memory (shader control cache)");
    }
    uint32_t idx = (uint32_t)h & (ctl_cap - 1);
    for (const CtlNode *n = ctl_tab[idx]; n; n = n->next)
        if (n->hash == h && !memcmp(n->bytes, ctl, PROG_CONTROL_SIZE)) {
            plat_mutex_unlock(&ctl_lock);
            return n->bytes;
        }
    if (ctl_n >= ctl_cap) {
        uint32_t ncap = ctl_cap * 2;
        CtlNode **ntab = calloc(ncap, sizeof *ntab);
        if (!ntab) rt_fatal("nvn: out of memory (shader control cache grow)");
        for (uint32_t i = 0; i < ctl_cap; i++) {
            for (CtlNode *n = ctl_tab[i], *nx; n; n = nx) {
                nx = n->next;
                uint32_t ni = (uint32_t)n->hash & (ncap - 1);
                n->next = ntab[ni];
                ntab[ni] = n;
            }
        }
        free(ctl_tab);
        ctl_tab = ntab;
        ctl_cap = ncap;
        idx = (uint32_t)h & (ctl_cap - 1);
    }
    CtlNode *node = malloc(sizeof *node);
    if (!node) rt_fatal("nvn: shader control copy");
    node->hash = h;
    memcpy(node->bytes, ctl, PROG_CONTROL_SIZE);
    node->next = ctl_tab[idx];
    ctl_tab[idx] = node;
    __atomic_store_n(&ctl_n, ctl_n + 1, __ATOMIC_RELAXED);
    plat_mutex_unlock(&ctl_lock);
    return node->bytes;
}

static const tex_t *tex_pin(const NVNtexture *nt) {
    const tex_t *t = (const tex_t *)nt;
    if (!t) return NULL;
    uint64_t serial = t->serial;
    if (!serial) rt_fatal("nvn: a recording references the uninitialized texture object %p", (const void *)t);
    plat_mutex_lock_shared(&pin_lock);
    const tex_t *r = nvn_hm_get(&pins, &serial);
    plat_mutex_unlock_shared(&pin_lock);
    if (r) return r;
    plat_mutex_lock(&pin_lock);
    r = nvn_hm_get(&pins, &serial);
    if (!r) {
        tex_t *copy = malloc(sizeof *copy);
        if (!copy) rt_fatal("nvn: texture pin copy");
        *copy = *t;
        nvn_hm_put(&pins, &serial, copy);
        r = copy;
    }
    plat_mutex_unlock(&pin_lock);
    return r;
}

const prog_t *nvn_pin_program(const prog_t *src) {
    prog_t *copy = malloc(sizeof *copy);
    if (!copy) rt_fatal("nvn: program pin copy");
    *copy = *src;
    copy->pinned = copy;
    __atomic_fetch_add(&prog_pin_count, 1, __ATOMIC_RELAXED);
    return copy;
}

void nvn_program_pin_stats(uint64_t *progs, uint32_t *ctls) {
    if (progs) *progs = __atomic_load_n(&prog_pin_count, __ATOMIC_RELAXED);
    if (ctls) *ctls = __atomic_load_n(&ctl_n, __ATOMIC_RELAXED);
}

static const prog_t *prog_pin(const NVNprogram *np) {
    const prog_t *p = (const prog_t *)np;
    if (!p) return NULL;
    static const prog_t empty = {.magic = NVN_PROG_MAGIC};
    if (p->magic != NVN_PROG_MAGIC) {
        static volatile int32_t logged;
        if (plat_inc32(&logged) <= 8)
            rt_log("nvn: BindProgram called with non-initialized NVNprogram %p (magic %#x, serial %llu)",
                   (const void *)p, p->magic, (unsigned long long)p->serial);
        return &empty;
    }
    const prog_t *r = __atomic_load_n(&p->pinned, __ATOMIC_ACQUIRE);
    return r ? r : &empty;
}

// ---------- recording copies
// A handle points just past a copy_prefix. Copies are indexed by the 64 KiB block of their control-memory position, so
// adding control memory again releases the copies recorded there without walking every live copy. 4 KiB pages cost
// about 500 lookups per AddControlMemory under the exclusive lock (1.4.3 field: 53 calls a frame, 2 MiB ranges, 3.7
// copies per page), and the recording threads waited on it.
typedef struct { uint64_t magic, bytes, made_at, used_at, deferred; } copy_prefix;   // deferred: 0 unknown, 1 none, 2 some
_Static_assert(sizeof(copy_prefix) % 8 == 0, "records stay 8-byte aligned");
typedef struct { uintptr_t lo, hi; uint8_t *copy; } cmd_copy;
typedef struct { cmd_copy *v; uint32_t n, cap; } copy_bucket;
static PlatMutex copy_lock = PLAT_MUTEX_INIT;    // guards the two maps, the counters and every prefix
static nvn_hmap copy_pages = {.klen = 8};   // page -> copy_bucket
static nvn_hmap copy_live = {.klen = 8};    // handle -> copy_prefix of a live copy
static uint64_t ncopies, copy_bytes, copies_made, nsubmits;
// Asynchronous replay: copies released by the game, and per-submission clones, that a queued submission still reads.
// Freed once gfx_replayed_submits() reaches their used_at. Empty with synchronous replay.
static copy_prefix **zombies;
static uint32_t nzombies, cap_zombies;

static void zombie_add(copy_prefix *pf) {   // copy_lock held
    if (nzombies == cap_zombies) {
        cap_zombies = cap_zombies ? cap_zombies * 2 : 64;
        zombies = realloc(zombies, sizeof *zombies * cap_zombies);
        if (!zombies) rt_fatal("nvn: out of memory (released recording copies)");
    }
    zombies[nzombies++] = pf;
}

static void zombie_sweep(uint64_t replayed) {   // copy_lock held
    for (uint32_t i = 0; i < nzombies;) {
        if (zombies[i]->used_at <= replayed) {
            free(zombies[i]);
            zombies[i] = zombies[--nzombies];
        } else {
            i++;
        }
    }
}

static copy_prefix *copy_find(uint64_t handle) {   // copy_lock held
    return nvn_hm_get(&copy_live, &handle);
}

int nvn_handle_live(uint64_t handle) {
    plat_mutex_lock_shared(&copy_lock);
    int live = copy_find(handle) != NULL;
    plat_mutex_unlock_shared(&copy_lock);
    return live;
}

uint64_t nvn_handle_bytes(uint64_t handle) {
    plat_mutex_lock_shared(&copy_lock);
    const copy_prefix *pf = copy_find(handle);
    uint64_t n = pf ? pf->bytes : 0;
    plat_mutex_unlock_shared(&copy_lock);
    return n;
}

// Marks a live copy used by submission now; its size from OP_BEGIN to OP_END inclusive.
static uint64_t copy_touch(uint64_t handle, uint64_t now, const char *what) {
    plat_mutex_lock_shared(&copy_lock);
    copy_prefix *pf = copy_find(handle);
    uint64_t bytes = 0;
    if (pf) __atomic_store_n(&pf->used_at, now, __ATOMIC_RELAXED), bytes = pf->bytes;
    plat_mutex_unlock_shared(&copy_lock);
    if (!pf) rt_fatal("nvn: %s: command handle %#llx is not a live recording (released or never recorded)", what,
                      (unsigned long long)handle);
    return bytes;
}

// The recording [p, p + n), OP_BEGIN to OP_END (the recording buffer is one block: recording emits no OP_JUMP), copied
// into one host block of its exact size. One allocation and one copy: growing the copy record by record cost the
// game's main thread about 1 ms a frame in reallocations and small copies (1.4.3, field).
static uint8_t *flatten_recording(const uint8_t *p, size_t n) {
    uint8_t *out = malloc(sizeof(copy_prefix) + n);
    if (!out) rt_fatal("nvn: command copy allocation");
    memcpy(out + sizeof(copy_prefix), p, n);
    for (size_t at = 0;;) {   // the records stay checked: a corrupt one stops here, not in the replay
        op_hdr h;
        memcpy(&h, p + at, sizeof h);
        if (h.size < 8 || (h.size & 7) || h.op >= OP_COUNT_ || h.op == OP_JUMP || h.op == OP_CALL || at + h.size > n ||
            (!at && h.op != OP_BEGIN))
            rt_fatal("nvn: corrupt recording at %p (op %u size %u)", (const void *)(p + at), h.op, h.size);
        at += h.size;
        if (h.op == OP_END) {
            if (at != n) rt_fatal("nvn: recording at %p ends at %zu of %zu bytes", (const void *)p, at, n);
            break;
        }
    }
    *(copy_prefix *)out = (copy_prefix){COPY_MAGIC, n, 0, 0};
    return out + sizeof(copy_prefix);
}

static void copy_add(uintptr_t lo, uintptr_t hi, uint8_t *copy) {
    copy_prefix *pf = (copy_prefix *)copy - 1;
    uint64_t handle = (uintptr_t)copy;
    uintptr_t page = lo >> COPY_PAGE_SHIFT;
    plat_mutex_lock(&copy_lock);
    pf->made_at = nsubmits;
    copy_bucket *b = nvn_hm_get(&copy_pages, &page);
    if (!b) {
        b = calloc(1, sizeof *b);
        if (!b) rt_fatal("nvn: command copy index");
        nvn_hm_put(&copy_pages, &page, b);
    }
    if (b->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 8;
        b->v = realloc(b->v, b->cap * sizeof *b->v);
        if (!b->v) rt_fatal("nvn: command copy index");
    }
    b->v[b->n++] = (cmd_copy){lo, hi, copy};
    nvn_hm_put(&copy_live, &handle, pf);
    ncopies++;
    copy_bytes += pf->bytes;
    if (++copies_made % 20000 == 0)
        NVN_LOG("recording copies: %llu made, %llu live, %.1f MiB, submit %llu", (unsigned long long)copies_made,
                (unsigned long long)ncopies, copy_bytes / 1048576.0, (unsigned long long)nsubmits);
    plat_mutex_unlock(&copy_lock);
}

// Adding control memory again retires every recording copy made in it (the driver's handle lived there).
static void release_copies(uintptr_t lo, uintptr_t hi) {
    if (hi <= lo) return;
    uint64_t replayed = gfx_replayed_submits();
    plat_mutex_lock(&copy_lock);
    if (nzombies) zombie_sweep(replayed);
    for (uintptr_t pg = lo >> COPY_PAGE_SHIFT; pg <= (hi - 1) >> COPY_PAGE_SHIFT; pg++) {
        copy_bucket *b = nvn_hm_get(&copy_pages, &pg);
        if (!b) continue;
        for (uint32_t i = 0; i < b->n;) {
            cmd_copy *k = &b->v[i];
            if (!(k->lo < hi && lo < k->hi)) { i++; continue; }
            uint64_t handle = (uintptr_t)k->copy;
            copy_prefix *pf = (copy_prefix *)k->copy - 1;
            nvn_hm_del(&copy_live, &handle);
            ncopies--;
            copy_bytes -= pf->bytes;
            pf->magic = 0;
            if (pf->used_at > replayed) zombie_add(pf);   // a queued submission still reads it
            else free(pf);
            b->v[i] = b->v[--b->n];
        }
        if (!b->n) {
            nvn_hm_del(&copy_pages, &pg);
            free(b->v);
            free(b);
        }
    }
    plat_mutex_unlock(&copy_lock);
}

// ---------- CommandBuffer: object and memory
// NVNboolean nvnCommandBufferInitialize(NVNcommandBuffer *cmd, NVNdevice *device): the inline fast-path fields are kept
// at ~0 / 0 so NVN 55 inline code never finds room and calls the API (nvn_obj.h cmd_t)
NVN_API(nvnCommandBufferInitialize) {
    cmd_t *o = cmd_of(c);
    memset(o, 0, sizeof *o);
    o->magic = CMD_MAGIC;
    o->dev = arg_p(c, 1);
    o->inline_cur = ~0ull;
    o->inline_end = 0;
    cb_set_disabled(o, CB_NO_COMMAND | CB_NO_CONTROL, 0);
    ret_x(c, 1);
}
// void nvnCommandBufferFinalize(NVNcommandBuffer *cmd): handles outlive their recorder
NVN_API(nvnCommandBufferFinalize) {
    cmd_t *o = cmd_of(c);
    free(o->seg);
    o->seg = o->cur = o->end = NULL;
    o->magic = 0;
    cb_set_disabled(o, CB_NO_COMMAND | CB_NO_CONTROL, 0);
}
// void nvnCommandBufferSetMemoryCallback(NVNcommandBuffer *cmd, PFNNVNCOMMANDBUFFERMEMORYCALLBACKPROC callback)
NVN_API(nvnCommandBufferSetMemoryCallback) { cmd_of(c)->cb = arg_p(c, 1); }
// void nvnCommandBufferSetMemoryCallbackData(NVNcommandBuffer *cmd, void *data)
NVN_API(nvnCommandBufferSetMemoryCallbackData) { cmd_of(c)->cb_data = arg_p(c, 1); }
// PFNNVNCOMMANDBUFFERMEMORYCALLBACKPROC nvnCommandBufferGetMemoryCallback(const NVNcommandBuffer *cmd)
NVN_API(nvnCommandBufferGetMemoryCallback) { ret_x(c, (uintptr_t)cmd_of(c)->cb); }
// void *nvnCommandBufferGetMemoryCallbackData(const NVNcommandBuffer *cmd) (nvn.h declares it void)
NVN_API(nvnCommandBufferGetMemoryCallbackData) { ret_x(c, (uintptr_t)cmd_of(c)->cb_data); }
// void nvnCommandBufferSetCommandMemoryCallbackEnabled / SetControlMemoryCallbackEnabled(NVNcommandBuffer *cmd,
// NVNboolean enabled) (NVN 55, no prototype in nvn.h)
NVN_API(nvnCommandBufferSetCommandMemoryCallbackEnabled) { cb_set_disabled(cmd_of(c), CB_NO_COMMAND, !nvn_arg_bool(c, 1)); }
NVN_API(nvnCommandBufferSetControlMemoryCallbackEnabled) { cb_set_disabled(cmd_of(c), CB_NO_CONTROL, !nvn_arg_bool(c, 1)); }
// void nvnCommandBufferAddCommandMemory(NVNcommandBuffer *cmd, const NVNmemoryPool *pool, ptrdiff_t offset, size_t size):
// accounting only; command memory can be shared by independent recordings with distinct control memory
NVN_API(nvnCommandBufferAddCommandMemory) {
    cmd_t *o = cmd_of(c);
    const pool_t *p = arg_p(c, 1);
    o->cmd_base = (uintptr_t)(p ? p->mem : NULL) + (uintptr_t)arg_x(c, 2);
    o->game_size = arg_x(c, 3);
    o->cmd_used = 0;
    o->hw_used = 0;
}
// void nvnCommandBufferAddControlMemory(NVNcommandBuffer *cmd, void *memory, size_t size): the SDK encodes handles in
// control memory (sdk+0x444530), so reusing that storage retires the copies recorded there
NVN_API(nvnCommandBufferAddControlMemory) {
    cmd_t *o = cmd_of(c);
    void *m = arg_p(c, 1);
    size_t n = arg_x(c, 2);
    release_copies((uintptr_t)m, (uintptr_t)m + n);
    o->ctl = m;
    o->ctl_size = n;
    o->ctl_used = 0;
}
// size_t nvnCommandBufferGet{Control,Command}Memory{Size,Used,Free}(const NVNcommandBuffer *cmd): usage is bounded by
// the memory the game gave, so the game never sees more used than it provided
static size_t min_size(size_t a, size_t b) { return a < b ? a : b; }
NVN_API(nvnCommandBufferGetControlMemorySize) { ret_x(c, cmd_of(c)->ctl_size); }
NVN_API(nvnCommandBufferGetControlMemoryUsed) { const cmd_t *o = cmd_of(c); ret_x(c, min_size(o->ctl_used, o->ctl_size)); }
NVN_API(nvnCommandBufferGetControlMemoryFree) { const cmd_t *o = cmd_of(c); ret_x(c, o->ctl_size - min_size(o->ctl_used, o->ctl_size)); }
NVN_API(nvnCommandBufferGetCommandMemorySize) { ret_x(c, cmd_of(c)->game_size); }
NVN_API(nvnCommandBufferGetCommandMemoryUsed) { const cmd_t *o = cmd_of(c); ret_x(c, min_size(o->hw_used, o->game_size)); }
NVN_API(nvnCommandBufferGetCommandMemoryFree) { const cmd_t *o = cmd_of(c); ret_x(c, o->game_size - min_size(o->hw_used, o->game_size)); }

// ---------- CommandBuffer: recording
// void nvnCommandBufferBeginRecording(NVNcommandBuffer *cmd)
NVN_API(nvnCommandBufferBeginRecording) {
    cmd_t *o = cmd_of(c);
    if (o->recording) rt_log("nvn: BeginRecording on command buffer %p while it records", (void *)o);
    o->recording = 1;
    o->cur = o->seg;   // the previous recording was copied at EndRecording
    o->rec_start = o->cmd_used;
    put_hdr(cmd_alloc(o, 8), OP_BEGIN, 8);
    o->hw_used -= 8;   // BEGIN and END have no hardware equivalent
    o->hw_start = o->hw_used;
    if (!o->game_size) memory_event(c, o, NVN_COMMAND_BUFFER_MEMORY_EVENT_OUT_OF_COMMAND_MEMORY, MIN_COMMAND_SIZE);
}
// NVNcommandHandle nvnCommandBufferEndRecording(NVNcommandBuffer *cmd)
NVN_API(nvnCommandBufferEndRecording) {
    cmd_t *o = cmd_of(c);
    if (!o->recording || !o->seg) rt_fatal("nvn: EndRecording on command buffer %p, which does not record", (void *)o);
    if (!o->ctl_size) memory_event(c, o, NVN_COMMAND_BUFFER_MEMORY_EVENT_OUT_OF_CONTROL_MEMORY, MIN_CONTROL_SIZE);
    put_hdr(cmd_alloc(o, 8), OP_END, 8);
    o->hw_used -= 8;
    o->recording = 0;
    uint8_t *copy = flatten_recording(o->seg, (size_t)(o->cur - o->seg));
    // Finalizing the recorder does not retire its handle; only reusing the control memory it was recorded in does.
    uintptr_t lo = (uintptr_t)o->ctl + (o->ctl_used < o->ctl_size ? o->ctl_used : 0);
    uintptr_t hi = o->ctl ? lo + 1 : 0;
    o->ctl_used += CTL_PER_RECORDING;
    copy_add(lo, hi, copy);
    ret_x(c, (uintptr_t)copy);
}
// NVNboolean nvnCommandBufferIsRecording(const NVNcommandBuffer *cmd)
NVN_API(nvnCommandBufferIsRecording) { ret_x(c, cmd_of(c)->recording != 0); }

// The called recording is copied into the caller at the call position: the game recycles command memory in small steps,
// so a handle may be gone by the time the caller is submitted. Deferred binds stay deferred. A copy is OP_BEGIN, its
// records and OP_END (flatten_recording checked them), so the records go over as one block; usage grows by the same
// bytes as record by record.
static void inline_recording(cmd_t *o, uint64_t handle, const char *what) {
    if (!handle) rt_fatal("nvn: %s with a null handle", what);
    uint64_t bytes = copy_touch(handle, __atomic_load_n(&nsubmits, __ATOMIC_RELAXED), what);
    if (bytes <= 16) return;
    size_t body = (size_t)bytes - 16;
    cmd_reserve(o, body);
    memcpy(o->cur, (const uint8_t *)(uintptr_t)handle + 8, body);
    o->cur += body;
    o->cmd_used += body;
    o->hw_used += body;
    o->last_rec = 0;
}
// void nvnCommandBuffer{Call,Copy}Commands(NVNcommandBuffer *cmd, int n, const NVNcommandHandle *handles)
NVN_API(nvnCommandBufferCallCommands) {
    cmd_t *o = cmd_of(c);
    int n = (int)arg_x(c, 1);
    const uint64_t *h = arg_p(c, 2);
    for (int i = 0; i < n; i++) inline_recording(o, h[i], "CallCommands");
}
NVN_API(nvnCommandBufferCopyCommands) {
    cmd_t *o = cmd_of(c);
    int n = (int)arg_x(c, 1);
    const uint64_t *h = arg_p(c, 2);
    for (int i = 0; i < n; i++) inline_recording(o, h[i], "CopyCommands");
}

// ---------- CommandBuffer: commands with CPU-visible results (performed by the back end in GPU order)
// void nvnCommandBufferSignalEvent(NVNcommandBuffer *cmd, const NVNevent *event, NVNeventSignalMode mode,
// NVNeventSignalLocation location, int flags, uint32_t value)
NVN_API(nvnCommandBufferSignalEvent) {
    const ev_t *e = arg_p(c, 1);
    *REC(cmd_of(c), OP_SIGNAL_EVENT, p_signal_event) = (p_signal_event){e->val, (uint32_t)arg_x(c, 2), (uint32_t)arg_x(c, 5)};
}
// void nvnCommandBufferResetCounter(NVNcommandBuffer *cmd, NVNcounterType type)
NVN_API(nvnCommandBufferResetCounter) { REC(cmd_of(c), OP_RESET_COUNTER, p_reset_counter)->type = (uint32_t)arg_x(c, 1); }
// void nvnCommandBufferReportCounter(NVNcommandBuffer *cmd, NVNcounterType type, NVNbufferAddress address)
NVN_API(nvnCommandBufferReportCounter) {
    *REC(cmd_of(c), OP_REPORT_COUNTER, p_report_counter) = (p_report_counter){(uint32_t)arg_x(c, 1), arg_x(c, 2)};
}
// void nvnCommandBufferCopyBufferToBuffer(NVNcommandBuffer *cmd, NVNbufferAddress src, NVNbufferAddress dst,
// size_t size, int flags)
NVN_API(nvnCommandBufferCopyBufferToBuffer) {
    *REC(cmd_of(c), OP_COPY_B2B, p_copy_b2b) = (p_copy_b2b){arg_x(c, 1), arg_x(c, 2), arg_x(c, 3)};
}
// void nvnCommandBufferUpdateUniformBuffer(NVNcommandBuffer *cmd, NVNbufferAddress buffer, size_t buffer_size,
// ptrdiff_t offset, size_t size, const void *data): the data is copied at record time (the caller may change it
// afterwards) and written into the buffer at replay
NVN_API(nvnCommandBufferUpdateUniformBuffer) {
    uint64_t dst = arg_x(c, 1) + arg_x(c, 3), n = arg_x(c, 4);
    const void *data = arg_p(c, 5);
    if (n > (16u << 20)) rt_fatal("nvn: UpdateUniformBuffer of %#llx bytes", (unsigned long long)n);
    p_update_ub *r = rec(cmd_of(c), OP_UPDATE_UB, offsetof(p_update_ub, data) + n);
    r->dst = dst;
    r->size = n;
    memcpy(r->data, data, n);
}

static void ui_note_target(const tex_t *t);
static void ui_rect(const Cpu *c, float *x, float *w, float y, float h, int viewport);
static void ui_undo_rects(cmd_t *o);
// ---------- CommandBuffer: render state, payloads of nvn_obj.h
// void nvnCommandBufferSetRenderTargets(NVNcommandBuffer *cmd, int n, const NVNtexture *const *colors,
// const NVNtextureView *const *color_views, const NVNtexture *depth, const NVNtextureView *depth_view)
NVN_API(nvnCommandBufferSetRenderTargets) {
    int n = (int)arg_x(c, 1);
    const NVNtexture *const *ct = arg_p(c, 2);
    const NVNtextureView *const *cv = arg_p(c, 3);
    const NVNtexture *dt = arg_p(c, 4);
    const NVNtextureView *dv = arg_p(c, 5);
    if (n < 0 || n > 8) {
        rt_log("nvn: SetRenderTargets with %d colour targets", n);
        n = n < 0 ? 0 : 8;
    }
    p_set_rt *r = REC(cmd_of(c), OP_SET_RT, p_set_rt);
    r->n = n;
    for (int i = 0; i < n; i++) {
        r->color[i] = ct ? tex_pin(ct[i]) : NULL;
        copy_view(&r->cview[i], &r->has_cview[i], cv ? cv[i] : NULL);
    }
    ui_note_target(n > 0 ? r->color[0] : NULL);
    r->depth = tex_pin(dt);
    copy_view(&r->dview, &r->has_dview, dv);
    ui_undo_rects(cmd_of(c));
}
// void nvnCommandBufferClearColor(NVNcommandBuffer *cmd, int index, const float *rgba, int mask)
NVN_API(nvnCommandBufferClearColor) {
    p_clear_color *r = REC(cmd_of(c), OP_CLEAR_COLOR, p_clear_color);
    r->index = (int)arg_x(c, 1);
    r->mask = (int)arg_x(c, 3);
    memcpy(r->rgba, arg_p(c, 2), 16);
}
// void nvnCommandBufferClearDepthStencil(NVNcommandBuffer *cmd, float depth, NVNboolean depth_mask, int stencil,
// int stencil_mask)
NVN_API(nvnCommandBufferClearDepthStencil) {
    *REC(cmd_of(c), OP_CLEAR_DS, p_clear_ds) = (p_clear_ds){arg_s(c, 0), nvn_arg_bool(c, 1), (int)arg_x(c, 2), (int)arg_x(c, 3)};
}
// The game can set a viewport and scissor before it switches target, as it does for the 256x256 pictures of the save
// rows and the party portraits. ui_rect then takes them for the output's and moves them off the small target, which left
// the picture empty, so each narrowed rect is kept as the game gave it and SetRenderTargets puts it back for a target of
// another size. Index 0 is the viewport, 1 the scissor.
static _Thread_local struct { float r[4]; int narrowed; } ui_kept[2];

static void ui_keep_rect(int i, const float *raw, float x, float w) {
    memcpy(ui_kept[i].r, raw, sizeof ui_kept[i].r);
    ui_kept[i].narrowed = x != raw[0] || w != raw[2];
}

static void set_viewports(cmd_t *o, int first, int n, const float *v) {
    if (first < 0 || n < 0 || first + n > 16) {
        rt_log("nvn: SetViewports first %d n %d", first, n);
        return;
    }
    p_viewports *r = REC(o, OP_VIEWPORTS, p_viewports);
    r->first = first;
    r->n = n;
    for (int i = 0; i < n; i++) memcpy(r->v[i], v + 4 * i, 16);
}
// void nvnCommandBufferSetViewports(NVNcommandBuffer *cmd, int first, int n, const float *xywh)
NVN_API(nvnCommandBufferSetViewports) {
    const float *v = arg_p(c, 3);
    int first = (int)arg_x(c, 1), n = (int)arg_x(c, 2);
    if (first != 0 || n != 1) return set_viewports(cmd_of(c), first, n, v);
    float one[4];   // the game's array stays as it is: it may set the same one again
    memcpy(one, v, sizeof one);
    ui_rect(c, &one[0], &one[2], one[1], one[3], 1);
    ui_keep_rect(0, v, one[0], one[2]);
    set_viewports(cmd_of(c), 0, 1, one);
}
// void nvnCommandBufferSetViewport(NVNcommandBuffer *cmd, int x, int y, int w, int h)
NVN_API(nvnCommandBufferSetViewport) {
    float v[4] = {(float)(int)arg_x(c, 1), (float)(int)arg_x(c, 2), (float)(int)arg_x(c, 3), (float)(int)arg_x(c, 4)};
    float x = v[0], w = v[2];
    ui_rect(c, &x, &w, v[1], v[3], 1);
    ui_keep_rect(0, v, x, w);
    v[0] = x, v[2] = w;
    set_viewports(cmd_of(c), 0, 1, v);
}
static void set_scissor(cmd_t *o, int x, int y, int w, int h) { *REC(o, OP_SCISSOR, p_scissor) = (p_scissor){x, y, w, h}; }

// void nvnCommandBufferSetScissor(NVNcommandBuffer *cmd, int x, int y, int w, int h)
NVN_API(nvnCommandBufferSetScissor) {
    float x = (float)(int)arg_x(c, 1), w = (float)(int)arg_x(c, 3);
    const float raw[4] = {x, (float)(int)arg_x(c, 2), w, (float)(int)arg_x(c, 4)};
    ui_rect(c, &x, &w, raw[1], raw[3], 0);
    ui_keep_rect(1, raw, x, w);
    set_scissor(cmd_of(c), (int)x, (int)arg_x(c, 2), (int)w, (int)arg_x(c, 4));
}
// void nvnCommandBufferSetScissors(NVNcommandBuffer *cmd, int first, int n, const int *xywh): the replay keeps one
// scissor (index 0); other indices matter only to shaders that select a viewport index, so differing ones are reported
NVN_API(nvnCommandBufferSetScissors) {
    int first = (int)arg_x(c, 1), n = (int)arg_x(c, 2);
    const int *r = arg_p(c, 3);
    if (first < 0 || n < 0 || first + n > 16) rt_fatal("nvn: SetScissors first %d n %d", first, n);
    for (int i = 1; i < n; i++)
        if (memcmp(r + 4 * i, r, 16)) {
            static int once;
            if (!once++) rt_log("nvn: SetScissors: differing scissor %d ignored (single-scissor replay)", first + i);
        }
    if (first == 0 && n > 0) {
        float x = (float)r[0], w = (float)r[2];
        const float raw[4] = {x, (float)r[1], w, (float)r[3]};
        ui_rect(c, &x, &w, raw[1], raw[3], 0);
        ui_keep_rect(1, raw, x, w);
        set_scissor(cmd_of(c), (int)x, r[1], (int)w, r[3]);
    }
}
static void set_depth_range(cmd_t *o, float n, float f) { *REC(o, OP_DEPTH_RANGE, p_depth_range) = (p_depth_range){n, f}; }
// void nvnCommandBufferSetDepthRange(NVNcommandBuffer *cmd, float near, float far)
NVN_API(nvnCommandBufferSetDepthRange) { set_depth_range(cmd_of(c), arg_s(c, 0), arg_s(c, 1)); }
// void nvnCommandBufferSetDepthRanges(NVNcommandBuffer *cmd, int first, int n, const float *ranges)
NVN_API(nvnCommandBufferSetDepthRanges) {
    int first = (int)arg_x(c, 1), n = (int)arg_x(c, 2);
    const float *r = arg_p(c, 3);
    if (first < 0 || n < 0 || first + n > 16) rt_fatal("nvn: SetDepthRanges first %d n %d", first, n);
    for (int i = 1; i < n; i++)
        if (memcmp(r + 2 * i, r, 8)) {
            static int once;
            if (!once++) rt_log("nvn: SetDepthRanges: differing range %d ignored (single-range replay)", first + i);
        }
    if (first == 0 && n > 0) set_depth_range(cmd_of(c), r[0], r[1]);
}
// void nvnCommandBufferSetDepthClamp / SetRenderEnable / SetRasterizerDiscard(NVNcommandBuffer *cmd, NVNboolean enable)
NVN_API(nvnCommandBufferSetDepthClamp) { REC(cmd_of(c), OP_DEPTH_CLAMP, p_flag)->value = nvn_arg_bool(c, 1) != 0; }
NVN_API(nvnCommandBufferSetRenderEnable) { REC(cmd_of(c), OP_RENDER_ENABLE, p_flag)->value = nvn_arg_bool(c, 1) != 0; }
// Rasterizer discard runs vertex work without rasterising; with no transform feedback that equals not drawing.
NVN_API(nvnCommandBufferSetRasterizerDiscard) { REC(cmd_of(c), OP_RASTER_DISCARD, p_flag)->value = nvn_arg_bool(c, 1) != 0; }
// void nvnCommandBufferSetPrimitiveRestart(NVNcommandBuffer *cmd, NVNboolean enable, int index): XCX draws its
// terrain and cliff strips with 16-bit indices and restart at 0xffff; the replay applies it per indexed draw (op_draw_idx)
NVN_API(nvnCommandBufferSetPrimitiveRestart) {
    *REC(cmd_of(c), OP_PRIM_RESTART, p_prim_restart) = (p_prim_restart){nvn_arg_bool(c, 1) != 0, (uint32_t)arg_x(c, 2)};
}
// void nvnCommandBufferSetRenderEnableConditional(NVNcommandBuffer *cmd, NVNconditionalRenderMode mode,
// NVNbufferAddress counters): rendering is enabled when the two NVNcounterData.counter values at addr / addr+16
// compare equal (mode 0) or not equal (mode 1). XCX gates most of its ClearColor commands with it; the replay
// evaluates it in GPU order.
NVN_API(nvnCommandBufferSetRenderEnableConditional) {
    int m = (int)arg_x(c, 1);
    if (m != 0 && m != 1) rt_fatal("nvn: SetRenderEnableConditional: unknown mode %d", m);
    p_render_cond *r = REC(cmd_of(c), OP_RENDER_COND, p_render_cond);
    r->mode = m;
    r->addr = arg_x(c, 2);
}
// void nvnCommandBufferBindProgram(NVNcommandBuffer *cmd, const NVNprogram *program, int stages)
NVN_API(nvnCommandBufferBindProgram) {
    *REC(cmd_of(c), OP_BIND_PROGRAM, p_bind_program) = (p_bind_program){prog_pin(arg_p(c, 1)), (int)arg_x(c, 2)};
}
// void nvnCommandBufferBind{Blend,Color,ChannelMask,Multisample,Polygon,DepthStencil}State(NVNcommandBuffer *cmd,
// const NVN*State *state): the state object's bytes are copied (p_bind_state.kind order)
static void bind_state(const Cpu *c, int kind, size_t n) {
    p_bind_state *r = REC(cmd_of(c), OP_BIND_STATE, p_bind_state);
    r->kind = kind;
    memcpy(r->bytes, arg_p(c, 1), n);
}
NVN_API(nvnCommandBufferBindBlendState) { bind_state(c, 0, sizeof(blend_st)); }
NVN_API(nvnCommandBufferBindColorState) { bind_state(c, 1, sizeof(color_st)); }
NVN_API(nvnCommandBufferBindChannelMaskState) { bind_state(c, 2, sizeof(chmask_st)); }
NVN_API(nvnCommandBufferBindMultisampleState) { bind_state(c, 3, sizeof(ms_st)); }
NVN_API(nvnCommandBufferBindPolygonState) { bind_state(c, 4, sizeof(poly_st)); }
NVN_API(nvnCommandBufferBindDepthStencilState) { bind_state(c, 5, sizeof(ds_st)); }
// void nvnCommandBufferSetPointSize(NVNcommandBuffer *cmd, float size): recorded as bind-state kind 6 with the float as payload
NVN_API(nvnCommandBufferSetPointSize) {
    p_bind_state *r = REC(cmd_of(c), OP_BIND_STATE, p_bind_state);
    float s = arg_s(c, 0);
    r->kind = 6;
    memcpy(r->bytes, &s, sizeof s);
}
// void nvnCommandBufferBindVertexAttribState(NVNcommandBuffer *cmd, int n, const NVNvertexAttribState *states)
NVN_API(nvnCommandBufferBindVertexAttribState) {
    cmd_t *o = cmd_of(c);
    int n = (int)arg_x(c, 1);
    if (n < 0 || n > 16) { rt_log("nvn: BindVertexAttribState n %d", n); return; }
    p_bind_vattr *r = RECN(o, OP_BIND_VATTR, p_bind_vattr, st, n);
    r->first = 0;
    r->n = n;
    memcpy(r->st, arg_p(c, 2), 4 * (size_t)n);
    hw_fix(o, 68);   // the driver always writes all 16 attribute formats: 17 words
}
// void nvnCommandBufferBindVertexStreamState(NVNcommandBuffer *cmd, int n, const NVNvertexStreamState *states)
NVN_API(nvnCommandBufferBindVertexStreamState) {
    cmd_t *o = cmd_of(c);
    int n = (int)arg_x(c, 1);
    if (n < 0 || n > 16) { rt_log("nvn: BindVertexStreamState n %d", n); return; }
    p_bind_vstream *r = RECN(o, OP_BIND_VSTREAM, p_bind_vstream, st, n);
    r->first = 0;
    r->n = n;
    memcpy(r->st, arg_p(c, 2), 8 * (size_t)n);
    hw_fix(o, 4 * (16 + (size_t)n));
}
static void bind_vertex_buffers(cmd_t *o, int first, int n, const NVNbufferRange *rg) {
    if (first < 0 || n < 0 || first + n > 16) { rt_log("nvn: BindVertexBuffers first %d n %d", first, n); return; }
    p_bind_vbuf *r = RECN(o, OP_BIND_VBUF, p_bind_vbuf, r, n);
    r->first = first;
    r->n = n;
    memcpy(r->r, rg, sizeof *rg * (size_t)n);
    hw_fix(o, 24 * (size_t)n);
}
// void nvnCommandBufferBindVertexBuffers(NVNcommandBuffer *cmd, int first, int n, const NVNbufferRange *ranges)
NVN_API(nvnCommandBufferBindVertexBuffers) { bind_vertex_buffers(cmd_of(c), (int)arg_x(c, 1), (int)arg_x(c, 2), arg_p(c, 3)); }
// void nvnCommandBufferBindVertexBuffer(NVNcommandBuffer *cmd, int index, NVNbufferAddress address, size_t size)
NVN_API(nvnCommandBufferBindVertexBuffer) {
    NVNbufferRange r = {arg_x(c, 2), arg_x(c, 3)};
    bind_vertex_buffers(cmd_of(c), (int)arg_x(c, 1), 1, &r);
}
// The game lays its interface out on a 16:9 canvas whatever the frame's shape: main+0xa2463c and its siblings turn each
// element's transform into clip space with fixed scales, and on a wider frame that stretches the interface. Each
// element's first uniform block holds the result as a 2x4 matrix (row 0 x, row 1 y) when main+0x95cd50 binds it, so a
// frame wider than 16:9 narrows row 0 here, around the centre of the frame. Only binds to the output-sized target count:
// the game also draws interface pieces into textures, and those keep their own shape. An element as wide as the canvas
// (fades, dim layers) stays as it is, so that it still covers the frame.
#define UI_BIND_LR (MOD_MAIN_BASE + 0x95ce04)
#define UI_FULL_WIDTH 1.9f
#define UI_TALL 1.5f
static _Thread_local int ui_on_output, ui_in_rect;
static _Thread_local uint64_t ui_pages[8];   // ui_readable's 64 KiB pages, plus one so that 0 means none

// Whether a guest stack frame or interface object can be read. The walks below ask often, so each thread remembers the
// last pages it asked about until the render target changes.
static int ui_readable(uint64_t a, uint64_t n) {
    static _Thread_local unsigned next;
    uint64_t first = (a >> 16) + 1, last = ((a + n - 1) >> 16) + 1;
    int have = 0;
    for (int i = 0; i < 8; i++) have |= (ui_pages[i] == first) | (ui_pages[i] == last) << 1;
    if (first == last) have |= have << 1;
    if (have == 3) return 1;
    if (!plat_mem_readable(a, n)) return 0;
    ui_pages[next++ % 8] = first;
    if (last != first) ui_pages[next++ % 8] = last;
    return 1;
}

// XCX_DRAW_CALLERS (test_draw.c), behind TEST_HOOKS_ON() at each draw call below: a draw the mode tallies goes to the
// table with its return address and the two above it on the guest's frame-pointer chain, read with ui_readable's cache.
// Mode 1 tallies instanced draws only; 2 also single and indirect draws (inst 1 and -1). ui_readable takes a 64 KiB page
// as readable once 16 bytes of it were: a guest stack is committed whole. Kept out of line, so a draw call idle pays
// only the branch before it.
__attribute__((noinline, cold))
static void draw_caller(const Cpu *c, int32_t count, int32_t inst) {
    if (!inst || (g_test_draw_callers != 2 && (inst == 1 || inst < 0))) return;
    uint64_t a[3] = {c->x[30], 0, 0}, fp = c->x[29];
    for (int k = 1; k < 3 && fp && !(fp & 7) && ui_readable(fp, 16); k++) {
        uint64_t next = *(uint64_t *)(uintptr_t)fp;
        a[k] = *(uint64_t *)(uintptr_t)(fp + 8);
        if (next <= fp) break;
        fp = next;
    }
    test_draw_caller(a, count, inst);
}

static void ui_note_target(const tex_t *t) {
    unsigned out[2], scene[2];
    res_sizes(out, scene);
    ui_on_output = t && t->d.width == out[0] && t->d.height == out[1];
    ui_in_rect = 0;
    memset(ui_pages, 0, sizeof ui_pages);
}

static void ui_undo_rects(cmd_t *o) {
    if (ui_on_output) return;
    if (ui_kept[0].narrowed) set_viewports(o, 0, 1, ui_kept[0].r);
    const float *s = ui_kept[1].r;
    if (ui_kept[1].narrowed) set_scissor(o, (int)s[0], (int)s[1], (int)s[2], (int)s[3]);
    ui_kept[0].narrowed = ui_kept[1].narrowed = 0;
}

// Whether the guest call chain runs through the interface renderer.
static int ui_caller(const Cpu *c) {
    if (c->x[30] - (MOD_MAIN_BASE + 0xa1c000) < 0x2c000) return 1;
    uint64_t fp = c->x[29];
    for (int i = 0; i < 6 && fp && !(fp & 7) && ui_readable(fp, 16); i++) {
        uint64_t next = *(uint64_t *)(uintptr_t)fp, ret = *(uint64_t *)(uintptr_t)(fp + 8);
        if (ret - (MOD_MAIN_BASE + 0xa1c000) < 0x2c000) return 1;
        if (next <= fp) break;
        fp = next;
    }
    return 0;
}

// The game draws the interface as a list of top-level nodes (the loop returning to main+0xa434b4), and each piece of the
// HUD or a menu hangs off one of them. A node's saved register in the frame below that loop tells them apart. A node that
// stays on one side of the screen moves to that edge once narrowed; one that spans the centre, as world labels do, stays.
// A node can also hold a list of elements made at run time (main+0xa3b8a0..0xa3b8cc walks it). Its world labels go on
// through a depth-sorted draw (main+0xa3cdc0) and have no node. An item whose elements draw as an ordinary subtree
// (main+0xa3b878) is a node of its own, flagged in ui_list_item: the Skell fuel gauge under the minimap, which stayed at
// its 16:9 place with no node (#250), but also the pause menu's lower panel, whose character pane goes to the right edge
// with ui_edge_pane while its Skell box stays in the middle. So ui_shift moves an item only when all of it lies well
// to one side of the centre, and one it leaves there goes to ui_edge_pane as before.
#define UI_ROOT_LR (MOD_MAIN_BASE + 0xa434b4)
#define UI_EDGE_SIDE 0.33f
#define UI_EDGE_EXACT 0.002f   // an element end this close to a canvas edge is placed on the screen edge (ui_fit)
#define UI_EDGE_WIDE 0.5f      // ... when the element is at least this wide in clip space
#define UI_LIST_LR (MOD_MAIN_BASE + 0xa3b8cc)   // a node reached through the parent's list: made at run time, world labels
#define UI_CHILD_LR (MOD_MAIN_BASE + 0xa3b878)  // an element's children, drawn in order
static _Thread_local int ui_list_item;   // ui_node's last node is an item of a run-time list
static _Thread_local uint64_t ui_top;    // the top component the last node hangs off: what the root loop draws
static uint64_t ui_node(const Cpu *c) {
    uint64_t a = c->x[29], below = 0, item = 0, lr = 0, lr2 = 0;
    ui_list_item = 0, ui_top = 0;
    for (int d = 0; d < 16 && a && ui_readable(a, 0x48); d++) {
        const uint64_t *q = (const uint64_t *)(uintptr_t)a;
        if (q[1] == UI_ROOT_LR) {
            // The loop's x19 is the component's list link at +0x20.
            if (ui_readable(a + 0x58, 8) && q[11] > 0x20) ui_top = q[11] - 0x20;
            if (lr != UI_LIST_LR) return below;
            // The list item's saved register sits one frame further from the loop than a node's.
            ui_list_item = lr2 == UI_CHILD_LR && item;
            return ui_list_item ? item : 0;
        }
        lr2 = lr, item = below, below = q[8], lr = q[1];
        a = q[0];
    }
    return 0;
}

// Whether the game places the last node itself. A screen of the HUD or a menu hangs off a top component as large as the
// canvas, and the pieces inside it have their places from the layout. (The map and the Affinity Chart scroll a layer
// two thirds as wide.) A damage number, a status text, a target marker, a Soul Voice balloon or the map's cursor is a
// top component of its own, under a third of the canvas wide and moved to its place, mostly a projected position that
// uifit (patches-upd.txt) already spreads to the whole frame. Narrowing lands it there, so it never goes to a side:
// near the 16:9 border it would pass for a piece of that edge and jump outward (#526). Its bounds are in canvas widths.
#define UI_COMPONENT (MOD_MAIN_BASE + 0x1c948b0)   // the component class's table
#define UI_TOP_PLACED 0.5f
static int ui_placed(void) {
    if (!ui_top || (ui_top & 7) || !ui_readable(ui_top, 0x1d0) || *(const uint64_t *)(uintptr_t)ui_top != UI_COMPONENT) return 0;
    const float *b = (const float *)(uintptr_t)(ui_top + 0x1c0);   // max x, max y, min x, min y
    return b[0] - b[2] < UI_TOP_PLACED;
}

// What a node's elements add to their clip-space x once narrowed. The median of the node's element centres in the last
// frame decides, so that every element of a node moves by the same amount within a frame and a node follows its layout as
// it is now: an average over all frames so far took 40 s to move the Affinity Chart's info pane to the edge (#91) once the
// pane had opened in a node drawn at the centre before. A median rather than a mean, so that a few stray pieces do not
// hold the rest back: the field Hint box's node also draws an unseen piece at the canvas's left edge (0.15 wide, three
// times a frame), which pulled the mean of its centres to 0.11 and kept the box at the 16:9 edge (#104, #107). A node's
// first frame uses the median so far. A node on one side stays there until its median comes back within UI_EDGE_STAY of
// the centre, so that one near the threshold does not flip from frame to frame. A node that has been drawn at the centre
// for UI_NODE_SETTLED frames moves to a side only once it has asked for that side UI_SIDE_HOLD frames in a row, so that a
// node near the threshold does not jump for a moment when its pieces change: the battle arts palette flickered (#121). A
// node that had an element at least UI_EDGE_BAND wide (in clip space) centred past UI_EDGE_SIDE on each side in the last
// frame frames the screen and stays: the Affinity Chart's dark side bands (0.31 wide, centres at -0.846 and 0.846) and its
// info pane hang off one node, and when the pane opened on the right it moved the bands right with it (#91). Element
// centres on both sides are not enough: the field HUD's right-hand node (the minimap, the save notice) also has a small
// piece at the left edge (0.04 wide), and still goes right. A node goes to a side only if one of its elements reaches
// within UI_EDGE_REACH of that side's canvas edge: the HUD that belongs on a side (the minimap, the party list, the Hint
// and info boxes, the button prompts) ends on the canvas edge, while pieces the game places from the centre or the world
// do not, and they moved to an edge when the median of their centres passed the side line: the right half of the battle
// arts palette, the weapon change prompt and the Morale gauge (#121). A node the game places itself stays (ui_placed).
//
// Every node drawn has to be remembered from frame to frame: a new node goes by what it has drawn so far. Each damage
// number is one, so a fight draws about 50, and with less room than that every node is new in every frame. The arts
// palette shows it: it draws its right half first, and a recharge ring there reaches the edge line, so the pieces after
// the ring would move to the right until the left half pulls the median back (#121). A new node takes the place of the
// one longest gone. One that finds every place taken in this frame stays where the fit puts it.
#define UI_EDGE_REACH 0.85f
#define UI_EDGE_STAY 0.25f
#define UI_EDGE_BAND 0.2f
static int ui_spans(float lw, float rw) { return lw >= UI_EDGE_BAND && rw >= UI_EDGE_BAND; }
#define UI_NODE_STALE 30     // frames without the node: its last layout is forgotten
#define UI_NODE_SETTLED 60   // frames at the centre after which a node needs UI_SIDE_HOLD frames to move to a side
#define UI_SIDE_HOLD 60
#define UI_NODE_CENTRES 64   // element centres kept per node and frame for the median
static volatile uint32_t ui_frames;
void nvn_ui_frame(void) { __atomic_add_fetch(&ui_frames, 1, __ATOMIC_RELAXED); }

static float ui_median(const float *v, int n) {
    float s[UI_NODE_CENTRES];
    for (int i = 0; i < n; i++) {
        int j = i;
        for (; j > 0 && s[j - 1] > v[i]; j--) s[j] = s[j - 1];
        s[j] = v[i];
    }
    return n & 1 ? s[n / 2] : (s[n / 2 - 1] + s[n / 2]) / 2;
}

// lo and hi: the node's leftmost and rightmost element ends in the frame.
static int ui_side_for(int side, float mid, float lo, float hi) {
    int want = side && mid * side > UI_EDGE_STAY ? side : mid < -UI_EDGE_SIDE ? -1 : mid > UI_EDGE_SIDE ? 1 : 0;
    if ((want < 0 && lo > -UI_EDGE_REACH) || (want > 0 && hi < UI_EDGE_REACH)) return 0;
    return want;
}

// A run-time list item (ui_list_item) goes to a side only if none of its elements in its last whole frame came near the
// centre: the pause menu's lower panel has its median right of the side line although its Skell box sits in the middle.
// While the menu opens, the box's numbers are drawn two frames before the box itself, up to 0.17 right of the centre as
// they slide in, so an element just past the centre counts as well (#166). The panel itself begins at 0.158, so it is
// always left to ui_edge_pane; the Skell fuel gauge (#250) lies far beyond the line.
#define UI_LIST_NEAR 0.25f
static int ui_list_side(int want, float lo, float hi) {
    return (want > 0 && lo >= UI_LIST_NEAR) || (want < 0 && hi <= -UI_LIST_NEAR) ? want : 0;
}

#define UI_NODES 128
static float ui_shift(uint64_t node, float lo, float hi, float k) {
    // Allocated by a thread that records the interface: 39 KB that every other thread would otherwise hold too.
    static _Thread_local struct {
        uint64_t node;
        uint32_t frame, centred;   // the frame drawn last, the first frame of its current run at the centre
        float c[UI_NODE_CENTRES], lw, rw, lo, hi;   // lo, hi: the leftmost and rightmost element ends
        int n, have, side, hold, placed;
    } *seen;
    static _Thread_local int i;   // the last node's place: most elements follow another of their node
    int list = ui_list_item;
    if (!node || (!seen && !(seen = calloc(UI_NODES, sizeof *seen)))) return 0;
    uint32_t frame = __atomic_load_n(&ui_frames, __ATOMIC_RELAXED);
    if (seen[i].node != node)
        for (i = 0; i < UI_NODES - 1 && seen[i].node != node; i++) {}
    if (seen[i].node != node) {
        i = 0;
        for (int j = 1; j < UI_NODES; j++)
            if (frame - seen[j].frame > frame - seen[i].frame) i = j;
        if (seen[i].node && seen[i].frame == frame) return 0;
        memset(&seen[i], 0, sizeof seen[i]);
        seen[i].node = node, seen[i].frame = seen[i].centred = frame, seen[i].lo = 1, seen[i].hi = -1;
        seen[i].placed = ui_placed();
    }
    if (seen[i].frame != frame) {   // the node's last frame decides its side for this one
        int stale = frame - seen[i].frame > UI_NODE_STALE;
        seen[i].placed = ui_placed();
        seen[i].have = !stale && seen[i].n > 0;
        if (stale) seen[i].side = seen[i].hold = 0, seen[i].centred = frame;
        if (seen[i].have) {
            int want = ui_spans(seen[i].lw, seen[i].rw) ? 0
                     : ui_side_for(seen[i].side, ui_median(seen[i].c, seen[i].n), seen[i].lo, seen[i].hi);
            if (list) want = ui_list_side(want, seen[i].lo, seen[i].hi);
            if (want == seen[i].side) seen[i].hold = 0;
            else if (seen[i].side || frame - seen[i].centred < UI_NODE_SETTLED || ++seen[i].hold >= UI_SIDE_HOLD)
                seen[i].side = want, seen[i].hold = 0;
            if (seen[i].side) seen[i].centred = frame;
        }
        seen[i].frame = frame, seen[i].n = 0, seen[i].lw = seen[i].rw = 0, seen[i].lo = 1, seen[i].hi = -1;
    }
    if (seen[i].placed) return 0;
    float centre = (lo + hi) / 2;
    if (seen[i].n < UI_NODE_CENTRES) seen[i].c[seen[i].n++] = centre;
    if (centre < -UI_EDGE_SIDE && hi - lo > seen[i].lw) seen[i].lw = hi - lo;
    if (centre > UI_EDGE_SIDE && hi - lo > seen[i].rw) seen[i].rw = hi - lo;
    if (lo < seen[i].lo) seen[i].lo = lo;
    if (hi > seen[i].hi) seen[i].hi = hi;
    if (!seen[i].have && !list)   // the node's first frame: what it has drawn so far
        seen[i].side = ui_spans(seen[i].lw, seen[i].rw) ? 0
                     : ui_side_for(seen[i].side, ui_median(seen[i].c, seen[i].n), seen[i].lo, seen[i].hi);
    return seen[i].side < 0 ? k - 1 : seen[i].side > 0 ? 1 - k : 0;
}

// Elements of a menu's own list have no node, so ui_shift leaves them at their narrowed 16:9 place. A pane among them
// that the game lays against a canvas edge is framed by a wide unturned shade in a corner of the canvas, ending exactly
// on that edge and on the top or bottom one: the light border of the pause menu's character pane (lower right, #166),
// the gradient behind the map's survey rates. A wide piece that only reaches a side edge is no such shade: the cursor
// box and the info panel of the Soul Voices page run 0.02 past the canvas, and the rows beside the cursor went to the
// left screen edge with the box, the chart and the panel to the right one (#522). A corner shade (side -1 or 1 from
// ui_fit) and the list's elements that lie inside it move to that screen edge together, as a node's would; the pane's
// boxes are drawn before its border, so they are moved once the shade comes later in their recording (ui_edge_pane). A
// shade over a layer that scrolls past the canvas (the map's tiles, the Affinity Chart's portraits: an element of the
// list lay wholly off the canvas in this frame or the last) instead
// keeps its inner end and reaches out to the screen edge (UI_PANE_STRETCH), as moving it would also move the tiles
// under it. There too only a corner shade counts: zoomed in, the map's tiles are over half the clip width wide, and a
// column of them landing on a side edge while the map scrolls was smeared out to the screen edge for that frame (#90).
// Returns the side to move an element to.
#define UI_PANE_STRETCH 2
#define UI_PANE_MAX 4
#define UI_PANE_SLACK 0.01f  // how far past a shade's inner end its elements may begin
#define UI_PANE_ABOVE 0.1f   // clip-space height above a shade whose elements still belong to its pane (the name row)
#define UI_PANE_PENDING 64   // elements of the recording not in a pane yet, kept for a shade that comes later in it

// The elements whose children are being drawn, from the nearest one up: the saved register in each frame of the child
// loop (ui_node).
#define UI_GROUPS 6
typedef struct { uint64_t of[UI_GROUPS]; } ui_groups_t;
typedef struct { int any; float lo, hi, ylo, yhi; ui_groups_t common; } ui_offscreen_t;
typedef struct { int n; float lo[UI_PANE_MAX], hi[UI_PANE_MAX], ylo[UI_PANE_MAX], yhi[UI_PANE_MAX];
                 int side[UI_PANE_MAX]; uint64_t group[UI_PANE_MAX]; ui_offscreen_t off; } ui_panes_t;

static int ui_has_group(const ui_groups_t *g, uint64_t group) {
    for (int i = 0; i < UI_GROUPS; i++) if (g->of[i] == group) return 1;
    return 0;
}

// As the pause pane slides out, its last digits can be wholly off the canvas before its border is
// drawn (#166). Keep the bounds and shared ancestors of the offscreen elements. They are evidence
// of a scrolling layer unless the moving border encloses them all under its own parent.
static void ui_note_offscreen(ui_offscreen_t *o, ui_groups_t g, float lo, float hi, float ylo, float yhi) {
    if (!o->any) {
        *o = (ui_offscreen_t){1, lo, hi, ylo, yhi, g};
        return;
    }
    if (lo < o->lo) o->lo = lo;
    if (hi > o->hi) o->hi = hi;
    if (ylo < o->ylo) o->ylo = ylo;
    if (yhi > o->yhi) o->yhi = yhi;
    for (int i = 0; i < UI_GROUPS; i++)
        if (o->common.of[i] && !ui_has_group(&g, o->common.of[i])) o->common.of[i] = 0;
}

static int ui_scrolls(const ui_offscreen_t *o, uint64_t group, float lo, float hi, float ylo, float yhi) {
    return o->any && (!group || o->lo < lo || o->hi > hi || o->ylo < ylo || o->yhi > yhi ||
                      !ui_has_group(&o->common, group));
}

static ui_groups_t ui_groups(const Cpu *c) {
    ui_groups_t g = {{0}};
    uint64_t a = c->x[29];
    for (int d = 0, n = 0; d < 24 && n < UI_GROUPS && a && !(a & 7) && ui_readable(a, 0x48); d++) {
        const uint64_t *q = (const uint64_t *)(uintptr_t)a;
        if (q[1] == UI_ROOT_LR) break;
        if (q[1] == UI_CHILD_LR) g.of[n++] = q[8];
        if (q[0] <= a) break;
        a = q[0];
    }
    return g;
}

// Whether an element belongs to pane i: it hangs off the same parent as the shade, at any depth, and lies on the shade's
// side of its inner end, level with it or in the row just above. The parent tells the pause menu's character pane from
// the Skell box beside it, which slides in with its own timing and overlaps the pane's place for a frame or two (#166).
static int ui_in_pane(const ui_panes_t *p, int i, const ui_groups_t *g, float lo, float hi, float ylo, float yhi) {
    if (p->group[i] && !ui_has_group(g, p->group[i])) return 0;
    int in = p->side[i] > 0 ? lo >= p->lo[i] - UI_PANE_SLACK : hi <= p->hi[i] + UI_PANE_SLACK;
    return in && ylo <= p->yhi[i] + UI_PANE_ABOVE && yhi >= p->ylo[i];
}

// What an element moved after the fact changes: its uniform block (the GPU reads it when the recording is submitted), or
// the viewport or scissor record that follows it in the recording, found by offset since the recording may grow and move.
enum { UI_LATE_NONE, UI_LATE_BLOCK, UI_LATE_VIEWPORT, UI_LATE_SCISSOR };
typedef struct { int kind; float *f, *done; size_t off; float step; } ui_late_t;   // done: ui_fit's record of f[3]

// The pane's boxes, portrait and level rings are drawn before its shade, so the first frame of a pane has no shade to go
// by, and which frame a box counts in depends on where the present lands in the recording (ui_frames is counted at the
// present, on another thread). Either left the pane's first frame at its 16:9 place on some openings (#166). So an
// element of the recording that is in no pane yet is kept, and a shade later in the same recording moves the ones inside
// it, as it would have moved them had it come first. The shade of the frame before is only a stand-in for an element
// there is no room to keep: while the pane slides it is not where the pane is now. The pause menu's Skell box ends just
// short of the character pane, 0.04 from its shade, and with last frame's shade and room for a frame's slide its
// numbers went to the screen edge without it: the insurance count for good, the frame level while the menu closed (#166).
static int ui_edge_pane(const Cpu *c, float lo, float hi, float ylo, float yhi, int shade, int exact, ui_late_t late) {
    static _Thread_local ui_panes_t cur, last;
    static _Thread_local uint32_t frame;
    static _Thread_local struct {
        cmd_t *o;
        uint64_t start;   // the recording: its command buffer and rec_start
        ui_panes_t panes;
        int n;
        struct { ui_late_t at; ui_groups_t groups; float lo, hi, ylo, yhi; } el[UI_PANE_PENDING];
    } rec;
    uint32_t now = __atomic_load_n(&ui_frames, __ATOMIC_RELAXED);
    if (now != frame) {
        last = now - frame == 1 ? cur : (ui_panes_t){0};
        memset(&cur, 0, sizeof cur);
        frame = now;
    }
    cmd_t *o = cmd_of(c);
    if (rec.o != o || rec.start != o->rec_start) {
        rec.o = o, rec.start = o->rec_start, rec.n = 0;
        memset(&rec.panes, 0, sizeof rec.panes);
    }
    ui_groups_t groups = ui_groups(c);
    if (hi < -1 || lo > 1) ui_note_offscreen(&cur.off, groups, lo, hi, ylo, yhi);
    if (shade && fabsf(yhi - 1) >= UI_EDGE_EXACT && fabsf(ylo + 1) >= UI_EDGE_EXACT) shade = 0;   // not in a corner
    if (shade) {
        if (ui_scrolls(&cur.off, groups.of[0], lo, hi, ylo, yhi) ||
            ui_scrolls(&last.off, groups.of[0], lo, hi, ylo, yhi)) return exact ? UI_PANE_STRETCH : 0;
        if (cur.n < UI_PANE_MAX) {
            int i = cur.n++;
            cur.lo[i] = lo, cur.hi[i] = hi, cur.ylo[i] = ylo, cur.yhi[i] = yhi, cur.side[i] = shade;
            cur.group[i] = groups.of[0];
        }
        if (rec.panes.n < UI_PANE_MAX) {
            int i = rec.panes.n++;
            rec.panes.lo[i] = lo, rec.panes.hi[i] = hi, rec.panes.ylo[i] = ylo, rec.panes.yhi[i] = yhi;
            rec.panes.side[i] = shade, rec.panes.group[i] = groups.of[0];
            size_t used = (size_t)(o->cur - o->seg);
            for (int j = 0; j < rec.n; j++) {
                if (!rec.el[j].at.kind || !ui_in_pane(&rec.panes, i, &rec.el[j].groups, rec.el[j].lo, rec.el[j].hi, rec.el[j].ylo,
                                                       rec.el[j].yhi))
                    continue;
                ui_late_t *at = &rec.el[j].at;
                float step = shade * at->step;
                if (at->kind == UI_LATE_BLOCK) {
                    if (*at->done == at->f[3]) *at->done += step;   // still known as narrowed when bound again
                    at->f[3] += step;
                }
                else if (o->recording && at->off + 8 + (at->kind == UI_LATE_VIEWPORT ? sizeof(p_viewports) : sizeof(p_scissor)) <= used) {
                    op_hdr h;
                    memcpy(&h, o->seg + at->off, sizeof h);
                    if (at->kind == UI_LATE_VIEWPORT && h.op == OP_VIEWPORTS) ((p_viewports *)(o->seg + at->off + 8))->v[0][0] += step;
                    if (at->kind == UI_LATE_SCISSOR && h.op == OP_SCISSOR) ((p_scissor *)(o->seg + at->off + 8))->x += (int32_t)lrintf(step);
                }
                at->kind = UI_LATE_NONE;
            }
        }
        return shade;
    }
    for (int i = 0; i < rec.panes.n; i++)
        if (ui_in_pane(&rec.panes, i, &groups, lo, hi, ylo, yhi)) return rec.panes.side[i];
    if (rec.n < UI_PANE_PENDING) {
        int j = rec.n++;
        rec.el[j].at = late, rec.el[j].groups = groups;
        rec.el[j].lo = lo, rec.el[j].hi = hi, rec.el[j].ylo = ylo, rec.el[j].yhi = yhi;
        return 0;
    }
    if (last.off.any) return 0;
    for (int i = 0; i < last.n; i++)
        if (ui_in_pane(&last, i, &groups, lo, hi, ylo, yhi)) return last.side[i];
    return 0;
}

// A viewport or scissor of the interface narrows like its elements. Elements inside a smaller viewport are placed in that
// viewport's clip space, which is narrow already, so ui_fit leaves them.
static void ui_rect(const Cpu *c, float *x, float *w, float y, float h, int viewport) {
    float k = res_ui_fit();
    if (k >= 1 || !ui_on_output) return;
    unsigned out[2], scene[2];
    res_sizes(out, scene);
    if (*x <= 0 && *w >= (float)out[0]) {
        if (viewport) ui_in_rect = 0;
        return;
    }
    if (!ui_caller(c)) return;
    float mid = out[0] / 2.0f, lo = *x / mid - 1, hi = (*x + *w) / mid - 1;
    uint64_t nd = ui_node(c);
    float shift = ui_shift(nd, lo, hi, k);
    // A list's rect inside an edge pane (the pause pane's portrait and level rings) moves with the pane.
    if (!nd || (ui_list_item && shift == 0)) {
        cmd_t *o = cmd_of(c);   // the caller records the rect next, at the end of the recording
        ui_late_t late = {viewport ? UI_LATE_VIEWPORT : UI_LATE_SCISSOR, NULL, NULL, (size_t)(o->cur - o->seg), (1 - k) * mid};
        int side = ui_edge_pane(c, lo, hi, 1 - 2 * (y + h) / out[1], 1 - 2 * y / out[1], 0, 0, late);
        shift = side < 0 ? k - 1 : side > 0 ? 1 - k : 0;
    }
    *x = mid + (*x - mid) * k + shift * mid;
    *w *= k;
    if (viewport) ui_in_rect = 1;
}

// A frosted pane (the Stats pane in Ground Gear, the Soul Challenge banner) first blurs the part of the frame behind it into
// a small target. Its block, bound while that target is set, holds that part as texture coordinates: scale, slant and
// offset across, the same down, then 1 1 0 0. The pane itself narrows and may move to an edge, so the part it blurs
// follows it; otherwise the pane shows, squeezed, what lies behind its 16:9 place. The tabs of the map's L/R bar are
// slanted (across depends on down, 0.024 over the tab's height), and they blurred the map behind their 16:9 place: the
// probe icon to the bar's left showed blurred inside it, and the FrontierNav tab's highlight reached too far left (#90).
#define UI_BACKDROP_SIZE 0x130
static void ui_fit_backdrop(const Cpu *c, uint64_t addr, float k) {
    static _Thread_local struct { uint64_t addr; float x, ox; } done[8];
    float *f = (float *)(uintptr_t)addr;
    if (f[2] != 0 || f[4] != 0 || f[6] != 0 || f[8] != 1 || f[9] != 1 || f[10] != 0 || f[11] != 0) return;
    float a = f[3] + (f[1] < 0 ? f[1] : 0), b = f[3] + f[0] + (f[1] > 0 ? f[1] : 0);   // the part's ends across
    if (!(f[0] > 0 && fabsf(f[1]) < f[0] && a >= -0.001f && b <= 1.001f && f[5] > 0)) return;
    unsigned slot = (unsigned)(addr >> 4) % 8;   // narrow already when bound again
    if (done[slot].addr == addr && done[slot].x == f[0] && done[slot].ox == f[3]) return;
    float lo = 2 * a - 1, hi = 2 * b - 1;   // the pane's reach in clip space, as ui_fit sees the pane
    float shift = ui_shift(ui_node(c), lo, hi, k);
    f[0] *= k, f[1] *= k, f[3] = (f[3] * 2 * k - k + shift + 1) / 2;
    done[slot].addr = addr, done[slot].x = f[0], done[slot].ox = f[3];
}

// The title screen shades its lower left corner with an unturned block half the canvas wide: from the canvas's left edge
// to its center, down to its bottom edge (#357). The whole title hangs off one node that spans the center, so the block
// narrowed with the rest and ended a quarter of the way into a 32:9 frame, a hard edge across the scene. Such a corner
// shade (one end on a side edge, the other on the center, its top or bottom on a canvas edge) keeps the canvas's scale
// instead: it reaches from the screen edge to the center as at 16:9. The elements drawn under the same parent that lie
// in its outer half (the copyright line) move to that screen edge with it. The menu row's labels lie inside the shade
// too, but one level deeper, under their own parent, and stay; ui_edge_pane takes elements at any depth under
// the shade's parent, so it would move them. Only the title's left corner has been seen; a right one is handled the
// same way. A shade from
// the frame before also counts, for an element drawn before its shade.
// More shades than UI_CORNER_MAX in a frame still keep their reach; only their elements stay narrowed. A frame with that
// many exact corner shades is not one this was made for.
#define UI_CORNER_MAX 4
#define UI_CORNER_SHADE 2
typedef struct { uint64_t node, parent; float lo, hi, ylo, yhi; int side; } ui_corner_t;

// The element whose children are being drawn: the saved register in the nearest frame of the child loop (ui_node). That
// frame lies a few frames above the bind (the fifth at most at the title), so eight are enough.
static uint64_t ui_parent(const Cpu *c) {
    uint64_t a = c->x[29];
    for (int d = 0; d < 8 && a && !(a & 7) && ui_readable(a, 0x48); d++) {
        const uint64_t *q = (const uint64_t *)(uintptr_t)a;
        if (q[1] == UI_CHILD_LR) return q[8];
        if (q[0] <= a) break;
        a = q[0];
    }
    return 0;
}

// Returns UI_CORNER_SHADE for a corner shade, else the side (-1 or 1) of the corner shade the element belongs to, or 0.
static int ui_corner(const Cpu *c, uint64_t node, const float *f, float lo, float hi) {
    static _Thread_local ui_corner_t cur[UI_CORNER_MAX], last[UI_CORNER_MAX];
    static _Thread_local int ncur, nlast;
    static _Thread_local uint32_t frame;
    uint32_t now = __atomic_load_n(&ui_frames, __ATOMIC_RELAXED);
    if (now != frame) {
        nlast = now - frame == 1 ? ncur : 0;
        memcpy(last, cur, sizeof last);
        ncur = 0, frame = now;
    }
    float y0 = f[7], y1 = f[7] + f[5], ylo = y0 < y1 ? y0 : y1, yhi = y0 < y1 ? y1 : y0;
    if (f[1] == 0 && f[4] == 0 && (fabsf(ylo + 1) < UI_EDGE_EXACT || fabsf(yhi - 1) < UI_EDGE_EXACT)) {
        int side = fabsf(lo + 1) < UI_EDGE_EXACT && fabsf(hi) < UI_EDGE_EXACT ? -1
                 : fabsf(hi - 1) < UI_EDGE_EXACT && fabsf(lo) < UI_EDGE_EXACT ? 1 : 0;
        if (side) {
            int seen = 0;   // the same shade bound again in this frame
            for (int i = 0; i < ncur; i++) seen |= cur[i].node == node && cur[i].lo == lo && cur[i].ylo == ylo && cur[i].yhi == yhi;
            if (!seen && ncur < UI_CORNER_MAX) cur[ncur++] = (ui_corner_t){node, ui_parent(c), lo, hi, ylo, yhi, side};
            return UI_CORNER_SHADE;
        }
    }
    uint64_t parent = 0;
    for (int i = 0; i < ncur + nlast; i++) {
        const ui_corner_t *r = i < ncur ? &cur[i] : &last[i - ncur];
        if (r->node != node) continue;
        if (!parent && !(parent = ui_parent(c))) return 0;
        float mid = (r->lo + r->hi) / 2;
        int in = r->side < 0 ? lo >= r->lo - UI_EDGE_EXACT && hi <= mid : lo >= mid && hi <= r->hi + UI_EDGE_EXACT;
        if (r->parent == parent && in && ylo >= r->ylo - UI_EDGE_EXACT && yhi <= r->yhi + UI_EDGE_EXACT) return r->side;
    }
    return 0;
}

static void ui_fit_done(uint64_t *at, float *x, uint64_t addr, const float *f) {
    *at = addr, x[0] = f[0], x[1] = f[3], x[2] = f[5], x[3] = f[7];
}

static void ui_fit(const Cpu *c, int st, uint64_t addr, uint64_t size) {
    static _Thread_local struct { uint64_t addr; float x[4]; } done[64];   // x: the block's f[0] f[3] f[5] f[7] once narrowed
    float k = res_ui_fit();
    if (k >= 1 || st != 0 || c->x[30] != UI_BIND_LR) return;
    if (!ui_on_output) {
        if (size == UI_BACKDROP_SIZE) ui_fit_backdrop(c, addr, k);
        return;
    }
    // The smallest blocks are 0x70 bytes: the Soul Challenge circle's matrix and colour.
    if (ui_in_rect || size < 0x70 || size > 0x400) return;
    // The address is read as is, as the uniform snapshots do: asking the system about it on every bind took the game from
    // 60 fps to 10 on a wide frame.
    float *f = (float *)(uintptr_t)addr;
    if (f[2] != 0 || f[6] != 0 || f[8] != 0 || f[9] != 0 || f[10] != 0 || f[11] != 0) return;
    // A block bound for a second draw is narrow already. It is known by its address and its rect as narrowed: the width
    // alone is not enough, as the game reuses the addresses for other elements frame by frame, and the world labels come
    // in fixed widths, some half of another (0.35 and 0.175 of the clip width). A fresh label at the address of one
    // narrowed to its own width passed for done and kept the canvas's scale for that frame: twice as wide and twice as
    // far from the centre, as NPC names and icons flashed at some camera angles (#224).
    unsigned slot = (unsigned)(addr >> 4) % 64;
    if (done[slot].addr == addr && done[slot].x[0] == f[0] && done[slot].x[1] == f[3] && done[slot].x[2] == f[5] &&
        done[slot].x[3] == f[7]) return;
    float a = f[3], b = f[3] + f[0], lo = a < b ? a : b, hi = a < b ? b : a;
    // An element as wide as the canvas, or a tall shade over a whole side, keeps its full reach. Tall means over three
    // quarters of the canvas's height: the Load Game rows and the Active Members level linework (the lower right quarter)
    // also start at a screen edge, and they narrow like the rest. Some elements only look that wide: they carry their shape in the vertices, in units of the canvas width on both axes, so the matrix's rows
    // keep the canvas's 16:9 ratio, turned for spinning ones (the battle arts' charge rings, the autosave banner). Those
    // narrow like the rest, placed by their origin.
    if (fabsf(f[0]) >= UI_FULL_WIDTH || (hi - lo >= 1 && fabsf(f[5]) >= UI_TALL && (lo <= -0.99f || hi >= 0.99f))) {
        float rx = hypotf(f[0], f[1]), ry = hypotf(f[4], f[5]);
        if (!(rx > 0) || fabsf(ry / rx - 16.0f / 9.0f) > 0.02f) return;
        lo = hi = f[3];
    }
    uint64_t nd = ui_node(c);
    float shift = ui_shift(nd, lo, hi, k);
    if (nd && shift == 0 && !ui_list_item) {
        int corner = ui_corner(c, nd, f, lo, hi);
        // Left out of done: the block keeps the game's own values, which the game may write again to the same address,
        // and the shade must be found again in every frame for its elements.
        if (corner == UI_CORNER_SHADE) return;
        if (corner) shift = corner < 0 ? k - 1 : 1 - k;
    }
    // An unturned element of a menu's own list (no node, so no shift) that ends on a canvas edge without reaching past
    // the centre, and on the top or bottom edge, is a pane's shade (ui_edge_pane): it and its pane move to that screen
    // edge, or over a scrolling layer such as the map the shade keeps its inner end and reaches out to the screen edge.
    // Only a wide one counts: the map's tiles (0.27 of the canvas width in clip space), segment outlines, icons and
    // world markers sit on such lists and end on a canvas edge whenever they are scrolled there, and stretching one
    // smeared it over its neighbours (#90, #91).
    int right = fabsf(hi - 1) < UI_EDGE_EXACT && lo >= -UI_EDGE_EXACT, left = fabsf(lo + 1) < UI_EDGE_EXACT && hi <= UI_EDGE_EXACT;
    if (!nd || (ui_list_item && shift == 0)) {
        float y0 = f[7], y1 = f[7] + f[5];
        // A pane slides in from its side, its shade past the canvas edge until it settles on it.
        int past = (hi >= 1 - UI_EDGE_EXACT && lo >= -UI_EDGE_EXACT && lo < 1) - (lo <= UI_EDGE_EXACT - 1 && hi <= UI_EDGE_EXACT && hi > -1);
        int side = ui_edge_pane(c, lo, hi, y0 < y1 ? y0 : y1, y0 < y1 ? y1 : y0,
                                hi - lo >= UI_EDGE_WIDE && f[1] == 0 && f[4] == 0 ? past : 0, right || left,
                                (ui_late_t){UI_LATE_BLOCK, f, &done[slot].x[1], 0, 1 - k});
        if (side == UI_PANE_STRETCH) {
            float p = right ? (1 - lo * k) / (hi - lo) : (hi * k + 1) / (hi - lo), q = right ? 1 - p * hi : -1 - p * lo;
            f[0] *= p, f[3] = f[3] * p + q;
            ui_fit_done(&done[slot].addr, done[slot].x, addr, f);
            return;
        }
        shift = side < 0 ? k - 1 : side > 0 ? 1 - k : 0;
    }
    f[0] *= k, f[1] *= k, f[3] = f[3] * k + shift;
    ui_fit_done(&done[slot].addr, done[slot].x, addr, f);
}

// Uniform and storage buffers: one record per binding (CB_SIZE/ADDRESS 4 words + CB_BIND 1 on hardware).
static void bind_buffers(const Cpu *c, uint32_t op) {   // (cmd, stage, first, n, const NVNbufferRange *ranges)
    cmd_t *o = cmd_of(c);
    int st = (int)arg_x(c, 1), first = (int)arg_x(c, 2), n = (int)arg_x(c, 3);
    const NVNbufferRange *rg = arg_p(c, 4);
    for (int i = 0; i < n; i++) {
        if (op == OP_BIND_UBO && first + i == 0) ui_fit(c, st, rg[i].address, rg[i].size);
        *REC(o, op, p_bind_buf) = (p_bind_buf){st, first + i, rg[i].address, rg[i].size};
        hw_fix(o, 20);
    }
}
static void bind_buffer(const Cpu *c, uint32_t op) {    // (cmd, stage, index, NVNbufferAddress address, size_t size)
    cmd_t *o = cmd_of(c);
    if (op == OP_BIND_UBO && arg_x(c, 2) == 0) ui_fit(c, (int)arg_x(c, 1), arg_x(c, 3), arg_x(c, 4));
    *REC(o, op, p_bind_buf) = (p_bind_buf){(int)arg_x(c, 1), (int)arg_x(c, 2), arg_x(c, 3), arg_x(c, 4)};
    hw_fix(o, 20);
}
NVN_API(nvnCommandBufferBindUniformBuffer) { bind_buffer(c, OP_BIND_UBO); }
NVN_API(nvnCommandBufferBindUniformBuffers) { bind_buffers(c, OP_BIND_UBO); }
NVN_API(nvnCommandBufferBindStorageBuffer) { bind_buffer(c, OP_BIND_SSBO); }
NVN_API(nvnCommandBufferBindStorageBuffers) { bind_buffers(c, OP_BIND_SSBO); }
// Texture, image and separate handle binds. A deferred bind (NVN 55 *Deferred entry points, the fallback of the inline
// fast paths) keeps the pointer to the game's handle array: the original driver (sdk+0x46cc00 BindTexturesDeferred)
// reads the handles when the command buffer is submitted, and the game fills its material handle tables after
// recording and before the submit (nvn_submit_prepare). hw_bytes: the hardware size of the plain variant.
static void bind_handles(cmd_t *o, uint32_t op, int st, int first, int n, const uint64_t *h, int deferred, size_t hw_bytes) {
    if (n < 0 || n > 32) { rt_log("nvn: bind of %d handles", n); return; }
    p_bind_handles *r = RECN(o, op, p_bind_handles, h, n);
    r->stage = st;
    r->first = first;
    r->n = n;
    r->src = deferred ? (uint64_t)(uintptr_t)h : 0;
    memcpy(r->h, h, 8 * (size_t)n);
    hw_fix(o, hw_bytes ? hw_bytes : 16 + 4 * (size_t)n);   // macro 7 + method 0x1a2c + CB_POS + one word per binding
}
static void bind_handle_array(const Cpu *c, uint32_t op, int deferred, int wide) {   // (cmd, stage, first, n, handles)
    int n = (int)arg_x(c, 3);
    bind_handles(cmd_of(c), op, (int)arg_x(c, 1), (int)arg_x(c, 2), n, arg_p(c, 4), deferred,
                 wide && n >= 0 && n <= 32 ? 16 + 8 * (size_t)n : 0);
}
static void bind_one_handle(const Cpu *c, uint32_t op, size_t hw_bytes) {   // (cmd, stage, index, handle)
    uint64_t v = arg_x(c, 3);
    if (op == OP_BIND_TEX && !hw_bytes) v = appendage_glyph_handle(c, v);
    bind_handles(cmd_of(c), op, (int)arg_x(c, 1), (int)arg_x(c, 2), 1, &v, 0, hw_bytes);
}
// Combined texture handles share the texture slots with separate textures (sampler id in bits 20 and up). Images
// (writable textures): handle = texture pool index; the game does not call RegisterImage, images and textures share
// their registration.
NVN_API(nvnCommandBufferBindTexture) { bind_one_handle(c, OP_BIND_TEX, 0); }
NVN_API(nvnCommandBufferBindTextures) { bind_handle_array(c, OP_BIND_TEX, 0, 0); }
NVN_API(nvnCommandBufferBindImage) { bind_one_handle(c, OP_BIND_IMG, 24); }
NVN_API(nvnCommandBufferBindImages) { bind_handle_array(c, OP_BIND_IMG, 0, 1); }
NVN_API(nvnCommandBufferBindSeparateTexture) { bind_one_handle(c, OP_BIND_TEX, 24); }
NVN_API(nvnCommandBufferBindSeparateTextures) { bind_handle_array(c, OP_BIND_TEX, 0, 1); }
NVN_API(nvnCommandBufferBindSeparateSampler) { bind_one_handle(c, OP_BIND_SAMP, 24); }
NVN_API(nvnCommandBufferBindSeparateSamplers) { bind_handle_array(c, OP_BIND_SAMP, 0, 1); }
// void nvnCommandBufferBind{Textures,Images,SeparateTextures,SeparateSamplers}Deferred(NVNcommandBuffer *cmd,
// NVNshaderStage stage, int first, int n, const T *handles) (NVN 55, no prototype in nvn.h)
NVN_API(nvnCommandBufferBindTexturesDeferred) { bind_handle_array(c, OP_BIND_TEX, 1, 0); }
NVN_API(nvnCommandBufferBindImagesDeferred) { bind_handle_array(c, OP_BIND_IMG, 1, 1); }
NVN_API(nvnCommandBufferBindSeparateTexturesDeferred) { bind_handle_array(c, OP_BIND_TEX, 1, 1); }
NVN_API(nvnCommandBufferBindSeparateSamplersDeferred) { bind_handle_array(c, OP_BIND_SAMP, 1, 1); }
// void nvnCommandBufferBind{Uniform,Storage}BuffersDeferred(NVNcommandBuffer *cmd, NVNshaderStage stage, int first,
// int n, const NVNbufferRange *ranges): buffer ranges still bind at record time
NVN_API(nvnCommandBufferBindUniformBuffersDeferred) {
    static int once;
    if (!once++) NVN_LOG("BindUniformBuffersDeferred: buffer ranges bind at record time");
    bind_buffers(c, OP_BIND_UBO);
}
NVN_API(nvnCommandBufferBindStorageBuffersDeferred) {
    static int once;
    if (!once++) NVN_LOG("BindStorageBuffersDeferred: buffer ranges bind at record time");
    bind_buffers(c, OP_BIND_SSBO);
}
// void nvnCommandBufferSetStencil{ValueMask,Mask,Ref}(NVNcommandBuffer *cmd, NVNface face, int value)
NVN_API(nvnCommandBufferSetStencilValueMask) {
    *REC(cmd_of(c), OP_STENCIL, p_stencil) = (p_stencil){(int)arg_x(c, 1), (int)arg_x(c, 2), 0, 0, 0};
}
NVN_API(nvnCommandBufferSetStencilMask) {
    *REC(cmd_of(c), OP_STENCIL, p_stencil) = (p_stencil){(int)arg_x(c, 1), 0, (int)arg_x(c, 2), 0, 1};
}
NVN_API(nvnCommandBufferSetStencilRef) {
    *REC(cmd_of(c), OP_STENCIL, p_stencil) = (p_stencil){(int)arg_x(c, 1), 0, 0, (int)arg_x(c, 2), 2};
}
// void nvnCommandBufferSetPolygonOffsetClamp(NVNcommandBuffer *cmd, float factor, float units, float clamp)
NVN_API(nvnCommandBufferSetPolygonOffsetClamp) {
    *REC(cmd_of(c), OP_POLY_OFFSET, p_poly_offset) = (p_poly_offset){arg_s(c, 0), arg_s(c, 1), arg_s(c, 2)};
}
// void nvnCommandBufferDrawArrays(NVNcommandBuffer *cmd, NVNdrawPrimitive prim, int first, int count)
// XCX_DRAW_CALLERS (draw_caller above): each draw call below is tallied by its call site.
NVN_API(nvnCommandBufferDrawArrays) {
    if (TEST_HOOKS_ON() && g_test_draw_callers) draw_caller(c, (int)arg_x(c, 3), 1);
    *REC(cmd_of(c), OP_DRAW, p_draw) = (p_draw){(int)arg_x(c, 1), (int)arg_x(c, 2), (int)arg_x(c, 3), 0, 1};
}
// The game draws its grass from two twin functions of its grass renderer, five instanced draw calls each, the meshes of
// Noctilum's grass among them. Their return addresses all lie in main+0x992308..0x9928f8 (the first function's at
// 0x992308, 0x9923b4, 0x99243c, 0x9924e4 and 0x99256c, the second's at 0x992730, 0x9927ec, 0x99282c, 0x9928bc and
// 0x9928f8), and no other draw call returns into that range (XCX_DRAW_CALLERS=1 in Noctilum, where the nearest others
// return to main+0x99053c and main+0x9adb04). The replay narrows the AMD draw barrier to those draws
// (vk_exec_draw.c draw_barrier_prepare).
enum { GRASS_DRAW_LO = 0x992308, GRASS_DRAW_HI = 0x9928f8 };
static uint32_t draw_flags(const Cpu *c) {
    uint64_t at = c->x[30] - (MOD_MAIN_BASE + GRASS_DRAW_LO);
    return at <= GRASS_DRAW_HI - GRASS_DRAW_LO ? DRAW_GRASS : 0;
}
// void nvnCommandBufferDrawArraysInstanced(NVNcommandBuffer *cmd, NVNdrawPrimitive prim, int first, int count,
// int base_instance, int instances): zero instances draw nothing
NVN_API(nvnCommandBufferDrawArraysInstanced) {
    int inst = (int)arg_x(c, 5);
    if (inst <= 0) return;
    if (TEST_HOOKS_ON() && g_test_draw_callers) draw_caller(c, (int)arg_x(c, 3), inst);
    *REC(cmd_of(c), OP_DRAW, p_draw) = (p_draw){(int)arg_x(c, 1), (int)arg_x(c, 2), (int)arg_x(c, 3), (int)arg_x(c, 4), inst,
                                                draw_flags(c)};
}
// void nvnCommandBufferDrawElements(NVNcommandBuffer *cmd, NVNdrawPrimitive prim, NVNindexType type, int count,
// NVNbufferAddress indices)
NVN_API(nvnCommandBufferDrawElements) {
    cmd_t *o = cmd_of(c);
    if (TEST_HOOKS_ON() && g_test_draw_callers) draw_caller(c, (int)arg_x(c, 3), 1);
    *REC(o, OP_DRAW_IDX, p_draw_idx) = (p_draw_idx){(int)arg_x(c, 1), (int)arg_x(c, 2), (int)arg_x(c, 3), 0, 0, 1, arg_x(c, 4)};
    hw_fix(o, 48);
}
// void nvnCommandBufferDrawElementsBaseVertex(..., NVNbufferAddress indices, int base_vertex)
NVN_API(nvnCommandBufferDrawElementsBaseVertex) {
    cmd_t *o = cmd_of(c);
    if (TEST_HOOKS_ON() && g_test_draw_callers) draw_caller(c, (int)arg_x(c, 3), 1);
    *REC(o, OP_DRAW_IDX, p_draw_idx) =
        (p_draw_idx){(int)arg_x(c, 1), (int)arg_x(c, 2), (int)arg_x(c, 3), (int)arg_x(c, 5), 0, 1, arg_x(c, 4)};
    hw_fix(o, 44);
}
// void nvnCommandBufferDrawElementsInstanced(..., NVNbufferAddress indices, int base_vertex, int base_instance,
// int instances): assumed to use the 6-parameter draw macro of the base-vertex form (unverified)
NVN_API(nvnCommandBufferDrawElementsInstanced) {
    cmd_t *o = cmd_of(c);
    if (TEST_HOOKS_ON() && g_test_draw_callers)
        draw_caller(c, (int)arg_x(c, 3), (int)arg_x(c, 7) > 0 ? (int)arg_x(c, 7) : 1);   // replayed as one
    *REC(o, OP_DRAW_IDX, p_draw_idx) = (p_draw_idx){(int)arg_x(c, 1), (int)arg_x(c, 2), (int)arg_x(c, 3),
                                                    (int)arg_x(c, 5), (int)arg_x(c, 6), (int)arg_x(c, 7), arg_x(c, 4),
                                                    draw_flags(c)};
    hw_fix(o, 44);
}
// void nvnCommandBufferDrawElementsIndirect(NVNcommandBuffer *cmd, NVNdrawPrimitive prim, NVNindexType type,
// NVNbufferAddress indices, NVNbufferAddress indirect): the arguments at indirect are often GPU-written, so the replay
// draws with vkCmdDrawIndexedIndirect from the pool buffer (nxnative hle_nvn.c, SavageWindRecomp cmdbuf.c)
NVN_API(nvnCommandBufferDrawElementsIndirect) {
    if (TEST_HOOKS_ON() && g_test_draw_callers) draw_caller(c, 0, -1);
    *REC(cmd_of(c), OP_DRAW_IDX_IND, p_draw_idx_ind) = (p_draw_idx_ind){(int)arg_x(c, 1), (int)arg_x(c, 2), arg_x(c, 3), arg_x(c, 4)};
}
// void nvnCommandBufferDispatchCompute(NVNcommandBuffer *cmd, int x, int y, int z): caller = the game's return address
NVN_API(nvnCommandBufferDispatchCompute) {
    *REC(cmd_of(c), OP_DISPATCH, p_dispatch) = (p_dispatch){(int)arg_x(c, 1), (int)arg_x(c, 2), (int)arg_x(c, 3), c->x[30]};
}
// void nvnCommandBufferDispatchComputeIndirect(NVNcommandBuffer *cmd, NVNbufferAddress indirect): vkCmdDispatchIndirect
NVN_API(nvnCommandBufferDispatchComputeIndirect) {
    *REC(cmd_of(c), OP_DISPATCH_IND, p_dispatch_ind) = (p_dispatch_ind){arg_x(c, 1), c->x[30]};
}
// void nvnCommandBufferClearBuffer(NVNcommandBuffer *cmd, NVNbufferAddress addr, size_t size, uint32_t value)
NVN_API(nvnCommandBufferClearBuffer) {
    *REC(cmd_of(c), OP_CLEAR_BUF, p_clear_buf) = (p_clear_buf){arg_x(c, 1), arg_x(c, 2), (uint32_t)arg_x(c, 3), 0};
}
// void nvnCommandBufferReportValue(NVNcommandBuffer *cmd, uint32_t value, NVNbufferAddress addr): the value lands when
// the GPU reaches this point. Recorded as a 4-byte ClearBuffer, so it stays in GPU order with the ClearBuffer resets of
// the same counter (main+0x7b9274 modes 1-3) and works in CPU-invisible pools; the CPU sees it after the fence, as a
// counter report.
NVN_API(nvnCommandBufferReportValue) {
    *REC(cmd_of(c), OP_CLEAR_BUF, p_clear_buf) = (p_clear_buf){arg_x(c, 2), 4, (uint32_t)arg_x(c, 1), 0};
}
// Colour reduction is a Maxwell bandwidth hint for blending into compressed targets: no effect on the result.
// void nvnCommandBufferSetColorReductionEnable(cmd, NVNboolean enable), SetColorReductionThresholds(cmd, class, const int *)
NVN_API(nvnCommandBufferSetColorReductionEnable) { (void)c; }
NVN_API(nvnCommandBufferSetColorReductionThresholds) { (void)c; }
// void nvnCommandBufferBarrier(NVNcommandBuffer *cmd, int bits)
NVN_API(nvnCommandBufferBarrier) { REC(cmd_of(c), OP_BARRIER, p_barrier)->bits = (int)arg_x(c, 1); }
// void nvnCommandBufferSetTexturePool / SetSamplerPool(NVNcommandBuffer *cmd, const NVNtexturePool / NVNsamplerPool *)
NVN_API(nvnCommandBufferSetTexturePool) { REC(cmd_of(c), OP_SET_TEX_POOL, p_set_pool)->pool = arg_p(c, 1); }
NVN_API(nvnCommandBufferSetSamplerPool) { REC(cmd_of(c), OP_SET_SAMP_POOL, p_set_pool)->pool = arg_p(c, 1); }
// void nvnCommandBufferCopyBufferToTexture(NVNcommandBuffer *cmd, NVNbufferAddress src, const NVNtexture *dst,
// const NVNtextureView *view, const NVNcopyRegion *region, int flags)
NVN_API(nvnCommandBufferCopyBufferToTexture) {
    p_copy_b2t *o = REC(cmd_of(c), OP_COPY_B2T, p_copy_b2t);
    o->src = arg_x(c, 1);
    o->tex = tex_pin(arg_p(c, 2));
    copy_view(&o->view, &o->has_view, arg_p(c, 3));
    o->r = *(const NVNcopyRegion *)arg_p(c, 4);
    o->flags = (int)arg_x(c, 5);
}
// void nvnCommandBufferCopyTextureToBuffer(NVNcommandBuffer *cmd, const NVNtexture *src, const NVNtextureView *view,
// const NVNcopyRegion *region, NVNbufferAddress dst, int flags): p_copy_b2t with src = the destination address
NVN_API(nvnCommandBufferCopyTextureToBuffer) {
    p_copy_b2t *o = REC(cmd_of(c), OP_COPY_T2B, p_copy_b2t);
    o->src = arg_x(c, 4);
    o->tex = tex_pin(arg_p(c, 1));
    copy_view(&o->view, &o->has_view, arg_p(c, 2));
    o->r = *(const NVNcopyRegion *)arg_p(c, 3);
    o->flags = (int)arg_x(c, 5);
}
// void nvnCommandBufferClearTexture{,ui}(NVNcommandBuffer *cmd, const NVNtexture *tex, const NVNtextureView *view,
// const NVNcopyRegion *region, const float / uint32_t *rgba, int mask)
static void clear_texture(const Cpu *c, int is_uint) {
    p_clear_tex *o = REC(cmd_of(c), OP_CLEAR_TEX, p_clear_tex);
    o->tex = tex_pin(arg_p(c, 1));
    copy_view(&o->view, &o->has_view, arg_p(c, 2));
    o->r = *(const NVNcopyRegion *)arg_p(c, 3);
    o->mask = (int)arg_x(c, 5);
    o->is_uint = (uint8_t)is_uint;
    memcpy(o->c.u, arg_p(c, 4), 16);
}
NVN_API(nvnCommandBufferClearTexture) { clear_texture(c, 0); }
NVN_API(nvnCommandBufferClearTextureui) { clear_texture(c, 1); }
// void nvnCommandBufferCopyTextureToTexture(NVNcommandBuffer *cmd, const NVNtexture *src, const NVNtextureView *src_view,
// const NVNcopyRegion *src_region, const NVNtexture *dst, const NVNtextureView *dst_view,
// const NVNcopyRegion *dst_region, int flags)
NVN_API(nvnCommandBufferCopyTextureToTexture) {
    p_copy_t2t *o = REC(cmd_of(c), OP_COPY_T2T, p_copy_t2t);
    o->src = tex_pin(arg_p(c, 1));
    o->dst = tex_pin(arg_p(c, 4));
    copy_view(&o->sv, &o->has_sv, arg_p(c, 2));
    copy_view(&o->dv, &o->has_dv, arg_p(c, 5));
    o->sr = *(const NVNcopyRegion *)arg_p(c, 3);
    o->dr = *(const NVNcopyRegion *)arg_p(c, 6);
    o->flags = (int)arg_x(c, 7);
}
// void nvnCommandBufferDownsample(NVNcommandBuffer *cmd, const NVNtexture *src, const NVNtexture *dst): level 0 of src
// into level 0 of dst, whole extents, filtered. Recorded as a linear-filter texture copy: copy_t2t resolves a
// multisample source into an equal-size target and blits (2x2 average at half size) between sizes. As nxnative
// hle_nvn.c and SavageWindRecomp cmdbuf.c record it; docs/maxwell.md 1.19.
NVN_API(nvnCommandBufferDownsample) {
    p_copy_t2t *o = REC(cmd_of(c), OP_COPY_T2T, p_copy_t2t);
    o->src = tex_pin(arg_p(c, 1));
    o->dst = tex_pin(arg_p(c, 2));
    if (o->src) o->sr = (NVNcopyRegion){0, 0, 0, (int)o->src->d.width, (int)o->src->d.height, 1};
    if (o->dst) o->dr = (NVNcopyRegion){0, 0, 0, (int)o->dst->d.width, (int)o->dst->d.height, 1};
    o->flags = NVN_COPY_FLAGS_LINEAR_FILTER_BIT;
}
// void nvnCommandBufferSetCopyRowStride(NVNcommandBuffer *cmd, ptrdiff_t stride)
NVN_API(nvnCommandBufferSetCopyRowStride) { REC(cmd_of(c), OP_COPY_STRIDE, p_copy_stride)->stride = (int64_t)arg_x(c, 1); }
// void nvnCommandBufferSetBlendColor(NVNcommandBuffer *cmd, const float *rgba)
NVN_API(nvnCommandBufferSetBlendColor) { memcpy(REC(cmd_of(c), OP_BLEND_COLOR, p_blend_color)->rgba, arg_p(c, 1), 16); }

// Commands without an effect on this replay (hle_nvn.c g_nops): WaitSync and WaitEvent order work against other queues
// or the CPU, and every submit replays in order on one queue; shader scratch memory and the tessellation patch size
// have no host counterpart the replay needs.
// void nvnCommandBufferWaitSync(NVNcommandBuffer *cmd, const NVNsync *sync), WaitEvent(cmd, const NVNevent *event,
// NVNeventWaitMode mode, uint32_t value), SetShaderScratchMemory(cmd, const NVNmemoryPool *pool, ptrdiff_t offset,
// size_t size), SetPatchSize(cmd, int size)
NVN_API(nvnCommandBufferWaitSync) { (void)c; }
NVN_API(nvnCommandBufferWaitEvent) { (void)c; }
NVN_API(nvnCommandBufferSetShaderScratchMemory) { (void)c; }
NVN_API(nvnCommandBufferSetPatchSize) { (void)c; }

// ---------- submit
// What the console reads at the submit call is read here, on the game thread: every handle must be a live recording,
// and deferred binds take the handles the game's arrays hold now (the game fills its tables for the next frame as soon
// as the submit returns). The result is written into the recording copy.
static uint64_t def_reads, def_changed, n_clones;

static int resolve_deferred(const uint8_t *p, int depth) {   // returns the number of deferred binds
    int nd = 0;
    for (;;) {
        op_hdr h;
        memcpy(&h, p, sizeof h);
        if (h.size < 8 || (h.size & 7) || h.op >= OP_COUNT_)
            rt_fatal("nvn: corrupt recording at %p while resolving deferred binds (op %u size %u)", (const void *)p,
                     h.op, h.size);
        if (h.op == OP_END) return nd;
        if (h.op == OP_JUMP) {
            memcpy(&p, p + 8, 8);
            continue;
        }
        if (h.op == OP_CALL) {
            uint64_t t;
            memcpy(&t, p + 8, 8);
            if (depth >= 16) rt_fatal("nvn: deferred bind resolution: call depth over 16");
            nd += resolve_deferred((const uint8_t *)(uintptr_t)t, depth + 1);
        } else if (h.op == OP_BIND_TEX || h.op == OP_BIND_IMG || h.op == OP_BIND_SAMP) {
            p_bind_handles *b = (p_bind_handles *)(uintptr_t)(p + 8);
            if (b->src && b->n > 0 && b->n <= 32) {
                nd++;
                uint64_t cur[32];
                memcpy(cur, (const void *)(uintptr_t)b->src, 8 * (size_t)b->n);
                __atomic_fetch_add(&def_reads, 1, __ATOMIC_RELAXED);
                if (memcmp(cur, b->h, 8 * (size_t)b->n)) {
                    if (__atomic_fetch_add(&def_changed, 1, __ATOMIC_RELAXED) < 6)
                        NVN_LOG("deferred bind read new handles at submit: stage %d slot %d, %#llx at record -> %#llx",
                                b->stage, b->first, (unsigned long long)b->h[0], (unsigned long long)cur[0]);
                    memcpy(b->h, cur, 8 * (size_t)b->n);
                }
            }
        }
        p += h.size;
    }
}

void nvn_submit_prepare(const uint64_t *handles, int n) {
    uint64_t now = __atomic_add_fetch(&nsubmits, 1, __ATOMIC_RELAXED);
    for (int i = 0; i < n; i++) copy_touch(handles[i], now, "QueueSubmitCommands");
    for (int i = 0; i < n; i++) resolve_deferred((const uint8_t *)(uintptr_t)handles[i], 0);
}

// Asynchronous replay. A copy a queued submission still reads keeps that submission's deferred binds: when it holds
// deferred binds (or is not known to hold none), this submission gets a clone, resolved here and freed after its replay.
void nvn_submit_prepare_async(const uint64_t *handles, uint64_t *out, int n) {
    uint64_t now = __atomic_add_fetch(&nsubmits, 1, __ATOMIC_RELAXED);
    uint64_t replayed = gfx_replayed_submits();
    plat_mutex_lock(&copy_lock);
    if (nzombies) zombie_sweep(replayed);
    for (int i = 0; i < n; i++) {
        copy_prefix *pf = copy_find(handles[i]);
        if (!pf) {
            plat_mutex_unlock(&copy_lock);
            rt_fatal("nvn: QueueSubmitCommands: command handle %#llx is not a live recording (released or never recorded)",
                     (unsigned long long)handles[i]);
        }
        out[i] = handles[i];
        if (pf->used_at > replayed && pf->used_at != now && pf->deferred != 1) {
            size_t sz = sizeof *pf + pf->bytes;
            copy_prefix *cl = malloc(sz);
            if (!cl) rt_fatal("nvn: out of memory (recording clone, %zu bytes)", sz);
            memcpy(cl, pf, sz);
            cl->magic = 0;   // not a live handle: the game never sees it
            cl->used_at = now;
            zombie_add(cl);
            out[i] = (uintptr_t)(cl + 1);
            __atomic_fetch_add(&n_clones, 1, __ATOMIC_RELAXED);
        } else {
            pf->used_at = now;
        }
    }
    plat_mutex_unlock(&copy_lock);
    for (int i = 0; i < n; i++) {
        int nd = resolve_deferred((const uint8_t *)(uintptr_t)out[i], 0);
        if (out[i] == handles[i]) ((copy_prefix *)(uintptr_t)out[i] - 1)->deferred = nd ? 2 : 1;
    }
    if (now % 7200 == 0)
        rt_log("nvn: asynchronous replay at submit %llu: %llu recording clones so far, %u copies waiting for the replay",
               (unsigned long long)now, (unsigned long long)__atomic_load_n(&n_clones, __ATOMIC_RELAXED), nzombies);
}

uint64_t nvn_submit_count(void) { return __atomic_load_n(&nsubmits, __ATOMIC_RELAXED); }

const char *nvn_op_name(uint32_t op) {
    static const char *const names[] = {
        "END", "JUMP", "BEGIN", "CALL", "SIGNAL_EVENT", "REPORT_COUNTER", "COPY_B2B", "UPDATE_UB", "SET_RT",
        "CLEAR_COLOR", "CLEAR_DS", "VIEWPORTS", "SCISSOR", "DEPTH_RANGE", "BIND_PROGRAM", "BIND_STATE", "BIND_VATTR",
        "BIND_VSTREAM", "BIND_VBUF", "BIND_UBO", "BIND_SSBO", "BIND_TEX", "BIND_SAMP", "STENCIL", "POLY_OFFSET", "DRAW",
        "DRAW_IDX", "DISPATCH", "BARRIER", "SET_TEX_POOL", "SET_SAMP_POOL", "COPY_B2T", "COPY_STRIDE", "BLEND_COLOR",
        "COPY_T2B", "BIND_IMG", "COPY_T2T", "RESET_COUNTER", "CLEAR_TEX", "DEPTH_CLAMP", "RENDER_ENABLE",
        "RASTER_DISCARD", "RENDER_COND", "PRIM_RESTART", "DRAW_IDX_IND", "DISPATCH_IND", "CLEAR_BUF",
    };
    _Static_assert(sizeof names / sizeof *names == OP_COUNT_, "one name per op");
    return op < OP_COUNT_ ? names[op] : "?";
}
