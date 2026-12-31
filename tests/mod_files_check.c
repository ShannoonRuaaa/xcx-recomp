// runtime/mod_files.c with the library's own install (runtime/mod_library.c) and the archive reader's process, for
// mod_files_test.py: the program of mod_library_scan.c with other steps. XCX_MOD_DIR is the mods folder; XCX_TEST_GAME a text file
// with the game's files, one a line ("a <path>" in its archive, "l <path>" loose).
//   install <file>...      know and install them; then what became of it
//   yes | no               the answer to its question
//   look <file> [<top>]    know and read one
//   listed <id>|* <size> [says]   what the library lists
//   twins <file> [<id>]    which installed mods it may be another version of; its id when something else has <id>
//   update <file> <n>      installs it as the nth of them, 0 the first; "-" when it asks nobody
//   again [<id>]           turns that mod on, then reads the mods folder as the game does at its next start; what is there
//   name <a> <b>           what the two names say, and which is the newer one
// Arguments are UTF-8 lines of the file XCX_TEST_STEPS, each step ending in an empty line.
#include "../runtime/mod_zip.h"
#define main scan_main
#define mod_zip_unpack_romfs scan_unpack_romfs   // its stand-in: the zip reader itself is here too
#define mod_zip_unpack_game_files scan_unpack_game_files
#define mod_zip_stop scan_zip_stop
extern _Thread_local const volatile int *scan_zip_stop;
const char *scan_unpack_romfs(const uint8_t *zip, size_t n, const char *dir);
const char *scan_unpack_game_files(const uint8_t *zip, size_t n, const char *dir);
#include "mod_library_scan.c"
#undef main
#undef mod_zip_unpack_romfs
#undef mod_zip_unpack_game_files
#undef mod_zip_stop
#include "../runtime/mod_files.h"
#include "../runtime/mod_name.h"

static char *game_text;
int rom_archive_ready(void) {
    if (!game_text && getenv("XCX_TEST_GAME")) game_text = (char *)plat_file_read(getenv("XCX_TEST_GAME"), &(uint64_t){0});
    return game_text != NULL;
}
int rom_archive_has(const char *key, int archive_only) {
    char line[1200];
    if (!rom_archive_ready()) return 0;
    snprintf(line, sizeof line, "\na %s\n", key);
    if (strstr(game_text, line)) return 1;
    line[1] = 'l';
    return !archive_only && strstr(game_text, line);
}

static int no_cancel(uint64_t done, void *ctx) {
    (void)done, (void)ctx;
    return 1;
}
// XCX_TEST_STOP: cancels once that many bytes are done
static volatile int watching;
static void watch(void *arg) {
    const uint64_t at = strtoull(getenv("XCX_TEST_STOP"), NULL, 10);
    ModLibSetStatus s;
    while (watching) {
        modlib_set_status(&s);
        if (s.serial == (int)(intptr_t)arg && s.state == MODLIB_SET_RUNNING && s.done >= at && s.total) { modlib_stop(s.serial); return; }
        plat_sleep_ms(1);
    }
}

static void ended(void) {
    ModLibStatus st;
    ModLibSetStatus s;
    ModFileError e;
    char name[96];
    uint64_t was = 0;
    int back = 0;
    do {
        plat_sleep_ms(1), modlib_status(&st), modlib_set_status(&s);
        if (s.n != 1 || s.state != MODLIB_SET_RUNNING) continue;
        if (!back && (s.done < was || s.done > s.total))
            back = 1, printf("after %llu: %llu of %llu\n", (unsigned long long)was, (unsigned long long)s.done, (unsigned long long)s.total);
        was = s.done;
    } while (st.state != MODLIB_IDLE);
    modlib_set_status(&s);
    static const char *const states[] = {"none", "running", "asked", "done", "failed", "stopped"};
    printf("set %s %d %s\n", states[s.state], s.why, s.id);
    if (back) printf("progress went back\n");
    print_ask();
    if (s.state == MODLIB_SET_FAILED && mod_files_failed(&e, name))
        printf("why %d %d %d|%s|%s|%s\n", e.archive, e.layout, e.other, name, e.detail, mod_file_error_text(&e));
    mod_files_tidy();
}

static int taken(const char *id, void *ctx) { return !strcmp(id, ctx); }

static void step(char **arg, int n) {
    static ModFile files[8];
    ModFileError e;
    if (!strcmp(arg[0], "install")) {
        const int read = !getenv("XCX_TEST_UNREAD");
        for (int i = 1; i < n; i++) {
            ModFile *f = &files[i - 1];
            if (!mod_file_know(f, arg[i], no_cancel, NULL)) printf("unknown %s\n", arg[i]);
            else if (read && !mod_file_read(f, NULL, no_cancel, NULL, &e))
                printf("not read %d %d %d %s\n", e.archive, e.layout, e.other, e.detail);
            else if (read && !getenv("XCX_TEST_NO_TWINS")) rescan(), mod_file_twins(f, no_cancel, NULL);
        }
        if (getenv("XCX_TEST_SPOIL")) {   // the first file changes after it was looked at
            uint64_t size = 0;
            uint8_t *b = plat_file_read(arg[1], &size);
            b[size / 2] ^= 1;
            plat_sleep_ms(20);
            plat_file_write(arg[1], b, size + (getenv("XCX_TEST_SPOIL")[0] == 's' ? 0 : -1));
            free(b);
        }
        for (int i = 0; getenv("XCX_TEST_FORGET") && i < n - 1; i++) files[i].game_files = 0;   // as runtime/ui/catalog_file.cpp makes one from the list
        const int serial = mod_files_install(files, n - 1);
        printf("started %d\n", serial != 0);
        if (getenv("XCX_TEST_STOP") && (watching = 1)) plat_thread_spawn(watch, (void *)(intptr_t)serial, "watch", 0);
        ended();
        watching = 0;
    } else if (!strcmp(arg[0], "from")) {   // from <file> <version> [spoil]: read, let go of, then installed, and once more
        ModFile *f = &files[0];
        if (!mod_file_know(f, arg[1], no_cancel, NULL) || !mod_file_read(f, arg[2][0] ? arg[2] : NULL, no_cancel, NULL, &e)) { printf("not read\n"); return; }
        mod_file_forget(f);
        printf("kept %s, %d files\n", f->layout.top, f->layout.npicks + f->list.n);
        if (n > 3) {
            uint64_t size = 0;
            uint8_t *b = plat_file_read(arg[1], &size);
            plat_sleep_ms(20);
            plat_file_write(arg[1], b, size);
            free(b);
        }
        for (int i = 0; i < 2; i++) printf("started %d\n", mod_files_install(files, 1) != 0), ended();
    } else if (!strcmp(arg[0], "yes") || !strcmp(arg[0], "no")) {
        modlib_answer(arg[0][0] == 'y');
        ended();
    } else if (!strcmp(arg[0], "listed")) {
        static ModLibListed all[600];
        const int count = modlib_listed(arg[1][0] == '*' ? NULL : arg[1], strtoull(arg[2], NULL, 10), all, 600);
        for (int i = 0; i < count; i++) {
            const ModLibRow *r = &all[i].row;
            printf("lists %s|%s|%s|%s|%s|%s|%s|%llu|%s|%s|%s\n", r->id, r->name, r->group, r->group_name, r->part, r->includes, r->unmet, (unsigned long long)r->size,
                   all[i].sha256, all[i].file, all[i].page);
            if (n > 3) printf("says %s|%s\n", r->id, r->description);
        }
    } else if (!strcmp(arg[0], "twins") || !strcmp(arg[0], "update")) {
        ModFile *f = &files[0];
        if (!mod_file_know(f, arg[1], no_cancel, NULL) || !mod_file_read(f, NULL, no_cancel, NULL, &e)) { printf("not read\n"); return; }
        rescan();   // as the catalog has done by then
        mod_file_twins(f, no_cancel, NULL);
        printf("comes as %s|%s|%s\n", f->row.id, f->row.name, f->row.version);
        if (f->beside[0]) printf("beside %s\n", f->beside);
        if (n > 2 && arg[0][0] == 't') mod_file_own_id(f, taken, arg[2]), printf("then %s\n", f->row.id);
        for (int i = 0; i < f->ntwins; i++) printf("twin %s|%s|%d\n", f->twin[i].id, f->twin[i].name, f->twin[i].order);
        if (arg[0][0] == 't') { mod_file_free(f); return; }
        if (arg[2][0] != '-') mod_file_is_twin(f, atoi(arg[2]));
        printf("started %d\n", mod_files_install(files, 1) != 0), ended();
    } else if (!strcmp(arg[0], "again")) {
        rescan();
        if (n > 1) printf("switched %d\n", modlib_set_enabled(arg[1], 1));
        normalise();
        rescan();
        for (int i = 0; i < view.nnotes; i++) printf("note %s\n", view.notes[i].text);
        for (int i = 0; i < view.count; i++)
            if (view.rows[i].installed) printf("after %s %d\n", view.rows[i].id, view.rows[i].enabled);
    } else if (!strcmp(arg[0], "name")) {
        ModName a, b;
        mod_name_read(arg[1], &a), mod_name_read(arg[2], &b);
        printf("%s|%s|%s|%s|%d\n", a.stem, a.version, b.stem, b.version, mod_name_order(&a, &b));
    } else if (!strcmp(arg[0], "look")) {
        ModFile *f = &files[0];
        if (!mod_file_know(f, arg[1], no_cancel, NULL)) { printf("unknown\n"); return; }
        printf("is %s|%s|%s|%s|%d\n", f->row.id, f->row.name, f->row.source, f->row.part, f->sha256[0] != 0);
        if (mod_file_read(f, n > 2 ? arg[2] : NULL, no_cancel, NULL, &e))
            printf("holds %d files, %llu bytes, look %d, top %s\n", f->layout.npicks, (unsigned long long)f->unpacked, mod_layout_needs_look(&f->layout), f->layout.top);
        else printf("why %d %d %d|%s|%s\n", e.archive, e.layout, e.other, e.detail, mod_file_error_text(&e));
        for (int i = 0; i < f->layout.nchoices; i++) printf("choice %s\n", f->layout.choices[i]);
        mod_file_free(f);
    }
}

#ifndef MOD_FILES_MAIN   // mod_oldver_check.c has its own
#define MOD_FILES_MAIN main
#endif
int MOD_FILES_MAIN(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], MOD_ARCHIVE_ARG)) return mod_archive_serve();
    if (getenv("XCX_TEST_CLEANUP")) { cleanup(0); return 0; }
    started = 1;
    load_index();
    char *text = (char *)plat_file_read(getenv("XCX_TEST_STEPS"), &(uint64_t){0}), *arg[16];
    int n = 0;
    for (char *p = text, *e; p && (e = strchr(p, '\n')); p = e + 1) {
        *e = 0;
        if (*p) arg[n++] = p;
        else step(arg, n), n = 0;
    }
    return 0;
}
