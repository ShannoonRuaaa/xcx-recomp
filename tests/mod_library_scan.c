// The game's reading of the mods folder (runtime/mod_library.c: normalise and rescan) on its own, for
// tests/mods_manager_test.py, which compares it with XCX Setup's (installer/mods.py). Prints one line per note
// ("note <error> <text>") and per mod row ("row <id> <kind> <name>"). With an id and a game path, it also turns that
// mod on and asks runtime/romfs_mods.c for the path ("lookup <found> <host path>"). With XCX_MOD_INDEX, it reads that
// index as modlib_authors does and prints the Credits tab's mod authors ("authors <state>", then "author <author>|<mod name>").
//
//   mod_library_scan.exe                      the mods folder is XCX_MOD_DIR
//   mod_library_scan.exe <id> rom:/<path>
#include <stdarg.h>
#include "../runtime/mod_library.c"

void rt_log(const char *fmt, ...) { (void)fmt; }
void rt_mods_shutdown(void) {}
const char *mod_fetch(const char *url, const char *path, uint64_t max, void (*progress)(uint64_t, uint64_t, void *),
                      void *ctx) {
    (void)url; (void)path; (void)max; (void)progress; (void)ctx;
    return "offline";
}
const char *mod_zip_unpack_romfs(const uint8_t *zip, size_t n, const char *dir) {
    (void)zip; (void)n; (void)dir;
    return "not in this test";
}
// No game archive here: data tables two mods have are served from the top mod, as when they can't be merged.
#include "../runtime/bdat_merge.h"
int bdat_merge_serve(const char *mount, const char *key, const BdatModFiles *mods, int n, char *out, size_t cap) {
    (void)mount; (void)key; (void)mods; (void)n; (void)out; (void)cap;
    return 0;
}

int bdat_merge_serve_whole(const char *mount, const char *key, const BdatModFiles *mods, int n, char *out,
                           size_t cap) {   // nor placement files
    (void)mount; (void)key; (void)mods; (void)n; (void)out; (void)cap;
    return 0;
}
// No built-in mods here (runtime/builtin_mods.c).
int builtin_mods_ships(const char *id) {
    (void)id;
    return 0;
}
// No mod.json hand-out here (runtime/mod_ids.c): no mod's numbers move.
int mod_ids_moved(const char *mod, uint32_t kinds) {
    (void)mod;
    (void)kinds;
    return 0;
}
int mod_ids_set_of(uint32_t number, char *folder, size_t fcap, char *name, size_t ncap) {   // nor a region set's
    (void)number;
    (void)folder;
    (void)fcap;
    (void)name;
    (void)ncap;
    return 0;
}
void mod_ids_sets_start(void) {}
int mod_ids_rows_waiting(const char *mod, uint32_t *tables, int cap) {
    (void)mod;
    (void)tables;
    (void)cap;
    return 0;
}
void mod_ids_rows_end(const uint32_t *tables, const uint32_t *ends, int n, uint32_t gen) {
    (void)tables;
    (void)ends;
    (void)n;
    (void)gen;
}
uint32_t bdat_merge_name_hash(const char *s, size_t n) {
    (void)s;
    (void)n;
    return 0;
}
int bdat_merge_settle_rows(const char *mount, const char *key, const BdatModFiles *mods, int n, uint32_t *tables,
                           uint32_t *ends_out, int *nt, int cap) {
    (void)mount;
    (void)key;
    (void)mods;
    (void)n;
    (void)tables;
    (void)ends_out;
    (void)nt;
    (void)cap;
    return 1;
}
// nor a merge made ahead for the next start
// No requirements here (runtime/mod_state.c's mod_requires_unmet): every mod on is loaded.
int mod_requires_unmet(const char *folder, char *why, size_t cap) {
    (void)folder;
    if (why && cap) why[0] = 0;
    return 0;
}
// nor any mod checked for numbers (runtime/mod_strict.c)
int mod_strict_refused(const char *folder, char *why, size_t cap, int *later) {
    (void)folder; (void)why; (void)cap;
    if (later) *later = 0;
    return 0;
}
// nor any mod all or nothing (runtime/mod_whole.c)
const char *mod_whole_game_version(void) { return "1.4.3"; }
int mod_whole_reason(int unmet, const char *why, char *out, size_t cap) {
    (void)unmet, (void)why, (void)out, (void)cap;
    return 0;
}
int mod_whole_refused(const char *folder, char *why, size_t cap, int *later, int files) {
    (void)folder; (void)files;
    if (why && cap) why[0] = 0;
    if (later) *later = 0;
    return 0;
}
int bdat_merge_prepare(const char *mount, const char *key, const BdatModFiles *mods, int n) {
    (void)mount; (void)key; (void)mods; (void)n;
    return 0;
}
void bdat_merge_next_clear(void) {}
// the test hooks are off here (XCX_ROMFS_TRACE's call sits behind TEST_HOOKS_ON())
int g_test_hooks;
void test_romfs_trace(const char *key) { (void)key; }

// no xcx.ini: merging automatically stays off
#include "../runtime/cfg.h"
int cfg_bool(const char *name) { (void)name; return 0; }
void cfg_set(const char *name, const char *value) { (void)name; (void)value; }
int cfg_save(void) { return 1; }

const char *romfs_mount_name(void) { return "rom"; }
// simulated online's own text file (sim_text.c): not one this test looks up
int sim_text_wanted(const char *key) { (void)key; return 0; }
int sim_text_language(const char *key) { (void)key; return -1; }
int sim_text_serve(const char *key, const char *mount, const char *base, char *out, size_t cap) {
    (void)key; (void)mount; (void)base; (void)out; (void)cap;
    return 0;
}
int map_overlay_claims(const char *key) { (void)key; return 0; }   // no map pieces in this test
void file_patch_forget(void) {}
int file_patch_serve(const char *key, const char *patch_host, const char *mod, int lower, char *out, size_t cap) {
    (void)key, (void)patch_host, (void)mod, (void)lower, (void)out, (void)cap;
    return 0;   // no file patches in this test
}

int main(int argc, char **argv) {
    normalise();
    rescan();
    for (int i = 0; i < view.nnotes; i++) printf("note %d %s\n", view.notes[i].error, view.notes[i].text);
    for (int i = 0; i < view.count; i++) printf("row %s %s %s\n", view.rows[i].id, view.rows[i].kind, view.rows[i].name);
    printf("hidden %d\n", view.hidden);
    if (getenv("XCX_MOD_INDEX")) {
        authors_thread(NULL);
        printf("authors %d\n", authors_view.state);
        for (int i = 0; i < authors_view.count; i++)
            printf("author %s|%s\n", authors_view.rows[i].author, authors_view.rows[i].name);
    }
    if (argc > 2) {
        char out[4200] = "";
        romfs_mods_set(argv[1], 1);
        int found = romfs_mod_file(argv[2], out, sizeof out);
        printf("lookup %d %s\n", found, out);
    }
    return 0;
}
