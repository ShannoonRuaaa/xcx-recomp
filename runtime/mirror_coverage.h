// The replay thread marks every 64 KiB region touched by a declared buffer range once per mirror.
// This measures coverage, not traffic. See TotK PC Recomp runtime/vk_memory.c, mirror_touch.
#pragma once
#include <stdint.h>
#include <stdlib.h>

typedef struct {
    uint64_t covered, remainder;   // bytes first covered by a range without a declared end
    uint8_t seen[];
} MirrorCoverage;

static inline MirrorCoverage *mirror_coverage_new(uint64_t size) {
    return calloc(1, sizeof(MirrorCoverage) + (size >> 16) + !!(size & 65535));
}

static inline void mirror_coverage_mark(MirrorCoverage *c, uint64_t size, uint64_t off, uint64_t n,
                                        int remainder) {
    if (!n || off >= size) return;
    if (n > size - off) n = size - off;
    uint64_t added = 0, last = (off + n - 1) >> 16;
    for (uint64_t i = off >> 16; i <= last; i++) {
        if (c->seen[i]) continue;
        c->seen[i] = 1;
        uint64_t left = size - (i << 16);
        added += left < 65536 ? left : 65536;
    }
    if (added) {
        __atomic_add_fetch(&c->covered, added, __ATOMIC_RELAXED);
        if (remainder) __atomic_add_fetch(&c->remainder, added, __ATOMIC_RELEASE);
    }
}
