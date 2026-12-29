// The checks on a mod's .wasm and the step limit (wasm_check.h).
#include "wasm_check.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FILE_MAX = 1 << 20, CODE_MAX = 256 << 10, BODY_MAX = 32 << 10,   // bytes: the file, all code, one function
       TYPES = 256, FUNCS = 1000, LOCALS = 1000, GLOBALS = 256, TABLE = 1024, SEGMENTS = 1000, PAGES = 16, NAME = 64, VALUES = 32 };

// ---- What the game has, from tools/data/mod_calls.json (tools/wasm_mod/make_api.py writes the .inc). Types as the file has them.
typedef struct { const char *name, *in, *out; } Form;
#define I32 "\177"
#define F32 "\175"
static const Form imports[] = {
#define CALL(name, in, out) {name, in, out},
#define HANDLER(name)
#include "wasm_calls.inc"
#undef CALL
#undef HANDLER
};
static const Form exports[] = {{"draw", I32, I32}, {"screen_open", "", ""}, {"screen_input", I32 I32, ""}, {"screen_draw", I32, ""},
#define CALL(name, in, out)
#define HANDLER(name) {name, "", ""},
#include "wasm_calls.inc"
#undef CALL
#undef HANDLER
};
const char *const wasm_export_names[] = {"draw", "screen_open", "screen_input", "screen_draw",
#define CALL(name, in, out)
#define HANDLER(name) name,
#include "wasm_calls.inc"
#undef CALL
#undef HANDLER
    NULL};
enum { NIMPORTS = sizeof imports / sizeof *imports, NEXPORTS = sizeof exports / sizeof *exports };
_Static_assert(NEXPORTS <= 64 && NIMPORTS <= 64, "a bit for each");

// ---- Reading. The first thing wrong is kept, and every read after it gives 0, so a caller asks bad() where it matters.
typedef struct { char *why; size_t cap; int bad; } Said;
typedef struct { const uint8_t *b; size_t n, at; Said *said; } Reader;

__attribute__((format(printf, 2, 3))) static int refuse(Said *s, const char *fmt, ...) {
    if (s->bad) return 0;
    s->bad = 1;
    va_list a;
    va_start(a, fmt);
    vsnprintf(s->why, s->cap, fmt, a);
    va_end(a);
    return 0;
}
static const uint8_t *take(Reader *r, size_t n) {
    if (r->said->bad) return NULL;
    if (n > r->n - r->at) return refuse(r->said, "the file is damaged: it ends too early"), NULL;
    r->at += n;
    return r->b + r->at - n;
}
static uint8_t byte(Reader *r) {
    const uint8_t *p = take(r, 1);
    return p ? *p : 0;
}
static uint32_t u32(Reader *r) {
    uint64_t v = 0;
    for (int shift = 0; shift < 35; shift += 7) {
        const uint8_t c = byte(r);
        if (r->said->bad) return 0;
        v |= (uint64_t)(c & 0x7f) << shift;
        if (c < 0x80) {
            if (v >> 32) break;
            return (uint32_t)v;
        }
    }
    return (uint32_t)refuse(r->said, "the file is damaged: a number is too large");
}
static uint32_t count(Reader *r, uint32_t most, const char *what) {
    const uint32_t n = u32(r);
    if (n > most) return (uint32_t)refuse(r->said, "too many %s: %u, at most %u", what, n, most);
    return n;
}
static void name_of(Reader *r, char out[NAME + 1]) {
    const uint32_t n = count(r, NAME, "letters in a name");
    const uint8_t *p = take(r, n);
    out[0] = 0;
    if (!p) return;
    int ok = n > 0;
    for (uint32_t i = 0; i < n; i++)
        ok &= (p[i] >= 'a' && p[i] <= 'z') || (p[i] >= 'A' && p[i] <= 'Z') || (p[i] >= '0' && p[i] <= '9') || p[i] == '_';
    if (!ok) { refuse(r->said, "a name has characters other than letters, digits and _"); return; }
    memcpy(out, p, n), out[n] = 0;
}
static void limits(Reader *r, const char *what, uint32_t most, int capped) {
    const uint8_t flags = byte(r);
    if (flags > 1) { refuse(r->said, "%s of a kind the game does not run", what); return; }
    const uint32_t low = count(r, most, what), high = flags ? u32(r) : 0;
    if (flags && high < low) refuse(r->said, "the file is damaged: %s with a largest size under the smallest", what);
    if (capped && (!flags || high > most))   // its start code runs before the game could cap it
        refuse(r->said, "its %s must have a largest size, at most %u", what, most);
}

typedef struct { const uint8_t *in, *out; uint32_t nin, nout; } Type;
typedef struct {
    Type types[TYPES];
    uint32_t ntypes, funcs[FUNCS], nfuncs, nimports, memories, at[NEXPORTS];
    uint64_t asked, has;
    int memory;
} Module;

static int is_form(Module *m, Said *said, uint32_t type, const Form *f) {
    if (type >= m->ntypes) return refuse(said, "the file is damaged: a function type that is not there");
    const Type *t = &m->types[type];
    return t->nin == strlen(f->in) && t->nout == strlen(f->out) && !memcmp(t->in, f->in, t->nin) && !memcmp(t->out, f->out, t->nout);
}
static int form_named(const Form *f, int n, const char *name) {
    for (int i = 0; i < n; i++)
        if (!strcmp(f[i].name, name)) return i;
    return -1;
}

static void section(Module *m, int sec, Reader *s) {
    char who[NAME + 1], name[NAME + 1];
    Said *said = s->said;
    uint32_t n;
    switch (sec) {
    case 1:
        n = count(s, TYPES, "function types");
        for (uint32_t i = 0; i < n && !said->bad; i++) {
            Type *t = &m->types[i];
            if (byte(s) != 0x60) refuse(said, "a type of a kind the game does not run");
            t->nin = count(s, VALUES, "values in a function type"), t->in = take(s, t->nin);
            t->nout = count(s, VALUES, "values in a function type"), t->out = take(s, t->nout);
            m->ntypes = i + 1;
        }
        break;
    case 2:
        n = count(s, NIMPORTS, "imports");
        for (uint32_t i = 0; i < n && !said->bad; i++) {
            name_of(s, who), name_of(s, name);
            const uint8_t kind = byte(s);
            if (said->bad) return;
            const int k = strcmp(who, "host") ? -1 : form_named(imports, NIMPORTS, name);
            if (kind || k < 0) { refuse(said, "it asks for %s.%s, which the game does not have", who, name); return; }
            const uint32_t type = u32(s);
            if (!is_form(m, said, type, &imports[k]) || m->asked >> k & 1)
                refuse(said, "it asks for %s.%s in another form than the game has, or twice", who, name);
            m->asked |= 1ull << k, m->nimports++;
        }
        break;
    case 3:
        n = count(s, FUNCS, "functions");
        for (uint32_t i = 0; i < n; i++) m->funcs[i] = u32(s);
        m->nfuncs = n;
        break;
    case 4:
        n = count(s, 1, "tables");
        for (uint32_t i = 0; i < n; i++) {
            if (byte(s) != 0x70) refuse(said, "a table of a kind the game does not run");
            limits(s, "table entries", TABLE, 0);
        }
        break;
    case 5:
        m->memories = count(s, 1, "memories");
        if (m->memories) limits(s, "memory pages", PAGES, 1);
        break;
    case 6:
        count(s, GLOBALS, "globals"), s->at = s->n;
        break;
    case 7:
        n = count(s, NEXPORTS + 1, "exports");
        for (uint32_t i = 0; i < n && !said->bad; i++) {
            name_of(s, name);
            const uint8_t kind = byte(s);
            const uint32_t index = u32(s);
            const int memory = !strcmp(name, "memory") && kind == 2 && !index, k = form_named(exports, NEXPORTS, name);
            if (memory ? m->memory : kind || k < 0 || m->has >> k & 1) {
                refuse(said, "it offers %s, which the game does not use, or twice", name);
                return;
            }
            if (memory) m->memory = 1;
            else m->has |= 1ull << k, m->at[k] = index;
        }
        break;
    case 8:
        u32(s);
        break;
    case 9: case 11:
        count(s, SEGMENTS, "segments"), s->at = s->n;
        break;
    case 12:
        count(s, SEGMENTS, "segments");
        break;
    case 10:
        if (s->n > CODE_MAX) { refuse(said, "too much code: %zu bytes, at most %d", s->n, CODE_MAX); return; }
        if (count(s, FUNCS, "functions") != m->nfuncs) refuse(said, "the file is damaged: functions without code");
        for (uint32_t i = 0; i < m->nfuncs && !said->bad; i++) {
            const uint32_t size = count(s, BODY_MAX, "bytes in one function");
            Reader f = {take(s, size), size, 0, said};
            uint64_t locals = 0;
            for (uint32_t k = count(&f, LOCALS, "local variables"); k && !said->bad; k--) locals += u32(&f), byte(&f);
            if (locals > LOCALS) refuse(said, "too many local variables in one function, at most %d", LOCALS);
        }
        break;
    }
    if (!said->bad && s->at != s->n) refuse(said, "the file is damaged: part %d has bytes left over", sec);
}

int wasm_check(const uint8_t *data, size_t n, WasmChecked *out, char *why, size_t cap) {
    static const uint8_t order[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 12, 10, 11};
    Said said = {why, cap, 0};
    Reader r = {data, n, 0, &said};
    *out = (WasmChecked){0};
    if (n > FILE_MAX) return refuse(&said, "the file is too large: %zu bytes, at most %d", n, FILE_MAX);
    for (int i = 0; i < 2; i++) {
        const uint8_t *p = take(&r, 4);
        if (p && memcmp(p, i ? "\1\0\0" : "\0asm", 4)) refuse(&said, "this is not a WebAssembly 1.0 module");
    }
    Module *m = calloc(1, sizeof *m);
    uint8_t *kept = malloc(n + 1);
    if (!m || !kept) refuse(&said, "out of memory");
    size_t nkept = 8;
    if (!said.bad) memcpy(kept, data, 8);
    int last = -1;
    while (!said.bad && r.at < r.n) {
        const size_t from = r.at;
        const uint8_t sec = byte(&r);
        const uint32_t size = u32(&r);
        const uint8_t *body = take(&r, size);
        if (!body) break;
        if (!sec) continue;
        int place = 0;
        while (place < (int)sizeof order && order[place] != sec) place++;
        if (place == (int)sizeof order || place <= last) {
            refuse(&said, "the file is damaged: part %d is unknown, twice there or in the wrong place", sec);
            break;
        }
        last = place;
        memcpy(kept + nkept, data + from, r.at - from), nkept += r.at - from;
        Reader s = {body, size, 0, &said};
        section(m, sec, &s);
    }
    if (!said.bad && (!m->memories || !m->memory)) refuse(&said, "it has no memory the game can read (an export named memory)");
    if (!said.bad) {
        if (!m->has) refuse(&said, "it has no function the game calls (draw, init, on_started, on_enemy_defeated...)");
        if (m->has >> 1 & 7 && (m->has >> 1 & 7) != 7) refuse(&said, "a page needs all of screen_open, screen_input and screen_draw");
        for (int k = 0; k < NEXPORTS && !said.bad; k++) {
            const uint32_t i = m->at[k] - m->nimports;
            if (m->has >> k & 1 && (m->at[k] < m->nimports || i >= m->nfuncs || !is_form(m, &said, m->funcs[i], &exports[k])))
                refuse(&said, "it has no function %s in the form the game calls", exports[k].name);
        }
    }
    if (!said.bad) *out = (WasmChecked){kept, nkept, (int)m->nimports, m->has}, kept = NULL;
    free(kept), free(m);
    return !said.bad;
}

// ---- The step limit
typedef struct { char *p; size_t n, cap; int bad; } Buf;
static void put(Buf *b, const char *s, size_t n) {
    if (b->bad || !n) return;
    if (n > b->cap - b->n) {
        const size_t cap = (b->cap + n) * 2;
        char *p = realloc(b->p, cap);
        if (!p) { b->bad = 1; return; }
        b->p = p, b->cap = cap;
    }
    memcpy(b->p + b->n, s, n), b->n += n;
}
__attribute__((format(printf, 2, 3))) static void putf(Buf *b, const char *fmt, ...) {
    char t[96];
    va_list a;
    va_start(a, fmt);
    const int n = vsnprintf(t, sizeof t, fmt, a);
    va_end(a);
    put(b, t, (size_t)n < sizeof t ? (size_t)n : sizeof t - 1);
}

typedef struct { const char *s; size_t n; } Line;
static int is_line(Line l, const char *s) { return l.n == strlen(s) && !memcmp(l.s, s, l.n); }
static int is_word(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
static size_t blanks(Line l) {
    size_t i = 0;
    while (i < l.n && (l.s[i] == ' ' || l.s[i] == '\t')) i++;
    return i;
}
// "var_L12" at i, a loop's label: its number, and *end behind it. -1: not one.
static long loop_at(Line l, size_t i, size_t *end) {
    if (l.n - i < 6 || memcmp(l.s + i, "var_L", 5)) return -1;
    long v = 0;
    size_t k = i + 5;
    while (k < l.n && l.s[k] >= '0' && l.s[k] <= '9' && v < 10000000) v = v * 10 + (l.s[k++] - '0');
    *end = k;
    return k > i + 5 ? v : -1;
}
static long label_of(Line l, size_t *end) {
    const long v = loop_at(l, blanks(l), end);
    return v >= 0 && *end < l.n && l.s[*end] == ':' ? (++*end, v) : -1;
}
// memory_fill(, w2c_mod_table_copy( and the like at a line's start
static int is_bulk(Line l) {
    const size_t a = blanks(l);
    size_t b = a;
    while (b < l.n && is_word(l.s[b])) b++;
    if (b == l.n || l.s[b] != '(' || b - a < 6) return 0;
    const char *op = l.s + b - 5;
    if (memcmp(op, "_fill", 5) && memcmp(op, "_copy", 5) && memcmp(op, "_init", 5)) return 0;
    const size_t n = b - 5 - a;
    return (n == 6 && !memcmp(l.s + a, "memory", 6)) || (n > 6 && !memcmp(op - 6, "_table", 6));
}
// its last argument, "..., name);" at the line's end, or "..., name, instance);" for a table's init: how many bytes or entries
static int last_argument(Line l, Line *arg) {
    static const char after[] = ", instance";
    if (l.n < 5 || memcmp(l.s + l.n - 2, ");", 2)) return 0;
    size_t b = l.n - 2;
    if (b > sizeof after && !memcmp(l.s + b - (sizeof after - 1), after, sizeof after - 1)) b -= sizeof after - 1;
    size_t a = b;
    while (a > 0 && is_word(l.s[a - 1])) a--;
    if (a == b || a < 2 || memcmp(l.s + a - 2, ", ", 2)) return 0;
    *arg = (Line){l.s + a, b - a};
    return 1;
}

// "wasm_rt_funcref_t var_r0" or the like: a reference held in a variable. Every way to read, change or grow a table needs one, a call
// through the table does not.
static int has_reference(Line l) {
    for (size_t i = 0; i + 6 <= l.n; i++)
        if (!memcmp(l.s + i, "ref_t ", 6)) return 1;
    return 0;
}

enum { LOOPS = 1 << 16 };
static const char *steps_in(const Line *body, size_t n, uint32_t *last, Buf *out) {   // last: all 0; the last goto a loop's label has, + 1
    const char *why = NULL;
    size_t end, open = 0;   // loops with a jump back whose label did not come yet
    for (size_t k = 0; k < n; k++)
        for (size_t i = 0; i + 5 <= body[k].n; i++) {
            if (memcmp(body[k].s + i, "goto ", 5)) continue;
            const long v = loop_at(body[k], i + 5, &end);
            if (v < 0 || end >= body[k].n || body[k].s[end] != ';') continue;
            if (v >= LOOPS) return "too many loops in one function";
            open += !last[v], last[v] = (uint32_t)k + 1;
        }
    for (size_t k = 0; k < n && !why; k++) {
        const Line x = body[k];
        const long v = label_of(x, &end);
        Line arg;
        if (has_reference(x)) why = "it handles references, which the game does not run";
        else if (v >= LOOPS) why = "too many loops in one function";
        else if (v >= 0) {
            const size_t turn = last[v] > k + 1 ? last[v] - 1 - k : 0;
            open -= last[v] != 0, last[v] = 0;
            put(out, x.s, end), putf(out, " MOD_STEP(%zu);", 1 + turn / 32), put(out, x.s + end, x.n - end);
        } else if (is_bulk(x)) {
            if (last_argument(x, &arg)) put(out, "MOD_STEP_N(", 11), put(out, arg.s, arg.n), put(out, "); ", 3), put(out, x.s, x.n);
            else why = "a bulk memory call in a form the step limit does not know";
        } else put(out, x.s, x.n);
        put(out, "\n", 1);
    }
    return !why && open ? "a loop in a form the step limit does not know" : why;
}

char *wasm_step_pass(const char *c, size_t n, size_t *out_n, char *why, size_t cap) {
    size_t nlines = 1, funcs = 0, end;
    for (size_t i = 0; i < n; i++) nlines += c[i] == '\n';
    Line *lines = malloc(nlines * sizeof *lines);
    uint32_t *last = calloc(LOOPS, sizeof *last);
    Buf out = {0};
    const char *no = lines && last ? NULL : "out of memory";
    if (!no) {
        size_t at = 0, from = 0;
        for (size_t i = 0; i <= n; i++)
            if (i == n || c[i] == '\n') lines[at++] = (Line){c + from, i - from - (i > from && c[i - 1] == '\r')}, from = i + 1;
    }
    for (size_t i = 0; i < nlines && !no; i++) {
        if (!is_line(lines[i], "  FUNC_PROLOGUE;")) {
            put(&out, lines[i].s, lines[i].n);
            if (i + 1 < nlines) put(&out, "\n", 1);
            if (label_of(lines[i], &end) >= 0) no = "a loop outside the functions the step limit knows";
            continue;
        }
        size_t to = i + 1;
        while (to < nlines && !is_line(lines[to], "}")) to++;
        if (to == nlines) { no = "code in a form the step limit does not know"; break; }
        funcs++;
        putf(&out, "  MOD_ENTER(); MOD_STEP(%zu);\n", 1 + (to - i - 1) / 32);
        no = steps_in(lines + i + 1, to - i - 1, last, &out);
        i = to - 1;
    }
    // nothing may slip by: a prologue the loop above did not see
    if (!no && out.bad) no = "out of memory";
    if (!no) {
        int seen = !funcs;
        put(&out, "", 1);
        if (!out.bad) seen |= strlen(out.p) != out.n - 1 || strstr(out.p, "FUNC_PROLOGUE;\n") != NULL;
        if (out.bad) no = "out of memory";
        else if (seen) no = "code in a form the step limit does not know";
    }
    free(lines), free(last);
    if (no) {
        free(out.p);
        snprintf(why, cap, "%s", no);
        return NULL;
    }
    *out_n = out.n - 1;
    return out.p;
}
