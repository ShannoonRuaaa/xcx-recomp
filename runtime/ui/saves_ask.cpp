// The question before a save that needs a missing mod loads: see ui/saves_ask.h.
#include "ui/saves_ask.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "imgui_internal.h"   // NavCursorVisible

#include "ui/catalog_kit.h"
#include "ui/catalog_offs.h"
#include "ui/menu_look.h"

extern "C" {
#include "mod_boot.h"
#include "mod_catalog_job.h"
#include "mod_catalog_need.h"
#include "mod_catalog_restart.h"
#include "mod_catalog_saves.h"
#include "mod_catalog_source.h"
#include "mod_library.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "saves_need.h"
#include "ui_text.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

static float px(float v, float scale) { return roundf(v * scale); }

enum { MODS = 64, SHOWN = 5 };   // mods read, and those the box names (more would not fit 1280x800)
enum { LOOK_MS = 500, SETTLE_MS = 800, CATALOG_MS = 5000 };
static bool g_up;                      // the box is on the screen, or the menu opens for it
static bool g_restarting, g_failed;    // the restart is on its way; it could not be made
static char g_refused[900];              // which mod could not be switched, and why
static uint64_t g_since, g_look_at, g_restart_at;
static int g_slot;
static ModNeed g_need[MODS];           // the mods the save needs that aren't running
static int g_n, g_state[MODS];
static CatPlan g_plan;                 // what turning them on changes besides
static bool g_focus;                   // Cancel takes the cursor in the next frame

static void look_again(void) {
    static ModNeed all[MODS];
    cat_refresh();
    g_n = saves_need_of(g_slot, 1, g_need, MODS);
    if (g_n > MODS) g_n = MODS;
    int n = saves_need_of(g_slot, 0, all, MODS);
    if (n > MODS) n = MODS;
    // without the catalog's rows no mod is called "not installed"
    for (int i = 0; i < g_n; i++) {
        g_state[i] = cat_count() ? cat_saves_need_state(g_need[i].id) : CAT_NEED_IDLE;
        if (g_state[i] == CAT_NEED_IDLE && cat_count() && mod_boot_without_mods()) g_state[i] = CAT_NEED_WAITS;
    }
    cat_saves_plan(all, n, &g_plan);
    if (!g_plan.blocked[0])
        cat_files_over(g_plan.turn_on, g_plan.turn_on_part, g_plan.turn_on_count, g_plan.turn_off, g_plan.turn_off_count, g_plan.blocked, sizeof g_plan.blocked);
}

static void answer(bool load, const char *why) {
    rt_log("saves: the question is answered: %s", why);
    saves_need_answer(load);
    g_up = g_restarting = false;
}

bool saves_ask_tick(bool open, bool text, bool failed) {
    const uint64_t now = plat_now_ms();
    int slot;
    if (!saves_need_asking(&slot)) return g_since = 0, g_up = g_restarting = false;
    if (failed) return g_since = 0, answer(true, "the menu can't draw"), false;
    if (g_up) {
        if (open) return false;
        if (g_restarting) return true;                       // F1 pressed meanwhile: the restart goes on
        return answer(false, "the menu was closed"), false;
    }
    if (!g_since) g_since = now;
    cat_source_install();   // at the title nothing has asked for the list yet
    cat_refresh();
    if (text || (!cat_count() && now - g_since < CATALOG_MS)) return false;   // the catalog reads the mods on a thread of its own
    g_since = 0;
    g_slot = slot, g_up = g_focus = true, g_failed = false, g_refused[0] = 0, g_look_at = 0;
    return !open;
}

static const char *mod_name(const ModNeed &m) { return m.name[0] ? m.name : m.id; }

// first: this answer takes the cursor when the box opens, and again when the cursor is nowhere in it: it opens over no
// window of the menu's (as ui/catalog_safestart.cpp first_choice).
static bool choose(const char *label, float scale, bool first) {
    ImGuiContext &g = *ImGui::GetCurrentContext();
    if (first && (g_focus || !g.NavId || g.NavWindow != ImGui::GetCurrentWindow())) {
        ImGui::SetKeyboardFocusHere();
        g.NavCursorVisible = true;
        g_focus = false;
    }
    const bool hit = kit::choice(label, scale, first);
    ImGui::Dummy(ImVec2(0, px(4, scale)));
    return hit;
}

// Turns the mods on. When one is refused, nothing restarts, what was switched for it goes back, and the box says why.
static bool turn_on(void) {
    const char *name = "";
    int on = 0, needed = 0;
    bool ok = true;
    Offs clash(g_plan);
    (void)modlib_refusal();   // one left by another switch
    while (ok && clash.n < g_plan.turn_off_count)
        if (cat_set_on(g_plan.turn_off[clash.n], 0) != 0) ok = false, name = cat_row(g_plan.turn_off[clash.n])->name;
        else clash.n++;
    while (ok && on < g_plan.turn_on_count)
        if (cat_plan_switch(&g_plan, on, 1) != 0) ok = false, name = cat_row(g_plan.turn_on[on])->name;
        else on++;
    for (; ok && needed < g_n; needed += ok)   // (one refused isn't counted)
        if (g_state[needed] == CAT_NEED_OFF) {
            if (cat_saves_mod_set(g_need[needed].id, 1) != 0) ok = false, name = mod_name(g_need[needed]);
            else rt_log("saves: %s turned on for the save", g_need[needed].id);
        }
    if (ok) return true;
    const int why = modlib_refusal();
    char reason[300];
    if (why == MODLIB_WHY_NONE) snprintf(reason, sizeof reason, "%s", menu_text(UI_CAT_REFUSED_WHY));
    else cat_why_text(why, CAT_JOB_NONE, "", reason, sizeof reason);
    char said[sizeof g_refused / 2];
    snprintf(said, sizeof said, menu_text(UI_CAT_REFUSED), name, reason);
    rt_log("saves: %s could not be switched (reason %d): no restart", name, why);
    while (needed > 0)   // what needs another mod first, then what it needs, then what they clash with
        if (g_state[--needed] == CAT_NEED_OFF) (void)cat_saves_mod_set(g_need[needed].id, 0);
    while (on > 0) (void)cat_plan_switch(&g_plan, --on, 0);
    const int left = clash.back();
    (void)modlib_refusal();   // one of putting things back isn't the next switch's
    int at = 0;   // one that did not go back comes first: the player has to do something about it
    if (left >= 0) at = snprintf(g_refused, sizeof g_refused, menu_text(UI_CAT_LEFT_OFF), cat_row(left)->name);
    if (at < 0 || at >= (int)sizeof g_refused) at = 0;
    snprintf(g_refused + at, sizeof g_refused - at, "%s%s", at ? " " : "", said);
    return false;
}

// Not at once, so a change the mod list just made has been written and a merge of the data tables that it starts is seen.
static void restart_step(void) {
    static uint64_t next;
    const uint64_t now = plat_now_ms();
    if (now < g_restart_at || now < next || cat_restart_state() == CAT_RESTART_STARTED) return;
    next = now + 500;
    if (romfs_mods_premerge_state() == 1) return;
    // a start without mods goes back to one with them
    if (mod_boot_without_mods() ? mod_boot_restart(0) != 0 : cat_restart_now() == CAT_RESTART_STARTED) return;
    g_restarting = false, g_failed = g_focus = true;
    g_look_at = 0;
}

// The lines that say what the save needs: one sentence for one mod, else a line for each.
static void needs_lines(void) {
    static const UiTextId one[] = {UI_CAT_SN_ASK_OFF, UI_CAT_SN_ASK_WAITS, UI_CAT_SN_ASK_IDLE, UI_CAT_SN_ASK_GONE};
    static const UiTextId each[] = {UI_CAT_SN_EACH_OFF, UI_CAT_SN_EACH_WAITS, UI_CAT_SN_EACH_IDLE, UI_CAT_SN_EACH_GONE};
    char t[300];
    if (g_n == 1) {
        snprintf(t, sizeof t, menu_text(one[g_state[0]]), mod_name(g_need[0]));
        return kit::centered(t, look::kText);
    }
    kit::centered(menu_text(UI_CAT_SN_ASK_MANY), look::kText);
    const int shown = g_n > SHOWN ? SHOWN - 1 : g_n;
    for (int i = 0; i < shown; i++) {
        snprintf(t, sizeof t, menu_text(each[g_state[i]]), mod_name(g_need[i]));
        kit::centered(t, look::kLabel);
    }
    if (g_n > shown) {
        snprintf(t, sizeof t, "+%d", g_n - shown);
        kit::centered(t, look::kLabel);
    }
}

// What else turns on or off with them.
static void also(UiTextId label, const int *rows, const int *parts, int n) {
    if (!n) return;
    kit::centered(menu_text(label), look::kLabel);
    kit::names_line(rows, parts, n);
    ImGui::Spacing();
}

bool saves_ask_box(float scale, bool *close) {
    *close = false;
    if (!g_up) return false;
    const uint64_t now = plat_now_ms();
    if (!g_restarting && now >= g_look_at) look_again(), g_look_at = now + LOOK_MS;
    const char *id = "##saves_ask";
    if (!ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id), g_focus = true;
    if (!kit::box_begin(id, 900, scale)) return true;
    if (g_restarting) {
        kit::centered(menu_text(UI_CAT_RESTART_STARTING), look::kText);
        ImGui::Dummy(ImVec2(0, px(10, scale)));
        kit::box_end();
        restart_step();
        return true;
    }
    int off = 0, waits = 0, stuck = 0;
    for (int i = 0; i < g_n; i++) {
        off += g_state[i] == CAT_NEED_OFF;
        waits += g_state[i] == CAT_NEED_WAITS;
        stuck += g_state[i] == CAT_NEED_IDLE || g_state[i] == CAT_NEED_GONE;
    }
    const bool blocked = off && g_plan.blocked[0];
    const bool can = !stuck && !blocked && off + waits;   // a restart brings every mod the save needs
    needs_lines();
    kit::rule(scale);
    if (blocked) kit::centered(g_plan.blocked, kit::kHealthBlocked);
    if (can && off) {
        also(UI_CAT_ALSO_ON, g_plan.turn_on, g_plan.turn_on_part, g_plan.turn_on_count);
        also(UI_CAT_ALSO_OFF, g_plan.turn_off, NULL, g_plan.turn_off_count);
    }
    kit::centered(menu_text(g_n == 1 ? UI_CAT_SN_WITHOUT_ONE : UI_CAT_SN_WITHOUT), kit::kDim);
    if (can) {
        ImGui::Dummy(ImVec2(0, px(6, scale)));
        kit::centered(menu_text(UI_CAT_SN_RESTARTS), kit::kDim);
    }
    if (romfs_game_in_world()) kit::centered(menu_text(UI_CAT_SN_UNSAVED), kit::kHealthNote);
    if (g_failed) kit::centered(menu_text(UI_MODS_RESTART_FAILED), kit::kHealthBlocked);
    if (g_refused[0]) kit::centered(g_refused, kit::kHealthBlocked);
    ImGui::Dummy(ImVec2(0, px(18, scale)));
    const bool on = can && choose(menu_text(!off ? UI_MODS_RESTART : off == 1 ? UI_CAT_SN_TURN_ON : UI_CAT_SN_TURN_ON_ALL), scale, false);
    const bool load = choose(menu_text(UI_CAT_SN_ANYWAY), scale, false);
    // the cursor starts here: the A that picked the save, pressed twice, must not restart the game or load the save
    const bool cancel = choose(menu_text(UI_CAT_NO), scale, true) || kit::cancelled();
    if (on) {
        g_failed = false, g_refused[0] = 0;
        if (!off || turn_on()) g_restarting = true, g_restart_at = now + SETTLE_MS;
        else g_focus = true, g_look_at = 0;
    } else if (load || cancel || !g_n) {   // none left: a mod came up meanwhile
        answer(load || !cancel, load ? "load anyway" : cancel ? "cancel" : "its mods run now");   // Cancel wins over a mod that just came up
        ImGui::CloseCurrentPopup();
        *close = true;
    }
    kit::box_end();
    return true;
}
