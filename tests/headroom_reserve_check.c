#include <assert.h>
#include "headroom_reserve.h"

int main(void) {
    const uint64_t mib = 1ull << 20, block = 256 * mib, reserve = 4096 * mib;
    assert(headroom_action(0, 0, block) == HR_GROW);
    assert(headroom_action(0, reserve, block) == HR_DROP);
    assert(headroom_action(reserve - 1, reserve, block) == HR_DROP);
    assert(headroom_action(reserve, reserve, block) == HR_KEEP);
    assert(headroom_action(reserve + block - 1, reserve, block) == HR_KEEP);
    assert(headroom_action(reserve + block, reserve, block) == HR_GROW);
    assert(headroom_action(UINT64_MAX, UINT64_MAX - 1, block) == HR_KEEP);
    assert(headroom_action(reserve + 16 * mib, reserve, 16 * mib) == HR_GROW);
    // Successive samples cross both thresholds. Dropping a spare cannot prevent a later retry.
    uint64_t samples[] = {reserve + block, reserve + 1, 0, reserve, reserve + 2 * block};
    int actions[] = {HR_GROW, HR_KEEP, HR_DROP, HR_KEEP, HR_GROW};
    for (unsigned i = 0; i < sizeof samples / sizeof *samples; i++)
        assert(headroom_action(samples[i], reserve, block) == actions[i]);
    // Shared GPUs use RAM even when Vulkan calls the allocation device-local.
    assert(mirror_uses_system_memory(0, 0));
    assert(mirror_uses_system_memory(0, 1));
    assert(!mirror_uses_system_memory(1, 0));
    assert(mirror_uses_system_memory(1, 1));
    // A device-only allocation may proceed despite low physical memory, but it still
    // reduces commit for the next type. A shared allocation consumes both.
    HeadroomBudget b = {reserve - 1, reserve + block};
    assert(headroom_action(headroom_left(b, 0), reserve, block) == HR_DROP);
    assert(headroom_action(headroom_left(b, 1), reserve, block) == HR_GROW);
    headroom_charge(&b, 1, block);
    assert(b.physical == reserve - 1 && b.commit == reserve);
    assert(headroom_action(headroom_left(b, 1), reserve, block) == HR_KEEP);
    b = (HeadroomBudget){reserve + block, reserve + 2 * block};
    headroom_charge(&b, 0, block);
    assert(b.physical == reserve && b.commit == reserve + block);
    assert(headroom_left(b, 0) == reserve && headroom_left(b, 1) == reserve + block);
    b = (HeadroomBudget){UINT64_MAX, 0};
    assert(headroom_left(b, 0) == 0 && headroom_left(b, 1) == 0);
    return 0;
}
