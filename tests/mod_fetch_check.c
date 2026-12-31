// runtime/mod_fetch.c's header reading (fetch_parse_headers), for tests/update_check_test.py: the status and rate
// limit of the last answer in a dump of response headers as curl -D writes it on Linux (redirects included). With
// <url> <path> <max> it downloads instead, and prints "saved" or why not; with a fourth argument, <ms>, somebody stops the download after that
// time, and it also prints the milliseconds that took to end it and whether the server counts as out of reach.
// Prints "FAIL file:line: expr" per failed check and "ok <n> checks" at the end; exit 1 on any failure.
#include "../runtime/mod_fetch.c"

void rt_mods_shutdown(void) {}   // the platform layer reaches it; nothing to shut down here

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static volatile int stop;
static uint64_t stopped_at;
static void stopper(void *ms) {
    plat_sleep_ms((unsigned)atoi(ms));
    stopped_at = plat_now_ms();
    stop = 1;
}

int main(int argc, char **argv) {
    if (argc == 5) {
        FetchJob job = {.stop = &stop};
        PlatThread *t = plat_thread_new(stopper, argv[4], "stopper");
        const char *err = mod_fetch_ex(argv[1], argv[2], strtoull(argv[3], NULL, 10), NULL, NULL, &job);
        const uint64_t now = plat_now_ms();
        plat_thread_join(t);
        printf("%s|%lld|%d\n", err ? err : "saved", (long long)(now - stopped_at), job.unreachable);
        return 0;
    }
    if (argc == 4) {   // <url> <path> <max>: one download, through whatever curl is on the PATH
        const char *err = mod_fetch(argv[1], argv[2], strtoull(argv[3], NULL, 10), NULL, NULL);
        printf("%s\n", err ? err : "saved");
        return 0;
    }
    FetchJob r;
    fetch_parse_headers("HTTP/2 200 \r\ncontent-type: application/json\r\nx-ratelimit-remaining: 57\r\n\r\n", &r);
    CHECK(r.status == 200 && r.ratelimit_left == 57);

    // a redirect first: only the final answer counts
    fetch_parse_headers("HTTP/1.1 302 Found\r\nLocation: https://x.test/\r\nX-RateLimit-Remaining: 3\r\n\r\n"
                        "HTTP/1.1 200 OK\r\nServer: x\r\n\r\n", &r);
    CHECK(r.status == 200 && r.ratelimit_left == -1);

    // three blocks (redirects): the last one counts
    fetch_parse_headers("HTTP/1.1 302 Found\r\nlocation: https://x.test/\r\n\r\n"
                        "HTTP/2 301\r\nlocation: https://y.test/\r\nx-ratelimit-remaining: 9\r\n\r\n"
                        "HTTP/2 429\r\nx-ratelimit-remaining: 0\r\n\r\n", &r);
    CHECK(r.status == 429 && r.ratelimit_left == 0);

    // GitHub's rate limit answer
    fetch_parse_headers("HTTP/2 403\r\nX-RateLimit-Remaining: 0\r\nX-RateLimit-Reset: 1800000000\r\n\r\n", &r);
    CHECK(r.status == 403 && r.ratelimit_left == 0);

    // bare line ends, blanks around the value, a header name that only starts like the one read
    fetch_parse_headers("HTTP/1.1 200 OK\nX-RateLimit-RemainingX: 1\nX-RateLimit-Remaining:   12  \n", &r);
    CHECK(r.status == 200 && r.ratelimit_left == 12);

    // a rate limit that is no number counts as none; a long run of digits is capped, never overflows
    fetch_parse_headers("HTTP/2 200\r\nX-RateLimit-Remaining: soon\r\n", &r);
    CHECK(r.status == 200 && r.ratelimit_left == -1);
    fetch_parse_headers("HTTP/2 200\r\nX-RateLimit-Remaining: 99999999999999999999999999\r\n", &r);
    CHECK(r.ratelimit_left == 1000000);

    // nothing at all
    fetch_parse_headers("", &r);
    CHECK(r.status == 0 && r.ratelimit_left == -1);

    if (fails) { printf("%d of %d checks failed\n", fails, checks); return 1; }
    printf("ok %d checks\n", checks);
    return 0;
}
