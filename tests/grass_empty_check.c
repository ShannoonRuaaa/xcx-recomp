// runtime/grass_empty.c on a made-up fine grass loader (tests/grass_empty_test.py). Guest addresses are host
// addresses, so the loader is a host buffer: +0x60 the polygon list, +0x68 its count, +0x70 the mask, +0x88..+0x94 the
// slot's bounds, +0xa0 / +0xa4 the slot's center. The grass scale is stood in for.
#include <stdio.h>
#include <string.h>

static float scale = 3.0f;
float rt_grass_scale(void) { return scale; }

#include "grass_empty.c"

static int failures, checks;
#define CHECK(c, what) do { checks++; if (!(c)) { failures++; printf("FAIL: %s\n", what); } } while (0)

static _Alignas(16) unsigned char loader[0x100];
static int polygons[4];
#define L ((uint64_t)(uintptr_t)loader)

// The loader as the game leaves it at the hooked site: the slot of the 10 m grid around (x, z).
static void slot(float x, float z) {
    float c[2] = {x, z}, b[4] = {x - 5, z - 5, x + 5, z + 5};
    memcpy(loader + 0xa0, c, sizeof c);
    memcpy(loader + 0x88, b, sizeof b);
}
static int bounds_are(float x0, float z0, float x1, float z1) {
    float b[4], want[4] = {x0, z0, x1, z1};
    memcpy(b, loader + 0x88, sizeof b);
    return !memcmp(b, want, sizeof b);
}

int main(void) {
    uint64_t list = (uint64_t)(uintptr_t)polygons;
    uint32_t count = 3, mask = 0x5;
    memcpy(loader + 0x60, &list, 8), memcpy(loader + 0x68, &count, 4), memcpy(loader + 0x70, &mask, 4);

    scale = 1.0f;   // Original: the game's path, nothing written
    slot(45, 45);
    CHECK(grass_empty_block(L) == 0 && bounds_are(40, 40, 50, 50), "at 1 nothing is probed or written");
    CHECK(grass_empty_miss(L) == 0 && grass_empty_hit(L) == 0, "at 1 hit and miss do nothing");
    scale = 3.0f;

    // A block no polygon reaches: the first slot probes it, the other 15 skip.
    slot(45, 45);
    CHECK(grass_empty_block(L) == 1 && bounds_are(40, 40, 80, 80), "the first slot probes its 40 m block");
    CHECK(grass_empty_miss(L) == 1 && bounds_are(40, 40, 50, 50), "a miss puts the slot's bounds back (and skips)");
    slot(45, 45);
    CHECK(grass_empty_block(L) == 2, "the probing slot skips on the next walk too");
    int skipped = 0;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            if (!i && !j) continue;
            slot(45 + 10 * i, 45 + 10 * j);
            skipped += grass_empty_block(L) == 2;
        }
    CHECK(skipped == 15, "the block's other 15 slots skip");
    slot(85, 45);
    CHECK(grass_empty_block(L) == 1, "the next block is probed");
    CHECK(grass_empty_hit(L) == 1 && bounds_are(80, 40, 90, 50), "a hit puts the slot's bounds back for the rerun");
    CHECK(grass_empty_miss(L) == 0, "the rerun's own result is the game's");
    slot(95, 55);
    CHECK(grass_empty_block(L) == 0, "a block a polygon reaches sends its slots down the game's path");

    // Negative coordinates: blocks by floor, so -40..0 is one block.
    slot(-5, -35);
    CHECK(grass_empty_block(L) == 1 && bounds_are(-40, -40, 0, 0), "a block below zero is -40..0");
    grass_empty_miss(L);
    slot(-35, -5);
    CHECK(grass_empty_block(L) == 2, "and its other slots skip");

    // What forgets a block: a reset (new polygons, new ranges), another list count, another mask, another loader.
    grass_empty_reset();
    slot(55, 55);
    CHECK(grass_empty_block(L) == 1, "after a reset the block is probed again");
    grass_empty_miss(L);
    count = 4, memcpy(loader + 0x68, &count, 4);
    CHECK(grass_empty_block(L) == 1, "another polygon count is another block");
    grass_empty_miss(L);
    mask = 0x6, memcpy(loader + 0x70, &mask, 4);
    CHECK(grass_empty_block(L) == 1, "another layer mask is another block");
    grass_empty_miss(L);
    CHECK(grass_empty_block(L) == 2, "and is remembered");
    static int other_list[4];
    uint64_t other = (uint64_t)(uintptr_t)other_list;
    memcpy(loader + 0x60, &other, 8);
    CHECK(grass_empty_block(L) == 1, "another polygon list is another block");
    grass_empty_miss(L);
    memcpy(loader + 0x60, &list, 8);
    static _Alignas(16) unsigned char loader2[0x100];
    memcpy(loader2, loader, sizeof loader2);
    CHECK(grass_empty_block((uint64_t)(uintptr_t)loader2) == 1, "another loader is another block");
    grass_empty_miss((uint64_t)(uintptr_t)loader2);
    CHECK(grass_empty_block(L) == 2, "and the first loader's block is still remembered");

    // A reset while a probe runs: the probe still restores, and the block is probed again after.
    slot(125, 125);
    CHECK(grass_empty_block(L) == 1, "probe");
    grass_empty_reset();
    CHECK(grass_empty_miss(L) == 1 && bounds_are(120, 120, 130, 130), "a probe ended after a reset restores");
    CHECK(grass_empty_block(L) == 1, "and its block is probed again");
    grass_empty_miss(L);

    // A slot whose bounds are not inside its block takes the game's path, unprobed.
    float wide[4] = {195, 195, 215, 215}, c[2] = {205, 205};
    memcpy(loader + 0x88, wide, sizeof wide), memcpy(loader + 0xa0, c, sizeof c);
    CHECK(grass_empty_block(L) == 0 && bounds_are(195, 195, 215, 215), "a slot across a block edge is the game's");
    slot(55, 55);   // block 40..80, found empty again (the reset above forgot it)
    CHECK(grass_empty_block(L) == 1 && grass_empty_miss(L) == 1, "probe the block again");
    CHECK(grass_empty_block(L) == 2, "an empty block's slot skips");
    float out[4] = {45, 45, 85, 65};
    memcpy(loader + 0x88, out, sizeof out);
    CHECK(grass_empty_block(L) == 0, "a slot reaching out of an empty block is the game's");

    // Turned down to Original with blocks remembered: nothing skips.
    scale = 1.0f;
    slot(55, 55);
    CHECK(grass_empty_block(L) == 0, "back at 1 nothing skips");

    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
