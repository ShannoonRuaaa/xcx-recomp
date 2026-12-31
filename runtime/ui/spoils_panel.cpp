// Battle spoils at Streamlined: what was taken after a fight, in place of the game's window (battle_spoils.c,
// spoils_list.h). A panel low in the middle in the game's own UI look, its frame from the pictures in the mod's folder
// (mods/battle-spoils/art, ui_pic_mod; painted by tools/ui_paint/pieces/spoils_*.toml), drawn the way the game draws its UI: a
// flat dark body, a stepped line that opens into a readout cell for the counts (cyan label, white value, the game's
// numerals), one heavy bright slant and a slate foot. Under the title a short reel steps through the loot one line at a
// time under a cyan plate, every line at one text size, in soft text (a blurred shadow, no hard outline). A rarity bar
// in the game's colors and the item's category icon (from the game's icon sheet) before each name; a key item comes
// first, pops a little and shows a gold chip; copies sold (past a full stack) slide the line right and show Sold in the game's
// caution salmon with a coin and the credits; an Intergalactic item has a starfield chip, an orange glow on its name,
// and while it is in focus a star turns at the row's left and a shimmer crosses the name. A key item or an
// Intergalactic keeps the focus twice as long. About 0.8 s a line (gear 1.2-2.4 s), at least 2.4 s in all; a fight won
// meanwhile adds its loot at the bottom; it fades in and out where it stands and never takes input. Its words are the
// game's own (word), its numbers in the game's numeral font. Gear in focus has a card at the panel's right, a small
// form of the game's own item details: kind, name, rarity, level, Attack or Defense, and its battle traits with their
// tier and what each gives. The numerals, the icons and the frame's pieces are loaded once Battle spoils is
// Streamlined (ui/game_font.cpp, ui/ui_pieces.cpp), the numerals also once a mod that draws a box is on: with neither
// nothing is read or loaded here but the icon sheets, once a button hint needs them (spoils_panel_icons). An overlay because,
// with the window gone, the game has no screen of its own that lists what a fight gave.
#include "ui/spoils_panel.h"
#include "mod_draw.h"
#include "feats.h"
#include "ui/game_font.h"
#include "ui/ui_pieces.h"
#include "ui/button_tiles.h"
#include "imgui_internal.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
#include "ov.h"
#include "platform/platform.h"
#include "fs.h"
#include "spoils_list.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int rt_battle_spoils_on(void);
void gfx_fit_rect(int cw, int ch, int dw, int dh, int out[4]);
}

static uint32_t g_font_gen;   // rt_spoils_list_glyphs as of the atlas
static ImFont *g_numerals;    // the game's numeral font in the atlas, NULL when it couldn't be read

// The game's numerals and icons are read once Battle spoils is Streamlined or Feats is on, the numerals also for a mod that draws a box:
// with none of them nothing is read or loaded.
static bool art_wanted(void) { return rt_battle_spoils_on() || feats_on(); }
static bool g_font_on, g_icons, g_tiles;   // the atlas was made for the panel; the icon sheet is up; so are the button tiles
static bool g_numerals_asked;     // the atlas was made with the numerals, if they can be read
static VkPhysicalDevice g_phys;
static VkDevice g_dev;
static VkQueue g_queue;
static uint32_t g_family;
static VkFormat g_format;
static void assets_up(void);

bool spoils_panel_font_old(void) {
    return g_font_gen != rt_spoils_list_glyphs(NULL) || (mod_draw_boxes() && !g_numerals_asked) || (art_wanted() && (!g_font_on || (g_dev && !g_icons)));
}
bool spoils_panel_live(void) { return rt_spoils_list_live(); }

// The overlay's own font for what it has (the French oe), then the language's system font.
static void names_font(ImFontAtlas *fa, float px, const void *latin, int latin_size);

void spoils_panel_font(ImFontAtlas *fa, float px, const void *latin, int latin_size, const ImWchar *ranges) {
    names_font(fa, px, latin, latin_size);
    g_font_on = art_wanted();
    g_numerals_asked = g_font_on || mod_draw_boxes();
    g_numerals = g_numerals_asked ? game_font_add(fa, px, latin, latin_size, ranges) : NULL;
    if (g_numerals) {
        fa->Build();
        game_font_bake(fa);   // the game's glyphs into the alpha pixels before the upload converts them
    }
    if (g_font_on && g_dev && !g_icons) assets_up();
}

ImFont *spoils_panel_numerals(void) { return g_numerals; }

static void spoils_frame_register(void);

int spoils_panel_pool_need(void) {
    spoils_frame_register();
    button_tiles_register();   // for the pages of mods
    return ui_pieces_pool_need();
}

static void assets_up(void) {   // the icon sheets and the frame's pieces, once Battle spoils is Streamlined or Feats is on
    g_icons = true;
    game_icons_up(g_phys, g_dev, g_queue, g_family);
    if (ui_pieces_pool_need()) ui_pieces_up(g_phys, g_dev, g_queue, g_family, g_format);
}

// The button tiles of the pages of mods, with the first page that opens: at Original nothing else has brought the pieces up.
void spoils_panel_tiles(void) {
    if (!g_dev || g_tiles) return;
    g_tiles = true;
    button_tiles_want();
    if (!g_icons) assets_up();
    else ui_pieces_up(g_phys, g_dev, g_queue, g_family, g_format);
}

// The F1 menu's hints and the mod catalog's tutorial window draw the game's buttons: the sheets alone, the first time one
// asks. Not before the game has mounted its files, or the sheets would stay missing.
static bool g_sheets;
bool spoils_panel_icons(void) {
    if (!g_dev || !*romfs_mount_name()) return false;
    if (!g_sheets && !g_icons) game_icons_up(g_phys, g_dev, g_queue, g_family);
    return g_sheets = true;
}

// Only kept here at Original: the icons and pieces go up with the font made once one of them is on.
void spoils_panel_up(VkPhysicalDevice phys, VkDevice dev, VkQueue q, uint32_t queue_family, VkFormat format) {
    g_phys = phys, g_dev = dev, g_queue = q, g_family = queue_family, g_format = format, g_icons = false;
    if (art_wanted()) assets_up();
}

void spoils_panel_down(VkDevice dev) {
    if (g_icons) ui_pieces_down(dev);
    if (g_icons || g_sheets) game_icons_down(dev);
    g_icons = g_sheets = g_tiles = false, g_dev = VK_NULL_HANDLE;
}

static void names_font(ImFontAtlas *fa, float px, const void *latin, int latin_size) {
    static uint32_t bits[SPOILS_GLYPH_WORDS];
    g_font_gen = rt_spoils_list_glyphs(bits);
    if (!g_font_gen) return;
    static ImVector<ImWchar> ranges;   // read by the atlas until it is built
    ImFontGlyphRangesBuilder b;
    int n = 0;
    for (int c = 0x100; c < 0x10000; c++)
        if (bits[c / 32] >> c % 32 & 1) b.AddChar((ImWchar)c), n++;
    ranges.clear();
    b.BuildRanges(&ranges);
    ImFontConfig lc;
    lc.MergeMode = true;
    lc.FontDataOwnedByAtlas = false;
    fa->AddFontFromMemoryTTF((void *)latin, latin_size, px, &lc, ranges.Data);
    const char *code = ov_language();
    const bool hans = !strcmp(code, "zh-Hans") || !strcmp(code, "zh-CN");
    const char *lang = !strncmp(code, "ko", 2) ? "ko" : strncmp(code, "zh", 2) ? "ja" : hans ? "zh-Hans" : "zh-Hant";
    char path[512];
    uint64_t size = 0;
    uint8_t *data = plat_font_path(lang, path, sizeof path) ? (uint8_t *)plat_file_read(path, &size) : NULL;
    if (data && size > 100) {   // ImGui rejects font data this small
        ImFontConfig sc;
        sc.MergeMode = true;
        sc.FontDataOwnedByAtlas = true;   // freed with the atlas's input data
        fa->AddFontFromMemoryTTF(data, (int)size, px, &sc, ranges.Data);
    } else {
        free(data);
        data = NULL;
    }
    rt_log("battle spoils: %d characters of the game's names asked of %s", n, data ? path : "our font only: no system font");
}

// A word of the panel: the game's own (spoils_list.h), English when the game's isn't there or the font can't show it.
static const char *word(ImFont *f, int w) {
    static const char *const english[SPOILS_WORDS] = {"Battle Spoils", "Items", "Sold", "Important Items",
                                                      "Important Item", "Intergalactic", "Prime", "Unique", "Rare",
                                                      "Common", "Attack", "Defense", "Lv."};
    const char *s = rt_spoils_list_word(w);
    for (const char *p = s; *p;) {
        unsigned ch;
        p += ImTextCharFromUtf8(&ch, p, NULL);
        if (ch >= 0x80 && !f->FindGlyphNoFallback((ImWchar)ch)) return english[w];
    }
    return *s ? s : english[w];
}

// The frame's pieces ("bands"): a 50% backdrop, a darker band behind the
// counts, a dark band per row, the stepped line with a tick ruler, corner tabs on the current row. Sizes are 1080p
// pixels: the pieces are painted one texel per 1080p pixel and scaled like the game's own (tools/ui_paint/pieces).
enum SpoilsPiece {
    SP_LINE_LOW, SP_SIDE, SP_ROW_ON, SP_BACK, SP_COUNTBAND, SP_LINE_HIGH, SP_BAND, SP_ON_DARK, SP_TAB, SP_TICKS, SP_N
};
static const struct { const char *name; int blend, parts; } kSpoilsPieces[SP_N] = {   // parts: 3 stretch sideways
    {"spoils_line_low", UI_BLEND_ADD, 3}, {"spoils_side", UI_BLEND_ADD, 1}, {"spoils_row_on", UI_BLEND_ADD, 3},
    {"spoils_back", UI_BLEND_ALPHA, 3}, {"spoils_countband", UI_BLEND_ALPHA, 3}, {"spoils_line_high", UI_BLEND_ADD, 3},
    {"spoils_band", UI_BLEND_ALPHA, 3}, {"spoils_on_dark", UI_BLEND_ALPHA, 3}, {"spoils_tab", UI_BLEND_ALPHA, 1},
    {"spoils_ticks", UI_BLEND_ADD, 1},
};
static int g_spoils_pic[SP_N] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1};

// Before ImGui's init (vk_up), whether the mod is on or not: the pieces are registered, so the descriptor pool has room for
// them; they are read and uploaded only once it is on (assets_up).
static void spoils_frame_register(void) {
    for (int i = 0; i < SP_N; i++) g_spoils_pic[i] = ui_pic_mod("battle-spoils", kSpoilsPieces[i].name);
}

// 1 when every piece loaded, each in as many parts as it is drawn from (the folder can be edited); else the panel has a plain
// dark body, which every text reads on.
static int spoils_frame_ready(void) {   // asked each frame: the pieces go and come with the overlay's device
    static bool told;
    for (int i = 0; i < SP_N; i++)
        if (ui_pic_pieces(g_spoils_pic[i]) != kSpoilsPieces[i].parts) {
            if (!told) told = true, rt_log("battle spoils: %s is missing or not as painted, a plain body instead", ui_pic_name(g_spoils_pic[i]));
            return 0;
        }
    return 1;
}

// One piece at (x0, y0) in screen pixels, s = screen pixels per 1080p pixel. A three-part piece stretches its middle so
// the whole spans to x1 (ends at their painted size); a single piece is drawn at its painted size (x1 ignored). keep:
// texel rows kept from the top (0 = all), for pieces cropped from their bottom end. fx / fy mirror the piece.
static void spoils_piece(ImDrawList *dl, int which, float x0, float y0, float x1, float s, float al, float keep = 0,
                         bool fx = false, bool fy = false, ImU32 tint = IM_COL32(255, 255, 255, 255)) {
    const int pic = g_spoils_pic[which], n = ui_pic_pieces(pic), blend = kSpoilsPieces[which].blend;
    if (n == 0 || al <= 0) return;
    int a8 = (int)(al * ((tint >> IM_COL32_A_SHIFT) & 0xFF) + 0.5f);
    const ImU32 col = (tint & ~IM_COL32_A_MASK) | ((ImU32)(a8 > 255 ? 255 : a8) << IM_COL32_A_SHIFT);
    int w0 = 0, h = 0;
    ui_pic_size(pic, 0, &w0, &h);
    const float v1 = keep > 0 && keep < h ? keep / h : 1.0f, y1 = y0 + h * v1 * s;
    auto one = [&](int piece, float a, float b) {
        ImVec2 p0(fx ? b : a, fy ? y1 : y0), p1(fx ? a : b, fy ? y0 : y1);
        ui_pic_piece(dl, pic, piece, p0, p1, col, blend, ImVec2(0, 0), ImVec2(1, v1));
    };
    if (n == 1) {
        one(0, x0, x0 + w0 * s);
        return;
    }
    int wr = 0, hr = 0;   // the files' order: left end, right end, middle
    ui_pic_size(pic, 1, &wr, &hr);
    const float l = w0 * s, r = wr * s;
    one(0, x0, x0 + l);
    if (x1 - x0 > l + r) one(2, x0 + l, x1 - r);
    one(1, x1 - r, x1);
}

void spoils_panel_draw(int width, int height, bool behind) {
    RtSpoilsView v;
    enum { MAXL = SPOILS_SHOWN };
    static RtSpoilsLine L[MAXL];
    if (!rt_spoils_list_view(&v, L, MAXL) || v.lines <= 0) return;
    int nl = v.lines < MAXL ? v.lines : MAXL;
    int r[4];
    gfx_fit_rect(16, 9, width, height, r);
    float X = (float)r[0], Y = (float)r[1], W = (float)r[2], H = (float)r[3];
    float ts = v.t_ms / 1000.0f, in = v.in_ms / 1000.0f, out = v.out_ms / 1000.0f, len = v.len_ms / 1000.0f;
    float a = ts < in ? ts / in : ts > len - out ? (len - ts) / out : 1.0f;
    a = a < 0 ? 0 : a > 1 ? 1 : a;
    auto A = [&](int r_, int g_, int b_, float al) { return IM_COL32(r_, g_, b_, (int)(al * a)); };
    auto clamp01 = [](float x) { return x < 0 ? 0.0f : x > 1 ? 1.0f : x; };
    auto ease = [&](float x) { x = clamp01(x); return 1 - (1 - x) * (1 - x) * (1 - x); };
    // loot that joins the list while it fades out brings it back up from where it was
    static struct { int batch; uint32_t t; float a, off, slide; } was;
    const bool going = v.t_ms >= was.t && was.batch;   // the same list as at the last picture
    const float dt = going ? (v.t_ms - was.t) / 1000.0f : 0;
    if (going) a = fminf(a, was.a + dt / in);
    // the reel: each line's own time; the focus moves onto a line at the start of it
    // the first line is held a moment
    float hold = v.hold_ms / 1000.0f, run = len - in - hold - out, tt = ts - in - hold;
    tt = tt < 0 ? 0 : tt > run ? run : tt;
    float start[MAXL], acc = 0;
    for (int i = 0; i < nl; i++) start[i] = acc, acc += L[i].ms / 1000.0f;
    int k = 0;
    while (k + 1 < nl && tt >= start[k + 1]) k++;
    const float move = fminf(0.28f, 0.35f * L[k].ms / 1000.0f);
    float p = k == 0 ? 0 : k - 1 + ease((tt - start[k]) / move);
    // seconds since a line arrived in the focus: negative before, large after
    auto since = [&](int i) { return i < k ? 99.0f : i > k ? -1.0f : tt - start[k] - (k ? move : 0); };
    ImDrawList *dl = behind ? ImGui::GetBackgroundDrawList() : ImGui::GetForegroundDrawList();
    ImFont *f = ImGui::GetFont();
    // the numbers in the game's own numeral font when it loaded (ui/game_font.cpp), else ours
    ImFont *nf = g_numerals ? g_numerals : f;
    const float u_ = H / 720.0f;   // sizes below are pixels of a 720-line picture
    const float px1 = u_ < 1 ? 1 : u_;
    // as tall as the loot needs, at most three rows: one for one line, else three. Held by its bottom edge, so a battle
    // recap above the reel later grows it upward rather than over the party.
    const int rows = nl < 3 ? nl : 3;
    // the window over the lines: the focus sits in the middle row except near the ends, where the cursor moves to the
    // top or bottom row instead, so the panel opens full: no empty row above the first line
    float top = fmaxf(0.0f, fminf(p - (rows - 1) * 0.5f, (float)(nl - rows)));
    // loot that joins gives the window new lines to move to: it slides there
    was.slide = !going ? 0 : was.batch != v.batch ? top - p - was.off : was.slide * expf(-dt * 10);
    top = fmaxf(0.0f, top - was.slide);
    was.batch = v.batch, was.t = v.t_ms, was.a = a, was.off = top - p;
    a *= v.there;
    // the unit: 848 wide in 1080p pixels, bottom edge at 896 (0.83 H), 48 a row from 58; a row fewer takes 48 off the
    // top. Whole pixels, so the pieces sit on the pixel grid.
    const int framed = spoils_frame_ready();
    const float s1 = H / 1080.0f, Hu = 208.0f - 48.0f * (3 - rows);
    const float ux0 = roundf(X + 0.5f * W - 424 * s1), uy0 = roundf(Y + H * (896.0f / 1080.0f) - Hu * s1);
    const float x0 = ux0, x1 = ux0 + 848 * s1, y1 = uy0 + Hu * s1, rh = 48 * s1;
    const float ry0 = uy0 + 58 * s1, ry1 = ry0 + rows * rh;
    const float cy = ry0 + (p - top + 0.5f) * rh;   // the cursor's row
    const float fs = 16.5f * u_, sfs = 14 * u_;
    const int acc_[3] = {225, 120, 72}, keyc[3] = {252, 198, 50}, salmon[3] = {237, 160, 159}, coin[3] = {236, 196, 72};
    // rarity colors by the record's value 1-5 (the game's row picks layout "lay%02d" by it, main+0x5ea424), sampled
    // from
    // the game: Common gray, Rare blue, Unique gold, Prime magenta, Intergalactic orange
    static const int rarity_col[5][3] = {{142, 145, 150}, {70, 168, 233}, {172, 151, 42}, {218, 92, 227},
            {225, 120, 72}};
    float now = ts;   // the reel's own clock
    // how far the cursor is onto a line, 0-1 (full before it stops, so its plate has the line's color on arrival), and
    // in all onto Intergalactics (hot) and key items (lit)
    auto onto = [&](int i) { return clamp01((1 - fabsf((float)i - p)) * 1.5f); };
    float hot = 0, lit = 0;
    for (int i = 0; i < nl; i++) {
        float w = fmaxf(0, 1 - fabsf((float)i - p));
        if (L[i].key) lit += w;
        else if (L[i].rarity >= 5) hot += w;
    }
    hot = clamp01(hot * 1.5f), lit = clamp01(lit * 1.5f);
    // the row's plate there: a flame, its orange shifting between ember and amber
    auto flame = [&](float phase, float lift = 0.0f) {
        float w = 0.5f + 0.5f * sinf(2 * IM_PI * (now * 0.45f + phase)), rr, gg, bb;
        ImGui::ColorConvertHSVtoRGB(0.035f + 0.045f * w, 0.85f - 0.25f * lift, 0.40f + 0.25f * w + 0.35f * lift, rr,
                gg, bb);
        return A((int)(rr * 255), (int)(gg * 255), (int)(bb * 255), 255 * hot);
    };
    // the Intergalactic starfield (style guide, rarity round 2): dark ember, an orange nebula, a rose haze, a few stars
    auto starfield = [&](ImVec2 p0, ImVec2 p1, float al) {
        float w_ = p1.x - p0.x, h_ = p1.y - p0.y;
        dl->AddRectFilled(p0, p1, A(58, 26, 16, al));
        dl->PushClipRect(p0, p1, true);
        for (int j = 4; j >= 1; j--) {
            float s = j / 4.0f;
            dl->AddCircleFilled(ImVec2(p0.x + 0.28f * w_, p0.y + 0.45f * h_), h_ * 0.55f + w_ * 0.18f * s,
                    A(240, 130, 70, al * 0.22f), 24);
            dl->AddCircleFilled(ImVec2(p0.x + 0.78f * w_, p0.y + 0.6f * h_), h_ * 0.45f + w_ * 0.12f * s,
                    A(210, 80, 130, al * 0.14f), 24);
        }
        static const float sx[7] = {0.09f, 0.23f, 0.40f, 0.53f, 0.67f, 0.79f, 0.92f};
        static const float sy[7] = {0.30f, 0.74f, 0.24f, 0.78f, 0.42f, 0.20f, 0.64f};
        for (int j = 0; j < 7; j++) {
            float x = p0.x + sx[j] * w_, y = p0.y + sy[j] * h_, d = px1 * (j & 1 ? 0.6f : 0.9f);
            dl->AddRectFilled(ImVec2(x - d, y - d), ImVec2(x + d, y + d), A(255, 244, 232, al));
        }
        dl->PopClipRect();
        dl->AddRect(p0, p1, A(acc_[0], acc_[1], acc_[2], al * 0.9f), 0, 0, px1);
    };
    // its opening: the backdrop with the panel's fade, the frame a little later and eased, as the game opens a window
    const float a_back = a, a_frame = ts < in ? ease((ts / in - 0.3f) / 0.7f) : a;
    const int cool[3] = {226, 236, 246};
    // soft text, as the game's UI is never razor-clean: no outline, a blurred drop shadow, a faint
    // glow on the cyan labels, slightly soft glyphs in a cool white
    auto stext = [&](ImFont *ff, float fsz, ImVec2 at, const int *c, float al, const char *s_, bool glow) {
        static float ring[12][2], ring8[8][2];   // cos and sin of the shadow's and the glow's angles
        if (!ring[0][0])
            for (int j = 0; j < 12; j++) ring[j][0] = cosf(j * IM_PI / 6), ring[j][1] = sinf(j * IM_PI / 6),
                                         ring8[j % 8][0] = cosf(j % 8 * IM_PI / 4), ring8[j % 8][1] = sinf(j % 8 * IM_PI / 4);
        for (int j = 0; j < 12; j++) {   // the shadow: two rings of faint copies, down and to the right
            const float ox = ring[j][0], oy = ring[j][1];
            dl->AddText(ff, fsz, ImVec2(at.x + px1 + 2.2f * px1 * ox, at.y + 1.3f * px1 + 2.2f * px1 * oy),
                    A(0, 0, 0, al * 0.075f), s_);
            dl->AddText(ff, fsz, ImVec2(at.x + 0.6f * px1 + 1.1f * px1 * ox, at.y + px1 + 1.1f * px1 * oy),
                    A(0, 0, 0, al * 0.12f), s_);
        }
        if (glow)
            for (int j = 0; j < 8; j++) {
                dl->AddText(ff, fsz, ImVec2(at.x + 1.5f * px1 * ring8[j][0], at.y + 1.5f * px1 * ring8[j][1]),
                        A(c[0], c[1], c[2], al * 0.07f), s_);
            }
        for (int j = 0; j < 4; j++)   // the glyphs a touch soft: four copies a fraction of a pixel out, then the text
            dl->AddText(ff, fsz, ImVec2(at.x + (j & 1 ? 0.4f : -0.4f) * px1, at.y + (j & 2 ? 0.4f : -0.4f) * px1),
                    A(c[0], c[1], c[2], al * 0.2f), s_);
        dl->AddText(ff, fsz, at, A(c[0], c[1], c[2], al * 0.88f), s_);
    };
    // a line with a soft glow under it
    auto sline = [&](ImVec2 a0, ImVec2 a1, float w, float al) {
        dl->AddLine(a0, a1, A(205, 228, 245, al * 0.10f), w * 2.2f);   // one faint layer: stacked ones read as stripes
        dl->AddLine(a0, a1, A(cool[0], cool[1], cool[2], al), w);
    };
    // the body and the counts' cell
    const float s = s1, xr = x1;
    if (framed) {
        spoils_piece(dl, SP_BACK, ux0, uy0, xr, s, a_back, Hu);
        spoils_piece(dl, SP_COUNTBAND, ux0 + 294 * s, uy0 + 2 * s, xr, s, a_back);
        for (int r_ = 0; r_ < rows; r_++)   // a band per row slot; the current row's is darker (below)
            spoils_piece(dl, SP_BAND, ux0 + 16 * s, ry0 + (2 + 48 * r_) * s, ux0 + 836 * s, s, a_back);
        spoils_piece(dl, SP_LINE_LOW, ux0, uy0, ux0 + 290 * s, s, a_frame);
        spoils_piece(dl, SP_SIDE, ux0, uy0 + 66 * s, 0, s, a_frame, Hu - 66);
        spoils_piece(dl, SP_LINE_HIGH, ux0 + 290 * s, uy0, xr, s, a_frame);
        spoils_piece(dl, SP_TICKS, ux0 + 7 * s, uy0 + (Hu - 30) * s, 0, s, a_frame);
    } else {
        dl->AddRectFilled(ImVec2(x0, uy0), ImVec2(x1, y1), A(14, 15, 23, 190));
    }
    // the mark (our own line-drawn chest, orange) and the title, on the low run's level, 28 from the unit's top
    const char *title = word(f, SPOILS_TITLE);
    {
        const float tfs = 18 * u_, tcy = uy0 + 28 * s1;
        const float ex = x0 + 16 * s1, ey = tcy - 6 * u_, ew = 16 * u_, eh = 12 * u_, t1 = 1.5f * u_;
        // a soft shadow and an orange glow under the strokes, the strokes a little less hard
        dl->AddRect(ImVec2(ex + px1, ey + 1.3f * px1), ImVec2(ex + ew + px1, ey + eh + 1.3f * px1),
                A(0, 0, 0, 255 * 0.35f), 2 * u_, 0, t1 * 2.2f);
        dl->AddRect(ImVec2(ex, ey), ImVec2(ex + ew, ey + eh), A(acc_[0], acc_[1], acc_[2], 255 * 0.14f), 2 * u_, 0,
                t1 * 3.0f);
        const ImU32 oc = A(acc_[0], acc_[1], acc_[2], 255 * 0.85f);
        dl->AddRect(ImVec2(ex, ey), ImVec2(ex + ew, ey + eh), oc, 2 * u_, 0, t1);
        dl->AddRectFilled(ImVec2(ex, ey + 3 * u_), ImVec2(ex + ew, ey + 3 * u_ + t1), oc);
        dl->AddRectFilled(ImVec2(ex + 6.5f * u_, ey + 3.5f * u_), ImVec2(ex + 9.5f * u_, ey + 7.5f * u_),
                A(238, 246, 255, 255));
        ImVec2 bsz = f->CalcTextSizeA(tfs, FLT_MAX, 0, title);
        stext(f, tfs, ImVec2(x0 + 50 * s1, tcy - bsz.y * 0.5f), cool, 255, title, false);
    }
    // the counts in their cell, kept off the right end: Items n, Sold n · +credits, Key n (cyan label, white value,
    // slanted dividers between)
    char b[160];
    {
        const char *lab[3];
        char val[3][40];
        int np = 0;
        lab[np] = word(f, SPOILS_ITEMS), snprintf(val[np++], 40, "%u", v.items);
        if (v.sold) lab[np] = word(f, SPOILS_SOLD), snprintf(val[np++], 40, "%u \xC2\xB7 +%u", v.sold, v.sold_credits);
        if (v.keys) lab[np] = word(f, SPOILS_KEYS), snprintf(val[np++], 40, "%u", v.keys);
        const float lfs_ = 15 * u_, vfs = 16.5f * u_, mcy = uy0 + 28 * s1;
        const int lab2[3] = {150, 232, 240};
        float hx = ux0 + 824 * s1, wide = 0;
        for (int i = 0; i < np; i++)
            wide += nf->CalcTextSizeA(vfs, FLT_MAX, 0, val[i]).x + f->CalcTextSizeA(lfs_, FLT_MAX, 0,
                    lab[i]).x + (i ? 32 : 6) * u_;
        // too wide for the cell in some languages: the sold copies go, each line of them says so too
        if (np == 3 && hx - wide < ux0 + 352 * s1) lab[1] = lab[2], memcpy(val[1], val[2], sizeof val[1]), np--;
        for (int i = np - 1; i >= 0; i--) {
            ImVec2 vs = nf->CalcTextSizeA(vfs, FLT_MAX, 0, val[i]), ls = f->CalcTextSizeA(lfs_, FLT_MAX, 0, lab[i]);
            hx -= vs.x;
            stext(nf, vfs, ImVec2(hx, mcy - vs.y * 0.5f), cool, 255, val[i], false);
            hx -= 6 * u_ + ls.x;
            stext(f, lfs_, ImVec2(hx, mcy - ls.y * 0.5f), lab2, 255, lab[i], true);
            if (i > 0) {   // a slanted divider, 15 tall, 13 each side
                hx -= 13 * u_;
                const float dh = 7.5f * u_, sk = dh * 0.84f;
                sline(ImVec2(hx + sk, mcy - dh), ImVec2(hx - sk, mcy + dh), 1.6f * u_, 255 * 0.32f);
                hx -= 13 * u_;
            }
        }
    }
    // the current row: the cyan plate (25% additive); light with dark text on a key item, orange on an Intergalactic
    const float cx0 = ux0 + 16 * s1, cx1 = ux0 + 836 * s1;
    const float fy0 = cy - rh * 0.5f;
    spoils_piece(dl, SP_ON_DARK, cx0, fy0 + 2 * s, cx1, s, a_back);   // its darker band
    spoils_piece(dl, SP_ROW_ON, cx0, fy0, cx1, s, a_frame * (1 - fmaxf(hot, lit)));
    const float m = (cx0 + cx1) * 0.5f, fy1 = fy0 + 48 * s;
    if (lit > 0) {
        const ImU32 p0 = A(226, 232, 240, 255 * lit), p1 = A(206, 214, 226, 255 * lit), p2 = A(168, 178, 196,
                255 * lit);
        dl->AddRectFilledMultiColor(ImVec2(cx0, fy0), ImVec2(m, fy1), p0, p1, p1, p0);
        dl->AddRectFilledMultiColor(ImVec2(m, fy0), ImVec2(cx1, fy1), p1, p2, p2, p1);
    }
    if (hot > 0) {
        dl->AddRectFilledMultiColor(ImVec2(cx0, fy0), ImVec2(m, fy1), flame(0.0f), flame(0.25f, 0.4f),
                flame(0.25f, 0.4f), flame(0.0f));
        dl->AddRectFilledMultiColor(ImVec2(m, fy0), ImVec2(cx1, fy1), flame(0.25f, 0.4f), flame(0.5f), flame(0.5f),
                flame(0.25f, 0.4f));
    }
    // two corner tabs, in the game's bar cyan
    const ImU32 tab = IM_COL32((int)(44 + 211 * fmaxf(hot, lit)), (int)(255 - 85 * hot), (int)(255 - 145 * hot), 255);
    spoils_piece(dl, SP_TAB, cx1 - 16 * s, fy0 - 2 * s, 0, s, a_frame, 0, true, false, tab);
    spoils_piece(dl, SP_TAB, cx0 - 4 * s, fy0 + 30 * s, 0, s, a_frame, 0, false, true, tab);
    // the lines, centered on the rows by their distance from the focus, all at one size
    const float bx = cx0 + 12 * s1, nx = cx0 + 30 * s1, rx = ux0 + 824 * s1;
    dl->PushClipRect(ImVec2(x0, ry0), ImVec2(x1, ry1), true);
    for (int i = 0; i < nl; i++) {
        float d = (float)i - p, ad = fabsf(d), out_ = fmaxf(fmaxf(top - i, i - (top + rows - 1)), 0.0f);
        if (out_ >= 1.0f) continue;
        const RtSpoilsLine &ln = L[i];
        const bool legend = ln.rarity >= 5 && !ln.key;
        const float ink = ln.key ? onto(i) : 0;   // dark on a key item's light plate
        const int *rc = rarity_col[(ln.rarity < 1 ? 1 : ln.rarity > 5 ? 5 : ln.rarity) - 1];
        float u = since(i), al = (ad < 0.5f ? 1.0f : 0.62f) * (1 - out_);
        al = clamp01(al) * 255;
        // a key item pops a little in the focus, then settles
        float pop = ln.key && u >= 0 && u < 0.32f ? sinf(IM_PI * u / 0.32f) * 0.12f : 0;
        float lfs = fs * (1 + pop), y = ry0 + (i - top + 0.5f) * rh;
        // copies sold: the line slides right and dims a little once in focus (and stays so after)
        float sold_e = ln.sold && u >= 0 ? ease((u - 0.2f) / 0.3f) : 0;
        float shift = sold_e * 26 * u_, dimf = 1 - 0.35f * sold_e;
        ImVec2 nsz = f->CalcTextSizeA(lfs, FLT_MAX, 0, ln.name);
        float tx = nx + shift, ty = y - nsz.y * 0.5f;
        // the category icon (the item sheet's 36 x 36 cell at 20 px), white like the game's, the name after it
        {
            const float ih = 20 * u_, iw = ih;
            if (game_icon_draw(dl, GAME_SHEET_ITEMS, ln.icon, ImVec2(tx, y - ih * 0.5f), ImVec2(tx + iw, y + ih * 0.5f),
                    A((int)(255 - 227 * ink), (int)(255 - 225 * ink), (int)(255 - 215 * ink), al * dimf)))
                tx += iw + 6 * u_;
        }
        // the rarity bar before the name: 6 wide, 22 tall, in the rarity's color (an Intergalactic's plain orange; the
        // starfield stays on its chip at the right)
        ImVec2 b0(bx + shift, y - 11 * u_), b1(bx + shift + 6 * u_, y + 11 * u_);
        dl->AddRectFilled(b0, b1, A(rc[0], rc[1], rc[2], al * dimf));
        if (legend) {
            // the name light with an orange glow; in focus a bright shimmer passes over it
            for (int j = 0; j < 4; j++) {
                float ox = (j & 1 ? 1 : -1) * 0.8f * u_, oy = (j & 2 ? 1 : -1) * 0.8f * u_;
                dl->AddText(f, lfs, ImVec2(tx + ox, ty + oy), A(225, 120, 72, al * (u >= 0 ? 0.3f : 0.15f)), ln.name);
            }
            dl->AddText(f, lfs, ImVec2(tx, ty), A(255, 241, 228, al), ln.name);
            if (u >= 0) {
                float sw = nsz.x * 0.18f, period = 1.8f, sp = fmodf(now, period) / period;
                float sx = tx - sw + (nsz.x + 2 * sw) * (sp < 0.6f ? sp / 0.6f : 1.2f);
                dl->PushClipRect(ImVec2(sx, ty), ImVec2(sx + sw, ty + nsz.y), true);
                dl->AddText(f, lfs, ImVec2(tx, ty), A(255, 255, 255, al), ln.name);
                dl->PopClipRect();
            }
        } else {
            if (ink < 1) stext(f, lfs, ImVec2(tx, ty), cool, al * dimf * (1 - ink), ln.name, false);
            if (ink > 0) dl->AddText(f, lfs, ImVec2(tx, ty), A(28, 30, 40, al * dimf * ink), ln.name);
        }
        // the count after the name, only when more than one copy is kept
        unsigned kept = ln.count - (ln.sold < ln.count ? ln.sold : ln.count);
        if (kept > 1) {
            snprintf(b, sizeof b, "\xC3\x97%u", kept);
            ImVec2 csz = nf->CalcTextSizeA(lfs, FLT_MAX, 0, b);
            const ImVec2 cp(tx + nsz.x + 12 * u_, y - csz.y * 0.5f);
            if (ink < 1) stext(nf, lfs, cp, cool, al * dimf * (1 - ink), b, false);
            if (ink > 0) dl->AddText(nf, lfs, cp, A(28, 30, 40, al * dimf * ink), b);
        }
        // the right end: a key item's chip, Sold with a coin and the credits, or an Intergalactic chip
        float right = rx, cfs = 11.5f * u_;
        auto chip = [&](const char *txt, const int *col, float pa, float slide) {
            ImVec2 ps = f->CalcTextSizeA(cfs, FLT_MAX, 0, txt);
            float w_ = ps.x + 18 * u_, h_ = ps.y + 4 * u_, cx_ = right - w_ + slide, cy_ = y - h_ * 0.5f;
            dl->AddRectFilled(ImVec2(cx_, cy_), ImVec2(cx_ + w_, cy_ + h_),
                    A(col[0] / 6, col[1] / 6, col[2] / 6, pa * 0.9f));
            dl->AddRect(ImVec2(cx_, cy_), ImVec2(cx_ + w_, cy_ + h_), A(col[0], col[1], col[2], pa), 0, 0, px1);
            dl->AddText(f, cfs, ImVec2(cx_ + 9 * u_, cy_ + 2 * u_), A(col[0], col[1], col[2], pa), txt);
            right = cx_ - 7 * u_;
        };
        float here = ad < 0.5f ? 1.0f : 0.0f;
        if (ln.key) {
            float e = u >= 0 ? ease((u - 0.15f) / 0.25f) : 0;
            chip(word(f, SPOILS_KEY), keyc, al * e * here, (1 - e) * 14 * u_);
        } else if (ln.sold && u >= 0) {
            float e = ease((u - 0.15f) / 0.25f) * here;
            snprintf(b, sizeof b, "+%u", ln.credits);
            ImVec2 csz = nf->CalcTextSizeA(sfs, FLT_MAX, 0, b);
            dl->AddText(nf, sfs, ImVec2(right - csz.x, y - csz.y * 0.5f), A(255, 228, 160, al * e), b);
            right -= csz.x + 7 * u_;
            float cr = 6.5f * u_ * (e < 1 ? e * 1.2f : 1.0f), ccx = right - 6.5f * u_;
            dl->AddCircleFilled(ImVec2(ccx, y), cr, A(coin[0], coin[1], coin[2], al * e), 20);
            dl->AddCircle(ImVec2(ccx, y), cr * 0.62f, A(138, 100, 16, al * e), 20, px1);
            right = ccx - 6.5f * u_ - 7 * u_;
            snprintf(b, sizeof b, "%s %u", word(f, SPOILS_SOLD), ln.sold);
            chip(b, salmon, al * e, (1 - e) * 14 * u_);
        } else if (legend) {
            const char *txt = word(f, SPOILS_LEGENDARY);
            ImVec2 ps = f->CalcTextSizeA(cfs, FLT_MAX, 0, txt);
            float w_ = ps.x + 24 * u_, h_ = ps.y + 4 * u_, cx_ = right - w_, cy_ = y - h_ * 0.5f;
            starfield(ImVec2(cx_, cy_), ImVec2(cx_ + w_, cy_ + h_), al);
            for (int j = 0; j < 4; j++)
                dl->AddText(f, cfs, ImVec2(cx_ + 12 * u_ + (j & 1 ? u_ : -u_), cy_ + 2 * u_ + (j & 2 ? u_ : -u_)),
                        A(225, 120, 72, al * 0.4f), txt);
            dl->AddText(f, cfs, ImVec2(cx_ + 12 * u_, cy_ + 2 * u_), A(255, 241, 228, al), txt);
        }
    }
    dl->PopClipRect();
    // Gear in focus: a card right of the panel, its foot level with the panel's, as tall as it needs (the game's item
    // details in small: kind, name, tier, level, Attack or Defense, battle traits with their tier). One card fades out
    // before the next fades in.
    auto card = [&](const RtSpoilsLine &ln, float al) {
        const RtSpoilsGear &g = ln.gear;
        static const int strip[5][3] = {{63, 66, 73}, {35, 76, 106}, {76, 68, 31}, {96, 45, 104}, {112, 62, 40}},
                         head[5][3] = {{44, 46, 52}, {25, 52, 73}, {52, 47, 24}, {62, 32, 70}, {74, 42, 30}}, label[3] = {126, 219, 229};
        const int tier = ln.rarity < 1 ? 0 : ln.rarity > 5 ? 4 : ln.rarity - 1, *tc = rarity_col[tier];
        const float cw = 426 * s, ch_ = (156 + (g.traits ? 24 + 30 * g.traits : 6)) * s, k_ = 10 * s;
        const float lx = roundf(x1 + 16 * s), rx_ = lx + cw, by = y1, ty = roundf(by - ch_), pad = 15 * s;
        al *= 255;
        const ImVec2 body[5] = {{lx, ty}, {rx_ - k_, ty}, {rx_, ty + k_}, {rx_, by}, {lx, by}};
        dl->AddConvexPolyFilled(body, 5, A(14, 15, 23, al * 0.87f));
        const ImVec2 top_[5] = {{lx, ty}, {rx_ - k_, ty}, {rx_, ty + k_}, {rx_, ty + 33 * s}, {lx, ty + 33 * s}};
        dl->AddConvexPolyFilled(top_, 5, A(strip[tier][0], strip[tier][1], strip[tier][2], al * 0.94f));
        dl->AddRectFilled(ImVec2(lx, ty + 33 * s), ImVec2(rx_, ty + 111 * s), A(head[tier][0], head[tier][1], head[tier][2], al * 0.94f));
        // text held by its middle: returns its width; right: at is its right end; made smaller to fit in room
        auto put = [&](ImFont *ff, float size, float at, float mid, const int *c, const char *t_, bool right, float room) {
            ImVec2 z = ff->CalcTextSizeA(size, FLT_MAX, 0, t_);
            if (room > 0 && z.x > room) size *= room / z.x, z = ff->CalcTextSizeA(size, FLT_MAX, 0, t_);
            stext(ff, size, ImVec2(right ? at - z.x : at, mid - z.y * 0.5f), c, al, t_, false);
            return z.x;
        };
        char n_[16];
        static const int soft[3] = {206, 204, 214};
        game_icon_draw(dl, GAME_SHEET_ITEMS, ln.icon, ImVec2(lx + 9 * s, ty + 4 * s), ImVec2(lx + 35 * s, ty + 30 * s), A(225, 228, 236, al));
        put(f, 21 * s, lx + 43 * s, ty + 17 * s, soft, g.type, false, cw - 43 * s - pad);
        put(f, 24.75f * s, lx + pad, ty + 53 * s, cool, ln.name, false, cw - 2 * pad);
        // the tier's chip over its five-part meter, the level at the right
        static const int tiers[5] = {SPOILS_COMMON, SPOILS_RARE, SPOILS_UNIQUE, SPOILS_PRIME, SPOILS_LEGENDARY};
        const float px_ = lx + pad, py_ = ty + 73 * s, pw = 128 * s, ph = 24 * s;
        dl->AddRectFilled(ImVec2(px_, py_), ImVec2(px_ + pw, py_ + ph), A(tc[0], tc[1], tc[2], al));
        const char *tn = word(f, tiers[tier]);
        float cf = 18.5f * s;
        ImVec2 tz = f->CalcTextSizeA(cf, FLT_MAX, 0, tn);
        if (tz.x > pw - 8 * s) cf *= (pw - 8 * s) / tz.x, tz = f->CalcTextSizeA(cf, FLT_MAX, 0, tn);
        dl->AddText(f, cf, ImVec2(px_ + (pw - tz.x) * 0.5f, py_ + (ph - tz.y) * 0.5f), A(18, 16, 22, al), tn);
        for (int j = 0; j < 5; j++) {
            const float mx = px_ + j * (pw + 3 * s) / 5, on_ = j <= tier;
            dl->AddRectFilled(ImVec2(mx, py_ + ph + 4 * s), ImVec2(mx + pw / 5 - 3 * s, py_ + ph + 6 * s),
                              on_ ? A(tc[0], tc[1], tc[2], al) : A(88, 86, 96, al * 0.6f));
        }
        snprintf(n_, sizeof n_, "%d", g.level);
        const float lw = put(nf, 26 * s, rx_ - pad, ty + 87 * s, cool, n_, true, 0);
        put(f, 22 * s, rx_ - pad - lw - 8 * s, ty + 87 * s, cool, word(f, SPOILS_LV), true, 0);
        snprintf(n_, sizeof n_, "%d", g.value);
        const float vw = put(nf, 26 * s, rx_ - pad, ty + 134 * s, cool, n_, true, 0);
        put(f, 24 * s, lx + pad, ty + 134 * s, label, word(f, g.armor ? SPOILS_DEFENSE : SPOILS_ATTACK), false, cw - 3 * pad - vw);
        if (g.traits) dl->AddRectFilled(ImVec2(lx + 12 * s, ty + 156 * s), ImVec2(rx_ - 12 * s, ty + 156 * s + px1), A(90, 104, 128, al * 0.75f));
        for (int j = 0; j < g.traits; j++) {
            // the name ends in the trait's tier (I to XX): that part after it in the gear's color
            const float my = ty + (180 + 30 * j) * s;
            char nm[sizeof g.trait[0]];
            snprintf(nm, sizeof nm, "%s", g.trait[j]);
            // Japanese and Chinese write it in the Roman numeral characters (U+2160 to U+216B, three bytes each): as
            // letters
            static const char *const roman[12] = {"I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X", "XI", "XII"};
            char tail[24] = "";
            for (size_t n = strlen(nm); n >= 3 && !memcmp(nm + n - 3, "\xE2\x85", 2) && (unsigned char)nm[n - 1] - 0xA0u < 12; n -= 3) {
                char more[sizeof tail];
                snprintf(more, sizeof more, "%s%.10s", roman[(unsigned char)nm[n - 1] - 0xA0], tail);
                memcpy(tail, more, sizeof tail);
                nm[n - 3] = 0;
            }
            snprintf(nm + strlen(nm), sizeof nm - strlen(nm), "%s", tail);
            // after a space, or in some languages right after an arrow
            size_t e = strlen(nm), b0_ = e;
            while (b0_ && strchr("IVX", nm[b0_ - 1])) b0_--;
            char grade[12] = "";
            if (b0_ && b0_ < e && e - b0_ < sizeof grade && (nm[b0_ - 1] == ' ' || (nm[b0_ - 1] & 0x80))) {
                memcpy(grade, nm + b0_, e - b0_ + 1);
                nm[nm[b0_ - 1] == ' ' ? b0_ - 1 : b0_] = 0;
            }
            const float gw = *grade ? f->CalcTextSizeA(23 * s, FLT_MAX, 0, grade).x + 9 * s : 0;
            dl->AddRectFilled(ImVec2(lx + pad, my - 3.5f * s), ImVec2(lx + pad + 7 * s, my + 3.5f * s), A(label[0], label[1], label[2], al));
            // what it gives, at the right, in the game's numerals when they have every character
            ImFont *af = nf;
            for (const char *q = g.amount[j]; *q; q++)
                if (*q != ' ' && !nf->FindGlyphNoFallback((ImWchar)(unsigned char)*q)) af = f;
            const float aw = *g.amount[j] ? put(af, 22 * s, rx_ - pad, my, cool, g.amount[j], true, 0) + 12 * s : 0;
            const float nw = put(f, 22 * s, lx + pad + 16 * s, my, cool, nm, false, cw - 2 * pad - 16 * s - gw - aw);
            if (*grade) put(f, 23 * s, lx + pad + 25 * s + nw, my, tier ? tc : cool, grade, false, 0);
        }
        const ImVec2 rim[5] = {{lx, by}, {lx, ty}, {rx_ - k_, ty}, {rx_, ty + k_}, {rx_, by}};
        dl->AddPolyline(rim, 5, A(150, 164, 188, al * 0.84f), 0, 2 * s);
    };
    for (int i = 0; i < nl; i++)
        if (float w = clamp01(1 - 2 * fabsf((float)i - p)); L[i].gear.known && w > 0) card(L[i], w);
    // an Intergalactic in focus: a white four-point star turning at the row's left edge, with an orange glow
    if (hot > 0) {
        float rot = now * 1.96f, sx = cx0, sr = 8 * u_ * hot;
        auto star = [&](float rr, ImU32 col) {
            float w = rr * 0.25f;
            for (int j = 0; j < 2; j++) {
                float ang = rot + j * IM_PI * 0.5f, c_ = cosf(ang), s_ = sinf(ang);
                ImVec2 tip(c_ * rr, s_ * rr), side(-s_ * w, c_ * w);
                dl->AddQuadFilled(ImVec2(sx + tip.x, cy + tip.y), ImVec2(sx + side.x, cy + side.y),
                                  ImVec2(sx - tip.x, cy - tip.y), ImVec2(sx - side.x, cy - side.y), col);
            }
        };
        dl->AddCircleFilled(ImVec2(sx, cy), sr * 0.7f, A(255, 154, 64, 60), 24);
        star(sr * 1.5f, A(255, 154, 64, 70));
        star(sr * 1.15f, A(255, 180, 110, 130));
        star(sr, A(255, 252, 244, 255));
    }
}
