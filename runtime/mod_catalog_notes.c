// The notes for a mod's author read from its folder and put into the menu's words (mod_catalog_notes.h). The rules are
// mod_notes.c's; here are the files, the texts, and one question to the game itself: whether it takes the settings page and the rules.
#include "mod_catalog_notes.h"
#include "mod_json.h"
#include "mod_page.h"
#include "mod_rules.h"
#include "mod_screen_row.h"
#include "mod_state.h"
#include "mod_was.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "ui_text.h"
#include "wasm_check.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int cat_notes_folder_ok(const char *id) {
    size_t n = id ? strlen(id) : 0;
    if (!n || n > MOD_LIMIT_ID || id[0] < 'a' || id[0] > 'z') return 0;
    return strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789._-") == n;
}

// A file of the folder, when it has at most limit bytes; of a bigger one only the size (mod_notes.h). "" when it can't be
// read; NULL: not there.
static char *file_of(const char *dir, const char *name, size_t limit, size_t *n) {
    char path[4400];
    *n = 0;
    if (snprintf(path, sizeof path, "%s/%s", dir, name) >= (int)sizeof path) return NULL;
    const int64_t size = plat_file_size(path);
    if (size < 0) return NULL;
    uint64_t got = 0;
    char *text = (uint64_t)size <= limit ? (char *)plat_file_read(path, &got) : NULL;
    if (text) return *n = (size_t)got, text;
    if ((uint64_t)size > limit) *n = limit + 1;
    return calloc(1, 4);
}

static void reason(char *out, size_t cap, const char *w) {   // a reader's own words, on one line
    size_t o = 0;
    for (; *w && o + 1 < cap; w++) out[o++] = (unsigned char)*w < 0x20 || *w == 0x7f ? '?' : *w;
    while (*w && o && ((unsigned char)out[o - 1] & 0xc0) == 0x80) o--;   // a cut leaves whole characters
    if (*w && o && (unsigned char)out[o - 1] >= 0xc0) o--;
    out[o] = 0;
}

// An old name the game skips: a note, unless one says so already. where is the entry ("was.settings.speed"), a note's key
// may lead further into it.
static void old_name(void *ctx, const char *where, const char *why) {
    ModNotes *out = ctx;
    const size_t n = strlen(where);
    if (!strcmp(why, "unknown key")) return;   // mod_notes.c looks at every key
    for (int i = 0; i < out->count; i++) {
        const char *key = out->note[i].key;
        if (out->note[i].file == MOD_FILE_JSON && !strncmp(key, where, n) && (!key[n] || (strcmp(where, "was") && strchr(".[", key[n])))) return;
    }
    if (out->count == MOD_NOTES_MAX) {
        out->more++;
        return;
    }
    ModNote *x = &out->note[out->count++];
    memset(x, 0, sizeof *x);
    x->severity = MOD_NOTE_WARN, x->code = MOD_NOTE_WAS, x->effect = MOD_EFFECT_ENTRY, x->times = 1;
    reason(x->key, sizeof x->key, where);
    reason(x->a, sizeof x->a, why);
}

// One more note of a whole part that is lost, at its place in mod.json, among the others in the order of the file. at: the path; why: the
// reader's words.
static ModNote *refused(const char *json, size_t n, ModNotes *out, int code, int effect, const char *at, const char *why) {
    ModNote x;
    memset(&x, 0, sizeof x);
    x.severity = MOD_NOTE_ERROR, x.code = (uint8_t)code, x.effect = (uint8_t)effect, x.times = 1;
    mod_notes_line(json, n, at, &x.line, &x.col);
    reason(x.key, sizeof x.key, at);
    reason(x.a, sizeof x.a, why);
    if (out->count == MOD_NOTES_MAX) out->count--, out->more++;
    int i = out->count++;
    for (; i > 0; i--) {
        const ModNote *p = &out->note[i - 1];
        if (p->file == MOD_FILE_JSON && p->line && (p->line < x.line || (p->line == x.line && p->col <= x.col))) break;
        out->note[i] = *p;
    }
    out->note[i] = x;
    return &out->note[i];
}

// The key the reader's words begin with, `"shown_when" names no field ...`, when it is one of the object at `at`: the path goes to it.
static void to_key(const char *json, size_t n, char *at, size_t cap, const char *why) {
    const size_t len = strlen(at), k = *why == '"' ? strcspn(why + 1, "\"") : 0;
    int line, col;
    if (!k || len + k + 2 > cap) return;
    snprintf(at + len, cap - len, ".%.*s", (int)k, why + 1);
    if (!mod_notes_line(json, n, at, &line, &col)) at[len] = 0;
}

// The page's own reader has the last word on "settings": what it refuses and the notes don't explain is one more note.
// Of a page it takes, "was" is asked the same.
static void settings_too(const char *json, size_t n, ModNotes *out) {
    for (int i = 0; i < out->count; i++)
        if (out->note[i].effect == MOD_EFFECT_PAGE || (out->note[i].effect == MOD_EFFECT_FILE && out->note[i].file == MOD_FILE_JSON)) return;
    ModView *view = calloc(1, sizeof *view);
    ModPageText *text = NULL;
    char why[400] = "";
    const int page = view ? mod_page_from_json(json, n, view, &text, why, sizeof why) : 0;
    if (page > 0) mod_was_free(mod_was_parse(json, n, view, old_name, out));
    if (page < 0) {
        // "settings: fields[2]: \"shown_when\" names ...": the place first, where there is one (mod_page.c, refuse)
        char at[300] = "settings";
        const char *w = !strncmp(why, "settings: ", 10) ? why + 10 : why, *say = strstr(w, ": ");
        if (say && (!strncmp(w, "fields[", 7) || !strncmp(w, "sections[", 9) || !strncmp(w, "text.", 5)))
            snprintf(at, sizeof at, "settings.%.*s", (int)(say - w), w), w = say + 2;
        to_key(json, n, at, sizeof at, w);
        refused(json, n, out, MOD_NOTE_SETTINGS, MOD_EFFECT_PAGE, at, w);
    }
    mod_page_text_free(text);
    free(view);
}

// The same of the rules: what a line of "if", "do" or "else" names after its first word, and everything else mod_notes.c has no rule for.
static void rules_too(const char *id, const char *json, size_t n, ModNotes *out) {
    for (int i = 0; i < out->count; i++)
        if (out->note[i].file == MOD_FILE_JSON && (out->note[i].effect == MOD_EFFECT_RULES || out->note[i].effect == MOD_EFFECT_STATE ||
                                                   out->note[i].effect == MOD_EFFECT_FILE)) return;
    char why[400], at[MOD_RULES_AT];
    if (mod_rules_check(id, why, sizeof why, at) >= 0) return;
    const char *w = why, *of = strstr(at, "].");   // of a line, `rule 1, do 2 "add chian 1": ` first: the note's place says it
    const char *say = of && at[strlen(at) - 1] == ']' ? strstr(w, "\": ") : NULL;
    if (say) w = say + 3;
    refused(json, n, out, MOD_NOTE_RULES, MOD_EFFECT_RULES, at, w);
}

// "requires" that names what the game doesn't have keeps the whole mod out. A list that can't be read is mod_notes.c's.
// So does a file that breaks before its "requires": the game can't tell what the mod needs, and its note says so.
static void requires_too(const char *id, const char *json, size_t n, ModNotes *out) {
    char why[400];
    const int unmet = mod_requires_unmet(id, why, sizeof why);
    for (int i = 0; i < out->count && unmet; i++)
        if (out->note[i].file == MOD_FILE_JSON && out->note[i].effect == MOD_EFFECT_FILE) out->note[i].effect = MOD_EFFECT_MOD;
    if (unmet == 1) refused(json, n, out, MOD_NOTE_REQUIRES, MOD_EFFECT_MOD, "requires", why);
}

// What is wrong with a .wasm file: 0, or the note's code with, for MOD_NOTE_WASM_FILE, the reason in why.
// name (or NULL): an export the module may have. *has: whether a good one has it.
static int wasm_wrong(const char *path, char *why, size_t cap, const char *name, int *has) {
    const int64_t size = plat_file_size(path);
    if (size < 0) return MOD_NOTE_SCRIPT_MISSING;
    if (size > 1 << 20) return MOD_NOTE_SCRIPT_BIG;   // wasm_check.c's
    uint64_t n = 0;
    uint8_t *data = size ? plat_file_read(path, &n) : NULL;
    WasmChecked m;
    const int ok = data && wasm_check(data, (size_t)n, &m, why, cap);
    if (ok) {
        for (int i = 0; name && wasm_export_names[i]; i++)
            if (!strcmp(wasm_export_names[i], name)) *has = (int)(m.exports >> i & 1);
        free(m.bytes);
    }
    else if (!data) snprintf(why, cap, "it is empty or can't be read");
    free(data);
    return ok ? 0 : MOD_NOTE_WASM_FILE;
}

// The script beside the mod's files, as the Lua host takes it.
static int script_file(const char *dir, const char *name) {
    char path[4400], why[200];
    if (snprintf(path, sizeof path, "%s/%s", dir, name) >= (int)sizeof path) return MOD_SCRIPT_UNKNOWN;
    if (strstr(name, ".wasm")) return wasm_wrong(path, why, sizeof why, NULL, NULL) ? MOD_SCRIPT_UNKNOWN : MOD_SCRIPT_OK;   // mod_notes.c, script_ok: only at the end
    const int64_t size = plat_file_size(path);
    if (size < 0) return MOD_SCRIPT_MISSING;
    if (size > 65536) return MOD_SCRIPT_BIG;   // mod_package.c: mod_internal.h's MOD_SOURCE_LIMIT
    uint64_t n = 0;
    unsigned char *text = plat_file_read(path, &n);
    const int state = !text ? MOD_SCRIPT_UNKNOWN : n && text[0] == 27 ? MOD_SCRIPT_COMPILED : MOD_SCRIPT_OK;
    free(text);
    return state;
}

static int script_state(const char *dir, const ModNotesFiles *f) {
    char name[64];
    return mod_notes_script(f, name, sizeof name) ? script_file(dir, name) : MOD_SCRIPT_UNKNOWN;
}

// A mod whose mod.json names a .wasm the game can't use is left out whole, also with a mod.ini beside it or a mistake in mod.json:
// the name is looked for as wasm_make.c files_of does. at: "script", "draw" or "menu.screen".
static void wasm_too(const char *dir, const char *json, size_t n, const char *at, ModNotes *out) {
    char name[64], path[4400], why[200];
    size_t in = n;
    const char *from = strcmp(at, "menu.screen") ? json : json_object(json, n, "menu", &in);
    const size_t len = from && json_copy(from, in, from == json ? at : "screen", name, sizeof name) ? strlen(name) : 0;
    if (len <= 5 || strcmp(name + len - 5, ".wasm") || strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789_-") != len - 5 ||
        snprintf(path, sizeof path, "%s/%s", dir, name) >= (int)sizeof path) return;
    const int code = wasm_wrong(path, why, sizeof why, NULL, NULL);
    if (!code) return;
    ModNote *x = refused(json, n, out, code, MOD_EFFECT_MOD, at, code == MOD_NOTE_WASM_FILE ? why : name);
    if (code == MOD_NOTE_SCRIPT_BIG) reason(x->b, sizeof x->b, "1 MB");
}

// "draw", as mod_draw.c module_of reads it: with another name, or without "wasm-draw", nothing is drawn and the rest of the mod loads.
static void draw_too(const char *dir, const char *json, size_t n, ModNotes *out) {
    char name[64] = "", script[64] = "", path[4400], bad[200];
    int draws = 0;
    if (!json_has(json, n, "draw")) return;
    const size_t len = json_copy(json, n, "draw", name, sizeof name) ? strlen(name) : 0;
    if (len <= 5 || strcmp(name + len - 5, ".wasm") || strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789_-") != len - 5) {
        refused(json, n, out, MOD_NOTE_DRAW_NAME, MOD_EFFECT_VALUE, "draw", name);
        return;
    }
    if (!json_lists(json, json + n, "requires", "wasm-draw")) refused(json, n, out, MOD_NOTE_DRAW_REQUIRES, MOD_EFFECT_VALUE, "draw", "");
    if (!json_copy(json, n, "script", script, sizeof script) || strcmp(script, name)) wasm_too(dir, json, n, "draw", out);   // one file for both: said once
    // a good module without a draw only costs the box (mod_draw.c open_mod)
    if (snprintf(path, sizeof path, "%s/%s", dir, name) < (int)sizeof path && !wasm_wrong(path, bad, sizeof bad, "draw", &draws) && !draws)
        refused(json, n, out, MOD_NOTE_DRAW_NONE, MOD_EFFECT_VALUE, "draw", "");
}

// "menu": without a row (mod_screen.c read_row) the rest of the mod loads, but its file is asked for all the same (wasm_make.c files_of).
static void menu_too(const char *dir, const char *json, size_t n, ModNotes *out) {
    ModScreenRow r;
    char script[64] = "", draw[64] = "", path[4400], bad[200];
    const char *why;
    int page = 0;
    if (!mod_screen_row_read(json, n, &r, &why)) {
        if (why) refused(json, n, out, MOD_NOTE_MENU, MOD_EFFECT_VALUE, "menu", why);
    } else if (snprintf(path, sizeof path, "%s/%s", dir, r.file) < (int)sizeof path && !wasm_wrong(path, bad, sizeof bad, "screen_open", &page) && !page)   // with it come the other two (wasm_check.c)
        refused(json, n, out, MOD_NOTE_MENU, MOD_EFFECT_VALUE, "menu.screen", "its module has no page (screen_open, screen_input and screen_draw)");   // mod_screen.c load
    json_copy(json, n, "script", script, sizeof script), json_copy(json, n, "draw", draw, sizeof draw);
    if (strcmp(r.file, script) && strcmp(r.file, draw)) wasm_too(dir, json, n, "menu.screen", out);   // one file for more than one: said once
}

// The Lua host opens nothing through a link (mod_package.c snapshot), though the game's other readers do. A mod of one script is
// often a link to the author's work folder. 1 when there is one in the way of its script.
static int links_too(const char *dir, const ModNotesFiles *f, ModNotes *out) {
    char path[4400], script[64] = "";
    const char *part[4] = {"", "mod.ini", f->ini ? NULL : "mod.json", script};
    snprintf(path, sizeof path, "%s/mod.ini", dir);
    const int ini = f->ini || plat_fs_kind(path) == PLAT_FS_LINK;
    if (!mod_notes_script(f, script, sizeof script) && !ini) return 0;
    for (int i = 0; i < 4; i++) {
        if (!part[i] || (i && !*part[i]) || snprintf(path, sizeof path, "%s%s%s", dir, i ? "/" : "", part[i]) >= (int)sizeof path ||
            plat_fs_kind(path) != PLAT_FS_LINK) continue;
        if (out->count == MOD_NOTES_MAX) out->count--, out->more++;
        ModNote *x = &out->note[out->count++];
        memset(x, 0, sizeof *x);
        x->severity = MOD_NOTE_ERROR, x->code = MOD_NOTE_SCRIPT_LINK, x->effect = MOD_EFFECT_SCRIPT, x->times = 1;
        x->file = ini ? MOD_FILE_INI : MOD_FILE_JSON;
        reason(x->a, sizeof x->a, i ? part[i] : f->folder);
        return 1;
    }
    return 0;
}

// A mod.json that isn't JSON can still run its script: the Lua host finds its keys without reading the rest
// (mod_package.c json_manifest, whose questions these are). 1 when it does.
static int script_runs(const char *dir, const ModNotesFiles *f) {
    const char *s = f->json, *end = s + f->json_n, *v;
    char name[64];
    size_t n = 0;
    int str = 0;
    if (f->ini || f->json_n > MOD_NOTES_SCRIPT_JSON_BYTES || memchr(s, 0, f->json_n)) return 0;
    if ((v = json_value(s, end, "id", &str, &n)) && (!str || n != strlen(f->folder) || memcmp(v, f->folder, n))) return 0;
    if ((v = json_value(s, end, "api", &str, &n)) && (str || n != 1 || (*v != '1' && *v != '2'))) return 0;
    if ((v = json_value(s, end, "coop", &str, &n)) &&
        !(str && ((n == 6 && !memcmp(v, "shared", 6)) || (n == 5 && (!memcmp(v, "local", 5) || !memcmp(v, "never", 5)))))) return 0;
    if (!(v = json_value(s, end, "script", &str, &n)) || !str || n >= sizeof name) return 0;
    const size_t stem = json_script_stem(v, n);
    if (!stem) return 0;
    for (size_t i = 0; i < stem; i++)
        if (!((v[i] >= 'a' && v[i] <= 'z') || (v[i] >= '0' && v[i] <= '9') || v[i] == '_' || v[i] == '-')) return 0;
    memcpy(name, v, n);
    name[n] = 0;
    if (n - stem == 5 && (!json_lists(s, end, "requires", "wasm-mods") || ((v = json_value(s, end, "api", &str, &n)) && *v != '2'))) return 0;   // .wasm
    return script_file(dir, name) == MOD_SCRIPT_OK;
}

int cat_notes_read_disk(const char *id, ModNotes *out) {
    char dir[4300];
    memset(out, 0, sizeof *out);
    const char *root = romfs_mods_dir();
    if (!root || !cat_notes_folder_ok(id) || snprintf(dir, sizeof dir, "%s/%s", root, id) >= (int)sizeof dir) return 0;
    ModNotesFiles f = {.folder = id};
    char *json = NULL, *ini;
    f.json = json = file_of(dir, "mod.json", MOD_NOTES_JSON_BYTES, &f.json_n);
    f.ini = ini = file_of(dir, "mod.ini", MOD_NOTES_INI_BYTES, &f.ini_n);
    f.script = script_state(dir, &f);
    mod_notes_check(&f, out);
    if (json && f.json_n <= MOD_NOTES_JSON_BYTES) {
        settings_too(json, f.json_n, out);
        rules_too(id, json, f.json_n, out);
        requires_too(id, json, f.json_n, out);
        wasm_too(dir, json, f.json_n, "script", out);
        draw_too(dir, json, f.json_n, out);
        menu_too(dir, json, f.json_n, out);
    }
    const int linked = links_too(dir, &f, out);
    for (int i = 0; i < out->count && !linked; i++)
        if (out->note[i].effect == MOD_EFFECT_FILE && f.json && script_runs(dir, &f)) out->note[i].effect = MOD_EFFECT_ALL_BUT_SCRIPT;
    free(json);
    free(ini);
    return out->count;
}


static UiTextId kind_text(const char *kind) {
    static const struct { const char *kind; UiTextId id; } k[] = {
        {"text", UI_CAT_NOTE_KIND_TEXT}, {"whole", UI_CAT_NOTE_KIND_WHOLE},
        {"bool", UI_CAT_NOTE_KIND_BOOL}, {"list", UI_CAT_NOTE_KIND_LIST}, {"object", UI_CAT_NOTE_KIND_OBJECT},
        {"text-or-list", UI_CAT_NOTE_KIND_TEXT_LIST}, {"text-or-object", UI_CAT_NOTE_KIND_TEXT_OBJECT}, {"option", UI_CAT_NOTE_KIND_OPTION}};
    for (size_t i = 0; i < sizeof k / sizeof *k; i++)
        if (!strcmp(k[i].kind, kind)) return k[i].id;
    return UI_CAT_NOTE_KIND_TEXT;
}

void cat_note_text(const ModNote *n, char *out, size_t cap) {
    // each text fills in a, then b or fix (mod_notes.h says which a code has)
#define T(code) [MOD_NOTE_##code] = UI_CAT_NOTE_##code
    static const UiTextId what[MOD_NOTE_CODES] = {
        T(JSON_EMPTY), T(JSON_TOP), T(JSON_COMMA), T(JSON_LAST_COMMA), T(JSON_KEY), T(JSON_COLON), T(JSON_VALUE), T(JSON_QUOTE),
        T(JSON_CONTROL), T(JSON_ESCAPE), T(JSON_NUMBER), T(JSON_COMMENT), T(JSON_OPEN), T(JSON_AFTER), T(JSON_DEEP), T(FILE_BIG),
        T(FILE_NUL), T(FILE_BOM), T(FILE_UTF8), T(UNKNOWN), T(MISSPELLED), T(IN_CARD), T(NOT_IN_CARD), T(TWICE), T(MISSING), T(TYPE),
        T(LONG), T(EMPTY_TEXT), T(MANY), T(FEW), T(RANGE), T(WORD), T(ID), T(NAME), T(TAG), T(LINK), T(PICTURE), T(WEBP), T(VERSION),
        T(FORM), T(NUMBERED), T(SETTINGS), [MOD_NOTE_WAS] = UI_CAT_CHECK_WAS,
        [MOD_NOTE_RULES] = UI_CAT_CHECK_RULES, [MOD_NOTE_REQUIRES] = UI_CAT_CHECK_REQUIRES, T(FOLDER_ID), T(SCRIPT_NAME), T(SCRIPT_MISSING), T(SCRIPT_BIG), T(SCRIPT_COMPILED), [MOD_NOTE_SCRIPT_LINK] = UI_CAT_CHECK_SCRIPT_LINK,
        [MOD_NOTE_WASM_REQUIRES] = UI_CAT_CHECK_WASM_REQUIRES, [MOD_NOTE_WASM_API] = UI_CAT_CHECK_WASM_API,
        [MOD_NOTE_WASM_FILE] = UI_CAT_CHECK_WASM_FILE, [MOD_NOTE_DRAW_NAME] = UI_CAT_CHECK_DRAW_NAME, [MOD_NOTE_DRAW_REQUIRES] = UI_CAT_CHECK_DRAW_REQUIRES, [MOD_NOTE_DRAW_NONE] = UI_CAT_CHECK_DRAW_NONE, [MOD_NOTE_MENU] = UI_CAT_CHECK_MENU, T(INI_LINE)};
#undef T
    static const UiTextId does[MOD_EFFECTS] = {
        UI_CAT_NOTE_DOES_NONE, UI_CAT_NOTE_DOES_CUT, UI_CAT_NOTE_DOES_DEFAULT, UI_CAT_NOTE_DOES_VALUE, UI_CAT_NOTE_DOES_ENTRY,
        UI_CAT_NOTE_DOES_SAVES, UI_CAT_NOTE_DOES_PAGE, UI_CAT_NOTE_DOES_RULES, UI_CAT_NOTE_DOES_STATE, UI_CAT_NOTE_DOES_SCRIPT,
        UI_CAT_NOTE_DOES_FILE, UI_CAT_CHECK_DOES_ALL_BUT_SCRIPT, UI_CAT_NOTE_DOES_MOD};
    if (!cap) return;
    out[0] = 0;
    if (!n || n->code == MOD_NOTE_NO_CODE || n->code >= MOD_NOTE_CODES || n->effect >= MOD_EFFECTS) return;
    UiTextId id = what[n->code];
    const char *a = n->a, *b = n->fix[0] ? n->fix : n->b;
    if (n->code == MOD_NOTE_WORD) id = n->fix[0] ? UI_CAT_NOTE_WORD_LIKELY : n->b[0] ? UI_CAT_NOTE_WORD_LIST : id;
    if (n->code == MOD_NOTE_FILE_BOM && n->file == MOD_FILE_JSON) id = UI_CAT_NOTE_FILE_BOM_JSON;
    if (n->code == MOD_NOTE_FOLDER_ID && n->effect == MOD_EFFECT_NONE) id = UI_CAT_CHECK_OTHER_ID;
    if (n->code == MOD_NOTE_TYPE) a = menu_text(kind_text(n->a));
    int w = snprintf(out, cap, menu_text(id), a, b);
    // nothing is lost: said only where the key as a whole is passed over
    const int skipped = n->code >= MOD_NOTE_UNKNOWN && n->code <= MOD_NOTE_NOT_IN_CARD;
    if (w > 0 && (size_t)w < cap && (n->effect != MOD_EFFECT_NONE || skipped))
        // a reader's own words end without a period (all of them English); the other sentences bring theirs
        snprintf(out + w, cap - (size_t)w, "%s %s", (n->code == MOD_NOTE_SETTINGS || n->code == MOD_NOTE_RULES || n->code == MOD_NOTE_WASM_FILE || n->code == MOD_NOTE_MENU) && out[w - 1] != '.' ? "." : "", menu_text(does[n->effect]));
}

void cat_note_place(const ModNote *n, char *out, size_t cap) {
    const char *file = n->file == MOD_FILE_INI ? "mod.ini" : "mod.json";
    char line[80];
    if (n->line) snprintf(line, sizeof line, menu_text(UI_CAT_NOTE_AT_LINE), file, n->line);
    else snprintf(line, sizeof line, "%s", file);
    char at[80 + MOD_NOTE_KEY + 4];
    snprintf(at, sizeof at, "%s%s%s", line, n->key[0] ? ": " : "", n->key);
    if (n->times > 1) snprintf(out, cap, menu_text(UI_CAT_NOTE_TIMES), at, n->times);
    else snprintf(out, cap, "%s", at);
}
