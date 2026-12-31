// The rows of the list of mods in the game (mod_catalog_source.h): one per mod id, from
//   - the mod library (runtime/mod_library.c, modlib_snapshot): the folders, library installs and library.ini (name,
//     author, version, description in the menu languages, group), built-ins (builtin_mods_ours) and the on/off lists;
//   - each mod's own mod.json card (mod_catalog_card.c) and, for a Lua mod, its mod.ini;
//   - the Lua runtime (mod_ui_snapshot): whether the script runs, its faults, its settings page;
//   - the data mods (runtime/romfs_mods.c): load order, mods left out and why;
//   - settings pages declared in mod.json (runtime/mod_data_pages.c) or registered by Lua, with their texts in the menu
//     language (mod_ui_text) and in English for search;
//   - the code of our own mods (runtime/mod_catalog_features.h): whether it can run on this version of the game;
//   - the library's mods that are not installed, one Available row each (CAT_F_AVAILABLE); a library entry in parts
//     (library.ini group, not built in) as one row (CAT_F_PARTS) whose settings are its parts; and where each mod came from
//     (CatRow.source).
// Rows are built on a thread of their own, which cat_source_install starts, while somebody reads the list (cat_refresh asked
// within the last few seconds): when the library, the Lua runtime, the data mods' list or the menu language changed,
// and every few seconds anyway (a mod.json edited by hand). The reader only copies a finished set (take), so it never waits
// on a file.
#include "mod_catalog_source.h"

#include "builtin_mods.h"
#include "host.h"
#include "mod_catalog_attention.h"
#include "mod_catalog_deps.h"
#include "mod_catalog_features.h"
#include "mod_catalog_known.h"
#include "mod_catalog_part_names.h"
#include "mod_catalog_remote.h"
#include "mod_catalog_seen.h"
#include "mod_catalog_withdrawn.h"
#include "mod_data_pages.h"
#include "mod_ids.h"
#include "mod_in_play.h"
#include "mod_json.h"
#include "mod_library.h"
#include "mod_page.h"
#include "mod_settings.h"
#include "mod_state.h"
#include "mod_status.h"
#include "mod_version.h"
#include "mod_whole.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "ui_plural.h"
#include "ui_text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int menu_is_open(void);   // ui/menu.h, which needs Vulkan's headers

#define WANTED_MS 3000    // the list asked for within this: keep the rows current; past it the thread sleeps
#define JSON_BYTES (1024u * 1024u)   // of a mod.json
#define REBUILD_MS 3000   // a rebuild at least this often while wanted, for files edited by hand

static PlatMutex lock = PLAT_MUTEX_INIT;   // guards the finished set, the requests and the record of known mods
static PlatCond wake;
static int started;
static uint64_t asked_ms;                  // plat_now_ms of the last take (the list is in use)
static int force;                          // rebuild at the next look (set_on)
static uint64_t built_gen, given_gen;      // the finished set's number, and the one take last copied
static uint64_t changes, built_changes;    // set_on calls so far, and those the finished set was built after: an older
                                           // set (built while the player switched a row) is never given

typedef struct {
    CatRow rows[CAT_MODS_MAX];
    CatSetting settings[CAT_SETTINGS_MAX];
    int count, setting_count;
    // the mods folded into one row (build_group): each part's folder id and its row
    char fold_id[CAT_MODS_MAX][CAT_ID];
    int fold_row[CAT_MODS_MAX], fold_count;
    int list;   // the library's list had been read
} Set;
static Set *done_set;   // finished, under lock
static char taken_fold_id[CAT_MODS_MAX][CAT_ID];   // the folds of the set take last gave, under lock
static int taken_fold_row[CAT_MODS_MAX], taken_fold_count;
static int taken_list;                             // ... and whether the library's list had been read for it
static Set *work_set;   // the worker's own

typedef struct { ModLibView lib; ModSnapshot snap; } View;
static View *built_view, *seen_view;   // the worker's: what build reads, and what sources_generation compares
static CatRow *part_rows;              // the worker's: an entry's parts while build_group folds them (CAT_MODS_MAX)

// ---- this run's memory: on/off and the copy in the folder at the first look (for what waits), mod.json and mod.ini read
// before (warnings once)
typedef struct { char id[65]; int on, copy_read; uint64_t copy, json_hash, ini_hash; } Seen;
static Seen seen[CAT_MODS_MAX * 2];
static int seen_count;
static char seen_file[1024];      // cat_source_seen_file (tests); "" = beside xcx.exe
static int seen_waits;            // the record of the mods the player knows (mod_catalog_seen.h) changed: the worker writes it. It and the
                                  // record are under lock once the first set is out
static PlatMutex seen_write = PLAT_MUTEX_INIT;   // held for a write, so the last one has the newest text; taken before lock
static int visited;               // cat_showing: the catalog was open in this run (under lock)

static _Atomic int missing_ours;   // builtin_mods_missing at the last set
int cat_missing_ours(void) { return missing_ours; }
static _Atomic int left_out;       // mods past the most the list holds, at the last set
int cat_left_out(void) { return left_out; }

static Seen *seen_of(const char *id, int on_now) {
    for (int i = 0; i < seen_count; i++)
        if (!strcmp(seen[i].id, id)) return &seen[i];
    if (seen_count == (int)(sizeof seen / sizeof *seen)) return NULL;
    Seen *s = &seen[seen_count++];
    memset(s, 0, sizeof *s);
    snprintf(s->id, sizeof s->id, "%s", id);
    s->on = on_now;
    return s;
}

static uint64_t fnv(const char *p, size_t n) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) h = (h ^ (unsigned char)p[i]) * 1099511628211ull;
    return h | 1;
}

static void warn_line(void *ctx, const char *what) { rt_log("mod catalog: %s: %s", (const char *)ctx, what); }

// A small file of a mod: NULL when it is missing, empty or over max bytes, which is found out before it is read. *size: its
// bytes, over max too.
static char *read_small(const char *path, uint64_t max, uint64_t *size) {
    int64_t bytes = 0, t;
    *size = 0;
    if (!plat_file_stat(path, &bytes, &t) || bytes <= 0) return NULL;
    *size = (uint64_t)bytes;
    if (*size > max) return NULL;
    char *text = (char *)plat_file_read(path, size);
    if (text && *size > max) free(text), text = NULL;   // grown since
    return text;
}

// Copies s into out (cap bytes) cut to whole UTF-8 characters, first line only.
static void first_line(char *out, size_t cap, const char *s) {
    size_t n = strcspn(s, "\r\n");
    if (n >= cap) {   // too long: end at the last word that fits, with "..." (never inside a word or a character)
        size_t k = cap - 4;
        while (k && s[k] != ' ') k--;
        if (!k) {
            k = cap - 4;
            while (k && ((unsigned char)s[k] & 0xc0) == 0x80) k--;
        }
        while (k && (s[k - 1] == ' ' || s[k - 1] == ',' || s[k - 1] == ':' || s[k - 1] == ';')) k--;
        memcpy(out, s, k);
        memcpy(out + k, "...", 4);
        return;
    }
    memcpy(out, s, n);
    out[n] = 0;
}

// Newest last write of a mod's own files (library.ini, mod.json, mod.ini): when it was installed or updated, 0 when
// none is there. Unsigned: on Windows plat_file_stat gives FILETIME * 100, which is past INT64_MAX since 1893, so the
// int64_t it fills holds the right bits with the wrong sign.
static uint64_t stamp_of(const char *dir) {
    static const char *const files[] = {"library.ini", "mod.json", "mod.ini"};
    uint64_t best = 0;
    for (int i = 0; i < 3; i++) {
        char path[4300];
        int64_t size, t = 0;
        snprintf(path, sizeof path, "%s/%s", dir, files[i]);
        if (plat_file_stat(path, &size, &t) && (uint64_t)t > best) best = (uint64_t)t;
    }
    return best;
}

// The record of known mods lives beside xcx.exe (with xcx.ini), not in the mods folder: test instances link the player's
// mods folder, and a test boot must not change what the player's catalog calls NEW.
static int exe_dir(char *out, size_t cap) {
    if (!plat_exe_path(out, cap)) return 0;
    char *s = strrchr(out, '/'), *b = strrchr(out, '\\');
    if (b && (!s || b > s)) s = b;
    if (!s) return 0;
    *s = 0;
    return 1;
}
static int seen_path(char *out, size_t cap) {
    if (seen_file[0]) return snprintf(out, cap, "%s", seen_file) < (int)cap;
    if (!exe_dir(out, cap)) return 0;
    size_t n = strlen(out);
    return snprintf(out + n, cap - n, "/mod-catalog-seen.txt") < (int)(cap - n);
}

void cat_source_seen_file(const char *path) { snprintf(seen_file, sizeof seen_file, "%s", path ? path : ""); }

// Once, before the first set.
static void read_seen(void) {
    char path[4300];
    uint64_t n = 0;
    char *text = seen_path(path, sizeof path) ? (char *)plat_file_read(path, &n) : NULL;
    if (text && !cat_seen_parse(text, (size_t)n)) rt_log("mod catalog: %s is damaged; what is there at the next visit counts as known", path);
    free(text);
}

// Writes the record if it changed: off the menu's thread, but for the one as the game closes.
static void write_seen(void) {
    char path[4300];
    size_t n = 0;
    plat_mutex_lock(&seen_write);
    plat_mutex_lock(&lock);
    char *text = seen_waits ? cat_seen_text(&n) : NULL;
    seen_waits = 0;
    plat_mutex_unlock(&lock);
    if (text && seen_path(path, sizeof path) && !plat_file_write_atomic(path, text, n))
        rt_log("mod catalog: %s could not be written; NEW marks come back at the next start", path);
    free(text);
    plat_mutex_unlock(&seen_write);
}

// The part at settings place k of folded row i, by the ids take last gave: its key in the record.
static int part_seen_key(const char *entry, int row, int k, char *out, size_t cap) {
    for (int f = 0, at = 0; f < taken_fold_count; f++)
        if (taken_fold_row[f] == row && at++ == k) return snprintf(out, cap, "%s/%s", entry, taken_fold_id[f]) < (int)cap;
    return 0;
}

// The player knows row's mod at the version it has now (rows, settings: the ones the menu has, or is about to; under lock).
static void know(const CatRow *rows, int row, const CatSetting *settings, int setting_count) {
    const CatRow *r = &rows[row];
    char newest[CAT_VERSION];
    int changed = 0;
    snprintf(newest, sizeof newest, "%s", r->version);
    if (r->flags & CAT_F_PARTS)
        for (int i = 0, k = 0; i < setting_count; i++) {
            char key[CAT_SEEN_KEY];
            if (settings[i].row != row) continue;
            if (part_seen_key(r->id, row, k++, key, sizeof key)) changed |= cat_seen_set(key, settings[i].version);
            if (version_newer(settings[i].version, newest)) memcpy(newest, settings[i].version, sizeof newest);
        }
    changed |= cat_seen_set(r->id, newest);
    if (changed && !seen_waits) seen_waits = 1, plat_cond_signal(&wake);
}

// What is there at the first visit to the catalog is known, and the library's mods from the first list on that could be read
// (under lock).
static void know_first(const CatRow *rows, int count, const CatSetting *settings, int setting_count) {
    const int state = cat_seen_state();
    if (!count || state == CAT_SEEN_ALL || (state == CAT_SEEN_NONE ? !visited : !taken_list)) return;
    for (int i = 0; i < count; i++)
        if ((state == CAT_SEEN_NONE || (rows[i].flags & CAT_F_AVAILABLE)) && !cat_seen_version(rows[i].id)) know(rows, i, settings, setting_count);
    cat_seen_state_set(taken_list ? CAT_SEEN_ALL : CAT_SEEN_NO_LIST);
    seen_waits = 1, plat_cond_signal(&wake);
}

// NEW and UPDATED on the rows given to the menu (under lock): NEW for a mod the player doesn't know, UPDATED while the version here
// is newer than the one they saw last. A mod in parts is one card: a part of it that is newer will do, and a part that came
// since counts from the version the card had.
static void mark_rows(CatRow *rows, int count, const CatSetting *settings, int setting_count) {
    know_first(rows, count, settings, setting_count);
    if (cat_seen_state() == CAT_SEEN_NONE) return;
    for (int i = 0, at = 0; i < count; i++) {
        CatRow *r = &rows[i];
        while (at < setting_count && settings[at].row < i) at++;
        const char *was = cat_seen_version(r->id);
        if (!was) r->flags |= CAT_F_NEW;
        else if (r->flags & CAT_F_AVAILABLE) continue;
        else if (!(r->flags & CAT_F_PARTS)) r->flags |= version_newer(r->version, was) ? CAT_F_UPDATED : 0;
        else
            for (int k = 0; at + k < setting_count && settings[at + k].row == i; k++) {
                char key[CAT_SEEN_KEY];
                const char *part = part_seen_key(r->id, i, k, key, sizeof key) ? cat_seen_version(key) : NULL;
                if (version_newer(settings[at + k].version, part ? part : was)) r->flags |= CAT_F_UPDATED;
            }
    }
}

static void row_seen(int row) {
    plat_mutex_lock(&lock);
    if (cat_seen_state() != CAT_SEEN_NONE) know(cat_row(0), row, cat_setting(0), cat_setting_count());   // before a first visit nothing is NEW
    plat_mutex_unlock(&lock);
}

void cat_showing(void) {
    plat_mutex_lock(&lock);
    visited = 1;
    know_first(cat_row(0), cat_count(), cat_setting(0), cat_setting_count());
    plat_mutex_unlock(&lock);
}

// ---- settings: one CatSetting per field of a page, texts in the menu language and English
static void field_text(const char *mod, const char *lang, const char *key, const char *fallback, char *out, size_t cap) {
    if (!lang || !mod_ui_text(mod, lang, key, out, cap)) snprintf(out, cap, "%s", fallback ? fallback : "");
}

// Returns 1 when a setting that is read at start no longer says what this run started with.
static int add_settings(Set *s, int row, const ModView *v, const char *lang) {
    int en = !strcmp(lang, "en"), waits = 0;
    for (int f = 0; f < v->field_count; f++) waits |= v->fields[f].next_start && v->fields[f].value != v->fields[f].start_value;
    for (int f = 0; f < v->field_count && s->setting_count < CAT_SETTINGS_MAX; f++) {
        const ModField *x = &v->fields[f];
        CatSetting *c = &s->settings[s->setting_count++];
        memset(c, 0, sizeof *c);
        c->row = row;
        snprintf(c->key, sizeof c->key, "%s", x->id);
        char key[160], en_desc[CAT_DESC] = "", en_aliases[CAT_ALIASES] = "";
        snprintf(key, sizeof key, "%s.desc", x->id);
        mod_ui_text(v->id, "en", key, en_desc, sizeof en_desc);
        field_text(v->id, en ? NULL : lang, key, en_desc, c->desc, sizeof c->desc);
        if (!mod_field_option(x, "aliases")) {   // else that key is the option's label
            snprintf(key, sizeof key, "%s.aliases", x->id);
            mod_ui_text(v->id, "en", key, en_aliases, sizeof en_aliases);
            field_text(v->id, en ? NULL : lang, key, en_aliases, c->aliases, sizeof c->aliases);
        }
        field_text(v->id, en ? NULL : lang, x->id, x->label, c->label, sizeof c->label);
        if (!en) {   // the English originals, for search, where they differ
            if (strcmp(c->label, x->label)) snprintf(c->label_en, sizeof c->label_en, "%s", x->label);
            if (strcmp(c->desc, en_desc)) snprintf(c->desc_en, sizeof c->desc_en, "%s", en_desc);
            if (strcmp(c->aliases, en_aliases)) snprintf(c->aliases_en, sizeof c->aliases_en, "%s", en_aliases);
        }
        if (x->type == MOD_BOOL) snprintf(c->value, sizeof c->value, "%s", menu_text(x->value ? UI_MENU_ON : UI_MENU_OFF));
        else if (x->type == MOD_ENUM && x->value >= 0 && x->value < x->option_count) {
            snprintf(key, sizeof key, "%s.%s", x->id, x->options[x->value].id);
            field_text(v->id, en ? NULL : lang, key, x->options[x->value].label, c->value, sizeof c->value);
        } else snprintf(c->value, sizeof c->value, "%d", x->value);
        // as mod-settings/<folder>.ini writes them (runtime/mod_settings.c, mod_settings_save)
        for (int k = 0; k < 2; k++) {
            int v = k ? x->default_value : x->value;
            char *dst = k ? c->def : c->stored;
            if (x->type == MOD_ENUM && v >= 0 && v < x->option_count) snprintf(dst, CAT_NAME, "e:%s", x->options[v].id);
            else if (x->type == MOD_BOOL || x->type == MOD_INTEGER) snprintf(dst, CAT_NAME, "%c:%d", x->type == MOD_BOOL ? 'b' : 'i', v);
        }
    }
    return waits;
}

// ---- one row
static const ModView *lua_view(const ModSnapshot *snap, const char *id) {
    for (int i = 0; i < snap->count && i < MOD_UI_MAX; i++)
        if (!strcmp(snap->mods[i].id, id)) return &snap->mods[i];
    return NULL;
}

static void note(CatRow *r, int health, const char *why) {
    if (health < r->health) return;   // the worse reason stays
    r->health = health;
    first_line(r->health_why, sizeof r->health_why, why);
}

static uint64_t row_stamp[CAT_MODS_MAX];   // the worker's: stamp_of per row of the set being built

// Where a library row came from (CatRow.source) and its page: library.ini's "source" (a URL for a library install,
// "folder" / "zip" / "local" / "merge" otherwise), else the library index's homepage. available: not installed, so it can
// only come from the library; an installed mod that doesn't say where it is from was put there by hand.
static void lib_origin(CatRow *r, const ModLibRow *lib, int available) {
    const char *src = lib->source[0] ? lib->source : lib->homepage;
    r->source = cat_source_of(available && !src[0] ? "library" : src, lib->builtin);
    if (!available && !lib->source[0] && r->source == CAT_SRC_LIBRARY) r->source = CAT_SRC_IMPORTED;
    const char *page = !strncmp(lib->homepage, "https://", 8) ? lib->homepage : !strncmp(src, "https://", 8) ? src : "";
    snprintf(r->homepage, sizeof r->homepage, "%s", page);
    r->size = lib->size;
    ModLibListed one;
    if (!available && r->source == CAT_SRC_LIBRARY && page[0] && modlib_listed(lib->group[0] ? lib->group : lib->id, 0, &one, 1)) r->flags |= CAT_F_OWN_PAGE;
}


static void installed_library_page(CatRow *r, const ModLibRow *lib, const char *lang, char en_tagline[CAT_LINE]);

// 1 when the mod's folder holds another copy than at the first look. The library writes library.ini with every install and
// update, so its bytes tell copies apart: the same version put back is the first copy again, whatever its file times say.
// A folder without one now (an update moves it into place) counts as unchanged.
static int copy_changed(const char *dir, Seen *first) {
    char path[4300];
    uint64_t size = 0;
    snprintf(path, sizeof path, "%s/library.ini", dir);
    char *ini = read_small(path, 65536, &size);
    const uint64_t copy = ini ? fnv(ini, (size_t)size) : 0;   // fnv is never 0
    free(ini);
    if (!first) return 0;
    if (!first->copy_read) first->copy_read = 1, first->copy = copy;
    return copy && copy != first->copy;
}

// 1 when one of the capabilities in names ("a, b") is nothing the player can turn on: the mod needs a newer version of the game.
static int needs_newer(const char *names) {
    char name[65];
    for (const char *p = names; *p; p += strspn(p, ", ")) {
        const size_t n = strcspn(p, ", ");
        snprintf(name, sizeof name, "%.*s", (int)n, p);
        const int state = mod_capability_state(name);
        if (state == MOD_CAP_LACKS || state == MOD_CAP_UNKNOWN) return 1;
        p += n;
    }
    return 0;
}

// A capability of the game among the mods a mod needs ("depends", or a mod.ini's requires=) is no mod to go and get: it leaves the list.
// 1 when the game lacks one.
static int needs_of_the_game(CatRow *r) {
    int kept = 0, lacks = 0;
    for (int i = 0; i < r->need_count; i++) {
        const int state = r->needs[i].entry[0] ? MOD_CAP_UNKNOWN : mod_capability_state(r->needs[i].id);
        if (state == MOD_CAP_UNKNOWN) r->needs[kept++] = r->needs[i];
        else lacks |= state == MOD_CAP_LACKS;
    }
    r->need_count = kept;
    return lacks;
}

// What the game knows of the mod beside its own files (mod_catalog_known.h), which counts while it runs, on its card too.
static void known_card(CatRow *r, unsigned traits) {
    if (traits & CAT_TRAIT_NO_COOP) r->coop = CAT_COOP_NEVER;
    if (traits & CAT_TRAIT_CHEATS) r->cats = (r->cats ? r->cats : 1u << r->category) | 1u << CAT_CATEGORY_CHEATS;
}

// A "saves_need" the runtime leaves out (its flag isn't declared, say) promises nothing here either: the page says why, for
// the mod's author. Its reader looks at the mod's flags too, so it is asked, for the few mods that have the key.
static void saves_checked(CatRow *r, int lua) {
    ModManifest *m = calloc(1, sizeof *m);
    if (!m) return;
    const int got = mod_manifest_look(r->id, m);
    const char *why = got < 0 ? "" : got && m->saves_which == MOD_SAVES_NONE ? m->saves_bad
                      : lua && r->saves_which == MOD_SAVES_MARKED ? "\"marked\"" : NULL;   // mod_state.c read_lua_needs
    if (why) {
        r->saves_which = MOD_SAVES_NONE;
        if (*why) snprintf(r->fyi, sizeof r->fyi, menu_text(UI_CAT_SN_BAD), why);   // else mod.json as a whole is refused, and says so
    }
    if (got == 1) mod_manifest_free(m);
    free(m);
}

static void build_row(Set *s, const ModLibRow *lib, const ModSnapshot *snap, const char *lang, char (*prio)[65],
                      int nprio, int log_now) {
    CatRow *r = &s->rows[s->count];
    const char *root = romfs_mods_dir();
    char dir[4200], path[4300];
    snprintf(dir, sizeof dir, "%s/%s", root ? root : ".", lib->id);
    cat_card_defaults(r, lib->id);
    if (lib->name[0]) snprintf(r->name, sizeof r->name, "%s", lib->name);
    snprintf(r->author, sizeof r->author, "%s", lib->author);
    // the installed copy's version, the library's otherwise; an installed copy without one in its library.ini takes its mod.ini's below
    snprintf(r->version, sizeof r->version, "%s", lib->installed ? lib->have_version : lib->version);
    // the tagline's fallback: library.ini's description in the menu language, else the English one
    const char *desc = !strcmp(lang, "zh-Hans") && lib->description_zh_hans[0] ? lib->description_zh_hans : lib->description;
    first_line(r->tagline, sizeof r->tagline, desc);
    char en_tagline[CAT_LINE];
    first_line(en_tagline, sizeof en_tagline, lib->description);

    // mod.json: the card (twice when the menu is not English: the English tagline is kept for search)
    // A built-in mod's is the one this build ships: its folder holds the same bytes once the build has started in
    // that mods folder, but a linked mods folder keeps an older build's copy.
    snprintf(path, sizeof path, "%s/mod.json", dir);
    uint64_t size = 0;
    char *json = NULL;
    const unsigned char *own = NULL;
    size_t own_size = 0;
    if (builtin_mods_file(lib->id, "mod.json", &own, &own_size) && (json = (char *)malloc(own_size + 1))) {
        memcpy(json, own, own_size);
        json[own_size] = 0;
        size = own_size;
    } else {
        json = read_small(path, JSON_BYTES, &size);
    }
    if (lib->in_library && !lib->builtin && !(json && json_has(json, (size_t)size, "card")))
        installed_library_page(r, lib, lang, en_tagline);
    if (!json && size > JSON_BYTES) {
        Seen *was = seen_of(lib->id, lib->enabled);
        if (was && was->json_hash != size) {   // once per size of the file
            rt_log("mod catalog: %s: mod.json is over %d MB and not read", r->id, (int)(JSON_BYTES >> 20));
            was->json_hash = size;
        }
    }
    if (json) {
        Seen *was = seen_of(lib->id, lib->enabled);
        uint64_t h = fnv(json, (size_t)size);
        int say = log_now || (was && was->json_hash != h);   // warn once per version of the file
        if (was) was->json_hash = h;
        if (!cat_card_json(r, json, (size_t)size, lang, say ? warn_line : NULL, r->id) && say)
            rt_log("mod catalog: %s: mod.json is not JSON; a plain card shows", r->id);
        if (strcmp(lang, "en")) {
            CatRow en;
            cat_card_defaults(&en, lib->id);
            snprintf(en.tagline, sizeof en.tagline, "%s", en_tagline);
            if (cat_card_json(&en, json, (size_t)size, "en", NULL, NULL)) snprintf(en_tagline, sizeof en_tagline, "%s", en.tagline);
        }
    }
    free(json);
    if (r->saves_which && lib->installed) saves_checked(r, !strcmp(lib->kind, "lua"));
    if (strcmp(lang, "en") && strcmp(en_tagline, r->tagline)) snprintf(r->tagline_en, sizeof r->tagline_en, "%s", en_tagline);
    if (!r->author[0]) snprintf(r->author, sizeof r->author, "%s", lib->author);

    // a Lua mod's mod.ini: its name and version where nothing gave one, requires= as depends
    snprintf(path, sizeof path, "%s/mod.ini", dir);
    char *ini = read_small(path, 4096, &size);
    if (ini) {
        Seen *was = seen_of(lib->id, lib->enabled);
        const uint64_t h = fnv(ini, (size_t)size);
        const int say = log_now || (was && was->ini_hash != h);   // as mod.json above
        if (was) was->ini_hash = h;
        cat_card_ini(r, ini, (size_t)size, say ? warn_line : NULL, r->id);
    }
    if (!lib->builtin) known_card(r, cat_known_traits(r->id));
    const int alone = size > 0;   // its script is a package of its own, which the data mods' answer says nothing of
    free(ini);

    const ModView *lua = lua_view(snap, r->id);
    if (!strcmp(lib->kind, "lua") || lua) r->flags |= CAT_F_LUA;
    if (!strcmp(lib->kind, "romfs")) r->flags |= CAT_F_DATA | (lib->no_files ? CAT_F_NO_FILES : 0);
    if (lib->builtin) r->flags |= CAT_F_BUILTIN, r->maker = CAT_MAKER_OURS, r->source = CAT_SRC_BUILTIN;
    else {
        r->flags |= CAT_F_REMOVABLE;
        r->flags &= ~(unsigned)CAT_F_TUTORIAL;   // Show me how is for our own mods (docs/mod-folders.md)
        r->perf[0] = r->perf_deck[0] = 0;        // only we measure the frame cost: another mod's claim is ignored
    }
    const int ours = lib->builtin && builtin_mods_moved(lib->id);   // not somebody else's mod in a folder of that name
    if (ours && builtin_mods_core(lib->id)) r->flags |= CAT_F_CORE;
    lib_origin(r, lib, 0);
    if (lib->in_library && lib->update && !lib->manual) {
        r->flags |= CAT_F_UPDATE;
        snprintf(r->update_version, sizeof r->update_version, "%s", lib->version);
    }
    if (lib->page_update) r->flags |= CAT_F_UPDATE_PAGE;
    if (lib->waits) {
        r->waits |= CAT_WAITS_UPDATE | CAT_WAITS_QUEUED | (lib->waits == MODLIB_WAITS_BACK ? CAT_WAITS_BACK : 0);
        snprintf(r->wait_version, sizeof r->wait_version, "%s", lib->wait_version);
    }
    r->kept = lib->kept;
    snprintf(r->kept_version, sizeof r->kept_version, "%s", lib->kept_version);
    r->on = lib->enabled != 0;

    // when a change takes effect: the author's value is a floor. Game files and the data tables are read at start, and so are some
    // parts of a script mod (mod_in_play.h; its script says it when it runs). One without such a part switches at once, whatever its card says,
    // and so does a mod of rules, settings, a drawing or a page in the game's menu alone: it has no script to say it, so its files do.
    // A built-in part that ships no game files only switches a feature of the runtime: that is live.
    const int feature_only = lib->builtin && !(r->flags & CAT_F_LUA) && !builtin_mods_game_files(r->id);
    const int in_play = ((r->flags & CAT_F_LUA) || (lib->no_files && !lib->builtin)) && (lua && (lua->at_start || lua->status == MOD_LOADED) ? !lua->at_start : mod_in_play(dir));
    if (in_play) r->applies = CAT_APPLIES_LIVE;
    else if ((r->flags & (CAT_F_DATA | CAT_F_LUA)) && !feature_only && r->applies < CAT_APPLIES_RESTART) r->applies = CAT_APPLIES_RESTART;
    Seen *first = seen_of(r->id, r->on);
    int running = r->on;
    if (lua) running = lua->status == MOD_LOADED || lua->status == MOD_STARTING || lua->status == MOD_FAULTED;
    else if (first) running = first->on;
    // A script this start refused, or one past the limit, is on and not running, and the next start does the same with the
    // same files: that is no change of its switch (its health says what is wrong). It was asked for at this start, though,
    // so another copy of it does change what the next start does.
    const int refused = r->on && lua && lua->status == MOD_INCOMPATIBLE, updated = copy_changed(dir, first);
    char why[ROMFS_MOD_WHY] = "";
    const int unmet = ((r->flags & CAT_F_DATA) || ((r->flags & CAT_F_LUA) && !alone)) && r->on ? romfs_mods_unmet(r->id, why, sizeof why) : 0;
    // A mod with a .wasm needs its library first (runtime/wasm_make.c). Being made is a matter of seconds and nothing to wait or
    // restart for; made too late for this run, the mod waits for the next start; one that can't be made waits for nothing.
    const int building = unmet == ROMFS_MOD_BUILDING, unbuilt = unmet == ROMFS_MOD_UNBUILT, late = r->applies == CAT_APPLIES_RESTART;
    // kept out by a co-op room, it starts by itself once that is over; one that needs a restart starts with the next start all the same
    const int room = unmet == ROMFS_MOD_ROOM && !late, ready = unmet == ROMFS_MOD_READY || (unmet == ROMFS_MOD_ROOM && late);
    if (ready) r->applies = CAT_APPLIES_RESTART, r->flags |= CAT_F_PENDING;
    else if (r->applies != CAT_APPLIES_LIVE && running != r->on && !refused && !building && !unbuilt && !room && !lib->over_limit) r->flags |= CAT_F_PENDING;
    if (r->applies == CAT_APPLIES_RESTART) {
        if (r->flags & CAT_F_PENDING) r->waits |= CAT_WAITS_SWITCH;
        // off, or off at this start: nothing of the old copy runs once the switch has been applied
        else if (r->on && updated && !lib->over_limit) r->waits |= CAT_WAITS_UPDATE;
    }

    // health the runtime knows (dependencies come once every row is there)
    if (lib->over_limit) note(r, CAT_HEALTH_NOTE, menu_text(UI_MODS_STATE_LUA_LIMIT));
    if (lua && r->on && lua->status == MOD_INCOMPATIBLE && !building && !unbuilt && !ready) note(r, CAT_HEALTH_BLOCKED, lua->diagnostic);
    if (lua && r->on && lua->status == MOD_FAULTED && !building && !unbuilt && !ready) note(r, CAT_HEALTH_NOTE, lua->diagnostic);
    r->making = building, r->again = unbuilt;
    // also with one script too many: the mod's rules and flags start with the next start all the same
    RomfsMaking make = {0};
    r->builds = romfs_mods_making(r->id, &make);
    if (r->builds && !r->on && make.next_start) r->applies = CAT_APPLIES_RESTART;   // for what asks before it is turned on; after the lines above, as nothing waits yet
    if (building && r->builds && !make.made) r->making = 2, snprintf(r->fyi, sizeof r->fyi, menu_text(UI_MODS_MAKING), make.done, make.total);
    else if (building || ready || room) snprintf(r->fyi, sizeof r->fyi, "%s", menu_text(building ? UI_MODS_BUILDING : ready ? UI_MODS_READY : UI_MODS_ROOM));
    else if (unmet) {   // a sentence, as the Mods tab has it (ui/mods_page.cpp, needs_of); a file that didn't fit is one already
        char line[ROMFS_MOD_WHY + 200];
        if (unmet == 1 && needs_newer(why)) snprintf(line, sizeof line, menu_text(UI_MODS_UNBUILT), menu_text(UI_CAT_LIBRARY_NEWER));
        else if (unmet == 1) snprintf(line, sizeof line, menu_text(UI_MODS_NEEDS), why);
        else if (unmet == 2) snprintf(line, sizeof line, "%s", menu_text(UI_MODS_NEEDS_BAD));
        else if (unmet == ROMFS_MOD_NUMBERED) snprintf(line, sizeof line, menu_text(UI_MODS_NUMBERED), why);
        else if (unmet == ROMFS_MOD_VERSION && why[0]) snprintf(line, sizeof line, menu_text(UI_MODS_WRONG_VERSION), why, mod_whole_game_version());
        else if (unmet == ROMFS_MOD_VERSION) snprintf(line, sizeof line, "%s", menu_text(UI_MODS_VERSIONS_BAD));
        else if (unbuilt) snprintf(line, sizeof line, menu_text(UI_MODS_UNBUILT), why);
        else snprintf(line, sizeof line, "%s", why);
        note(r, CAT_HEALTH_BLOCKED, line);
    }
    if (needs_of_the_game(r)) note(r, CAT_HEALTH_BLOCKED, menu_text(UI_CAT_LIBRARY_NEWER));
    char rules[MOD_STATUS_TEXT];   // its rules have an error and were left out (mod_rules.c, left_out_lines)
    if (r->on && mod_status_rules_off(r->id, rules, sizeof rules)) note(r, CAT_HEALTH_NOTE, rules);
    const CatFeature *code = ours ? cat_feature_find(lib->id) : NULL;
    if (code) {   // what our code says about this game (needs another version, say)
        char no[CAT_LINE] = "";
        const int health = code->health(no, sizeof no);
        note(r, health, no);
    }
    cat_attention_row(r);   // what the merges said (mod_catalog_attention.c)
    for (int i = 0; i < nprio && !(ours && feature_only); i++)   // no game files, no place among those that have some
        if (!strcmp(prio[i], r->id)) r->load_rank = i + 1;

    row_stamp[s->count] = stamp_of(dir);   // installed or updated: the install order

    // its settings page: mod.json's (any mod) or the one its script registered
    ModView *page = malloc(sizeof *page);
    int at = s->setting_count, changed_setting = 0;
    if (page && mod_data_page(r->id, page) == 1) changed_setting = add_settings(s, s->count, page, lang);
    else if (lua && lua->field_count) changed_setting = add_settings(s, s->count, lua, lang);
    free(page);
    // Whatever the mod's own "applies" says, a setting read at start waits for the start. A mod whose switch needs one too
    // has nothing that reads it while it is off or before that start: its switch is what waits then, if anything.
    if (changed_setting && (in_play ? r->on : r->applies != CAT_APPLIES_RESTART || (r->on && running))) r->waits |= CAT_WAITS_SETTING;
    r->setting_count = s->setting_count - at;
    if (r->setting_count) r->flags |= CAT_F_SETTINGS;
    s->count++;
}

// ---- the library's mods that are not installed (Available), and entries in parts folded into one row

// The library's description in the menu language, else English.
static const char *lib_desc(const ModLibRow *lib, const char *lang) {
    return !strcmp(lang, "zh-Hans") && lib->description_zh_hans[0] ? lib->description_zh_hans : lib->description;
}

// Copies the sentences of text that fit into the row's points after its first line (the tagline), at most CAT_POINTS.
static void desc_points(CatRow *r, const char *text) {
    const char *p = text + strcspn(text, "\r\n");
    while (*p && r->point_count < CAT_POINTS) {
        while (*p == '\r' || *p == '\n' || *p == ' ') p++;
        if (!*p) break;
        first_line(r->points[r->point_count++], CAT_LINE, p);
        p += strcspn(p, "\r\n");
    }
}

// A folded entry's card when we know the entry (our words about it); others get the library's group name.
static const struct {
    const char *group;
    UiTextId name, tagline, points[3];
    CatCategory category;
    int motif, hue;
} kGroupCards[] = {
    {"fhav6x-tweaks", UI_CAT_LIBRARY_TWEAKS_NAME, UI_CAT_LIBRARY_TWEAKS_TAG,
     {UI_CAT_LIBRARY_TWEAKS_P1, UI_CAT_LIBRARY_TWEAKS_P2, UI_CAT_LIBRARY_TWEAKS_P3}, CAT_CATEGORY_QOL, CAT_MOTIF_BARS, 28},
};

static int group_card(const char *group) {
    for (size_t i = 0; i < sizeof kGroupCards / sizeof *kGroupCards; i++)
        if (!strcmp(kGroupCards[i].group, group)) return (int)i;
    return -1;
}

// Our card text for a known entry. Its first point speaks of the switches on its page: an Available card (nothing
// installed yet, no switches) leaves it out.
static void use_group_card(CatRow *g, int card, const char *lang, int available) {
    snprintf(g->name, sizeof g->name, "%s", menu_text(kGroupCards[card].name));
    g->name_en[0] = g->tagline_en[0] = 0;
    if (strcmp(lang, "en") && strcmp(g->name, ui_text_in("en", kGroupCards[card].name)))
        snprintf(g->name_en, sizeof g->name_en, "%s", ui_text_in("en", kGroupCards[card].name));
    snprintf(g->tagline, sizeof g->tagline, "%s", menu_text(kGroupCards[card].tagline));
    if (strcmp(lang, "en") && strcmp(g->tagline, ui_text_in("en", kGroupCards[card].tagline)))
        snprintf(g->tagline_en, sizeof g->tagline_en, "%s", ui_text_in("en", kGroupCards[card].tagline));
    g->point_count = 0;
    for (int i = available ? 1 : 0; i < 3 && kGroupCards[card].points[i]; i++)
        snprintf(g->points[g->point_count++], CAT_LINE, "%s", menu_text(kGroupCards[card].points[i]));
    g->category = kGroupCards[card].category, g->motif = kGroupCards[card].motif, g->hue = kGroupCards[card].hue;
}

// An Available entry in parts says which parts it holds: "Includes: A, B, C." from the library index's part names,
// cut at a whole name (with "...") when the line would not fit a card line.
static void add_includes(CatRow *r, const ModLibRow *lib) {
    if (!lib->part_names[0] || r->point_count >= CAT_POINTS) return;
    const char *fmt = menu_text(UI_CAT_LIBRARY_INCLUDES);
    char names[sizeof lib->part_names + 4], line[2 * sizeof lib->part_names];
    snprintf(names, sizeof names, "%s", lib->part_names);
    for (;;) {
        snprintf(line, sizeof line, fmt, names);
        if (strlen(line) < CAT_LINE) break;
        char *dots = strstr(names, "...");
        if (dots) *dots = 0;
        char *cut = strrchr(names, ',');
        if (!cut) { first_line(line, CAT_LINE, line); break; }   // one name alone is too long: cut it at a word
        strcpy(cut, "...");
    }
    snprintf(r->points[r->point_count++], CAT_LINE, "%s", line);
}

// The page the library's index keeps of a mod (modlib_page), read as an installed mod's mod.json is: its category,
// texts in the menu language, tags, co-op and what it needs. What it doesn't say stays as the
// index's own fields made it.
static void library_card(CatRow *r, const ModLibRow *lib, const char *lang) {
    const size_t cap = 65537;
    char *json = malloc(cap);
    if (json && modlib_page(lib->id, json, cap)) {
        const size_t n = strlen(json);
        cat_card_json(r, json, n, lang, NULL, NULL);
        if (strcmp(lang, "en")) {
            CatRow en;
            cat_card_defaults(&en, lib->id);
            first_line(en.tagline, sizeof en.tagline, lib->description);
            cat_card_json(&en, json, n, "en", NULL, NULL);
            snprintf(r->tagline_en, sizeof r->tagline_en, "%s", strcmp(en.tagline, r->tagline) ? en.tagline : "");
        }
    }
    free(json);
}

// The index's pictures on a row that has read the index's page: named here, fetched when the card shows
// (mod_catalog_remote.h). They replace the page's own names, which are files of a folder; the captions go by place.
static void library_pictures(CatRow *r, const ModLibRow *lib) {
    cat_remote_set(lib->id, &lib->cover, lib->gallery, lib->gallery_count);
    snprintf(r->cover, sizeof r->cover, "%s", lib->cover.url[0] ? CAT_REMOTE_COVER : "");
    r->icon[0] = 0;
    const int captions = r->shot_count == lib->gallery_count;
    r->shot_count = 0;
    for (int g = 0; g < lib->gallery_count && g < CAT_SHOTS; g++) {
        snprintf(r->shots[g], CAT_PATH, "remote-%d.jpg", g + 1);
        if (!captions) r->shot_caption[g][0] = 0;
        r->shot_count = g + 1;
    }
}

// An installed mod whose folder has no page (no "card" in its mod.json) shows the index's: only the library keeps the page
// of a mod whose zip has none, and a copy installed from one of the older lists came without it, at the same version, so
// no update would bring it. Runs before the folder's mod.json is read, which still says the rest. en_tagline: the
// English tagline, for search.
static void installed_library_page(CatRow *r, const ModLibRow *lib, const char *lang, char en_tagline[CAT_LINE]) {
    library_card(r, lib, lang);
    if (r->tagline_en[0]) snprintf(en_tagline, CAT_LINE, "%s", r->tagline_en);
    else if (!strcmp(lang, "en")) snprintf(en_tagline, CAT_LINE, "%s", r->tagline);
    r->saves_which = 0, r->saves_text[0] = 0;   // the game keeps that promise only from the mod's own mod.json
    if (r->coop == CAT_COOP_NEVER) r->coop = CAT_COOP_UNKNOWN;   // what counts is what the copy here says (known_card)
    library_pictures(r, lib);
}

static void build_available(Set *s, const ModLibRow *lib, const char *lang) {
    CatRow *r = &s->rows[s->count];
    cat_card_defaults(r, lib->id);
    if (lib->name[0]) snprintf(r->name, sizeof r->name, "%s", lib->name);
    snprintf(r->author, sizeof r->author, "%s", lib->author);
    snprintf(r->version, sizeof r->version, "%s", lib->version);
    const char *desc = lib_desc(lib, lang);
    first_line(r->tagline, sizeof r->tagline, desc);
    desc_points(r, desc);
    if (lib->notes[0] && r->point_count < CAT_POINTS) first_line(r->points[r->point_count++], CAT_LINE, lib->notes);
    if (strcmp(desc, lib->description)) first_line(r->tagline_en, sizeof r->tagline_en, lib->description);
    const int card = group_card(lib->id);   // an entry in parts we know (Fhav6X's Tweaks): the same card as installed
    if (card >= 0) use_group_card(r, card, lang, 1);
    else library_card(r, lib, lang);
    known_card(r, cat_known_entry(lib->id));
    cat_known_parts(lib->id, CAT_TRAIT_CHEATS, r->cheat_parts, sizeof r->cheat_parts);
    char requires[MODLIB_REQUIRES_CAP];
    if (modlib_requires(lib->id, requires)) cat_card_ini(r, requires, strlen(requires), NULL, NULL);   // needs its page may not name
    // "needs": what a newer version of the game has, as when the list says that itself (mod_library.c)
    snprintf(r->unmet, sizeof r->unmet, "%s", needs_of_the_game(r) || (lib->unmet[0] && strcmp(lib->unmet, "install") && needs_newer(lib->unmet)) ? "needs" : lib->unmet);
    add_includes(r, lib);
    library_pictures(r, lib);
    r->flags = CAT_F_AVAILABLE | (lib->manual ? CAT_F_MANUAL : 0) | (!strcmp(lib->kind, "lua") ? CAT_F_LUA : CAT_F_DATA) |
               (lib->no_files ? CAT_F_NO_FILES : 0) | (lib->part_names[0] ? CAT_F_LISTS_PARTS : 0);
    r->maker = CAT_MAKER_COMMUNITY;
    r->applies = CAT_APPLIES_RESTART;
    r->on = 0;
    lib_origin(r, lib, 1);
    row_stamp[s->count] = 0;   // not on this PC: the oldest
    s->count++;
}

// A part's own name: its name without the entry's in front ("Sky Pack: Night" -> "Night").
// Our own name in the menu language comes first where we carry one (mod_catalog_part_names.h).
static void part_name(const ModLibRow *p, char *out, size_t cap) {
    const char *own = cat_part_name(p->group, p->part);
    if (own) { snprintf(out, cap, "%s", own); return; }
    const char *n = p->name[0] ? p->name : p->id;
    size_t k = strlen(p->group_name);
    if (k && !strncmp(n, p->group_name, k) && (n[k] == ':' || n[k] == ' ')) {
        n += k;
        while (*n == ':' || *n == ' ' || *n == '-') n++;
    }
    snprintf(out, cap, "%s", *n ? n : p->id);
}

// The key of a part among the folded row's settings: library.ini's part, else its folder id.
static const char *part_key(const ModLibRow *p) { return p->part[0] ? p->part : p->id; }

// 1 when part q lists part p in its includes ("night,rain,...").
static int includes(const ModLibRow *q, const ModLibRow *p) {
    const char *key = part_key(p);
    size_t n = strlen(key);
    for (const char *c = q->includes; *c;) {
        size_t m = strcspn(c, ",");
        const char *w = c;
        size_t wn = m;
        while (wn && *w == ' ') w++, wn--;
        while (wn && w[wn - 1] == ' ') wn--;
        if (wn == n && !strncmp(w, key, n)) return 1;
        c += m + (c[m] == ',');
    }
    return 0;
}

static int folded(const ModLibRow *lib) { return lib->installed && lib->group[0] && !lib->builtin; }

// Every installed part of the entry lib->rows[first] belongs to, as one row: built part by part as build_row builds
// a mod, then folded into the first part's place. The parts stay mods of their own everywhere else (the lists, load
// order, the merge); only this list shows them as one.
// The part of an entry (its n parts here, p) that holds all the others, one we still offer; -1 when none does.
static int whole_part(const char *entry, const ModLibRow *const *p, int n) {
    for (int k = 0; k < n && n > 1; k++) {
        int all = !cat_withdrawn(entry, part_key(p[k]));
        for (int o = 0; o < n && all; o++) all = o == k || includes(p[k], p[o]);
        if (all) return k;
    }
    return -1;
}

static void build_group(Set *s, const ModLibView *lib, int first, const ModSnapshot *snap, const char *lang,
                        char (*prio)[65], int nprio, int log_now) {
    const char *group = lib->rows[first].group;
    CatRow *parts = part_rows;
    static const ModLibRow *plib[CAT_MODS_MAX];
    const int a = s->count, sa = s->setting_count;
    int n = 0;
    for (int k = first; k < lib->count && s->count < CAT_MODS_MAX; k++)
        if (folded(&lib->rows[k]) && !strcmp(lib->rows[k].group, group)) {
            build_row(s, &lib->rows[k], snap, lang, prio, nprio, log_now);
            plib[n++] = &lib->rows[k];
        }
    if (!n) return;
    memcpy(parts, &s->rows[a], (size_t)n * sizeof *parts);
    uint64_t stamp = 0;
    for (int i = 0; i < n; i++)
        if (row_stamp[a + i] > stamp) stamp = row_stamp[a + i];

    CatRow *g = &s->rows[a];
    cat_card_defaults(g, group);
    const int card = group_card(group);
    if (card >= 0) use_group_card(g, card, lang, 0);
    else {
        snprintf(g->name, sizeof g->name, "%s", plib[0]->group_name[0] ? plib[0]->group_name : group);
        snprintf(g->tagline, sizeof g->tagline, menu_text(ui_plural_id(lang, n, UI_CAT_LIBRARY_GROUP_TAG_ONE, UI_CAT_LIBRARY_GROUP_TAG)), n);
    }
    snprintf(g->author, sizeof g->author, "%s", parts[0].author);
    snprintf(g->version, sizeof g->version, "%s", parts[0].version);
    g->source = parts[0].source;
    snprintf(g->homepage, sizeof g->homepage, "%s", parts[0].homepage);
    g->maker = CAT_MAKER_COMMUNITY;
    g->flags = CAT_F_PARTS | CAT_F_REMOVABLE | CAT_F_SETTINGS;
    g->saves_safe = 1;   // when every part says so
    g->applies = CAT_APPLIES_LIVE;
    for (int i = 0; i < n; i++) {
        const CatRow *p = &parts[i];
        g->flags |= p->flags & (CAT_F_DATA | CAT_F_LUA | CAT_F_PENDING | CAT_F_UPDATE | CAT_F_UPDATE_PAGE | CAT_F_OWN_PAGE);
        g->on |= p->on;
        g->waits |= p->waits;
        g->saves_safe &= p->saves_safe;
        if (!g->saves_which && p->saves_which) g->saves_which = p->saves_which, memcpy(g->saves_text, p->saves_text, sizeof g->saves_text);
        if (!g->update_version[0]) memcpy(g->update_version, p->update_version, sizeof g->update_version);
        if (p->applies > g->applies) g->applies = p->applies;
        if (cat_row_in(p, CAT_CATEGORY_CHEATS)) {   // the entry too, so its page says what the part does to achievements
            char name[CAT_NAME];
            const size_t at = strlen(g->cheat_parts);
            part_name(plib[i], name, sizeof name);
            if (snprintf(g->cheat_parts + at, sizeof g->cheat_parts - at, "%s%s", at ? ", " : "", name) >= (int)(sizeof g->cheat_parts - at)) g->cheat_parts[at] = 0;
            known_card(g, CAT_TRAIT_CHEATS);
        }
        if (p->coop == CAT_COOP_NEVER) g->coop = CAT_COOP_NEVER;
        if (p->load_rank && (!g->load_rank || p->load_rank < g->load_rank)) g->load_rank = p->load_rank;
        if (p->making && !g->making) g->making = p->making, snprintf(g->fyi, sizeof g->fyi, "%s", p->fyi);
        g->again |= p->again;
        if (!g->fyi[0] && p->fyi[0]) snprintf(g->fyi, sizeof g->fyi, "%s", p->fyi);
        if (p->unsure > g->unsure) g->unsure = p->unsure;
        const CatWithdrawn *w = cat_withdrawn(group, part_key(plib[i]));
        if (w && plib[i]->enabled && g->health < CAT_HEALTH_NOTE) {   // a part we no longer offer, still on
            char name[CAT_NAME], why[CAT_NAME + CAT_WHY + 4];
            part_name(plib[i], name, sizeof name);
            snprintf(why, sizeof why, "%s: %s", name, menu_text(w->why_on));
            g->health = CAT_HEALTH_NOTE;
            first_line(g->health_why, sizeof g->health_why, why);
        }
        if (p->health > g->health) {   // the worst part's reason, with its name
            char name[CAT_NAME];
            part_name(plib[i], name, sizeof name);
            g->health = p->health;
            char why[CAT_NAME + CAT_WHY + 4];
            snprintf(why, sizeof why, "%s: %s", name, p->health_why);
            first_line(g->health_why, sizeof g->health_why, why);
        }
        for (int d = 0; d < p->need_count && g->need_count < CAT_NEEDS; d++) {   // their depends, once each
            int dup = !strcmp(p->needs[d].id, group);
            for (int k = 0; k < n; k++) dup |= !strcmp(p->needs[d].id, plib[k]->id);
            for (int k = 0; k < g->need_count; k++) dup |= !strcmp(g->needs[k].id, p->needs[d].id);
            if (!dup) g->needs[g->need_count++] = p->needs[d];
        }
    }
    s->count = a + 1;
    row_stamp[a] = stamp;
    for (int i = 0; i < n && s->fold_count < CAT_MODS_MAX; i++) {
        snprintf(s->fold_id[s->fold_count], CAT_ID, "%s", plib[i]->id);
        s->fold_row[s->fold_count++] = a;
    }
    s->setting_count = sa;   // the parts' own pages give way to the parts themselves

    // the parts as the page's settings: a toggle each, stored as a mod page's bool ("b:1"), off by default
    const int whole = whole_part(group, plib, n);
    for (int i = 0; i < n && s->setting_count < CAT_SETTINGS_MAX; i++) {
        CatSetting *c = &s->settings[s->setting_count++];
        memset(c, 0, sizeof *c);
        c->row = a;
        snprintf(c->key, sizeof c->key, "%s", part_key(plib[i]));
        part_name(plib[i], c->label, sizeof c->label);
        snprintf(c->desc, sizeof c->desc, menu_text(UI_CAT_LIBRARY_PART_DESC), g->name);
        if (strcmp(lang, "en")) snprintf(c->desc_en, sizeof c->desc_en, ui_text_in("en", UI_CAT_LIBRARY_PART_DESC), g->name);
        const CatWithdrawn *nw = cat_withdrawn(group, c->key);   // no longer offered: the reason first, in full
        if (nw) {
            char plain[CAT_DESC];
            snprintf(plain, sizeof plain, "%s", c->desc);
            snprintf(c->desc, sizeof c->desc, "%s\n\n%s", menu_text(plib[i]->enabled ? nw->why_on : nw->why), plain);
        }
        snprintf(c->value, sizeof c->value, "%s", menu_text(plib[i]->enabled ? UI_MENU_ON : UI_MENU_OFF));
        snprintf(c->stored, sizeof c->stored, "b:%d", plib[i]->enabled ? 1 : 0);
        snprintf(c->def, sizeof c->def, "b:0");
        snprintf(c->version, sizeof c->version, "%s", parts[i].version);
        c->whole = i == whole;
        c->waits = (parts[i].waits & CAT_WAITS_QUEUED) != 0;
        snprintf(c->wait_version, sizeof c->wait_version, "%s", parts[i].wait_version);
        for (int k = 0; k < n && !c->held_by[0]; k++)
            if (k != i && plib[k]->enabled && includes(plib[k], plib[i])) snprintf(c->held_by, sizeof c->held_by, "%s", part_key(plib[k]));
    }
    g->setting_count = s->setting_count - sa;
}

// Library rows (parts of one entry share its group): the group's own row counts its parts.
static void count_parts(Set *s, const ModLibView *lib) {
    for (int i = 0; i < s->count; i++)
        for (int k = 0; k < lib->count; k++)
            if (lib->rows[k].installed && lib->rows[k].group[0] && !strcmp(lib->rows[k].group, s->rows[i].id) &&
                strcmp(lib->rows[k].id, s->rows[i].id))
                s->rows[i].parts++;
}

// What is needed of an entry in parts, found among this set's folds: their settings follow in the same order (build_group).
static void find_parts(Set *s) {
    for (int i = 0; i < s->count; i++)
        for (int d = 0; d < s->rows[i].need_count; d++) {
            CatDep *dep = &s->rows[i].needs[d];
            const CatSetting *part = NULL;
            for (int f = 0; f < s->fold_count && !part; f++) {
                if (strcmp(s->fold_id[f], dep->id)) continue;
                int k = 0;
                for (int j = 0; j < f; j++) k += s->fold_row[j] == s->fold_row[f];
                for (int c = 0; c < s->setting_count && !part; c++)
                    if (s->settings[c].row == s->fold_row[f] && !k--) part = &s->settings[c];
            }
            cat_dep_find_part(dep, s->rows, s->count, part);
        }
}

// 0 when there is nothing to show yet: the library's first look at the mods folder runs on its own thread, started by
// the first modlib_snapshot, which publishes the loading state at once and the folder's rows a few milliseconds later
// (then the index, over the network). A mods folder with no mods shows once the library is done loading.
// 0 too when there is no memory for what the mods need of each other. The worker tries again at its next tick.
static int build(Set *s, int log_now) {
    static char prio[ROMFS_MODS_MAX * 4][65];   // the worker's alone
    ModLibView *lib = &built_view->lib;
    ModSnapshot *snap = &built_view->snap;
    modlib_snapshot(lib);
    if (!lib->generation || (lib->state == MODLIB_LOADING && !lib->count)) return 0;
    mod_ui_snapshot_since(snap);
    int nprio = romfs_mods_priority(prio, (int)(sizeof prio / sizeof *prio));
    const char *lang = menu_lang();
    if (!lang || !*lang) lang = "en";
    s->count = s->setting_count = s->fold_count = 0;
    int over = 0;
    for (int i = 0; i < lib->count; i++) {
        if (!lib->rows[i].installed) continue;   // in the library, not on this PC: an Available row, after the others
        if (s->count == CAT_MODS_MAX) {
            if (!over++ && log_now) rt_log("mod catalog: more than %d mods; %s and later not shown", CAT_MODS_MAX, lib->rows[i].id);
            continue;
        }
        if (folded(&lib->rows[i])) {   // an entry in parts: one row, at its first part
            int first = 1;
            for (int k = 0; k < i && first; k++) first = !(folded(&lib->rows[k]) && !strcmp(lib->rows[k].group, lib->rows[i].group));
            if (first) build_group(s, lib, i, snap, lang, prio, nprio, log_now);
            continue;
        }
        build_row(s, &lib->rows[i], snap, lang, prio, nprio, log_now);
    }
    missing_ours = builtin_mods_missing();
    for (int i = 0; i < lib->count; i++) {
        const ModLibRow *a = &lib->rows[i];
        if (!a->in_library || !strcmp(a->author, MODLIB_EXAMPLES_AUTHOR)) continue;   // an example shows while it is installed, as any mod there
        for (int k = 0; k < s->count; k++)
            if (!(s->rows[k].flags & CAT_F_AVAILABLE) && !strcmp(s->rows[k].id, a->id)) s->rows[k].flags |= CAT_F_LISTED;
        if (a->installed) continue;
        int taken = 0;   // a mod folder of the same id keeps its row
        for (int k = 0; k < s->count; k++) taken |= !strcmp(s->rows[k].id, a->id);
        if (taken) continue;
        if (s->count == CAT_MODS_MAX) {
            if (!over++ && log_now) rt_log("mod catalog: more than %d mods; %s and later not shown", CAT_MODS_MAX, a->id);
            continue;
        }
        build_available(s, a, lang);
    }
    left_out = lib->hidden + over;
    s->list = lib->index_ok;
    find_parts(s);
    if (cat_deps_apply(s->rows, s->count) < 0) {   // depends / conflicts and the health they make
        static int told;   // the worker's alone
        if (!told++) rt_log("mod catalog: no memory to check what the mods need; the list stays as it was until there is");
        return 0;   // without it a mod whose needs are missing would look fine
    }
    count_parts(s, lib);
    for (int i = 0; i < s->count; i++) {   // the install order: 1 the oldest, ties share a place
        s->rows[i].added = 1;
        for (int k = 0; k < s->count; k++) s->rows[i].added += row_stamp[k] < row_stamp[i];
    }
    return 1;
}

// What the rows are made from, cheaply: when it changes, the rows are built again.
static uint64_t sources_generation(void) {
    modlib_snapshot(&seen_view->lib);
    mod_ui_snapshot_since(&seen_view->snap);
    const char *lang = menu_lang();
    return seen_view->lib.generation * 1000003u ^ seen_view->snap.generation * 7919u ^ (uint64_t)romfs_mods_generation() * 31u ^
           (uint64_t)mod_data_pages_version() * 15485863u ^
           fnv(lang ? lang : "", lang ? strlen(lang) : 0);
}

// Under lock: the list was asked for within WANTED_MS.
static int in_use(void) { return asked_ms && plat_now_ms() - asked_ms < WANTED_MS; }

static void worker(void *arg) {
    (void)arg;
    uint64_t last_gen = 0, last_ms = 0;
    int first = 1;
    int again = 0;   // a forced look found nothing to build yet
    int soon = 0, short_ticks = 50;   // the library's first look at the folder is under way: a matter of milliseconds, most often
    read_seen();
    for (;;) {
        plat_mutex_lock(&lock);
        if (in_use() || again) plat_cond_wait_ms(&wake, &lock, soon ? 20 : 500);
        while (!in_use() && !force && !seen_waits) plat_cond_wait(&wake, &lock);   // nothing to do: asleep until somebody asks
        again = 0;
        uint64_t now = plat_now_ms();
        int wanted = in_use(), forced = force, write = seen_waits;
        uint64_t seen_changes = changes;
        force = 0;
        plat_mutex_unlock(&lock);
        if (write) write_seen();
        soon = 0;
        if (!wanted && !forced) continue;
        uint64_t gen = sources_generation();
        const int clashes = menu_is_open() && cat_attention_poll();   // it may merge data tables, which play is not to pay for
        if (!forced && !clashes && gen == last_gen && now - last_ms < REBUILD_MS) continue;
        if (!build(work_set, first)) {   // the library hasn't looked yet, or no memory: again at the next tick, whatever asked for it
            last_ms = 0;
            soon = short_ticks > 0 && short_ticks--;
            plat_mutex_lock(&lock);
            force |= forced, again = forced;
            plat_mutex_unlock(&lock);
            continue;
        }
        if (first) {
            rt_log("mod catalog: %d rows, %d settings", work_set->count, work_set->setting_count);
            first = 0;
        }
        last_gen = gen, last_ms = now;
        plat_mutex_lock(&lock);
        Set *t = done_set;
        done_set = work_set, work_set = t;
        built_gen++;
        built_changes = seen_changes;
        plat_mutex_unlock(&lock);
    }
}

static int take(CatRow *rows, int *count, CatSetting *settings, int *setting_count) {
    int got = 0;
    plat_mutex_lock(&lock);
    int idle = !in_use();
    asked_ms = plat_now_ms();
    if (idle) plat_cond_signal(&wake);   // back in use: look now, not at the next tick
    if (done_set && built_gen != given_gen && built_changes == changes) {
        memcpy(rows, done_set->rows, (size_t)done_set->count * sizeof *rows);
        memcpy(settings, done_set->settings, (size_t)done_set->setting_count * sizeof *settings);
        *count = done_set->count, *setting_count = done_set->setting_count;
        memcpy(taken_fold_id, done_set->fold_id, sizeof taken_fold_id);
        memcpy(taken_fold_row, done_set->fold_row, sizeof taken_fold_row);
        taken_fold_count = done_set->fold_count;
        taken_list = done_set->list;
        mark_rows(rows, *count, settings, *setting_count);
        given_gen = built_gen;
        got = 1;
    }
    plat_mutex_unlock(&lock);
    return got;
}

// A folded row's parts as the library lists them (menu thread, on a press only).
static int parts_of(const char *group, const ModLibRow **out, int cap) {
    static ModLibView lib;
    modlib_snapshot(&lib);
    int n = 0;
    for (int i = 0; i < lib.count && n < cap; i++)
        if (folded(&lib.rows[i]) && !strcmp(lib.rows[i].group, group)) out[n++] = &lib.rows[i];
    return n;
}

static void changed(void) {
    plat_mutex_lock(&lock);
    changes++;
    force = 1;   // the next set says what the lists now hold
    plat_cond_signal(&wake);
    plat_mutex_unlock(&lock);
}

void cat_lists_changed(void) { changed(); }

int cat_folded_row(const char *mod_id) {
    int row = -1;
    if (!started || !mod_id) return -1;
    plat_mutex_lock(&lock);
    for (int i = 0; i < taken_fold_count && row < 0; i++)
        if (!strcmp(taken_fold_id[i], mod_id)) row = taken_fold_row[i];
    plat_mutex_unlock(&lock);
    return row;
}

static int set_part(int row, const char *part, int on) {
    const CatRow *r = cat_row(row);
    if (!r || !(r->flags & CAT_F_PARTS) || !part) return -1;
    if (on && cat_withdrawn(r->id, part)) return -1;   // a part we no longer offer: off only (mod_catalog_withdrawn.h)
    const ModLibRow *p[CAT_MODS_MAX];
    const int n = parts_of(r->id, p, CAT_MODS_MAX);
    for (int i = 0; i < n; i++)
        if (!strcmp(part_key(p[i]), part)) {
            rt_log("mod catalog: %s part %s %s", r->id, p[i]->id, on ? "on" : "off");
            if (!modlib_set_enabled(p[i]->id, on)) return -1;   // past the Lua limit, or not written
            changed();
            return 0;
        }
    return -1;
}

int cat_part_id(int row, const char *part, char *out, size_t cap) {
    const CatRow *r = cat_row(row);
    if (cap) out[0] = 0;
    if (!started || !r || !(r->flags & CAT_F_PARTS) || !part) return 0;
    const ModLibRow *p[CAT_MODS_MAX];
    const int n = parts_of(r->id, p, CAT_MODS_MAX);
    for (int i = 0; i < n; i++)
        if (!strcmp(part_key(p[i]), part)) return snprintf(out, cap, "%s", p[i]->id) < (int)cap;
    return 0;
}

// Which of an entry's parts go on with it: the one that holds all the others, else all; never a part we no longer offer
// (mod_catalog_withdrawn.h).
static int goes_on(const CatRow *row, const ModLibRow *const *p, int n, int i) {
    const int whole = whole_part(row->id, p, n);
    return (whole < 0 || i == whole) && !cat_withdrawn(row->id, part_key(p[i]));
}

static int set_on(const CatRow *row, int on) {
    if (row->flags & CAT_F_AVAILABLE) {   // turning on installs it (it arrives off); the library says how it went
        if (!on || (row->flags & CAT_F_MANUAL) || row->unmet[0]) return -1;
        rt_log("mod catalog: install %s", row->id);
        modlib_install(row->id);
        row_seen((int)(row - cat_row(0)));   // the player asked for it
        changed();
        return 0;
    }
    if (row->flags & CAT_F_PARTS) {   // off: every part
        const ModLibRow *p[CAT_MODS_MAX];
        const int n = parts_of(row->id, p, CAT_MODS_MAX);
        if (!n) return -1;
        if (on && row->on && row->again) {   // cat_again: only the parts whose library or files could not be made; the others stay as they are
            int asked = 0;
            char why[ROMFS_MOD_WHY];
            for (int k = 0; k < n; k++)
                if (p[k]->enabled && romfs_mods_unmet(p[k]->id, why, sizeof why) == ROMFS_MOD_UNBUILT) asked |= modlib_set_enabled(p[k]->id, 1);
            changed();
            return asked ? 0 : -1;
        }
        int refused = 0, i = 0, any = !on;
        for (int k = 0; k < n && !any; k++) any = goes_on(row, p, n, k);
        if (!any) return -1;   // only parts we no longer offer: none goes on (their rows say why)
        for (; i < n && !refused; i++)
            if (!on || goes_on(row, p, n, i))
                refused |= !modlib_set_enabled(p[i]->id, on);
        if (refused) {   // all of them or none: those that did switch go back
            while (i-- > 0)   // the reason stays for modlib_refusal: a switch that goes well leaves it
                if ((!on || goes_on(row, p, n, i)) && (p[i]->enabled != 0) != on) (void)modlib_set_enabled(p[i]->id, !on);
        }
        changed();   // also when refused: the next set shows what the lists hold
        return refused ? -1 : 0;
    }
    if (!(row->flags & (CAT_F_LUA | CAT_F_DATA))) return -1;   // nothing in the mods folder to switch
    // enabled.txt / romfs-enabled.txt; refused past the Lua limit, or when it could not be written (its message says so)
    if (!modlib_set_enabled(row->id, on)) return -1;
    changed();
    return 0;
}

void cat_at_quit(void) { write_seen(); }   // the worker may not get to it: the process is about to end

// A picture in a row's folder (cat_picture_path; rel passed the path rules there). Menu thread; a stat or two.
static int file(const CatRow *row, const char *rel, char *out, size_t cap) {
    const char *root = romfs_mods_dir();
    if (!root) return 0;
    const int n = snprintf(out, cap, "%s/%s/%s", root, row->id, rel);
    int64_t size = -1, mtime = 0;
    if (n < 0 || n >= (int)cap || plat_fs_kind(out) != PLAT_FS_FILE || !plat_file_stat(out, &size, &mtime) ||
        size <= 0 || size > (4 << 20)) {
        out[0] = 0;
        return 0;
    }
    return 1;
}

// A folded row's settings are its parts, in the order the folds list them (build_group).
static int part_setting(const char *mod_id) {
    int row = -1, k = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; mod_id && i < taken_fold_count && row < 0; i++)
        if (!strcmp(taken_fold_id[i], mod_id)) {
            row = taken_fold_row[i];
            for (int j = 0; j < i; j++) k += taken_fold_row[j] == row;   // its place among the parts of that row
        }
    plat_mutex_unlock(&lock);
    for (int i = 0, at = 0; row >= 0 && i < cat_setting_count(); i++)
        if (cat_setting(i)->row == row && at++ == k) return i;
    return -1;
}

// The mods in the Load order tab, the first one winning.
static int order(char (*ids)[CAT_ID], int cap) {
    static char all[ROMFS_MODS_MAX * 4][65];
    const int listed = romfs_mods_priority(all, (int)(sizeof all / sizeof *all));
    int n = 0;
    for (int i = 0; i < listed && n < cap; i++) {
        const CatRow *r = cat_row(cat_find(all[i]));
        // a mod with no game files has no place among those that have some (build_row's load_rank, which waits for the
        // next set)
        if (!r && cat_folded_row(all[i]) < 0) continue;
        if (r && (r->flags & CAT_F_NO_FILES)) continue;
        if (r && (r->flags & CAT_F_BUILTIN) && !(r->flags & CAT_F_LUA) && !builtin_mods_game_files(r->id)) continue;
        memcpy(ids[n++], all[i], CAT_ID);
    }
    return n;
}

static int set_order(const char (*ids)[CAT_ID], int n) {
    _Static_assert(CAT_ID == 65, "ids as romfs_mods.h has them");
    const int ok = romfs_mods_set_order(ids, n);
    if (ok > 0) changed();
    return ok;
}

// Whether the ones that were on at the start stand in another order now. The game reads it only then.
static int order_waits(void) {
    static char ids[ROMFS_MODS_MAX][CAT_ID];
    const int n = order(ids, ROMFS_MODS_MAX);
    int last = -1;
    for (int i = 0; i < n; i++) {
        const int at = romfs_mods_start_rank(ids[i]);
        if (at < 0) continue;
        if (at < last) return 1;
        last = at;
    }
    return 0;
}

// mod.json's page (any mod) or the one its script registered, as build_row takes them.
static int page_of(const CatRow *row, ModView *out) {
    if (mod_data_page(row->id, out) == 1) return 1;
    static ModSnapshot snap;   // the menu thread's own
    mod_ui_snapshot_since(&snap);
    const ModView *lua = lua_view(&snap, row->id);
    if (!lua || !lua->field_count) return 0;
    *out = *lua;
    return 1;
}

static const CatSource source = {take, set_on, set_part, file, row_seen, part_setting, order_waits, order, set_order, page_of};

void cat_source_install(void) {
    if (started) return;
    started = 1;
    done_set = calloc(1, sizeof *done_set);
    work_set = calloc(1, sizeof *work_set);
    built_view = calloc(1, sizeof *built_view);
    seen_view = calloc(1, sizeof *seen_view);
    part_rows = calloc(CAT_MODS_MAX, sizeof *part_rows);
    if (!done_set || !work_set || !built_view || !seen_view || !part_rows || !cat_source_use(&source)) {
        rt_log("mod catalog: out of memory; the list stays empty");
        free(done_set), free(work_set), free(built_view), free(seen_view), free(part_rows);
        done_set = work_set = NULL, built_view = seen_view = NULL, part_rows = NULL;
        return;
    }
    plat_cond_init(&wake);
    if (!plat_thread_spawn(worker, NULL, "mod catalog", PLAT_STACK_MIN)) {
        rt_log("mod catalog: its thread could not start; the list stays empty");
        cat_source_use(NULL);
    }
}
