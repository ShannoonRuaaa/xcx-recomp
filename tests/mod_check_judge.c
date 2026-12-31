// What the game does with a mod, asked of the files that read it for real, for tests/mod_check_test.py: one line per
// reader and folder, and the author's notes (runtime/mod_notes.c) beside them. No game files, nothing started.
//
//   mod_check_judge <mods folder> <folder>...
//   mod_check_judge --check-mod <folder>             xcx.exe --check-mod itself (runtime/mod_check.c)
// For each folder: "mod <folder>", then
//   "numbers <1: left out> <why>"          mod_strict.c      a number of its own where only a name goes
//   "requires <0 met | 1 | 2 no list> <why>"  mod_state.c
//   "wasm <0 none, or ready | 1 to be made | 2 left out> <why>"  wasm_make.c   the library of its .wasm; without one the mod is left out
//   "state <1 read | 0 none | -1 not used>" mod_state.c      flags, regions, features
//   "rules <1 | 0 none | -1 left out> <why>" mod_rules.c     "logic"
//   "page <1 | 0 none | -1 refused> <why>" mod_page.c        "settings"
//   "was <1 | 0 none | -1 entries skipped> <how many>"  mod_was.c    old names, of a page that is taken
//   "card <1 | 0 not JSON> <coop> <version>|<author>"  mod_catalog_card.c, mod.ini's values too
//   "script <1 runs | 0 none | -1 refused> <version> <local> <why>"  mod_package.c, as if enabled.txt named it
//   "note <severity> <code> <effect> <file> <line> <key>"    mod_notes.c, in the order of the file
#include "../runtime/mod_rules.c"
#include "mod_catalog_notes.h"
#include "mod_check.h"
#include "mod_catalog_card.h"
#include "mod_internal.h"
#include "mod_json.h"
#include "mod_page.h"
#include "mod_strict.h"
#include "mod_was.h"
#include "romfs_mods.h"
#include "wasm_make.h"
#include "bdat_merge.h"
#include "dev_warp.h"
#include "feats.h"
#include "fs.h"
#include "game_field.h"
#include "test_hooks.h"
#include <stdarg.h>

static const char *mods_dir;
const char *romfs_mods_dir(void) { return mods_dir ? mods_dir : getenv("XCX_MOD_DIR"); }
int mod_tutorials_ask(const char *owner) { return (void)owner, 0; }   // no field here to open one on
// where a listed mod's pictures are (mod_catalog_paths.c): no list here
const CatRow *cat_row(int i) { return (void)i, NULL; }
int cat_source_file(int row, const char *rel, char *out, size_t cap) { return (void)row, (void)rel, (void)out, (void)cap, 0; }
int cat_remote_path(const char *id, const char *rel, char *out, size_t cap) { return (void)id, (void)rel, (void)out, (void)cap, 0; }
const char *romfs_mount_name(void) { return ""; }   // the game's files aren't mounted: only the mod's own are looked at
uint8_t *bdat_game_copy(const char *mount, const char *key, size_t *n, char *why, size_t cap) {
    (void)mount, (void)key, *n = 0;
    snprintf(why, cap, "no game");
    return NULL;
}
void rt_log(const char *fmt, ...) {   // on stderr, as main.c's: --check-mod has to keep it quiet itself
    va_list ap;
    va_start(ap, fmt), fputs("[host] ", stderr), vfprintf(stderr, fmt, ap), fputc('\n', stderr), va_end(ap);
}
void rt_fatal(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt), vfprintf(stderr, fmt, ap), va_end(ap);
    exit(3);
}
// what these files link to and no reader reaches
void rt_mods_shutdown(void) {}
int g_test_hooks;
const char *test_key(const char *name) { return (void)name, NULL; }
const char *cfg_get(const char *name) { return (void)name, NULL; }
unsigned cfg_version(void) { return 1; }
const char *cfg_value(const char *name) { return (void)name, NULL; }
const char *ov_language(void) { return "en"; }
int fs_save_busy(void) { return 0; }
const RtConfig *rt_config(void) { return NULL; }
uint64_t kern_now_ns(void) { return 1; }
void *mem_kernel_alloc(uint64_t size, uint64_t align) { return (void)size, (void)align, NULL; }
uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) { return (void)c, (void)fn, (void)n, 0; }
int rt_world_loaded(void) { return 0; }
int dev_warp_available(void) { return 0; }
uint32_t dev_warp_zone(void) { return 0; }
int field_hud_away(void) { return 0; }
int field_notice_up(void) { return 0; }
int feats_notice(uint64_t *a, uint32_t *t, uint32_t *v) { return (void)a, (void)t, (void)v, -1; }
int map_overlay_asked(void) { return 0; }
int map_overlay_can_load(float x, float z) { return (void)x, (void)z, 1; }
int avatar_beard_hooks_built(void) { return 1; }
int rt_mod_menu_capable(void) { return 1; }
int romfs_mods_enabled(char (*ids)[65], int cap) { return (void)ids, (void)cap, 0; }
int romfs_mods_numbered(char (*ids)[65], int cap) { return (void)ids, (void)cap, 0; }
int romfs_mods_unmet(const char *id, char *why, size_t cap) { return (void)id, (void)why, (void)cap, 0; }
int romfs_mods_set_folders(uint32_t *out, int cap) { return (void)out, (void)cap, 0; }
void romfs_mods_reload(void) {}
void romfs_mods_check_files(void) {}
static const RomfsModsBuilder *builder;
void romfs_mods_builder(const RomfsModsBuilder *b) { builder = b; }
uint32_t romfs_mods_generation(void) { return 1; }
int romfs_mods_at_title(void) { return 1; }
uint32_t romfs_mods_world_loads(void) { return 0; }
uint32_t romfs_mods_scene(void) { return 1; }
void romfs_mods_load_started(void) {}
void mod_safestart_save_loads(void) {}   // no crash to count here
void mod_status_set(const char *id, UiTextId text, const int32_t *args, int n) { (void)id, (void)text, (void)args, (void)n; }
void mod_status_clear(const char *id) { (void)id; }

static void count_one(void *n, const char *where, const char *why) { (void)where, (void)why, ++*(int *)n; }
static void quiet(const char *line) { (void)line; }

static char *slurp(const char *folder, const char *name, size_t *n) {
    char path[2000];
    uint64_t size = 0;
    snprintf(path, sizeof path, "%s/%s/%s", mods_dir, folder, name);
    char *b = (char *)plat_file_read(path, &size);
    *n = b ? (size_t)size : 0;
    return b;
}

static void rules(const char *folder) {
    char *text = NULL, err[300] = "";
    const char *logic = NULL;
    size_t n = 0;
    ModManifest man;
    int got = read_logic(folder, &text, &logic, &n), rule = 0;
    if (got < 0) snprintf(err, sizeof err, "not readable as JSON");
    else if (got && mod_manifest_look(folder, &man) != 1) got = -1, snprintf(err, sizeof err, "its mod.json can't be used");
    else if (got) {
        Logic *L = NULL;
        got = compile_logic(man.id, &man, logic, n, err, sizeof err, &rule, NULL, &L) ? 1 : -1;
        free(L);
        mod_manifest_free(&man);
    }
    free(text);
    printf("rules %d %s\n", got, err);
}

static void script(const char *folder) {
    char path[2000];
    static ModSnapshot shown;
    static const ModView none;
    mod_ui_reset(mods_dir);
    snprintf(path, sizeof path, "%s/enabled.txt", mods_dir);
    char line[80];
    const int k = snprintf(line, sizeof line, "%s\n", folder);
    if (!plat_file_write(path, line, (size_t)k)) exit(4);
    ModPlan *plan = mod_packages_read(mods_dir, quiet);
    mod_ui_snapshot(&shown);
    const ModView *view = shown.count ? &shown.mods[0] : &none;
    const int local = plan && plan->count == 1 && plan->mods[0].local;
    size_t in, jn;
    char *ini = slurp(folder, "mod.ini", &in), *json = slurp(folder, "mod.json", &jn);
    const int names = ini || (json && json_names_script(json, jn));
    printf("script %d %s %d %s\n", !names ? 0 : plan ? 1 : -1, view->version[0] ? view->version : "-", local, names ? view->diagnostic : "");
    free(ini), free(json);
    mod_packages_free(plan);
    remove(path);
}

int main(int argc, char **argv) {
    if (argc >= 2 && !strcmp(argv[1], MOD_CHECK_ARG)) return mod_check_run(argc == 3 ? argv[2] : NULL);
    if (argc < 3) return 2;
    mods_dir = argv[1];
    mod_capabilities_builtin();
    wasm_make_init(0, NULL);
    mod_capability_set("game-events", 1), mod_capability_set("chest-events", 1), mod_capability_set("mod-tutorials", 1), mod_capability_set("mod-rules", 1), mod_capability_set("mod-screens", 1), mod_rules_capabilities(1), mod_capability_set("creator-hairstyles", 1), mod_capability_set("creator-facial-hair", 1);   // boot.c's
    for (int a = 2; a < argc; a++) {
        const char *folder = argv[a];
        char why[600];
        int later;
        printf("mod %s\n", folder);
        const int bad = mod_strict_refused(folder, why, sizeof why, &later);
        printf("numbers %d %s\n", bad, why);
        const int unmet = mod_requires_unmet(folder, why, sizeof why);
        printf("requires %d %s\n", unmet, why);
        char dir[2000];
        snprintf(dir, sizeof dir, "%s/%s", mods_dir, folder);
        const int wasm = builder->state(dir, why, sizeof why);
        printf("wasm %d %s\n", wasm, why);
        ModManifest m;
        const int state = mod_manifest_look(folder, &m);
        printf("state %d\n", state);
        if (state == 1) mod_manifest_free(&m);
        rules(folder);

        size_t n, in;
        char *json = slurp(folder, "mod.json", &n), *ini = slurp(folder, "mod.ini", &in);
        ModView *v = calloc(1, sizeof *v);
        ModPageText *t = NULL;
        why[0] = 0;
        const int page = json ? mod_page_from_json(json, n, v, &t, why, sizeof why) : 0;
        int old = 0;
        ModWas *was = page > 0 ? mod_was_parse(json, n, v, count_one, &old) : NULL;
        printf("page %d %s\n", page, why);
        printf("was %d %d\n", old ? -1 : was != NULL, old);
        mod_was_free(was);
        mod_page_text_free(t), free(v);
        static CatRow row;
        cat_card_defaults(&row, folder);
        const int card = json ? cat_card_json(&row, json, n, "en", NULL, NULL) : 0;
        cat_card_ini(&row, ini, in, NULL, NULL);
        printf("card %d %s %s|%s\n", card, row.coop == CAT_COOP_BOTH ? "shared" : row.coop == CAT_COOP_LOCAL ? "local" : "unknown", row.version, row.author);
        free(json), free(ini);
        script(folder);
        static ModNotes notes;
        cat_notes_read_disk(folder, &notes);
        for (int i = 0; i < notes.count; i++) {
            const ModNote *x = &notes.note[i];
            static const char *const level[] = {"info", "warning", "error"};
            printf("note %s %s %s %s %d %s\n", level[x->severity], mod_note_code_name(x->code), mod_note_effect_name(x->effect),
                   x->file == MOD_FILE_INI ? "mod.ini" : "mod.json", x->line, x->key);
        }
    }
    return 0;
}
