// What's new in an update (runtime/mod_catalog_news.c) on made-up change lists and a made-up library, for
// tests/mod_catalog_news_test.py. The downloading thread runs when the check says so. Prints "ok", or names what failed and returns 1.
#include "../runtime/mod_catalog_docs.c"
#include "../runtime/mod_catalog_news.c"

#include "../runtime/ui_text.h"
const char *menu_text(UiTextId id) { (void)id; return ""; }   // mod_catalog_text.c has it in lines this doesn't ask for

static int failed;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s (line %d)\n", what, __LINE__); failed = 1; } } while (0)
#define SAYS(got, want) do { if (strcmp(got, want)) { printf("FAIL line %d: \"%s\", not \"%s\"\n", __LINE__, got, want); failed = 1; } } while (0)

static CatRow rows[2];
static const char *listed_name, *served, *lang = "en";
static char sum[65];
static uint64_t listed_size;
static int served_n, threads;
static PlatThreadFn waiting;
void rt_log(const char *fmt, ...) { (void)fmt; }
const CatRow *cat_row(int i) { return i >= 0 && i < 2 ? &rows[i] : NULL; }
const char *menu_lang(void) { return lang; }
const char *romfs_mods_dir(void) { return "mods"; }
int cat_card_path_ok(const char *p) { return p[0] != 0; }
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
int plat_thread_spawn(PlatThreadFn fn, void *arg, const char *name, size_t stack) { (void)arg, (void)name, (void)stack; waiting = fn; return ++threads; }
int plat_fs_unlink(const char *path) { (void)path; return 0; }
const char *mod_fetch(const char *url, const char *path, uint64_t max, FetchProgress p, void *ctx) { (void)url, (void)path, (void)max, (void)p, (void)ctx; return NULL; }
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    (void)path;
    served_n++;
    if (!served) return NULL;
    *size = strlen(served);
    return (uint8_t *)strdup(served);
}
int modlib_file(const char *id, const char *name, ModLibFile *out) {
    if (!listed_name || strcmp(id, "pack") || strcmp(name, listed_name)) return 0;
    snprintf(out->url, sizeof out->url, "file:x/%s", name), snprintf(out->sha256, sizeof out->sha256, "%s", sum), out->size = listed_size;
    return 1;
}
static void hosts(const char *name, const char *md) {
    listed_name = name, served = md, listed_size = strlen(md);
    uint8_t d[32];
    Sha256 s;
    sha256_init(&s), sha256_update(&s, md, listed_size), sha256_final(&s, d);
    for (int i = 0; i < 32; i++) snprintf(sum + i * 2, 3, "%02x", d[i]);
}
static void download(void) { PlatThreadFn f = waiting; waiting = NULL; if (f) f(NULL); }

static const char *of(const char *md, const char *from, const char *to) {
    static char t[600];
    cat_news_of(md, strlen(md), from, to, t, sizeof t);
    return t;
}
static const char *kList = "# Changes\n\n## 1.4.0\n\n### Added\n\n- Fog in Noctilum\n- **Rain** no longer stops in caves.\n\n## 1.3.5 - 2026\n\nFaster!\n\n"
                           "## 1.3.0\n\n- Old\n\n## 1.2.0\n\n- Older\n";

int main(void) {
    SAYS(of(kList, "1.3.0", "1.4.0"), "Fog in Noctilum. Rain no longer stops in caves. Faster!");   // all versions between
    SAYS(of(kList, "1.3.5", "1.4.0"), "Fog in Noctilum. Rain no longer stops in caves.");
    SAYS(of(kList, "1.0", "1.4.0"), "Fog in Noctilum. Rain no longer stops in caves.");   // the installed one isn't named
    SAYS(of(kList, "1.3.0", "1.5.0"), "Fog in Noctilum. Rain no longer stops in caves. Faster!");   // the new one isn't: from the top
    SAYS(of("## 1.0\n\nFirst\n\n## 1.1\n\nSecond\n", "1.0", "1.1"), "Second.");   // the oldest first
    SAYS(of("", "1", "2"), "");
    SAYS(of("## 2\n\n## 1\n\n- x\n", "1", "2"), "");
    char long_one[3000] = "## 2\n\n";
    for (int i = 0; i < 400; i++) strcat(long_one, "\xD0\xB6\xD0\xB6 ");
    const char *cut = of(long_one, "1", "2");
    CHECK(strlen(cut) < 600 && strlen(cut) > 500, "cut to its room");
    int whole = 1;
    for (const unsigned char *c = (const unsigned char *)cut; *c; c++)
        if (*c == 0xD0 && c[1] != 0xB6) whole = 0;
    CHECK(whole, "no half character");

    char t[600];
    snprintf(rows[0].id, CAT_ID, "pack"), snprintf(rows[1].id, CAT_ID, "linked");
    snprintf(rows[0].version, CAT_VERSION, "1.3.0"), snprintf(rows[0].update_version, CAT_VERSION, "1.4.0");
    CHECK(cat_news(1, t, sizeof t) == CAT_NEWS_NONE && !threads, "a mod the library doesn't host: nothing is fetched");
    hosts("CHANGELOG.md", kList);
    CHECK(cat_news(0, t, sizeof t) == CAT_NEWS_READING && cat_news(0, t, sizeof t) == CAT_NEWS_READING && threads == 1, "one download");
    download();
    CHECK(cat_news(0, t, sizeof t) == CAT_NEWS_HERE, "here");
    SAYS(t, "Fog in Noctilum. Rain no longer stops in caves. Faster!");
    CHECK(cat_news(0, t, sizeof t) == CAT_NEWS_HERE && served_n == 1, "kept");

    snprintf(rows[0].update_version, CAT_VERSION, "1.5.0");   // the library has a newer one still; it can't be reached
    served = NULL;
    CHECK(cat_news(0, t, sizeof t) == CAT_NEWS_READING, "read anew");
    download();
    CHECK(cat_news(0, t, sizeof t) == CAT_NEWS_OFFLINE && !waiting, "not again and again");
    cat_news_again(), served = "not what is listed";
    CHECK(cat_news(0, t, sizeof t) == CAT_NEWS_READING, "tried again");
    download();
    CHECK(cat_news(0, t, sizeof t) == CAT_NEWS_OFFLINE, "another file than the listed one isn't shown");

    lang = "ru", hosts("CHANGELOG.ru.md", "## 1.5.0\n\nTranslated\n");
    CHECK(cat_news(0, t, sizeof t) == CAT_NEWS_READING, "in the menu's language");
    download(), cat_news(0, t, sizeof t);
    SAYS(t, "Translated.");
    if (!failed) puts("ok");
    return failed;
}
