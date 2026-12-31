// The mod catalog's Collections tab (runtime/ui/catalog_collections_tab.cpp) drawn headless by ImGui over the real model, on
// made-up mods and collection files, and driven with a pad, keys and a mouse, for tests/mod_catalog_collections_tab_test.py:
// turning a collection on and off, the box and its reasons, the footer's words, and rows that are built anew under the box.
// argv[1]: a mods folder with an empty pack/collections in it. What is on screen is read from the texts ImGui draws (ui_spy, as tests/mod_catalog_grid_check.cpp).
// Prints "ok <n>" or a "FAIL <check>" per failure.
#include "../runtime/ui/catalog_collections_tab.cpp"

#include <stdarg.h>
#include <string>
#include <vector>

extern "C" {
#include "mod_catalog_queue.h"
#include "mod_catalog_source.h"
#include "mod_ids.h"
#include "mod_library.h"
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

// ---- the mods, as a source that builds the rows anew whenever it is told to
struct Mod { std::string id; int on; unsigned flags; int applies; std::string needs; const char *saves = NULL; };
static std::vector<Mod> mods;
static bool rebuild;
static std::string folder;
static Mod *mod(const char *id) {
    for (Mod &m : mods)
        if (m.id == id) return &m;
    return NULL;
}
extern "C" {
static int take(CatRow *rows, int *n, CatSetting *, int *ns) {
    if (!rebuild) return 0;
    rebuild = false;
    *ns = 0, *n = (int)mods.size();
    for (int i = 0; i < *n; i++) {
        CatRow *r = &rows[i];
        memset(r, 0, sizeof *r);
        snprintf(r->id, sizeof r->id, "%s", mods[i].id.c_str()), snprintf(r->name, sizeof r->name, "Mod-%s", r->id);
        r->on = mods[i].on, r->flags = mods[i].flags | CAT_F_DATA, r->applies = mods[i].applies;
        if (mods[i].saves) r->saves_which = MOD_SAVES_EVERY, snprintf(r->saves_text, sizeof r->saves_text, "%s", mods[i].saves);
        if (!mods[i].needs.empty()) snprintf(r->needs[r->need_count++].id, CAT_ID, "%s", mods[i].needs.c_str());
    }
    cat_deps_apply(rows, *n);
    return 1;
}
static int source_set_on(const CatRow *r, int on) { return mod(r->id)->on = on, 0; }
const char *romfs_mods_dir(void) { return folder.c_str(); }
const char *test_key(const char *) { return NULL; }
int test_key_set(const char *) { return 0; }
int g_test_hooks;
const char *cfg_value(const char *) { return "en"; }
const char *ov_language(void) { return "en-US"; }
unsigned cfg_version(void) { return 1; }
void rt_log(const char *, ...) {}
void rt_mods_shutdown(void) {}
int cat_row_waits_for_start(const CatRow *r) { return r->waits != 0; }
}
// ---- the mod library: an install is done as soon as it is looked at
static int files_on;   // the lines of romfs-enabled.txt
static ModLibSetStatus set;
static std::string installed;   // the ids of each install, "+" before it
extern "C" {
int romfs_mods_priority(char (*ids)[65], int cap) {
    for (int i = 0; i < files_on && i < cap; i++) snprintf(ids[i], 65, "f%d", i);
    return files_on;
}
void modlib_status(ModLibStatus *s) { memset(s, 0, sizeof *s), s->index_ok = 1; }
int mod_journal_damaged_at(int, char *) { return 0; }
void modlib_set_status(ModLibSetStatus *s) { *s = set; }
int modlib_ask(ModLibAsk *) { return 0; }
int modlib_install_set(const char (*ids)[65], int n) {
    installed += "+";
    for (int i = 0; i < n; i++) installed += std::string(i ? " " : "") + ids[i], mod(ids[i])->flags &= ~CAT_F_AVAILABLE;
    rebuild = true;
    set.state = MODLIB_SET_DONE;
    return ++set.serial;
}
void modlib_stop(int) {}
void modlib_install(const char *) {}
void modlib_remove(const char *) {}
void modlib_remove_group(const char *) {}
// saves that need a mod: save_needs[i] is the one save i needs
static std::vector<std::string> save_needs;
int saves_need_count(int (*wanted)(const char *id, void *ctx), void *ctx) {
    int n = 0;
    for (const std::string &id : save_needs) n += wanted(id.c_str(), ctx) != 0;
    return n;
}
uint32_t mod_state_needs_serial(void) { return 0; }
int saves_need_asking(int *) { return 0; }
int cat_part_id(int, const char *, char *, size_t) { return 0; }
void modlib_refresh(void) {}
int modlib_refusal(void) { return 0; }
int modlib_page(const char *, char *, size_t) { return 0; }
int modlib_requires(const char *, char *) { return 0; }
int cat_saves_placed(const char *, CatRow *) { return 0; }
int cat_card_path_ok(const char *) { return 1; }
int cat_card_json(CatRow *, const char *, size_t, const char *, CatWarn, void *) { return 0; }
void cat_card_ini(CatRow *, const char *, size_t, CatWarn, void *) {}
const char *cat_source_name(int) { return "site"; }
}
static const CatSource kSource = {take, source_set_on};
CatCover catalog_picture(const char *, int) { return {}; }

#include "menu_pad_last_stub.h"
#include "mod_catalog_own_stub.h"

// ---- driving it
static int checks, failures;
static void check(bool yes, const char *name) {
    checks++;
    if (!yes) failures++, printf("FAIL %s\n", name);
}
static void frame() {
    drawn.clear();
    ImGui::NewFrame();
    menu_pad_frame();
    cat_refresh();
    cat_collection_notes_watch();
    ImGui::SetNextWindowPos(ImVec2(0, 0)), ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("##catalog", NULL, ImGuiWindowFlags_NoDecoration);
    collections_tab(0.8f, true, 40);
    ImGui::End();
    ImGui::Render();
}
static void frames(int n) { while (n--) frame(); }
static void press(ImGuiKey k) {
    ImGui::GetIO().AddKeyEvent(k, true);
    frames(2);
    ImGui::GetIO().AddKeyEvent(k, false);
    frames(4);
}
static const ImGuiKey A = ImGuiKey_GamepadFaceDown, B = ImGuiKey_GamepadFaceRight, X = ImGuiKey_GamepadFaceUp, RIGHT = ImGuiKey_GamepadDpadRight;
static void click(const char *text, int button) {
    const Drawn *d = find_text(text);
    if (!d) return;
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(d->x + 4, d->y + 6);
    frame();
    io.AddMouseButtonEvent(button, true);
    frame();
    io.AddMouseButtonEvent(button, false);
    frames(3);
    io.AddMousePosEvent(-1, -1);
    frame();
}
static bool box_open() { return ImGui::IsPopupOpen((const char *)NULL, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel); }
static std::string on_now() {
    std::string s;
    for (const Mod &m : mods)
        if (m.on) s += (s.empty() ? "" : " ") + m.id;
    return s;
}
static void write_shelf(const char *id, const char *name, const char *list, const char *pitch = "") {
    char text[1024], path[1200];
    snprintf(text, sizeof text, "{\"format\":1,\"id\":\"%s\",\"name\":\"%s\",\"pitch\":\"%s\",\"mods\":[%s]}", id, name, pitch, list);
    snprintf(path, sizeof path, "%s/pack/collections/%s.json", folder.c_str(), id);
    plat_file_write(path, text, strlen(text));
}
// "was" and "pack" are on, "need", "pose" (needs it) and "photo" off; the collections Cameras (was, pose, photo) and Weather (photo, sky).
static void start() {
    while (box_open()) press(B);
    mods = {{"was", 1, 0, CAT_APPLIES_LIVE, ""}, {"need", 0, 0, CAT_APPLIES_LIVE, ""}, {"pose", 0, 0, CAT_APPLIES_LOAD, "need"},
            {"photo", 0, 0, CAT_APPLIES_RESTART, ""}, {"sky", 0, 0, CAT_APPLIES_LIVE, ""}};
    rebuild = true;
    static int run;
    char notes[1200];
    snprintf(notes, sizeof notes, "%s/notes-%d.json", folder.c_str(), run++);
    cat_collection_notes_file(notes);
    collections_tab_opened();
    g_cursor = 0;
    ImGui::SetNavCursorVisible(false);   // opened by --mod-catalog: nothing was pressed yet
    frames(5);
}
static bool a_says(const char *t) { return !strcmp(collections_tab_hint(), t); }
static bool x_says(const char *t) { const char *x = collections_tab_hint_x(); return t ? x && !strcmp(x, t) : !x; }

static void on_and_off() {
    start();
    check(seen("Cameras") && seen("Weather") && a_says("Turn on") && x_says(NULL), "off: A turns on, X says nothing");
    press(A);
    check(seen("Turn on \"Cameras\"?"), "A asks about turning on");
    press(A);
    check(on_now() == "was need pose photo" && seen("Turned on: Mod-need, Mod-pose, Mod-photo"), "on");
    check(a_says("Turn off") && x_says(NULL), "all on: A turns off, no hint for X");
    press(A);
    check(seen("Turn off \"Cameras\"?") && seen("Turns off") && seen("Mod-pose, Mod-photo, Mod-need"), "A asks about turning off");
    check(seen("Stays on") && seen("On before the collection: Mod-was") && seen("Their settings are kept."), "what stays, and why");
    check(!seen("no note") && !seen("Turned on:"), "nothing about notes, and the lines of the last change are gone");
    check(!seen("Waits for"), "what still waited to turn on has nothing to wait for");
    press(B);
    check(!box_open() && on_now() == "was need pose photo", "B changes nothing");
    press(X);
    check(seen("Turn off \"Cameras\"?"), "X does the same");
    press(A);
    check(!box_open() && on_now() == "was" && seen("Turned off: Mod-pose, Mod-photo, Mod-need") && seen("Still on: Mod-was"), "off, and it says so");
    check(a_says("Turn on") && x_says(NULL), "A turns on again");
    // the ones that run by now wait for the next load and the next start
    mod("need")->on = mod("pose")->on = mod("photo")->on = 1, rebuild = true;
    frames(2);
    press(A);
    check(seen("The catalog has no note of what was on before") && seen("Mod-was, Mod-pose, Mod-photo") && !seen("Stays on"), "all on by hand: it says there is no note");
    check(seen("Waits for the next load") && seen("Waits for the next start"), "what waits, each kind by itself");
}

// Saves that need a mod: the sentence before it goes on, how many before it goes off, and the cursor on Cancel then.
static void asks_about_saves() {
    start();
    mod("pose")->saves = "Every save will need it.", rebuild = true, frames(3);
    press(A);
    check(seen("Every save will need it.") && !seen("of your saves"), "a mod that goes on says its sentence");
    press(A);
    check(on_now() == "was need pose photo", "the cursor is on the answer that turns it on");
    save_needs = {"pose", "photo", "was"}, frames(2);
    press(A);
    check(seen("Turn off \"Cameras\"?") && seen("2 of your saves need these mods"), "how many saves need what goes off; what stays on doesn't count");
    press(A);
    check(!box_open() && on_now() == "was need pose photo", "the cursor is on Cancel, which changes nothing");
    press(A), press(ImGuiKey_GamepadDpadUp), press(A);
    check(!box_open() && on_now() == "was", "and Confirm is one step up");
    save_needs.clear();
    press(A), press(A), press(A);
    check(box_open() && on_now() == "was need pose photo", "asked with no save at stake");
    save_needs = {"pose"}, frames(6);   // the game saves under the box
    press(A);
    check(!box_open() && on_now() == "was need pose photo", "a save that needs it turns up under the box: the cursor goes to Cancel");
    save_needs.clear();
}

static void too_many_files() {
    start();
    files_on = 256;
    press(A);
    check(seen("Turn on \"Cameras\"?") && seen("Only 256 mods") && !seen("Confirm"), "past the most mods of game files: said, nothing to confirm");
    press(A);
    check(!box_open() && on_now() == "was", "OK changes nothing");
    files_on = 0;
}

static void installs_what_is_missing() {
    start();
    // Weather lists photo and sky: sky and what it needs are in the library now
    mod("sky")->flags = CAT_F_AVAILABLE, mod("sky")->needs = "clouds", mods.push_back({"clouds", 0, CAT_F_AVAILABLE, CAT_APPLIES_LIVE, ""});
    mod("photo")->on = 1, rebuild = true;
    frames(3);
    press(RIGHT);
    check(a_says("Turn on") && x_says("Turn off"), "one is missing and can be had: A gets it, X turns off");
    press(A);
    check(seen("Installed first") && seen("Mod-clouds, Mod-sky") && !seen("Not installed"), "what it installs, needs too");
    check(seen("Install and turn on") && !seen("Turn on only what is here"), "nothing else to turn on");
    press(B);
    check(installed.empty() && on_now() == "was photo", "B installs nothing");
    mod("photo")->on = 0, rebuild = true, frames(3);
    press(A);
    check(seen("Mod-photo") && seen("Turn on only what is here"), "both answers");
    files_on = 254;
    press(B), press(A);
    check(seen("Only 256 mods") && !seen("Install and turn on") && seen("Turn on only what is here"), "room for the one that is here, not for all");
    files_on = 0;
    press(B), press(A), press(ImGuiKey_GamepadDpadDown), press(A);
    check(installed.empty() && on_now() == "was photo" && seen("Not installed: Mod-sky"), "only what is here");
    mod("photo")->on = 0, rebuild = true, frames(3);

    mod("clouds")->flags = 0, mod("clouds")->on = 1, rebuild = true, frames(3);   // what sky needs is here and on before
    press(A), press(A);
    check(on_now() == "was photo clouds", "the ones that are here go on at once");
    check(!seen("Not installed: Mod-sky"), "nothing about one that is on its way");
    for (int i = 0; i < 20; i++) cat_queue_tick(1000 + i), frame();
    check(installed == "+sky" && on_now() == "was photo sky clouds", "installed, and on");
    check(a_says("Turn off"), "all on now");
    press(A);
    check(seen("Turn off \"Weather\"?") && !seen("no note"), "it has its note");
    press(A);
    check(on_now() == "was clouds", "only what it turned on goes off: what was on before stays");
}

static void only_some_are_on() {
    start();
    press(A), press(A);
    mods.push_back({"new", 0, 0, CAT_APPLIES_LIVE, ""});
    write_shelf("cameras", "Cameras", "\"was\",\"pose\",\"photo\",\"new\"");
    rebuild = true;
    frames(3);
    check(a_says("Turn on") && x_says("Turn off"), "a new one is off: A turns on the rest, X turns off");
    press(A);
    check(seen("Turn on \"Cameras\"?"), "A does");
    press(B);
    for (int how = 0; how < 3; how++) {
        if (how == 0) press(X);
        else if (how == 1) press(ImGuiKey_Space);
        else click("Cameras", 1);
        check(seen("Turn off \"Cameras\"?"), how == 0 ? "X does" : how == 1 ? "Space does" : "a right click does");
        press(B);
    }
    click("Cameras", 0);
    check(seen("Turn on \"Cameras\"?"), "a left click is A");
    press(B);
    press(RIGHT);
    check(g_cursor == 1 && a_says("Turn on") && x_says(NULL), "the words are the other card's when the cursor is there");
    press(X);
    check(seen("Turn on \"Weather\"?") && !seen("Turn off \""), "X on one that is off can only turn it on");
    press(B);
    write_shelf("cameras", "Cameras", "\"was\",\"pose\",\"photo\"");
}

// The sentence on a card: on two whole lines, the second with "..." when there is more of it.
static void a_long_pitch() {
    write_shelf("cameras", "Cameras", "\"was\",\"pose\",\"photo\"",
                "Alpha words about the cameras of this collection, and how each of them looks at the world from a place of its own. "
                "Then a good many more words, so that the sentence would need five or six lines on the card it stands on, and Omega.");
    write_shelf("weather", "Weather", "\"photo\",\"sky\"", "A short one.");
    start();
    const Drawn *one = find_text("Alpha"), *two = NULL, *dots = find_text("...");
    int lines = 0;
    for (const Drawn &d : drawn)
        if (one && d.x == one->x && d.y > one->y && d.y < one->y + ImGui::GetFontSize() * 1.6f) two = &d, lines++;
    check(one && lines == 1 && dots && dots->y == two->y && dots->x > two->x, "two lines, the last with an ellipsis");
    check(!seen("Omega") && seen("A short one.") && !seen("A short one..."), "nothing past them, and a short one as it is");
    write_shelf("weather", "Weather", "\"photo\",\"sky\"");
    write_shelf("cameras", "Cameras", "\"was\",\"pose\",\"photo\"");
}

static void none_at_all() {
    char dir[1200], away[1200];
    snprintf(dir, sizeof dir, "%s/pack/collections", folder.c_str()), snprintf(away, sizeof away, "%s/pack/put-away", folder.c_str());
    check(rename(dir, away) == 0, "put away");
    start();
    check(seen("No collections") && !collections_tab_hint() && !collections_tab_hint_x(), "an empty tab offers nothing to turn on");
    check(rename(away, dir) == 0, "put back");
    start();
    check(a_says("Turn on"), "and they are back");
}

static void why_they_stay() {
    start();
    press(A), press(A);
    mods.push_back({"chaser", 1, 0, CAT_APPLIES_LIVE, "need"});
    mod("pose")->flags = CAT_F_PARTS;
    rebuild = true;
    frames(2);
    press(RIGHT), press(A), press(A);
    check(mod("sky")->on == 1, "Weather on too");
    press(ImGuiKey_GamepadDpadLeft);
    press(A);
    check(seen("On before the collection: Mod-was") && seen("Also in \"Weather\": Mod-photo") && seen("Needed by Mod-chaser: Mod-need"),
          "each reason");
    if (failures) return;
    check(find_text("On before the")->y < find_text("Also in \"")->y && find_text("Also in \"")->y < find_text("Needed by")->y, "in their order");
    check(seen("Mod-pose comes back with its usual parts."), "a folded card's parts are not kept");
    press(A);
    check(on_now() == "was need photo sky chaser", "only the one goes");
    press(RIGHT), press(A), press(A);
    check(on_now() == "was need chaser", "and the shared one with the other collection");
}

static void nothing_to_turn_off() {
    start();
    press(RIGHT), press(A), press(A);
    check(on_now() == "was photo sky", "Weather on");
    mods.push_back({"p", 1, 0, CAT_APPLIES_LIVE, "photo"}), mods.push_back({"s", 1, 0, CAT_APPLIES_LIVE, "sky"});
    rebuild = true;
    frames(2);
    press(A);
    check(seen("Nothing to turn off in \"Weather\".") && seen("Needed by Mod-p: Mod-photo") && seen("OK") && !seen("Confirm") && !seen("settings are kept"),
          "everything has to stay: it says so, with OK alone");
    press(B);
    char ids[2][CAT_ID];
    check(cat_collection_noted(cat_collection(1), ids, 2) == 2, "B leaves the note");
    press(A), press(A);
    check(!box_open() && on_now() == "was photo sky p s" && !cat_collection_noted(cat_collection(1), ids, 2), "OK ends it, and nothing went off");
}

static void rows_built_anew_under_the_box() {
    start();
    press(A), press(A), press(A);
    check(seen("Turn off \"Cameras\"?"), "the box");
    // the numbers move and the player's own mod now needs one of them
    std::vector<Mod> turned(mods.rbegin(), mods.rend());
    mods = turned;
    mods.insert(mods.begin(), {"first", 1, 0, CAT_APPLIES_LIVE, "photo"});
    rebuild = true;
    frames(3);
    check(box_open() && seen("Mod-pose, Mod-need") && seen("Needed by Mod-first: Mod-photo"), "it stays open and says what is so now");
    press(A);
    check(on_now() == "first photo was", "Confirm acts on the mods it named, not on old numbers");

    // the last one that could go has to stay: OK alone, under the cursor; then back, with the cursor on Cancel
    start();
    press(RIGHT), press(A), press(A), press(A);
    check(seen("Turn off \"Weather\"?"), "the box");
    mods.push_back({"p", 1, 0, CAT_APPLIES_LIVE, "photo"}), mods.push_back({"s", 1, 0, CAT_APPLIES_LIVE, "sky"});
    rebuild = true;
    frames(3);
    check(box_open() && seen("Nothing to turn off in"), "nothing left to turn off");
    mod("p")->on = mod("s")->on = 0, rebuild = true;
    frames(3);
    check(box_open() && seen("Turn off \"Weather\"?") && seen("Confirm"), "and again there is");
    press(A);
    check(!box_open() && mod("photo")->on && mod("sky")->on, "a press meant for OK is no Confirm");
    press(A);
    mods.push_back({"p2", 1, 0, CAT_APPLIES_LIVE, "photo"}), mods.push_back({"s2", 1, 0, CAT_APPLIES_LIVE, "sky"});
    rebuild = true;
    frames(3);
    press(A);
    check(!box_open(), "OK has the cursor when it takes the answers' place");
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    setvbuf(stdout, NULL, _IONBF, 0);   // a crash loses no line
    folder = argv[1];
    write_shelf("cameras", "Cameras", "\"was\",\"pose\",\"photo\"");
    write_shelf("weather", "Weather", "\"photo\",\"sky\"");
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 800), io.DeltaTime = 1.0f / 60, io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    io.Fonts->Build();
    cat_source_use(&kSource);
    on_and_off();
    asks_about_saves();
    too_many_files();
    installs_what_is_missing();
    only_some_are_on();
    a_long_pitch();
    none_at_all();
    why_they_stay();
    nothing_to_turn_off();
    rows_built_anew_under_the_box();
    ImGui::DestroyContext();
    if (!failures) printf("ok %d\n", checks);
    else printf("%d of %d checks failed\n", failures, checks);
    return failures;
}
