// The caps of the F1 menu's hints (runtime/ui/menu_look.cpp) with the player's button icons (runtime/ui/button_caps.cpp).
#include <stdio.h>
#include <string.h>
#include "imgui.h"
#include "ui/button_caps.h"
#include "ui/menu_look.h"
#include "ui/game_font.h"
#include "ui/spoils_panel.h"
extern "C" {
#include "cfg.h"
#include "input_glyphs.h"
}

static int g_pad, g_style, g_asked_style, g_asked_source, g_original, g_sheet = 48;
static int g_n, g_drawn[8];   // what was drawn: an icon's art id, or 1000 + a cell of the game's sheet
extern "C" {
int menu_pad_last(void) { return g_pad; }
unsigned cfg_version(void) { return 1; }
const char *cfg_value(const char *) { return "game"; }
int glyph_style_setting(void) { return g_style; }
int glyph_appearance_setting(void) { return GLYPH_STANDARD; }
void input_glyph_snapshot(int *source, int *family, int *layout, InputMap *) { *source = GLYPH_SOURCE_NONE, *family = GLYPH_PAD_XBOX, *layout = 1; }
void glyph_decide_symbol_set(int style, int source, int, int, const InputMap *, int, int16_t art[GLYPH_SYMBOLS]) {
    g_asked_style = style, g_asked_source = source;
    for (int i = 0; i < GLYPH_SYMBOLS; i++) art[i] = g_original ? -1 : (int16_t)(100 + i);
}
}
bool spoils_panel_icons(void) { return true; }
int game_glyph_draw(ImDrawList *dl, int art, ImVec2, ImVec2, ImU32) {
    if (art < 0) return 0;
    if (dl) g_drawn[g_n++] = art;
    return 1;
}
int game_icon_draw(ImDrawList *dl, int, int id, ImVec2, ImVec2, ImU32) {
    if (id >= g_sheet) return 0;
    if (dl) g_drawn[g_n++] = 1000 + id;
    return 1;
}

static int fails;
#define CHECK(c) do { if (!(c)) printf("line %d: %s\n", __LINE__, #c), fails++; } while (0)

static void frame(int pad, int style, int original) {
    ImGui::EndFrame();
    ImGui::NewFrame();
    g_pad = pad, g_style = style, g_original = original;
}
static void cap(const char *t) {   // a cap is as wide as it was measured, or the hints after it would overlap
    g_n = 0;
    const float w = look::cap(ImGui::GetForegroundDrawList(), 10, 50, t, 1, false);
    CHECK(w > 0 && w == look::cap_width(t, 1, false));
}
static void stick(void) {
    g_n = 0;
    CHECK(look::right_stick_cap(ImGui::GetForegroundDrawList(), 10, 50, 1) == look::right_stick_cap_width(1));
}

int main(void) {
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL, io.DisplaySize = ImVec2(1280, 720);
    unsigned char *px;
    int w, h;
    io.Fonts->GetTexDataAsAlpha8(&px, &w, &h);
    ImGui::NewFrame();
    look::button_art(button_cap_draw);

    frame(1, GLYPH_PLAYSTATION, 0);
    cap("A"); CHECK(g_n == 1 && g_drawn[0] == 100 + SYM_A);
    CHECK(g_asked_style == GLYPH_PLAYSTATION && g_asked_source == GLYPH_SOURCE_PAD);
    cap("LB"); CHECK(g_n == 1 && g_drawn[0] == 100 + SYM_L);
    cap("LB/RB"); CHECK(g_n == 2 && g_drawn[0] == 100 + SYM_L && g_drawn[1] == 100 + SYM_R);
    cap("LT/RT"); CHECK(g_n == 2 && g_drawn[0] == 100 + SYM_ZL && g_drawn[1] == 100 + SYM_ZR);
    cap("Left/Right"); CHECK(g_n == 1 && g_drawn[0] == 100 + SYM_CRSLR);   // the D-pad, one icon
    cap("View"); CHECK(g_n == 1 && g_drawn[0] == 100 + SYM_MNS);
    cap("F1"); CHECK(g_n == 0);
    stick(); CHECK(g_n == 1 && g_drawn[0] == 100 + SYM_SRV);

    frame(1, GLYPH_ORIGINAL, 1);   // Nintendo Switch: the game's own picture; its sheet has no stick up and down
    cap("B"); CHECK(g_n == 1 && g_drawn[0] == 1000 + SYM_B);
    stick(); CHECK(g_n == 1 && g_drawn[0] == 1000 + SYM_ANAR);
    g_sheet = 0;   // not readable: the plain cap
    cap("B"); CHECK(g_n == 0);
    stick(); CHECK(g_n == 0);
    g_sheet = 48;

    frame(1, GLYPH_KEYBOARD, 0);   // a pad in hand: never a key's picture
    cap("A"); CHECK(g_asked_style == GLYPH_AUTO);

    frame(0, GLYPH_XBOX, 0);   // the keyboard: the menu's own keys, also those named like a button
    cap("R"); CHECK(g_n == 0);
    cap("Up/Down"); CHECK(g_n == 0);
    cap("Enter"); CHECK(g_n == 0);

    if (fails) return 1;
    printf("ok\n");
    return 0;
}
