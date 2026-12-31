// Notes for a mod's author (mod_notes.h): one strict walk over mod.json beside a table of what each key takes, and a
// look at mod.ini. Only the C library; the walk goes DEPTH levels deep at most.
#include "mod_notes.h"
#include "text_clean.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEEP MOD_LIMIT_JSON_LEVELS    // levels under the file's own {} (mod_state.c, mod_page.c JSON_DEPTH)
#define DEPTH 64   // past it the card's reader gives the file up too (mod_catalog_card.c JSON_DEPTH)

// ---- the rules
typedef enum {
    K_ANY, K_TEXT, K_WORD, K_FIRST_WORD, K_CATEGORY, K_ID, K_NAME, K_TAG, K_LINK, K_PICTURE, K_ANSWER, K_WHEN, K_FOLDER, K_VERSIONS,
    K_SCRIPT, K_BOOL, K_WHOLE, K_OPTION, K_LIST, K_OBJECT, K_MAP, K_SETTINGS
} Kind;

typedef struct Spec Spec;
enum { KEY_NEED = 1, KEY_NUMBER = 2, KEY_ONCE = 4 };   // must be there; a number of its own (mod_strict.c); a second one is refused
// One row for each key: its name, what it takes, KEY_*.
typedef struct { const char *name; const Spec *v; int flags; } Key;
struct Spec {
    uint8_t kind;
    uint8_t effect;      // of a value that is something else
    uint8_t over;        // of one too long, a list too long
    uint8_t closed;      // K_OBJECT, K_MAP: of a key that is not listed (NONE: skipped)
    uint8_t notes;       // closed, but keys that start "x-" are the author's own
    uint8_t langs;       // K_MAP: the keys are language codes
    uint8_t names;       // K_MAP: the keys are names (mod_rules.c name_ok)
    int lo, hi;          // K_WHOLE: the range; texts: bytes at most in hi (lo 1: not empty); lists, maps: entries
    const char *words;   // K_WORD, K_FIRST_WORD (the first of several, as an action's): "|all|save|"
    const Key *keys;     // K_OBJECT
    const Spec *item;    // K_LIST, K_MAP: each value
    const Spec *text, *object;   // read instead when the value is a text, an object
};

// The rules themselves: what each key takes, from tools/data/mod-check/mod-rules.json (tools/gen_mod_rules.py). The names
// this file uses (TOP, CARD, FIELD, API ...) are that file's types.
#include "mod_notes_rules.inc"

// ---- the walk
typedef struct { const char *key; size_t n; int index; } Step;   // a key (as written), or an entry's number (key NULL)
#define NO_POS ((size_t)-1)   // a note about the file as a whole
typedef struct {
    const char *s, *p, *e;     // the file, the cursor, its end
    int file;                  // MOD_FILE_*
    int bad;                   // the file is not JSON: the walk is over
    int utf8;                  // a byte that is no UTF-8 was met
    size_t utf8_at;
    int has_ini;
    int again;                 // in the second of two such keys: the first counts
    size_t script_at;
    int script_mod, has_names; // mod.json names the script; it has keys that MOD_EFFECT_STATE speaks of
    int wasm, wasm_required;   // the script it names is a .wasm; "requires" has "wasm-mods"
    const char *folder;
    Step at[DEPTH + 4];
    int depth;
    char top[24];              // the file's own key the walk is in, its escapes read
    size_t top_n;
    ModNotes *out;
    size_t pos[MOD_NOTES_MAX];
    uint32_t same[MOD_NOTES_MAX];
} W;

// n bytes of a file's text, safe on one line of a menu: whole characters, '?' for what isn't one, for control
// characters and for those that turn the writing direction; "..." when it was cut.
static void show(char *out, size_t cap, const char *s, size_t n) {
    size_t o = 0;
    for (size_t i = 0; i < n;) {
        size_t len = text_utf8_len(s + i, n - i);
        const unsigned char *u = (const unsigned char *)s + i;
        int hide = !len || u[0] < 0x20 || u[0] == 0x7f || (len == 2 && u[0] == 0xc2 && u[1] < 0xa0) ||
                   (len == 3 && u[0] == 0xe2 && ((u[1] == 0x80 && (u[2] == 0x8e || u[2] == 0x8f || (u[2] >= 0xa8 && u[2] <= 0xae))) ||
                                                 (u[1] == 0x81 && u[2] >= 0xa6 && u[2] <= 0xa9)));
        if (!len) len = 1;
        size_t w = hide ? 1 : len;
        if (o + w + (i + len < n ? 4 : 1) > cap) {
            if (o + 4 <= cap) memcpy(out + o, "...", 3), o += 3;
            break;
        }
        if (hide) out[o] = '?';
        else memcpy(out + o, s + i, len);
        o += w;
        i += len;
    }
    out[o] = 0;
}

static int severity_of(int code, int effect) {
    if (effect >= MOD_EFFECT_SAVES) return MOD_NOTE_ERROR;
    if (effect != MOD_EFFECT_NONE || code == MOD_NOTE_FILE_UTF8) return MOD_NOTE_WARN;
    return MOD_NOTE_INFO;
}

// Where the walk is, "card.points[2]"; the numbers left out (for telling the same mistake in further entries) into *id.
static void place(const W *w, char *out, uint32_t *id) {
    char full[(DEPTH + 4) * 40 + 8];
    size_t o = 0;
    uint32_t h = 2166136261u;
    for (int i = 0; i < w->depth; i++) {
        const Step *t = &w->at[i];
        if (t->key) {
            if (o) full[o++] = '.';
            show(full + o, 36, t->key, t->n);
            for (const char *c = full + o; *c; c++) h = (h ^ (unsigned char)*c) * 16777619u;
            h = (h ^ '.') * 16777619u;
            o += strlen(full + o);
        } else {
            o += (size_t)snprintf(full + o, 16, "[%d]", t->index);
            h = (h ^ '[') * 16777619u;
        }
    }
    full[o] = 0;
    *id = h;
    if (o < MOD_NOTE_KEY) {
        memcpy(out, full, o + 1);
        return;
    }
    size_t from = o - (MOD_NOTE_KEY - 4);   // its end says more than its start
    while ((full[from] & 0xc0) == 0x80) from++;
    snprintf(out, MOD_NOTE_KEY, "...%s", full + from);
}

static void drop(W *w, int i) {
    ModNotes *o = w->out;
    size_t n = (size_t)(--o->count - i);
    memmove(&o->note[i], &o->note[i + 1], n * sizeof o->note[0]);
    memmove(&w->pos[i], &w->pos[i + 1], n * sizeof w->pos[0]);
    memmove(&w->same[i], &w->same[i + 1], n * sizeof w->same[0]);
}

static ModNote *note(W *w, const char *at, int code, int effect, const char *a, const char *b);

// The same with what to write instead (NULL: not known).
static ModNote *note_fix(W *w, const char *at, int code, int effect, const char *a, const char *b, const char *fix) {
    ModNotes *o = w->out;
    if (effect == MOD_EFFECT_STATE && !w->has_names) effect = MOD_EFFECT_VALUE;
    ModNote n;
    memset(&n, 0, sizeof n);
    uint32_t id;
    place(w, n.key, &id);
    snprintf(n.a, sizeof n.a, "%s", a ? a : "");
    snprintf(n.b, sizeof n.b, "%s", b ? b : "");
    snprintf(n.fix, sizeof n.fix, "%s", fix ? fix : "");
    n.code = (uint8_t)code, n.effect = (uint8_t)effect, n.file = (uint8_t)w->file, n.times = 1;
    n.severity = (uint8_t)severity_of(code, effect);
    for (const char *c = n.a; *c; c++) id = (id ^ (unsigned char)*c) * 16777619u;
    id ^= (uint32_t)code << 24;
    for (int i = 0; i < o->count; i++)
        if (w->same[i] == id && o->note[i].code == code && o->note[i].file == n.file && !strcmp(o->note[i].a, n.a)) {
            if (o->note[i].times < 1000000) o->note[i].times++;
            return &o->note[i];
        }
    if (o->count == MOD_NOTES_MAX) {
        o->more++;
        int least = -1;
        for (int i = o->count - 1; i >= 0; i--)
            if (o->note[i].severity < n.severity && (least < 0 || o->note[i].severity < o->note[least].severity)) least = i;
        if (least < 0) return NULL;
        drop(w, least);
    }
    const int i = o->count++;
    o->note[i] = n;
    w->pos[i] = at ? (size_t)(at - w->s) : NO_POS;
    w->same[i] = id;
    return &o->note[i];
}
static ModNote *note(W *w, const char *at, int code, int effect, const char *a, const char *b) {
    return note_fix(w, at, code, effect, a, b, NULL);
}

// The first mistake in the JSON itself: the walk stops here, and the notes found before it go (the file isn't used
// anyway, and one thing to put right is clearer than several).
static int broken(W *w, const char *at, int code, const char *a) {
    if (w->bad) return 0;
    w->bad = 1;
    w->out->count = w->out->more = 0;
    if (w->utf8) at = w->s + w->utf8_at, code = MOD_NOTE_FILE_UTF8, a = NULL;
    w->depth = 0;
    note(w, at, code, MOD_EFFECT_FILE, a, NULL);
    return 0;
}

static void ws(W *w) {
    while (w->p < w->e && (*w->p == ' ' || *w->p == '\t' || *w->p == '\r' || *w->p == '\n')) w->p++;
}
static int comment(const W *w) { return w->e - w->p >= 2 && w->p[0] == '/' && (w->p[1] == '/' || w->p[1] == '*'); }

// A text's value: the characters it stands for in buf (cut), its whole length in n, plain 0 when it held an escape.
typedef struct { const char *at, *raw; size_t raw_n, n; int plain; char buf[512]; } Str;
static void keep(Str *t, const char *s, size_t n) {
    if (t->n + n < sizeof t->buf) memcpy(t->buf + t->n, s, n), t->buf[t->n + n] = 0;
    else if (t->n < sizeof t->buf) t->buf[t->n] = 0;
    t->n += n;
}
static int hex4(const char *p, unsigned *v) {
    *v = 0;
    for (int i = 0; i < 4; i++) {
        const char c = p[i];
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return 0;
        *v = *v << 4 | (unsigned)d;
    }
    return 1;
}
static int escape(W *w, Str *t) {   // at the backslash
    const char *b = w->p;
    const size_t left = (size_t)(w->e - b);
    static const char from[] = "\"\\/bfnrt", to[] = "\"\\/\b\f\n\r\t";
    char shown[16];
    const char *k = left > 1 && b[1] ? strchr(from, b[1]) : NULL;
    if (k) return keep(t, to + (k - from), 1), w->p += 2, 1;
    unsigned u, lo;
    if (left >= 6 && b[1] == 'u' && hex4(b + 2, &u)) {
        w->p += 6;
        if (u >= 0xd800 && u <= 0xdbff && left >= 12 && b[6] == '\\' && b[7] == 'u' && hex4(b + 8, &lo) && lo >= 0xdc00 && lo <= 0xdfff) {
            u = 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00);
            w->p += 6;
        }
        if (!u || (u >= 0xd800 && u <= 0xdfff)) {   // no character: it costs this text only (mod_catalog_card.c str)
            show(shown, sizeof shown, b, 6);
            note(w, b, MOD_NOTE_JSON_ESCAPE, MOD_EFFECT_VALUE, shown, NULL);
            keep(t, "\xef\xbf\xbd", 3);
            return 1;
        }
        {
            char c[4];
            size_t n = u < 0x80 ? 1 : u < 0x800 ? 2 : u < 0x10000 ? 3 : 4;
            if (n == 1) c[0] = (char)u;
            else {
                unsigned v = u;
                for (size_t i = n; i-- > 1; v >>= 6) c[i] = (char)(0x80 | (v & 63));
                c[0] = (char)((n == 2 ? 0xc0 : n == 3 ? 0xe0 : 0xf0) | v);
            }
            keep(t, c, n);
            return 1;
        }
    }
    if (left < 2) return broken(w, t->at, MOD_NOTE_JSON_QUOTE, NULL);
    show(shown, sizeof shown, b, b[1] == 'u' ? (left < 6 ? left : 6) : 1 + (text_utf8_len(b + 1, left - 1) ? text_utf8_len(b + 1, left - 1) : 1));
    return broken(w, b, MOD_NOTE_JSON_ESCAPE, shown);
}
static int string(W *w, Str *t) {   // at its opening quote
    t->at = w->p++, t->raw = w->p, t->n = 0, t->plain = 1, t->buf[0] = 0;
    while (w->p < w->e && *w->p != '"') {
        const unsigned char c = (unsigned char)*w->p;
        if (c == '\n' || c == '\r') return broken(w, t->at, MOD_NOTE_JSON_QUOTE, NULL);
        if (c < 0x20) return broken(w, w->p, MOD_NOTE_JSON_CONTROL, NULL);
        if (c == '\\') {
            t->plain = 0;
            if (!escape(w, t)) return 0;
            continue;
        }
        size_t len = text_utf8_len(w->p, (size_t)(w->e - w->p));
        if (!len) {
            if (!w->utf8) w->utf8 = 1, w->utf8_at = (size_t)(w->p - w->s);
            len = 1;   // as the card's reader steps: the next may be the closing quote
        }
        keep(t, w->p, len);
        w->p += len;
    }
    if (w->p >= w->e) return broken(w, t->at, MOD_NOTE_JSON_QUOTE, NULL);
    t->raw_n = (size_t)(w->p - t->raw);
    w->p++;
    return 1;
}

static int list_has(const char *words, const char *s, size_t n) {
    char t[40];
    if (!n || n > 32 || memchr(s, '|', n) || memchr(s, 0, n)) return 0;
    snprintf(t, sizeof t, "|%.*s|", (int)n, s);
    return strstr(words, t) != NULL;
}

// How far apart two words are: letters added, left out, changed or swapped with the next; case and '_' '-' don't count.
static int fold(char *out, const char *s, size_t n) {
    int o = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '_' || s[i] == '-' || s[i] == ' ') continue;
        if (o == 24) return -1;
        out[o++] = s[i] >= 'A' && s[i] <= 'Z' ? (char)(s[i] + 32) : s[i];
    }
    return o;
}
static int apart(const char *a, size_t an, const char *b, size_t bn) {
    char x[24], y[24];
    int d[25][25];
    const int n = fold(x, a, an), m = fold(y, b, bn);
    if (n < 0 || m < 0) return 99;
    for (int i = 0; i <= n; i++) d[i][0] = i;
    for (int k = 0; k <= m; k++) d[0][k] = k;
    for (int i = 1; i <= n; i++)
        for (int k = 1; k <= m; k++) {
            int v = d[i - 1][k - 1] + (x[i - 1] != y[k - 1]);
            if (d[i - 1][k] + 1 < v) v = d[i - 1][k] + 1;
            if (d[i][k - 1] + 1 < v) v = d[i][k - 1] + 1;
            if (i > 1 && k > 1 && x[i - 1] == y[k - 2] && x[i - 2] == y[k - 1] && d[i - 2][k - 2] + 1 < v) v = d[i - 2][k - 2] + 1;
            d[i][k] = v;
        }
    return d[n][m];
}
static int near_enough(const char *s, size_t n, const char *t, size_t tn, int *best) {
    const int far = apart(s, n, t, tn);
    if (far > (tn < 4 ? 0 : tn < 7 ? 1 : 2) || far >= *best) return 0;
    *best = far;
    return 1;
}
static const char *likely(const Key *keys, const char *s, size_t n) {
    const char *got = NULL;
    int best = 99;
    for (; n <= 32 && keys && keys->name; keys++)
        if (near_enough(s, n, keys->name, strlen(keys->name), &best)) got = keys->name;
    return got;
}
static void likely_word(const char *words, const char *s, size_t n, char *out, size_t cap) {
    int best = 99;
    out[0] = 0;
    for (const char *p = words + 1; n <= 32 && *p;) {
        const size_t k = strcspn(p, "|");
        if (near_enough(s, n, p, k, &best)) snprintf(out, cap, "%.*s", (int)k, p);
        p += k + (p[k] != 0);
    }
}

static int low(char c) { return c >= 'a' && c <= 'z'; }
static int id_char(char c) { return low(c) || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'; }
static int id_ok(const char *s, size_t n, size_t max) {
    if (!n || n > max || !low(s[0])) return 0;
    for (size_t i = 0; i < n; i++)
        if (!id_char(s[i])) return 0;
    return 1;
}
static int plain_ok(const char *s, size_t n) {
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)s[i] < 0x20 || s[i] == '"' || s[i] == '\\' || s[i] == 0x7f) return 0;
    return 1;
}
// "<field>=<option>" (mod_state.c): both ids of a settings page
static int when_ok(const char *s, size_t n, int option) {
    const char *eq = memchr(s, '=', n);
    if (!eq) return !option && id_ok(s, n, 64);
    return id_ok(s, (size_t)(eq - s), 64) && id_ok(eq + 1, n - (size_t)(eq - s) - 1, 64);
}
static int setting_ok(const char *s, size_t n) { return n > 9 && !memcmp(s, "@setting:", 9) && when_ok(s + 9, n - 9, 0); }
static int answer_ok(const char *s, size_t n) {
    if (n > 63) return 0;
    if ((n == 5 && !memcmp(s, "never", 5)) || (n == 6 && !memcmp(s, "always", 6)) || setting_ok(s, n)) return 1;
    return id_ok(s, n, 63) && memchr(s, '.', n) && s[n - 1] != '.';
}
static int folder_ok(const char *s, size_t n) {   // mod_state.c variant_path_ok
    if (n <= 9 || n >= 100 || memcmp(s, "variants/", 9)) return 0;
    int parts = 0;
    for (size_t i = 0; i < n;) {
        size_t e = i, stem = 0;
        while (e < n && s[e] != '/') e++;
        if (e == i || s[e - 1] == '.' || !(low(s[i]) || (s[i] >= '0' && s[i] <= '9')) || ++parts > 4) return 0;
        for (size_t k = i; k < e; k++)
            if (!id_char(s[k])) return 0;
        while (i + stem < e && s[i + stem] != '.') stem++;
        if ((stem == 3 && (!memcmp(s + i, "con", 3) || !memcmp(s + i, "prn", 3) || !memcmp(s + i, "aux", 3) || !memcmp(s + i, "nul", 3))) ||
            (stem == 4 && (!memcmp(s + i, "com", 3) || !memcmp(s + i, "lpt", 3)) && s[i + 3] >= '1' && s[i + 3] <= '9')) return 0;
        i = e + 1;
        if (e < n && i == n) return 0;
    }
    return 1;
}
// A file or folder name of n bytes that Windows keeps for a device, whatever follows its first dot: con, nul.png, com1.
static int device_name(const char *s, size_t n) {
    size_t stem = 0;
    while (stem < n && s[stem] != '.') stem++;
    if (stem == 3) return !memcmp(s, "con", 3) || !memcmp(s, "prn", 3) || !memcmp(s, "aux", 3) || !memcmp(s, "nul", 3);
    return stem == 4 && (!memcmp(s, "com", 3) || !memcmp(s, "lpt", 3)) && s[3] >= '0' && s[3] <= '9';
}
static int picture_ok(const char *s, size_t n) {   // mod_catalog_paths.c cat_card_path_ok
    if (n < 5 || n > 128 || s[0] == '/') return 0;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || strchr("_./-", s[i])) || (s[i] == '.' && i + 1 < n && s[i + 1] == '.'))
            return 0;
    for (size_t i = 0, e; i < n; i = e + 1) {
        for (e = i; e < n && s[e] != '/';) e++;
        if (e == i || device_name(s + i, e - i)) return 0;
    }
    return !memcmp(s + n - 4, ".png", 4) || !memcmp(s + n - 4, ".jpg", 4);
}
static int link_ok(const char *s, size_t n) {   // mod_catalog_card.c cat_card_link_ok
    char clean[257];
    if (n <= 8 || n > 256 || memcmp(s, "https://", 8) || memchr(s, ' ', n) || memchr(s, 0, n)) return 0;
    memcpy(clean, s, n), clean[n] = 0;
    text_clean(clean, 0);
    return strlen(clean) == n && !memcmp(clean, s, n);   // nothing in it that a text on screen may not have
}
static int script_ok(const char *s, size_t n) {   // mod_package.c json_manifest
    if (n >= 64) return 0;
    const size_t stem = n > 4 && !memcmp(s + n - 4, ".lua", 4) ? n - 4 : n > 5 && !memcmp(s + n - 5, ".wasm", 5) ? n - 5 : 0;
    if (!stem) return 0;
    for (size_t i = 0; i < stem; i++)
        if (!(low(s[i]) || (s[i] >= '0' && s[i] <= '9') || s[i] == '_' || s[i] == '-')) return 0;
    return 1;
}
static int three_numbers(const char *s, size_t n) {   // mod_package.c version
    int dots = 0, digits = 0;
    if (!n || n > 31) return 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '.') {
            if (!digits || ++dots > 2) return 0;
            digits = 0;
        } else if (s[i] >= '0' && s[i] <= '9') digits++;
        else return 0;
    }
    return dots == 2 && digits;
}

static const char *kind_name(const Spec *s) {
    switch (s->kind) {
    case K_BOOL: return "bool";
    case K_WHOLE: return "whole";
    case K_OPTION: return "option";
    case K_LIST: return s->text ? "text-or-list" : "list";
    case K_OBJECT: case K_MAP: case K_SETTINGS: return "object";
    default: return s->object ? "text-or-object" : "text";
    }
}
static const char *str_int(char *b, size_t cap, long long v) {
    snprintf(b, cap, "%lld", v);
    return b;
}

static int top_level(const W *w, const char *key) {   // the walk is at the value of the file's own key
    return !w->again && w->file == MOD_FILE_JSON && w->depth == 1 && w->at[0].key && w->at[0].n == strlen(key) && !memcmp(w->at[0].key, key, w->at[0].n);
}

static void check_text(W *w, const Spec *s, const Str *t) {
    char a[MOD_NOTE_ARG], b[MOD_NOTE_ARG];
    const char *v = t->buf;
    const size_t n = t->n;
    const int fits = n < sizeof t->buf;
    int effect = s == &API && !w->script_mod ? MOD_EFFECT_VALUE : s->effect;
    show(a, 64, t->raw, t->raw_n);
    if (s == &CAPABILITY && !w->again && t->raw_n == 9 && !memcmp(t->raw, "wasm-mods", 9)) w->wasm_required = 1;
    if (w->script_mod && t->plain) {   // the Lua host reads these too (mod_package.c), but none with an escape in it
        if (top_level(w, "coop")) effect = MOD_EFFECT_SCRIPT;
        if (top_level(w, "api")) effect = t->plain ? MOD_EFFECT_SCRIPT : MOD_EFFECT_DEFAULT;
        if (top_level(w, "id") && w->folder && (n != strlen(w->folder) || memcmp(v, w->folder, n))) {
            note_fix(w, t->at, MOD_NOTE_FOLDER_ID, MOD_EFFECT_SCRIPT, a, NULL, w->folder);
            return;
        }
        if (top_level(w, "version") && n <= 31 && !three_numbers(v, n) && (n > 9 || !n || strspn(v, "0123456789") != n)) {
            note(w, t->at, MOD_NOTE_VERSION, MOD_EFFECT_DEFAULT, a, NULL);
            return;
        }
    }
    // The mod's flags, rules and saved values go by its id, so any will do until another mod that is on has the same one (mod_ids.c).
    // A folder's name that is too long for them needs another id.
    if (!w->script_mod && t->plain && top_level(w, "id") && w->folder && strlen(w->folder) <= (size_t)TOP_ID.hi &&
        id_ok(v, n, (size_t)TOP_ID.hi) && strcmp(v, w->folder)) {
        note_fix(w, t->at, MOD_NOTE_FOLDER_ID, MOD_EFFECT_NONE, a, NULL, w->folder);
        return;
    }
    switch (s->kind) {
    case K_ANY: case K_SETTINGS: return;
    case K_TEXT:
        if (s->lo && !n) note(w, t->at, MOD_NOTE_EMPTY_TEXT, s->effect, NULL, NULL);
        else if (s->hi && n > (size_t)s->hi) note(w, t->at, MOD_NOTE_LONG, s->over, str_int(b, sizeof b, s->hi), NULL);
        else if (s->effect == MOD_EFFECT_PAGE)   // one line: mod_page.c text_ok
            for (size_t i = 0; i < n && fits; i++)
                if ((unsigned char)v[i] < 0x20 || v[i] == 0x7f) {
                    note(w, t->at, MOD_NOTE_JSON_CONTROL, s->effect, NULL, NULL);
                    break;
                }
        return;
    case K_WORD: case K_FIRST_WORD: case K_CATEGORY: {
        const char *words = s->kind == K_CATEGORY ? CATEGORY_WORDS : s->words;
        size_t from = 0, len = n;
        if (s->lo && !n) {
            note(w, t->at, MOD_NOTE_EMPTY_TEXT, effect, NULL, NULL);
            return;
        }
        if (s->kind == K_FIRST_WORD) {   // as mod_rules.c tokens() reads it; the rest of the text is that file's business
            const size_t have = fits ? n : sizeof t->buf - 1;
            while (from < have && v[from] == ' ') from++;
            for (len = 0; from + len < have && (id_char(v[from + len]) || v[from + len] == ':' || v[from + len] == '/');) len++;
            show(a, 64, v + from, len);
            if (!len) show(a, 64, t->raw, t->raw_n);   // it starts with something else
        }
        if ((fits || s->kind == K_FIRST_WORD) && list_has(words, v + from, len)) return;
        char fix[MOD_NOTE_ARG];
        likely_word(words, v + from, fits ? len : 99, fix, sizeof fix);
        b[0] = 0;
        if (s->kind != K_CATEGORY) {   // a few: name them all
            size_t o = 0;
            for (const char *p = s->words + 1; *p && o + 4 < sizeof b; p++) {
                if (*p != '|') b[o++] = *p;
                else if (p[1]) b[o++] = ',', b[o++] = ' ';
            }
            b[o] = 0;
        }
        note_fix(w, t->at, MOD_NOTE_WORD, s->kind == K_CATEGORY ? MOD_EFFECT_DEFAULT : effect, a, b, fix);
        return;
    }
    case K_ID:
        if (!fits || !id_ok(v, n, (size_t)s->hi) || (s == &REGION_SET && v[n - 1] == '.') ||
            (!t->plain && (s == &TOP_ID || s == &FEATURE || s == &REGION_SET || s == &CAPABILITY)))   // mod_state.c takes these as written
            note(w, t->at, MOD_NOTE_ID, effect, a, NULL);
        return;
    case K_NAME:
        if (s->lo && !n) note(w, t->at, MOD_NOTE_EMPTY_TEXT, effect, NULL, NULL);
        else if (s->hi && t->raw_n > (size_t)s->hi) note(w, t->at, MOD_NOTE_LONG, s->over, str_int(b, sizeof b, s->hi), NULL);
        else if (n && s != &REF && (!plain_ok(t->raw, t->raw_n) || (s != &TABLE && s != &TOP_VERSION && (v[0] == ' ' || t->raw[t->raw_n - 1] == ' '))))
            note(w, t->at, MOD_NOTE_NAME, effect, a, NULL);
        return;
    case K_TAG: {
        int ok = n && n <= 32;
        for (size_t i = 0; ok && i < n; i++) ok = low(v[i]) || (v[i] >= '0' && v[i] <= '9') || v[i] == '-';
        if (!ok) note(w, t->at, MOD_NOTE_TAG, effect, a, NULL);
        return;
    }
    case K_LINK:
        if (!fits || !link_ok(v, n)) note(w, t->at, MOD_NOTE_LINK, effect, NULL, NULL);
        return;
    case K_PICTURE:
        if (fits && picture_ok(v, n)) return;
        note(w, t->at, fits && n > 5 && (!memcmp(v + n - 5, ".webp", 5) || !memcmp(v + n - 5, ".WEBP", 5)) ? MOD_NOTE_WEBP : MOD_NOTE_PICTURE, effect, a, NULL);
        return;
    case K_ANSWER:
        if (!answer_ok(t->raw, t->raw_n)) note(w, t->at, MOD_NOTE_FORM, effect, a, "never, always, <feature>.<name>, @setting:<field>");
        return;
    case K_WHEN:
        if (!when_ok(t->raw, t->raw_n, 1)) note(w, t->at, MOD_NOTE_FORM, effect, a, "<field>=<option>");
        return;
    case K_FOLDER:
        if (!folder_ok(t->raw, t->raw_n)) note(w, t->at, MOD_NOTE_FORM, effect, a, "variants/<name>");
        return;
    case K_VERSIONS:
        if (t->raw_n < 5 || t->raw_n > 11 || strspn(t->raw, "0123456789.") < t->raw_n) note(w, t->at, MOD_NOTE_VERSION, effect, a, NULL);
        return;
    case K_SCRIPT:
        if (!t->plain || !script_ok(v, n)) note(w, t->at, MOD_NOTE_SCRIPT_NAME, effect, a, NULL);
        return;
    case K_OPTION:
        if (!setting_ok(t->raw, t->raw_n)) note(w, t->at, MOD_NOTE_TYPE, effect, "option", NULL);
        return;
    default: note(w, t->at, MOD_NOTE_TYPE, effect, kind_name(s), NULL); return;
    }
}

static void check_number(W *w, const Spec *s, const char *at, const char *t, double x) {
    char a[24], b[24];
    int effect = s->effect;
    // digits where the Lua host wants a text; a sign or a point first and it reads nothing
    if (w->script_mod && *t >= '0' && *t <= '9' && (top_level(w, "coop") || top_level(w, "id"))) effect = MOD_EFFECT_SCRIPT;
    if (s == &API && w->wasm && *t == '1' && !(t[1] >= '0' && t[1] <= '9')) {
        note(w, at, MOD_NOTE_WASM_API, MOD_EFFECT_SCRIPT, NULL, NULL);
        return;
    }
    if (s == &API && !w->script_mod) effect = MOD_EFFECT_VALUE;
    else if (s == &API && (*t < '0' || *t > '9')) effect = MOD_EFFECT_DEFAULT;                 // the host reads digits only,
    else if (s == &API && (*t == '1' || *t == '2') && t[1] && !strchr("0123456789", t[1])) effect = MOD_EFFECT_NONE;   // up to the point
    if (s->kind == K_ANY || s->kind == K_OPTION) return;
    if (s->kind != K_WHOLE) {
        if (s == &REGION_OBJECT) effect = MOD_EFFECT_MOD;   // an old file's bare number (mod_strict.c)
        note(w, at, MOD_NOTE_TYPE, effect, kind_name(s), NULL);
        return;
    }
    const double hi = s->hi < s->lo ? 4294967295.0 : s->hi;   // -1: the biggest a flag or value holds
    const int digits = strspn(t, "0123456789") == strlen(t);
    // mod_state.c jnum: digits up to 32 bits, or the file's names are lost. A game region is held to its own range only after that.
    const int as_u32 = s->hi < s->lo || s == &GAME_REGION, read = !as_u32 || (digits && x <= 4294967295.0);
    if (!(x >= s->lo && x <= hi)) note(w, at, MOD_NOTE_RANGE, s->over && x > hi && read ? s->over : effect, str_int(a, sizeof a, s->lo), str_int(b, sizeof b, (long long)hi));
    else if (x != (double)(long long)x || (as_u32 && !digits)) note(w, at, MOD_NOTE_TYPE, effect, "whole", NULL);
}

// The n bytes at s are a number as JSON has it (mod_catalog_card.c number).
static size_t digits(const char *s, size_t n) {
    size_t i = 0;
    while (i < n && s[i] >= '0' && s[i] <= '9') i++;
    return i;
}
static int number_ok(const char *s, size_t n) {
    size_t i = n && s[0] == '-', k = digits(s + i, n - i);
    if (!k || (s[i] == '0' && k > 1)) return 0;
    i += k;
    if (i < n && s[i] == '.') {
        if (!(k = digits(s + i + 1, n - i - 1))) return 0;
        i += 1 + k;
    }
    if (i < n && (s[i] == 'e' || s[i] == 'E')) {
        i++;
        if (i < n && (s[i] == '+' || s[i] == '-')) i++;
        if (!(k = digits(s + i, n - i))) return 0;
        i += k;
    }
    return i == n;
}

static int value(W *w, const Spec *s, int depth);

// After a value in an object or a list: 1 at the next one, 0 at the closing bracket (stepped over) or when the file is broken.
static int next(W *w, char close, const char *open_at, int first) {
    const char shut[2] = {close, 0}, opened[2] = {*open_at, 0};
    ws(w);
    if (w->p >= w->e) return broken(w, open_at, MOD_NOTE_JSON_OPEN, opened);
    if (*w->p == close) return w->p++, 0;
    if (first) return 1;
    if (*w->p != ',') return broken(w, w->p, comment(w) ? MOD_NOTE_JSON_COMMENT : MOD_NOTE_JSON_COMMA, shut);
    const char *comma = w->p++;
    ws(w);
    if (w->p >= w->e) return broken(w, open_at, MOD_NOTE_JSON_OPEN, opened);
    if (*w->p == close) return broken(w, comma, MOD_NOTE_JSON_LAST_COMMA, shut);
    return 1;
}

static int member(W *w, const char *open_at, int *n, Str *key) {
    if (!next(w, '}', open_at, !*n)) return 0;
    ++*n;
    if (*w->p != '"') return broken(w, w->p, comment(w) ? MOD_NOTE_JSON_COMMENT : MOD_NOTE_JSON_KEY, NULL);
    if (!string(w, key)) return 0;
    ws(w);
    if (w->p >= w->e || *w->p != ':') {
        char a[40];
        show(a, sizeof a, key->raw, key->raw_n);
        return broken(w, key->at, MOD_NOTE_JSON_COLON, a);
    }
    w->p++;
    return 1;
}

static int own_note(const char *s, size_t n) {   // a key the author keeps for itself
    return n && (s[0] == '_' || s[0] == '$' || s[0] == '#' || (n > 1 && (!memcmp(s, "x-", 2) || !memcmp(s, "//", 2))));
}

// mod_state.c, mod_rules.c and mod_package.c compare a key as it is written; the readers of the card, the page and "was" take its
// escapes for the characters they stand for. 1 when the key at the cursor, just read, counts for its reader.
static int key_counts(const W *w, const Str *k) {
    if (k->plain || w->file != MOD_FILE_JSON) return 1;
    char top[24];
    const int deep = w->depth > 0;
    if (deep && w->top_n < sizeof top) memcpy(top, w->top, w->top_n + 1);
    else if (!deep && k->n < sizeof top) memcpy(top, k->buf, k->n + 1);
    else return 0;
    if (w->script_mod && list_has("|name|coop|", top, strlen(top))) return 0;
    return list_has("|name|card|scope|coop|applies|depends|conflicts|settings|was|", top, strlen(top));
}

static const Key *key_of(const Key *keys, const Str *t) {
    for (; keys && keys->name; keys++)
        if (t->n == strlen(keys->name) && !memcmp(t->buf, keys->name, t->n)) return keys;
    return NULL;
}

// The key it likely means, NULL when none is near.
static const char *unknown(W *w, const Spec *s, const Str *k) {
    char a[MOD_NOTE_ARG];
    if (!s->closed ? own_note(k->buf, k->n) : s->notes && k->n >= 2 && !memcmp(k->buf, "x-", 2)) return NULL;
    show(a, 48, k->raw, k->raw_n);
    const char *b = likely(s->keys, k->buf, k->n);
    int code = b ? MOD_NOTE_MISSPELLED : MOD_NOTE_UNKNOWN;
    if (s == &TOP && key_of(CARD.keys, k)) code = MOD_NOTE_IN_CARD, b = NULL;
    else if (s == &CARD && key_of(TOP.keys, k)) code = MOD_NOTE_NOT_IN_CARD, b = NULL;
    note_fix(w, k->at, code, s->closed, a, NULL, b);
    return b;
}

static int peek(const W *w, const char *key, char *c, Str *t);

// "zh-hans" for "zh-Hans": texts under it would show for nobody. Codes the menu has no language for are fine.
static void language(W *w, const Str *k) {
    char a[MOD_NOTE_ARG];
    for (size_t i = 0; i < sizeof LANGUAGES / sizeof *LANGUAGES; i++) {
        const size_t n = strlen(LANGUAGES[i]);
        if ((k->n == n && !memcmp(k->buf, LANGUAGES[i], n)) || k->n > 12 || apart(k->buf, k->n, LANGUAGES[i], n)) continue;
        show(a, 48, k->raw, k->raw_n);
        w->depth--;
        note_fix(w, k->at, MOD_NOTE_MISSPELLED, MOD_EFFECT_NONE, a, NULL, LANGUAGES[i]);
        w->depth++;
    }
}

static int object(W *w, const Spec *s, int depth) {
    const char *open_at = w->p++;
    Str k;
    int n = 0;
    uint64_t seen = 0, said = 0;
    char a[MOD_NOTE_ARG], count_of[24], type = 0;
    if (s == &FIELD) {   // b, i or e: the type decides what "default" and the rest must be
        Str t;
        char c;
        w->p = open_at;
        if (peek(w, "type", &c, &t) && c == '"') type = !strcmp(t.buf, "bool") ? 'b' : !strcmp(t.buf, "integer") ? 'i' : !strcmp(t.buf, "enum") ? 'e' : 0;
        w->p = open_at + 1;
    }
    while (member(w, open_at, &n, &k)) {
        const Key *is = s->kind == K_OBJECT && key_counts(w, &k) ? key_of(s->keys, &k) : NULL;
        if (!w->depth) w->top_n = k.n < sizeof w->top ? k.n : 0, memcpy(w->top, k.buf, w->top_n), w->top[w->top_n] = 0;
        const Spec *v = is ? is->v : s->kind == K_MAP ? s->item : &ANY;
        if (is && type && v == &ANY) {
            const char *name = is->name;
            if (type == 'e') v = !strcmp(name, "options") ? &PAGE_OPTIONS : !strcmp(name, "default") ? &PAGE_FORM : v;
            else if (strcmp(name, "options")) v = type == 'i' ? &PAGE_WHOLE : !strcmp(name, "default") ? &PAGE_BOOL : v;
        }
        w->at[w->depth++] = (Step) {k.raw, k.raw_n, 0};
        if (is) {
            const uint64_t bit = 1ull << (is - s->keys);
            if (seen & bit) note(w, k.at, MOD_NOTE_TWICE, is->flags & KEY_ONCE ? s == &TOP ? MOD_EFFECT_PAGE : s->effect : MOD_EFFECT_NONE, is->name, NULL);
            // of two, the loader takes the first (mod_json.h json_value): the second can't stop the script
            if ((seen & bit) && s == &TOP && (v->effect == MOD_EFFECT_SCRIPT || v == &COOP || v == &TOP_ID)) v = &ANY, w->again = 1;
            if ((seen & bit) && s == &TOP && v == &REQUIRES) w->again = 1;   // for "wasm-mods", which that loader looks for
            seen |= bit;
            if (is->flags & KEY_NUMBER) note(w, k.at, MOD_NOTE_NUMBERED, MOD_EFFECT_MOD, is->name, NULL);
        } else if (s->kind == K_OBJECT) {
            w->depth--;   // named by the note itself
            const char *meant = unknown(w, s, &k);
            for (int i = 0; meant && s->keys[i].name; i++)
                if (s->keys[i].name == meant) said |= 1ull << i;   // not missing as well
            w->depth++;
        } else if (s->kind == K_MAP && s->hi && n == s->hi + 1) {
            note(w, k.at, MOD_NOTE_MANY, s->over, str_int(count_of, sizeof count_of, s->hi), NULL);
        } else if (s->names && (!id_ok(k.raw, k.raw_n, 47) || (k.n >= 6 && !memcmp(k.buf, "event.", 6)))) {
            show(a, 64, k.raw, k.raw_n);
            note(w, k.at, MOD_NOTE_ID, s->effect, a, NULL);
        } else if (s->langs) {
            language(w, &k);
        }
        if (!value(w, v, depth + 1)) return 0;
        w->again = 0;
        w->depth--;
    }
    if (w->bad) return 0;
    if (s->kind == K_MAP && n < s->lo) note(w, open_at, MOD_NOTE_FEW, s->effect, str_int(a, sizeof a, s->lo), NULL);
    for (int i = 0; s->kind == K_OBJECT && s->keys[i].name; i++)
        if ((s->keys[i].flags & KEY_NEED) && !((seen | said) >> i & 1))   // a name the mod's things go by: only that entry goes without
            note(w, open_at, MOD_NOTE_MISSING, s->effect == MOD_EFFECT_STATE ? MOD_EFFECT_ENTRY : s->effect, s->keys[i].name, NULL);
    // Without an "id" the folder's name is the mod's, and the mod state has no room for one this long (mod_state.c, manifest_read).
    for (int i = 0; s == &TOP && w->has_names && w->folder && strlen(w->folder) > (size_t)TOP_ID.hi && s->keys[i].name; i++)
        if (s->keys[i].v == &TOP_ID && !((seen | said) >> i & 1)) note(w, open_at, MOD_NOTE_MISSING, MOD_EFFECT_STATE, s->keys[i].name, NULL);
    static const char *const more[] = {"min", "max", "options"};   // what the field's type needs
    for (int i = type == 'i' ? 0 : 2; i < (type == 'i' ? 2 : type == 'e' ? 3 : 0); i++)
        for (int m = 0; s->keys[m].name; m++)
            if (!strcmp(s->keys[m].name, more[i]) && !((seen | said) >> m & 1)) note(w, open_at, MOD_NOTE_MISSING, s->effect, more[i], NULL);
    return 1;
}

static int list(W *w, const Spec *s, int depth) {
    const char *open_at = w->p++;
    char a[24];
    int n = 0;
    while (next(w, ']', open_at, !n)) {
        const int over = s->kind == K_LIST && s->hi && n >= s->hi;
        if (over && n == s->hi) note(w, w->p, MOD_NOTE_MANY, s->over, str_int(a, sizeof a, s->hi), NULL);
        w->at[w->depth++] = (Step) {NULL, 0, n++};
        if (!value(w, s->kind != K_LIST || over ? &ANY : s->item, depth + 1)) return 0;
        w->depth--;
    }
    if (w->bad) return 0;
    if (s->kind == K_LIST && n < s->lo) note(w, open_at, MOD_NOTE_FEW, s->effect, str_int(a, sizeof a, s->lo), NULL);
    return 1;
}

// Looks ahead in the object at the cursor for its own key (at the file's top level as written, without escapes: key_counts): 1 with the first character of its value in *c, and the value in t
// when it is a text.
static int peek(const W *w, const char *key, char *c, Str *t) {
    ModNotes *none = calloc(1, sizeof *none);
    if (!none) return 0;
    W look = *w;
    look.out = none, look.depth = 0;
    const char *open_at = look.p++;
    Str k;
    int n = 0, found = 0;
    while (!found && member(&look, open_at, &n, &k)) {
        ws(&look);
        if (k.n == strlen(key) && !memcmp(k.buf, key, k.n) && (k.plain || w->depth) && look.p < look.e) {
            *c = *look.p;
            if (*c == '"' && !string(&look, t)) break;
            found = 1;
        } else if (!value(&look, &ANY, 1)) break;
    }
    free(none);
    return found;
}

static int value(W *w, const Spec *s, int depth) {
    ws(w);
    const char *at = w->p;
    if (w->p >= w->e) return broken(w, w->e, MOD_NOTE_JSON_VALUE, NULL);
    const char c = *w->p;
    if (w->has_ini && (s == &SCRIPT || s == &API)) s = &ANY;   // mod.ini says it
    if (c == '"') {
        Str t;
        if (!string(w, &t)) return 0;
        if (s == &SCRIPT) w->script_at = (size_t)(at - w->s);
        if (s->text) s = s->text;
        check_text(w, s, &t);
        return 1;
    }
    if (c == '{' || c == '[') {
        if (depth > DEEP) {
            char a[8];
            str_int(a, sizeof a, DEEP);
            if (depth > DEPTH) return broken(w, at, MOD_NOTE_JSON_DEEP, a);
            if (depth == DEEP + 1) {   // the rest of the game's readers stop here; the card's goes on
                const int was = w->depth;
                w->depth = 1;          // the top key says enough
                note(w, at, MOD_NOTE_JSON_DEEP, MOD_EFFECT_STATE, a, NULL);
                w->depth = was;
            }
        }
        if (c == '{' && s->object) s = s->object;
        if (s->kind == K_SETTINGS && c == '{') {
            Str t;
            char v = 0;
            s = peek(w, "version", &v, &t) && v == '1' ? &PAGE_1 : &PAGE_2;
        }
        const int fits = c == '{' ? s->kind == K_OBJECT || s->kind == K_MAP : s->kind == K_LIST || s->kind == K_OPTION;
        if (!fits && s->kind != K_ANY) {
            int effect = s != &API ? s->effect : w->script_mod ? MOD_EFFECT_DEFAULT : MOD_EFFECT_VALUE;
            note(w, at, MOD_NOTE_TYPE, effect, kind_name(s), NULL);
        }
        return c == '{' ? object(w, fits ? s : &ANY, depth) : list(w, fits ? s : &ANY, depth);
    }
    static const char *const words[] = {"true", "false", "null"};
    for (int i = 0; i < 3; i++) {
        const size_t n = strlen(words[i]);
        if ((size_t)(w->e - w->p) < n || memcmp(w->p, words[i], n)) continue;
        w->p += n;
        if (s->kind == K_ANY || (i < 2 && s->kind == K_BOOL) || (i == 2 && s->kind == K_OPTION)) return 1;
        const int host = w->script_mod && (s == &API || s == &COOP);   // the Lua host takes neither: its usual value
        note(w, at, MOD_NOTE_TYPE, host ? MOD_EFFECT_DEFAULT : s == &API ? MOD_EFFECT_VALUE : s->effect, kind_name(s), NULL);
        return 1;
    }
    if (c == '-' || c == '+' || c == '.' || (c >= '0' && c <= '9')) {
        char t[40];
        size_t n = 0;
        while (w->p + n < w->e && w->p[n] && strchr("+-0123456789.eE", w->p[n])) n++;
        double x = 0;
        snprintf(t, sizeof t, "%.*s", (int)(n < sizeof t ? n : sizeof t - 1), w->p);
        w->p += n;
        if (!number_ok(at, n)) return broken(w, at, MOD_NOTE_JSON_NUMBER, t);
        if (n >= sizeof t || sscanf(t, "%lf", &x) != 1) x = -1;   // as the card's reader: no member takes one that long
        check_number(w, s, at, t, x);
        return 1;
    }
    return broken(w, at, comment(w) ? MOD_NOTE_JSON_COMMENT : MOD_NOTE_JSON_VALUE, NULL);
}

// ---- mod.ini (mod_package.c, manifest): any mistake and the script doesn't run
static void ini_value(W *w, const char *key, const char *v, size_t n) {
    char a[MOD_NOTE_ARG];
    show(a, 64, v, n);
    const int effect = MOD_EFFECT_SCRIPT;
    w->at[w->depth++] = (Step) {key, strlen(key), 0};
    if (!strcmp(key, "id")) {
        if (w->folder && (n != strlen(w->folder) || memcmp(v, w->folder, n))) note_fix(w, v, MOD_NOTE_FOLDER_ID, effect, a, NULL, w->folder);
    } else if (!strcmp(key, "api")) {
        if (n != 1 || (*v != '1' && *v != '2')) note(w, v, MOD_NOTE_WORD, effect, a, "1, 2");
    } else if (!strcmp(key, "language")) {
        if (n != 14 || memcmp(v, "lua55-basic-v1", 14)) note_fix(w, v, MOD_NOTE_WORD, effect, a, "lua55-basic-v1", "lua55-basic-v1");
    } else if (!strcmp(key, "version")) {
        if (!three_numbers(v, n)) note(w, v, MOD_NOTE_VERSION, effect, a, NULL);
    } else if (!strcmp(key, "name")) {
        if (!n) note(w, v, MOD_NOTE_EMPTY_TEXT, effect, NULL, NULL);
        else if (n > 96) note(w, v, MOD_NOTE_LONG, effect, "96", NULL);
    } else if (!strcmp(key, "coop")) {
        if (!list_has("|shared|local|never|", v, n)) note(w, v, MOD_NOTE_WORD, effect, a, "shared, local, never");
    } else {
        int count = 0;
        for (size_t i = 0; n && i <= n;) {   // a,b,c
            size_t e = i;
            while (e < n && v[e] != ',') e++;
            show(a, 64, v + i, e - i);
            if (!id_ok(v + i, e - i, 64)) note(w, v + i, MOD_NOTE_ID, effect, a, NULL);
            else if (count++ == 16) note(w, v + i, MOD_NOTE_MANY, effect, "16", NULL);
            for (size_t k = 0; k < i && e > i;) {   // 4 KB at most, so this stays small
                size_t f = k;
                while (v[f] != ',') f++;
                if (f - k == e - i && !memcmp(v + k, v + i, f - k)) {
                    note(w, v + i, MOD_NOTE_TWICE, effect, a, NULL);
                    break;
                }
                k = f + 1;
            }
            i = e + 1;
        }
    }
    w->depth--;
}

static void ini_file(W *w) {
    unsigned seen = 0;
    for (const char *p = w->p; p < w->e;) {
        const char *nl = memchr(p, '\n', (size_t)(w->e - p)), *line = p;
        size_t n = (size_t)((nl ? nl : w->e) - p);
        p = nl ? nl + 1 : w->e;
        if (n && line[n - 1] == '\r') n--;
        if (!n || line[0] == '#') continue;
        const char *eq = memchr(line, '=', n);
        if (!eq) {
            note(w, line, MOD_NOTE_INI_LINE, MOD_EFFECT_SCRIPT, NULL, NULL);
            continue;
        }
        const size_t kn = (size_t)(eq - line);
        int i = 0;
        while (INI_KEYS[i].name && (strlen(INI_KEYS[i].name) != kn || memcmp(INI_KEYS[i].name, line, kn))) i++;
        if (!INI_KEYS[i].name) {
            char a[MOD_NOTE_ARG];
            show(a, 48, line, kn);
            const char *b = likely(INI_KEYS, line, kn);
            note_fix(w, line, b ? MOD_NOTE_MISSPELLED : MOD_NOTE_UNKNOWN, MOD_EFFECT_SCRIPT, a, NULL, b);
            for (int k = 0; b && INI_KEYS[k].name; k++)
                if (INI_KEYS[k].name == b) seen |= 1u << (k + 16);   // said once: not missing as well
            continue;
        }
        if (seen >> i & 1) note(w, line, MOD_NOTE_TWICE, MOD_EFFECT_SCRIPT, INI_KEYS[i].name, NULL);
        seen |= 1u << i;
        ini_value(w, INI_KEYS[i].name, eq + 1, n - kn - 1);
    }
    for (int i = 0; INI_KEYS[i].name; i++)
        if ((INI_KEYS[i].flags & KEY_NEED) && !((seen | seen >> 16) >> i & 1)) note(w, NULL, MOD_NOTE_MISSING, MOD_EFFECT_SCRIPT, INI_KEYS[i].name, NULL);
}

// ---- both files
static int start(W *w, const char *s, size_t n) {   // 1 when it begins with a byte order mark (stepped over)
    const int bom = n >= 3 && !memcmp(s, "\xef\xbb\xbf", 3);
    w->s = s, w->e = s + n, w->p = s + (bom ? 3 : 0);
    return bom;
}

static void json_file(W *w, size_t n, int bom) {
    if (n > MOD_NOTES_JSON_BYTES) {
        note(w, NULL, MOD_NOTE_FILE_BIG, MOD_EFFECT_FILE, "1 MB", NULL);
        return;
    }
    if (n && memchr(w->s, 0, n)) {
        note(w, NULL, MOD_NOTE_FILE_NUL, MOD_EFFECT_FILE, NULL, NULL);
        return;
    }
    ws(w);
    if (w->p >= w->e) {
        broken(w, NULL, MOD_NOTE_JSON_EMPTY, NULL);
        return;
    }
    if (*w->p != '{') {
        broken(w, w->p, comment(w) ? MOD_NOTE_JSON_COMMENT : MOD_NOTE_JSON_TOP, NULL);
        return;
    }
    static const char *const names[] = {"features", "options", "flags", "regions", "rewards", "rows", "sites", "logic"};
    Str t;
    char c;
    w->script_mod = !w->has_ini && peek(w, "script", &c, &t);
    w->wasm = w->script_mod && c == '"' && t.plain && script_ok(t.buf, t.n) && !strcmp(t.buf + t.n - 5, ".wasm");
    for (size_t i = 0; i < sizeof names / sizeof *names && !w->has_names; i++) w->has_names = peek(w, names[i], &c, &t);
    if (bom) note(w, NULL, MOD_NOTE_FILE_BOM, MOD_EFFECT_NONE, NULL, NULL);   // older versions lose its names
    if (w->script_mod && n > MOD_NOTES_SCRIPT_JSON_BYTES) note(w, NULL, MOD_NOTE_FILE_BIG, MOD_EFFECT_SCRIPT, "64 KB", NULL);
    if (!object(w, &TOP, 0)) return;
    if (w->wasm && !w->wasm_required) {
        w->at[w->depth++] = (Step) {"script", 6, 0};
        note(w, w->s + w->script_at, MOD_NOTE_WASM_REQUIRES, MOD_EFFECT_SCRIPT, NULL, NULL);
        w->depth--;
    }
    ws(w);
    if (w->p < w->e) broken(w, w->p, comment(w) ? MOD_NOTE_JSON_COMMENT : MOD_NOTE_JSON_AFTER, NULL);
    else if (w->utf8) note(w, w->s + w->utf8_at, MOD_NOTE_FILE_UTF8, MOD_EFFECT_NONE, NULL, NULL);
}

// The notes in the order of the files, each with its line and column: one more pass over the text.
static int before(const W *w, int a, int b) {
    const int fa = w->out->note[a].file, fb = w->out->note[b].file;
    return fa != fb ? fa < fb : w->pos[a] < w->pos[b];
}
// Goes on from *at to the byte `to`, counting lines and characters.
static void count_lines(const char *s, size_t size, size_t *at, size_t to, int *line, int *col) {
    if (!*at && size >= 3 && !memcmp(s, "\xef\xbb\xbf", 3)) *at = 3;
    for (; *at < to && *at < size; ++*at) {
        if (s[*at] == '\n' || (s[*at] == '\r' && !(*at + 1 < size && s[*at + 1] == '\n'))) ++*line, *col = 1;
        else if (((unsigned char)s[*at] & 0xc0) != 0x80) ++*col;
    }
}
static void in_order(W *w, const ModNotesFiles *f) {
    ModNotes *o = w->out;
    for (int i = 1; i < o->count; i++)
        for (int k = i; k > 0 && before(w, k, k - 1); k--) {
            const ModNote n = o->note[k];
            const size_t p = w->pos[k];
            o->note[k] = o->note[k - 1], w->pos[k] = w->pos[k - 1];
            o->note[k - 1] = n, w->pos[k - 1] = p;
        }
    int line = 1, col = 1, file = MOD_FILE_JSON;
    size_t at = 0;
    for (int i = 0; i < o->count; i++) {
        ModNote *n = &o->note[i];
        if (n->file != file) file = n->file, line = col = 1, at = 0;
        if (w->pos[i] == NO_POS) continue;
        const char *s = file == MOD_FILE_INI ? f->ini : f->json;
        const size_t size = file == MOD_FILE_INI ? f->ini_n : f->json_n;
        count_lines(s, size, &at, w->pos[i], &line, &col);
        n->line = line, n->col = col;
    }
}

void mod_notes_check(const ModNotesFiles *f, ModNotes *out) {
    memset(out, 0, sizeof *out);
    W w;
    memset(&w, 0, sizeof w);
    w.out = out, w.folder = f->folder, w.has_ini = f->ini != NULL, w.script_at = NO_POS;
    if (f->json) {
        const int bom = start(&w, f->json, f->json_n);
        json_file(&w, f->json_n, bom);
    }
    const int json_script = w.script_mod && !w.bad && w.script_at != NO_POS;
    if (f->ini) {
        w.file = MOD_FILE_INI, w.bad = 0, w.depth = 0;
        const int bom = start(&w, f->ini, f->ini_n);
        if (f->ini_n > MOD_NOTES_INI_BYTES) note(&w, NULL, MOD_NOTE_FILE_BIG, MOD_EFFECT_SCRIPT, "4 KB", NULL);
        else if (f->ini_n && memchr(f->ini, 0, f->ini_n)) note(&w, NULL, MOD_NOTE_FILE_NUL, MOD_EFFECT_SCRIPT, NULL, NULL);
        else {
            if (bom) note(&w, NULL, MOD_NOTE_FILE_BOM, MOD_EFFECT_SCRIPT, NULL, NULL);
            ini_file(&w);
        }
    }
    char name[64];
    if (f->script > MOD_SCRIPT_OK && (f->ini || json_script) && mod_notes_script(f, name, sizeof name)) {
        w.depth = 0;
        note(&w, json_script ? w.s + w.script_at : NULL,
             f->script == MOD_SCRIPT_BIG ? MOD_NOTE_SCRIPT_BIG : f->script == MOD_SCRIPT_COMPILED ? MOD_NOTE_SCRIPT_COMPILED : MOD_NOTE_SCRIPT_MISSING,
             MOD_EFFECT_SCRIPT, name, f->script == MOD_SCRIPT_BIG ? "64 KB" : NULL);
    }
    in_order(&w, f);
}

int mod_notes_script(const ModNotesFiles *f, char *out, size_t cap) {
    if (cap) out[0] = 0;
    if (f->ini) return snprintf(out, cap, "main.lua") < (int)cap;
    if (!f->json || f->json_n > MOD_NOTES_JSON_BYTES) return 0;
    W w;
    memset(&w, 0, sizeof w);
    start(&w, f->json, f->json_n);
    ws(&w);
    Str t;
    char c;
    if (w.p >= w.e || *w.p != '{' || !peek(&w, "script", &c, &t) || c != '"' || !t.plain || !script_ok(t.buf, t.n)) return 0;
    return snprintf(out, cap, "%s", t.buf) < (int)cap;
}

// ---- a path's place
// The value at the cursor, then the part of it that path names: 1 found, 0 not all of it. *at: the last value reached.
static int locate(W *w, const char *path, size_t *at) {
    for (;;) {
        ws(w);
        if (w->p >= w->e) return 0;
        *at = (size_t)(w->p - w->s);
        if (*path == '.') path++;
        if (!*path) return 1;
        const char *open_at = w->p, *rest = NULL, *go = NULL;
        const int in_list = *path == '[';
        int n = 0, want = -1, used = 0;
        Str k;
        if (*w->p != (in_list ? '[' : '{') || (in_list && (sscanf(path, "[%d]%n", &want, &used) != 1 || !used))) return 0;
        w->p++;
        while (in_list ? next(w, ']', open_at, !n) : member(w, open_at, &n, &k)) {
            if (in_list ? n++ == want : !strncmp(path, k.buf, k.n) && k.n < sizeof k.buf && (!path[k.n] || strchr(".[", path[k.n]))) {
                const char *after = path + (in_list ? (size_t)used : k.n);
                if (after >= rest || !rest) rest = after, go = w->p;   // the longest key that fits, the last of equal ones
            }
            if (!value(w, &ANY, 1)) break;
        }
        if (!go) return 0;
        w->p = go, w->bad = 0, path = rest;
    }
}

int mod_notes_line(const char *json, size_t n, const char *path, int *line, int *col) {
    *line = *col = 1;
    ModNotes *none = calloc(1, sizeof *none);
    if (!none) return 0;
    W w;
    memset(&w, 0, sizeof w);
    w.out = none;
    start(&w, json, n);
    size_t to = 0, at = 0;
    const int found = locate(&w, path, &to);
    count_lines(json, n, &at, to, line, col);
    free(none);
    return found;
}

// ---- names
const char *mod_note_code_name(int code) {
    static const char *const names[] = {
        "none", "json-empty", "json-top", "json-comma", "json-last-comma", "json-key", "json-colon", "json-value", "json-quote", "json-control",
        "json-escape", "json-number", "json-comment", "json-open", "json-after", "json-deep", "file-big", "file-nul", "file-bom", "file-utf8",
        "unknown-key", "misspelled-key", "key-belongs-in-card", "key-not-in-card", "key-twice", "key-missing", "wrong-type", "too-long", "empty-text",
        "too-many", "too-few", "out-of-range", "unknown-word", "bad-id", "bad-name", "bad-tag", "bad-link", "bad-picture", "webp-picture",
        "bad-version", "bad-form", "own-number", "settings-refused", "old-name-skipped", "rules-refused", "requires-unmet", "id-not-folder", "bad-script-name", "script-missing", "script-big",
        "script-compiled", "script-link", "wasm-requires", "wasm-api", "wasm-file", "bad-draw-name", "draw-requires", "draw-none", "menu-refused", "ini-line"};
    _Static_assert(sizeof names / sizeof *names == MOD_NOTE_CODES, "a name for each ModNoteCode");
    return code >= 0 && code < MOD_NOTE_CODES ? names[code] : names[0];
}
const char *mod_note_effect_name(int effect) {
    static const char *const names[] = {"none", "cut", "default", "value", "entry", "saves", "settings", "rules", "names", "script", "file", "all-but-script", "mod"};
    _Static_assert(sizeof names / sizeof *names == MOD_EFFECTS, "a name for each ModNoteEffect");
    return effect >= 0 && effect < MOD_EFFECTS ? names[effect] : names[0];
}
