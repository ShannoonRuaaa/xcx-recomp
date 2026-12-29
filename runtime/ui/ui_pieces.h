// UI pieces (pictures) for our overlays, drawn the way the game draws its own UI pieces:
// - a piece's color on screen is texel x color (the layout node's color; white leaves the picture as painted), in the
//   8-bit gamma-encoded target, sampled bilinearly from the full-size picture only (the game's UI sampler uses no
//   smaller copies);
// - UI_BLEND_ALPHA lays it over what is there by its alpha; UI_BLEND_ADD (the layouts' blend_type 1: frames, lines,
//   emblems) adds rgb x alpha to what is there and darkens nothing. The game does not brighten those pieces: they are
//   painted dim and read as pale lines only because they add light over the darkened scene.
// A picture is one texture, or three that stretch sideways (left end, right end, middle; the ends keep their shape).
// Pictures are our own PNG files (straight alpha, 8 bits a channel), painted by tools/ui_paint and built into the exe
// (ui_pieces_builtin.inc): <name>.png for one picture, <name>_l.png, <name>_r.png and <name>_m.png for a stretching
// one. A file of the same name in the folder XCX_UI_PIECES names (ui_pieces_dir) is read instead. Register every
// picture before ui_pieces_up, which loads all of them in one upload.
#pragma once
#include <stdint.h>
#include <vulkan/vulkan.h>
#include "imgui.h"

enum UiBlend { UI_BLEND_ALPHA = 0, UI_BLEND_ADD = 1 };

// Register a picture; its handle (also when already registered), -1 when the table is full. Loaded by ui_pieces_up.
int ui_pic_png(const char *name);    // <name>.png (or _l, _r, _m), built in or from the pieces folder
// mods/<mod>/art/<name>.png (or _l, _r, _m), a piece of a feature's own artwork (docs/mod-folders.md); registered as
// "<mod>/<name>". Like the others: before the overlay is set up, whether the mod is on or not. A picture that is missing or
// can't be read draws nothing; -1 for a name that isn't [a-z0-9_-].
int ui_pic_mod(const char *mod, const char *name);
// A picture our code makes: make() returns w x h straight-alpha RGBA8 texels from malloc (NULL: none), called by ui_pieces_up.
int ui_pic_made(const char *name, uint8_t *(*make)(uint32_t *w, uint32_t *h));
void ui_pic_want(int pic);   // a made one is only made after this, at the next ui_pieces_up
// The folder that may override the built-in PNG pieces, for trying new ones: XCX_UI_PIECES (environment only), or NULL.
const char *ui_pieces_dir(void);

// Descriptor sets the registered pictures need (one a texture); add to ImGui's DescriptorPoolSize before its init.
int ui_pieces_pool_need(void);
// Loads every registered picture not loaded yet, in one upload; how many pictures are usable. target_format: the
// format the overlay draws into (the additive pipeline is made for it).
int ui_pieces_up(VkPhysicalDevice phys, VkDevice dev, VkQueue q, uint32_t queue_family, VkFormat target_format);
void ui_pieces_down(VkDevice dev);   // after the queue is idle, before ImGui_ImplVulkan_Shutdown; forgets registrations

int ui_pic_pieces(int pic);                          // textures in the picture: 0 (not loaded), 1 or 3
const char *ui_pic_name(int pic);                    // its file name without the ending, "<mod>/<name>" for a mod's; "" for none
int ui_pic_size(int pic, int piece, int *w, int *h); // texture size in texels; 0 when missing

// One texture of a picture over [p0, p1] with uv0..uv1. A p1 left of (or above) p0 mirrors it. 0 when missing.
int ui_pic_piece(ImDrawList *dl, int pic, int piece, ImVec2 p0, ImVec2 p1, ImU32 col, int blend,
                 ImVec2 uv0 = ImVec2(0, 0), ImVec2 uv1 = ImVec2(1, 1));
// The whole picture over [p0, p1]: one texture stretched, or three: the ends at their shape for the height, the middle
// stretched between (ends shrunk alike when the width is too small). Mirrored as ui_pic_piece. 0 when missing.

// The color a layout node gives (RGBA bytes as stored) as an ImU32.
