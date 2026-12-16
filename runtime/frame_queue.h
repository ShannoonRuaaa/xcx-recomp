#pragma once
#include <stdint.h>
#include "cfg.h"

// Only the display deadline changes. nvnWindowAcquireTexture still waits for the image's GPU fence.
static inline uint64_t frame_reuse_time(uint64_t slot, uint64_t period) {
    if (cfg_bool("XCX_FRAME_QUEUE")) return slot;
    return slot + period;
}
