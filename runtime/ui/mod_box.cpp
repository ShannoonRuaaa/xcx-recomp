// Draws a mod's box (mod_box.h). Every number and text here comes from the mod: wasm_draw_shape() says first whether it can be drawn.
#include "mod_box.h"
#include "imgui_internal.h"
#include <string.h>
#include <math.h>

// The slanted readout of the game's HUD, x0..x1 along its foot, the top left corner in by slant. DARK is the plain one; STARS is the top
// item rarity's (Intergalactic) starfield: a dark ember body, an orange nebula, a rose haze and a few stars that twinkle, the outline in
// the tier's orange.
static void hud_panel(ImDrawList *dl, int style, float x0, float y0, float x1, float y1, float slant, float u, uint64_t now_ms) {
    const ImVec2 q[4] = {{x0, y1}, {x0 + slant, y0}, {x1, y0}, {x1, y1}};
    if (style != WASM_PANEL_STARS) {
        dl->AddConvexPolyFilled(q, 4, IM_COL32(14, 17, 26, 170));
        return;
    }
    const float tsec = (float)(now_ms % 600000) / 1000.0f;
    dl->AddConvexPolyFilled(q, 4, IM_COL32(34, 16, 12, 225));
    const ImVec2 c0(x0 + slant, y0), c1(x1, y1);
    const float iw = c1.x - c0.x, bh = y1 - y0;
    dl->PushClipRect(ImVec2(x0, y0), c1, true);
    for (int j = 4; j >= 1; j--) {
        const float s = j / 4.0f, drift = sinf(tsec * 0.35f) * 4 * u;
        dl->AddCircleFilled(ImVec2(c0.x + 0.30f * iw + drift, y0 + 0.45f * bh), bh * 0.55f + iw * 0.18f * s, IM_COL32(240, 130, 70, 26), 24);
        dl->AddCircleFilled(ImVec2(c0.x + 0.80f * iw - drift, y0 + 0.60f * bh), bh * 0.45f + iw * 0.12f * s, IM_COL32(210, 80, 130, 18), 24);
    }
    static const float sx[7] = {0.06f, 0.20f, 0.33f, 0.47f, 0.60f, 0.74f, 0.90f}, sy[7] = {0.30f, 0.76f, 0.22f, 0.82f, 0.45f, 0.18f, 0.70f};
    for (int j = 0; j < 7; j++) {
        const float tw = 0.55f + 0.45f * sinf(tsec * (1.3f + 0.37f * j) + j * 1.7f);
        const float x = c0.x + sx[j] * iw, y = y0 + sy[j] * bh, d = u * (j & 1 ? 0.6f : 0.9f);
        dl->AddRectFilled(ImVec2(x - d, y - d), ImVec2(x + d, y + d), IM_COL32(255, 244, 232, (int)(255 * tw)));
    }
    dl->PopClipRect();
    dl->AddPolyline(q, 4, IM_COL32(225, 120, 72, 230), ImDrawFlags_Closed, 1.2f * u);
}

static ImU32 color_of(uint32_t rgba) { return IM_COL32(rgba >> 24, rgba >> 16 & 255, rgba >> 8 & 255, rgba & 255); }

static void draw_text(ImDrawList *dl, const WasmShape &s, const char *str, ImVec2 at, float u, ImFont *f) {
    const float size = s.v[2] * u;
    ImVec2 p = at;
    if (s.style & (WASM_TEXT_CENTER | WASM_TEXT_RIGHT | WASM_TEXT_MIDDLE)) {
        const ImVec2 sz = f->CalcTextSizeA(size, FLT_MAX, 0, str);
        p.x -= s.style & WASM_TEXT_RIGHT ? sz.x : s.style & WASM_TEXT_CENTER ? sz.x * 0.5f : 0;
        p.y -= s.style & WASM_TEXT_MIDDLE ? sz.y * 0.5f : 0;
    }
    if (s.v[3] == 0) {
        dl->AddText(f, size, p, color_of(s.color), str);
        return;
    }
    // turned about the point the mod gave. The font puts a text on whole pixels, which would make one that moves jump: it is laid out
    // from a whole pixel, and each corner then goes where the point really is
    const ImVec2 whole(floorf(at.x), floorf(at.y));
    const int v0 = dl->VtxBuffer.Size;
    // the font leaves out letters outside the clip it is given, which here would be the ones outside before the turn: it gets none, and
    // the box's own clip cuts what is drawn
    f->RenderText(dl, size, ImVec2(whole.x + floorf(p.x - at.x), whole.y + floorf(p.y - at.y)), color_of(s.color), ImVec4(-1e6f, -1e6f, 1e6f, 1e6f), str, str + strlen(str));
    const float ca = cosf(s.v[3]), sa = sinf(s.v[3]);
    for (int v = v0; v < dl->VtxBuffer.Size; v++) {
        ImVec2 &q = dl->VtxBuffer[v].pos;
        const float x = q.x - whole.x, y = q.y - whole.y;
        q = ImVec2(at.x + x * ca - y * sa, at.y + x * sa + y * ca);
    }
}

// The numerals' font has Latin and Cyrillic letters too (game_font_add), but not every character a mod's words may have.
static bool has_all(ImFont *f, const char *s) {
    while (*s) {
        unsigned c;
        s += ImTextCharFromUtf8(&c, s, NULL);
        if (c > IM_UNICODE_CODEPOINT_MAX || !f->FindGlyphNoFallback((ImWchar)c)) return false;
    }
    return true;
}

void mod_box_draw(ImDrawList *dl, const WasmBox *box, const WasmShape *shapes, int n, float right, float top, float u, ImFont *font,
                  ImFont *numerals, uint64_t now_ms, WasmDrawName name, ModBoxLeftOut left_out, int mod) {
    if (const char *why = wasm_draw_box(box)) {
        left_out(mod, why);
        return;
    }
    const float X = right - box->w * u, bleed = (float)WASM_BLEED * u;
    const auto at = [&](float x, float y) { return ImVec2(X + x * u, top + y * u); };
    dl->PushClipRect(ImVec2(X - bleed, top - bleed), ImVec2(right + bleed, top + box->h * u + bleed), true);
    WasmDrawFrame frame = {};
    char str[WASM_TEXT_OUT];
    for (int i = 0; i < n; i++) {
        const WasmShape &s = shapes[i];
        const float *v = s.v;
        if (const char *why = wasm_draw_shape(&frame, &s, name, &mod, str)) {
            left_out(mod, why);
            continue;
        }
        const ImVec2 p0 = at(v[0], v[1]);
        const ImU32 col = color_of(s.color);
        switch (s.what) {
        case WASM_SHAPE_PANEL: {
            const ImVec2 p1 = at(v[0] + v[2], v[1] + v[3]);
            hud_panel(dl, (int)s.style, p0.x, p0.y, p1.x, p1.y, v[4] * u, u, now_ms);
            break;
        }
        case WASM_SHAPE_QUAD: {
            ImVec2 q[4];
            int m = 0;
            for (int k = 0; k < 4; k++)   // a corner given twice makes a triangle
                if (!k || v[2 * k] != v[2 * k - 2] || v[2 * k + 1] != v[2 * k - 1]) q[m++] = at(v[2 * k], v[2 * k + 1]);
            if (m > 2 && s.color & 255) dl->AddConvexPolyFilled(q, m, col);
            if (m > 1 && s.line & 255 && v[8] > 0) dl->AddPolyline(q, m, color_of(s.line), s.style & WASM_QUAD_OPEN ? 0 : ImDrawFlags_Closed, v[8] * u);
            break;
        }
        case WASM_SHAPE_TEXT:
            draw_text(dl, s, str, p0, u, s.style & WASM_TEXT_NUMERALS && numerals && has_all(numerals, str) ? numerals : font);
            break;
        case WASM_SHAPE_BAR: {
            const float y1 = top + (v[1] + v[3]) * u, x1 = X + (v[0] + v[2]) * u;
            dl->AddRectFilled(p0, ImVec2(x1, y1), IM_COL32(60, 66, 80, 200));
            dl->AddRectFilled(p0, ImVec2(p0.x + (x1 - p0.x) * v[4], y1), col);
            break;
        }
        }
    }
    dl->PopClipRect();
}
