// A mod's README.md and CHANGELOG.md as a safe subset of Markdown (mod_catalog_docs.h). Nothing here opens a file,
// loads a picture or follows a link: it turns the text into blocks and runs of styled words, and the page draws them.
#include "mod_catalog_docs.h"
#include "mod_catalog_card.h"   // cat_card_path_ok: a picture's path, under the card's rules
#include "mod_catalog_text.h"   // cat_md_upper
#include "text_clean.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    CatMdDoc *d;
    int open;          // the block lines are added to, -1 none
    uint8_t style;     // the run being written
    uint8_t cell;
    uint32_t run_at;   // where the run being written starts in d->text
    uint32_t block_at; // where the open block's text starts
} P;

static int full(P *p) { return p->d->cut; }

static void put(P *p, const char *s, size_t n) {
    CatMdDoc *d = p->d;
    if (d->cut) return;
    if (d->text_len + n + 1 > sizeof d->text) {
        d->cut = 1;
        return;
    }
    memcpy(d->text + d->text_len, s, n);
    d->text_len += (uint32_t)n;
    d->text[d->text_len] = 0;
}

// The text from at on, made fit to show (text_clean.h): bytes that are no character and what turns the writing around go.
static void clean_from(CatMdDoc *d, uint32_t at) {
    d->text_len = at + (uint32_t)text_clean_n(d->text + at, d->text_len - at, 0);
    d->text[d->text_len] = 0;
}

// Ends the run being written (when it holds anything) and starts the next at the end of the text.
static void flush(P *p) {
    CatMdDoc *d = p->d;
    if (d->text_len > p->run_at) clean_from(d, p->run_at);
    if (p->open >= 0 && d->text_len > p->run_at && !d->cut) {
        if (d->run_count == CAT_DOC_RUNS) {
            d->cut = 1;
        } else {
            CatMdRun *r = &d->runs[d->run_count++];
            r->at = p->run_at, r->len = d->text_len - p->run_at, r->style = p->style, r->cell = p->cell;
            d->blocks[p->open].runs++;
        }
    }
    p->run_at = d->text_len;
}

static int block(P *p, int type, int level) {
    CatMdDoc *d = p->d;
    flush(p);
    p->open = -1;
    if (d->cut) return -1;
    if (d->block_count == CAT_DOC_BLOCKS) {
        d->cut = 1;
        return -1;
    }
    CatMdBlock *b = &d->blocks[d->block_count];
    memset(b, 0, sizeof *b);
    b->type = (uint8_t)type, b->level = (uint8_t)level, b->run = (uint32_t)d->run_count;
    p->open = d->block_count++;
    p->style = 0, p->cell = 0, p->run_at = p->block_at = d->text_len;
    return p->open;
}

static void close_block(P *p) {
    flush(p);
    p->open = -1;
}

static int is_space(char c) { return c == ' ' || c == '\t'; }
static int is_digit(char c) { return c >= '0' && c <= '9'; }
static int is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int is_alnum(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (unsigned char)c >= 0x80; }
static int is_punct(char c) { return c && strchr("\\`*_{}[]()#+-.!|<>~&\"'", c) != NULL; }

static void set_style(P *p, uint8_t style) {
    if (style == p->style) return;
    flush(p);
    p->style = style;
}

// tests/mod_catalog_docs_check.c counts the characters the searches below look at
#ifdef CAT_MD_COUNT_STEPS
extern unsigned long long cat_md_steps;
#define STEP() (cat_md_steps++)
#else
#define STEP() ((void)0)
#endif

// The closing mark m (len ml) after s[i] within n, not escaped: its offset, or -1.
static long closer_from(const char *s, size_t i, size_t n, const char *m, size_t ml) {
    for (size_t k = i; k + ml <= n; k++) {
        STEP();
        if (s[k] == '\\') {
            k++;
            continue;
        }
        if (!memcmp(s + k, m, ml)) {
            if (ml == 1 && m[0] == '*' && k + 1 < n && s[k + 1] == '*') {   // "**" is bold, not the italic's end
                k++;
                continue;
            }
            return (long)k;
        }
    }
    return -1;
}

// What was last found of each mark in one text, so that a text of nothing but opening marks is still read once: an answer
// holds for every later start up to the mark it names, and "none" for all of them.
enum { M_CODE, M_STARS, M_LOWS, M_STAR, M_LOW, M_BRACKET, M_PAREN, M_TAG, M_COUNT };
typedef struct { uint8_t known[M_COUNT]; long at[M_COUNT]; } Marks;

static long closer(Marks *f, int which, const char *s, size_t i, size_t n) {
    static const char *const text[M_TAG] = {"`", "**", "__", "*", "_", "]", ")"};
    if (!f->known[which] || (f->at[which] >= 0 && f->at[which] < (long)i))
        f->known[which] = 1, f->at[which] = closer_from(s, i, n, text[which], strlen(text[which]));
    return f->at[which];
}
static long tag_end(Marks *f, const char *s, size_t i, size_t n) {
    if (!f->known[M_TAG] || (f->at[M_TAG] >= 0 && f->at[M_TAG] < (long)i)) {
        long k = (long)i;
        while (k < (long)n && s[k] != '>') STEP(), k++;
        f->known[M_TAG] = 1, f->at[M_TAG] = k < (long)n ? k : -1;
    }
    return f->at[M_TAG];
}

static const struct { const char *name; const char *text; } kEntities[] = {
    {"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&apos;", "'"}, {"&nbsp;", " "},
    {"&mdash;", "\xe2\x80\x94"}, {"&ndash;", "\xe2\x80\x93"}, {"&hellip;", "\xe2\x80\xa6"}, {"&middot;", "\xc2\xb7"},
};

// Is what stands between < and > an address, not HTML?
static int web_link(const char *s, size_t n) {
    static const char *const starts[] = {"http://", "https://", "mailto:"};
    for (size_t k = 0; k < n; k++)
        if (is_space(s[k]) || s[k] == '\n' || s[k] == '\r' || s[k] == '<') return 0;
    for (int k = 0; k < 3; k++) {
        const size_t l = strlen(starts[k]);
        if (n > l && !memcmp(s, starts[k], l)) return 1;
    }
    return 0;
}

// Text with inline marks into the open block's runs. A newline counts as a space; runs of spaces become one.
static void inline_text(P *p, const char *s, size_t n) {
    uint8_t base = p->style;
    Marks found = {0};
    for (size_t i = 0; i < n && !full(p);) {
        const char c = s[i];
        if (c == '\\' && i + 1 < n && is_punct(s[i + 1])) {
            put(p, s + i + 1, 1);
            i += 2;
            continue;
        }
        if (c == '`') {   // code: the marks inside are text
            const long e = closer(&found, M_CODE, s, i + 1, n);
            if (e > (long)i + 1) {
                set_style(p, (uint8_t)(p->style | CAT_MD_CODE_SPAN));
                put(p, s + i + 1, (size_t)e - i - 1);
                set_style(p, (uint8_t)(p->style & ~CAT_MD_CODE_SPAN));
                i = (size_t)e + 1;
                continue;
            }
        }
        if ((c == '*' || c == '_') && i + 1 < n && s[i + 1] == c) {   // **bold** / __bold__
            if (p->style & CAT_MD_BOLD) {
                set_style(p, (uint8_t)(p->style & ~CAT_MD_BOLD));
                i += 2;
                continue;
            }
            if (closer(&found, c == '*' ? M_STARS : M_LOWS, s, i + 2, n) > (long)i + 2) {
                set_style(p, (uint8_t)(p->style | CAT_MD_BOLD));
                i += 2;
                continue;
            }
        }
        if (c == '*' || c == '_') {   // *italic* / _italic_ (an underscore only at a word's edge: snake_case stays)
            const int before = i > 0 && is_alnum(s[i - 1]), after = i + 1 < n && is_alnum(s[i + 1]);
            if (p->style & CAT_MD_ITALIC) {
                if (c == '*' || !after) {
                    set_style(p, (uint8_t)(p->style & ~CAT_MD_ITALIC));
                    i++;
                    continue;
                }
            } else if ((c == '*' || !before) && after) {
                if (closer(&found, c == '*' ? M_STAR : M_LOW, s, i + 1, n) > (long)i + 1) {
                    set_style(p, (uint8_t)(p->style | CAT_MD_ITALIC));
                    i++;
                    continue;
                }
            }
        }
        if (c == '[' || (c == '!' && i + 1 < n && s[i + 1] == '[')) {   // [text](link): the text; ![alt](pic) inline: the alt
            const size_t t0 = i + (c == '!' ? 2 : 1);
            const long te = closer(&found, M_BRACKET, s, t0, n);
            if (te >= (long)t0 && (size_t)te + 1 < n && s[te + 1] == '(') {
                const long ue = closer(&found, M_PAREN, s, (size_t)te + 2, n);
                if (ue > te) {
                    const uint8_t was = p->style;
                    set_style(p, (uint8_t)(was | (c == '[' ? CAT_MD_LINK : CAT_MD_ITALIC)));
                    inline_text(p, s + t0, (size_t)te - t0);
                    set_style(p, was);
                    i = (size_t)ue + 1;
                    continue;
                }
            }
        }
        if (c == '<' && i + 1 < n && (is_letter(s[i + 1]) || s[i + 1] == '/' || s[i + 1] == '!')) {   // HTML: dropped
            const long e = tag_end(&found, s, i, n);
            if (e >= 0 && web_link(s + i + 1, (size_t)e - i - 1)) {   // <https://...>: a link that is its own text
                const uint8_t was = p->style;
                set_style(p, (uint8_t)(was | CAT_MD_LINK));
                put(p, s + i + 1, (size_t)e - i - 1);
                set_style(p, was);
                i = (size_t)e + 1;
                continue;
            }
            if (e >= 0) {
                if (e - (long)i >= 3 && (!strncmp(s + i, "<br", 3) || !strncmp(s + i, "<BR", 3))) put(p, " ", 1);
                i = (size_t)e + 1;
                continue;
            }
        }
        if (c == '&') {
            size_t k = 0;
            for (; k < sizeof kEntities / sizeof *kEntities; k++) {
                const size_t l = strlen(kEntities[k].name);
                if (i + l <= n && !memcmp(s + i, kEntities[k].name, l)) {
                    put(p, kEntities[k].text, strlen(kEntities[k].text));
                    i += l;
                    break;
                }
            }
            if (k < sizeof kEntities / sizeof *kEntities) continue;
        }
        if (c == '\n' || c == '\r' || is_space(c)) {   // one space for a run of them, none at the block's start
            const CatMdDoc *d = p->d;
            if (d->text_len > p->block_at && d->text[d->text_len - 1] != ' ') put(p, " ", 1);
            i++;
            continue;
        }
        put(p, s + i, 1);
        i++;
    }
    set_style(p, base);
}

// Adds a line to the open block: a space between it and what is there.
static void add_line(P *p, const char *s, size_t n) {
    CatMdDoc *d = p->d;
    if (p->open < 0) return;
    if (d->text_len > p->block_at && d->text[d->text_len - 1] != ' ') put(p, " ", 1);
    inline_text(p, s, n);
}

// Trailing spaces off; returns the new length.
static size_t rtrim(const char *s, size_t n) {
    while (n && (is_space(s[n - 1]) || s[n - 1] == '\r')) n--;
    return n;
}

static int rule_line(const char *s, size_t n) {
    char m = 0;
    int count = 0;
    for (size_t i = 0; i < n; i++) {
        if (is_space(s[i])) continue;
        if (s[i] != '-' && s[i] != '*' && s[i] != '_') return 0;
        if (m && s[i] != m) return 0;
        m = s[i], count++;
    }
    return count >= 3;
}

// A list marker: "- ", "* ", "+ " or "12. " / "12) ". Returns the bytes before the item's text, 0 for none.
static size_t list_marker(const char *s, size_t n, int *numbered, int *number) {
    *numbered = 0;
    if (n >= 2 && (s[0] == '-' || s[0] == '*' || s[0] == '+') && is_space(s[1])) return 2;
    size_t k = 0;
    int v = 0;
    while (k < n && k < 9 && s[k] >= '0' && s[k] <= '9') v = v * 10 + (s[k++] - '0');
    if (k && k + 1 < n && (s[k] == '.' || s[k] == ')') && is_space(s[k + 1])) {
        *numbered = 1, *number = v;
        return k + 2;
    }
    return 0;
}

static int table_sep(const char *s, size_t n) {
    int dash = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '-') dash = 1;
        else if (s[i] != '|' && s[i] != ':' && !is_space(s[i])) return 0;
    }
    return dash;
}

// A table row "| a | b |" into the open block's runs, one cell index per column.
static void table_cells(P *p, const char *s, size_t n) {
    size_t i = 0;
    if (i < n && s[i] == '|') i++;
    if (n && s[n - 1] == '|' && n > i) n--;
    int cell = 0;
    while (i <= n && cell < CAT_DOC_CELLS && !full(p)) {
        size_t e = i;
        int code = 0;
        while (e < n && (s[e] != '|' || code)) {
            if (s[e] == '\\' && e + 1 < n) e++;
            else if (s[e] == '`') code = !code;
            e++;
        }
        size_t a = i, b = e;
        while (a < b && is_space(s[a])) a++;
        while (b > a && is_space(s[b - 1])) b--;
        flush(p);
        p->cell = (uint8_t)cell;
        p->run_at = p->d->text_len;
        p->block_at = p->d->text_len;   // no leading space in a cell
        if (b > a) inline_text(p, s + a, b - a);
        flush(p);
        cell++;
        if (e >= n) break;
        i = e + 1;
    }
    if (p->open >= 0) p->d->blocks[p->open].cells = (uint8_t)cell;
    p->cell = 0;
}

// "![caption](path)" or "![caption](path "title")" alone on a line: 1, with the caption and path's spans.
static int picture_line(const char *s, size_t n, size_t *ca, size_t *cn, size_t *pa, size_t *pn) {
    if (n < 5 || s[0] != '!' || s[1] != '[' || s[n - 1] != ')') return 0;
    const char *te = memchr(s + 2, ']', n - 2);
    if (!te || te + 1 >= s + n || te[1] != '(') return 0;
    *ca = 2, *cn = (size_t)(te - s) - 2;
    size_t a = (size_t)(te - s) + 2, b = n - 1;
    while (a < b && is_space(s[a])) a++;
    size_t e = a;
    while (e < b && !is_space(s[e])) e++;
    *pa = a, *pn = e - a;
    return *pn > 0;
}

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }

// s (n bytes) is the word w (lower case), in any case
static int word_is(const char *s, size_t n, const char *w) {
    if (n != strlen(w)) return 0;
    for (size_t i = 0; i < n; i++)
        if (lower(s[i]) != w[i]) return 0;
    return 1;
}

// m (ml bytes) in s (n bytes): where, or NULL
static const char *find(const char *s, size_t n, const char *m, size_t ml) {
    for (size_t i = 0; i + ml <= n; i++) {
        STEP();
        if (!memcmp(s + i, m, ml)) return s + i;
    }
    return NULL;
}

// The comments the page reads (mod_catalog_docs.h): what one says, from its inside (between "<!--" and "-->").
enum { MARK_NONE, MARK_GLANCE, MARK_COLUMNS, MARK_SIDE, MARK_FOCUS, MARK_STATS, MARK_WHY, MARK_WORKS, MARK_TURN_OFF };
typedef struct {
    int what;
    uint8_t tone[2];
    int fx, fy;   // MARK_FOCUS: the point, -1 where it says nothing
    const char *id;   // MARK_WORKS: the partner's card id, id_len bytes
    size_t id_len;
} Marker;

// "80%": 80; -1 when it is not 0% .. 100%
static int percent(const char *s, size_t n) {
    if (n < 2 || n > 4 || s[n - 1] != '%') return -1;
    int v = 0;
    for (size_t i = 0; i + 1 < n; i++) {
        if (s[i] < '0' || s[i] > '9') return -1;
        v = v * 10 + (s[i] - '0');
    }
    return v <= 100 ? v : -1;
}

static int marker(const char *s, size_t n, Marker *m) {
    memset(m, 0, sizeof *m);
    m->fx = m->fy = -1;
    const char *w[4];
    size_t wl[4];
    int words = 0;
    for (size_t i = 0; i < n;) {   // words between spaces, ':' and ','
        if (is_space(s[i]) || s[i] == ':' || s[i] == ',') {
            i++;
            continue;
        }
        size_t e = i;
        while (e < n && !is_space(s[e]) && s[e] != ':' && s[e] != ',') e++;
        if (words == 4) return MARK_NONE;
        w[words] = s + i, wl[words++] = e - i;
        i = e;
    }
    if (!words) return MARK_NONE;
    if (word_is(w[0], wl[0], "glance") && words == 1) return m->what = MARK_GLANCE;
    if (word_is(w[0], wl[0], "side") && words == 1) return m->what = MARK_SIDE;
    if (word_is(w[0], wl[0], "stats") && words == 1) return m->what = MARK_STATS;
    if (word_is(w[0], wl[0], "why") && words == 1) return m->what = MARK_WHY;
    if (word_is(w[0], wl[0], "turn-off") && words == 1) return m->what = MARK_TURN_OFF;
    if (word_is(w[0], wl[0], "works-with") && words == 2 && wl[1] < CAT_ID) {   // a card id: a-z 0-9 . _ -
        for (size_t k = 0; k < wl[1]; k++) {
            const char c = w[1][k];
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return MARK_NONE;
        }
        m->id = w[1], m->id_len = wl[1];
        return m->what = MARK_WORKS;
    }
    if (word_is(w[0], wl[0], "columns") && words <= 3) {
        for (int k = 1; k < words; k++)
            m->tone[k - 1] = word_is(w[k], wl[k], "good") ? CAT_MD_TONE_GOOD : word_is(w[k], wl[k], "bad") ? CAT_MD_TONE_BAD : CAT_MD_TONE_PLAIN;
        return m->what = MARK_COLUMNS;
    }
    if (word_is(w[0], wl[0], "focus") && (words == 2 || words == 3)) {
        const int pc = words == 3 ? percent(w[2], wl[2]) : -1;
        if (words == 3 && pc < 0) return MARK_NONE;
        if (words == 2 && percent(w[1], wl[1]) >= 0) m->fx = percent(w[1], wl[1]);   // "focus: 30%": across
        else if (word_is(w[1], wl[1], "left")) m->fx = pc >= 0 ? pc : 0;
        else if (word_is(w[1], wl[1], "right")) m->fx = pc >= 0 ? pc : 100;
        else if (word_is(w[1], wl[1], "top")) m->fy = pc >= 0 ? pc : 0;
        else if (word_is(w[1], wl[1], "bottom")) m->fy = pc >= 0 ? pc : 100;
        else if (word_is(w[1], wl[1], "center") || word_is(w[1], wl[1], "centre")) {
            if (pc >= 0) m->fx = pc;
            else m->fx = m->fy = 50;
        } else return MARK_NONE;
        return m->what = MARK_FOCUS;
    }
    return MARK_NONE;
}

// "[!TIP]" and the other GitHub alerts, alone on a quote's first line: CAT_MD_K_*, else 0
static int alert(const char *s, size_t n) {
    while (n && is_space(*s)) s++, n--;
    n = rtrim(s, n);
    if (n < 4 || s[0] != '[' || s[1] != '!' || s[n - 1] != ']') return 0;
    s += 2, n -= 3;
    if (word_is(s, n, "tip")) return CAT_MD_K_TIP;
    if (word_is(s, n, "note") || word_is(s, n, "important")) return CAT_MD_K_NOTE;
    if (word_is(s, n, "warning") || word_is(s, n, "caution")) return CAT_MD_K_WARNING;
    return 0;
}

static int table_type(int t) { return t == CAT_MD_TABLE_HEAD || t == CAT_MD_TABLE_ROW; }

// A quote line's text "— Name", "-- Name" or "- Name": 1, with the name's span (trimmed, 1-64 bytes)
static int signature(const char *s, size_t n, size_t *na, size_t *nn) {
    while (n && is_space(*s)) s++, n--, (*na)++;
    size_t k = 0;
    if (n >= 3 && !memcmp(s, "\xe2\x80\x94", 3)) k = 3;
    else if (n >= 3 && s[0] == '-' && s[1] == '-' && is_space(s[2])) k = 3;
    else if (n >= 2 && s[0] == '-' && is_space(s[1])) k = 2;
    if (!k) return 0;
    while (k < n && is_space(s[k])) k++;
    const size_t e = rtrim(s, n);
    if (e <= k || e - k > 64) return 0;
    *na += k, *nn = e - k;
    return 1;
}

// The quote starting at md[i]: its lines, up to the first one without ">". When it is a why card (its first line is
// no callout, it has text before its last line, its last non-empty line is a signature and a blank line or the end
// follows), the signature line's offset in md and the name's span; else 0.
static int why_quote(const char *md, size_t i, size_t n, size_t *sig, size_t *na, size_t *nn) {
    size_t last = 0, last_n = 0, last_k = 0;
    int text = 0, first = 1, have = 0;
    while (i < n) {
        const char *ln = md + i;
        const char *nl = memchr(ln, '\n', n - i);
        size_t len = rtrim(ln, nl ? (size_t)(nl - ln) : n - i);
        size_t ind = 0;
        while (ind < len && is_space(ln[ind])) ind++;
        if (ind == len) break;                 // a blank line: the quote ends
        if (ln[ind] != '>') return 0;          // a line that would go on the quote: not a card
        const size_t k = ind + (len > ind + 1 && is_space(ln[ind + 1]) ? 2 : 1);
        if (first && alert(ln + k, len - k)) return 0;
        first = 0;
        if (len > k) {
            if (have) text = 1;
            last = i, last_n = len, last_k = k, have = 1;
        }
        i += (nl ? (size_t)(nl - ln) + 1 : n - i);
    }
    if (!have || !text) return 0;
    *na = last + last_k;
    if (!signature(md + last + last_k, last_n - last_k, na, nn)) return 0;
    *sig = last;
    return 1;
}

// After the blocks are read: questions and their answers, what sits beside a side picture, a glance's labels in
// upper case.
static void kinds(CatMdDoc *d) {
    for (int b = 0; b < d->block_count; b++) {
        CatMdBlock *k = &d->blocks[b];
        if (k->type == CAT_MD_H3 && k->level == 0 && k->runs && b + 1 < d->block_count && d->blocks[b + 1].type == CAT_MD_PARA) {
            const CatMdRun *r = &d->runs[k->run + k->runs - 1];
            const char *e = d->text + r->at + r->len;
            if ((r->len >= 1 && e[-1] == '?') || (r->len >= 3 && !memcmp(e - 3, "\xef\xbc\x9f", 3)))   // ? or the full-width one
                k->kind = CAT_MD_K_QUESTION, d->blocks[b + 1].kind = CAT_MD_K_ANSWER;
        }
        if (k->type == CAT_MD_PICTURE && k->side) {   // a #### heading (or deeper) and the paragraphs after it
            int j = b + 1;
            if (j < d->block_count && d->blocks[j].type == CAT_MD_H3 && d->blocks[j].level >= 1) j++;
            while (j < d->block_count && d->blocks[j].type == CAT_MD_PARA && j - b - 1 < 64) j++;
            k->beside = (uint16_t)(j - b - 1);
        }
        if (k->type == CAT_MD_TABLE_HEAD && k->kind == CAT_MD_K_STATS) {   // exactly one row of values, else a table
            const int one = b + 1 < d->block_count && d->blocks[b + 1].type == CAT_MD_TABLE_ROW &&
                            d->blocks[b + 1].kind == CAT_MD_K_STATS && d->blocks[b + 1].cells <= 3 &&
                            !(b + 2 < d->block_count && d->blocks[b + 2].type == CAT_MD_TABLE_ROW && d->blocks[b + 2].kind == CAT_MD_K_STATS);
            if (!one)
                for (int j = b; j < d->block_count && table_type(d->blocks[j].type) && d->blocks[j].kind == CAT_MD_K_STATS &&
                                (j == b || d->blocks[j].type == CAT_MD_TABLE_ROW); j++)
                    d->blocks[j].kind = CAT_MD_K_PLAIN;
        }
        if (k->type == CAT_MD_TABLE_HEAD && (k->kind == CAT_MD_K_GLANCE || k->kind == CAT_MD_K_STATS))
            for (uint32_t r = 0; r < k->runs; r++) cat_md_upper(d->text + d->runs[k->run + r].at, d->runs[k->run + r].len);
    }
}

int cat_md_parse(CatMdDoc *d, const char *md, size_t n) {
    d->text_len = 0, d->text[0] = 0, d->block_count = 0, d->run_count = 0, d->pictures = 0, d->pictures_dropped = 0, d->cut = 0, d->changelog = 0;
    if (!md) return 0;
    if (n >= 3 && !memcmp(md, "\xef\xbb\xbf", 3)) md += 3, n -= 3;
    if (n > CAT_DOC_BYTES) {   // cut at the last line break before the limit
        size_t k = CAT_DOC_BYTES;
        while (k > 0 && md[k - 1] != '\n') k--;
        n = k ? k : CAT_DOC_BYTES;
        d->cut = 2;   // 2: cut by size; parsing still runs (cut is only set to 1 below by a full buffer)
    }
    const int size_cut = d->cut;
    d->cut = 0;
    P p = {d, -1, 0, 0, 0, 0};
    int fence = 0, open_type = -1;   // open_type: the type of the block lines continue (-1 none)
    int mark = MARK_NONE;            // a glance or columns comment waiting for its table
    uint8_t mark_tone[2] = {0, 0};
    int pic = -1;                    // the picture the last line showed (side and focus comments go to it)
    int why_mark = 0;                // a why comment waiting for its quote
    int why = 0, why_first = 0;      // in a why card's quote; its first paragraph not made yet
    size_t why_sig = 0;              // the card's signature line (its offset in md): not shown
    uint32_t why_at = 0;             // the signer's name in d->text
    uint16_t why_len = 0;
    int works = 0;                   // a works-with comment waiting for its paragraph
    uint32_t works_at = 0;           // its partner's id in d->text
    uint16_t works_len = 0;
    int turn_off = 0;                // a turn-off comment waiting for its paragraph
    int no_end = 0;                  // no comment ends any more from here on
    for (size_t i = 0; i < n && !d->cut;) {
        const char *ln = md + i;
        const char *nl = memchr(ln, '\n', n - i);
        size_t len = nl ? (size_t)(nl - ln) : n - i;
        i += len + (nl ? 1 : 0);
        len = rtrim(ln, len);
        size_t ind = 0, deep = 0;   // the bytes before the text, and how deep they set it (a tab: 4)
        for (; ind < len && (ln[ind] == ' ' || ln[ind] == '\t'); ind++) deep += ln[ind] == '\t' ? 4 : 1;
        const char *s = ln + ind;
        const size_t sn = len - ind;
        if (fence) {   // fenced code: every line as it is, until the closing fence
            if (sn >= 3 && (!strncmp(s, "```", 3) || !strncmp(s, "~~~", 3))) {
                fence = 0;
                continue;
            }
            if (block(&p, CAT_MD_CODE, 0) < 0) break;
            for (size_t k = 0; k < len && !d->cut; k++) put(&p, ln[k] == '\t' ? "    " : ln + k, ln[k] == '\t' ? 4 : 1);
            if (!len) put(&p, " ", 1);
            close_block(&p);
            continue;
        }
        if (sn >= 3 && (!strncmp(s, "```", 3) || !strncmp(s, "~~~", 3))) {
            close_block(&p), open_type = -1;
            fence = 1;
            continue;
        }
        if (!sn) {   // a blank line ends a paragraph, a quote or a list item
            close_block(&p), open_type = -1, why = 0;
            continue;
        }
        if (sn >= 4 && !memcmp(s, "<!--", 4)) {   // a comment: the markers above, else nothing
            const char *e = find(s + 4, sn - 4, "-->", 3);
            if (e && e + 3 == s + sn) {
                close_block(&p), open_type = -1;
                Marker m;
                switch (marker(s + 4, (size_t)(e - s) - 4, &m)) {
                case MARK_GLANCE:
                case MARK_COLUMNS:
                case MARK_STATS: mark = m.what, mark_tone[0] = m.tone[0], mark_tone[1] = m.tone[1]; break;
                case MARK_WHY: why_mark = 1; break;
                case MARK_TURN_OFF: turn_off = 1, works = 0; break;
                case MARK_WORKS:
                    turn_off = 0;
                    works = 1, works_at = d->text_len, works_len = (uint16_t)m.id_len;
                    put(&p, m.id, m.id_len);   // outside every run: only sign_at reads it
                    break;
                case MARK_SIDE:
                    if (pic >= 0) d->blocks[pic].side = 1;
                    break;
                case MARK_FOCUS:
                    if (pic >= 0) {
                        if (m.fx >= 0) d->blocks[pic].focus_x = (uint8_t)m.fx;
                        if (m.fy >= 0) d->blocks[pic].focus_y = (uint8_t)m.fy;
                    }
                    break;
                }
                continue;
            }
            if (!e) {   // a comment over lines: up to the line it ends on; never closed: only this line goes
                const char *end = no_end ? NULL : find(s + 4, (size_t)(md + n - (s + 4)), "-->", 3);
                no_end = !end;
                if (end) {
                    const char *enl = memchr(end, '\n', (size_t)(md + n - end));
                    i = enl ? (size_t)(enl - md) + 1 : n;
                }
                close_block(&p), open_type = -1;
                continue;
            }
        }
        if (s[0] != '|') mark = MARK_NONE;   // a marker goes to the table right after it, or to nothing
        const int works_now = works, off_now = turn_off;   // to the paragraph right after the marker, or to nothing
        works = 0, turn_off = 0;
        if (s[0] != '>') why_mark = 0, why = 0;
        pic = -1;
        if (s[0] == '#') {
            size_t h = 0;
            while (h < sn && s[h] == '#') h++;
            if (h <= 6 && (h == sn || is_space(s[h]))) {
                size_t e = sn;
                while (e > h && (s[e - 1] == '#' || is_space(s[e - 1]))) e--;   // closing #s
                if (block(&p, h == 1 ? CAT_MD_H1 : h == 2 ? CAT_MD_H2 : CAT_MD_H3, h >= 3 ? (int)h - 3 : 0) < 0) break;
                if (e > h) inline_text(&p, s + h, e - h);
                close_block(&p), open_type = -1;
                continue;
            }
        }
        if (rule_line(s, sn)) {
            if (block(&p, CAT_MD_RULE, 0) < 0) break;
            close_block(&p), open_type = -1;
            continue;
        }
        if (s[0] == '>') {
            const size_t k = sn > 1 && is_space(s[1]) ? 2 : 1;
            if (why_mark && !why && open_type != CAT_MD_QUOTE) {   // a why card when its quote is signed
                size_t sig = 0, na = 0, nn = 0;
                if (why_quote(md, (size_t)(ln - md), n, &sig, &na, &nn)) {
                    close_block(&p), open_type = -1;
                    why = 1, why_first = 1, why_sig = sig, why_at = d->text_len;
                    put(&p, md + na, nn);   // outside every run: only sign_at reads it
                    clean_from(d, why_at);
                    why_len = (uint16_t)(d->text_len - why_at);
                }
            }
            why_mark = 0;
            if (why) {   // each paragraph a block; the signature line left out
                if ((size_t)(ln - md) == why_sig) continue;
                if (sn <= k) {
                    close_block(&p), open_type = -1;
                    continue;
                }
                if (open_type != CAT_MD_QUOTE) {
                    if (block(&p, CAT_MD_QUOTE, why_first ? 0 : 1) < 0) break;
                    open_type = CAT_MD_QUOTE;
                    d->blocks[p.open].kind = CAT_MD_K_WHY;
                    if (why_first) d->blocks[p.open].sign_at = why_at, d->blocks[p.open].sign_len = why_len;
                    why_first = 0;
                }
                add_line(&p, s + k, sn - k);
                continue;
            }
            if (open_type != CAT_MD_QUOTE) {
                if (block(&p, CAT_MD_QUOTE, 0) < 0) break;
                open_type = CAT_MD_QUOTE;
                const int a = alert(s + k, sn - k);
                if (a) {   // a callout: its [!TIP] line is its kind, not its text
                    d->blocks[p.open].kind = (uint8_t)a;
                    continue;
                }
            }
            add_line(&p, s + k, sn - k);
            continue;
        }
        if (s[0] == '|') {
            // the line after: a |---| separator makes this row the head
            const char *nx = md + i;
            const char *nnl = i < n ? memchr(nx, '\n', n - i) : NULL;
            size_t nlen = i < n ? (nnl ? (size_t)(nnl - nx) : n - i) : 0;
            nlen = rtrim(nx, nlen);
            const int head = nlen && table_sep(nx, nlen) && memchr(nx, '|', nlen);
            if (block(&p, head ? CAT_MD_TABLE_HEAD : CAT_MD_TABLE_ROW, 0) < 0) break;
            CatMdBlock *tb = &d->blocks[p.open];
            table_cells(&p, s, sn);
            if (head && mark != MARK_NONE) {   // a glance, or two columns when it has two
                tb->kind = mark == MARK_GLANCE ? CAT_MD_K_GLANCE
                         : mark == MARK_STATS  ? (tb->cells >= 1 && tb->cells <= 3 ? CAT_MD_K_STATS : CAT_MD_K_PLAIN)
                         : tb->cells == 2      ? CAT_MD_K_COLUMNS : CAT_MD_K_PLAIN;
                tb->tone[0] = mark_tone[0], tb->tone[1] = mark_tone[1];
            } else if (!head && p.open > 0 && table_type(tb[-1].type)) {   // a row goes with its table
                tb->kind = tb[-1].kind, tb->tone[0] = tb[-1].tone[0], tb->tone[1] = tb[-1].tone[1];
            }
            mark = MARK_NONE;
            close_block(&p), open_type = -1;
            if (head) i = nnl ? (size_t)(nnl - md) + 1 : n;   // past the separator line
            continue;
        }
        size_t ca, cn, pa, pn;
        if (picture_line(s, sn, &ca, &cn, &pa, &pn)) {
            char path[CAT_PATH];
            const int fits = pn < sizeof path;
            if (fits) memcpy(path, s + pa, pn), path[pn] = 0;
            if (!fits || !cat_card_path_ok(path) || d->pictures >= CAT_DOC_PICTURES) {
                d->pictures_dropped++;
                close_block(&p), open_type = -1;
                continue;
            }
            if (block(&p, CAT_MD_PICTURE, 0) < 0) break;
            d->blocks[p.open].path_at = d->text_len;
            d->blocks[p.open].focus_x = d->blocks[p.open].focus_y = 50;
            pic = p.open;
            put(&p, s + pa, pn);
            if (!d->cut) d->blocks[p.open].path_len = (uint16_t)pn;
            put(&p, " ", 1);   // between the path and the caption's run (path_len marks where the path ends)
            p.run_at = p.block_at = d->text_len;
            inline_text(&p, s + ca, cn);
            close_block(&p), open_type = -1;
            d->pictures++;
            continue;
        }
        int numbered = 0, number = 0;
        const size_t mk = list_marker(s, sn, &numbered, &number);
        if (mk) {
            if (block(&p, numbered ? CAT_MD_NUMBERED : CAT_MD_ITEM, deep >= 2 ? 1 : 0) < 0) break;
            d->blocks[p.open].number = (uint16_t)(number > 65535 ? 65535 : number);
            open_type = CAT_MD_ITEM;
            add_line(&p, s + mk, sn - mk);
            continue;
        }
        if (open_type == CAT_MD_PARA || open_type == CAT_MD_ITEM || open_type == CAT_MD_QUOTE) {   // a line that goes on
            add_line(&p, s, sn);
            continue;
        }
        if (block(&p, CAT_MD_PARA, 0) < 0) break;
        open_type = CAT_MD_PARA;
        if (works_now) d->blocks[p.open].kind = CAT_MD_K_WORKS, d->blocks[p.open].sign_at = works_at, d->blocks[p.open].sign_len = works_len;
        if (off_now) d->blocks[p.open].kind = CAT_MD_K_TURN_OFF;
        add_line(&p, s, sn);
    }
    close_block(&p);
    kinds(d);
    if (size_cut) d->cut = 1;
    return d->block_count;
}

void cat_md_path(const CatMdDoc *d, const CatMdBlock *b, char *out, size_t cap) {
    if (!cap) return;
    out[0] = 0;
    if (b->type != CAT_MD_PICTURE || b->path_len >= cap) return;
    memcpy(out, d->text + b->path_at, b->path_len);
    out[b->path_len] = 0;
}

size_t cat_md_plain(const CatMdDoc *d, int block, char *out, size_t cap) {
    if (!cap) return 0;
    out[0] = 0;
    if (block < 0 || block >= d->block_count) return 0;
    const CatMdBlock *b = &d->blocks[block];
    size_t n = 0;
    for (uint32_t k = 0; k < b->runs; k++) {
        const CatMdRun *r = &d->runs[b->run + k];
        if (k && r->cell != d->runs[b->run + k - 1].cell && n + 1 < cap) out[n++] = ' ';
        size_t l = r->len < cap - 1 - n ? r->len : cap - 1 - n;
        while (l < r->len && l && ((unsigned char)d->text[r->at + l] & 0xC0) == 0x80) l--;   // whole characters
        memcpy(out + n, d->text + r->at, l);
        n += l;
    }
    out[n] = 0;
    return n;
}


// The version text starts with, "[1.2.0-rc1] - 2026-12-01" for one: its length from *at (past a bracket and a v), and in *end where the rest of
// the text goes on. 0 when it starts with none.
static size_t version_at_start(const char *t, size_t *at, size_t *end) {
    const int bracket = t[0] == '[';
    size_t i = (size_t)bracket;
    const int v = t[i] == 'v' || t[i] == 'V';
    i += (size_t)v;
    const size_t from = *at = i;
    if (!is_digit(t[i])) return 0;
    while (is_digit(t[i])) i++;
    int dots = 0;
    for (; t[i] == '.' && is_digit(t[i + 1]); dots++)
        for (i++; is_digit(t[i]); i++) {}
    if (!dots && i - from > 3) return 0;   // a year
    if (dots == 2 && i - from >= 8 && t[i - 5] == '.' && t[i - 4] == '2' && t[i - 3] == '0') return 0;   // 01.12.2026
    if ((dots || v) && (is_letter(t[i]) || ((t[i] == '-' || t[i] == '+') && is_letter(t[i + 1]))))   // -rc1, b2
        while (is_letter(t[i]) || is_digit(t[i]) || t[i] == '.' || t[i] == '-' || t[i] == '+') i++;
    const size_t n = i - from;
    if (bracket && t[i++] != ']') return 0;
    *end = i;
    if (!t[i] || t[i] == ':') return n;
    if (t[i] != ' ') return 0;
    while (t[i] == ' ') i++;
    // a number alone may start a sentence: what follows it has to set it apart
    const int apart = !t[i] || strchr("-(:|,", t[i]) || !strncmp(t + i, "\xe2\x80\x93", 3) || !strncmp(t + i, "\xe2\x80\x94", 3);
    return bracket || v || dots > 1 || apart ? n : 0;
}

void cat_md_changelog(CatMdDoc *d) {
    d->changelog = 1;
    char t[256];
    for (int i = 0; i < d->block_count; i++) {
        CatMdBlock *b = &d->blocks[i];
        if (b->type != CAT_MD_H1 && b->type != CAT_MD_H2 && b->type != CAT_MD_H3) continue;
        cat_md_plain(d, i, t, sizeof t);
        size_t at, end;
        const size_t n = version_at_start(t, &at, &end);
        if (!n) continue;
        b->kind = CAT_MD_K_VERSION;
        CatMdRun *r = &d->runs[b->run];
        if (end > r->len || (at == 1 && t[0] == 'v')) continue;   // in parts of another style, or written so already
        const size_t rest = r->len - end, all = 1 + n + rest;
        if (d->text_len + all + 1 > sizeof d->text) continue;
        char *to = d->text + d->text_len;
        *to = 'v';
        memcpy(to + 1, t + at, n);
        memcpy(to + 1 + n, d->text + r->at + end, rest);
        to[all] = 0;
        r->at = d->text_len, r->len = (uint32_t)all;
        d->text_len += (uint32_t)all;
    }
}

// The next number of a version's dotted ones, 0 past the last.
static unsigned long next_part(const char **p, const char *end) {
    unsigned long n = 0;
    while (*p < end && is_digit(**p)) n = n * 10 + (unsigned long)(*(*p)++ - '0');
    if (*p + 1 < end && **p == '.' && is_digit((*p)[1])) ++*p;
    return n;
}

// a and b (na and nb long) are one version: a missing number is 0, what comes after the numbers is the same text.
static int one_version(const char *a, size_t na, const char *b, size_t nb) {
    const char *ea = a + na, *eb = b + nb;
    while ((a < ea && is_digit(*a)) || (b < eb && is_digit(*b)))
        if (next_part(&a, ea) != next_part(&b, eb)) return 0;
    return ea - a == eb - b && !memcmp(a, b, (size_t)(ea - a));
}

int cat_md_version_heading(const CatMdDoc *d, const char *version) {
    if (!version || !version[0]) return -1;
    if (version[0] == 'v' || version[0] == 'V') version++;
    if (!version[0]) return -1;
    const size_t vl = strlen(version);
    char t[256];
    for (int named = 0; named < 2; named++)   // the heading that starts with it, else one that names it and starts with no other
        for (int i = 0; i < d->block_count; i++) {
            const int ty = d->blocks[i].type;
            if (ty != CAT_MD_H1 && ty != CAT_MD_H2 && ty != CAT_MD_H3) continue;
            cat_md_plain(d, i, t, sizeof t);
            size_t at, end;
            const size_t n = version_at_start(t, &at, &end);
            if (!named && n && is_digit(version[0]) && one_version(t + at, n, version, vl)) return i;
            if (!named || n) continue;
            for (const char *f = strstr(t, version); f; f = strstr(f + 1, version)) {
                const char b = f > t ? f[-1] : ' ', a = f[vl];
                const int left = !(is_alnum(b) || b == '.') || ((b == 'v' || b == 'V') && (f - 1 == t || !is_alnum(f[-2])));
                const int right = !((a >= '0' && a <= '9') || a == '.' || (a >= 'a' && a <= 'z'));
                if (left && right) return i;
            }
        }
    return -1;
}

uint32_t cat_doc_hash(const char *s, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ (uint8_t)s[i]) * 16777619u;
    return h;
}

uint32_t cat_doc_hash_sized(const char *s, size_t n, uint64_t size) {
    uint32_t h = cat_doc_hash(s, n);
    for (int i = 0; i < 8; i++) h = (h ^ (uint8_t)(size >> (8 * i))) * 16777619u;
    return h;
}

char *cat_doc_load(void *f, int64_t (*rd)(void *f, void *buf, uint32_t n, uint64_t off), uint64_t size, size_t *len) {
    *len = 0;
    const size_t want = size < CAT_DOC_READ ? (size_t)size : CAT_DOC_READ;
    char *t = (char *)malloc(want + 1);
    if (!t) return NULL;
    size_t got = 0;
    while (got < want) {
        const int64_t k = rd(f, t + got, (uint32_t)(want - got), got);
        if (k <= 0) break;
        got += (size_t)k;
    }
    if (!got && want) {
        free(t);
        return NULL;
    }
    t[got] = 0;
    *len = got;
    return t;
}
