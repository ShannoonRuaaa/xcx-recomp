// The catalog's pieces about saves that need a mod (ui/catalog_saves.h).
#include "ui/catalog_saves.h"

#include <math.h>

#include "imgui.h"

#include "ui/catalog_kit.h"
#include "ui/menu_look.h"

extern "C" {
#include "ui_text.h"
}

namespace catsaves {

static float px(float v, float scale) { return roundf(v * scale); }

// A text on a dark plate with an amber bar at its left, across the space left (the look of the page's "If you turn it
// off" sentence).
static void note_plate(const char *text, float scale) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float w = ImGui::GetContentRegionAvail().x, bar = px(4, scale), pad = px(14, scale), F = ImGui::GetFontSize();
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const float wrap = w - bar - pad * 2;
    const float h = look::draw_wrapped(NULL, a, wrap, F, 0, text) + px(10, scale) * 2;
    dl->AddRectFilled(a, ImVec2(a.x + w, a.y + h), IM_COL32(20, 25, 37, 255));
    dl->AddRectFilled(a, ImVec2(a.x + bar, a.y + h), kit::kHealthNote);
    look::draw_wrapped(dl, ImVec2(a.x + bar + pad, a.y + px(10, scale)), wrap, F, look::kText, text);
    ImGui::Dummy(ImVec2(w, h + px(4, scale)));
}

void ask_body(const CatSavesAsk &a, int main, float scale) {
    enum { SHOWN = 3 };   // sentences in full: more would push the answers off a 1280x800 screen
    const bool alone = a.says_count == 1 && a.says[0] == main;
    for (int i = 0; i < a.says_count && i < SHOWN; i++) {
        const CatRow *r = cat_row(a.says[i]);
        const char *s = cat_saves_sentence(r);
        if (!s) continue;
        if (!alone) kit::centered(r->name, look::kLabel);
        note_plate(s, scale);
        ImGui::Spacing();
    }
    if (a.says_count > SHOWN) {   // the rest by name: every mod is said, whatever the count
        kit::centered(menu_text(UI_CAT_SN_MORE), look::kLabel);
        kit::names_line(a.says + SHOWN, NULL, a.says_count - SHOWN);
        ImGui::Spacing();
    }
    if (a.saves) {
        char t[600];
        cat_saves_line(a.saves, a.mods, t, sizeof t);
        note_plate(t, scale);
        ImGui::Spacing();
    }
}

void wary_cursor(const CatSavesAsk &a) {
    static bool was;   // one box is up at a time
    static int frame;
    if (ImGui::GetFrameCount() != frame + 1) was = false;   // another box, or this one had no such answer
    frame = ImGui::GetFrameCount();
    const bool now = a.saves > 0;
    if (now && !was && !ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere(-1);
    was = now;
}

}   // namespace catsaves
