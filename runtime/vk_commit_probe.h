// A discrete driver may charge device memory to Windows process commit. Measure one allocation in
// --probe-vkdevice, before any game work. A driver that charges on first use can show no change here.
// See TotK PC Recomp runtime/vk_memory.c, vk_mem_host_probe.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <vulkan/vulkan.h>

static void probe_device_commit(VkPhysicalDevice phys, VkDevice device, const VkPhysicalDeviceMemoryProperties *mem) {
    const uint64_t bytes = 64ull << 20;
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 props = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, .pNext = &budget};
    vkGetPhysicalDeviceMemoryProperties2(phys, &props);
    uint32_t index = UINT32_MAX;
    for (uint32_t i = 0; i < mem->memoryTypeCount; i++) {
        VkMemoryType t = mem->memoryTypes[i];
        // Avoid host-visible, protected and lazily allocated memory. Leave room for other GPU users.
        if (t.propertyFlags != VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) continue;
        uint64_t limit = budget.heapBudget[t.heapIndex], used = budget.heapUsage[t.heapIndex];
        if (used <= limit && limit - used >= 4 * bytes) {
            index = i;
            break;
        }
    }
    if (index == UINT32_MAX) {
        puts("probe-vkdevice: commit unavailable (need a device-only type with 256 MiB free)");
        return;
    }
    uint64_t rss, before, after;
    plat_process_memory(&rss, &before);
    if (!before) {
        puts("probe-vkdevice: commit unavailable (no initial private byte count)");
        return;
    }
    VkMemoryAllocateInfo info = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                 .allocationSize = bytes, .memoryTypeIndex = index};
    VkDeviceMemory sample;
    VkResult result = vkAllocateMemory(device, &info, NULL, &sample);
    if (result != VK_SUCCESS) {
        printf("probe-vkdevice: commit unavailable (allocation returned %d)\n", (int)result);
        return;
    }
    plat_process_memory(&rss, &after);
    vkFreeMemory(device, sample, NULL);
    if (!after) {
        puts("probe-vkdevice: commit unavailable (no final private byte count)");
        return;
    }
    // Report the actual delta as well as the half-allocation threshold. Other threads can change the count.
    double delta = (double)after - (double)before;
    printf("probe-vkdevice: 64 MiB device allocation on type %u, process commit %+.2f MiB (%s)\n",
           index, delta / 1048576.0, delta >= bytes / 2 ? "charge observed" : "no clear charge at allocation");
}
