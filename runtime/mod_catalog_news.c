// What's new in an update (mod_catalog_news.h).
#include "mod_catalog_news.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_catalog.h"
#include "mod_catalog_docs.h"
#include "mod_fetch.h"
#include "mod_library.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "sha256.h"
#include "ui_text.h"

void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

enum { NEWS_MAX = CAT_MODS_MAX, NEWS_TEXT = 600 };
enum { WANTED = 100, FETCHED };   // states between the threads, besides CAT_NEWS_*

typedef struct {
    char id[CAT_ID], to[CAT_VERSION], from[CAT_VERSION], lang[16];   // what it was made for
    ModLibFile file;
    int state;             // WANTED: the thread's to fetch; FETCHED: data is the file, the menu's to read
    char *data;
    size_t size;
    char text[NEWS_TEXT];
} News;

static PlatMutex g_lock = PLAT_MUTEX_INIT;
static News g_news[NEWS_MAX];
static int g_news_count, g_running;

// ---- reading one
void cat_news_of(const char *md, size_t n, const char *from, const char *to, char *out, size_t cap) {
    out[0] = 0;
    CatMdDoc *d = malloc(sizeof *d);
    if (!d) return;
    cat_md_parse(d, md, n);
    int start = cat_md_version_heading(d, to), end = cat_md_version_heading(d, from);
    if (start < 0) {   // no heading of its own yet ("Unreleased"): the first one under the title
        for (int i = 0; i < d->block_count && start < 0; i++)
            if (d->blocks[i].type == CAT_MD_H2) start = i;
        if (start < 0) start = 0;
    }
    if (end <= start)   // it doesn't name the installed version, or lists the oldest first: to's own part
        for (end = start + 1; end < d->block_count && !(d->blocks[end].type >= CAT_MD_H1 && d->blocks[end].type <= d->blocks[start].type); end++) {}
    size_t k = 0;
    for (int i = start; i < end && k + 8 < cap; i++) {
        const int type = d->blocks[i].type;
        if (type != CAT_MD_PARA && type != CAT_MD_ITEM && type != CAT_MD_NUMBERED) continue;
        const size_t at = k;
        if (k) out[k++] = ' ';
        const size_t got = cat_md_plain(d, i, out + k, cap - k - 2);
        if (!got) {
            out[k = at] = 0;
            continue;
        }
        k += got;
        for (size_t c = at; c < k; c++)
            if ((unsigned char)out[c] < 0x20) out[c] = ' ';
        const unsigned char last = (unsigned char)out[k - 1];
        if (last < 0x80 && !strchr(".!?:;", last)) out[k++] = '.', out[k] = 0;   // items often have no full stop
    }
    size_t last = k;   // cut: no half character
    while (last && ((unsigned char)out[last - 1] & 0xC0) == 0x80) last--;
    if (last && (unsigned char)out[last - 1] >= 0xC0) {
        const unsigned char lead = (unsigned char)out[last - 1];
        if (k - (last - 1) < (size_t)(lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2)) out[last - 1] = 0;
    }
    free(d);
}

// ---- fetching them

// The file, or NULL. Not the library's own fetch: that one reports to the install under way and stops with it.
static char *fetch(const News *n, size_t *size) {
    char path[4400];
    uint64_t got = 0;
    if (!strncmp(n->file.url, "file:", 5)) snprintf(path, sizeof path, "%s", n->file.url + 5);   // a test's own library
    else {
        // a name the library clears away when the game ends before this does (mod_library.c, cleanup); no id has a ~
        snprintf(path, sizeof path, "%s/.install-news~%s.zip", romfs_mods_dir(), n->id);
        plat_fs_unlink(path);
        const char *err = mod_fetch(n->file.url, path, n->file.size, NULL, NULL);
        if (err) return rt_log("mod news: %s: %s", n->id, err), NULL;
    }
    char *data = (char *)plat_file_read(path, &got);
    if (path[0] && strncmp(n->file.url, "file:", 5)) plat_fs_unlink(path);
    uint8_t sum[32];
    char hex[65];
    Sha256 s;
    sha256_init(&s);
    if (data) sha256_update(&s, data, (size_t)got);
    sha256_final(&s, sum);
    for (int i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", sum[i]);
    if (data && (got != n->file.size || strcmp(hex, n->file.sha256))) {
        rt_log("mod news: %s: not the file the library lists", n->id);
        free(data), data = NULL;
    }
    *size = (size_t)got;
    return data;
}

static void news_thread(void *arg) {
    (void)arg;
    plat_mutex_lock(&g_lock);
    for (int i = 0; i < g_news_count; i++) {
        if (g_news[i].state != WANTED) continue;
        News n = g_news[i];
        plat_mutex_unlock(&g_lock);
        size_t size = 0;
        char *data = fetch(&n, &size);
        plat_mutex_lock(&g_lock);
        News *at = &g_news[i];
        if (at->state != WANTED || strcmp(at->id, n.id) || strcmp(at->file.sha256, n.file.sha256)) free(data);   // made anew meanwhile
        else at->data = data, at->size = size, at->state = data ? FETCHED : CAT_NEWS_OFFLINE;
        i = -1;   // one asked for meanwhile may stand before this one
    }
    g_running = 0;
    plat_mutex_unlock(&g_lock);
}

static void run_locked(void) {
    if (g_running) return;
    g_running = 1;
    if (!plat_thread_spawn(news_thread, NULL, "mod news", 0)) g_running = 0;
}

// ---- the menu's side
int cat_news(int row, char *out, size_t cap) {
    out[0] = 0;
    const CatRow *r = cat_row(row);
    if (!r) return CAT_NEWS_NONE;
    const char *lang = menu_lang() ? menu_lang() : "en";
    plat_mutex_lock(&g_lock);
    News *n = NULL;
    for (int i = 0; i < g_news_count && !n; i++)
        if (!strcmp(g_news[i].id, r->id)) n = &g_news[i];
    if (!n && g_news_count < NEWS_MAX) n = &g_news[g_news_count++], memset(n, 0, sizeof *n);
    int state = CAT_NEWS_NONE;
    if (n) {
        if (strcmp(n->id, r->id) || strcmp(n->to, r->update_version) || strcmp(n->from, r->version) || strcmp(n->lang, lang)) {
            free(n->data);
            memset(n, 0, sizeof *n);
            snprintf(n->id, sizeof n->id, "%s", r->id), snprintf(n->to, sizeof n->to, "%s", r->update_version);
            snprintf(n->from, sizeof n->from, "%s", r->version), snprintf(n->lang, sizeof n->lang, "%s", lang);
            char own[48];
            snprintf(own, sizeof own, "CHANGELOG.%s.md", lang);
            const int listed = modlib_file(r->id, own, &n->file) || modlib_file(r->id, "CHANGELOG.md", &n->file);
            n->state = listed && n->file.size && n->file.size <= CAT_DOC_BYTES ? WANTED : CAT_NEWS_NONE;
        }
        if (n->state == WANTED) run_locked();
        if (n->state == FETCHED) {
            cat_news_of(n->data, n->size, n->from, n->to, n->text, sizeof n->text);
            free(n->data), n->data = NULL;
            n->state = n->text[0] ? CAT_NEWS_HERE : CAT_NEWS_NONE;
        }
        state = n->state == WANTED ? CAT_NEWS_READING : n->state;
        if (state == CAT_NEWS_HERE) snprintf(out, cap, "%s", n->text);
    }
    plat_mutex_unlock(&g_lock);
    return state;
}

void cat_news_again(void) {
    plat_mutex_lock(&g_lock);
    for (int i = 0; i < g_news_count; i++)
        if (g_news[i].state == CAT_NEWS_OFFLINE) g_news[i].state = WANTED;
    plat_mutex_unlock(&g_lock);
}
