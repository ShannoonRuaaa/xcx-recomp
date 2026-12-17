// Game models placed by reference: see map_place.h.
//
// A prop group chunk (map/ma9990.wismda, the chunk a group entry of the header points at), as read here: u32 word 6
// of the chunk is the base B of the part below; every offset in it counts from B. At B, u32 words:
//   1 prop count, 2 prop list offset (8 bytes a prop: LOD list start (low 28 bits), LOD count)
//   3 LOD count, 4 LOD list offset (36 bytes: 8 floats, then the model number in the low 24 bits)
//   5 instance count, 6 instance list offset (108-byte records: a 4x4 matrix (rows = the axes, row 3 = position),
//     position again at +64, bounds center at +76, radius at +88, prop number (u16) at +92)
//   9 render node count, 10 node list offset, 11 top-level node count (the first nodes of the list). A node, 32 bytes:
//     center xyz, radius, draw value (about the distance squared it is drawn to), child list offset (u16 node numbers),
//     instance list offset (u32 instance numbers), counts (low u16 children, high u16 instances)
//   19 stream table (word 14 holds the same offset in most groups, something not traced in some): u32 A offset, A
//     count (u16 vertex data numbers), B offset, B count (u16 texture numbers), C offset, C count, C count again.
//     C = boxes of 44 bytes: center xyz, half-extents xyz, a float, u32 offset of a u16 list into A, u32 offset of a
//     u16 list into B, u32 (A list count << 16 | lo), u32 (hi << 16 | B list count). While the camera is inside a box
//     the game streams the data its lists name: A's values are vertex data numbers, B's texture numbers (of the
//     whole map).
// Above B, in u32 words of the chunk: 3 the model header (+24 model list offset, +28 count; 68-byte models: +0 mesh
// list offset from the header, +4 mesh count; 64-byte meshes: material number u16 at +20), 4 the material header (+0
// list offset, +4 count; 136-byte materials: +60 texture reference list offset, +64 count, both from the header; 4-byte
// references: u16 texture of the group), 8 and 9 the group's texture list offset and count (8 bytes: the low u16 of
// the second u32 is the map's texture number, 0xffff none), 10 and 11 a list of one u32 per model: its vertex data
// number. Every model's vertex data and textures are in the lists of the boxes holding its instances.
// The group's models (word 3 of the chunk) are left alone: placements reuse them. New parts go at the chunk's end;
// the old ones stay where they are, unused.
#include "map_place.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "map_chunk.h"

// Limits on the source chunk, each well past the game's own groups (the biggest: 45,038 instances, each listed by one
// render node, 2,050 stream boxes, 4 LODs a prop, 114 meshes a model, 15 texture references a material). They keep a
// broken or hostile chunk from making the build take minutes.
#define MAX_INSTANCES (1u << 20)   // instances, and instance numbers the render nodes list in all
#define MAX_BOXES 65536u           // stream boxes
#define MAX_LODS 64u               // a prop's LODs, a model's meshes, a material's texture references: past these,
                                   // MAX_MESHES or MAX_REFS (map_chunk.h), the twins keep the source's lists whole
#define SRC_LIMIT 1e12             // a source float this reads (matrix, position, center, radius, box, draw value)
                                   // is at most this in size, so nothing worked out from it (the render tree's
                                   // parents included) overflows a float

static inline int fine(double v) { return isfinite(v) && fabs(v) <= SRC_LIMIT; }

// A source instance record's position (+64) is inside stream box x (center, half-extents): the box streams what the
// instance's models need, so the box gets a twin and the instance's placements count in its lists.
static int in_box(const uint8_t *rec, const uint8_t *x) {
    int inside = 1;
    for (int q = 0; q < 3; q++) inside &= fabs((double)rdf(rec + 64 + 4 * q) - rdf(x + 4 * q)) <= rdf(x + 12 + 4 * q);
    return inside;
}

#define SET_BITS 65536   // vertex data and texture numbers in the stream lists are u16
static void set_bit(uint8_t *set, uint32_t v) { set[v >> 3] |= (uint8_t)(1u << (v & 7)); }
static int has_bit(const uint8_t *set, uint32_t v) { return v < SET_BITS && set[v >> 3] >> (v & 7) & 1; }

const char *map_place_left_why(int code) {
    switch (code) {
    case MAP_PLACE_NO_INSTANCE: return "prop %u has no instance in this group to place";
    case MAP_PLACE_OUT_OF_RANGE: return "prop %u: a number of the line is out of range";
    case MAP_PLACE_LOD_OUTSIDE: return "prop %u: its LOD list is outside the chunk";
    case MAP_PLACE_MODEL_OUTSIDE: return "prop %u: its model is outside the chunk";
    case MAP_PLACE_SOURCE_NUMBERS: return "prop %u: its instance holds numbers this build doesn't read";
    }
    return "prop %u";
}

// u16 +102 of an instance picks (from 1) an entry of the group's condition table (base word 22: u32 entry list
// offset and count; an entry is a u32 list offset and count, the list key/value words, whose keys are not
// traced). The game draws the instance only while the entry's conditions hold, which hides many props at a given
// point of the story (and value 0 crashes it). A placed copy takes the entry with the fewest conditions, the
// likeliest to hold where the group's other props show (every one of the game's 68 groups with the table has at
// least one condition in each entry, and what the keys test is not traced); a group without the table keeps the
// source's value.
static uint16_t chunk_condition(const uint8_t *src, size_t n, uint32_t B) {
    uint16_t cond = 0;
    uint32_t ct = in(n, (uint64_t)B + 88, 4) ? rd32(src + B + 88) : 0;
    if (ct && in(n, (uint64_t)B + ct, 8)) {
        uint32_t eo = rd32(src + B + ct), en = rd32(src + B + ct + 4), best = UINT32_MAX;
        if (en && en < 0x10000 && in(n, (uint64_t)B + eo, (uint64_t)en * 8))
            for (uint32_t e = 0; e < en; e++)
                if (rd32(src + B + eo + 8 * (size_t)e + 4) < best) {
                    best = rd32(src + B + eo + 8 * (size_t)e + 4);
                    cond = (uint16_t)(e + 1);
                }
    }
    return cond;
}

// The models' part of the chunk (see the top comment), for used_sets; ok 0 when it is outside the chunk (the twins
// then keep the source's lists whole).
typedef struct {
    int ok;
    size_t n;
    uint32_t mo, ml, mc, mh, al, ac, tl, tn, vl, vn;
    uint32_t *model_seen, *mat_seen, stamp;   // the call (stamp) that last read each model and material
    uint64_t steps;                           // LODs, meshes and references read so far (LIST_STEPS)
} Models;

// The vertex data (vd) and textures (tex) the models of props (distinct prop numbers) use, every LOD, as bit sets over
// the map's numbers. Each model and material is read once a call. 0 when any of it is outside the chunk or past a
// limit: the twin then keeps the source's lists whole.
static int used_sets(const uint8_t *src, uint32_t B, const uint32_t *props, int np, Models *M, uint8_t *vd,
                     uint8_t *tex) {
    if (!M->ok) return 0;
    const uint8_t *w = src + B;
    uint32_t nprops = rd32(w + 4), prop_off = rd32(w + 8), lods = rd32(w + 12), lod_off = rd32(w + 16);
    M->stamp++;
    for (int k = 0; k < np; k++) {
        if (props[k] >= nprops) return 0;
        uint32_t lb = rd32(src + B + prop_off + 8 * (size_t)props[k]) & 0x0fffffff;
        uint32_t lc = rd32(src + B + prop_off + 8 * (size_t)props[k] + 4);
        if (lb > lods || lc > lods - lb || lc > MAX_LODS) return 0;
        for (uint32_t l = 0; l < lc; l++) {
            if (++M->steps > LIST_STEPS) return 0;
            uint32_t model = rd32(src + B + lod_off + 36 * (size_t)(lb + l) + 32) & 0xffffff;
            if (model >= M->mc || model >= M->vn || rd32(src + M->vl + 4 * (size_t)model) >= SET_BITS) return 0;
            set_bit(vd, rd32(src + M->vl + 4 * (size_t)model));
            if (M->model_seen[model] == M->stamp) continue;
            M->model_seen[model] = M->stamp;
            const uint8_t *md = src + M->mo + M->ml + 68 * (size_t)model;
            uint32_t meshes = rd32(md), count = rd32(md + 4);
            if (count > MAX_MESHES || !in(M->n, (uint64_t)M->mo + meshes, (uint64_t)count * 64)) return 0;
            for (uint32_t j = 0; j < count; j++) {
                if (++M->steps > LIST_STEPS) return 0;
                const uint8_t *me = src + M->mo + meshes + 64 * (size_t)j;
                uint32_t mat = (uint32_t)(me[20] | me[21] << 8);
                if (mat >= M->ac) return 0;
                if (M->mat_seen[mat] == M->stamp) continue;
                M->mat_seen[mat] = M->stamp;
                const uint8_t *ma = src + M->mh + M->al + 136 * (size_t)mat;
                uint32_t ro = rd32(ma + 60), rc = rd32(ma + 64);
                if (rc > MAX_REFS || !in(M->n, (uint64_t)M->mh + ro, (uint64_t)rc * 4)) return 0;
                for (uint32_t r = 0; r < rc; r++) {
                    if (++M->steps > LIST_STEPS) return 0;
                    const uint8_t *re = src + M->mh + ro + 4 * (size_t)r;
                    uint32_t t = (uint32_t)(re[0] | re[1] << 8);
                    if (t >= M->tn) return 0;
                    uint32_t g = rd32(src + M->tl + 8 * (size_t)t + 4) & 0xffff;
                    if (g != 0xffff) set_bit(tex, g);
                }
            }
        }
    }
    return 1;
}

// row vector v times the turn-and-scale matrix (about +y)
static void turn(const double v[3], double c, double s, double k, double o[3]) {   // o may be v
    double x = v[0], y = v[1], z = v[2];
    o[0] = (x * c + z * s) * k;
    o[1] = y * k;
    o[2] = (-x * s + z * c) * k;
}

// The matrix of placement p's copy of source instance s (as stored: each value rounded to float), turned by the yaw's
// cosine c and sine sn and scaled; with base, its lowest point (the lowest corner of LOD 0's model box, turned) at
// p->pos[1]. map_place_group has checked that the prop's LOD and model are inside the chunk.
static void copy_matrix(const uint8_t *src, uint32_t B, const MapPlace *p, const uint8_t *s, double c, double sn,
                        double m[16]) {
    for (int i = 0; i < 16; i++) m[i] = rdf(s + 4 * i);
    for (int i = 0; i < 3; i++) turn(m + 4 * i, c, sn, p->scale, m + 4 * i);
    double y = p->pos[1];
    if (p->base) {
        uint32_t prop_off = rd32(src + B + 8), lod_off = rd32(src + B + 16);
        uint32_t lb = rd32(src + B + prop_off + 8 * (size_t)p->prop) & 0x0fffffff;
        uint32_t model = rd32(src + B + lod_off + 36 * (size_t)lb + 32) & 0xffffff;
        uint32_t mo = rd32(src + 12);
        const uint8_t *md = src + mo + rd32(src + mo + 24) + 68 * (size_t)model;
        double mx[3] = {rdf(md + 12), rdf(md + 16), rdf(md + 20)}, mn[3] = {rdf(md + 24), rdf(md + 28), rdf(md + 32)};
        double low = INFINITY;
        for (int cc = 0; cc < 8; cc++) {
            double h = 0;
            for (int i = 0; i < 3; i++) h += ((cc >> i) & 1 ? mx[i] : mn[i]) * m[4 * i + 1];
            if (h < low) low = h;
        }
        y -= low;
    }
    m[12] = p->pos[0];
    m[13] = y;
    m[14] = p->pos[2];
    for (int i = 0; i < 16; i++) m[i] = (float)m[i];
}


int map_place_group(const uint8_t *src, size_t n, const MapPlace *pl, int np, uint8_t *left, uint8_t **out,
                    size_t *out_n, float lo[3], float hi[3], char *why, size_t why_cap) {
    int ret = 0;
#define FAIL(...)                                  \
    do {                                           \
        snprintf(why, why_cap, __VA_ARGS__);       \
        goto done;                                 \
    } while (0)
#define NOMEM()                                    \
    do {                                           \
        snprintf(why, why_cap, "out of memory");   \
        ret = -1;                                  \
        goto done;                                 \
    } while (0)
    Buf b = {0};
    uint32_t *first_si = NULL; // per prop number: its first instance in the group (UINT32_MAX none)
    uint32_t *dof = NULL;      // per prop number: its place in dprops (UINT32_MAX not placed)
    int *kept = NULL;          // the placements made, in line order (kept[0..nk))
    uint8_t *need = NULL;      // per source instance: a placement copies it
    float *leaf = NULL;        // per source instance: its leaf's radius and draw value
    uint32_t *dprops = NULL;   // the distinct props placed, in order of first placement
    uint32_t *sub = NULL;      // a twin's share of them
    int *pk = NULL, *pk_at = NULL, *pk_to = NULL;   // prop d's placements: pk[pk_at[d] .. pk_at[d + 1]) (into kept)
    double *spot = NULL;       // per kept placement: the stored position xyz, then cos and sin of its turn
    float *leaf_dv = NULL;     // per kept placement: its leaf's draw value
    double *twins = NULL;      // per source stream box: the low and high corners its twin covers, and 1 once used
    uint8_t *sets = NULL;      // a twin's placed models' vertex data and textures (used_sets)
    float *sph = NULL;         // per kept placement: its leaf's center and radius
    Models M = {0};
    size_t ntw = 0;
    int nk = 0, nd = 0;
    *out = NULL;
    if (np < 0) FAIL("no placements");
    if (n < 28 || !in(n, rd32(src + 24), 80)) FAIL("not a prop group chunk");
    const uint32_t B = rd32(src + 24);
    const uint8_t *w = src + B;
    uint32_t props = rd32(w + 4), prop_off = rd32(w + 8), lods = rd32(w + 12), lod_off = rd32(w + 16);
    uint32_t ic = rd32(w + 20), io = rd32(w + 24), cnt = rd32(w + 36), noff = rd32(w + 40), top = rd32(w + 44);
    uint32_t st = rd32(w + 76);
    if (!in(n, (uint64_t)B + io, (uint64_t)ic * REC) || !in(n, (uint64_t)B + noff, (uint64_t)cnt * NODE) || top > cnt ||
        !in(n, (uint64_t)B + st, 28) || !in(n, (uint64_t)B + prop_off, (uint64_t)props * 8) ||
        !in(n, (uint64_t)B + lod_off, (uint64_t)lods * 36) || ic > MAX_INSTANCES || cnt > 0xffff)
        FAIL("a prop group chunk this build doesn't read");
    uint64_t listed = 0;
    for (uint32_t j = 0; j < cnt; j++) listed += rd32(src + B + noff + (size_t)NODE * j + 28) >> 16;
    if (listed > MAX_INSTANCES) FAIL("a prop group chunk this build doesn't read");
    if (np > 0x7fffffff / REC) FAIL("too many instances");
    uint16_t cond = chunk_condition(src, n, B);
    const uint8_t *T = src + B + st;
    uint32_t a_off = rd32(T), a_n = rd32(T + 4), b_off = rd32(T + 8), b_n = rd32(T + 12), c_off = rd32(T + 16),
             c_n = rd32(T + 20);
    if (!in(n, (uint64_t)B + c_off, (uint64_t)c_n * BOX) || !in(n, (uint64_t)B + a_off, (uint64_t)a_n * 2) ||
        !in(n, (uint64_t)B + b_off, (uint64_t)b_n * 2) || c_n > MAX_BOXES)
        FAIL("a stream table this build doesn't read");
    for (uint32_t i = 0; i < c_n; i++) {   // every box's lists inside the chunk (they are copied for twins)
        const uint8_t *x = src + B + c_off + (size_t)BOX * i;
        int ok = in(n, (uint64_t)B + rd32(x + 28), (uint64_t)(rd32(x + 36) >> 16) * 2) &&
                 in(n, (uint64_t)B + rd32(x + 32), (uint64_t)(rd32(x + 40) & 0xffff) * 2);
        for (int q = 0; q < 6; q++) ok &= fine(rdf(x + 4 * q));
        if (!ok) FAIL("a stream box this build doesn't read");
    }
    // the models' part, for cutting the twins' lists (used_sets)
    M.n = n;
    M.mo = rd32(src + 12), M.mh = rd32(src + 16), M.tl = rd32(src + 32), M.tn = rd32(src + 36);
    M.vl = rd32(src + 40), M.vn = rd32(src + 44);
    if (in(n, M.mo, 32) && in(n, M.mh, 8) && in(n, M.tl, (uint64_t)M.tn * 8) && in(n, M.vl, (uint64_t)M.vn * 4)) {
        M.ml = rd32(src + M.mo + 24), M.mc = rd32(src + M.mo + 28);
        M.al = rd32(src + M.mh), M.ac = rd32(src + M.mh + 4);
        M.ok = in(n, (uint64_t)M.mo + M.ml, (uint64_t)M.mc * 68) && in(n, (uint64_t)M.mh + M.al, (uint64_t)M.ac * 136);
    }
    if (M.ok) {
        M.model_seen = calloc(M.mc ? M.mc : 1, sizeof *M.model_seen);
        M.mat_seen = calloc(M.ac ? M.ac : 1, sizeof *M.mat_seen);
        if (!M.model_seen || !M.mat_seen) NOMEM();
    }
    size_t np1 = (size_t)(np ? np : 1);
    first_si = malloc(sizeof *first_si * 65536);
    dof = malloc(sizeof *dof * 65536);
    kept = malloc(sizeof *kept * np1);
    need = calloc(ic ? ic : 1, 1);
    leaf = malloc(sizeof *leaf * 2 * (ic ? ic : 1));
    dprops = malloc(sizeof *dprops * np1);
    sub = malloc(sizeof *sub * np1);
    pk = malloc(sizeof *pk * np1);
    pk_at = calloc(np1 + 1, sizeof *pk_at);
    pk_to = malloc(sizeof *pk_to * np1);
    spot = malloc(sizeof *spot * 5 * np1);
    leaf_dv = malloc(sizeof *leaf_dv * np1);
    sph = malloc(sizeof *sph * 4 * np1);
    twins = calloc(7 * (size_t)(c_n ? c_n : 1), sizeof *twins);
    sets = malloc(2 * SET_BITS / 8);
    if (!first_si || !dof || !kept || !need || !leaf || !dprops || !sub || !pk || !pk_at || !pk_to || !spot ||
        !leaf_dv || !sph || !twins || !sets)
        NOMEM();
    for (uint32_t i = 0; i < 65536; i++) first_si[i] = dof[i] = UINT32_MAX;
    for (uint32_t i = ic; i-- > 0;) {   // backwards, so each prop's first instance is the one that stays
        const uint8_t *s = src + B + io + (size_t)REC * i;
        first_si[s[92] | s[93] << 8] = i;
    }
    // which placements can be made, each on its own
    for (int k = 0; k < np; k++) {
        const MapPlace *p = &pl[k];
        uint32_t si = p->prop < props && p->prop < 65536 ? first_si[p->prop] : UINT32_MAX;
        int code = 0;
        if (si == UINT32_MAX) code = MAP_PLACE_NO_INSTANCE;
        else if (!(p->scale > 0.001f && p->scale < 1000.0f) || !isfinite(p->pos[0]) || !isfinite(p->pos[1]) ||
                 !isfinite(p->pos[2]) || !isfinite(p->yaw))
            code = MAP_PLACE_OUT_OF_RANGE;
        else
            for (int q = 0; q < 23; q++)   // matrix, position, center, radius
                if (!fine(rdf(src + B + io + (size_t)REC * si + 4 * q))) code = MAP_PLACE_SOURCE_NUMBERS;
        if (!code && p->base) {   // the model whose box gives the lowest point: LOD 0's
            uint32_t lb = rd32(src + B + prop_off + 8 * (size_t)p->prop) & 0x0fffffff;
            uint32_t mo = rd32(src + 12), mok = in(n, mo, 32);
            uint32_t mlist = mok ? rd32(src + mo + 24) : 0, mcount = mok ? rd32(src + mo + 28) : 0;
            uint32_t model = lb < lods ? rd32(src + B + lod_off + 36 * (size_t)lb + 32) & 0xffffff : 0;
            if (lb >= lods) code = MAP_PLACE_LOD_OUTSIDE;
            else if (model >= mcount || !in(n, (uint64_t)mo + mlist + 68ull * model, 68))
                code = MAP_PLACE_MODEL_OUTSIDE;
            else
                for (int q = 0; q < 6; q++)
                    if (!fine(rdf(src + mo + mlist + 68 * (size_t)model + 12 + 4 * q))) code = MAP_PLACE_SOURCE_NUMBERS;
        }
        if (left) left[k] = (uint8_t)code;
        if (code) continue;
        kept[nk++] = k;
        need[si] = 1;
    }
    // each copied instance's leaf (the smallest node listing it, the first of equals) gives its draw distance: one
    // pass over the nodes
    for (uint32_t i = 0; i < ic; i++) leaf[2 * i] = INFINITY, leaf[2 * i + 1] = 290000.0f;
    for (uint32_t j = 0; j < cnt; j++) {
        const uint8_t *nd = src + B + noff + (size_t)NODE * j;
        uint32_t ni = rd32(nd + 28) >> 16, ids = rd32(nd + 24);
        if (!ni || !in(n, (uint64_t)B + ids, (uint64_t)ni * 4)) continue;
        float r = rdf(nd + 12);
        for (uint32_t q = 0; q < ni; q++) {
            uint32_t id = rd32(src + B + ids + 4 * (size_t)q);
            if (id < ic && need[id] && r < leaf[2 * id]) leaf[2 * id] = r, leaf[2 * id + 1] = rdf(nd + 16);
        }
    }
    int nk2 = 0;   // a placement whose leaf's draw value can't be used is left out too
    for (int q = 0; q < nk; q++) {
        double dv = leaf[2 * first_si[pl[kept[q]].prop] + 1];
        if (isfinite(dv) && dv >= 0 && dv <= SRC_LIMIT) kept[nk2++] = kept[q];
        else if (left) left[kept[q]] = MAP_PLACE_SOURCE_NUMBERS;
    }
    nk = nk2;
    // the distinct props placed, and each one's placements
    for (int q = 0; q < nk; q++) {
        uint32_t pr = pl[kept[q]].prop;
        if (dof[pr] == UINT32_MAX) dof[pr] = (uint32_t)nd, dprops[nd++] = pr;
        pk_at[dof[pr] + 1]++;
    }
    for (int d = 0; d < nd; d++) pk_at[d + 1] += pk_at[d], pk_to[d] = pk_at[d];
    for (int q = 0; q < nk; q++) pk[pk_to[dof[pl[kept[q]].prop]]++] = q;
    if (!put(&b, src, n, 1, NULL)) NOMEM();
    // the instances: the placed ones only
    size_t new_io;
    if (!put(&b, NULL, (size_t)nk * REC, 16, &new_io)) NOMEM();
    float L[3] = {INFINITY, INFINITY, INFINITY}, H[3] = {-INFINITY, -INFINITY, -INFINITY};
    for (int q = 0; q < nk; q++) {
        const MapPlace *p = &pl[kept[q]];
        uint32_t si = first_si[p->prop];
        const uint8_t *s = src + B + io + (size_t)REC * si;
        uint8_t *r = b.d + new_io + (size_t)REC * (uint32_t)q;
        memcpy(r, s, REC);
        // +96: zero in almost every game instance, a small number in a few (an id the game's scripts may show or
        // hide that instance by); a placed copy is an instance of its own, so it has none. The u32 clears +98 too:
        // the u16 word 20's list names instances by (see below), which a copy isn't in.
        wr32(r + 96, 0);
        if (cond) memcpy(r + 102, &cond, 2);
        double a = (double)p->yaw * 3.14159265358979323846 / 180.0, c = cos(a), sn = sin(a), K = p->scale;
        double m[16];
        copy_matrix(src, B, p, s, c, sn, m);   // as stored: the rest is worked out from these
        for (int i = 0; i < 16; i++) wrf(r + 4 * i, (float)m[i]);
        for (int i = 0; i < 3; i++) wrf(r + 64 + 4 * i, (float)m[12 + i]);
        double p0[3], d0[3], d1[3];
        for (int i = 0; i < 3; i++) p0[i] = rdf(s + 64 + 4 * i), d0[i] = rdf(s + 76 + 4 * i) - p0[i];
        turn(d0, c, sn, K, d1);
        float rad = (float)(rdf(s + 88) * K);
        for (int i = 0; i < 3; i++) {
            float ce = (float)(m[12 + i] + d1[i]);
            wrf(r + 76 + 4 * i, ce);
            if (ce - rad < L[i]) L[i] = ce - rad;
            if (ce + rad > H[i]) H[i] = ce + rad;
        }
        wrf(r + 88, rad);
        leaf_dv[q] = (float)(leaf[2 * si + 1] * K * K);
        double *sp = spot + 5 * (size_t)q;
        sp[0] = m[12], sp[1] = m[13], sp[2] = m[14], sp[3] = c, sp[4] = sn;
    }
    // the stream boxes holding a copied instance, moved to each of its placements (turned with it); the site's twin
    // of a box is the one box covering every placement's copy of it, so the table stays as small as the source's
    for (uint32_t i = 0; i < c_n; i++) {
        const uint8_t *x = src + B + c_off + (size_t)BOX * i;
        double *u = twins + 7 * (size_t)i;
        for (int d = 0; d < nd; d++) {
            const uint8_t *s = src + B + io + (size_t)REC * first_si[dprops[d]];
            if (!in_box(s, x)) continue;
            if (!u[6]) {
                for (int q = 0; q < 3; q++) u[q] = INFINITY, u[3 + q] = -INFINITY;
                u[6] = 1;
                ntw++;
            }
            double off[3], e[3] = {rdf(x + 12), rdf(x + 16), rdf(x + 20)};
            for (int q = 0; q < 3; q++) off[q] = (double)rdf(x + 4 * q) - rdf(s + 64 + 4 * q);   // in double
            for (int j = pk_at[d]; j < pk_at[d + 1]; j++) {
                const double *sp = spot + 5 * (size_t)pk[j];
                double o2[3], ce[3], re[3], c = sp[3], sn = sp[4];
                turn(off, c, sn, 1.0, o2);
                for (int q = 0; q < 3; q++) ce[q] = sp[q] + o2[q];
                re[0] = fabs(c) * e[0] + fabs(sn) * e[2];
                re[1] = e[1];
                re[2] = fabs(sn) * e[0] + fabs(c) * e[2];
                for (int q = 0; q < 3; q++) {
                    if (ce[q] - re[q] < u[q]) u[q] = ce[q] - re[q];
                    if (ce[q] + re[q] > u[3 + q]) u[3 + q] = ce[q] + re[q];
                }
            }
        }
    }
    for (int k = 0; k < nk; k++) memcpy(sph + 4 * (size_t)k, b.d + new_io + (size_t)REC * (uint32_t)k + 76, 16);
    size_t nodes_at;
    int total, top_n, tr = render_tree(&b, B, sph, leaf_dv, nk, &nodes_at, &total, &top_n);
    if (!tr) NOMEM();
    if (tr < 0) FAIL("too many render nodes");
    // stream table: the twins only, in the source's box order, each with its own copy of the source box's two lists,
    // cut to the entries the placed props' models use (a source box lists a whole district's data)
    size_t boxes_at, table_at;
    if (!put(&b, NULL, ntw * BOX, 4, &boxes_at)) NOMEM();
    for (uint32_t i = 0, k = 0; i < c_n; i++) {
        const double *u = twins + 7 * (size_t)i;
        if (!u[6]) continue;
        const uint8_t *x = src + B + c_off + (size_t)BOX * i;
        uint8_t t[BOX];
        memcpy(t, x, BOX);
        for (int q = 0; q < 3; q++) {
            wrf(t + 4 * q, (float)((u[q] + u[3 + q]) / 2));
            wrf(t + 12 + 4 * q, (float)((u[3 + q] - u[q]) / 2));
        }
        size_t l1, l2;
        uint32_t n1 = rd32(t + 36) >> 16, n2 = rd32(t + 40) & 0xffff, o1 = rd32(t + 28), o2 = rd32(t + 32);
        if (!put(&b, src + B + o1, (size_t)n1 * 2, 4, &l1) || !put(&b, src + B + o2, (size_t)n2 * 2, 4, &l2)) NOMEM();
        // the props whose copied instance this box holds (the same test that made the twin)
        int ns = 0;
        for (int d = 0; d < nd; d++)
            if (in_box(src + B + io + (size_t)REC * first_si[dprops[d]], x)) sub[ns++] = dprops[d];
        memset(sets, 0, 2 * SET_BITS / 8);
        if (used_sets(src, B, sub, ns, &M, sets, sets + SET_BITS / 8)) {
            uint32_t k1 = 0, k2 = 0;
            for (uint32_t j = 0; j < n1; j++) {
                uint32_t v = (uint32_t)(b.d[l1 + 2 * j] | b.d[l1 + 2 * j + 1] << 8);
                if (v < a_n && has_bit(sets, (uint32_t)(src[B + a_off + 2 * v] | src[B + a_off + 2 * v + 1] << 8)))
                    memmove(b.d + l1 + 2 * k1++, b.d + l1 + 2 * j, 2);
            }
            for (uint32_t j = 0; j < n2; j++) {
                uint32_t v = (uint32_t)(b.d[l2 + 2 * j] | b.d[l2 + 2 * j + 1] << 8);
                if (v < b_n && has_bit(sets + SET_BITS / 8, (uint32_t)(src[B + b_off + 2 * v] | src[B + b_off + 2 * v + 1] << 8)))
                    memmove(b.d + l2 + 2 * k2++, b.d + l2 + 2 * j, 2);
            }
            memset(b.d + l1 + 2 * k1, 0, 2 * (size_t)(n1 - k1));
            memset(b.d + l2 + 2 * k2, 0, 2 * (size_t)(n2 - k2));
            wr32(t + 36, k1 << 16 | (rd32(t + 36) & 0xffff));
            wr32(t + 40, (rd32(t + 40) & 0xffff0000u) | k2);
            n1 = k1;
            n2 = k2;
        }
        wr32(t + 28, n1 ? (uint32_t)(l1 - B) : a_off);
        wr32(t + 32, n2 ? (uint32_t)(l2 - B) : b_off);
        memcpy(b.d + boxes_at + (size_t)BOX * k++, t, BOX);
    }
    uint8_t tab[28];
    wr32(tab, a_off);
    wr32(tab + 4, a_n);
    wr32(tab + 8, b_off);
    wr32(tab + 12, b_n);
    wr32(tab + 16, (uint32_t)(boxes_at - B));
    wr32(tab + 20, (uint32_t)ntw);
    wr32(tab + 24, (uint32_t)ntw);
    if (!put(&b, tab, 28, 4, &table_at) || !put(&b, NULL, 0, 16, NULL)) NOMEM();
    if (b.n > 0xffffffffu) FAIL("the chunk would pass 4 GB");
    uint8_t *W = b.d + B;
    wr32(W + 20, (uint32_t)nk);
    wr32(W + 24, (uint32_t)(new_io - B));
    wr32(W + 36, (uint32_t)total);
    wr32(W + 40, (uint32_t)(nodes_at - B));
    wr32(W + 44, (uint32_t)top_n);
    static const int words[] = {7, 8, 15, 16, 17, 18};   // the group's other lists name its own instances: none here
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) wr32(W + 4 * words[i], 0);
    // word 20: a list of the group's instances (by number, the ones with a u16 at +98) and a kind each; a copy's
    // numbers would point past its instances and crash the game as the group loads
    if (in(n, (uint64_t)B + 80, 4)) wr32(W + 80, 0);
    // word 14: the stream table's offset in most groups, something not traced in others; changed only where it is
    // the table too
    if (rd32(W + 56) == rd32(W + 76)) wr32(W + 56, (uint32_t)(table_at - B));
    wr32(W + 76, (uint32_t)(table_at - B));
    memcpy(lo, L, sizeof L);
    memcpy(hi, H, sizeof H);
    *out = b.d;
    *out_n = b.n;
    b.d = NULL;
    ret = 1;
done:
    free(b.d);
    free(first_si);
    free(dof);
    free(kept);
    free(need);
    free(leaf);
    free(dprops);
    free(sub);
    free(pk);
    free(pk_at);
    free(pk_to);
    free(spot);
    free(leaf_dv);
    free(twins);
    free(sets);
    free(sph);
    free(M.model_seen);
    free(M.mat_seen);
    return ret;
#undef FAIL
#undef NOMEM
}

int map_place_source(const uint8_t *src, size_t n, const MapPlace *p, MapPlaceSource *s) {
    memset(s, 0, sizeof *s);
    if (n < 28 || !in(n, rd32(src + 24), 80)) return 0;
    const uint32_t B = rd32(src + 24);
    uint32_t ic = rd32(src + B + 20), io = rd32(src + B + 24);
    if (ic > MAX_INSTANCES || !in(n, (uint64_t)B + io, (uint64_t)ic * REC)) return 0;
    const uint8_t *s0 = NULL;
    for (uint32_t i = 0; i < ic && !s0; i++) {   // the prop's first instance: the one a placement copies
        const uint8_t *r = src + B + io + (size_t)REC * i;
        if ((uint32_t)(r[92] | r[93] << 8) == p->prop) s0 = r;
    }
    if (!s0) return 0;
    double a = (double)p->yaw * 3.14159265358979323846 / 180.0, m[16];
    copy_matrix(src, B, p, s0, cos(a), sin(a), m);
    for (int i = 0; i < 3; i++) {
        s->at[i] = (float)m[12 + i];
        s->from[i] = rdf(s0 + 64 + 4 * i);
        s->sphere[i] = rdf(s0 + 76 + 4 * i);
    }
    s->sphere[3] = rdf(s0 + 88);
    // the instances of other props at the same spot (their models share the origin; their collision is told apart by
    // bounds, runtime/map_place_coli.c)
    for (uint32_t i = 0; i < ic; i++) {
        const uint8_t *r = src + B + io + (size_t)REC * i;
        double d2 = 0;
        for (int q = 0; q < 3; q++) {
            double d = (double)rdf(r + 64 + 4 * q) - s->from[q];
            d2 += d * d;
        }
        if ((uint32_t)(r[92] | r[93] << 8) == p->prop || !(d2 <= MAP_PLACE_SAME_SPOT * MAP_PLACE_SAME_SPOT)) continue;
        if (s->nothers % 64 == 0) {
            float *q = realloc(s->others, sizeof *q * 4 * (size_t)(s->nothers + 64));
            if (!q) {
                free(s->others);
                s->others = NULL;
                return -1;
            }
            s->others = q;
        }
        for (int q = 0; q < 4; q++) s->others[4 * s->nothers + q] = rdf(r + 76 + 4 * q);
        s->nothers++;
    }
    return 1;
}
