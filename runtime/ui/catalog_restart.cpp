// The mod catalog's restart bar (catalog_restart.h).
#include "ui/catalog_restart.h"

#include <math.h>
#include <stdio.h>

#include "imgui.h"
#include "imgui_internal.h"   // NavCursorVisible, SetFocusID, NavInitWindow

#include "ui/catalog_kit.h"
#include "ui/catalog_mods_off.h"
#include "ui/menu_look.h"

extern "C" {
#include "mod_boot.h"
#include "mod_catalog.h"
#include "mod_catalog_restart.h"
#include "mod_catalog_source.h"   // cat_load_order_waits
#include "romfs_mods.h"
#include "ui_plural.h"
#include "ui_text.h"
}

extern "C" void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static float px(float v, float scale) { return roundf(v * scale); }

#define ASK_ID "##cat_restart_ask"

// The question when a save is loaded: Restart after the next save (where the cursor starts), Restart without saving,
// Cancel. B or Esc is Cancel.
static void ask_draw(float scale) {
    if (!kit::box_begin(ASK_ID, 760, scale)) return;
    kit::centered(menu_text(UI_CAT_RESTART_ASK), look::kText);
    kit::rule(scale);
    kit::centered(menu_text(UI_CAT_RESTART_ASK_WHY), kit::kDim);
    ImGui::Dummy(ImVec2(0, px(14, scale)));
    const bool after = kit::choice(menu_text(UI_CAT_RESTART_AFTER_SAVE), scale, true, 420);
    const bool now = kit::choice(menu_text(UI_CAT_RESTART_WITHOUT), scale, false, 420);
    const bool cancel = kit::choice(menu_text(UI_MODS_RESTART_NO), scale, false, 420) || kit::cancelled();
    if (after) cat_restart_after_save();
    else if (now) cat_restart_now();
    if (after || now || cancel) {
        if (cancel) rt_log("catalog: restart question canceled");
        ImGui::CloseCurrentPopup();
    }
    kit::box_end();
}

static bool g_request;     // catalog_restart_request: the button pressed from elsewhere
void catalog_restart_request(void) { g_request = true; }

static bool g_cursor;      // the bar's button takes the cursor at this draw
static ImGuiID g_button;   // the button's id at its last draw

static bool bar_draw(float scale) {
    if (catalog_mods_off_bar(scale, g_request, g_cursor)) {   // a start without mods: its line stands here, whatever waits
        g_request = false;
        return true;
    }
    enum { NAMES = 4 };
    int rows[NAMES];
    const int nrows = cat_restart_pending(rows, NAMES);
    // a new load order waits too, as one change; looked at twice a second
    static double order_look;
    static bool order_waits;
    if (ImGui::GetTime() >= order_look) order_waits = cat_load_order_waits() != 0, order_look = ImGui::GetTime() + 0.5;
    const int n = nrows + order_waits;
    int state = cat_restart_state();
    const bool off = cat_restart_into() > 0;   // it goes into a start of its own kind, whether a change waits or not
    if ((state == CAT_RESTART_WAIT_SAVE || state == CAT_RESTART_FAILED) && !n && !off) {   // the changes were all put back: nothing to restart for
        cat_restart_cancel();
        state = cat_restart_state();
    }
    if (!n && state != CAT_RESTART_STARTED && state != CAT_RESTART_WAIT_SAVE) {
        g_request = false;
        return false;
    }
    // a merge of the data tables made ahead for the next start (romfs_mods.h): the restart waits until it is done.
    // Looked at twice a second, only while a data mod waits.
    static double next_look;
    static bool merging;
    bool data = order_waits;
    for (int i = 0; nrows && i < cat_count(); i++) data |= cat_row_waits_for_start(cat_row(i)) && (cat_row(i)->flags & CAT_F_DATA);
    if (!data) merging = false;
    else if (g_request || ImGui::GetTime() >= next_look) merging = romfs_mods_premerge_state() == 1, next_look = ImGui::GetTime() + 0.5;

    const float w = ImGui::GetContentRegionAvail().x, h = roundf(ImGui::GetFrameHeight() * 1.5f);
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    look::plate(dl, a, b, px(10, scale), look::kPlate);
    dl->AddRectFilled(a, ImVec2(a.x + px(5, scale), b.y), kit::kHealthNote);   // the amber of "Next start" badges
    const float cy = (a.y + b.y) * 0.5f, pad_x = px(18, scale);

    // the button at the right, then the line in the space left
    const char *label = state == CAT_RESTART_WAIT_SAVE ? menu_text(UI_CAT_RESTART_DONT)
                        : state == CAT_RESTART_STARTED ? NULL : menu_text(UI_MODS_RESTART);
    float right = b.x - px(8, scale);
    if (label) {
        const float bw = kit::bar_button_width(label, scale), bh = ImGui::GetFrameHeight();
        const ImVec2 ba(right - bw, roundf(cy - bh * 0.5f)), bb(right, ba.y + bh);
        char id[160];   // labeled with what it shows (scripted tests press it by that name: menu.cpp padpress), the id fixed
        snprintf(id, sizeof id, "%s###cat_restart", label);
        const bool asked = g_request && state != CAT_RESTART_WAIT_SAVE && !merging;
        g_request = false;
        const bool pressed = kit::bar_button(id, label, ba, bb, scale, state != CAT_RESTART_WAIT_SAVE && merging);
        g_button = ImGui::GetItemID();
        if (g_cursor) ImGui::SetFocusID(g_button, ImGui::GetCurrentWindow());
        if (pressed || asked) {
            if (state == CAT_RESTART_WAIT_SAVE) cat_restart_cancel();
            else if (romfs_game_in_world()) ImGui::OpenPopup(ASK_ID);   // in the world: ask first
            else cat_restart_now();
        }
        right = ba.x - px(16, scale);
    }
    char line[512];
    ImU32 col = kit::kHealthNote;
    if (state == CAT_RESTART_STARTED) snprintf(line, sizeof line, "%s", menu_text(UI_CAT_RESTART_STARTING));
    else if (state == CAT_RESTART_WAIT_SAVE) snprintf(line, sizeof line, "%s", menu_text(cat_restart_into() == MOD_WISH_WITHOUT ? UI_CAT_RESCUE_WAITING : UI_CAT_RESTART_WAITING));
    else if (state == CAT_RESTART_FAILED) snprintf(line, sizeof line, "%s", menu_text(UI_MODS_RESTART_FAILED)), col = kit::kHealthBlocked;
    else if (merging) snprintf(line, sizeof line, "%s", menu_text(UI_MODS_MERGING));
    else snprintf(line, sizeof line, menu_text(ui_plural_id(menu_lang(), n, UI_CAT_RESTART_BAR_ONE, UI_CAT_RESTART_BAR)), n);
    // what waits, by name, after the line (dim): the first few, then how many more
    char names[400] = "";
    if (state == CAT_RESTART_IDLE || state == CAT_RESTART_FAILED) {
        size_t k = 0;
        for (int i = 0; i < n && i < NAMES - 1 && k < sizeof names - 2; i++)
            k += (size_t)snprintf(names + k, sizeof names - k, "%s%s", i ? ", " : "",
                                  i < nrows ? cat_row(rows[i])->name : menu_text(UI_CAT_TAB_LOAD_ORDER));
        if (n > NAMES - 1 && k < sizeof names - 2) snprintf(names + k, sizeof names - k, menu_text(UI_CAT_RESTART_MORE), n - (NAMES - 1));
    }
    dl->PushClipRect(a, ImVec2(right, b.y), true);
    const ImVec2 ts = ImGui::CalcTextSize(line);
    const float tx = a.x + pad_x, ty = roundf(cy - ts.y * 0.5f);
    dl->AddText(ImVec2(tx, ty), col, line);
    if (names[0]) dl->AddText(ImVec2(tx + ts.x + px(16, scale), ty), kit::kDim, names);
    dl->PopClipRect();
    ImGui::SetCursorScreenPos(a);
    ImGui::Dummy(ImVec2(w, h + px(6, scale)));
    ask_draw(scale);
    return true;
}

// On F1 > Mods the rows that ask for a restart are at the end of a page longer than its panel, and the answer (it waits
// for a save, with Don't restart) is this bar at the top. So when the restart's state changes while the page is open, the
// page goes to its top once, and the cursor to the bar's button. When the button goes, the cursor goes to the page's first item.
bool catalog_restart_bar(float scale, bool page) {
    if (!page) return bar_draw(scale);
    static int seen, frame = -2;
    const int state = cat_restart_state(), now = ImGui::GetFrameCount();
    const bool fresh = state != seen && state != CAT_RESTART_IDLE && frame == now - 1;
    seen = state, frame = now;
    g_cursor = fresh;
    const bool shown = GImGui->NavCursorVisible;
    const bool drew = bar_draw(scale);
    g_cursor = false;
    if (fresh && drew) ImGui::SetScrollY(0);
    if (fresh) GImGui->NavCursorVisible = shown;   // SetFocusID hides it: with a controller the cursor's frame stays, with a mouse there is none
    if (!drew && g_button && GImGui->NavId == g_button) ImGui::NavInitWindow(ImGui::GetCurrentWindow(), true);
    if (!drew) g_button = 0;
    return drew;
}
