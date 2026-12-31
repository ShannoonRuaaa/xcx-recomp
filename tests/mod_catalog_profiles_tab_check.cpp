// The mod catalog's Profiles tab (runtime/ui/catalog_profiles_tab.cpp) drawn headless by ImGui over the real model, on made-up
// mods, and driven with a pad and keys, for tests/mod_catalog_profiles_tab_test.py. argv[1]: an empty folder.
// What is on screen is read from the texts ImGui draws (ui_spy, as tests/mod_catalog_grid_check.cpp).
// Prints "ok <n>" or a "FAIL <check>" per failure.
#include "../runtime/ui/catalog_profiles_tab.cpp"

#include <string>
#include <filesystem>
#include <vector>

#include "ui/catalog_covers.h"

extern "C" {
#include "mod_catalog_deps.h"
#include "mod_catalog_many.h"
#include "mod_catalog_source.h"
#include "mod_ids.h"
#include "platform/platform.h"
}

struct Drawn { std::string text; float x, y; };
static std::vector<Drawn> drawn;
extern "C" void ui_spy(const char *b, const char *e, float x, float y) { drawn.push_back({e ? std::string(b, e) : std::string(b), x, y}); }
static const Drawn *find_text(const char *t) {
    for (const Drawn &d : drawn)
        if (d.text.find(t) != std::string::npos) return &d;
    return NULL;
}
static bool seen(const char *t) { return find_text(t) != NULL; }

// ---- the mods: a row each, on when its number is below how_many
static const int kMods = 60;
static int on_now[kMods];
static bool rebuild = true;
static bool special;            // Mod-5 runs a script, Mod-6 too, and it needs Mod-7
static bool shelf;              // Mod-6 is only in the library, which can not bring it, and needs Mod-7
static bool parts;              // Mod-8 is an entry of three parts
static int part_on[3];
static bool parts_need_9;       // it needs Mod-9
static bool nine_needs_parts;   // the other way round
static bool parts_lack;         // it needs a mod nobody has
static ModView lua;             // Mod-5's page as its script has it, when that runs
static std::string folder;       // argv[1]
static int says_saves = -1;      // the mod that says something about saves
static std::string profiles;     // the test key's folder, a new one per part
// the menu's text entry
static bool entry_up;
static std::string entry_initial, entry_answer;
static int entry_result;
extern "C" {
int mod_data_page(const char *id, ModView *out);
static ModView data_view;       // the page of Mod-1, of game files, which has one without running
static int data_writes;         // how often its settings file is written
static int take(CatRow *rows, int *n, CatSetting *sets, int *ns) {
    if (!rebuild) return 0;
    rebuild = false;
    *ns = 0, *n = kMods;
    for (int i = 0; i < kMods; i++) {
        CatRow *r = &rows[i];
        memset(r, 0, sizeof *r);
        // ids of a usual length that share few parts, as real ones do
        static const char *const what[] = {"weather", "grass", "tailwind", "music", "camera", "skell-paint", "minimap", "drops", "voices", "armor"};
        static const char *const how[] = {"quiet", "better", "classic", "long", "tiny", "more"};
        snprintf(r->id, sizeof r->id, "%s-%s-%d", how[i / 10], what[i % 10], (i * 7919) % 97);
        snprintf(r->name, sizeof r->name, "Mod-%d", i);
        snprintf(r->version, sizeof r->version, "%d.%d.%d", i % 4, i * 13 % 10, i * 29 % 7);
        r->on = on_now[i], r->applies = CAT_APPLIES_LIVE;
        if (parts && i == 8) {
            r->flags |= CAT_F_PARTS, r->on = part_on[0] || part_on[1] || part_on[2];
            if (parts_need_9) snprintf(r->needs[0].id, CAT_ID, "%s-%s-%d", how[0], what[9], (9 * 7919) % 97), r->need_count = 1;
            if (parts_lack) snprintf(r->needs[0].id, CAT_ID, "nobody-has-it"), r->need_count = 1;
            for (int k = 0; k < 3; k++) {
                CatSetting *c = &sets[(*ns)++];
                memset(c, 0, sizeof *c);
                c->row = i, c->key[0] = c->label[0] = (char)('a' + k);
                snprintf(c->stored, sizeof c->stored, "b:%d", part_on[k]), snprintf(c->def, sizeof c->def, "b:0");
            }
        }
        if (i == says_saves) r->saves_which = MOD_SAVES_EVERY, snprintf(r->saves_text, sizeof r->saves_text, "Every save will need it.");
        if (nine_needs_parts && i == 9) snprintf(r->needs[0].id, CAT_ID, "%s", rows[8].id), r->need_count = 1;
        if (shelf && i == 6) r->flags |= CAT_F_AVAILABLE, snprintf(r->needs[0].id, CAT_ID, "%s-%s-%d", how[0], what[7], (7 * 7919) % 97), r->need_count = 1;
        if (special && i == 5) r->flags |= CAT_F_LUA;
        if (special && i == 6) r->flags |= CAT_F_LUA;
        if (special && i == 7) snprintf(rows[6].needs[0].id, CAT_ID, "%s", r->id), rows[6].need_count = 1;
    }
    for (int f = 0; f < lua.field_count; f++) {   // as they were when the rows were built: a script's change builds none
        CatSetting *c = &sets[(*ns)++];
        memset(c, 0, sizeof *c);
        c->row = 5;
        snprintf(c->key, sizeof c->key, "%s", lua.fields[f].id), snprintf(c->label, sizeof c->label, "%s", lua.fields[f].label);
        snprintf(c->stored, sizeof c->stored, "i:%d", lua.fields[f].value), snprintf(c->def, sizeof c->def, "i:%d", lua.fields[f].default_value);
        snprintf(c->value, sizeof c->value, "%d", lua.fields[f].value);
    }
    for (int f = 0; f < data_view.field_count; f++) {
        CatSetting *c = &sets[(*ns)++];
        memset(c, 0, sizeof *c);
        c->row = 1;
        snprintf(c->key, sizeof c->key, "%s", data_view.fields[f].id), snprintf(c->label, sizeof c->label, "%s", data_view.fields[f].label);
        snprintf(c->stored, sizeof c->stored, "i:%d", data_view.fields[f].value), snprintf(c->def, sizeof c->def, "i:1");
    }
    cat_deps_apply(rows, *n);
    return 1;
}
static int source_page(const CatRow *r, ModView *out) {
    if (mod_data_page(r->id, out)) return 1;
    static ModSnapshot snap;
    mod_ui_snapshot(&snap);
    for (int i = 0; i < snap.count; i++)
        if (!strcmp(snap.mods[i].id, r->id) && snap.mods[i].field_count) return *out = snap.mods[i], 1;
    return 0;
}
static std::string rows_id(int i) { return cat_row(i)->id; }
static bool stops_at_once;      // Mod-5's script ends and its page goes while the setup is still being applied, as the script's thread may do it
static int keeps_out = -1, refusal;   // the mod the library doesn't turn on, and its reason, read once
// saves that need a mod: save_needs[i] is the one save i needs
static std::vector<std::string> save_needs;
int saves_need_count(int (*wanted)(const char *id, void *ctx), void *ctx) {
    int n = 0;
    for (const std::string &id : save_needs) n += wanted(id.c_str(), ctx) != 0;
    return n;
}
uint32_t mod_state_needs_serial(void) { return 0; }
int cat_part_id(int, const char *, char *, size_t) { return 0; }
int mod_journal_damaged_at(int, char *) { return 0; }
const char *cat_source_name(int) { return ""; }
void modlib_remove(const char *) {}
void modlib_remove_group(const char *) {}
void modlib_refresh(void) {}
void modlib_status(ModLibStatus *out) { *out = {}; }
int modlib_refusal(void) { const int r = refusal; refusal = 0; return r; }
static int source_set_part(int, const char *key, int on) {   // b is kept out
    if (on && key[0] == 'b') return refusal = MODLIB_WHY_FILES_LIMIT, -1;
    part_on[key[0] - 'a'] = on;
    return 0;
}
static int source_set_on(const CatRow *r, int on) {
    if (on && atoi(r->name + 4) == keeps_out) return refusal = MODLIB_WHY_FILES_LIMIT, -1;
    on_now[atoi(r->name + 4)] = on;
    if (parts && !strcmp(r->name, "Mod-8")) part_on[0] = part_on[1] = part_on[2] = on;   // an entry goes on with all its parts
    if (stops_at_once && !on && !strcmp(r->id, lua.id)) lua.status = MOD_DISABLED, lua.field_count = 0, mod_ui_publish(&lua);
    return 0;
}
int cat_card_path_ok(const char *) { return 1; }
const char *romfs_mods_dir(void) { return folder.c_str(); }
const char *test_key(const char *name) { return !strcmp(name, "XCX_CATALOG_PROFILES") ? profiles.c_str() : NULL; }
int test_key_set(const char *) { return 0; }
int g_test_hooks = 1;
const char *cfg_value(const char *) { return "en"; }
const char *ov_language(void) { return "en-US"; }
unsigned cfg_version(void) { return 1; }
int cfg_from_env(const char *) { return 0; }
void rt_log(const char *, ...) {}
void rt_mods_shutdown(void) {}
int rt_mods_ui_submit(const ModAction *a) { return mod_ui_submit(a); }
int rt_mods_set(const ModAction *a) { return mod_ui_native_submit(a); }
int mod_ui_text(const char *, const char *, const char *, char *, size_t) { return 0; }
int mod_data_page(const char *id, ModView *out) { return data_view.field_count && !strcmp(data_view.id, id) ? *out = data_view, 1 : 0; }
int mod_data_page_set(const char *, const char *field, int value, int done) {
    for (int i = 0; i < data_view.field_count; i++)
        if (!strcmp(data_view.fields[i].id, field)) return data_view.fields[i].value = value, data_view.persistence_dirty = 1, data_writes += done, 1;
    return 0;
}
void mod_data_pages_flush(void) { data_writes += data_view.persistence_dirty, data_view.persistence_dirty = 0; }
int cat_row_waits_for_start(const CatRow *r) { return r->waits != 0; }
void menu_text_begin(const char *, const char *initial, int, int, uint32_t, int) { entry_up = true, entry_result = 0, entry_initial = initial; }
int menu_text_poll(char *out, size_t cap) {
    if (entry_result) entry_up = false, snprintf(out, cap, "%s", entry_answer.c_str());
    return entry_result;
}
}
static const CatSource kSource = {.take = take, .set_on = source_set_on, .set_part = source_set_part, .page = source_page};
CatCover catalog_picture(const char *, int) { return {}; }
// The library has nothing here: the Collections tab's installs are tests/mod_catalog_collections_tab_check.cpp's
extern "C" void cat_collection_get(const CatCollection *, CatCollectionPlan *, CatGetMany *out) { memset(out, 0, sizeof *out); }
extern "C" int cat_get_many_add(const CatGetMany *, const CatCollection *) { return 0; }
extern "C" int cat_queue_collection_on(char *, CatIdList *) { return 0; }
// Nor for the setups, but for "soon-*": tests/mod_catalog_queue_check.c has the real one
static std::string installed;
static bool files_full, get_full;
extern "C" void cat_profile_get(const CatProfile *, CatDiff *d, CatGetMany *out) {
    memset(out, 0, sizeof *out);
    for (int i = 0; i < d->count; i++) {
        CatDiffEntry *e = &d->e[i];
        if (e->kind != CATD_NOT_INSTALLED) continue;
        if (strncmp(e->id, "soon-", 5)) { snprintf(e->why, sizeof e->why, "nobody has it"); continue; }
        e->kind = CATD_INSTALL, out->comes_n++, out->bytes += 3 << 20;
        snprintf(out->id[out->n++], CAT_ID, "%s", e->id);
    }
}
extern "C" int cat_profile_over(const CatDiff *, const CatGetMany *m, char *why, size_t cap) {
    const bool full = m ? get_full : files_full;
    snprintf(why, cap, "%s", full ? "Too many files" : "");
    return full;
}
static int ended, ends_some;
static std::string held_open;   // a file that is replaced by a folder while a setup is applied
extern "C" int cat_queue_end_setup(void) {
    if (!held_open.empty()) std::filesystem::remove(held_open + ".next");
    return ended++, ends_some;
}
extern "C" int cat_get_many_add_setup(const CatGetMany *m, const CatProfile *) {
    for (int i = 0; i < m->n; i++) installed += std::string(m->id[i]) + " ";
    return m->n;
}
extern "C" int cat_files_over(const int *, const int *, int, const int *, int, char *why, size_t) { return *why = 0; }

#include "menu_pad_last_stub.h"

// ---- driving it
static int checks, failures;
static bool pad = true;
static float scale = 0.74f;   // the Steam Deck's 800 lines
static void check(bool yes, const char *name) {
    checks++;
    if (yes) return;
    failures++;
    printf("FAIL %s\n  on screen:", name);
    for (const Drawn &d : drawn) printf(" | %s", d.text.c_str());
    printf("\n");
}
static void frame() {
    drawn.clear();
    ImGui::NewFrame();
    menu_pad_frame();
    cat_refresh();
    profiles_tab_text_poll();
    if (!entry_up) {   // as the menu: the window is away while the entry is up
        ImGui::SetNextWindowPos(ImVec2(0, 0)), ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::Begin("##catalog", NULL, ImGuiWindowFlags_NoDecoration);
        profiles_tab(scale, pad, 40);
        ImGui::End();
    }
    ImGui::Render();
}
static void frames(int n) { while (n--) frame(); }
static void press(ImGuiKey k) {
    ImGui::GetIO().AddKeyEvent(k, true);
    frames(2);
    ImGui::GetIO().AddKeyEvent(k, false);
    frames(5);
}
static const ImGuiKey A = ImGuiKey_GamepadFaceDown, B = ImGuiKey_GamepadFaceRight, UP = ImGuiKey_GamepadDpadUp, DOWN = ImGuiKey_GamepadDpadDown,
                      LEFT = ImGuiKey_GamepadDpadLeft, RIGHT = ImGuiKey_GamepadDpadRight;
// The cursor is on the item that shows this text.
static bool on(const char *t) {
    ImGuiWindow *w = GImGui->NavWindow;
    if (!w || !GImGui->NavId || !GImGui->NavCursorVisible) return false;
    const ImRect r = ImGui::WindowRectRelToAbs(w, w->NavRectRel[GImGui->NavLayer]);
    for (const Drawn &d : drawn)
        if (d.text.find(t) != std::string::npos && r.Contains(ImVec2(d.x + 2, d.y + 2))) return true;
    return false;
}
static bool go(const char *t, ImGuiKey way) {
    for (int i = 0; i < 12 && !on(t); i++) press(way);
    return on(t);
}
static bool box_open() { return ImGui::IsPopupOpen((const char *)NULL, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel); }
// From the plates or the Save button to a button of the tab, and A on it.
static void button(const char *t) {
    while (box_open()) press(B);
    for (int i = 0; i < 40 && !on("Save"); i++) press(DOWN), go("Save", LEFT);
    check(go(t, RIGHT), t);
    press(A);
}
static void answer(const char *text) {   // the text entry's; NULL: it was canceled
    entry_answer = text ? text : "", entry_result = text ? 1 : -1;
    frames(6);
}

static std::string read_file(const std::string &path) {
    uint64_t n = 0;
    char *t = (char *)plat_file_read(path.c_str(), &n);
    std::string s = t ? t : "";
    free(t);
    return s;
}
static void write_file(const std::string &path, const std::string &text) { plat_file_write(path.c_str(), text.c_str(), text.size()); }
// The catalog's test folders are set once per run, so every part empties them instead.
static int remove_one(const char *name, int kind, uint64_t, void *ctx) {
    if (kind == PLAT_FS_FILE) plat_file_delete((*(std::string *)ctx + "/" + name).c_str());
    return 1;
}
static void start(int mods_on) {
    while (box_open()) press(B);
    plat_file_mkdir_p(profiles.c_str()), plat_fs_list(profiles.c_str(), remove_one, &profiles);
    for (int i = 0; i < kMods; i++) on_now[i] = i < mods_on;
    rebuild = true, pad = true, entry_up = false, entry_result = 0;
    g_sel[0] = 0;
    profiles_tab_opened();
    frames(3);
    ImGui::SetNavCursorVisible(true);
    frames(4);
}

// Under the plates: the mods that are on in the profile under the cursor or the mouse, by name.
static void the_mods_of_a_profile() {
    start(3);
    CatProfile p = {};
    cat_profile_from_rows(&p, "Few");
    cat_profile_add_mod(&p, "gone-mod", "", 1), cat_profile_add_mod(&p, rows_id(9).c_str(), "", 0);
    cat_profile_save(&p), cat_profile_free(&p);
    for (int i = 0; i < kMods; i++) on_now[i] = 1;
    rebuild = true, frames(1);
    cat_profile_from_rows(&p, "Many"), cat_profile_save(&p), cat_profile_free(&p);
    on_now[5] = 0, rebuild = true, frames(1);   // Many would turn one on
    profiles_tab_opened();
    frames(6);
    check(on("Few") && seen("On in \"Few\": 4") && seen("Mod-0") && seen("Mod-2"), "the first one's mods, by name");
    check(seen("gone-mod (not installed)"), "one that is no longer here says so");
    check(find_text("gone-mod")->y < find_text("Mod-0")->y && find_text("Mod-0")->y < find_text("Mod-2")->y, "sorted by name");
    check(seen("What applying \"Few\" changes") && seen("Turns off"), "and beside it what applying it would change");
    // its own list is short, what it would turn off is not: the same stick and keys scroll that pane
    const float mine = find_text("Mod-0")->y, off = find_text("Turns off")->y;
    check(profiles_tab_scrolls(), "a long list of changes scrolls too");
    ImGui::GetIO().AddKeyAnalogEvent(ImGuiKey_GamepadRStickDown, true, 1.0f), frames(4);
    ImGui::GetIO().AddKeyAnalogEvent(ImGuiKey_GamepadRStickDown, false, 0.0f), frames(2);
    check((!find_text("Turns off") || find_text("Turns off")->y < off) && find_text("Mod-0")->y == mine && on("Few"), "by the right stick, the short one stays");
    for (int i = 0; i < 20; i++) press(ImGuiKey_PageDown);
    check(!seen("Turns off") && on("Few"), "by Page Down");
    for (int i = 0; i < 20; i++) press(ImGuiKey_PageUp);
    check(find_text("Turns off") && find_text("Turns off")->y == off && on("Few"), "and back up to its top");
    const Drawn *many = find_text("Many");
    const ImVec2 over(many->x + 20, many->y + 30);
    ImGui::GetIO().AddMousePosEvent(over.x, over.y), frames(2), ImGui::GetIO().AddMousePosEvent(over.x + 3, over.y), frames(3);
    check(seen("On in \"Many\": 60") && seen("What applying \"Many\" changes") && !seen("What applying \"Few\" changes") && seen("Turns on"),
          "the mouse on another one: its mods and what it would change");
    check(!strcmp(g_sel, "few") && !strcmp(g_diff_of, "few") && cat_diff_count(&g_diff, CATD_TURN_OFF), "the pick stays, and what Apply acts on");
    const CatDiffEntry *made = g_over.e;
    frames(20);
    check(made && g_over.e == made, "worked out once, not every frame");
    ImGui::GetIO().AddMousePosEvent(-1, -1), frames(3);
    check(seen("On in \"Few\": 4") && seen("What applying \"Few\" changes"), "the mouse away: the pick's again");
    press(RIGHT);
    check(on("Many") && seen("On in \"Many\": 60") && profiles_tab_scrolls(), "a long list scrolls");
    const float y = find_text("Mod-1")->y;
    ImGui::GetIO().AddKeyAnalogEvent(ImGuiKey_GamepadRStickDown, true, 1.0f), frames(10);
    ImGui::GetIO().AddKeyAnalogEvent(ImGuiKey_GamepadRStickDown, false, 0.0f), frames(2);
    check((!find_text("Mod-1") || find_text("Mod-1")->y < y) && on("Many"), "by the right stick; the cursor stays on the plate");
    for (int i = 0; i < 20; i++) press(ImGuiKey_PageDown);
    check(seen("Mod-9") && on("Many"), "by Page Down to its end");
    press(LEFT);
    check(on("Few") && seen("Mod-0"), "another profile: from the top");
}

// The player opened the entry with one device and goes on with the other: what is typed so far comes along.
static void from_the_keys_to_a_pad() {
    start(2);
    pad = false;
    button("Save current as");
    check(!entry_up && box_open() && seen("Name this setup"), "keys: a field of its own");
    ImGui::GetIO().AddInputCharactersUTF8("Evening"), frames(3);
    pad = true, frames(3);
    check(entry_up && !box_open() && entry_initial == "Evening", "a pad: its keyboard, with the name so far");
    answer("Evening drive");
    check(cat_profile_find_name("Evening drive") >= 0, "saved under it");
}

// A setup with mods that aren't here: two the library has, and more than the box has lines for that nobody has.
static void a_setup_that_lacks_mods() {
    start(2);
    CatProfile p = {};
    cat_profile_from_rows(&p, "Lacks");
    cat_profile_add_mod(&p, "soon-a", "", 1), cat_profile_add_mod(&p, "soon-b", "", 1);
    for (int i = 0; i < 7; i++) cat_profile_add_mod(&p, ("never-" + std::to_string(i)).c_str(), "", 1);
    cat_profile_save(&p), cat_profile_free(&p);
    profiles_tab_opened();
    frames(6);
    check(seen("Installed first") && seen("soon-a") && seen("never-0: nobody has it"), "the panel says what comes and what can't");
    auto ask = [] {
        while (box_open()) press(B); installed = "", g_diff_gen = ~0ull, frames(2);
        for (int i = 0; i < 40 && !on("Save"); i++) press(DOWN);
        go("Apply", LEFT), press(A);
    };
    ask();
    check(seen("Apply \"Lacks\"?") && seen("soon-a, soon-b") && seen("6 MB in all"), "what is installed first, and its size");
    check(seen("never-4: nobody has it") && seen("and 2 more"), "what can't be fetched, as many as there is room for");
    check(on("Install and turn on") && !seen("Turn on only what is here"), "nothing that is here would change");
    press(B);
    check(!box_open() && installed.empty(), "B installs nothing");
    on_now[1] = 0, rebuild = true, frames(3);
    ask();
    check(on("Install and turn on") && seen("Turn on only what is here"), "both answers");
    press(DOWN), press(A);
    check(!box_open() && installed.empty() && on_now[1] && seen("Not installed, so left out: soon-a, soon-b, never-0"), "only what is here");
    on_now[1] = 0, rebuild = true, frames(3), get_full = true;
    ask();
    check(seen("Too many files") && !seen("Install and turn on") && on("Turn on only what is here"), "no room for those that come");
    files_full = true;
    ask();
    check(seen("Too many files") && !seen("Turn on only what is here") && !seen("Yes"), "nor for the setup itself");
    press(A);
    check(!box_open() && !on_now[1], "OK changes nothing");
    files_full = get_full = false;
    ask();
    press(A);
    check(!box_open() && installed == "soon-a soon-b " && on_now[1], "installed, and what is here goes on at once");
    check(seen("left out: never-0, never-1, never-2 and 4 more") && !seen("left out: soon-a"), "nothing about those on their way");
}

// One of the library's comes and one doesn't: what only that one needs is not listed as going on, as it won't.
static void a_need_of_one_that_stays_out() {
    shelf = true, start(8);
    for (int i = 0; i < 8; i++) on_now[i] = i < 1;
    rebuild = true, frames(3);
    CatProfile p = {};
    snprintf(p.name, sizeof p.name, "Half");
    cat_profile_add_mod(&p, rows_id(0).c_str(), "", 1), cat_profile_add_mod(&p, rows_id(1).c_str(), "", 1);
    cat_profile_add_mod(&p, rows_id(6).c_str(), "", 1), cat_profile_add_mod(&p, "soon-a", "", 1);
    cat_profile_save(&p), cat_profile_free(&p);
    const CatProfile *half = NULL;
    for (int i = 0; i < cat_profile_count(); i++)
        if (!strcmp(cat_profile(i)->name, "Half")) half = cat_profile(i);
    static CatGetMany get;
    CatDiff d = {};
    make_diff(half, &d, &get, NULL, 0);
    std::string on;
    for (int i = 0; i < d.count; i++)
        if (d.e[i].kind == CATD_TURN_ON) on += std::string(d.e[i].id) + " ";
    check(get.n == 1 && on == rows_id(1) + " ", "only what goes on is listed");
    cat_diff_free(&d);
    shelf = false;
}

static void open_box(const char *id) {   // the cursor on the profile, then its Apply
    profiles_tab_opened(), frames(3);
    snprintf(g_sel, sizeof g_sel, "%s", id), g_place_cursor = true, frames(4);
    for (int i = 0; i < 40 && !on("Save"); i++) press(DOWN);
    go("Apply", LEFT), press(A);
}
// A mod that the library doesn't turn on: the rest is applied, and the message has its name and the reason.
static void the_library_refuses_one() {
    start(3);
    CatProfile p = {};
    cat_profile_from_rows(&p, "Three");
    cat_profile_save(&p), cat_profile_free(&p);
    for (int i = 0; i < 3; i++) on_now[i] = 0;
    rebuild = true, frames(3);
    keeps_out = 1, open_box("three"), press(A), frames(2), keeps_out = -1;
    check(on_now[0] && !on_now[1] && on_now[2] && seen("1 change could not be made") && seen("Mod-1 stayed as it was: "), "which mod stayed off, and why");
}

// The library turns an entry in parts on whole or not at all; the profile then turns on the parts it can, and one refused is one change.
static void a_part_is_refused() {
    parts = true, start(9);
    on_now[8] = 0, part_on[0] = part_on[1] = part_on[2] = 0, rebuild = true, frames(3);
    CatProfile p = {};
    cat_profile_from_rows(&p, "Two parts");
    cat_profile_add_mod(&p, rows_id(8).c_str(), "", 1);
    cat_profile_add_setting(&p, "a", "b:1"), cat_profile_add_setting(&p, "b", "b:1"), cat_profile_add_setting(&p, "c", "b:0");
    cat_profile_save(&p), cat_profile_free(&p);
    keeps_out = 8, open_box("two-parts"), press(A), frames(2), keeps_out = -1;
    check(part_on[0] && !part_on[1] && !part_on[2] && seen("1 change could not be made") && seen("Mod-8: b stayed as it was: "), "the one part, once, by its name");
    // one that lacks what it needs is still said, though no part was refused
    parts_lack = true, on_now[8] = 0, part_on[0] = part_on[1] = part_on[2] = 0, rebuild = true, frames(3);
    cat_profile_from_rows(&p, "One part"), cat_profile_add_mod(&p, rows_id(8).c_str(), "", 1), cat_profile_add_setting(&p, "a", "b:1");
    cat_profile_save(&p), cat_profile_free(&p);
    open_box("one-part"), press(A), frames(2);
    check(seen("1 change could not be made"), "what it needs is missing");
    parts_lack = false;
    // what it needs is refused: no part of it goes on either
    parts_need_9 = true, on_now[8] = on_now[9] = 0, part_on[0] = part_on[1] = part_on[2] = 0, rebuild = true, frames(3);
    cat_profile_from_rows(&p, "Needs nine"), cat_profile_add_mod(&p, rows_id(8).c_str(), "", 1), cat_profile_add_setting(&p, "a", "b:1");
    cat_profile_add_mod(&p, rows_id(9).c_str(), "", 1), cat_profile_save(&p), cat_profile_free(&p);
    keeps_out = 9, open_box("needs-nine"), press(A), frames(2);
    check(!on_now[9] && !part_on[0] && seen("2 changes could not be made") && seen("Mod-9 stayed as it was: "), "both stay off, for the one's reason");
    keeps_out = -1, open_box("needs-nine"), press(A), frames(2);
    check(on_now[9] && part_on[0] && !part_on[1] && !part_on[2] && !seen("could not be made"), "both go on once it is let in, the entry with only the part that the setup has on");
    // Mod-9 needs the entry, which is refused, and its part too when the settings are written: Mod-9 goes off again
    parts_need_9 = false, nine_needs_parts = true, on_now[8] = on_now[9] = 0, part_on[0] = part_on[1] = part_on[2] = 0, rebuild = true, frames(3);
    cat_profile_from_rows(&p, "Only b"), cat_profile_add_mod(&p, rows_id(8).c_str(), "", 1), cat_profile_add_setting(&p, "b", "b:1");
    cat_profile_add_mod(&p, rows_id(9).c_str(), "", 1), cat_profile_save(&p), cat_profile_free(&p);
    keeps_out = 8, open_box("only-b"), press(A), frames(2), keeps_out = -1;
    check(!on_now[9] && !part_on[1] && seen("2 changes could not be made") && seen("Mod-8: b stayed as it was: "), "it doesn't stay on without the entry");
    nine_needs_parts = false;
    parts = false, rebuild = true;
}
// With as many as there is room for, a new name says so and saves nothing. A long name is cut between two characters.
static void as_many_as_there_is_room_for() {
    start(2);
    std::string wide = "A";
    for (int i = 0; i < 39; i++) wide += "\xe6\x97\xa0";   // 118 bytes of 40 characters
    button("Save"), answer(wide.c_str());
    check(cat_profile_count() == 1 && strlen(cat_profile(0)->name) == 94, "whole characters only");
    CatProfile p = {};
    for (int i = 1; i < CATP_MAX; i++) {
        char n[8];
        snprintf(n, sizeof n, "p%02d", i);
        cat_profile_from_rows(&p, n), cat_profile_save(&p), cat_profile_free(&p);
    }
    frames(3), button("Save"), answer("One more");
    check(seen("There are 64 profiles already.") && cat_profile_count() == CATP_MAX, "no room for a new one");
}
// The setup turns Mod-5 (a script) and Mod-6 on, which needs Mod-7. The way back is saved before anything changes; when it can't be,
// nothing changes without a yes.
static void a_script_a_need_and_no_way_back() {
    special = true;
    start(2);
    std::string p5;
    CatProfile p = {};
    cat_profile_from_rows(&p, "Two more");
    for (int i = 5; i < 7; i++) {
        char id[CAT_ID];
        for (int k = 0; k < cat_count(); k++)
            if (!strcmp(cat_row(k)->name, ("Mod-" + std::to_string(i)).c_str())) snprintf(id, sizeof id, "%s", cat_row(k)->id);
        cat_profile_add_mod(&p, id, "", 1);
        if (i == 5) p5 = id;
    }
    cat_profile_save(&p);
    const std::string id = p.id;
    cat_profile_free(&p);
    profiles_tab_opened(), frames(6);
    open_box(id.c_str());
    check(seen("Apply \"Two more\"?") && seen("Also turns on: Mod-7"), "the mod another one needs is named");
    check(seen("Runs a script: Mod-5, Mod-6"), "and the two that run code of their own");
    press(B);
    const std::string before = profiles + "/before-apply.json";
    plat_file_mkdir_p(before.c_str());   // nothing can be saved there
    const int was = ended;
    open_box(id.c_str()), press(A), frames(2);
    check(box_open() && seen("no way back") && !on_now[5] && ended == was, "asked, and nothing has changed");
    check(on("Cancel"), "the cursor is on the answer that changes nothing");
    press(A);
    check(!box_open() && !on_now[5] && !on_now[6] && ended == was, "Cancel applies nothing");
    open_box(id.c_str()), press(A), frames(2), press(UP), press(A);
    check(!box_open() && on_now[5] && on_now[6] && on_now[7] && ended == was + 1, "applied after a yes, and an earlier setup's installs end");
    std::filesystem::remove(before);
    for (int i = 5; i < 8; i++) on_now[i] = 0;
    rebuild = true, cat_profiles_reload(), frames(3);
    open_box(id.c_str()), press(A), frames(2);
    check(!box_open() && on_now[5] && on_now[7] && cat_profile_find(CATP_BEFORE_ID) >= 0, "with a way back nothing is asked");
    open_box(CATP_BEFORE_ID), press(A), frames(2);
    check(!on_now[5] && !on_now[6] && !on_now[7] && on_now[1], "Before brings the setup back");
    ends_some = 2;
    open_box(CATP_BEFORE_ID), press(A), frames(2);
    check(on_now[5] && on_now[6] && on_now[7], "and Before again returns to the other");
    check(seen("Installs of the earlier setup that were canceled: 2."), "the installs that ended with the earlier setup are said");
    ends_some = 0;
    plat_file_mkdir_p((before + ".next").c_str());   // the new way back can't wait beside the old one
    open_box(CATP_BEFORE_ID), press(A), frames(2);
    check(box_open() && seen("no way back"), "asked again");
    press(A), std::filesystem::remove(before + ".next");
    held_open = before;   // it was kept beside, and then can't take its place
    open_box(CATP_BEFORE_ID), press(A), frames(2);
    held_open.clear();
    check(!on_now[5] && seen("The way back to the setup before could not be saved."), "a way back that was lost is said");
    // the settings file of a script that runs goes back before its page is saved over it
    const std::string sets = profiles + "/sets";
    mod_ui_reset(sets.c_str());
    ModView *v = (ModView *)calloc(1, sizeof *v);
    snprintf(v->id, sizeof v->id, "%s", cat_row(cat_find(p5.c_str()))->id);
    v->status = MOD_LOADED, v->field_count = 1;
    snprintf(v->fields[0].id, sizeof v->fields[0].id, "speed"), v->fields[0].type = MOD_INTEGER, v->fields[0].maximum = 9;
    mod_ui_publish(v);
    p = {};
    snprintf(p.id, sizeof p.id, "with-file"), snprintf(p.name, sizeof p.name, "With a file");
    cat_profile_add_mod(&p, p5.c_str(), "", 1);
    p.files = (CatProfileFile *)calloc(1, sizeof *p.files), p.file_count = 1;
    snprintf(p.files[0].id, sizeof p.files[0].id, "%s", p5.c_str()), p.files[0].text = strdup("version=1\nold=s:x\n");
    cat_profile_save(&p), cat_profile_free(&p);
    frames(3), open_box("with-file"), press(A), frames(2);
    uint64_t size = 0;
    char *text = (char *)plat_file_read((sets + "/" + p5 + ".ini").c_str(), &size);
    check(text && std::string(text, (size_t)size) == "version=1\nold=s:x\n", "a running script's file is put back");
    free(text), free(v);
    mod_ui_reset(nullptr);
    special = false, rebuild = true;
}

// Mod-5's script at work, as runtime/mod_runtime.c does it: what waits for it, each saved with its whole page.
static void script_works() {
    ModAction a;
    while (mod_ui_pop(&a))
        for (int f = 0; f < lua.field_count && mod_ui_action_current(&a); f++)
            if (!strcmp(lua.fields[f].id, a.field) && lua.fields[f].value != a.value) lua.fields[f].value = a.value, mod_settings_save(&lua);
    mod_ui_publish(&lua);
}
// A script that runs has its page's values from a setup, with no settings page open, also when that setup turns the mod off: it runs
// until the game ends. The rows are never built again here: the setups go by the page.
static void a_running_script_that_goes_off() {
    special = true;
    start(6);
    const std::string sets = profiles + "/sets", id = cat_row(cat_find([] {
        for (int k = 0; k < cat_count(); k++) if (!strcmp(cat_row(k)->name, "Mod-5")) return cat_row(k)->id;
        return "";
    }()))->id, file = sets + "/" + id + ".ini";
    plat_file_mkdir_p(sets.c_str());
    write_file(file, "version=1\nspeed=i:3\nfar=i:2\nold=s:x\n");
    mod_ui_reset(sets.c_str());
    lua = {};
    snprintf(lua.id, sizeof lua.id, "%s", id.c_str());
    lua.status = MOD_LOADED, lua.field_count = 2;
    for (int f = 0; f < 2; f++) {
        ModField *x = &lua.fields[f];
        snprintf(x->id, sizeof x->id, "%s", f ? "far" : "speed"), snprintf(x->label, sizeof x->label, "%s", f ? "Far" : "Speed");
        x->type = MOD_INTEGER, x->minimum = 1, x->maximum = 9, x->value = x->default_value = 1;
    }
    mod_settings_load(&lua), mod_ui_publish(&lua);
    rebuild = true, frames(3);
    CatProfile p = {};   // it turns the mod off and has a value for it
    snprintf(p.id, sizeof p.id, "off-seven"), snprintf(p.name, sizeof p.name, "Off seven");
    cat_profile_add_mod(&p, id.c_str(), "", 0), cat_profile_add_setting(&p, "speed", "i:7"), cat_profile_add_setting(&p, "far", "i:2");
    cat_profile_save(&p), cat_profile_free(&p);
    const auto page = [](int f) { static ModView v; return cat_page(cat_find(lua.id), &v) ? v.fields[f].value : -1; };
    const auto agree = [&](int speed, const char *what) {
        const std::string s = read_file(file), want = "speed=i:" + std::to_string(speed) + "\n";
        check(lua.fields[0].value == speed && page(0) == speed && s.find(want) != std::string::npos && s.find("old=s:x\n") != std::string::npos, what);
    };
    open_box("off-seven"), press(A), frames(2);
    check(!seen("could not be made") && seen("Applied \"Off seven\"") && !on_now[5], "all of a setup that turns a running script off");
    check(page(0) == 7, "its page says so before the script has saved it");
    script_works(), agree(7, "the setup's value, in the page and the file");
    for (int turn = 0; turn < 4; turn++) {   // "Before" again and again in one run
        const int to = turn & 1 ? 7 : 3;
        frames(3), open_box(CATP_BEFORE_ID);
        check(seen(turn & 1 ? "Mod-5: Speed: 3 -> 7" : "Mod-5: Speed: 7 -> 3"), "the box has the setting, as the page has it now");
        mod_ui_interaction(1), press(A), frames(2), mod_ui_interaction(0);   // and the menu closes before the script gets to it
        check(!box_open() && !seen("could not be made") && on_now[5] == !(turn & 1), "all of Before");
        script_works(), agree(to, "Before's value, in the page and the file");
        const CatProfile *kept = cat_profile(cat_profile_find(CATP_BEFORE_ID));
        std::string had;
        for (int m = 0; m < kept->mod_count; m++)
            for (int k = 0; kept->mods[m].id == id && k < kept->mods[m].setting_count; k++)
                if (!strcmp(kept->settings[kept->mods[m].first_setting + k].key, "speed")) had = kept->settings[kept->mods[m].first_setting + k].value;
        check(had == (turn & 1 ? "i:3" : "i:7"), "the new way back has what the page had");
        lua.fields[1].value = 4 + turn, mod_settings_save(&lua), mod_ui_publish(&lua);   // the script's page is saved later in the run
        agree(to, "and after the next save");
        lua.fields[1].value = 2, mod_settings_save(&lua), mod_ui_publish(&lua);
    }
    // the way back can't be kept from a file the script has yet to write
    open_box(CATP_BEFORE_ID), press(A), frames(2);
    open_box(CATP_BEFORE_ID), press(A), frames(2);
    check(box_open() && seen("no way back"), "asked while the script has not saved its page");
    press(A), script_works(), agree(3, "what was applied stays");
    lua.fields[0].value = 5, mod_ui_publish(&lua);
    check(cat_profile_from_rows(&p, "Now") && std::string(cat_profile_write(&p)).find("i:5") != std::string::npos, "a setup that is saved has the page's value too");
    cat_profile_free(&p);
    lua.fields[0].value = 3, mod_ui_publish(&lua);
    // The script stops before the setting is written, the page with it: the value is in the file, and the player is told. Never "could not
    // be made", which is for a value that is nowhere.
    const ModView running = lua;
    const CatProfile *off = cat_profile(cat_profile_find("off-seven"));
    check(off != nullptr, "the setup is there");
    stops_at_once = true, open_box("off-seven"), press(A), frames(2), stops_at_once = false;
    check(!on_now[5] && !lua.field_count && !seen("could not be made"), "all of a setup whose script stops at once");
    check(seen("Saved for when they are on again: the settings of Mod-5."), "and where its settings went");
    check(read_file(file).find("speed=i:7\n") != std::string::npos && read_file(file).find("old=s:x\n") != std::string::npos, "they are in its file");
    // a real failure: the file can't be written
    lua = running, mod_ui_publish(&lua), on_now[5] = 1, rebuild = true;
    mod_settings_save(&lua), frames(3);
    stops_at_once = true, open_box("off-seven");
    plat_file_delete(file.c_str()), plat_file_mkdir_p(file.c_str());   // a folder of that name
    press(A), frames(2);
    check(seen("could not be made") || seen("no way back"), "a value that is nowhere is said");
    if (box_open()) press(DOWN), press(A), frames(2), check(seen("could not be made"), "and counted once applied");
    stops_at_once = false, plat_fs_rmdir(file.c_str());
    lua = running, mod_ui_publish(&lua), on_now[5] = 1, rebuild = true;
    mod_settings_save(&lua), frames(3);
    // every mod off: the script's settings stay as they are
    const std::string was = read_file(file);
    check(on_now[5] && !box_open(), "it is on");
    g_want = BOX_ALL_OFF, frames(4), press(A), frames(2), script_works();
    check(!on_now[5] && !seen("could not be made") && read_file(file) == was && page(0) == 3, "every mod off leaves the settings alone");
    frames(3), open_box(CATP_BEFORE_ID), press(A), frames(2), script_works();
    check(on_now[5] && !seen("could not be made") && read_file(file) == was, "and Before turns them on again");
    lua = {}, special = false, rebuild = true;
    mod_ui_reset(nullptr);
}

// Saves that need a mod: Apply and "Turn all mods off" say how many before it goes off, and their cursor starts on Cancel then.
static void asks_about_saves() {
    start(3);
    says_saves = 4, rebuild = true, frames(3);
    CatProfile p = {};
    snprintf(p.id, sizeof p.id, "saves-test"), snprintf(p.name, sizeof p.name, "Saves test");
    cat_profile_add_mod(&p, rows_id(0).c_str(), "", 1), cat_profile_add_mod(&p, rows_id(4).c_str(), "", 1);
    cat_profile_save(&p), cat_profile_free(&p);
    profiles_tab_opened(), frames(6);
    open_box("saves-test");
    check(seen("Every save will need it.") && !seen("of your saves") && on("Confirm"), "a mod that goes on says its sentence, and has the cursor on Confirm");
    press(B);
    save_needs = {rows_id(1), rows_id(2), rows_id(0)}, frames(2);
    open_box("saves-test");
    check(seen("2 of your saves need these mods") && seen("Every save will need it.") && on("Cancel"), "saves at stake: how many, and the cursor on Cancel");
    press(A), frames(2);
    check(!box_open() && on_now[1] && on_now[2] && !on_now[4], "Cancel changes nothing");
    g_want = BOX_ALL_OFF, frames(4);
    check(seen("3 of your saves need these mods") && on("Cancel"), "every mod off asks the same way");
    press(A), frames(2);
    check(!box_open() && on_now[0] && on_now[1] && on_now[2], "and Cancel leaves them on");
    save_needs.clear(), frames(2), g_want = BOX_ALL_OFF, frames(4);
    check(!seen("of your saves") && on("Confirm"), "no save needs one: as before");
    save_needs = {rows_id(1)}, frames(6);
    check(on("Cancel"), "one turns up under the box: the cursor goes to Cancel");
    press(B);
    says_saves = -1, rebuild = true, frames(3);
}

// A mod that is on and a script that starts with the setup both change settings: one heading, one count. And the values of a mod that
// isn't here are words too, not the text of a settings file.
static void settings_in_plain_words() {
    special = true;
    start(6);
    std::string script;
    for (int k = 0; k < cat_count(); k++) if (!strcmp(cat_row(k)->name, "Mod-5")) script = cat_row(k)->id;
    const std::string sets = profiles + "/sets";
    plat_file_mkdir_p(sets.c_str());
    write_file(sets + "/ghost.ini", "version=1\nglow=b:1\nmode=e:very_far\n");
    write_file(sets + "/" + script + ".ini", "version=1\nspeed=i:3\n");
    mod_ui_reset(sets.c_str());
    on_now[5] = 0;
    lua = {};   // stands in for a page of its own: Mod-5's settings, as those of a mod that is on
    rebuild = true, frames(3);
    CatProfile p = {};
    snprintf(p.id, sizeof p.id, "words"), snprintf(p.name, sizeof p.name, "Words");
    cat_profile_add_mod(&p, script.c_str(), "", 1), cat_profile_add_setting(&p, "speed", "i:7");
    cat_profile_add_mod(&p, "ghost", "", 1), cat_profile_add_setting(&p, "glow", "b:0");
    cat_profile_save(&p), cat_profile_free(&p);
    frames(3), go("Words", DOWN), frames(3);
    check(seen("ghost: Glow: On -> Off") && seen("ghost: Mode: Very far -> default"), "the values in words");
    check(!seen("b:1") && !seen("e:very"), "and none as a file has them");
    // the two kinds side by side
    for (int i = 0; i < g_diff.count; i++)
        if (g_diff.e[i].kind == CATD_SETTING_START) {
            CatDiffEntry *more = (CatDiffEntry *)realloc(g_diff.e, (size_t)(g_diff.count + 1) * sizeof *more);
            g_diff.e = more, more[g_diff.count] = more[i], more[g_diff.count++].kind = CATD_SETTING;
            break;
        }
    frame();
    int heads = 0;
    for (const Drawn &d : drawn) heads += d.text == "Changes settings";
    check(heads == 1, "one heading for them in the panel");
    g_want = BOX_APPLY, frames(3);
    check(seen("Changes settings: 2") && !seen("Changes settings: 1"), "and one count in the question");
    press(B);
    special = false, rebuild = true, g_diff_gen = ~0ull;
    mod_ui_reset(nullptr);
}

// Every setting of a mod is set first, then its file is written once.
static void settings_are_written_together() {
    start(3);
    const std::string id = rows_id(1);
    data_view = {}, data_writes = 0;
    snprintf(data_view.id, sizeof data_view.id, "%s", id.c_str());
    data_view.field_count = 3;
    CatProfile p = {};
    snprintf(p.id, sizeof p.id, "three"), snprintf(p.name, sizeof p.name, "Three");
    cat_profile_add_mod(&p, id.c_str(), "", 1);
    for (int f = 0; f < 3; f++) {
        ModField *x = &data_view.fields[f];
        snprintf(x->id, sizeof x->id, "f%d", f), snprintf(x->label, sizeof x->label, "F%d", f);
        x->type = MOD_INTEGER, x->minimum = 1, x->maximum = 9, x->value = x->default_value = 1;
        cat_profile_add_setting(&p, x->id, "i:4");
    }
    cat_profile_save(&p), cat_profile_free(&p);
    rebuild = true, frames(3);
    open_box("three"), press(A), frames(2);
    check(seen("Applied \"Three\"") && !seen("could not be made"), "a mod with three settings");
    check(data_view.fields[0].value == 4 && data_view.fields[1].value == 4 && data_view.fields[2].value == 4, "all three set");
    check(data_writes == 1, "and written once");
    data_view = {}, rebuild = true, frames(3);
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    setvbuf(stdout, NULL, _IONBF, 0);   // a crash loses no line
    folder = argv[1], profiles = folder + "/profiles";
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 800), io.DeltaTime = 1.0f / 60, io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad | ImGuiBackendFlags_RendererHasVtxOffset;
    io.Fonts->Build();
    cat_source_use(&kSource);
    the_mods_of_a_profile();
    from_the_keys_to_a_pad();
    a_setup_that_lacks_mods();
    a_need_of_one_that_stays_out();
    the_library_refuses_one();
    a_part_is_refused();
    as_many_as_there_is_room_for();
    a_script_a_need_and_no_way_back();
    a_running_script_that_goes_off();
    asks_about_saves();
    settings_in_plain_words();
    settings_are_written_together();
    ImGui::DestroyContext();
    if (!failures) printf("ok %d\n", checks);
    else printf("%d of %d checks failed\n", failures, checks);
    return failures;
}
