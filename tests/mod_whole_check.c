// All or nothing (runtime/mod_whole.c, with the real mod.json reader, file patches and placement records), for
// tests/mod_whole_test.py:
//   mod_whole_check whole <folder>...   per mod of XCX_MOD_DIR "mod <folder> <verdict> <later> <why>"
//   mod_whole_check versions <folder>   the same with files 0 (a reader's question: mod.json only)
//   mod_whole_check notice              "notice <count> <first>" (mod_whole_notice), the mods judged as below
//   mod_whole_check check-all           xcx.exe --check-mods, its exit code last as "exit <n>"
// The game's files (data tables, placement files and the files patches go on) are files under XCX_TEST_GAME; unset,
// the game's files are not mounted yet. The game is 2.0.0. The data table merge
// (bdat_merge_check, runtime/bdat_merge_serve.c) stands in: each call is printed as "table <key> <whole copy 0/1>
// <JSON tables>", and a JSON table holding "doesnt-fit" has a change left out.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../runtime/bdat_merge.h"
#include "../runtime/builtin_mods.h"
#include "../runtime/fs.h"
#include "../runtime/host.h"
#include "../runtime/mod_whole.h"
#include "../runtime/platform/platform.h"
#include "../runtime/rom_archive.h"
#include "../runtime/romfs_mods.h"

const char rt_game_name[] = "2.0.0";   // the game version
const char rt_port_version[] = "0.0.0-test";

static uint8_t *game_file(const char *key, size_t *n) {
    const char *g = getenv("XCX_TEST_GAME");
    char path[1300];
    uint64_t size = 0;
    if (!g) return NULL;
    snprintf(path, sizeof path, "%s/%s", g, key);
    uint8_t *p = plat_file_read(path, &size);
    *n = (size_t)size;
    return p;
}
uint8_t *bdat_game_copy(const char *mount, const char *key, size_t *n, char *why, size_t cap) {
    (void)mount;
    uint8_t *p = game_file(key, n);
    if (!p) snprintf(why, cap, BDAT_GAME_NO "%s", key);
    return p;
}
uint8_t *rom_archive_find(const char *key, size_t *n, int *lasting) {
    uint8_t *p = game_file(key, n);
    if (lasting) *lasting = !p && getenv("XCX_TEST_GAME");   // mounted: the archive has no such file
    return p;
}
int bdat_merge_check(const char *mount, const char *key, const BdatModFiles *mod, char *why, size_t cap) {
    (void)mount;
    printf("table %s %d %d\n", key, mod->full != NULL, mod->njson);
    for (int i = 0; i < mod->njson; i++) {
        uint64_t n = 0;
        char *t = (char *)plat_file_read(mod->json[i], &n);
        int bad = t && n && strstr(t, "doesnt-fit"), busy = t && n && strstr(t, "busy"),
            unsure = t && n && strstr(t, "cant-tell");
        free(t);
        if (bad) {
            snprintf(why, cap, "its row \"x\" is not in the game's table");
            return 0;
        }
        if (busy) {   // a merge ahead is running
            snprintf(why, cap, "another merge is running");
            return -2;
        }
        if (unsure) {   // the game's copy can't be read
            snprintf(why, cap, "the game's copy can't be read");
            return -1;
        }
    }
    return 1;
}
const char *romfs_mount_name(void) { return getenv("XCX_TEST_GAME") ? "rom" : ""; }
const char *romfs_mods_dir(void) { return getenv("XCX_MOD_DIR"); }
void fs_init(void) {}
uint32_t romfs_mount(const char *name) { (void)name; return 0; }
void builtin_mods_install(void) { printf("builtins installed\n"); }
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("log ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}
void rt_fatal(const char *fmt, ...) {
    (void)fmt;
    exit(3);
}
// what the mod state (which has the mod.json reader) links to and this check never reaches
void rt_mods_shutdown(void) {}
const char *cfg_get(const char *name) { (void)name; return NULL; }
int fs_save_busy(void) { return 0; }
const RtConfig *rt_config(void) { return NULL; }
int romfs_mods_enabled(char (*ids)[65], int cap) { (void)ids; (void)cap; return 0; }
int romfs_mods_numbered(char (*ids)[65], int cap) { return romfs_mods_enabled(ids, cap); }
void romfs_mods_reload(void) {}
uint32_t romfs_mods_generation(void) { return 1; }
static int at_title = 1;
int romfs_mods_at_title(void) { return at_title; }
int rt_world_loaded(void) { return 0; }
uint32_t romfs_mods_world_loads(void) { return 0; }
uint32_t romfs_mods_scene(void) { return 1; }
void romfs_mods_load_started(void) {}
int romfs_mods_set_folders(uint32_t *out, int cap) { (void)out; (void)cap; return 0; }
// the enabled list (romfs-enabled.txt as it is) and the rebuild's verdicts, for the notice
int romfs_mods_priority(char (*ids)[65], int cap) {
    char path[1300];
    snprintf(path, sizeof path, "%s/romfs-enabled.txt", romfs_mods_dir());
    uint64_t n = 0;
    char *t = (char *)plat_file_read(path, &n);
    int k = 0;
    for (char *p = t ? strtok(t, "\r\n") : NULL; p && k < cap; p = strtok(NULL, "\r\n")) snprintf(ids[k++], 65, "%s", p);
    free(t);
    return k;
}
int romfs_mods_unmet(const char *id, char *why, size_t cap) {
    int v = mod_whole_refused(id, why, cap, NULL, 1);
    return v == MOD_WHOLE_VERSION ? ROMFS_MOD_VERSION : v ? ROMFS_MOD_UNFIT : 0;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    if (!strcmp(argv[1], "notice")) {
        char first[65];
        at_title = 0;
        int before = mod_whole_notice(first, sizeof first);
        at_title = 1;
        int n = mod_whole_notice(first, sizeof first);
        printf("before %d\nnotice %d %s\n", before, n, n > 0 ? first : "-");
        return 0;
    }
    if (!strcmp(argv[1], "check-all")) {
        int r = mod_whole_check_all();
        printf("exit %d\n", r);
        return 0;
    }
    for (int i = 2; i < argc; i++) {
        char why[ROMFS_MOD_WHY];
        int later = 0, v = mod_whole_refused(argv[i], why, sizeof why, &later, strcmp(argv[1], "versions") != 0);
        printf("mod %s %d %d %s\n", argv[i], v, later, why);
    }
    return 0;
}
