// runtime/ui/screen_page.cpp with the real Dear ImGui and no window: what of a mod's page reaches the draw list (tests/screen_page_test.py).
#include "../runtime/ui/screen_page.h"
#include "../runtime/ui/mod_box.h"
#include "../runtime/ui/button_tiles.h"
#include <stdlib.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vector>
#include <string>
static int fails, left;
#define WANT(ok, ...) do { if (!(ok)) fails++, printf("line %d: ", __LINE__), printf(__VA_ARGS__), puts(""); } while (0)
static void left_out(const char *) { left++; }
static const char *name(const char *n, void *) { return !strcmp(n, "label") ? "ab" : !strcmp(n, "with") ? "%s and %s" : NULL; }
int button_tile_draw(ImDrawList *, int, float, float, float, ImU32) { return 0; }
float button_tile_width(int, float h) { return h; }


struct Page {
    std::vector<WasmPageShape> s;
    std::string text;
    Page &add(uint32_t what, std::vector<float> v, const char *t = "", uint32_t style = 0) {
        WasmPageShape p = {};
        p.what = what, p.style = style, p.color = p.line = 0xffffffff, p.at = (uint32_t)text.size(), p.len = (uint32_t)strlen(t);
        for (size_t i = 0; i < v.size(); i++) p.v[i] = v[i];
        text += t, s.push_back(p);
        return *this;
    }
};
static ImVec4 box, clip;   // round the corners added after the backdrop, and the last clip
static int g_empty[2];
static int draw(const Page &pg, float W = 1280, float H = 720) {   // corners the page's shapes added
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    const int before = dl->VtxBuffer.Size, wide = W / H > 1.7f;
    const WasmPage p = {pg.s.data(), pg.text.c_str(), (int)pg.s.size(), 0};
    screen_page_begin(ImGui::GetFont(), W, H, name);
    screen_page_draw(dl, ImGui::GetFont(), &p, W, H, 1, 1000, name, left_out);
    const int n = dl->VtxBuffer.Size - before, from = before + g_empty[wide];
    box = ImVec4(1e9f, 1e9f, -1e9f, -1e9f);
    for (int i = from; i < dl->VtxBuffer.Size; i++) {
        const ImVec2 q = dl->VtxBuffer[i].pos;
        box = ImVec4(fminf(box.x, q.x), fminf(box.y, q.y), fmaxf(box.z, q.x), fmaxf(box.w, q.y));
    }
    for (const ImDrawCmd &c : dl->CmdBuffer) if (c.ElemCount) clip = c.ClipRect;
    return n - g_empty[wide];
}
static float measure(int what, const char *s, float size, float w = 0, float line = 0) { return screen_page_measure(nullptr, what, s, (uint32_t)strlen(s), size, w, line); }

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(2560, 1440), io.IniFilename = nullptr;
    unsigned char *px;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    ImGui::NewFrame();
    WANT(measure(WASM_MEASURE_WIDTH, "a", 20) == 0, "measured before there is a font");
    g_empty[1] = draw({}), g_empty[0] = draw({}, 1280, 800);
    WANT(g_empty[0] > 0 && draw({}) == 0, "the backdrop");
    // 16:9 in the middle, at any size
    draw(Page().add(WASM_PAGE_RECT, {100, 50, 200, 100, 0}), 2560, 1440);
    WANT(box.x == 200 && box.y == 100 && box.z == 600 && box.w == 300, "at 1440p: %g %g %g %g", box.x, box.y, box.z, box.w);
    draw(Page().add(WASM_PAGE_RECT, {100, 50, 200, 100, 0}), 1280, 800);
    WANT(box.x == 100 && box.y == 90 && box.z == 300 && box.w == 190, "at 1280x800: %g %g %g %g", box.x, box.y, box.z, box.w);
    // cut to the page, and to the mod's own part of it
    draw(Page().add(WASM_PAGE_RECT, {-100, -100, 3000, 3000, 0}), 1280, 800);
    WANT(clip.x == 0 && clip.y == 40 && clip.z == 1280 && clip.w == 760, "the page's cut: %g %g %g %g", clip.x, clip.y, clip.z, clip.w);
    draw(Page().add(WASM_PAGE_CLIP, {10, 20, 30, 40}).add(WASM_PAGE_RECT, {0, 0, 500, 500, 0}));
    WANT(clip.x == 10 && clip.y == 20 && clip.z == 40 && clip.w == 60, "its own cut: %g %g %g %g", clip.x, clip.y, clip.z, clip.w);
    draw(Page().add(WASM_PAGE_CLIP, {10, 20, 30, 40}).add(WASM_PAGE_CLIP, {0, 0, 0, 0}).add(WASM_PAGE_RECT, {0, 0, 500, 500, 0}));
    WANT(clip.z == 1280 && clip.w == 720, "the cut is over: %g %g", clip.z, clip.w);
    // texts: 8 corners a letter, with its shadow
    WANT(draw(Page().add(WASM_SHAPE_TEXT, {100, 100, 20, 0}, "{label}")) == 16 && draw(Page().add(WASM_SHAPE_TEXT, {100, 100, 20, 0}, "abcd")) == 32, "a text");
    const float ab = measure(WASM_MEASURE_WIDTH, "{label}", 20), aandb = measure(WASM_MEASURE_WIDTH, "{with|{label}|b}", 20);
    WANT(ab > 10 && ab < 40 && aandb > ab * 2 && measure(WASM_MEASURE_WIDTH, "ab", 20) == ab, "widths %g %g", ab, aandb);
    draw(Page().add(WASM_SHAPE_TEXT, {500, 100, 20, 0}, "abab", WASM_TEXT_RIGHT));
    WANT(box.z <= 502 && box.x > 420, "from the right: %g to %g", box.x, box.z);
    // cut with dots where it does not fit, as it is where it does; never in the middle of a character
    for (float room = 0; room < 260; room += 3) {
        const int n = draw(Page().add(WASM_PAGE_FIT, {100, 100, 20, room}, "a\xc3\xa9\xc3\xa9\xc3\xa9 bcd \xc3\xa9\xc3\xa9\xc3\xa9 long"));
        WANT(n >= 24 && (n < 130) && (box.z <= 100 + fmaxf(room, 40) + 2), "%g wide: %d corners to %g", room, n, box.z);
    }
    const float all = measure(WASM_MEASURE_WIDTH, "abcdef", 20);
    WANT(draw(Page().add(WASM_PAGE_FIT, {100, 100, 20, all + 0.01f}, "abcdef")) == 48, "a text that fits was cut");
    // lines
    const float three = measure(WASM_MEASURE_PARA, "abc abc abc", 20, measure(WASM_MEASURE_WIDTH, "abc ab", 20), 25);
    WANT(three == 75 && measure(WASM_MEASURE_PARA, "", 20, 50, 25) == 0 && measure(WASM_MEASURE_PARA, "a\nb", 20, 500, 25) == 50, "%g high", three);
    WANT(measure(WASM_MEASURE_PARA, "abcdef", 20, 0, 25) == 150, "no room at all is a letter a line");
    draw(Page().add(WASM_PAGE_PARA, {100, 100, 20, measure(WASM_MEASURE_WIDTH, "abc ab", 20), 25}, "abc abc abc"));
    WANT(box.w > 150 && box.w < 180 && box.x >= 99, "to %g", box.w);
    // wild measures
    for (float bad : {NAN, INFINITY, -INFINITY, -1.0f, 1e30f}) WANT(measure(WASM_MEASURE_WIDTH, "a", bad) == 0 && measure(WASM_MEASURE_PARA, "a", 20, bad, 20) == 0 && measure(WASM_MEASURE_PARA, "a", 20, 20, bad) == 0, "%g", bad);
    WANT(measure(WASM_MEASURE_WIDTH, "\xff", 20) == 0 && !left, "no text");
    // every piece draws, inside its place but for the cursor's tabs
    for (uint32_t k = 0; k < WASM_PIECES; k++) {
        const int n = draw(Page().add(WASM_PAGE_PIECE, {200, 200, 100, 40}, k == WASM_PIECE_BUTTON ? "{button.x}" : "", k));
        WANT(n > 0 && box.x >= 190 && box.y >= 180 && box.z <= 310 && box.w <= 250, "piece %u: %d corners, %g %g %g %g", k, n, box.x, box.y, box.z, box.w);
    }
    WANT(draw(Page().add(WASM_PAGE_PIECE, {200, 200, 100, 40}, "x", WASM_PIECE_BUTTON)) == 0, "a letter is no button");
    // the bar, from the right; Minus alone on the left
    draw(Page().add(WASM_PAGE_HINT, {}, "Back", WASM_BUTTON_B));
    WANT(box.z > 1200 && box.z < 1262 && box.x > 1100 && box.y > 680, "hint: %g to %g", box.x, box.z);
    const float first = box.x;
    draw(Page().add(WASM_PAGE_HINT, {}, "Back", WASM_BUTTON_B).add(WASM_PAGE_HINT, {}, "Turn", WASM_BUTTON_SIDES));
    WANT(box.x < first - 20, "the second hint: %g", box.x);
    draw(Page().add(WASM_PAGE_HINT, {}, "More", WASM_BUTTON_MINUS));
    WANT(box.x >= 20 && box.z < 160, "Minus: %g to %g", box.x, box.z);
    WANT(draw(Page().add(WASM_PAGE_NOTE, {}, "Nobody is here")) > 90 && box.x == 0 && box.z == 1280, "the note");
    WANT(!left, "%d good shapes were left out", left);
    // a bad shape goes alone
    WANT(draw(Page().add(WASM_PAGE_RECT, {NAN, 0, 10, 10}).add(WASM_PAGE_RECT, {5, 5, 10, 10}).add(999, {})) > 0 && left == 2, "two bad ones of three: %d", left);
    printf("%s\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
