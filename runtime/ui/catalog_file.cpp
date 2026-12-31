// Install from a file (ui/catalog_file.h).
#include "ui/catalog_file.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "imgui_internal.h"   // NavCursorVisible

#include "ui/catalog_kit.h"
#include "ui/catalog_queue.h"
#include "ui/catalog_saves.h"
#include "ui/menu_look.h"

extern "C" {
#include "mod_catalog_source.h"
#include "mod_catalog_queue.h"
#include "mod_catalog_withdrawn.h"
#include "mod_file_list.h"
#include "mod_language.h"
#include "mod_read.h"
#include "platform/platform.h"
#include "ui_text.h"
}

extern "C" void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static float px(float v, float scale) { return roundf(v * scale); }
static void gap(float h, float scale) { ImGui::Dummy(ImVec2(0, px(h, scale))); }

static const char LIST[] = "##cat_files", ASK[] = "##cat_file_ask", INSIDE[] = "##cat_file_inside";

static struct {
    const char *open;           // the box to open next, NULL none
    bool up;                    // one of them is up
    ModFileItem item;           // the file that was picked
    char show[CAT_NAME + 160];  // its name as the list has it
    bool reading;               // the list waits for its reading
    bool separate;              // "Install as a separate mod" was the answer
    int twin;                   // the mod it updates, of ModFile.twin; -1 none
    int back;                   // frames left in which its row takes the cursor back
    // What the question says of the file that was read, which may hold 100,000: worked out once a reading.
    struct { bool known; int left, cheats; char left_names[600]; ModLanguages lang; } facts;
} g_f;

static void go(const char *box) { ImGui::CloseCurrentPopup(), g_f.open = box; }

static void size_words(uint64_t bytes, char *out, size_t cap) {
    char num[24];
    snprintf(out, cap, menu_text(UI_CAT_QUEUE_MB), kit::megabytes(bytes, num));
}

// The mod a file of the library is of: its entry, whole or in parts.
static const char *entry_of(const ModLibRow &r) { return r.group[0] ? r.group : r.id; }

// The version of it that is here, or that comes at the next start (*waits); NULL when it isn't.
static const char *have(const ModLibRow &r, bool *waits = nullptr) {
    if (waits) *waits = false;
    const CatSetting *part = cat_setting(cat_part_setting(r.id));
    if (part) {
        if (waits) *waits = part->waits;
        return cat_part_version_next(part);
    }
    const CatRow *c = cat_row(cat_find(r.id));
    if (!c || (c->flags & CAT_F_AVAILABLE)) return NULL;
    if (waits) *waits = (c->waits & CAT_WAITS_QUEUED) != 0;
    return cat_version_next(c);
}
static bool newer(const ModLibRow &r) {
    const char *here = have(r);
    const CatRow *c = cat_row(cat_find(entry_of(r)));
    return here && c && (c->flags & (CAT_F_UPDATE | CAT_F_UPDATE_PAGE)) && strcmp(here, r.version);
}

// ---- the button

void catalog_file_button(float scale, bool pad, bool keys, float *w, bool *focused) {
    const char *cap = pad ? "View" : "I", *label = menu_text(UI_CAT_FILE_FROM_FILE);
    const ImGuiStyle &st = ImGui::GetStyle();
    const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize(), ts = ImGui::CalcTextSize(label);
    const float cw = look::cap_width(cap, scale, false) + px(8, scale), bw = ts.x + cw + px(30, scale), h = ImGui::GetFrameHeight();
    const ImVec2 b(wp.x + ws.x - st.WindowPadding.x, wp.y + ws.y - st.WindowPadding.y), a(b.x - bw, b.y - h);
    const ImVec2 back = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(a);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    char id[200];   // labeled with what it shows (scripted tests press it by that name), the id fixed
    snprintf(id, sizeof id, "%s###cat_from_file", label);
    bool pressed = ImGui::InvisibleButton(id, ImVec2(bw, h), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    *focused = ImGui::IsItemFocused() && GImGui->NavCursorVisible;
    ImGui::SetCursorScreenPos(back);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    look::row_plate(dl, a, b, px(8, scale), scale, *focused, ImGui::IsItemHovered());
    const float cy = roundf((a.y + b.y) * 0.5f);
    look::cap(dl, a.x + px(15, scale), cy, cap, scale, false);
    dl->AddText(ImVec2(a.x + px(15, scale) + cw, roundf(cy - ts.y * 0.5f)), look::kText, label);
    *w = bw + px(16, scale);
    if (keys && (ImGui::IsKeyPressed(ImGuiKey_GamepadBack, false) || (ImGui::IsKeyPressed(ImGuiKey_I, false) && !ImGui::GetIO().KeyCtrl))) {
        ImGui::SetNavCursorVisible(true);   // the mouse may have been used last: the list's cursor shows at once
        pressed = true;
    }
    if (!pressed) return;
    rt_log("catalog: install from a file");
    catalog_queue_downloads();
    mod_file_list_drop(), mod_file_list_again();
    g_f.open = LIST, g_f.reading = false, g_f.back = 0, g_f.item.path[0] = 0;
}

// ---- the list

// One archive: its name, then size, date and place, at the right what it is. True when it was picked.
static bool file_row(const ModFileItem &it, float w, float scale, bool first) {
    const float h = px(46, scale), pad = px(15, scale);
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
    const bool mine = !strcmp(it.path, g_f.item.path), waits = g_f.reading && mine;
    char name[CAT_NAME + 160];
    if (it.listed) snprintf(name, sizeof name, "%s", it.row.name);
    else mod_read_text(name, sizeof name, it.name);
    if (first) ImGui::SetKeyboardFocusHere();
    ImGui::PushID(it.path);   // a new file above it doesn't move the cursor to another
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    char id[sizeof name + 12];
    snprintf(id, sizeof id, "%s###file", name);
    const bool hit = ImGui::InvisibleButton(id, ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    ImGui::PopID();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    look::row_plate(dl, a, b, px(6, scale), scale, ImGui::IsItemFocused() && GImGui->NavCursorVisible, ImGui::IsItemHovered());
    UiTextId what = UI_CAT_FILE_ROW_STRANGER;
    ImU32 col = kit::kDim;
    const bool bad = it.is == MOD_FILE_IS_NONE || (mod_file_list_has_failed(&it) && !waits);
    if (waits) what = UI_CAT_FILE_ROW_READING, col = look::kLabel;
    else if (it.is == MOD_FILE_IS_NONE) what = UI_CAT_FILE_ROW_NO_ARCHIVE;
    else if (bad) what = UI_CAT_FILE_ROW_BAD;
    else if (it.listed) {
        bool comes;
        const char *here = have(it.row, &comes);
        what = newer(it.row) ? UI_CAT_FILE_NEWER : comes ? UI_CAT_PAGE_NEXT_START : here ? UI_CAT_FILE_ROW_HERE : UI_CAT_FILE_ROW_LISTED;
        col = what == UI_CAT_PAGE_NEXT_START ? kit::kHealthNote : kit::kHealthOk;
    }
    char size[48], day[32] = "", facts[160];
    size_words(it.size, size, sizeof size);
    struct tm t, now;
    if (plat_localtime(it.mtime, &t)) {
        const bool today = plat_localtime((int64_t)time(NULL), &now) && now.tm_year == t.tm_year && now.tm_yday == t.tm_yday;
        if (today) snprintf(day, sizeof day, "%s", menu_text(UI_CAT_FILE_TODAY));
        else strftime(day, sizeof day, "%Y-%m-%d", &t);
    }
    snprintf(facts, sizeof facts, "%s   %s   %s", size, day, menu_text(it.in_mods ? UI_CAT_FILE_IN_MODS : UI_CAT_FILE_IN_DOWNLOADS));
    const float ty = roundf((a.y + b.y - ImGui::GetFontSize()) * 0.5f), rw = ImGui::CalcTextSize(menu_text(what)).x, fw = ImGui::CalcTextSize(facts).x;
    const float room = w - pad * 2 - rw - px(24, scale) - fw - px(14, scale), nw = fminf(ImGui::CalcTextSize(name).x, room);
    dl->AddText(ImVec2(b.x - pad - rw, ty), col, menu_text(what));
    kit::fit_text(dl, ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(a.x + pad, ty), bad ? look::kDisabled : look::kText, name, room);
    dl->AddText(ImVec2(a.x + pad + nw + px(14, scale), ty), kit::kDim, facts);
    return hit;
}

static void read_file(const char *path, const char *top) {
    g_f.facts.known = false;
    mod_file_list_read(path, top);
}

static void pick(const ModFileItem &it) {
    g_f.item = it, g_f.separate = false, g_f.twin = -1;
    if (it.listed) snprintf(g_f.show, sizeof g_f.show, "%s", it.row.name);
    else mod_read_text(g_f.show, sizeof g_f.show, it.name);
    rt_log("catalog: a file to install: %s", it.listed ? it.row.id : it.in_mods ? "of the mods folder" : "of Downloads");
    if (it.listed || it.is == MOD_FILE_IS_NONE) return go(ASK);
    g_f.reading = true;
    read_file(it.path, NULL);
}

static void list_box(float scale, bool pad) {
    if (!kit::box_begin(LIST, 1470, scale)) return;
    mod_file_list_show();
    kit::centered(menu_text(UI_CAT_FILE_FROM_FILE), look::kText);
    kit::rule(scale);
    static uint64_t rows_gen;
    if (rows_gen != cat_generation()) rows_gen = cat_generation(), mod_file_list_again();   // the library was read, or a mod came
    const ModFileItem *all, *show[MOD_FILE_LIST_MAX];
    const int found = mod_file_list(&all);
    int n = 0;
    for (int i = 0; i < found; i++)
        if (!all[i].listed || !all[i].row.part[0] || !cat_withdrawn(all[i].row.group, all[i].row.part)) show[n++] = &all[i];
    if (n) {
        enum { SHOWN = 8 };   // the list scrolls past them
        const float space = px(4, scale), h = px(46, scale) + space;
        const ModFileItem *picked = NULL;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, space));
        ImGui::BeginChild("##files", ImVec2(0, (float)(n < SHOWN ? n : SHOWN) * h), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoBackground);
        const float w = ImGui::GetContentRegionAvail().x - (n > SHOWN ? px(8, scale) : 0);
        int at = 0;
        for (int i = 0; i < n && g_f.item.path[0]; i++)
            if (!strcmp(show[i]->path, g_f.item.path)) at = i;
        for (int i = 0; i < n; i++)
            if (file_row(*show[i], w, scale, i == at && (ImGui::IsWindowAppearing() || g_f.back > 0)) && !g_f.reading) picked = show[i];
        if (g_f.back > 0) g_f.back--;
        ImGui::EndChild();
        ImGui::PopStyleVar();
        gap(8, scale);
        kit::centered(menu_text(UI_CAT_FILE_LIST_HINT), kit::kDim);
        if (picked) pick(*picked);
    } else {
        gap(10, scale);
        kit::centered(menu_text(found < 0 ? UI_CAT_FILE_LOOKING : UI_CAT_FILE_NONE), look::kText);
        if (found >= 0) kit::centered(menu_text(UI_CAT_FILE_NONE_THEN), kit::kDim);
        gap(10, scale);
    }
    if (g_f.reading) {
        const int s = mod_file_list_reading(NULL, NULL);
        if (s == MOD_FILE_READ_NONE) g_f.reading = false;
        else if (s != MOD_FILE_READING) g_f.reading = false, go(ASK);
    }
    gap(10, scale);
    ImGui::Dummy(ImVec2(0, ImGui::GetFrameHeight()));   // the hints' line
    const kit::Hint hints[] = {{"A", "Enter", menu_text(UI_CAT_FILE_CHOOSE)}, {"X", "R", menu_text(UI_CAT_FILE_LOOK)},
                               {"B", "Esc", menu_text(g_f.reading ? UI_CAT_NO : UI_CAT_HINT_BACK)}};
    if (n) kit::footer(hints, 3, scale, pad);
    else kit::footer(hints + 1, 2, scale, pad);
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false) || ImGui::IsKeyPressed(ImGuiKey_R, false)) mod_file_list_again();
    if (kit::cancelled()) {
        if (g_f.reading) g_f.reading = false, mod_file_list_drop();
        else ImGui::CloseCurrentPopup(), g_f.up = false;
    }
    kit::box_end();
}

// ---- the question

static void fact(const char *left, const char *right, float scale) {
    const float w = ImGui::GetContentRegionAvail().x, h = px(46, scale), pad = px(15, scale);
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, look::kPlate);
    const float ty = roundf((a.y + b.y - ImGui::GetFontSize()) * 0.5f), lw = ImGui::CalcTextSize(left).x, room = w - pad * 2 - lw - px(20, scale);
    const float rw = fminf(ImGui::CalcTextSize(right).x, room);
    dl->AddText(ImVec2(a.x + pad, ty), look::kText, left);
    kit::fit_text(dl, ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(b.x - pad - rw, ty), kit::kDim, right, room + 1);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, px(4, scale)));
    ImGui::Dummy(ImVec2(w, h));
    ImGui::PopStyleVar();
}

// The names of what is left out, each once: a folder of Switch code and a version that wasn't picked by the folder's name, else the
// file's. The number of files.
static int left_out(const ModFile &f, char *out, size_t cap) {
    int n = 0, code = 0;
    size_t k = 0;
    out[0] = 0;
    char other[160] = "";
    const char *cut = strrchr(f.layout.top, '/');
    const size_t beside = cut ? (size_t)(cut + 1 - f.layout.top) : 0;   // the folder the versions are in
    for (int i = 0; i < f.list.n; i++) {
        const int what = f.layout.what[i];
        if (what != MOD_LAYOUT_LEFT_EXEFS && what != MOD_LAYOUT_LEFT_DOC && what != MOD_LAYOUT_LEFT_OUTSIDE) continue;
        n++;
        if (k + 1 >= cap || (what == MOD_LAYOUT_LEFT_EXEFS && code++)) continue;   // the text is full: the rest is only counted
        const char *path = f.list.entry[i].name, *base = strrchr(path, '/');
        const char *end = f.picked && !strncmp(path, f.layout.top, beside) ? strchr(path + beside, '/') : NULL;
        char name[160];
        if (what != MOD_LAYOUT_LEFT_EXEFS && end) {
            char folder[160];
            snprintf(folder, sizeof folder, "%.*s", (int)(end - path - beside), path + beside);
            mod_read_text(name, sizeof name, folder);
            if (!strcmp(name, other)) continue;   // the archive lists a folder's files together
            snprintf(other, sizeof other, "%s", name);
        } else mod_read_text(name, sizeof name, what == MOD_LAYOUT_LEFT_EXEFS ? "exefs" : base ? base + 1 : path);
        if (k + 1 < cap) k += (size_t)snprintf(out + k, cap - k, "%s%s", k ? ", " : "", name);
    }
    return n;
}

static int cheat_files(const ModFile &f) {
    int n = 0;
    for (int i = 0; i < f.layout.npicks; i++) n += !strncmp(f.layout.picks[i].target, "cheats/", 7);
    return n;
}

static void look_at(const ModFile &f) {
    auto &x = g_f.facts;
    if (x.known) return;
    x.known = true, x.lang = {};
    x.left = left_out(f, x.left_names, sizeof x.left_names), x.cheats = cheat_files(f);
    for (int i = 0; i < f.layout.npicks; i++) mod_language_add(&x.lang, f.layout.picks[i].target);
}

// Whether an install in the queue, waiting or under way, has this id.
static int queued(const char *id, void *) {
    const CatGetPlan *p = cat_queue_plan();
    for (int i = 0; p && i < p->n; i++)
        if (!strcmp(p->item[i].id, id)) return 1;
    return cat_queue_waits(id);
}

// The one file to the queue; the player said yes.
static void install(bool turn_on) {
    static CatGetPlan plan;
    memset(&plan, 0, sizeof plan);
    ModFile *f;
    if (g_f.item.listed) {   // hashed again as it is installed
        f = (ModFile *)calloc(1, sizeof *f);
        if (f) {
            snprintf(f->path, sizeof f->path, "%s", g_f.item.path);
            f->size = (int64_t)g_f.item.size, f->row = g_f.item.row;
            static ModLibListed listed[8];
            const int n = modlib_listed(f->row.id, g_f.item.size, listed, 8);
            for (int i = 0; i < n; i++)
                if (!strcmp(listed[i].row.id, f->row.id)) memcpy(f->sha256, listed[i].sha256, sizeof f->sha256);
            // its time as mod_file_know gives it: the queue tells by it that a file is in it already
            if (!f->sha256[0] || !plat_file_stat(f->path, &f->size, &f->mtime) || f->size != (int64_t)g_f.item.size) free(f), f = NULL;   // the list has moved on
        }
    } else if ((f = mod_file_list_take())) {
        if (g_f.twin >= 0) mod_file_is_twin(f, g_f.twin);
        else mod_file_own_id(f, queued, NULL);   // the answer may have come long after the file was read
    }
    const ModLibRow &r = f ? f->row : g_f.item.row;
    CatGetItem &it = plan.item[plan.n++];
    snprintf(it.id, sizeof it.id, "%s", r.id), snprintf(it.name, sizeof it.name, "%s", f ? r.name : g_f.show);
    snprintf(it.version, sizeof it.version, "%s", r.version);
    it.size = plan.bytes = g_f.item.size, it.act = g_f.twin >= 0 || (g_f.item.listed && newer(r)) ? CAT_GET_UPDATE : CAT_GET_INSTALL, plan.fetch = 1;
    char entry[CAT_ID], name[CAT_NAME];
    snprintf(entry, sizeof entry, "%s", entry_of(r)), snprintf(name, sizeof name, "%s", r.group[0] ? r.group_name : it.name);
    rt_log("catalog: install %s from a file: %s", r.id, g_f.twin >= 0 ? "another version of it" : turn_on ? "and turn on" : "only");
    cat_queue_add_files(&plan, turn_on, entry, name, f);
}

enum { NOTHING, YES_ON, YES, SHOW, NO, SEPARATE };

static int answers(float scale, bool update, bool show) {
    int answer = NOTHING;
    if (kit::choice(menu_text(update ? UI_MODS_UPDATE : UI_CAT_QUEUE_YES_ON), scale, true)) answer = update ? YES : YES_ON;
    gap(4, scale);
    if (!update) {
        if (kit::choice(menu_text(UI_CAT_QUEUE_YES), scale, false)) answer = YES;
        gap(4, scale);
    }
    if (show) {
        if (kit::choice(menu_text(UI_CAT_FILE_SHOW), scale, false)) answer = SHOW;
        gap(4, scale);
    }
    if (kit::choice(menu_text(UI_CAT_NO), scale, false)) answer = NO;
    return answer;
}

static int cant(const char *why, float scale) {
    char t[sizeof g_f.show + 160];
    snprintf(t, sizeof t, menu_text(UI_CAT_FILE_CANT), g_f.show);
    kit::centered(t, look::kLabel);
    kit::rule(scale);
    kit::centered(why, look::kText);
    gap(18, scale);
    return kit::choice(menu_text(UI_CAT_OK), scale, true) ? NO : NOTHING;
}

// What turning on the mod of this id says about saves, as far as its row knows: a file nobody knows has none, and the queue looks again
// once its files are here (mod_catalog_queue.c, untold).
static void saves(const char *id, float scale) {
    const int row = cat_find(id);
    static CatSavesAsk a;
    if (cat_saves_ask_files(row, &a)) gap(6, scale), catsaves::ask_body(a, row, scale);
}

static int listed_body(float scale) {
    const ModLibRow &r = g_f.item.row;
    if (g_f.item.game_files) {
        ModFileError err = {};
        char why[400];
        err.other = MOD_FILE_LISTED, snprintf(err.detail, sizeof err.detail, "%s", r.name);
        cat_file_why(&err, why, sizeof why);
        return cant(why, scale);
    }
    if (r.unmet[0]) return cant(menu_text(UI_CAT_JOB_WHY_NEEDS_GAME), scale);
    char t[CAT_NAME + CAT_VERSION + 160], size[48];
    const bool update = newer(r);
    snprintf(t, sizeof t, menu_text(update ? UI_CAT_QUEUE_ASK_UPDATE : UI_CAT_QUEUE_ASK), r.name);
    kit::centered(t, look::kText);
    kit::rule(scale);
    snprintf(t, sizeof t, "%s %s", r.name, r.version);
    size_words(g_f.item.size, size, sizeof size);
    fact(t, size, scale);
    gap(6, scale);
    if (have(r) && !update) kit::centered(menu_text(UI_CAT_FILE_REPLACES), kit::kDim);
    if (!update) saves(entry_of(r), scale);
    kit::centered(menu_text(UI_CAT_NEXT_START), kit::kDim);
    gap(10, scale);
    return answers(scale, update, false);
}

// Rows to pick one of, the cursor on the first as the box opens; at most six are on screen. The one that was picked, -1 none.
static int pick_rows(int n, void (*name_of)(const ModFile &f, int i, char *out, size_t cap), const ModFile &f, float scale) {
    enum { SHOWN = 6 };
    const float h = px(46, scale) + px(4, scale);
    int picked = -1;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, px(4, scale)));
    ImGui::BeginChild("##versions", ImVec2(0, (float)(n < SHOWN ? n : SHOWN) * h), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoBackground);
    for (int i = 0; i < n; i++) {
        char name[300];
        name_of(f, i, name, sizeof name);
        const float w = ImGui::GetContentRegionAvail().x;
        const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + px(46, scale));
        static ImGuiID asked;   // the cursor starts on the first of them
        if (!i && ImGui::GetCurrentWindow()->ParentWindow->Appearing) asked = 0;
        if (!i && !asked) ImGui::SetKeyboardFocusHere(), asked = 1;
        ImGui::PushID(i);
        ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
        char id[320];
        snprintf(id, sizeof id, "%s###version", name);
        if (ImGui::InvisibleButton(id, ImVec2(w, b.y - a.y), ImGuiButtonFlags_EnableNav)) picked = i;
        ImGui::PopStyleColor();
        ImGui::PopID();
        ImDrawList *dl = ImGui::GetWindowDrawList();
        look::row_plate(dl, a, b, px(6, scale), scale, ImGui::IsItemFocused() && GImGui->NavCursorVisible, ImGui::IsItemHovered());
        kit::fit_text(dl, ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(a.x + px(15, scale), roundf((a.y + b.y - ImGui::GetFontSize()) * 0.5f)), look::kText,
                      name, w - px(30, scale));
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    return picked;
}

// The folder's own name; the whole path when two end alike.
static void version_name(const ModFile &f, int i, char *out, size_t cap) {
    const char *base = strrchr(f.layout.choices[i], '/');
    base = base ? base + 1 : f.layout.choices[i];
    for (int k = 0; k < f.layout.nchoices; k++) {
        const char *other = strrchr(f.layout.choices[k], '/');
        if (k != i && !strcmp(other ? other + 1 : f.layout.choices[k], base)) base = f.layout.choices[i];
    }
    mod_read_text(out, cap, base[0] ? base : f.row.name);
}

static int versions_body(const ModFile &f, float scale) {
    char t[CAT_NAME + 160];
    snprintf(t, sizeof t, menu_text(UI_CAT_QUEUE_ASK), f.row.name);
    kit::centered(t, look::kText);
    kit::rule(scale);
    kit::centered(menu_text(UI_CAT_FILE_VERSIONS), look::kText);
    gap(10, scale);
    const int n = f.layout.nchoices, picked = pick_rows(n, version_name, f, scale);
    gap(14, scale);
    if (picked >= 0) {
        rt_log("catalog: version %d of %d", picked + 1, n);
        g_f.reading = true;
        read_file(g_f.item.path, f.layout.choices[picked]);   // f is gone after it
        go(LIST);
        return NOTHING;
    }
    return kit::choice(menu_text(UI_CAT_NO), scale, false) ? NO : NOTHING;
}

// The one warning about a file the library does not know, with its dot.
static void unchecked(float scale) {
    const char *warn = menu_text(UI_CAT_FILE_UNCHECKED);
    const float tw = ImGui::CalcTextSize(warn).x, r = px(6, scale), x = roundf((ImGui::GetWindowWidth() - tw) * 0.5f);
    const ImVec2 wp = ImGui::GetWindowPos(), c = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(wp.x + x - r * 2.5f, c.y + ImGui::GetTextLineHeight() * 0.5f), r, kit::kHealthNote);
    ImGui::SetCursorPosX(x);
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kit::kHealthNote), "%s", warn);
}

// A mod whose text is of one language only, while the game runs in another: said before it is installed.
static void language(const ModFile &f) {
    char t[300];
    look_at(f);
    if (mod_language_line(&g_f.facts.lang, t, sizeof t)) kit::centered(t, look::kText);
}

// Its data tables are from an older version of the game: what they lack, and where a newer version of the mod is.
static void old_version() {
    ModOldver o;
    char t[400];
    if (!mod_file_list_old_version(&o)) kit::centered(menu_text(UI_CAT_OLDVER_LOOKING), kit::kDim);   // seconds for a mod of thousands of tables
    else for (int i = 0; mod_oldver_line(&o, i, t, sizeof t); i++) kit::centered(t, look::kText);
}

static int stranger_body(const ModFile &f, float scale) {
    char t[CAT_NAME + 160], u[600], size[48];
    snprintf(t, sizeof t, menu_text(UI_CAT_QUEUE_ASK), f.row.name);
    kit::centered(t, look::kText);
    kit::rule(scale);
    unchecked(scale);
    gap(8, scale);
    look_at(f);
    const int cheats = g_f.facts.cheats, own = f.layout.count[MOD_LAYOUT_ROOT] - cheats;
    const int game = f.layout.npicks - f.layout.count[MOD_LAYOUT_ROOT], nothing = f.layout.count[MOD_LAYOUT_NEW];
    size_words(f.unpacked, size, sizeof size);
    snprintf(u, sizeof u, menu_text(UI_CAT_FILE_COUNT), game, size);
    if (game) fact(menu_text(UI_CAT_FILE_FILES), u, scale);
    snprintf(u, sizeof u, "%d", cheats);
    if (cheats) fact(menu_text(UI_CAT_FILE_CHEATS), u, scale);
    snprintf(u, sizeof u, "%d", own);
    if (own > 0) fact(menu_text(UI_CAT_FILE_OWN), u, scale);
    if (g_f.facts.left) fact(menu_text(UI_CAT_FILE_LEFT), g_f.facts.left_names, scale);
    gap(6, scale);
    if (nothing) {
        snprintf(t, sizeof t, menu_text(UI_CAT_FILE_NOTHING), nothing);
        kit::centered(t, kit::kDim);
    }
    language(f);
    old_version();
    if (f.replaces) kit::centered(menu_text(UI_CAT_FILE_REPLACES), kit::kDim);
    if (f.beside[0]) {
        char name[CAT_NAME + 160];
        mod_read_text(name, sizeof name, f.beside);
        snprintf(t, sizeof t, menu_text(UI_CAT_FILE_BESIDE), name);
        kit::centered(t, look::kText);
    }
    if (f.replaces) saves(f.row.id, scale);
    kit::centered(menu_text(UI_CAT_NEXT_START), kit::kDim);
    kit::centered(menu_text(UI_CAT_FILE_STAYS), kit::kDim);
    gap(10, scale);
    return answers(scale, false, true);
}

static void twin_name(const ModFile &f, int i, char *out, size_t cap) { mod_read_text(out, cap, f.twin[i].name); }

// The file is probably another version of a mod that is here, or of one of several: never replaced on that guess alone.
static int twin_body(const ModFile &f, float scale) {
    char t[CAT_NAME * 2 + 160], name[CAT_NAME + 160];
    const bool one = f.ntwins == 1;
    twin_name(f, 0, name, sizeof name);
    snprintf(t, sizeof t, menu_text(one ? UI_CAT_FILE_UPDATE_ASK : UI_CAT_FILE_UPDATE_WHICH), one ? name : f.row.name);
    kit::centered(t, look::kText);
    kit::rule(scale);
    unchecked(scale);
    gap(8, scale);
    int answer = NOTHING;
    if (one) {
        fact(menu_text(UI_CAT_FILE_INSTALLED), name, scale);
        fact(menu_text(UI_CAT_FILE_THIS), f.row.name, scale);
        gap(6, scale);
        language(f);
        old_version();
        if (f.twin[0].order < 0) kit::centered(menu_text(UI_CAT_FILE_OLDER), look::kText);
        kit::centered(menu_text(UI_CAT_NEXT_START), kit::kDim);
        gap(10, scale);
        if (kit::choice(menu_text(UI_MODS_UPDATE), scale, true)) answer = YES, g_f.twin = 0;
        gap(4, scale);
    } else {
        kit::centered(menu_text(UI_CAT_FILE_UPDATE_CHOOSE), look::kText);
        gap(10, scale);
        const int picked = pick_rows(f.ntwins, twin_name, f, scale);
        if (picked >= 0) answer = YES, g_f.twin = picked;
        gap(6, scale);
        kit::centered(menu_text(UI_CAT_NEXT_START), kit::kDim);
        gap(10, scale);
    }
    if (kit::choice(menu_text(UI_CAT_FILE_SEPARATE), scale, false)) answer = SEPARATE;
    gap(4, scale);
    if (kit::choice(menu_text(UI_CAT_NO), scale, false)) answer = NO;
    return answer;
}

static void ask_box(float scale) {
    if (!kit::box_begin(ASK, 1050, scale)) return;
    const ModFile *f = NULL;
    ModFileError err;
    int answer = NO;
    char why[400];
    if (g_f.item.listed) answer = listed_body(scale);
    else if (g_f.item.is == MOD_FILE_IS_NONE) answer = cant(menu_text(UI_CAT_FILE_WHY_KIND), scale);
    else switch (mod_file_list_reading(&f, &err)) {
    case MOD_FILE_READ: answer = f->ntwins && !g_f.separate ? twin_body(*f, scale) : stranger_body(*f, scale); break;
    case MOD_FILE_READ_SEVERAL: answer = versions_body(*f, scale); break;
    case MOD_FILE_READING: answer = NOTHING; break;   // a version was picked: the list comes back
    case MOD_FILE_READ_FAILED:
        cat_file_why(&err, why, sizeof why);
        mod_file_list_failed(&g_f.item);
        answer = cant(why, scale);
        break;
    default: break;
    }
    if (answer == NOTHING && !g_f.open && kit::cancelled()) answer = NO;
    if (answer == YES || answer == YES_ON) {
        install(answer == YES_ON);
        ImGui::CloseCurrentPopup(), g_f.up = false;
    } else if (answer == SHOW) go(INSIDE);
    else if (answer == SEPARATE) g_f.separate = true, go(ASK);   // the usual question, in a box of its own: its cursor starts on the first answer
    else if (answer == NO) mod_file_list_drop(), g_f.back = 3, go(LIST);
    kit::box_end();
}

// ---- what is in it

static void inside_box(float scale, bool pad) {
    if (!kit::box_begin(INSIDE, 1470, scale)) return;
    const ModFile *f = NULL;
    if (mod_file_list_reading(&f, NULL) != MOD_FILE_READ) {
        go(LIST);
        return kit::box_end();
    }
    kit::centered(f->row.name, look::kText);
    kit::rule(scale);
    enum { SHOWN = 12 };
    const int n = f->layout.npicks;
    const float h = px(34, scale);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::BeginChild("##inside", ImVec2(0, (float)(n < SHOWN ? n : SHOWN) * h), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoBackground);
    const float w = ImGui::GetContentRegionAvail().x - px(8, scale);
    ImGuiListClipper clip;
    clip.Begin(n, h);
    while (clip.Step())
        for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
            const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
            const ModArchivePick &p = f->layout.picks[i];
            const bool nothing = f->layout.what[p.entry] == MOD_LAYOUT_NEW;
            char name[600], size[48];
            mod_read_text(name, sizeof name, p.target);
            size_words((uint64_t)f->list.entry[p.entry].size, size, sizeof size);
            ImGui::PushID(i);
            ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
            if (!i && ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            ImGui::InvisibleButton("##line", ImVec2(w, h), ImGuiButtonFlags_EnableNav);
            ImGui::PopStyleColor();
            ImGui::PopID();
            ImDrawList *dl = ImGui::GetWindowDrawList();
            if (ImGui::IsItemFocused() && GImGui->NavCursorVisible) dl->AddRectFilled(a, b, look::kCursor);
            const char *right = nothing ? menu_text(UI_CAT_FILE_MATCHES_NOTHING) : size;
            const float ty = roundf((a.y + b.y - ImGui::GetFontSize()) * 0.5f), rw = ImGui::CalcTextSize(right).x, x = px(12, scale);
            kit::fit_text(dl, ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(a.x + x, ty), look::kText, name, w - x * 2 - rw - px(16, scale));
            dl->AddText(ImVec2(b.x - x - rw, ty), nothing ? kit::kHealthNote : kit::kDim, right);
        }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    gap(12, scale);
    ImGui::Dummy(ImVec2(0, ImGui::GetFrameHeight()));
    const kit::Hint back = {"B", "Esc", menu_text(UI_CAT_HINT_BACK)};
    kit::footer(&back, 1, scale, pad);
    if (kit::cancelled()) go(ASK);
    kit::box_end();
}

void catalog_file_boxes(float scale, bool pad) {
    if (g_f.open && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) ImGui::OpenPopup(g_f.open), g_f.open = NULL, g_f.up = true;
    if (!g_f.up) return;
    list_box(scale, pad);
    ask_box(scale);
    inside_box(scale, pad);
    if (!g_f.open && !ImGui::IsPopupOpen(LIST) && !ImGui::IsPopupOpen(ASK) && !ImGui::IsPopupOpen(INSIDE)) {   // done, or another box came over it
        g_f.up = g_f.reading = false;
        mod_file_list_drop();
    }
}

void catalog_file_menu_closed(void) {
    if (!g_f.open && !g_f.up && !g_f.reading) return;   // asked each frame the menu is closed
    g_f.open = NULL, g_f.up = g_f.reading = false;
    mod_file_list_drop();
}
