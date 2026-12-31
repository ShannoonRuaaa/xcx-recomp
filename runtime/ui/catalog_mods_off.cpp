// The box, the line and the question of a start without mods: see ui/catalog_mods_off.h.
#include <math.h>
#include <stdio.h>

#include "imgui.h"
#include "imgui_internal.h"   // NavCursorVisible

#include "ui/catalog_kit.h"
#include "ui/catalog_mods_off.h"
#include "ui/menu_look.h"

extern "C" {
#include "mod_boot.h"
#include "mod_catalog_restart.h"
#include "mod_safestart.h"
#include "romfs_mods.h"
#include "ui_text.h"
}

static float px(float v, float scale) { return roundf(v * scale); }

static bool g_focus;    // the next choice drawn takes the cursor
static bool g_failed;   // "Restart with mods" could not start the game again

bool catalog_mods_off_draw(float scale, bool *close) {
    *close = false;
    int why;
    if (!mod_boot_box(&why)) return false;
    const char *id = "##mods_off";
    if (!ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id), g_focus = true;   // again after the menu was closed
    if (!kit::box_begin(id, 820, scale)) return true;
    kit::centered(menu_text(UI_CAT_RESCUE_TITLE), look::kLabel);
    kit::rule(scale);
    kit::centered(menu_text(g_failed ? UI_CAT_RESCUE_FAILED
                               : why == MOD_BOOT_KEY     ? UI_CAT_RESCUE_BY_KEY
                               : why == MOD_BOOT_CRASHES ? UI_CAT_RESCUE_SAFE_BY_CRASHES : UI_CAT_RESCUE_NONE), look::kText);
    ImGui::Dummy(ImVec2(0, px(6, scale)));
    kit::centered(menu_text(UI_CAT_RESCUE_KEPT), kit::kDim);
    ImGui::Dummy(ImVec2(0, px(18, scale)));
    // the cursor belongs in the box, on the answer that changes nothing (as ui/catalog_safestart.cpp first_choice)
    ImGuiContext &g = *ImGui::GetCurrentContext();
    if (g_focus || !g.NavId || g.NavWindow != ImGui::GetCurrentWindow()) {
        ImGui::SetKeyboardFocusHere();
        g.NavCursorVisible = true;
        g_focus = false;
    }
    const bool play = kit::choice(menu_text(UI_CAT_RESCUE_PLAY), scale, true);
    if (play || kit::cancelled()) {
        *close = true;
    } else if (kit::choice(menu_text(UI_CAT_RESCUE_WITH), scale, false)) {
        if (mod_boot_restart(0)) *close = true;
        else g_failed = g_focus = true;
    }
    if (*close) {
        mod_boot_box_answered();
        ImGui::CloseCurrentPopup();
    }
    kit::box_end();
    return true;
}

// ---- the restart, and its question while a save is loaded
#define ASK_ID "##mods_off_ask"
static bool g_ask;        // open the question at the next draw
static int g_ask_into;    // what it restarts into (mod_catalog_restart.h cat_restart_into)

void catalog_mods_off_restart(int into) {
    g_ask_into = into;
    if (romfs_game_in_world()) g_ask = true;
    else cat_restart_now_into(g_ask_into);
}

void catalog_mods_off_ask_draw(float scale) {
    if (g_ask) ImGui::OpenPopup(ASK_ID), g_ask = false;
    if (!kit::box_begin(ASK_ID, 760, scale)) return;
    kit::centered(menu_text(UI_CAT_RESTART_ASK), look::kText);
    kit::rule(scale);
    kit::centered(menu_text(UI_CAT_RESTART_ASK_WHY), kit::kDim);
    ImGui::Dummy(ImVec2(0, px(14, scale)));
    const bool after = kit::choice(menu_text(UI_CAT_RESTART_AFTER_SAVE), scale, true);
    const bool now = kit::choice(menu_text(UI_CAT_RESTART_WITHOUT), scale, false);
    const bool cancel = kit::choice(menu_text(UI_MODS_RESTART_NO), scale, false) || kit::cancelled();
    if (after) cat_restart_after_save_into(g_ask_into);
    else if (now) cat_restart_now_into(g_ask_into);
    if (after || now || cancel) ImGui::CloseCurrentPopup();
    kit::box_end();
}

// ---- the line
bool catalog_mods_off_bar(float scale, bool restart, bool cursor) {
    if (!mod_boot_without_mods()) return false;
    const int state = cat_restart_state();
    const bool waits = state == CAT_RESTART_WAIT_SAVE, failed = g_failed || state == CAT_RESTART_FAILED;
    const char *line = menu_text(state == CAT_RESTART_STARTED ? UI_CAT_RESTART_STARTING
                                 : waits                      ? UI_CAT_RESTART_WAITING
                                 : failed                     ? UI_CAT_RESCUE_FAILED : UI_CAT_RESCUE_LINE);
    const char *label = state == CAT_RESTART_STARTED || mod_boot_shared() ? NULL : menu_text(waits ? UI_CAT_RESTART_DONT : UI_CAT_RESCUE_WITH);
    const float w = ImGui::GetContentRegionAvail().x, pad_x = px(18, scale), bh = ImGui::GetFrameHeight();
    const float bw = label ? kit::bar_button_width(label, scale) : 0;
    // the line wraps in the space left of the button, and the bar grows with it
    const float tw = w - pad_x * 2 - (label ? bw + px(8, scale) : 0);
    const ImVec2 ts = ImGui::CalcTextSize(line, NULL, false, tw);
    const float h = fmaxf(roundf(bh * 1.5f), ts.y + px(20, scale));
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
    const float cy = (a.y + b.y) * 0.5f;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    look::plate(dl, a, b, px(10, scale), look::kPlate);
    dl->AddRectFilled(a, ImVec2(a.x + px(5, scale), b.y), kit::kHealthNote);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(a.x + pad_x, roundf(cy - ts.y * 0.5f)), failed ? kit::kHealthBlocked : kit::kHealthNote,
                line, NULL, tw);
    if (label) {
        const ImVec2 ba(b.x - px(8, scale) - bw, roundf(cy - bh * 0.5f)), bb(ba.x + bw, ba.y + bh);
        char id[160];   // labeled with the English text, for scripted presses; the id fixed
        snprintf(id, sizeof id, "%s###mods_off_with", ui_text(waits ? UI_CAT_RESTART_DONT : UI_CAT_RESCUE_WITH));
        const bool pressed = kit::bar_button(id, label, ba, bb, scale, false);
        if (cursor) ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
        if (pressed || (restart && !waits)) {
            if (waits) cat_restart_cancel();
            else catalog_mods_off_restart(MOD_WISH_WITH);
        }
    }
    ImGui::SetCursorScreenPos(a);
    ImGui::Dummy(ImVec2(w, h + px(6, scale)));
    catalog_mods_off_ask_draw(scale);
    return true;
}

// ---- the rows
// Labeled with the English text, for scripted presses.
static bool row(UiTextId text, const char *id, float scale) {
    char label[160];
    snprintf(label, sizeof label, "%s###%s", ui_text(text), id);
    return kit::link_row(label, menu_text(text), look::kText, scale) && cat_restart_state() != CAT_RESTART_STARTED;
}

// Why there is nothing to go back to, with OK.
#define SAME_ID "##mods_off_same"
static UiTextId g_same;
static void same_draw(float scale) {
    if (!kit::box_begin(SAME_ID, 760, scale)) return;
    kit::centered(menu_text(UI_CAT_RESCUE_BACK), look::kLabel);
    kit::rule(scale);
    kit::centered(menu_text(g_same), look::kText);
    ImGui::Dummy(ImVec2(0, px(14, scale)));
    if (kit::choice(menu_text(UI_CAT_SAFE_OK), scale, true) || kit::cancelled()) ImGui::CloseCurrentPopup();
    kit::box_end();
}

void catalog_mods_off_row(float scale) {
    const bool shared = mod_boot_shared();   // grayed out: the first copy of the game has these
    ImGui::BeginDisabled(shared);
    if (row(UI_CAT_RESCUE_BACK, "mods_off_back", scale)) {
        const int good = mod_safestart_good();
        if (good == SAFESTART_GOOD_OTHER) {
            catalog_mods_off_restart(MOD_WISH_GOOD);
        } else {
            g_same = good == SAFESTART_GOOD_SAME ? UI_CAT_RESCUE_BACK_SAME : UI_CAT_RESCUE_BACK_NONE;
            ImGui::OpenPopup(SAME_ID);
        }
    }
    same_draw(scale);
    if (!mod_boot_without_mods()) {
        if (row(UI_CAT_RESCUE_WITHOUT, "mods_off_without", scale)) catalog_mods_off_restart(MOD_WISH_WITHOUT);
        if (cat_restart_state() == CAT_RESTART_FAILED && cat_restart_into() > 0) {   // the line of a start without mods says so itself
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(kit::kHealthBlocked));
            ImGui::TextWrapped("%s", menu_text(UI_MODS_RESTART_FAILED));
            ImGui::PopStyleColor();
        }
        catalog_mods_off_ask_draw(scale);
    }
    ImGui::EndDisabled();
}
