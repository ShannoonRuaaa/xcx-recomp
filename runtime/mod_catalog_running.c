// What the mods that run in this session mean for all of it (mod_catalog_running.h). It reads the mods' cards itself: the
// catalog's rows are built only while its window is in use, on the menu's side.
#include "mod_catalog_running.h"

#include "builtin_mods.h"
#include "host.h"
#include "mod_catalog_known.h"
#include "mod_catalog_source.h"
#include "mod_in_play.h"
#include "mod_limits.h"
#include "mod_room.h"
#include "mod_settings.h"
#include "platform/platform.h"
#include "romfs_mods.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// What a mod says of itself, a bit each (CAT_TRAIT_*): its mod.json and mod.ini, then what is known of it otherwise
// (mod_catalog_known.h). id: its folder. *live as cat_card_traits gives it. A built-in mod's card is the one this build ships. A file that can't be
// read says nothing: one unreadable mod never closes co-op.
enum { TRAITS = 2 };
static unsigned mod_says(const char *id, int *live) {
    const unsigned char *own = NULL;
    size_t own_size = 0;
    *live = 0;
    if (builtin_mods_file(id, "mod.json", &own, &own_size)) return cat_card_traits((const char *)own, own_size, live);
    const char *root = romfs_mods_dir();
    char path[4300];
    uint64_t size = 0;
    if (!root || snprintf(path, sizeof path, "%s/%s/mod.json", root, id) >= (int)sizeof path) return 0;
    char *file = (char *)plat_file_read(path, &size);
    unsigned says = file && size <= MOD_LIMIT_JSON_BYTES ? cat_card_traits(file, (size_t)size, live) : 0;
    free(file);
    snprintf(path, sizeof path, "%s/%s/mod.ini", root, id);
    file = (char *)plat_file_read(path, &size);
    if (file && cat_ini_no_coop(file, (size_t)size)) says |= CAT_TRAIT_NO_COOP;
    free(file);
    return says | cat_known_traits(id);
}

int mod_room_never(const char *folder) {
    int live;
    return (mod_says(folder, &live) & CAT_TRAIT_NO_COOP) != 0;
}

// ---- script mods: they start and stop while the game runs too (runtime/mods.c). The cards are read when the mods changed or another
// script runs, and what one was found to say counts for as long as its script runs, whatever its file says since. A script whose
// mod.json is left out as a data mod changes nothing (mod_game_let_in), so that is asked at each look.
static void scripts_running(int mods_changed, const char *found[TRAITS]) {
    static char ids[MOD_UI_MAX][65], now[MOD_UI_MAX][65];   // in the order of the script host's list
    static unsigned char says[MOD_UI_MAX], fresh[MOD_UI_MAX];
    static int count;
    const int n = mod_ui_running(now, MOD_UI_MAX);
    int same = n == count && !mods_changed;
    for (int i = 0; i < n && same; i++) same = !strcmp(ids[i], now[i]);
    if (!same) {
        for (int i = 0, live; i < n; i++) {
            fresh[i] = (unsigned char)mod_says(now[i], &live);
            for (int k = 0; k < count; k++)
                if (!strcmp(ids[k], now[i])) fresh[i] |= says[k];
        }
        memcpy(ids, now, sizeof ids), memcpy(says, fresh, sizeof says), count = n;
    }
    for (int t = 0; t < TRAITS; t++) found[t] = NULL;
    for (int i = 0; i < count; i++) {
        if (!says[i]) continue;
        // one that a co-op room keeps out waits and doesn't count, but a script that was in before runs on: the room is what has to wait
        const int unmet = romfs_mods_unmet(ids[i], NULL, 0);
        if (unmet && !(unmet == ROMFS_MOD_ROOM && mod_ui_started(ids[i]))) continue;
        for (int t = 0; t < TRAITS; t++)
            if (says[i] >> t & 1 && !found[t]) found[t] = ids[i];
    }
}

// ---- game-file mods, and those with no script and no game files
// Whether what the game started with of it stays until the game ends. One whose parts all come and go with its switch leaves nothing. What
// was once found to stay does, whatever its folder holds since: the game may have read it.
static int stays(const char *id) {
    static char found[ROMFS_MODS_MAX][65];
    static int count;
    for (int i = 0; i < count; i++)
        if (!strcmp(found[i], id)) return 1;
    const unsigned char *own;
    size_t size;
    char dir[4300];
    const char *root = romfs_mods_dir();
    if (root && snprintf(dir, sizeof dir, "%s/%s", root, id) < (int)sizeof dir && !builtin_mods_file(id, "mod.json", &own, &size) && mod_in_play(dir)) return 0;
    if (count < ROMFS_MODS_MAX) snprintf(found[count++], sizeof found[0], "%s", id);
    return 1;
}
static unsigned next_start;   // what those that are on say: they run at the next start

static void data_running(const char *found[TRAITS]) {
    static char ids[ROMFS_MODS_MAX][65], started[TRAITS][65], now[TRAITS][65];   // started: one the game started with, "" for none
    const int n = romfs_mods_enabled(ids, ROMFS_MODS_MAX);
    // the list is still the one the data tables were read with, or they are not read yet: these are what runs. Once it
    // changed, what the game started with stays as it was last seen.
    const int start = !romfs_mods_list_changed();
    if (start) memset(started, 0, sizeof started);
    memset(now, 0, sizeof now), next_start = 0;
    for (int i = 0; i < n; i++) {
        int live;
        const unsigned says = mod_says(ids[i], &live);
        next_start |= says;
        const int kept = start && says && stays(ids[i]);
        for (int t = 0; t < TRAITS; t++) {
            if (!(says >> t & 1)) continue;
            if (kept) {
                if (!started[t][0]) memcpy(started[t], ids[i], sizeof started[t]);
            } else if (!now[t][0] && (start || live || romfs_mod_changed(ids[i]) != 2)) {   // 2: its data tables wait for the next start
                memcpy(now[t], ids[i], sizeof now[t]);
            }
        }
    }
    for (int t = 0; t < TRAITS; t++) found[t] = started[t][0] ? started[t] : now[t][0] ? now[t] : NULL;
}

// The scripts that are on (enabled.txt), running or not: what they say counts from the next start. The list is read as
// the menu shows it (mod_library.c), which forgives a space the script host doesn't. A script left out by its mod.json won't start. The list
// is read again at most once a second, and the cards only when it or the mods changed. Under traits_running's lock.
static unsigned scripts_next(uint32_t mods) {
    static char *seen;
    static uint32_t mods_seen;
    static uint64_t looked;
    static unsigned says;
    const uint64_t now = plat_now_ms();
    if (looked && now - looked < 1000 && mods == mods_seen) return says;
    const char *root = romfs_mods_dir();
    char path[4300];
    uint64_t size = 0;
    if (!root || snprintf(path, sizeof path, "%s/enabled.txt", root) >= (int)sizeof path) return 0;
    char *list = (char *)plat_file_read(path, &size);   // ends in a 0
    int64_t there, mtime;
    if (!list && seen && plat_file_stat(path, &there, &mtime)) return looked = now, says;   // held by another program: as it last was
    if (!looked || mods != mods_seen || !seen != !list || (list && strcmp(list, seen))) {
        says = 0;
        for (const char *p = list; p && *p;) {
            size_t line = strcspn(p, "\r\n"), len = line;
            while (len && p[len - 1] == ' ') len--;
            char id[65];
            int live;
            if (len && len < sizeof id && *p != '#') {
                snprintf(id, sizeof id, "%.*s", (int)len, p);
                const int unmet = romfs_mods_unmet(id, NULL, 0);
                if (!unmet || unmet == ROMFS_MOD_ROOM) says |= mod_says(id, &live);   // the next start has no room yet
            }
            p += line, p += strspn(p, "\r\n");
        }
    }
    free(seen);
    seen = list, looked = now ? now : 1, mods_seen = mods;
    return says;
}

// What runs, a bit per CAT_TRAIT_*; *next: what the mods that are on now say, running or not. Any thread: the first call to
// come after a change looks, the others wait for it.
static unsigned traits_running(unsigned *next) {
    static PlatMutex lock = PLAT_MUTEX_INIT;
    static uint32_t mods_seen;
    static uint64_t scripts_seen;
    static unsigned running;
    static int looked;
    static const char *script[TRAITS], *data[TRAITS];
    plat_mutex_lock(&lock);
    const uint32_t mods = romfs_mods_generation();
    const uint64_t scripts = mod_ui_changes();   // a script starts or stops some time after the mods changed
    if (!looked || mods != mods_seen || scripts != scripts_seen) {
        const int changed = !looked || mods != mods_seen;
        scripts_running(changed, script);
        if (changed) data_running(data);   // the mod files only when the mods changed
        const char *id = script[0] ? script[0] : data[0];
        if (id && !(running & CAT_TRAIT_CHEATS))
            rt_log("mod catalog: %s is in the Cheats category and runs: achievements count as Casual", id);
        running = (id ? CAT_TRAIT_CHEATS : 0) | (script[1] || data[1] ? CAT_TRAIT_NO_COOP : 0);
        looked = 1, mods_seen = mods, scripts_seen = scripts;
    }
    const unsigned now = running;
    if (next) *next = next_start | scripts_next(mods);
    plat_mutex_unlock(&lock);
    return now;
}
_Static_assert(CAT_TRAIT_CHEATS == 1 && CAT_TRAIT_NO_COOP == 2 && TRAITS == 2, "script[], data[]: the traits by their bit");

int cat_cheats_running(void) { return (traits_running(NULL) & CAT_TRAIT_CHEATS) != 0; }
int cat_coop_kept_out(void) { return (traits_running(NULL) & CAT_TRAIT_NO_COOP) != 0; }
int cat_coop_kept_out_next(void) {
    unsigned next;
    return ((traits_running(&next) | next) & CAT_TRAIT_NO_COOP) != 0;
}
