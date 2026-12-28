// The mod catalog's window, the banner on F1 > Mods that opens it, and the confirm (catalog_window.h), built from the
// catalog kit (ui/catalog_kit.h) on the catalog model (mod_catalog.h).
//
// Filter chips with counts (stacking), Category / Author / Source / Sort pick lists (kit::pick_list), a search box (typed
// into with a keyboard; with a pad, Y or A on the box opens the menu's text entry, menu_text_begin), the settings that
// match the search as a group over the cards, then the grid. A or X on a card turns its mod on or off: cat_plan_toggle
// says what else changes, and when it lists anything (or refuses) the confirm asks first, in the game's choice-box look.
//
// Once a card is switched the grid keeps its cards and their order (hold_list): one the filter no longer lists stays in
// place, dimmed, so X again undoes the same mod; the next filter or sort lists anew. The mods of the library that are not
// installed are rows too, but no cards here (listed): F1 > Mods has them.
#include "ui/catalog_window.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"   // SetFocusID, NavCursorVisible

#include "ui/catalog_covers.h"
#include "ui/catalog_kit.h"
#include "ui/menu_look.h"

extern "C" {
#include "mod_catalog_source.h"   // cat_source_install, cat_showing, cat_missing_ours
#include "mod_catalog_remote.h"   // CAT_FETCH_PREFIX
#include "mod_library.h"
#include "mod_settings.h"   // MOD_LIMIT
#include "mod_menu.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "ui_plural.h"
#include "ui_text.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // host.h, which is C only
void menu_text_begin(const char *prompt, const char *initial, int max_len, int min_len, uint32_t disabled, int digits_only);
int menu_text_poll(char *out, size_t cap);
}

static float px(float v, float scale) { return roundf(v * scale); }

// ---- state (menu thread only)

static bool g_shown;
static int g_focus = -1;               // the card under the cursor (a row index)
static int g_sort = CAT_SORT_DEFAULT;
static CatFilter g_filter = {0, -1, "", "", 0};
static int g_ctl_word;                 // the footer's A word while the cursor is on a control above the grid (a UiTextId, 0 none)
static bool g_no_match;                // it shows no card and no setting hit (its footer drops X On / Off)
static int g_back_to_pad;              // frames left for the banner to take the cursor back (window closed)
static bool g_search_entry;            // the menu's text entry is up for the search (a pad)
static bool g_search_focus;            // the search box takes the keyboard next frame
static bool g_typing_last;             // a text field had the keyboard at the end of the last frame
static bool g_popup_last;              // a popup (the confirm) was open at the end of the last frame
static char g_note[512];               // a line under the controls: a refused switch
static double g_note_until;

static uint64_t g_focus_gen;            // the rows (cat_generation) g_focus is a number in, and its mod: the cursor follows
static int g_focus_was = -1;           // the mod when the rows are built anew
static char g_focus_id[CAT_ID];

static void note(const char *text, double secs = 8.0) {
    snprintf(g_note, sizeof g_note, "%s", text);
    g_note_until = ImGui::GetTime() + secs;
}

// A line over the cards, in as many lines as the window's width asks for.
static void amber_line(const char *text) {
    ImGui::PushStyleColor(ImGuiCol_Text, kit::kHealthNote);
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

// A row with a card here: a mod that is installed.
static bool listed(const CatRow *r) { return !(r->flags & CAT_F_AVAILABLE); }

static int listed_count(void) {
    int n = 0;
    for (int i = 0; i < cat_count(); i++) n += listed(cat_row(i));
    return n;
}

// ---- the grid's list: the rows that pass the filter, in its order; once a card changed, the list of that moment

static struct {
    bool on;
    CatFilter f;
    int sort, n;
    char id[CAT_MODS_MAX][CAT_ID];
    uint64_t gen;                 // the rows that row[] numbers
    int row[CAT_MODS_MAX];        // id's row, -1 when it is gone
} g_held;
static bool g_away[CAT_MODS_MAX];   // by row: held in the grid though the filter doesn't list it

static bool same_filter(const CatFilter &a, const CatFilter &b) {
    return a.chips == b.chips && a.category == b.category && a.sources == b.sources && !strcmp(a.author, b.author) && !strcmp(a.query, b.query);
}

// The grid's rows into out (CAT_MODS_MAX); returns how many. passing (may be NULL): how many the filter lists.
static int list_rows(int *out, int *passing) {
    static int now[CAT_MODS_MAX];
    int n = cat_query(&g_filter, (CatSort)g_sort, now, CAT_MODS_MAX);
    if (n > CAT_MODS_MAX) n = CAT_MODS_MAX;
    int cards = 0;
    for (int i = 0; i < n; i++)
        if (listed(cat_row(now[i]))) now[cards++] = now[i];
    n = cards;
    if (passing) *passing = n;
    memset(g_away, 0, sizeof g_away);
    if (g_held.on && (g_held.sort != g_sort || !same_filter(g_held.f, g_filter))) g_held.on = false;
    if (!g_held.on) {
        memcpy(out, now, (size_t)n * sizeof *out);
        return n;
    }
    if (g_held.gen != cat_generation()) {
        g_held.gen = cat_generation();
        for (int i = 0; i < g_held.n; i++) g_held.row[i] = cat_find(g_held.id[i]);
    }
    static bool pass[CAT_MODS_MAX], has[CAT_MODS_MAX];
    memset(pass, 0, sizeof pass), memset(has, 0, sizeof has);
    for (int i = 0; i < n; i++) pass[now[i]] = true;
    int m = 0;
    for (int i = 0; i < g_held.n; i++) {
        const int r = g_held.row[i];
        if (r < 0 || r >= CAT_MODS_MAX || has[r] || !listed(cat_row(r))) continue;
        out[m++] = r, has[r] = true, g_away[r] = !pass[r];
    }
    for (int i = 0; i < n && m < CAT_MODS_MAX; i++)   // what came since: after them
        if (!has[now[i]]) out[m++] = now[i];
    return m;
}

// Keeps the grid as it is now; called before a card changes. No-op while it is kept.
static void hold_list(void) {
    static int out[CAT_MODS_MAX];
    const int n = list_rows(out, NULL);   // lets go of one kept for another filter
    if (g_held.on) return;
    g_held.on = true, g_held.f = g_filter, g_held.sort = g_sort, g_held.n = n, g_held.gen = cat_generation();
    for (int i = 0; i < n; i++) snprintf(g_held.id[i], sizeof g_held.id[i], "%s", cat_row(out[i])->id), g_held.row[i] = out[i];
}

// The cursor's mod keeps the cursor when the rows are built anew (an install landed, a list was read).
static void follow_focus(void) {
    if (g_focus_gen != cat_generation() && g_focus >= 0 && g_focus == g_focus_was && g_focus_id[0]) {
        const int i = cat_find(g_focus_id);
        if (i >= 0) g_focus = i;
    }
}
static void remember_focus(void) {
    const CatRow *r = cat_row(g_focus);
    g_focus_gen = cat_generation(), g_focus_was = g_focus;
    snprintf(g_focus_id, sizeof g_focus_id, "%s", r ? r->id : "");
}

static void card_state(const CatRow *r, kit::CardState *s) {
    const int row = (int)(r - cat_row(0));
    s->away = row >= 0 && row < CAT_MODS_MAX && g_away[row];
}

// ---- covers

// The cover picture of a row: its absolute path (cat_picture_path: the card's "cover" inside the mod's folder), "" for none.
// Asked of the disk when the card is first drawn, and again only when the row holds another mod, version or cover, or, while
// there is none, when the rows were built anew: a new set of rows comes every few seconds, mostly the same.
static const char *cover_path(const CatRow *r) {
    static struct { char id[CAT_ID], version[CAT_VERSION], cover[sizeof(CatRow::cover)], path[PLAT_PATH_MAX]; unsigned flags; uint64_t gen; } was[CAT_MODS_MAX];
    const int i = (int)(r - cat_row(0));
    if (i < 0 || i >= CAT_MODS_MAX || i >= cat_count()) return "";
    auto &w = was[i];
    const unsigned flags = r->flags & (CAT_F_AVAILABLE | CAT_F_BUILTIN);
    const bool here = strncmp(w.path, CAT_FETCH_PREFIX, sizeof CAT_FETCH_PREFIX - 1) != 0;   // a library picture's address may change with the library's list
    const bool same = w.gen && w.flags == flags && !strcmp(w.id, r->id) && !strcmp(w.version, r->version) && !strcmp(w.cover, r->cover);
    if (same && ((w.path[0] && here) || w.gen == cat_generation() + 1)) return w.path;
    snprintf(w.id, sizeof w.id, "%s", r->id), snprintf(w.version, sizeof w.version, "%s", r->version), snprintf(w.cover, sizeof w.cover, "%s", r->cover);
    w.flags = flags, w.gen = cat_generation() + 1;   // 0: never asked
    if (!r->cover[0] || !cat_picture_path(i, r->cover, w.path, sizeof w.path)) w.path[0] = 0;
    return w.path;
}

static kit::CardCover cover_of(const CatRow *r) {
    const CatCover c = catalog_cover(cover_path(r));
    return kit::CardCover{c.tex, c.uv0, c.uv1};
}

// ---- the confirm (the game's choice box)

static struct {
    bool want;       // open it at the next frame's popup point
    int row, on;
    uint64_t gen;          // the rows (cat_generation) row and the lists number, and row's mod
    char id[CAT_ID];
    CatPlan plan;
} g_ask;

// A switch that was refused: which mod, and why when the library knows (why: modlib_refusal).
static void refused_note(const char *name, int why, const char *left_off) {
    char reason[300], t[sizeof g_note];
    if (why == MODLIB_WHY_LUA_LIMIT) snprintf(reason, sizeof reason, menu_text(UI_CAT_ORDER_WHY_LUA_LIMIT), MOD_LIMIT);
    else if (why == MODLIB_WHY_FILES_LIMIT) snprintf(reason, sizeof reason, menu_text(UI_CAT_QUEUE_WHY_FILES), ROMFS_MODS_MAX);
    else snprintf(reason, sizeof reason, "%s", menu_text(why == MODLIB_WHY_CANT_WRITE ? UI_CAT_JOB_WHY_CANT_WRITE : UI_CAT_REFUSED_WHY));
    snprintf(t, sizeof t, menu_text(UI_CAT_REFUSED), name, reason);
    rt_log("catalog: %s: refused, reason %d%s%s", name, why, left_off[0] ? "; still off: " : "", left_off);
    if (left_off[0]) {   // the part that did not go back, first: the player has to do something about it
        char off[sizeof g_note + CAT_NAME * 2];
        snprintf(off, sizeof off, menu_text(UI_CAT_LEFT_OFF), left_off);
        snprintf(off + strlen(off), sizeof off - strlen(off), " %s", t);
        note(off);
    } else note(t);
}

// The mods the plan turns off, and the parts of theirs that were on, to turn the same ones on again.
struct Offs {
    const CatPlan &plan;
    int n = 0;   // how many of them are off now
    std::vector<int> parts;
    explicit Offs(const CatPlan &p) : plan(p) {
        for (int i = 0; i < p.turn_off_count; i++)
            for (int s = 0; (cat_row(p.turn_off[i])->flags & CAT_F_PARTS) && s < cat_setting_count(); s++)
                if (cat_setting(s)->row == p.turn_off[i] && !strcmp(cat_setting(s)->stored, "b:1")) parts.push_back(s);
    }
    // Whether each could go on again: one that is on and can't run could not.
    bool can_return() const {
        for (int i = 0; i < plan.turn_off_count; i++)
            if (cat_row(plan.turn_off[i])->health == CAT_HEALTH_BLOCKED) return false;
        return true;
    }
    int back() {   // the row that stays off, or -1: more than the limit were on, or a list can't be written
        int left = -1;
        while (n > 0) {
            const int row = plan.turn_off[--n];
            bool ok = true;
            if (!(cat_row(row)->flags & CAT_F_PARTS)) ok = cat_set_on(row, 1) == 0;
            else
                for (int s : parts)
                    if (cat_setting(s)->row == row) ok &= cat_set_on_part(s, 1) == 0;
            if (!ok) left = row;
        }
        return left;
    }
};

// Turns row on or off with what the plan lists: what it needs first and what it clashes with last, or what needs it first when
// turning off. The first one refused ends it. Turning on, all of it is then put back: nothing is left on that can't run, and
// nothing goes off for a mod that stays off. When there is no room for one more mod, what it clashes with goes off first, which
// may make some; only then, and refused again, those mods come back at the end of the load order. One that can't come back is
// named.
static void apply(int row, int on, const CatPlan &plan) {
    hold_list();
    cat_row_seen(row);   // the player knows it now
    int refused = -1, part = 0, why = MODLIB_WHY_NONE, left = -1;   // the first one refused; one that did not go back on
    const auto done = [&](int res, int i, int p) {
        const int reason = modlib_refusal();
        if (res != 0 && refused < 0) refused = i, part = p, why = reason;
        return refused < 0;
    };
    Offs clash(plan);
    const auto offs = [&] {
        while (clash.n < plan.turn_off_count && done(cat_set_on(plan.turn_off[clash.n], 0), plan.turn_off[clash.n], 0)) clash.n++;
        return refused < 0;
    };
    int n = 0;   // how many of those it needs were turned on
    const auto needs_off = [&] {   // from the first: an entry before one part of it (cat_set_on_part reads which parts are on)
        for (int i = 0; i < n; i++) (void)cat_plan_switch(&plan, i, 0);
        n = 0;
    };
    const auto ons = [&] {
        while (n < plan.turn_on_count && done(cat_plan_switch(&plan, n, 1), plan.turn_on[n], plan.turn_on_part[n])) n++;
        if (refused < 0) done(cat_set_on(row, 1), row, 0);
        if (refused >= 0) needs_off();
        return refused < 0;
    };
    (void)modlib_refusal();   // one left by another switch is not this one's
    if (!on) {
        if (offs()) done(cat_set_on(row, 0), row, 0);
    } else if (ons()) {
        if (!offs()) (void)cat_set_on(row, 0), needs_off(), left = clash.back();
    } else if (plan.turn_off_count && clash.can_return() && (why == MODLIB_WHY_LUA_LIMIT || why == MODLIB_WHY_FILES_LIMIT)) {
        refused = -1;
        if (!offs() || !ons()) left = clash.back();
    }
    (void)modlib_refusal();   // nor one of putting things back the next one's
    const CatRow *r = cat_row(row);
    rt_log("catalog: %s turned %s (%d more on, %d more off)%s", r->id, on ? "on" : "off", plan.turn_on_count,
           plan.turn_off_count, refused >= 0 ? ", refused" : "");
    if (refused >= 0) {
        char name[CAT_NAME * 2];
        cat_plan_name(refused, part, name, sizeof name);
        refused_note(name, why, left >= 0 ? cat_row(left)->name : "");
    }
}

// The rows were built anew under the box (an install landed): the same question about the same mod, with its new numbers.
// False when the mod is gone.
static bool ask_follow(void) {
    if (g_ask.gen == cat_generation()) return true;
    g_ask.gen = cat_generation(), g_ask.row = cat_find(g_ask.id);
    if (g_ask.row < 0) return false;
    (void)cat_plan_toggle(g_ask.row, g_ask.on, &g_ask.plan);
    return true;
}

// A or X on a card: straight away when nothing else changes, else through the confirm.
static void request_toggle(int row) {
    const CatRow *r = cat_row(row);
    if (!r) return;
    CatPlan plan;
    const int on = !r->on;
    if (!cat_plan_toggle(row, on, &plan)) return apply(row, on, plan);
    g_ask.want = true, g_ask.row = row, g_ask.on = on, g_ask.plan = plan, g_ask.gen = cat_generation();
    snprintf(g_ask.id, sizeof g_ask.id, "%s", r->id);
    rt_log("catalog: confirm for %s %s (%d on, %d off%s)", r->id, on ? "on" : "off", plan.turn_on_count, plan.turn_off_count,
           plan.blocked[0] ? ", blocked" : "");
}

// parts: the one part of each that is meant (CatPlan.turn_on_part), NULL for whole rows.
static void names_line(const int *rows, const int *parts, int n) {
    char line[640] = "", more[64];
    size_t k = 0;
    for (int i = 0; i < n; i++) {
        char name[CAT_NAME * 2];
        cat_plan_name(rows[i], parts ? parts[i] : 0, name, sizeof name);
        if (k + strlen(name) + 2 >= sizeof line - sizeof more) {   // whole names only, and how many there are besides
            snprintf(more, sizeof more, menu_text(UI_CAT_AND_MORE), n - i);
            snprintf(line + k, sizeof line - k, " %s", more);
            break;
        }
        if (name[0]) k += (size_t)snprintf(line + k, sizeof line - k, "%s%s", k ? ", " : "", name);
    }
    kit::centered(line, look::kText);
}

// The confirm, when one was asked for: a modal box in the middle of the screen. B or Esc is Cancel.
static void confirm_draw(float scale) {
    if (g_ask.want) {
        ImGui::OpenPopup("##cat_confirm");
        g_ask.want = false;
    }
    if (!kit::box_begin("##cat_confirm", 760, scale)) return;
    const CatRow *r = ask_follow() ? cat_row(g_ask.row) : NULL;
    const CatPlan &p = g_ask.plan;
    bool done = !r, yes = false;   // the mod went under it
    if (r) {
        char t[256];
        snprintf(t, sizeof t, menu_text(p.blocked[0] ? UI_CAT_BLOCKED : g_ask.on ? UI_CAT_CONFIRM_ON : UI_CAT_CONFIRM_OFF), r->name);
        kit::centered(t, look::kText);
        kit::rule(scale);
        if (p.blocked[0]) {
            kit::centered(p.blocked, kit::kHealthBlocked);
        } else {
            if (p.turn_on_count) {
                kit::centered(menu_text(UI_CAT_ALSO_ON), look::kLabel);
                names_line(p.turn_on, p.turn_on_part, p.turn_on_count);
                ImGui::Spacing();
            }
            if (p.turn_off_count) {
                kit::centered(menu_text(UI_CAT_ALSO_OFF), look::kLabel);
                names_line(p.turn_off, NULL, p.turn_off_count);
                ImGui::Spacing();
            }
            if (r->applies >= CAT_APPLIES_LOAD)
                kit::centered(menu_text(r->applies == CAT_APPLIES_RESTART ? UI_CAT_NEXT_START : UI_CAT_NEXT_LOAD), kit::kDim);
        }
        ImGui::Dummy(ImVec2(0, px(14, scale)));
        if (p.blocked[0]) {
            done = kit::choice(menu_text(UI_CAT_OK), scale, true, 300);
        } else {
            yes = kit::choice(menu_text(UI_CAT_YES), scale, true, 300);
            ImGui::Dummy(ImVec2(0, px(4, scale)));
            done = kit::choice(menu_text(UI_CAT_NO), scale, false, 300);
        }
    }
    done |= kit::cancelled();
    if (yes) apply(g_ask.row, g_ask.on, g_ask.plan);
    if (yes || done) {
        rt_log("catalog: confirm %s", yes ? "accepted" : "cancelled");
        ImGui::CloseCurrentPopup();
    }
    kit::box_end();
}

// ---- the controls over the grid

// No chip for who made a mod: the Source pick list says where it came from.
static const struct { unsigned chip; UiTextId name; } kChips[] = {
    {0, UI_CAT_CHIP_ALL}, {CAT_CHIP_ON, UI_CAT_CHIP_ON}, {CAT_CHIP_OFF, UI_CAT_CHIP_OFF},
    {CAT_CHIP_SETTINGS, UI_CAT_CHIP_SETTINGS}, {CAT_CHIP_ATTENTION, UI_CAT_CHIP_ATTENTION}, {CAT_CHIP_NEW, UI_CAT_CHIP_NEW},
};
static const UiTextId kSorts[CAT_SORT_COUNT] = {UI_CAT_SORT_DEFAULT, UI_CAT_SORT_NAME, UI_CAT_SORT_RECENT,
                                                UI_CAT_SORT_AUTHOR, UI_CAT_SORT_CATEGORY, UI_CAT_SORT_ATTENTION};

// kit::chip's width for label and count (its own sum), so a chip that doesn't fit starts a new line.
static float chip_width(const char *label, int count, float scale) {
    char num[16];
    snprintf(num, sizeof num, "%d", count);
    return px(12, scale) * 2 + px(6, scale) + ImGui::CalcTextSize(label).x + px(7, scale) + ImGui::CalcTextSize(num).x;
}

// The footer's A word when the cursor is on the control drawn last by id (the id string its button was made with).
static void ctl_focus(const char *id, UiTextId word) {
    if (GImGui->NavCursorVisible && GImGui->NavId == ImGui::GetID(id)) g_ctl_word = (int)word;
}

// How many cards kChips[k] alone shows: counted again when the rows change.
static int chip_count(size_t k) {
    static int rows[CAT_MODS_MAX], count[sizeof kChips / sizeof *kChips];
    static uint64_t gen = ~0ull;
    if (gen != cat_generation()) {
        gen = cat_generation();
        for (size_t c = 0; c < sizeof kChips / sizeof *kChips; c++) {
            CatFilter f = {kChips[c].chip, -1, "", "", 0};
            const int all = cat_query(&f, CAT_SORT_NAME, rows, CAT_MODS_MAX);
            count[c] = 0;
            for (int i = 0; i < all && i < CAT_MODS_MAX; i++) count[c] += listed(cat_row(rows[i]));
        }
    }
    return count[k];
}

static void chips_row(float scale) {
    const float gap = px(8, scale), right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    for (size_t i = 0; i < sizeof kChips / sizeof *kChips; i++) {
        const char *name = menu_text(kChips[i].name);
        const int count = chip_count(i);
        if (i) {
            ImGui::SameLine(0, gap);
            if (ImGui::GetCursorScreenPos().x + chip_width(name, count, scale) > right) ImGui::NewLine();
        }
        const bool on = kChips[i].chip ? (g_filter.chips & kChips[i].chip) != 0 : g_filter.chips == 0;
        char label[96];
        snprintf(label, sizeof label, "%s##chip%u", name, kChips[i].chip);
        if (kit::chip(label, count, on, scale)) {
            g_filter.chips = kChips[i].chip ? g_filter.chips ^ kChips[i].chip : 0;
            const unsigned one_of = CAT_CHIP_ON | CAT_CHIP_OFF;   // no mod is both: the one picked last
            if (g_filter.chips & kChips[i].chip & one_of) g_filter.chips &= ~one_of | kChips[i].chip;
        }
        ctl_focus(label, UI_CAT_FILTER);
    }
}

// ---- the pick lists (kit::pick_list): Category, Author, Source, Sort. Each choice shows how many rows it holds.

// The order the Source list shows them: Included, the mod library, then the sites, then Imported (by hand).
static const int kSourceOrder[CAT_SRC_COUNT] = {CAT_SRC_BUILTIN, CAT_SRC_LIBRARY, CAT_SRC_NEXUS, CAT_SRC_GAMEBANANA, CAT_SRC_IMPORTED};

static int authors_cmp(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }

static void filter_pickers(float scale) {
    char shown[160];
    static kit::PickItem items[CAT_MODS_MAX + 1];
    const int all = listed_count();
    int n, sel;
    {   // Category: Any, then all of them in the catalog's order with Other last; one that holds no row is greyed, not
        // hidden. A row counts under every category it lists (CatRow.cats), so the counts can add up to more than Any.
        static int cats[CAT_CATEGORY_COUNT + 1];
        items[0] = {menu_text(UI_CAT_ANY), all}, cats[0] = -1, n = 1, sel = 0;
        for (int step = 1; step <= CAT_CATEGORY_COUNT; step++) {
            const int k = step % CAT_CATEGORY_COUNT;   // 1 ... COUNT-1, then 0 (Other)
            int c = 0;
            for (int i = 0; i < cat_count(); i++) c += listed(cat_row(i)) && cat_row_in(cat_row(i), k);
            if (g_filter.category == k) sel = n;
            cats[n] = k, items[n++] = {menu_text((UiTextId)(UI_CAT_CATEGORY_OTHER + k)), c};
        }
        snprintf(shown, sizeof shown, menu_text(UI_CAT_CATEGORY), items[sel].label);
        if (kit::pick_list("category", shown, items, n, &sel, scale)) {
            g_filter.category = cats[sel];
            rt_log("catalog: category %s", g_filter.category < 0 ? "any" : cat_category_id((CatCategory)g_filter.category));
        }
        ctl_focus("###pick_btn_category", UI_CAT_CHANGE_CATEGORY);
    }
    ImGui::SameLine(0, px(8, scale));
    {   // Author: Anyone, then every author by name (as the first mod writes it; case and spaces don't count)
        static const char *names[CAT_MODS_MAX];
        int na = 0;
        for (int i = 0; i < cat_count() && na < CAT_MODS_MAX; i++) {
            const char *a = cat_row(i)->author;
            bool seen = !a[0] || !listed(cat_row(i));
            for (int k = 0; k < na && !seen; k++) seen = cat_same_author(names[k], a);
            if (!seen) names[na++] = a;
        }
        qsort(names, (size_t)na, sizeof *names, authors_cmp);
        items[0] = {menu_text(UI_CAT_ANYONE), all}, n = 1, sel = 0;
        for (int k = 0; k < na; k++) {
            int c = 0;
            for (int i = 0; i < cat_count(); i++) c += listed(cat_row(i)) && cat_same_author(cat_row(i)->author, names[k]);
            if (cat_same_author(g_filter.author, names[k])) sel = n;
            items[n++] = {names[k], c};
        }
        snprintf(shown, sizeof shown, menu_text(UI_CAT_AUTHOR), items[sel].label);
        if (kit::pick_list("author", shown, items, n, &sel, scale)) {
            snprintf(g_filter.author, sizeof g_filter.author, "%s", sel ? items[sel].label : "");
            rt_log("catalog: author %s", sel ? g_filter.author : "anyone");
        }
        ctl_focus("###pick_btn_author", UI_CAT_CHANGE_AUTHOR);
    }
    ImGui::SameLine(0, px(8, scale));
    {   // Source: Any, then Included, Mod library, Nexus Mods, GameBanana, Imported (every one, with its count: 0 when none)
        items[0] = {menu_text(UI_CAT_SOURCE_ANY), all}, n = 1, sel = 0;
        for (int k = 0; k < CAT_SRC_COUNT; k++) {
            const int src = kSourceOrder[k];
            int c = 0;
            for (int i = 0; i < cat_count(); i++) c += listed(cat_row(i)) && cat_row_source(cat_row(i)) == src;
            if (g_filter.sources == 1u << src) sel = n;
            items[n++] = {cat_source_name(src), c};   // in the menu language
        }
        snprintf(shown, sizeof shown, menu_text(UI_CAT_SOURCE), items[sel].label);
        if (kit::pick_list("source", shown, items, n, &sel, scale)) {
            g_filter.sources = sel ? 1u << kSourceOrder[sel - 1] : 0;
            rt_log("catalog: source %d", sel ? kSourceOrder[sel - 1] : -1);
        }
        ctl_focus("###pick_btn_source", UI_CAT_CHANGE_SOURCE);
    }
    ImGui::SameLine(0, px(8, scale));
    {   // Sort
        for (int k = 0; k < CAT_SORT_COUNT; k++) items[k] = {menu_text(kSorts[k]), -1};
        sel = g_sort;
        snprintf(shown, sizeof shown, menu_text(UI_CAT_SORT), items[sel].label);
        if (kit::pick_list("sort", shown, items, CAT_SORT_COUNT, &sel, scale)) {
            g_sort = sel;
            rt_log("catalog: sort %d", g_sort);
        }
        ctl_focus("###pick_btn_sort", UI_CAT_CHANGE_SORT);
    }
}

// The search box: a text field for a keyboard; for a pad a field-looking button that opens the menu's text entry.
static void search_box(float width, float scale, bool pad) {
    const bool y = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false) && !ImGui::IsPopupOpen((const char *)NULL, ImGuiPopupFlags_AnyPopupId);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(8 / 255.0f, 12 / 255.0f, 18 / 255.0f, 0.9f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(126 / 255.0f, 219 / 255.0f, 229 / 255.0f, 0.45f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    ImGui::SetNextItemWidth(width);
    bool open_entry = y;
    if (pad) {
        const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + width, a.y + ImGui::GetFrameHeight());
        ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
        open_entry |= ImGui::InvisibleButton("##search_pad", ImVec2(width, ImGui::GetFrameHeight()), ImGuiButtonFlags_EnableNav);
        ctl_focus("##search_pad", UI_CAT_HINT_SEARCH);
        ImGui::PopStyleColor();
        const bool foc = ImGui::IsItemFocused() && GImGui->NavCursorVisible;
        ImDrawList *dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(a, b, foc ? look::kCursor : IM_COL32(8, 12, 18, 230));
        dl->AddRect(a, b, foc ? look::kRim : IM_COL32(126, 219, 229, 115), 0, 0, foc ? 2.0f * scale : 1.0f);
        const float cy = (a.y + b.y) * 0.5f;
        const float capw = look::cap_width("Y", scale, true);
        look::cap(dl, a.x + px(8, scale), cy, "Y", scale, true);
        const char *t = g_filter.query[0] ? g_filter.query : menu_text(UI_CAT_SEARCH_HINT);
        const ImVec2 ts = ImGui::CalcTextSize(t);
        dl->AddText(ImVec2(a.x + px(16, scale) + capw, roundf(cy - ts.y * 0.5f)), g_filter.query[0] ? look::kText : kit::kDim, t);
    } else {
        ImGui::InputTextWithHint("##search", menu_text(UI_CAT_SEARCH_HINT), g_filter.query, sizeof g_filter.query);
        // by its id: Dear ImGui drops SetKeyboardFocusHere when the card with the cursor is drawn after the box
        if (g_search_focus) ImGui::ActivateItemByID(ImGui::GetItemID()), GImGui->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
        g_search_focus = false;
    }
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
    if (open_entry && !g_search_entry) {
        g_search_entry = true;
        menu_text_begin(menu_text(UI_CAT_SEARCH_PROMPT), g_filter.query, 40, 0, 0, 0);
        rt_log("catalog: search entry opened");
    }
}

void catalog_window_text_poll(void) {
    if (!g_search_entry) return;
    char buf[sizeof g_filter.query * 3];
    const int a = menu_text_poll(buf, sizeof buf);
    if (!a) return;
    g_search_entry = false;
    if (a > 0) {
        snprintf(g_filter.query, sizeof g_filter.query, "%s", buf);
        kit::grid_take_cursor();   // the cursor to the first result
    }
    rt_log("catalog: search entry %s", a > 0 ? "answered" : "cancelled");
}

// The settings the search found, over the cards: a group head, then up to two rows of hits, each
// "label  value" with its mod's name; A or a click puts the cursor on that mod's card.
static void settings_hits(float scale, int *hits, int n) {
    char head[64];
    snprintf(head, sizeof head, menu_text(UI_CAT_SETTINGS_HITS), n);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::Dummy(ImVec2(w, look::group_head(dl, ImGui::GetCursorScreenPos(), w, head, scale)));
    const int cols = 3, show = n < cols * 2 ? n : cols * 2;
    const float gap = px(10, scale), cw = floorf((w - gap * (cols - 1)) / cols), h = ImGui::GetFrameHeight();
    for (int i = 0; i < show; i++) {
        const CatSetting *s = cat_setting(hits[i]);
        const CatRow *r = s ? cat_row(s->row) : NULL;
        if (!s || !r) continue;
        if (i % cols) ImGui::SameLine(0, gap);
        const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + cw, a.y + h);
        ImGui::PushID(hits[i]);
        ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
        if (ImGui::InvisibleButton("##hit", ImVec2(cw, h), ImGuiButtonFlags_EnableNav)) {
            g_focus = s->row;
            kit::grid_take_cursor(true);
            rt_log("catalog: setting hit %s.%s", r->id, s->key);
        }
        ImGui::PopStyleColor();
        ctl_focus("##hit", UI_CAT_PICK);
        const bool foc = ImGui::IsItemFocused() && GImGui->NavCursorVisible;
        look::row_plate(dl, a, b, px(8, scale), scale, foc, ImGui::IsItemHovered());
        const float cy = (a.y + b.y) * 0.5f, fs = ImGui::GetFontSize() * 0.8f;
        ImFont *f = ImGui::GetFont();
        const float vw = f->CalcTextSizeA(fs, FLT_MAX, 0, s->value).x;
        char in[CAT_NAME + CAT_NAME + 8];
        snprintf(in, sizeof in, menu_text(UI_CAT_HIT_IN), r->name, s->label);
        dl->PushClipRect(a, ImVec2(b.x - vw - px(20, scale), b.y), true);
        dl->AddText(f, fs, ImVec2(a.x + px(12, scale), cy - fs * 0.5f), look::kText, in);
        dl->PopClipRect();
        dl->AddText(f, fs, ImVec2(b.x - vw - px(12, scale), cy - fs * 0.5f), look::kLabel, s->value);
        ImGui::PopID();
    }
    if (n > show) {   // more than the two rows hold: say so, and how to get to them
        char more[160];
        snprintf(more, sizeof more, menu_text(UI_CAT_HITS_MORE), n - show);
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kit::kDim), "%s", more);
    }
    ImGui::Dummy(ImVec2(0, px(4, scale)));
}

static void body(float scale, bool pad, float foot) {
    g_ctl_word = 0;
    follow_focus();
    chips_row(scale);
    ImGui::Dummy(ImVec2(0, px(2, scale)));
    filter_pickers(scale);
    ImGui::SameLine(0, px(16, scale));
    static int rows[CAT_MODS_MAX];
    int passing;
    const int n = list_rows(rows, &passing);
    {   // the search box, then "n of all" at the right
        char shown[48];
        snprintf(shown, sizeof shown, menu_text(UI_CAT_SHOWN), passing, listed_count());
        const float sw = ImGui::CalcTextSize(shown).x, w = ImGui::GetContentRegionAvail().x - sw - px(16, scale);
        search_box(fmaxf(w, px(200, scale)), scale, pad);
        ImGui::SameLine(0, px(16, scale));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kit::kDim), "%s", shown);
    }
    if (g_note[0] && ImGui::GetTime() < g_note_until) amber_line(g_note);
    else if (cat_missing_ours()) amber_line(menu_text(UI_CAT_OURS_MISSING));
    else ImGui::Dummy(ImVec2(0, px(4, scale)));
    static int hits[CAT_SETTINGS_MAX];
    int nh = 0;
    if (g_filter.query[0]) {   // only those whose mod has a card here, which picking one leads to: the other filters count for them too
        static bool here[CAT_MODS_MAX];
        memset(here, 0, sizeof here);
        for (int i = 0; i < n; i++) here[rows[i]] = true;
        const int all = cat_search_settings(g_filter.query, hits, CAT_SETTINGS_MAX);
        for (int i = 0; i < all && i < CAT_SETTINGS_MAX; i++) {
            const int r = cat_setting(hits[i])->row;
            if (r >= 0 && r < CAT_MODS_MAX && here[r]) hits[nh++] = hits[i];
        }
    }
    if (nh) {
        settings_hits(scale, hits, nh);
        char head[64];
        snprintf(head, sizeof head, menu_text(UI_CAT_MODS_HITS), n);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float w = ImGui::GetContentRegionAvail().x;
        ImGui::Dummy(ImVec2(w, look::group_head(dl, ImGui::GetCursorScreenPos(), w, head, scale)));
    }
    static int to_clear;   // frames left for Clear to take a pad's cursor, when the card that had it is gone
    if (n) to_clear = 0;
    else if (!g_no_match) to_clear = 8;
    g_no_match = !n;
    if (!n) {
        ImGui::Dummy(ImVec2(0, px(30, scale)));
        kit::centered(menu_text(UI_CAT_NO_MATCH), kit::kDim);
        ImGui::Dummy(ImVec2(0, px(10, scale)));
        ImGui::SetCursorPosX(roundf((ImGui::GetWindowWidth() - px(220, scale)) * 0.5f));
        if (to_clear && pad && !g_ctl_word && !ImGui::GetIO().WantTextInput && !ImGui::IsPopupOpen((const char *)NULL, ImGuiPopupFlags_AnyPopupId))
            to_clear--, ImGui::SetKeyboardFocusHere();
        if (kit::slant_button(menu_text(UI_CAT_CLEAR), ImVec2(px(220, scale), 0), scale)) g_filter = CatFilter{0, -1, "", "", 0};
        if (ImGui::IsItemFocused()) to_clear = 0;
        return;
    }
    const kit::GridEvent ev = kit::grid("##catalog_grid", rows, n, &g_focus, px(330, scale), ImGui::GetContentRegionAvail().y - foot, scale);
    remember_focus();
    if (ev.type != kit::GRID_NONE) request_toggle(ev.row);
}

// ---- the window

void catalog_window_show(void) {
    g_shown = true;
    cat_showing();
    g_focus = -1;
    g_filter = CatFilter{0, -1, "", "", 0};   // no filter left from the last time
    g_held.on = false;
    g_note[0] = 0;
    kit::set_cover_source(cover_of);
    kit::set_state_source(card_state);
    rt_log("catalog: window opened");
}

void catalog_window_hide(void) {
    if (g_shown) rt_log("catalog: window closed with the menu");
    g_shown = false;
    g_back_to_pad = 0;
}

// X and Space are the catalog's own keys (turn on or off). Dear ImGui presses the item under its cursor with them too, as
// with A and Enter, such as a chip. Owned by the catalog they only do what it asks of them (its own
// reads take any owner). Each frame, for the next one: that is when Dear ImGui looks at them.
static void keep_keys(void) {
    const ImGuiID owner = ImHashStr("##catalog_keys");
    ImGui::SetKeyOwner(ImGuiKey_GamepadFaceUp, owner);
    ImGui::SetKeyOwner(ImGuiKey_Space, owner);
}

bool catalog_window_draw(float scale) {
    if (!g_shown) return false;
    cat_refresh();
    const bool pad = kit::pad_last();
    const bool popup_was_open = ImGui::IsPopupOpen((const char *)NULL, ImGuiPopupFlags_AnyPopupId) || g_popup_last;
    const bool typing_was = g_typing_last;
    if (kit::window_begin("##catalog", menu_text(UI_CAT_TITLE), NULL, scale)) {
        const float foot = ImGui::GetFrameHeight() + ImGui::GetStyle().WindowPadding.y + px(16, scale);
        body(scale, pad, foot);
        // keyboard: Ctrl+F (or /) to the search box
        if (!typing_was && ((ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) || ImGui::IsKeyPressed(ImGuiKey_Slash, false)))
            g_search_focus = true;
        const kit::Hint toggle = {"X", "Space", menu_text(UI_CAT_HINT_TOGGLE)}, search = {"Y", "Ctrl+F", menu_text(UI_CAT_HINT_SEARCH)},
                        back = {"B", "Esc", menu_text(UI_CAT_HINT_BACK)};
        if (kit::pick_list_open()) {   // A picks, B closes it
            const kit::Hint hints[] = {{"A", "Enter", menu_text(UI_CAT_PICK)}, back};
            kit::footer(hints, 2, scale, pad);
        } else if (g_ctl_word || g_no_match) {   // on a chip, a pick list, the search box or Clear: A names what it does, X has nothing to turn on
            const kit::Hint hints[] = {{"A", "Enter", menu_text(g_ctl_word ? (UiTextId)g_ctl_word : UI_CAT_CLEAR)}, search, back};
            kit::footer(hints, 3, scale, pad);
        } else {
            const kit::Hint hints[] = {toggle, search, back};
            kit::footer(hints, 3, scale, pad);
        }
        confirm_draw(scale);
    }
    kit::window_end();
    g_popup_last = ImGui::IsPopupOpen((const char *)NULL, ImGuiPopupFlags_AnyPopupId);
    g_typing_last = ImGui::GetIO().WantTextInput;
    // B or Esc: back to the F1 menu, unless it shut a box or left the search box
    if (!popup_was_open && !typing_was && !g_search_entry && kit::cancelled()) {
        g_shown = false;
        g_back_to_pad = 8;   // tried each frame until it holds: the F1 window coming back starts with its own focus
        rt_log("catalog: window closed");
    }
    if (g_shown) keep_keys();
    return true;
}

// ---- the banner on F1 > Mods

// The mods that are on: in the load order (rank 1 = highest priority first), then those without a place in it by name.
static int name_cmp(const char *a, const char *b) {   // ASCII case-blind
    for (;; a++, b++) {
        const int x = (unsigned char)*a, y = (unsigned char)*b;
        const int lx = x >= 'A' && x <= 'Z' ? x + 32 : x, ly = y >= 'A' && y <= 'Z' ? y + 32 : y;
        if (lx != ly || !x) return lx - ly;
    }
}

static int on_now_cmp(const void *pa, const void *pb) {
    const CatRow *a = cat_row(*(const int *)pa), *b = cat_row(*(const int *)pb);
    if ((a->load_rank > 0) != (b->load_rank > 0)) return a->load_rank > 0 ? -1 : 1;
    if (a->load_rank != b->load_rank) return a->load_rank - b->load_rank;
    const int c = name_cmp(a->name, b->name);
    return c ? c : strcmp(a->id, b->id);
}

static int on_now_rows(int *out, int cap) {
    int n = 0;
    for (int i = 0; i < cat_count() && n < cap; i++) {
        const CatRow *r = cat_row(i);
        if (r->on && listed(r)) out[n++] = i;
    }
    qsort(out, (size_t)n, sizeof *out, on_now_cmp);
    return n;
}

static bool g_pad_ready;

// Whether the banner can show all at once: the rows are there and the banner's covers have loaded. Looked at from its first frame
// until it is so (at the latest PAD_ROWS seconds without rows, PAD_COVERS more for the covers: one may come from the library),
// then not again while it stays in view. With the covers still held it is so in that first frame.
enum { PAD_SHOWN = 3 };
static bool pad_ready(const int *on_rows, int n_on) {
    static const double PAD_ROWS = 3, PAD_COVERS = 1;
    static int last_frame = -10;
    static double since, rows_at;
    const int frame = ImGui::GetFrameCount();
    const double now = ImGui::GetTime();
    if (frame > last_frame + 1) g_pad_ready = false, since = now, rows_at = -1;
    last_frame = frame;
    if (g_pad_ready) return true;
    if (!cat_count()) return g_pad_ready = now - since > PAD_ROWS;
    if (rows_at < 0) rows_at = now;
    bool all = true;
    for (int k = 0; k < n_on && k < PAD_SHOWN; k++) all &= catalog_cover(cover_path(cat_row(on_rows[k]))).settled;   // asks for each
    g_pad_ready = all || now - rows_at > PAD_COVERS;
    if (g_pad_ready) rt_log("catalog: the banner is complete after %d ms, its mods known after %d%s", (int)((now - since) * 1000), (int)((rows_at - since) * 1000), all ? "" : ", a cover is missing");
    return g_pad_ready;
}

bool catalog_launch_pad(float scale, bool focus_first) {
    cat_source_install();   // the first look at F1 > Mods: until then the list costs nothing
    cat_refresh();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float w = ImGui::GetContentRegionAvail().x, h = px(132, scale), cut = px(16, scale);
    bool took = false;
    static int on_rows[CAT_MODS_MAX];
    const int n_on = on_now_rows(on_rows, CAT_MODS_MAX);
    const bool ready = pad_ready(on_rows, n_on);
    const int installed = listed_count();
    {   // the banner: three covers of mods that are on (patterns until covers come), then what it opens
        const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
        ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
        // labeled with the title it shows (scripted tests press it by that name, menu.cpp padpress), the id fixed
        char id[160];
        snprintf(id, sizeof id, "%s###catalog_banner", ui_text(UI_CAT_PAD_OPEN));
        const bool pressed = ImGui::InvisibleButton(id, ImVec2(w, h), ImGuiButtonFlags_EnableNav);
        ImGui::PopStyleColor();
        if (g_back_to_pad && ImGui::IsItemFocused()) g_back_to_pad = 0;
        if (focus_first || g_back_to_pad) {
            if (g_back_to_pad) ImGui::NavMoveRequestCancel(), g_back_to_pad--;
            ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
            ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
            ImGui::SetNavCursorVisible(true);
            took = true;
        }
        const bool foc = ImGui::IsItemFocused() && GImGui->NavCursorVisible, hov = ImGui::IsItemHovered();
        look::plate(dl, a, b, cut, foc ? look::kCursor : hov ? look::kPlateHover : look::kPlate);
        const float capx = b.x - cut - px(24, scale) - look::cap_width("A", scale, true);
        if (ready) {
            const float cw = roundf(h * 16.0f / 9.0f * 0.78f), ch = roundf(cw * 9.0f / 16.0f), cy = a.y + (h - ch) * 0.5f;
            int shown = 0;
            for (int k = 0; k < n_on && shown < PAD_SHOWN; k++) {
                const CatRow *r = cat_row(on_rows[k]);
                const ImVec2 ca(a.x + px(14, scale) + shown * (cw * 0.62f), cy + shown * px(4, scale));
                const kit::CardCover c = cover_of(r);
                if (c.tex) dl->AddImage(c.tex, ca, ImVec2(ca.x + cw, ca.y + ch), c.uv0, c.uv1);
                else kit::cover_pattern(dl, ca, ImVec2(ca.x + cw, ca.y + ch), r->hue, r->motif, (int)(r->added + 7u * (unsigned)r->id[0]));
                dl->AddRect(ca, ImVec2(ca.x + cw, ca.y + ch), IM_COL32(0, 0, 0, 160));
                shown++;
            }
            const float tx = a.x + px(14, scale) + (shown ? cw + (shown - 1) * cw * 0.62f : 0) + px(24, scale);
            ImFont *f = ImGui::GetFont();
            const float F = ImGui::GetFontSize();
            dl->AddText(f, F * 1.25f, ImVec2(tx, a.y + px(26, scale)), look::kText, menu_text(UI_CAT_PAD_OPEN));
            char t[256];
            snprintf(t, sizeof t, menu_text(ui_plural_id(menu_lang(), installed, UI_CAT_PAD_COUNTS_ONE, UI_CAT_PAD_COUNTS)), installed, n_on);
            dl->AddText(f, F * 0.85f, ImVec2(tx, a.y + px(26, scale) + F * 1.25f + px(8, scale)), kit::kDim, t, NULL,
                        capx - px(24, scale) - tx);   // wrapped before the A cap
        }
        look::cap(dl, capx, (a.y + b.y) * 0.5f, "A", scale, true);
        if (foc) look::rim(dl, a, b, cut, look::kRim, 2.0f * scale);
        if (pressed) catalog_window_show();
    }
    ImGui::Dummy(ImVec2(0, px(6, scale)));
    return took;
}
