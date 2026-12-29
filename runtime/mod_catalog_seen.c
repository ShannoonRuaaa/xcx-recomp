// The record of the mods the player knows (mod_catalog_seen.h).
#include "mod_catalog_seen.h"
#include "mod_catalog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char key[CAT_SEEN_KEY], version[CAT_VERSION]; } Entry;
static Entry *list;
static int count, room, state;
#define ENTRIES_MAX 4096   // far more than the catalog has rows: a bound for a file that isn't ours

static Entry *find(const char *key) {
    for (int i = 0; i < count; i++)
        if (!strcmp(list[i].key, key)) return &list[i];
    return NULL;
}

// key's entry, a new one with no version when there is none yet; NULL when it doesn't fit.
static Entry *entry(const char *key) {
    Entry *e = find(key);
    if (e || !key[0] || strlen(key) >= CAT_SEEN_KEY || count >= ENTRIES_MAX) return e;
    if (count == room) {
        const int more = room ? room * 2 : 64;
        Entry *bigger = realloc(list, (size_t)more * sizeof *list);
        if (!bigger) return NULL;
        list = bigger, room = more;
    }
    e = &list[count++];
    snprintf(e->key, sizeof e->key, "%s", key);
    e->version[0] = 0;
    return e;
}

int cat_seen_state(void) { return state; }
void cat_seen_state_set(int s) { state = s; }

// The next line of the text into out (cap bytes), without its end; 0 when there is none, it is too long or holds a NUL.
static int next_line(const char **at, const char *stop, char *out, size_t cap) {
    const char *end = *at < stop ? memchr(*at, '\n', (size_t)(stop - *at)) : NULL;
    size_t n = end ? (size_t)(end - *at) : 0;
    if (!end || n >= cap || memchr(*at, 0, n)) return 0;
    memcpy(out, *at, n);
    if (n && out[n - 1] == '\r') n--;   // saved by an editor
    out[n] = 0;
    *at = end + 1;
    return 1;
}

int cat_seen_parse(const char *text, size_t n) {
    const char *at = text, *stop = text + n;
    char line[CAT_SEEN_KEY + CAT_VERSION + 2], more;
    int mods, all, ok = next_line(&at, stop, line, sizeof line) && sscanf(line, "mods-seen 1 %d %d%c", &mods, &all, &more) == 2 && (all == 0 || all == 1);
    count = 0;
    while (ok && at < stop) {
        char *tab = next_line(&at, stop, line, sizeof line) ? strchr(line, '\t') : NULL;
        ok = tab != NULL;
        if (!ok) break;
        *tab++ = 0;
        ok = strlen(tab) < CAT_VERSION && !strchr(tab, '\t') && !find(line);
        Entry *e = ok ? entry(line) : NULL;
        if (e) snprintf(e->version, sizeof e->version, "%s", tab);
        ok = e != NULL;
    }
    ok = ok && count == mods;
    if (!ok) count = 0;
    state = !ok ? CAT_SEEN_NONE : all ? CAT_SEEN_ALL : CAT_SEEN_NO_LIST;
    return ok;
}

const char *cat_seen_version(const char *key) {
    const Entry *e = find(key);
    return e ? e->version : NULL;
}

int cat_seen_set(const char *key, const char *version) {
    char v[CAT_VERSION];
    snprintf(v, sizeof v, "%s", version);
    for (char *c = v; *c; c++)
        if ((unsigned char)*c < ' ') *c = ' ';   // a version is the author's text: it must not end its line
    Entry *e = find(key);
    if (e && !strcmp(e->version, v)) return 0;
    if (!e) e = entry(key);
    if (!e) return 0;
    memcpy(e->version, v, sizeof v);
    return 1;
}

char *cat_seen_text(size_t *n) {
    char *out = malloc((size_t)count * sizeof *list + 64);
    *n = 0;
    if (!out) return NULL;
    *n = (size_t)sprintf(out, "mods-seen 1 %d %d\n", count, state == CAT_SEEN_ALL);
    for (int i = 0; i < count; i++) *n += (size_t)sprintf(out + *n, "%s\t%s\n", list[i].key, list[i].version);
    return out;
}
