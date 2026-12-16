// xcx.ini: file-backed defaults for the XCX_* environment variables (docs/controls.md, xcx.ini.example).
// Format: "key = value" lines, '#' or ';' at the start of a line begins a comment, [sections] only group. A key is a
// variable name without "XCX_" (an optional XCX_ prefix is accepted), case-insensitive. A value is the rest of the
// line, trimmed, optionally in double quotes; an empty value counts as unset. The environment wins over the file.
//
// Live settings: cfg_set changes a value in memory (readers see the new pointer; the old string is kept, so a pointer
// cfg_get handed out stays valid) and cfg_save writes only the changed keys back, keeping the rest of the file.
// Readers take no lock: an entry is complete before n_entries counts it, and value pointers are swapped atomically.
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "low_memory.h"
#include "host.h"
#include "platform/platform.h"

#define PREFIX "XCX_"
#define PREFIX_LEN 4
#define CFG_MAX_KEYS 512

typedef struct { char *key, *value; int dirty, removed; } CfgEntry;   // key upper-case, without the prefix; value NULL after cfg_reset

static CfgEntry entries[CFG_MAX_KEYS];
static int n_entries;
static unsigned version;
static PlatMutex set_lock = PLAT_MUTEX_INIT;   // cfg_set, cfg_reset, cfg_save
static int save_ok = 1;                         // the last cfg_save_to wrote (or had nothing to write)

// The settings table: every name the runtime reads, the xcx.ini section of those the menu or a save may write, and
// for each setting the menu shows its default, its values and whether it applies at once. The rows live in
// runtime/cfg_rows/<area>.inc, one file per area or feature (runtime/cfg_rows/README.md), so two changes that add
// settings touch different files. tools/build_game.py writes cfg_rows_list.h, an #include of every such file in
// file-name order, beside the build's other generated headers (tools/cfg_rows.py).
//   CFG_KEY(key)                                   a name the runtime reads; a file key outside the table is logged
//                                                  as unknown
//   CFG_INI(key, section)                          also has an xcx.ini section, but no menu row (the bind_ keys)
//   CFG_ROW(key, section, default, values, live)   a setting the menu shows; section NULL: none
// Keys are upper-case, without the prefix. tests/cfg_rows_test.py fails when two rows claim one key or a key the
// runtime reads has no row.
//
// The section is where cfg_set writes a key the file lacks (xcx.ini.example's sections, which follow the F1 menu's
// tabs). Files laid out before that (frame rate rows in [frame rate], graphics rows in [display], languages in
// [language], cheats in [cheats]) need nothing: sections only group, and cfg_save_to puts a missing key after its
// commented example line wherever the file has it, so such a file grows in its own layout.
//
// The default is the only place one lives: consumers read cfg_value / cfg_int / cfg_double / cfg_bool. A row with an
// empty default has no fixed value (it depends on the machine); its consumer reads cfg_get and keeps an "unset" branch.
#define LIVE 1
#define RESTART 0
// Credit lines (who built a row, runtime/credits.c) share the row files; the tables here skip them.
#define CFG_CREDIT(k, v, b, o)
#define CFG_CREDIT_PARTS(k, v, p)

#define CFG_KEY(k) k,
#define CFG_INI(k, s) k,
#define CFG_ROW(k, s, d, v, l) k,
static const char *const known[] = {
#include "cfg_rows_list.h"
};
#undef CFG_KEY
#undef CFG_INI
#undef CFG_ROW

#define CFG_KEY(k)
#define CFG_INI(k, s) {k, s},
#define CFG_ROW(k, s, d, v, l) {k, s},
static const struct { const char *key, *section; } sections[] = {
#include "cfg_rows_list.h"
};
#undef CFG_KEY
#undef CFG_INI
#undef CFG_ROW

#define CFG_KEY(k)
#define CFG_INI(k, s)
#define CFG_ROW(k, s, d, v, l) {k, d, v, l},
static const CfgMeta metas[] = {
#include "cfg_rows_list.h"
};
#undef CFG_KEY
#undef CFG_INI
#undef CFG_ROW
#undef CFG_CREDIT
#undef CFG_CREDIT_PARTS

static int is_known(const char *key) {
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (!strcmp(known[i], key)) return 1;
    return 0;
}

static char *norm_key(char *key);

int cfg_known(const char *name) {
    char key[64];
    if (!name || strlen(name) >= sizeof key) return 0;
    snprintf(key, sizeof key, "%s", name);
    return is_known(norm_key(key));
}

// ---- command-line settings: --set KEY=VALUE, --fullscreen, --windowed ----------------------------------------------
// Each becomes the environment variable XCX_<KEY>, so it has the environment's priority everywhere (over xcx.ini, the
// device profile and the table; the menu greys it out) and a re-run of the process (memory.c reexec_or_fail) inherits
// it. Runs before mem_init: no heap use here beyond what setenv itself takes.
#define CMDLINE_MAX 64
static char cmdline_names[CMDLINE_MAX][96];   // "XCX_KEY=VALUE" (value cut), for cfg_init's log
static int n_cmdline;

static int cmdline_set(const char *assignment, const char *flag) {
    const char *eq = strchr(assignment, '=');
    char key[64], var[80];
    size_t kl = eq ? (size_t)(eq - assignment) : 0;
    if (!eq || !kl || kl >= sizeof key) {
        fprintf(stderr, "%s: expected KEY=VALUE (a key of xcx.ini, as in xcx.ini.example), not '%s'\n", flag, assignment);
        return 0;
    }
    memcpy(key, assignment, kl);
    key[kl] = 0;
    char *k = norm_key(key);
    if (!is_known(k)) {
        fprintf(stderr, "%s: unknown setting '%.*s': the keys are those of xcx.ini (xcx.ini.example, docs/controls.md)\n",
                flag, (int)kl, assignment);
        return 0;
    }
    if (!eq[1]) {   // Windows removes a variable set to "", so an empty value could not mean the same on both
        fprintf(stderr, "%s: %s needs a value; leave the option out to keep xcx.ini's\n", flag, k);
        return 0;
    }
    snprintf(var, sizeof var, PREFIX "%s", k);
    if (!plat_setenv(var, eq + 1)) {
        fprintf(stderr, "%s: cannot set %s\n", flag, var);
        return 0;
    }
    if (n_cmdline < CMDLINE_MAX) snprintf(cmdline_names[n_cmdline++], sizeof *cmdline_names, "%s=%s", var, eq + 1);
    return 1;
}

int cfg_args(int *argc, char **argv) {
    int out = 1;
    for (int i = 1; i < *argc; i++) {
        const char *a = argv[i];
        int ok = 1;
        if (!strcmp(a, "--set")) {
            if (i + 1 == *argc) {
                fprintf(stderr, "--set: expected KEY=VALUE after it\n");
                return 0;
            }
            ok = cmdline_set(argv[++i], "--set");
        } else if (!strncmp(a, "--set=", 6)) {
            ok = cmdline_set(a + 6, "--set");
        } else if (!strcmp(a, "--fullscreen")) {
            ok = cmdline_set("FULLSCREEN=1", a);
        } else if (!strcmp(a, "--windowed")) {
            ok = cmdline_set("FULLSCREEN=0", a);
        } else {
            argv[out++] = argv[i];
            continue;
        }
        if (!ok) return 0;
    }
    argv[out] = NULL;
    *argc = out;
    return 1;
}

static void clear(void) {
    for (int i = 0; i < n_entries; i++) free(entries[i].key), free(entries[i].value);
    n_entries = 0;
}

static char *trim(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = 0;
    return s;
}

// The upper-case key without the prefix, in place.
static char *norm_key(char *key) {
    for (char *p = key; *p; p++) *p = (char)toupper((unsigned char)*p);
    return strncmp(key, PREFIX, PREFIX_LEN) ? key : key + PREFIX_LEN;
}

static void add(char *key, char *value, int line) {
    key = norm_key(key);
    size_t vl = strlen(value);
    if (vl >= 2 && value[0] == '"' && value[vl - 1] == '"') value[vl - 1] = 0, value++;
    if (!*key) return;
    if (!is_known(key)) rt_log("cfg: xcx.ini line %d: unknown key '%s'", line, key);
    if (!*value) return;   // "key =" leaves the setting at its default
    for (int i = 0; i < n_entries; i++)
        if (!strcmp(entries[i].key, key)) {   // a repeated key: the later line wins
            free(entries[i].value);
            entries[i].value = strdup(value);
            return;
        }
    if (n_entries == CFG_MAX_KEYS) return;
    entries[n_entries++] = (CfgEntry){strdup(key), strdup(value), 0, 0};
}

int cfg_load(const char *path) {
    clear();
    uint64_t size = 0;
    uint8_t *data = plat_file_read(path, &size);
    if (!data) return 0;
    char *p = (char *)data;
    if (size >= 3 && !memcmp(p, "\xEF\xBB\xBF", 3)) p += 3;   // editors add a BOM
    for (int line = 1; *p; line++) {
        char *eol = strchr(p, '\n');
        if (eol) *eol = 0;
        char *s = trim(p);
        char *eq = strchr(s, '=');
        if (*s && *s != '#' && *s != ';' && *s != '[') {
            if (!eq) rt_log("cfg: xcx.ini line %d: no '=' in '%s'", line, s);
            else {
                *eq = 0;
                add(trim(s), trim(eq + 1), line);
            }
        }
        if (!eol) break;
        p = eol + 1;
    }
    free(data);
    return 1;
}

// ---- device profiles: defaults for a known machine, below the environment and xcx.ini and above the table, so any
// key the player sets wins and resetting a key in the menu returns to the profile's value. XCX_DEVICE_PROFILE = auto
// (default: the Steam Deck when the firmware says so), desktop (none) or deck.
//
// The Steam Deck (LCD Jupiter, OLED Galileo; 1280x800, 16:10, 4 Zen 2 cores, RDNA 2 with 8 CUs sharing 16 GB): the game
// at 1280x720 with its own 5/6 scene, letterboxed in the 16:10 screen (XCX_PICTURE_FIT) until the game draws 16:10
// itself; fullscreen and vsync, as gamescope composes Game Mode; 40 fps, which divides 40 Hz (and 120 Hz on the OLED).
// Measured on an OLED (docs/steam-deck.md): with these values alone the game thread's CPU work holds the Deck to
// about 37 fps in the open and 33 in New Los Angeles, under the 40 limit; with REPLAY_ASYNC on it holds 40 in both.
// There the Vulkan replay thread is the limit (about 96% busy in New Los Angeles at 60), so the profile also turns on
// the recorder thread (VK_RECORDER, off on other AMD GPUs): 46 to 58 fps in New Los Angeles at 60, a 50 minute run
// and about 100 menu opens under RADV without a device loss.
static const struct { const char *key, *value; } DECK[] = {
    {"FULLSCREEN", "1"}, {"WINDOW_SIZE", "1280x800"}, {"OUTPUT_RES", "1280x720"}, {"RENDER_SCALE", "game"},
    {"VK_PRESENT", "fifo"}, {"FPS_LIMIT", "40"}, {"REPLAY_ASYNC", "1"}, {"VK_RECORDER", "1"},
};
static int profile = -1;   // 0 none, 1 Steam Deck

static int read_line(const char *path, char *out, size_t n) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int ok = fgets(out, (int)n, f) != NULL;
    fclose(f);
    out[ok ? strcspn(out, "\r\n") : 0] = 0;
    return ok;
}

// The Steam Deck: Valve's board, product Jupiter or Galileo (/sys/class/dmi/id); SteamDeck=1, which Steam sets on it.
static int on_steam_deck(void) {
    const char *env = getenv("SteamDeck");
    if (env && !strcmp(env, "1")) return 1;
    char vendor[64], product[64];
    return read_line("/sys/class/dmi/id/board_vendor", vendor, sizeof vendor) && !strcmp(vendor, "Valve") &&
           read_line("/sys/class/dmi/id/product_name", product, sizeof product) &&
           (!strcmp(product, "Jupiter") || !strcmp(product, "Galileo"));
}

static const char *raw_get(const char *name);

static int profile_of(void) {
    int p = __atomic_load_n(&profile, __ATOMIC_ACQUIRE);
    if (p >= 0) return p;
    const char *set = raw_get(PREFIX "DEVICE_PROFILE");
    if (set && !strcmp(set, "deck")) p = 1;
    else if (set && *set && strcmp(set, "auto")) p = 0;
    else p = on_steam_deck();
    __atomic_store_n(&profile, p, __ATOMIC_RELEASE);
    return p;
}

const char *cfg_device_profile(void) { return profile_of() ? "deck" : "desktop"; }

static const char *raw_get(const char *name) {
    const char *e = getenv(name);
    if (e || strncmp(name, PREFIX, PREFIX_LEN)) return e;
    int n = __atomic_load_n(&n_entries, __ATOMIC_ACQUIRE);
    for (int i = 0; i < n; i++)
        if (!strcasecmp(entries[i].key, name + PREFIX_LEN)) return __atomic_load_n(&entries[i].value, __ATOMIC_ACQUIRE);
    return NULL;
}

static int low_memory;

int cfg_low_memory(void) { return low_memory; }

const char *cfg_get(const char *name) {
    const char *v = raw_get(name);
    if (v || strncmp(name, PREFIX, PREFIX_LEN)) return v;
    if (low_memory) {
        const char *key = name + PREFIX_LEN;
        if (!strcasecmp(key, "VMA_BLOCK_MIB")) return "16";
        if (!strcasecmp(key, "TEX_RELEASED_MIB")) return "16";
        if (!strcasecmp(key, "TEX_VRAM_PRESSURE")) return "75";
        if (!strcasecmp(key, "VRAM_HEADROOM")) return "0";
        if (!strcasecmp(key, "XLATE_PROCS") || !strcasecmp(key, "PREWARM_XLATE") ||
            !strcasecmp(key, "LIB_PREBUILD_THREADS") || !strcasecmp(key, "SHADER_PREPARE_THREADS")) return "1";
    }
    if (!profile_of()) return NULL;
    for (size_t i = 0; i < sizeof DECK / sizeof *DECK; i++)
        if (!strcasecmp(DECK[i].key, name + PREFIX_LEN)) return DECK[i].value;
    return NULL;
}

// Whether name's value comes from the player (the environment or xcx.ini), not a profile or the table.
int cfg_is_set(const char *name) { return raw_get(name) != NULL; }

unsigned cfg_version(void) { return __atomic_load_n(&version, __ATOMIC_ACQUIRE); }

int cfg_from_env(const char *name) { return getenv(name) != NULL; }

void cfg_set(const char *name, const char *value) {
    if (strncmp(name, PREFIX, PREFIX_LEN) || !value) return;
    char key[64];
    snprintf(key, sizeof key, "%s", name + PREFIX_LEN);
    for (char *p = key; *p; p++) *p = (char)toupper((unsigned char)*p);
    plat_mutex_lock(&set_lock);
    int i = 0, n = n_entries;
    while (i < n && strcmp(entries[i].key, key)) i++;
    if (i < n) {
        if (!entries[i].value || strcmp(entries[i].value, value)) {
            __atomic_store_n(&entries[i].value, strdup(value), __ATOMIC_RELEASE);   // the old string stays for readers
            entries[i].dirty = 1;
        }
        entries[i].removed = 0;   // a value set after cfg_reset replaces the line instead of deleting it
    } else if (n < CFG_MAX_KEYS) {
        entries[n] = (CfgEntry){strdup(key), strdup(value), 1, 0};
        __atomic_store_n(&n_entries, n + 1, __ATOMIC_RELEASE);
    }
    __atomic_add_fetch(&version, 1, __ATOMIC_RELEASE);
    plat_mutex_unlock(&set_lock);
}

int cfg_reset(const char *const *keys, int n) {
    int done = 0;
    plat_mutex_lock(&set_lock);
    for (int k = 0; k < n; k++) {
        char key[64], var[80];
        snprintf(key, sizeof key, "%s", keys[k]);
        const char *name = norm_key(key);
        snprintf(var, sizeof var, PREFIX "%s", name);
        if (getenv(var)) continue;   // the environment wins; the file line stays
        int i = 0;
        while (i < n_entries && strcmp(entries[i].key, name)) i++;
        if (i == n_entries) {   // no value in memory ("key =" in the file): the line still has to go
            if (i == CFG_MAX_KEYS) continue;
            entries[i] = (CfgEntry){strdup(name), NULL, 0, 1};
            __atomic_store_n(&n_entries, i + 1, __ATOMIC_RELEASE);
        } else if (entries[i].value) {
            __atomic_store_n(&entries[i].value, NULL, __ATOMIC_RELEASE);   // the old string stays for readers
            entries[i].dirty = 0;
            entries[i].removed = 1;   // cfg_save_to deletes the key's lines
            done++;
        } else {
            entries[i].removed = 1;
        }
    }
    if (done) __atomic_add_fetch(&version, 1, __ATOMIC_RELEASE);
    plat_mutex_unlock(&set_lock);
    return done;
}

int cfg_last_save_ok(void) { return __atomic_load_n(&save_ok, __ATOMIC_ACQUIRE); }

void cfg_each_active(void (*cb)(const char *key, const char *value, int from_env, void *ctx), void *ctx) {
    int n = __atomic_load_n(&n_entries, __ATOMIC_ACQUIRE);
    for (int i = 0; i < n; i++) {
        const char *v = __atomic_load_n(&entries[i].value, __ATOMIC_ACQUIRE);
        if (v) cb(entries[i].key, v, 0, ctx);
    }
    for (size_t i = 0; i < sizeof known / sizeof *known; i++) {
        char var[80];
        snprintf(var, sizeof var, PREFIX "%s", known[i]);
        const char *e = getenv(var);
        if (e) cb(known[i], e, 1, ctx);
    }
}

const CfgMeta *cfg_meta(const char *key) {
    char k[64];
    snprintf(k, sizeof k, "%s", key);
    const char *name = norm_key(k);
    for (size_t i = 0; i < sizeof metas / sizeof *metas; i++)
        if (!strcmp(metas[i].key, name)) return &metas[i];
    return NULL;
}

const CfgMeta *cfg_meta_at(int i) { return i >= 0 && (size_t)i < sizeof metas / sizeof *metas ? &metas[i] : NULL; }

const char *cfg_value(const char *name) {
    const char *e = cfg_get(name);
    if (e && *e) return e;
    const CfgMeta *m = cfg_meta(name);
    if (!m) rt_fatal("cfg: %s has no row in the settings table", name);
    return m->def;
}

// The row's default as a number, for a set value that does not parse.
static double default_number(const char *name) {
    return strtod(cfg_meta(name)->def, NULL);
}

double cfg_double(const char *name) {
    const char *v = cfg_value(name);
    char *end;
    double d = strtod(v, &end);
    return end == v || *end || d != d ? default_number(name) : d;
}

int cfg_int(const char *name) {
    const char *v = cfg_value(name);
    char *end;
    long l = strtol(v, &end, 10);
    return end == v || *end ? (int)default_number(name) : (int)l;
}

int cfg_bool(const char *name) { return strcmp(cfg_value(name), "0") != 0; }

// ---- cfg_save: the file as lines, each with its line ending
typedef struct { const char *s; size_t n; } Line;   // n includes the '\n' (and '\r') when present

static int line_count(const char *p, size_t size) {
    int n = 0;
    for (size_t i = 0; i < size; i++) n += p[i] == '\n';
    return n + 1;
}

// The line's text without its ending, BOM and surrounding blanks, into out.
static void line_text(const Line *l, int first, char *out, size_t cap) {
    size_t n = l->n;
    const char *s = l->s;
    if (first && n >= 3 && !memcmp(s, "\xEF\xBB\xBF", 3)) s += 3, n -= 3;
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r')) n--;
    if (n >= cap) n = cap - 1;
    memcpy(out, s, n);
    out[n] = 0;
    char *t = trim(out);
    memmove(out, t, strlen(t) + 1);
}

// The key of a "key = value" line (comment = 0) or of a commented "# key = value" line (comment = 1), normalised,
// into key; 0 when the line is not one.
static int line_key(const char *text, int comment, char *key, size_t cap) {
    if (comment) {
        if (*text != '#' && *text != ';') return 0;
        text++;
        while (*text == ' ' || *text == '\t') text++;
    }
    if (!*text || *text == '#' || *text == ';' || *text == '[') return 0;
    const char *eq = strchr(text, '=');
    if (!eq) return 0;
    size_t n = (size_t)(eq - text);
    while (n && (text[n - 1] == ' ' || text[n - 1] == '\t')) n--;
    if (!n || n >= cap) return 0;
    for (size_t i = 0; i < n; i++)
        if (!isalnum((unsigned char)text[i]) && text[i] != '_') return 0;
    char tmp[128];
    memcpy(tmp, text, n);
    tmp[n] = 0;
    snprintf(key, cap, "%s", norm_key(tmp));
    return 1;
}

// The section name of a "[name]" line, lower-case, into out; 0 when the line is not one.
static int line_section(const char *text, char *out, size_t cap) {
    if (*text != '[') return 0;
    const char *e = strchr(text, ']');
    if (!e) return 0;
    char tmp[128];
    size_t n = (size_t)(e - text - 1);
    if (n >= sizeof tmp) n = sizeof tmp - 1;
    memcpy(tmp, text + 1, n);
    tmp[n] = 0;
    snprintf(out, cap, "%s", trim(tmp));
    for (char *p = out; *p; p++) *p = (char)tolower((unsigned char)*p);
    return 1;
}

typedef struct { char *buf; size_t n, cap; } Out;
static void put(Out *o, const char *s, size_t n) {
    if (o->n + n + 1 > o->cap) {
        o->cap = (o->n + n + 1) * 2;
        o->buf = realloc(o->buf, o->cap);
        if (!o->buf) rt_fatal("cfg: out of memory writing xcx.ini");
    }
    memcpy(o->buf + o->n, s, n);
    o->n += n;
}
static void puts_(Out *o, const char *s) { put(o, s, strlen(s)); }

static const char *section_of(const char *key) {
    for (size_t i = 0; i < sizeof sections / sizeof *sections; i++)
        if (!strcmp(sections[i].key, key)) return sections[i].section;
    return NULL;
}

// "key = value" + eol for entry e (key lower-case)
static void put_entry(Out *o, const CfgEntry *e, const char *eol) {
    char k[64];
    snprintf(k, sizeof k, "%s", e->key);
    for (char *p = k; *p; p++) *p = (char)tolower((unsigned char)*p);
    puts_(o, k);
    puts_(o, " = ");
    puts_(o, e->value);
    puts_(o, eol);
}

int cfg_save_to(const char *path) {
    plat_mutex_lock(&set_lock);
    int n = n_entries, any = 0;
    for (int i = 0; i < n; i++) any |= entries[i].dirty | entries[i].removed;
    if (!any) {
        __atomic_store_n(&save_ok, 1, __ATOMIC_RELEASE);
        plat_mutex_unlock(&set_lock);
        return 1;
    }
    uint64_t size = 0;
    uint8_t *data = plat_file_read(path, &size);
    if (!data && plat_file_exists(path) && plat_file_size(path) != 0) {
        // the file is there but unreadable (locked, transient error): rebuilding it from nothing would lose its lines
        rt_log("cfg: cannot read %s, nothing written", path);
        __atomic_store_n(&save_ok, 0, __ATOMIC_RELEASE);
        plat_mutex_unlock(&set_lock);
        return 0;
    }
    const char *text = data ? (const char *)data : "";
    int nl = data ? line_count(text, size) : 0;
    Line *lines = calloc((size_t)nl + 1, sizeof *lines);
    // after[i]: entries to write after line i (-1 = none); replace[i]: the entry whose value line i now carries
    int *replace = malloc(sizeof(int) * ((size_t)nl + 1)), *after_key = malloc(sizeof(int) * (size_t)(n + 1));
    char *drop = calloc((size_t)nl + 1, 1);   // lines of a reset key
    if (!lines || !replace || !after_key || !drop) rt_fatal("cfg: out of memory writing xcx.ini");
    for (int i = 0, at = 0; i < nl; i++) {
        size_t start = (size_t)at;
        while ((uint64_t)at < size && text[at] != '\n') at++;
        if ((uint64_t)at < size) at++;
        lines[i] = (Line){text + start, (size_t)at - start};
        replace[i] = -1;
    }
    if (nl && !lines[nl - 1].n) nl--;   // the text ended with a newline: no last empty line
    const char *eol = data && strstr(text, "\r\n") ? "\r\n" : "\n";
    char t[1024], k[128], sec[128];
    for (int e = 0; e < n; e++) {
        after_key[e] = -2;   // -2 clean, -1 append in a new section at the end, >= 0 insert after that line
        if (entries[e].removed)
            for (int i = 0; i < nl; i++) {
                line_text(&lines[i], i == 0, t, sizeof t);
                if (line_key(t, 0, k, sizeof k) && !strcmp(k, entries[e].key)) drop[i] = 1;
            }
        if (!entries[e].dirty) continue;
        int last = -1;
        for (int i = 0; i < nl; i++) {
            line_text(&lines[i], i == 0, t, sizeof t);
            if (line_key(t, 0, k, sizeof k) && !strcmp(k, entries[e].key)) last = i;
        }
        if (last >= 0) {
            replace[last] = e;
            continue;
        }
        // after the key's commented example line: the one in its section, else one anywhere (a file laid out in an
        // older version of the example keeps its layout); else at the end of its section; else (-1) a new section
        const char *want = section_of(entries[e].key);
        int in = 0, example = -1, elsewhere = -1, tail = -1;
        for (int i = 0; i < nl; i++) {
            line_text(&lines[i], i == 0, t, sizeof t);
            if (line_section(t, sec, sizeof sec)) {
                in = want && !strcmp(sec, want);
                if (in) tail = i;
                continue;
            }
            if (in && *t) tail = i;
            if (line_key(t, 1, k, sizeof k) && !strcmp(k, entries[e].key)) {
                if (in) example = i;
                else if (elsewhere < 0) elsewhere = i;
            }
        }
        after_key[e] = example >= 0 ? example : elsewhere >= 0 ? elsewhere : tail;
    }
    Out o = {0};
    for (int i = 0; i < nl; i++) {
        if (drop[i]) {
            // the line leaves the file; keys inserted after it still need a line ending before them
        } else if (replace[i] >= 0) {
            // keep the line's indentation and key spelling, put the new value after " = "
            const char *s = lines[i].s;
            size_t len = lines[i].n;
            if (i == 0 && len >= 3 && !memcmp(s, "\xEF\xBB\xBF", 3)) put(&o, s, 3), s += 3, len -= 3;
            const char *eq = memchr(s, '=', len);
            size_t kn = (size_t)(eq - s);
            while (kn && (s[kn - 1] == ' ' || s[kn - 1] == '\t')) kn--;
            put(&o, s, kn);
            puts_(&o, " = ");
            puts_(&o, entries[replace[i]].value);
            int had_eol = len && s[len - 1] == '\n';
            if (had_eol) puts_(&o, eol);
        } else {
            put(&o, lines[i].s, lines[i].n);
        }
        for (int e = 0; e < n; e++)
            if (after_key[e] == i) {
                if (o.n && o.buf[o.n - 1] != '\n') puts_(&o, eol);
                put_entry(&o, &entries[e], eol);
            }
    }
    // keys whose section the file lacks: one new section each, at the end
    for (int e = 0; e < n; e++) {
        if (after_key[e] != -1) continue;
        const char *want = section_of(entries[e].key);
        if (o.n && o.buf[o.n - 1] != '\n') puts_(&o, eol);
        if (want) {
            if (o.n) puts_(&o, eol);
            puts_(&o, "[");
            puts_(&o, want);
            puts_(&o, "]");
            puts_(&o, eol);
        }
        put_entry(&o, &entries[e], eol);
        // the following keys of the same new section go right after this one
        for (int f = e + 1; f < n && want; f++)
            if (after_key[f] == -1 && section_of(entries[f].key) && !strcmp(section_of(entries[f].key), want)) {
                put_entry(&o, &entries[f], eol);
                after_key[f] = -3;
            }
    }
    int ok = plat_file_write_atomic(path, o.buf ? o.buf : "", o.n);
    if (ok)
        for (int e = 0; e < n; e++) entries[e].dirty = entries[e].removed = 0;
    else
        rt_log("cfg: cannot write %s", path);
    __atomic_store_n(&save_ok, ok ? 1 : 0, __ATOMIC_RELEASE);
    free(o.buf);
    free(drop);
    free(after_key);
    free(replace);
    free(lines);
    free(data);
    plat_mutex_unlock(&set_lock);
    return ok;
}

static char ini_path[1024];

static int find_ini(void) {
    if (ini_path[0]) return 1;
    // Test hook (test_hooks.h): XCX_INI=<file> reads and writes that file instead, so an unattended test that changes
    // settings leaves the player's xcx.ini alone. From the environment, as every test key is.
#ifndef XCX_NO_TEST_HOOKS
    const char *over = getenv("XCX_INI");
    if (over && *over && strcmp(over, "0")) {   // set as every test key is (test_hooks.c test_key_set)
        snprintf(ini_path, sizeof ini_path, "%s", over);
        return 1;
    }
#endif
    char path[1024];
    if (!plat_exe_path(path, sizeof path)) return 0;
    char *cut = plat_last_sep(path);
    if (!cut) cut = strrchr(path, '/');
    if (!cut || cut + 10 >= path + sizeof path) return 0;
    strcpy(cut + 1, "xcx.ini");
    snprintf(ini_path, sizeof ini_path, "%s", path);
    return 1;
}

static int saves_held;

void cfg_hold_saves(void) { __atomic_store_n(&saves_held, 1, __ATOMIC_RELEASE); }
int cfg_saves_held(void) { return __atomic_load_n(&saves_held, __ATOMIC_ACQUIRE); }

int cfg_save(void) {
    if (cfg_saves_held()) {
        static int logged;
        if (!__atomic_exchange_n(&logged, 1, __ATOMIC_RELAXED))
            rt_log("cfg: test hooks on without XCX_INI: settings changes hold for this run, xcx.ini is not written");
        return 1;
    }
    if (find_ini()) return cfg_save_to(ini_path);
    __atomic_store_n(&save_ok, 0, __ATOMIC_RELEASE);
    return 0;
}

static void load_ini(void) {
    if (!find_ini()) return;
    if (!cfg_load(ini_path)) {
        rt_log("cfg: no settings file at %s", ini_path);
        return;
    }
    rt_log("cfg: read %s: %d keys", ini_path, n_entries);
    for (int i = 0; i < n_entries; i++) {
        char var[128];
        snprintf(var, sizeof var, PREFIX "%s", entries[i].key);
        if (getenv(var)) rt_log("cfg: %s is set in the environment and overrides xcx.ini", var);
    }
}

void cfg_init(void) {
    for (int i = 0; i < n_cmdline; i++) rt_log("cfg: %s from the command line (environment priority)", cmdline_names[i]);
    load_ini();
    low_memory = !strcmp(cfg_value("XCX_LOW_MEMORY"), "1");
    if (low_memory) rt_log("cfg: low memory: %llu MiB heap blocks, %llu MiB upload blocks, %llu MiB released textures",
                           LOW_HEAP_BLOCK >> 20, LOW_UPLOAD_BLOCK >> 20, LOW_RELEASED_BYTES >> 20);
    if (profile_of())
        rt_log("cfg: device profile Steam Deck: defaults for the keys xcx.ini does not set (XCX_DEVICE_PROFILE=desktop "
               "turns it off)");
}
