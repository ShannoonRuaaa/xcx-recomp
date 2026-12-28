// The game's own numeral font and item icon sheet for our overlays (the Battle spoils panel, and the numerals in mods' boxes), read from the player's
// game files at start (ui/font/numeric.wifnt, ui/image/icon_item.wilay); nothing of them ships with the port. The file
// formats are described at the top of game_font.cpp.
#pragma once
#include <stdint.h>
#include <vulkan/vulkan.h>
#include "imgui.h"

// ---- the numeral font, glyphs in the menu's own atlas (so drawing it costs what any ImGui text costs)
// Adds a font of px pixels to fa: Roboto's glyphs in ranges, over them the game font's as custom rects. NULL when the
// game file can't be read or parsed; then nothing is added and the caller keeps Roboto. Call before the atlas is built.
ImFont *game_font_add(ImFontAtlas *fa, float px, const void *roboto_ttf, int roboto_size, const ImWchar *ranges);
// After fa->Build(): draws the glyphs into the atlas's alpha pixels (from the game's distance field). Frees what
// game_font_add kept. Safe to call when game_font_add returned NULL.
void game_font_bake(ImFontAtlas *fa);

// ---- the game's item icon sheet (a BC7 texture of cells), its own Vulkan image
enum { GAME_SHEET_ITEMS, GAME_SHEETS };   // ui/image/icon_item.wilay (10 x 13 of 36 x 36 px)
// Loads the sheet and makes its image and ImGui texture; how many loaded (the draw calls do nothing for others).
int game_icons_up(VkPhysicalDevice phys, VkDevice dev, VkQueue q, uint32_t queue_family);
void game_icons_down(VkDevice dev);   // after the queue is idle, before ImGui_ImplVulkan_Shutdown
int game_icons_count(int sheet);      // cells in the sheet, 0 when it isn't loaded
// Draws cell id of a sheet into [p0, p1] tinted by col. 0 when there is no such cell.
int game_icon_draw(ImDrawList *dl, int sheet, int id, ImVec2 p0, ImVec2 p1, ImU32 col);
