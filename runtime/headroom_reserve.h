#pragma once
#include <stdint.h>

// A discrete GPU's device-only block can cost Windows commit without occupying system RAM.
// Host-visible types and integrated GPUs need room in both budgets.
typedef struct { uint64_t physical, commit; } HeadroomBudget;

static inline uint64_t headroom_left(HeadroomBudget b, int device_only) {
    return !device_only && b.physical < b.commit ? b.physical : b.commit;
}

// A discrete GPU uses system memory for mirrors only when the VRAM budget selects a host fallback.
static inline int mirror_uses_system_memory(int discrete, int host) {
    return !discrete || host;
}

// Charge only after a successful growth decision and a new block from VMA.
static inline void headroom_charge(HeadroomBudget *b, int device_only, uint64_t block) {
    b->commit -= block;
    if (!device_only) b->physical -= block;
}

// A spare can stay while the reserve is intact. Requiring room for another block just
// to keep it would cause repeated frees and allocations near the threshold.
enum { HR_DROP, HR_KEEP, HR_GROW };

static inline int headroom_action(uint64_t available, uint64_t reserve, uint64_t block) {
    if (!reserve) return HR_GROW;
    if (available < reserve) return HR_DROP;
    return available - reserve < block ? HR_KEEP : HR_GROW;
}
