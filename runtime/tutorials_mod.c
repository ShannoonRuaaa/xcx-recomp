// The tutorial a mod's folder declares (tutorials_from_mod in tutorials.h; the format: docs/mod-folders.md, "Tutorial"):
// mod.json names the tab, the pages' pictures and the texts, which come from text/ (folder_text.c). The rest is
// tutorials.c's, as for a tutorial written in code. A folder is that of one of our features (tutorials_from_mod) or of a mod
// with no code in the game (tutorials_from_folder).
#include "folder_json.h"
#include "folder_text.h"
#include "host.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "text_clean.h"
#include "tutorials.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PICTURE_MAX = 1024 * 1024, SHOWN = 512, NAME = 64 };   // SHOWN: bytes of a page's text with its words filled in

typedef struct {
    char mod[65], owner[64], id[87];           // mod: the folder
    char name[1 + TUTORIAL_PAGES][NAME];        // the title's text, then each page's
    FolderTextUse use[1 + TUTORIAL_PAGES];
    FolderTexts texts;
    Tutorial t;                                 // its title and texts are the names above: `shown` finds them by address
    char picture[TUTORIAL_PAGES][41];
    char shown[1 + TUTORIAL_PAGES][SHOWN];      // tutorials.c reads all of them before it copies any
    int usable, added, at_start;
    uint32_t made_from;                         // its mod.json: one that can't be used is read again when that changes
} ModTutorial;
static ModTutorial *mods[TUTORIALS_MAX];
static int nmods;

typedef struct { uint32_t hash; char id[87], tab[16], title[NAME], opens[16]; struct { char picture[80], text[NAME]; } page[TUTORIAL_PAGES]; int npages, there; } Declared;

static void read_page(FolderJson *j, Declared *d) {
    char key[NAME], picture[80] = "", text[NAME] = "";
    if (!folder_json_opens(j, '{')) return;
    while (folder_json_member(j, key, sizeof key)) {
        if (!strcmp(key, "picture")) folder_json_string(j, picture, sizeof picture);
        else if (!strcmp(key, "text")) folder_json_string(j, text, sizeof text);
        else folder_json_skip(j);
    }
    if (d->npages < TUTORIAL_PAGES) {
        memcpy(d->page[d->npages].picture, picture, sizeof picture);
        memcpy(d->page[d->npages].text, text, sizeof text);
    }
    d->npages++;
}

static uint32_t hash_of(const char *s, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ (uint8_t)s[i]) * 16777619u;
    return h;
}

// What mod.json says; 0 when it can't be read.
static int read_manifest(const char *dir, Declared *d) {
    char path[PLAT_PATH_MAX], key[NAME];
    uint64_t size = 0;
    const int w = snprintf(path, sizeof path, "%s/mod.json", dir);
    const int64_t have = w > 0 && (size_t)w < sizeof path ? plat_file_size(path) : -1;
    char *s = have > 0 && have <= TUTORIAL_MANIFEST_MAX ? (char *)plat_file_read(path, &size) : NULL;
    if (!s) return 0;
    d->hash = hash_of(s, (size_t)size);
    FolderJson j = folder_json(s, (size_t)size);
    for (folder_json_open(&j, '{'); folder_json_member(&j, key, sizeof key);) {
        if (strcmp(key, "tutorial")) folder_json_skip(&j);
        else if (folder_json_opens(&j, '{'))
            for (d->there = 1; folder_json_member(&j, key, sizeof key);) {
                if (!strcmp(key, "id")) folder_json_string(&j, d->id, sizeof d->id);
                else if (!strcmp(key, "tab")) folder_json_string(&j, d->tab, sizeof d->tab);
                else if (!strcmp(key, "title")) folder_json_string(&j, d->title, sizeof d->title);
                else if (!strcmp(key, "opens")) folder_json_string(&j, d->opens, sizeof d->opens);
                else if (strcmp(key, "pages")) folder_json_skip(&j);
                else if (folder_json_opens(&j, '['))
                    while (folder_json_item(&j)) read_page(&j, d);
            }
    }
    for (int i = 0; i < d->npages && i < TUTORIAL_PAGES; i++) text_clean(d->page[i].picture, 0);   // these two are written in log lines
    text_clean(d->opens, 0);
    const int whole = folder_json_end(&j);   // it still reads the text
    free(s);
    return whole;
}

static int made_of(const char *s, const char *chars) { return *s && !s[strspn(s, chars)]; }

// A baseline JPEG of 704 x 400, all the game's window shows.
static int jpeg_ok(const uint8_t *d, size_t n) {
    if (n < 4 || d[0] != 0xff || d[1] != 0xd8) return 0;
    for (size_t i = 2; i + 9 <= n && d[i] == 0xff;) {
        const unsigned m = d[i + 1];
        if (m == 0xc0) {
            if ((d[i + 5] << 8 | d[i + 6]) != 400 || (d[i + 7] << 8 | d[i + 8]) != 704) return 0;
            for (i += 9; i + 2 <= n; i++)   // its end marker: a file that was cut off would be a black picture
                if (d[i] == 0xff && d[i + 1] == 0xd9) return 1;
            return 0;
        }
        if (m > 0xc0 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc) return 0;
        i += 2 + (size_t)(d[i + 2] << 8 | d[i + 3]);
    }
    return 0;
}

// "tutorial/<name>.jpg" and nothing else: a page can't name a file outside its folder.
static int picture_name_ok(const char *file) {
    static const char top[] = "tutorial/";
    char stem[80] = "";
    const size_t n = strlen(file);
    if (n > sizeof top - 1 + 4 && !strncmp(file, top, sizeof top - 1) && !strcmp(file + n - 4, ".jpg"))
        snprintf(stem, sizeof stem, "%.*s", (int)(n - 4 - (sizeof top - 1)), file + sizeof top - 1);
    return made_of(stem, "abcdefghijklmnopqrstuvwxyz0123456789_-");
}

// Registers a page's picture under a name of its own; 0 when the page shows none.
static int add_picture(const char *mod, const char *dir, const char *file, int page, char name[41]) {
    char path[PLAT_PATH_MAX];
    const int w = snprintf(path, sizeof path, "%s/%s", dir, file);
    uint8_t *data = NULL;
    uint64_t size = 0;
    if (picture_name_ok(file) && w > 0 && (size_t)w < sizeof path) {
        const int64_t have = plat_file_size(path);
        if (have > 0 && have <= PICTURE_MAX) data = plat_file_read(path, &size);
    }
    if (!data || !jpeg_ok(data, (size_t)size)) {
        rt_log("tutorials: %s: \"%s\" is missing, cut off or no baseline JPEG of 704 x 400; its page shows no picture", mod, file);
        free(data);
        return 0;
    }
    snprintf(name, 41, "strm_mod_%08x_%d", hash_of(mod, strlen(mod)), page);
    tutorials_picture(name, data, (size_t)size);   // keeps the bytes for the run
    return 1;
}

// Tutorial.tr: the text of a name of ours in the game's language, its buttons as the game's own tags. Game thread, when the
// tip tables are made.
static const char *shown(const char *name) {
    static const char *const tag[] = {"[ST:icon p1=a ]", "[ST:icon p1=y ]", "[ST:icon p1=pls ]", "[ST:icon p1=mns ]"};   // \001 to \004
    folder_texts_words();   // the game's tables are loaded by now
    for (int k = 0; k < nmods; k++)
        for (int i = 0; i < mods[k]->texts.n; i++) {
            if (mods[k]->use[i].name != name) continue;
            char *out = mods[k]->shown[i];
            size_t n = 0;
            for (const char *s = folder_text(&mods[k]->texts, i); *s;) {
                const char *put = *s >= 1 && *s <= 4 ? tag[*s - 1] : s;
                size_t len = put != s ? strlen(put) : 1;
                if (put == s)
                    while ((s[len] & 0xc0) == 0x80) len++;   // a character whole
                if (n + len >= SHOWN) break;
                memcpy(out + n, put, len);
                n += len, s += put == s ? len : 1;
            }
            out[n] = 0;
            if (mods[k]->t.folder) text_clean(out, 1);   // a player's mod: no characters that hide or turn text around in the game's list
            return out;
        }
    return NULL;
}

// owner: of a mod with no code in the game; NULL for one of our features, whose id in the mod state is its folder's name.
static ModTutorial *load(const char *mod, const char *owner) {
    static const char *const tabs[] = {"combat", "field", "menu", "system"};   // TUTORIAL_COMBAT ... TUTORIAL_SYSTEM
    ModTutorial *m = nmods < TUTORIALS_MAX && strlen(mod) < sizeof m->mod && strlen(owner ? owner : mod) < sizeof m->owner
                         ? calloc(1, sizeof *m) : NULL;
    if (!m) {
        static int said;   // a mod without room is tried at each change of the mods
        if (!said++) rt_log("tutorials: %s: no room for its tutorial (%d in a run)", mod, TUTORIALS_MAX);
        return NULL;
    }
    snprintf(m->mod, sizeof m->mod, "%s", mod);
    snprintf(m->owner, sizeof m->owner, "%s", owner ? owner : mod);
    mods[nmods++] = m;
    Declared d = {0};
    char dir[PLAT_PATH_MAX];
    const char *root = romfs_mods_dir();
    const int w = root ? snprintf(dir, sizeof dir, "%s/%s", root, mod) : -1;
    int tab = 0;
    const char *why = NULL;
    if (w < 0 || (size_t)w >= sizeof dir || !read_manifest(dir, &d)) why = "its mod.json can't be read";
    else if (!d.there) why = "its mod.json declares none";
    else {
        while (tab < 4 && strcmp(d.tab, tabs[tab])) tab++;
        if (owner) snprintf(d.id, sizeof d.id, "mod.%s", owner);
        why = !made_of(d.id, "abcdefghijklmnopqrstuvwxyz0123456789_.-") ? "no good \"id\"" : tab == 4 ? "no such \"tab\""
            : !d.title[0] ? "no \"title\"" : !d.npages ? "no \"pages\"" : NULL;
        if (owner && d.opens[0] && strcmp(d.opens, "start"))
            rt_log("tutorials: %s: \"opens\" is \"start\" or left out, not \"%s\"", mod, d.opens);
        m->at_start = !strcmp(d.opens, "start");
    }
    m->made_from = d.hash;
    if (why) {
        rt_log("tutorials: %s: no tutorial: %s", mod, why);
        return m;
    }
    if (d.npages > TUTORIAL_PAGES) {
        rt_log("tutorials: %s: %d pages, the first %d are shown", mod, d.npages, TUTORIAL_PAGES);
        d.npages = TUTORIAL_PAGES;
    }
    memcpy(m->name[0], d.title, NAME);
    for (int i = 0; i < d.npages; i++) memcpy(m->name[i + 1], d.page[i].text, NAME);
    for (int i = 0; i <= d.npages; i++) m->use[i].name = m->name[i][0] ? m->name[i] : NULL;
    m->texts = (FolderTexts){m->mod, FOLDER_TEXT_GAME, m->use, d.npages + 1, NULL};
    folder_texts_load(&m->texts);
    int n = 0;
    for (int i = 0; i < d.npages; i++) {
        const char *name = m->use[i + 1].name;
        if (!name || folder_text(&m->texts, i + 1) == name) {   // the name itself: there is no such text
            rt_log("tutorials: %s: page %d left out: it has no text", mod, i + 1);
            continue;
        }
        if (add_picture(mod, dir, d.page[i].picture, i + 1, m->picture[n])) m->t.page[n].picture = m->picture[n];
        m->t.page[n++].text = name;
    }
    if (!n) {
        rt_log("tutorials: %s: no tutorial: no page has a text", mod);
        return m;
    }
    memcpy(m->id, d.id, sizeof m->id);
    m->t.owner = m->owner, m->t.folder = owner ? m->mod : NULL, m->t.id = m->id, m->t.title = m->name[0], m->t.category = tab, m->t.npages = n, m->t.tr = shown;
    m->usable = 1;
    return m;
}

int tutorials_from_mod(const char *mod, int add) {
    ModTutorial *m = NULL;
    for (int i = 0; mod && i < nmods && !m; i++)
        if (!strcmp(mods[i]->mod, mod)) m = mods[i];
    if (!m && mod) m = load(mod, NULL);
    if (!m || !m->usable) return 0;
    if (add && !m->added) m->added = 1, tutorials_add(&m->t);
    return 1;
}

int tutorials_from_folder(const char *folder, const char *owner, int *at_start) {
    ModTutorial *m = NULL;
    for (int i = 0; i < nmods && !m; i++)
        if (!strcmp(mods[i]->mod, folder)) m = mods[i];
    if (m && !m->usable) {
        char dir[PLAT_PATH_MAX];
        Declared d = {0};
        const int w = snprintf(dir, sizeof dir, "%s/%s", romfs_mods_dir(), folder);
        if (w > 0 && (size_t)w < sizeof dir) read_manifest(dir, &d);
        if (d.hash == m->made_from) return 0;
        for (int i = 0; i < nmods; i++)   // its place goes to the new one; its texts stay, folder_text.c holds them for the run
            if (mods[i] == m) mods[i] = mods[--nmods], i = nmods;
        m = NULL;
    }
    if (!m) m = load(folder, owner);
    if (!m || !m->usable) return 0;
    if (!m->added) m->added = 1, tutorials_add(&m->t);
    *at_start = m->at_start;
    return 1;
}

// ---- the pages by themselves, for the mod catalog's own viewer: read from the folder when they are asked for, so the mod
// may be off, or installed in this run. Nothing here touches what the game's tip window shows. Menu thread only.

typedef struct {
    char mod[64];
    uint32_t hash;                              // of mod.json: an update of the mod is read as another list
    char name[1 + TUTORIAL_PAGES][NAME];
    FolderTextUse use[1 + TUTORIAL_PAGES];
    FolderTexts texts;                          // folder_text.c keeps it current, so it lives on
} ViewTexts;

int tutorial_view(const char *mod, TutorialView *v) {
    enum { KEPT = 64 };
    static ViewTexts *kept[KEPT];
    static int nkept;
    Declared d = {0};
    char dir[PLAT_PATH_MAX];
    const char *root = romfs_mods_dir();
    memset(v, 0, sizeof *v);
    const int w = root && mod && *mod ? snprintf(dir, sizeof dir, "%s/%s", root, mod) : -1;
    if (w < 0 || (size_t)w >= sizeof dir || !read_manifest(dir, &d) || !d.there) return 0;
    if (d.npages > TUTORIAL_PAGES) d.npages = TUTORIAL_PAGES;
    ViewTexts *t = NULL;
    for (int i = 0; i < nkept && !t; i++)
        if (kept[i]->hash == d.hash && !strcmp(kept[i]->mod, mod)) t = kept[i];
    if (!t) {
        if (nkept == KEPT || strlen(mod) >= sizeof t->mod || !(t = calloc(1, sizeof *t))) return 0;
        snprintf(t->mod, sizeof t->mod, "%s", mod);
        t->hash = d.hash;
        memcpy(t->name[0], d.title, NAME);
        for (int i = 0; i < d.npages; i++) memcpy(t->name[i + 1], d.page[i].text, NAME);
        for (int i = 0; i <= d.npages; i++) t->use[i].name = t->name[i][0] ? t->name[i] : NULL;
        t->texts = (FolderTexts){t->mod, FOLDER_TEXT_MENU, t->use, d.npages + 1, NULL};   // the catalog is in the menu's language
        folder_texts_load(&t->texts);
        kept[nkept++] = t;
    }
    v->texts = &t->texts;
    for (int i = 0; i < d.npages; i++) {
        v->text[v->npages] = i + 1;
        if (!tutorial_view_text(v, v->npages)) continue;   // no such text: the page is left out, as in the game's window
        if (picture_name_ok(d.page[i].picture)) memcpy(v->picture[v->npages], d.page[i].picture, sizeof v->picture[0]);
        v->npages++;
    }
    return v->npages;
}

const char *tutorial_view_text(const TutorialView *v, int page) {
    const FolderTexts *t = (const FolderTexts *)v->texts;
    const int i = page < 0 ? 0 : v->text[page];
    const char *name = t->use[i].name, *s = name ? folder_text(t, i) : NULL;
    return s && s != name && *s ? s : NULL;   // the name itself: there is no such text
}
