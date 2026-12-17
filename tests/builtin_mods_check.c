// runtime/builtin_mods.c on its own, for tests/builtin_mods_test.py: builtin_mods_check <mods folder> runs
// builtin_mods_install once on that folder, with the file list the test wrote (BUILTIN_MODS_FILES, plain byte arrays,
// no #embed). Prints "log <line>" per log line, "set <id> <0|1>" per switch and "reload" per file map rebuild.
// romfs_mods_set keeps romfs-enabled.txt the simple way: one id per line, appended or dropped. XCX_BUILTIN_MODS comes
// from the environment.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
    if (argc != 2) return 2;
    dir = argv[1];
    builtin_mods_install();
    return 0;
}
