// See button_caps.h. The icon is the one the game's own prompts show for the button: the menu reads the pad through the same
// bindings, so its A is the game's A.
#include "ui/button_caps.h"
#include "ui/game_font.h"
#include "ui/spoils_panel.h"
#include <string.h>
extern "C" {
#include "input_glyphs.h"
int menu_pad_last(void);   // ui/menu.h
}

static int symbol_of(const char *name) {
    static const struct { const char *name; int sym; } k[] = {
        {"A", SYM_A}, {"B", SYM_B}, {"X", SYM_X}, {"Y", SYM_Y}, {"L", SYM_L}, {"R", SYM_R}, {"LB", SYM_L}, {"RB", SYM_R},
        {"ZL", SYM_ZL}, {"ZR", SYM_ZR}, {"LT", SYM_ZL}, {"RT", SYM_ZR}, {"+", SYM_PLS}, {"-", SYM_MNS}, {"View", SYM_MNS}, {"LS", SYM_ANAL}, {"RS", SYM_ANAR},
        {"L3", SYM_ANALP}, {"R3", SYM_ANARP}, {"Up/Down", SYM_CRSUD}, {"Left/Right", SYM_CRSLR}, {"Right", SYM_CRSR},
        {"RSV", SYM_SRV}};
    for (const auto &b : k)
        if (!strcmp(b.name, name)) return b.sym;
    return -1;
}

bool button_cap_draw(ImDrawList *dl, const char *name, ImVec2 a, ImVec2 b) {
    if (!menu_pad_last()) return false;
    const int sym = symbol_of(name);
    if (sym < 0 || !spoils_panel_icons()) return false;
    static int16_t art[GLYPH_SYMBOLS];
    static int frame = -1;
    if (frame != ImGui::GetFrameCount()) {
        frame = ImGui::GetFrameCount();
        static InputMap map;
        int source, family, layout, style = glyph_style_setting();
        input_glyph_snapshot(&source, &family, &layout, &map);
        if (style == GLYPH_KEYBOARD) style = GLYPH_AUTO;   // a key's picture would be a key the menu does not take
        glyph_decide_symbol_set(style, GLYPH_SOURCE_PAD, family, layout, &map, glyph_appearance_setting(), art);
    }
    return game_glyph_draw(dl, art[sym], a, b, IM_COL32_WHITE) ||
           (sym < SYM_PER_SHEET && game_icon_draw(dl, GAME_SHEET_BUTTONS, sym, a, b, IM_COL32_WHITE));
}
