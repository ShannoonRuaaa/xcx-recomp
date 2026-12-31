// In-game update check (update_check.h): GitHub releases feed -> newer releases (and candidates, see upd_takes), kept in
// <game folder>/update/state.json. The only network access is one GET through mod_fetch_ex on a thread of its own.
#include "update_check.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cfg.h"
#include "coop_couch.h"
#include "host.h"
#include "mod_fetch.h"
#include "platform/platform.h"

#define UPD_FEED_URL "https://api.github.com/repos/" UPD_REPO "/releases?per_page=30"
#define UPD_DAY 86400
#define UPD_RETRY 3600            // after a failed check, the title screen waits this long before it tries again
#define UPD_FEED_MAX (4u << 20)
#define UPD_KEEP 30               // releases kept
#define UPD_VER_PARTS 8           // dot-separated numbers a version may have ("0.2.0.1" has 4)
// Path buffers: plat_exe_path gives UTF-8, and a Windows path of up to 2048 UTF-16 units (win32.c WPATH) takes up to
// three bytes per unit, so a long game path in a non-Latin script still fits (a shorter buffer would fall back to a
// folder relative to the working directory).
#define UPD_PATH_CAP 6200

// ---- a small JSON reader: a tree of heap nodes (no third-party library). Strings are UTF-8, numbers a double plus
// the integer when the text is one.
typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } JType;
typedef struct JNode {
    JType type;
    bool b;
    double num;
    uint64_t u;               // the number as an unsigned integer when it is one
    bool is_uint;
    char *s;                  // J_STR: text; for an object member, unused
    int n, cap;               // children, allocated
    struct JNode *kids;       // array elements, or object members (key in .key)
    char *key;
} JNode;

typedef struct { const char *p, *end; int depth; bool bad; } JParse;

static void j_free_kids(JNode *n);
static void j_free(JNode *n) { if (n) { j_free_kids(n); free(n->s); free(n); } }
static void j_free_kids(JNode *n) {
    for (int i = 0; i < n->n; i++) { free(n->kids[i].key); free(n->kids[i].s); j_free_kids(&n->kids[i]); }
    free(n->kids); n->kids = NULL; n->n = 0;
}

static void j_ws(JParse *p) { while (p->p < p->end && (*p->p == ' ' || *p->p == '\t' || *p->p == '\n' || *p->p == '\r')) p->p++; }

static int j_hex4(const char *s) {
    int v = 0;
    for (int i = 0; i < 4; i++) {
        int c = (unsigned char)s[i], d;
        if (c >= '0' && c <= '9') d = c - '0'; else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10; else return -1;
        v = v * 16 + d;
    }
    return v;
}

static char *j_utf8(char *o, unsigned cp) {
    if (cp < 0x80) *o++ = (char)cp;
    else if (cp < 0x800) { *o++ = (char)(0xC0 | cp >> 6); *o++ = (char)(0x80 | (cp & 63)); }
    else if (cp < 0x10000) { *o++ = (char)(0xE0 | cp >> 12); *o++ = (char)(0x80 | ((cp >> 6) & 63)); *o++ = (char)(0x80 | (cp & 63)); }
    else { *o++ = (char)(0xF0 | cp >> 18); *o++ = (char)(0x80 | ((cp >> 12) & 63)); *o++ = (char)(0x80 | ((cp >> 6) & 63)); *o++ = (char)(0x80 | (cp & 63)); }
    return o;
}

// A string starting at the opening quote. Heap result, NULL when malformed.
static char *j_string(JParse *p) {
    if (p->p >= p->end || *p->p != '"') { p->bad = true; return NULL; }
    p->p++;
    // The decoded text is never longer than the source up to the closing quote: size the buffer to exactly that.
    const char *q = p->p;
    while (q < p->end && *q != '"') q += (*q == '\\' && q + 1 < p->end) ? 2 : 1;
    char *out = malloc((size_t)(q - p->p) + 1), *o = out;
    if (!out) { p->bad = true; return NULL; }
    while (p->p < p->end && *p->p != '"') {
        unsigned char c = (unsigned char)*p->p++;
        if (c < 0x20) goto bad;
        if (c != '\\') { *o++ = (char)c; continue; }
        if (p->p >= p->end) goto bad;
        c = (unsigned char)*p->p++;
        switch (c) {
        case '"': case '\\': case '/': *o++ = (char)c; break;
        case 'b': *o++ = '\b'; break; case 'f': *o++ = '\f'; break; case 'n': *o++ = '\n'; break;
        case 'r': *o++ = '\r'; break; case 't': *o++ = '\t'; break;
        case 'u': {
            if (p->end - p->p < 4) goto bad;
            int cp = j_hex4(p->p); if (cp < 0) goto bad;
            p->p += 4;
            if (cp >= 0xD800 && cp < 0xDC00) {   // a surrogate pair
                if (p->end - p->p < 6 || p->p[0] != '\\' || p->p[1] != 'u') goto bad;
                int lo = j_hex4(p->p + 2);
                if (lo < 0xDC00 || lo > 0xDFFF) goto bad;
                p->p += 6;
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            } else if (cp >= 0xDC00 && cp <= 0xDFFF) goto bad;
            o = j_utf8(o, (unsigned)cp);
            break;
        }
        default: goto bad;
        }
    }
    if (p->p >= p->end) goto bad;
    p->p++;
    *o = 0;
    return out;
bad:
    free(out); p->bad = true; return NULL;
}

static bool j_value(JParse *p, JNode *out);

static bool j_push(JNode *parent, JNode *kid) {
    if (parent->n == parent->cap) {          // geometric growth
        int cap = parent->cap ? parent->cap * 2 : 4;
        JNode *k = realloc(parent->kids, (size_t)cap * sizeof *k);
        if (!k) return false;
        parent->kids = k; parent->cap = cap;
    }
    parent->kids[parent->n++] = *kid;
    return true;
}

static bool j_value(JParse *p, JNode *out) {
    memset(out, 0, sizeof *out);
    j_ws(p);
    if (p->p >= p->end || p->depth > 32) { p->bad = true; return false; }
    char c = *p->p;
    if (c == '"') { out->type = J_STR; out->s = j_string(p); return out->s != NULL; }
    if (c == '{' || c == '[') {
        bool obj = c == '{';
        out->type = obj ? J_OBJ : J_ARR;
        p->p++; p->depth++;
        j_ws(p);
        if (p->p < p->end && *p->p == (obj ? '}' : ']')) { p->p++; p->depth--; return true; }
        for (;;) {
            JNode kid; char *key = NULL;
            j_ws(p);
            if (obj) {
                key = j_string(p);
                if (!key) goto fail;
                j_ws(p);
                if (p->p >= p->end || *p->p++ != ':') { free(key); p->bad = true; goto fail; }
            }
            if (!j_value(p, &kid)) { free(key); goto fail; }
            kid.key = key;
            if (!j_push(out, &kid)) { free(key); j_free_kids(&kid); free(kid.s); p->bad = true; goto fail; }
            j_ws(p);
            if (p->p >= p->end) { p->bad = true; goto fail; }
            if (*p->p == ',') { p->p++; continue; }
            if (*p->p == (obj ? '}' : ']')) { p->p++; break; }
            p->bad = true; goto fail;
        }
        p->depth--;
        return true;
    fail:
        j_free_kids(out); return false;
    }
    if (p->end - p->p >= 4 && !strncmp(p->p, "true", 4)) { p->p += 4; out->type = J_BOOL; out->b = true; return true; }
    if (p->end - p->p >= 5 && !strncmp(p->p, "false", 5)) { p->p += 5; out->type = J_BOOL; return true; }
    if (p->end - p->p >= 4 && !strncmp(p->p, "null", 4)) { p->p += 4; return true; }
    if (c == '-' || (c >= '0' && c <= '9')) {
        char buf[48]; size_t n = 0;
        while (p->p < p->end && n < sizeof buf - 1 && strchr("+-0123456789.eE", *p->p)) buf[n++] = *p->p++;
        buf[n] = 0;
        char *e; out->type = J_NUM; out->num = strtod(buf, &e);
        if (e == buf || *e) { p->bad = true; return false; }
        if (buf[0] != '-' && !strpbrk(buf, ".eE")) { out->u = strtoull(buf, NULL, 10); out->is_uint = true; }
        return true;
    }
    p->bad = true;
    return false;
}

// Whole text -> heap tree (NULL when it is not exactly one JSON value).
static JNode *j_parse(const char *text, size_t n) {
    JParse p = {text, text + n, 0, false};
    JNode *root = calloc(1, sizeof *root);
    if (!root) return NULL;
    if (!j_value(&p, root)) { free(root); return NULL; }
    j_ws(&p);
    if (p.p != p.end) { j_free(root); return NULL; }
    return root;
}

static const JNode *j_get(const JNode *o, const char *key) {
    if (!o || o->type != J_OBJ) return NULL;
    for (int i = 0; i < o->n; i++) if (o->kids[i].key && !strcmp(o->kids[i].key, key)) return &o->kids[i];
    return NULL;
}
static const char *j_str(const JNode *o, const char *key) {
    const JNode *v = j_get(o, key);
    return v && v->type == J_STR ? v->s : NULL;
}
static bool j_bool(const JNode *o, const char *key) { const JNode *v = j_get(o, key); return v && v->type == J_BOOL && v->b; }

// ---- versions
// "v0.2.1", "0.2.0+973c626", "0.2.0-rc1": the numeric part before '+' or '-'. Returns the number of parts (0: not
// numeric); a leading 'v' is allowed.
static int ver_parts(const char *s, unsigned long long *parts, int max) {
    if (*s == 'v' || *s == 'V') s++;
    int n = 0;
    for (;;) {
        if (!isdigit((unsigned char)*s) || n >= max) return 0;
        unsigned long long v = 0;
        while (isdigit((unsigned char)*s)) { v = v * 10 + (unsigned)(*s - '0'); s++; if (v > 1000000000ull) return 0; }
        parts[n++] = v;
        if (*s == '.') { s++; continue; }
        if (*s == 0 || *s == '+' || *s == '-') return n;
        return 0;
    }
}

// A version or tag without what a tag has in front: v0.3.0, test-0.3.0-rc2 (docs/releasing.md).
static const char *ver_bare(const char *s) {
    if (!strncmp(s, "test-", 5)) return s + 5;
    return *s == 'v' || *s == 'V' ? s + 1 : s;
}

// The number of a release candidate, 2 for 0.3.0-rc2 (a build part may follow); 0 for anything else.
static unsigned ver_candidate(const char *s) {
    unsigned long long parts[UPD_VER_PARTS];
    s = ver_bare(s);
    if (!ver_parts(s, parts, UPD_VER_PARTS)) return 0;
    s += strspn(s, "0123456789.");
    if (strncmp(s, "-rc", 3)) return 0;
    unsigned n = 0;
    for (s += 3; isdigit((unsigned char)*s); s++) if ((n = n * 10 + (unsigned)(*s - '0')) > 9999) return 0;
    return *s == 0 || *s == '+' ? n : 0;
}

void upd_version_trim(char *v) { v[strcspn(v, ver_candidate(v) ? "+" : "+-")] = 0; }

int upd_version_cmp(const char *a, const char *b) {
    unsigned long long pa[UPD_VER_PARTS] = {0}, pb[UPD_VER_PARTS] = {0};
    a = ver_bare(a ? a : "");
    b = ver_bare(b ? b : "");
    if (!ver_parts(a, pa, UPD_VER_PARTS)) memset(pa, 0, sizeof pa);
    if (!ver_parts(b, pb, UPD_VER_PARTS)) memset(pb, 0, sizeof pb);
    for (int i = 0; i < UPD_VER_PARTS; i++) if (pa[i] != pb[i]) return pa[i] < pb[i] ? -1 : 1;
    const unsigned ca = ver_candidate(a) - 1u, cb = ver_candidate(b) - 1u;   // none: the highest number, after them all
    return ca == cb ? 0 : ca < cb ? -1 : 1;
}

// A release tag we accept: numeric after an optional 'v', no suffix (v0.2.1-rc1 and test-0.2.0-rc3 are not stable).
static bool tag_is_stable(const char *tag) {
    unsigned long long parts[UPD_VER_PARTS];
    if (!ver_parts(tag, parts, UPD_VER_PARTS)) return false;
    return !strchr(tag, '-') && !strchr(tag, '+');
}

// ---- releases
// src into dst; a text too long is cut at a character boundary, never inside a UTF-8 sequence (a half character
// would draw as a box or end the line early).
static void copy_str(char *dst, size_t cap, const char *src) {
    if (!cap) return;
    if (!src) src = "";
    size_t n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
        while (n && ((unsigned char)src[n] & 0xC0) == 0x80) n--;   // src[n] is the first byte left out
    }
    memcpy(dst, src, n);
    dst[n] = 0;
}

static bool test_feed_on(void);   // XCX_UPDATE_FEED is set (feed_override)
static void rel_free(UpdRelease *r) { free(r->notes); free(r->assets); memset(r, 0, sizeof *r); }

// Where the body holds <!-- xcx: <word> --> (spaces around "xcx:" and the word are free), or NULL.
static const char *find_marker(const char *body, const char *word) {
    const size_t n = strlen(word);
    for (const char *p = body; p && (p = strstr(p, "<!--")); p += 4) {
        const char *q = p + 4;
        while (*q == ' ' || *q == '\t') q++;
        if (strncmp(q, "xcx:", 4)) continue;
        q += 4;
        while (*q == ' ' || *q == '\t') q++;
        if (strncmp(q, word, n)) continue;
        q += n;
        while (*q == ' ' || *q == '\t') q++;
        if (!strncmp(q, "-->", 3)) return p;
    }
    return NULL;
}
static bool has_critical_marker(const char *body) { return find_marker(body, "critical") != NULL; }

// A copy of the part of a release's notes the window shows: up to <!-- xcx: window end -->, below which the release page
// has its long lists (tools/gather_changelog.py writes it), without the blank lines above the marker. All of it without
// a marker. NULL when nothing is left or without memory.
static char *window_notes(const char *body) {
    if (!body) return NULL;
    const char *end = find_marker(body, "window end");
    size_t n = end ? (size_t)(end - body) : strlen(body);
    while (end && n && isspace((unsigned char)body[n - 1])) n--;
    char *out = n ? malloc(n + 1) : NULL;
    if (out) { memcpy(out, body, n); out[n] = 0; }
    return out;
}

static void digest_hex(const char *digest, char out[65]) {
    out[0] = 0;
    if (!digest || strncmp(digest, "sha256:", 7)) return;
    const char *h = digest + 7;
    if (strlen(h) != 64) return;
    for (int i = 0; i < 64; i++) {
        if (!isxdigit((unsigned char)h[i])) return;
        out[i] = (char)tolower((unsigned char)h[i]);
    }
    out[64] = 0;
}

// An asset's "size": a whole number of bytes that fits the state file's signed 64-bit field; 0 for anything else
// (negative, too big, not finite), as for a size the API leaves out.
static uint64_t asset_size_of(const JNode *sz) {
    if (!sz || sz->type != J_NUM) return 0;
    if (sz->is_uint) return sz->u <= (uint64_t)INT64_MAX ? sz->u : 0;
    return isfinite(sz->num) && sz->num >= 0 && sz->num < 9.0e18 ? (uint64_t)sz->num : 0;
}

static const char *installed_version(void);

// Whether this game takes a version or tag: every release; a release candidate (test-0.3.0-rc2) only with Offer test
// builds on, or when the game is itself a candidate of the same release.
bool upd_takes(const char *version) {
    if (!ver_candidate(version)) return true;
    if (cfg_bool("XCX_UPDATE_TEST_BUILDS")) return true;
    const char *own = installed_version();
    if (!ver_candidate(own)) return false;
    unsigned long long a[UPD_VER_PARTS] = {0}, b[UPD_VER_PARTS] = {0};
    ver_parts(ver_bare(version), a, UPD_VER_PARTS);
    ver_parts(ver_bare(own), b, UPD_VER_PARTS);
    return !memcmp(a, b, sizeof a);
}

// One release object of the API (or of our state file, which keeps the same shape). false: skipped (draft,
// pre-release other than a release candidate, odd tag, no usable fields).
static bool rel_from_json(const JNode *j, UpdRelease *r) {
    memset(r, 0, sizeof *r);
    if (!j || j->type != J_OBJ || j_bool(j, "draft")) return false;
    const char *tag = j_str(j, "tag_name");
    if (!tag || strlen(tag) >= sizeof r->tag) return false;
    const bool candidate = ver_candidate(tag) && !strchr(tag, '+');
    if (!candidate && (j_bool(j, "prerelease") || !tag_is_stable(tag))) return false;
    const char *version = ver_bare(tag);
    if (strlen(version) >= sizeof r->version) return false;   // tag and version must name the same release
    copy_str(r->tag, sizeof r->tag, tag);
    copy_str(r->version, sizeof r->version, version);
    copy_str(r->name, sizeof r->name, j_str(j, "name"));
    for (char *c = r->name; *c; c++)   // one line on the card and in the notes: a line break would spill below it
        if ((unsigned char)*c < 0x20) *c = ' ';
    copy_str(r->published, sizeof r->published, j_str(j, "published_at"));
    copy_str(r->created, sizeof r->created, j_str(j, "created_at"));
    const char *body = j_str(j, "body");
    if (body && *body) { r->notes = strdup(body); r->critical = has_critical_marker(body); }
    const JNode *as = j_get(j, "assets");
    if (as && as->type == J_ARR && as->n > 0) {
        r->assets = calloc((size_t)as->n, sizeof *r->assets);
        if (!r->assets) { rel_free(r); return false; }
        for (int i = 0; i < as->n; i++) {
            const JNode *a = &as->kids[i];
            const char *name = j_str(a, "name"), *url = j_str(a, "browser_download_url");
            // https only; a test feed (XCX_UPDATE_FEED) may also name local files as file:<path>, for the download's tests
            if (!name || !url || (strncmp(url, "https://", 8) && !(!strncmp(url, "file:", 5) && test_feed_on())) ||
                strlen(name) >= sizeof r->assets[0].name ||
                strlen(url) >= sizeof r->assets[0].url) continue;
            UpdAsset *o = &r->assets[r->asset_count++];
            copy_str(o->name, sizeof o->name, name);
            copy_str(o->url, sizeof o->url, url);
            const JNode *sz = j_get(a, "size");
            o->size = asset_size_of(sz);
            digest_hex(j_str(a, "digest"), o->sha256);
        }
    }
    return true;
}

typedef struct { UpdRelease *v; int n; } RelList;

static void list_free(RelList *l) { for (int i = 0; i < l->n; i++) rel_free(&l->v[i]); free(l->v); l->v = NULL; l->n = 0; }

static int rel_newest_first(const void *a, const void *b) {
    return upd_version_cmp(((const UpdRelease *)b)->version, ((const UpdRelease *)a)->version);
}

// The array of releases (feed or state file) -> the stable ones, and the candidates no newer stable one has replaced;
// newest first, at most UPD_KEEP. Every game keeps the candidates, so Offer test builds shows them without another check;
// upd_status leaves out the ones this game does not take. false: not an array.
static bool list_from_json(const JNode *arr, RelList *out) {
    memset(out, 0, sizeof *out);
    if (!arr || arr->type != J_ARR) return false;
    out->v = calloc((size_t)arr->n + 1, sizeof *out->v);
    if (!out->v) return false;
    for (int i = 0; i < arr->n; i++) {
        UpdRelease r;
        if (!rel_from_json(&arr->kids[i], &r)) continue;
        out->v[out->n++] = r;
    }
    qsort(out->v, (size_t)out->n, sizeof *out->v, rel_newest_first);
    int kept = 0;
    bool stable = false;
    for (int i = 0; i < out->n; i++) {
        const bool candidate = ver_candidate(out->v[i].version) != 0;
        if (candidate && stable) { rel_free(&out->v[i]); continue; }
        stable |= !candidate;
        out->v[kept++] = out->v[i];
    }
    out->n = kept;
    while (out->n > UPD_KEEP) rel_free(&out->v[--out->n]);
    return true;
}

// ---- withdrawn releases
// What one answer lists, before any filter: a version the game does not offer is no withdrawn one.
#define UPD_PAGE_MAX 100          // the most GitHub puts on a page; a longer (test) list is not judged
typedef struct {
    int n;                        // 0: nothing to judge by
    struct { char version[32]; bool off; } v[UPD_PAGE_MAX];   // off: a draft, or a release marked as a pre-release
    char oldest[11];              // the earliest day (created_at, "2026-12-31") on the page, "" none
} RelPage;

// The day of an ISO 8601 time into out; false when it is not one.
static bool day_of(const char *t, char out[11]) {
    if (!t) return false;
    for (int i = 0; i < 10; i++)
        if (i == 4 || i == 7 ? t[i] != '-' : !isdigit((unsigned char)t[i])) return false;
    snprintf(out, 11, "%.10s", t);
    return true;
}

static void page_from_json(const JNode *arr, RelPage *p) {
    memset(p, 0, sizeof *p);
    if (!arr || arr->type != J_ARR || arr->n > UPD_PAGE_MAX) return;
    for (int i = 0; i < arr->n; i++) {
        const JNode *j = &arr->kids[i];
        const char *tag = j_str(j, "tag_name");
        if (!tag) { memset(p, 0, sizeof *p); return; }   // an entry that can't be read may be the one looked for
        const char *version = ver_bare(tag);
        if (strlen(version) < sizeof p->v[i].version) copy_str(p->v[i].version, sizeof p->v[i].version, version);
        p->v[i].off = j_bool(j, "draft") || (j_bool(j, "prerelease") && !ver_candidate(tag));
        char day[11];
        if (day_of(j_str(j, "created_at"), day) && (!p->oldest[0] || strcmp(day, p->oldest) < 0))
            memcpy(p->oldest, day, sizeof day);
    }
    p->n = arr->n;
}

// GitHub orders the list by the day of created_at (newest first), so a release made after the oldest day on the page has
// its place on the page: missing there, it is gone. An older one may only have moved to the next page.
static bool page_withdrew(const RelPage *p, const char *version, const char *created) {
    bool off = false;
    for (int i = 0; i < p->n; i++) {
        if (strcmp(p->v[i].version, version)) continue;
        if (!p->v[i].off) return false;
        off = true;
    }
    if (off) return true;
    char day[11];
    return p->n && p->oldest[0] && day_of(created, day) && strcmp(p->oldest, day) < 0;
}

// ---- state
static PlatMutex g_mu;                // the state below
static PlatMutex g_io;                // state file writes, in order; only the check and writer threads take it
static bool g_dirty, g_writer;        // the state file needs writing; a writer thread runs
static bool g_inited, g_checking;     // g_inited: g_dir is set
static bool g_loaded, g_loading;      // the state file was read (or found missing); a read runs
static char g_dir[UPD_PATH_CAP + 16]; // <game folder>/update
static RelList g_rel;                 // last good list
static RelPage g_page;                // what the last good answer of this session lists (never from the state file)
static int64_t g_checked_at;          // last good check, unix seconds
static int64_t g_fail_at;             // last failed check
static bool g_failed;
static UpdFail g_fail_kind;
static char g_error[128];
static int64_t g_attempt_at;          // the last check's start in this session: Check now's minute counts from it
static int64_t g_saved_attempt;       // the last check's start as the state file has it (for the status window)
// [0] for releases, [1] for candidates: a skipped or shown 0.4.0-rc1 must not quiet the release 0.3.1
static char g_skipped[2][48];         // the newest skipped tag, "" none
static char g_card[2][48];            // the newest tag whose title card was shown, "" none
static uint32_t g_gen = 1;            // bumped (gen_bump) by every change a snapshot shows; read unlocked too
static uint32_t g_list_gen = 1;       // bumped only when g_rel is replaced: the snapshot's copy of the notes follows it
static int64_t (*upd_clock)(void);    // tests replace the clock
static const char *upd_installed_override;   // and the installed version

static int64_t now_s(void) { return upd_clock ? upd_clock() : (int64_t)(plat_unix_time_ns() / 1000000000ull); }
static void gen_bump(void) { __atomic_fetch_add(&g_gen, 1, __ATOMIC_RELEASE); }

static int g_launcher = -1;           // RECOMPLAUNCHER, read once (atomic: two threads may both ask first)
// Also the second player's game (coop_couch.h): the first one does the updating, in the same folder.
static bool launcher(void) {
    if (coop_couch_guest()) return true;
    int v = __atomic_load_n(&g_launcher, __ATOMIC_ACQUIRE);
    if (v < 0) {
        const char *e = getenv("RECOMPLAUNCHER");
        v = e && *e;
        __atomic_store_n(&g_launcher, v, __ATOMIC_RELEASE);   // a thread racing here stores the same value
    }
    return v;
}
// Only "off" turns the check off; any other word is Daily, as docs/in-game-updates.md says.
static bool setting_off(void) { return !strcasecmp(cfg_value("XCX_UPDATE_CHECK"), "off"); }
// XCX_UPDATE_FEED, a test path read from the environment only (no settings row, no xcx.ini line): an https URL or a
// local file read instead of GitHub's list. While it is set every title screen checks, and the state lives in
// state-test.json, so a test's list, skip and card never touch the player's state.json.
static bool feed_override(char *out, size_t cap) { return plat_getenv("XCX_UPDATE_FEED", out, cap) > 0; }
static bool test_feed_on(void) {
    char feed[UPD_PATH_CAP];
    return feed_override(feed, sizeof feed);
}
static const char *state_name(void) {
    char feed[UPD_PATH_CAP];
    return feed_override(feed, sizeof feed) ? "state-test.json" : "state.json";
}

static void set_dir(void) {
    if (g_dir[0]) return;     // tests set it first
    char exe[UPD_PATH_CAP];
    if (plat_exe_path(exe, sizeof exe)) {
        char *s = plat_last_sep(exe);
        if (s) { *s = 0; snprintf(g_dir, sizeof g_dir, "%s/update", exe); return; }
    }
    snprintf(g_dir, sizeof g_dir, "update");
}

void upd_folder(char *out, size_t n) {
    plat_mutex_lock(&g_mu);
    set_dir();
    copy_str(out, n, g_dir);
    plat_mutex_unlock(&g_mu);
}
bool upd_launcher(void) { return launcher(); }
bool upd_check_off(void) { return setting_off(); }

bool upd_helper_result(const char *path, UpdHelperResult *out) {
    memset(out, 0, sizeof *out);
    out->exit = -1;
    uint64_t n = 0;
    char *text = (char *)plat_file_read(path, &n);
    if (!text) return false;
    JNode *j = n < (1u << 20) ? j_parse(text, (size_t)n) : NULL;   // the helper writes a few hundred bytes
    free(text);
    if (!j) return false;
    copy_str(out->action, sizeof out->action, j_str(j, "action"));
    copy_str(out->to, sizeof out->to, j_str(j, "to"));
    copy_str(out->error, sizeof out->error, j_str(j, "error"));
    out->ok = j_bool(j, "ok");
    const JNode *e = j_get(j, "exit");
    if (e && e->type == J_NUM && e->num >= -1 && e->num < 256) out->exit = (int)e->num;
    j_free(j);
    return true;
}

static void path_of(char *out, size_t cap, const char *file) { snprintf(out, cap, "%s/%s", g_dir, file); }

// XCX_UPDATE_FEED_ANSWER, with a local test feed only: the answer the test wants instead of reading the file, as a
// server would give it: "offline", or an HTTP status ("403" and "429" with no requests left, as GitHub's rate limit
// sends them). False when unset, "200" or no number (the file is read).
static bool test_answer(FetchJob *ans, const char **err) {
    char a[16];
    if (plat_getenv("XCX_UPDATE_FEED_ANSWER", a, sizeof a) <= 0) return false;
    *ans = (FetchJob){0};
    ans->ratelimit_left = -1;
    if (!strcasecmp(a, "offline")) {
        *err = "the server could not be reached (test answer)";
        return true;
    }
    ans->status = atoi(a);
    if (ans->status <= 0 || ans->status == 200) return false;   // 200 or no number: the file is read
    if (ans->status == 403 || ans->status == 429) ans->ratelimit_left = 0;
    *err = "the server refused the download (test answer)";
    return true;
}

// Why a fetch failed, from what came back: one rule for GitHub's answers and the test's stand-ins.
static UpdFail fail_kind_of(const FetchJob *ans) {
    if (ans->local) return UPD_FAIL_LOCAL;
    if (ans->status == 0) return UPD_FAIL_OFFLINE;
    if (ans->status == 429 || (ans->status == 403 && ans->ratelimit_left == 0)) return UPD_FAIL_RATE_LIMIT;
    if (ans->status == 200) return UPD_FAIL_BAD_LIST;   // the answer came but broke off or was too large
    return UPD_FAIL_GITHUB;
}

// The state file's names of UpdFail, in its order.
static const char *const k_fail_names[] = {"ok", "offline", "github", "rate_limited", "bad_list", "local"};
_Static_assert(sizeof k_fail_names / sizeof *k_fail_names == UPD_FAIL_COUNT, "a name for every UpdFail");
static UpdFail fail_of_name(const char *s) {
    for (int i = 1; s && i < UPD_FAIL_COUNT; i++)
        if (!strcmp(s, k_fail_names[i])) return (UpdFail)i;
    return UPD_FAIL_NONE;
}

// ---- JSON writing (the state file)
typedef struct { char *p; size_t n, cap; bool bad; } Buf;   // bad: an allocation failed, the text is incomplete
static void b_put(Buf *b, const char *s, size_t n) {
    if (b->bad) return;
    if (b->n + n + 1 > b->cap) {
        size_t c = b->cap ? b->cap : 4096;
        while (c < b->n + n + 1) c *= 2;
        char *q = realloc(b->p, c);
        if (!q) { b->bad = true; return; }
        b->p = q; b->cap = c;
    }
    memcpy(b->p + b->n, s, n); b->n += n; b->p[b->n] = 0;
}
static void b_str(Buf *b, const char *s) { b_put(b, s, strlen(s)); }
// A JSON string: runs of characters that need no escape go in with one b_put (the state file is built under g_mu,
// which the render thread's upd_status waits on).
static void b_json(Buf *b, const char *s) {
    b_put(b, "\"", 1);
    while (s && *s) {
        size_t run = 0;
        while (s[run] && (unsigned char)s[run] >= 0x20 && s[run] != '"' && s[run] != '\\') run++;
        if (run) { b_put(b, s, run); s += run; continue; }
        unsigned char c = (unsigned char)*s++;
        char t[8];
        if (c == '"' || c == '\\') { t[0] = '\\'; t[1] = (char)c; b_put(b, t, 2); }
        else if (c == '\n') b_put(b, "\\n", 2);
        else if (c == '\r') b_put(b, "\\r", 2);
        else if (c == '\t') b_put(b, "\\t", 2);
        else { snprintf(t, sizeof t, "\\u%04x", c); b_put(b, t, 6); }
    }
    b_put(b, "\"", 1);
}
static void b_num(Buf *b, long long v) { char t[32]; snprintf(t, sizeof t, "%lld", v); b_str(b, t); }

// The state file's text; called with g_mu held. Heap; NULL without memory (a cut-off text is never written).
static char *state_serialize(size_t *len) {
    Buf b = {0};
    b_str(&b, "{\"last_check\":"); b_num(&b, g_checked_at);
    // the last attempt's outcome: a failure shows in the status window after a restart too
    b_str(&b, ",\"last_attempt\":"); b_num(&b, g_attempt_at ? g_attempt_at : g_saved_attempt);
    b_str(&b, ",\"last_result\":"); b_json(&b, k_fail_names[g_failed ? g_fail_kind : UPD_FAIL_NONE]);
    b_str(&b, ",\"last_error\":"); b_json(&b, g_failed ? g_error : "");
    b_str(&b, ",\"skipped\":"); b_json(&b, g_skipped[0]);
    b_str(&b, ",\"skipped_candidate\":"); b_json(&b, g_skipped[1]);
    b_str(&b, ",\"card_shown\":"); b_json(&b, g_card[0]);
    b_str(&b, ",\"card_shown_candidate\":"); b_json(&b, g_card[1]);
    b_str(&b, ",\"releases\":[");
    for (int i = 0; i < g_rel.n; i++) {
        const UpdRelease *r = &g_rel.v[i];
        if (i) b_str(&b, ",");
        b_str(&b, "{\"tag_name\":"); b_json(&b, r->tag);
        b_str(&b, ",\"name\":"); b_json(&b, r->name);
        b_str(&b, ",\"published_at\":"); b_json(&b, r->published);
        b_str(&b, ",\"created_at\":"); b_json(&b, r->created);
        b_str(&b, ",\"draft\":false,\"prerelease\":false,\"body\":"); b_json(&b, r->notes ? r->notes : "");
        b_str(&b, ",\"assets\":[");
        for (int k = 0; k < r->asset_count; k++) {
            const UpdAsset *a = &r->assets[k];
            if (k) b_str(&b, ",");
            b_str(&b, "{\"name\":"); b_json(&b, a->name);
            b_str(&b, ",\"browser_download_url\":"); b_json(&b, a->url);
            b_str(&b, ",\"size\":"); b_num(&b, (long long)a->size);
            b_str(&b, ",\"digest\":");
            if (a->sha256[0]) { char d[80]; snprintf(d, sizeof d, "sha256:%s", a->sha256); b_json(&b, d); } else b_str(&b, "null");
            b_str(&b, "}");
        }
        b_str(&b, "]}");
    }
    b_str(&b, "]}\n");
    if (b.bad) { free(b.p); return NULL; }
    *len = b.n;
    return b.p;
}

// Writes the state file when something changed. Never called with g_mu held and never on the main or render thread:
// the text is built under g_mu, the file written outside it.
static void state_flush(void) {
    plat_mutex_lock(&g_io);
    for (;;) {
        plat_mutex_lock(&g_mu);
        if (!g_dirty) { plat_mutex_unlock(&g_mu); break; }
        g_dirty = false;
        size_t n = 0;
        char *buf = state_serialize(&n);
        plat_mutex_unlock(&g_mu);
        if (!buf) { rt_log("update: no memory for the state file, not written"); continue; }
        char path[UPD_PATH_CAP + 64];
        plat_file_mkdir_p(g_dir);
        path_of(path, sizeof path, state_name());
        if (!plat_file_write_atomic(path, buf, n)) rt_log("update: could not write %s", path);
        free(buf);
    }
    plat_mutex_unlock(&g_io);
}

static void writer_thread(void *arg) {
    (void)arg;
    for (;;) {
        state_flush();
        plat_mutex_lock(&g_mu);
        if (!g_dirty) { g_writer = false; plat_mutex_unlock(&g_mu); return; }
        plat_mutex_unlock(&g_mu);
    }
}

// Marks the state file stale and has a small thread write it; called with g_mu held (callers may be the render thread).
static void state_dirty_async(void) {
    g_dirty = true;
    if (g_writer) return;
    g_writer = true;
    if (!plat_thread_spawn(writer_thread, NULL, "update-state", 0)) g_writer = false;
}

// A last_check the file can hold only when edited or damaged (not finite, not positive, past the year 9999) counts
// as never.
static int64_t check_time_of(const JNode *lc) {
    if (!lc || lc->type != J_NUM || !isfinite(lc->num) || lc->num <= 0 || lc->num >= 253402300800.0) return 0;
    return (int64_t)lc->num;
}

// Reads the state file into the state. The read and the parse happen outside g_mu, so upd_status on the render thread
// never waits for a parse; only the hand-over takes the lock. last_check counts only with a list that parsed: a time
// without its list would say "checked today" with nothing to show until tomorrow.
static void state_load(void) {
    char path[UPD_PATH_CAP + 64];
    path_of(path, sizeof path, state_name());
    uint64_t sz = 0;
    uint8_t *data = plat_file_read(path, &sz);
    JNode *root = data ? j_parse((const char *)data, (size_t)sz) : NULL;
    if (data && !root) rt_log("update: %s is not valid, ignored", path);
    free(data);
    RelList l = {0};
    bool have_list = false;
    int64_t checked = 0;
    const char *sk[2] = {0}, *cs[2] = {0}, *res = NULL, *le = NULL;
    int64_t attempt = 0;
    if (root) {
        have_list = list_from_json(j_get(root, "releases"), &l);
        if (have_list) checked = check_time_of(j_get(root, "last_check"));
        sk[0] = j_str(root, "skipped");
        sk[1] = j_str(root, "skipped_candidate");
        cs[0] = j_str(root, "card_shown");
        cs[1] = j_str(root, "card_shown_candidate");
        attempt = check_time_of(j_get(root, "last_attempt"));
        res = j_str(root, "last_result");
        le = j_str(root, "last_error");
    }
    UpdFail kind = fail_of_name(res);
    plat_mutex_lock(&g_mu);
    if (have_list) { list_free(&g_rel); g_rel = l; g_list_gen++; g_checked_at = checked; }
    g_saved_attempt = attempt;
    // The saved check failed, after the last good one. Skipped while a check runs: that is the check thread loading
    // the file itself (the setting was turned on in this session), and its own answer replaces the saved one. A
    // rate-limited start then asks once more without waiting out the hour: one refused request, accepted.
    if (kind != UPD_FAIL_NONE && attempt > 0 && attempt >= checked && !g_failed && !g_checking) {
        g_failed = true;
        g_fail_kind = kind;
        g_fail_at = kind == UPD_FAIL_RATE_LIMIT ? attempt : 0;   // only GitHub's limit holds the next start's check back
        copy_str(g_error, sizeof g_error, le ? le : "");
    }
    for (int i = 0; i < 2; i++) {
        if (sk[i] && strlen(sk[i]) < sizeof g_skipped[i]) copy_str(g_skipped[i], sizeof g_skipped[i], sk[i]);
        if (cs[i] && strlen(cs[i]) < sizeof g_card[i]) copy_str(g_card[i], sizeof g_card[i], cs[i]);
    }
    g_loaded = true;
    g_loading = false;
    gen_bump();
    plat_mutex_unlock(&g_mu);
    j_free(root);
}

static void state_load_thread(void *arg) { (void)arg; state_load(); }

// The state file is read once per session, and only while the check is on: at start-up from main.c (upd_init), or,
// when the setting is turned on later, by a thread of its own (upd_status and the title screen's call run on the render
// thread, which must not wait for a parse; the state shows as soon as the thread is done). wait: the caller needs the
// state now (the check thread, before it hands over a new list, so the saved skip and card are never written over).
static void ensure_loaded(bool wait) {
    for (;;) {
        plat_mutex_lock(&g_mu);
        bool done = g_loaded, busy = g_loading;
        if (!done && !busy) g_loading = true;
        plat_mutex_unlock(&g_mu);
        if (done) return;
        if (!busy) {
            if (wait) state_load();
            else if (!plat_thread_spawn(state_load_thread, NULL, "update-load", 0)) {
                // no thread: never a parse on the render thread; the next call tries again
                plat_mutex_lock(&g_mu);
                g_loading = false;
                plat_mutex_unlock(&g_mu);
            }
            return;
        }
        if (!wait) return;
        plat_sleep_ms(5);
    }
}

static void dir_init(void) {
    plat_mutex_lock(&g_mu);
    if (!g_inited) { g_inited = true; set_dir(); }
    plat_mutex_unlock(&g_mu);
}

// From the render thread: the folder, and the state file read in the background if it has not been yet.
static void lazy_init(void) {
    dir_init();
    ensure_loaded(false);
}

void upd_init(void) {
    if (launcher() || setting_off()) return;   // under the launcher the check's state is never touched; Off costs nothing
                                               // (What's new keeps its own record there in both: upd_whats_new_init)
    dir_init();
    ensure_loaded(true);
}

// ---- the check
static bool skipped_locked(const char *tag) {
    const char *s = g_skipped[ver_candidate(tag) != 0];
    return *s && upd_version_cmp(tag, s) <= 0;
}

bool upd_is_skipped(const char *tag) {
    plat_mutex_lock(&g_mu);
    bool s = tag && skipped_locked(tag);
    plat_mutex_unlock(&g_mu);
    return s;
}

bool upd_skip_covers(const char *tag, const char *version) {
    return (!ver_candidate(tag) || ver_candidate(version)) && upd_version_cmp(version, tag) <= 0;
}

void upd_skip(const char *tag) {
    if (!tag || !*tag || strlen(tag) >= sizeof g_skipped[0] || launcher()) return;
    char *s = g_skipped[ver_candidate(tag) != 0];
    plat_mutex_lock(&g_mu);
    if (!*s || upd_version_cmp(tag, s) > 0) {
        copy_str(s, sizeof g_skipped[0], tag);
        gen_bump();
        state_dirty_async();
    }
    plat_mutex_unlock(&g_mu);
}

// The check failed: kept for the status window and saved in the state file. Called on the check thread, which writes
// the file itself before the check counts as done (as succeed does), so a "not checking" state is always on disk.
static void fail(UpdFail kind, const char *why) {
    plat_mutex_lock(&g_mu);
    g_failed = true;
    g_fail_kind = kind;
    g_fail_at = now_s();
    copy_str(g_error, sizeof g_error, why);
    gen_bump();
    g_dirty = true;
    plat_mutex_unlock(&g_mu);
    rt_log("update: check failed: %s", why);
    state_flush();
    plat_mutex_lock(&g_mu);
    g_checking = false;
    gen_bump();
    plat_mutex_unlock(&g_mu);
}

// A good answer: the new list. The check thread writes the file.
static void succeed(RelList *l, const RelPage *page) {
    plat_mutex_lock(&g_mu);
    list_free(&g_rel);
    g_rel = *l;
    g_page = *page;
    g_list_gen++;
    g_checked_at = now_s();
    g_failed = false;
    g_fail_kind = UPD_FAIL_NONE;
    g_error[0] = 0;
    gen_bump();
    g_dirty = true;
    plat_mutex_unlock(&g_mu);
    state_flush();             // this thread is a background one: it writes the file itself
    plat_mutex_lock(&g_mu);
    g_checking = false;
    gen_bump();
    plat_mutex_unlock(&g_mu);
}

static void check_thread(void *arg) {
    bool force = arg != NULL;
    ensure_loaded(true);
    char feed[UPD_PATH_CAP];
    bool test_feed = feed_override(feed, sizeof feed);
    if (!force && !test_feed) {   // the state file may have been read just now: a check it records today stands
        plat_mutex_lock(&g_mu);
        int64_t now = now_s();
        bool due = g_checked_at <= 0 || g_checked_at > now || now - g_checked_at >= UPD_DAY;
        if (!due) { g_checking = false; gen_bump(); }
        plat_mutex_unlock(&g_mu);
        if (!due) return;
    }
    char tmp[UPD_PATH_CAP + 64];
    const char *file = feed;
    bool remote = !test_feed || !strncmp(feed, "https://", 8);
    plat_file_mkdir_p(g_dir);
    plat_mutex_lock(&g_mu);
    g_attempt_at = now_s();   // a real attempt (not one the saved state found not due): Check now's minute counts from here
    gen_bump();
    plat_mutex_unlock(&g_mu);
    FetchJob ans = {0};
    ans.ratelimit_left = -1;
    const char *err = NULL;
    if (remote) {
        path_of(tmp, sizeof tmp, "feed.tmp");
        err = mod_fetch_ex(test_feed ? feed : UPD_FEED_URL, tmp, UPD_FEED_MAX, NULL, NULL, &ans);
        file = tmp;
    } else {
        test_answer(&ans, &err);   // a local test feed standing in for a server's answer
    }
    if (err) {
        char why[160];
        if (ans.status) snprintf(why, sizeof why, "%s (HTTP %d)", err, ans.status);
        else snprintf(why, sizeof why, "%s", err);
        fail(fail_kind_of(&ans), why);
        return;
    }
    uint64_t sz = 0;
    uint8_t *data = plat_file_read(file, &sz);
    if (remote) plat_file_delete(tmp);
    if (!data) { fail(UPD_FAIL_BAD_LIST, "the release list is empty or missing"); return; }
    JNode *root = j_parse((const char *)data, (size_t)sz);
    free(data);
    RelList l;
    if (!root || !list_from_json(root, &l)) { j_free(root); fail(UPD_FAIL_BAD_LIST, "the release list could not be read"); return; }
    RelPage page;
    page_from_json(root, &page);
    j_free(root);
    succeed(&l, &page);
}

bool upd_withdrawn(const char *version, const char *created) {
    if (!*version) return false;
    plat_mutex_lock(&g_mu);
    bool w = page_withdrew(&g_page, version, created);
    plat_mutex_unlock(&g_mu);
    return w;
}

// From when Check now may check again (0: at once): a minute after the last check started, and an hour after GitHub's
// rate limit (the status window says "try again in an hour"). Times ahead of the clock (it was set back) are ignored.
static int64_t check_now_at_locked(int64_t now) {
    int64_t at = 0;
    if (g_attempt_at > 0 && g_attempt_at <= now) at = g_attempt_at + UPD_CHECK_NOW_GAP;
    if (g_failed && g_fail_kind == UPD_FAIL_RATE_LIMIT && g_fail_at > 0 && g_fail_at <= now && g_fail_at + UPD_RETRY > at)
        at = g_fail_at + UPD_RETRY;
    return at > now ? at : 0;
}

static bool start_check(bool force) {
    if (launcher() || setting_off()) return false;
    lazy_init();
    char feed[UPD_PATH_CAP];
    bool test_feed = feed_override(feed, sizeof feed);
    plat_mutex_lock(&g_mu);
    int64_t now = now_s();
    bool due = force || test_feed || g_checked_at <= 0 || g_checked_at > now || now - g_checked_at >= UPD_DAY;
    if (!force && !test_feed && g_failed && g_fail_at <= now && now - g_fail_at < UPD_RETRY) due = false;
    if (force && check_now_at_locked(now)) due = false;
    bool go = due && !g_checking;
    if (go) { g_checking = true; gen_bump(); }
    plat_mutex_unlock(&g_mu);
    if (!go) return false;
    if (!plat_thread_spawn(check_thread, force ? (void *)1 : NULL, "update-check", 0)) {
        // shown at once; it reaches the state file only with the next write (a skip, a card), as any failure would
        plat_mutex_lock(&g_mu);
        g_failed = true;
        g_fail_kind = UPD_FAIL_LOCAL;
        g_fail_at = g_attempt_at = now;
        copy_str(g_error, sizeof g_error, "the check thread did not start");
        g_checking = false;
        gen_bump();
        plat_mutex_unlock(&g_mu);
        rt_log("update: check failed: the check thread did not start");
        return false;
    }
    return true;
}

void upd_title_screen(void) { start_check(false); }
bool upd_check_now(void) {
    bool go = start_check(true);
    rt_log("update: check now%s", go ? "" : " refused (too soon, off, or a check runs)");
    return go;
}
int64_t upd_now(void) { return now_s(); }
int upd_check_now_wait(void) {
    plat_mutex_lock(&g_mu);
    int64_t now = now_s(), at = check_now_at_locked(now);
    plat_mutex_unlock(&g_mu);
    return at ? (int)(at - now) : 0;
}

// ---- snapshot
static __thread struct { UpdRelease *v; int n; uint32_t gen; } t_snap;    // deep copy of the newer releases (gen: UpdStatus.list_gen)
static __thread struct { UpdStatus st; uint32_t gen; unsigned cfg; bool valid; } t_cache;   // the last answer
static void snap_free(void) {
    for (int i = 0; i < t_snap.n; i++) rel_free(&t_snap.v[i]);
    free(t_snap.v); t_snap.v = NULL; t_snap.n = 0; t_snap.gen = 0;
}

static const char *installed_version(void) { return upd_installed_override ? upd_installed_override : rt_port_version; }
static bool installed_is_numeric(void) {
    unsigned long long p[UPD_VER_PARTS];
    return ver_parts(installed_version(), p, UPD_VER_PARTS) > 0;
}

void upd_installed(char *out, size_t n) {
    copy_str(out, n, installed_version());
    upd_version_trim(out);
}

UpdStatus upd_status(void) {
    if (launcher()) { UpdStatus st = {0}; st.state = UPD_LAUNCHER; return st; }
    // The same answer until something changed (a state change bumps g_gen, a settings change cfg_version): the F1
    // menu asks several times a frame.
    unsigned cv = cfg_version();
    uint32_t gen = __atomic_load_n(&g_gen, __ATOMIC_ACQUIRE);
    if (t_cache.valid && t_cache.gen == gen && t_cache.cfg == cv) return t_cache.st;
    UpdStatus st = {0};
    if (setting_off()) { st.state = UPD_OFF; goto done; }
    lazy_init();   // the setting was turned on in this session: the state file is read on a thread of its own
    plat_mutex_lock(&g_mu);
    gen = __atomic_load_n(&g_gen, __ATOMIC_ACQUIRE);
    st.checked_at = g_checked_at;
    st.checking = g_checking;
    st.failed = g_failed;
    st.fail = g_failed ? g_fail_kind : UPD_FAIL_NONE;
    st.attempt_at = g_attempt_at ? g_attempt_at : g_saved_attempt;
    st.check_now_at = check_now_at_locked(now_s());   // fixed times: the snapshot stays right until the state changes
    st.list_gen = g_list_gen * 2 + (cfg_bool("XCX_UPDATE_TEST_BUILDS") != 0);   // the setting changes the list too
    copy_str(st.error, sizeof st.error, g_error);
    const char *inst = installed_version();
    bool comparable = installed_is_numeric();     // "unknown" (no VERSION file) can't be compared: no plate
    // The newer releases this game takes, from the newest one not skipped on (with a candidate skipped, a release under
    // it still shows).
    int at[UPD_KEEP], n = 0;
    const UpdRelease *skipped = NULL;
    if (comparable) for (int i = 0; i < g_rel.n; i++) {
        const UpdRelease *r = &g_rel.v[i];
        if (upd_version_cmp(r->version, inst) <= 0 || !upd_takes(r->tag)) continue;
        if (n || !skipped_locked(r->tag)) at[n++] = i;
        else if (!skipped) skipped = r;
    }
    bool known = g_checked_at > 0;                 // a good list exists, from this session or the state file
    if (known) {
        // What is known decides; a running or failed check does not hide it (offline, the cached list still shows).
        st.state = n > 0 ? UPD_AVAILABLE : UPD_CURRENT;
        if (!n && skipped) copy_str(st.skipped, sizeof st.skipped, skipped->version);
    } else if (g_checking) st.state = UPD_CHECKING;
    else if (g_failed) st.state = UPD_FAILED;
    else st.state = UPD_IDLE;
    if (st.state == UPD_AVAILABLE) {
        if (t_snap.gen != st.list_gen || t_snap.n != n) {   // copied again only when the list or the count changed
            snap_free();
            t_snap.v = calloc((size_t)n + 1, sizeof *t_snap.v);
            for (int i = 0; t_snap.v && i < n; i++) {
                const UpdRelease *s = &g_rel.v[at[i]];
                UpdRelease *d = &t_snap.v[i];
                *d = *s;
                d->notes = window_notes(s->notes);   // the list and the state file keep the whole body
                d->assets = s->asset_count ? malloc((size_t)s->asset_count * sizeof *d->assets) : NULL;
                if (d->assets) memcpy(d->assets, s->assets, (size_t)s->asset_count * sizeof *d->assets);
                else d->asset_count = 0;
                t_snap.n++;
            }
            t_snap.gen = st.list_gen;
        }
        st.count = t_snap.n;
        st.newer = t_snap.v;
        for (int i = 0; i < t_snap.n && !st.critical; i++)
            if (t_snap.v[i].critical) st.critical = &t_snap.v[i];
    }
    plat_mutex_unlock(&g_mu);
done:
    t_cache.st = st; t_cache.gen = gen; t_cache.cfg = cv; t_cache.valid = true;
    return st;
}

// The title card shows once per version: a tag newer than the last one shown is due again.
bool upd_card_due(const char *tag) {
    if (!tag || !*tag || launcher()) return false;
    lazy_init();
    plat_mutex_lock(&g_mu);
    const char *s = g_card[ver_candidate(tag) != 0];
    bool due = !*s || upd_version_cmp(tag, s) > 0;
    plat_mutex_unlock(&g_mu);
    return due;
}

void upd_card_shown(const char *tag) {
    if (!tag || !*tag || strlen(tag) >= sizeof g_card[0] || launcher()) return;
    lazy_init();
    char *s = g_card[ver_candidate(tag) != 0];
    plat_mutex_lock(&g_mu);
    if (!*s || upd_version_cmp(tag, s) > 0) { copy_str(s, sizeof g_card[0], tag); state_dirty_async(); }
    plat_mutex_unlock(&g_mu);
}

const UpdRelease *upd_card_take(const UpdStatus *st) {
    for (int i = 0; i < st->count; i++) {
        if (upd_is_skipped(st->newer[i].tag) || !upd_card_due(st->newer[i].tag)) continue;
        for (int k = i; k < st->count; k++) upd_card_shown(st->newer[k].tag);
        return &st->newer[i];
    }
    return NULL;
}

// ---- What's new: the installed version's notes (Setup's whats-new.json), shown once at the title screen after an update
// Read once at start on the main thread (upd_whats_new_init) and never changed after, so the render thread reads it
// without a lock. The record of the version last started on is update/whats-new-seen.txt: a file of its own, since
// state.json is not read while the check is off and never touched under RecompLauncher, and What's new works in both.
static UpdWhatsNew g_wn;              // the notes; version[0] == 0: none for this version
static UpdWhatsNew *g_wn_earlier;     // the earlier releases' notes in the same file, newest first (heap)
static int g_wn_earlier_count, g_wn_skipped;
static bool g_wn_match;               // the file is the running version's: its earlier releases' notes count
static bool g_wn_loaded;              // and has something to show for that version itself
static int g_wn_due;                  // first start on this version, with notes (atomic; cleared by upd_whats_new_seen)
static char g_wn_running[32];         // the running version without its build part ("0.3.0-rc1" stays as it is)
static const char *g_wn_root;         // tests: the folder standing in for the game folder
static bool g_wn_testing;             // XCX_WHATS_NEW_TEST was set at start: the record goes to its own file

static bool wn_test_file(char *out, size_t cap) { return plat_getenv("XCX_WHATS_NEW_TEST", out, cap) > 0; }
static const char *wn_seen_name(void) { return g_wn_testing ? "whats-new-seen-test.txt" : "whats-new-seen.txt"; }
// The game folder: the exe's (tests set g_wn_root).
static void wn_root(char *out, size_t cap) {
    if (g_wn_root) { copy_str(out, cap, g_wn_root); return; }
    char exe[UPD_PATH_CAP];
    char *s = plat_exe_path(exe, sizeof exe) ? plat_last_sep(exe) : NULL;
    if (s) { *s = 0; copy_str(out, cap, exe); }
    else copy_str(out, cap, ".");
}

// A text of the notes into a field of the window: one too long is cut at a character boundary and logged, never dropped.
static void wn_text(char *dst, size_t cap, const char *s, const char *what) {
    if (!s) s = "";
    copy_str(dst, cap, s);
    if (strlen(s) >= cap) rt_log("update: what's new: %s cut to %zu bytes: %s", what, strlen(dst), dst);
}

// One highlight of the notes into d; false (d untouched) without a title.
static bool wn_highlight(UpdHighlight *d, const JNode *h) {
    const char *title = h ? j_str(h, "title") : NULL;
    if (!title || !*title) return false;
    wn_text(d->title, sizeof d->title, title, "a highlight's title");
    wn_text(d->text, sizeof d->text, j_str(h, "text"), "a highlight's text");   // Markdown: ui/update_ui.cpp
    // a settings key: XCX_ and capitals, digits and _ (ui/update_ui.cpp offers Try it only for one this build has)
    const char *set = j_str(h, "setting");
    bool key = set && !strncmp(set, "XCX_", 4) && strlen(set) < sizeof d->setting;
    for (const char *c = set; key && *c; c++) key = isupper((unsigned char)*c) || isdigit((unsigned char)*c) || *c == '_';
    if (key) copy_str(d->setting, sizeof d->setting, set);
    else if (set && *set) rt_log("update: what's new: %s names no settings key (%s): no Try it", d->title, set);
    const char *opens = j_str(h, "opens");   // one too long names no window: left out, not cut
    if (opens && strlen(opens) < sizeof d->opens) copy_str(d->opens, sizeof d->opens, opens);
    return true;
}

// The first most highlights of a list into d; returns how many. More are logged.
static int wn_highlights(UpdHighlight *d, int most, const JNode *list, const char *what) {
    int titled = 0;
    for (int i = 0; list && list->type == J_ARR && i < list->n; i++) {
        UpdHighlight extra;
        if (wn_highlight(titled < most ? &d[titled] : &extra, &list->kids[i])) titled++;
    }
    if (titled > most) rt_log("update: what's new has %d %s: the first %d are shown", titled, what, most);
    return titled < most ? titled : most;
}

// The list's small items and the release's new mods into out, both in the file's order. A small item that opens a mod's page
// is a mod of a file written by hand in the older shape: it goes with the mods, unless they have it.
static bool wn_mod_known(const UpdWhatsNew *w, const char *id) {
    for (int i = 0; i < w->mod_count; i++) if (!strcmp(w->mod[i].id, id)) return true;
    return false;
}
static void wn_lists(UpdWhatsNew *out, const JNode *also, const JNode *mods) {
    const int na = also && also->type == J_ARR ? also->n : 0, nm = mods && mods->type == J_ARR ? mods->n : 0;
    if (na) out->also = calloc((size_t)na, sizeof *out->also);
    if (na + nm) out->mod = calloc((size_t)(na + nm), sizeof *out->mod);
    if ((na && !out->also) || (na + nm && !out->mod)) { rt_log("update: what's new: out of memory for the lists"); return; }
    for (int i = 0; i < nm; i++) {
        const JNode *m = &mods->kids[i], *text = j_get(m, "text");
        const char *id = j_str(m, "id"), *name = j_str(m, "name");
        UpdMod *d = &out->mod[out->mod_count];
        if (!id || !*id || strlen(id) >= sizeof d->id || !name || !*name || wn_mod_known(out, id)) continue;
        copy_str(d->id, sizeof d->id, id);
        wn_text(d->name, sizeof d->name, name, "a mod's name");
        wn_text(d->tagline, sizeof d->tagline, j_str(m, "tagline"), "a mod's line");
        wn_text(d->author, sizeof d->author, j_str(m, "author"), "a mod's author");
        const char *cover = j_str(m, "cover");   // one too long is no path of a mod's: left out, not cut
        if (cover && strlen(cover) < sizeof d->cover) copy_str(d->cover, sizeof d->cover, cover);
        const JNode *cats = j_get(m, "category");
        for (int k = 0, n = 0; cats && cats->type == J_ARR && k < cats->n && n < 2; k++)
            if (cats->kids[k].type == J_STR && strlen(cats->kids[k].s) < sizeof d->category[0]) copy_str(d->category[n++], sizeof d->category[0], cats->kids[k].s);
        if (text && text->type == J_OBJ && text->n) d->text = calloc((size_t)text->n, sizeof *d->text);
        for (int k = 0; d->text && k < text->n; k++) {
            const JNode *t = &text->kids[k];
            UpdModText *to = &d->text[d->text_count];
            if (t->type != J_OBJ || !t->key || !*t->key || strlen(t->key) >= sizeof to->lang) continue;
            copy_str(to->lang, sizeof to->lang, t->key);
            wn_text(to->name, sizeof to->name, j_str(t, "name"), "a mod's name");
            wn_text(to->tagline, sizeof to->tagline, j_str(t, "tagline"), "a mod's line");
            d->text_count++;
        }
        out->mod_count++;
    }
    for (int i = 0; i < na; i++) {
        UpdHighlight *h = &out->also[out->also_count];
        if (!wn_highlight(h, &also->kids[i])) continue;
        UpdMod *d = &out->mod[out->mod_count];
        const char *id = h->opens + 4;
        if (strncmp(h->opens, "mod:", 4) || !*id || strlen(id) >= sizeof d->id) { out->also_count++; continue; }
        if (!wn_mod_known(out, id)) {
            copy_str(d->id, sizeof d->id, id);
            copy_str(d->name, sizeof d->name, h->title);
            wn_text(d->tagline, sizeof d->tagline, h->text, "a mod's line");
            out->mod_count++;
        }
        memset(h, 0, sizeof *h);
    }
}
static void wn_free(UpdWhatsNew *w) {
    for (int i = 0; i < w->mod_count; i++) free(w->mod[i].text);
    free(w->mod);
    free(w->also);
    free(w->notes);
    memset(w, 0, sizeof *w);
}

// Fills out from one release's notes (installer/whats_new.py: version, notice, highlights, also, mods, sections, contributors, credits).
// False when they are not usable, and then out holds nothing to free. The sections become one Markdown text ("## New" then its lines as bullets) for
// ui/notes_md.
static bool wn_release(const JNode *root, UpdWhatsNew *out, bool *empty) {
    memset(out, 0, sizeof *out);
    *empty = false;
    const char *ver = root ? j_str(root, "version") : NULL;
    if (!ver || !*ver || strlen(ver) >= sizeof out->version) return false;
    copy_str(out->version, sizeof out->version, ver);
    wn_highlight(&out->notice, j_get(root, "notice"));   // notes made before 0.3.0 have none of this, "also" and "mods"
    out->notice.setting[0] = out->notice.opens[0] = 0;
    out->highlight_count = wn_highlights(out->highlight, UPD_WN_CARDS, j_get(root, "highlights"), "highlights");
    wn_lists(out, j_get(root, "also"), j_get(root, "mods"));
    const JNode *people = j_get(root, "contributors");
    for (int i = 0; people && people->type == J_ARR && i < people->n && out->people_count < UPD_WN_PEOPLE; i++) {
        const JNode *p = &people->kids[i];
        if (p->type == J_STR && p->s[0]) wn_text(out->people[out->people_count++], sizeof out->people[0], p->s, "a contributor's name");
    }
    if (people && people->type == J_ARR && people->n > UPD_WN_PEOPLE)
        rt_log("update: what's new names %d contributors: the first %d are shown", people->n, UPD_WN_PEOPLE);
    const JNode *credits = j_get(root, "credits");
    for (int i = 0; credits && credits->type == J_ARR && i < credits->n; i++) {
        const char *name = j_str(&credits->kids[i], "name");
        for (int k = 0; name && k < out->people_count; k++)
            if (!strcmp(out->people[k], name)) {
                wn_text(out->done[k], sizeof out->done[k], j_str(&credits->kids[i], "text"), "a contributor's line");
                wn_text(out->github[k], sizeof out->github[k], j_str(&credits->kids[i], "github"), "a contributor's name");
            }
    }
    Buf b = {0};
    const JNode *secs = j_get(root, "sections");
    for (int i = 0; secs && secs->type == J_ARR && i < secs->n; i++) {
        const JNode *s = &secs->kids[i];
        const char *name = j_str(s, "name");
        const JNode *lines = j_get(s, "lines");
        if (!name || !lines || lines->type != J_ARR || !lines->n) continue;
        b_str(&b, b.n ? "\n## " : "## "); b_str(&b, name); b_str(&b, "\n");
        for (int k = 0; k < lines->n; k++)
            if (lines->kids[k].type == J_STR && lines->kids[k].s[0]) { b_str(&b, "- "); b_str(&b, lines->kids[k].s); b_str(&b, "\n"); }
    }
    if (b.bad) { free(b.p); b.p = NULL; rt_log("update: what's new: out of memory for the notes: only the highlights show"); }
    out->notes = b.p;
    if (!out->notice.title[0] && !out->highlight_count && !out->also_count && !out->mod_count && !out->notes) {   // only Internal changes, say: nothing a player would read; recorded
        rt_log("update: what's new for %s has no highlights and no changes: nothing to show", out->version);
        free(out->mod), free(out->also);
        out->mod = NULL, out->also = NULL;
        *empty = true;
        return false;
    }
    return true;
}

// The notes file's earlier releases (tools/gather_changelog.py with_earlier) into g_wn_earlier, newest first. One that is
// broken, empty, repeated or not older than the file's own release is left out by itself.
static void wn_earlier(const JNode *list, const char *own) {
    if (!list || list->type != J_ARR || !list->n) return;
    g_wn_earlier = calloc(UPD_WN_EARLIER, sizeof *g_wn_earlier);
    for (int i = 0; g_wn_earlier && i < list->n; i++) {
        static UpdWhatsNew one;   // too large for the stack; the notes are read once, on one thread
        bool empty;
        if (list->kids[i].type != J_OBJ || !wn_release(&list->kids[i], &one, &empty)) continue;
        int at = 0;
        while (at < g_wn_earlier_count && upd_version_cmp(g_wn_earlier[at].version, one.version) > 0) at++;
        const bool again = at < g_wn_earlier_count && !upd_version_cmp(g_wn_earlier[at].version, one.version);
        if (!tag_is_stable(one.version) || upd_version_cmp(one.version, own) >= 0 || again || at == UPD_WN_EARLIER) {
            wn_free(&one);
            continue;
        }
        if (g_wn_earlier_count == UPD_WN_EARLIER) wn_free(&g_wn_earlier[--g_wn_earlier_count]);
        memmove(&g_wn_earlier[at + 1], &g_wn_earlier[at], (size_t)(g_wn_earlier_count - at) * sizeof *g_wn_earlier);
        g_wn_earlier[at] = one;
        g_wn_earlier_count++;
    }
}
static void wn_earlier_drop(void) {
    while (g_wn_earlier_count) wn_free(&g_wn_earlier[--g_wn_earlier_count]);
    free(g_wn_earlier);
    g_wn_earlier = NULL;
}
static bool wn_parse(const char *text, size_t n, UpdWhatsNew *out, bool *empty) {
    JNode *root = j_parse(text, n);
    const bool ok = wn_release(root, out, empty);
    if (ok || *empty) wn_earlier(j_get(root, "earlier"), out->version);   // empty: the earlier ones can still be read
    j_free(root);
    return ok;
}

static char *wn_seen_read(void) {
    char path[UPD_PATH_CAP + 64];
    path_of(path, sizeof path, wn_seen_name());
    uint64_t sz = 0;
    char *d = (char *)plat_file_read(path, &sz);
    if (!d) return NULL;
    char *v = calloc(1, sizeof g_wn_running);   // a longer line is no version of ours: it reads as another version
    if (v) { size_t k = 0; for (uint64_t i = 0; i < sz && k < sizeof g_wn_running - 1 && d[i] != '\n' && d[i] != '\r'; i++) v[k++] = d[i]; }
    free(d);
    return v;
}

static void wn_seen_write(void *arg) {
    (void)arg;
    char path[UPD_PATH_CAP + 64], line[sizeof g_wn_running + 1];
    plat_file_mkdir_p(g_dir);
    path_of(path, sizeof path, wn_seen_name());
    int n = snprintf(line, sizeof line, "%s\n", g_wn_running);
    if (!plat_file_write_atomic(path, line, (size_t)n)) rt_log("update: could not write %s", path);
}

static void wn_record(bool now) {
    if (now) wn_seen_write(NULL);
    else if (!plat_thread_spawn(wn_seen_write, NULL, "update-seen", 0)) wn_seen_write(NULL);
}

// What's new off: only "0" (the menu's Off) turns it off.
static bool wn_off(void) { return !strcmp(cfg_value("XCX_WHATS_NEW"), "0"); }

void upd_whats_new_init(bool driven) {
    dir_init();
    copy_str(g_wn_running, sizeof g_wn_running, installed_version());
    g_wn_running[strcspn(g_wn_running, "+")] = 0;   // the build part only: a release candidate is a version of its own
    if (!installed_is_numeric()) return;   // a build with no version number has no notes and nothing to compare
    char test[UPD_PATH_CAP], root[UPD_PATH_CAP], path[UPD_PATH_CAP + 32];
    bool testing = g_wn_testing = wn_test_file(test, sizeof test);
    if (driven && !testing) {   // a test's own notes file is the one way a driven start shows the window
        rt_log("update: what's new: a driven start: not shown, nothing recorded");
        return;
    }
    if (testing) {
        copy_str(path, sizeof path, test);
    } else {
        wn_root(root, sizeof root);
        snprintf(path, sizeof path, "%s/whats-new.json", root);
    }
    uint64_t sz = 0;
    uint8_t *data = plat_file_read(path, &sz);
    bool empty = false;   // valid notes with nothing to show (logged by wn_parse)
    const bool usable = data && wn_parse((const char *)data, (size_t)sz, &g_wn, &empty);
    g_wn_match = false;
    if (usable || empty) {
        // the notes describe this version, exactly as Setup matched them (installer/whats_new.py semver): 0.3.0-rc1's
        // notes never show on 0.3.0 or the other way round, and an older whats-new.json left by hand is ignored. A
        // test's own file is shown whatever version it names
        char want[sizeof g_wn.version];
        copy_str(want, sizeof want, g_wn.version);
        want[strcspn(want, "+")] = 0;
        g_wn_match = testing || !strcmp(want, g_wn_running);
        g_wn_loaded = g_wn_match && usable;
        if (!g_wn_match) rt_log("update: whats-new.json is for %s, not %s: not shown", g_wn.version, g_wn_running);
    } else if (data) {
        rt_log("update: %s is not valid, ignored", path);
    }
    free(data);
    if (!g_wn_loaded) wn_free(&g_wn);
    if (!g_wn_match) wn_earlier_drop();
    char *seen = wn_seen_read();
    // the releases between the version last started on and this one: none when it is this one or a newer one
    g_wn_skipped = 0;
    for (int i = 0; seen && ver_parts(seen, (unsigned long long[UPD_VER_PARTS]){0}, UPD_VER_PARTS) && i < g_wn_earlier_count; i++)
        g_wn_skipped += upd_version_cmp(g_wn_earlier[i].version, seen) > 0;
    bool first = !seen || strcmp(seen, g_wn_running) != 0;   // nothing recorded counts as first (an install
    free(seen);                                                         // from before this record existed)
    if (!first) return;
    if (g_wn_loaded && !wn_off()) {
        __atomic_store_n(&g_wn_due, 1, __ATOMIC_RELEASE);
        rt_log("update: first start on %s: What's new is due", g_wn_running);
    } else {
        wn_record(true);   // nothing to show for this version (no notes, or What's new off): remembered all the same,
                           // so turning the setting on later never brings up an old version's notes
    }
}

const UpdWhatsNew *upd_whats_new(void) { return g_wn_loaded ? &g_wn : NULL; }
const UpdWhatsNew *upd_whats_new_at(int i) {
    if (g_wn_loaded && !i--) return &g_wn;
    return i >= 0 && i < g_wn_earlier_count ? &g_wn_earlier[i] : NULL;
}
int upd_whats_new_skipped(void) { return g_wn_skipped; }

bool upd_whats_new_due(void) { return __atomic_load_n(&g_wn_due, __ATOMIC_ACQUIRE) && !wn_off(); }   // due only with notes

void upd_whats_new_seen(void) {
    if (!__atomic_exchange_n(&g_wn_due, 0, __ATOMIC_ACQ_REL)) return;
    wn_record(false);
}
