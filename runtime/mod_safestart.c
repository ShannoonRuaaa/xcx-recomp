// The safe start: see mod_safestart.h.
#include "mod_safestart.h"

#include "builtin_mods.h"
#include "folder_json.h"
#include "host.h"
#include "mod_boot.h"
#include "mod_data_pages.h"
#include "mod_journal.h"
#include "mod_id_rule.h"
#include "mod_library.h"
#include "mod_mark.h"
#include "mod_settings.h"
#include "mod_start_keep.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "test_hooks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// ui/menu.h's (it pulls in Vulkan): the overlay's open state and the swapchain's present mode, any thread
int menu_is_open(void);
void menu_toggle(void);
const char *gfx_window_present_mode(void);

// ---- the lists
enum { L_LUA, L_ROMFS, L_NATIVE, L_KINDS };
static const char *const list_file[L_KINDS] = {"enabled.txt", "romfs-enabled.txt", "providers-enabled.txt"};
static const char *const list_word[L_KINDS] = {"lua", "romfs", "native"};

#define SS_ENTRIES 1024   // more than the lists' readers use: 256 Lua ids, 256 romfs ids (ROMFS_MODS_MAX), 16 native lines
#define SS_ENTRY 132     // "owner:provider", two ids of 64
typedef struct {
    int n;
    unsigned char kind[SS_ENTRIES];
    char e[SS_ENTRIES][SS_ENTRY];
    uint64_t mark[SS_ENTRIES];   // of the files of the entry's mod (mod_mark), 0 unknown; the same in every entry of a mod
} SsSet;

typedef struct {
    int have, starting, have_good;
    int without, loading;   // that start ran without mods; and it had begun to load a save
    int switched;           // mods were switched while that run went on: now is the setup from then, not the one it began with
    int tries;              // starts that ended in mod_safestart_run itself, one after the other
    int crashes;            // starts with mods that crashed since the last one that went well, the setup not changed between
    uint64_t now_setup, good_setup;   // the stamps of the kept files that go with now and good (mod_start_keep.h), 0 none
    int wish;   // for the next start: MOD_WISH_* (mod_boot.h), 0 none
    int64_t start;
    int64_t report_time, report_size;   // crash.txt at that start (plat_file_stat; 0 0: none): a report since changes it
    SsSet now, good;   // now: of the last start with mods
} SsState;

static int set_has(const SsSet *s, int kind, const char *e) {
    for (int i = 0; i < s->n; i++)
        if (s->kind[i] == kind && !strcmp(s->e[i], e)) return 1;
    return 0;
}
static void set_add(SsSet *s, int kind, const char *e) {
    if (s->n >= SS_ENTRIES || !*e || strlen(e) >= SS_ENTRY || set_has(s, kind, e)) return;
    s->kind[s->n] = (unsigned char)kind;
    s->mark[s->n] = 0;
    snprintf(s->e[s->n++], SS_ENTRY, "%s", e);
}
// The same entries, in any order: only the set decides what ran (romfs order decides which mod wins a file, not
// whether one runs).
static int set_same(const SsSet *a, const SsSet *b) {
    if (a->n != b->n) return 0;
    for (int i = 0; i < a->n; i++)
        if (!set_has(b, a->kind[i], a->e[i])) return 0;
    return 1;
}

// The next line of text (cut in place), trailing CR and spaces gone; NULL at the end.
static char *next_line(char **p) {
    if (!*p || !**p) return NULL;
    char *line = *p, *e = strchr(line, '\n');
    if (e) *e = 0, *p = e + 1;
    else *p = line + strlen(line);
    size_t n = strlen(line);
    while (n && (line[n - 1] == '\r' || line[n - 1] == ' ')) line[--n] = 0;
    return line;
}

// The entry's mod: a native library's line is "owner:provider".
static void entry_mod(const char *e, char *id) {   // SS_ENTRY bytes
    snprintf(id, SS_ENTRY, "%s", e);
    id[strcspn(id, ":")] = 0;
}
// The first entry of mod id at or after from, -1 none.
static int set_mod(const SsSet *s, const char *id, int from) {
    const size_t n = strlen(id);
    for (int i = from; i < s->n; i++)
        if (!strncmp(s->e[i], id, n) && (!s->e[i][n] || s->e[i][n] == ':')) return i;
    return -1;
}

// Files that are there but can't be read (another program holds them) don't count as empty ones: a start that finds one of its own setup
// goes on as it is. The first one's name, for the log.
static __thread char g_unread[64];   // the start, the menu and the watch each look
static char *read_known(const char *path, int *bad) {   // NULL: missing or empty, or *bad is set
    uint64_t size = 0;
    int is;
    char *t = romfs_mods_list_text(path, &size, &is);
    if (!is) return t;
    const char *s = strrchr(path, '/'), *b = strrchr(path, '\\');
    if (b && (!s || b > s)) s = b;
    if (!g_unread[0]) snprintf(g_unread, sizeof g_unread, "%s", s ? s + 1 : path);
    *bad = 1;
    return NULL;
}
static char *read_text(const char *path) {
    uint64_t size = 0;
    char *t = (char *)plat_file_read(path, &size);   // NULL for an empty or missing file
    return t;
}

static void list_path(const char *mods, int kind, char *out, size_t cap) { snprintf(out, cap, "%s/%s", mods, list_file[kind]); }

static int read_lists(const char *mods, SsSet *s) {   // 0: one of them can't be read
    int bad = 0;
    memset(s, 0, sizeof *s);
    for (int k = 0; k < L_KINDS; k++) {
        char path[4200];
        list_path(mods, k, path, sizeof path);
        char *text = read_known(path, &bad), *p = text, *line;
        while ((line = next_line(&p)))
            if (line[0] && line[0] != '#') set_add(s, k, line);
        free(text);
    }
    return !bad;
}

// ---- a mod's mark (mod_mark.h): changes with an update and with an author's edit under the same version. The mods that come with
// the game have none: they change with the game itself, which writes some of them after this check (builtin_mods_install).
static uint64_t mark_of(const char *mods, const char *id) {
    return id[0] == '.' || strpbrk(id, "/\\") || builtin_mods_ships(id) ? 0 : mod_mark(mods, id);
}
static void set_mark(SsSet *s, const char *id, uint64_t mark) {
    for (int i = -1; (i = set_mod(s, id, i + 1)) >= 0;) s->mark[i] = mark;
}
static void read_marks(const char *mods, SsSet *s) {
    char id[SS_ENTRY];
    for (int i = 0; i < s->n; i++) {
        entry_mod(s->e[i], id);
        const int first = set_mod(s, id, 0);
        s->mark[i] = first < i ? s->mark[first] : mark_of(mods, id);
    }
}

// ---- mod-start.txt
static int kind_of(const char *word) {
    for (int k = 0; k < L_KINDS; k++)
        if (!strcmp(word, list_word[k])) return k;
    return -1;
}
static const char *wish_line(int wish) {
    return wish == MOD_WISH_WITHOUT ? "next without-mods" : wish == MOD_WISH_WITH ? "next with-mods" : "next good-setup";
}
static int wish_of(const char *line) {
    static const int wish[] = {MOD_WISH_WITHOUT, MOD_WISH_WITH, MOD_WISH_GOOD};
    for (int i = 0; i < 3; i++)
        if (!strcmp(line, wish_line(wish[i]))) return wish[i];
    return 0;
}
static int state_read(const char *path, SsState *st) {   // 0: it can't be read
    int bad = 0;
    memset(st, 0, sizeof *st);
    char *text = read_known(path, &bad), *p = text, *line;
    if (!text) return !bad;
    while ((line = next_line(&p))) {
        if (!strncmp(line, "start ", 6)) st->start = strtoll(line + 6, NULL, 10), st->have = 1;
        else if (!strcmp(line, "state starting")) st->starting = 1;
        else if (!strncmp(line, "report ", 7)) {
            char *e;
            st->report_time = strtoll(line + 7, &e, 10);
            st->report_size = strtoll(e, NULL, 10);
        }
        else if (!strcmp(line, "without-mods")) st->without = 1;
        else if (!strcmp(line, "loading")) st->loading = 1;
        else if (!strcmp(line, "switched")) st->switched = 1;
        else if (!strncmp(line, "crashes ", 8)) st->crashes = atoi(line + 8);
        else if (!strncmp(line, "tries ", 6)) st->tries = atoi(line + 6);
        else if (!strncmp(line, "now-setup ", 10)) st->now_setup = strtoull(line + 10, NULL, 10);
        else if (!strncmp(line, "good-setup ", 11)) st->good_setup = strtoull(line + 11, NULL, 10);
        else if (wish_of(line)) st->wish = wish_of(line);
        else if (!strcmp(line, "good-set")) st->have_good = 1;
        else if (!strncmp(line, "mark ", 5)) {   // "mark now|good <mod> <hex>", after that set's entries
            char *set = line + 5, *id = strchr(set, ' '), *hex = id ? strchr(id + 1, ' ') : NULL;
            if (!hex) continue;
            *id++ = 0, *hex++ = 0;
            set_mark(!strcmp(set, "good") ? &st->good : &st->now, id, strtoull(hex, NULL, 16));
        }
        else if (!strncmp(line, "now ", 4) || !strncmp(line, "good ", 5)) {
            const int good = line[0] == 'g';
            char *w = line + (good ? 5 : 4), *sp = strchr(w, ' ');
            if (!sp) continue;
            *sp = 0;
            const int k = kind_of(w);
            if (k >= 0) set_add(good ? &st->good : &st->now, k, sp + 1);
        }
    }
    free(text);
    return 1;
}
// A build older than the marks passes their lines by.
static size_t marks_write(char *t, size_t cap, const char *set, const SsSet *s) {
    size_t len = 0;
    char id[SS_ENTRY];
    for (int i = 0; i < s->n; i++) {
        entry_mod(s->e[i], id);
        if (s->mark[i] && set_mod(s, id, 0) == i)
            len += (size_t)snprintf(t + len, cap - len, "mark %s %s %016llx\n", set, id, (unsigned long long)s->mark[i]);
    }
    return len;
}
static int state_write(const char *path, const SsState *st) {
    size_t cap = 512 + (size_t)(st->now.n + st->good.n) * (2 * SS_ENTRY + 48), len = 0;
    char *t = (char *)malloc(cap);
    if (!t) return 0;
    len += (size_t)snprintf(t + len, cap - len,
                            "# The mods each start began with, for the safe start (runtime/mod_safestart.c). Written by "
                            "the game at every start.\nstart %lld\nstate %s\nreport %lld %lld\n",
                            (long long)st->start, st->starting ? "starting" : "started", (long long)st->report_time,
                            (long long)st->report_size);
    if (st->without) len += (size_t)snprintf(t + len, cap - len, "without-mods\n");
    if (st->loading) len += (size_t)snprintf(t + len, cap - len, "loading\n");
    if (st->switched) len += (size_t)snprintf(t + len, cap - len, "switched\n");
    if (st->crashes) len += (size_t)snprintf(t + len, cap - len, "crashes %d\n", st->crashes);
    if (st->tries) len += (size_t)snprintf(t + len, cap - len, "tries %d\n", st->tries);
    if (st->now_setup) len += (size_t)snprintf(t + len, cap - len, "now-setup %llu\n", (unsigned long long)st->now_setup);
    if (st->good_setup) len += (size_t)snprintf(t + len, cap - len, "good-setup %llu\n", (unsigned long long)st->good_setup);
    if (st->wish) len += (size_t)snprintf(t + len, cap - len, "%s\n", wish_line(st->wish));
    for (int i = 0; i < st->now.n; i++)
        len += (size_t)snprintf(t + len, cap - len, "now %s %s\n", list_word[st->now.kind[i]], st->now.e[i]);
    len += marks_write(t + len, cap - len, "now", &st->now);
    if (st->have_good) {
        len += (size_t)snprintf(t + len, cap - len, "good-set\n");
        for (int i = 0; i < st->good.n; i++)
            len += (size_t)snprintf(t + len, cap - len, "good %s %s\n", list_word[st->good.kind[i]], st->good.e[i]);
        len += marks_write(t + len, cap - len, "good", &st->good);
    }
    const int ok = plat_file_write_atomic(path, t, len);
    free(t);
    return ok;
}

// ---- the wish for one start. By its line alone, so a file this build can't read whole (a newer build's) keeps the rest.
// Every reader and writer of the file is in this process and few: the watch's good mark and a wish from the menu.
static PlatMutex g_state_lock = PLAT_MUTEX_INIT;
static int wish_put(const char *path, int wish, int *had) {
    int bad = 0;
    char *text = read_known(path, &bad), *p = text, *line;
    const size_t cap = (text ? strlen(text) : 0) + 64;
    char *out = (char *)malloc(cap);
    size_t len = 0;
    *had = 0;
    if (!out || bad) return free(out), free(text), 0;   // written anew it would lose the rest
    while ((line = next_line(&p))) {
        const int w = wish_of(line);
        if (w) *had = w;
        else len += (size_t)snprintf(out + len, cap - len, "%s\n", line);
    }
    if (wish) len += (size_t)snprintf(out + len, cap - len, "%s\n", wish_line(wish));
    const int ok = *had == wish || plat_file_write_atomic(path, out, len);
    free(out), free(text);
    return ok;
}
int mod_safestart_wish_set(const char *path, int wish) {
    int had;
    plat_mutex_lock(&g_state_lock);
    const int ok = wish_put(path, wish, &had);
    plat_mutex_unlock(&g_state_lock);
    return ok;
}
int mod_safestart_wish_take(const char *path) {
    int had;
    plat_mutex_lock(&g_state_lock);
    const int ok = wish_put(path, 0, &had);
    plat_mutex_unlock(&g_state_lock);
    if (had && !ok) rt_log("safe start: %s can't be written, so what it asks of this start doesn't count", path);
    return ok ? had : 0;
}

// ---- the crash report
static void report_now(const char *crash, int64_t *time, int64_t *size) {
    *time = *size = 0;
    if (crash && !plat_file_stat(crash, size, time)) *time = *size = 0;
}
// A report written since the start that saw crash.txt as (time, size): the file is another one now (a new report
// moves the old one to crash.1.txt; the times are the platform's own, so only compared for equality), and its kind
// is not "freeze" (a frozen run that recovered was not ended by it). hung: that run hung until it was ended, and the report
// main.c run_marker_check wrote of that end is no crash either. kind gets the report's kind.
static int crashed_since(const char *crash, int64_t time, int64_t size, int hung, char *kind, size_t cap) {
    int64_t t, n;
    kind[0] = 0;
    report_now(crash, &t, &n);
    if ((!t && !n) || (t == time && n == size)) return 0;
    char *text = read_text(crash);
    const char *k = text ? strstr(text, "\nKind: ") : NULL;
    if (k) {
        k += 7;
        size_t len = strcspn(k, "\r\n");
        snprintf(kind, cap, "%.*s", (int)(len < cap ? len : cap - 1), k);
    }
    free(text);
    return k && strcmp(kind, "freeze") != 0 && !(hung && !strcmp(kind, "ended without a report"));
}

// For when crashes can't be counted: any crash report that the record on the disk doesn't know, whatever run it came from. One that is
// empty counts too: a full disk leaves no more of it.
static int crashed_unknown(const SafeStartPaths *p, const SsState *st, int hung) {
    int64_t t, n;
    char kind[64];
    report_now(p->crash_path, &t, &n);
    if (t && !n && !hung && (t != st->report_time || n != st->report_size)) return 1;
    return crashed_since(p->crash_path, st->report_time, st->report_size, hung, kind, sizeof kind);
}

// ---- the offer
static volatile int32_t g_pending;
static SafeStartOffer g_offer;
static char g_mods[4200], g_settings[4200], g_kept[4200];   // the mods folder, mod-settings, the folder of the kept setups

void mod_safestart_reset(void) {
    __atomic_store_n(&g_pending, 0, __ATOMIC_SEQ_CST);
    memset(&g_offer, 0, sizeof g_offer);
}

// The mod's own name: mod.json's or mod.ini's "name", else its id.
static void mod_name(const char *mods, const char *id, char *out, size_t cap) {
    char path[4400];
    snprintf(out, cap, "%s", id);
    snprintf(path, sizeof path, "%s/%s/mod.json", mods, id);
    char *t = read_text(path);
    char key[16], name[96] = "";
    FolderJson j = folder_json(t ? t : "", t ? strlen(t) : 0);   // the one at the top: "card" holds others, in other languages
    for (folder_json_open(&j, '{'); folder_json_member(&j, key, sizeof key);)
        if (!strcmp(key, "name")) folder_json_string(&j, name, sizeof name);
        else folder_json_skip(&j);
    free(t);
    if (name[0]) {
        snprintf(out, cap, "%s", name);
        return;
    }
    snprintf(path, sizeof path, "%s/%s/mod.ini", mods, id);
    char *p = t = read_text(path), *line;
    while ((line = next_line(&p)))
        if (!strncmp(line, "name=", 5) && line[5]) {
            snprintf(out, cap, "%s", line + 5);
            break;
        }
    free(t);
}

// ---- a setup: the lists, the switched-on cheats and the settings files, as text
#define F_CHEATS "cheats-enabled.txt"
#define F_SETTINGS "settings/"   // + "<mod>.ini": mod-settings/<mod>.ini
#define SESSION_MARK "\tsession"   // cheats.c: a cheat on for one start, whose line the game takes out itself
static const char *const setup_file[] = {"enabled.txt", "romfs-enabled.txt", "providers-enabled.txt", F_CHEATS};
enum { SETUP_FILES = sizeof setup_file / sizeof setup_file[0] };

static int id_ok(const char *id) { return id[0] && id[0] != '.' && !strpbrk(id, "/\\:"); }

// Where the file a setup calls name is; 0 for a name no setup has.
static int setup_path(const char *name, char *out, size_t cap) {
    for (int i = 0; i < SETUP_FILES; i++)
        if (!strcmp(name, setup_file[i])) return snprintf(out, cap, "%s/%s", g_mods, name) < (int)cap;
    const char *id = name + sizeof F_SETTINGS - 1;
    return !strncmp(name, F_SETTINGS, sizeof F_SETTINGS - 1) && id_ok(id) && g_settings[0] &&
           snprintf(out, cap, "%s/%s", g_settings, id) < (int)cap;
}
// The file's text, NULL when there is none; "" for an empty one. *bad is set, and nothing else is known, when it can't be read.
static char *setup_text(const char *name, int *bad) {
    char path[4400];
    int is = 0;
    if (!setup_path(name, path, sizeof path)) return NULL;
    char *t = read_known(path, &is);
    if (is) return *bad = 1, NULL;
    return t ? t : plat_file_exists(path) ? strdup("") : NULL;
}
static int setup_put(const char *name, const char *text) {   // text NULL: no such file
    char path[4400];
    if (!setup_path(name, path, sizeof path)) return 0;
    if (text) return plat_file_write_atomic(path, text, strlen(text));
    plat_file_delete(path);
    return !plat_file_exists(path);
}
static int keep_text(Keep *k, const char *prefix, const char *name, const char *text) {
    char full[120];
    return snprintf(full, sizeof full, "%s%s", prefix, name) < (int)sizeof k->f->name && keep_add(k, full, text, text ? strlen(text) : 0);
}
static void kept_path(const char *what, char *out, size_t cap) { snprintf(out, cap, "%s/%s.txt", g_kept, what); }

// The setup as it is on the disk now: the lists, and the settings of the mods in them.
static int setup_now(const SsSet *on, Keep *k, int *bad) {
    memset(k, 0, sizeof *k);
    int ok = 1;
    for (int i = 0; i < SETUP_FILES && ok; i++) {
        char *t = setup_text(setup_file[i], bad);
        ok = !*bad && keep_text(k, "", setup_file[i], t);
        free(t);
    }
    for (int i = 0; i < on->n && ok && g_settings[0]; i++) {
        char id[SS_ENTRY], name[SS_ENTRY + 24];
        entry_mod(on->e[i], id);
        if (set_mod(on, id, 0) != i || !id_ok(id)) continue;
        snprintf(name, sizeof name, F_SETTINGS "%s.ini", id);
        char *t = setup_text(name, bad);
        ok = !*bad && keep_text(k, "", name, t);
        free(t);
    }
    if (!ok) keep_free(k);
    return ok;
}

static int session_line(const char *line) {
    const size_t len = strlen(line), mark = sizeof SESSION_MARK - 1;
    return len > mark && !strcmp(line + len - mark, SESSION_MARK) && memchr(line, '\t', len - mark) != NULL;
}

// The same list: the same lines. In any order, but for the data mods', where the first mod that has a file wins. Comments,
// empty lines and cheats on for one start say nothing.
static int list_lines(char *text, char **line, int cap) {
    int n = 0;
    for (char *p = text, *l; (l = next_line(&p)) && n < cap;) {
        if (l[0] && l[0] != '#' && !session_line(l)) line[n++] = l;
    }
    return n;
}
static int same_list(const char *a, const char *b, int ordered) {
    char *ta = strdup(a ? a : ""), *tb = strdup(b ? b : "");
    char **la = (char **)calloc(2 * SS_ENTRIES, sizeof *la), **lb = la ? la + SS_ENTRIES : NULL;
    int same = 0;
    if (ta && tb && la) {
        const int na = list_lines(ta, la, SS_ENTRIES), nb = list_lines(tb, lb, SS_ENTRIES);
        same = na == nb;
        for (int i = 0; i < na && same; i++) {
            int at = i;
            if (!ordered)
                for (at = 0; at < nb && strcmp(la[i], lb[at]);) at++;
            same = at < nb && !strcmp(la[i], lb[at]);
        }
    }
    free(ta), free(tb), free(la);
    return same;
}
static int same_file(const char *name, const char *a, const char *b) {
    if (!strncmp(name, F_SETTINGS, sizeof F_SETTINGS - 1)) return a && b ? !strcmp(a, b) : a == b;
    return same_list(a, b, !strcmp(name, "romfs-enabled.txt"));
}

// The setup differs from the one on record, which the last run with mods began with or was switched to: the player (or an update) has
// changed something since. lists 0: the lists say nothing, only the rest.
static int changed_since(const SsState *st, const SsSet *cur, const Keep *was, const Keep *now, int lists) {
    if (lists && !set_same(&st->now, cur)) return 1;
    for (int i = 0; i < cur->n; i++) {
        char id[SS_ENTRY];
        entry_mod(cur->e[i], id);
        const int w = set_mod(&st->now, id, 0);   // every entry of a mod has its mark
        if (w >= 0 && st->now.mark[w] && cur->mark[i] && st->now.mark[w] != cur->mark[i]) return 1;
    }
    for (int i = 0; i < now->n; i++) {
        const KeepFile *f = keep_get(was, now->f[i].name);
        if (!lists && i < L_KINDS) continue;   // setup_file's first are the lists
        if (f && !same_file(f->name, f->text, now->f[i].text)) return 1;
    }
    return 0;
}

// A run that ended while several mods were being switched, one after the other: the lists are a mod ahead of the record. What they held
// before the crash report was written was changed by that run, so it is part of what crashed, and no change of the player's since.
static int lists_crashed(const char *mods, const char *crash) {
    int64_t report, size, time;
    report_now(crash, &report, &size);
    for (int k = 0; k < L_KINDS; k++) {
        char path[4200];
        list_path(mods, k, path, sizeof path);
        if (plat_file_stat(path, &size, &time) && time >= report) return 0;
    }
    return 1;
}

// ---- back to the last setup that worked
// Text without the lines of the mods in drop (by their ids: every entry of a mod goes) and without cheats for one start.
static char *without_mods_of(const char *text, const SsSet *drop) {
    char *copy = strdup(text ? text : ""), *out = (char *)malloc(strlen(text ? text : "") + 2), *p = copy, *line;
    size_t len = 0;
    if (copy && out) {
        while ((line = next_line(&p))) {
            char id[SS_ENTRY];
            entry_mod(line, id);
            if (session_line(line) || (line[0] && line[0] != '#' && set_mod(drop, id, 0) >= 0)) continue;
            const size_t n = strlen(line);
            memcpy(out + len, line, n);
            out[len + n] = '\n';
            len += n + 1;
        }
        out[len] = 0;
    } else {
        free(out), out = NULL;
    }
    free(copy);
    return out;
}

// What has to change for the setup to be the good one again, as undo.txt's files: "was/<file>" and "put/<file>" for each,
// "versions", the mods whose files are others than at the good start while the version from then is kept (mod_journal.h): they go back
// to it; a line each: the id, that version's mark, the mark of the one that goes. And "updated", those that go off, as the old files are
// gone. versions 0: all of them go off. 1 when anything has to change.
static uint64_t kept_mark(const char *id) {
    char dir[4300];
    if (!mod_id_valid(id, strlen(id))) return 0;
    snprintf(dir, sizeof dir, "%s/.versions", g_mods);
    return mark_of(dir, id);
}
static int plan_back(const SsState *st, const SsSet *cur, const Keep *now, const Keep *good, int versions, Keep *undo) {
    memset(undo, 0, sizeof *undo);
    // mods that can't come back: gone, or with other files than at the good start
    SsSet *drop = (SsSet *)calloc(1, sizeof *drop);
    char *updated = (char *)calloc(1, SS_ENTRIES * SS_ENTRY), id[SS_ENTRY];
    char *back = (char *)calloc(1, SS_ENTRIES * (SS_ENTRY + 40));
    int ok = drop && updated && back, changes = 0;
    for (int i = 0; ok && i < st->good.n; i++) {
        entry_mod(st->good.e[i], id);
        if (set_mod(&st->good, id, 0) != i || builtin_mods_ships(id)) continue;
        char path[4400];
        snprintf(path, sizeof path, "%s/%s", g_mods, id);
        const int on = set_mod(cur, id, 0);
        const uint64_t mark = on >= 0 ? cur->mark[on] : id_ok(id) ? mark_of(g_mods, id) : 0;
        const int other = st->good.mark[i] && mark && mark != st->good.mark[i];
        if (!other && (on >= 0 || (id_ok(id) && plat_fs_kind(path) != PLAT_FS_MISSING))) continue;
        if (other && versions && kept_mark(id) == st->good.mark[i]) {
            snprintf(back + strlen(back), SS_ENTRY + 40, "%s %llx %llx\n", id, (unsigned long long)st->good.mark[i], (unsigned long long)mark);
            changes++;
            continue;
        }
        set_add(drop, L_LUA, id);
        if (other && on >= 0) strcat(strcat(updated, id), "\n");
    }
    // without the good start's files (damaged, or from a build before them) only what was turned on or updated since goes off
    if (ok && !good->n)
        for (int i = 0; i < cur->n; i++)
            if (!set_has(&st->good, cur->kind[i], cur->e[i])) {
                entry_mod(cur->e[i], id);
                set_add(drop, L_LUA, id);
            }
    for (int i = 0; ok && i < SETUP_FILES; i++) {
        const KeepFile *n = keep_get(now, setup_file[i]), *g = good->n ? keep_get(good, setup_file[i]) : n;
        if (!n || !g) continue;
        char *put = without_mods_of(g->text, drop);
        if (!put) ok = 0;
        else if (!same_file(n->name, n->text, put)) ok = keep_text(undo, "was/", n->name, n->text) && keep_text(undo, "put/", n->name, put), changes++;
        free(put);
    }
    for (int i = 0; ok && i < good->n; i++) {   // the settings of the mods that run again as they did
        const KeepFile *g = &good->f[i];
        if (strncmp(g->name, F_SETTINGS, sizeof F_SETTINGS - 1)) continue;
        snprintf(id, sizeof id, "%s", g->name + sizeof F_SETTINGS - 1);
        const size_t len = strlen(id);
        if (len < 5 || strcmp(id + len - 4, ".ini")) continue;
        id[len - 4] = 0;
        if (set_mod(drop, id, 0) >= 0 || set_mod(&st->good, id, 0) < 0) continue;
        int bad = 0;
        char *n = setup_text(g->name, &bad);
        if (!bad && !same_file(g->name, n, g->text)) ok = keep_text(undo, "was/", g->name, n) && keep_text(undo, "put/", g->name, g->text), changes++;
        free(n);
    }
    if (ok && updated[0]) ok = keep_text(undo, "", "updated", updated);
    if (ok && back[0]) ok = keep_text(undo, "", "versions", back);
    free(drop), free(updated), free(back);
    if (!ok || !changes) keep_free(undo);
    return undo->n > 0;
}

// ---- the versions of undo.txt
typedef struct {
    char id[SS_ENTRY];
    unsigned long long good, other;   // the marks
} BackMod;
// The heap's; *n of them. want: only those whose mods/<id> has the mark of the good version (1), or the other's (0), with the other
// of the two kept.
static BackMod *back_mods(const Keep *undo, int want, int *n) {
    const KeepFile *f = keep_get(undo, "versions");
    BackMod *m = f && f->text ? (BackMod *)calloc(SS_ENTRIES, sizeof *m) : NULL;
    *n = 0;
    char *copy = m ? strdup(f->text) : NULL, *p = copy, *line;
    while (copy && *n < SS_ENTRIES && (line = next_line(&p))) {
        BackMod *b = &m[*n];
        if (sscanf(line, "%131s %llx %llx", b->id, &b->good, &b->other) != 3 || !mod_id_valid(b->id, strlen(b->id))) continue;
        const uint64_t here = mark_of(g_mods, b->id), kept = kept_mark(b->id);
        *n += want ? here == b->good && kept == b->other : here == b->other && kept == b->good;
    }
    free(copy);
    return m;
}
// Lets them change to the kept version, all or none; own: the copy there may have been changed by the player, who keeps it then.
static int back_put(const BackMod *m, int n, int own) {
    ModJournalItem *it = (ModJournalItem *)calloc((size_t)n + 1, sizeof *it);
    for (int i = 0; it && i < n; i++) it[i].id = m[i].id, it[i].own = own && modlib_changed_copy(m[i].id);
    const int ok = it && n && mod_journal_put(g_mods, it, n);
    free(it);
    return ok;
}

static void name_add(SafeStartNames *w, const char *id) {
    if (w->count < SAFESTART_SHOWN) {
        snprintf(w->id[w->count], sizeof w->id[0], "%s", id);
        mod_name(g_mods, id, w->name[w->count], sizeof w->name[0]);
    }
    w->count++;
}
// The offer from what undo.txt holds, so it is the same at a later start.
static void offer_from(const Keep *undo) {
    memset(&g_offer, 0, sizeof g_offer);
    g_offer.kind = keep_get(undo, "asked") ? SAFESTART_ASKED : SAFESTART_BACK;
    SsSet *was = (SsSet *)calloc(1, sizeof *was), *put = (SsSet *)calloc(1, sizeof *put), *upd = (SsSet *)calloc(1, sizeof *upd);
    if (!was || !put || !upd) {
        free(was), free(put), free(upd);
        return;
    }
    char id[SS_ENTRY], full[128];
    const KeepFile *u = keep_get(undo, "updated");
    char *copy = strdup(u && u->text ? u->text : ""), *p = copy, *line;
    while (copy && (line = next_line(&p))) set_add(upd, L_LUA, line);
    free(copy);
    for (int k = 0; k < L_KINDS; k++)
        for (int side = 0; side < 2; side++) {
            snprintf(full, sizeof full, "%s%s", side ? "put/" : "was/", list_file[k]);
            const KeepFile *f = keep_get(undo, full);
            copy = strdup(f && f->text ? f->text : ""), p = copy;
            while (copy && (line = next_line(&p)))
                if (line[0] && line[0] != '#') set_add(side ? put : was, k, line);
            free(copy);
        }
    // a mod may be in a list that did not change (a script mod's data part stays on): on is on in any
    for (int i = 0; i < was->n; i++) {
        entry_mod(was->e[i], id);
        if (set_mod(was, id, 0) != i || set_mod(put, id, 0) >= 0) continue;
        name_add(set_mod(upd, id, 0) >= 0 ? &g_offer.updated : &g_offer.off, id);
    }
    for (int i = 0; i < put->n; i++) {
        entry_mod(put->e[i], id);
        if (set_mod(put, id, 0) == i && set_mod(was, id, 0) < 0) name_add(&g_offer.on, id);
    }
    u = keep_get(undo, "versions");
    copy = strdup(u && u->text ? u->text : ""), p = copy;
    while (copy && (line = next_line(&p)))
        if (sscanf(line, "%131s", id) == 1) name_add(&g_offer.back, id);
    free(copy);
    const char set_name[] = "put/" F_SETTINGS;
    for (int i = 0; i < undo->n; i++) {
        if (strncmp(undo->f[i].name, set_name, sizeof set_name - 1)) continue;
        snprintf(id, sizeof id, "%s", undo->f[i].name + sizeof set_name - 1);
        const size_t len = strlen(id);   // plan_back's names end in ".ini"; a damaged undo.txt may name anything
        if (len < 5 || strcmp(id + len - 4, ".ini")) continue;
        id[len - 4] = 0;
        name_add(&g_offer.settings, id);
    }
    g_offer.cheats = keep_get(undo, "put/" F_CHEATS) != NULL;
    // the order: of the data mods that are on both before and after
    int last = -1;
    for (int i = 0; i < was->n; i++) {
        if (was->kind[i] != L_ROMFS) continue;
        for (int j = 0; j < put->n; j++)
            if (put->kind[j] == L_ROMFS && !strcmp(put->e[j], was->e[i])) {
                if (j < last) g_offer.order = 1;
                last = j;
            }
    }
    // a part of a mod that stays on (a script mod's native library)
    if (!g_offer.off.count && !g_offer.back.count && !g_offer.updated.count && !g_offer.on.count && !g_offer.settings.count && !g_offer.cheats && !g_offer.order)
        for (int i = 0; i < was->n; i++) {
            entry_mod(was->e[i], id);
            if (set_has(put, was->kind[i], was->e[i])) continue;
            name_add(&g_offer.off, id);
        }
    free(was), free(put), free(upd);
}
static void offer_log(const char *what, const SafeStartNames *w) {
    char line[1000] = "";
    size_t len = 0;
    for (int i = 0; i < w->count && i < SAFESTART_SHOWN; i++)
        len += (size_t)snprintf(line + len, sizeof line - len, "%s%s", i ? ", " : "", w->name[i]);
    if (w->count) rt_log("safe start:   %s: %s%s", what, line, w->count > SAFESTART_SHOWN ? " and more" : "");
}

// ---- undo.txt while the setup is being put back, and over a second time
// "unfinished" is in it from before the first change until mod-start.txt has this start; its text is the state it was begun from. When a
// start finds it with that state still in mod-start.txt, the one before ended in between: the setup is part the one, part the other.
static void state_word(const SsState *st, char *out, size_t cap) {
    snprintf(out, cap, "%lld %llu", (long long)st->start, (unsigned long long)st->now_setup);
}
static int unfinished(const Keep *undo, const SsState *st) {
    char word[64];
    state_word(st, word, sizeof word);
    const KeepFile *f = keep_get(undo, "unfinished");
    return f && f->text && !strcmp(f->text, word);
}
static int undo_changes(const Keep *undo) {   // whether it holds anything to put back
    for (int i = 0; i < undo->n; i++)
        if (!strncmp(undo->f[i].name, "put/", 4) || !strcmp(undo->f[i].name, "versions")) return 1;
    return 0;
}
// undo with the text more before its own of that name.
static int lines_add(Keep *undo, const char *name, const char *more) {
    const KeepFile *f = keep_get(undo, name);
    if (!f) return keep_text(undo, "", name, more);
    const char *own = f->text ? f->text : "";
    const size_t cap = strlen(more) + strlen(own) + 1;
    char *t = (char *)malloc(cap);
    if (t) snprintf(t, cap, "%s%s", more, own);
    const int ok = t && keep_set(undo, name, t, strlen(t));
    free(t);
    return ok;
}
// The changes of a time before that have no answer yet, taken into undo, those of now: "Put my changes back" leads to what the player had
// before the first of them. A file of both times has the text from the first. One of the first alone stays while it is as the safe start
// left it; changed by the player since, it is theirs. The same for a mod that went back to its kept version: of one in both, only the
// version that goes now can still be had.
static int undo_add_older(Keep *undo, const Keep *older) {
    int ok = 1, n = 0;
    for (int i = 0; i < older->n && ok; i++) {
        const KeepFile *put = &older->f[i];
        if (strncmp(put->name, "put/", 4)) continue;
        char name[128];
        snprintf(name, sizeof name, "was/%s", put->name + 4);
        const KeepFile *was = keep_get(older, name);
        if (!was) continue;
        if (keep_get(undo, name)) {
            ok = keep_set(undo, name, was->text, was->n);
            continue;
        }
        int bad = 0;
        char *here = setup_text(put->name + 4, &bad);
        if (bad || same_file(put->name + 4, here, put->text)) ok = keep_text(undo, "", name, was->text) && keep_text(undo, "", put->name, put->text);
        free(here);
    }
    BackMod *m = ok ? back_mods(older, 1, &n) : NULL;
    for (int i = 0; i < n && ok; i++) {
        char line[SS_ENTRY + 40];
        snprintf(line, sizeof line, "%s %llx %llx\n", m[i].id, m[i].good, m[i].other);
        ok = lines_add(undo, "versions", line);
    }
    free(m);
    const KeepFile *updated = keep_get(older, "updated");
    if (ok && updated && updated->text) ok = lines_add(undo, "updated", updated->text);
    return ok;
}
// The setup is whole: undo as it is kept for the answer, without the files that are now as they were before the first time.
static void undo_whole(Keep *undo) {
    keep_drop(undo, "unfinished");
    for (int i = undo->n - 1; i >= 0; i--) {
        if (strncmp(undo->f[i].name, "put/", 4)) continue;
        char put[128], was[128];
        snprintf(put, sizeof put, "%s", undo->f[i].name), snprintf(was, sizeof was, "was/%s", put + 4);
        const KeepFile *f = keep_get(undo, was);
        if (f && !same_file(put + 4, f->text, undo->f[i].text)) continue;
        keep_drop(undo, put), keep_drop(undo, was);
        i = undo->n;
    }
}
static void undo_finish(void) {
    char path[4400];
    Keep undo;
    kept_path("undo", path, sizeof path);
    if (!keep_read(path, &undo)) return;
    if (keep_get(&undo, "unfinished")) {
        undo_whole(&undo);
        if (!undo_changes(&undo)) plat_file_delete(path);
        else if (!keep_write(path, &undo)) rt_log("safe start: %s can't be written", path);
    }
    keep_free(&undo);
}

// Puts the good setup back. asked: by the player, not after a crash. Ends with undo.txt "unfinished": undo_finish comes once
// mod-start.txt is written. A start that ended anywhere in here is followed by one that does it again, with what is left to do.
// *changed: the files on the disk are others now. 1 when there is an offer.
static int put_back(const SsState *st, const SsSet *cur, const Keep *now, const Keep *good, int asked, int *changed) {
    Keep undo, older;
    char path[4400], word[64];
    kept_path("undo", path, sizeof path);
    plat_file_mkdir_p(g_kept);
    const int had = keep_read(path, &older), again = had && unfinished(&older, st);
    state_word(st, word, sizeof word);
    int tried = 0;
    *changed = 0;
    for (int versions = 1;; versions = 0) {
        const int todo = plan_back(st, cur, now, good, versions, &undo);
        if (!todo && !again) {
            if (tried && !(had && keep_write(path, &older))) plat_file_delete(path);
            keep_free(&older);
            rt_log("safe start: the setup is the one of the last start that went well; nothing to put back");
            return 0;
        }
        int ok = (!had || undo_add_older(&undo, &older)) && (!asked || keep_text(&undo, "", "asked", "")) &&
                 keep_text(&undo, "", "unfinished", word);
        ok = ok && keep_write(path, &undo);
        if (!ok) {   // no way back, so nothing is changed
            rt_log("safe start: %s can't be written, so the setup stays as it is", path);
            keep_free(&undo), keep_free(&older);
            return 0;
        }
        tried = 1;
        int n;
        BackMod *m = back_mods(&undo, 0, &n);
        const int put = n && back_put(m, n, 1), swapped = !n || (put && mod_journal_swap(g_mods, m[0].id, modlib_placed));
        if (put && !swapped) mod_journal_drop(g_mods, m[0].id);
        free(m);
        if (swapped) break;
        rt_log("safe start: the versions from before can't be put back now, so the updated mods go off");
        keep_free(&undo);
    }
    int bad = 0;
    for (int i = 0; i < SETUP_FILES; i++) {   // another version of a mod may have turned it on in another list (modlib_placed)
        char name[64];
        snprintf(name, sizeof name, "put/%s", setup_file[i]);
        const KeepFile *f = keep_get(now, setup_file[i]);
        if (keep_get(&undo, name) || !f) continue;
        int unread = 0;
        char *here = setup_text(setup_file[i], &unread);
        if (unread) bad = 1;
        else if (!same_file(setup_file[i], here, f->text)) bad |= !setup_put(setup_file[i], f->text);
        free(here);
    }
    for (int i = 0; i < undo.n; i++) {
        if (strncmp(undo.f[i].name, "put/", 4)) continue;
        const char *name = undo.f[i].name + 4;
        int unread = 0;
        char *here = setup_text(name, &unread);
        const int there = !unread && same_file(name, here, undo.f[i].text);
        free(here);
        if (there || (!unread && setup_put(name, undo.f[i].text))) continue;
        rt_log("safe start: %s could not be %s", name, unread ? "read" : "written");
        bad = 1;
    }
    *changed = 1;
    undo_whole(&undo);
    const int offer = undo_changes(&undo);
    offer_from(&undo);
    rt_log("safe start: back to the setup of the last start that went well%s%s%s", good->n ? "" : ", as far as it is known",
           bad ? " (a part could not be written)" : "", again ? "; the start before had ended while it did that" : "");
    offer_log("turned off", &g_offer.off);
    offer_log("back to the version before", &g_offer.back);
    offer_log("updated since, turned off", &g_offer.updated);
    offer_log("on again", &g_offer.on);
    offer_log("settings put back", &g_offer.settings);
    if (g_offer.order) rt_log("safe start:   load order put back");
    if (g_offer.cheats) rt_log("safe start:   cheats put back");
    keep_free(&undo), keep_free(&older);
    return offer;
}
// The way back a run before left open: the offer again, as long as a file is still as the safe start wrote it.
static int still_open(void) {
    char path[4400];
    Keep undo;
    int open = 0, bad = 0;
    kept_path("undo", path, sizeof path);
    if (!keep_read(path, &undo)) return 0;
    for (int i = 0; i < undo.n; i++) {
        if (strncmp(undo.f[i].name, "put/", 4)) continue;
        char *t = setup_text(undo.f[i].name + 4, &bad);
        open |= !bad && same_file(undo.f[i].name + 4, t, undo.f[i].text);
        free(t);
        if (bad) return keep_free(&undo), 0;   // asked at a start that can tell
    }
    int n = 0;
    if (!open) free(back_mods(&undo, 1, &n));
    open |= n > 0;
    if (open) offer_from(&undo), rt_log("safe start: the changes it took back have no answer yet: offered again");
    else plat_file_delete(path);
    keep_free(&undo);
    return open;
}

// They are the same for the whole run, and written only when they aren't: the menu asks for the good state while the watch may be moving
// the kept files.
static void use_path(char *to, size_t cap, const char *path) {
    if (strcmp(to, path)) snprintf(to, cap, "%s", path);
}
static void use_paths(const SafeStartPaths *p) {
    char kept[sizeof g_kept];
    use_path(g_mods, sizeof g_mods, p->mods_dir);
    use_path(g_settings, sizeof g_settings, p->settings_dir ? p->settings_dir : "");
    snprintf(kept, sizeof kept - 16, "%s", p->state_path);
    char *s = strrchr(kept, '/'), *b = strrchr(kept, '\\');
    if (b && (!s || b > s)) s = b;
    strcpy(s ? s + 1 : kept, "mod-start");
    use_path(g_kept, sizeof g_kept, kept);
}
// Whether the start before ended while it put the setup back; *asked: as the player had asked for it. The mods it let wait for their kept
// version get it here: in a start without mods mod_journal_start leaves them waiting, and their version would look gone.
static int cut_off(const SsState *st, int *asked) {
    char path[4400];
    Keep undo;
    kept_path("undo", path, sizeof path);
    const int is = keep_read(path, &undo) && unfinished(&undo, st);
    *asked = is && keep_get(&undo, "asked");
    const KeepFile *v = is ? keep_get(&undo, "versions") : NULL;
    ModJournalLine *l = v && v->text ? (ModJournalLine *)calloc(MOD_JOURNAL_MAX, sizeof *l) : NULL;
    for (int i = 0, n = l ? mod_journal_lines(g_mods, l, MOD_JOURNAL_MAX) : 0; i < n; i++) {
        if (!l[i].back) continue;
        char *copy = strdup(v->text), *p = copy, *line, id[SS_ENTRY];
        while (copy && (line = next_line(&p)))
            if (sscanf(line, "%131s", id) == 1 && !strcmp(id, l[i].id)) {
                if (!mod_journal_swap(g_mods, id, modlib_placed)) mod_journal_drop(g_mods, id);   // done with the group's first
                break;
            }
        free(copy);
    }
    free(l);
    keep_free(&undo);
    return is;
}
// The stamp of a kept setup: the time, or one more than the last, as the clock may stand still between two of them (Windows moves it
// in steps of up to 16 ms) and two setups with one stamp would pass for the same. At the start, or under g_state_lock.
static uint64_t new_stamp(void) {
    static uint64_t last;
    const uint64_t t = plat_unix_time_ns();
    return last = t > last ? t : last + 1;
}
static int read_kept(const char *what, uint64_t stamp, Keep *k) {
    char path[4400];
    kept_path(what, path, sizeof path);
    if (stamp && keep_read(path, k)) {
        if (k->stamp == stamp) return 1;
        keep_free(k);
    }
    memset(k, 0, sizeof *k);
    return 0;
}

// This start and files that can't be read. SETUP: what it began with isn't known, so it can't become the good one. ALL: it isn't written
// down at all: mod-start.txt or undo.txt is one of them, or a put-back still has to be finished, which the next start sees by them.
enum { UNREAD_NONE, UNREAD_SETUP, UNREAD_ALL };
static int g_unread_is;
static Keep g_began;   // the setup this run began with, as it was kept then
static int g_written;   // the record in mod-start.txt is this run's; else its write failed, and the one there says nothing about this run
static int g_without;   // this run has no mods, also when its record couldn't say so

// The run that hung is the start on record: a test run between them, which keeps no record, was another.
static int hung_is(const SafeStartPaths *p, const SsState *st) { return p->hung && p->hung == st->start; }
int mod_safestart_hung_state(const SafeStartPaths *p) {
    SsState *st = (SsState *)calloc(1, sizeof *st);
    char kind[64];
    const int is = st && state_read(p->state_path, st) && st->have && st->starting && !st->without && hung_is(p, st) &&
                   !crashed_since(p->crash_path, st->report_time, st->report_size, 1, kind, sizeof kind);
    free(st);
    return is;
}

int mod_safestart_any_on(const char *mods) {
    SsSet *s = (SsSet *)calloc(1, sizeof *s);
    int any = 0;
    if (s) read_lists(mods, s);
    for (int i = 0; s && i < s->n && !any; i++) {
        char id[SS_ENTRY], dir[4300];
        entry_mod(s->e[i], id);
        snprintf(dir, sizeof dir, "%s/%s", mods, id);
        any = plat_dir_exists(dir);   // a list can still name a mod that was deleted
    }
    free(s);
    return any;
}

enum { TRIES = 3 };   // so often a start may end while it puts the setup back; then it isn't tried again
int mod_safestart_run(const SafeStartPaths *p, int asked) {
    mod_safestart_reset();
    g_unread[0] = 0, g_unread_is = UNREAD_NONE;
    use_paths(p);
    SsState *st = (SsState *)calloc(1, sizeof *st);
    SsSet *cur = (SsSet *)calloc(1, sizeof *cur);
    if (!st || !cur) {
        free(st), free(cur);
        return 0;
    }
    int all = !state_read(p->state_path, st), bad = 0, cut_asked;
    char undo_path[4400];
    kept_path("undo", undo_path, sizeof undo_path);
    free(read_known(undo_path, &all));
    // counted before anything is moved: when that itself ends the game each time, there would never be a start again. One the
    // player asked for isn't: its wish is gone after one start, and the count would only be one more place for it to be cut
    const int stuck = st->tries >= TRIES;
    if (st->have && st->starting && !all && !stuck && asked != SAFESTART_GOOD) {
        st->tries++;
        state_write(p->state_path, st);
    }
    if (stuck) cut_asked = 0;
    const int cut = !stuck && cut_off(st, &cut_asked);   // what differs now is the safe start's own work, half done
    bad = !read_lists(p->mods_dir, cur);
    read_marks(p->mods_dir, cur);   // a mod whose files can't be looked at has none, which never counts as a change
    char kind[64];
    const int crashed = st->have && st->starting && crashed_since(p->crash_path, st->report_time, st->report_size, hung_is(p, st), kind, sizeof kind);
    const int unknown = st->have && crashed_unknown(p, st, hung_is(p, st));
    const int bare = crashed && st->without, bare_loading = bare && st->loading;   // the crash was in a start without mods
    if (crashed) rt_log("safe start: the run before crashed at start or after a change of the mods (%s)%s", kind, bare ? ", and it had no mods" : "");
    Keep now, was, good;
    const int have_now = setup_now(cur, &now, &bad);
    if (all || bad) {
        g_unread_is = all || cut ? UNREAD_ALL : UNREAD_SETUP;
        rt_log("safe start: %s can't be read, so this start goes on as it is: nothing is put back, and it won't be the good setup", g_unread);
    }
    if (!read_kept("now", st->now_setup, &was)) read_kept("good", st->now_setup, &was);   // moved there once it had gone well
    if (crashed && !bare && st->crashes < 1000) st->crashes++;
    if (cut) rt_log("safe start: the start before ended while the last setup that worked was being put back");
    if (st->crashes && !cut && !g_unread_is && changed_since(st, cur, &was, &now, !(crashed && st->switched && lists_crashed(p->mods_dir, p->crash_path)))) {
        rt_log("safe start: the setup has changed since that start, so it gets its chance as it is");
        st->crashes = 0;
    }
    int without = asked == SAFESTART_WITHOUT, offered = 0;
    const int back = asked == SAFESTART_GOOD || (cut && cut_asked);   // the player's own choice, whatever crashed before
    if (back) st->crashes = 0;
    if (stuck && !g_unread_is) {
        rt_log("safe start: %d starts in a row ended while the setup was being put back, so it stays as it is", st->tries);
        st->crashes = 2;   // as after two crashes; "Put my changes back" still leads to what there was
        without |= asked != SAFESTART_WITH;
    } else if (!without && bare && st->crashes) {
        // the player's mods again, with what is known now
        g_offer.kind = bare_loading ? SAFESTART_BARE_LOADING : SAFESTART_BARE;
        st->crashes = 2;   // nothing is put back from here on; the next crash with mods leads to a start without them
        offered = 1;
    } else if (!without && crashed && !bare && st->crashes >= 2 && asked != SAFESTART_WITH) {
        rt_log("safe start: %d starts in a row crashed", st->crashes);
        without = 1;
    } else if (cut || back || (!without && st->crashes == 1)) {   // cut: in a start without mods too, or the half would stay
        if (g_unread_is) {}   // the count stays, so the next start does it
        else if (!st->have_good) rt_log("safe start: no start has gone well yet to go back to");
        else if (have_now) {
            read_kept("good", st->good_setup, &good);
            int changed;
            offered = put_back(st, cur, &now, &good, back, &changed) && !without;
            keep_free(&good);
            if (changed) {   // what this start begins with
                read_lists(p->mods_dir, cur);
                read_marks(p->mods_dir, cur);
                keep_free(&now);
                setup_now(cur, &now, &bad);
                if (bad) g_unread_is = UNREAD_SETUP;
            }
        }
    }
    st->have = 1;
    st->start = p->now_s;
    st->starting = 1;
    st->without = without;
    st->loading = 0;
    st->switched = 0;
    st->tries = 0;
    report_now(p->crash_path, &st->report_time, &st->report_size);
    if ((!without || stuck) && !g_unread_is) {   // stuck: half put back is no change of the player's
        st->now = *cur;
        now.stamp = new_stamp();
        char path[4400];
        kept_path("now", path, sizeof path);
        plat_file_mkdir_p(g_kept);
        st->now_setup = now.n && keep_write(path, &now) ? now.stamp : 0;
        if (!st->now_setup) rt_log("safe start: %s could not be written", path);
    }
    g_written = 0;
    if (g_unread_is != UNREAD_ALL) {
        g_written = state_write(p->state_path, st);
        if (!g_written) {   // a full disk, or a folder nothing can be written to
            rt_log("safe start: %s could not be written", p->state_path);
            if (unknown && !without && asked != SAFESTART_WITH) {
                // crashes can't be counted, so with the mods the game might never start again. The record can be an old one: of a start
                // that went well, or of one without mods
                rt_log("safe start: the crash can't be written down, so this start runs without mods");
                without = 1, offered = 0;
            }
        }
        undo_finish();
    }
    if (!without && !offered && g_unread_is != UNREAD_ALL) offered = still_open();
    keep_free(&g_began);
    g_began = now;   // empty when it isn't known
    g_without = without;
    keep_free(&was);
    free(st), free(cur);
    if (offered) __atomic_store_n(&g_pending, 1, __ATOMIC_SEQ_CST);
    return without && asked != SAFESTART_WITHOUT;
}

// Reads the state, changes it and writes it: 1 when it did.
static int state_change(const SafeStartPaths *p, int (*change)(SsState *st)) {
    SsState *st = (SsState *)calloc(1, sizeof *st);
    if (!st) return 0;
    plat_mutex_lock(&g_state_lock);
    state_read(p->state_path, st);
    const int ok = g_written && st->have && change(st) && state_write(p->state_path, st);
    plat_mutex_unlock(&g_state_lock);
    free(st);
    return ok;
}
static int to_loading(SsState *st) { return st->starting && !st->loading ? st->loading = 1 : 0; }
static int (*g_waits)(void);
void mod_safestart_waits(int (*waits)(void)) { __atomic_store_n(&g_waits, waits, __ATOMIC_RELEASE); }
static int mod_waits(void) {
    int (*waits)(void) = __atomic_load_n(&g_waits, __ATOMIC_ACQUIRE);
    return waits && waits();
}
static int to_settled(SsState *st) {
    if (!st->starting) return 0;
    st->starting = 0;
    if (st->without) {   // says nothing about the mods
        rt_log("safe start: this start without mods went well (%d s in the world)", SAFESTART_SETTLED_S);
        return 1;
    }
    if (g_unread_is) {
        st->crashes = 0;
        rt_log("safe start: this start went well (%d s in the world); its setup isn't known, so the good set stays", SAFESTART_SETTLED_S);
        return 1;
    }
    if (st->switched) {   // what came in may still wait for the next start, or has run for less than the rest
        st->crashes = 0;
        rt_log("safe start: this run went well after the mods were switched (%d s in the world); the good set stays the one it was", SAFESTART_SETTLED_S);
        return 1;
    }
    if (mod_waits()) {   // the next start is the first with that mod in it
        st->crashes = 0;
        rt_log("safe start: this start went well (%d s in the world), but a mod that is on waits for the next one; the good set stays the one it was", SAFESTART_SETTLED_S);
        return 1;
    }
    char now[4400], good[4400];
    kept_path("now", now, sizeof now);
    kept_path("good", good, sizeof good);
    if (st->now_setup && st->now_setup != g_began.stamp) st->good_setup = keep_write(good, &g_began) ? g_began.stamp : 0;   // a setting changed since
    else st->good_setup = st->now_setup && plat_file_replace(now, good) ? st->now_setup : 0;
    st->have_good = 1;
    st->good = st->now;
    st->crashes = 0;
    rt_log("safe start: this start went well (%d s in the world); its %d mod list entries are the good set now",
           SAFESTART_SETTLED_S, st->now.n);
    return 1;
}
int mod_safestart_settled(const SafeStartPaths *p) { return state_change(p, to_settled); }
int mod_safestart_loading(const SafeStartPaths *p) { return state_change(p, to_loading); }

// ---- the record of a run whose mods change while it goes on
// Whether the run on record can be written anew: a start with mods whose files could be read, and no crash of it reported yet: what the
// other threads still do while the game ends is no change of the player's. The report on record stays the one the run began with, so a
// report of this run counts whenever it was written. Under g_state_lock.
static int record_read(const SafeStartPaths *p, SsState *st) {
    char kind[64];
    return st && !g_without && !g_unread_is && state_read(p->state_path, st) && st->have && !st->without &&
           !crashed_since(p->crash_path, st->report_time, st->report_size, 0, kind, sizeof kind);
}
// now.txt first: a run that ends between the two leaves a record without its files, which never reads as a change.
static int record_write(const SafeStartPaths *p, SsState *st, Keep *now) {
    char path[4400];
    now->stamp = new_stamp();
    kept_path("now", path, sizeof path);
    plat_file_mkdir_p(g_kept);
    if (!keep_write(path, now)) return rt_log("safe start: %s could not be written", path), 0;
    st->now_setup = now->stamp;
    if (!g_written) st->start = p->now_s;   // the record was an older run's
    if (!state_write(p->state_path, st)) return rt_log("safe start: %s could not be written", p->state_path), 0;
    return g_written = 1;
}
static int record_switch(const SafeStartPaths *p) {
    SsState *st = (SsState *)calloc(1, sizeof *st);
    SsSet *cur = (SsSet *)calloc(1, sizeof *cur);
    Keep now = {0}, was = {0};
    int bad = 0, is = 0;
    if (cur && record_read(p, st) && read_lists(p->mods_dir, cur)) {
        read_marks(p->mods_dir, cur);
        if (!read_kept("now", st->now_setup, &was)) read_kept("good", st->now_setup, &was);
        if (setup_now(cur, &now, &bad) && changed_since(st, cur, &was, &now, 1)) {
            st->now = *cur;
            st->starting = 1, st->switched = 1, st->crashes = 0;
            is = record_write(p, st, &now);
            if (is) rt_log("safe start: the mods were switched: %d mod list entries on record, watched again", cur->n);
        }
    }
    keep_free(&now), keep_free(&was);
    free(st), free(cur);
    return is;
}
// The count of crashes stays, as the setup is the one that crashed or not.
static int record_came(const SafeStartPaths *p) {
    SsState *st = (SsState *)calloc(1, sizeof *st);
    int is = 0;
    if (g_written && record_read(p, st)) {
        st->starting = 1, st->switched = 1;
        is = state_write(p->state_path, st);
        rt_log("safe start: a mod comes in now that its library is made: watched again%s", is ? "" : " (not written down)");
    }
    free(st);
    return is;
}
int mod_safestart_came_in(const SafeStartPaths *p) {
    plat_mutex_lock(&g_state_lock);
    const int is = record_came(p);
    plat_mutex_unlock(&g_state_lock);
    return is;
}
int mod_safestart_record(const SafeStartPaths *p) {
    plat_mutex_lock(&g_state_lock);
    const int is = record_switch(p);
    plat_mutex_unlock(&g_state_lock);
    return is;
}

// The line of the setting id in a settings file's text, up to its end; NULL: none.
static const char *setting_line(const char *text, const char *id, size_t *n) {
    const size_t len = strlen(id);
    for (const char *l = text; l && *l; l = strchr(l, '\n'), l = l ? l + 1 : NULL)
        if (!strncmp(l, id, len) && l[len] == '=') return *n = strcspn(l, "\r\n"), l;
    return NULL;
}
// Whether a setting that applies in play differs between the texts of a mod's file. page NULL: not known which do, so any.
static int live_setting(const ModView *page, const char *was, const char *now) {
    if (!page) return 1;
    for (int i = 0; i < page->field_count; i++) {
        const ModField *f = &page->fields[i];
        size_t a = 0, b = 0;
        const char *x = setting_line(was, f->id, &a), *y = setting_line(now, f->id, &b);
        if (f->next_start || (!x && f->value == f->default_value)) continue;
        if (!x || !y || a != b || memcmp(x, y, a)) return 1;
    }
    return 0;
}
static int record_setting(const SafeStartPaths *p, const char *id, const ModView *page) {
    SsState *st = (SsState *)calloc(1, sizeof *st);
    Keep now = {0};
    char name[SS_ENTRY + 24];
    int bad = 0, is = 0;
    snprintf(name, sizeof name, F_SETTINGS "%s.ini", id);
    if (g_written && record_read(p, st) && st->starting && set_mod(&st->now, id, 0) >= 0 && read_kept("now", st->now_setup, &now)) {
        const KeepFile *f = keep_get(&now, name);
        char *text = f ? setup_text(name, &bad) : NULL;
        if (f && !bad && !same_file(name, f->text, text) && live_setting(page, f->text, text))
            is = keep_set(&now, name, text, text ? strlen(text) : 0) && record_write(p, st, &now);
        free(text);
    }
    keep_free(&now);
    free(st);
    return is;
}
int mod_safestart_setting(const SafeStartPaths *p, const char *id, const ModView *page) {
    if (!id_ok(id) || strlen(id) >= SS_ENTRY) return 0;
    plat_mutex_lock(&g_state_lock);
    const int is = record_setting(p, id, page);
    plat_mutex_unlock(&g_state_lock);
    return is;
}

int mod_safestart_offer(SafeStartOffer *out) {
    if (!__atomic_load_n(&g_pending, __ATOMIC_SEQ_CST)) return 0;
    *out = g_offer;
    return 1;
}

int mod_safestart_answer(int keep) {
    if (!__atomic_exchange_n(&g_pending, 0, __ATOMIC_SEQ_CST) || (g_offer.kind != SAFESTART_BACK && g_offer.kind != SAFESTART_ASKED)) return 1;
    char path[4400];
    kept_path("undo", path, sizeof path);
    if (keep) {
        plat_file_delete(path);
        rt_log("safe start: kept as it is");
        return 1;
    }
    mod_data_pages_flush();   // a change not saved yet is the player's own: its file counts as changed since and stays
    Keep undo;
    if (!keep_read(path, &undo)) {
        rt_log("safe start: %s can't be read, so nothing was put back", path);
        return -1;
    }
    int ok = 1, failed = 0, back = 0, romfs = 0, pages = 0, bad = 0;
    g_unread[0] = 0;
    for (int i = 0; i < undo.n && !bad; i++)
        if (!strncmp(undo.f[i].name, "put/", 4)) free(setup_text(undo.f[i].name + 4, &bad));
    if (bad) {   // all or nothing: the next start asks again
        rt_log("safe start: %s can't be read, so nothing was put back yet", g_unread);
        keep_free(&undo);
        return -1;
    }
    for (int i = 0; i < undo.n; i++) {
        const KeepFile *f = &undo.f[i];
        if (strncmp(f->name, "put/", 4)) continue;
        char other[128];
        snprintf(other, sizeof other, "was/%s", f->name + 4);
        const KeepFile *was = keep_get(&undo, other);
        char *now = setup_text(f->name + 4, &bad);
        if (!was || bad || !same_file(f->name + 4, now, f->text)) {
            rt_log("safe start: %s changed since; left as it is", f->name + 4);
            ok = 0;
        } else if (!setup_put(f->name + 4, was->text)) {
            rt_log("safe start: %s could not be written", f->name + 4);
            ok = 0, failed = 1;
        } else {
            back = 1;
            romfs |= !strcmp(f->name + 4, "romfs-enabled.txt");
            pages |= !strncmp(f->name + 4, F_SETTINGS, sizeof F_SETTINGS - 1);
        }
        free(now);
    }
    if (keep_get(&undo, "versions")) {   // they run now, so they change at the next start
        const char *t = keep_get(&undo, "versions")->text;
        int n, all = 0;
        for (; (t = strchr(t, '\n')); t++) all++;
        BackMod *m = back_mods(&undo, 1, &n);
        if (n < all) rt_log("safe start: %d of the %d mods that went back to the version before changed since; left as they are", all - n, all), ok = 0;
        if (n && back_put(m, n, 0)) back = 1;
        else if (n) rt_log("safe start: the newer versions can't be put back now"), ok = 0, failed = 1;
        free(m);
    }
    keep_free(&undo);
    if (failed && !back) {   // a full disk, or a folder that is read-only
        rt_log("safe start: nothing could be put back yet");
        return -1;
    }
    if (!failed) plat_file_delete(path);   // else it is offered again at the next start
    rt_log("safe start: the changes are back%s", ok ? "" : " (not every one)");
    mod_safestart_switched();   // what crashed before may come in now
    if (pages) mod_data_pages_reread();
    if (romfs) romfs_mods_reload();
    modlib_reread_enabled();   // the F1 menu's Mods tab and the catalog follow the lists
    return ok;
}

// ---- the start-up hook and its watch
static SafeStartPaths g_paths;
static char g_state_path[4200];
static int g_recorded;   // this start is in mod-start.txt
static int g_watching, g_again;   // under g_state_lock: the watch runs; it is to count from nothing, as the mods were switched

static int to_settled_now(SsState *st) { return !g_again && to_settled(st); }   // not when the mods were switched just now

// Opens the F1 overlay on the offer once the window shows frames, and marks the start good once the game has been in
// the world for SAFESTART_SETTLED_S seconds.
static void watch(void *arg) {
    (void)arg;
    int ask = __atomic_load_n(&g_pending, __ATOMIC_SEQ_CST), settled = 0, frames_for = 0, in_world = 0;
    for (;;) {
        plat_mutex_lock(&g_state_lock);
        if (g_again) g_again = 0, settled = 0, in_world = 0;
        const int done = !ask && settled;
        if (done) g_watching = 0;
        plat_mutex_unlock(&g_state_lock);
        if (done) return;
        plat_sleep_ms(500);
        if (ask) {
            const char *mode = gfx_window_present_mode();
            frames_for = mode && mode[0] ? frames_for + 1 : 0;
            if (frames_for >= 3) {   // a moment after the first presents
                if (__atomic_load_n(&g_pending, __ATOMIC_SEQ_CST) && !menu_is_open()) menu_toggle();
                rt_log("safe start: the offer is up");
                ask = 0;
            }
        }
        in_world = rt_world_loaded() ? in_world + 1 : 0;
        if (!settled && in_world >= SAFESTART_SETTLED_S * 2) settled = 1, state_change(&g_paths, to_settled_now);
    }
}
static void watch_start(void) {   // under g_state_lock
    if (!g_watching && !(g_watching = plat_thread_spawn(watch, NULL, "safe start", PLAT_STACK_MIN) != 0)) rt_log("safe start: its thread could not start");
}

void mod_safestart_switched(void) {
    if (!g_recorded) return;
    plat_mutex_lock(&g_state_lock);
    if (record_switch(&g_paths)) g_again = 1, watch_start();
    plat_mutex_unlock(&g_state_lock);
}
void mod_safestart_came(void) {
    if (!g_recorded) return;
    plat_mutex_lock(&g_state_lock);
    if (record_came(&g_paths)) g_again = 1, watch_start();
    plat_mutex_unlock(&g_state_lock);
}
static void setting_saved(const char *id, const ModView *page) { mod_safestart_setting(&g_paths, id, page); }

const char *mod_safestart_state_path(void) {
    if (g_state_path[0]) return g_state_path;
    if (!plat_exe_path(g_state_path, sizeof g_state_path - 16)) return NULL;
    char *s = strrchr(g_state_path, '/'), *b = strrchr(g_state_path, '\\');
    if (b && (!s || b > s)) s = b;
    if (!s) return g_state_path[0] = 0, NULL;
    strcpy(s + 1, "mod-start.txt");
    return g_state_path;
}

int mod_safestart_hung(void) {
    if ((TEST_HOOKS_ON() && !test_key_set("XCX_SAFE_START")) || !rt_hung_before() || !romfs_mods_dir()) return 0;
    const SafeStartPaths p = {.state_path = mod_safestart_state_path(), .crash_path = rt_crash_report_path(), .hung = rt_hung_before()};
    return p.state_path && mod_safestart_hung_state(&p) && mod_safestart_any_on(romfs_mods_dir());
}

int mod_safestart_check(int asked) {
    if (TEST_HOOKS_ON() && !test_key_set("XCX_SAFE_START")) return 0;
    const char *mods = romfs_mods_dir();
    const char *state = mod_safestart_state_path();
    if (!mods || !state) return 0;
    static char settings[sizeof g_state_path + 16];
    snprintf(settings, sizeof settings, "%s", state);
    strcpy(settings + strlen(settings) - (sizeof "mod-start.txt" - 1), "mod-settings");   // mod_data_pages.c's place
    g_paths.mods_dir = mods;
    g_paths.state_path = state;
    g_paths.crash_path = rt_crash_report_path();
    g_paths.settings_dir = settings;
    g_paths.now_s = rt_run_start();   // the run marker's, so the next start can tell that both mean this run
    if (!g_paths.now_s) g_paths.now_s = (int64_t)(plat_unix_time_ns() / 1000000000ull);
    g_paths.hung = rt_hung_before();
    const int without = mod_safestart_run(&g_paths, asked);
    g_recorded = 1;
    mod_settings_on_save(setting_saved);
    plat_mutex_lock(&g_state_lock);
    watch_start();
    plat_mutex_unlock(&g_state_lock);
    return without;
}

int mod_safestart_good_state(const SafeStartPaths *p) {
    use_paths(p);
    SsState *st = (SsState *)calloc(1, sizeof *st);
    SsSet *cur = (SsSet *)calloc(1, sizeof *cur);
    int is = SAFESTART_GOOD_NONE;
    if (st && cur) {
        plat_mutex_lock(&g_state_lock);
        Keep now, good, change;
        int bad = 0;
        state_read(p->state_path, st);
        read_kept("good", st->good_setup, &good);   // with the state it goes with: the watch may write both
        plat_mutex_unlock(&g_state_lock);
        bad = !read_lists(p->mods_dir, cur);
        read_marks(p->mods_dir, cur);
        if (setup_now(cur, &now, &bad) && !bad && st->have_good) {
            is = plan_back(st, cur, &now, &good, 1, &change) ? SAFESTART_GOOD_OTHER : SAFESTART_GOOD_SAME;
            if (is == SAFESTART_GOOD_OTHER) keep_free(&change);
        }
        keep_free(&now), keep_free(&good);
    }
    free(st), free(cur);
    return is;
}
int mod_safestart_ran_good(const char *parent, const char *id) {
    const char *path = mod_safestart_state_path();
    SsState *st = path ? (SsState *)calloc(1, sizeof *st) : NULL;
    if (!st) return 0;
    plat_mutex_lock(&g_state_lock);
    state_read(path, st);
    plat_mutex_unlock(&g_state_lock);
    const int at = st->have_good ? set_mod(&st->good, id, 0) : -1;
    const uint64_t mark = at >= 0 ? st->good.mark[at] : 0;
    free(st);
    return mark && mark_of(parent, id) == mark;
}
int mod_safestart_good(void) { return g_recorded ? mod_safestart_good_state(&g_paths) : SAFESTART_GOOD_NONE; }

void mod_safestart_save_loads(void) {
    static volatile int32_t said;
    if (g_recorded && !__atomic_exchange_n(&said, 1, __ATOMIC_RELAXED)) mod_safestart_loading(&g_paths);
}
