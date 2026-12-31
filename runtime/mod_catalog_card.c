// The mod.json card (mod_catalog_card.h; for authors: docs/mod-catalog-cards.md): the "card"
// block, "scope", "coop", "applies", "depends" and "conflicts", read into a CatRow. Plain C, no platform calls, so
// tests build it alone.
//
// It walks mod.json itself rather than through mod_page.c's tree: a data mod's mod.json may hold far more values than
// a settings page (rows, regions, sites), and only a few top-level members matter here, the rest is stepped over. The
// walk is strict JSON (a file that isn't gets a plain card, never a refusal of the mod), escapes are decoded (\uXXXX
// too), and every value the card gives is checked on its own: a bad one is dropped with a line for the log. A text that is
// not UTF-8, as an editor saves it in an old Windows encoding, costs that value only.
#include "mod_catalog_card.h"
#include "mod_catalog_source.h"
#include "mod_catalog_deps.h"
#include "mod_ids.h"
#include "text_clean.h"
#include "ui_text.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define JSON_DEPTH 64

typedef struct {
    const char *p, *e;
    int bad;
    CatWarn warn;
    void *ctx;
    char *saves_tr;   // the card's translated "saves_need" sentence: it may come before the key itself
    char *name_tr;    // the card's translated name: "name" itself may come after the card
} J;

// One line for the log, whatever is in the mod's texts it quotes.
static void say(J *j, const char *fmt, ...) {
    if (!j->warn) return;
    char line[200];
    va_list a;
    va_start(a, fmt);
    vsnprintf(line, sizeof line, fmt, a);
    va_end(a);
    text_clean(line, 0);
    j->warn(j->ctx, line);
}

static void ws(J *j) {
    while (j->p < j->e && (*j->p == ' ' || *j->p == '\t' || *j->p == '\r' || *j->p == '\n')) j->p++;
}
static int fail(J *j) {
    j->bad = 1;
    return 0;
}
static int at(J *j, char c) {
    ws(j);
    return j->p < j->e && *j->p == c;
}

static int hex4(J *j, unsigned *v) {
    if (j->e - j->p < 4) return 0;
    *v = 0;
    for (int i = 0; i < 4; i++) {
        char c = *j->p++;
        const int h = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (h < 0) return 0;
        *v = *v << 4 | (unsigned)h;
    }
    return 1;
}

// Output of a string: whole UTF-8 sequences only, so a cut never splits a character.
typedef struct { char *s; size_t n, cap; int cut; } Out;
static void put(Out *o, const char *b, size_t n) {
    if (!o->s) return;
    if (o->cut || o->n + n >= o->cap) {
        o->cut = 1;
        return;
    }
    memcpy(o->s + o->n, b, n);
    o->s[o->n += n] = 0;
}
static void put_code(Out *o, unsigned c) {
    char b[4];
    if (c < 0x80) b[0] = (char)c, put(o, b, 1);
    else if (c < 0x800) b[0] = (char)(0xc0 | c >> 6), b[1] = (char)(0x80 | (c & 63)), put(o, b, 2);
    else if (c < 0x10000)
        b[0] = (char)(0xe0 | c >> 12), b[1] = (char)(0x80 | (c >> 6 & 63)), b[2] = (char)(0x80 | (c & 63)), put(o, b, 3);
    else
        b[0] = (char)(0xf0 | c >> 18), b[1] = (char)(0x80 | (c >> 12 & 63)), b[2] = (char)(0x80 | (c >> 6 & 63)),
        b[3] = (char)(0x80 | (c & 63)), put(o, b, 4);
}

// What is wrong with a string that is JSON: longer than out holds (out keeps the whole characters that fit), or holding
// bytes that are not UTF-8, half a surrogate pair or a zero (U+FFFD stands for each in out).
enum { STR_LONG = 1, STR_BAD = 2 };

// A string at the cursor into out (cap bytes, NUL ended; NULL: stepped over), *flaws STR_* (may be NULL). 0 when it is
// not a JSON string.
static int str(J *j, char *out, size_t cap, int *flaws) {
    Out o = {out, 0, cap, 0};
    int bad = 0;
    if (out && cap) out[0] = 0;
    if (!at(j, '"')) return fail(j);
    j->p++;
    while (j->p < j->e && *j->p != '"') {
        unsigned char c = (unsigned char)*j->p;
        if (c < 0x20) return fail(j);
        if (c == '\\') {
            if (++j->p >= j->e) return fail(j);
            char x = *j->p++;
            unsigned u;
            switch (x) {
            case '"': case '\\': case '/': put(&o, &x, 1); break;
            case 'b': put_code(&o, 8); break;
            case 'f': put_code(&o, 12); break;
            case 'n': put_code(&o, 10); break;
            case 'r': put_code(&o, 13); break;
            case 't': put_code(&o, 9); break;
            case 'u':
                if (!hex4(j, &u)) return fail(j);
                if (u >= 0xd800 && u <= 0xdbff && j->e - j->p >= 6 && j->p[0] == '\\' && j->p[1] == 'u') {
                    const char *second = j->p;
                    unsigned lo;
                    j->p += 2;
                    if (!hex4(j, &lo)) return fail(j);
                    if (lo >= 0xdc00 && lo <= 0xdfff) u = 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00);
                    else j->p = second;   // a character of its own
                }
                if (!u || (u >= 0xd800 && u <= 0xdfff)) bad = 1, u = 0xfffd;
                put_code(&o, u);
                break;
            default: return fail(j);
            }
            continue;
        }
        const size_t len = text_utf8_len(j->p, (size_t)(j->e - j->p));
        if (len) put(&o, j->p, len);
        else bad = 1, put_code(&o, 0xfffd);
        j->p += len ? len : 1;   // of a bad character one byte: the next may be the closing quote
    }
    if (j->p >= j->e) return fail(j);
    j->p++;
    if (flaws) *flaws = (o.cut ? STR_LONG : 0) | (bad ? STR_BAD : 0);
    return 1;
}

static int word(J *j, const char *w) {
    size_t n = strlen(w);
    if ((size_t)(j->e - j->p) < n || memcmp(j->p, w, n)) return 0;
    j->p += n;
    return 1;
}
static int digits(J *j) {
    const char *b = j->p;
    while (j->p < j->e && *j->p >= '0' && *j->p <= '9') j->p++;
    return j->p > b;
}
// A number as JSON has it, of any length. *v (may be NULL) is -1 for one of 40 characters or more, which no member read
// here takes.
static int number(J *j, double *v) {
    ws(j);
    const char *b = j->p;
    if (j->p < j->e && *j->p == '-') j->p++;
    const char *whole = j->p;
    if (!digits(j) || (*whole == '0' && j->p - whole > 1)) return fail(j);
    if (j->p < j->e && *j->p == '.') {
        j->p++;
        if (!digits(j)) return fail(j);
    }
    if (j->p < j->e && (*j->p == 'e' || *j->p == 'E')) {
        j->p++;
        if (j->p < j->e && (*j->p == '+' || *j->p == '-')) j->p++;
        if (!digits(j)) return fail(j);
    }
    if (!v) return 1;
    char t[40];
    const size_t n = (size_t)(j->p - b);
    *v = -1;
    if (n >= sizeof t) return 1;
    memcpy(t, b, n);
    t[n] = 0;
    *v = strtod(t, NULL);
    return 1;
}

// The next member of an object whose '{' is behind the cursor: 1 with its key in key and the cursor at its value, 0
// at the closing '}' (stepped over) or on bad JSON (j->bad).
static int member(J *j, int *count, char *key, size_t cap) {
    if (at(j, '}')) {
        j->p++;
        return 0;
    }
    if (*count) {
        if (!at(j, ',')) return fail(j);
        j->p++;
    }
    if (!str(j, key, cap, NULL) || !at(j, ':')) return fail(j);
    j->p++;
    ++*count;
    return 1;
}
// The next item of a list whose '[' is behind the cursor: 1 at it, 0 at the closing ']' or on bad JSON.
static int item(J *j, int *count) {
    if (at(j, ']')) {
        j->p++;
        return 0;
    }
    if (*count) {
        if (!at(j, ',')) return fail(j);
        j->p++;
    }
    ++*count;
    ws(j);
    return j->p < j->e ? 1 : fail(j);
}
static int open(J *j, char c) {
    if (!at(j, c)) return 0;
    j->p++;
    return 1;
}

static int skip(J *j, int depth) {
    if (depth > JSON_DEPTH) return fail(j);
    ws(j);
    if (j->p >= j->e) return fail(j);
    char key[2];
    int n = 0;
    switch (*j->p) {
    case '{':
        j->p++;
        while (member(j, &n, key, sizeof key))
            if (!skip(j, depth + 1)) return 0;
        return !j->bad;
    case '[':
        j->p++;
        while (item(j, &n))
            if (!skip(j, depth + 1)) return 0;
        return !j->bad;
    case '"': return str(j, NULL, 0, NULL);
    case 't': return word(j, "true") || fail(j);
    case 'f': return word(j, "false") || fail(j);
    case 'n': return word(j, "null") || fail(j);
    default: return number(j, NULL);
    }
}

// A value that should have been of kind what was something else: stepped over, with a line.
static int wrong(J *j, const char *key, const char *what) {
    say(j, "\"%s\" is not %s; left out", key, what);
    return skip(j, 1);
}

// ---- checks on what a card gives
static int id_ok(const char *s) {
    size_t n = strlen(s);
    if (!n || n > 64 || s[0] < 'a' || s[0] > 'z') return 0;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '_' || s[i] == '-' || s[i] == '.')) return 0;
    return 1;
}
static int tag_ok(const char *s) {
    size_t n = strlen(s);
    if (!n || n > 32) return 0;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '-')) return 0;
    return 1;
}
int cat_card_link_ok(const char *s) {
    size_t n = s ? strlen(s) : 0;
    if (n <= 8 || n >= CAT_LINK || strncmp(s, "https://", 8) || strchr(s, ' ')) return 0;
    char clean[CAT_LINK];
    memcpy(clean, s, n + 1);
    text_clean(clean, 0);
    return !strcmp(clean, s);   // nothing in it that a text on screen may not have
}
// A text member of at most cap - 1 bytes: read and cut to whole characters with a line when longer. 1 read; 0 with a
// line and out "" when it is no text.
static int text(J *j, const char *key, char *out, size_t cap) {
    out[0] = 0;
    if (!at(j, '"')) {
        wrong(j, key, "a string");
        return 0;
    }
    int flaws = 0;
    if (!str(j, out, cap, &flaws)) return 0;
    if (flaws & STR_BAD) {
        say(j, "\"%s\" is not UTF-8 text (save mod.json as UTF-8); left out", key);
        out[0] = 0;
        return 0;
    }
    text_clean(out, 0);   // the card's texts are one line
    if (flaws & STR_LONG) say(j, "\"%s\" is longer than %d bytes; cut", key, (int)cap - 1);
    return 1;
}
// The same for one that has to say something: an empty one is left out with a line.
static int some_text(J *j, const char *key, char *out, size_t cap) {
    if (!text(j, key, out, cap)) return 0;
    if (!out[0]) say(j, "\"%s\" is empty; left out", key);
    return out[0] != 0;
}
// An https link member into out (CAT_LINK bytes), which keeps what it holds when the value is none.
static void link_to(J *j, const char *key, char *out) {
    char url[CAT_LINK];
    int flaws = 0;
    if (!at(j, '"')) {
        wrong(j, key, "an https link");
        return;
    }
    if (!str(j, url, sizeof url, &flaws)) return;
    if (flaws || !cat_card_link_ok(url)) say(j, "\"%s\" is not an https link of at most 256 bytes; left out", key);
    else memcpy(out, url, sizeof url);
}

// "points": a list of at most CAT_POINTS strings.
static void points(J *j, char (*out)[CAT_LINE], int *count) {
    int n = 0, got = 0;
    if (!open(j, '[')) {
        wrong(j, "points", "a list");
        return;
    }
    char line[CAT_LINE];
    while (item(j, &n)) {
        if (!some_text(j, "points", line, sizeof line)) {
            if (j->bad) return;
            continue;
        }
        if (got == CAT_POINTS) {
            if (got++ == CAT_POINTS) say(j, "\"points\" holds more than %d; the rest left out", CAT_POINTS);
            continue;
        }
        if (got > CAT_POINTS) continue;   // past the limit: said once above, nothing more is kept
        memcpy(out[got++], line, sizeof line);
    }
    if (!j->bad) *count = got > CAT_POINTS ? CAT_POINTS : got;
}

// text_clean, and whether it changed the text. A version without the character it took out could read as another one.
static int cleaned(char *s) {
    const size_t n = strlen(s);
    char was[CAT_VERSION];
    snprintf(was, sizeof was, "%s", s);
    text_clean(s, 0);
    return n >= sizeof was || strcmp(was, s) != 0;
}

// The mod's own version: one too long to keep, or with a character no version has, is left out, since a part of it could
// read as another version.
static void version_text(J *j, char *out) {
    char s[CAT_VERSION];
    int flaws = 0;
    if (!at(j, '"')) {
        wrong(j, "version", "a string");
        return;
    }
    if (!str(j, s, sizeof s, &flaws)) return;
    if (flaws || cleaned(s)) say(j, "\"version\" is not plain text of at most %d bytes; left out", CAT_VERSION - 1);
    else memcpy(out, s, sizeof s);
}

// An entry's "version" into d->range. One that can't be used sets range_bad and never reads as "any version".
static int range_text(J *j, CatDep *d) {
    int flaws = 0;
    d->range[0] = 0;
    if (!at(j, '"')) {
        d->range_bad = 1;
        return skip(j, 2);
    }
    if (!str(j, d->range, sizeof d->range, &flaws)) return 0;
    d->range_bad = flaws || cleaned(d->range);
    if (d->range_bad) d->range[0] = 0;   // a part of it could read as another range
    return 1;
}

// "depends" / "conflicts": entries {"id", "version"} or a bare id, at most CAT_NEEDS. An entry that names self (the
// mod's own id, NULL: not looked at) is left out.
static void deps(J *j, const char *key, const char *self, CatDep *out, int *count) {
    int n = 0, got = 0;
    if (!open(j, '[')) {
        wrong(j, key, "a list");
        return;
    }
    while (item(j, &n)) {
        CatDep d;
        memset(&d, 0, sizeof d);
        int flaws = 0;
        if (at(j, '"')) {
            if (!str(j, d.id, sizeof d.id, &flaws)) return;
        } else if (open(j, '{')) {
            int m = 0;
            char k[16];
            while (member(j, &m, k, sizeof k)) {
                if (!strcmp(k, "id") && at(j, '"')) {
                    if (!str(j, d.id, sizeof d.id, &flaws)) return;
                } else if (!strcmp(k, "version")) {
                    if (!range_text(j, &d)) return;
                } else if (!skip(j, 2)) return;
            }
            if (j->bad) return;
        } else {
            if (!skip(j, 1)) return;
            say(j, "a \"%s\" entry is neither an id nor {\"id\", \"version\"}; left out", key);
            continue;
        }
        if (flaws || !id_ok(d.id)) {
            say(j, "a \"%s\" entry has no valid mod id; left out", key);
            continue;
        }
        if (self && !strcmp(self, d.id)) {
            say(j, "\"%s\" names the mod itself; left out", key);
            continue;
        }
        if (got == CAT_NEEDS) {
            if (got++ == CAT_NEEDS) say(j, "\"%s\" lists more than %d; the rest left out", key, CAT_NEEDS);
            continue;
        }
        if (got > CAT_NEEDS) continue;
        if (d.range_bad || cat_version_matches("", d.range) < 0)
            say(j, "\"%s\": the \"version\" of %s is not a version range of at most %d bytes; %s", key, d.id, CAT_VERSION - 1,
                self ? "it counts as every version" : "it counts as not met");
        memcpy(d.name, d.id, sizeof d.id);
        d.state = CAT_DEP_MET;   // checked against the rows once they are all known (cat_deps_apply)
        out[got++] = d;
    }
    if (!j->bad) *count = got > CAT_NEEDS ? CAT_NEEDS : got;
}

// A list of picture paths (shots) or one path (cover, icon): a bad one is dropped with a line.
static void path(J *j, const char *key, char *out) {
    char p[CAT_PATH + 32];
    int flaws = 0;
    if (!at(j, '"')) {
        wrong(j, key, "a path");
        return;
    }
    if (!str(j, p, sizeof p, &flaws)) return;
    const size_t pn = strlen(p);
    if (!flaws && pn > 5 && !strcasecmp(p + pn - 5, ".webp")) {   // a clear line for the commonest miss
        say(j, "\"%s\" \"%.60s\": WebP pictures are not read (no decoder); use .png or .jpg; left out", key, p);
        return;
    }
    if (flaws || !cat_card_path_ok(p)) {
        say(j, "\"%s\" \"%.60s\" is not a picture in the mod's folder (lower case, no \"..\", .png/.jpg); left out", key, p);
        return;
    }
    memcpy(out, p, CAT_PATH);
}

// A "saves_need" sentence. One that is too long is left out whole, as the runtime does: half a sentence about the
// player's saves would mislead.
static void saves_text(J *j, const char *key, char out[CAT_SAVES_TEXT]) {
    int flaws = 0;
    out[0] = 0;
    if (!at(j, '"')) {
        wrong(j, key, "a sentence");
        return;
    }
    if (!str(j, out, CAT_SAVES_TEXT, &flaws)) return;
    if (flaws & STR_BAD) say(j, "\"%s\" is not UTF-8 text (save mod.json as UTF-8); left out", key), out[0] = 0;
    else if (flaws) say(j, "\"%s\" is longer than %d bytes; left out", key, CAT_SAVES_TEXT - 1), out[0] = 0;
    text_clean(out, 0);
}

// "saves_need": {"which", "flag", "text"}. The runtime's reader has the last word on it (mod_state.c read_saves_need;
// mod_catalog_source.c asks it), so only what can be seen here is checked.
static void saves_need(J *j, CatRow *r) {
    static const char *const words[] = {"", "every", "new", "marked"};
    char k[16], w[16] = "", flag[MOD_ID_NAME] = "";
    int n = 0;
    r->saves_which = MOD_SAVES_NONE, r->saves_text[0] = 0, r->saves_safe = 0;
    if (!open(j, '{')) {
        wrong(j, "saves_need", "an object");
        return;
    }
    while (member(j, &n, k, sizeof k)) {
        if (!strcmp(k, "which")) text(j, "saves_need.which", w, sizeof w);
        else if (!strcmp(k, "flag")) text(j, "saves_need.flag", flag, sizeof flag);
        else if (!strcmp(k, "text")) saves_text(j, "saves_need.text", r->saves_text);
        else if (!skip(j, 2)) return;
        if (j->bad) return;
    }
    for (int i = MOD_SAVES_EVERY; i <= MOD_SAVES_MARKED; i++)
        if (!strcmp(w, words[i])) r->saves_which = i;
    if ((r->saves_which == MOD_SAVES_MARKED) != (flag[0] != 0)) r->saves_which = MOD_SAVES_NONE;
    r->saves_safe = !strcmp(w, "none") && !flag[0];
    if (r->saves_safe) r->saves_text[0] = 0;   // nothing asks
}

// The card's "text": {lang: {name, tagline, points, saves_need, perf, perf_deck}}; only lang's is kept.
typedef struct {
    char tagline[CAT_LINE];
    char points[CAT_POINTS][CAT_LINE];
    int point_count, has_tagline;
    char perf[CAT_LINE], perf_deck[CAT_LINE];
} Tr;
static void translations(J *j, const char *lang, Tr *tr) {
    int n = 0;
    char l[24];
    if (!open(j, '{')) {
        wrong(j, "text", "an object");
        return;
    }
    while (member(j, &n, l, sizeof l)) {
        if (!at(j, '{')) {
            char key[32];
            snprintf(key, sizeof key, "text.%s", l);
            wrong(j, key, "an object");
            if (j->bad) return;
            continue;
        }
        if (!lang || strcmp(l, lang)) {
            if (!skip(j, 2)) return;
            continue;
        }
        j->p++;
        int m = 0;
        char k[16];
        while (member(j, &m, k, sizeof k)) {
            if (!strcmp(k, "tagline")) tr->has_tagline = text(j, "text.tagline", tr->tagline, sizeof tr->tagline);
            else if (!strcmp(k, "points")) points(j, tr->points, &tr->point_count);
            else if (!strcmp(k, "name") && j->name_tr) text(j, "text.name", j->name_tr, CAT_NAME);
            else if (!strcmp(k, "saves_need") && j->saves_tr) saves_text(j, "text.saves_need", j->saves_tr);
            else if (!strcmp(k, "perf")) text(j, "text.perf", tr->perf, sizeof tr->perf);
            else if (!strcmp(k, "perf_deck")) text(j, "text.perf_deck", tr->perf_deck, sizeof tr->perf_deck);
            else if (!skip(j, 3)) return;
            if (j->bad) return;
        }
    }
}

static void links(J *j, CatRow *r) {
    int n = 0;
    char k[16];
    if (!open(j, '{')) {
        wrong(j, "links", "an object");
        return;
    }
    while (member(j, &n, k, sizeof k)) {
        char *dst = !strcmp(k, "docs") ? r->link_docs : !strcmp(k, "source") ? r->link_source
                                                       : !strcmp(k, "support") ? r->link_support : NULL;
        if (dst) {
            char key[24];
            snprintf(key, sizeof key, "links.%s", k);
            link_to(j, key, dst);
        } else skip(j, 2);
        if (j->bad) return;
    }
}

// One "gallery" entry: a path, or {"file": path, "caption": text, "text": {lang: text}} (the caption in the menu
// language when the entry has one, else the English one). 1 when out holds a usable path.
static int gallery_entry(J *j, const char *lang, char *out, char *caption) {
    out[0] = caption[0] = 0;
    if (at(j, '"')) {
        path(j, "gallery", out);
        return !j->bad && out[0];
    }
    if (!open(j, '{')) {
        wrong(j, "gallery", "a path or an object");
        return 0;
    }
    int n = 0, have_tr = 0;
    char k[16], tr[CAT_LINE] = "";
    while (member(j, &n, k, sizeof k)) {
        if (!strcmp(k, "file")) path(j, "gallery.file", out);
        else if (!strcmp(k, "caption")) text(j, "gallery.caption", caption, CAT_LINE);
        else if (!strcmp(k, "text")) {
            int m = 0;
            char l[24];
            if (!open(j, '{')) {
                wrong(j, "gallery.text", "an object");
                if (j->bad) return 0;
                continue;
            }
            while (member(j, &m, l, sizeof l)) {
                if (!at(j, '"')) wrong(j, "gallery.text", "a string");
                else if (lang && !strcmp(l, lang)) have_tr = text(j, "gallery.text", tr, sizeof tr);
                else if (!skip(j, 4)) return 0;
                if (j->bad) return 0;
            }
        } else if (!skip(j, 3)) return 0;
        if (j->bad) return 0;
    }
    if (have_tr && tr[0]) memcpy(caption, tr, CAT_LINE);
    if (!out[0]) say(j, "a \"gallery\" entry has no usable \"file\"; left out");
    return out[0] != 0;
}

// "gallery" (or "shots", the same list): at most CAT_SHOTS pictures, each with an optional caption. The
// last of the two the card gives wins.
static void gallery(J *j, CatRow *r, const char *key, const char *lang) {
    int m = 0;
    if (!open(j, '[')) {
        wrong(j, key, "a list");
        return;
    }
    r->shot_count = 0;
    memset(r->shot_caption, 0, sizeof r->shot_caption);
    char p[CAT_PATH], cap[CAT_LINE];
    while (item(j, &m)) {
        const int ok = gallery_entry(j, lang, p, cap);
        if (j->bad) break;
        if (!ok) continue;
        if (r->shot_count < CAT_SHOTS) {
            memcpy(r->shots[r->shot_count], p, CAT_PATH);
            memcpy(r->shot_caption[r->shot_count++], cap, CAT_LINE);
        } else if (r->shot_count++ == CAT_SHOTS) say(j, "\"%s\" holds more than %d pictures; the rest left out", key, CAT_SHOTS);
    }
    if (r->shot_count > CAT_SHOTS) r->shot_count = CAT_SHOTS;
}

// "category": one id, or a list of ids (the first is the primary one). An id that is not one of the
// fixed categories counts as Other, with a note (cat_category_of).
static void one_category(J *j, CatRow *r, const char *c, int first) {
    CatCategory k = cat_category_of(c);
    if (k == CAT_CATEGORY_OTHER && strcmp(c, "other"))
        say(j, "\"category\" \"%.30s\" is not one of the catalog's; shown under Other", c);
    if (first) r->category = k, r->cats = 0;
    r->cats |= 1u << k;
}

static void categories(J *j, CatRow *r) {
    char c[40];
    if (at(j, '"')) {
        if (some_text(j, "category", c, sizeof c)) one_category(j, r, c, 1);
        return;
    }
    int m = 0, n = 0;
    if (!open(j, '[')) {
        wrong(j, "category", "an id or a list of ids");
        return;
    }
    while (item(j, &m)) {
        if (some_text(j, "category", c, sizeof c)) one_category(j, r, c, n++ == 0);
        if (j->bad) return;
    }
}

static void card(J *j, CatRow *r, const char *lang) {
    int n = 0;
    char k[16];
    Tr tr;
    memset(&tr, 0, sizeof tr);
    if (!open(j, '{')) {
        wrong(j, "card", "an object");
        return;
    }
    while (member(j, &n, k, sizeof k)) {
        if (!strcmp(k, "author")) {
            char a[CAT_AUTHOR];
            if (some_text(j, "author", a, sizeof a)) memcpy(r->author, a, sizeof a);
        } else if (!strcmp(k, "tagline")) {
            char s[CAT_LINE];
            if (text(j, "tagline", s, sizeof s)) memcpy(r->tagline, s, sizeof s);
        } else if (!strcmp(k, "points")) points(j, r->points, &r->point_count);
        else if (!strcmp(k, "perf")) text(j, "perf", r->perf, sizeof r->perf);
        else if (!strcmp(k, "perf_deck")) text(j, "perf_deck", r->perf_deck, sizeof r->perf_deck);
        else if (!strcmp(k, "category")) categories(j, r);
        else if (!strcmp(k, "tags")) {
            int m = 0;
            if (!open(j, '[')) wrong(j, "tags", "a list");
            else {
                r->tag_count = 0;
                while (item(j, &m)) {
                    char t[CAT_TAG + 8];
                    int flaws = 0;
                    if (!at(j, '"')) {
                        if (!skip(j, 2)) break;
                        say(j, "a \"tags\" entry is not a string; left out");
                        continue;
                    }
                    if (!str(j, t, sizeof t, &flaws)) break;
                    if (flaws || !tag_ok(t)) say(j, "tag \"%.40s\" is not [a-z0-9-], 32 bytes at most; left out", t);
                    else if (r->tag_count < CAT_TAGS) memcpy(r->tags[r->tag_count++], t, CAT_TAG);
                    else if (r->tag_count++ == CAT_TAGS) say(j, "\"tags\" holds more than %d; the rest left out", CAT_TAGS);
                }
                if (r->tag_count > CAT_TAGS) r->tag_count = CAT_TAGS;
            }
        } else if (!strcmp(k, "library")) {
            ws(j);
            if (word(j, "true")) r->flags |= CAT_F_LIBRARY;
            else if (word(j, "false")) r->flags &= ~(unsigned)CAT_F_LIBRARY;
            else wrong(j, "library", "true or false");
        } else if (!strcmp(k, "cover")) path(j, "cover", r->cover);
        else if (!strcmp(k, "icon")) path(j, "icon", r->icon);
        else if (!strcmp(k, "shots") || !strcmp(k, "gallery")) gallery(j, r, k, lang);
        else if (!strcmp(k, "video")) link_to(j, "video", r->link_video);
        else if (!strcmp(k, "hue")) {
            double h = 0;
            ws(j);
            if (j->p < j->e && (*j->p == '-' || (*j->p >= '0' && *j->p <= '9'))) {
                if (!number(j, &h)) break;
                if (h >= 0 && h <= 359 && h == (double)(int)h) r->hue = (int)h;
                else say(j, "\"hue\" is not a whole number 0-359; left out");
            } else wrong(j, "hue", "a number");
        } else if (!strcmp(k, "links")) links(j, r);
        else if (!strcmp(k, "text")) translations(j, lang, &tr);
        else if (!skip(j, 2)) break;   // members of later formats: stepped over
        if (j->bad) return;
    }
    if (j->bad) return;
    // the menu language's texts over the English ones, string by string
    if (tr.has_tagline && tr.tagline[0]) memcpy(r->tagline, tr.tagline, sizeof tr.tagline);
    if (tr.point_count) {
        memcpy(r->points, tr.points, sizeof tr.points);
        r->point_count = tr.point_count;
    }
    if (tr.perf[0]) memcpy(r->perf, tr.perf, sizeof tr.perf);
    if (tr.perf_deck[0]) memcpy(r->perf_deck, tr.perf_deck, sizeof tr.perf_deck);
}

// "scope" / "coop" / "applies": one of words (the default first); r keeps its value on anything else.
static void choice(J *j, const char *key, const char *const *words, int *out) {
    char w[16];
    int flaws = 0;
    if (!at(j, '"')) {
        wrong(j, key, "a string");
        return;
    }
    if (!str(j, w, sizeof w, &flaws)) return;
    for (int i = 0; !flaws && words[i]; i++)
        if (!strcmp(w, words[i])) {
            *out = i;
            return;
        }
    say(j, "\"%s\" \"%.15s\" is not one of its words; the default kept", key, w);
}

static uint32_t card_hash(const char *id) {
    uint32_t h = 2166136261u;
    for (; id && *id; id++) h = (h ^ (unsigned char)*id) * 16777619u;
    return h;
}

void cat_card_defaults(CatRow *r, const char *id) {
    memset(r, 0, sizeof *r);
    snprintf(r->id, sizeof r->id, "%s", id ? id : "");
    snprintf(r->name, sizeof r->name, "%s", r->id);
    uint32_t h = card_hash(r->id);
    r->hue = (int)(h % 360);
    r->motif = (int)((h >> 9) % CAT_MOTIF_COUNT);
    r->category = CAT_CATEGORY_OTHER;
    r->scope = CAT_SCOPE_ALL, r->coop = CAT_COOP_UNKNOWN, r->applies = CAT_APPLIES_LIVE;
}

// t: the row as read so far, for the caller to keep or drop.
static int read_json(CatRow *t, const char *json, size_t n, const char *lang, CatWarn warn, void *ctx) {
    static const char *const scopes[] = {"all", "save", NULL}, *const coops[] = {"shared", "local", "\x01", "never", NULL},   // by CAT_COOP_*: no word means unknown
                             *const applies[] = {"live", "area", "load", "restart", NULL};
    char saves_tr[CAT_SAVES_TEXT] = "", name_tr[CAT_NAME] = "";
    J j = {json, json + n, 0, warn, ctx, saves_tr, name_tr};
    if (!json) return 0;
    if (n >= 3 && !memcmp(json, "\xef\xbb\xbf", 3)) j.p += 3;   // a byte order mark, as Notepad writes
    if (lang && !strcmp(lang, "en")) lang = NULL;   // English is the card itself
    int count = 0;
    char k[24];
    if (!open(&j, '{')) return 0;
    while (member(&j, &count, k, sizeof k)) {
        if (!strcmp(k, "card")) card(&j, t, lang);
        else if (!strcmp(k, "scope")) choice(&j, "scope", scopes, &t->scope);
        else if (!strcmp(k, "coop")) choice(&j, "coop", coops, &t->coop);   // the Lua host's words (mod_package.c)
        else if (!strcmp(k, "applies")) choice(&j, "applies", applies, &t->applies);
        else if (!strcmp(k, "saves_need")) saves_need(&j, t);
        else if (!strcmp(k, "depends")) deps(&j, "depends", NULL, t->needs, &t->need_count);
        else if (!strcmp(k, "conflicts")) deps(&j, "conflicts", t->id, t->conflicts, &t->conflict_count);
        else if (!strcmp(k, "name")) {
            char s[CAT_NAME];
            if (some_text(&j, "name", s, sizeof s)) memcpy(t->name, s, sizeof s);
        } else if (!strcmp(k, "tutorial") && at(&j, '{')) {
            t->flags |= CAT_F_TUTORIAL;   // its pages are tutorials_mod.c's; the rows' source keeps this for our mods only
            if (!skip(&j, 1)) break;
        } else if (!strcmp(k, "version") && !t->version[0]) version_text(&j, t->version);
        else if (!skip(&j, 1)) break;
        if (j.bad) break;
    }
    ws(&j);
    if (j.bad || j.p != j.e) return 0;
    if (t->saves_which && saves_tr[0]) memcpy(t->saves_text, saves_tr, sizeof saves_tr);
    if (name_tr[0] && strcmp(name_tr, t->name)) {   // the name before it stays for search
        memcpy(t->name_en, t->name, sizeof t->name_en);
        memcpy(t->name, name_tr, sizeof name_tr);
    }
    return 1;
}

int cat_card_json(CatRow *r, const char *json, size_t n, const char *lang, CatWarn warn, void *ctx) {
    CatRow *t = malloc(sizeof *t);   // r changes only when the whole file is JSON; not on the stack, which is small on some threads
    if (!t) return 0;
    *t = *r;
    const int ok = read_json(t, json, n, lang, warn, ctx);
    if (ok) *r = *t;
    free(t);
    return ok;
}

unsigned cat_card_traits(const char *json, size_t n, int *live) {
    J j = {json, json + n, 0, NULL, NULL, NULL, NULL};
    *live = 0;
    CatRow *r = json ? calloc(1, sizeof *r) : NULL;   // only its categories and co-op are read
    if (!r) return 0;
    if (n >= 3 && !memcmp(json, "\xef\xbb\xbf", 3)) j.p += 3;
    int count = 0, on = 0;
    char k[24], coop[8] = "";
    if (open(&j, '{'))
        while (member(&j, &count, k, sizeof k)) {
            int m = 0;
            if (!strcmp(k, "card") && at(&j, '{') && open(&j, '{')) {
                while (member(&j, &m, k, sizeof k)) {
                    if (!strcmp(k, "category")) categories(&j, r);
                    else if (!skip(&j, 2)) break;
                    if (j.bad) break;
                }
            } else if (!strcmp(k, "coop") && at(&j, '"')) {
                int flaws = 0;
                if (!str(&j, coop, sizeof coop, &flaws)) break;
                if (flaws) coop[0] = 0;
            } else {
                if (!strcmp(k, "logic")) on = 1;
                if (!strcmp(k, "features") && at(&j, '[')) {
                    J list = j;
                    list.p++;
                    if (!at(&list, ']')) on = 1;
                }
                skip(&j, 1);
            }
            if (j.bad) break;
        }
    ws(&j);
    unsigned traits = 0;
    if (!j.bad && j.p == j.e) {
        if (r->cats >> CAT_CATEGORY_CHEATS & 1u) traits |= CAT_TRAIT_CHEATS;
        if (!strcmp(coop, "never")) traits |= CAT_TRAIT_NO_COOP;
    }
    free(r);
    *live = traits && on;
    return traits;
}

// ---- mod.ini: key=value lines (runtime/mod_package.c, manifest)

// The n bytes at v into out (cap bytes), as text() takes a member of mod.json.
static int ini_text(J *j, const char *key, const char *v, size_t n, char *out, size_t cap) {
    Out o = {out, 0, cap, 0};
    out[0] = 0;
    for (size_t i = 0, len; i < n; i += len) {
        len = text_utf8_len(v + i, n - i);
        if (!len || !v[i]) {
            say(j, "mod.ini: %s is not UTF-8 text; left out", key);
            out[0] = 0;
            return 0;
        }
        put(&o, v + i, len);
    }
    text_clean(out, 0);
    if (!out[0]) say(j, "mod.ini: %s is empty; left out", key);
    if (o.cut) say(j, "mod.ini: %s is longer than %d bytes; cut", key, (int)cap - 1);
    return out[0] != 0;
}

// requires=a,b,c: depends on any version.
static void ini_requires(J *j, CatRow *r, const char *v, const char *end) {
    while (v < end) {
        const char *comma = memchr(v, ',', (size_t)(end - v));
        const size_t n = (size_t)((comma ? comma : end) - v);
        char id[CAT_ID] = "";
        if (n < sizeof id) memcpy(id, v, n), id[n] = 0;
        v = comma ? comma + 1 : end;
        int seen = 0;
        for (int d = 0; d < r->need_count; d++) seen |= !strcmp(r->needs[d].id, id);
        if (seen) continue;
        if (strlen(id) != n || !id_ok(id)) {
            say(j, "mod.ini: requires has an entry that is not a mod id; left out");
            continue;
        }
        if (r->need_count == CAT_NEEDS) {
            say(j, "mod.ini: requires makes more than %d needed mods; the rest left out", CAT_NEEDS);
            return;
        }
        CatDep *d = &r->needs[r->need_count++];
        memset(d, 0, sizeof *d);
        memcpy(d->id, id, sizeof id);
        memcpy(d->name, id, sizeof id);
    }
}

void cat_card_ini(CatRow *r, const char *ini, size_t n, CatWarn warn, void *ctx) {
    J j = {ini, ini ? ini + n : NULL, 0, warn, ctx, NULL, NULL};
    while (j.p < j.e) {
        const char *line = j.p, *nl = memchr(line, '\n', (size_t)(j.e - line)), *end = nl ? nl : j.e;
        j.p = nl ? nl + 1 : j.e;
        if (end > line && end[-1] == '\r') end--;
        const char *eq = memchr(line, '=', (size_t)(end - line));
        if (!eq || line[0] == '#') continue;
        const char *v = eq + 1;
        const size_t kn = (size_t)(eq - line), vn = (size_t)(end - v);
#define KEY(k) (kn == sizeof k - 1 && !memcmp(line, k, kn))
#define IS(w) (vn == sizeof w - 1 && !memcmp(v, w, vn))
        if (KEY("name") && (!strcmp(r->name, r->id) || !r->name[0])) {
            char s[CAT_NAME];
            if (ini_text(&j, "name", v, vn, s, sizeof s)) memcpy(r->name, s, sizeof s);
        } else if (KEY("version") && !r->version[0]) {
            if (vn < sizeof r->version) ini_text(&j, "version", v, vn, r->version, sizeof r->version);
            else say(&j, "mod.ini: version is longer than %d bytes; left out", CAT_VERSION - 1);
        } else if (KEY("coop") && r->coop == CAT_COOP_UNKNOWN) {
            if (IS("local")) r->coop = CAT_COOP_LOCAL;
            else if (IS("shared")) r->coop = CAT_COOP_BOTH;
            else if (IS("never")) r->coop = CAT_COOP_NEVER;
            else say(&j, "mod.ini: coop is not shared, local or never; left out");
        } else if (KEY("requires")) ini_requires(&j, r, v, end);
#undef KEY
#undef IS
    }
}

int cat_ini_no_coop(const char *ini, size_t n) {
    CatRow *r = calloc(1, sizeof *r);
    if (!r) return 0;
    r->coop = CAT_COOP_UNKNOWN;
    cat_card_ini(r, ini, n, NULL, NULL);
    const int never = r->coop == CAT_COOP_NEVER;
    free(r);
    return never;
}

// ---- where a mod came from
int cat_source_of(const char *source, int builtin) {
    if (builtin) return CAT_SRC_BUILTIN;
    if (source && !strcmp(source, "library")) return CAT_SRC_LIBRARY;
    if (!source || strncmp(source, "https://", 8)) return CAT_SRC_IMPORTED;   // "folder", "zip", "merge"...
    const char *host = source + 8;
    size_t n = strcspn(host, "/?#\\");   // a browser takes \ for /
    // the site and its subdomains (www.nexusmods.com), never a look-alike (nexusmods.com.example.org)
    static const struct { const char *site; int src; } kSites[] = {{"nexusmods.com", CAT_SRC_NEXUS}, {"gamebanana.com", CAT_SRC_GAMEBANANA}};
    for (size_t i = 0; i < sizeof kSites / sizeof *kSites; i++) {
        size_t k = strlen(kSites[i].site);
        if (n >= k && !strncasecmp(host + n - k, kSites[i].site, k) && (n == k || host[n - k - 1] == '.')) return kSites[i].src;
    }
    return CAT_SRC_LIBRARY;   // only a library install writes an address
}

const char *cat_source_name(int source) {
    static const UiTextId kNames[CAT_SRC_COUNT] = {UI_CAT_LIBRARY_SRC_IMPORTED, UI_CAT_LIBRARY_SRC_BUILTIN,
                                                    UI_CAT_LIBRARY_SRC_NEXUS, UI_CAT_LIBRARY_SRC_GAMEBANANA, UI_CAT_LIBRARY_LIBRARY};
    return menu_text(kNames[source >= 0 && source < CAT_SRC_COUNT ? source : CAT_SRC_IMPORTED]);
}

// ---- mod.json "credits" (mod_catalog_card.h): the Credits tab's groups

static int credit_kind(const char *g) {
    static const char *const kinds[] = {"testers", "inspiration", "thanks", "translation", "art", "code"};
    for (int k = 0; k < (int)(sizeof kinds / sizeof *kinds); k++)
        if (!strcasecmp(g, kinds[k])) return CAT_CREDIT_TESTERS + k;
    if (!strcasecmp(g, "translations")) return CAT_CREDIT_TRANSLATION;
    return CAT_CREDIT_OTHER;
}

static void credit_group(J *j, const char *lang, CatCreditGroup *g) {
    int n = 0, have_tr = 0;
    char k[16], tr[CAT_LINE] = "";
    memset(g, 0, sizeof *g);
    if (!open(j, '{')) {
        wrong(j, "credits", "an object");
        return;
    }
    while (member(j, &n, k, sizeof k)) {
        if (!strcmp(k, "group")) text(j, "credits.group", g->group, sizeof g->group);
        else if (!strcmp(k, "line")) text(j, "credits.line", g->line, sizeof g->line);
        else if (!strcmp(k, "names")) {
            int m = 0;
            if (!open(j, '[')) {
                wrong(j, "credits.names", "a list");
                if (j->bad) return;
                continue;
            }
            char name[CAT_AUTHOR];
            while (item(j, &m)) {
                if (!some_text(j, "credits.names", name, sizeof name)) {
                    if (j->bad) return;
                    continue;
                }
                if (!name[0]) continue;
                if (g->name_count >= CAT_CREDIT_NAMES) {
                    if (g->name_count++ == CAT_CREDIT_NAMES) say(j, "a \"credits\" group names more than %d; the rest left out", CAT_CREDIT_NAMES);
                    continue;
                }
                memcpy(g->names[g->name_count++], name, sizeof name);
            }
            if (g->name_count > CAT_CREDIT_NAMES) g->name_count = CAT_CREDIT_NAMES;
        } else if (!strcmp(k, "text")) {
            int m = 0;
            char l[24];
            if (!open(j, '{')) {
                wrong(j, "credits.text", "an object");
                if (j->bad) return;
                continue;
            }
            while (member(j, &m, l, sizeof l)) {
                if (!at(j, '"')) wrong(j, "credits.text", "a string");
                else if (lang && !strcmp(l, lang)) have_tr = text(j, "credits.text", tr, sizeof tr);
                else if (!skip(j, 4)) return;
                if (j->bad) return;
            }
        } else if (!skip(j, 3)) return;
        if (j->bad) return;
    }
    if (have_tr && tr[0]) memcpy(g->line, tr, CAT_LINE);
    g->kind = credit_kind(g->group);
}

int cat_card_credits(const char *json, size_t n, const char *lang, CatCredits *out, CatWarn warn, void *ctx) {
    J j = {json, json + n, 0, warn, ctx, NULL, NULL};
    out->count = 0;
    if (!json) return 0;
    if (n >= 3 && !memcmp(json, "\xef\xbb\xbf", 3)) j.p += 3;
    if (lang && !strcmp(lang, "en")) lang = NULL;
    int count = 0;
    char k[24];
    if (!open(&j, '{')) return 0;
    while (member(&j, &count, k, sizeof k)) {
        if (strcmp(k, "credits")) {
            if (!skip(&j, 1)) break;
            continue;
        }
        int m = 0;
        if (!open(&j, '[')) {
            wrong(&j, "credits", "a list");
            if (j.bad) break;
            continue;
        }
        while (item(&j, &m)) {
            CatCreditGroup g;
            credit_group(&j, lang, &g);
            if (j.bad) break;
            if (!g.name_count && !g.line[0]) {
                say(&j, "a \"credits\" group with no names and no line; left out");
                continue;
            }
            if (!g.group[0]) {
                say(&j, "a \"credits\" group has no \"group\"; left out");
                continue;
            }
            if (out->count >= CAT_CREDIT_GROUPS) {
                if (out->count++ == CAT_CREDIT_GROUPS) say(&j, "\"credits\" holds more than %d groups; the rest left out", CAT_CREDIT_GROUPS);
                continue;
            }
            out->groups[out->count++] = g;
        }
        if (out->count > CAT_CREDIT_GROUPS) out->count = CAT_CREDIT_GROUPS;
        if (j.bad) break;
    }
    ws(&j);
    if (j.bad || j.p != j.e) {
        out->count = 0;
        return 0;
    }
    return 1;
}
