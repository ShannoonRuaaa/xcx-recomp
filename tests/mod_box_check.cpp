// runtime/ui/mod_box.cpp with the real Dear ImGui and no window: what of a mod's box reaches the draw list (tests/mod_box_test.py).
#include "../runtime/ui/mod_box.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
static int fails;
#define WANT(ok, ...) do { if (!(ok)) fails++, printf("line %d: ", __LINE__), printf(__VA_ARGS__), puts(""); } while (0)
static int left[2];
static void left_out(int mod, const char *why) { (void)why, left[mod]++; }
static ImFont *numerals;
static const char *name(const char *n, void *mod) { return *(const int *)mod == 1 && !strcmp(n, "label") ? "ab" : NULL; }

// The box at the top right of a 1280 x 720 picture: how many corners it added, and the last clip they are cut to.
static int draw(const WasmBox &b, const WasmShape *s, int n, ImVec4 *clip = nullptr) {
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    const int before = dl->VtxBuffer.Size;
    mod_box_draw(dl, &b, s, n, 1240, 302, 1, ImGui::GetFont(), numerals, 1000, name, left_out, 1);
    for (const ImDrawCmd &c : dl->CmdBuffer)
        if (clip && c.ElemCount) *clip = c.ClipRect;
    return dl->VtxBuffer.Size - before;
}
static WasmShape text(const char *t, float x, float y, float angle) {
    WasmShape s = {};
    s.what = WASM_SHAPE_TEXT, s.v[0] = x, s.v[1] = y, s.v[2] = 12, s.v[3] = angle, s.color = 0xffffffff;
    s.len = (uint32_t)strlen(t), memcpy(s.text, t, s.len);
    return s;
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 720), io.IniFilename = nullptr;
    // a second font with digits alone, as wide again: what is drawn in it shows by its size (the game's has Latin and Cyrillic beside them)
    io.Fonts->AddFontDefault();
    static const ImWchar digits[] = {'0', '9', 0};
    ImFontConfig fc;
    fc.SizePixels = 13, fc.GlyphRanges = digits, fc.GlyphMinAdvanceX = 14;
    numerals = io.Fonts->AddFontDefault(&fc);
    unsigned char *px;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    ImGui::NewFrame();
    // a long label turned a quarter in a narrow, high box: laid out it is wider than the box, and every letter must still be drawn
    const WasmBox tall = {0, 40, 120};
    const WasmShape flat = text("wwwwwwwwwwww", 0, 5, 0), turned = text("wwwwwwwwwwww", 20, 5, 1.5707963f);
    WANT(draw({0, 300, 120}, &flat, 1) == 48, "twelve letters are not 48 corners");
    ImVec4 clip;
    const int corners = draw(tall, &turned, 1, &clip);
    WANT(corners == 48, "turned: %d corners of 48", corners);
    WANT(clip.x >= 1240 - 40 - WASM_BLEED && clip.w <= 302 + 120 + WASM_BLEED, "the box no longer cuts it: %g %g %g %g", clip.x, clip.y, clip.z, clip.w);
    const ImDrawList *dl = ImGui::GetForegroundDrawList();
    float lo = 1e9f, hi = 0;
    for (int i = dl->VtxBuffer.Size - 48; i < dl->VtxBuffer.Size; i++) lo = fminf(lo, dl->VtxBuffer[i].pos.y), hi = fmaxf(hi, dl->VtxBuffer[i].pos.y);
    WANT(lo > 300 && hi - lo > 60, "it does not run down the box: %g to %g", lo, hi);
    // the mod's own text by name, and one it does not have, drawn as it stands
    const WasmShape named = text("{label}", 2, 2, 0), not_there = text("{other}", 2, 2, 0);
    WANT(draw(tall, &named, 1) == 8, "{label}");
    WANT(draw(tall, &not_there, 1) == 28, "{other} as it stands");
    WANT(!left[1], "a good shape was left out");
    // a bad shape goes alone, a bad box whole
    WasmShape two[2] = {text("ab", NAN, 2, 0), text("ab", 2, 2, 0)};
    WANT(draw(tall, two, 2) == 8 && left[1] == 1 && !left[0], "one bad shape of two");
    WANT(!draw({0, 4000, 10}, two, 2) && left[1] == 2, "a box too large");
    // the number font, for a text it has every character of
    const auto wide = [&](const char *t, uint32_t style) {
        WasmShape k = text(t, 2, 2, 0);
        k.style = style;
        const int from = ImGui::GetForegroundDrawList()->VtxBuffer.Size, c = draw({0, 300, 120}, &k, 1);
        float l = 1e9f, r = 0;
        for (int i = from; i < from + c; i++) l = fminf(l, dl->VtxBuffer[i].pos.x), r = fmaxf(r, dl->VtxBuffer[i].pos.x);
        return c ? r - l : 0;
    };
    const float plain = wide("111", 0);
    WANT(wide("111", WASM_TEXT_NUMERALS) > plain + 10, "a number in the number font: %g, %g without", wide("111", WASM_TEXT_NUMERALS), plain);
    WANT(wide("1 1", WASM_TEXT_NUMERALS) == wide("1 1", 0) && wide("1x1", WASM_TEXT_NUMERALS) == wide("1x1", 0), "a character it does not have");
    ImFont *const had = numerals;
    numerals = nullptr;
    WANT(wide("111", WASM_TEXT_NUMERALS) == plain, "without a number font");
    numerals = had;
    // the panels
    WasmShape panel = {};
    panel.what = WASM_SHAPE_PANEL, panel.v[2] = 40, panel.v[3] = 20, panel.v[4] = 6, panel.style = WASM_PANEL_DARK;
    const int dark = draw(tall, &panel, 1);
    panel.style = WASM_PANEL_STARS;
    WANT(dark > 0 && draw(tall, &panel, 1) > dark, "the panels");
    ImGui::EndFrame();
    printf("%s %d\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
