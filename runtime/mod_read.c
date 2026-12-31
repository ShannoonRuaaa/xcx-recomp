// Files somebody else can write (mod_read.h). One pass over the text without recursion: the open lists and objects are on
// a small stack of its own, all values are in one block and all texts in another, both sized before the pass.
#include "mod_read.h"
#include "mod_id_rule.h"
#include "mod_limits.h"
#include "platform/platform.h"

#include <stdlib.h>
#include <string.h>

#define LEVELS_MAX 64

const ModReadCaps MOD_READ_SHARED = {MOD_LIMIT_SHARED_BYTES, MOD_LIMIT_SHARED_LEVELS, MOD_LIMIT_SHARED_VALUES};

struct ModDoc { ModValue *v; char *texts; };

typedef struct {
    const char *s, *p, *e;
    ModDoc *d;
    int used, room;       // values
    size_t texts;         // bytes used of d->texts
    ModReadResult bad;    // the first mistake, at p
    int line;             // of p, kept by space(): a text has no line breaks in it
} R;

static size_t utf8_len(const char *s, size_t n) {   // the bytes of the valid character at s, 0 when it is none
    const unsigned char *u = (const unsigned char *)s;
    if (!n) return 0;
    if (u[0] < 0x80) return 1;
    const size_t len = u[0] >= 0xc2 && u[0] <= 0xdf ? 2 : u[0] >= 0xe0 && u[0] <= 0xef ? 3 : u[0] >= 0xf0 && u[0] <= 0xf4 ? 4 : 0;
    if (!len || n < len) return 0;
    for (size_t i = 1; i < len; i++)
        if ((u[i] & 0xc0) != 0x80) return 0;
    if ((u[0] == 0xe0 && u[1] < 0xa0) || (u[0] == 0xed && u[1] > 0x9f) || (u[0] == 0xf0 && u[1] < 0x90) || (u[0] == 0xf4 && u[1] > 0x8f)) return 0;
    return len;
}

static int fail(R *r, ModReadResult why) {
    if (!r->bad) r->bad = why;
    return 0;
}

static void space(R *r) {
    for (; r->p < r->e && (*r->p == ' ' || *r->p == '\t' || *r->p == '\r' || *r->p == '\n'); r->p++)
        r->line += *r->p == '\n' || (*r->p == '\r' && !(r->p + 1 < r->e && r->p[1] == '\n'));
}

static int hex4(const char *p, const char *e, unsigned *v) {
    if (e - p < 4) return 0;
    *v = 0;
    for (int i = 0; i < 4; i++) {
        const char c = p[i];
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return 0;
        *v = *v << 4 | (unsigned)d;
    }
    return 1;
}

// The text at its opening quote, its escapes undone. It is never longer than it is written, and its 0 has the closing
// quote's room, so d->texts (as long as the file) holds them all. A zero, or half a character: U+FFFD, 3 bytes for 6.
static const char *text(R *r) {
    char *const out = r->d->texts + r->texts, *o = out;
    for (r->p++; r->p < r->e && *r->p != '"';) {
        const unsigned char c = (unsigned char)*r->p;
        if (c < 0x20) return fail(r, MOD_READ_NOT_JSON), NULL;
        if (c != '\\') { *o++ = *r->p++; continue; }
        static const char from[] = "\"\\/bfnrt", to[] = "\"\\/\b\f\n\r\t";
        const char *k = r->e - r->p > 1 ? memchr(from, r->p[1], sizeof from - 1) : NULL;
        unsigned u, lo;
        if (k) { *o++ = to[k - from], r->p += 2; continue; }
        if (r->e - r->p < 2 || r->p[1] != 'u' || !hex4(r->p + 2, r->e, &u)) return fail(r, MOD_READ_NOT_JSON), NULL;
        r->p += 6;
        if (u >= 0xd800 && u < 0xdc00 && r->e - r->p >= 6 && r->p[0] == '\\' && r->p[1] == 'u' && hex4(r->p + 2, r->e, &lo) &&
            lo >= 0xdc00 && lo < 0xe000)
            u = 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00), r->p += 6;
        if (!u || (u >= 0xd800 && u < 0xe000)) u = 0xfffd;
        if (u < 0x80) *o++ = (char)u;
        else if (u < 0x800) *o++ = (char)(0xc0 | u >> 6), *o++ = (char)(0x80 | (u & 63));
        else if (u < 0x10000) *o++ = (char)(0xe0 | u >> 12), *o++ = (char)(0x80 | (u >> 6 & 63)), *o++ = (char)(0x80 | (u & 63));
        else *o++ = (char)(0xf0 | u >> 18), *o++ = (char)(0x80 | (u >> 12 & 63)), *o++ = (char)(0x80 | (u >> 6 & 63)), *o++ = (char)(0x80 | (u & 63));
    }
    if (r->p >= r->e) return fail(r, MOD_READ_NOT_JSON), NULL;
    r->p++;
    *o++ = 0;
    r->texts += (size_t)(o - out);
    return out;
}

static size_t digits(const char *p, const char *e) {
    size_t n = 0;
    while (p + n < e && p[n] >= '0' && p[n] <= '9') n++;
    return n;
}
static int number(R *r, ModValue *v) {
    const char *b = r->p, *p = b + (*b == '-');
    size_t n = digits(p, r->e);
    if (!n || (n > 1 && *p == '0')) return fail(r, MOD_READ_NOT_JSON);
    p += n;
    v->whole = n <= 18;
    if (v->whole) {
        for (const char *q = p - n; q < p; q++) v->i = v->i * 10 + (*q - '0');
        if (*b == '-') v->i = -v->i;
    }
    if (p < r->e && *p == '.') {
        if (!(n = digits(p + 1, r->e))) return fail(r, MOD_READ_NOT_JSON);
        p += 1 + n, v->whole = 0, v->i = 0;
    }
    if (p < r->e && (*p == 'e' || *p == 'E')) {
        p += 1 + (p + 1 < r->e && (p[1] == '-' || p[1] == '+'));
        if (!(n = digits(p, r->e))) return fail(r, MOD_READ_NOT_JSON);
        p += n, v->whole = 0, v->i = 0;
    }
    v->type = MOD_VALUE_NUMBER;
    v->number = strtod(b, NULL);   // the text has a 0 after it, and the number's end was found above
    r->p = p;
    return 1;
}

static ModValue *value(R *r, const char *key) {   // its first character is at p; of a list or object only that is read
    if (r->used == r->room) return fail(r, MOD_READ_MANY), NULL;
    ModValue *v = &r->d->v[r->used++];
    v->key = key, v->line = r->line;
    const char c = r->p < r->e ? *r->p : 0;
    const size_t left = (size_t)(r->e - r->p);
    if (c == '{' || c == '[') v->type = c == '{' ? MOD_VALUE_OBJECT : MOD_VALUE_LIST, r->p++;
    else if (c == '"') v->type = MOD_VALUE_TEXT, v->text = text(r);
    else if (c == '-' || (c >= '0' && c <= '9')) number(r, v);
    else if (left >= 4 && !memcmp(r->p, "true", 4)) v->type = MOD_VALUE_BOOL, v->i = 1, r->p += 4;
    else if (left >= 5 && !memcmp(r->p, "false", 5)) v->type = MOD_VALUE_BOOL, r->p += 5;
    else if (left >= 4 && !memcmp(r->p, "null", 4)) r->p += 4;
    else fail(r, MOD_READ_NOT_JSON);
    return r->bad ? NULL : v;
}

static void document(R *r, int levels) {
    ModValue *open[LEVELS_MAX + 1], *last[LEVELS_MAX + 1];   // the lists and objects p is in, and the newest entry of each
    int depth = 0;
    space(r);
    ModValue *v = value(r, NULL);
    for (;;) {
        if (!v) return;
        if (v->type >= MOD_VALUE_LIST) {
            if (depth > levels) { fail(r, MOD_READ_DEEP); return; }
            open[depth] = v, last[depth++] = NULL;
        }
        // to the next value, over the brackets that close
        for (;;) {
            space(r);
            if (!depth) {
                if (r->p < r->e) fail(r, MOD_READ_NOT_JSON);
                return;
            }
            ModValue *in = open[depth - 1];
            const char c = r->p < r->e ? *r->p : 0;
            if (c == (in->type == MOD_VALUE_OBJECT ? '}' : ']')) { r->p++, depth--; continue; }
            if (in->count) {
                if (c != ',') { fail(r, MOD_READ_NOT_JSON); return; }
                r->p++;
                space(r);
            }
            const char *key = NULL;
            if (in->type == MOD_VALUE_OBJECT) {
                if (r->p >= r->e || *r->p != '"') { fail(r, MOD_READ_NOT_JSON); return; }
                if (!(key = text(r))) return;
                space(r);
                if (r->p >= r->e || *r->p != ':') { fail(r, MOD_READ_NOT_JSON); return; }
                r->p++;
                space(r);
            }
            if (!(v = value(r, key))) return;
            if (last[depth - 1]) last[depth - 1]->next = v;
            else in->child = v;
            last[depth - 1] = v, in->count++;
            break;
        }
    }
}

static void *done(ModReadResult *result, int *line, ModReadResult why, int at, void *what) {
    if (result) *result = why;
    if (line) *line = at;
    return what;
}

ModDoc *mod_doc_parse(const char *s, size_t n, const ModReadCaps *caps, ModReadResult *result, int *line) {
    if (n > caps->bytes) return done(result, line, MOD_READ_BIG, 0, NULL);
    if (!s || !n) return done(result, line, MOD_READ_NOT_JSON, 0, NULL);
    size_t values = 1;   // no more than this: every value but the first comes after one of these
    int at = 1;
    for (size_t i = 0, k; i < n; i += k) {
        k = s[i] ? utf8_len(s + i, n - i) : 0;
        if (!k) return done(result, line, MOD_READ_NOT_TEXT, at, NULL);
        values += s[i] == ',' || s[i] == '{' || s[i] == '[';
        at += s[i] == '\n' || (s[i] == '\r' && !(i + 1 < n && s[i + 1] == '\n'));
    }
    if (values > (size_t)caps->values) values = (size_t)caps->values;
    ModDoc *d = calloc(1, sizeof *d);
    char *copy = malloc(n + 1);   // with a 0 after it, for strtod
    if (d) d->v = calloc(values ? values : 1, sizeof *d->v), d->texts = malloc(n + 1);
    if (!d || !copy || !d->v || !d->texts) {
        free(copy), mod_doc_free(d);
        return done(result, line, MOD_READ_FAILED, 0, NULL);
    }
    memcpy(copy, s, n);
    copy[n] = 0;
    R r = {.s = copy, .p = copy, .e = copy + n, .d = d, .room = (int)values, .line = 1};
    if (n >= 3 && !memcmp(copy, "\xef\xbb\xbf", 3)) r.p += 3;
    document(&r, caps->levels < LEVELS_MAX ? caps->levels : LEVELS_MAX);
    free(copy);
    if (!r.bad) return done(result, line, MOD_READ_OK, 0, d);
    mod_doc_free(d);
    return done(result, line, r.bad, r.line, NULL);
}

char *mod_read_file(const char *path, size_t max_bytes, size_t *n, ModReadResult *result) {
    *n = 0;
    if (!plat_file_exists(path)) return done(result, NULL, MOD_READ_MISSING, 0, NULL);
    const int64_t size = plat_file_size(path);
    if (size < 0) return done(result, NULL, MOD_READ_FAILED, 0, NULL);
    if ((uint64_t)size > max_bytes) return done(result, NULL, MOD_READ_BIG, 0, NULL);
    if (!size) {   // plat_file_read has nothing for an empty file
        char *none = calloc(1, 1);
        return done(result, NULL, none ? MOD_READ_OK : MOD_READ_FAILED, 0, none);
    }
    uint64_t got = 0;
    char *s = (char *)plat_file_read(path, &got);
    if (!s) return done(result, NULL, MOD_READ_FAILED, 0, NULL);
    if (got > max_bytes) {   // it grew in between
        free(s);
        return done(result, NULL, MOD_READ_BIG, 0, NULL);
    }
    *n = (size_t)got;
    return done(result, NULL, MOD_READ_OK, 0, s);
}

ModDoc *mod_doc_read(const char *path, const ModReadCaps *caps, ModReadResult *result, int *line) {
    size_t n;
    if (line) *line = 0;
    char *s = mod_read_file(path, caps->bytes, &n, result);
    if (!s) return NULL;
    ModDoc *d = mod_doc_parse(s, n, caps, result, line);
    free(s);
    return d;
}

void mod_doc_free(ModDoc *d) {
    if (!d) return;
    free(d->v), free(d->texts), free(d);
}
const ModValue *mod_doc_root(const ModDoc *d) { return d ? d->v : NULL; }

ModReadResult mod_read_format(const ModDoc *d, int newest, int *format) {
    const ModValue *v = mod_value_get(mod_doc_root(d), "format");
    if (!v || v->type != MOD_VALUE_NUMBER || !(v->number >= 1)) return MOD_READ_NO_FORMAT;
    if (v->number > newest) return MOD_READ_NEWER;   // whatever way it is written: not ours to change
    if (!v->whole) return MOD_READ_NO_FORMAT;
    if (format) *format = (int)v->i;
    return MOD_READ_OK;
}

const ModValue *mod_value_get(const ModValue *o, const char *key) {
    if (!o || o->type != MOD_VALUE_OBJECT) return NULL;
    for (const ModValue *v = o->child; v; v = v->next)
        if (!strcmp(v->key, key)) return v;
    return NULL;
}
const char *mod_value_text(const ModValue *v) { return v && v->type == MOD_VALUE_TEXT ? v->text : NULL; }

static int hidden(const unsigned char *u, size_t len) {   // control characters, and what turns the direction or doesn't show
    if (len == 1) return u[0] < 0x20 || u[0] == 0x7f;
    if (len == 2) return u[0] == 0xc2 && u[1] < 0xa0;                                    // U+0080 .. 9F
    if (len != 3) return 0;
    if (u[0] == 0xe2 && u[1] == 0x80) return (u[2] >= 0x8b && u[2] <= 0x8f && u[2] != 0x8c && u[2] != 0x8d) || (u[2] >= 0xa8 && u[2] <= 0xae);
    if (u[0] == 0xe2 && u[1] == 0x81) return u[2] >= 0xa0 && u[2] <= 0xaf;               // U+2060 .. 206F
    return u[0] == 0xef && u[1] == 0xbb && u[2] == 0xbf;                                 // U+FEFF
}
size_t mod_read_text(char *out, size_t cap, const char *s) {
    size_t o = 0;
    if (!cap) return 0;
    for (size_t left = s ? strlen(s) : 0, len; left; s += len, left -= len) {
        len = utf8_len(s, left);
        const int space_like = *s == '\n' || *s == '\r' || *s == '\t';
        if (!len) { len = 1; continue; }
        if (!space_like && hidden((const unsigned char *)s, len)) continue;
        if (o + len >= cap) break;
        if (space_like) out[o] = ' ';
        else memcpy(out + o, s, len);
        o += len;
    }
    out[o] = 0;
    return o;
}

int mod_read_id_ok(const char *id) { return id && mod_id_valid(id, strlen(id)); }
int mod_read_path(char *out, size_t cap, const char *folder, const char *id, const char *tail) {
    if (!cap) return 0;
    const size_t f = strlen(folder), t = strlen(tail);
    out[0] = 0;
    if (!mod_read_id_ok(id)) return 0;
    const size_t n = strlen(id);
    if (f + 1 + n + t >= cap) return 0;
    memcpy(out, folder, f), out[f] = '/', memcpy(out + f + 1, id, n), memcpy(out + f + 1 + n, tail, t + 1);
    return 1;
}

const char *mod_read_why(ModReadResult r) {
    static const char *const why[] = {"read", "no such file", "can't be read", "too big", "not UTF-8 text", "not JSON", "nested too deep",
                                      "too many values", "no \"format\"", "from a newer version of XCX Recomp"};
    _Static_assert(sizeof why / sizeof *why == MOD_READ_RESULTS, "a line for each ModReadResult");
    return (unsigned)r < MOD_READ_RESULTS ? why[r] : why[MOD_READ_FAILED];
}
