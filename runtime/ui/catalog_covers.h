// The mod catalog's cover pictures, on the cards (the mod.json card's "cover"; rules in mod_catalog_media.h). A picture is
// read, checked against the limits, decoded (PNG or JPEG, stb_image, runtime/third_party/stb), scaled down to the size it is
// shown at and uploaded on the catalog's own picture thread; the menu's thread only hands the finished texture to ImGui. A
// picture that can't be read, or one past a limit that skips it, leaves the card on its drawn pattern. The calls below are
// for the menu thread.
//
// Memory: a cover is kept at most 640 x 360 (0.9 MB of texture), and at most kCovers of them are held, about 37 MB at the
// very most; they go a few seconds after the window closes, or when a newer card needs the room (the one unused longest goes).
#pragma once
#include <stdint.h>
#include <vulkan/vulkan.h>

#include "imgui.h"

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
// The cover at path (an absolute file path, or what cat_picture_path gives for a picture of the library), asking the picture
// thread for it when it is not held yet: the first frames after that get a texture of 0. "" or NULL: none.
CatCover catalog_cover(const char *path);
