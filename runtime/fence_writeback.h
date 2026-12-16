#pragma once
#include <stdint.h>

enum { WB_LEGACY_BYTES = 256 << 10, WB_CONTINUOUS = 16 };
enum { WB_EXPLICIT, WB_ALWAYS, WB_OCCASIONAL };

// XCX reads the exposure meter, grass map and save thumbnail directly from the pool.
// Keep those dimensions covered even at a zero limit, including padded layouts.
static inline int wb_policy(int limit, uint64_t size, unsigned w, unsigned h) {
    if (limit < 0 || limit > (1 << 30)) return size <= WB_LEGACY_BYTES ? WB_ALWAYS : WB_EXPLICIT;
    if (size <= (uint64_t)limit || (w == h && (w == 1 || w == 128 || w == 256))) return WB_ALWAYS;
    return WB_OCCASIONAL;
}

// Frames are numbered from one. Several passes in one frame count as one render.
static inline void wb_render(uint64_t frame, uint64_t *last, uint8_t *count) {
    if (frame == *last) return;
    if (frame != *last + 1) *count = 0;
    if (*count < WB_CONTINUOUS) ++*count;
    *last = frame;
}
