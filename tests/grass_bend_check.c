// The trail of runtime/grass_bend.c (GRASS_BEND_CORE_ONLY), on paths of 20 s made here. Every path is checked the same
// way: each place a mover was in the last 7 s is bent as much as the age of the last visit says, not less and not more,
// and no piece leaves the path. The paths: a straight run, a circle, out and back, a climb, Skells at 30 m/s on the flat
// and on a hill, with one to eight movers. Also: the grass has risen after 6 s; a full list keeps the newest; a mover that
// is moved far in one step, or was away, leaves no piece across the gap; one standing still holds its grass down, and it
// rises slowly when the mover takes off; a fall, straight or not, leaves the ground's trail alone; boarding a Skell or
// getting out changes the trail's width from the first step; a mover far from the leader leaves none; the circle holds
// every piece. Prints "ok" and exits 0.
#include "grass_bend.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define FAIL(...) do { printf(__VA_ARGS__); printf("\n"); return 1; } while (0)
enum { STEPS = 1200, LAST = 420, MAX = 8 };
static const double dt = 1 / 60.0;
static float out[4 + 8 * GRASS_BEND_TRAIL];
static double now = 100;
static const uint32_t ids[MAX] = {0, 11, 12, 13, 14, 15, 16, 17};
static float been[STEPS][MAX][3];

static int count(const float *leader) { grass_bend_trail_out(out, leader, now); return (int)out[0]; }
static void idle(double s) { now += s; }
static float bent(double age) { const double u = age / 6; return u >= 1 ? 0 : (float)(1 - u * u * (3 - 2 * u)); }

// how far x, z is from piece i, and how bent the grass is there
static float off_piece(int i, float x, float z, float *k) {
    const float *o = out + 4 + 8 * i, px = o[2] - o[0], pz = o[3] - o[1], l = px * px + pz * pz;
    float t = l > 1e-6f ? ((x - o[0]) * px + (z - o[1]) * pz) / l : 0;
    t = fminf(fmaxf(t, 0), 1);
    *k = o[6] + t * (o[7] - o[6]);
    return hypotf(x - o[0] - t * px, z - o[1] - t * pz);
}

static void straight(int i, int m, float *f) { f[0] = 8 * (float)(i * dt), f[1] = 0, f[2] = 3.0f * (float)m; }
static void skells(int i, int m, float *f) { f[0] = 30 * (float)(i * dt), f[1] = 0, f[2] = 6.0f * (float)m; }
static void circle(int i, int m, float *f) {
    const float a = 2 * (float)(i * dt);
    f[0] = (2 + 2.0f * (float)m) * cosf(a), f[1] = 0, f[2] = (2 + 2.0f * (float)m) * sinf(a);
}
static void pacing(int i, int m, float *f) {   // 2.4 m out and back, again and again
    const float s = fmodf(4 * (float)(i * dt), 4.8f);
    f[0] = s < 2.4f ? s : 4.8f - s, f[1] = 0, f[2] = 4.0f * (float)m;
}
static void climb(int i, int m, float *f) { straight(i, m, f), f[1] = 0.6f * f[0]; }
static void skell_hill(int i, int m, float *f) { skells(i, m, f), f[1] = 0.3f * f[0]; }

static int path(const char *what, void (*at)(int, int, float *), int n, int most) {
    float m[4 * MAX] = {0};
    for (int i = 0; i < STEPS; i++, now += dt) {
        for (int k = 0; k < n; k++) at(i, k, m + 4 * k), memcpy(been[i][k], m + 4 * k, 12);
        grass_bend_trail_step(m, ids, n, now);
    }
    now -= dt;
    const int got = count(m);
    if (got > most) FAIL("%s, %d movers: %d pieces, at most %d expected", what, n, got, most);
    for (int i = STEPS - LAST; i < STEPS; i += 3)
        for (int k = 0; k < n; k++) {
            const float *at0 = been[i][k];
            float best = 0, lo = bent((STEPS - 1 - i) * dt), hi = lo;
            for (int v = STEPS - LAST; v < STEPS; v++)   // visited again since, or nearly
                for (int w = 0; w < n; w++)
                    if (hypotf(been[v][w][0] - at0[0], been[v][w][2] - at0[2]) < 0.6f) hi = fmaxf(hi, bent((STEPS - 1 - v) * dt));
            for (int j = 0; j < got; j++) {
                float b;
                if (off_piece(j, at0[0], at0[2], &b) < 0.25f && fabsf(out[4 + 8 * j + 4] - at0[1]) <= 0.8f && b > best) best = b;
            }
            if (best < lo - 0.1f || best > hi + 0.1f)
                FAIL("%s, mover %d of %d, %.1f s ago: bent %.2f, not %.2f to %.2f (%d pieces)", what, k, n, (STEPS - 1 - i) * dt, best, lo, hi, got);
        }
    for (int j = 0; j < got; j++)   // every place along every piece was on a path
        for (int s = 0; s <= 10; s++) {
            const float *o = out + 4 + 8 * j, x = o[0] + (o[2] - o[0]) * (float)s / 10, z = o[1] + (o[3] - o[1]) * (float)s / 10;
            float near = 1e9f;
            for (int i = STEPS - LAST; i < STEPS; i++)
                for (int k = 0; k < n; k++) near = fminf(near, hypotf(x - been[i][k][0], z - been[i][k][2]));
            if (near > 0.5f) FAIL("%s: a piece %.2f m off the path", what, near);
        }
    for (int j = 0; j < got; j++)
        for (int e = 0; e < 2; e++) {
            const float *o = out + 4 + 8 * j;
            if (hypotf(o[2 * e] - out[1], o[2 * e + 1] - out[2]) + o[5] > out[3]) FAIL("%s: a piece outside the circle", what);
        }
    idle(6.1);
    if (count(m)) FAIL("%s: a trail 6 s after the last step", what);
    return 0;
}

int main(void) {
    float m[4 * 2] = {0};
    if (count(m)) FAIL("a trail before anyone moved");
    const struct { const char *what; void (*at)(int, int, float *); int n, most; } paths[] = {
        {"a straight run", straight, 1, 6}, {"a straight run", straight, 3, 18}, {"a straight run", straight, 8, 48},
        {"Skells", skells, 4, 24}, {"a circle", circle, 1, GRASS_BEND_TRAIL}, {"a circle", circle, 3, GRASS_BEND_TRAIL},
        {"pacing", pacing, 1, GRASS_BEND_TRAIL}, {"pacing", pacing, 5, GRASS_BEND_TRAIL}, {"a climb", climb, 3, GRASS_BEND_TRAIL},
        {"a Skell on a hill", skell_hill, 1, 48},
    };
    for (size_t i = 0; i < sizeof paths / sizeof *paths; i++)
        if (path(paths[i].what, paths[i].at, paths[i].n, paths[i].most)) return 1;

    // eight movers circling need more than the list holds: it is full, and the last second of every path is in it
    float c[4 * MAX] = {0};
    for (int i = 0; i < STEPS; i++, now += dt) {
        for (int k = 0; k < MAX; k++) circle(i, k, c + 4 * k), memcpy(been[i][k], c + 4 * k, 12);
        grass_bend_trail_step(c, ids, MAX, now);
    }
    if (count(c) != GRASS_BEND_TRAIL) FAIL("a full list: %.0f pieces", out[0]);
    for (int i = STEPS - 60; i < STEPS; i++)
        for (int k = 0; k < MAX; k++) {
            float best = 0, b;
            for (int j = 0; j < GRASS_BEND_TRAIL; j++)
                if (off_piece(j, been[i][k][0], been[i][k][2], &b) < 0.25f && b > best) best = b;
            if (best < 0.8f) FAIL("a full list: mover %d's last second is bent %.2f", k, best);
        }
    idle(7);

    // moved 500 m in one step, then away for 1 s: no piece spans either gap
    for (int i = 0; i < 30; i++, now += dt) m[0] = 8 * (float)(i * dt), grass_bend_trail_step(m, ids, 1, now);
    m[0] += 500, grass_bend_trail_step(m, ids, 1, now);
    idle(1), m[0] += 3, grass_bend_trail_step(m, ids, 1, now);
    int n = count(m);
    for (int i = 0; i < n; i++)
        if (fabsf(out[4 + 8 * i + 2] - out[4 + 8 * i]) > 4) FAIL("a piece spans a gap");
    if (n != 3) FAIL("%d pieces around the gaps", n);
    idle(7);

    // a run on the ground, then 2 s falling or climbing at 20 m/s, straight up and down or not: the run's trail stays
    for (int way = 0; way < 4; way++) {
        float g[4] = {0}, b;
        for (int i = 0; i < 60; i++, now += dt) g[0] = 8 * (float)(i * dt), grass_bend_trail_step(g, ids, 1, now);
        const float x = g[0] - 1;
        for (int i = 0; i < 120; i++, now += dt) {
            g[1] += way & 1 ? 20 / 60.0f : -20 / 60.0f, g[0] += way & 2 ? 10 / 60.0f : 0;
            grass_bend_trail_step(g, ids, 1, now);
        }
        n = count(g);
        float best = 0;
        for (int j = 0; j < n; j++)
            if (fabsf(out[4 + 8 * j + 4]) < 1 && off_piece(j, x, 0, &b) < 0.25f && b > best) best = b;
        if (n > 4 || best < 0.6f) FAIL("a fall or climb (%d): %d pieces, the ground's trail bent %.2f", way, n, best);
        idle(7);
    }

    // standing for 20 s: one piece, held down at both ends; 2 s after taking off straight up it is still mostly bent
    memset(m, 0, sizeof m);
    for (int i = 0; i < 1200; i++, now += dt) grass_bend_trail_step(m, ids, 1, now);
    if (count(m) != 1 || out[4 + 6] < 0.99f || out[4 + 7] < 0.99f) FAIL("standing: %.0f pieces, %.2f", out[0], out[4 + 6]);
    for (int i = 0; i < 120; i++, now += dt) m[1] += 10 / 60.0f, grass_bend_trail_step(m, ids, 1, now);
    n = count(m);
    float left = 0;
    for (int j = 0; j < n; j++)
        if (fabsf(out[4 + 8 * j + 4]) < 1) left = fmaxf(left, out[4 + 8 * j + 7]);
    if (left < 0.6f || left > 0.9f) FAIL("after taking off: bent %.2f (%d pieces)", left, n);
    idle(7);

    // boarding a Skell while standing: its trail is as wide as the Skell from the first step
    memset(m, 0, sizeof m);
    for (int i = 0; i < 120; i++, now += dt) m[3] = i < 60 ? 0 : 2, grass_bend_trail_step(m, ids, 1, now);
    for (int i = 0; i < 30; i++, now += dt) m[0] += 8 / 60.0f, grass_bend_trail_step(m, ids, 1, now);
    n = count(m);
    for (int j = 0; j < n; j++)
        if (out[4 + 8 * j + 5] != 2) FAIL("after boarding: a piece %.1f m wide", out[4 + 8 * j + 5]);
    idle(7);

    // getting out of a Skell 3 m to its side and running on: person-wide from there
    memset(m, 0, sizeof m), m[3] = 2;
    for (int i = 0; i < 60; i++, now += dt) grass_bend_trail_step(m, ids, 1, now);
    m[2] = 3, m[3] = 0;
    for (int i = 0; i < 60; i++, now += dt) m[2] += 8 / 60.0f, grass_bend_trail_step(m, ids, 1, now);
    n = count(m);
    for (int j = 0; j < n; j++)
        if (out[4 + 8 * j + 5] != 0 && fmaxf(out[4 + 8 * j + 1], out[4 + 8 * j + 3]) > 0.3f) FAIL("after getting out: a piece %.1f m wide", out[4 + 8 * j + 5]);
    idle(7);

    // a second mover 31 m away leaves none, at 29 m it does, with its body's size
    m[4] = m[0] + 31, m[6] = m[2], m[7] = 2, grass_bend_trail_step(m, ids, 2, now);
    if (count(m) != 1) FAIL("a mover 31 m away left a trail");
    m[4] = m[0] + 29, grass_bend_trail_step(m, ids, 2, now);
    if (count(m) != 2 || (out[4 + 5] != 2 && out[12 + 5] != 2)) FAIL("a mover 29 m away: %.0f pieces", out[0]);
    if (out[3] < 29 + 2) FAIL("a body outside the circle");
    printf("ok\n");
    return 0;
}
