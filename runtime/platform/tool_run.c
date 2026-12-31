// Runs a tool with limits (tool_run.h).
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include "tool_run.h"
#include "platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { READS = 256 };   // of 4 KB at a time, more than a pipe holds: then the time limit is looked at, however much a tool prints
typedef struct { char *p; size_t n, cap; } Out;
static void keep(Out *o, const char *s, size_t n) {
    if (n > o->cap - 1 - o->n) n = o->cap - 1 - o->n;   // the rest is read and dropped, so the tool never waits for us
    memcpy(o->p + o->n, s, n), o->n += n, o->p[o->n] = 0;
}

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>
#ifndef PROC_THREAD_ATTRIBUTE_JOB_LIST   // the headers have it for a _WIN32_WINNT of Windows 10 and later only
#define PROC_THREAD_ATTRIBUTE_JOB_LIST 0x2000D
#endif
enum { PATHS = 2048, LINE = 32768 };

static int widen(const char *s, wchar_t *w, int cap) { return MultiByteToWideChar(CP_UTF8, 0, s, -1, w, cap); }
// Every argument in quotes. Ours hold no quote and end in no backslash: one that does is refused.
static int put_arg(wchar_t *line, size_t *at, const char *a) {
    const size_t n = strlen(a);
    if (strchr(a, '"') || (n && a[n - 1] == '\\') || *at + 4 >= LINE) return 0;
    if (*at) line[(*at)++] = L' ';
    line[(*at)++] = L'"';
    const int k = widen(a, line + *at, (int)(LINE - *at - 2));
    if (!k) return 0;
    *at += (size_t)k - 1;
    line[(*at)++] = L'"', line[*at] = 0;
    return 1;
}
static void drain(HANDLE r, Out *o) {
    char b[4096];
    DWORD have = 0, got = 0;
    for (int i = 0; i < READS && PeekNamedPipe(r, NULL, 0, NULL, &have, NULL) && have && ReadFile(r, b, sizeof b, &got, NULL) && got; i++) keep(o, b, got);
}
// name=value\0 for each, then one more 0.
static int environment(wchar_t *env, const wchar_t *exe, const wchar_t *dir) {
    wchar_t root[MAX_PATH], bin[PATHS];
    if (!GetEnvironmentVariableW(L"SystemRoot", root, MAX_PATH)) return 0;
    wmemcpy(bin, exe, wcslen(exe) + 1);   // tool_run's, of the same size
    wchar_t *a = wcsrchr(bin, L'\\'), *b = wcsrchr(bin, L'/');
    if (b > a) a = b;
    if (a) *a = 0;
    const wchar_t *const all[][2] = {{L"PATH=", bin}, {L"SystemRoot=", root}, {L"TEMP=", dir}, {L"TMP=", dir}};   // sorted, as Windows wants
    size_t at = 0;
    for (int i = 0; i < 4; i++) {
        const size_t name = wcslen(all[i][0]), value = wcslen(all[i][1]) + 1;   // three paths and the names fit in its four
        wmemcpy(env + at, all[i][0], name), wmemcpy(env + at + name, all[i][1], value), at += name + value;
    }
    env[at] = 0;
    return 1;
}

int tool_run(const ToolRun *t, char *out, size_t cap) {
    Out o = {out, 0, cap};
    out[0] = 0;
    typedef struct { wchar_t line[LINE], exe[PATHS], dir[PATHS], env[4 * PATHS]; } Text;
    Text *w = malloc(sizeof *w);
    size_t at = 0;
    int ok = w && widen(t->exe, w->exe, PATHS) && widen(t->dir, w->dir, PATHS) && environment(w->env, w->exe, w->dir) && put_arg(w->line, &at, t->exe);
    for (const char *const *a = t->args; ok && *a; a++) ok = put_arg(w->line, &at, *a);
    HANDLE r = NULL, wr = NULL, nul = INVALID_HANDLE_VALUE, job = NULL;
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    PROCESS_INFORMATION p = {0};
    ok = ok && CreatePipe(&r, &wr, &sa, 1 << 16) && SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0);
    if (ok) nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
    if (ok) job = CreateJobObjectW(NULL, NULL);
    // the job's handle is ours alone: when it closes, by us or with the game, Windows ends all that runs in the job
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim = {.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_PROCESS_MEMORY,
                                                .ProcessMemoryLimit = (SIZE_T)t->memory};
    ok = ok && nul != INVALID_HANDLE_VALUE && job && SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof lim);
    if (ok) {
        // It gets these two handles and no other the game has open for inheriting at this moment. Windows makes it in the job: put
        // there afterwards, it would stay for good, should the game end in between.
        _Alignas(16) char room[128];
        HANDLE given[2] = {wr, nul};
        SIZE_T size = sizeof room;
        STARTUPINFOEXW si = {.StartupInfo = {.cb = sizeof si, .dwFlags = STARTF_USESTDHANDLES, .hStdInput = nul, .hStdOutput = wr, .hStdError = wr},
                             .lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)room};
        ok = InitializeProcThreadAttributeList(si.lpAttributeList, 2, 0, &size) &&
             UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, given, sizeof given, NULL, NULL) &&
             UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job, sizeof job, NULL, NULL) &&
             CreateProcessW(w->exe, w->line, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT |
                            EXTENDED_STARTUPINFO_PRESENT | BELOW_NORMAL_PRIORITY_CLASS, w->env, w->dir, &si.StartupInfo, &p);
    }
    if (wr) CloseHandle(wr);
    int code = TOOL_NOT_STARTED;
    const uint64_t end = plat_now_ms() + t->ms;
    while (ok) {
        const int over = WaitForSingleObject(p.hProcess, 10) == WAIT_OBJECT_0;
        drain(r, &o);
        if (over) {
            DWORD c = 1;
            GetExitCodeProcess(p.hProcess, &c);
            code = c == 0xC000013A || c == 0x40010004 ? 130 : c > 255 ? 255 : (int)c;   // the user's session ends, or Ctrl+C: 130, as on Linux
        } else if (t->stop && t->stop()) code = TOOL_STOPPED;
        else if (plat_now_ms() >= end) code = TOOL_TOO_LONG;
        else continue;
        break;
    }
    if (job) {   // what it started has ended, and its files are closed, when none is left in the job
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION left = {0};
        TerminateJobObject(job, 1);
        for (int i = 0; i < 500 && QueryInformationJobObject(job, JobObjectBasicAccountingInformation, &left, sizeof left, NULL) && left.ActiveProcesses; i++) Sleep(10);
        CloseHandle(job);
    }
    if (p.hProcess) WaitForSingleObject(p.hProcess, 5000), CloseHandle(p.hProcess), CloseHandle(p.hThread);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (r) CloseHandle(r);
    free(w);
    return code;
}

#else
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

// The limits are set by a shell before the tool runs, so nothing of it is ever without them; 5 s of processor time past the time
// limit end it should the game be gone.
static const char SCRIPT[] = "ulimit -c 0; ulimit -v \"$1\" && ulimit -t \"$2\" || exit 126; cd \"$3\" || exit 126; shift 3; exec nice -n 10 \"$@\"";

// No open file of the game goes along, whether or not it was opened with O_CLOEXEC. glibc has one call for it since 2.34, which the
// one we build with may lack; before that, those open at this moment.
static void close_ours(posix_spawn_file_actions_t *fa) {
    int (*from)(posix_spawn_file_actions_t *, int);
    *(void **)&from = dlsym(RTLD_DEFAULT, "posix_spawn_file_actions_addclosefrom_np");
    if (from && !from(fa, 3)) return;
    DIR *d = opendir("/proc/self/fd");
    for (struct dirent *e; d && (e = readdir(d));)
        if (atoi(e->d_name) > 2) posix_spawn_file_actions_addclose(fa, atoi(e->d_name));   // one closed by then does no harm
    if (d) closedir(d);
}

int tool_run(const ToolRun *t, char *out, size_t cap) {
    enum { ARGS = 64 };
    Out o = {out, 0, cap};
    out[0] = 0;
    char kb[24], s[24], path[4200], tmp[4200];
    const char *argv[ARGS] = {"sh", "-c", SCRIPT, "sh", kb, s, t->dir, t->exe}, *env[] = {path, tmp, "LC_ALL=C", NULL};
    int n = 8, fd[2] = {-1, -1};
    for (const char *const *a = t->args; *a; a++) {
        if (n == ARGS - 1) return TOOL_NOT_STARTED;
        argv[n++] = *a;
    }
    snprintf(kb, sizeof kb, "%llu", (unsigned long long)(t->memory >> 10));
    snprintf(s, sizeof s, "%u", t->ms / 1000 + 5);
    const char *cut = strrchr(t->exe, '/');
    if (!cut || snprintf(path, sizeof path, "PATH=%.*s:/usr/bin:/bin", (int)(cut - t->exe), t->exe) >= (int)sizeof path ||
        snprintf(tmp, sizeof tmp, "TMPDIR=%s", t->dir) >= (int)sizeof tmp || pipe2(fd, O_CLOEXEC)) return TOOL_NOT_STARTED;
    fcntl(fd[0], F_SETFL, O_NONBLOCK);   // our end only: a tool whose own output does not wait would lose some of it
    posix_spawn_file_actions_t fa;
    posix_spawnattr_t at;
    posix_spawn_file_actions_init(&fa), posix_spawnattr_init(&at);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, fd[1], 1), posix_spawn_file_actions_adddup2(&fa, fd[1], 2);
    close_ours(&fa);
    // a group of its own, so all of it can be ended, and the signals as a program expects them (the game ignores SIGPIPE)
    sigset_t none, usual;
    sigemptyset(&none), sigemptyset(&usual), sigaddset(&usual, SIGPIPE), sigaddset(&usual, SIGINT), sigaddset(&usual, SIGTERM);
    posix_spawnattr_setsigmask(&at, &none), posix_spawnattr_setsigdefault(&at, &usual), posix_spawnattr_setpgroup(&at, 0);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    pid_t pid = 0;
    const int bad = posix_spawn(&pid, "/bin/sh", &fa, &at, (char **)argv, (char **)env);
    posix_spawn_file_actions_destroy(&fa), posix_spawnattr_destroy(&at);
    close(fd[1]);
    int code = TOOL_NOT_STARTED;
    const uint64_t end = plat_now_ms() + t->ms;
    while (!bad) {
        char b[4096];
        siginfo_t st = {0};
        const int gone = waitid(P_PID, (id_t)pid, &st, WEXITED | WNOHANG | WNOWAIT);   // it keeps its number until the group is killed
        const int done = !gone && st.si_pid == pid, lost = gone && errno != EINTR;
        ssize_t k = 1;
        for (int i = 0; i < READS && (k = read(fd[0], b, sizeof b)) > 0; i++) keep(&o, b, (size_t)k);
        if (done) code = st.si_code == CLD_EXITED ? st.si_status : 128 + st.si_status;
        else if (lost) code = 255;
        else if (t->stop && t->stop()) code = TOOL_STOPPED;
        else if (plat_now_ms() >= end) code = TOOL_TOO_LONG;
        else { plat_sleep_ms(10); continue; }
        kill(-pid, SIGKILL);
        while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {}
        for (int i = 0; i < 500 && !kill(-pid, 0); i++) plat_sleep_ms(10);   // what it started
        break;
    }
    close(fd[0]);
    return code == 126 || code == 127 ? TOOL_NOT_STARTED : code;   // the shell's: no such program, or no limits for it
}
#endif
