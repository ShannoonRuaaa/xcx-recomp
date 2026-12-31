// F1 > Mods's rows of a start without mods (runtime/ui/catalog_mods_off.cpp), headless: its parts of the model and the catalog's box are
// stubs here. tests/mods_off_test.py builds and runs it.
#include <stdio.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"   // ClosePopupsOverWindow

#include "ui/catalog_kit.h"
#include "ui/catalog_mods_off.h"
#include "ui/menu_look.h"
extern "C" {
#include "mod_boot.h"
#include "mod_catalog_restart.h"
#include "mod_safestart.h"
}

static int failures, asked, restarted;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

extern "C" {
int mod_boot_box(int *why) { *why = 0; return 0; }
void mod_boot_box_answered(void) {}
int mod_boot_restart(int) { return 1; }
int mod_boot_shared(void) { return 0; }
int mod_safestart_good(void) { return SAFESTART_GOOD_OTHER; }
int romfs_game_in_world(void) { return 1; }
int cat_restart_state(void) { return 0; }
int cat_restart_into(void) { return 0; }
int cat_restart_now_into(int) { return ++restarted; }
int cat_restart_after_save_into(int) { return 1; }
void cat_restart_cancel(void) {}
const char *cfg_value(const char *) { return "en"; }
unsigned cfg_version(void) { return 1; }
const char *ov_language(void) { return "en-US"; }
const char *plat_ui_language(void) { return "en"; }
uint8_t *plat_file_read(const char *, uint64_t *) { return nullptr; }
int plat_font_path(const char *, char *, size_t, int, int *) { return 0; }
int64_t plat_file_size(const char *) { return -1; }
}
namespace kit {
bool box_begin(const char *id, float, float, ImU32) { return ImGui::BeginPopupModal(id); }
void box_end(void) { ImGui::EndPopup(); }
bool choice(const char *label, float, bool, float, bool) { return ImGui::Button(label); }
void centered(const char *text, ImU32) { asked += !strcmp(text, menu_text(UI_CAT_RESTART_ASK)); }
void rule(float) {}
bool cancelled(void) { return false; }
bool bar_button(const char *, const char *, ImVec2, ImVec2, float, bool, bool) { return false; }
float bar_button_width(const char *, float) { return 100; }
}
static const char *press;   // the row pressed in this frame
namespace kit {
bool link_row(const char *id, const char *, ImU32, float) { return press && strstr(id, press); }
}

// F1 > Mods: the bar at the top, the rows at the end, in one window (ui/mods_page.cpp).
static void frame(void) {
    ImGui::NewFrame();
    ImGui::Begin("menu");
    asked = 0;
    catalog_mods_off_bar(1, false);
    catalog_mods_off_row(1);
    ImGui::End();
    ImGui::Render();
    press = NULL;
}

int main(void) {
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 800), io.DeltaTime = 1 / 60.0f, io.IniFilename = NULL;
    unsigned char *pixels;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    for (int without = 0; without < 2; without++) {
        mod_boot_off_now = without;
        frame(), frame();
        CHECK(!asked);
        press = "mods_off_back";
        frame(), frame(), frame();
        printf("without mods %d: the question %d time(s)\n", without, asked);
        CHECK(asked == 1 && !restarted);
        ImGui::NewFrame();
        ImGui::ClosePopupsOverWindow(NULL, false);
        ImGui::Render();
    }
    puts(failures ? "failed" : "ok");
    return failures != 0;
}
