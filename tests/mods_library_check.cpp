// The F1 Mods tab's library list on its own (runtime/ui/mods_page.cpp, library), drawn headless by ImGui from a made-up
// view of the mods folder, for tests/mods_library_test.py: an entry's parts sit under one row that starts shut and
// opens on a click, they show without the entry's name in front, and the list scrolls in a box that takes at most
// its share of the page. Prints "ok <n>" or one "FAIL <check>" per failure; the exit code is the failure count.
#define XCX_MOD_UI_TESTING
#include "../runtime/ui/mods_page.cpp"
static bool banner;   // the mod catalog's banner over the list: here only where a check asks for it, as a button (the real one: tests/mod_catalog_grid_test.py)
bool catalog_launch_pad(float,bool focus_first) {
    if(!banner)return false;
    ImGui::Button("Banner");
    if(focus_first)ImGui::SetFocusID(ImGui::GetItemID(),ImGui::GetCurrentWindow());
    return focus_first;
}
#include <cstdlib>
#include <cstddef>
#include <cstdint>

// What mods_page.cpp calls besides ImGui and the menu text, as the game would answer with no Lua mods and nothing
// merged. Weak, so the file links whichever of these the page calls.
static ModLibView test_view;
extern "C" {
__attribute__((weak)) void modlib_snapshot(ModLibView *v) { *v = test_view; }
__attribute__((weak)) void modlib_refresh(void) {}
__attribute__((weak)) int mod_in_play(const char *dir) { return strstr(dir, "live") != nullptr; }
__attribute__((weak)) const char *romfs_mods_dir(void) { return "mods"; }
// the test hooks are off here (XCX_NAV_TRACE's call sits behind TEST_HOOKS_ON())
__attribute__((weak)) int g_test_hooks;
__attribute__((weak)) int test_key_set(const char *) { return 0; }
__attribute__((weak)) void rt_log(const char *, ...) {}
static int installs;
__attribute__((weak)) void modlib_install(const char *) { installs++; }
static int removals;
__attribute__((weak)) void modlib_remove(const char *) { removals++; }
static char switched[65];   // the last modlib_set_enabled, as "<id> <on>"
__attribute__((weak)) int modlib_set_enabled(const char *id, int on) { return snprintf(switched, sizeof switched, "%s %d", id, on) > 0; }
static ModLibAsk test_ask;   // the question an install left
static int answered = -1;
__attribute__((weak)) int modlib_ask(ModLibAsk *q) { *q = test_ask; return q->why != MODLIB_ASK_NONE; }
__attribute__((weak)) void modlib_answer(int replace) { answered = replace; }
static int lua_status = -1;   // a Lua mod "lua" on the page, with this status (MOD_LOADED, MOD_DISABLED); -1: none
__attribute__((weak)) void mod_ui_snapshot(ModSnapshot *out) {
    memset(out, 0, sizeof *out);
    if (lua_status < 0) return;
    out->count = 1;
    snprintf(out->mods[0].id, sizeof out->mods[0].id, "lua");
    out->mods[0].status = lua_status;
}
__attribute__((weak)) void mod_ui_snapshot_since(ModSnapshot *out) { mod_ui_snapshot(out); }
// runtime/mod_data_pages.c: mod "paged" has a settings page of three rows (the second shown only on the list's
// second option); runtime/mod_page.c's texts: none
static char page_set[96];   // the last mod_data_page_set, as "<mod> <field> <value> <done>"
static int page_sets, page_saves;   // how many calls, and how many of them finished a change (done)
static int paged_level = 4;  // the "level" row's value, as mod_data_page_set left it
static int paged_note;       // its note about the stored values (MOD_NOTE_*), in a language that is not the menu's now
static ModView paged_view() {
    ModView v;
    memset(&v, 0, sizeof v);
    snprintf(v.id, sizeof v.id, "paged");
    snprintf(v.title, sizeof v.title, "Paged options");
    v.page_version = 2, v.field_count = 3, v.status = MOD_LOADED;
    v.note_kind = paged_note;
    if (paged_note) snprintf(v.save_note, sizeof v.save_note, "Gespeichert");
    ModField *f = v.fields;
    snprintf(f[0].id, sizeof f[0].id, "mode"), snprintf(f[0].label, sizeof f[0].label, "Mode");
    f[0].type = MOD_ENUM, f[0].option_count = 2, f[0].maximum = 1;
    snprintf(f[0].options[0].id, 65, "calm"), snprintf(f[0].options[0].label, 97, "Calm");
    snprintf(f[0].options[1].id, 65, "loud"), snprintf(f[0].options[1].label, 97, "Loud");
    snprintf(f[1].id, sizeof f[1].id, "extra"), snprintf(f[1].label, sizeof f[1].label, "Extra");
    f[1].type = MOD_BOOL, f[1].maximum = 1, f[1].shown_field = 1, f[1].shown_value = 1;
    snprintf(f[2].id, sizeof f[2].id, "level"), snprintf(f[2].label, sizeof f[2].label, "Level");
    f[2].type = MOD_INTEGER, f[2].maximum = 9, f[2].value = paged_level, f[2].next_start = 1;
    return v;
}
int mod_data_page(const char *id, ModView *out) {
    if (strcmp(id, "paged")) return 0;
    *out = paged_view();
    return 1;
}
int mod_data_page_set(const char *id, const char *field, int value, int done) {
    snprintf(page_set, sizeof page_set, "%s %s %d %d", id, field, value, done);
    page_sets++, page_saves += done != 0;
    if (!strcmp(field, "level")) paged_level = value;
    return 1;
}
int mod_ui_text(const char *, const char *, const char *, char *, size_t) { return 0; }
__attribute__((weak)) void mod_ui_interaction(int) {}
__attribute__((weak)) int rt_mods_ui_submit(const ModAction *) { return 0; }
__attribute__((weak)) int rt_mods_ui_intent(const struct ModIntent *) { return 0; }
__attribute__((weak)) int rt_mods_author_on(void) { return 0; }
__attribute__((weak)) int romfs_mods_priority(char (*)[65], int) { return 0; }
__attribute__((weak)) int romfs_mods_move(const char *, int) { return 0; }
static uint32_t mods_generation = 1;
static bool broken, late;   // the mod "alpha" has a .wasm the game can't use; or its library was made in this run
__attribute__((weak)) int romfs_mods_unmet(const char *id, char *why, size_t cap) {
    const bool is = broken && !strcmp(id, "alpha");
    if (why && cap) snprintf(why, cap, "%s", is ? "the file is damaged: it ends too early" : "");
    return is ? ROMFS_MOD_UNBUILT : late && !strcmp(id, "alpha") ? ROMFS_MOD_READY : 0;
}
__attribute__((weak)) uint32_t romfs_mods_generation(void) { return mods_generation; }
__attribute__((weak)) int romfs_mods_tables_changed(void) { return 0; }
__attribute__((weak)) int bdat_merge_status(int, char *, size_t, int *) { return 0; }
// runtime/mod_status.c's lines: one for alpha and one for beta (which is off) while status_shown
static bool status_shown;
int mod_status_line(const char *id, char *out, size_t cap) {
    const char *line = !status_shown ? "" : !strcmp(id, "alpha") ? "Level 3, 120 points to the next"
                                          : !strcmp(id, "beta") ? "a line for a mod that is off"
                                          : !strcmp(id, "gamma") ? "No save loaded"
                                          : !strncmp(id, "tweaks.p", 8) ? "a part's line"
                                          : !strcmp(id, "lua") ? "a Lua mod's line" : "";
    snprintf(out, cap, "%s", line);
    return line[0] != 0;
}
__attribute__((weak)) int bdat_merge_mod_tag(const char *, char *out, size_t, int *flags) {
    out[0] = 0;
    if (flags) *flags = 0;
    return 0;
}
__attribute__((weak)) int romfs_mod_has_other_files(const char *) { return 0; }
__attribute__((weak)) int romfs_mods_set(const char *, int) { return 0; }
// The Mod priority section's calls (#193's merges, restart and list changes), all idle here: this test is about the
// library list above it (tests/mods_priority_check.cpp tests that section)
__attribute__((weak)) void romfs_mods_check_files(void) {}
__attribute__((weak)) int romfs_mods_list_changed(void) { return 0; }
__attribute__((weak)) int romfs_mod_changed(const char *) { return 0; }
__attribute__((weak)) int romfs_mods_restore_list(void) { return 0; }
__attribute__((weak)) int romfs_mods_premerge(void) { return 0; }
__attribute__((weak)) int romfs_mods_premerge_state(void) { return 0; }
// The game version a mod made for other versions is compared with (runtime/mod_whole.c)
__attribute__((weak)) const char *mod_whole_game_version(void) { return "2.0.0"; }
__attribute__((weak)) int romfs_mods_auto_merge(void) { return 0; }
__attribute__((weak)) void romfs_mods_set_auto_merge(int) {}
__attribute__((weak)) int romfs_game_in_world(void) { return 0; }
__attribute__((weak)) void modlib_reread_enabled(void) {}
// runtime/mod_ids.c's Mods tab lines: no numbers handed out in this test
__attribute__((weak)) int mod_ids_status(int, char *, size_t, int *) { return 0; }
// runtime/map_overlay.c's Mods tab lines: no map pieces in this test
__attribute__((weak)) int map_overlay_state(void) { return 0; }
__attribute__((weak)) int map_overlay_line(int, char *, size_t, int *) { return 0; }
__attribute__((weak)) int map_overlay_changed(void) { return 0; }
__attribute__((weak)) int rt_restart_game(void) { return 0; }
__attribute__((weak)) int rt_restart_started(void) { return 0; }
__attribute__((weak)) int bdat_merge_mod_lines(const char *, int, char (*)[320], int *, int) { return 0; }
__attribute__((weak)) int bdat_merge_next_status(int, char *, size_t, int *) { return 0; }
__attribute__((weak)) int bdat_merge_next_mod_tag(const char *, char *out, size_t, int *flags) {
    if (out) out[0] = 0;
    if (flags) *flags = 0;
    return 0;
}
const char *cfg_value(const char *) { return "en"; }
unsigned cfg_version(void) { return 1; }
const char *ov_language(void) { return "en-US"; }
const char *plat_ui_language(void) { return "en"; }
int plat_font_path(const char *, char *, size_t, int, int *) { return 0; }
int64_t plat_file_size(const char *) { return -1; }
}
// option_rows.cpp's section heading, as the Classic menu style draws it (the page's layout is what this checks)
void opt_section(const char *title) { ImGui::SeparatorText(title); }

static int checks, failures;
static void verify(bool yes, const char *what) {
    ++checks;
    if (!yes) { ++failures; printf("FAIL %s\n", what); }
}

// The menu's window as ui/menu.cpp draws it around the page: a tab above, the page, and Continue under it.
static bool focus_tab, other_tab;   // other_tab: another tab shows, the page isn't drawn
static void frame(bool focus_first = false) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("Mods", nullptr, ImGuiWindowFlags_NoDecoration);
    ImGui::Button("Mods tab");
    if (focus_tab) {
        ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
        ImGui::SetNavCursorVisible(true);
        focus_tab = false;
    }
    float bottom = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y * 2;
    if (other_tab) ImGui::Button("a row of another tab");
    else mods_page(1.0f, bottom, focus_first);
    ImGui::Button("Continue");
    ImGui::End();
    ImGui::Render();
}

static void click(ImVec2 low, ImVec2 high) {
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((low.x + high.x) / 2, (low.y + high.y) / 2);
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMouseButtonEvent(0, false);
    frame();
}

static void row(const char *id, const char *name, int on, const char *group = "", const char *group_name = "") {
    ModLibRow &r = test_view.rows[test_view.count++];
    memset(&r, 0, sizeof r);
    snprintf(r.id, sizeof r.id, "%s", id);
    snprintf(r.name, sizeof r.name, "%s", name);
    strcpy(r.kind, "romfs");
    r.installed = 1;
    r.enabled = on;
    snprintf(r.group, sizeof r.group, "%s", group);
    snprintf(r.group_name, sizeof r.group_name, "%s", group_name);
}

static void press(ImGuiKey key) {   // a key down for a frame and up for one, as the menu's controller mapping sends
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(key, true);
    frame();
    io.AddKeyEvent(key, false);
    frame();
}

static bool has_row(const char *label) {
    for (int i = 0; i < lib_row_count; i++)
        if (!strcmp(lib_rows[i], label)) return true;
    return false;
}

int main() {
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 720);
    io.DeltaTime = 1.0f / 60;
    io.IniFilename = nullptr;
    io.Fonts->Build();

    // three mods of their own and an entry in six parts, two of them on; one part's library.ini predates group_name
    row("alpha", "Alpha", 1);
    static const char *const parts[] = {"Probe tweak", "Treasure sensor up", "Earlier missions", "More multiguns",
                                        "Target appendages more", "Time attack and support mission tweaks"};
    for (int i = 0; i < 6; i++) {
        char id[65], name[96];
        snprintf(id, sizeof id, "tweaks.p%d", i);
        snprintf(name, sizeof name, "Tweaks mod: %s", parts[i]);
        row(id, name, i < 2, "tweaks", i == 5 ? "" : "Tweaks mod");
    }
    row("beta", "Beta", 0);
    row("gamma", "Gamma", 1);
    test_view.state = MODLIB_IDLE;
    test_view.generation = 1;
    frame();
    frame();
    verify(lib_group_count == 1, "the parts make one entry row");
    verify(lib_group_count && !strcmp(lib_groups[0], "Tweaks mod"), "the entry row is called by the entry's name");
    verify(lib_group_count && !strcmp(lib_group_state[0], "2 of 6 parts on"), "the entry row counts the parts on");
    verify(lib_row_count == 3, "the entry starts shut: only the mods of their own are rows");
    verify(!has_row("Probe tweak") && has_row("Alpha") && has_row("Gamma"), "shut, the parts are not drawn");

    // a feature's status line (mod_status.h): under its row and at the top of its pane, only while the mod is on
    verify(lib_status_count == 0 && !lib_pane_status[0], "no status line before a feature sets one");
    status_shown = true;
    frame();
    verify(lib_status_count == 2 && !strcmp(lib_status_row[0], "alpha") &&
           !strcmp(lib_status[0], "Level 3, 120 points to the next") && !strcmp(lib_status_row[1], "gamma"),
           "the status lines show under their mods' rows, not under beta's (off)");
    verify(!strcmp(lib_pane_mod, "alpha") && !strcmp(lib_pane_status, "Level 3, 120 points to the next"),
           "the picked mod's pane shows its status line too");
    click(lib_group_low[0], lib_group_high[0]);
    verify(lib_status_count == 4 && !strcmp(lib_status_row[1], "tweaks.p0") && !strcmp(lib_status_row[2], "tweaks.p1"),
           "opened, the two parts that are on show their lines too (four rows with a line)");
    click(lib_group_low[0], lib_group_high[0]);
    lua_status = MOD_LOADED;
    frame();
    verify(!strcmp(lua_page_status, "a Lua mod's line"), "a Lua mod's settings page shows its line while it runs");
    lua_status = MOD_DISABLED;
    frame();
    verify(!lua_page_status[0], "a disabled Lua mod's page shows none");
    lua_status = -1;
    status_shown = false;
    frame();
    verify(lib_status_count == 0 && !lib_pane_status[0], "a line taken away leaves the row");
    // why a mod is not used: its pane has the whole reason, which the narrow list may cut
    verify(!lib_pane_needs[0], "a reason with nothing wrong");
    broken = true, mods_generation++;
    frame();
    verify(!strcmp(lib_pane_mod, "alpha") && strstr(lib_pane_needs, "it ends too early"), "the picked mod's pane does not say why it is not used");
    broken = false, late = true, mods_generation++;
    frame();
    verify(strstr(lib_pane_needs, "next start"), "nothing says that a mod made ready in this run needs a restart");
    late = false, mods_generation++;
    frame();
    verify(!lib_pane_needs[0], "the reason stays after it is gone");

    // the line about game files (the next area, saves): not for a mod of ours that has none
    ModLibRow &alpha = test_view.rows[0];
    verify(!strcmp(lib_pane_mod, "alpha") && !strcmp(alpha.id, "alpha") && !strcmp(lib_pane_kind, menu_text(UI_MODS_KIND_ROMFS)),
           "a game-file mod's pane says when switching applies");
    alpha.builtin = 1;
    frame();
    verify(!strcmp(lib_pane_kind, menu_text(UI_MODS_KIND_ROMFS)), "and so does one of ours with game files");
    alpha.no_files = 1;
    frame();
    verify(!lib_pane_kind[0], "one of ours without game files says nothing about them");
    alpha.builtin = alpha.no_files = 0;

    // the question before an install replaces a folder: in its mod's pane alone, in the place of that mod's buttons
    snprintf(test_ask.id, sizeof test_ask.id, "beta");
    snprintf(test_ask.name, sizeof test_ask.name, "Beta");
    snprintf(test_ask.old_name, sizeof test_ask.old_name, "Mine");
    snprintf(test_ask.version, sizeof test_ask.version, "1.1");
    test_ask.why = MODLIB_ASK_HAND;
    frame();
    verify(!lib_ask[0], "another mod's pane doesn't ask");
    snprintf(test_ask.id, sizeof test_ask.id, "alpha");
    snprintf(test_ask.name, sizeof test_ask.name, "Alpha");
    lib_on_id = 0;
    frame();
    verify(!strcmp(lib_ask, "This replaces the copy of Mine that was put in the mods folder by hand."), "a folder put there by hand");
    verify(!strcmp(lib_ask_title, "Update Alpha 1.1"), "it is called as the button that was pressed");
    verify(!lib_on_id, "the mod's own buttons wait for the answer");
    test_ask.why = MODLIB_ASK_OTHER;
    frame();
    verify(!strcmp(lib_ask, "This replaces Mine, which uses the same id. Its saved values go to the new mod."), "another mod with the id");
    snprintf(test_ask.old_author, sizeof test_ask.old_author, "Bob");
    frame();
    verify(strstr(lib_ask, "Mine by Bob,") != nullptr, "and its author, when known");
    click(lib_ask_low[0], lib_ask_high[0]);
    verify(answered == 1, "Replace");
    click(lib_ask_low[1], lib_ask_high[1]);
    verify(answered == 0, "Cancel");
    test_ask.why = MODLIB_ASK_NONE;
    frame();
    verify(!lib_ask[0] && lib_on_id, "answered: the buttons are back");

    // what this game can't install: the button is gray and the reason beside it
    const ModLibRow had = alpha;
    alpha.in_library = 1;
    static const char *const unmet[][2] = {{"", ""}, {"install", "It needs a newer XCX Recomp."}, {"needs", "It needs a newer XCX Recomp."},
        {"globe", "This game lacks what it needs (globe): turn that on, or get a newer XCX Recomp."}};
    for (int installed = 0; installed < 2; installed++)
        for (const auto &u : unmet) {
            alpha.installed = alpha.update = installed;
            snprintf(alpha.unmet, sizeof alpha.unmet, "%s", u[0]);
            installs = 0;
            frame();
            click(lib_install_low, lib_install_high);
            verify(!strcmp(lib_unmet, u[1]), "why it can't be installed");
            verify(installs == !u[0][0], "a gray Install or Update does nothing");
        }
    alpha = had;
    frame();

    // an entry only its own page or XCX Setup installs is no row, unless it is installed
    row("by-hand", "By hand", 0);
    test_view.rows[test_view.count - 1].installed = 0;
    test_view.rows[test_view.count - 1].manual = 1;
    test_view.generation++;
    frame();
    verify(!has_row("By hand"), "a mod the game can't install is not offered");
    test_view.rows[test_view.count - 1].installed = 1;
    frame();
    verify(has_row("By hand"), "installed, it is listed");
    test_view.count--;
    test_view.generation++;
    frame();

    click(lib_group_low[0], lib_group_high[0]);
    verify(lib_row_count == 9, "a click opens the entry on its six parts");
    verify(has_row("Probe tweak") && has_row("Time attack and support mission tweaks"),
           "the parts show without the entry's name in front, by group_name or by the name before \": \"");
    verify(!has_row("Tweaks mod: Probe tweak"), "no part keeps the entry's name in its row");
    click(lib_group_low[0], lib_group_high[0]);
    verify(lib_row_count == 3, "a second click shuts it");

    // a short list takes only its rows; a long one scrolls in a box no taller than its share of the page
    float short_box = lib_box_height;
    verify(short_box > 0 && short_box < lib_box_max, "a short list's box fits its rows");
    for (int i = 0; i < 40; i++) {
        char id[65], name[96];
        snprintf(id, sizeof id, "mod%02d", i);
        snprintf(name, sizeof name, "Mod %02d", i);
        row(id, name, 0);
    }
    test_view.generation++;
    frame();
    frame();
    verify(lib_box_height <= lib_box_max + 1 && lib_box_height > short_box, "a long list's box stops at its share");
    verify(lib_box_max <= 720 * 0.7f + 1, "the box's share is at most about two thirds of the page");

    // a controller (or the arrow keys) reaches the picked mod's On box from its row, even when the mod's text puts the
    // box well below the row: Right goes over to it, and pressing it switches the mod
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;   // as ui/menu.cpp says while a controller is connected
    snprintf(test_view.rows[0].description, sizeof test_view.rows[0].description, "%s",
             "A long description that wraps over several lines in the right-hand column, so the buttons under it sit "
             "well below the first rows of the list. It goes on for a while, as real mods' descriptions do, with more "
             "text about what it changes and how, and a note about what it needs to work, and still more after that.");
    test_view.generation++;
    switched[0] = 0;
    frame(true);   // arriving at the tab, as ui/menu.cpp asks for its first row
    frame();
    frame();
    verify(GImGui->NavWindow && strstr(GImGui->NavWindow->Name, "library_rows") && GImGui->NavCursorVisible &&
               !switched[0],
           "arriving at the tab highlights the picked mod's row, as the other tabs' first row, pressing nothing");
    // with the controller only, as in game
    auto step = [&](ImGuiKey key) { press(key); frame(); };   // the list is drawn before the pane: a frame to land
    switched[0] = 0;
    step(ImGuiKey_GamepadDpadRight);
    verify(GImGui->NavId == lib_on_id && !switched[0],
           "Right on the d-pad goes from the picked row to its On box, switching nothing");
    step(ImGuiKey_GamepadFaceDown);
    verify(!strcmp(switched, "alpha 0"), "and A presses it");
    step(ImGuiKey_GamepadDpadLeft);
    verify(GImGui->NavId != lib_on_id && GImGui->NavWindow && strstr(GImGui->NavWindow->Name, "library_rows"),
           "Left goes back to the list");
    // a button that goes away under the controller's cursor: the cursor goes to what is there then, not to nothing
    auto cursor = [&](ImVec2 low, ImVec2 high) {   // on the button drawn there
        const ImRect r = GImGui->NavWindow ? ImGui::WindowRectRelToAbs(GImGui->NavWindow, GImGui->NavWindow->NavRectRel[0]) : ImRect();
        return GImGui->NavCursorVisible && GImGui->NavIdIsAlive && ImRect(low, high).Contains(r.GetCenter());
    };
    auto settle = [&] { for (int k = 0; k < 4; k++) frame(); };
    const ModLibRow before = test_view.rows[0];
    test_view.rows[0].in_library = test_view.rows[0].update = 1;
    settle();
    step(ImGuiKey_GamepadDpadRight);
    installs = 0;
    step(ImGuiKey_GamepadFaceDown);
    verify(installs == 1, "A on Update");
    test_view.state = MODLIB_WORKING;   // the buttons are gray while it reads the folder
    settle();
    test_view.state = MODLIB_IDLE;
    test_ask.why = MODLIB_ASK_CHANGED;
    settle();
    verify(cursor(lib_ask_low[1], lib_ask_high[1]), "the question comes up with the cursor on Cancel");
    answered = -1;
    step(ImGuiKey_GamepadFaceDown);
    verify(answered == 0, "so A at once is Cancel");
    test_ask.why = MODLIB_ASK_NONE;
    settle();
    verify(cursor(lib_install_low, lib_install_high), "after the answer the cursor is on Update");
    step(ImGuiKey_GamepadFaceDown);
    test_ask.why = MODLIB_ASK_CHANGED;
    settle();
    step(ImGuiKey_GamepadDpadLeft);
    verify(cursor(lib_ask_low[0], lib_ask_high[0]), "Left goes to Replace");
    step(ImGuiKey_GamepadDpadRight);
    verify(cursor(lib_ask_low[1], lib_ask_high[1]), "and Right back to Cancel");
    step(ImGuiKey_GamepadDpadLeft);
    step(ImGuiKey_GamepadFaceDown);
    verify(answered == 1, "A on Replace replaces");
    test_ask.why = MODLIB_ASK_NONE;
    test_view.rows[0].update = 0;   // the update is in: its button is gone too
    settle();
    verify(GImGui->NavId == lib_on_id && GImGui->NavCursorVisible, "updated, the cursor is on the On box");
    step(ImGuiKey_GamepadDpadRight);
    removals = 0;
    step(ImGuiKey_GamepadFaceDown);
    settle();
    verify(!removals, "Remove asks to press again");
    step(ImGuiKey_GamepadFaceDown);
    verify(removals == 1, "and A does, with the cursor still on it");
    test_view.rows[0].installed = 0;
    settle();
    verify(cursor(lib_install_low, lib_install_high), "removed, the cursor is on Install");
    step(ImGuiKey_GamepadFaceDown);
    test_ask.why = MODLIB_ASK_HAND;   // and with the mouse: no cursor appears
    settle();
    click(lib_ask_low[1], lib_ask_high[1]);
    test_ask.why = MODLIB_ASK_NONE;
    settle();
    verify(!GImGui->NavCursorVisible, "a click brings no cursor");
    test_view.rows[0] = before;
    frame(true);
    frame();
    frame();
    // the mod is gone from the list, as a removed one the library doesn't have: the row picked in its place has the cursor
    step(ImGuiKey_GamepadDpadRight);
    static ModLibView whole;   // too large for the stack
    whole = test_view;
    test_view.count--;
    memmove(&test_view.rows[0], &test_view.rows[1], sizeof test_view.rows[0] * (size_t)test_view.count);
    test_view.generation++;
    settle();
    verify(GImGui->NavIdIsAlive && GImGui->NavCursorVisible && GImGui->NavWindow && strstr(GImGui->NavWindow->Name, "library_rows"),
           "the mod is gone: the cursor is in the list");
    test_view = whole;
    test_view.generation++;
    frame();
    for (int k = 0; k < 60 && strcmp(lib_pane_mod, "alpha"); k++) step(ImGuiKey_GamepadDpadUp);
    step(ImGuiKey_GamepadDpadDown);   // the Tweaks entry's row
    step(ImGuiKey_GamepadDpadDown);   // Beta
    switched[0] = 0;
    step(ImGuiKey_GamepadDpadRight);
    step(ImGuiKey_GamepadFaceDown);
    verify(!strcmp(switched, "beta 1"), "Down to another mod, Right picks it and goes to its pane, A turns it on");
    // the arrow keys work the same way
    step(ImGuiKey_LeftArrow);
    switched[0] = 0;
    step(ImGuiKey_RightArrow);
    step(ImGuiKey_Space);
    verify(!strcmp(switched, "beta 1"), "the arrow keys and Space do the same");

    // switching to the tab with R1 from another tab: the picked row has the cursor, and Down goes to the next row, also
    // when the picked mod is the last row in view in the list box. Pick that one first: down until a row's line sits
    // at the box's bottom, then A.
    for (int k = 0; k < 20 && lib_focus_line_bottom < lib_box_bottom - 60; k++) step(ImGuiKey_GamepadDpadDown);
    step(ImGuiKey_GamepadFaceDown);
    other_tab = true;
    frame();
    frame();
    other_tab = false;
    frame(true);
    frame();
    ImGuiID arrived = GImGui->NavId;
    int at = 0;
    while (at < nlist && list_rows[at] != arrived) at++;
    verify(at < nlist - 1, "arriving with R1, the picked row has the cursor");
    step(ImGuiKey_GamepadDpadDown);
    verify(at < nlist - 1 && GImGui->NavId == list_rows[at + 1], "the first Down goes to the next row in the list");
    step(ImGuiKey_GamepadDpadUp);
    verify(GImGui->NavId == arrived, "and Up back to the picked row");
    // from the list's first row, Up leaves the list as ImGui's own move does (to the tabs)
    for (int k = 0; k < 60 && GImGui->NavId != list_rows[0]; k++) step(ImGuiKey_GamepadDpadUp);
    verify(GImGui->NavId == list_rows[0], "Up walks the list to its first row");
    verify(!strcmp(lib_pane_mod, "alpha"), "the pane shows the row the cursor is on, without A");
    step(ImGuiKey_GamepadDpadDown);   // the Tweaks entry's row: the pane stays on Alpha
    step(ImGuiKey_GamepadDpadDown);
    verify(!strcmp(lib_pane_mod, "beta"), "moving down to Beta shows Beta in the pane");
    step(ImGuiKey_GamepadDpadUp);
    step(ImGuiKey_GamepadDpadUp);
    step(ImGuiKey_GamepadDpadUp);
    verify(GImGui->NavWindow && !strstr(GImGui->NavWindow->Name, "library_rows"),
           "Up from the first row leaves the list");

    // arriving on a frame where the list can't take the focus yet (here: the library still loading, no rows), the
    // request holds and the picked row takes it once it is drawn
    other_tab = true;
    frame();
    frame();
    other_tab = false;
    int rows = test_view.count;
    test_view.count = 0;
    test_view.state = MODLIB_LOADING;
    test_view.generation++;
    frame(true);
    test_view.count = rows;
    test_view.state = MODLIB_IDLE;
    test_view.generation++;
    frame();
    frame();
    verify(GImGui->NavWindow && strstr(GImGui->NavWindow->Name, "library_rows") && GImGui->NavCursorVisible,
           "an arrival the list can't take at once still lands on the picked row");

    // Down from the menu's tab goes to the library's picked row, not to Continue under the page
    focus_tab = true;
    frame();
    frame();
    step(ImGuiKey_GamepadDpadDown);
    verify(GImGui->NavWindow && strstr(GImGui->NavWindow->Name, "library_rows"),
           "Down from the tab goes into the library list");

    // nothing in the library (offline) and no Lua mods: Down from the tab lands on Refresh; while it loads (Refresh
    // can't be pressed), on the catalog's banner, which is always there
    rows = test_view.count;
    test_view.count = 0;
    test_view.generation++;
    focus_tab = true;
    frame();
    frame();
    step(ImGuiKey_GamepadDpadDown);
    frame();
    verify(GImGui->NavWindow && strstr(GImGui->NavWindow->Name, "##mods_page") && GImGui->NavCursorVisible,
           "an empty library: Down from the tab reaches its Refresh");
    test_view.state = MODLIB_LOADING;
    test_view.generation++;
    focus_tab = banner = true;
    frame();
    frame();
    step(ImGuiKey_GamepadDpadDown);
    frame();
    verify(GImGui->NavWindow && strstr(GImGui->NavWindow->Name, "##mods_page") && GImGui->NavId == GImGui->NavWindow->GetID("Banner"),
           "a loading, empty library: Down from the tab reaches the banner");
    banner = false;
    test_view.state = MODLIB_IDLE;
    test_view.count = rows;
    test_view.generation++;
    focus_tab = true;   // back into the list for the checks below
    frame();
    frame();
    step(ImGuiKey_GamepadDpadDown);

    // a title too long for the list's width takes two lines; a short one one
    row("longname", "A mod with a long name that runs on past the width of the list, as some real mods' names do", 0);
    test_view.generation++;
    frame();
    frame();
    verify(lib_wrapped == 1, "only the long title wraps to a second line");

    // going down the long list with the d-pad, each row's line under its name (On, Off) stays in view
    step(ImGuiKey_GamepadDpadLeft);   // back in the list
    bool line_shows = true;
    for (int k = 0; k < 30; k++) {
        step(ImGuiKey_GamepadDpadDown);
        line_shows &= lib_focus_line_bottom > 0 && lib_focus_line_bottom <= lib_box_bottom + 1;
    }
    verify(line_shows, "the d-pad down the list keeps each row's On / Off line in view");

    // a mod with a settings page (runtime/mod_data_pages.c): its rows under the On box; Down from the On box goes to
    // the page's first row (ImGui's own move would take the nearer list row in the next column), Down again to the
    // next row shown, Up back; a mod that is off shows its page greyed
    row("paged", "Paged", 1);
    test_view.generation++;
    frame();
    for (int k = 0; k < 80 && strcmp(row_focused, "paged"); k++) step(ImGuiKey_GamepadDpadDown);
    verify(!strcmp(row_focused, "paged"), "the d-pad reaches the mod with a settings page");
    step(ImGuiKey_GamepadDpadRight);
    verify(GImGui->NavId == lib_on_id, "Right goes to its On box");
    auto widget = [&](const char *field) -> const ModsWidget * {
        for (int i = 0; i < mods_widget_count; i++)
            if (!strcmp(mods_widgets[i].mod, "paged") && !strcmp(mods_widgets[i].field, field)) return &mods_widgets[i];
        return nullptr;
    };
    verify(widget("mode") && widget("level") && !widget("extra"), "the page's rows show, the hidden one left out");
    paged_note = MOD_NOTE_SAVED;
    frame();
    verify(!data_page_note[0], "a plain Saved is not shown, in whatever language it was written");
    paged_note = MOD_NOTE_SAVED_COPY;
    frame();
    verify(!strcmp(data_page_note, "Gespeichert"), "every other note is");
    paged_note = 0;
    frame();
    step(ImGuiKey_GamepadDpadDown);
    verify(widget("mode") && GImGui->NavId == widget("mode")->id, "Down from the On box goes to the page's first row");
    step(ImGuiKey_GamepadDpadDown);
    verify(widget("level") && GImGui->NavId == widget("level")->id, "Down again to the next row shown");
    // the slider held (A), moved twice and let go (A): each move kept, one save at the end
    page_sets = page_saves = 0;
    step(ImGuiKey_GamepadFaceDown);
    step(ImGuiKey_GamepadDpadRight);
    step(ImGuiKey_GamepadDpadRight);
    verify(page_sets == 2 && !page_saves && !strcmp(page_set, "paged level 6 0"), "a held slider's moves are kept, not saved");
    step(ImGuiKey_GamepadFaceDown);
    frame();
    verify(page_sets == 3 && page_saves == 1 && !strcmp(page_set, "paged level 6 1"), "letting it go saves it once");
    step(ImGuiKey_GamepadDpadUp);
    step(ImGuiKey_GamepadDpadUp);
    verify(GImGui->NavId == lib_on_id, "Up goes back to the On box");
    verify(!widget("mode")->disabled, "a mod that is on: its rows can be changed");
    test_view.rows[test_view.count - 1].enabled = 0;
    test_view.generation++;
    frame();
    frame();
    verify(widget("mode") && widget("mode")->disabled && widget("level")->disabled,
           "a mod that is off: its page shows greyed");

    ImGui::DestroyContext();
    if (!failures) printf("ok %d\n", checks);
    return failures;
}
