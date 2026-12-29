// Filter, sort and search over the list of mods (mod_catalog.h). Pure: reads only cat_row and cat_setting, so a
// test runs it on made-up mods. Matching is case-blind for ASCII and Cyrillic letters (U+0451 matches U+0435
// too), over the texts in the menu language and their English originals (CatRow.tagline_en,
// CatSetting.label_en ...), so a Chinese menu still finds "FOV".
#include "mod_catalog_source.h"
#include "ui_text.h"

#include <stdlib.h>
#include <string.h>

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

// The next code point of UTF-8 text at *s (a stray byte stands for itself), folded: ASCII and Cyrillic capitals to
// small letters, U+0451 to U+0435.
static unsigned next_folded(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    unsigned c = *p++;
    if (c >= 0xc0 && c < 0xe0 && (*p & 0xc0) == 0x80) c = (c & 31) << 6 | (*p++ & 63);
    else if (c >= 0xe0 && c < 0xf0 && (p[0] & 0xc0) == 0x80 && (p[1] & 0xc0) == 0x80)
        c = (c & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63), p += 2;
    else if (c >= 0xf0 && (p[0] & 0xc0) == 0x80 && (p[1] & 0xc0) == 0x80 && (p[2] & 0xc0) == 0x80)
        c = (c & 7) << 18 | (p[0] & 63) << 12 | (p[1] & 63) << 6 | (p[2] & 63), p += 3;
    *s = (const char *)p;
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c >= 0x410 && c <= 0x42f) c += 0x20;        // U+0410-U+042F
    else if (c >= 0x400 && c <= 0x40f) c += 0x50;   // U+0400-U+040F (U+0401 among them)
    return c == 0x451 ? 0x435 : c;
}

int cat_text_has(const char *s, const char *q) {
    if (!s || !q || !*q) return 0;
    while (*s) {
        const char *a = s, *b = q;
        int same = 1;
        while (*b && same) same = *a && next_folded(&a) == next_folded(&b);
        if (same) return 1;
        next_folded(&s);   // one whole character on
    }
    return 0;
}
static int has(const char *s, const char *q) { return cat_text_has(s, q); }

static int setting_has(const CatSetting *c, const char *q) {
    return has(c->label, q) || has(c->desc, q) || has(c->key, q) || has(c->aliases, q) || has(c->label_en, q) ||
           has(c->desc_en, q) || has(c->aliases_en, q);
}

int cat_row_source(const CatRow *r) {
    if (r->flags & CAT_F_BUILTIN) return CAT_SRC_BUILTIN;
    return r->source >= 0 && r->source < CAT_SRC_COUNT ? r->source : CAT_SRC_IMPORTED;
}

static int available(const CatRow *r) { return (r->flags & CAT_F_AVAILABLE) != 0; }

static int pass_chip(const CatRow *r, unsigned chip) {
    switch (chip) {
    case CAT_CHIP_ON: return r->on && !available(r);
    case CAT_CHIP_OFF: return !r->on && !available(r);
    case CAT_CHIP_OURS: return r->maker == CAT_MAKER_OURS;
    case CAT_CHIP_COMMUNITY: return r->maker == CAT_MAKER_COMMUNITY;
    case CAT_CHIP_BUILTIN: return (r->flags & CAT_F_BUILTIN) != 0;
    case CAT_CHIP_SETTINGS: return (r->flags & CAT_F_SETTINGS) != 0;
    case CAT_CHIP_ATTENTION: return r->health != CAT_HEALTH_OK && !available(r);
    case CAT_CHIP_NEW: return (r->flags & CAT_F_NEW) != 0;
    case CAT_CHIP_AVAILABLE: return available(r);
    case CAT_CHIP_UPDATE: return (r->flags & (CAT_F_UPDATE | CAT_F_UPDATE_PAGE)) != 0 && !available(r);
    }
    return 1;
}

int cat_row_in(const CatRow *r, int k) {
    if (k < 0 || k >= CAT_CATEGORY_COUNT) return 0;
    return r->cats ? (r->cats >> k & 1u) != 0 : (int)r->category == k;
}

int cat_row_categories(const CatRow *r, CatCategory out[CAT_CATEGORY_COUNT]) {
    int n = 0;
    out[n++] = r->category;
    for (int k = 0; k < CAT_CATEGORY_COUNT; k++)
        if (k != (int)r->category && cat_row_in(r, k)) out[n++] = (CatCategory)k;
    return n;
}

static int matches(int row, const CatRow *r, const char *q) {
    if (has(r->name, q) || has(r->name_en, q) || has(r->tagline, q) || has(r->tagline_en, q) || has(r->author, q))
        return 1;
    for (int k = 0; k < CAT_CATEGORY_COUNT; k++)
        if (cat_row_in(r, k) && (has(cat_category_id((CatCategory)k), q) || has(menu_text((UiTextId)(UI_CAT_CATEGORY_OTHER + k)), q))) return 1;
    for (int t = 0; t < r->tag_count; t++)
        if (has(r->tags[t], q)) return 1;
    int lo = 0;   // the settings are in row order: the first of this row's, by halves
    for (int hi = cat_setting_count(); lo < hi;) {
        const int mid = (lo + hi) / 2;
        if (cat_setting(mid)->row < row) lo = mid + 1;
        else hi = mid;
    }
    for (; lo < cat_setting_count() && cat_setting(lo)->row == row; lo++)
        if (setting_has(cat_setting(lo), q)) return 1;
    return 0;
}

int cat_same_author(const char *a, const char *b) {
    for (;;) {
        while (*a == ' ' || *a == '\t') a++;
        while (*b == ' ' || *b == '\t') b++;
        if (!*a || !*b) return !*a && !*b;
        const char x = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a, y = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (x != y) return 0;
        a++, b++;
    }
}

static int word_gap(char c) { return c == ' ' || c == '_' || c == '-' || c == '.'; }

// one UTF-8 letter of s onto out (a lower-case ASCII one as a capital), if it fits whole
static void take_letter(const char *s, char *out, size_t cap, size_t *n) {
    const unsigned char c = (unsigned char)*s;
    size_t len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4;
    for (size_t k = 1; k < len; k++)
        if (((unsigned char)s[k] & 0xC0) != 0x80) len = k;   // a cut letter: only what is there
    if (*n + len >= cap) return;
    for (size_t k = 0; k < len; k++) out[(*n)++] = (k == 0 && s[k] >= 'a' && s[k] <= 'z') ? (char)(s[k] - 32) : s[k];
}

void cat_author_initials(const char *name, char *out, size_t cap) {
    if (!cap) return;
    size_t n = 0;
    out[0] = 0;
    const char *s = name ? name : "";
    while (word_gap(*s)) s++;
    if (!*s) return;
    take_letter(s, out, cap, &n);
    const char *w = s;
    while (*w && !word_gap(*w)) w++;
    while (word_gap(*w)) w++;
    if (*w) take_letter(w, out, cap, &n);
    else
        for (const char *c = s + 1; *c; c++)
            if (*c >= 'A' && *c <= 'Z') {
                take_letter(c, out, cap, &n);
                break;
            }
    out[n] = 0;
}

static int pass(int row, const CatFilter *f) {
    const CatRow *r = cat_row(row);
    for (unsigned chip = 1; chip < 1u << CAT_CHIP_COUNT; chip <<= 1)
        if ((f->chips & chip) && !pass_chip(r, chip)) return 0;
    if (f->category >= 0 && !cat_row_in(r, f->category)) return 0;
    if (f->author[0] && !cat_same_author(f->author, r->author)) return 0;
    if (f->sources && !(f->sources & 1u << cat_row_source(r))) return 0;
    return !f->query[0] || matches(row, r, f->query);
}

static CatSort g_sort;   // for the comparison (qsort has no context argument everywhere)
static const char *g_query = "";   // and the search text

static int name_cmp(const CatRow *a, const CatRow *b) {
    for (const char *x = a->name, *y = b->name;; x++, y++) {
        int d = lower((unsigned char)*x) - lower((unsigned char)*y);
        if (d || !*x) return d ? d : strcmp(a->id, b->id);
    }
}

// The Default order's weight, the mod's own state only, never who made it: blocked first, then new, then on; Library rows after the mods that use them.
static int standing(const CatRow *r) {
    return (r->health == CAT_HEALTH_BLOCKED ? -8 : 0) + (r->flags & CAT_F_NEW ? -4 : 0) + (r->on ? -2 : 0) +
           (r->flags & CAT_F_LIBRARY ? 16 : 0);
}

// 1 when the search text is in the mod's name.
static int named(const CatRow *r) { return has(r->name, g_query) || has(r->name_en, g_query); }

static int cmp(const void *pa, const void *pb) {
    const CatRow *a = cat_row(*(const int *)pa), *b = cat_row(*(const int *)pb);
    int d = available(a) - available(b);   // installed mods first in every order
    if (d) return d;
    switch (g_sort) {
    case CAT_SORT_DEFAULT:   // the mods called what was searched for, then those that only mention it
        d = named(b) - named(a);
        if (!d) d = standing(a) - standing(b);
        break;
    case CAT_SORT_NAME: break;
    case CAT_SORT_RECENT: d = a->added < b->added ? 1 : a->added > b->added ? -1 : 0; break;
    case CAT_SORT_AUTHOR: d = strcmp(a->author, b->author); break;
    case CAT_SORT_CATEGORY: d = (int)a->category - (int)b->category; break;
    case CAT_SORT_ATTENTION: d = b->health - a->health; break;
    default: break;
    }
    return d ? d : name_cmp(a, b);
}

int cat_query(const CatFilter *f, CatSort sort, int *out, int cap) {
    int n = 0, total = 0;
    static int all[CAT_MODS_MAX];
    for (int i = 0; i < cat_count() && i < CAT_MODS_MAX; i++)
        if (pass(i, f)) all[total++] = i;
    g_sort = sort, g_query = f->query;
    qsort(all, (size_t)total, sizeof *all, cmp);
    for (; n < total && n < cap; n++) out[n] = all[n];
    return total;
}

int cat_chip_count(unsigned chip) {
    int n = 0;
    for (int i = 0; i < cat_count(); i++) n += pass_chip(cat_row(i), chip);
    return n;
}

int cat_search_settings(const char *q, int *out, int cap) {
    int n = 0;
    for (int i = 0; q && *q && i < cat_setting_count(); i++)
        if (setting_has(cat_setting(i), q)) {
            if (n < cap) out[n] = i;
            n++;
        }
    return n;
}
