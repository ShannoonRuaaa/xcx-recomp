// The box before an install replaces a mod folder: see ui/catalog_replace.h.
#include <math.h>
#include <stdio.h>

#include "imgui.h"
#include "imgui_internal.h"   // NavCursorVisible

#include "ui/catalog_kit.h"
#include "ui/catalog_replace.h"
#include "ui/menu_look.h"

extern "C" {
#include "mod_library.h"
#include "ui_text.h"
}

static float px(float v, float scale) { return roundf(v * scale); }

bool catalog_replace_draw(float scale) {
    static bool fresh;   // the box is new: Cancel takes the cursor
    ModLibAsk q;
    if (!modlib_ask(&q)) return false;
    const char *id = "##mod_replace";
    if (!ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id), fresh = true;   // again after the menu was closed
    if (!kit::box_begin(id, 820, scale)) return true;
    char line[600];
    snprintf(line, sizeof line, menu_text(UI_CAT_COPY_TITLE), q.name, q.version);
    kit::centered(line, look::kLabel);
    kit::rule(scale);
    const UiTextId why = q.why == MODLIB_ASK_OTHER ? (q.old_author[0] ? UI_CAT_COPY_OTHER : UI_CAT_COPY_OTHER_NOBODY)
                         : q.why == MODLIB_ASK_HAND    ? UI_CAT_COPY_HAND
                         : q.why == MODLIB_ASK_CHANGED ? UI_CAT_COPY_CHANGED
                                                       : UI_CAT_COPY_UNKNOWN;
    snprintf(line, sizeof line, menu_text(why), q.old_name, q.old_author);
    kit::centered(line, look::kText);
    ImGui::Dummy(ImVec2(0, px(6, scale)));
    kit::centered(menu_text(UI_CAT_COPY_KEPT), kit::kDim);
    ImGui::Dummy(ImVec2(0, px(18, scale)));
    const bool replace = kit::choice(menu_text(UI_CAT_COPY_REPLACE), scale, false);
    ImGui::Dummy(ImVec2(0, px(4, scale)));
    // the cursor belongs in the box, and on the answer that changes nothing
    ImGuiContext &g = *ImGui::GetCurrentContext();
    if (fresh || !g.NavId || g.NavWindow != ImGui::GetCurrentWindow()) {
        ImGui::SetKeyboardFocusHere();
        g.NavCursorVisible = true;
        fresh = false;
    }
    const bool cancel = kit::choice(menu_text(UI_CAT_NO), scale, true) || kit::cancelled();
    if (replace || cancel) {
        modlib_answer(replace && !cancel);
        ImGui::CloseCurrentPopup();
    }
    kit::box_end();
    return true;
}
