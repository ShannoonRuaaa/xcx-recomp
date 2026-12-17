// A mod's own ground, drawn by the game: see map_ground.h. tools/map_pieces.py ground_group builds the same bytes.
//
// The group chunk's layout is described at the top of map_place.c; more of it, as written here: the model header's
// first six floats are the box of all its models (max, min); a model is 68 bytes (mesh list offset and count, a 0, box
// max and min, its farthest vertex from its origin); a LOD is 36 (box center and half-extents, radius, the distance it
// is drawn to, model number); a mesh is 64 bytes of u32 (2 vertex buffer, 3 index buffer, 5 material, 10 the depth and
// shadow pass's index buffer, 0 for a mesh without one: in the game's chunks it is never buffer 0). Each record is a
// copy of one of the source's with only these changed, so the words that are not traced keep values the game accepts.
//
// A vertex data chunk (an entry of the header's propvd table), u32 words: 0 vertex buffer list offset, 1 count, 2 index
// buffer list offset, 3 count. A vertex buffer is 24 bytes: data offset, vertex count, stride, attribute list offset,
// attribute count, a word kept; an attribute is two u16, type and size, laid one after the other in the vertex. An
// index buffer is 12 bytes: data offset, index count, a word kept.
#include "map_ground.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "map_chunk.h"

#define DRAW_MIN 100.0f
#define DRAW_MAX 60000.0f
#define MAX_AT 1e6f          // a tile's origin from the line's spot (m)
#define MAX_POS 1e5f         // a vertex from its tile's origin (m), and a uv
#define MAX_ATTRS 16

#define FAIL(...)                              \
    do {                                       \
        snprintf(why, why_cap, __VA_ARGS__);   \
        goto done;                             \
    } while (0)

static uint32_t rd16(const uint8_t *p) { return (uint32_t)(p[0] | p[1] << 8); }
static int within(float v, float most) { return v >= -most && v <= most; }   // 0 for a NaN

// The vertex attributes a ground file fills: type, size, and where it is in the file's vertex (-1: all 0xff, the
// vertex color).
static const struct { uint32_t type, size; int from; } fills[] = {
    {0, 12, 0},     // position
    {5, 8, 12},     // uv
    {17, 4, -1},    // color
    {28, 4, 20},    // normal
    {29, 4, 24},    // tangent
};
#define NFILLS (sizeof fills / sizeof fills[0])

int map_ground_check(const uint8_t *b, size_t n, char *why, size_t why_cap) {
    int ok = 0;
    if (n > MAP_GROUND_MAX_DATA) FAIL("over %u MB", (unsigned)(MAP_GROUND_MAX_DATA >> 20));
    if (n < MAP_GROUND_HEAD || memcmp(b, "XGRD", 4)) FAIL("not a ground file");
    if (rd32(b + 4) != 1) FAIL("ground format version %u; this build reads version 1", rd32(b + 4));
    uint32_t nt = rd32(b + 8);
    float draw = rdf(b + 12);
    if (nt < 1 || nt > MAP_GROUND_MAX_TILES || !(draw >= DRAW_MIN && draw <= DRAW_MAX) ||
        n < MAP_GROUND_HEAD + (size_t)MAP_GROUND_TILE * nt)
        FAIL("its tile count or draw distance is out of range");
    uint64_t nv = 0, ni = 0;   // at most 4096 x 65535: no overflow
    for (uint32_t k = 0; k < nt; k++) {
        const uint8_t *t = b + MAP_GROUND_HEAD + (size_t)MAP_GROUND_TILE * k;
        uint32_t v = rd32(t + 12), i = rd32(t + 16);
        if (!within(rdf(t), MAX_AT) || !within(rdf(t + 4), MAX_AT) || !within(rdf(t + 8), MAX_AT) || v < 3 ||
            v > MAP_GROUND_MAX_VERTS || i < 3 || i > MAP_GROUND_MAX_INDICES || i % 3 || rd32(t + 20))
            FAIL("tile %u: a number out of range", k);
        nv += v;
        ni += i;
    }
    uint64_t vat = MAP_GROUND_HEAD + (uint64_t)MAP_GROUND_TILE * nt, iat = vat + MAP_GROUND_VERT * nv;
    if (iat + 2 * ni != n) FAIL("its counts don't add up to its length");
    if (map_ground_size(b) > MAP_GROUND_MAX_DATA)
        FAIL("its vertex data would pass %u MB", (unsigned)(MAP_GROUND_MAX_DATA >> 20));
    const uint8_t *vp = b + vat, *ip = b + iat;
    for (uint32_t k = 0; k < nt; k++) {
        const uint8_t *t = b + MAP_GROUND_HEAD + (size_t)MAP_GROUND_TILE * k;
        uint32_t v = rd32(t + 12), i = rd32(t + 16), top = 0;
        int good = 1;
        for (uint32_t q = 0; q < v; q++, vp += MAP_GROUND_VERT)
            for (int c = 0; c < 5; c++) good &= within(rdf(vp + 4 * c), MAX_POS);
        if (!good) FAIL("tile %u: a vertex out of range", k);
        for (uint32_t q = 0; q < i; q++, ip += 2)
            if (rd16(ip) > top) top = rd16(ip);
        if (top >= v) FAIL("tile %u: a triangle names a vertex it does not have", k);
    }
    ok = 1;
done:
    return ok;
}

// Tile k of g: its vertices and triangles as built, at 32 bytes a vertex, and what lists them.
static uint32_t tile_size(const uint8_t *g, uint32_t k) {
    const uint8_t *t = g + MAP_GROUND_HEAD + MAP_GROUND_TILE * (size_t)k;
    return 32 * rd32(t + 12) + 2 * rd32(t + 16) + 64;
}

uint64_t map_ground_size(const uint8_t *g) {
    uint64_t size = 0;
    for (uint32_t k = 0; k < rd32(g + 8); k++) size += tile_size(g, k);
    return size;
}

// The tiles of g's chunk that starts at tile first: how many.
static uint32_t chunk_tiles(const uint8_t *g, uint32_t first) {
    uint32_t nt = rd32(g + 8), k = first, size = 0;
    for (; k < nt; k++) {
        uint32_t s = tile_size(g, k);
        if (k > first && size + s > MAP_GROUND_CHUNK) break;
        size += s;
    }
    return k - first;
}

uint32_t map_ground_chunks(const uint8_t *g) {
    uint32_t nt = rd32(g + 8), nc = 0;
    for (uint32_t k = 0; k < nt; k += chunk_tiles(g, k)) nc++;
    return nc;
}

// The parts of the source chunk a ground copies from or lists.
typedef struct {
    uint32_t B, mo, ml, mc, mh, al, ac, tl, tn, vl;
    const uint8_t *mesh, *model;      // the material's first mesh, and its model
    uint32_t svd;                     // the model's vertex data number
} Source;

static int source_read(const uint8_t *src, size_t n, uint32_t material, Source *s, char *why, size_t why_cap) {
    int ok = 0;
    if (n < 48 || !in(n, rd32(src + 24), 80)) FAIL("not a prop group chunk");
    s->B = rd32(src + 24);
    s->mo = rd32(src + 12), s->mh = rd32(src + 16), s->tl = rd32(src + 32), s->tn = rd32(src + 36);
    s->vl = rd32(src + 40);
    uint32_t vn = rd32(src + 44);
    if (!in(n, s->mo, 32) || !in(n, s->mh, 8) || !in(n, s->tl, (uint64_t)s->tn * 8) || !in(n, s->vl, (uint64_t)vn * 4))
        FAIL("a prop group chunk this build doesn't read");
    s->ml = rd32(src + s->mo + 24), s->mc = rd32(src + s->mo + 28);
    s->al = rd32(src + s->mh), s->ac = rd32(src + s->mh + 4);
    if (!in(n, (uint64_t)s->mo + s->ml, (uint64_t)s->mc * 68) || !in(n, (uint64_t)s->mh + s->al, (uint64_t)s->ac * 136) ||
        vn < s->mc)
        FAIL("a prop group chunk this build doesn't read");
    if (material >= s->ac) FAIL("the group has no material %u", material);
    uint64_t steps = 0;
    for (uint32_t m = 0; m < s->mc; m++) {
        const uint8_t *md = src + s->mo + s->ml + 68 * (size_t)m;
        uint64_t at = (uint64_t)s->mo + rd32(md);
        uint32_t count = rd32(md + 4);
        if (count > MAX_MESHES || !in(n, at, (uint64_t)count * 64) || (steps += 1 + count) > LIST_STEPS)
            FAIL("a prop group chunk this build doesn't read");
        for (uint32_t j = 0; j < count; j++)
            if (rd16(src + at + 64 * (size_t)j + 20) == material) {
                s->mesh = src + at + 64 * (size_t)j;
                s->model = md;
                s->svd = rd32(src + s->vl + 4 * (size_t)m);
                return 1;
            }
    }
    FAIL("no model of the group uses material %u", material);
done:
    return ok;
}

int map_ground_template(const uint8_t *src, size_t n, uint32_t material, uint32_t *svd, char *why, size_t why_cap) {
    Source s;
    if (!source_read(src, n, material, &s, why, why_cap)) return 0;
    *svd = s.svd;
    return 1;
}

// A tile's vertices: their box, the farthest from its origin; the vertex data chunk they are in and their buffers'
// number in it, and that chunk's tiles.
typedef struct { float lo[3], hi[3], far_; uint32_t chunk, buf, tiles; } TileBox;
typedef struct { float lo[3], hi[3]; } Box3;

int map_ground_group(const uint8_t *src, size_t n, const uint8_t *svd, size_t svd_n, const uint8_t *g, size_t gn,
                     uint32_t material, const float pos[3], uint32_t vdi, uint32_t nvd, uint8_t **out, size_t *out_n,
                     MapGroundData *vd, float lo[3], float hi[3], char *why, size_t why_cap) {
#define NOMEM()                                  \
    do {                                         \
        snprintf(why, why_cap, "out of memory"); \
        ret = -1;                                \
        goto done;                               \
    } while (0)
    int ret = 0;
    Buf v = {0}, b = {0};
    TileBox *box = NULL;
    Box3 *cbox = NULL;       // each vertex data chunk's tiles, placed
    float *sph = NULL, *dvs = NULL;
    *out = NULL;
    memset(vd, 0, sizeof *vd * nvd);
    Source s;
    if (!source_read(src, n, material, &s, why, why_cap)) goto done;
    const uint32_t B = s.B;
    const uint8_t *w = src + B;
    uint32_t lods = rd32(w + 12), lod_off = rd32(w + 16), ic = rd32(w + 20), io = rd32(w + 24), st = rd32(w + 76);
    if (!lods || !in(n, (uint64_t)B + lod_off, (uint64_t)lods * 36) || !ic || !in(n, (uint64_t)B + io, (uint64_t)ic * REC) ||
        !in(n, (uint64_t)B + st, 28))
        FAIL("a prop group chunk this build doesn't read");
    uint32_t c_off = rd32(w + st + 16);
    if (!rd32(w + st + 20) || !in(n, (uint64_t)B + c_off, BOX)) FAIL("a stream table this build doesn't read");
    // the template mesh's vertex layout: every attribute one a ground file fills
    uint32_t vb = rd32(s.mesh + 8), ib = rd32(s.mesh + 12);
    if (svd_n < 48) FAIL("vertex data this build doesn't read");
    uint32_t vo = rd32(svd), iio = rd32(svd + 8);
    if (vb >= rd32(svd + 4) || ib >= rd32(svd + 12) || !in(svd_n, vo + 24ull * vb, 24) || !in(svd_n, iio + 12ull * ib, 12))
        FAIL("vertex data this build doesn't read");
    const uint8_t *tvb = svd + vo + 24 * (size_t)vb, *tib = svd + iio + 12 * (size_t)ib;
    uint32_t stride = rd32(tvb + 8), ao = rd32(tvb + 12), an = rd32(tvb + 16);
    if (an < 1 || an > MAX_ATTRS || !in(svd_n, ao, 4ull * an)) FAIL("vertex data this build doesn't read");
    struct { uint32_t size, at; int from; } attr[MAX_ATTRS];
    uint32_t seen = 0, at = 0;
    for (uint32_t q = 0; q < an; q++) {
        uint32_t type = rd16(svd + ao + 4 * (size_t)q), size = rd16(svd + ao + 4 * (size_t)q + 2), f = 0;
        while (f < NFILLS && fills[f].type != type) f++;
        if (f == NFILLS || fills[f].size != size || seen >> f & 1)
            FAIL("material %u's vertices hold more than a ground file does (attribute %u)", material, type);
        seen |= 1u << f;
        attr[q].size = size, attr[q].at = at, attr[q].from = fills[f].from;
        at += size;
    }
    if (at != stride || !(seen & 1)) FAIL("vertex data this build doesn't read");
    // the material's textures, as the map numbers them: what the stream box lists besides the vertex data
    const uint8_t *ma = src + s.mh + s.al + 136 * (size_t)material;
    uint32_t ro = rd32(ma + 60), rc = rd32(ma + 64), ntex = 0;
    if (rc > MAX_REFS || !in(n, (uint64_t)s.mh + ro, 4ull * rc)) FAIL("a material this build doesn't read");
    uint8_t tex[2 * MAX_REFS], texi[2 * MAX_REFS];
    for (uint32_t r = 0; r < rc; r++) {
        uint32_t t = rd16(src + s.mh + ro + 4 * (size_t)r), k = 0;
        if (t >= s.tn) FAIL("a material this build doesn't read");
        uint32_t m = rd16(src + s.tl + 8 * (size_t)t + 4);
        while (k < ntex && rd16(tex + 2 * k) != m) k++;
        if (m == 0xffff || k < ntex) continue;
        tex[2 * ntex] = (uint8_t)m, tex[2 * ntex + 1] = (uint8_t)(m >> 8);
        texi[2 * ntex] = (uint8_t)ntex, texi[2 * ntex + 1] = (uint8_t)(ntex >> 8);
        ntex++;
    }
    if (!map_ground_check(g, gn, why, why_cap)) goto done;
    const uint32_t nt = rd32(g + 8);
    const float draw = rdf(g + 12);
    if (map_ground_chunks(g) != nvd) FAIL("it has changed since it was checked");
    if ((uint64_t)vdi + nvd > 0xffff) FAIL("its vertex data passes entry 65534 of the map");
    size_t gv = MAP_GROUND_HEAD + (size_t)MAP_GROUND_TILE * nt, gi = gv, data = 0;   // the next vertex, the next index
    for (uint32_t k = 0; k < nt; k++) gi += (size_t)MAP_GROUND_VERT * rd32(g + MAP_GROUND_HEAD + MAP_GROUND_TILE * (size_t)k + 12);
    box = malloc(sizeof *box * nt);
    sph = malloc(sizeof *sph * 4 * nt);
    dvs = malloc(sizeof *dvs * nt);
    cbox = malloc(sizeof *cbox * nvd);
    if (!box || !sph || !dvs || !cbox) NOMEM();
    // the vertex data chunks: one vertex buffer and one index buffer per tile, in the template's layout, then tile 0's
    // index buffer listed again as its depth pass's, which can't be number 0 (no depth pass)
    for (uint32_t c = 0, first = 0; c < nvd; c++) {
        const uint32_t cn = chunk_tiles(g, first);
        size_t attr_at, p;
        const size_t il = 48 + 24 * (size_t)cn;   // the index buffer list, after the vertex buffer list
        if (!put(&v, NULL, il + 12 * ((size_t)cn + 1), 1, NULL) || !put(&v, svd + ao, 4 * (size_t)an, 4, &attr_at) ||
            !put(&v, NULL, 0, 4096, NULL))
            NOMEM();
        wr32(v.d, 48), wr32(v.d + 4, cn), wr32(v.d + 8, (uint32_t)il), wr32(v.d + 12, cn + 1);
        for (uint32_t k = 0; k < cn; k++) {
            const uint8_t *t = g + MAP_GROUND_HEAD + MAP_GROUND_TILE * (size_t)(first + k);
            uint32_t nv = rd32(t + 12), ni = rd32(t + 16);
            TileBox *x = &box[first + k];
            double far2 = 0;
            x->chunk = c, x->buf = k, x->tiles = cn;
            for (int q = 0; q < 3; q++) x->lo[q] = INFINITY, x->hi[q] = -INFINITY;
            if (!put(&v, NULL, (size_t)stride * nv, 16, &p)) NOMEM();
            for (uint32_t i = 0; i < nv; i++) {
                const uint8_t *e = g + gv + MAP_GROUND_VERT * (size_t)i;
                uint8_t *o = v.d + p + (size_t)stride * i;
                double d2 = 0;
                for (int q = 0; q < 3; q++) {
                    float f = rdf(e + 4 * q);
                    if (f < x->lo[q]) x->lo[q] = f;
                    if (f > x->hi[q]) x->hi[q] = f;
                    d2 += (double)f * f;
                }
                if (d2 > far2) far2 = d2;
                for (uint32_t q = 0; q < an; q++) {
                    if (attr[q].from < 0) memset(o + attr[q].at, 0xff, attr[q].size);
                    else memcpy(o + attr[q].at, e + attr[q].from, attr[q].size);
                }
            }
            x->far_ = (float)sqrt(far2);
            uint8_t *r = v.d + 48 + 24 * (size_t)k;
            wr32(r, (uint32_t)p), wr32(r + 4, nv), wr32(r + 8, stride), wr32(r + 12, (uint32_t)attr_at);
            wr32(r + 16, an);
            memcpy(r + 20, tvb + 20, 4);
            if (!put(&v, g + gi, 2 * (size_t)ni, 16, &p)) NOMEM();
            r = v.d + il + 12 * (size_t)k;
            wr32(r, (uint32_t)p), wr32(r + 4, ni);
            memcpy(r + 8, tib + 8, 4);
            gv += MAP_GROUND_VERT * (size_t)nv;
            gi += 2 * (size_t)ni;
        }
        memcpy(v.d + il + 12 * (size_t)cn, v.d + il, 12);
        if (!put(&v, NULL, 0, 4096, NULL)) NOMEM();
        vd[c] = (MapGroundData){v.d, v.n};
        v = (Buf){0};
        first += cn;
        if ((data += vd[c].n) > MAP_GROUND_MAX_DATA)
            FAIL("its vertex data passes %u MB", (unsigned)(MAP_GROUND_MAX_DATA >> 20));
    }
    // the group: the source's chunk with its own models, LODs, props, instances, render tree and stream box
    size_t meshes, models, vds, lod_at, prop_at, inst, nodes;
    if (!put(&b, src, n, 1, NULL) || !put(&b, NULL, 64 * (size_t)nt, 16, &meshes) ||
        !put(&b, NULL, 68 * (size_t)nt, 16, &models))
        NOMEM();
    float all_lo[3] = {INFINITY, INFINITY, INFINITY}, all_hi[3] = {-INFINITY, -INFINITY, -INFINITY};
    for (uint32_t k = 0; k < nt; k++) {
        uint8_t *r = b.d + meshes + 64 * (size_t)k;
        memcpy(r, s.mesh, 64);
        wr32(r + 8, box[k].buf), wr32(r + 12, box[k].buf);
        if (rd32(r + 40)) wr32(r + 40, box[k].buf ? box[k].buf : box[k].tiles);
        r = b.d + models + 68 * (size_t)k;
        memcpy(r, s.model, 68);
        wr32(r, (uint32_t)(meshes + 64 * (size_t)k - s.mo)), wr32(r + 4, 1);
        for (int q = 0; q < 3; q++) {
            wrf(r + 12 + 4 * q, box[k].hi[q]), wrf(r + 24 + 4 * q, box[k].lo[q]);
            if (box[k].lo[q] < all_lo[q]) all_lo[q] = box[k].lo[q];
            if (box[k].hi[q] > all_hi[q]) all_hi[q] = box[k].hi[q];
        }
        wrf(r + 36, box[k].far_);
    }
    for (int q = 0; q < 3; q++) wrf(b.d + s.mo + 4 * q, all_hi[q]), wrf(b.d + s.mo + 12 + 4 * q, all_lo[q]);
    wr32(b.d + s.mo + 24, (uint32_t)(models - s.mo)), wr32(b.d + s.mo + 28, nt);
    if (!put(&b, NULL, 4 * (size_t)nt, 4, &vds) || !put(&b, NULL, 36 * (size_t)nt, 4, &lod_at) ||
        !put(&b, NULL, 8 * (size_t)nt, 4, &prop_at) || !put(&b, NULL, REC * (size_t)nt, 16, &inst))
        NOMEM();
    wr32(b.d + 40, (uint32_t)vds), wr32(b.d + 44, nt);
    for (int q = 0; q < 3; q++) {
        lo[q] = INFINITY, hi[q] = -INFINITY;
        for (uint32_t c = 0; c < nvd; c++) cbox[c].lo[q] = INFINITY, cbox[c].hi[q] = -INFINITY;
    }
    for (uint32_t k = 0; k < nt; k++) {
        const uint8_t *t = g + MAP_GROUND_HEAD + MAP_GROUND_TILE * (size_t)k;
        float c[3], h[3], at3[3];
        for (int q = 0; q < 3; q++) {
            c[q] = (float)(((double)box[k].lo[q] + box[k].hi[q]) / 2);
            h[q] = (float)(((double)box[k].hi[q] - box[k].lo[q]) / 2);
            at3[q] = (float)((double)pos[q] + rdf(t + 4 * q));
        }
        float rad = (float)sqrt((double)h[0] * h[0] + (double)h[1] * h[1] + (double)h[2] * h[2]);
        wr32(b.d + vds + 4 * (size_t)k, vdi + box[k].chunk);
        wr32(b.d + prop_at + 8 * (size_t)k, k), wr32(b.d + prop_at + 8 * (size_t)k + 4, 1);
        uint8_t *l = b.d + lod_at + 36 * (size_t)k, *r = b.d + inst + REC * (size_t)k;
        memcpy(r, src + B + io, REC);
        memset(r, 0, 64);
        for (int q = 0; q < 4; q++) wrf(r + 20 * q, 1);   // no turn, no scale
        for (int q = 0; q < 3; q++) {
            float ce = (float)((double)at3[q] + c[q]);
            wrf(l + 4 * q, c[q]), wrf(l + 12 + 4 * q, h[q]);
            wrf(r + 48 + 4 * q, at3[q]), wrf(r + 64 + 4 * q, at3[q]), wrf(r + 76 + 4 * q, ce);
            sph[4 * (size_t)k + q] = ce;
            float a0 = (float)((double)at3[q] + box[k].lo[q]), a1 = (float)((double)at3[q] + box[k].hi[q]);
            if (a0 < lo[q]) lo[q] = a0;
            if (a1 > hi[q]) hi[q] = a1;
            Box3 *cb = &cbox[box[k].chunk];
            if (a0 < cb->lo[q]) cb->lo[q] = a0;
            if (a1 > cb->hi[q]) cb->hi[q] = a1;
        }
        wrf(l + 24, rad), wrf(l + 28, draw), wr32(l + 32, k);
        wrf(r + 88, rad);
        r[92] = (uint8_t)k, r[93] = (uint8_t)(k >> 8);
        wr32(r + 96, 0);   // no script id (map_place.c)
        memset(r + 102, 0, 2);   // no entry of a condition table (below)
        sph[4 * (size_t)k + 3] = rad;
        double reach = (double)draw + rad;   // as the game's leaves: drawn to the last LOD's distance from the sphere
        dvs[k] = (float)(reach * reach);
    }
    int total, top, tr = render_tree(&b, B, sph, dvs, (int)nt, &nodes, &total, &top);
    if (!tr) NOMEM();
    if (tr < 0) FAIL("too many render nodes");
    // a stream box per vertex data chunk: while the camera is within the draw distance of its tiles
    size_t la, lb, ia, ibx, boxes, table;
    uint8_t tab[28];
    if (!put(&b, NULL, 2 * (size_t)nvd, 4, &la) || !put(&b, tex, 2 * (size_t)ntex, 4, &lb) ||
        !put(&b, NULL, 2 * (size_t)nvd, 4, &ia) || !put(&b, texi, 2 * (size_t)ntex, 4, &ibx) ||
        !put(&b, NULL, BOX * (size_t)nvd, 4, &boxes))
        NOMEM();
    for (uint32_t c = 0; c < nvd; c++) {
        uint8_t *x = b.d + boxes + BOX * (size_t)c, *a = b.d + la + 2 * (size_t)c, *i = b.d + ia + 2 * (size_t)c;
        a[0] = (uint8_t)(vdi + c), a[1] = (uint8_t)((vdi + c) >> 8);
        i[0] = (uint8_t)c, i[1] = (uint8_t)(c >> 8);
        memcpy(x, src + B + c_off, BOX);
        for (int q = 0; q < 3; q++) {
            wrf(x + 4 * q, (float)(((double)cbox[c].lo[q] + cbox[c].hi[q]) / 2));
            wrf(x + 12 + 4 * q, (float)(((double)cbox[c].hi[q] - cbox[c].lo[q]) / 2 + draw));
        }
        wr32(x + 28, (uint32_t)(ia + 2 * (size_t)c - B)), wr32(x + 32, (uint32_t)(ibx - B));
        wr32(x + 36, 1u << 16 | (rd32(x + 36) & 0xffff)), wr32(x + 40, (rd32(x + 40) & 0xffff0000u) | ntex);
    }
    wr32(tab, (uint32_t)(la - B)), wr32(tab + 4, nvd), wr32(tab + 8, (uint32_t)(lb - B)), wr32(tab + 12, ntex);
    wr32(tab + 16, (uint32_t)(boxes - B)), wr32(tab + 20, nvd), wr32(tab + 24, nvd);
    if (!put(&b, tab, 28, 4, &table) || !put(&b, NULL, 0, 16, NULL)) NOMEM();
    if (b.n > 0xffffffffu) FAIL("the chunk would pass 4 GB");
    uint8_t *W = b.d + B;
    wr32(W + 4, nt), wr32(W + 8, (uint32_t)(prop_at - B)), wr32(W + 12, nt), wr32(W + 16, (uint32_t)(lod_at - B));
    wr32(W + 20, nt), wr32(W + 24, (uint32_t)(inst - B));
    wr32(W + 36, (uint32_t)total), wr32(W + 40, (uint32_t)(nodes - B)), wr32(W + 44, (uint32_t)top);
    if (rd32(W + 56) == rd32(W + 76)) wr32(W + 56, (uint32_t)(table - B));   // these words: as map_place_group
    wr32(W + 76, (uint32_t)(table - B));
    static const int words[] = {7, 8, 15, 16, 17, 18};
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) wr32(W + 4 * words[i], 0);
    if (in(n, (uint64_t)B + 80, 4)) wr32(W + 80, 0);
    // no condition table, as in the groups without one: the source's would hide the ground at some points of the story
    // (map_place.c chunk_condition)
    if (in(n, (uint64_t)B + 88, 4)) wr32(W + 88, 0);
    *out = b.d, *out_n = b.n;
    b.d = NULL;
    ret = 1;
done:
    free(b.d);
    free(v.d);
    free(box);
    free(sph);
    free(dvs);
    free(cbox);
    for (uint32_t c = 0; ret != 1 && c < nvd; c++) {
        free(vd[c].d);
        vd[c] = (MapGroundData){0};
    }
    return ret;
#undef NOMEM
}
