// menu_pad_last for the checks that draw the mod catalog without the menu (runtime/ui/menu.cpp keeps it from the window's events
// and the pad): the check calls menu_pad_frame after each ImGui::NewFrame, whatever it draws.
#pragma once
static bool menu_pad_was;
extern "C" int menu_pad_last(void) { return menu_pad_was; }
static void menu_pad_frame() {
    for (int k = ImGuiKey_GamepadStart; k <= ImGuiKey_GamepadR3; k++)
        if (ImGui::IsKeyPressed((ImGuiKey)k, false)) menu_pad_was = true;
    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_GamepadStart; k++)   // any key, as the menu counts them (EV_KEY)
        if (ImGui::IsKeyPressed((ImGuiKey)k, false)) menu_pad_was = false;
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) menu_pad_was = false;
}
