// A mod's settings page, version 1 or 2: the document tree, a JSON reader for mod.json, and the one validator for
// mod.json and Lua pages (runtime/mod_page.h, docs/mod-settings.md).
#include "mod_page.h"
#include "mod_data_pages.h"
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DOC_NODES 4096
#define DOC_TEXT (1024 * 1024)   // a page's strings: room for every text a legal page can hold
#define JSON_MAX (1024 * 1024)   // a mod.json bigger than this is refused
#define JSON_DEPTH 32

// ---- the document tree
typedef struct { int type, key, key_len, str, str_len, first, last, next, count; double num; } Node;
struct ModPageDoc { Node *n; int nn, capn; char *pool; size_t np, capp; };

ModPageDoc *mod_page_doc_new(void) { return calloc(1, sizeof(ModPageDoc)); }
void mod_page_doc_free(ModPageDoc *d) {
    if (!d) return;
    free(d->n);
    free(d->pool);
    free(d);
}
static int pool_add(ModPageDoc *d, const char *s, size_t n) {
    if (d->np + n + 1 > DOC_TEXT) return -1;
    if (d->np + n + 1 > d->capp) {
        size_t cap = (d->np + n + 1) * 2 + 256;
        char *p = realloc(d->pool, cap);
        if (!p) return -1;
        d->pool = p, d->capp = cap;
    }
    int at = (int)d->np;
    if (n) memcpy(d->pool + at, s, n);
    d->pool[at + n] = 0;
    d->np += n + 1;
    return at;
}
int mod_page_doc_add(ModPageDoc *d, int parent, const char *key, size_t key_len, int type, const char *s, size_t n,
                     double num) {
    if (!d || d->nn >= DOC_NODES || (parent < 0) != (d->nn == 0) || parent >= d->nn) return -1;
    if (d->nn == d->capn) {
        int cap = d->capn ? d->capn * 2 : 64;
        Node *p = realloc(d->n, (size_t)cap * sizeof *p);
        if (!p) return -1;
        d->n = p, d->capn = cap;
    }
    Node e = {type, -1, 0, -1, 0, -1, -1, -1, 0, num};
    if (key && (e.key = pool_add(d, key, key_len)) < 0) return -1;
    e.key_len = (int)key_len;
    if (type == MOD_NODE_STRING && (e.str = pool_add(d, s ? s : "", n)) < 0) return -1;
    e.str_len = (int)n;
    int at = d->nn++;
    d->n[at] = e;
    if (parent >= 0) {
        Node *p = &d->n[parent];
        if (p->last >= 0) d->n[p->last].next = at;
        else p->first = at;
        p->last = at;
        p->count++;
    }
    return at;
}
static const char *key_of(const ModPageDoc *d, int i) { return d->pool + d->n[i].key; }
static const char *str_of(const ModPageDoc *d, int i) { return d->pool + d->n[i].str; }

// ---- JSON into the tree: only the top object's "settings" is kept; the rest is checked as JSON and skipped.
typedef struct { const char *p, *end, *start; ModPageDoc *d; char *err; size_t cap; int depth, bad; char *buf; size_t bufcap; } J;
static void jfail(J *j, const char *what) {
    if (!j->bad) snprintf(j->err, j->cap, "mod.json is not JSON: %s at byte %d", what, (int)(j->p - j->start));
    j->bad = 1;
}
static void ws(J *j) { while (j->p < j->end && strchr(" \t\r\n", *j->p) && *j->p) j->p++; }
static int lit(J *j, char c) { ws(j); if (j->p < j->end && *j->p == c) { j->p++; return 1; } return 0; }
static void put_utf8(char *o, size_t *n, unsigned c) {
    if (c < 0x80) o[(*n)++] = (char)c;
    else if (c < 0x800) { o[(*n)++] = (char)(0xc0 | c >> 6); o[(*n)++] = (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { o[(*n)++] = (char)(0xe0 | c >> 12); o[(*n)++] = (char)(0x80 | (c >> 6 & 63)); o[(*n)++] = (char)(0x80 | (c & 63)); }
    else { o[(*n)++] = (char)(0xf0 | c >> 18); o[(*n)++] = (char)(0x80 | (c >> 12 & 63)); o[(*n)++] = (char)(0x80 | (c >> 6 & 63)); o[(*n)++] = (char)(0x80 | (c & 63)); }
}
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
// A string, its escapes decoded into j->buf (UTF-8); *n its length.
static int jstring(J *j, size_t *n) {
    ws(j);
    if (j->p >= j->end || *j->p != '"') return jfail(j, "a string expected"), 0;
    j->p++;
    size_t need = (size_t)(j->end - j->p) + 4;
    if (need > j->bufcap) {
        char *b = realloc(j->buf, need);
        if (!b) return jfail(j, "out of memory"), 0;
        j->buf = b, j->bufcap = need;
    }
    *n = 0;
    while (j->p < j->end && *j->p != '"') {
        unsigned char c = (unsigned char)*j->p++;
        if (c < 0x20) return jfail(j, "a control character in a string"), 0;
        if (c != '\\') { j->buf[(*n)++] = (char)c; continue; }
        if (j->p >= j->end) break;
        char e = *j->p++;
        unsigned u;
        switch (e) {
        case '"': case '\\': case '/': j->buf[(*n)++] = e; break;
        case 'b': j->buf[(*n)++] = '\b'; break;
        case 'f': j->buf[(*n)++] = '\f'; break;
        case 'n': j->buf[(*n)++] = '\n'; break;
        case 'r': j->buf[(*n)++] = '\r'; break;
        case 't': j->buf[(*n)++] = '\t'; break;
        case 'u':
            if (j->end - j->p < 4 || !hex4(j->p, &u)) return jfail(j, "a bad \\u escape"), 0;
            j->p += 4;
            if (u >= 0xd800 && u < 0xdc00) {
                unsigned lo;
                if (j->end - j->p < 6 || j->p[0] != '\\' || j->p[1] != 'u' || !hex4(j->p + 2, &lo) || lo < 0xdc00 ||
                    lo > 0xdfff) return jfail(j, "a lone surrogate in a \\u escape"), 0;
                j->p += 6;
                u = 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00);
            } else if (u >= 0xdc00 && u <= 0xdfff) return jfail(j, "a lone surrogate in a \\u escape"), 0;
            put_utf8(j->buf, n, u);
            break;
        default: return jfail(j, "a bad escape"), 0;
        }
    }
    if (j->p >= j->end) return jfail(j, "a string without its end"), 0;
    j->p++;
    return 1;
}
static int jnumber(J *j, double *v) {
    ws(j);
    const char *b = j->p, *q = j->p;
    if (q < j->end && *q == '-') q++;
    if (q >= j->end || *q < '0' || *q > '9') return jfail(j, "a value expected"), 0;
    if (*q == '0') q++;
    else while (q < j->end && *q >= '0' && *q <= '9') q++;
    if (q < j->end && *q == '.') {
        q++;
        if (q >= j->end || *q < '0' || *q > '9') return jfail(j, "a bad number"), 0;
        while (q < j->end && *q >= '0' && *q <= '9') q++;
    }
    if (q < j->end && (*q == 'e' || *q == 'E')) {
        q++;
        if (q < j->end && (*q == '+' || *q == '-')) q++;
        if (q >= j->end || *q < '0' || *q > '9') return jfail(j, "a bad number"), 0;
        while (q < j->end && *q >= '0' && *q <= '9') q++;
    }
    char tmp[64];
    if (q - b >= (int)sizeof tmp) return jfail(j, "a number too long"), 0;
    memcpy(tmp, b, (size_t)(q - b));
    tmp[q - b] = 0;
    *v = strtod(tmp, NULL);
    j->p = q;
    return 1;
}
static int word(J *j, const char *w) {
    size_t n = strlen(w);
    if ((size_t)(j->end - j->p) >= n && !memcmp(j->p, w, n)) { j->p += n; return 1; }
    return 0;
}
// A value; kept in the tree under parent (with key) when keep, else only checked.
static void jvalue(J *j, int keep, int parent, const char *key, size_t key_len) {
    ws(j);
    if (j->bad) return;
    if (j->p >= j->end) { jfail(j, "a value expected"); return; }
    char c = *j->p;
    int at = -1;
    char *k = NULL;
    if (keep && key) {   // the key lives in j->buf, which the value's strings overwrite
        k = malloc(key_len + 1);
        if (!k) { jfail(j, "out of memory"); return; }
        memcpy(k, key, key_len);
    }
#define ADD(type, s, n, num) do { if (keep && (at = mod_page_doc_add(j->d, parent, k, key_len, type, s, n, num)) < 0) \
        { free(k); k = NULL; if (!j->bad) snprintf(j->err, j->cap, "settings: the page is too big"); j->bad = 1; return; } } while (0)
    if (c == '{' || c == '[') {
        j->p++;
        if (++j->depth > JSON_DEPTH) { free(k); jfail(j, "nested too deep"); return; }
        ADD(c == '{' ? MOD_NODE_OBJECT : MOD_NODE_LIST, NULL, 0, 0);
        char close = c == '{' ? '}' : ']';
        if (!lit(j, close)) {
            do {
                if (c == '{') {
                    size_t n;
                    if (!jstring(j, &n)) break;
                    if (!lit(j, ':')) { jfail(j, "':' expected"); break; }
                    jvalue(j, keep, at, j->buf, n);
                } else jvalue(j, keep, at, NULL, 0);
            } while (!j->bad && lit(j, ','));
            if (!j->bad && !lit(j, close)) jfail(j, c == '{' ? "',' or '}' expected" : "',' or ']' expected");
        }
        j->depth--;
    } else if (c == '"') {
        size_t n;
        if (jstring(j, &n)) ADD(MOD_NODE_STRING, j->buf, n, 0);
    } else if (word(j, "true")) ADD(MOD_NODE_BOOL, NULL, 0, 1);
    else if (word(j, "false")) ADD(MOD_NODE_BOOL, NULL, 0, 0);
    else if (word(j, "null")) ADD(MOD_NODE_NULL, NULL, 0, 0);
    else {
        double v;
        if (jnumber(j, &v)) ADD(MOD_NODE_NUMBER, NULL, 0, v);
    }
#undef ADD
    free(k);
}

// ---- texts
struct ModPageText { char *b; size_t n, cap; };   // entries "lang\0key\0value\0"
static int text_add(ModPageText **t, const char *lang, const char *key, const char *value) {
    if (!*t && !(*t = calloc(1, sizeof **t))) return 0;
    size_t a = strlen(lang) + 1, b = strlen(key) + 1, c = strlen(value) + 1;
    if ((*t)->n + a + b + c > (*t)->cap) {
        size_t cap = ((*t)->n + a + b + c) * 2 + 256;
        char *p = realloc((*t)->b, cap);
        if (!p) return 0;
        (*t)->b = p, (*t)->cap = cap;
    }
    memcpy((*t)->b + (*t)->n, lang, a), (*t)->n += a;
    memcpy((*t)->b + (*t)->n, key, b), (*t)->n += b;
    memcpy((*t)->b + (*t)->n, value, c), (*t)->n += c;
    return 1;
}
const char *mod_page_text(const ModPageText *t, const char *lang, const char *key) {
    if (!t || !lang || !key) return NULL;
    for (size_t at = 0; at < t->n;) {
        const char *l = t->b + at, *k = l + strlen(l) + 1, *v = k + strlen(k) + 1;
        if (!strcmp(l, lang) && !strcmp(k, key)) return v;
        at = (size_t)(v + strlen(v) + 1 - t->b);
    }
    return NULL;
}
void mod_page_text_free(ModPageText *t) {
    if (!t) return;
    free(t->b);
    free(t);
}
// ---- the validator
typedef struct {
    const ModPageDoc *d;
    int v2, lua;
    char *err;
    size_t cap;
    char path[128];
    ModPageText *text;
} V;
static int refuse(V *v, const char *fmt, ...) {
    char why[256];
    va_list a;
    va_start(a, fmt);
    vsnprintf(why, sizeof why, fmt, a);
    va_end(a);
    snprintf(v->err, v->cap, "%s%s%s", v->path, v->path[0] ? ": " : "", why);
    return 0;
}
static int is_obj(const ModPageDoc *d, int i) { return i >= 0 && (d->n[i].type == MOD_NODE_OBJECT || d->n[i].type == MOD_NODE_EMPTY); }
static int is_list(const ModPageDoc *d, int i) { return i >= 0 && (d->n[i].type == MOD_NODE_LIST || d->n[i].type == MOD_NODE_EMPTY); }
static int member(const ModPageDoc *d, int obj, const char *key) {
    if (!is_obj(d, obj)) return -1;
    for (int i = d->n[obj].first; i >= 0; i = d->n[i].next)
        if (!strcmp(key_of(d, i), key)) return i;
    return -1;
}
// Every key of obj is one of keys (NULL-terminated) or, in a version 2 page, starts "x-"; none given twice. A version
// 1 page ignores keys it doesn't know, as Lua's version 1 reader always has.
static int keys_known(V *v, int obj, const char *const *keys) {
    const ModPageDoc *d = v->d;
    for (int i = d->n[obj].first; i >= 0; i = d->n[i].next) {
        const char *k = key_of(d, i);
        for (int o = d->n[obj].first; o != i; o = d->n[o].next)
            if (!strcmp(key_of(d, o), k)) return refuse(v, "\"%.40s\" given twice", k);
        if (!v->v2) continue;
        int ok = !strncmp(k, "x-", 2);
        for (int x = 0; keys[x] && !ok; x++) ok = !strcmp(k, keys[x]);
        if (!ok) return refuse(v, "unknown key \"%.40s\" (version 2 pages refuse keys they don't know; free notes start \"x-\")", k);
    }
    return 1;
}
static int id_ok(const char *s, size_t n) {
    if (!n || n > 64 || s[0] < 'a' || s[0] > 'z') return 0;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '_' || s[i] == '-' || s[i] == '.')) return 0;
    return 1;
}
// Text the menu can show on one line: valid UTF-8 without control characters, 1..cap-1 bytes.
static int text_ok(const char *s, size_t n, size_t cap) {
    if (!n || n >= cap) return 0;
    for (size_t i = 0; i < n;) {
        unsigned c = (unsigned char)s[i++];
        if (c < 32 || c == 127) return 0;
        if (c < 128) continue;
        unsigned code;
        int more;
        if (c >= 0xc2 && c <= 0xdf) code = c & 31, more = 1;
        else if (c >= 0xe0 && c <= 0xef) code = c & 15, more = 2;
        else if (c >= 0xf0 && c <= 0xf4) code = c & 7, more = 3;
        else return 0;
        int width = more;
        while (more--) {
            if (i >= n || ((unsigned char)s[i] & 0xc0) != 0x80) return 0;
            code = code << 6 | ((unsigned char)s[i++] & 63);
        }
        if ((width == 2 && code < 0x800) || (width == 3 && code < 0x10000) || code > 0x10ffff ||
            (code >= 0xd800 && code <= 0xdfff)) return 0;
    }
    return 1;
}
// A string member: 1 copied, 0 refused, -1 absent and optional.
static int get_string(V *v, int obj, const char *key, char *out, size_t cap, int id, int optional) {
    int i = member(v->d, obj, key);
    if (i < 0) return optional ? -1 : refuse(v, "\"%s\" missing", key);
    if (v->d->n[i].type != MOD_NODE_STRING) return refuse(v, "\"%s\" is not a string", key);
    const char *s = str_of(v->d, i);
    size_t n = (size_t)v->d->n[i].str_len;
    if (id ? !id_ok(s, n) || n >= cap : !text_ok(s, n, cap))
        return refuse(v, id ? "\"%s\" is not an id (a-z first, then a-z, 0-9, '_', '-', '.'; 64 bytes at most)"
                            : "\"%s\" is empty, too long (%d bytes at most) or not one line of UTF-8 text", key, (int)cap - 1);
    // version 2: '.' joins the text keys ("<field>.<option>", "<field>.desc"), so an id with one could share a key
    if (id && v->v2 && memchr(s, '.', n)) return refuse(v, "\"%s\": a version 2 page's ids have no '.'", key);
    memcpy(out, s, n);
    out[n] = 0;
    return 1;
}
static int get_integer(V *v, int obj, const char *key, int *out) {
    int i = member(v->d, obj, key);
    if (i < 0) return refuse(v, "\"%s\" missing", key);
    double x = v->d->n[i].num;
    if (v->d->n[i].type != MOD_NODE_NUMBER) return refuse(v, "\"%s\" is not a whole number", key);
    // the range first (NaN and inf fail it), so the cast below is defined
    if (!(x >= -1000000 && x <= 1000000)) return refuse(v, "\"%s\" is outside -1000000..1000000", key);
    if (x != (double)(int)x) return refuse(v, "\"%s\" is not a whole number", key);
    *out = (int)x;
    return 1;
}
// "description": optional; kept in the texts under "en" as key.
static int get_desc(V *v, int obj, const char *key) {
    if (!v->v2) return 1;
    char d[MOD_PAGE_DESC];
    int r = get_string(v, obj, "description", d, sizeof d, 0, 1);
    if (!r) return 0;
    if (r > 0 && !text_add(&v->text, "en", key, d)) return refuse(v, "out of memory");
    return 1;
}
static int reserved(const char *id) { return !strcmp(id, "title") || !strcmp(id, "desc"); }
static void at_path(V *v, const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vsnprintf(v->path, sizeof v->path, fmt, a);
    va_end(a);
}

// A field's "aliases" (or "x-aliases", which older builds skip as a free note): at most 8 search words of at most 32
// bytes, joined by spaces into out. 1 read (or out left empty), 0 refused. strict 0 (an "x-aliases"): a malformed
// list is ignored rather than refused, since an older page may use the free note for something else.
#define ALIASES_MAX 8
#define ALIAS_BYTES 32
#define ALIASES_TEXT (ALIASES_MAX * (ALIAS_BYTES + 1) + 1)
static int join_aliases(V *v, int list, char *out, size_t cap, int strict) {
    const ModPageDoc *d = v->d;
    out[0] = 0;
    if (!is_list(d, list) || d->n[list].count > ALIASES_MAX)
        return strict ? refuse(v, "\"aliases\" is not a list of at most %d words", ALIASES_MAX) : 1;
    size_t at = 0;
    for (int i = d->n[list].first; i >= 0; i = d->n[i].next) {
        const char *s = d->n[i].type == MOD_NODE_STRING ? str_of(d, i) : "";
        size_t n = d->n[i].type == MOD_NODE_STRING ? (size_t)d->n[i].str_len : 0;
        if (!text_ok(s, n, ALIAS_BYTES + 1) || at + n + 2 > cap) {
            out[0] = 0;
            return strict ? refuse(v, "\"aliases\": each is one line of text, %d bytes at most", ALIAS_BYTES) : 1;
        }
        if (at) out[at++] = ' ';
        memcpy(out + at, s, n);
        out[at += n] = 0;
    }
    return 1;
}
// Keeps a field's aliases under the text key "<field>.aliases" ("en"), where the catalog's settings search reads them.
// A field with an option "aliases" has none: that key is the option's label.
static int read_aliases(V *v, int node, const ModField *f) {
    if (mod_field_option(f, "aliases")) return 1;
    char words[ALIASES_TEXT], key[80];
    int a = member(v->d, node, "aliases"), strict = a >= 0;
    if (a < 0) a = member(v->d, node, "x-aliases");
    if (a < 0) return 1;
    if (!join_aliases(v, a, words, sizeof words, strict)) return 0;
    snprintf(key, sizeof key, "%s.aliases", f->id);
    if (words[0] && !text_add(&v->text, "en", key, words)) return refuse(v, "out of memory");
    return 1;
}
// A field's "needs" (or "x-needs"): a mod id and an optional version range ("other-mod>=2.0", "pose-kit 1.x"), kept
// under the text key "<field>.needs" for the settings view, which greys the row while the need is unmet (the range is
// read there, as depends' ranges are). A malformed "x-needs" is ignored, as a malformed "x-aliases".
static int read_needs(V *v, int node, const char *field) {
    const ModPageDoc *d = v->d;
    int i = member(d, node, "needs"), strict = i >= 0;
    if (i < 0) i = member(d, node, "x-needs");
    if (i < 0) return 1;
    int str = d->n[i].type == MOD_NODE_STRING;
    const char *s = str ? str_of(d, i) : "";
    size_t n = str ? (size_t)d->n[i].str_len : 0, id = strcspn(s, "<>=^ ");
    if (!text_ok(s, n, 97) || !id_ok(s, id))
        return strict ? refuse(v, "\"needs\" is not a mod id with an optional version range (\"other-mod>=2.0\")") : 1;
    char key[80];
    snprintf(key, sizeof key, "%s.needs", field);
    if (!text_add(&v->text, "en", key, s)) return refuse(v, "out of memory");
    return 1;
}

static int read_field(V *v, int node, ModView *page, int index, int section) {
    static const char *const keys[] = {"id", "label", "type", "default", "min", "max", "options", "description",
                                       "applies", "shown_when", "aliases", "needs", NULL};
    const ModPageDoc *d = v->d;
    ModField *f = &page->fields[index];
    memset(f, 0, sizeof *f);
    if (!is_obj(d, node)) return refuse(v, "not an object");
    if (!keys_known(v, node, keys) || !get_string(v, node, "id", f->id, sizeof f->id, 1, 0) ||
        !get_string(v, node, "label", f->label, sizeof f->label, 0, 0)) return 0;
    if (v->v2 && reserved(f->id)) return refuse(v, "the id \"%s\" is kept for the page's own texts", f->id);
    for (int j = 0; j < index; j++)
        if (!strcmp(page->fields[j].id, f->id)) return refuse(v, "the field id \"%s\" is used twice", f->id);
    for (int s = 0; s < page->section_count; s++)
        if (!strcmp(page->section_id[s], f->id)) return refuse(v, "the field id \"%s\" is a section's id", f->id);
    char type[16];
    if (!get_string(v, node, "type", type, sizeof type, 1, 0)) return 0;
    int def = member(d, node, "default");
    if (!strcmp(type, "bool")) {
        f->type = MOD_BOOL, f->minimum = 0, f->maximum = 1;
        if (def < 0 || d->n[def].type != MOD_NODE_BOOL) return refuse(v, "\"default\" of a bool is not true or false");
        f->value = d->n[def].num != 0;
    } else if (!strcmp(type, "integer")) {
        f->type = MOD_INTEGER;
        if (!get_integer(v, node, "min", &f->minimum) || !get_integer(v, node, "max", &f->maximum) ||
            !get_integer(v, node, "default", &f->value)) return 0;
        if (f->minimum > f->maximum || f->value < f->minimum || f->value > f->maximum)
            return refuse(v, "\"min\", \"max\" and \"default\" don't make a range holding the default");
    } else if (!strcmp(type, "enum")) {
        static const char *const option_keys[] = {"id", "label", "description", NULL};
        f->type = MOD_ENUM;
        int opts = member(d, node, "options");
        if (!is_list(d, opts)) return refuse(v, "\"options\" is not a list");
        int n = d->n[opts].count;
        if (n < 2 || n > MOD_ENUM_MAX) return refuse(v, "\"options\" holds %d options (2 to %d)", n, MOD_ENUM_MAX);
        f->option_count = n, f->minimum = 0, f->maximum = n - 1;
        char base[128];
        snprintf(base, sizeof base, "%s", v->path);
        int k = 0;
        for (int o = d->n[opts].first; o >= 0; o = d->n[o].next, k++) {
            at_path(v, "%s.options[%d]", base, k);
            ModOption *e = &f->options[k];
            if (!is_obj(d, o)) return refuse(v, "not an object");
            if (!keys_known(v, o, option_keys) || !get_string(v, o, "id", e->id, sizeof e->id, 1, 0) ||
                !get_string(v, o, "label", e->label, sizeof e->label, 0, 0)) return 0;
            if (v->v2 && reserved(e->id)) return refuse(v, "the id \"%s\" is kept for the page's own texts", e->id);
            for (int x = 0; x < k; x++)
                if (!strcmp(f->options[x].id, e->id)) return refuse(v, "the option id \"%s\" is used twice", e->id);
            char key[140];
            snprintf(key, sizeof key, "%s.%s.desc", f->id, e->id);
            if (!get_desc(v, o, key)) return 0;
        }
        snprintf(v->path, sizeof v->path, "%s", base);
        char want[65];
        if (def < 0 || d->n[def].type != MOD_NODE_STRING || (size_t)d->n[def].str_len >= sizeof want)
            return refuse(v, "\"default\" of an enum is not one of its option ids");
        snprintf(want, sizeof want, "%s", str_of(d, def));
        f->value = -1;
        for (int x = 0; x < n; x++)
            if (!strcmp(want, f->options[x].id)) f->value = x;
        if (f->value < 0) return refuse(v, "\"default\" \"%s\" is not one of its option ids", want);
    } else return refuse(v, "\"type\" \"%s\" is not bool, integer or enum", type);
    f->default_value = f->start_value = f->value;
    f->section = section;
    if (!v->v2) return 1;
    char key[80];
    snprintf(key, sizeof key, "%s.desc", f->id);
    if (!get_desc(v, node, key) || !read_aliases(v, node, f) || !read_needs(v, node, f->id)) return 0;
    char applies[16];
    int r = get_string(v, node, "applies", applies, sizeof applies, 1, 1);
    if (!r) return 0;
    if (r > 0) {
        if (!strcmp(applies, "next-start")) f->next_start = 1;
        else if (strcmp(applies, "live")) return refuse(v, "\"applies\" \"%s\" is not live or next-start", applies);
    }
    int w = member(d, node, "shown_when");
    if (w >= 0) {
        if (d->n[w].type != MOD_NODE_STRING) return refuse(v, "\"shown_when\" is not a string");
        const char *s = str_of(d, w), *eq = strchr(s, '=');
        if (!eq) return refuse(v, "\"shown_when\" is not \"<field>=<option>\"");
        int other = -1;
        for (int j = 0; j < index; j++)
            if (strlen(page->fields[j].id) == (size_t)(eq - s) && !memcmp(page->fields[j].id, s, (size_t)(eq - s))) other = j;
        if (other < 0) return refuse(v, "\"shown_when\" names no field before this one");
        const ModField *o = &page->fields[other];
        int value = -1;
        if (o->type == MOD_BOOL) value = !strcmp(eq + 1, "true") ? 1 : !strcmp(eq + 1, "false") ? 0 : -1;
        else if (o->type == MOD_ENUM) {
            for (int x = 0; x < o->option_count; x++)
                if (!strcmp(eq + 1, o->options[x].id)) value = x;
        } else return refuse(v, "\"shown_when\" names an integer field (only bool and enum fields can)");
        if (value < 0)
            return refuse(v, "\"shown_when\": \"%.64s\" is not %s", eq + 1,
                          o->type == MOD_BOOL ? "true or false" : "one of that field's option ids");
        f->shown_field = other + 1, f->shown_value = value;
    }
    return 1;
}

// The "text" map: {"<lang>": {"<key>": "<text>"}}; every key one the page has.
static int read_text(V *v, int node, const ModView *page) {
    const ModPageDoc *d = v->d;
    if (!is_obj(d, node)) return refuse(v, "not an object");
    if (d->n[node].count > MOD_PAGE_LANGS) return refuse(v, "%d languages at most", MOD_PAGE_LANGS);
    for (int l = d->n[node].first; l >= 0; l = d->n[l].next) {
        const char *lang = key_of(d, l);
        size_t ln = strlen(lang);
        int ok = ln >= 2 && ln <= 15 && lang[0] >= 'a' && lang[0] <= 'z';
        for (size_t i = 0; ok && i < ln; i++)
            ok = (lang[i] >= 'a' && lang[i] <= 'z') || (lang[i] >= 'A' && lang[i] <= 'Z') || lang[i] == '-';
        at_path(v, "text.%.20s", lang);
        if (!ok) return refuse(v, "not a language code (en, fr, zh-Hans, ...)");
        if (!strcmp(lang, "en")) return refuse(v, "English is the page's own text, not a translation");
        for (int o = d->n[node].first; o != l; o = d->n[o].next)
            if (!strcmp(key_of(d, o), lang)) return refuse(v, "given twice");
        if (!is_obj(d, l)) return refuse(v, "not an object");
        for (int e = d->n[l].first; e >= 0; e = d->n[e].next) {
            const char *key = key_of(d, e);
            at_path(v, "text.%.20s.%.80s", lang, key);
            for (int o = d->n[l].first; o != e; o = d->n[o].next)
                if (!strcmp(key_of(d, o), key)) return refuse(v, "given twice");
            int desc = strlen(key) > 5 && !strcmp(key + strlen(key) - 5, ".desc");
            const ModField *of = NULL;   // "<field>.aliases", a list: the field's words translated
            const size_t kn = strlen(key);
            for (int f = 0; f < page->field_count && kn > 8 && !strcmp(key + kn - 8, ".aliases"); f++)
                if (strlen(page->fields[f].id) == kn - 8 && !memcmp(page->fields[f].id, key, kn - 8)) of = &page->fields[f];
            if (of && !mod_field_option(of, "aliases")) {   // an option "aliases" has its label there
                char words[ALIASES_TEXT];
                if (!join_aliases(v, e, words, sizeof words, 1)) return 0;
                if (words[0] && !text_add(&v->text, lang, key, words)) return refuse(v, "out of memory");
                continue;
            }
            char base[140];
            snprintf(base, sizeof base, "%.*s", desc ? (int)strlen(key) - 5 : (int)strlen(key), key);
            int known = !strcmp(key, "title") || !strcmp(key, "desc");
            for (int s = 0; s < page->section_count && !known; s++) known = !strcmp(base, page->section_id[s]);
            for (int f = 0; f < page->field_count && !known; f++) {
                const ModField *x = &page->fields[f];
                if (!strcmp(base, x->id)) known = 1;
                for (int o = 0; o < x->option_count && !known; o++) {
                    char k2[140];
                    snprintf(k2, sizeof k2, "%s.%s", x->id, x->options[o].id);
                    known = !strcmp(base, k2);
                }
            }
            if (!known) return refuse(v, "no such text on this page");
            if (d->n[e].type != MOD_NODE_STRING) return refuse(v, "not a string");
            size_t cap = desc || !strcmp(key, "desc") ? MOD_PAGE_DESC_TR : MOD_PAGE_LABEL_TR;
            if (!text_ok(str_of(d, e), (size_t)d->n[e].str_len, cap))
                return refuse(v, "empty, too long (%d bytes at most) or not one line of UTF-8 text", (int)cap - 1);
            if (!text_add(&v->text, lang, key, str_of(d, e))) return refuse(v, "out of memory");
        }
    }
    return 1;
}

int mod_page_read(const ModPageDoc *d, int node, int lua, ModView *view, ModPageText **text, char *err, size_t cap) {
    static const char *const keys[] = {"version", "id", "title", "description", "fields", "sections", "actions", "text",
                                       NULL};
    V v = {d, 0, lua, err, cap, "", NULL};
    ModView *page = malloc(sizeof *page);
    if (!page) return snprintf(err, cap, "out of memory"), 0;
    *page = *view;
    page->field_count = page->section_count = page->button_count = 0;
    page->page_id[0] = page->title[0] = 0;
    int ok = 0;
    if (!d || node < 0 || node >= d->nn || !is_obj(d, node)) { refuse(&v, "the settings page is not an object"); goto done; }
    {
        int ver = member(d, node, "version");
        if (ver < 0 || d->n[ver].type != MOD_NODE_NUMBER) { refuse(&v, "\"version\" missing or not a number"); goto done; }
        double x = d->n[ver].num;
        if (x == 2) v.v2 = 1;
        else if (x != 1) {
            int newer = x > 2 && x < 1000000 && x == (double)(int)x;   // the range first: the cast is then defined
            refuse(&v, newer ? "page version %d needs a newer build (this one reads 1 and 2)" : "\"version\" is not 1 or 2",
                   newer ? (int)x : 0);
            goto done;
        }
        page->page_version = v.v2 ? 2 : 1;
    }
    if (!keys_known(&v, node, keys) || !get_string(&v, node, "id", page->page_id, sizeof page->page_id, 1, 0) ||
        !get_string(&v, node, "title", page->title, sizeof page->title, 0, 0) || !get_desc(&v, node, "desc")) goto done;
    int actions = member(d, node, "actions");
    if (actions >= 0 && !lua) {
        if (v.v2) { refuse(&v, "\"actions\" need a Lua mod's ui.action handler; a mod.json page has none"); goto done; }
        actions = -1;   // version 1 ignores what it doesn't use
    }
    if (actions >= 0) {
        static const char *const action_keys[] = {"id", "label", "provider", NULL};
        if (!is_list(d, actions) || !d->n[actions].count || d->n[actions].count > MOD_BUTTON_MAX) {
            refuse(&v, "\"actions\" is not a list of 1 to %d actions", MOD_BUTTON_MAX);
            goto done;
        }
        int k = 0;
        for (int a = d->n[actions].first; a >= 0; a = d->n[a].next, k++) {
            ModButton *b = &page->buttons[k];
            memset(b, 0, sizeof *b);
            at_path(&v, "actions[%d]", k);
            if (!is_obj(d, a)) { refuse(&v, "not an object"); goto done; }
            if (!keys_known(&v, a, action_keys) || !get_string(&v, a, "id", b->id, sizeof b->id, 1, 0) ||
                !get_string(&v, a, "label", b->label, sizeof b->label, 0, 0)) goto done;
            int p = member(d, a, "provider");
            if (p >= 0 && d->n[p].type != MOD_NODE_BOOL) { refuse(&v, "\"provider\" is not true or false"); goto done; }
            b->provider = p >= 0 && d->n[p].num != 0;
            b->enabled = 1;
            for (int x = 0; x < k; x++)
                if (!strcmp(page->buttons[x].id, b->id)) { refuse(&v, "the action id \"%s\" is used twice", b->id); goto done; }
        }
        page->button_count = k;
        v.path[0] = 0;
    }
    int fields = member(d, node, "fields"), sections = v.v2 ? member(d, node, "sections") : -1;
    if (fields >= 0 && sections >= 0) { refuse(&v, "a page has \"fields\" or \"sections\", not both"); goto done; }
    if (sections >= 0) {
        static const char *const section_keys[] = {"id", "title", "description", "fields", NULL};
        if (!is_list(d, sections) || !d->n[sections].count || d->n[sections].count > MOD_SECTION_MAX) {
            refuse(&v, "\"sections\" is not a list of 1 to %d sections", MOD_SECTION_MAX);
            goto done;
        }
        int k = 0;
        for (int s = d->n[sections].first; s >= 0; s = d->n[s].next, k++) {
            at_path(&v, "sections[%d]", k);
            if (!is_obj(d, s)) { refuse(&v, "not an object"); goto done; }
            if (!keys_known(&v, s, section_keys) ||
                !get_string(&v, s, "id", page->section_id[k], sizeof page->section_id[k], 1, 0) ||
                !get_string(&v, s, "title", page->section_title[k], sizeof page->section_title[k], 0, 0)) goto done;
            if (reserved(page->section_id[k])) { refuse(&v, "the id \"%s\" is kept for the page's own texts", page->section_id[k]); goto done; }
            for (int x = 0; x < k; x++)
                if (!strcmp(page->section_id[x], page->section_id[k])) {
                    refuse(&v, "the section id \"%s\" is used twice", page->section_id[k]);
                    goto done;
                }
            char key[80];
            snprintf(key, sizeof key, "%s.desc", page->section_id[k]);
            if (!get_desc(&v, s, key)) goto done;
        }
        page->section_count = k;
        k = 0;
        for (int s = d->n[sections].first; s >= 0; s = d->n[s].next, k++) {
            int list = member(d, s, "fields");
            at_path(&v, "sections[%d]", k);
            if (!is_list(d, list) || !d->n[list].count) { refuse(&v, "\"fields\" is not a list of at least one field"); goto done; }
            int i = 0;
            for (int f = d->n[list].first; f >= 0; f = d->n[f].next, i++) {
                if (page->field_count >= MOD_FIELD_MAX) { refuse(&v, "a page holds %d fields at most", MOD_FIELD_MAX); goto done; }
                at_path(&v, "sections[%d].fields[%d]", k, i);
                if (!read_field(&v, f, page, page->field_count, k + 1)) goto done;
                page->field_count++;
            }
        }
    } else {
        if (fields < 0 && !page->button_count) { refuse(&v, "\"fields\" missing"); goto done; }
        if (fields >= 0) {
            if (!is_list(d, fields)) { refuse(&v, "\"fields\" is not a list"); goto done; }
            if (d->n[fields].count > MOD_FIELD_MAX) { refuse(&v, "a page holds %d fields at most", MOD_FIELD_MAX); goto done; }
            int i = 0;
            for (int f = d->n[fields].first; f >= 0; f = d->n[f].next, i++) {
                at_path(&v, "fields[%d]", i);
                if (!read_field(&v, f, page, i, 0)) goto done;
                page->field_count = i + 1;
            }
        }
        if (!page->field_count && !page->button_count) { v.path[0] = 0; refuse(&v, "the page has no fields"); goto done; }
    }
    v.path[0] = 0;
    int t = v.v2 ? member(d, node, "text") : -1;
    if (t >= 0 && !read_text(&v, t, page)) goto done;
    ok = 1;
done:
    if (ok) {
        *view = *page;
        if (text) *text = v.text;
        else mod_page_text_free(v.text);
    } else mod_page_text_free(v.text);
    free(page);
    return ok;
}

// 1 when the text holds "settings" as a JSON string anywhere: a mod.json that can't be read as a whole only refuses
// a page it may have (the rest of the file is the mod list's business, runtime/mod_state.c).
static int mentions_settings(const char *s, size_t n) {
    static const char key[] = "\"settings\"";
    for (size_t i = 0; i + sizeof key - 1 <= n; i++)
        if (s[i] == '"' && !memcmp(s + i, key, sizeof key - 1)) return 1;
    return 0;
}

int mod_page_from_json(const char *json, size_t n, ModView *view, ModPageText **text, char *err, size_t cap) {
    if (text) *text = NULL;
    if (n >= 3 && !memcmp(json, "\xEF\xBB\xBF", 3)) json += 3, n -= 3;   // a UTF-8 BOM, as mod_state.c allows
    if (n > JSON_MAX) {
        if (!mentions_settings(json, n)) return 0;
        return snprintf(err, cap, "mod.json is bigger than %d KB", JSON_MAX / 1024), -1;
    }
    ModPageDoc *d = mod_page_doc_new();
    if (!d) return snprintf(err, cap, "out of memory"), -1;
    J j = {json, json + n, json, d, err, cap, 0, 0, NULL, 0};
    int found = 0, r = -1;
    if (!lit(&j, '{')) jfail(&j, "'{' expected");
    else if (!lit(&j, '}')) {
        do {
            size_t kn;
            if (!jstring(&j, &kn)) break;
            if (!lit(&j, ':')) { jfail(&j, "':' expected"); break; }
            int settings = kn == 8 && !memcmp(j.buf, "settings", 8);
            if (settings && found) {
                snprintf(err, cap, "mod.json gives \"settings\" twice");
                j.bad = 1;
                break;
            }
            found |= settings;
            jvalue(&j, settings, -1, NULL, 0);
        } while (!j.bad && lit(&j, ','));
        if (!j.bad && !lit(&j, '}')) jfail(&j, "',' or '}' expected");
    }
    if (!j.bad) {
        ws(&j);
        if (j.p != j.end) jfail(&j, "text after the end");
    }
    if (!j.bad) {
        char why[300];
        r = !found ? 0 : mod_page_read(d, 0, 0, view, text, why, sizeof why) ? 1 : -1;
        if (r < 0) snprintf(err, cap, MOD_PAGE_REFUSED "%s", why);
    } else if (!found && !mentions_settings(json, n)) r = 0;   // no page to refuse
    free(j.buf);
    mod_page_doc_free(d);
    return r;
}

// ---- page texts by mod id, for the Mods tab (mod_ui_text)
static atomic_flag text_gate=ATOMIC_FLAG_INIT;
#define TEXT_PAGES (MOD_UI_MAX + MOD_DATA_PAGES)   // Lua pages and mod.json pages
static struct {char mod[65];ModPageText *text;} texts[TEXT_PAGES];
static int text_end,text_last;   // no text at or past text_end; the one found last (a page asks for its texts in a row)
static void text_take(void) { while (atomic_flag_test_and_set_explicit(&text_gate,memory_order_acquire)) {} }
static void text_release(void) { atomic_flag_clear_explicit(&text_gate,memory_order_release); }
void mod_ui_text_set(const char *mod,ModPageText *text) {
    if(!mod){mod_page_text_free(text);return;}
    ModPageText *old=NULL;int slot=-1,free_slot=-1;text_take();
    for(int i=0;i<text_end;++i){if(!strcmp(texts[i].mod,mod)&&texts[i].mod[0])slot=i;else if(!texts[i].mod[0]&&free_slot<0)free_slot=i;}
    if(free_slot<0&&text_end<TEXT_PAGES)free_slot=text_end;
    if(slot<0&&text&&free_slot>=0){slot=free_slot;snprintf(texts[slot].mod,sizeof texts[slot].mod,"%s",mod);if(slot==text_end)++text_end;}
    if(slot>=0){old=texts[slot].text;texts[slot].text=text;if(!text)texts[slot].mod[0]=0;text=NULL;}
    text_release();mod_page_text_free(old);mod_page_text_free(text);   // no room: the page shows without them
}
int mod_ui_text(const char *mod,const char *lang,const char *key,char *out,size_t cap) {
    int ok=0;if(!mod||!out||!cap)return 0;text_take();
    int i=text_last;
    if(strcmp(texts[i].mod,mod))for(i=0;i<text_end&&strcmp(texts[i].mod,mod);++i){}
    if(mod[0]&&i<text_end){
        const char *t=mod_page_text(texts[i].text,lang,key);if(t){snprintf(out,cap,"%s",t);ok=1;}
        text_last=i;
    }
    text_release();return ok;
}

// ---- pages outside the Lua runtime (data mods' mod.json, runtime/mod_data_pages.c), asked for by mod_runtime.c
static int (*hook_declared)(const char *);
static int (*hook_value)(const char *, const char *, int *, int *, char *, size_t);
void mod_page_hooks(int (*declared)(const char *), int (*value)(const char *, const char *, int *, int *, char *, size_t)) {
    hook_declared = declared, hook_value = value;
}
int mod_page_declared(const char *mod) { return hook_declared && hook_declared(mod); }
int mod_page_value(const char *mod, const char *field, int *type, int *value, char *option, size_t cap) {
    return hook_value && hook_value(mod, field, type, value, option, cap);
}
