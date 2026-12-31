// The box before an install replaces a mod folder (runtime/ui/catalog_replace.cpp), headless, for tests/mods_replace_test.py:
// what it says for each reason, that Cancel has the cursor, and that nothing but Replace itself answers yes.
#include <stdio.h>
#include <string.h>

#include <string>

#include "imgui.h"
#include "imgui_internal.h"   // LogBuffer, NavId

#include "ui/catalog_kit.h"
#include "ui/catalog_replace.h"
extern "C" {
#include "input_glyphs.h"
#include "mod_catalog.h"
#include "mod_library.h"
#include "ui_text.h"
}

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

static ModLibAsk ask;
static int answers, answer;   // how many were given, and the last
extern "C" {
int modlib_ask(ModLibAsk *q) { return *q = ask, ask.why != MODLIB_ASK_NONE; }
void modlib_answer(int yes) { answers++, answer = yes, ask.why = MODLIB_ASK_NONE; }
void rt_log(const char *, ...) {}
const char *cfg_value(const char *) { return "en"; }
unsigned cfg_version(void) { return 1; }
void cat_plan_name(int, int, char *out, size_t) { *out = 0; }   // no list of mods in this box
const char *ov_language(void) { return "en-US"; }
const char *plat_ui_language(void) { return "en"; }
uint8_t *plat_file_read(const char *, uint64_t *) { return nullptr; }
int plat_font_path(const char *, char *, size_t, int, int *) { return 0; }
int64_t plat_file_size(const char *) { return -1; }
int cat_row_waits_for_start(const CatRow *) { return 0; }
const CatRow *cat_row(int) { return NULL; }
int cat_row_categories(const CatRow *, CatCategory *) { return 0; }
}
#include "menu_pad_last_stub.h"

static std::string page;
static bool drawn;
static void frame(void) {
    ImGui::NewFrame();
    menu_pad_frame();
    ImGui::SetNextWindowSize(ImVec2(1200, 700));
    ImGui::Begin("menu", nullptr, ImGuiWindowFlags_NoSavedSettings);
    ImGui::LogToBuffer();
    drawn = catalog_replace_draw(1);
    page = ImGui::GetCurrentContext()->LogBuffer.c_str();
    ImGui::LogFinish();
    ImGui::End();
    ImGui::Render();
}
static void frames(int n) { while (n--) frame(); }
static void press(ImGuiKey k) {
    ImGui::GetIO().AddKeyEvent(k, true), frames(2);
    ImGui::GetIO().AddKeyEvent(k, false), frames(3);
}
static bool says(const char *t) {   // wrapped: compared without spaces and line breaks
    std::string a, b;
    for (char c : page) if (!strchr(" \r\n", c)) a += c;
    for (; *t; t++) if (*t != ' ') b += *t;
    return a.find(b) != std::string::npos;
}
static void asks(int why) {
    memset(&ask, 0, sizeof ask);
    ask.why = why;
    snprintf(ask.id, sizeof ask.id, "alpha"), snprintf(ask.name, sizeof ask.name, "Alpha"), snprintf(ask.version, sizeof ask.version, "1.1");
    snprintf(ask.old_name, sizeof ask.old_name, "Mine");
    answers = 0, answer = -1, frames(4);
}

int main(void) {
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 800), io.DeltaTime = 1 / 60.0f, io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    unsigned char *pixels;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);

    frames(3);
    CHECK(!drawn && page.empty());   // nothing to ask: nothing drawn

    // which mod and version comes, what it replaces, and that the old folder is kept
    char line[600];
    const auto told = [&](UiTextId id) { return snprintf(line, sizeof line, menu_text(id), ask.old_name, ask.old_author), says(line); };
    asks(MODLIB_ASK_HAND);
    CHECK(drawn && says("Alpha") && says("1.1") && told(UI_CAT_COPY_HAND) && says(menu_text(UI_CAT_COPY_KEPT)));
    asks(MODLIB_ASK_CHANGED);
    CHECK(told(UI_CAT_COPY_CHANGED));
    asks(MODLIB_ASK_OTHER);
    CHECK(told(UI_CAT_COPY_OTHER_NOBODY));
    snprintf(ask.old_author, sizeof ask.old_author, "Bob"), frames(2);
    CHECK(told(UI_CAT_COPY_OTHER) && says("Bob"));
    CHECK(!answers);                 // none of that is an answer
    ask.why = MODLIB_ASK_NONE, ImGui::ClosePopupsOverWindow(NULL, false), frames(3);

    // Cancel has the cursor, for the pad and the keyboard: a press at once changes nothing
    for (ImGuiKey k : {ImGuiKey_GamepadFaceDown, ImGuiKey_Enter, ImGuiKey_GamepadFaceRight, ImGuiKey_Escape}) {
        asks(MODLIB_ASK_CHANGED);
        press(k);
        CHECK(answers == 1 && answer == 0 && !drawn);
    }
    // Replace is one step up, and only there
    for (int keys = 0; keys < 2; keys++) {
        asks(MODLIB_ASK_CHANGED);
        press(keys ? ImGuiKey_UpArrow : ImGuiKey_GamepadDpadUp);
        CHECK(!answers);
        press(keys ? ImGuiKey_Enter : ImGuiKey_GamepadFaceDown);
        CHECK(answers == 1 && answer == 1 && !drawn);
    }
    // the menu was closed under it: the same question again, with the cursor on Cancel
    asks(MODLIB_ASK_CHANGED);
    press(ImGuiKey_GamepadDpadUp);
    ImGui::ClosePopupsOverWindow(NULL, false), frames(4);
    CHECK(drawn && !answers);
    press(ImGuiKey_GamepadFaceDown);
    CHECK(answers == 1 && answer == 0);
    puts(failures ? "failed" : "ok");
    return failures != 0;
}
