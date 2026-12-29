// The mod page's attention part (ui/catalog_attention.h), under the page's health line: the quiet note (CatRow.fyi,
// dim), then each setting (a table, or one column of it) this mod and another set differently, with "I know: let <winner> win" (a slanted button the pad reaches like the page's others); an
// acknowledged one stays listed, dim, with Undo. mod_catalog_attention.h has the rules and the storage.
#include "ui/catalog_attention.h"

#include <math.h>
#include <stdio.h>

#include "imgui.h"

#include "ui/catalog_kit.h"
#include "ui/catalog_page_parts.h"
#include "ui/menu_look.h"

extern "C" {
#include "mod_catalog.h"
#include "mod_catalog_attention.h"
#include "ui_text.h"
}

static float px(float v, float scale) { return roundf(v * scale); }

// The list of the row shown, read again when the row, an acknowledgement or half a second changes it (menu thread).
static CatClash g_list[64];
static int g_n, g_row = -1;
static unsigned g_serial;
static double g_at;
static int g_again = -1;   // the clash whose button was just pressed with the pad's cursor on it: the button that takes its place has it next

static void wrapped(const char *t, ImU32 col) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(col));
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(t);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

void catalog_attention_page(int row, float scale) {
    const CatRow *r = cat_row(row);
    if (!r) return;
    if (r->fyi[0]) wrapped(r->fyi, kit::kDim);
    const double now = ImGui::GetTime();
    if (row != g_row || g_serial != cat_attention_serial() || now - g_at > 0.5) {
        g_n = cat_attention_clashes(r->id, g_list, (int)(sizeof g_list / sizeof *g_list));
        g_row = row, g_serial = cat_attention_serial(), g_at = now;
    }
    int again = -1;
    for (int i = 0; i < g_n; i++) {
        const CatClash *c = &g_list[i];
        char t[640];
        const char *loser = c->wins ? c->other_name : r->name;
        ImGui::PushID(i);
        if (g_again == i) g_again = -1, catpage::g_focus_btn = true;
        ImGui::Dummy(ImVec2(0, px(4, scale)));
        if (!c->acked) {
            char setting[sizeof c->setting];   // it starts the line: "Squad mission rewards: ..."
            cat_attention_capital(c->setting, setting, sizeof setting);
            snprintf(t, sizeof t, menu_text(UI_CAT_CLASH_ITEM), setting, c->winner_name, loser, c->winner_name, c->differ);
            wrapped(t, kit::kHealthNote);
            snprintf(t, sizeof t, menu_text(UI_CAT_CLASH_ACK), c->winner_name);
            if (kit::slant_button(t, ImVec2(0, 0), scale)) {
                cat_attention_ack(c, 1);
                if (ImGui::GetIO().NavVisible) again = i;
                g_list[i].acked = 1;   // at once; the rows follow at their next build
            }
            catpage::take_cursor();
        } else {
            snprintf(t, sizeof t, menu_text(UI_CAT_CLASH_ACKED), c->winner_name, loser, c->setting);
            wrapped(t, kit::kDim);
            if (kit::slant_button(menu_text(UI_CAT_CLASH_UNDO), ImVec2(0, 0), scale)) {
                cat_attention_ack(c, 0);
                if (ImGui::GetIO().NavVisible) again = i;
                g_list[i].acked = 0;
            }
            catpage::take_cursor();
        }
        ImGui::PopID();
    }
    g_again = again;
}
