// VRAM headroom: the next VMA block of a memory type is allocated on a background thread, not on the render thread.
//
// VMA places an allocation in an existing block of its memory type and allocates a new block (vkAllocateMemory)
// only when none has room. On the render thread that took 8-19 ms per block, several times in the first
// minute of play while VRAM grows (textures from create_tex, mirrors). A new VkDeviceMemory made by any other thread
// (VMA's pfnAllocate callback) wakes this thread for its memory type, which it then checks every 500 ms. A check
// allocates half a preferred block of that type (the largest size VMA still places in blocks, not in dedicated memory).
// When a block has that much room the allocation lands there and is freed at once. When none has, VMA allocates a new
// block here, and the allocation stays as that block's anchor: VMA deletes an empty block at the next free of its
// type (VmaBlockVector::Free, "we have another empty block"), so a spare block left empty lasted until the next
// texture went. The previous anchor is freed then, which gives its half block to the render thread, so at most half
// a block per memory type is held back.
// Under VRAM pressure no headroom is kept: the spare block counts against the budget that decides whether a pool gets
// its VRAM mirror (vk_memory.c), so while use plus two blocks passes 85% of the budget the anchor goes and nothing new
// is allocated.
// XCX_VRAM_HEADROOM=0 turns it off.

#include <string.h>

#include "cfg.h"
#include "headroom_reserve.h"
#include "host.h"
#include "vk.h"
#include "platform/platform.h"

#define HR_PERIOD_MS 500
#define HR_SMALL_HEAP (1ull << 30)   // VMA_SMALL_HEAP_MAX_SIZE: smaller heaps use blocks of a heap eighth

static struct {
    int on, stop;
    uint64_t reserve;   // optional system memory floor in bytes, set before starting the worker
    PlatMutex lock;             // held around each top-up; vk_headroom_stop takes it before the allocator goes
    int started;
    PlatEvent ev;               // auto-reset: another thread allocated, or stop
    volatile uint32_t tid;      // the headroom thread's id
    volatile int64_t types;    // memory types a thread other than this one allocated device memory of
    volatile int64_t made;     // blocks this thread brought in
    volatile int64_t other;    // device memory of 32 MiB or more other threads allocated (VMA blocks, large dedicated)
    VmaAllocation anchor[65];   // slots 0..63 for default pools, 64 for the texture pool
    VmaPool textures;
    uint32_t texture_type;
    VkDeviceSize texture_block;
} H;

static void VKAPI_PTR on_allocate(VmaAllocator a, uint32_t type, VkDeviceMemory m, VkDeviceSize size, void *user) {
    (void)a, (void)m, (void)size, (void)user;
    if (!H.on || type >= 64) return;
    if (plat_thread_id() == H.tid) {
        plat_inc64(&H.made);
        return;
    }
    if (size >= 32ull << 20) plat_inc64(&H.other);
    plat_or64(&H.types, (int64_t)(1ull << type));
    plat_event_set(&H.ev);
}

const VmaDeviceMemoryCallbacks *vk_headroom_callbacks(void) {
    static const VmaDeviceMemoryCallbacks cb = {.pfnAllocate = on_allocate};
    const char *on = cfg_get("XCX_VRAM_HEADROOM");   // no row with a default: "0" turns it off
    H.on = !(on && !strcmp(on, "0"));
    int mib = cfg_int("XCX_MEM_RESERVE_MIB");
    H.reserve = mib > 0 && mib <= 1048576 ? (uint64_t)mib << 20 : 0;
    return H.on ? &cb : NULL;
}

static VkDeviceSize block_size(const VkCtx *c, uint32_t type) {
    VkDeviceSize heap = c->mem_props.memoryHeaps[c->mem_props.memoryTypes[type].heapIndex].size;
    return heap <= HR_SMALL_HEAP ? heap / 8 : c->heap_block;
}

static int room(const VkCtx *c, uint32_t type, VkDeviceSize block) {
    VmaBudget b[VK_MAX_MEMORY_HEAPS];
    vmaGetHeapBudgets(c->vma, b);
    const VmaBudget *h = &b[c->mem_props.memoryTypes[type].heapIndex];
    return h->budget && h->usage + 2 * block <= h->budget / 100 * 85;
}

static void drop_anchor(const VkCtx *c, uint32_t type) {
    if (H.anchor[type]) vmaFreeMemory(c->vma, H.anchor[type]);
    H.anchor[type] = NULL;
}

// Removing the pool waits out any active top-up before vk_mem_shutdown destroys it.
void vk_headroom_textures(VmaPool pool, uint32_t type, VkDeviceSize block) {
    if (!H.started) return;
    plat_mutex_lock(&H.lock);
    drop_anchor(vk_ctx(), 64);
    H.textures = pool;
    H.texture_type = type;
    H.texture_block = block;
    plat_mutex_unlock(&H.lock);
}

static void top_up(const VkCtx *c, uint32_t type, VmaPool pool, VkDeviceSize block, HeadroomBudget *budget) {
    uint32_t slot = pool ? 64 : type;
    if (!room(c, type, block)) {
        drop_anchor(c, slot);
        return;
    }
    // A device allocation may also consume system commit. As in TotK PC Recomp
    // runtime/vk_memory.c vk_mem_host_room, leave room for other users of that memory.
    int device_only = 0;
    if (H.reserve) {
        VkMemoryPropertyFlags flags = c->mem_props.memoryTypes[type].propertyFlags;
        device_only = c->props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU &&
                      (flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) && !(flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
        uint64_t left = headroom_left(*budget, device_only);
        int action = headroom_action(left, H.reserve, block);
        static unsigned skips[65];
        static int skipping[65];
        int skip = action != HR_GROW;
        if (skip) skips[slot]++;
        if (skip != skipping[slot]) {
            skipping[slot] = skip;
            rt_log("vk: headroom: type %u%s %s, %u skipped checks, %llu MiB available, %llu MiB reserved, %llu MiB block",
                   type, pool ? " (textures)" : "", skip ? "skipping" : "resuming", skips[slot], (unsigned long long)(left >> 20),
                   (unsigned long long)(H.reserve >> 20), (unsigned long long)(block >> 20));
        }
        if (action == HR_DROP) drop_anchor(c, slot);
        if (skip) return;
    }
    VkMemoryRequirements req = {.size = block / 2, .alignment = 256, .memoryTypeBits = 1u << type};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_UNKNOWN, .pool = pool};
    VmaAllocation a;
    int64_t before = H.made;
    if (vmaAllocateMemory(c->vma, &req, &ai, &a, NULL) != VK_SUCCESS) return;
    if (H.made == before) {   // there was room
        vmaFreeMemory(c->vma, a);
        return;
    }
    drop_anchor(c, slot);
    // Several types can grow in one pass. Charge a whole preferred block only
    // when VMA actually made one. The next pass samples the system again.
    if (H.reserve) headroom_charge(budget, device_only, block);
    H.anchor[slot] = a;
    static volatile int32_t logged;
    if (plat_inc32(&logged) <= 32)
        rt_log("vk: headroom: a %.0f MiB block of memory type %u%s allocated ahead (%lld so far; %lld allocations of 32 MiB "
               "or more on other threads)", (double)block / 1048576.0, type, pool ? " (textures)" : "", (long long)H.made, (long long)H.other);
}

static void headroom_main(void *arg) {
    (void)arg;
    __atomic_store_n(&H.tid, plat_thread_id(), __ATOMIC_RELEASE);
    plat_thread_priority(PLAT_PRIO_BELOW_NORMAL);
    uint64_t watch = 0;   // memory types seen so far
    for (;;) {
        if (watch) plat_event_wait_ns(&H.ev, (uint64_t)HR_PERIOD_MS * 1000000u);
        else plat_event_wait(&H.ev);
        watch |= (uint64_t)plat_xchg64(&H.types, 0);
        HeadroomBudget budget = {0};
        if (H.reserve) budget.physical = plat_memory_available(&budget.commit);
        plat_mutex_lock(&H.lock);
        const VkCtx *c = H.stop ? NULL : vk_ctx();
        for (uint32_t t = 0; c && t < c->mem_props.memoryTypeCount && t < 64; t++)
            if (watch >> t & 1) {
                top_up(c, t, NULL, block_size(c, t), &budget);
                if (H.textures && t == H.texture_type) top_up(c, t, H.textures, H.texture_block, &budget);
            }
        int stop = H.stop;
        if (stop && (c = vk_ctx()))
            for (uint32_t t = 0; t < 65; t++) drop_anchor(c, t);
        plat_mutex_unlock(&H.lock);
        if (stop) return;
    }
}

// Before the allocator is destroyed: waits for a running top-up, frees the anchors, and the thread allocates no more.
void vk_headroom_stop(void) {
    if (!H.started) return;
    plat_mutex_lock(&H.lock);
    H.stop = 1;
    const VkCtx *c = vk_ctx();
    for (uint32_t t = 0; c && t < 65; t++) drop_anchor(c, t);
    plat_mutex_unlock(&H.lock);
    plat_event_set(&H.ev);
}

void vk_headroom_start(void) {
    if (!H.on || H.started) return;
    plat_mutex_init(&H.lock);
    plat_event_init(&H.ev, 0, 0);
    if (!plat_thread_spawn(headroom_main, NULL, "vk headroom", 0)) {
        H.on = 0;
        rt_log("vk: headroom: no thread, new VMA blocks stay on the allocating thread");
        return;
    }
    H.started = 1;
    rt_log("vk: headroom: the next VMA block of each memory type in use is allocated on a background thread "
           "(XCX_VRAM_HEADROOM=0 turns it off)");
}
