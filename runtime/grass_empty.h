// Grass empty blocks (runtime/grass_empty.c): called from the fine grass loader's hooks (recomp/grass_empty.py).
#pragma once
#include <stdint.h>

// The hooks set V registers with VSET: the plain form writes the register in the Cpu, where they live today; a
// generator that keeps V registers in locals defines its own VSET first.
#ifndef VSET
#define VSET(n, x) (c->v[n] = (x))
#endif

int grass_empty_block(uint64_t loader);   // 2: skip the slot (its 40 m block has no polygon), 1: probing, 0: the game's
int grass_empty_hit(uint64_t loader);     // 1: the probe found a polygon: the slot's bounds are back, rerun the test
int grass_empty_miss(uint64_t loader);    // 1: the block is empty: the slot's bounds are back, skip its marker
void grass_empty_reset(void);             // forget every block (new polygons, new ranges, a loader set up)
