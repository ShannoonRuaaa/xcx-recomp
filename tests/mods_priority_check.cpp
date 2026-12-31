// The F1 Mods tab's Mod priority section on its own (runtime/ui/mods_page.cpp, mod_priority), drawn headless by ImGui
// from a made-up mod list and merge status, for tests/mods_priority_test.py: the mods listed by their names, Up moving
// one, the merge lines in their looks (left out, caveat, grey for mods that add nothing or are partly alike) and the
// restart line once the list differs from what the game merged at start-up. Prints "ok <n>" or one "FAIL <check>" per
// failure; the exit code is the failure count. Also each row's tag of what the merges said about it, Turn off, and
// The merge ahead: merging, then the next start's lines and tags in place of this run's. And a row's note opening that mod's
// lines, Revert to the start-up list (restarting is the restart bar's, above the page), and the priority number in the
// library's picked mod.
#define XCX_MOD_UI_TESTING
#include "../runtime/ui/mods_page.cpp"
#include <algorithm>
#include <cstdlib>
#include <cstddef>
#include <cstdint>

// What mods_page.cpp calls besides ImGui and the menu text. Weak, so the file links whichever of these the page calls.
static uint32_t test_mods_gen = 1;
static ModLibView test_view;
static char test_ids[40][65];
static int test_n, test_changed;
static const char *test_status[8];
static int test_kind[8], test_nstatus;
static char moved[65];
static int moved_to = -1, writes;   // the place asked for; the calls of romfs_mods_move_to
static int test_write_ok = 1;   // what romfs_mods_move_to and romfs_mods_set answer: 0 = the list could not be written
extern "C" {
__attribute__((weak)) void modlib_snapshot(ModLibView *v) { *v = test_view; }
__attribute__((weak)) void modlib_refresh(void) {}
// the test hooks are off here (XCX_NAV_TRACE's call sits behind TEST_HOOKS_ON())
__attribute__((weak)) int g_test_hooks;
__attribute__((weak)) int test_key_set(const char *) { return 0; }
__attribute__((weak)) void rt_log(const char *, ...) {}
__attribute__((weak)) void modlib_install(const char *) {}
__attribute__((weak)) void modlib_remove(const char *) {}
static int lib_refuses;
static char lib_off[65];   // modlib_set_enabled(id, 0): the library's own switch
__attribute__((weak)) int modlib_set_enabled(const char *id, int on) {
    if (!on) snprintf(lib_off, sizeof lib_off, "%s", id);
    return !lib_refuses;
}
__attribute__((weak)) void mod_ui_snapshot(ModSnapshot *out) { memset(out, 0, sizeof *out); }
__attribute__((weak)) void mod_ui_snapshot_since(ModSnapshot *out) { memset(out, 0, sizeof *out); }
// settings pages (runtime/mod_data_pages.c, runtime/mod_page.c): none in this test
__attribute__((weak)) int mod_data_page(const char *, ModView *) { return 0; }
__attribute__((weak)) int mod_data_page_set(const char *, const char *, int, int) { return 0; }
__attribute__((weak)) int mod_ui_text(const char *, const char *, const char *, char *, size_t) { return 0; }
__attribute__((weak)) void mod_ui_interaction(int) {}
__attribute__((weak)) int rt_mods_ui_submit(const ModAction *) { return 0; }
__attribute__((weak)) int rt_mods_ui_intent(const struct ModIntent *) { return 0; }
__attribute__((weak)) int rt_mods_author_on(void) { return 0; }
__attribute__((weak)) int romfs_mods_priority(char (*ids)[65], int cap) {
    for (int i = 0; i < test_n && i < cap; i++) memcpy(ids[i], test_ids[i], 65);
    return test_n;
}
__attribute__((weak)) int romfs_mods_move_to(const char *id, int place) {   // as the real one: the others keep their order
    snprintf(moved, sizeof moved, "%s", id);
    moved_to = place;
    writes++;
    int at = 0;
    while (at < test_n && strcmp(test_ids[at], id)) at++;
    if (test_write_ok != 1 || at == test_n) return test_write_ok;
    char mod[65];
    memcpy(mod, test_ids[at], 65);
    for (; at < place; at++) memcpy(test_ids[at], test_ids[at + 1], 65);
    for (; at > place; at--) memcpy(test_ids[at], test_ids[at - 1], 65);
    memcpy(test_ids[at], mod, 65);
    return 1;
}
// the mods folder: what each mod is called in the merges' lines (runtime/bdat_merge_serve.c, label_of)
__attribute__((weak)) const char *romfs_mods_dir(void) { return "m"; }
__attribute__((weak)) uint8_t *plat_file_read(const char *path, uint64_t *size) {
    const char *t = !strcmp(path, "m/other/library.ini") ? "id = other\r\nname = Other mod\r\n" :
                    !strcmp(path, "m/whole.piece/library.ini") ? "name = Whole mod: Piece\n" :
                    !strcmp(path, "m/whole/library.ini") ? "name=Whole mod" : nullptr;
    *size = t ? strlen(t) : 0;
    return t ? (uint8_t *)strdup(t) : nullptr;
}
static uint64_t test_cat_gen;
__attribute__((weak)) uint64_t cat_generation(void) { return test_cat_gen; }
__attribute__((weak)) uint32_t romfs_mods_generation(void) { return test_mods_gen; }
__attribute__((weak)) int romfs_mods_tables_changed(void) { return test_changed; }
static int test_file_checks;   // romfs_mods_check_files calls: one per refresh, never one per row
__attribute__((weak)) void romfs_mods_check_files(void) { test_file_checks++; }
// runtime/map_overlay.c's Mods tab lines: no map pieces in this test
__attribute__((weak)) int map_overlay_state(void) { return 0; }
__attribute__((weak)) int map_overlay_line(int, char *, size_t, int *) { return 0; }
__attribute__((weak)) int map_overlay_changed(void) { return 0; }
__attribute__((weak)) int mod_in_play(const char *) { return 0; }   // these mods take effect at the next start
__attribute__((weak)) int mod_status_line(const char *, char *out, size_t cap) { if (cap) out[0] = 0; return 0; }   // no status lines here
static int test_ahead;   // romfs_mods_premerge_state
static const char *test_next[4];
static int test_nnext;
__attribute__((weak)) int romfs_mods_premerge_state(void) { return test_ahead; }
static int test_listchg, restores, rereads;
static int test_world;
__attribute__((weak)) int romfs_mods_list_changed(void) { return test_listchg; }
static int test_updated;   // "other" updated since start
__attribute__((weak)) int romfs_mod_changed(const char *id) { return test_updated && !strcmp(id, "other") ? 1 : 0; }
__attribute__((weak)) int romfs_mods_restore_list(void) { restores++; return 1; }
__attribute__((weak)) void modlib_reread_enabled(void) { rereads++; }
// the restart bar and the catalog calls mods_page makes (a Lua mod's menu entry opens its page):
// not drawn or reached here
__attribute__((weak)) int cat_find(const char *) { return -1; }
// the catalog knows "other" by another name than the library's; the rest it doesn't have
static const char *test_cat_name;
__attribute__((weak)) int cat_mod_name(const char *id, char *out, size_t cap) {
    const bool has = test_cat_name && !strcmp(id, "other");
    snprintf(out, cap, "%s", has ? test_cat_name : "");
    return has;
}
extern "C++" {   // ui/*.h: C++ declarations
__attribute__((weak)) bool catalog_restart_bar(float, bool) { return false; }
__attribute__((weak)) void catalog_mods_off_row(float) {}
__attribute__((weak)) void catalog_folder_draw(float, bool) {}
__attribute__((weak)) void catalog_window_show(bool, CatalogFrom) {}
__attribute__((weak)) void catalog_page_open(int, const char *) {}
}
__attribute__((weak)) int romfs_game_in_world(void) { return test_world; }
// "other" has one line of its own in the reports, the others none
__attribute__((weak)) int bdat_merge_mod_lines(const char *id, int next, char (*out)[320], int *kinds, int cap) {
    (void)next;
    if (strcmp(id, "other") || cap < 1) return 0;
    snprintf(out[0], 320, "%s", "bdat/common.bdat: left out: Other mod: a change");
    if (kinds) kinds[0] = 1;
    return 1;
}
// "needy" requires a capability this run lacks (runtime/romfs_mods.c's romfs_mods_unmet)
__attribute__((weak)) int romfs_mods_unmet(const char *id, char *why, size_t cap) {
    // "broken": its requires is no list; "numbered": it numbers what it adds (runtime/mod_strict.c)
    int unmet = !strcmp(id, "needy") ? 1 : !strcmp(id, "broken") ? 2 : !strcmp(id, "numbered") ? ROMFS_MOD_NUMBERED : 0;
    if (why && cap) snprintf(why, cap, "%s", unmet == 1 ? "globe" : unmet == ROMFS_MOD_NUMBERED ? "mod.json: the fix" : "");
    return unmet;
}
__attribute__((weak)) int romfs_mods_making(const char *, RomfsMaking *) { return 0; }
// The game version a mod made for other versions is compared with (runtime/mod_whole.c)
__attribute__((weak)) const char *mod_whole_game_version(void) { return "2.0.0"; }
__attribute__((weak)) int mod_ids_status(int, char *, size_t, int *) { return 0; }
__attribute__((weak)) int bdat_merge_next_status(int i, char *out, size_t cap, int *kind) {
    if (i < 0 || i >= test_nnext) return 0;
    snprintf(out, cap, "%s", test_next[i]);
    if (kind) *kind = 0;
    return 1;
}
// the next start: "other" adds nothing there
__attribute__((weak)) int bdat_merge_next_mod_tag(const char *id, char *out, size_t cap, int *flags) {
    int on = !strcmp(id, "other");
    snprintf(out, cap, "%s", on ? "adds nothing" : "");
    if (flags) *flags = on ? BDAT_TAG_ADDS_NOTHING : 0;
    return on;
}
__attribute__((weak)) int bdat_merge_status(int i, char *out, size_t cap, int *kind) {
    if (i < 0 || i >= test_nstatus) return 0;
    snprintf(out, cap, "%s", test_status[i]);
    if (kind) *kind = test_kind[i];
    return 1;
}
// tags: "whole.piece" and "whole" add nothing, "other" has a left-out change
__attribute__((weak)) int bdat_merge_mod_tag(const char *id, char *out, size_t cap, int *flags) {
    const char *t = !strcmp(id, "whole.piece") || !strcmp(id, "whole") ? "adds nothing" : !strcmp(id, "other") ?
                    "common: 2 left out, 1 caveat, 3/7 tables alike; common_ms: 1 left out, 1/2 tables alike" : "";
    snprintf(out, cap, "%s", t);
    if (flags) *flags = !strcmp(t, "adds nothing") ? BDAT_TAG_ADDS_NOTHING : t[0] ? BDAT_TAG_LEFT_OUT : 0;
    return t[0] != 0;
}
static char turned_off[65];
__attribute__((weak)) int romfs_mods_set(const char *id, int on) {
    if (!on) snprintf(turned_off, sizeof turned_off, "%s", id);
    return test_write_ok;
}
const char *cfg_value(const char *) { return "en"; }
unsigned cfg_version(void) { return 1; }
const char *ov_language(void) { return "en-US"; }
const char *plat_ui_language(void) { return "en"; }
int plat_font_path(const char *, char *, size_t) { return 0; }
int64_t plat_file_size(const char *) { return -1; }
}
// the catalog's launch pad at the top of the page (ui/catalog_window.cpp): not part of this test
__attribute__((weak)) bool catalog_launch_pad(float, bool) { return false; }
__attribute__((weak)) bool catalog_launch_pad_ready(void) { return true; }
// option_rows.cpp's section heading, as the Classic menu style draws it (the page's layout is what this checks)
void opt_section(const char *title) { ImGui::SeparatorText(title); }

static int checks, failures;
static void verify(bool yes, const char *what) {
    ++checks;
    if (!yes) { ++failures; printf("FAIL %s\n", what); }
}

static bool order_drawn = true;   // the catalog's Load order tab is the one shown
static bool (*test_turn_off)(const char *);
static float order_scroll, order_scroll_max;   // the Load order window's

static void frame() {
    ImGui::NewFrame();
    // the Mods tab above, the catalog's Load order tab (where the section moved) in its own window below
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(ds.x, 900));
    ImGui::Begin("Mods", nullptr, ImGuiWindowFlags_NoDecoration);
    mods_page(1.0f, 0, false);
    ImGui::End();
    ImGui::SetNextWindowPos(ImVec2(0, 900));
    ImGui::SetNextWindowSize(ImVec2(ds.x, ds.y - 900));
    ImGui::Begin("Load order", nullptr, ImGuiWindowFlags_NoDecoration);
    if (order_drawn) mods_load_order(1.0f, nullptr, test_turn_off);
    order_scroll = ImGui::GetScrollY();
    order_scroll_max = ImGui::GetScrollMaxY();
    ImGui::End();
    ImGui::Render();
}

static void refresh() {   // the page re-reads the list and the status when the library view changes
    test_view.generation++;
    frame();
    frame();
}

static void row(const char *id, const char *name) {
    ModLibRow &r = test_view.rows[test_view.count++];
    memset(&r, 0, sizeof r);
    snprintf(r.id, sizeof r.id, "%s", id);
    snprintf(r.name, sizeof r.name, "%s", name);
    strcpy(r.kind, "romfs");
    r.installed = r.enabled = 1;
}

static void click(ImVec2 lo, ImVec2 hi) {   // a press and release in the middle of a widget, a frame each
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((lo.x + hi.x) / 2, (lo.y + hi.y) / 2);
    frame();   // the mouse gets there first, as a hand's does
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMouseButtonEvent(0, false);
    frame();
}

static int find(char tag, const char *text) {   // the index of a drawn line, -1 when there is none
    for (int i = 0; i < prio_count; i++)
        if (prio_tag[i] == tag && (!text || strstr(prio_lines[i], text))) return i;
    return -1;
}

static void hover(ImVec2 lo, ImVec2 hi) {
    ImGui::GetIO().AddMousePosEvent((lo.x + hi.x) / 2, (lo.y + hi.y) / 2);
    frame();
    frame();
}

enum { TOP, BOTTOM, OFF };
static void click_button(int row, int button) {   // the row's buttons show under the mouse
    hover(prio_row_low[row], prio_row_high[row]);
    verify(prio_button_row == row, "the row under the mouse has its buttons");
    click(prio_button_low[button], prio_button_high[button]);
}

static std::string order() {   // the rows as drawn
    std::string out;
    for (int i = 0; i < prio_count; i++) if (prio_tag[i] == 'P') out += (out.empty() ? "" : " ") + std::string(prio_lines[i]);
    return out;
}

static std::string list() {   // the list as written
    std::string out;
    for (int i = 0; i < test_n; i++) out += (i ? " " : "") + std::string(test_ids[i]);
    return out;
}

static void press(ImGuiKey key) {
    ImGui::GetIO().AddKeyEvent(key, true);
    frame();
    ImGui::GetIO().AddKeyEvent(key, false);
    frame();
    frame();
}

static int cursor_row() {   // the place the cursor is on, -1 for none
    ImGuiContext &g = *ImGui::GetCurrentContext();
    for (int p = 0; p < test_n; p++) if (prio_row_id[p] == g.NavId && g.NavCursorVisible) return p;
    return -1;
}

static void to_row(int row) {
    for (int i = 0; i < 80 && cursor_row() != 0; i++) press(ImGuiKey_GamepadDpadUp);
    for (int i = 0; i < 80 && cursor_row() != row; i++) press(ImGuiKey_GamepadDpadDown);
    verify(cursor_row() == row, "the cursor reaches the row");
}

// Moving a mod: the pad, the keyboard and the mouse
static void carrying() {
    const ImGuiKey UP = ImGuiKey_GamepadDpadUp, DOWN = ImGuiKey_GamepadDpadDown, A = ImGuiKey_GamepadFaceDown, B = ImGuiKey_GamepadFaceRight,
                   X = ImGuiKey_GamepadFaceUp, LT = ImGuiKey_GamepadL2, RT = ImGuiKey_GamepadR2, RIGHT = ImGuiKey_GamepadDpadRight, LEFT = ImGuiKey_GamepadDpadLeft;
    ImGuiIO &io = ImGui::GetIO();
    ImGuiContext &g = *ImGui::GetCurrentContext();
    test_view.count = 0;
    row("a", "Ant"), row("b", "Bee"), row("other", "Cat"), row("d", "Dog"), row("e", "Eel");
    const auto five = [] {
        static const char *const ids[] = {"a", "b", "other", "d", "e"};
        for (int i = 0; i < 5; i++) strcpy(test_ids[i], ids[i]);
        test_n = 5, test_changed = test_listchg = test_ahead = 0, test_write_ok = 1;
        refresh();
        writes = 0;
    };
    const auto held = [] { return mods_load_order_state().held; };
    test_turn_off = nullptr;
    five();

    lib_off[0] = 0;
    // the pad: up and down go from row to row, A picks one up
    to_row(0);
    press(DOWN);
    verify(cursor_row() == 1 && mods_load_order_state().row && mods_load_order_state().move && !held(), "a row is one place for the cursor");
    press(A);
    verify(held() && order() == "Ant Bee Cat Dog Eel", "A picks it up, where it is");
    press(DOWN);
    press(DOWN);
    verify(held() && order() == "Ant Cat Dog Bee Eel" && cursor_row() == 3, "Down carries it, and the cursor stays on it");
    press(X);
    verify(!lib_off[0] && held(), "X does nothing with a mod held");
    press(RIGHT);
    press(LEFT);
    verify(cursor_row() == 3 && held(), "nor do left and right");
    refresh();
    verify(!writes && list() == "a b other d e" && held(), "nothing is written while it is held, also over a new look at the list");
    press(A);
    verify(!held() && writes == 1 && !strcmp(moved, "b") && moved_to == 3 && list() == "a other d b e", "A puts it down: one write");
    verify(order() == "Ant Cat Dog Bee Eel" && cursor_row() == 3, "the cursor is still on it");
    press(UP);
    verify(cursor_row() == 2 && writes == 1, "then up and down move the cursor again");

    // put back; and a carry that ends where it began
    five();
    to_row(3);
    press(A);
    press(UP);
    press(UP);
    verify(order() == "Ant Dog Bee Cat Eel", "Up carries it too");
    press(B);
    verify(!held() && !writes && order() == "Ant Bee Cat Dog Eel" && cursor_row() == 3, "B puts it back where it was, and the cursor with it");
    press(A);
    press(UP);
    press(DOWN);
    press(A);
    verify(!held() && !writes, "put down where it began: nothing is written");
    press(A);
    for (int i = 0; i < 9; i++) press(DOWN);
    verify(order() == "Ant Bee Cat Eel Dog" && held(), "past the end it stays at the end");
    for (int i = 0; i < 9; i++) press(UP);
    verify(order() == "Dog Ant Bee Cat Eel", "and at the top");
    press(B);

    // held down, the direction repeats, the stick's too
    for (ImGuiKey key : {DOWN, ImGuiKey_GamepadLStickDown}) {
        to_row(0);
        press(A);
        io.AddKeyEvent(key, true);
        for (int i = 0; i < 60; i++) frame();
        io.AddKeyEvent(key, false);
        frame();
        verify(order() == "Bee Cat Dog Eel Ant", "the direction held: on to the end");
        press(B);
    }
    verify(!writes, "put back both times");

    // LT / RT, held and not
    to_row(2);
    press(A);
    press(RT);
    verify(order() == "Ant Bee Dog Eel Cat" && !writes, "held, RT: to the bottom");
    press(LT);
    verify(order() == "Cat Ant Bee Dog Eel" && !writes, "LT: to the top");
    press(B);
    verify(cursor_row() == 2, "put back");
    press(LT);
    verify(writes == 1 && list() == "other a b d e" && cursor_row() == 0, "not held, LT: to the top, written at once");
    press(LT);
    verify(writes == 1, "there already: nothing to write");
    press(RT);
    verify(writes == 2 && list() == "a b d e other" && cursor_row() == 4, "RT: to the bottom");

    // the keyboard
    five();
    to_row(0);
    press(ImGuiKey_Enter);
    press(ImGuiKey_DownArrow);
    verify(order() == "Bee Ant Cat Dog Eel" && held(), "Enter and an arrow");
    press(ImGuiKey_End);
    verify(order() == "Bee Cat Dog Eel Ant", "End");
    press(ImGuiKey_Home);
    verify(order() == "Ant Bee Cat Dog Eel", "Home");
    press(ImGuiKey_DownArrow);
    press(ImGuiKey_Escape);
    verify(!held() && !writes && cursor_row() == 0, "Esc puts it back");
    press(ImGuiKey_End);
    verify(writes == 1 && list() == "b other d e a" && cursor_row() == 4, "End with nothing held");
    lib_off[0] = 0;
    press(ImGuiKey_Space);
    verify(!strcmp(lib_off, "a"), "Space turns it off, as on the catalog's cards");

    // X, through the window when it takes it (the question, the reason of a refusal)
    five();
    to_row(1);
    lib_off[0] = 0;
    press(X);
    verify(!strcmp(lib_off, "b") && !held(), "X turns it off");
    lib_refuses = 1;
    press(X);
    verify(find('F', nullptr) >= 0, "refused with no window to say why: the page's own line");
    lib_refuses = 0;
    static char asked[65];
    test_turn_off = [](const char *id) { snprintf(asked, sizeof asked, "%s", id); return true; };
    lib_off[0] = 0;
    press(X);
    verify(!strcmp(asked, "b") && !lib_off[0], "the window takes it over");
    test_turn_off = nullptr;

    // the last row turned off, then and there or after a question: the cursor goes to the row above it, not to a button below
    five();
    test_changed = 1;
    refresh();
    to_row(4);
    test_turn_off = [](const char *) { test_n--; return true; };
    press(X);
    verify(cursor_row() == 3, "the last row gone: on to the new last one");
    test_turn_off = [](const char *) { return true; };
    press(X);
    refresh();
    verify(cursor_row() == 3, "asked first: the cursor stays");
    test_n--;
    refresh();
    verify(cursor_row() == 2, "and goes on once the mod is off");
    test_turn_off = nullptr;

    // the list can't be written: the mod goes back and the line says so
    five();
    test_write_ok = 0;
    to_row(0);
    press(A);
    press(DOWN);
    press(A);
    verify(writes == 1 && order() == "Ant Bee Cat Dog Eel" && find('F', "could not be written") >= 0 && cursor_row() == 0,
           "not written: it is where it was, and the page says so");
    test_write_ok = 1;

    // held while the page goes, the list changes or a job starts: it goes back, and nothing is written
    five();
    to_row(0);
    press(A);
    press(DOWN);
    order_drawn = false;
    frame();
    frame();
    verify(!held(), "not on the page any more: nothing is held for the window");
    order_drawn = true;
    frame();
    frame();
    verify(!held() && !writes && order() == "Ant Bee Cat Dog Eel", "the tab was left: back in its place");
    five();
    to_row(0);
    press(A);
    press(DOWN);
    mods_load_order_let_go();
    frame();
    verify(!held() && !writes && order() == "Ant Bee Cat Dog Eel", "the window closed: the same");
    five();
    to_row(0);
    press(A);
    press(DOWN);
    test_n = 4;   // the last one turned off elsewhere
    refresh();
    verify(!held() && !writes && order() == "Ant Bee Cat Dog", "a list that changed: the same");
    five();
    to_row(0);
    press(A);
    press(DOWN);
    strcpy(test_ids[3], "e"), strcpy(test_ids[4], "d");   // another order, written by another program
    refresh();
    verify(!held() && !writes && order() == "Ant Bee Cat Eel Dog", "an order that changed: the same");
    five();
    to_row(0);
    press(A);
    press(DOWN);
    test_n = 4;   // changed, but not looked at yet
    press(A);
    verify(!held() && !writes && list() == "a b other d", "changed right before it is put down: nothing written over it");
    five();
    to_row(0);
    press(A);
    press(DOWN);
    test_view.state = MODLIB_WORKING;
    frame();
    verify(!held() && !writes && order() == "Ant Bee Cat Dog Eel", "a job of the library starts: the same");
    press(A);
    press(RT);
    verify(!held() && !writes, "and nothing moves until it is done");
    test_view.state = MODLIB_IDLE;

    // the note: Right from its row, with its hint; A opens the mod's lines, Left goes back
    five();
    to_row(2);
    verify(mods_load_order_state().has_note, "the row has a note");
    press(RIGHT);
    verify(g.NavId == prio_tag_id[2] && mods_load_order_state().note, "Right goes to it");
    const auto hint = [&] {
        for (int i = 0; i < 60; i++) frame();
        bool shown = false;
        for (ImGuiWindow *w : g.Windows) shown |= w->Active && !w->Hidden && (w->Flags & ImGuiWindowFlags_Tooltip);
        return shown;
    };
    verify(hint(), "and its hint shows");
    press(A);
    verify(find('D', "Not used, from") >= 0 && !held(), "A opens the mod's own lines");
    verify(!hint(), "with no hint over them");
    press(A);
    press(LEFT);
    verify(cursor_row() == 2 && find('D', nullptr) < 0, "Left goes back to the row");
    press(RIGHT);
    press(DOWN);
    verify(cursor_row() == 3, "Down from a note: the next row");

    // one mod: nowhere to move it
    test_n = 1;
    refresh();
    to_row(0);
    verify(!mods_load_order_state().move && mods_load_order_state().off, "one mod: only Turn off is offered");
    press(A);
    press(RT);
    verify(!held() && !writes, "A and RT do nothing");
    hover(prio_row_low[0], prio_row_high[0]);
    prio_button_low[TOP] = prio_button_high[TOP] = ImVec2(-1, -1);
    frame();
    verify(prio_button_row == 0 && prio_button_low[TOP].x == -1, "and the mouse gets no Top and Bottom");

    // the mouse: a click moves the cursor, a drag the mod
    five();
    const auto middle = [](int p) { return ImVec2(prio_row_low[p].x + 300, (prio_row_low[p].y + prio_row_high[p].y) / 2); };
    const auto drag = [&](int from, int to) {   // down on the row, then below or above the middle of the other
        const ImVec2 a = middle(from), b = middle(to);
        io.AddMousePosEvent(a.x, a.y);
        frame();
        io.AddMouseButtonEvent(0, true);
        frame();
        for (int k = 1; k <= 8; k++) {
            io.AddMousePosEvent(a.x + k, a.y + (b.y + (to > from ? 3 : -3) - a.y) * k / 8);
            frame();
        }
    };
    const auto drop = [&] {
        io.AddMouseButtonEvent(0, false);
        frame();
        frame();
        frame();
    };
    click(prio_row_low[3], ImVec2(prio_row_low[3].x + 600, prio_row_high[3].y));
    frame();
    verify(cursor_row() == 3 && !writes && !held(), "a click moves the cursor and nothing else");
    drag(1, 3);
    verify(held() && mods_load_order_state().dragged && carry.at == 3 && order() == "Ant Bee Cat Dog Eel" && !writes,
           "dragged down: the rows wait, the line is under the fourth");
    drop();
    verify(!held() && writes == 1 && list() == "a other d b e" && cursor_row() == 3, "let go: written once, the cursor on it");
    drag(4, 0);
    drop();
    verify(writes == 2 && list() == "e a other d b", "dragged up to the top");
    drag(2, 2);
    drop();
    verify(writes == 2, "let go where it was: nothing written");
    drag(0, 3);
    press(ImGuiKey_Escape);
    verify(!held(), "Esc puts a dragged mod back");
    io.AddMousePosEvent(middle(2).x, middle(2).y);
    frame();
    verify(!held(), "and the button still down doesn't take it again");
    drop();
    verify(writes == 2 && list() == "e a other d b", "nothing written");
    drag(0, 3);
    test_view.state = MODLIB_WORKING;
    frame();
    test_view.state = MODLIB_IDLE;
    for (int k = 1; k < 9; k++) io.AddMousePosEvent(middle(2).x + k * 3, middle(2).y), frame();
    verify(!held(), "a job of the library puts it back too, and the button still down takes nothing");
    drop();
    click_button(3, TOP);
    frame();
    verify(writes == 3 && list() == "d e a other b", "Top on the row under the mouse");
    click_button(0, BOTTOM);
    frame();
    verify(writes == 4 && list() == "e a other b d", "Bottom");

    // 32 mods in a window that shows a part of them: the page goes with the mod
    test_view.count = 0;
    for (int i = 0; i < 32; i++) {
        char id[16], name[16];
        snprintf(id, sizeof id, "m%02d", i), snprintf(name, sizeof name, "Mod %02d", i);
        strcpy(test_ids[i], id);
        if (test_view.count < (int)(sizeof test_view.rows / sizeof *test_view.rows)) row(id, name);
    }
    test_n = 32;
    const float tall = io.DisplaySize.y;
    io.DisplaySize.y = 1300;
    refresh();
    frame();
    writes = 0;
    const auto in_sight = [&](int p) { return prio_row_low[p].y >= 900 && prio_row_high[p].y <= 1300; };
    verify(order_scroll_max > 200, "the list is longer than the window");
    to_row(0);
    press(A);
    bool always = true;
    for (int i = 0; i < 31; i++) press(DOWN), always &= in_sight(carry.at) && cursor_row() == carry.at;
    verify(carry.at == 31 && always, "carried to the end, in sight all the way");
    press(LT);
    verify(carry.at == 0 && in_sight(0), "LT: back at the top, in sight");
    press(B);
    press(RT);
    frame();
    verify(writes == 1 && cursor_row() == 31 && in_sight(31), "RT with nothing held: the page goes along");
    io.DisplaySize.y = 1240;   // the restart bar comes, and leaves less room
    frame();
    frame();
    frame();
    verify(prio_row_high[31].y <= 1240, "less room: the row under the cursor stays in sight");
    io.DisplaySize.y = 1300;
    frame();
    to_row(0);
    drag(1, 2);
    io.AddMousePosEvent(300, 1290);
    for (int i = 0; i < 400; i++) frame();
    verify(held() && order_scroll >= order_scroll_max - 1, "a drag near the bottom edge scrolls to the end");
    verify(prio_copy_low.y >= 900 && prio_copy_high.y <= 1300, "the copy under the mouse stays on the page");
    verify(carry.at == 31 || carry.at == 30, "and lands there");
    io.AddMousePosEvent(300, 905);
    for (int i = 0; i < 400; i++) frame();
    verify(order_scroll < 1, "and up again");
    press(ImGuiKey_Escape);
    drop();
    verify(writes == 1, "nothing written");
    io.DisplaySize.y = tall;
    io.AddMousePosEvent(-1, -1);
    frame();
}

int main() {
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 2900);   // tall enough that the whole section is on the page
    io.DeltaTime = 1.0f / 60;
    io.IniFilename = nullptr;
    io.Fonts->Build();
    row("whole", "Whole mod");
    row("whole.piece", "Whole mod: Piece");
    row("other", "Other mod");
    test_view.state = MODLIB_IDLE;

    // every other line the merges write, in plain words (names_update has read the mods' names on the first frame)
    frame();
    static const char *const say_as[][2] = {
        {"bdat/common.bdat: Other mod's tables put in, 2 left out (no other mod changes this file)",
         "Game data: only Other mod changes this, not used: 2"},
        {"bdat/common.bdat: only Other mod's copy is used (the other mods' copies can't be)",
         "Game data: only Other mod is used here, the other mods' files can't be"},
        {"bdat/x.bdat: Whole mod: Piece's whole copy is used (it has another list of tables)",
         "x: only Whole mod: Piece is used here, it can't be put together with other mods"},
        {"bdat/common.bdat: not merged (Other mod's copy can't be read); whole.piece's whole file is used",
         "Game data: the mods can't be put together, only Whole mod: Piece is used (Other mod's copy can't be read)"},
        {"bdat/common.bdat: not merged (no room); the game's own copy is used",
         "Game data: the mods can't be put together, the game's own is used (no room)"},
        {"bdat/common.bdat: 12 more in the report", "Game data: 12 more lines in the report"},
        {"gimmick/w01/arrangement_a.gimk: combined from 1 mod", "Placed objects: 1 mod merged"},
        {"zone/zone0001.atr: 2 mods painted on the game's raster", "Region map: 2 mods merged"},
        {"zone/zone0001.atr: raster: Other mod: 5 cells painted", "Other mod (Region map): map cells painted: 5"},
        {"bdat/common.bdat: 2 mods merged: 0 tables from several mods, 0 settled by priority, 0 changes left out, 0 caveats",
         "Game data: 2 mods merged, no clashes"},
        {"bdat/common.bdat: caveat: Other mod: the whole of it: a table other than whole's, wholesale",
         "Note on Other mod (Game data): the whole of it: a table other than Whole mod's, wholesale"},
    };
    for (const auto &l : say_as) {
        const std::string got = plain_line(l[0]);
        verify(got == l[1], (std::string(l[1]) + " | got: " + got).c_str());
    }
    verify(plain_tag("3 left out, something new") == "3 left out, something new", "a tag with an unknown part stays as it was");

    // no mod on and nothing merged: no section
    test_n = 0;
    refresh();
    verify(prio_count == 0, "no mod and no merge: no Mod priority section");

    // one mod on (one without data tables, say) and nothing merged: still listed, with Turn off
    strcpy(test_ids[0], "whole");
    test_n = 1;
    refresh();
    verify(find('P', "Whole mod") >= 0, "one mod on is listed");

    // three mods, merged with one of each kind of line
    strcpy(test_ids[0], "whole.piece");
    strcpy(test_ids[1], "whole");
    strcpy(test_ids[2], "other");
    test_n = 3;
    static const char *const lines[] = {
        "bdat/common.bdat: 3 mods merged: 7 tables from several mods, 4 settled by priority, 1 change left out, 1 caveat, "
        "1 mod adding nothing (as before)",
        "bdat/common.bdat: left out: Other mod: table 0000ABCD row 4: whole.piece takes this row too",
        "bdat/common.bdat: caveat: Other mod: table 0000ABCD: a row it adds has 547, as one of Whole mod: Piece's does",
        "bdat/common.bdat: adds nothing: Whole mod: Piece: every table it changes is the same in Whole mod, Other mod",
        "bdat/common.bdat: partly alike: Whole mod: 2 of the 5 tables it changes are the same in Other mod"};
    for (int i = 0; i < 5; i++) {
        test_status[i] = lines[i];
        test_kind[i] = i;
    }
    test_nstatus = 5;
    refresh();
    verify(find('P', nullptr) == find('P', "Whole mod: Piece") && find('P', "Whole mod: Piece") < find('P', "Other mod"),
           "the mods are listed by name, in order");
    verify(find('H', nullptr) >= 0, "the merge lines have their heading");
    verify(find('B', "Number 1 wins") >= 0 && find('B', nullptr) < find('P', nullptr), "the list says which end wins, before the rows");
    // in plain words: what was merged, who won, and no file or table names
    verify(find('N', "Game data: 3 mods merged") >= 0 && find('N', "won by the higher mod: 4") >= 0 &&
               find('N', "not used: 1") >= 0 && find('N', "notes: 1") >= 0,
           "the summary line counts in plain words");
    verify(find('O', "Not used, from Other mod (Game data)") >= 0, "a change left out is in sight, with its mod");
    verify(find('Y', nullptr) < 0 && find('G', nullptr) < 0 && find('K', "(3)") > find('O', nullptr),
           "the finer points are counted in one closed line");
    for (int i = 0; i < prio_count; i++)
        verify(!strstr(prio_lines[i], "bdat") && !strstr(prio_lines[i], "caveat"), prio_lines[i]);
    click(prio_more_low, prio_more_high);
    verify(find('Y', "Note on Other mod (Game data)") > find('K', nullptr), "open: a caveat in its colour, with its mod");
    verify(find('G', "Whole mod: Piece (Game data): adds nothing of its own, all of it is also in Whole mod, Other mod") >= 0 &&
               find('G', "Whole mod (Game data): 2 of the 5 parts it changes are the same in Other mod") >= 0,
           "adds-nothing and partly-alike are grey, in plain words");
    verify(find('R', nullptr) < 0, "no restart line while the list is what was merged");
    test_cat_name = "Catalog's name";
    test_cat_gen++;
    refresh();
    verify(find('P', "Catalog's name") >= 0 && find('P', "Other mod") < 0 && find('P', "Whole mod: Piece") >= 0,
           "a mod has the catalog's name, and the library's when the catalog doesn't have it");
    // the lines carry the same names: the mod's own place, in a list of names, and inside a sentence
    verify(find('O', "from Catalog's name (Game data)") >= 0 && find('Y', "Note on Catalog's name") >= 0 &&
               find('G', "also in Whole mod, Catalog's name") >= 0 && find('G', "same in Catalog's name") >= 0,
           "the merge lines have the catalog's names");
    verify(find('O', ": Whole mod: Piece takes this row too") >= 0, "a folder id in a line becomes the mod's name");
    for (int i = 0; i < prio_count; i++) verify(!strstr(prio_lines[i], "Other mod"), prio_lines[i]);
    test_cat_name = nullptr;
    test_cat_gen++;
    refresh();
    click(prio_more_low, prio_more_high);
    verify(find('Y', nullptr) < 0, "a second press closes the finer points");
    verify(find('T', "adds nothing") == find('P', "Whole mod: Piece") + 1 &&
               find('T', "not used: 3, notes: 1, same as others: 4 of 9") >= 0,
           "each mod's row carries what the merges said about it");
    click_button(0, OFF);
    verify(!strcmp(lib_off, "whole.piece") && !turned_off[0],
           "Turn off goes through the library, so its row shows the change");
    verify(find('F', nullptr) < 0, "and nothing failed");
    lib_refuses = 1;
    click_button(0, OFF);
    frame();
    verify(find('F', nullptr) >= 0, "a list the library could not write is said here");
    lib_refuses = 0;
    click_button(0, OFF);
    frame();
    verify(find('F', nullptr) < 0, "until the next change works");

    // a list that can't be written says so under the list, until a change works
    test_write_ok = 0;
    click_button(2, TOP);
    frame();
    verify(!strcmp(moved, "other") && moved_to == 0, "Top asks for the first place");
    verify(find('F', "could not be written") > find('P', "Other mod"), "a move that can't be written says so under the list");
    test_write_ok = -1;   // the mod went from the list before the press: nothing to move, nothing failed
    click_button(2, TOP);
    frame();
    verify(find('F', nullptr) < 0, "nothing to move is no failure");
    test_write_ok = 1;

    // a mod the library doesn't list, turned off straight in the list file, which can't be written; then the list
    // changes some other way (another program, Revert): the line goes, since it would say the list is as it was
    strcpy(test_ids[3], "loose");
    test_n = 4;
    refresh();
    test_write_ok = 0;
    click_button(3, OFF);
    frame();
    verify(!strcmp(turned_off, "loose") && find('F', "could not be written") >= 0,
           "a Turn off that can't be written says so too");
    test_write_ok = 1;
    turned_off[0] = 0;
    refresh();
    verify(find('F', nullptr) >= 0, "the line stays while the list is as it was");
    test_n = 3;
    refresh();
    verify(find('F', nullptr) < 0, "a list changed some other way clears the line");

    // the list differs from what was merged at start-up: the restart line, that the new one is being merged, and this run's lines out of
    // the way under their own (shut) heading
    test_changed = 1;
    refresh();
    int r = find('R', nullptr);
    verify(r >= 0 && r < find('W', nullptr) && find('W', nullptr) < find('S', nullptr),
           "the restart line comes first, then that it is being merged, then the start-up lines' heading");
    verify(r >= 0 && strstr(prio_lines[r], "restart"), "the restart line says to restart");
    verify(find('N', nullptr) < 0, "this run's lines are shut away once the list changed");
    verify(find('T', nullptr) < 0, "a changed list hides the tags, which are of the old one");
    hover(prio_row_low[0], prio_row_high[0]);
    verify(prio_button_row == 0, "the row's buttons stay while the list is changed");

    // it runs
    test_ahead = 1;
    refresh();
    verify(find('W', nullptr) >= 0, "merging: a line saying so");

    // merged ahead: the next start's lines and tags
    static const char *const next_lines[] = {"bdat/us/common_ms.bdat: Whole mod's tables put in (no other mod changes this file)"};
    test_next[0] = next_lines[0];
    test_nnext = 1;
    test_ahead = 2;
    refresh();
    int x = find('X', nullptr);
    verify(x > r && find('N', "Texts: only Whole mod changes this") == x + 1, "the next start's heading, then its lines");
    verify(find('T', "adds nothing") == find('P', "Other mod") + 1 && find('T', "not used") < 0,
           "the rows carry the next start's tags");
    test_nnext = 0;
    refresh();
    verify(find('Z', nullptr) >= 0, "nothing to merge at the next start says so");
    test_ahead = 0;

    // nothing merged and no mod left, but the list changed since start-up: the section still says so
    test_n = 0;
    test_nstatus = 0;
    refresh();
    verify(find('R', nullptr) >= 0 && find('P', nullptr) < 0, "a changed list shows the restart line on its own");
    test_n = 1;
    refresh();
    verify(find('P', "Whole mod") >= 0, "the last mod left stays listed");

    // three mods on (the catalog page says a mod's place in this list)
    strcpy(test_ids[0], "whole.piece");
    strcpy(test_ids[1], "whole");
    strcpy(test_ids[2], "other");
    test_n = 3;
    test_changed = 0;
    refresh();

    // a row's note opens that mod's own lines, and closes them again; a mod with none says so
    click(prio_tag_low[2], prio_tag_high[2]);
    refresh();
    verify(find('D', "Not used, from Other mod (Game data): a change") == find('T', "not used") + 1, "a note opens its mod's lines below it");
    click(prio_tag_low[2], prio_tag_high[2]);
    refresh();
    verify(find('D', nullptr) < 0, "a second press closes them");
    click(prio_tag_low[0], prio_tag_high[0]);
    refresh();
    verify(find('E', nullptr) >= 0, "a mod with no lines of its own says so");
    click(prio_tag_low[0], prio_tag_high[0]);
    refresh();

    // a changed list: Revert to the start-up list, which reads the lists again for the library; no Restart now of its
    // own (the restart bar above the page restarts)
    test_changed = 1;
    test_listchg = 1;
    refresh();
    verify(find('U', nullptr) > r, "Revert to the start-up list under the restart line");
    click(prio_undo_low, prio_undo_high);
    verify(restores == 1 && rereads == 1, "Revert to the start-up list writes it back and updates the library");
    test_listchg = 0;
    refresh();
    verify(find('U', nullptr) < 0 && find('R', nullptr) >= 0, "an updated mod alone: the restart line, no way back");
    test_updated = 1;
    refresh();
    verify(find('V', "updated after") == find('P', "Other mod") + 1, "the updated mod's row says so");
    test_updated = 0;
    refresh();
    verify(find('V', nullptr) < 0, "no mark once nothing changed");

    // no Restart now and no restart question in the section: the restart bar (ui/catalog_restart.h) has the one
    test_world = 1;
    refresh();
    verify(find('Q', nullptr) < 0 && find('C', nullptr) < 0, "the section has no Restart now of its own");

    // the mod files are looked at once per refresh, not once per row; and a download, which publishes a new library
    // view with every chunk, doesn't make the page look at them every frame
    test_changed = 0;   // nothing stale: the page's own timer waits a full second
    test_file_checks = 0;
    refresh();
    verify(test_file_checks == 1, "one look at the mod files per refresh, for all three rows");
    test_view.state = MODLIB_WORKING;
    test_file_checks = 0;
    for (int i = 0; i < 30; i++) {   // half a second of frames, each with a new view
        test_view.generation++;
        frame();
    }
    verify(test_file_checks == 0, "a download's new views don't make the page look at the mod files every frame");
    test_view.state = MODLIB_IDLE;
    refresh();
    verify(test_file_checks == 1, "once the library is idle again, its new view is looked at at once");

    // a mod on whose requirement is unmet stays listed, greyed, saying what it needs; the others say nothing of it
    row("needy", "Needy mod");
    strcpy(test_ids[0], "whole");
    strcpy(test_ids[1], "needy");
    test_n = 2;
    test_changed = 0;
    refresh();
    verify(find('P', "Needy mod") >= 0 && find('L', "needs globe") == find('P', "Needy mod") + 1,
           "a mod left out for an unmet requirement is listed with what it needs");
    verify(find('L', nullptr) == find('L', "needs globe"), "only that mod says it needs something");
    // a requires that is not a list of names: left out too, saying so in its own words
    row("broken", "Broken mod");
    strcpy(test_ids[2], "broken");
    test_n = 3;
    refresh();
    verify(find('L', "is not a list of names") == find('P', "Broken mod") + 1,
           "a mod whose requires is not a list of names says so");
    // a mod that numbers what it adds: the file and the fix, as the check gave them
    row("numbered", "Numbered mod");
    strcpy(test_ids[3], "numbered");
    test_n = 4;
    refresh();
    verify(find('L', "name alone. mod.json: the fix") == find('P', "Numbered mod") + 1,
           "a mod left out for its numbers says which and what to write");
    // a page longer than the window: the lines under the last thing the cursor can stand on are text, so Down goes on
    // scrolling to the end of them and Up comes back; the right stick scrolls the page from anywhere
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    test_nstatus = 5;
    refresh();
    click(prio_more_low, prio_more_high);
    io.DisplaySize.y = prio_more_high.y + 20;   // the opened lines are below the edge
    frame();
    frame();
    verify(order_scroll_max > 20 && order_scroll < 1, "the opened lines are below the window's edge");
    for (int i = 0; i < 12; i++) press(ImGuiKey_GamepadDpadDown);
    verify(order_scroll >= order_scroll_max - 1, "Down on the last fold scrolls to the end of its lines");
    for (int i = 0; i < 20; i++) press(ImGuiKey_GamepadDpadUp);
    verify(order_scroll < 1, "Up goes back to the top");
    io.AddKeyAnalogEvent(ImGuiKey_GamepadRStickDown, true, 1.0f);
    for (int i = 0; i < 60; i++) frame();
    io.AddKeyAnalogEvent(ImGuiKey_GamepadRStickDown, false, 0.0f);
    verify(order_scroll >= order_scroll_max - 1, "the right stick scrolls the page");

    // a button that goes away when it is pressed hands the pad's cursor on; one pressed with the mouse moves nothing
    io.DisplaySize.y = 2900;
    test_n = 3, test_view.count = 3, test_ahead = 0;
    test_changed = test_listchg = 1;
    refresh();
    ImGuiContext &g = *ImGui::GetCurrentContext();
    const auto drawn = [&] { return std::find(foot_were.begin(), foot_were.end(), g.NavId) != foot_were.end(); };
    const auto to_undo = [&] {
        for (int i = 0; i < 60; i++) press(ImGuiKey_GamepadDpadUp);
        verify(g.NavId == prio_row_id[0] && order_scroll < 1, "the first row is the page's first place, with the heading in sight");
        for (int i = 0; i < 60 && g.NavId != prio_undo_id; i++) press(ImGuiKey_GamepadDpadDown);
        verify(g.NavId == prio_undo_id && g.NavCursorVisible, "the cursor is on Revert to the start-up list");
    };
    const auto tooltip = [&] {
        for (int i = 0; i < 60; i++) frame();
        for (ImGuiWindow *w : g.Windows) if (w->Active && !w->Hidden && (w->Flags & ImGuiWindowFlags_Tooltip)) return true;
        return false;
    };
    to_undo();
    verify(tooltip(), "its tooltip shows");
    // Revert goes, with all that was under the restart line
    test_changed = test_listchg = 0;
    refresh();
    verify(drawn() && g.NavCursorVisible, "Revert gone: the cursor is still somewhere");
    const ImGuiID after = g.NavId;
    press(ImGuiKey_GamepadDpadUp);
    verify(drawn() && g.NavId != after, "and the pad goes on from there");
    test_changed = test_listchg = 1;
    refresh();
    click(prio_undo_low, prio_undo_high);
    const ImGuiID clicked = g.NavId;
    test_changed = test_listchg = 0;
    refresh();
    verify(!g.NavCursorVisible && g.NavId == clicked, "the mouse: no cursor appears");

    carrying();

    ImGui::DestroyContext();
    if (!failures) printf("ok %d\n", checks);
    return failures;
}
