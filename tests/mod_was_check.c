// Old names of a mod's settings (runtime/mod_was.c) with the files they are for: the page and "was" of a mod.json
// (mod_page.c) and the stored values (mod_settings.c), for tests/mod_was_test.py.
//
//   mod_was_check <mods folder> <settings folder> <command> ...     one mod, "demo"; a run is a start of the game
//       load                  its page read from demo/mod.json, with its stored values: "load <field>=<value> ... note=<save_note>"
//       script                a page a script registered, one number "speed" (0-10, 5), with its stored values; demo/mod.json
//                             has the old names all the same
//       names                 demo/mod.json's old names for the page: "names <how many are kept>", after the log lines
//       set:<field>=<value>   the player changes a setting, and the page saves
//       save                  the page saves as it is: "save <ok> note=<save_note>"
//       put:<k=v,k=v>         mod_settings_put: "put <refused, or -1>"
//       replace:<k=v,k=v>     mod_settings_replace: "replace <refused, or -1>"
//       race:<n>              a page's saves and as many puts from another thread, n each: "race <values put that are missing>"
#define _DEFAULT_SOURCE
#include "../runtime/mod_page.c"
#include "../runtime/mod_settings.c"
#define id_ok was_id_ok   // mod_page.c has one too
#include "../runtime/mod_was.c"
#include <stdarg.h>

void rt_log(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    printf("log ");
    vprintf(fmt, a);
    printf("\n");
    va_end(a);
}
void rt_mods_shutdown(void) {}   // plat_exit (platform/win32.c) calls it
static const char *mods;
const char *romfs_mods_dir(void) { return mods; }

static ModView v;

static int read_page(void) {
    char path[4096], err[300] = "";
    uint64_t n = 0;
    snprintf(path, sizeof path, "%s/demo/mod.json", mods);
    char *text = (char *)plat_file_read(path, &n);
    memset(&v, 0, sizeof v);
    snprintf(v.id, sizeof v.id, "demo");
    const int r = text ? mod_page_from_json(text, (size_t)n, &v, NULL, err, sizeof err) : 0;
    free(text);
    if (r != 1) printf("no page: %s\n", err);
    return r == 1;
}
static void show(const char *what) {
    printf("%s", what);
    for (int f = 0; f < v.field_count; f++) {
        const ModField *x = &v.fields[f];
        if (x->type == MOD_ENUM) printf(" %s=%s", x->id, x->options[x->value].id);
        else printf(" %s=%d", x->id, x->value);
    }
    printf(" note=%s\n", v.save_note);
}
static int list_of(char *text, ModStoredValue *list, int cap) {
    int n = 0;
    for (char *t = strtok(text, ","); t && n < cap; t = strtok(NULL, ",")) {
        list[n].key = t, list[n].value = "";
        char *eq = strchr(t, '=');
        if (eq) *eq = 0, list[n].value = eq + 1;
        n++;
    }
    return n;
}
static int rounds;
static void putter(void *arg) {
    (void)arg;
    for (int i = 0; i < rounds; i++) {
        char key[16];
        snprintf(key, sizeof key, "put%d", i);
        const ModStoredValue one = {key, "i:1"};
        while (mod_settings_put("demo", &one, 1) < 0) {}
    }
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    setvbuf(stdout, NULL, _IONBF, 0);
    mods = argv[1];
    mod_ui_reset(argv[2]);
    mod_was_install();
    for (int i = 3; i < argc; i++) {
        static char cmd[8192];
        ModStoredValue list[400];
        snprintf(cmd, sizeof cmd, "%s", argv[i]);
        char *arg = strchr(cmd, ':');
        if (arg) *arg++ = 0;
        if (!strcmp(cmd, "load")) {
            if (!read_page()) return 1;
            mod_settings_load(&v);
            show("load");
        } else if (!strcmp(cmd, "script")) {
            memset(&v, 0, sizeof v);
            snprintf(v.id, sizeof v.id, "demo");
            v.field_count = 1;
            snprintf(v.fields[0].id, sizeof v.fields[0].id, "speed");
            v.fields[0].type = MOD_INTEGER, v.fields[0].maximum = 10, v.fields[0].value = 5;
            mod_settings_load(&v);
            show("load");
        } else if (!strcmp(cmd, "names")) {
            ModWas *w = open_names(&v, 0);
            printf("names %d\n", w ? w->count : 0);
            mod_was_free(w);
        } else if (!strcmp(cmd, "set") && arg) {
            char *eq = strchr(arg, '=');
            *eq++ = 0;
            for (int f = 0; f < v.field_count; f++) {
                ModField *x = &v.fields[f];
                if (strcmp(x->id, arg)) continue;
                x->value = atoi(eq);
                for (int o = 0; o < x->option_count; o++)
                    if (!strcmp(x->options[o].id, eq)) x->value = o;
            }
            const int ok = mod_settings_save(&v);
            printf("set %d note=%s\n", ok, v.save_note);
        } else if (!strcmp(cmd, "save")) {
            const int ok = mod_settings_save(&v);
            printf("save %d note=%s\n", ok, v.save_note);
        } else if (!strcmp(cmd, "put") && arg) {
            printf("put %d\n", mod_settings_put("demo", list, list_of(arg, list, 400)));
        } else if (!strcmp(cmd, "replace") && arg) {
            printf("replace %d\n", mod_settings_replace("demo", list, list_of(arg, list, 400)));
        } else if (!strcmp(cmd, "race") && arg) {
            rounds = atoi(arg);
            PlatThread *t = plat_thread_new(putter, NULL, "putter");
            for (int k = 0; k < rounds; k++) mod_settings_save(&v);
            plat_thread_join(t);
            char path[4096], key[24];
            uint64_t n = 0;
            int missing = 0;
            snprintf(path, sizeof path, "%s/demo.ini", argv[2]);
            char *text = (char *)plat_file_read(path, &n);
            for (int k = 0; k < rounds; k++) {
                snprintf(key, sizeof key, "\nput%d=i:1\n", k);
                missing += !text || !strstr(text, key);
            }
            free(text);
            printf("race %d\n", missing);
        } else return printf("bad command %s\n", argv[i]), 1;
    }
    return 0;
}
