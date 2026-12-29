// UI pieces for our overlays, drawn the way the game draws its UI pieces (ui_pieces.h).
//
// Pictures are our own PNGs: built into the exe (ui_pieces_builtin.inc), read from a pieces folder, or a mod's own from its
// folder. They are decoded here and uploaded as RGBA8 textures; only the full-size level exists, as the game's UI sampler never reads smaller
// ones (a frame dump of the main menu: linear filter, no mip levels, clamped edges).
//
// Additive pieces need their own pipeline (ImGui's blends by alpha only): the same shaders and layout as ImGui's, with
// the game's blend state for blend_type 1 (color: source alpha, one; alpha: one, one), bound through a draw callback
// around each additive draw. It is made the first time it is used, from the pipeline layout ImGui hands callbacks.
#include "ui/ui_pieces.h"
#include <chrono>
#include <utility>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "backends/imgui_impl_vulkan.h"
extern "C" {
#include "mod_zip.h"
#include "platform/platform.h"
const char *romfs_mods_dir(void);   // romfs_mods.h
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void vk_queue_lock(void);
void vk_queue_unlock(void);
}
#include "ui/imgui_vk_shaders.inc"

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

enum { MAXPICS = 16 };

struct Tex {
    VkImage img;
    VkImageView view;
    VkDescriptorSet set;
    uint32_t w, h;
};
struct Pic {
    char name[136];   // a mod's piece: "<mod>/<name>"
    uint8_t *(*make)(uint32_t *w, uint32_t *h);   // ui_pic_made
    bool wanted;      // of a made one: it is made at the next ui_pieces_up
    int n;            // textures loaded (0 until ui_pieces_up)
    bool tried;
    Tex t[3];
};
static Pic pics[MAXPICS];
static int npics;
static VkSampler g_smp;
static VkDeviceMemory g_mem[8];   // one device block per ui_pieces_up call
static int g_nmem;
static VkFormat g_fmt;
static VkDevice g_dev;
static VkPipeline g_add;          // the additive pipeline (lazy, ui_add_on)
static VkPipelineLayout g_add_layout;

int ui_pic_png(const char *name) {
    for (int i = 0; i < npics; i++)
        if (!strcmp(pics[i].name, name)) return i;
    if (npics == MAXPICS || strlen(name) >= sizeof pics[0].name) return -1;
    Pic &P = pics[npics];
    memset(&P, 0, sizeof P);
    snprintf(P.name, sizeof P.name, "%s", name);
    return npics++;
}
static bool plain_name(const char *s, const char *chars, size_t most) { return s && *s && *s != '.' && strlen(s) <= most && !s[strspn(s, chars)]; }
int ui_pic_mod(const char *mod, const char *name) {
    if (!plain_name(mod, "abcdefghijklmnopqrstuvwxyz0123456789._-", 64) ||   // an id has at most 64 (mod_library.c, valid_id)
        !plain_name(name, "abcdefghijklmnopqrstuvwxyz0123456789_-", 63))
        return -1;
    char full[sizeof pics[0].name];
    snprintf(full, sizeof full, "%s/%s", mod, name);
    return ui_pic_png(full);
}
int ui_pic_made(const char *name, uint8_t *(*make)(uint32_t *w, uint32_t *h)) {
    const int i = ui_pic_png(name);
    if (i >= 0) pics[i].make = make;
    return i;
}
void ui_pic_want(int pic) { if (pic >= 0) pics[pic].wanted = true; }
int ui_pieces_pool_need(void) { return npics * 3; }

// From the environment only: a tool for painting pieces, which players have no use for.
const char *ui_pieces_dir(void) {
    const char *d = getenv("XCX_UI_PIECES");
    return d && *d ? d : NULL;
}

// ---- decoding into linear texels -------------------------------------------------------------------------------

// One texture waiting for the upload: linear texels (RGBA8 rows).
struct Pending {
    int pic, piece;
    uint32_t w, h;
    uint8_t *data;
    size_t size;
};

static uint8_t *read_file(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *d = NULL;
    long len = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (len > 0 && len < (64 << 20) && fseek(f, 0, SEEK_SET) == 0 && (d = (uint8_t *)malloc((size_t)len)) &&
        fread(d, 1, (size_t)len, f) != (size_t)len) {
        free(d);
        d = NULL;
    }
    fclose(f);
    *n = d ? (size_t)len : 0;
    return d;
}

// Our pieces built into the exe (tools/ui_paint/paint.py writes the list for the pieces marked ship = true): used when
// the pieces folder has no file of that name, so a folder next to xcx.exe can override them.
#include "ui/ui_pieces_builtin.inc"

static const uint8_t *builtin_png(const char *file, size_t *n) {
    for (const auto &b : kBuiltinPieces)
        if (b.size && !strcmp(b.file, file)) {
            *n = b.size;
            return b.data;
        }
    return NULL;
}

// A PNG (8 bits a channel: gray, gray + alpha, RGB or RGBA; not interlaced) in memory as RGBA texels.
static uint8_t *png_rgba_mem(const uint8_t *f, size_t n, uint32_t *pw, uint32_t *ph) {
    uint8_t *out = NULL, *z = NULL, *raw = NULL;
    size_t zn = 0, zcap = 0;
    uint32_t w = 0, h = 0;
    int ct = -1, ok = n > 33 && !memcmp(f, "\x89PNG\r\n\x1a\n", 8);
    for (size_t o = 8; ok && o + 12 <= n;) {
        uint32_t len = be32(f + o);
        const uint8_t *type = f + o + 4, *body = f + o + 8;
        if (len > n - o - 12) { ok = 0; break; }
        if (!memcmp(type, "IHDR", 4) && len >= 13) {
            w = be32(body), h = be32(body + 4), ct = body[9];
            ok = body[8] == 8 && body[12] == 0 && (ct == 0 || ct == 2 || ct == 4 || ct == 6) && w && h && w <= 4096 &&
                 h <= 4096;
        } else if (!memcmp(type, "IDAT", 4)) {
            if (zn + len > zcap) {
                zcap = (zn + len) * 2;
                uint8_t *g = (uint8_t *)realloc(z, zcap);
                if (!g) { ok = 0; break; }
                z = g;
            }
            memcpy(z + zn, body, len);
            zn += len;
        } else if (!memcmp(type, "IEND", 4)) break;
        o += 12 + len;
    }
    ok = ok && w && h;   // a header was there
    const int bpp = ct == 0 ? 1 : ct == 4 ? 2 : ct == 2 ? 3 : 4;
    const size_t stride = (size_t)w * bpp, want = (stride + 1) * h;
    if (ok && zn > 6 && (raw = (uint8_t *)malloc(want)) && (out = (uint8_t *)malloc((size_t)w * h * 4)) &&
        mod_inflate(z + 2, zn - 6, raw, want)) {
        for (uint32_t y = 0; y < h; y++) {   // undo the row filters in place
            uint8_t *r = raw + y * (stride + 1) + 1, *p = y ? r - (stride + 1) : NULL;
            int ft = r[-1];
            for (size_t x = 0; x < stride; x++) {
                int a = x >= (size_t)bpp ? r[x - bpp] : 0, b = p ? p[x] : 0, c = p && x >= (size_t)bpp ? p[x - bpp] : 0;
                int v = r[x];
                if (ft == 1) v += a;
                else if (ft == 2) v += b;
                else if (ft == 3) v += (a + b) / 2;
                else if (ft == 4) {
                    int pa = abs(b - c), pb = abs(a - c), pc = abs(a + b - 2 * c);
                    v += pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
                } else if (ft != 0) ok = 0;
                r[x] = (uint8_t)v;
            }
            for (uint32_t x = 0; x < w; x++) {
                const uint8_t *s = r + (size_t)x * bpp;
                uint8_t *d = out + ((size_t)y * w + x) * 4;
                d[0] = s[0], d[1] = bpp >= 3 ? s[1] : s[0], d[2] = bpp >= 3 ? s[2] : s[0];
                d[3] = bpp == 4 ? s[3] : bpp == 2 ? s[1] : 255;
            }
        }
    } else ok = 0;
    free(z);
    free(raw);
    if (!ok) {
        free(out);
        return NULL;
    }
    *pw = w, *ph = h;
    return out;
}

// A piece's PNG from the pieces folder, else built in (by file name).
static uint8_t *png_rgba(const char *dir, const char *file, bool mod, uint32_t *pw, uint32_t *ph) {
    char path[2 * PLAT_PATH_MAX];
    size_t n = 0;
    uint8_t *f = NULL;
    if (dir && snprintf(path, sizeof path, "%s/%s", dir, file) < (int)sizeof path) f = read_file(path, &n);
    if (f) {
        uint8_t *out = png_rgba_mem(f, n, pw, ph);
        free(f);
        if (out || mod) return out;
        rt_log("ui pieces: %s is not a PNG this reads; the built-in one instead", path);
    }
    const uint8_t *b = mod ? NULL : builtin_png(file, &n);
    return b ? png_rgba_mem(b, n, pw, ph) : NULL;
}

static int load_png(int pi, Pending *out) {
    static const char *const kSuffix[3] = {"_l", "_r", "_m"};   // left end, right end, middle (the game's order)
    char file[160], art[PLAT_PATH_MAX + 80];
    const char *dir = ui_pieces_dir(), *name = pics[pi].name, *cut = strchr(name, '/');
    if (cut) {   // mods/<mod>/art/<name>
        const char *root = romfs_mods_dir();
        if (!root) return 0;
        snprintf(art, sizeof art, "%s/%.*s/art", root, (int)(cut - name), name);
        dir = art, name = cut + 1;
    }
    snprintf(file, sizeof file, "%s.png", name);
    int got = 0, want = 1;
    if ((out[0].data = png_rgba(dir, file, cut != NULL, &out[0].w, &out[0].h))) got = 1;
    else {
        want = 3;   // an end alone is not a picture
        for (int i = 0; i < 3; i++) {
            snprintf(file, sizeof file, "%s%s.png", name, kSuffix[i]);
            if (!(out[i].data = png_rgba(dir, file, cut != NULL, &out[i].w, &out[i].h))) break;
            got++;
        }
    }
    if (got != want) {
        rt_log("ui pieces: %s(.png | _l/_r/_m.png) not readable", pics[pi].name);
        for (int i = 0; i < got; i++) free(out[i].data);
        return 0;
    }
    for (int i = 0; i < got; i++) {
        out[i].pic = pi, out[i].piece = i;
        out[i].size = (size_t)out[i].w * out[i].h * 4;
    }
    return got;
}

static int load_made(int pi, Pending *out) {
    if (!(out->data = pics[pi].make(&out->w, &out->h))) return 0;
    out->pic = pi, out->piece = 0, out->size = (size_t)out->w * out->h * 4;
    return 1;
}

// ---- Vulkan ------------------------------------------------------------------------------------------------------

static int mem_type(VkPhysicalDevice phys, uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return (int)i;
    return -1;
}

static void tex_down(VkDevice dev, Tex &T) {
    if (T.set) ImGui_ImplVulkan_RemoveTexture(T.set);
    if (T.view) vkDestroyImageView(dev, T.view, NULL);
    if (T.img) vkDestroyImage(dev, T.img, NULL);
    memset(&T, 0, sizeof T);
}

// Every pending texture into one device block through one staging buffer, one command buffer and one wait.
static int upload(VkPhysicalDevice phys, VkDevice dev, VkQueue q, uint32_t family, Pending *pd, int np) {
    if (!np || g_nmem == (int)(sizeof g_mem / sizeof *g_mem)) return 0;
    VkMemoryRequirements mr;
    VkDeviceSize at = 0, soff[MAXPICS * 3], ioff[MAXPICS * 3], stotal = 0;
    uint32_t bits = ~0u;
    for (int i = 0; i < np; i++) {
        Tex &T = pics[pd[i].pic].t[pd[i].piece];
        VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.format = VK_FORMAT_R8G8B8A8_UNORM;
        ii.extent = {pd[i].w, pd[i].h, 1};
        ii.mipLevels = 1;
        ii.arrayLayers = 1;
        ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (vkCreateImage(dev, &ii, NULL, &T.img) != VK_SUCCESS) return 0;
        T.w = pd[i].w, T.h = pd[i].h;
        vkGetImageMemoryRequirements(dev, T.img, &mr);
        at = (at + mr.alignment - 1) / mr.alignment * mr.alignment;
        ioff[i] = at;
        at += mr.size;
        bits &= mr.memoryTypeBits;
        soff[i] = stotal;
        stotal += (pd[i].size + 15) & ~(VkDeviceSize)15;
    }
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = at;
    int mt = mem_type(phys, bits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mt < 0) return 0;
    ai.memoryTypeIndex = (uint32_t)mt;
    VkDeviceMemory mem;
    if (vkAllocateMemory(dev, &ai, NULL, &mem) != VK_SUCCESS) return 0;
    g_mem[g_nmem++] = mem;
    for (int i = 0; i < np; i++)
        if (vkBindImageMemory(dev, pics[pd[i].pic].t[pd[i].piece].img, mem, ioff[i]) != VK_SUCCESS) return 0;

    int ok = 0;
    VkBuffer sb = VK_NULL_HANDLE;
    VkDeviceMemory sm = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    do {
        VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = stotal;
        bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        if (vkCreateBuffer(dev, &bi, NULL, &sb) != VK_SUCCESS) break;
        vkGetBufferMemoryRequirements(dev, sb, &mr);
        int st = mem_type(phys, mr.memoryTypeBits,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = (uint32_t)st;
        if (st < 0 || vkAllocateMemory(dev, &ai, NULL, &sm) != VK_SUCCESS || vkBindBufferMemory(dev, sb, sm,
                0) != VK_SUCCESS)
            break;
        uint8_t *map = NULL;
        if (vkMapMemory(dev, sm, 0, VK_WHOLE_SIZE, 0, (void **)&map) != VK_SUCCESS) break;
        for (int i = 0; i < np; i++) memcpy(map + soff[i], pd[i].data, pd[i].size);
        vkUnmapMemory(dev, sm);

        VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex = family;
        pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        if (vkCreateCommandPool(dev, &pi, NULL, &pool) != VK_SUCCESS) break;
        VkCommandBufferAllocateInfo ci = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ci.commandPool = pool;
        ci.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ci.commandBufferCount = 1;
        VkCommandBuffer cb;
        if (vkAllocateCommandBuffers(dev, &ci, &cb) != VK_SUCCESS) break;
        VkCommandBufferBeginInfo cbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cb, &cbi);
        static VkImageMemoryBarrier b[MAXPICS * 3];
        for (int i = 0; i < np; i++) {
            b[i] = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            b[i].srcQueueFamilyIndex = b[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b[i].image = pics[pd[i].pic].t[pd[i].piece].img;
            b[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            b[i].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            b[i].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            b[i].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        }
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL,
                             (uint32_t)np, b);
        for (int i = 0; i < np; i++) {
            VkBufferImageCopy cp = {};
            cp.bufferOffset = soff[i];
            cp.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            cp.imageExtent = {pd[i].w, pd[i].h, 1};
            vkCmdCopyBufferToImage(cb, sb, b[i].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
            b[i].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            b[i].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            b[i].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            b[i].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        }
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0,
                NULL,
                             (uint32_t)np, b);
        vkEndCommandBuffer(cb);
        VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cb;
        // a fence of our own: the queue is the game's too, and waiting for it to go idle waits for the game's frames
        VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (vkCreateFence(dev, &fi, NULL, &fence) != VK_SUCCESS) break;
        vk_queue_lock();
        VkResult sr = vkQueueSubmit(q, 1, &si, fence);
        vk_queue_unlock();
        if (sr == VK_SUCCESS) sr = vkWaitForFences(dev, 1, &fence, VK_TRUE, 5000000000ull);
        if (sr != VK_SUCCESS) break;
        ok = 1;
        for (int i = 0; i < np && ok; i++) {
            Tex &T = pics[pd[i].pic].t[pd[i].piece];
            VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            vi.image = T.img;
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = VK_FORMAT_R8G8B8A8_UNORM;
            vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            if (vkCreateImageView(dev, &vi, NULL, &T.view) != VK_SUCCESS) ok = 0;
            else if (!(T.set = ImGui_ImplVulkan_AddTexture(g_smp, T.view,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL))) ok = 0;
        }
    } while (0);
    if (fence) vkDestroyFence(dev, fence, NULL);
    if (pool) vkDestroyCommandPool(dev, pool, NULL);
    if (sb) vkDestroyBuffer(dev, sb, NULL);
    if (sm) vkFreeMemory(dev, sm, NULL);
    return ok;
}

int ui_pieces_up(VkPhysicalDevice phys, VkDevice dev, VkQueue q, uint32_t queue_family, VkFormat target_format) {
    const auto t0 = std::chrono::steady_clock::now();
    g_dev = dev, g_fmt = target_format;
    if (!g_smp) {   // the game's UI sampler: linear, the full-size level only, clamped
        VkSamplerCreateInfo smi = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        smi.magFilter = smi.minFilter = VK_FILTER_LINEAR;
        smi.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        smi.addressModeU = smi.addressModeV = smi.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        smi.maxLod = 0.0f;
        if (vkCreateSampler(dev, &smi, NULL, &g_smp) != VK_SUCCESS) return 0;
    }
    static Pending pd[MAXPICS * 3];
    int np = 0, files = 0;
    for (int i = 0; i < npics; i++) {
        if (pics[i].tried || (pics[i].make && !pics[i].wanted)) continue;
        pics[i].tried = true;
        int got = pics[i].make ? load_made(i, pd + np) : load_png(i, pd + np);
        np += got, files += got > 0;
    }
    const double t_read = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    int ok = upload(phys, dev, q, queue_family, pd, np);
    for (int i = 0; i < np; i++) {
        if (ok) pics[pd[i].pic].n = pd[i].piece + 1 > pics[pd[i].pic].n ? pd[i].piece + 1 : pics[pd[i].pic].n;
        free(pd[i].data);
    }
    if (!ok)
        for (int i = 0; i < np; i++) tex_down(dev, pics[pd[i].pic].t[pd[i].piece]);
    int usable = 0;
    for (int i = 0; i < npics; i++) usable += pics[i].n > 0;
    rt_log("ui pieces: %d of %d pictures, %d textures (%d files read in %.1f ms), %s in %.1f ms", usable, npics, np,
            files,
           t_read, ok ? "uploaded" : "upload FAILED",
           std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    return usable;
}

void ui_pieces_down(VkDevice dev) {
    for (int i = 0; i < npics; i++)
        for (Tex &T : pics[i].t) tex_down(dev, T);
    npics = 0;
    for (int i = 0; i < g_nmem; i++) vkFreeMemory(dev, g_mem[i], NULL);
    g_nmem = 0;
    if (g_add) vkDestroyPipeline(dev, g_add, NULL);
    g_add = VK_NULL_HANDLE, g_add_layout = VK_NULL_HANDLE;
    if (g_smp) vkDestroySampler(dev, g_smp, NULL);
    g_smp = VK_NULL_HANDLE;
}

const char *ui_pic_name(int pic) { return pic >= 0 && pic < npics ? pics[pic].name : ""; }
int ui_pic_pieces(int pic) { return pic >= 0 && pic < npics ? pics[pic].n : 0; }
int ui_pic_size(int pic, int piece, int *w, int *h) {
    if (piece < 0 || piece >= ui_pic_pieces(pic)) return 0;
    *w = (int)pics[pic].t[piece].w, *h = (int)pics[pic].t[piece].h;
    return 1;
}

// ---- drawing -----------------------------------------------------------------------------------------------------

// ImGui's pipeline with the game's additive blend state, for the layout ImGui uses (from the callback's render state).
static VkPipeline add_pipeline(VkPipelineLayout layout) {
    if (g_add && g_add_layout == layout) return g_add;
    if (g_add) vkDestroyPipeline(g_dev, g_add, NULL), g_add = VK_NULL_HANDLE;
    VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE;
    VkShaderModuleCreateInfo si = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    si.codeSize = sizeof kImguiVertSpv, si.pCode = kImguiVertSpv;
    vkCreateShaderModule(g_dev, &si, NULL, &vs);
    si.codeSize = sizeof kImguiFragSpv, si.pCode = kImguiFragSpv;
    vkCreateShaderModule(g_dev, &si, NULL, &fs);
    VkPipelineShaderStageCreateInfo stage[2] = {};
    stage[0].sType = stage[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stage[0].stage = VK_SHADER_STAGE_VERTEX_BIT, stage[0].module = vs, stage[0].pName = "main";
    stage[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT, stage[1].module = fs, stage[1].pName = "main";
    VkVertexInputBindingDescription bd = {0, sizeof(ImDrawVert), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription ad[3] = {{0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(ImDrawVert, pos)},
                                               {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(ImDrawVert, uv)},
                                               {2, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(ImDrawVert, col)}};
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = 1, vi.pVertexBindingDescriptions = &bd;
    vi.vertexAttributeDescriptionCount = 3, vi.pVertexAttributeDescriptions = ad;
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL, rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState ca = {};
    ca.blendEnable = VK_TRUE;   // the game's blend_type 1 (NVN: color source alpha / one, alpha one / one)
    ca.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA, ca.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
    ca.colorBlendOp = VK_BLEND_OP_ADD;
    ca.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE, ca.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    ca.alphaBlendOp = VK_BLEND_OP_ADD;
    ca.colorWriteMask = 0xf;
    VkPipelineDepthStencilStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1, cb.pAttachments = &ca;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = 2, dy.pDynamicStates = dyn;
    VkPipelineRenderingCreateInfo ri = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = 1, ri.pColorAttachmentFormats = &g_fmt;
    VkGraphicsPipelineCreateInfo pi = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pi.pNext = &ri;
    pi.stageCount = 2, pi.pStages = stage;
    pi.pVertexInputState = &vi, pi.pInputAssemblyState = &ia, pi.pViewportState = &vp, pi.pRasterizationState = &rs;
    pi.pMultisampleState = &ms, pi.pDepthStencilState = &ds, pi.pColorBlendState = &cb, pi.pDynamicState = &dy;
    pi.layout = layout;
    if (vs && fs && vkCreateGraphicsPipelines(g_dev, VK_NULL_HANDLE, 1, &pi, NULL,
            &g_add) == VK_SUCCESS) g_add_layout = layout;
    else {
        g_add = VK_NULL_HANDLE;
        rt_log("ui pieces: the additive pipeline could not be made; additive pieces draw by alpha");
    }
    if (vs) vkDestroyShaderModule(g_dev, vs, NULL);
    if (fs) vkDestroyShaderModule(g_dev, fs, NULL);
    return g_add;
}

static void cb_add_on(const ImDrawList *, const ImDrawCmd *) {
    const auto *rs = (const ImGui_ImplVulkan_RenderState *)ImGui::GetPlatformIO().Renderer_RenderState;
    if (!rs) return;
    // ImGui's own state stays bound (vertex buffers, push constants, viewport): the layouts match, so only the
    // pipeline changes; ImDrawCallback_ResetRenderState after the draw puts ImGui's pipeline back
    if (VkPipeline p = add_pipeline(rs->PipelineLayout)) vkCmdBindPipeline(rs->CommandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS, p);
}

int ui_pic_piece(ImDrawList *dl, int pic, int piece, ImVec2 p0, ImVec2 p1, ImU32 col, int blend, ImVec2 uv0,
        ImVec2 uv1) {
    if (piece < 0 || piece >= ui_pic_pieces(pic)) return 0;
    if (p1.x < p0.x) std::swap(p0.x, p1.x), std::swap(uv0.x, uv1.x);
    if (p1.y < p0.y) std::swap(p0.y, p1.y), std::swap(uv0.y, uv1.y);
    if (!(col >> IM_COL32_A_SHIFT)) return 1;   // the game skips pieces with no alpha
    if (blend == UI_BLEND_ADD) dl->AddCallback(cb_add_on, nullptr);
    dl->AddImage((ImTextureID)pics[pic].t[piece].set, p0, p1, uv0, uv1, col);
    if (blend == UI_BLEND_ADD) dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
    return 1;
}
