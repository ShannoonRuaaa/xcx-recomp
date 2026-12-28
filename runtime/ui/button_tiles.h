// The player's button icons (input_glyphs.h: their controller or keyboard, their bindings, the Controls tab's button icon
// settings) for our ImGui overlays. All tiles sit in one small picture uploaded when the first page opens, so a change of controller or
// binding shows on the next frame.
#pragma once
#include "imgui.h"
extern "C" {
#include "input_glyphs.h"   // SYM_*: the game's buttons, whatever the player has bound to them
}

void button_tiles_register(void);                // overlay set-up, before ui_pieces_up
void button_tiles_want(void);                    // the next ui_pieces_up makes them
// Width of a button's tile drawn h high; 0 when it has none (the Original style, or a binding without a tile): the
// caller then draws its own mark.
float button_tile_width(int symbol, float h);
int button_tile_draw(ImDrawList *dl, int symbol, float cx, float cy, float h, ImU32 tint);   // centered; 0 when it has none
