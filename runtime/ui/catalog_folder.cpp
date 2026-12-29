// The mods folder on F1 > Mods and in the catalog: see ui/catalog_folder.h.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"

#include "ui/catalog_folder.h"
#include "ui/catalog_kit.h"
#include "ui/menu_look.h"
#include "ui/option_rows.h"

extern "C" {
#include "mod_catalog.h"
#include "mod_catalog_source.h"
#include "mod_library.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "ui_text.h"
}

extern "C" void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

// Steam's Game Mode shows one program at a time: a file manager would open where nobody sees it.
static bool has_desktop(void) {
#ifdef _WIN32
    return true;
#else
    const char *d = getenv("XDG_CURRENT_DESKTOP");
    return !getenv("SteamGamepadUI") && !(d && !strcasecmp(d, "gamescope"));
#endif
}

// A path as this system writes it.
static void shown_path(const char *path, char *out, size_t cap) {
    snprintf(out, cap, "%s", path);
#ifdef _WIN32
    for (char *c = out; *c; c++)
        if (*c == '/') *c = '\\';
#endif
}

// Labeled with the English text, for scripted presses.
static bool row(UiTextId text, const char *id, ImU32 col, float scale) {
    char label[160];
    snprintf(label, sizeof label, "%s###%s", ui_text(text), id);
    return kit::link_row(label, menu_text(text), col, scale);
}

static void line(const char *text, ImU32 col) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(col));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}
static void line(UiTextId text, ImU32 col) { line(menu_text(text), col); }

static ModLibNote g_notes[MODLIB_NOTES];   // the library's, copied when its view changes
static int g_note_count;

static void read_notes(void) {
    static uint64_t generation;
    modlib_notes(g_notes, &g_note_count, &generation);
}

static void note_text(const ModLibNote &n, char *out, size_t cap) {
    static const UiTextId kText[] = {UI_CAT_FNOTE_ARCHIVE, UI_CAT_FNOTE_NAME, UI_CAT_FNOTE_NO_MOD, UI_CAT_FNOTE_TWO_ROMFS,
                                     UI_CAT_FNOTE_OTHER_GAME, UI_CAT_FNOTE_NOT_MOVED, UI_CAT_FNOTE_MOVED};   // by MODLIB_NOTE_*
    if (n.kind == MODLIB_NOTE_SCRIPTS_LIMIT) snprintf(out, cap, menu_text(UI_CAT_FNOTE_SCRIPTS_LIMIT), n.more, n.name);
    else snprintf(out, cap, menu_text(kText[n.kind]), n.name, n.more);
}

static bool g_open;   // the box, asked for by the line

bool catalog_folder_line(float scale, bool *focused) {
    *focused = false;
    read_notes();
    const int count = g_note_count + (cat_left_out() > 0);
    if (!count) return false;
    bool error = cat_left_out() > 0;
    for (int i = 0; i < g_note_count; i++) error |= g_notes[i].error != 0;
    char t[160];
    snprintf(t, sizeof t, menu_text(UI_CAT_FNOTE_LINE), count);
    if (kit::link_row("Mods folder notes###folder_notes", t, error ? kit::kHealthNote : look::kLabel, scale)) g_open = true;
    *focused = GImGui->NavCursorVisible && ImGui::IsItemFocused();
    return true;
}

void catalog_folder_box(float scale) {
    enum { SHOWN = 6 };   // more would push the button off a 1280x800 screen
    if (g_open) ImGui::OpenPopup("##folder_notes_box"), g_open = false;
    if (!kit::box_begin("##folder_notes_box", 1000, scale)) return;
    kit::centered(menu_text(UI_CAT_FNOTE_HEAD), look::kText);
    kit::rule(scale);
    char t[600];
    const float gap = roundf(8 * scale);
    if (cat_left_out()) {
        snprintf(t, sizeof t, menu_text(UI_CAT_FNOTE_LEFT_OUT), CAT_MODS_MAX, cat_left_out());
        line(t, kit::kHealthNote);
        ImGui::Dummy(ImVec2(0, gap));
    }
    for (int i = 0; i < g_note_count && i < SHOWN; i++) {
        note_text(g_notes[i], t, sizeof t);
        line(t, g_notes[i].error ? kit::kHealthNote : look::kText);
        ImGui::Dummy(ImVec2(0, gap));
    }
    if (g_note_count > SHOWN) {
        snprintf(t, sizeof t, menu_text(UI_CAT_FNOTE_MORE), g_note_count - SHOWN);
        line(t, kit::kDim);
        ImGui::Dummy(ImVec2(0, gap));
    }
    if (kit::choice(menu_text(UI_CAT_OK), scale, true) || kit::cancelled()) ImGui::CloseCurrentPopup();
    kit::box_end();
}

void catalog_folder_draw(float scale, bool idle) {
    enum { NOT, ASKED, READING, DONE };
    static int look;
    static double done_until;
    static bool failed;
    const char *dir = romfs_mods_dir();
    if (!dir) return;
    ImGui::Spacing();
    opt_section(menu_text(UI_CAT_LIBRARY_FOLDER_HEAD));
    char shown[4200];
    shown_path(dir, shown, sizeof shown);
    ImGui::TextWrapped("%s", shown);   // whole, over as many lines as it takes: its end says the most
    const bool desktop = has_desktop();
    ImGui::BeginDisabled(!desktop);
    if (row(UI_CAT_FOLDER_OPEN, "mods_folder_open", desktop ? look::kText : look::kDisabled, scale)) {
        plat_file_mkdir_p(dir);   // before the first mod there may be none
        failed = !plat_open_folder(dir);
        rt_log("mods: the mods folder %s", failed ? "could not be opened" : "opened");
    }
    ImGui::EndDisabled();
    if (!desktop) line(UI_CAT_FOLDER_GAME_MODE, kit::kDim);
    else if (failed) line(UI_CAT_FOLDER_FAILED, kit::kHealthBlocked);
    // Only when the player says so, never by itself as they come back: reading moves a folder to the layout the game reads
    // (mod_library.c normalise), and one that is still being copied would be moved halfway.
    if (row(UI_CAT_FOLDER_LOOK, "mods_folder_look", look::kText, scale) && look != READING) look = ASKED;
    if (look == ASKED && idle) {
        modlib_refresh();
        rt_log("mods: reading the mods folder again");
        look = READING;
    } else if (look == READING && idle) {
        look = DONE, done_until = ImGui::GetTime() + 10;
    } else if (look == DONE && ImGui::GetTime() > done_until) {
        look = NOT;
    }
    line(look == NOT ? UI_CAT_FOLDER_HINT : look == DONE ? UI_CAT_FOLDER_LOOKED : UI_CAT_FOLDER_LOOKING, kit::kDim);
    read_notes();
    for (int i = 0; i < g_note_count; i++) {
        char t[600];
        note_text(g_notes[i], t, sizeof t);
        line(t, g_notes[i].error ? IM_COL32(255, 140, 128, 255) : look::kText);
    }
}
