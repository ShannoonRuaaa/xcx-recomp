// The mod catalog's window (runtime/ui/catalog_window.cpp, catalog_kit.cpp) drawn headless by ImGui on made-up rows and
// driven with a pad's buttons, the mouse and keys, for tests/mod_catalog_grid_test.py. What is on screen is read from the
// texts ImGui draws (the test builds imgui_draw.cpp with a call of ui_spy in ImDrawList::AddText). Prints "ok <n>" or a
// "FAIL <check>" per failure.
#include "../runtime/ui/catalog_window.cpp"
#include "../runtime/ui/menu_nav.h"

#include <map>
#include <string>
#include <vector>

#include "mod_catalog_own_stub.h"

extern "C" {
#include "mod_catalog_news.h"
}

// ---- what ImGui drew in the last frame
struct Drawn { std::string text; float x, y; };
static std::vector<Drawn> drawn;
extern "C" void ui_spy(const char *b, const char *e, float x, float y) {
    drawn.push_back({e ? std::string(b, e) : std::string(b), x, y});
}
static const Drawn *find_text(const char *t) {
    for (const Drawn &d : drawn)
        if (d.text.find(t) != std::string::npos) return &d;
    return NULL;
}
static bool seen(const char *t) { return find_text(t) != NULL; }
static int words(const char *t) {   // the texts that are this and nothing more
    int n = 0;
    for (const Drawn &d : drawn) n += d.text == t;
    return n;
}
static int times(const char *t) {
    int n = 0;
    for (const Drawn &d : drawn) n += d.text.find(t) != std::string::npos;
    return n;
}

// ---- F1 > Game's rows: only its notices
static std::string moved_rows, moved_press, moved_focus;
void opt_focus_key(const char *key) { moved_focus = key; }
bool opt_moved(const char *id, const char *name, const char *where, const char *desc) {
    moved_rows += std::string(name) + ": " + where + "\n";
    if (!strstr(desc, name)) moved_rows += "(its text doesn't name it)\n";
    return moved_press == id ? moved_press.clear(), true : false;
}

// ---- the rows and the rest of the game, made up
static CatRow rows[24];
static CatSetting sets[2];
static int row_count, set_count, set_on_calls, installs_asked, seen_calls, missing_ours;
static uint64_t gen = 1;
static int installs;                  // asked for, and the last one
static std::string last_install;
static std::string refuse_id;          // turning this mod is refused, for the library's reason (none known: 0), read once
static int refuse_why, refusal;
static const char *clashes[2];         // turning anything on turns these off, asked first
static int room;                       // so many mods at most are on, 0: no limit
static std::string calls;              // what was switched, in order: +id, -id
static const char *needs_too;          // turning anything off turns this mod off too, asked first
static std::string entry_text;         // what the menu's text entry answers with
static int entry_answer, entries;
extern "C" {
void cat_refresh(void) {}
static int watched;
int cat_rows_clash(int, int) { return 0; }
void cat_collection_notes_watch(void) { watched++; }
int cat_collection_count(void) { return 0; }
const CatCollection *cat_collection(int) { return NULL; }
void cat_collection_notes_add(const CatCollection *, const char (*)[CAT_ID], int) {}
void cat_id_list_add(CatIdList *, const char *) {}
void cat_source_install(void) { installs_asked++; }
void cat_showing(void) {}
uint64_t cat_generation(void) { return gen; }
int cat_count(void) { return row_count; }
const CatRow *cat_row(int i) { return i >= 0 && i < row_count ? &rows[i] : NULL; }
int cat_find(const char *id) {
    for (int i = 0; i < row_count; i++)
        if (!strcmp(rows[i].id, id)) return i;
    return -1;
}
int cat_setting_count(void) { return set_count; }
const CatSetting *cat_setting(int i) { return i >= 0 && i < set_count ? &sets[i] : NULL; }
int cat_picture_path(int, const char *, char *, size_t) { return 0; }
const char *cat_source_name(int s) { return s == CAT_SRC_NEXUS ? "Nexus Mods" : s == CAT_SRC_GAMEBANANA ? "GameBanana" : s == CAT_SRC_BUILTIN ? "Included" : "Imported"; }
int cat_plan_toggle(int row, int on, CatPlan *p) {   // everything it needs that is off
    memset(p, 0, sizeof *p);
    if (!on) {
        if (needs_too) p->turn_off[p->turn_off_count++] = cat_find(needs_too);
        return p->turn_off_count;
    }
    const CatRow *r = &rows[row];
    for (int i = 0; i < r->need_count; i++) {
        const int k = cat_find(r->needs[i].id);
        if (k < 0 || (rows[k].flags & CAT_F_AVAILABLE)) snprintf(p->blocked, sizeof p->blocked, "Needs %s: not installed", r->needs[i].id);
        else if (!rows[k].on) p->turn_on[p->turn_on_count++] = k;
    }
    for (const char *c : clashes)
        if (c) p->turn_off[p->turn_off_count++] = cat_find(c);
    return p->blocked[0] || p->turn_on_count || p->turn_off_count;
}
int modlib_refusal(void) {
    const int why = refusal;
    refusal = 0;
    return why;
}
int cat_set_on(int row, int on) {
    set_on_calls++;
    if (refuse_id == rows[row].id) {
        if (refuse_why) refusal = refuse_why;
        return -1;
    }
    int ons = 0;
    for (int i = 0; i < row_count; i++) ons += rows[i].on;
    if (on && room && ons >= room) return refusal = MODLIB_WHY_LUA_LIMIT, -1;
    calls += (on ? " +" : " -") + std::string(rows[row].id);
    for (int i = 0; !on && i < set_count; i++)
        if (sets[i].row == row) snprintf(sets[i].stored, sizeof sets[i].stored, "b:0");
    rows[row].on = on, gen++;
    return 0;
}
int cat_set_on_part(int s, int on) {
    if (refuse_id == sets[s].key) return refusal = refuse_why, -1;
    calls += (on ? " +" : " -") + std::string(sets[s].key);
    snprintf(sets[s].stored, sizeof sets[s].stored, "b:%d", on);
    return rows[sets[s].row].on = on, gen++, 0;
}
// ---- the library, made up
static CatJob job;            // what it does, or how the last one ended, for the mod job_id
static std::string job_id, busy_with, opened, clip;
static int retries, open_works = 1, clip_works = 1, library = CAT_LIBRARY_OK;
static bool busy;
// ---- the library's installs, made up: a set runs until lib_ends says how it ended
static ModLibStatus lib;
static ModLibSetStatus set;
static std::string set_ids;
static int stops;
void modlib_status(ModLibStatus *s) { *s = lib; }
int modlib_install_set(const char (*ids)[65], int n) {   // as mod_library.c start(): not while a job runs
    if (lib.state != MODLIB_IDLE || busy) return 0;
    set_ids.clear();
    for (int i = 0; i < n; i++) set_ids += (i ? " " : "") + std::string(ids[i]);
    installs++, last_install = ids[n - 1], lib.state = MODLIB_WORKING, lib.done = lib.total = 0, lib.last_outcome = 0;
    snprintf(lib.job, sizeof lib.job, "%s", ids[0]);
    lib.job_kind = rows[cat_find(ids[0])].flags & CAT_F_UPDATE ? MODLIB_JOB_UPDATE : MODLIB_JOB_INSTALL;
    memset(&set, 0, sizeof set);
    set.state = MODLIB_SET_RUNNING, set.n = n, snprintf(set.id, sizeof set.id, "%s", ids[0]);
    return set.serial = installs;
}
void modlib_set_status(ModLibSetStatus *s) { *s = set, s->done = lib.done, s->total = lib.total; }
void modlib_stop(int) { stops++; }
int modlib_ask(ModLibAsk *) { return 0; }
int modlib_page(const char *, char *, size_t) { return 0; }
int modlib_requires(const char *, char *) { return 0; }
static std::map<std::string, std::string> news;   // what's new, by mod
int cat_news(int row, char *out, size_t cap) {
    const auto n = news.find(rows[row].id);
    return snprintf(out, cap, "%s", n == news.end() ? "" : n->second.c_str()) ? CAT_NEWS_HERE : CAT_NEWS_NONE;
}
void cat_news_again(void) {}
void cat_card_ini(CatRow *, const char *, size_t, CatWarn, void *) {}
int cat_card_json(CatRow *, const char *, size_t, const char *, CatWarn, void *) { return 0; }
void cat_range_words(const char *range, char *out, size_t cap) { snprintf(out, cap, "%s", range); }
int cat_version_matches(const char *v, const char *range) { return range[0] ? !strncmp(v, range, strlen(v)) : 1; }   // "" or the version itself
int cat_load_order_set(const char (*)[CAT_ID], int) { return 1; }
int cat_version_parse(const char *, unsigned v[3]) { return v[0] = v[1] = v[2] = 0; }
int64_t plat_disk_free(const char *) { return -1; }
int cat_plan_on(const int *row, int, CatPlan *p) {   // everything it needs that is off
    memset(p, 0, sizeof *p);
    const CatRow *r = &rows[*row];
    for (int i = 0; i < r->need_count; i++) {
        const int k = cat_find(r->needs[i].id);
        if (k < 0 || (rows[k].flags & CAT_F_AVAILABLE)) snprintf(p->blocked, sizeof p->blocked, "Needs %s: not installed", r->needs[i].id);
        else if (!rows[k].on) p->turn_on[p->turn_on_count++] = k;
    }
    return p->blocked[0] || p->turn_on_count;
}
int romfs_mods_priority(char (*)[65], int) { return 0; }
int cat_part_setting(const char *) { return -1; }   // no mod in parts here
void cat_dep_find_part(CatDep *, const CatRow *, int, const CatSetting *) {}
int cat_dep_row(const CatDep *d) { return cat_find(d->id); }
void cat_missing_need(const CatDep *d, char *name, size_t ncap, char *line, size_t lcap) {
    const int i = cat_find(d->id);
    snprintf(name, ncap, "%s", i >= 0 ? rows[i].name : d->id), snprintf(line, lcap, "not installed");
}
int cat_row_job(int row, CatJob *j) {
    memset(j, 0, sizeof *j), j->progress = -1;
    if (row < 0) return j->state;
    if (job_id == rows[row].id) *j = job;
    else if (lib.state == MODLIB_WORKING && !strcmp(lib.job, rows[row].id)) {
        j->state = lib.job_kind == MODLIB_JOB_UPDATE ? CAT_JOB_UPDATING : CAT_JOB_INSTALLING;
        if (lib.total) j->progress = (float)((double)lib.done / (double)lib.total);
    } else if (lib.last_outcome == MODLIB_DONE_FAILED && !strcmp(lib.last_id, rows[row].id)) {
        j->state = lib.last_reason == MODLIB_WHY_KEPT_YOURS ? CAT_JOB_LEFT : CAT_JOB_FAILED;
        cat_why_text(lib.last_reason, j->state, "", j->why, sizeof j->why);
    }
    return j->state;
}
void cat_row_site(const CatRow *r, char *out, size_t cap) {
    const char *h = strstr(r->homepage, "://");
    if (r->source == CAT_SRC_NEXUS) snprintf(out, cap, "Nexus Mods");
    else snprintf(out, cap, "%.*s", h ? (int)strcspn(h + 3, "/") : 0, h ? h + 3 : "");
}
int cat_library_state(void) { return library; }
int cat_library_busy(char *name, size_t cap) { return name ? snprintf(name, cap, "%s", busy_with.c_str()) : 0, busy || lib.state != MODLIB_IDLE; }
void cat_library_retry(void) { retries++, library = CAT_LIBRARY_READING; }
void cat_why_text(int why, int, const char *, char *out, size_t cap) { snprintf(out, cap, why == MODLIB_WHY_CANT_WRITE ? "The mods folder could not be written to." : why == MODLIB_WHY_LUA_LIMIT ? "Only 64 script mods can be on at once." : why == MODLIB_WHY_KEPT_YOURS ? "Left as it was: you kept the folder that was already there." : "why %d", why); }
int plat_open_url(const char *u) { return opened = u, open_works; }
int plat_clipboard_set(const char *t) { return clip_works ? clip = t, 1 : 0; }
int cat_mod_name(const char *id, char *out, size_t cap) {
    const int i = cat_find(id);
    snprintf(out, cap, "%s", i >= 0 ? rows[i].name : "");
    return i >= 0;
}
int modlib_set_enabled(const char *id, int on) { return !cat_set_on(cat_find(id), on); }
static int saves_need;   // how many saves need the mod or the part that is asked about
int saves_need_asking(int *) { return 0; }
int cat_saves_of_mod(const char *) { return saves_need; }
int cat_saves_mod_row(const char *id, int *) { return cat_find(id); }
int cat_part_id(int row, const char *part, char *out, size_t cap) { return snprintf(out, cap, "%s.%s", rows[row].id, part), 1; }
static const char *has_say;   // turning this mod on says something about saves
int cat_saves_ask(const int *on, int on_n, const int *off, int off_n, CatSavesAsk *a) {
    memset(a, 0, sizeof *a);
    for (int i = 0; i < on_n; i++)
        if (has_say && on[i] >= 0 && !rows[on[i]].on && !strcmp(rows[on[i]].id, has_say)) a->says[a->says_count++] = on[i];
    for (int i = 0; i < off_n && saves_need; i++) a->saves = saves_need, a->mods++;
    return a->says_count || a->saves;
}
int cat_saves_ask_files(int row, CatSavesAsk *a) { return cat_saves_ask(&row, 1, NULL, 0, a); }
int cat_saves_placed(const char *, CatRow *) { return 0; }
const char *cat_saves_sentence(const CatRow *r) { return r->saves_which ? "Every save will need it." : NULL; }
static std::vector<ModLibNote> notes;   // on the mods folder (ui/catalog_folder.cpp is the real one)
static uint64_t notes_generation = 1;
static int left_out;
int cat_left_out(void) { return left_out; }
int modlib_notes(ModLibNote *out, int *n, uint64_t *generation) {
    if (*generation == notes_generation) return 0;
    *generation = notes_generation, *n = 0;
    for (const ModLibNote &e : notes) out[(*n)++] = e;
    return 1;
}
const char *romfs_mods_dir(void) { return "mods"; }
void plat_file_mkdir_p(const char *) {}
int plat_open_folder(const char *) { return 1; }
void modlib_refresh(void) {}
int cat_plan_switch(const CatPlan *p, int i, int on) { return cat_set_on(p->turn_on[i], on); }
void cat_plan_name(int row, int, char *out, size_t cap) { snprintf(out, cap, "%s", cat_row(row) ? cat_row(row)->name : ""); }
void cat_row_seen(int row) { seen_calls++; if (row >= 0) rows[row].flags &= ~(unsigned)CAT_F_NEW, gen++; }
int cat_missing_ours(void) { return missing_ours; }
int cat_row_waits_for_start(const CatRow *r) { return r->waits != 0; }
const char *cfg_value(const char *) { return "en"; }
const char *ov_language(void) { return "en-US"; }
const char *plat_ui_language(void) { return "en"; }
uint8_t *plat_file_read(const char *, uint64_t *) { return nullptr; }
int plat_font_path(const char *, char *, size_t, int, int *) { return 0; }
int64_t plat_file_size(const char *) { return -1; }
unsigned cfg_version(void) { return 1; }
int g_test_hooks;
const char *test_key(const char *) { return NULL; }
void rt_log(const char *, ...) {}
void menu_text_begin(const char *, const char *, int, int, uint32_t, int) { entries++; }
int menu_text_poll(char *out, size_t cap) { snprintf(out, cap, "%s", entry_text.c_str()); return entry_answer; }
}
static bool covers_wait;   // the picture thread is still at them
CatCover catalog_picture(const char *, int) { return CatCover{0, ImVec2(0, 0), ImVec2(1, 1), !covers_wait}; }

// ---- a mod's page: which one is open, and the bar's X
static int page_row = -1;
static std::string page_note;
static int a_holds;
void catalog_page_hold_a(void) { a_holds++; }
void catalog_page_open(int row, const char *) { page_row = row, ImGui::SetNavCursorVisible(false); }   // hidden, as on the real one
void catalog_page_close(void) { page_row = -1; }
bool catalog_page_shown(void) { return page_row >= 0; }
void catalog_page_note(const char *t, bool) { page_note = t; }
int catalog_page_row(void) { return page_row; }
void catalog_page_draw(float, bool, float, void (*toggle)(int), kit::CardCover (*)(const CatRow *)) {
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false)) toggle(page_row);
}
int catalog_page_hints(kit::Hint *, int) { return 0; }
bool catalog_page_holds_keys(void) { return false; }

// ---- Install from a file: what the folders hold and what reading a file gives
extern "C" {
#include "mod_file_list.h"
#include "mod_language.h"
}
static ModFileItem files[80];
static int nfiles, looks, reading, handed, file_picked;
static ModFile the_file;
static ModFileError file_err;
static std::string read_path, read_top, handed_id, handed_path;
static int64_t handed_time;
static ModArchiveEntry in_it[8];
static ModArchivePick picks[8];
static uint8_t what_is[8];
static char *versions[] = {(char *)"pack/Red", (char *)"pack/Blue"};
extern "C" {
void mod_file_list_show(void) {}
void mod_file_list_again(void) { looks++; }
static std::string failed_file;
static std::string file_key(const ModFileItem *it) { return std::string(it->path) + "|" + std::to_string(it->size) + "|" + std::to_string(it->mtime); }
void mod_file_list_failed(const ModFileItem *it) { failed_file += file_key(it) + "\n"; }
int mod_file_list_has_failed(const ModFileItem *it) { return failed_file.find(file_key(it) + "\n") != std::string::npos; }
void mod_file_own_id(ModFile *f, int (*taken)(const char *id, void *ctx), void *ctx) {
    char base[60];
    snprintf(base, sizeof base, "%.50s", f->row.id);
    for (int k = 2; taken(f->row.id, ctx) && k < 9; k++) snprintf(f->row.id, sizeof f->row.id, "%s-%d", base, k);
}
int mod_file_list(const ModFileItem **items) { *items = files; return nfiles; }
void mod_file_list_read(const char *path, const char *top) { read_path = path, read_top = top ? top : "-", reading = MOD_FILE_READING; }
int mod_file_list_reading(const ModFile **f, ModFileError *err) {
    if (f) *f = &the_file;
    if (err) *err = file_err;
    return reading;
}
static ModOldver old_tables;
static bool old_known = true;
int mod_file_list_old_version(ModOldver *out) { return *out = old_tables, old_known; }
ModFile *mod_file_list_take(void) {
    if (reading != MOD_FILE_READ) return NULL;
    ModFile *f = (ModFile *)calloc(1, sizeof *f);
    f->row = the_file.row, f->picked = file_picked, memcpy(f->twin, the_file.twin, sizeof f->twin), snprintf(f->path, sizeof f->path, "%s", read_path.c_str());
    reading = MOD_FILE_READ_NONE;
    return f;
}
void mod_language_add(ModLanguages *l, const char *path) { l->langs |= !strcmp(path, "romfs/bdat/jp/a.bdat"); }
int mod_language_line(const ModLanguages *l, char *out, size_t cap) { return l->langs ? snprintf(out, cap, "only Japanese") : (*out = 0); }
int mod_oldver_line(const ModOldver *o, int i, char *out, size_t cap) {
    return i < o->tables ? snprintf(out, cap, "older version line %d", i) : (*out = 0);
}
void mod_file_is_twin(ModFile *f, int i) { snprintf(f->row.id, sizeof f->row.id, "%s", f->twin[i].id), f->row.same_mod = 1; }
int plat_file_stat(const char *, int64_t *size, int64_t *mtime) { return *size = 22 << 20, *mtime = 1700000000123456789, 1; }
void mod_file_list_drop(void) { reading = MOD_FILE_READ_NONE; }
int plat_localtime(int64_t t, struct tm *out) { const time_t at = (time_t)t; *out = *gmtime(&at); return 1; }
size_t mod_read_text(char *out, size_t cap, const char *s) { return (size_t)snprintf(out, cap, "%s", s); }
int modlib_listed(const char *id, uint64_t, ModLibListed *out, int) {
    memset(out, 0, sizeof *out), snprintf(out->row.id, sizeof out->row.id, "%s", id), snprintf(out->sha256, sizeof out->sha256, "%064d", 7);
    return 1;
}
}
static int file_install(ModFile *f, int n) {
    handed += n, handed_id = f->row.id, handed_path = f->path, handed_time = f->mtime;
    const char id[1][65] = {};
    memcpy((void *)id[0], f->row.id, sizeof id[0]);
    lib.state = MODLIB_WORKING, set_ids = f->row.id;
    memset(&set, 0, sizeof set), set.state = MODLIB_SET_RUNNING, set.n = 1, snprintf(set.id, sizeof set.id, "%s", f->row.id);
    return set.serial = 1000 + handed;
}
static ModFileItem *file(const char *name, int is, const char *id = NULL, const char *title = "") {
    ModFileItem *it = &files[nfiles++];
    memset(it, 0, sizeof *it);
    snprintf(it->path, sizeof it->path, "D:/%s", name), snprintf(it->name, sizeof it->name, "%s", name);
    it->size = 22 << 20, it->mtime = 1700000000, it->is = is, it->listed = id != NULL;
    if (id) snprintf(it->row.id, sizeof it->row.id, "%s", id), snprintf(it->row.name, sizeof it->row.name, "%s", title), snprintf(it->row.version, sizeof it->row.version, "2.0");
    return it;
}

static bool bar_waits;   // the restart bar has something to say
namespace catsaves {   // ui/catalog_saves.cpp
void wary_cursor(const CatSavesAsk &) {}
void ask_body(const CatSavesAsk &a, int, float) {
    if (a.says_count || a.saves) ImGui::Text("saves: %d sentence, %d saves", a.says_count, a.saves);
}
}
static int bars;
bool catalog_restart_bar(float, bool) {
    bars++;
    if (!bar_waits && !mod_boot_without_mods()) return false;
    ImGui::TextUnformatted(mod_boot_without_mods() ? "[without mods]" : "[restart bar]");
    return true;
}

void opt_section(const char *) {}
// ---- the Collections tab (ui/catalog_collections_tab.cpp, tests/mod_catalog_collections_tab_check.cpp): only what it tells the footer
namespace cattab { bool runs_script(int) { return false; } }
static const char *a_on = "Turn on", *x_off;
void collections_tab(float, bool, float) {}
void collections_tab_opened(void) {}
const char *collections_tab_hint(void) { return a_on; }
const char *collections_tab_hint_x(void) { return x_off; }
// ---- and the Profiles tab (ui/catalog_profiles_tab.cpp, tests/mod_catalog_profiles_tab_check.cpp)
static bool long_list;
static int polled;
void profiles_tab(float, bool, float) { ImGui::TextUnformatted("[profiles]"); }
void profiles_tab_opened(void) {}
void profiles_tab_text_poll(void) { polled++; }
const char *profiles_tab_hint(void) { return "Select"; }
bool profiles_tab_scrolls(void) { return long_list; }
static ModsOrderState order_state;   // Load order's rows are ui/mods_page.cpp's (tests/mods_priority_check.cpp)
static int let_go;
bool mods_load_order(float, void (*)(const char *), bool (*)(const char *)) { return ImGui::TextUnformatted("[load order]"), true; }
ModsOrderState mods_load_order_state(void) { return order_state; }
void mods_load_order_let_go(void) { let_go++; }

#include "menu_pad_last_stub.h"

// ---- driving it
static int checks, failures;
static void check(bool yes, const char *name) {
    checks++;
    if (!yes) failures++, printf("FAIL %s\n", name);
}
// The check marks of mods that are on (kit::on_mark): their teal plates in the draw lists.
static int marks() {
    int n = 0;
    for (const ImDrawList *l : ImGui::GetDrawData()->CmdLists)
        for (const ImDrawVert &v : l->VtxBuffer) n += v.col == kit::kOnFill;
    return n / 4;
}
static bool pad_page;   // draw F1 > Mods' banner instead of the window
static bool news_up;    // and What's new over it
bool upd_ui_window_up(void) { return news_up; }
static bool game_page;  // and F1 > Game's notices
static float game_page_height;
static void frame() {
    static uint64_t ms;
    cat_queue_tick(ms += 16);   // as ui/menu.cpp does each frame
    drawn.clear();
    catalog_window_text_poll();
    ImGui::NewFrame();
    menu_pad_frame();
    if (!catalog_window_draw(0.8f) && pad_page) {
        ImGui::SetNextWindowSize(ImVec2(1200, 760));
        ImGui::Begin("##f1");
        catalog_launch_pad(0.8f, false);
        ImGui::End();
    }
    if (!g_shown && game_page) {
        static const char *const ids[] = {"alpha", "gamma", "not-there", "beta"};
        moved_rows.clear();
        ImGui::Begin("##game");
        const float y = ImGui::GetCursorPosY();
        catalog_moved_rows(ids, 4);
        game_page_height = ImGui::GetCursorPosY() - y;   // opt_moved's stub takes none
        ImGui::End();
    }
    ImGui::Render();
}
static void frames(int n) { while (n--) frame(); }
static void press(ImGuiKey k) {
    ImGui::GetIO().AddKeyEvent(k, true);
    frames(2);
    ImGui::GetIO().AddKeyEvent(k, false);
    frames(4);
}
static const ImGuiKey A = ImGuiKey_GamepadFaceDown, B = ImGuiKey_GamepadFaceRight, X = ImGuiKey_GamepadFaceUp, Y = ImGuiKey_GamepadFaceLeft,
                     UP = ImGuiKey_GamepadDpadUp, DOWN = ImGuiKey_GamepadDpadDown;
static void click(const char *text) {
    const Drawn *d = find_text(text);
    if (!d) return;
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(d->x + 4, d->y + 6);
    frame();
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMouseButtonEvent(0, false);
    frame();
    io.AddMousePosEvent(-1, -1);
    frame();
}
static CatRow *add(const char *id, const char *name, int on, unsigned flags) {
    CatRow *r = &rows[row_count++];
    memset(r, 0, sizeof *r);
    snprintf(r->id, sizeof r->id, "%s", id), snprintf(r->name, sizeof r->name, "%s", name);
    snprintf(r->tagline, sizeof r->tagline, "Pitch of %s", name);
    r->on = on, r->flags = flags, r->load_rank = 0;
    return r;
}
static void needs(const char *who, const char *id) {
    CatRow *r = &rows[cat_find(who)];
    snprintf(r->needs[r->need_count].id, CAT_ID, "%s", id), r->needs[r->need_count++].state = CAT_DEP_MISSING;
}
// The library's install is over: what it placed is in the folder, off.
static void lib_ends(int state, int why = 0) {
    lib.state = MODLIB_IDLE, lib.job[0] = 0, set.state = state, set.why = why;
    if (state == MODLIB_SET_DONE) {
        for (int i = 0; i < row_count; i++)
            if ((" " + set_ids + " ").find(" " + std::string(rows[i].id) + " ") != std::string::npos) rows[i].flags = CAT_F_DATA | CAT_F_NEW;
        gen++;
        return;
    }
    lib.last_outcome = MODLIB_DONE_FAILED, lib.last_reason = why, memcpy(lib.last_id, set.id, sizeof lib.last_id);
}
static void start() {
    if (g_shown) catalog_window_hide();
    for (CatQueueStatus q; cat_queue_status(&q) != CAT_QUEUE_IDLE;) {   // nothing left from the last check
        cat_queue_cancel();
        set.state = MODLIB_SET_STOPPED, lib.state = MODLIB_IDLE, busy = false;
        cat_queue_answer(CAT_QUEUE_NO), cat_queue_tick(1u << 30);
    }
    stops = 0, news.clear(), memset(&lib, 0, sizeof lib), lib.index_ok = 1;
    row_count = set_count = set_on_calls = seen_calls = missing_ours = 0, pad_page = false;
    page_row = -1, page_note.clear();
    refuse_id.clear(), refuse_why = refusal = room = 0, needs_too = clashes[0] = clashes[1] = NULL, calls.clear();
    memset(&job, 0, sizeof job), job_id.clear(), last_install.clear(), opened.clear(), clip.clear(), busy_with.clear();
    installs = retries = 0, open_works = clip_works = 1, library = CAT_LIBRARY_OK, busy = false, order_state = ModsOrderState{}, let_go = 0;
    read_path.clear(), nfiles = looks = handed = file_picked = 0, reading = MOD_FILE_READ_NONE, own_install = file_install;
    add("alpha", "Alpha", 1, CAT_F_DATA);
    add("beta", "Beta", 1, CAT_F_DATA);
    add("gamma", "Gamma", 0, CAT_F_DATA);
    add("avail-a", "Avail A", 0, CAT_F_AVAILABLE);
    add("avail-b", "Avail B", 0, CAT_F_AVAILABLE);
    gen++, g_note[0] = 0;
    g_sort = CAT_SORT_DEFAULT;
    catalog_window_show();
    ImGui::SetNavCursorVisible(true);
    frames(6);
    press(ImGuiKey_GamepadL3);   // the pad was used last
}
static void go(const char *id) { g_focus = cat_find(id); frames(5); }
static void only(const char *id) { snprintf(g_filter.query, sizeof g_filter.query, "%s", rows[cat_find(id)].name); go(id); }

static const ImGuiKey VIEW = ImGuiKey_GamepadBack;
static void from_a_file() {
    start();
    check(seen("Install from a file") && seen("View"), "the button is in the footer's line, with its button");
    press(VIEW);
    check(seen("There is no zip, RAR or 7z file in Downloads or in the mods folder.") && looks > 0, "nothing there: said, with where");
    press(B);
    check(!seen("There is no zip") && g_shown, "B: back to the catalog");
    click("Install from a file");
    check(seen("There is no zip"), "a click on it, too");
    nfiles = -1, frames(2);
    check(seen("Looking in Downloads"), "before the first look is done");
    nfiles = 0, press(B);

    file("better-map.zip", MOD_FILE_IS_ZIP);
    file("raw name.rar", MOD_FILE_IS_RAR, "avail-a", "Avail A");
    file("pack.7z", MOD_FILE_IS_SEVEN), file("page.zip", MOD_FILE_IS_NONE);
    file("alpha.zip", MOD_FILE_IS_ZIP, "alpha", "Alpha")->in_mods = 1;
    press(VIEW);
    check(seen("better-map.zip") && seen("Not in the library") && seen("22 MB   2023-11-1") && seen("   Downloads"), "a file nobody knows");
    check(seen("From the library") && !seen("raw name.rar"), "the library's, by the mod's name");
    check(seen("pack.7z") && seen("Not an archive") && seen("Installed") && seen("   mods folder"), "the others say what they are");
    check(seen("For mods that aren't in the mod library."), "what the list is for");
    int was = looks;
    press(X);
    check(looks == was + 1 && read_path.empty(), "X looks again, and picks nothing");

    press(A);   // the first row has the cursor
    check(read_path == "D:/better-map.zip" && read_top == "-" && seen("Reading..."), "it is read, and says so");
    press(DOWN), press(A);
    check(read_path == "D:/better-map.zip", "one at a time");
    press(B);
    check(reading == MOD_FILE_READ_NONE && seen("better-map.zip") && !seen("Reading..."), "B stops the reading, the list stays");
    press(UP), press(A);
    memset(&the_file, 0, sizeof the_file);
    snprintf(the_file.row.id, sizeof the_file.row.id, "better-map"), snprintf(the_file.row.name, sizeof the_file.row.name, "better-map");
    static const char *const names[] = {"romfs/a.wimdo", "romfs/odd.bin", "x/cheats/1.txt", "x/exefs/main", "x/exefs/sdk", "x/readme.txt"};
    static const char *const targets[] = {"romfs/a.wimdo", "romfs/odd.bin", "cheats/1.txt"};
    static const uint8_t kinds[] = {MOD_LAYOUT_GAME, MOD_LAYOUT_NEW, MOD_LAYOUT_ROOT, MOD_LAYOUT_LEFT_EXEFS, MOD_LAYOUT_LEFT_EXEFS, MOD_LAYOUT_LEFT_DOC};
    for (int i = 0; i < 6; i++) in_it[i].name = (char *)names[i], in_it[i].size = 3 << 20, the_file.layout.count[what_is[i] = kinds[i]]++;
    for (int i = 0; i < 3; i++) picks[i].entry = i, picks[i].target = targets[i];
    the_file.list.entry = in_it, the_file.list.n = 6, the_file.layout.what = what_is, the_file.layout.picks = picks, the_file.layout.npicks = 3;
    the_file.unpacked = 9 << 20, the_file.read = 1;
    reading = MOD_FILE_READ, frames(5);
    check(seen("Install better-map?") && times("Not checked by the mod library") == 1, "the question, with the one warning");
    check(seen("Files for the game") && seen("2 (9 MB)") && seen("Cheats") && seen("exefs, readme.txt") && !seen("exefs, exefs"), "what goes in and what doesn't");
    check(seen("Files that match nothing in the game and do nothing: 1") && seen("The downloaded file stays where it is."), "what does nothing");
    check(!seen("only Japanese"), "no word of a language for a mod without one");
    picks[1].target = "romfs/bdat/jp/a.bdat", in_it[5].name = (char *)"x/notes.txt";
    press(B), press(A), reading = MOD_FILE_READ, frames(5);
    check(times("only Japanese") == 1, "its language, before it is installed");
    check(seen("exefs, notes.txt") && !seen("readme.txt"), "another reading, another answer");
    picks[1].target = targets[1], in_it[5].name = (char *)names[5];
    press(B), press(A), reading = MOD_FILE_READ, frames(5);
    check(!seen("only Japanese") && seen("exefs, readme.txt"), "and back");
    check(!seen("older version line"), "nothing about the game's version for a mod without old tables");
    old_tables.tables = 2, frames(2);
    check(times("older version line 0") == 1 && times("older version line 1") == 1 && seen("Install better-map?") && seen("Install and turn on"),
          "made for an older game: said, and the question stays the same");
    old_tables.tables = 0, frames(2);
    old_known = false, frames(2);
    check(seen("Comparing its data tables with your game's...") && seen("Install and turn on"), "the box doesn't wait for a long look at its tables");
    old_known = true, frames(2);
    check(!seen("Comparing its data"), "and the line goes when there is nothing to say");
    press(DOWN), press(DOWN), press(A);
    check(seen("romfs/odd.bin") && seen("matches nothing") && seen("cheats/1.txt") && !seen("readme.txt"), "Show the files");
    press(B);
    check(seen("Install better-map?") && reading == MOD_FILE_READ, "B: back to the question");
    press(B);
    check(!seen("Install better-map?") && seen("better-map.zip") && !handed, "B: back to the list");
    press(A), reading = MOD_FILE_READ, frames(5), press(A);   // its row has the cursor again
    check(handed == 1 && handed_id == "better-map" && handed_path == "D:/better-map.zip" && !seen("Install better-map?"), "Install and turn on");
    check(seen("Installing 1 of 1") && seen("better-map"), "the strip");
    add("better-map", "better-map", 0, 0), lib_ends(MODLIB_SET_DONE), frames(4);
    check(rows[cat_find("better-map")].on, "and it is on");

    the_file.replaces = 1;
    press(VIEW), press(A), reading = MOD_FILE_READ, frames(5);
    check(seen("It takes the place of the one that is here."), "the same file again: said");
    press(DOWN), press(A);
    rows[cat_find("better-map")].on = 0;
    lib_ends(MODLIB_SET_DONE), frames(4);
    check(handed == 2 && !rows[cat_find("better-map")].on, "Install only: off");
    the_file.replaces = 0;

    // a library's mod of its name: named, and it stays
    snprintf(the_file.beside, sizeof the_file.beside, "Zinc Bell");
    press(VIEW), press(A), reading = MOD_FILE_READ, frames(5);
    check(seen("Zinc Bell is installed already. This file does not replace it.") && !seen("It takes the place"), "beside a mod of its name: said");
    the_file.beside[0] = 0;
    press(B), press(B);

    // two files whose names give one id: the second while the first is under way
    snprintf(the_file.row.id, sizeof the_file.row.id, "mod");
    press(VIEW), press(A), reading = MOD_FILE_READ, frames(5), press(A);
    check(handed == 3 && handed_id == "mod", "the first has the id");
    nfiles++, files[nfiles - 1] = files[0], snprintf(files[nfiles - 1].path, sizeof files[0].path, "D:/other.zip"), std::swap(files[0], files[nfiles - 1]), frames(3);
    press(VIEW), press(A), reading = MOD_FILE_READ, frames(5), press(A);
    add("mod", "better-map", 0, 0), lib_ends(MODLIB_SET_DONE), frames(6);
    check(handed == 4 && handed_id == "mod-2", "the second gets a number");
    add("mod-2", "better-map", 0, 0), lib_ends(MODLIB_SET_DONE), frames(6);
    std::swap(files[0], files[nfiles - 1]), nfiles--;
    snprintf(the_file.row.id, sizeof the_file.row.id, "better-map"), frames(3);

    // another version of a mod that is here: asked, whatever the answer
    const int so_far = handed;
    snprintf(the_file.row.id, sizeof the_file.row.id, "better-map-2"), snprintf(the_file.row.name, sizeof the_file.row.name, "better-map 0.6");
    the_file.twin[0] = {"better-map", "better-map 0.5", 1}, the_file.ntwins = 1;
    press(VIEW), press(A), reading = MOD_FILE_READ, frames(5);
    check(seen("Update better-map 0.5, or install as a separate mod?") && times("Not checked by the mod library") == 1 && seen("better-map 0.6") && !seen("older"), "one: asked about by name");
    press(B);
    check(handed == so_far && seen("better-map.zip"), "B: nothing");
    press(A), reading = MOD_FILE_READ, frames(5), press(DOWN), press(A);
    check(handed == so_far && seen("Install better-map 0.6?") && !seen("Update better-map 0.5"), "as a separate mod: the usual question");
    press(DOWN), press(A);
    check(handed == so_far + 1 && handed_id == "better-map-2", "and it is one");
    add("better-map-2", "better-map 0.6", 0, 0), lib_ends(MODLIB_SET_DONE), frames(4);
    the_file.twin[0].order = -1, old_tables.tables = 1;
    press(VIEW), press(A), reading = MOD_FILE_READ, frames(5);
    check(seen("older version line 0"), "made for an older game: said when it may be an update too");
    old_tables.tables = 0;
    check(seen("Update better-map 0.5, or install as a separate mod?") && seen("This file is the older version."), "the next file is asked about again; an older one says so");
    press(A);
    check(handed == so_far + 2 && handed_id == "better-map" && !seen("or install as a separate mod?"), "Update: in its place");
    lib_ends(MODLIB_SET_DONE), frames(4);
    check(!rows[cat_find("better-map")].on, "one that was off stays off");
    snprintf(the_file.row.id, sizeof the_file.row.id, "better-map-2"), the_file.row.same_mod = 0;
    the_file.twin[1] = {"better-map-2", "Better Map 0.4", 1}, the_file.ntwins = 2;
    press(VIEW), press(A), reading = MOD_FILE_READ, frames(5);
    check(seen("Is better-map 0.6 another version of one of these mods?") && seen("better-map 0.5") && seen("Better Map 0.4"), "two: both are named");
    press(DOWN), press(A);
    check(handed == so_far + 3 && handed_id == "better-map-2", "the picked one");
    lib_ends(MODLIB_SET_DONE), frames(4);
    the_file.ntwins = 0, the_file.row.same_mod = 0;
    snprintf(the_file.row.id, sizeof the_file.row.id, "better-map"), snprintf(the_file.row.name, sizeof the_file.row.name, "better-map");

    // versions
    press(VIEW), press(A);
    the_file.layout.choices = versions, the_file.layout.nchoices = 2;
    reading = MOD_FILE_READ_SEVERAL, frames(5);
    check(seen("This archive holds several versions.") && seen("Red") && seen("Blue") && !seen("pack/"), "the versions, by their folders");
    press(DOWN), press(A);
    check(read_path == "D:/better-map.zip" && read_top == "pack/Blue", "the picked one is read");
    the_file.layout.choices = NULL, the_file.layout.nchoices = 0, reading = MOD_FILE_READ;
    in_it[0].name = (char *)"pack/Red/a.wimdo", in_it[1].name = (char *)"pack/Red/b.wimdo", what_is[0] = what_is[1] = MOD_LAYOUT_LEFT_OUTSIDE;
    in_it[5].name = (char *)"readme.txt", the_file.picked = 1, strcpy(the_file.layout.top, "pack/Blue"), frames(5);
    check(seen("Install better-map?") && seen("Files for the game") && seen("Red, exefs, readme.txt"), "then the question, the other version left out by its name");
    press(B);

    // one that can't be read
    press(A), reading = MOD_FILE_READ_FAILED, frames(5);
    check(seen("better-map.zip can't be installed"), "a failure says which file");
    press(A);
    check(seen("Can't be installed"), "and the list remembers it");
    files[0].mtime++, frames(2);
    check(!seen("Can't be installed"), "until the download has gone on");
    files[0].mtime--;
    press(DOWN), press(DOWN), press(A), reading = MOD_FILE_READ_FAILED, frames(5);
    check(seen("pack.7z can't be installed") && read_path == "D:/pack.7z", "7z: read as the others are");
    press(B);
    check(!seen("Not in the library"), "and remembered as they are");
    press(DOWN), press(A);
    check(seen("page.zip can't be installed"), "nor is a page saved under the name");
    press(B), press(B);

    // a long name in letters of two bytes is cut between two of them, with its dots
    std::string longest = "a", shown;
    for (int i = 0; i < 600; i++) longest += "\xd1\x82";
    ImGui::NewFrame(), drawn.clear();
    ImFont *font = ImGui::GetFont();
    const float all = font->CalcTextSizeA(20, FLT_MAX, 0, longest.c_str()).x;
    kit::fit_text(ImGui::GetForegroundDrawList(), font, 20, ImVec2(0, 0), ~0u, longest.c_str(), all / 2);
    for (const Drawn &d : drawn) shown += d.text;
    ImGui::Render();
    check(shown.size() > 500 && shown.size() % 2 == 0 && shown.substr(shown.size() - 3) == "...", "a long name in Cyrillic letters");

    // the library's own
    const int before = handed;
    press(VIEW), press(DOWN), press(A);
    check(seen("Install Avail A?") && seen("Avail A 2.0") && !seen("Not checked"), "a file of the library: no warning");
    press(A);
    check(handed == before + 1 && handed_id == "avail-a", "goes on as that mod");
    check(handed_time == 1700000000123456789, "with the time the file has on disk");
    lib_ends(MODLIB_SET_DONE), frames(4);
    check(rows[3].on, "on");
    rows[0].flags |= CAT_F_UPDATE_PAGE, snprintf(rows[0].version, sizeof rows[0].version, "1.0"), gen++;
    press(VIEW);
    check(seen("Newer version found"), "newer than the one that is here");
    rows[0].waits = CAT_WAITS_UPDATE | CAT_WAITS_QUEUED, snprintf(rows[0].wait_version, sizeof rows[0].wait_version, "%s", files[1].row.version), gen++, frames(3);
    check(seen("Next start") && !seen("Newer version found"), "the same file while that version waits for the next start: not offered as new");
    rows[0].waits = 0, rows[0].wait_version[0] = 0, gen++, frames(3);
    snprintf(files[1].row.unmet, sizeof files[1].row.unmet, "install"), frames(2);
    press(DOWN), press(A);
    check(seen("Avail A can't be installed"), "one for a newer game");
    press(B), press(B);

    // a long list, and one that grows above the cursor
    for (int i = 0; i < 40; i++) file(("more " + std::to_string(i) + ".zip").c_str(), MOD_FILE_IS_ZIP);
    press(VIEW), press(DOWN);
    memmove(files + 1, files, sizeof *files * (size_t)nfiles), nfiles++;
    snprintf(files[0].path, sizeof files[0].path, "D:/new.zip"), snprintf(files[0].name, sizeof files[0].name, "new.zip"), frames(3);
    snprintf(files[2].row.unmet, sizeof files[2].row.unmet, "install");
    press(A);
    check(seen("Avail A can't be installed"), "the cursor stays on its file");
    press(B);
    for (int i = 0; i < 60; i++) press(DOWN);
    check(seen("more 39.zip"), "the list scrolls to its end");
    press(B);

    // the keyboard, and where the button isn't
    press(ImGuiKey_I);
    check(seen("new.zip"), "I opens it, too");
    press(ImGuiKey_Escape);
    page_row = 0, frames(3);
    check(!seen("Install from a file"), "not on a mod's page");
    press(VIEW);
    check(!seen("new.zip"), "nor its button");
    page_row = -1, frames(3);
    catalog_file_menu_closed();
}

// The mods of the library have cards too: X installs one, and the card and the hint say how it goes.
static void the_library_has_cards() {
    start();
    check(seen("Alpha") && seen("Avail A") && seen("5 of 5"), "installed or not, each has a card");
    click("Available");
    check(g_filter.chips == CAT_CHIP_AVAILABLE && seen("Avail A") && !seen("Alpha") && seen("2 of 5"), "Available: only those");
    click("Off");
    check(g_filter.chips == CAT_CHIP_OFF && !seen("Avail A") && seen("Gamma"), "Off lets go of it: a mod that isn't here is not off");
    click("All");
    press(ImGuiKey_GamepadL3), ImGui::SetNavCursorVisible(true);   // back on the pad
    go("avail-a");
    const int before = times("Install");
    check(before >= 2, "Install on the card and in the hints");
    press(X);
    check(installs == 1 && last_install == "avail-a" && !rows[3].on, "X installs it, off");
    lib.done = 42, lib.total = 100, frames(3);
    check(times("Installing... 42%") >= 2, "how far it is, on the card and in the hints");
    go("avail-b"), press(X);
    check(installs == 1 && times("Waiting") >= 2, "one at a time: the next one waits its turn, and its card and the hint say so");
    press(X), go("avail-a"), press(X);
    check(installs == 1, "nor the same one twice");
    lib.total = 0, frames(3);
    check(times("Installing...") >= 2 && !seen("%"), "no size known: no number");
    lib_ends(MODLIB_SET_DONE), frames(4);
    check(!rows[3].on && !(rows[3].flags & CAT_F_AVAILABLE), "installed: off");
    check(installs == 2 && last_install == "avail-b", "then the one that waited");
    // it failed: the reason on the card, X asks again
    lib_ends(MODLIB_SET_FAILED, MODLIB_WHY_CANT_WRITE), frames(4), press(B);
    go("avail-b");
    check(seen("The mods folder could not be") && seen("Retry"), "why, and Retry");
    press(X);
    check(installs == 3, "X asks for it again");
    lib_ends(MODLIB_SET_DONE), frames(4);
    // the library works on something else: the install waits too
    rows[4].flags = CAT_F_AVAILABLE, gen++, lib.state = MODLIB_LOADING, frames(3), go("avail-b"), press(X);
    check(installs == 3 && times("Waiting") >= 2, "the library is busy: it waits");
    lib.state = MODLIB_IDLE, frames(4);
    check(installs == 4, "until it is free");
    lib_ends(MODLIB_SET_DONE), frames(4);
    job_id = "avail-b", rows[4].flags = CAT_F_AVAILABLE, job.state = CAT_JOB_LEFT, snprintf(job.why, sizeof job.why, "Left as it was."), gen++, frames(3);
    kit::CardState s;
    card_state(cat_row(4), &s);
    check(s.line_col != kit::kCaution && !seen("Retry"), "what the player answered is no failure");
    memset(&job, 0, sizeof job), job_id.clear();
    // a mod whose files are being replaced isn't switched meanwhile
    const int calls = set_on_calls;
    job_id = "alpha", job.state = CAT_JOB_UPDATING, job.progress = -1;
    go("alpha"), press(X);
    check(set_on_calls == calls && seen("Updating..."), "an update runs: X waits");
}

static void the_library_out_of_reach() {
    start();
    row_count = 3, gen++, library = CAT_LIBRARY_OFFLINE;
    frames(3);
    const char *off = menu_text(UI_CAT_GRID_OFFLINE), *newer = menu_text(UI_CAT_GRID_TOO_NEW);
    check(times(off) == 1 && seen("Retry") && seen("Alpha"), "said over the cards, with Retry");
    go("alpha"), press(UP), press(A);
    check(retries == 1, "one step up from the cards, A asks again");
    check(seen("Retry") && seen("Reading the mod library"), "the line stays while it reads, and says so");
    library = CAT_LIBRARY_OFFLINE, frames(3), press(A);
    check(retries == 2, "the cursor stayed on Retry");
    library = CAT_LIBRARY_OK, frames(6);
    check(!seen(off) && !seen("Retry") && g_cursor_card >= 0, "reached: gone, and the cursor on the cards");
    library = CAT_LIBRARY_OFFLINE, g_filter.chips = CAT_CHIP_AVAILABLE, frames(4);
    check(!seen("No mods match") && times(off) == 1 && seen("Retry"), "Available 0 says why, once");
    start();
    library = CAT_LIBRARY_READING, frames(3);
    check(!seen(off), "the first read is no fault");
    library = CAT_LIBRARY_TOO_NEW, frames(3);
    check(times(newer) == 1 && !seen("Retry"), "a list too new for this build: no Retry, it can't help");
}

// A removed mod whose card goes too (its page says so to the window): a line in the grid.
static void a_mod_that_went_away() {
    start();
    catalog_window_leaves("gamma", "Gamma"), frames(3);
    check(!g_note[0], "still here: nothing yet");
    row_count = 2, gen++, frames(3);
    check(seen("Gamma") && g_note_plain, "gone: the note names it, as no fault");
    start();
    catalog_window_leaves("gamma", "Gamma"), job_id = "gamma", job.state = CAT_JOB_FAILED, frames(3);
    job_id.clear(), row_count = 2, gen++, frames(3);
    check(!g_note[0], "it could not be removed: its page said so, and a later removal by hand is not told as this one");
}

// F1 > Mods: how many are on, the ones that are, and what needs attention.
static void the_launch_pad() {
    start();
    catalog_window_hide();
    pad_page = true, frames(4);
    check(seen("Alpha") && seen("Beta") && !seen("Gamma") && !seen("Avail A"), "On now: the mods that are on");
    rows[1].health = CAT_HEALTH_BLOCKED, snprintf(rows[1].health_why, sizeof rows[1].health_why, "Needs core"), rows[3].health = CAT_HEALTH_BLOCKED, gen++;
    frames(3);
    check(seen("Needs core"), "the attention line names the mod and why");
    click("Beta");
    check(g_shown, "a row opens the catalog");
    press(B);
    check(!g_shown, "on the mod's page, whose B comes back to F1 > Mods");
    for (int i = 0; i < 14; i++) {
        char id[16], name[24];
        snprintf(id, sizeof id, "more%d", i), snprintf(name, sizeof name, "More %02d", i);
        add(id, name, 1, CAT_F_DATA);
    }
    gen++, frames(4);
    check(seen("Beta") && !seen("More 13") && seen("16"), "more than twelve: those with something wrong first, then a row for all of them");
    pad_page = false;
}

static void other_sites() {
    start();
    CatRow *m = add("manual", "Manual", 0, CAT_F_AVAILABLE | CAT_F_MANUAL);
    m->source = CAT_SRC_NEXUS;
    snprintf(m->homepage, sizeof m->homepage, "https://www.nexusmods.com/xcx/mods/7");
    m = add("hub", "Hubbed", 0, CAT_F_AVAILABLE | CAT_F_MANUAL);
    snprintf(m->homepage, sizeof m->homepage, "https://www.github.com/someone/mod?x=1");
    add("nowhere", "Nowhere", 0, CAT_F_AVAILABLE | CAT_F_MANUAL);
    gen++;
    only("manual");
    check(times("Get it from Nexus Mods") == 2, "the card and the hint say where to get it");
    check(!words("Install"), "no Install on it");
    press(X);
    check(seen("downloaded from its own page, not by the catalog") && seen("nexusmods.com/xcx/mods/7") && seen("Open page"), "X: the box with the address");
    open_works = 0;
    press(A);
    check(opened == "https://www.nexusmods.com/xcx/mods/7", "Open page opens its page");
    check(seen("couldn't be opened") && seen("nexusmods.com/xcx/mods/7"), "no browser: said, the address stays");
    check(seen("Come back here after"), "what to do with the download");
    press(ImGuiKey_GamepadDpadDown);
    clip_works = 0;
    press(A);
    check(clip.empty() && seen("couldn't be copied") && !seen("couldn't be opened"), "no clipboard: said");
    clip_works = 1;
    press(A);
    check(clip == "https://www.nexusmods.com/xcx/mods/7" && seen("Link copied.") && seen("Open page"), "Copy link copies the address, the box stays");
    open_works = 1;
    press(UP);
    press(A);
    check(!seen("Open page"), "opened: the box is gone");
    check(set_on_calls == 0 && !installs && !seen("refused"), "the mod isn't asked to turn on");
    only("hub");
    check(times("Get it from www.github.com") == 2, "another site by its host");
    only("nowhere");
    press(X);
    check(seen("Get it from its own page") && !seen("Open page"), "no address: no button");
    press(B);
    check(g_shown && !seen("not by the catalog"), "B shuts the box only");
    start();   // a mod this game can't take says so on its card and at X, not that it refused
    snprintf(rows[3].unmet, sizeof rows[3].unmet, "install"), gen++;
    only("avail-a");
    check(seen("needs a newer XCX Recomp"), "what it needs is on the card");
    press(X);
    check(!seen("refused the change") && times("needs a newer XCX Recomp") >= 2, "and X says it");
}

// Load order's cursor and a held mod (ui/mods_page.cpp): the hints follow, and while one is held B and LB / RB are the page's.
static void needs_are_asked_about() {
    start();
    needs("avail-a", "avail-b"), rows[3].size = 9 << 20, rows[4].size = 5 << 20;
    snprintf(rows[3].version, sizeof rows[3].version, "1.3.0");
    go("avail-a");
    press(X);
    check(!installs && seen("Install Avail A?") && seen("It needs 1 more mod to work. 14 MB in all."), "the question");
    check(seen("Avail A 1.3.0") && seen("9 MB") && seen("needed, 5 MB"), "each mod with its size");
    press(B);
    check(!installs && !seen("Install Avail A?") && g_shown, "B: nothing, and the catalog stays");
    press(X);
    press(A);   // the cursor starts on Install and turn on
    check(installs == 1 && set_ids == "avail-b avail-a", "what it needs comes first");
    check(seen("Installing 1 of 2") && seen("Avail B"), "the strip says which");
    lib.done = 13 << 19, lib.total = 10 << 20;
    frames(2);
    check(seen("6.5 of 10 MB"), "and how far it is");
    lib_ends(MODLIB_SET_DONE);
    frames(4);
    check(rows[3].on && rows[4].on, "both are on");

    start();   // Install only
    needs("avail-a", "avail-b");
    go("avail-a");
    press(X), press(ImGuiKey_GamepadDpadDown), press(A);
    lib_ends(MODLIB_SET_DONE), frames(4);
    check(installs == 1 && !rows[3].on && !rows[4].on, "Install only: off");

    start();   // a mod that is here and lacks something
    needs("gamma", "avail-b");
    go("gamma");
    press(X);
    check(seen("Turn on Gamma?") && seen("It needs 1 more mod to work."), "asked when it is turned on");
    press(A);
    lib_ends(MODLIB_SET_DONE), frames(4);
    check(set_ids == "avail-b" && rows[2].on && rows[4].on, "it comes, and both are on");

    start();   // what can't be had
    needs("avail-a", "avail-b"), rows[4].flags |= CAT_F_MANUAL, rows[4].source = CAT_SRC_NEXUS;
    snprintf(rows[4].homepage, sizeof rows[4].homepage, "https://www.nexusmods.com/x/mods/1");
    go("avail-a");
    press(X);
    check(!installs && seen("Avail A can't be installed now") && seen("Avail B: ") && seen("nexusmods.com/x/mods/1"), "says which one stops it");
    press(ImGuiKey_GamepadDpadDown), press(A);
    check(seen("Copy link") && seen("Avail A can't be installed now"), "Copy link leaves the box up");
    clip.clear();
    press(UP), press(A);
    check(opened == "https://www.nexusmods.com/x/mods/1" && !seen("can't be installed"), "and opens its page");
    needs("gamma", "ghost");
    go("gamma");
    press(X);
    check(seen("Needs ghost: not installed") && !seen("can't be installed now"), "nowhere: the box as ever");
    press(B);
}

static void a_question_comes_back() {   // the box before a folder is replaced (ui/catalog_replace.cpp) takes its place meanwhile
    start();
    needs("avail-a", "avail-b");
    go("avail-a");
    press(X);
    check(seen("Install Avail A?"), "the question");
    ImGui::ClosePopupsOverWindow(NULL, false), frames(2);
    check(seen("Install Avail A?"), "back when the other box is answered");
    ImGui::ClosePopupsOverWindow(NULL, false), catalog_queue_menu_closed(), frames(2);
    check(!seen("Install Avail A?"), "not after the menu was closed");
}

static void a_failure_asks() {
    start();
    needs("avail-a", "avail-b");
    go("avail-a");
    press(X), press(A);
    set.at = 1, set.ready = 1, snprintf(set.id, sizeof set.id, "avail-a");
    lib_ends(MODLIB_SET_FAILED, MODLIB_WHY_OFFLINE);
    frames(4);
    check(seen("One mod could not be downloaded") && seen("Avail A: ") && seen("Nothing has changed yet. The other one is ready."), "what failed, and what it means");
    press(A);
    check(installs == 2 && !stops && !seen("could not be downloaded"), "Try again");
    lib_ends(MODLIB_SET_FAILED, MODLIB_WHY_IN_USE);
    frames(4);
    check(seen("The install didn't work"), "a failure while placing");
    catalog_window_hide();
    frames(3);
    catalog_window_show(false);
    frames(6);
    check(seen("The install didn't work"), "still there after the menu was closed");
    press(B);
    check(stops == 1 && installs == 2 && g_shown && !seen("Installing"), "B: given up, the catalog stays");
    go("avail-b");   // the mod the library named
    check(seen("Retry"), "its card still says that it failed");
    // What's new over F1 > Mods, where the install went on: no box under it takes its B
    start();
    needs("avail-a", "avail-b");
    go("avail-a");
    press(X), press(A), catalog_window_hide();
    pad_page = news_up = true;
    lib_ends(MODLIB_SET_FAILED, MODLIB_WHY_OFFLINE);
    frames(4);
    check(!seen("could not be downloaded"), "no failure under What's new");
    press(B), news_up = false, frames(4);
    check(!stops && seen("could not be downloaded"), "it asks once What's new is closed");
    press(B);
    check(stops == 1, "and B answers it");
    pad_page = false;
    // Cancel on the strip, with the pad
    start();
    needs("avail-a", "avail-b");
    go("avail-a");
    press(X), press(A);
    for (int i = 0; i < 6; i++) press(UP);
    press(A);
    check(stops == 1, "Cancel on the strip can be reached");
    lib_ends(MODLIB_SET_STOPPED, MODLIB_WHY_STOPPED), lib.last_outcome = 0;
    frames(4);
    check(!seen("Installing") && !rows[3].on, "canceled");
    press(ImGuiKey_GamepadDpadDown), press(ImGuiKey_GamepadDpadDown), press(ImGuiKey_GamepadDpadDown);
    check(g_cursor_card >= 0, "the cursor finds the cards again");
}

// Its reason names the mod; what the player answered is no fault.
static void kept_is_no_failure() {
    start();
    go("avail-a");
    press(X);
    lib_ends(MODLIB_SET_FAILED, MODLIB_WHY_KEPT_YOURS);
    frames(3);
    check(times("Left as it was: you kept") == 2, "what was kept: a note, and on the card");
    check(seen("Avail A: Left as it was: you kept the folder") && g_note_plain, "the note names the mod, and isn't amber");
    check(!seen("didn't work"), "not told as a failure");
    kit::CardState s;
    card_state(cat_row(cat_find("avail-a")), &s);
    check(s.line_col != kit::kCaution, "nor in its color");
    go("avail-a");
    check(!seen("Retry"), "X is Install again, not Retry");
}

// The queue's note is read once: wherever the player is then, it is on the screen.
static void a_note_shows_on_every_tab() {
    for (int tab : {(int)TAB_COLLECTIONS, (int)TAB_LOAD_ORDER}) {
        start();
        go("avail-a");
        press(X);
        g_tab = tab, frames(2);
        lib_ends(MODLIB_SET_FAILED, MODLIB_WHY_KEPT_YOURS);
        frames(4);
        check(seen("Avail A: Left as it was: you kept the folder"), "the tab says it");
    }
    start();
    go("avail-a");
    press(X);
    open_page(0), page_note.clear();
    lib_ends(MODLIB_SET_FAILED, MODLIB_WHY_KEPT_YOURS);
    frames(4);
    check(page_note.find("Avail A: Left as it was") == 0, "a mod's page is told");
    page_row = -1;
}

// What an install asks about again went away while the menu was closed.
static void a_changed_install_whose_mod_is_gone() {
    start();
    add("avail-c", "Avail C", 0, CAT_F_AVAILABLE);
    frames(2);
    go("avail-b"), press(X);
    go("avail-a"), press(X);
    catalog_window_hide();
    needs("avail-a", "avail-c");
    lib_ends(MODLIB_SET_DONE);
    frames(8);
    CatQueueStatus s;
    check(cat_queue_status(&s) == CAT_QUEUE_CHANGED, "it needs more now");
    memmove(rows + 3, rows + 4, sizeof *rows * (size_t)(row_count - 4)), row_count--, gen++;
    catalog_window_show(false);
    frames(6);
    check(!seen("Install Avail A?") && seen("Avail A was not installed.") && cat_queue_status(&s) == CAT_QUEUE_IDLE, "gone: the note says so, nothing asks");
}

static void the_list_of_updates() {
    start();
    rows[2].flags |= CAT_F_UPDATE, snprintf(rows[2].update_version, sizeof rows[2].update_version, "2.0");
    gen++;
    frames(3);
    news["gamma"] = "Fog in caves.";
    CatRow *e = add("epsilon", "Epsilon", 1, CAT_F_UPDATE);
    snprintf(rows[2].version, sizeof rows[2].version, "1.0"), snprintf(e->version, sizeof e->version, "1.0"), snprintf(e->update_version, sizeof e->update_version, "1.1");
    rows[2].size = 9 << 20, e->size = 12 << 20;
    CatRow *h = add("by-hand", "By hand", 1, CAT_F_UPDATE_PAGE);
    snprintf(h->homepage, sizeof h->homepage, "https://example.org/x");
    gen++, g_filter.category = 2;
    frames(3);
    click("Updates");
    frames(3);
    check(g_filter.chips == CAT_CHIP_UPDATE && g_filter.category < 0 && seen("Gamma") && !seen("Alpha"), "a list of its own, that nothing narrows");
    check(seen("2 updates, 21 MB") && seen("Update all"), "how many, and their size");
    check(seen("1.0 -> 2.0") && seen("9 MB") && seen("Fog in caves.") && seen("The author gives no list of changes."), "each with what's new");
    check(seen("newer version on its own page"), "one the game can't fetch");
    check(!seen("Search") && !seen("Category"), "no pick lists");
    go("gamma");
    press(ImGuiKey_GamepadDpadDown), press(ImGuiKey_GamepadDpadDown);   // from the chip the mouse pressed to the rows
    go("gamma");
    check(seen("Update this one") && seen("Open"), "the footer");
    press(X);
    check(installs == 1 && last_install == "gamma" && seen("Updating..."), "X updates it at once");
    rows[2].flags &= ~CAT_F_UPDATE, memcpy(rows[2].version, "2.0", 4), gen++;
    set.state = MODLIB_SET_DONE, lib.state = MODLIB_IDLE;
    frames(4);
    check(seen("Gamma") && seen("updated") && seen("1 update, 12 MB") && !rows[2].on, "it stays in the list, done, and off as it was");
    needs("beta", "epsilon"), snprintf(rows[1].needs[0].range, sizeof rows[1].needs[0].range, "1.0"), gen++;
    go("epsilon"), press(X);
    check(installs == 1 && seen("Epsilon can't be updated now") && seen("Beta works only with version 1.0"), "one that another mod holds back says so");
    press(A);
    click("Update all");
    check(installs == 1 && seen("Epsilon: Beta works only"), "Update all names what it leaves out");
    rows[1].need_count = 0, gen++, frames(2);
    click("Update all");
    frames(2);
    check(installs == 2 && last_install == "epsilon", "Update all");
    rows[row_count - 2].flags &= ~CAT_F_UPDATE, gen++;
    set.state = MODLIB_SET_DONE, lib.state = MODLIB_IDLE;
    frames(4);
    check(rows[row_count - 2].on && seen("newer version on its own page") && !seen("Everything is up to date.") && !seen("Update all"), "one is left, on its own page");
    h->flags = 0, gen++, frames(2);
    check(seen("Everything is up to date."), "done");
    click("All");
    check(!g_filter.chips && seen("Search"), "another chip leaves the list");
}

static void load_order_hints() {
    start();
    g_tab = TAB_LOAD_ORDER;
    pad_page = true;
    order_state = ModsOrderState{};
    press(UP);
    check(!seen("Pick up") && !seen("Turn off") && seen("Back"), "elsewhere on the tab: no hint for a row");
    order_state.row = order_state.move = order_state.off = true;
    frames(2);
    check(seen("Pick up") && seen("To the top / bottom") && seen("Turn off") && !seen("Notes") && seen("Tabs") && seen("Back"), "on a row");
    order_state.has_note = true;
    frames(2);
    check(seen("Notes"), "with a note beside it");
    order_state.move = false;
    frames(2);
    check(!seen("Pick up") && !seen("To the top") && seen("Turn off"), "the only mod: it can't be moved");
    order_state = ModsOrderState{};
    order_state.held = true;
    frames(2);
    check(seen("Carry") && seen("Top / bottom") && seen("Put down") && seen("Put back") && !seen("Tabs") && !seen("Turn off"), "held");
    press(ImGuiKey_GamepadR1);
    press(ImGuiKey_GamepadL1);
    press(ImGuiKey_GamepadL1);
    check(g_tab == TAB_LOAD_ORDER, "LB / RB do nothing while a mod is held");
    // B: the page lets go of it on that press, and the window stays
    ImGui::GetIO().AddKeyEvent(B, true);
    order_state.held = true;
    frames(1);
    order_state.held = false;
    ImGui::GetIO().AddKeyEvent(B, false);
    frames(2);
    check(g_shown, "B put it back: the window is still open");
    order_state.held = order_state.dragged = true;
    frames(2);
    check(seen("Put back") && !seen("Carry") && !seen("Put down"), "dragged: only what works then");
    order_state = ModsOrderState{};
    let_go = 0;
    press(B);
    check(!g_shown && let_go == 1, "the next B closes the window, which lets go of a mod");
    start();
    let_go = 0;
    catalog_window_hide();
    check(let_go == 1, "so does F1");
    // one part of a mod, from its page
    start();
    sets[0] = CatSetting{}, sets[0].row = 0, set_count = 1, snprintf(sets[0].key, sizeof sets[0].key, "loot"), snprintf(sets[0].label, sizeof sets[0].label, "Loot"), snprintf(sets[0].stored, sizeof sets[0].stored, "b:1");
    calls.clear(), catalog_window_set_part(0, "loot", 0);
    check(calls == " -loot", "the part alone");
    catalog_window_set_part(0, "gone", 0), catalog_window_set_part(1, "loot", 0);
    check(calls == " -loot", "one that isn't there: nothing");
    refuse_id = "loot", refuse_why = MODLIB_WHY_CANT_WRITE, catalog_window_set_part(0, "loot", 1), frames(3);
    check(seen("Loot stayed as it was: The mods folder could not be written to."), "refused: the part by name");
    // Turn off with no save at stake goes straight ahead, and a refusal has its reason
    start();
    g_tab = TAB_LOAD_ORDER;
    refuse_id = "beta", refuse_why = MODLIB_WHY_CANT_WRITE;
    check(load_order_off("beta"), "the catalog's mod is the window's to turn off");
    frames(3);
    check(seen("Beta stayed as it was: The mods folder could not be written to."), "refused: the reason, on that tab");
    refuse_id.clear();
    check(!load_order_off("not-listed"), "a mod the catalog doesn't list is the page's");
}

// A change that says something about the player's saves is asked first; one that saves need goes off only after a yes, and the
// cursor starts on No.
static void saves_are_asked_about() {
    start();
    rows[1].on = 0, has_say = "beta";
    go("beta"), calls.clear();
    press(X), frames(3);
    check(calls.empty() && seen("saves: 1 sentence, 0 saves"), "on: its sentence first");
    press(A);
    check(calls == " +beta", "the cursor starts on Yes");
    has_say = NULL, saves_need = 2, calls.clear(), frames(3);
    press(X), frames(3);
    check(calls.empty() && seen("saves: 0 sentence, 2 saves"), "off with saves that need it: asked");
    press(A);
    check(calls.empty(), "the cursor starts on No");
    press(X), frames(3), press(UP), press(A);
    check(calls == " -beta", "yes: off");
    // Load order's Turn off
    start(), calls.clear();
    g_tab = TAB_LOAD_ORDER, frames(4);
    check(load_order_off("beta"), "the catalog's mod");
    frames(4);
    check(calls.empty() && seen("saves: 0 sentence, 2 saves"), "asked first");
    press(A);
    check(calls.empty(), "No");
    refuse_id = "beta", refuse_why = MODLIB_WHY_CANT_WRITE;
    load_order_off("beta"), frames(4), press(UP), press(A), frames(2);
    check(seen("Beta stayed as it was: The mods folder could not be written to."), "refused after the yes: said on that tab");
    refuse_id.clear(), saves_need = 0;
}

// The same before a file is installed: one found in Downloads, one of the library that was picked, one nobody knows.
static void files_say_it_too() {
    start();
    own_plan = [](int row, CatGetPlan *p) {
        memset(p, 0, sizeof *p), p->n = p->fetch = 1;
        snprintf(p->item[0].id, CAT_ID, "%s", rows[row].id), snprintf(p->item[0].name, CAT_NAME, "%s", rows[row].name);
        return p->item[0].act = CAT_GET_INSTALL, 1;
    };
    own_files = [](int row, const CatGetPlan *) {
        ModFile *f = (ModFile *)calloc(1, sizeof *f);
        return snprintf(f->row.id, sizeof f->row.id, "%s", rows[row].id), f;
    };
    // another mod's question first: beta goes off for it, which saves need
    CatRow *b = &rows[cat_find("avail-b")];
    needs("avail-b", "avail-a"), b->conflict_count = 1, snprintf(b->conflicts[0].id, CAT_ID, "beta"), saves_need = 2, has_say = "avail-a", gen++, frames(3);
    catalog_queue_ask(cat_find("avail-b")), frames(3);
    check(seen("saves: 1 sentence, 2 saves"), "a question with both");
    press(B), saves_need = 0, has_say = NULL;
    catalog_queue_files(cat_find("avail-a")), frames(3);
    check(seen("Install Avail A?") && !seen("saves:"), "the next one, of a file from Downloads: nothing of the one before");
    press(A);
    check(handed == 1 && handed_id == "avail-a", "and the cursor on its first answer");
    lib_ends(MODLIB_SET_DONE), frames(4);
    check(rows[cat_find("avail-a")].on, "on");
    start(), has_say = "avail-a";
    catalog_queue_files(cat_find("avail-a")), frames(3);
    check(seen("saves: 1 sentence, 0 saves"), "its own sentence, when it has one");
    press(B), own_plan = NULL, own_files = NULL;

    // picked: a file of the library
    file("a.zip", MOD_FILE_IS_ZIP, "avail-a", "Avail A"), file("beta.zip", MOD_FILE_IS_ZIP, "beta", "Beta"), file("map.zip", MOD_FILE_IS_ZIP);
    press(VIEW), press(A);
    check(seen("Install Avail A?") && seen("saves: 1 sentence, 0 saves"), "a picked file of the library: its row's sentence");
    has_say = NULL, frames(2);
    check(seen("Install Avail A?") && !seen("saves:"), "none, no line");
    press(B), has_say = "beta", rows[1].on = 0, rows[1].flags |= CAT_F_UPDATE_PAGE, snprintf(rows[1].version, sizeof rows[1].version, "1.0"), gen++, frames(3);
    press(DOWN), press(A);
    check(seen("Update Beta?") && !seen("saves:"), "an update turns nothing on");
    press(B);

    // one nobody knows: only its mod.json does, once it is here
    memset(&the_file, 0, sizeof the_file), the_file.read = 1;
    snprintf(the_file.row.id, sizeof the_file.row.id, "map"), snprintf(the_file.row.name, sizeof the_file.row.name, "Map");
    press(DOWN), press(A), reading = MOD_FILE_READ, frames(5);
    check(seen("Install Map?") && !seen("saves:"), "nothing is known of it yet");
    press(A);
    check(handed == 1 && handed_id == "map", "Install and turn on");
    add("map", "Map", 0, 0)->saves_which = 1, lib_ends(MODLIB_SET_DONE), frames(4);
    check(!rows[cat_find("map")].on && seen("Map is installed but still off. Every save will need it."), "it stays off, and why");
    press(VIEW), has_say = "map", the_file.replaces = 1;
    press(DOWN), press(DOWN), press(A), reading = MOD_FILE_READ, frames(5);
    check(seen("It takes the place of the one that is here.") && seen("saves: 1 sentence, 0 saves"), "the same file again: now it is known");
    press(A), lib_ends(MODLIB_SET_DONE), frames(4);
    check(rows[cat_find("map")].on, "and a yes turns it on");
    has_say = NULL, the_file.replaces = 0;
}

static void add_note(int kind, const char *name, const char *more) {
    ModLibNote n = {};
    n.error = kind != MODLIB_NOTE_MOVED, n.kind = kind;
    snprintf(n.name, sizeof n.name, "%s", name), snprintf(n.more, sizeof n.more, "%s", more);
    notes.push_back(n), notes_generation++;
}

// What was put in mods/ by hand and isn't read, and mods past the most the list holds: a line over the cards, and a box.
static void what_the_mods_folder_says() {
    start();
    check(!seen("mods folder"), "nothing to say: no line");
    add_note(MODLIB_NOTE_ARCHIVE, "Fog Lamps.zip", "");
    add_note(MODLIB_NOTE_NO_MOD, "Holiday pictures", "");
    add_note(MODLIB_NOTE_OTHER_GAME, "Red Cap", "0100000000010000");
    add_note(MODLIB_NOTE_MOVED, "My Mod", "my-mod");
    left_out = 8;
    frames(3);
    check(seen("Notes about your mods folder: 5") && seen("Alpha"), "the line, over the cards");
    for (int i = 0; i < 6 && g_ctl_word != UI_CAT_HINT_OPEN; i++) press(UP);
    check(g_ctl_word == UI_CAT_HINT_OPEN, "the pad reaches it");
    press(X);
    check(!seen("Holiday pictures") && !set_on_calls, "X is not its key");
    press(A);
    check(seen("Fog Lamps.zip is not a mod yet") && seen("\"Holiday pictures\" is not read: it has no romfs folder") &&
              seen("another game (title ID 0100000000010000)") && seen("\"My Mod\" is now the mod my-mod") &&
              seen("lists at most 512 mods. Not listed: 8"), "A: all of them");
    press(B);
    check(g_shown && !seen("Fog Lamps.zip"), "B shuts the box alone");
    press(A), press(A);
    check(g_shown && !seen("Fog Lamps.zip"), "and so does OK");
    for (int i = 0; i < 6; i++) add_note(MODLIB_NOTE_TWO_ROMFS, "Twice", "");
    press(A);
    check(seen("on F1 > Mods: 4"), "more than fit: where the rest is");
    press(B);
    notes.clear(), notes_generation++, left_out = 0;
    frames(3);
    check(!seen("mods folder") && g_cursor_card >= 0, "all sorted out: the line goes, and the cursor to the cards");
}

static void x_switches_and_a_opens() {
    start();
    go("gamma"), press(X);
    check(rows[2].on && set_on_calls == 1 && seen_calls == 1, "X turns it on, and it is not new any more");
    press(ImGuiKey_Space);
    check(!rows[2].on, "Space turns it off");
    press(A);
    check(page_row == 2 && set_on_calls == 2, "A opens its page");
    press(X);
    check(rows[2].on, "where X switches it too");
    press(B);
    check(page_row < 0 && g_shown, "B: the cards");
    click("Gamma");
    check(page_row == 2 && set_on_calls == 3, "a click opens it too");
    press(B), press(ImGuiKey_Enter);
    check(page_row == 2, "and Enter");
    refuse_id = "gamma", press(X);
    check(page_note.find("Gamma stayed as it was") != std::string::npos && rows[2].on, "a refusal is told on the page");
    refuse_id.clear(), press(X);
    check(page_note.empty() && !rows[2].on, "and gone once the switch works");
    job_id = rows[2].id, job.state = CAT_JOB_UPDATING, busy = true, busy_with = "Gamma";
    const std::string over_grid = g_note;
    press(X);
    check(page_note.find("Gamma") != std::string::npos && g_note == over_grid && !rows[2].on, "its files are being replaced: told on the page");
    job_id.clear(), busy_with.clear(), busy = false, job.state = CAT_JOB_NONE;
}

// LB / RB on a page go through the order the grid had when it opened, whatever changes under it.
static void a_page_keeps_its_neighbors() {
    start();
    rows[1].flags |= CAT_F_NEW, gen++;
    frames(4);
    static int order[CAT_MODS_MAX];
    const int n = list_rows(order, NULL);
    int at = 0;
    for (int i = 0; i < n; i++) if (order[i] == 1) at = i;
    const int next = order[(at + 1) % n], before = order[(at + n - 1) % n];
    go("beta");
    press(A);
    check(page_row == 1, "beta's page");
    frames(2);
    rows[1].flags &= ~(unsigned)CAT_F_NEW, rows[1].on = !rows[1].on, gen++;   // the marks of the last look go; it changes its place
    static int fresh[CAT_MODS_MAX];
    const int m = cat_query(&g_filter, (CatSort)g_sort, fresh, CAT_MODS_MAX);
    int now_at = 0;
    for (int i = 0; i < m; i++) if (fresh[i] == 1) now_at = i;
    check(fresh[(now_at + 1) % m] != next || fresh[(now_at + m - 1) % m] != before, "the order did change (or this checks nothing)");
    press(ImGuiKey_GamepadR1);
    check(page_row == next, "RB: the neighbor it had at the opening");
    press(ImGuiKey_GamepadL1);
    press(ImGuiKey_GamepadL1);
    check(page_row == before, "LB: the one before it");
    // a link opened a mod: that page has no neighbors, and LB leads nowhere
    start();
    g_filter.chips = CAT_CHIP_ON;
    frames(4);
    const int on = list_rows(order, NULL);
    check(on >= 2, "two mods are on");
    int out = -1;
    for (int i = 0; i < row_count && out < 0; i++) if (!rows[i].on) out = i;
    g_focus = order[on - 1];
    open_page(g_focus, BACK_GRID, true);
    frames(2);
    page_row = out;
    frames(2);
    press(ImGuiKey_GamepadL1), press(ImGuiKey_GamepadR1);
    check(page_row == out, "LB and RB on a linked page");
    press(B);
    check(page_row == order[on - 1], "B: the page that led there");
    press(ImGuiKey_GamepadL1);
    check(page_row == order[on - 2], "whose neighbors are back");
}

// The strip over a page: the mods beside it by name, its place in the list, a click on a side.
// B from a page puts the cursor on its mod's card, also when that is the card the page was opened from.
static void a_closed_page_gives_the_cursor_back() {
    start();
    for (int steps = 0; steps < 2; steps++) {
        for (int i = 0; i < 2; i++) {
            const int row = i ? cat_find("gamma") : 0;
            go(rows[row].id);
            check(g_focus == row, "the cursor is on the card");
            press(ImGuiKey_GamepadFaceDown);
            check(catalog_page_shown(), "A opens its page");
            if (steps) press(ImGuiKey_GamepadR1), press(ImGuiKey_GamepadL1);
            frames(30);
            press(ImGuiKey_GamepadFaceRight);
            frames(5);
            check(!catalog_page_shown() && g_focus == row, steps ? "stepped away and back: the cursor is on the card" : "back: the cursor is on the card");
        }
    }
}

// An install lands under an open page and the rows get other numbers: the way back is the mods', not the numbers'.
static void the_way_back_outlives_a_rebuild() {
    start();
    g_focus = 0;
    open_page(0);
    frames(2);
    page_row = 1;   // a link to Beta
    frames(2);
    check(g_page_depth == 1, "Beta's page, opened from Alpha's");
    memmove(rows + 1, rows, sizeof *rows * (size_t)row_count), row_count++;
    snprintf(rows[0].id, sizeof rows[0].id, "aaa"), snprintf(rows[0].name, sizeof rows[0].name, "Aaa");
    gen++, page_row = 2;   // the page follows its mod
    frames(3);
    check(g_page_depth == 1, "the new number is no new page");
    press(B);
    check(page_row == 1 && !strcmp(rows[page_row].id, "alpha"), "B: Alpha");
    press(B);
    check(page_row < 0 && g_shown, "then the cards");
    // the mod it came from is gone
    start();
    open_page(0);
    frames(2);
    page_row = 1;
    frames(2);
    memmove(rows, rows + 1, sizeof *rows * (size_t)--row_count), gen++, page_row = 0;
    frames(2);
    press(B);
    check(page_row < 0 && g_shown, "its page can't come back: the cards");
}

// Opened by its id from What's New: B goes back there, and no mods stand beside it.
static void a_page_opened_from_elsewhere() {
    start(), catalog_window_hide();
    catalog_window_open_mod("beta"), frames(4);
    check(g_shown && page_row == 1 && !seen(" of 5"), "its page, without the strip");
    press(ImGuiKey_GamepadR1);
    check(page_row == 1, "RB leads nowhere");
    press(B);
    check(page_row < 0 && !g_shown, "B: the window closes, What's New is under it");
    start(), go("beta"), press(A), frames(2);
    check(seen(" of 5") && seen("LB"), "from the cards it has them");
    // What's New's page, then the cards by its author: from there on B goes back to the cards
    start();
    catalog_window_open_mod("beta"), frames(4);
    catalog_window_more_by("TechnoOerba"), frames(4);
    check(g_shown && page_row < 0, "more by: the cards");
    open_page(2), frames(4);
    check(page_row == 2, "a page from there");
    press(B);
    check(g_shown && page_row < 0, "B: the cards again, not What's New");
    press(B);
    check(!g_shown && !g_back_to_pad, "B: What's New, and F1's banner doesn't take the cursor");
    // the first look of a run: nothing is read yet, then the folder's mods, then the library's
    start(), catalog_window_hide();
    const uint64_t was = gen;
    const int had = row_count, lib_was = library;
    gen = 0, row_count = 0, library = CAT_LIBRARY_READING;
    catalog_window_open_mod("beta"), frames(4);
    check(g_shown && page_row < 0 && seen(menu_text(UI_MODS_LOADING)) && !seen(menu_text(UI_CAT_NO_MATCH)), "it says the mods are being read");
    check(!seen(menu_text(UI_CAT_HINT_TOGGLE)) && seen(menu_text(UI_CAT_HINT_BACK)), "with nothing to turn on");
    press(B);
    check(!g_shown, "B while it waits: What's New");
    catalog_window_open_mod("beta"), frames(4);
    a_holds = 0, gen = was + 1, row_count = had, frames(4);
    check(page_row == 1, "its page, as soon as it is listed");
    check(a_holds == 1, "an A pressed while it waited does nothing there");
    press(B);
    check(!g_shown, "B: What's New");
    // another tab while it waits, Ctrl+F's / and Install from a file: no page behind the tab, nothing in the search box later
    gen = 0, row_count = 0;
    catalog_window_open_mod("beta"), frames(4);
    bars = 0, frames(2);
    check(!bars, "no Restart button for another A to press");
    press(ImGuiKey_Slash);
    check(!g_search_focus, "no search box to go to yet");
    press(VIEW);
    check(!ImGui::IsPopupOpen((const char *)NULL, ImGuiPopupFlags_AnyPopupId) && !seen(menu_text(UI_CAT_FILE_FROM_FILE)), "no file list for the page to open over");
    press(ImGuiKey_GamepadR1), gen = was + 2, row_count = had, frames(4);
    check(g_tab == TAB_COLLECTIONS && page_row < 0 && !g_open_id[0], "another tab: no page comes behind it");
    press(B);
    // one that is nowhere: the cards, once the library has answered
    catalog_window_open_mod("nowhere"), frames(200);
    check(g_open_id[0] && page_row < 0, "the library is still being read");
    library = lib_was, frames(200);
    check(!g_open_id[0] && g_shown && page_row < 0 && seen("Alpha"), "then the cards");
    check(bars > 0, "and the restart bar again");
    press(B);
    check(!g_shown && !g_back_to_pad, "B: What's New");
}

// F1 > Game, where features that are mods now had their rows.
static void f1_game_says_where_they_went() {
    start();
    snprintf(rows[0].author, sizeof rows[0].author, "Ann");
    catalog_window_hide();
    const uint64_t read = gen;
    const int n = row_count;
    game_page = true, moved_focus.clear(), gen = 0, row_count = 0;
    frames(3);
    check(moved_rows.empty() && game_page_height > 0, "the first look, before the mods are read: no notice yet, and its room is kept");
    gen = read, row_count = n, frames(3);
    check(game_page_height == 0, "once they are read the notices stand there alone");
    check(moved_rows == "Alpha: now in the Mod Catalog\nGamma: now in the Mod Catalog\nBeta: now in the Mod Catalog\n",
          "a notice for each that is installed, on or off, in the order asked for; none for the others");
    check(moved_focus.empty() && set_on_calls == 0, "they take no cursor and change nothing");
    moved_press = "##mv_gamma";
    frames(4);
    check(g_shown && page_row == 2, "A opens its page");
    press(B);
    check(!g_shown && page_row < 0 && moved_focus == "##mv_gamma", "B: back on F1 > Game, on its notice");
    check(!g_back_to_pad, "nothing is left for F1 > Mods to take the cursor with");
    // to the cards from there: a page of theirs goes back to them, and they go back to F1 > Game
    moved_press = "##mv_gamma", moved_focus.clear(), frames(4);
    catalog_window_more_by("Ann"), frames(4);
    go("alpha"), press(A), press(B);
    check(g_shown && page_row < 0, "a page from the cards: B goes back to the cards");
    press(B);
    check(!g_shown && moved_focus == "##mv_gamma" && !g_back_to_pad, "B on the cards: F1 > Game");
    // F1 goes out of sight right after (What's New alone): the notice doesn't ask for the cursor when F1 is back later
    game_page = false, frames(10);
    game_page = true, moved_focus.clear(), frames(2);
    check(moved_focus.empty(), "F1 > Game drawn again later: the cursor is left alone");
    game_page = false;
}

// More by, on a page: the cards of that author.
static void more_by_an_author() {
    start();
    snprintf(rows[1].author, sizeof rows[1].author, "Ann"), snprintf(rows[2].author, sizeof rows[2].author, "Ann"), gen++, frames(3);
    go("beta"), press(A);
    catalog_window_more_by("Ann"), frames(4);
    check(page_row < 0 && seen("Beta") && seen("Gamma") && !seen("Alpha"), "the cards, the author's alone");
}

static void what_it_needs_is_asked() {
    start();
    needs("gamma", "beta"), rows[1].on = 0, gen++;
    go("gamma"), press(X);
    check(seen("Turn on Gamma?") && seen("Beta") && !set_on_calls, "asked first");
    press(B);
    check(!seen("Turn on Gamma?") && g_shown && !set_on_calls, "B: nothing changes, the window stays");
    press(X), press(A);
    check(rows[1].on && rows[2].on, "yes: both");
    start();
    needs("gamma", "nowhere"), go("gamma"), press(X);
    check(seen("Needs nowhere: not installed"), "what can't be: said");
    press(A);
    check(!set_on_calls && !rows[2].on, "and nothing went on");
}

static void a_box_answers_the_first_press() {
    const struct { ImGuiKey open, answer; const char *what; } ways[] = {
        {X, A, "a pad: the first A answers"}, {ImGuiKey_Space, ImGuiKey_Enter, "a keyboard: the first Enter answers"}};
    for (const auto &w : ways) {
        start();
        needs_too = "alpha", go("beta");
        press(w.open), press(B);
        ImGui::SetNavCursorVisible(false);
        press(w.open);
        check(seen("Turn off Beta?") && !set_on_calls, "the box is up");
        press(w.answer);
        check(set_on_calls == 2 && !seen("Turn off Beta?"), w.what);
    }
    start();   // X opens it and stays down
    needs_too = "alpha", go("beta");
    ImGui::GetIO().AddKeyEvent(X, true), frames(90);
    check(seen("Turn off Beta?") && !set_on_calls, "the X that opened the box does not answer it, held for long");
    ImGui::GetIO().AddKeyEvent(X, false), frames(4);
    check(seen("Turn off Beta?") && !set_on_calls, "nor let go");
    press(A);
    check(set_on_calls == 2, "A does");
}

static void the_caps_are_of_the_device_in_use() {
    for (const bool pad : {true, false, true}) {
        start();
        catalog_window_hide(), frames(3);
        press(pad ? A : ImGuiKey_Enter);
        catalog_window_show(), frame();
        check(seen("Ctrl+F") != pad, pad ? "opened with a pad: its buttons at once" : "opened with a key: the keys");
    }
}

static void switched_cards_stay() {
    start();
    g_filter.chips = CAT_CHIP_ON;
    frames(4);
    go("beta");
    press(X);
    check(!rows[1].on && seen("Beta"), "turned off under the On filter, the card stays");
    check(g_away[1] && g_focus == 1, "dimmed, the cursor on it");
    press(X);
    check(rows[1].on && rows[0].on && !g_away[1], "X again undoes the same mod");
    press(X);
    // the rows are built anew with one more in front: the cursor stays on its mod
    memmove(rows + 1, rows, sizeof *rows * (size_t)row_count), row_count++;
    snprintf(rows[0].id, sizeof rows[0].id, "aaa"), snprintf(rows[0].name, sizeof rows[0].name, "Aaa");
    gen++;
    frames(4);
    press(X);
    check(rows[2].on && rows[0].on && rows[1].on, "also when the rows moved");
    press(X);
    g_filter.chips = 0;
    frames(3);
    g_filter.chips = CAT_CHIP_ON;
    frames(4);
    check(!seen("Beta"), "gone once the filter changes");
    // no filter: the order holds too (the default order puts mods that are on first)
    start();
    snprintf(rows[2].name, sizeof rows[2].name, "Aachen"), gen++;   // first by name once it is on
    frames(3);
    const float x = find_text("Aachen")->x, y = find_text("Aachen")->y;
    go("gamma");
    press(X);
    check(rows[2].on && find_text("Aachen")->x == x && find_text("Aachen")->y == y, "a card doesn't move when it is switched");
}

// A refused switch says which mod and why; the general words when nobody knows why.
static void a_refusal_says_why() {
    start();
    go("gamma");
    refuse_id = "gamma", refuse_why = MODLIB_WHY_CANT_WRITE;
    press(X);
    check(seen("Gamma stayed as it was: The mods folder could not be written to.") && !seen("refused the change"), "the list could not be written");
    refuse_why = MODLIB_WHY_LUA_LIMIT;
    press(X);
    check(seen("Gamma stayed as it was: Only 64 script mods"), "one Lua mod too many");
    refuse_why = 0;
    press(X);
    check(seen("Gamma stayed as it was: the mod refused the change"), "no reason known");
    refusal = MODLIB_WHY_CANT_WRITE;   // left by a switch nobody asked about, a profile's say
    press(X);
    check(seen("the mod refused the change"), "never another switch's reason");
    // an entry whose only part is no longer offered: that part's reason
    start();
    snprintf(rows[2].id, sizeof rows[2].id, "fhav6x-tweaks"), rows[2].flags |= CAT_F_PARTS;
    sets[0] = CatSetting{}, sets[0].row = 2, set_count = 1, snprintf(sets[0].key, sizeof sets[0].key, "all");
    refuse_id = rows[2].id, refuse_why = 0;
    go("fhav6x-tweaks"), press(X);
    check(seen("Gamma stayed as it was: Puts back older game data") && !seen("refused the change"), "the part's reason");
    // one of the mods the plan lists is the one refused
    start();
    needs_too = "alpha", refuse_id = "alpha", refuse_why = MODLIB_WHY_CANT_WRITE;
    go("beta");
    press(X);
    press(A);
    check(rows[1].on && seen("Alpha stayed as it was: The mods folder") && !seen("Beta stayed"), "the mod that was refused is named, and Beta stays on with it");
    needs_too = NULL;
}

static void off_is_a_filter() {
    start();
    click("Off");
    frames(3);
    check(g_filter.chips == CAT_CHIP_OFF && seen("Gamma") && !seen("Alpha") && !seen("Beta") && !seen("Avail A"), "Off: the installed mods that are not on, none that isn't here");
    check(kChips[2].chip == CAT_CHIP_OFF && cat_chip_count(CAT_CHIP_OFF) == 1 && cat_chip_count(CAT_CHIP_ON) == 2, "the counts");
    click("On");
    frames(3);
    check(g_filter.chips == CAT_CHIP_ON && seen("Alpha") && !seen("Gamma"), "On lets go of Off: no empty list");
    click("Off");
    g_filter.chips |= CAT_CHIP_ATTENTION;
    click("On");
    check(g_filter.chips == (CAT_CHIP_ON | CAT_CHIP_ATTENTION), "the other filters stay");
    click("On");
    check(g_filter.chips == CAT_CHIP_ATTENTION, "picked again: it goes");
}

static void the_banner_comes_whole() {
    start();
    installs_asked = 0;
    catalog_window_hide();
    const int all = row_count;
    pad_page = false, frames(2);
    pad_page = true, row_count = 0, covers_wait = true, gen++;
    frames(5);
    check(installs_asked > 0, "the first look at the banner starts the list");
    check(!seen("Open the Mod Catalog"), "nothing is said of mods not read yet");
    row_count = all, gen++, frames(5);
    check(!seen("Open the Mod Catalog"), "nor drawn while covers load");
    covers_wait = false, frame();
    check(seen("Open the Mod Catalog") && seen("3 mods, 2 on"), "then all of it in one frame");
    covers_wait = true, frames(3);
    check(seen("Open the Mod Catalog"), "a cover that comes later hides nothing");
    pad_page = false, frames(3), covers_wait = false, pad_page = true, frame();
    check(seen("Open the Mod Catalog"), "back with the covers still held: at once");
    pad_page = false, frames(3), covers_wait = true, pad_page = true, frames(30);
    check(!seen("Open the Mod Catalog"), "a cover that takes long");
    frames(40);
    check(seen("Open the Mod Catalog"), "is not waited for past a second");
    covers_wait = pad_page = false;
}

// A start without mods: its line stays above the strip of an install, which takes only the restart bar's place, and no mod is
// said to run.
static void without_mods_the_line_stays() {
    start();
    bar_waits = true;
    go("avail-a");
    check(times("[restart bar]") == 1 && marks() == 2 && !seen("Next start"), "a usual start: the restart bar, and a check mark on each of the two mods that are on");
    press(X);
    check(!seen("[restart bar]") && seen("Installing 1 of 1"), "the strip takes the bar's place");
    start();
    mod_boot_off_now = 1;
    go("avail-a");
    check(times("[without mods]") == 1 && times("Next start") == 2 && !marks(), "without mods: the line, and Next start on the cards of the mods that are on");
    press(X);
    check(times("[without mods]") == 1 && seen("Installing 1 of 1") && find_text("[without mods]")->y < find_text("Installing 1 of 1")->y, "the line stays above the strip");
    catalog_window_hide();
    pad_page = true;
    frames(4);
    check(seen("On from the next start with mods") && !seen("On now") && times("Next start") == 2 && !marks(), "F1 > Mods says so too");
    pad_page = false, bar_waits = false, mod_boot_off_now = 0;
}

static void a_check_mark_says_on() {
    start();
    go("gamma");
    check(marks() == 2 && words("On") == 1 && words("Off") == 1, "two on, one off; On and Off are only the filters");
    press(X);
    check(rows[2].on && marks() == 3, "turned on: it gets its mark");
    press(X);
    check(!rows[2].on && marks() == 2, "turned off: it loses it");
}

static void a_question_keeps_its_mods() {
    start();
    needs_too = "alpha";
    go("beta");
    press(X);
    check(seen("Turn off Beta?") && rows[1].on, "asked first");
    memmove(rows + 1, rows, sizeof *rows * (size_t)row_count), row_count++;   // the rows are built anew under the box
    snprintf(rows[0].id, sizeof rows[0].id, "aaa"), snprintf(rows[0].name, sizeof rows[0].name, "Aaa");
    gen++;
    frames(3);
    check(seen("Turn off Beta?"), "the same question");
    press(A);
    check(!rows[2].on && !rows[1].on && rows[0].on, "the answer is for the mods it named");
    needs_too = NULL;
}

static void filters_at_the_opening() {
    start();
    g_filter = CatFilter{CAT_CHIP_ON, CAT_CATEGORY_OTHER, "", "Beta", 0};
    frames(4), press(B);
    check(!g_shown, "B closes it");
    pad_page = true, frames(12);
    press(A);
    check(g_shown, "the banner has the cursor again, and A opens it");
    check(seen("Alpha") && seen("Gamma") && !g_filter.query[0] && g_filter.category < 0, "with no filters");
    // nothing passes: said, with a way out
    snprintf(g_filter.query, sizeof g_filter.query, "zzz"), frames(4);
    check(g_no_match && !seen("Gamma"), "no card");
    press(A), frames(3);
    check(seen("Gamma") && !g_filter.query[0], "A on Clear shows them again");
}

static void a_pads_search() {
    start();
    entries = 0, press(Y);
    check(entries == 1 && g_search_entry, "Y opens the menu's text entry");
    entry_text = "gam", entry_answer = 1, frames(12), entry_answer = 0;
    check(!g_search_entry && !strcmp(g_filter.query, "gam") && seen("Gamma") && !seen("Alpha"), "its answer is the search");
    press(X);
    check(rows[2].on, "with the cursor on the first result");
    press(Y), entry_text = "other", entry_answer = -1, frames(2), entry_answer = 0;
    check(!g_search_entry && !strcmp(g_filter.query, "gam"), "canceled: the search stays");
}

// A setting the search finds leads to its mod's page.
static void a_setting_leads_to_its_mod() {
    start();
    memset(sets, 0, sizeof sets), set_count = 1, sets[0].row = 1;
    snprintf(sets[0].key, sizeof sets[0].key, "speed"), snprintf(sets[0].label, sizeof sets[0].label, "Walking speed"), snprintf(sets[0].value, sizeof sets[0].value, "fast");
    gen++, snprintf(g_filter.query, sizeof g_filter.query, "walking"), frames(4);
    check(seen("Walking speed") && seen("fast"), "found by its label, with its value");
    snprintf(rows[1].tagline, sizeof rows[1].tagline, "walking"), gen++, frames(4);
    click("Walking speed"), frames(8);
    check(page_row == 1, "its mod's page");
    press(B), frames(4);
    check(page_row < 0 && !strcmp(g_filter.query, "walking"), "and back to what was found");
    rows[1].on = 0, gen++, g_filter.chips = CAT_CHIP_ON, frames(4);
    check(!seen("Walking speed"), "no setting of a mod the other filters leave out: picking it would lead to another card");
}

// What a mod clashes with goes off with it: after it, so nothing loses its place when the mod is refused, and before it only
// when there is no room for one more.
static void clashing_mods() {
    const auto go_on = [] { go("gamma"), press(X), press(A); };
    start();
    clashes[0] = "alpha";
    go_on();
    check(calls == " +gamma -alpha", "the mod goes on, then the one it clashes with off");
    start();
    clashes[0] = "alpha", refuse_id = "gamma";
    go_on();
    check(calls.empty() && rows[0].on, "refused: the one it clashes with is never touched");
    start();
    clashes[0] = "alpha", room = 2;
    go_on();
    check(calls == " -alpha +gamma" && !seen("stayed as it was"), "no room for one more: the one it clashes with makes some");
    start();
    clashes[0] = "alpha", clashes[1] = "beta", refuse_id = "beta", refuse_why = MODLIB_WHY_CANT_WRITE;
    go_on();
    check(calls == " +gamma -alpha -gamma +alpha" && rows[1].on && seen("Beta stayed as it was"), "one of them won't go off: all is as it was");
    // more are on than there is room for: neither can come back, and the note says so
    start();
    clashes[0] = "alpha", room = 1;
    go_on();
    check(calls == " -alpha" && seen("Alpha is off now and couldn't be turned on again. Gamma stayed as it was"), "one that can't come back is named");
    start();
    clashes[0] = "alpha", room = 1;
    go("gamma"), press(A), press(X), press(A);
    check(page_row == 2 && calls == " -alpha" && page_note.find("Alpha is off now and couldn't be turned on again. Gamma stayed") == 0, "on its page too");
    start();
    clashes[0] = "alpha", room = 1, rows[0].health = CAT_HEALTH_BLOCKED;
    go_on();
    check(calls.empty() && rows[0].on, "one that could not come back is not turned off to make room");
    // no room even then, and the one it clashes with has parts: those that were on come back, no others
    start();
    clashes[0] = "alpha", room = 2, rows[0].flags |= CAT_F_PARTS, set_count = 2;
    memset(sets, 0, sizeof sets);
    for (int i = 0; i < 2; i++) snprintf(sets[i].key, sizeof sets[i].key, "part-%d", i), snprintf(sets[i].stored, sizeof sets[i].stored, "b:%d", i);
    refuse_id = "gamma", refuse_why = MODLIB_WHY_LUA_LIMIT;
    go_on();
    check(calls == " -alpha +part-1" && rows[0].on && !rows[2].on && seen("Gamma stayed as it was: Only 64 script mods"), "refused again: the part that was on is on again");
}

// A mod that needs others goes on with all of them or not at all, and the box names whole mods.
static void all_or_nothing() {
    start();
    CatRow &r = rows[2];
    r.on = rows[0].on = rows[1].on = 0, r.need_count = 2, gen++;
    snprintf(r.needs[0].id, sizeof r.needs[0].id, "alpha"), snprintf(r.needs[1].id, sizeof r.needs[1].id, "beta");
    refuse_id = "beta", refuse_why = MODLIB_WHY_LUA_LIMIT;
    go("gamma");
    press(X);
    press(A);
    check(!r.on && !rows[0].on && !rows[1].on, "one it needs is refused: neither it nor the other stays on");
    check(seen("Beta stayed as it was: Only 64 script mods"), "and that one is named");
    refuse_id.clear();
    static int many[40];
    const int was = row_count;
    for (int &m : many) m = 1;
    snprintf(rows[1].name, sizeof rows[1].name, "A-mod-with-quite-a-long-name");
    pad_page = false;
    ImGui::NewFrame(), drawn.clear();
    ImGui::SetNextWindowSize(ImVec2(900, 700)), ImGui::Begin("##names"), kit::names_line(many, NULL, 40), ImGui::End(), ImGui::Render();
    std::string all;
    for (const Drawn &d : drawn) all += d.text + " ";
    int whole = 0;
    for (size_t at = 0; (at = all.find("A-mod-with-quite", at)) != std::string::npos; at++) whole++;
    char rest[32];
    snprintf(rest, sizeof rest, "and %d more", 40 - whole);
    check(whole > 5 && all.find(rest) != std::string::npos, "names that don't fit are counted");
    row_count = was;
}

static void our_missing_folder_is_said() {
    start();
    check(!seen(menu_text(UI_CAT_OURS_MISSING)), "nothing to say");
    missing_ours = 1, frames(2);
    check(seen(std::string(menu_text(UI_CAT_OURS_MISSING)).substr(0, 20).c_str()), "the build's own mods are not there");
}

// NEW or UPDATED, and Update available beside it: what fits on the cover, in every width a card may have.
static void the_tags_on_a_cover() {
    start();
    rows[0].flags |= CAT_F_NEW, rows[1].flags |= CAT_F_UPDATED | CAT_F_UPDATE, rows[2].flags |= CAT_F_UPDATE_PAGE;
    snprintf(rows[1].update_version, sizeof rows[1].update_version, "3.10");
    gen++, frames(3);
    check(times("NEW") == 1 && seen("UPDATED"), "one tag each");
    check(seen("Update available"), "also for a version that is only on the mod's own page");
    int whole = 0, plain = 0, alone = 0;
    for (float w = 60; w < 420; w += 4) {
        drawn.clear();
        ImGui::NewFrame();
        ImGui::Begin("card");
        kit::card_draw(ImGui::GetWindowDrawList(), &rows[1], ImVec2(0, 0), w, 1.0f, false, false);
        ImGui::End();
        ImGui::Render();
        const Drawn *tag = find_text("Update available"), *mark = find_text("UPDATED");
        check(tag != NULL, "an update always shows");
        if (tag && mark) check(tag->x > mark->x, "UPDATED first");
        if (!mark) alone++;
        else if (seen("Update available: 3.10")) whole++;
        else plain++;
    }
    check(whole && plain && alone, "both with the version, then without it, then the update alone");
    frames(2);
}

static void a_cards_words() {
    start();
    CatRow &r = rows[0];
    r.category = CAT_CATEGORY_QOL, r.cats = 1u << CAT_CATEGORY_QOL | 1u << CAT_CATEGORY_BATTLE;
    const int cat = times("Quality of life"), battle = times("Battle");
    snprintf(r.author, sizeof r.author, "Ann Author"), r.flags |= CAT_F_NEW;
    gen++, frames(3);
    check(times("Quality of life") == cat + 1 && times("Battle") == battle + 1 && seen("Ann Author"), "both categories and the author");
    check(times("NEW") == 1, "and that it is new");
    snprintf(r.author, sizeof r.author, "An author with a very long name, longer than any card is wide on any screen");
    gen++, frames(3);
    check(times("Quality of life") == cat + 1, "the first category stays with a long author");
    snprintf(r.tagline, sizeof r.tagline, "What it does"), gen++, frames(3);
    check(seen("What it does") && !seen("being made ready"), "its own words");
    r.making = 1, gen++, frames(3);
    check(seen("being made ready") && !seen("What it does"), "while the game makes it ready it says that");
}

static void what_waits_for_a_restart() {
    start();
    check(!seen("Next start") && !seen("[restart bar]"), "nothing waits");
    rows[0].waits = CAT_WAITS_SETTING, bar_waits = true;
    gen++, frames(3);
    check(times("Next start") == 1, "a setting that waits shows Next start on a row that applies live");
    check(times("[restart bar]") == 1, "the restart bar over the cards");
    bar_waits = false;
}

static void x_presses_nothing_else() {
    start();
    for (int i = 0; i < 5 && g_ctl_word != UI_CAT_FILTER; i++) press(UP);   // from the cards up to the chips
    check(g_ctl_word == UI_CAT_FILTER, "on a chip");
    press(ImGuiKey_GamepadDpadRight);
    const unsigned chips = g_filter.chips;
    press(X), press(ImGuiKey_Space);
    check(g_filter.chips == chips && !set_on_calls, "X and Space leave the filter as it is");
    press(A);
    check(g_filter.chips != chips, "A picks it");
}

// Ctrl+F and / put the text cursor in the search box, on top of what is there, and what is typed then is text, not the
// window's keys.
static void the_keyboard_finds_the_search() {
    ImGuiIO &io = ImGui::GetIO();
    for (int slash = 0; slash < 2; slash++) {
        start();
        go("beta");   // the cursor on a card, the pad used last
        if (!slash) io.AddKeyEvent(ImGuiMod_Ctrl, true);
        if (slash) io.AddKeyEvent(ImGuiKey_Slash, true), io.AddKeyEvent(ImGuiKey_Slash, false), io.AddInputCharacter('/'), frames(6);   // as the window sends it
        else press(ImGuiKey_F);
        if (!slash) io.AddKeyEvent(ImGuiMod_Ctrl, false), frames(2);
        check(io.WantTextInput, slash ? "/ goes to the search box" : "Ctrl+F goes to the search box");
        check(!g_filter.query[0], "the key that called it isn't in it");
        for (const char *c = "mi"; *c; c++) io.AddInputCharacter(*c), press((ImGuiKey)(ImGuiKey_A + (*c - 'a')));
        check(!strcmp(g_filter.query, "mi"), "letters typed there are text");
        press(ImGuiKey_Escape), press(ImGuiKey_Escape);
        check(!io.WantTextInput, "Esc lets go of it");
    }
    press(ImGuiKey_GamepadL3);
}

// Both places a mod is switched in look after the collections' notes.
static void collections_hear_of_switches() {
    start();
    int before = watched;
    frames(1);
    check(watched > before, "the window looks after the notes");
    catalog_window_hide();
    pad_page = true, before = watched;
    frames(1);
    check(watched > before, "and so does the launch pad");
    pad_page = false;
}

static void collections_say_what_x_does() {
    start();
    press(ImGuiKey_GamepadR1);
    check(seen("Turn on") && !seen("Turn off"), "Collections: no X while A does all there is");
    x_off = "Turn off";
    frame();
    const Drawn *a = find_text("Turn on"), *x = find_text("Turn off"), *tabs = find_text("LB/RB"), *back = find_text("Back");
    check(a && x && tabs && back && a->x < x->x && x->x < tabs->x && tabs->x < back->x, "with only some on, X turns off, beside A");
    x_off = NULL;
    a_on = NULL;
    frame();
    check(!seen("Turn on") && seen("LB/RB") && seen("Back"), "no collections: nothing to press A for");
    a_on = "Turn on";
    press(ImGuiKey_GamepadL1);
}

static void profiles_are_the_last_tab() {
    start();
    for (int i = 0; i < 3; i++) press(ImGuiKey_GamepadR1);
    check(seen("[profiles]") && seen("Select") && seen("Back") && !seen("Scroll"), "Profiles: its word beside A");
    long_list = true;
    frame();
    check(seen("Scroll"), "a list longer than its pane scrolls");
    long_list = false;
    const int before = polled;
    catalog_window_text_poll();
    check(polled == before + 1, "it hears what was typed");
    for (int i = 0; i < 3; i++) press(ImGuiKey_GamepadL1);
}

int main(void) {
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 800), io.DeltaTime = 1.0f / 60, io.IniFilename = NULL;
    menu_nav_setup();
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    io.Fonts->Build();
    the_library_has_cards();
    the_library_out_of_reach();
    a_mod_that_went_away();
    the_launch_pad();
    other_sites();
    needs_are_asked_about();
    a_question_comes_back();
    a_failure_asks();
    kept_is_no_failure();
    a_note_shows_on_every_tab();
    a_changed_install_whose_mod_is_gone();
    the_list_of_updates();
    load_order_hints();
    what_the_mods_folder_says();
    x_switches_and_a_opens();
    a_page_keeps_its_neighbors();
    a_closed_page_gives_the_cursor_back();
    the_way_back_outlives_a_rebuild();
    a_page_opened_from_elsewhere();
    f1_game_says_where_they_went();
    more_by_an_author();
    what_it_needs_is_asked();
    from_a_file();
    a_box_answers_the_first_press();
    the_caps_are_of_the_device_in_use();
    switched_cards_stay();
    a_refusal_says_why();
    off_is_a_filter();
    the_banner_comes_whole();
    a_check_mark_says_on();
    collections_hear_of_switches();
    collections_say_what_x_does();
    profiles_are_the_last_tab();
    without_mods_the_line_stays();
    a_question_keeps_its_mods();
    filters_at_the_opening();
    a_pads_search();
    a_setting_leads_to_its_mod();
    clashing_mods();
    all_or_nothing();
    our_missing_folder_is_said();
    saves_are_asked_about();
    files_say_it_too();
    the_tags_on_a_cover();
    a_cards_words();
    what_waits_for_a_restart();
    x_presses_nothing_else();
    the_keyboard_finds_the_search();
    ImGui::DestroyContext();
    if (!failures) printf("ok %d\n", checks);
    else printf("%d of %d checks failed\n", failures, checks);
    return failures;
}
