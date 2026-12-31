// The mod catalog's window, the launch pad on F1 > Mods and the confirm both share (catalog_window.h), built from the
// catalog kit (ui/catalog_kit.h) on the catalog model (mod_catalog.h).
//
// Catalog tab: filter chips with counts (stacking), Category / Author / Source / Sort pick lists (kit::pick_list), a search box (typed
// into with a keyboard; with a pad, Y or A on the box opens the menu's text entry, menu_text_begin), the settings that
// match the search as a group over the cards, then the grid. A on a card opens the mod's page (ui/catalog_page.cpp, in place
// of the grid; LB / RB the previous or next mod). B on a page goes back where it came from: the page whose link opened it, the
// grid, What's New, or F1 > Mods with the cursor on the row it was opened from. X turns the mod on or off: cat_plan_toggle says what else changes, and when it lists anything (or refuses) the confirm asks first, in the game's choice-box look.
//
// A mod of the library that is not installed is a card too: X installs it, or opens the box that says where to get it. card_state is the
// one place that decides what a card says about the library's work (mod_catalog.h cat_row_job); the kit draws it.
// Collections is ui/catalog_collections_tab.cpp, Profiles ui/catalog_profiles_tab.cpp. Load order carries the priority list of ui/mods_page.cpp (mods_load_order) with a health dot per row.
//
// Once a card is switched or installed the grid keeps its cards and their order (hold_list): one the filter no longer lists stays in
// place, dimmed, so X again undoes the same mod; the next filter, sort or tab lists anew.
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
#include "ui/catalog_file.h"
#include "ui/catalog_folder.h"
#include "ui/catalog_kit.h"
#include "ui/catalog_mods_off.h"
#include "ui/catalog_offs.h"
#include "ui/catalog_page.h"
#include "ui/catalog_queue.h"
#include "ui/catalog_restart.h"
#include "ui/catalog_saves.h"
#include "ui/catalog_tabs.h"
#include "ui/catalog_updates.h"
#include "ui/menu_look.h"
#include "ui/mods_page.h"
#include "ui/option_rows.h"
#include "ui/update_ui.h"         // upd_ui_window_up

extern "C" {
#include "mod_catalog_collection_off.h"
#include "mod_catalog_job.h"      // cat_row_site
#include "mod_catalog_queue.h"
#include "mod_catalog_source.h"   // cat_source_install, cat_showing, cat_missing_ours
#include "mod_catalog_remote.h"   // CAT_FETCH_PREFIX
#include "mod_catalog_withdrawn.h"
#include "mod_library.h"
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

enum { TAB_CATALOG, TAB_COLLECTIONS, TAB_LOAD_ORDER, TAB_PROFILES, TAB_COUNT };   // Profiles last: one holds the load order too

static bool g_shown;
static int g_tab;
static int g_focus = -1;               // the card under the cursor (a row index)
static int g_sort = CAT_SORT_DEFAULT;
static CatFilter g_filter = {0, -1, "", "", 0};
static int g_cursor_card = -1;         // the card under the cursor this frame (kit::GridEvent.cursor), -1 none
static int g_ctl_word;                 // the footer's A word while the cursor is on a control above the grid (a UiTextId, 0 none)
static bool g_no_match;                // it shows no card and no setting hit (its footer drops X On / Off)
static bool g_loading;                 // it says that the mods are being read, and has no card to press
static int g_back_to_pad;              // frames left for the launch pad's banner to take the cursor back (window closed)
static char g_moved[CAT_ID + 8];       // the notice of F1 > Game that opened a page (catalog_moved_rows), which takes the cursor back
static int g_moved_until;              // tried up to this frame: the F1 window coming back starts with its own focus
static bool g_search_entry;            // the menu's text entry is up for the search (a pad)
static bool g_search_focus;            // the search box takes the keyboard next frame
static bool g_typing_last;             // a text field had the keyboard at the end of the last frame
static bool g_popup_last;              // a popup (the confirm) was open at the end of the last frame
static char g_note[CAT_QUEUE_NOTE];    // a line under the controls: a refused switch
static bool g_note_plain;              // it is no fault (the player's own answer): dim, not amber
static double g_note_until;
static CatalogFrom g_from;             // the door the window was opened by: where B on the first page goes
// The way up from a page a link opened: the pages before it. g_page_last is the page shown at the end of the last frame, so a
// page opened by a link is seen. Mod ids, as the rows are built anew under an open page (an install landed) and their numbers
// change.
static char g_page_stack[8][CAT_ID];
static int g_page_depth;
static char g_page_last[CAT_ID];
static char g_open_id[CAT_ID];          // the mod whose page What's New asked for, until the list has it (open_waiting)
static float g_open_left;               // the seconds it still waits, while the window is drawn
enum { BACK_GRID, BACK_DOOR };          // where B goes from the first page: to the grid, or out by the door it came in (g_from)
static int g_page_back = BACK_GRID;
// The page was opened from the cards, so there is an order to step through: LB / RB and the strip with the mods beside it. Any
// other door leaves it false; so does a page a link opened (page_steps).
static bool g_page_in_order;
static void page_was(int row) {
    const CatRow *r = cat_row(row);
    snprintf(g_page_last, sizeof g_page_last, "%s", r ? r->id : "");
}
// The page B goes back to, -1 none; one whose mod is gone is left out.
static int page_up(void) {
    for (; g_page_depth; g_page_depth--) {
        const int i = cat_find(g_page_stack[g_page_depth - 1]);
        if (i >= 0) return i;
    }
    return -1;
}

// The way back from a page to the cards: the mod the page showed last, and the place in the list of the card that had the cursor
// or whose page it was, for a mod that has no card there.
static bool g_from_page;
static char g_page_card[CAT_ID];
static int g_card_at;

static char g_pad_row[CAT_ID];          // the "On now" row that takes the cursor back after B (its mod id)
static int g_pad_row_frames;
static bool g_offline;                  // the library was out of reach at the last look: a read after that is shown

static uint64_t g_focus_gen;            // the rows (cat_generation) g_focus is a number in, and its mod: the cursor follows
static int g_focus_was = -1;           // the mod when the rows are built anew
static char g_focus_id[CAT_ID];

static void note(const char *text, double secs = 8.0, bool plain = false) {
    g_note_plain = plain;
    snprintf(g_note, sizeof g_note, "%s", text);
    g_note_until = ImGui::GetTime() + secs;
}

// A line over the cards, in as many lines as the window's width asks for.
static void amber_line(const char *text, bool plain = false) {
    ImGui::PushStyleColor(ImGuiCol_Text, plain ? kit::kDim : kit::kHealthNote);
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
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
        if (r < 0 || r >= CAT_MODS_MAX || has[r]) continue;
        out[m++] = r, has[r] = true, g_away[r] = !pass[r];
    }
    for (int i = 0; i < n && m < CAT_MODS_MAX; i++)   // what came since: after them
        if (!has[now[i]]) out[m++] = now[i];
    return m;
}

// Keeps the grid as it is now; called before a card changes. No-op while it is kept, and from F1 > Mods (no grid).
static void hold_list(void) {
    if (!g_shown) return;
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

// The place of the cursor's card in the list.
static void remember_place(const int *rows, int n) {
    for (int i = 0; i < n; i++)
        if (rows[i] == g_focus) g_card_at = i;
}

// The cards are back after a page: the cursor goes to the card of the mod it showed last (LB / RB may have stepped on), or to
// the one now at its place when it has none here (the filter leaves it out, it was removed), and shows, as the page hides it.
static void back_to_cards(const int *rows, int n) {
    if (!g_from_page) return;
    g_from_page = false;
    if (!n) return;
    const int row = cat_find(g_page_card);
    int at = -1;
    for (int i = 0; i < n && row >= 0; i++)
        if (rows[i] == row) at = i;
    if (at < 0) at = g_card_at < 0 ? 0 : g_card_at < n ? g_card_at : n - 1;
    g_focus = rows[at];
    kit::grid_take_cursor(true);
    rt_log("catalog: back to the card of %s", cat_row(g_focus)->id);
}

// ---- a removed mod whose card goes too (it isn't in the library)
static struct { char id[CAT_ID], name[CAT_NAME]; } g_leaves;
void catalog_window_leaves(const char *id, const char *name) {
    snprintf(g_leaves.id, sizeof g_leaves.id, "%s", id);
    snprintf(g_leaves.name, sizeof g_leaves.name, "%s", name);
}
static void watch_leaving(void) {
    if (!g_leaves.id[0]) return;
    const int row = cat_find(g_leaves.id);
    CatJob j;
    if (row < 0) {
        char t[sizeof g_note];
        snprintf(t, sizeof t, menu_text(UI_CAT_P_REMOVED_HAND), g_leaves.name);
        note(t, 8.0, true);
        rt_log("catalog: %s is gone, and its card", g_leaves.id);
    } else if (cat_row_job(row, &j) != CAT_JOB_FAILED) return;   // its page says what went wrong
    g_leaves.id[0] = 0;
}

// ---- what a card says about the library

// Where the player looks: the bar of the page that is open, else over the cards.
static void say(const char *t) { catalog_page_shown() ? catalog_page_note(t) : note(t); }
static void busy_note(const char *name) {
    char t[CAT_NAME + CAT_LABEL + 200];
    if (name[0]) snprintf(t, sizeof t, menu_text(UI_CAT_GRID_BUSY), name);
    else snprintf(t, sizeof t, "%s", menu_text(UI_CAT_GRID_BUSY_READING));
    say(t);
}

// "Installing... 42%", "Updating...", "Removing..." for a job that runs; false for any other state.
static bool job_words(const CatJob &j, char *out, size_t cap) {
    const int pct = j.progress >= 0 ? (int)(j.progress * 100 + 0.5f) : -1;
    if (j.state == CAT_JOB_INSTALLING && pct >= 0) snprintf(out, cap, menu_text(UI_CAT_P_INSTALLING), pct);
    else if (j.state == CAT_JOB_INSTALLING) snprintf(out, cap, "%s", menu_text(UI_CAT_P_INSTALLING_WAIT));
    else if (j.state == CAT_JOB_UPDATING && pct >= 0) snprintf(out, cap, menu_text(UI_CAT_P_UPDATING), pct);
    else if (j.state == CAT_JOB_UPDATING) snprintf(out, cap, "%s", menu_text(UI_CAT_GRID_UPDATING));
    else if (j.state == CAT_JOB_REMOVING) snprintf(out, cap, "%s", menu_text(UI_CAT_GRID_REMOVING));
    else return false;
    return true;
}

// "Get it from Nexus Mods" for a mod the library can't fetch.
static void get_from(const CatRow *r, char *out, size_t cap) {
    char site[CAT_LINK];
    cat_row_site(r, site, sizeof site);
    if (site[0]) snprintf(out, cap, menu_text(UI_CAT_GRID_GET_FROM), site);
    else snprintf(out, cap, "%s", menu_text(UI_CAT_GRID_GET_ELSEWHERE));
}

// Why this game can't take an Available mod (CatRow.unmet), as its page says it.
static void unmet_words(const CatRow *r, char *out, size_t cap) {
    const bool newer = !strcmp(r->unmet, "install") || !strcmp(r->unmet, "needs");
    snprintf(out, cap, menu_text(newer ? UI_CAT_LIBRARY_NEWER : UI_CAT_LIBRARY_UNMET), r->unmet);
}

static void card_state(const CatRow *r, kit::CardState *s) {
    const int row = (int)(r - cat_row(0));
    if (row < 0 || row >= cat_count()) return;
    s->away = row < CAT_MODS_MAX && g_away[row];
    CatJob j;
    cat_row_job(row, &j);
    if (job_words(j, s->tag_text, sizeof s->tag_text)) {
        s->tag = kit::CARD_TAG_JOB, s->progress = j.progress;
        return;
    }
    if (cat_queue_waits(r->id)) {
        snprintf(s->tag_text, sizeof s->tag_text, "%s", menu_text(UI_CAT_QUEUE_WAITING));
        s->tag = kit::CARD_TAG_JOB, s->progress = -1;
        return;
    }
    if (j.state == CAT_JOB_FAILED) {
        snprintf(s->line, sizeof s->line, menu_text(UI_CAT_LIBRARY_FAILED), j.why);
        s->line_col = kit::kCaution;
    } else if (j.state == CAT_JOB_LEFT) {   // the player's own answer, no fault
        snprintf(s->line, sizeof s->line, "%s", j.why);
        s->line_col = kit::kDim;
    }
    if (!(r->flags & CAT_F_AVAILABLE)) return;
    if (r->flags & CAT_F_MANUAL) get_from(r, s->tag_text, sizeof s->tag_text);
    else if (r->unmet[0]) {
        s->tag = kit::CARD_TAG_WAIT, s->line_col = kit::kHealthNote;
        unmet_words(r, s->line, sizeof s->line);
    }
}

// What the queue has to say of an install that ended other than asked (its card may be out of sight by then).
static void watch_installs(void) {
    watch_leaving();
    char t[sizeof g_note];
    int plain;
    if (!cat_queue_note(t, sizeof t, &plain)) return;
    note(t, kit::read_secs(t, 8.0), plain != 0);
    if (g_shown && g_tab == TAB_CATALOG && catalog_page_shown()) catalog_page_note(t, plain != 0);   // in the page's bar: there is no list to say it over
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
    CatSavesAsk saves;     // what the change says about the player's saves
    char part[CAT_ID];     // one part of row alone ("" the whole row), by its key
    char mod[CAT_ID];      // a mod of the Load order tab, by its id, to turn off ("" none)
} g_ask;

// ---- a mod from another site: where to get it, with its address and Open page

static struct {
    bool want, failed;
    int copied;   // Copy link was pressed: 1 it is on the clipboard, -1 it could not be put there
    char id[CAT_ID];
    char name[CAT_NAME], url[CAT_LINK], from[CAT_LINK + 64];
} g_get;

static void ask_get(const CatRow *r) {
    g_get.want = true, g_get.failed = false, g_get.copied = 0;
    snprintf(g_get.id, sizeof g_get.id, "%s", r->id);
    snprintf(g_get.name, sizeof g_get.name, "%s", r->name);
    snprintf(g_get.url, sizeof g_get.url, "%s", strncmp(r->homepage, "https://", 8) ? "" : r->homepage);
    get_from(r, g_get.from, sizeof g_get.from);
    rt_log("catalog: where to get %s", r->id);
}

// A switch that was refused: which mod, and why when the library knows (why: modlib_refusal). in_order: it was Load order's,
// so the window says it there, also with a mod's page open on the Catalog tab. unknown: the words when the library doesn't know.
static void refused_note(const char *name, int why, const char *left_off = "", bool in_order = false, UiTextId unknown = UI_CAT_REFUSED_WHY) {
    char reason[300], t[sizeof g_note];
    if (why == MODLIB_WHY_NONE) snprintf(reason, sizeof reason, "%s", menu_text(unknown));
    else cat_why_text(why, CAT_JOB_NONE, "", reason, sizeof reason);
    snprintf(t, sizeof t, menu_text(UI_CAT_REFUSED), name, reason);
    rt_log("catalog: %s: refused, reason %d%s%s", name, why, left_off[0] ? "; still off: " : "", left_off);
    char off[sizeof g_note + CAT_NAME * 2];
    if (left_off[0]) {   // the part that did not go back, first: the player has to do something about it
        snprintf(off, sizeof off, menu_text(UI_CAT_LEFT_OFF), left_off);
        snprintf(off + strlen(off), sizeof off - strlen(off), " %s", t);
    }
    const char *all = left_off[0] ? off : t;
    if (catalog_page_shown() && !in_order) catalog_page_note(all);   // in the page's bar
    else note(all);
}

// An entry with only parts the catalog no longer offers has none to turn on: the reason of the first of them.
static UiTextId refused_why(int row) {
    const CatWithdrawn *first = nullptr;
    for (int s = 0; (cat_row(row)->flags & CAT_F_PARTS) && s < cat_setting_count(); s++) {
        if (cat_setting(s)->row != row) continue;
        const CatWithdrawn *gone = cat_withdrawn(cat_row(row)->id, cat_setting(s)->key);
        if (!gone) return UI_CAT_REFUSED_WHY;
        if (!first) first = gone;
    }
    return first ? first->why : UI_CAT_REFUSED_WHY;
}

// Turns row on or off with what the plan lists: what it needs first and what it clashes with last, or what needs it first when
// turning off. The first one refused ends it. Turning on, all of it is then put back: nothing is left on that can't run, and
// nothing goes off for a mod that stays off. When there is no room for one more mod, what it clashes with goes off first, which
// may make some; only then, and refused again, those mods come back at the end of the load order. One that can't come back is
// named.
static void apply(int row, int on, const CatPlan &plan) {
    hold_list();
    cat_row_seen(row);   // the player knows it now
    g_note[0] = 0;       // what an earlier switch was refused for is over
    if (catalog_page_shown()) catalog_page_note("");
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
        refused_note(name, why, left >= 0 ? cat_row(left)->name : "", false, refused_why(refused));
    }
}

// What turning row on or off changes besides it, and what it says about saves; true when the player is asked first.
static bool plan_change(int row, int on, CatPlan *plan, CatSavesAsk *saves) {
    const bool listed = cat_plan_toggle(row, on, plan) != 0;
    static int go_on[CAT_MODS_MAX + 1], go_off[CAT_MODS_MAX + 1];
    int non = 0, noff = 0;
    (on ? go_on : go_off)[on ? non++ : noff++] = row;
    for (int i = 0; i < plan->turn_on_count; i++) go_on[non++] = plan->turn_on[i];
    for (int i = 0; i < plan->turn_off_count; i++) go_off[noff++] = plan->turn_off[i];
    return cat_saves_ask(go_on, non, go_off, noff, saves) || listed;
}

// Opens the confirm about row. part, mod: g_ask's.
static void ask_open(int row, int on, const CatPlan *plan, const CatSavesAsk &saves, const char *part, const char *mod) {
    g_ask.want = true, g_ask.row = row, g_ask.on = on, g_ask.saves = saves, g_ask.gen = cat_generation();
    if (plan) g_ask.plan = *plan;
    else memset(&g_ask.plan, 0, sizeof g_ask.plan);
    snprintf(g_ask.id, sizeof g_ask.id, "%s", cat_row(row)->id);
    snprintf(g_ask.part, sizeof g_ask.part, "%s", part);
    snprintf(g_ask.mod, sizeof g_ask.mod, "%s", mod);
}

// The rows were built anew under the box (an install landed): the same question about the same mod, with its new numbers.
// False when the mod is gone.
static bool ask_follow(void) {
    if (g_ask.gen == cat_generation()) return true;
    g_ask.gen = cat_generation(), g_ask.row = cat_find(g_ask.id);
    if (g_ask.row < 0) return false;
    if (!g_ask.part[0] && !g_ask.mod[0]) return (void)plan_change(g_ask.row, g_ask.on, &g_ask.plan, &g_ask.saves), true;
    char id[CAT_ID];   // one part, or a mod of Load order
    if (g_ask.on || (g_ask.part[0] && !cat_part_id(g_ask.row, g_ask.part, id, sizeof id))) return true;
    g_ask.saves.saves = cat_saves_of_mod(g_ask.part[0] ? id : g_ask.mod), g_ask.saves.mods = g_ask.saves.saves > 0;
    return true;
}

// X on an Available card (in the library, not installed): installs it with what it needs (ui/catalog_queue.h), says why this game can't take it, or where to get it.
static void request_install(int row) {
    const CatRow *r = cat_row(row);
    if (r->flags & CAT_F_MANUAL) return ask_get(r);
    char t[CAT_NAME + 96];
    if (r->unmet[0]) {
        unmet_words(r, t, sizeof t);
        return say(t);
    }
    hold_list();
    cat_row_seen(row);
    catalog_queue_ask(row);
}

// X on a card or a row of the launch pad, or the switch of a page: straight away when nothing else changes and no save has a say in it
// (mod_catalog_saves.h), else through the confirm.
static void request_toggle(int row) {
    const CatRow *r = cat_row(row);
    if (!r) return;
    if (r->flags & CAT_F_AVAILABLE) return request_install(row);
    CatJob job;
    cat_row_job(row, &job);
    if (job.state != CAT_JOB_NONE && job.state != CAT_JOB_FAILED && job.state != CAT_JOB_LEFT) return busy_note(r->name);   // its files are being replaced
    CatPlan plan;
    CatSavesAsk saves;
    const int on = !r->on;
    if (!plan_change(row, on, &plan, &saves)) return apply(row, on, plan);
    if (on && plan.blocked[0] && catalog_queue_ask(row)) return;   // the library has what it lacks
    ask_open(row, on, &plan, saves, "", "");
    rt_log("catalog: confirm for %s %s (%d on, %d off%s, %d sentences, %d saves)", r->id, on ? "on" : "off", plan.turn_on_count,
           plan.turn_off_count, plan.blocked[0] ? ", blocked" : "", saves.says_count, saves.saves);
}

static void set_part(int row, const char *part, int on) {
    int s = 0;
    while (s < cat_setting_count() && (cat_setting(s)->row != row || strcmp(cat_setting(s)->key, part))) s++;
    if (s == cat_setting_count()) return;
    rt_log("catalog: %s part %s %s", cat_row(row)->id, part, on ? "on" : "off");
    (void)modlib_refusal();
    if (cat_set_on_part(s, on) != 0) refused_note(cat_setting(s)->label, modlib_refusal());
}

void catalog_window_set_part(int row, const char *part, int on) {
    hold_list();
    char id[CAT_ID];
    CatSavesAsk saves;
    cat_saves_ask(&row, on ? 1 : 0, NULL, 0, &saves);   // the first part that turns on: the row's sentence
    if (!on && cat_part_id(row, part, id, sizeof id)) saves.saves = cat_saves_of_mod(id), saves.mods = saves.saves > 0;
    if (!saves.says_count && !saves.saves) return set_part(row, part, on);
    ask_open(row, on, NULL, saves, part, "");
    rt_log("catalog: confirm for a part of %s (%d saves)", cat_row(row)->id, saves.saves);
}

// Turns a mod off for Load order; a refusal is said there, with the name it has there (a part's own).
static void order_off(const char *id) {
    char name[CAT_NAME + CAT_LABEL + 2];
    if (!cat_mod_name(id, name, sizeof name)) return;   // gone meanwhile
    (void)modlib_refusal();
    if (!modlib_set_enabled(id, 0)) refused_note(name, modlib_refusal(), "", true);
}

// Load order's Turn off: straight away, or asked first when saves need the mod. False: a mod the catalog doesn't list.
static bool load_order_off(const char *id) {
    const int row = cat_saves_mod_row(id, NULL);
    if (row < 0) return false;
    CatSavesAsk saves = {};
    saves.saves = cat_saves_of_mod(id), saves.mods = saves.saves > 0;
    if (!saves.saves) return order_off(id), true;
    ask_open(row, 0, NULL, saves, "", id);
    rt_log("catalog: confirm for %s off from Load order (%d saves)", id, saves.saves);
    return true;
}

// What the confirm's yes does.
static void apply_ask(void) {
    if (g_ask.part[0]) set_part(g_ask.row, g_ask.part, g_ask.on);
    else if (g_ask.mod[0]) order_off(g_ask.mod);
    else apply(g_ask.row, g_ask.on, g_ask.plan);
}

// What the confirm asks about: the row, or the part of it.
static void ask_name(const CatRow *r, char *out, size_t cap) {
    if (g_ask.mod[0] && cat_mod_name(g_ask.mod, out, cap)) return;
    snprintf(out, cap, "%s", r->name);
    for (int i = 0; g_ask.part[0] && i < cat_setting_count(); i++) {
        const CatSetting *s = cat_setting(i);
        if (s->row == g_ask.row && !strcmp(s->key, g_ask.part)) snprintf(out, cap, "%s", s->label);
    }
}

// Opens a row's page: a fresh trail. back: BACK_*, where B goes from it. in_order: from the cards themselves, whose order the page can
// step through. key: a setting of its, to open on.
static void open_page(int row, int back = BACK_GRID, bool in_order = false, const char *key = NULL) {
    g_page_back = back;
    g_page_in_order = in_order;
    g_page_depth = 0;
    hold_list();   // the cards keep their order under the page
    catalog_page_open(row, key);
    page_was(row);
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
        char t[CAT_NAME + CAT_LABEL + 256], name[CAT_NAME + CAT_LABEL + 2];
        ask_name(r, name, sizeof name);
        snprintf(t, sizeof t, menu_text(p.blocked[0] ? UI_CAT_BLOCKED : g_ask.on ? UI_CAT_CONFIRM_ON : UI_CAT_CONFIRM_OFF), name);
        kit::centered(t, look::kText);
        kit::rule(scale);
        if (p.blocked[0]) {
            kit::centered(p.blocked, kit::kHealthBlocked);
        } else {
            if (p.turn_on_count) {
                kit::centered(menu_text(UI_CAT_ALSO_ON), look::kLabel);
                kit::names_line(p.turn_on, p.turn_on_part, p.turn_on_count);
                ImGui::Spacing();
            }
            if (p.turn_off_count) {
                kit::centered(menu_text(UI_CAT_ALSO_OFF), look::kLabel);
                kit::names_line(p.turn_off, NULL, p.turn_off_count);
                ImGui::Spacing();
            }
            catsaves::ask_body(g_ask.saves, g_ask.row, scale);
            if (r->applies >= CAT_APPLIES_LOAD)
                kit::centered(menu_text(r->applies == CAT_APPLIES_RESTART ? UI_CAT_NEXT_START : UI_CAT_NEXT_LOAD), kit::kDim);
        }
        ImGui::Dummy(ImVec2(0, px(14, scale)));
        if (p.blocked[0]) {
            done = kit::choice(menu_text(UI_CAT_OK), scale, true, 300);
        } else {
            // with saves at stake the cursor starts on the answer that changes nothing
            yes = kit::choice(menu_text(UI_CAT_YES), scale, !g_ask.saves.saves, 300);
            ImGui::Dummy(ImVec2(0, px(4, scale)));
            done = kit::choice(menu_text(UI_CAT_NO), scale, g_ask.saves.saves > 0, 300);
            catsaves::wary_cursor(g_ask.saves);
        }
    }
    done |= kit::cancelled();
    if (yes) apply_ask();
    if (yes || done) {
        rt_log("catalog: confirm %s", yes ? "accepted" : "cancelled");
        ImGui::CloseCurrentPopup();
    }
    kit::box_end();
}

// The box of a mod from another site: its name, where it comes from, the address (it stays in sight: a browser may not open
// here), what to do with the download, Open page, Copy link and Cancel.
static void get_draw(float scale) {
    const int row = g_get.id[0] ? cat_find(g_get.id) : -1;
    if (g_get.want) {
        ImGui::OpenPopup("##cat_get");
        g_get.want = false;
    }
    if (!kit::box_begin("##cat_get", 820, scale)) return;
    kit::centered(g_get.name, look::kText);
    kit::rule(scale);
    kit::centered(g_get.from, look::kLabel);
    kit::centered(menu_text(UI_CAT_GRID_OTHER_SITE), look::kText);
    if (g_get.url[0]) kit::centered(g_get.url, kit::kDim);
    if (g_get.failed) kit::centered(menu_text(UI_CAT_GRID_OPEN_FAILED), kit::kHealthNote);
    if (g_get.copied) kit::centered(menu_text(g_get.copied > 0 ? UI_CAT_GET_COPIED : UI_CAT_GET_COPY_FAILED), g_get.copied > 0 ? kit::kHealthOk : kit::kHealthNote);
    ImGui::Dummy(ImVec2(0, px(6, scale)));
    const CatOwn *own = row >= 0 ? catalog_queue_own(row) : NULL;
    const bool found = own && own->found && !own->unmet, newer = found && own->newer == own->found;
    if (found) kit::centered(menu_text(newer ? UI_CAT_FILE_NEWER : UI_CAT_FILE_FOUND), kit::kHealthOk);
    else kit::centered(menu_text(UI_CAT_GET_THEN), look::kText);
    ImGui::Dummy(ImVec2(0, px(14, scale)));
    if (found) {
        if (kit::choice(menu_text(newer ? UI_MODS_UPDATE : UI_MODS_INSTALL), scale, true, 300)) {
            ImGui::CloseCurrentPopup();
            kit::box_end();
            return catalog_queue_files(row);
        }
        ImGui::Dummy(ImVec2(0, px(4, scale)));
    }
    bool done;
    if (g_get.url[0]) {
        if (kit::choice(menu_text(UI_CAT_GRID_OPEN_PAGE), scale, !found, 300)) {
            g_get.failed = !plat_open_url(g_get.url), g_get.copied = 0;
            rt_log("catalog: open page%s", g_get.failed ? ": no browser" : "");
            if (!g_get.failed) ImGui::CloseCurrentPopup();
        }
        ImGui::Dummy(ImVec2(0, px(4, scale)));
        if (kit::choice(menu_text(UI_CAT_GET_COPY), scale, false, 300)) {   // the box stays: it says so
            g_get.copied = plat_clipboard_set(g_get.url) ? 1 : -1, g_get.failed = false;
            rt_log("catalog: link copied%s", g_get.copied > 0 ? "" : ": no clipboard");
        }
        ImGui::Dummy(ImVec2(0, px(4, scale)));
        done = kit::choice(menu_text(UI_CAT_NO), scale, false, 300);
    } else {
        done = kit::choice(menu_text(UI_CAT_OK), scale, true, 300);
    }
    if (done || kit::cancelled()) ImGui::CloseCurrentPopup();
    kit::box_end();
}

// ---- the controls over the grid

// No chip for who made a mod: the Source pick list says where it came from.
static const struct { unsigned chip; UiTextId name; } kChips[] = {
    {0, UI_CAT_CHIP_ALL}, {CAT_CHIP_ON, UI_CAT_CHIP_ON}, {CAT_CHIP_OFF, UI_CAT_CHIP_OFF}, {CAT_CHIP_AVAILABLE, UI_CAT_CHIP_AVAILABLE},
    {CAT_CHIP_UPDATE, UI_CAT_GRID_CHIP_UPDATES},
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

// The Updates filter shows rows with what's new, not cards (ui/catalog_updates.h).
static bool updates_list(void) { return (g_filter.chips & CAT_CHIP_UPDATE) != 0; }

static void chips_row(float scale) {
    const float gap = px(8, scale), right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    for (size_t i = 0; i < sizeof kChips / sizeof *kChips; i++) {
        const char *name = menu_text(kChips[i].name);
        const int count = kChips[i].chip ? cat_chip_count(kChips[i].chip) : cat_count();
        if (i) {
            ImGui::SameLine(0, gap);
            if (ImGui::GetCursorScreenPos().x + chip_width(name, count, scale) > right) ImGui::NewLine();
        }
        const bool on = kChips[i].chip ? (g_filter.chips & kChips[i].chip) != 0 : g_filter.chips == 0;
        char label[96];
        snprintf(label, sizeof label, "%s##chip%u", name, kChips[i].chip);
        if (kit::chip(label, count, on, scale)) {
            const unsigned was = g_filter.chips;
            g_filter.chips = kChips[i].chip ? was ^ kChips[i].chip : 0;
            const unsigned one_of = CAT_CHIP_ON | CAT_CHIP_OFF | CAT_CHIP_AVAILABLE;   // no mod is two of these: the one picked last
            if (g_filter.chips & kChips[i].chip & one_of) g_filter.chips &= ~one_of | kChips[i].chip;
            if (updates_list()) g_filter = CatFilter{CAT_CHIP_UPDATE, -1, "", "", 0};   // a list of its own: nothing narrows it
            if (was & CAT_CHIP_UPDATE && kChips[i].chip != CAT_CHIP_UPDATE) g_filter.chips = kChips[i].chip;   // from it to another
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
    const int all = cat_count();
    int n, sel;
    {   // Category: Any, then all of them in the catalog's order with Other last; one that holds no row is greyed, not
        // hidden. A row counts under every category it lists (CatRow.cats), so the counts can add up to more than Any.
        static int cats[CAT_CATEGORY_COUNT + 1];
        items[0] = {menu_text(UI_CAT_ANY), all}, cats[0] = -1, n = 1, sel = 0;
        for (int step = 1; step <= CAT_CATEGORY_COUNT; step++) {
            const int k = step % CAT_CATEGORY_COUNT;   // 1 ... COUNT-1, then 0 (Other)
            int c = 0;
            for (int i = 0; i < cat_count(); i++) c += cat_row_in(cat_row(i), k);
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
            bool seen = !a[0];
            for (int k = 0; k < na && !seen; k++) seen = cat_same_author(names[k], a);
            if (!seen) names[na++] = a;
        }
        qsort(names, (size_t)na, sizeof *names, authors_cmp);
        items[0] = {menu_text(UI_CAT_ANYONE), all}, n = 1, sel = 0;
        for (int k = 0; k < na; k++) {
            int c = 0;
            for (int i = 0; i < cat_count(); i++) c += cat_same_author(cat_row(i)->author, names[k]);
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
            for (int i = 0; i < cat_count(); i++) c += cat_row_source(cat_row(i)) == src;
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
    profiles_tab_text_poll();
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
// "label  value" with its mod's name; A or a click opens that mod's page on it.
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
            rt_log("catalog: setting hit %s.%s", r->id, s->key);
            open_page(s->row, BACK_GRID, false, s->key);
        }
        ImGui::PopStyleColor();
        ctl_focus("##hit", UI_CAT_HINT_OPEN);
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

// The Retry button of the library's line; while the list is read it does nothing (cat_library_retry).
static void retry_button(float width, float scale) {
    char label[96];
    snprintf(label, sizeof label, "%s##library_retry", menu_text(UI_CAT_GRID_RETRY));
    if (kit::slant_button(label, ImVec2(width, 0), scale)) {
        cat_library_retry();
        rt_log("catalog: library read again");
    }
    ctl_focus(label, UI_CAT_GRID_RETRY);
}

// X on a row of the Updates list, and Update on it.
static void request_update(int row) {
    const CatRow *r = cat_row(row);
    if (!r) return;
    if (r->flags & CAT_F_UPDATE_PAGE && !(r->flags & CAT_F_UPDATE)) return ask_get(r);
    hold_list();   // the row stays, and says it is done
    catalog_queue_update(row);
}

static void updates_body(const int *rows, int n, float foot, float scale) {
    const CatalogUpdates u = catalog_updates_draw(rows, n, &g_focus, ImGui::GetContentRegionAvail().y - foot, scale, job_words);
    g_cursor_card = u.ev.cursor;
    if (u.on_all) g_ctl_word = UI_CAT_QUEUE_UPD_ALL;
    remember_focus();
    if (u.all) {
        char left[sizeof g_note];
        hold_list();
        catalog_updates_all(left, sizeof left);
        if (left[0]) note(left);
    }
    if (u.ev.type == kit::GRID_TOGGLE) request_update(u.ev.row);
    else if (u.ev.type == kit::GRID_OPEN) open_page(u.ev.row, BACK_GRID, true);
}

static void catalog_tab(float scale, bool pad, float foot) {
    const bool on_retry = g_ctl_word == UI_CAT_GRID_RETRY;   // the cursor was there at the last frame
    g_ctl_word = 0;
    g_cursor_card = -1;
    g_loading = g_open_id[0] || !cat_generation();
    if (g_open_id[0]) {   // its page comes in the cards' place
        g_no_match = false;
        ImGui::Dummy(ImVec2(0, px(30, scale)));
        kit::centered(menu_text(UI_MODS_LOADING), kit::kDim);
        return;
    }
    follow_focus();
    chips_row(scale);
    ImGui::Dummy(ImVec2(0, px(2, scale)));
    const bool updates = updates_list();
    if (!updates) {
        filter_pickers(scale);
        ImGui::SameLine(0, px(16, scale));
    }
    static int rows[CAT_MODS_MAX];
    int passing;
    const int n = list_rows(rows, &passing);
    back_to_cards(rows, n);
    if (!updates) {   // the search box, then "n of all" at the right
        char shown[48];
        snprintf(shown, sizeof shown, menu_text(UI_CAT_SHOWN), passing, cat_count());
        const float sw = ImGui::CalcTextSize(shown).x, w = ImGui::GetContentRegionAvail().x - sw - px(16, scale);
        search_box(fmaxf(w, px(200, scale)), scale, pad);
        ImGui::SameLine(0, px(16, scale));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kit::kDim), "%s", shown);
    }
    if (g_note[0] && ImGui::GetTime() < g_note_until) amber_line(g_note, g_note_plain);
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
    // The library out of reach: said over the cards with Retry before it, on the line until a read answers. With no card
    // to show for it (Available, Updates) it takes the place of "No mods match" below. A list too new for this build gets
    // the line without Retry.
    const int lib = cat_library_state();
    const bool had_offline = g_offline;
    if (lib != CAT_LIBRARY_READING) g_offline = lib == CAT_LIBRARY_OFFLINE;
    const bool wants_library = (g_filter.chips & (CAT_CHIP_AVAILABLE | CAT_CHIP_UPDATE)) != 0;
    const bool said_below = !n && wants_library && lib != CAT_LIBRARY_OK;
    const char *lib_line = menu_text(lib == CAT_LIBRARY_READING ? UI_CAT_GRID_READING : lib == CAT_LIBRARY_TOO_NEW ? UI_CAT_GRID_TOO_NEW : UI_CAT_GRID_OFFLINE);
    const bool amiss = g_offline || lib == CAT_LIBRARY_TOO_NEW;
    if (amiss && !said_below) {
        if (g_offline) {
            retry_button(0, scale);
            ImGui::SameLine(0, px(14, scale));
            ImGui::AlignTextToFramePadding();
        }
        amber_line(lib_line);
    }
    if (had_offline && !g_offline && on_retry) kit::grid_take_cursor();   // reached: the button is gone
    static bool on_notes;   // the cursor was on the mods folder's line
    const bool was_on_notes = on_notes;
    if (!catalog_folder_line(scale, &on_notes) && was_on_notes) kit::grid_take_cursor();
    if (on_notes) g_ctl_word = UI_CAT_HINT_OPEN;
    if (nh) {
        settings_hits(scale, hits, nh);
        char head[64];
        snprintf(head, sizeof head, menu_text(UI_CAT_MODS_HITS), n);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float w = ImGui::GetContentRegionAvail().x;
        ImGui::Dummy(ImVec2(w, look::group_head(dl, ImGui::GetCursorScreenPos(), w, head, scale)));
    }
    if (updates && !said_below) {
        g_no_match = false;
        return updates_body(rows, n, foot, scale);
    }
    static int to_clear;   // frames left for Clear to take a pad's cursor, when the card that had it is gone
    if (n) to_clear = 0;
    else if (!g_no_match) to_clear = 8;
    g_no_match = !n && cat_generation();   // before the first set of mods is read there is nothing to match yet
    if (!n && !g_no_match) {
        ImGui::Dummy(ImVec2(0, px(30, scale)));
        kit::centered(menu_text(UI_MODS_LOADING), kit::kDim);
        return;
    }
    if (!n) {
        ImGui::Dummy(ImVec2(0, px(30, scale)));
        kit::centered(said_below ? lib_line : menu_text(UI_CAT_NO_MATCH), said_below && amiss ? kit::kHealthNote : kit::kDim);
        ImGui::Dummy(ImVec2(0, px(10, scale)));
        if (said_below && g_offline) {
            ImGui::SetCursorPosX(roundf((ImGui::GetWindowWidth() - px(220, scale)) * 0.5f));
            retry_button(px(220, scale), scale);
        }
        ImGui::SetCursorPosX(roundf((ImGui::GetWindowWidth() - px(220, scale)) * 0.5f));
        if (to_clear && pad && !g_ctl_word && !ImGui::GetIO().WantTextInput && !ImGui::IsPopupOpen((const char *)NULL, ImGuiPopupFlags_AnyPopupId))
            to_clear--, ImGui::SetKeyboardFocusHere();
        if (kit::slant_button(menu_text(UI_CAT_CLEAR), ImVec2(px(220, scale), 0), scale)) g_filter = CatFilter{0, -1, "", "", 0};
        if (ImGui::IsItemFocused()) to_clear = 0;
        return;
    }
    const kit::GridEvent ev = kit::grid("##catalog_grid", rows, n, &g_focus, px(330, scale), ImGui::GetContentRegionAvail().y - foot, scale);
    g_cursor_card = ev.cursor;
    remember_focus();
    remember_place(rows, n);
    if (ev.type == kit::GRID_TOGGLE) request_toggle(ev.row);
    else if (ev.type == kit::GRID_OPEN) open_page(ev.row, BACK_GRID, true);
}

// ---- the mod page (catalog_page.h), in place of the Catalog tab's body: LB / RB (Q / E) step through the grid's order

// Whether the page shown has mods beside it: it was opened from the cards, and no link has led on from it.
static bool page_steps(void) {
    const CatRow *r = cat_row(catalog_page_row());
    return g_page_in_order && !g_page_depth && r && !strcmp(r->id, g_page_last);
}

// The mod dir (-1, 1) of the page's in the grid's order, round its ends.
static int page_beside(const int *rows, int n, int dir) {
    int k = dir > 0 ? -1 : 0, here = -1;
    for (int i = 0; i < n; i++) {
        if (rows[i] == g_focus) k = i;
        if (rows[i] == catalog_page_row()) here = i;
    }
    if (here >= 0) k = here;   // a link led to a mod the filter leaves out: on from the last one in the list
    return rows[(k + dir + n) % n];
}

static void page_step(int row) {
    g_focus = row;
    catalog_page_open(row);   // in place of this page: B still goes where this one would
    page_was(row);
}

// In place of the tabs: the mods LB and RB lead to, and the page's own between them with its place in the list.
static void page_strip(float scale, bool pad, bool popup) {
    static int rows[CAT_MODS_MAX];
    if (!g_held.on) hold_list();   // a page takes NEW off its card and mods change under it: its neighbors stay the same
    follow_focus();
    const int n = list_rows(rows, NULL);
    const bool typing = ImGui::GetIO().WantTextInput;
    const int dir = popup || typing || !n || catalog_page_holds_keys() ? 0
                  : ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) || ImGui::IsKeyPressed(ImGuiKey_Q, false) ? -1
                  : ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) || ImGui::IsKeyPressed(ImGuiKey_E, false) ? 1 : 0;
    if (dir) page_step(page_beside(rows, n, dir));
    remember_focus();
    const int shown = catalog_page_row();
    int at = -1;
    for (int i = 0; i < n; i++)
        if (rows[i] == shown) at = i;
    if (at >= 0) g_card_at = at;
    const CatRow *r = cat_row(shown);
    if (!n || (n == 1 && at == 0)) return;   // the only card: nothing to step to
    const int before = page_beside(rows, n, -1), after = page_beside(rows, n, 1);
    char place[48] = "";   // none on a mod the filter leaves out
    if (at >= 0) snprintf(place, sizeof place, menu_text(UI_CAT_STRIP_PLACE), at + 1, n);
    const int hit = kit::neighbors(cat_row(before)->name, r ? r->name : "", cat_row(after)->name, place, scale, pad);
    if (hit && !popup && !catalog_page_holds_keys()) page_step(hit < 0 ? before : after);
}

static void page_tab(float scale, bool pad, float foot) {
    catalog_page_draw(scale, pad, ImGui::GetContentRegionAvail().y - foot, request_toggle, cover_of);
    // a link on the page (Needs, a clash) opened another mod's page: B comes back here
    const int now = catalog_page_row();
    if (now >= 0 && g_page_last[0] && strcmp(cat_row(now)->id, g_page_last)) {
        if (g_page_depth == (int)(sizeof g_page_stack / sizeof *g_page_stack)) {   // full: the oldest goes
            memmove(g_page_stack, g_page_stack + 1, sizeof g_page_stack - sizeof *g_page_stack);
            g_page_depth--;
        }
        snprintf(g_page_stack[g_page_depth++], sizeof *g_page_stack, "%s", g_page_last);
        rt_log("catalog: page %s opened from page %s", cat_row(now)->id, g_page_last);
    }
    page_was(now);
    if (now >= 0) g_from_page = true, snprintf(g_page_card, sizeof g_page_card, "%s", cat_row(now)->id);
}

// ---- Load order: the Mod priority section, with a health dot before each row

static void health_cell(const char *id) {
    const int i = cat_find(id);
    const CatRow *r = i >= 0 ? cat_row(i) : NULL;
    const float d = ImGui::GetFrameHeight();
    const ImVec2 a = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(d, d));
    if (!r) return;   // a mod the catalog doesn't list (a folder it can't read): no dot
    const ImU32 c = kit::health_dot(*r);
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(a.x + d * 0.5f, a.y + d * 0.5f), d * 0.2f, c, 16);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", r->health_why[0] ? r->health_why : r->making ? r->fyi : menu_text(r->unsure ? UI_CAT_QUEUE_CHECKING : UI_CAT_HEALTH_OK));
}

static void load_order_tab(float scale, float foot) {
    if (g_note[0] && ImGui::GetTime() < g_note_until) amber_line(g_note, g_note_plain);
    ImGui::BeginChild("##load_order", ImVec2(0, ImGui::GetContentRegionAvail().y - foot), ImGuiChildFlags_NavFlattened);
    if (!mods_load_order(scale, health_cell, load_order_off)) {
        ImGui::Dummy(ImVec2(0, px(40, scale)));
        kit::centered(menu_text(UI_CAT_LOAD_ORDER_NONE), kit::kDim);
    }
    ImGui::EndChild();
}

// ---- the window

static void window_closed(void) {
    mods_load_order_let_go();
    g_shown = false;
    g_open_id[0] = 0;
}

void catalog_window_show(bool attention, CatalogFrom from) {
    g_shown = true;
    g_tab = TAB_CATALOG;
    cat_source_install();   // --mod-catalog and What's new come here without a look at F1 > Mods or F1 > Game
    cat_showing();
    g_from = from;
    g_open_id[0] = 0;
    g_focus = -1;
    g_filter = CatFilter{attention ? (unsigned)CAT_CHIP_ATTENTION : 0u, -1, "", "", 0};   // no filter left from the last time
    g_held.on = false;
    g_note[0] = 0;
    g_from_page = false, g_card_at = 0;
    g_page_back = BACK_GRID, g_page_in_order = false, g_page_depth = 0, g_page_last[0] = 0;
    kit::set_cover_source(cover_of);
    kit::set_state_source(card_state);
    collections_tab_opened();
    profiles_tab_opened();
    rt_log("catalog: window opened from %s%s", from == CATALOG_FROM_NEWS ? "What's New" : from == CATALOG_FROM_GAME ? "F1 > Game" : "F1 > Mods",
           attention ? " (needs attention)" : "");
}

void catalog_window_show_collections(void) {
    catalog_window_show();
    g_tab = TAB_COLLECTIONS;
    rt_log("catalog: on Collections");
}

bool catalog_window_shown(void) { return g_shown; }

// The page What's New asked for, once the list has the mod: at the start of a run the mods folder is read a moment later, and the
// library's list, for a mod that isn't installed, when the network has answered. A mod in neither leaves the player at the cards.
static void open_waiting(void) {
    if (!g_open_id[0]) return;
    const int row = g_tab == TAB_CATALOG ? cat_find(g_open_id) : -1;   // the player went on to another tab: no page behind it
    if (!cat_generation() || cat_library_state() == CAT_LIBRARY_READING) g_open_left = 2;   // the rows follow the library's list
    if (row >= 0) open_page(row, BACK_DOOR), catalog_page_hold_a();
    else if (g_tab != TAB_CATALOG) rt_log("catalog: another tab before the page of %s came", g_open_id);
    else if ((g_open_left -= ImGui::GetIO().DeltaTime) > 0) return;
    else rt_log("catalog: no mod %s to open from What's New", g_open_id);
    g_open_id[0] = 0;
}

void catalog_window_open_mod(const char *id) {
    catalog_window_show(false, CATALOG_FROM_NEWS);
    snprintf(g_open_id, sizeof g_open_id, "%s", id ? id : "");
    g_open_left = 2;
    cat_refresh();
    open_waiting();
}

void catalog_window_more_by(const char *author) {
    g_filter = CatFilter{0, -1, "", "", 0};
    snprintf(g_filter.author, sizeof g_filter.author, "%s", author ? author : "");
    rt_log("catalog: more by %s", g_filter.author);
    catalog_page_close();
}


void catalog_window_hide(void) {
    if (g_shown) rt_log("catalog: window closed with the menu");
    window_closed();
    g_back_to_pad = 0, g_moved_until = 0;
    g_pad_row_frames = 0;
    g_page_depth = 0, g_page_last[0] = 0;
    catalog_page_close();
}

// X and Space are the catalog's own keys (turn on or off). Dear ImGui presses the item under its cursor with them too, as
// with A and Enter: a chip, a switch. Owned by the catalog they only do what it asks of them (its own
// reads take any owner). Each frame, for the next one: that is when Dear ImGui looks at them.
static void keep_keys(void) {
    const ImGuiID owner = ImHashStr("##catalog_keys");
    ImGui::SetKeyOwner(ImGuiKey_GamepadFaceUp, owner);
    ImGui::SetKeyOwner(ImGuiKey_Space, owner);
}

// The footer of the Catalog tab's cards. right: the room "Install from a file" takes at its end.
static void cards_footer(float scale, bool pad, float right) {
    if (g_loading) {
        const kit::Hint few[] = {{"A", "Enter", menu_text(UI_CAT_HINT_OPEN)}, {"LB/RB", "Q/E", menu_text(UI_CAT_HINT_TABS), 1}, {"B", "Esc", menu_text(UI_CAT_HINT_BACK)}};
        const bool on_file = g_ctl_word == UI_CAT_HINT_OPEN;   // the cursor is on "Install from a file"
        return kit::footer(few + !on_file, 2 + on_file, scale, pad, right);
    }
    kit::Hint hints[] = {
        {"A", "Enter", menu_text(UI_CAT_HINT_OPEN)}, {"X", "Space", menu_text(UI_CAT_HINT_TOGGLE)},
        {"Y", "Ctrl+F", menu_text(UI_CAT_HINT_SEARCH)}, {"LB/RB", "Q/E", menu_text(UI_CAT_HINT_TABS), 1},
        {"B", "Esc", menu_text(UI_CAT_HINT_BACK)},
    };
    if (g_ctl_word || g_no_match) {   // on a chip, a pick list, the search box or Clear: A names what it does, X has nothing to turn on
        const kit::Hint ctl[] = {{"A", "Enter", menu_text(g_ctl_word ? (UiTextId)g_ctl_word : UI_CAT_CLEAR)}, hints[2], hints[3], hints[4]};
        if (updates_list() && !g_no_match) {   // nothing to search there
            const kit::Hint few[] = {ctl[0], hints[3], hints[4]};
            return kit::footer(few, 3, scale, pad);
        }
        return kit::footer(ctl, 4, scale, pad, right);
    }
    const CatRow *r = g_cursor_card >= 0 ? cat_row(g_cursor_card) : NULL;
    static char words[CAT_NAME + 96];
    if (updates_list()) {   // X updates the row
        kit::Hint up[4];
        int n = 0;
        if (r) {
            CatJob j;
            cat_row_job(g_cursor_card, &j);
            up[n++] = hints[0];
            if (r->flags & CAT_F_UPDATE_PAGE && !(r->flags & CAT_F_UPDATE)) get_from(r, words, sizeof words), up[n++] = {"X", "Space", words};
            else if ((r->flags & CAT_F_UPDATE) && !cat_queue_waits(r->id) && !job_words(j, words, sizeof words)) up[n++] = {"X", "Space", menu_text(UI_CAT_QUEUE_UPD_THIS)};
        }
        up[n++] = hints[3], up[n++] = hints[4];
        return kit::footer(up, n, scale, pad);
    }
    if (r) {   // Install on an Available card, what the library does with it, where to get it, Retry after a failure
        CatJob j;
        cat_row_job(g_cursor_card, &j);
        const bool avail = (r->flags & CAT_F_AVAILABLE) != 0;
        if (job_words(j, words, sizeof words)) hints[1] = {"", "", words};
        else if (avail && (r->flags & CAT_F_MANUAL)) get_from(r, words, sizeof words), hints[1].word = words;
        else if (cat_queue_waits(r->id)) hints[1] = {"", "", menu_text(UI_CAT_QUEUE_WAITING)};
        else if (avail) hints[1].word = menu_text(j.state == CAT_JOB_FAILED ? UI_CAT_GRID_RETRY : UI_CAT_INSTALL);
    }
    kit::footer(hints, 5, scale, pad, right);
}

static void order_footer(float scale, bool pad) {
    const ModsOrderState at = mods_load_order_state();
    kit::Hint h[7];
    int n = 0;
    if (at.held) {
        if (!at.dragged) {
            h[n++] = {"Up/Down", "Up/Down", menu_text(UI_CAT_ORDER_CARRY)};
            h[n++] = {"LT/RT", "Home/End", menu_text(UI_CAT_ORDER_ENDS), 1};
            h[n++] = {"A", "Enter", menu_text(UI_CAT_ORDER_PUT_DOWN)};
        }
        h[n++] = {"B", "Esc", menu_text(UI_CAT_ORDER_PUT_BACK)};
    } else {
        if (at.row && at.move) {
            h[n++] = {"A", "Enter", menu_text(UI_CAT_ORDER_PICK_UP)};
            h[n++] = {"LT/RT", "Home/End", menu_text(UI_CAT_ORDER_TO_ENDS), 1};
        }
        if (at.row && at.off) h[n++] = {"X", "Space", menu_text(UI_MODS_TURN_OFF)};
        if (at.row && at.has_note) h[n++] = {"Right", "Right", menu_text(UI_CAT_ORDER_NOTES), 1};
        if (at.note) h[n++] = {"A", "Enter", menu_text(UI_CAT_ORDER_NOTES)};
        h[n++] = {"LB/RB", "Q/E", menu_text(UI_CAT_HINT_TABS), 2};
        h[n++] = {"B", "Esc", menu_text(UI_CAT_HINT_BACK)};
    }
    kit::footer(h, n, scale, pad);
}

static void collections_footer(float scale, bool pad) {
    const char *a = collections_tab_hint(), *x = a ? collections_tab_hint_x() : NULL;
    kit::Hint h[4];
    int n = 0;
    if (a) h[n++] = {"A", "Enter", a};
    if (x) h[n++] = {"X", "Space", x};
    h[n++] = {"LB/RB", "Q/E", menu_text(UI_CAT_HINT_TABS), 1};
    h[n++] = {"B", "Esc", menu_text(UI_CAT_HINT_BACK)};
    kit::footer(h, n, scale, pad);
}

static void profiles_footer(float scale, bool pad) {
    kit::Hint h[4];
    int n = 0;
    h[n++] = {"A", "Enter", profiles_tab_hint()};
    if (profiles_tab_scrolls()) h[n++] = {"RS", "PgUp/PgDn", menu_text(UI_CAT_P_HINT_SCROLL)};
    h[n++] = {"LB/RB", "Q/E", menu_text(UI_CAT_HINT_TABS), 1};
    h[n++] = {"B", "Esc", menu_text(UI_CAT_HINT_BACK)};
    kit::footer(h, n, scale, pad);
}

bool catalog_window_draw(float scale) {
    if (!g_shown) return false;
    cat_refresh();
    cat_collection_notes_watch();   // a mod switched off here is the player's own from then on
    open_waiting();
    watch_installs();
    const bool pad = kit::pad_last();
    const bool popup_was_open = ImGui::IsPopupOpen((const char *)NULL, ImGuiPopupFlags_AnyPopupId) || g_popup_last;
    const bool typing_was = g_typing_last;
    const bool carrying = g_tab == TAB_LOAD_ORDER && mods_load_order_state().held;   // B puts the mod back, the tabs stay
    if (kit::window_begin("##catalog", menu_text(UI_CAT_TITLE), NULL, scale)) {
        const bool page = g_tab == TAB_CATALOG && catalog_page_shown();
        if (page) {   // there LB / RB step through the cards it was opened from; from any other door it has no neighbors
            if (page_steps()) page_strip(scale, pad, popup_was_open);
        } else {
            const char *names[TAB_COUNT] = {menu_text(UI_CAT_TAB_CATALOG), menu_text(UI_CAT_TAB_COLLECTIONS), menu_text(UI_CAT_TAB_LOAD_ORDER),
                                          menu_text(UI_CAT_TAB_PROFILES)};
            const bool still = popup_was_open || carrying;
            int frozen = g_tab;   // under a box the band stays drawn, but LB / RB don't change it
            if (kit::subtabs(names, TAB_COUNT, still ? &frozen : &g_tab, scale, pad) && !still) {
                g_focus = -1;
                g_held.on = false;
                g_note[0] = 0;
                rt_log("catalog: tab %d", g_tab);
            }
        }
        // an install's strip takes the restart bar's place, but not that of the line of a start without mods, which stays above it.
        // None of them while a page is on its way: their button would be all there is for another A to press
        const bool off = !g_open_id[0] && mod_boot_without_mods() && catalog_restart_bar(scale, page);
        if (!g_open_id[0] && !catalog_queue_strip(scale) && !off) catalog_restart_bar(scale, page);
        const float foot = ImGui::GetFrameHeight() + ImGui::GetStyle().WindowPadding.y + px(16, scale);
        // Before the cards: Dear ImGui drops their call for the cursor when the item that still has it comes after them
        // (NavProcessItem, SetNavWindow).
        float from_file = 0;
        bool on_file = false;
        if (g_tab == TAB_CATALOG && !page && !g_open_id[0] && !updates_list())   // a page on its way would open over the file list
            catalog_file_button(scale, pad, !popup_was_open && !typing_was && !g_search_entry, &from_file, &on_file);
        if (page) page_tab(scale, pad, foot);
        else if (g_tab == TAB_CATALOG) catalog_tab(scale, pad, foot);
        else if (g_tab == TAB_COLLECTIONS) {   // the cards and Load order say a note themselves
            if (g_note[0] && ImGui::GetTime() < g_note_until) amber_line(g_note, g_note_plain);
            collections_tab(scale, pad, foot);
        } else if (g_tab == TAB_PROFILES) {
            if (g_note[0] && ImGui::GetTime() < g_note_until) amber_line(g_note, g_note_plain);
            profiles_tab(scale, pad, foot);
        } else load_order_tab(scale, foot);
        if (on_file) g_ctl_word = UI_CAT_HINT_OPEN;
        // keyboard: Ctrl+F (or /) to the search box
        if (g_tab == TAB_CATALOG && !page && !g_open_id[0] && !typing_was && !updates_list() && ((ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) || ImGui::IsKeyPressed(ImGuiKey_Slash, false)))
            g_search_focus = true;
        if (kit::pick_list_open()) {   // A picks, B closes it
            const kit::Hint hints[] = {{"A", "Enter", menu_text(UI_CAT_PICK)}, {"B", "Esc", menu_text(UI_CAT_HINT_BACK)}};
            kit::footer(hints, 2, scale, pad);
        } else if (page) {
            kit::Hint hints[12];
            kit::footer(hints, catalog_page_hints(hints, 12), scale, pad);
        } else if (g_tab == TAB_CATALOG) cards_footer(scale, pad, from_file);
        else if (g_tab == TAB_COLLECTIONS) collections_footer(scale, pad);
        else if (g_tab == TAB_PROFILES) profiles_footer(scale, pad);
        else order_footer(scale, pad);
        get_draw(scale);
        catalog_folder_box(scale);
        confirm_draw(scale);
        catalog_queue_boxes(scale);
        catalog_file_boxes(scale, pad);
    }
    kit::window_end();
    g_popup_last = ImGui::IsPopupOpen((const char *)NULL, ImGuiPopupFlags_AnyPopupId);
    g_typing_last = ImGui::GetIO().WantTextInput;
    // B or Esc: from a mod's page to the page or the cards it was opened from, else back to the F1 menu, unless it shut a box or
    // left the search box
    const bool back = !popup_was_open && !typing_was && !carrying && !g_search_entry && !(catalog_page_shown() && catalog_page_holds_keys()) && kit::cancelled();
    const int up = back && catalog_page_shown() ? page_up() : -1;
    if (up >= 0) {   // to the page whose link opened this one
        g_page_depth--;
        g_focus = up;
        catalog_page_open(up);
        page_was(up);
        rt_log("catalog: back to page %s", cat_row(up)->id);
    } else if (back && catalog_page_shown() && g_page_back == BACK_DOOR) {   // to What's New under the window, or to F1 > Mods
        const CatRow *r = cat_row(catalog_page_row());
        catalog_page_close();
        g_page_last[0] = 0;
        window_closed();
        if (g_from == CATALOG_FROM_GAME) g_moved_until = ImGui::GetFrameCount() + 8;   // its notice
        else if (g_from == CATALOG_FROM_MODS && r && r->on && !(r->flags & CAT_F_AVAILABLE)) {   // the cursor on its row again
            snprintf(g_pad_row, sizeof g_pad_row, "%s", r->id);
            g_pad_row_frames = 8;
        } else if (g_from == CATALOG_FROM_MODS) g_back_to_pad = 8;   // its row is gone (turned off on the page): the banner
        rt_log("catalog: window closed from a page, back to %s",
               g_from == CATALOG_FROM_NEWS ? "What's New" : g_from == CATALOG_FROM_GAME ? "F1 > Game" : "F1 > Mods");
    } else if (back && catalog_page_shown()) {
        g_focus = catalog_page_row();   // the grid's cursor on that mod's card
        catalog_page_close();
        g_page_last[0] = 0;
    } else if (back) {
        window_closed();
        // tried each frame until it holds: the F1 window coming back starts with its own focus
        if (g_from == CATALOG_FROM_GAME) g_moved_until = ImGui::GetFrameCount() + 8;
        else if (g_from == CATALOG_FROM_MODS) g_back_to_pad = 8;
        rt_log("catalog: window closed");
    }
    if (g_shown) keep_keys();   // after the page, which gives its keys back when it closes
    return true;
}

// ---- F1 > Game's notices of features that are mods now

void catalog_moved_rows(const char *const *ids, int n) {
    cat_source_install();
    cat_refresh();
    if (ImGui::GetFrameCount() <= g_moved_until) opt_focus_key(g_moved);   // by the frame, as F1 may be out of sight meanwhile (What's New alone)
    for (int i = 0; i < n; i++) {
        // the mods aren't read yet (the first look in a run): the notice's room, so the rows under it don't move when it comes
        if (!cat_generation()) ImGui::Dummy(ImVec2(1, floorf(ImGui::GetFontSize() * 1.6f)));
        const int row = cat_find(ids[i]);
        const CatRow *r = cat_row(row);
        if (!r || (r->flags & CAT_F_AVAILABLE)) continue;   // the library's row of a mod that is not installed
        char id[sizeof g_moved], desc[640];
        snprintf(id, sizeof id, "##mv_%s", r->id);
        snprintf(desc, sizeof desc, menu_text(UI_MENU_MOVED_DESC), r->name);
        if (!opt_moved(id, r->name, menu_text(UI_MENU_MOVED), desc)) continue;
        snprintf(g_moved, sizeof g_moved, "%s", id);
        catalog_window_show(false, CATALOG_FROM_GAME);
        open_page(row, BACK_DOOR);
    }
}

// ---- the launch pad on F1 > Mods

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
        if (r->on && !(r->flags & CAT_F_AVAILABLE)) out[n++] = i;
    }
    qsort(out, (size_t)n, sizeof *out, on_now_cmp);
    return n;
}

// The rows the "On now" list shows, at most ON_NOW_SHOWN: all of them in their order, or, when more are on, those that need
// attention first (blocked, then notes), each kind in that order. The rest are a press away, in the catalog.
enum { ON_NOW_SHOWN = 12 };
static int on_now_short(const int *rows, int n, int out[ON_NOW_SHOWN]) {
    int m = 0;
    if (n <= ON_NOW_SHOWN) {
        for (; m < n; m++) out[m] = rows[m];
        return m;
    }
    for (int health = CAT_HEALTH_BLOCKED; health >= CAT_HEALTH_OK; health--)
        for (int i = 0; i < n && m < ON_NOW_SHOWN; i++)
            if (cat_row(rows[i])->health == health) out[m++] = rows[i];
    return m;
}

static bool g_pad_ready;
bool catalog_launch_pad_ready(void) { return g_pad_ready; }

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
    cat_source_install();   // the first look at F1 > Mods or F1 > Game (or catalog_window_show): until then the list costs nothing
    cat_refresh();
    cat_collection_notes_watch();   // a mod switched off here is the player's own from then on
    watch_installs();
    kit::set_cover_source(cover_of);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float w = ImGui::GetContentRegionAvail().x, h = px(132, scale), cut = px(16, scale);
    bool took = false;
    static int on_rows[CAT_MODS_MAX];
    const int n_on = on_now_rows(on_rows, CAT_MODS_MAX);
    const bool ready = pad_ready(on_rows, n_on);
    int installed = 0, attention = 0, first_attention = -1;   // Available rows (not installed) count nowhere here
    for (int i = 0; i < cat_count(); i++) {
        const CatRow *r = cat_row(i);
        if (r->flags & CAT_F_AVAILABLE) continue;
        installed++;
        if (r->health == CAT_HEALTH_OK) continue;
        attention++;
        if (first_attention < 0 || r->health > cat_row(first_attention)->health) first_attention = i;
    }
    if (ready && g_pad_row_frames && !n_on) g_pad_row_frames = 0, g_back_to_pad = 8;   // no row to go back to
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
    if (!ready) return took;
    ImGui::Dummy(ImVec2(0, px(4, scale)));
    if (attention && first_attention >= 0) {   // the attention line: a row with its A cap, opens the catalog on the "Needs attention" chip
        const CatRow *r = cat_row(first_attention);
        char t[CAT_NAME + CAT_WHY + 200];
        snprintf(t, sizeof t, menu_text(ui_plural_id(menu_lang(), attention, UI_CAT_PAD_ATTENTION_ONE, UI_CAT_PAD_ATTENTION)), attention, r->name, r->health_why);
        const ImU32 col = r->health == CAT_HEALTH_BLOCKED ? kit::kHealthBlocked : kit::kHealthNote;
        if (kit::link_row("##attention", t, col, scale)) catalog_window_show(true);
    }
    {   // the mods that are on (on_now_short), with a last row for all of them: A or a click opens a mod's page in the
        // catalog (B from there comes back to this row), X or a right click turns it off (through the confirm when
        // others need it); the row under the cursor shows its X cap and "Turn off"
        ImGui::Dummy(ImVec2(w, look::group_head(dl, ImGui::GetCursorScreenPos(), w, menu_text(catalog_mods_off_on_head()), scale)));
        if (!n_on) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kit::kDim), "%s", menu_text(UI_CAT_PAD_NONE_ON));
        const float cols = w >= px(900, scale) ? 2 : 1, gap = px(10, scale), rw = floorf((w - gap * (cols - 1)) / cols);
        const float rh = ImGui::GetFrameHeight();
        int drawn = 0;
        bool row_found = false;
        int shown[ON_NOW_SHOWN];
        const int n_listed = on_now_short(on_rows, n_on, shown);
        for (int k = 0; k < n_listed; k++) {
            const int i = shown[k];
            const CatRow *r = cat_row(i);
            if (drawn % (int)cols) ImGui::SameLine(0, gap);
            const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + rw, a.y + rh);
            ImGui::PushID(r->id);
            ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
            const bool open = ImGui::InvisibleButton("##on_row", ImVec2(rw, rh), ImGuiButtonFlags_EnableNav);
            ImGui::PopStyleColor();
            if (g_pad_row_frames && !strcmp(r->id, g_pad_row)) {   // back from its page: the cursor on this row again
                row_found = true;
                if (ImGui::IsItemFocused()) g_pad_row_frames = 0;
                else {
                    ImGui::NavMoveRequestCancel();
                    ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
                    ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
                    ImGui::SetNavCursorVisible(true);
                    g_pad_row_frames--;
                }
            }
            const bool foc = ImGui::IsItemFocused() && GImGui->NavCursorVisible, hov = ImGui::IsItemHovered();
            bool toggle = hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
            if (foc && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false) || ImGui::IsKeyPressed(ImGuiKey_Space, false))) toggle = true;
            look::row_plate(dl, a, b, px(8, scale), scale, foc, ImGui::IsItemHovered());
            const float cy = (a.y + b.y) * 0.5f, d = px(5, scale);
            const ImU32 hc = kit::health_dot(*r);
            dl->AddCircleFilled(ImVec2(a.x + px(16, scale), cy), d, hc, 16);
            dl->AddRectFilled(ImVec2(a.x, a.y), ImVec2(a.x + px(4, scale), b.y), r->maker == CAT_MAKER_OURS ? kit::kMakerOurs : kit::kMakerCommunity);
            const bool pad = kit::pad_last();
            const char *turn = menu_text(UI_MODS_TURN_OFF), *xcap = pad ? "X" : "Space";
            const float xw = foc || hov ? look::cap_width(xcap, scale, pad) + px(7, scale) : 0;
            const float sw = foc || hov ? ImGui::CalcTextSize(turn).x + xw   // else the check mark of a card that is on
                                        : kit::on_mark(dl, ImVec2(b.x - px(14, scale), roundf(cy - kit::on_mark_height(scale) * 0.5f)), scale);
            dl->PushClipRect(a, ImVec2(b.x - sw - px(30, scale), b.y), true);
            const ImVec2 ts = ImGui::CalcTextSize(r->name);
            dl->AddText(ImVec2(a.x + px(30, scale), roundf(cy - ts.y * 0.5f)), look::kText, r->name);
            dl->AddText(ImGui::GetFont(), ImGui::GetFontSize() * 0.8f, ImVec2(a.x + px(42, scale) + ts.x, roundf(cy - ImGui::GetFontSize() * 0.4f)), kit::kDim, r->author);
            dl->PopClipRect();
            if (xw) look::cap(dl, b.x - sw - px(14, scale), cy, xcap, scale, pad);
            if (foc || hov) dl->AddText(ImVec2(b.x - sw + xw - px(14, scale), roundf(cy - ts.y * 0.5f)), look::kText, turn);
            ImGui::PopID();
            if (toggle) request_toggle(i);
            else if (open) {   // the catalog, opened on this mod's page (B from there comes back here)
                catalog_window_show();
                open_page(i, BACK_DOOR);
            }
            drawn++;
        }
        if (n_on > n_listed) {
            char t[160], id[190];   // labeled in English for scripted tests, as the banner
            snprintf(id, sizeof id, ui_text(UI_CAT_PAD_ALL_ON), n_on);
            const size_t l = strlen(id);
            snprintf(id + l, sizeof id - l, "###on_now_all");
            snprintf(t, sizeof t, menu_text(UI_CAT_PAD_ALL_ON), n_on);
            if (kit::link_row(id, t, look::kLabel, scale)) {
                catalog_window_show();
                g_filter.chips = CAT_CHIP_ON;
            }
        }
        if (g_pad_row_frames && !row_found) g_pad_row_frames = 0, g_back_to_pad = 8;   // its row is gone: the banner
    }
    if (g_note[0] && ImGui::GetTime() < g_note_until) amber_line(g_note, g_note_plain);
    // not under What's new or the update window, which would share a B with a box that can't be seen: an install's question comes back by itself
    if (!upd_ui_window_up()) {
        confirm_draw(scale);
        catalog_queue_boxes(scale);
    }
    return took;
}
