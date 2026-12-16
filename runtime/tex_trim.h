#pragma once
#include <stdint.h>

// Leave ten percentage points of headroom after crossing the threshold.
static inline uint64_t vk_texture_trim_goal(uint64_t used, uint64_t budget, unsigned pressure) {
    if (!pressure || !budget || used <= budget / 100 * pressure) return 0;
    return used - budget / 100 * (pressure > 10 ? pressure - 10 : 0);
}
