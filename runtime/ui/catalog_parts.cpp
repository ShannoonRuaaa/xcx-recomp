// The Parts tab of a mod's page (catalog_page_parts.h): a library entry that comes in parts (CAT_F_PARTS) has this in the
// place of Settings. A switch for each part that is here, under them the parts to download, each with its own page, and a row for
// each that is here to remove it. The Overview's list of a mod's files from its own page is here too.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"   // NavCursorVisible

#include "ui/catalog_page_parts.h"
#include "ui/catalog_queue.h"
#include "ui/catalog_window.h"
#include "ui/menu_look.h"
#include "ui/option_rows.h"

extern "C" {
#include "mod_catalog_job.h"
#include "mod_catalog_withdrawn.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // host.h, which is C only
}

using namespace catpage;

const CatOwn *catpage::own_of_page(void) { return catalog_queue_own(g_row); }

bool catpage::in_parts(const CatRow *r) {
    if (!(r->flags & CAT_F_AVAILABLE)) return (r->flags & CAT_F_PARTS) != 0;
    const CatOwn *own = own_of_page();
    return own && own->parts;
}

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

// The library's entry for a part (its key); NULL when the library doesn't list it.
static const CatOwnFile *own_part(const CatOwn *own, const char *key) {
    for (int i = 0; own && i < own->n; i++)
        if (!strcmp(own->file[i].key, key)) return &own->file[i];
    return NULL;
}

// A switch for each part. One that another part, which is on, already holds is greyed with that part's name.
static void switches(int row, const CatRow *r, const CatOwn *own) {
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
        const CatOwnFile *f = own_part(own, s->key);
        char desc[CAT_DESC + sizeof f->desc + 2];
        if (f && f->desc[0] && gone) snprintf(desc, sizeof desc, "%s\n\n%s", s->desc, f->desc);
        else snprintf(desc, sizeof desc, "%s", f && f->desc[0] ? f->desc : s->desc[0] ? s->desc : s->label);
        if (opt_row_text(id, s->label, desc, on)) catalog_window_set_part(row, s->key, !on);
        if (ImGui::IsItemFocused() && GImGui->NavCursorVisible) {   // X is this part's (page_keys)
            snprintf(g_part.key, sizeof g_part.key, "%s", s->key);
            g_part.on = on, g_part.can = !s->held_by[0] && !(gone && !on);
        }
    }
}

// The parts of the library's entry that are not here, or here as an older version: what the Parts tab offers to get.
static bool part_to_get(const CatOwnFile &f) { return f.state != CAT_OWN_HERE && f.state != CAT_OWN_NEWER; }

static const char *file_size(uint64_t bytes, char out[48]) {   // a part may be a few KB
    if (bytes < 1024 * 1024) snprintf(out, 48, menu_text(UI_CAT_PARTS_KB), (int)((bytes + 1023) / 1024));
    else snprintf(out, 48, menu_text(UI_CAT_P_SIZE), bytes / 1048576.0);
    return out;
}

// What there is to download: the page of each part that is not here, or here as an older version.
static void downloads(const CatRow *r, const CatOwn *own) {
    for (int i = 0; own && i < own->n; i++) {
        const CatOwnFile &f = own->file[i];
        if (!part_to_get(f)) continue;
        char id[CAT_ID + 8], size[48], where[300], desc[1200];
        snprintf(id, sizeof id, "get:%s", f.key);
        file_size(f.size, size);
        if (f.file[0]) snprintf(where, sizeof where, menu_text(UI_CAT_PARTS_FILE), f.file, size);
        else snprintf(where, sizeof where, menu_text(UI_CAT_PARTS_FILE_SIZE), size);
        if (f.state == CAT_OWN_FOUND) {
            const size_t n = strlen(where);
            snprintf(where + n, sizeof where - n, "\n\n%s", menu_text(f.in_mods ? UI_CAT_FILE_FOUND_MODS : UI_CAT_FILE_FOUND));
        }
        const char *url = f.page[0] ? f.page : r->homepage;
        char site[CAT_LINK], opens[CAT_LINK + 200] = "";
        cat_part_site(r, url, site, sizeof site);
        if (url[0]) snprintf(opens, sizeof opens, menu_text(site[0] ? UI_CAT_PARTS_OPENS_AT : UI_CAT_PARTS_OPENS), site);
        snprintf(desc, sizeof desc, "%s%s%s%s%s", f.desc, f.desc[0] ? "\n\n" : "", where, url[0] ? "\n\n" : "", opens);
        const bool hit = opt_button_text(id, f.name, desc, url[0] ? menu_text(UI_CAT_JOB_OPEN_PAGE) : "");
        if (ImGui::IsItemFocused() && url[0]) g_row_word = menu_text(UI_CAT_JOB_OPEN_PAGE);
        if (hit && url[0]) open_part_page(r, f.page);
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
    const CatOwn *own = own_of_page();
    const int here = (r->flags & CAT_F_PARTS) ? r->setting_count : 0;
    int get = 0;
    for (int i = 0; own && i < own->n; i++) get += part_to_get(own->file[i]);
    static int was_here;   // a part went: the cursor's row may have gone with it
    static char was_id[CAT_ID];
    if (here < was_here && !strcmp(was_id, r->id) && g_at == AT_BODY) g_focus_key[0] = 0, g_focus_new = true;
    was_here = here, snprintf(was_id, sizeof was_id, "%s", r->id);
    // as tall as its rows, but no taller than what is in view: the rows scroll, the description beside them stays
    const float full = (float)(here * 2 + get) * rh + px(14, scale) + F * 3.2f + ((get && here) + (here > 0)) * F * 2.6f;
    const float h = fmaxf(fminf(full, ImGui::GetContentRegionAvail().y - px(12, scale)), rh * 5);
    g_has_rows = here || get;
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
    char line[CAT_LINK + 400], site[CAT_LINK];
    if (here) {   // what the bar's switch does to the parts
        const CatSetting *whole = whole_part(row);
        snprintf(line, sizeof line, menu_text(UI_CAT_LIBRARY_GROUP_MOD_DESC), whole ? whole->label : menu_text(UI_CAT_LIBRARY_EVERY_PART));
    } else {
        cat_row_site(r, site, sizeof site);
        snprintf(line, sizeof line, menu_text(UI_CAT_PARTS_INTRO), site);
    }
    opt_text_raw(line);
    if (here) switches(row, r, own);
    if (get && here) opt_group_raw(menu_text(UI_CAT_PARTS_GET));
    downloads(r, own);
    if (here && (r->flags & CAT_F_REMOVABLE)) removes(row, here);
    opt_end();
    ImGui::EndChild();
}

// ---- the Overview

// The files of a mod from its own page: its parts, each with where it is, and a file that isn't the one it should be.
void catpage::own_card(const CatRow *r, float scale) {
    const CatOwn *o = own_of_page();
    if (!o) return;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *f = ImGui::GetFont();
    const float F = ImGui::GetFontSize(), w = ImGui::GetContentRegionAvail().x - px(14, scale), h = px(44, scale), pad = px(15, scale);
    char t[CAT_NAME + 200];
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0));   // the gaps are the ones written here
    if (o->parts) {
        ImGui::Dummy(ImVec2(0, px(6, scale)));
        ImVec2 p = ImGui::GetCursorScreenPos();
        const char *head = menu_text(UI_CAT_FILE_PARTS);
        dl->AddText(p, look::kLabel, head);
        snprintf(t, sizeof t, menu_text(UI_CAT_FILE_PARTS_HERE), o->here, o->n);
        dl->AddText(ImVec2(p.x + ImGui::CalcTextSize(head).x + px(12, scale), p.y), kSub, t);
        ImGui::Dummy(ImVec2(w, F + px(10, scale)));
        for (int i = 0; i < o->n; i++) {
            const CatOwnFile *it = &o->file[i];
            const bool dim = it->state == CAT_OWN_NOT || it->state == CAT_OWN_HELD;
            const char *say = t;
            switch (it->state) {
            case CAT_OWN_FOUND: say = menu_text(it->in_mods ? UI_CAT_FILE_FOUND_MODS : UI_CAT_FILE_FOUND); break;
            case CAT_OWN_HERE: say = menu_text(it->waits ? UI_CAT_PAGE_NEXT_START : it->on ? UI_MENU_ON : UI_MENU_OFF); break;
            case CAT_OWN_NEWER: say = menu_text(UI_CAT_FILE_NEWER); break;
            case CAT_OWN_OLD: say = menu_text(UI_CAT_FILE_OLD); break;
            case CAT_OWN_HELD: snprintf(t, sizeof t, menu_text(UI_CAT_FILE_HELD), o->file[it->holder].name); break;
            default: say = menu_text(UI_CAT_FILE_NOT);
            }
            p = ImGui::GetCursorScreenPos();
            const bool to_get = it->file[0] && (it->state == CAT_OWN_NOT || it->state == CAT_OWN_OLD);   // which file it is, under it
            const ImVec2 e(p.x + w, p.y + h);
            const float more = to_get ? roundf(F * 1.05f) : 0;
            dl->AddRectFilled(p, ImVec2(e.x, e.y + more), look::kPlate);
            if (to_get) {
                char size[48], line[sizeof it->file + 60];
                snprintf(line, sizeof line, "%s · %s", it->file, file_size(it->size, size));
                kit::fit_text(dl, f, roundf(F * 0.78f), ImVec2(p.x + pad, e.y - px(6, scale)), kit::kDim, line, w - pad * 2);
            }
            const ImVec2 ss = ImGui::CalcTextSize(say);
            const float ty = roundf((p.y + e.y - ss.y) * 0.5f), right = fmaxf(e.x - pad - ss.x, p.x + w * 0.45f);
            kit::fit_text(dl, f, F, ImVec2(right, ty), it->state == CAT_OWN_FOUND || it->state == CAT_OWN_NEWER ? kit::kHealthOk : it->waits ? kit::kHealthNote : kit::kDim, say, e.x - pad - right);
            kit::fit_text(dl, f, F, ImVec2(p.x + pad, ty), dim ? look::kDisabled : look::kText, it->name, right - pad - (p.x + pad));
            ImGui::Dummy(ImVec2(w, h + more));
            ImGui::Dummy(ImVec2(0, px(2, scale)));
        }
        ImGui::Dummy(ImVec2(0, px(10, scale)));
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
    if (in_parts(r)) wrapped(menu_text(UI_CAT_PARTS_WHERE), kit::kDim), ImGui::Dummy(ImVec2(0, px(10, scale)));
    if (o->other[0]) {
        snprintf(t, sizeof t, menu_text(o->other_in_mods ? UI_CAT_FILE_OTHER_MODS : UI_CAT_FILE_OTHER), o->other);
        dot_line(t, kit::kHealthNote, look::kText, scale);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + px(22, scale));
        wrapped(menu_text(UI_CAT_FILE_OTHER_WHY), kit::kDim);
        ImGui::Dummy(ImVec2(0, px(14, scale)));
    }
    if (o->parts && o->missing && (o->found || o->here)) {
        snprintf(t, sizeof t, menu_text(o->missing == 1 ? UI_CAT_FILE_REST_ONE : UI_CAT_FILE_REST), o->missing);
        if (!(r->flags & CAT_F_UPDATE_PAGE)) wrapped(t, kit::kDim);
        ImGui::Dummy(ImVec2(0, px(14, scale)));
    }
    ImGui::PopTextWrapPos();
    ImGui::PopStyleVar();
}
