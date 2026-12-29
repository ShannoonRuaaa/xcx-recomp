// Checks for the Available cards' pictures (runtime/mod_catalog_remote.c), for tests/mod_catalog_media_test.py.
//   remote_check                -> one line per case: "path <rel> <found> <file>|<url>", "split ..."
//   remote_check fetch <file>   -> cat_remote_fetch into file, whose folder exists: "<case> <reason or ok> <what file holds>
//                                  <whether its .part is left> <downloads so far>"
//   remote_check bound <max> <file> -> the same for one download with the folder held to max bytes
#include <stdio.h>
#include <string.h>

#include "mod_catalog_remote.h"
#include "mod_fetch.h"
#include "platform/platform.h"

#include <stdarg.h>
#include <stdlib.h>

// what the platform layer reaches outside itself
void rt_log(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vfprintf(stderr, fmt, a);
    va_end(a);
    fputc('\n', stderr);
}
void rt_fatal(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vfprintf(stderr, fmt, a);
    va_end(a);
    exit(3);
}
void rt_mods_shutdown(void) {}

static const char *served;   // what the server sends; NULL: it can't be reached
static int fetches;
static int stopping;
const char *mod_fetch_ex(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx, FetchJob *job) {
    if (job && job->stop && *job->stop) return MOD_FETCH_STOPPED;
    (void)url, (void)progress, (void)ctx;
    fetches++;
    if (!served) return "offline";
    if (strlen(served) > max) return MOD_FETCH_TOO_BIG;
    return plat_file_write(path, served, strlen(served)) ? NULL : MOD_FETCH_WRITE_FAILED;
}

static void fetch_case(const char *what, const char *file, const ModLibPicture *pic, const char *send, uint64_t max) {
    served = send;
    const char *why = cat_remote_fetch(file, pic, max, &stopping);
    uint64_t n = 0;
    char *has = (char *)plat_file_read(file, &n), part[2048];
    snprintf(part, sizeof part, "%s.part", file);
    printf("%s|%s|%s|%d|%d\n", what, why ? why : "ok", has ? has : "-", plat_file_exists(part) != 0, fetches);
    free(has);
}

static int fetch_checks(const char *file) {
    // "first" and "again": two pictures the library had under one name
    const ModLibPicture a = {"https://example.org/a.jpg", "a7937b64b8caa58f03721bb6bacf5c78cb235febe0e70b1b84cd99541461a08e", 5};
    const ModLibPicture b = {"https://example.org/a.jpg", "b4c9e14061c2fd453b36700e3b0da008db2189c711ac629f0f583089164e267d", 5};
    stopping = 1;
    fetch_case("stopped", file, &a, "first", 100);
    stopping = 0;
    fetch_case("offline", file, &a, NULL, 100);
    fetch_case("other-bytes", file, &a, "fIrst", 100);
    fetch_case("cut", file, &a, "fir", 100);
    fetch_case("longer", file, &a, "first and more", 100);
    fetch_case("over-the-limit", file, &a, "first", 4);
    fetch_case("right", file, &a, "first", 100);
    fetch_case("kept", file, &a, NULL, 100);
    fetch_case("replaced-offline", file, &b, NULL, 100);
    fetch_case("replaced", file, &b, "again", 100);
    plat_file_write(file, "agaiN", 5);   // as an unchecked download of an earlier build left it
    fetch_case("bad-cache", file, &b, "again", 100);
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 3 && !strcmp(argv[1], "bound")) {   // bound <max> <file>: one download into file, the folder held to max bytes
        const ModLibPicture a = {"https://example.org/a.jpg", "a7937b64b8caa58f03721bb6bacf5c78cb235febe0e70b1b84cd99541461a08e", 5};
        cat_remote_cache_max = strtoull(argv[2], NULL, 10);
        fetch_case("bound", argv[3], &a, "first", 100);
        return 0;
    }
    if (argc > 2 && !strcmp(argv[1], "fetch")) return fetch_checks(argv[2]);
    const ModLibPicture gallery[2] = {{"https://example.org/a.jpg", "aa", 1}, {"https://example.org/b.png", "bb", 2}};
    const ModLibPicture cover = {"https://example.org/cover.jpg", "cc", 3}, newer = {"https://example.org/new.jpg", "dd", 4};
    cat_remote_set("pack", &cover, gallery, 2);
    cat_remote_set("bare", NULL, gallery, 0);   // nothing: no entry
    const char *rels[] = {"remote-cover.jpg", "remote-1.jpg", "remote-2.jpg", "remote-3.jpg", "card/cover.jpg"};
    for (int i = 0; i < 5; i++) {
        char out[2048];
        const int ok = cat_remote_path("pack", rels[i], out, sizeof out);
        ModLibPicture pic = {0};
        char buf[2048] = "";
        const int split = ok && cat_remote_split(out, buf, sizeof buf, &pic);
        const char *base = strrchr(buf, '/');
        printf("path %s %d %d %s %s %llu %s\n", rels[i], ok, split, base ? base + 1 : "-", pic.url[0] ? pic.url : "-",
               (unsigned long long)pic.size, pic.sha256[0] ? pic.sha256 : "-");
    }
    char out[2048];
    printf("bare %d\n", cat_remote_path("bare", "remote-cover.jpg", out, sizeof out));
    printf("none %d\n", cat_remote_path("nope", "remote-cover.jpg", out, sizeof out));
    cat_remote_set("pack", &newer, gallery, 1);   // a new index replaces the entry
    printf("again %d %d\n", cat_remote_path("pack", "remote-cover.jpg", out, sizeof out) && strstr(out, "new.jpg") != NULL,
           cat_remote_path("pack", "remote-2.jpg", out, sizeof out));
    return 0;
}
