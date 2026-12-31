// The Catalog tab's Updates filter (ui/catalog_updates.h).
#include "ui/catalog_updates.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"   // NavId, NavCursorVisible

#include "ui/menu_look.h"

extern "C" {
#include "mod_catalog_many.h"
#include "mod_catalog_news.h"
#include "mod_catalog_queue.h"
#include "ui_plural.h"
#include "ui_text.h"
}

extern "C" void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static float px(float v, float scale) { return roundf(v * scale); }

static CatGetMany g_all;              // what Update all takes
static int g_left[CAT_MODS_MAX], g_left_n;
static uint64_t g_gen = ~0ull;
static bool (*g_job_words)(const CatJob &j, char *out, size_t cap);

static void refresh(void) {
    if (g_gen == cat_generation()) return;
    g_gen = cat_generation();
    cat_updates_get(&g_all, g_left, &g_left_n);
}

static bool by_hand(const CatRow *r) { return (r->flags & (CAT_F_UPDATE | CAT_F_UPDATE_PAGE)) == CAT_F_UPDATE_PAGE; }
static bool has_update(const CatRow *r) { return (r->flags & CAT_F_UPDATE) != 0; }

// ---- a row

static float plate_h(float scale) { return px(46, scale); }
static float pad_x(float scale) { return px(15, scale); }
static float line_h(void) { return ImGui::GetFontSize() * 1.25f; }

// The line under the plate; false when it has none.
static bool news_line(int row, char *out, size_t cap) {
    const CatRow *r = cat_row(row);
    out[0] = 0;
    if (by_hand(r) || !has_update(r)) return false;
    const int state = cat_news(row, out, cap);
    if (state != CAT_NEWS_HERE)
        snprintf(out, cap, "%s", menu_text(state == CAT_NEWS_READING ? UI_CAT_QUEUE_NEWS_READING : state == CAT_NEWS_OFFLINE ? UI_CAT_QUEUE_NEWS_OFFLINE
                                                                                                                               : UI_CAT_QUEUE_NEWS_NONE));
    return true;
}

static float row_h(int row, float w, float scale) {
    char t[640];
    float h = plate_h(scale) + px(6, scale);
    if (!news_line(row, t, sizeof t)) return h;
    const bool two = ImGui::CalcTextSize(t).x > w - pad_x(scale) * 2 || strchr(t, '\n');
    return h + px(4, scale) + line_h() * (two ? 2 : 1) + px(10, scale);
}

// Another version is here and comes at the next start of the game: the mod runs.
static bool at_start(const CatRow *r) { return !has_update(r) && (r->waits & CAT_WAITS_QUEUED); }

static void row_draw(ImDrawList *dl, int row, ImVec2 a, float w, float scale, bool focused, bool hovered) {
    const CatRow *r = cat_row(row);
    const ImVec2 b(a.x + w, a.y + plate_h(scale));
    ImFont *f = ImGui::GetFont();
    const float F = ImGui::GetFontSize(), pad = pad_x(scale), ty = roundf((a.y + b.y - F) * 0.5f);
    dl->AddRectFilled(a, b, focused ? look::kCursor : hovered ? look::kPlateHover : look::kPlate);
    if (focused) dl->AddRect(a, b, look::kRim, 0, 0, fmaxf(2.0f, 2 * scale));
    char right[160] = "", num[24];
    CatJob job;
    cat_row_job(row, &job);
    if (by_hand(r)) snprintf(right, sizeof right, "%s", menu_text(UI_CAT_QUEUE_UPD_BY_HAND));
    else if (g_job_words(job, right, sizeof right)) {}
    else if (cat_queue_waits(r->id)) snprintf(right, sizeof right, "%s", menu_text(UI_CAT_QUEUE_WAITING));
    else if (at_start(r)) snprintf(right, sizeof right, "%s", menu_text(UI_CAT_PAGE_NEXT_START));
    else if (cat_update_went_back(r)) snprintf(right, sizeof right, "%s", menu_text(UI_CAT_QUEUE_UPD_WENT_BACK));
    else if (!has_update(r)) snprintf(right, sizeof right, "%s", menu_text(UI_CAT_QUEUE_UPD_DONE));
    else if (r->size) snprintf(right, sizeof right, menu_text(UI_CAT_QUEUE_MB), kit::megabytes(r->size, num));
    const float rw = f->CalcTextSizeA(F, FLT_MAX, 0, right).x, end = b.x - pad - rw;
    dl->AddText(f, F, ImVec2(end, ty), at_start(r) ? kit::kHealthNote : has_update(r) || by_hand(r) ? kit::kDim : kit::kHealthOk, right);
    char versions[CAT_VERSION * 2 + 8];
    if (by_hand(r)) versions[0] = 0;
    else if (at_start(r) && r->wait_version[0]) snprintf(versions, sizeof versions, "%s -> %s", r->version, r->wait_version);
    else if (has_update(r)) snprintf(versions, sizeof versions, "%s -> %s", r->version, r->update_version);
    else snprintf(versions, sizeof versions, "%s", r->version);
    const float vw = f->CalcTextSizeA(F, FLT_MAX, 0, versions).x, room = end - pad - (a.x + pad) - (vw ? vw + px(12, scale) : 0);
    const float nw = fminf(f->CalcTextSizeA(F, FLT_MAX, 0, r->name).x, room);
    kit::fit_text(dl, f, F, ImVec2(a.x + pad, ty), by_hand(r) ? look::kDisabled : look::kText, r->name, room);
    if (vw) dl->AddText(f, F, ImVec2(a.x + pad + nw + px(12, scale), ty), look::kLabel, versions);
    char t[640];
    if (news_line(row, t, sizeof t))
        kit::fit_text2(dl, f, F, ImVec2(a.x + pad, b.y + px(8, scale)), line_h(), kit::kDim, t, w - pad * 2);
}

// ---- the list

CatalogUpdates catalog_updates_draw(const int *rows, int n, int *focus, float height, float scale,
                                    bool (*job_words)(const CatJob &j, char *out, size_t cap)) {
    CatalogUpdates out = {};
    static int last_frame = -10;
    if (last_frame < ImGui::GetFrameCount() - 1) cat_news_again();
    last_frame = ImGui::GetFrameCount();
    g_job_words = job_words;
    refresh();
    const float top = ImGui::GetCursorPosY();
    const int all = g_all.n + g_left_n;
    char head[120], num[24];
    bool listed = false;   // rows Update all does not take: the list is not empty, and nothing is said of it
    for (int i = 0; i < n; i++) listed |= by_hand(cat_row(rows[i])) || at_start(cat_row(rows[i])) || cat_update_went_back(cat_row(rows[i]));
    size_t k = all ? (size_t)snprintf(head, sizeof head, menu_text(ui_plural_id(menu_lang(), all, UI_CAT_QUEUE_UPD_ONE, UI_CAT_QUEUE_UPD)), all)
                   : (size_t)snprintf(head, sizeof head, "%s", listed ? "" : menu_text(UI_CAT_QUEUE_UPD_NO));
    if (all && g_all.bytes) {
        k += (size_t)snprintf(head + k, sizeof head - k, ", ");
        snprintf(head + k, sizeof head - k, menu_text(UI_CAT_QUEUE_MB), kit::megabytes(g_all.bytes, num));
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(look::kLabel), "%s", head);
    int waiting = 0;
    for (int i = 0; i < g_all.n; i++) waiting += cat_queue_waits(cat_row(g_all.row[i])->id) != 0;
    if (all) {
        const char *label = menu_text(UI_CAT_QUEUE_UPD_ALL);
        const float bw = kit::bar_button_width(label, scale), w = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize;
        ImGui::SetCursorPosY(top);
        const ImVec2 c = ImGui::GetCursorScreenPos(), a(c.x + w - bw, c.y), b(c.x + w, c.y + ImGui::GetFrameHeight());
        char id[160];
        snprintf(id, sizeof id, "%s###cat_update_all", label);
        out.all = kit::bar_button(id, label, a, b, scale, g_all.n && waiting == g_all.n, true);
        out.on_all = GImGui->NavCursorVisible && GImGui->NavId == ImGui::GetID(id);
        ImGui::SetCursorScreenPos(ImVec2(c.x, b.y));
        ImGui::Dummy(ImVec2(0, px(4, scale)));
    }
    const kit::GridRows list = {row_h, row_draw};
    out.ev = kit::grid("##catalog_updates", rows, n, focus, 0, height - (ImGui::GetCursorPosY() - top), scale, &list);
    return out;
}

void catalog_updates_all(char *note, size_t cap) {
    refresh();
    const int taken = cat_get_many_add(&g_all, NULL);
    rt_log("catalog: Update all: %d to the queue, %d left out", taken, g_left_n);
    note[0] = 0;
    size_t k = 0;
    for (int i = 0; i < g_left_n && k + 1 < cap; i++) {
        static CatGetPlan plan;
        const char *why = cat_get_update(g_left[i], &plan) ? "" : plan.cant_why;
        const int got = snprintf(note + k, cap - k, "%s%s%s%s", k ? "  " : "", cat_row(g_left[i])->name, why[0] ? ": " : "", why);
        k = (size_t)got < cap - k ? k + (size_t)got : cap - 1;
    }
}
