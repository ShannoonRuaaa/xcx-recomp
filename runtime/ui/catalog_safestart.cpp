// The safe start's box: see ui/catalog_safestart.h.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"   // NavCursorVisible

#include "ui/catalog_kit.h"
#include "ui/catalog_safestart.h"
#include "ui/menu_look.h"

extern "C" {
#include "mod_catalog.h"
#include "mod_catalog_collection_off.h"
#include "mod_catalog_source.h"
#include "mod_safestart.h"
#include "ui_text.h"
}

static float px(float v, float scale) { return roundf(v * scale); }

static UiTextId g_result = UI_TEXT_COUNT;   // after "Put my changes back": its line, until OK
static bool g_focus;                        // the next choice drawn takes the cursor
static bool g_asked;                        // the box is about a setup the player asked for: its heading, also over g_result

// The first answer under the cursor, shown, so A answers it at once: the box opens over no window of the menu's, so
// nothing has put the cursor anywhere yet. Again whenever the
// cursor is not in the box (another window took it, such as a test plan's step box), or A would do nothing: the box is
// modal, so the cursor belongs in it.
static bool first_choice(const char *label, float scale) {
    ImGuiContext &g = *ImGui::GetCurrentContext();
    if (g_focus || !g.NavId || g.NavWindow != ImGui::GetCurrentWindow()) {
        ImGui::SetKeyboardFocusHere();
        g.NavCursorVisible = true;
        g_focus = false;
    }
    return kit::choice(label, scale, true);
}

// As the catalog calls the mod, in the menu's language; as its files do while the catalog has no row of it (yet).
static const char *name_of(const SafeStartNames *w, int i) {
    const CatRow *r = cat_row(cat_find(w->id[i]));
    return r && r->name[0] ? r->name : w->name[i];
}
// "A, B and 3 more" in the menu language, as many names as fit in w; those left out are counted.
static void names(const SafeStartNames *w, float room, char *out, size_t cap) {
    for (int shown = w->count < SAFESTART_SHOWN ? w->count : SAFESTART_SHOWN; shown > 0; shown--) {
        char list[SAFESTART_SHOWN * 100] = "";
        size_t len = 0;
        for (int i = 0; i < shown && len < sizeof list; i++)
            len += (size_t)snprintf(list + len, sizeof list - len, "%s%s", i ? ", " : "", name_of(w, i));
        if (shown < w->count) snprintf(out, cap, menu_text(UI_CAT_SAFE_MORE), list, w->count - shown);
        else snprintf(out, cap, "%s", list);
        if (ImGui::CalcTextSize(out).x <= room) return;
    }
    // one name that is too long by itself: cut by the row's edge
}

// A row of what was put back: the kind at the left, the mods or the word at the right, dim.
static void row(UiTextId kind, const SafeStartNames *mods, const char *word, float scale) {
    if (mods && !mods->count) return;
    const char *label = menu_text(kind);
    const float w = ImGui::GetContentRegionAvail().x, h = px(46, scale), pad = px(15, scale);
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, look::kPlate);
    const ImVec2 ls = ImGui::CalcTextSize(label);
    const float y = roundf(a.y + (h - ls.y) * 0.5f), from = a.x + pad + ls.x + px(24, scale);
    dl->AddText(ImVec2(a.x + pad, y), look::kText, label);
    char text[SAFESTART_SHOWN * 100 + 64] = "";
    if (mods) names(mods, b.x - pad - from, text, sizeof text), word = text;
    dl->PushClipRect(ImVec2(from, a.y), ImVec2(b.x - pad, b.y), true);
    dl->AddText(ImVec2(fmaxf(from, roundf(b.x - pad - ImGui::CalcTextSize(word).x)), y), kit::kDim, word);
    dl->PopClipRect();
    ImGui::Dummy(ImVec2(w, h));
}

bool catalog_safestart_draw(float scale, bool *close) {
    *close = false;
    SafeStartOffer o;
    const bool offer = mod_safestart_offer(&o) != 0;
    if (!offer && g_result == UI_TEXT_COUNT) return false;
    const char *id = "##safe_start";
    if (!ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id), g_focus = true;   // again after the menu was closed
    if (!kit::box_begin(id, 1100, scale)) return true;
    cat_source_install();   // at the title nothing else has turned the list on yet
    cat_refresh();   // the mods' names
    if (offer) g_asked = o.kind == SAFESTART_ASKED;
    kit::centered(menu_text(g_asked ? UI_CAT_RESCUE_BACK : UI_CAT_SAFE_TITLE), look::kLabel);
    kit::rule(scale);
    bool done = false;
    if (offer && (o.kind == SAFESTART_BACK || o.kind == SAFESTART_ASKED)) {
        kit::centered(menu_text(g_asked ? UI_CAT_RESCUE_SAFE_ASKED : UI_CAT_RESCUE_SAFE_CHANGED), look::kText);
        kit::centered(menu_text(g_asked ? UI_CAT_RESCUE_SAFE_ASKED_WHAT : UI_CAT_RESCUE_SAFE_GOOD), kit::kDim);
        ImGui::Dummy(ImVec2(0, px(10, scale)));
        row(UI_CAT_RESCUE_SAFE_OFF, &o.off, NULL, scale);
        row(UI_CAT_QUEUE_SAFE_BACK, &o.back, NULL, scale);
        row(UI_CAT_RESCUE_SAFE_UPDATED, &o.updated, NULL, scale);
        row(UI_CAT_RESCUE_SAFE_ON, &o.on, NULL, scale);
        row(UI_CAT_RESCUE_SAFE_SETTINGS, &o.settings, NULL, scale);
        if (o.order) row(UI_CAT_RESCUE_SAFE_ORDER, NULL, menu_text(UI_CAT_RESCUE_SAFE_AS_WAS), scale);
        if (o.cheats) row(UI_CAT_RESCUE_SAFE_CHEATS, NULL, menu_text(UI_CAT_RESCUE_SAFE_AS_WERE), scale);
        ImGui::Dummy(ImVec2(0, px(14, scale)));
        // B or Esc is the safe answer too: the setup that worked stays
        if (first_choice(menu_text(UI_CAT_RESCUE_SAFE_KEEP), scale) || kit::cancelled()) {
            mod_safestart_answer(1);
            done = true;
        } else if (kit::choice(menu_text(UI_CAT_RESCUE_SAFE_UNDO), scale, false)) {
            const int back = mod_safestart_answer(0);
            g_result = back < 0 ? UI_MODS_LIST_WRITE_FAILED : back ? UI_CAT_RESCUE_SAFE_UNDONE : UI_CAT_RESCUE_SAFE_UNDONE_PARTLY;
            // rows built while the mods were off (the question before a save loads builds some) are no news to the collections
            cat_lists_changed();
            cat_collection_notes_skip();
            g_focus = true;   // onto OK
        }
    } else {   // a start without mods crashed as well, or the changes are back
        kit::centered(menu_text(!offer                             ? g_result
                                   : o.kind == SAFESTART_BARE_LOADING ? UI_CAT_RESCUE_SAFE_BARE_LOADING
                                                                      : UI_CAT_RESCUE_SAFE_BARE), look::kText);
        if (offer) {
            ImGui::Dummy(ImVec2(0, px(6, scale)));
            kit::centered(menu_text(UI_CAT_RESCUE_SAFE_BARE_REPORT), kit::kDim);
        }
        ImGui::Dummy(ImVec2(0, px(18, scale)));
        if (first_choice(menu_text(UI_CAT_SAFE_OK), scale) || kit::cancelled()) {
            if (offer) mod_safestart_answer(1);
            g_result = UI_TEXT_COUNT;
            done = true;
        }
    }
    if (done) {
        ImGui::CloseCurrentPopup();
        *close = true;
    }
    kit::box_end();
    return true;
}
