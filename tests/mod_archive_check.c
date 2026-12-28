// The archive reader (runtime/mod_archive.c) without the game: this program starts itself as the reader, as xcx does. See mod_archive_test.py.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/mod_archive.h"
#include "../runtime/platform/platform.h"

int cfg_bool(const char *name) { (void)name; return 0; }   // platform/linux.c font lookup
void rt_mods_shutdown(void) {}

static int cancel_after;
static int tick(uint64_t done, void *ctx) {
    (void)done, (void)ctx;
    return !cancel_after || --cancel_after > 0;
}

// The arguments come in the system's code page on Windows, so paths and targets are read from a UTF-8 file, a line each:
// list <file>: the archive. Prints "f|d size name" lines. unpack <file>: the archive, the folder, then "<entry> <target>".
// Both end with "ok" or "no <reason> <detail>".
static int archive(int argc, char **argv) {
    (void)argc;
    uint64_t n;
    char *text = (char *)plat_file_read(argv[2], &n), *at = text, *lines[4096];
    int count = 0;
    for (char *end; at && *at && count < 4096 && (end = strchr(at, '\n')); at = end + 1) *end = 0, lines[count++] = at;
    const char *quiet = getenv("QUIET_MS"), *cancel = getenv("CANCEL_AFTER");
    if (quiet) mod_archive_quiet_ms = (uint32_t)atoi(quiet);
    if (cancel) cancel_after = atoi(cancel);
    ModArchiveList list;
    ModArchiveError err;
    int ok = count && mod_archive_list(lines[0], &list, tick, NULL, &err);
    if (ok && !strcmp(argv[1], "list")) {
        for (int i = 0; i < list.n; i++) printf("%c\t%lld\t%s\n", list.entry[i].dir ? 'd' : 'f', (long long)list.entry[i].size, list.entry[i].name);
    } else if (ok) {
        const char *lie = getenv("UNPACK_FAULT"), *touch = getenv("TOUCH");
        if (touch) list.size++;
#ifdef _WIN32
        if (lie) _putenv_s("XCX_ARCHIVE_FAULTS", lie);
#else
        if (lie) setenv("XCX_ARCHIVE_FAULTS", lie, 1);
#endif
        static ModArchivePick picks[4096];
        int p = 0;
        for (int i = 2; i < count; i++) {
            char *tab = strchr(lines[i], '\t');
            *tab = 0;
            picks[p++] = (ModArchivePick){atoi(lines[i]), tab + 1};
        }
        ok = mod_archive_unpack(lines[0], &list, picks, p, lines[1], tick, NULL, &err);
    }
    if (ok) printf("ok\n");
    else printf("no\t%s\t%s\n", mod_archive_reason(err.why), err.detail);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], MOD_ARCHIVE_ARG)) return mod_archive_serve();
    if (argc == 2 && !strcmp(argv[1], "leave")) {   // starts a reader that hangs, and is gone without ending it
        char exe[4096], byte;
        if (!plat_exe_path(exe, sizeof exe)) return 1;
        PlatChild *c = plat_child_start(exe, MOD_ARCHIVE_ARG, NULL);
        if (!c || !plat_child_write(c, "hang\n", 5)) return 1;
        return plat_child_read_for(c, &byte, 1, 300) == PLAT_CHILD_QUIET ? 0 : 1;   // it does hang
    }
    if (argc >= 3 && (!strcmp(argv[1], "list") || !strcmp(argv[1], "unpack"))) return archive(argc, argv);
    // <request> <quiet ms>: "result code answer"
    char answer[256];
    int code;
    int r = mod_archive_ask(argv[1], answer, sizeof answer, (uint32_t)atoi(argv[2]), &code);
    printf("%d %d %s\n", r, code, answer);
    return 0;
}
