// Exercise the device probe without a driver or a game. The Python test checks the reported measurements.
#include <assert.h>
#include <stdint.h>
#include <vulkan/vulkan.h>

static uint64_t used, before, after;
static int fail, reads, allocations, frees;

static void plat_process_memory(uint64_t *rss, uint64_t *bytes) {
    *rss = 0;
    *bytes = reads++ ? after : before;
}

static void get_properties(VkPhysicalDevice phys, VkPhysicalDeviceMemoryProperties2 *props) {
    VkPhysicalDeviceMemoryBudgetPropertiesEXT *b = props->pNext;
    assert(b->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT);
    b->heapBudget[1] = 512ull << 20;
    b->heapUsage[1] = used;
}

static VkResult allocate(VkDevice device, const VkMemoryAllocateInfo *info, const VkAllocationCallbacks *cb,
                         VkDeviceMemory *out) {
    assert(info->allocationSize == (64ull << 20) && info->memoryTypeIndex == 1);
    allocations++;
    if (fail) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    *out = (VkDeviceMemory)(uintptr_t)1;
    return VK_SUCCESS;
}

static void release(VkDevice device, VkDeviceMemory sample, const VkAllocationCallbacks *cb) {
    assert(sample && reads == 2);
    frees++;
}

#define vkGetPhysicalDeviceMemoryProperties2 get_properties
#define vkAllocateMemory allocate
#define vkFreeMemory release
#include "vk_commit_probe.h"

static void run(uint64_t start, uint64_t end, int expected_allocations, int expected_frees) {
    VkPhysicalDeviceMemoryProperties mem = {.memoryTypeCount = 2, .memoryHeapCount = 2};
    mem.memoryTypes[0] = (VkMemoryType){VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, 1};
    mem.memoryTypes[1] = (VkMemoryType){VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 1};
    reads = allocations = frees = 0;
    before = start;
    after = end;
    probe_device_commit(VK_NULL_HANDLE, VK_NULL_HANDLE, &mem);
    assert(allocations == expected_allocations && frees == expected_frees);
}

int main(void) {
    uint64_t base = 1ull << 32, half = 32ull << 20;
    VkPhysicalDeviceMemoryProperties none = {0};
    probe_device_commit(VK_NULL_HANDLE, VK_NULL_HANDLE, &none);
    assert(!reads && !allocations);
    used = 513ull << 20;
    run(base, base, 0, 0);
    used = (256ull << 20) + 1;
    run(base, base, 0, 0);
    used--;
    run(0, base, 0, 0);
    fail = 1;
    run(base, base, 1, 0);
    fail = 0;
    run(base, 0, 1, 1);
    run(base, base - half, 1, 1);
    run(base, base + half - 1, 1, 1);
    run(base, base + half, 1, 1);
    return 0;
}
