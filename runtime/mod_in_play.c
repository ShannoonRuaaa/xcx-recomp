// Whether a mod can be turned on and off while the game runs (mod_in_play.h).
#include "mod_in_play.h"
#include "mod_json.h"
#include "platform/platform.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// What of a mod.json is read again when the enabled mods change, or is only shown ("applies" too: the files decide). Any other key waits for the next start, to be safe.
static const char *const live[] = {"id", "name", "version", "author", "description", "scope", "coop", "requires", "game_versions", "all_or_nothing",
    "flags", "settings", "was", "logic", "draw", "menu", "script", "api", "card", "applies", "depends", "conflicts", "tutorial",
    "credits", "saves_need", "positions", NULL};
// What a start reads.
static const char *const at_start[] = {"romfs", "cheats", "variants", "minimap", "mapscreen", "collectopedia", "mod.ini", "provider.ini", "native", NULL};

static int is_live(const char *key, size_t n) {
    for (int i = 0; live[i]; i++)
        if (strlen(live[i]) == n && !memcmp(live[i], key, n)) return 1;
    return 0;
}

// Each name at the top level is a live one, and there is one.
static int all_live(const char *s, const char *end) {
    int depth = 0, names = 0;
    for (const char *p = s; p < end; p++) {
        if (*p == '"') {
            const char *key = ++p;
            while (p < end && *p != '"') p += *p == '\\' ? 2 : 1;
            if (p >= end) return 0;
            const char *q = p + 1;
            while (q < end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
            if (depth == 1 && q < end && *q == ':' && (names++, !is_live(key, (size_t)(p - key)))) return 0;
        } else if (*p == '{' || *p == '[') depth++;
        else if (*p == '}' || *p == ']') depth--;
    }
    return names && !depth;
}

int mod_in_play(const char *dir) {
    char path[4400];
    for (int i = 0; at_start[i]; i++)
        if (snprintf(path, sizeof path, "%s/%s", dir, at_start[i]) >= (int)sizeof path || plat_fs_kind(path) != PLAT_FS_MISSING) return 0;
    if (snprintf(path, sizeof path, "%s/mod.json", dir) >= (int)sizeof path) return 0;
    uint64_t size = 0;
    const int64_t on_disk = plat_file_size(path);
    char *text = on_disk > 0 && on_disk <= 65536 ? (char *)plat_file_read(path, &size) : NULL;
    if (!text) return 0;
    int str = 0;
    size_t n = 0;
    const char *end = text + size, *api = json_value(text, end, "api", &str, &n);
    const int ok = all_live(text, end) && !(api && !str && n == 1 && *api == '1');   // api 1 has no game events to catch up with
    free(text);
    return ok;
}
