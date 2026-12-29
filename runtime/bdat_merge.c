// Merging the BDAT data tables of several game-file mods, so that mods which each ship a whole bdat/common.bdat can
// be on together. The rules, and why: docs/bdat-merge.md.
//
// The layout (version 4 with hashed names, as XCX DE 2.0.0 ships it), all little-endian:
//   file   'BDAT', 0x01001004, table count, file size, then one u32 offset per table; tables are 4-byte aligned
//   table  'BDAT', 0x3004, column count, row count, base id, 0, then offsets from the table start of the columns,
//          the hash index, the rows and the string table, the row length and the string table length
//   column 3 bytes: type (1 u8, 2 u16, 3 u32, 4 i8, 5 i16, 6 i32, 7 string, 8 float, 9 hash, 10 u8, 11 string,
//          12 u8, 13 u16) and the offset of the name's hash in the string table (u16)
//   index  one (hash, row) pair per distinct value of column 0 when that is a hash column, sorted, the first row of
//          a value kept
//   strings 0 (names are hashes), the table's name hash, one u32 kept as it is, one u32 per column name, then the
//          strings of the string cells, NUL-terminated, each distinct one once; an empty string points at the 0
// The game's own tables also hold a block of plain-text debug names before the columns. Mod tools drop it, and so
// does write_table, which makes the tables merged from several mods and those of one mod that lacked something of the
// game's; every other table keeps its bytes.
//
// Mod files come from anywhere, so every offset is checked before it is read.
#include "bdat_merge.h"
#include "mod_ids.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_MODS BDAT_MODS_MAX
_Static_assert(MAX_MODS <= 256, "a mod's index is a byte (Entry.mod)");
#define NONE UINT32_MAX

static const uint8_t TSIZE[14] = {0, 1, 2, 4, 1, 2, 4, 4, 4, 4, 1, 4, 1, 2};
#define IS_STR(t) ((t) == 7 || (t) == 11)

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint16_t rd16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static void wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static void wr16(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }

typedef struct {
    const uint8_t *p;           // the table's bytes, up to the next table
    uint32_t len;
    uint32_t cc, rc, base, ro, rl, so, sl, name, extra;
    const uint8_t *cols;        // cc columns of 3 bytes
    uint32_t *off;              // each column's offset in a row
} Tab;

typedef struct {
    uint32_t count;
    Tab *t;
} File;

static void file_free(File *f) {
    for (uint32_t i = 0; f->t && i < f->count; i++) free(f->t[i].off);
    free(f->t);
    f->t = NULL;
}

static const uint8_t *cell(const Tab *t, uint32_t r, uint32_t c) { return t->p + t->ro + (size_t)r * t->rl + t->off[c]; }
static uint8_t ctype(const Tab *t, uint32_t c) { return t->cols[3 * c]; }
static uint32_t cname(const Tab *t, uint32_t c) { return rd32(t->p + t->so + rd16(t->cols + 3 * c + 1)); }
static uint32_t key(const Tab *t, uint32_t r) { return rd32(cell(t, r, 0)); }

// The string a string cell points at (checked when the table was read), its length in *n.
static const char *cstr(const Tab *t, uint32_t r, uint32_t c, size_t *n) {
    const char *s = (const char *)t->p + t->so + rd32(cell(t, r, c));
    *n = strlen(s);
    return s;
}

static int read_table(const uint8_t *p, uint32_t len, Tab *t) {
    memset(t, 0, sizeof *t);
    if (len < 48 || memcmp(p, "BDAT", 4) || rd32(p + 4) != 0x3004 || rd32(p + 20)) return 0;
    t->p = p;
    t->len = len;
    t->cc = rd32(p + 8);
    t->rc = rd32(p + 12);
    t->base = rd32(p + 16);
    uint32_t co = rd32(p + 24);
    t->ro = rd32(p + 32);
    t->rl = rd32(p + 36);
    t->so = rd32(p + 40);
    t->sl = rd32(p + 44);
    if (!t->cc || t->cc > 4096 || (uint64_t)co + 3ull * t->cc > len || (uint64_t)t->ro + (uint64_t)t->rl * t->rc > len ||
        (uint64_t)t->so + t->sl > len || t->sl < 9 || p[t->so])
        return 0;
    // its offsets and sizes: the header, the columns, the rows and the strings lie apart, in any order
    const uint64_t part[4][2] = {{0, 48}, {co, co + 3ull * t->cc}, {t->ro, t->ro + (uint64_t)t->rl * t->rc},
                                 {t->so, (uint64_t)t->so + t->sl}};
    for (int a = 0; a < 4; a++)
        for (int b = a + 1; b < 4; b++)
            if (part[a][0] < part[b][1] && part[b][0] < part[a][1] && part[a][0] < part[a][1] && part[b][0] < part[b][1])
                return 0;
    t->cols = p + co;
    t->name = rd32(p + t->so + 1);
    t->extra = rd32(p + t->so + 5);
    t->off = malloc(t->cc * sizeof *t->off);
    if (!t->off) return 0;
    uint32_t o = 0;
    for (uint32_t c = 0; c < t->cc; c++) {
        uint8_t ty = ctype(t, c);
        if (!ty || ty > 13 || (uint32_t)rd16(t->cols + 3 * c + 1) + 4 > t->sl) return 0;
        t->off[c] = o;
        o += TSIZE[ty];
    }
    if (o != t->rl) return 0;
    const uint8_t *s = p + t->so;
    for (uint32_t c = 0; c < t->cc; c++)
        if (IS_STR(ctype(t, c)))
            for (uint32_t r = 0; r < t->rc; r++) {
                uint32_t v = rd32(cell(t, r, c));
                if (v >= t->sl || !memchr(s + v, 0, t->sl - v)) return 0;
            }
    return 1;
}

static int read_file(const uint8_t *p, size_t n, File *f, char *why, size_t cap) {
    memset(f, 0, sizeof *f);
    if (n < 16 || n > 0xffffffffu || memcmp(p, "BDAT", 4) || rd32(p + 4) != 0x01001004 || rd32(p + 12) != n) {
        snprintf(why, cap, "not a BDAT file of the 2.0.0 layout");
        return 0;
    }
    f->count = rd32(p + 8);
    if (!f->count || 16 + 4ull * f->count > n || !(f->t = calloc(f->count, sizeof *f->t))) {
        snprintf(why, cap, "damaged table list");
        return 0;
    }
    for (uint32_t i = 0; i < f->count; i++) {
        uint32_t s = rd32(p + 16 + 4 * i), e = i + 1 < f->count ? rd32(p + 20 + 4 * i) : (uint32_t)n;
        if (s < 16 + 4 * f->count || e < s || e > n || !read_table(p + s, e - s, &f->t[i])) {
            snprintf(why, cap, "table %u is damaged", i);
            file_free(f);
            return 0;
        }
    }
    return 1;
}

// Debug string cells (type 11) are always alike: the developers' labels, which the game doesn't use and mod tools
// write back empty, are no change (docs/bdat-merge.md, "Debug names are not changes").
static int same_cell(const Tab *a, uint32_t ra, const Tab *b, uint32_t rb, uint32_t c) {
    if (ctype(a, c) == 11) return 1;
    if (IS_STR(ctype(a, c))) {
        size_t na, nb;
        const char *x = cstr(a, ra, c, &na), *y = cstr(b, rb, c, &nb);
        return na == nb && !memcmp(x, y, na);
    }
    return !memcmp(cell(a, ra, c), cell(b, rb, c), TSIZE[ctype(a, c)]);
}

static int same_row(const Tab *a, uint32_t ra, const Tab *b, uint32_t rb) {
    // Rows of the same bytes: every cell but the strings is alike, since a string cell holds only where its text is.
    // Mod tools keep the game's string order, so most rows of a mod's copy are the game's bytes (98.7% for two real
    // whole-file mods); then only the text cells are compared. Where a column's type differs, the cells are compared
    // as below.
    if (a->rl == b->rl && !memcmp(a->p + a->ro + (size_t)ra * a->rl, b->p + b->ro + (size_t)rb * b->rl, a->rl)) {
        uint32_t c = 0;
        for (; c < a->cc && ctype(a, c) == ctype(b, c); c++)
            if (ctype(a, c) == 7 && !same_cell(a, ra, b, rb, c)) return 0;
        if (c == a->cc) return 1;
    }
    for (uint32_t c = 0; c < a->cc; c++)
        if (ctype(a, c) != ctype(b, c) || !same_cell(a, ra, b, rb, c)) return 0;   // cells of another type differ
    return 1;
}

static int same_cols(const Tab *a, const Tab *b) {
    if (a->cc != b->cc) return 0;
    for (uint32_t c = 0; c < a->cc; c++)
        if (ctype(a, c) != ctype(b, c) || cname(a, c) != cname(b, c)) return 0;
    return 1;
}

// ---- sorted keys

typedef struct { uint32_t key, row; } Pair;

static int by_pair(const void *a, const void *b) {
    const Pair *x = a, *y = b;
    if (x->key != y->key) return (x->key > y->key) - (x->key < y->key);
    return (x->row > y->row) - (x->row < y->row);
}

// The table's (key, row) pairs sorted by key, NULL when out of memory; *unique says whether no key repeats.
static Pair *sorted_keys(const Tab *t, int *unique) {
    Pair *p = malloc((t->rc ? t->rc : 1) * sizeof *p);
    if (!p) return NULL;
    for (uint32_t r = 0; r < t->rc; r++) p[r] = (Pair){key(t, r), r};
    qsort(p, t->rc, sizeof *p, by_pair);
    *unique = 1;
    for (uint32_t r = 1; r < t->rc; r++)
        if (p[r].key == p[r - 1].key) *unique = 0;
    return p;
}

static uint32_t find_key(const Pair *p, uint32_t n, uint32_t k) {
    uint32_t lo = 0, hi = n;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (p[mid].key < k) lo = mid + 1;
        else hi = mid;
    }
    return lo < n && p[lo].key == k ? p[lo].row : NONE;
}

// A set of u32 values: open addressing, 0 stored apart.
typedef struct { uint32_t *v; uint32_t cap, n; int zero; } Set;

static int set_add(Set *s, uint32_t x) {
    if (!x) return s->zero = 1;
    if (2 * (s->n + 1) > s->cap) {
        Set t = {calloc(s->cap ? s->cap * 2 : 64, 4), s->cap ? s->cap * 2 : 64, 0, s->zero};
        if (!t.v) return 0;
        for (uint32_t i = 0; i < s->cap; i++)
            if (s->v[i]) set_add(&t, s->v[i]);
        free(s->v);
        *s = t;
    }
    uint32_t i = (x * 2654435761u) & (s->cap - 1);
    while (s->v[i] && s->v[i] != x) i = (i + 1) & (s->cap - 1);
    if (!s->v[i]) {
        s->v[i] = x;
        s->n++;
    }
    return 1;
}

static int set_has(const Set *s, uint32_t x) {
    if (!x) return s->zero;
    if (!s->cap) return 0;
    uint32_t i = (x * 2654435761u) & (s->cap - 1);
    while (s->v[i]) {
        if (s->v[i] == x) return 1;
        i = (i + 1) & (s->cap - 1);
    }
    return 0;
}

// ---- one mod's change to one table

enum { SAME, CHANGES, OPAQUE };

typedef struct {
    uint8_t kind;
    const char *reason;        // OPAQUE
    uint32_t *pos;             // per mod row: the base row it is, or NONE (a row the mod adds)
    uint32_t *mpos;            // per base row: its mod row, or NONE (never in a copy complete_file made whole)
    uint8_t *edited;           // per base row: some cell differs
    uint8_t *removed;          // per base row: the mod takes it away ("$remove": its cells are empty); NULL: none
    uint32_t ninserts;
    int layout;                // base rows at other numbers or in another order
} Change;

static void change_free(Change *c) {
    free(c->pos);
    free(c->mpos);
    free(c->edited);
    free(c->removed);
    memset(c, 0, sizeof *c);
}

// Column c of t's row r holds nothing: 0, or the empty string.
static int empty_cell(const Tab *t, uint32_t r, uint32_t c) {
    size_t n;
    if (IS_STR(ctype(t, c))) return cstr(t, r, c, &n), !n;
    const uint8_t *p = cell(t, r, c);
    for (int i = 0; i < TSIZE[ctype(t, c)]; i++)
        if (p[i]) return 0;
    return 1;
}

// Half or more of the cells but the key and the debug names are equal, or with all every one: a row whose key was
// renamed. Cells empty in both rows say nothing (in a table of mostly empty cells any two rows would be alike).
static int similar(const Tab *a, uint32_t ra, const Tab *b, uint32_t rb, int all) {
    uint32_t n = 0, eq = 0;
    for (uint32_t c = 1; c < a->cc; c++) {
        if (ctype(a, c) == 11) continue;
        int same = same_cell(a, ra, b, rb, c);
        if (same && empty_cell(a, ra, c)) continue;
        n++;
        eq += (uint32_t)same;
    }
    return all ? n && eq == n : eq * 2 >= n;
}

static int finish(Change *ch, const Tab *b, const Tab *m) {
    if (!(ch->mpos = malloc((b->rc ? b->rc : 1) * sizeof *ch->mpos)) || !(ch->edited = calloc(b->rc + 1, 1))) return 0;
    for (uint32_t r = 0; r < b->rc; r++) ch->mpos[r] = NONE;
    for (uint32_t i = 0; i < m->rc; i++) {
        uint32_t r = ch->pos[i];
        if (r == NONE) {
            ch->ninserts++;
            continue;
        }
        ch->mpos[r] = i;
        ch->edited[r] = !same_row(b, r, m, i);
        if (i != r) ch->layout = 1;
    }
    int any = ch->ninserts || ch->layout;
    for (uint32_t r = 0; r < b->rc; r++) {
        if (ch->mpos[r] == NONE) {   // never in a copy complete_file made whole
            change_free(ch);
            ch->kind = OPAQUE;
            ch->reason = "it lacks some of the game's rows";
            return 1;
        }
        any |= ch->edited[r];
    }
    if (!any) {
        change_free(ch);
        ch->kind = SAME;
    }
    return 1;
}

// placed: complete_table put b's rows at their numbers in m, so a row of another key there is b's row all the same.
static int align_keyed(const Tab *b, const Pair *bk, const Tab *m, int placed, Change *ch) {
    if (!(ch->pos = malloc((m->rc ? m->rc : 1) * sizeof *ch->pos))) return 0;
    int order = 1;
    uint32_t last = NONE;
    for (uint32_t i = 0; i < m->rc; i++) ch->pos[i] = find_key(bk, b->rc, key(m, i));
    if (placed) {
        uint8_t *found = calloc(b->rc + 1, 1);   // b's rows known by their keys
        if (!found) return 0;
        for (uint32_t i = 0; i < m->rc; i++)
            if (ch->pos[i] != NONE) found[ch->pos[i]] = 1;
        for (uint32_t i = 0; i < m->rc && i < b->rc; i++)
            if (ch->pos[i] == NONE && !found[i]) ch->pos[i] = i;
        free(found);
    }
    for (uint32_t i = 0; i < m->rc; i++) {
        if (ch->pos[i] != NONE) {
            if (last != NONE && ch->pos[i] <= last) order = 0;
            last = ch->pos[i];
        }
    }
    if (order) {
        // rows left over on both sides between the same matched rows: paired in order when similar (renamed keys)
        uint32_t m0 = 0, b0 = 0;   // the first mod and base rows after the last matched pair
        for (uint32_t i = 0; i <= m->rc; i++) {
            if (i < m->rc && ch->pos[i] == NONE) continue;
            uint32_t b1 = i < m->rc ? ch->pos[i] : b->rc, free_row = b0;
            int even = i - m0 == b1 - b0;   // then an empty row (key 0) is the one at its place (match_rows)
            for (uint32_t mi = m0; mi < i; mi++)
                for (uint32_t r = free_row; r < b1; r++)
                    if (similar(m, mi, b, r, 0) || (even && !key(b, r) && mi - m0 == r - b0)) {
                        ch->pos[mi] = r;
                        free_row = r + 1;
                        break;
                    }
            m0 = i + 1;
            b0 = b1 + 1;
        }
    }
    return finish(ch, b, m);
}

static int align_positional(const Tab *b, const Pair *bk, const Tab *m, Change *ch) {
    uint32_t n = b->rc < m->rc ? b->rc : m->rc;
    for (uint32_t i = 0; bk && i < n; i++)
        if (key(m, i) != key(b, i) && find_key(bk, b->rc, key(m, i)) != NONE) {
            ch->kind = OPAQUE;
            ch->reason = "rows moved (it gives a row another row's key)";
            return 1;
        }
    if (!(ch->pos = malloc((m->rc ? m->rc : 1) * sizeof *ch->pos))) return 0;
    for (uint32_t i = 0; i < m->rc; i++) ch->pos[i] = i < n ? i : NONE;
    return finish(ch, b, m);
}

// bk: base's sorted keys (NULL when column 0 isn't a hash), bunique: no key repeats.
// The same columns, first row number and rows: two copies of a table alike.
static int same_table(const Tab *a, const Tab *b) {
    if (!same_cols(a, b) || a->base != b->base || a->rc != b->rc) return 0;
    for (uint32_t r = 0; r < a->rc; r++)
        if (!same_row(a, r, b, r)) return 0;
    return 1;
}

static int classify(const Tab *b, const Pair *bk, int bunique, const Tab *m, int placed, Change *ch) {
    memset(ch, 0, sizeof *ch);
    // the same bytes: the same table (a mod's file made from its JSON tables keeps the game's other tables as they are)
    if (b->len == m->len && !memcmp(b->p, m->p, b->len)) return 1;
    if (!same_cols(b, m)) {
        ch->kind = OPAQUE;
        ch->reason = "other columns";
        return 1;
    }
    if (m->base != b->base) {
        ch->kind = OPAQUE;
        ch->reason = "another first row number";
        return 1;
    }
    int same = m->rc == b->rc;
    for (uint32_t r = 0; same && r < b->rc; r++) same = same_row(b, r, m, r);
    if (same) return 1;
    ch->kind = CHANGES;
    if (bk && bunique) {
        int munique;
        Pair *mk = sorted_keys(m, &munique);
        if (!mk) return 0;
        free(mk);
        if (munique) return align_keyed(b, bk, m, placed, ch);
    }
    return align_positional(b, bk, m, ch);
}

// ---- writing a merged table

typedef struct { uint8_t *p; size_t n, cap; } Buf;

static int put(Buf *b, const void *d, size_t n) {
    if (b->n + n > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        while (cap < b->n + n) cap *= 2;
        uint8_t *q = realloc(b->p, cap);
        if (!q) return 0;
        b->p = q;
        b->cap = cap;
    }
    if (d) memcpy(b->p + b->n, d, n);
    else memset(b->p + b->n, 0, n);
    b->n += n;
    return 1;
}

// Distinct strings of the string table: open addressing on FNV-1a, offsets into the table being written.
typedef struct { uint32_t *slot; uint32_t cap; } Interns;

static uint32_t fnv(const char *s, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ (uint8_t)s[i]) * 16777619u;
    return h;
}

// The string's offset in st, added at the end the first time; UINT32_MAX when out of memory or room.
static uint32_t intern(Interns *in, Buf *st, const char *s, size_t n) {
    if (!n) return 0;
    uint32_t i = fnv(s, n) & (in->cap - 1);
    for (; in->slot[i]; i = (i + 1) & (in->cap - 1)) {
        const char *o = (const char *)st->p + in->slot[i];
        if (!strncmp(o, s, n) && !o[n]) return in->slot[i];
    }
    if (st->n + n + 1 > 0xffffffffu) return UINT32_MAX;
    uint32_t off = (uint32_t)st->n;
    if (!put(st, s, n) || !put(st, NULL, 1)) return UINT32_MAX;
    in->slot[i] = off;
    return off;
}

// Where an output cell comes from: src[t] (0 the base table, k + 1 mods[k]'s), at row r.
typedef struct { uint32_t r; uint16_t t; } Src;   // t: 0 to MAX_MODS, one more than a byte holds

// Table b's columns and base id with rows rows; cell (r, c) comes from from[r * cc + c]. extra is the string table's
// kept word.
static int write_table(Buf *out, const Tab *b, const Tab *const *src, const Src *from, uint32_t rows, uint32_t extra) {
    uint32_t cc = b->cc, rl = b->rl;
    Buf st = {0}, rb = {0};
    Interns in = {0};
    Pair *pairs = NULL;
    int ok = 0;
    uint8_t head[9] = {0};
    wr32(head + 1, b->name);
    wr32(head + 5, extra);
    if (!put(&st, head, 9)) goto done;
    for (uint32_t c = 0; c < cc; c++) {
        uint8_t h[4];
        wr32(h, cname(b, c));
        if (!put(&st, h, 4)) goto done;
    }
    if (9 + 4ull * (cc - 1) > 0xffff) goto done;   // column name offsets are u16
    uint64_t strcols = 0;
    for (uint32_t c = 0; c < cc; c++) strcols += IS_STR(ctype(b, c));
    uint64_t want = (uint64_t)rows * strcols * 2 + 16;   // at most half full: every string cell may be distinct
    if (want > (1u << 30)) goto done;
    for (in.cap = 64; in.cap < want; in.cap *= 2) {}
    if (!(in.slot = calloc(in.cap, sizeof *in.slot)) || !put(&rb, NULL, (size_t)rl * rows)) goto done;
    for (uint32_t r = 0; r < rows; r++)
        for (uint32_t c = 0; c < cc; c++) {
            const Src *f = &from[(size_t)r * cc + c];
            const Tab *s = src[f->t];
            uint8_t *d = rb.p + (size_t)r * rl + b->off[c];
            if (IS_STR(ctype(b, c))) {
                size_t n;
                const char *str = cstr(s, f->r, c, &n);
                uint32_t o = intern(&in, &st, str, n);
                if (o == UINT32_MAX) goto done;
                wr32(d, o);
            } else {
                memcpy(d, cell(s, f->r, c), TSIZE[ctype(b, c)]);
            }
        }
    uint32_t keys = 0;
    if (ctype(b, 0) == 9 && rows) {
        if (!(pairs = malloc(rows * sizeof *pairs))) goto done;
        for (uint32_t r = 0; r < rows; r++) pairs[r] = (Pair){rd32(rb.p + (size_t)r * rl + b->off[0]), r};
        qsort(pairs, rows, sizeof *pairs, by_pair);
        for (uint32_t r = 0; r < rows; r++)
            if (!keys || pairs[r].key != pairs[keys - 1].key) pairs[keys++] = pairs[r];
    }
    uint32_t co = 48, ho = co + 3 * cc, ro = ho + 8 * keys;
    uint64_t so = (uint64_t)ro + (uint64_t)rl * rows;
    if (so + st.n > 0xffffffffu) goto done;
    uint8_t h[48];
    memcpy(h, "BDAT", 4);
    uint32_t f[11] = {0x3004, cc, rows, b->base, 0, co, ho, ro, rl, (uint32_t)so, (uint32_t)st.n};
    for (int i = 0; i < 11; i++) wr32(h + 4 + 4 * i, f[i]);
    if (!put(out, h, 48)) goto done;
    for (uint32_t c = 0; c < cc; c++) {
        uint8_t col[3] = {ctype(b, c)};
        wr16(col + 1, (uint16_t)(9 + 4 * c));
        if (!put(out, col, 3)) goto done;
    }
    for (uint32_t k = 0; k < keys; k++) {
        uint8_t e[8];
        wr32(e, pairs[k].key);
        wr32(e + 4, pairs[k].row);
        if (!put(out, e, 8)) goto done;
    }
    ok = put(out, rb.p, rb.n) && put(out, st.p, st.n) && put(out, NULL, (4 - (out->n & 3)) & 3);
done:
    free(st.p);
    free(rb.p);
    free(in.slot);
    free(pairs);
    return ok;
}

// ---- events

typedef struct {
    BdatNote note;
    void *ctx;
    BdatSummary *s;
    const BdatInput *mods;
} Events;

static void event(Events *ev, int kind, int mod, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void event(Events *ev, int kind, int mod, const char *fmt, ...) {
    static const char *const names[] = {"priority", "left out", "caveat", "adds nothing", "partly alike", "patched",
                                        "overlap", "kept"};
    if (kind == 0) ev->s->priority++;
    else if (kind == 1) ev->s->left_out++;
    else if (kind == 2) ev->s->caveats++;
    else if (kind == 3) ev->s->adds_nothing++;
    else if (kind == 4) ev->s->partly_alike++;   // "patched", "overlap" and "kept" lines are no events
                                                 // (docs/bdat-merge.md, "The report")
    if (!ev->note) return;
    char line[700];
    int n = snprintf(line, sizeof line, "%s: ", names[kind]);
    if (mod >= 0) n += snprintf(line + n, sizeof line - (size_t)n, "%s: ", ev->mods[mod].name);
    if (n < 0) n = 0;
    if ((size_t)n >= sizeof line) n = (int)sizeof line - 1;   // a long mod name: the line is cut, never overrun
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line + n, sizeof line - (size_t)n, fmt, ap);
    va_end(ap);
    for (char *c = line; *c; c++)   // a name or label of the mod's can't start a line of its own in the report
        if ((unsigned char)*c < 0x20) *c = ' ';
    ev->note(ev->ctx, line);
}
enum { PRIORITY, LEFT_OUT, CAVEAT, ADDS_NOTHING, PARTLY_ALIKE, PATCHED, OVERLAP, KEPT };

// ---- overlaps: the values two mods both change in one table, alike or not, for the mod catalog's attention
// (runtime/mod_catalog_attention.c). Of more than two mods on one value each lower one is compared with the one whose
// value is used. One "overlap" line per pair of mods and table (bdat_merge.h, "overlap: ..."): how
// many of those values are the same in both and how many differ, and a fingerprint of each mod's values there, so an
// acknowledgement of the difference can tell when either mod's values change; and, when every value they set
// differently is in one column, that column (the catalog can then name the setting more closely than the table).
#define OVERLAP_MAX 64   // pairs per table; more are not reported (a table that many mods change is rare)
typedef struct {
    uint8_t hi, lo;
    uint32_t same, differ;
    uint64_t fhi, flo;
    uint32_t col;    // the column name hash of the values set differently, while they are all in one column
    uint8_t mixed;   // they are in several columns (or a whole added row)
} Overlap;
typedef struct { Overlap v[OVERLAP_MAX]; int n, more; } Overlaps;   // more: a pair found no room

static uint64_t fold(uint64_t h, const void *p, size_t n) {
    for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)p)[i]) * 0x100000001b3ull;
    return h;
}

// h with the place (row id r, column c) and the value of t's row mr column c folded in: text by its bytes.
static uint64_t fold_cell(uint64_t h, const Tab *t, uint32_t mr, uint32_t r, uint32_t c) {
    uint32_t at[2] = {r, c};
    h = fold(h, at, sizeof at);
    if (IS_STR(ctype(t, c))) {
        size_t n;
        const char *s = cstr(t, mr, c, &n);
        return fold(h, s, n);
    }
    return fold(h, cell(t, mr, c), TSIZE[ctype(t, c)]);
}

static Overlap *overlap_of(Overlaps *o, int hi, int lo) {
    for (int i = 0; i < o->n; i++)
        if (o->v[i].hi == hi && o->v[i].lo == lo) return &o->v[i];
    if (o->n == OVERLAP_MAX) return o->more = 1, NULL;
    Overlap *v = &o->v[o->n++];
    *v = (Overlap){(uint8_t)hi, (uint8_t)lo, 0, 0, 0xcbf29ce484222325ull, 0xcbf29ce484222325ull, 0, 0};
    return v;
}

// The name a mod's JSON table gives table name (its file name, when that is not the 8 hex digits of a hash), or NULL.
static const char *json_table_name(const BdatInput *m, uint32_t name) {
    for (int i = 0; i < m->njson; i++) {
        const char *s = m->json[i].stem;
        size_t n = strlen(s), hex = 0;
        while (hex < n && strchr("0123456789abcdefABCDEF", s[hex])) hex++;
        if (n == 8 && hex == 8) continue;
        if (bdat_merge_name_hash(s, n) == name) return s;
    }
    return NULL;
}

// v's values set differently: one more, in column hash col (or in a whole row: mixed).
static void differ_in(Overlap *v, uint32_t col, int whole_row) {
    if (whole_row || (v->differ && v->col != col)) v->mixed = 1;
    v->col = col;
    v->differ++;
}

// One line per pair: "overlap: <lower mod>: with <higher mod>: table <hash>[ <name>]: N same, M differ, <fingerprint
// of the higher mod's values> <the lower one's>[, column <hash>]" (the column when every differing value is in it).
static void overlap_lines(Events *ev, const Overlaps *o, uint32_t table) {
    if (o->more) event(ev, OVERLAP, -1, "table %08X: more than %d pairs of mods; the others are not reported", table, OVERLAP_MAX);
    for (int i = 0; i < o->n; i++) {
        const Overlap *v = &o->v[i];
        const char *nm = json_table_name(&ev->mods[v->lo], table);
        if (!nm) nm = json_table_name(&ev->mods[v->hi], table);
        char col[24] = "";
        if (v->differ && !v->mixed) snprintf(col, sizeof col, ", column %08X", v->col);
        event(ev, OVERLAP, v->lo, "with %s: table %08X%s%s: %u same, %u differ, %016llX %016llX%s",
              ev->mods[v->hi].name, table, nm ? " " : "", nm ? nm : "", v->same, v->differ, (unsigned long long)v->fhi,
              (unsigned long long)v->flo, col);
    }
}

static void rowname(const Tab *t, uint32_t r, char *out, size_t cap) {
    if (ctype(t, 0) == 9) snprintf(out, cap, "row %u (key %08X)", t->base + r, key(t, r));
    else snprintf(out, cap, "row %u", t->base + r);
}

// ---- what a mod's whole table lacks (docs/bdat-merge.md, "What a whole table lacks")
//
// A whole table is the game's table of one day with a mod's changes in it. Rows, columns and tables the game got since
// are not in it, and taken as it is, it would take them out of the game. So before anything else each whole table of
// a mod gets back what it lacks of the game's: the mod's own values and order stay, the game's rows it lacks go back to
// the numbers the game finds them by.

// What one of the game's tables was found to lack in the mod's copy.
typedef struct {
    uint8_t seen;      // the mod has a whole table of it (or a whole file, which lacks the table)
    uint8_t whole;     // the mod's file has no such table: the game's is used
    uint8_t placed;    // rows were put back and the game's are all at their numbers, the mod's own after them
    uint8_t mixed;     // the mod's own order with rows of the game's put back: a row's number is neither one's for sure
    uint8_t *kept;     // per row of the game's: lacked (NULL: none)
    uint32_t rows, cols;
    const char *lost;  // why they can't be put back (NULL: they are back)
    uint16_t old;      // the mod's is this older version's (BdatOldTable.version), unchanged: the game's is used
} Lack;
typedef struct { uint32_t table, was, now; } Shift;   // a row the mod adds: its row in the mod's table, and in the whole one
typedef struct {
    Lack *v;   // per table of the game's file
    uint32_t n;
    Shift *s;
    int ns, caps;
    const BdatInput *in;   // the mod, for the rows its mod.json says are its own
    int (*going)(void *ctx);   // asked now and then in long comparisons; 0 ends the look (bdat_merge_lacks; NULL: none)
    void *ctx;
} Lacks;

// Asked each time n rows were compared: 0 when the look is to end.
static int goes_on(const Lacks *l, uint32_t n) { return (n & 1023) || !l->going || l->going(l->ctx); }

static void lacks_free(Lacks *l) {
    for (uint32_t j = 0; l->v && j < l->n; j++) free(l->v[j].kept);
    free(l->v);
    free(l->s);
    *l = (Lacks){0};
}

static int shift_put(Lacks *l, Shift x) {
    if (l->ns == l->caps) {
        int cap = l->caps ? l->caps * 2 : 16;
        Shift *v = realloc(l->s, (size_t)cap * sizeof *v);
        if (!v) return 0;
        l->s = v;
        l->caps = cap;
    }
    l->s[l->ns++] = x;
    return 1;
}

// Row r of the table in the mod's own file -> its row in the copy made whole.
static uint32_t row_now(const Lacks *l, uint32_t table, uint32_t r) {
    for (int i = 0; i < l->ns; i++)
        if (l->s[i].table == table && l->s[i].was == r) return l->s[i].now;
    return r;
}

// Row r of t is empty: every cell but the key (the first column) and the debug names.
static int empty_row(const Tab *t, uint32_t r) {
    for (uint32_t c = 1; c < t->cc; c++)
        if (ctype(t, c) != 11 && !empty_cell(t, r, c)) return 0;
    return 1;
}

#define NUM_OF(a) (sizeof(a) / sizeof((a)[0]))
#define LOC_MENU 0x06FBB0CFu    // the map's location rows: row for row with the location table
// A row placed in table [0] takes the same row of table [1] with it.
static const uint32_t PARALLEL[][2] = {{BDAT_LOCATIONS, LOC_MENU}};

// Whether the mod's mod.json declares a row of table numbered from to to - 1 (in its own file) as one it adds: by the
// entry of the row, or of the row a parallel table's goes with.
static int declares(const BdatInput *in, uint32_t table, uint64_t from, uint64_t to) {
    for (int i = 0; in && i < in->nids; i++) {
        const BdatId *e = &in->ids[i];
        if (!e->has_local || e->local < from || e->local >= to) continue;
        uint32_t of = e->kind == BDAT_ID_REGION ? BDAT_FIELD_NAMES : e->kind == BDAT_ID_SITE ? BDAT_VEIN :
                      e->kind == BDAT_ID_ROW ? e->table : 0;
        if (of && of == table) return 1;
        for (size_t q = 0; of && q < NUM_OF(PARALLEL); q++)
            if (PARALLEL[q][0] == of && PARALLEL[q][1] == table) return 1;
    }
    return 0;
}

// Whether two of t's columns have one name. -1: out of memory.
static int name_twice(const Tab *t) {
    Pair *p = malloc(((size_t)t->cc + 1) * sizeof *p);
    if (!p) return -1;
    for (uint32_t c = 0; c < t->cc; c++) p[c] = (Pair){cname(t, c), c};
    qsort(p, t->cc, sizeof *p, by_pair);
    int twice = 0;
    for (uint32_t c = 1; c < t->cc && !twice; c++) twice = p[c].key == p[c - 1].key;
    free(p);
    return twice;
}

// t with its columns in the order of like's; at[c] says which of t's column c is (NONE: t has none, and the cells of
// column c are not to be read). own holds the view's columns: free it with the view.
static int view_of(const Tab *t, const Tab *like, Tab *v, uint32_t *at, uint8_t **own) {
    uint8_t *cols = malloc((size_t)like->cc * 3 + (size_t)like->cc * sizeof(uint32_t) + 4);
    if (!cols) return 0;
    *own = cols;
    *v = *t;
    v->cc = like->cc;
    v->off = malloc(like->cc * sizeof *v->off);
    if (!v->off) return 0;
    for (uint32_t c = 0; c < like->cc; c++) {
        uint32_t x = c;   // the one at the same place first: of tables with the same columns, each is itself
        if (c >= t->cc || cname(t, c) != cname(like, c))
            for (x = 0; x < t->cc && cname(t, x) != cname(like, c);) x++;
        at[c] = x < t->cc ? x : NONE;
        memcpy(cols + 3 * c, x < t->cc ? t->cols + 3 * x : like->cols + 3 * c, 3);
        v->off[c] = x < t->cc ? t->off[x] : 0;
    }
    v->cols = cols;
    return 1;
}

// Whether row ra of a and row rb of b, of the same columns, have the same in every cell but the first.
static int alike(const Tab *a, uint32_t ra, const Tab *b, uint32_t rb) {
    for (uint32_t c = 1; c < a->cc; c++)
        if (!same_cell(a, ra, b, rb, c)) return 0;
    return 1;
}

// Which row of g each row of m is, into pos (NONE: one the mod adds), g and m having the same columns. A row is known
// by its key where that is one of a kind; the rows left between two known ones are paired by what is in them. After the
// last known one a row of another key is only the game's when all else in it is the same: a row the mod adds has the
// number of one the game got later, and may be a changed copy of it. A row its mod.json declares (in) is one it adds.
// *order: m has the rows in g's order. 0 when out of memory, or canceled (all->going).
static int match_rows(const Tab *g, const Tab *m, const Lacks *all, uint32_t *pos, int *order) {
    const BdatInput *in = all->in;
    int own = declares(in, g->name, m->base, (uint64_t)m->base + m->rc);
#define DECLARED(i) (own && declares(in, g->name, (uint64_t)m->base + (i), (uint64_t)m->base + (i) + 1))
    *order = 1;
    if (ctype(g, 0) != 9) {   // no keys: the row number is all there is
        for (uint32_t i = 0; i < m->rc; i++) pos[i] = i < g->rc && !DECLARED(i) ? i : NONE;
        return 1;
    }
    int unique;
    Pair *gk = sorted_keys(g, &unique);
    uint8_t *known = calloc(g->rc + 1, 1);   // per row of g: 1 its key is one of a kind, 2 a row of m is it
    if (!gk || !known) {
        free(gk);
        free(known);
        return 0;
    }
    for (uint32_t x = 0; x < g->rc; x++)
        known[gk[x].row] = gk[x].key && !(x && gk[x - 1].key == gk[x].key) &&
                           !(x + 1 < g->rc && gk[x + 1].key == gk[x].key);
    uint32_t last = NONE;
    for (uint32_t i = 0; i < m->rc; i++) {
        uint32_t r = find_key(gk, g->rc, key(m, i));
        pos[i] = NONE;
        if (r == NONE || known[r] != 1) continue;   // a key said twice is the first row's
        known[r] = 2;
        pos[i] = r;
        if (last != NONE && r < last) *order = 0;
        last = r;
    }
    uint32_t tries = 1u << 24;   // rows compared at most: a file of nonsense ends too, its rows taken as added
    if (!*order) {
        // the rows whose key the game has more than once: to one of that key with the same in it, then to the one at the
        // same number, then in order
        for (int pass = 0; pass < 3; pass++)
            for (uint32_t i = 0; i < m->rc; i++) {
                if (pos[i] != NONE || DECLARED(i)) continue;
                uint32_t k = key(m, i), x = 0, hi = g->rc;
                while (x < hi) {
                    uint32_t mid = x + (hi - x) / 2;
                    if (gk[mid].key < k) x = mid + 1;
                    else hi = mid;
                }
                for (; x < g->rc && gk[x].key == k && tries; x++, tries--) {
                    if (!goes_on(all, tries)) goto canceled;
                    uint32_t r = gk[x].row;
                    if (known[r] || (pass == 0 && !alike(m, i, g, r)) || (pass == 1 && r != i)) continue;
                    known[r] = 2;
                    pos[i] = r;
                    break;
                }
            }
    } else {
        uint32_t m0 = 0, g0 = 0;   // the first rows after the last known pair
        for (uint32_t i = 0; i <= m->rc; i++) {
            if (i < m->rc && pos[i] == NONE) continue;
            uint32_t g1 = i < m->rc ? pos[i] : g->rc, from = g0;
            int even = i - m0 == g1 - g0, fewer = i - m0 < g1 - g0, end = i == m->rc;
            for (uint32_t x = m0; x < i; x++) {
                if (DECLARED(x)) continue;
                for (uint32_t r = from; r < g1 && tries; r++, tries--) {
                    if (!goes_on(all, tries)) goto canceled;
                    if (key(m, x) == key(g, r) ? !fewer || x - m0 == r - g0 || similar(m, x, g, r, 0) :
                        similar(m, x, g, r, fewer || end) ||
                        (even && !known[r] && x - m0 == r - g0 && (!end || empty_row(g, r)))) {
                        pos[x] = r;
                        from = r + 1;
                        break;
                    }
                }
            }
            m0 = i + 1;
            g0 = g1 + 1;
        }
    }
    free(gk);
    free(known);
    return 1;
canceled:
    free(gk);
    free(known);
    return 0;
#undef DECLARED
}

// The rows of g that m lacks, as far as their numbers or keys tell, where the two can't be put together.
static int count_lacking(const Tab *g, const Tab *m, Lack *l) {
    if (!(l->kept = calloc(g->rc + 1, 1))) return 0;
    Pair *mk = NULL;
    int unique, keys = ctype(g, 0) == 9 && ctype(m, 0) == 9 && cname(g, 0) == cname(m, 0);
    if (keys && !(mk = sorted_keys(m, &unique))) return 0;
    for (uint32_t r = 0; r < g->rc; r++) {
        uint64_t id = (uint64_t)g->base + r;
        l->kept[r] = keys ? key(g, r) && find_key(mk, m->rc, key(g, r)) == NONE :
                            id < m->base || id >= (uint64_t)m->base + m->rc;
        l->rows += l->kept[r];
    }
    free(mk);
    return 1;
}

// The mod's whole table m of the game's table g, with what it lacks of g put back, into out; what that was into *l and
// the rows of the mod's own that got another place into *all. 1: out is that table; 0: m lacks nothing (or what it
// lacks can't be put back: l->lost), and out is empty; -1: out of memory.
static int complete_table(const Tab *g, const Tab *m, Buf *out, Lack *l, Lacks *all) {
    free(l->kept);
    *l = (Lack){.seen = 1};
    if (g->len == m->len && !memcmp(g->p, m->p, g->len)) return 0;
    int same = same_cols(g, m);
    if (same && g->base == m->base && m->rc >= g->rc) {   // most tables: every row at its place
        uint32_t r = 0;
        while (r < g->rc && (ctype(g, 0) != 9 || key(g, r) == key(m, r))) r++;
        if (r == g->rc && (ctype(g, 0) == 9 || !declares(all->in, g->name, g->base, (uint64_t)g->base + g->rc))) return 0;
    }
    uint32_t missing = 0, extra = 0;
    int odd = g->base != m->base ? 1 : 0;
    for (uint32_t c = 0; c < g->cc && !same; c++) {
        uint32_t x = 0;
        while (x < m->cc && cname(m, x) != cname(g, c)) x++;
        if (x == m->cc) {
            missing++;
            l->cols += ctype(g, c) != 11;   // the developers' labels are nothing a table can lack
        } else if (ctype(m, x) != ctype(g, c)) {
            odd = 2;
        }
    }
    for (uint32_t c = 0; c < m->cc && !same; c++) {
        uint32_t x = 0;
        while (x < g->cc && cname(g, x) != cname(m, c)) x++;
        extra += x == g->cc;
    }
    if (!odd && cname(g, 0) != cname(m, 0)) odd = 3;
    if (!odd && missing && extra) odd = 4;
    if (!odd && !same) {   // then which column of the one is which of the other isn't told by their names
        int a = name_twice(g), b = name_twice(m);
        if (a < 0 || b < 0) return -1;
        if (a || b) odd = 5;
    }
    if (odd) {
        static const char *const why[] = {"", "its rows start at another number", "a column has another type",
                                          "its first column is another one", "it has other columns in their place",
                                          "a column is in it twice"};
        if (!count_lacking(g, m, l)) return -1;
        if (l->rows || l->cols) l->lost = why[odd];
        return 0;
    }
    // Header: the game's columns, or the mod's when it has all of them and more. src: the game's table, the mod's and
    // a row of nothing, each with the header's columns.
    const Tab *h = extra ? m : g;
    Tab gv = *g, mv = *m, zv = *h, mm;
    const Tab *mg = g, *mc = m;   // both tables with the columns they share, for the comparison
    uint8_t *own[3] = {0}, *zero = NULL;
    uint32_t *at[2] = {0}, *pos = NULL, *goes = NULL, n = 0;
    Src *from = NULL;
    struct Pick { uint32_t g, m; } *pick = NULL;
    int ok = -1, order;
    gv.off = mv.off = mm.off = NULL;
    for (int i = 0; i < 2; i++)
        if (!(at[i] = malloc(h->cc * sizeof **at))) goto done;
    if (!view_of(g, h, &gv, at[0], &own[0]) || !view_of(m, h, &mv, at[1], &own[1])) goto done;
    if (!same) {   // compared by the columns both have: the ones of the table with fewer
        uint32_t *w = malloc((g->cc + m->cc) * sizeof *w);
        int good = w && view_of(extra ? m : g, extra ? g : m, &mm, w, &own[2]);
        free(w);
        if (!good) goto done;
        if (extra) mc = &mm;
        else mg = &mm;
    }
    if (!(pos = malloc((m->rc + 1) * sizeof *pos)) || !(goes = malloc((g->rc + 1) * sizeof *goes)) ||
        !(pick = malloc(((size_t)g->rc + m->rc + 1) * sizeof *pick)))
        goto done;
    if (!match_rows(mg, mc, all, pos, &order)) goto done;
    for (uint32_t r = 0; r < g->rc; r++) goes[r] = NONE;
    for (uint32_t i = 0; i < m->rc; i++)
        if (pos[i] != NONE) goes[pos[i]] = i;
    if (!(l->kept = calloc(g->rc + 1, 1))) goto done;
    for (uint32_t r = 0; r < g->rc; r++) l->rows += l->kept[r] = goes[r] == NONE;
    if (!l->rows && !missing) {
        ok = 0;
        goto done;
    }
    if (!l->rows) {   // only columns: the mod's rows as they are
        for (; n < m->rc; n++) pick[n] = (struct Pick){pos[n], n};
    } else {
        l->mixed = !order;
        l->placed = order != 0;
        // the game's rows at their numbers (in a table the mod has in its own order: those it lacks, and the mod's around
        // them in that order), then every row the mod adds: one between them would move the game's rows after it
        uint32_t i = 0;
        for (uint32_t r = 0; r < g->rc; r++) {
            if (order || goes[r] == NONE) {
                pick[n++] = (struct Pick){r, goes[r]};
                continue;
            }
            while (pos[i] == NONE) i++;   // as many rows of the mod's are the game's as there are places left for them
            pick[n++] = (struct Pick){pos[i], i};
            i++;
        }
        for (i = 0; i < m->rc; i++)
            if (pos[i] == NONE) pick[n++] = (struct Pick){NONE, i};
    }
    zv.ro = zv.so = 0;
    if (!(zero = calloc((size_t)h->rl + 4, 1)) || !(from = malloc(((size_t)n * h->cc + 1) * sizeof *from))) goto done;
    zv.p = zero;
    for (uint32_t o = 0; o < n; o++) {
        for (uint32_t c = 0; c < h->cc; c++)
            from[(size_t)o * h->cc + c] = pick[o].m != NONE && at[1][c] != NONE ? (Src){pick[o].m, 1} :
                                          pick[o].g != NONE && at[0][c] != NONE ? (Src){pick[o].g, 0} : (Src){0, 2};
        if (pick[o].g == NONE && pick[o].m != o && !shift_put(all, (Shift){g->name, pick[o].m, o})) goto done;
    }
    const Tab *src[3] = {&gv, &mv, &zv};
    ok = write_table(out, h, src, from, n, m->extra) ? 1 : -1;
done:
    if (ok < 0) {
        free(out->p);
        *out = (Buf){0};
    }
    free(gv.off);
    free(mv.off);
    free(mm.off);
    free(at[0]);
    free(at[1]);
    for (int i = 0; i < 3; i++) free(own[i]);
    free(zero);
    free(pos);
    free(goes);
    free(pick);
    free(from);
    return ok;
}

static const BdatOldTable OLD_TABLES[] = {
#include "bdat_old_tables.h"
};
static const BdatOldTable *old_tables = OLD_TABLES;
static int nold_tables = NUM_OF(OLD_TABLES);

void bdat_merge_set_old(const BdatOldTable *v, int n) {
    old_tables = v;
    nold_tables = n;
}

// What table t holds, as one number: its columns and rows, without the debug names and whatever a mod tool writes another
// way (the order of the texts, the word kept in the string table).
static uint64_t table_sum(const Tab *t) {
    uint64_t h = 0xcbf29ce484222325ull;
    uint32_t head[2] = {t->base, t->rc};
    h = fold(h, head, sizeof head);
    for (uint32_t c = 0; c < t->cc; c++) {
        uint32_t col[2] = {cname(t, c), ctype(t, c)};
        if (ctype(t, c) != 11) h = fold(h, col, sizeof col);
    }
    for (uint32_t r = 0; r < t->rc; r++)
        for (uint32_t c = 0; c < t->cc; c++) {
            if (ctype(t, c) == 11) continue;
            if (IS_STR(ctype(t, c))) {
                size_t n;
                const char *s = cstr(t, r, c, &n);
                h = fold(h, s, n + 1);
            } else {
                h = fold(h, cell(t, r, c), TSIZE[ctype(t, c)]);
            }
        }
    return h;
}

// The version of the game (100 for 1.0.0) whose table t is, unchanged; 0: none of the older ones'.
static uint16_t old_version(const Tab *t) {
    int i = 0;
    while (i < nold_tables && old_tables[i].table != t->name) i++;
    if (i == nold_tables) return 0;
    uint64_t sum = table_sum(t);
    for (; i < nold_tables; i++)
        if (old_tables[i].table == t->name && old_tables[i].sum == sum) return old_tables[i].version;
    return 0;
}

int bdat_merge_sums(const uint8_t *file, size_t n, void (*each)(void *ctx, uint32_t table, uint64_t sum), void *ctx) {
    File f;
    char why[300];
    if (!read_file(file, n, &f, why, sizeof why)) return 0;
    for (uint32_t j = 0; j < f.count; j++) each(ctx, f.t[j].name, table_sum(&f.t[j]));
    file_free(&f);
    return 1;
}

// The mod's whole file f of the game's file g, with the tables it lacks and what its tables lack put back. f's tables
// come out in the game's order, new ones of the mod's after them; *tabs_out (per table of f; NULL when nothing was
// made) holds the bytes of the tables that were made, for as long as f is used. 0 when out of memory.
static int complete_file(const File *g, File *f, Buf **tabs_out, Lacks *all) {
    int same = f->count == g->count, twice = 0, there = 1;
    uint32_t next = 0;
    for (uint32_t j = 0; same && j < g->count; j++) same = f->t[j].name == g->t[j].name;
    if (!same) {
        Pair *names = malloc((size_t)f->count * sizeof *names);
        if (!names) return 0;
        for (uint32_t x = 0; x < f->count; x++) names[x] = (Pair){f->t[x].name, x};
        qsort(names, f->count, sizeof *names, by_pair);
        for (uint32_t x = 1; x < f->count; x++) twice |= names[x].key == names[x - 1].key;
        uint32_t *at = malloc((size_t)g->count * sizeof *at);
        if (!at) {
            free(names);
            return 0;
        }
        for (uint32_t j = 0; j < g->count; j++) {
            at[j] = find_key(names, f->count, g->t[j].name);
            there &= at[j] != NONE && at[j] >= next;
            next = at[j] == NONE ? next : at[j] + 1;
        }
        free(names);
        if (twice) {   // a list that names a table twice is another list: nothing can be put into it
            for (uint32_t j = 0; j < g->count; j++)
                if (at[j] == NONE) all->v[j] = (Lack){.seen = 1, .whole = 1, .lost = "its list names a table twice"};
            free(at);
            return 1;
        }
        if (!there) {
            uint32_t n = g->count, w = g->count;
            for (uint32_t x = 0; x < f->count; x++) {
                uint32_t j = 0;
                while (j < g->count && at[j] != x) j++;
                n += j == g->count;
            }
            Tab *t = calloc(n, sizeof *t);
            int good = t != NULL;
            for (uint32_t j = 0; good && j < g->count; j++) {   // all memory first, so f stays usable without it
                if (at[j] != NONE) continue;
                t[j] = g->t[j];
                if (!(t[j].off = malloc(g->t[j].cc * sizeof *t[j].off))) good = 0;
                else memcpy(t[j].off, g->t[j].off, g->t[j].cc * sizeof *t[j].off);
            }
            if (!good || !(*tabs_out = calloc(n, sizeof **tabs_out))) {
                for (uint32_t j = 0; t && j < g->count; j++)
                    if (at[j] == NONE) free(t[j].off);
                free(t);
                free(at);
                return 0;
            }
            for (uint32_t x = 0; x < f->count; x++) {
                uint32_t j = 0;
                while (j < g->count && at[j] != x) j++;
                t[j < g->count ? j : w++] = f->t[x];
            }
            for (uint32_t j = 0; j < g->count; j++)
                if (at[j] == NONE) all->v[j] = (Lack){.seen = 1, .whole = 1};
            free(f->t);
            f->t = t;
            f->count = n;
        }
        free(at);
    }
    uint32_t x = 0;
    for (uint32_t j = 0; j < g->count; j++) {
        if (all->v[j].whole) {
            x = j + 1;
            continue;
        }
        while (x < f->count && f->t[x].name != g->t[j].name) x++;   // the mod's new tables may be among them
        if (x == f->count) break;
        Buf b = {0};
        Tab t;
        // a table of an older version of the game's, as it was there, is no change of the mod's: the game's own is used
        // (never an older one than the mod's)
        uint16_t old = f->t[x].len == g->t[j].len && !memcmp(f->t[x].p, g->t[j].p, g->t[j].len) ? 0 : old_version(&f->t[x]);
        if (old) {
            uint16_t now = old_version(&g->t[j]);
            if (now && now <= old) old = 0;
        }
        int nshift = all->ns, made = complete_table(&g->t[j], &f->t[x], &b, &all->v[j], all);
        if (made < 0) return 0;
        if (old) {   // what it lacks is counted all the same
            all->ns = nshift;
            all->v[j].old = old;
            all->v[j].lost = NULL;
            all->v[j].mixed = all->v[j].placed = 0;
            free(b.p);
            b = (Buf){0};
            if (!put(&b, g->t[j].p, g->t[j].len)) return 0;
            made = 1;
        }
        if (made) {
            if (!*tabs_out && !(*tabs_out = calloc(f->count, sizeof **tabs_out))) {
                free(b.p);
                return 0;
            }
            if (!read_table(b.p, (uint32_t)b.n, &t)) {
                free(t.off);
                free(b.p);
                return 0;
            }
            free(f->t[x].off);
            f->t[x] = t;
            (*tabs_out)[x] = b;
        }
        x++;
    }
    return 1;
}


// ---- merging one table that several mods change

typedef struct { uint32_t row; uint8_t kind, mod; } Entry;   // kind 0: base row; 1: mods[mod]'s added row

typedef struct {
    const Tab *b;
    const Tab *m[MAX_MODS];        // the mods' copies of the table (NULL: the mod's file is left out)
    Change *ch[MAX_MODS];
    const Set *refs;               // per mod: the hash values its changes put in cells, or its table used whole holds
    int n;
    Events *ev;
} Job;

static int grow(Entry **v, uint32_t *cap, uint32_t need) {
    if (need <= *cap) return 1;
    uint32_t c = *cap ? *cap * 2 : 64;
    while (c < need) c *= 2;
    Entry *q = realloc(*v, c * sizeof *q);
    if (!q) return 0;
    *v = q;
    *cap = c;
    return 1;
}

static int found_by_zone(uint32_t name);

// Which of the base table's rows are taken away ("$remove"; docs/bdat-merge.md, "Removed rows"), into gone (1 + the
// mod): a row the highest of the mods that remove it takes away stays away, unless a mod above it changes the row or
// the changes of another mod, or a table of its that is used whole, hold its key.
static void take_away(Job *j, const int *P, int np, uint16_t *gone, Overlaps *lap) {
    const Tab *t = j->b;
    Events *ev = j->ev;
    int hash = ctype(t, 0) == 9, any = 0;
    char rn[64];
    uint32_t lost[MAX_MODS] = {0}, first[MAX_MODS];   // per mod: its edits to rows that are gone
    int by[MAX_MODS];
    for (int w = 0; w < np; w++) any |= j->ch[P[w]]->removed != NULL;
    for (uint32_t r = 0; any && r < t->rc; r++) {
        int top = -1, at = 0;
        for (int w = 0; w < np && top < 0; w++)
            if (j->ch[P[w]]->removed && j->ch[P[w]]->removed[r]) {
                top = P[w];
                at = w;
            }
        if (top < 0) continue;
        uint8_t wants[MAX_MODS] = {0};   // the mods it is kept for
        int kept = 0;
        for (int w = 0; w < at; w++) {
            const Change *c = j->ch[P[w]];
            if (c->mpos[r] != NONE && c->edited[r]) kept = wants[P[w]] = 1;
        }
        for (int k = 0; hash && key(t, r) && k < j->n; k++) {
            const Change *c = j->ch[k];
            if (j->m[k] && c && !(c->removed && c->removed[r]) && set_has(&j->refs[k], key(t, r))) kept = wants[k] = 1;
        }
        rowname(t, r, rn, sizeof rn);
        if (kept) {
            char who[400] = "";
            size_t wl = 0;
            for (int k = 0; k < j->n && wl < sizeof who - 70; k++)
                if (wants[k])
                    wl += (size_t)snprintf(who + wl, sizeof who - wl, "%s%s", wl ? ", " : "", ev->mods[k].name);
            for (int w = at; w < np; w++)
                if (j->ch[P[w]]->removed && j->ch[P[w]]->removed[r])
                    event(ev, CAVEAT, P[w], "table %08X: %s is kept, although it removes it, for %s", t->name, rn, who);
        } else {
            gone[r] = (uint16_t)(top + 1);
        }
        // what another mod wants of the row than the one that decides it, for the catalog: the row as one value. Kept,
        // the highest mod that changes it decides (none: another table's row does); what the others that change it set
        // is compared cell by cell (merge_table).
        int decides = kept ? -1 : top;
        for (int w = 0; kept && w < at && decides < 0; w++)
            if (j->ch[P[w]]->mpos[r] != NONE && j->ch[P[w]]->edited[r]) decides = P[w];
        for (int w = 0; w < np; w++) {
            int k = P[w];
            const Change *c = j->ch[k];
            if (k == decides || c->mpos[r] == NONE || !c->edited[r]) continue;
            int removes = c->removed && c->removed[r], alike = removes && !kept, hi = decides, lo = k;
            Overlap *ov = decides < 0 || (kept && !removes) ? NULL : overlap_of(lap, hi, lo);
            if (ov) {
                if (alike) ov->same++;
                else differ_in(ov, 0, 1);
                for (uint32_t col = 0; col < t->cc; col++) {
                    ov->fhi = fold_cell(ov->fhi, j->m[hi], j->ch[hi]->mpos[r], t->base + r, col);
                    ov->flo = fold_cell(ov->flo, j->m[lo], j->ch[lo]->mpos[r], t->base + r, col);
                }
            }
            if (kept || removes) continue;
            if (!lost[k]++) {
                first[k] = r;
                by[k] = top;
            }
        }
    }
    for (int w = 0; any && w < np; w++) {
        int k = P[w];
        if (!lost[k]) continue;
        rowname(t, first[k], rn, sizeof rn);
        event(ev, LEFT_OUT, k, "table %08X: its edits to %u row%s that %s removes (%s%s)", t->name, lost[k],
              lost[k] > 1 ? "s" : "", ev->mods[by[k]].name, rn, lost[k] > 1 ? ", ..." : "");
    }
}

// Merges into out; 0 when out of memory.
static int merge_table(Job *j, int *P, int np, Buf *out, char *why, size_t why_cap) {
    const Tab *t = j->b;
    Events *ev = j->ev;
    char rn[64];
    int owner = -1;
    for (int w = 0; w < np; w++) {
        Change *c = j->ch[P[w]];
        if (!c->layout) continue;
        if (owner < 0) owner = P[w];
        else if (j->m[P[w]]->rc == j->m[owner]->rc &&
                 !memcmp(c->pos, j->ch[owner]->pos, (size_t)j->m[owner]->rc * sizeof *c->pos))
            continue;   // the same layout as the owner's (docs/bdat-merge.md, "Row layout"): nothing of it is left out
        else
            event(ev, LEFT_OUT, P[w], "table %08X: its order of the rows is not used; %s's is (rows it adds are kept, "
                  "at the end)", t->name, ev->mods[owner].name);
    }
    int keyed = 0;
    if (ctype(t, 0) == 9) {
        Pair *bk = sorted_keys(t, &keyed);
        free(bk);
    }
    uint32_t cap = 0, n = 0;
    Entry *seq = NULL;
    uint16_t *gone = calloc(t->rc + 1, sizeof *gone);   // per base row: 1 + the mod that takes it away
    Src *from = NULL;
    uint8_t *drop = NULL;
    Set added = {0};
    int ok = 0;
    Overlaps lap;   // the values two mods both change here (overlap_lines)
    lap.n = lap.more = 0;
    if (!gone) goto oom;
    if (owner >= 0) {
        const Change *c = j->ch[owner];
        if (!grow(&seq, &cap, j->m[owner]->rc + 1)) goto oom;
        for (uint32_t i = 0; i < j->m[owner]->rc; i++)
            seq[n++] = c->pos[i] != NONE ? (Entry){c->pos[i], 0, 0} : (Entry){i, 1, (uint8_t)owner};
    } else {
        if (!grow(&seq, &cap, t->rc + 1)) goto oom;
        for (uint32_t r = 0; r < t->rc; r++) seq[n++] = (Entry){r, 0, 0};
    }
    take_away(j, P, np, gone, &lap);
    // rows the other mods add, after the layout's: by key, the higher mod's; without keys, each list once
    for (uint32_t i = 0; keyed && i < n; i++)
        if (seq[i].kind && !set_add(&added, key(j->m[seq[i].mod], seq[i].row))) goto oom;
    int lists[MAX_MODS], nl = 0;
    for (int w = 0; w < np; w++) {
        int k = P[w];
        const Tab *m = j->m[k];
        const Change *c = j->ch[k];
        if (k == owner || !c->ninserts) continue;
        if (!keyed) {
            int dup = 0;
            for (int x = 0; x < nl && !dup; x++) {
                const Tab *o = j->m[lists[x]];
                const Change *oc = j->ch[lists[x]];
                if (oc->ninserts != c->ninserts) continue;
                dup = 1;
                for (uint32_t a = 0, b2 = 0; dup && a < m->rc; a++) {
                    if (c->pos[a] != NONE) continue;
                    while (oc->pos[b2] != NONE) b2++;
                    dup = same_row(m, a, o, b2++);
                }
            }
            if (dup) continue;
            lists[nl++] = k;
        }
        if (!grow(&seq, &cap, n + c->ninserts + 1)) goto oom;
        for (uint32_t i = 0; i < m->rc; i++) {
            if (c->pos[i] != NONE) continue;
            if (keyed) {
                uint32_t kv = key(m, i);
                if (set_has(&added, kv)) {
                    // added already, by a higher mod (or the layout's): the same row is kept once, silently
                    for (uint32_t x = 0; x < n; x++)
                        if (seq[x].kind && key(j->m[seq[x].mod], seq[x].row) == kv) {
                            Entry other = {i, 1, (uint8_t)k};   // the one not used
                            if (seq[x].mod > k) {   // the layout's, of a lower mod: its place, the higher one's row
                                other = seq[x];
                                seq[x] = (Entry){i, 1, (uint8_t)k};
                            }
                            const Tab *om = j->m[other.mod];
                            int alike = same_row(j->m[seq[x].mod], seq[x].row, om, other.row);
                            if (!alike)
                                event(ev, PRIORITY, -1, "table %08X: added row (key %08X): %s's, not %s's", t->name,
                                      kv, ev->mods[seq[x].mod].name, ev->mods[other.mod].name);
                            Overlap *ov = seq[x].mod != other.mod ? overlap_of(&lap, seq[x].mod, other.mod) : NULL;
                            if (ov) {   // the added row as one value, placed by its key
                                if (alike) ov->same++;
                                else differ_in(ov, 0, 1);
                                const Tab *hm = j->m[seq[x].mod];
                                for (uint32_t c = 0; c < hm->cc && c < om->cc; c++) {
                                    ov->fhi = fold_cell(ov->fhi, hm, seq[x].row, kv, c);
                                    ov->flo = fold_cell(ov->flo, om, other.row, kv, c);
                                }
                            }
                            break;
                        }
                    continue;
                }
                if (!set_add(&added, kv)) goto oom;
            }
            seq[n++] = (Entry){i, 1, (uint8_t)k};
        }
    }
    // cells: the base row with the edits applied, each cell the highest mod's that changes it, or the added row
    uint32_t cc = t->cc;
    const Tab *src[MAX_MODS + 1];
    src[0] = t;
    for (int k = 0; k < j->n; k++) src[k + 1] = j->m[k];
    if (!(from = malloc(((size_t)n * cc + 1) * sizeof *from)) || !(drop = calloc(n + 1, 1))) goto oom;
    for (uint32_t i = 0; i < n; i++) {
        Src *f = from + (size_t)i * cc;
        if (seq[i].kind) {
            for (uint32_t c = 0; c < cc; c++) f[c] = (Src){seq[i].row, (uint16_t)(seq[i].mod + 1)};
            continue;
        }
        uint32_t r = seq[i].row;
        for (uint32_t c = 0; c < cc; c++) f[c] = (Src){r, 0};
        if (gone[r])   // the empty row of the mod that takes it away, under the game's key
            for (uint32_t c = 1; c < cc; c++) f[c] = (Src){j->ch[gone[r] - 1]->mpos[r], gone[r]};
        for (int w = 0; w < np; w++) {
            int k = P[w];
            const Change *ch = j->ch[k];
            uint32_t mr = ch->mpos[r];
            if (mr == NONE || !ch->edited[r] || gone[r] || (ch->removed && ch->removed[r])) continue;
            for (uint32_t c = 0; c < cc; c++) {
                if (same_cell(t, r, j->m[k], mr, c)) continue;
                if (f[c].t) {   // a higher mod changed it too: its value is used
                    int hi = f[c].t - 1, alike = same_cell(src[f[c].t], f[c].r, j->m[k], mr, c);
                    if (!alike) {
                        rowname(t, r, rn, sizeof rn);
                        event(ev, PRIORITY, -1, "table %08X %s column %u: %s's value, not %s's", t->name, rn, c,
                              ev->mods[hi].name, ev->mods[k].name);
                    }
                    Overlap *ov = overlap_of(&lap, hi, k);
                    if (ov) {
                        if (alike) ov->same++;
                        else differ_in(ov, cname(t, c), 0);
                        ov->fhi = fold_cell(ov->fhi, src[f[c].t], f[c].r, t->base + r, c);
                        ov->flo = fold_cell(ov->flo, j->m[k], mr, t->base + r, c);
                    }
                    continue;
                }
                f[c] = (Src){mr, (uint16_t)(k + 1)};
            }
        }
    }
    // keys stay unique: the game's key, then the higher mod's
    if (keyed) {
        Pair *at = malloc((n + 1) * sizeof *at);
        if (!at) goto oom;
        int again = 1;
        // each round puts back the game's key of at least one renamed row, and the game's keys are unique, so it ends
        for (uint32_t round = 0; again && round <= n; round++) {
            again = 0;
            uint32_t na = 0;
            for (uint32_t i = 0; i < n; i++)
                if (!drop[i]) at[na++] = (Pair){rd32(cell(src[from[(size_t)i * cc].t], from[(size_t)i * cc].r, 0)), i};
            qsort(at, na, sizeof *at, by_pair);
            for (uint32_t x = 0; x + 1 < na; x++) {
                if (at[x].key != at[x + 1].key) continue;
                uint32_t a = at[x].row, b2 = at[x + 1].row;
                int ra = from[(size_t)a * cc].t ? from[(size_t)a * cc].t - 1 : -1;
                int rb = from[(size_t)b2 * cc].t ? from[(size_t)b2 * cc].t - 1 : -1;
                uint32_t lose = rb >= ra ? b2 : a;
                at[x + 1].row = lose == a ? b2 : a;   // the kept row meets the next one with this key
                if (seq[lose].kind) {
                    drop[lose] = 1;
                    event(ev, LEFT_OUT, seq[lose].mod, "table %08X: its added row (key %08X): another row has that key",
                          t->name, at[x].key);
                } else {
                    rowname(t, seq[lose].row, rn, sizeof rn);
                    event(ev, LEFT_OUT, from[(size_t)lose * cc].t - 1, "table %08X: its new key %08X for %s: another "
                          "row has that key", t->name, at[x].key, rn);
                    from[(size_t)lose * cc] = (Src){seq[lose].row, 0};
                    again = 1;
                }
            }
        }
        free(at);
    }
    uint32_t kept = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (drop[i]) continue;
        seq[kept] = seq[i];
        memmove(from + (size_t)kept * cc, from + (size_t)i * cc, cc * sizeof *from);
        kept++;
    }
    n = kept;
    // row numbers against each mod's own copy
    for (int w = 0; w < np; w++) {
        int k = P[w];
        uint32_t moved = 0, at_i = 0, at_p = 0;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t p = !seq[i].kind ? j->ch[k]->mpos[seq[i].row] : seq[i].mod == k ? seq[i].row : NONE;
            if (p != NONE && p != i) {
                if (!moved++) {
                    at_i = i;
                    at_p = p;
                }
            }
        }
        if (moved && !found_by_zone(t->name))   // tables the game searches by their zone column: not by number
            event(ev, CAVEAT, k, "table %08X: %u of its rows have other row numbers than in its copy (first: row %u "
                  "is its row %u); what points at them by number may point elsewhere", t->name, moved, t->base + at_i,
                  t->base + at_p);
    }
    if (!write_table(out, t, src, from, n, j->m[P[0]]->extra)) {
        snprintf(why, why_cap, "table %08X could not be written", t->name);
        goto done;
    }
    overlap_lines(ev, &lap, t->name);
    ok = 1;
    goto done;
oom:
    snprintf(why, why_cap, "out of memory");
done:
    free(added.v);
    free(seq);
    free(gone);
    free(from);
    free(drop);
    return ok;
}

// ---- bdat-toolset JSON tables
//
// Some mods ship only the tables they change, as bdat-toolset writes them with -f json, one file per table under
// bdat/<file>/<table>.json: {"schema": [{"name": n, "type": t}, ...], "rows": [{"$id": i, n: value, ...}, ...]}.
// A name is "<8 hex digits>" (the hash itself) or the plain name, which hashes with murmur3 (seed 0) to the game's.
// Hash cells are written the same way, strings as JSON strings, numbers as JSON numbers. Only whole tables are read
// (rows numbered one after another); such a table is the mod's copy of that table, and the game's copy (or the mod's
// full file) gives the rest. The reader is strict JSON (RFC 8259), with no NaN or Infinity and only valid UTF-8.

static uint32_t mm3(const uint8_t *d, size_t n) {
    uint32_t h = 0, k;
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        k = rd32(d + i) * 0xcc9e2d51u;
        k = (k << 15 | k >> 17) * 0x1b873593u;
        h ^= k;
        h = (h << 13 | h >> 19) * 5 + 0xe6546b64u;
    }
    k = 0;
    switch (n & 3) {
    case 3: k ^= (uint32_t)d[i + 2] << 16; /* fall through */
    case 2: k ^= (uint32_t)d[i + 1] << 8; /* fall through */
    case 1:
        k ^= d[i];
        k *= 0xcc9e2d51u;
        k = (k << 15 | k >> 17) * 0x1b873593u;
        h ^= k;
    }
    h ^= (uint32_t)n;
    h ^= h >> 16;
    h *= 0x85ebca6bu;
    h ^= h >> 13;
    h *= 0xc2b2ae35u;
    return h ^ (h >> 16);
}

static int hexval(int c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

// A name as bdat-toolset writes it: "<8 hex digits>" is the hash itself, anything else is hashed.
static uint32_t hashname(const char *s, size_t n) {
    if (n == 10 && s[0] == '<' && s[9] == '>') {
        uint32_t v = 0;
        int ok = 1;
        for (int i = 1; i < 9; i++) {
            int x = hexval((unsigned char)s[i]);
            ok &= x >= 0;
            v = v << 4 | (uint32_t)(x & 15);
        }
        if (ok) return v;
    }
    return mm3((const uint8_t *)s, n);
}

uint32_t bdat_merge_name_hash(const char *s, size_t n) { return hashname(s, n); }

uint32_t bdat_row_key(const char *mod, const char *name, size_t n) {
    char b[64 + 1 + 96];   // a mod's id has at most 63 bytes, a name 95 (docs/mod-state.md)
    size_t m = strlen(mod);
    if (m > 63) m = 63;
    if (n > 95) n = 95;
    memcpy(b, mod, m);
    b[m] = '/';
    memcpy(b + m + 1, name, n);
    return mm3((const uint8_t *)b, m + 1 + n);
}

enum { J_NULL, J_FALSE, J_TRUE, J_NUM, J_STR, J_ARR, J_OBJ };

typedef struct JNode JNode;
struct JNode {
    uint8_t type, isint;
    int64_t i;            // J_NUM with isint
    double d;             // J_NUM
    char *s;              // J_STR: UTF-8, NUL-terminated (may hold NULs: len counts them)
    size_t len;           // J_STR length; J_ARR / J_OBJ item count
    JNode **items;        // J_ARR values; J_OBJ values
    char **keys;          // J_OBJ keys
    size_t *klen;
};

// The parsed JSON's memory: taken from big blocks and given back all at once when the table is made. A large table's
// hundreds of thousands of nodes, keys and strings were as many mallocs and frees, most of the time of reading it.
typedef struct Block Block;
struct Block {
    Block *next;
    size_t used, cap;
};
#define BLOCK_HEAD ((sizeof(Block) + 15) & ~(size_t)15)
typedef struct { Block *head; int nblocks; } Arena;

// n bytes (16-aligned, not zeroed) from a; NULL when out of memory. Blocks grow from 1 MiB to 32 MiB.
static void *aget(Arena *a, size_t n) {
    n = (n + 15) & ~(size_t)15;
    Block *b = a->head;
    if (!b || b->cap - b->used < n) {
        size_t cap = (size_t)1 << (20 + (a->nblocks < 5 ? a->nblocks : 5));
        if (cap < n) cap = n;
        if (!(b = malloc(BLOCK_HEAD + cap))) return NULL;
        *b = (Block){a->head, 0, cap};
        a->head = b;
        a->nblocks++;
    }
    void *p = (uint8_t *)b + BLOCK_HEAD + b->used;
    b->used += n;
    return p;
}

static void afree(Arena *a) {
    for (Block *b = a->head, *next; b; b = next) {
        next = b->next;
        free(b);
    }
    *a = (Arena){0};
}

typedef struct { const char *p, *end; int depth, bad; Arena *a; } JParse;

static void jws(JParse *j) {
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) j->p++;
}

static int put_utf8(Buf *b, uint32_t c) {
    uint8_t u[4];
    size_t n;
    if (c < 0x80) u[0] = (uint8_t)c, n = 1;
    else if (c < 0x800) u[0] = (uint8_t)(0xc0 | c >> 6), u[1] = (uint8_t)(0x80 | (c & 63)), n = 2;
    else if (c < 0x10000)
        u[0] = (uint8_t)(0xe0 | c >> 12), u[1] = (uint8_t)(0x80 | (c >> 6 & 63)), u[2] = (uint8_t)(0x80 | (c & 63)), n = 3;
    else
        u[0] = (uint8_t)(0xf0 | c >> 18), u[1] = (uint8_t)(0x80 | (c >> 12 & 63)), u[2] = (uint8_t)(0x80 | (c >> 6 & 63)),
        u[3] = (uint8_t)(0x80 | (c & 63)), n = 4;
    return put(b, u, n);
}

// A JSON string at j->p (on the opening quote) into *s (in j->a, NUL-terminated) and *len.
static int jstring(JParse *j, char **s, size_t *len) {
    // A string without escapes (nearly every string in a bdat-toolset table) is its bytes as they are. The Buf below
    // starts at 4 KiB, which for a table's hundreds of thousands of names and values made the parse most of a merge's
    // time.
    const char *q = j->p + 1;
    while (q < j->end && *q != '"' && *q != '\\' && (unsigned char)*q >= 0x20) q++;
    if (q < j->end && *q == '"') {
        size_t n = (size_t)(q - j->p - 1);
        char *o = aget(j->a, n + 1);
        if (!o) return 0;
        memcpy(o, j->p + 1, n);
        o[n] = 0;
        *s = o;
        *len = n;
        j->p = q + 1;
        return 1;
    }
    Buf b = {0};
    j->p++;
    while (j->p < j->end && *j->p != '"') {
        unsigned char c = (unsigned char)*j->p;
        if (c < 0x20) goto bad;
        if (c != '\\') {
            if (!put(&b, j->p++, 1)) goto bad;
            continue;
        }
        if (++j->p >= j->end) goto bad;
        char e = *j->p++;
        const char *simple = strchr("\"\\/bfnrt", e);
        if (simple && e) {
            static const char out[] = "\"\\/\b\f\n\r\t";
            if (!put(&b, &out[simple - "\"\\/bfnrt"], 1)) goto bad;
            continue;
        }
        if (e != 'u' || j->end - j->p < 4) goto bad;
        uint32_t u = 0;
        for (int i = 0; i < 4; i++) {
            int x = hexval((unsigned char)j->p[i]);
            if (x < 0) goto bad;
            u = u << 4 | (uint32_t)x;
        }
        j->p += 4;
        if (u >= 0xdc00 && u < 0xe000) goto bad;   // half a surrogate pair is not text
        if (u >= 0xd800 && u < 0xdc00) {
            if (j->end - j->p < 6 || j->p[0] != '\\' || j->p[1] != 'u') goto bad;
            uint32_t lo = 0;
            for (int i = 0; i < 4; i++) {
                int x = hexval((unsigned char)j->p[2 + i]);
                if (x < 0) goto bad;
                lo = lo << 4 | (uint32_t)x;
            }
            if (lo < 0xdc00 || lo >= 0xe000) goto bad;
            j->p += 6;
            u = 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00);
        }
        if (!put_utf8(&b, u)) goto bad;
    }
    if (j->p >= j->end || !put(&b, "", 1) || !(*s = aget(j->a, b.n))) goto bad;
    j->p++;
    memcpy(*s, b.p, b.n);
    *len = b.n - 1;
    free(b.p);
    return 1;
bad:
    free(b.p);
    return 0;
}

static JNode *jvalue(JParse *j);

// n's lists in a, grown by doubling; the lists they replace stay in a until it is given back.
static int jadd(Arena *a, JNode *n, JNode *v, char *key, size_t klen) {
    if ((n->len & (n->len - 1)) == 0) {   // grow at 0, 1, 2, 4, 8 ...
        size_t cap = n->len ? n->len * 2 : 1;
        JNode **it = aget(a, cap * sizeof *it);
        if (!it) return 0;
        if (n->len) memcpy(it, n->items, n->len * sizeof *it);
        n->items = it;
        if (n->type == J_OBJ) {
            char **k = aget(a, cap * sizeof *k);
            size_t *kl = aget(a, cap * sizeof *kl);
            if (!k || !kl) return 0;
            if (n->len) {
                memcpy(k, n->keys, n->len * sizeof *k);
                memcpy(kl, n->klen, n->len * sizeof *kl);
            }
            n->keys = k;
            n->klen = kl;
        }
    }
    n->items[n->len] = v;
    if (n->type == J_OBJ) {
        n->keys[n->len] = key;
        n->klen[n->len] = klen;
    }
    n->len++;
    return 1;
}

static JNode *jvalue(JParse *j) {
    jws(j);
    if (j->p >= j->end || ++j->depth > 500) return NULL;
    JNode *n = aget(j->a, sizeof *n);
    if (!n) return NULL;
    memset(n, 0, sizeof *n);
    char c = *j->p;
    if (c == '{' || c == '[') {
        n->type = c == '{' ? J_OBJ : J_ARR;
        j->p++;
        jws(j);
        if (j->p < j->end && *j->p == (c == '{' ? '}' : ']')) {
            j->p++;
            j->depth--;
            return n;
        }
        for (;;) {
            char *key = NULL;
            size_t klen = 0;
            if (n->type == J_OBJ) {
                jws(j);
                if (j->p >= j->end || *j->p != '"' || !jstring(j, &key, &klen)) goto bad;
                jws(j);
                if (j->p >= j->end || *j->p != ':') goto bad;
                j->p++;
            }
            JNode *v = jvalue(j);
            if (!v || !jadd(j->a, n, v, key, klen)) goto bad;   // what was taken stays in j->a until it is given back
            jws(j);
            if (j->p < j->end && *j->p == ',') {
                j->p++;
                continue;
            }
            if (j->p < j->end && *j->p == (c == '{' ? '}' : ']')) {
                j->p++;
                break;
            }
            goto bad;
        }
    } else if (c == '"') {
        n->type = J_STR;
        if (!jstring(j, &n->s, &n->len)) goto bad;
    } else if (j->end - j->p >= 4 && !memcmp(j->p, "true", 4)) {
        n->type = J_TRUE;
        j->p += 4;
    } else if (j->end - j->p >= 5 && !memcmp(j->p, "false", 5)) {
        n->type = J_FALSE;
        j->p += 5;
    } else if (j->end - j->p >= 4 && !memcmp(j->p, "null", 4)) {
        n->type = J_NULL;
        j->p += 4;
    } else {
        // -? (0 | [1-9][0-9]*) (. [0-9]+)? ([eE] [+-]? [0-9]+)?
        const char *s = j->p, *q = s;
        n->type = J_NUM;
        n->isint = 1;
        if (q < j->end && *q == '-') q++;
        if (q >= j->end || *q < '0' || *q > '9') goto bad;
        if (*q == '0') q++;
        else
            while (q < j->end && *q >= '0' && *q <= '9') q++;
        if (q < j->end && *q == '.') {
            n->isint = 0;
            if (++q >= j->end || *q < '0' || *q > '9') goto bad;
            while (q < j->end && *q >= '0' && *q <= '9') q++;
        }
        if (q < j->end && (*q == 'e' || *q == 'E')) {
            n->isint = 0;
            if (++q < j->end && (*q == '+' || *q == '-')) q++;
            if (q >= j->end || *q < '0' || *q > '9') goto bad;
            while (q < j->end && *q >= '0' && *q <= '9') q++;
        }
        char tmp[400];
        size_t len = (size_t)(q - s);
        if (len >= sizeof tmp) goto bad;
        memcpy(tmp, s, len);
        tmp[len] = 0;
        n->d = strtod(tmp, NULL);
        if (n->isint) {
            // an integer past 64 bits is still an integer, just out of every column's range
            int neg = tmp[0] == '-';
            uint64_t v = 0;
            int big = 0;
            for (const char *x = tmp + neg; *x; x++) {
                if (v > (UINT64_MAX - 9) / 10) big = 1;
                v = v * 10 + (uint64_t)(*x - '0');
            }
            if (big || v > (uint64_t)INT64_MAX) n->i = neg ? INT64_MIN : INT64_MAX, n->isint = 2;   // out of range
            else n->i = neg ? -(int64_t)v : (int64_t)v;
        }
        j->p = q;
    }
    j->depth--;
    return n;
bad:   // n and what it holds stay in j->a until it is given back
    return NULL;
}

// Valid UTF-8, without overlong forms or surrogates (as Python's decoder takes it).
static int utf8_ok(const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n;) {
        uint8_t c = p[i];
        size_t k = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0;
        if (!k || i + k > n) return 0;
        uint32_t u = k == 1 ? c : k == 2 ? c & 31u : k == 3 ? c & 15u : c & 7u;
        for (size_t x = 1; x < k; x++) {
            if ((p[i + x] & 0xc0) != 0x80) return 0;
            u = u << 6 | (p[i + x] & 63u);
        }
        if ((k == 2 && u < 0x80) || (k == 3 && u < 0x800) || (k == 4 && (u < 0x10000 || u > 0x10ffff)) ||
            (u >= 0xd800 && u < 0xe000))
            return 0;
        i += k;
    }
    return 1;
}

// The value of key in object o (the last one when a key repeats, as Python's json does), or NULL.
static const JNode *jget(const JNode *o, const char *key, size_t klen) {
    if (!o || o->type != J_OBJ) return NULL;
    for (size_t i = o->len; i-- > 0;)
        if (o->klen[i] == klen && !memcmp(o->keys[i], key, klen)) return o->items[i];
    return NULL;
}

static int resolve(const BdatInput *in, const char *s, size_t n, uint32_t *out, char *why, size_t cap);
static int fits(uint8_t ty, int64_t v);
static void set_ival(uint8_t *p, uint8_t ty, int64_t v);

#define LABEL_AT "@label:"
#define H_NAME 0xDBAF43F0u   // murmur3 of "name"
static int is_label(const JNode *v) {
    return v && v->type == J_STR && v->len >= sizeof LABEL_AT - 1 && !memcmp(v->s, LABEL_AT, sizeof LABEL_AT - 1);
}

// "@label:<name>" in v: the mod's location of that name, whose label its BdatId has; NULL with the reason in why.
static const BdatId *label_id(const JNode *v, const BdatId *ids, int nids, char *why, size_t cap) {
    const char *name = v->s + sizeof LABEL_AT - 1;
    size_t n = v->len - (sizeof LABEL_AT - 1);
    int shown = (int)(v->len > 120 ? 120 : v->len);
    for (int i = 0; i < nids; i++) {
        const BdatId *e = &ids[i];
        if (!e->label[0] || strlen(e->name) != n || memcmp(e->name, name, n)) continue;
        if (!e->label_taken) return e;
        snprintf(why, cap, "%.*s: its label's key is another mod's location's too; give it another name", shown, v->s);
        return NULL;
    }
    snprintf(why, cap, "it names %.*s, which is not a location (a row of FLD_Location) its mod.json declares or which "
             "got no number", shown, v->s);
    return NULL;
}

#define SETTING_AT "@setting:"
// "@setting:..." for its value at this start; not when a flag the mod.json declares has that text as its "answer":
// the cell is then that flag's number (resolve; docs/mod-settings.md, "Conditions that follow a setting").
static int is_setting(const BdatInput *in, const JNode *v) {
    if (!v || v->type != J_STR || v->len <= sizeof SETTING_AT - 1 || memcmp(v->s, SETTING_AT, sizeof SETTING_AT - 1))
        return 0;
    for (int i = 0; in && i < in->nids; i++) {
        const BdatId *e = &in->ids[i];
        if (e->kind == BDAT_ID_FLAG && e->answer && strlen(e->answer) == v->len && !memcmp(e->answer, v->s, v->len))
            return 0;
    }
    return 1;
}
// The setting "@setting:<name>" (v) names among in's, when it can stand in a cell of type ty: a number column (a
// string, a hash or a label's can't hold one), and every value the setting can hold fits it, so another choice on the
// mod's page never makes the cell refuse. NULL with the reason in why.
static const BdatSetting *setting_of(const BdatInput *in, const JNode *v, uint8_t ty, char *why, size_t cap) {
    const char *name = v->s + sizeof SETTING_AT - 1;
    size_t n = v->len - (sizeof SETTING_AT - 1);
    int shown = n > 120 ? 120 : (int)n;
    if (IS_STR(ty) || ty == 9) {
        snprintf(why, cap, "\"@setting:%.*s\" stands in a column of text or hashes; a setting gives a number", shown, name);
        return NULL;
    }
    for (int i = 0; in && i < in->nsettings; i++) {
        const BdatSetting *e = &in->settings[i];
        if (strlen(e->name) != n || memcmp(e->name, name, n)) continue;
        if (ty != 8 && (!fits(ty, e->lo) || !fits(ty, e->hi))) {
            snprintf(why, cap, "\"@setting:%.*s\" can hold %d to %d, which its column can't", shown, name, e->lo, e->hi);
            return NULL;
        }
        return e;
    }
    // either a field's value or a declared flag's number (resolve) was meant: the reason gives both fixes
    snprintf(why, cap, "it names @setting:%.*s, but no flag its mod.json declares has that answer (\"answer\": "
             "\"@setting:%.*s\"), and no next-start field of its page has that name", shown, name, shown, name);
    return NULL;
}

// A JSON value v as a cell of type ty at d, in a row put on the table of that name hash (0: a whole table of the mod's,
// which takes no "@label:"); strings go to st (their offset in st at d). 1 when it fits, 0 when it is
// not a value of the type, 2 with the reason in why ('@kind:name' that can't be resolved), -1 out of memory.
static int json_cell(const JNode *v, uint8_t ty, uint32_t table, const BdatInput *in, uint8_t *d, Buf *st, char *why,
                     size_t cap) {
    int good = 1;
    if (is_label(v) && (IS_STR(ty) || ty == 9)) {   // a location's label: its text, or the key made of it
        if (table != BDAT_LOCATIONS) {
            snprintf(why, cap, "\"" LABEL_AT "\" is for rows put on FLD_Location (\"patch\": true)");
            return 2;
        }
        const BdatId *e = label_id(v, in ? in->ids : NULL, in ? in->nids : 0, why, cap);
        if (!e) return 2;
        size_t n = strlen(e->label);
        if (ty == 9) {
            wr32(d, mm3((const uint8_t *)e->label, n));
        } else {
            if (st->n + n + 1 > 0xffffffffu) return 0;
            wr32(d, (uint32_t)st->n);
            if (!put(st, e->label, n + 1)) return -1;
        }
    } else if (is_setting(in, v)) {
        // a setting of the mod's page: its value at this start (docs/mod-settings.md); before the text branch, so a text
        // column refuses it too
        const BdatSetting *e = setting_of(in, v, ty, why, cap);
        if (!e) return 2;
        if (ty == 8) {
            float f = (float)e->value;
            memcpy(d, &f, 4);
        } else {
            set_ival(d, ty, e->value);
        }
    } else if (IS_STR(ty)) {
        good = v->type == J_STR && !memchr(v->s, 0, v->len);
        if (good) {
            if (st->n + v->len + 1 > 0xffffffffu) good = 0;
            else {
                wr32(d, (uint32_t)st->n);
                if (!put(st, v->s, v->len + 1)) return -1;
            }
        }
    } else if (ty == 8) {
        double x = v->type != J_NUM ? 0 : v->isint == 1 ? (double)v->i : v->d;
        good = v->type == J_NUM && x >= -3.4028234663852886e38 && x <= 3.4028234663852886e38;
        float f = (float)x;
        memcpy(d, &f, 4);
    } else if (ty == 9 && v->type == J_STR) {
        wr32(d, hashname(v->s, v->len));
    } else if (v->type == J_STR && v->len && v->s[0] == '@') {
        uint32_t x;
        if (!resolve(in, v->s, v->len, &x, why, cap)) return 2;
        good = fits(ty, x);
        memcpy(d, &x, TSIZE[ty]);
    } else if (v->type != J_NUM || v->isint != 1) {
        good = 0;
    } else {
        int64_t x = v->i;
        int64_t lo = ty == 4 ? -128 : ty == 5 ? -32768 : ty == 6 ? INT32_MIN : 0;
        int64_t hi = ty == 4 ? 127 : ty == 5 ? 32767 : ty == 6 ? INT32_MAX : TSIZE[ty] == 1 ? 255 :
                     TSIZE[ty] == 2 ? 65535 : 0xffffffffll;
        good = x >= lo && x <= hi;
        uint32_t u = (uint32_t)x;
        memcpy(d, &u, TSIZE[ty]);
    }
    return good;
}

// 1 with the number 8 hex digits spell in *h; 0 for any other text.
static int stem_hash(const char *stem, uint32_t *h) {
    int hex8 = strlen(stem) == 8;
    *h = 0;
    for (int i = 0; hex8 && i < 8; i++) {
        int v = hexval((unsigned char)stem[i]);
        hex8 = v >= 0;
        *h = *h << 4 | (uint32_t)(v & 15);
    }
    return hex8;
}

// The table of f a JSON table's file name stands for (the hash its 8 hex digits spell when f has a table of that
// hash, else its plain name's hash), or NULL.
static const Tab *table_of(const File *f, const char *stem) {
    uint32_t name = hashname(stem, strlen(stem)), h;
    int hex8 = stem_hash(stem, &h);
    for (uint32_t i = 0; hex8 && i < f->count; i++)
        if (f->t[i].name == h) return &f->t[i];
    for (uint32_t i = 0; i < f->count; i++)
        if (f->t[i].name == name) return &f->t[i];
    return NULL;
}

static const Tab *named_table(const File *f, uint32_t name) {
    for (uint32_t i = 0; i < f->count; i++)
        if (f->t[i].name == name) return &f->t[i];
    return NULL;
}

// A row a JSON table of only some rows adds by name ("$name"; docs/mod-ids.md, "Names in place of numbers"): the
// entry of the mod's numbers (BdatInput.ids) it is, its table, and the row id it has in the mod's copy. place_rows
// puts it at the number the entry was given.
typedef struct { int id; uint32_t table, row; } Named;
typedef struct { Named *v; int n, cap; } Nameds;
static int nameds_put(Nameds *a, Named x) {
    if (a->n == a->cap) {
        int cap = a->cap ? a->cap * 2 : 8;
        Named *v = realloc(a->v, (size_t)cap * sizeof *v);
        if (!v) return 0;
        a->v = v;
        a->cap = cap;
    }
    a->v[a->n++] = x;
    return 1;
}
static int named_entry(const BdatInput *in, uint32_t table, const char *s, size_t n);

// ---- the keys of rows a mod adds by name (docs/mod-ids.md, "Row keys")
//
// Nothing is known to point at a row by its key but for the tables below, so a row's key only has to be one no other
// row of its table has: a row with "$name", or with "$key" when nothing points at it, gets one made of the mod's id and
// that name. In the tables of labels (a placement record's, LABEL_TABLES) it is the hash of the row's own label cell.

// The keys made of names, per mod: two mods' can meet (settle_keys).
typedef struct { uint32_t table, key; } MadeKey;
typedef struct { MadeKey *v; int n, cap; } MadeKeys;
static int made_put(MadeKeys *a, MadeKey x) {
    if (a->n == a->cap) {
        int cap = a->cap ? a->cap * 2 : 16;
        MadeKey *v = realloc(a->v, (size_t)cap * sizeof *v);
        if (!v) return 0;
        a->v = v;
        a->cap = cap;
    }
    a->v[a->n++] = x;
    return 1;
}

// ---- rows of another mod ("$of"; docs/mod-ids.md, "Rows of another mod")
//
// A mod's rows have no number or key another mod could know, so a patch or a translation names them as their mod does:
// "$of": "<mod id>/<name>". Such a row adds nothing to its own mod's copy; patch_others puts its cells in the copy of
// the mod that adds the row, before the copies are compared.
typedef struct { uint32_t table, row; const char *name; size_t len; int english; } Given;   // a "$name"/"$key" row
typedef struct { uint32_t col, val; uint8_t type; const char *text; } OfCell;   // text: a string cell's
typedef struct {
    uint32_t table, hash;   // hash: of "<mod id>/<name>", as bdat_row_key's
    const char *mod, *name;
    const OfCell *cell;
    uint32_t ncells;
    int english;   // of an English table standing in for another language's (BdatJson.english)
} OfRow;
typedef struct { uint32_t row; char why[200]; int n; } Stays;   // "$remove" rows an English table can't take away
typedef struct { uint32_t table, row, key; } Removed;   // a "$remove" row: where it is in the mod's copy, and its key
typedef struct {
    Given *given;   // the rows it adds by name: where each is in its copy of the table
    OfRow *of;
    Removed *gone;  // the game's rows it takes away
    int ngiven, capgiven, nof, capof, ngone, capgone;
    int english;    // the table being read is an English one standing in
    int mixed;      // the mod's own table it is put on is Lack.mixed
    Stays stays;    // and what it doesn't take away of this language's table
    Arena a;        // the names and cells
} ByName;

static void by_name_free(ByName *n) {
    free(n->given);
    free(n->of);
    free(n->gone);
    afree(&n->a);
    *n = (ByName){0};
}

static int removed_put(ByName *n, Removed x) {
    if (n->ngone == n->capgone) {
        int cap = n->capgone ? n->capgone * 2 : 16;
        Removed *v = realloc(n->gone, (size_t)cap * sizeof *v);
        if (!v) return 0;
        n->gone = v;
        n->capgone = cap;
    }
    n->gone[n->ngone++] = x;
    return 1;
}

// Row p of an English table standing in, "$remove", can't be done in this language's table: only that row stays.
static void row_stays(ByName *n, uint32_t p, const char *why) {
    if (n->stays.n++) return;
    n->stays.row = p;
    snprintf(n->stays.why, sizeof n->stays.why, "%s", why);
}

static int given_put(ByName *n, uint32_t table, uint32_t row, const JNode *name) {
    if (n->ngiven == n->capgiven) {
        int cap = n->capgiven ? n->capgiven * 2 : 16;
        Given *v = realloc(n->given, (size_t)cap * sizeof *v);
        if (!v) return 0;
        n->given = v;
        n->capgiven = cap;
    }
    char *s = aget(&n->a, name->len + 1);
    if (!s) return 0;
    memcpy(s, name->s, name->len);
    s[name->len] = 0;
    n->given[n->ngiven++] = (Given){table, row, s, name->len, n->english};
    return 1;
}

#define H_UNION_ID 0x539B57F0u   // "unionID", npc_union's label column (the others' is H_NAME)
#define NPC_UNION 0x9850FB7Cu
// The tables of bdat/common.bdat whose rows stand for a label: the texts in their label column are the labels of the
// game's placement records (npc_union's: the start of an NPC's label). In 36 of them the key of every such row is its
// text's hash; in the others (most of the MOB_ and MC_ lists, the treasure boxes, some NPCs) some or all are not, so a
// row is told by its text.
// tests/row_keys_test.py checks the list on the game's file when it is given.
static const uint32_t LABEL_TABLES[] = {
    BDAT_LOCATIONS,
    NPC_UNION,
    0x2E8DE0E1u,   // FLD_AreaLockPopList
    0x12054C9Du,   // FLD_BladeGuidePopList
    0x775D5D76u,   // FLD_BuffDebuffPopList
    0x9429B9DEu,   // FLD_EffectPopList
    0x7A3579DCu,   // FLD_ElvPopList
    0x8BE24393u,   // FLD_EventPopList
    0xD023D3CBu,   // FLD_MapObjPopList
    0x474C64BEu,   // FLD_ProgressPopList
    0x726FD73Fu,   // FLD_SePopList
    0x44CE541Du,   // FLD_WarpPopList
    0x473B1E10u,   // FLD_WtrChangerPopList
    // FLD_NpcPopGimmick0003, 1001, 1101, 1201, 1301, 1401, 1501, 1601, 1701, 2001, 2201, 4000, 5000, 5001, 6000, 8000
    0x33024F8Fu, 0xA35DA79Eu, 0x95591775u, 0x536E53BEu, 0xBEDBCFB8u, 0xC6BA27CDu, 0x07EFAC3Fu, 0x75C9EB11u,
    0xE8AFE340u, 0x0A27748Cu, 0x34245202u, 0x0E3A1B4Au, 0x3DABA936u, 0x5973C541u, 0xA58D10C0u, 0xDCD12722u,
    // Litemlist0000 to Litemlist0005, 1101, 1501, 1601, 1701, 2001, 2201 and 6000: the collection points
    0x7EF36BC8u, 0xC202A9C7u, 0x28CA4893u, 0xC90A35D0u, 0xA3CA5C30u, 0xBC3F0FE7u, 0xD5E41674u, 0xA4A49C0Cu,
    0xEEAE858Cu, 0xB0289D8Eu, 0xAB3622B4u, 0xA8747BDCu, 0x39D606B1u,
    // one per zone, of labels that start with MOB_ or MC_ (names not known from here on)
    0x33357E0Eu, 0x4C4F961Cu, 0xC7B1313Fu, 0x8155860Du, 0xA10F294Eu, 0x88A287D8u, 0x023B43D2u, 0xED3EE535u,
    0xB3532C97u, 0x4E5FED27u, 0xCCA44231u, 0x770B3768u, 0x7A5483DCu, 0x0889B9D6u,
    0xCEBFF88Du,   // the treasure boxes
    0xCB293E09u, 0x7BB2D54Du, 0x5B8319BFu, 0x877E499Eu, 0x4E47909Du, 0xF6CAC3FAu,
};

// Tables whose key is the name of something outside the data tables: an NPC's look, a model a cutscene names.
static const uint32_t KEY_TABLES[] = {
    0x7FF89852u,   // MNU_GuestNpc
    0x6A0F45E0u,   // EVT_sevwpn
    0xF66BBC0Fu,   // EVT_cswpn
};

// What finds the rows of a table: FOUND_BY_KEY, the column that holds their label, or 0 (nothing known: any key does).
// own: the "table" a mod's new table gives (NULL for a table of the game's, which is looked up by name); a set's item
// list ("Litemlist@set:<name>") is found by its points' labels, as the game's are.
#define FOUND_BY_KEY 1u
static uint32_t found_by(uint32_t name, const JNode *own) {
    if (own) return own->type == J_STR && own->len > 9 && !memcmp(own->s, "Litemlist", 9) ? H_NAME : 0;
    for (size_t i = 0; i < sizeof LABEL_TABLES / sizeof LABEL_TABLES[0]; i++)
        if (LABEL_TABLES[i] == name) return name == NPC_UNION ? H_UNION_ID : H_NAME;
    for (size_t i = 0; i < sizeof KEY_TABLES / sizeof KEY_TABLES[0]; i++)
        if (KEY_TABLES[i] == name) return FOUND_BY_KEY;
    return 0;
}

// The value row gives column h, or NULL; the last one when it gives two (by name and by hash), as that one is written.
static const JNode *cell_of(const JNode *row, uint32_t h) {
    for (size_t i = row->len; i-- > 0;)
        if (row->keys[i][0] != '$' && hashname(row->keys[i], row->klen[i]) == h) return row->items[i];
    return NULL;
}

// The key of a new row with "$name" nv and "$key" kn (NULL: it has none) of a table whose first column is col0 of type
// type0 and whose rows are found by by (found_by). *from is the row's key cell, or set to its label's when it gives no
// key (it is then read as the key cell would be); without either the key is made of nv's or kn's name (*k). KEY_CELL,
// KEY_LABEL or KEY_NAME says which; KEY_NONE: it has nothing a key is made of; KEY_BAD: the reason is in why.
enum { KEY_NONE, KEY_CELL, KEY_LABEL, KEY_NAME, KEY_BAD };
static int row_key(const JNode *row, uint32_t col0, uint8_t type0, uint32_t by, const JNode *nv, const JNode *kn,
                   const BdatInput *in, const JNode **from, uint32_t *k, char *why, size_t cap) {
    *from = cell_of(row, col0);
    if (kn && (nv || type0 != 9 || *from)) {
        snprintf(why, cap, "%s", nv ? "$key beside $name; its $name is enough" :
                 type0 != 9 ? "$key in a table without keys (its first column is not a hash)" :
                 "$key beside the table's key (its first column); give one of them");
        return KEY_BAD;
    }
    if (*from) return KEY_CELL;
    if (type0 != 9) return KEY_NONE;
    if (kn && (kn->type != J_STR || !kn->len || kn->len > 95 || memchr(kn->s, 0, kn->len))) {
        snprintf(why, cap, "$key is not a name of 1 to 95 bytes");
        return KEY_BAD;
    }
    if (by == FOUND_BY_KEY && (nv || kn)) {
        snprintf(why, cap, "the game finds this table's rows by their key; write it (its first column)");
        return KEY_BAD;
    }
    if (by && by != FOUND_BY_KEY) {
        const JNode *l = cell_of(row, by);
        const char *col = by == H_NAME ? "name" : "unionID";
        if (kn) {
            snprintf(why, cap, "$key in a table whose rows are found by their label; leave it out, the key is made of "
                     "the row's %s", col);
            return KEY_BAD;
        }
        if (l && l->type == J_STR && l->len) {
            *from = l;
            return KEY_LABEL;
        }
        snprintf(why, cap, "no %s; an added row of this table is found by it", col);
        return KEY_BAD;
    }
    const JNode *n = kn ? kn : nv;
    if (!n) return KEY_NONE;
    if (!in || !in->id || !in->id[0]) {
        snprintf(why, cap, "a key is made of the mod's id, and it has no mod.json with one");
        return KEY_BAD;
    }
    *k = bdat_row_key(in->id, n->s, n->len);
    return KEY_NAME;
}

// The first row of b whose label, the text in column by, is l's, or NONE: not every one has its label's hash for a key.
static uint32_t labeled(const Tab *b, uint32_t by, const JNode *l) {
    uint32_t c = 0;
    while (c < b->cc && cname(b, c) != by) c++;
    for (uint32_t r = 0; c < b->cc && IS_STR(ctype(b, c)) && r < b->rc; r++) {
        size_t n;
        const char *s = cstr(b, r, c, &n);
        if (n == l->len && !memcmp(s, l->s, n)) return r;
    }
    return NONE;
}

// Columns that hold a row's own number (a site's number, a location's id): a "$name" row gets its number there, as a
// numbered row's local number is moved there (place_rows' moves) and a gap row gets its own (GAP_SET).
static const uint32_t OWN_NUMBER[][2] = {{BDAT_VEIN, 0xBF16FE7Du}, {0xD12FB959u, 0x9759C6FAu}};

// A row with "$of" (ov) of a table of only some rows on b, whose rows are found by by (found_by), into *bn. 1, 0 with
// the reason in why, -1 out of memory.
static int of_row(const JNode *row, const JNode *ov, const Tab *b, uint32_t by, const BdatInput *in, ByName *bn,
                  char *why, size_t cap) {
    const char *slash = ov->type == J_STR ? memchr(ov->s, '/', ov->len) : NULL;
    size_t idn = slash ? (size_t)(slash - ov->s) : 0, nn = slash ? ov->len - idn - 1 : 0;
    int plain = idn <= 64;   // an id is short ASCII text (the lines print it)
    for (size_t i = 0; i < idn && plain; i++) plain = ov->s[i] > 0x20 && ov->s[i] < 0x7F;
    if (!idn || !plain || !nn || nn > 95 || memchr(ov->s, 0, ov->len)) {
        snprintf(why, cap, "$of is not \"<mod id>/<name>\", the name of a row another mod adds");
        return 0;
    }
    if (jget(row, "$id", 3) || jget(row, "$name", 5) || jget(row, "$key", 4)) {
        snprintf(why, cap, "a row with $of is another mod's row (no $id, $name or $key)");
        return 0;
    }
    if (in && in->id && strlen(in->id) == idn && !memcmp(in->id, ov->s, idn)) {
        snprintf(why, cap, "$of names a row of this mod; give the row its cells where it is added");
        return 0;
    }
    OfCell *cells = aget(&bn->a, (row->len + 1) * sizeof *cells);
    char *text = aget(&bn->a, ov->len + 1);
    if (!cells || !text) return -1;
    memcpy(text, ov->s, ov->len);
    text[idn] = text[ov->len] = 0;
    Buf st = {0};
    uint32_t n = 0;
    int ok = -1;
    for (size_t i = 0; i < row->len; i++) {
        if ((row->klen[i] == 3 && !memcmp(row->keys[i], "$of", 3)) ||
            (row->klen[i] == 7 && !memcmp(row->keys[i], "$remove", 7)))   // false (patch_rows)
            continue;
        uint32_t h = hashname(row->keys[i], row->klen[i]), c = 0;
        int nl = (int)(row->klen[i] > 80 ? 80 : row->klen[i]), number = 0;
        while (c < b->cc && cname(b, c) != h) c++;
        for (size_t q = 0; q < sizeof OWN_NUMBER / sizeof OWN_NUMBER[0]; q++)
            number |= OWN_NUMBER[q][0] == b->name && OWN_NUMBER[q][1] == h;
        const char *no = c == b->cc ? "the table has no column of that name" :
                         !c && ctype(b, 0) == 9 ? "the row's key is its mod's to give" :
                         by > FOUND_BY_KEY && h == by ? "the row's label is its mod's to give" :
                         number ? "it holds the row's own number" : NULL;
        char r[200];
        uint8_t d[8] = {0};
        st.n = 0;
        int good = no ? 2 : json_cell(row->items[i], ctype(b, c), b->name, in, d, &st, r, sizeof r);
        if (good < 0) goto done;
        if (good != 1) {
            snprintf(why, cap, "column %.*s: %s", nl, row->keys[i], no ? no : good == 2 ? r : "not a value of its type");
            ok = 0;
            goto done;
        }
        OfCell *e = &cells[n++];
        *e = (OfCell){h, rd32(d), ctype(b, c), NULL};
        if (IS_STR(e->type)) {
            char *s = aget(&bn->a, st.n);
            if (!s) goto done;
            memcpy(s, st.p, st.n);
            e->text = s;
        }
    }
    if (!n) {
        snprintf(why, cap, "a row with $of changes no column");
        ok = 0;
        goto done;
    }
    if (bn->nof == bn->capof) {
        int more = bn->capof ? bn->capof * 2 : 16;
        OfRow *v = realloc(bn->of, (size_t)more * sizeof *v);
        if (!v) goto done;
        bn->of = v;
        bn->capof = more;
    }
    bn->of[bn->nof++] = (OfRow){b->name, mm3((const uint8_t *)ov->s, ov->len), text, text + idn + 1, cells, n,
                                bn->english};
    ok = 1;
done:
    free(st.p);
    return ok;
}

// The name a key written by hand as "<the mod's id>/<name>" spells, in *of: 1 when it is one.
static int spelled_name(const BdatInput *in, const JNode *kv, JNode *of) {
    size_t idn = in && in->id ? strlen(in->id) : 0;
    if (!idn || kv->type != J_STR || kv->len <= idn + 1 || kv->len - idn > 96 || memcmp(kv->s, in->id, idn) ||
        kv->s[idn] != '/' || memchr(kv->s, 0, kv->len))
        return 0;
    *of = (JNode){.type = J_STR, .s = kv->s + idn + 1, .len = kv->len - idn - 1};
    return 1;
}

// b's row r into the row d of a table being made: every cell, its strings put in st. 0: out of memory.
static int copy_row(const Tab *b, uint32_t r, uint8_t *d, Buf *st) {
    for (uint32_t c = 0; c < b->cc; c++) {
        if (IS_STR(ctype(b, c))) {
            size_t len;
            const char *str = cstr(b, r, c, &len);
            wr32(d + b->off[c], (uint32_t)st->n);
            if (!put(st, str, len + 1)) return 0;
        } else {
            memcpy(d + b->off[c], cell(b, r, c), TSIZE[ctype(b, c)]);
        }
    }
    return 1;
}

// The text v with every "{like}" in it replaced by own, the copied row's text in the same cell. NULL: out of memory.
static char *like_text(const JNode *v, const char *own, size_t n, size_t *len) {
    static const char MARK[] = "{like}";
    Buf o = {0};
    for (size_t i = 0; i < v->len;) {
        int at = v->len - i >= 6 && !memcmp(v->s + i, MARK, 6);
        if (!put(&o, at ? own : v->s + i, at ? n : 1)) {
            free(o.p);
            return NULL;
        }
        i += at ? 6 : 1;
    }
    if (!put(&o, "", 1)) {
        free(o.p);
        return NULL;
    }
    *len = o.n - 1;
    return (char *)o.p;
}

// The game's table t has an empty row of its own between filled ones, so the game copes with one there. One at the
// start alone ("none") or at the end alone (where a list stops) doesn't tell that.
static int has_empty_row(const Tab *t) {
    int full = 0, empty = 0;
    for (uint32_t r = 0; t->cc > 1 && r < t->rc; r++) {
        if (empty_row(t, r)) empty |= full;
        else if (empty) return 1;
        else full = 1;
    }
    return 0;
}

// Whether row (of a table of only some rows) with "$remove": true only names the row it takes away: by "$id", its key
// or its label (the columns of hashes col0 and by). 0 with the reason in why.
static int names_only(const JNode *row, uint32_t col0, uint32_t by, char *why, size_t cap) {
    static const char *const other[] = {"$of", "$name", "$key", "$like"};
    if (jget(row, "$of", 3)) {
        snprintf(why, cap, "a row another mod adds can't be removed ($remove beside $of)");
        return 0;
    }
    for (int i = 1; i < 4; i++)
        if (jget(row, other[i], strlen(other[i]))) {
            snprintf(why, cap, "$remove beside %s, which is for a new row", other[i]);
            return 0;
        }
    int named = jget(row, "$id", 3) != NULL;
    for (size_t i = 0; i < row->len; i++) {
        if (row->keys[i][0] == '$') continue;
        uint32_t h = hashname(row->keys[i], row->klen[i]);
        if (h != col0 && !(by > FOUND_BY_KEY && h == by)) {
            snprintf(why, cap, "a row with $remove has no cells (column %.*s)",
                     (int)(row->klen[i] > 80 ? 80 : row->klen[i]), row->keys[i]);
            return 0;
        }
        named = 1;
    }
    if (!named) snprintf(why, cap, "$remove, but no $id or key says which row");
    return named;
}

// Row r of b, by its number in a table of only some rows, could be another one: b is put together of the mod's own order and
// the game's rows it lacks, and r isn't where the game has it too.
static int two_rows(const ByName *bn, const Tab *b, const Tab *g, int unique, uint32_t r) {
    return bn->mixed && g && !(unique && r < g->rc && key(b, r) == key(g, r));
}

// A JSON table of only some rows ({"patch": true, "rows": [...]}; docs/bdat-merge.md, "Tables of only some rows") put
// on table b: a row with "$id" edits that row; a row with "$name" is added at the end as the row its mod.json names
// so (its row id in *nm); a row without either edits the row whose key (the first column, a hash) it names, or else
// is added at the end. Cells a row doesn't name keep b's value (an added row's: 0, or the empty string). The whole
// table as BDAT bytes in out, or 0 with the reason in why.
// A row with "$key" is a new row too, one nothing points at. The keys made of names go to *mk, the rows added by name
// and the rows of other mods ("$of", no row here) to *bn.
// A row with "$remove": true takes the row it names away: the row keeps its number and key and gets empty cells, in a
// table of the game's that has such rows itself (docs/bdat-merge.md, "Removed rows"). Where it is goes to *bn.
// An added row with "$like" starts as a copy of the row of b it names by its row id instead of with empty cells.
// g: the game's table of b's name (NULL: it has none).
static int patch_rows(const JNode *root, const Tab *b, const Tab *g, const BdatInput *in, Nameds *nm,
                      MadeKeys *mk, ByName *bn, Buf *out, char *why, size_t cap) {
    const JNode *rows = jget(root, "rows", 4), *schema = jget(root, "schema", 6);
    uint32_t cc = b->cc, rl = b->rl;
    Buf st = {0}, rb = {0}, raw = {0};
    Pair *keys = NULL;
    Set akeys = {0};   // the added rows' keys
    Set back = {0};    // the keys of the game's that removed rows get back
    Set names = {0};   // the hashes of their names, and where this table's start in bn
    int first = bn->ngiven;
    uint32_t *slot = NULL, *added = NULL, nt = 0, nadd = 0;
    uint8_t *made = NULL;   // per added row: its key is made of its name
    uint8_t *gone = NULL;   // per row of b: this file takes it away ("$remove"); NULL: none
    int can_go = -1;        // whether g's rows can be (has_empty_row); -1: not looked at
    JNode *by_hand = NULL;   // per added row: the name its key written by hand spells (spelled_name), or zeros
    Src *from = NULL;
    Tab t = {0};
    int ok = 0, unique = 0;
    if (!rows || rows->type != J_ARR || !rows->len) {
        snprintf(why, cap, "no rows");
        return 0;
    }
    if (rows->len > 0xffffffu) {
        snprintf(why, cap, "too many rows");
        return 0;
    }
    if (schema) {   // without one, a merge that doesn't know "patch" leaves the file out instead of misreading it
        snprintf(why, cap, "a table of only some rows has no schema");
        return 0;
    }
    uint32_t n = (uint32_t)rows->len;
    if (!(slot = malloc((b->rc ? b->rc : 1) * sizeof *slot)) || !(added = malloc(n * sizeof *added)) ||
        !(made = calloc(n, 1)) || !(by_hand = calloc(n, sizeof *by_hand)))
        goto oom;
    for (uint32_t r = 0; r < b->rc; r++) slot[r] = NONE;
    uint32_t by = found_by(b->name, NULL);
    int keyed = ctype(b, 0) == 9;
    if (keyed && !(keys = sorted_keys(b, &unique))) goto oom;
    keyed = keyed && unique;
    uint8_t head[9] = {0};
    wr32(head + 1, b->name);
    if (!put(&st, head, 9)) goto oom;
    for (uint32_t c = 0; c < cc; c++) {
        uint8_t h[4];
        wr32(h, cname(b, c));
        if (!put(&st, h, 4)) goto oom;
    }
    if (!put(&rb, NULL, (size_t)rl * n)) goto oom;
    memset(rb.p, 0, (size_t)rl * n);   // an added row's cells: 0, strings at offset 0 (the empty string)
    for (uint32_t p = 0; p < n; p++) {
        const JNode *row = rows->items[p], *id = row && row->type == J_OBJ ? jget(row, "$id", 3) : NULL;
        if (!row || row->type != J_OBJ) {
            snprintf(why, cap, "row %u is not an object", p);
            goto done;
        }
        const JNode *ov = jget(row, "$of", 3), *away = jget(row, "$remove", 7);
        int remove = away && away->type == J_TRUE;
        if (away && !remove && away->type != J_FALSE) {
            snprintf(why, cap, "row %u: its $remove is not true or false", p);
            goto done;
        }
        if (remove) {
            char r[200];
            if (!names_only(row, cname(b, 0), by, r, sizeof r)) {
                snprintf(why, cap, "row %u: %s", p, r);
                goto done;
            }
        }
        if (ov) {
            char r[300];
            int good = of_row(row, ov, b, by, in, bn, r, sizeof r);
            if (good < 0) goto oom;
            if (!good) {
                snprintf(why, cap, "row %u: %s", p, r);
                goto done;
            }
            continue;
        }
        uint32_t target = NONE;   // b's row this one edits
        const JNode *nv = jget(row, "$name", 5);
        int named = -1;   // the entry of the mod's numbers a "$name" row is
        if (nv) {
            int nl = (int)(nv->type == J_STR && nv->len < 96 ? nv->len : 0);
            if (!nl || id) {
                snprintf(why, cap, "row %u: %s", p,
                         id ? "a row with $name is a new row (no $id)" :
                         nv->type == J_STR && nv->len ? "$name is longer than 95 bytes" : "$name is not a name");
                goto done;
            }
            if ((named = named_entry(in, b->name, nv->s, nv->len)) < 0) {
                snprintf(why, cap, "row %u: $name %.*s is no %s of this table its mod.json names without an id (or it "
                         "got no number)", p, nl, nv->s, b->name == BDAT_FIELD_NAMES ? "region" : b->name == BDAT_VEIN ?
                         "site" : "row");
                goto done;
            }
            for (int q = 0; q < nm->n; q++)
                if (nm->v[q].id == named) {
                    snprintf(why, cap, "row %u: a second row with $name %.*s", p, nl, nv->s);
                    goto done;
                }
        }
        if (id) {
            if (id->type != J_NUM || id->isint != 1 || id->i < b->base || id->i >= (int64_t)b->base + b->rc) {
                if (remove && bn->english && id->type == J_NUM && id->isint == 1) {
                    row_stays(bn, p, "the table has no such row");
                    continue;
                }
                snprintf(why, cap, "row %u: $id is not one of the table's rows (an added row has no $id)", p);
                goto done;
            }
            target = (uint32_t)(id->i - b->base);
            if (two_rows(bn, b, g, unique, target)) {
                snprintf(why, cap, "row %u: $id %lld could be two rows: the mod's own whole table has another order and lacks rows "
                         "of the game's; name the row by its key", p, (long long)id->i);
                goto done;
            }
        }
        uint32_t k = 0;
        const JNode *kv = NULL, *kn = jget(row, "$key", 4);
        int has = KEY_NONE;
        if (id) {
            kv = cell_of(row, cname(b, 0));
            if (kn) {
                snprintf(why, cap, "row %u: a row with $key is a new row (no $id)", p);
                goto done;
            }
        } else {
            char r[200];
            has = row_key(row, cname(b, 0), ctype(b, 0), by, nv, kn, in, &kv, &k, r, sizeof r);
            if (has == KEY_BAD) {
                snprintf(why, cap, "row %u: %s", p, r);
                goto done;
            }
        }
        if (b->name == BDAT_LOCATIONS) {   // a location's key and text are one label
            const JNode *text = cell_of(row, H_NAME);
            if ((is_label(kv) || is_label(text)) && (!kv || !text || text->type != J_STR || kv->type != J_STR ||
                                                    kv->len != text->len || memcmp(kv->s, text->s, kv->len))) {
                snprintf(why, cap, "row %u: a location's ID and name are the same \"" LABEL_AT "<name>\"", p);
                goto done;
            }
        }
        if (kv && ctype(b, 0) == 9) {
            uint8_t kd[4];
            int good = json_cell(kv, 9, b->name, in, kd, &st, why, cap);
            if (good != 1) {
                char r[200];
                snprintf(r, sizeof r, "%s", good == 2 ? why : "its key is not a hash");
                snprintf(why, cap, "row %u: %s", p, r);
                goto done;
            }
            k = rd32(kd);
            // a new location whose label has the key of a row the table has (the game's, or one of the mod's with a
            // label written by hand) would change that row instead of adding one
            int named = is_label(kv);
            for (uint32_t r = 0; named && r < b->rc; r++)
                if (key(b, r) == k) {
                    snprintf(why, cap, "row %u: %.*s: its label's key is that of a location the table has (row %u); give "
                             "it another name", p, (int)(kv->len > 100 ? 100 : kv->len), kv->s, b->base + r);
                    goto done;
                }
            if (target != NONE && k != key(b, target)) {
                snprintf(why, cap, "row %u: a row with $id keeps its key", p);
                goto done;
            }
            // a label by its text first: a few of the game's rows have the hash of another row's label for their key
            if (has == KEY_LABEL && (target = labeled(b, by, kv)) == NONE && find_key(keys, b->rc, k) != NONE) {
                snprintf(why, cap, "row %u: another row has the key made of its label \"%.*s\"; give it another label", p,
                         (int)(kv->len > 100 ? 100 : kv->len), kv->s);
                goto done;
            }
            if (target == NONE && keyed) target = find_key(keys, b->rc, k);
        }
        if (target != NONE && gone && gone[target] && !remove) {
            snprintf(why, cap, "row %u: another row of this file removes the row it changes", p);
            goto done;
        }
        if (remove) {
            int adds = target == NONE && ctype(b, 0) == 9 && set_has(&akeys, k);
            if (target == NONE && !adds && bn->english) {
                row_stays(bn, p, "the table has no such row");
                continue;
            }
            if (target == NONE) {
                snprintf(why, cap, "row %u: %s", p, adds ?
                         "$remove for a row this file adds" : "$remove for a row the table doesn't have");
                goto done;
            }
            uint32_t own = ctype(b, 0) == 9 ? key(b, target) : 0;
            // the game's row, or one of the mod's own: by its key; a row at the number of one of the game's whose key is
            // nowhere in the table is that one with another key
            int games = g && target < g->rc && (!own || find_key(keys, b->rc, key(g, target)) == NONE);
            for (uint32_t r = 0; own && g && !games && r < g->rc; r++) games = key(g, r) == own;
            const JNode *lv = id && by > FOUND_BY_KEY ? cell_of(row, by) : NULL;
            if (lv) {
                uint32_t c = 0;
                size_t n = 0;
                while (c < cc && cname(b, c) != by) c++;
                const char *s = c < cc && IS_STR(ctype(b, c)) ? cstr(b, target, c, &n) : NULL;
                if (!s || lv->type != J_STR || lv->len != n || memcmp(lv->s, s, n)) {
                    snprintf(why, cap, "row %u: $remove with the $id of one row and the label of another", p);
                    goto done;
                }
            }
            if (can_go < 0) can_go = g && has_empty_row(g);
            if (games && !can_go && bn->english) {
                row_stays(bn, p, "the game finds this table's rows by number and has no empty row there");
                continue;
            }
            if (!games || !can_go) {
                snprintf(why, cap, "row %u: %s", p, !games ? "$remove is for the game's rows; this one is the mod's own" :
                         "rows of this table can't be removed: the game finds them by number and has no empty row "
                         "there, so nothing shows that it copes with one");
                goto done;
            }
            if (!gone && !(gone = calloc(b->rc ? b->rc : 1, 1))) goto oom;
            if (gone[target]) continue;   // said twice
            if (slot[target] != NONE) {
                snprintf(why, cap, "row %u: another row of this file changes the row it removes", p);
                goto done;
            }
            gone[target] = 1;
            slot[target] = nt++;   // an empty row, but for the first column
            uint8_t *d = rb.p + (size_t)slot[target] * rl;
            if (!IS_STR(ctype(b, 0))) memcpy(d, cell(b, target, 0), TSIZE[ctype(b, 0)]);
            // the game's row under a key the mod gave it: with the game's again, by which it is known where another mod
            // changes the table too (an empty row of an unknown key is no row of the game's)
            int known = !own || target >= g->rc;
            for (uint32_t r = 0; !known && r < g->rc; r++) known = key(g, r) == own;
            if (!known) {
                wr32(d, own = key(g, target));
                if (!set_add(&back, own)) goto oom;
            }
            if (!removed_put(bn, (Removed){b->name, target, own})) goto oom;
            continue;
        }
        if (has == KEY_NAME) {   // a key of its own: no row of the table's, and no row this file adds, has it
            const JNode *of = kn ? kn : nv;
            if (set_has(&akeys, k) || find_key(keys, b->rc, k) != NONE) {
                snprintf(why, cap, "row %u: another row has the key made of \"%.*s\"; give it another name", p,
                         (int)of->len, of->s);
                goto done;
            }
            if (!made_put(mk, (MadeKey){b->name, k})) goto oom;
        }
        if (named >= 0 && target != NONE) {
            if (has == KEY_LABEL)
                snprintf(why, cap, "row %u: a row with $name is a new row, and its label \"%.*s\" is one the table has; "
                         "give it another label", p, (int)(kv->len > 100 ? 100 : kv->len), kv->s);
            else snprintf(why, cap, "row %u: a row with $name is a new row, and its key is one of the table's", p);
            goto done;
        }
        if (target == NONE && has == KEY_NONE && ctype(b, 0) == 9) {   // a key of 0 would repeat with every such row
            snprintf(why, cap, "row %u: an added row gives the table's key (its first column), or \"$key\", a name it "
                     "is made of", p);
            goto done;
        }
        const JNode *lv = jget(row, "$like", 5);
        if (lv && (lv->type != J_NUM || lv->isint != 1 || lv->i < b->base || lv->i >= (int64_t)b->base + b->rc)) {
            snprintf(why, cap, "row %u: $like is not one of the table's rows", p);
            goto done;
        }
        if (lv && two_rows(bn, b, g, unique, (uint32_t)(lv->i - b->base))) {
            snprintf(why, cap, "row %u: $like %lld could be two rows: the mod's own whole table has another order and lacks rows "
                     "of the game's; name the row by its key, with all its cells", p, (long long)lv->i);
            goto done;
        }
        if (lv && target != NONE) {
            snprintf(why, cap, "row %u: a row with $like is a new row, and this one changes a row the table has", p);
            goto done;
        }
        uint32_t at;   // its row in t
        if (target != NONE) {
            if (slot[target] == NONE) {   // a row edited for the first time: b's values first
                slot[target] = nt++;
                if (!copy_row(b, target, rb.p + (size_t)slot[target] * rl, &st)) goto oom;
            }
            at = slot[target];
        } else {
            uint32_t a = nadd;   // an added row with the key of a row added before it edits that row
            if (kv && (keyed || has == KEY_LABEL) && set_has(&akeys, k))
                for (a = 0; rd32(rb.p + (size_t)added[a] * rl + b->off[0]) != k;) a++;
            if (a < nadd && has == KEY_LABEL) {   // the same label, or another one with its hash
                uint32_t c = 0;
                uint8_t own[4] = {0};
                while (c < cc && cname(b, c) != by) c++;
                int text = c < cc && IS_STR(ctype(b, c));
                int good = text ? json_cell(kv, ctype(b, c), b->name, in, own, &st, why, cap) : 0;
                if (good < 0) goto oom;
                if (good == 1 && strcmp((char *)st.p + rd32(own),
                                        (char *)st.p + rd32(rb.p + (size_t)added[a] * rl + b->off[c]))) {
                    snprintf(why, cap, "row %u: another row has the key made of its label \"%.*s\"; give it another "
                             "label", p, (int)(kv->len > 100 ? 100 : kv->len), kv->s);
                    goto done;
                }
            }
            if (a < nadd && (named >= 0 || made[a])) {
                snprintf(why, cap, "row %u: %s", p,
                         named >= 0 ? "a row with $name is a new row, and its key is another added row's" :
                         "its key is the one made of another added row's name");
                goto done;
            }
            if (has == KEY_CELL) spelled_name(in, kv, &by_hand[a]);
            if (a < nadd) {
                if (lv) {
                    snprintf(why, cap, "row %u: a row with $like is a new row, and this one changes an added row", p);
                    goto done;
                }
                at = added[a];
            } else {
                made[nadd] = has == KEY_NAME;
                added[nadd++] = at = nt++;
                if (lv && !copy_row(b, (uint32_t)(lv->i - b->base), rb.p + (size_t)at * rl, &st)) goto oom;
                if (ctype(b, 0) == 9 && !set_add(&akeys, k)) goto oom;
            }
            if (has == KEY_LABEL || has == KEY_NAME) wr32(rb.p + (size_t)at * rl + b->off[0], k);
            if (named >= 0 && !nameds_put(nm, (Named){named, b->name, b->base + b->rc + nadd - 1})) goto oom;
            if (nv || kn) {   // a name is one row's, also where a key written by hand keeps the keys apart
                const JNode *of = nv ? nv : kn;
                uint32_t h = mm3((const uint8_t *)of->s, of->len);
                int twice = 0;
                for (int q = first; set_has(&names, h) && q < bn->ngiven && !twice; q++)
                    twice = bn->given[q].len == of->len && !memcmp(bn->given[q].name, of->s, of->len);
                if (twice) {
                    snprintf(why, cap, "row %u: another row has the name \"%.*s\"; give it another name", p, (int)of->len,
                             of->s);
                    goto done;
                }
                if (!set_add(&names, h) || !given_put(bn, b->name, b->rc + nadd - 1, of)) goto oom;
            }
        }
        for (size_t i = 0; i < row->len; i++) {
            if ((row->klen[i] == 3 && !memcmp(row->keys[i], "$id", 3)) ||
                (row->klen[i] == 4 && !memcmp(row->keys[i], "$key", 4)) ||
                (row->klen[i] == 7 && !memcmp(row->keys[i], "$remove", 7)) ||
                (row->klen[i] == 5 && (!memcmp(row->keys[i], "$name", 5) || !memcmp(row->keys[i], "$like", 5))))
                continue;
            uint32_t h = hashname(row->keys[i], row->klen[i]), c = 0;
            int nl = (int)(row->klen[i] > 80 ? 80 : row->klen[i]);
            while (c < cc && cname(b, c) != h) c++;
            if (c == cc) {
                snprintf(why, cap, "row %u: the table has no column %.*s", p, nl, row->keys[i]);
                goto done;
            }
            JNode v = *row->items[i];
            char *own = NULL;
            if (lv && IS_STR(ctype(b, c)) && v.type == J_STR) {   // "{like}": the copied row's own text
                size_t n;
                const char *text = cstr(b, (uint32_t)(lv->i - b->base), c, &n);
                if (!(own = like_text(&v, text, n, &v.len))) goto oom;
                v.s = own;
            }
            int good = json_cell(&v, ctype(b, c), b->name, in, rb.p + (size_t)at * rl + b->off[c], &st, why, cap);
            free(own);
            if (good < 0) goto oom;
            if (good != 1) {
                char r[200];
                snprintf(r, sizeof r, "%s", good == 2 ? why : "not a value of its type");
                snprintf(why, cap, "row %u column %.*s: %s", p, nl, row->keys[i], r);
                goto done;
            }
        }
        for (size_t q = 0; named >= 0 && q < sizeof OWN_NUMBER / sizeof OWN_NUMBER[0]; q++) {
            uint32_t c = 0;
            while (OWN_NUMBER[q][0] == b->name && c < cc && cname(b, c) != OWN_NUMBER[q][1]) c++;
            if (OWN_NUMBER[q][0] != b->name || c == cc) continue;
            if (!fits(ctype(b, c), in->ids[named].number)) {
                snprintf(why, cap, "row %u: its number %u does not fit the column of its own number", p,
                         in->ids[named].number);
                goto done;
            }
            set_ival(rb.p + (size_t)at * rl + b->off[c], ctype(b, c), in->ids[named].number);
        }
    }
    // a key by hand that is the one a name makes, "<the mod's id>/<name>", names its row too, unless a row has the
    // name: such keys may repeat, so this never leaves a file out
    for (uint32_t a = 0; a < nadd; a++) {
        const JNode *of = &by_hand[a];
        uint32_t h = of->len ? mm3((const uint8_t *)of->s, of->len) : 0;
        if (of->len && !set_has(&names, h) && (!set_add(&names, h) || !given_put(bn, b->name, b->rc + a, of))) goto oom;
    }
    for (uint32_t a = 0; a < nadd && ctype(b, 0) == 9; a++)
        if ((back.n || back.zero) && set_has(&back, rd32(rb.p + (size_t)added[a] * rl + b->off[0]))) {
            snprintf(why, cap, "an added row has the key of a row this file removes (%08X)",
                     rd32(rb.p + (size_t)added[a] * rl + b->off[0]));
            goto done;
        }
    if ((uint64_t)b->rc + nadd > 0xffffffu) {
        snprintf(why, cap, "too many rows");
        goto done;
    }
    // t: b's columns holding the edited and added rows (json_table's layout); the whole table is then written from b
    // and t
    uint32_t co = 48, ro = co + 3 * cc;
    uint64_t so = (uint64_t)ro + (uint64_t)rl * nt;
    if (so + st.n > 0xffffffffu) {
        snprintf(why, cap, "the table would be too big");
        goto done;
    }
    uint8_t h[48];
    memcpy(h, "BDAT", 4);
    uint32_t f[11] = {0x3004, cc, nt, 0, 0, co, ro, ro, rl, (uint32_t)so, (uint32_t)st.n};
    for (int i = 0; i < 11; i++) wr32(h + 4 + 4 * i, f[i]);
    if (!put(&raw, h, 48)) goto oom;
    for (uint32_t c = 0; c < cc; c++) {
        uint8_t col[3] = {ctype(b, c)};
        wr16(col + 1, (uint16_t)(9 + 4 * c));
        if (!put(&raw, col, 3)) goto oom;
    }
    if (!put(&raw, rb.p, (size_t)rl * nt) || !put(&raw, st.p, st.n)) goto oom;
    if (!read_table(raw.p, (uint32_t)raw.n, &t)) {
        snprintf(why, cap, "no table can be made of it");
        goto done;
    }
    uint32_t total = b->rc + nadd;
    if (!(from = malloc(((size_t)total * cc + 1) * sizeof *from))) goto oom;
    for (uint32_t r = 0; r < total; r++) {
        Src s = r < b->rc ? (slot[r] == NONE ? (Src){r, 0} : (Src){slot[r], 1}) : (Src){added[r - b->rc], 1};
        for (uint32_t c = 0; c < cc; c++) from[(size_t)r * cc + c] = s;
    }
    const Tab *src[2] = {b, &t};
    if (!write_table(out, b, src, from, total, b->extra)) goto oom;
    ok = 1;
    goto done;
oom:
    snprintf(why, cap, "out of memory");
done:
    free(st.p);
    free(rb.p);
    free(raw.p);
    free(keys);
    free(akeys.v);
    free(back.v);
    free(names.v);
    free(slot);
    free(added);
    free(made);
    free(gone);
    free(by_hand);
    free(from);
    free(t.off);
    return ok;
}

int bdat_json_is_patch(const uint8_t *data, size_t size) {
    Arena arena = {0};
    int yes = 0;
    if (utf8_ok(data, size)) {
        JParse jp = {(const char *)data, (const char *)data + size, 0, 0, &arena};
        const JNode *root = jvalue(&jp), *patch = root ? jget(root, "patch", 5) : NULL;
        yes = patch && patch->type == J_TRUE;
    }
    afree(&arena);
    return yes;
}

// Rows a mod's own new tables name themselves (docs/mod-ids.md, "Rows of the mod's own tables"): no other mod has the
// table, so its rows are numbered here, from OWN_FIRST in the order of the file, and "$name" on a row is enough for
// "@row:<name>" in any JSON table of the same data file; no entry of mod.json, no number handed out.
#define OWN_FIRST 1u   // the game's hexagon, marker and probe list tables start there
typedef struct { const char *stem, *name; size_t len; uint32_t row; } Own;
typedef struct { Own *v; int n, cap; Arena names; } Owns;

// The first row of that name, or NULL.
static const Own *own_of(const Owns *a, const char *s, size_t n) {
    for (int i = 0; a && i < a->n; i++)
        if (a->v[i].len == n && !memcmp(a->v[i].name, s, n)) return &a->v[i];
    return NULL;
}

static int has_text(const uint8_t *p, size_t n, const char *s) {
    size_t k = strlen(s);
    for (size_t i = 0; i + k <= n; i++)
        if (p[i] == (uint8_t)s[0] && !memcmp(p + i, s, k)) return 1;
    return 0;
}

// Every "$name" row of the JSON tables js that name a table of their own, into *a; a name in's mod.json gives a row is
// left out (json_table says so). A file that can't be read is json_table's to report. 0 when out of memory.
static int own_names(const BdatJson *js, int n, const BdatInput *in, Owns *a) {
    for (int x = 0; x < n; x++) {
        if (!has_text(js[x].data, js[x].size, "\"$name\"") || !utf8_ok(js[x].data, js[x].size)) continue;
        Arena arena = {0};
        JParse jp = {(const char *)js[x].data, (const char *)js[x].data + js[x].size, 0, 0, &arena};
        const JNode *root = jvalue(&jp), *patch = jget(root, "patch", 5), *rows = jget(root, "rows", 4);
        int ok = 1, whole = (!patch || patch->type == J_FALSE) && jget(root, "table", 5) && rows && rows->type == J_ARR;
        for (size_t r = 0; ok && whole && r < rows->len; r++) {
            const JNode *nv = jget(rows->items[r], "$name", 5);
            if (!nv || nv->type != J_STR || !nv->len || nv->len > 95 || own_of(a, nv->s, nv->len)) continue;
            int declared = 0;
            for (int i = 0; i < in->nids && !declared; i++)
                declared = in->ids[i].kind == BDAT_ID_ROW && strlen(in->ids[i].name) == nv->len &&
                           !memcmp(in->ids[i].name, nv->s, nv->len);
            if (declared) continue;
            if (a->n == a->cap) {
                int cap = a->cap ? a->cap * 2 : 32;
                Own *v = realloc(a->v, (size_t)cap * sizeof *v);
                if (!v) {
                    ok = 0;
                    break;
                }
                a->v = v;
                a->cap = cap;
            }
            char *s = aget(&a->names, nv->len + 1);
            if (!s) {
                ok = 0;
                break;
            }
            memcpy(s, nv->s, nv->len + 1);
            a->v[a->n++] = (Own){js[x].stem, s, nv->len, (uint32_t)r};
        }
        afree(&arena);
        if (!ok) return 0;
    }
    return 1;
}

// A JSON table as BDAT table bytes in out (the writer's layout), or 0 with the reason in why. in: the mod, whose
// numbers a '@kind:name' string in an integer cell stands for (resolve). A "table" string names the table instead of
// the file name (*named; '@kind:name' in it is resolved too).
// own: the rows its new tables name themselves (own_names), which in's numbers hold after the declared ones.
static int json_table(const uint8_t *data, size_t size, const char *stem, const BdatInput *in, const Owns *own,
                      const File *file, const File *game, Nameds *nm, MadeKeys *mk, ByName *bn, Buf *out, int *named,
                      int *whole, char *why, size_t cap) {
    JNode *root = NULL;
    Arena arena = {0};   // the parsed JSON, given back at the end
    Buf raw = {0};
    Src *from = NULL;
    Tab t = {0};
    int ok = 0;
    uint32_t cc = 0, rc = 0;
    if (!utf8_ok(data, size)) goto notjson;
    JParse jp = {(const char *)data, (const char *)data + size, 0, 0, &arena};
    root = jvalue(&jp);
    jws(&jp);
    if (!root || jp.p != jp.end) goto notjson;
    *named = 0;
    *whole = 1;
    const JNode *patch = jget(root, "patch", 5);
    if (patch && patch->type != J_FALSE) {   // a table of only some rows, put on the file's own table
        *whole = 0;
        const Tab *b = table_of(file, stem);
        if (patch->type != J_TRUE) snprintf(why, cap, "its \"patch\" is not true or false");
        else if (jget(root, "table", 5)) snprintf(why, cap, "a table of only some rows names no table of its own");
        else if (!b) snprintf(why, cap, "the game's file has no such table");
        else ok = patch_rows(root, b, named_table(game, b->name), in, nm, mk, bn, out, why, cap);
        goto done;
    }
    const JNode *schema = jget(root, "schema", 6), *rows = jget(root, "rows", 4);
    if (!schema || schema->type != J_ARR || !rows || rows->type != J_ARR) {
        snprintf(why, cap, "no schema or rows");
        goto done;
    }
    cc = (uint32_t)schema->len;
    rc = (uint32_t)rows->len;
    if (!cc || !rc || cc > 4096 || rows->len > 0xffffffu) {
        snprintf(why, cap, "no columns or no rows");
        goto done;
    }
    // a table of the writer's layout with each string written where it is met: read_table then write_table give
    // the canonical bytes
    uint8_t types[4096];
    uint32_t names[4096], rl = 0;
    for (uint32_t c = 0; c < cc; c++) {
        const JNode *col = schema->items[c], *nm = jget(col, "name", 4), *ty = jget(col, "type", 4);
        if (!nm || nm->type != J_STR || !ty || ty->type != J_NUM || ty->isint != 1 || ty->i < 1 || ty->i > 13) {
            snprintf(why, cap, "column %u: no name or no known type", c);
            goto done;
        }
        types[c] = (uint8_t)ty->i;
        names[c] = hashname(nm->s, nm->len);
        rl += TSIZE[types[c]];
    }
    Buf st = {0}, rb = {0};
    uint8_t *made = NULL;   // per row: its key is made of its name (NULL: no row's is)
    uint8_t head[9] = {0};
    wr32(head + 1, hashname(stem, strlen(stem)));
    if (!put(&st, head, 9)) goto oom_st;
    for (uint32_t c = 0; c < cc; c++) {
        uint8_t h[4];
        wr32(h, names[c]);
        if (!put(&st, h, 4)) goto oom_st;
    }
    if (!put(&rb, NULL, (size_t)rl * rc)) goto oom_st;
    int64_t first = 0;
    int plain = 0;   // no row has a $id: a new table's rows, numbered from OWN_FIRST
    const JNode *tn = jget(root, "table", 5);
    for (uint32_t r = 0; r < rc; r++) {
        const JNode *row = rows->items[r], *id = jget(row, "$id", 3), *nv = jget(row, "$name", 5);
        if (!r) plain = row && row->type == J_OBJ && !id && tn;
        if (jget(row, "$of", 3)) {
            snprintf(why, cap, "row %u: $of is for a table of only some rows (\"patch\": true)", r);
            goto fail_st;
        }
        const JNode *away = jget(row, "$remove", 7);
        if (away && away->type != J_FALSE) {
            snprintf(why, cap, "row %u: $remove is for a table of only some rows (\"patch\": true)", r);
            goto fail_st;
        }
        if (nv) {
            int nl = nv->type == J_STR && nv->len < 96 ? (int)nv->len : 0;
            const Own *o = nl ? own_of(own, nv->s, nv->len) : NULL;
            if (!plain || id)
                snprintf(why, cap, "row %u: $name is for rows of a new table without $id, or of a table of only some rows "
                         "(\"patch\": true)", r);
            else if (!nl)
                snprintf(why, cap, "row %u: $name is not a name of 1 to 95 bytes", r);
            else if (!o)
                snprintf(why, cap, "row %u: $name %.*s is a row of another table in its mod.json", r, nl, nv->s);
            else if (o->stem != stem || o->row != r)
                snprintf(why, cap, "row %u: a second row with $name %.*s", r, nl, nv->s);
            else
                nv = NULL;   // this row's
            if (nv) goto fail_st;
        }
        if (!row || row->type != J_OBJ || plain == !!id || (id && (id->type != J_NUM || id->isint != 1))) {
            snprintf(why, cap, plain && id ? "row %u: a $id, where the rows before it have none" : "row %u: no $id", r);
            goto fail_st;
        }
        int64_t num = plain ? (int64_t)OWN_FIRST + r : id->i;
        if (!r) first = num;
        if (num != first + r || num < 0 || num > 0xffffffffll) {
            snprintf(why, cap, "its rows are not numbered one after another (a table of only some rows says "
                               "\"patch\": true)");
            goto fail_st;
        }
        uint8_t *d = rb.p + (size_t)r * rl;
        const JNode *kn = jget(row, "$key", 4), *kv = NULL;
        if (kn && !plain) {
            snprintf(why, cap, "row %u: $key is for rows of a new table without $id, or of a table of only some rows "
                     "(\"patch\": true)", r);
            goto fail_st;
        }
        uint32_t k = 0;
        int has = KEY_NONE;
        if (plain) {
            char w[200];
            has = row_key(row, names[0], types[0], found_by(0, tn), jget(row, "$name", 5), kn, in, &kv, &k, w,
                          sizeof w);
            if (has == KEY_BAD) {
                snprintf(why, cap, "row %u: %s", r, w);
                goto fail_st;
            }
        }
        for (uint32_t c = 0; c < cc; c++) {
            const JNode *nm = jget(schema->items[c], "name", 4), *v = jget(row, nm->s, nm->len);
            uint8_t ty = types[c];
            if (!c && has == KEY_LABEL) v = kv;
            if (!c && has == KEY_NAME) {
                if (!made && !(made = calloc(rc, 1))) goto oom_st;
                made[r] = 1;
                wr32(d, k);
                d += TSIZE[ty];
                continue;
            }
            if (!v) {
                snprintf(why, cap, "row %lld: no value for column %u", (long long)num, c);
                goto fail_st;
            }
            int good = json_cell(v, ty, 0, in, d, &st, why, cap);
            if (good < 0) goto oom_st;
            if (good == 2) {
                char r[200];
                snprintf(r, sizeof r, "%s", why);
                snprintf(why, cap, "row %lld column %u: %s", (long long)num, c, r);
                goto fail_st;
            }
            if (!good) {
                snprintf(why, cap, "row %lld column %u: not a value of its type", (long long)num, c);
                goto fail_st;
            }
            d += TSIZE[ty];
        }
    }
    if (made) {   // a key made of a name is no other row's
        Pair *at = malloc((size_t)rc * sizeof *at);
        if (!at) goto oom_st;
        for (uint32_t r = 0; r < rc; r++) at[r] = (Pair){rd32(rb.p + (size_t)r * rl), r};
        qsort(at, rc, sizeof *at, by_pair);
        uint32_t twice = NONE;
        for (uint32_t x = 0; x + 1 < rc && twice == NONE; x++)
            if (at[x].key == at[x + 1].key && (made[at[x].row] || made[at[x + 1].row]))
                twice = made[at[x + 1].row] ? at[x + 1].row : at[x].row;
        free(at);
        if (twice != NONE) {
            const JNode *of = jget(rows->items[twice], "$key", 4);
            if (!of) of = jget(rows->items[twice], "$name", 5);
            snprintf(why, cap, "row %u: another row has the key made of \"%.*s\"; give it another name", twice,
                     (int)of->len, of->s);
            goto fail_st;
        }
    }
    *named = tn != NULL;
    if (tn) {
        if (tn->type != J_STR || !tn->len || memchr(tn->s, 0, tn->len)) {
            snprintf(why, cap, "its \"table\" is not a name");
            goto fail_st;
        }
        const char *at = memchr(tn->s, '@', tn->len);
        uint32_t hash;
        if (at) {
            uint32_t x;
            char name[400];
            size_t pre = (size_t)(at - tn->s);
            if (!resolve(in, at, tn->len - pre, &x, why, cap)) goto fail_st;
            if (pre > 300) {
                snprintf(why, cap, "its \"table\" is not a name");
                goto fail_st;
            }
            int w = snprintf(name, sizeof name, "%.*s%u", (int)pre, tn->s, x);
            hash = hashname(name, (size_t)w);
        } else {
            hash = hashname(tn->s, tn->len);
        }
        wr32(st.p + 1, hash);
        for (uint32_t j = 0; plain && j < file->count; j++)
            if (file->t[j].name == hash) {
                snprintf(why, cap, "rows without $id, in a table the game's file has (a table of only some rows says "
                                   "\"patch\": true)");
                goto fail_st;
            }
    }
    uint32_t co = 48, ro = co + 3 * cc;
    uint64_t so = (uint64_t)ro + (uint64_t)rl * rc;
    uint8_t h[48];
    memcpy(h, "BDAT", 4);
    uint32_t f[11] = {0x3004, cc, rc, (uint32_t)first, 0, co, ro, ro, rl, (uint32_t)so, (uint32_t)st.n};
    if (so + st.n > 0xffffffffu) goto oom_st;
    for (int i = 0; i < 11; i++) wr32(h + 4 + 4 * i, f[i]);
    if (!put(&raw, h, 48)) goto oom_st;
    for (uint32_t c = 0; c < cc; c++) {
        uint8_t col[3] = {types[c]};
        wr16(col + 1, (uint16_t)(9 + 4 * c));
        if (!put(&raw, col, 3)) goto oom_st;
    }
    if (!put(&raw, rb.p, rb.n) || !put(&raw, st.p, st.n)) goto oom_st;
    free(made);
    free(st.p);
    free(rb.p);
    if (!read_table(raw.p, (uint32_t)raw.n, &t)) {
        snprintf(why, cap, "no table can be made of it");
        goto done;
    }
    const Tab *src[1] = {&t};
    if (!(from = malloc(((size_t)rc * cc + 1) * sizeof *from))) goto oom;
    for (uint32_t r = 0; r < rc; r++)
        for (uint32_t c = 0; c < cc; c++) from[(size_t)r * cc + c] = (Src){r, 0};
    if (!write_table(out, &t, src, from, rc, 0)) goto oom;
    ok = 1;
    goto done;
fail_st:
    free(made);
    free(st.p);
    free(rb.p);
    goto done;
oom_st:
    free(made);
    free(st.p);
    free(rb.p);
oom:
    snprintf(why, cap, "out of memory");
    goto done;
notjson:
    snprintf(why, cap, "not valid JSON");
done:
    afree(&arena);
    free(raw.p);
    free(from);
    free(t.off);
    return ok;
}

static int by_stem(const void *a, const void *b) {
    return strcmp(((const BdatJson *)a)->stem, ((const BdatJson *)b)->stem);
}

// A table a mod adds (docs/bdat-merge.md, "New tables"): its bytes, its own (own.p) or in the mod's file, read as t.
typedef struct { Buf own; Tab t; int mod; } Added;   // mod: the index of the mod that adds it
typedef struct { Added *v; int n, cap; } Adds;

static void adds_free(Adds *a) {
    for (int i = 0; i < a->n; i++) {
        free(a->v[i].own.p);
        free(a->v[i].t.off);
    }
    free(a->v);
    *a = (Adds){0};
}

static int adds_find(const Adds *a, uint32_t name) {
    for (int i = 0; i < a->n; i++)
        if (a->v[i].t.name == name) return i;
    return -1;
}

// Takes x (its Buf, if any, is a's now); 0 when out of memory.
static int adds_put(Adds *a, Added x) {
    if (a->n == a->cap) {
        int cap = a->cap ? a->cap * 2 : 8;
        Added *v = realloc(a->v, (size_t)cap * sizeof *v);
        if (!v) return 0;
        a->v = v;
        a->cap = cap;
    }
    a->v[a->n++] = x;
    return 1;
}

static int by_added_name(const void *a, const void *b) {
    uint32_t x = (*(Added *const *)a)->t.name, y = (*(Added *const *)b)->t.name;
    return (x > y) - (x < y);
}

// What the mod's whole table t (made of its JSON) lacks of the game's put back; 0 when out of memory (t is given back).
static int complete_json(const File *game, Buf *t, Lacks *lacks) {
    uint32_t name = rd32(t->p + rd32(t->p + 40) + 1), j = 0;
    while (j < game->count && game->t[j].name != name) j++;
    if (j == game->count) return 1;
    int w = 0;   // what was said of the table in its whole file no longer counts
    for (int i = 0; i < lacks->ns; i++)
        if (lacks->s[i].table != name) lacks->s[w++] = lacks->s[i];
    lacks->ns = w;
    Tab m;
    Buf out = {0};
    int made = read_table(t->p, (uint32_t)t->n, &m) ? complete_table(&game->t[j], &m, &out, &lacks->v[j], lacks) : -1;
    free(m.off);
    if (made) {
        free(t->p);
        *t = out;
    }
    return made >= 0;
}

// f (the mod's full copy, what it lacks put back, or the game's) with the mod's JSON tables in place of those tables.
// No new file is written: *tabs_out (one Buf per table, empty but for the ones made here or by complete_file) holds
// those tables' bytes for as long as f is used, and file_with makes the file when one is needed whole. A JSON table
// with a "table" name of its own that the file doesn't have goes to *added (a new table).
static int apply_json(const File *game, const BdatInput *in, int k, Events *ev, File *file, Buf **tabs_out, Adds *added,
                      Nameds *nameds, MadeKeys *keys, ByName *bn, Lacks *lacks, char *why, size_t cap) {
    File f = *file;
    char r[300];
    BdatJson *js = malloc((size_t)in->njson * sizeof *js);
    Buf *tabs = calloc(f.count, sizeof *tabs);
    Owns own = {0};
    BdatId *ids = NULL;
    BdatInput with = *in;   // its numbers, then the rows its own new tables name themselves
    int ok = 0;
    if (!js || !tabs) goto done;
    memcpy(js, in->json, (size_t)in->njson * sizeof *js);
    qsort(js, (size_t)in->njson, sizeof *js, by_stem);
    if (!own_names(js, in->njson, in, &own)) goto done;
    if (own.n) {
        if (!(ids = malloc((size_t)(in->nids + own.n) * sizeof *ids))) goto done;
        if (in->nids) memcpy(ids, in->ids, (size_t)in->nids * sizeof *ids);
        for (int i = 0; i < own.n; i++)
            ids[in->nids + i] = (BdatId){.kind = BDAT_ID_ROW, .name = own.v[i].name, .number = OWN_FIRST + own.v[i].row};
        with.ids = ids;
        with.nids = in->nids + own.n;
    }
    for (int x = 0; x < in->njson; x++) {
        Buf t = {0};
        int named = 0, whole = 0;
        Nameds nm = {0};   // its "$name" rows, kept when the table is used
        // the keys it makes of names and the rows bn gets, after those there are: kept when the table is used
        int nkeys = keys->n, ngiven = bn->ngiven, nof = bn->nof, ngone = bn->ngone;
        bn->english = js[x].english;
        bn->stays.n = 0;
        bn->mixed = 0;
        const Tab *of = table_of(&f, js[x].stem);
        for (uint32_t j = 0; of && j < game->count; j++)
            if (game->t[j].name == of->name) bn->mixed = lacks->v[j].mixed;
        if (!json_table(js[x].data, js[x].size, js[x].stem, &with, &own, &f, game, &nm, keys, bn, &t, &named,
                        &whole, r, sizeof r)) {
            event(ev, LEFT_OUT, k, "its table %s.json is not used (%s)", js[x].stem, r);
            keys->n = nkeys;
            bn->ngiven = ngiven;
            bn->nof = nof;
            bn->ngone = ngone;
            free(t.p);
            free(nm.v);
            continue;
        }
        if (bn->stays.n)
            event(ev, LEFT_OUT, k, "its English table %s.json leaves %d row%s it removes in this language (first: row %u: %s)",
                  js[x].stem, bn->stays.n, bn->stays.n > 1 ? "s" : "", bn->stays.row, bn->stays.why);
        uint32_t name = rd32(t.p + rd32(t.p + 40) + 1), j = 0;
        const Tab *stem_tab = table_of(&f, js[x].stem);
        if (named && stem_tab && stem_tab->name != name) {
            // a merge that doesn't know "table" would put it in place of that table
            event(ev, LEFT_OUT, k, "its table %s.json is not used (its file name is another table's)", js[x].stem);
            free(t.p);
            free(nm.v);
            continue;
        }
        while (named && j < f.count && f.t[j].name != name) j++;
        if (named && j == f.count) {
            Added a = {t, {0}, k};
            if (adds_find(added, name) >= 0) {
                event(ev, LEFT_OUT, k, "its table %s.json is not used (another of its tables has that name)",
                      js[x].stem);
                free(t.p);
            } else if (!read_table(a.own.p, (uint32_t)a.own.n, &a.t)) {
                event(ev, LEFT_OUT, k, "its table %s.json is not used (no table can be made of it)", js[x].stem);
                free(a.t.off);
                free(t.p);
            } else if (!adds_put(added, a)) {
                free(a.t.off);
                free(t.p);
                free(nm.v);
                goto done;
            }
            free(nm.v);
            continue;
        }
        j = 0;
        if (!named && stem_tab && stem_tab->name != name) {   // its file name's 8 hex digits are that table's hash
            name = stem_tab->name;
            wr32(t.p + rd32(t.p + 40) + 1, name);   // the name is in the string table only
        }
        while (j < f.count && f.t[j].name != name) j++;
        if (j == f.count) {
            event(ev, LEFT_OUT, k, "its table %s.json is not used (the game's file has no such table)", js[x].stem);
            free(t.p);
            free(nm.v);
            continue;
        }
        if (tabs[j].p) {   // in order of file name: the first one is used
            event(ev, LEFT_OUT, k, "its table %s.json is not used (another of its tables is for that table)",
                  js[x].stem);
            keys->n = nkeys;
            bn->ngiven = ngiven;
            bn->nof = nof;
            bn->ngone = ngone;
            free(t.p);
            free(nm.v);
            continue;
        }
        if (whole && !complete_json(game, &t, lacks)) {
            free(t.p);
            free(nm.v);
            goto done;
        }
        tabs[j] = t;
        for (int q = 0; q < nm.n; q++)
            if (!nameds_put(nameds, nm.v[q])) {
                free(nm.v);
                goto done;
            }
        free(nm.v);
    }
    uint64_t total = 16 + 4 * (uint64_t)f.count;   // the file it would be must still fit a BDAT file's 32-bit sizes
    for (uint32_t j = 0; j < f.count; j++) total += tabs[j].p ? tabs[j].n : f.t[j].len;
    if (total > 0xffffffffu || (!*tabs_out && !(*tabs_out = calloc(f.count, sizeof **tabs_out)))) goto done;
    for (uint32_t j = 0; j < f.count; j++) {
        Tab t;
        if (!tabs[j].p) continue;
        if (!read_table(tabs[j].p, (uint32_t)tabs[j].n, &t)) {
            free(t.off);
            snprintf(why, cap, "table %u is damaged", j);
            goto done;
        }
        free(f.t[j].off);
        f.t[j] = t;
        free((*tabs_out)[j].p);
        (*tabs_out)[j] = tabs[j];
        tabs[j] = (Buf){0};
    }
    ok = 1;
done:
    if (!ok && !why[0]) snprintf(why, cap, "out of memory");
    for (uint32_t j = 0; tabs && j < f.count; j++) free(tabs[j].p);
    free(tabs);
    free(js);
    free(ids);
    free(own.v);
    afree(&own.names);
    return ok;
}

// The lines for what a mod's whole tables lack: what the merge kept, what it can't keep, and the rows of its own that
// got another number for it.
#define LACK_LINES 12   // tables said one by one
static void lack_lines(const File *game, const BdatInput *in, int k, Events *ev, const Lacks *l) {
    uint32_t whole = 0, first = 0, more = 0, nold = 0, old = 0, newest = 0;
    int said = 0;
    const char *lost = NULL;
    for (uint32_t j = 0; j < l->n; j++) {
        const Lack *x = &l->v[j];
        const Tab *g = &game->t[j];
        if (x->whole) {
            if (!whole++) first = g->name;
            lost = x->lost;
            continue;
        }
        if (x->old) {
            if (!nold++) old = g->name;
            newest = x->old > newest ? x->old : newest;
            continue;
        }
        if (!x->rows && !x->cols) continue;
        if (said++ >= LACK_LINES && !x->lost) {
            more++;
            continue;
        }
        char what[160] = "", rn[64];
        size_t w = 0;
        if (x->rows) {
            uint32_t r = 0;
            while (!x->kept[r]) r++;
            rowname(g, r, rn, sizeof rn);
            w = (size_t)snprintf(what, sizeof what, "%u of the game's %u rows (%s%s)", x->rows, g->rc, rn,
                                 x->rows > 1 ? ", ..." : "");
        }
        if (x->cols)
            snprintf(what + w, sizeof what - w, "%s%u of the game's columns", w ? " and " : "", x->cols);
        if (x->lost)
            event(ev, LEFT_OUT, k, "table %08X: its whole table is used without %s: %s, so they can't be put back", g->name,
                  what, x->lost);
        else
            event(ev, KEPT, k, "table %08X: its whole table lacks %s: they stay in the game", g->name, what);
    }
    if (nold)
        event(ev, KEPT, k, "%u of its tables (%08X%s) %s as version %u.%u.%u of the game had %s: the game's own %s used", nold, old,
              nold > 1 ? ", ..." : "", nold > 1 ? "are" : "is", newest / 100, newest / 10 % 10, newest % 10,
              nold > 1 ? "them or an earlier one" : "it", nold > 1 ? "are" : "is");
    if (more) event(ev, KEPT, k, "%u more of its tables lack rows or columns of the game's: they stay in the game", more);
    if (whole && lost)
        event(ev, LEFT_OUT, k, "its whole file is used without %u of the game's tables (%08X%s): %s, so they can't be put "
              "back", whole, first, whole > 1 ? ", ..." : "", lost);
    else if (whole)
        event(ev, KEPT, k, "its whole file lacks %u of the game's tables (%08X%s): they stay in the game", whole, first,
              whole > 1 ? ", ..." : "");
    for (int i = 0; i < l->ns;) {
        uint32_t table = l->s[i].table, base = 0, end = 0, n = 0, at = 0;
        for (uint32_t j = 0; j < game->count; j++)
            if (game->t[j].name == table) {
                base = game->t[j].base;
                end = base + game->t[j].rc;
            }
        for (; i < l->ns && l->s[i].table == table; i++) {
            int named = 0;   // a row its mod.json names is moved to the number it was given, with what points at it
            for (int q = 0; q < in->nids && !named; q++) {
                const BdatId *e = &in->ids[q];
                uint32_t of = e->kind == BDAT_ID_REGION ? BDAT_FIELD_NAMES : e->kind == BDAT_ID_SITE ? BDAT_VEIN :
                              e->kind == BDAT_ID_ROW ? e->table : 0;
                named = of == table && e->has_local && e->local == base + l->s[i].was && e->number >= end;
            }
            if (!named && !n++) at = (uint32_t)i;
        }
        if (n && !found_by_zone(table))
            event(ev, CAVEAT, k, "table %08X: %u of the rows it adds come%s after the game's rows it lacks (first: row %u is "
                  "its row %u); what points at them by number may point elsewhere", table, n, n > 1 ? "" : "s",
                  base + l->s[at].now, base + l->s[at].was);
    }
}

// Mod k's copy as the merge takes it: its whole file with what that lacks of the game's put back, or the game's file
// when it has none, and its JSON tables put in (apply_json). 0 with the reason in why, and nothing to free but added,
// nameds, keys, bn and lacks.
static int make_copy(const File *game, const BdatInput *base, const BdatInput *in, int k, Events *ev, File *f, Buf **tabs,
                     Adds *added, Nameds *nameds, MadeKeys *keys, ByName *bn, Lacks *lacks, char *why, size_t cap) {
    char r[300];
    why[0] = 0;
    if (!in->data && !in->njson) {
        snprintf(why, cap, "none given");
        return 0;
    }
    if (!read_file(in->data ? in->data : base->data, in->data ? in->size : base->size, f, r, sizeof r)) {
        snprintf(why, cap, "%s", r);
        return 0;
    }
    lacks->in = in;
    int ok = (lacks->v = calloc(game->count, sizeof *lacks->v)) != NULL;
    lacks->n = ok ? game->count : 0;
    ok = ok && (!in->data || complete_file(game, f, tabs, lacks));
    ok = ok && (!in->njson || apply_json(game, in, k, ev, f, tabs, added, nameds, keys, bn, lacks, why, cap));
    if (!ok) {
        if (!why[0]) snprintf(why, cap, "out of memory");
        for (uint32_t j = 0; *tabs && j < f->count; j++) free((*tabs)[j].p);
        free(*tabs);
        *tabs = NULL;
        file_free(f);
        return 0;
    }
    for (int i = 0; i < bn->ngone; i++) {   // a row it lacks and also removes by name is not one it lacks
        const Removed *x = &bn->gone[i];
        uint32_t j = 0, at = x->row;
        while (j < game->count && game->t[j].name != x->table) j++;
        if (j == game->count || !lacks->v[j].kept) continue;
        for (uint32_t q = 0; x->key && q < game->t[j].rc; q++)
            if (key(&game->t[j], q) == x->key) at = q;
        if (at >= game->t[j].rc || !lacks->v[j].kept[at]) continue;
        lacks->v[j].kept[at] = 0;
        lacks->v[j].rows--;
    }
    lack_lines(game, in, k, ev, lacks);
    return 1;
}

int bdat_merge_lacks(const BdatInput *game, const BdatInput *mod, BdatLacks *out, int (*going)(void *ctx), void *ctx) {
    *out = (BdatLacks){0};
    File g, f = {0};
    char why[300];
    if (!game->data || !read_file(game->data, game->size, &g, why, sizeof why)) return 0;
    Buf *tabs = NULL;
    Adds added = {0};
    Nameds nameds = {0};
    MadeKeys keys = {0};
    ByName bn = {0};
    Lacks l = {.going = going, .ctx = ctx};
    BdatSummary s = {0};
    Events ev = {NULL, NULL, &s, mod};
    int ok = make_copy(&g, game, mod, 0, &ev, &f, &tabs, &added, &nameds, &keys, &bn, &l, why, sizeof why);
    for (uint32_t j = 0; ok && j < l.n; j++) {
        const Lack *x = &l.v[j];
        if (!x->seen) continue;
        out->rows += (int)x->rows;
        out->tables += x->rows > 0;
        out->old += x->old > 0;
        out->whole_tables += x->whole;
        out->columns += (int)x->cols;
        if (x->lost) out->lost += (int)(x->rows + x->cols + x->whole);
        out->in_game += (int)g.t[j].rc;
    }
    for (uint32_t j = 0; ok && tabs && j < f.count; j++) free(tabs[j].p);
    free(tabs);
    if (ok) file_free(&f);
    file_free(&g);
    adds_free(&added);
    free(nameds.v);
    free(keys.v);
    by_name_free(&bn);
    lacks_free(&l);
    return ok;
}

// The hash values a mod's changes put in cells other than keys: what its added and edited rows refer to.
static int refs_of(const File *bf, const File *mf, const Change *ch, Set *out) {
    for (uint32_t j = 0; j < bf->count; j++) {
        const Change *c = &ch[j];
        if (c->kind != CHANGES) continue;
        const Tab *b = &bf->t[j], *m = &mf->t[j];
        for (uint32_t i = 0; i < m->rc; i++) {
            uint32_t r = c->pos[i];
            if (r != NONE && !c->edited[r]) continue;
            for (uint32_t col = 1; col < m->cc; col++)
                if (ctype(m, col) == 9 && (r == NONE || !same_cell(b, r, m, i, col)) && !set_add(out, rd32(cell(m, i, col))))
                    return 0;
        }
    }
    return 1;
}

static uint8_t *copy_of(const BdatInput *in, size_t *out_n) {
    uint8_t *p = malloc(in->size ? in->size : 1);
    if (p) {
        memcpy(p, in->data, in->size);
        *out_n = in->size;
    }
    return p;
}

// ---- numbers handed out (docs/mod-ids.md)
//
// A content mod adds things the game finds by number (a region id, a flag id, a survey reward's claimed index, a row
// id). runtime/mod_ids.c hands every number a mod.json names out once, so two mods never share one; here each mod's
// copy gets its numbers before anything is compared: '@kind:name' in its JSON tables, its own (local) numbers in the
// cells known to hold one of that kind (the census below), and the rows whose number is their row id put at that id.

#define FIELD_NAMES BDAT_FIELD_NAMES
#define WEATHER_REFER 0xFC830E48u   // FLD_WeatherRefer
#define ZONE_CONVERT 0x7A47835Eu    // MNU_ZoneNameConvert
#define MAP_ZONE_INFO 0x12E0693Fu   // MNU_MapZoneInfo
#define MAP_MARKS 0x097D1D32u       // the map's marks, found by location id (name not known)
// The census of where a number of each kind lives, for moving one a mod gave its own thing. Columns named zone or
// ZoneID hold a region id in any table; these pairs hold one under other names (the columns' names are not known:
// hashes as the game's files have them).
static const uint32_t REGION_USES[][2] = {
    {WEATHER_REFER, 0x8C44DF98u},
    {ZONE_CONVERT, 0x8C44DF98u},
    {MAP_ZONE_INFO, 0x554A58C8u},
    {LOC_MENU, 0x554A58C8u},   // the map's location rows (one per landmark, camp and FrontierNav site; name not known)
    {0xF18610CAu, 0x8C44DF98u},   // ITM_CollectList zoneID: a collectible's Collectopedia page
    {0x8EDE4A54u, 0x8C44DF98u},   // collepediareward zoneID: the page its reward belongs to
};
static const char *const REGION_TABLES[] = {"SEG_TerminalZone", "MNU_SegMapInfoZone", "SEG_ProbeListZone",
                                             "FLD_RegionSet"};   // FLD_RegionSet<id>: runtime/regions.c, sets_setup
#define REWARD_TABLE 0xFA12D19Bu   // SEG_ExploreReward
#define REWARD_COL 0x91C93FADu     // flag_index
#define VEIN BDAT_VEIN   // base 0
#define LOCATIONS BDAT_LOCATIONS   // the location table: a location's id is its row id
#define PROBES 0x8B4096AEu      // SEG_ProbeList: a probe hexagon's segment id is its row id
// Table families (in place of one table's name below): the hexagon tables (SEG_Terminal<zone>), the Segments tab's
// markers (MNU_SegMapInfo<zone>) and the probe lists (SEG_ProbeList, SEG_ProbeListZone<id>): the bare name, the
// game's zones, and Zone0..Zone255 (a mod region's own table).
#define FAM_HEX 0xFFFFFF01u
#define FAM_SEGMAP 0xFFFFFF02u
#define FAM_PROBE 0xFFFFFF03u
static const char *const FAM_PREFIX[3] = {"SEG_Terminal", "MNU_SegMapInfo", "SEG_ProbeList"};
static const char *const GAME_ZONES[] = {"1001", "1101", "1201", "1301", "1401", "1501", "1601", "1701", "2001", "2201",
                                         "5000"};
#define FAM_SIZE (1 + 11 + 256)
#define VEIN_LOCATION 0xDBAF43F0u   // a site's location
#define VEIN_SITE 0xBF16FE7Du       // a site's own number
#define VEIN_LINK0 0x3791D641u      // its four network links
#define VEIN_LINK1 0xF14C0AACu
#define VEIN_LINK2 0x38E329FDu
#define VEIN_LINK3 0xD270368Au
#define LOC_ID 0x9759C6FAu          // a location's own id
// (table or a family; column) pairs that hold a site number
static const uint32_t SITE_USES[][2] = {
    {VEIN, VEIN_SITE}, {VEIN, VEIN_LINK0}, {VEIN, VEIN_LINK1}, {VEIN, VEIN_LINK2}, {VEIN, VEIN_LINK3},
    {LOCATIONS, 0x655B3679u},   // a location's site number (F_spot)
    {FAM_PROBE, 0x073607AAu},   // a probe list row's site (SEG_ProbeList and the SEG_ProbeListZone<id> tables)
};
// A row of table [0] is pointed at by column [2] of table [1] (a table, or a family), in the rows whose column [3]
// (when not 0) holds [4].
static const uint32_t ROW_REFS[][5] = {
    {0x7A058ADAu, FIELD_NAMES, 0xBFCD306Du, 0, 0},   // FLD_NameCondition <- FLD_FieldNameList.nameCondition
    {LOCATIONS, LOCATIONS, LOC_ID, 0, 0},            // a location's own id
    {LOCATIONS, VEIN, VEIN_LOCATION, 0, 0},          // a site's location
    {LOCATIONS, MAP_MARKS, 0x70F37937u, 0, 0},       // map marks
    {LOCATIONS, FAM_HEX, 0x018D2A75u, 0, 0},         // a hexagon's field location
    {LOCATIONS, FAM_SEGMAP, 0x690F4E13u, 0, 0},      // Segments-tab markers
    {PROBES, FAM_HEX, 0x70BAC821u, 0x5BF33ED8u, 1},  // a probe hexagon's segment id (hexagon type 1)
};

// The entry of in's numbers a "$name" row of table names (s, n bytes): a region in FLD_FieldNameList, a site in
// FnetVeinList, else a row of that table (or of the table whose rows go with it: PARALLEL), one without a local number
// of its own (a "$name" row is where its mod's copy has it). -1 when none is.
static int named_entry(const BdatInput *in, uint32_t table, const char *s, size_t n) {
    uint8_t kind = table == FIELD_NAMES ? BDAT_ID_REGION : table == VEIN ? BDAT_ID_SITE : BDAT_ID_ROW;
    uint32_t lead = table;   // a row of a table whose rows go with another's is declared as that one's
    for (size_t q = 0; q < sizeof PARALLEL / sizeof PARALLEL[0]; q++)
        if (PARALLEL[q][1] == table) lead = PARALLEL[q][0];
    for (int i = 0; in && i < in->nids; i++) {
        const BdatId *e = &in->ids[i];
        if (e->kind == kind && !e->has_local && (kind != BDAT_ID_ROW || e->table == table || e->table == lead) &&
            strnlen(e->name, n + 1) == n && !memcmp(e->name, s, n))
            return i;
    }
    return -1;
}

// The row id entry id's "$name" row has in table of the mod's copy (named: its Nameds), or NONE.
static uint32_t named_row(const Nameds *named, int id, uint32_t table) {
    for (int q = 0; q < named->n; q++)
        if (named->v[q].id == id && named->v[q].table == table) return named->v[q].row;
    return NONE;
}
// The row a gap row is a copy of (a number of a mod that is off), by row index; else the table's last row: for
// FLD_FieldNameList its row id 20 (index 19), a placeholder region no part of the world raster has; for the site table
// the game's unused site 47 (with no location and the gap's own number, below); for the location table and its menu
// rows the game's unused camp slot CAMP_1501_10 (no box, no name, no map row), so a gap is never a second copy of a
// real place; for the probe lists their unused row 6 (no site).
static const uint32_t FILLER[][2] = {{FIELD_NAMES, 19}, {VEIN, 47}, {LOCATIONS, 399}, {LOC_MENU, 399}, {PROBES, 6}};
// Columns of a gap row set to the gap's own row id ([2] = 1: a site's number, a location's own id) or to 0 (a site's
// location).
static const uint32_t GAP_SET[][3] = {{VEIN, VEIN_LOCATION, 0}, {VEIN, VEIN_SITE, 1}, {LOCATIONS, LOC_ID, 1}};
// Tables whose spare game rows content mods take over (they can't be handed out): the location table (D12FB959) and
// the map's location rows (06FBB0CF; names not known), FnetVeinList (the FrontierNav sites) and SEG_ProbeList.
static const uint32_t SLOT_TABLES[] = {LOCATIONS, LOC_MENU, VEIN, PROBES};
// Tables the game searches by a column (a region, or a location id for the map's marks), not by row number: a row
// they get at another number than in a mod's copy is no caveat.
static const uint32_t FOUND_BY_ZONE[] = {WEATHER_REFER, 0xE6194796u, MAP_ZONE_INFO,
                                         ZONE_CONVERT,  REWARD_TABLE, MAP_MARKS};

static int in_list(const uint32_t *v, size_t n, uint32_t x) {
    for (size_t i = 0; i < n; i++)
        if (v[i] == x) return 1;
    return 0;
}

static int found_by_zone(uint32_t name) { return in_list(FOUND_BY_ZONE, NUM_OF(FOUND_BY_ZONE), name); }

static int int_type(uint8_t ty) { return ty && ty <= 13 && !IS_STR(ty) && ty != 8 && ty != 9; }
static int flag_type(uint8_t ty) { return ty == 2 || ty == 3 || ty == 13; }

static int fits(uint8_t ty, int64_t v) {
    if (ty == 4) return v >= -128 && v <= 127;
    if (ty == 5) return v >= -32768 && v <= 32767;
    if (ty == 6) return v >= INT32_MIN && v <= INT32_MAX;
    return v >= 0 && v <= (TSIZE[ty] == 1 ? 255 : TSIZE[ty] == 2 ? 65535 : 0xffffffffll);
}

static uint32_t col_of(const Tab *t, uint32_t h) {
    for (uint32_t c = 0; c < t->cc; c++)
        if (cname(t, c) == h) return c;
    return NONE;
}

// The families' name hashes, made once, by bdat_merge before its work is spread over threads (two merges at once:
// one makes them, 804 hashes in some microseconds, while the other waits), so in_family only reads them.
static uint32_t fam_names[3][FAM_SIZE];
static int fam_state;   // 0 not made, 1 being made, 2 made

static void fam_make(void) {
    int st = __atomic_load_n(&fam_state, __ATOMIC_ACQUIRE);
    if (st != 2) {
        int zero = 0;
        if (__atomic_compare_exchange_n(&fam_state, &zero, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            for (int f = 0; f < 3; f++) {
                char b[64];
                int k = 0, n = snprintf(b, sizeof b, "%s", FAM_PREFIX[f]);
                fam_names[f][k++] = mm3((const uint8_t *)b, (size_t)n);
                for (size_t z = 0; z < NUM_OF(GAME_ZONES); z++) {
                    n = snprintf(b, sizeof b, "%s%s", FAM_PREFIX[f], GAME_ZONES[z]);
                    fam_names[f][k++] = mm3((const uint8_t *)b, (size_t)n);
                }
                for (int z = 0; z < 256; z++) {
                    n = snprintf(b, sizeof b, "%sZone%d", FAM_PREFIX[f], z);
                    fam_names[f][k++] = mm3((const uint8_t *)b, (size_t)n);
                }
            }
            __atomic_store_n(&fam_state, 2, __ATOMIC_RELEASE);
        } else {
            while (__atomic_load_n(&fam_state, __ATOMIC_ACQUIRE) != 2) {}
        }
    }
}

static int in_family(uint32_t fam, uint32_t name) {
    if (fam < FAM_HEX || fam > FAM_PROBE) return 0;
    const uint32_t *v = fam_names[fam - FAM_HEX];
    for (int i = 0; i < FAM_SIZE; i++)
        if (v[i] == name) return 1;
    return 0;
}

// Table name (a table's own) matches x (a table's name, or a family).
static int table_is(uint32_t x, uint32_t name) { return x == name || in_family(x, name); }

static int site_col(uint32_t table, uint32_t col) {
    for (size_t i = 0; i < NUM_OF(SITE_USES); i++)
        if (SITE_USES[i][1] == col && table_is(SITE_USES[i][0], table)) return 1;
    return 0;
}

static int64_t ival(const Tab *t, uint32_t r, uint32_t c) {
    const uint8_t *p = cell(t, r, c);
    switch (ctype(t, c)) {
    case 4: return (int8_t)p[0];
    case 5: return (int16_t)rd16(p);
    case 6: return (int32_t)rd32(p);
    case 3: return rd32(p);
    default: return TSIZE[ctype(t, c)] == 1 ? p[0] : rd16(p);
    }
}

static void set_ival(uint8_t *p, uint8_t ty, int64_t v) {
    uint32_t u = (uint32_t)v;
    memcpy(p, &u, TSIZE[ty]);
}

// '@kind:name' (s, n bytes) -> the number in's entry of that kind and name was given; 0 with the reason in why.
// "@setting:<field>[=<option>]" is the flag the mod.json declares with that text as its "answer".
static int resolve(const BdatInput *in, const char *s, size_t n, uint32_t *out, char *why, size_t cap) {
    const char *colon = n > 1 ? memchr(s + 1, ':', n - 1) : NULL;
    if (n > 9 && !memcmp(s, "@setting:", 9)) {
        for (int i = 0; in && i < in->nids; i++) {
            const BdatId *e = &in->ids[i];
            if (e->kind == BDAT_ID_FLAG && e->answer && strlen(e->answer) == n && !memcmp(e->answer, s, n)) {
                *out = e->number;
                return 1;
            }
        }
        snprintf(why, cap, "it names %.*s, but no flag its mod.json declares has that answer (\"answer\": \"%.*s\")",
                 (int)(n > 100 ? 100 : n), s, (int)(n > 100 ? 100 : n), s);
        return 0;
    }
    if (colon) {
        size_t kn = (size_t)(colon - s - 1), nn = n - (size_t)(colon - s) - 1;
        for (int i = 0; in && i < in->nids; i++) {
            const BdatId *e = &in->ids[i];
            const char *k = bdat_id_kind_name(e->kind);
            if (strlen(k) == kn && !memcmp(k, s + 1, kn) && strlen(e->name) == nn && !memcmp(e->name, colon + 1, nn)) {
                *out = e->number;
                return 1;
            }
        }
    }
    snprintf(why, cap, "it names %.*s, which its mod.json does not declare or which got no number",
             (int)(n > 120 ? 120 : n), s);
    return 0;
}

// A mod's local numbers that it was given others for: region, flag, reward (local -> number, the first entry of a
// local wins), and rows: (table, column) holding a row id -> (local -> number).
typedef struct { uint32_t table, col, local, number, cond_col, cond_val; uint8_t kind; } Move;
typedef struct { Move *v; int n, cap; } Moves;

static int move_add(Moves *m, uint8_t kind, uint32_t table, uint32_t col, uint32_t local, uint32_t number,
                    uint32_t cond_col, uint32_t cond_val) {
    for (int i = 0; i < m->n; i++)
        if (m->v[i].kind == kind && m->v[i].table == table && m->v[i].col == col && m->v[i].local == local &&
            m->v[i].cond_col == cond_col && m->v[i].cond_val == cond_val)
            return 1;
    if (m->n == m->cap) {
        int cap = m->cap ? m->cap * 2 : 32;
        Move *v = realloc(m->v, (size_t)cap * sizeof *v);
        if (!v) return 0;
        m->v = v;
        m->cap = cap;
    }
    m->v[m->n++] = (Move){table, col, local, number, cond_col, cond_val, kind};
    return 1;
}

// bf: the game's file, whose tables say where a row's numbers start: a row whose number or own id is one of the game's
// rows moves nothing (place_rows leaves it out with a line); a row of another file's table can't be checked here. Its own
// id is the one in the mod's file: in a table that lacks rows of the game's it may be one of theirs, and the row is after
// them (lacks).
static int moves_of(const BdatInput *in, const File *bf, const Lacks *lacks, Moves *m) {
    for (int i = 0; i < in->nids; i++) {
        const BdatId *e = &in->ids[i];
        if (!e->has_local || e->local == e->number) continue;
        if (e->kind != BDAT_ID_ROW) {
            if (!move_add(m, e->kind, 0, 0, e->local, e->number, 0, 0)) return 0;
            continue;
        }
        int game_row = 0;
        for (uint32_t j = 0; j < bf->count; j++)
            if (bf->t[j].name == e->table) {
                uint32_t base = bf->t[j].base, end = base + bf->t[j].rc;
                game_row = e->number < end || e->local < base || row_now(lacks, e->table, e->local - base) < end - base;
            }
        if (game_row) continue;
        for (size_t r = 0; r < NUM_OF(ROW_REFS); r++)
            if (ROW_REFS[r][0] == e->table && !move_add(m, BDAT_ID_ROW, ROW_REFS[r][1], ROW_REFS[r][2], e->local,
                                                        e->number, ROW_REFS[r][3], ROW_REFS[r][4]))
                return 0;
        for (int r = 0; r < e->nrefs; r++)
            if (!move_add(m, BDAT_ID_ROW, e->refs[2 * r], e->refs[2 * r + 1], e->local, e->number, 0, 0)) return 0;
    }
    return 1;
}

// The number local v (in row r of table t, column col) gets, by a move of that kind; a row move only in its column
// (of its table, or any table) and in rows that hold its condition.
static int moved(const Moves *m, uint8_t kind, const Tab *t, uint32_t r, uint32_t col, int64_t v, uint32_t *out) {
    if (v < 0 || v > 0xffffffffll) return 0;
    for (int i = 0; i < m->n; i++) {
        const Move *x = &m->v[i];
        if (x->kind != kind || x->local != (uint32_t)v) continue;
        if (kind == BDAT_ID_ROW) {
            if (x->col != col || !table_is(x->table, t->name)) continue;
            if (x->cond_col) {
                uint32_t ci = col_of(t, x->cond_col);
                if (ci == NONE || ival(t, r, ci) != (int64_t)x->cond_val) continue;
            }
        }
        *out = x->number;
        return 1;
    }
    return 0;
}

#define H_ZONE 0x89194B91u      // murmur3 of "zone"
#define H_ZONE_ID 0x4F89BA86u   // of "ZoneID"

static int region_col(uint32_t table, uint32_t col) {
    if (col == H_ZONE || col == H_ZONE_ID) return 1;
    for (size_t i = 0; i < NUM_OF(REGION_USES); i++)
        if (REGION_USES[i][0] == table && REGION_USES[i][1] == col) return 1;
    return 0;
}

// The number a cell of a mod's (local number v, row r, column c of t) gets instead, if any.
static int new_value(const Moves *m, const Tab *t, uint32_t r, uint32_t c, int64_t v, uint32_t *out) {
    uint32_t h = cname(t, c);
    if (region_col(t->name, h) && moved(m, BDAT_ID_REGION, t, r, h, v, out)) return 1;
    if (site_col(t->name, h) && moved(m, BDAT_ID_SITE, t, r, h, v, out)) return 1;
    if (moved(m, BDAT_ID_ROW, t, r, h, v, out)) return 1;
    if (t->name == REWARD_TABLE && h == REWARD_COL && moved(m, BDAT_ID_REWARD, t, r, h, v, out)) return 1;
    return flag_type(ctype(t, c)) && moved(m, BDAT_ID_FLAG, t, r, h, v, out);
}

// The bytes a table is read from, its own (a copy the first time), so its cells can be set in place.
static int own_bytes(Buf *b, Tab *t) {
    if (b->p && b->p == t->p) return 1;
    Buf n = {0};
    Tab nt;
    if (!put(&n, t->p, t->len)) return 0;
    if (!read_table(n.p, (uint32_t)n.n, &nt)) {
        free(n.p);
        return 0;
    }
    free(t->off);
    free(b->p);
    *b = n;
    *t = nt;
    return 1;
}

// Table t (own bytes in b) with its local numbers moved where g (the game's, or NULL for a new table) doesn't have
// the same value at the same place. *unfit counts numbers that don't fit their column; 0 when out of memory.
static int move_cells(const Moves *m, Buf *b, Tab *t, const Tab *g, int *unfit) {
    int same = g && same_cols(g, t);
    uint8_t cand[4096];   // columns whose cells may hold a number to move (read_table: at most 4096)
    int any = 0;
    for (uint32_t c = 0; c < t->cc; c++) {
        uint32_t h = cname(t, c);
        uint8_t ty = ctype(t, c);
        cand[c] = int_type(ty) && (region_col(t->name, h) || flag_type(ty) || site_col(t->name, h) ||
                                   (t->name == REWARD_TABLE && h == REWARD_COL));
        for (int i = 0; !cand[c] && int_type(ty) && i < m->n; i++)
            cand[c] = m->v[i].kind == BDAT_ID_ROW && m->v[i].col == h && table_is(m->v[i].table, t->name);
        any |= cand[c];
    }
    if (!any) return 1;
    for (uint32_t r = 0; r < t->rc; r++) {
        if (same && r < g->rc && !memcmp(g->p + g->ro + (size_t)r * g->rl, t->p + t->ro + (size_t)r * t->rl, t->rl))
            continue;   // the game's row byte for byte: no number of the mod's in it
        for (uint32_t c = 0; c < t->cc; c++) {
            uint8_t ty = ctype(t, c);
            if (!cand[c]) continue;
            if (same && r < g->rc && !memcmp(cell(g, r, c), cell(t, r, c), TSIZE[ty])) continue;
            uint32_t nv;
            if (!new_value(m, t, r, c, ival(t, r, c), &nv)) continue;
            if (!fits(ty, nv)) {
                (*unfit)++;
                continue;
            }
            if (!own_bytes(b, t)) return 0;
            set_ival(b->p + t->ro + (size_t)r * t->rl + t->off[c], ty, nv);
        }
    }
    return 1;
}

static uint32_t name_with(const char *tmpl, uint32_t id) {
    char s[64];
    int n = snprintf(s, sizeof s, "%s%u", tmpl, id);
    return mm3((const uint8_t *)s, (size_t)n);
}

// ---- each mod's own work, possibly at the same time (bdat_merge_set_parallel)

static BdatParallelFor parallel;

void bdat_merge_set_parallel(BdatParallelFor f) { parallel = f; }

static void each(int n, void (*fn)(void *ctx, int i), void *ctx) {
    if (parallel && n > 1) {
        parallel(n, fn, ctx);
        return;
    }
    for (int i = 0; i < n; i++) fn(ctx, i);
}

// The events of one mod's work, kept with it and passed on in mod order afterwards, so the report reads the same
// however the work was spread: its lines one after another, each with its NUL, and its counts.
typedef struct { Buf lines; BdatSummary s; int oom; } Kept;

static void keep_line(void *ctx, const char *line) {
    Kept *k = ctx;
    if (!put(&k->lines, line, strlen(line) + 1)) k->oom = 1;
}

static void pass_on(Events *ev, const Kept *k) {
    for (size_t o = 0; ev->note && o < k->lines.n; o += strlen((const char *)k->lines.p + o) + 1)
        ev->note(ev->ctx, (const char *)k->lines.p + o);
    ev->s->priority += k->s.priority;
    ev->s->left_out += k->s.left_out;
    ev->s->caveats += k->s.caveats;
    ev->s->adds_nothing += k->s.adds_nothing;
    ev->s->partly_alike += k->s.partly_alike;
}

// A mod's file as it is merged: its JSON tables put in, then read; its new tables apart; its numbers put in.
// state: what came of it.
enum { PREP_SAME_TABLES, PREP_UNREADABLE, PREP_OTHER_TABLES };
typedef struct {
    const BdatInput *base, *mods;
    const File *bf;
    File *mf;
    Buf *tabs[MAX_MODS];     // per table: bytes of its own (JSON tables, tables with numbers moved), which mf[k] uses
    uint32_t ntabs[MAX_MODS];
    Adds added[MAX_MODS];    // its new tables
    Nameds named[MAX_MODS];  // its rows added by name ("$name")
    MadeKeys keys[MAX_MODS]; // the keys of its added rows that are made of names
    ByName by_name[MAX_MODS]; // its rows by name, and the rows of other mods it changes ("$of")
    Lacks lacks[MAX_MODS];   // what its whole tables lacked of the game's, and where that put its own rows
    int state[MAX_MODS];
    char why[MAX_MODS][300];
    Kept kept[MAX_MODS];
} Prep;

// Mod k's table j replaced by the bytes in nb (taken, freed on failure); 0 when out of memory.
static int set_table(Prep *p, int k, uint32_t j, Buf nb) {
    File *f = &p->mf[k];
    Tab t;
    if (!p->tabs[k]) {
        if (!(p->tabs[k] = calloc(f->count, sizeof *p->tabs[k]))) {
            free(nb.p);
            return 0;
        }
        p->ntabs[k] = f->count;
    }
    if (!read_table(nb.p, (uint32_t)nb.n, &t)) {
        free(t.off);
        free(nb.p);
        return 0;
    }
    free(f->t[j].off);
    free(p->tabs[k][j].p);
    p->tabs[k][j] = nb;
    f->t[j] = t;
    return 1;
}

// A copy whose list is the game's with new tables among them: the new ones go to the mod's new tables. 1 when split,
// 0 when the list is another one, -1 out of memory (nothing moved).
static int split_added(Prep *p, int k) {
    File *f = &p->mf[k];
    const File *g = p->bf;
    uint32_t i = 0;
    for (uint32_t x = 0; x < f->count; x++) {
        uint32_t nm = f->t[x].name;
        if (i < g->count && nm == g->t[i].name) {
            i++;
            continue;
        }
        for (uint32_t y = 0; y < g->count; y++)
            if (g->t[y].name == nm) return 0;
        for (uint32_t y = 0; y < x; y++)
            if (f->t[y].name == nm) return 0;
    }
    if (i != g->count) return 0;
    Adds *a = &p->added[k];
    int need = a->n + (int)(f->count - g->count);   // room for every extra table before any is moved
    if (need > a->cap) {
        Added *v = realloc(a->v, (size_t)need * sizeof *v);
        if (!v) return -1;
        a->v = v;
        a->cap = need;
    }
    Tab *keep = calloc(g->count, sizeof *keep);
    Buf *own = p->tabs[k] ? calloc(g->count, sizeof *own) : NULL;
    if (!keep || (p->tabs[k] && !own)) {
        free(keep);
        free(own);
        return -1;
    }
    i = 0;
    for (uint32_t x = 0; x < f->count; x++) {
        Buf b = p->tabs[k] ? p->tabs[k][x] : (Buf){0};
        if (i < g->count && f->t[x].name == g->t[i].name) {
            keep[i] = f->t[x];
            if (own) own[i] = b;
            i++;
            continue;
        }
        // a full copy's table names are distinct (above), and its JSON new tables are none of them (apply_json
        // takes a "table" name the file has as that table)
        adds_put(a, (Added){b, f->t[x], k});   // can't fail: the room is there
    }
    free(f->t);
    free(p->tabs[k]);
    f->t = keep;
    f->count = g->count;
    p->tabs[k] = own;
    p->ntabs[k] = own ? g->count : 0;
    return 1;
}

// Mod k's local numbers -> the numbers it was given, in the cells known to hold them, and its new tables named after a
// region renamed with it (docs/mod-ids.md, "Putting the numbers in"). 0 when out of memory.
static int move_locals(Prep *p, int k, Events *ev) {
    const BdatInput *in = &p->mods[k];
    Moves m = {0};
    int ok = 0, unfit = 0;
    Added **order = NULL;
    uint32_t *keys = NULL;
    if (!moves_of(in, p->bf, &p->lacks[k], &m)) goto done;
    if (!m.n) {
        ok = 1;
        goto done;
    }
    File *f = &p->mf[k];
    if (!p->tabs[k]) {
        if (!(p->tabs[k] = calloc(f->count, sizeof *p->tabs[k]))) goto done;
        p->ntabs[k] = f->count;
    }
    for (uint32_t j = 0; j < f->count; j++)
        if (!move_cells(&m, &p->tabs[k][j], &f->t[j], &p->bf->t[j], &unfit)) goto done;
    Adds *a = &p->added[k];
    if (a->n && (!(order = malloc((size_t)a->n * sizeof *order)) || !(keys = malloc((size_t)a->n * sizeof *keys))))
        goto done;
    for (int i = 0; i < a->n; i++) order[i] = &a->v[i];
    if (a->n) qsort(order, (size_t)a->n, sizeof *order, by_added_name);
    for (int i = 0; i < a->n; i++)
        if (!move_cells(&m, &order[i]->own, &order[i]->t, NULL, &unfit)) goto done;
    // tables named after a region: renamed with it (a name matches at most one template and local number)
    for (int i = 0; i < a->n; i++) {
        Added *x = order[i];
        uint32_t h = x->t.name;
        keys[i] = h;
        for (int q = 0; q < m.n; q++) {
            if (m.v[q].kind != BDAT_ID_REGION) continue;
            for (size_t t = 0; t < NUM_OF(REGION_TABLES); t++)
                if (h == name_with(REGION_TABLES[t], m.v[q].local)) {
                    if (!own_bytes(&x->own, &x->t)) goto done;
                    uint32_t nm = name_with(REGION_TABLES[t], m.v[q].number);
                    wr32(x->own.p + x->t.so + 1, nm);
                    x->t.name = nm;
                }
        }
    }
    if (unfit)
        event(ev, LEFT_OUT, k, "%d cell%s keep%s its own number: the number given doesn't fit the column", unfit,
              unfit > 1 ? "s" : "", unfit > 1 ? "" : "s");
    // two of its tables with one name once renamed (in order of the old names): the later one is left out
    for (int i = 0; i < a->n; i++) {
        Added *x = order[i];
        int clash = 0;
        for (int q = 0; q < i && !clash; q++) clash = order[q] && order[q]->t.name == x->t.name;
        if (clash) {
            event(ev, LEFT_OUT, k, "its table %08X: renamed with its region, it would be another of its tables", keys[i]);
            free(x->own.p);
            free(x->t.off);
            x->own = (Buf){0};
            x->t = (Tab){0};
            order[i] = NULL;
        }
    }
    // drop the left-out ones
    int w = 0;
    for (int i = 0; i < a->n; i++)
        if (a->v[i].t.p) a->v[w++] = a->v[i];
    a->n = w;
    ok = 1;
done:
    free(m.v);
    free(order);
    free(keys);
    return ok;
}

// A mod region's Collectopedia page (runtime/collect_regions.c) shows a stray cell in a category none of its
// collectibles has: the rows mod k adds to ITM_CollectList (past the game's 300) for a mod region (zoneID 24 and up),
// and a caveat for each region (in number order) that misses one of the ten categories. Each mod's rows are counted on
// their own, so two mods that fill one region's categories between them each get one. Read before mod k's numbers are
// moved, so the region is the number its author wrote.
#define COLLECT_LIST 0xF18610CAu
#define COLLECT_ZONE 0x8C44DF98u        // ITM_CollectList zoneID
#define COLLECT_CATEGORY 0x574B5FBEu    // ITM_CollectList category (1..10)

static void collect_pages(Prep *p, int k, Events *ev) {
    const File *f = &p->mf[k];
    for (uint32_t j = 0; j < f->count && j < p->bf->count; j++) {
        const Tab *t = &f->t[j], *g = &p->bf->t[j];
        if (g->name != COLLECT_LIST || t->name != COLLECT_LIST || !same_cols(g, t) || t->rc <= g->rc) continue;
        uint32_t zc = col_of(t, COLLECT_ZONE), cc = col_of(t, COLLECT_CATEGORY);
        if (zc == NONE || cc == NONE) return;
        uint16_t cats[256] = {0};   // by region: a bit per category its rows have
        uint16_t count[256][10];    // by region and category: its rows
        memset(count, 0, sizeof count);
        for (uint32_t r = g->rc; r < t->rc; r++) {
            int64_t zone = ival(t, r, zc), cat = ival(t, r, cc);
            if (zone >= 24 && zone <= 255 && cat >= 1 && cat <= 10) {
                cats[zone] |= (uint16_t)(1u << (cat - 1));
                count[zone][cat - 1]++;
            }
        }
        for (int zone = 24; zone <= 255; zone++)   // a category's group holds 8 cells (main+0x792590 places no more)
            for (int c = 1; c <= 10; c++)
                if (count[zone][c - 1] > 8)
                    event(ev, CAVEAT, k,
                          "region %d's Collectopedia page has %u collectibles in category %d: the page shows 8 of them "
                          "(8 at most a category)", zone, count[zone][c - 1], c);
        for (int zone = 24; zone <= 255; zone++) {
            if (!cats[zone] || cats[zone] == 0x3FF) continue;
            char miss[40] = "";
            size_t m = 0;
            for (int c = 1; c <= 10; c++)
                if (!(cats[zone] & 1u << (c - 1)))
                    m += (size_t)snprintf(miss + m, sizeof miss - m, "%s%d", m ? ", " : "", c);
            event(ev, CAVEAT, k, "region %d's Collectopedia page has no collectible in categor%s %s: the page shows a "
                  "stray cell there (give it one in each of the 10)", zone, strchr(miss, ',') ? "ies" : "y", miss);
        }
        return;
    }
}

// The rows an older mod (no mod.json) adds to the game's tables, in one caveat: their ids are its own pick, so a row
// another such mod adds is given the same one, and one of the two moves.
static void loose_rows(Prep *p, int k, Events *ev) {
    const File *f = &p->mf[k];
    const BdatInput *in = &p->mods[k];
    File own = {0};   // its whole copy as it ships it: rows its tables of only some rows add have no number there
    int own_read = 0;
    char list[200] = "";
    uint32_t rows = 0;
    int tables = 0;
    size_t w = 0;
    for (uint32_t j = 0; j < f->count && j < p->bf->count; j++) {
        const Tab *t = &f->t[j], *g = &p->bf->t[j];
        uint64_t end = (uint64_t)t->base + t->rc, from = (uint64_t)g->base + g->rc;
        if (t->base != g->base || end <= from) continue;
        for (int x = 0; x < in->njson; x++) {
            if (table_of(p->bf, in->json[x].stem) != g || !bdat_json_is_patch(in->json[x].data, in->json[x].size)) continue;
            char r[300];
            if (!own_read && in->data) read_file(in->data, in->size, &own, r, sizeof r);
            own_read = 1;
            const Tab *o = NULL;
            for (uint32_t i = 0; own.t && i < own.count && !o; i++)
                if (own.t[i].name == t->name) o = &own.t[i];
            end = o ? (uint64_t)o->base + o->rc : from;
            break;
        }
        if (end <= from) continue;
        rows += (uint32_t)(end - from);
        if (tables++ < 5)
            w += (size_t)snprintf(list + w, sizeof list - w, "%s%08X %llu", w ? ", " : "", t->name,
                                  (unsigned long long)from);
        if (tables <= 5 && end - from > 1)
            w += (size_t)snprintf(list + w, sizeof list - w, "-%llu", (unsigned long long)end - 1);
    }
    if (own.t) file_free(&own);
    if (rows)
        event(ev, CAVEAT, k, "adds %u row%s by number, with no mod.json to name %s (table %s%s): another mod may add its "
              "own under the same numbers", rows, rows == 1 ? "" : "s", rows == 1 ? "it" : "them", list,
              tables > 5 ? ", ..." : "");
}

static void prepare(void *ctx, int k) {
    Prep *p = ctx;
    char *r = p->why[k];
    Events ev = {keep_line, &p->kept[k], &p->kept[k].s, p->mods};
    const BdatInput *m = &p->mods[k];
    p->state[k] = PREP_UNREADABLE;
    if (!make_copy(p->bf, p->base, m, k, &ev, &p->mf[k], &p->tabs[k], &p->added[k], &p->named[k], &p->keys[k],
                   &p->by_name[k], &p->lacks[k], r, sizeof p->why[k]))
        return;
    p->ntabs[k] = p->tabs[k] ? p->mf[k].count : 0;
    int same = p->mf[k].count == p->bf->count;
    for (uint32_t j = 0; same && j < p->bf->count; j++) same = p->mf[k].t[j].name == p->bf->t[j].name;
    if (!same) {
        int s = split_added(p, k);
        if (s < 0) {
            p->kept[k].oom = 1;
            return;
        }
        same = s;
    }
    if (same && m->loose) loose_rows(p, k, &ev);
    if (same) collect_pages(p, k, &ev);
    if (same && !move_locals(p, k, &ev)) p->kept[k].oom = 1;
    p->state[k] = same ? PREP_SAME_TABLES : PREP_OTHER_TABLES;
}

// The file of f's tables as they are, then the new tables news[0..nn) (a mod's copy used whole).
static uint8_t *file_with(const File *f, Added *const *news, int nn, size_t *out_n) {
    Buf out = {0};
    uint32_t count = f->count + (uint32_t)nn;
    size_t head = 16 + 4 * (size_t)count;
    if (!put(&out, NULL, head)) return NULL;
    memcpy(out.p, "BDAT", 4);
    wr32(out.p + 4, 0x01001004);
    wr32(out.p + 8, count);
    for (uint32_t j = 0; j < count; j++) {
        const Tab *t = j < f->count ? &f->t[j] : &news[j - f->count]->t;
        wr32(out.p + 16 + 4 * j, (uint32_t)out.n);
        if (!put(&out, t->p, t->len) || !put(&out, NULL, (4 - (out.n & 3)) & 3)) {   // tables 4-aligned
            free(out.p);
            return NULL;
        }
    }
    if (out.n > 0xffffffffu) {
        free(out.p);
        return NULL;
    }
    wr32(out.p + 12, (uint32_t)out.n);
    *out_n = out.n;
    return out.p;
}

// Mod k's copy as the result, when it is used whole: its own file, or for a mod with JSON tables the file of them put
// in, with the new tables its JSON tables name after them (by name).
static uint8_t *whole_copy(const Prep *p, int k, size_t *out_n) {
    const Adds *a = &p->added[k];
    if (!a->n) return p->tabs[k] ? file_with(&p->mf[k], NULL, 0, out_n) : copy_of(&p->mods[k], out_n);
    Added **order = malloc((size_t)a->n * sizeof *order);
    if (!order) return NULL;
    for (int i = 0; i < a->n; i++) order[i] = &a->v[i];
    qsort(order, (size_t)a->n, sizeof *order, by_added_name);
    uint8_t *out = file_with(&p->mf[k], order, a->n, out_n);
    free(order);
    return out;
}

static int by_i64(const void *a, const void *b) {
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return (x > y) - (x < y);
}

// A value each of the game's rows has its own of (a flag, a site number), that rows two mods add both use: the two
// mods may clash there (a caveat; the numbers mod.json names are handed out before this, so these are the others).
// Not for tables of fewer than 8 rows (a column of a few distinct values says little) or column 0 (the key: the merge
// keeps keys unique itself).
static int shared_values(const File *bf, const File *mf, const int *live, int nlive, Events *ev) {
    int64_t *vals = NULL;
    uint32_t cap = 0;
    typedef struct { int64_t v; int k; } Seen;
    Seen *seen = NULL, *told = NULL;
    uint32_t scap = 0;
    int ok = 0;
    for (uint32_t j = 0; j < bf->count; j++) {
        const Tab *g = &bf->t[j];
        if (g->rc < 8) continue;
        int first = -1, two = 0;
        uint32_t nadd = 0;
        for (int x = 0; x < nlive; x++) {
            const Tab *t = &mf[live[x]].t[j];
            if (!same_cols(t, g) || t->base != g->base || t->rc <= g->rc) continue;
            nadd += t->rc - g->rc;
            if (first < 0) first = live[x];
            else if (first != live[x]) two = 1;
        }
        if (!two) continue;
        if (g->rc > cap) {
            int64_t *q = realloc(vals, (size_t)g->rc * sizeof *q);
            if (!q) goto done;
            vals = q;
            cap = g->rc;
        }
        if (nadd > scap) {
            Seen *q = realloc(seen, (size_t)nadd * sizeof *q), *q2;
            if (!q) goto done;
            seen = q;
            if (!(q2 = realloc(told, (size_t)nadd * sizeof *q2))) goto done;
            told = q2;
            scap = nadd;
        }
        for (uint32_t c = 1; c < g->cc; c++) {
            if (!int_type(ctype(g, c))) continue;
            for (uint32_t r = 0; r < g->rc; r++) vals[r] = ival(g, r, c);
            qsort(vals, g->rc, sizeof *vals, by_i64);
            int uniq = 1;
            for (uint32_t r = 1; uniq && r < g->rc; r++) uniq = vals[r] != vals[r - 1];
            if (!uniq) continue;
            uint32_t ns = 0, nt = 0;
            for (int x = 0; x < nlive; x++) {
                int k = live[x];
                const Tab *t = &mf[k].t[j];
                if (!same_cols(t, g) || t->base != g->base) continue;
                for (uint32_t r = g->rc; r < t->rc; r++) {
                    int64_t v = ival(t, r, c);
                    int w = -1;
                    for (uint32_t s = 0; s < ns && w < 0; s++)
                        if (seen[s].v == v) w = seen[s].k;
                    if (w < 0) {
                        seen[ns++] = (Seen){v, k};
                        continue;
                    }
                    if (w == k) continue;
                    int again = 0;
                    for (uint32_t s = 0; s < nt && !again; s++) again = told[s].v == v && told[s].k == k;
                    if (again) continue;
                    told[nt++] = (Seen){v, k};
                    event(ev, CAVEAT, k, "table %08X column %u: a row it adds has %lld, as one of %s's does (each of "
                          "the game's rows has a value of its own there)", g->name, c, (long long)v, ev->mods[w].name);
                }
            }
        }
    }
    ok = 1;
done:
    free(vals);
    free(seen);
    free(told);
    return ok;
}

// Spare game rows (FrontierNav sites, camp slots) two content mods both take: the lower mod's edits to that row are
// left out whole, so no site is half one mod's and half the other's.
static int take_slots(Prep *p, const int *live, int nlive, Events *ev) {
    const File *bf = p->bf;
    int ok = 0;
    int *owner = NULL;
    Src *from = NULL;
    for (uint32_t j = 0; j < bf->count; j++) {
        const Tab *g = &bf->t[j];
        if (!in_list(SLOT_TABLES, NUM_OF(SLOT_TABLES), g->name)) continue;
        free(owner);
        if (!(owner = malloc((g->rc + 1) * sizeof *owner))) goto done;
        for (uint32_t r = 0; r < g->rc; r++) owner[r] = -1;
        for (int x = 0; x < nlive; x++) {
            int k = live[x];
            const Tab *t = &p->mf[k].t[j];
            if (!p->mods[k].nids || !same_cols(t, g) || t->base != g->base) continue;
            uint32_t n = t->rc < g->rc ? t->rc : g->rc, back = 0;
            for (uint32_t r = 0; r < n; r++) {
                if (same_row(g, r, t, r)) continue;
                if (owner[r] >= 0) back++;
                else owner[r] = k;
            }
            if (!back) continue;
            free(from);
            if (!(from = malloc(((size_t)t->rc * t->cc + 1) * sizeof *from))) goto done;
            for (uint32_t r = 0; r < t->rc; r++) {
                int mine = r < n && !same_row(g, r, t, r) && owner[r] != k;
                for (uint32_t c = 0; c < t->cc; c++) from[(size_t)r * t->cc + c] = (Src){r, mine ? 0 : 1};
                if (mine && !same_row(&p->mf[owner[r]].t[j], r, t, r)) {   // the same edit as its owner's: nothing lost
                    char rn[80];
                    rowname(g, r, rn, sizeof rn);
                    event(ev, LEFT_OUT, k, "table %08X %s: %s takes this row too; its edits to it are not used", g->name,
                          rn, p->mods[owner[r]].name);
                }
            }
            const Tab *src[2] = {g, t};
            Buf nb = {0};
            if (!write_table(&nb, t, src, from, t->rc, t->extra) || !set_table(p, k, j, nb)) goto done;
        }
    }
    ok = 1;
done:
    free(owner);
    free(from);
    return ok;
}

// A game site's four network links (FnetVeinList) as a set: a site a mod adds links to a site of the game's, and the
// game's links go both ways, so the mod edits the game site's row too, putting its site in a free link column; two
// such mods would both take the same column. Here every copy, by a mod with a mod.json's numbers, of a game site whose
// own links it keeps gets the game's links in their columns and every such mod's added links in the free ones, higher
// priority first (beyond four: a "left out" line), so they agree there and the rest of their edits to that row merge
// as usual. Other mods' edits to the links merge as row edits. Before take_slots.
static const uint32_t VEIN_LINKS[4] = {VEIN_LINK0, VEIN_LINK1, VEIN_LINK2, VEIN_LINK3};

static int link_slots(Prep *p, const int *live, int nlive, Events *ev) {
    const File *bf = p->bf;
    uint32_t j = 0;
    while (j < bf->count && bf->t[j].name != VEIN) j++;
    if (j == bf->count) return 1;
    const Tab *g = &bf->t[j];
    uint32_t lc[4];
    for (int i = 0; i < 4; i++)
        if ((lc[i] = col_of(g, VEIN_LINKS[i])) == NONE) return 1;
    for (uint32_t r = 0; r < g->rc; r++) {
        int64_t gl[4], uni[4];
        int keeps[MAX_MODS] = {0}, any = 0;
        for (int i = 0; i < 4; i++) uni[i] = gl[i] = ival(g, r, lc[i]);
        for (int x = 0; x < nlive; x++) {
            int k = live[x];
            const Tab *t = &p->mf[k].t[j];
            if (!p->mods[k].nids || !same_cols(t, g) || t->base != g->base || r >= t->rc) continue;
            int64_t ml[4];
            for (int i = 0; i < 4; i++) ml[i] = ival(t, r, lc[i]);
            int keep = 1;   // every link the game's row has, it has too (in any column)
            for (int i = 0; i < 4 && keep; i++) {
                int found = !gl[i];
                for (int q = 0; q < 4 && !found; q++) found = ml[q] == gl[i];
                keep = found;
            }
            if (!keep) continue;
            keeps[x] = 1;
            for (int i = 0; i < 4; i++) {
                int64_t v = ml[i];
                int have = !v;
                for (int q = 0; q < 4 && !have; q++) have = uni[q] == v;
                if (have) continue;
                int at = -1;
                for (int q = 0; q < 4 && at < 0; q++)
                    if (!uni[q]) at = q;
                if (at < 0) {
                    event(ev, LEFT_OUT, k, "table %08X row %u: its link to site %lld: the site's four links are full",
                          VEIN, r + g->base, (long long)v);
                    continue;
                }
                uni[at] = v;
                any = 1;
            }
        }
        if (!any) continue;
        for (int x = 0; x < nlive; x++) {
            int k = live[x];
            const Tab *t = &p->mf[k].t[j];
            if (!keeps[x]) continue;
            int differs = 0;
            for (int i = 0; i < 4; i++) differs |= ival(t, r, lc[i]) != gl[i];
            if (!differs) continue;   // a copy that doesn't touch this site's links stays the game's
            Buf nb = {0};
            Tab nt;
            if (!put(&nb, t->p, t->len) || !read_table(nb.p, (uint32_t)nb.n, &nt)) {
                free(nb.p);
                free(nt.off);
                return 0;
            }
            for (int i = 0; i < 4; i++)
                set_ival(nb.p + nt.ro + (size_t)r * nt.rl + nt.off[lc[i]], ctype(&nt, lc[i]), uni[i]);
            free(nt.off);
            if (!set_table(p, k, j, nb)) return 0;
        }
    }
    return 1;
}

// Rows whose number is their row id (a region's FLD_FieldNameList row, new rows a mod.json names) put at those ids:
// each such table grows by gap rows up to the highest one, in the base and in every mod's copy, so different mods'
// rows are edits of different rows and combine. bf's grown tables get bytes of their own in bown.
typedef struct { uint32_t j, number; int k; uint32_t row; } Owner;
#define GAP_SAY 1024   // gap rows in one table past which the merge report says so

static int place_rows(Prep *p, File *bf, Buf *bown, const int *live, int nlive, Events *ev) {
    int ok = 0, nall = 0, capall = 0;
    Owner *own = NULL, *all = NULL;
    Src *from = NULL;
    uint32_t *keys = NULL;
    Buf fill = {0};
    Tab ft = {0};
    // the owners: every live mod's entries in order, the first to a number of a table keeps it
    for (int x = 0; x < nlive; x++) {
        int k = live[x];
        const BdatInput *in = &p->mods[k];
        for (int i = 0; i < in->nids; i++) {
            const BdatId *e = &in->ids[i];
            uint32_t h, j = 0, local;
            if (e->kind == BDAT_ID_REGION) h = FIELD_NAMES;
            else if (e->kind == BDAT_ID_SITE) h = VEIN;
            else if (e->kind == BDAT_ID_ROW) h = e->table;
            else continue;
            while (j < bf->count && bf->t[j].name != h) j++;
            if (j == bf->count) continue;   // a table of another file (mod_ids says when no file has it)
            const Tab *g = &bf->t[j], *t = &p->mf[k].t[j];
            uint32_t end = g->base + g->rc;
            // its row in the mod's copy: its local number, or for an entry without one the row its "$name" names (a
            // copy that adds rows to the table and none by that name: said)
            if (e->has_local) {
                local = e->local < t->base ? e->local : t->base + row_now(&p->lacks[k], h, e->local - t->base);
            } else if ((local = named_row(&p->named[k], i, h)) == NONE) {
                if (t->base + t->rc > end)
                    event(ev, LEFT_OUT, k, "its %s \"%s\": no row of table %08X says \"$name\": \"%s\"",
                          bdat_id_kind_name(e->kind), e->name, h, e->name);
                continue;
            }
            if (e->has_local && e->number < end && local >= end && local != e->local) {
                // the hand-out doesn't know that the game's table has grown past the number the mod's file uses
                event(ev, LEFT_OUT, k, "its %s \"%s\" (row %u of table %08X): the game has a row of its own at the number "
                      "it was given, %u; it comes after the game's rows, and what points at it by number finds the "
                      "game's. Without an \"id\" in mod.json it gets a free number",
                      bdat_id_kind_name(e->kind), e->name, e->local, h, e->number);
                continue;
            }
            if (e->number < end || local < end || !same_cols(t, g) || t->base != g->base || local - t->base >= t->rc) {
                event(ev, LEFT_OUT, k, "its %s \"%s\" (row %u of table %08X): not a row it adds there",
                      bdat_id_kind_name(e->kind), e->name, local, h);
                continue;
            }
            int dup = 0;
            for (int q = 0; q < nall && !dup; q++) dup = all[q].j == j && all[q].number == e->number;
            if (dup) continue;
            if (nall == capall) {
                capall = capall ? capall * 2 : 16;
                Owner *q = realloc(all, (size_t)capall * sizeof *q);
                if (!q) goto done;
                all = q;
            }
            all[nall++] = (Owner){j, e->number, k, local - t->base};
            // its row of a parallel table, when it has one, goes with it
            for (size_t q = 0; q < NUM_OF(PARALLEL); q++) {
                if (PARALLEL[q][0] != h) continue;
                uint32_t j2 = 0;
                while (j2 < bf->count && bf->t[j2].name != PARALLEL[q][1]) j2++;
                if (j2 == bf->count) continue;
                const Tab *g2 = &bf->t[j2], *t2 = &p->mf[k].t[j2];
                uint32_t end2 = g2->base + g2->rc;
                uint32_t local2 = !e->has_local ? named_row(&p->named[k], i, PARALLEL[q][1]) : e->local < t2->base ? e->local :
                                  t2->base + row_now(&p->lacks[k], PARALLEL[q][1], e->local - t2->base);
                if (local2 == NONE && t2->base + t2->rc > end2)   // its copy adds rows there, none by this name
                    event(ev, LEFT_OUT, k, "its %s \"%s\": no row of table %08X says \"$name\": \"%s\" (it has "
                          "none there)", bdat_id_kind_name(e->kind), e->name, PARALLEL[q][1], e->name);
                if (local2 == NONE || !same_cols(t2, g2) || t2->base != g2->base || local2 < end2 || e->number < end2 ||
                    local2 - t2->base >= t2->rc)
                    continue;
                int dup2 = 0;
                for (int w = 0; w < nall && !dup2; w++) dup2 = all[w].j == j2 && all[w].number == e->number;
                if (dup2) {
                    event(ev, LEFT_OUT, k, "its %s \"%s\": its row %u of table %08X is another mod's number there",
                          bdat_id_kind_name(e->kind), e->name, local2, PARALLEL[q][1]);
                    continue;
                }
                if (nall == capall) {
                    capall *= 2;
                    Owner *w = realloc(all, (size_t)capall * sizeof *w);
                    if (!w) goto done;
                    all = w;
                }
                all[nall++] = (Owner){j2, e->number, k, local2 - t2->base};
            }
        }
    }
    if (!nall) {   // no rows to place (mods with only flags, rewards or names in their JSON)
        ok = 1;
        goto done;
    }
    for (uint32_t j = 0; j < bf->count; j++) {
        int nown = 0;
        free(own);
        if (!(own = malloc((size_t)(nall ? nall : 1) * sizeof *own))) goto done;
        for (int q = 0; q < nall; q++)
            if (all[q].j == j) own[nown++] = all[q];
        if (!nown) continue;
        const Tab *g = &bf->t[j];
        uint32_t end = g->base + g->rc;
        uint32_t top = 0;
        int far = 0;
        for (int q = 0; q < nown; q++)
            if (own[q].number - end + 1 > top) {
                top = own[q].number - end + 1;
                far = q;
            }
        if (top - (uint32_t)nown > GAP_SAY)   // a number far past the table's end: thousands of copies of a game row
            event(ev, CAVEAT, own[far].k,
                  "table %08X: its row %u comes after %u gap rows (numbers no enabled mod uses)", g->name,
                  own[far].number, top - (uint32_t)nown);
        int keyed = ctype(g, 0) == 9;
        // A gap row is a copy of a row the game has (FILLER: a placeholder where the game has one, else the last row).
        // Only the key is made up. Nothing points at a gap row: the mod whose number it is is off, and the numbers it
        // was given are no other mod's.
        uint32_t tmpl = g->rc - 1;
        for (size_t q = 0; q < NUM_OF(FILLER); q++)
            if (FILLER[q][0] == g->name && FILLER[q][1] < g->rc) tmpl = FILLER[q][1];
        free(keys);
        if (!(keys = malloc((size_t)top * sizeof *keys))) goto done;
        // the gap rows: copies of the template row, each with a key of its own (the owner's, unless another row has it)
        for (uint32_t o = 0; keyed && o < top; o++) {
            int w = -1;
            for (int q = 0; q < nown && w < 0; q++)
                if (own[q].number == end + o) w = q;
            uint32_t key = 0;
            int have = 0;
            if (w >= 0) {
                key = rd32(cell(&p->mf[own[w].k].t[j], own[w].row, 0));
                have = 1;
                for (uint32_t r = 0; have && r < g->rc; r++) have = rd32(cell(g, r, 0)) != key;
                for (uint32_t r = 0; have && r < o; r++) have = keys[r] != key;
            }
            if (!have) {
                char s[64];
                int n = snprintf(s, sizeof s, "mod-ids %08X %u", g->name, end + o);
                uint32_t syn = mm3((const uint8_t *)s, (size_t)n);
                if (w >= 0)
                    event(ev, CAVEAT, own[w].k, "table %08X: its row %u gets key %08X: its own key is another row's",
                          g->name, end + o, syn);
                key = syn;
            }
            keys[o] = key;
        }
        free(from);
        if (!(from = malloc(((size_t)top * g->cc + 1) * sizeof *from))) goto done;
        for (uint32_t r = 0; r < top; r++)
            for (uint32_t c = 0; c < g->cc; c++) from[(size_t)r * g->cc + c] = (Src){tmpl, 0};
        const Tab *gsrc[1] = {g};
        free(fill.p);
        free(ft.off);
        fill = (Buf){0};
        ft = (Tab){0};
        if (!write_table(&fill, g, gsrc, from, top, g->extra) || !read_table(fill.p, (uint32_t)fill.n, &ft)) goto done;
        for (uint32_t o = 0; keyed && o < top; o++) wr32(fill.p + ft.ro + (size_t)o * ft.rl + ft.off[0], keys[o]);
        for (size_t q = 0; q < NUM_OF(GAP_SET); q++) {   // a gap's own number, or no location
            uint32_t ci = GAP_SET[q][0] == g->name ? col_of(&ft, GAP_SET[q][1]) : NONE;
            for (uint32_t o = 0; ci != NONE && o < top; o++) {
                int64_t v = GAP_SET[q][2] ? (int64_t)(end + o) : 0;
                if (fits(ctype(&ft, ci), v)) set_ival(fill.p + ft.ro + (size_t)o * ft.rl + ft.off[ci], ctype(&ft, ci), v);
            }
        }
        // the base: the game's rows, then the gap rows
        uint32_t rows = g->rc + top;
        free(from);
        if (!(from = malloc(((size_t)rows * g->cc + 1) * sizeof *from))) goto done;
        for (uint32_t r = 0; r < rows; r++)
            for (uint32_t c = 0; c < g->cc; c++)
                from[(size_t)r * g->cc + c] = r < g->rc ? (Src){r, 0} : (Src){r - g->rc, 1};
        const Tab *bsrc[2] = {g, &ft};
        Buf nb = {0};
        Tab nt;
        if (!write_table(&nb, g, bsrc, from, rows, g->extra) || !read_table(nb.p, (uint32_t)nb.n, &nt)) {
            free(nb.p);
            goto done;
        }
        // every live mod's copy: its rows but those it owns, with the gap rows (its own ones in place) after the
        // game's number of rows
        for (int x = 0; x < nlive; x++) {
            int k = live[x];
            const Tab *t = &p->mf[k].t[j];
            if (!same_cols(t, g) || t->base != g->base) continue;
            uint32_t mine = 0;
            for (int q = 0; q < nown; q++) mine += own[q].k == k;
            uint32_t mrows = t->rc - mine + top;
            Src *mf2 = malloc(((size_t)mrows * t->cc + 1) * sizeof *mf2);
            if (!mf2) {
                free(nb.p);
                free(nt.off);
                goto done;
            }
            uint32_t at = 0, kept = 0;
            for (uint32_t i = 0; i <= t->rc; i++) {
                if (kept == g->rc || (i == t->rc && kept < g->rc)) {
                    // the gap rows go here (once): after the first g->rc rows kept, or at the end of a shorter copy
                    if (kept != NONE) {
                        for (uint32_t o = 0; o < top; o++) {
                            int w = -1;
                            for (int q = 0; q < nown && w < 0; q++)
                                if (own[q].number == end + o && own[q].k == k) w = q;
                            for (uint32_t c = 0; c < t->cc; c++)
                                mf2[(size_t)at * t->cc + c] = w >= 0 && !(keyed && c == 0) ? (Src){own[w].row, 0}
                                                                                         : (Src){o, 1};
                            at++;
                        }
                        kept = NONE;
                    }
                }
                if (i == t->rc) break;
                int owned = 0;
                for (int q = 0; q < nown && !owned; q++) owned = own[q].k == k && own[q].row == i;
                if (owned) continue;
                for (uint32_t c = 0; c < t->cc; c++) mf2[(size_t)at * t->cc + c] = (Src){i, 0};
                at++;
                if (kept != NONE) kept++;
            }
            const Tab *msrc[2] = {t, &ft};
            Buf mb = {0};
            int w_ok = write_table(&mb, t, msrc, mf2, at, t->extra);
            free(mf2);
            if (!w_ok || !set_table(p, k, j, mb)) {
                free(nb.p);
                free(nt.off);
                goto done;
            }
        }
        free(bf->t[j].off);
        free(bown[j].p);
        bown[j] = nb;
        bf->t[j] = nt;
    }
    ok = 1;
done:
    free(all);
    free(own);
    free(from);
    free(keys);
    free(fill.p);
    free(ft.off);
    return ok;
}

// A made key and the mod (its place in the live ones, higher first) whose row has it.
typedef struct { MadeKey m; int x; } ModKey;

static int by_made_key(const void *a, const void *b) {
    const ModKey *x = a, *y = b;
    if (x->m.table != y->m.table) return x->m.table < y->m.table ? -1 : 1;
    if (x->m.key != y->m.key) return x->m.key < y->m.key ? -1 : 1;
    return x->x - y->x;
}

// Two mods' rows can have names whose keys meet (32 bits): the lower mod's row gets another key, so both stay. Nothing
// finds these rows by their keys (found_by). A key written by hand keeps its place by priority (merge_table), and two
// folders with one mod id are one mod: their same key goes by priority too (unless both give way to a third mod's). 0 out
// of memory.
static int settle_keys(Prep *p, const int *live, int nlive, Events *ev) {
    size_t n = 0, first = 0;
    for (int x = 0; x < nlive; x++) n += (size_t)p->keys[live[x]].n;
    if (n < 2) return 1;
    ModKey *all = malloc(n * sizeof *all);
    if (!all) return 0;
    n = 0;
    for (int x = 0; x < nlive; x++)
        for (int i = 0; i < p->keys[live[x]].n; i++) all[n++] = (ModKey){p->keys[live[x]].v[i], x};
    qsort(all, n, sizeof *all, by_made_key);
    int done = 0;
    for (size_t i = 1; i < n; i++) {
        MadeKey m = all[i].m;
        if (m.table != all[first].m.table || m.key != all[first].m.key) first = i;
        // the highest mod's row keeps the key; mods with made keys have an id
        int k = live[all[i].x], with = live[all[first].x];
        const char *id = p->mods[k].id;
        if (i == first || !strcmp(p->mods[with].id, id)) continue;
        uint32_t j = 0, r = 0, key2 = 0;
        while (j < p->bf->count && p->bf->t[j].name != m.table) j++;
        if (j == p->bf->count) continue;
        const Tab *t = &p->mf[k].t[j];
        while (r < t->rc && key(t, r) != m.key) r++;
        if (r == t->rc) continue;
        for (int again = 1, turn = 1; again; turn++) {   // the first such key no copy of the table has
            char s[200];
            int w = snprintf(s, sizeof s, "row-keys %s %08X %08X %d", id, m.table, m.key, turn);
            key2 = mm3((const uint8_t *)s, (size_t)w);
            again = 0;
            for (uint32_t q = 0; q < p->bf->t[j].rc && !again; q++) again = key(&p->bf->t[j], q) == key2;
            for (int y = 0; y < nlive && !again; y++) {
                const Tab *o = &p->mf[live[y]].t[j];
                for (uint32_t q = 0; q < o->rc && !again; q++) again = ctype(o, 0) == 9 && key(o, q) == key2;
            }
        }
        // the table written again, as its key index holds the old one
        Buf b = {0}, nb = {0};
        Tab c = *t;
        Src *from = malloc(((size_t)t->rc * t->cc + 1) * sizeof *from);
        int ok = from && put(&b, t->p, t->len);
        if (ok) {
            c.p = b.p;
            c.cols = b.p + (t->cols - t->p);
            wr32(b.p + (cell(t, r, 0) - t->p), key2);
            for (uint32_t q = 0; q < t->rc; q++)
                for (uint32_t col = 0; col < t->cc; col++) from[(size_t)q * t->cc + col] = (Src){q, 0};
            const Tab *src[1] = {&c};
            ok = write_table(&nb, &c, src, from, t->rc, t->extra);
        }
        free(from);
        free(b.p);
        if (!ok) {
            free(nb.p);
            goto oom;
        }
        if (!set_table(p, k, j, nb)) goto oom;
        event(ev, CAVEAT, k, "table %08X: its added row (key %08X) gets key %08X: a row %s adds has that key",
              m.table, m.key, key2, p->mods[with].name);
    }
    done = 1;
oom:
    free(all);
    return done;
}

// A row a live mod adds by name, to be looked up by its table and the hash of "<mod id>/<name>".
typedef struct { uint32_t table, hash; int x; const Given *g; } ByWho;

static int by_who(const void *a, const void *b) {
    const ByWho *x = a, *y = b;
    if (x->table != y->table) return x->table < y->table ? -1 : 1;
    if (x->hash != y->hash) return x->hash < y->hash ? -1 : 1;
    if (x->x != y->x) return x->x - y->x;
    return (x->g > y->g) - (x->g < y->g);
}

// A cell of live mod x's "$of" row for the row of live mod to.
typedef struct { int to, x, english; uint32_t table, row, seq; const OfCell *c; } Patch;

static int by_patch(const void *a, const void *b) {
    const Patch *x = a, *y = b;
    if (x->to != y->to) return x->to - y->to;
    if (x->table != y->table) return x->table < y->table ? -1 : 1;
    if (x->row != y->row) return x->row < y->row ? -1 : 1;
    if (x->c->col != y->c->col) return x->c->col < y->c->col ? -1 : 1;
    if (x->english != y->english) return x->english - y->english;   // the one that is used first: not a stand-in,
    if (x->x != y->x) return x->x - y->x;                           // of the higher mod, the later row of its file
    return (x->seq < y->seq) - (x->seq > y->seq);
}

// v[0..n), the patches for one table of live mod k's copy, put in. 0 when out of memory.
static int patch_table(Prep *p, const int *live, int k, const Patch *v, size_t n, Events *ev) {
    uint32_t j = 0;
    while (j < p->bf->count && p->bf->t[j].name != v->table) j++;
    if (j == p->bf->count) return 1;
    const Tab *t = &p->mf[k].t[j];
    Buf b = {0}, nb = {0};
    Tab c = {0};
    Src *from = NULL;
    int ok = 0, rows[MAX_MODS] = {0};   // per patching mod: the rows with a cell of its own
    uint32_t last[MAX_MODS];
    size_t w = 0;   // the patch whose value the cell gets
    if (!put(&b, t->p, t->len)) goto done;   // its strings are last: the new ones go after them
    for (size_t i = 0; i < n; i++) {
        const OfCell *e = v[i].c;
        if (i && v[i].row == v[i - 1].row && e->col == v[i - 1].c->col) {   // a cell an earlier one has set
            const OfCell *u = v[w].c;
            int alike = u->type == e->type && (u->text ? !strcmp(u->text, e->text) : u->val == e->val);
            if (v[w].x != v[i].x && v[w].english == v[i].english && !alike)
                event(ev, PRIORITY, -1, "table %08X %s's row %u column %08X: %s's value, not %s's", v->table,
                      p->mods[k].name, t->base + v[i].row, e->col, p->mods[live[v[w].x]].name,
                      p->mods[live[v[i].x]].name);
            continue;
        }
        w = i;
        uint32_t col = 0;
        while (col < t->cc && cname(t, col) != e->col) col++;
        if (col == t->cc || ctype(t, col) != e->type) {   // a whole copy with columns of its own
            event(ev, LEFT_OUT, live[v[i].x], "table %08X: its value for column %08X of %s's row %u is not used (that "
                  "copy has other columns)", v->table, e->col, p->mods[k].name, t->base + v[i].row);
            continue;
        }
        size_t at = (size_t)(cell(t, v[i].row, col) - t->p);
        if (e->text) {
            size_t off = b.n - t->so;
            if (off > 0xffffffffu) goto done;
            if (!put(&b, e->text, strlen(e->text) + 1)) goto done;
            wr32(b.p + at, (uint32_t)off);
        } else {
            memcpy(b.p + at, &e->val, TSIZE[e->type]);
        }
        if (!rows[v[i].x] || last[v[i].x] != v[i].row) rows[v[i].x]++;   // v is in order of the rows
        last[v[i].x] = v[i].row;
    }
    for (int x = 0; x < MAX_MODS; x++)
        if (rows[x])
            event(ev, PATCHED, live[x], "table %08X: %d row%s of %s", v->table, rows[x], rows[x] == 1 ? "" : "s",
                  p->mods[k].name);
    if (b.n > 0xffffffffu) goto done;
    wr32(b.p + 44, (uint32_t)(b.n - t->so));
    if (!read_table(b.p, (uint32_t)b.n, &c) || !(from = malloc(((size_t)t->rc * t->cc + 1) * sizeof *from))) goto done;
    for (uint32_t r = 0; r < t->rc; r++)
        for (uint32_t col = 0; col < t->cc; col++) from[(size_t)r * t->cc + col] = (Src){r, 0};
    const Tab *src[1] = {&c};
    if (!write_table(&nb, &c, src, from, t->rc, t->extra)) goto done;
    ok = set_table(p, k, j, nb);   // takes nb
    nb = (Buf){0};
done:
    free(from);
    free(c.off);
    free(b.p);
    free(nb.p);
    return ok;
}

// The cells of the mods' "$of" rows put in the copies of the mods that add those rows, so they win over them whatever
// the order of the mods; of two such mods' values for one cell the higher one's is used. English rows standing in for
// another language's leave a row alone that its own mod has in that language, and give way to another mod's in it. A
// row nobody adds is left out with a line. Before the copies are compared and the rows moved to their numbers (a row is
// found by where its own mod's copy has it). 0 out of memory.
#define LOST_SAY 8   // mods whose rows are missing a table's lines name
static int patch_others(Prep *p, const int *live, int nlive, Events *ev) {
    size_t ngiven = 0, nof = 0, np = 0, cap = 0, w = 0;
    int ok = 0;
    for (int x = 0; x < nlive; x++) {
        ngiven += (size_t)p->by_name[live[x]].ngiven;
        nof += (size_t)p->by_name[live[x]].nof;
    }
    if (!nof) return 1;
    ByWho *who = malloc((ngiven + 1) * sizeof *who);
    Patch *v = NULL;
    uint8_t *lost = NULL;   // per "$of" row of a mod: nobody adds the row
    if (!who) return 0;
    for (int x = 0; x < nlive; x++) {
        const ByName *b = &p->by_name[live[x]];
        const char *id = p->mods[live[x]].id;
        for (int i = 0; id && id[0] && i < b->ngiven; i++)
            who[w++] = (ByWho){b->given[i].table, bdat_row_key(id, b->given[i].name, b->given[i].len), x, &b->given[i]};
    }
    qsort(who, w, sizeof *who, by_who);
    for (int x = 0; x < nlive; x++) {
        const ByName *b = &p->by_name[live[x]];
        if (!b->nof) continue;
        free(lost);
        if (!(lost = calloc((size_t)b->nof, 1))) goto done;
        int kept[MAX_MODS] = {0};   // per owner: the rows an English one leaves in the owner's own language
        for (int i = 0; i < b->nof; i++) {
            const OfRow *o = &b->of[i];
            size_t lo = 0, hi = w;
            while (lo < hi) {
                size_t mid = (lo + hi) / 2;
                if (who[mid].table < o->table || (who[mid].table == o->table && who[mid].hash < o->hash)) lo = mid + 1;
                else hi = mid;
            }
            lost[i] = 1;
            for (; lo < w && who[lo].table == o->table && who[lo].hash == o->hash; lo++) {
                const Given *g = who[lo].g;
                if (strcmp(p->mods[live[who[lo].x]].id, o->mod) || strcmp(g->name, o->name)) continue;
                lost[i] = 0;
                if (o->english && !g->english) {
                    kept[who[lo].x]++;
                    continue;
                }
                if (np + o->ncells > cap) {
                    cap = (np + o->ncells) * 2;
                    Patch *q = realloc(v, cap * sizeof *q);
                    if (!q) goto done;
                    v = q;
                }
                for (uint32_t c = 0; c < o->ncells; c++, np++)
                    v[np] = (Patch){who[lo].x, x, o->english, o->table, g->row, (uint32_t)np, &o->cell[c]};
            }
            if (i + 1 < b->nof && b->of[i + 1].table == o->table) continue;
            for (int y = 0; y < nlive; y++) {   // the last row for this table: what became of them
                if (kept[y])
                    event(ev, PATCHED, live[x], "table %08X: %d English row%s not used, as %s has %s in this language",
                          o->table, kept[y], kept[y] == 1 ? "" : "s", p->mods[live[y]].name,
                          kept[y] == 1 ? "it" : "them");
                kept[y] = 0;
            }
            int first = i, said = 0;
            while (first && b->of[first - 1].table == o->table) first--;
            for (int a = first; a <= i; a++) {
                if (!lost[a]) continue;
                int n = 0, here = 0;
                if (said++ == LOST_SAY) {
                    for (int q = a; q <= i; q++) n += lost[q];
                    event(ev, LEFT_OUT, live[x], "table %08X: %d more of its rows for other mods are not used", o->table, n);
                    break;
                }
                for (int q = a; q <= i; q++)
                    if (lost[q] && !strcmp(b->of[q].mod, b->of[a].mod)) {
                        lost[q] = q == a;
                        n++;
                    }
                for (int y = 0; y < nlive && !here; y++)
                    here = p->mods[live[y]].id && !strcmp(p->mods[live[y]].id, b->of[a].mod);
                char more[32] = "";
                if (n > 1) snprintf(more, sizeof more, " and %d more", n - 1);
                event(ev, LEFT_OUT, live[x], "table %08X: its row for \"%s/%s\"%s is not used: %s", o->table,
                      b->of[a].mod, b->of[a].name, more, here ? "no row that mod adds to the table here has that name" :
                      "that mod is off, or nothing of it is used in this file");
            }
        }
    }
    if (np) qsort(v, np, sizeof *v, by_patch);
    for (size_t i = 0, e; i < np; i = e) {
        for (e = i + 1; e < np && v[e].to == v[i].to && v[e].table == v[i].table;) e++;
        if (!patch_table(p, live, live[v[i].to], v + i, e - i, ev)) goto done;
    }
    ok = 1;
done:
    free(lost);
    free(v);
    free(who);
    return ok;
}

// A live mod's change to every table, and what its changes refer to.
typedef struct {
    const File *bf, *mf;
    Pair *const *bkeys;
    const int *bunique, *live;
    const ByName *by_name;
    const Lacks *lacks;   // per mod
    Change **ch;
    Set *refs;
    int oom[MAX_MODS];
} Compare;

static void compare(void *ctx, int x) {
    Compare *c = ctx;
    int k = c->live[x];
    uint32_t count = c->bf->count;
    if (!(c->ch[k] = calloc(count, sizeof *c->ch[k]))) {
        c->oom[x] = 1;
        return;
    }
    for (uint32_t j = 0; j < count; j++)
        if (!classify(&c->bf->t[j], c->bkeys[j], c->bunique[j], &c->mf[k].t[j],
                      c->lacks[k].v && c->lacks[k].v[j].placed, &c->ch[k][j])) {
            c->oom[x] = 1;
            return;
        }
    for (int i = 0; i < c->by_name[k].ngone; i++) {   // the rows it takes away, where that changes something
        const Removed *w = &c->by_name[k].gone[i];
        uint32_t j = 0, r;
        while (j < count && c->bf->t[j].name != w->table) j++;
        if (j == count || c->ch[k][j].kind != CHANGES) continue;
        Change *h = &c->ch[k][j];
        r = w->key && c->bunique[j] ? find_key(c->bkeys[j], c->bf->t[j].rc, w->key) :
            w->row < c->mf[k].t[j].rc ? h->pos[w->row] : NONE;
        if (r == NONE || !h->edited[r]) continue;   // empty already
        if (!h->removed && !(h->removed = calloc(c->bf->t[j].rc + 1, 1))) {
            c->oom[x] = 1;
            return;
        }
        h->removed[r] = 1;
    }
    if (!refs_of(c->bf, &c->mf[k], c->ch[k], &c->refs[k])) c->oom[x] = 1;
}

// Table j of mod k's copy takes away a row that the changes of another mod refer to by its key: merge_table keeps it.
static int removes_wanted(const File *bf, Change *const *ch, const Set *refs, const int *live, int nlive, int k, uint32_t j) {
    const Tab *t = &bf->t[j];
    const uint8_t *gone = ch[k][j].removed;
    for (uint32_t r = 0; gone && ctype(t, 0) == 9 && r < t->rc; r++)
        for (int x = 0; gone[r] && key(t, r) && x < nlive; x++)
            if (live[x] != k && set_has(&refs[live[x]], key(t, r))) return 1;
    return 0;
}

uint8_t *bdat_merge(const BdatInput *base, const BdatInput *mods, int n, size_t *out_n, BdatSummary *sum,
                    BdatNote note, void *ctx, char *why, size_t why_cap) {
    fam_make();
    BdatSummary s = {0};
    s.file_mod = -1;
    Events ev = {note, ctx, &s, mods};
    File bf = {0}, mf[MAX_MODS] = {{0}};
    Buf *bown = NULL;
    int live[MAX_MODS], nlive = 0;
    Change *ch[MAX_MODS] = {0};
    Set refs[MAX_MODS] = {{0}};
    Buf body = {0};
    uint32_t *offs = NULL;
    uint8_t *result = NULL;
    Pair **bkeys = NULL;
    int *bunique = NULL;
    Prep *prep = NULL;
    Added **news = NULL;
    int nnews = 0;
    char r[300];
    if (n < 1 || n > MAX_MODS) {
        snprintf(why, why_cap, "%d mods (1 to %d can be merged)", n, MAX_MODS);
        return NULL;
    }
    if (!read_file(base->data, base->size, &bf, r, sizeof r)) {
        snprintf(why, why_cap, "the game's copy: %s", r);
        return NULL;
    }
    // every mod's file made and read (at the same time when there are threads), then taken in priority order as if
    // one after another: a mod whose copy is used whole ends it, and the mods after it say nothing more
    if (!(prep = calloc(1, sizeof *prep))) goto oom;
    *prep = (Prep){.base = base, .mods = mods, .bf = &bf, .mf = mf};
    each(n, prepare, prep);
    for (int k = 0; k < n; k++) {
        pass_on(&ev, &prep->kept[k]);
        if (prep->kept[k].oom) goto oom;
        if (prep->state[k] == PREP_UNREADABLE) {
            event(&ev, LEFT_OUT, k, "its copy can't be read (%s)", prep->why[k]);
            continue;
        }
        if (prep->state[k] == PREP_SAME_TABLES) {
            live[nlive++] = k;
            continue;
        }
        if (!nlive) {
            // the top mod that can be read has another list of tables: its whole file, the others left out
            for (int x = k + 1; x < n; x++)
                event(&ev, LEFT_OUT, x, "its changes to this file are not used: %s's copy has another list of tables "
                      "and is used whole", mods[k].name);
            s.file_mode = BDAT_FILE_WHOLE;
            s.file_mod = k;
            if (!(result = whole_copy(prep, k, out_n))) snprintf(why, why_cap, "out of memory");
            goto done;
        }
        file_free(&mf[k]);
        event(&ev, LEFT_OUT, k, "its changes to this file are not used: its copy has another list of tables");
    }
    if (!nlive) {
        snprintf(why, why_cap, "no mod's copy can be read");
        goto done;
    }
    // new tables: each name once, the highest mod's (a mod's own names are distinct: apply_json, split_added and
    // move_locals leave a second one out)
    {
        int total = 0;
        for (int x = 0; x < nlive; x++) total += prep->added[live[x]].n;
        if (!(news = malloc((size_t)(total ? total : 1) * sizeof *news))) goto oom;
    }
    for (int x = 0; x < nlive; x++) {
        Adds *a = &prep->added[live[x]];
        Added **order = malloc((size_t)(a->n ? a->n : 1) * sizeof *order);
        if (!order) goto oom;
        for (int i = 0; i < a->n; i++) order[i] = &a->v[i];
        qsort(order, (size_t)a->n, sizeof *order, by_added_name);   // by name, so its lines come in a fixed order
        for (int i = 0; i < a->n; i++) {
            int w = -1;
            for (int q = 0; q < nnews && w < 0; q++)
                if (news[q]->t.name == order[i]->t.name) w = q;
            if (w >= 0) {   // a higher mod's is used; one alike to it loses nothing (the alike lines below)
                if (!same_table(&news[w]->t, &order[i]->t))
                    event(&ev, LEFT_OUT, live[x], "its new table %08X is not used: %s's is", order[i]->t.name,
                          mods[news[w]->mod].name);
            } else {
                news[nnews++] = order[i];
            }
        }
        free(order);
    }
    qsort(news, (size_t)nnews, sizeof *news, by_added_name);
    // a mod with a mod.json's numbers: sites' links joined, spare rows taken, rows put at their ids. Mods without one
    // get the same bytes as before, also when a mod adds a table (the report differs: shared_values' caveats, and
    // found_by_zone's tables give no row-number caveats)
    if (!settle_keys(prep, live, nlive, &ev) || !patch_others(prep, live, nlive, &ev)) goto oom;
    int ided = 0;
    for (int x = 0; x < nlive; x++) ided |= mods[live[x]].nids > 0;
    if (nlive > 1 && !shared_values(&bf, mf, live, nlive, &ev)) goto oom;
    if (ided) {
        if (!(bown = calloc(bf.count, sizeof *bown))) goto oom;
        if (!link_slots(prep, live, nlive, &ev) || !take_slots(prep, live, nlive, &ev) ||
            !place_rows(prep, &bf, bown, live, nlive, &ev))
            goto oom;
    }
    if (nlive == 1) {
        s.file_mode = BDAT_FILE_COPIED;
        s.file_mod = live[0];
        result = nnews || ided ? file_with(&mf[live[0]], news, nnews, out_n) : whole_copy(prep, live[0], out_n);
        if (!result) snprintf(why, why_cap, "out of memory");
        goto done;
    }
    // every mod's change to every table, and what its changes refer to
    bkeys = calloc(bf.count, sizeof *bkeys);
    bunique = calloc(bf.count, sizeof *bunique);
    if (!bkeys || !bunique) goto oom;
    for (uint32_t j = 0; j < bf.count; j++)
        if (ctype(&bf.t[j], 0) == 9 && !(bkeys[j] = sorted_keys(&bf.t[j], &bunique[j]))) goto oom;
    {
        Compare c = {.bf = &bf, .mf = mf, .bkeys = bkeys, .bunique = bunique, .live = live, .by_name = prep->by_name,
                     .lacks = prep->lacks, .ch = ch, .refs = refs};
        each(nlive, compare, &c);
        for (int x = 0; x < nlive; x++)
            if (c.oom[x]) goto oom;
    }
    // and what a table used whole refers to: a change that can't be told row by row, of the top mod that changes the table
    for (uint32_t j = 0; j < bf.count; j++) {
        int x = 0;
        while (x < nlive && ch[live[x]][j].kind == SAME) x++;
        if (x == nlive || ch[live[x]][j].kind != OPAQUE) continue;
        const Tab *t = &mf[live[x]].t[j];
        for (uint32_t c = 1; c < t->cc; c++)
            for (uint32_t r = 0; ctype(t, c) == 9 && r < t->rc; r++)
                if (!set_add(&refs[live[x]], rd32(cell(t, r, c)))) goto oom;
    }
    for (int i = 0; i < nnews; i++)   // and what the new tables refer to
        for (uint32_t r = 0; r < news[i]->t.rc; r++)
            for (uint32_t c = 1; c < news[i]->t.cc; c++)
                if (ctype(&news[i]->t, c) == 9 && !set_add(&refs[news[i]->mod], rd32(cell(&news[i]->t, r, c)))) goto oom;
    // changed tables a higher mod has alike: all of them, the mod adds nothing; some, partly alike
    // (docs/bdat-merge.md, "The report")
    for (int x = 1; x < nlive; x++) {
        int k = live[x], changed = 0, alike = 0, used[MAX_MODS] = {0};
        for (int i = 0; i < prep->added[k].n; i++) {   // its new tables: its own used, or alike to a higher mod's
            const Added *e = &prep->added[k].v[i];
            int w = 0;
            while (w < nnews && news[w]->t.name != e->t.name) w++;
            if (w == nnews) continue;
            if (news[w] == e) {
                changed++;
            } else if (same_table(&news[w]->t, &e->t)) {
                changed++;
                alike++;
                for (int y = 0; y < x; y++)
                    if (live[y] == news[w]->mod) used[y] = 1;
            }
        }
        for (uint32_t j = 0; j < bf.count; j++) {
            if (ch[k][j].kind == SAME) continue;
            changed++;
            int h = -1;
            for (int y = 0; h < 0 && y < x; y++)
                if (same_table(&mf[live[y]].t[j], &mf[k].t[j])) h = y;
            if (h >= 0) {
                alike++;
                used[h] = 1;
            }
        }
        if (!alike) continue;
        char who[400];
        size_t w = 0;
        who[0] = 0;
        for (int y = 0; y < x; y++)
            if (used[y] && w < sizeof who)
                w += (size_t)snprintf(who + w, sizeof who - w, "%s%s", w ? ", " : "", mods[live[y]].name);
        if (alike == changed) event(&ev, ADDS_NOTHING, k, "every table it changes is the same in %s", who);
        else event(&ev, PARTLY_ALIKE, k, "%d of the %d tables it changes %s the same in %s", alike, changed,
                   alike == 1 ? "is" : "are", who);
    }
    s.file_mode = BDAT_FILE_MERGED;
    uint32_t count = bf.count + (uint32_t)nnews;
    if (!(offs = malloc(count * sizeof *offs))) goto oom;
    for (uint32_t j = 0; j < bf.count; j++) {
        const Tab *b = &bf.t[j];
        int touch[MAX_MODS], nt = 0;
        for (int x = 0; x < nlive; x++)
            if (ch[live[x]][j].kind != SAME) touch[nt++] = live[x];
        offs[j] = (uint32_t)body.n;
        const Tab *copy = NULL;
        if (!nt) copy = b;
        else if (nt == 1 && !removes_wanted(&bf, ch, refs, live, nlive, touch[0], j)) copy = &mf[touch[0]].t[j];
        else if (ch[touch[0]][j].kind == OPAQUE) {
            copy = &mf[touch[0]].t[j];
            for (int x = 1; x < nt; x++)
                event(&ev, LEFT_OUT, touch[x], "table %08X: its changes are not used; %s's whole table is (%s)",
                      b->name, mods[touch[0]].name, ch[touch[0]][j].reason);
            s.tables_whole++;
        }
        if (nt) s.tables_changed++;
        if (!copy) {
            int P[MAX_MODS], np = 0;
            for (int x = 0; x < nt; x++) {
                if (ch[touch[x]][j].kind == OPAQUE)
                    event(&ev, LEFT_OUT, touch[x], "table %08X: its change is not used (%s, and %s changes the table "
                          "too)", b->name, ch[touch[x]][j].reason, mods[touch[0]].name);
                else P[np++] = touch[x];
            }
            if (np == 1 && !removes_wanted(&bf, ch, refs, live, nlive, P[0], j)) {
                copy = &mf[P[0]].t[j];
            } else {
                Job job = {.b = b, .refs = refs, .n = n, .ev = &ev};
                for (int k = 0; k < n; k++) {
                    job.m[k] = mf[k].t ? &mf[k].t[j] : NULL;
                    job.ch[k] = ch[k] ? &ch[k][j] : NULL;
                }
                if (!merge_table(&job, P, np, &body, why, why_cap)) goto done;
                s.tables_merged++;
                continue;
            }
        }
        if (!put(&body, copy->p, copy->len) || !put(&body, NULL, (4 - (body.n & 3)) & 3)) goto oom;   // tables 4-aligned
    }
    for (int i = 0; i < nnews; i++) {   // the new tables, by name
        offs[bf.count + (uint32_t)i] = (uint32_t)body.n;
        if (!put(&body, news[i]->t.p, news[i]->t.len) || !put(&body, NULL, (4 - (body.n & 3)) & 3)) goto oom;
    }
    size_t head = 16 + 4 * (size_t)count, total = head + body.n;
    if (total > 0xffffffffu || !(result = malloc(total))) {
        snprintf(why, why_cap, "the merged file is too big");
        goto done;
    }
    memcpy(result, "BDAT", 4);
    wr32(result + 4, 0x01001004);
    wr32(result + 8, count);
    wr32(result + 12, (uint32_t)total);
    for (uint32_t j = 0; j < count; j++) wr32(result + 16 + 4 * j, (uint32_t)(head + offs[j]));
    memcpy(result + head, body.p, body.n);
    *out_n = total;
    goto done;
oom:
    snprintf(why, why_cap, "out of memory");
done:
    if (bkeys)
        for (uint32_t j = 0; j < bf.count; j++) free(bkeys[j]);
    free(bkeys);
    free(bunique);
    for (int k = 0; k < n; k++) {
        if (ch[k])
            for (uint32_t j = 0; j < bf.count; j++) change_free(&ch[k][j]);
        free(ch[k]);
        free(refs[k].v);
        file_free(&mf[k]);
        if (prep) {
            free(prep->kept[k].lines.p);
            for (uint32_t j = 0; prep->tabs[k] && j < prep->ntabs[k]; j++) free(prep->tabs[k][j].p);
            free(prep->tabs[k]);
            adds_free(&prep->added[k]);
            free(prep->named[k].v);
            free(prep->keys[k].v);
            by_name_free(&prep->by_name[k]);
            lacks_free(&prep->lacks[k]);
        }
    }
    free(prep);
    free(news);
    if (bown)
        for (uint32_t j = 0; j < bf.count; j++) free(bown[j].p);
    free(bown);
    file_free(&bf);
    free(offs);
    free(body.p);
    if (sum) *sum = s;
    return result;
}

// ---- what a mod with a mod.json may not number (runtime/mod_strict.c; docs/mod-ids.md, "Only names for what a mod adds")

// Columns that hold a region id, by name, in any table. The game's own cells there hold regions 0 to 23 and the story
// versions of its zones (80, 90, 100), so another number from 24 to 255 is a region a mod adds.
static const uint32_t STRICT_REGION_COLS[] = {
    H_ZONE, H_ZONE_ID,
    0x8C44DF98u,   // zoneID
    0x554A58C8u,   // zone_id
};
// Columns that hold a flag's number, by name, in any table. The list, not the cells' size, says what is a flag: a
// price or a damage value of 50000 is in the mods' flag range too. Made from the names of the columns of the game's
// tables (the program holds them as text; a column is known by its name's hash): every integer column named after a
// flag, less those that hold something else: a quest's on/off state (Q_FLG_MIN, Q_FLG_MAX) and how far the story is
// (S_FLG, S_FLG_MIN, S_FLG_MAX, the last 65535 for "no limit"). No cell of the game's in any of them is in the mods' range.
static const uint32_t STRICT_FLAG_COLS[] = {
    0xBC943D14u,   // flg
    0x0DEC588Cu,   // flag
    0xD5700453u,   // Flag
    0x11CD08CDu,   // flg_open
    0x6F650425u,   // active_flag
    0x37D8EDFFu,   // flg_evt_stat
    0x4BA8217Du,   // prc_get_flg
    0x507E912Bu,   // RefFlag1
    0x60B6E85Au,   // RefFlag2
    0x4AB4AB0Fu,   // RefFlag3
    0x24BD64B4u,   // ClearCheckflg
    0xE4FB9C1Du,   // ArrivalCheckflg
    0xB58438C2u,   // count_flg
    0xEEBD0E95u,   // UnlockFlag
    0x80AF3CAFu,   // flagname
};
#define STRICT_STORY 0x22C7CCA1u          // a table whose "flag" is how far the story is too
#define STRICT_CLEAR_FLAGS 0xDD32511Du   // SYS_ClearRewriteFlags, whose flag_index (REWARD_COL) is a flag
#define ENEMIES 0x674672B0u       // CHR_EnList
#define ENEMY_BOOK 0xEA868BA5u    // BTL_EnBook
#define PLACE_NAMES 0xF05B0D47u   // the place names, in the text file
#define ENEMY_NAMES 0x23786F1Bu   // the enemies' names, in the text file
// Columns a mod's added rows are often named by, besides ROW_REFS: [2] of table [1] holds a row id of table [0], which
// is in the text file when [3] is 1.
static const uint32_t STRICT_REFS[][4] = {
    {PLACE_NAMES, FIELD_NAMES, 0xDBAF43F0u, 1},    // FLD_FieldNameList.name
    {PLACE_NAMES, ZONE_CONVERT, 0xDBAF43F0u, 1},   // MNU_ZoneNameConvert.name
    {ENEMY_NAMES, ENEMIES, 0x25EFA387u, 1},        // CHR_EnList.Name
    {ENEMY_BOOK, ENEMIES, 0xE2C06784u, 0},         // CHR_EnList.BookID
    {ENEMIES, ENEMY_BOOK, 0x6AD989F7u, 0},         // the enemies of an Enemy Index entry
    {ENEMIES, ENEMY_BOOK, 0xBEF6C870u, 0},
};

typedef struct {
    BdatGameFile game;
    void *ctx;
    const char *id;     // the mod's id ("": not known, and its rows' keys are not looked at)
    char key[3][128];   // the data table files read for this check and their tables (f[i].t NULL: not readable)
    File f[3];
    int n;
    char *why;
    size_t cap;
} Strict;

// Table name of the game's data table file key, or NULL (no such table, or the game's file can't be read now).
static const Tab *game_table(Strict *s, const char *key, uint32_t name) {
    int i = 0;
    while (i < s->n && strcmp(s->key[i], key)) i++;
    if (i == s->n) {
        if (i == 3 || strlen(key) >= sizeof s->key[0]) return NULL;
        size_t n = 0;
        char r[300];
        const uint8_t *b = s->game ? s->game(s->ctx, key, &n) : NULL;
        strcpy(s->key[s->n++], key);
        if (!b || !read_file(b, n, &s->f[i], r, sizeof r)) s->f[i] = (File){0};
    }
    for (uint32_t j = 0; s->f[i].t && j < s->f[i].count; j++)
        if (s->f[i].t[j].name == name) return &s->f[i].t[j];
    return NULL;
}

// A table named after a region by number, SEG_TerminalZone24 and its like (the last of REGION_TABLES, the region sets',
// is set_table_name's): its template, or NULL.
static const char *numbered_table(uint32_t name) {
    for (size_t t = 0; t + 1 < NUM_OF(REGION_TABLES); t++)
        for (uint32_t id = 24; id <= 255; id++)
            if (bdat_region_is_new(id) && name_with(REGION_TABLES[t], id) == name) return REGION_TABLES[t];
    return NULL;
}
// FLD_RegionSet<id>, which numbers a region's set: a set is named in mod.json, its files in gimmick/@<set>/.
#define STRICT_SET_TABLE "a region set by number (FLD_RegionSet); " BDAT_STRICT_SET_FIX
// A set's item list by its number (Litemlist20005): a set's number is one a mod picked or was handed (MOD_SET_FIRST to
// MOD_SET_LAST), which another start or mod may give another set. Told by the spelled name (not by its hash).
static int set_list_by_number(const char *s, size_t n) {
    if (n != 14 || memcmp(s, "Litemlist", 9)) return 0;
    uint32_t v = 0;
    for (size_t i = 9; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return 0;
        v = v * 10 + (uint32_t)(s[i] - '0');
    }
    return v >= MOD_SET_FIRST && v <= MOD_SET_LAST;
}
static int set_table_name(uint32_t name) {
    for (uint32_t id = 0; id <= 255; id++)
        if (name_with(REGION_TABLES[NUM_OF(REGION_TABLES) - 1], id) == name) return 1;
    return 0;
}

// What column col of table name holds, for the check: a number from lo to hi (what, as a message says it) is one only a
// thing a mod adds has (region: but for the story versions' numbers), and kind is what to name it by; where cond is
// set, only in rows whose column cond holds is. what NULL: nothing looked for.
typedef struct { const char *what, *kind; int64_t lo, hi; uint32_t cond, is; int region; } StrictCol;
static StrictCol strict_col(Strict *s, uint32_t table, uint32_t col) {
    if (in_list(STRICT_REGION_COLS, NUM_OF(STRICT_REGION_COLS), col))
        return (StrictCol){.what = "region", .kind = "region", .hi = 255, .region = 1};
    if (site_col(table, col)) return (StrictCol){.what = "FrontierNav site", .kind = "site", .lo = BDAT_SITE_NEW, .hi = 255};
    if (table == REWARD_TABLE && col == REWARD_COL)
        return (StrictCol){.what = "reward", .kind = "reward", .lo = BDAT_REWARD_NEW, .hi = 0xFFFF};
    if ((in_list(STRICT_FLAG_COLS, NUM_OF(STRICT_FLAG_COLS), col) && table != STRICT_STORY) ||
        (table == STRICT_CLEAR_FLAGS && col == REWARD_COL))
        return (StrictCol){.what = "flag", .kind = "flag", .lo = BDAT_FLAG_NEW, .hi = BDAT_FLAG_NONE - 1};
    StrictCol k = {.what = "added row", .kind = "row", .hi = 0xFFFFFFFFll};
    uint32_t to = 0;
    int text = 0;
    for (size_t i = 0; i < NUM_OF(ROW_REFS) && !to; i++)
        if (ROW_REFS[i][2] == col && table_is(ROW_REFS[i][1], table))
            to = ROW_REFS[i][0], k.cond = ROW_REFS[i][3], k.is = ROW_REFS[i][4];
    for (size_t i = 0; i < NUM_OF(STRICT_REFS) && !to; i++)
        if (STRICT_REFS[i][2] == col && STRICT_REFS[i][1] == table) to = STRICT_REFS[i][0], text = (int)STRICT_REFS[i][3];
    const Tab *t = to ? game_table(s, text ? "bdat/us/common_ms.bdat" : "bdat/common.bdat", to) : NULL;
    if (!t) return (StrictCol){0};
    k.lo = (int64_t)t->base + t->rc;
    return k;
}

// Whether number v of such a column (as the author calls it: cn, n bytes) is one: 1 with the line in s->why.
// cell_of(cells, column): another cell of the same row (NONE: it has none).
typedef uint32_t (*StrictCell)(const void *row, uint32_t col);
static int strict_number(Strict *s, const StrictCol *k, const char *cn, int n, int64_t v, uint32_t row,
                         StrictCell cell_of, const void *cells) {
    if (!k->what || v <= 0 || v < k->lo || v > k->hi) return 0;   // 0 is "none" in every one of these columns
    if (k->region && !bdat_region_is_new(v)) return 0;
    if (k->cond && cell_of(cells, k->cond) != k->is) return 0;
    snprintf(s->why, s->cap, "row %u, %.*s: %s %lld by number; write \"@%s:<name>\"", row, n > 60 ? 60 : n, cn, k->what,
             (long long)v, k->kind);
    return 1;
}

static uint32_t json_cell_of(const void *row, uint32_t col) {
    const JNode *o = row;
    for (size_t i = 0; i < o->len; i++)
        if (hashname(o->keys[i], o->klen[i]) == col && o->items[i]->type == J_NUM && o->items[i]->isint == 1)
            return (uint32_t)o->items[i]->i;
    return NONE;
}
typedef struct { const Tab *t; uint32_t r; } StrictRow;
static uint32_t tab_cell_of(const void *row, uint32_t col) {
    const StrictRow *x = row;
    uint32_t c = col_of(x->t, col);
    return c == NONE || !int_type(ctype(x->t, c)) ? NONE : (uint32_t)ival(x->t, x->r, c);
}

// A new location's label is made of a name, "@label:<name>" (docs/mod-ids.md, "Labels of new locations"): one written
// by hand may be another mod's too.
#define STRICT_LABEL "a new location with its label written by hand"
#define STRICT_LABEL_FIX "write \"@label:<name>\" and declare the row of that name in mod.json's \"rows\""
#define STRICT_ROW_FIX                                                                                                 \
    "give the row \"$name\": \"<name>\" and \"@label:<name>\" as its name, leave its key out, and declare that name " \
    "in mod.json's \"rows\""

// 1 when the location table of the game's table file file has a row with key k, 0 when not, -1 when it can't be told
// now.
static int game_location(Strict *s, const char *file, uint32_t k) {
    const Tab *g = game_table(s, file, BDAT_LOCATIONS);
    if (!g) return -1;
    for (uint32_t i = 0; i < g->rc; i++)
        if (key(g, i) == k) return 1;
    return 0;
}

// Row r of a table of only some rows put on the location table (FLD_Location) of the game's table file file: 1 with
// the line in s->why when it adds a location with a label written by hand. A row with "$id" edits a location; one with
// "$name" is new; one with neither is new when the game's table has no row with its key (the game's file is read).
static int strict_location(Strict *s, const char *file, const JNode *row, size_t r) {
    const JNode *kv = NULL, *nv = NULL;
    uint32_t id_col = hashname("ID", 2);
    if (jget(row, "$id", 3) || jget(row, "$of", 3)) return 0;   // no new row: the merge checks an "$of" row's cells
    for (size_t i = 0; i < row->len; i++) {
        uint32_t h = hashname(row->keys[i], row->klen[i]);
        if (h == id_col) kv = row->items[i];
        else if (h == H_NAME) nv = row->items[i];
    }
    if (!kv && nv && nv->type == J_STR && nv->len) kv = nv;   // its key is made of its label (row_key)
    const JNode *hand = kv && !is_label(kv) ? kv : nv && !is_label(nv) ? nv : NULL;
    if (!hand) return 0;
    if (!jget(row, "$name", 5)) {   // found by its key: a game location's is an edit
        if (!kv) return 0;   // no key: the merge leaves it out
        // a key of "@label:" with a name by hand is a new location too (the merge wants the two the same)
        if (hand == kv) {
            uint32_t k;
            if (kv->type == J_STR) k = hashname(kv->s, kv->len);
            else if (kv->type == J_NUM && kv->isint == 1 && kv->i >= 0 && kv->i <= 0xFFFFFFFFll) k = (uint32_t)kv->i;
            else return 0;   // the merge leaves it out
            if (game_location(s, file, k)) return 0;   // the game's location, or can't be told now
        }
    }
    if (hand->type == J_STR) {
        char shown[41];   // printable ASCII, other bytes as '?', at most 40
        size_t n = hand->len > 40 ? 40 : hand->len;
        for (size_t i = 0; i < n; i++) shown[i] = hand->s[i] >= 0x20 && hand->s[i] < 0x7F ? hand->s[i] : '?';
        shown[n] = 0;
        snprintf(s->why, s->cap, "row %zu: " STRICT_LABEL " (\"%s\"); " STRICT_ROW_FIX, r, shown);
    } else
        snprintf(s->why, s->cap, "row %zu: " STRICT_LABEL "; " STRICT_ROW_FIX, r);
    return 1;
}

// The first column of the game's tables, the rows' key: "ID", or this one, whose name is not known, in 154 of the 858
// tables (common.bdat and the English text). No table has another column by either name.
#define KEY_COL 0xDBEA0DF4u    // "ID"
#define KEY_COL2 0x8C7DD24Du

// What a row of a table of the game's is told by, for strict_key: the table's keys in order, looked up once per file.
typedef struct {
    const char *file;         // the game's data table file
    uint32_t name, spelled;   // the table's name; the one its file's name spells, when its 8 hex digits are a name too
    const Tab *t;
    Pair *keys;
    int looked, unique;
    const JNode *rows;        // the file's
    Pair *labels;             // the hashes of its rows' labels in order, in a table of labels: made when first needed
    uint32_t nlabels;
} StrictKeys;

static const Tab *strict_keys(Strict *s, StrictKeys *k) {
    if (!k->looked++) {
        if (!(k->t = game_table(s, k->file, k->name))) k->t = game_table(s, k->file, k->spelled);
        if (k->t && (ctype(k->t, 0) != 9 || !(k->keys = sorted_keys(k->t, &k->unique)))) k->t = NULL;
    }
    return k->t;
}

// Whether other rows point at the rows of table, so a mod's row there needs a number: "$name", not "$key".
static int pointed_at(uint32_t table) {
    for (size_t i = 0; i < NUM_OF(ROW_REFS); i++)
        if (ROW_REFS[i][0] == table) return 1;
    for (size_t i = 0; i < NUM_OF(STRICT_REFS); i++)
        if (STRICT_REFS[i][0] == table) return 1;
    return table == FIELD_NAMES || table == VEIN || table == LOC_MENU;   // the last: its rows go with the locations'
}

// Row r of a table of only some rows put on the game's table in t: 1 with the line in s->why when it adds a row with a
// key written by hand, which another mod may pick too. A key is fine that starts with the mod's own id and '/' (the one
// made of a name), that is the hash of a text of the row (a label) or of the label of another row of the file (that
// row, edited), that a row of the game's has (an edit), or in a table found by its key (KEY_TABLES) or whose keys
// repeat (they tell no rows apart there). A row the mod's own whole copy of the file gives another key is not known
// here. The game's file is read only when the row alone doesn't settle it, so never for a mod that writes names.
static int strict_key(Strict *s, StrictKeys *t, const JNode *row, size_t r) {
    if (!s->id[0] || jget(row, "$id", 3) || jget(row, "$of", 3) || in_list(KEY_TABLES, NUM_OF(KEY_TABLES), t->name))
        return 0;
    const JNode *kv = cell_of(row, KEY_COL);
    uint32_t col = KEY_COL, k, by = found_by(t->name, NULL);
    if (!kv) kv = cell_of(row, col = KEY_COL2);
    if (!kv) return 0;
    size_t idn = strlen(s->id);
    if (kv->type == J_STR) {
        if (kv->len > idn + 1 && !memcmp(kv->s, s->id, idn) && kv->s[idn] == '/') return 0;
        k = hashname(kv->s, kv->len);
    } else if (kv->type == J_NUM && kv->isint == 1 && kv->i >= 0 && kv->i <= 0xFFFFFFFFll) {
        k = (uint32_t)kv->i;
    } else {
        return 0;   // the merge leaves it out
    }
    const JNode *l = by ? cell_of(row, by) : NULL;
    if (l && l->type == J_STR && l->len && hashname(l->s, l->len) == k) return 0;
    const Tab *g = strict_keys(s, t);
    if (!g || !t->unique || cname(g, 0) != col || find_key(t->keys, g->rc, k) != NONE) return 0;
    for (size_t i = 0; i < row->len; i++) {
        const JNode *v = row->items[i];
        if (v->type != J_STR || !v->len || row->keys[i][0] == '$' || hashname(v->s, v->len) != k) continue;
        uint32_t h = hashname(row->keys[i], row->klen[i]), c = col_of(g, h);
        if (c != NONE && c && IS_STR(ctype(g, c)) && cell_of(row, h) == v) return 0;   // of a column given twice, the last
    }
    if (by && !t->labels) {   // in order, not a Set: a file can write labels whose hashes all meet in one
        if (!(t->labels = malloc(t->rows->len * sizeof *t->labels))) return 0;
        for (size_t i = 0; i < t->rows->len; i++) {
            const JNode *v = t->rows->items[i]->type == J_OBJ ? cell_of(t->rows->items[i], by) : NULL;
            if (v && v->type == J_STR && v->len) t->labels[t->nlabels++] = (Pair){hashname(v->s, v->len), 0};
        }
        qsort(t->labels, t->nlabels, sizeof *t->labels, by_pair);
    }
    if (by && find_key(t->labels, t->nlabels, k) != NONE) return 0;
    char shown[41] = "", of[128] = "";   // shown: printable ASCII, other bytes as '?', at most 40
    size_t n = kv->type != J_STR ? 0 : kv->len > 40 ? 40 : kv->len, idl = 0;
    int as_is = n && n == kv->len;
    for (size_t i = 0; i < n; i++) {
        int ok = kv->s[i] >= 0x20 && kv->s[i] < 0x7F && kv->s[i] != '"' && kv->s[i] != '\\';
        shown[i] = kv->s[i] >= 0x20 && kv->s[i] < 0x7F ? kv->s[i] : '?';
        as_is &= ok;
    }
    if (kv->type != J_STR) snprintf(shown, sizeof shown, "%u", k);
    while (idl < n && strchr("abcdefghijklmnopqrstuvwxyz0123456789._-", shown[idl])) idl++;
    // it reads as the key of a row of another mod's
    if (as_is && shown[0] >= 'a' && shown[0] <= 'z' && idl + 1 < n && shown[idl] == '/')
        snprintf(of, sizeof of, ", or \"$of\": \"%s\" for a row the mod %.*s adds", shown, (int)idl, shown);
    int w = snprintf(s->why, s->cap, "row %zu: a key written by hand (\"%s\"); ", r, shown);
    if (w < 0 || (size_t)w >= s->cap) return 1;
    char *to = s->why + w;
    size_t cap = s->cap - (size_t)w;
    const char *label = by == H_NAME ? "name" : "unionID";
    if (jget(row, "$name", 5) && !by) snprintf(to, cap, "leave it out, it is made of the row's \"$name\"");
    else if (by && l && (l->type != J_STR || l->len))
        snprintf(to, cap, "leave it out, it is made of the row's %s%s", label, of);
    else if (by) snprintf(to, cap, "give the row its \"%s\" instead, the key is made of it%s", label, of);
    else snprintf(to, cap, "write \"%s\": \"<name>\" instead%s", pointed_at(t->name) ? "$name" : "$key", of);
    return 1;
}

// A mod's JSON table (stem: its file name without .json) of the game's file key.
static int strict_json_table(Strict *s, const char *key, const char *stem, const JNode *root, StrictKeys *keys) {
    *keys = (StrictKeys){0};
    const JNode *patch = jget(root, "patch", 5), *rows = jget(root, "rows", 4), *tn = jget(root, "table", 5);
    if (!rows || rows->type != J_ARR || (tn && tn->type != J_STR)) return 0;   // the merge leaves it out
    int only_some = patch && patch->type == J_TRUE, own = 0;
    uint32_t name;
    const char *at = tn ? memchr(tn->s, '@', tn->len) : NULL;
    if (at) {   // named after a region of its own: any region's number stands for it in the families' names
        char b[128];
        int w = snprintf(b, sizeof b, "%.*s24", (int)(at - tn->s > 100 ? 100 : at - tn->s), tn->s);
        name = hashname(b, (size_t)w);
        own = 1;
    } else {
        name = tn ? hashname(tn->s, tn->len) : hashname(stem, strlen(stem));
        const char *region = tn ? numbered_table(name) : NULL;
        if (tn ? set_list_by_number(tn->s, tn->len) : set_list_by_number(stem, strlen(stem))) {
            snprintf(s->why, s->cap,
                     "its table is named by a region set's number; write \"table\": \"Litemlist@set:<name>\"");
            return 1;
        }
        if (region) {
            snprintf(s->why, s->cap, "its table is named by a region's number; write \"table\": \"%s@region:<name>\"", region);
            return 1;
        }
    }
    const Tab *g = NULL;   // the game's table, looked for only where a row says its number
    uint32_t hex, spelled = name;
    int hex8 = stem_hash(stem, &hex) && !tn, numbers = 0;
    if (hex8) name = hex;   // 8 hex digits are a table's hash (table_of), unless the game has none by it
    if (set_table_name(name) || set_table_name(spelled)) {   // the game has no such table
        snprintf(s->why, s->cap, STRICT_SET_TABLE);
        return 1;
    }
    *keys = (StrictKeys){.file = key, .name = name, .spelled = spelled, .rows = rows};
    // a table of only some rows with a "table" or a "schema" is the merge's to leave out
    int keyed = only_some && !tn && !jget(root, "schema", 6) && name != BDAT_LOCATIONS;
    for (size_t r = 0; r < rows->len && !numbers; r++) numbers = jget(rows->items[r], "$id", 3) != NULL;
    if (numbers && !own) {
        g = game_table(s, key, name);
        if (!g && hex8 && (g = game_table(s, key, spelled))) name = spelled;
        own = !g && tn && s->f[0].t;   // a name the game's file doesn't have: a new table
    }
    if (numbers && own) {
        snprintf(s->why, s->cap, "its rows are numbered (\"$id\"); leave \"$id\" out and give each row others point at a "
                 "\"$name\"");
        return 1;
    }
    for (size_t r = 0; r < rows->len; r++) {
        const JNode *row = rows->items[r], *id = jget(row, "$id", 3);
        if (!row || row->type != J_OBJ) return 0;
        if (g && id && id->type == J_NUM && id->isint == 1 && id->i >= (int64_t)g->base + g->rc) {
            snprintf(s->why, s->cap, only_some ? "adds row %lld by number; give the row a \"$name\" instead of \"$id\"" :
                     "adds row %lld by number; add rows with \"patch\": true and \"$name\"", (long long)id->i);
            return 1;
        }
        if (only_some && name == BDAT_LOCATIONS && strict_location(s, key, row, r)) return 1;
        for (size_t i = 0; i < row->len; i++) {
            const JNode *v = row->items[i];
            if (v->type != J_NUM || v->isint != 1 || v->i <= 0 || row->keys[i][0] == '$') continue;
            StrictCol k = strict_col(s, name, hashname(row->keys[i], row->klen[i]));
            if (strict_number(s, &k, row->keys[i], (int)row->klen[i], v->i,
                              id && id->isint == 1 ? (uint32_t)id->i : (uint32_t)r, json_cell_of, row))
                return 1;
        }
        if (keyed && strict_key(s, keys, row, r)) return 1;
    }
    return 0;
}

// A mod's whole copy of the game's file key.
static int strict_whole_file(Strict *s, const char *key, const uint8_t *data, size_t size) {
    File f;
    char r[300];
    if (!read_file(data, size, &f, r, sizeof r)) return 0;   // the merge leaves it out
    int bad = 0;
    for (uint32_t j = 0; j < f.count && !bad; j++)
        if (set_table_name(f.t[j].name)) {   // by its name alone: the game has no such table
            snprintf(s->why, s->cap, STRICT_SET_TABLE " (a whole copy)");
            bad = 1;
        }
    for (uint32_t j = 0; j < f.count && !bad; j++) {
        const Tab *t = &f.t[j], *g = game_table(s, key, t->name);
        if (!s->f[0].t) break;   // the game's file can't be read: nothing to tell its rows by
        if (!g) {
            snprintf(s->why, s->cap, "adds table %08X in a whole copy; ship the table as JSON", t->name);
            bad = 1;
        } else if ((uint64_t)t->base + t->rc > (uint64_t)g->base + g->rc) {
            snprintf(s->why, s->cap, "adds row %u of table %08X by number; add rows as JSON, with \"patch\": true and "
                     "\"$name\"", g->base + g->rc, t->name);
            bad = 1;
        }
        for (uint32_t c = 0; c < t->cc && !bad; c++) {
            if (!int_type(ctype(t, c)) || TSIZE[ctype(t, c)] == 0) continue;
            StrictCol k = strict_col(s, t->name, cname(t, c));
            if (!k.what) continue;
            char cn[12];
            snprintf(cn, sizeof cn, "<%08X>", cname(t, c));
            for (uint32_t i = 0; i < t->rc && !bad; i++) {
                StrictRow x = {t, i};
                bad = strict_number(s, &k, cn, 10, ival(t, i, c), t->base + i, tab_cell_of, &x);
            }
            if (bad) {
                size_t w = strlen(s->why);
                snprintf(s->why + w, s->cap - w, " (table %08X)", t->name);
            }
        }
    }
    file_free(&f);
    return bad;
}



// Records of a location file (gimmick/<zone or @set>/arrangement_locationdata/<any>.json): 1 with the line in s->why
// for a label written by hand that is no location of the game's, which makes a new location: one the game's file for
// the zone has is fine, and so is one the game's location table has (a box in another zone or a set for a location of
// the game's). A region set's file is the mod's own (the game has none); a zone's is read from the game.
static int strict_location_records(Strict *s, const char *key, const JNode *root) {
    const JNode *list = jget(root, "records", 7);
    const char *dir = strstr(key, "/arrangement_locationdata/");
    const uint8_t *game = NULL;
    size_t n = 0;
    int asked = 0;
    for (size_t i = 0; list && list->type == J_ARR && i < list->len; i++) {
        const JNode *l = jget(list->items[i], "label", 5);
        if (!l || l->type != J_STR || !l->len || l->len > 16 || memchr(l->s, 0, l->len) || is_label(l)) continue;
        char label[17];
        memcpy(label, l->s, l->len);
        label[l->len] = 0;
        if (key[8] != '@') {   // a zone of the game's: its labels are fine
            if (!asked++) {
                char gkey[300];
                if (snprintf(gkey, sizeof gkey, "%.*s/arrangement_locationdata.gimk", (int)(dir - key), key) <
                    (int)sizeof gkey)
                    game = s->game ? s->game(s->ctx, gkey, &n) : NULL;
            }
            if (!game) return 0;   // can't be told now
            // the game's label, or a file this can't read
            if (n && bdat_gimk_has_label(game, n, label) != 0) continue;
        }
        if (game_location(s, "bdat/common.bdat", hashname(label, strlen(label)))) continue;   // or can't be told now
        snprintf(s->why, s->cap, "record %zu: " STRICT_LABEL " (\"%s\"); " STRICT_LABEL_FIX, i + 1, label);
        return 1;
    }
    return 0;
}

int bdat_strict_file(const char *key, const uint8_t *data, size_t size, const char *id, BdatGameFile game, void *ctx,
                     char *why, size_t cap) {
    fam_make();
    Strict s = {.game = game, .ctx = ctx, .id = id ? id : "", .why = why, .cap = cap};
    size_t kl = strlen(key);
    int bad = 0, json = kl > 5 && !strcmp(key + kl - 5, ".json");
    if (!json) {
        bad = strict_whole_file(&s, key, data, size);
    } else if (size <= BDAT_PAINT_MAX && utf8_ok(data, size)) {   // a paint file past it isn't used (bdat_raster_paint)
        Arena arena = {0};
        JParse jp = {(const char *)data, (const char *)data + size, 0, 0, &arena};
        const JNode *root = jvalue(&jp), *list;
        if (!root || root->type != J_OBJ) {
            bad = 0;   // the merge leaves it out
        } else if (!strncmp(key, "bdat/", 5)) {
            const char *slash = strrchr(key, '/');   // bdat/common/<table>.json: a table of bdat/common.bdat
            char file[1024], stem[1024];
            if (slash - key + 6 < (int)sizeof file && kl - (size_t)(slash - key) - 5 < sizeof stem) {
                snprintf(file, sizeof file, "%.*s.bdat", (int)(slash - key), key);
                snprintf(stem, sizeof stem, "%.*s", (int)(key + kl - 5 - slash - 1), slash + 1);
                StrictKeys keys;
                bad = strict_json_table(&s, file, stem, root, &keys);
                free(keys.keys);
                free(keys.labels);
            }
        } else if (!strncmp(key, "gimmick/", 8) && strstr(key, "/arrangement_locationdata/")) {
            bad = strict_location_records(&s, key, root);
        } else if (!strncmp(key, "gimmick/", 8)) {   // spawn groups: an enemy row past the game's
            list = jget(root, "groups", 6);
            for (size_t i = 0; list && list->type == J_ARR && i < list->len && !bad; i++) {
                const JNode *en = jget(list->items[i], "enemies", 7);
                for (size_t e = 0; en && en->type == J_ARR && e < en->len && !bad; e++) {
                    const JNode *p = en->items[e], *v = p->type == J_ARR && p->len ? p->items[0] : NULL;
                    const Tab *t = v && v->type == J_NUM && v->isint == 1 ? game_table(&s, "bdat/common.bdat", ENEMIES)
                                                                          : NULL;
                    if (!t || v->i < (int64_t)t->base + t->rc) continue;
                    snprintf(why, cap, "group %zu: added enemy row %lld by number; write \"@row:<name>\"", i + 1,
                             (long long)v->i);
                    bad = 1;
                }
            }
        } else {   // a paint file of the region map
            list = jget(root, "runs", 4);
            for (size_t i = 0; list && list->type == J_ARR && i < list->len && !bad; i++) {
                const JNode *run = list->items[i], *v = run->type == J_ARR && run->len > 3 ? run->items[3] : NULL;
                if (!v || v->type != J_NUM || v->isint != 1 || !bdat_region_is_new(v->i)) continue;
                snprintf(why, cap, "run %zu: region %lld by number; write \"@region:<name>\"", i + 1, (long long)v->i);
                bad = 1;
            }
        }
        afree(&arena);
    }
    for (int i = 0; i < s.n; i++)
        if (s.f[i].t) file_free(&s.f[i]);
    return bad;
}

// ---- where tables' rows end (rows a mod.json names without a number; runtime/bdat_merge_serve.c)

// One past the last row number the hand-out gives a row (runtime/mod_ids.c, ID_RANGE): an end past it is not counted.
#define ROW_END_MAX 0x10000u

int bdat_merge_row_ends(const BdatInput *base, const BdatInput *mods, int n, const uint32_t *tables, int nt,
                        const uint8_t *counts, uint32_t *ends) {
    File bf = {0};
    char r[300];
    if (!read_file(base->data, base->size, &bf, r, sizeof r)) return 0;
    for (int t = 0; t < nt; t++) {
        ends[t] = 0;
        for (uint32_t j = 0; j < bf.count; j++)
            if (bf.t[j].name == tables[t]) ends[t] = bf.t[j].base + bf.t[j].rc;
    }
    for (int k = 0; k < n; k++) {
        int any = 0;
        for (int t = 0; t < nt; t++) any |= counts[(size_t)k * (size_t)nt + (size_t)t] && ends[t];
        if (!any) continue;
        // its copy as the merge makes it (prepare): its JSON tables in its full copy, or in the game's
        const BdatInput *m = &mods[k];
        File f = {0};
        Buf *tabs = NULL;
        Adds added = {0};
        Nameds nm = {0};
        MadeKeys mk = {0};
        ByName bn = {0};
        Kept kept = {0};
        Lacks lacks = {0};
        Events ev = {keep_line, &kept, &kept.s, mods};
        int got = make_copy(&bf, base, m, k, &ev, &f, &tabs, &added, &nm, &mk, &bn, &lacks, r, sizeof r);
        for (int t = 0; got && t < nt; t++) {
            if (!counts[(size_t)k * (size_t)nt + (size_t)t] || !ends[t]) continue;
            // a copy counts as place_rows takes it (the game's columns and base), and up to the last row number a
            // row can be handed (ROW_END_MAX): a copy with an odd base never sets an end past every number
            const Tab *g = NULL;
            for (uint32_t j = 0; j < bf.count && !g; j++)
                if (bf.t[j].name == tables[t]) g = &bf.t[j];
            for (uint32_t j = 0; g && j < f.count; j++) {
                const Tab *c = &f.t[j];
                if (c->name != tables[t] || c->base != g->base || !same_cols(c, g)) continue;
                uint64_t e = (uint64_t)c->base + c->rc;
                if (e > ends[t] && e <= ROW_END_MAX) ends[t] = (uint32_t)e;
            }
        }
        for (uint32_t j = 0; got && tabs && j < f.count; j++) free(tabs[j].p);
        free(tabs);
        if (got) file_free(&f);
        adds_free(&added);
        free(nm.v);
        free(mk.v);
        by_name_free(&bn);
        lacks_free(&lacks);
        free(kept.lines.p);
    }
    file_free(&bf);
    return 1;
}

// ---- the ids file of the check command line (tests/bdat_merge_check.c)

BdatId *bdat_merge_ids_from_json(const uint8_t *data, size_t size, const char *mod, int *n) {
    Arena arena = {0};
    JParse jp = {(const char *)data, (const char *)data + size, 0, 0, &arena};
    BdatId *out = NULL;
    *n = 0;
    JNode *root = utf8_ok(data, size) ? jvalue(&jp) : NULL;
    const JNode *list = root ? jget(root, mod, strlen(mod)) : NULL;
    if (list && list->type == J_ARR && list->len) {
        // one block: the entries, then the refs, then the names
        size_t refs = 0, names = 0;
        for (size_t i = 0; i < list->len; i++) {
            const JNode *e = list->items[i], *rf = jget(e, "refs", 4), *nm = jget(e, "name", 4), *an = jget(e, "answer", 6);
            refs += rf && rf->type == J_ARR ? rf->len : 0;
            names += nm && nm->type == J_STR ? nm->len + 1 : 1;
            names += an && an->type == J_STR ? an->len + 1 : 0;
        }
        size_t at_refs = list->len * sizeof *out, at_names = at_refs + 2 * refs * sizeof(uint32_t);
        uint8_t *blk = calloc(1, at_names + names);
        if (blk) {
            out = (BdatId *)blk;
            uint32_t *rp = (uint32_t *)(blk + at_refs);
            char *np = (char *)blk + at_names;
            for (size_t i = 0; i < list->len; i++) {
                const JNode *e = list->items[i], *v;
                BdatId *d = &out[(*n)++];
                if ((v = jget(e, "kind", 4)) && v->type == J_STR)
                    for (int k = 0; k < BDAT_ID_KINDS; k++)
                        if (strlen(bdat_id_kind_name(k)) == v->len && !memcmp(bdat_id_kind_name(k), v->s, v->len))
                            d->kind = (uint8_t)k;
                d->name = np;
                if ((v = jget(e, "name", 4)) && v->type == J_STR) {
                    memcpy(np, v->s, v->len);
                    np += v->len;
                }
                *np++ = 0;
                if ((v = jget(e, "local", 5)) && v->type == J_NUM && v->isint) {
                    d->has_local = 1;
                    d->local = (uint32_t)v->i;
                }
                if ((v = jget(e, "number", 6)) && v->type == J_NUM && v->isint) d->number = (uint32_t)v->i;
                if ((v = jget(e, "answer", 6)) && v->type == J_STR) {
                    d->answer = np;
                    memcpy(np, v->s, v->len);
                    np += v->len;
                    *np++ = 0;
                }
                if ((v = jget(e, "table", 5)) && v->type == J_STR) d->table = hashname(v->s, v->len);
                if (bdat_is_location(d->kind, d->table)) {   // as runtime/mod_ids.c gives them
                    bdat_label_of(mod, d->name, d->label);
                    d->label_taken = (v = jget(e, "label_taken", 11)) && v->type == J_TRUE;
                }
                if ((v = jget(e, "refs", 4)) && v->type == J_ARR) {
                    d->refs = rp;
                    for (size_t q = 0; q < v->len; q++) {
                        const JNode *s = v->items[q];
                        const char *dot = NULL;
                        for (size_t c = 0; s->type == J_STR && c < s->len; c++)
                            if (s->s[c] == '.') dot = s->s + c;
                        if (!dot) continue;
                        *rp++ = hashname(s->s, (size_t)(dot - s->s));
                        *rp++ = hashname(dot + 1, s->len - (size_t)(dot - s->s) - 1);
                        d->nrefs++;
                    }
                }
            }
        }
    }
    afree(&arena);
    return out;
}

int bdat_rewrite_check(const uint8_t *data, size_t size) {
    File f;
    char why[200];
    if (!read_file(data, size, &f, why, sizeof why)) return -1;
    int bad = 0;
    for (uint32_t j = 0; j < f.count; j++) {
        Tab *t = &f.t[j];
        Src *from = malloc(((size_t)t->rc * t->cc + 1) * sizeof *from);
        const Tab *src[1] = {t};
        Buf out = {0};
        for (uint32_t r = 0; from && r < t->rc; r++)
            for (uint32_t c = 0; c < t->cc; c++) from[(size_t)r * t->cc + c] = (Src){r, 0};
        if (!from || !write_table(&out, t, src, from, t->rc, t->extra) || out.n != t->len || memcmp(out.p, t->p, t->len))
            bad++;
        free(from);
        free(out.p);
    }
    file_free(&f);
    return bad;
}

// ---- placement files' records and spawn groups as JSON (docs/placement-files.md, "Records as JSON"): the JSON half;
// runtime/gimk_merge.c puts them on the file

static int key_known(const JNode *o, const char *const *known, size_t nk, char *why, size_t cap, const char *what) {
    for (size_t q = 0; q < o->len; q++) {   // a key this doesn't know: a typo would otherwise do nothing
        int ok = 0;
        for (size_t z = 0; z < nk && !ok; z++)
            ok = o->klen[q] == strlen(known[z]) && !memcmp(o->keys[q], known[z], o->klen[q]);
        if (!ok) {
            snprintf(why, cap, "%s: unknown key \"%.*s\"", what, (int)(o->klen[q] > 40 ? 40 : o->klen[q]), o->keys[q]);
            return 0;
        }
    }
    return 1;
}

static int whole_in(const JNode *v, int64_t lo, int64_t hi) {
    return v && v->type == J_NUM && v->isint == 1 && v->i >= lo && v->i <= hi;
}

// A JSON number a 32-bit float holds (not inf, not past the float's range), into *f.
static int gimk_float(const JNode *v, float *f) {
    if (!v || v->type != J_NUM || v->isint == 2) return 0;
    double x = v->isint == 1 ? (double)v->i : v->d;
    if (!(x >= -3.4028234663852886e38 && x <= 3.4028234663852886e38)) return 0;
    *f = (float)x;
    return 1;
}

// One record object (a record by label, or with label NULL a group's point) into r; ids: the mod's, for "@label:".
static int gimk_rec(const JNode *o, int by_label, const BdatId *ids, int nids, BdatGimkRec *r, char *why, size_t cap,
                    const char *what) {
    static const char *const FIELDS[6] = {"x", "y", "z", "rx", "ry", "rz"};
    static const char *const KNOWN[] = {"label", "index", "zone", "x",    "y",    "z",   "rx",
                                        "ry",    "rz",    "size", "kind", "type", "like"};
    memset(r, 0, sizeof *r);
    r->index = -1;
    r->group = -1;
    if (!o || o->type != J_OBJ) {
        snprintf(why, cap, "%s: not an object", what);
        return 0;
    }
    if (!key_known(o, KNOWN + !by_label * 3, sizeof KNOWN / sizeof *KNOWN - !by_label * 3, why, cap, what)) return 0;
    if (by_label) {
        const JNode *lab = jget(o, "label", 5), *ix = jget(o, "index", 5);
        if (is_label(lab)) {
            char w[300];
            const BdatId *e = label_id(lab, ids, nids, w, sizeof w);
            if (!e) {
                snprintf(why, cap, "%s: %s", what, w);
                return 0;
            }
            memcpy(r->label, e->label, sizeof e->label);
            r->made = 1;
        } else {
            if (!lab || lab->type != J_STR || !lab->len || lab->len > 16) {
                snprintf(why, cap, "%s: no \"label\" of 1 to 16 characters", what);
                return 0;
            }
            for (size_t c = 0; c < lab->len; c++)
                if ((unsigned char)lab->s[c] < 0x20 || (unsigned char)lab->s[c] >= 0x7f) {
                    snprintf(why, cap, "%s: its label is not printable ASCII", what);
                    return 0;
                }
            memcpy(r->label, lab->s, lab->len);
        }
        if (ix) {
            if (!whole_in(ix, 0, 0xFFFF)) {
                snprintf(why, cap, "%s: \"index\" is not a whole number from 0", what);
                return 0;
            }
            r->index = (int)ix->i;
        }
        const JNode *zn = jget(o, "zone", 4);
        if (zn) {
            if (!whole_in(zn, 0, 0xFFFFFFFFll)) {
                snprintf(why, cap, "%s: \"zone\" is not a whole number from 0", what);
                return 0;
            }
            r->zone = (uint32_t)zn->i;
            r->set |= BDAT_GIMK_ZONE;
        }
    }
    for (int f = 0; f < 6; f++) {
        const JNode *v = jget(o, FIELDS[f], strlen(FIELDS[f]));
        if (!v) continue;
        if (!gimk_float(v, &r->f[f])) {
            snprintf(why, cap, "%s: \"%s\" is not a number a float holds", what, FIELDS[f]);
            return 0;
        }
        r->set |= 1u << f;
    }
    const JNode *sz = jget(o, "size", 4);
    if (sz) {   // one number: the first size; a list of three: all of them
        const JNode *one = sz->type == J_NUM ? sz : NULL;
        size_t ns = one ? 1 : sz->type == J_ARR && sz->len == 3 ? 3 : 0;
        for (size_t c = 0; c < ns; c++) {
            const JNode *v = one ? one : sz->items[c];
            if (!gimk_float(v, &r->f[6 + c])) ns = 0;
            else r->set |= 1u << (6 + c);
        }
        if (!ns) {
            snprintf(why, cap, "%s: \"size\" is not a number or a list of three", what);
            return 0;
        }
    }
    const JNode *k = jget(o, "kind", 4), *like = jget(o, "like", 4), *ty = jget(o, "type", 4);
    if (ty) {
        if (!whole_in(ty, 0, 0xFFFFFFFFll)) {
            snprintf(why, cap, "%s: \"type\" is not a whole number from 0", what);
            return 0;
        }
        r->type = (uint32_t)ty->i;
        r->set |= BDAT_GIMK_TYPE;
    }
    if (k) {
        if (!whole_in(k, 0, 0xFFFFFFFFll)) {
            snprintf(why, cap, "%s: \"kind\" is not a whole number from 0", what);
            return 0;
        }
        r->kind = (uint32_t)k->i;
        r->set |= BDAT_GIMK_KIND;
    }
    if (like) {
        if (!whole_in(like, 0, 0xFFFF)) {
            snprintf(why, cap, "%s: \"like\" is not a record number from 0", what);
            return 0;
        }
        r->like = (uint32_t)like->i;
        r->set |= BDAT_GIMK_LIKE;
    }
    return 1;
}

// A spawn group's enemy row: a number, or "@row:<name>" as ids gave it.
static int gimk_enemy_row(const JNode *v, const BdatId *ids, int nids, uint32_t *out, char *why, size_t cap,
                          const char *what) {
    if (whole_in(v, 0, 0xFFFFFFFFll)) {
        *out = (uint32_t)v->i;
        return 1;
    }
    if (v && v->type == J_STR && v->len > 5 && !memcmp(v->s, "@row:", 5)) {
        BdatInput in = {.ids = ids, .nids = nids};
        char w[200];
        if (resolve(&in, v->s, v->len, out, w, sizeof w)) return 1;
        snprintf(why, cap, "%s: %s", what, w);
        return 0;
    }
    snprintf(why, cap, "%s: an enemy's row is not a whole number from 0 or \"@row:<name>\"", what);
    return 0;
}

// no_groups: the copy the group goes on has no groups, so "like" may be left out (it then starts as zeros).
static int gimk_group(const JNode *o, const BdatId *ids, int nids, int no_groups, BdatGimkGroup *gr, char *why,
                      size_t cap, const char *what) {
    static const char *const KNOWN[] = {"name", "like", "enemies", "count", "level", "words", "points"};
    memset(gr, 0, sizeof *gr);
    if (!o || o->type != J_OBJ) {
        snprintf(why, cap, "%s: not an object", what);
        return 0;
    }
    if (!key_known(o, KNOWN, sizeof KNOWN / sizeof *KNOWN, why, cap, what)) return 0;
    const JNode *nm = jget(o, "name", 4), *like = jget(o, "like", 4), *en = jget(o, "enemies", 7),
                *count = jget(o, "count", 5), *lv = jget(o, "level", 5), *words = jget(o, "words", 5);
    if (nm) {
        if (nm->type != J_STR || !nm->len || nm->len >= sizeof gr->name || memchr(nm->s, 0, nm->len)) {
            snprintf(why, cap, "%s: \"name\" is not a text of 1 to %zu characters", what, sizeof gr->name - 1);
            return 0;
        }
        memcpy(gr->name, nm->s, nm->len);
    } else {
        snprintf(gr->name, sizeof gr->name, "unnamed");
    }
    gr->like = BDAT_GIMK_NO_LIKE;   // none: only in a file with no groups (runtime/gimk_merge.c, bdat_gimk_apply)
    if (!like && !no_groups) {   // here, so only this JSON file is left out, not all of the mod's records
        snprintf(why, cap, "%s: no \"like\": the game's group it is a copy of, by its number from 0", what);
        return 0;
    }
    if (like) {
        if (!whole_in(like, 0, 0xFFFF)) {
            snprintf(why, cap, "%s: \"like\" is not a group number from 0", what);
            return 0;
        }
        gr->like = (uint32_t)like->i;
    }
    if (en) {
        if (en->type != J_ARR || !en->len || en->len > 3) {
            snprintf(why, cap, "%s: \"enemies\" is not a list of 1 to 3 [row, rate] pairs", what);
            return 0;
        }
        for (size_t i = 0; i < en->len; i++) {
            const JNode *p = en->items[i];
            if (p->type != J_ARR || p->len != 2 || !whole_in(p->items[1], 0, 0xFFFFFFFFll)) {
                snprintf(why, cap, "%s: enemy %zu is not a [row, rate] pair", what, i + 1);
                return 0;
            }
            if (!gimk_enemy_row(p->items[0], ids, nids, &gr->word[2 * i], why, cap, what)) return 0;
            gr->word[2 * i + 1] = (uint32_t)p->items[1]->i;
            gr->has[2 * i] = gr->has[2 * i + 1] = 1;
        }
        gr->nenemies = (int)en->len;
    }
    if (count) {
        if (!whole_in(count, 1, 0xFFFF)) {
            snprintf(why, cap, "%s: \"count\" is not a whole number from 1", what);
            return 0;
        }
        gr->has[6] = 1;
        gr->word[6] = (uint32_t)count->i;
    }
    if (lv) {
        if (lv->type != J_ARR || lv->len != 2 || !whole_in(lv->items[0], 0, 0xFFFF) ||
            !whole_in(lv->items[1], lv->items[0]->i, 0xFFFF)) {
            snprintf(why, cap, "%s: \"level\" is not [lowest, highest]", what);
            return 0;
        }
        gr->has[12] = gr->has[13] = 1;
        gr->word[12] = (uint32_t)lv->items[0]->i;
        gr->word[13] = (uint32_t)lv->items[1]->i;
    }
    if (words) {   // other words of the group as they are, by their number: {"15": 6}
        if (words->type != J_OBJ) {
            snprintf(why, cap, "%s: \"words\" is not an object", what);
            return 0;
        }
        for (size_t q = 0; q < words->len; q++) {
            int w = 0, ok = words->klen[q] >= 1 && words->klen[q] <= 2;
            for (size_t c = 0; ok && c < words->klen[q]; c++) {
                ok = words->keys[q][c] >= '0' && words->keys[q][c] <= '9';
                w = w * 10 + words->keys[q][c] - '0';
            }
            if (!ok || w >= BDAT_GIMK_WORDS || !whole_in(words->items[q], 0, 0xFFFFFFFFll)) {
                snprintf(why, cap, "%s: \"words\" takes a word number 0 to %d and a whole number from 0", what,
                         BDAT_GIMK_WORDS - 1);
                return 0;
            }
            gr->has[w] = 1;
            gr->word[w] = (uint32_t)words->items[q]->i;
        }
    }
    return 1;
}

void bdat_gimk_edits_free(BdatGimkEdits *e) {
    free(e->rec);
    free(e->grp);
    memset(e, 0, sizeof *e);
}

int bdat_gimk_records_json(const uint8_t *data, size_t size, const BdatId *ids, int nids, BdatGimkEdits *into,
                           char *why, size_t cap) {
    Arena arena = {0};
    int ok = 0;
    if (!utf8_ok(data, size)) {
        snprintf(why, cap, "not JSON (not UTF-8)");
        return -1;
    }
    JParse jp = {(const char *)data, (const char *)data + size, 0, 0, &arena};
    JNode *root = jvalue(&jp);
    jws(&jp);
    static const char *const TOP[] = {"records", "groups"};
    const JNode *recs = root && jp.p == jp.end && root->type == J_OBJ ? jget(root, "records", 7) : NULL;
    const JNode *grps = root && jp.p == jp.end && root->type == J_OBJ ? jget(root, "groups", 6) : NULL;
    size_t nr = recs && recs->type == J_ARR ? recs->len : 0, ng = grps && grps->type == J_ARR ? grps->len : 0, npts = 0;
    for (size_t i = 0; i < ng; i++) {
        const JNode *p = grps->items[i]->type == J_OBJ ? jget(grps->items[i], "points", 6) : NULL;
        npts += p && p->type == J_ARR ? p->len : 0;
    }
    BdatGimkRec *r = NULL;
    BdatGimkGroup *g = NULL;
    if (!root || jp.p != jp.end || root->type != J_OBJ) snprintf(why, cap, "not JSON (an object)");
    else if (!key_known(root, TOP, 2, why, cap, "the file")) {
    } else if ((recs && recs->type != J_ARR) || (grps && grps->type != J_ARR) || !(nr + ng))
        snprintf(why, cap, "no \"records\" or \"groups\" list");
    else if (!(r = realloc(into->rec, ((size_t)into->nrec + nr + npts + 1) * sizeof *r)))
        snprintf(why, cap, "out of memory");
    else if ((into->rec = r), !(g = realloc(into->grp, ((size_t)into->ngrp + ng + 1) * sizeof *g)))
        snprintf(why, cap, "out of memory");
    else {
        into->grp = g;
        int nrec = into->nrec, ngrp = into->ngrp;
        char what[48];
        ok = 1;
        for (size_t i = 0; ok && i < nr; i++) {
            snprintf(what, sizeof what, "record %zu", i + 1);
            ok = gimk_rec(recs->items[i], 1, ids, nids, &r[nrec++], why, cap, what);
        }
        for (size_t i = 0; ok && i < ng; i++) {
            snprintf(what, sizeof what, "group %zu", i + 1);
            if (!(ok = gimk_group(grps->items[i], ids, nids, into->no_groups, &g[ngrp], why, cap, what))) break;
            const JNode *p = jget(grps->items[i], "points", 6);
            if (!p || p->type != J_ARR || !p->len) {
                snprintf(why, cap, "%s: no \"points\" list", what);
                ok = 0;
                break;
            }
            for (size_t c = 0; ok && c < p->len; c++) {
                snprintf(what, sizeof what, "group %zu, point %zu", i + 1, c + 1);
                if ((ok = gimk_rec(p->items[c], 0, ids, nids, &r[nrec], why, cap, what)) && (r[nrec].set & 7u) != 7u) {
                    snprintf(why, cap, "%s: needs x, y and z", what);
                    ok = 0;
                }
                if (ok) r[nrec++].group = ngrp;
            }
            ngrp++;
        }
        if (ok) {
            into->nrec = nrec;
            into->ngrp = ngrp;
        }
    }
    afree(&arena);
    return ok ? 0 : -1;
}

// ---- the world raster and region paint files (docs/region-paint.md)
//
// zone/zone0001.atr says which map region each 10 m cell of Mira is: a 32-byte header, then one byte per cell (the
// region id), row by row. A region mod paints its land with its region's number. A whole copy of the raster would make
// two region mods exclusive (only the higher one's land would have its region) and would ship the game's file, so a
// mod paints with runs instead, and the runs of every mod are put on the game's raster, lowest priority first, so a
// higher mod's cell wins.

int bdat_raster_names_from_ids(void *ctx, int mod, const char *name, uint32_t *number) {
    const BdatInput *in = (const BdatInput *)ctx + mod;
    for (int i = 0; i < in->nids; i++) {
        const BdatId *e = &in->ids[i];
        if (e->kind != BDAT_ID_REGION) continue;
        if (name ? e->name && !strcmp(e->name, name) : e->has_local && e->local == *number) {
            *number = e->number;
            return 1;
        }
    }
    if (name) *number = 0;
    return 0;
}

// A run's region: a number, or "@region:<name>" through names.
static int paint_region(const JNode *v, BdatRegionName names, void *nctx, int mod, uint32_t *out, char *why,
                        size_t cap) {
    if (v->type == J_NUM && v->isint) {
        if (v->i < 0 || v->i > 255) {
            snprintf(why, cap, "region %lld is not 0..255", (long long)v->i);
            return 0;
        }
        *out = (uint32_t)v->i;
        // the number as the mod's own files use it, to the one it was given (mod ids); unchanged when it has none
        uint32_t got = *out;
        if (names && names(nctx, mod, NULL, &got) && got <= 255) *out = got;
        return 1;
    }
    if (v->type != J_STR || v->len < 9 || strncmp(v->s, "@region:", 8) || strlen(v->s) != v->len) {
        snprintf(why, cap, "a region is neither a number nor \"@region:<name>\"");
        return 0;
    }
    if (!names) {
        snprintf(why, cap, "it names region %.80s, and region names need mod ids", v->s + 8);
        return 0;
    }
    uint32_t got = 0;
    if (!names(nctx, mod, v->s + 8, &got) || got > 255) {
        snprintf(why, cap, "region %.80s has no number%s", v->s + 8, got > 255 ? " a raster can hold" : "");
        return 0;
    }
    *out = got;
    return 1;
}

static int paint_uint(const JNode *v, uint32_t *out) {
    if (v->type != J_NUM || !v->isint || v->i < 0 || v->i > 0x7fffffff) return 0;
    *out = (uint32_t)v->i;
    return 1;
}

int bdat_raster_paint(uint8_t *cells, uint32_t width, uint32_t height, const uint8_t *json, size_t size,
                      BdatRegionName names, void *nctx, int mod, uint16_t *owner, uint16_t mark, uint32_t *lost,
                      BdatPaintCount *count, char *why, size_t cap) {
    Arena arena = {0};
    uint32_t *val = NULL;
    int ok = 0;
    *count = (BdatPaintCount){0};
    // a paint file of the whole 2000 x 2000 raster, one run per row, is about 50 KB; the parse takes some 40 times a
    // file's size, so a bound keeps the parse of a broken or hostile file from taking gigabytes while the game waits on
    // the raster (the file itself has been read whole by then)
    if (size > BDAT_PAINT_MAX) {
        snprintf(why, cap, "it is bigger than %u MiB", (unsigned)(BDAT_PAINT_MAX >> 20));
        return 0;
    }
    if (!utf8_ok(json, size)) {
        snprintf(why, cap, "it is not JSON");
        return 0;
    }
    JParse jp = {(const char *)json, (const char *)json + size, 0, 0, &arena};
    const JNode *root = jvalue(&jp);
    jws(&jp);
    if (!root || jp.p != jp.end || root->type != J_OBJ) {
        snprintf(why, cap, "it is not a JSON object");
        goto done;
    }
    // every key known: a key this build doesn't know (a check a later format adds) leaves the file out rather than
    // painting where its author didn't mean
    // (keys compared with their length, as jget does: a key with a NUL in it is no known key), each at most once
    for (size_t i = 0; i < root->len; i++) {
        size_t kl = root->klen[i];
        if (!(kl == 4 && (!memcmp(root->keys[i], "runs", 4) || !memcmp(root->keys[i], "size", 4)))) {
            snprintf(why, cap, "it has a key this build doesn't know: \"%.60s\"", root->keys[i]);
            goto done;
        }
        for (size_t j = 0; j < i; j++)
            if (root->klen[j] == kl && !memcmp(root->keys[j], root->keys[i], kl)) {
                snprintf(why, cap, "it has \"%.60s\" twice", root->keys[i]);
                goto done;
            }
    }
    const JNode *runs = jget(root, "runs", 4), *sz = jget(root, "size", 4);
    if (sz) {   // the raster its author painted for, checked: [width, height]
        uint32_t w = 0, h = 0;
        if (sz->type != J_ARR || sz->len != 2 || !paint_uint(sz->items[0], &w) || !paint_uint(sz->items[1], &h)) {
            snprintf(why, cap, "its \"size\" is not [width, height]");
            goto done;
        }
        if (w != width || h != height) {
            snprintf(why, cap, "it is for a %ux%u raster, and this one is %ux%u", w, h, width, height);
            goto done;
        }
    }
    if (!runs || runs->type != J_ARR) {
        snprintf(why, cap, "it has no \"runs\" list");
        goto done;
    }
    // every run checked and its region found before a cell is painted: a file with a mistake paints nothing
    if (runs->len && !(val = malloc(runs->len * sizeof *val))) {
        snprintf(why, cap, "out of memory");
        goto done;
    }
    for (size_t r = 0; r < runs->len; r++) {
        const JNode *run = runs->items[r];
        uint32_t row, col, len;
        char w[200] = "";
        if (run->type != J_ARR || run->len != 4 || !paint_uint(run->items[0], &row) ||
            !paint_uint(run->items[1], &col) || !paint_uint(run->items[2], &len) || !len) {
            snprintf(why, cap, "run %zu is not [row, col, len, region] with len 1 or more", r + 1);
            goto done;
        }
        if (!paint_region(run->items[3], names, nctx, mod, &val[r], w, sizeof w)) {
            snprintf(why, cap, "run %zu: %s", r + 1, w);
            goto done;
        }
    }
    for (size_t r = 0; r < runs->len; r++) {
        const JNode *run = runs->items[r];
        uint64_t row = (uint64_t)run->items[0]->i, col = (uint64_t)run->items[1]->i, len = (uint64_t)run->items[2]->i;
        if (row >= height || col >= width) {
            count->outside++;
            continue;
        }
        if (col + len > width) {   // past the row's end: cut there (a run never wraps onto the next row)
            count->outside++;
            len = width - col;
        }
        uint8_t v = (uint8_t)val[r];
        // a cell another input painted with the same region becomes this one's, and is no loss to the other: its
        // "cell(s) painted" count is of the cells it painted last
        for (size_t i = (size_t)(row * width + col), e = i + (size_t)len; i < e; i++) {
            if (owner) {
                if (owner[i] && owner[i] != mark && cells[i] != v && lost) lost[owner[i] - 1]++;
                owner[i] = mark;
            }
            cells[i] = v;
        }
        count->cells += (uint32_t)len;
    }
    ok = 1;
done:
    free(val);
    afree(&arena);
    return ok;
}

// A far raster's manifest (zone/chart.json; runtime/far_zone.c, docs/region-paint.md "Past the world map"):
// {"origin": [x0, z0], "cell": c, "size": [w, h]}, each key once and no other: origin in meters (cell (0, 0)'s corner),
// c a whole number of meters 1..CHART_CELL_MAX, w and h 1..CHART_SIDE_MAX and at most CHART_CELLS_MAX in all (one byte
// each).
int bdat_chart_manifest(const uint8_t *json, size_t size, double origin[2], uint32_t *cell, uint32_t *width,
                        uint32_t *height, char *why, size_t cap) {
    Arena arena = {0};
    int ok = 0;
    if (size > CHART_MANIFEST_MAX || !utf8_ok(json, size)) {
        snprintf(why, cap, "it is not a short JSON file");
        return 0;
    }
    JParse jp = {(const char *)json, (const char *)json + size, 0, 0, &arena};
    const JNode *root = jvalue(&jp);
    jws(&jp);
    if (!root || jp.p != jp.end || root->type != J_OBJ || root->len != 3) {
        snprintf(why, cap, "it is not {\"origin\": [x, z], \"cell\": c, \"size\": [w, h]}");
        goto done;
    }
    const JNode *o = jget(root, "origin", 6), *c = jget(root, "cell", 4), *s = jget(root, "size", 4);
    uint32_t w = 0, h = 0, cl = 0;
    if (!o || o->type != J_ARR || o->len != 2 || o->items[0]->type != J_NUM || o->items[1]->type != J_NUM ||
        !c || !paint_uint(c, &cl) || cl < 1 || cl > CHART_CELL_MAX || !s || s->type != J_ARR || s->len != 2 ||
        !paint_uint(s->items[0], &w) || !paint_uint(s->items[1], &h) || !w || !h || w > CHART_SIDE_MAX ||
        h > CHART_SIDE_MAX) {
        snprintf(why, cap, "it is not {\"origin\": [x, z], \"cell\": 1..%u, \"size\": [1..%u, 1..%u]}", CHART_CELL_MAX,
                 CHART_SIDE_MAX, CHART_SIDE_MAX);
        goto done;
    }
    if ((uint64_t)w * h > CHART_CELLS_MAX) {
        snprintf(why, cap, "its %ux%u cells are more than %u", w, h, CHART_CELLS_MAX);
        goto done;
    }
    for (int k = 0; k < 2; k++) {
        const JNode *v = o->items[k];
        origin[k] = v->d;   // set for every number; past 1e9 m (or inf) is no place in the world
        if (!(origin[k] >= -1e9 && origin[k] <= 1e9)) {
            snprintf(why, cap, "its origin is not a finite number of meters (up to 1e9)");
            goto done;
        }
    }
    *cell = cl, *width = w, *height = h;
    ok = 1;
done:
    afree(&arena);
    return ok;
}

// A mod's paint files in the order of their names, letter case aside (the folder's case differs between systems).
static int paint_by_stem(const void *a, const void *b) {
    const unsigned char *x = (const unsigned char *)((const BdatJson *const *)a)[0]->stem,
                        *y = (const unsigned char *)((const BdatJson *const *)b)[0]->stem;
    for (;; x++, y++) {
        int cx = *x >= 'A' && *x <= 'Z' ? *x + 32 : *x, cy = *y >= 'A' && *y <= 'Z' ? *y + 32 : *y;
        if (cx != cy || !cx) return cx - cy;
    }
}

// A report line with no control characters: a mod's name, a paint file's name or a value quoted from it can't start a
// line of its own (a fake "raster: " line) in the report or the Mods tab.
static const char *one_line(char *line) {
    for (char *c = line; *c; c++)
        if ((unsigned char)*c < 0x20) *c = ' ';
    return line;
}

int bdat_raster_layers(uint8_t *cells, uint32_t w, uint32_t h, const BdatInput *base, const BdatInput *mods, int n,
                       BdatRegionName names, void *nctx, const char *what, BdatNote note, void *ctx) {
    const size_t head = BDAT_RASTER_HEAD;
    if (n < 0 || n > MAX_MODS) return -1;
    uint16_t *owned = calloc((size_t)w * h, sizeof *owned);   // per cell the mod that set it last, + 1
    if (!owned) return -1;
    const uint8_t *game = base ? base->data + head : NULL;
    uint32_t lost[MAX_MODS] = {0}, outside[MAX_MODS] = {0};
    int used[MAX_MODS] = {0}, nused = 0;
    char line[600];
    for (int k = n - 1; k >= 0; k--) {   // lowest priority first: a higher mod's cell wins
        const BdatInput *m = &mods[k];
        uint16_t mark = (uint16_t)(k + 1);
        if (m->data && !base) {   // a chart has no whole copies
            snprintf(line, sizeof line, "left out: %s: a whole copy of a %s; not combined", m->name, what);
            if (note) note(ctx, one_line(line));
        } else if (m->data) {   // a whole copy: the cells it changes
            if (m->size != base->size || memcmp(m->data, base->data, head)) {
                snprintf(line, sizeof line, "left out: %s: its %s is not the game's size or layout; not combined",
                         m->name, what);
                if (note) note(ctx, one_line(line));
            } else {
                used[k] = 1;
                uint8_t map[256];   // its numbers to the ones it was given, as for a paint file's numbers
                for (uint32_t v = 0; v < 256; v++) {
                    uint32_t got = v;
                    map[v] = (uint8_t)(names && names(nctx, k, NULL, &got) && got <= 255 ? got : v);
                }
                const uint8_t *c = m->data + head;
                for (size_t i = 0, e = (size_t)w * h; i < e; i++) {
                    if (c[i] == game[i]) continue;
                    uint8_t v = map[c[i]];
                    if (owned[i] && owned[i] != mark && cells[i] != v) lost[owned[i] - 1]++;
                    owned[i] = mark;
                    cells[i] = v;
                }
            }
        }
        // its paint files, in name order (a later one paints over an earlier one of the same mod)
        const BdatJson *order[BDAT_RASTER_PAINT_MAX];
        int no = 0;
        for (int x = 0; x < m->njson && no < BDAT_RASTER_PAINT_MAX; x++) order[no++] = &m->json[x];
        if (m->njson > BDAT_RASTER_PAINT_MAX) {
            snprintf(line, sizeof line, "left out: %s: paint files past its first %d", m->name, BDAT_RASTER_PAINT_MAX);
            if (note) note(ctx, one_line(line));
        }
        qsort(order, (size_t)no, sizeof *order, paint_by_stem);
        for (int x = 0; x < no; x++) {
            BdatPaintCount c;
            char w2[300] = "";
            if (!bdat_raster_paint(cells, w, h, order[x]->data, order[x]->size, names, nctx, k, owned, mark, lost, &c,
                                   w2, sizeof w2)) {
                snprintf(line, sizeof line, "left out: %s: paint file %s.json: %s", m->name, order[x]->stem, w2);
                if (note) note(ctx, one_line(line));
                continue;
            }
            used[k] = 1;
            outside[k] += c.outside;
        }
        nused += used[k];
    }
    uint32_t won[MAX_MODS] = {0};
    for (size_t i = 0, e = (size_t)w * h; i < e; i++)
        if (owned[i]) won[owned[i] - 1]++;
    for (int k = 0; k < n; k++) {
        if (!used[k]) continue;
        snprintf(line, sizeof line, "%s: %s: %u cell(s) painted", what, mods[k].name, won[k]);
        if (note) note(ctx, one_line(line));
        if (outside[k]) {
            snprintf(line, sizeof line, "left out: %s: %u run(s) or parts of runs past the %s's edge", mods[k].name,
                     outside[k], what);
            if (note) note(ctx, one_line(line));
        }
        if (lost[k]) {
            snprintf(line, sizeof line, "left out: %s: %u of its %s cells: a mod higher in priority paints them",
                     mods[k].name, lost[k], what);
            if (note) note(ctx, one_line(line));
        }
    }
    free(owned);
    return nused;
}

uint8_t *bdat_raster_combine(const BdatInput *base, const BdatInput *mods, int n, BdatRegionName names, void *nctx,
                             size_t *out_n, BdatNote note, void *ctx, char *why, size_t cap) {
    const size_t head = BDAT_RASTER_HEAD;
    uint32_t w = 0, h = 0;
    if (base->size > head && !memcmp(base->data, "zatr", 4)) {
        w = (uint32_t)base->data[20] | (uint32_t)base->data[21] << 8;
        h = (uint32_t)base->data[22] | (uint32_t)base->data[23] << 8;
    }
    if (!w || !h || head + (size_t)w * h > base->size) {
        snprintf(why, cap, "the game's raster is not one this reads");
        return NULL;
    }
    if (n < 1 || n > MAX_MODS) {
        snprintf(why, cap, "no mods, or more than %d", MAX_MODS);
        return NULL;
    }
    uint8_t *out = malloc(base->size);
    if (!out) {
        snprintf(why, cap, "out of memory");
        return NULL;
    }
    memcpy(out, base->data, base->size);
    int nused = bdat_raster_layers(out + head, w, h, base, mods, n, names, nctx, "raster", note, ctx);
    if (nused < 0) {
        free(out);
        snprintf(why, cap, "out of memory");
        return NULL;
    }
    if (!nused) {
        free(out);
        snprintf(why, cap, "no mod's raster or paint can be used");
        return NULL;
    }
    *out_n = base->size;
    return out;
}
