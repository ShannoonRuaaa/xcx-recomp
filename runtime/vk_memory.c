// Vulkan memory of the graphics layer: NVN memory pools as Vulkan
// buffers, the virtual-pool page table, GPU address resolution, page write generations for re-uploads, and the
// upload batch (command buffer, staging buffers, deferred destruction) that vk_texture.c records into.
//
// Behaviour ported from MacNativeGames games/totk/third_party/d2r_gfx/gfx/nvn/xcx_vpool.c (request checks, unmap
// semantics, 64 KiB pages) and nvn_dirty.c (generation stamps: a texture is stale when a covered page carries a
// generation newer than its upload), @ b75be8cf (MIT, Copyright (c) 2026 jhaizhou; origin d2r-mobile); and from LAS
// Recomp runtime/nvn/vulkan/exec.c:2094-2131 (vk_pages_changed: every write-watch query resets the OS bits, so each
// query stamps the pages it saw with a new generation shared by all users) and textures.c:240-270 (deferred
// destruction) @ da35b83a (MIT, Copyright (c) 2026 Peiikai). MNG aliases host VM (mach_vm_remap) and protects pages
// (fault handler); here virtual pools are a GPU-side page table over device-local memory and dirty pages come from
// GetWriteWatch (mem_written_pages), so neither is needed.
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "low_memory.h"
#include "mirror_coverage.h"
#include "test_hooks.h"
#include "gfx.h"
#include "host.h"
#include "nvn_api.h"
#include "nvn_pool_index.h"
#include "vk.h"
#include "platform/platform.h"

// Timestamps for the tracking cost, in ns; qpc_ms converts.
static uint64_t qpc(void) { return plat_now_ns(); }

static double qpc_ms(uint64_t ticks) { return (double)ticks / 1e6; }

// ---------------------------------------------------------------- pools
enum { POOL_IMPORT = 1, POOL_PHYS, POOL_VIRT };
enum { MS_NONE, MS_ON, MS_REFUSED, MS_RETRY };

typedef struct { struct PoolRec *phys; uint64_t off; } VPage;   // virtual page -> physical pool and offset

typedef struct PoolRec {
    const pool_t *key;
    int kind;
    uint32_t flags;
    uint64_t lo, size;                 // GPU address range of the pool
    uint64_t import_lo, import_hi;     // POOL_IMPORT: the imported host range (aligned outwards)
    VkBuffer buf;
    MirrorCoverage *coverage;          // optional, freed with the mirror after the last GPU use
    VkDeviceMemory mem;                // POOL_IMPORT
    VmaAllocation alloc;               // POOL_PHYS
    VPage *pt;                         // POOL_VIRT: size / 64 KiB entries
    uint64_t npages;
    volatile int32_t used;                // resolved at least once: the GPU may still read it at finalize
    // XCX_TRACE=perf dirty census (vk_mem_dirty_submit), replay thread under the submit lock only:
    uint32_t bound_sub;                // last submit that bound it as a buffer (dirty_sub), 0 never
    uint32_t synced_gen;               // page generation its lazy-mirror count covers; DIRTY_UNSYNCED until scanned
    uint8_t bufbound;                  // ever bound as a vertex, index, uniform, storage or indirect buffer
    uint8_t untracked;                 // the last dirty scan found no write watch over it
    // VRAM mirror (POOL_IMPORT, "VRAM mirror" below). mstate and mbuf change on the replay thread only.
    uint64_t import_write;             // last fence writing the imported buffer before mirror creation
    uint64_t retry_at;                 // earliest present frame for a refused pool
    uint8_t backoff;                   // consecutive refusals for room, capped at six doublings
    uint8_t mstate;                    // MS_RETRY only for a temporary shortage
    uint8_t mhost;                     // MS_ON: the mirror is in host memory (it did not fit the VRAM budget)
    VkBuffer mbuf;                     // MS_ON: copy of [import_lo, import_hi), same offsets as buf
    VmaAllocation malloc_;
    uint32_t acc_sub;                  // replay: the last submission that synced the mirror (mirror_sync)
    uint32_t wb_sub;                   // replay: the last submission that wrote mirror bytes back to guest memory
    uint32_t mgen;                     // gen_lock: every page write stamped up to this generation is in the mirror
                                       // (or in a copy queued before its next use)
    uint32_t esnap_gen;                // gen_lock: eager snapshot generation already captured for this pool
    uint32_t esnap_seen_gen;           // gen_lock / release: first eager snapshot generation that included this pool
    uint64_t fl_lo, fl_hi;             // flush_lock: nvnMemoryPoolFlushMappedRange bytes not copied yet (fl_hi 0: none)
    // Shadow storage (POOL_IMPORT in shadow mode, "shadow storage" below): buf is a host-visible copy of the guest pages.
    VmaAllocation salloc;
    uint8_t direct;   // immutable after publication, read by the fence thread
    uint8_t *smap;                     // its mapping; offsets as in buf (from import_lo)
    uint32_t sgen;                     // gen_lock: every page write stamped up to this generation is in the shadow
    volatile uint8_t stouched;         // on the touched list: the GPU may use it in the submission being recorded
} PoolRec;

static void mirror_forget(PoolRec *r);   // pool_lock exclusive: off the mirrored list
static int shadow_vram;   // large shader pools may use CPU-visible VRAM instead of cached system RAM
static int shadow_on;                    // shadow mode: imported pools get shadow storage instead (vk_mem_class_log)
static int shadow_pool(VkCtx *c, PoolRec *r, uint64_t addr, uint64_t size);
static void shadow_touch(PoolRec *r);
static void shadow_forget(PoolRec *r);
static void mirror_retiring(PoolRec *r);  // vk_pool_fini: kept until mirror_retire (or vk_mem_shutdown)
static void mirror_retire(void *arg);    // completion thread: destroys a finalized mirrored pool's record
static void grow(void **arr, int *cap, size_t elem);

static PlatMutex pool_lock = PLAT_MUTEX_INIT;
// Bumped under pool_lock (exclusive) by every change to the index or a page table: vk_mem_resolve's per-thread hits
// stay valid while it is unchanged.
static uint64_t pool_gen = 1;
// Bumped when a buffer use may get another buffer for the same span (a mirror created, refused or forgotten) and at
// every submission's start (mirror syncs are per submission). vk_mem_gen: both together.
static uint64_t mirror_gen;
static pidx pool_index;                // POOL_IMPORT, POOL_PHYS and POOL_VIRT records by GPU address
static PoolRec **phys_list;            // physical pools by key, for MapVirtual requests
static int nphys, cap_phys;
static int32_t n_imports, n_import_failures;
static PFN_vkGetMemoryHostPointerPropertiesEXT p_host_props;

static VkBufferUsageFlags pool_usage(const VkCtx *c) {
    VkBufferUsageFlags u = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                           VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT |
                           VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                           VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                           VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    if (c->has_transform_feedback)
        u |= VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT | VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_COUNTER_BUFFER_BIT_EXT;
    if (c->has_conditional_rendering) u |= VK_BUFFER_USAGE_CONDITIONAL_RENDERING_BIT_EXT;
    return u;
}

static int memory_type(const VkCtx *c, uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < c->mem_props.memoryTypeCount; i++)
        if ((bits >> i & 1) && (c->mem_props.memoryTypes[i].propertyFlags & want) == want) return (int)i;
    for (uint32_t i = 0; i < c->mem_props.memoryTypeCount; i++)
        if (bits >> i & 1) return (int)i;
    return -1;
}

// CPU-visible storage: the guest pages themselves become the buffer's memory (VK_EXT_external_memory_host).
static int import_pool(VkCtx *c, PoolRec *r, uint64_t addr, uint64_t size) {
    if (shadow_on) return shadow_pool(c, r, addr, size);
    if (!p_host_props)
        p_host_props = (PFN_vkGetMemoryHostPointerPropertiesEXT)vkGetDeviceProcAddr(c->device, "vkGetMemoryHostPointerPropertiesEXT");
    uint64_t al = c->min_imported_host_alignment ? c->min_imported_host_alignment : 0x1000;
    r->import_lo = addr & ~(al - 1);
    r->import_hi = (addr + size + al - 1) & ~(al - 1);
    uint64_t n = r->import_hi - r->import_lo;
    VkMemoryHostPointerPropertiesEXT hp = {.sType = VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT};
    VkResult res = p_host_props ? p_host_props(c->device, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT,
                                               (void *)(uintptr_t)r->import_lo, &hp)
                                : VK_ERROR_EXTENSION_NOT_PRESENT;
    if (res != VK_SUCCESS || !hp.memoryTypeBits) {
        rt_log("vk: pool %#llx+%#llx: host pointer not importable (%d)", (unsigned long long)addr, (unsigned long long)size, (int)res);
        return 0;
    }
    VkExternalMemoryBufferCreateInfo eb = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
                                           .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT};
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .pNext = &eb, .size = n,
                             .usage = pool_usage(c), .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    if ((res = vkCreateBuffer(c->device, &bi, NULL, &r->buf)) != VK_SUCCESS) {
        rt_log("vk: pool %#llx: vkCreateBuffer for the import failed (%d)", (unsigned long long)addr, (int)res);
        return 0;
    }
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(c->device, r->buf, &req);
    int type = memory_type(c, req.memoryTypeBits & hp.memoryTypeBits,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (type < 0 || req.size > n) {
        rt_log("vk: pool %#llx: no memory type for the import (buffer %#x, host %#x, size %#llx of %#llx)",
               (unsigned long long)addr, req.memoryTypeBits, hp.memoryTypeBits, (unsigned long long)req.size,
               (unsigned long long)n);
        vkDestroyBuffer(c->device, r->buf, NULL);
        r->buf = VK_NULL_HANDLE;
        return 0;
    }
    VkImportMemoryHostPointerInfoEXT im = {.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT,
                                           .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT,
                                           .pHostPointer = (void *)(uintptr_t)r->import_lo};
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &im, .allocationSize = n,
                               .memoryTypeIndex = (uint32_t)type};
    if ((res = vkAllocateMemory(c->device, &ai, NULL, &r->mem)) != VK_SUCCESS ||
        (res = vkBindBufferMemory(c->device, r->buf, r->mem, 0)) != VK_SUCCESS) {
        rt_log("vk: pool %#llx+%#llx: host memory import failed (%d)", (unsigned long long)addr, (unsigned long long)size, (int)res);
        if (r->mem) vkFreeMemory(c->device, r->mem, NULL);
        vkDestroyBuffer(c->device, r->buf, NULL);
        r->buf = VK_NULL_HANDLE;
        r->mem = VK_NULL_HANDLE;
        return 0;
    }
    plat_inc32(&n_imports);
    return 1;
}

// Physical pool: device-local memory of the pool size that both buffers and optimal-tiling images can be bound to.
static int alloc_physical(VkCtx *c, PoolRec *r) {
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = r->size, .usage = pool_usage(c),
                             .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    VkResult res = vkCreateBuffer(c->device, &bi, NULL, &r->buf);
    if (res != VK_SUCCESS) { rt_log("vk: physical pool: vkCreateBuffer failed (%d)", (int)res); return 0; }
    VkMemoryRequirements rb;
    vkGetBufferMemoryRequirements(c->device, r->buf, &rb);
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
                            .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = {256, 256, 1}, .mipLevels = 1, .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
    VkDeviceImageMemoryRequirements di = {.sType = VK_STRUCTURE_TYPE_DEVICE_IMAGE_MEMORY_REQUIREMENTS, .pCreateInfo = &ii};
    VkMemoryRequirements2 ri = {.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2};
    vkGetDeviceImageMemoryRequirements(c->device, &di, &ri);
    uint32_t bits = rb.memoryTypeBits & ri.memoryRequirements.memoryTypeBits;
    if (!bits) bits = rb.memoryTypeBits;
    VkDeviceSize align = NVN_VPOOL_PAGE;
    if (rb.alignment > align) align = rb.alignment;
    if (ri.memoryRequirements.alignment > align) align = ri.memoryRequirements.alignment;
    VkMemoryRequirements req = {.size = (rb.size + align - 1) & ~(align - 1), .alignment = align, .memoryTypeBits = bits};
    VmaAllocationCreateInfo aci = {.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT,
                                   .requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT};
    res = vmaAllocateMemory(c->vma, &req, &aci, &r->alloc, NULL);
    if (res == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
        // VRAM spent (a 2 GB card, issue #211): the pool goes to any memory type the buffer takes, host memory on a
        // discrete card, rather than failing MemoryPoolInitialize for the game. An image placed in the pool whose
        // memory type it cannot use gets its own memory instead (vk_texture.c bind_pool_memory, create_tex).
        aci.requiredFlags = 0;
        req.memoryTypeBits = rb.memoryTypeBits;
        r->alloc = NULL;
        res = vmaAllocateMemory(c->vma, &req, &aci, &r->alloc, NULL);
        static volatile int32_t logged;
        if (plat_inc32(&logged) <= 8)
            rt_log("vk: physical pool of %.1f MiB: no device-local memory left, %s", r->size / 1048576.0,
                   res == VK_SUCCESS ? "placed in other memory" : "no other memory either");
    }
    if (res != VK_SUCCESS || (res = vmaBindBufferMemory(c->vma, r->alloc, r->buf)) != VK_SUCCESS) {
        rt_log("vk: physical pool of %#llx bytes: device-local allocation failed (%d)", (unsigned long long)r->size, (int)res);
        if (r->alloc) vmaFreeMemory(c->vma, r->alloc);
        vkDestroyBuffer(c->device, r->buf, NULL);
        r->buf = VK_NULL_HANDLE;
        r->alloc = NULL;
        return 0;
    }
    if (vk_fix_zero()) {   // Switch pool memory starts zeroed; once per pool, not per image placed in it
        VkCommandBuffer cb = vk_upload_begin();
        vkCmdFillBuffer(cb, r->buf, 0, VK_WHOLE_SIZE, 0);
        VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                               .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT, .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                               .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT};
        VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
        vkCmdPipelineBarrier2(cb, &di);
        vk_upload_end();
    }
    return 1;
}

int vk_fix_zero(void) {
    static int on = -1;
    if (on < 0) {
        on = cfg_bool("XCX_FIX_ZERO");
    }
    return on;
}

static void index_put(PoolRec *r) {
    __atomic_add_fetch(&pool_gen, 1, __ATOMIC_RELEASE);
    pidx_ent e = {.lo = r->lo, .hi = r->lo + r->size, .base = r->lo, .buf = r, .gpu = r->lo, .key = r->key};
    pidx_ent old;
    if (pidx_remove(&pool_index, r->key, &old) && old.buf && ((PoolRec *)old.buf)->mstate == MS_ON)
        mirror_forget(old.buf);   // an object initialized again without Finalize
    if (!pidx_insert(&pool_index, &e)) rt_fatal("vk: out of memory for the pool index");
}

static PoolRec *phys_find(const pool_t *key) {
    for (int i = 0; i < nphys; i++) if (phys_list[i]->key == key) return phys_list[i];
    return NULL;
}

static void destroy_rec(VkCtx *c, PoolRec *r) {
    if (r->mbuf) vmaDestroyBuffer(c->vma, r->mbuf, r->malloc_);
    if (r->salloc) vmaDestroyBuffer(c->vma, r->buf, r->salloc), r->buf = VK_NULL_HANDLE;
    if (r->buf) vkDestroyBuffer(c->device, r->buf, NULL);
    if (r->mem) vkFreeMemory(c->device, r->mem, NULL);
    if (r->alloc) vmaFreeMemory(c->vma, r->alloc);
    free(r->pt);
    free(r->coverage);
    free(r);
}

int vk_pool_init(pool_t *p) {
    VkCtx *c = vk_ctx();
    if (!c) { rt_log("vk: MemoryPoolInitialize before vk_init"); return 0; }
    // The GPU never sees a GPU_NO_ACCESS pool, except a physical one (0x189; 1.4.3 also 0x18c, CPU-visible) through the
    // virtual pools that map it. Either gets device-local memory: 1.4.3's CPU never writes its 0x18c pool's storage
    // (unchanged over 3600 frames of the intro), so the guest storage and the GPU copy need no sync.
    if ((p->flags & NVN_MEMORY_POOL_FLAGS_GPU_NO_ACCESS) && !(p->flags & NVN_MEMORY_POOL_FLAGS_PHYSICAL)) return 1;
    PoolRec *r = calloc(1, sizeof *r);
    if (!r) rt_fatal("vk: out of memory for a pool record");
    r->key = p;
    r->flags = p->flags;
    r->lo = (uintptr_t)p->mem;
    r->size = p->size;
    int ok;
    if (p->flags & NVN_MEMORY_POOL_FLAGS_VIRTUAL) {
        r->kind = POOL_VIRT;
        r->npages = p->size / NVN_VPOOL_PAGE;
        r->pt = calloc(r->npages ? r->npages : 1, sizeof *r->pt);
        ok = r->pt != NULL;
    } else if (p->flags & NVN_MEMORY_POOL_FLAGS_PHYSICAL) {
        r->kind = POOL_PHYS;
        ok = alloc_physical(c, r);
    } else {
        r->kind = POOL_IMPORT;
        mem_thaw((uintptr_t)p->mem, p->size);   // the import may need write access to the pages
        ok = import_pool(c, r, (uintptr_t)p->mem, p->size);
        if (!ok) {
            // Not fatal for the game: the pool works for the CPU, and vk_mem_resolve reports its addresses as unbacked.
            long n = plat_inc32(&n_import_failures);
            if (n <= 8) rt_log("vk: pool %p (flags %#x, %#llx bytes) has no GPU buffer (%ld so far)", (void *)p->mem,
                               p->flags, (unsigned long long)p->size, n);
            r->buf = VK_NULL_HANDLE;
            ok = 1;
        }
    }
    if (!ok) { free(r->pt); free(r); return 0; }
    plat_mutex_lock(&pool_lock);
    index_put(r);
    if (r->kind == POOL_PHYS) {
        if (nphys == cap_phys) {
            cap_phys = cap_phys ? cap_phys * 2 : 16;
            phys_list = realloc(phys_list, (size_t)cap_phys * sizeof *phys_list);
            if (!phys_list) rt_fatal("vk: out of memory for the physical pool list");
        }
        phys_list[nphys++] = r;
    }
    plat_mutex_unlock(&pool_lock);
    return 1;
}

void vk_pool_fini(pool_t *p) {
    VkCtx *c = vk_ctx();
    if (!c) return;
    pidx_ent e;
    plat_mutex_lock(&pool_lock);
    int had = pidx_remove(&pool_index, p, &e);
    __atomic_add_fetch(&pool_gen, 1, __ATOMIC_RELEASE);
    PoolRec *r = had ? e.buf : NULL;
    if (r && r->mstate == MS_ON) mirror_forget(r);
    if (r && r->kind == POOL_PHYS) {
        for (int i = 0; i < nphys; i++)
            if (phys_list[i] == r) { phys_list[i] = phys_list[--nphys]; break; }
        for (int i = 0; i < pool_index.n; i++) {   // virtual pages that still map it become unmapped
            PoolRec *v = pool_index.e[i].buf;
            if (v->kind != POOL_VIRT) continue;
            for (uint64_t k = 0; k < v->npages; k++)
                if (v->pt[k].phys == r) v->pt[k].phys = NULL;
        }
    }
    plat_mutex_unlock(&pool_lock);
    if (!r) return;
    if (r->smap) shadow_forget(r);
    if (r->kind == POOL_IMPORT) mem_thaw(r->lo, r->size);   // the storage goes back to the guest writable
    // Images cut from this range go first; a used buffer or memory waits until the GPU is done with it, since the
    // guest gets the storage back when this returns.
    vk_texture_range_gone(p, r->lo, r->size, r->alloc);
    if (r->used && r->kind != POOL_VIRT) {
        vk_upload_flush(1);
        vk_queue_lock();
        vkQueueWaitIdle(c->gfx_queue);
        vk_queue_unlock();
    }
    vk_mem_collect();
    // A mirrored pool's record and buffers outlive the submission being recorded, whose sync copies and write-backs may
    // name them (the game frees a pool only once the GPU is done with it, but its CPU writes may still be queued).
    if (r->mbuf) mirror_retiring(r), vk_completion_add(vk_sync_issued() + 1, mirror_retire, r);
    else destroy_rec(c, r);
}

// Requests were checked by the front end (nvn_api_core.c, MNG xcx_vpool.c); apply them in order.
int vk_pool_map_virtual(pool_t *v, int n, const void *requests) {
    const nvn_mapping_t *rq = requests;
    plat_mutex_lock(&pool_lock);
    const pidx_ent *e = pidx_find(&pool_index, (uintptr_t)v->mem, 0);
    PoolRec *r = e && e->key == v ? e->buf : NULL;
    int ok = r && r->kind == POOL_VIRT;
    __atomic_add_fetch(&pool_gen, 1, __ATOMIC_RELEASE);
    for (int i = 0; ok && i < n; i++) {
        PoolRec *ph = rq[i].physical_pool ? phys_find((const pool_t *)(const void *)rq[i].physical_pool) : NULL;
        if (rq[i].physical_pool && !ph) {
            rt_log("vk: MapVirtual request %d names physical pool %p that has no Vulkan memory", i,
                   (const void *)rq[i].physical_pool);
            ok = 0;
            break;
        }
        uint64_t first = (uint64_t)rq[i].virtual_offset / NVN_VPOOL_PAGE, count = rq[i].size / NVN_VPOOL_PAGE;
        if (first + count > r->npages) { ok = 0; break; }
        for (uint64_t k = 0; k < count; k++)
            r->pt[first + k] = (VPage){ph, ph ? (uint64_t)rq[i].physical_offset + k * NVN_VPOOL_PAGE : 0};
    }
    plat_mutex_unlock(&pool_lock);
    if (!ok) rt_log("vk: MapVirtual on pool %p failed", (void *)v->mem);
    return ok;
}

// Per-thread copies of resolved import and physical pools that overlap no other index entry (so pidx_find picks them for
// any range inside), valid while pool_gen is unchanged: the replay resolves a few dozen pools thousands of times per
// frame (16 vertex streams and every buffer binding of each draw). Direct-mapped by the 4 KiB page of the address, so
// a hit is one compare however many pools a frame touches. XCX_RESOLVE_CHECK=1 compares every hit with the locked
// lookup and stops on a difference.
static int rec_class(const PoolRec *r) {
    if (r->kind != POOL_IMPORT) return VK_MCLS_DEVICE;
    return r->flags & NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS ? VK_MCLS_HOST_NOACC
         : r->flags & NVN_MEMORY_POOL_FLAGS_CPU_CACHED ? VK_MCLS_HOST_CACHED : VK_MCLS_HOST_UNC;
}

typedef struct { uint64_t gen, lo, hi, base, end; VkBuffer buf; VmaAllocation alloc; int cls; void *pool; } ResolveHit;
#define RHIT_SLOTS 512
static _Thread_local ResolveHit rhit[RHIT_SLOTS];

static ResolveHit *rhit_slot(uint64_t addr) { return &rhit[(addr >> 12 ^ addr >> 21) & (RHIT_SLOTS - 1)]; }

static int resolve_check_on(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = cfg_get("XCX_RESOLVE_CHECK");
        on = e && *e && strcmp(e, "0");
    }
    return on;
}

static int resolve_locked(uint64_t addr, uint64_t size, VkMemSpan *out);

int vk_mem_resolve(uint64_t addr, uint64_t size, VkMemSpan *out) {
    memset(out, 0, sizeof *out);
    uint64_t g = __atomic_load_n(&pool_gen, __ATOMIC_ACQUIRE), end = addr + size;
    const ResolveHit *h = rhit_slot(addr);
    if (end >= addr && h->gen == g && addr >= h->lo && end <= h->hi) {
        out->buffer = h->buf;
        out->offset = addr - h->base;
        out->avail = h->end - addr;
        out->alloc = h->alloc;
        out->cls = h->cls;
        out->pool = h->pool;
        if (h->alloc) out->alloc_offset = out->offset;
        if (shadow_on && h->pool && !((PoolRec *)h->pool)->stouched) shadow_touch(h->pool);
        if (resolve_check_on()) {
            VkMemSpan s;
            if (!resolve_locked(addr, size, &s) || memcmp(&s, out, sizeof s))
                rt_fatal("vk: resolve cache of 0x%llx differs from the pool index", (unsigned long long)addr);
        }
        return 1;
    }
    return resolve_locked(addr, size, out);
}

// The pool index lookup under the lock; a non-overlapped import or physical pool goes into the address's cache slot.
static int resolve_locked(uint64_t addr, uint64_t size, VkMemSpan *out) {
    memset(out, 0, sizeof *out);
    plat_mutex_lock_shared(&pool_lock);
    const pidx_ent *e = pidx_find(&pool_index, (uintptr_t)addr, size);
    PoolRec *r = e ? e->buf : NULL;
    int ok = 0;
    if (r && (r->kind == POOL_IMPORT ? r->buf != VK_NULL_HANDLE : r->kind == POOL_PHYS)) {
        int i = (int)(e - pool_index.e);
        if ((i == 0 || pool_index.maxhi[i - 1] <= e->lo) && (i + 1 == pool_index.n || pool_index.e[i + 1].lo >= e->hi)) {
            ResolveHit *h = rhit_slot(addr);
            h->gen = __atomic_load_n(&pool_gen, __ATOMIC_RELAXED);   // stable: changed only under the exclusive lock
            h->lo = e->lo, h->hi = e->hi, h->buf = r->buf, h->cls = rec_class(r);
            if (r->kind == POOL_IMPORT) h->base = r->import_lo, h->end = r->import_hi, h->alloc = NULL, h->pool = r;
            else h->base = r->lo, h->end = r->lo + r->size, h->alloc = r->alloc, h->pool = NULL;
        }
    }
    if (r && r->kind == POOL_IMPORT && r->buf) {
        out->cls = rec_class(r);
        out->pool = r;
        out->buffer = r->buf;
        out->offset = addr - r->import_lo;
        out->avail = r->import_hi - addr;
        if (r->smap && !r->stouched) shadow_touch(r);
        ok = 1;
    } else if (r && r->kind == POOL_PHYS) {
        out->buffer = r->buf;
        out->offset = out->alloc_offset = addr - r->lo;
        out->avail = r->size - out->offset;
        out->alloc = r->alloc;
        out->cls = VK_MCLS_DEVICE;
        ok = 1;
    } else if (r && r->kind == POOL_VIRT) {
        uint64_t rel = addr - r->lo, k = rel / NVN_VPOOL_PAGE;
        if (k < r->npages && r->pt[k].phys) {
            PoolRec *ph = r->pt[k].phys;
            uint64_t off = r->pt[k].off + rel % NVN_VPOOL_PAGE, end = r->pt[k].off + NVN_VPOOL_PAGE;
            for (uint64_t j = k + 1; j < r->npages && r->pt[j].phys == ph && r->pt[j].off == end; j++) end += NVN_VPOOL_PAGE;
            out->buffer = ph->buf;
            out->offset = out->alloc_offset = off;
            out->avail = end - off;
            out->alloc = ph->alloc;
            out->cls = VK_MCLS_DEVICE;
            ok = out->avail >= size;
            if (ok && !ph->used) plat_xchg32(&ph->used, 1);   // read first: the flag is only ever set
        }
    }
    if (ok && !r->used) plat_xchg32(&r->used, 1);
    plat_mutex_unlock_shared(&pool_lock);
    if (!ok) memset(out, 0, sizeof *out);
    return ok;
}

uint64_t vk_mem_gen(void) {
    return __atomic_load_n(&pool_gen, __ATOMIC_ACQUIRE) + __atomic_load_n(&mirror_gen, __ATOMIC_ACQUIRE);
}

int vk_mem_class_of(uint64_t addr) {
    VkMemSpan m;
    return vk_mem_resolve(addr, 1, &m) ? m.cls : VK_MCLS_NONE;
}

// ---------------------------------------------------------------- census
static volatile int64_t traffic[VK_MCLS_N][VK_MUSE_N];

// Every caller is the replay (vk_exec*, under vk_sync_submit's lock), about ten adds per draw: one writer at a time, so
// a plain add, not a locked one. An add racing the census's reset may be lost.
void vk_mem_count(int cls, int use, uint64_t bytes) {
    if ((unsigned)cls < VK_MCLS_N && (unsigned)use < VK_MUSE_N)
        __atomic_store_n(&traffic[cls][use], __atomic_load_n(&traffic[cls][use], __ATOMIC_RELAXED) + (int64_t)bytes,
                         __ATOMIC_RELAXED);
}

static void flag_names(uint32_t f, char *buf, size_t n) {
    static const char *const names[] = {"CPU_NO_ACCESS", "CPU_UNCACHED", "CPU_CACHED", "GPU_NO_ACCESS", "GPU_UNCACHED",
                                        "GPU_CACHED", "SHADER_CODE", "COMPRESSIBLE", "PHYSICAL", "VIRTUAL"};
    size_t k = 0;
    buf[0] = 0;
    for (int i = 0; i < 10; i++)
        if (f >> i & 1) k += (size_t)snprintf(buf + k, k < n ? n - k : 0, "%s%s", k ? "|" : "", names[i]);
    if (!k) snprintf(buf, n, "none");
}

// One line per (kind, flags) group of the live pools, then the bytes the replay bound or copied per frame by pool
// class since the previous census (the first one: since frame 1200). Logged at frame 1800 (in the world from the
// run-game saves), at frame 600, and with XCX_TRACE=perf every 1800 frames.
static void dirty_frame(uint64_t frame);

static void mirror_log(uint64_t frame);
static void cow_log(uint64_t frame);
static void eager_log(uint64_t frame);
static int cow_on, eager_on;
static void shadow_log(uint64_t frame);
static int dead_pending(void);

static int coverage_on;
static void coverage_log(uint64_t frame);
static void vram_log(uint64_t frame);

static uint64_t presented;
void vk_mem_census(uint64_t frame) {
    __atomic_store_n(&presented, frame, __ATOMIC_RELAXED);
    static uint64_t window_start;
    if (coverage_on && frame % 600 == 0) coverage_log(frame);
    if ((rt_trace & RT_TRACE_PERF) && frame % 600 == 0) vram_log(frame);
    if ((rt_trace & RT_TRACE_PERF) && !vk_mirror_on) dirty_frame(frame);
    if ((rt_trace & RT_TRACE_PERF) ? frame % 60 == 0 : frame == 600 || frame == 1800)
        mirror_log(frame), shadow_log(frame);   // mirror_log also logs the write-watch line
    if (cow_on && frame % 600 == 0) cow_log(frame);
    else if (eager_on && frame % 600 == 0) eager_log(frame);
    if (frame == 1200) {   // loading is over: the first window starts here
        for (int c = 0; c < VK_MCLS_N; c++)
            for (int u = 0; u < VK_MUSE_N; u++) plat_xchg64(&traffic[c][u], 0);
        window_start = frame;
        return;
    }
    // Frame 600 as well: runs on slow machines end before 1800.
    if (frame != 600 && (frame % 1800 || !(frame == 1800 || (rt_trace & RT_TRACE_PERF)))) return;
    typedef struct { int kind; uint32_t flags; uint64_t n, bytes; } Group;
    Group g[64];
    int ng = 0;
    uint64_t total[4] = {0}, count[4] = {0};
    plat_mutex_lock_shared(&pool_lock);
    for (int i = 0; i < pool_index.n; i++) {
        const PoolRec *r = pool_index.e[i].buf;
        int j = 0;
        while (j < ng && (g[j].kind != r->kind || g[j].flags != r->flags)) j++;
        if (j == ng && ng < 64) g[ng++] = (Group){r->kind, r->flags, 0, 0};
        if (j < ng) g[j].n++, g[j].bytes += r->size;
        total[r->kind] += r->size, count[r->kind]++;
    }
    plat_mutex_unlock_shared(&pool_lock);
    rt_log("mem: census at frame %llu: import %llu pools %.1f MiB (%d without a GPU buffer), physical %llu pools %.1f MiB, "
           "virtual %llu pools %.1f MiB of address space",
           (unsigned long long)frame, (unsigned long long)count[POOL_IMPORT], total[POOL_IMPORT] / 1048576.0,
           n_import_failures, (unsigned long long)count[POOL_PHYS], total[POOL_PHYS] / 1048576.0,
           (unsigned long long)count[POOL_VIRT], total[POOL_VIRT] / 1048576.0);
    static const char *const kinds[] = {"", "import", "physical", "virtual"};
    for (int j = 0; j < ng; j++) {
        char f[160];
        flag_names(g[j].flags, f, sizeof f);
        rt_log("mem:   %s %#x %s: %llu pools, %.1f MiB", kinds[g[j].kind], g[j].flags, f, (unsigned long long)g[j].n,
               g[j].bytes / 1048576.0);
    }
    uint64_t frames = window_start && frame > window_start ? frame - window_start : frame;
    static const char *const cls[] = {"", "host CPU_NO_ACCESS", "host CPU_UNCACHED", "host CPU_CACHED", "device", "scratch"};
    rt_log("mem: traffic per frame over %llu frames, MiB (bound ranges, not bytes read): class: vertex index uniform "
           "storage indirect copy-src gpu-write cpu-read", (unsigned long long)frames);
    for (int c = 1; c < VK_MCLS_N; c++) {
        double v[VK_MUSE_N];
        for (int u = 0; u < VK_MUSE_N; u++) v[u] = plat_xchg64(&traffic[c][u], 0) / 1048576.0 / (double)(frames ? frames : 1);
        rt_log("mem:   %s: %.2f %.2f %.2f %.2f %.3f %.2f %.2f %.3f", cls[c], v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
    }
    window_start = frame;
}

int vk_mem_vram(uint64_t *used, uint64_t *budget, int *exact) {
    VkCtx *c = vk_ctx();
    *used = *budget = 0, *exact = 0;
    if (!c) return 0;
    const VkPhysicalDeviceMemoryProperties *mp = &c->mem_props;
    if (c->has_memory_budget) {
        VkPhysicalDeviceMemoryBudgetPropertiesEXT b = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
        VkPhysicalDeviceMemoryProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, .pNext = &b};
        vkGetPhysicalDeviceMemoryProperties2(c->phys, &p2);
        for (uint32_t h = 0; h < p2.memoryProperties.memoryHeapCount && h < VK_MAX_MEMORY_HEAPS; h++)
            if (p2.memoryProperties.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
                *used += b.heapUsage[h], *budget += b.heapBudget[h];
        if (c->vram_limit) {   // XCX_VRAM_LIMIT: the limited heap alone, with the small card's budget
            *used = b.heapUsage[c->vram_limit_heap];
            *budget = c->vram_limit - c->vram_limit / 16;
        }
        *exact = 1;
        return *budget != 0;
    }
    VmaBudget vb[VK_MAX_MEMORY_HEAPS];
    vmaGetHeapBudgets(c->vma, vb);
    for (uint32_t h = 0; h < mp->memoryHeapCount && h < VK_MAX_MEMORY_HEAPS; h++)
        if (mp->memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            *used += vb[h].statistics.blockBytes, *budget += mp->memoryHeaps[h].size;
    if (c->vram_limit) *used = vb[c->vram_limit_heap].statistics.blockBytes, *budget = c->vram_limit - c->vram_limit / 16;
    return *budget != 0;
}

// ---------------------------------------------------------------- page write generations
// Two-level table over the guest address space (below 2^39): 256 MiB chunks of 65,536 page generations, allocated
// when a page of the chunk is first stamped. 0 = never stamped.
#define GEN_CHUNK_SHIFT 28
#define GEN_PAGE_SHIFT 12
#define GEN_CHUNKS (RT_ADDRESS_LIMIT >> GEN_CHUNK_SHIFT)
#define GEN_PER_CHUNK (1u << (GEN_CHUNK_SHIFT - GEN_PAGE_SHIFT))
static uint32_t *gen_chunk[GEN_CHUNKS];
static uint32_t gen_now;                 // last generation handed out
static PlatMutex gen_lock = PLAT_MUTEX_INIT;
static uint64_t gen_pages[1024];
// The newest generation stamped on any page of each 2 MiB region (the write-watch snapshot regions below): the mirror
// sync skips regions with nothing newer than its pool's mirror.
#define REG_SHIFT 21
static uint32_t reg_max[RT_ADDRESS_LIMIT >> REG_SHIFT];

// Every write-watch query of the generation table (gen_lock held exclusively): calls, bytes and time since the last
// mirror summary, all consumers together; the queries that found written pages (they also flush TLBs) apart.
static uint64_t ww_calls, ww_bytes, ww_ticks, ww_dirty_calls, ww_dirty_ticks, ww_pages;

static uint64_t ww_query(uint64_t addr, uint64_t size) {
    uint64_t t0 = qpc();
    uint64_t n = mem_written_pages(addr, size, gen_pages, sizeof gen_pages / sizeof *gen_pages);
    uint64_t dt = qpc() - t0;
    ww_ticks += dt, ww_calls++, ww_bytes += size;
    if (n && n != UINT64_MAX) ww_dirty_calls++, ww_dirty_ticks += dt, ww_pages += n;
    return n;
}

// Frozen regions: a 2 MiB region whose pages nothing wrote for freeze_idle submissions is made read-only
// (memory.c mem_freeze), and write-watch queries skip it until a write or a file read thaws it. Most of the pool memory
// the mirror and the texture checks cover is static (meshes, textures), and a query costs about 1 us per MiB (4-5 on an
// 8th-gen i7), so this keeps the queries to the regions the CPU writes. The region need not lie wholly in pools: NVN
// pools are small and not 2 MiB aligned, so most regions also hold other guest memory, and a rule that refused those
// left 340 of 436 queried MiB a frame unfrozen in town although nothing had written them for 300 submissions. The
// other memory is safe to freeze for the same reason pools are: the only kernel writes into guest memory are file
// reads, which thaw their buffer first (fs_host.c, romfs.c), and every user-mode write faults and thaws.
#define FREEZE_PER_SUB 32
static int freeze_idle;                       // 0: off
static uint32_t ww_ep = 1;                    // gen_lock: the submission being recorded (vk_mem_mirror_begin)
static uint32_t reg_last[RT_ADDRESS_LIMIT >> REG_SHIFT];    // gen_lock: ww_ep of the region's last stamp
static uint32_t reg_tried[RT_ADDRESS_LIMIT >> REG_SHIFT];   // gen_lock: ww_ep of its last freeze candidacy
static uint32_t *fcand;                       // gen_lock: regions to try at the next freeze pass
static int nfcand, cfcand;
static uint64_t n_frz_refused;                // gen_lock: candidates mem_freeze refused

static uint32_t *gen_slot(uint64_t page_addr, int create) {
    uint64_t ci = page_addr >> GEN_CHUNK_SHIFT;
    if (ci >= GEN_CHUNKS) return NULL;
    if (!gen_chunk[ci]) {
        if (!create) return NULL;
        gen_chunk[ci] = calloc(GEN_PER_CHUNK, sizeof(uint32_t));
        if (!gen_chunk[ci]) rt_fatal("vk: out of memory for page generations");
    }
    return &gen_chunk[ci][(page_addr >> GEN_PAGE_SHIFT) & (GEN_PER_CHUNK - 1)];
}

// gen_lock held exclusively; g is the newest generation handed out.
static void stamp_page(uint64_t a, uint32_t g) {
    uint32_t *s = gen_slot(a, 1);
    if (!s) return;
    *s = g;
    reg_max[a >> REG_SHIFT] = g;
    reg_last[a >> REG_SHIFT] = ww_ep;
}

static void stamp_range(uint64_t lo, uint64_t hi, uint32_t g) {
    for (uint64_t a = lo; a < hi; a += 1ull << GEN_PAGE_SHIFT) stamp_page(a, g);
}

void vk_guest_written(uint64_t addr, uint64_t size) {
    if (!size || nvn_gpu_only(addr)) return;
    uint64_t lo = addr & ~0xfffull, hi = (addr + size + 0xfff) & ~0xfffull;
    plat_mutex_lock(&gen_lock);
    stamp_range(lo, hi, ++gen_now);
    plat_mutex_unlock(&gen_lock);
}

// A new generation: every page stamped before the call has an older one, every page a later query stamps a newer one.
uint32_t vk_mem_gen_mark(void) {
    plat_mutex_lock(&gen_lock);
    uint32_t g = ++gen_now;
    plat_mutex_unlock(&gen_lock);
    return g;
}

int vk_mem_changed(uint64_t addr, uint64_t size, uint32_t since, uint32_t *now) {
    if (!size) { *now = since; return 0; }
    uint64_t lo = addr & ~0xfffull, hi = (addr + size + 0xfff) & ~0xfffull;
    plat_mutex_lock(&gen_lock);
    uint32_t g = ++gen_now;
    int tracked = 1, frozen = 1;
    for (uint64_t a = lo & ~((1ull << REG_SHIFT) - 1); a < hi && frozen; a += 1ull << REG_SHIFT) frozen = mem_frozen(a);
    while (!frozen) {
        uint64_t n = ww_query(lo, hi - lo);
        if (n == UINT64_MAX) { tracked = 0; break; }
        for (uint64_t k = 0; k < n; k++) stamp_page(gen_pages[k], g);
        if (n < sizeof gen_pages / sizeof *gen_pages) break;   // a full answer may have left pages for the next call
    }
    int changed = 0;
    for (uint64_t a = lo; tracked && a < hi && !changed; a += 1ull << GEN_PAGE_SHIFT) {
        uint32_t *s = gen_slot(a, 0);
        if (s && *s > since) changed = 1;
    }
    plat_mutex_unlock(&gen_lock);
    *now = g;
    return tracked ? changed : -1;
}

// Write-watch snapshots per submission: the guest address space in 2 MiB regions, each queried at most once per epoch
// (a guest submission), at the first check that covers it. A query costs about 1.3 us plus 0.55 us per MiB, so one per
// region instead of one per texture. The snapshot only adds observations to the generation table: a page written
// before it carries a generation newer than any check before it, and a page written after it keeps its OS bit until
// the next query over it (at the latest the next epoch's snapshot).
#define SNAP_SHIFT 21
#define SNAP_REGIONS (RT_ADDRESS_LIMIT >> SNAP_SHIFT)
static uint32_t snap_at[SNAP_REGIONS];      // epoch of the region's last snapshot; 0 never
static uint8_t snap_untracked[SNAP_REGIONS];
static uint64_t n_snap_checks, n_snap_calls, n_snap_untracked;

static void note_freeze_candidate(uint64_t rk) {   // gen_lock held exclusively
    if (freeze_idle && ww_ep - reg_last[rk] >= (uint32_t)freeze_idle &&
        ww_ep - reg_tried[rk] >= (uint32_t)freeze_idle) {
        reg_tried[rk] = ww_ep;
        if (nfcand == cfcand) grow((void **)&fcand, &cfcand, sizeof *fcand);
        fcand[nfcand++] = (uint32_t)rk;
    }
}

// gen_lock held exclusively. Queries the regions r0..r1 that were not snapped in epoch, one query per run of them;
// returns the number of queries.
static uint64_t snap_regions(uint64_t r0, uint64_t r1, uint32_t epoch) {
    uint32_t g = 0;
    uint64_t calls = 0;
    for (uint64_t r = r0; r <= r1;) {
        if (snap_at[r] == epoch) { r++; continue; }
        if (mem_frozen(r << SNAP_SHIFT)) {   // nothing in it changed since its freeze
            snap_at[r] = epoch, snap_untracked[r] = 0;
            r++;
            continue;
        }
        uint64_t k = r;   // one query over a run of regions not seen in this epoch
        while (k + 1 <= r1 && snap_at[k + 1] != epoch && !mem_frozen((k + 1) << SNAP_SHIFT)) k++;
        uint64_t a = r << SNAP_SHIFT, b = (k + 1) << SNAP_SHIFT;
        int tracked = 1;
        if (!g) g = ++gen_now;
        for (;;) {
            uint64_t n = ww_query(a, b - a);
            if (n == UINT64_MAX) { tracked = 0; break; }
            for (uint64_t j = 0; j < n; j++) stamp_page(gen_pages[j], g);
            if (n < sizeof gen_pages / sizeof *gen_pages) break;
        }
        calls++;
        for (uint64_t j = r; j <= k; j++) {
            snap_at[j] = epoch, snap_untracked[j] = (uint8_t)!tracked;
            if (tracked) note_freeze_candidate(j);
        }
        r = k + 1;
    }
    return calls;
}

int vk_mem_changed_snap(uint64_t addr, uint64_t size, uint32_t since, uint32_t epoch, uint32_t *now) {
    if (!size) { *now = since; return 0; }
    uint64_t lo = addr & ~0xfffull, hi = (addr + size + 0xfff) & ~0xfffull;
    uint64_t r0 = lo >> SNAP_SHIFT, r1 = (hi - 1) >> SNAP_SHIFT;
    if (!epoch || r1 >= SNAP_REGIONS) return vk_mem_changed(addr, size, since, now);
    int excl = 0;
    plat_mutex_lock_shared(&gen_lock);
    for (uint64_t r = r0; r <= r1; r++)
        if (snap_at[r] != epoch) { excl = 1; break; }
    if (excl) {
        plat_mutex_unlock_shared(&gen_lock);
        plat_mutex_lock(&gen_lock);
        n_snap_calls += snap_regions(r0, r1, epoch);
    }
    int untracked = 0, changed = 0;
    for (uint64_t r = r0; r <= r1; r++) untracked |= snap_untracked[r];
    // Pages only in regions stamped after since (reg_max; REG_SHIFT is SNAP_SHIFT): an unchanged texture of 4 MiB was
    // 1,024 page reads, at about 1,100 texture checks a frame.
    for (uint64_t r = r0; !untracked && r <= r1 && !changed; r++) {
        if (reg_max[r] <= since) continue;
        uint64_t a = r << REG_SHIFT > lo ? r << REG_SHIFT : lo, b = (r + 1) << REG_SHIFT < hi ? (r + 1) << REG_SHIFT : hi;
        for (; a < b && !changed; a += 1ull << GEN_PAGE_SHIFT) {
            uint32_t *s = gen_slot(a, 0);
            if (s && *s > since) changed = 1;
        }
    }
    *now = gen_now;   // every observation so far is in the table
    __atomic_add_fetch(&n_snap_checks, 1, __ATOMIC_RELAXED);
    if (untracked) __atomic_add_fetch(&n_snap_untracked, 1, __ATOMIC_RELAXED);
    if (excl) plat_mutex_unlock(&gen_lock);
    else plat_mutex_unlock_shared(&gen_lock);
    return untracked ? -1 : changed;
}

void vk_mem_snap_stats(uint64_t *checks, uint64_t *calls, uint64_t *untracked) {
    *checks = __atomic_exchange_n(&n_snap_checks, 0, __ATOMIC_RELAXED);
    *calls = __atomic_exchange_n(&n_snap_calls, 0, __ATOMIC_RELAXED);
    *untracked = __atomic_exchange_n(&n_snap_untracked, 0, __ATOMIC_RELAXED);
}

// ---------------------------------------------------------------- dirty census (XCX_TRACE=perf)
// What a device-local mirror of the buffer-bound pools would upload. The replay notes every
// imported pool it binds as a vertex, index, uniform, storage or indirect buffer (vk_mem_bound_note). At the start of
// each submit one write-watch query per run of such pools stamps the pages written since with a new generation, in the
// shared generation table (no second consumer of the OS bits: texture checks see the stamps), and the pages of those
// pools are counted:
// - eager: pages stamped after the previous submit's scan, in every buffer-bound pool (upload at every submit);
// - lazy: pages stamped after the pool's previous count, in pools the previous submit bound (upload when bound);
// - first use: the size of a pool the first time it is bound (a mirror copies the whole pool then).
// Classes: CPU_CACHED, CPU_UNCACHED, other (CPU_NO_ACCESS). Logged as `mem: dirty` every 60 frames.
#define DIRTY_UNSYNCED UINT32_MAX
#define DIRTY_GAP 0x100000ull   // pools closer than this share one query (the gap's pages are stamped too)
#define DIRTY_WIN 60
enum { DC_CACHED, DC_UNC, DC_OTHER, DC_N };
typedef struct {
    uint64_t eager[DC_N], lazy[DC_N], first[DC_N];
    uint64_t submits, queries, scan_ns, sub_max, frames;
} DirtyAcc;
static uint32_t dirty_sub = 1, dirty_gen;   // submit lock: the current submit number, generation of the last scan
static uint64_t first_pending[DC_N], ever_n[DC_N], ever_bytes[DC_N];   // submit lock
static PoolRec **dlist;                     // submit lock: the buffer-bound pools of a scan
static int dcap;
static PlatMutex dirty_lock = PLAT_MUTEX_INIT;   // everything below
static DirtyAcc dfr, dwin;                  // this frame, this window
static uint32_t dwin_kib[DIRTY_WIN][DC_N];  // eager KiB of each frame of the window
static uint64_t live_n[DC_N], live_bytes[DC_N], live_untracked, ever_snap_n[DC_N], ever_snap_bytes[DC_N];

static int dc_class(const PoolRec *r) {
    int c = rec_class(r);
    return c == VK_MCLS_HOST_CACHED ? DC_CACHED : c == VK_MCLS_HOST_UNC ? DC_UNC : DC_OTHER;
}

void vk_mem_bound_note(void *pool) {
    PoolRec *r = pool;
    if (r->bound_sub == dirty_sub) return;
    r->bound_sub = dirty_sub;
    if (r->bufbound) return;
    r->bufbound = 1, r->synced_gen = DIRTY_UNSYNCED;
    int k = dc_class(r);
    ever_n[k]++, ever_bytes[k] += r->size, first_pending[k] += r->size;
}

static uint64_t page_lo(const PoolRec *r) { return r->lo & ~0xfffull; }
static uint64_t page_hi(const PoolRec *r) { return (r->lo + r->size + 0xfff) & ~0xfffull; }

// gen_lock held exclusively. 0: the range is not write-watched.
static int query_stamp(uint64_t lo, uint64_t hi, uint32_t g) {
    for (;;) {
        uint64_t n = ww_query(lo, hi - lo);
        if (n == UINT64_MAX) return 0;
        for (uint64_t k = 0; k < n; k++) stamp_page(gen_pages[k], g);
        if (n < sizeof gen_pages / sizeof *gen_pages) return 1;
    }
}

// ---------------------------------------------------------------- shadow storage
// Where importing guest memory costs too much (Linux: re-protecting pages that amdgpu imported as a userptr
// invalidates the buffer, about 1.3 ms per 16 MiB at the next submit, and the import's write pinning clears the
// write watch), a CPU-visible pool gets a host-visible buffer of its own instead, at the offsets the import would have:
// - CPU -> shadow: right before each submit (vk_mem_shadow_sync), the pools the replay resolved since the last one are
//   queried for written pages; pages stamped after a pool's sgen are copied in by the CPU.
// - GPU -> guest: the replay notes each GPU write into CPU-visible memory at record time (vk_mem_gpu_pending) and
//   reports it at the fence (vk_gpu_written), which copies those bytes back into guest memory.
// - A noted range is the whole bound range, not the bytes the shader stores, and the game also writes such ranges from
//   the CPU: XCX 2.0.0's movie draws (the opening, in buffer mode through ov_movie.c) bind a 32-byte storage block a
//   vertex shader writes every frame and the CPU clears every frame. While a range is pending, so in every frame when a
//   submission writes it each frame, the two sides merge byte by byte against the bytes they last agreed on (the
//   range's base, taken from the shadow when it is noted): a byte the guest changed since then is the CPU's and goes
//   into the shadow at the sync; at the fence only bytes the guest left at that value take the GPU's. Copying the
//   whole range either way lost the CPU's clear: the GPU kept its first frame's values and the movie its first picture.
// XCX_SHADOW=1/0 forces the mode on or off; the default is on for Linux.
typedef struct {
    uint64_t lo, hi;
    uint8_t *base;   // hi - lo bytes both sides last agreed on; NULL outside shadow storage (the CPU copies skip it)
} SRange;
static PlatMutex shadow_lock = PLAT_MUTEX_INIT;   // after pool_lock; before gen_lock
static PoolRec **stouch;                          // shadow_lock: pools resolved since the last sync
static int nstouch, cstouch;
static SRange *spend;                             // shadow_lock: GPU writes recorded and not copied back yet
static int nspend, cspend;
static uint64_t s_direct_pending, s_direct_written, s_direct_ticks;   // uncached shadow reads under shadow_lock
static int64_t s_live_n, s_live_bytes;            // shadow_lock
static uint64_t s_syncs, s_copied, s_queries, s_untracked, s_wb_bytes, s_ticks, s_noted, s_base_bytes, s_base_max;   // shadow_lock: since the last log

static int shadow_pool(VkCtx *c, PoolRec *r, uint64_t addr, uint64_t size) {
    r->import_lo = addr & ~0xfffull;
    r->import_hi = (addr + size + 0xfff) & ~0xfffull;
    uint64_t n = r->import_hi - r->import_lo;
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = n, .usage = pool_usage(c),
                             .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    // Cached where the device has it: the fence copies read it back on the CPU.
    VmaAllocationCreateInfo ai = {.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT,
                                  .requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                  .preferredFlags = VK_MEMORY_PROPERTY_HOST_CACHED_BIT};
    VmaAllocationInfo info;
    int candidate = shadow_vram && (r->flags & NVN_MEMORY_POOL_FLAGS_SHADER_CODE) && size >= (16ull << 20);
    VkResult res = VK_ERROR_FEATURE_NOT_PRESENT;
    if (candidate) {
        uint32_t host = 0, local = 0;
        for (uint32_t i = 0; i < c->mem_props.memoryTypeCount; i++) {
            const VkMemoryType *type = &c->mem_props.memoryTypes[i];
            const VkMemoryHeap *heap = &c->mem_props.memoryHeaps[type->heapIndex];
            if ((type->propertyFlags & ai.requiredFlags) != ai.requiredFlags) continue;
            if (!(heap->flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) &&
                !(type->propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
                host |= 1u << i;
            else if ((type->propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) && heap->size >= (8ull << 30))
                local |= 1u << i;
        }
        // Only opt in when a retry can exclude every local heap, including small BAR windows.
        // As in mirror_create, leave an eighth of the budget free and respect XCX_VRAM_LIMIT.
        if (host) ai.memoryTypeBits = host;
        uint64_t used, budget;
        int exact;
        if (host && local && vk_mem_vram(&used, &budget, &exact) && used <= budget - budget / 8 &&
            n <= budget - budget / 8 - used) {
            VmaAllocationCreateInfo device = ai;
            device.memoryTypeBits = local;
            device.requiredFlags |= VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            // VMA 3.4 checks the budget in CalcMemTypeParams before it promotes large allocations to dedicated.
            device.flags |= VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT | VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT;
            res = vmaCreateBuffer(c->vma, &bi, &device, &r->buf, &r->salloc, &info);
        }
    }
    if (res != VK_SUCCESS) res = vmaCreateBuffer(c->vma, &bi, &ai, &r->buf, &r->salloc, &info);
    if (res != VK_SUCCESS) {
        rt_log("vk: pool %#llx+%#llx: shadow allocation failed (%d)", (unsigned long long)addr, (unsigned long long)size,
               (int)res);
        r->buf = VK_NULL_HANDLE, r->salloc = NULL;
        return 0;
    }
    if (candidate) {
        const VkMemoryType *type = &c->mem_props.memoryTypes[info.memoryType];
        // vk_mem_resolve already binds this buffer and queues shadow_sync_pool. A second
        // device buffer would duplicate the whole pool and require another set of uploads.
        if (type->propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) r->direct = 1;
        if (rt_trace & RT_TRACE_PERF)
            rt_log("mem: %.1f MiB shader shadow: %s, type %u flags %#x, heap %u flags %#x", n / 1048576.0,
                   r->direct ? "VRAM" : "host", info.memoryType, type->propertyFlags, type->heapIndex,
                   c->mem_props.memoryHeaps[type->heapIndex].flags);
    }
    r->smap = info.pMappedData;
    plat_mutex_lock(&gen_lock);
    r->sgen = gen_now;   // the copy below holds every write stamped so far; later stamps are copied again
    plat_mutex_unlock(&gen_lock);
    memcpy(r->smap, (const void *)(uintptr_t)r->import_lo, n);
    plat_mutex_lock(&shadow_lock);
    s_live_n++, s_live_bytes += (int64_t)n;
    plat_mutex_unlock(&shadow_lock);
    plat_inc32(&n_imports);
    return 1;
}

static void shadow_touch(PoolRec *r) {
    plat_mutex_lock(&shadow_lock);
    if (!r->stouched) {
        if (nstouch == cstouch) grow((void **)&stouch, &cstouch, sizeof *stouch);
        stouch[nstouch++] = r;
        r->stouched = 1;
    }
    plat_mutex_unlock(&shadow_lock);
}

// vk_pool_fini, after the pool left the index: off the touched list before its record goes.
static void shadow_forget(PoolRec *r) {
    plat_mutex_lock(&shadow_lock);
    for (int i = 0; i < nstouch; i++)
        if (stouch[i] == r) { stouch[i] = stouch[--nstouch]; break; }
    s_live_n--, s_live_bytes -= (int64_t)(r->import_hi - r->import_lo);
    plat_mutex_unlock(&shadow_lock);
}

// shadow_lock held: the agreed bytes of every pending range over [a, b) become src's.
static void spend_agree(uint64_t a, uint64_t b, const uint8_t *src) {
    for (int k = 0; k < nspend; k++) {
        uint64_t p = spend[k].lo > a ? spend[k].lo : a, q = spend[k].hi < b ? spend[k].hi : b;
        if (spend[k].base && p < q) memcpy(spend[k].base + (p - spend[k].lo), src + (p - a), q - p);
    }
}

// shadow_lock held: the bytes of guest [a, b) that differ from a pending range's agreed bytes were written by the CPU
// since: they go into the shadow and become the agreed bytes. A byte some range without a base covers is left out.
static void shadow_merge(PoolRec *r, uint64_t a, uint64_t b) {
    int bare = 0;
    for (int k = 0; k < nspend; k++)
        if (!spend[k].base && spend[k].lo < b && spend[k].hi > a) bare = 1;
    for (int k = 0; k < nspend; k++) {
        uint64_t p = spend[k].lo > a ? spend[k].lo : a, q = spend[k].hi < b ? spend[k].hi : b;
        if (!spend[k].base || p >= q) continue;
        const uint8_t *g = (const uint8_t *)(uintptr_t)p, *base = spend[k].base + (p - spend[k].lo);
        if (!memcmp(g, base, q - p)) continue;
        for (uint64_t x = 0; x < q - p; x++) {
            uint8_t v = g[x];
            if (v == base[x]) continue;
            if (bare) {
                int skip = 0;
                for (int j = 0; j < nspend && !skip; j++) skip = !spend[j].base && spend[j].lo <= p + x && spend[j].hi > p + x;
                if (skip) continue;
            }
            r->smap[p + x - r->import_lo] = v;
            spend_agree(p + x, p + x + 1, &v);
            s_copied++;
        }
    }
}

// shadow_lock held: copies guest [a, b) into the shadow; over GPU writes not copied back yet (spend from index i on)
// only the bytes the CPU changed since both sides last agreed (shadow_merge).
static void shadow_copy(PoolRec *r, uint64_t a, uint64_t b, int i) {
    for (; i < nspend; i++)
        if (spend[i].lo < b && spend[i].hi > a) {
            if (spend[i].lo > a) shadow_copy(r, a, spend[i].lo, i + 1);
            if (spend[i].hi < b) shadow_copy(r, spend[i].hi, b, i + 1);
            shadow_merge(r, spend[i].lo > a ? spend[i].lo : a, spend[i].hi < b ? spend[i].hi : b);
            return;
        }
    memcpy(r->smap + (a - r->import_lo), (const void *)(uintptr_t)a, b - a);
    s_copied += b - a;
}

// shadow_lock and gen_lock held: stamps the pool's written pages and copies those newer than its shadow.
static void shadow_sync_pool(PoolRec *r) {
    uint64_t lo = r->import_lo, hi = r->import_hi;
    uint32_t g = ++gen_now;
    int tracked = 1;
    for (uint64_t a = lo; a < hi;) {   // one query per run of regions that are not frozen
        uint64_t b = (a | ((1ull << REG_SHIFT) - 1)) + 1;
        if (b > hi) b = hi;
        if (mem_frozen(a)) { a = b; continue; }
        while (b < hi && !mem_frozen(b)) b = b + (1ull << REG_SHIFT) < hi ? b + (1ull << REG_SHIFT) : hi;
        s_queries++;
        if (!query_stamp(a, b, g)) tracked = 0;
        else if (r->direct) {
            // A direct shadow bypasses mirror_sync and its snapshot. Keep feeding
            // idle regions to freeze_pass so every submit need not scan the entire pool.
            for (uint64_t j = a >> REG_SHIFT; j <= (b - 1) >> REG_SHIFT; j++) note_freeze_candidate(j);
        }
        a = b;
    }
    uint32_t since = r->sgen;
    r->sgen = gen_now;
    if (!tracked) {   // nothing tells which pages changed: all of them
        s_untracked++;
        shadow_copy(r, lo, hi, 0);
        return;
    }
    uint64_t run = 0;
    for (uint64_t k = lo >> REG_SHIFT; k <= (hi - 1) >> REG_SHIFT; k++) {
        uint64_t a = k << REG_SHIFT, b = a + (1ull << REG_SHIFT);
        if (a < lo) a = lo;
        if (b > hi) b = hi;
        const uint32_t *ch = gen_chunk[a >> GEN_CHUNK_SHIFT];   // a 2 MiB region lies in one chunk
        if (reg_max[k] <= since || !ch) {
            if (run) shadow_copy(r, run, a, 0), run = 0;
            continue;
        }
        for (uint64_t x = a; x < b; x += 1ull << GEN_PAGE_SHIFT) {
            int dirty = ch[(x >> GEN_PAGE_SHIFT) & (GEN_PER_CHUNK - 1)] > since;
            if (dirty && !run) run = x;
            else if (!dirty && run) shadow_copy(r, run, x, 0), run = 0;
        }
    }
    if (run) shadow_copy(r, run, hi, 0);
}

void vk_mem_shadow_sync(void) {
    if (!shadow_on) return;
    uint64_t t0 = qpc();
    plat_mutex_lock(&shadow_lock);
    if (nstouch) {
        plat_mutex_lock(&gen_lock);
        for (int i = 0; i < nstouch; i++) shadow_sync_pool(stouch[i]), stouch[i]->stouched = 0;
        plat_mutex_unlock(&gen_lock);
        s_syncs += (uint64_t)nstouch;
        nstouch = 0;
    }
    s_ticks += qpc() - t0;
    plat_mutex_unlock(&shadow_lock);
}

void vk_mem_gpu_pending(uint64_t addr, uint64_t size) {
    if (!shadow_on || !size) return;
    plat_mutex_lock_shared(&pool_lock);
    const pidx_ent *e = pidx_find(&pool_index, addr, size);
    const PoolRec *r = e ? e->buf : NULL;
    plat_mutex_lock(&shadow_lock);
    uint8_t *base = NULL;
    if (r && r->smap && addr >= r->import_lo && addr + size <= r->import_hi && (base = malloc(size))) {
        // Agreed so far: the shadow where no pending range covers the bytes (the last sync or write-back made both
        // sides equal there), else what the pending ones hold
        uint64_t start = r->direct && (rt_trace & RT_TRACE_PERF) ? qpc() : 0;
        memcpy(base, r->smap + (addr - r->import_lo), size);
        if (start) s_direct_pending += size, s_direct_ticks += qpc() - start;
        for (int k = 0; k < nspend; k++) {
            uint64_t p = spend[k].lo > addr ? spend[k].lo : addr, q = spend[k].hi < addr + size ? spend[k].hi : addr + size;
            if (spend[k].base && p < q) memcpy(base + (p - addr), spend[k].base + (p - spend[k].lo), q - p);
        }
    }
    if (nspend == cspend) grow((void **)&spend, &cspend, sizeof *spend);
    spend[nspend++] = (SRange){addr, addr + size, base};
    s_noted++;
    if (base) s_base_bytes += size, s_base_max = size > s_base_max ? size : s_base_max;
    plat_mutex_unlock(&shadow_lock);
    plat_mutex_unlock_shared(&pool_lock);
}

void vk_gpu_written(uint64_t addr, uint64_t size) {
    if (shadow_on && size) {
        plat_mutex_lock_shared(&pool_lock);
        const pidx_ent *e = pidx_find(&pool_index, addr, size);
        PoolRec *r = e ? e->buf : NULL;
        plat_mutex_lock(&shadow_lock);
        int me = -1;
        for (int i = 0; i < nspend && me < 0; i++)
            if (spend[i].lo == addr && spend[i].hi == addr + size) me = i;
        if (r && r->smap && addr >= r->import_lo && addr + size <= r->import_hi) {
            mem_thaw(addr, size);
            uint64_t start = r->direct && (rt_trace & RT_TRACE_PERF) ? qpc() : 0;
            uint8_t *g = (uint8_t *)(uintptr_t)addr;
            const uint8_t *s = r->smap + (addr - r->import_lo), *base = me >= 0 ? spend[me].base : NULL;
            if (!base || !memcmp(g, base, size)) {
                memcpy(g, s, size);
                spend_agree(addr, addr + size, s);
            } else {   // the CPU wrote some bytes since the last sync: those stay the CPU's for the next one to merge
                for (uint64_t x = 0; x < size; x++)
                    if (g[x] == base[x]) g[x] = s[x], spend_agree(addr + x, addr + x + 1, s + x);
            }
            if (start) s_direct_written += size, s_direct_ticks += qpc() - start;
            s_wb_bytes += size;
        }
        if (me >= 0) free(spend[me].base), spend[me] = spend[--nspend];
        plat_mutex_unlock(&shadow_lock);
        plat_mutex_unlock_shared(&pool_lock);
    }
    vk_guest_written(addr, size);
}

static void shadow_log(uint64_t frame) {
    if (!shadow_on) return;
    plat_mutex_lock(&shadow_lock);
    rt_log("mem: shadow at frame %llu: %lld pools %.1f MiB; since the last: %llu pool syncs, %llu queries, %.1f MiB "
           "copied in (%llu untracked), %.1f MiB written back, %.2f ms, %d GPU writes pending; %llu noted, %.1f MiB of agreed "
           "bytes, largest %llu",
           (unsigned long long)frame, (long long)s_live_n, s_live_bytes / 1048576.0, (unsigned long long)s_syncs,
           (unsigned long long)s_queries, s_copied / 1048576.0, (unsigned long long)s_untracked, s_wb_bytes / 1048576.0,
           qpc_ms(s_ticks), nspend, (unsigned long long)s_noted, s_base_bytes / 1048576.0, (unsigned long long)s_base_max);
    if (shadow_vram)
        rt_log("mem: VRAM shadow reads at frame %llu: %llu bytes pending, %llu bytes written back, %.3f ms",
               (unsigned long long)frame, (unsigned long long)s_direct_pending, (unsigned long long)s_direct_written,
               qpc_ms(s_direct_ticks));
    s_direct_pending = s_direct_written = s_direct_ticks = 0;
    s_syncs = s_queries = s_copied = s_untracked = s_wb_bytes = s_ticks = s_noted = s_base_bytes = s_base_max = 0;
    plat_mutex_unlock(&shadow_lock);
}

void vk_mem_dirty_submit(void) {
    if (!(rt_trace & RT_TRACE_PERF) || vk_mirror_on) return;   // the mirror's own line replaces the census
    uint64_t t0 = kern_now_ns();
    uint32_t prev = dirty_sub;   // the submit whose replay noted the bindings
    dirty_sub = prev + 1 ? prev + 1 : 1;
    uint64_t eager[DC_N] = {0}, lazy[DC_N] = {0}, ln[DC_N] = {0}, lb[DC_N] = {0}, untracked = 0, queries = 0;
    plat_mutex_lock_shared(&pool_lock);
    if (dcap < pool_index.n) {
        dcap = pool_index.n * 2;
        dlist = realloc(dlist, (size_t)dcap * sizeof *dlist);
        if (!dlist) rt_fatal("vk: out of memory for the dirty census");
    }
    int n = 0;
    for (int i = 0; i < pool_index.n; i++) {
        PoolRec *r = pool_index.e[i].buf;
        if (r->kind == POOL_IMPORT && r->bufbound) dlist[n++] = r;
    }
    plat_mutex_lock(&gen_lock);
    uint32_t g = ++gen_now, since = dirty_gen;
    dirty_gen = g;
    for (int i = 0; i < n;) {   // one query per run of pools (sorted by address)
        uint64_t lo = page_lo(dlist[i]), hi = page_hi(dlist[i]);
        int j = i + 1;
        for (; j < n && page_lo(dlist[j]) <= hi + DIRTY_GAP; j++)
            if (page_hi(dlist[j]) > hi) hi = page_hi(dlist[j]);
        queries++;
        int ok = query_stamp(lo, hi, g);
        for (int k = i; k < j; k++) {
            dlist[k]->untracked = 0;
            if (!ok) queries++, dlist[k]->untracked = (uint8_t)!query_stamp(page_lo(dlist[k]), page_hi(dlist[k]), g);
        }
        i = j;
    }
    uint64_t covered = 0;
    for (int i = 0; i < n; i++) {
        PoolRec *r = dlist[i];
        int k = dc_class(r);
        ln[k]++, lb[k] += r->size;
        int fresh = r->synced_gen == DIRTY_UNSYNCED, lz = !fresh && r->bound_sub == prev;
        uint32_t ls = r->synced_gen;
        if (fresh || r->bound_sub == prev) r->synced_gen = g;
        if (r->untracked) { untracked += r->size; continue; }
        if (fresh) continue;   // counted as first use
        uint64_t lo = page_lo(r), hi = page_hi(r), ne = 0, nl = 0;
        if (lo < covered) lo = covered;   // overlapping pools: each page once
        if (lo >= hi) continue;
        covered = hi;
        for (uint64_t a = lo; a < hi;) {
            uint64_t ci = a >> GEN_CHUNK_SHIFT, ce = (ci + 1) << GEN_CHUNK_SHIFT;
            if (ce > hi) ce = hi;
            const uint32_t *ch = ci < GEN_CHUNKS ? gen_chunk[ci] : NULL;
            if (ch)
                for (uint64_t x = a; x < ce; x += 1ull << GEN_PAGE_SHIFT) {
                    uint32_t v = ch[(x >> GEN_PAGE_SHIFT) & (GEN_PER_CHUNK - 1)];
                    ne += v > since;
                    nl += lz && v > ls;
                }
            a = ce;
        }
        eager[k] += ne << GEN_PAGE_SHIFT, lazy[k] += nl << GEN_PAGE_SHIFT;
    }
    plat_mutex_unlock(&gen_lock);
    plat_mutex_unlock_shared(&pool_lock);
    uint64_t tot = 0;
    for (int k = 0; k < DC_N; k++) tot += eager[k];
    plat_mutex_lock(&dirty_lock);
    for (int k = 0; k < DC_N; k++) {
        dfr.eager[k] += eager[k], dfr.lazy[k] += lazy[k], dfr.first[k] += first_pending[k];
        first_pending[k] = 0;
        live_n[k] = ln[k], live_bytes[k] = lb[k], ever_snap_n[k] = ever_n[k], ever_snap_bytes[k] = ever_bytes[k];
    }
    live_untracked = untracked;
    dfr.submits++, dfr.queries += queries;
    if (tot > dfr.sub_max) dfr.sub_max = tot;
    dfr.scan_ns += kern_now_ns() - t0;
    plat_mutex_unlock(&dirty_lock);
}

static void dirty_frame(uint64_t frame) {
    plat_mutex_lock(&dirty_lock);
    if (dwin.frames < DIRTY_WIN)
        for (int k = 0; k < DC_N; k++) dwin_kib[dwin.frames][k] = (uint32_t)(dfr.eager[k] >> 10);
    for (int k = 0; k < DC_N; k++) dwin.eager[k] += dfr.eager[k], dwin.lazy[k] += dfr.lazy[k], dwin.first[k] += dfr.first[k];
    dwin.submits += dfr.submits, dwin.queries += dfr.queries, dwin.scan_ns += dfr.scan_ns, dwin.frames++;
    if (dfr.sub_max > dwin.sub_max) dwin.sub_max = dfr.sub_max;
    memset(&dfr, 0, sizeof dfr);
    if (frame % DIRTY_WIN) { plat_mutex_unlock(&dirty_lock); return; }
    DirtyAcc w = dwin;
    uint32_t kib[DIRTY_WIN][DC_N];
    memcpy(kib, dwin_kib, sizeof kib);
    uint64_t lv[DC_N], lvb[DC_N], ev[DC_N], evb[DC_N], unt = live_untracked;
    for (int k = 0; k < DC_N; k++) lv[k] = live_n[k], lvb[k] = live_bytes[k], ev[k] = ever_snap_n[k], evb[k] = ever_snap_bytes[k];
    memset(&dwin, 0, sizeof dwin);
    plat_mutex_unlock(&dirty_lock);
    if (!w.frames) return;
    uint64_t fl[2][3][2];
    nvn_flush_stats(fl);
    double f = (double)w.frames, M = 1048576.0;
    uint64_t sub_tot = 0;
    for (int k = 0; k < DC_N; k++) sub_tot += w.eager[k];
#define C3(a, d) (a)[0] / (d), (a)[1] / (d), (a)[2] / (d)
    rt_log("mem: dirty frame %llu: frames %llu submits_per_frame %.2f; per frame, cached/uncached/other: eager_mib "
           "%.3f/%.3f/%.3f lazy_mib %.3f/%.3f/%.3f first_mib %.3f/%.3f/%.3f flush_pool_calls %.1f/%.1f/%.1f "
           "flush_pool_mib %.3f/%.3f/%.3f flush_buf_calls %.1f/%.1f/%.1f flush_buf_mib %.3f/%.3f/%.3f; per submit: "
           "avg_mib %.3f max_mib %.3f; mirror: live_pools %llu/%llu/%llu live_mib %.1f/%.1f/%.1f ever_pools %llu/%llu/%llu "
           "ever_mib %.1f/%.1f/%.1f untracked_mib %.1f; cost: queries_per_frame %.1f scan_ms_per_frame %.3f",
           (unsigned long long)frame, (unsigned long long)w.frames, w.submits / f,
           C3(w.eager, f * M), C3(w.lazy, f * M), C3(w.first, f * M),
           fl[0][0][0] / f, fl[0][1][0] / f, fl[0][2][0] / f, fl[0][0][1] / f / M, fl[0][1][1] / f / M, fl[0][2][1] / f / M,
           fl[1][0][0] / f, fl[1][1][0] / f, fl[1][2][0] / f, fl[1][0][1] / f / M, fl[1][1][1] / f / M, fl[1][2][1] / f / M,
           w.submits ? sub_tot / (double)w.submits / M : 0.0, w.sub_max / M,
           (unsigned long long)lv[0], (unsigned long long)lv[1], (unsigned long long)lv[2], C3(lvb, M),
           (unsigned long long)ev[0], (unsigned long long)ev[1], (unsigned long long)ev[2], C3(evb, M), unt / M,
           w.queries / f, w.scan_ns / 1e6 / f);
#undef C3
    char line[DIRTY_WIN * 36 + 64];
    size_t k = (size_t)snprintf(line, sizeof line, "mem: dirty frames KiB cached/uncached/other:");
    for (uint64_t i = 0; i < w.frames && i < DIRTY_WIN; i++)
        k += (size_t)snprintf(line + k, k < sizeof line ? sizeof line - k : 0, " %u/%u/%u", kib[i][0], kib[i][1], kib[i][2]);
    rt_log("%s", line);
}

// ---------------------------------------------------------------- VRAM mirror of buffer-bound pools
// An imported pool keeps vertices, indices, constants
// and storage buffers in system memory, so a discrete GPU reads them over PCIe on every draw (GTX 1050 Ti and RTX
// 3090 Ti: about 110 ms of GPU time per frame in the field). In mirror mode (device class discrete, XCX_MEMORY) an
// imported pool gets a device-local buffer over its imported range on the first safe binding as a vertex,
// index, uniform, storage or indirect buffer (vk_mem_use). From then on those bindings, and the buffer copies, fills
// and uniform updates that touch the pool (vk_mem_pick), use the mirror at the same offsets. Guest memory stays what
// the CPU reads and writes; textures and every host path that reads or writes pool bytes keep using it.
// - CPU -> mirror: the first access of a submission to a mirror syncs it (mirror_sync): the 2 MiB write-watch
//   snapshots of its regions for this epoch (snap_regions, shared with the texture checks: the OS bits keep one
//   consumer, the shared page generations) and every page stamped after the mirror's mgen goes into a copy; so do the
//   nvnMemoryPoolFlushMappedRange ranges. The first use copies the whole range. The copies run in a prologue command
//   buffer that vk_sync.c submits right before the part that accessed the mirror first, between full barriers.
//   vk_mem_mirror_begin snaps the regions of the pools the previous submission accessed in a few merged queries.
// - GPU -> guest: what the replay writes into a mirror (storage buffers its shaders write, buffer copies, fills,
//   uniform updates, texture-to-buffer copies: vk_mem_gpu_wrote) goes back into the imported buffer at the end of the
//   submission, exact byte ranges, before the fence signals (vk_mem_mirror_end).
// - XCX_MEMORY=verify: every submission also copies up to VERIFY_BYTES of mirror pages, round robin, into host memory;
//   at its fence the pages the CPU has not written since their sync are compared with guest memory.
// A pool whose mirror would not fit the VRAM budget gets its mirror in host memory instead (issue 28: a 420 MiB pool on
// a 4 GB card). The point of a mirror there is not speed but the sync: the GPU reads the bytes as of the submission,
// while an imported pool is read live, and the game rewrites vertex and storage data after its submit with no fence, so
// late draws of the frame read the next frame's half-written data (the whole scene torn apart for a few frames).
// Untracked or overlapping pools stay imported. XCX_MEM_MIRROR_RETRY lets a pool refused for lack of
// memory try again at a later binding. vk_mem_mirror_begin invalidates cached spans on every submission.
#define VERIFY_BYTES (4u << 20)
#define VERIFY_SAMPLES 64
#define VERIFY_LOG 16
enum { MR_BUDGET, MR_UNTRACKED, MR_OVERLAP, MR_ALLOC, MR_N };

int vk_mirror_on;
static int mirror_verify;
static int mirror_retry;
static uint64_t retry_frame;           // replay: constant throughout a submission
static int mirror_snap = 1;            // XCX_MIRROR_SNAPSHOT: the prologue copies come from a CPU copy made at the submit
static int mirror_snap_check;          // XCX_MIRROR_SNAPSHOT=check: at the fence, compare the copy with guest memory
static int mirror_gap = 2;             // pre-snap: hot pools at most this many 2 MiB regions apart share one query
static PoolRec **mlist;                // pool_lock: mirrored pools by import_lo
static int nm, mcap;
static uint32_t msub;                  // replay: number of the submission being recorded
static uint32_t mepoch;                // replay: its write-watch snapshot epoch (vk_texture_epoch)
typedef struct { PoolRec *r; uint64_t off, size; } MRange;
static MRange *pend, *wbl;             // replay: copies for the next prologue; GPU writes into mirrors this submission
static int npend, cpend, nwbl, cwbl;
static VkBufferCopy *mregions;         // replay: vkCmdCopyBuffer regions
static int cregions;
static PlatMutex flush_lock = PLAT_MUTEX_INIT;

typedef struct {
    uint64_t subs, syncs, upload_bytes, upload_copies, first_n, first_bytes, wb_bytes, wb_copies, wb_ranges;
    uint64_t presnap_queries, sync_queries, presnap_t, sync_t, prologues, presnap_bytes;
    uint64_t snap_bytes, live_bytes, snap_t;   // prologue copies through a submit-time snapshot / live; memcpy time
} MirrorAcc;
static MirrorAcc mrep;                 // replay: this submission
static MirrorAcc macc;                 // mirror_stat_lock: since the last summary
static PlatMutex mirror_stat_lock = PLAT_MUTEX_INIT;
static volatile int64_t m_live_n, m_live_bytes, m_refused_n[MR_N], m_refused_bytes[MR_N];
static volatile int64_t m_host_n, m_host_bytes;   // mirrors in host memory (counted apart from m_live_*)
static volatile int64_t m_host_logged;            // all of them ever made: caps the log line in mirror_create
static volatile int64_t m_flush_calls, m_flush_bytes, v_pages, v_skipped, v_mismatch;

static void eager_cap_init(void);

static void mirror_mode(int discrete) {
    const char *e = cfg_value("XCX_MEMORY");
    int mode = discrete ? 1 : 0;   // 0 import, 1 mirror, 2 verify
    const char *why = discrete ? "auto, discrete gpu" : "auto, uma";
    if (strcmp(e, "auto")) {
        if (!strcmp(e, "import")) mode = 0, why = "XCX_MEMORY=import";
        else if (!strcmp(e, "mirror")) mode = 1, why = "XCX_MEMORY=mirror";
        else if (!strcmp(e, "verify")) mode = 2, why = "XCX_MEMORY=verify";
        else rt_log("mem: XCX_MEMORY=%s is not import, mirror, verify or auto: auto", e);
    }
    vk_mirror_on = mode > 0;
    mirror_retry = rt_knob("MEM_MIRROR_RETRY", "0");
    coverage_on = vk_mirror_on && TEST_HOOKS_ON() && test_key_set("XCX_MIRROR_COVERAGE");
    mirror_verify = mode == 2;
    const char *sn = cfg_get("XCX_MIRROR_SNAPSHOT");
    mirror_snap = !sn || !*sn || strcmp(sn, "0");
    mirror_snap_check = sn && !strcmp(sn, "check");
    const char *g = cfg_get("XCX_MIRROR_GAP");
    mirror_gap = g && *g ? atoi(g) : 2;
    if (mirror_gap < 0) mirror_gap = 0;
    // Submissions a region stays unwritten before it is frozen. 60 rather than 300: in a fight 100 of the 257 MiB
    // queried a frame lay in regions idle for 30-299 submissions, and a thaw by a write costs about 60 us.
    const char *fi = cfg_get("XCX_FREEZE_IDLE");
    freeze_idle = fi && *fi ? atoi(fi) : 60;
    if (freeze_idle < 0) freeze_idle = 0;
    const char *sh = cfg_get("XCX_SHADOW");
#ifdef _WIN32
    shadow_on = sh && *sh && strcmp(sh, "0");
#else
    shadow_on = !sh || !*sh || strcmp(sh, "0");
    const char *vram = cfg_get("XCX_SHADOW_VRAM");
    shadow_vram = vram && !strcmp(vram, "1") && discrete;
#endif
    if (shadow_on) rt_log("mem: shadow storage: CPU-visible pools are host-visible copies of guest memory, not imports%s",
                          sh && *sh ? " (XCX_SHADOW)" : "");
    if (vk_mirror_on && vk_replay_async() && cfg_bool("XCX_MIRROR_COW")) {
        const char *mode_s = cfg_get("XCX_MIRROR_COW_MODE");
        if (mode_s && !strcmp(mode_s, "lazy")) {
            const char *bk = cfg_get("XCX_MIRROR_COW_BLOCK"), *mb = cfg_get("XCX_MIRROR_COW_MIB");
            int kib = bk && *bk ? atoi(bk) : 64, shift = 12;
            while (shift < 21 && (1 << (shift - 10)) < kib) shift++;
            uint64_t mib = mb && *mb ? strtoull(mb, NULL, 0) : 256;
            mem_cow_init(shift, mib << 20);
            cow_on = mem_cow_on();
            rt_log("mem: copy-on-write snapshot %s: %d KiB blocks, %llu MiB for saved copies (XCX_MIRROR_COW_MODE=lazy)",
                   cow_on ? "on" : "off (no arena)", 1 << (shift - 10), (unsigned long long)mib);
        } else {
            if (mode_s && *mode_s && strcmp(mode_s, "eager"))
                rt_log("mem: XCX_MIRROR_COW_MODE=%s is not eager or lazy: eager", mode_s);
            eager_on = 1;
            eager_cap_init();
        }
    }
    rt_log("mem: mode %s (%s): %s%s", mode == 2 ? "verify" : mode ? "mirror" : "import", why,
           mode ? "pools used as buffers get a device-local mirror" : "every CPU-visible pool is imported host memory",
           mode && !mirror_snap ? "; XCX_MIRROR_SNAPSHOT=0: mirror syncs read guest memory when the GPU runs them" : "");
}

static void range_add(MRange **a, int *n, int *cap, PoolRec *r, uint64_t off, uint64_t size) {
    if (*n && (*a)[*n - 1].r == r && (*a)[*n - 1].off + (*a)[*n - 1].size == off) {
        (*a)[*n - 1].size += size;
        return;
    }
    if (*n == *cap) grow((void **)a, cap, sizeof **a);
    (*a)[(*n)++] = (MRange){r, off, size};
}

static int range_cmp(const void *x, const void *y) {
    const MRange *a = x, *b = y;
    if (a->r != b->r) return (uintptr_t)a->r < (uintptr_t)b->r ? -1 : 1;
    return a->off < b->off ? -1 : a->off > b->off;
}

// Records the ranges as one vkCmdCopyBuffer per pool, overlapping and adjacent ranges merged; to_mirror: buf -> mbuf,
// else mbuf -> buf. Returns the commands recorded; adds what they move to *bytes and *copies.
static int copy_ranges(VkCommandBuffer cb, MRange *a, int n, int to_mirror, uint64_t *bytes, uint64_t *copies) {
    qsort(a, (size_t)n, sizeof *a, range_cmp);
    int rec = 0;
    for (int i = 0; i < n;) {
        PoolRec *r = a[i].r;
        uint64_t lim = r->import_hi - r->import_lo;
        int k = 0;
        for (; i < n && a[i].r == r; i++) {
            uint64_t lo = a[i].off, hi = a[i].off + a[i].size;
            if (hi > lim) hi = lim;
            if (lo >= hi) continue;
            if (k && lo <= mregions[k - 1].srcOffset + mregions[k - 1].size) {
                uint64_t end = mregions[k - 1].srcOffset + mregions[k - 1].size;
                if (hi > end) mregions[k - 1].size += hi - end;
                continue;
            }
            if (k == cregions) grow((void **)&mregions, &cregions, sizeof *mregions);
            mregions[k++] = (VkBufferCopy){lo, lo, hi - lo};
        }
        if (!k) continue;
        if (to_mirror) vkCmdCopyBuffer(cb, r->buf, r->mbuf, (uint32_t)k, mregions);
        else vkCmdCopyBuffer(cb, r->mbuf, r->buf, (uint32_t)k, mregions);
        rec++;
        for (int j = 0; j < k; j++) *bytes += mregions[j].size;
        *copies += (uint64_t)k;
    }
    return rec;
}

static void mbarrier(VkCommandBuffer cb, VkPipelineStageFlags2 ss, VkAccessFlags2 sa, VkPipelineStageFlags2 ds,
                     VkAccessFlags2 da) {
    VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = ss, .srcAccessMask = sa,
                           .dstStageMask = ds, .dstAccessMask = da};
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
    vkCmdPipelineBarrier2(cb, &di);
}

// Like TotK Recomp runtime/vk_memory.c mirror_retry_pass, allow one large pool on its own. Charge
// the attempt even if allocation fails. Retry on a safe binding so a dead or unused pool needs no list.
static int retry_due(PoolRec *r) {
    static uint64_t window, bytes;
    static unsigned attempts;
    if (retry_frame < r->retry_at) return 0;
    if (retry_frame - window >= 30) {
        window = retry_frame;
        attempts = 0;
        bytes = 0;
    }
    uint64_t n = r->import_hi - r->import_lo;
    if (attempts >= 32 || (attempts && bytes + n > (64ull << 20))) return 0;
    attempts++;
    bytes += n;
    return 1;
}

static void retry_later(PoolRec *r) {
    if (!mirror_retry) return;
    r->mstate = MS_RETRY;
    r->retry_at = retry_frame + (30u << r->backoff);
    if (r->backoff < 6) r->backoff++;
}

static void refuse(PoolRec *r, int why, const char *what) {
    r->mstate = MS_REFUSED;
    uint64_t n = r->import_hi - r->import_lo;
    if (why == MR_BUDGET) retry_later(r);
    if (plat_inc64(&m_refused_n[why]) <= 4) {
        char f[160];
        flag_names(r->flags, f, sizeof f);
        rt_log("mem: pool %#llx+%#llx (%s) stays imported: %s", (unsigned long long)r->lo, (unsigned long long)r->size,
               f, what);
    }
    plat_add64(&m_refused_bytes[why], (int64_t)n);
}

// Replay thread: the pool's mirror on its first buffer use or a retry after a shortage.
static void mirror_create(PoolRec *r) {
    VkCtx *c = vk_ctx();
    uint64_t n = r->import_hi - r->import_lo;
    r->mstate = MS_REFUSED;
    __atomic_add_fetch(&mirror_gen, 1, __ATOMIC_RELEASE);
    if (r->kind != POOL_IMPORT || !r->buf || !n) return;
    plat_mutex_lock_shared(&pool_lock);
    int i = pidx_upper(&pool_index, r->lo) - 1;
    while (i >= 0 && pool_index.e[i].buf != r) i--;
    int alone = i >= 0 && (i == 0 || pool_index.maxhi[i - 1] <= pool_index.e[i].lo) &&
                (i + 1 == pool_index.n || pool_index.e[i + 1].lo >= pool_index.e[i].hi);
    plat_mutex_unlock_shared(&pool_lock);
    if (i < 0) return;   // finalized meanwhile
    if (!alone) return refuse(r, MR_OVERLAP, "it overlaps another pool");
    uint64_t r0 = r->import_lo >> SNAP_SHIFT, r1 = (r->import_hi - 1) >> SNAP_SHIFT;
    if (r1 >= SNAP_REGIONS) return refuse(r, MR_UNTRACKED, "outside the write-watched address space");
    uint64_t used, budget;
    int exact, host = vk_mem_vram(&used, &budget, &exact) && used + n + budget / 8 > budget;
    uint32_t host_types = 0;
    // A retry should not turn a temporary VRAM shortage into a permanent second host copy.
    if (host && r->backoff) return refuse(r, MR_BUDGET, "still short of device memory");
    if (host) {
        for (uint32_t t = 0; t < c->mem_props.memoryTypeCount; t++)
            if (!(c->mem_props.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) host_types |= 1u << t;
        if (!host_types) {
            char why[128];
            snprintf(why, sizeof why, "its %.1f MiB mirror does not fit the VRAM budget (%.0f of %.0f MiB in use)",
                     n / 1048576.0, used / 1048576.0, budget / 1048576.0);
            return refuse(r, MR_BUDGET, why);
        }
    }
    plat_mutex_lock(&gen_lock);
    mrep.sync_queries += snap_regions(r0, r1, mepoch);
    int untracked = 0;
    for (uint64_t k = r0; k <= r1; k++) untracked |= snap_untracked[k];
    r->mgen = gen_now;   // the whole-range copy below holds every write observed so far
    plat_mutex_unlock(&gen_lock);
    if (untracked) return refuse(r, MR_UNTRACKED, "its range is not write-watched");
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = n, .usage = pool_usage(c),
                             .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
                                  .requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT};
    if (host) ai = (VmaAllocationCreateInfo){.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST, .memoryTypeBits = host_types};
    VkResult res = vmaCreateBuffer(c->vma, &bi, &ai, &r->mbuf, &r->malloc_, NULL);
    if (res != VK_SUCCESS) {
        r->mbuf = VK_NULL_HANDLE, r->malloc_ = NULL;
        char why[96];
        snprintf(why, sizeof why, "%s allocation of %.1f MiB failed (%d)", host ? "host" : "device-local",
                 n / 1048576.0, (int)res);
        refuse(r, MR_ALLOC, why);
        if (res == VK_ERROR_OUT_OF_DEVICE_MEMORY || res == VK_ERROR_OUT_OF_HOST_MEMORY) retry_later(r);
        return;
    }
    if (coverage_on) r->coverage = mirror_coverage_new(n);
    r->mhost = (uint8_t)host;
    if (host) plat_inc64(&m_host_n);
    if (host && plat_inc64(&m_host_logged) <= 4)   // short-lived small pools come back all session long
        rt_log("mem: pool %#llx+%#llx gets its mirror in host memory: its %.1f MiB do not fit the VRAM budget (%.0f of "
               "%.0f MiB in use)", (unsigned long long)r->lo, (unsigned long long)r->size, n / 1048576.0,
               used / 1048576.0, budget / 1048576.0);
    plat_mutex_lock(&pool_lock);
    if (nm == mcap) grow((void **)&mlist, &mcap, sizeof *mlist);
    int at = nm;
    while (at > 0 && mlist[at - 1]->import_lo > r->import_lo) at--;
    memmove(mlist + at + 1, mlist + at, (size_t)(nm - at) * sizeof *mlist);
    mlist[at] = r;
    nm++;
    r->acc_sub = msub;
    r->esnap_gen = r->mgen;
    r->esnap_seen_gen = 0;
    r->mstate = MS_ON;
    plat_mutex_unlock(&pool_lock);
    if (r->backoff)
        rt_log("mem: frame %llu: recovered a %.1f MiB mirror after a temporary refusal",
               (unsigned long long)retry_frame, n / 1048576.0);
    range_add(&pend, &npend, &cpend, r, 0, n);
    mrep.first_n++, mrep.first_bytes += n;
    if (host) {
        plat_add64(&m_host_bytes, (int64_t)n);
        return;
    }
    plat_inc64(&m_live_n);
    plat_add64(&m_live_bytes, (int64_t)n);
}

static void eager_scrub_pool(const PoolRec *r);

static void mirror_forget(PoolRec *r) {
    __atomic_add_fetch(&mirror_gen, 1, __ATOMIC_RELEASE);
    if (eager_on) eager_scrub_pool(r);
    for (int i = 0; i < nm; i++)
        if (mlist[i] == r) {
            memmove(mlist + i, mlist + i + 1, (size_t)(nm - i - 1) * sizeof *mlist);
            nm--;
            if (r->mhost) {
                plat_dec64(&m_host_n);
                plat_add64(&m_host_bytes, -(int64_t)(r->import_hi - r->import_lo));
            } else {
                plat_dec64(&m_live_n);
                plat_add64(&m_live_bytes, -(int64_t)(r->import_hi - r->import_lo));
            }
            break;
        }
}

// Finalized mirrored pools waiting for mirror_retire; vk_mem_shutdown destroys those whose callback never ran.
static PoolRec **retiring;
static int nretiring, cretiring;
static PlatMutex retire_lock = PLAT_MUTEX_INIT;

static void mirror_retiring(PoolRec *r) {
    plat_mutex_lock(&retire_lock);
    if (nretiring == cretiring) grow((void **)&retiring, &cretiring, sizeof *retiring);
    retiring[nretiring++] = r;
    plat_mutex_unlock(&retire_lock);
}

static void mirror_retire(void *arg) {
    plat_mutex_lock(&retire_lock);
    for (int i = 0; i < nretiring; i++)
        if (retiring[i] == arg) { retiring[i] = retiring[--nretiring]; break; }
    plat_mutex_unlock(&retire_lock);
    destroy_rec(vk_ctx(), arg);
}

// ---- lazy snapshot (XCX_MIRROR_COW_MODE=lazy)
// The replay records a submission up to a frame after the game submitted it, and the game rewrites vertex and storage
// data for the next frame meanwhile (from about 14 ms after the submit), so a sync that copies those pages late puts
// next-frame bytes into this frame's mirror: vertices explode for a frame at the start of camera pans in busy places.
// At each submit vk_mem_cow_submit makes the whole blocks of the recently synced mirrored pools in recently written
// regions read-only (memory.c mem_cow_protect); a write before the replay recorded that submission saves the block
// first. mirror_sync then reads the pages it copies through mem_cow_read into staging buffers, as of its submission,
// and the prologue copies them after the live copies (first uses, flushed ranges: those stay live and late, as the
// bytes write-watch never reports arrive there). A page that came from a saved copy is stamped again, so the next
// submission's sync copies its newer bytes. XCX_MIRROR_COW_BLOCK (KiB, 4..2048, default 64) and
// XCX_MIRROR_COW_MIB (the saved-copy arena, default 256) size it.
// Still read live and late: regions not written within COW_WRITTEN submissions, the partial blocks at a pool's ends
// (pools under two blocks have none whole), frozen regions and regions inside their thaw hold, pools no sync of the
// last COW_RECENT submissions touched, and, as fallbacks cow_log warns about, a block met with the arena full or a
// region staged without staging memory.
#define COW_RECENT 4     // a pool synced by one of the last this many replayed submissions is protected
#define COW_WRITTEN 8    // in its regions stamped within this many submissions
#define STG_CHUNK (8ull << 20)
typedef struct CowStg {
    struct CowStg *next;
    VkBuffer buf;
    VmaAllocation alloc;
    uint8_t *map;
    uint64_t used, flushed;
} CowStg;
typedef struct { PoolRec *r; CowStg *st; uint64_t src, off, size; } CowRange;
static uint32_t cow_cur;                 // replay: the copy-on-write number of the submission being recorded, 0 none
static CowStg *stg_free, *stg_cur, *stg_used;   // stg_lock; replay: the current chunk; chunks used this submission
static int stg_nfree, stg_minfree, stg_max_chunks;   // stg_lock: free chunks, fewest since stg_trim, cap (0 none)
static PlatMutex stg_lock = PLAT_MUTEX_INIT;
static CowRange *cow_sp;                    // replay: staged copies for the next prologue
static int ncow_sp, ccow_sp;
static MRange *cowq, *cows;              // replay: mirror_sync's pages to read; those read from saved copies
static int ncowq, ccowq, ncows, ccows;
// The GPU write-backs (vk_mem_mirror_end) of recorded submissions. A copy staged on the CPU holds guest bytes from one
// moment (a saved copy's, else the read's), while the mirror already holds the GPU's own result. Without the snapshot
// the mirror copies ran on the GPU, in queue order after earlier write-backs; a staged copy keeps no such order. So
// cow_stage leaves out each write-back whose fence had not signalled when the staged bytes were taken, and stamps
// those pages for the next sync. An entry goes once it signalled before the oldest saved copy held was taken.
typedef struct {
    MRange *r;
    int n;
    uint64_t fence;
    volatile uint64_t done;   // plat_now_ns once the fence signalled
} WbEnt;
static WbEnt **wbe;                         // replay: oldest first
static int nwbe, cwbe;
static void wb_signal(void *arg) {   // completion thread
    __atomic_store_n(&((WbEnt *)arg)->done, plat_now_ns() | 1, __ATOMIC_RELEASE);
}
static void wb_prune_before(uint64_t cutoff) {   // replay
    int k = 0;
    for (int i = 0; i < nwbe; i++) {
        uint64_t d = __atomic_load_n(&wbe[i]->done, __ATOMIC_ACQUIRE);
        if (d && d < cutoff) free(wbe[i]->r), free(wbe[i]);
        else wbe[k++] = wbe[i];
    }
    nwbe = k;
}
static void wb_prune(void) { wb_prune_before(mem_cow_oldest()); }
static volatile int64_t cow_wb_skips, cow_stage_ns;   // write-back cuts; replay time in cow_stage
static volatile int64_t cow_pool_wait, cow_sub_n, cow_sub_ns, cow_rd[3], cow_rd_bytes, cow_nostg, stg_chunks;

static void stg_free_chain(CowStg *s);

static CowStg *stg_new(void) {
    CowStg *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    const VkCtx *c = vk_ctx();
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = STG_CHUNK,
                             .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST,
                                  .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                                           VMA_ALLOCATION_CREATE_MAPPED_BIT};
    VmaAllocationInfo info;
    if (vmaCreateBuffer(c->vma, &bi, &ai, &s->buf, &s->alloc, &info) != VK_SUCCESS) { free(s); return NULL; }
    s->map = info.pMappedData;
    return s;
}

static void eager_cap_init(void) {
    const char *mb = cfg_get("XCX_MIRROR_COW_MIB");
    uint64_t mib = 0;
    if (mb) {
        while (*mb == ' ' || *mb == '\t' || *mb == '\r' || *mb == '\n') mb++;
        if (*mb && *mb != '-') {
            char *end = NULL;
            errno = 0;
            uint64_t v = strtoull(mb, &end, 0);
            if (errno == 0 && end != mb && *end == '\0' && v > 0) mib = v;
        }
    }
    if (!mib) mib = cfg_low_memory() ? 64 : 256;
    const uint64_t chunk_mib = STG_CHUNK >> 20;
    uint64_t cap = mib >= 1024 * chunk_mib ? 1024 : (mib + chunk_mib - 1) / chunk_mib;
    if (cap < 1) cap = 1;
    stg_max_chunks = (int)cap;
    rt_log("mem: mirror snapshot mode eager (submit-time dirty-page copy, zero CoW faults, "
           "%llu MiB staging cap; XCX_MIRROR_COW_MODE=lazy for page-fault CoW)",
           (unsigned long long)(cap * chunk_mib));
}

// vk_sync_start serializes this with the first submit. Reserve two chunks outside pool_lock
// so the first eager capture need not allocate a VMA block while the game is submitting.
void vk_mem_staging_start(void) {
    if (!eager_on || cfg_low_memory()) return;
    for (;;) {
        plat_mutex_lock(&stg_lock);
        int need = stg_nfree < 2 && (!stg_max_chunks || stg_nfree < stg_max_chunks);
        plat_mutex_unlock(&stg_lock);
        if (!need) break;
        CowStg *s = stg_new();
        if (!s) break;
        plat_mutex_lock(&stg_lock);
        plat_inc64(&stg_chunks);
        s->next = stg_free, stg_free = s, stg_nfree++;
        plat_mutex_unlock(&stg_lock);
    }
}

static CowStg *stg_get(void) {
    plat_mutex_lock(&stg_lock);
    CowStg *s = stg_free;
    if (s) stg_free = s->next, stg_nfree--;
    if (stg_nfree < stg_minfree) stg_minfree = stg_nfree;
    if (!s) {
        if (stg_max_chunks && __atomic_load_n(&stg_chunks, __ATOMIC_RELAXED) >= stg_max_chunks) {
            plat_mutex_unlock(&stg_lock);
            return NULL;
        }
        plat_inc64(&stg_chunks);
        plat_mutex_unlock(&stg_lock);
        s = stg_new();
        if (!s) plat_add64(&stg_chunks, -1);
        return s;
    }
    plat_mutex_unlock(&stg_lock);
    s->used = s->flushed = 0;
    s->next = NULL;
    return s;
}

static void stg_put(void *arg) {   // completion thread: a submission's chunks, linked
    CowStg *s = arg;
    plat_mutex_lock(&stg_lock);
    while (s) {
        CowStg *n = s->next;
        s->next = stg_free, stg_free = s, stg_nfree++;
        s = n;
    }
    plat_mutex_unlock(&stg_lock);
}

static void stg_free_chain(CowStg *s) {
    VmaAllocator vma = vk_ctx()->vma;
    while (s) {
        CowStg *n = s->next;
        vmaDestroyBuffer(vma, s->buf, s->alloc);
        free(s);
        plat_add64(&stg_chunks, -1);
        s = n;
    }
}

// Drop idle chunks above two (zero in low-memory mode) every 600 frames.
// Only chunks returned after a fence or reserved at startup can be on this list.
static void stg_trim(void) {
    plat_mutex_lock(&stg_lock);
    CowStg *drop = NULL;
    int keep = cfg_low_memory() ? 0 : 2;
    int n = stg_minfree - keep;
    for (; n > 0 && stg_free; n--) {
        CowStg *s = stg_free;
        stg_free = s->next, stg_nfree--;
        s->next = drop, drop = s;
    }
    stg_minfree = stg_nfree;
    plat_mutex_unlock(&stg_lock);
    stg_free_chain(drop);
}

// Replay: n bytes (n <= the block size) of staging space, NULL when none can be had.
static uint8_t *stg_take(uint64_t n, CowStg **st, uint64_t *off) {
    if (!stg_cur || stg_cur->used + n > STG_CHUNK) {
        if (stg_cur) stg_cur->next = stg_used, stg_used = stg_cur;
        stg_cur = stg_get();
        if (!stg_cur) return NULL;
    }
    *st = stg_cur, *off = stg_cur->used;
    stg_cur->used += (n + 15) & ~15ull;
    return stg_cur->map + *off;
}

// ---- eager submit-time snapshot (XCX_MIRROR_COW_MODE=eager, default with XCX_MIRROR_COW=1)
// The game thread copies dirty 4 KiB pages into staging at submit. This avoids the lazy path's
// protection faults and the extra copy from the saved block to the staging buffer.
typedef struct {
    PoolRec *r;
    CowStg *st;
    uint64_t src, off, size;
} EagerRange;

typedef struct {
    PoolRec *r;
    uint64_t fl_lo, fl_hi;
} EagerFail;

typedef struct EagerSnap {
    uint32_t id, gen;
    uint64_t when;
    CowStg *chunks;
    EagerRange *ranges;
    int nranges, cranges;
    MRange *oom_pend;
    int noom_pend, coom_pend;
    EagerFail *failed;
    int nfailed;
    struct EagerSnap *next;
} EagerSnap;

typedef struct { PoolRec *r; uint64_t off, size; } EDirty;

static PlatMutex eager_sub_lock = PLAT_MUTEX_INIT;   // serializes eager_submit() and e_dirty/e_bad/e_fail
static PlatMutex eager_lock = PLAT_MUTEX_INIT;       // guards esub_list, eager_q_*, and e_retry
static uint64_t eager_capturing;   // eager_lock: start of the sole capture still being built under eager_sub_lock
static EagerSnap **esub_list;
static int nesub, cesub;
static uint32_t eager_next_id = 1;
static EDirty *e_dirty;
static int ce_dirty;
static EDirty *e_merge;
static int ce_merge;
static uint64_t *e_bad;
static int ce_bad;
static EagerFail *e_fail;
static int ce_fail;
static MRange *e_retry;            // eager_lock: pool-relative ranges to re-capture (cuts, oom_pend); avoids stamp_range()
static int ne_retry, ce_retry;
static EagerSnap *eager_q_head, *eager_q_tail;   // guarded by eager_lock
static volatile int32_t eager_q_count, eager_q_work;
static uint32_t eager_cur_gen;                   // replay: gen of the submission being recorded, 0 none
static EagerFail *eager_cur_failed;              // replay/eager_lock: failed pools and their flushes for current submit
static int eager_cur_nfailed;
static volatile int64_t e_sub_n, e_sub_ns, e_query_ns, e_copy_ns, e_bytes, e_ranges, e_oom, e_wb_skips;

static void eager_dirty_merge(PoolRec *r, int pstart, int *ndirty, uint64_t off, uint64_t end) {
    if (off >= end) return;
    int first = pstart;
    while (first < *ndirty && e_dirty[first].off + e_dirty[first].size < off) first++;
    int after = first;
    while (after < *ndirty && e_dirty[after].off <= end) after++;
    if (first == after) {
        if (*ndirty == ce_dirty) grow((void **)&e_dirty, &ce_dirty, sizeof *e_dirty);
        memmove(e_dirty + first + 1, e_dirty + first, (size_t)(*ndirty - first) * sizeof *e_dirty);
        e_dirty[first] = (EDirty){r, off, end - off};
        (*ndirty)++;
    } else {
        uint64_t m0 = off < e_dirty[first].off ? off : e_dirty[first].off;
        uint64_t last_end = e_dirty[after - 1].off + e_dirty[after - 1].size;
        uint64_t m1 = end > last_end ? end : last_end;
        e_dirty[first].off = m0;
        e_dirty[first].size = m1 - m0;
        int drop = after - first - 1;
        if (drop > 0) {
            memmove(e_dirty + first + 1, e_dirty + after, (size_t)(*ndirty - after) * sizeof *e_dirty);
            *ndirty -= drop;
        }
    }
}

static void eager_dirty_merge_sorted(PoolRec *r, int pstart, int *ndirty, const MRange *ret, int nret) {
    uint64_t lim = r->import_hi - r->import_lo;
    int a = pstart, b = 0, nmrg = 0;
    while (a < *ndirty || b < nret) {
        uint64_t lo, hi;
        if (b >= nret || (a < *ndirty && e_dirty[a].off <= ret[b].off)) {
            lo = e_dirty[a].off;
            hi = lo + e_dirty[a].size;
            a++;
        } else {
            lo = ret[b].off;
            hi = lo + ret[b].size;
            b++;
            if (hi > lim) hi = lim;
            if (lo >= hi) continue;
        }
        if (nmrg && e_merge[nmrg - 1].off + e_merge[nmrg - 1].size >= lo) {
            uint64_t cur_end = e_merge[nmrg - 1].off + e_merge[nmrg - 1].size;
            if (hi > cur_end) e_merge[nmrg - 1].size = hi - e_merge[nmrg - 1].off;
        } else {
            if (nmrg == ce_merge) grow((void **)&e_merge, &ce_merge, sizeof *e_merge);
            e_merge[nmrg++] = (EDirty){r, lo, hi - lo};
        }
    }
    while (pstart + nmrg > ce_dirty) grow((void **)&e_dirty, &ce_dirty, sizeof *e_dirty);
    if (nmrg) memcpy(e_dirty + pstart, e_merge, (size_t)nmrg * sizeof *e_merge);
    *ndirty = pstart + nmrg;
}

static void eager_free_snap(EagerSnap *sn) {
    if (!sn) return;
    if (sn->chunks) stg_free_chain(sn->chunks);
    free(sn->ranges);
    free(sn->oom_pend);
    free(sn->failed);
    free(sn);
}

static void eager_scrub_pool(const PoolRec *r) {   // under pool_lock exclusive in mirror_forget
    plat_mutex_lock(&eager_lock);
    for (int i = 0; i < ne_retry; i++)
        if (e_retry[i].r == r) e_retry[i].r = NULL;
    for (int i = 0; i < eager_cur_nfailed; i++)
        if (eager_cur_failed[i].r == r) __atomic_store_n(&eager_cur_failed[i].r, NULL, __ATOMIC_RELAXED);
    for (EagerSnap *sn = eager_q_head; sn; sn = sn->next) {
        for (int i = 0; i < sn->nranges; i++)
            if (sn->ranges[i].r == r) sn->ranges[i].r = NULL;
        for (int i = 0; i < sn->noom_pend; i++)
            if (sn->oom_pend[i].r == r) sn->oom_pend[i].r = NULL;
        for (int i = 0; i < sn->nfailed; i++)
            if (sn->failed[i].r == r) __atomic_store_n(&sn->failed[i].r, NULL, __ATOMIC_RELAXED);
    }
    for (int s = 0; s < nesub; s++) {
        EagerSnap *sn = esub_list[s];
        for (int i = 0; i < sn->nranges; i++)
            if (sn->ranges[i].r == r) sn->ranges[i].r = NULL;
        for (int i = 0; i < sn->noom_pend; i++)
            if (sn->oom_pend[i].r == r) sn->oom_pend[i].r = NULL;
        for (int i = 0; i < sn->nfailed; i++)
            if (sn->failed[i].r == r) __atomic_store_n(&sn->failed[i].r, NULL, __ATOMIC_RELAXED);
    }
    plat_mutex_unlock(&eager_lock);
}

static int eager_query_range(uint64_t qa, uint64_t qb, uint32_t g) {   // gen_lock held exclusively
    for (;;) {
        uint64_t n = ww_query(qa, qb - qa);
        if (n == UINT64_MAX) return 0;
        for (uint64_t j = 0; j < n; j++) stamp_page(gen_pages[j], g);
        if (n < sizeof gen_pages / sizeof *gen_pages) return 1;
    }
}

static void eager_flush_run(uint64_t run0, uint64_t run1, uint32_t g, int *nbad) {   // gen_lock held exclusively
    if (eager_query_range(run0 << SNAP_SHIFT, (run1 + 1) << SNAP_SHIFT, g)) {
        for (uint64_t rk = run0; rk <= run1; rk++) note_freeze_candidate(rk);
        return;
    }
    // A gap-merged query can return UINT64_MAX (e.g. unwatched reservation boundary): fall back per 2 MiB region.
    for (uint64_t rk = run0; rk <= run1; rk++) {
        if (mem_frozen(rk << SNAP_SHIFT)) continue;
        if (eager_query_range(rk << SNAP_SHIFT, (rk + 1) << SNAP_SHIFT, g)) {
            note_freeze_candidate(rk);
        } else {
            if (*nbad == ce_bad) grow((void **)&e_bad, &ce_bad, sizeof *e_bad);
            e_bad[(*nbad)++] = rk;
        }
    }
}

static uint32_t eager_submit(void) {
    uint64_t t0 = qpc(), tq = 0, tc = 0;
    plat_mutex_lock(&eager_sub_lock);
    plat_mutex_lock_shared(&pool_lock);
    if (!nm) {
        plat_mutex_unlock_shared(&pool_lock);
        plat_mutex_unlock(&eager_sub_lock);
        plat_inc64(&e_sub_n);
        plat_add64(&e_sub_ns, (int64_t)(qpc() - t0));
        return 0;
    }
    // Keep write-backs that complete during the copy until the snapshot can exclude their stale bytes.
    plat_mutex_lock(&eager_lock);
    uint64_t when = eager_capturing = plat_now_ns();
    MRange *retry = e_retry;
    int nretry = ne_retry;
    e_retry = NULL, ne_retry = ce_retry = 0;
    plat_mutex_unlock(&eager_lock);
    if (nretry) {
        int k = 0;
        for (int j = 0; j < nretry; j++)
            if (retry[j].r && retry[j].size) retry[k++] = retry[j];
        nretry = k;
        if (nretry > 1) {
            qsort(retry, (size_t)nretry, sizeof *retry, range_cmp);
            k = 1;
            for (int j = 1; j < nretry; j++) {
                MRange *prev = &retry[k - 1];
                if (prev->r == retry[j].r && prev->off + prev->size >= retry[j].off) {
                    uint64_t end = retry[j].off + retry[j].size;
                    if (end > prev->off + prev->size) prev->size = end - prev->off;
                } else {
                    retry[k++] = retry[j];
                }
            }
            nretry = k;
        }
    }
    plat_mutex_lock(&gen_lock);
    uint64_t qt0 = qpc();
    uint32_t g = ++gen_now;
    // Query all active mirrored pools' non-frozen 2 MiB regions (merged across non-frozen mirror_gap) without
    // altering snap_at[], so vk_texture's vk_mem_changed_snap still detects every CPU write to texture storage.
    uint64_t run0 = 0, run1 = 0;
    int have = 0, nbad = 0;
    for (int i = 0; i < nm; i++) {
        uint64_t a = mlist[i]->import_lo >> SNAP_SHIFT, b = (mlist[i]->import_hi - 1) >> SNAP_SHIFT;
        for (uint64_t r = a; r <= b; r++) {
            if (mem_frozen(r << SNAP_SHIFT)) {
                if (have) { eager_flush_run(run0, run1, g, &nbad); have = 0; }
                continue;
            }
            int gap_frozen = 0;
            if (have && r <= run1 + 1 + (uint64_t)mirror_gap) {
                for (uint64_t rk = run1 + 1; rk < r && !gap_frozen; rk++)
                    gap_frozen = mem_frozen(rk << SNAP_SHIFT);
            }
            if (have && r <= run1 + 1 + (uint64_t)mirror_gap && !gap_frozen) {
                if (r > run1) run1 = r;
            } else {
                if (have) eager_flush_run(run0, run1, g, &nbad);
                run0 = run1 = r;
                have = 1;
            }
        }
    }
    if (have) eager_flush_run(run0, run1, g, &nbad);
    int ndirty = 0, nfail = 0;
    for (int i = 0; i < nm; i++) {
        PoolRec *r = mlist[i];
        uint64_t lo = r->import_lo, hi = r->import_hi;
        uint64_t r0 = lo >> SNAP_SHIFT, r1 = (hi - 1) >> SNAP_SHIFT;
        int failed = 0;
        for (int b = 0; b < nbad && !failed; b++)
            if (e_bad[b] >= r0 && e_bad[b] <= r1) failed = 1;
        // Drain explicit flushes into a local interval first so a failed query keeps its flush on this snapshot,
        // and successful captures merge directly into e_dirty without calling stamp_range().
        uint64_t fl_a = 0, fl_b = 0;
        if (__atomic_load_n(&r->fl_hi, __ATOMIC_ACQUIRE)) {
            plat_mutex_lock(&flush_lock);
            uint64_t a = r->fl_lo, b = r->fl_hi;
            __atomic_store_n(&r->fl_hi, 0, __ATOMIC_RELEASE);
            plat_mutex_unlock(&flush_lock);
            a = a > lo ? a & ~0xfffull : lo;
            b = b < hi ? (b + 0xfff) & ~0xfffull : hi;
            if (a < b) fl_a = a, fl_b = b;
        }
        if (failed) {
            if (nfail == ce_fail) grow((void **)&e_fail, &ce_fail, sizeof *e_fail);
            e_fail[nfail++] = (EagerFail){r, fl_a, fl_b};
            continue;   // record failure and flush on this snapshot without affecting older submits
        }
        uint32_t since = r->esnap_seen_gen ? r->esnap_gen : r->mgen;
        if (!r->esnap_seen_gen) __atomic_store_n(&r->esnap_seen_gen, g, __ATOMIC_RELEASE);
        int pstart = ndirty;
        for (uint64_t k = r0; k <= r1; k++) {
            if (reg_max[k] <= since) continue;
            uint64_t a = k << SNAP_SHIFT, b = a + (1ull << SNAP_SHIFT);
            if (a < lo) a = lo;
            if (b > hi) b = hi;
            const uint32_t *ch = gen_chunk[a >> GEN_CHUNK_SHIFT];
            if (!ch) continue;
            for (uint64_t x = a; x < b; x += 1ull << GEN_PAGE_SHIFT) {
                if (ch[(x >> GEN_PAGE_SHIFT) & (GEN_PER_CHUNK - 1)] <= since) continue;
                uint64_t off = x - lo, sz = 1ull << GEN_PAGE_SHIFT;
                if (ndirty > pstart && e_dirty[ndirty - 1].r == r && e_dirty[ndirty - 1].off + e_dirty[ndirty - 1].size == off) {
                    e_dirty[ndirty - 1].size += sz;
                } else {
                    if (ndirty == ce_dirty) grow((void **)&e_dirty, &ce_dirty, sizeof *e_dirty);
                    e_dirty[ndirty++] = (EDirty){r, off, sz};
                }
            }
        }
        if (fl_a < fl_b) eager_dirty_merge(r, pstart, &ndirty, fl_a - lo, fl_b - lo);
        if (nretry) {
            int lo_i = 0, hi_i = nretry;
            while (lo_i < hi_i) {
                int mid = lo_i + (hi_i - lo_i) / 2;
                if ((uintptr_t)retry[mid].r < (uintptr_t)r) lo_i = mid + 1;
                else hi_i = mid;
            }
            int rbeg = lo_i, rend = rbeg;
            while (rend < nretry && retry[rend].r == r) rend++;
            if (rbeg < rend) eager_dirty_merge_sorted(r, pstart, &ndirty, retry + rbeg, rend - rbeg);
        }
        r->esnap_gen = g;
    }
    tq = qpc() - qt0;
    plat_mutex_unlock(&gen_lock);

    EagerSnap *sn = calloc(1, sizeof *sn);
    if (!sn) rt_fatal("vk: out of memory (eager snapshot)");
    sn->gen = g;
    sn->when = when;
    if (nfail) {
        sn->failed = malloc((size_t)nfail * sizeof *sn->failed);
        if (!sn->failed) rt_fatal("vk: out of memory (eager snapshot)");
        memcpy(sn->failed, e_fail, (size_t)nfail * sizeof *sn->failed);
        sn->nfailed = nfail;
    }
    uint64_t copied_bytes = 0;
    if (ndirty) {
        uint64_t ct0 = qpc();
        CowStg *cur = NULL;
        int oom = 0;
        for (int i = 0; i < ndirty; i++) {
            PoolRec *r = e_dirty[i].r;
            uint64_t off = e_dirty[i].off, rem = e_dirty[i].size;
            while (rem && !oom) {
                if (!cur || cur->used + 16 > STG_CHUNK) {
                    cur = stg_get();
                    if (!cur) { oom = 1; break; }
                    cur->next = sn->chunks, sn->chunks = cur;
                }
                uint64_t avail = STG_CHUNK - cur->used;
                uint64_t take = rem < avail ? rem : avail;
                uint64_t src_off = cur->used;
                // The submitting thread cannot reuse the data until we return. Other guest threads must
                // synchronize writes to bytes these commands read. A racing write can enter this copy,
                // but ww_query already rearmed write watch, so the next submit picks up the page again.
                // Lazy mode preserves the old bytes of protected blocks on the first write.
                // In shadow mode, hold shadow_lock around only this memcpy to serialize with vk_gpu_written().
                if (shadow_on) plat_mutex_lock(&shadow_lock);
                memcpy(cur->map + src_off, (const void *)(uintptr_t)(r->import_lo + off), (size_t)take);
                if (shadow_on) plat_mutex_unlock(&shadow_lock);
                cur->used += (take + 15) & ~15ull;
                if (sn->nranges == sn->cranges) grow((void **)&sn->ranges, &sn->cranges, sizeof *sn->ranges);
                sn->ranges[sn->nranges++] = (EagerRange){r, cur, src_off, off, take};
                copied_bytes += take;
                off += take, rem -= take;
            }
            if (rem) {
                plat_inc64(&e_oom);
                if (sn->noom_pend == sn->coom_pend) grow((void **)&sn->oom_pend, &sn->coom_pend, sizeof *sn->oom_pend);
                sn->oom_pend[sn->noom_pend++] = (MRange){r, off, rem};
            }
        }
        VmaAllocator vma = vk_ctx()->vma;
        for (CowStg *s = sn->chunks; s; s = s->next)
            if (s->used) vmaFlushAllocation(vma, s->alloc, 0, s->used);
        tc = qpc() - ct0;
    }

    // Register sn under eager_lock before releasing pool_lock shared so vk_pool_fini()->eager_scrub_pool() cannot miss it.
    plat_mutex_lock(&eager_lock);
    // Re-queue retry ranges for pools that failed this submit, plus any oom_pend ranges so the next
    // submission re-captures them cleanly instead of inheriting late live copies.
    for (int j = 0; j < nretry; j++) {
        PoolRec *rr = retry[j].r;
        if (!rr) continue;
        int was_failed = 0;
        for (int f = 0; f < nfail && !was_failed; f++)
            if (e_fail[f].r == rr) was_failed = 1;
        if (was_failed) {
            if (ne_retry == ce_retry) grow((void **)&e_retry, &ce_retry, sizeof *e_retry);
            e_retry[ne_retry++] = retry[j];
        }
    }
    for (int f = 0; f < nfail; f++) {
        if (e_fail[f].fl_lo >= e_fail[f].fl_hi) continue;
        PoolRec *rr = e_fail[f].r;
        if (ne_retry == ce_retry) grow((void **)&e_retry, &ce_retry, sizeof *e_retry);
        e_retry[ne_retry++] = (MRange){rr, e_fail[f].fl_lo - rr->import_lo, e_fail[f].fl_hi - e_fail[f].fl_lo};
    }
    for (int k = 0; k < sn->noom_pend; k++) {
        PoolRec *rr = sn->oom_pend[k].r;
        if (!rr) continue;
        uint64_t lim = rr->import_hi - rr->import_lo;
        uint64_t ro = sn->oom_pend[k].off & ~0xfffull;
        uint64_t re = (sn->oom_pend[k].off + sn->oom_pend[k].size + 0xfff) & ~0xfffull;
        if (re > lim) re = lim;
        if (ro < re) {
            if (ne_retry == ce_retry) grow((void **)&e_retry, &ce_retry, sizeof *e_retry);
            e_retry[ne_retry++] = (MRange){rr, ro, re - ro};
        }
    }
    uint32_t id = eager_next_id++;
    if (!eager_next_id) eager_next_id = 1;
    sn->id = id;
    if (nesub == cesub) grow((void **)&esub_list, &cesub, sizeof *esub_list);
    esub_list[nesub++] = sn;
    eager_capturing = 0;
    plat_mutex_unlock(&eager_lock);
    free(retry);
    plat_mutex_unlock_shared(&pool_lock);
    plat_mutex_unlock(&eager_sub_lock);

    plat_inc64(&e_sub_n);
    plat_add64(&e_sub_ns, (int64_t)(qpc() - t0));
    plat_add64(&e_query_ns, (int64_t)tq);
    plat_add64(&e_copy_ns, (int64_t)tc);
    plat_add64(&e_bytes, (int64_t)copied_bytes);
    plat_add64(&e_ranges, (int64_t)sn->nranges);
    return id;
}

static void eager_use(uint32_t s) {   // replay thread
    EagerFail *old_failed = NULL;
    if (!s) {
        plat_mutex_lock(&eager_lock);
        old_failed = eager_cur_failed;
        eager_cur_failed = NULL, eager_cur_nfailed = 0;
        plat_mutex_unlock(&eager_lock);
        free(old_failed);
        eager_cur_gen = 0;
        return;
    }
    EagerSnap *sn = NULL;
    plat_mutex_lock(&eager_lock);
    old_failed = eager_cur_failed;
    eager_cur_failed = NULL, eager_cur_nfailed = 0;
    for (int i = 0; i < nesub; i++)
        if (esub_list[i]->id == s) {
            sn = esub_list[i];
            esub_list[i] = esub_list[--nesub];
            break;
        }
    uint32_t gen = 0;
    if (sn) {
        sn->next = NULL;
        if (eager_q_tail) eager_q_tail->next = sn;
        else eager_q_head = sn;
        eager_q_tail = sn;
        gen = sn->gen;
        eager_cur_failed = sn->failed;
        eager_cur_nfailed = sn->nfailed;
        sn->failed = NULL, sn->nfailed = 0;
        __atomic_add_fetch(&eager_q_count, 1, __ATOMIC_RELEASE);
        __atomic_add_fetch(&eager_q_work, sn->nranges + sn->noom_pend, __ATOMIC_RELEASE);
    }
    plat_mutex_unlock(&eager_lock);
    free(old_failed);
    eager_cur_gen = gen;
}

static void eager_done(uint32_t s) {   // replay thread
    (void)s;
    eager_cur_gen = 0;
    EagerSnap *drop = NULL, **dtail = &drop;
    plat_mutex_lock(&eager_lock);
    EagerFail *old_failed = eager_cur_failed;
    eager_cur_failed = NULL, eager_cur_nfailed = 0;
    // Take the idle cutoff under the same lock that publishes a new capture's start time.
    uint64_t min_when = eager_capturing ? eager_capturing : plat_now_ns();
    while (eager_q_head && !eager_q_head->nranges && !eager_q_head->chunks && !eager_q_head->noom_pend) {
        EagerSnap *sn = eager_q_head;
        eager_q_head = sn->next;
        if (!eager_q_head) eager_q_tail = NULL;
        __atomic_sub_fetch(&eager_q_count, 1, __ATOMIC_RELEASE);
        sn->next = NULL;
        *dtail = sn;
        dtail = &sn->next;
    }
    for (const EagerSnap *sn = eager_q_head; sn; sn = sn->next)
        if (sn->when < min_when) min_when = sn->when;
    for (int i = 0; i < nesub; i++)
        if (esub_list[i]->when < min_when) min_when = esub_list[i]->when;
    plat_mutex_unlock(&eager_lock);
    free(old_failed);
    while (drop) {
        EagerSnap *nx = drop->next;
        eager_free_snap(drop);
        drop = nx;
    }
    if (nwbe) wb_prune_before(min_when);
}

static void eager_batch_flush(VkCommandBuffer cb, PoolRec **cur_r, CowStg **cur_st, int *nb) {
    if (!*nb) return;
    vkCmdCopyBuffer(cb, (*cur_st)->buf, (*cur_r)->mbuf, (uint32_t)*nb, mregions);
    mrep.upload_copies += (uint64_t)*nb;
    *nb = 0;
    *cur_r = NULL;
    *cur_st = NULL;
}

static void eager_batch_push(VkCommandBuffer cb, PoolRec *r, CowStg *st, uint64_t src, uint64_t dst, uint64_t size,
                             PoolRec **cur_r, CowStg **cur_st, int *nb, int *emitted) {
    if (!size) return;
    uint64_t lim = r->import_hi - r->import_lo;
    if (dst >= lim) return;
    if (dst + size > lim) size = lim - dst;
    if (*cur_r && (*cur_r != r || *cur_st != st)) eager_batch_flush(cb, cur_r, cur_st, nb);
    *cur_r = r, *cur_st = st;
    if (*nb && mregions[*nb - 1].srcOffset + mregions[*nb - 1].size == src &&
        mregions[*nb - 1].dstOffset + mregions[*nb - 1].size == dst) {
        mregions[*nb - 1].size += size;
    } else {
        if (*nb == cregions) grow((void **)&mregions, &cregions, sizeof *mregions);
        mregions[(*nb)++] = (VkBufferCopy){src, dst, size};
    }
    mrep.upload_bytes += size;
    *emitted = 1;
}

// A later replay-side query may have advanced mgen beyond the snapshot. Clamp it on the last
// upload so verify_record still treats writes after capture as newer than the mirrored bytes.
static void eager_set_mgen(PoolRec *r, uint32_t gen, uint32_t clamp_gen) {
    if (r->mgen < gen || (gen == clamp_gen && r->mgen != gen)) {
        plat_mutex_lock(&gen_lock);
        if (r->mgen < gen || (gen == clamp_gen && r->mgen != gen)) r->mgen = gen;
        plat_mutex_unlock(&gen_lock);
    }
}

static void eager_record(VkCommandBuffer cb, uint64_t fence) {   // replay thread
    plat_mutex_lock_shared(&pool_lock);
    plat_mutex_lock(&eager_lock);
    EagerSnap *head = eager_q_head;
    eager_q_head = eager_q_tail = NULL;
    __atomic_store_n(&eager_q_count, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&eager_q_work, 0, __ATOMIC_RELEASE);
    uint64_t min_when = head ? head->when : 0;
    if (head) {
        for (const EagerSnap *sn = head; sn; sn = sn->next)
            if (sn->when < min_when) min_when = sn->when;
        if (eager_capturing && eager_capturing < min_when) min_when = eager_capturing;
        for (int i = 0; i < nesub; i++)
            if (esub_list[i]->when < min_when) min_when = esub_list[i]->when;
    }
    plat_mutex_unlock(&eager_lock);
    if (!head) {
        plat_mutex_unlock_shared(&pool_lock);
        return;
    }
    if (nwbe) wb_prune_before(min_when);
    uint32_t tail_gen = head->gen;
    for (const EagerSnap *sn = head; sn; sn = sn->next) tail_gen = sn->gen;
    uint32_t clamp_gen = eager_cur_gen ? eager_cur_gen : tail_gen;
    MRange *cuts = NULL;
    int ncuts = 0, ccuts = 0, prev_emitted = 0;
    CowStg *retire_head = NULL, *retire_tail = NULL;
    PoolRec *cur_r = NULL;
    CowStg *cur_st = NULL;
    int nb = 0;
    for (EagerSnap *sn = head; sn; sn = sn->next) {
        int has_work = sn->nranges > 0 || sn->noom_pend > 0;
        if (sn != head && prev_emitted && has_work) {
            mbarrier(cb, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
                     VK_ACCESS_2_TRANSFER_WRITE_BIT);
        }
        int sn_emitted = 0;
        for (int i = 0; i < sn->nranges; i++) {
            const EagerRange *er = &sn->ranges[i];
            PoolRec *r = er->r;
            if (!r) continue;
            uint64_t o0 = er->off, o1 = er->off + er->size;
            if (!nwbe) {
                eager_batch_push(cb, r, er->st, er->src, o0, er->size, &cur_r, &cur_st, &nb, &sn_emitted);
            } else {
                uint64_t x = o0;
                int cut = 0;
                while (x < o1) {
                    uint64_t y = o1, skip = 0;
                    for (int h = 0; h < nwbe; h++) {
                        // vk_mem_mirror_end registered this submission's writes before we recorded its
                        // prologue. Its commands may read the input before overwriting those same bytes.
                        if (wbe[h]->fence == fence) continue;
                        uint64_t d = __atomic_load_n(&wbe[h]->done, __ATOMIC_ACQUIRE);
                        if (d && d < sn->when) continue;   // already in guest memory at capture
                        for (int j = 0; j < wbe[h]->n; j++) {
                            const MRange *w = &wbe[h]->r[j];
                            if (w->r != r || w->off + w->size <= x || w->off >= o1) continue;
                            uint64_t ws = w->off > x ? w->off : x, we = w->off + w->size < o1 ? w->off + w->size : o1;
                            if (ws < y || (ws == y && we > skip)) y = ws, skip = we;
                        }
                    }
                    if (y > x)
                        eager_batch_push(cb, r, er->st, er->src + (x - o0), x, y - x, &cur_r, &cur_st, &nb,
                                         &sn_emitted);
                    if (y >= o1) break;
                    cut = 1;
                    // Queue only skipped pool-relative pages on mirror-only e_retry (never stamp shared texture gens).
                    uint64_t next = skip > y ? skip : y + 1;
                    range_add(&cuts, &ncuts, &ccuts, r, y, next - y);
                    x = next;
                }
                if (cut) plat_inc64(&e_wb_skips);
            }
            eager_set_mgen(r, sn->gen, clamp_gen);
        }
        eager_batch_flush(cb, &cur_r, &cur_st, &nb);
        if (sn->noom_pend) {
            int n_oom = 0;
            for (int i = 0; i < sn->noom_pend; i++)
                if (sn->oom_pend[i].r) sn->oom_pend[n_oom++] = sn->oom_pend[i];
            if (n_oom) {
                if (shadow_on) {
                    plat_mutex_lock(&shadow_lock);
                    for (int i = 0; i < n_oom; i++) {
                        PoolRec *r = sn->oom_pend[i].r;
                        if (!r->smap) continue;
                        uint64_t a = r->import_lo + sn->oom_pend[i].off, b = a + sn->oom_pend[i].size;
                        if (b > r->import_hi) b = r->import_hi;
                        if (a < b) shadow_copy(r, a, b, 0);
                    }
                    plat_mutex_unlock(&shadow_lock);
                }
                uint64_t b0 = mrep.upload_bytes;
                copy_ranges(cb, sn->oom_pend, n_oom, 1, &mrep.upload_bytes, &mrep.upload_copies);
                mrep.live_bytes += mrep.upload_bytes - b0;
                for (int i = 0; i < n_oom; i++) eager_set_mgen(sn->oom_pend[i].r, sn->gen, clamp_gen);
                sn_emitted = 1;
            }
        }
        if (sn_emitted) prev_emitted = 1;
        if (sn->chunks) {
            CowStg *tail = sn->chunks;
            while (tail->next) tail = tail->next;
            if (!retire_head) retire_head = sn->chunks;
            else retire_tail->next = sn->chunks;
            retire_tail = tail;
            sn->chunks = NULL;
        }
    }
    if (ncuts) {
        plat_mutex_lock(&eager_lock);
        for (int i = 0; i < ncuts; i++) {
            PoolRec *r = cuts[i].r;
            uint64_t lim = r->import_hi - r->import_lo;
            uint64_t lo = cuts[i].off & ~0xfffull, hi = (cuts[i].off + cuts[i].size + 0xfff) & ~0xfffull;
            if (hi > lim) hi = lim;
            if (lo >= hi) continue;
            if (ne_retry == ce_retry) grow((void **)&e_retry, &ce_retry, sizeof *e_retry);
            e_retry[ne_retry++] = (MRange){r, lo, hi - lo};
        }
        plat_mutex_unlock(&eager_lock);
        free(cuts);
    }
    plat_mutex_unlock_shared(&pool_lock);
    for (EagerSnap *sn = head; sn;) {
        EagerSnap *nx = sn->next;
        free(sn->ranges);
        free(sn->oom_pend);
        free(sn->failed);
        free(sn);
        sn = nx;
    }
    if (retire_head) vk_completion_add(fence, stg_put, retire_head);
}

static void eager_log(uint64_t frame) {
    static uint64_t last;
    double f = frame > last ? (double)(frame - last) : 1.0;
    last = frame;
    stg_trim();
    int64_t sn = plat_xchg64(&e_sub_n, 0), sns = plat_xchg64(&e_sub_ns, 0);
    int64_t qns = plat_xchg64(&e_query_ns, 0), cns = plat_xchg64(&e_copy_ns, 0);
    int64_t eb = plat_xchg64(&e_bytes, 0), er = plat_xchg64(&e_ranges, 0);
    int64_t oom = plat_xchg64(&e_oom, 0), wbs = plat_xchg64(&e_wb_skips, 0);
    rt_log("mem: eager snapshot frame %llu, per frame: submits %.1f taking %.3f ms (query %.3f ms, copy %.3f ms); "
           "%.2f MiB in %.1f ranges; write-back cuts %.2f (%d write-backs kept), fallback %lld; %lld staging chunks",
           (unsigned long long)frame, sn / f, sns / 1e6 / f, qns / 1e6 / f, cns / 1e6 / f, eb / 1048576.0 / f,
           er / f, wbs / f, nwbe, (long long)oom, (long long)__atomic_load_n(&stg_chunks, __ATOMIC_RELAXED));
    static uint64_t oom_all;
    oom_all += (uint64_t)oom;
    if (oom)
        rt_log("mem: WARNING: eager snapshot fell back to late live copies in the last %llu frames: %lld ranges without "
               "staging memory (since the start %llu)",
               (unsigned long long)f, (long long)oom, (unsigned long long)oom_all);
}

uint32_t vk_mem_cow_submit(void) {
    if (eager_on) return eager_submit();
    if (!cow_on) return 0;
    uint64_t t0 = qpc();
    plat_mutex_lock_shared(&pool_lock);
    plat_add64(&cow_pool_wait, (int64_t)(qpc() - t0));
    uint32_t s = mem_cow_begin();
    uint32_t ms = __atomic_load_n(&msub, __ATOMIC_RELAXED), ep = __atomic_load_n(&ww_ep, __ATOMIC_RELAXED);
    for (int i = 0; i < nm; i++) {
        const PoolRec *r = mlist[i];
        if (ms - __atomic_load_n(&r->acc_sub, __ATOMIC_RELAXED) >= COW_RECENT) continue;
        uint64_t lo = r->import_lo, hi = r->import_hi;
        for (uint64_t k = lo >> SNAP_SHIFT; k <= (hi - 1) >> SNAP_SHIFT; k++) {
            if (ep - __atomic_load_n(&reg_last[k], __ATOMIC_RELAXED) >= COW_WRITTEN) continue;
            uint64_t a = k << SNAP_SHIFT, b = a + (1ull << SNAP_SHIFT);
            mem_cow_protect(a > lo ? a : lo, b < hi ? b : hi);
        }
    }
    mem_cow_end();
    plat_mutex_unlock_shared(&pool_lock);
    plat_inc64(&cow_sub_n);
    plat_add64(&cow_sub_ns, (int64_t)(qpc() - t0));
    return s;
}

void vk_mem_cow_use(uint32_t s) {
    if (eager_on) { eager_use(s); return; }
    cow_cur = cow_on ? s : 0;
    if (cow_cur && nwbe) wb_prune();
}

void vk_mem_cow_done(uint32_t s) {
    if (eager_on) { eager_done(s); return; }
    if (!cow_on || !s) return;
    cow_cur = 0;
    mem_cow_done(s);
}

// Replay, after mirror_sync collected r's pages into cowq: reads them as of submission cow_cur into staging.
static void cow_stage_body(void);
static void cow_stage(void) {
    uint64_t t0 = qpc();
    cow_stage_body();
    plat_add64(&cow_stage_ns, (int64_t)(qpc() - t0));
}

static void cow_stage_body(void) {
    uint64_t bsz = 1ull << mem_cow_blk_shift();
    ncows = 0;
    for (int i = 0; i < ncowq; i++) {
        PoolRec *r = cowq[i].r;
        for (uint64_t a = r->import_lo + cowq[i].off, e = a + cowq[i].size; a < e;) {
            uint64_t b = (a & ~(bsz - 1)) + bsz;
            if (b > e) b = e;
            CowStg *st;
            uint64_t so;
            uint8_t *dst = stg_take(b - a, &st, &so);
            if (!dst) {   // no staging: live and late, as without the snapshot
                plat_inc64(&cow_nostg);
                range_add(&pend, &npend, &cpend, r, a - r->import_lo, b - a);
            } else {
                uint64_t when;
                int k = mem_cow_read(a, b - a, cow_cur, dst, &when);
                plat_inc64(&cow_rd[k]);
                plat_add64(&cow_rd_bytes, (int64_t)(b - a));
                // [a, b) minus the recent write-backs into r: the pieces left go to the mirror
                uint64_t o0 = a - r->import_lo, o1 = b - r->import_lo, x = o0;
                int cut = 0;
                while (x < o1) {
                    uint64_t y = o1, skip = 0;   // the next write-back start in [x, o1), and how far it reaches
                    for (int h = 0; h < nwbe; h++) {
                        uint64_t d = __atomic_load_n(&wbe[h]->done, __ATOMIC_ACQUIRE);
                        if (d && d < when) continue;   // in guest memory before these bytes were taken
                        for (int j = 0; j < wbe[h]->n; j++) {
                            const MRange *w = &wbe[h]->r[j];
                            if (w->r != r || w->off + w->size <= x || w->off >= o1) continue;
                            uint64_t ws = w->off > x ? w->off : x, we = w->off + w->size < o1 ? w->off + w->size : o1;
                            if (ws < y || (ws == y && we > skip)) y = ws, skip = we;
                        }
                    }
                    if (y > x) {
                        if (ncow_sp == ccow_sp) grow((void **)&cow_sp, &ccow_sp, sizeof *cow_sp);
                        cow_sp[ncow_sp++] = (CowRange){r, st, so + (x - o0), x, y - x};
                    }
                    if (y >= o1) break;
                    cut = 1;
                    x = skip > y ? skip : y + 1;
                }
                if (cut) plat_inc64(&cow_wb_skips);
                if (k == 2 || cut) range_add(&cows, &ncows, &ccows, r, a, b - a);   // absolute addresses
            }
            a = b;
        }
    }
    ncowq = 0;
    if (!ncows) return;
    // The live bytes of those pages are newer than the mirror now holds: the next sync copies them again.
    plat_mutex_lock(&gen_lock);
    uint32_t g = ++gen_now;
    for (int i = 0; i < ncows; i++) {
        uint64_t lo = cows[i].off & ~0xfffull, hi = (cows[i].off + cows[i].size + 0xfff) & ~0xfffull;
        stamp_range(lo, hi, g);
    }
    plat_mutex_unlock(&gen_lock);
}

// Replay, in the prologue after the live copies: the staged ones, one vkCmdCopyBuffer per run of chunk and pool.
static void cow_record(VkCommandBuffer cb) {
    const VkCtx *c = vk_ctx();
    for (int i = 0; i < ncow_sp;) {
        PoolRec *r = cow_sp[i].r;
        CowStg *st = cow_sp[i].st;
        // The final prologue runs after cow_retire detached the chunk lists. The ranges still
        // reference their chunks through this fence, including any tail appended after a split.
        if (st->used > st->flushed) {
            vmaFlushAllocation(c->vma, st->alloc, st->flushed, st->used - st->flushed);
            // Later parts must not write into an atom the GPU can already read.
            VkDeviceSize atom = c->props.limits.nonCoherentAtomSize;
            if (st == stg_cur && atom > 16) {
                uint64_t next = (st->used + atom - 1) & ~(uint64_t)(atom - 1);
                st->used = next <= STG_CHUNK ? next : STG_CHUNK;
            }
            st->flushed = st->used;
        }
        int k = 0;
        for (; i < ncow_sp && cow_sp[i].r == r && cow_sp[i].st == st; i++) {
            if (cow_sp[i].off + cow_sp[i].size > r->import_hi - r->import_lo) continue;
            if (k == cregions) grow((void **)&mregions, &cregions, sizeof *mregions);
            mregions[k++] = (VkBufferCopy){cow_sp[i].src, cow_sp[i].off, cow_sp[i].size};
            mrep.upload_bytes += cow_sp[i].size;
        }
        if (!k) continue;
        vkCmdCopyBuffer(cb, st->buf, r->mbuf, (uint32_t)k, mregions);
        mrep.upload_copies += (uint64_t)k;
    }
    ncow_sp = 0;
}

// Replay, at the end of a submission: its staging chunks go back once its fence signalled.
static void cow_retire(uint64_t fence) {
    if (stg_cur && stg_cur->used) stg_cur->next = stg_used, stg_used = stg_cur, stg_cur = NULL;
    if (stg_used) vk_completion_add(fence, stg_put, stg_used), stg_used = NULL;
}

static void cow_log(uint64_t frame) {
    static uint64_t last;
    double f = frame > last ? (double)(frame - last) : 1.0;
    last = frame;
    uint64_t st[15];
    mem_cow_stats(st);
    stg_trim();
    int64_t sn = plat_xchg64(&cow_sub_n, 0), sns = plat_xchg64(&cow_sub_ns, 0);
    int64_t r0 = plat_xchg64(&cow_rd[0], 0), r1 = plat_xchg64(&cow_rd[1], 0), r2 = plat_xchg64(&cow_rd[2], 0);
    int64_t nostg = plat_xchg64(&cow_nostg, 0);
    rt_log("mem: copy-on-write frame %llu, per frame: submits %.1f taking %.3f ms; blocks protected %.1f, faults %.1f "
           "taking %.3f ms, saved %.1f, arena full %.2f, released %.1f, left in a thaw hold %.1f; sync reads %.1f MiB: "
           "saved %.1f, protected %.1f, live %.1f, no staging %.2f, write-back cuts %.2f (%d write-backs kept); now %llu "
           "blocks protected, %llu copies held, %lld staging chunks; protect pass: pool lock %.3f ms, cow lock %.3f ms, "
           "state %.3f ms in %.1f calls, protect %.3f ms in %.1f calls, longest pass %.1f ms; replay staging %.3f ms",
           (unsigned long long)frame, sn / f, sns / 1e6 / f, st[0] / f, st[1] / f, st[7] / 1e6 / f, st[2] / f,
           st[3] / f, st[4] / f, st[14] / f, plat_xchg64(&cow_rd_bytes, 0) / f / 1048576.0, r2 / f, r1 / f, r0 / f,
           nostg / f, plat_xchg64(&cow_wb_skips, 0) / f, nwbe, (unsigned long long)st[5], (unsigned long long)st[6],
           (long long)__atomic_load_n(&stg_chunks, __ATOMIC_RELAXED), plat_xchg64(&cow_pool_wait, 0) / 1e6 / f,
           st[8] / 1e6 / f, st[9] / 1e6 / f, st[12] / f, st[10] / 1e6 / f, st[11] / f, st[13] / 1e6,
           plat_xchg64(&cow_stage_ns, 0) / 1e6 / f);
    // The two fallbacks read pages live and late, as without the snapshot, so explosions can come back: say so loudly.
    static uint64_t full_all, nostg_all;
    full_all += st[3], nostg_all += (uint64_t)nostg;
    if (st[3] || nostg)
        rt_log("mem: WARNING: the copy-on-write snapshot fell back to late reads in the last %llu frames: %llu blocks "
               "not saved (the %llu MiB arena was full; raise XCX_MIRROR_COW_MIB), %lld regions without staging memory; "
               "since the start %llu and %llu",
               (unsigned long long)f, (unsigned long long)st[3],
               (unsigned long long)(mem_cow_arena_bytes() >> 20), (long long)nostg, (unsigned long long)full_all,
               (unsigned long long)nostg_all);
}

// Replay thread, the first access of this submission: queues the copies of the pages written since the last sync.
static void mirror_sync(PoolRec *r) {
    uint64_t t0 = qpc();
    r->acc_sub = msub;
    uint64_t lo = r->import_lo, hi = r->import_hi;
    uint64_t fa = 0, fb = 0;
    if (eager_on && eager_cur_gen) {
        int efailed = 0;
        for (int i = 0; i < eager_cur_nfailed && !efailed; i++) {
            if (__atomic_load_n(&eager_cur_failed[i].r, __ATOMIC_RELAXED) == r) {
                efailed = 1;
                fa = eager_cur_failed[i].fl_lo, fb = eager_cur_failed[i].fl_hi;
                eager_cur_failed[i].fl_hi = 0;
            }
        }
        uint32_t sg = __atomic_load_n(&r->esnap_seen_gen, __ATOMIC_ACQUIRE);
        if (!efailed && sg && sg <= eager_cur_gen) {
            if (r->mgen != eager_cur_gen) {
                plat_mutex_lock(&gen_lock);
                if (r->mgen != eager_cur_gen) r->mgen = eager_cur_gen;
                plat_mutex_unlock(&gen_lock);
            }
            // eager_submit() already captured explicit flushes at submit time; post-submit flushes belong to the next submit.
            mrep.syncs++;
            mrep.sync_t += qpc() - t0;
            return;
        }
    }
    uint64_t r0 = lo >> SNAP_SHIFT, r1 = (hi - 1) >> SNAP_SHIFT;
    int excl = 0;
    plat_mutex_lock_shared(&gen_lock);
    for (uint64_t k = r0; k <= r1; k++)
        if (snap_at[k] != mepoch) { excl = 1; break; }
    if (excl) {
        plat_mutex_unlock_shared(&gen_lock);
        plat_mutex_lock(&gen_lock);
        mrep.sync_queries += snap_regions(r0, r1, mepoch);
    }
    uint32_t since = r->mgen;
    for (uint64_t k = r0; k <= r1; k++) {
        uint64_t a = k << SNAP_SHIFT, b = a + (1ull << SNAP_SHIFT);
        if (a < lo) a = lo;
        if (b > hi) b = hi;
        if (snap_untracked[k]) {
            if (cow_cur) range_add(&cowq, &ncowq, &ccowq, r, a - lo, b - a);
            else range_add(&pend, &npend, &cpend, r, a - lo, b - a);
            continue;
        }
        if (reg_max[k] <= since) continue;
        const uint32_t *ch = gen_chunk[a >> GEN_CHUNK_SHIFT];   // a 2 MiB region lies in one chunk
        if (!ch) continue;
        for (uint64_t x = a; x < b; x += 1ull << GEN_PAGE_SHIFT)
            if (ch[(x >> GEN_PAGE_SHIFT) & (GEN_PER_CHUNK - 1)] > since) {
                if (cow_cur) range_add(&cowq, &ncowq, &ccowq, r, x - lo, 1ull << GEN_PAGE_SHIFT);
                else range_add(&pend, &npend, &cpend, r, x - lo, 1ull << GEN_PAGE_SHIFT);
            }
    }
    r->mgen = gen_now;
    if (excl) plat_mutex_unlock(&gen_lock);
    else plat_mutex_unlock_shared(&gen_lock);
    if (ncowq) cow_stage();
    if (fa < fb) range_add(&pend, &npend, &cpend, r, fa - lo, fb - fa);
    if (__atomic_load_n(&r->fl_hi, __ATOMIC_ACQUIRE)) {
        plat_mutex_lock(&flush_lock);
        uint64_t a = r->fl_lo, b = r->fl_hi;
        __atomic_store_n(&r->fl_hi, 0, __ATOMIC_RELEASE);
        plat_mutex_unlock(&flush_lock);
        a = a > lo ? a & ~0xfffull : lo;
        b = b < hi ? (b + 0xfff) & ~0xfffull : hi;
        if (a < b) range_add(&pend, &npend, &cpend, r, a - lo, b - a);
    }
    mrep.syncs++;
    mrep.sync_t += qpc() - t0;
}

// The pool lock keeps the list and each counter alive. Only replay writes the map. A present
// can sample its byte count while the next submission is being recorded.
static void coverage_log(uint64_t frame) {
    uint64_t covered = 0, total = 0, remainder = 0;
    int missing = 0;
    plat_mutex_lock_shared(&pool_lock);
    for (int i = 0; i < nm; i++) {
        PoolRec *r = mlist[i];
        if (!r->coverage) { missing++; continue; }
        uint64_t n = r->import_hi - r->import_lo;
        uint64_t tail = __atomic_load_n(&r->coverage->remainder, __ATOMIC_ACQUIRE);
        remainder += tail;
        uint64_t used = __atomic_load_n(&r->coverage->covered, __ATOMIC_RELAXED);
        total += n;
        covered += used;
        if (n >= (64ull << 20))
            rt_log("mem: coverage frame %llu: mirror %d: %llu of %llu KiB (%llu KiB from remainders)", (unsigned long long)frame, i,
                   (unsigned long long)(used >> 10), (unsigned long long)(n >> 10), (unsigned long long)(tail >> 10));
    }
    plat_mutex_unlock_shared(&pool_lock);
    rt_log("mem: coverage frame %llu: total %llu of %llu KiB (%llu KiB from remainders), %d unmeasured",
           (unsigned long long)frame,
           (unsigned long long)(covered >> 10), (unsigned long long)(total >> 10),
           (unsigned long long)(remainder >> 10), missing);
}

void vk_mem_use(VkMemSpan *sp, uint64_t bytes, int remainder) {
    PoolRec *r = sp->pool;
    if (r->direct) return;   // already device-local, synchronized by vk_mem_shadow_sync
    if (r->mstate == MS_NONE || r->mstate == MS_RETRY) {
        // A transfer can write the imported buffer before its first binding. The prologue runs before
        // that transfer, and a CPU snapshot can also miss a write from a previous submission still in
        // flight. Keep using the import until the write completes, without waiting on the replay thread.
        int pending = r->import_write && r->import_write > vk_sync_fence_done();
        if (!pending && (r->mstate == MS_NONE || retry_due(r))) mirror_create(r);
    }
    if (r->mstate != MS_ON) return;
    if (r->acc_sub != msub) mirror_sync(r);
    if (r->coverage) mirror_coverage_mark(r->coverage, r->import_hi - r->import_lo, sp->offset, bytes, remainder);
    sp->buffer = r->mbuf;
}

void vk_mem_pick(VkMemSpan *sp, uint64_t bytes) {
    PoolRec *r = sp->pool;
    if (!r || r->mstate != MS_ON) return;
    if (r->acc_sub != msub) mirror_sync(r);
    if (r->coverage) mirror_coverage_mark(r->coverage, r->import_hi - r->import_lo, sp->offset, bytes, 0);
    sp->buffer = r->mbuf;
}

void vk_mem_coverage_probe(void) {
    if (coverage_on) coverage_log(0);
}

int vk_mem_mirror_probe(uint64_t addr) {
    VkMemSpan sp;
    if (!vk_mirror_on || !vk_mem_resolve(addr, 1, &sp) || !sp.pool) return 0;
    mepoch = vk_texture_epoch();
    vk_mem_use(&sp, 0, 0);   // The probe only creates the mirror here.
    return ((PoolRec *)sp.pool)->mstate == MS_ON;
}

void vk_mem_gpu_wrote(const VkMemSpan *sp, uint64_t size) {
    PoolRec *r = sp->pool;
    if (!vk_mirror_on || !r || !size) return;
    if ((r->mstate == MS_NONE || r->mstate == MS_RETRY) && sp->buffer == r->buf) {
        // vk_sync_submit publishes the next value only after recording all parts of this submission.
        r->import_write = vk_sync_issued() + 1;
        return;
    }
    if (r->mstate != MS_ON || sp->buffer != r->mbuf) return;
    range_add(&wbl, &nwbl, &cwbl, r, sp->offset, size);
}

void nvn_pool_flushed(const pool_t *p, uint64_t off, uint64_t size) {
    if (!vk_mirror_on || !size || !p->mem) return;
    plat_inc64(&m_flush_calls);
    plat_add64(&m_flush_bytes, (int64_t)size);
    plat_mutex_lock_shared(&pool_lock);
    const pidx_ent *e = pidx_find(&pool_index, (uintptr_t)p->mem, 0);
    PoolRec *r = e && e->key == p ? e->buf : NULL;
    if (r && r->mstate == MS_ON) {
        uint64_t a = (uintptr_t)p->mem + off, b = a + size;
        plat_mutex_lock(&flush_lock);
        if (!r->fl_hi) {
            r->fl_lo = a;
            __atomic_store_n(&r->fl_hi, b, __ATOMIC_RELEASE);
        } else {
            if (a < r->fl_lo) r->fl_lo = a;
            if (b > r->fl_hi) __atomic_store_n(&r->fl_hi, b, __ATOMIC_RELEASE);
        }
        plat_mutex_unlock(&flush_lock);
    }
    plat_mutex_unlock_shared(&pool_lock);
}

// gen_lock exclusive: freezes up to FREEZE_PER_SUB candidate regions still idle. The query after the
// protection collects the writes made before it took effect.
static void freeze_pass(void) {
    for (int done = 0; nfcand && done < FREEZE_PER_SUB;) {
        uint64_t j = fcand[--nfcand], a = j << REG_SHIFT;
        if (ww_ep - reg_last[j] < (uint32_t)freeze_idle || mem_frozen(a)) continue;
        done++;
        if (!mem_freeze(a)) { n_frz_refused++; continue; }
        query_stamp(a, a + (1ull << REG_SHIFT), ++gen_now);
    }
}

void vk_mem_mirror_begin(void) {
    if (!vk_mirror_on) {   // import mode: the texture checks' snapshots still skip frozen regions
        if (!freeze_idle) return;
        plat_mutex_lock(&gen_lock);
        ww_ep++;
        freeze_pass();
        plat_mutex_unlock(&gen_lock);
        return;
    }
    uint64_t t0 = qpc();
    // A present on another thread must not make a retry eligible halfway through recording.
    retry_frame = __atomic_load_n(&presented, __ATOMIC_RELAXED);
    uint32_t prev = msub;
    msub = msub + 1 ? msub + 1 : 1;
    __atomic_add_fetch(&mirror_gen, 1, __ATOMIC_RELEASE);
    mepoch = vk_texture_epoch();
    uint64_t q = 0, run0 = 0, run1 = 0;
    int have = 0;
    plat_mutex_lock_shared(&pool_lock);
    plat_mutex_lock(&gen_lock);
    ww_ep++;
    uint64_t b0 = ww_bytes;
    for (int i = 0; i < nm; i++) {
        const PoolRec *r = mlist[i];
        if (r->acc_sub != prev) continue;
        if (eager_on && __atomic_load_n(&r->esnap_seen_gen, __ATOMIC_ACQUIRE)) continue;   // eager_submit queries it
        uint64_t a = r->import_lo >> SNAP_SHIFT, b = (r->import_hi - 1) >> SNAP_SHIFT;
        if (have && a <= run1 + 1 + (uint64_t)mirror_gap) {
            if (b > run1) run1 = b;
            continue;
        }
        if (have) q += snap_regions(run0, run1, mepoch);
        run0 = a, run1 = b, have = 1;
    }
    if (have) q += snap_regions(run0, run1, mepoch);
    mrep.presnap_bytes += ww_bytes - b0;
    if (freeze_idle) freeze_pass();
    plat_mutex_unlock(&gen_lock);
    plat_mutex_unlock_shared(&pool_lock);
    mrep.subs++;
    mrep.presnap_queries += q;
    mrep.presnap_t += qpc() - t0;
}

int vk_mem_mirror_pending(void) { return npend + ncow_sp + __atomic_load_n(&eager_q_work, __ATOMIC_RELAXED); }

// Issue 210: the prologue's copies used to read the imported guest buffer when the GPU reached them. A GPU-bound game
// (100% load at 1440p and up, Mailbox or no frame limit) runs one or two submissions behind, and by then the game has
// rewritten those vertex and storage pages for the next frame: whole meshes drawn from half-written data (polygons
// stretched across the screen). Now the replay copies the pages into a staging buffer at the submit (CPU memcpy, the
// bytes as the game left them when it submitted) and the GPU copies the staging buffer. A batch over SNAP_MAX (the first
// use of a big pool, at load) keeps the live copy. XCX_MIRROR_SNAPSHOT=0: the old live copies.
// With XCX_MIRROR_COW on, this replay-time snapshot still handles pend (first uses, and explicit flushes in
// lazy or fallback mode). The prologue copies pend first, then the eager or lazy staged bytes after a barrier so
// the submit-time data wins where they overlap.
#define SNAP_MAX (64ull << 20)
typedef struct { const uint8_t *src; uint64_t pos, len; } SnapPiece;
typedef struct {
    VkBuffer buf;
    VmaAllocation alloc;
    const uint8_t *map;                // check mode: the snapshot, and where each piece came from
    SnapPiece *pc;
    int npc, cpc;
} SnapBuf;
static volatile int64_t sc_subs, sc_changed_subs, sc_changed_bytes, sc_bytes;   // check mode, since the last log
// Write-backs (vk_mem_mirror_end) of submissions the GPU may not have run yet: guest memory there gets the GPU's
// bytes only when it does, so a snapshot would copy the bytes from before over the mirror. The bytes one covers keep
// the live copy, which runs after the write-back in queue order.
typedef struct { PoolRec *r; uint64_t off, size, fence; } WbPend;
static WbPend *wbp;                    // replay
static int nwbp, cwbp;
static MRange *live;                   // replay: this prologue's ranges that keep the live copy
static int nlive, clive;

static void wbp_prune(void) {
    uint64_t done = vk_sync_fence_done();
    int k = 0;
    for (int j = 0; j < nwbp; j++)
        if (wbp[j].fence > done) wbp[k++] = wbp[j];
    nwbp = k;
}

static void snap_free(void *arg) {   // completion thread, once the submission that copied from it is done
    SnapBuf *sb = arg;
    if (sb->pc) {   // check mode: bytes the CPU changed between the submit and the GPU finishing the submission
        int64_t changed = 0, total = 0;
        for (int i = 0; i < sb->npc; i++) {
            const SnapPiece *p = &sb->pc[i];
            total += (int64_t)p->len;
            for (uint64_t o = 0; o < p->len; o += 256) {
                uint64_t n = p->len - o < 256 ? p->len - o : 256;
                if (memcmp(sb->map + p->pos + o, p->src + o, (size_t)n)) changed += (int64_t)n;
            }
        }
        plat_inc64(&sc_subs);
        plat_add64(&sc_bytes, total);
        if (changed) plat_inc64(&sc_changed_subs), plat_add64(&sc_changed_bytes, changed);
        free(sb->pc);
    }
    vmaDestroyBuffer(vk_ctx()->vma, sb->buf, sb->alloc);
    free(sb);
}

// Merges a[] (sorted by range_cmp) as copy_ranges does; returns the merged bytes.
static uint64_t merged_bytes(const MRange *a, int n) {
    uint64_t total = 0, end = 0;
    const PoolRec *cur = NULL;
    for (int i = 0; i < n; i++) {
        uint64_t lim = a[i].r->import_hi - a[i].r->import_lo, lo = a[i].off, hi = a[i].off + a[i].size;
        if (hi > lim) hi = lim;
        if (lo >= hi) continue;
        if (a[i].r != cur) cur = a[i].r, end = 0;
        else if (lo < end) lo = end;
        if (hi > lo) total += hi - lo;
        if (hi > end) end = hi;
    }
    return total;
}

static void live_add(PoolRec *r, uint64_t off, uint64_t size) {
    if (nlive == clive) grow((void **)&live, &clive, sizeof *live);
    live[nlive++] = (MRange){r, off, size};
}

// Moves the bytes of m that a pending write-back covers into live[] and appends the rest, split around them, to
// keep[]. Only those bytes need the queue order: the rest of a page next to a GPU-written range is the game's own data.
static MRange *keep;
static int nkeep, ckeep;
static void wb_split(MRange m) {
    while (m.size) {
        uint64_t lo = m.off + m.size, hi = lo;   // the first pending write-back in m, clipped
        for (int j = 0; j < nwbp; j++) {
            if (wbp[j].r != m.r || wbp[j].off >= m.off + m.size || wbp[j].off + wbp[j].size <= m.off) continue;
            uint64_t a = wbp[j].off > m.off ? wbp[j].off : m.off, b = wbp[j].off + wbp[j].size;
            if (b > m.off + m.size) b = m.off + m.size;
            if (a < lo) lo = a, hi = b;
            else if (a == lo && b > hi) hi = b;
        }
        if (lo > m.off) {
            if (nkeep == ckeep) grow((void **)&keep, &ckeep, sizeof *keep);
            keep[nkeep++] = (MRange){m.r, m.off, lo - m.off};
        }
        if (hi > lo) live_add(m.r, lo, hi - lo);
        m.size = m.off + m.size - hi;
        m.off = hi;
    }
}

// Records the copies of a[] (n > 0) from a snapshot taken now, except the bytes that a pending write-back covers,
// which it moves into live[] for the caller's copy_ranges. Ranges of SNAP_BIG and up (a pool's first use, at load)
// go live when the batch exceeds SNAP_MAX, and the whole batch when the rest still does.
#define SNAP_BIG (4ull << 20)
static void snap_ranges(VkCommandBuffer cb, MRange *a, int n, uint64_t fence) {
    uint64_t t0 = qpc();
    wbp_prune();
    nlive = 0;
    if (nwbp) {
        nkeep = 0;
        for (int i = 0; i < n; i++) wb_split(a[i]);
        a = keep, n = nkeep;
    }
    qsort(a, (size_t)n, sizeof *a, range_cmp);
    if (merged_bytes(a, n) > SNAP_MAX) {
        int k = 0;
        for (int i = 0; i < n; i++)
            if (a[i].size >= SNAP_BIG) live_add(a[i].r, a[i].off, a[i].size);
            else a[k++] = a[i];
        n = k;
    }
    if (!n) return;
    uint64_t total = merged_bytes(a, n);
    SnapBuf *sb = total && total <= SNAP_MAX ? calloc(1, sizeof *sb) : NULL;
    if (!sb) {
        uint64_t b0 = mrep.upload_bytes;
        copy_ranges(cb, a, n, 1, &mrep.upload_bytes, &mrep.upload_copies);
        mrep.live_bytes += mrep.upload_bytes - b0;
        return;
    }
    uint8_t *dst = vk_staging(total, &sb->buf, &sb->alloc);
    if (mirror_snap_check) sb->map = dst;
    uint64_t pos = 0;
    for (int i = 0; i < n;) {
        PoolRec *r = a[i].r;
        uint64_t lim = r->import_hi - r->import_lo, end = 0;
        int k = 0;
        for (; i < n && a[i].r == r; i++) {
            uint64_t lo = a[i].off, hi = a[i].off + a[i].size;
            if (hi > lim) hi = lim;
            if (lo < end) lo = end;
            if (lo >= hi) continue;
            end = hi;
            memcpy(dst + pos, (const uint8_t *)(uintptr_t)(r->import_lo + lo), (size_t)(hi - lo));
            if (sb->map) {
                if (sb->npc == sb->cpc) grow((void **)&sb->pc, &sb->cpc, sizeof *sb->pc);
                sb->pc[sb->npc++] = (SnapPiece){(const uint8_t *)(uintptr_t)(r->import_lo + lo), pos, hi - lo};
            }
            if (k && mregions[k - 1].dstOffset + mregions[k - 1].size == lo) mregions[k - 1].size += hi - lo;
            else {
                if (k == cregions) grow((void **)&mregions, &cregions, sizeof *mregions);
                mregions[k++] = (VkBufferCopy){pos, lo, hi - lo};
            }
            pos += hi - lo;
        }
        if (!k) continue;
        vkCmdCopyBuffer(cb, sb->buf, r->mbuf, (uint32_t)k, mregions);
        mrep.upload_copies += (uint64_t)k;
    }
    vmaFlushAllocation(vk_ctx()->vma, sb->alloc, 0, VK_WHOLE_SIZE);
    mrep.upload_bytes += total;
    mrep.snap_bytes += total;
    mrep.snap_t += qpc() - t0;
    vk_completion_add(fence, snap_free, sb);
}

void vk_mem_mirror_prologue(VkCommandBuffer cb, uint64_t fence) {
    int has_eager = __atomic_load_n(&eager_q_count, __ATOMIC_ACQUIRE) != 0;
    int has_eager_work = __atomic_load_n(&eager_q_work, __ATOMIC_ACQUIRE) != 0;
    if (!npend && !ncow_sp && !has_eager) return;
    mbarrier(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
             VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT);
    uint64_t b0 = mrep.upload_bytes;
    if (npend && !mirror_snap) copy_ranges(cb, pend, npend, 1, &mrep.upload_bytes, &mrep.upload_copies);
    else if (npend) {
        snap_ranges(cb, pend, npend, fence);
        b0 = mrep.upload_bytes;   // snap_ranges counted its own live copies
        if (nlive) {   // after the snapshot's copies: a big live range may cover some of them
            mbarrier(cb, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
                     VK_ACCESS_2_TRANSFER_WRITE_BIT);
            qsort(live, (size_t)nlive, sizeof *live, range_cmp);
            copy_ranges(cb, live, nlive, 1, &mrep.upload_bytes, &mrep.upload_copies);
        }
        nlive = 0;
    }
    mrep.live_bytes += mrep.upload_bytes - b0;
    if (npend && (ncow_sp || has_eager_work))   // the staged bytes win where a live copy overlaps them
        mbarrier(cb, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
                 VK_ACCESS_2_TRANSFER_WRITE_BIT);
    if (ncow_sp) cow_record(cb);
    if (has_eager) eager_record(cb, fence);
    mbarrier(cb, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
             VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    npend = 0;
    mrep.prologues++;
}

// ---- verify mode
typedef struct { PoolRec *r; uint64_t off, len, dst; uint32_t mgen; } VSample;
typedef struct { uint32_t sub; int n; VkBuffer buf; VmaAllocation alloc; const uint8_t *map; VSample s[VERIFY_SAMPLES]; } VJob;
static int ver_i;
static uint64_t ver_off;

// The CPU wrote the page since the mirror's sync that mgen records: stamped later, or its write-watch bit is set.
static int page_dirty(uint64_t a, uint32_t mgen) {
    uint32_t *s = gen_slot(a, 0);
    if (s && __atomic_load_n(s, __ATOMIC_RELAXED) > mgen) return 1;
    uint64_t p[1];
    return mem_written_peek(a, 1ull << GEN_PAGE_SHIFT, p, 1) != 0;   // UINT64_MAX (not watched) counts as written
}

static void verify_cb(void *arg) {   // completion thread
    VJob *j = arg;
    static volatile int32_t logged;
    uint64_t pages = 0, skipped = 0, bad = 0;
    for (int i = 0; i < j->n; i++) {
        const VSample *s = &j->s[i];
        PoolRec *r = s->r;
        uint32_t wb = __atomic_load_n(&r->wb_sub, __ATOMIC_RELAXED);
        if (wb != j->sub && wb - j->sub < 0x80000000u) {   // a later submission wrote back into it
            skipped += s->len >> GEN_PAGE_SHIFT;
            continue;
        }
        for (uint64_t o = 0; o < s->len; o += 1ull << GEN_PAGE_SHIFT) {
            uint64_t a = r->import_lo + s->off + o;
            const uint8_t *m = j->map + s->dst + o, *g = (const uint8_t *)(uintptr_t)a;
            pages++;
            if (!memcmp(m, g, 1ull << GEN_PAGE_SHIFT)) continue;
            if (page_dirty(a, s->mgen)) { skipped++; continue; }
            bad++;
            if (plat_inc32(&logged) <= VERIFY_LOG) {
                int k = 0, e = (1 << GEN_PAGE_SHIFT) - 1;
                while (k < e && m[k] == g[k]) k++;
                while (e > k && m[e] == g[e]) e--;
                char f[160];
                flag_names(r->flags, f, sizeof f);
                rt_log("mem: verify mismatch: pool %#llx+%#llx (%s) offset %#llx: bytes %#x..%#x of the page differ, "
                       "mirror %02x guest %02x at the first (submission %u)", (unsigned long long)r->lo,
                       (unsigned long long)r->size, f, (unsigned long long)(a - r->lo), k, e, m[k], g[k], j->sub);
            }
        }
    }
    plat_add64(&v_pages, (int64_t)pages);
    plat_add64(&v_skipped, (int64_t)skipped);
    plat_add64(&v_mismatch, (int64_t)bad);
    vmaDestroyBuffer(vk_ctx()->vma, j->buf, j->alloc);
    free(j);
}

static int verify_record(VkCommandBuffer cb, uint64_t fence) {
    VJob *j = calloc(1, sizeof *j);
    if (!j) rt_fatal("vk: out of memory");
    uint64_t left = VERIFY_BYTES, dst = 0;
    plat_mutex_lock_shared(&pool_lock);
    for (int tries = 0; nm && left && j->n < VERIFY_SAMPLES && tries <= nm; tries++) {
        if (ver_i >= nm) ver_i = 0, ver_off = 0;
        PoolRec *r = mlist[ver_i];
        uint64_t size = r->import_hi - r->import_lo;
        if (ver_off >= size) { ver_i++, ver_off = 0; continue; }
        uint64_t len = size - ver_off < left ? size - ver_off : left;
        j->s[j->n++] = (VSample){r, ver_off, len, dst, r->mgen};
        dst += len, left -= len, ver_off += len;
        if (ver_off >= size) ver_i++, ver_off = 0;
    }
    plat_mutex_unlock_shared(&pool_lock);
    if (!j->n) { free(j); return 0; }
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = dst,
                             .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST,
                                  .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT};
    VmaAllocationInfo info;
    if (vmaCreateBuffer(vk_ctx()->vma, &bi, &ai, &j->buf, &j->alloc, &info) != VK_SUCCESS) { free(j); return 0; }
    j->map = info.pMappedData;
    j->sub = msub;
    mbarrier(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
             VK_ACCESS_2_TRANSFER_READ_BIT);
    for (int i = 0; i < j->n; i++) {
        VkBufferCopy c = {j->s[i].off, j->s[i].dst, j->s[i].len};
        vkCmdCopyBuffer(cb, j->s[i].r->mbuf, j->buf, 1, &c);
    }
    mbarrier(cb, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_HOST_BIT,
             VK_ACCESS_2_HOST_READ_BIT);
    vk_completion_add(fence, verify_cb, j);
    return j->n + 2;
}

int vk_mem_mirror_end(VkCommandBuffer cb, uint64_t fence) {
    if (!vk_mirror_on) return 0;
    int rec = 0;
    if (nwbl) {
        mbarrier(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
                 VK_ACCESS_2_TRANSFER_READ_BIT);
        if (mirror_snap) wbp_prune();
        for (int i = 0; i < nwbl; i++) {
            wbl[i].r->wb_sub = msub;
            if (!mirror_snap) continue;
            if (nwbp == cwbp) grow((void **)&wbp, &cwbp, sizeof *wbp);
            wbp[nwbp++] = (WbPend){wbl[i].r, wbl[i].off, wbl[i].size, fence};
        }
        if (cow_on || eager_on) {
            WbEnt *e = calloc(1, sizeof *e);
            if (e) e->r = malloc((size_t)nwbl * sizeof(MRange));
            if (!e || !e->r) rt_fatal("vk: out of memory (mirror write-backs)");
            memcpy(e->r, wbl, (size_t)nwbl * sizeof(MRange));
            e->n = nwbl;
            e->fence = fence;
            if (nwbe == cwbe) grow((void **)&wbe, &cwbe, sizeof *wbe);
            wbe[nwbe++] = e;
            vk_completion_add(fence, wb_signal, e);
        }
        mrep.wb_ranges += (uint64_t)nwbl;
        rec += copy_ranges(cb, wbl, nwbl, 0, &mrep.wb_bytes, &mrep.wb_copies) + 2;
        mbarrier(cb, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_HOST_BIT | VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                 VK_ACCESS_2_HOST_READ_BIT | VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
        nwbl = 0;
    }
    if (mirror_verify) rec += verify_record(cb, fence);
    if (cow_on) cow_retire(fence);
    plat_mutex_lock(&mirror_stat_lock);
    uint64_t *d = (uint64_t *)&macc, *s = (uint64_t *)&mrep;
    for (size_t i = 0; i < sizeof macc / sizeof(uint64_t); i++) d[i] += s[i];
    plat_mutex_unlock(&mirror_stat_lock);
    memset(&mrep, 0, sizeof mrep);
    return rec;
}

// One summary line: with XCX_TRACE=perf every 60 frames, else at frames 600 and 1800.
static void mirror_log(uint64_t frame) {
    static uint64_t last, ww_last;
    plat_mutex_lock(&gen_lock);
    uint64_t wc = ww_calls, wb = ww_bytes, wt = ww_ticks, dc = ww_dirty_calls, dt = ww_dirty_ticks, wp = ww_pages;
    ww_pages = 0;
    uint64_t nr = n_frz_refused;
    ww_calls = ww_bytes = ww_ticks = ww_dirty_calls = ww_dirty_ticks = n_frz_refused = 0;
    plat_mutex_unlock(&gen_lock);
    double wf = frame > ww_last ? (double)(frame - ww_last) : 1.0;
    ww_last = frame;
    uint64_t fz, ff, ft, fo;
    mem_freeze_stats(&fz, &ff, &ft, &fo);
    if (rt_trace & RT_TRACE_PERF)
        rt_log("mem: write-watch frame %llu: per frame, every consumer: %.1f queries over %.1f MiB, %.3f ms (%.1f found "
               "%.0f written pages, %.3f ms); frozen %.0f MiB; since the last line: freezes %llu, thaws by a write %llu, by a file read "
               "or mapping change %llu, refused %llu",
               (unsigned long long)frame, wc / wf, wb / wf / 1048576.0, qpc_ms(wt) / wf, dc / wf, wp / wf, qpc_ms(dt) / wf,
               fz * 2.0, (unsigned long long)ff, (unsigned long long)ft, (unsigned long long)fo, (unsigned long long)nr);
    if (!vk_mirror_on) return;
    plat_mutex_lock(&mirror_stat_lock);
    MirrorAcc a = macc;
    memset(&macc, 0, sizeof macc);
    plat_mutex_unlock(&mirror_stat_lock);
    double f = frame > last ? (double)(frame - last) : 1.0, M = 1048576.0;
    last = frame;
    uint64_t fc = (uint64_t)plat_xchg64(&m_flush_calls, 0), fb = (uint64_t)plat_xchg64(&m_flush_bytes, 0);
    char ver[400] = "";
    if (mirror_snap_check) {
        int64_t n = plat_xchg64(&sc_subs, 0), cn = plat_xchg64(&sc_changed_subs, 0);
        int64_t cb = plat_xchg64(&sc_changed_bytes, 0), tb = plat_xchg64(&sc_bytes, 0);
        snprintf(ver, sizeof ver, "; snapshot check: %lld of %lld submissions had pages rewritten before their fence, "
                 "%.3f of %.3f MiB", (long long)cn, (long long)n, cb / M, tb / M);
    } else if (mirror_verify)
        snprintf(ver, sizeof ver, "; verify: pages compared %lld, skipped %lld (written since), mismatches %lld",
                 (long long)plat_xchg64(&v_pages, 0), (long long)plat_xchg64(&v_skipped, 0),
                 (long long)plat_xchg64(&v_mismatch, 0));
    rt_log("mem: mirror frame %llu: pools %lld, %.1f MiB device-local; in host memory %lld (%.1f MiB); refusals: "
           "budget %lld (%.1f MiB), untracked "
           "%lld, overlapping %lld, failed %lld; per frame: submits %.2f, syncs %.1f, upload %.3f MiB in %.1f ranges, "
           "first use %.2f pools %.3f MiB, write-back %.3f MiB in %.1f ranges, flush calls %.1f (%.3f MiB), queries "
           "%.1f pre-snap (%.1f MiB) + %.1f sync, prologues %.2f, tracking cpu %.3f ms (pre-snap %.3f, syncs %.3f); upload "
           "snapshot %.3f MiB (%.3f ms), live %.3f MiB%s",
           (unsigned long long)frame, (long long)m_live_n, m_live_bytes / M, (long long)m_host_n, m_host_bytes / M,
           (long long)m_refused_n[MR_BUDGET],
           m_refused_bytes[MR_BUDGET] / M, (long long)m_refused_n[MR_UNTRACKED], (long long)m_refused_n[MR_OVERLAP],
           (long long)m_refused_n[MR_ALLOC], a.subs / f, a.syncs / f, a.upload_bytes / f / M, a.upload_copies / f,
           a.first_n / f, a.first_bytes / f / M, a.wb_bytes / f / M, a.wb_copies / f, fc / f, fb / f / M,
           a.presnap_queries / f, a.presnap_bytes / f / M, a.sync_queries / f, a.prologues / f, qpc_ms(a.presnap_t + a.sync_t) / f,
           qpc_ms(a.presnap_t) / f, qpc_ms(a.sync_t) / f, a.snap_bytes / f / M, qpc_ms(a.snap_t) / f, a.live_bytes / f / M,
           ver);
}

// With XCX_TRACE=perf every 600 frames: what holds device-local memory, to see what grows over a long session.
// VMA's blocks and allocations on the device-local heaps, texture entries with their own memory, the VRAM mirrors and
// the objects waiting for their last submission to retire.
static void vram_log(uint64_t frame) {
    VkCtx *c = vk_ctx();
    if (!c) return;
    VmaBudget vb[VK_MAX_MEMORY_HEAPS];
    vmaGetHeapBudgets(c->vma, vb);
    uint64_t blocks = 0, block_bytes = 0, allocs = 0, alloc_bytes = 0;
    for (uint32_t h = 0; h < c->mem_props.memoryHeapCount && h < VK_MAX_MEMORY_HEAPS; h++)
        if (c->mem_props.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            blocks += vb[h].statistics.blockCount, block_bytes += vb[h].statistics.blockBytes,
                allocs += vb[h].statistics.allocationCount, alloc_bytes += vb[h].statistics.allocationBytes;
    VkTexCensus t;
    vk_texture_census(&t);
    const double M = 1048576.0;
    rt_log("mem: vram frame %llu: vma %llu blocks %.0f MiB, %llu allocations %.0f MiB; textures live %llu (own memory %llu, "
           "%.0f MiB), released %llu (own memory %llu, %.0f MiB); mirrors %lld %.0f MiB; releases pending %d",
           (unsigned long long)frame, (unsigned long long)blocks, block_bytes / M, (unsigned long long)allocs,
           alloc_bytes / M, (unsigned long long)t.live, (unsigned long long)t.own_live, t.bytes_live / M,
           (unsigned long long)t.released, (unsigned long long)t.own_released, t.bytes_released / M, (long long)m_live_n,
           m_live_bytes / M, dead_pending());
}

// Device class: INTEGRATED -> uma; a discrete GPU with a DEVICE_LOCAL heap of 1 GiB or more beside a
// heap that is not device-local (host memory) -> discrete; otherwise uma (import everywhere). Sets the mirror mode.
void vk_mem_class_log(const VkPhysicalDeviceProperties *p, const VkPhysicalDeviceMemoryProperties *m) {
    int big_local = -1, host_heap = -1;
    for (uint32_t h = 0; h < m->memoryHeapCount; h++) {
        if (m->memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
            if (m->memoryHeaps[h].size >= (1ull << 30) && big_local < 0) big_local = (int)h;
        } else if (host_heap < 0) host_heap = (int)h;
    }
    static const char *const types[] = {"other", "integrated", "discrete", "virtual", "cpu"};
    int t = (int)p->deviceType;
    const char *tn = t >= 0 && t <= 4 ? types[t] : "unknown";
    const char *cls, *why;
    if (p->deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) cls = "uma", why = "integrated gpu";
    else if (p->deviceType != VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) cls = "uma", why = "not a discrete gpu";
    else if (big_local < 0) cls = "uma", why = "no device-local heap of 1 GiB or more";
    else if (host_heap < 0) cls = "uma", why = "every heap is device-local";
    else cls = "discrete", why = "device-local heap separate from host memory";
    int discrete = cls[0] == 'd';
    char line[2048];
    size_t k = (size_t)snprintf(line, sizeof line, "mem: class %s (%s; device type %d %s, %s)", cls, why, t, tn, p->deviceName);
    for (uint32_t h = 0; h < m->memoryHeapCount; h++)
        k += (size_t)snprintf(line + k, k < sizeof line ? sizeof line - k : 0, "; heap %u %.0f MiB flags %#x%s%s", h,
                              m->memoryHeaps[h].size / 1048576.0, m->memoryHeaps[h].flags,
                              m->memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT ? " DEVICE_LOCAL" : "",
                              m->memoryHeaps[h].flags & VK_MEMORY_HEAP_MULTI_INSTANCE_BIT ? " MULTI_INSTANCE" : "");
    rt_log("%s", line);
    k = (size_t)snprintf(line, sizeof line, "mem: types");
    for (uint32_t i = 0; i < m->memoryTypeCount; i++) {
        VkMemoryPropertyFlags f = m->memoryTypes[i].propertyFlags;
        k += (size_t)snprintf(line + k, k < sizeof line ? sizeof line - k : 0, "; %u heap %u flags %#x%s%s%s%s%s", i,
                              m->memoryTypes[i].heapIndex, f, f & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT ? " DEVICE_LOCAL" : "",
                              f & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT ? " HOST_VISIBLE" : "",
                              f & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT ? " HOST_COHERENT" : "",
                              f & VK_MEMORY_PROPERTY_HOST_CACHED_BIT ? " HOST_CACHED" : "",
                              f & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT ? " LAZY" : "");
    }
    rt_log("%s", line);
    mirror_mode(discrete);
}

// ---------------------------------------------------------------- upload batches and deferred destruction
typedef struct { VkBuffer buf; VmaAllocation alloc; } Staging;
typedef struct {
    VkCommandBuffer cb;
    VkFence fence;
    uint64_t seq;
    Staging *stg;
    int nstg, cap;
    VkBuffer image_staging;
    uint8_t *image_map;
    VkDeviceSize image_used;
} Batch;

enum { DEAD_IMAGE = 1, DEAD_IMAGE_VMA, DEAD_VIEW, DEAD_BUFFER_VMA };
typedef struct { int kind; uint64_t handle; VmaAllocation alloc; uint64_t seq, tl; } Dead;

static PlatRMutex cmd_lock;
static PlatOnce cmd_once = PLAT_ONCE_INIT;
static VkCommandPool cmd_pool;
static Batch open_b;
static int open_active;
static Batch *inflight;
static int ninflight, cap_inflight;
static Batch *spare;                  // completed batches whose command buffer and fence are reused
static int nspare, cap_spare;
static uint64_t next_seq, done_seq;   // batches handed out / completed (all batches up to done_seq)
static Dead *dead;
static int ndead, cap_dead;
static uint64_t tl_noted;             // newest timeline value vk_sync.c reported submitted

static void cmd_init(void *p) {
    (void)p;
    return;
}

static void grow(void **arr, int *cap, size_t elem) {
    *cap = *cap ? *cap * 2 : 16;
    void *n = realloc(*arr, (size_t)*cap * elem);
    if (!n) rt_fatal("vk: out of memory (upload bookkeeping)");
    *arr = n;
}

static void free_staging(VkCtx *c, Batch *b) {
    for (int i = 0; i < b->nstg; i++) vmaDestroyBuffer(c->vma, b->stg[i].buf, b->stg[i].alloc);
    b->nstg = 0;
}

// Batches complete in submission order (one queue): retire from the front while their fences are signalled.
static void retire(VkCtx *c, int wait_all) {
    int k = 0;
    for (; k < ninflight; k++) {
        Batch *b = &inflight[k];
        if (wait_all) vkWaitForFences(c->device, 1, &b->fence, VK_TRUE, UINT64_MAX);
        else if (vkGetFenceStatus(c->device, b->fence) != VK_SUCCESS) break;
        free_staging(c, b);
        done_seq = b->seq;
        if (nspare == cap_spare) grow((void **)&spare, &cap_spare, sizeof *spare);
        spare[nspare++] = *b;
    }
    memmove(inflight, inflight + k, (size_t)(ninflight - k) * sizeof *inflight);
    ninflight -= k;
}

static void collect_locked(VkCtx *c) {
    retire(c, 0);
    uint64_t tl = 0;
    if (c->timeline) vkGetSemaphoreCounterValue(c->device, c->timeline, &tl);
    int k = 0;
    for (int i = 0; i < ndead; i++) {
        Dead *d = &dead[i];
        if (d->seq > done_seq || d->tl > tl) { dead[k++] = *d; continue; }
        switch (d->kind) {
        case DEAD_IMAGE: vkDestroyImage(c->device, (VkImage)(uintptr_t)d->handle, NULL); break;
        case DEAD_IMAGE_VMA: vmaDestroyImage(c->vma, (VkImage)(uintptr_t)d->handle, d->alloc); break;
        case DEAD_VIEW: vkDestroyImageView(c->device, (VkImageView)(uintptr_t)d->handle, NULL); break;
        case DEAD_BUFFER_VMA: vmaDestroyBuffer(c->vma, (VkBuffer)(uintptr_t)d->handle, d->alloc); break;
        }
    }
    ndead = k;
}

VkCommandBuffer vk_upload_begin(void) {
    plat_once(&cmd_once, cmd_init, NULL);
    plat_rmutex_lock(&cmd_lock);
    VkCtx *c = vk_ctx();
    if (!c) rt_fatal("vk: upload before vk_init");
    if (open_active) return open_b.cb;
    if (!cmd_pool) {
        VkCommandPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                      .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                      .queueFamilyIndex = c->gfx_family};
        if (vkCreateCommandPool(c->device, &pi, NULL, &cmd_pool) != VK_SUCCESS) rt_fatal("vk: upload command pool");
    }
    retire(c, 0);
    memset(&open_b, 0, sizeof open_b);
    if (nspare) {
        Batch s = spare[--nspare];
        open_b.cb = s.cb, open_b.fence = s.fence, open_b.stg = s.stg, open_b.cap = s.cap;
        vkResetCommandBuffer(open_b.cb, 0);
        vkResetFences(c->device, 1, &open_b.fence);
    } else {
        VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cmd_pool,
                                          .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
        VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (vkAllocateCommandBuffers(c->device, &ai, &open_b.cb) != VK_SUCCESS ||
            vkCreateFence(c->device, &fi, NULL, &open_b.fence) != VK_SUCCESS)
            rt_fatal("vk: upload command buffer");
    }
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkBeginCommandBuffer(open_b.cb, &bi);
    open_b.seq = ++next_seq;
    vk_crumb(open_b.cb, VK_CRUMB_UPLOAD, open_b.seq);
    open_active = 1;
    return open_b.cb;
}

void vk_upload_end(void) { plat_rmutex_unlock(&cmd_lock); }

// Staging memory comes from a pool of its own that keeps STG_MIN_BLOCKS blocks from its first use (at boot). In the
// default pools VMA creates a block under the lock of its memory type (VmaBlockVector::Allocate), so a block made by
// the headroom thread (vk_headroom.c) or a burst of uploads held every staging allocation of the render thread: one
// took 47-50 ms, for a few bytes, in the first frame after a save load. Larger buffers than a block go to the default
// pool.
static VkDeviceSize stg_block;   // published with stg_pool_tried
#define STG_MIN_BLOCKS 2
static VmaPool stg_pool;
static int stg_pool_tried;

void *vk_staging(VkDeviceSize size, VkBuffer *buf, VmaAllocation *alloc) {
    VkCtx *c = vk_ctx();
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size ? size : 16,
                             .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    VmaAllocationCreateInfo aci = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST,
                                   .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT};
    if (!__atomic_load_n(&stg_pool_tried, __ATOMIC_ACQUIRE)) {
        plat_once(&cmd_once, cmd_init, NULL);
        plat_rmutex_lock(&cmd_lock);
        if (!stg_pool_tried) {
            uint32_t type;
            stg_block = cfg_low_memory() ? LOW_UPLOAD_BLOCK : 64ull << 20;
            VmaPoolCreateInfo pi = {.blockSize = stg_block, .minBlockCount = STG_MIN_BLOCKS};
            if (vmaFindMemoryTypeIndexForBufferInfo(c->vma, &bi, &aci, &type) == VK_SUCCESS) {
                pi.memoryTypeIndex = type;
                if (vmaCreatePool(c->vma, &pi, &stg_pool) != VK_SUCCESS) stg_pool = NULL;
            }
            rt_log("vk: staging pool %s (%d blocks of %llu MiB kept)", stg_pool ? "created" : "unavailable: default pool",
                   STG_MIN_BLOCKS, (unsigned long long)(stg_block >> 20));
            __atomic_store_n(&stg_pool_tried, 1, __ATOMIC_RELEASE);
        }
        plat_rmutex_unlock(&cmd_lock);
    }
    if (stg_pool && bi.size <= stg_block / 2) aci.pool = stg_pool;
    VmaAllocationInfo info;
    VkBuffer b;
    VmaAllocation a;
    VkResult r = vmaCreateBuffer(c->vma, &bi, &aci, &b, &a, &info);
    if (r != VK_SUCCESS) rt_fatal("vk: staging buffer of %llu bytes failed (%d)", (unsigned long long)size, (int)r);
    *buf = b;
    if (alloc) *alloc = a;   // the caller destroys it (vmaDestroyBuffer) after vk_upload_flush(1)
    else {
        if (open_b.nstg == open_b.cap) grow((void **)&open_b.stg, &open_b.cap, sizeof *open_b.stg);
        open_b.stg[open_b.nstg++] = (Staging){b, a};
    }
    return info.pMappedData;
}

// Small textures arrive in bursts. Pack their copies into the current upload batch so they
// share one VMA allocation, flush and retirement. vk_upload_begin clears the cursor on reuse.
// The upload lock covers reservation and recording. No slice is reused while the batch is live.
void *vk_staging_image(VkDeviceSize size, VkBuffer *buf, VkDeviceSize *offset) {
    const VkDeviceSize chunk = 64 * 1024;
    *offset = 0;
    if (!size || size > chunk / 2 || open_b.nstg < 2) return vk_staging(size, buf, NULL);
    if (!open_b.image_map || size > chunk - open_b.image_used) {
        open_b.image_map = vk_staging(chunk, &open_b.image_staging, NULL);
        open_b.image_used = 0;
    }
    *buf = open_b.image_staging;
    *offset = open_b.image_used;
    open_b.image_used += (size + 15) & ~(VkDeviceSize)15;
    return open_b.image_map + *offset;
}

uint64_t vk_upload_flush(int wait) {
    plat_once(&cmd_once, cmd_init, NULL);
    plat_rmutex_lock(&cmd_lock);
    VkCtx *c = vk_ctx();
    uint64_t seq = next_seq;
    if (c && open_active) {
        for (int i = 0; i < open_b.nstg; i++) vmaFlushAllocation(c->vma, open_b.stg[i].alloc, 0, VK_WHOLE_SIZE);
        vk_crumb(open_b.cb, VK_CRUMB_UPLOAD_END, open_b.seq);
        vkEndCommandBuffer(open_b.cb);
        VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &open_b.cb};
        vk_queue_lock();
        VkResult r = vkQueueSubmit(c->gfx_queue, 1, &si, open_b.fence);
        vk_queue_unlock();
        if (r != VK_SUCCESS) {
            vk_device_fault_report(r);
            rt_fatal("vk: upload submit failed (%d)", (int)r);
        }
        if (ninflight == cap_inflight) grow((void **)&inflight, &cap_inflight, sizeof *inflight);
        inflight[ninflight++] = open_b;
        open_active = 0;
    }
    if (c && wait) {
        while (ninflight && done_seq < seq) {
            vkWaitForFences(c->device, 1, &inflight[0].fence, VK_TRUE, UINT64_MAX);
            retire(c, 0);
        }
    }
    if (c) collect_locked(c);
    plat_rmutex_unlock(&cmd_lock);
    return seq;
}

static void defer(int kind, uint64_t handle, VmaAllocation alloc) {
    plat_once(&cmd_once, cmd_init, NULL);
    plat_rmutex_lock(&cmd_lock);
    if (ndead == cap_dead) grow((void **)&dead, &cap_dead, sizeof *dead);
    // The open batch may record into the object: it counts as the newest user.
    dead[ndead++] = (Dead){kind, handle, alloc, open_active ? open_b.seq : next_seq, tl_noted};
    plat_rmutex_unlock(&cmd_lock);
}

static int dead_pending(void) {
    plat_once(&cmd_once, cmd_init, NULL);
    plat_rmutex_lock(&cmd_lock);
    int n = ndead;
    plat_rmutex_unlock(&cmd_lock);
    return n;
}

void vk_defer_image(VkImage img, VmaAllocation alloc) {
    if (img) defer(alloc ? DEAD_IMAGE_VMA : DEAD_IMAGE, (uint64_t)(uintptr_t)img, alloc);
}
void vk_defer_view(VkImageView view) { if (view) defer(DEAD_VIEW, (uint64_t)(uintptr_t)view, NULL); }
void vk_defer_buffer(VkBuffer buf, VmaAllocation alloc) {
    if (buf) defer(DEAD_BUFFER_VMA, (uint64_t)(uintptr_t)buf, alloc);
}

void vk_mem_note_submit(uint64_t timeline_value) {
    plat_once(&cmd_once, cmd_init, NULL);
    plat_rmutex_lock(&cmd_lock);
    if (timeline_value > tl_noted) tl_noted = timeline_value;
    plat_rmutex_unlock(&cmd_lock);
}

void vk_mem_collect(void) {
    VkCtx *c = vk_ctx();
    if (!c) return;
    plat_once(&cmd_once, cmd_init, NULL);
    plat_rmutex_lock(&cmd_lock);
    collect_locked(c);
    plat_rmutex_unlock(&cmd_lock);
}

void vk_mem_stats(VkMemStats *s) {
    memset(s, 0, sizeof *s);
    plat_mutex_lock_shared(&pool_lock);
    for (int i = 0; i < pool_index.n; i++) {
        const PoolRec *r = pool_index.e[i].buf;
        if (r->kind == POOL_IMPORT) s->imported_pools++;
        else if (r->kind == POOL_PHYS) s->physical_pools++;
        else s->virtual_pools++;
    }
    plat_mutex_unlock_shared(&pool_lock);
    s->import_failures = (uint64_t)n_import_failures;
    s->upload_batches = next_seq;
}

void vk_mem_shutdown(void) {
    VkCtx *c = vk_ctx();
    if (!c) return;
    vk_upload_flush(1);
    vk_queue_lock();
    vkDeviceWaitIdle(c->device);
    vk_queue_unlock();
    vk_texture_shutdown();
    plat_rmutex_lock(&cmd_lock);
    retire(c, 1);
    uint64_t keep = tl_noted;
    tl_noted = 0;
    for (int i = 0; i < ndead; i++) dead[i].seq = 0, dead[i].tl = 0;   // the device is idle
    collect_locked(c);
    tl_noted = keep;
    for (int i = 0; i < nspare; i++) {
        vkDestroyFence(c->device, spare[i].fence, NULL);
        free(spare[i].stg);
    }
    nspare = 0;
    if (cmd_pool) vkDestroyCommandPool(c->device, cmd_pool, NULL);
    cmd_pool = VK_NULL_HANDLE;
    if (stg_pool) vmaDestroyPool(c->vma, stg_pool);   // after retire: no staging buffer is left in it
    stg_pool = NULL;
    stg_pool_tried = 0;
    plat_rmutex_unlock(&cmd_lock);
    plat_mutex_lock(&eager_lock);
    for (int i = 0; i < nesub; i++) eager_free_snap(esub_list[i]);
    free(esub_list);
    esub_list = NULL, nesub = cesub = 0;
    for (EagerSnap *sn = eager_q_head; sn;) {
        EagerSnap *nx = sn->next;
        eager_free_snap(sn);
        sn = nx;
    }
    eager_q_head = eager_q_tail = NULL, eager_cur_gen = 0;
    free(eager_cur_failed);
    eager_cur_failed = NULL, eager_cur_nfailed = 0;
    free(e_retry);
    e_retry = NULL, ne_retry = ce_retry = 0;
    __atomic_store_n(&eager_q_count, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&eager_q_work, 0, __ATOMIC_RELAXED);
    eager_next_id = 1;
    eager_capturing = 0;
    plat_mutex_unlock(&eager_lock);
    free(e_dirty);
    e_dirty = NULL, ce_dirty = 0;
    free(e_merge);
    e_merge = NULL, ce_merge = 0;
    free(e_bad);
    e_bad = NULL, ce_bad = 0;
    free(e_fail);
    e_fail = NULL, ce_fail = 0;
    for (int i = 0; i < nwbe; i++) free(wbe[i]->r), free(wbe[i]);
    free(wbe);
    wbe = NULL, nwbe = cwbe = 0;
    eager_on = 0, cow_on = 0;
    stg_max_chunks = 0;
    plat_mutex_lock(&stg_lock);
    CowStg *all_stg = stg_free;
    stg_free = NULL;
    stg_nfree = stg_minfree = 0;
    plat_mutex_unlock(&stg_lock);
    stg_free_chain(all_stg);
    stg_free_chain(stg_used);
    stg_free_chain(stg_cur);
    stg_used = stg_cur = NULL;
    plat_mutex_lock(&pool_lock);
    for (int i = 0; i < pool_index.n; i++) destroy_rec(c, pool_index.e[i].buf);
    pool_index.n = 0;
    nm = npend = nwbl = ncow_sp = 0;   // mirrors went with their pools
    plat_mutex_lock(&shadow_lock);
    for (int i = 0; i < nspend; i++) free(spend[i].base);
    nstouch = nspend = 0;   // shadows too
    s_live_n = s_live_bytes = 0;
    plat_mutex_unlock(&shadow_lock);
    for (int i = 0; i < nretiring; i++) destroy_rec(c, retiring[i]);   // finalized ones whose callback never ran
    nretiring = 0;
    __atomic_add_fetch(&pool_gen, 1, __ATOMIC_RELEASE);
    nphys = 0;
    plat_mutex_unlock(&pool_lock);
    plat_mutex_lock(&gen_lock);
    for (uint64_t i = 0; i < GEN_CHUNKS; i++) free(gen_chunk[i]), gen_chunk[i] = NULL;
    plat_mutex_unlock(&gen_lock);
}
