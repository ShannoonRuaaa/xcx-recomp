// The mod catalog's Collections tab (the model: mod_catalog_collections.h): authors' shelves as wide
// cards, the shipped ones first and then the computed "Classic Xenoblade X", each with its cover (or the drawn
// pattern), author, pitch, its mods and "n of m on". A opens one confirm built from cat_collection_plan: what turns on,
// what waits for the next load, what isn't installed (greyed) and what can't turn on, with why. A collection only adds.
// Turned off (mod_catalog_collection_off.h), only what it turned on goes, and the box says what stays on and why: A does that once
// nothing more can turn on, X, Space or a right click any time it is on.
// Two lines over the cards then say how it went, for a while; their room is always kept, so the cards don't move.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"   // NavCursorVisible

#include "ui/catalog_covers.h"
#include "ui/catalog_kit.h"
#include "ui/catalog_saves.h"
#include "ui/catalog_tabs.h"
#include "ui/menu_look.h"

extern "C" {
#include "mod_catalog_collection_off.h"
#include "mod_catalog_deps.h"
#include "mod_catalog_many.h"
#include "mod_catalog_need.h"
#include "mod_catalog_collections.h"
#include "mod_catalog_queue.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "test_hooks.h"
#include "ui_text.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

static float px(float v, float scale) { return roundf(v * scale); }

// ---- what such tabs share (catalog_tabs.h)

namespace cattab {

bool runs_script(int row) {
    const CatRow *r = cat_row(row);
    return r && (r->flags & CAT_F_LUA) && !(r->flags & CAT_F_BUILTIN);
}
void scripts(const int *rows, int n) {
    enum { NAMED = 12 };
    char list[NAMED * (CAT_NAME + 2)] = "", line[sizeof list + 96], more[sizeof list + 32];
    int all = 0;
    for (int i = 0; i < n; i++) {
        if (!runs_script(rows[i])) continue;
        const size_t k = strlen(list);
        if (all++ < NAMED) snprintf(list + k, sizeof list - k, "%s%s", k ? ", " : "", cat_row(rows[i])->name);
    }
    if (!all) return;
    if (all > NAMED) snprintf(more, sizeof more, menu_text(UI_CAT_SETUP_MORE), list, all - NAMED);
    snprintf(line, sizeof line, "%s: %s", menu_text(UI_CAT_SETS_RUNS_SCRIPT), all > NAMED ? more : list);
    kit::centered(line, kit::kDim);
}

bool entered(int *last_frame) {
    const int now = ImGui::GetFrameCount();
    const bool fresh = *last_frame < now - 1;
    *last_frame = now;
    return fresh;
}

}   // namespace cattab

// ---- the shelves

static int g_last_frame = -10;
static uint64_t g_scanned = ~0ull;    // the rows' generation the shelves were last looked at
static uint32_t g_read_for;           // the installed mods and the language their files were read for; 0: read them again
static int g_cursor;                  // the card under the cursor
static bool g_place_cursor;           // put the keyboard / pad cursor on it this frame
static char g_ask[CAT_ID];            // the collection the confirm is about, by id: a new scan can move its place
static bool g_want_box;
static bool g_ask_off;                // it asks about turning off
static int g_box_choice;              // the answers besides Cancel the box had in its last frame: 1 Confirm, 2 Install; 0 only OK
static CatCollectionPlan g_plan;
static CatCollectionOff g_plan_off;
static char g_full[300];              // turning it on would pass the most mods of game files: the sentence
static CatGetMany g_get;              // what turning it on can download first
static int g_all[CATC_PLAN + CAT_MANY_COMES], g_all_n;   // the rows that then go on, all together
static char g_get_full[300];          // ... with those too it would pass the most mods of game files
static uint64_t g_plan_generation;
static CatCollectionDone g_done;      // how the last change went, shown until g_done_until
static double g_done_until;
static char g_done_of[CAT_ID];      // the collection it speaks of
// What A and X do on the card under the cursor, worked out again when the cursor, the rows or the notes change.
static struct { bool known, a_off, x_off; int card; } g_does;

void collections_tab_opened(void) { g_last_frame = -10, g_scanned = ~0ull, g_read_for = 0, g_done_until = 0, g_does.known = false; }

const char *collections_tab_hint(void) { return !cat_collection_count() ? NULL : menu_text(g_does.known && g_does.a_off ? UI_MODS_TURN_OFF : UI_CAT_SETS_TURN_ON); }
const char *collections_tab_hint_x(void) { return g_does.known && g_does.x_off ? menu_text(UI_MODS_TURN_OFF) : NULL; }

// Asks about turning c on, or off; also what an open box does when the rows were built anew.
static void plan(const CatCollection *c) {
    if (g_ask_off) cat_collection_plan_off(c, &g_plan_off);
    else {
        cat_collection_plan(c, &g_plan);
        cat_files_over(g_plan.turn_on, g_plan.turn_on_part, g_plan.turn_on_count, NULL, 0, g_full, sizeof g_full);
        cat_collection_get(c, &g_plan, &g_get);
        g_get_full[0] = 0;
        g_all_n = g_plan.turn_on_count;
        memcpy(g_all, g_plan.turn_on, sizeof *g_all * g_all_n);
        for (int i = 0; i < g_get.comes_n; i++) g_all[g_all_n++] = g_get.comes[i];
        if (g_get.n) {
            static int part[CATC_PLAN + CAT_MANY_COMES];
            memset(part, 0, sizeof part);
            memcpy(part, g_plan.turn_on_part, sizeof *part * g_plan.turn_on_count);
            cat_files_over(g_all, part, g_all_n, NULL, 0, g_get_full, sizeof g_get_full);
        }
    }
    g_plan_generation = cat_generation();
}

static void look_at_card(void) {
    const CatCollection *c = cat_collection(g_cursor);
    if (!c || (g_does.known && g_does.card == g_cursor)) return;
    static CatCollectionPlan p;
    static CatGetMany get;
    cat_collection_plan(c, &p);
    cat_collection_get(c, &p, &get);
    const bool on = cat_collection_is_on(c) != 0, more = p.turn_on_count || get.n;
    g_does.known = true, g_does.card = g_cursor;
    g_does.a_off = on && !more, g_does.x_off = on && more;
}

// Which mods are here, at which version, and the menu's language: what the collection files depend on. Never 0.
static uint32_t installed_now(void) {
    uint32_t h = 2166136261u;
    const auto add = [&h](const char *s) {
        do h = (h ^ (unsigned char)*s) * 16777619u; while (*s++);
    };
    add(menu_lang());
    for (int i = 0; i < cat_count(); i++) {
        const CatRow *r = cat_row(i);
        if (!(r->flags & CAT_F_AVAILABLE)) add(r->id), add(r->version);
    }
    return h ? h : 1;
}

// The rows are built again every few seconds while the menu is open (mod_catalog_source.c). The files are read when the tab is
// entered and when a mod came, went or changed its version; else only the catalog's own collections follow the rows.
static void scan(void) {
    if (g_scanned == cat_generation()) return;
    g_scanned = cat_generation();
    g_does.known = false;
    cat_collection_notes_watch();
    const uint32_t now = installed_now();
    if (g_read_for == now) {
        cat_collections_finish();
        return;
    }
    g_read_for = now;
    const char *dir = romfs_mods_dir();
    // the test key XCX_CATALOG_COLLECTIONS=<mods folder> reads the shelves from there, so pictures can show shipped
    // collections without a mod that carries one in the player's folder
    if (TEST_HOOKS_ON() && test_key("XCX_CATALOG_COLLECTIONS")) dir = test_key("XCX_CATALOG_COLLECTIONS");
    cat_collections_scan(dir);
    rt_log("catalog: %d collections", cat_collection_count());
}

// How many of a collection's mods are on.
static int on_count(const CatCollection *c) {
    int on = 0;
    for (int i = 0; i < c->mod_count; i++) {
        const int row = cat_collection_row(c, i);
        on += row >= 0 && cat_row(row)->on;
    }
    return on;
}

// The cover picture of a shelf, "" for the drawn pattern.
static const char *cover_path(const CatCollection *c, char *out, size_t cap) {
    out[0] = 0;
    if (c->cover[0] && c->folder[0]) {
        snprintf(out, cap, "%s/%s", c->folder, c->cover);
    }
    return out;
}

// One text line of at most w pixels at fs, cut with "..." when longer.
static void cut_text(ImDrawList *dl, float fs, ImVec2 p, ImU32 col, const char *text, float w) {
    ImFont *f = ImGui::GetFont();
    if (f->CalcTextSizeA(fs, FLT_MAX, 0, text).x <= w) {
        dl->AddText(f, fs, p, col, text);
        return;
    }
    const float dots = f->CalcTextSizeA(fs, FLT_MAX, 0, "...").x;
    const char *end = text;
    while (*end) {
        const char *next = end + 1;
        while ((*next & 0xC0) == 0x80) next++;
        if (f->CalcTextSizeA(fs, FLT_MAX, 0, text, next).x + dots > w) break;
        end = next;
    }
    char buf[256];
    snprintf(buf, sizeof buf, "%.*s...", (int)(end - text), text);
    dl->AddText(f, fs, p, col, buf);
}

static float card_height_of(float scale) { return px(216, scale); }

static void draw_card(ImDrawList *dl, const CatCollection *c, ImVec2 a, float w, float scale, bool focused, bool hovered) {
    const float h = card_height_of(scale), cut = px(16, scale), F = ImGui::GetFontSize();
    const ImVec2 b(a.x + w, a.y + h);
    look::plate(dl, a, b, cut, focused ? look::kCursor : hovered ? look::kPlateHover : look::kPlate);
    // cover, 16:9 on the left
    const float cw = floorf(h * 16.0f / 9.0f * (w < px(700, scale) ? 0.6f : 0.82f)), ch = floorf(cw * 9.0f / 16.0f);
    const ImVec2 ca(a.x, a.y + floorf((h - ch) * 0.5f)), cb(a.x + cw, ca.y + ch);
    dl->AddRectFilled(a, ImVec2(a.x + cw, b.y), IM_COL32(8, 12, 18, 255));
    char path[1400];
    const CatCover cov = catalog_picture(cover_path(c, path, sizeof path), CAT_PIC_SHELF);
    if (cov.tex) dl->AddImage(cov.tex, ca, cb, cov.uv0, cov.uv1);
    else {
        int motif = 0;
        for (const char *s = c->id; *s; s++) motif = (motif * 31 + (unsigned char)*s) % CAT_MOTIF_COUNT;
        kit::cover_pattern(dl, ca, cb, c->hue, motif, (int)strlen(c->id) * 7);
    }
    // "n of m on", top left of the cover
    {
        char t[96];
        snprintf(t, sizeof t, menu_text(UI_CAT_SETS_ON_OF), on_count(c), c->mod_count);
        ImFont *f = ImGui::GetFont();
        const float fs = F * 0.72f, tw = f->CalcTextSizeA(fs, FLT_MAX, 0, t).x;
        const ImVec2 ta(a.x + px(10, scale), ca.y + px(8, scale));
        dl->AddRectFilled(ta, ImVec2(ta.x + tw + px(10, scale), ta.y + fs + px(6, scale)), IM_COL32(8, 12, 18, 215));
        dl->AddText(f, fs, ImVec2(ta.x + px(5, scale), ta.y + px(3, scale)), look::kLabel, t);
    }
    const float x = a.x + cw + px(16, scale), tw = b.x - x - px(16, scale);
    float y = a.y + px(14, scale);
    cut_text(dl, F * 1.1f, ImVec2(x, y), look::kText, c->name, tw);
    y += F * 1.1f + px(4, scale);
    char by[160];
    if (c->computed) snprintf(by, sizeof by, "%s", menu_text(UI_CAT_SHELF_CLASSIC_BY));
    else if (c->author[0]) snprintf(by, sizeof by, menu_text(UI_CAT_SETS_BY), c->author);
    else snprintf(by, sizeof by, "%s", menu_text(UI_CAT_SETS_SHIPPED));
    cut_text(dl, F * 0.8f, ImVec2(x, y), look::kLabel, by, tw);
    y += F * 0.8f + px(8, scale);
    if (c->pitch[0]) kit::fit_text2(dl, ImGui::GetFont(), F * 0.82f, ImVec2(x, y), F * 0.82f * 1.15f, kit::kDim, c->pitch, tw);
    y += F * 0.82f * 2.3f + px(8, scale);
    // its mods, as badges over two lines; a check mark on the ones that are on, the ones not installed greyed; "+n" for the rest
    const float bfs = F * 0.72f, bh = bfs + px(6, scale);
    float bx = x;
    int line = 0, shown = 0;
    for (; shown < c->mod_count; shown++) {
        const int row = cat_collection_row(c, shown);
        char name[224];
        cat_collection_mod_text(c, shown, name, sizeof name);
        const bool on = row >= 0 && cat_row(row)->on;
        const float bw = kit::badge_width(name, scale, on);
        const float room = px(50, scale);   // for "+n" on the last line
        if (bx + bw > x + tw - (line == 1 ? room : 0)) {
            if (line == 1 || bx == x) break;
            line = 1, bx = x;
            if (bx + bw > x + tw - room) break;
        }
        bx += kit::badge(dl, ImVec2(bx, y + line * (bh + px(4, scale))), name, scale,
                         row < 0 ? look::kDisabled : on ? look::kText : kit::kDim, on) + px(5, scale);
    }
    if (shown < c->mod_count) {
        char more[16];
        snprintf(more, sizeof more, "+%d", c->mod_count - shown);
        kit::badge(dl, ImVec2(bx, y + line * (bh + px(4, scale))), more, scale);
    }
    if (focused) look::rim(dl, ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), cut, look::kRim, 2.0f * scale);
}

// ---- the confirm

// What turning it off changes: what goes off, what of it waits, and what stays on and why, the ones the player had on first.
static void off_body(const CatSavesAsk &saves, float scale) {
    const CatCollectionOff &p = g_plan_off;
    if (p.turn_off_count) {
        kit::centered(menu_text(UI_CAT_PLAN_DIFF_OFF), look::kLabel);
        kit::names_line(p.turn_off, NULL, p.turn_off_count);
        ImGui::Spacing();
        static int later[CAT_MODS_MAX];
        for (int restart = 0; restart < 2; restart++) {
            int n = 0;
            for (int i = 0; i < p.turn_off_count; i++) {
                const CatRow *r = cat_row(p.turn_off[i]);   // one that still waits to turn on has nothing to wait for
                if (r->applies == (restart ? CAT_APPLIES_RESTART : CAT_APPLIES_LOAD) && !(r->flags & CAT_F_PENDING)) later[n++] = p.turn_off[i];
            }
            if (!n) continue;
            kit::centered(menu_text(restart ? UI_CAT_SETS_NEXT_START : UI_CAT_PLAN_DIFF_NEXT_LOAD), look::kLabel);
            kit::names_line(later, NULL, n, kit::kDim);
            ImGui::Spacing();
        }
    }
    if (p.stays_count) {
        kit::centered(menu_text(UI_CAT_COLL_STAYS), look::kLabel);
        static const int kWhys[] = {CATN_BEFORE, CATN_ALSO_IN, CATN_NEEDED_BY};
        for (int why : kWhys)
            for (int i = 0; i < p.stays_count; i++) {
                const CatCollectionStay &s = p.stays[i];
                bool said = s.why != why;
                for (int k = 0; k < i && !said; k++) said = p.stays[k].why == why && p.stays[k].who == s.who;
                if (said) continue;
                char mods[768] = "", line[1024];
                size_t k = 0;
                for (int j = i; j < p.stays_count && k < sizeof mods - 2; j++)
                    if (p.stays[j].why == why && p.stays[j].who == s.who)
                        k += (size_t)snprintf(mods + k, sizeof mods - k, "%s%s", k ? ", " : "", cat_row(p.stays[j].row)->name);
                if (why == CATN_ALSO_IN) snprintf(line, sizeof line, menu_text(UI_CAT_COLL_WHY_ALSO), cat_collection(s.who)->name, mods);
                else if (why == CATN_NEEDED_BY) snprintf(line, sizeof line, menu_text(UI_CAT_COLL_WHY_NEEDED), cat_row(s.who)->name, mods);
                else snprintf(line, sizeof line, menu_text(UI_CAT_COLL_WHY_BEFORE), mods);
                kit::centered(line, kit::kDim);
            }
        ImGui::Spacing();
    }
    if (!p.turn_off_count) return;
    catsaves::ask_body(saves, -1, scale);
    ImGui::Dummy(ImVec2(0, px(6, scale)));
    if (!p.noted) kit::centered(menu_text(UI_CAT_COLL_NO_NOTE), kit::kDim);
    kit::centered(menu_text(UI_CAT_SETS_ALL_OFF_NOTE), kit::kDim);
    for (int i = 0; i < p.turn_off_count; i++) {
        const CatRow *r = cat_row(p.turn_off[i]);
        if (!(r->flags & CAT_F_PARTS)) continue;
        char line[320];
        snprintf(line, sizeof line, menu_text(UI_CAT_COLL_PARTS), r->name);
        kit::centered(line, kit::kDim);
    }
}

// Takes out of ids what the queue is bringing.
static void drop_coming(CatIdList *ids) {
    int kept = 0;
    for (int i = 0; i < ids->count; i++) {
        bool comes = false;
        for (int k = 0; k < g_get.n && !comes; k++) comes = !strcmp(cat_row(g_get.row[k])->id, ids->id[i]);
        if (comes) continue;
        if (kept != i) memcpy(ids->id[kept], ids->id[i], sizeof *ids->id);
        kept++;
    }
    ids->count = kept;
}

enum { REASONS = 5 };   // mods named with a reason of their own: the box has no scroll bar
static void more_of(int left, ImU32 col) {
    if (left <= 0) return;
    char line[64];
    snprintf(line, sizeof line, menu_text(UI_CAT_SETUP_MORE), "...", left);
    kit::centered(line, col);
}

static void confirm(float scale) {
    if (g_want_box) ImGui::OpenPopup("##cat_coll"), g_want_box = false;
    if (!kit::box_begin("##cat_coll", 860, scale)) return;
    const bool opened = ImGui::IsWindowAppearing();
    const CatCollection *c = NULL;
    for (int i = 0; i < cat_collection_count() && !c; i++)
        if (!strcmp(cat_collection(i)->id, g_ask)) c = cat_collection(i);
    bool done = false, yes = false;
    int changes = 0;   // how many mods it would switch
    // The rows are built again every few seconds (mod_catalog_source.c): the question stays open and says what is so now.
    if (c && g_plan_generation != cat_generation()) plan(c);
    CatSavesAsk off_saves = {};
    if (c && g_ask_off) {
        changes = g_plan_off.turn_off_count;
        char t[256];
        snprintf(t, sizeof t, menu_text(changes ? UI_CAT_COLL_OFF_ASK : UI_CAT_COLL_OFF_NONE), c->name);
        kit::centered(t, look::kText);
        kit::rule(scale);
        cat_saves_ask(NULL, 0, g_plan_off.turn_off, changes, &off_saves);
        off_body(off_saves, scale);
    } else if (c) {
        changes = g_plan.turn_on_count;
        char t[256];
        snprintf(t, sizeof t, menu_text(g_plan.turn_on_count || g_get.n ? UI_CAT_SETS_TURN_ON_ASK : UI_CAT_SETS_NOTHING), c->name);
        kit::centered(t, look::kText);
        kit::rule(scale);
        if (g_plan.turn_on_count) {
            kit::centered(menu_text(UI_CAT_PLAN_DIFF_ON), look::kLabel);
            kit::names_line(g_plan.turn_on, g_plan.turn_on_part, g_plan.turn_on_count);
            ImGui::Spacing();
            // the ones that wait: at the next load of a save, or the next start
            int later[CATC_PLAN], part[CATC_PLAN], n = 0, restart = 0;
            for (int i = 0; i < g_plan.turn_on_count; i++) {
                const CatRow *r = cat_row(g_plan.turn_on[i]);
                if (r->applies >= CAT_APPLIES_LOAD) part[n] = g_plan.turn_on_part[i], later[n++] = g_plan.turn_on[i], restart |= r->applies == CAT_APPLIES_RESTART;
            }
            if (n) {
                kit::centered(menu_text(restart ? UI_CAT_SETS_NEXT_START : UI_CAT_PLAN_DIFF_NEXT_LOAD), look::kLabel);
                kit::names_line(later, part, n, kit::kDim);
                ImGui::Spacing();
            }
        }
        if (g_get.n) {   // the library has them: installed first, then turned on
            kit::centered(menu_text(UI_CAT_QUEUE_COLL_GETS), look::kLabel);
            kit::names_line(g_get.comes, NULL, g_get.comes_n);
            if (g_get.bytes) {
                char num[24], line[64];
                snprintf(line, sizeof line, menu_text(UI_CAT_QUEUE_IN_ALL), kit::megabytes(g_get.bytes, num));
                kit::centered(line, kit::kDim);
            }
            ImGui::Spacing();
        }
        cattab::scripts(g_all, g_all_n);
        CatSavesAsk saves;
        if (cat_saves_ask(g_all, g_all_n, NULL, 0, &saves)) catsaves::ask_body(saves, -1, scale);
        int left = 0, shown = 0;   // not installed: a line each, with why the library can't help
        for (int i = 0; i < g_plan.missing_count; i++) left += !cat_collection_other_version(c, g_plan.missing[i]);
        if (left) kit::centered(menu_text(UI_CAT_P_NOT_INSTALLED), look::kLabel);
        for (int i = 0; i < g_plan.missing_count && shown < REASONS; i++) {
            if (cat_collection_other_version(c, g_plan.missing[i])) continue;
            const char *id = c->mods[g_plan.missing[i]].id, *why = g_plan.missing_why[i];
            const CatRow *r = cat_row(cat_find(id));
            char line[480];
            snprintf(line, sizeof line, "%s%s%s", r ? r->name : id, why[0] ? ": " : "", why);
            kit::centered(line, look::kDisabled);
            shown++;
        }
        more_of(left - shown, look::kDisabled);
        if (left) ImGui::Spacing();
        {   // installed at a version it doesn't take
            char line[768] = "";
            size_t k = 0;
            for (int i = 0; i < g_plan.missing_count && k < sizeof line - 2; i++) {
                if (!cat_collection_other_version(c, g_plan.missing[i])) continue;
                char one[224];
                cat_collection_mod_text(c, g_plan.missing[i], one, sizeof one);
                k += (size_t)snprintf(line + k, sizeof line - k, "%s%s", k ? ", " : "", one);
            }
            if (k) {
                kit::centered(menu_text(UI_CAT_PLAN_DIFF_VERSION), look::kLabel);
                kit::centered(line, look::kDisabled);
                ImGui::Spacing();
            }
        }
        if (g_plan.skipped_count) {
            kit::centered(menu_text(UI_CAT_SETS_CANT), look::kLabel);
            for (int i = 0; i < g_plan.skipped_count && i < REASONS; i++) {
                char line[CAT_NAME + CAT_WHY + 4];
                snprintf(line, sizeof line, "%s: %s", cat_row(g_plan.skipped[i])->name, g_plan.skipped_why[i]);
                kit::centered(line, kit::kHealthBlocked);
            }
            more_of(g_plan.skipped_count - REASONS, kit::kHealthBlocked);
            ImGui::Spacing();
        }
    }
    if (c && !g_ask_off && g_full[0]) {
        kit::centered(g_full, kit::kHealthBlocked);
        changes = 0;   // none of it, rather than as many as fit
    } else if (c && !g_ask_off && g_get_full[0]) {
        kit::centered(g_get_full, kit::kHealthNote);   // the ones that are here do fit
    }
    const bool gets = c && !g_ask_off && g_get.n && !g_full[0] && !g_get_full[0];
    bool install = false;
    if (c) {
        ImGui::Dummy(ImVec2(0, px(10, scale)));
        // the rows changed the answers under the cursor: it goes to the one that changes nothing
        const int answers = (changes > 0) + gets * 2;
        const bool moved = !opened && g_box_choice != answers;
        g_box_choice = answers;
        if (gets) {
            install = kit::choice(menu_text(UI_CAT_QUEUE_YES_ON), scale, true);
            ImGui::Dummy(ImVec2(0, px(4, scale)));
        }
        if (answers) {   // with saves at stake the cursor starts there too
            if (changes) yes = kit::choice(menu_text(!g_ask_off && g_get.n ? UI_CAT_QUEUE_COLL_HERE : UI_CAT_YES), scale, !gets && !off_saves.saves);
            ImGui::Dummy(ImVec2(0, px(4, scale)));
            done = kit::choice(menu_text(UI_CAT_NO), scale, off_saves.saves > 0);
            catsaves::wary_cursor(off_saves);
        } else {
            done = kit::choice(menu_text(UI_CAT_OK), scale, true);
            if (done && g_ask_off) cat_collection_apply_off(c, &g_done), g_does.known = false;   // off as far as it can be: its note ends
        }
        if (moved) ImGui::SetKeyboardFocusHere(-1);
    } else {
        done = true;   // the collection is gone
    }
    if (kit::cancelled()) done = true;
    if (install) {
        // what it can download goes to the queue first: the lines about how it went leave those out
        const int taken = cat_get_many_add(&g_get, c);
        memset(&g_done, 0, sizeof g_done);   // what this turns on is added as it goes on (installed_too)
        snprintf(g_done_of, sizeof g_done_of, "%s", c->id);
        rt_log("catalog: collection %s installs %d", c->id, taken);
        yes = changes > 0;
        done = true;
    }
    if (yes && c) {
        const uint64_t from = plat_now_ms();
        const int turned = g_ask_off ? cat_collection_apply_off(c, &g_done) : cat_collection_apply(c, &g_done);
        if (install) drop_coming(&g_done.missing), drop_coming(&g_done.cannot);
        snprintf(g_done_of, sizeof g_done_of, "%s", c->id);
        g_done_until = ImGui::GetTime() + 10.0;
        rt_log("catalog: collection %s turned %s %d, failed %d, in %d ms", c->id, g_ask_off ? "off" : "on", turned, g_done.cannot.count, (int)(plat_now_ms() - from));
    }
    if (yes || done) {
        rt_log("catalog: collection confirm %s", yes || install ? "accepted" : "closed");
        ImGui::CloseCurrentPopup();
    }
    kit::box_end();
}

// The mods a collection installed go on one by one, after its other changes: the lines name them too, and show again.
static void installed_too(bool fresh) {
    static CatIdList on;
    char id[CAT_ID];
    if (!cat_queue_collection_on(id, &on) || fresh) return;
    if (g_done.off || strcmp(g_done_of, id)) memset(&g_done, 0, sizeof g_done), memcpy(g_done_of, id, sizeof g_done_of);
    for (int i = 0; i < on.count; i++) cat_id_list_add(&g_done.turned, on.id[i]);
    g_done_until = ImGui::GetTime() + 10.0;
}

// The two lines of how it went: names, or only how many where a line has no room for them. Made again each frame while they
// show (the rows may say by now that a change didn't hold). Always as high as two lines.
static void draw_done(void) {
    const float h = ImGui::GetTextLineHeight(), w = ImGui::GetContentRegionAvail().x;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    if (ImGui::GetTime() < g_done_until) {
        for (int i = 0; i < 2; i++) {
            char line[2048];
            for (int brief = 0; brief < 2; brief++) {
                cat_collection_done_text(&g_done, brief, i ? NULL : line, sizeof line, i ? line : NULL, sizeof line);
                if (ImGui::CalcTextSize(line).x <= w) break;
            }
            cut_text(ImGui::GetWindowDrawList(), ImGui::GetFontSize(), ImVec2(at.x, at.y + i * h), i ? kit::kDim : kit::kHealthNote, line, w);
        }
    }
    ImGui::Dummy(ImVec2(0, 2 * h));
}

void collections_tab(float scale, bool pad, float foot) {
    (void)pad;
    const bool fresh = cattab::entered(&g_last_frame);
    if (fresh) g_scanned = ~0ull, g_read_for = 0, g_place_cursor = true, g_done_until = 0;
    scan();
    const int n = cat_collection_count();
    installed_too(fresh);
    draw_done();
    if (!n) {
        ImGui::Dummy(ImVec2(0, px(50, scale)));
        kit::centered(menu_text(UI_CAT_SETS_NO_COLLECTIONS), kit::kDim);
        return;
    }
    if (g_cursor >= n) g_cursor = n - 1;
    const float gap = px(14, scale);
    ImGui::BeginChild("##shelves", ImVec2(0, ImGui::GetContentRegionAvail().y - foot), ImGuiChildFlags_NavFlattened);
    const float avail = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize;
    const int cols = avail >= px(1100, scale) ? 2 : 1;
    const float w = floorf((avail - gap * (cols - 1)) / cols), h = card_height_of(scale);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    for (int i = 0; i < n; i++) {
        const CatCollection *c = cat_collection(i);
        const ImVec2 a(o.x + (i % cols) * (w + gap), o.y + (i / cols) * (h + gap));
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(i);
        ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
        if (g_place_cursor && i == g_cursor) {   // shown too: opened by --mod-catalog, nothing was pressed that would show it
            ImGui::SetKeyboardFocusHere();
            ImGui::SetNavCursorVisible(true);
        }
        // labeled with its name, so scripted tests press it by that name
        char label[192];
        snprintf(label, sizeof label, "%s###shelf", c->name);
        const bool pressed = ImGui::InvisibleButton(label, ImVec2(w, h), ImGuiButtonFlags_EnableNav | ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        ImGui::PopStyleColor();
        const bool foc = ImGui::IsItemFocused() && GImGui->NavCursorVisible, hov = ImGui::IsItemHovered();
        // X, Space and a right click turn off what is on
        const bool x = foc && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false) || ImGui::IsKeyPressed(ImGuiKey_Space, false));
        const bool toggle = x || (pressed && ImGui::IsMouseReleased(ImGuiMouseButton_Right));
        if (ImGui::IsItemFocused()) g_cursor = i;
        ImGui::PopID();
        if (ImGui::IsRectVisible(a, ImVec2(a.x + w, a.y + h))) draw_card(dl, c, a, w, scale, foc, hov);
        if (pressed || x) {
            snprintf(g_ask, sizeof g_ask, "%s", c->id);
            g_want_box = true, g_done_until = 0;
            g_cursor = i, g_does.known = false;
            look_at_card();
            g_ask_off = g_does.a_off || (toggle && g_does.x_off);
            plan(c);
            if (g_ask_off) rt_log("catalog: collection %s: %d off, %d stay on%s", c->id, g_plan_off.turn_off_count,
                                  g_plan_off.stays_count, g_plan_off.noted ? "" : ", no note");
            else rt_log("catalog: collection %s: %d on, %d missing, %d skipped", c->id, g_plan.turn_on_count,
                        g_plan.missing_count, g_plan.skipped_count);
        }
    }
    g_place_cursor = false;
    ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + ((n + cols - 1) / cols) * (h + gap)));
    ImGui::Dummy(ImVec2(0, 0));
    ImGui::EndChild();
    confirm(scale);
    look_at_card();   // for the footer, drawn after this
}
