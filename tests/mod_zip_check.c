// Runs runtime/mod_zip.c's mod_zip_unpack_romfs, the F1 Mods tab's library install, on one zip, for
// tests/mod_zip_test.py: mod_zip_check <zip> <empty folder> [<n>], n: it is stopped once n files are
// written, or for -n at the n-th time the unpacker says it is alive. Prints "ok" or "error: <reason>"; exit 0 either way, 2 on
// a bad call. The two platform calls the unpacker makes are plain C here, so nothing else of the runtime is linked.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "mod_zip.h"
#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#else
#define make_dir(p) mkdir(p, 0777)
#endif

static volatile int g_stop;
static int g_files, g_alive;
static void alive(void) { if (--g_alive == 0) g_stop = 1; }

void plat_file_mkdir_p(const char *path) {
    char tmp[4400];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++)
        if (*p == '/' || *p == '\\') {
            char c = *p;
            *p = 0;
            make_dir(tmp);
            *p = c;
        }
    make_dir(tmp);
}

int plat_file_write(const char *path, const void *data, size_t n) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    int ok = fwrite(data, 1, n, f) == n;
    if (--g_files == 0) g_stop = 1;
    return fclose(f) == 0 && ok;
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    if (argc > 3) {
        const int n = atoi(argv[3]);
        if (n > 0) g_files = n;
        else g_alive = -n, mod_inflate_alive = alive;
        mod_zip_stop = &g_stop;
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *zip = malloc(size > 0 ? (size_t)size : 1);
    if (!zip || fread(zip, 1, (size_t)size, f) != (size_t)size) return 2;
    fclose(f);
    const char *err = (getenv("XCX_TEST_GAME_FILES") ? mod_zip_unpack_game_files : mod_zip_unpack_romfs)(zip, (size_t)size, argv[2]);
    if (err) printf("error: %s\n", err);
    else printf("ok\n");
    free(zip);
    return 0;
}
