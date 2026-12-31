// The catalog's installs on screen (ui/catalog_queue.h).
#include "ui/catalog_queue.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "imgui.h"

#include "ui/catalog_kit.h"
#include "ui/catalog_saves.h"
#include "ui/catalog_tabs.h"
#include "ui/menu_look.h"

extern "C" {
#include "mod_catalog_job.h"
#include "mod_catalog_queue.h"
#include "mod_catalog_source.h"
#include "mod_found.h"
#include "mod_library.h"
#include "platform/platform.h"
#include "test_hooks.h"
#include "ui_plural.h"
#include "ui_text.h"
}

extern "C" void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static float px(float v, float scale) { return roundf(v * scale); }

using kit::megabytes;

// ---- the question

static struct {
    bool want, up;      // open it; it waits for an answer
    char id[CAT_ID];    // the mod
    char name[CAT_NAME];   // ... of files
    bool files;         // from the files the player downloaded (mod_catalog_found.h)
    bool update;        // it is here: its new version, on or off as it is
    CatGetPlan plan;
    bool can;           // plan is one that can be had
    uint64_t gen;       // the rows (cat_generation) it was worked out from
    CatSavesAsk saves;  // what the change says about the player's saves
    int main;           // the mod's row
    bool open_failed;   // no browser came up
    int copied;         // Copy link: 1 on the clipboard, -1 it could not be put there
} g_q;

// Works the plan out again from the rows as they are; false when the mod is gone.
static bool look_again(void) {
    g_q.gen = cat_generation();
    g_q.main = cat_find(g_q.id);
    if (g_q.main < 0) return false;
    if (g_q.files) {   // all of one mod, and nothing goes off for it
        cat_saves_ask_files(g_q.main, &g_q.saves);
        return g_q.can = cat_own_plan(g_q.main, &g_q.plan) != 0;
    }
    if (g_q.update) {
        g_q.can = cat_get_update(g_q.main, &g_q.plan) != 0;
        if (g_q.can && !g_q.plan.n) return false;   // it came another way
        if (g_q.can && !cat_row(g_q.main)->on) cat_get_only_fetched(&g_q.plan);
    } else g_q.can = cat_get_plan(g_q.main, &g_q.plan) != 0;
    int on[CAT_GET_MAX], off[CAT_GET_MAX], n = 0, m = 0;
    for (int i = 0; i < g_q.plan.n; i++) {
        const CatSetting *part = cat_setting(cat_part_setting(g_q.plan.item[i].id));   // one part of an entry: its row
        on[n++] = part ? part->row : cat_find(g_q.plan.item[i].id);
    }
    for (int i = 0; i < g_q.plan.off_n; i++) off[m++] = cat_find(g_q.plan.off[i]);
    cat_saves_ask(on, n, off, m, &g_q.saves);
    return true;
}

bool catalog_queue_ask(int row) {
    const CatRow *r = cat_row(row);
    CatJob job;
    if (!r) return false;
    CatQueueStatus s;
    cat_queue_status(&s);
    if (cat_queue_waits(r->id) || (cat_row_job(row, &job) == CAT_JOB_INSTALLING && !s.canceled)) return true;   // it is on its way
    snprintf(g_q.id, sizeof g_q.id, "%s", r->id);
    g_q.update = g_q.files = false;
    look_again();
    const bool here = !(r->flags & CAT_F_AVAILABLE);
    if (here && (!g_q.can || !g_q.plan.fetch)) return false;
    if (g_q.can && g_q.plan.fetch == 1 && !here) return cat_queue_add(&g_q.plan, 0), true;   // a full queue says so itself
    g_q.want = true, g_q.open_failed = false, g_q.copied = 0;
    rt_log("catalog: asks about installing %s: %d to download, %d go off%s%s", r->id, g_q.plan.fetch, g_q.plan.off_n,
           g_q.can ? "" : ", can't be had: ", g_q.can ? "" : g_q.plan.cant_id);
    return true;
}

void catalog_queue_update(int row) {
    const CatRow *r = cat_row(row);
    CatJob job;
    if (!r || !(r->flags & CAT_F_UPDATE) || cat_queue_waits(r->id) || cat_row_job(row, &job) == CAT_JOB_INSTALLING || job.state == CAT_JOB_UPDATING) return;
    snprintf(g_q.id, sizeof g_q.id, "%s", r->id);
    g_q.update = true, g_q.files = false;
    if (!look_again()) return;
    if (g_q.can && g_q.plan.n == 1 && !g_q.plan.off_n && !g_q.plan.on_why[0]) {
        cat_queue_add(&g_q.plan, r->on);
        return;
    }
    g_q.want = true, g_q.open_failed = false, g_q.copied = 0;
    rt_log("catalog: asks about updating %s: %d to download, %d go off%s%s", r->id, g_q.plan.fetch, g_q.plan.off_n, g_q.can ? "" : ", can't be had: ",
           g_q.can ? "" : g_q.plan.cant_id);
}

void catalog_queue_downloads(void) {
    static bool once;
    if (!once && TEST_HOOKS_ON()) {   // a scripted run never reads the player's own Downloads folder
        const char *folder = test_key("XCX_CATALOG_DOWNLOADS");
        mod_found_downloads(folder ? folder : "");
    }
    once = true;
}

const CatOwn *catalog_queue_own(int row) {
    catalog_queue_downloads();
    return cat_own_show(row);
}

// The mod or its files went away before they were installed: the queue's note says so.
static void files_gone(void) { cat_queue_add_files(&g_q.plan, 0, g_q.id, g_q.name, NULL); }

// The files of the plan to the queue; the player said yes.
static void add_files(bool turn_on) {
    const CatRow *r = cat_row(g_q.main);
    cat_queue_add_files(&g_q.plan, turn_on, r->id, r->name, cat_own_files(g_q.main, &g_q.plan));
}

void catalog_queue_files(int row) {
    const CatRow *r = cat_row(row);
    CatJob job;
    if (!r || cat_queue_waits(r->id) || cat_row_job(row, &job) == CAT_JOB_INSTALLING || job.state == CAT_JOB_UPDATING) return;
    snprintf(g_q.id, sizeof g_q.id, "%s", r->id), snprintf(g_q.name, sizeof g_q.name, "%s", r->name);
    const CatOwn *o = cat_own(row);
    g_q.files = true, g_q.update = o && o->newer && o->newer == o->found;
    if (!look_again()) return files_gone();
    if (g_q.update) return add_files(false);   // on or off as it is: nothing to ask
    g_q.want = true, g_q.open_failed = false, g_q.copied = 0;
    rt_log("catalog: asks about installing %s: %d downloaded files", r->id, g_q.plan.n);
}

static void gap(float h, float scale) { ImGui::Dummy(ImVec2(0, px(h, scale))); }

// One mod of the list: its name and version, what happens to it at the right.
static void item_row(const CatGetItem &it, bool main, float scale) {
    const float w = ImGui::GetContentRegionAvail().x, h = px(46, scale), pad = px(15, scale);
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, look::kPlate);
    char num[24], size[48] = "", right[200];
    if (it.size) snprintf(size, sizeof size, menu_text(UI_CAT_QUEUE_MB), megabytes(it.size, num));
    if (it.act == CAT_GET_ON) snprintf(right, sizeof right, "%s", main ? "" : menu_text(UI_CAT_QUEUE_TURNS_ON));
    else if (main) snprintf(right, sizeof right, "%s", size);
    else {
        const bool update = it.act == CAT_GET_UPDATE;
        snprintf(right, sizeof right, menu_text(size[0] ? update ? UI_CAT_QUEUE_UPDATED : UI_CAT_QUEUE_NEEDED
                                                        : update ? UI_CAT_QUEUE_UPDATED_PLAIN : UI_CAT_QUEUE_NEEDED_PLAIN), size);
    }
    if (it.act != CAT_GET_ON && cattab::runs_script(cat_find(it.id))) {
        char rest[sizeof right];
        snprintf(rest, sizeof rest, "%s", right);
        snprintf(right, sizeof right, "%s%s%s", menu_text(UI_CAT_SETS_RUNS_SCRIPT), rest[0] ? "   " : "", rest);
    }
    const ImVec2 rs = ImGui::CalcTextSize(right);
    const float ty = roundf((a.y + b.y - rs.y) * 0.5f);
    dl->AddText(ImVec2(b.x - pad - rs.x, ty), kit::kDim, right);
    char left[CAT_NAME + CAT_VERSION + 2];
    snprintf(left, sizeof left, "%s %s", it.name, it.version);
    dl->PushClipRect(a, ImVec2(b.x - pad * 2 - rs.x, b.y), true);
    dl->AddText(ImVec2(a.x + pad, ty), look::kText, left);
    dl->PopClipRect();
    ImGui::Dummy(ImVec2(w, h));
    gap(2, scale);
}

// Why the mod can't be had, with the address of the one that is on another site. True when the box is done.
static bool cant_body(float scale) {
    const CatGetPlan &p = g_q.plan;
    const CatRow *r = cat_row(g_q.main), *stop = cat_row(cat_find(p.cant_id));
    char t[CAT_NAME + 440];
    snprintf(t, sizeof t, menu_text(g_q.update ? UI_CAT_QUEUE_CANT_UPDATE : UI_CAT_QUEUE_CANT), r->name);
    kit::centered(t, look::kLabel);
    kit::rule(scale);
    if (!strcmp(p.cant_id, r->id)) snprintf(t, sizeof t, "%s", p.cant_why);
    else snprintf(t, sizeof t, "%s: %s", p.cant_name, p.cant_why);
    kit::centered(t, look::kText);
    // a mod with its own page, or an entry in parts that lacks one
    const bool site = stop && ((stop->flags & CAT_F_PARTS) || ((stop->flags & CAT_F_AVAILABLE) && (stop->flags & CAT_F_MANUAL))) && !strncmp(stop->homepage, "https://", 8);
    if (site) kit::centered(stop->homepage, kit::kDim);
    if (g_q.open_failed) kit::centered(menu_text(UI_CAT_GRID_OPEN_FAILED), kit::kHealthNote);
    if (g_q.copied) kit::centered(menu_text(g_q.copied > 0 ? UI_CAT_GET_COPIED : UI_CAT_GET_COPY_FAILED), g_q.copied > 0 ? kit::kHealthOk : kit::kHealthNote);
    gap(18, scale);
    if (site) {
        if (kit::choice(menu_text(UI_CAT_GRID_OPEN_PAGE), scale, true)) {
            g_q.open_failed = !plat_open_url(stop->homepage), g_q.copied = 0;
            rt_log("catalog: %s's page %s%s", stop->id, stop->homepage, g_q.open_failed ? ": could not start the browser" : "");
            if (!g_q.open_failed) return true;
        }
        gap(4, scale);
        if (kit::choice(menu_text(UI_CAT_GET_COPY), scale, false)) g_q.copied = plat_clipboard_set(stop->homepage) ? 1 : -1, g_q.open_failed = false;
        gap(4, scale);
    }
    return kit::choice(menu_text(UI_CAT_OK), scale, !site);
}

// The question about a plan; the answer (CAT_QUEUE_*), -1 none yet. more: it grew since the player said yes.
static int plan_body(const CatGetPlan &p, bool more, float scale) {
    enum { SHOWN = 6 };   // more would push the answers off a 1280x800 screen
    const CatRow *r = cat_row(g_q.main);
    const bool here = !(r->flags & CAT_F_AVAILABLE);
    char t[700], num[24];
    snprintf(t, sizeof t, menu_text(g_q.update ? UI_CAT_QUEUE_ASK_UPDATE : here && !g_q.files ? UI_CAT_CONFIRM_ON : UI_CAT_QUEUE_ASK), r->name);
    kit::centered(t, look::kText);
    kit::rule(scale);
    if (more) kit::centered(menu_text(UI_CAT_QUEUE_MORE_NOW), kit::kHealthNote);
    const int needed = g_q.files ? 0 : here && !g_q.update ? p.fetch : p.fetch - 1;
    size_t k = 0;
    if (needed)
        k = (size_t)snprintf(t, sizeof t, menu_text(ui_plural_id(menu_lang(), needed, UI_CAT_QUEUE_NEEDS_ONE, UI_CAT_QUEUE_NEEDS)), needed);
    t[k] = 0;
    if (p.bytes && !(g_q.files && p.n == 1)) {   // its row says it
        if (k) t[k++] = ' ';
        snprintf(t + k, sizeof t - k, menu_text(UI_CAT_QUEUE_IN_ALL), megabytes(p.bytes, num));
    }
    if (t[0]) kit::centered(t, look::kText);
    gap(10, scale);
    const int shown = p.n > SHOWN ? SHOWN - 1 : p.n;
    for (int i = 0; i < shown; i++) item_row(p.item[g_q.files ? i : i ? i - 1 : p.n - 1], g_q.files || !i, scale);   // the mod itself, then what it needs
    if (p.n > shown) {
        snprintf(t, sizeof t, menu_text(UI_CAT_QUEUE_AND_MORE), p.n - shown);
        kit::centered(t, kit::kDim);
    }
    gap(6, scale);
    if (p.off_n) {
        int off[CAT_GET_MAX], n = 0;
        for (int i = 0; i < p.off_n; i++)
            if (cat_find(p.off[i]) >= 0) off[n++] = cat_find(p.off[i]);
        if (n) {
            kit::centered(menu_text(UI_CAT_ALSO_OFF), look::kLabel);
            kit::names_line(off, NULL, n);
            ImGui::Spacing();
        }
    }
    catsaves::ask_body(g_q.saves, g_q.main, scale);
    if (p.on_why[0]) kit::centered(p.on_why, kit::kHealthNote);
    else if (r->applies >= CAT_APPLIES_LOAD) kit::centered(menu_text(r->applies == CAT_APPLIES_RESTART ? UI_CAT_NEXT_START : UI_CAT_NEXT_LOAD), kit::kDim);
    gap(10, scale);
    int answer = -1;
    const bool wary = g_q.saves.saves > 0;   // with saves at stake the cursor starts on the answer that changes nothing
    if (g_q.update) {
        if (kit::choice(menu_text(UI_MODS_UPDATE), scale, !wary)) answer = CAT_QUEUE_YES;
        gap(4, scale);
    } else if (!p.on_why[0]) {
        if (kit::choice(menu_text(UI_CAT_QUEUE_YES_ON), scale, !wary)) answer = CAT_QUEUE_YES_ON;
        gap(4, scale);
    }
    if (!g_q.update) {
        if (kit::choice(menu_text(UI_CAT_QUEUE_YES), scale, p.on_why[0] && !wary)) answer = CAT_QUEUE_YES;
        gap(4, scale);
    }
    if (kit::choice(menu_text(UI_CAT_NO), scale, wary)) answer = CAT_QUEUE_NO;
    catsaves::wary_cursor(g_q.saves);
    return answer;
}

static void question(float scale) {
    const char *id = "##cat_install";
    const bool changed = cat_queue_plan() != NULL && [] { CatQueueStatus s; return cat_queue_status(&s) == CAT_QUEUE_CHANGED; }();
    if (changed && !g_q.want && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {   // the queue asks about its own again
        const CatGetPlan *p = cat_queue_plan();
        snprintf(g_q.id, sizeof g_q.id, "%s", p->item[p->n - 1].id);
        g_q.update = p->item[p->n - 1].act == CAT_GET_UPDATE, g_q.files = false;
        g_q.open_failed = false, g_q.copied = 0;
        if (look_again()) g_q.want = true;
        else cat_queue_answer(CAT_QUEUE_YES);   // gone, or here by now: the queue finds that out itself, and its note says it
    }
    // up, but gone: the question before a folder is replaced (ui/catalog_replace.cpp) came over it
    if (g_q.want || (g_q.up && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))) ImGui::OpenPopup(id), g_q.want = false, g_q.up = true;
    if (!kit::box_begin(id, 960, scale)) return;
    bool done = g_q.gen != cat_generation() && !look_again();   // the rows were built anew under the box
    const CatGetPlan *of_queue = changed ? cat_queue_plan() : NULL;
    if (of_queue && strcmp(of_queue->item[of_queue->n - 1].id, g_q.id)) of_queue = NULL;
    if (done) {
        if (of_queue) cat_queue_answer(CAT_QUEUE_YES);
        else if (g_q.files) files_gone();
    } else if (!g_q.can) {
        done = cant_body(scale) || kit::cancelled();
        if (done && of_queue) cat_queue_answer(CAT_QUEUE_NO);
    } else {
        int answer = plan_body(of_queue ? *of_queue : g_q.plan, of_queue != NULL, scale);
        if (kit::cancelled()) answer = CAT_QUEUE_NO;
        done = answer >= 0;
        if (done) {
            rt_log("catalog: install %s: %s", g_q.id, answer == CAT_QUEUE_NO ? "canceled" : answer == CAT_QUEUE_YES_ON ? "and turn on" : "only");
            if (of_queue) cat_queue_answer(answer);
            else if (g_q.files && answer != CAT_QUEUE_NO) add_files(answer == CAT_QUEUE_YES_ON);
            else if (answer != CAT_QUEUE_NO) cat_queue_add(&g_q.plan, g_q.update ? cat_row(g_q.main)->on : answer == CAT_QUEUE_YES_ON);
        }
    }
    if (done) ImGui::CloseCurrentPopup(), g_q.up = false;
    kit::box_end();
}

// ---- a failure

static void failure(float scale) {
    const char *id = "##cat_install_failed";
    CatQueueStatus s;
    const bool failed = cat_queue_status(&s) == CAT_QUEUE_FAILED;
    if (failed && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) ImGui::OpenPopup(id);   // again after the menu was closed
    if (!kit::box_begin(id, 960, scale)) return;
    if (failed) {
        char t[sizeof s.why + CAT_NAME + 8];
        kit::centered(menu_text(s.fetched ? UI_CAT_QUEUE_FAIL_FETCH : UI_CAT_QUEUE_FAIL_PLACE), look::kLabel);
        kit::rule(scale);
        snprintf(t, sizeof t, "%s: %s", s.name, s.why);
        kit::centered(t, look::kText);
        size_t k = s.stays ? 0 : (size_t)snprintf(t, sizeof t, "%s", menu_text(UI_CAT_QUEUE_NOTHING));
        t[k] = 0;
        if (s.fetched && s.ready && s.ready == s.of - 1) {
            t[k++] = ' ';
            snprintf(t + k, sizeof t - k, menu_text(s.ready == 1 ? UI_CAT_QUEUE_READY_ONE : UI_CAT_QUEUE_READY), s.ready);
        } else if (s.fetched && s.ready) {
            t[k++] = ' ';
            snprintf(t + k, sizeof t - k, menu_text(UI_CAT_QUEUE_READY_SOME), s.ready, s.of);
        }
        if (k) kit::centered(t, kit::kDim);
        gap(18, scale);
        const bool again = kit::choice(menu_text(UI_CAT_QUEUE_TRY), scale, true);
        gap(4, scale);
        const bool no = kit::choice(menu_text(UI_CAT_NO), scale, false) || kit::cancelled();
        if (again || no) {
            cat_queue_answer(again ? CAT_QUEUE_YES : CAT_QUEUE_NO);
            ImGui::CloseCurrentPopup();
        }
    } else {
        ImGui::CloseCurrentPopup();
    }
    kit::box_end();
}

void catalog_queue_boxes(float scale) {
    failure(scale);
    question(scale);
}

void catalog_queue_menu_closed(void) { g_q.want = g_q.up = false; }

// ---- the strip

bool catalog_queue_strip(float scale) {
    CatQueueStatus s;
    const int state = cat_queue_status(&s);
    if (state == CAT_QUEUE_IDLE) return false;
    // as tall as the restart bar, whose place it takes: nothing under it moves when one gives way to the other
    const float w = ImGui::GetContentRegionAvail().x, h = roundf(ImGui::GetFrameHeight() * 1.5f);
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    look::plate(dl, a, b, px(10, scale), look::kPlate);
    dl->AddRectFilled(a, ImVec2(a.x + px(5, scale), b.y), look::kRim);
    const float cy = (a.y + b.y) * 0.5f;
    float right = b.x - px(8, scale);
    if (state != CAT_QUEUE_PLACED) {
        const char *label = menu_text(UI_CAT_NO);
        const float bw = kit::bar_button_width(label, scale), bh = ImGui::GetFrameHeight();
        const ImVec2 ba(right - bw, roundf(cy - bh * 0.5f)), bb(right, ba.y + bh);
        char id[160];   // labeled with what it shows (scripted tests press it by that name), the id fixed
        snprintf(id, sizeof id, "%s###cat_queue_cancel", label);
        if (kit::bar_button(id, label, ba, bb, scale, s.canceled)) cat_queue_cancel();
        right = ba.x - px(16, scale);
    }
    char line[160], more[CAT_NAME + 100] = "", x[24], y[24], bytes[64] = "";
    ModLibSetStatus lib;
    modlib_set_status(&lib);
    if (state == CAT_QUEUE_PLACED) snprintf(line, sizeof line, "%s", menu_text(UI_CAT_QUEUE_STRIP_PLACED));
    else snprintf(line, sizeof line, menu_text(UI_CAT_QUEUE_STRIP), s.at, s.n);
    if (s.total) snprintf(bytes, sizeof bytes, menu_text(UI_CAT_QUEUE_BYTES), megabytes(s.done, x), megabytes(s.total, y));
    if (state == CAT_QUEUE_WORKING && lib.state != MODLIB_SET_RUNNING && lib.state != MODLIB_SET_ASKED && cat_library_busy(NULL, 0))
        snprintf(more, sizeof more, "%s", menu_text(UI_CAT_QUEUE_STRIP_WAITS));
    else snprintf(more, sizeof more, "%s%s%s", s.name, bytes[0] ? "   " : "", bytes);
    dl->PushClipRect(a, ImVec2(right, b.y), true);
    const ImVec2 ts = ImGui::CalcTextSize(line);
    const float tx = a.x + px(18, scale), ty = roundf(cy - ts.y * 0.5f);
    dl->AddText(ImVec2(tx, ty), look::kLabel, line);
    dl->AddText(ImVec2(tx + ts.x + px(16, scale), ty), kit::kDim, more);
    dl->PopClipRect();
    // all of the downloads so far, along the foot
    float part = s.total ? (float)((double)s.done / (double)s.total) : 0;
    part = state == CAT_QUEUE_PLACED ? 1.0f : s.n ? ((float)(s.at - 1) + fminf(part, 1.0f)) / (float)s.n : 0;
    dl->AddRectFilled(ImVec2(a.x, b.y - px(4, scale)), ImVec2(roundf(a.x + w * part), b.y), look::kRim);
    ImGui::SetCursorScreenPos(a);
    ImGui::Dummy(ImVec2(w, h + px(6, scale)));
    return true;
}
