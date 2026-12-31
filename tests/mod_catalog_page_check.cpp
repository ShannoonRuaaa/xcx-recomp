// A mod's page (runtime/ui/catalog_page.cpp) and the footer (catalog_kit.cpp) drawn headless by ImGui on made-up rows, for
// tests/mod_catalog_page_test.py: the pictures, the switch, Install, Update and Remove, Compatibility, the notes for a mod's author,
// the tutorial, the Settings tab, and hints that need more room than there is. What is on screen is read from the texts ImGui draws (the test builds imgui_draw.cpp with a call of
// ui_spy in ImDrawList::AddText). Prints "ok <n>" or a "FAIL <check>" per failure.
#include "../runtime/ui/catalog_page.cpp"
#include "../runtime/ui/catalog_readme.cpp"
#include "../runtime/ui/catalog_settings.cpp"
#include "../runtime/ui/catalog_parts.cpp"
extern "C" {
#include "mod_catalog_attention.h"
}
extern "C" {
#include "input_glyphs.h"
#include "tutorials.h"
}
#include "ui/game_font.h"

#include <stdarg.h>
#include <map>
#include <string>

// ---- what ImGui drew in the last frame
struct Drawn { std::string text; float x, y; bool in_clip; };
static std::vector<Drawn> drawn;
extern "C" void ui_spy(const char *b, const char *e, float x, float y, int in_clip) {
    drawn.push_back({e ? std::string(b, e) : std::string(b), x, y, in_clip != 0});
}
static const Drawn *find_text(const char *t) {
    for (const Drawn &d : drawn)
        if (d.text.find(t) != std::string::npos) return &d;
    return NULL;
}
static float y_of(const char *t) {
    const Drawn *d = find_text(t);
    return d ? d->y : -1;
}
static bool seen(const char *t) { return find_text(t) != NULL; }
// Drawn where it can be seen, not scrolled or cut away.
static bool in_view(const char *t) {
    for (const Drawn &d : drawn)
        if (d.in_clip && d.text.find(t) != std::string::npos) return true;
    return false;
}
// The same in everything drawn, a text that was wrapped put together again.
static bool says(const char *t) {
    std::string all;
    for (const Drawn &d : drawn) all += (all.empty() || all.back() == ' ' ? "" : " ") + d.text;
    return all.find(t) != std::string::npos;
}
static int times(const char *t) {
    int n = 0;
    for (const Drawn &d : drawn) n += d.text.find(t) != std::string::npos;
    return n;
}

// ---- the rows and the rest of the game, made up
static CatRow rows[6];
static int row_count, note_reads;
static uint64_t gen = 1;
static ModNotes notes;
static std::string lang = "en";
static std::map<std::string, int64_t> pictures;   // the mod's folder: a picture's path and its size
static std::string readme, changelog, changelog_zh;
static int opened;           // how often a document was opened
static int64_t file_time;    // their date
extern "C" {
uint64_t cat_generation(void) { return gen; }
int cat_count(void) { return row_count; }
const CatRow *cat_row(int i) { return i >= 0 && i < row_count ? &rows[i] : NULL; }
int cat_find(const char *id) {
    for (int i = 0; i < row_count; i++)
        if (!strcmp(rows[i].id, id)) return i;
    return -1;
}
static int marks;
void cat_row_seen(int row) { marks++, rows[row].flags &= ~(unsigned)(CAT_F_NEW | CAT_F_UPDATED), gen++; }
int cat_notes_read_disk(const char *, ModNotes *out) { return note_reads++, *out = notes, notes.count; }
void cat_note_text(const ModNote *n, char *out, size_t cap) { snprintf(out, cap, "Note %s.", n->a); }
void cat_note_place(const ModNote *n, char *out, size_t cap) { snprintf(out, cap, "mod.json, line %d", n->line); }
int cat_picture_path(int, const char *rel, char *out, size_t cap) { return pictures.count(rel) ? snprintf(out, cap, "%s", rel), 1 : 0; }
static int one_language, asked_folders;
void mod_language_add_mod(ModLanguages *l, const char *) { asked_folders++, l->langs = one_language; }
int mod_language_line(const ModLanguages *l, char *out, size_t cap) { return l->langs ? snprintf(out, cap, "only Japanese") : (*out = 0); }
static ModOldver tables;   // what a mod's tables lack
static int tables_asked, tables_known;
void mod_oldver_show(const char (*)[132], int) { tables_asked++; }
int mod_oldver_shown(ModOldver *out) { return tables_known ? *out = tables, 1 : 0; }
int mod_oldver_line(const ModOldver *o, int i, char *out, size_t cap) {
    return i < o->tables ? snprintf(out, cap, "older version line %d", i) : (*out = 0);
}
static std::string status;   // the mod's line about the loaded save
int mod_status_line(const char *, char *out, size_t cap) { return snprintf(out, cap, "%s", status.c_str()); }
int cat_set_on(int, int) { return 0; }
static int asked_again;
int cat_again(int) { return asked_again++, 0; }
int cat_set_on_part(int, int) { return 0; }
static CatSetting parts[8];   // the parts of rows[0] that are here
static int part_count;
int cat_setting_count(void) { return part_count; }
const CatSetting *cat_setting(int i) { return i >= 0 && i < part_count ? &parts[i] : NULL; }
static int has_data_page;    // the mod has a settings page (mod_data_page; -1: a refused one), and what is on it
static ModView data_page;
static std::string setting_set;   // "<field> <value>"
int mod_data_page(const char *, ModView *out) { return has_data_page ? *out = data_page, has_data_page : 0; }
static int set_done;             // the change is finished: saved at once
int mod_data_page_set(const char *, const char *field, int value, int done) { return set_done = done, setting_set = std::string(field) + " " + std::to_string(value), 1; }
static std::map<std::string, std::string> ui_texts;   // "<lang>/<key>" of mod.json's texts
int mod_ui_text(const char *, const char *l, const char *key, char *out, size_t cap) {
    const auto i = ui_texts.find(std::string(l) + "/" + key);
    return i == ui_texts.end() ? 0 : (snprintf(out, cap, "%s", i->second.c_str()), 1);
}
static int saves, part_saves;   // how many saves need rows[0], and its part "probe"
int cat_saves_of(int) { return saves; }
int cat_saves_of_mod(const char *id) { return !strcmp(id, "kit.probe") ? part_saves : 0; }
int cat_part_id(int row, const char *part, char *out, size_t cap) { return snprintf(out, cap, "%s.%s", rows[row].id, part), 1; }
void cat_saves_line(int n, int, char *out, size_t cap) { snprintf(out, cap, "[%d saves ask]", n); }
static const char *saves_say;   // what the mod says about saves
const char *cat_saves_sentence(const CatRow *) { return saves_say; }
static int kept_entries, forgotten;   // what the loaded save's state keeps for the mod
int mod_state_has(const char *) { return kept_entries; }
static std::string state_id, forgot_id;   // the id in the mod's mod.json ("" none), and whose data was dropped
static int save_needs_it;   // the save in play needs the mod
int mod_state_needed(const char *id) { return save_needs_it && (state_id.empty() || state_id == id); }
int mod_rules_forget(const char *owner) { const int n = kept_entries; return forgot_id = owner, forgotten++, kept_entries = 0, n; }
int mod_manifest_look(const char *, ModManifest *m) { return state_id.empty() ? 0 : (snprintf(m->id, sizeof m->id, "%s", state_id.c_str()), 1); }
void mod_manifest_free(ModManifest *) {}
static CatClash clash;   // the one the mod has ("" none)
static int accepted;
unsigned cat_attention_serial(void) { return 1; }
int cat_attention_clashes(const char *, CatClash *out, int) { return clash.setting[0] ? *out = clash, 1 : 0; }
int cat_attention_ack(const CatClash *, int on) { return accepted = clash.acked = on, 1; }
void cat_attention_capital(const char *in, char *out, size_t cap) { snprintf(out, cap, "%s", in); }
static ModSnapshot lua_now;   // what the Lua runtime shows
static int lua_actions, lua_intents;
void mod_ui_interaction(int) {}
void mod_ui_snapshot_since(ModSnapshot *out) { *out = lua_now; }
int rt_mods_ui_submit(const ModAction *) { return ++lua_actions; }
int rt_mods_ui_intent(const ModIntent *) { return ++lua_intents; }
static std::string card;   // the mod's mod.json, for its credits
static int card_reads, sheets_asked;
static int64_t card_time;
static std::string *document(const char *name) {
    std::string *d = !strcmp(name, "README.md") ? &readme : !strcmp(name, "CHANGELOG.md") ? &changelog : !strcmp(name, "CHANGELOG.zh-Hans.md") ? &changelog_zh : NULL;
    return d && d->size() ? d : NULL;
}
int plat_file_stat(const char *p, int64_t *size, int64_t *mtime_ns) {
    const std::string *d = document(p);
    return *size = (int64_t)(d ? *d : card).size(), *mtime_ns = d ? file_time : card_time, 1;
}
int cat_source_file(int, const char *name, char *out, size_t cap) { return (!strcmp(name, "mod.json") && card.size()) || document(name) || pictures.count(name) ? snprintf(out, cap, "%s", name), 1 : 0; }
int plat_exe_path(char *, size_t) { return 0; }
void plat_file_close(PlatFile *) {}
int plat_file_id(PlatFile *f, PlatFileId *id) { return id->size = ((std::string *)f)->size(), 1; }
PlatFile *plat_file_open(const char *p) { return opened++, (PlatFile *)document(p); }
int64_t plat_file_pread(PlatFile *f, void *buf, uint32_t n, uint64_t off) { return (int64_t)((std::string *)f)->copy((char *)buf, n, off); }
int plat_file_write_atomic(const char *, const void *, size_t) { return 1; }
const char *cfg_value(const char *) { return lang.c_str(); }
unsigned cfg_version(void) {   // a new one with each language, so the menu reads it again
    static std::string was;
    static unsigned v = 1;
    return was != lang ? was = lang, ++v : v;
}
int cat_card_path_ok(const char *) { return 1; }
const char *ov_language(void) { return "en-US"; }
const char *plat_ui_language(void) { return "en"; }
int plat_font_path(const char *, char *out, size_t cap, int, int *face) { *face = 0; return snprintf(out, cap, "font.ttf"), 1; }   // Chinese is only picked with a font
uint8_t *plat_file_read(const char *path, uint64_t *n) {
    if (!strcmp(path, "font.ttf")) {
        uint8_t *data = (uint8_t *)calloc(1, *n = 128);
        data[1] = 1;
        return data;
    }
    char *t = (char *)malloc(card.size() + 1);
    card_reads++, memcpy(t, card.c_str(), card.size() + 1), *n = card.size();
    return (uint8_t *)t;
}
int64_t plat_file_size(const char *p) { return !strcmp(p, "font.ttf") ? 1000 : pictures.count(p) ? pictures[p] : -1; }
void rt_log(const char *, ...) {}
static std::vector<std::string> tut_text, tut_picture;   // the pages of the mod's tutorial (tutorial_view)
static std::string tut_title;
static int tut_reads;
int tutorial_view(const char *, TutorialView *v) {
    memset(v, 0, sizeof *v), tut_reads++;
    for (size_t i = 0; i < tut_text.size(); i++) snprintf(v->picture[i], sizeof v->picture[i], "%s", tut_picture[i].c_str());
    return v->npages = (int)tut_text.size();
}
const char *tutorial_view_text(const TutorialView *, int page) { return page < 0 ? tut_title.empty() ? NULL : tut_title.c_str() : tut_text[page].c_str(); }
static int glyph_source;   // whose icons were asked for
void input_glyph_snapshot(int *source, int *family, int *layout, InputMap *map) { *source = GLYPH_SOURCE_NONE, *family = *layout = 0, memset(map, 0, sizeof *map); }
int glyph_style_setting(void) { return GLYPH_AUTO; }
int glyph_appearance_setting(void) { return 0; }
void glyph_decide_symbol_set(int, int source, int, int, const InputMap *, int, int16_t art[GLYPH_SYMBOLS]) {
    glyph_source = source;
    for (int i = 0; i < GLYPH_SYMBOLS; i++) art[i] = -1;
}
}
static std::map<std::string, int> asked;   // the pictures the page asked the loader for
CatCover catalog_picture(const char *p, int) { return asked[p]++, CatCover{}; }
static std::map<std::string, int> ahead;
void catalog_picture_ahead(const char *p, int) { ahead[p]++; }
static std::string bad_picture;   // the loader could not read it
const char *catalog_picture_note(const char *p) { return !bad_picture.empty() && bad_picture == p ? "not a PNG or JPEG" : ""; }
bool spoils_panel_icons(void) { return sheets_asked++, true; }
int game_icons_count(int) { return 0; }   // no picture of a button: its name on a cap, which the check reads
int game_icon_draw(ImDrawList *, int, int, ImVec2, ImVec2, ImU32) { return 0; }
int game_glyph_draw(ImDrawList *, int, ImVec2, ImVec2, ImU32) { return 0; }
// ---- the library
static CatJob job;                      // what the library does with rows[0], or how the last one ended
static std::string job_says, busy_with, update_says, waits_says, offline, removed, updated, leaves, url, clip;
static bool busy;
static int library = CAT_LIBRARY_OK, urls, clip_works = 1, restarts_asked, coming;
extern "C" {
int cat_row_job(int row, CatJob *j) {
    memset(j, 0, sizeof *j), j->progress = -1;
    if (!row) *j = job;
    else if (coming == row) j->state = CAT_JOB_INSTALLING;
    return j->state;
}
int cat_job_line(const CatJob *j, char *out, size_t cap) { return snprintf(out, cap, "%s", job_says.c_str()), j->state == CAT_JOB_FAILED; }
void cat_job_remove(const CatRow *r) { removed = r->id; }
int cat_job_remove_part(int, const char *part) { return removed = std::string("part ") + part, 1; }
static int backs, stays;
int cat_back_label(const CatRow *r, char *out, size_t cap) {
    *out = 0;
    if (r->waits & CAT_WAITS_QUEUED) return snprintf(out, cap, menu_text(UI_CAT_QUEUE_STAY), r->version), 1;
    return r->kept ? snprintf(out, cap, "%s", menu_text(UI_CAT_QUEUE_BACK_PLAIN)), 1 : 0;
}
void modlib_back(const char *) { backs++; }
void modlib_unwait(const char *) { stays++; }
static std::string queued;   // the mod that waits in the queue
int cat_queue_waits(const char *id) { return queued == id; }
int cat_library_state(void) { return library; }
int cat_library_busy(char *name, size_t cap) { return name ? snprintf(name, cap, "%s", busy_with.c_str()) : 0, busy; }
void cat_library_offline_text(char *out, size_t cap) { snprintf(out, cap, "%s", offline.c_str()); }
void cat_missing_need(const CatDep *, char *, size_t, char *out, size_t cap) { snprintf(out, cap, "open its page to install it."); }
int cat_update_line(const CatRow *, char *out, size_t cap) { return snprintf(out, cap, "%s", update_says.c_str()); }
int cat_waits_line(const CatRow *, char *out, size_t cap) { return snprintf(out, cap, "%s", waits_says.c_str()); }
int cat_restart_state(void) { return CAT_RESTART_IDLE; }
static bool no_restart;   // the row waits, but for no start of the game: no Restart now in the bar
int cat_row_waits_for_start(const CatRow *r) { return r->waits && !no_restart; }
void cat_row_site(const CatRow *r, char *out, size_t cap) {   // the host, as the real one says it for a site of no name
    const char *h = strstr(r->homepage, "://");
    snprintf(out, cap, "%.*s", h ? (int)strcspn(h + 3, "/") : 0, h ? h + 3 : "");
}
void cat_part_site(const CatRow *, const char *, char *out, size_t) { *out = 0; }   // tests/mod_catalog_job_check.c
static CatOwn own;   // the files from the mod's own page; n 0: none
const CatOwn *cat_own(int) { return own.n ? &own : NULL; }
static ModLibStatus lib;
void modlib_status(ModLibStatus *s) { *s = lib; }
int plat_open_url(const char *u) { return urls++, url = u, 1; }
int plat_clipboard_set(const char *t) { return clip_works ? clip = t, 1 : 0; }
}
void catalog_window_leaves(const char *id, const char *) { leaves = id; }
void catalog_restart_request(void) { restarts_asked++; }

static int more_bys;
void catalog_window_more_by(const char *) { more_bys++; }

// The F1 menu's rows, as lines the cursor can stand on.
static std::string focus_on;   // "" none, "*" the next row, else that row
static int focus_first;
static std::string row_grey, press_row;   // press_row: the row (its id) that takes the next press
static std::map<std::string, std::string> row_desc, row_why;   // of the rows drawn
void opt_begin(const char *, float) { ImGui::TextUnformatted("THE ROWS"); }
void opt_end(void) {}
void opt_reserve_bottom(float) {}
void opt_focus_first(void) { focus_first++, focus_on = "*"; }
void opt_focus_key(const char *key) { focus_on = key; }
void opt_disable_next_raw(const char *why) { row_grey = why; }
void opt_disable_next_quiet(const char *why) { row_grey = why; }
void opt_group_raw(const char *t) { ImGui::TextUnformatted(t); }
void opt_mark_next(const char *t) { ImGui::TextUnformatted(t); }
void opt_text_raw(const char *t) { ImGui::TextWrapped("%s", t); }
static bool row_drawn(const char *id, const char *label, const char *desc) {
    ImGui::PushID(id);
    ImGui::Selectable(label);
    if (focus_on == "*" || focus_on == id) ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow()), ImGui::SetNavCursorVisible(true), focus_on.clear();
    ImGui::PopID();
    row_desc[id] = desc, row_why[id] = row_grey, row_grey.clear();
    return press_row == id && row_why[id].empty() ? press_row.clear(), true : false;
}
int opt_number_text(const char *id, const char *label, const char *desc, int, int, int cur) { return row_drawn(id, label, desc) ? cur + 1 : cur; }
bool opt_row_text(const char *id, const char *label, const char *desc, bool) { return row_drawn(id, label, desc); }
bool opt_button_text(const char *id, const char *label, const char *desc, const char *) { return row_drawn(id, label, desc); }
static std::string part_set;   // "<key> <on>"
void catalog_window_set_part(int, const char *key, int on) { part_set = std::string(key) + (on ? " 1" : " 0"); }
int opt_choice_text(const char *id, const char *label, const char *desc, const char *const *names, int n, int cur) {
    ImGui::TextUnformatted(names[cur]);
    return row_drawn(id, label, desc) ? (cur + 1) % n : -1;
}

#include "menu_pad_last_stub.h"

static float left_stick_y;   // up +y
static int left_stick_dir;   // it holds a D-pad direction
extern "C" int menu_left_stick(float *x, float *y) { return *x = 0, *y = left_stick_y, left_stick_dir; }

// The queue's box and its answers are tests/mod_catalog_grid_check.cpp's.
static int gets_asked;
bool catalog_queue_ask(int) { return gets_asked++, true; }
static int files_asked;
const CatOwn *catalog_queue_own(int) { return own.n ? &own : NULL; }
void catalog_queue_files(int) { files_asked++; }
void catalog_queue_update(int row) { updated = rows[row].id; }

// ---- driving it
static int checks, failures;
static void check(bool yes, const char *name) {
    checks++;
    if (!yes) failures++, printf("FAIL %s\n", name);
}
static float width = 1280, height = 2000;   // tall: every row of the right pane is in view
static int toggles;
static void toggle(int) { toggles++; }
static kit::CardCover cover_of(const CatRow *) { return {}; }
static int presses;
static bool bar_shown;   // a button of the window, over the page
static bool box_asked;   // a box the window draws over the page (its confirm)
static int box_yes;
static void a_box() {
    if (box_asked) ImGui::OpenPopup("##box"), box_asked = false;
    if (!kit::box_begin("##box", 760, 0.8f)) return;
    const bool yes = kit::choice("Box yes", 0.8f, true, 300), no = kit::choice("Box no", 0.8f, false, 300);
    box_yes += yes;
    if (yes || no) ImGui::CloseCurrentPopup();
    kit::box_end();
}
static void frame() {
    drawn.clear();
    ImGui::NewFrame();
    menu_pad_frame();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(width, height));
    ImGui::Begin("##w", NULL, ImGuiWindowFlags_NoDecoration);
    if (bar_shown && ImGui::Button("Over the page")) presses++;
    catalog_page_draw(0.8f, true, height - 100, toggle, cover_of);
    a_box();
    kit::Hint h[12];
    kit::footer(h, catalog_page_hints(h, 12), 0.8f, true);
    ImGui::End();
    ImGui::Render();
}
static void frames(int n) { while (n--) frame(); }
static void press(ImGuiKey k) {
    ImGui::GetIO().AddKeyEvent(k, true);
    frames(2);
    ImGui::GetIO().AddKeyEvent(k, false);
    frames(3);
}
static void hold(ImGuiKey k, int n) {   // n frames of 1/60 s
    ImGui::GetIO().AddKeyEvent(k, true);
    frames(n);
    ImGui::GetIO().AddKeyEvent(k, false);
    frames(3);
}
static const ImGuiKey A = ImGuiKey_GamepadFaceDown, RIGHT = ImGuiKey_GamepadDpadRight, LEFT = ImGuiKey_GamepadDpadLeft,
                      UP = ImGuiKey_GamepadDpadUp, DOWN = ImGuiKey_GamepadDpadDown, Y = ImGuiKey_GamepadFaceLeft;
static CatRow *start(const char *id, unsigned flags) {
    row_count = 1, gen++, note_reads = 0;
    CatRow *r = &rows[0];
    memset(r, 0, sizeof *r);
    snprintf(r->id, sizeof r->id, "%s", id), snprintf(r->name, sizeof r->name, "The Mod");
    r->flags = flags, r->source = CAT_SRC_IMPORTED, r->on = 1, r->hue = -1;
    memset(&notes, 0, sizeof notes);
    pictures.clear(), asked.clear(), card.clear(), status.clear(), readme.clear(), changelog.clear(), changelog_zh.clear();
    has_data_page = kept_entries = 0, ui_texts.clear(), row_desc.clear(), row_why.clear(), press_row.clear();
    memset(&data_page, 0, sizeof data_page), memset(&lua_now, 0, sizeof lua_now);
    return r;
}
static void click(float x, float y) {
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(x, y), frames(2);
    io.AddMouseButtonEvent(0, true), frames(2);
    io.AddMouseButtonEvent(0, false), frames(3);
}
static void note_add(int severity, const char *text) {
    ModNote *n = &notes.note[notes.count++];
    n->severity = (uint8_t)severity, n->times = 1, n->line = notes.count;
    snprintf(n->a, sizeof n->a, "%s", text);
}
static void open() { catalog_page_open(0); frames(4); }

// NEW and UPDATED: gone from the rows as the page shows, and on the page until it is left.
static void a_tag_lasts_the_visit() {
    CatRow *r = start("kit", CAT_F_DATA | CAT_F_NEW);
    catalog_page_open(0);
    check(r->flags & CAT_F_NEW, "not before it is drawn: the window keeps its list first");
    frames(4), gen++, frames(4);
    check(!(r->flags & CAT_F_NEW) && seen("NEW"), "NEW stays on the page while it is open");
    open();
    check(!seen("NEW"), "and is gone the next time");
    r = start("kit", CAT_F_DATA | CAT_F_UPDATED);
    open();
    check(!(r->flags & CAT_F_UPDATED) && seen("UPDATED"), "UPDATED too");
    catalog_page_close(), open();
    check(!seen("UPDATED"), "gone the next time");
    r->flags |= CAT_F_UPDATED, gen++, frames(4);
    check(!(r->flags & CAT_F_UPDATED) && !seen("UPDATED"), "an update that lands under the open page is seen at once");
    const int before = marks;
    frames(20);
    check(marks == before, "nothing is asked while the rows stay the same");
}

static ImGuiWindow *window_of(const char *name) {   // a child of the page
    for (ImGuiWindow *w : GImGui->Windows)
        if (w->WasActive && strstr(w->Name, name)) return w;
    return NULL;
}
static float body_y() { return window_of("##tab_body")->Scroll.y; }

static void stick(ImGuiKey k, float v, int n) {
    ImGui::GetIO().AddKeyAnalogEvent(k, v > 0.1f, v);
    frames(n);
    ImGui::GetIO().AddKeyAnalogEvent(k, false, 0);
    frames(3);
}

// A picture past a limit is never loaded, and a mod put in by hand says why, with the size and the limit.
static void pictures_past_a_limit() {
    const int64_t KB = 1024;
    CatRow *r = start("over", CAT_F_DATA);
    snprintf(r->cover, sizeof r->cover, "cover.jpg"), r->shot_count = 2;
    snprintf(r->shots[0], sizeof r->shots[0], "one.jpg"), snprintf(r->shots[1], sizeof r->shots[1], "two.jpg");
    readme = "# Over\n\n![a](big.jpg)\n\n![b](fits.jpg)\n\n![c](one.jpg)\n", changelog = "# 1.0\n\n![d](log.jpg)\n";
    pictures = {{"cover.jpg", 300 * KB + 1}, {"one.jpg", 500 * KB}, {"two.jpg", 612 * KB}, {"big.jpg", 1229 * KB}, {"fits.jpg", 500 * KB},
                {"log.jpg", 501 * KB}};
    open();
    check(says("For the mod's author: cover.jpg: cover is 301 KB, over the 300 KB limit: skipped"), "the cover's line");
    check(says("For the mod's author: two.jpg: picture is 612 KB, over the 500 KB limit: skipped"), "a gallery picture's line");
    check(says("For the mod's author: big.jpg: picture is 1.3 MB, over the 500 KB limit: skipped"), "a README picture's line");
    check(says("For the mod's author: log.jpg: picture is 501 KB, over the 500 KB limit: skipped"), "a changelog picture's line");
    check(times("For the mod's author") == 4, "and none for the ones that fit");
    check(!asked.count("cover.jpg") && !asked.count("two.jpg") && !asked.count("big.jpg"), "none of them is asked for");
    check(asked.count("one.jpg") && asked.count("fits.jpg"), "the ones at the limit are");
    r->source = CAT_SRC_LIBRARY, gen++;
    frames(3);
    check(!seen("For the mod's author"), "a library mod's page says nothing of it");

    r = start("total", CAT_F_DATA);
    snprintf(r->cover, sizeof r->cover, "c.jpg"), r->shot_count = 8;
    pictures["c.jpg"] = 96 * KB;
    for (int i = 0; i < 8; i++) {
        snprintf(r->shots[i], sizeof r->shots[i], "g%d.jpg", i);
        pictures[r->shots[i]] = 500 * KB;   // 4096 KB with the cover
    }
    open();
    check(!seen("For the mod's author") && asked.count("g7.jpg"), "4 MB together are fine");
    pictures["c.jpg"] = 96 * KB + 1, asked.clear();
    open();
    check(says("g7.jpg: past the mod's 4 MB of pictures: skipped") && !asked.count("g7.jpg"), "a byte more: the last one is left out");

    r = start("total-readme", CAT_F_DATA);
    r->shot_count = 8;
    for (int i = 0; i < 8; i++) {
        snprintf(r->shots[i], sizeof r->shots[i], "g%d.jpg", i);
        pictures[r->shots[i]] = i == 7 ? 96 * KB : 500 * KB;   // 3596 KB
    }
    readme = "# Total\n\n![a](g0.jpg)\n\n![b](last.jpg)\n\n![b](last.jpg)\n\n![c](past.jpg)\n\n![d](g1.jpg)\n";
    pictures["last.jpg"] = 500 * KB, pictures["past.jpg"] = 1;   // 4 MB, then a byte more
    open();
    check(times("For the mod's author") == 1 && says("past.jpg: past the mod's 4 MB of pictures: skipped"), "each file counts once, up to 4 MB");
    check(asked.count("last.jpg") && asked.count("g1.jpg") && !asked.count("past.jpg"), "only the one past it is left out");
    start("quiet", CAT_F_DATA);
}

static void author_notes() {
    start("quiet", CAT_F_DATA);
    open();
    check(!seen("For the mod's author"), "no notes: nothing at all");
    check(note_reads == 1, "read once");
    frames(20);
    check(note_reads == 1, "and not again while the page is open");
    card = "{}";   // from here on its folder has a mod.json
    gen++, frames(2);
    check(note_reads == 2 && card_reads, "again when its mod.json changed");
    const int reads = card_reads;
    for (int i = 0; i < 5; i++) gen++, frames(2);
    check(note_reads == 2 && card_reads == reads, "rows built anew with nothing changed: no file is read again");
    card_time++, gen++, frames(2);
    check(note_reads == 3 && card_reads == reads + 1, "saved again, the same length: read");
    rows[0].on = 0, gen++, frames(2);
    check(note_reads == 4, "its row changed: read");
    open();
    check(note_reads == 5, "opened again: read");

    start("few", CAT_F_DATA);
    note_add(MOD_NOTE_INFO, "info1"), note_add(MOD_NOTE_WARN, "warn1"), note_add(MOD_NOTE_ERROR, "err1"), note_add(MOD_NOTE_WARN, "warn2"),
        note_add(MOD_NOTE_ERROR, "err2");
    open();
    check(times("For the mod's author") == 1, "one heading");
    check(seen("mod.json, line 3") && seen("Note err1."), "the place and the sentence");
    const char *want[] = {"err1", "err2", "warn1", "warn2", "info1"};
    bool order = true;
    for (int i = 0; i < 5; i++) order &= seen(want[i]);
    for (int i = 1; order && i < 5; i++) order &= y_of(want[i - 1]) < y_of(want[i]);
    check(order, "errors first, then warnings, then the rest, in the file's order");
    check(y_of("mod.json, line 3") < y_of("Note err1."), "the place is over its sentence");
    check(!seen("more"), "five fit: no row to open");
    g_tab = TAB_CREDITS;
    frames(3);
    check(!seen("For the mod's author"), "on the Overview only");

    start("many", CAT_F_DATA);
    for (int i = 0; i < 9; i++) {
        char t[16];
        snprintf(t, sizeof t, "n%d", i);
        note_add(i == 8 ? MOD_NOTE_ERROR : MOD_NOTE_WARN, t);
    }
    notes.more = 3;
    open();
    check(times("Note ") == 5 && seen("Note n8."), "five of nine, the error among them");
    check(seen("Show 4 more") && !seen("and 3 more"), "a row for the others");
    press(RIGHT), press(DOWN);
    press(A);
    check(times("Note ") == 9 && seen("and 3 more"), "a pad opens it; what found no room is counted at the end");
    press(A);
    check(times("Note ") == 5 && seen("Show 4 more"), "and closes it");
    press(A);
    start("other", CAT_F_DATA);
    for (int i = 0; i < 7; i++) note_add(MOD_NOTE_WARN, "x");
    open();
    check(times("Note ") == 5, "another mod starts closed");

    // for whom: a mod put in by hand only
    const unsigned not_for[] = {CAT_F_DATA | CAT_F_BUILTIN, CAT_F_AVAILABLE};
    for (unsigned f : not_for) {
        start("not-by-hand", f);
        note_add(MOD_NOTE_ERROR, "err");
        open();
        check(!seen("Note err") && !note_reads, "no notes on ours or one that isn't installed");
    }
    for (int source : {CAT_SRC_LIBRARY, CAT_SRC_NEXUS, CAT_SRC_GAMEBANANA}) {
        start("from-library", CAT_F_DATA)->source = source;
        note_add(MOD_NOTE_ERROR, "err");
        open();
        check(!seen("Note err") && !note_reads, "none on what the library installed or a mod from a site");
    }
}

// What a mod doesn't have isn't there: no key for a tutorial, no tile that only says it is included.
static void nothing_is_said_of_what_is_missing() {
    CatRow *r = start("bare", CAT_F_DATA | CAT_F_BUILTIN);
    snprintf(r->author, sizeof r->author, "Someone"), snprintf(r->points[0], sizeof r->points[0], "One point"), r->point_count = 1;
    for (int hue : {-1, 40}) {
        r->hue = hue;
        open();
        check(seen("One point") && !seen("Adds to the game") && !seen("ADDS TO"), "only included: no tiles");
    }
    check(!seen("Show me how"), "no tutorial: no key for one");
    r->flags = CAT_F_DATA | CAT_F_NO_FILES | CAT_F_LUA, r->hue = -1, gen++;
    frames(3);
    check(seen("Adds to the game") && seen("Runs a script while you play.") && !seen("Changes the game's data files."), "code is told, once");
    r->flags = CAT_F_DATA | CAT_F_BUILTIN | CAT_F_TUTORIAL, r->hue = -1, gen++;
    frames(3);
    check(seen("Adds to the game") && seen("Included with XCX Recomp") && seen("Show me how"), "with something else to say it is one of the tiles");
    r->flags &= ~(unsigned)CAT_F_TUTORIAL, gen++;
    g_tab = TAB_CREDITS;
    frames(3);
    check(seen("Made by") && seen("Someone"), "the author");
    r->author[0] = 0, gen++;
    frames(3);
    check(!seen("Made by") && seen("doesn't say who made it"), "nobody named: one line says so");
    snprintf(r->author, sizeof r->author, "Someone"), gen++;
    g_tab = TAB_OVERVIEW;
    frames(3);
    press(ImGuiKey_GamepadR2);
    check(g_tab == TAB_SETTINGS && seen("no settings") && !seen("Show me how") && !seen("Change"), "RT: the next tab; no settings and no tutorial: one line, and no button to press");
    bar_shown = true;
    for (ImGuiKey k : {DOWN, A, UP, LEFT, RIGHT, DOWN, DOWN}) press(k);
    check(g_tab == TAB_SETTINGS && !g_right, "the pad stays on the tab with nothing to reach");
    bar_shown = false, presses = 0;
    press(ImGuiKey_GamepadL2), press(ImGuiKey_GamepadL2);
    check(g_tab == TAB_CREDITS, "LT: the one before, round the end");
    press(ImGuiKey_Z);
    check(g_tab == TAB_CHANGELOG, "Z: the tab before");
    press(ImGuiKey_C);
    check(g_tab == TAB_CREDITS, "C: the next");
    const int before = more_bys;
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    for (ImGuiKey k : {ImGuiKey_Z, ImGuiKey_C, ImGuiKey_M, ImGuiKey_C}) press(k);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    check(g_tab == TAB_CREDITS && more_bys == before, "with Ctrl they are none of the page's keys");
}

// Credits: the author, the card's groups in the menu's words or its own, and the links.
static void credits_and_links() {
    CatRow *r = start("credits", CAT_F_DATA);
    snprintf(r->author, sizeof r->author, "Someone"), snprintf(r->link_source, sizeof r->link_source, "https://example.org/source");
    card = "{\"credits\": [{\"group\": \"testers\", \"names\": [\"Ann\", \"Bo\"], \"line\": \"Played it twice\"}, {\"group\": \"Sheet music\", \"names\": [\"Cy\"]}]}";
    open();
    g_tab = TAB_CREDITS, frames(3);
    check(seen("Someone") && seen("Testers") && seen("Ann") && seen("Bo") && seen("Played it twice"), "a group the menu knows");
    check(seen("Sheet music") && seen("Cy"), "one of the mod's own");
    check(says("https://example.org/source"), "a link is there to read");
    std::string many, one(64, 'n');   // as many names as a group takes, each as long as one may be
    for (int i = 0; i < CAT_CREDIT_NAMES; i++) one[0] = (char)('a' + i), many += (i ? ", \"" : "\"") + one + "\"";
    card = "{\"credits\": [{\"group\": \"testers\", \"names\": [" + many + "]}]}", gen++, frames(3);
    one.resize(20);   // a name longer than the line is broken on the way
    check(says(one.c_str()), "the last of the names is there too");
    card = "not json", gen++, frames(3);
    check(seen("Someone") && !seen("Testers"), "a mod.json that can't be read: the author alone");
}

// Included, where it is from, Save safe: the chips. Not on the card (tests/mod_catalog_grid_check.cpp).
static void chips_say_where_it_is_from() {
    CatRow *r = start("chips", CAT_F_DATA | CAT_F_BUILTIN);
    r->source = CAT_SRC_BUILTIN;
    open();
    check(seen("Included") && !seen("Save safe"), "one of ours");
    r->saves_safe = 1, gen++, frames(3);
    check(seen("Save safe"), "saves work without it, as its mod.json says");
    r->flags = CAT_F_DATA, r->source = CAT_SRC_NEXUS, gen++, frames(3);
    check(!seen("Included") && seen("From Nexus Mods"), "one from a site");
}

// The bar's line under On / Off: what the switch means here.
static void the_switch_has_its_line() {
    CatRow *r = start("switch", CAT_F_DATA | CAT_F_BUILTIN);
    toggles = 0;
    open();
    check(seen("can't be removed"), "on, one of ours: it can't be removed");
    r->on = 0, gen++;
    frames(3);
    check(seen("turns it on"), "off: what turns it on");
    press(ImGuiKey_GamepadFaceUp), press(ImGuiKey_Space);
    check(toggles == 2, "X and Space do");
    r->health = CAT_HEALTH_BLOCKED, snprintf(r->health_why, sizeof r->health_why, "Needs core: not installed"), gen++;
    frames(3);
    check(seen("Needs core: not installed") && seen("see Compatibility") && !seen("turns it on"), "one that can't turn on: why");
    r->flags = CAT_F_AVAILABLE, r->health = CAT_HEALTH_OK, r->health_why[0] = 0, gen++;
    frames(3);
    press(ImGuiKey_GamepadFaceUp);
    check(seen("Not installed") && toggles == 3, "one that isn't here has no switch: X asks to install it");
}

// Files the game makes for a mod: the bar says how far they are, and has Try again when they could not be made.
static void what_the_game_makes() {
    CatRow *r = start("made", CAT_F_DATA | CAT_F_BUILTIN);
    r->making = 2, snprintf(r->fyi, sizeof r->fyi, "3 of 7 done");
    open();
    check(times("3 of 7 done") == 2 && !seen("Try again"), "being made: how far, in the bar and under Compatibility");
    check(seen(menu_text(UI_CAT_P_MAKING)) && !seen(menu_text(UI_CAT_P_MAKING_LINE)), "the bar is that of a mod being made ready, without the line about seconds");
    check(seen(menu_text(UI_CAT_PAGE_APPLIES_RESTART)) && !seen(menu_text(UI_CAT_PAGE_APPLIES_LIVE)), "used from the next start, though its switch works at once later");
    r->making = 0, r->fyi[0] = 0, r->again = 1, r->health = CAT_HEALTH_BLOCKED, snprintf(r->health_why, sizeof r->health_why, "The disk is full"), gen++;
    frames(3);
    check(seen("The disk is full") && seen("Try again"), "it could not be made: why, and the button");
    asked_again = 0;
    press(ImGuiKey_GamepadFaceDown);
    check(asked_again == 1, "A asks for it once more");
    waits_says = "A setting waits", gen++, frames(3);
    check(seen("Try again") && seen("The disk is full") && !seen("A setting waits"), "a setting that waits for a restart leaves the button: a restart may not make the files");
    r->waits = CAT_WAITS_UPDATE | CAT_WAITS_QUEUED, waits_says = "Another version waits", gen++, frames(3);
    check(seen("Another version waits") && !seen("Try again"), "another version that waits for the restart does not: it may be the one that works");
    r->waits = 0, waits_says.clear();
    snprintf(lib.last_id, sizeof lib.last_id, "%s", r->id), lib.last_outcome = MODLIB_DONE_UPDATED, lib.last_kind = MODLIB_JOB_UPDATE, gen++, frames(3);
    check(seen("Try again") && times("The disk is full") == 2 && !seen("Updated"), "just updated: the reason stays");
    lib = {};
    snprintf(r->version, sizeof r->version, "2.1"), g_tab = TAB_CHANGELOG, gen++, frames(3);
    check(!seen("Active") && seen("Installed"), "its version is not in use");
    r->on = 0, r->again = 0, gen++, frames(3);
    check(!seen("Try again"), "not while the mod is off");
}

static void a_refusal_is_a_line() {
    start("refused", CAT_F_DATA);
    open();
    catalog_page_note("The Mod stayed as it was: why.");
    frames(2);
    check(times("stayed as it was: why.") == 1, "what the window has to say is drawn on the page");
    start("next", CAT_F_DATA);
    open();
    check(!seen("stayed as it was"), "not on the next mod's page");
}

// With one picture and no links the cursor had no way into the right pane, so what is below its edge was out of reach.
static void the_right_pane_is_in_reach() {
    start("tall", CAT_F_DATA);
    for (int i = 0; i < 5; i++) note_add(MOD_NOTE_WARN, "x");
    height = 420;
    open();
    check(g_right_scrolls, "more than fits");
    press(RIGHT);
    check(g_right, "RIGHT goes into the pane");
    height = 2000;
    open();
    press(RIGHT);
    check(g_right && g_right_item == 0, "nothing to scroll: the picture is there to open large");
}

// The mod's page has no word on who needs the mod: only the questions before it goes.
static void who_needs_it_is_no_line() {
    CatRow *r = start("core", CAT_F_DATA);
    rows[1] = *r;
    snprintf(rows[1].id, sizeof rows[1].id, "user"), snprintf(rows[1].name, sizeof rows[1].name, "The User");
    row_count = 2, rows[1].need_count = 1;
    snprintf(rows[1].needs[0].id, sizeof rows[1].needs[0].id, "core"), rows[1].needs[0].state = CAT_DEP_MET;
    open();
    check(!seen("The User"), "nothing on the needed mod's page");
    catalog_page_open(1), frames(4);
    check(seen("Needs core"), "the one that needs it says so");
}

// A needed mod's line leads to its page, by the pad and the mouse; one that isn't here says so and leads nowhere.
static void a_need_leads_to_its_page() {
    CatRow *r = start("user", CAT_F_DATA);
    r->need_count = 2;
    snprintf(r->needs[0].id, sizeof r->needs[0].id, "core"), snprintf(r->needs[0].name, sizeof r->needs[0].name, "Core"), r->needs[0].state = CAT_DEP_MET;
    snprintf(r->needs[1].id, sizeof r->needs[1].id, "gone"), r->needs[1].state = CAT_DEP_MISSING;
    rows[1] = *r, snprintf(rows[1].id, sizeof rows[1].id, "core"), rows[1].need_count = 0, row_count = 2;
    open();
    check(says("Needs gone") && says("open its page to install it"), "one that is missing: how to get it");
    press(RIGHT), press(DOWN), press(A);
    check(g_row == 1, "A on a line: that mod's page");
    open(), press(RIGHT), press(DOWN), frames(2);
    check(seen("Open"), "the footer says so");
    press(DOWN), frames(2);
    check(g_right_item == 2 && !seen("Open"), "nothing to open for one that isn't here");
    press(A);
    check(g_row == 0, "nor does A");
    open();
    const Drawn *d = find_text("Needs Core");
    click(d ? d->x + 5 : 0, d ? d->y + 5 : 0);
    check(d && g_row == 1, "a click too");
    ImGui::GetIO().AddMousePosEvent(-1000, -1000), frames(2);
    bar_shown = true, presses = 0, open(), press(UP), press(UP), press(UP), press(A);
    check(presses == 1, "and after a click in the pane the keys still reach what is over the page");
    bar_shown = false;
    open(), press(RIGHT), press(DOWN), press(DOWN), press(A);
    check(g_row == 0, "nothing to open for a mod the catalog doesn't have");
}

// The mod's own line about the loaded save, while it is on and unless the health says the same.
static void the_status_line() {
    CatRow *r = start("status", CAT_F_DATA);
    status = "Level 3";
    open();
    check(seen("Level 3"), "on");
    r->on = 0, gen++, frames(3);
    check(!seen("Level 3"), "not while it is off");
    r->on = 1, r->health = CAT_HEALTH_NOTE, snprintf(r->health_why, sizeof r->health_why, "Rules left out: why"), status = r->health_why, gen++, frames(3);
    check(times("Rules left out") == 1, "said once");
}

// The picture leaves the right pane at its edge bit by bit, and the stick takes it there in steps.
static void the_pane_scrolls_gradually() {
    start("tall", CAT_F_DATA);
    for (int i = 0; i < 9; i++) note_add(MOD_NOTE_WARN, "x");
    height = 420;
    open();
    ImGuiWindow *w = window_of("##right");
    check(w && g_right_scrolls && w->Scroll.y == 0, "at its top");
    const float hero = g_rows_prev.front().bot - g_rows_prev.front().top;
    const auto cut_at_pane = [&]() {   // the picture's own drawing is cut by nothing but the pane
        for (const ImDrawCmd &c : w->DrawList->CmdBuffer)
            if (c.ElemCount && c.ClipRect.y > w->InnerClipRect.Min.y + 1 && c.ClipRect.w - c.ClipRect.y > hero * 0.3f) return false;
        return true;
    };
    stick(ImGuiKey_GamepadRStickDown, 1, 1);
    const float first = w->Scroll.y;
    check(first > 0 && first < hero * 0.5f, "a push starts it moving");
    frames(60);
    const float one = w->Scroll.y;
    check(one > first && one < hero - 20 && cut_at_pane(), "one step leaves part of the big picture in view");
    stick(ImGuiKey_GamepadRStickUp, 1, 1), frames(60);
    check(w->Scroll.y == 0, "and one back is the top");
    stick(ImGuiKey_GamepadRStickDown, 1, 200), frames(30);
    check(w->Scroll.y >= w->ScrollMax.y - 1, "held: to the end");
    stick(ImGuiKey_GamepadRStickUp, 1, 200), frames(30);
    check(w->Scroll.y == 0, "and back");
    for (int i = 0; i < 12; i++) stick(ImGuiKey_GamepadRStickDown, 1, 1), frames(30);
    check(w->Scroll.y >= w->ScrollMax.y - 1, "step by step too");
    height = 2000;
}

// The state in the bar is never cut: where it has no room it takes a second row, in every language.
static void a_long_state_takes_two_rows() {
    for (const char *l : {"en", "ru", "zh-Hans"}) {
        lang = l;
        for (int on = 0; on < 2; on++) {
            CatRow *r = start("waits", CAT_F_DATA | CAT_F_REMOVABLE | CAT_F_PENDING);
            r->on = on, r->applies = CAT_APPLIES_RESTART, r->waits = CAT_WAITS_SWITCH;
            const char *state = menu_text(on ? UI_CAT_P_ON_NEXT_START : UI_CAT_P_OFF_NEXT_START);
            width = 1280;
            open();
            check(seen(state), "with room, one row");
            for (int w : {1100, 1000, 900, 640, 560}) {
                width = w, no_restart = w < 900;   // Restart now takes its part of the row too
                frames(3);
                check(says(state), "narrower, the whole state still shows");
                check(y_of(menu_text(UI_CAT_P_UNDO)) + 12 < y_of(menu_text(UI_CAT_P_TAB_OVERVIEW)), "what X does stays inside the bar");
            }
        }
    }
    lang = "en", width = 1280, no_restart = false;
}

static float find_x(const char *t) {
    for (const Drawn &d : drawn) if (d.text.find(t) != std::string::npos) return d.x;
    return -1;
}

// Remove on a mod that others need: the question names them, and grows for it.
static void a_need_on_its_way() {
    CatRow *r = start("the-mod", CAT_F_DATA);
    rows[1] = *r, rows[1].flags |= CAT_F_AVAILABLE;
    snprintf(rows[1].id, sizeof rows[1].id, "core"), snprintf(rows[1].name, sizeof rows[1].name, "Core");
    row_count = 2;
    r->need_count = 1;
    snprintf(r->needs[0].id, sizeof r->needs[0].id, "core"), snprintf(r->needs[0].name, sizeof r->needs[0].name, "Core");
    r->needs[0].state = CAT_DEP_MISSING;
    open();
    check(seen("open its page to install it"), "a need that is not here: how to get it");
    coming = 1;
    frames(2);
    check(seen("being installed") && !seen("open its page"), "the library brings it: nothing to do");
    coming = 0, queued = "core", frames(2);
    check(seen("being installed") && !seen("open its page"), "the same while it waits in the queue");
    queued = "";
}

static void remove_names_who_needs_it() {
    const auto ask = [](int needs, const char *name) {
        CatRow *r = start("needed", CAT_F_DATA | CAT_F_REMOVABLE);
        for (int i = 1; i <= 5; i++) {
            rows[i] = *r, rows[i].on = i < 3;
            snprintf(rows[i].id, sizeof rows[i].id, "r%d", i), snprintf(rows[i].name, sizeof rows[i].name, name, i);
            if (i <= needs) rows[i].need_count = 1, snprintf(rows[i].needs[0].id, sizeof rows[i].needs[0].id, "needed");
        }
        row_count = 6;
        open();
        hold(ImGuiKey_GamepadFaceLeft, 45);
    };
    ask(0, "Mod %d");
    check(seen("Remove The Mod?") && !seen("stops working") && !seen("stop working") && seen("only you can bring it back"), "needed by none: as before");
    const float tabs = y_of(menu_text(UI_CAT_P_TAB_OVERVIEW));
    ask(1, "Mod %d");
    check(seen("Mod 1 needs it and stops working until it is back."), "one mod by name");
    ask(5, "Mod %d");
    check(seen("Mod 1, Mod 2, Mod 3 (off) and 2 more need it and stop working until it is back."), "three by name, one that is off marked");
    check(seen("only you can bring it back"), "where it comes back from still shows");
    check(y_of("Remove The Mod?") < y_of("need it and stop") && y_of("need it and stop") < y_of("only you can"), "one under the other");
    check(y_of("only you can") + 16 < y_of(menu_text(UI_CAT_P_TAB_OVERVIEW)), "inside the bar");
    check(seen("card goes with its files"), "and that its card goes too");
    saves = 2, frames(2);
    check(seen("2 of your saves need it") && seen("card goes with its files"), "also with saves that need it");
    saves = 0;
    rows[0].source = CAT_SRC_NEXUS, frames(2);
    check(seen("card goes with its files"), "a copy from elsewhere the library doesn't list: the same");
    rows[0].flags |= CAT_F_LISTED;
    frames(2);
    check(seen("settings are kept for a reinstall") && !seen("only you can"), "a mod of the library can come back from there");
    saves = 2, frames(2);
    check(seen("need it and stop") && seen("2 of your saves need it"), "with the saves that need it");
    saves = 0;
    width = 900;
    ask(5, "A Mod With A Name That Goes On And On And On Until It Is Very Long Indeed, Number %d");
    float end = 0;
    for (const Drawn &d : drawn)
        if (d.text.find("only you can") != std::string::npos) end = d.y;
    check(end && end + 16 < y_of(menu_text(UI_CAT_P_TAB_OVERVIEW)) && y_of(menu_text(UI_CAT_P_TAB_OVERVIEW)) > tabs + 8,
          "long names wrap, and the bar grows for them");
    check(seen("(off)"), "a long name keeps its mark");
    width = 1280;
}

// Y among the cards is Search: on a page a short press removes nothing, a held one asks.
static void remove_is_held() {
    start("held", CAT_F_DATA | CAT_F_REMOVABLE);
    open();
    const char *ask = "Remove The Mod?";
    check(times("Hold to remove") == 2, "the button and the hint say it is held");
    press(ImGuiKey_GamepadFaceLeft);
    hold(ImGuiKey_GamepadFaceLeft, 25);
    hold(ImGuiKey_GamepadFaceLeft, 25);
    check(!seen(ask), "short presses do nothing, and don't add up");
    ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceLeft, true);
    bool list = false;
    for (int i = 0; i < 30; i++) frame(), list |= GImGui->NavWindowingTarget != NULL;
    check(!seen(ask), "not yet");
    for (int i = 0; i < 30; i++) frame(), list |= GImGui->NavWindowingTarget != NULL;
    check(seen(ask) && g_remove_sel == 0, "held: it asks, the cursor on Cancel");
    check(!list, "and Dear ImGui's own window list stays shut");
    frames(60);
    check(seen(ask), "holding on answers nothing");
    ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceLeft, false);
    frames(3);
    press(A);
    check(!seen(ask), "A: Cancel");
    // held over into the next mod's page
    ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceLeft, true);
    frames(10);
    open();
    frames(60);
    check(!seen(ask), "a hold begun on another page doesn't count");
    ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceLeft, false);
    frames(3);
    press(ImGuiKey_Delete);
    check(seen(ask), "Del asks at once");
    removed = leaves = "";
    press(RIGHT), press(A);
    check(removed == "held" && leaves == "held", "Remove: the library takes it away, and the window waits for its card to go");
    removed = leaves = "", rows[0].flags |= CAT_F_LISTED;
    open(), press(ImGuiKey_Delete), press(RIGHT), press(A);
    check(removed == "held" && leaves.empty(), "one the library lists keeps its card");
    rows[0].flags &= ~(unsigned)CAT_F_REMOVABLE, removed = "", gen++;
    open(), press(ImGuiKey_Delete);
    check(!seen(ask) && !seen("Hold to remove"), "a mod that can't be removed: neither the button nor the key");
}

// A bar with too little room keeps the mod's state whole: Remove's button drops "Hold", the footer still says it.
static void a_narrow_bar_shortens_remove() {
    start("narrow", CAT_F_DATA | CAT_F_REMOVABLE);
    width = 420;
    open();
    check(times("Hold to remove") == 1 && seen("Remove"), "the short word on the button, the long one in the footer");
    width = 1280;
    frames(2);
    check(times("Hold to remove") == 2, "with room both say it");
}

// A mod from another site: Open page, Copy link, and what to do with the download.
static void a_mod_from_another_site() {
    CatRow *r = start("manual", CAT_F_AVAILABLE | CAT_F_MANUAL);
    r->source = CAT_SRC_NEXUS, r->on = 0;
    snprintf(r->homepage, sizeof r->homepage, "https://www.nexusmods.com/xcx/mods/7");
    open();
    check(times("Open page") == 2 && times("Copy link") == 2, "both buttons and their hints");
    check(y_of("not by the catalog") < y_of("nexusmods.com/xcx/mods/7") && y_of("nexusmods.com/xcx/mods/7") < y_of("Come back here after") &&
              y_of("Come back here after") + 16 < y_of(menu_text(UI_CAT_P_TAB_OVERVIEW)), "the address, then what to do, inside the bar");
    check(find_x("https://www.nexusmods") == find_x("Come back here after") && find_x("Come back here after") == find_x("Get it from"), "both under the row, from the bar's edge");
    press(ImGuiKey_GamepadFaceUp);
    check(clip == r->homepage && !urls && seen("Link copied.") && seen("nexusmods.com/xcx/mods/7"), "X copies the address, which stays");
    press(A);
    check(urls == 1 && seen("Opened in your browser") && !seen("Link copied.") && seen("Come back here after"), "A opens the page");
    clip_works = 0;
    press(ImGuiKey_GamepadFaceUp);
    check(seen("couldn't be copied"), "no clipboard: said");
    clip_works = 1;
    r->homepage[0] = 0;
    open();
    check(!seen("Copy link") && !seen("Open page"), "no address: neither");
}

// Install, and what stands in its way.
static void own_file(int state, const char *name, int on) {
    CatOwnFile &f = own.file[own.n++];
    f = CatOwnFile{};
    f.state = state, f.on = on, f.size = 3 << 20;
    snprintf(f.name, sizeof f.name, "%s", name);
    own.parts |= name[0] != 0;
    own.here += state == CAT_OWN_HERE || state == CAT_OWN_NEWER || state == CAT_OWN_OLD;
    own.found += state == CAT_OWN_FOUND || state == CAT_OWN_NEWER, own.newer += state == CAT_OWN_NEWER;
    own.missing += state == CAT_OWN_NOT || state == CAT_OWN_OLD;
}

// Space, X's key here, presses What's new's button too: on a page that came by itself it waits as A does.
static void a_late_page_waits_for_space() {
    start("kit", CAT_F_DATA);
    toggles = 0, catalog_page_open(0), catalog_page_hold_a(), frames(4);
    press(ImGuiKey_Space);
    check(!toggles, "a Space too soon does nothing");
    press(ImGuiKey_GamepadFaceUp);
    check(toggles == 1, "X is another button: it counts");
    frames(30), press(ImGuiKey_Space);
    check(toggles == 2, "after 0.4 s Space counts");
    open(), press(ImGuiKey_Space);
    check(toggles == 3, "and at once on a page the player opened");
}

// Its file was found in Downloads: Install in place of the address; a mod in parts says where each one is.
static void files_that_were_found() {
    CatRow *r = start("manual", CAT_F_AVAILABLE | CAT_F_MANUAL);
    snprintf(r->homepage, sizeof r->homepage, "https://example.org/m");
    r->on = 0, files_asked = 0, urls = 0;
    own = CatOwn{}, own_file(CAT_OWN_FOUND, "", 0);
    open();
    check(seen("Found in Downloads") && seen("Install") && !seen("Come back here") && !seen("Copy link") && !seen("Parts"), "one file: Install");
    press(A);
    check(files_asked == 1 && !urls, "A installs it");
    // the page came by itself after a wait: a press meant for what led here does nothing, whenever it began
    ImGui::GetIO().AddKeyEvent(A, true), frames(2);
    files_asked = 0, catalog_page_open(0), catalog_page_hold_a(), frames(40);
    ImGui::GetIO().AddKeyEvent(A, false), frames(10);
    press(A), press(A);
    check(!files_asked, "an A too soon does nothing");
    frames(30), press(A);
    check(files_asked == 1, "after 0.4 s without one it counts");
    clip.clear();
    press(ImGuiKey_GamepadFaceUp);
    check(clip.empty() && !urls, "X has nothing to do");

    own = CatOwn{}, own_file(CAT_OWN_FOUND, "Probe", 0), own_file(CAT_OWN_FOUND, "Loot", 0), own_file(CAT_OWN_NOT, "Skell", 0);
    open();
    check(seen("Install the 2 found") && seen("0 of 3 installed") && times("Found in Downloads") == 3 && seen("Not downloaded") && seen("The other one is on"), "two of three");
    press(ImGuiKey_GamepadFaceUp);
    check(urls == 1, "X opens the page for the rest");
    own.unmet = 1, files_asked = 0;
    open(), press(A);
    check(!files_asked && seen("needs a newer XCX Recomp"), "it needs a newer game: said, and A does nothing");

    own = CatOwn{}, own_file(CAT_OWN_NOT, "", 0);
    snprintf(own.other, sizeof own.other, "camera.rar");
    open();
    check(seen("camera.rar in Downloads is not the file") && seen("may not be complete") && times("Open page") == 2, "another file with its name");

    r = start("kit", CAT_F_PARTS);   // some of it is here
    snprintf(r->homepage, sizeof r->homepage, "https://example.org/m");
    own = CatOwn{}, own_file(CAT_OWN_HERE, "Camera", 1), own_file(CAT_OWN_NOT, "Probe", 0), own_file(CAT_OWN_NOT, "Loot", 0), own_file(CAT_OWN_HELD, "Skell", 0);
    open(), urls = 0;
    check(seen("1 of 4 installed") && seen("In \"Camera\"") && seen("The other 2 are on") && seen("Open page"), "one here, two on the page, one inside the first");
    press(A);
    check(urls == 1, "A opens the page");
    own = CatOwn{}, own_file(CAT_OWN_NEWER, "Camera", 1);
    r->flags |= CAT_F_UPDATE_PAGE, files_asked = 0;
    open();
    check(times("Newer version found") == 2 && seen("Update"), "a newer file was found");
    press(A);
    check(files_asked == 1, "A updates");
    own = CatOwn{}, own_file(CAT_OWN_OLD, "Camera", 1);
    open();
    check(seen("A newer version is on its page.") && seen("Newer version on its page") && seen("Open page"), "the newer one is on the page");
    own = CatOwn{};
}

// A mod installed from its own page's file still names that page, not the library that lists it.
static void a_mod_from_its_own_page_names_it() {
    CatRow *r = start("own", CAT_F_DATA | CAT_F_REMOVABLE | CAT_F_OWN_PAGE);
    r->source = CAT_SRC_LIBRARY, snprintf(r->homepage, sizeof r->homepage, "https://example.org/camera");
    open();
    check(seen("From example.org") && !seen("From the mod library"), "the page it came from");
    r->flags &= ~(unsigned)CAT_F_OWN_PAGE, gen++;
    frames(3);
    check(seen("From the mod library"), "one the library has the files of");
}

static void an_install_from_the_page() {
    CatRow *r = start("get", CAT_F_AVAILABLE);
    r->on = 0, r->size = 5 * 1048576;
    toggles = 0, open();
    check(times("Install") == 2 && seen("5.0 MB") && seen("from the mod library"), "the button and its hint, the size, where it is from");
    r->size = 900, frames(2);
    check(seen("0.1 MB"), "a few hundred bytes are not 0.0 MB");
    r->size = 5 * 1048576;
    press(A);
    check(toggles == 1, "A asks the window for it");
    press(ImGuiKey_GamepadFaceUp);
    check(toggles == 2, "X too");
    busy = true, busy_with = "Other Mod", frames(2);
    press(A);
    check(toggles == 3 && !seen("Other Mod"), "the library works on another mod: the install waits its turn");
    queued = r->id, frames(2);
    press(A);
    check(toggles == 3 && seen("Waiting") && !seen("Install"), "in the queue: said, and nothing to press");
    busy = false, busy_with = "", queued = "";
    job.state = CAT_JOB_INSTALLING, job.progress = 0.4f, frames(2);
    check(seen("40%") && !seen("Remove") && times("Install") == times("Installing"), "while it comes: how far it is, and no button");
    press(A);
    check(toggles == 3, "and A does nothing");
    job.progress = -1, frames(2);
    check(seen("Installing") && !seen("%"), "no size known: no number");
    memset(&job, 0, sizeof job), job.progress = -1, job.state = CAT_JOB_FAILED, snprintf(job.why, sizeof job.why, "x"), job_says = "That didn't work: no room.";
    frames(2);
    check(seen("That didn't work: no room.") && seen("Install"), "a failure stays to be read, with the button");
    memset(&job, 0, sizeof job), job.progress = -1, offline = "The library can't be reached.";
    frames(2);
    check(seen("can't be reached"), "out of reach: said before the press");
    snprintf(r->unmet, sizeof r->unmet, "game.photon"), toggles = 0, frames(2);
    press(A);
    check(!toggles && seen("game.photon"), "this game lacks something it needs: greyed, and what");
    offline = "", r->unmet[0] = 0;
}

// The Versions tab: the one in use, and the one before with the way back to it.
static void the_version_before() {
    CatRow *r = start("back", CAT_F_DATA | CAT_F_REMOVABLE);
    snprintf(r->version, sizeof r->version, "1.4"), r->applies = CAT_APPLIES_RESTART;
    changelog = "# Changes\n\nNo version is named here.\n";
    open();
    const char *use = "Use this version";
    check(times("Versions") == 1 && !seen("Changelog"), "the tab's name");
    g_tab = TAB_CHANGELOG, frames(3);
    check(seen("On this PC") && seen("v1.4") && seen("Active") && !seen("Downloaded") && !seen(use), "a changelog without its version: the one in use, none before");
    changelog.clear(), gen++, frames(3);
    check(seen("v1.4") && seen("Active"), "and so without a changelog");
    r->kept = 1, snprintf(r->kept_version, sizeof r->kept_version, "1.2"), gen++;
    g_tab = TAB_OVERVIEW, frames(3);
    check(!seen(use) && !seen("1.2"), "nothing of it beside the other tabs");
    const float tabs = y_of(menu_text(UI_CAT_P_TAB_OVERVIEW));
    press(ImGuiKey_GamepadR2), press(ImGuiKey_GamepadR2);
    check(g_tab == TAB_CHANGELOG && y_of(menu_text(UI_CAT_P_TAB_OVERVIEW)) == tabs, "the bar is as it was");
    check(times(use) == 1 && seen("v1.2") && seen("Downloaded") && y_of("v1.4") < y_of("v1.2") && seen("keeps the mod's settings"), "under the one in use");
    press(A);
    check(!backs, "A alone is not it");
    press(DOWN);
    check(times(use) == 2, "the pad reaches it, and the footer says what A does");
    press(A);
    check(backs == 1 && !stays, "A: back");
    press(UP), press(A);
    check(backs == 1, "UP leaves it");
    open(), g_tab = TAB_CHANGELOG, frames(3);
    press(UP), press(DOWN), press(ImGuiKey_Enter);
    check(backs == 2, "down from the tabs it is under the cursor, and Enter is A");
    r->waits = CAT_WAITS_UPDATE | CAT_WAITS_QUEUED | CAT_WAITS_BACK, r->kept = 0, snprintf(r->wait_version, sizeof r->wait_version, "1.2"), waits_says = "Goes back to 1.2", gen++;
    frames(3);
    check(times("Stay on 1.4") == 2 && !seen(use) && times("Goes back to 1.2") == 2 && seen("Next start") && seen("Active"), "while it waits: the way to call it off, in its place");
    busy = true, busy_with = "Fog Lamps";
    press(A);
    check(!stays && times("Stay on 1.4") == 1 && seen("busy with Fog Lamps"), "the library works: greyed, with the reason");
    busy_with = "";
    frames(2);
    check(seen("list is being read"), "or reads its list");
    busy = false;
    press(A);
    check(stays == 1 && backs == 2, "A: it stays");
    hold(ImGuiKey_GamepadFaceLeft, 45);
    check(seen("Remove The Mod?"), "Remove asks as ever while a version waits");
    press(ImGuiKey_GamepadFaceRight);
    r->waits = CAT_WAITS_UPDATE, gen++, frames(3);
    check(seen("Next start") && !seen("Active"), "files that were replaced while the mod runs are not in use yet");
    waits_says = "";
    r->waits = 0, r->kept = 1, changelog = "## 1.4\n\n- x\n", gen++, frames(3);
    check(times("Active") == 2 && seen("Downloaded"), "with a changelog that marks it too");
    r->flags |= CAT_F_AVAILABLE, r->kept = 0, changelog.clear(), gen++, frames(3);
    check(!seen("On this PC") && !seen("Active"), "a mod that isn't here has no version here");
}

static void an_update_from_the_page() {
    CatRow *r = start("up", CAT_F_DATA | CAT_F_REMOVABLE | CAT_F_UPDATE);
    update_says = "Version 2.0 is in the library. You have 1.0.", updated = "";
    open();
    check(times("Update") == 2 && seen(update_says.c_str()), "both versions, the button and its hint");
    queued = "up", frames(2), press(A);
    check(updated.empty() && seen("Waiting"), "in the queue already: greyed, and why");
    queued = "", busy = true, busy_with = "Other Mod", frames(2);
    check(!seen("Hold to remove"), "the library works on another: no Remove");
    busy = false, busy_with = "", frames(2), press(A);
    check(updated == "up", "A starts it");
    job.state = CAT_JOB_UPDATING, job.progress = 0.25f, frames(2);
    check(seen("25%") && !seen("Hold to remove"), "how far it is; no Remove meanwhile");
    memset(&job, 0, sizeof job), job.progress = -1, update_says = "";
    r->flags &= ~(unsigned)CAT_F_UPDATE, r->waits = CAT_WAITS_UPDATE, waits_says = "Version 2.0 starts with the next start.", restarts_asked = 0, gen++;
    frames(3);
    check(seen(waits_says.c_str()) && seen("Restart now"), "it waits for the next start, with the button for it");
    press(A);
    check(restarts_asked == 1, "which asks as the restart bar does");
    waits_says = "", r->waits = 0;
    r->flags |= CAT_F_UPDATE_PAGE, snprintf(r->homepage, sizeof r->homepage, "https://example.org/m"), urls = 0, gen++;
    frames(3), press(A);
    check(urls == 1 && url == "https://example.org/m" && !seen("Open its page"), "a newer version on its page only: the button opens it");
    r = start("never", CAT_F_LUA), r->coop = CAT_COOP_NEVER;
    open();
    check(says(menu_text(UI_CAT_P_COOP_NEVER_LIVE)) && !says(menu_text(UI_CAT_P_COOP_NEVER)), "a mod that isn't for co-op: a line says so");
    r->applies = CAT_APPLIES_RESTART, gen++, frames(3);
    check(says(menu_text(UI_CAT_P_COOP_NEVER)), "one that waits for a start: and that it takes a restart");
}

// Performance only where the card has a measurement.
static void performance_only_when_measured() {
    CatRow *r = start("cost", CAT_F_DATA | CAT_F_REMOVABLE);
    open();
    check(seen(menu_text(UI_CAT_PAGE_COMPAT)) && !seen(menu_text(UI_CAT_P_PERFORMANCE)) && !seen("Frame cost"), "not measured: no section");
    snprintf(r->perf_deck, sizeof r->perf_deck, "little there"), gen++;
    open();
    check(seen(menu_text(UI_CAT_P_PERFORMANCE)) && seen("little there"), "on a Deck only: its line");
    snprintf(r->perf, sizeof r->perf, "little here"), gen++;
    open();
    check(seen("little here") && y_of("little here") < y_of("little there"), "both, the PC's first");
}

// The Versions tab: the version that is here, and whether it is the one in use.
static void the_version_that_is_here() {
    CatRow *r = start("versions", CAT_F_DATA | CAT_F_REMOVABLE);
    r->applies = CAT_APPLIES_RESTART, snprintf(r->version, sizeof r->version, "2.1");
    open();
    g_tab = TAB_CHANGELOG, frames(3);
    check(seen("Versions") && seen("Active"), "on: in use");
    r->flags |= CAT_F_PENDING, r->waits = CAT_WAITS_SWITCH, gen++, frames(3);
    check(!seen("Active") && seen("Installed"), "turned on just now: not before the next start");
    r->on = 0, gen++, frames(3);
    check(seen("Active"), "turned off just now: until the next start");
    r->flags &= ~(unsigned)CAT_F_PENDING, r->waits = 0, gen++, frames(3);
    check(!seen("Active") && seen("Installed"), "off");
    r->applies = CAT_APPLIES_LOAD, r->on = 1, r->flags |= CAT_F_PENDING, gen++, frames(3);
    check(!seen("Active") && seen("Installed"), "turned on, from the next load: not yet");
    r->on = 0, gen++, frames(3);
    check(seen("Active"), "turned off, from the next load: until then");
    r->version[0] = 0, gen++, frames(3);
    check(times("The Mod") >= 2 && !seen("v2.1"), "it names no version: its name");
}

// The changelog: a version's lines are indented under its heading, the version that is here is marked, and a change is news until it is read.
static void a_changelog_by_version() {
    CatRow *r = start("log", CAT_F_DATA | CAT_F_BUILTIN);
    snprintf(r->version, sizeof r->version, "1");
    changelog = "## 1\n\n- The first\n";
    open();
    g_tab = TAB_CHANGELOG;
    frames(3);
    changelog = "## 1.1\n\nNewer\n\n### Fixed\n\n- a thing\n\n## 1.0.0\n\n- Initial release\n", gen++;
    snprintf(r->version, sizeof r->version, "1.0.0");
    g_tab = TAB_OVERVIEW;
    frames(3);
    check(catalog_readme_dot(), "it changed: news");
    g_tab = TAB_CHANGELOG;
    frames(3);
    check(seen("v1.1") && seen("v1.0.0") && seen("Initial release"), "each version's heading reads the same way");
    check(!catalog_readme_dot(), "read: no news");
    check(g_docs.installed_head == 4 && times("Active") == 1 && !seen("On this PC"), "the installed one is marked");
    r->applies = CAT_APPLIES_RESTART;
    const auto pill = [&](int on, unsigned pending, const char *says, const char *what) {
        r->on = on, r->flags = (r->flags & ~(unsigned)CAT_F_PENDING) | pending, r->waits = pending ? CAT_WAITS_SWITCH : 0, gen++;
        frames(3);
        check(times(says) == 1 && times("Active") + times("Installed") == 1, what);
    };
    pill(0, 0, "Installed", "off: not called active");
    pill(1, CAT_F_PENDING, "Installed", "on from the next start: not yet");
    pill(0, CAT_F_PENDING, "Active", "off from the next start: still in use");
    pill(1, 0, "Active", "and as before");
    float head = -1, line = -1, small = -1, item = -1;
    for (const Piece &p : g_lay_changelog.pieces) {
        const std::string t(g_changelog.text + p.at, p.len);
        if (t == "v1.1") head = p.x;
        if (t == "Newer") line = p.x;
        if (t == "Fixed") small = p.x;
        if (t.find("Initial") == 0) item = p.x;
    }
    check(head == 0 && line > head && small == line && item > line, "its lines stand under it, indented");
    snprintf(r->version, sizeof r->version, "2"), changelog += "\n", gen++;
    g_tab = TAB_OVERVIEW;
    frames(3);
    check(catalog_readme_dot(), "a later version is news");
}

// The menu language's own changelog reads as the English one does: versions, the installed mark, the indent.
static void a_changelog_in_the_menu_language() {
    lang = "zh-Hans";
    CatRow *r = start("translated", CAT_F_DATA | CAT_F_BUILTIN);
    snprintf(r->version, sizeof r->version, "1.0.0");
    changelog = "## 1.0.0\n\n- Initial release\n", changelog_zh = "## 1.1\n\n- Later\n\n## 1.0.0\n\n- Translated\n";
    open();
    g_tab = TAB_CHANGELOG;
    frames(3);
    check(seen("v1.0.0") && seen("Translated") && !seen("Initial release"), "the menu language's file");
    check(g_docs.installed_head == 2 && seen(menu_text(UI_CAT_P_ACTIVE_PILL)), "its installed version is marked");
    float head = -1, item = -1;
    for (const Piece &p : g_lay_changelog.pieces) {
        const std::string t(g_changelog.text + p.at, p.len);
        if (t == "v1.0.0") head = p.x;
        if (t == "Translated") item = p.x;
    }
    check(head == 0 && item > px(22, 1) * 0.5f, "its lines are indented");
    lang = "en";
}

// What was read is the mod's changelog, not one language of it: another menu language is no news, a change is, in each.
static void a_language_change_is_no_news() {
    start("speaks", CAT_F_DATA);
    changelog = "## 1.0.0\n\n- Initial release\n", changelog_zh = "## 1.0.0\n\n- Translated\n";
    open();
    g_tab = TAB_CHANGELOG;
    frames(3);
    check(seen("Initial release") && !catalog_readme_dot(), "read in English");
    g_tab = TAB_OVERVIEW, lang = "zh-Hans", gen++;
    frames(3);
    check(!catalog_readme_dot(), "nothing new in another language");
    changelog = "## 1.1\n\n- Later\n\n## 1.0.0\n\n- Initial release\n", gen++;
    frames(3);
    check(catalog_readme_dot(), "a new version is news in that language too");
    g_tab = TAB_CHANGELOG;
    frames(3);
    check(seen("Translated") && !catalog_readme_dot(), "read there");
    g_tab = TAB_OVERVIEW, lang = "en", gen++;
    frames(3);
    check(!catalog_readme_dot(), "and so read in English");
    changelog.clear(), changelog_zh = "## 1\n\n- One\n", lang = "zh-Hans", gen++;
    frames(3);
    check(catalog_readme_dot(), "only a translated file: that one counts");
    lang = "en";
}

// The Versions tab with a changelog that doesn't name the version that is here, or none.
static void versions_without_a_named_one() {
    CatRow *r = start("unnamed", CAT_F_DATA);
    snprintf(r->version, sizeof r->version, "1.4");
    changelog = "# Changes\n\nNo version is named here.\n";
    open();
    g_tab = TAB_CHANGELOG, frames(3);
    check(seen("v1.4") && seen("Active") && seen("No version is named here."), "the version that is here stands over the changelog");
    changelog.clear(), gen++, frames(3);
    check(seen("v1.4") && seen("This mod has no changelog."), "none: said");
    r->flags |= CAT_F_AVAILABLE, changelog = "## 1.4\n\n- x\n", gen++, frames(3);
    check(seen("Its changelog comes with it once it is installed.") && times("Active") == 0, "a mod that isn't here has no folder to read");
}

// The files are read again when one of them changed, also by hand while the page is open, and not each time the rows are built.
static void files_read_when_they_change() {
    start("edited", CAT_F_DATA);
    readme = "# One\n\nFirst.\n";
    open();
    const int before = opened;
    for (int i = 0; i < 5; i++) gen++, frames(3);
    check(opened == before && seen("First."), "the rows built again, the files as they were: nothing is read");
    readme = "# One\n\nSecond, by hand.\n", gen++, frames(3);
    check(seen("Second,") && !seen("First."), "an edit shows with the next rows");
    readme[7] = 'T', file_time++, gen++, frames(3);
    check(seen("Tecond,"), "one of the same length too");
    const int read = opened;
    changelog = "## 1\n\n- x\n", gen++, frames(3);
    check(opened > read, "a changelog that came");
    readme.clear(), gen++, frames(3);
    check(!seen("Tecond,"), "a README that went");
}

// UP / DOWN go from section to section of a long README, and the footer says so.
static void sections_of_a_readme() {
    start("long-readme", CAT_F_DATA);
    for (int i = 0; i < 6; i++) readme += "## Part " + std::to_string(i) + "\n\nline\n\nline\n\nline\n\nline\n\nline\n\nline\n\nline\n\n";
    height = 600;
    open();
    check(seen("Sections"), "the hint");
    float at[4] = {body_y()};
    for (int i = 1; i < 4; i++) press(DOWN), frames(60), at[i] = body_y();
    check(at[1] > at[0] && at[2] > at[1] && at[3] > at[2], "DOWN: the next ones");
    check(fabsf((at[3] - at[2]) - (at[2] - at[1])) <= 2, "a section each");
    press(UP), frames(60);
    check(fabsf(body_y() - at[2]) <= 1, "UP: back to the one before");
    check(g_scroll_to < 0, "it arrived");
    const Drawn *part = find_text("line");
    ImGui::GetIO().AddMousePosEvent(part->x + 5, part->y + 5), frames(2);
    ImGui::GetIO().AddMouseWheelEvent(0, -1), frames(60);
    check(body_y() > at[2] + 20, "the wheel scrolls on from there");
    ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX), frames(2);
    for (int i = 0; i < 8 && g_at == AT_BODY; i++) press(UP), frames(60);
    check(g_at == AT_TABS, "from the top to the tabs");
    readme = "# Short\n\nline\n", gen++, open();
    check(!seen("Sections"), "a short one has nothing to jump to");
    height = 2000;
}

// The Overview's works-with cards open the partner's page; the right pane no longer lists them, nor where the mod is kept.
static void works_with_cards() {
    CatRow *r = start("the-mod", CAT_F_DATA);
    readme = "# The Mod\n\nText.\n\n## Works with\n\n<!-- works-with: core -->\nIt does more with it.\n\n<!-- works-with: lamp -->\nAnd with this.\n";
    for (int i = 1; i < 3; i++) {
        rows[i] = *r;
        snprintf(rows[i].id, sizeof rows[i].id, "%s", i == 1 ? "core" : "lamp"), snprintf(rows[i].name, sizeof rows[i].name, "%s", i == 1 ? "Core" : "Lamp");
    }
    row_count = 3;
    open();
    check(times("Core") == 2 && !seen("Works with Core") && !seen("Kept in"), "once (its bold name is two draws), in the Overview");
    check(g_stops.size() == 2, "two cards to stop at");
    press(DOWN), press(A);
    check(g_row == 1, "the pad: the first one's page");
    open(), press(ImGuiKey_DownArrow), press(ImGuiKey_DownArrow), press(ImGuiKey_Enter);
    check(g_row == 2, "the keyboard: the second's");
    open();
    for (const Drawn &d : drawn)
        if (d.text == "Core") ImGui::GetIO().AddMousePosEvent(d.x + 5, d.y + 5);
    frames(2), ImGui::GetIO().AddMouseButtonEvent(0, true), frames(2), ImGui::GetIO().AddMouseButtonEvent(0, false), frames(3);
    check(g_row == 1, "the mouse");
    ImGui::GetIO().AddMousePosEvent(-1000, -1000), frames(2);
    row_count = 1, gen++, open();
    check(g_stops.empty(), "a mod the catalog doesn't have is no link");
}

// The changelog's works-with card opens its own mod, not the one the README has at the same block; the wheel and Page Down let go of a card.
static void works_with_in_the_changelog() {
    CatRow *r = start("the-mod", CAT_F_DATA);
    std::string rest;
    for (int i = 0; i < 80; i++) rest += "\n\nline";
    readme = "## Works with\n\n<!-- works-with: core -->\nMore.\n" + rest, changelog = "## 1.0.0\n\n<!-- works-with: lamp -->\nMore.\n";
    for (int i = 1; i < 3; i++) {
        rows[i] = *r;
        snprintf(rows[i].id, sizeof rows[i].id, "%s", i == 1 ? "core" : "lamp"), snprintf(rows[i].name, sizeof rows[i].name, "%s", i == 1 ? "Core" : "Lamp");
    }
    row_count = 3;
    open();
    press(DOWN);
    check(g_stop >= 0, "the card");
    press(ImGuiKey_PageDown), frames(30);
    check(g_stop == STOP_NONE, "Page Down leaves it");
    press(A);
    check(g_row == 0, "A opens nothing that is out of sight");
    open(), tab_to(r, TAB_CHANGELOG), frames(4);
    check(g_stops.size() == 1, "the changelog's card is a stop");
    press(DOWN), press(DOWN), press(A);
    check(g_row == 2, "A: the changelog's mod");
}

// A table wider than the page: a short column keeps its words whole beside a long one, every cell inside its own column.
static void wide_tables() {
    start("tables", CAT_F_DATA);
    std::string words, word(60000, 'w');
    for (int i = 0; i < 80; i++) words += "words ";
    readme = "| Choice | What it does |\n|---|---|\n| Opacity | " + words + "|\n\n| Other | Table |\n|---|---|\n| a | b |\n";
    open();
    check(seen("Choice") && seen("Opacity") && seen("What it does"), "whole words");
    const Drawn *a = find_text("Choice"), *b = find_text("Opacity"), *c = find_text("What it does"), *o = find_text("Other"), *t = find_text("Table");
    check(a && b && c && a->x == b->x && c->x > a->x + 60, "in columns");
    check(o && t && c && t->x > c->x + 60, "the next table has columns of its own");
    for (const char *label : {"Transparency", "Transparencies", "Arc transparency", "Extraordinary label", "WWWWWWWWWWWW", "iiiiiiiiiiiiiiiiiiiiiiii"})
        for (const std::string &other : {std::string("Short"), words}) {   // a table with room, and one without
            readme = "| Setting | What it does |\n|---|---|\n| " + std::string(label) + " | " + other + "|\n", gen++, open();
            check(seen(label), label);
        }
    readme = "| a | b |\n|---|---|\n| " + word + " | \xc3\xa9 |\n", gen++, open();
    check(!seen("Active") && seen("\xc3\xa9"), "a word as long as a file: broken, and nothing else shows");
}

// How many saves need the mod: in place of the author's sentence under "If you turn it off", else under Compatibility, never both.
static void the_saves_that_need_it() {
    start("holds", CAT_F_DATA);
    const auto times = [](const char *t) {
        int n = 0;
        for (const Drawn &d : drawn) n += d.text.find(t) != std::string::npos;
        return n;
    };
    readme = "Text.\n\n## Turning it off\n\n<!-- turn-off -->\nYour saves keep working.\n";
    open();
    check(seen("Your saves keep working.") && !seen("saves ask"), "no save needs it: the author's words");
    saves = 3, frames(3);
    check(!seen("Your saves keep working.") && times("[3 saves ask]") == 1, "three do: the count alone");
    readme = "Text.\n", gen++, open();
    check(times("[3 saves ask]") == 1, "no such paragraph: under Compatibility");
    saves = 0, saves_say = "Every save needs it.", frames(3);
    check(seen("Every save needs it.") && !seen("saves ask"), "what the mod says, before any save does");
    saves_say = NULL;
}

// A README cut at its limit whose only section is the turn-off one is drawn in two parts: the line about the rest is the last one's.
static void a_long_readme_in_two_parts() {
    start("long", CAT_F_DATA);
    readme = "Text.\n\n## Turning it off\n\n<!-- turn-off -->\nIt stops.\n";
    while (readme.size() < 300000) readme += "\nline line line line line line line line line line line line line\n";
    open();
    check(seen("Text.") && !seen("The rest of this file"), "not in the middle of the page");
}

// A button of the window stands over the page: only UP past the tabs and the action bar goes there, and a key that is the page's
// never presses it too.
static void a_button_over_the_page() {
    start("under", CAT_F_DATA | CAT_F_REMOVABLE);
    bar_shown = true, presses = toggles = 0;
    open();
    press(A), press(DOWN), press(A);
    check(!presses, "A on the page");
    open();
    press(UP);
    check(g_at == AT_TABS && !presses, "UP from the top: the tabs");
    press(UP);
    check(g_at == AT_BAR, "then the action bar");
    press(UP), press(A);
    check(presses == 1 && !toggles, "then what is over the page, and A is its");
    press(RIGHT), press(A);
    check(presses == 2 && !toggles, "RIGHT there stays there");
    press(DOWN), press(A);
    check(presses == 2 && toggles == 1 && g_at == AT_BAR, "DOWN comes back to the action bar");
    press(UP), open(), press(A);
    check(presses == 2, "another page starts on the page");
    hold(UP, 90);
    check(g_at == AT_TABS, "a held UP stops at the tabs");
    press(UP), press(UP);
    bar_shown = false, frames(3);   // the button goes, and Dear ImGui's cursor stays on nothing
    press(DOWN), press(DOWN), press(RIGHT);
    check(g_right, "the page's keys are its own again at once");
}

static void a_box_over_the_page() {
    start("under", CAT_F_DATA | CAT_F_REMOVABLE);
    bar_shown = true, presses = box_yes = 0;
    open(), press(DOWN);
    check(!GImGui->NavCursorVisible, "the page's keys are its own");
    box_asked = true, frames(4);
    press(A);
    check(box_yes == 1 && !seen("Box yes"), "a box over a mod's page: its first answer is there for the first A");
    press(A), press(DOWN), press(A);
    check(box_yes == 1 && !presses, "after the box A is the page's again, not the bar's over it");
    press(UP), press(UP), press(UP);
    box_asked = true, frames(4), press(A);
    check(box_yes == 2, "with the cursor on the bar too");
    press(A);
    check(presses == 1, "and there it is again after the box");
    bar_shown = false;
}

// The tabs and the action bar take the cursor: every piece by the pad and by the keyboard.
static void the_cursor_goes_everywhere() {
    for (int keys = 0; keys < 2; keys++) {
        const ImGuiKey up = keys ? ImGuiKey_UpArrow : UP, down = keys ? ImGuiKey_DownArrow : DOWN, left = keys ? ImGuiKey_LeftArrow : LEFT,
                       right = keys ? ImGuiKey_RightArrow : RIGHT, a = keys ? ImGuiKey_Enter : A;
        start("walk", CAT_F_DATA | CAT_F_REMOVABLE);
        toggles = 0;
        open(), press(up);
        check(g_at == AT_TABS && seen("Tabs"), "UP from the top of a document");
        press(left);
        check(g_tab == TAB_OVERVIEW, "it stops at the first tab");
        press(right);
        check(g_tab == TAB_SETTINGS && g_at == AT_TABS && !GImGui->NavCursorVisible, "RIGHT changes the tab at once and stays on them");
        press(right), press(right), press(right);
        check(g_tab == PAGE_TABS - 1 && g_at == AT_TABS, "and at the last");
        press(down);
        check(g_at == AT_BODY, "DOWN: into it");
        press(up), press(up);
        check(g_at == AT_BAR && g_bar_at == BAR_SWITCH, "the bar's first piece");
        press(a);
        check(toggles == 1, "its switch");
        press(right);
        check(g_bar_at == BAR_REMOVE, "then Remove");
        press(a);
        check(seen("Remove The Mod?"), "which asks");
        press(keys ? ImGuiKey_Escape : ImGuiKey_GamepadFaceRight);
        press(down);
        check(g_at == AT_TABS, "DOWN: the tabs");
        press(ImGuiKey_GamepadR2);
        check(g_at == AT_TABS, "the triggers change them there too");
    }
}

// A mod that isn't ours and has a page: its button beside the byline, by the pad, the keys and the mouse; never twice, never on ours.
static void its_page_opens() {
    for (int keys = 0; keys < 2; keys++) {
        const ImGuiKey up = keys ? ImGuiKey_UpArrow : UP, down = keys ? ImGuiKey_DownArrow : DOWN, a = keys ? ImGuiKey_Enter : A;
        CatRow *r = start("far", CAT_F_DATA | CAT_F_REMOVABLE);
        snprintf(r->homepage, sizeof r->homepage, "https://gamebanana.com/mods/7");
        open(), urls = toggles = 0;
        check(times("Open its GameBanana page") == 1 && in_view("Open its GameBanana page") && !seen("Open page"), "named after its site");
        press(up), press(up);
        check(g_at == AT_BAR && g_bar_at == BAR_SWITCH, "the bar first");
        press(up);
        check(g_bar_at == BAR_PAGE && seen("Open page"), "UP: the button over it, and its hint");
        press(a);
        check(urls == 1 && url == "https://gamebanana.com/mods/7" && !toggles && seen("Opened in your browser") && seen("https://gamebanana.com/mods/7"), "A opens it and says so");
        press(down);
        check(g_at == AT_BAR && g_bar_at == BAR_SWITCH, "DOWN: the bar");
        press(down);
        check(g_at == AT_TABS, "then the tabs");
    }
    CatRow *r = start("far", CAT_F_DATA | CAT_F_REMOVABLE);
    snprintf(r->homepage, sizeof r->homepage, "https://www.nexusmods.com/xcx/mods/7"), bar_shown = true;
    open(), urls = presses = 0;
    check(seen("Open its Nexus Mods page"), "www. or not");
    press(UP), press(UP), press(UP), press(UP), press(A);
    check(presses == 1 && !urls, "UP goes on to what is over the page");
    press(DOWN), press(A);
    check(urls == 1 && presses == 1, "DOWN comes back to it");
    bar_shown = false;
    snprintf(r->homepage, sizeof r->homepage, "https://gamebanana.com.example.org/m"), gen++, open();
    check(seen("Open its page") && !seen("GameBanana"), "a site it doesn't know has no name");
    ImGui::GetIO().AddMousePosEvent(find_x("Open its page") + 4, y_of("Open its page") + 4);
    frames(2), ImGui::GetIO().AddMouseButtonEvent(0, true), frames(2), ImGui::GetIO().AddMouseButtonEvent(0, false), frames(3);
    ImGui::GetIO().AddMousePosEvent(-1000, -1000), frames(2);
    check(urls == 2, "a click");
    r->homepage[0] = 0, gen++, open();
    check(!seen("Open its"), "no page: no button");
    r = start("our", CAT_F_BUILTIN), snprintf(r->homepage, sizeof r->homepage, "https://github.com/x"), open();
    check(!seen("Open its"), "nor on ours");
    r = start("hand", CAT_F_AVAILABLE | CAT_F_MANUAL), r->on = 0, snprintf(r->homepage, sizeof r->homepage, "https://gamebanana.com/mods/7"), open();
    check(!seen("Open its") && seen("Open page"), "nor where the bar has it");
    urls = 0;
}

// The Settings tab: the mod's rows, why they are greyed, and the cursor's way in and out.
static void a_field(int type, const char *id, const char *label, int value) {
    ModField &f = data_page.fields[data_page.field_count++];
    f.type = type, f.value = f.start_value = value, f.minimum = 0, f.maximum = 9;
    snprintf(f.id, sizeof f.id, "%s", id), snprintf(f.label, sizeof f.label, "%s", label);
    rows[0].setting_count = data_page.field_count, has_data_page = 1;
}
static void redraw() { row_desc.clear(), row_why.clear(), frames(3); }
static void the_settings_tab() {
    CatRow *r = start("data", CAT_F_DATA);
    snprintf(data_page.id, sizeof data_page.id, "data");
    a_field(MOD_BOOL, "glow", "Glow", 1);
    open();
    check(seen("Settings (1)") && seen("1 setting on this page"), "the tab counts them, and the Overview says so");
    a_field(MOD_INTEGER, "size", "Size", 4), gen++, frames(3);
    check(seen("Settings (2)") && seen("2 settings on this page"), "two of them");
    focus_first = 0, press(ImGuiKey_GamepadR2);
    check(g_tab == TAB_SETTINGS && focus_first == 1 && GImGui->NavCursorVisible && seen("Glow") && seen("Size"), "the cursor is on the first row");
    check(seen("Change"), "the footer: Change");
    check(row_why["mod:glow"].empty() && row_desc["mod:glow"] == "Glow", "one without a description says its label");
    press_row = "mod:glow", frames(2);
    check(setting_set == "glow 0" && set_done, "a press turns it, saved at once");
    press_row = "mod:size", frames(2);
    check(setting_set == "size 5" && !set_done, "a number goes up by one; held down it is saved once, after the last step");
    press(DOWN), press(UP);
    check(g_at == AT_BODY, "among the rows the D-pad is theirs");
    press(UP);
    check(g_at == AT_TABS && !GImGui->NavCursorVisible, "UP on the first: the tabs");
    press(DOWN);
    check(g_at == AT_BODY && GImGui->NavCursorVisible && focus_first == 2, "DOWN: the first row again");
    press(ImGuiKey_GamepadFaceUp);
    check(toggles, "X is the whole mod's here too");

    // a search hit opens on its row
    catalog_page_open(0, "size"), frames(4);
    check(g_tab == TAB_SETTINGS && focus_on.empty() && GImGui->NavCursorVisible && focus_first == 2, "opened on a setting: the cursor is on that one");
    open();
    check(g_tab == TAB_OVERVIEW, "opened without one: the Overview");

    // why a row can't change
    g_tab = TAB_SETTINGS, r->on = 0, gen++, redraw();
    check(!row_why["mod:glow"].empty() && !row_why["mod:size"].empty(), "off: greyed, each with the reason");
    r->on = 1, ui_texts["en/glow.needs"] = "lamp>=2.0", redraw();
    check(row_why["mod:glow"].find("lamp") != std::string::npos && row_why["mod:size"].empty(), "a setting that needs another mod: greyed alone");
    row_count = 2, rows[1] = *r, snprintf(rows[1].id, sizeof rows[1].id, "lamp"), snprintf(rows[1].name, sizeof rows[1].name, "Lamp"), snprintf(rows[1].version, sizeof rows[1].version, "1.5"), gen++, redraw();
    check(row_why["mod:glow"].find("1.5") != std::string::npos, "it is here, too old");
    snprintf(rows[1].version, sizeof rows[1].version, "2.1"), rows[1].on = 0, gen++, redraw();
    check(row_why["mod:glow"].find("Lamp") != std::string::npos, "it is here, off");
    rows[1].on = 1, gen++, redraw();
    check(row_why["mod:glow"].empty(), "on, and new enough");
    data_page.fields[0].next_start = 1, data_page.fields[0].value = 0, redraw();
    check(seen(menu_text(UI_CAT_PAGE_NEXT_START)) && row_desc["mod:glow"].find(menu_text(UI_MODS_SETTINGS_CHANGED)) != std::string::npos, "changed, from the next start: marked, and said");
    data_page.fields[1].shown_field = 1, data_page.fields[1].shown_value = 1, redraw();
    check(!row_desc.count("mod:size"), "one that shows only with another's value");
    row_count = 1;

    // what became of the stored settings
    snprintf(data_page.save_note, sizeof data_page.save_note, "Two values no longer fit."), data_page.note_kind = MOD_NOTE_UNFIT, frames(3);
    check(times("Two values no longer fit.") == 1 && y_of("Two values no longer fit.") < y_of("THE ROWS"), "over the rows: a pad's cursor can't go under the last one");
    snprintf(data_page.save_note, sizeof data_page.save_note, "%s", menu_text(UI_MODS_SETTINGS_SAVED)), data_page.note_kind = MOD_NOTE_SAVED, frames(3);
    check(y_of("THE ROWS") < y_of(menu_text(UI_MODS_SETTINGS_SAVED)), "Saved comes under them, so the rows stay where they are");
}

// A Lua mod: its rows while its script runs, and what it says and offers under them.
static void a_lua_mods_settings() {
    CatRow *r = start("script", CAT_F_LUA);
    lua_now.count = 1;
    ModView &m = lua_now.mods[0];
    snprintf(m.id, sizeof m.id, "script"), m.status = MOD_LOADED;
    m.field_count = 1, m.fields[0].type = MOD_BOOL, snprintf(m.fields[0].id, sizeof m.fields[0].id, "loud"), snprintf(m.fields[0].label, sizeof m.fields[0].label, "Loud");
    m.button_count = 1, m.buttons[0].enabled = 1, snprintf(m.buttons[0].id, sizeof m.buttons[0].id, "go"), snprintf(m.buttons[0].label, sizeof m.buttons[0].label, "Go now");
    snprintf(m.ui_status, sizeof m.ui_status, "Three found.");
    r->setting_count = 1, lua_actions = lua_intents = 0;
    open(), g_tab = TAB_SETTINGS, redraw();
    check(seen("Loud") && seen("Three found.") && seen("Go now"), "its rows, its line and its button");
    press_row = "mod:loud", frames(2);
    check(lua_actions == 1, "a row goes to the script");
    const Drawn *b = find_text("Go now");
    click(b ? b->x + 5 : 0, b ? b->y + 5 : 0);
    check(lua_intents == 1, "the button too");
    r->on = 0, gen++, redraw();
    check(!row_why["mod:loud"].empty(), "off: greyed");
    b = find_text("Go now"), click(b ? b->x + 5 : 0, b ? b->y + 5 : 0);
    check(lua_intents == 1, "and its button does nothing");
}

// A script mod whose settings are in its mod.json: its rows are the page's, and what the script says is under them.
static void a_script_beside_a_settings_page() {
    CatRow *r = start("both", CAT_F_LUA);
    snprintf(data_page.id, sizeof data_page.id, "both");
    a_field(MOD_BOOL, "glow", "Glow", 1);
    lua_now.count = 1;
    ModView &m = lua_now.mods[0];
    snprintf(m.id, sizeof m.id, "both"), m.status = MOD_LOADED;
    snprintf(m.diagnostic, sizeof m.diagnostic, "Missed 3 events."), snprintf(m.ui_status, sizeof m.ui_status, "Three found.");
    const char *const missed = "Missed 3 events.", *const line = "Three found.", *const saved = menu_text(UI_MODS_SETTINGS_SAVED);
    open(), g_tab = TAB_SETTINGS, redraw();
    check(row_desc.count("mod:glow") && row_why["mod:glow"].empty(), "the row of its mod.json");
    check(times(missed) == 1 && times(line) == 1, "what its script missed, and the line it set, once each");
    check(y_of("THE ROWS") < y_of(missed) && y_of(missed) < y_of(line), "under the rows, as for a script without a page");
    snprintf(data_page.save_note, sizeof data_page.save_note, "%s", saved), data_page.note_kind = MOD_NOTE_SAVED, redraw();
    check(seen(line) && y_of(line) < y_of(saved), "Saved comes last, so they stay where they are");

    // the page came with an update, and the script that runs is still the one with rows of its own
    m.field_count = 1, m.fields[0].type = MOD_BOOL, snprintf(m.fields[0].id, sizeof m.fields[0].id, "loud"), snprintf(m.fields[0].label, sizeof m.fields[0].label, "Loud");
    snprintf(m.save_note, sizeof m.save_note, "%s", saved);
    lua_actions = 0, setting_set.clear(), redraw();
    check(!row_desc.count("mod:loud") && times(saved) == 1 && times(line) == 1, "nothing twice: the page's rows and notes stand");
    press_row = "mod:glow", frames(2);
    check(setting_set == "glow 0" && !lua_actions, "a press is the page's");
    m.field_count = 0, m.save_note[0] = 0;

    // an error: its reason is under Compatibility, and the page's rows need no script
    m.status = MOD_FAULTED, redraw();
    check(!seen(missed) && times(line) == 1 && row_desc.count("mod:glow") && row_why["mod:glow"].empty() && !says(menu_text(UI_CAT_LUA_STOPPED)), "stopped: its rows still change");
    // turned on, and only a start runs it
    m.status = MOD_DISABLED, m.at_start = 1, m.ui_status[0] = 0, r->applies = CAT_APPLIES_RESTART, redraw();
    check(!seen(missed) && row_desc.count("mod:glow") && row_why["mod:glow"].empty(), "it waits for a restart: no note of a script that doesn't run");
    lua_now.count = 0, redraw();
    check(row_desc.count("mod:glow") && !seen(missed), "no script this run");
    // off
    lua_now.count = 1, m.at_start = 0, r->on = 0, gen++, redraw();
    check(!row_why["mod:glow"].empty() && !seen(missed), "off: greyed, without notes");
    m.status = MOD_LOADED, snprintf(m.ui_status, sizeof m.ui_status, "%s", line), redraw();
    check(!row_why["mod:glow"].empty() && !seen(missed) && times(line) == 1, "off, and its script runs until the restart: its line stands, as for a script without a page");

    // a page that can't be used takes the rows, not the script's words
    r->on = 1;
    has_data_page = -1, r->setting_count = 0, data_page.note_kind = 0, snprintf(data_page.diagnostic, sizeof data_page.diagnostic, "a bad field"), gen++, redraw();
    check(seen("a bad field") && times(missed) == 1 && times(line) == 1, "a refused page: the reason, and the script's notes");
}

// A mod in parts: X on a part's row switches that part, anywhere else the whole mod, and every word says which.
static void part_here(const char *key, const char *label) {
    CatSetting &s = parts[part_count++];
    s = CatSetting{};
    snprintf(s.key, sizeof s.key, "%s", key), snprintf(s.label, sizeof s.label, "%s", label), snprintf(s.desc, sizeof s.desc, "One part of it.");
    snprintf(s.stored, sizeof s.stored, "b:1");
    rows[0].setting_count = part_count, gen++;
}
static CatRow *in_two_parts() {
    CatRow *r = start("kit", CAT_F_DATA | CAT_F_PARTS | CAT_F_REMOVABLE);
    part_count = 0, part_set.clear(), removed = "", toggles = 0;
    part_here("probe", "Probe"), part_here("loot", "Loot");
    open();
    return r;
}
static void take(const char *id) { press_row = id, frames(3); }
static void x_is_the_parts() {
    CatRow *r = in_two_parts();
    check(seen("Parts") && !seen("Settings (2)") && !seen("settings on this page"), "the tab is Parts, and they are no settings");
    check(seen("Whole mod on/off") && seen("Whole mod: On") && !seen("Part on/off"), "away from the parts: the whole mod");
    press(ImGuiKey_GamepadFaceUp);
    check(toggles == 1 && part_set.empty(), "X there");
    press(ImGuiKey_GamepadR2);
    check(g_tab == TAB_SETTINGS && !strcmp(g_part.key, "probe") && seen("Part on/off") && !seen("Whole mod on/off") && seen("Whole mod: On"), "on a part's row");
    press(ImGuiKey_GamepadFaceUp);
    check(toggles == 1 && part_set == "probe 0", "X switches that part");
    press(DOWN), press(ImGuiKey_Space);
    check(toggles == 1 && part_set == "loot 0", "Space the next one");
    press(UP), part_set.clear();
    check(g_at == AT_BODY && !strcmp(g_part.key, "probe"), "back on the first row");
    press(UP);
    check(g_at == AT_TABS && seen("Whole mod on/off"), "UP from it: the tabs");
    press(ImGuiKey_GamepadFaceUp);
    check(toggles == 2 && part_set.empty(), "where X is the whole mod's again");
    press(DOWN);
    check(g_at == AT_BODY && !strcmp(g_part.key, "probe"), "DOWN: the first row");
    take("part:loot");
    check(part_set == "loot 0", "a press of the row itself");
    snprintf(parts[1].stored, sizeof parts[1].stored, "b:0"), snprintf(parts[1].held_by, sizeof parts[1].held_by, "probe"), part_set.clear(), gen++, redraw();
    check(row_why["part:loot"] == "Already in Probe, which is on." && row_why["part:probe"].empty(), "a part the other one holds: greyed, and by which");
    press(DOWN), press(ImGuiKey_GamepadFaceUp);
    check(!strcmp(g_part.key, "loot") && part_set.empty() && toggles == 2 && !seen("Part on/off"), "X does nothing there");
    check(seen("turns on every part"), "what the whole mod's switch does");
    r->on = 0, gen++, redraw();
    check(seen("Whole mod: Off") && seen("This switch is for every part at once"), "off: the bar's line doesn't give X to the whole mod");
    r->on = 1, parts[0].whole = 1, gen++, redraw();
    check(seen("turns on Probe") && !seen("turns on every part"), "one that holds the others goes on alone");
    rows[0].scope = CAT_SCOPE_SAVE, gen++, redraw();
    check(seen(menu_text(UI_CAT_PAGE_FORGET)) && seen("Remove a part"), "the buttons of the Settings tab stay under the parts");
    start("plain", CAT_F_DATA), part_count = 0;
    open();
    check(!seen("Whole mod") && !seen("Parts"), "a mod without parts says it as ever");
}
static CatOwnFile &part_file(int state, const char *key, const char *name, const char *desc, const char *file, uint64_t size, const char *page) {
    own_file(state, name, 0);
    CatOwnFile &f = own.file[own.n - 1];
    f.size = size;
    snprintf(f.key, sizeof f.key, "%s", key), snprintf(f.desc, sizeof f.desc, "%s", desc);
    snprintf(f.file, sizeof f.file, "%s", file), snprintf(f.page, sizeof f.page, "%s", page);
    return f;
}
// A mod in parts: what each part does, its file and its own page, before and after some of it is here.
static void parts_to_download() {
    CatRow *r = start("kit", CAT_F_AVAILABLE | CAT_F_MANUAL);
    r->on = 0, snprintf(r->homepage, sizeof r->homepage, "https://example.org/m");
    own = CatOwn{};
    part_file(CAT_OWN_NOT, "probe", "Probe", "Holds 100%s more.", "probe kit-1.rar", 3946, "https://example.org/m?file=2");
    part_file(CAT_OWN_NOT, "loot", "Loot", "", "", 5 << 20, "");
    open();
    check(seen("Parts") && seen("probe kit-1.rar") && seen("4 KB") && !seen("0.0 MB") && says("the Parts tab"), "the Overview: the file's name and size, and where the rest is");
    g_tab = TAB_SETTINGS, g_focus_new = true, redraw();
    check(says("a download of its own from example.org"), "how it is done");
    check(row_desc["get:probe"].find("Holds 100%s more.") == 0 && row_desc["get:probe"].find("File: \"probe kit-1.rar\" (4 KB)") != std::string::npos, "a part's own description, file and size");
    check(row_desc["get:loot"].find("File size: 5.0 MB") == 0, "one without a description or a file name: its size");
    check(!seen("Remove a part") && !row_desc.count("part:probe"), "nothing to switch or remove yet");
    urls = 0, take("get:probe");
    check(urls == 1 && url == "https://example.org/m?file=2", "the part's own page");
    check(seen("Opened in your browser") && seen("https://example.org/m?file=2"), "the bar names that address");
    press(ImGuiKey_GamepadFaceUp);
    check(clip == "https://example.org/m?file=2", "which is the one Copy link copies");
    take("get:loot");
    check(urls == 2 && url == "https://example.org/m" && seen("https://example.org/m") && !seen("file=2"), "a part without a page: the mod's");
    own.file[0].state = CAT_OWN_FOUND, own.found = 1, own.missing = 1, urls = 0;
    take("get:probe");
    check(urls == 1 && seen("Install") && seen("https://example.org/m?file=2"), "one was found: said beside Install too");
    check(row_desc["get:probe"].find("Found in Downloads") != std::string::npos && row_desc["get:loot"].find("Found in") == std::string::npos, "and its row says it is here");
    open();
    check(!seen("file=2"), "gone with the page");

    r = start("kit", CAT_F_DATA | CAT_F_REMOVABLE | CAT_F_UPDATE_PAGE);   // here in one piece, and the library's newer version comes in parts
    r->setting_count = 1, has_data_page = 1;
    memset(&data_page, 0, sizeof data_page);
    data_page.field_count = 1, data_page.fields[0].type = MOD_BOOL;
    snprintf(data_page.id, sizeof data_page.id, "kit"), snprintf(data_page.fields[0].id, sizeof data_page.fields[0].id, "mine");
    open();
    check(!says("the Parts tab"), "a mod here in one piece has no Parts tab to name");
    g_tab = TAB_SETTINGS, g_focus_new = true, redraw();
    check(row_desc.count("mod:mine") && !row_desc.count("get:probe") && !seen("Parts to download"), "it keeps its own settings");

    r = start("kit", CAT_F_PARTS | CAT_F_REMOVABLE);
    snprintf(r->homepage, sizeof r->homepage, "https://example.org/m");
    own = CatOwn{}, part_count = 0;
    part_file(CAT_OWN_HERE, "probe", "Probe", "Holds more.", "p.rar", 1, "https://example.org/1");
    part_file(CAT_OWN_OLD, "loot", "Loot", "Finds more.", "l.rar", 1, "https://example.org/2");
    part_here("probe", "Probe"), part_here("loot", "Loot"), part_here("own", "My own");
    open(), g_tab = TAB_SETTINGS, g_focus_new = true, redraw();
    check(row_desc["part:probe"] == "Holds more." && row_desc["part:own"] == "One part of it.", "here: the library's description, else the plain line");
    check(!row_desc.count("get:probe") && row_desc.count("get:loot"), "only what is on the page is offered");
    own = CatOwn{}, redraw();
    check(row_desc["part:probe"] == "One part of it." && !seen("Parts to download") && row_desc.count("rm:probe"), "no library: the switches and Remove work as ever");
    part_count = 0;
}

static void one_part_is_removed() {
    CatRow *r = in_two_parts();
    press(ImGuiKey_GamepadR2);
    take("rm:probe");
    check(seen("Remove Probe?") && !seen("Remove The Mod?") && says("the other parts stay as they are"), "it asks about the part alone");
    press(DOWN), press(UP), press(A);
    check(removed.empty() && !seen("Remove Probe?") && part_set.empty(), "it starts on Cancel, and the rows have no part of the press");
    take("rm:probe"), press(ImGuiKey_GamepadFaceRight);
    check(removed.empty() && !seen("Remove Probe?") && g_row >= 0, "B cancels too, on the page");
    row_count = 2, rows[1] = *r, rows[1].flags = CAT_F_DATA, rows[1].setting_count = 0, rows[1].need_count = 1;
    snprintf(rows[1].id, sizeof rows[1].id, "lamp"), snprintf(rows[1].name, sizeof rows[1].name, "Lamp");
    CatDep &d = rows[1].needs[0];
    snprintf(d.id, sizeof d.id, "kit.probe"), snprintf(d.entry, sizeof d.entry, "kit"), snprintf(d.part, sizeof d.part, "probe"), gen++;
    take("rm:probe"), frames(3);
    check(seen("Lamp needs it"), "who needs that part");
    part_saves = 3, saves = 5, gen++, frames(3);
    check(seen("3 of your saves need it") && !seen("5 of your saves"), "and that part's saves");
    press(RIGHT), press(A);
    check(removed == "part probe", "yes: that part");
    removed = "", take("rm:loot"), frames(3);
    check(seen("Remove Loot?") && !seen("Lamp needs it") && !seen("of your saves"), "nobody needs the other one, no save either");
    saves = part_saves = 0;
    row_count = 1, part_count = rows[0].setting_count = 1, gen++, focus_first = 0, frames(3);
    check(!seen("Remove Loot?") && focus_first == 1, "the part went meanwhile: so does the question, and the cursor has a row");
    redraw();
    check(row_desc["rm:probe"].find("the whole mod") != std::string::npos, "the last part's row says what goes");
    take("rm:probe");
    check(seen("Remove The Mod?"), "the last part is the mod: its question");
    press(RIGHT), press(A);
    check(removed == "kit", "and its removal");
    part_here("loot", "Loot"), take("rm:loot"), press(ImGuiKey_GamepadFaceRight), hold(ImGuiKey_GamepadFaceLeft, 45);
    check(seen("Remove The Mod?"), "Y is the whole mod's after a part's question");
    press(ImGuiKey_GamepadFaceRight);
    busy = true, busy_with = "Fog Lamps", redraw();
    check(row_why["rm:loot"].find("busy with Fog Lamps") != std::string::npos, "the library works: greyed, with the reason");
    busy = false, busy_with = "", part_count = 0;
}
// Remove asked for from the Settings tab: its keys are the question's, not the rows' behind it.
static void remove_over_the_settings() {
    start("held", CAT_F_DATA | CAT_F_REMOVABLE);
    snprintf(data_page.id, sizeof data_page.id, "held");
    a_field(MOD_BOOL, "glow", "Glow", 1), a_field(MOD_BOOL, "hum", "Hum", 1);
    open(), press(ImGuiKey_GamepadR2);
    const ImGuiID on = GImGui->NavId;
    hold(Y, 45);
    check(seen("Remove The Mod?") && catalog_page_holds_keys(), "asked, and LB / RB don't leave it");
    press(DOWN), press(RIGHT), press(LEFT);
    check(seen("Remove The Mod?") && GImGui->NavId == on, "the cursor behind it stays where it was");
    press(A);
    check(!seen("Remove The Mod?") && g_tab == TAB_SETTINGS && g_at == AT_BODY && !catalog_page_holds_keys(), "Cancel: back among the settings");
    press(DOWN);
    check(GImGui->NavId != on, "where the D-pad is theirs again");
}

// "Forget this save's data": only where there is some, and only after the question, which starts on No.
static void forgetting_asks_first() {
    CatRow *r = start("keeps", CAT_F_DATA);
    forgotten = 0;
    open(), g_tab = TAB_SETTINGS, frames(70);
    check(!seen(menu_text(UI_CAT_PAGE_FORGET)), "a mod that keeps nothing: no button");
    r->scope = CAT_SCOPE_SAVE, gen++, frames(3);
    check(seen(menu_text(UI_CAT_PAGE_FORGET)) && seen(menu_text(UI_CAT_PAGE_FORGET_NONE)), "nothing in this save yet: it says so");
    kept_entries = 3, frames(70);
    check(!seen(menu_text(UI_CAT_PAGE_FORGET_NONE)), "some");
    press(UP), press(DOWN), press(A), frames(3);
    check(popup_open() && seen(menu_text(UI_CAT_PAGE_FORGET_YES)) && !forgotten, "DOWN from the tabs is on it; it asks");
    press(A);
    check(!popup_open() && !forgotten, "the cursor starts on No");
    press(A), frames(3), press(ImGuiKey_GamepadFaceRight);
    check(!popup_open() && !forgotten && g_row >= 0, "B is No, on the page");
    press(A), frames(3), press(UP), press(A);
    check(forgotten == 1 && !popup_open() && says("3") && forgot_id == "keeps", "yes: gone, and how much");
    kept_entries = 1, save_needs_it = 1, frames(70), press(A), frames(3);
    check(!popup_open() && seen(menu_text(UI_CAT_SN_FORGET)), "a save that needs the mod keeps its data: greyed, with the reason");
    save_needs_it = 0;
    state_id = "author.keeps", kept_entries = 2, gen++, frames(70);
    press(A), frames(3), press(UP), press(A);
    check(forgotten == 2 && forgot_id == "author.keeps", "the save has it under the id in its mod.json, not its folder's name");
    state_id.clear();
}

// On, while the game makes the library of its .wasm: neither in use nor fine, and nothing is wrong.
static void it_is_being_made_ready() {
    CatRow *r = start("made", CAT_F_LUA | CAT_F_REMOVABLE);
    snprintf(r->version, sizeof r->version, "2.1");
    r->making = 1, snprintf(r->fyi, sizeof r->fyi, "%s", menu_text(UI_MODS_BUILDING));
    open();
    check(seen(menu_text(UI_CAT_P_MAKING)) && seen(menu_text(UI_CAT_P_MAKING_LINE)) && says(menu_text(UI_MODS_BUILDING)), "the bar and Compatibility say it");
    check(!seen(menu_text(UI_CAT_PAGE_HEALTH_OK)) && !seen(menu_text(UI_CAT_PAGE_HEALTH_NOTE)), "neither that it is fine nor that something is wrong");
    check(kit::health_dot(*r) == kit::kDim, "a gray dot");
    g_tab = TAB_CHANGELOG, frames(3);
    check(!seen("Active") && seen("Installed"), "not in use yet");
    r->making = 0, r->fyi[0] = 0, gen++, frames(3);
    check(!seen(menu_text(UI_CAT_P_MAKING)) && seen("Active") && seen(menu_text(UI_CAT_PAGE_HEALTH_OK)), "made: in use");
    check(kit::health_dot(*r) == kit::kHealthOk, "a green dot");
}

// Two mods that set the same thing: what, who wins, and the button that accepts it, in the pad's reach without settings.
static void a_clash_is_accepted() {
    CatRow *r = start("late", CAT_F_DATA);
    r->unsure = CAT_UNSURE_CHECKING;
    open();
    check(seen(menu_text(UI_CAT_QUEUE_CHECKING)) && !seen(menu_text(UI_CAT_PAGE_HEALTH_OK)), "not told yet: it doesn't say it is fine");
    r->unsure = CAT_UNSURE_NO, gen++, frames(3);
    check(seen(menu_text(UI_CAT_PAGE_HEALTH_OK)), "told");
    snprintf(clash.setting, sizeof clash.setting, "Probe prices"), snprintf(clash.winner_name, sizeof clash.winner_name, "Rich"), snprintf(clash.other_name, sizeof clash.other_name, "Rich");
    g_tab = TAB_SETTINGS, frames(70);
    check(says("Probe prices") && says("let Rich win"), "what clashes, and the button");
    open(), press(ImGuiKey_GamepadR2);
    check(g_tab == TAB_SETTINGS && GImGui->NavCursorVisible && seen("Choose"), "RT to the tab is on the button");
    press(UP), press(DOWN);
    check(GImGui->NavCursorVisible && seen("Choose"), "DOWN from the tabs is on the button");
    press(A);
    check(accepted == 1 && seen(menu_text(UI_CAT_CLASH_UNDO)), "A accepts it");
    check(GImGui->NavCursorVisible && seen("Choose"), "the cursor is on the button in its place");
    press(A);
    check(accepted == 0 && GImGui->NavCursorVisible, "A again: Undo");
    press(UP);
    check(g_at == AT_TABS, "UP: the tabs");
    memset(&clash, 0, sizeof clash);

    // nothing to stand on, then the tabs: a button that appears takes no cursor
    g_at = AT_BODY, frames(70), press(UP), press(DOWN), press(UP);
    snprintf(clash.setting, sizeof clash.setting, "Probe prices"), frames(70);
    check(g_at != AT_TABS || !GImGui->NavCursorVisible, "one that appears later leaves the cursor on the tabs");
    memset(&clash, 0, sizeof clash);
}

// Cheats: achievements count as Casual while it is on.
static void cheats_count_as_casual() {
    CatRow *r = start("easy", CAT_F_DATA);
    open();
    check(!seen("Casual"), "no other mod says it");
    r->category = CAT_CATEGORY_CHEATS, gen++, frames(3);
    check(says(menu_text(UI_CAT_P_CASUAL)), "a mod of Cheats does");
}

// The left stick scrolls a document, the right one is the right pane's: pictures and scroll, on every tab; R3 the picture large.
static void the_sticks() {
    CatRow *r = start("sticks", CAT_F_DATA);
    r->shot_count = 3;
    for (int i = 0; i < 3; i++) snprintf(r->shots[i], sizeof r->shots[i], "%d.jpg", i), pictures[r->shots[i]] = 1000;
    std::string names, groups;
    for (int i = 0; i < CAT_CREDIT_NAMES; i++) names += (i ? ", \"Name " : "\"Name ") + std::to_string(i) + "\"";
    for (int i = 0; i < CAT_CREDIT_GROUPS; i++) groups += (i ? ", {\"group\": \"Group " : "{\"group\": \"Group ") + std::to_string(i) + "\", \"names\": [" + names + "]}";
    card = "{\"credits\": [" + groups + "]}";   // more than the tab holds
    height = 420;
    open(), g_tab = TAB_CREDITS, frames(3);
    left_stick_y = -0.5f, frames(8);
    const float half = body_y();
    left_stick_y = -1, frames(8);
    check(half > 50 && body_y() - half > half * 1.5f, "the left stick scrolls the text by how far it is pushed");
    left_stick_dir = 1, left_stick_y = 0, frames(2);
    const float was = body_y();
    press(DOWN);
    check(body_y() == was && g_scroll_to < 0, "its D-pad direction jumps nowhere");
    left_stick_dir = 0, press(DOWN), frames(60);
    check(body_y() > was, "the D-pad's own does");
    const int slots = gallery_slots(r);
    g_shot = 0, stick(ImGuiKey_GamepadRStickRight, stick_at(0.48f), 10);
    check(g_shot == 0, "the right stick pushed less than half: nothing");
    stick(ImGuiKey_GamepadRStickRight, stick_at(0.52f), 10);
    check(g_shot == 1, "half: a picture");
    g_shot = 0, stick(ImGuiKey_GamepadRStickRight, 1, 10);
    check(g_shot == 1 && !g_right, "the right stick: one picture a push, from the text");
    stick(ImGuiKey_GamepadRStickRight, 1, 75);
    check(g_shot > 1 && g_shot <= 3 && g_shot < slots, "held, slowly on");
    stick(ImGuiKey_GamepadRStickRight, 1, 300);
    check(g_shot == slots - 1, "to the last one");
    g_tab = TAB_CHANGELOG, frames(3), stick(ImGuiKey_GamepadRStickLeft, 1, 10);
    check(g_shot == slots - 2 && seen("Pictures") && seen("Enlarge"), "on the Versions tab too, and the footer says so");
    press(ImGuiKey_GamepadR3);
    check(popup_open(), "R3: large");
    const int at = g_shot;
    stick(ImGuiKey_GamepadRStickLeft, 1, 10);
    check(g_shot == at - 1, "the right stick steps there too");
    press(ImGuiKey_GamepadR3);
    check(!popup_open(), "R3 closes it");
    ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadL3, true), press(ImGuiKey_GamepadR3), ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadL3, false), frames(3);
    check(!popup_open(), "both sticks pressed is not it");
    g_tab = TAB_OVERVIEW, frames(3), press(ImGuiKey_RightArrow), press(ImGuiKey_Enter);
    check(popup_open(), "Enter on the picture: large, by the keyboard");
    press(ImGuiKey_Escape);
    check(!popup_open() && g_right && g_right_item == 0, "Esc closes it, and the cursor is on the picture again");
    press(A);
    check(popup_open(), "A: large again");
    press(ImGuiKey_GamepadFaceRight);
    check(!popup_open() && g_right && g_right_item == 0, "so does B");
    press(ImGuiKey_GamepadFaceRight);
    check(!g_right, "B once more leaves the pane");
    press(RIGHT), press(ImGuiKey_Enter);
    press(ImGuiKey_Escape);
    check(!popup_open() && g_row >= 0, "Esc closes it");
    height = 2000;
}

static CatRow *tutorial_mod(int on) {
    CatRow *r = start("teach", CAT_F_DATA | CAT_F_BUILTIN | CAT_F_TUTORIAL);
    r->on = on;
    tut_title = "How to teach", tut_text = {"The first page.\nIts second line.", "Press \001 or [ST:icon p1=pls ] to go[XX:gone ] on.", "The last page."};
    tut_picture = {"tutorial/1.jpg", "tutorial/2.jpg", ""};
    pictures = {{"tutorial/1.jpg", 1000}, {"tutorial/2.jpg", 1000}}, ahead.clear(), bad_picture.clear();
    open();
    return r;
}
static bool box_open() { return popup_open() && seen("How to teach"); }

static void show_me_how() {
    height = 800, ImGui::GetIO().DisplaySize = ImVec2(1280, 800);
    for (int on : {0, 1}) {
        tutorial_mod(on);
        const int reads = tut_reads;
        check(seen("Show me how") && !popup_open(), on ? "on: the key" : "off: the key");
        press(Y);
        check(box_open() && says("The first page. Its second line.") && in_view("second") && seen("1 of 3"), on ? "on: Y opens it on the first page" : "off: Y opens it on the first page");
        check(y_of("second") > y_of("first") + 5, "the author's own lines");
        check(asked.count("tutorial/1.jpg") && ahead.count("tutorial/2.jpg") && !seen("No picture"), "its picture, and the next one ahead of time");
        press(LEFT);
        check(box_open() && seen("1 of 3"), "nothing is before the first");
        press(RIGHT);
        check(seen("2 of 3") && !seen("first") && seen("Press") && !seen("[ST") && !seen("[XX") && !seen("gone"), "RIGHT turns the page; no tag of the game's is left in the text");
        check(times("A") >= 1 && find_text("+") && find_text("+")->text == "+", "the buttons are marks in the line");
        check(glyph_source == GLYPH_SOURCE_PAD, "a pad's");
        press(ImGuiKey_GamepadR1);
        check(seen("3 of 3") && says("The last page.") && seen("No picture"), "RB too; a page without a picture says so");
        press(RIGHT), press(ImGuiKey_GamepadR1);
        check(box_open() && seen("3 of 3"), "nothing is after the last");
        press(ImGuiKey_GamepadL1);
        check(seen("2 of 3"), "LB: back");
        frames(30);
        check(sheets_asked, "the button pictures were asked for");
        check(tut_reads == reads + 1, "the folder is read once, not while it is drawn");
        press(ImGuiKey_GamepadFaceRight);
        check(!popup_open() && g_row >= 0 && g_tab == TAB_OVERVIEW, "B closes it, and only it");
        asked.clear(), ahead.clear(), frames(5);
        check(!asked.count("tutorial/2.jpg") && ahead.empty(), "its pictures are no longer asked for");
        press(Y);
        check(box_open() && seen("1 of 3"), "again: from the first page");
        press(A), press(A);
        check(seen("3 of 3"), "A goes on");
        press(A);
        check(!popup_open(), "and closes after the last");
    }

    // the keyboard and the mouse
    press(ImGuiKey_H);
    check(box_open(), "H opens it");
    press(ImGuiKey_RightArrow), press(ImGuiKey_E);
    check(seen("3 of 3"), "the arrow keys and E");
    press(ImGuiKey_LeftArrow), press(ImGuiKey_Q);
    check(seen("1 of 3"), "and back");
    const Drawn *count = find_text("1 of 3");
    click(640 + 200, count ? count->y + 200 : 0);
    check(seen("2 of 3"), "a click on the picture's right side: on");
    click(640 - 200, 300);
    check(seen("1 of 3"), "on its left: back");
    click(640 - 200, 300);
    check(box_open() && seen("1 of 3"), "nothing there on the first page");
    click(5, 5);
    check(!popup_open() && g_row >= 0, "a click outside closes it");
    press(ImGuiKey_H), press(ImGuiKey_Escape);
    check(!popup_open() && g_row >= 0, "Esc closes it");
    g_tab = TAB_CREDITS, frames(3), press(Y);
    check(box_open(), "Y, from another tab");
    press(ImGuiKey_GamepadFaceRight);
    check(!popup_open() && g_tab == TAB_CREDITS, "and back to it");

    g_tab = TAB_SETTINGS, g_at = AT_BODY, g_focus_new = g_focus_btn = true, frames(4);
    check(GImGui->NavCursorVisible && seen("Choose") && times("Show me how") >= 2, "the Settings tab has a button for it, with the cursor on it");
    press(A);
    check(box_open(), "A on it");
    press(ImGuiKey_GamepadFaceRight);
    check(!popup_open() && g_tab == TAB_SETTINGS, "and back to it");

    // what a folder can get wrong
    tutorial_mod(0);
    pictures.erase("tutorial/1.jpg"), press(Y);
    check(box_open() && seen("No picture") && says("The first page."), "a missing picture: its text still shows");
    press(ImGuiKey_GamepadFaceRight);
    tutorial_mod(0), bad_picture = "tutorial/1.jpg", press(Y);
    check(box_open() && seen("No picture"), "one that can't be read");
    press(ImGuiKey_GamepadFaceRight);
    tutorial_mod(0), tut_title.clear(), tut_text[0] = std::string(2000, 'w') + "\n[ST:icon p1=", press(Y);
    check(popup_open() && seen("The Mod") && seen("1 of 3") && in_view("Close"), "no title: the mod's name; a text far too long leaves the rest where it is");
    press(ImGuiKey_GamepadFaceRight);
    tutorial_mod(0), tut_text.clear(), press(Y);
    check(!popup_open() && says("Its tutorial can't be read"), "no page at all: a line says so");
    CatRow *r = tutorial_mod(0);
    r->flags &= ~(unsigned)CAT_F_TUTORIAL, gen++, frames(3);
    check(!seen("Show me how"), "a mod without a tutorial: no word of it");
    press(ImGuiKey_H);
    check(!popup_open(), "and no key");
    height = 2000, ImGui::GetIO().DisplaySize = ImVec2(1280, 2000);
    ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
}

static void text_of_one_language() {
    start("mod", 0);
    one_language = 0, asked_folders = 0;
    open();
    check(!seen("only Japanese") && asked_folders == 1, "a mod without text: no word of a language, its folder read once");
    one_language = 2, card = "{}", gen++;
    frames(9);
    check(seen("only Japanese") && asked_folders == 2, "text of another language than the game's: said, and read once more as its mod.json changes");
    start("other", CAT_F_AVAILABLE);
    open();
    check(!seen("only Japanese") && asked_folders == 2, "a mod that isn't here has no folder to read");
    one_language = 0;
}

static void made_for_an_older_game() {
    start("mod", 0);
    tables_asked = tables_known = 0, tables.tables = 2;
    open();
    check(!seen("older version line") && tables_asked == 1, "nothing is said while the tables are read, and they are asked for once");
    tables_known = 1, frames(9);
    check(seen("older version line 0") && seen("older version line 1") && tables_asked == 1, "then what they lack");
    check(seen("No problems found"), "which is no problem");
    gen++, frames(9);
    check(tables_asked == 2, "asked for again as the mods change");
    start("other", CAT_F_AVAILABLE);
    open();
    check(!seen("older version line") && tables_asked == 2, "a mod that isn't here has no tables to read");
    tables.tables = 0;
}

static void footer_keeps_back() {
    CatRow *r = start("long", CAT_F_DATA);
    snprintf(r->author, sizeof r->author, "An Author With Quite A Long Name Indeed");
    rows[1] = *r, snprintf(rows[1].id, sizeof rows[1].id, "second"), row_count = 2;
    width = 1280;
    open();
    check(seen("Back") && seen("More by An Author"), "room for all: every hint shows");
    int all = 0, before = 0;
    for (width = 1280; width >= 120; width -= 40) {
        frames(2);
        const Drawn *back = NULL, *first = NULL;
        int n = 0;
        for (const Drawn &d : drawn)
            if (d.y > height - 40) {
                if (d.text == "Back") back = &d;
                if (d.text == "Tabs" || d.text == menu_text(UI_CAT_P_HINT_TABS)) first = &d;
                n++;
            }
        check(back && back->x + ImGui::CalcTextSize("Back").x <= width, "Back is always inside the window");
        if (!all) all = before = n;
        check(n <= before, "narrower never shows more");
        if (n < all && n > 4) check(!seen("More by An Author"), "the long, least needed one goes first");
        if (n > 4) check(first != NULL, "the first ones stay longest");
        before = n;
    }
    check(before < all, "some gave way");
    width = 1280;
}

int main(void) {
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 2000), io.DeltaTime = 1.0f / 60, io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    io.Fonts->Build();
    a_tag_lasts_the_visit();
    pictures_past_a_limit();
    author_notes();
    nothing_is_said_of_what_is_missing();
    credits_and_links();
    chips_say_where_it_is_from();
    the_switch_has_its_line();
    what_the_game_makes();
    a_refusal_is_a_line();
    the_right_pane_is_in_reach();
    who_needs_it_is_no_line();
    a_need_leads_to_its_page();
    the_status_line();
    the_pane_scrolls_gradually();
    a_long_state_takes_two_rows();
    a_need_on_its_way();
    remove_names_who_needs_it();
    remove_is_held();
    a_narrow_bar_shortens_remove();
    a_mod_from_another_site();
    a_late_page_waits_for_space();
    files_that_were_found();
    a_mod_from_its_own_page_names_it();
    an_install_from_the_page();
    an_update_from_the_page();
    the_version_before();
    performance_only_when_measured();
    the_version_that_is_here();
    a_changelog_by_version();
    a_changelog_in_the_menu_language();
    a_language_change_is_no_news();
    versions_without_a_named_one();
    files_read_when_they_change();
    sections_of_a_readme();
    works_with_cards();
    works_with_in_the_changelog();
    wide_tables();
    a_long_readme_in_two_parts();
    the_saves_that_need_it();
    a_button_over_the_page();
    a_box_over_the_page();
    the_cursor_goes_everywhere();
    its_page_opens();
    the_settings_tab();
    a_lua_mods_settings();
    a_script_beside_a_settings_page();
    x_is_the_parts();
    parts_to_download();
    one_part_is_removed();
    remove_over_the_settings();
    forgetting_asks_first();
    it_is_being_made_ready();
    a_clash_is_accepted();
    cheats_count_as_casual();
    the_sticks();
    show_me_how();
    text_of_one_language();
    made_for_an_older_game();
    footer_keeps_back();
    ImGui::DestroyContext();
    if (!failures) printf("ok %d\n", checks);
    else printf("%d of %d checks failed\n", failures, checks);
    return failures;
}
