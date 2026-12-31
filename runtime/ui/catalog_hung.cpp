// The question after a start that hung: see ui/catalog_hung.h.
#include <math.h>

#include "imgui.h"
#include "imgui_internal.h"   // NavCursorVisible

#include "ui/catalog_hung.h"
#include "ui/catalog_kit.h"
#include "ui/menu_look.h"

extern "C" {
#include "mod_boot.h"
#include "ui_text.h"
}

void catalog_hung_draw(float scale) {
    const char *id = "##start_hung";
    if (!ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id);
    if (!kit::box_begin(id, 820, scale)) return;
    kit::centered(menu_text(UI_CAT_HUNG_TITLE), look::kLabel);
    kit::rule(scale);
    kit::centered(menu_text(UI_CAT_HUNG_WHAT), look::kText);
    ImGui::Dummy(ImVec2(0, roundf(6 * scale)));
    kit::centered(menu_text(UI_CAT_HUNG_WHY), kit::kDim);
    ImGui::Dummy(ImVec2(0, roundf(18 * scale)));
    ImGuiContext &g = *ImGui::GetCurrentContext();   // the cursor belongs in the box (as ui/catalog_mods_off.cpp)
    if (!g.NavId || g.NavWindow != ImGui::GetCurrentWindow()) {
        ImGui::SetKeyboardFocusHere();
        g.NavCursorVisible = true;
    }
    if (kit::choice(menu_text(UI_CAT_HUNG_USUAL), scale, true) || kit::cancelled()) mod_boot_answer(0);
    else if (kit::choice(menu_text(UI_CAT_HUNG_WITHOUT), scale, false)) mod_boot_answer(1);
    if (!mod_boot_asks()) ImGui::CloseCurrentPopup();
    kit::box_end();
}
