// HTTPS downloads for the mod library (runtime/mod_library.c), the update check (runtime/update_check.c) and the update
// download (runtime/update_get.c).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Called while a download runs: bytes so far and the total (0 when the server sends no length).
typedef void (*FetchProgress)(uint64_t done, uint64_t total, void *ctx);

// Downloads url, which must start with https://, into the new file path (redirects to other https URLs are
// followed). At most max bytes. NULL on success, else an English reason; a failed download leaves no file at path.
const char *mod_fetch(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx);

// Reasons a caller tells apart by comparing with these (strcmp); the others are only shown.
#define MOD_FETCH_TOO_BIG "the file is larger than the library says"
#define MOD_FETCH_NOT_SAVED "the download could not be saved: its folder cannot be written"   // path could not be made
#define MOD_FETCH_WRITE_FAILED "the file could not be written to the disk"
#define MOD_FETCH_NO_CURL "curl, which downloads mods on Linux, is missing"
#define MOD_FETCH_STOPPED "the download was stopped"

// One download's extra parts, for callers that stop it or tell failures apart: the in-game update's download
// (runtime/update_get.c) and its release-list check (runtime/update_check.c).
typedef struct FetchJob {
    const volatile int *stop;   // in, may be NULL: nonzero ends it within a moment, also while it waits: MOD_FETCH_STOPPED, no file
    int status;                 // out: the final answer's HTTP status; 0 when no server answered
    int ratelimit_left;         // out: X-RateLimit-Remaining (GitHub's requests left this hour), -1 when the answer has none
    bool local;                 // out: the failure was on this computer: the file could not be made or written, no curl
    bool unreachable;           // out: the server could not be reached at all (no connection, a name that does not
                                // resolve, a timeout)
} FetchJob;

// mod_fetch with job (may be NULL: then it is mod_fetch). Any status but 200 is an error.
const char *mod_fetch_ex(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx,
                         FetchJob *job);

// Reads a dump of response headers (curl -D; with redirects, several blocks: the last one counts) into job's
// status and ratelimit_left. What the Linux path uses; on its own here for the tests.
void fetch_parse_headers(const char *text, FetchJob *job);
