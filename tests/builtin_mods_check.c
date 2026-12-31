// runtime/builtin_mods.c on its own, for tests/builtin_mods_test.py: builtin_mods_check <mods folder> runs
// builtin_mods_install once on that folder, with the file list the test wrote (BUILTIN_MODS_FILES, plain byte arrays,
// no #embed). Prints "log <line>" per log line, "set <id> <0|1>" per switch and "reload" per file map rebuild.
// romfs_mods_set keeps romfs-enabled.txt the simple way: one id per line, appended or dropped. XCX_BUILTIN_MODS comes
// from the environment.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
// t.moved and t.gone are ours with folders XCX Setup installs, t.waits is ours and its feature not moved yet.
#ifndef T_ON_MOVED   // 1: the build in which XCX Setup installs t.on and t.off
#define T_ON_MOVED 0
#endif
#define OUR_MODS {"t.on", T_ON_MOVED, 0}, {"t.moved", 1, 1}, {"t.gone", 1, 0}, {"t.waits", 0, 0}, {"t.off", T_ON_MOVED, 0},
#include "../runtime/builtin_mods.c"

static const char *dir;

const char *romfs_mods_dir(void) { return dir; }

const char *cfg_get(const char *name) { return getenv(name); }

void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("log ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

void romfs_mods_reload(void) { printf("reload\n"); }
void rt_mods_shutdown(void) {}   // plat_exit calls it in the game

int romfs_mods_set(const char *id, int on) {
    printf("set %s %d\n", id, on);
    char path[1200];
    snprintf(path, sizeof path, "%s/romfs-enabled.txt", dir);
    uint64_t n = 0;
    char *text = (char *)plat_file_read(path, &n);
    char out[8192];
    size_t m = 0;
    for (char *p = text; p && p < text + n;) {
        char *nl = memchr(p, '\n', (size_t)(text + n - p));
        size_t len = nl ? (size_t)(nl - p) : (size_t)(text + n - p);
        int same = len == strlen(id) && !strncmp(p, id, len);
        if (!same && len && m + len + 1 < sizeof out) memcpy(out + m, p, len), m += len, out[m++] = '\n';
        p = nl ? nl + 1 : text + n;
    }
    free(text);
    if (on && m + strlen(id) + 1 < sizeof out) m += (size_t)snprintf(out + m, sizeof out - m, "%s\n", id);
    return plat_file_write_atomic(path, out, m);
}

int main(int argc, char **argv) {
    if (argc == 4 && !strcmp(argv[2], "ours")) {   // <mods folder> ours <id>: moved waiting ships game_files core, after how many have no folder, then every moved id
        dir = argv[1];
        printf("missing %d, ", builtin_mods_missing());
        printf("%d %d %d %d %d, moved:", builtin_mods_moved(argv[3]), builtin_mods_waiting(argv[3]), builtin_mods_ships(argv[3]),
               builtin_mods_game_files(argv[3]), builtin_mods_core(argv[3]));
        for (int i = 0; builtin_mods_moved_at(i); i++) printf(" %s", builtin_mods_moved_at(i));
        printf("\n");
        return 0;
    }
    if (argc == 4 && !strcmp(argv[2], "folder")) {   // <mods folder> folder <id>: whether that folder is ours
        dir = argv[1];
        printf("%d\n", builtin_mods_ours(argv[3]));
        return 0;
    }
    if (argc == 4 && !strcmp(argv[2], "file")) {   // <id> file <path>: the bytes this build ships for it
        const unsigned char *data = NULL;
        size_t size = 0;
        if (!builtin_mods_file(argv[1], argv[3], &data, &size)) printf("none\n");
        else printf("%zu %.*s\n", size, (int)size, (const char *)data);
        return 0;
    }
    if (argc != 2) return 2;
    dir = argv[1];
    builtin_mods_install();
    return 0;
}
