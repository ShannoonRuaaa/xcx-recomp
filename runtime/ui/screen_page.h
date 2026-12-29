// A page a mod opened from the game's menu (runtime/mod_screen.h), drawn in the look of the game's own menu pages: the backdrop with its
// lines, the bar of buttons, windows, popups and the cursor are the game's part, what stands in them is the mod's.
#pragma once
#include "imgui.h"
#include "../wasm_page.h"

// The size a text of the mod takes, in the page's pixels (a WasmPageMeasure). The font of the frame being drawn.
float screen_page_measure(void *, int what, const char *text, uint32_t len, float size, float w, float line);
typedef void (*ScreenPageLeftOut)(const char *why);
// The page over a picture W x H: 16:9 in its middle, the backdrop over all of it.
void screen_page_draw(ImDrawList *dl, ImFont *font, const WasmPage *page, float W, float H, float alpha, uint64_t now_ms, WasmPageName name, ScreenPageLeftOut left_out);
// Whose names screen_page_measure fills in, and the scale its font is measured at: before the mod is asked.
void screen_page_begin(ImFont *font, float W, float H, WasmPageName name);
