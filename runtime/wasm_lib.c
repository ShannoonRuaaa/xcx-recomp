// The library made of a mod's .wasm (wasm_lib.h).
#include "wasm_lib.h"
#include "mod_json.h"
#include "mod_settings.h"
#include "platform/platform.h"
#include "wasm_key.h"
#include "wasm_kit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LIB_MAX = 16 << 20 };   // as the builder's (wasm_build.c)
#define NOT_YET "the game has not made it ready for this PC yet: its row in the Mods tab says how that goes"

static int is_hex64(const char *s, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) return 0;
    return n == 64;
}

static char built[1100];
static void find_dir(void *none) {
    (void)none;
    char dir[1024], *cut;
    if (!plat_exe_path(dir, sizeof dir) || !(cut = plat_last_sep(dir))) return;
    *cut = 0;
    snprintf(built, sizeof built, "%s/mods-built", dir);
}
const char *wasm_lib_dir(void) {
    static PlatOnce once;
    plat_once(&once, find_dir, NULL);
    return built;
}

// Where the library made of the module is, 0 with why. Its bytes are read and hashed before the system loads any of it, against a damaged
// or half copied file and one from an older build, and the note is signed with this PC's key (wasm_key.h): one made elsewhere is as good as
// none, and the game makes its own. A program that runs on this PC can change the file between the hash and the load, and the game as well.
static int library(const char *sha, char path[1300], const char **why) {
    char name[80], want[65], got[65], builder[80], called[WASM_NOTE_NAME];
    *why = NOT_YET;
    if (!wasm_lib_dir()[0] || !wasm_key_note(sha, called)) return 0;
    uint64_t n = 0;
    snprintf(path, 1300, "%s/%s", built, called);
    char *note = (char *)plat_file_read(path, &n);
    if (!note || !wasm_key_signed(sha, note, n)) return free(note), 0;
    const int by = json_copy(note, n, "builder", builder, sizeof builder);
    if (by && strcmp(builder, wasm_kit_hash())) return free(note), 0;   // of another version of the game
    const int ok = by && json_copy(note, n, "library", name, sizeof name) && json_copy(note, n, "sha256", want, sizeof want);
    free(note);
    const size_t len = ok ? strlen(name) : 0;
    *why = "the note of its build is damaged";
    if (!ok || len != 64 + sizeof WASM_LIB_EXT || !is_hex64(name, 64) || strcmp(name + 64, "." WASM_LIB_EXT) || !is_hex64(want, strlen(want))) return 0;
    snprintf(path, 1300, "%s/%s", built, name);
    const int64_t size = plat_file_size(path);
    uint8_t *bytes = size > 0 && size <= LIB_MAX ? plat_file_read(path, &n) : NULL;
    *why = "its library is not the one that was built";
    if (!bytes) return 0;
    wasm_hash(bytes, n, got);
    free(bytes);
    return !strcmp(got, want);
}

int wasm_lib_there(const char *sha) {
    char path[1300];
    const char *why;
    return library(sha, path, &why);
}

// Whose each open library is: one a script, a box or a page. base is written last and taken away first.
static struct { uintptr_t base; void *lib; char mod[65]; } loaded[2 * MOD_LIMIT];
static PlatMutex loaded_lock = PLAT_MUTEX_INIT;

static void belongs(void *lib, const WasmModApi *api, const char *mod) {
    char name[128];
    uintptr_t base = 0;
    if (!mod || !plat_module_of((uintptr_t)api, name, sizeof name, &base)) return;
    plat_mutex_lock(&loaded_lock);
    size_t i = 0;
    while (i < sizeof loaded / sizeof *loaded && loaded[i].base) i++;
    if (i < sizeof loaded / sizeof *loaded) {
        snprintf(loaded[i].mod, sizeof loaded[i].mod, "%s", mod), loaded[i].lib = lib;
        __atomic_store_n(&loaded[i].base, base, __ATOMIC_RELEASE);
    }
    plat_mutex_unlock(&loaded_lock);
}
const char *wasm_lib_mod(uintptr_t base) {
    for (size_t i = 0; base && i < sizeof loaded / sizeof *loaded; i++)
        if (__atomic_load_n(&loaded[i].base, __ATOMIC_ACQUIRE) == base) return loaded[i].mod;
    return NULL;
}
void wasm_lib_close(void *lib, const char *mod) {
    if (!lib) return;
    plat_mutex_lock(&loaded_lock);
    for (size_t i = 0; i < sizeof loaded / sizeof *loaded; i++)
        if (mod && loaded[i].base && loaded[i].lib == lib && !strcmp(loaded[i].mod, mod)) { __atomic_store_n(&loaded[i].base, 0, __ATOMIC_RELEASE); break; }   // one of its opens
    plat_mutex_unlock(&loaded_lock);
    plat_lib_close(lib);
}

void *wasm_lib_open(const char *sha, const char *mod, const WasmModApi **api, const char **why) {
    char path[1300];
    if (!library(sha, path, why)) return NULL;
    *why = "its library does not load";
    void *lib = plat_lib_open(path);
    if (!lib) return NULL;
    const WasmModApi *(*get)(void) = (const WasmModApi *(*)(void))plat_lib_sym(lib, "wasm_mod_api");
    *api = get ? get() : NULL;
    if (*api && (*api)->abi == WASM_MOD_ABI && (*api)->size == sizeof **api) return belongs(lib, *api, mod), lib;
    *why = "its library was built for another version of the game";
    plat_lib_close(lib);
    return NULL;
}

const char *wasm_stop_text(int code, char *buf, size_t cap) {
    static const char *const traps[] = {[1] = "read or wrote outside its memory", [2] = "divided to a number that does not fit", [3] = "divided by zero",
                                        [4] = "turned a number into one that does not fit", [5] = "stopped itself (unreachable)",
                                        [6] = "called a function that is not there", [10] = "called itself too deep"};
    switch (code) {
    case WASM_MOD_OUT_OF_STEPS: return "used more steps than it may";
    case WASM_MOD_REFUSED: return "refused";
    case WASM_MOD_BAD_POINTER: return "gave the game an address outside its memory";
    case WASM_MOD_WRONG_PLACE: return "made a call that another part of the mod may make, not this one";
    case WASM_MOD_TOO_MANY_SHAPES: return "drew more than 64 shapes";
    case WASM_MOD_SHOWS_TOO_MUCH: return "gave show more than 256 bytes";
    case WASM_MOD_NO_MEMORY: return "had no memory left on this PC";
    case WASM_MOD_NO_STACK: return "was called with too little stack left";
    }
    if (code > 0 && code < (int)(sizeof traps / sizeof *traps) && traps[code]) return traps[code];
    snprintf(buf, cap, "stopped (%d)", code);
    return buf;
}
