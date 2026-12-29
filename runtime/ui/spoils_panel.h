// The Battle spoils panel (ui/spoils_panel.cpp): what Streamlined took after a fight, low in the middle of the picture.
#pragma once
#include <vulkan/vulkan.h>
#include "imgui.h"

// The panel's fonts in the overlay's atlas: the characters of the game's names its main font lacks, merged into it, and
// the game's own numerals as a font of their own (ui/game_font.cpp; Roboto's digits when the game file can't be read).
// Call after the atlas's main font (latin: its file, ranges: its ranges), last before the atlas is uploaded.
void spoils_panel_font(ImFontAtlas *fa, float px, const void *latin, int latin_size, const ImWchar *ranges);
ImFont *spoils_panel_numerals(void);   // the numerals, which mods' boxes use too; NULL when nobody needs them or they can't be read
// Descriptor sets the panel's textures need (its frame's pieces, ui/ui_pieces.h); registers them, so call it before
// ImGui's Vulkan back end is made and add the result to its DescriptorPoolSize.
int spoils_panel_pool_need(void);
// The game's item icons (ui/game_font.cpp) and the frame's pieces as textures of the overlay's: after ImGui's Vulkan
// back end is up, and down after the queue is idle, before the back end goes. format: the one the overlay draws into.
void spoils_panel_up(VkPhysicalDevice phys, VkDevice dev, VkQueue q, uint32_t queue_family, VkFormat format);
void spoils_panel_tiles(void);                // the player's button icons (ui/button_tiles.h), for a mod's page: once, before a frame is recorded
void spoils_panel_down(VkDevice dev);
bool spoils_panel_font_old(void);             // the atlas lacks characters of the game's names, or numerals that are needed now
bool spoils_panel_icons(void);                // the game's icon sheets (game_font.h) for another window, also with Battle spoils at Original
bool spoils_panel_live(void);                 // a list is up, or about to be
void spoils_panel_draw(int w, int h, bool behind);   // into the picture, w x h; behind the menu while that is open
