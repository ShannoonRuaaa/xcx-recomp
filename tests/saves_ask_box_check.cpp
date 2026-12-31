// The question before a save that needs a mod (runtime/ui/saves_ask.cpp), headless: the catalog and the saves behind it are stubs here.
// tests/saves_ask_box_test.py builds and runs it.
#include <stdio.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"

#include "ui/catalog_kit.h"
#include "ui/menu_look.h"
#include "ui/saves_ask.h"
extern "C" {
#include "mod_boot.h"
#include "mod_catalog_need.h"
#include "mod_catalog_restart.h"
#include "mod_catalog_saves.h"
#include "saves_need.h"
#include "ui_text.h"
}

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

static uint64_t clock_ms = 1000;
static int needs, answered = -1;   // how many mods the save needs that don't run; the answer it was given
static CatRow rows[4];
static char said[4000];            // the lines of the last frame, a line each
static char choices[400];          // its choices, the one with the cursor marked
static UiTextId hit;               // the choice that is pressed (0 none)

extern "C" {
void rt_log(const char *, ...) {}
uint64_t plat_now_ms(void) { return clock_ms; }
uint64_t plat_now_ns(void) { return clock_ms * 1000000; }
int saves_need_asking(int *slot) { *slot = 1; return answered < 0; }
void saves_need_answer(int load) { answered = load; }
int saves_need_of(int, int, ModNeed *out, int) {
    for (int i = 0; i < needs; i++) {
        memset(&out[i], 0, sizeof out[i]);
        snprintf(out[i].id, sizeof out[i].id, "%s", rows[i].id);
        snprintf(out[i].name, sizeof out[i].name, "%s", rows[i].name);
    }
    return needs;
}
static int installed, taken;   // the mod list is read only once it is turned on, and comes a refresh later
void cat_source_install(void) { installed = 1; }
void cat_refresh(void) { if (installed) taken++; }
int cat_count(void) { return taken > 1 ? 2 : 0; }
const CatRow *cat_row(int i) { return i >= 0 && i < 4 ? &rows[i] : NULL; }
int cat_saves_mod_row(const char *id, int *on) {
    if (on) *on = 1;
    return !strcmp(id, rows[0].id) ? 0 : !strcmp(id, rows[1].id) ? 1 : -1;
}
static int state = CAT_NEED_IDLE, turned_on, restarts;
int cat_saves_need_state(const char *) { return state; }
static int refuse;   // the mod can't be turned on; 2: only the second one
static char did[300];   // the switches made, in order
static int clash;    // the plan turns lib on, and row 2 off, whose part b alone is on
int cat_saves_mod_set(const char *id, int on) {
    if (on && (refuse == 1 || (refuse == 2 && !strcmp(id, rows[1].id)))) return -1;
    snprintf(did + strlen(did), sizeof did - strlen(did), "%s%s ", on ? "+" : "-", id);
    return on ? turned_on++, 0 : 0;
}
static CatSetting parts[2];
int cat_setting_count(void) { return clash ? 2 : 0; }
const CatSetting *cat_setting(int i) { return &parts[i]; }
int cat_set_on_part(int s, int on) { snprintf(did + strlen(did), sizeof did - strlen(did), "%spart%d ", on ? "+" : "-", s); return 0; }
int modlib_refusal(void) { return 0; }
void cat_why_text(int, int, const char *, char *out, size_t cap) { if (cap) out[0] = 0; }
void cat_saves_plan(const ModNeed *, int, CatPlan *plan) {
    memset(plan, 0, sizeof *plan);
    if (clash) plan->turn_on_count = plan->turn_off_count = 1, plan->turn_on[0] = 2, plan->turn_off[0] = 3;
}
int cat_files_over(const int *, const int *, int, const int *, int, char *, size_t) { return 0; }
int cat_set_on(int row, int on) { snprintf(did + strlen(did), sizeof did - strlen(did), "%s%s ", on ? "+" : "-", rows[row].id); return 0; }
int cat_plan_switch(const CatPlan *p, int i, int on) { return cat_set_on(p->turn_on[i], on); }
int cat_restart_state(void) { return 0; }
int cat_restart_now(void) { return restarts++, CAT_RESTART_STARTED; }
int mod_boot_restart(int) { return 1; }
int romfs_mods_premerge_state(void) { return 0; }
int romfs_game_in_world(void) { return 0; }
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
bool choice(const char *label, float, bool, float, bool) {
    ImGui::Button(label);
    strcat(strcat(strcat(choices, ImGui::IsItemFocused() ? ">" : ""), label), "|");
    return hit && !strcmp(label, menu_text(hit));
}
void centered(const char *text, ImU32) { strcat(strcat(said, text), "\n"); }
void names_line(const int *list, const int *, int n, ImU32) { for (int i = 0; i < n; i++) strcat(strcat(said, rows[list[i]].name), "\n"); }
void rule(float) {}
bool cancelled(void) { return false; }
}

static bool frame(void) {
    bool close = false;
    said[0] = choices[0] = 0;
    clock_ms += 600;   // past the box's own wait between two looks
    ImGui::NewFrame();
    ImGui::Begin("menu");
    saves_ask_box(1, &close);
    ImGui::End();
    ImGui::Render();
    return close;
}
static int times(const char *text) {
    int n = 0;
    for (const char *p = said; (p = strstr(p, text)); p += strlen(text)) n++;
    return n;
}

int main(void) {
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 800), io.DeltaTime = 1 / 60.0f, io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    unsigned char *pixels;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    snprintf(rows[0].id, sizeof rows[0].id, "dial"), snprintf(rows[0].name, sizeof rows[0].name, "Dial");
    snprintf(rows[1].id, sizeof rows[1].id, "land"), snprintf(rows[1].name, sizeof rows[1].name, "Land");
    char want[400];
    snprintf(want, sizeof want, "%s|>%s|", menu_text(UI_CAT_SN_ANYWAY), menu_text(UI_CAT_NO));

    needs = 1;
    CHECK(!saves_ask_tick(false, false, false));   // at the title: the box turns the list on and waits for it
    clock_ms += 100;
    CHECK(saves_ask_tick(false, false, false));    // and not for its 5 seconds
    for (int i = 0; i < 4; i++) frame();
    CHECK(strstr(said, "This save needs Dial, which is on but isn't running\n") == said);
    CHECK(times("isn't running") == 1 && !strcmp(choices, want));   // the cursor starts on Cancel

    // two mods: a line for each
    needs = 2;
    frame();
    CHECK(strstr(said, "Dial: on, but not running\nLand: on, but not running"));
    CHECK(strstr(said, "Land: on, but not running") > strstr(said, "Dial: on, but not running"));
    CHECK(!strcmp(choices, want));

    // off, so turning it on and restarting helps: offered first, and the cursor still starts on Cancel
    needs = 1, state = CAT_NEED_OFF, answered = 0;
    CHECK(!saves_ask_tick(false, false, false));   // the question before is over
    answered = -1;
    CHECK(saves_ask_tick(false, false, false));
    for (int i = 0; i < 4; i++) frame();
    snprintf(want, sizeof want, "%s|%s|>%s|", menu_text(UI_CAT_SN_TURN_ON), menu_text(UI_CAT_SN_ANYWAY), menu_text(UI_CAT_NO));
    CHECK(!strcmp(choices, want));

    // each answer: Cancel and Load anyway close the box and change no mod
    hit = UI_CAT_NO;
    CHECK(frame() && answered == 0 && !turned_on && !restarts);
    answered = -1, hit = (UiTextId)0;
    CHECK(saves_ask_tick(false, false, false));
    hit = UI_CAT_SN_ANYWAY;
    CHECK(frame() && answered == 1 && !turned_on && !restarts);
    // a mod that can't be turned on: the box stays, says so, and nothing restarts
    answered = -1, hit = (UiTextId)0, refuse = 1;
    CHECK(saves_ask_tick(false, false, false));
    hit = UI_CAT_SN_TURN_ON;
    CHECK(!frame() && !turned_on && answered < 0);
    hit = (UiTextId)0;
    for (int i = 0; i < 6; i++) frame();
    CHECK(!restarts && answered < 0 && strstr(said, "Dial stayed as it was: the mod refused the change") && !strcmp(choices, want));
    answered = 0, refuse = 0;
    CHECK(!saves_ask_tick(false, false, false));
    // the second of two is refused: everything goes back as it was, one part of the mod that clashes with them and not all of it
    snprintf(rows[2].id, sizeof rows[2].id, "lib"), snprintf(rows[3].id, sizeof rows[3].id, "kit"), rows[3].flags = CAT_F_PARTS;
    parts[0].row = parts[1].row = 3;
    snprintf(parts[0].stored, sizeof parts[0].stored, "b:0"), snprintf(parts[1].stored, sizeof parts[1].stored, "b:1");
    answered = -1, hit = (UiTextId)0, refuse = 2, clash = 1, needs = 2, did[0] = 0;
    CHECK(saves_ask_tick(false, false, false));
    hit = UI_CAT_SN_TURN_ON_ALL;
    CHECK(!frame() && answered < 0 && !restarts);
    if (strcmp(did, "-kit +lib +dial -dial -lib +part1 ")) printf("FAIL switched: %s\n", did), failures++;
    hit = (UiTextId)0, answered = 0, refuse = clash = turned_on = 0, needs = 1;
    CHECK(!saves_ask_tick(false, false, false));
    // turn it on: the mod goes on, the game restarts, and the save is not loaded
    answered = -1, hit = (UiTextId)0;
    CHECK(saves_ask_tick(false, false, false));
    hit = UI_CAT_SN_TURN_ON;
    CHECK(!frame() && turned_on == 1 && answered < 0);
    hit = (UiTextId)0;
    for (int i = 0; i < 4; i++) frame();
    CHECK(restarts && answered < 0);
    // the menu closed meanwhile: Cancel; and with a menu that can't draw the save loads as picked
    answered = 0, saves_ask_tick(false, false, false), answered = -1;
    CHECK(saves_ask_tick(false, false, false) && !saves_ask_tick(false, false, true) && answered == 1);

    // Cancel in the very frame the last mod comes up: the save doesn't load
    answered = -1;
    CHECK(saves_ask_tick(false, false, false));
    needs = 0, hit = UI_CAT_NO;
    CHECK(frame() && answered == 0);
    needs = 1, hit = (UiTextId)0;
    CHECK(!saves_ask_tick(false, false, false));

    // it runs now: no question left, and the save loads
    answered = -1;
    CHECK(saves_ask_tick(false, false, false));
    needs = 0;
    CHECK(frame() && answered == 1);

    printf("%s", failures ? "failed\n" : "ok\n");
    return failures != 0;
}
