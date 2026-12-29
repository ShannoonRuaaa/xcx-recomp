// How the F1 menu's Dear ImGui context takes the keyboard and the pad: set once, right after CreateContext (menu.cpp,
// tests/menu_keys_check.cpp).
#pragma once
#include "imgui.h"
#include "imgui_internal.h"

static inline void menu_nav_setup(void) {
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    GImGui->ConfigNavWindowingKeyNext = GImGui->ConfigNavWindowingKeyPrev = 0;   // no list of windows on Ctrl+Tab
    // The pad's left face button (Dear ImGui's menu button) starts a "toggle" without naming a key. The next arrow,
    // Enter, Space or Esc on the keyboard made Dear ImGui look up that missing key, and its assert ended the game. With
    // a real key there, the toggle just ends. Dear ImGui fixed this itself later (its #8525): with that version this
    // line can go.
    ImGui::GetCurrentContext()->NavWindowingToggleKey = ImGuiKey_LeftAlt;
}
