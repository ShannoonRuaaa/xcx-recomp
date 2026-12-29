// See button_tiles.h. The tiles are ours (glyph_art.c), the choice of tile is the one the game's own prompts get.
#include "ui/button_tiles.h"
#include "ui/ui_pieces.h"
#include <stdlib.h>
#include <string.h>

namespace {
enum { CELL = 48, BOX = CELL - 2, COLS = 16, MAX_ART = 512 };
int g_pic = -1;
float g_w[MAX_ART];   // the drawn width of each tile in its cell, texels; 0: none
int g_rows;

uint8_t *make(uint32_t *w, uint32_t *h) {
    const int n = (int)glyph_art_count() < MAX_ART ? (int)glyph_art_count() : MAX_ART;
    g_rows = (n + COLS - 1) / COLS;
    *w = COLS * CELL, *h = (uint32_t)(g_rows * CELL);
    uint32_t *out = (uint32_t *)calloc((size_t)*w * *h, 4), cell[CELL * CELL];
    if (!out) return NULL;
    for (int i = 0; i < n; i++) {
        g_w[i] = 0;
        if (!glyph_art_cell((unsigned)i, CELL, CELL, 1, 1, BOX, BOX, cell)) continue;
        int x0 = CELL, x1 = -1;
        for (int y = 0; y < CELL; y++) {
            memcpy(out + (size_t)((i / COLS) * CELL + y) * *w + (i % COLS) * CELL, cell + y * CELL, CELL * 4);
            for (int x = 0; x < CELL; x++)
                if (cell[y * CELL + x] >> 24 > 8) x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1;
        }
        if (x1 >= x0) g_w[i] = (float)(x1 - x0 + 1);
    }
    return (uint8_t *)out;
}

int art_of(int symbol) {
    static int16_t art[GLYPH_SYMBOLS];
    static int frame = -1;
    if (symbol < 0 || symbol >= GLYPH_SYMBOLS || !ui_pic_pieces(g_pic)) return -1;
    if (frame != ImGui::GetFrameCount()) frame = ImGui::GetFrameCount(), glyph_current_symbol_set(art);
    const int a = art[symbol];
    return a >= 0 && a < MAX_ART && g_w[a] > 0 ? a : -1;
}
}  // namespace

void button_tiles_register(void) { g_pic = ui_pic_made("button-tiles", make); }
void button_tiles_want(void) { ui_pic_want(g_pic); }

float button_tile_width(int symbol, float h) {
    const int a = art_of(symbol);
    return a < 0 ? 0 : g_w[a] * h / BOX;
}

int button_tile_draw(ImDrawList *dl, int symbol, float cx, float cy, float h, ImU32 tint) {
    const int a = art_of(symbol);
    if (a < 0) return 0;
    const float r = h * 0.5f * CELL / BOX, du = 1.0f / COLS, dv = 1.0f / g_rows, u = (a % COLS) * du, v = (a / COLS) * dv;
    return ui_pic_piece(dl, g_pic, 0, ImVec2(cx - r, cy - r), ImVec2(cx + r, cy + r), tint, UI_BLEND_ALPHA, ImVec2(u, v), ImVec2(u + du, v + dv));
}
