// xcx.exe --check-mod <folder> (mod_check.h). The readers behind the notes look for a mod in the mods' folder, so the folder's
// parent is that folder for this short process.
#include "mod_check.h"
#include "avatar_beard.h"
#include "avatar_hair.h"
#include "mod_catalog_notes.h"
#include "mod_menu.h"
#include "mod_rules.h"
#include "mod_state.h"
#include "platform/platform.h"
#include "romfs_mods.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int is_slash(char c) { return c == '/' || c == '\\'; }

static int no_mod(const char *folder, const char *why) {
    printf("%s: %s\n", folder, why);
    return 2;
}

// Takes the end off full that isn't part of the folder's name: slashes, "." (what is typed in the mod's own folder) and "..".
// Windows has done that in plat_full_path; Linux only puts the working directory in front. A folder that is a link keeps
// the link's name, which is the one the game sees in mods/ (a script in it doesn't run: mod_catalog_notes.c, links_too). The length left; 0 when ".." leads nowhere.
static size_t trim_end(char *full, size_t cap) {
    size_t n = strlen(full);
    for (;;) {
        if (n > 1 && is_slash(full[n - 1])) n--;
        else if (n > 1 && full[n - 1] == '.' && is_slash(full[n - 2])) n--;
        else break;
    }
    full[n] = 0;
#ifndef _WIN32
    if (n > 2 && !strcmp(full + n - 3, "/..")) {
        char *real = realpath(full, NULL);
        n = real && strlen(real) < cap ? strlen(real) : 0;
        if (n) memcpy(full, real, n + 1);
        free(real);
    }
#else
    (void)cap;
#endif
    return n;
}

int mod_check_run(const char *folder) {
    char shown[1024], full[1024], file[1100];
    if (!folder || !*folder) return no_mod("usage", "xcx --check-mod <a mod's folder>");
    if (snprintf(shown, sizeof shown, "%s", folder) >= (int)sizeof shown || !plat_full_path(folder, full, sizeof full))
        return no_mod(folder, "the path is too long");
    for (size_t n = strlen(shown); n > 1 && is_slash(shown[n - 1]);) shown[--n] = 0;
    size_t n = trim_end(full, sizeof full);
    if (!n || !plat_dir_exists(full)) return no_mod(shown, "there is no such folder");
    size_t cut = n;
    while (cut && !is_slash(full[cut - 1])) cut--;
    const char *id = full + cut;
    if (!cut || !cat_notes_folder_ok(id))
        return no_mod(shown, "the game doesn't take this folder's name: a-z first, then a-z, 0-9, '.', '_' and '-', 64 letters at most");
    int files = 0;
    static const char *const names[] = {"mod.json", "mod.ini"};
    for (int i = 0; i < 2; i++) files += snprintf(file, sizeof file, "%s/%s", full, names[i]) < (int)sizeof file && plat_file_exists(file);
    if (!files) return no_mod(shown, "it has no mod.json or mod.ini, so there is nothing to check");

    full[cut - 1] = 0;   // "C:" and "" would be another folder than the drive's or the disk's root
    if (cut == 1 || full[cut - 2] == ':') return no_mod(shown, "put it in a folder first: a mod can't be checked at the top of a drive");
    plat_setenv("XCX_MOD_DIR", full);     // romfs_mods.c, mods_root
    plat_setenv("XCX_MENU_LANG", "en");     // the readers' own words are English, and so are this program's
#ifdef _WIN32
    static const char nowhere[] = "NUL";
#else
    static const char nowhere[] = "/dev/null";
#endif
    // The game's log goes to stderr (main.c, rt_log). What the readers write there is for a run of the game, not for an author.
    if (!freopen(nowhere, "w", stderr)) return no_mod(shown, "the log can't be kept quiet");
    // What a mod may require: as boot.c registers it for the 2.0.0 game, which no game file is opened to ask for.
    mod_capabilities_builtin();
    mod_capability_set("game-events", 1);
    mod_capability_set("chest-events", 1);
    mod_capability_set("mod-tutorials", 1);
    mod_capability_set("mod-rules", 1);
    mod_capability_set("mod-screens", rt_mod_menu_capable());
    mod_rules_capabilities(1);
    mod_capability_set(AVATAR_HAIR_FEATURE, avatar_beard_hooks_built());
    mod_capability_set(AVATAR_BEARD_FEATURE, avatar_beard_hooks_built());

    static ModNotes notes;
    cat_notes_read_disk(id, &notes);
    int of[3] = {0};
    static const char *const level[] = {"info", "warning", "error"};
    for (int i = 0; i < notes.count; i++) {
        const ModNote *x = &notes.note[i];
        char text[900], at[40] = "";
        cat_note_text(x, text, sizeof text);
        if (x->line) snprintf(at, sizeof at, ":%d:%d", x->line, x->col);
        printf("%s/%s%s: %s: %s%s%s", shown, x->file == MOD_FILE_INI ? "mod.ini" : "mod.json", at, level[x->severity], x->key, x->key[0] ? ": " : "", text);
        if (x->times > 1) printf(" (%d times)", x->times);
        printf(" [%s]\n", mod_note_code_name(x->code));
        of[x->severity]++;
    }
    if (notes.more) printf("%s: %d more\n", shown, notes.more);
    if (!notes.count) printf("%s: no mistakes found. Some can't be seen from here, so try the mod in the game too.\n", shown);
    else printf("%s: %d error%s, %d warning%s, %d info\n", shown, of[2], of[2] == 1 ? "" : "s", of[1], of[1] == 1 ? "" : "s", of[0]);
    return of[2] ? 1 : 0;
}
