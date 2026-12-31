// HTTPS downloads for the mod library and the in-game update (its check and its download). Windows downloads through
// WinHTTP, which brings the system's certificate store and proxy settings; Linux runs curl, which every desktop
// distribution ships, so neither build links a TLS library of its own.
#include "mod_fetch.h"
#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform/platform.h"
#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#include <wchar.h>
#else
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

// ---- response headers (curl's -D dump on Linux; the tests)

// "Name: value" at line, name matched without case: the value with its surrounding blanks cut into out.
static bool header_value(const char *line, const char *end, const char *name, char *out, size_t cap) {
    size_t n = strlen(name);
    if ((size_t)(end - line) <= n || strncasecmp(line, name, n) || line[n] != ':') return false;
    const char *v = line + n + 1;
    while (v < end && (*v == ' ' || *v == '\t')) v++;
    const char *e = end;
    while (e > v && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) e--;
    if ((size_t)(e - v) >= cap) return false;   // too long to keep: as if absent
    memcpy(out, v, (size_t)(e - v));
    out[e - v] = 0;
    return true;
}

// A count from a header value: digits only, capped (a long run of digits never overflows); -1 for anything else.
static int header_count(const char *v) {
    if (!isdigit((unsigned char)v[0])) return -1;
    long n = 0;
    for (; isdigit((unsigned char)*v); v++) n = n < 1000000 ? n * 10 + (*v - '0') : n;
    return (int)(n < 1000000 ? n : 1000000);
}

void fetch_parse_headers(const char *text, FetchJob *job) {
    job->status = 0;
    job->ratelimit_left = -1;
    for (const char *line = text; line && *line;) {
        const char *end = strchr(line, '\n');
        if (!end) end = line + strlen(line);
        if (!strncmp(line, "HTTP/", 5)) {   // a new answer (each redirect has its own): only the last one counts
            const char *sp = memchr(line, ' ', (size_t)(end - line));
            job->status = sp ? atoi(sp + 1) : 0;
            job->ratelimit_left = -1;
        } else {
            char v[32];
            if (header_value(line, end, "X-RateLimit-Remaining", v, sizeof v)) job->ratelimit_left = header_count(v);
        }
        line = *end ? end + 1 : end;
    }
}

// The English reason for a status other than 200.
static const char *status_error(int status) {
    return status == 404 ? "the file is no longer at its link" : "the server refused the download";
}

// ---- downloads

#ifdef _WIN32
static wchar_t *widen(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w = n > 0 ? malloc((size_t)n * sizeof *w) : NULL;
    if (w) MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

// A header of the answer by name, as narrow text ("" when absent or longer than out).
static void query_header(HINTERNET request, const wchar_t *name, char *out, size_t cap) {
    wchar_t w[256];
    DWORD size = sizeof w;
    out[0] = 0;
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, name, w, &size, WINHTTP_NO_HEADER_INDEX)) return;
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL)) out[0] = 0;
}

// The calls run beside this thread (WINHTTP_FLAG_ASYNC), as only then may a request be closed while one of them waits for the network: that
// is how a stop ends a download at once. on_net says on a thread of WinHTTP's how a call ended; HANDLE_CLOSING is the last it says.
typedef struct { HANDLE ended, closed; volatile LONG ok; volatile DWORD got; } Net;
static void CALLBACK on_net(HINTERNET h, DWORD_PTR ctx, DWORD status, LPVOID info, DWORD len) {
    Net *net = (Net *)ctx;
    (void)h, (void)info;
    if (!net) return;
    if (status == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) {
        SetEvent(net->closed);
    } else if (status == WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE || status == WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE ||
               status == WINHTTP_CALLBACK_STATUS_READ_COMPLETE || status == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR) {
        net->got = status == WINHTTP_CALLBACK_STATUS_READ_COMPLETE ? len : 0;
        net->ok = status != WINHTTP_CALLBACK_STATUS_REQUEST_ERROR;
        SetEvent(net->ended);
    }
}
// Whether the call that was started (what it returned) ended well; 0 as well once the caller stops the download, or when WinHTTP's own time
// limits (below) never came.
static int net_wait(Net *net, BOOL started, const FetchJob *job) {
    if (!started) return 0;
    for (int i = 0; i < 2400; i++) {
        if (WaitForSingleObject(net->ended, 50) == WAIT_OBJECT_0) return net->ok != 0;
        if (job && job->stop && *job->stop) return 0;
    }
    return 0;
}

static const char *fetch_os(const char *url, PlatFile *out, uint64_t max, FetchProgress progress, void *ctx,
                            FetchJob *job) {
    const char *err = "the download failed";
    wchar_t *wurl = widen(url);
    HINTERNET session = NULL, connect = NULL, request = NULL;
    Net net = {CreateEventW(NULL, FALSE, FALSE, NULL), CreateEventW(NULL, TRUE, FALSE, NULL), 0, 0};
    int told = 0;   // on_net hears of the request
    URL_COMPONENTS u = {sizeof u};
    wchar_t host[256], path[2048];
    u.lpszHostName = host; u.dwHostNameLength = 256;
    u.lpszUrlPath = path; u.dwUrlPathLength = 2048;
    wchar_t extra[2048]; u.lpszExtraInfo = extra; u.dwExtraInfoLength = 2048;
    if (!wurl || !WinHttpCrackUrl(wurl, 0, 0, &u) || u.nScheme != INTERNET_SCHEME_HTTPS) {
        err = "the link is not a usable https address";
        goto done;
    }
    if (wcslen(path) + wcslen(extra) + 1 > 2048) goto done;
    wcscat(path, extra);
    session = WinHttpOpen(L"XCX-Recomp-mods", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                          WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
    if (!session || !net.ended || !net.closed) goto done;
    WinHttpSetTimeouts(session, 15000, 15000, 30000, 30000);
    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(session, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof redirect);
    connect = WinHttpConnect(session, host, u.nPort, 0);
    if (!connect) goto done;
    request = WinHttpOpenRequest(connect, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 WINHTTP_FLAG_SECURE);
    DWORD_PTR self = (DWORD_PTR)&net;
    told = request && WinHttpSetOption(request, WINHTTP_OPTION_CONTEXT_VALUE, &self, sizeof self) &&
           WinHttpSetStatusCallback(request, on_net, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0) != WINHTTP_INVALID_STATUS_CALLBACK;
    if (!told) goto done;
    if (!net_wait(&net, WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, self), job) ||
        !net_wait(&net, WinHttpReceiveResponse(request, NULL), job)) {
        err = "the server could not be reached; check the internet connection";
        if (job) job->unreachable = true;
        goto done;
    }
    DWORD status = 0, len = sizeof status;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &len, WINHTTP_NO_HEADER_INDEX);
    if (job) {
        job->status = (int)status;
        char left[32];
        query_header(request, L"X-RateLimit-Remaining", left, sizeof left);
        job->ratelimit_left = header_count(left);
    }
    if (status != 200) {
        err = status_error((int)status);
        goto done;
    }
    wchar_t clen[32];
    DWORD clen_size = sizeof clen;
    uint64_t total = 0;
    if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, clen, &clen_size,
                            WINHTTP_NO_HEADER_INDEX))
        total = _wcstoui64(clen, NULL, 10);
    if (total > max) {
        err = MOD_FETCH_TOO_BIG;
        goto done;
    }
    static __thread char buf[1 << 16];
    uint64_t done_bytes = 0;
    for (;;) {
        if (job && job->stop && *job->stop) {
            err = MOD_FETCH_STOPPED;
            goto done;
        }
        if (!net_wait(&net, WinHttpReadData(request, buf, sizeof buf, NULL), job)) {
            err = "the download broke off";
            goto done;
        }
        const DWORD got = net.got;
        if (!got) break;
        if (done_bytes + got > max) {
            err = MOD_FETCH_TOO_BIG;
            goto done;
        }
        if (plat_file_pwrite(out, buf, got, done_bytes) != (int64_t)got) {
            if (job) job->local = true;
            err = MOD_FETCH_WRITE_FAILED;
            goto done;
        }
        done_bytes += got;
        if (progress) progress(done_bytes, total, ctx);
    }
    err = total && done_bytes < total ? "the download broke off" : NULL;   // WinHTTP takes an early end of the connection for the end of the file
done:
    if (err && job && job->stop && *job->stop) err = MOD_FETCH_STOPPED, job->unreachable = job->local = false;   // whatever the call it ended said
    if (request) WinHttpCloseHandle(request);
    if (told) WaitForSingleObject(net.closed, INFINITE);   // until then a call may still write to buf and net
    if (net.ended) CloseHandle(net.ended);
    if (net.closed) CloseHandle(net.closed);
    if (connect) WinHttpCloseHandle(connect);
    if (session) WinHttpCloseHandle(session);
    free(wurl);
    return err;
}
#else
// curl into the file at path (opened by the caller only to create it); the progress comes from the file's size. -q
// first: the player's ~/.curlrc must not change the output, the status or the exit code. --globoff: a link with [1-3] or
// {a,b} in it is one address, as on Windows, not a pattern for several. With job, curl dumps the
// answer's headers next to the file (-D) and keeps a 4xx answer (no -f), so the status and rate limit come from that
// dump; the dump is removed before curl starts, so a dump read afterwards is always this run's.
static const char *fetch_curl(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx,
                              FetchJob *job) {
    char maxs[32];
    snprintf(maxs, sizeof maxs, "%llu", (unsigned long long)max);
    size_t hn = strlen(path) + 5;
    char *hdr_path = job ? malloc(hn) : NULL;
    if (job && !hdr_path) return "the download failed";
    if (hdr_path) {
        snprintf(hdr_path, hn, "%s.hdr", path);
        plat_fs_unlink(hdr_path);
    }
    char *argv[32];
    int n = 0;
    argv[n++] = "curl";
    argv[n++] = "-q";
    argv[n++] = job ? "-sSL" : "-fsSL";
    char *common[] = {"--globoff", "--proto", "=https", "--proto-redir", "=https", "--max-filesize", maxs,
                      "--connect-timeout", "15", "--speed-limit", "1", "--speed-time", "30",   // a stalled transfer ends
                      "-A", "XCX-Recomp-mods", "-o", (char *)path};
    for (size_t i = 0; i < sizeof common / sizeof *common; i++) argv[n++] = common[i];
    // a proxy's "Connection established" stays out of the dump: a failure after it is no answer, as on Windows
    if (job) argv[n++] = "-D", argv[n++] = hdr_path, argv[n++] = "--suppress-connect-headers";
    argv[n++] = (char *)url;
    argv[n] = NULL;
    const char *err = NULL;
    pid_t pid;
    int status = 0;
    if (posix_spawnp(&pid, "curl", NULL, NULL, argv, environ)) {
        if (job) job->local = true;
        err = MOD_FETCH_NO_CURL;
        goto done;
    }
    for (;;) {
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid) break;
        if (r < 0) { err = "the download failed"; goto done; }
        if (job && job->stop && *job->stop) {   // the player stopped it: curl ends, its part of the file goes with the unlink
            kill(pid, SIGTERM);
            waitpid(pid, &status, 0);
            err = MOD_FETCH_STOPPED;
            goto done;
        }
        struct stat st;
        if (!stat(path, &st)) {
            // curl holds --max-filesize against the length the server names; only newer ones count what arrives
            if ((uint64_t)st.st_size > max) {
                kill(pid, SIGTERM);
                waitpid(pid, &status, 0);
                err = MOD_FETCH_TOO_BIG;
                goto done;
            }
            if (progress) progress((uint64_t)st.st_size, 0, ctx);
        }
        plat_sleep_ms(200);
    }
    if (job) {
        uint64_t sz = 0;
        uint8_t *h = plat_file_read(hdr_path, &sz);   // NUL-terminated by plat_file_read
        if (h) fetch_parse_headers((const char *)h, job);
        free(h);
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status)) {
        int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        // The status stays when an answer came and the transfer broke after it (as on Windows); a redirect that was
        // never followed through is no answer.
        if (job && job->status >= 300 && job->status < 400) job->status = 0;
        if (job && code == 23) job->local = true;   // curl could not write the file
        // 28 is also a transfer that stalled: with an answer in hand the server was reached
        bool unreachable = (code == 6 || code == 7 || code == 28) && !(job && job->status);
        if (job) job->unreachable = unreachable;
        err = code == 63 ? MOD_FETCH_TOO_BIG
            : code == 23 ? MOD_FETCH_WRITE_FAILED
            : code == 22 ? "the server refused the download"
            : unreachable ? "the server could not be reached; check the internet connection"
            : "the download failed";
    } else if (job && job->status != 200) {
        err = status_error(job->status);
    } else {   // one that ended between two looks
        struct stat st;
        if (!stat(path, &st) && (uint64_t)st.st_size > max) err = MOD_FETCH_TOO_BIG;
    }
done:
    if (hdr_path) {
        plat_fs_unlink(hdr_path);
        free(hdr_path);
    }
    return err;
}
#endif

const char *mod_fetch_ex(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx,
                         FetchJob *job) {
    if (job) { job->status = 0; job->ratelimit_left = -1; job->local = job->unreachable = false; }
    if (strncmp(url, "https://", 8)) return "the link is not https";
    int ferr = 0;
    PlatFile *out = plat_fs_create(path, &ferr);
    if (!out) {
        if (job) job->local = true;
        return MOD_FETCH_NOT_SAVED;
    }
#ifdef _WIN32
    const char *err = fetch_os(url, out, max, progress, ctx, job);
    plat_file_close(out);
#else
    plat_file_close(out);
    const char *err = fetch_curl(url, path, max, progress, ctx, job);
#endif
    if (err) plat_fs_unlink(path);
    return err;
}

const char *mod_fetch(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx) {
    return mod_fetch_ex(url, path, max, progress, ctx, NULL);
}
