// Profiles of the mod catalog (mod_catalog_profiles.h): the profile file, the player's profiles, the diff against the rows,
// apply, the canonical text and the set code.
#include "mod_catalog_profiles.h"
#include "mod_carry.h"
#include "mod_catalog_deps.h"
#include "mod_catalog_source.h"
#include "mod_catalog_text.h"
#include "mod_library.h"
#include "mod_settings.h"
#include "sha256.h"
#include "ui_plural.h"
#include "platform/platform.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#define JSON_MAX (256u * 1024)   // cat_json_parse refuses a bigger file

// ---- a growing string
typedef struct { char *p; size_t n, cap; int oom; } Buf;
static void put(Buf *b, const char *s, size_t n) {
    if (b->oom) return;
    if (b->n + n + 1 > b->cap) {
        size_t cap = (b->n + n + 1) * 2 + 64;
        char *p = realloc(b->p, cap);
        if (!p) { b->oom = 1; return; }
        b->p = p, b->cap = cap;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = 0;
}
static void puts_(Buf *b, const char *s) { put(b, s, strlen(s)); }
static void putf(Buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void putf(Buf *b, const char *fmt, ...) {
    char t[256];
    va_list a;
    va_start(a, fmt);
    vsnprintf(t, sizeof t, fmt, a);
    va_end(a);
    puts_(b, t);
}
static char *take(Buf *b) {
    if (b->oom) { free(b->p); return NULL; }
    if (!b->p) put(b, "", 0);
    return b->p;
}

static void put_quoted(Buf *b, const char *s) {
    put(b, "\"", 1);
    for (; *s; s++) {
        const unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') put(b, "\\", 1), put(b, s, 1);
        else if (c == '\n') puts_(b, "\\n");
        else if (c < 0x20) putf(b, "\\u%04x", c);
        else put(b, s, 1);
    }
    put(b, "\"", 1);
}
// ---- a profile in memory
void cat_profile_free(CatProfile *p) {
    free(p->mods);
    free(p->settings);
    free(p->order);
    for (int i = 0; i < p->file_count; i++) free(p->files[i].text);
    free(p->files);
    memset(p, 0, sizeof *p);
}
static int grow(void **items, int *cap, int count, size_t size) {
    if (count < *cap) return 1;
    int n = *cap ? *cap * 2 : 16;
    void *x = realloc(*items, (size_t)n * size);
    if (!x) return 0;
    *items = x, *cap = n;
    return 1;
}
static const CatProfileMod *mod_of(const CatProfile *p, const char *id) {
    for (int i = 0; i < p->mod_count; i++)
        if (!strcmp(p->mods[i].id, id)) return &p->mods[i];
    return NULL;
}
int cat_profile_add_mod(CatProfile *p, const char *id, const char *version, int on) {
    if (!id || !id[0] || strlen(id) >= CAT_ID || mod_of(p, id) || p->mod_count >= CAT_MODS_MAX * 2) return -1;
    if (!grow((void **)&p->mods, &p->mod_cap, p->mod_count, sizeof *p->mods)) return -1;
    CatProfileMod *m = &p->mods[p->mod_count];
    memset(m, 0, sizeof *m);
    cat_text_copy(m->id, sizeof m->id, id);
    cat_text_copy(m->version, sizeof m->version, version);
    m->on = !!on;
    m->first_setting = p->setting_count;
    return p->mod_count++;
}
int cat_profile_add_setting(CatProfile *p, const char *key, const char *value) {
    if (!p->mod_count || !key || !key[0] || strlen(key) >= CAT_ID || !value || strlen(value) >= CAT_NAME) return 0;
    CatProfileMod *m = &p->mods[p->mod_count - 1];
    // A profile from before the mod had a folder names its xcx.ini setting: kept under the name it has now. All of
    // those fields are choices, which are stored as "e:<option>".
    char field[CAT_ID], option[CAT_NAME - 2], stored[CAT_NAME];
    const int old = mod_carry_setting(m->id, key, value, field, sizeof field, option, sizeof option);
    if (!old) return 1;
    if (old > 0) snprintf(stored, sizeof stored, "e:%s", option), key = field, value = stored;
    for (int i = 0; i < m->setting_count; i++)
        if (!strcmp(p->settings[m->first_setting + i].key, key)) return old > 0;
    if (m->setting_count >= CATP_SETTINGS_MAX) return 0;
    if (!grow((void **)&p->settings, &p->setting_cap, p->setting_count, sizeof *p->settings)) return 0;
    CatProfileSetting *s = &p->settings[p->setting_count++];
    memset(s, 0, sizeof *s);
    cat_text_copy(s->key, sizeof s->key, key);
    cat_text_copy(s->value, sizeof s->value, value);
    m->setting_count++;
    return 1;
}
static const char *value_in(const CatProfile *p, const CatProfileMod *m, const char *key) {
    for (int i = 0; i < m->setting_count; i++)
        if (!strcmp(p->settings[m->first_setting + i].key, key)) return p->settings[m->first_setting + i].value;
    return NULL;
}
int cat_profile_add_order(CatProfile *p, const char *id) {
    if (!id || !id[0] || strlen(id) >= CAT_ID || p->order_count >= CAT_MODS_MAX * 2) return 0;
    for (int i = 0; i < p->order_count; i++)
        if (!strcmp(p->order[i], id)) return 1;
    if (!grow((void **)&p->order, &p->order_cap, p->order_count, sizeof *p->order)) return 0;
    memset(p->order[p->order_count], 0, sizeof *p->order);
    cat_text_copy(p->order[p->order_count++], sizeof *p->order, id);
    return 1;
}

static const CatProfileFile *file_in(const CatProfile *p, const char *id) {
    for (int i = 0; i < p->file_count; i++)
        if (!strcmp(p->files[i].id, id)) return &p->files[i];
    return NULL;
}
static int add_file(CatProfile *p, const char *id, const char *text) {
    if (!id[0] || strlen(id) >= CAT_ID || (text && strlen(text) > MOD_SETTINGS_BYTES)) return 0;
    if (file_in(p, id)) return 1;
    if (!grow((void **)&p->files, &p->file_cap, p->file_count, sizeof *p->files)) return 0;
    CatProfileFile *f = &p->files[p->file_count];
    memset(f, 0, sizeof *f);
    cat_text_copy(f->id, sizeof f->id, id);
    if (text) {
        const size_t n = strlen(text) + 1;
        if (!(f->text = malloc(n))) return 0;
        memcpy(f->text, text, n);
    }
    p->file_count++;
    return 1;
}
static int copy_of(void *to, int *count, int *cap, const void *from, int n, size_t size) {
    void *x = n ? malloc((size_t)n * size) : NULL;
    if (n && !x) return 0;
    if (n) memcpy(x, from, (size_t)n * size);
    memcpy(to, &x, sizeof x);
    *count = *cap = n;
    return 1;
}
int cat_profile_copy(const CatProfile *p, CatProfile *out) {
    memset(out, 0, sizeof *out);
    memcpy(out->id, p->id, sizeof out->id), memcpy(out->name, p->name, sizeof out->name);
    memcpy(out->note, p->note, sizeof out->note), memcpy(out->saved, p->saved, sizeof out->saved);
    int ok = copy_of(&out->mods, &out->mod_count, &out->mod_cap, p->mods, p->mod_count, sizeof *p->mods) &&
             copy_of(&out->settings, &out->setting_count, &out->setting_cap, p->settings, p->setting_count, sizeof *p->settings) &&
             copy_of(&out->order, &out->order_count, &out->order_cap, p->order, p->order_count, sizeof *p->order);
    for (int i = 0; ok && i < p->file_count; i++) ok = add_file(out, p->files[i].id, p->files[i].text);
    if (!ok) cat_profile_free(out);
    return ok;
}

// p with its settings under the names their mods have for them now (mod_settings_today), for the diff and the apply: 1 with
// a copy in *out, 0 out of memory. cat_profile_free after.
static void add_today(void *ctx, const char *key, const char *value) { cat_profile_add_setting(ctx, key, value); }
static int with_names_of_today(const CatProfile *p, CatProfile *out) {
    memset(out, 0, sizeof *out);
    cat_text_copy(out->id, sizeof out->id, p->id);
    cat_text_copy(out->name, sizeof out->name, p->name);
    cat_text_copy(out->note, sizeof out->note, p->note);
    cat_text_copy(out->saved, sizeof out->saved, p->saved);
    ModView *page = malloc(sizeof *page);
    ModStoredValue *v = malloc(((size_t)p->setting_count + 1) * sizeof *v);
    int ok = page && v;
    for (int i = 0; ok && i < p->mod_count; i++) {
        const CatProfileMod *m = &p->mods[i];
        if (cat_profile_add_mod(out, m->id, m->version, m->on) < 0) { ok = 0; break; }
        for (int s = 0; s < m->setting_count; s++)
            v[s] = (ModStoredValue){p->settings[m->first_setting + s].key, p->settings[m->first_setting + s].value};
        if (m->setting_count && cat_page(cat_find_installed(m->id), page)) mod_settings_today(page, v, m->setting_count, add_today, out);
        else
            for (int s = 0; s < m->setting_count; s++) add_today(out, v[s].key, v[s].value);
    }
    for (int i = 0; ok && i < p->order_count; i++) ok = cat_profile_add_order(out, p->order[i]);
    for (int i = 0; ok && i < p->file_count; i++) ok = add_file(out, p->files[i].id, p->files[i].text);
    free(page);
    free(v);
    if (!ok) cat_profile_free(out);
    return ok;
}

static int has_page(int row) {
    for (int s = 0; s < cat_setting_count(); s++)
        if (cat_setting(s)->row == row) return 1;
    return 0;
}
// A script mod that has not run in this start: its script gives the page, so its settings are only known by their file.
static int starts_later(int row) {
    const CatRow *r = cat_row(row);
    return (r->flags & CAT_F_LUA) && !(r->flags & CAT_F_AVAILABLE) && !has_page(row) && mod_ui_status(r->id) != MOD_LOADED;
}
static void add_stored(void *ctx, const char *key, const char *value) { cat_profile_add_setting(ctx, key, value); }
int cat_profile_waiting(int row, CatProfile *out) {
    memset(out, 0, sizeof *out);
    return cat_row(row)->on && starts_later(row) && cat_profile_add_mod(out, cat_row(row)->id, "", 1) == 0 &&
           mod_settings_stored(cat_row(row)->id, add_stored, out) > 0;
}
static int file_flags(int row) { return !(cat_row(row)->flags & CAT_F_PARTS); }   // a folded row's settings are its parts
// The page of row that is in memory, which the game or the mod's script saves: 1, 0 none (a stopped script's isn't saved any more).
// *page is only filled when the source gives it.
static int live_page(int row, ModView *page) {
    page->field_count = 0;
    return cat_page(row, page) ? page->status == MOD_LOADED : has_page(row);
}
static void field_value(const ModField *x, char out[CAT_NAME]) {   // as a settings file has it
    if (x->type == MOD_ENUM) snprintf(out, CAT_NAME, "e:%s", x->options[x->value].id);
    else snprintf(out, CAT_NAME, "%c:%d", x->type == MOD_BOOL ? 'b' : 'i', x->value);
}
// The page of row for value_now, no fields when it has none.
static void page_now(int row, ModView *page) {
    if (!file_flags(row) || !has_page(row) || !cat_page(row, page)) page->field_count = 0;
}
// A setting as its page has it: the catalog's own copy (stored) can be some seconds behind.
static const char *value_now(const ModView *page, const CatSetting *c, char buf[CAT_NAME]) {
    for (int i = 0; i < page->field_count; i++)
        if (!strcmp(page->fields[i].id, c->key)) return field_value(&page->fields[i], buf), buf;
    return c->stored;
}
// What the page of row in memory is to have when f is its settings file, as the only mod of an empty *out: 1, 0 there is no
// such page and the file is all, -1 out of memory.
static int page_from_file(int row, const CatProfileFile *f, CatProfile *out) {
    memset(out, 0, sizeof *out);
    ModView *page = calloc(1, sizeof *page);
    if (!page) return -1;
    int got = live_page(row, page);
    if (got && cat_profile_add_mod(out, f->id, "", 1) < 0) got = -1;
    if (got > 0 && page->field_count) {
        mod_settings_page_from(page, f->text);
        for (int i = 0; got > 0 && i < page->field_count; i++) {
            const ModField *x = &page->fields[i];
            char value[CAT_NAME];
            field_value(x, value);
            if (!cat_profile_add_setting(out, x->id, value)) got = -1;
        }
    } else if (got > 0 && f->text) mod_settings_values_in(f->text, add_stored, out);
    free(page);
    if (got < 0) cat_profile_free(out);
    return got;
}
// Whether the settings file is, byte for byte, as f has it.
static int same_as_file(const CatProfileFile *f) {
    char text[MOD_SETTINGS_BYTES + 1];
    size_t n;
    const int there = mod_settings_file_read(f->id, text, &n);
    return f->text ? there == 1 && strlen(f->text) == n && !memcmp(f->text, text, n) : !there;
}
// The values in the settings file of mod id, as the only mod of an empty *out; none without a readable file.
static const CatProfileMod *stored_of(const char *id, CatProfile *out) {
    memset(out, 0, sizeof *out);
    if (cat_profile_add_mod(out, id, "", 1) < 0) return NULL;
    mod_settings_stored(id, add_stored, out);
    return &out->mods[0];
}

int cat_profile_from_rows(CatProfile *p, const char *name) {
    memset(p, 0, sizeof *p);
    cat_text_copy(p->name, sizeof p->name, name);
    for (int i = 0; i < cat_count(); i++) {
        const CatRow *r = cat_row(i);
        if (!r->on) continue;
        if (cat_profile_add_mod(p, r->id, r->version, 1) < 0) goto fail;
        static ModView page;
        char buf[CAT_NAME];
        page_now(i, &page);
        for (int s = 0; s < cat_setting_count(); s++) {
            const CatSetting *c = cat_setting(s);
            if (c->row == i && c->stored[0] && !cat_profile_add_setting(p, c->key, value_now(&page, c, buf))) goto fail;
        }
        if (starts_later(i)) mod_settings_stored(r->id, add_stored, p);   // a line that is no setting is left out
    }
    static char ids[CAT_MODS_MAX][CAT_ID];
    const int n = cat_load_order(ids, CAT_MODS_MAX);
    for (int i = 0; i < n; i++)
        if (!cat_profile_add_order(p, ids[i])) goto fail;
    return 1;
fail:
    cat_profile_free(p);
    return 0;
}

// ---- the file
int cat_profile_parse(const char *json, size_t len, CatProfile *out, char *err, size_t cap) {
    memset(out, 0, sizeof *out);
    CatJson *root = cat_json_parse(json, len, err, cap);
    if (!root) return 0;
    const char *why = NULL;
    const CatJson *format = cat_json_get(root, "format"), *mods = cat_json_get(root, "mods"),
                 *order = cat_json_get(root, "order"), *files = cat_json_get(root, "files");
    if (!format || format->type != CATJ_NUMBER) why = "no \"format\" number";
    else if ((int)format->num != CATP_FORMAT) why = "a format this build does not read";
    else if (!mods || mods->type != CATJ_ARRAY) why = "no \"mods\" list";
    cat_json_string(root, "id", out->id, sizeof out->id);
    cat_json_string(root, "name", out->name, sizeof out->name);
    cat_json_string(root, "note", out->note, sizeof out->note);
    cat_json_string(root, "saved", out->saved, sizeof out->saved);
    for (const CatJson *e = why ? NULL : mods->child; e && !why; e = e->next) {
        const CatJson *id = cat_json_get(e, "id"), *on = cat_json_get(e, "on"), *set = cat_json_get(e, "settings");
        char version[CAT_VERSION];
        cat_json_string(e, "version", version, sizeof version);
        if (!id || id->type != CATJ_STRING || !id->str[0] || strlen(id->str) >= CAT_ID) why = "a mod with no usable \"id\"";
        else if (!on || on->type != CATJ_BOOL) why = "a mod with no \"on\": true or false";
        else if (cat_profile_add_mod(out, id->str, version, (int)on->num) < 0) why = "a mod listed twice, or too many mods";
        else if (set && set->type != CATJ_OBJECT) why = "\"settings\" is not an object";
        for (const CatJson *s = why || !set ? NULL : set->child; s && !why; s = s->next)
            if (s->type != CATJ_STRING || !cat_profile_add_setting(out, s->key, s->str))
                why = "a setting that is not a short string, or too many of one mod";
    }
    if (!why && order && order->type != CATJ_ARRAY) why = "\"order\" is not a list";
    for (const CatJson *e = why || !order ? NULL : order->child; e && !why; e = e->next)
        if (e->type != CATJ_STRING || !cat_profile_add_order(out, e->str)) why = "a mod in \"order\" with no usable id";
    for (const CatJson *e = why || !files ? NULL : files->child; e && !why; e = e->next) {   // {"id": ..., "text": ...}, no text: no file
        const CatJson *id = cat_json_get(e, "id"), *text = cat_json_get(e, "text");
        if (!id || id->type != CATJ_STRING || (text && text->type != CATJ_STRING) || !add_file(out, id->str, text ? text->str : NULL))
            why = "a settings file that can't be used";
    }
    cat_json_free(root);
    if (why) {
        if (err && cap) snprintf(err, cap, "%s", why);
        cat_profile_free(out);
        return 0;
    }
    return 1;
}
char *cat_profile_write(const CatProfile *p) {
    Buf b = {0};
    putf(&b, "{\n  \"format\": %d,\n  \"id\": ", CATP_FORMAT);
    put_quoted(&b, p->id);
    puts_(&b, ",\n  \"name\": ");
    put_quoted(&b, p->name);
    puts_(&b, ",\n  \"note\": ");
    put_quoted(&b, p->note);
    puts_(&b, ",\n  \"saved\": ");
    put_quoted(&b, p->saved);
    puts_(&b, ",\n  \"mods\": [");
    for (int i = 0; i < p->mod_count; i++) {
        const CatProfileMod *m = &p->mods[i];
        puts_(&b, i ? ",\n    { \"id\": " : "\n    { \"id\": ");
        put_quoted(&b, m->id);
        if (m->version[0]) puts_(&b, ", \"version\": "), put_quoted(&b, m->version);
        putf(&b, ", \"on\": %s", m->on ? "true" : "false");
        if (m->setting_count) {
            puts_(&b, ", \"settings\": { ");
            for (int s = 0; s < m->setting_count; s++) {
                if (s) puts_(&b, ", ");
                put_quoted(&b, p->settings[m->first_setting + s].key);
                puts_(&b, ": ");
                put_quoted(&b, p->settings[m->first_setting + s].value);
            }
            puts_(&b, " }");
        }
        puts_(&b, " }");
    }
    puts_(&b, "\n  ]");
    for (int i = 0; i < p->order_count; i++) puts_(&b, i ? ", " : ",\n  \"order\": ["), put_quoted(&b, p->order[i]);
    if (p->order_count) puts_(&b, "]");
    for (int i = 0; i < p->file_count; i++) {
        puts_(&b, i ? ",\n    { \"id\": " : ",\n  \"files\": [\n    { \"id\": ");
        put_quoted(&b, p->files[i].id);
        if (p->files[i].text) puts_(&b, ", \"text\": "), put_quoted(&b, p->files[i].text);
        puts_(&b, " }");
    }
    puts_(&b, p->file_count ? "\n  ]\n}\n" : "\n}\n");
    return take(&b);
}

// ---- the list
static CatProfile g_profiles[CATP_MAX + 1];   // and the rolling one
static int g_profile_count;
static char g_profile_dir[1024];

void cat_profiles_directory(const char *dir) { cat_text_copy(g_profile_dir, sizeof g_profile_dir, dir); }

static const char *directory(void) {
    if (!g_profile_dir[0]) {
        char exe[900];
        if (plat_exe_path(exe, sizeof exe)) {
            char *cut = exe + strlen(exe);
            while (cut > exe && cut[-1] != '/' && cut[-1] != '\\') cut--;
            *cut = 0;
            snprintf(g_profile_dir, sizeof g_profile_dir, "%smod-profiles", exe);
        }
    }
    return g_profile_dir;
}
// A profile's file; 0 when the id is not one we write (it would leave the folder).
static int file_of(const char *id, char *out, size_t cap) {
    if (!id[0] || id[0] == '.' || strpbrk(id, "/\\:")) return 0;
    return snprintf(out, cap, "%s/%s.json", directory(), id) < (int)cap;
}
// The player's own profiles, without the rolling one.
static int own_count(void) { return g_profile_count - (cat_profile_find(CATP_BEFORE_ID) >= 0); }
static int read_one(const char *name, void *ctx) {
    char id[CAT_ID], path[1200], err[128];
    size_t n = strlen(name);
    if (n <= 5 || n - 5 >= sizeof id) return 1;
    memcpy(id, name, n - 5);
    id[n - 5] = 0;
    const int rolling = !strcmp(id, CATP_BEFORE_ID);
    if (rolling != (ctx != NULL) || !file_of(id, path, sizeof path)) return 1;
    if (!rolling && own_count() >= CATP_MAX) {
        rt_log("[catalog] more than %d profiles: %s is not listed\n", CATP_MAX, name);
        return 1;
    }
    uint64_t size = 0;
    uint8_t *data = plat_file_read(path, &size);
    CatProfile *p = &g_profiles[g_profile_count];
    if (data && cat_profile_parse((const char *)data, (size_t)size, p, err, sizeof err)) {
        cat_text_copy(p->id, sizeof p->id, id);   // the file's name is the id: it is what save and delete write
        if (!p->name[0]) cat_text_copy(p->name, sizeof p->name, id);
        g_profile_count++;
    } else {
        rt_log("[catalog] profile %s not read: %s\n", name, data ? err : "the file is empty or unreadable");
    }
    free(data);
    return 1;
}
static int by_name(const void *a, const void *b) {
    const CatProfile *x = a, *y = b;
    int c = strcmp(x->name, y->name);
    return c ? c : strcmp(x->id, y->id);
}
int cat_profiles_reload(void) {
    for (int i = 0; i < g_profile_count; i++) cat_profile_free(&g_profiles[i]);
    g_profile_count = 0;
    static int rolling;   // that one alone, first: it has its place however many files there are
    plat_file_list(directory(), ".json", read_one, &rolling);
    plat_file_list(directory(), ".json", read_one, NULL);
    qsort(g_profiles, (size_t)g_profile_count, sizeof *g_profiles, by_name);
    return g_profile_count;
}
int cat_profile_count(void) { return g_profile_count; }
const CatProfile *cat_profile(int i) { return i >= 0 && i < g_profile_count ? &g_profiles[i] : NULL; }
int cat_profile_find(const char *id) {
    for (int i = 0; i < g_profile_count; i++)
        if (!strcmp(g_profiles[i].id, id)) return i;
    return -1;
}
// "My setup" -> "my-setup"; a name with no Latin letters or digits -> "profile"; then -2, -3... until unused.
static int new_id(const char *name, char *out, size_t cap) {
    char slug[41];
    int n = 0, gap = 0;
    for (const char *s = name; *s && n < 38; s++) {
        const char c = *s >= 'A' && *s <= 'Z' ? (char)(*s + 32) : *s;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            if (gap && n) slug[n++] = '-';
            slug[n++] = c, gap = 0;
        } else {
            gap = 1;
        }
    }
    slug[n] = 0;
    if (!n) strcpy(slug, "profile");
    // names of devices, which some versions of Windows open instead of a file: these get a number
    static const char *const devices[] = {"con", "prn", "aux", "nul"};
    int first = n == 4 && (!memcmp(slug, "com", 3) || !memcmp(slug, "lpt", 3)) && slug[3] >= '0' && slug[3] <= '9' ? 2 : 1;
    for (int i = 0; i < 4; i++)
        if (!strcmp(slug, devices[i])) first = 2;
    for (int i = first; i <= CATP_MAX + 2; i++) {
        char path[1200];
        if (i == 1) snprintf(out, cap, "%s", slug);
        else snprintf(out, cap, "%s-%d", slug, i);
        if (!strcmp(out, CATP_BEFORE_ID)) continue;   // the rolling one's, which the next apply writes over
        if (file_of(out, path, sizeof path) && !plat_file_exists(path)) return 1;
    }
    return 0;
}
static const char kNext[] = ".next";   // the rolling profile that waits for its place (cat_profile_keep_first)
// Writes p as it is to its file, with after behind the name, and reloads the list, so p may be an entry of it only when the caller
// is done with it. One too big to be read again is not written.
static int write_file_of(const CatProfile *p, const char *after) {
    char path[1200];
    if (!file_of(p->id, path, sizeof path) || strlen(path) + strlen(after) >= sizeof path) return 0;
    strcat(path, after);
    char *text = cat_profile_write(p);
    if (!text) return 0;
    plat_file_mkdir_p(directory());
    const int ok = strlen(text) <= JSON_MAX && plat_file_write_atomic(path, text, strlen(text));
    free(text);
    if (ok) cat_profiles_reload();
    return ok;
}
// How many bytes the space at s takes: ASCII ones, U+00A0 and U+3000; 0 for anything else.
static int space_at(const char *s) {
    return (*s >= 9 && *s <= 13) || *s == ' ' ? 1 : !strncmp(s, "\xc2\xa0", 2) ? 2 : !strncmp(s, "\xe3\x80\x80", 3) ? 3 : 0;
}
int cat_name_trim(char *name) {
    const char *from = name;
    for (int n; (n = space_at(from)); ) from += n;
    size_t end = 0;   // past the last byte that is no space
    for (size_t i = 0; from[i]; ) {
        const int n = space_at(from + i);
        i += n ? n : 1;
        if (!n) end = i;
    }
    memmove(name, from, end);
    name[end] = 0;
    return end != 0;
}
int cat_profiles_full(void) { return own_count() >= CATP_MAX; }
static int save_to(CatProfile *p, const char *after) {
    if (!cat_name_trim(p->name)) return 0;
    if (cat_profiles_full() && strcmp(p->id, CATP_BEFORE_ID) && cat_profile_find(p->id) < 0) return 0;   // it would not be listed
    if (!p->id[0] && !new_id(p->name, p->id, sizeof p->id)) return 0;
    const time_t now = time(NULL);
    const struct tm *t = localtime(&now);
    if (t) strftime(p->saved, sizeof p->saved, "%Y-%m-%d", t);
    return write_file_of(p, after);
}
int cat_profile_save(CatProfile *p) { return save_to(p, ""); }
int cat_profile_find_name(const char *name) {
    char want[CAT_NAME], have[CAT_NAME];
    cat_text_copy(want, sizeof want, name);
    if (!cat_name_trim(want)) return -1;
    for (int i = 0; i < g_profile_count; i++) {
        cat_text_copy(have, sizeof have, g_profiles[i].name);
        (void)cat_name_trim(have);
        if (strcmp(g_profiles[i].id, CATP_BEFORE_ID) && cat_text_has(have, want) && cat_text_has(want, have))   // each in the other: the same text
            return i;
    }
    return -1;
}
int cat_profile_rename(const char *id, const char *to) {
    char name[CAT_NAME];
    cat_text_copy(name, sizeof name, to);
    const int named = cat_name_trim(name);
    const int at = cat_profile_find(id), used = cat_profile_find_name(name);
    if (at < 0 || !named || !strcmp(id, CATP_BEFORE_ID)) return CATP_RENAME_FAILED;
    if (used >= 0 && used != at) return CATP_RENAME_USED;
    CatProfile *p = &g_profiles[at];
    char was[CAT_NAME];
    cat_text_copy(was, sizeof was, p->name);
    cat_text_copy(p->name, sizeof p->name, name);
    if (write_file_of(p, "")) return CATP_RENAME_OK;
    cat_text_copy(p->name, sizeof p->name, was);
    return CATP_RENAME_FAILED;
}
int cat_profile_delete(const char *id) {
    char path[1200];
    if (!file_of(id, path, sizeof path) || !plat_file_exists(path)) return 0;
    plat_file_delete(path);
    const int gone = !plat_file_exists(path);
    cat_profiles_reload();
    return gone;
}

static int keep(CatProfile *snapshot, const char *note, const char *after) {
    cat_text_copy(snapshot->id, sizeof snapshot->id, CATP_BEFORE_ID);
    cat_text_copy(snapshot->note, sizeof snapshot->note, note);
    const int ok = save_to(snapshot, after);
    cat_profile_free(snapshot);
    return ok;
}
int cat_profile_keep_before(CatProfile *snapshot, const char *note) { return keep(snapshot, note, ""); }
static int g_next;   // one waits
int cat_profile_keep_first(CatProfile *snapshot, const char *note, const CatProfile *p) {
    g_next = !strcmp(p->id, CATP_BEFORE_ID);
    const int ok = keep(snapshot, note, g_next ? kNext : "");
    g_next &= ok;
    return ok;
}
int cat_profile_kept(void) {
    char path[1200], next[1210];
    if (!g_next) return 1;
    g_next = 0;
    if (!file_of(CATP_BEFORE_ID, path, sizeof path)) return 0;
    snprintf(next, sizeof next, "%s%s", path, kNext);
    const int ok = plat_file_replace(next, path);
    cat_profiles_reload();
    return ok;
}

void cat_profile_before_texts(const char *id, const char *called, char *name, size_t name_cap, char *note, size_t note_cap) {
    const int back = !strcmp(id, CATP_BEFORE_ID);
    char t[CAT_NAME + CAT_LINE];
    snprintf(t, sizeof t, menu_text(back ? UI_CAT_ORDER_BACK : UI_CAT_SETUP_BEFORE), called);
    cat_text_copy(name, name_cap, t);
    snprintf(t, sizeof t, menu_text(back ? UI_CAT_ORDER_BACK_NOTE : UI_CAT_SETUP_BEFORE_NOTE), called);
    cat_text_copy(note, note_cap, t);
}

// ---- versions
// The profile wants another major version than the one installed. An empty or unreadable version wants any.
static int other_major(const char *want, const char *have) {
    unsigned w[3], h[3];
    return cat_version_parse(want, w) && cat_version_parse(have, h) && w[0] != h[0];
}

// ---- the diff
static CatDiffEntry *entry(CatDiff *d, int kind, int row, const char *id, const char *name) {
    if (!grow((void **)&d->e, &d->cap, d->count, sizeof *d->e)) return NULL;
    CatDiffEntry *e = &d->e[d->count++];
    memset(e, 0, sizeof *e);
    e->kind = kind, e->row = row;
    cat_text_copy(e->id, sizeof e->id, id);
    cat_text_copy(e->name, sizeof e->name, name);
    return e;
}
// Whether the set p describes has the mod id on.
static int will_be_on(const CatProfile *p, const char *id) {
    const CatProfileMod *m = mod_of(p, id);
    const int row = cat_find_installed(id);
    if (row < 0 || !m || !m->on) return 0;
    return !other_major(m->version, cat_row(row)->version) || cat_row(row)->on;
}
// The same for a mod of the load order, by its mods-folder id: a row, or a folded row's part, which is a setting of it.
static int part_will_be_on(const CatProfile *p, const char *id, int *row, const char **name, const char **label) {
    *label = "";
    const int part = cat_part_setting(id);
    if (part < 0) {
        *row = cat_find(id);
        *name = *row < 0 ? id : cat_row(*row)->name;
        return will_be_on(p, id);
    }
    const CatSetting *c = cat_setting(part);
    const CatRow *r = cat_row(c->row);
    const CatProfileMod *m = mod_of(p, r->id);
    *row = c->row, *name = r->name, *label = c->label;
    if (!will_be_on(p, r->id)) return 0;
    if (!m || m->needed || other_major(m->version, r->version)) return !strcmp(c->stored, "b:1");
    const char *to = value_in(p, m, c->key);
    return !strcmp(to ? to : c->def, "b:1");
}
void cat_diff_free(CatDiff *d) {
    free(d->e);
    memset(d, 0, sizeof *d);
}
// The load order as it would come out, one entry per mod of the profile's order that will be on. Nothing when that is
// how it is now, with the mods that turn on last, where a mod turned on goes by itself. 0: out of memory.
static int diff_order(const CatProfile *p, CatDiff *d) {
    if (p->order_count < 2) return 1;
    static char now[CAT_MODS_MAX][CAT_ID];
    const int listed = cat_load_order(now, CAT_MODS_MAX), first = d->count;
    int place = 0, last = -1, news = 0, moves = 0;   // last: where in now the entry before was; news: one was turned on
    for (int i = 0; i < p->order_count; i++) {
        int row, at = 0;
        const char *name, *label;
        if (!part_will_be_on(p, p->order[i], &row, &name, &label)) continue;
        while (at < listed && strcmp(now[at], p->order[i])) at++;
        if (at < listed) moves |= at < last || news, last = at;
        else news = 1;
        CatDiffEntry *e = entry(d, CATD_ORDER, row, p->order[i], name);
        if (!e) return 0;
        cat_text_copy(e->label, sizeof e->label, label);
        snprintf(e->to, sizeof e->to, "%d", ++place);
    }
    if (!moves) d->count = first;
    return 1;
}
static int later_entry(CatDiff *d, int row, const char *id, const char *key, const char *from, const char *to) {
    const CatRow *r = cat_row(row >= 0 ? row : cat_find(id));
    CatDiffEntry *e = entry(d, row >= 0 && r->applies != CAT_APPLIES_RESTART ? CATD_SETTING_START : CATD_SETTING_LATER, row, id, r ? r->name : id);
    if (!e) return 0;
    cat_text_copy(e->key, sizeof e->key, key);
    cat_text_copy(e->label, sizeof e->label, key);   // "start_speed" -> "Start speed"
    for (char *c = e->label; *c; c++)
        if (*c == '_' || *c == '-') *c = ' ';
    if (e->label[0] >= 'a' && e->label[0] <= 'z') e->label[0] = (char)(e->label[0] - 'a' + 'A');
    cat_text_copy(e->from, sizeof e->from, from);
    cat_text_copy(e->to, sizeof e->to, to);
    return 1;
}
// What the profile changes in the settings file of a script mod that has not run in this start. A value of the file that the
// profile does not list goes back to its default. A mod it lists with no setting at all keeps its
// file, as a profile that says nothing about them looks like that. row -1: a mod that isn't installed; without a
// file of values from before there is nothing of the player's to change.
static int diff_later(const CatProfile *p, const CatProfileMod *m, int row, CatDiff *d) {
    if (!m->setting_count) return 1;
    CatProfile file;
    const CatProfileMod *has = stored_of(m->id, &file);
    int ok = 1;
    if (row < 0 && !file.setting_count) return cat_profile_free(&file), 1;
    for (int s = 0; ok && s < m->setting_count; s++) {
        const CatProfileSetting *want = &p->settings[m->first_setting + s];
        const char *from = has ? value_in(&file, has, want->key) : NULL;
        if (!from || strcmp(from, want->value)) ok = later_entry(d, row, m->id, want->key, from ? from : "", want->value);
    }
    for (int s = 0; ok && has && s < has->setting_count; s++)
        if (!value_in(p, m, file.settings[s].key)) ok = later_entry(d, row, m->id, file.settings[s].key, file.settings[s].value, "");
    cat_profile_free(&file);
    return ok;
}
// The mod is installed at another major version than the one p has: its settings and its file stay as they are.
static int file_of_other(const CatProfile *p, const char *id) {
    const CatProfileMod *m = mod_of(p, id);
    const int row = cat_find_installed(id);
    return m && row >= 0 && other_major(m->version, cat_row(row)->version);
}
// Whether the apply writes values for this mod of p, which isn't here, into its settings file (settings_ahead).
static int goes_ahead(const CatProfileMod *m) {
    if (!m->on || !m->setting_count || cat_find_installed(m->id) >= 0) return 0;
    const CatRow *lib = cat_row(cat_find(m->id));
    return !lib || !(lib->flags & CAT_F_LISTS_PARTS);   // its settings are its parts, and those are mods
}
// The settings files p puts back that differ from what they are now: of mods that aren't here, or that are known by their file only
// (diff_set has the ones with a page).
static int diff_files(const CatProfile *p, CatDiff *d) {
    for (int i = 0; i < p->file_count; i++) {
        const CatProfileFile *f = &p->files[i];
        const int row = cat_find_installed(f->id);
        CatProfile now, then;
        if (row >= 0) {
            if (!file_flags(row) || file_of_other(p, f->id)) continue;
            const int page = page_from_file(row, f, &then);
            cat_profile_free(&then);
            if (page < 0) return 0;
            if (page) continue;
        }
        memset(&then, 0, sizeof then);
        const CatProfileMod *has = stored_of(f->id, &now);
        int ok = has && cat_profile_add_mod(&then, f->id, "", 1) == 0;
        if (ok && f->text) mod_settings_values_in(f->text, add_stored, &then);
        for (int s = 0; ok && s < then.setting_count; s++) {
            const char *from = value_in(&now, has, then.settings[s].key);
            if (!from || strcmp(from, then.settings[s].value)) ok = later_entry(d, row, f->id, then.settings[s].key, from ? from : "", then.settings[s].value);
        }
        for (int s = 0; ok && s < now.setting_count; s++)
            if (!value_in(&then, &then.mods[0], now.settings[s].key)) ok = later_entry(d, row, f->id, now.settings[s].key, now.settings[s].value, "");
        cat_profile_free(&now);
        cat_profile_free(&then);
        if (!ok) return 0;
    }
    return 1;
}
// p has the names of today.
static int diff_set(const CatProfile *p, CatDiff *d) {
    memset(d, 0, sizeof *d);
    for (int i = 0; i < cat_count(); i++) {
        const CatRow *r = cat_row(i);
        if (r->flags & CAT_F_AVAILABLE) continue;   // only in the library: not installed (below)
        const CatProfileMod *m = mod_of(p, r->id);
        const int want = m && m->on;
        CatDiffEntry *e;
        if (want && other_major(m->version, r->version)) {
            if (!(e = entry(d, CATD_OTHER_VERSION, i, r->id, r->name))) goto fail;
            cat_text_copy(e->from, sizeof e->from, r->version);
            cat_text_copy(e->to, sizeof e->to, m->version);
            continue;
        }
        if (want != !!r->on) {
            if (!(e = entry(d, want ? CATD_TURN_ON : CATD_TURN_OFF, i, r->id, r->name))) goto fail;
            if (want && m->needed) cat_text_copy(e->to, sizeof e->to, "needed");
            // A change that was waiting goes back to what is in effect: nothing waits then.
            if (r->applies >= CAT_APPLIES_LOAD && !(r->flags & CAT_F_PENDING) &&
                !entry(d, r->applies == CAT_APPLIES_RESTART ? CATD_NEXT_START : CATD_NEXT_LOAD, i, r->id, r->name))
                goto fail;
        }
        if (want)
            for (int n = 0; n < r->need_count; n++) {
                const CatDep *dep = &r->needs[n];
                const int j = cat_find_installed(dep->id);
                if (dep->entry[0]) {   // one part of an entry
                    int row;
                    const char *name, *label;
                    if (dep->part_state != CAT_PART_GONE && cat_dep_matches(dep, dep->part_version) == 1 &&
                        part_will_be_on(p, dep->id, &row, &name, &label)) continue;
                } else if (j >= 0 && cat_dep_matches(dep, cat_row(j)->version) == 1 && will_be_on(p, dep->id)) continue;
                if (!(e = entry(d, CATD_BLOCKED, i, r->id, r->name))) goto fail;
                cat_text_copy(e->to, sizeof e->to, dep->name);
            }
        const CatProfileFile *f = file_flags(i) ? file_in(p, r->id) : NULL;   // then that is what its settings are to be
        if (m && other_major(m->version, r->version)) {   // it goes off, and its file is of another version
            if (!f || same_as_file(f)) continue;
            if (!(e = entry(d, CATD_OTHER_VERSION, i, r->id, r->name))) goto fail;
            cat_text_copy(e->from, sizeof e->from, r->version);
            cat_text_copy(e->to, sizeof e->to, m->version);
            continue;
        }
        CatProfile back = {0};
        const CatProfile *from = p;   // where the wanted values are
        if (f) {
            const int page = page_from_file(i, f, &back);
            if (page < 0) goto fail;
            if (!page) continue;   // diff_files
            from = &back, m = &back.mods[0];
        }
        if (!m || m->needed) continue;   // an unlisted mod keeps its values, dormant
        if (!f && want && starts_later(i)) {
            if (!diff_later(p, m, i, d)) goto fail;
            continue;
        }
        static ModView page;
        page_now(i, &page);
        for (int s = 0; s < cat_setting_count(); s++) {
            const CatSetting *c = cat_setting(s);
            if (c->row != i) continue;
            char buf[CAT_NAME];
            const char *to = value_in(from, m, c->key), *now = value_now(&page, c, buf);
            if (!to) to = c->def;
            if (!to[0] || !strcmp(to, now)) continue;
            if (!(e = entry(d, CATD_SETTING, i, r->id, r->name))) { cat_profile_free(&back); goto fail; }
            cat_text_copy(e->key, sizeof e->key, c->key);
            cat_text_copy(e->label, sizeof e->label, c->label);
            cat_text_copy(e->from, sizeof e->from, now);
            cat_text_copy(e->to, sizeof e->to, to);
        }
        cat_profile_free(&back);
    }
    for (int i = 0; i < p->mod_count; i++)
        if (p->mods[i].on && cat_find_installed(p->mods[i].id) < 0) {
            const CatRow *lib = cat_row(cat_find(p->mods[i].id));
            if (!entry(d, CATD_NOT_INSTALLED, -1, p->mods[i].id, lib ? lib->name : p->mods[i].id)) goto fail;
            if (goes_ahead(&p->mods[i]) && !file_in(p, p->mods[i].id) && !diff_later(p, &p->mods[i], -1, d)) goto fail;
        }
    if (!diff_files(p, d) || !diff_order(p, d)) goto fail;
    // Group by kind, keeping the row order inside each.
    for (int i = 1; i < d->count; i++) {
        const CatDiffEntry e = d->e[i];
        int k = i;
        for (; k && d->e[k - 1].kind > e.kind; k--) d->e[k] = d->e[k - 1];
        d->e[k] = e;
    }
    return 1;
fail:
    cat_diff_free(d);
    return 0;
}
static int in_list(const int *rows, int n, int row) {
    for (int i = 0; i < n; i++)
        if (rows[i] == row) return 1;
    return 0;
}
// The row's mod is here, or the library can bring it at the major version of the setup: what it needs has to be on.
static int comes_or_here(int row, const char *version) {
    const CatRow *r = cat_row(row);
    return !(r->flags & CAT_F_AVAILABLE) || (!(r->flags & CAT_F_MANUAL) && !r->unmet[0] && !other_major(version, r->version));
}
static int one_of(const char (*ids)[CAT_ID], int n, const char *id) {
    for (int i = 0; i < n; i++)
        if (!strcmp(ids[i], id)) return 1;
    return 0;
}
// The profile as it is looked at: today's names, and what its mods need besides. coming: the ones that will be brought, n < 0 all
// that can be. What only one that won't come needs stays on when it is, and is not turned on.
static int as_of_today(const CatProfile *p, CatProfile *now, const char (*coming)[CAT_ID], int coming_n) {
    if (!with_names_of_today(p, now)) return 0;
    const int most = cat_count();
    int *walk = malloc(((size_t)most + 1) * sizeof *walk), n = 0;   // rows, each once: the ones added have needs of their own
    if (!walk) return cat_profile_free(now), 0;
    const int listed = now->mod_count;
    for (int late = 0, at = 0; late < 2; late++) {   // late: of the ones that won't come
        for (int i = 0; i < listed; i++) {
            const int row = now->mods[i].on ? cat_find(now->mods[i].id) : -1;
            if (row < 0 || !comes_or_here(row, now->mods[i].version)) continue;
            const int comes = !(cat_row(row)->flags & CAT_F_AVAILABLE) || coming_n < 0 || one_of(coming, coming_n, now->mods[i].id);
            if (comes != late && !in_list(walk, n, row)) walk[n++] = row;
        }
        for (; at < n; at++)
            for (int k = 0; k < cat_row(walk[at])->need_count; k++) {
                const CatDep *need = &cat_row(walk[at])->needs[k];
                const char *id = cat_dep_row_id(need);   // of one part of an entry: the entry's
                const int row = cat_find(id);
                const CatProfileMod *m = mod_of(now, id);
                if (row < 0 || (m && !m->on) || !comes_or_here(row, "") || (need->entry[0] && need->part_state != CAT_PART_ON)) continue;
                const int here = !(cat_row(row)->flags & CAT_F_AVAILABLE);
                if (late && here && !cat_row(row)->on) continue;
                if (!m && here) {
                    const int added = cat_profile_add_mod(now, id, "", 1);
                    if (added >= 0) now->mods[added].needed = 1;
                }
                if (!in_list(walk, n, row)) walk[n++] = row;
            }
    }
    free(walk);
    return 1;
}
int cat_profile_diff(const CatProfile *p, CatDiff *d) { return cat_profile_diff_but(p, NULL, -1, d); }
int cat_profile_diff_but(const CatProfile *p, const char (*coming)[CAT_ID], int n, CatDiff *d) {
    CatProfile now;
    memset(d, 0, sizeof *d);
    if (!as_of_today(p, &now, coming, n)) return 0;
    const int ok = diff_set(&now, d);
    cat_profile_free(&now);
    return ok;
}

// Settings that go into the mod's file, as no page of it is in memory.
static int by_file(int kind) { return kind == CATD_SETTING_LATER || kind == CATD_SETTING_START; }
int cat_diff_count(const CatDiff *d, int kind) {
    int n = 0;
    for (int i = 0; i < d->count; i++) n += d->e[i].kind == kind;
    return n;
}
UiTextId cat_diff_heading(int kind) {
    static const UiTextId k[CATD_KINDS] = {
        UI_CAT_PLAN_DIFF_BLOCKED, UI_CAT_QUEUE_COLL_GETS, UI_CAT_PLAN_DIFF_ON, UI_CAT_PLAN_DIFF_OFF, UI_CAT_PLAN_DIFF_SETTINGS, UI_CAT_ORDER_DIFF_LATER,
        UI_CAT_PLAN_DIFF_SETTINGS, UI_CAT_PLAN_DIFF_ORDER, UI_CAT_PLAN_DIFF_NEXT_LOAD, UI_CAT_SETS_NEXT_START, UI_CAT_P_NOT_INSTALLED, UI_CAT_PLAN_DIFF_VERSION,
    };
    return kind >= 0 && kind < CATD_KINDS ? k[kind] : UI_CAT_PLAN_DIFF_ON;
}
void cat_diff_line(const CatDiffEntry *e, char *out, size_t cap) {
    char rest[640];
    rest[0] = 0;
    if (e->kind == CATD_SETTING) {
        snprintf(out, cap, "%s: %s: %s -> %s", e->name, e->label, e->from[0] ? e->from : "?", e->to);
        return;
    }
    if (by_file(e->kind)) {   // nothing stored yet: only what it will be
        snprintf(out, cap, "%s: %s: %s%s%s", e->name, e->label, e->from, e->from[0] ? " -> " : "",
                 e->to[0] ? e->to : menu_text(UI_CAT_ORDER_DEFAULT));
        return;
    }
    if (e->kind == CATD_ORDER) {
        snprintf(out, cap, "%s. %s%s%s", e->to, e->name, e->label[0] ? ": " : "", e->label);   // as cat_mod_name
        return;
    }
    if (e->kind == CATD_NOT_INSTALLED) snprintf(rest, sizeof rest, "%s", e->why[0] ? e->why : menu_text(UI_CAT_PLAN_NOT_INSTALLED));
    if (e->kind == CATD_OTHER_VERSION) snprintf(rest, sizeof rest, menu_text(UI_CAT_PLAN_HAS_VERSION), e->from);
    if (e->kind == CATD_BLOCKED) {
        const int n = snprintf(rest, sizeof rest, menu_text(UI_CAT_P_NEEDS_FIRST), e->to);
        if (e->why[0]) snprintf(rest + n, sizeof rest - (size_t)n, ": %s", e->why);
    }
    if (rest[0]) snprintf(out, cap, "%s: %s", e->name, rest);
    else snprintf(out, cap, "%s", e->name);
}

// ---- apply
void cat_apply_result_free(CatApplyResult *r) {
    free(r->s);
    memset(r, 0, sizeof *r);
}
void cat_apply_kept_off(CatApplyResult *r, const char *name) {
    if (r->off && r->off <= CATP_MISSING_NAMED && !strncmp(r->off_name[r->off - 1], name, CAT_NAME - 1)) return;
    if (r->off++ < CATP_MISSING_NAMED) cat_text_copy(r->off_name[r->off - 1], CAT_NAME, name);
}
void cat_apply_refused(CatApplyResult *r, const char *name) {
    const int why = modlib_refusal();   // read once: it is gone after this
    if (!why || r->why) return;
    r->why = why;
    cat_text_copy(r->why_name, sizeof r->why_name, name);
}
void cat_apply_message(const CatApplyResult *r, const char *name, int failed, char *out, size_t cap) {
    char said[512], names[200], t[320];
    if (failed)
        snprintf(said, sizeof said, menu_text(ui_plural_id(menu_lang(), failed, UI_CAT_SETS_APPLY_PARTLY_ONE, UI_CAT_SETS_APPLY_PARTLY)), name, failed);
    else snprintf(said, sizeof said, menu_text(UI_CAT_SETS_APPLIED), name);
    char all[sizeof said + 4 * sizeof t + 4];
    int n = snprintf(all, sizeof all, "%s", said);
    if (r->missing) {
        cat_names_text(r->missing_name, r->missing, r->missing, names, sizeof names);
        snprintf(t, sizeof t, menu_text(UI_CAT_SETUP_LEFT_OUT), names);
        n += snprintf(all + n, sizeof all - (size_t)n, " %s", t);
    }
    if (r->later_mods) {
        cat_names_text(r->later_name, r->later_mods, r->later_mods, names, sizeof names);
        snprintf(t, sizeof t, menu_text(UI_CAT_ORDER_LATER), names);
        n += snprintf(all + n, sizeof all - (size_t)n, " %s", t);
    }
    if (r->off) {
        cat_names_text(r->off_name, r->off, r->off, names, sizeof names);
        snprintf(t, sizeof t, menu_text(UI_CAT_ORDER_OFF_KEPT), names);
        n += snprintf(all + n, sizeof all - (size_t)n, " %s", t);
    }
    if (r->kept) {
        cat_names_text(r->kept_name, r->kept, r->kept, names, sizeof names);
        snprintf(t, sizeof t, menu_text(UI_CAT_ORDER_KEPT), names);
        snprintf(all + n, sizeof all - (size_t)n, " %s", t);
    }
    cat_text_copy(out, cap, all);
}
// 1 when the row is now as asked. cat_set_on's 0 also means "queued", so the row says whether it changed.
static int turn(CatApplyResult *r, int row, int on) {
    if (cat_set_on(row, on) != 0 || !!cat_row(row)->on != on) return 0;
    if (on) r->turned_on++;
    else r->turned_off++;
    return 1;
}
static void toggle(CatApplyResult *r, int row, int on) {
    (void)modlib_refusal();   // one left by another switch is not this one's
    if (!turn(r, row, on)) {
        cat_apply_refused(r, cat_row(row)->name);
        if (!r->failed) cat_text_copy(r->failed_id, sizeof r->failed_id, cat_row(row)->id);
        r->failed++;
    }
}
static int needs_on(int row) {
    const CatRow *r = cat_row(row);
    for (int n = 0; n < r->need_count; n++) {
        const int j = cat_find_installed(cat_dep_row_id(&r->needs[n]));   // a part's entry: its parts are switched as settings
        if (j < 0 || !cat_row(j)->on) return 0;
    }
    return 1;
}
// The settings of the script mods the diff found by their file, each mod's file as a whole. Twice: before the mods are turned on, as a
// script may start at once and reads its file then (refused: of each entry), and after it, to count them. A mod that did not turn on is
// counted already.
static int first_of(const CatDiff *d, int i) { return by_file(d->e[i].kind) && !(i && d->e[i - 1].kind == d->e[i].kind && d->e[i - 1].row == d->e[i].row); }
static int write_later(const CatProfile *p, const CatDiff *d, int *refused) {
    for (int i = 0; i < d->count; i++) {
        const CatDiffEntry *e = &d->e[i];
        const CatProfileMod *m = mod_of(p, e->id);
        const CatProfileFile *f = file_in(p, e->id);
        if (e->kind == CATD_TURN_ON && f && !mod_ui_own_page(e->id) && !file_of_other(p, e->id))   // cat_profile_files_back does it after the
            (void)mod_settings_file_restore(f->id, f->text, f->text ? strlen(f->text) : 0);       // others are written, and counts
        if (!first_of(d, i) || f || e->row < 0 || !m || !m->setting_count) continue;   // settings_ahead writes those of mods that aren't here
        ModStoredValue *v = malloc((size_t)m->setting_count * sizeof *v);
        if (!v) return 0;
        for (int s = 0; s < m->setting_count; s++)
            v[s] = (ModStoredValue){p->settings[m->first_setting + s].key, p->settings[m->first_setting + s].value};
        refused[i] = mod_settings_replace(e->id, v, m->setting_count);
        free(v);
    }
    return 1;
}
static void count_later(const CatProfile *p, const CatDiff *d, const int *refused_of, CatApplyResult *r) {
    for (int i = 0; i < d->count; i++) {
        const CatDiffEntry *e = &d->e[i];
        if (!first_of(d, i)) continue;
        const CatProfileMod *m = mod_of(p, e->id);
        const int refused = refused_of[i];
        if (e->row < 0 || !cat_row(e->row)->on || (!file_in(p, e->id) && (!m || !m->setting_count))) continue;
        int changes = 0;
        for (int k = i; k < d->count && d->e[k].kind == e->kind && d->e[k].row == e->row; k++) changes++;
        if (refused < 0) { r->failed += changes; continue; }
        r->failed += refused;
        if (changes <= refused || e->kind == CATD_SETTING_START) continue;   // in use already
        r->later += changes - refused;
        if (r->later_mods++ < CATP_MISSING_NAMED) cat_text_copy(r->later_name[r->later_mods - 1], CAT_NAME, e->name);
    }
}
// Script mods the profile has on without a setting of theirs (diff_later leaves those alone): the ones with values of their
// own in their files, which the player is told stay.
static void kept_settings(const CatProfile *p, CatApplyResult *r) {
    for (int i = 0; i < p->mod_count; i++) {
        const CatProfileMod *m = &p->mods[i];
        const int row = m->on && !m->needed && !m->setting_count ? cat_find_installed(m->id) : -1;
        if (row < 0 || file_in(p, m->id) || other_major(m->version, cat_row(row)->version)) continue;
        CatProfile file;
        if (cat_profile_waiting(row, &file) && file.setting_count && r->kept++ < CATP_MISSING_NAMED)   // on, and not started in this run
            cat_text_copy(r->kept_name[r->kept - 1], CAT_NAME, cat_row(row)->name);
        cat_profile_free(&file);
    }
}
// Values for settings the mods, as they are installed now, do not have. One that is in the mod's settings file already is
// no change: the file keeps those of the mod's other versions.
static int gone_settings(const CatProfile *p) {
    int gone = 0;
    for (int i = 0; i < p->mod_count; i++) {
        const CatProfileMod *m = &p->mods[i];
        const int row = m->on ? cat_find_installed(m->id) : -1;
        if (row < 0 || other_major(m->version, cat_row(row)->version) || starts_later(row) || file_in(p, m->id)) continue;
        CatProfile file = {0};
        const CatProfileMod *has = NULL;
        for (int s = 0; s < m->setting_count; s++) {
            const CatProfileSetting *want = &p->settings[m->first_setting + s];
            int known = 0;
            for (int c = 0; c < cat_setting_count() && !known; c++)
                known = cat_setting(c)->row == row && !strcmp(cat_setting(c)->key, want->key);
            if (known) continue;
            if (!file.mod_count) has = stored_of(m->id, &file);
            const char *kept = has ? value_in(&file, has, want->key) : NULL;
            if (kept && !strcmp(kept, want->value)) continue;
            rt_log("[catalog] %s has no setting %s any more\n", m->id, want->key);
            gone++;
        }
        cat_profile_free(&file);
    }
    return gone;
}
// The settings of the mods that aren't here, for whenever they come: the page a mod has then checks them as it reads them.
static int settings_ahead(const CatProfile *p, CatApplyResult *r) {
    for (int i = 0; i < p->mod_count; i++) {
        const CatProfileMod *m = &p->mods[i];
        if (!goes_ahead(m) || file_in(p, m->id)) continue;
        ModStoredValue *v = malloc((size_t)m->setting_count * sizeof *v);
        if (!v) return 0;
        int n = 0;
        for (int s = 0; s < m->setting_count; s++) {
            const CatProfileSetting *set = &p->settings[m->first_setting + s];
            if (set->value[0] && set->value[1] == ':') v[n++] = (ModStoredValue){set->key, set->value};
        }
        if (n) {
            const int refused = mod_settings_replace(m->id, v, n);   // -1: nothing was written
            rt_log("[catalog] %s isn't here: %d settings for it, %d not kept\n", m->id, n, refused < 0 ? n : refused);
            r->failed += refused < 0 ? n : refused;
        }
        free(v);
    }
    return 1;
}
// A part of the entry is among the settings to write, to be turned on: each then counts by itself, and not the entry too. Not when
// something it needs is missing: no part is refused for that.
static int parts_follow(const CatApplyResult *r, int row) {
    if (!(cat_row(row)->flags & CAT_F_PARTS) || cat_row(row)->health == CAT_HEALTH_BLOCKED) return 0;
    for (int i = 0; i < r->count; i++)
        if (r->s[i].row == row && !strcmp(r->s[i].value, "b:1")) return 1;
    return 0;
}
// Does row need one that was refused (left), and is it still off? A part that is written with the settings is no refusal.
static int lacks(int row, const unsigned char *left) {
    const CatRow *r = cat_row(row);
    for (int n = 0; n < r->need_count; n++) {
        const int j = cat_find_installed(cat_dep_row_id(&r->needs[n]));
        if (j >= 0 && left[j] && !cat_row(j)->on) return 1;
    }
    return 0;
}
// row isn't turned on, for want of what it needs: it counts, and none of its parts is written on. An entry's needs are those of all its
// parts, so one part's need keeps the others off too, as when it isn't installed.
static void leave_off(CatApplyResult *r, int row) {
    int n = 0;
    for (int i = 0; i < r->count; i++)
        if (r->s[i].row != row || !(cat_row(row)->flags & CAT_F_PARTS) || strcmp(r->s[i].value, "b:1")) r->s[n++] = r->s[i];
    r->count = n;
    if (!r->failed) cat_text_copy(r->failed_id, sizeof r->failed_id, cat_row(row)->id);
    r->failed++;
}
// What the rounds of apply_set left off: tried as it is (cat_set_on decides), first what has all it needs, then what is in a circle or
// needs a part that comes with the settings. One that needs a refused one is left off.
static void turn_on_rest(const CatDiff *d, const char (*coming)[CAT_ID], int coming_n, CatApplyResult *r) {
    unsigned char left[CAT_MODS_MAX] = {0}, tried[CAT_MODS_MAX] = {0};
    for (;;) {
        int next = -1, best = 0;
        for (int i = 0; i < d->count && best < 3; i++) {
            const int row = d->e[i].row;
            if (d->e[i].kind != CATD_TURN_ON || tried[row] || cat_row(row)->on || one_of(coming, coming_n, d->e[i].id)) continue;
            const int rank = lacks(row, left) ? 3 : needs_on(row) ? 2 : 1;
            if (rank > best) best = rank, next = row;
        }
        if (next < 0) return;
        tried[next] = 1;
        if (best == 3) {
            leave_off(r, next), left[next] = 1;
        } else if (!parts_follow(r, next)) {
            toggle(r, next, 1);
            left[next] = !cat_row(next)->on;
        }
    }
}
// Did the profile want what need asks for on, and is it off all the same? settled 0: what the settings may still turn on isn't.
static int wanted_and_off(const CatApplyResult *r, const CatDep *need, int settled) {
    const int j = cat_find_installed(cat_dep_row_id(need));
    if (j < 0) return 0;
    if (!cat_row(j)->on) return r->want[j] && (settled || !parts_follow(r, j));
    if (!settled || !need->entry[0] || need->part_state != CAT_PART_OFF) return 0;
    for (int i = 0; i < r->count; i++)   // on by another part than the one that is needed
        if (r->s[i].row == j && !strcmp(r->s[i].key, need->part) && !strcmp(r->s[i].value, "b:1")) return 1;
    return 0;
}
static int off_again(CatApplyResult *r, int settled) {
    int n = 0;
    for (int moved = 1; moved;) {   // each round but the last turns one off for good
        moved = 0;
        for (int i = 0; i < cat_count(); i++) {
            const CatRow *row = cat_row(i);
            int lacking = 0;
            for (int k = 0; r->want[i] && row->on && k < row->need_count; k++) lacking |= wanted_and_off(r, &row->needs[k], settled);
            if (!lacking || cat_set_on(i, 0) || row->on) continue;
            rt_log("[catalog] %s goes off again: what it needs was refused\n", row->id);
            if (r->turned_on && !parts_follow(r, i)) r->turned_on--;
            if (!r->failed) cat_text_copy(r->failed_id, sizeof r->failed_id, row->id);
            r->failed++, n++, moved = 1;
        }
    }
    return n;
}
int cat_profile_off_again(CatApplyResult *r) { return off_again(r, 1); }
static int apply_set(const CatProfile *p, const char (*coming)[CAT_ID], int coming_n, CatApplyResult *r) {
    CatDiff d;
    if (!diff_set(p, &d)) return 0;
    int *refused = calloc((size_t)d.count + 1, sizeof *refused);
    if (!refused) goto fail;
    for (int i = 0; i < d.count; i++) {
        const CatDiffEntry *e = &d.e[i];
        if (e->kind == CATD_NOT_INSTALLED && !one_of(coming, coming_n, e->id) && r->missing++ < CATP_MISSING_NAMED)
            cat_text_copy(r->missing_name[r->missing - 1], CAT_NAME, e->name);
        if (e->kind != CATD_SETTING) continue;
        if (!grow((void **)&r->s, &r->cap, r->count, sizeof *r->s)) goto fail;
        CatSettingChange *c = &r->s[r->count++];
        memset(c, 0, sizeof *c);
        c->row = e->row;
        cat_text_copy(c->mod, sizeof c->mod, e->id);
        cat_text_copy(c->key, sizeof c->key, e->key);
        cat_text_copy(c->value, sizeof c->value, e->to);
    }
    // A library entry in parts is one row whose settings are its parts (mod_catalog_source.c, cat_set_part), and
    // turning it on picks parts by itself. So when the profile turns one on, every part is written as the profile has
    // it (its default when the profile leaves it out), not only the parts that differ from now.
    for (int i = 0; i < d.count; i++) {
        if (d.e[i].kind != CATD_TURN_ON || !(cat_row(d.e[i].row)->flags & CAT_F_PARTS)) continue;
        const CatProfileMod *m = mod_of(p, d.e[i].id);
        for (int s = 0; m && s < cat_setting_count(); s++) {
            const CatSetting *c = cat_setting(s);
            if (c->row != d.e[i].row) continue;
            const char *to = value_in(p, m, c->key);
            if (!to) to = c->def;
            int listed = 0;
            for (int k = 0; k < r->count && !listed; k++)
                listed = r->s[k].row == c->row && !strcmp(r->s[k].key, c->key);
            if (listed || !to[0]) continue;
            if (!grow((void **)&r->s, &r->cap, r->count, sizeof *r->s)) goto fail;
            CatSettingChange *w = &r->s[r->count++];
            memset(w, 0, sizeof *w);
            w->row = c->row;
            cat_text_copy(w->mod, sizeof w->mod, d.e[i].id);
            cat_text_copy(w->key, sizeof w->key, c->key);
            cat_text_copy(w->value, sizeof w->value, to);
        }
    }
    for (int i = 0; i < d.count; i++)
        if (d.e[i].kind == CATD_TURN_OFF) toggle(r, d.e[i].row, 0);
    if (!write_later(p, &d, refused)) goto fail;
    for (int i = 0; i < d.count; i++)
        if (d.e[i].kind == CATD_TURN_ON && !one_of(coming, coming_n, d.e[i].id)) r->want[d.e[i].row] = 1;
    // What a mod needs goes on before it; what is left after that: turn_on_rest. Each round but
    // the last has turned at least one row on for good (turn), so there are at most as many as entries.
    for (int moved = 1; moved;) {
        moved = 0;
        for (int i = 0; i < d.count; i++)
            if (d.e[i].kind == CATD_TURN_ON && !one_of(coming, coming_n, d.e[i].id) && !cat_row(d.e[i].row)->on && needs_on(d.e[i].row) &&
                turn(r, d.e[i].row, 1))
                moved = 1;
    }
    turn_on_rest(&d, coming, coming_n, r);
    off_again(r, 0);   // one of a circle, or tried before what it needs was refused
    count_later(p, &d, refused, r);
    if (!settings_ahead(p, r)) goto fail;
    kept_settings(p, r);
    r->failed += gone_settings(p);
    free(refused);
    cat_diff_free(&d);
    return 1;
fail:
    free(refused);
    cat_diff_free(&d);
    cat_apply_result_free(r);
    return 0;
}

int cat_profile_apply(const CatProfile *p, CatApplyResult *r) { return cat_profile_apply_but(p, NULL, 0, r); }
int cat_profile_apply_but(const CatProfile *p, const char (*coming)[CAT_ID], int n, CatApplyResult *r) {
    CatProfile now;
    memset(r, 0, sizeof *r);
    if (!as_of_today(p, &now, coming, n)) return 0;
    const int ok = apply_set(&now, coming, n, r);
    cat_profile_free(&now);
    return ok;
}

// ---- the way back
// Keeps the settings file of id as it is. 0 when it can't be kept though it may be changed.
static int keep_file(CatProfile *out, const char *id, int page) {
    char text[MOD_SETTINGS_BYTES + 1];
    size_t n;
    const int there = mod_settings_file_read(id, text, &n);
    if (there == -2 || (there < 0 && !page)) return 1;   // nothing is written to it either
    return there >= 0 && strlen(text) == n && add_file(out, id, there ? text : NULL);
}
// The mod's settings as they are, its version with them: also of one that is off. row -1: it isn't here.
static int keep_mod(CatProfile *out, const char *id, int row) {
    int ok = 1, page = 0;
    if (row >= 0) {
        const CatRow *r = cat_row(row);
        if (!mod_of(out, id)) {   // it is off, and its values change all the same
            ok = cat_profile_add_mod(out, id, r->version, 0) >= 0;
            static ModView now;
            char buf[CAT_NAME];
            page_now(row, &now);
            for (int s = 0; ok && s < cat_setting_count(); s++) {
                const CatSetting *c = cat_setting(s);
                if (c->row == row && c->stored[0]) ok = cat_profile_add_setting(out, c->key, value_now(&now, c, buf));
            }
        }
        if (!file_flags(row)) return ok;
        ModView *v = calloc(1, sizeof *v);
        if (!v) return 0;
        page = live_page(row, v);
        ok = ok && !(page && v->persistence_dirty);   // the file is older than the page, and can't be written
        free(v);
    }
    return ok && keep_file(out, id, page);
}
int cat_profile_before(CatProfile *out, const char *name, const CatProfile *p) {
    CatProfile now;
    CatDiff d = {0};
    if (!cat_profile_from_rows(out, name)) return 0;
    if (!as_of_today(p, &now, NULL, -1)) return cat_profile_free(out), 0;
    int ok = diff_set(&now, &d);
    for (int i = 0; ok && i < d.count; i++) {
        const CatDiffEntry *e = &d.e[i];
        if ((e->kind != CATD_SETTING && !by_file(e->kind)) || (i && d.e[i - 1].kind == e->kind && !strcmp(d.e[i - 1].id, e->id))) continue;
        ok = keep_mod(out, e->id, e->row);
    }
    for (int i = 0; ok && i < now.file_count; i++) ok = keep_mod(out, now.files[i].id, cat_find_installed(now.files[i].id));   // the bytes change, if not the values
    for (int i = 0; ok && i < now.mod_count; i++)
        if (goes_ahead(&now.mods[i])) ok = keep_file(out, now.mods[i].id, 0);
    cat_diff_free(&d);
    cat_profile_free(&now);
    if (!ok) cat_profile_free(out);
    return ok;
}
int cat_profile_files_back(const CatProfile *p, int scripts) {
    int failed_n = 0;
    for (int i = 0; i < p->file_count; i++) {
        const CatProfileFile *f = &p->files[i];
        const int other = file_of_other(p, f->id);
        if (!mod_ui_own_page(f->id) != !scripts) continue;
        if (other ? same_as_file(f) : mod_settings_file_restore(f->id, f->text, f->text ? strlen(f->text) : 0)) continue;
        rt_log("[catalog] the settings file of %s %s\n", f->id, other ? "is of another version than the mod now: left as it is" : "could not be put back");
        failed_n++;
    }
    return failed_n;
}

int cat_profile_apply_order(const CatProfile *p) {
    return p->order_count < 2 || cat_load_order_set((const char (*)[CAT_ID])p->order, p->order_count);
}

// ---- the canonical text: "id@major.minor:key=value,key=value", one line per mod on, sorted; then ">id,id", the load order
// The characters the line format itself uses are written %xx.
static void put_escaped(Buf *b, const char *s) {
    for (; *s; s++)
        if (strchr("%@:,=\n\r", *s)) putf(b, "%%%02x", (unsigned char)*s);
        else put(b, s, 1);
}
static int by_mod_id(const void *a, const void *b) {
    return strcmp((*(const CatProfileMod *const *)a)->id, (*(const CatProfileMod *const *)b)->id);
}
static int by_key(const void *a, const void *b) {
    return strcmp((*(const CatProfileSetting *const *)a)->key, (*(const CatProfileSetting *const *)b)->key);
}
static int is_default(int row, const char *key, const char *value) {
    for (int s = 0; row >= 0 && s < cat_setting_count(); s++) {
        const CatSetting *c = cat_setting(s);
        if (c->row == row && !strcmp(c->key, key)) return c->def[0] && !strcmp(c->def, value);
    }
    return 0;
}
// Whether the profile lists the mod as off: it has no place in the order then.
static int listed_off(const CatProfile *p, const char *id) {
    const CatProfileMod *m = mod_of(p, id);
    return m && !m->on;
}
static int order_length(const CatProfile *p) {
    int n = 0;
    for (int i = 0; i < p->order_count; i++) n += !listed_off(p, p->order[i]);
    return n;
}
char *cat_profile_canonical(const CatProfile *p) {
    const CatProfileMod **mods = malloc(((size_t)p->mod_count + 1) * sizeof *mods);
    const CatProfileSetting **sets = malloc(((size_t)p->setting_count + 1) * sizeof *sets);
    Buf b = {0};
    if (!mods || !sets) b.oom = 1;
    int n = 0;
    for (int i = 0; !b.oom && i < p->mod_count; i++)
        if (p->mods[i].on) mods[n++] = &p->mods[i];
    if (!b.oom) qsort(mods, (size_t)n, sizeof *mods, by_mod_id);
    for (int i = 0; !b.oom && i < n; i++) {
        const CatProfileMod *m = mods[i];
        const int row = cat_find_installed(m->id);
        unsigned v[3];
        // A profile written by hand may name no version: the installed one stands for it.
        const char *version = m->version[0] || row < 0 ? m->version : cat_row(row)->version;
        cat_version_parse(version, v);
        put_escaped(&b, m->id);
        putf(&b, "@%u.%u", v[0], v[1]);
        for (int s = 0; s < m->setting_count; s++) sets[s] = &p->settings[m->first_setting + s];
        qsort(sets, (size_t)m->setting_count, sizeof *sets, by_key);
        int written = 0;
        for (int s = 0; s < m->setting_count; s++) {
            if (is_default(row, sets[s]->key, sets[s]->value)) continue;
            put(&b, written++ ? "," : ":", 1);
            put_escaped(&b, sets[s]->key);
            put(&b, "=", 1);
            put_escaped(&b, sets[s]->value);
        }
        put(&b, "\n", 1);
    }
    if (order_length(p) > 1) {   // of one mod it says nothing
        for (int i = 0, written = 0; i < p->order_count; i++) {
            if (listed_off(p, p->order[i])) continue;
            put(&b, written++ ? "," : ">", 1);
            put_escaped(&b, p->order[i]);
        }
        put(&b, "\n", 1);
    }
    free(mods);
    free(sets);
    return take(&b);
}

// ---- the set code: Crockford base32
static const char kAlphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

void cat_set_code(const char *canonical, char out[CAT_SET_CODE]) {
    uint8_t d[32];
    sha256(canonical, strlen(canonical), d);
    uint64_t v = 0;
    for (int i = 0; i < 5; i++) v = v << 8 | d[i];
    char c[8];
    for (int i = 0; i < 8; i++) c[i] = kAlphabet[v >> (35 - 5 * i) & 31];
    snprintf(out, CAT_SET_CODE, "XCX-%.4s-%.4s", c, c + 4);
}
int cat_profile_set_code(const CatProfile *p, char out[CAT_SET_CODE]) {
    char *text = cat_profile_canonical(p);
    out[0] = 0;
    if (!text) return 0;
    cat_set_code(text, out);
    free(text);
    return 1;
}
