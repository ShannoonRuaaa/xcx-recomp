// The check of numbers a mod gives what it adds (runtime/mod_strict.c, with the real mod.json reader and table rules),
// for tests/mod_strict_test.py:
//   mod_strict_check <folder>...      per mod of XCX_MOD_DIR "mod <folder> <refused> <later> <why>"
// The game's data tables and placement files are files under XCX_TEST_GAME; unset, the game's files are not mounted
// yet. Last, "game <n>": how many of them were read.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../runtime/bdat_merge.h"
#include "../runtime/fs.h"
#include "../runtime/host.h"
#include "../runtime/mod_strict.h"
#include "../runtime/platform/platform.h"
#include "../runtime/romfs_mods.h"

static int reads;
uint8_t *bdat_game_copy(const char *mount, const char *key, size_t *n, char *why, size_t cap) {
    char path[1300];
    uint64_t size = 0;
    (void)mount;
    snprintf(path, sizeof path, "%s/%s", getenv("XCX_TEST_GAME"), key);
    uint8_t *p = plat_file_read(path, &size);
    if (!p) snprintf(why, cap, BDAT_GAME_NO "%s", key);
    reads += p != NULL;
    *n = (size_t)size;
    return p;
}
const char *romfs_mount_name(void) { return getenv("XCX_TEST_GAME") ? "rom" : ""; }
const char *romfs_mods_dir(void) { return getenv("XCX_MOD_DIR"); }
int map_overlay_asked(void) { return 0; }   // (mod_state.c: no game, no map)
int map_overlay_can_load(float x, float z) { (void)x, (void)z; return 1; }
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
int romfs_mods_at_title(void) { return 1; }
uint32_t romfs_mods_world_loads(void) { return 0; }
uint32_t romfs_mods_scene(void) { return 1; }
void romfs_mods_load_started(void) {}
void mod_safestart_save_loads(void) {}   // no crash to count here
int romfs_mods_set_folders(uint32_t *out, int cap) { (void)out; (void)cap; return 0; }

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        char why[ROMFS_MOD_WHY];
        int later, bad = mod_strict_refused(argv[i], why, sizeof why, &later);
        printf("mod %s %d %d %s\n", argv[i], bad, later, why);
    }
    printf("game %d\n", reads);
    return 0;
}
