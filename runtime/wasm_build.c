// Making a mod's library (wasm_build.h).
//
// The .wasm comes from a stranger, so nothing of it reaches the PC unread: wasm_check.c refuses what it does not know, both tools run with
// a time and a memory limit (tool_run.h), and all work is done in a folder of ours that is removed afterwards.
#include "wasm_build.h"
#include "platform/platform.h"
#include "platform/tool_run.h"
#include "wasm_check.h"
#include "wasm_key.h"
#include "wasm_kit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TOOL_MS = 120000, C_MAX = 64 << 20, LIB_MAX = 16 << 20 };   // by the clock, at low priority: a busy PC must not refuse a good mod
#define TOOL_MEMORY (2ull << 30)
#define FRAME "-Wframe-larger-than=4096"             // bytes of stack one function may take: shim.c checks where a frame starts, not where it ends
#define ROOM_NEEDED (64ll << 20)                     // of the disk, for a build
#define NO_ROOM "There is not enough space on the disk to make this mod ready."
#define TOO_MUCH "This mod's code is too large."
#define NO_WRITE "This mod can't be made ready: its folder for libraries can't be written to."
#define NO_KEY "This mod can't be made ready: the game can't keep its key for script mods in your user folder."

typedef struct {
    char out[1100], work[1200];
    const WasmTools *tools;
    int (*stop)(void);
    int broken;   // the tools are at fault
} Bench;

static int mine(char *why, size_t cap, const char *fmt, const char *s) { return snprintf(why, cap, fmt, s), 0; }
int wasm_build_room(const char *out) {
    const int64_t room = plat_disk_free(out);
    return room < 0 || room >= ROOM_NEEDED;
}
static int short_of(const Bench *b, int64_t bytes) {   // 0 when the system does not say what is free
    const int64_t room = plat_disk_free(b->out);
    return room >= 0 && room < bytes;
}
static int cannot_write(const Bench *b, char *why, size_t cap) { return mine(why, cap, "%s", short_of(b, ROOM_NEEDED) ? NO_ROOM : NO_WRITE); }

// A folder of this process and thread. The start time tells it from one an earlier process with the same number left behind.
static void set_work(Bench *b) {
    const uint32_t pid = plat_process_id();
    snprintf(b->work, sizeof b->work, "%s/work-%u-%lld-%u", b->out, pid, (long long)plat_process_start_time(pid), plat_thread_id());
}

static int remove_entry(const char *name, int kind, uint64_t size, void *ctx) {
    char path[1300];
    (void)size;
    if (snprintf(path, sizeof path, "%s/%s", (const char *)ctx, name) >= (int)sizeof path) return 1;
    if (kind == PLAT_FS_DIR) wasm_build_remove(path);
    else if (plat_fs_unlink(path) != PLAT_FS_OK && kind == PLAT_FS_LINK) plat_fs_rmdir(path);   // Windows removes a link to a folder as a folder; never followed
    return 1;
}
void wasm_build_remove(const char *dir) {
    plat_fs_list(dir, remove_entry, (void *)dir);
    plat_fs_rmdir(dir);
}

static int write_in(const Bench *b, const char *name, const void *data, size_t n) {
    char path[1300];
    return snprintf(path, sizeof path, "%s/%s", b->work, name) < (int)sizeof path && plat_file_write(path, data, n);
}
// What a tool made; NULL with why.
static void *read_in(const Bench *b, const char *name, int64_t max, uint64_t *n, char *why, size_t cap) {
    char path[1300];
    snprintf(path, sizeof path, "%s/%s", b->work, name);
    const int64_t size = plat_file_size(path);
    if (size > max) return mine(why, cap, "%s", TOO_MUCH), NULL;
    void *p = size > 0 ? plat_file_read(path, n) : NULL;
    if (!p) cannot_write(b, why, cap);
    return p;
}

// The first line of a tool's output that names an error, without the place in front of it.
static void first_error(char *text, char *out, size_t cap) {
    char *at = strstr(text, "error: ");
    if (at) at += 7;
    else at = *text ? text : "no reason given";
    const size_t n = strcspn(at, "\r\n");
    snprintf(out, cap, "%.*s", (int)(n < 160 ? n : 160), at);
    for (char *c = out; *c; c++)
        if ((unsigned char)*c < 32 || (unsigned char)*c > 126) *c = '?';   // it may quote the module
}

static int tool(const Bench *b, const char *exe, const char *const *args, char *text, size_t cap) {
    const ToolRun run = {.exe = exe, .args = args, .dir = b->work, .ms = TOOL_MS, .memory = TOOL_MEMORY, .stop = b->stop};
    return tool_run(&run, text, cap);
}

static int right_wasm2c(Bench *b, char *why, size_t cap) {
    static const char *const ask[] = {"--version", NULL};
    char text[200];
    const size_t n = sizeof WASM2C_VERSION - 1;
    if (!tool(b, b->tools->wasm2c, ask, text, sizeof text) && !strncmp(text, WASM2C_VERSION, n) && strspn(text + n, "\r\n") == strlen(text + n)) return 1;
    b->broken = 1;
    return mine(why, cap, "%s", "The wasm2c here is not version " WASM2C_VERSION ", or does not start.");
}

// The module's C with its limits as mod.c, and what the shim must know of it.
static int make_c(const Bench *b, const WasmChecked *m, char *why, size_t cap) {
    static const char *const args[] = {"mod.wasm", "-n", "mod", "-o", "mod.w.c", "--disable-exceptions", "--disable-simd", "--disable-tail-call",
        "--disable-memory64", "--disable-multi-memory", "--disable-relaxed-simd", "--disable-extended-const", "--disable-annotations", NULL};
    char text[4096], no[200], heard[4096] = "";   // room for the 64 handlers wasm_check.c can count
    const int code = tool(b, b->tools->wasm2c, args, text, sizeof text);
    uint64_t n = 0;
    if (code < 0) return mine(why, cap, "%s", code == TOOL_TOO_LONG ? "This mod's code took too long to translate." : "wasm2c does not start.");
    if (code && short_of(b, 8 << 20)) return mine(why, cap, "%s", NO_ROOM);
    if (code) return first_error(text, no, sizeof no), mine(why, cap, "This mod's code can't be used: %s.", no);
    char *c = read_in(b, "mod.w.c", C_MAX, &n, why, cap);
    if (!c) return 0;
    size_t made = 0;
    char *limited = wasm_step_pass(c, n, &made, no, sizeof no);
    free(c);
    if (!limited) return mine(why, cap, "This mod's code can't be used: %s.", no);
    size_t at = 0;
    int draws = 0, screen = 0;
    at += (size_t)snprintf(heard, sizeof heard, "#define MOD_HANDLERS");
    for (int i = 0; wasm_export_names[i]; i++)
        if (!(m->exports >> i & 1)) continue;
        else if (!strcmp(wasm_export_names[i], "draw")) draws = 1;
        else if (!strncmp(wasm_export_names[i], "screen_", 7)) screen = 1;
        else at += (size_t)snprintf(heard + at, sizeof heard - at, " X(%s)", wasm_export_names[i]);
    at += (size_t)snprintf(heard + at, sizeof heard - at, "%s%s\n", draws ? "\n#define MOD_DRAWS" : "", screen ? "\n#define MOD_SCREEN" : "");
    const int ok = write_in(b, "mod.c", limited, made) && write_in(b, "handlers.h", heard, at);
    free(limited);
    return ok ? 1 : cannot_write(b, why, cap);
}

static int compile(Bench *b, const WasmChecked *m, char *why, size_t cap) {
    const char *args[48] = {"-O2", "-std=gnu11", "-shared", "-s", "-DNDEBUG", "-fno-strict-aliasing",
        "-Wno-everything", "-Werror=frame-larger-than", FRAME,   // not -w, which would switch the last two off as well
        "-DWASM_RT_MEMCHECK_BOUNDS_CHECK=1", "-DWASM_RT_USE_MMAP=0",   // from the heap: WABT's reserved kind can be freed and still written to when a PC runs out
        "-DWASM_RT_NONCONFORMING_UNCHECKED_STACK_EXHAUSTION=1", "-DMOD_C=<mod.c>",
        "-include", "handlers.h", "-I", ".", "shim.c", "-o", "mod.lib"};
    int n = 0;
    while (args[n]) n++;
    if (m->imports) args[n++] = "-DMOD_IMPORTS";
#ifdef _WIN32
    args[n++] = "-Wl,--no-insert-timestamp";   // the same bytes each time
    args[n++] = "-fuse-ld=lld";   // the one XCX Setup has; GNU ld, which other Clangs take, can't open a path in letters outside the system's code page
    args[n++] = "-static";   // some compilers would have it need a DLL of theirs, which is not beside the game
#else
    char sysroot[1320];
    static const char *const more[] = {"--target=x86_64-linux-gnu", "-fuse-ld=lld", "-fPIC", "-fstack-clash-protection", "-fvisibility=hidden", "-Wl,-z,now", "-Wl,-z,defs", "-lpthread", "-lm"};
    for (size_t i = 0; i < sizeof more / sizeof *more; i++) args[n++] = more[i];
    snprintf(sysroot, sizeof sysroot, "--sysroot=%s", b->tools->sysroot);
    args[n++] = sysroot;
#endif
    char text[4096], no[200];
    const int code = tool(b, b->tools->clang, args, text, sizeof text);
    if (!code) return 1;
    b->broken = code == TOOL_NOT_STARTED;
    if (code < 0) return mine(why, cap, "%s", code == TOOL_TOO_LONG ? "This mod's code took too long to compile." : "The compiler does not start.");
    if (short_of(b, 8 << 20)) return mine(why, cap, "%s", NO_ROOM);
    first_error(text, no, sizeof no);
    return mine(why, cap, "This mod's code can't be compiled: %s.", no);
}

static int is_there(const char *path, const void *data, uint64_t n) {
    uint64_t was = 0;
    uint8_t *there = plat_file_read(path, &was);
    const int same = there && was == n && !memcmp(there, data, n);
    free(there);
    return same;
}
// Another game may make the same file at the same time, and Windows does not let one be replaced while it is loaded or being read: one with
// the same bytes is as good as ours, and a reader is soon done.
static int settle(const char *from, const char *path, const void *data, uint64_t n) {
    for (int i = 0; i < 100; i++, plat_sleep_ms(20))
        if (is_there(path, data, n) || (plat_file_flush(from) && plat_fs_replace(from, path) == PLAT_FS_OK)) return 1;
    return 0;
}
// The library and then its note, each whole or not there: without a note no library is loaded.
static int put(const Bench *b, const char sha[65], char *why, size_t cap) {
    uint64_t n = 0;
    uint8_t *lib = read_in(b, "mod.lib", LIB_MAX, &n, why, cap);
    if (!lib) return 0;
    char all[400], name[80], hash[65], path[1300], from[1300], beside[1300], note[500], called[WASM_NOTE_NAME];
    if (!wasm_key_note(sha, called)) return free(lib), mine(why, cap, "%s", NO_KEY);
    // named after all it is made from, so a library in use is never written over by one of another kind
    snprintf(all, sizeof all, "%s %s %s", called, wasm_kit_hash(), b->tools->id);
    wasm_hash(all, strlen(all), name), snprintf(name + 64, sizeof name - 64, "." WASM_LIB_EXT);
    wasm_hash(lib, n, hash);
    snprintf(from, sizeof from, "%s/mod.lib", b->work), snprintf(path, sizeof path, "%s/%s", b->out, name);
    snprintf(beside, sizeof beside, "%s/%s", b->out, called);
    snprintf(note, sizeof note, "{\"library\": \"%s\", \"sha256\": \"%s\", \"builder\": \"%s\", \"compiler\": \"%s\"", name, hash, wasm_kit_hash(), b->tools->id);
    const size_t len = wasm_key_sign(sha, note, sizeof note);
    if (!len) return free(lib), mine(why, cap, "%s", NO_KEY);
    int ok = settle(from, path, lib, n);
    free(lib);
    snprintf(from, sizeof from, "%s/mod.json", b->work);
    ok = ok && write_in(b, "mod.json", note, len) && settle(from, beside, note, len);
    return ok ? 1 : cannot_write(b, why, cap);
}

int wasm_build_takes(const uint8_t *data, size_t n, char *why, size_t cap) {
    char no[200];
    WasmChecked m;
    if (!wasm_check(data, n, &m, no, sizeof no)) return mine(why, cap, "This mod's code can't be used: %s.", no);
    free(m.bytes);
    return 1;
}

static int make(Bench *b, const uint8_t *data, size_t n, char *why, size_t cap) {
    char no[200], sha[65];
    WasmChecked m;
    if (!wasm_check(data, n, &m, no, sizeof no)) return mine(why, cap, "This mod's code can't be used: %s.", no);
    plat_file_mkdir_p(b->out), plat_file_mkdir_p(b->work);
    int ok = 0;
    wasm_hash(data, n, sha);
    if (!plat_dir_exists(b->work)) mine(why, cap, "%s", NO_WRITE);
    else if (short_of(b, ROOM_NEEDED)) mine(why, cap, "%s", NO_ROOM);
    else if (!wasm_key_make()) mine(why, cap, "%s", NO_KEY);
    else if (!write_in(b, "mod.wasm", m.bytes, m.n) || !wasm_kit_write(b->work)) cannot_write(b, why, cap);
    else ok = right_wasm2c(b, why, cap) && make_c(b, &m, why, cap) && compile(b, &m, why, cap) && put(b, sha, why, cap);
    free(m.bytes);
    wasm_build_remove(b->work);
    return ok;
}

int wasm_build_bytes(const uint8_t *data, size_t n, const char *out, const WasmTools *tools, int (*stop)(void), char *why, size_t cap) {
    Bench b = {.tools = tools, .stop = stop};
    if (snprintf(b.out, sizeof b.out, "%s", out) >= (int)sizeof b.out) return mine(why, cap, "%s", NO_WRITE);
    set_work(&b);
    const int ok = make(&b, data, n, why, cap);
    return b.broken ? WASM_BUILD_TOOLS : ok;
}

int wasm_build_one(const char *wasm, const char *out, const WasmTools *tools, char *why, size_t cap) {
    uint64_t n = 0;
    uint8_t *data = plat_file_size(wasm) > 0 ? plat_file_read(wasm, &n) : NULL;   // any size: the check says what is too large
    if (!data) return mine(why, cap, "%s", "The file can't be read.");
    const int ok = wasm_build_bytes(data, n, out, tools, NULL, why, cap) == 1;
    free(data);
    return ok;
}
