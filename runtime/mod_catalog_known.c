// What we know of installed mods whose own files don't say it (mod_catalog_known.h).
#include "mod_catalog_known.h"

#include "mod_catalog_part_names.h"
#include "mod_catalog_withdrawn.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "sha256.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- the list. An entry's parts are romfs mods without a mod.json, installed as mods/<entry>.<part>/. traits
// of the entry hold for all of its parts.
typedef struct {
    const char *part, *name;   // the part's id in the library, and its name there
    unsigned traits;           // beside the entry's
    const char *file;          // under romfs/: one the part has, of size bytes with this SHA-256, to know a copy put in by hand
    int64_t size;
    const char *sha256;
} KnownPart;

static const KnownPart tweaks[] = {
    {"all", "All tweaks", CAT_TRAIT_CHEATS, "bdat/common.bdat", 7106852, "7570f67850aad5f1c68558da64baf4d5bd17fe61791141c11d152bc5e15aed3a"},
    {"probe", "Probe tweak", CAT_TRAIT_CHEATS, "bdat/common/ITM_BeaconList.json", 24004, "6dda32a8d6faa2eccaa42f9a2c92b207e0d3b931b50a404a3cce1bacdb574933"},
    {"treasure-sensor", "Treasure sensor up", CAT_TRAIT_CHEATS, "bdat/common/BTL_Enhance.json", 2487546, "09de5944050b2710548be517fb74162fa2b6c84f962f1d13937ed0d5517f0eb8"},
    {"timeattack", "Time attack and support mission tweaks", 0, "bdat/common/SCL_SquadQuestList.json", 239523, "eb0c5863b62276ea24b5b62451fc28899dc0b620f8f6714a3b72ef589fcc45bd"},
    {"appendages", "Target appendages more", 0, "bdat/common/BTL_ArtsList.json", 314732, "a6644f967dd90315c06bece811a77c07aedc301cfdf7120ac08f9bc3e3f81254"},
    {"multiguns", "More multiguns", 0, "bdat/common/WPN_PcList.json", 2572179, "e05d535f320e8ffb3c0de975ef8736f79b198f0ab971a4087bae646ac670f565"},
    {"missions", "Earlier missions", 0, "bdat/common/FLD_GameCondition.json", 4737487, "2e3c207aeada8d2602664d7b8f23b51a892629950b9caabe57c3f12dd34ac718"},
};
static const struct {
    const char *entry, *page;   // the library's id, and the address its files come from
    unsigned traits;
    const KnownPart *parts;
    int count;
} known[] = {
    {"fhav6x-tweaks", "nexusmods.com/xenobladechroniclesx/mods/10", CAT_TRAIT_NO_COOP, tweaks, (int)(sizeof tweaks / sizeof *tweaks)},
};
enum { KNOWN = sizeof known / sizeof *known };

static int entry_at(const char *entry) {
    for (int k = 0; k < KNOWN; k++)
        if (!strcmp(known[k].entry, entry)) return k;
    return -1;
}
static unsigned part_traits(int k, const char *part) {
    for (int i = 0; i < known[k].count; i++)
        if (!strcmp(known[k].parts[i].part, part)) return known[k].traits | known[k].parts[i].traits;
    return known[k].traits;
}

unsigned cat_known_entry(const char *entry) {
    const int k = entry ? entry_at(entry) : -1;
    if (k < 0) return 0;
    unsigned t = known[k].traits;
    for (int i = 0; i < known[k].count; i++) t |= known[k].parts[i].traits;
    return t;
}

void cat_known_parts(const char *entry, unsigned trait, char *out, size_t cap) {
    const int k = entry ? entry_at(entry) : -1;
    size_t n = 0;
    if (cap) out[0] = 0;
    for (int i = 0; k >= 0 && i < known[k].count; i++) {
        if (!(known[k].parts[i].traits & trait) || cat_withdrawn(entry, known[k].parts[i].part)) continue;
        const char *own = cat_part_name(entry, known[k].parts[i].part);
        const int m = snprintf(out + n, cap - n, "%s%s", n ? ", " : "", own ? own : known[k].parts[i].name);
        if (m < 0 || (size_t)m >= cap - n) { out[n] = 0; return; }   // whole names only
        n += (size_t)m;
    }
}

// ---- library.ini
static void ini_word(const char *text, const char *key, char *out, size_t cap) {
    const size_t kn = strlen(key);
    out[0] = 0;
    for (const char *p = text; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : NULL) {
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, key, kn)) continue;
        const char *v = p + kn;
        while (*v == ' ' || *v == '\t') v++;
        if (*v++ != '=') continue;
        while (*v == ' ' || *v == '\t') v++;
        size_t n = strcspn(v, "\r\n");
        while (n && (v[n - 1] == ' ' || v[n - 1] == '\t')) n--;
        snprintf(out, cap, "%.*s", (int)n, v);
        return;
    }
}

// The page an address names: the host's own name or www., then the path, which ends there or goes on with ? # or /.
static int is_page(const char *url, const char *page) {
    const size_t n = strlen(page);
    if (strncmp(url, "https://", 8)) return 0;
    url += 8;
    if (!strncmp(url, "www.", 4)) url += 4;
    return !strncmp(url, page, n) && (!url[n] || strchr("?#/", url[n]));
}

// ---- a folder put in by hand
// Whether the file is the listed one. What a file of that size was is kept while the file stays as it is.
static int is_file(const char *path, const KnownPart *p) {
    static PlatMutex lock = PLAT_MUTEX_INIT;
    static struct { char path[600]; int64_t mtime; int same; } seen[16];
    static int next;
    int64_t size = 0, mtime = 0;
    if (!plat_file_stat(path, &size, &mtime) || size != p->size) return 0;
    const int keep = strlen(path) < sizeof seen[0].path;
    int same = -1;
    plat_mutex_lock(&lock);
    for (int i = 0; keep && i < 16; i++)
        if (seen[i].mtime == mtime && !strcmp(seen[i].path, path)) same = seen[i].same;
    plat_mutex_unlock(&lock);
    if (same >= 0) return same;
    uint64_t n = 0;
    uint8_t *data = plat_file_read(path, &n), hash[32];
    if (!data) return 0;
    char hex[65];
    sha256(data, (size_t)n, hash);
    free(data);
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", hash[i]);
    same = !strcmp(hex, p->sha256);
    if (keep) {
        plat_mutex_lock(&lock);
        snprintf(seen[next].path, sizeof seen[next].path, "%s", path);
        seen[next].mtime = mtime, seen[next].same = same, next = (next + 1) % 16;
        plat_mutex_unlock(&lock);
    }
    return same;
}

unsigned cat_known_traits(const char *id) {
    char path[4400], word[200], part[65] = "";
    const char *root = romfs_mods_dir();
    if (!root || !id) return 0;
    snprintf(path, sizeof path, "%s/%s/library.ini", root, id);
    uint64_t n = 0;
    char *ini = (char *)plat_file_read(path, &n);
    unsigned traits = 0;
    int k = -1, listed = 0;   // listed: a library's list gave it, with its page
    if (ini) {
        ini_word(ini, "coop", word, sizeof word);
        if (!strcmp(word, "never")) traits |= CAT_TRAIT_NO_COOP;
        ini_word(ini, "group", word, sizeof word);
        k = entry_at(word);
        ini_word(ini, "part", part, sizeof part);
        ini_word(ini, "source", word, sizeof word);
        if (!strcmp(word, "merge")) traits |= CAT_TRAIT_NO_COOP;
        listed = !strcmp(word, "library") || !strncmp(word, "https://", 8);
        for (int i = 0; i < KNOWN && k < 0; i++)
            if (is_page(word, known[i].page)) k = i;
        free(ini);
    }
    for (int i = 0; i < KNOWN && k < 0; i++) {   // the folder's name, whatever became of its library.ini
        const size_t m = strlen(known[i].entry);
        if (!strncmp(id, known[i].entry, m) && (!id[m] || id[m] == '.')) k = i, snprintf(part, sizeof part, "%s", id[m] ? id + m + 1 : "");
    }
    if (k >= 0 && part[0]) return traits | part_traits(k, part);
    if (k >= 0) traits |= known[k].traits;
    if (k < 0 && listed) return traits;
    static const char *const roots[] = {"romfs", "romfs/mod"};   // where a mod's game files are (romfs_mods.c)
    for (int r = 0; r < 2; r++) {
        snprintf(path, sizeof path, "%s/%s/%s/bdat", root, id, roots[r]);
        if (plat_fs_kind(path) != PLAT_FS_DIR) continue;
        for (int e = 0; e < KNOWN; e++)
            for (int i = 0; i < known[e].count; i++) {
                snprintf(path, sizeof path, "%s/%s/%s/%s", root, id, roots[r], known[e].parts[i].file);
                if (is_file(path, &known[e].parts[i])) traits |= known[e].traits | known[e].parts[i].traits;
            }
    }
    return traits;
}
