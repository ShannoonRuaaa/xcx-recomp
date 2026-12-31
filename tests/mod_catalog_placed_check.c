// What a mod says about saves by the files an install has placed (runtime/mod_catalog_placed.c), for tests/mod_catalog_saves_test.py:
// <mods folder> <menu language> <id> [waits|back] [bad|refused]. Prints "<which> <text>", after "no card" for a file without one, or "-" when there is nothing to read. waits, back: the
// version that comes at the next start, new or the one before; bad, refused: what the runtime makes of the mod's own mod.json.
#include <stdio.h>
#include <string.h>

#include "mod_catalog_saves.h"
#include "mod_ids.h"
#include "mod_journal.h"

static const char *root, *lang, *id, *what;
const char *romfs_mods_dir(void) { return root; }
const char *menu_lang(void) { return lang; }
int mod_journal_lines(const char *mods, ModJournalLine *out, int cap) {
    if (strcmp(mods, root) || cap < 2 || (strcmp(what, "waits") && strcmp(what, "back"))) return 0;
    memset(out, 0, 2 * sizeof *out);
    snprintf(out[0].id, sizeof out[0].id, "another"), snprintf(out[1].id, sizeof out[1].id, "%s", id);
    out[1].back = !strcmp(what, "back");
    return 2;
}
int mod_manifest_look(const char *folder, ModManifest *m) {
    m->saves_which = strcmp(what, "bad") ? MOD_SAVES_EVERY : MOD_SAVES_NONE;
    return strcmp(folder, id) ? 0 : strcmp(what, "refused") ? 1 : -1;
}
void mod_manifest_free(ModManifest *m) { (void)m; }
void rt_mods_shutdown(void);
void rt_mods_shutdown(void) {}

int main(int argc, char **argv) {
    static CatRow r;
    root = argv[1], lang = argv[2], id = argv[3], what = argc > 4 ? argv[4] : "";
    r.saves_which = MOD_SAVES_NEW, strcpy(r.saves_text, "of the row");
    const int got = cat_saves_placed(id, &r);
    if (!got) return puts(r.saves_which == MOD_SAVES_NEW && !strcmp(r.saves_text, "of the row") ? "-" : "changed"), 0;
    return printf("%s%d %s\n", got == 2 ? "no card " : "", r.saves_which, r.saves_text), 0;
}
