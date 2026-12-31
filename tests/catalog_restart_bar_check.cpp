// The restart bar (ui/catalog_restart.cpp) at the top of a page longer than its window: see catalog_restart_bar_test.py.
#include "ui/catalog_restart.cpp"

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); failures++; } } while (0)
static int failures, state_now, waiting, into, without_mods;
static float scroll_to = -1, scrolled;

extern "C" {
void rt_log(const char *, ...) {}
int cat_restart_pending(int *rows, int cap) { if (waiting && cap) rows[0] = 0; return waiting; }
static int new_order;
int cat_load_order_waits(void) { return new_order; }
int cat_restart_state(void) { return state_now; }
int cat_restart_into(void) { return into; }
int cat_restart_now(void) { return CAT_RESTART_STARTED; }
int cat_restart_after_save(void) { return CAT_RESTART_WAIT_SAVE; }
void cat_restart_cancel(void) { state_now = CAT_RESTART_IDLE; }
static CatRow a_row;
int cat_count(void) { return waiting; }
const CatRow *cat_row(int) { return &a_row; }
int cat_row_waits_for_start(const CatRow *) { return 1; }
int romfs_mods_premerge_state(void) { return 0; }
int romfs_game_in_world(void) { return 1; }
const char *cfg_value(const char *) { return "en"; }
unsigned cfg_version(void) { return 1; }
const char *ov_language(void) { return "en-US"; }
const char *plat_ui_language(void) { return "en"; }
uint8_t *plat_file_read(const char *, uint64_t *) { return nullptr; }
int plat_font_path(const char *, char *, size_t, int, int *) { return 0; }
int64_t plat_file_size(const char *) { return -1; }
}
static ImGuiID bar_button, first_row, last_row;
static bool button(const char *id, bool cursor) {
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(100, 30), ImGuiButtonFlags_EnableNav);
    bar_button = ImGui::GetItemID();
    if (cursor) ImGui::SetFocusID(bar_button, ImGui::GetCurrentWindow());
    return pressed;
}
bool catalog_mods_off_bar(float, bool, bool cursor) {
    if (without_mods) button("###mods_off_with", cursor);
    return without_mods != 0;
}
namespace kit {
bool box_begin(const char *, float, float, ImU32) { return false; }
void box_end(void) {}
bool choice(const char *, float, bool, float, bool) { return false; }
void centered(const char *, ImU32) {}
void rule(float) {}
bool cancelled(void) { return false; }
float bar_button_width(const char *, float) { return 100; }
bool bar_button(const char *id, const char *, ImVec2, ImVec2, float, bool, bool) { return button(id, false); }
}

static bool page_open = true, box_open;
static int pick;   // the answer in the box at the page's end: the state it leaves

// F1 > Mods: the bar, rows longer than the panel, and a box on the last row, in a child of the menu.
static void frame(void) {
    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ImVec2(600, 300));
    ImGui::Begin("menu", NULL, ImGuiWindowFlags_NoDecoration);
    if (page_open) {
        ImGui::BeginChild("##mods_page", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
        if (scroll_to >= 0) ImGui::SetScrollY(scroll_to), scroll_to = -1;
        catalog_restart_bar(1, true);
        for (int i = 0; i < 40; i++) {
            char id[16];
            snprintf(id, sizeof id, "row %d", i);
            ImGui::Button(id);
            if (!i) first_row = ImGui::GetItemID();
        }
        last_row = ImGui::GetItemID();
        if (box_open) ImGui::OpenPopup("box"), box_open = false;
        if (ImGui::BeginPopupModal("box")) {
            ImGui::Button("After the next save");
            if (pick) state_now = pick, pick = 0, ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        scrolled = ImGui::GetScrollY();
        ImGui::EndChild();
    }
    ImGui::End();
    ImGui::Render();
}
static void frames(int n) { while (n--) frame(); }
static void press(ImGuiKey k) {
    ImGui::GetIO().AddKeyEvent(k, true), frames(2);
    ImGui::GetIO().AddKeyEvent(k, false), frames(2);
}
// The cursor on the page's last row, as a player with a controller has it; then the box.
static void to_the_end(void) {
    ImGui::FocusWindow(ImGui::FindWindowByName("menu"));
    frames(2);
    for (int i = 0; i < 60 && GImGui->NavId != last_row; i++) press(ImGuiKey_GamepadDpadDown);
    frames(30);
    CHECK(GImGui->NavId == last_row && scrolled > 200);
}
static void answer(int state) {
    box_open = true, frames(3);
    pick = state, frames(60);   // a second later: the cursor must not have pulled the page back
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
    waiting = 1, frames(3);
    to_the_end();
    answer(CAT_RESTART_WAIT_SAVE);
    CHECK(scrolled == 0);                    // the answer is in view
    CHECK(GImGui->NavId == bar_button);      // and the cursor on Don't restart
    CHECK(GImGui->NavCursorVisible);
    to_the_end();                            // once: the player goes on down the page
    frames(60);
    CHECK(scrolled > 200);
    answer(CAT_RESTART_FAILED);
    CHECK(scrolled == 0);

    state_now = CAT_RESTART_WAIT_SAVE, frames(3);
    press(ImGuiKey_GamepadFaceDown);
    CHECK(state_now == CAT_RESTART_IDLE);    // Don't restart; the change still waits, and its button is there
    CHECK(GImGui->NavId == bar_button);
    state_now = CAT_RESTART_WAIT_SAVE, frames(3);
    waiting = 0, frames(3);                  // the change was put back: no restart, and the cursor is on something that is there
    CHECK(state_now == CAT_RESTART_IDLE);
    CHECK(GImGui->NavId == first_row);
    CHECK(scrolled == 0);

    waiting = 1, state_now = CAT_RESTART_FAILED, frames(3);
    waiting = 0, frames(3);                  // nothing waits any more: the failure is no news for the next change
    CHECK(state_now == CAT_RESTART_IDLE);

    catalog_restart_request(), frames(3);    // Restart now from the load order: nothing waits, nothing is asked
    waiting = 1, frames(3);
    CHECK(!GImGui->OpenPopupStack.Size);
    catalog_restart_request(), frame();
    CHECK(GImGui->OpenPopupStack.Size == 1); // in the world: the bar's question
    ImGui::ClosePopupToLevel(0, false), frames(3);

    waiting = 0, state_now = CAT_RESTART_IDLE, bar_button = 0, frames(3);
    CHECK(!bar_button);                      // nothing waits: no bar
    new_order = 1, frames(60);
    CHECK(bar_button);                       // the load order alone waits too
    catalog_restart_request(), frame();
    CHECK(GImGui->OpenPopupStack.Size == 1);
    ImGui::ClosePopupToLevel(0, false), new_order = 0, frames(60);

    // a restart into a start without mods waits, or has failed, with no change of a mod: it isn't called off
    waiting = 0, into = MOD_WISH_WITHOUT, state_now = CAT_RESTART_WAIT_SAVE, frames(3);
    CHECK(state_now == CAT_RESTART_WAIT_SAVE);
    state_now = CAT_RESTART_FAILED, frames(3);
    CHECK(state_now == CAT_RESTART_FAILED);
    into = 0, frames(3);
    CHECK(state_now == CAT_RESTART_IDLE);

    without_mods = 1, frames(3);             // the line of a start without mods stands there, and its button takes the cursor
    to_the_end();
    answer(CAT_RESTART_WAIT_SAVE);
    CHECK(scrolled == 0);
    CHECK(GImGui->NavId == bar_button);
    without_mods = 0, state_now = CAT_RESTART_IDLE, frames(3);

    page_open = false, waiting = 1, frames(3);   // asked for in the catalog, then the page opens: it stays where it is
    state_now = CAT_RESTART_WAIT_SAVE, frames(3);
    page_open = true, scroll_to = 200, frames(5);
    CHECK(scrolled == 200);
    puts(failures ? "failed" : "ok");
    return failures != 0;
}
