// The mods folder on F1 > Mods (runtime/ui/catalog_folder.cpp), headless: the library, the file manager and the row are stubs here.
// tests/mods_folder_test.py builds and runs it.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include "imgui.h"
#include "imgui_internal.h"   // LogBuffer

#include "ui/catalog_folder.h"
#include "ui/catalog_kit.h"
#include "ui/option_rows.h"
extern "C" {
#include "mod_library.h"
#include "ui_text.h"
}

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

static const char *dir = "E:/XCX/mods";
// a path as the page shows it on this system
static std::string shown(std::string p) {
#ifdef _WIN32
    for (char &c : p) if (c == '/') c = '\\';
#endif
    return p;
}
static int made, opened, refreshed, open_works = 1;
static ModLibNote note;   // the library's one note, once it is there
static uint64_t notes_generation;
extern "C" {
int modlib_notes(ModLibNote *out, int *n, uint64_t *generation) {
    if (*generation == notes_generation) return 0;
    return *generation = notes_generation, out[0] = note, *n = 1;
}
int cat_left_out(void) { return 0; }
const char *romfs_mods_dir(void) { return dir; }
int plat_file_mkdir_p(const char *path) { return made += !strcmp(path, dir), 1; }
int plat_open_folder(const char *path) { return opened += made && !strcmp(path, dir), open_works; }   // made first
void modlib_refresh(void) { refreshed++; }
void rt_log(const char *, ...) {}
const char *cfg_value(const char *) { return "en"; }
unsigned cfg_version(void) { return 1; }
const char *ov_language(void) { return "en-US"; }
const char *plat_ui_language(void) { return "en"; }
uint8_t *plat_file_read(const char *, uint64_t *) { return nullptr; }
int plat_font_path(const char *, char *, size_t, int, int *) { return 0; }
int64_t plat_file_size(const char *) { return -1; }
}
void opt_section(const char *title) { ImGui::TextUnformatted(title); }

namespace kit {   // the box is the kit's (tests/mod_catalog_grid_check.cpp)
bool box_begin(const char *, float, float, ImU32) { return false; }
void box_end(void) {}
bool choice(const char *, float, bool, float, bool) { return false; }
bool cancelled(void) { return false; }
void centered(const char *, ImU32) {}
void rule(float) {}
}
static const char *press;   // the row pressed in this frame; one that is greyed takes no press
namespace kit {
bool link_row(const char *id, const char *text, ImU32, float) {
    ImGui::TextUnformatted(text);
    return press && strstr(id, press) && !(ImGui::GetItemFlags() & ImGuiItemFlags_Disabled);
}
}

static std::string page;   // what the last frame wrote
static float right;        // how far to the right it went
static void frame(bool idle, const char *pressed = nullptr) {
    press = pressed;
    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ImVec2(500, 700));
    ImGui::Begin("menu", nullptr, ImGuiWindowFlags_NoSavedSettings);
    ImGui::LogToBuffer();
    catalog_folder_draw(1, idle);
    page = ImGui::GetCurrentContext()->LogBuffer.c_str();
    ImGui::LogFinish();
    right = ImGui::GetCurrentWindow()->DC.CursorMaxPos.x - ImGui::GetCurrentWindow()->WorkRect.Max.x;
    ImGui::End();
    ImGui::Render();
}
static bool says(UiTextId id) {   // the page wraps it: compared without spaces and line breaks
    std::string a, b;
    for (char c : page) if (!strchr(" \r\n", c)) a += c;
    for (const char *c = menu_text(id); *c; c++) if (*c != ' ') b += *c;
    return a.find(b) != std::string::npos;
}

int main(void) {
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 800), io.DeltaTime = 1 / 60.0f, io.IniFilename = NULL;
    unsigned char *pixels;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);

    // the path and both rows; nothing happens by itself, also as the player comes back to the game
    frame(true), io.AddFocusEvent(false), frame(true), io.AddFocusEvent(true), frame(true);
    CHECK(page.find(shown("E:/XCX/mods")) != std::string::npos);
    CHECK(says(UI_CAT_FOLDER_OPEN) && says(UI_CAT_FOLDER_LOOK) && says(UI_CAT_FOLDER_HINT));
    CHECK(!made && !opened && !refreshed);

    // Open: the folder is made first; one that doesn't open says so until one does
    frame(true, "mods_folder_open");
    CHECK(opened == 1 && !says(UI_CAT_FOLDER_FAILED));
    open_works = 0, frame(true, "mods_folder_open"), frame(true);
    CHECK(opened == 2 && says(UI_CAT_FOLDER_FAILED) && page.find(shown("E:/XCX/mods")) != std::string::npos);
    open_works = 1, frame(true, "mods_folder_open"), frame(true);
    CHECK(opened == 3 && !says(UI_CAT_FOLDER_FAILED));

    // Look: once per press, after the work the library is at, and it says when it is done
    frame(false, "mods_folder_look"), frame(false);
    CHECK(!refreshed && says(UI_CAT_FOLDER_LOOKING));
    frame(true);
    CHECK(refreshed == 1);
    frame(false, "mods_folder_look"), frame(false);
    CHECK(refreshed == 1 && says(UI_CAT_FOLDER_LOOKING));
    frame(true), frame(true);
    CHECK(refreshed == 1 && says(UI_CAT_FOLDER_LOOKED));
    for (int i = 0; i < 660; i++) frame(true);
    CHECK(refreshed == 1 && says(UI_CAT_FOLDER_HINT));

    // Game Mode (Linux alone): no folder to open, the reason instead; the path and the look stay
#ifndef _WIN32
    setenv("SteamGamepadUI", "1", 1), frame(true, "mods_folder_open");
    CHECK(opened == 3 && says(UI_CAT_FOLDER_GAME_MODE) && page.find(shown("E:/XCX/mods")) != std::string::npos);
#endif
    frame(true, "mods_folder_look");
    CHECK(refreshed == 2);
    frame(true);

    // what the library noted about the folder, in the menu's own words
    CHECK(page.find("Holiday pictures") == std::string::npos);
    note.kind = MODLIB_NOTE_NO_MOD, note.error = 1, notes_generation++;
    snprintf(note.name, sizeof note.name, "Holiday pictures"), snprintf(note.text, sizeof note.text, "for the log");
    frame(true);
    CHECK(page.find("Holiday pictures") != std::string::npos && page.find("for the log") == std::string::npos);

    // a long path is there to its end, inside the page
    static std::string deep = "E:/XCX";
    for (int i = 0; i < 30; i++) deep += "/a-folder-in-a-folder";
    deep += "/the-end";
    dir = deep.c_str(), frame(true);
    std::string joined;
    for (char c : page) if (!strchr(" \r\n", c)) joined += c;
    CHECK(joined.find(shown(deep)) != std::string::npos);
    CHECK(right <= 0);

    dir = NULL, frame(true);   // no folder known: nothing to say
    CHECK(page.empty());
    puts(failures ? "failed" : "ok");
    return failures != 0;
}
