// Fixed-30 Hz stepping with render-rate local bone interpolation for the 2D/multi-link cloth solver
// (main+0x26df40, hooked via recomp/cloth_step.py).
//
// Each frame, main+0x26dba0 copies the live animated skeleton into non-cloth parent bones (bone+0x2f8 bit 1 == 0)
// and resets simulated cloth bones (bit 1 != 0) to bind pose (bone+0x40 = bone). main+0x268f9c (which tail-calls
// main+0x2669a0) and main+0x267860 then advance the particles and write each cloth bone's local 4x4 matrix to
// bone+0x50 (pointing bone+0x40 at bone+0x50). Running that coupled feedback loop at high frame rates breaks several
// 30-FPS assumptions at once (unilateral compression writeback, Euler-clamped position-only writeback runaway, and
// stepped-anchor impulses).
//
// Stepping the solver loop on a per-manager 1/30 s accumulator keeps the solver at fixed 1/30 s deltas matching
// 30 FPS physics behavior while parent bones update at render rate; interpolating each simulated cloth bone's local
// matrix between the previous and current 30 Hz poses lets main+0x26ea00 -> main+0x26c5e4 -> main+0x26c648 compose
// the smooth local pose onto the live render-rate parent skeleton every frame.
//
// A cloth the game has switched off (cloth+0x80 == 0) or bypassed by distance (cloth+0x84 != 0) isn't simulated: the
// writeback hands its bones the animation's pose. Those cloths run on every drawn frame as in the game, and their bones
// stay out of the blend; the manager's other cloths keep the 30 Hz clock.
#include "cloth_step.h"
#ifndef CLOTH_STEP_TEST
#include "host.h"
#include "platform/platform.h"
#endif
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef CLOTH_STEP_TEST
int cloth_step_test_xcx60_on = 1;
uint64_t cloth_step_test_ns = 1;
#define NOW_NS() cloth_step_test_ns
#else
#define NOW_NS() plat_now_ns()
#endif

enum {
    CLOTH_MAX_MANAGERS = 512,
    CLOTH_MAX_COUNT = 256,
    CLOTH_MAX_BONES = 4096,
    CLOTH_MAX_STEPS_PER_FRAME = 4,
    CLOTH_MAX_TREE_DEPTH = 64,
    CLOTH_MAX_TREE_NODES = 4096,

    // Verified XCX DE 2.0.0 struct layouts (recomp/cloth_step.py).
    MGR_SKEL_WRAP = 0x30,
    MGR_CLOTHES = 0x68,
    MGR_CLOTH_COUNT = 0x70,
    MGR_ROOT_MTX = 0x90,
    MGR_AGE = 0xfc,
    MGR_WARMUP = 0xfe,

    SKEL_BONES_BEGIN = 0x98,
    SKEL_BONES_END = 0xa0,

    BONE_STRIDE = 0x330,
    BONE_LOCAL_PTR = 0x40,
    BONE_DYN_MTX = 0x50,
    BONE_FIRST_CHILD = 0x1a0,
    BONE_NEXT_SIBLING = 0x1a8,
    BONE_FLAGS = 0x2f8,
    BONE_FLAG_DIRTY = 0x1u,
    BONE_FLAG_CLOTH = 0x2u,

    CLOTH_ENABLED = 0x80,
    CLOTH_BYPASS_FLAG = 0x84,
    CLOTH_RESET_FLAG = 0x8c,
};

static const double DT_30 = 1.0 / 30.0;              // exact 30 Hz step interval
static const uint32_t DT_30_BITS = 0x3d088889u;      // 1.0f / 30.0f
static const float DT_30_THRESH = 1.0f / 32.0f;      // 0.03125f: tolerates ~30 FPS vsync jitter
static const float DT_MAX_HOOK = 0.25f;              // bypass exceptional guest updates (e.g. actor fade-out dt = 1.0f)
static const float DT_MIN = 1e-6f;

typedef struct {
    uint64_t mgr;
    uint64_t bones_begin;
    uint64_t last_ns;
    uint32_t bone_count;
    uint32_t cloth_count;
    uint32_t n_sim_bones;
    uint32_t cap_bones;
    uint16_t last_age;
    uint8_t valid;
    uint8_t busy;
    double acc;
    uint64_t live[CLOTH_MAX_COUNT / 64];   // the cloths that follow the animation, a bit each
    uint32_t *bone_idx;
    float *prev_mats;
    float *curr_mats;
    uint8_t *prev_dyn;
    uint8_t *curr_dyn;
    uint8_t *follows;   // the bone was written by a cloth of live[] this frame
} ClothMgrEntry;

static ClothMgrEntry entries[CLOTH_MAX_MANAGERS];
static int lock_word;
static uint32_t active_count;
static int used;              // entries[used] and up were never taken
static uint64_t swept_ns;     // when the table was last cleared of stale entries
static uint64_t called_ns;    // the last call

// An entry whose manager has not been updated for a second is stale. Time, not calls: a model that appears makes hundreds
// of calls in one frame.
static const uint64_t STALE_NS = 1000000000ull;

static int cloth_step_xcx60_enabled(void) {
#ifdef CLOTH_STEP_TEST
    return cloth_step_test_xcx60_on != 0;
#else
    static int xcx60_set = -2;
    int s = __atomic_load_n(&xcx60_set, __ATOMIC_RELAXED);
    if (s == -2) {
        s = rt_patch_set("xcx60");
        __atomic_store_n(&xcx60_set, s, __ATOMIC_RELAXED);
    }
    return rt_patch_enabled(s);
#endif
}

static void lock(void) {
    while (__atomic_exchange_n(&lock_word, 1, __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(&lock_word, __ATOMIC_RELAXED)) {}
    }
}

static void unlock(void) {
    __atomic_store_n(&lock_word, 0, __ATOMIC_RELEASE);
}

static uint16_t u16(uint64_t a) { uint16_t v; memcpy(&v, (const void *)(uintptr_t)a, 2); return v; }
static uint32_t u32(uint64_t a) { uint32_t v; memcpy(&v, (const void *)(uintptr_t)a, 4); return v; }
static uint64_t u64(uint64_t a) { uint64_t v; memcpy(&v, (const void *)(uintptr_t)a, 8); return v; }
static float f32(uint64_t a) { float v; memcpy(&v, (const void *)(uintptr_t)a, 4); return v; }
static void w32(uint64_t a, uint32_t v) { memcpy((void *)(uintptr_t)a, &v, 4); }
static void w64(uint64_t a, uint64_t v) { memcpy((void *)(uintptr_t)a, &v, 8); }

static void lerp_mat4x4(float out[16], const float a[16], const float b[16], double t) {
    double omt = 1.0 - t;
    for (int i = 0; i < 16; i++) {
        out[i] = (float)(omt * (double)a[i] + t * (double)b[i]);
    }
}

static void mat3_to_quat(double q[4], const double m[9]) {
    // q = {w, x, y, z}, matching quat_to_mat3 below (Shepperd's method).
    double m00 = m[0], m01 = m[1], m02 = m[2];
    double m10 = m[3], m11 = m[4], m12 = m[5];
    double m20 = m[6], m21 = m[7], m22 = m[8];
    double tr = m00 + m11 + m22;
    double w, x, y, z;

    if (tr > 0.0) {
        double s = sqrt(tr + 1.0) * 2.0;
        w = 0.25 * s;
        x = (m21 - m12) / s;
        y = (m02 - m20) / s;
        z = (m10 - m01) / s;
    } else if (m00 > m11 && m00 > m22) {
        double s = sqrt(1.0 + m00 - m11 - m22) * 2.0;
        w = (m21 - m12) / s;
        x = 0.25 * s;
        y = (m01 + m10) / s;
        z = (m02 + m20) / s;
    } else if (m11 > m22) {
        double s = sqrt(1.0 + m11 - m00 - m22) * 2.0;
        w = (m02 - m20) / s;
        x = (m01 + m10) / s;
        y = 0.25 * s;
        z = (m12 + m21) / s;
    } else {
        double s = sqrt(1.0 + m22 - m00 - m11) * 2.0;
        w = (m10 - m01) / s;
        x = (m02 + m20) / s;
        y = (m12 + m21) / s;
        z = 0.25 * s;
    }

    double len = sqrt(w * w + x * x + y * y + z * z);
    if (len > 1e-12) {
        double inv = 1.0 / len;
        q[0] = w * inv;
        q[1] = x * inv;
        q[2] = y * inv;
        q[3] = z * inv;
    } else {
        q[0] = 1.0;
        q[1] = 0.0;
        q[2] = 0.0;
        q[3] = 0.0;
    }
}

static void quat_to_mat3(double m[9], const double q[4]) {
    double w = q[0], x = q[1], y = q[2], z = q[3];
    double xx = x * x, yy = y * y, zz = z * z;
    double xy = x * y, xz = x * z, yz = y * z;
    double wx = w * x, wy = w * y, wz = w * z;

    m[0] = 1.0 - 2.0 * (yy + zz);
    m[1] = 2.0 * (xy - wz);
    m[2] = 2.0 * (xz + wy);
    m[3] = 2.0 * (xy + wz);
    m[4] = 1.0 - 2.0 * (xx + zz);
    m[5] = 2.0 * (yz - wx);
    m[6] = 2.0 * (xz - wy);
    m[7] = 2.0 * (yz + wx);
    m[8] = 1.0 - 2.0 * (xx + yy);
}

static double mat3_det(const double m[9]) {
    return m[0] * (m[4] * m[8] - m[5] * m[7])
         - m[1] * (m[3] * m[8] - m[5] * m[6])
         + m[2] * (m[3] * m[7] - m[4] * m[6]);
}

void cloth_step_interp_mat4x4(float out[16], const float a[16], const float b[16], float alpha) {
    if (alpha <= 0.0f) { memcpy(out, a, 64); return; }
    if (alpha >= 1.0f) { memcpy(out, b, 64); return; }
    double t = (double)alpha;

    double sa[3], sb[3], ra[9], rb[9];
    for (int r = 0; r < 3; r++) {
        double ax = (double)a[r * 4 + 0], ay = (double)a[r * 4 + 1], az = (double)a[r * 4 + 2];
        double bx = (double)b[r * 4 + 0], by = (double)b[r * 4 + 1], bz = (double)b[r * 4 + 2];
        sa[r] = sqrt(ax * ax + ay * ay + az * az);
        sb[r] = sqrt(bx * bx + by * by + bz * bz);
        if (!(sa[r] >= 1e-6 && sb[r] >= 1e-6 && isfinite(sa[r]) && isfinite(sb[r]))) {
            lerp_mat4x4(out, a, b, t);
            return;
        }
        double inva = 1.0 / sa[r], invb = 1.0 / sb[r];
        ra[r * 3 + 0] = ax * inva; ra[r * 3 + 1] = ay * inva; ra[r * 3 + 2] = az * inva;
        rb[r * 3 + 0] = bx * invb; rb[r * 3 + 1] = by * invb; rb[r * 3 + 2] = bz * invb;
    }

    double deta = mat3_det(ra);
    double detb = mat3_det(rb);
    int flip_r0 = 0;
    if (deta < 0.0 && detb < 0.0 && isfinite(deta) && isfinite(detb)) {
        // Both matrices share negative handedness (reflection): factor out a common row-0 sign flip
        // so both lie in SO(3), slerp without collapsing through det == 0, then restore the reflection.
        for (int c = 0; c < 3; c++) {
            ra[c] = -ra[c];
            rb[c] = -rb[c];
        }
        deta = -deta;
        detb = -detb;
        flip_r0 = 1;
    }
    if (!(deta > 0.0 && detb > 0.0 && isfinite(deta) && isfinite(detb))) {
        lerp_mat4x4(out, a, b, t);
        return;
    }

    double qa[4], qb[4];
    mat3_to_quat(qa, ra);
    mat3_to_quat(qb, rb);

    double dot = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3];
    if (dot < 0.0) {
        qb[0] = -qb[0]; qb[1] = -qb[1]; qb[2] = -qb[2]; qb[3] = -qb[3];
        dot = -dot;
    }
    if (dot > 1.0) dot = 1.0;

    double q[4];
    if (dot > 0.9995) {
        double omt = 1.0 - t;
        for (int i = 0; i < 4; i++) q[i] = omt * qa[i] + t * qb[i];
        double len = sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        if (len > 1e-12) {
            double inv = 1.0 / len;
            for (int i = 0; i < 4; i++) q[i] *= inv;
        } else {
            memcpy(q, qa, sizeof(q));
        }
    } else {
        double theta = acos(dot);
        double sin_theta = sin(theta);
        if (sin_theta > 1e-6) {
            double wa = sin((1.0 - t) * theta) / sin_theta;
            double wb = sin(t * theta) / sin_theta;
            for (int i = 0; i < 4; i++) q[i] = wa * qa[i] + wb * qb[i];
        } else {
            memcpy(q, qa, sizeof(q));
        }
    }

    double rot[9];
    quat_to_mat3(rot, q);
    if (flip_r0) {
        rot[0] = -rot[0];
        rot[1] = -rot[1];
        rot[2] = -rot[2];
    }
    double omt = 1.0 - t;
    for (int r = 0; r < 3; r++) {
        double s = omt * sa[r] + t * sb[r];
        out[r * 4 + 0] = (float)(rot[r * 3 + 0] * s);
        out[r * 4 + 1] = (float)(rot[r * 3 + 1] * s);
        out[r * 4 + 2] = (float)(rot[r * 3 + 2] * s);
        out[r * 4 + 3] = 0.0f;
    }
    out[12] = (float)(omt * (double)a[12] + t * (double)b[12]);
    out[13] = (float)(omt * (double)a[13] + t * (double)b[13]);
    out[14] = (float)(omt * (double)a[14] + t * (double)b[14]);
    out[15] = 1.0f;
}

static void free_entry_buffers(ClothMgrEntry *e) {
    free(e->bone_idx);
    free(e->prev_mats);
    free(e->curr_mats);
    free(e->prev_dyn);
    free(e->curr_dyn);
    free(e->follows);
    e->bone_idx = NULL;
    e->prev_mats = NULL;
    e->curr_mats = NULL;
    e->prev_dyn = NULL;
    e->curr_dyn = NULL;
    e->follows = NULL;
    e->cap_bones = 0;
    e->n_sim_bones = 0;
}

static int ensure_entry_capacity(ClothMgrEntry *e, uint32_t need) {
    if (need <= e->cap_bones) return 1;
    uint32_t *idx = (uint32_t *)malloc((size_t)need * sizeof(uint32_t));
    float *pm = (float *)malloc((size_t)need * 16 * sizeof(float));
    float *cm = (float *)malloc((size_t)need * 16 * sizeof(float));
    uint8_t *pd = (uint8_t *)malloc((size_t)need * sizeof(uint8_t));
    uint8_t *cd = (uint8_t *)malloc((size_t)need * sizeof(uint8_t));
    uint8_t *fo = (uint8_t *)malloc((size_t)need * sizeof(uint8_t));
    if (!idx || !pm || !cm || !pd || !cd || !fo) {
        free(idx);
        free(pm);
        free(cm);
        free(pd);
        free(cd);
        free(fo);
        return 0;
    }
    free_entry_buffers(e);
    e->bone_idx = idx;
    e->prev_mats = pm;
    e->curr_mats = cm;
    e->prev_dyn = pd;
    e->curr_dyn = cd;
    e->follows = fo;
    e->cap_bones = need;
    return 1;
}

static void invalidate_locked(ClothMgrEntry *e) {
    if (e->valid) {
        e->valid = 0;
        e->acc = 0.0;
        e->n_sim_bones = 0;
        if (active_count > 0) {
            __atomic_store_n(&active_count, active_count - 1, __ATOMIC_RELAXED);
        }
    }
}

static void invalidate_mgr(uint64_t mgr) {
    if (__atomic_load_n(&active_count, __ATOMIC_RELAXED) == 0) return;
    lock();
    for (int i = 0; i < used; i++) {
        if (entries[i].mgr == mgr && entries[i].valid && !entries[i].busy) {
            invalidate_locked(&entries[i]);
            break;
        }
    }
    unlock();
}

static ClothMgrEntry *acquire_entry(uint64_t mgr, int allow_alloc) {
    uint64_t now = NOW_NS();
    ClothMgrEntry *hit = NULL;
    ClothMgrEntry *empty = NULL;
    ClothMgrEntry *victim = NULL;

    lock();
    if (now > called_ns + STALE_NS / 4) swept_ns = now;   // after a break every entry is old: wait for the next second
    called_ns = now;
    int do_sweep = now > swept_ns + STALE_NS;
    if (do_sweep) swept_ns = now;
    for (int i = 0; i < used; i++) {
        ClothMgrEntry *e = &entries[i];
        if (e->mgr == mgr) {
            hit = e;
            if (!do_sweep) break;
            continue;
        }
        if (!e->busy) {
            if (do_sweep && e->valid && now > e->last_ns + STALE_NS) {
                invalidate_locked(e);
            }
            if (!e->valid && !empty) {
                empty = e;
            } else if (e->valid && (!victim || e->last_ns < victim->last_ns)) {
                victim = e;
            }
        }
    }

    if (hit) {
        if (hit->busy || (!hit->valid && !allow_alloc)) {
            unlock();
            return NULL;
        }
        hit->busy = 1;
        hit->last_ns = now;
        unlock();
        return hit;
    }

    if (!allow_alloc) {
        unlock();
        return NULL;
    }

    ClothMgrEntry *slot = empty;
    if (!slot && used < CLOTH_MAX_MANAGERS) slot = &entries[used++];
    if (!slot) {
        if (!victim || now <= victim->last_ns + STALE_NS) {
            unlock();
            return NULL;
        }
        slot = victim;
    }

    if (slot->valid) {
        invalidate_locked(slot);
    }
    slot->mgr = mgr;
    slot->bones_begin = 0;
    slot->bone_count = 0;
    slot->cloth_count = 0;
    slot->n_sim_bones = 0;
    slot->last_age = 0;
    slot->acc = 0.0;
    slot->busy = 1;
    slot->last_ns = now;
    unlock();
    return slot;
}

static void release_entry(ClothMgrEntry *e, int make_valid, int force_invalidate) {
    lock();
    if (force_invalidate) {
        invalidate_locked(e);
    } else if (make_valid && !e->valid) {
        e->valid = 1;
        __atomic_store_n(&active_count, active_count + 1, __ATOMIC_RELAXED);
    }
    e->busy = 0;
    unlock();
}

#ifdef CLOTH_STEP_TEST
void cloth_step_reset_all(void) {
    for (int i = 0; i < CLOTH_MAX_MANAGERS; i++) free_entry_buffers(&entries[i]);
    memset(entries, 0, sizeof entries);
    active_count = 0;
    used = 0;
    swept_ns = 0;
    called_ns = 0;
}
#endif

static int root_mtx_changed(uint64_t mgr, uint64_t root_mtx) {
    for (int i = 0; i < 16; i++) {
        float a = f32(root_mtx + (uint64_t)i * 4);
        float b = f32(mgr + MGR_ROOT_MTX + (uint64_t)i * 4);
        float diff = fabsf(a - b);
        if (!(diff <= 1e-6f)) return 1;
    }
    return 0;
}

static void snapshot_bone(uint64_t bone, float dst_mat[16], uint8_t *dst_dyn) {
    uint64_t ptr = u64(bone + BONE_LOCAL_PTR);
    if (ptr == bone + BONE_DYN_MTX) {
        *dst_dyn = 1;
    } else {
        ptr = bone;
        *dst_dyn = 0;
    }
    memcpy(dst_mat, (const void *)(uintptr_t)ptr, 64);
}

static void mark_non_cloth_descendants_dirty(uint64_t child, int depth, int *visited) {
    while (child != 0 && depth < CLOTH_MAX_TREE_DEPTH && *visited < CLOTH_MAX_TREE_NODES) {
        (*visited)++;
        uint32_t flags = u32(child + BONE_FLAGS);
        if ((flags & BONE_FLAG_CLOTH) == 0) {
            w32(child + BONE_FLAGS, flags | BONE_FLAG_DIRTY);
            uint64_t sub = u64(child + BONE_FIRST_CHILD);
            if (sub != 0) {
                mark_non_cloth_descendants_dirty(sub, depth + 1, visited);
            }
        }
        child = u64(child + BONE_NEXT_SIBLING);
    }
}

// Solver and writeback, as in main+0x26df40's own loop, for the cloths whose bit in live is which.
static void run_clothes(Cpu *c, uint64_t clothes, uint32_t count, uint64_t root_mtx, uint32_t dt_bits, const uint64_t *live,
                        unsigned which, rt_cloth_guest_fn fn_sim, rt_cloth_guest_fn fn_writeback) {
    for (uint32_t i = 0; i < count; i++) {
        uint64_t cloth = u64(clothes + (uint64_t)i * 8);
        if (!cloth || (live[i / 64] >> (i % 64) & 1) != which) continue;
        c->x[0] = cloth;
        c->x[1] = root_mtx;
        c->v[0] = (__uint128_t)dt_bits;
        fn_sim(c);
        c->x[0] = cloth;
        c->v[0] = (__uint128_t)dt_bits;
        fn_writeback(c);
    }
}

int rt_cloth_step(Cpu *c, rt_cloth_guest_fn fn_dba0, rt_cloth_guest_fn fn_sim, rt_cloth_guest_fn fn_writeback) {
    if (!cloth_step_xcx60_enabled()) {
        if (__atomic_load_n(&active_count, __ATOMIC_RELAXED) > 0 && c->x[0]) {
            invalidate_mgr(c->x[0]);
        }
        return 0;
    }

    uint64_t mgr = c->x[0];
    uint64_t root_mtx = c->x[1];
    uint32_t dt_bits = (uint32_t)c->v[0];
    float dt;
    memcpy(&dt, &dt_bits, 4);

    if (!mgr || !root_mtx) return 0;
    uint32_t cloth_count = u32(mgr + MGR_CLOTH_COUNT);
    if (cloth_count == 0 || cloth_count > CLOTH_MAX_COUNT) return 0;

    if (!(dt > DT_MIN)) {
        if (__atomic_load_n(&active_count, __ATOMIC_RELAXED) > 0 && root_mtx_changed(mgr, root_mtx)) {
            invalidate_mgr(mgr);
        }
        return 0;
    }
    if (!(dt <= DT_MAX_HOOK)) {
        invalidate_mgr(mgr);
        return 0;
    }

    int is_slow = (dt >= DT_30_THRESH);
    if (is_slow && __atomic_load_n(&active_count, __ATOMIC_RELAXED) == 0) {
        return 0;
    }

    uint64_t skel_wrap = u64(mgr + MGR_SKEL_WRAP);
    uint64_t clothes = u64(mgr + MGR_CLOTHES);
    if (!skel_wrap || !clothes) {
        if (is_slow) invalidate_mgr(mgr);
        return 0;
    }

    uint64_t bones_begin = u64(skel_wrap + SKEL_BONES_BEGIN);
    uint64_t bones_end = u64(skel_wrap + SKEL_BONES_END);
    if (!bones_begin || bones_end <= bones_begin) {
        if (is_slow) invalidate_mgr(mgr);
        return 0;
    }
    uint64_t span = bones_end - bones_begin;
    if (span % BONE_STRIDE != 0) {
        if (is_slow) invalidate_mgr(mgr);
        return 0;
    }
    uint64_t bone_count64 = span / BONE_STRIDE;
    if (bone_count64 == 0 || bone_count64 > CLOTH_MAX_BONES) {
        if (is_slow) invalidate_mgr(mgr);
        return 0;
    }
    uint32_t bone_count = (uint32_t)bone_count64;

    uint16_t age = u16(mgr + MGR_AGE);
    uint16_t warmup = u16(mgr + MGR_WARMUP);
    if (warmup != 0 || age < 2) {
        invalidate_mgr(mgr);
        return 0;
    }

    uint64_t live[CLOTH_MAX_COUNT / 64] = {0};
    uint32_t live_count = 0;
    for (uint32_t i = 0; i < cloth_count; i++) {
        uint64_t cloth = u64(clothes + (uint64_t)i * 8);
        if (!cloth || u32(cloth + CLOTH_RESET_FLAG) != 0) {
            invalidate_mgr(mgr);
            return 0;
        }
        if (u32(cloth + CLOTH_ENABLED) == 0 || u32(cloth + CLOTH_BYPASS_FLAG) != 0) {
            live[i / 64] |= 1ull << (i % 64);
            live_count++;
        }
    }
    if (live_count == cloth_count) {   // nothing to simulate
        invalidate_mgr(mgr);
        return 0;
    }

    ClothMgrEntry *e = acquire_entry(mgr, !is_slow);
    if (!e) return 0;

    int need_init = (!e->valid || e->bones_begin != bones_begin || e->bone_count != bone_count
                     || e->cloth_count != cloth_count || age < e->last_age);
    if (!need_init) {
        for (uint32_t k = 0; k < e->n_sim_bones; k++) {
            uint64_t bone = bones_begin + (uint64_t)e->bone_idx[k] * BONE_STRIDE;
            if ((u32(bone + BONE_FLAGS) & BONE_FLAG_CLOTH) == 0) {
                need_init = 1;
                break;
            }
        }
    }

    if (need_init) {
        if (is_slow) {
            release_entry(e, 0, 1);
            return 0;
        }
        uint32_t count = 0;
        for (uint32_t i = 0; i < bone_count; i++) {
            uint64_t bone = bones_begin + (uint64_t)i * BONE_STRIDE;
            if ((u32(bone + BONE_FLAGS) & BONE_FLAG_CLOTH) != 0) count++;
        }
        if (count == 0 || !ensure_entry_capacity(e, count)) {
            release_entry(e, 0, 1);
            return 0;
        }
        uint32_t k = 0;
        for (uint32_t i = 0; i < bone_count; i++) {
            uint64_t bone = bones_begin + (uint64_t)i * BONE_STRIDE;
            if ((u32(bone + BONE_FLAGS) & BONE_FLAG_CLOTH) == 0) continue;
            e->bone_idx[k] = i;
            snapshot_bone(bone, &e->curr_mats[(size_t)k * 16], &e->curr_dyn[k]);
            memcpy(&e->prev_mats[(size_t)k * 16], &e->curr_mats[(size_t)k * 16], 64);
            e->prev_dyn[k] = e->curr_dyn[k];
            k++;
        }
        e->bones_begin = bones_begin;
        e->bone_count = bone_count;
        e->cloth_count = cloth_count;
        e->n_sim_bones = count;
        memset(e->follows, 0, count);
        e->acc = 0.0;
    } else if (memcmp(e->live, live, sizeof live) != 0) {
        // A cloth went on or off: the bones that followed the animation blend on from the pose shown last. The other
        // bones and the clock go on as they were.
        for (uint32_t k = 0; k < e->n_sim_bones; k++) {
            if (!e->follows[k]) continue;
            uint64_t bone = bones_begin + (uint64_t)e->bone_idx[k] * BONE_STRIDE;
            snapshot_bone(bone, &e->curr_mats[(size_t)k * 16], &e->curr_dyn[k]);
            memcpy(&e->prev_mats[(size_t)k * 16], &e->curr_mats[(size_t)k * 16], 64);
            e->prev_dyn[k] = e->curr_dyn[k];
        }
    }
    memcpy(e->live, live, sizeof live);
    e->last_age = age;

    uint64_t saved_x30 = c->x[30];

    // Sync live parent bones to the current render frame and reset simulated cloth bones to bind pose.
    c->x[0] = mgr;
    c->x[1] = root_mtx;
    fn_dba0(c);

    memset(e->follows, 0, e->n_sim_bones);
    if (live_count) {
        run_clothes(c, clothes, cloth_count, root_mtx, dt_bits, live, 1, fn_sim, fn_writeback);
        for (uint32_t k = 0; k < e->n_sim_bones; k++) {
            uint64_t bone = bones_begin + (uint64_t)e->bone_idx[k] * BONE_STRIDE;
            e->follows[k] = u64(bone + BONE_LOCAL_PTR) == bone + BONE_DYN_MTX;
        }
    }

    e->acc += (double)dt;
    double max_acc = (double)CLOTH_MAX_STEPS_PER_FRAME * DT_30;
    if (e->acc > max_acc) e->acc = max_acc;

    int steps = 0;
    while (steps < CLOTH_MAX_STEPS_PER_FRAME && e->acc >= DT_30) {
        if (steps > 0) {
            for (uint32_t k = 0; k < e->n_sim_bones; k++) {
                if (e->follows[k]) continue;
                uint64_t bone = bones_begin + (uint64_t)e->bone_idx[k] * BONE_STRIDE;
                w64(bone + BONE_LOCAL_PTR, bone);
                w32(bone + BONE_FLAGS, u32(bone + BONE_FLAGS) | BONE_FLAG_DIRTY);
            }
        }
        memcpy(e->prev_mats, e->curr_mats, (size_t)e->n_sim_bones * 16 * sizeof(float));
        memcpy(e->prev_dyn, e->curr_dyn, (size_t)e->n_sim_bones * sizeof(uint8_t));

        run_clothes(c, clothes, cloth_count, root_mtx, DT_30_BITS, live, 0, fn_sim, fn_writeback);

        for (uint32_t k = 0; k < e->n_sim_bones; k++) {
            uint64_t bone = bones_begin + (uint64_t)e->bone_idx[k] * BONE_STRIDE;
            snapshot_bone(bone, &e->curr_mats[(size_t)k * 16], &e->curr_dyn[k]);
        }
        e->acc -= DT_30;
        steps++;
    }

    float alpha = (float)(e->acc / DT_30);
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;

    int any_dyn = 0;
    for (uint32_t k = 0; k < e->n_sim_bones; k++) {
        uint64_t bone = bones_begin + (uint64_t)e->bone_idx[k] * BONE_STRIDE;
        w32(bone + BONE_FLAGS, u32(bone + BONE_FLAGS) | BONE_FLAG_DIRTY);
        if (e->follows[k]) { any_dyn = 1; continue; }
        if (!e->prev_dyn[k] && !e->curr_dyn[k]) continue;
        any_dyn = 1;
        float mat[16];
        cloth_step_interp_mat4x4(mat, &e->prev_mats[(size_t)k * 16], &e->curr_mats[(size_t)k * 16], alpha);
        memcpy((void *)(uintptr_t)(bone + BONE_DYN_MTX), mat, 64);
        w64(bone + BONE_LOCAL_PTR, bone + BONE_DYN_MTX);
    }
    if (any_dyn) {
        int visited = 0;
        for (uint32_t k = 0; k < e->n_sim_bones; k++) {
            uint64_t bone = bones_begin + (uint64_t)e->bone_idx[k] * BONE_STRIDE;
            uint64_t child = u64(bone + BONE_FIRST_CHILD);
            if (child != 0) {
                mark_non_cloth_descendants_dirty(child, 1, &visited);
            }
        }
    }

    c->x[30] = saved_x30;
    release_entry(e, 1, 0);
    return 1;
}
