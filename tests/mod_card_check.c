// Reads made-up mods' files into rows for tests/mod_card_test.py: the card reader (runtime/mod_catalog_card.c) and the
// health their needs give them (runtime/mod_catalog_deps.c).
//   mod_card_check rows <mods folder> <language> [+]<id>...   (+: turned on) one "row" line per mod, "log" lines before it
//   mod_card_check paths <path>...                           which picture paths a card may give
//   mod_card_check hostile <mod.json>                         every cut and every changed byte of it
//   mod_card_check hostile-ini <mod.ini>                      the same
#include "mod_catalog_card.h"
#include "mod_catalog_deps.h"
#include "mod_catalog_remote.h"
#include "mod_catalog_source.h"
#include "ui_text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// no list here: what a switch brings along and where a picture is are other tests'
int cat_count(void) { return 0; }
const CatRow *cat_row(int i) { return (void)i, NULL; }
int cat_find(const char *id) { return (void)id, -1; }
int cat_setting_count(void) { return 0; }
const CatSetting *cat_setting(int i) { return (void)i, NULL; }
int cat_set_on(int row, int on) { return (void)row, (void)on, -1; }
int cat_set_on_part(int part, int on) { return (void)part, (void)on, -1; }
int cat_source_file(int row, const char *rel, char *out, size_t cap) { return (void)row, (void)rel, (void)out, (void)cap, 0; }
int cat_remote_path(const char *id, const char *rel, char *out, size_t cap) { return (void)id, (void)rel, (void)out, (void)cap, 0; }

// Only which text it is: tests/mod_catalog_deps_test.py checks the words.
const char *menu_text(UiTextId id) {
    switch (id) {
    case UI_CAT_NEED_MISSING: return "missing %s";
    case UI_CAT_NEED_HAS: return "%s, has %s";
    case UI_CAT_NEED_NO_VERSION: return "%s, no version";
    case UI_CAT_NEED_BAD_RANGE: return "bad range %s";
    case UI_CAT_NEED_CANT_RUN: return "stuck on %s";
    case UI_CAT_CONFLICT: return "clash %s";
    case UI_CAT_VERSION_GE: return ">=%s";
    case UI_CAT_VERSION_FROM_BEFORE: return ">=%s <%s";
    default: return "?";
    }
}

static void warn(void *ctx, const char *what) { printf("log %s: %s\n", (const char *)ctx, what); }

static char *read_all(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    *n = 0;
    if (!f) return NULL;
    char *s = malloc(1 << 20);
    if (s) *n = fread(s, 1, 1 << 20, f);
    fclose(f);
    return s;
}

static void deps(const char *key, const CatDep *d, int n) {
    printf("|%s=", key);
    for (int i = 0; i < n; i++) printf("%s%s(%s)%s=%d", i ? "," : "", d[i].id, d[i].range_bad ? "?" : d[i].range, d[i].name, d[i].state);
}

static void show(const CatRow *r) {
    printf("row %s|name=%s|name_en=%s|author=%s|version=%s|tagline=%s|points=", r->id, r->name, r->name_en, r->author, r->version, r->tagline);
    for (int i = 0; i < r->point_count; i++) printf("%s%s", i ? ";" : "", r->points[i]);
    printf("|cat=%s|cats=", cat_category_id(r->category));
    for (int k = 0, n = 0; k < CAT_CATEGORY_COUNT; k++)
        if (r->cats >> k & 1u) printf("%s%s", n++ ? "," : "", cat_category_id((CatCategory)k));
    printf("|tags=");
    for (int i = 0; i < r->tag_count; i++) printf("%s%s", i ? "," : "", r->tags[i]);
    printf("|cover=%s|icon=%s|shots=", r->cover, r->icon);
    for (int i = 0; i < r->shot_count; i++) printf("%s%s:%s", i ? "," : "", r->shots[i], r->shot_caption[i]);
    printf("|hue=%d|docs=%s|source=%s|support=%s|video=%s|library=%d", r->hue, r->link_docs, r->link_source, r->link_support,
           r->link_video, (r->flags & CAT_F_LIBRARY) != 0);
    printf("|scope=%d|coop=%d|applies=%d", r->scope, r->coop, r->applies);
    deps("needs", r->needs, r->need_count);
    deps("conflicts", r->conflicts, r->conflict_count);
    printf("|health=%d:%s\n", r->health, r->health_why);
}

static int rows(int argc, char **argv) {
    int n = argc - 4;
    CatRow *r = calloc((size_t)(n ? n : 1), sizeof *r);
    if (!r) return 2;
    for (int i = 0; i < n; i++) {
        const int on = argv[4 + i][0] == '+';
        char *id = argv[4 + i] + on, path[1024];
        size_t len;
        cat_card_defaults(&r[i], id);
        r[i].on = on;
        snprintf(path, sizeof path, "%s/%s/mod.json", argv[2], id);
        char *s = read_all(path, &len);
        if (s && !cat_card_json(&r[i], s, len, argv[3], warn, id)) printf("log %s: not JSON\n", id);
        free(s);
        snprintf(path, sizeof path, "%s/%s/mod.ini", argv[2], id);
        s = read_all(path, &len);
        if (s) cat_card_ini(&r[i], s, len, warn, id);
        free(s);
    }
    cat_deps_apply(r, n);
    for (int i = 0; i < n; i++) show(&r[i]);
    free(r);
    return 0;
}

static const unsigned char other[] = {0, 1, '"', '\\', '{', '}', '[', ']', ',', ':', '0', '-', 'e', 'u', 0x7f, 0x80, 0xc3, 0xe2, 0xff};

static int ini_part(const char *s, size_t n) {
    static CatRow r;
    char *part = malloc(n ? n : 1);   // exactly as long, so reading past it shows
    if (!part) return 2;
    memcpy(part, s, n);
    cat_card_defaults(&r, "hostile");
    cat_card_ini(&r, part, n, NULL, NULL);
    free(part);
    return r.need_count > CAT_NEEDS ? 5 : 0;
}
static int hostile_ini(const char *path) {
    size_t n;
    int bad = 0;
    char *s = read_all(path, &n);
    if (!s || !n) return 2;
    for (size_t cut = 0; cut <= n && !bad; cut++) bad = ini_part(s, cut);
    for (size_t at = 0; at < n; at++)
        for (size_t k = 0; k < sizeof other && !bad; k++) {
            const char kept = s[at];
            s[at] = (char)other[k];
            bad = ini_part(s, n);
            s[at] = kept;
        }
    free(s);
    return bad;
}

static int hostile(const char *path) {
    static CatRow r, was;
    size_t n;
    int read = 0, refused = 0;
    char *s = read_all(path, &n);
    if (!s) return 2;
    cat_card_defaults(&was, "hostile");
    for (size_t cut = 0; cut <= n; cut++) {
        char *part = malloc(cut ? cut : 1);   // exactly as long, so reading past it shows
        if (!part) return 2;
        memcpy(part, s, cut);
        r = was;
        const int ok = cat_card_json(&r, part, cut, "fr", NULL, NULL);
        free(part);
        if (ok != (cut == n) || (!ok && memcmp(&r, &was, sizeof r))) return 4;   // half a file is never taken, not even in part
    }
    for (size_t at = 0; at < n; at++)
        for (size_t k = 0; k < sizeof other; k++) {
            const char kept = s[at];
            s[at] = (char)other[k];
            r = was;
            if (cat_card_json(&r, s, n, "fr", NULL, NULL)) read++;
            else refused++;
            if (r.point_count > CAT_POINTS || r.tag_count > CAT_TAGS || r.shot_count > CAT_SHOTS || r.need_count > CAT_NEEDS ||
                r.conflict_count > CAT_NEEDS) return 5;
            s[at] = kept;
        }
    free(s);
    printf("read %d refused %d\n", read, refused);
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 4 && !strcmp(argv[1], "rows")) return rows(argc, argv);
    if (argc >= 2 && !strcmp(argv[1], "paths")) {
        for (int i = 2; i < argc; i++) printf("%d\n", cat_card_path_ok(argv[i]));
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "hostile")) return hostile(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "hostile-ini")) return hostile_ini(argv[2]);
    return 2;
}
