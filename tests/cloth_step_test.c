// Unit tests for fixed-30 Hz cloth stepping and local bone matrix interpolation (runtime/cloth_step.c).
// Compile and run standalone:
//   clang -O2 -Wall -Wextra -Werror -DCLOTH_STEP_TEST -Iruntime tests/cloth_step_test.c runtime/cloth_step.c -lm -o /tmp/xcx-cloth-step-test
#include "cloth_step.h"
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum {
    BONE_STRIDE = 0x330,
    BONE_LOCAL_PTR = 0x40,
    BONE_DYN_MTX = 0x50,
    BONE_FIRST_CHILD = 0x1a0,
    BONE_NEXT_SIBLING = 0x1a8,
    BONE_FLAGS = 0x2f8,
    BONE_FLAG_DIRTY = 0x1u,
    BONE_FLAG_CLOTH = 0x2u,

    MGR_SKEL_WRAP = 0x30,
    MGR_CLOTHES = 0x68,
    MGR_CLOTH_COUNT = 0x70,
    MGR_ROOT_MTX = 0x90,
    MGR_AGE = 0xfc,
    MGR_WARMUP = 0xfe,

    SKEL_BONES_BEGIN = 0x98,
    SKEL_BONES_END = 0xa0,

    CLOTH_ENABLED = 0x80,
    CLOTH_BYPASS_FLAG = 0x84,
    CLOTH_RESET_FLAG = 0x8c,

    DT_30_BITS = 0x3d088889u,
};

static const double PI = 3.14159265358979323846;

static uint32_t f2u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static void st32(uint8_t *p, uint32_t off, uint32_t v) { memcpy(p + off, &v, 4); }
static void st16(uint8_t *p, uint32_t off, uint16_t v) { memcpy(p + off, &v, 2); }
static void st64(uint8_t *p, uint32_t off, uint64_t v) { memcpy(p + off, &v, 8); }
static uint32_t ld32(const uint8_t *p, uint32_t off) { uint32_t v; memcpy(&v, p + off, 4); return v; }
static uint64_t ld64(const uint8_t *p, uint32_t off) { uint64_t v; memcpy(&v, p + off, 8); return v; }

static void mat_identity(float m[16]) {
    memset(m, 0, 64);
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

static void mat_from_axis_angle(float m[16], double ax, double ay, double az, double rad) {
    double len = sqrt(ax * ax + ay * ay + az * az);
    ax /= len; ay /= len; az /= len;
    double s = sin(rad), c = cos(rad), t = 1.0 - c;
    mat_identity(m);
    m[0] = (float)(t * ax * ax + c);
    m[1] = (float)(t * ax * ay - s * az);
    m[2] = (float)(t * ax * az + s * ay);
    m[4] = (float)(t * ax * ay + s * az);
    m[5] = (float)(t * ay * ay + c);
    m[6] = (float)(t * ay * az - s * ax);
    m[8] = (float)(t * ax * az - s * ay);
    m[9] = (float)(t * ay * az + s * ax);
    m[10] = (float)(t * az * az + c);
}

static void mat_set_scale(float m[16], float sx, float sy, float sz) {
    for (int i = 0; i < 3; i++) {
        m[0 + i] *= sx;
        m[4 + i] *= sy;
        m[8 + i] *= sz;
    }
}

static float mat_det3(const float m[16]) {
    return m[0] * (m[5] * m[10] - m[6] * m[9])
         - m[1] * (m[4] * m[10] - m[6] * m[8])
         + m[2] * (m[4] * m[9] - m[5] * m[8]);
}

static float mat_row_len(const float m[16], int r) {
    float x = m[r * 4 + 0], y = m[r * 4 + 1], z = m[r * 4 + 2];
    return sqrtf(x * x + y * y + z * z);
}

static float mat_angle_z(const float m[16]) {
    return atan2f(m[4], m[0]);
}

static int approx(float a, float b, float eps) {
    return fabsf(a - b) <= eps;
}

static void assert_orthonormal(const float m[16], float eps) {
    for (int r = 0; r < 3; r++) {
        assert(approx(mat_row_len(m, r), 1.0f, eps));
        assert(m[r * 4 + 3] == 0.0f);
    }
    for (int i = 0; i < 3; i++) {
        for (int j = i + 1; j < 3; j++) {
            float dot = m[i * 4 + 0] * m[j * 4 + 0]
                      + m[i * 4 + 1] * m[j * 4 + 1]
                      + m[i * 4 + 2] * m[j * 4 + 2];
            assert(approx(dot, 0.0f, eps));
        }
    }
    assert(approx(mat_det3(m), 1.0f, eps));
    assert(m[15] == 1.0f);
}

static void test_interp_exact_endpoints(void) {
    float a[16], b[16], out[16];
    mat_from_axis_angle(a, 0, 0, 1, 0.3);
    a[12] = 1.0f; a[13] = -2.0f; a[14] = 3.0f;
    mat_from_axis_angle(b, 1, 0.5, -0.25, 1.8);
    b[12] = -4.0f; b[13] = 5.0f; b[14] = 6.0f;

    cloth_step_interp_mat4x4(out, a, b, 0.0f);
    assert(memcmp(out, a, 64) == 0);
    cloth_step_interp_mat4x4(out, a, b, -0.5f);
    assert(memcmp(out, a, 64) == 0);
    cloth_step_interp_mat4x4(out, a, b, 1.0f);
    assert(memcmp(out, b, 64) == 0);
    cloth_step_interp_mat4x4(out, a, b, 1.5f);
    assert(memcmp(out, b, 64) == 0);
}

static void test_interp_rotations(void) {
    const double axes[4][3] = {
        {1, 0, 0},
        {0, 1, 0},
        {0, 0, 1},
        {1, -2, 3},
    };
    const double angles[3] = {PI / 2.0, 179.0 * PI / 180.0, PI};

    float id[16], b[16], mid[16], expected[16];
    mat_identity(id);

    for (int ai = 0; ai < 4; ai++) {
        for (int gi = 0; gi < 3; gi++) {
            mat_from_axis_angle(b, axes[ai][0], axes[ai][1], axes[ai][2], angles[gi]);
            cloth_step_interp_mat4x4(mid, id, b, 0.5f);
            assert_orthonormal(mid, 1e-5f);

            // For 180 deg, either +half or -half axis gives a valid shortest-arc midpoint.
            double dot_id = 0.5 * (mid[0] + mid[5] + mid[10] - 1.0);
            if (dot_id > 1.0) dot_id = 1.0;
            if (dot_id < -1.0) dot_id = -1.0;
            float mid_angle = (float)acos(dot_id);
            assert(approx(mid_angle, (float)(angles[gi] * 0.5), 1e-4f));

            if (gi < 2) {
                mat_from_axis_angle(expected, axes[ai][0], axes[ai][1], axes[ai][2], angles[gi] * 0.5);
                for (int k = 0; k < 16; k++) {
                    assert(approx(mid[k], expected[k], 1e-4f));
                }
            }
        }
    }
}

static void test_interp_scale_translation_and_hemisphere(void) {
    float a[16], b[16], out[16], exp_rot[16];
    mat_from_axis_angle(a, 0, 0, 1, 0.2);
    mat_set_scale(a, 1.0f, 2.0f, 3.0f);
    a[12] = 1.0f; a[13] = 2.0f; a[14] = 3.0f;

    mat_from_axis_angle(b, 0, 0, 1, 1.0);
    mat_set_scale(b, 3.0f, 4.0f, 1.0f);
    b[12] = 5.0f; b[13] = -2.0f; b[14] = 7.0f;

    cloth_step_interp_mat4x4(out, a, b, 0.25f);
    assert(approx(mat_row_len(out, 0), 1.5f, 1e-5f));
    assert(approx(mat_row_len(out, 1), 2.5f, 1e-5f));
    assert(approx(mat_row_len(out, 2), 2.5f, 1e-5f));
    assert(approx(out[12], 2.0f, 1e-5f));
    assert(approx(out[13], 1.0f, 1e-5f));
    assert(approx(out[14], 4.0f, 1e-5f));
    assert(out[15] == 1.0f);

    mat_from_axis_angle(exp_rot, 0, 0, 1, 0.4);
    assert(approx(out[0] / 1.5f, exp_rot[0], 1e-5f));
    assert(approx(out[1] / 1.5f, exp_rot[1], 1e-5f));
    assert(approx(out[4] / 2.5f, exp_rot[4], 1e-5f));
    assert(approx(out[5] / 2.5f, exp_rot[5], 1e-5f));

    // Crossing +/-180 deg takes shortest arc (e.g. +170 deg -> -170 deg crosses 180 deg, not 0 deg).
    mat_from_axis_angle(a, 0, 0, 1, 170.0 * PI / 180.0);
    mat_from_axis_angle(b, 0, 0, 1, -170.0 * PI / 180.0);
    cloth_step_interp_mat4x4(out, a, b, 0.5f);
    assert_orthonormal(out, 1e-5f);
    assert(approx(out[0], -1.0f, 1e-4f));
    assert(approx(out[5], -1.0f, 1e-4f));
}

static void test_interp_degenerate_fallback(void) {
    float a[16], b[16], out[16];
    mat_identity(a);
    mat_identity(b);
    b[0] = 0.0f;  // zero scale row
    cloth_step_interp_mat4x4(out, a, b, 0.5f);
    for (int i = 0; i < 16; i++) assert(isfinite(out[i]));
    assert(approx(out[0], 0.5f, 1e-6f));

    mat_identity(b);
    b[0] = -1.0f;  // opposite-handedness reflection
    cloth_step_interp_mat4x4(out, a, b, 0.5f);
    for (int i = 0; i < 16; i++) assert(isfinite(out[i]));
    assert(approx(out[0], 0.0f, 1e-6f));

    // Shared reflection handedness: diag(-1, 1, 1) -> diag(1, -1, 1) must stay nonsingular (det == -1) at alpha=0.5.
    mat_identity(a);
    mat_identity(b);
    a[0] = -1.0f;
    b[5] = -1.0f;
    cloth_step_interp_mat4x4(out, a, b, 0.5f);
    for (int i = 0; i < 16; i++) assert(isfinite(out[i]));
    float det = out[0] * (out[5] * out[10] - out[6] * out[9])
              - out[1] * (out[4] * out[10] - out[6] * out[8])
              + out[2] * (out[4] * out[9] - out[5] * out[8]);
    assert(approx(det, -1.0f, 1e-4f));
    for (int r = 0; r < 3; r++) {
        float len = sqrtf(out[r * 4] * out[r * 4] + out[r * 4 + 1] * out[r * 4 + 1] + out[r * 4 + 2] * out[r * 4 + 2]);
        assert(approx(len, 1.0f, 1e-4f));
    }
}

// ---- Mock guest world for rt_cloth_step ----
// Hierarchy:
//   bones[0]: parent (non-cloth)
//   bones[1]: cloth bone A (flag bit 1) -> child bones[2]
//   bones[2]: cloth bone B (flag bit 1) -> child bones[3]
//   bones[3]: non-cloth descendant child -> child bones[5]
//   bones[4]: optional LOD-culled cloth bone C (flag bit 1), no dynamic pose written
//   bones[5]: non-cloth descendant grandchild (must be marked dirty too)
typedef struct {
    uint8_t mgr[0x120];
    uint8_t skel[0xb0];
    uint8_t cloth[0x100];
    uint64_t cloth_ptrs[70];
    float root_mtx[16];
    uint8_t bones[6 * BONE_STRIDE];
} MockWorld;

static MockWorld world;
static int dba0_calls, sim_calls, wb_calls;
static int saw_bind_on_step2;
static int lod_cull_bone4;
static float target_angle;
static float angle_step;
static uint32_t last_sim_dt_bits, last_wb_dt_bits;

static uint8_t *bone_ptr(int idx) {
    return world.bones + (size_t)idx * BONE_STRIDE;
}

static void init_world(int n_bones) {
    memset(&world, 0, sizeof(world));
    mat_identity(world.root_mtx);
    memcpy(world.mgr + MGR_ROOT_MTX, world.root_mtx, 64);
    world.cloth_ptrs[0] = (uint64_t)(uintptr_t)world.cloth;
    st64(world.mgr, MGR_SKEL_WRAP, (uint64_t)(uintptr_t)world.skel);
    st64(world.mgr, MGR_CLOTHES, (uint64_t)(uintptr_t)world.cloth_ptrs);
    st32(world.mgr, MGR_CLOTH_COUNT, 1);
    st32(world.cloth, CLOTH_ENABLED, 1);
    st16(world.mgr, MGR_AGE, 10);
    st16(world.mgr, MGR_WARMUP, 0);

    st64(world.skel, SKEL_BONES_BEGIN, (uint64_t)(uintptr_t)world.bones);
    st64(world.skel, SKEL_BONES_END, (uint64_t)(uintptr_t)(world.bones + (size_t)n_bones * BONE_STRIDE));

    for (int i = 0; i < n_bones; i++) {
        uint8_t *b = bone_ptr(i);
        float id[16];
        mat_identity(id);
        memcpy(b, id, 64);
        memcpy(b + BONE_DYN_MTX, id, 64);
        st64(b, BONE_LOCAL_PTR, (uint64_t)(uintptr_t)b);
        st32(b, BONE_FLAGS, (i == 1 || i == 2 || i == 4) ? BONE_FLAG_CLOTH : 0u);
    }
    st64(bone_ptr(0), BONE_FIRST_CHILD, (uint64_t)(uintptr_t)bone_ptr(1));
    st64(bone_ptr(1), BONE_FIRST_CHILD, (uint64_t)(uintptr_t)bone_ptr(2));
    st64(bone_ptr(2), BONE_FIRST_CHILD, (uint64_t)(uintptr_t)bone_ptr(3));
    if (n_bones >= 6) {
        st64(bone_ptr(3), BONE_FIRST_CHILD, (uint64_t)(uintptr_t)bone_ptr(5));
    }

    dba0_calls = sim_calls = wb_calls = 0;
    saw_bind_on_step2 = 0;
    lod_cull_bone4 = 0;
    target_angle = 0.0f;
    angle_step = 0.4f;
    last_sim_dt_bits = last_wb_dt_bits = 0;
    cloth_step_reset_all();
}

static void mock_dba0(Cpu *c) {
    assert(c->x[0] == (uint64_t)(uintptr_t)world.mgr);
    assert(c->x[1] == (uint64_t)(uintptr_t)world.root_mtx);
    dba0_calls++;
    // Sync non-cloth root, reset simulated cloth bones to bind pose + dirty.
    for (int i = 0; i < 5; i++) {
        uint8_t *b = bone_ptr(i);
        if (ld32(b, BONE_FLAGS) & BONE_FLAG_CLOTH) {
            st64(b, BONE_LOCAL_PTR, (uint64_t)(uintptr_t)b);
            st32(b, BONE_FLAGS, ld32(b, BONE_FLAGS) | BONE_FLAG_DIRTY);
        }
    }
}

static void mock_sim(Cpu *c) {
    assert(c->x[0] == (uint64_t)(uintptr_t)world.cloth);
    assert(c->x[1] == (uint64_t)(uintptr_t)world.root_mtx);
    last_sim_dt_bits = (uint32_t)c->v[0];
    sim_calls++;
    if (sim_calls == 2) {
        uint8_t *b1 = bone_ptr(1);
        uint8_t *b2 = bone_ptr(2);
        saw_bind_on_step2 = (ld64(b1, BONE_LOCAL_PTR) == (uint64_t)(uintptr_t)b1)
                         && (ld64(b2, BONE_LOCAL_PTR) == (uint64_t)(uintptr_t)b2);
    }
    target_angle += angle_step;
}

static void mock_writeback(Cpu *c) {
    assert(c->x[0] == (uint64_t)(uintptr_t)world.cloth);
    last_wb_dt_bits = (uint32_t)c->v[0];
    wb_calls++;
    float m[16];
    mat_from_axis_angle(m, 0, 0, 1, target_angle);
    for (int idx = 1; idx <= 2; idx++) {
        uint8_t *b = bone_ptr(idx);
        memcpy(b + BONE_DYN_MTX, m, 64);
        st64(b, BONE_LOCAL_PTR, (uint64_t)(uintptr_t)(b + BONE_DYN_MTX));
        // Mirror main+0x26c740 -> main+0x26c648 clearing dirty bit after caching.
        st32(b, BONE_FLAGS, ld32(b, BONE_FLAGS) & ~BONE_FLAG_DIRTY);
    }
    // Clear dirty bits on bones 3 & 5 before stepping to prove the hook marks both again.
    st32(bone_ptr(3), BONE_FLAGS, ld32(bone_ptr(3), BONE_FLAGS) & ~BONE_FLAG_DIRTY);
    st32(bone_ptr(5), BONE_FLAGS, ld32(bone_ptr(5), BONE_FLAGS) & ~BONE_FLAG_DIRTY);
    if (!lod_cull_bone4) {
        uint8_t *b4 = bone_ptr(4);
        memcpy(b4 + BONE_DYN_MTX, m, 64);
        st64(b4, BONE_LOCAL_PTR, (uint64_t)(uintptr_t)(b4 + BONE_DYN_MTX));
    }
}

static int call_step(float dt, uint64_t x30) {
    Cpu c;
    memset(&c, 0, sizeof(c));
    c.x[0] = (uint64_t)(uintptr_t)world.mgr;
    c.x[1] = (uint64_t)(uintptr_t)world.root_mtx;
    c.x[30] = x30;
    c.v[0] = (__uint128_t)f2u(dt);
    int r = rt_cloth_step(&c, mock_dba0, mock_sim, mock_writeback);
    assert(c.x[30] == x30);
    return r;
}

static float bone_dyn_angle(int idx) {
    float m[16];
    memcpy(m, bone_ptr(idx) + BONE_DYN_MTX, 64);
    return mat_angle_z(m);
}

static void test_30fps_bypass(void) {
    init_world(4);
    assert(call_step(1.0f / 30.0f, 0x1234ull) == 0);
    assert(dba0_calls == 0 && sim_calls == 0 && wb_calls == 0);
    assert(call_step(1.0f / 31.0f, 0x1234ull) == 0);
    assert(dba0_calls == 0 && sim_calls == 0 && wb_calls == 0);
}

static void test_120fps_cadence_and_interp(void) {
    init_world(6);
    // Prime bone 1 & 2 with initial dynamic pose = 0 rad.
    float init_m[16];
    mat_identity(init_m);
    for (int i = 1; i <= 2; i++) {
        uint8_t *b = bone_ptr(i);
        memcpy(b + BONE_DYN_MTX, init_m, 64);
        st64(b, BONE_LOCAL_PTR, (uint64_t)(uintptr_t)(b + BONE_DYN_MTX));
    }

    // Frames 1..3: no step yet (acc = 1/120, 2/120, 3/120).
    for (int f = 1; f <= 3; f++) {
        st32(bone_ptr(3), BONE_FLAGS, ld32(bone_ptr(3), BONE_FLAGS) & ~BONE_FLAG_DIRTY);
        st32(bone_ptr(5), BONE_FLAGS, ld32(bone_ptr(5), BONE_FLAGS) & ~BONE_FLAG_DIRTY);
        assert(call_step(1.0f / 120.0f, 0xdeadbeefull) == 1);
        assert(dba0_calls == f && sim_calls == 0 && wb_calls == 0);
        assert(approx(bone_dyn_angle(1), 0.0f, 1e-5f));
        assert((ld32(bone_ptr(3), BONE_FLAGS) & BONE_FLAG_DIRTY) != 0);
        assert((ld32(bone_ptr(5), BONE_FLAGS) & BONE_FLAG_DIRTY) != 0);
    }
    // Frame 4: steps once (prev=0.0, curr=0.4, acc~0 -> alpha~0 -> outputs ~0.0).
    assert(call_step(1.0f / 120.0f, 0xdeadbeefull) == 1);
    assert(dba0_calls == 4 && sim_calls == 1 && wb_calls == 1);
    assert(last_sim_dt_bits == DT_30_BITS && last_wb_dt_bits == DT_30_BITS);
    assert(approx(bone_dyn_angle(1), 0.0f, 1e-4f));
    // Verify dirty bit is set on cloth bones and non-cloth descendants (child & grandchild) even on step frame.
    assert((ld32(bone_ptr(1), BONE_FLAGS) & BONE_FLAG_DIRTY) != 0);
    assert((ld32(bone_ptr(2), BONE_FLAGS) & BONE_FLAG_DIRTY) != 0);
    assert((ld32(bone_ptr(3), BONE_FLAGS) & BONE_FLAG_DIRTY) != 0);
    assert((ld32(bone_ptr(5), BONE_FLAGS) & BONE_FLAG_DIRTY) != 0);
    assert(ld64(bone_ptr(1), BONE_LOCAL_PTR) == (uint64_t)(uintptr_t)(bone_ptr(1) + BONE_DYN_MTX));
    assert(ld64(bone_ptr(2), BONE_LOCAL_PTR) == (uint64_t)(uintptr_t)(bone_ptr(2) + BONE_DYN_MTX));

    // Frames 5..7: smooth monotonic interpolation 0.25, 0.50, 0.75 of 0.4 rad.
    const float expected[3] = {0.1f, 0.2f, 0.3f};
    for (int i = 0; i < 3; i++) {
        assert(call_step(1.0f / 120.0f, 0xabcull) == 1);
        assert(sim_calls == 1);
        assert(approx(bone_dyn_angle(1), expected[i], 1e-4f));
        assert(approx(bone_dyn_angle(2), expected[i], 1e-4f));
    }
    // Frame 8: steps again (prev=0.4, curr=0.8, alpha~0 -> outputs ~0.4).
    assert(call_step(1.0f / 120.0f, 0xabcull) == 1);
    assert(sim_calls == 2 && wb_calls == 2);
    assert(approx(bone_dyn_angle(1), 0.4f, 1e-4f));
}

static void test_mixed_30_32_cadence(void) {
    init_world(4);
    // 10 frames alternating 30 ms and 32 ms = 310 ms total -> exactly 9 steps at 33.33 ms, zero lost time.
    for (int f = 0; f < 10; f++) {
        float dt = (f % 2 == 0) ? 0.030f : 0.032f;
        assert(call_step(dt, 0x22ull) == 1);
    }
    assert(sim_calls == 9 && wb_calls == 9);
}

static void test_multistep_catchup_resets_bind(void) {
    init_world(4);
    // 25 ms accumulates without stepping; then 45 ms brings acc to 70 ms -> 2 steps in one frame.
    assert(call_step(0.025f, 0x11ull) == 1);
    assert(sim_calls == 0);
    assert(call_step(0.045f, 0x11ull) == 1);
    assert(sim_calls == 2 && wb_calls == 2 && saw_bind_on_step2 == 1);
}

static void test_slow_transitions_preserve_time_and_pose(void) {
    // Sequence 1: 20 cycles of (30 ms followed by four 1/30 s frames) = 20 * (30 + 133.333) / 33.333 = 98 exact steps.
    init_world(4);
    for (int c = 0; c < 20; c++) {
        assert(call_step(0.030f, 0x33ull) == 1);
        for (int f = 0; f < 4; f++) {
            assert(call_step(1.0f / 30.0f, 0x33ull) == 1);
        }
    }
    assert(sim_calls == 98 && wb_calls == 98);

    // Sequence 2: 20 cycles of (1/120 s followed by four 1/30 s frames) = 20 * 4.25 = 85 exact steps.
    init_world(4);
    for (int c = 0; c < 20; c++) {
        assert(call_step(1.0f / 120.0f, 0x34ull) == 1);
        for (int f = 0; f < 4; f++) {
            assert(call_step(1.0f / 30.0f, 0x34ull) == 1);
        }
    }
    assert(sim_calls == 85 && wb_calls == 85);

    // Pose continuity across 120 -> 30 fps transition: two 120 fps frames (acc = 0.5*DT_30), then four 30 fps frames.
    // With 0.4 rad/step, displayed angle advances smoothly by exactly 0.4 rad/frame: 0.2, 0.6, 1.0, 1.4 (no 2.5x jump).
    init_world(4);
    assert(call_step(1.0f / 120.0f, 0x35ull) == 1);
    assert(call_step(1.0f / 120.0f, 0x35ull) == 1);
    assert(sim_calls == 0);
    const float expected[4] = {0.2f, 0.6f, 1.0f, 1.4f};
    for (int f = 0; f < 4; f++) {
        assert(call_step(1.0f / 30.0f, 0x35ull) == 1);
        assert(sim_calls == f + 1);
        assert(approx(bone_dyn_angle(1), expected[f], 1e-4f));
        assert(approx(bone_dyn_angle(2), expected[f], 1e-4f));
    }
}

static void test_exceptional_dt_bypass(void) {
    init_world(4);
    // Enter active 120 fps state.
    assert(call_step(1.0f / 120.0f, 0x41ull) == 1);
    assert(call_step(1.0f / 120.0f, 0x41ull) == 1);
    assert(sim_calls == 0);

    // Actor fade-out supplies dt = 1.0f: must invalidate and return 0 so native runs with exact 1.0f (not clamped 4x 1/30).
    assert(call_step(1.0f, 0x41ull) == 0);
    assert(sim_calls == 0 && wb_calls == 0);

    // Entry was invalidated, so a subsequent 30 fps call takes the native bypass.
    assert(call_step(1.0f / 30.0f, 0x41ull) == 0);
    assert(sim_calls == 0);
}

static void test_cloth_bypass_flag_0x84(void) {
    init_world(4);
    // Warm up into active 120 fps state (frame 1 = interpolation-only, no step).
    assert(call_step(1.0f / 120.0f, 0x42ull) == 1);
    assert(sim_calls == 0);

    // Transient cloth+0x84 asserted on an interpolation-only frame: must NOT be dropped.
    st32(world.cloth, CLOTH_BYPASS_FLAG, 1);
    assert(call_step(1.0f / 120.0f, 0x42ull) == 0);
    assert(sim_calls == 0);
    st32(world.cloth, CLOTH_BYPASS_FLAG, 0);

    // Entry was invalidated; a fresh 30 fps call stays on the native path.
    assert(call_step(1.0f / 30.0f, 0x42ull) == 0);
}

static void test_xcx60_disabled_bypass(void) {
    init_world(4);
    cloth_step_test_xcx60_on = 0;
    // Half-speed slow-motion at 30 fps supplies dt = 1/60: must bypass when xcx60 is disabled.
    assert(call_step(1.0f / 60.0f, 0x43ull) == 0);
    assert(dba0_calls == 0 && sim_calls == 0 && wb_calls == 0);

    // Enabling xcx60 activates the hook; disabling it invalidates any active entry cleanly.
    cloth_step_test_xcx60_on = 1;
    assert(call_step(1.0f / 120.0f, 0x43ull) == 1);
    cloth_step_test_xcx60_on = 0;
    assert(call_step(1.0f / 120.0f, 0x43ull) == 0);
    cloth_step_test_xcx60_on = 1;
    assert(call_step(1.0f / 30.0f, 0x43ull) == 0);
}

static float ldf32(const uint8_t *p, uint32_t off) { float v; memcpy(&v, p + off, 4); return v; }

// A second cloth, switched off, that hands bone 4 the animation's pose: a new angle on every drawn frame.
static uint8_t off_cloth[0x100];
static float anim_angle;
static int off_calls;

static void mock_sim_two(Cpu *c) {
    if (c->x[0] != (uint64_t)(uintptr_t)off_cloth) { mock_sim(c); return; }
    assert((uint32_t)c->v[0] == f2u(1.0f / 120.0f));   // the drawn frame's own step
}

static void mock_sim_flip(Cpu *c) {
    if (c->x[0] != (uint64_t)(uintptr_t)off_cloth) mock_sim(c);
}

static void mock_writeback_two(Cpu *c) {
    if (c->x[0] != (uint64_t)(uintptr_t)off_cloth) { mock_writeback(c); return; }
    off_calls++;
    float m[16];
    mat_from_axis_angle(m, 0, 0, 1, anim_angle);
    memcpy(bone_ptr(4) + BONE_DYN_MTX, m, 64);
    st64(bone_ptr(4), BONE_LOCAL_PTR, (uint64_t)(uintptr_t)(bone_ptr(4) + BONE_DYN_MTX));
}

static void check_switched_off(uint32_t flag, uint32_t off, uint32_t on) {
    init_world(5);
    memset(off_cloth, 0, sizeof off_cloth);
    st32(off_cloth, CLOTH_ENABLED, 1);
    st32(off_cloth, flag, off);
    world.cloth_ptrs[1] = (uint64_t)(uintptr_t)off_cloth;
    st32(world.mgr, MGR_CLOTH_COUNT, 2);
    lod_cull_bone4 = 1;   // the simulated cloth leaves bone 4 alone
    off_calls = 0;
    Cpu c;
    for (int f = 1; f <= 12; f++) {
        memset(&c, 0, sizeof c);
        c.x[0] = (uint64_t)(uintptr_t)world.mgr;
        c.x[1] = (uint64_t)(uintptr_t)world.root_mtx;
        c.v[0] = f2u(1.0f / 120.0f);
        anim_angle = 0.05f * (float)f;
        assert(rt_cloth_step(&c, mock_dba0, mock_sim_two, mock_writeback_two) == 1);
        float want[16];
        mat_from_axis_angle(want, 0, 0, 1, anim_angle);
        assert(off_calls == f);                                              // every drawn frame
        assert(memcmp(bone_ptr(4) + BONE_DYN_MTX, want, 64) == 0);           // this frame's pose, not a blend
        assert(ld64(bone_ptr(4), BONE_LOCAL_PTR) == (uint64_t)(uintptr_t)(bone_ptr(4) + BONE_DYN_MTX));
    }
    assert(sim_calls == 3);   // the other cloth: 30 Hz

    // Switched back on: its bone blends on from the pose shown last, and the other cloth keeps its clock.
    st32(off_cloth, flag, on);
    memset(&c, 0, sizeof c);
    c.x[0] = (uint64_t)(uintptr_t)world.mgr;
    c.x[1] = (uint64_t)(uintptr_t)world.root_mtx;
    c.v[0] = f2u(1.0f / 120.0f);
    float shown[16];
    memcpy(shown, bone_ptr(4) + BONE_DYN_MTX, 64);
    assert(rt_cloth_step(&c, mock_dba0, mock_sim_two, mock_writeback_two) == 1);
    assert(off_calls == 12);
    for (int i = 0; i < 16; i++) assert(fabsf(ldf32(bone_ptr(4) + BONE_DYN_MTX, i * 4) - shown[i]) < 1e-5f);
    for (int f = 14; f <= 24; f++) {   // on and off again on every frame: still 30 steps a second for the other cloth
        st32(off_cloth, flag, (f & 1) ? on : off);
        memset(&c, 0, sizeof c);
        c.x[0] = (uint64_t)(uintptr_t)world.mgr;
        c.x[1] = (uint64_t)(uintptr_t)world.root_mtx;
        c.v[0] = f2u(1.0f / 120.0f);
        assert(rt_cloth_step(&c, mock_dba0, mock_sim_flip, mock_writeback_two) == 1);
    }
    assert(sim_calls == 6);
}

// 70 cloths with a switched-off one at place at, the others simulated, and a slow frame that takes three steps.
static uint8_t many_cloths[70][0x100];
static int many_sims, many_off;

static void mock_sim_many(Cpu *c) {
    int i = (int)(((uint8_t *)(uintptr_t)c->x[0] - many_cloths[0]) / (int)sizeof many_cloths[0]);
    int off = ld32(many_cloths[i], CLOTH_ENABLED) == 0;
    many_off += off;
    many_sims += !off;
    assert(((uint32_t)c->v[0] == f2u(1.0f / 30.0f)) == !off);
}

static void mock_writeback_many(Cpu *c) {
    int i = (int)(((uint8_t *)(uintptr_t)c->x[0] - many_cloths[0]) / (int)sizeof many_cloths[0]);
    int bone = ld32(many_cloths[i], CLOTH_ENABLED) == 0 ? 4 : 1;
    float m[16];
    mat_from_axis_angle(m, 0, 0, 1, anim_angle);
    memcpy(bone_ptr(bone) + BONE_DYN_MTX, m, 64);
    st64(bone_ptr(bone), BONE_LOCAL_PTR, (uint64_t)(uintptr_t)(bone_ptr(bone) + BONE_DYN_MTX));
}

static void check_many(int n, int at) {
    init_world(5);
    st32(world.mgr, MGR_CLOTH_COUNT, (uint32_t)n);
    memset(many_cloths, 0, sizeof many_cloths);
    for (int i = 0; i < n; i++) {
        world.cloth_ptrs[i] = (uint64_t)(uintptr_t)many_cloths[i];
        st32(many_cloths[i], CLOTH_ENABLED, i != at);
    }
    many_sims = many_off = 0;
    anim_angle = 0.0f;
    static const float dts[] = {0.01f, 0.1f, 0.01f};   // no step, three steps, no step
    for (int f = 0; f < 3; f++) {
        Cpu c;
        memset(&c, 0, sizeof c);
        c.x[0] = (uint64_t)(uintptr_t)world.mgr;
        c.x[1] = (uint64_t)(uintptr_t)world.root_mtx;
        c.v[0] = f2u(dts[f]);
        anim_angle += 0.1f;
        assert(rt_cloth_step(&c, mock_dba0, mock_sim_many, mock_writeback_many) == 1);
        float want[16];
        mat_from_axis_angle(want, 0, 0, 1, anim_angle);
        assert(memcmp(bone_ptr(4) + BONE_DYN_MTX, want, 64) == 0);
        assert(many_off == f + 1);
    }
    assert(many_sims == 3 * (n - 1));
}

static void test_switched_off_cloth_follows_animation(void) {
    for (int at = 0; at < 3; at++) check_many(3, at);
    check_many(70, 65);
    check_switched_off(CLOTH_ENABLED, 0, 1);
    check_switched_off(CLOTH_BYPASS_FLAG, 1, 0);

    // Every cloth off: the game's own code runs.
    init_world(4);
    st32(world.cloth, CLOTH_ENABLED, 0);
    assert(call_step(1.0f / 120.0f, 0x45ull) == 0);
    assert(sim_calls == 0);
}

static void test_detached_child_not_written(void) {
    init_world(6);
    // Step once so bones[1..2] have dynamic poses and bones[3], bones[5] are marked dirty.
    for (int f = 0; f < 4; f++) assert(call_step(1.0f / 120.0f, 0x44ull) == 1);
    assert((ld32(bone_ptr(3), BONE_FLAGS) & BONE_FLAG_DIRTY) != 0);
    assert((ld32(bone_ptr(5), BONE_FLAGS) & BONE_FLAG_DIRTY) != 0);

    // Detach bones[3] from bones[2] and clear its dirty flag; subsequent frame must not touch detached child.
    st64(bone_ptr(2), BONE_FIRST_CHILD, 0);
    st32(bone_ptr(3), BONE_FLAGS, 0);
    st32(bone_ptr(5), BONE_FLAGS, 0);
    assert(call_step(1.0f / 120.0f, 0x44ull) == 1);
    assert((ld32(bone_ptr(3), BONE_FLAGS) & BONE_FLAG_DIRTY) == 0);
    assert((ld32(bone_ptr(5), BONE_FLAGS) & BONE_FLAG_DIRTY) == 0);
}

static void test_stale_entries_swept_for_30fps_fast_path(void) {
    cloth_step_reset_all();
    init_world(4);
    // Activate world.mgr at 120 fps, then abandon it.
    assert(call_step(1.0f / 120.0f, 0x46ull) == 1);

    // Two seconds later another manager's 30 fps frames clear it away.
    MockWorld other;
    memset(&other, 0, sizeof(other));
    mat_identity(other.root_mtx);
    memcpy(other.mgr + MGR_ROOT_MTX, other.root_mtx, 64);
    other.cloth_ptrs[0] = (uint64_t)(uintptr_t)other.cloth;
    st32(other.cloth, CLOTH_ENABLED, 1);
    st64(other.mgr, MGR_SKEL_WRAP, (uint64_t)(uintptr_t)other.skel);
    st64(other.mgr, MGR_CLOTHES, (uint64_t)(uintptr_t)other.cloth_ptrs);
    st32(other.mgr, MGR_CLOTH_COUNT, 1);
    st16(other.mgr, MGR_AGE, 10);
    st64(other.skel, SKEL_BONES_BEGIN, (uint64_t)(uintptr_t)other.bones);
    st64(other.skel, SKEL_BONES_END, (uint64_t)(uintptr_t)(other.bones + 2 * BONE_STRIDE));
    st32(other.bones + BONE_STRIDE, BONE_FLAGS, BONE_FLAG_CLOTH);
    for (int k = 0; k < 60; k++) {
        cloth_step_test_ns += 33333333ull;
        Cpu c;
        memset(&c, 0, sizeof(c));
        c.x[0] = (uint64_t)(uintptr_t)other.mgr;
        c.x[1] = (uint64_t)(uintptr_t)other.root_mtx;
        c.v[0] = (__uint128_t)f2u(1.0f / 30.0f);
        assert(rt_cloth_step(&c, mock_dba0, mock_sim, mock_writeback) == 0);
    }
    // Now world.mgr itself was swept, so calling it at 30 fps returns 0 (native fast path).
    assert(call_step(1.0f / 30.0f, 0x46ull) == 0);
}

static int overflow_sim_counts[513];
static MockWorld overflow_worlds[513];
static int active_overflow_idx;

static void overflow_dba0(Cpu *c) {
    MockWorld *w = &overflow_worlds[active_overflow_idx];
    assert(c->x[0] == (uint64_t)(uintptr_t)w->mgr);
    uint8_t *b = w->bones + BONE_STRIDE;
    st64(b, BONE_LOCAL_PTR, (uint64_t)(uintptr_t)b);
    st32(b, BONE_FLAGS, ld32(b, BONE_FLAGS) | BONE_FLAG_DIRTY);
}

static void overflow_sim(Cpu *c) {
    (void)c;
    overflow_sim_counts[active_overflow_idx]++;
}

static void overflow_wb(Cpu *c) {
    (void)c;
    uint8_t *b = overflow_worlds[active_overflow_idx].bones + BONE_STRIDE;
    st64(b, BONE_LOCAL_PTR, (uint64_t)(uintptr_t)(b + BONE_DYN_MTX));
}

static int call_overflow_step(int idx, float dt) {
    active_overflow_idx = idx;
    MockWorld *w = &overflow_worlds[idx];
    Cpu c;
    memset(&c, 0, sizeof(c));
    c.x[0] = (uint64_t)(uintptr_t)w->mgr;
    c.x[1] = (uint64_t)(uintptr_t)w->root_mtx;
    c.v[0] = (__uint128_t)f2u(dt);
    return rt_cloth_step(&c, overflow_dba0, overflow_sim, overflow_wb);
}

// After a pause the first model updated doesn't clear the others away.
static void test_pause_keeps_every_entry(void) {
    cloth_step_reset_all();
    for (int i = 0; i < 3; i++) st16(overflow_worlds[i].mgr, MGR_AGE, 10);
    memset(overflow_sim_counts, 0, sizeof overflow_sim_counts);
    for (int f = 0; f < 3; f++)
        for (int i = 0; i < 3; i++) assert(call_overflow_step(i, 1.0f / 120.0f) == 1);
    cloth_step_test_ns += 60000000000ull;
    for (int i = 0; i < 3; i++) {
        assert(call_overflow_step(i, 1.0f / 120.0f) == 1);
        assert(overflow_sim_counts[i] == 1);   // the fourth frame, as without the pause
    }
    cloth_step_reset_all();
}

static void overflow_nop(Cpu *c) { (void)c; }

// Twelve models that appear in one frame make 1440 settling calls: another model's clock and poses go on.
static void test_settling_models_leave_others_alone(void) {
    cloth_step_reset_all();
    init_world(4);
    for (int f = 0; f < 3; f++) assert(call_step(1.0f / 120.0f, 0x47ull) == 1);
    assert(sim_calls == 0);
    static MockWorld others[12];
    for (int m = 0; m < 12; m++) {
        MockWorld *w = &others[m];
        memset(w, 0, sizeof *w);
        w->cloth_ptrs[0] = (uint64_t)(uintptr_t)w->cloth;
        st32(w->cloth, CLOTH_ENABLED, 1);
        st64(w->mgr, MGR_SKEL_WRAP, (uint64_t)(uintptr_t)w->skel);
        st64(w->mgr, MGR_CLOTHES, (uint64_t)(uintptr_t)w->cloth_ptrs);
        st32(w->mgr, MGR_CLOTH_COUNT, 1);
        st64(w->skel, SKEL_BONES_BEGIN, (uint64_t)(uintptr_t)w->bones);
        st64(w->skel, SKEL_BONES_END, (uint64_t)(uintptr_t)(w->bones + 2 * BONE_STRIDE));
        st32(w->bones + BONE_STRIDE, BONE_FLAGS, BONE_FLAG_CLOTH);
        for (int k = 0; k < 120; k++) {
            st16(w->mgr, MGR_AGE, (uint16_t)k);
            Cpu c;
            memset(&c, 0, sizeof c);
            c.x[0] = (uint64_t)(uintptr_t)w->mgr;
            c.x[1] = (uint64_t)(uintptr_t)w->root_mtx;
            c.v[0] = f2u(k < 104 ? 1.0f / 30.0f : 1.0f / 120.0f);
            rt_cloth_step(&c, overflow_nop, overflow_nop, overflow_nop);
        }
    }
    assert(call_step(1.0f / 120.0f, 0x47ull) == 1);
    assert(sim_calls == 1);   // the fourth frame, as without them
}


static void test_cache_overflow_and_stale_reclaim(void) {
    cloth_step_reset_all();
    memset(overflow_sim_counts, 0, sizeof(overflow_sim_counts));
    for (int i = 0; i < 513; i++) {
        MockWorld *w = &overflow_worlds[i];
        memset(w, 0, sizeof(*w));
        mat_identity(w->root_mtx);
        memcpy(w->mgr + MGR_ROOT_MTX, w->root_mtx, 64);
        w->cloth_ptrs[0] = (uint64_t)(uintptr_t)w->cloth;
        st32(w->cloth, CLOTH_ENABLED, 1);
        st64(w->mgr, MGR_SKEL_WRAP, (uint64_t)(uintptr_t)w->skel);
        st64(w->mgr, MGR_CLOTHES, (uint64_t)(uintptr_t)w->cloth_ptrs);
        st32(w->mgr, MGR_CLOTH_COUNT, 1);
        st16(w->mgr, MGR_AGE, 10);
        st64(w->skel, SKEL_BONES_BEGIN, (uint64_t)(uintptr_t)w->bones);
        st64(w->skel, SKEL_BONES_END, (uint64_t)(uintptr_t)(w->bones + 2 * BONE_STRIDE));
        float id[16];
        mat_identity(id);
        for (int b = 0; b < 2; b++) {
            uint8_t *bp = w->bones + (size_t)b * BONE_STRIDE;
            memcpy(bp, id, 64);
            memcpy(bp + BONE_DYN_MTX, id, 64);
            st64(bp, BONE_LOCAL_PTR, (uint64_t)(uintptr_t)bp);
            st32(bp, BONE_FLAGS, b == 1 ? BONE_FLAG_CLOTH : 0u);
        }
    }

    // 513 managers round-robin at 120 FPS for 8 frames: first 512 step twice each, #513 falls back (returns 0).
    for (int f = 0; f < 8; f++) {
        for (int i = 0; i < 512; i++) {
            assert(call_overflow_step(i, 1.0f / 120.0f) == 1);
        }
        assert(call_overflow_step(512, 1.0f / 120.0f) == 0);
    }
    for (int i = 0; i < 512; i++) {
        assert(overflow_sim_counts[i] == 2);
    }
    assert(overflow_sim_counts[512] == 0);

    // However often #513 asks, the others keep their entries. Once they have been idle for a second, it gets one.
    for (int k = 0; k < 2000; k++) assert(call_overflow_step(512, 1.0f / 120.0f) == 0);
    cloth_step_test_ns += 2000000000ull;
    assert(call_overflow_step(512, 1.0f / 120.0f) == 1);
    cloth_step_reset_all();
}

static void test_pause_and_reset_and_reuse(void) {
    init_world(4);
    float m[16];
    mat_from_axis_angle(m, 0, 0, 1, 0.5);
    memcpy(bone_ptr(1) + BONE_DYN_MTX, m, 64);
    st64(bone_ptr(1), BONE_LOCAL_PTR, (uint64_t)(uintptr_t)(bone_ptr(1) + BONE_DYN_MTX));

    // Enter interpolated state.
    assert(call_step(1.0f / 120.0f, 1) == 1);
    assert(approx(bone_dyn_angle(1), 0.5f, 1e-4f));

    // Pause with unchanged root_mtx: returns 0, preserves entry and pose.
    assert(call_step(0.0f, 1) == 0);
    assert(approx(bone_dyn_angle(1), 0.5f, 1e-4f));
    // Verify entry was preserved (3 more frames trigger step #1).
    for (int i = 0; i < 3; i++) assert(call_step(1.0f / 120.0f, 1) == 1);
    assert(sim_calls == 1);

    // Pause with moved root_mtx: invalidates entry and returns 0.
    world.root_mtx[12] = 10.0f;
    assert(call_step(0.0f, 1) == 0);
    memcpy(world.mgr + MGR_ROOT_MTX, world.root_mtx, 64);
    // Reset bone to 0; next 120 FPS frame reinitializes cleanly to 0 without smearing from 0.5.
    mat_identity(m);
    memcpy(bone_ptr(1) + BONE_DYN_MTX, m, 64);
    assert(call_step(1.0f / 120.0f, 1) == 1);
    assert(approx(bone_dyn_angle(1), 0.0f, 1e-4f));

    // Hard reset via cloth+0x8c != 0 invalidates and returns 0.
    st32(world.cloth, CLOTH_RESET_FLAG, 1);
    assert(call_step(1.0f / 120.0f, 1) == 0);
    st32(world.cloth, CLOTH_RESET_FLAG, 0);

    // Warmup != 0 and age < 2 invalidate and return 0.
    st16(world.mgr, MGR_WARMUP, 2);
    assert(call_step(1.0f / 120.0f, 1) == 0);
    st16(world.mgr, MGR_WARMUP, 0);
    st16(world.mgr, MGR_AGE, 1);
    assert(call_step(1.0f / 120.0f, 1) == 0);
    st16(world.mgr, MGR_AGE, 10);

    // Manager reuse (age drops below last_age): reinitializes cleanly from current pose.
    assert(call_step(1.0f / 120.0f, 1) == 1);
    st16(world.mgr, MGR_AGE, 5);
    mat_from_axis_angle(m, 0, 0, 1, -0.3);
    memcpy(bone_ptr(1) + BONE_DYN_MTX, m, 64);
    st64(bone_ptr(1), BONE_LOCAL_PTR, (uint64_t)(uintptr_t)(bone_ptr(1) + BONE_DYN_MTX));
    assert(call_step(1.0f / 120.0f, 1) == 1);
    assert(approx(bone_dyn_angle(1), -0.3f, 1e-4f));
}

static void test_lod_culled_bone_stays_bind(void) {
    init_world(5);
    lod_cull_bone4 = 1;
    // Bone 4 starts at bind pose (prev_dyn == 0).
    for (int f = 1; f <= 4; f++) {
        assert(call_step(1.0f / 120.0f, 7) == 1);
    }
    assert(sim_calls == 1);
    // Bone 4 stayed at bind pose in both prev and curr, so its local ptr remains bone4.
    assert(ld64(bone_ptr(4), BONE_LOCAL_PTR) == (uint64_t)(uintptr_t)bone_ptr(4));
    // Active cloth bones 1 & 2 switched to dyn matrix.
    assert(ld64(bone_ptr(1), BONE_LOCAL_PTR) == (uint64_t)(uintptr_t)(bone_ptr(1) + BONE_DYN_MTX));
}

int main(void) {
    test_interp_exact_endpoints();
    test_interp_rotations();
    test_interp_scale_translation_and_hemisphere();
    test_interp_degenerate_fallback();
    test_30fps_bypass();
    test_120fps_cadence_and_interp();
    test_mixed_30_32_cadence();
    test_multistep_catchup_resets_bind();
    test_slow_transitions_preserve_time_and_pose();
    test_exceptional_dt_bypass();
    test_cloth_bypass_flag_0x84();
    test_xcx60_disabled_bypass();
    test_switched_off_cloth_follows_animation();
    test_detached_child_not_written();
    test_settling_models_leave_others_alone();
    test_stale_entries_swept_for_30fps_fast_path();
    test_cache_overflow_and_stale_reclaim();
    test_pause_keeps_every_entry();
    test_pause_and_reset_and_reuse();
    test_lod_culled_bone_stays_bind();
    printf("cloth_step_test: all assertions passed\n");
    return 0;
}
