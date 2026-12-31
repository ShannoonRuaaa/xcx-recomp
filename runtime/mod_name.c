// See mod_name.h.
#include "mod_name.h"
#include <stdio.h>
#include <string.h>

static int digit(char c) { return c >= '0' && c <= '9'; }
static int letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int word(char c) { return digit(c) || letter(c) || (unsigned char)c >= 0x80; }
static int between(char c) { return c && strchr(" ._-", c) != NULL; }
static char low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

// Whether s starts with the word w (lowercase), in any case.
static int starts(const char *s, const char *w) {
    for (; *w; s++, w++)
        if (low(*s) != *w) return 0;
    return 1;
}

static const char *number(const char *p, unsigned *v) {
    *v = 0;
    for (; digit(*p); p++) *v = *v < 100000000 ? *v * 10 + (unsigned)(*p - '0') : *v;
    return p;
}

// 16-9 and the like: the shape of a screen.
static int shape(unsigned a, unsigned b) {
    return ((a == 16 || a == 21 || a == 32) && b == 9) || (a == 16 && b == 10) || (a == 4 && b == 3);
}

// The version that starts at p, a place where a word may start (or a 'v' after a letter: "Modv1.2"); its end, or NULL.
static const char *version_at(const char *p, int inside, ModName *v) {
    const char *s = p;
    int named = 0, dashes = 0;
    if (low(*p) == 'v') {
        s = starts(p, "version") ? p + 7 : starts(p, "ver") ? p + 3 : p + 1;
        while (between(*s)) s++;
        named = 1;
    }
    if (!digit(*s)) return NULL;
    v->n = 0;
    for (;;) {
        if (v->n == 6) return NULL;   // a phone number
        const char *start = s;
        s = number(s, &v->part[v->n++]);
        if (s - start > 8) return NULL;
        if (!strchr(".-_", *s) || !*s || !digit(s[1])) break;
        dashes |= *s != '.';
        s++;
    }
    if (v->n < 2 && (!named || inside)) return NULL;
    if (!named && v->n == 2 && dashes && (shape(v->part[0], v->part[1]) || (v->part[0] >= 100 && v->part[1] >= 100))) return NULL;
    v->letter = 0, v->rank = 3, v->rank_no = 0;
    if (letter(*s) && !word(s[1])) v->letter = low(*s++);
    static const char *const ranks[] = {"alpha", "beta", "rc"};
    const char *w = s;
    while (between(*w)) w++;
    for (int i = 0; i < 3 && !v->letter; i++)
        if (starts(w, ranks[i])) {
            const char *e = w + strlen(ranks[i]), *no = e;
            while (between(*no)) no++;
            unsigned k = 0;
            if (digit(*no)) e = number(no, &k);
            if (word(*e)) break;
            v->rank = i, v->rank_no = k, s = e;
            break;
        }
    if (v->rank == 3 && starts(w, "final") && !word(w[5])) s = w + 5;
    return word(*s) ? NULL : s;
}

// One letter from p, lowercase, to out; its bytes. Latin and Cyrillic capitals have one of another case, the others stay.
static int lower(const char *p, char out[4]) {
    const unsigned char a = (unsigned char)p[0], b = (unsigned char)p[1];
    int n = a < 0x80 ? 1 : a < 0xE0 ? 2 : a < 0xF0 ? 3 : 4;
    for (int i = 0; i < n; i++) {
        if (i && ((unsigned char)p[i] & 0xC0) != 0x80) { n = i; break; }   // cut short
        out[i] = low(p[i]);
    }
    if (n != 2) return n;
    unsigned c = (a & 31u) << 6 | (b & 63u);
    if ((c >= 0xC0 && c <= 0xDE && c != 0xD7) || (c >= 0x410 && c <= 0x42F)) c += 32;
    else if (c >= 0x400 && c <= 0x40F) c += 80;
    out[0] = (char)(0xC0 | c >> 6), out[1] = (char)(0x80 | (c & 63));
    return 2;
}

void mod_name_read(const char *name, ModName *out) {
    ModName v = {0};
    size_t n = 0;
    int found = 0;
    memset(out, 0, sizeof *out);
    for (const char *p = name; *p;) {
        const int inside = p > name && word(p[-1]);
        const char *end = !inside || (low(*p) == 'v' && !digit(p[-1])) ? version_at(p, inside, &v) : NULL;
        if (end) {
            if (!found++) out->n = v.n, memcpy(out->part, v.part, sizeof v.part), out->rank = v.rank, out->rank_no = v.rank_no, out->letter = v.letter;
            p = end;
            continue;
        }
        char c[4];
        const int k = lower(p, c);
        if (word(*p) && n + (size_t)k < sizeof out->stem) memcpy(out->stem + n, c, (size_t)k), n += (size_t)k;
        p += k;
    }
    if (found != 1) { out->n = 0; return; }
    size_t at = 0;
    for (int i = 0; i < out->n && at < sizeof out->version; i++)
        at += (size_t)snprintf(out->version + at, sizeof out->version - at, "%s%u", i ? "." : "", out->part[i]);
    if (out->letter && at + 1 < sizeof out->version) out->version[at++] = out->letter, out->version[at] = 0;
    static const char *const ranks[] = {"alpha", "beta", "rc"};
    if (out->rank < 3 && at < sizeof out->version) {
        at += (size_t)snprintf(out->version + at, sizeof out->version - at, "-%s", ranks[out->rank]);
        if (out->rank_no && at < sizeof out->version) snprintf(out->version + at, sizeof out->version - at, "%u", out->rank_no);
    }
}

int mod_name_order(const ModName *a, const ModName *b) {
    if (!a->n || !b->n) return 0;
    for (int i = 0; i < 6; i++) {
        const unsigned x = i < a->n ? a->part[i] : 0, y = i < b->n ? b->part[i] : 0;
        if (x != y) return x > y ? 1 : -1;
    }
    if (a->rank != b->rank) return a->rank > b->rank ? 1 : -1;
    if (a->rank_no != b->rank_no) return a->rank_no > b->rank_no ? 1 : -1;
    return a->letter != b->letter ? a->letter > b->letter ? 1 : -1 : 0;
}
