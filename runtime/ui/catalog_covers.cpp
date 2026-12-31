// The mod catalog's pictures (catalog_covers.h).
//
// Slots: each holds one picture at one kind's size, keyed by path and kind. The menu thread asks (catalog_picture), the
// picture thread does the slow part (read the file, check it against mod_catalog_media.h's limits, decode, box-filter
// down, upload through its own staging buffer, command buffer and fence, as ui/ui_pieces.cpp upload does), and the
// menu thread's frame (catalog_covers_frame) turns finished uploads into ImGui textures and lets unused slots go. A
// slot's texture is only freed after kGraceFrames frames without a draw, so no frame still in flight samples it.
#include "ui/catalog_covers.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "backends/imgui_impl_vulkan.h"
#include "imgui.h"
#include "ui/catalog_decode.h"
#include "ui/catalog_shrink.h"

extern "C" {
#include "mod_catalog_remote.h"
#include "platform/platform.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void vk_queue_lock(void);
void vk_queue_unlock(void);
}

namespace {

// kCovers + kGallery slots; the kinds' shown sizes (a card is 330 to 420 px wide at 1080 lines, the page's hero up to
// about 1100 at 1440 lines); frames before an unused texture may go (more than the renderer keeps in flight); frames
// before an unused cover goes (about 5 s at 60 fps: the window closed, the grid moved on).
enum { kCovers = 40, kGallery = 12, kSlots = kCovers + kGallery, kGraceFrames = 4, kCoverIdleFrames = 300 };
const uint32_t kMaxW[CAT_PIC_KINDS] = {640, 1280, 640}, kMaxH[CAT_PIC_KINDS] = {360, 720, 360};

enum State { FREE = 0, QUEUED, WORKING, UPLOADED, READY, FAILED };

struct Slot {
    char path[PLAT_PATH_MAX];
    int kind;            // CAT_PIC_*
    State state;
    int used;            // the menu frame that last asked for it
    char note[160];      // the loader's line about it ("" none)
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;
    VkDescriptorSet set;
    uint32_t w, h;
};
Slot g_slot[kSlots];
PlatMutex g_mu = PLAT_MUTEX_INIT;   // every slot's state, path, kind and note; the picture thread's wake-up
PlatCond g_cv = PLAT_COND_INIT;
PlatThread *g_thread;
volatile int g_stop;                // set under g_mu; a download in hand reads it between two reads
int g_frame;                        // menu frames (catalog_covers_frame)
int g_held;                         // slots not FREE (menu thread's count, for the early return)
uint64_t g_peak_bytes;              // the most texture bytes held at once: logged when it grows
VkPhysicalDevice g_phys;
VkDevice g_dev;
VkQueue g_q;
uint32_t g_family;
VkSampler g_smp;

int mem_type(uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(g_phys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return (int)i;
    return -1;
}

void gpu_down(Slot &s) {
    if (s.view) vkDestroyImageView(g_dev, s.view, NULL);
    if (s.img) vkDestroyImage(g_dev, s.img, NULL);
    if (s.mem) vkFreeMemory(g_dev, s.mem, NULL);
    s.view = VK_NULL_HANDLE, s.img = VK_NULL_HANDLE, s.mem = VK_NULL_HANDLE;
}

// Menu thread, g_mu held: the slot's texture and memory go, the slot is FREE.
void slot_free(Slot &s) {
    if (s.set) ImGui_ImplVulkan_RemoveTexture(s.set);
    s.set = VK_NULL_HANDLE;
    gpu_down(s);
    s.state = FREE, s.path[0] = 0, s.note[0] = 0, s.w = s.h = 0;
    g_held--;
}

// One picture into s: image, memory, staging copy, view (the ImGui texture is made on the menu thread, catalog_covers_frame).
// 1 when usable. The picture thread runs it: the queue is the game's, so the submit takes its lock and waits on its own
// fence, never for the queue to go idle.
int upload(Slot &s, const uint8_t *px, uint32_t w, uint32_t h) {
    VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent = {w, h, 1};
    ii.mipLevels = ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (vkCreateImage(g_dev, &ii, NULL, &s.img) != VK_SUCCESS) return 0;
    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(g_dev, s.img, &mr);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = mr.size;
    int mt = mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mt < 0) return 0;
    ai.memoryTypeIndex = (uint32_t)mt;
    if (vkAllocateMemory(g_dev, &ai, NULL, &s.mem) != VK_SUCCESS || vkBindImageMemory(g_dev, s.img, s.mem, 0) != VK_SUCCESS)
        return 0;
    const VkDeviceSize bytes = (VkDeviceSize)w * h * 4;
    int ok = 0;
    VkBuffer sb = VK_NULL_HANDLE;
    VkDeviceMemory sm = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    do {
        VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = bytes;
        bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        if (vkCreateBuffer(g_dev, &bi, NULL, &sb) != VK_SUCCESS) break;
        vkGetBufferMemoryRequirements(g_dev, sb, &mr);
        int st = mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = (uint32_t)st;
        if (st < 0 || vkAllocateMemory(g_dev, &ai, NULL, &sm) != VK_SUCCESS || vkBindBufferMemory(g_dev, sb, sm, 0) != VK_SUCCESS)
            break;
        void *map = NULL;
        if (vkMapMemory(g_dev, sm, 0, VK_WHOLE_SIZE, 0, &map) != VK_SUCCESS) break;
        memcpy(map, px, (size_t)bytes);
        vkUnmapMemory(g_dev, sm);
        VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex = g_family;
        pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        if (vkCreateCommandPool(g_dev, &pi, NULL, &pool) != VK_SUCCESS) break;
        VkCommandBufferAllocateInfo ci = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ci.commandPool = pool;
        ci.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ci.commandBufferCount = 1;
        VkCommandBuffer cb;
        if (vkAllocateCommandBuffers(g_dev, &ci, &cb) != VK_SUCCESS) break;
        VkCommandBufferBeginInfo cbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cb, &cbi);
        VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = s.img;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
        VkBufferImageCopy cp = {};
        cp.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        cp.imageExtent = {w, h, 1};
        vkCmdCopyBufferToImage(cb, sb, s.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
        vkEndCommandBuffer(cb);
        VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cb;
        VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (vkCreateFence(g_dev, &fi, NULL, &fence) != VK_SUCCESS) break;
        vk_queue_lock();
        VkResult sr = vkQueueSubmit(g_q, 1, &si, fence);
        vk_queue_unlock();
        if (sr == VK_SUCCESS) sr = vkWaitForFences(g_dev, 1, &fence, VK_TRUE, 5000000000ull);
        if (sr == VK_TIMEOUT) {   // the GPU may still get to it: left as it is, nothing it uses may go
            s = Slot{};
            return 0;
        }
        if (sr != VK_SUCCESS) break;
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = s.img;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = VK_FORMAT_R8G8B8A8_UNORM;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (vkCreateImageView(g_dev, &vi, NULL, &s.view) != VK_SUCCESS) break;
        s.w = w, s.h = h;
        ok = 1;
    } while (0);
    if (fence) vkDestroyFence(g_dev, fence, NULL);
    if (pool) vkDestroyCommandPool(g_dev, pool, NULL);
    if (sb) vkDestroyBuffer(g_dev, sb, NULL);
    if (sm) vkFreeMemory(g_dev, sm, NULL);
    if (!ok) gpu_down(s);
    return ok;
}

// Picture thread: one slot's picture from its file to an uploaded image. note gets the loader's line ("" none).
bool load(Slot &s, const char *path, int kind, char *note, size_t cap) {
    note[0] = 0;
    // a picture of the library (mod_catalog_remote.h): fetched into the cache the first time, read from there after
    char fetch[PLAT_PATH_MAX];
    ModLibPicture pic;
    if (cat_remote_split(path, fetch, sizeof fetch, &pic)) {
        const char *why = cat_remote_fetch(fetch, &pic, cat_media_max_bytes(kind), &g_stop);
        if (why) {
            snprintf(note, cap, "could not be fetched (%s): skipped", why);
            return false;
        }
        path = fetch;
    }
    const int64_t size = plat_file_size(path);
    if (size < 0) {
        snprintf(note, cap, "not found");
        return false;
    }
    char why[160];
    if ((uint64_t)size > cat_media_max_bytes(kind)) {   // before reading it
        cat_media_judge(kind, (uint64_t)size, 0, 0, note, cap);
        return false;
    }
    uint64_t n = 0;
    uint8_t *file = (uint8_t *)plat_file_read(path, &n);
    int iw = 0, ih = 0;
    if (!file || !cat_picture_size(file, (size_t)n, &iw, &ih)) iw = ih = 0;
    const int verdict = cat_media_judge(kind, n, iw, ih, why, sizeof why);
    if (verdict != CAT_MEDIA_OK) snprintf(note, cap, "%s", why);
    uint8_t *px = verdict != CAT_MEDIA_SKIP ? cat_picture_decode(file, (size_t)n, &iw, &ih) : NULL;
    free(file);
    if (!px) {
        if (!note[0]) snprintf(note, cap, "not a PNG or JPEG the catalog can read: skipped");
        return false;
    }
    uint32_t w = (uint32_t)iw, h = (uint32_t)ih;
    cat_shrink(px, &w, &h, kMaxW[kind], kMaxH[kind]);
    const bool ok = upload(s, px, w, h);
    stbi_image_free(px);
    if (!ok) snprintf(note, cap, "could not be uploaded: skipped");
    return ok;
}

// The picture thread: the newest request first (the cards on screen now), one at a time, at a low priority.
void picture_thread(void *) {
    plat_thread_priority(PLAT_PRIO_BELOW_NORMAL);
    plat_mutex_lock(&g_mu);
    for (;;) {
        Slot *s = NULL;
        for (Slot &x : g_slot)
            if (x.state == QUEUED && (!s || x.used > s->used)) s = &x;
        if (g_stop) break;
        if (!s) {
            plat_cond_wait(&g_cv, &g_mu);
            continue;
        }
        s->state = WORKING;
        char path[PLAT_PATH_MAX], note[160];
        snprintf(path, sizeof path, "%s", s->path);
        const int kind = s->kind;
        plat_mutex_unlock(&g_mu);
        Slot got = {};
        const bool ok = load(got, path, kind, note, sizeof note);
        plat_mutex_lock(&g_mu);
        s->img = got.img, s->mem = got.mem, s->view = got.view, s->w = got.w, s->h = got.h;
        snprintf(s->note, sizeof s->note, "%s", note);
        s->state = ok ? UPLOADED : FAILED;
        if (note[0]) {   // a fetched picture's line names its URL, not the cache file
            const char *bar = strrchr(path, '|');
            rt_log("catalog: %s %s: %s", kind == CAT_PIC_GALLERY ? "picture" : "cover", bar ? bar + 1 : path, note);
        }
    }
    plat_mutex_unlock(&g_mu);
}

}   // namespace

int catalog_covers_pool_need(void) { return kSlots; }

void catalog_covers_up(VkPhysicalDevice phys, VkDevice dev, VkQueue q, uint32_t queue_family) {
    g_phys = phys, g_dev = dev, g_q = q, g_family = queue_family;
    if (!g_smp) {   // linear, clamped, one level (as the UI pieces' sampler)
        VkSamplerCreateInfo smi = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        smi.magFilter = smi.minFilter = VK_FILTER_LINEAR;
        smi.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        smi.addressModeU = smi.addressModeV = smi.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        smi.maxLod = 0.0f;
        if (vkCreateSampler(dev, &smi, NULL, &g_smp) != VK_SUCCESS) g_smp = VK_NULL_HANDLE;
    }
}

// The picture thread, from the first picture asked for. False when there is none.
static bool thread_up(void) {
    static bool said;
    if (g_thread) return true;
    g_stop = 0;
    g_thread = plat_thread_new_ex(picture_thread, NULL, "catalog-pictures", 0);
    if (!g_thread && !said) said = true, rt_log("catalog: the picture thread did not start; cards keep their patterns");
    return g_thread != NULL;
}

void catalog_covers_down(VkDevice dev) {
    (void)dev;
    if (g_thread) {
        plat_mutex_lock(&g_mu);
        g_stop = 1;
        plat_cond_broadcast(&g_cv);
        plat_mutex_unlock(&g_mu);
        plat_thread_join(g_thread);   // a file in hand finishes first, well under a second; a download ends at its next read, or when its server gives no answer in time
        g_thread = NULL;
    }
    plat_mutex_lock(&g_mu);
    for (Slot &s : g_slot)
        if (s.state != FREE) slot_free(s);
    plat_mutex_unlock(&g_mu);
    g_held = 0;
    if (g_smp) vkDestroySampler(g_dev, g_smp, NULL);
    g_smp = VK_NULL_HANDLE;
    g_dev = VK_NULL_HANDLE;
}

void catalog_covers_frame(void) {
    g_frame++;
    if (!g_held || !g_dev) return;
    int textures = 0;
    uint64_t bytes = 0;
    plat_mutex_lock(&g_mu);
    for (Slot &s : g_slot) {
        const int idle = g_frame - s.used;
        switch (s.state) {
        case UPLOADED:   // finished on the picture thread: ImGui's texture is made here, on its own thread
            if ((s.set = g_smp ? ImGui_ImplVulkan_AddTexture(g_smp, s.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) : VK_NULL_HANDLE))
                s.state = READY;
            else {
                gpu_down(s);
                s.state = FAILED;
                snprintf(s.note, sizeof s.note, "no room for its texture: skipped");
            }
            break;
        case QUEUED:   // asked for, then scrolled away or the page closed before the thread got to it
            if (idle > kGraceFrames) slot_free(s);
            break;
        case READY:
        case FAILED:
            if (idle > (s.kind == CAT_PIC_GALLERY ? kGraceFrames : kCoverIdleFrames)) slot_free(s);
            break;
        default: break;
        }
        if (s.state == READY) textures++, bytes += (uint64_t)s.w * s.h * 4;
    }
    plat_mutex_unlock(&g_mu);
    if (bytes > g_peak_bytes) {
        g_peak_bytes = bytes;
        if (textures % 8 == 0 || textures >= kSlots - 2)   // a line now and then, not one a picture
            rt_log("catalog: pictures held: %d, %.1f MB of texture (the most so far)", textures, (double)bytes / (1 << 20));
    }
}

// g_mu held: the slot for path at kind, or a new QUEUED one (a FREE slot of the kind's share, else the one of that
// kind unused longest, if it has been unused past the grace frames), or NULL when there is no room this frame.
static Slot *find_or_ask(const char *path, int kind) {
    Slot *free_one = NULL, *oldest = NULL;
    const int first = kind == CAT_PIC_GALLERY ? kCovers : 0, last = kind == CAT_PIC_GALLERY ? kSlots : kCovers;   // a collection's cover is a card's
    for (int i = first; i < last; i++) {
        Slot &s = g_slot[i];
        if (s.state == FREE) {
            if (!free_one) free_one = &s;
            continue;
        }
        if (s.kind == kind && !strcmp(s.path, path)) return &s;
        if ((s.state == READY || s.state == FAILED || s.state == QUEUED) && g_frame - s.used > kGraceFrames &&
            (!oldest || s.used < oldest->used))
            oldest = &s;
    }
    Slot *s = free_one;
    if (!s && oldest) slot_free(*oldest), s = oldest;
    if (!s) return NULL;
    snprintf(s->path, sizeof s->path, "%s", path);
    s->kind = kind, s->state = QUEUED, s->note[0] = 0, s->used = g_frame;
    g_held++;
    plat_cond_signal(&g_cv);
    return s;
}

CatCover catalog_picture(const char *path, int kind) {
    CatCover c = {0, ImVec2(0, 0), ImVec2(1, 1), true};
    if (!path || !*path || !g_dev || !g_smp || kind < 0 || kind >= CAT_PIC_KINDS || !thread_up()) return c;
    plat_mutex_lock(&g_mu);
    Slot *s = find_or_ask(path, kind);
    uint32_t w = 0, h = 0;
    c.settled = s && (s->state == READY || s->state == FAILED);
    if (s) {
        s->used = g_frame;
        if (s->state == READY) c.tex = (ImTextureID)s->set, w = s->w, h = s->h;
    }
    plat_mutex_unlock(&g_mu);
    if (!c.tex) return c;
    const float aspect = (float)w / (float)h, want = 16.0f / 9.0f;
    if (aspect > want) {   // wider: cut the sides
        const float k = want / aspect;
        c.uv0.x = (1 - k) * 0.5f, c.uv1.x = 1 - c.uv0.x;
    } else if (aspect < want) {   // taller: cut top and bottom
        const float k = aspect / want;
        c.uv0.y = (1 - k) * 0.5f, c.uv1.y = 1 - c.uv0.y;
    }
    return c;
}

void catalog_picture_ahead(const char *path, int kind) {
    if (!path || !*path || !g_dev || !thread_up() || kind < 0 || kind >= CAT_PIC_KINDS) return;
    plat_mutex_lock(&g_mu);
    if (Slot *s = find_or_ask(path, kind)) s->used = g_frame;
    plat_mutex_unlock(&g_mu);
}

const char *catalog_picture_note(const char *path) {
    static char out[160];
    out[0] = 0;
    if (!path || !*path) return out;
    plat_mutex_lock(&g_mu);
    for (const Slot &s : g_slot)
        if (s.state != FREE && s.note[0] && !strcmp(s.path, path)) {
            snprintf(out, sizeof out, "%s", s.note);
            break;
        }
    plat_mutex_unlock(&g_mu);
    return out;
}
