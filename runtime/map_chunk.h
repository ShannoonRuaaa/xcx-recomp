// A prop group chunk put together at run time: what runtime/map_place.c (game models by reference) and
// runtime/map_ground.c (a mod's own ground) share. The chunk's layout is described at the top of map_place.c.
#pragma once
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// The numbers are worked out in double and rounded to float only where stored, without fused multiply-adds, so
// tools/map_pieces.py gets the same bytes.
#pragma STDC FP_CONTRACT OFF

#define REC 108
#define NODE 32
#define BOX 44
#define TOP_NODES 4    // the render tree's top level: at most this many nodes
#define FAN 8          // children of a parent node
#define MAX_LEVELS 16  // render tree levels (0xffff nodes make at most 6)

static inline uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static inline void wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static inline float rdf(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }
static inline void wrf(uint8_t *p, float v) { memcpy(p, &v, 4); }

// A growing copy of the chunk.
typedef struct { uint8_t *d; size_t n, cap; } Buf;
static inline int put(Buf *b, const void *src, size_t len, size_t align, size_t *at) {
    size_t a = (b->n + align - 1) & ~(align - 1);
    if (a + len > b->cap) {
        size_t c = b->cap ? b->cap : 4096;
        while (c < a + len) c *= 2;
        uint8_t *q = realloc(b->d, c);
        if (!q) return 0;
        b->d = q;
        b->cap = c;
    }
    memset(b->d + b->n, 0, a - b->n);
    if (src) memcpy(b->d + a, src, len);
    else memset(b->d + a, 0, len);
    b->n = a + len;
    if (at) *at = a;
    return 1;
}

static inline int in(size_t n, uint64_t at, uint64_t len) { return at <= n && len <= n - at; }

// Limits on the source chunk, well past the game's own groups (at most 114 meshes a model and 15 texture references a
// material); more of them, for placed models, are in map_place.c.
#define MAX_MESHES 4096u
#define MAX_REFS 256u
#define LIST_STEPS (1u << 24)   // LODs, models, meshes and references read for one chunk: past it, a placed group keeps
                                // the source's lists whole and a ground is refused, so a broken or hostile chunk, whose
                                // lists may overlap, can't make the build take minutes

// render nodes: one leaf per placement, gathered 8 to a parent level by level until at most TOP_NODES are left
// for the top level, as the game's groups have a few top-level nodes over a tree (many top-level leaves crashed
// the game's tree walk at load). Nodes are numbered from the top level down, the leaves last. The node count is
// at most 0xffff (u16 child numbers), so there are at most 6 levels.
// sph: each leaf's center xyz and radius; leaf_dv: its draw value. 1 done (the nodes at nodes_at, total of them, top_n
// at the top level), 0 out of memory, -1 too many nodes.
static inline int render_tree(Buf *b, uint32_t B, const float *sph, const float *leaf_dv, int nk, size_t *nodes_out,
                              int *total, int *top_n) {
    int levels = 1, all = nk, at_level[MAX_LEVELS] = {nk};
    while (at_level[levels - 1] > TOP_NODES && levels < MAX_LEVELS) {
        at_level[levels] = (at_level[levels - 1] + FAN - 1) / FAN;
        all += at_level[levels++];
    }
    if (all > 0xffff) return -1;
    int first[MAX_LEVELS];   // the node number of each level's first node; level levels-1 is the top
    for (int l = levels - 1, at = 0; l >= 0; at += at_level[l--]) first[l] = at;
    size_t ids_at, nodes_at, *kids_at;
    if (!put(b, NULL, (size_t)nk * 4, 4, &ids_at)) return 0;
    for (int k = 0; k < nk; k++) wr32(b->d + ids_at + 4 * (size_t)k, (uint32_t)k);
    kids_at = calloc((size_t)(all ? all : 1), sizeof *kids_at);
    if (!kids_at) return 0;
    for (int l = 1; l < levels; l++)   // each parent's child list: the next FAN (or fewer) nodes of the level below
        for (int q = 0; q < at_level[l]; q++) {
            int nc = at_level[l - 1] - FAN * q < FAN ? at_level[l - 1] - FAN * q : FAN;
            uint8_t kids[2 * FAN];
            for (int c = 0; c < nc; c++) {
                kids[2 * c] = (uint8_t)(first[l - 1] + FAN * q + c);
                kids[2 * c + 1] = (uint8_t)((first[l - 1] + FAN * q + c) >> 8);
            }
            if (!put(b, kids, (size_t)nc * 2, 4, &kids_at[first[l] + q])) goto nomem;
        }
    if (!put(b, NULL, (size_t)all * NODE, 16, &nodes_at)) goto nomem;
    for (int k = 0; k < nk; k++) {
        uint8_t *nd = b->d + nodes_at + (size_t)NODE * (uint32_t)(first[0] + k);
        memcpy(nd, sph + 4 * (size_t)k, 16);
        wrf(nd + 16, leaf_dv[k]);
        wr32(nd + 24, (uint32_t)(ids_at + 4 * (size_t)k - B));
        wr32(nd + 28, 1u << 16);
    }
    // a parent: the sphere holding its children's; its draw distance reaches as far as any child's does from the
    // parent's center (the game's own nodes: sqrt(draw value) = max over children of sqrt(theirs) + their distance),
    // so a parent over a spread-out site is not culled while a child near the camera should be drawn
    for (int l = 1; l < levels; l++)
        for (int q = 0; q < at_level[l]; q++) {
            int nc = at_level[l - 1] - FAN * q < FAN ? at_level[l - 1] - FAN * q : FAN;
            const uint8_t *ch = b->d + nodes_at + (size_t)NODE * (uint32_t)(first[l - 1] + FAN * q);
            double lo2[3] = {INFINITY, INFINITY, INFINITY}, hi2[3] = {-INFINITY, -INFINITY, -INFINITY}, c[3], r = 0;
            double dv = 0;
            for (int e = 0; e < nc; e++)
                for (int a = 0; a < 3; a++) {
                    double v = rdf(ch + NODE * e + 4 * a), rr = rdf(ch + NODE * e + 12);
                    if (v - rr < lo2[a]) lo2[a] = v - rr;
                    if (v + rr > hi2[a]) hi2[a] = v + rr;
                }
            for (int a = 0; a < 3; a++) c[a] = (lo2[a] + hi2[a]) / 2;
            for (int e = 0; e < nc; e++) {
                double dx = rdf(ch + NODE * e) - c[0], dy = rdf(ch + NODE * e + 4) - c[1], dz = rdf(ch + NODE * e + 8) - c[2];
                double dist = sqrt(dx * dx + dy * dy + dz * dz), reach = dist + rdf(ch + NODE * e + 12);
                double far = sqrt((double)rdf(ch + NODE * e + 16)) + dist;
                if (reach > r) r = reach;
                if (far * far > dv) dv = far * far;
            }
            uint8_t *nd = b->d + nodes_at + (size_t)NODE * (uint32_t)(first[l] + q);
            for (int a = 0; a < 3; a++) wrf(nd + 4 * a, (float)c[a]);
            wrf(nd + 12, (float)r);
            wrf(nd + 16, (float)dv);
            wr32(nd + 20, (uint32_t)(kids_at[first[l] + q] - B));
            wr32(nd + 28, (uint32_t)nc);
        }
    free(kids_at);
    *nodes_out = nodes_at;
    *total = all;
    *top_n = at_level[levels - 1];
    return 1;
nomem:
    free(kids_at);
    return 0;
}
