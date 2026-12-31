// The game's window before the game: a black picture, presented again and again while the menu overlay asks the player something
// (mod_boot.c ask_hung). The caller's thread presents; the game's first frame takes the window over from there.
#include "gfx.h"
#include "vk.h"
#include "platform/platform.h"

void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#define ASK_W 1280
#define ASK_H 720

// Cleared once. Kept for the rest of the run, as the present path may show its last picture again (vk_present_repeat).
static VkImage black(void) {
    VkCtx *c = vk_ctx();
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM,
                            .extent = {ASK_W, ASK_H, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
                            .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    VkImage img = VK_NULL_HANDLE;
    VmaAllocation mem;
    if (!c || vmaCreateImage(c->vma, &ii, &ai, &img, &mem, NULL) != VK_SUCCESS) return VK_NULL_HANDLE;
    VkCommandPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = c->gfx_family};
    VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkCommandPool pool = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkCommandBuffer cb = VK_NULL_HANDLE;
    int ok = vkCreateCommandPool(c->device, &pi, NULL, &pool) == VK_SUCCESS && vkCreateFence(c->device, &fi, NULL, &fence) == VK_SUCCESS;
    if (ok) {
        VkCommandBufferAllocateInfo ba = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool,
                                          .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
        ok = vkAllocateCommandBuffers(c->device, &ba, &cb) == VK_SUCCESS;
    }
    if (ok) {
        VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        const VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        const VkClearColorValue none = {.float32 = {0, 0, 0, 1}};
        VkImageMemoryBarrier2 b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                   .dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT, .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                   .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                   .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                   .image = img, .subresourceRange = all};
        const VkDependencyInfo d = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &b};
        vkBeginCommandBuffer(cb, &bi);
        vkCmdPipelineBarrier2(cb, &d);
        vkCmdClearColorImage(cb, img, VK_IMAGE_LAYOUT_GENERAL, &none, 1, &all);
        vkEndCommandBuffer(cb);
        const VkCommandBufferSubmitInfo ci = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = cb};
        const VkSubmitInfo2 si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2, .commandBufferInfoCount = 1, .pCommandBufferInfos = &ci};
        vk_queue_lock();
        ok = vkQueueSubmit2(c->gfx_queue, 1, &si, fence) == VK_SUCCESS;
        vk_queue_unlock();
        ok = ok && vkWaitForFences(c->device, 1, &fence, VK_TRUE, 5000000000ull) == VK_SUCCESS;
    }
    if (fence) vkDestroyFence(c->device, fence, NULL);
    if (pool) vkDestroyCommandPool(c->device, pool, NULL);
    if (ok) return img;
    vmaDestroyImage(c->vma, img, mem);
    return VK_NULL_HANDLE;
}

int gfx_window_ask(int (*waits)(void)) {
    gfx_window_start();
    const VkImage img = black();
    if (!img) {
        rt_log("gfx: no picture for a question before the game");
        return 0;
    }
    while (waits()) {
        vk_present_image(img, VK_IMAGE_LAYOUT_GENERAL, VK_FORMAT_R8G8B8A8_UNORM, ASK_W, ASK_H, NULL);
        plat_sleep_ms(8);   // also paces a window that is minimized, or a display mode that doesn't wait
    }
    vk_present_flip();
    return 1;
}
