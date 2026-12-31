// Settings pages declared in data mods' mod.json (runtime/mod_data_pages.h, docs/mod-settings.md).
#include "mod_data_pages.h"
#include "mod_page.h"
#include "platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void rt_fatal(const char *fmt, ...) __attribute__((format(printf, 1, 2), noreturn));
#ifndef XCX_MOD_PAGES_TESTING
const char *romfs_mods_dir(void);
#endif

typedef struct {
    char folder[65];
    int state;             // 1 a page, 0 none, -1 refused
    uint64_t hash;         // of mod.json as last read (0: none)
    int64_t size, mtime;   // mod.json's plat_file_stat at that read (size -1: not read yet)
    uint64_t checked;      // plat_now_ms() of the last look
    uint64_t set_ms;       // plat_now_ms() of a change not saved yet (0: all saved)
    ModView *view;         // on the heap while state is not 0, else NULL
} Entry;
static PlatMutex lock = PLAT_MUTEX_INIT;
static Entry *entries[MOD_DATA_PAGES];   // mods looked at, with a page or not (a Lua mod asks about its own too)
static int count, full_said;
#define SLOTS (2 * MOD_DATA_PAGES)      // a power of two, at most half full
static uint16_t slots[SLOTS];           // entries by folder: index + 1, 0 empty (a mod's code may read a value each frame)
_Static_assert(!(SLOTS & (SLOTS - 1)) && MOD_DATA_PAGES < 65536, "slot_of masks; a slot holds index + 1");
static volatile int unsaved;   // some entry has set_ms (read without the lock by mod_data_pages_flush)
static char root[1024];

// Tests only, before any other call (no other thread uses the pages then).
void mod_data_pages_root(const char *mods_dir) {
    plat_mutex_lock(&lock);
    snprintf(root, sizeof root, "%s", mods_dir ? mods_dir : "");
    for (int i = 0; i < count; i++) {
        free(entries[i]->view);
        free(entries[i]);
    }
    count = 0;
    memset(slots, 0, sizeof slots);
    plat_mutex_unlock(&lock);
}
static const char *mods_dir(void) {
    if (root[0]) return root;
#ifndef XCX_MOD_PAGES_TESTING
    return romfs_mods_dir();
#else
    return NULL;
#endif
}
// A folder name as the mods folder allows ids: no path can leave it.
static int folder_ok(const char *s) {
    size_t n = s ? strlen(s) : 0;
    if (!n || n > 64 || s[0] < 'a' || s[0] > 'z') return 0;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || (s[i] && strchr("._-", s[i])))) return 0;
    return 1;
}
static void settings_dir_once(void) {
    static int done;
    if (done) return;
    done = 1;
    char dir[4096];
    if (!plat_exe_path(dir, sizeof dir)) return;
    char *s = strrchr(dir, '/'), *b = strrchr(dir, '\\');
    if (b && (!s || b > s)) s = b;
    if (s && (size_t)(s - dir) + sizeof "mod-settings" < sizeof dir) {
        memcpy(s + 1, "mod-settings", sizeof "mod-settings");
        mod_settings_directory(dir);   // kept when mod_ui_reset set it already
    }
}
static uint64_t fnv(const uint8_t *p, uint64_t n) {
    uint64_t h = 1469598103934665603ull;
    for (uint64_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h | 1;   // never 0 (0: no file)
}

static uint32_t pages_version;
uint32_t mod_data_pages_version(void) { return __atomic_load_n(&pages_version, __ATOMIC_ACQUIRE); }
static void changed(void) { __atomic_add_fetch(&pages_version, 1, __ATOMIC_RELEASE); }   // with the lock held: readers wait on it

// The entry's page set aside, for one that is refused (diagnostic, status) or, with state 0, for none.
static void no_page(Entry *e, int state, const char *diagnostic) {
    if (e->state == 1) mod_ui_text_set(e->folder, NULL);   // only texts this page set (a Lua page keeps its own)
    free(e->view);
    e->view = NULL;
    e->state = state;
    if (!state) return;
    e->view = calloc(1, sizeof *e->view);
    if (!e->view) rt_fatal("mod pages: out of memory");
    snprintf(e->view->id, sizeof e->view->id, "%s", e->folder);
    snprintf(e->view->diagnostic, sizeof e->view->diagnostic, "%s", diagnostic);
    e->view->status = MOD_INCOMPATIBLE;
}

// Reads mods/<folder>/mod.json again when its size or last write changed; the entry keeps what it had when the
// contents are the same.
static void load(Entry *e) {
    e->checked = plat_now_ms();
    const char *dir = mods_dir();
    char path[1300];
    uint64_t size = 0;
    uint8_t *text = NULL;
    int64_t fsize = 0, fmtime = 0;
    int named = dir && snprintf(path, sizeof path, "%s/%s/mod.json", dir, e->folder) < (int)sizeof path;
    int there = named && plat_file_stat(path, &fsize, &fmtime);
    if (!there) fsize = fmtime = 0;
    if (fsize == e->size && fmtime == e->mtime) return;
    e->size = fsize, e->mtime = fmtime;
    if (there) text = plat_file_read(path, &size);
    if (there && !text) e->size = -1;   // there but not readable now (a share lock, half written): read again next look
    uint64_t h = text ? fnv(text, size) : there ? 1 : 0;
    if (h == e->hash) { free(text); return; }
    e->hash = h;
    changed();
    if (!text) {
        // there: shown as refused until it can be read: its page and @setting: values would be guesses
        no_page(e, there ? -1 : 0, "mod.json can't be read");
        return;
    }
    settings_dir_once();
    ModView *v = calloc(1, sizeof *v);
    if (!v) rt_fatal("mod pages: out of memory");
    snprintf(v->id, sizeof v->id, "%s", e->folder);
    snprintf(v->name, sizeof v->name, "%s", e->folder);
    v->status = MOD_LOADED;
    ModPageText *t = NULL;
    char err[300] = "";
    int r = mod_page_from_json((const char *)text, (size_t)size, v, &t, err, sizeof err);
    free(text);
    if (r == 1) {
        mod_settings_load(v);
        char line[257];
        mod_settings_load_line(v, line, sizeof line);
        if (line[0]) rt_log("mods: %s: %s", e->folder, line);   // values back at their defaults
        for (int i = 0; i < v->field_count; i++) {
            ModField *f = &v->fields[i];
            f->start_value = f->value;
            // A page read again in the same run: a next-start field keeps the value it started with.
            for (int k = 0; e->state == 1 && k < e->view->field_count; k++) {
                const ModField *o = &e->view->fields[k];
                if (!strcmp(o->id, f->id) && o->type == f->type && o->option_count == f->option_count &&
                    o->start_value >= f->minimum && o->start_value <= f->maximum) f->start_value = o->start_value;
            }
        }
        free(e->view);
        e->view = v;
        v = NULL;
        e->state = 1;
        mod_ui_text_set(e->folder, t);
    } else {
        mod_page_text_free(t);
        if (r < 0) rt_log("mods: %s/mod.json: settings page refused: %s", e->folder, err);
        no_page(e, r < 0 ? -1 : 0, err);
    }
    free(v);
}

// The folder's entry (made and read on first use), NULL when the folder is no mod id or all entries are taken.
static Entry *entry(const char *folder) {
    if (!folder_ok(folder)) return NULL;
    size_t slot = fnv((const uint8_t *)folder, strlen(folder)) & (SLOTS - 1);
    for (; slots[slot]; slot = (slot + 1) & (SLOTS - 1))
        if (!strcmp(entries[slots[slot] - 1]->folder, folder)) return entries[slots[slot] - 1];
    if (count >= MOD_DATA_PAGES) {
        if (!full_said) rt_log("mods: %s: more than %d mods looked at for a settings page; this one's is left out", folder, MOD_DATA_PAGES);
        full_said = 1;
        return NULL;
    }
    Entry *e = calloc(1, sizeof *e);
    if (!e) rt_fatal("mod pages: out of memory");
    snprintf(e->folder, sizeof e->folder, "%s", folder);
    e->size = -1;
    entries[count++] = e;
    slots[slot] = (uint16_t)count;
    load(e);
    return e;
}

// Writes the entry's values (a copy, outside the lock: the Lua thread's reads don't wait on the disk). Called with the
// lock held; returns with it held.
static void save(Entry *e) {
    e->set_ms = 0;
    ModView *v = malloc(sizeof *v);
    if (!v) rt_fatal("mod pages: out of memory");
    *v = *e->view;
    uint64_t hash = e->hash;
    plat_mutex_unlock(&lock);
    mod_settings_save(v);
    plat_mutex_lock(&lock);
    if (e->hash == hash && e->state == 1) {   // still the page that was saved: keep how the write went
        e->view->persistence_dirty = v->persistence_dirty;
        e->view->stored_unread = v->stored_unread;
        memcpy(e->view->save_note, v->save_note, sizeof v->save_note);
        e->view->note_kind = v->note_kind, e->view->note_count = v->note_count;
    }
    free(v);
}

int mod_data_page(const char *folder, ModView *out) {
    plat_mutex_lock(&lock);
    Entry *e = entry(folder);
    uint64_t now = plat_now_ms();
    if (e && e->state == 1 && e->set_ms && now - e->set_ms >= 1000) save(e);   // a change the Mods tab never finished
    if (e && now - e->checked >= 1000) load(e);
    int r = e ? e->state : 0;
    if (e && r && out) *out = *e->view;
    plat_mutex_unlock(&lock);
    return r;
}

void mod_data_pages_flush(void) {
    if (!unsaved) return;
    plat_mutex_lock(&lock);
    unsaved = 0;
    for (int i = 0; i < count; i++)
        if (entries[i]->state == 1 && entries[i]->set_ms) save(entries[i]);
    plat_mutex_unlock(&lock);
}

void mod_data_pages_reread(void) {
    plat_mutex_lock(&lock);
    for (int i = 0; i < count; i++) {
        Entry *e = entries[i];
        if (e->state != 1 || e->set_ms) continue;   // set_ms: the player's own change since, saved in a moment
        e->size = -1, e->hash = 2;   // as if its mod.json had changed (a real hash is odd, and 0 is no file)
        load(e);
    }
    plat_mutex_unlock(&lock);
}

int mod_data_page_declared(const char *folder) {
    plat_mutex_lock(&lock);
    Entry *e = entry(folder);
    int r = e && e->state;
    plat_mutex_unlock(&lock);
    return r;
}

int mod_data_page_set(const char *folder, const char *field, int value, int done) {
    int ok = 0;
    plat_mutex_lock(&lock);
    Entry *e = entry(folder);
    for (int i = 0; e && e->state == 1 && field && i < e->view->field_count; i++) {
        ModField *f = &e->view->fields[i];
        if (strcmp(f->id, field) || value < f->minimum || value > f->maximum) continue;
        if (f->value != value || e->view->persistence_dirty) {
            f->value = value;
            changed();
            e->set_ms = plat_now_ms();   // the fallback save waits a second after the last change
            unsaved = 1;
        }
        if (done && e->set_ms) save(e);
        ok = 1;
        break;
    }
    plat_mutex_unlock(&lock);
    return ok;
}

int mod_data_page_value(const char *folder, const char *field, int *type, int *value, char *option, size_t cap) {
    int ok = 0;
    plat_mutex_lock(&lock);
    Entry *e = entry(folder);
    for (int i = 0; e && e->state == 1 && field && i < e->view->field_count && !ok; i++) {
        const ModField *f = &e->view->fields[i];
        if (strcmp(f->id, field)) continue;
        int v = f->next_start ? f->start_value : f->value;
        if (type) *type = f->type;
        if (value) *value = v;
        if (option && cap) snprintf(option, cap, "%s", f->type == MOD_ENUM ? f->options[v].id : "");
        ok = 1;
    }
    plat_mutex_unlock(&lock);
    return ok;
}

#ifndef XCX_MOD_PAGES_TESTING
#include "mod_state.h"
#include "mod_variants.h"
#include "mod_was.h"
#include "ui_text.h"
// The words of a page's note about its stored settings (mod_settings.h), a Lua page's too.
static const char *note_text(int note) {
    static const UiTextId ids[MOD_NOTE_COUNT] = {
        [MOD_NOTE_SAVED] = UI_MODS_SETTINGS_SAVED,
        [MOD_NOTE_SAVED_COPY] = UI_MODS_SETTINGS_SAVED_COPY,
        [MOD_NOTE_FAILED] = UI_MODS_SETTINGS_SAVE_FAILED,
        [MOD_NOTE_NO_PLACE] = UI_MODS_SETTINGS_NO_PLACE,
        [MOD_NOTE_UNFIT] = UI_MODS_SETTINGS_UNFIT,
        [MOD_NOTE_UNREADABLE] = UI_MODS_SETTINGS_UNREADABLE,
        [MOD_NOTE_REJECTED] = UI_MODS_SETTINGS_REJECTED,
    };
    return menu_text(ids[note]);
}
#endif
// The Lua runtime's view of mod.json pages (mod_page_hooks), mod.json's "@setting:" options (mod_state_option), and what
// the game reads at the start from a page: its variants and "@setting:" table values.
void mod_data_pages_install(void) {
    mod_page_hooks(mod_data_page_declared, mod_data_page_value);
#ifndef XCX_MOD_PAGES_TESTING
    mod_settings_texts(note_text);
    mod_was_install();   // before the first page is read
    mod_state_setting_source(mod_data_page_value);
    mod_state_page_source(mod_data_page);   // variants and "@setting:" table values (mod_state.c)
#endif
}
