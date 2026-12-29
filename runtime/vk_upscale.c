// Temporal upscaling: the shared layer under every temporal upscaler (upscaler = dlss: vk_dlss.c; upscaler = fsr4 and
// fsr3: vk_ffx.c). Ported from TotK Recomp's runtime/vk_dlaa.c, which this fork shares its Vulkan back end with; the
// frame analysis below is XCX's own.
//
// This file finds the scene in XCX's frame, jitters its draws, builds the camera and per-object motion vectors and the
// bias mask, keeps the work images per scene and output size, and puts the upscaler's picture in place of the game's
// FXAA. A backend (VkUpscaler, vk_upscale.h) loads and runs the upscaler library; only the one the upscaler setting
// names at start is ever loaded. The log lines carry the backend's name ("dlss: ...").
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "host.h"
#include "platform/platform.h"
#include "vk.h"
#include "vk_exec.h"
#include "vk_upscale.h"
#include "dlss_mask_spv.h"
#include "dlss_rgb_spv.h"
#include "dlss_mv_spv.h"

static const VkUpscaler *const backends[] = {&vk_upscaler_dlss, &vk_upscaler_fsr4, &vk_upscaler_fsr3};

static const VkUpscaler *backend_named(const char *v) {
    for (size_t i = 0; i < sizeof backends / sizeof *backends; i++)
        if (!strcmp(v, backends[i]->name)) return backends[i];
    return NULL;
}

// B: the backend the upscaler setting names at start (vk_upscale_started), NULL for none. A backend is brought up only
// then: device extensions can only be asked for at device creation, and loading an upscaler library on every machine
// would cost start time and change the device for everyone else.
static const VkUpscaler *B;
static const VkUpscaler *started(void) {
    static int once;
    if (!once) once = 1, B = backend_named(cfg_value("XCX_UPSCALER"));
    return B;
}

const char *vk_upscale_started(void) { return started() ? B->name : NULL; }

void vk_upscale_instance_exts(const char **ext, uint32_t *n, uint32_t max) {
    if (started() && B->instance_exts) B->instance_exts(ext, n, max);
}

void vk_upscale_device_exts(const VkExtensionProperties *have, uint32_t nhave, const char **ext, uint32_t *n,
                            uint32_t max) {
    if (started() && B->device_exts) B->device_exts(have, nhave, ext, n, max);
}

void vk_upscale_device_features(const VkExtensionProperties *have, uint32_t nhave, void ***tail) {
    if (started() && B->device_features) B->device_features(have, nhave, tail);
}

// Probes and standalone shader preparation use the same device extensions as the game,
// but have no scene to upscale. Keep backend startup out of those processes.
static int enabled;
void vk_upscale_enable(void) {
    const char *gpu = rt_config()->gpu;
    enabled = !gpu || strcmp(gpu, "null");
}

static int avail;   // the backend came up and can run (vk_upscale_init)
void vk_upscale_init(void) {
    if (!enabled || !started()) return;
    B->init();
    avail = B->available();
}

// ---------------------------------------------------------------- where the upscaler runs in XCX's frame
// Measured with XCX_DUMP in New Los Angeles at 1920x1080, render scale 100 and 50 (2026-11-04):
// - The G-buffer pass draws into seven targets of the scene size with a D32F_S8 depth; target 5 is the R11G11B10F
//   light target. Lighting, the sky, water and the transparents then draw into the light target (sometimes with one or
//   two RGBA8 targets beside it) with the scene depth attached. Off-screen particles at a quarter size get a D16 depth
//   of their own.
// - The first pass with the light target as its only target and no depth composites those particles back in; the
//   bloom, the game's flash filter and the tonemap follow, all in place in the light target (the tonemap leaves display
//   values, gamma encoded, in it).
// - One full-screen draw (FXAA 3.11 console, guest fs 3cfc53b328b8d79d) reads the light target into an RGBA8 target
//   of the output size, in a pass of its own. That draw is also the game's scaling: below 100 % the scene targets are
//   the scaled size (960x544 at 50 %, sides rounded up to a multiple of 8) and FXAA samples them up bilinearly.
//   The interface is then drawn into the same RGBA8 target in passes of its own.
// So: the G-buffer arms the frame with the light target and the scene depth; the scene's draws (with that depth) are
// jittered until the first light-only pass; the upscaler runs when the scaling pass begins, on the post-processed light
// target (LDR), writes the output-sized picture into the pass's target, and the pass's first draw, the FXAA, is
// skipped. The interface is never jittered nor passed through the upscaler. Bloom and the tonemap take the jittered
// picture as it is.
#define SCENE_MIN_W 320u
#define CAM_SIZE 0x300u   // the scene camera block, vertex stage c3
#define CAM_VP 0x70u      // its rows 7-10: the view-projection (rows 3-6 the projection, rows 0-2 the view)

static struct {
    VkExecTarget color, depth;   // the scene's light target and depth this frame (valid with gbuf)
    int gbuf, post, done, up;    // this frame: G-buffer seen, post passes begun, upscaler ran, its pass's draw skipped
    uint32_t up_pass;            // pass_serial of the scaling pass the upscaler wrote
    struct Size {                // a backend feature and its work images per scene and output size
        uint32_t w, h, ow, oh;
        VkImage out, mv, cam, mask, keep, depth_r32;   // cam: camera's vectors, mask: bias mask, keep: put_output, depth_r32: R32F depth
        VmaAllocation out_mem, mv_mem, cam_mem, mask_mem, keep_mem, depth_r32_mem;
        VkImageView out_view, mv_view, cam_view, mask_view, keep_view, depth_r32_view;
        void *feat;              // the backend's (VkUpscaler create)
        uint64_t used;
    } sizes[3], *last;
    VkImage last_color;
    int failed, reset, on;
    uint64_t evals, frames_missed, mv_frames, no_cam, holds;
    // jitter
    float jx, jy, ux, uy;        // the offset the next scene draws take / this frame's took (render pixels)
    uint32_t jframe;
    int jit_ok, jit_used, want;
    uint64_t hold_until_ns;      // wall-clock expiry of a missed-upscaler jitter hold (1 s)
    // camera
    double cam[16], cam_prev[16];   // this and last frame's view-projection, rows
    float znear, zfar, fovy;     // from this frame's projection (with cam_ok), for VkUpscaleEval
    int cam_ok, prev_ok;
    uint64_t cam_addr;           // this frame's scene camera block (vertex c3), 0: none seen
    VkBuffer camb;               // two CAM_SIZE slots: this frame's camera block and last frame's (per-object motion)
    VmaAllocation camb_mem;
    int cam_slot, cam_hist;      // the slot mv_pass writes next / the other slot holds last frame's block
    // motion-vector pass
    VkDescriptorSetLayout mv_dsl;
    VkPipelineLayout mv_layout;
    VkPipeline mv_pipe;
    VkSampler mv_samp;
    int mv_ok;                   // -1 not built, 0 failed, 1 ready
    // bias mask pass
    VkDescriptorSetLayout mk_dsl;
    VkPipelineLayout mk_layout;
    VkPipeline mk_pipe;
    int mk_ok;                   // -1 not built, 0 failed, 1 ready
    VkDescriptorSetLayout rg_dsl;   // put_output's pass (shaders/dlss_rgb.comp)
    VkPipelineLayout rg_layout;
    VkPipeline rg_pipe;
    int rg_ok;
    struct { VkImage img; int alpha; } tgt[8];   // the scaling draw's targets: alpha 1 when it writes alpha
    int mask_frame;              // this frame's mask is filled in
    uint64_t last_eval_ns;
} D = {.mv_ok = -1, .mk_ok = -1, .rg_ok = -1};

static int dl_active(void) { return avail && !D.failed && D.on; }

int vk_upscale_on(void) { return dl_active(); }

UiTextId vk_upscale_why(const char *chosen) {
    if (!backend_named(chosen)) return UI_TEXT_COUNT;
    if (!started() || strcmp(chosen, B->name)) return UI_MENU_AFTER_RESTART;
    return avail && !D.failed ? UI_TEXT_COUNT : B->why_off();
}

static int depth32(VkFormat f);
int vk_upscale_scene_draw(const VkExec *ex) {
    return dl_active() && D.gbuf && !D.post && !D.done && ex->depth.image && ex->depth.image == D.depth.image &&
           depth32(ex->depth.format);
}

void vk_upscale_fail(const char *what, int code) {
    rt_log("%s: %s failed (%08x): %s off for this run", B->name, what, (unsigned)code, B->title);
    D.failed = 1;
}

static int image2d(uint32_t w, uint32_t h, VkFormat f, VkImageUsageFlags usage, VkImage *img, VmaAllocation *mem,
                   VkImageView *view) {
    const VkCtx *c = vk_ctx();
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = f,
                            .extent = {w, h, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
                            .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage,
                            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    if (vmaCreateImage(c->vma, &ii, &ai, img, mem, NULL) != VK_SUCCESS) return 0;
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = *img,
                                .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = f,
                                .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    return vkCreateImageView(c->device, &vi, NULL, view) == VK_SUCCESS;
}

static void free_size(struct Size *e) {
    const VkCtx *c = vk_ctx();
    vkDeviceWaitIdle(c->device);   // the evicted images may still be in flight
    if (e->out_view) vkDestroyImageView(c->device, e->out_view, NULL);
    if (e->mv_view) vkDestroyImageView(c->device, e->mv_view, NULL);
    if (e->cam_view) vkDestroyImageView(c->device, e->cam_view, NULL);
    if (e->mask_view) vkDestroyImageView(c->device, e->mask_view, NULL);
    if (e->keep_view) vkDestroyImageView(c->device, e->keep_view, NULL);
    if (e->depth_r32_view) vkDestroyImageView(c->device, e->depth_r32_view, NULL);
    if (e->out) vmaDestroyImage(c->vma, e->out, e->out_mem);
    if (e->mv) vmaDestroyImage(c->vma, e->mv, e->mv_mem);
    if (e->cam) vmaDestroyImage(c->vma, e->cam, e->cam_mem);
    if (e->mask) vmaDestroyImage(c->vma, e->mask, e->mask_mem);
    if (e->keep) vmaDestroyImage(c->vma, e->keep, e->keep_mem);
    if (e->depth_r32) vmaDestroyImage(c->vma, e->depth_r32, e->depth_r32_mem);
    if (e->feat) B->release(e->feat);
    memset(e, 0, sizeof *e);
}

static void full_barrier(VkCommandBuffer cb) {
    VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                           .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                           .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
                           .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                           .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT};
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
    vkCmdPipelineBarrier2(cb, &di);
}

// The entry for a scene and output size: the upscaler's output (RGBA16F, the output size) and the motion vectors
// (RG16F, the scene size, render pixels), both kept in GENERAL like every image of the back end. The least recently
// used entry goes for a new size (the menu's render scale, the game's dynamic resolution).
static struct Size *size_for(VkCommandBuffer cb, uint32_t w, uint32_t h, uint32_t ow, uint32_t oh) {
    struct Size *e = NULL, *lru = &D.sizes[0];
    for (int i = 0; i < 3; i++) {
        if (D.sizes[i].w == w && D.sizes[i].h == h && D.sizes[i].ow == ow && D.sizes[i].oh == oh) return &D.sizes[i];
        if (!D.sizes[i].out && !e) e = &D.sizes[i];
        if (D.sizes[i].used < lru->used) lru = &D.sizes[i];
    }
    if (!e) {
        if (D.last == lru) D.last = NULL;
        free_size(e = lru);
    }
    VkImageUsageFlags u = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                          VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    uint32_t dw = B->wants_r32_depth ? w : 1, dh = B->wants_r32_depth ? h : 1;
    if (!image2d(ow, oh, VK_FORMAT_R16G16B16A16_SFLOAT, u, &e->out, &e->out_mem, &e->out_view) ||
        // the per-object motion pass (vk_exec_draw.c vk_mvobj_execute) renders into mv
        !image2d(w, h, VK_FORMAT_R16G16_SFLOAT, u | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, &e->mv, &e->mv_mem, &e->mv_view) ||
        !image2d(w, h, VK_FORMAT_R16G16_SFLOAT, u, &e->cam, &e->cam_mem, &e->cam_view) ||
        !image2d(w, h, VK_FORMAT_R8_UNORM, u, &e->mask, &e->mask_mem, &e->mask_view) ||
        !image2d(ow, oh, VK_FORMAT_R8G8B8A8_UNORM, u, &e->keep, &e->keep_mem, &e->keep_view) ||
        !image2d(dw, dh, VK_FORMAT_R32_SFLOAT, u, &e->depth_r32, &e->depth_r32_mem, &e->depth_r32_view)) {
        free_size(e);
        return NULL;
    }
    VkImageMemoryBarrier2 ib[6];
    VkImage im[6] = {e->out, e->mv, e->cam, e->mask, e->keep, e->depth_r32};
    for (uint32_t i = 0; i < 6; i++)
        ib[i] = (VkImageMemoryBarrier2){.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                        .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                        .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                        .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
                                        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = im[i],
                                        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 6,
                           .pImageMemoryBarriers = ib};
    vkCmdPipelineBarrier2(cb, &di);
    e->w = w, e->h = h, e->ow = ow, e->oh = oh;
    return e;
}

// ---------------------------------------------------------------- camera motion vectors
// The scene camera block is the vertex stage's c3 of 0x300 bytes that the scene's draws share (one address for nearly
// every G-buffer draw in a frame): rows 0-2 the view (3x4), rows 3-6 an OpenGL projection (row 6 is (0, 0, -1, 0)),
// rows 7-10 their product, the view-projection. vk_upscale_draw copies rows 7-10 out of the replay's uniform snapshot
// (vk_usnap.c, as of the submit call) at the first scene draw of a frame. mv_pass takes each pixel's depth through
// last frame's view-projection times the inverse of this frame's, computed here in double precision (shaders/dlss_mv.comp).
static int mv_init(void) {
    if (D.mv_ok >= 0) return D.mv_ok;
    D.mv_ok = 0;
    const VkCtx *c = vk_ctx();
    VkDescriptorSetLayoutBinding b[3] = {{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
                                         {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
                                         {2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL}};
    VkDescriptorSetLayoutCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                           .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,
                                           .bindingCount = 3, .pBindings = b};
    VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 84};
    VkSamplerCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_NEAREST,
                              .minFilter = VK_FILTER_NEAREST, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
                              .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
    VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof dlss_mv_spv,
                                   .pCode = dlss_mv_spv};
    VkShaderModule m = VK_NULL_HANDLE;
    if (vkCreateDescriptorSetLayout(c->device, &dci, NULL, &D.mv_dsl) != VK_SUCCESS) goto fail;
    VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1,
                                     .pSetLayouts = &D.mv_dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pr};
    if (vkCreatePipelineLayout(c->device, &li, NULL, &D.mv_layout) != VK_SUCCESS ||
        vkCreateSampler(c->device, &si, NULL, &D.mv_samp) != VK_SUCCESS ||
        vkCreateShaderModule(c->device, &mi, NULL, &m) != VK_SUCCESS)
        goto fail;
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main"},
                                      .layout = D.mv_layout};
    VkResult r = vkCreateComputePipelines(c->device, VK_NULL_HANDLE, 1, &ci, NULL, &D.mv_pipe);
    vkDestroyShaderModule(c->device, m, NULL);
    if (r != VK_SUCCESS) goto fail;
    return D.mv_ok = 1;
fail:
    rt_log("%s: the motion-vector pass could not be set up: %s runs with zero motion", B->name, B->title);
    return 0;
}

// ---------------------------------------------------------------- bias mask
// XCX_DLSS_MASK (default 0). 1: the per-object pass's vectors only mark where something moved on its own
// (shaders/dlss_mask.comp), the upscaler keeps the camera's vectors and takes the current frame's colour at the marked
// pixels and where they were last frame, so a walking character leaves no trail. 2: the mask and the per-object
// vectors. 0: no mask, the per-object vectors as they come.
static int mask_mode(void) {
    static int m = -1;
    if (m < 0) m = rt_knob_n("DLSS_MASK", 0);
    return m;
}

// How strongly the bias mask favours the current frame on things that move on their own
// (XCX_DLSS_CHAR_MASK, percent, live; 0 off). 100 preserves the original full-strength mask.
static float char_bias(void) {
    static float v = -1; static unsigned seen = 0;
    unsigned version = cfg_version();
    if (v < 0 || seen != version) {
        const char *s = cfg_get("XCX_DLSS_CHAR_MASK");
        char *end = NULL;
        long n = s && *s ? strtol(s, &end, 10) : 100;
        if (end && (end == s || *end)) n = 100;
        v = n <= 0 ? 0.0f : n >= 100 ? 1.0f : (float)n / 100.0f;
        seen = version;
    }
    return v;
}

static int mk_init(void) {
    if (D.mk_ok >= 0) return D.mk_ok;
    D.mk_ok = 0;
    const VkCtx *c = vk_ctx();
    VkDescriptorSetLayoutBinding b[3];
    for (uint32_t i = 0; i < 3; i++)
        b[i] = (VkDescriptorSetLayoutBinding){i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                           .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,
                                           .bindingCount = 3, .pBindings = b};
    VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 20};
    VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof dlss_mask_spv,
                                   .pCode = dlss_mask_spv};
    VkShaderModule m = VK_NULL_HANDLE;
    if (vkCreateDescriptorSetLayout(c->device, &dci, NULL, &D.mk_dsl) != VK_SUCCESS) goto fail;
    VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1,
                                     .pSetLayouts = &D.mk_dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pr};
    if (vkCreatePipelineLayout(c->device, &li, NULL, &D.mk_layout) != VK_SUCCESS ||
        vkCreateShaderModule(c->device, &mi, NULL, &m) != VK_SUCCESS)
        goto fail;
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main"},
                                      .layout = D.mk_layout};
    VkResult r = vkCreateComputePipelines(c->device, VK_NULL_HANDLE, 1, &ci, NULL, &D.mk_pipe);
    vkDestroyShaderModule(c->device, m, NULL);
    if (r != VK_SUCCESS) goto fail;
    return D.mk_ok = 1;
fail:
    rt_log("%s: the bias mask pass could not be set up: %s runs without it", B->name, B->title);
    return 0;
}

// Before the per-object pass: keeps the camera's vectors and clears the mask.
static void mask_begin(VkCommandBuffer cb, struct Size *e) {
    VkImageCopy ic = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                      .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .extent = {e->w, e->h, 1}};
    vkCmdCopyImage(cb, e->mv, VK_IMAGE_LAYOUT_GENERAL, e->cam, VK_IMAGE_LAYOUT_GENERAL, 1, &ic);
    VkClearColorValue zero = {{0, 0, 0, 0}};
    VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cb, e->mask, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &all);
    full_barrier(cb);
}

// After it: marks the pixels whose vectors it changed (shaders/dlss_mask.comp).
static void mask_pass(VkExec *ex, struct Size *e) {
    VkCommandBuffer cb = ex->cb;
    VkDescriptorImageInfo ii[3] = {{VK_NULL_HANDLE, e->cam_view, VK_IMAGE_LAYOUT_GENERAL},
                                   {VK_NULL_HANDLE, e->mv_view, VK_IMAGE_LAYOUT_GENERAL},
                                   {VK_NULL_HANDLE, e->mask_view, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet wr[3];
    for (uint32_t i = 0; i < 3; i++)
        wr[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = i,
                                       .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                       .pImageInfo = &ii[i]};
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, D.mk_pipe);
    rec_push(vk_pipeline_push_fn(), cb, VK_PIPELINE_BIND_POINT_COMPUTE, D.mk_layout, 0, 3, wr);
    static float px = -2;   // XCX_DLSS_MASK_PX: pixels of own motion that mark a pixel
    if (px < -1) {
        const char *v = cfg_get("XCX_DLSS_MASK_PX");
        px = v && *v ? (float)atof(v) : 0.5f;
    }
    float pc[5] = {(float)e->w, (float)e->h, px, mask_mode() == 1 ? 1.0f : mask_mode() == 3 ? 2.0f : 0.0f, char_bias()};
    vkCmdPushConstants(cb, D.mk_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, pc);
    vkCmdDispatch(cb, (e->w + 7) / 8, (e->h + 7) / 8, 1);
    full_barrier(cb);
    ex->recorded += 4;
    static uint64_t n;
    if (!n++) rt_log("%s: bias mask pass at %ux%u, write back %.0f", B->name, e->w, e->h, pc[3]);
}

static int inv4(const double m[16], double o[16]) {
    double a[4][8];
    for (int r = 0; r < 4; r++)
        for (int k = 0; k < 8; k++) a[r][k] = k < 4 ? m[r * 4 + k] : (k - 4 == r);
    for (int col = 0; col < 4; col++) {
        int piv = col;
        for (int r = col + 1; r < 4; r++)
            if (fabs(a[r][col]) > fabs(a[piv][col])) piv = r;
        if (fabs(a[piv][col]) < 1e-300) return 0;
        for (int k = 0; k < 8; k++) { double t = a[col][k]; a[col][k] = a[piv][k]; a[piv][k] = t; }
        double d = a[col][col];
        for (int k = 0; k < 8; k++) a[col][k] /= d;
        for (int r = 0; r < 4; r++)
            if (r != col) {
                double f = a[r][col];
                for (int k = 0; k < 8; k++) a[r][k] -= f * a[col][k];
            }
    }
    for (int r = 0; r < 4; r++)
        for (int k = 0; k < 4; k++) o[r * 4 + k] = a[r][k + 4];
    return 1;
}

// 0: no motion this frame (no camera, or none last frame; when wants_r32_depth is set, mv_pass still runs to zero
// motion and export R32F depth so the caller skips the clear).
static void camera_history(VkCommandBuffer cb);
static int mv_pass(VkExec *ex, struct Size *e, VkImageView zv, float jx, float jy, int no_mv, int *wrote_r32) {
    *wrote_r32 = 0;
    camera_history(ex->cb);
    D.mask_frame = 0;
    int had_prev = D.prev_ok;
    D.prev_ok = D.cam_ok;
    double ci[16], m[16];
    memset(m, 0, sizeof m);
    int have = !no_mv && D.cam_ok && had_prev && inv4(D.cam, ci);
    if (have)
        for (int r = 0; r < 4; r++)
            for (int k = 0; k < 4; k++) {
                double v = 0;
                for (int j = 0; j < 4; j++) v += D.cam_prev[r * 4 + j] * ci[j * 4 + k];
                m[r * 4 + k] = v;
            }
    if (D.cam_ok) memcpy(D.cam_prev, D.cam, sizeof D.cam);
    else D.no_cam++;
    int want_z = B->wants_r32_depth != 0;
    if ((!have && !want_z) || !mv_init()) return 0;
    VkCommandBuffer cb = ex->cb;
    VkDescriptorImageInfo zi = {D.mv_samp, zv, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo oi = {VK_NULL_HANDLE, e->mv_view, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo di = {VK_NULL_HANDLE, e->depth_r32_view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet wr[3] = {
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 0, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &zi},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 1, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &oi},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 2, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &di}};
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, D.mv_pipe);
    rec_push(vk_pipeline_push_fn(), cb, VK_PIPELINE_BIND_POINT_COMPUTE, D.mv_layout, 0, 3, wr);
    struct { float m[16], w, h, jx, jy; uint32_t flags; } pc;
    for (int i = 0; i < 16; i++) pc.m[i] = (float)m[i];
    pc.w = (float)e->w, pc.h = (float)e->h, pc.jx = jx, pc.jy = jy;
    pc.flags = (have ? 1u : 0u) | (want_z ? 2u : 0u);
    vkCmdPushConstants(cb, D.mv_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, &pc);
    vkCmdDispatch(cb, (e->w + 7) / 8, (e->h + 7) / 8, 1);
    full_barrier(cb);
    ex->recorded += 5;
    *wrote_r32 = want_z;
    if (!have) return 0;   // wrote zero motion and depth_r32; caller still resets history when !no_mv
    vk_mvcheck_camera(cb, e->mv, e->w, e->h, jx, jy);   // XCX_MV_CHECK (test)
    int mask = mask_mode() && char_bias() > 0.0f && mk_init();
    if (mask) mask_begin(cb, e);
    D.mask_frame = mask;
    // the characters' own motion over the camera's (vk_exec_draw.c, per-object motion)
    if (vk_mvobj_execute(ex, D.cam_addr, e->mv_view, zv, D.depth.format, e->w, e->h)) {
        full_barrier(cb);
        if (mask) mask_pass(ex, e);
    }
    vk_mvcheck_final(cb, ex->fence, e->mv, D.color.image, D.color.format, D.color.level, D.color.base_layer, e->w, e->h,
                     jx, jy);
    D.mv_frames++;
    return 1;
}

// The camera block's history for the per-object motion pass: mv_pass copies this frame's block out of the uniform
// snapshot into slot cam_slot and turns to the other, so the motion draws listed during the next frame's replay
// (vk_upscale_prev_camera) read last frame's camera while that frame's copy goes into the other slot.
static int camb_init(void) {
    if (D.camb) return 1;
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 2 * CAM_SIZE,
                             .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_GPU_ONLY};
    if (vmaCreateBuffer(vk_ctx()->vma, &bi, &ai, &D.camb, &D.camb_mem, NULL) != VK_SUCCESS) return D.camb = VK_NULL_HANDLE, 0;
    return 1;
}

static void camera_history(VkCommandBuffer cb) {
    VkDescriptorBufferInfo src;
    int ok = D.cam_ok && D.cam_addr && camb_init() && vk_usnap_find(D.cam_addr, CAM_SIZE, 4, &src);
    if (ok) {
        VkBufferCopy bc = {src.offset, (VkDeviceSize)D.cam_slot * CAM_SIZE, CAM_SIZE};
        vkCmdCopyBuffer(cb, src.buffer, D.camb, 1, &bc);
        full_barrier(cb);
        D.cam_slot ^= 1;
    }
    D.cam_hist = ok;
}

int vk_upscale_prev_camera(VkDescriptorBufferInfo *out, float jitter[2]) {
    if (!dl_active() || !D.cam_hist || !D.camb) return 0;
    *out = (VkDescriptorBufferInfo){D.camb, (VkDeviceSize)(D.cam_slot ^ 1) * CAM_SIZE, CAM_SIZE};
    jitter[0] = D.want ? D.jx : 0.0f, jitter[1] = D.want ? D.jy : 0.0f;
    return 1;
}

// ---------------------------------------------------------------- jitter
// The scene's draws (every draw with the scene depth until the post passes) have their viewport moved by a sub-pixel
// Halton(2,3) offset, which shifts what they rasterise as a jittered projection would. Full-screen draws (at most six
// vertices, no depth write: the lighting, sky and composite passes) are left where they are, so they read the
// G-buffer pixel for pixel. Jitter only follows a frame the upscaler ran on: a jittered frame that it does not resolve
// shakes on screen, so a missed upscaler point stops the jitter for a second.
static float halton(uint32_t i, uint32_t b) {
    float f = 1, r = 0;
    for (; i; i /= b) f /= (float)b, r += f * (float)(i % b);
    return r;
}

// NVIDIA's DLSS guide asks for 8 x (output / scene)^2 phases, 16 at least.
static void next_jitter(uint32_t w, uint32_t ow) {
    static int nj = -1;
    if (nj < 0) nj = !rt_knob("DLSS_JITTER", "1");   // XCX_DLSS_JITTER=0: no jitter (test)
    double r = w ? (double)ow / w : 1.0;
    uint32_t phases = (uint32_t)ceil(8.0 * r * r - 1e-6);
    if (phases < 16) phases = 16;
    if (phases > 72) phases = 72;
    uint32_t i = D.jframe++ % phases + 1;
    D.jx = halton(i, 2) - 0.5f, D.jy = halton(i, 3) - 0.5f;
    D.jit_ok = (!D.hold_until_ns || plat_now_ns() >= D.hold_until_ns) && !nj;
}

void vk_upscale_viewport(VkViewport *v) {
    if (!D.want) return;
    v->x += D.jx, v->y += D.jy;
    D.ux = D.jx, D.uy = D.jy, D.jit_used = 1;
}

static int depth32(VkFormat f) { return f == VK_FORMAT_D32_SFLOAT || f == VK_FORMAT_D32_SFLOAT_S8_UINT; }

// The near and far planes and the vertical field of view of the camera block's OpenGL projection (rows 3-6, p its first
// float): row 4 is (0, 1 / tan(fovy / 2), cy, 0), row 5 (0, 0, a, b) with a = -(f + n) / (f - n), b = -2fn / (f - n),
// so n = b / (a - 1) and f = b / (a + 1), infinite (FLT_MAX) when a is -1. Only a backend reads them (VkUpscaleEval).
static void cam_planes(const float *p) {
    float sy = p[4 + 1], a = p[8 + 2], b = p[8 + 3];
    D.fovy = sy > 0 ? 2.0f * atanf(1.0f / sy) : 0.0f;
    D.znear = a != 1.0f ? b / (a - 1.0f) : 0.0f;
    D.zfar = fabsf(a + 1.0f) > 1e-7f ? b / (a + 1.0f) : FLT_MAX;
}

void vk_upscale_draw(VkExec *ex, int32_t count) {
    int want = 0;
    if (dl_active() && D.gbuf && !D.post && !D.done && ex->depth.image && ex->depth.image == D.depth.image) {
        const p_bind_buf *b = &ex->ubo[0][0];   // vertex c3: the replay keeps user banks from c3 on
        if (!D.cam_ok && b->size == CAM_SIZE && b->addr) {
            // The block from the submit's snapshot, else from guest memory once vk_mem_resolve says all of it is
            // backed (as vk_exec_draw.c fs_c3_read does); neither: cam_ok stays 0 and the next draw tries again.
            const float *f = (const float *)vk_usnap_bytes(b->addr, CAM_SIZE);
            VkMemSpan ms;
            if (!f && vk_mem_resolve(b->addr, CAM_SIZE, &ms)) f = (const float *)(uintptr_t)b->addr;
            const float *proj_w = f ? f + 6 * 4 : NULL, *vp = f ? f + CAM_VP / 4 : NULL;
            if (f && proj_w[0] == 0 && proj_w[1] == 0 && proj_w[2] == -1.0f && proj_w[3] == 0) {
                for (int i = 0; i < 16; i++) D.cam[i] = vp[i];
                D.cam_ok = 1, D.cam_addr = b->addr;
                cam_planes(f + 3 * 4);
            }
        }
        int fullscreen = count <= 6 && !ex->pipe.ds.dw && !ex->pipe.ds.dt;   // grass quads test depth
        want = D.jit_ok && !fullscreen;
    }
    if (want != D.want) D.want = want, ex->dirty |= VK_EXEC_DIRTY_VIEWPORT;
}

static int rg_init(void) {
    if (D.rg_ok >= 0) return D.rg_ok;
    D.rg_ok = 0;
    const VkCtx *c = vk_ctx();
    VkDescriptorSetLayoutBinding b[2];
    for (uint32_t i = 0; i < 2; i++)
        b[i] = (VkDescriptorSetLayoutBinding){i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                           .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,
                                           .bindingCount = 2, .pBindings = b};
    VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 8};
    VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof dlss_rgb_spv,
                                   .pCode = dlss_rgb_spv};
    VkShaderModule m = VK_NULL_HANDLE;
    if (vkCreateDescriptorSetLayout(c->device, &dci, NULL, &D.rg_dsl) != VK_SUCCESS) goto fail;
    VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1,
                                     .pSetLayouts = &D.rg_dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pr};
    if (vkCreatePipelineLayout(c->device, &li, NULL, &D.rg_layout) != VK_SUCCESS ||
        vkCreateShaderModule(c->device, &mi, NULL, &m) != VK_SUCCESS)
        goto fail;
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main"},
                                      .layout = D.rg_layout};
    VkResult r = vkCreateComputePipelines(c->device, VK_NULL_HANDLE, 1, &ci, NULL, &D.rg_pipe);
    vkDestroyShaderModule(c->device, m, NULL);
    if (r != VK_SUCCESS) goto fail;
    return D.rg_ok = 1;
fail:
    rt_log("%s: the alpha-keeping output pass could not be set up: %s's output overwrites the target's alpha", B->name,
           B->title);
    return 0;
}

// 1 when the scaling draw last seen on this target wrote its alpha. A target not seen yet keeps its alpha: a menu's
// model view would otherwise lose its backdrop for the first frame.
static int tgt_alpha(VkImage img) {
    for (int i = 0; i < 8; i++)
        if (D.tgt[i].img == img) return D.tgt[i].alpha;
    return 0;
}

static void tgt_note(VkImage img, int alpha) {
    int k = 0;
    while (k < 7 && D.tgt[k].img && D.tgt[k].img != img) k++;
    if (D.tgt[k].img != img) memmove(&D.tgt[1], &D.tgt[0], 7 * sizeof D.tgt[0]), k = 0;   // newest first, oldest out
    D.tgt[k].img = img, D.tgt[k].alpha = alpha;
}

// The upscaler's output into the scaling pass's target. Where the game's scaling draw writes red, green and blue only
// (a menu's model view, whose alpha the menu then lays the model over its backdrop with), the target's alpha stays: the
// target is copied out, its colour replaced (shaders/dlss_rgb.comp), and copied back. 0: blit instead (the draw writes
// alpha, or the target is not RGBA8 unorm).
static int put_output(VkExec *ex, struct Size *e, const VkExecTarget *dst) {
    if (tgt_alpha(dst->image) || dst->format != VK_FORMAT_R8G8B8A8_UNORM || !e->keep || !rg_init()) return 0;
    VkCommandBuffer cb = ex->cb;
    VkImageCopy out = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, dst->level, dst->base_layer, 1},
                       .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .extent = {e->ow, e->oh, 1}};
    vkCmdCopyImage(cb, dst->image, VK_IMAGE_LAYOUT_GENERAL, e->keep, VK_IMAGE_LAYOUT_GENERAL, 1, &out);
    full_barrier(cb);
    VkDescriptorImageInfo ii[2] = {{VK_NULL_HANDLE, e->out_view, VK_IMAGE_LAYOUT_GENERAL},
                                   {VK_NULL_HANDLE, e->keep_view, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet wr[2];
    for (uint32_t i = 0; i < 2; i++)
        wr[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = i,
                                       .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                       .pImageInfo = &ii[i]};
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, D.rg_pipe);
    rec_push(vk_pipeline_push_fn(), cb, VK_PIPELINE_BIND_POINT_COMPUTE, D.rg_layout, 0, 2, wr);
    float pc[2] = {(float)e->ow, (float)e->oh};
    vkCmdPushConstants(cb, D.rg_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, pc);
    vkCmdDispatch(cb, (e->ow + 7) / 8, (e->oh + 7) / 8, 1);
    full_barrier(cb);
    VkImageCopy back = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                        .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, dst->level, dst->base_layer, 1},
                        .extent = {e->ow, e->oh, 1}};
    vkCmdCopyImage(cb, e->keep, VK_IMAGE_LAYOUT_GENERAL, dst->image, VK_IMAGE_LAYOUT_GENERAL, 1, &back);
    return 1;
}

// The overlay's Upscaler line (menu.cpp perf_upscaler): the mode the upscaler last ran in, as the backend names it
// ("DLAA", "Quality", ...), "" while it is on but has not run yet (no 3D scene so far), NULL while it is off.
const char *vk_upscale_mode(void) {
    if (!dl_active()) return NULL;
    if (!D.last) return "";
    return B->mode(D.last->w, D.last->ow);
}

static void evaluate(VkExec *ex, const VkExecTarget *dst) {
    const VkExecTarget *t = &D.color, *z = &D.depth;
    uint32_t w = t->width, h = t->height, ow = dst->width, oh = dst->height;
    VkCommandBuffer cb = ex->cb;
    vk_exec_barrier(ex);   // what drew the scene is done (no pass is open here)
    struct Size *e = size_for(cb, w, h, ow, oh);
    if (!e) return vk_upscale_fail("work image creation", 0);
    if (e != D.last) D.reset = 1;
    VkImageView zv = vk_exec_target_view(z->img, z->format, VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_ASPECT_DEPTH_BIT, z->level,
                                         z->base_layer, 1, 0);
    float jx = D.jit_used ? D.ux : 0.0f, jy = D.jit_used ? D.uy : 0.0f;
    static int no_mv = -1;
    if (no_mv < 0) no_mv = !rt_knob("DLSS_MV", "1");   // XCX_DLSS_MV=0: zero motion (test)
    int wrote_r32 = 0;
    if (!mv_pass(ex, e, zv, jx, jy, no_mv, &wrote_r32)) {
        if (!wrote_r32) {
            VkClearColorValue zero = {{0, 0, 0, 0}};
            VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdClearColorImage(cb, e->mv, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &all);
            full_barrier(cb);
        }
        if (!no_mv) D.reset = 1;
    }
    VkImageView cv = vk_exec_target_view(t->img, t->format, VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_ASPECT_COLOR_BIT, t->level,
                                         t->base_layer, 1, 0);
    rec_drain();   // the backend records into the command buffer itself: the recorder thread must have made every call
    if (!e->feat) {
        VkUpscaleSize sz = {w, h, ow, oh, t->format, z->format};
        if (!B->create(cb, &sz, &e->feat)) return;
        D.reset = 1;
    }
    if (D.last_color != t->image) D.reset = 1, D.last_color = t->image;
    VkUpscaleEval in = {.color = {t->image, cv, t->format, w, h, t->level, t->base_layer},
                        .depth = {z->image, zv, z->format, w, h, z->level, z->base_layer},
                        .motion = {e->mv, e->mv_view, VK_FORMAT_R16G16_SFLOAT, w, h},
                        .output = {e->out, e->out_view, VK_FORMAT_R16G16B16A16_SFLOAT, ow, oh},
                        .jitter = {jx, jy},
                        .reset = D.reset};
    if (wrote_r32) in.depth_r32 = (VkUpscaleImage){e->depth_r32, e->depth_r32_view, VK_FORMAT_R32_SFLOAT, w, h};
    if (D.mask_frame && !no_mv) in.mask = (VkUpscaleImage){e->mask, e->mask_view, VK_FORMAT_R8_UNORM, w, h};
    if (D.cam_ok) in.cam_near = D.znear, in.cam_far = D.zfar, in.cam_fov_y = D.fovy;
    uint64_t now = plat_now_ns();
    double dt = D.last_eval_ns ? (now - D.last_eval_ns) / 1e6 : 0;
    D.last_eval_ns = now;
    in.frame_ms = dt > 0 && dt < 100 ? (float)dt : 16.67f;
    if (!B->evaluate(cb, e->feat, &in)) return;
    D.reset = 0;
    D.last = e, e->used = D.evals + 1;
    full_barrier(cb);
    vk_mvcheck_output(cb, e->out, e->ow, e->oh);   // XCX_MV_CHECK (test)
    // XCX_DLSS_MVDEBUG=1 (test): the motion vectors in place of the picture, x in red and y in green, render pixels;
    // 2: the bias mask in red; 3: the upscaler's input picture (the scene's light target)
    static int mvdebug = -1;
    if (mvdebug < 0) mvdebug = rt_knob_n("DLSS_MVDEBUG", 0);
    if (mvdebug || !put_output(ex, e, dst)) {
        VkImageBlit b = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                         .srcOffsets = {{0, 0, 0}, {(int32_t)(mvdebug ? w : ow), (int32_t)(mvdebug ? h : oh), 1}},
                         .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, dst->level, dst->base_layer, 1},
                         .dstOffsets = {{0, 0, 0}, {(int32_t)ow, (int32_t)oh, 1}}};
        vkCmdBlitImage(cb, mvdebug == 3 ? t->image : mvdebug == 2 ? e->mask : mvdebug ? e->mv : e->out, VK_IMAGE_LAYOUT_GENERAL, dst->image,
                       VK_IMAGE_LAYOUT_GENERAL, 1, &b, VK_FILTER_LINEAR);
    }
    full_barrier(cb);
    ex->recorded += 4;
    vk_exec_draw_new_cb();   // the backend bound pipelines and descriptor sets of its own: the next draw binds all
    next_jitter(w, ow);
    if (++D.evals == 1 || D.evals == 300 || D.evals % 3600 == 0)
        rt_log("%s: %llu frames (scene %ux%u, output %ux%u; %llu frames without the %s point, %llu with camera "
               "motion, %llu without a camera, %llu jitter holds)",
               B->name, (unsigned long long)D.evals, w, h, ow, oh, (unsigned long long)D.frames_missed,
               B->title, (unsigned long long)D.mv_frames, (unsigned long long)D.no_cam, (unsigned long long)D.holds);
}

void vk_upscale_pass(VkExec *ex) {
    if (!dl_active() || D.done) return;
    const VkExecTarget *c = &ex->color[0], *z = &ex->depth;
    // The G-buffer: five targets or more with a 32-bit depth; its R11G11B10F target of the depth's size is the light
    // target. A later G-buffer in the frame (a menu's model view) replaces an earlier one. vk_bokeh.c vk_bokeh_pass and
    // vk_ao.c vk_ao_pass find it the same way: a change here belongs there too.
    if (ex->pass_ncolor >= 5 && z->image && depth32(z->format) && z->width >= SCENE_MIN_W && z->samples <= 1) {
        for (uint32_t i = 0; i < ex->pass_ncolor; i++) {
            const VkExecTarget *t = &ex->color[i];
            if (t->image && t->format == VK_FORMAT_B10G11R11_UFLOAT_PACK32 && t->width == z->width &&
                t->height == z->height && !t->is3d && t->samples <= 1) {
                if (D.gbuf && D.color.image != t->image) D.cam_ok = 0;   // another view: its own camera
                D.color = *t, D.depth = *z, D.gbuf = 1, D.post = 0;
                break;
            }
        }
        return;
    }
    if (!D.gbuf) return;
    if (!D.post) {   // the first pass into the light target alone, without depth: the scene is drawn
        if (ex->pass_ncolor == 1 && !z->image && c->image == D.color.image) D.post = 1;
        return;
    }
    // the game's scaling pass: one colour target of the output size, no depth
    unsigned o[2], s[2];
    res_sizes(o, s);
    if (ex->pass_ncolor == 1 && c->image && !z->image && c->image != D.color.image && c->width == o[0] &&
        c->height == o[1] && c->samples <= 1 && !c->is3d && !(c->img && (c->img->aspect & VK_IMAGE_ASPECT_DEPTH_BIT))) {
        D.done = 1;
        if (D.color.width > c->width || D.color.height > c->height) {   // supersampling: the upscaler only scales up
            static int told;
            if (!told++) rt_log("%s: the scene (%ux%u) is larger than the output (%ux%u): %s skipped", B->name,
                                D.color.width, D.color.height, c->width, c->height, B->title);
            return;
        }
        evaluate(ex, c);
        if (!D.failed) D.up = 1, D.up_pass = ex->pass_serial + 1;   // vk_exec_pass_begin counts this pass after us
    }
}

// The scaling pass's first draw is the game's FXAA, which would draw the scene at its own size over the upscaler's
// picture.
int vk_upscale_skip_draw(VkExec *ex) {
    if (D.up != 1 || ex->pass_serial != D.up_pass) return 0;
    D.up = 2;
    tgt_note(ex->color[0].image, (ex->pipe.chmask.mask & 8) != 0);   // its alpha, for put_output next frame
    return 1;
}

void vk_upscale_frame(void) {
    const VkUpscaler *cur = backend_named(cfg_value("XCX_UPSCALER"));
    int on = avail && cur == B;
    if (cur && cur != started()) {
        static int told;
        if (!told++) rt_log("%s: upscaler = %s takes effect after a restart", cur->name, cur->name);
    }
    if (on != D.on) {
        rt_log("%s: %s", B->name, on ? "on" : "off");
        D.on = on;
        D.reset = 1, D.prev_ok = D.cam_ok = D.cam_hist = 0, D.jit_ok = D.jit_used = D.want = 0, D.hold_until_ns = 0;
        D.gbuf = D.post = D.done = D.up = 0;
        return;
    }
    // Upscaling: textures are sampled for the output's resolution, not the scene's (NVIDIA's DLSS guide: a mip bias of
    // log2(render / output)), so their detail survives the scaling. The ratio is that of the size the upscaler last ran
    // at; native anti-aliasing (1:1) and the upscaler off give 0.
    static float bias;
    float b = dl_active() && D.last && D.last->ow ? log2f((float)D.last->w / (float)D.last->ow) : 0.0f;
    static int mipbias = -1;   // XCX_DLSS_MIPBIAS=0 (test): the game's own bias
    if (mipbias < 0) mipbias = rt_knob("DLSS_MIPBIAS", "1");
    if (b > -0.01f || !mipbias) b = 0.0f;
    if (fabsf(b - bias) > 0.01f) {
        bias = b;
        vk_sampler_dlss_bias(b);
        rt_log("%s: texture mip bias %.2f", B->name, b);
    }
    if (!dl_active()) return;
    if (!D.done) D.frames_missed++, D.prev_ok = 0;
    if (D.jit_used && !D.done) D.hold_until_ns = plat_now_ns() + 1000000000ull, D.holds++;   // jittered but not resolved: that frame shook
    else if (D.hold_until_ns && plat_now_ns() >= D.hold_until_ns) D.hold_until_ns = 0;
    if (!D.done) D.jit_ok = 0, D.cam_hist = 0;   // no camera copy this frame: the next has no last frame's
    D.gbuf = D.post = D.done = D.up = D.jit_used = D.cam_ok = 0;
    D.cam_addr = 0;
}
