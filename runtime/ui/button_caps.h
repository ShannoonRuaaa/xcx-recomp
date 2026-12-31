// The player's own button icons (input_glyphs.h: the Controls tab's Button Icon Type and Button Appearance, their controller
// and bindings) for the caps of the F1 menu's hints: menu_look.cpp's cap asks here before it draws a plain one.
#pragma once
#include "imgui.h"

// Draws the icon of the button a hint names ("A", "LB", "ZR", "View", "Up/Down", "RS"; "RSV": the right stick up and down)
// into [a, b]; dl NULL: only says whether there is one. False while the keyboard was used last (the menu's keys are its own,
// not the bound ones) and for any other name.
bool button_cap_draw(ImDrawList *dl, const char *name, ImVec2 a, ImVec2 b);
