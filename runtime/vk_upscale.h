// Temporal upscaling (vk_upscale.c): a temporal upscaler on the game's scene, chosen by the upscaler setting at start
// (upscaler = dlss: NVIDIA DLSS, vk_dlss.c; upscaler = fsr4 and fsr3: AMD FSR 4 and 3.1, vk_ffx.c). Native
// anti-aliasing when the scene is drawn at the game resolution, upscaling at a smaller render scale. vk_upscale.c finds
// the scene in the frame, jitters it, builds the motion vectors and the bias mask, and puts the upscaled picture in
// place of the game's FXAA; a backend (VkUpscaler below) runs the upscaler itself.
#pragma once
#include "ui_text.h"
#include "vk.h"

typedef struct VkExec VkExec;

// The upscaler setting's value at start when it names a temporal upscaler ("dlss", "fsr4", "fsr3"), else NULL. Chosen
// while the game runs, one applies after a restart: its device extensions can only be asked for at device creation.
const char *vk_upscale_started(void);
// vk_device.c: the backend's instance and device extensions join the lists (room for max names), and its device feature
// structures join the chain at *tail before the driver fills it. Only a game run enables backend initialization.
void vk_upscale_instance_exts(const char **ext, uint32_t *n, uint32_t max);
void vk_upscale_device_exts(const VkExtensionProperties *have, uint32_t nhave, const char **ext, uint32_t *n,
                            uint32_t max);
void vk_upscale_device_features(const VkExtensionProperties *have, uint32_t nhave, void ***tail);
void vk_upscale_enable(void);   // rt_boot, before prewarming
void vk_upscale_init(void);     // vk_init, after device creation
// vk_exec.c vk_exec_pass_begin, once the pass's targets are resolved and before its barrier: notes the scene's targets
// and, at the game's scaling pass, runs the upscaler into that pass's target.
void vk_upscale_pass(VkExec *ex);
// vk_exec_draw.c prepare_draw, before the fixed state is recorded: notes the scene camera and decides whether the draw
// is jittered (marks the viewport dirty when that changes); vk_upscale_viewport moves a recorded viewport by the
// jitter.
void vk_upscale_draw(VkExec *ex, int32_t count);
void vk_upscale_viewport(VkViewport *v);
// vk_exec_draw.c prepare_draw: 1 skips the draw (the game's FXAA scaling draw, whose target the upscaler already
// wrote).
int vk_upscale_skip_draw(VkExec *ex);
void vk_upscale_frame(void);   // each present (vk_backend.c present_image)
int vk_upscale_on(void);       // the upscaler runs (backend up, setting unchanged since start), as of the last present
const char *vk_upscale_mode(void);   // "DLAA", "Quality", ... as the upscaler last ran; NULL while off (overlay)
// Why the upscaler setting's value chosen is not the one running, as a short menu text (the F1 menu's Upscaler row):
// it needs a restart, or the backend's reason (VkUpscaler why_off). UI_TEXT_COUNT when it runs, or when chosen names
// no temporal upscaler.
UiTextId vk_upscale_why(const char *chosen);
// A draw of the scene (with its depth, between the G-buffer and the post passes) on a frame the upscaler runs on: the
// draws the motion passes below look at.
int vk_upscale_scene_draw(const VkExec *ex);

// ---- per-object motion vectors (ported from TotK Recomp, see vk_exec_draw.c "per-object motion" and vk_mvprev.c)
// vk_mvsurvey.c (XCX_MV_SURVEY): notes the uniform blocks of each scene draw, beside vk_upscale_draw; each present
// compares them with the previous frames' and logs a summary now and then.
void vk_mvsurvey_draw(VkExec *ex);
void vk_mvsurvey_frame(void);
void vk_mvprev_draw(VkExec *ex);   // vk_mvprev.c: notes the scene draw's object and bone blocks
// vk_exec_draw.c: the moving scene draws are listed again during the replay with their vertex shader's last-frame
// variant; vk_upscale.c mv_pass records them over the camera motion into ex->cb (and leaves every binding of the replay
// to be set again; draws whose camera block is not cam are left out).
// vk_upscale_prev_camera: last frame's camera block and this frame's jitter, 0 when there is no history.
int vk_mvobj_execute(VkExec *ex, uint64_t cam, VkImageView mv, VkImageView depth, VkFormat depth_fmt, uint32_t w,
                     uint32_t h);
int vk_upscale_prev_camera(VkDescriptorBufferInfo *out, float jitter[2]);
// vk_mvcheck.c (XCX_MV_CHECK, test): mv_pass hands it the motion image after the camera pass and, after the object
// pass, the motion image again and the scene light target it ran on; it measures how well the vectors fit the picture.
void vk_mvcheck_camera(VkCommandBuffer cb, VkImage mv, uint32_t w, uint32_t h, float jx, float jy);
void vk_mvcheck_final(VkCommandBuffer cb, uint64_t fence, VkImage mv, VkImage cimg, VkFormat cfmt, uint32_t level,
                      uint32_t layer, uint32_t w, uint32_t h, float jx, float jy);
const char *vk_mvobj_frame_masks(void);   // vk_exec_draw.c: the last motion list, per position and changed banks
void vk_mvcheck_output(VkCommandBuffer cb, VkImage out, uint32_t ow, uint32_t oh);   // after the upscaler, check frames

// ---- backends
// One image an upscaler reads or writes: mip level 0, layer 0 of the view, in VK_IMAGE_LAYOUT_GENERAL (every image of
// the back end stays there). image VK_NULL_HANDLE: not given. level and layer: where the view starts in the image (the
// game's targets may be a level or layer of a larger image; the upscaler's own images are 0, 0), for a backend whose
// library takes images rather than views (vk_ffx.c).
typedef struct {
    VkImage image;
    VkImageView view;   // depth: a depth-aspect view
    VkFormat format;
    uint32_t w, h;
    uint32_t level, layer;
} VkUpscaleImage;

// A feature's sizes: the scene (render) size w x h, upscaled to ow x oh (w = ow: native anti-aliasing). The formats are
// those of the scene's light target and depth, for the backend's log.
typedef struct {
    uint32_t w, h, ow, oh;
    VkFormat color_format, depth_format;
} VkUpscaleSize;

// One evaluation's inputs, in vk_upscale.c's conventions; a backend converts them to its library's.
typedef struct {
    // The scene's light target after the game's post passes (bloom, tonemap): display values, gamma encoded, low
    // dynamic range, R11G11B10F at the render size.
    VkUpscaleImage color;
    // The scene depth (D32F or D32F_S8) at the render size: the game projects with OpenGL clip depth, stored as
    // z_ndc * 0.5 + 0.5, so the near plane is 0 and the far plane 1 (not inverted).
    VkUpscaleImage depth;
    // Optional R32F colour copy of depth written by mv_pass (shaders/dlss_mv.comp) when the backend sets
    // wants_r32_depth, avoiding a separate depth -> buffer -> R32F image copy per frame.
    VkUpscaleImage depth_r32;
    // RG16F at the render size: per pixel, last frame's window position minus this frame's, in render pixels, x right
    // and y down, without the jitter (shaders/dlss_mv.comp): the camera's motion plus, where a draw moves on its own,
    // the per-object pass's.
    VkUpscaleImage motion;
    // R8 unorm at the render size, or image VK_NULL_HANDLE: 1 where something moved on its own
    // (shaders/dlss_mask.comp), where the upscaler should take the current frame's colour over its history.
    VkUpscaleImage mask;
    VkUpscaleImage output;   // RGBA16F at the output size, written by the upscaler
    float jitter[2];         // the offset the scene's viewports took this frame, render pixels, x right and y down
    int reset;               // no usable history: a new feature or scene view, or a frame without motion vectors
    float frame_ms;          // since the last evaluation; 16.67 when unknown or over 100 ms
    // From the scene camera's projection this frame (vk_upscale.c vk_upscale_draw): the near and far plane distances
    // (far FLT_MAX for an infinite projection) and the vertical field of view in radians; all 0 when unknown.
    float cam_near, cam_far, cam_fov_y;
} VkUpscaleEval;

typedef struct {
    const char *name;    // the upscaler setting's value and the log lines' prefix: "dlss"
    const char *title;   // the upscaler in log sentences: "DLSS"
    // Before vkCreateInstance and vkCreateDevice (vk_device.c), only for the backend the setting named at start:
    // extensions join the lists (room for max names; a device extension the device lacks is left out), feature
    // structures join the chain at *tail (the driver fills it and the device enables what it reports). NULL: none.
    void (*instance_exts)(const char **ext, uint32_t *n, uint32_t max);
    void (*device_exts)(const VkExtensionProperties *have, uint32_t nhave, const char **ext, uint32_t *n, uint32_t max);
    void (*device_features)(const VkExtensionProperties *have, uint32_t nhave, void ***tail);
    void (*init)(void);       // after the device exists
    int (*available)(void);   // after init: the upscaler can run on this device
    UiTextId (*why_off)(void);   // after init, while it cannot run or after it failed: the reason for the menu
    // A feature for the sizes, recorded into cb (the recorder thread has made every call before). 1 on success; on
    // failure 0 after vk_upscale_fail. The quality mode follows from the ratio of w to ow.
    int (*create)(VkCommandBuffer cb, const VkUpscaleSize *s, void **feat);
    void (*release)(void *feat);   // the device is idle
    // Records the upscaler into cb (as create). 1 on success, else 0 after vk_upscale_fail.
    int (*evaluate)(VkCommandBuffer cb, void *feat, const VkUpscaleEval *in);
    const char *(*mode)(uint32_t w, uint32_t ow);   // the overlay's name for the mode at that ratio: "DLAA", "Quality"
    int wants_r32_depth;   // 1: mv_pass also writes an R32F colour copy of depth into VkUpscaleEval.depth_r32
} VkUpscaler;

// what failed and the library's result code: logged, and the upscaler is off for the rest of the run
void vk_upscale_fail(const char *what, int code);

extern const VkUpscaler vk_upscaler_dlss;   // vk_dlss.c: NVIDIA DLSS through the driver's NGX core
extern const VkUpscaler vk_upscaler_fsr4;   // vk_ffx.c: AMD FSR 4 through the FidelityFX API
extern const VkUpscaler vk_upscaler_fsr3;   // vk_ffx.c: AMD FSR 3.1 through the FidelityFX API
