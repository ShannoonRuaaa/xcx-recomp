// See mod_catalog_text.h.
#include "mod_catalog_text.h"
#include "ui_text.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JSON_MAX (256u * 1024)   // a bigger file is refused
#define JSON_DEPTH 16
void cat_text_copy(char *out, size_t cap, const char *s) {
    if (!cap) return;
    size_t n = s ? strlen(s) : 0;
    if (n >= cap) {
        n = cap - 1;
        while (n && ((unsigned char)s[n] & 0xc0) == 0x80) n--;
    }
    if (n) memcpy(out, s, n);
    out[n] = 0;
}

void cat_names_text(const char (*names)[CAT_NAME], int shown, int count, char *out, size_t cap) {
    char list[CATP_MISSING_NAMED * (CAT_NAME + 2)] = "", with[sizeof list + 64];
    if (cap) out[0] = 0;
    for (int i = 0; i < shown && i < CATP_MISSING_NAMED; i++) {
        const size_t n = strlen(list);
        snprintf(list + n, sizeof list - n, "%s%s", i ? ", " : "", names[i]);
        if (count > i + 1) snprintf(with, sizeof with, menu_text(UI_CAT_SETUP_MORE), list, count - i - 1);
        else snprintf(with, sizeof with, "%s", list);
        if (i && strlen(with) >= cap) return;   // the names before fitted
        cat_text_copy(out, cap, with);
    }
}

void cat_md_upper(char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 'a' && c <= 'z') s[i] = (char)(c - 32);
        else if (c == 0xD0 && i + 1 < n && (unsigned char)s[i + 1] >= 0xB0 && (unsigned char)s[i + 1] <= 0xBF) s[i + 1] = (char)((unsigned char)s[i + 1] - 0x20), i++;   // a-p
        else if (c == 0xD1 && i + 1 < n && (unsigned char)s[i + 1] >= 0x80 && (unsigned char)s[i + 1] <= 0x8F) s[i] = (char)0xD0, s[i + 1] = (char)((unsigned char)s[i + 1] + 0x20), i++;   // r-ya
        else if (c == 0xD1 && i + 1 < n && (unsigned char)s[i + 1] == 0x91) s[i] = (char)0xD0, s[i + 1] = (char)0x81, i++;   // yo
        else if (c >= 0x80) {   // past the other bytes of this character
            while (i + 1 < n && ((unsigned char)s[i + 1] & 0xC0) == 0x80) i++;
        }
    }
}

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

// ---- JSON
typedef struct { const char *p, *end, *start; char *err; size_t cap; int depth, bad; } J;
static void jfail(J *j, const char *what) {
    if (!j->bad && j->err) snprintf(j->err, j->cap, "%s at byte %d", what, (int)(j->p - j->start));
    j->bad = 1;
}
static void jspace(J *j) { while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\r' || *j->p == '\n')) j->p++; }
static int jlit(J *j, char c) { jspace(j); if (j->p < j->end && *j->p == c) { j->p++; return 1; } return 0; }
static int hex4(const char *s, unsigned *v) {
    *v = 0;
    for (int i = 0; i < 4; i++) {
        char c = s[i];
        int h = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (h < 0) return 0;
        *v = *v << 4 | (unsigned)h;
    }
    return 1;
}
static void put_utf8(Buf *b, unsigned c) {
    char o[4];
    int n = 0;
    if (c < 0x80) o[n++] = (char)c;
    else if (c < 0x800) o[n++] = (char)(0xc0 | c >> 6), o[n++] = (char)(0x80 | (c & 63));
    else if (c < 0x10000) o[n++] = (char)(0xe0 | c >> 12), o[n++] = (char)(0x80 | (c >> 6 & 63)), o[n++] = (char)(0x80 | (c & 63));
    else o[n++] = (char)(0xf0 | c >> 18), o[n++] = (char)(0x80 | (c >> 12 & 63)), o[n++] = (char)(0x80 | (c >> 6 & 63)), o[n++] = (char)(0x80 | (c & 63));
    put(b, o, (size_t)n);
}
static char *jstring(J *j) {
    if (!jlit(j, '"')) { jfail(j, "a string expected"); return NULL; }
    Buf b = {0};
    put(&b, "", 0);
    while (j->p < j->end && *j->p != '"' && !j->bad) {
        unsigned char c = (unsigned char)*j->p++;
        if (c < 0x20) { jfail(j, "a control character in a string"); break; }
        if (c != '\\') { put(&b, (const char *)&c, 1); continue; }
        if (j->p >= j->end) break;
        char e = *j->p++;
        const char *from = "\"\\/bfnrt", *to = "\"\\/\b\f\n\r\t", *at = e ? strchr(from, e) : NULL;
        if (at) { put(&b, to + (at - from), 1); continue; }
        unsigned u, lo;
        if (e != 'u' || j->end - j->p < 4 || !hex4(j->p, &u)) { jfail(j, "a bad escape"); break; }
        j->p += 4;
        if (u >= 0xd800 && u < 0xdc00 && j->end - j->p >= 6 && j->p[0] == '\\' && j->p[1] == 'u' && hex4(j->p + 2, &lo) &&
            lo >= 0xdc00 && lo < 0xe000)
            u = 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00), j->p += 6;
        put_utf8(&b, u ? u : '?');
    }
    if (!j->bad && (j->p >= j->end || *j->p != '"')) jfail(j, "a string not closed");
    if (j->bad || b.oom) { free(b.p); return NULL; }
    j->p++;
    return b.p;
}
static CatJson *jvalue(J *j) {
    CatJson *v = calloc(1, sizeof *v);
    if (!v) { jfail(j, "out of memory"); return NULL; }
    jspace(j);
    const char c = j->p < j->end ? *j->p : 0;
    if (c == '{' || c == '[') {
        const int object = c == '{';
        const char close = object ? '}' : ']';
        v->type = object ? CATJ_OBJECT : CATJ_ARRAY;
        j->p++;
        if (++j->depth > JSON_DEPTH) jfail(j, "nested too deep");
        CatJson **link = &v->child;
        if (!j->bad && !jlit(j, close))
            do {
                char *key = NULL;
                if (object) {
                    key = jstring(j);
                    if (!j->bad && !jlit(j, ':')) jfail(j, "':' expected");
                }
                CatJson *e = j->bad ? NULL : jvalue(j);
                if (!e) { free(key); break; }
                e->key = key;
                *link = e, link = &e->next;
                if (jlit(j, ',')) continue;
                if (!jlit(j, close)) jfail(j, "',' or the closing bracket expected");
                break;
            } while (!j->bad);
        j->depth--;
    } else if (c == '"') {
        v->type = CATJ_STRING;
        v->str = jstring(j);
    } else if (c == '-' || (c >= '0' && c <= '9')) {
        char t[64];
        size_t n = 0;
        while (j->p < j->end && n + 1 < sizeof t && *j->p && strchr("+-.eE0123456789", *j->p)) t[n++] = *j->p++;
        t[n] = 0;
        char *stop;
        v->type = CATJ_NUMBER;
        v->num = strtod(t, &stop);
        if (*stop) jfail(j, "a bad number");
    } else if (j->end - j->p >= 4 && !memcmp(j->p, "true", 4)) {
        v->type = CATJ_BOOL, v->num = 1, j->p += 4;
    } else if (j->end - j->p >= 5 && !memcmp(j->p, "false", 5)) {
        v->type = CATJ_BOOL, j->p += 5;
    } else if (j->end - j->p >= 4 && !memcmp(j->p, "null", 4)) {
        v->type = CATJ_NULL, j->p += 4;
    } else {
        jfail(j, "a value expected");
    }
    if (j->bad) { cat_json_free(v); return NULL; }
    return v;
}
void cat_json_free(CatJson *v) {
    while (v) {
        CatJson *next = v->next;
        cat_json_free(v->child);
        free(v->key);
        free(v->str);
        free(v);
        v = next;
    }
}
CatJson *cat_json_parse(const char *s, size_t n, char *err, size_t cap) {
    if (err && cap) err[0] = 0;
    J j = {s, s + n, s, err, cap, 0, 0};
    if (n > JSON_MAX) { jfail(&j, "the file is too big"); return NULL; }
    if (n >= 3 && !memcmp(s, "\xef\xbb\xbf", 3)) j.p += 3;
    CatJson *v = jvalue(&j);
    jspace(&j);
    if (v && j.p != j.end) {
        jfail(&j, "text after the value");
        cat_json_free(v);
        v = NULL;
    }
    return v;
}
const CatJson *cat_json_get(const CatJson *o, const char *key) {
    if (!o || o->type != CATJ_OBJECT) return NULL;
    for (const CatJson *e = o->child; e; e = e->next)
        if (!strcmp(e->key, key)) return e;
    return NULL;
}
int cat_json_string(const CatJson *o, const char *key, char *out, size_t cap) {
    const CatJson *e = cat_json_get(o, key);
    cat_text_copy(out, cap, e && e->type == CATJ_STRING ? e->str : "");
    return out[0] != 0;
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
void cat_json_quote(const char *s, char *out, size_t cap) {
    Buf b = {0};
    put_quoted(&b, s);
    snprintf(out, cap, "%s", b.oom || b.n >= cap ? "\"\"" : b.p);
    free(b.p);
}
