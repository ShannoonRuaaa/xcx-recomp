// runtime/mod_oldver.c with the archive reader, the library's list and the table reader (runtime/bdat_merge.c) it uses, for
// mod_oldver_test.py: the program of mod_files_check.c with other steps. XCX_TEST_TABLES is a folder with the game's own tables,
// XCX_TEST_DOWN the Downloads folder.
//   file <path> [stop]          a file before it is installed; stop: canceled at once
//   mod <folder>...             an installed mod's folders
//   again <folder>...           the same, asked over and over during a slow look, as the page does while the catalog's list is made anew
//   say <rows> <tables> <whole> <lost> <newer> <name>    the lines alone
#define MOD_FILES_MAIN files_main
#define bdat_merge_name_hash scan_name_hash   // a stand-in in mod_library_scan.c; the real one is here too
#include "mod_files_check.c"
#undef bdat_merge_name_hash
#include "../runtime/mod_found.h"
#include "../runtime/mod_oldver.h"
#include "../runtime/ui_text.h"

static int copies;   // of the game's, unpacked
static int slow;     // ms each takes
uint8_t *bdat_game_copy(const char *mount, const char *key, size_t *n, char *why, size_t cap) {
    (void)mount;
    if (slow) plat_sleep_ms(slow);
    char path[1200];
    uint64_t size = 0;
    snprintf(path, sizeof path, "%s/%s", getenv("XCX_TEST_TABLES"), key);
    uint8_t *b = plat_file_read(path, &size);
    if (!b) snprintf(why, cap, BDAT_GAME_NO "%s", key);
    else __atomic_add_fetch(&copies, 1, __ATOMIC_RELAXED);
    *n = (size_t)size;
    return b;
}
int mod_found_folder(char *out, size_t cap) { return getenv("XCX_TEST_DOWN") && snprintf(out, cap, "%s", getenv("XCX_TEST_DOWN")) > 0; }
const char *menu_text(UiTextId id) {
    switch (id) {
    case UI_CAT_OLDVER_KEPT: return "old, %d kept";
    case UI_CAT_OLDVER_OLD: return "old";
    case UI_CAT_OLDVER_FEW: return "%d kept";
    case UI_CAT_OLDVER_ONE: return "one kept";
    case UI_CAT_OLDVER_PARTS: return "parts kept";
    case UI_CAT_OLDVER_LOST: return "some lost";
    case UI_CAT_OLDVER_LIBRARY: return "library: %s";
    case UI_CAT_OLDVER_DOWNLOADS: return "downloads: %s";
    default: return "?";
    }
}

static void say(const ModOldver *o) {
    char t[400];
    printf("%d/%d/%d/%d", o->rows, o->tables, o->whole, o->lost);
    for (int i = 0; mod_oldver_line(o, i, t, sizeof t); i++) printf("|%s", t);
    printf("\n");
}
static int stop(uint64_t done, void *ctx) { (void)done, (void)ctx; return 0; }

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], MOD_ARCHIVE_ARG)) return mod_archive_serve();
    started = 1;
    load_index();
    rescan();
    char *text = (char *)plat_file_read(getenv("XCX_TEST_STEPS"), &(uint64_t){0}), *arg[16];
    int n = 0;
    for (char *p = text, *e; p && (e = strchr(p, '\n')); p = e + 1) {
        *e = 0;
        if (*p) { arg[n++] = p; continue; }
        if (!strcmp(arg[0], "file")) {
            static ModFile f;
            ModOldver o;
            ModFileError err;
            const int was = copies;
            if (!mod_file_know(&f, arg[1], no_cancel, NULL) || !mod_file_read(&f, NULL, no_cancel, NULL, &err)) printf("> not read\n");
            else mod_file_twins(&f, no_cancel, NULL), mod_oldver_file(&f, &o, n > 2 ? stop : no_cancel, NULL), printf("> %d copies ", copies - was), say(&o);
            mod_file_free(&f);
        } else if (!strcmp(arg[0], "mod") || !strcmp(arg[0], "again")) {
            char ids[16][132];
            ModOldver o;
            const int was = copies;
            for (int i = 1; i < n; i++) snprintf(ids[i - 1], sizeof ids[0], "%s", arg[i]);
            mod_oldver_show(ids, n - 1);
            slow = !strcmp(arg[0], "again") ? 60 : 0;
            int asks = 0;
            while (!mod_oldver_shown(&o) && asks < 200) {
                plat_sleep_ms(slow ? 20 : 1);
                if (slow) mod_oldver_show(ids, n - 1), asks++;
            }
            if (asks == 200) printf("> never told\n");
            else printf("> %d copies ", copies - was), say(&o);
        } else if (!strcmp(arg[0], "say")) {
            ModOldver o = {.rows = atoi(arg[1]), .tables = atoi(arg[2]), .whole = atoi(arg[3]), .lost = atoi(arg[4]), .newer = atoi(arg[5])};
            snprintf(o.newer_name, sizeof o.newer_name, "%s", arg[6]);
            printf("> "), say(&o);
        }
        n = 0;
    }
    return 0;
}
