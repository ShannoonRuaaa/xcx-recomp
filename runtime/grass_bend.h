// Grass that bends under the party, its Skells and enemies (grass_bend.c, XCX_GRASS_BEND). All but the swap on the thread
// that replays the game's command buffers: the replay thread, or with XCX_REPLAY_ASYNC=0 the thread that presents.
#pragma once
#include <stdint.h>

// The shaders' inputs, in the support buffer from byte 1424 (shaders/grass_bend.glsl lists them): 4 floats of push, 4 a
// mover, 4 of trail count and circle, 8 a path piece.
enum {
    GRASS_BEND_MOVERS = 8,
    GRASS_BEND_TRAIL = 96,
    GRASS_BEND_FLOATS = 4 + 4 * GRASS_BEND_MOVERS + 4 + 8 * GRASS_BEND_TRAIL
};
int grass_bend_on(void);   // the setting as it was at start, on a game version that has it
// Replaces a vertex shader's SPIR-V (malloc'd, *words long) by ours when it is one of the game's grass card shaders;
// gfx_shader.c calls it for every vertex shader entering the cache. Any thread.
void grass_bend_shader_swap(uint32_t **spirv, uint64_t *words);
void grass_bend_frame(void);      // once per present: takes the inputs
void grass_bend_support(void *out);   // the inputs, GRASS_BEND_FLOATS floats

// The trail (tests/grass_bend_check.c). step: the movers' feet and body radius (4 floats each, the leader first) and who
// each is, once per present, now in seconds. out: the live pieces' count and a circle around them (x, z, radius), then
// 8 floats a piece.
void grass_bend_trail_step(const float *movers, const uint32_t *ids, int n, double now);
void grass_bend_trail_out(float *out, const float leader[3], double now);
