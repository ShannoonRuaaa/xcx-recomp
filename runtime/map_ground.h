// A mod's own ground, drawn by the game (docs/map-mods.md, "Drawn ground"): a ground line of a map mod names a ground
// file (our own mesh format, no game data) and a material of one of the game's prop groups; the overlay
// (runtime/map_overlay.c) adds a prop group and its vertex data built from the two while the game runs. The material,
// its textures and its shaders come from the player's own map data.
#pragma once
#include <stddef.h>
#include <stdint.h>

// A ground file, little-endian: 'XGRD', u32 version (1), u32 tile count, f32 draw distance (m); per tile 24 bytes: f32
// origin xyz (from the ground line's spot), u32 vertex count, u32 index count, u32 0; then every tile's vertices in
// tile order, 28 bytes each: f32 position xyz (from the tile's origin), f32 uv, s8 normal xyz and a 0, s8 tangent xyz
// and its handedness; then every tile's triangles, u16 vertex numbers of the tile, counter-clockwise seen from above.
#define MAP_GROUND_HEAD 16
#define MAP_GROUND_TILE 24
#define MAP_GROUND_VERT 28
#define MAP_GROUND_MAX_TILES 4096u
#define MAP_GROUND_MAX_VERTS 0xffffu            // a tile's vertices (the game's indices are u16)
#define MAP_GROUND_MAX_INDICES 0xffffu          // and its indices (the game's biggest mesh: 65,532)
#define MAP_GROUND_CHUNK (5u << 19)             // a vertex data chunk's tiles, at most (2.5 MB; the game's biggest
                                                // chunk is 2.8 MB, and one of 21 MB drew with holes in the ground,
                                                // why is not traced)
#define MAP_GROUND_MAX_DATA ((size_t)192 << 20) // a ground file, and the vertex data built from it

// Whether b (n bytes) is a ground file this build reads, every number in range: 1, or 0 with why.
int map_ground_check(const uint8_t *b, size_t n, char *why, size_t why_cap);

// The vertex data chunks ground file g (map_ground_check passed) is built into: its tiles in file order, as many to a
// chunk as fit MAP_GROUND_CHUNK at 32 bytes a vertex (the biggest layout a ground fills).
uint32_t map_ground_chunks(const uint8_t *g);
// The size of that vertex data, at 32 bytes a vertex.
uint64_t map_ground_size(const uint8_t *g);

// The number (in the map's propvd table) of the vertex data that holds the first mesh of group chunk src drawn with
// the material: what map_ground_group takes as svd. 1, or 0 with why.
int map_ground_template(const uint8_t *src, size_t n, uint32_t material, uint32_t *svd, char *why, size_t why_cap);

typedef struct { uint8_t *d; size_t n; } MapGroundData;   // a vertex data chunk

// Builds what draws ground file g at pos: a prop group chunk, *out (the source chunk with its materials, textures and
// shaders as they are; its models, LODs, props, instances and render tree replaced by one of each per tile, its stream
// boxes by one per vertex data chunk), and the vertex data chunks it draws, vd[0] to vd[nvd - 1] (the tiles' vertices in
// the layout of the material's own meshes), which the caller serves as entries vdi, vdi + 1 ... of the propvd table.
// nvd: map_ground_chunks(g) as the caller read it; a file that has changed since is refused. lo/hi: the ground's
// bounds. 1 done (all malloc'd), 0 with why, -1 out of memory.
int map_ground_group(const uint8_t *src, size_t n, const uint8_t *svd, size_t svd_n, const uint8_t *g, size_t gn,
                     uint32_t material, const float pos[3], uint32_t vdi, uint32_t nvd, uint8_t **out, size_t *out_n,
                     MapGroundData *vd, float lo[3], float hi[3], char *why, size_t why_cap);
