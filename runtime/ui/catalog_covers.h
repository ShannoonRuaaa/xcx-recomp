// The mod catalog's pictures: covers on the cards and the mod page's gallery (the mod.json card's "cover" and
// "gallery"; rules in mod_catalog_media.h). A picture is read, checked against the limits, decoded (PNG or JPEG,
// stb_image, runtime/third_party/stb), scaled down to the size it is shown at and uploaded on the catalog's own picture
// thread; the menu's thread only hands the finished texture to ImGui. A picture that can't be read, or one past a
// limit that skips it, leaves the card on its drawn pattern. The calls below are for the menu thread.
//
// Memory: a cover is kept at most 640 x 360 (0.9 MB of texture), a gallery picture at most 1280 x 720 (3.7 MB). At most
// kCovers covers and kGallery gallery pictures are held, about 37 + 33 = 70 MB at the very most; gallery pictures go a
// few frames after the page stops drawing them, covers a few seconds after the window closes or when a newer card needs
// the room (the one unused longest goes).
#pragma once
#include <stdint.h>
#include <vulkan/vulkan.h>

#include "imgui.h"
#include "mod_catalog_media.h"

// Descriptor sets the pictures may take from ImGui's pool (add to DescriptorPoolSize before its init).
int catalog_covers_pool_need(void);
// After ImGui_ImplVulkan_Init: the device and queue uploads go through; starts the picture thread.
void catalog_covers_up(VkPhysicalDevice phys, VkDevice dev, VkQueue q, uint32_t queue_family);
// After the queue is idle, before ImGui_ImplVulkan_Shutdown: stops the picture thread; every texture goes.
void catalog_covers_down(VkDevice dev);
// Once a menu frame, whether the catalog is open or not: finished pictures become textures, unused ones go. Cheap
// when nothing is held.
void catalog_covers_frame(void);

struct CatCover {
    ImTextureID tex;   // 0: none (yet), draw the pattern
    ImVec2 uv0, uv1;   // the picture cut to 16:9 around its middle
    bool settled;      // nothing more is on its way: the picture is here, or there is none
};
// The picture at path (an absolute file path, or what cat_picture_path gives for a picture of the library) at the size of
// kind (CAT_PIC_COVER: a card; CAT_PIC_GALLERY: the mod page; CAT_PIC_SHELF: a collection), asking the picture thread for it when it is not held yet: the
// first frames after that get a texture of 0. "" or NULL: none.
CatCover catalog_picture(const char *path, int kind);
static inline CatCover catalog_cover(const char *path) { return catalog_picture(path, CAT_PIC_COVER); }
// Ask for a picture that is not on screen yet (the gallery's next), so it is there when it comes.
void catalog_picture_ahead(const char *path, int kind);
// What the loader had to say about the picture at path, held or skipped (past a limit, unreadable), "" when nothing.
// For the author's view of the mod page; the log has the same line.
const char *catalog_picture_note(const char *path);
