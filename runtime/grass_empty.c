// Grass empty blocks, on above Grass distance 1 (at 1 the game's own path runs). The fine grass loader (main+0x996150)
// gives every 10 m slot in range that no density polygon of the layer reaches an empty marker cell of 96 bytes, so it
// does not test the slot again; a layer with no grass nearby fills its whole range with them (recomp/grass_empty.py).
// Here the first slot of a 40 m block runs the game's polygon test with the block's bounds: both the loop's box filter
// (registers s15, s10, s9, s8, which the hooks load from the loader) and its two callees read loader +0x88..+0x94. When
// nothing reaches the block, that slot and the block's other 15 skip the marker (and the 15 the test); the next walk
// finds them unmarked and skips them again from the cache. When something does, the slot's own bounds go back and the
// game's test runs again on them. A polygon that reaches no part of a block can't reach a slot inside it, so a skipped
// slot is one the game would have left empty; a slot that is not inside its block (the slots are 10 m on the same grid,
// so none should be) takes the game's path.
//
// The loader's fields used: +0x60 the polygon list, +0x68 its count, +0x70 the layer's polygon mask, +0x88..+0x94 the
// bounds the polygon tests read (x min, z min, x max, z max), +0xa0 / +0xa4 the slot's center. A block is known by the
// loader, the list, count and mask and its grid position. The game edits the polygon list in place, so the blocks are
// forgotten whenever it adds polygons (it then resets every layer's last pass: the hook at main+0x993a60) and when the
// grass ranges change (runtime/grass.c), and when a loader is set up (the hook at main+0x9935d0). The fine loader has a
// second caller (main+0x992e44, another grass system), so the probe state is per thread and the shared cache is read
// and written under a spin lock; a probe records its result only while its entry still holds its block. Two blocks that
// share an entry push each other out, which costs one more probe when the first comes back, never grass.
#include "grass_empty.h"
#include "host.h"
#include <math.h>
#include <stdint.h>
#include <string.h>

enum { BLOCK = 40, CACHE_BITS = 13, UNKNOWN = 0, EMPTY = 1, FILLED = 2 };
typedef struct { uint64_t loader, polys; uint32_t count, mask; int32_t bx, bz; uint32_t state; } Block;
static Block blocks[1u << CACHE_BITS];
static unsigned resets, resets_seen;
static int lock_word;

static _Thread_local struct { int active; Block *b, key; float bounds[4]; } probe;

static void lock(void) {
    while (__atomic_exchange_n(&lock_word, 1, __ATOMIC_ACQUIRE))
        while (__atomic_load_n(&lock_word, __ATOMIC_RELAXED)) {}
}
static void unlock(void) { __atomic_store_n(&lock_word, 0, __ATOMIC_RELEASE); }
static int same_block(const Block *a, const Block *b) {
    return a->loader == b->loader && a->polys == b->polys && a->count == b->count && a->mask == b->mask &&
           a->bx == b->bx && a->bz == b->bz;
}

static float f32(uint64_t a) { float f; memcpy(&f, (const void *)(uintptr_t)a, 4); return f; }
static uint32_t u32(uint64_t a) { uint32_t v; memcpy(&v, (const void *)(uintptr_t)a, 4); return v; }
static uint64_t u64(uint64_t a) { uint64_t v; memcpy(&v, (const void *)(uintptr_t)a, 8); return v; }

void grass_empty_reset(void) { __atomic_add_fetch(&resets, 1, __ATOMIC_RELEASE); }

int grass_empty_block(uint64_t L) {
    probe.active = 0;
    if (!(rt_grass_scale() > 1.0f)) return 0;
    int32_t bx = (int32_t)floorf(f32(L + 0xa0) / BLOCK), bz = (int32_t)floorf(f32(L + 0xa4) / BLOCK);
    Block key = {L, u64(L + 0x60), u32(L + 0x68), u32(L + 0x70), bx, bz, UNKNOWN};
    uint64_t h = L ^ key.polys ^ ((uint64_t)key.mask << 32) ^ key.count * 0x9e3779b97f4a7c15ull ^
                 (uint64_t)(uint32_t)bx * 0x85ebca6bull ^ (uint64_t)(uint32_t)bz * 0xc2b2ae35ull;
    h ^= h >> 29;
    Block *b = &blocks[(h * 0x9e3779b97f4a7c15ull) >> (64 - CACHE_BITS)];
    float slot[4], blk[4] = {(float)bx * BLOCK, (float)bz * BLOCK, (float)(bx + 1) * BLOCK, (float)(bz + 1) * BLOCK};
    memcpy(slot, (const void *)(uintptr_t)(L + 0x88), sizeof slot);
    lock();
    unsigned r = __atomic_load_n(&resets, __ATOMIC_ACQUIRE);
    if (r != resets_seen) memset(blocks, 0, sizeof blocks), resets_seen = r;
    uint32_t state = same_block(b, &key) ? b->state : UNKNOWN;
    int inside = slot[0] >= blk[0] && slot[1] >= blk[1] && slot[2] <= blk[2] && slot[3] <= blk[3];
    if (state == UNKNOWN && inside) *b = key;
    unlock();
    if (!inside) return 0;
    if (state != UNKNOWN) return state == EMPTY ? 2 : 0;
    probe.key = key;
    memcpy(probe.bounds, slot, sizeof slot);
    memcpy((void *)(uintptr_t)(L + 0x88), blk, sizeof blk);
    probe.active = 1, probe.b = b;
    return 1;
}

static int probe_end(uint64_t L, uint32_t state) {
    if (!probe.active) return 0;
    probe.active = 0;
    lock();
    if (same_block(probe.b, &probe.key)) probe.b->state = state;   // unless a reset or another block took the entry
    unlock();
    memcpy((void *)(uintptr_t)(L + 0x88), probe.bounds, sizeof probe.bounds);
    return 1;
}

int grass_empty_hit(uint64_t L) { return probe_end(L, FILLED); }

int grass_empty_miss(uint64_t L) { return probe_end(L, EMPTY); }
