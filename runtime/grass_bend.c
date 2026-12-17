// Grass that bends: the grass cards lean away from the party, its Skells and enemies, and the grass along their paths
// rises again over a few seconds (XCX_GRASS_BEND, off by default, read at start; XCX DE 2.0.0 only).
//
// The game draws its grass as instanced cards through three vertex shaders (a depth prepass, the G-buffer pass and a
// second card pipeline). Their translated SPIR-V is recognized by its hash when it loads (gfx_shader.c disk_load) and
// replaced in memory by shaders/grass_bend_*.vert, which keep the game's inputs, outputs and bindings and add a bend
// to the corners of each card (shaders/grass_bend.glsl). Lighting stays the game's: the cards still go through its
// deferred pass. A hash of the SPIR-V, not of the guest code, because the replacement takes over the translated shader's
// interface. Another translation is left as it is; one that differs in only some of the three would lose grass (they
// must agree on every position), which is what tools/suites/grass_bend.py is for.
//
// Where the movers are and where they went reaches the shaders in the support buffer (vk_exec_draw.c support_fill). It
// is taken once per present on the thread that replays the draws (grass_bend_frame), so every pass of one frame draws the same bend:
// the G-buffer pass tests against the depth prepass, and two different positions would drop cards. The draws of that
// thread are the only readers.
#include "grass_bend.h"

#include <math.h>
#include <string.h>

#define PUSH_M 1.1f        // how far past a mover's body the grass still leans
#define LEAN_RAD 0.698f    // the largest lean: 40 degrees
#define HEIGHT_M 2.0f      // cards this far above or below a mover's feet stay as they are (a Skell in the air, a ledge)
#define TRAIL_S 6.0f       // how long bent grass takes to rise again
#define OFF_PATH_M 0.2f    // how far a path may stray from the straight piece that stands for it
#define RISE_M 1.5f        // and how much it may climb or fall within the piece
#define PIECE_S 1.5f       // and how long it may take: the bend between a piece's ends is a straight line over its age
#define STAND_M 0.3f       // a mover this near the start of its piece is still standing there
#define BODY_M 0.5f        // a body that grows or shrinks by more than this starts a new piece (a Skell boarded or left)
#define AIR_S 0.25f        // a piece that ends by height sooner than this, steeper than 45 degrees, was in the air
#define TRAIL_NEAR_M 30.0f // movers other than the leader leave a trail this near the leader

// The trail: the paths of the movers, in straight pieces. A mover's newest piece ends at its feet and grows with it while
// its path stays straight: cone is the range of directions from a that pass within OFF_PATH_M of every place it has
// been since. Where the path bends, climbs, turns back or takes too long, a new piece starts where the old one ended. The
// grass along a piece stays bent and rises by the time since the mover was at each end. Pieces, not footprints: a
// straight run takes about 5 pieces a mover in TRAIL_S, at any speed. A full list drops its oldest piece.
typedef struct {
    float a[3], b[3], body;
    float lo, hi;          // the lowest and highest feet along it
    float dir[2], cone[2]; // the first direction taken (unit, x z) and the range around it, in radians
    float out;             // the farthest from a it has been
    double t0, ta, tb;     // when it was started, and when the mover was at each end; tb == 0: never used
    uint32_t who;
    int open;
} Piece;
static Piece trail[GRASS_BEND_TRAIL];

static void piece_set(Piece *p, uint32_t who, const float at[3], float body, double now) {
    *p = (Piece){.body = body, .lo = at[1], .hi = at[1], .t0 = now, .ta = now, .tb = now, .who = who, .open = 1};
    memcpy(p->a, at, sizeof p->a), memcpy(p->b, at, sizeof p->b);
}

static Piece *piece_start(uint32_t who, const float at[3], float body, double now) {
    Piece *p = &trail[0];
    for (int i = 1; i < GRASS_BEND_TRAIL; i++)
        if (trail[i].tb < p->tb) p = &trail[i];
    piece_set(p, who, at, body, now);
    return p;
}

// Moves the end of the piece to f (4 floats: the feet, the body) when one straight piece still stands for the whole path.
enum { GROWN, TURNED, TOO_HIGH };
static int piece_grow(Piece *p, const float *f, double now) {
    const float dx = f[0] - p->a[0], dz = f[2] - p->a[2], d = hypotf(dx, dz);
    const float lo = fminf(p->lo, f[1]), hi = fmaxf(p->hi, f[1]);
    if (hi - lo > RISE_M) return TOO_HIGH;
    if (d < p->out - OFF_PATH_M) return TURNED;
    if (d > STAND_M) {
        if (now - p->ta > PIECE_S || fabsf(f[3] - p->body) > BODY_M) return TURNED;
        if (p->out <= STAND_M) {
            p->dir[0] = dx / d, p->dir[1] = dz / d, p->cone[0] = -4, p->cone[1] = 4;
        }
        const float at = atan2f(p->dir[0] * dz - p->dir[1] * dx, p->dir[0] * dx + p->dir[1] * dz);
        const float half = asinf(OFF_PATH_M / d);
        if (at < p->cone[0] || at > p->cone[1]) return TURNED;
        p->cone[0] = fmaxf(p->cone[0], at - half), p->cone[1] = fminf(p->cone[1], at + half);
    } else {
        p->ta = now;   // standing: the grass here is held down until the mover leaves, by the body it leaves with
        p->body = f[3];
    }
    if (d > p->out) p->out = d;
    p->lo = lo, p->hi = hi, p->tb = now;
    memcpy(p->b, f, sizeof p->b);
    return GROWN;
}

void grass_bend_trail_step(const float *movers, const uint32_t *ids, int n, double now) {
    for (int m = 0; m < n; m++) {
        const float *f = movers + 4 * m;
        const float lx = f[0] - movers[0], lz = f[2] - movers[2];
        if (lx * lx + lz * lz > TRAIL_NEAR_M * TRAIL_NEAR_M) continue;
        Piece *p = NULL;
        for (int i = 0; i < GRASS_BEND_TRAIL && !p; i++)
            if (trail[i].open && trail[i].who == ids[m]) p = &trail[i];
        if (p) {
            const float sx = f[0] - p->b[0], sz = f[2] - p->b[2];
            if (now - p->tb > 0.5 || sx * sx + sz * sz > 25) p->open = 0, p = NULL;   // it was away, or was moved
        }
        if (!p) {
            piece_start(ids[m], f, f[3], now);
            continue;
        }
        const int end = piece_grow(p, f, now);
        if (end == GROWN) continue;
        if (end == TOO_HIGH && now - p->t0 < AIR_S && hypotf(f[0] - p->a[0], f[2] - p->a[2]) < RISE_M) {
            piece_set(p, ids[m], f, f[3], now);   // a fall, or a climb through the air: one piece, moved along
        } else {
            const Piece was = *p;
            p->open = 0;
            p = piece_start(ids[m], was.b, f[3], was.tb);
            if (piece_grow(p, f, now) != GROWN) piece_set(p, ids[m], f, f[3], now);
        }
    }
}

static float still_bent(double age) {
    if (!(age < TRAIL_S)) return 0;
    const float u = age > 0 ? (float)(age / TRAIL_S) : 0;
    return 1 - u * u * (3 - 2 * u);
}

void grass_bend_trail_out(float *out, const float leader[3], double now) {
    int n = 0;
    float far = 0;
    for (int i = 0; i < GRASS_BEND_TRAIL; i++) {
        const Piece *p = &trail[i];
        const float kb = p->tb > 0 ? still_bent(now - p->tb) : 0;
        if (kb <= 0.002f) continue;
        float *o = out + 4 + 8 * n++;
        o[0] = p->a[0], o[1] = p->a[2], o[2] = p->b[0], o[3] = p->b[2];
        o[4] = (p->lo + p->hi) * 0.5f, o[5] = p->body, o[6] = still_bent(now - p->ta), o[7] = kb;
        for (int e = 0; e < 2; e++) {
            const float r = hypotf(o[2 * e] - leader[0], o[2 * e + 1] - leader[2]) + p->body + PUSH_M;
            if (r > far) far = r;
        }
    }
    out[0] = (float)n, out[1] = leader[0], out[2] = leader[2], out[3] = far;
}

#ifndef GRASS_BEND_CORE_ONLY   // tests/grass_bend_check.c builds the trail alone
#include "gfx.h"
#include "battle_actors.h"
#include "cfg.h"
#include "host.h"
#include "platform/platform.h"
#include "grass_bend_card2_spv.h"
#include "grass_bend_depth_spv.h"
#include "grass_bend_gbuf_spv.h"

#include <stdlib.h>

enum { LEADER_POS = 0x1f97ea0 };   // main + this: a copy of the party leader's position, rewritten every frame

int rt_grass_bend_available(void) { return battle_actors_available(); }

int grass_bend_on(void) {
    static int on = -1;
    if (on < 0) on = rt_grass_bend_available() && cfg_bool("XCX_GRASS_BEND");
    return on;
}

static uint64_t fnv64(const uint32_t *w, uint64_t n) {   // FNV-1a over the bytes
    uint64_t h = 0xcbf29ce484222325ull;
    const uint8_t *p = (const uint8_t *)w;
    for (uint64_t i = 0; i < n * 4; i++) h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}

void grass_bend_shader_swap(uint32_t **spirv, uint64_t *words) {
    if (!grass_bend_on() || !*spirv) return;
    static const struct { uint64_t hash, words; const uint32_t *ours; uint64_t n; const char *name; } cards[] = {
        {0xefe1b58e26c3fefaull, 1037, grass_bend_depth_spv, sizeof grass_bend_depth_spv / 4, "depth"},
        {0x7259e4ccbd4196a1ull, 1345, grass_bend_gbuf_spv, sizeof grass_bend_gbuf_spv / 4, "gbuf"},
        {0xb3ad0255e705ef11ull, 1173, grass_bend_card2_spv, sizeof grass_bend_card2_spv / 4, "card2"},
    };
    for (size_t k = 0; k < sizeof cards / sizeof *cards; k++) {
        if (cards[k].words != *words || cards[k].hash != fnv64(*spirv, *words)) continue;
        uint32_t *out = malloc(cards[k].n * 4);
        if (!out) return;
        memcpy(out, cards[k].ours, cards[k].n * 4);
        free(*spirv);
        *spirv = out, *words = cards[k].n;
        rt_log("grass bend: the grass card %s shader is ours", cards[k].name);
        return;
    }
}

// The movers besides the leader: party members, Skells and enemies near the leader (battle_actors.c). The whole list
// is read every RESCAN presents and the nearest kept; between those only the kept ones are read again (their feet move
// every frame). Each gets a body radius on the ground from its size: party members 0 (the push starts at their feet), a
// Skell or an enemy 0.4 of its chest height, at most 5 m. The push fades out beyond that, so the grass bends where the
// player can see it, at the body's edge, not only under it.
enum { RESCAN = 15, NEAR_M = 50 };
static struct { uint32_t handle, side; float reach; } kept[GRASS_BEND_MOVERS];
static int nkept;

static int seated(const BattlePilot *pilots, int n, uint32_t handle) {   // in a Skell, which is a mover itself
    for (int i = 0; i < n; i++)
        if (pilots[i].seated && pilots[i].idle == handle) return 1;
    return 0;
}

static void rescan(const float leader[3], uint64_t lead) {
    static BattleActor all[512];
    const int n = battle_actors(all, 512, 0);
    BattlePilot pilots[BATTLE_PARTY];
    const int np = battle_actor_pilots(pilots);
    float best[GRASS_BEND_MOVERS];
    int who[GRASS_BEND_MOVERS];
    nkept = 0;
    for (int i = 0; i < n; i++) {
        const float dx = all[i].pos[0] - leader[0], dz = all[i].pos[2] - leader[2], d = dx * dx + dz * dz;
        if (d > NEAR_M * NEAR_M) continue;
        if (all[i].side == ACTOR_PARTY && (all[i].act == lead || seated(pilots, np, all[i].handle))) continue;   // the leader, a pilot
        int at = nkept;   // the list is sorted by distance, the nearest first
        while (at > 0 && best[at - 1] > d) at--;
        if (at >= GRASS_BEND_MOVERS) continue;
        const int last = nkept < GRASS_BEND_MOVERS ? nkept++ : nkept - 1;
        for (int k = last; k > at; k--) best[k] = best[k - 1], who[k] = who[k - 1];
        best[at] = d, who[at] = i;
    }
    for (int k = 0; k < nkept; k++) {
        const BattleActor *a = &all[who[k]];
        kept[k].handle = a->handle, kept[k].side = a->side, kept[k].reach = 0;
        if (a->side == ACTOR_PARTY) continue;
        float body[3];
        battle_actor_body(a, body);
        const float h = body[1] - a->pos[1];
        if (h > 0) kept[k].reach = fminf(h * 0.4f, 5);
    }
}

// The leader first (from the game's own copy of its feet), then the kept actors; the count. out: 4 floats a mover, its
// feet and its body's radius on the ground; ids: who it is (0: the leader).
static int movers(const float leader[3], float *out, uint32_t *ids) {
    static unsigned frame;
    memcpy(out, leader, 12), out[3] = 0;
    ids[0] = 0;
    const uint64_t lead = battle_actor_leader();
    if (frame++ % RESCAN == 0) rescan(leader, lead);
    int n = 1;
    for (int k = 0; k < nkept && n < GRASS_BEND_MOVERS; k++) {
        BattleActor a;
        if (!battle_actor_read(kept[k].handle, kept[k].side, &a)) continue;
        if (a.act == lead) {   // the Skell the leader pilots: one mover, with its body
            out[3] = kept[k].reach;
            continue;
        }
        memcpy(out + 4 * n, a.pos, 12), out[4 * n + 3] = kept[k].reach;
        ids[n++] = kept[k].handle;
    }
    return n;
}

static float S[GRASS_BEND_FLOATS];

void grass_bend_frame(void) {
    if (!grass_bend_on()) return;
    float *const o = S, p[3];
    memset(S, 0, sizeof S);
    const RtLoaded *m = ldr_module(0);
    if (m && plat_mem_read(m->base + LEADER_POS, p, sizeof p) && isfinite(p[0]) && isfinite(p[1]) && isfinite(p[2]) &&
        (p[0] != 0 || p[2] != 0)) {   // 0, 0: no world loaded yet
        const double now = (double)plat_now_ns() * 1e-9;
        uint32_t ids[GRASS_BEND_MOVERS];
        const int n = movers(p, o + 4, ids);
        o[0] = (float)n, o[1] = LEAN_RAD, o[2] = HEIGHT_M, o[3] = PUSH_M;
        grass_bend_trail_step(o + 4, ids, n, now);
        grass_bend_trail_out(o + 4 + 4 * GRASS_BEND_MOVERS, p, now);
    }
}

void grass_bend_support(void *out) { memcpy(out, S, sizeof S); }
#endif
