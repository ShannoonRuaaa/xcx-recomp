// The Parts tab of a mod's page (catalog_page_parts.h): a library entry that comes in parts (CAT_F_PARTS) has this in the
// place of Settings. A switch for each part that is here, and under them a row for each to remove it.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"   // NavCursorVisible

#include "ui/catalog_page_parts.h"
#include "ui/catalog_window.h"
#include "ui/option_rows.h"

extern "C" {
#include "mod_catalog_withdrawn.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // host.h, which is C only
}

using namespace catpage;

const CatSetting *catpage::part_setting(int row, const char *key) {
    for (int i = 0; i < cat_setting_count(); i++)
        if (cat_setting(i)->row == row && !strcmp(cat_setting(i)->key, key)) return cat_setting(i);
    return NULL;
}

// The part the whole mod's switch turns on alone, NULL when it is each of them.
static const CatSetting *whole_part(int row) {
    for (int i = 0; i < cat_setting_count(); i++)
        if (cat_setting(i)->row == row && cat_setting(i)->whole) return cat_setting(i);
    return NULL;
}

// A switch for each part. One that another part, which is on, already holds is greyed with that part's name.
static void switches(int row, const CatRow *r) {
    for (int i = 0; i < cat_setting_count(); i++) {
        const CatSetting *s = cat_setting(i);
        if (s->row != row) continue;
        char id[CAT_ID + 8], why[CAT_LINE];
        snprintf(id, sizeof id, "part:%s", s->key);
        const bool on = !strcmp(s->stored, "b:1");
        const CatWithdrawn *gone = cat_withdrawn(r->id, s->key);   // no longer offered: it can still be turned off
        if (s->held_by[0]) {
            const CatSetting *by = part_setting(row, s->held_by);
            snprintf(why, sizeof why, menu_text(UI_CAT_LIBRARY_PART_IN_ALL), by ? by->label : s->held_by);
            opt_disable_next_raw(why);
        } else if (gone && !on) opt_disable_next_raw(menu_text(gone->why));
        if (gone && on) opt_mark_next(menu_text(gone->why_on));
        if (opt_row_text(id, s->label, s->desc[0] ? s->desc : s->label, on)) catalog_window_set_part(row, s->key, !on);
        if (ImGui::IsItemFocused() && GImGui->NavCursorVisible) {   // X is this part's (page_keys)
            snprintf(g_part.key, sizeof g_part.key, "%s", s->key);
            g_part.on = on, g_part.can = !s->held_by[0] && !(gone && !on);
        }
    }
}

static void removes(int row, int here) {
    char name[CAT_NAME + CAT_LABEL], why[CAT_NAME + CAT_LABEL + 200] = "";
    const bool busy = cat_library_busy(name, sizeof name) != 0;
    if (busy && name[0]) snprintf(why, sizeof why, menu_text(UI_CAT_GRID_BUSY), name);
    else if (busy) snprintf(why, sizeof why, "%s", menu_text(UI_CAT_GRID_BUSY_READING));
    opt_group_raw(menu_text(UI_CAT_PARTS_REMOVE));
    for (int i = 0; i < cat_setting_count(); i++) {
        const CatSetting *s = cat_setting(i);
        if (s->row != row) continue;
        char id[CAT_ID + 8];
        snprintf(id, sizeof id, "rm:%s", s->key);
        if (busy) opt_disable_next_quiet(why);
        const bool hit = opt_button_text(id, s->label, menu_text(here > 1 ? UI_CAT_PARTS_REMOVE_DESC : UI_CAT_PARTS_REMOVE_LAST), menu_text(UI_MODS_REMOVE));
        if (ImGui::IsItemFocused()) g_row_word = menu_text(UI_MODS_REMOVE);
        if (hit) ask_remove(here > 1 ? s->key : "");   // the last one is the mod
    }
}

void catpage::parts_body(int row, const CatRow *r, float scale) {
    const float F = ImGui::GetFontSize(), rh = floorf(F * 2.2f) + px(5, scale);
    const int here = r->setting_count;
    static int was_here;   // a part went: the cursor's row may have gone with it
    static char was_id[CAT_ID];
    if (here < was_here && !strcmp(was_id, r->id) && g_at == AT_BODY) g_focus_key[0] = 0, g_focus_new = true;
    was_here = here, snprintf(was_id, sizeof was_id, "%s", r->id);
    // as tall as its rows, but no taller than what is in view: the rows scroll, the description beside them stays
    const float full = (float)(here * 2) * rh + px(14, scale) + F * 5.8f;
    const float h = fmaxf(fminf(full, ImGui::GetContentRegionAvail().y - px(12, scale)), rh * 5);
    g_has_rows = here != 0;
    g_focus_btn = false;   // the first row takes the cursor
    ImGui::BeginChild("##settings", ImVec2(0, h), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar);
    opt_reserve_bottom(0);
    if (g_focus_new) {
        char k[CAT_ID + 16];
        snprintf(k, sizeof k, "part:%s", g_focus_key);
        if (g_focus_key[0]) opt_focus_key(k);
        else opt_focus_first();
        g_focus_new = false;
    }
    opt_begin("##catalog_page", scale);
    g_row_word = NULL, g_part.key[0] = 0;
    char line[400];   // what the bar's switch does to the parts
    const CatSetting *whole = whole_part(row);
    snprintf(line, sizeof line, menu_text(UI_CAT_LIBRARY_GROUP_MOD_DESC), whole ? whole->label : menu_text(UI_CAT_LIBRARY_EVERY_PART));
    opt_text_raw(line);
    switches(row, r);
    if (r->flags & CAT_F_REMOVABLE) removes(row, here);
    opt_end();
    ImGui::EndChild();
}
