// A mod's box on the field: the shapes the draw of a WebAssembly mod gave (runtime/wasm_mod.h), checked and drawn.
#pragma once
#include <stdint.h>
#include "imgui.h"
#include "../wasm_draw.h"

typedef void (*ModBoxLeftOut)(int mod, const char *why);

// The box with its right end at `right`. left_out is told why a shape, or the whole box, is not drawn; mod: what it and name are given. name: a {name} in a text. u: pixels a 720p pixel is.
// numerals: the font of the game's own numbers (ui/game_font.h), NULL without one; a text it lacks a character of is drawn in font.
// (It has Latin and Cyrillic from the menu's own font beside the game's digits, game_font_add, so that is a text in another script.)
void mod_box_draw(ImDrawList *dl, const WasmBox *box, const WasmShape *shapes, int n, float right, float top, float u, ImFont *font,
                  ImFont *numerals, uint64_t now_ms, WasmDrawName name, ModBoxLeftOut left_out, int mod);
