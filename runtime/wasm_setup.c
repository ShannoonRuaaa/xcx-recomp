// Where Setup's compiler is (wasm_setup.h).
#include "wasm_setup.h"
#include "mod_json.h"
#include "platform/platform.h"
#include "platform/tool_run.h"
#include "test_hooks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define EXE ".exe"
#define PYTHON "python/python.exe"
#else
#define EXE ""
#define PYTHON "python/bin/python3"
#endif

static int join(char out[1300], const char *a, const char *b) { return snprintf(out, 1300, "%s/%s", a, b) < 1300; }

// The programs of an unpacked Setup.
static int programs_in(const char *dir, WasmSetup *t) {
    if (t->want == WASM_SETUP_PYTHON) return join(t->python, dir, PYTHON) && plat_file_size(t->python) > 0 ? WASM_SETUP_OK : WASM_SETUP_NONE;
    if (!join(t->tools.clang, dir, "llvm/bin/clang" EXE) || !join(t->tools.wasm2c, dir, "bin/wasm2c" EXE) || !join(t->tools.sysroot, dir, "llvm/sysroot")) return WASM_SETUP_NONE;
    const int64_t c = plat_file_size(t->tools.clang), w = plat_file_size(t->tools.wasm2c);
    if (c <= 0) return WASM_SETUP_NONE;
#ifndef _WIN32
    if (!plat_dir_exists(t->tools.sysroot)) return WASM_SETUP_NONE;
#endif
    if (w <= 0) return WASM_SETUP_OLD;
    snprintf(t->tools.id, sizeof t->tools.id, "clang %lld wasm2c %lld", (long long)c, (long long)w);
    return WASM_SETUP_OK;
}

static int setup_at(const char *path, const char *old, WasmSetup *t) {
    if ((size_t)snprintf(t->from, sizeof t->from, "%s", path) >= sizeof t->from) return WASM_SETUP_NONE;
    t->packed = 0;
#ifndef _WIN32
    int64_t size = 0, date = 0;
    if (!plat_dir_exists(path) && plat_file_stat(path, &size, &date)) {   // an AppImage, whatever its name; what is in it shows once it is unpacked
        t->packed = 1;
        snprintf(t->tools.id, sizeof t->tools.id, "appimage %lld %lld", (long long)size, (long long)(date / 1000000000));
        char line[sizeof t->tools.id + 1];
        snprintf(line, sizeof line, "%s\n", t->tools.id);
        return size <= 0 ? WASM_SETUP_NONE : t->want == WASM_SETUP_TOOLS && strstr(old, line) ? WASM_SETUP_OLD : WASM_SETUP_OK;
    }
#endif
    (void)old;
    return programs_in(path, t);
}

// A release candidate's number in what follows the digits ("-rc2"); a release comes after all of its candidates.
static unsigned long candidate(const char *s) { return strncmp(s, "-rc", 3) ? (unsigned long)-1 : strtoul(s + 3, NULL, 10); }
// Whether version a (0.10.0) is newer than b.
static int newer(const char *a, const char *b) {
    for (;; a++, b++) {
        char *ea, *eb;
        const unsigned long x = strtoul(a, &ea, 10), y = strtoul(b, &eb, 10);
        if (x != y) return x > y;
        a = ea, b = eb;
        if (*a != '.' && *b != '.') return candidate(a) > candidate(b);
        if (*a != '.' || *b != '.') return *a == '.';
    }
}

typedef struct { const char *dir, *old; WasmSetup *t; int best; char version[64]; } Updates;   // the update keeps the Setup before it too: the newest counts
static int update_dir(const char *name, int kind, uint64_t size, void *ctx) {
    Updates *u = ctx;
    char path[1300];
    (void)size;
    if (kind != PLAT_FS_DIR || strncmp(name, "setup-", 6) || !join(path, u->dir, name)) return 1;
    const size_t n = strlen(name);
    if (n > 5 && !strcmp(name + n - 5, ".part")) return 1;   // still being unpacked
#ifndef _WIN32
    if (strlen(path) + 21 > sizeof path) return 1;
    strcat(path, "/XCX-Setup.AppImage");
#endif
    WasmSetup t = {.want = u->t->want};
    const int got = setup_at(path, u->old, &t);
    if (got > u->best || (got == WASM_SETUP_OK && newer(name + 6, u->version))) {
        u->best = got, *u->t = t;
        snprintf(u->version, sizeof u->version, "%s", name + 6);
    }
    return 1;
}

// "setup" of xcx-install.json: a whole path. json_copy takes no text with a \ in it, which each of a Windows path is written with; letters
// outside ASCII may stand as they are or as \u1234.
static int setup_named(const char *text, size_t n, char out[1300]) {
    const char *s = json_at(text, text + n, "setup"), *end = text + n;
    size_t o = 0;
    if (!s || *s != '"') return 0;
    for (s++; s < end && *s != '"'; s++) {
        uint32_t c = (uint8_t)*s;
        if (c == '\\') {
            if (++s >= end) return 0;
            if (*s == 'u') {
                uint32_t u[2] = {0};
                for (int k = 0; k < 2; k++) {
                    for (int i = 0; i < 4; i++) {
                        const char *hex = "0123456789abcdef", *at = ++s < end && *s ? strchr(hex, *s | 32) : NULL;
                        if (!at) return 0;
                        u[k] = u[k] << 4 | (uint32_t)(at - hex);
                    }
                    if (k || u[0] < 0xd800 || u[0] > 0xdbff || end - s < 3 || s[1] != '\\' || s[2] != 'u') break;
                    s += 2;   // the second half of a pair
                }
                c = u[1] ? 0x10000 + ((u[0] - 0xd800) << 10) + (u[1] - 0xdc00) : u[0];
                if (o + 4 >= 1300 || !c) return 0;
                if (c >= 0x10000) out[o++] = (char)(0xf0 | c >> 18), out[o++] = (char)(0x80 | (c >> 12 & 63)), out[o++] = (char)(0x80 | (c >> 6 & 63)), c = 0x80 | (c & 63);
                else if (c >= 0x800) out[o++] = (char)(0xe0 | c >> 12), out[o++] = (char)(0x80 | (c >> 6 & 63)), c = 0x80 | (c & 63);
                else if (c >= 0x80) out[o++] = (char)(0xc0 | c >> 6), c = 0x80 | (c & 63);
            } else c = (uint8_t)*s;   // \\, \/ and \"; a path has none of the others
        }
        if (o + 1 >= 1300) return 0;
        out[o++] = (char)c;
    }
    out[o] = 0;
#ifdef _WIN32
    return o > 3 && ((out[1] == ':' && strchr("\\/", out[2])) || (strchr("\\/", out[0]) && out[1] == out[0]));
#else
    return out[0] == '/';
#endif
}

int wasm_setup_find(const char *game, const char *old, WasmSetup *t) {
    char path[1300], where[1300] = "";
    int best = WASM_SETUP_NONE, got;
    // a test's Setup, and no other
    if (TEST_HOOKS_ON() && test_key("XCX_WASM_SETUP")) return setup_at(test_key("XCX_WASM_SETUP"), old, t);
    uint64_t n = 0;
    char *text = join(path, game, "xcx-install.json") ? (char *)plat_file_read(path, &n) : NULL;
    if (text && setup_named(text, n, where) && (best = setup_at(where, old, t)) == WASM_SETUP_OK) return free(text), best;
    free(text);
    snprintf(path, sizeof path, "%s", game);
    char *cut = plat_last_sep(path);
    if (cut) {   // XCX Launcher keeps the game in a folder of Setup's
        *cut = 0;
        if ((got = setup_at(path, old, t)) > best) best = got;
        if (best == WASM_SETUP_OK) return best;
    }
    if ((got = setup_at(game, old, t)) > best) best = got;
    if (best == WASM_SETUP_OK) return best;
    if (join(path, game, "update")) {
        Updates u = {path, old, t, best, ""};
        plat_fs_list(path, update_dir, &u);
        best = u.best;
    }
    return best;
}

int wasm_setup_unpack(WasmSetup *t, const char *dir, int (*stop)(void)) {
    if (!t->packed) return WASM_SETUP_OK;
    char out[400], root[1300];
    // the AppImage's own runtime does it, without mounting anything: a folder of ours is gone with the rest when we clean up
    static const char *const what[][2] = {[WASM_SETUP_TOOLS] = {"llvm", "bin/wasm2c"}, [WASM_SETUP_PYTHON] = {"python"}};
    for (int i = 0; i < 2 && what[t->want][i]; i++) {
        const char *const args[] = {"--appimage-extract", what[t->want][i], NULL};
        const ToolRun run = {.exe = t->from, .args = args, .dir = dir, .ms = 120000, .memory = 2ull << 30, .stop = stop};
        const int code = tool_run(&run, out, sizeof out);
        if (code < 0 || (code && !i)) return WASM_SETUP_BROKEN;   // one without bin/wasm2c may say so with its exit code: looked at below
    }
    char id[sizeof t->tools.id];   // stays the AppImage's: the next start compares it without unpacking anything
    memcpy(id, t->tools.id, sizeof id);
    const int got = join(root, dir, "squashfs-root") ? programs_in(root, t) : WASM_SETUP_NONE;
    memcpy(t->tools.id, id, sizeof id);
    return got == WASM_SETUP_NONE ? WASM_SETUP_BROKEN : got;
}
