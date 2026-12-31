// "Show me how" (catalog_tutorial.h): the title and "2 of 5", the picture, the text, the hints. D-pad left / right, LB / RB (Q / E),
// the arrow keys and a click on the picture's sides turn the pages; A (Enter) goes on, and closes after the last; B, Esc or a click
// outside closes. The pictures come from the catalog's picture thread, which lets them go once they are no longer drawn.
#include "ui/catalog_tutorial.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "imgui_internal.h"   // PushItemFlag

#include "ui/catalog_covers.h"
#include "ui/game_font.h"
#include "ui/spoils_panel.h"
#include "ui/menu_look.h"

extern "C" {
#include "input_glyphs.h"
#include "platform/platform.h"
#include "tutorials.h"
#include "ui_text.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // host.h, which is C only
}

static float px(float v, float scale) { return roundf(v * scale); }

static const char kBox[] = "##cat_tutorial";
static TutorialView g_view;
static char g_id[CAT_ID], g_name[CAT_NAME];
static char g_picture[TUTORIAL_PAGES][PLAT_PATH_MAX];   // "" none
static int g_page;
static bool g_ask;   // open it at the next draw

int catalog_tutorial_open(int row, const CatRow *r) {
    if (!tutorial_view(r->id, &g_view)) return 0;
    snprintf(g_id, sizeof g_id, "%s", r->id);
    snprintf(g_name, sizeof g_name, "%s", r->name);
    for (int i = 0; i < g_view.npages; i++)
        if (!g_view.picture[i][0] || !cat_picture_path(row, g_view.picture[i], g_picture[i], sizeof g_picture[i])) g_picture[i][0] = 0;
    g_page = 0, g_ask = true;
    spoils_panel_icons();   // the buttons in its text
    rt_log("catalog: tutorial of %s opened, %d page(s)", g_id, g_view.npages);
    return 1;
}

// ---- the text: the author's lines, wrapped where one is too long, with the player's own button icons in it

struct Icons {
    int16_t art[GLYPH_SYMBOLS];   // -1: the game's own picture of the button
    bool sheet;                   // that picture could be read
};
static const char *const kTag[SYM_PER_SHEET] = {"crs", "pow", "hom", "mns", "pls", "x", "y", "a", "b", "analp", "anarp", "anal", "anar",
                                                "l", "r", "zl", "zr", "crsu", "crsd", "crsl", "crsr", "crsud", "crslr", "cap"};

// The icons the game's window shows, for the device the menu was used with last (the game's own count stands still while the menu is open).
static void icons_now(Icons *k, bool pad) {
    static InputMap map;
    int source, family, layout;
    input_glyph_snapshot(&source, &family, &layout, &map);
    int style = glyph_style_setting();
    if (pad && style == GLYPH_KEYBOARD) style = GLYPH_AUTO;   // as the hints under it (button_caps.cpp)
    glyph_decide_symbol_set(style, pad ? GLYPH_SOURCE_PAD : GLYPH_SOURCE_KEYBOARD, family, layout, &map, glyph_appearance_setting(), k->art);
    k->sheet = game_icons_count(GAME_SHEET_BUTTONS) >= SYM_PER_SHEET;
}

// What a button is called when there is no picture of it at all.
static const char *cap_of(int sym) {
    static const struct { int sym; const char *s; } k[] = {{SYM_A, "A"}, {SYM_B, "B"}, {SYM_X, "X"}, {SYM_Y, "Y"}, {SYM_PLS, "+"}, {SYM_MNS, "-"},
        {SYM_L, "L"}, {SYM_R, "R"}, {SYM_ZL, "ZL"}, {SYM_ZR, "ZR"}, {SYM_ANAL, "LS"}, {SYM_ANAR, "RS"}, {SYM_ANALP, "L3"}, {SYM_ANARP, "R3"}};
    for (const auto &b : k)
        if (b.sym == sym) return b.s;
    return sym >= SYM_CRSU && sym <= SYM_CRSLR ? "D-pad" : sym == SYM_CRS ? "D-pad" : "?";
}
static float icon_width(const Icons &k, int sym, float scale) {
    const float box = roundf(ImGui::GetFontSize() * 1.3f);
    return k.sheet ? box : fmaxf(box, look::cap_width(cap_of(sym), scale, !cap_of(sym)[1]));
}
static void icon_draw(ImDrawList *dl, const Icons &k, int sym, float x, float cy, float scale) {
    const float w = icon_width(k, sym, scale), h = roundf(ImGui::GetFontSize() * 1.3f), x0 = x + (w - h) * 0.5f;
    const ImVec2 a(roundf(x0), roundf(cy - h * 0.5f)), b(a.x + h, a.y + h);
    if (game_glyph_draw(dl, k.art[sym], a, b, IM_COL32_WHITE) || game_icon_draw(dl, GAME_SHEET_BUTTONS, sym, a, b, IM_COL32_WHITE)) return;
    const char *t = cap_of(sym);
    look::cap(dl, x + (w - look::cap_width(t, scale, !t[1])) * 0.5f, cy, t, scale, !t[1]);
}

// A button at s: a byte of folder_text.h or a tag of the game's ("[ST:icon p1=a ]"). Its symbol, -1 for another tag of the game's,
// which draws nothing; *next is behind it. -2: an ordinary character.
static int button_at(const char *s, const char **next) {
    static const int byte[] = {SYM_A, SYM_Y, SYM_PLS, SYM_MNS};
    if (*s >= 1 && *s <= 4) return *next = s + 1, byte[*s - 1];
    if (s[0] != '[' || s[1] < 'A' || s[1] > 'Z' || s[2] < 'A' || s[2] > 'Z' || s[3] != ':') return -2;
    const char *end = s + strcspn(s, "]\n");
    if (*end != ']') return -2;
    *next = end + 1;
    static const char icon[] = "icon p1=";
    if (strncmp(s + 4, icon, sizeof icon - 1)) return -1;
    const char *name = s + 4 + sizeof icon - 1;
    const size_t n = strcspn(name, " ]");
    for (int i = 0; i < SYM_PER_SHEET; i++)
        if (strlen(kTag[i]) == n && !strncmp(kTag[i], name, n)) return i;
    return -1;
}

// Draws text at o, or only measures it (dl NULL). Returns its lines.
static int text_lines(ImDrawList *dl, const Icons &k, ImVec2 o, float width, float line, float scale, const char *text) {
    ImFont *f = ImGui::GetFont();
    const float F = ImGui::GetFontSize(), space = f->CalcTextSizeA(F, FLT_MAX, 0, " ").x;
    float x = 0;
    int lines = 1, spaces = 0;
    for (const char *s = text; *s;) {
        if (*s == '\n') {
            if (s[1]) lines++;
            x = 0, spaces = 0, s++;
            continue;
        }
        if (*s == ' ') {
            spaces++, s++;
            continue;
        }
        // what can't be parted: a button, or letters up to a space, a button, or a place a Chinese line may break
        const char *e = s;
        const int sym = button_at(s, &e);
        float w = sym >= 0 ? icon_width(k, sym, scale) : 0;
        if (sym == -2) {
            unsigned was = 0, c = 0;
            const char *skip;
            while (*e && *e != ' ' && *e != '\n') {
                if (e > s && button_at(e, &skip) != -2) break;
                int n = ImTextCharFromUtf8(&c, e, NULL);
                if (n < 1) n = 1;
                if (e > s && look::cjk_break(was, c)) break;
                const float more = f->CalcTextSizeA(F, FLT_MAX, 0, e, e + n).x;
                if (e > s && w + more > width) break;   // a word longer than the line is cut
                w += more, e += n, was = c;
            }
        }
        if (x > 0 && x + spaces * space + w > width) lines++, x = 0;
        else x += spaces * space;
        spaces = 0;
        const float y = o.y + (float)(lines - 1) * line;
        if (dl && sym >= 0) icon_draw(dl, k, sym, o.x + x, y + line * 0.5f, scale);
        else if (dl && sym == -2) dl->AddText(f, F, ImVec2(roundf(o.x + x), roundf(y + (line - F) * 0.5f)), look::kText, s, e);
        x += w, s = e;
    }
    return lines;
}

// ---- the picture, with the way to the pages beside this one at its sides

// Returns -1 or 1 when a side was clicked.
static int picture(ImDrawList *dl, ImVec2 a, ImVec2 b, float scale) {
    const float F = ImGui::GetFontSize();
    ImGui::SetCursorScreenPos(a);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    const bool hit = ImGui::InvisibleButton("##tutorial_picture", ImVec2(b.x - a.x, b.y - a.y)), hov = ImGui::IsItemHovered();
    ImGui::PopItemFlag();
    dl->AddRectFilled(a, b, IM_COL32(15, 18, 26, 255));
    const char *path = g_picture[g_page];
    const CatCover c = catalog_picture(path, CAT_PIC_GALLERY);
    if (c.tex) dl->AddImage(c.tex, a, b, c.uv0, c.uv1);
    else if (!*path || catalog_picture_note(path)[0]) {   // else it is on its way: a frame or two
        const char *t = menu_text(UI_CAT_PAGE_TUT_NO_PICTURE);
        const ImVec2 ts = ImGui::CalcTextSize(t);
        dl->AddText(ImVec2(roundf((a.x + b.x - ts.x) * 0.5f), roundf((a.y + b.y - ts.y) * 0.5f)), kit::kDim, t);
    }
    dl->AddRect(a, b, IM_COL32(126, 219, 229, 64));
    const float mx = ImGui::GetIO().MousePos.x, mid = (a.x + b.x) * 0.5f, r = roundf(F * 0.85f), t = r * 0.45f;
    for (int dir = -1; dir <= 1; dir += 2) {
        if (g_page + dir < 0 || g_page + dir >= g_view.npages) continue;
        const bool on = hov && (mx < mid) == (dir < 0);
        const ImVec2 m(dir < 0 ? a.x + r + px(12, scale) : b.x - r - px(12, scale), (a.y + b.y) * 0.5f);
        dl->AddCircleFilled(m, r, IM_COL32(5, 7, 11, on ? 235 : 170), 32);
        dl->AddCircle(m, r, on ? look::kRim : IM_COL32(236, 240, 244, 150), 32, fmaxf(1.0f, 1.5f * scale));
        const ImVec2 tip(m.x + dir * t, m.y), up(m.x - dir * t * 0.6f, m.y - t), down(m.x - dir * t * 0.6f, m.y + t);
        if (dir > 0) dl->AddTriangleFilled(up, tip, down, look::kText);
        else dl->AddTriangleFilled(up, down, tip, look::kText);
    }
    return hit ? (mx < mid ? -1 : 1) : 0;
}

static bool pressed(ImGuiKey pad, ImGuiKey key) {
    return ImGui::IsKeyPressed(pad, false) || (ImGui::IsKeyPressed(key, false) && !ImGui::GetIO().KeyCtrl);
}

bool catalog_tutorial_draw(float scale, bool pad) {
    if (g_ask) ImGui::OpenPopup(kBox), g_ask = false;
    if (!ImGui::IsPopupOpen(kBox) || !kit::box_begin(kBox, 1160, scale)) return false;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float F = ImGui::GetFontSize(), W = ImGui::GetContentRegionAvail().x, line = roundf(F * 1.45f);
    const ImVec2 o = ImGui::GetCursorScreenPos();
    Icons icons;
    icons_now(&icons, pad);
    // the text's room is the longest page's, so the box stands still from page to page; the picture takes what is left
    int lines = 1;
    for (int i = 0; i < g_view.npages; i++) {
        const char *t = tutorial_view_text(&g_view, i);
        const int n = t ? text_lines(NULL, icons, o, W, line, scale, t) : 1;
        lines = n > lines ? n : lines;
    }
    const float head = roundf(F * 1.75f), foot = ImGui::GetFrameHeight() + px(20, scale), gap = px(12, scale);
    const float room = ImGui::GetIO().DisplaySize.y * 0.92f - 2 * ImGui::GetStyle().WindowPadding.y - head - foot - gap - px(4, scale);
    const float text_h = fminf((float)lines * line, room - F * 6), ph = roundf(fminf(W * 9.0f / 16.0f, room - text_h)), pw = roundf(ph * 16.0f / 9.0f);

    int turn = 0;
    bool done = false;
    if (!ImGui::IsWindowAppearing()) {   // the press that opened it is over
        if (pressed(ImGuiKey_GamepadDpadRight, ImGuiKey_RightArrow) || pressed(ImGuiKey_GamepadR1, ImGuiKey_E)) turn = 1;
        if (pressed(ImGuiKey_GamepadDpadLeft, ImGuiKey_LeftArrow) || pressed(ImGuiKey_GamepadL1, ImGuiKey_Q)) turn = -1;
        if (pressed(ImGuiKey_GamepadFaceDown, ImGuiKey_Enter)) {
            if (g_page + 1 < g_view.npages) turn = 1;
            else done = true;
        }
        if (pressed(ImGuiKey_GamepadFaceRight, ImGuiKey_Escape)) done = true;
        const ImVec2 p = ImGui::GetWindowPos(), s = ImGui::GetWindowSize();
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsMouseHoveringRect(p, ImVec2(p.x + s.x, p.y + s.y), false)) done = true;
    }

    char t[CAT_NAME + 256];
    snprintf(t, sizeof t, menu_text(UI_CAT_PAGE_TUT_PAGE_OF), g_page + 1, g_view.npages);
    const float count = ImGui::CalcTextSize(t).x;
    dl->AddText(ImVec2(o.x + W - count, roundf(o.y + F * 0.25f)), kit::kDim, t);
    const char *title = tutorial_view_text(&g_view, -1);
    if (!title) title = g_name;
    snprintf(t, sizeof t, "%.*s", (int)strcspn(title, "\n"), title);
    kit::fit_text(dl, ImGui::GetFont(), roundf(F * 1.25f), o, look::kText, t, W - count - px(24, scale));

    const ImVec2 a(roundf(o.x + (W - pw) * 0.5f), o.y + head);
    if (const int side = picture(dl, a, ImVec2(a.x + pw, a.y + ph), scale)) turn = side;
    const ImVec2 at(o.x, a.y + ph + gap);
    dl->PushClipRect(ImVec2(at.x - 1, at.y), ImVec2(at.x + W + 1, at.y + text_h), true);
    if (const char *body = tutorial_view_text(&g_view, g_page)) text_lines(dl, icons, at, W, line, scale, body);
    dl->PopClipRect();
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(W, head + ph + gap + text_h + foot));
    kit::Hint h[2];
    int n = 0;
    if (g_view.npages > 1) h[n++] = {"L/R", "Left/Right", menu_text(UI_CAT_PAGE_TUT_HINT_PAGES)};
    h[n++] = {"B", "Esc", menu_text(UI_CAT_P_HINT_CLOSE)};
    kit::footer(h, n, scale, pad);

    const int to = g_page + turn;
    if (turn && to >= 0 && to < g_view.npages) g_page = to, rt_log("catalog: tutorial of %s page %d", g_id, g_page + 1);
    for (int i = g_page - 1; i <= g_page + 1; i += 2)   // there when the page is turned
        if (i >= 0 && i < g_view.npages) catalog_picture_ahead(g_picture[i], CAT_PIC_GALLERY);
    if (done) {
        rt_log("catalog: tutorial of %s closed", g_id);
        ImGui::CloseCurrentPopup();
    }
    kit::box_end();
    return done;
}
