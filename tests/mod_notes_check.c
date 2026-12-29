// The notes for a mod's author (runtime/mod_notes.c, mod_catalog_notes.c) beside the game's own readers of the card and
// the settings page, for tests/mod_notes_test.py.
//
//   mod_notes_check <mods folder> <lang> <folder>...
// For each folder: "mod <folder> card=<0|1> page=<1|0|-1>", then one line per note, tab separated:
// "note <severity> <code> <effect> <file> <line> <col> <times> <key> <a> <b> <fix> <place> <text>"
//   mod_notes_check <mods folder> fuzz <seed> <rounds> <folder>...
// Changes each folder's files at random and asks again, in memory: "bad <round> <why>" when the notes and a reader disagree
#include "mod_catalog_notes.h"
#include "mod_catalog_card.h"
#include "mod_page.h"
#include "mod_settings.h"
#include "mod_rules.h"
#include "ui_text.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// mod_was.c gives the settings file its reader of old names; no settings file here
void mod_settings_names(const ModSettingsNames *names) { (void)names; }

static const char *mods_dir, *lang = "en";
const char *romfs_mods_dir(void) { return mods_dir; }
// where a listed mod's pictures are (mod_catalog_paths.c): no list here
const CatRow *cat_row(int i) { return (void)i, NULL; }
int cat_source_file(int row, const char *rel, char *out, size_t cap) { return (void)row, (void)rel, (void)out, (void)cap, 0; }
int cat_remote_path(const char *id, const char *rel, char *out, size_t cap) { return (void)id, (void)rel, (void)out, (void)cap, 0; }
unsigned cfg_version(void) { return 1; }
const char *cfg_value(const char *name) { return strcmp(name, "XCX_MENU_LANG") ? NULL : lang; }
const char *ov_language(void) { return lang; }
void rt_log(const char *fmt, ...) { (void)fmt; }
void rt_fatal(const char *fmt, ...) { fprintf(stderr, "%s\n", fmt), exit(3); }
void rt_mods_shutdown(void) {}
int mod_rules_check(const char *folder, char *why, size_t cap, char *at) { return (void)folder, (void)why, (void)cap, (void)at, 1; }   // mod_check_test.py's

int mod_requires_unmet(const char *folder, char *why, size_t cap) { return (void)folder, (void)why, (void)cap, 0; }   // the same

static char *slurp(const char *dir, const char *name, size_t *n) {
    char path[2000];
    snprintf(path, sizeof path, "%s/%s/%s", mods_dir, dir, name);
    FILE *f = fopen(path, "rb");
    *n = 0;
    if (!f) return NULL;
    char *b = malloc((3u << 20) + 1);
    *n = fread(b, 1, 3u << 20, f);
    fclose(f);
    return b;
}
static int card_of(const char *json, size_t n) {
    static CatRow r;
    cat_card_defaults(&r, "x");
    return cat_card_json(&r, json, n, "en", NULL, NULL);
}
static int page_of(const char *json, size_t n) {
    ModView *v = calloc(1, sizeof *v);
    ModPageText *t = NULL;
    char why[400];
    int r = mod_page_from_json(json, n, v, &t, why, sizeof why);
    mod_page_text_free(t);
    free(v);
    return r;
}

static void why_page(const char *json, size_t n) {
    ModView *v = calloc(1, sizeof *v);
    ModPageText *t = NULL;
    char why[400];
    mod_page_from_json(json, n, v, &t, why, sizeof why);
    printf("unsaid: %s\n", why);
    mod_page_text_free(t);
    free(v);
}
static int has(const ModNotes *n, int effect) {
    for (int i = 0; i < n->count; i++)
        if (n->note[i].effect == effect && n->note[i].file == MOD_FILE_JSON) return 1;
    return 0;
}
static uint32_t rnd_state;
static uint32_t rnd(uint32_t n) {
    rnd_state = rnd_state * 1664525u + 1013904223u;
    return (rnd_state >> 8) % n;
}
// One change: a byte, a piece left out, doubled, or a piece JSON readers trip over.
static size_t change(char *s, size_t n, size_t cap) {
    static const char *const bits[] = {",", "}", "]", "{", "[", "\"", ":", "null", "true", "-1", "1e999", "\\u12", "\\ud800", "\xc3", "\t", "\n", "//",
                                       "\"id\": 5,", "\"x\": [", "0", "{}", "[]", "\"\"", "\xef\xbb\xbf", "\x01"};
    size_t at = n ? rnd((uint32_t)n) : 0, k;
    switch (rnd(4)) {
    case 0: if (n) s[at] = (char)rnd(256); return n;
    case 1:
        k = 1 + rnd(rnd(8) ? 6 : 200);
        if (k > n - at) k = n - at;
        memmove(s + at, s + at + k, n - at - k);
        return n - k;
    case 2:
        k = 1 + rnd(60);
        if (k > n - at) k = n - at;
        if (n + k > cap) return n;
        memmove(s + at + k, s + at, n - at);
        return n + k;
    default: {
        const char *b = bits[rnd(sizeof bits / sizeof *bits)];
        k = strlen(b);
        if (n + k > cap) return n;
        memmove(s + at + k, s + at, n - at);
        memcpy(s + at, b, k);
        return n + k;
    }
    }
}
static int fuzz(int argc, char **argv) {
    static ModNotes notes;
    const int rounds = atoi(argv[4]);
    int bad = 0, refused = 0, unsaid = 0;
    rnd_state = (uint32_t)atoi(argv[3]);
    for (int a = 5; a < argc; a++) {
        size_t n, in;
        char *json = slurp(argv[a], "mod.json", &n), *ini = slurp(argv[a], "mod.ini", &in);
        const size_t cap = n + 4096;
        for (int r = 0; json && r < rounds; r++) {
            char *s = malloc(cap);
            memcpy(s, json, n);
            size_t m = n;
            for (int k = 1 + (int)rnd(3); k; k--) m = change(s, m, cap);
            char *exact = malloc(m ? m : 1);   // no byte past the end: the sanitizer sees a read there
            memcpy(exact, s, m);
            free(s);
            ModNotesFiles f = {.folder = argv[a], .json = exact, .json_n = m, .script = (int)rnd(5)};
            mod_notes_check(&f, &notes);
            char name[64];
            mod_notes_script(&f, name, sizeof name);
            char *more = malloc(m + 64);   // whatever comes after the end must not matter
            memcpy(more, exact, m), memset(more + m, "0\"},:"[rnd(5)], 64);
            static ModNotes again;
            f.json = more;
            mod_notes_check(&f, &again);
            const int past = memcmp(&again, &notes, sizeof notes) != 0;
            free(more);
            const int card = card_of(exact, m), page = page_of(exact, m), broken = has(&notes, MOD_EFFECT_FILE);
            // a 0 byte inside a torn character is the one thing the card's reader takes and the others don't
            const int nul = notes.count && notes.note[0].code == MOD_NOTE_FILE_NUL;
            const char *why = past ? "past the end" : card == broken && !(nul && card) ? "card" : !broken && has(&notes, MOD_EFFECT_PAGE) && page != -1 ? "page" : NULL;
            for (int i = 0; i < notes.count && !why; i++)
                if (notes.note[i].line < 0 || !notes.note[i].code || notes.note[i].code >= MOD_NOTE_CODES) why = "note";
            if (why && ++bad <= 5) {
                printf("bad %s round %d: %s, card %d page %d\n", argv[a], r, why, card, page);
                for (int i = 0; i < notes.count; i++)
                    printf("  %s %s line %d col %d %s | %s\n", mod_note_code_name(notes.note[i].code), mod_note_effect_name(notes.note[i].effect),
                           notes.note[i].line, notes.note[i].col, notes.note[i].key, notes.note[i].a);
                char path[2000];
                snprintf(path, sizeof path, "%s/bad-%d.json", mods_dir, bad);
                FILE *o = fopen(path, "wb");
                if (o) fwrite(exact, 1, m, o), fclose(o);
            }
            int torn = 0;   // not UTF-8: the note says so, and the page gives its own reason
            for (int i = 0; i < notes.count; i++) torn |= notes.note[i].code == MOD_NOTE_FILE_UTF8;
            refused += page == -1, unsaid += page == -1 && !torn && !broken && !has(&notes, MOD_EFFECT_PAGE);
            if (getenv("UNSAID") && page == -1 && !torn && !broken && !has(&notes, MOD_EFFECT_PAGE)) why_page(exact, m);
            free(exact);
        }
        for (int r = 0; ini && r < rounds; r++) {
            char *s = malloc(in + 4096);
            memcpy(s, ini, in);
            const size_t m = change(s, in, in + 4096);
            char *exact = malloc(m ? m : 1);   // for the sanitizer
            memcpy(exact, s, m);
            free(s);
            ModNotesFiles f = {.folder = argv[a], .ini = exact, .ini_n = m};
            mod_notes_check(&f, &notes);
            free(exact);
        }
        free(json), free(ini);
    }
    printf("fuzz %d bad, %d pages refused, %d of them left to the page's own reason\n", bad, refused, unsaid);
    return bad != 0;
}

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    mods_dir = argv[1];
    if (!strcmp(argv[2], "fuzz")) return fuzz(argc, argv);
    lang = argv[2];
    static ModNotes notes;
    for (int a = 3; a < argc; a++) {
        size_t n;
        char *json = slurp(argv[a], "mod.json", &n);
        cat_notes_read_disk(argv[a], &notes);
        printf("mod %s card=%d page=%d more=%d\n", argv[a], json ? card_of(json, n) : -1, json ? page_of(json, n) : 0, notes.more);
        for (int i = 0; i < notes.count; i++) {
            const ModNote *x = &notes.note[i];
            char place[220], text[900];
            cat_note_place(x, place, sizeof place);
            cat_note_text(x, text, sizeof text);
            printf("note\t%d\t%s\t%s\t%d\t%d\t%d\t%d\t%s\t%s\t%s\t%s\t%s\t%s\n", x->severity, mod_note_code_name(x->code), mod_note_effect_name(x->effect),
                   x->file, x->line, x->col, x->times, x->key, x->a, x->b, x->fix, place, text);
        }
        free(json);
    }
    return 0;
}
