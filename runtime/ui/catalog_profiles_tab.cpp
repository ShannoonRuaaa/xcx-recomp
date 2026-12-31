// The mod catalog's Profiles tab (the model: mod_catalog_profiles.h): the player's profiles, as a strip of plates. No
// setups of ours: a set of mods we suggest is a collection. Under them, on the left the mods that are on in the one under
// the cursor or the mouse, by name; on the right what applying the picked one would change (cat_profile_diff, setting
// values as their option names); then Apply, "Save current as...", Rename, Delete and "Turn all mods off". A name has one
// profile: saving under one in use asks to replace it. The set code of the setup now stands at the top right.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"   // NavCursorVisible

#include "ui/catalog_kit.h"
#include "ui/catalog_saves.h"
#include "ui/catalog_tabs.h"
#include "ui/menu_look.h"

extern "C" {
#include "mod_catalog_job.h"
#include "mod_catalog_many.h"
#include "mod_catalog_profiles.h"
#include "mod_catalog_queue.h"
#include "mod_catalog_source.h"
#include "mod_catalog_text.h"
#include "mod_data_pages.h"
#include "mod_library.h"
#include "mod_page.h"
#include "mod_settings.h"
#include "mods.h"
#include "swkbd.h"
#include "test_hooks.h"
#include "ui_plural.h"
#include "ui_text.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void menu_text_begin(const char *prompt, const char *initial, int max_len, int min_len, uint32_t disabled, int digits_only);
int menu_text_poll(char *out, size_t cap);
}

static float px(float v, float scale) { return roundf(v * scale); }

static int g_last_frame = -10;
static char g_sel[CAT_ID];            // the profile shown, by id ("" = the first)
static bool g_place_cursor;    // the cursor goes to the picked plate (plates)
static bool g_back_to_sel;   // the cursor came into the strip on another plate: back to the picked one
static bool g_on_plate;      // the cursor is on the picked plate (A applies it)
static bool g_can_apply;     // the picked profile would change something

static CatDiff g_diff;
static CatGetMany g_get;     // what of it the library has: installed first
static char g_full[300], g_get_full[300];   // it would pass the most mods of game files, by itself or with those: the sentence
static char g_diff_of[CAT_ID];
static uint64_t g_diff_gen = ~0ull;
static CatDiff g_off_diff;   // what "Turn all mods off" would change
static uint64_t g_off_gen = ~0ull;
static uint64_t g_code_gen = ~0ull;   // the set code's (set_code_line)
static char g_hover[CAT_ID];   // the plate under the mouse, whose mods and changes the panes show; "" none
static CatDiff g_over;         // what that one would change, made when the mouse comes to it (over_diff); the picked one keeps g_diff
static char g_over_of[CAT_ID];
static uint64_t g_over_gen = ~0ull;
static char g_diff_shown[CAT_ID];   // whose changes the pane showed last: another one's start at the top
static bool g_scrolls;         // one of the panes is longer than its room

#define NOTE_MAX CAT_APPLY_SAID
static char g_note[NOTE_MAX];
static double g_note_until;

// popups and the menu's text entry
enum { BOX_NONE, BOX_APPLY, BOX_DELETE, BOX_NAME, BOX_ALL_OFF, BOX_REPLACE, BOX_NO_BEFORE };
static int g_want;                     // the box to open this frame
static char g_name[CAT_NAME];
static char g_rename[CAT_ID];         // the profile the name entry is for; "" = a new one ("Save current as...")
static char g_replace[CAT_ID];        // the profile that has the name just given
static bool g_pad;                    // names are typed on the pad's keyboard
static bool g_entry;                  // the text entry is open for a name

static void say(const char *t) {
    snprintf(g_note, sizeof g_note, "%s", t);
    g_note_until = ImGui::GetTime() + kit::read_secs(g_note, 5.0);
}

void profiles_tab_opened(void) {
    g_last_frame = -10, g_diff_gen = g_off_gen = g_code_gen = ~0ull, g_diff_of[0] = 0, g_note[0] = 0;
    g_back_to_sel = false, g_on_plate = false;
    cat_diff_free(&g_diff);
    cat_diff_free(&g_over), g_over_of[0] = 0;
    cat_diff_free(&g_off_diff);
}

bool profiles_tab_scrolls(void) { return g_scrolls; }

const char *profiles_tab_hint(void) { return menu_text(g_on_plate && g_can_apply ? UI_CAT_SETS_APPLY : UI_CAT_SETS_SELECT); }

// ---- the list

static const CatProfile *selected(void) {
    for (int i = 0; i < cat_profile_count(); i++)
        if (!strcmp(cat_profile(i)->id, g_sel)) return cat_profile(i);
    return cat_profile(0);
}

// ---- setting values as the player reads them

static const char *lang_now(void) {
    const char *l = menu_lang();
    return l && *l ? l : "en";
}

// Label of an enum option of a mod's page, in the menu language.
static void option_label(const char *mod, const ModField *f, int option, char *out, size_t cap) {
    char key[160];
    snprintf(key, sizeof key, "%s.%s", f->id, f->options[option].id);
    if (strcmp(lang_now(), "en") && mod_ui_text(mod, lang_now(), key, out, cap)) return;
    if (mod_ui_text(mod, "en", key, out, cap)) return;
    snprintf(out, cap, "%s", f->options[option].label);
}

// The text for a stored value of row's setting key: an option's name, On / Off, a number, else the value itself.
static void value_text(int row, const char *key, const char *stored, char *out, size_t cap) {
    const CatRow *r = cat_row(row);
    for (int i = 0; i < cat_setting_count(); i++) {
        const CatSetting *s = cat_setting(i);
        if (s->row == row && !strcmp(s->key, key) && !strcmp(s->stored, stored)) {
            snprintf(out, cap, "%s", s->value);
            return;
        }
    }
    snprintf(out, cap, "%s", stored[0] ? stored : "?");
    if (stored[0] && stored[1] == ':') {
        if (stored[0] == 'b') snprintf(out, cap, "%s", menu_text(!strcmp(stored + 2, "0") ? UI_MENU_OFF : UI_MENU_ON));
        else {
            // no label to find: the option's id as a word ("empty" -> "Empty")
            snprintf(out, cap, "%s", stored + 2);
            if (stored[0] == 'e') {
                for (char *c = out; *c; c++) *c = *c == '_' || *c == '-' ? ' ' : *c;
                if (out[0] >= 'a' && out[0] <= 'z') out[0] = (char)(out[0] - 'a' + 'A');
            }
            static ModView page;
            if (stored[0] == 'e' && r && cat_page(row, &page))
                for (int i = 0; i < page.field_count; i++) {
                    if (strcmp(page.fields[i].id, key)) continue;
                    for (int o = 0; o < page.fields[i].option_count; o++)
                        if (!strcmp(page.fields[i].options[o].id, stored + 2)) option_label(r->id, &page.fields[i], o, out, cap);
                }
        }
    }
}

// ---- writing the settings a profile sets

// A script mod that is off now, by this setup or before it: its script stops in the middle of the apply, and its page goes with it. What
// the page still takes may never be saved, so the value goes into the mod's file as well: it is the mod's when it is on again.
static bool script_off(int row) {
    const CatRow *r = cat_row(row);
    static ModView data;
    return (r->flags & CAT_F_LUA) && !(r->flags & CAT_F_PARTS) && !r->on && mod_data_page(r->id, &data) != 1;
}
static bool set_on_page(const CatSettingChange *c);
static bool write_setting(const CatSettingChange *c, CatApplyResult *res) {
    const int row = cat_find(c->mod);
    if (row < 0) return false;
    if (!script_off(row)) return set_on_page(c);
    const bool page = set_on_page(c);   // it may run until the game ends: then its page has the value too
    const ModStoredValue v = {c->key, c->value};
    if (mod_settings_put(c->mod, &v, 1) != 0) return false;
    rt_log("catalog: %s.%s saved for when the mod is on again (%s)", c->mod, c->key, page ? "its page took it too" : "its page is gone");
    cat_apply_kept_off(res, cat_row(row)->name);
    return true;
}

// Turns one part of a library entry on or off, as its setting's value says.
static bool set_part(int row, const char *key, const char *value) {
    if (strcmp(value, "b:0") && strcmp(value, "b:1")) return false;
    for (int i = 0; i < cat_setting_count(); i++)
        if (cat_setting(i)->row == row && !strcmp(cat_setting(i)->key, key)) return cat_set_on_part(i, value[2] == '1') == 0;
    return false;
}

static bool set_on_page(const CatSettingChange *c) {
    const int row = cat_find(c->mod);
    if (row < 0) return false;
    if (cat_row(row)->flags & CAT_F_PARTS)   // a library entry in parts: its settings are the parts (cat_set_part)
        return set_part(row, c->key, c->value);
    static ModView page;
    if (strlen(c->value) < 2 || c->value[1] != ':' || !cat_page(row, &page)) return false;
    for (int i = 0; i < page.field_count; i++) {
        const ModField *f = &page.fields[i];
        if (strcmp(f->id, c->key)) continue;
        int value = atoi(c->value + 2);
        if (c->value[0] == 'e') {
            value = -1;
            for (int o = 0; o < f->option_count; o++)
                if (!strcmp(f->options[o].id, c->value + 2)) value = o;
            if (value < 0) return false;
        }
        static ModView data;
        if (mod_data_page(c->mod, &data) == 1) return mod_data_page_set(c->mod, c->key, value, 0) != 0;   // written once for all of them (apply_with)
        static ModSnapshot snap;
        mod_ui_snapshot(&snap);
        ModAction a = {};
        a.generation = snap.generation, a.type = f->type, a.value = value;
        snprintf(a.mod, sizeof a.mod, "%s", c->mod);
        snprintf(a.field, sizeof a.field, "%s", c->key);
        return rt_mods_set(&a) != 0;   // no settings page of a script need be open here
    }
    return false;
}

// get: what is installed for it, NULL nothing.
static int apply_with(const CatProfile *p, const char *name, const CatGetMany *get, char *msg, size_t cap) {
    CatApplyResult res;
    if (!cat_profile_apply_but(p, get ? get->id : NULL, get ? get->n : 0, &res)) {
        snprintf(msg, cap, "%s", menu_text(UI_CAT_SETS_APPLY_FAILED));
        return -1;
    }
    const int ended = cat_queue_end_setup();   // what an earlier setup still waits for, before this one's
    int failed = res.failed + cat_profile_files_back(p, 1);
    for (int i = 0; i < res.count; i++) {
        const int row = cat_find(res.s[i].mod);
        (void)modlib_refusal();
        if (write_setting(&res.s[i], &res)) continue;
        if (row >= 0) {   // a part that the library refused: "entry: part"
            char called[sizeof res.why_name];
            snprintf(called, sizeof called, "%s", cat_row(row)->name);
            for (int s = 0; cat_row(row)->flags & CAT_F_PARTS && s < cat_setting_count(); s++)
                if (cat_setting(s)->row == row && !strcmp(cat_setting(s)->key, res.s[i].key))
                    snprintf(called, sizeof called, "%s: %s", cat_row(row)->name, cat_setting(s)->label);
            cat_apply_refused(&res, called);
        }
        rt_log("catalog: setting not written: %s.%s = %s (the mod is %s)", res.s[i].mod, res.s[i].key, res.s[i].value, row < 0 ? "gone" : cat_row(row)->on ? "on" : "off");
        failed++;
    }
    const int off = cat_profile_off_again(&res);   // the parts they need were refused just now
    failed += off;
    for (int i = 0; off && i < res.count; i++) {   // the settings of a script among them: its page may be gone before it saves them
        const int row = cat_find(res.s[i].mod);
        const ModStoredValue v = {res.s[i].key, res.s[i].value};
        if (row >= 0 && script_off(row)) mod_settings_put(res.s[i].mod, &v, 1);
    }
    mod_data_pages_flush();
    failed += cat_profile_files_back(p, 0);
    if (!cat_profile_apply_order(p)) failed++;   // last: the parts the settings turned on are in the list now
    if (get) rt_log("catalog: %d installs for the setup", cat_get_many_add_setup(get, p));   // planned on the mods as they are now
    rt_log("catalog: profile %s applied (%d on, %d off, %d settings, %d for the next start, %d failed)",
           p->id[0] ? p->id : name, res.turned_on, res.turned_off, res.count, res.later, failed);
    cat_apply_message(&res, name, failed, msg, cap);
    if (res.why) {   // as the window says it for one switch
        const size_t k = strlen(msg);
        char reason[300], t[NOTE_MAX];
        cat_why_text(res.why, CAT_JOB_NONE, "", reason, sizeof reason);
        snprintf(t, sizeof t, menu_text(UI_CAT_REFUSED), res.why_name, reason);
        if (k + strlen(t) + 2 < cap) snprintf(msg + k, cap - k, " %s", t);
    }
    if (ended && !get) {   // else the strip shows this setup's
        const size_t k = strlen(msg);
        char t[160];
        snprintf(t, sizeof t, menu_text(UI_CAT_SETS_ENDED), ended);
        if (k + strlen(t) + 1 < cap) snprintf(msg + k, cap - k, " %s", t);
    }
    cat_apply_result_free(&res);
    g_diff_gen = g_code_gen = ~0ull;   // settings files written for the next start are no change of the catalog's
    return failed;
}

// What waits for the answer when the setup as it is now can't be kept.
static struct { CatProfile p; char called[CAT_NAME]; bool install; CatGetMany get; } g_held;

// p applied, kept: with the way back saved.
static void apply_held(bool kept) {
    char t[NOTE_MAX];
    const int failed = apply_with(&g_held.p, g_held.called, g_held.install ? &g_held.get : NULL, t, sizeof t);
    if (kept && failed >= 0) {
        const int there = cat_profile_kept();
        rt_log("catalog: setup kept as %s: %d", CATP_BEFORE_ID, there);
        const size_t k = strlen(t);
        if (!there) snprintf(t + k, sizeof t - k, " %s", menu_text(UI_CAT_SETS_NOT_KEPT));
    }
    cat_profile_free(&g_held.p);
    say(t);
}

// called: what the messages and the kept "Before <called>" call it. install: with what the library has for it.
static void apply_profile(const CatProfile *p, const char *called, bool install) {
    char name[CAT_NAME], note[CAT_LINE];
    cat_profile_free(&g_held.p);
    if (!cat_profile_copy(p, &g_held.p)) return say(menu_text(UI_CAT_SETS_APPLY_FAILED));   // a copy: saving reloads the list p is in
    snprintf(g_held.called, sizeof g_held.called, "%s", called);
    g_held.install = install, g_held.get = g_get;
    p = &g_held.p, called = g_held.called;
    // The setup as it is now is kept first as the one rolling "Before <profile>", so the apply has a way back. Applying
    // that one keeps it too, in the same place: the two swap, and applying it again returns.
    CatProfile before = {};
    cat_profile_before_texts(p->id, called, name, sizeof name, note, sizeof note);
    mod_data_pages_flush();
    if (cat_profile_before(&before, name, p) && cat_profile_keep_first(&before, note, p)) return apply_held(true);
    rt_log("catalog: the setup now can't be kept; nothing applied yet");
    g_want = BOX_NO_BEFORE;
}

// ---- save

// replace: the profile to write over ("" = a new one); its note stays.
static void save_as(const char *name, const char *replace) {
    char t[320];
    CatProfile p = {};
    if (!cat_profile_from_rows(&p, name)) return say(menu_text(UI_CAT_SETS_SAVE_FAILED));
    const CatProfile *old = replace[0] ? cat_profile(cat_profile_find(replace)) : NULL;
    if (old) {
        snprintf(p.id, sizeof p.id, "%s", old->id);
        snprintf(p.note, sizeof p.note, "%s", old->note);
    }
    if (!name[0] || !cat_profile_save(&p)) {
        cat_profile_free(&p);
        return say(menu_text(UI_CAT_SETS_SAVE_FAILED));
    }
    snprintf(t, sizeof t, menu_text(UI_CAT_SETS_SAVED), name);
    say(t);
    rt_log("catalog: profile saved as %s", p.id);
    snprintf(g_sel, sizeof g_sel, "%s", p.id);
    cat_profile_free(&p);
    g_diff_gen = ~0ull;
}

static void rename_to(const char *name) {
    char t[320];
    const int done = cat_profile_rename(g_rename, name);
    rt_log("catalog: profile %s renamed: %d", g_rename, done);
    snprintf(t, sizeof t, menu_text(done == CATP_RENAME_OK ? UI_CAT_ORDER_RENAMED : done == CATP_RENAME_USED ? UI_CAT_ORDER_NAME_USED
                                                                                 : UI_CAT_ORDER_RENAME_FAILED), name);
    say(t);
    g_diff_gen = ~0ull;
}

// What the name entry gave: for the profile being renamed, else for the setup to save, asking first when it is in use.
static void named(void) {
    if (!cat_name_trim(g_name)) return;   // the messages say it as it is kept
    if (g_rename[0]) return rename_to(g_name);
    const int used = cat_profile_find_name(g_name);
    if (used < 0 && cat_profiles_full()) {
        char t[160];
        snprintf(t, sizeof t, menu_text(UI_CAT_SETS_FULL), CATP_MAX);
        return say(t);
    }
    if (used < 0) return save_as(g_name, "");
    snprintf(g_replace, sizeof g_replace, "%s", cat_profile(used)->id);
    g_want = BOX_REPLACE;
}

static void ask_name(void) {
    if (!g_pad) {
        g_want = BOX_NAME;
        return;
    }
    g_entry = true;
    menu_text_begin(menu_text(UI_CAT_SETS_NAME_PROMPT), g_name, 40, 1, 0, 0);
}

void profiles_tab_text_poll(void) {
    if (!g_entry) return;
    static char buf[KB_LIMIT * 3 + 1];
    const int a = menu_text_poll(buf, sizeof buf);
    if (!a) return;
    g_entry = false;
    if (a < 0 || !buf[0]) return;
    cat_text_copy(g_name, sizeof g_name, buf);   // whole characters
    named();
}

// ---- the plates

static bool changes_here(void) {
    return cat_diff_count(&g_diff, CATD_TURN_ON) || cat_diff_count(&g_diff, CATD_TURN_OFF) || cat_diff_count(&g_diff, CATD_SETTING) ||
           cat_diff_count(&g_diff, CATD_SETTING_LATER) || cat_diff_count(&g_diff, CATD_SETTING_START) || cat_diff_count(&g_diff, CATD_ORDER);
}
static bool has_changes(void) { return changes_here() || g_get.n; }

static void draw_plate(ImDrawList *dl, const CatProfile *p, ImVec2 a, ImVec2 b, float scale, bool sel, bool hov) {
    const float cut = px(12, scale), F = ImGui::GetFontSize(), x = a.x + px(14, scale), w = b.x - a.x - px(28, scale);
    look::plate(dl, a, b, cut, sel ? look::kCursor : hov ? look::kPlateHover : look::kPlate);
    ImFont *f = ImGui::GetFont();
    dl->PushClipRect(a, b, true);
    kit::fit_text(dl, f, F, ImVec2(x, a.y + px(10, scale)), look::kText, p->name, w);
    const char *note = p->note;
    const float fs = F * 0.76f, ny = a.y + px(10, scale) + F + px(4, scale);
    dl->PushClipRect(ImVec2(x, ny), ImVec2(x + w, ny + fs * 2.4f), true);
    dl->AddText(f, fs, ImVec2(x, ny), kit::kDim, note, NULL, w);
    dl->PopClipRect();
    char count[96];
    int mods = 0;
    for (int i = 0; i < p->mod_count; i++) mods += p->mods[i].on;
    snprintf(count, sizeof count, menu_text(UI_CAT_SETS_MODS), mods);
    dl->AddText(f, fs, ImVec2(x, b.y - px(10, scale) - fs), look::kLabel, count);
    const char *tag = p->saved[0] ? p->saved : NULL;
    if (tag) dl->AddText(f, fs, ImVec2(b.x - px(14, scale) - f->CalcTextSizeA(fs, FLT_MAX, 0, tag).x, b.y - px(10, scale) - fs),
                         kit::kDim, tag);
    dl->PopClipRect();
    if (sel) look::rim(dl, a, b, cut, look::kRim, 2.0f * scale);
}

// One row that scrolls sideways: left and right pick, down leaves the strip with the pick unchanged.
static void plates(float scale) {
    const float gap = px(10, scale), h = px(124, scale);   // room for a two-line note above the "Mods: n" line
    const float avail = ImGui::GetContentRegionAvail().x;
    const float minw = px(280, scale);
    const int n = cat_profile_count();
    int cols = avail >= minw ? (int)((avail + gap) / (minw + gap)) : 1;
    if (cols > 5) cols = 5;
    const float w = floorf((avail - gap * (cols - 1)) / cols);
    ImGui::BeginChild("##plates", ImVec2(0, h + (n > cols ? ImGui::GetStyle().ScrollbarSize + px(4, scale) : 0)),
                      ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_HorizontalScrollbar);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    // a box has the cursor (one may open as the text entry closes, while the cursor comes back to this strip): it stays there
    const bool boxed = g_want || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    if (g_back_to_sel && !boxed) g_back_to_sel = false, g_place_cursor = true;
    const bool was_on = g_on_plate;
    g_on_plate = false;
    static int placed;   // frames the cursor was set for
    bool any = false;
    g_hover[0] = 0;
    for (int i = 0; i < n; i++) {
        const CatProfile *p = cat_profile(i);
        const ImVec2 a(o.x + i * (w + gap), o.y);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(i);
        ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
        bool picked = !strcmp(p->id, g_sel) || (!g_sel[0] && i == 0);
        char label[192];
        snprintf(label, sizeof label, "%s###plate", p->name);
        const bool pressed = ImGui::InvisibleButton(label, ImVec2(w, h), ImGuiButtonFlags_EnableNav);
        ImGui::PopStyleColor();
        const bool cursor = ImGui::IsItemFocused() && GImGui->NavCursorVisible;
        // set for a few frames, as ui/catalog_kit.cpp pick_list does: a box that closes gives the cursor back to the
        // button that opened it, which may be greyed by now
        if (g_place_cursor && picked && !boxed) {
            ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
            ImGui::SetNavCursorVisible(true);
            any = true;
        }
        // the cursor picks the profile it moves to inside the strip; coming in from below, it goes to the pick
        if (pressed && !cursor) picked = true;   // a click
        else if (cursor && !g_place_cursor) {
            if (picked || was_on) picked = true;
            else g_back_to_sel = true;
        }
        if (picked && (pressed || cursor)) {
            snprintf(g_sel, sizeof g_sel, "%s", p->id);
            g_on_plate = cursor;
            // A on the picked plate asks to apply it, as A on a collection does
            if (pressed && cursor && was_on && !strcmp(g_diff_of, g_sel) && has_changes()) g_want = BOX_APPLY;
        }
        const bool hov = ImGui::IsItemHovered();
        if (hov) snprintf(g_hover, sizeof g_hover, "%s", p->id);
        ImGui::PopID();
        draw_plate(dl, p, a, ImVec2(a.x + w, a.y + h), scale, !strcmp(p->id, g_sel), hov);
    }
    if (!boxed && (!g_place_cursor || !any || ++placed >= 4)) g_place_cursor = false, placed = 0;
    ImGui::SetCursorScreenPos(ImVec2(o.x + n * (w + gap) - gap, o.y));
    ImGui::Dummy(ImVec2(0, h));
    ImGui::EndChild();
}

// ---- the diff

// One line, wrapped to the column; a nav item (so the pad can scroll through a long list).
static void diff_line(const char *text, ImU32 col, float scale, int id) {
    const float w = ImGui::GetContentRegionAvail().x - px(8, scale);
    const ImVec2 ts = ImGui::CalcTextSize(text, NULL, false, w - px(16, scale));
    const float h = ts.y + px(6, scale);
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
    ImGui::PushID(id);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    ImGui::InvisibleButton("##line", ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    ImGui::PopID();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (ImGui::IsItemFocused() && GImGui->NavCursorVisible) look::row_plate(dl, a, b, px(6, scale), scale, true, false);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(a.x + px(8, scale), a.y + px(3, scale)), col, text, NULL, w - px(16, scale));
}

// A mod that is on and one whose script reads its settings as it starts: to the player both are settings that change now.
static int count_kind(int k, const CatDiff *d = &g_diff) { return cat_diff_count(d, k) + (k == CATD_SETTING ? cat_diff_count(d, CATD_SETTING_START) : 0); }

static void diff_group(const CatDiff *d, int kind, float scale, int *id) {
    if (!count_kind(kind, d)) return;
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(look::kLabel), "%s", menu_text(cat_diff_heading(kind)));
    for (int i = 0; i < d->count; i++) {
        const CatDiffEntry *e = &d->e[i];
        if (e->kind != kind && !(kind == CATD_SETTING && e->kind == CATD_SETTING_START)) continue;
        char line[640];
        if (e->kind == CATD_SETTING) {
            char from[CAT_LABEL], to[CAT_LABEL];
            value_text(e->row, e->key, e->from, from, sizeof from);
            value_text(e->row, e->key, e->to, to, sizeof to);
            // a setting named as its mod ("Night Sky: Night Sky") is shown once
            if (!strcmp(e->name, e->label)) snprintf(line, sizeof line, "%s: %s -> %s", e->name, from, to);
            else snprintf(line, sizeof line, "%s: %s: %s -> %s", e->name, e->label, from, to);
        } else if (e->kind == CATD_SETTING_LATER || e->kind == CATD_SETTING_START) {   // the same, with "default" and no value yet
            CatDiffEntry shown = *e;
            if (e->from[0]) value_text(e->row, e->key, e->from, shown.from, sizeof shown.from);
            if (e->to[0]) value_text(e->row, e->key, e->to, shown.to, sizeof shown.to);
            cat_diff_line(&shown, line, sizeof line);
        } else {
            cat_diff_line(e, line, sizeof line);
            const size_t k = strlen(line);
            if (kind == CATD_INSTALL && cattab::runs_script(e->row)) snprintf(line + k, sizeof line - k, "  (%s)", menu_text(UI_CAT_SETS_RUNS_SCRIPT));
        }
        diff_line(line, kind == CATD_BLOCKED ? kit::kHealthBlocked : kind == CATD_NOT_INSTALLED ? look::kDisabled : look::kText,
                  scale, (*id)++);
    }
    ImGui::Dummy(ImVec2(0, px(8, scale)));
}

// The right stick and Page Up / Down scroll both panes, each to its own end. Called inside each.
static void scroll_pane(void) {
    if (ImGui::GetScrollMaxY() <= 0) return;
    g_scrolls = true;
    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;
    const float stick = ImGui::GetKeyData(ImGuiKey_GamepadRStickDown)->AnalogValue - ImGui::GetKeyData(ImGuiKey_GamepadRStickUp)->AnalogValue;
    float by = fabsf(stick) > 0.15f ? stick * ImGui::GetIO().DeltaTime * 1400.0f : 0;
    const float page = ImGui::GetWindowHeight() * 0.85f;
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown, true)) by += page;
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp, true)) by -= page;
    if (by) ImGui::SetScrollY(ImGui::GetScrollY() + by);
    // they scroll the panes only: Dear ImGui would move the cursor by a page as well
    const ImGuiID owner = ImHashStr("##profile_panes");
    ImGui::SetKeyOwner(ImGuiKey_PageDown, owner);
    ImGui::SetKeyOwner(ImGuiKey_PageUp, owner);
}

// ---- the profile's mods

struct OnMod { char name[CAT_NAME * 2 + 24]; bool here; };
static int by_name(const void *a, const void *b) { return ImStricmp(((const OnMod *)b)->name, ((const OnMod *)a)->name); }   // whose sign is the other way around

// The mods that are on in p, by name, in the menu's language; one that is no longer installed says so.
static void mods_panel(const CatProfile *p, float scale, ImVec2 size) {
    static OnMod mods[CAT_MODS_MAX];
    static char last[CAT_ID];
    int n = 0;
    for (int i = 0; i < p->mod_count && n < CAT_MODS_MAX; i++) {
        if (!p->mods[i].on) continue;
        OnMod *m = &mods[n++];
        char name[CAT_NAME * 2];
        if (!cat_mod_name(p->mods[i].id, name, sizeof name)) snprintf(name, sizeof name, "%s", p->mods[i].id);
        m->here = cat_find_installed(p->mods[i].id) >= 0;
        if (m->here) snprintf(m->name, sizeof m->name, "%s", name);
        else snprintf(m->name, sizeof m->name, menu_text(UI_CAT_SETUP_NOT_INSTALLED_ID), name);
    }
    qsort(mods, n, sizeof *mods, by_name);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(20 / 255.0f, 25 / 255.0f, 37 / 255.0f, 0.9f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(14, scale), px(10, scale)));
    ImGui::BeginChild("##mods", size, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoNav);
    char head[CAT_NAME + 80];
    snprintf(head, sizeof head, menu_text(UI_CAT_SETS_ON_IN), p->name, n);
    kit::fit_text(ImGui::GetWindowDrawList(), ImGui::GetFont(), ImGui::GetFontSize(), ImGui::GetCursorScreenPos(), look::kLabel, head,
                  ImGui::GetContentRegionAvail().x);
    ImGui::Dummy(ImVec2(0, ImGui::GetTextLineHeight()));
    ImGui::Dummy(ImVec2(0, px(2, scale)));
    if (strcmp(last, p->id)) snprintf(last, sizeof last, "%s", p->id), ImGui::SetNextWindowScroll(ImVec2(0, 0));
    ImGui::BeginChild("##names", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoNav);
    ImGui::PopStyleVar();
    if (!n) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kit::kDim), "%s", menu_text(UI_CAT_SETS_NONE_ON));
        ImGui::PopTextWrapPos();
    }
    for (int i = 0; i < n; i++) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(mods[i].here ? look::kText : look::kDisabled), "%s", mods[i].name);
        ImGui::PopTextWrapPos();
    }
    scroll_pane();
    ImGui::EndChild();
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// What applying p would change: d.
static void diff_panel(const CatProfile *p, const CatDiff *d, float scale, float height) {
    enum { GROUPS = 5 };
    static const int kColumns[3][GROUPS] = {
        {CATD_BLOCKED, CATD_INSTALL, CATD_TURN_ON, -1, -1},
        {CATD_TURN_OFF, CATD_SETTING, CATD_SETTING_LATER, -1, -1},
        {CATD_ORDER, CATD_NEXT_LOAD, CATD_NEXT_START, CATD_NOT_INSTALLED, CATD_OTHER_VERSION},
    };
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(20 / 255.0f, 25 / 255.0f, 37 / 255.0f, 0.9f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(14, scale), px(10, scale)));
    if (strcmp(g_diff_shown, p->id)) snprintf(g_diff_shown, sizeof g_diff_shown, "%s", p->id), ImGui::SetNextWindowScroll(ImVec2(0, 0));
    ImGui::BeginChild("##diff", ImVec2(0, height), ImGuiChildFlags_NavFlattened | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    if (!d->count) {
        ImGui::Dummy(ImVec2(0, px(20, scale)));
        kit::centered(menu_text(UI_CAT_SETS_SAME), kit::kDim);
    } else {
        char head[CAT_NAME + 80];
        snprintf(head, sizeof head, menu_text(UI_CAT_SETS_CHANGES), p->name);
        kit::fit_text(ImGui::GetWindowDrawList(), ImGui::GetFont(), ImGui::GetFontSize(), ImGui::GetCursorScreenPos(), kit::kDim, head,
                      ImGui::GetContentRegionAvail().x);
        ImGui::Dummy(ImVec2(0, ImGui::GetTextLineHeight()));
        ImGui::Dummy(ImVec2(0, px(2, scale)));
        int cols = 0;   // two at least: a single short group is no full-width line
        for (int c = 0; c < 3; c++) {
            int lines = 0;
            for (int k = 0; k < GROUPS; k++)
                if (kColumns[c][k] >= 0) lines += count_kind(kColumns[c][k], d);
            cols += lines > 0;
        }
        if (cols < 2) cols = 2;
        const float gap = px(14, scale), w = floorf((ImGui::GetContentRegionAvail().x - gap * (cols - 1)) / cols);
        int id = 0;
        for (int c = 0, drawn = 0; c < 3; c++) {
            int lines = 0;
            for (int k = 0; k < GROUPS; k++)
                if (kColumns[c][k] >= 0) lines += count_kind(kColumns[c][k], d);
            if (!lines) continue;   // an empty column leaves no hole
            if (drawn++) ImGui::SameLine(0, gap);
            ImGui::BeginChild(ImGui::GetID(c == 0 ? "##d0" : c == 1 ? "##d1" : "##d2"), ImVec2(w, 0),
                              ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_NavFlattened);
            for (int k = 0; k < GROUPS; k++)
                if (kColumns[c][k] >= 0) diff_group(d, kColumns[c][k], scale, &id);
            ImGui::EndChild();
        }
    }
    scroll_pane();
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// ---- the boxes

// The mods of a kind under its heading: names, or a line each with why it can't be fetched. As many as leave the answers on screen.
static void list_kind(int kind, bool lines, ImU32 col) {
    const int all = count_kind(kind), most = lines ? 5 : 12;
    if (!all) return;
    kit::centered(menu_text(cat_diff_heading(kind)), look::kLabel);
    char names[12 * (CAT_NAME + 2)] = "", line[sizeof names + 32];
    int n = 0;
    for (int i = 0; i < g_diff.count && n < most; i++) {
        const CatDiffEntry *e = &g_diff.e[i];
        if (e->kind != kind) continue;
        const size_t k = strlen(names);
        if (lines) cat_diff_line(e, line, sizeof line), kit::centered(line, col);
        else snprintf(names + k, sizeof names - k, "%s%s", n ? ", " : "", e->name);
        n++;
    }
    if (all > n) snprintf(line, sizeof line, menu_text(UI_CAT_SETUP_MORE), lines ? "..." : names, all - n);
    else snprintf(line, sizeof line, "%s", names);
    if (line[0] && (!lines || all > n)) kit::centered(line, col);
}

static void boxes(float scale) {
    static const char *const kIds[] = {"", "##cat_apply", "##cat_delete", "##cat_name", "##cat_alloff", "##cat_replace", "##cat_nobefore"};
    if (g_want) ImGui::OpenPopup(kIds[g_want]), g_want = BOX_NONE;
    const CatProfile *p = selected();
    char t[320];
    if (kit::box_begin(kIds[BOX_APPLY], 860, scale)) {
        const bool opened = ImGui::IsWindowAppearing();
        bool done = kit::cancelled(), yes = false, install = false;
        char more[768];
        if (p) {
            snprintf(t, sizeof t, menu_text(UI_CAT_SETS_APPLY_ASK), p->name);
            kit::centered(t, look::kText);
            kit::rule(scale);
            if (g_get.n) {
                list_kind(CATD_INSTALL, false, look::kText);
                char num[24];
                if (g_get.bytes) snprintf(t, sizeof t, menu_text(UI_CAT_QUEUE_IN_ALL), kit::megabytes(g_get.bytes, num)), kit::centered(t, kit::kDim);
                ImGui::Spacing();
            }
            const int kinds[] = {CATD_TURN_ON, CATD_TURN_OFF, CATD_SETTING, CATD_SETTING_LATER, CATD_NEXT_LOAD, CATD_NEXT_START, CATD_OTHER_VERSION};
            for (int k : kinds)
                if (count_kind(k)) {
                    snprintf(t, sizeof t, "%s: %d", menu_text(cat_diff_heading(k)), count_kind(k));
                    kit::centered(t, k == CATD_OTHER_VERSION ? look::kDisabled : look::kText);
                }
            static int rows[CAT_MODS_MAX + CAT_MANY_COMES];
            char needed[640] = "";
            int n = 0;
            for (int i = 0; i < g_diff.count; i++) {
                const CatDiffEntry *e = &g_diff.e[i];
                if ((e->kind == CATD_TURN_ON || e->kind == CATD_INSTALL) && n < (int)(sizeof rows / sizeof *rows)) rows[n++] = e->row;
                const size_t k = strlen(needed);
                if (e->kind == CATD_TURN_ON && e->to[0]) snprintf(needed + k, sizeof needed - k, "%s%s", k ? ", " : ": ", e->name);
            }
            if (needed[0]) snprintf(more, sizeof more, "%s%s", menu_text(UI_CAT_ALSO_ON), needed), kit::centered(more, look::kText);   // not in the setup
            cattab::scripts(rows, n);
            if (count_kind(CATD_ORDER)) kit::centered(menu_text(UI_CAT_SETS_ORDER_NEXT), look::kText);
            ImGui::Spacing();
            list_kind(CATD_BLOCKED, true, kit::kHealthBlocked);
            list_kind(CATD_NOT_INSTALLED, true, look::kDisabled);
            if (count_kind(CATD_BLOCKED) || count_kind(CATD_NOT_INSTALLED)) ImGui::Spacing();
            kit::centered(menu_text(UI_CAT_SETS_APPLY_NOTE), kit::kDim);
            char name[CAT_NAME], note[CAT_LINE];
            cat_profile_before_texts(p->id, p->name, name, sizeof name, note, sizeof note);
            snprintf(t, sizeof t, menu_text(UI_CAT_SETUP_APPLY_KEPT), name);
            kit::centered(t, kit::kDim);
            CatSavesAsk saves;
            cat_saves_ask_diff(&g_diff, &saves);
            if (saves.says_count || saves.saves) ImGui::Spacing(), catsaves::ask_body(saves, -1, scale);
            if (g_full[0]) ImGui::Spacing(), kit::centered(g_full, kit::kHealthBlocked);   // none of it, rather than as many as fit
            else if (g_get_full[0]) ImGui::Spacing(), kit::centered(g_get_full, kit::kHealthNote);   // the ones that are here do fit
            ImGui::Dummy(ImVec2(0, px(14, scale)));
            const bool gets = g_get.n && !g_full[0] && !g_get_full[0], here = !g_full[0] && (changes_here() || !g_get.n);
            // rows built again under the box may change the answers: the cursor goes to the one that changes nothing then
            static int answers;
            const int now = gets * 2 + here;
            const bool moved = !opened && answers != now;
            answers = now;
            // with saves at stake it starts there too
            if (gets) {
                install = kit::choice(menu_text(UI_CAT_QUEUE_YES_ON), scale, !saves.saves);
                ImGui::Dummy(ImVec2(0, px(4, scale)));
            }
            if (here) {
                yes = kit::choice(menu_text(g_get.n ? UI_CAT_QUEUE_COLL_HERE : UI_CAT_YES), scale, !gets && !saves.saves);
                ImGui::Dummy(ImVec2(0, px(4, scale)));
            }
            done |= kit::choice(menu_text(now ? UI_CAT_NO : UI_CAT_OK), scale, !now || saves.saves > 0);
            catsaves::wary_cursor(saves);
            if (moved) ImGui::SetKeyboardFocusHere(-1);
        } else done = true;
        if ((yes || install) && p) apply_profile(p, p->name, install), g_place_cursor = true;   // Apply is greyed after it
        if (yes || install || done) ImGui::CloseCurrentPopup();
        kit::box_end();
    }
    if (kit::box_begin(kIds[BOX_ALL_OFF], 860, scale)) {
        kit::centered(menu_text(UI_CAT_SETS_ALL_OFF_ASK), look::kText);
        kit::rule(scale);
        enum { NAMED = 12 };   // more would push the answers off the screen
        char names[NAMED * (CAT_NAME + 2)] = "", more[sizeof names + 32];
        const int off = cat_diff_count(&g_off_diff, CATD_TURN_OFF);
        int named = 0;
        for (int i = 0; i < g_off_diff.count && named < NAMED; i++)
            if (g_off_diff.e[i].kind == CATD_TURN_OFF) {
                const size_t n = strlen(names);
                snprintf(names + n, sizeof names - n, "%s%s", named++ ? ", " : "", g_off_diff.e[i].name);
            }
        snprintf(t, sizeof t, "%s: %d", menu_text(UI_CAT_PLAN_DIFF_OFF), off);
        kit::centered(t, look::kText);
        if (off > named) snprintf(more, sizeof more, menu_text(UI_CAT_SETUP_MORE), names, off - named);
        kit::centered(off > named ? more : names, look::kText);
        const int waits[] = {CATD_NEXT_LOAD, CATD_NEXT_START};
        for (int k : waits)
            if (cat_diff_count(&g_off_diff, k)) {
                snprintf(t, sizeof t, "%s: %d", menu_text(cat_diff_heading(k)), cat_diff_count(&g_off_diff, k));
                kit::centered(t, look::kText);
            }
        ImGui::Spacing();
        kit::centered(menu_text(UI_CAT_SETS_ALL_OFF_NOTE), kit::kDim);
        char name[CAT_NAME];
        snprintf(name, sizeof name, menu_text(UI_CAT_SETUP_BEFORE), menu_text(UI_CAT_SETS_ALL_OFF_NAME));
        snprintf(t, sizeof t, menu_text(UI_CAT_SETUP_APPLY_KEPT), name);
        kit::centered(t, kit::kDim);
        CatSavesAsk saves;
        cat_saves_ask_diff(&g_off_diff, &saves);
        if (saves.says_count || saves.saves) ImGui::Spacing(), catsaves::ask_body(saves, -1, scale);
        ImGui::Dummy(ImVec2(0, px(14, scale)));
        const bool yes = kit::choice(menu_text(UI_CAT_YES), scale, !saves.saves);
        ImGui::Dummy(ImVec2(0, px(4, scale)));
        const bool cancel = kit::choice(menu_text(UI_CAT_NO), scale, saves.saves > 0), no = cancel || kit::cancelled();
        catsaves::wary_cursor(saves);
        if (yes) {
            const CatProfile none = {};   // a profile that lists nothing: every mod off, their settings kept
            apply_profile(&none, menu_text(UI_CAT_SETS_ALL_OFF_NAME), false);
            if (g_want != BOX_NO_BEFORE) snprintf(g_sel, sizeof g_sel, "%s", CATP_BEFORE_ID);   // the way back, under the cursor
            g_place_cursor = true;
        }
        if (yes || no) ImGui::CloseCurrentPopup();
        kit::box_end();
    }
    if (kit::box_begin(kIds[BOX_NO_BEFORE], 860, scale)) {
        kit::centered(menu_text(UI_CAT_SETS_NO_BEFORE), look::kText);
        ImGui::Dummy(ImVec2(0, px(14, scale)));
        const bool yes = kit::choice(menu_text(UI_CAT_SETS_NO_BEFORE_YES), scale, false);
        ImGui::Dummy(ImVec2(0, px(4, scale)));
        const bool no = kit::choice(menu_text(UI_CAT_NO), scale, true) || kit::cancelled();
        if (yes) apply_held(false);
        if (yes || no) cat_profile_free(&g_held.p), ImGui::CloseCurrentPopup();
        kit::box_end();
    }
    if (kit::box_begin(kIds[BOX_DELETE], 760, scale)) {
        bool done = kit::cancelled(), yes = false;
        if (p) {
            snprintf(t, sizeof t, menu_text(UI_CAT_SETS_DELETE_ASK), p->name);
            kit::centered(t, look::kText);
            kit::rule(scale);
            ImGui::Dummy(ImVec2(0, px(10, scale)));
            yes = kit::choice(menu_text(UI_CAT_YES), scale, false);
            ImGui::Dummy(ImVec2(0, px(4, scale)));
            done |= kit::choice(menu_text(UI_CAT_NO), scale, true);
        } else done = true;
        if (yes && p) {
            char id[CAT_ID];
            snprintf(id, sizeof id, "%s", p->id);
            rt_log("catalog: profile %s deleted: %d", id, cat_profile_delete(id));
            g_sel[0] = 0, g_diff_gen = ~0ull, g_place_cursor = true;
            g_note[0] = 0;   // it may speak of the one just deleted
        }
        if (yes || done) ImGui::CloseCurrentPopup();
        kit::box_end();
    }
    if (kit::box_begin(kIds[BOX_NAME], 860, scale)) {   // the keyboard's name field (a pad gets the text entry)
        kit::centered(menu_text(UI_CAT_SETS_NAME_PROMPT), look::kText);
        kit::rule(scale);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        const bool enter = ImGui::InputText("##name", g_name, sizeof g_name, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::Dummy(ImVec2(0, px(14, scale)));
        const bool yes = kit::choice(menu_text(UI_CAT_OK), scale, false) || enter;
        ImGui::Dummy(ImVec2(0, px(4, scale)));
        bool done = kit::choice(menu_text(UI_CAT_NO), scale, false) || kit::cancelled();
        if (yes && cat_name_trim(g_name)) named(), done = true;
        else if (g_pad && !done) ask_name(), done = true;   // the player took a pad: the entry with its keyboard, with what is typed so far
        if (done) ImGui::CloseCurrentPopup();
        kit::box_end();
    }
    if (kit::box_begin(kIds[BOX_REPLACE], 860, scale)) {
        const CatProfile *old = cat_profile(cat_profile_find(g_replace));
        bool done = kit::cancelled(), yes = false, other = false;
        if (old) {
            snprintf(t, sizeof t, menu_text(UI_CAT_ORDER_REPLACE_ASK), old->name);
            kit::centered(t, look::kText);
            kit::rule(scale);
            int mods = 0;
            for (int i = 0; i < old->mod_count; i++) mods += old->mods[i].on;
            snprintf(t, sizeof t, menu_text(UI_CAT_SETS_MODS), mods);
            if (old->saved[0]) snprintf(t + strlen(t), sizeof t - strlen(t), "   %s", old->saved);
            kit::centered(t, look::kText);
            ImGui::Spacing();
            kit::centered(menu_text(UI_CAT_ORDER_REPLACE_NOTE), kit::kDim);
            ImGui::Dummy(ImVec2(0, px(14, scale)));
            yes = kit::choice(menu_text(UI_CAT_ORDER_REPLACE), scale, false);
            ImGui::Dummy(ImVec2(0, px(4, scale)));
            other = kit::choice(menu_text(UI_CAT_ORDER_OTHER_NAME), scale, false);
            ImGui::Dummy(ImVec2(0, px(4, scale)));
            done |= kit::choice(menu_text(UI_CAT_NO), scale, true);
        } else done = true;
        if (yes) save_as(g_name, g_replace);
        if (other) ask_name();   // with the name as it was typed
        if (yes || other || done) ImGui::CloseCurrentPopup();
        kit::box_end();
    }
}

// ---- the tab

// The top line: what the last action did, on the left, and the set code of the setup as it is now at the right end. A long
// note wraps in the room beside the code, or goes under it when that is less than half the line.
static void top_line(void) {
    static char code[CAT_SET_CODE];
    if (g_code_gen != cat_generation()) {
        g_code_gen = cat_generation();
        CatProfile now = {};
        code[0] = 0;
        if (cat_profile_from_rows(&now, "now")) cat_profile_set_code(&now, code);
        cat_profile_free(&now);
    }
    char t[200];
    snprintf(t, sizeof t, menu_text(UI_CAT_SETS_SET_CODE), code);
    const bool note = g_note[0] && ImGui::GetTime() < g_note_until;
    const float x = ImGui::GetCursorPosX(), y = ImGui::GetCursorPosY(), all = ImGui::GetContentRegionAvail().x;
    const float tw = ImGui::CalcTextSize(t).x, beside = all - tw - ImGui::GetFontSize();
    ImGui::SetCursorPosX(x + fmaxf(0, all - tw));
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kit::kDim), "%s", t);
    if (!note) return;
    const bool fits = beside >= all * 0.5f || ImGui::CalcTextSize(g_note).x <= beside;
    if (fits) ImGui::SetCursorPos(ImVec2(x, y));
    ImGui::PushTextWrapPos(x + (fits ? beside : all));
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kit::kHealthNote), "%s", g_note);
    ImGui::PopTextWrapPos();
}

// What applying p would change, with what the library brings for it. full: too many mods of game files even without that.
static void make_diff(const CatProfile *p, CatDiff *d, CatGetMany *get, char *full, size_t cap) {
    cat_diff_free(d);
    get->n = 0;
    if (!cat_profile_diff(p, d)) return;
    if (full) cat_profile_over(d, NULL, full, cap);
    cat_profile_get(p, d, get);
    // So far all that the library has counts as coming. Of one that doesn't come, nothing goes on for its sake: made again with those
    // that do, as they are applied, until they stay the same.
    static char ids[CAT_MANY_MAX][CAT_ID];
    for (int had = -1, tries = 0; get->n != had && cat_diff_count(d, CATD_NOT_INSTALLED) && tries < 8; tries++) {
        had = get->n;
        memcpy(ids, get->id, sizeof ids);
        cat_diff_free(d);
        get->n = 0;
        if (!cat_profile_diff_but(p, ids, had, d)) return;
        cat_profile_get(p, d, get);
    }
}

// The same for the profile under the mouse: until the mouse goes to another one or the rows are built again (every few seconds).
static const CatDiff *over_diff(const CatProfile *p) {
    if (strcmp(g_over_of, p->id) || g_over_gen != cat_generation()) {
        static CatGetMany get;
        make_diff(p, &g_over, &get, NULL, 0);
        snprintf(g_over_of, sizeof g_over_of, "%s", p->id);
        g_over_gen = cat_generation();
    }
    return &g_over;
}

static void refresh_diffs(const CatProfile *p) {
    if (g_off_gen != cat_generation()) {
        const CatProfile none = {};
        cat_diff_free(&g_off_diff);
        cat_profile_diff(&none, &g_off_diff);
        g_off_gen = cat_generation();
    }
    const char *id = p ? p->id : "";
    if (!strcmp(g_diff_of, id) && g_diff_gen == cat_generation()) return;
    g_over_of[0] = 0;   // what made this one old (a profile saved, renamed or opened) may have changed that one too
    cat_diff_free(&g_diff);
    g_get.n = 0, g_full[0] = g_get_full[0] = 0;
    if (p) {
        make_diff(p, &g_diff, &g_get, g_full, sizeof g_full);
        if (g_get.n) cat_profile_over(&g_diff, &g_get, g_get_full, sizeof g_get_full);
    }
    snprintf(g_diff_of, sizeof g_diff_of, "%s", id);
    g_diff_gen = cat_generation();
}

// No plates to hold the cursor: it goes to the button just drawn, Save current as, the first thing to do. For a few frames,
// as in plates: a box that closes gives it back to the button that opened it, which may be greyed by now.
static void place_on_save(void) {
    static int placed;
    if (g_want || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;
    if (g_place_cursor && placed < 4) {
        ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
        ImGui::SetNavCursorVisible(true);
        placed++;
    } else g_place_cursor = false, placed = 0;
}

// The test key XCX_CATALOG_PROFILES=<folder> keeps the profiles there, so a test writes nothing beside the game.
static void test_setup(void) {
    static bool done;
    if (done || !TEST_HOOKS_ON()) return;
    done = true;
    if (test_key("XCX_CATALOG_PROFILES")) cat_profiles_directory(test_key("XCX_CATALOG_PROFILES"));
}

void profiles_tab(float scale, bool pad, float foot) {
    test_setup();
    if (cattab::entered(&g_last_frame)) {
        cat_profiles_reload();
        g_diff_gen = ~0ull;
        g_place_cursor = true;
    }
    g_pad = pad;
    top_line();
    if (selected()) {
        if (!g_sel[0]) snprintf(g_sel, sizeof g_sel, "%s", cat_profile(0)->id);
        plates(scale);
    } else {
        g_on_plate = false;
    }
    const CatProfile *p = selected();   // NULL: no profile yet
    refresh_diffs(p);
    ImGui::Dummy(ImVec2(0, px(4, scale)));
    // the buttons, in as many rows as their words need
    enum { B_APPLY, B_SAVE, B_RENAME, B_DELETE, B_ALL_OFF, B_COUNT };
    const bool changes = g_can_apply = has_changes(), any_on = cat_diff_count(&g_off_diff, CATD_TURN_OFF) > 0;
    const struct { UiTextId text; const char *id; bool on; } kButtons[B_COUNT] = {
        {UI_CAT_SETS_APPLY, "apply", changes},
        {UI_CAT_SETS_SAVE_AS, "saveas", true},
        {UI_CAT_ORDER_RENAME, "rename", p && strcmp(p->id, CATP_BEFORE_ID) != 0},   // that name is the catalog's
        {UI_CAT_SETS_DELETE, "delete", p != NULL},
        {UI_CAT_SETS_ALL_OFF, "alloff", any_on},
    };
    const float gap = px(8, scale), avail = ImGui::GetContentRegionAvail().x;
    bool breaks[B_COUNT] = {};
    int rows = 1;
    float used = 0;
    for (int i = 0; i < B_COUNT; i++) {
        const float w = ImGui::CalcTextSize(menu_text(kButtons[i].text)).x + px(36, scale) + px(10, scale);   // as slant_button
        if (i && used + gap + w > avail) breaks[i] = true, rows++, used = 0;
        used += w + (used > 0 ? gap : 0);
    }
    const float buttons = rows * ImGui::GetFrameHeight() + (rows - 1) * gap + px(12, scale) + ImGui::GetTextLineHeight() + px(18, scale);
    const float room = fmaxf(ImGui::GetContentRegionAvail().y - foot - buttons, px(80, scale));
    g_scrolls = false;
    if (p) {
        const CatProfile *listed = p;   // the mouse on another plate shows that one in both panes; the buttons stay with the pick
        for (int i = 0; g_hover[0] && i < cat_profile_count(); i++)
            if (!strcmp(cat_profile(i)->id, g_hover)) listed = cat_profile(i);
        mods_panel(listed, scale, ImVec2(floorf(avail * 0.34f), room));
        ImGui::SameLine(0, px(10, scale));
        diff_panel(listed, listed == p ? &g_diff : over_diff(listed), scale, room);
    } else {
        ImGui::BeginChild("##no_profiles", ImVec2(0, room), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
        ImGui::Dummy(ImVec2(0, room * 0.35f));
        kit::centered(menu_text(UI_CAT_SETS_NO_PROFILES), kit::kDim);
        ImGui::EndChild();
    }
    ImGui::Dummy(ImVec2(0, px(2, scale)));
    {   // why Apply is greyed, as a dim line over the buttons (a pad has no tooltip); a line's room is kept either way
        char why[320] = "";
        if (!changes) {
            const CatDiffEntry *blocked = NULL;
            for (int i = 0; i < g_diff.count && !blocked; i++)
                if (g_diff.e[i].kind == CATD_BLOCKED) blocked = &g_diff.e[i];
            if (blocked) snprintf(why, sizeof why, menu_text(UI_CAT_SETUP_CANT_BLOCKED), blocked->name);
            else if (g_diff.count) snprintf(why, sizeof why, "%s", menu_text(UI_CAT_SETUP_NOTHING));
        }
        if (why[0]) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kit::kDim), "%s", why);
        else ImGui::Dummy(ImVec2(0, ImGui::GetTextLineHeight()));
        ImGui::Dummy(ImVec2(0, px(2, scale)));
    }
    int pressed = -1;
    const float bx = ImGui::GetCursorPosX();
    float by = ImGui::GetCursorPosY();
    for (int i = 0; i < B_COUNT; i++) {
        if (breaks[i]) by += ImGui::GetFrameHeight() + gap, ImGui::SetCursorPos(ImVec2(bx, by));
        else if (i) ImGui::SameLine(0, gap);
        char label[192];
        snprintf(label, sizeof label, "%s##%s", menu_text(kButtons[i].text), kButtons[i].id);
        ImGui::BeginDisabled(!kButtons[i].on);
        if (kit::slant_button(label, ImVec2(0, 0), scale) && kButtons[i].on) pressed = i;
        if (i == B_SAVE && !p) place_on_save();
        ImGui::EndDisabled();
    }
    switch (pressed) {
    case B_APPLY: g_want = BOX_APPLY; break;
    case B_SAVE:
        g_name[0] = 0, g_rename[0] = 0, ask_name();
        break;
    case B_RENAME:
        snprintf(g_name, sizeof g_name, "%s", p->name);
        snprintf(g_rename, sizeof g_rename, "%s", p->id);
        ask_name();
        break;
    case B_DELETE: g_want = BOX_DELETE; break;
    case B_ALL_OFF: g_want = BOX_ALL_OFF; break;
    }
    boxes(scale);
}
