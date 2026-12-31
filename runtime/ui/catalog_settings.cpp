// The Settings tab of a mod's page (catalog_settings.h): the mod's own rows, drawn as the F1 menu draws its own, what a Lua
// mod says and offers under them, "Show me how", and "Forget this save's data" with its question.
#include "ui/catalog_settings.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"   // SetFocusID, NavCursorVisible

#include "ui/catalog_attention.h"
#include "ui/catalog_page_parts.h"
#include "ui/menu_look.h"
#include "ui/option_rows.h"

extern "C" {
#include "mod_catalog_deps.h"
#include "mod_catalog_lua.h"
#include "mod_data_pages.h"
#include "mod_ids.h"
#include "mod_page.h"
#include "mod_rules.h"
#include "mod_settings.h"
#include "mod_state.h"
#include "mod_status.h"
#include "mods.h"
#include "ui_plural.h"
#include "ui_text.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // host.h, which is C only
}

using namespace catpage;

// The page's text for key in the menu language, else English (labels: the view's own, en).
static const char *page_text(const char *mod, const char *key, const char *en, char *buf, size_t cap) {
    const char *lang = menu_lang();
    if (lang && strcmp(lang, "en") && mod_ui_text(mod, lang, key, buf, cap)) return buf;
    if (en) return en;
    return mod_ui_text(mod, "en", key, buf, cap) ? buf : NULL;
}

// A field's "needs" (mod.json settings: "other-mod>=2.0"): the reason it is unmet, or "" when met.
static void needs_reason(const char *mod, const char *field, char *out, size_t cap) {
    out[0] = 0;
    char key[160], need[97];
    snprintf(key, sizeof key, "%s.needs", field);
    if (!mod_ui_text(mod, "en", key, need, sizeof need) || !need[0]) return;
    char id[CAT_ID] = "";
    CatDep d = {};
    size_t k = strcspn(need, "<>=^ ,");
    snprintf(id, sizeof id, "%.*s", (int)(k < sizeof id - 1 ? k : sizeof id - 1), need);
    const char *rs = need + k;
    while (*rs == ' ') rs++;
    if (strlen(rs) < sizeof d.range) snprintf(d.range, sizeof d.range, "%s", rs);
    else d.range_bad = 1;   // a part of it could read as another range
    const int i = cat_find(id);
    const CatRow *o = i >= 0 ? cat_row(i) : NULL;
    char what[CAT_NAME + CAT_VERSION * 4 + 4];
    char words[CAT_VERSION * 4];
    cat_range_words(d.range, words, sizeof words);
    snprintf(what, sizeof what, "%s%s%s", o ? o->name : id, words[0] ? " " : "", words);
    if (!o) snprintf(out, cap, menu_text(UI_CAT_NEED_MISSING), what);
    else if (cat_dep_matches(&d, o->version) < 0) snprintf(out, cap, menu_text(UI_CAT_NEED_BAD_RANGE), what);
    else if (!cat_dep_matches(&d, o->version)) snprintf(out, cap, menu_text(o->version[0] ? UI_CAT_NEED_HAS : UI_CAT_NEED_NO_VERSION), what, o->version);
    else if (!o->on) snprintf(out, cap, menu_text(UI_CAT_NEED_OFF), what);
}

static ModSnapshot g_lua;   // the Lua runtime's pages, this frame's

static void lua_set(const ModView &page, const ModField &f, int value) {
    ModAction a = {};
    a.generation = g_lua.generation, a.session = g_lua.session, a.type = f.type, a.value = value;
    snprintf(a.mod, sizeof a.mod, "%s", page.id);
    snprintf(a.field, sizeof a.field, "%s", f.id);
    rt_mods_ui_submit(&a);
}

// A ModView's field is shown (a field may show only while another has a given value).
static bool field_shown(const ModView &page, const ModField &f) {
    return !(f.shown_field > 0 && f.shown_field <= page.field_count && page.fields[f.shown_field - 1].value != f.shown_value);
}

// A ModView's rows (a mod.json page or a Lua mod's). stopped: why a Lua mod's rows can't
// change while the mod is on (its script does not run), NULL when they can.
static void view_rows(const CatRow *r, const ModView &page, bool lua, const char *stopped = NULL) {
    char a[MOD_PAGE_DESC_TR], d[MOD_PAGE_DESC_TR + 400], key[160], why[CAT_LINE * 2], id[CAT_ID + 8];
    int section = 0;
    for (int i = 0; i < page.field_count; i++) {
        const ModField &f = page.fields[i];
        if (!field_shown(page, f)) continue;
        if (f.section && f.section != section && f.section <= page.section_count) {   // a section's heading, once
            section = f.section;
            opt_group_raw(page_text(page.id, page.section_id[section - 1], page.section_title[section - 1], a, sizeof a));
        }
        const char *label = page_text(page.id, f.id, f.label, a, sizeof a);
        char lab[CAT_LABEL];
        snprintf(lab, sizeof lab, "%s", label);
        snprintf(key, sizeof key, "%s.desc", f.id);
        const char *desc = page_text(page.id, key, NULL, d, sizeof d);
        char full[sizeof d + 256];
        // a field without a description: its label, so the pane never keeps another row's text (option_rows.cpp shows the
        // last non-empty description when the focused row has none)
        snprintf(full, sizeof full, "%s", desc && desc[0] ? desc : lab);
        if (f.next_start) {
            size_t n = strlen(full);
            snprintf(full + n, sizeof full - n, "%s%s", n ? "\n\n" : "", menu_text(f.value != f.start_value ? UI_MODS_SETTINGS_CHANGED : UI_MODS_SETTINGS_NEXT_START));
        }
        needs_reason(page.id, f.id, why, sizeof why);
        if (!r->on) opt_disable_next_quiet(menu_text(UI_CAT_PAGE_GREY_OFF));   // the page says it once, above the settings
        else if (stopped) opt_disable_next_quiet(stopped);                  // said once too, above the settings
        else if (why[0]) opt_disable_next_raw(why);
        if (f.next_start && f.value != f.start_value) opt_mark_next(menu_text(UI_CAT_PAGE_NEXT_START));
        snprintf(id, sizeof id, "mod:%s", f.id);
        int value = f.value;
        bool changed = false;
        if (f.type == MOD_BOOL) {
            changed = opt_row_text(id, lab, full, f.value != 0);
            value = !f.value;
        } else if (f.type == MOD_ENUM && f.option_count > 0) {
            char names[MOD_ENUM_MAX][CAT_LABEL];
            const char *np[MOD_ENUM_MAX];
            for (int k = 0; k < f.option_count; k++) {
                snprintf(key, sizeof key, "%s.%s", f.id, f.options[k].id);
                snprintf(names[k], sizeof names[k], "%s", page_text(page.id, key, f.options[k].label, a, sizeof a));
                np[k] = names[k];
            }
            const int nv = opt_choice_text(id, lab, full, np, f.option_count, f.value);
            if (nv >= 0) changed = true, value = nv;
        } else {
            value = opt_number_text(id, lab, full, f.minimum, f.maximum, f.value);
            changed = value != f.value;
        }
        if (changed) {
            rt_log("catalog: %s.%s = %d", page.id, f.id, value);
            if (lua) lua_set(page, f, value);
            else mod_data_page_set(page.id, f.id, value, f.type != MOD_INTEGER);   // a number held down is saved once, a second after its last step
        }
    }
}

// The model's copies, when no page of the mod can be read here (a Lua mod's page not up yet): greyed.
static void copy_rows(int row) {
    for (int i = 0; i < cat_setting_count(); i++) {
        const CatSetting *s = cat_setting(i);
        if (!s || s->row != row) continue;
        char id[CAT_ID + 8];
        snprintf(id, sizeof id, "cat:%s", s->key);
        opt_disable_next_raw(menu_text(UI_CAT_PAGE_GREY_ELSEWHERE));
        const char *v = s->value;
        opt_choice_text(id, s->label, s->desc, &v, 1, 0);
    }
}

// A Lua mod's view in this frame's snapshot (g_lua), or NULL when its script was not started this run.
static const ModView *lua_script(const char *id) {
    for (int i = 0; i < g_lua.count && i < MOD_UI_MAX; i++)
        if (!strcmp(g_lua.mods[i].id, id)) return &g_lua.mods[i];
    return NULL;
}

// What became of the mod's stored settings: values that no longer fit, a save that failed.
static void save_note(const ModView &m) {
    if (m.save_note[0]) wrapped(m.save_note, m.persistence_dirty ? kit::kHealthNote : kit::kDim);   // amber only when it failed
}

// After a button: the cursor that came down from the tabs, where no row took it.
void catpage::take_cursor(void) {
    if (!g_focus_btn || (GImGui->LastItemData.ItemFlags & ImGuiItemFlags_Disabled)) return;
    g_focus_btn = false;
    ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
    ImGui::SetNavCursorVisible(true);
}

// What a mod's script says, under the settings wherever they come from: a note about it while it runs, and the line it
// sets with host.ui.status (its mod_status.h line is under Compatibility).
static void script_notes(const ModView &m, CatLuaState state) {
    // a running mod's note (it missed events for the shared step budget, crowded others out, or needs a newer build:
    // mod_runtime.c budget_cut, newer_note); a stopped one's diagnostic is under Compatibility (mod_catalog_source.c)
    if (state == CAT_LUA_LIVE && m.diagnostic[0]) wrapped(m.diagnostic, kit::kHealthNote);
    if (m.ui_status[0]) wrapped(m.ui_status, look::kText);
}

// Under the settings of a script that has its own: its notes, a failed save's note and Retry save, its own buttons
// (host.settings.register actions; a provider's wait for its native helper), and the settings queue's state.
static void lua_extras(const ModView &m, CatLuaState state, float scale) {
    const bool live = state == CAT_LUA_LIVE;
    script_notes(m, state);
    save_note(m);
    if (m.persistence_dirty && m.field_count) {
        // a same-value action saves the whole page again without repeating the mod's change events
        ImGui::BeginDisabled(!live);
        if (kit::slant_button(menu_text(UI_CAT_LUA_RETRY), ImVec2(0, 0), scale)) {
            const ModField &f = m.fields[0];
            lua_set(m, f, f.value);
            rt_log("catalog: %s retry save", m.id);
        }
        ImGui::EndDisabled();
    }
    if (m.button_count) {
        heading(menu_text(UI_CAT_LUA_ACTIONS), scale);
        wrapped(menu_text(UI_CAT_LUA_ACTIONS_NOTE), kit::kDim);
        ImGui::PushID("##lua_actions");
        bool provider = false;
        const float right = ImGui::GetContentRegionAvail().x;
        float x = 0;
        for (int i = 0; i < m.button_count && i < MOD_BUTTON_MAX; i++) {
            const ModButton &b = m.buttons[i];
            provider |= b.provider != 0;
            const float bw = ImGui::CalcTextSize(b.label).x + px(48, scale);   // about a slant button's width
            if (i && x + bw <= right) ImGui::SameLine(0, px(10, scale));
            else if (i) x = 0;
            x += bw + px(10, scale);
            ImGui::PushID(b.id);
            ImGui::BeginDisabled(!live || !b.enabled || (b.provider && (!m.provider_available || m.provider_pending)));
            if (kit::slant_button(b.label, ImVec2(0, 0), scale)) {
                ModIntent a = {};
                a.generation = g_lua.generation, a.session = g_lua.session;
                snprintf(a.mod, sizeof a.mod, "%s", m.id);
                snprintf(a.action, sizeof a.action, "%s", b.id);
                const int ok = rt_mods_ui_intent(&a);
                rt_log("catalog: %s action %s%s", m.id, b.id, ok ? "" : " (not taken)");
            }
            take_cursor();
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::PopID();
        if (m.provider_pending) {
            char t[MOD_STATUS_TEXT];
            snprintf(t, sizeof t, menu_text(UI_CAT_LUA_PENDING_WORK), m.provider_pending);
            wrapped(t, kit::kDim);
        }
        if (provider && m.provider_note[0]) wrapped(m.provider_note, kit::kDim);
    }
    if (g_lua.pending) wrapped(menu_text(UI_CAT_LUA_APPLYING), kit::kDim);
    if (g_lua.notice[0]) wrapped(g_lua.notice, kit::kHealthNote);
}

// The row's settings in the F1 menu's two panes, in a box of their own height.
static void settings(int row, const CatRow *r, float scale) {
    static ModView page;
    const ModView *lua = NULL, *script = NULL;   // lua: a Lua page with rows, shown when mod.json has none; script: the Lua mod's view, rows or not
    CatLuaState lua_state = CAT_LUA_LIVE;
    const int st = mod_data_page(r->id, &page);
    if (r->flags & CAT_F_LUA) {
        // the page takes the Lua settings' input itself: the catalog may be opened without the Mods tab drawn first. The menu
        // turns it off again when it closes or shows another tab (ui/menu.cpp).
        if (st == 0) mod_ui_interaction(1);
        mod_ui_snapshot_since(&g_lua);
        script = lua_script(r->id);
        if (st == 0 && script && script->field_count) lua = script;
        lua_state = cat_lua_state(r->on, script != NULL, script ? script->status : 0, r->applies == CAT_APPLIES_RESTART);
    }
    const int lua_grey = st == 0 ? cat_lua_grey_text(lua_state) : 0;   // rows from mod.json change without the script
    const char *stopped = lua_grey ? menu_text((UiTextId)lua_grey) : NULL;
    // the settings shown. The mod's own switch is the bar's above the tabs (X from anywhere on the page), not a row here;
    // the cursor starts on the first setting, which a press leaves alone while it is greyed
    const ModView *view = st == 1 ? &page : lua;
    int shown = 0;
    if (view) {
        for (int i = 0; i < view->field_count; i++) shown += field_shown(*view, view->fields[i]);
    } else {
        shown = r->setting_count;   // the model's copies (greyed: set elsewhere)
    }
    // rows: the settings, a heading per section; at least four rows tall so the description pane reads
    const int rows = view ? view->field_count + view->section_count : r->setting_count;
    const float F = ImGui::GetFontSize(), rh = floorf(F * 2.2f) + px(5, scale);
    const float line = !r->on || stopped ? F * 1.6f * (stopped ? 2 : 1) : 0;
    const float h = fminf(fmaxf((float)rows, 4.0f) * rh + px(14, scale) + line + (st < 0 ? F * 3 : 0), px(2400, scale));
    if (st < 0) {   // refused: why, as the Mods tab says it
        char t[400];
        snprintf(t, sizeof t, "%s %s", menu_text(UI_MODS_SETTINGS_REFUSED), page.diagnostic);
        wrapped(t, IM_COL32(255, 140, 128, 255));
    }
    // over the rows, where the cursor starts; a plain "Saved" goes under them, so the rows don't move at the first change
    const bool saved = st == 1 && page.note_kind == MOD_NOTE_SAVED;
    if (st == 1 && !saved) save_note(page);
    g_has_rows = shown != 0;
    if (shown) g_focus_btn = false;   // the first row takes it
    if (!shown) {   // one line, without the two panes: with no row to describe, the right one would keep another page's text
        g_focus_new = false;
        const bool ask_script = st == 0 && (r->flags & CAT_F_LUA);
        wrapped(menu_text(ask_script ? (UiTextId)cat_lua_none_text(r->on, script != NULL, script ? script->status : 0, r->applies == CAT_APPLIES_RESTART) : UI_CAT_PAGE_NO_SETTINGS), kit::kDim);
        if (script && st == 0) lua_extras(*script, lua_state, scale);
        else if (script) script_notes(*script, lua_state);
        return;
    }
    ImGui::BeginChild("##settings", ImVec2(0, h), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar);
    opt_reserve_bottom(0);
    if (g_focus_new) {
        char k[CAT_ID + 8] = "";
        if (g_focus_key[0])
            snprintf(k, sizeof k, "%s%s", st == 1 || lua ? "mod:" : "cat:", g_focus_key);
        if (k[0]) opt_focus_key(k);
        else opt_focus_first();
        g_focus_new = false;
    }
    opt_begin("##catalog_page", scale);
    if (!r->on && view) {   // why every setting below is greyed, once (each row's description says it too)
        // the X button's cap, as the footer draws it, then the words
        const char *cap = g_pad ? "X" : "Space";
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float cw = look::cap(ImGui::GetWindowDrawList(), p.x, p.y + ImGui::GetFontSize() * 0.55f, cap, scale * 0.85f, cap[1] == 0);
        ImGui::SetCursorScreenPos(ImVec2(p.x + cw + ImGui::GetFontSize() * 0.3f, p.y));
        opt_text_raw(menu_text(UI_CAT_OFF_LINE));
    } else if (stopped && r->on) {   // a Lua mod that is on but whose script does not run: why its rows are greyed
        opt_text_raw(stopped);
    }
    if (st == 1) view_rows(r, page, false);
    else if (lua) view_rows(r, *lua, true, stopped);
    else copy_rows(row);
    opt_end();
    ImGui::EndChild();
    if (script && st == 0) lua_extras(*script, lua_state, scale);
    else if (script) script_notes(*script, lua_state);   // the page's own save note is said here, not the script's too
    if (saved) save_note(page);
}

// The owner the mod state keeps a mod's save data under: the "id" of its mod.json, which may differ from its folder's name
// (the row's id); our own features, which have no folder, keep theirs under the row's. "" with a mod.json that can't be used:
// such a mod keeps nothing, and another may have the folder's name as its id. Read when the page shows another mod or
// the rows are built again.
static const char *state_owner(const CatRow *r) {
    static char row_id[CAT_ID], owner[CAT_ID];
    static uint64_t gen;
    if (strcmp(row_id, r->id) || gen != cat_generation()) {
        static ModManifest m;   // large
        snprintf(row_id, sizeof row_id, "%s", r->id);
        gen = cat_generation();
        const int read = mod_manifest_look(r->id, &m);
        snprintf(owner, sizeof owner, "%s", read > 0 ? m.id : read ? "" : r->id);
        if (read > 0) mod_manifest_free(&m);
    }
    return owner;
}

static int forget_count(const CatRow *r) {
    static char last[CAT_ID];
    static int count;
    static double at = -10;
    const char *owner = state_owner(r);
    if (strcmp(last, owner) || ImGui::GetTime() - at > 1.0) {   // takes the state's lock: once a second
        snprintf(last, sizeof last, "%s", owner);
        count = mod_state_has(owner);
        at = ImGui::GetTime();
    }
    return count;
}

static void actions(const CatRow *r, float scale) {
    ImGui::Dummy(ImVec2(0, px(10, scale)));
    const bool has_tut = has_tutorial(r);
    if (has_tut) {   // a mod without a tutorial has no button for one
        if (kit::slant_button(menu_text(UI_CAT_PAGE_SHOW_ME), ImVec2(0, 0), scale)) show_me(r);
        take_cursor();
    }
    int forget_n = -1;   // -1: no Forget button
    bool forget_held = false;
    if (r->scope == CAT_SCOPE_SAVE || forget_count(r)) {
        if (has_tut) ImGui::SameLine(0, px(10, scale));
        const int n = forget_n = forget_count(r);
        forget_held = n && mod_state_needed(state_owner(r));   // its mark is among that data, and the save goes on needing the mod
        ImGui::BeginDisabled(!n || forget_held);
        if (kit::slant_button(menu_text(UI_CAT_PAGE_FORGET), ImVec2(0, 0), scale, true)) g_forget_ask = true;
        take_cursor();
        ImGui::EndDisabled();
        if ((!n || forget_held) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", menu_text(n ? UI_CAT_SN_FORGET : UI_CAT_PAGE_FORGET_NONE));
    }
    if (g_note[0] && ImGui::GetTime() < g_note_until) wrapped(g_note, kit::kHealthNote);
    if (forget_n == 0 || forget_held) wrapped(menu_text(forget_held ? UI_CAT_SN_FORGET : UI_CAT_PAGE_FORGET_NONE), kit::kDim);
}

void catalog_settings_confirm(const CatRow *r, float scale) {
    if (g_forget_ask) ImGui::OpenPopup("##cat_forget"), g_forget_ask = false;
    if (kit::box_begin("##cat_forget", 760, scale, kit::kBoxCaution)) {
        char t[300];
        snprintf(t, sizeof t, menu_text(UI_CAT_PAGE_FORGET_ASK), r->name);
        kit::centered(t, look::kText);
        ImGui::Spacing();
        kit::rule(scale);
        kit::centered(menu_text(UI_CAT_PAGE_FORGET_BODY), IM_COL32(194, 204, 217, 255));
        ImGui::Dummy(ImVec2(0, px(14, scale)));
        const bool yes = kit::choice(menu_text(UI_CAT_PAGE_FORGET_YES), scale, false, 320, true);
        ImGui::Dummy(ImVec2(0, px(4, scale)));
        const bool done = kit::choice(menu_text(UI_CAT_NO), scale, true, 320) || kit::cancelled();
        if (yes) {
            const int n = mod_rules_forget(state_owner(r));
            snprintf(t, sizeof t, menu_text(ui_plural_id(menu_lang(), n, UI_CAT_PAGE_FORGOT_ONE, UI_CAT_PAGE_FORGOT)), n);
            note(t);
        }
        if (yes || done) {
            rt_log("catalog: forget %s %s", r->id, yes ? "accepted" : "cancelled");
            ImGui::CloseCurrentPopup();
        }
        kit::box_end();
    }
}

void catalog_settings_body(int row, const CatRow *r, float scale) {
    if (in_parts(r) && (r->flags & CAT_F_AVAILABLE)) return parts_body(row, r, scale);   // not here: only what there is to download
    catalog_attention_page(row, scale);   // ui/catalog_attention.cpp: the quiet note, the acknowledgement
    if (in_parts(r)) parts_body(row, r, scale);
    else settings(row, r, scale);
    actions(r, scale);
    ImGui::Dummy(ImVec2(0, px(10, scale)));
}
