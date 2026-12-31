// runtime/mod_page.c and runtime/mod_data_pages.c on their own, for tests/mod_page_test.py.
//
//   mod_page_check page <mod.json> [<lang>:<key> ...]
//       the file's page (mod_page_from_json): "page 1", then the page and its fields one line each and the texts asked
//       for; "page 0" (no settings); "page -1 <why>"
//   mod_page_check pages <mods folder> <settings folder> <command> ...
//       data mods' pages (mod_data_pages.h), one line per command:
//       get:<folder>                    "get <1|0|-1> <field>=<value> ..." or the diagnostic after -1
//       set:<folder>:<field>:<value>[:<done>]  "set <ok>" (done defaults to 1: saved now)
//       value:<folder>:<field>          "value <ok> <type> <value> <option>"
//       declared:<folder>               "declared <0|1>"
//       text:<folder>:<lang>:<key>      "text <value>" or "text -"
//       other                           from now on the notes about stored values are in another language
//       wait                            1.1 s, so the next get reads mod.json again
//       swap:<folder>                   <folder>/mod.json.next replaces <folder>/mod.json
//       keep:<folder> back:<folder>     its values file is copied aside; the copy is put back
//       gone:<folder>                   its mod.json is deleted
//       reread                          mod_data_pages_reread
//       ini:<folder>                    "ini <the values file, lines joined by |>" or "ini -"
#define XCX_MOD_PAGES_TESTING
#include "../runtime/mod_page.c"
#include "../runtime/mod_data_pages.c"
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
void rt_fatal(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vfprintf(stderr, fmt, a);
    va_end(a);
    exit(2);
}
void rt_mods_shutdown(void) {}
static const char *mods;
const char *romfs_mods_dir(void) { return mods; }   // where mod_was.c reads the old names of settings

static const char *other_language(int note) { return note == MOD_NOTE_UNFIT ? "other %d" : "other"; }

static void dump(const ModView *v) {
    printf("version %d id %s title %s sections %d fields %d buttons %d\n", v->page_version, v->page_id, v->title,
           v->section_count, v->field_count, v->button_count);
    for (int s = 0; s < v->section_count; s++) printf("section %s %s\n", v->section_id[s], v->section_title[s]);
    for (int i = 0; i < v->field_count; i++) {
        const ModField *f = &v->fields[i];
        printf("field %s %s %d %d %d %d section %d next %d shown %d %d options", f->id, f->label, f->type, f->minimum,
               f->maximum, f->value, f->section, f->next_start, f->shown_field, f->shown_value);
        for (int o = 0; o < f->option_count; o++) printf(" %s", f->options[o].id);
        printf("\n");
    }
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc >= 3 && !strcmp(argv[1], "page")) {
        uint64_t n = 0;
        uint8_t *text = plat_file_read(argv[2], &n);
        if (!text) return printf("no file\n"), 1;
        ModView v;
        memset(&v, 0, sizeof v);
        snprintf(v.id, sizeof v.id, "test");
        ModPageText *t = NULL;
        char err[300] = "";
        int r = mod_page_from_json((const char *)text, (size_t)n, &v, &t, err, sizeof err);
        if (r < 0) printf("page -1 %s\n", err);
        else printf("page %d\n", r);
        if (r == 1) dump(&v);
        for (int i = 3; i < argc; i++) {
            char lang[32], *key = strchr(argv[i], ':');
            if (!key) continue;
            snprintf(lang, sizeof lang, "%.*s", (int)(key - argv[i]), argv[i]);
            const char *s = mod_page_text(t, lang, key + 1);
            printf("text %s\n", s ? s : "-");
        }
        mod_page_text_free(t);
        free(text);
        return 0;
    }
    if (argc >= 4 && !strcmp(argv[1], "pages")) {
        mods = argv[2];
        mod_was_install();
        mod_data_pages_root(argv[2]);
        mod_settings_directory(argv[3]);
        for (int i = 4; i < argc; i++) {
            char cmd[512], *p[5] = {0};
            snprintf(cmd, sizeof cmd, "%s", argv[i]);
            int n = 0;
            for (char *s = cmd; s && n < 5; n++) {
                p[n] = s;
                s = strchr(s, ':');
                if (s) *s++ = 0;
            }
            if (!strcmp(p[0], "get") && n >= 2) {
                static ModView v;
                memset(&v, 0, sizeof v);
                int r = mod_data_page(p[1], &v);
                printf("get %d", r);
                if (r < 0) printf(" %s", v.diagnostic);
                for (int f = 0; r > 0 && f < v.field_count; f++) printf(" %s=%d", v.fields[f].id, v.fields[f].value);
                printf("\n");
            } else if (!strcmp(p[0], "set") && n >= 4) printf("set %d\n", mod_data_page_set(p[1], p[2], atoi(p[3]), n >= 5 ? atoi(p[4]) : 1));
            else if (!strcmp(p[0], "value") && n >= 3) {
                int type = 0, value = 0;
                char opt[65] = "";
                int ok = mod_data_page_value(p[1], p[2], &type, &value, opt, sizeof opt);
                printf("value %d %d %d %s\n", ok, type, value, opt[0] ? opt : "-");
            } else if (!strcmp(p[0], "declared") && n >= 2) printf("declared %d\n", mod_data_page_declared(p[1]));
            else if (!strcmp(p[0], "text") && n >= 4) {
                char out[MOD_PAGE_DESC_TR];
                printf("text %s\n", mod_ui_text(p[1], p[2], p[3], out, sizeof out) ? out : "-");
            } else if (!strcmp(p[0], "many") && n >= 2) {   // asks about this many mods with no folder
                for (int k = 0; k < atoi(p[1]); k++) {
                    char id[32];
                    snprintf(id, sizeof id, "none%d", k);
                    mod_data_page_declared(id);
                }
            } else if (!strcmp(p[0], "wait")) plat_sleep_ms(1100);
            else if (!strcmp(p[0], "other")) mod_settings_texts(other_language);
            else if (!strcmp(p[0], "swap") && n >= 2) {
                char a[1400], b[1400];
                snprintf(a, sizeof a, "%s/%s/mod.json.next", argv[2], p[1]);
                snprintf(b, sizeof b, "%s/%s/mod.json", argv[2], p[1]);
                remove(b);
                printf("swap %d\n", !rename(a, b));
            }
            else if (!strcmp(p[0], "gone") && n >= 2) {
                char a[1400];
                snprintf(a, sizeof a, "%s/%s/mod.json", argv[2], p[1]);
                remove(a);
            } else if ((!strcmp(p[0], "keep") || !strcmp(p[0], "back")) && n >= 2) {
                char a[1400], b[1400];
                uint64_t size = 0;
                const int back = !strcmp(p[0], "back");
                snprintf(a, sizeof a, "%s/%s.ini%s", argv[3], p[1], back ? ".kept" : "");
                snprintf(b, sizeof b, "%s/%s.ini%s", argv[3], p[1], back ? "" : ".kept");
                char *t = (char *)plat_file_read(a, &size);
                if (!t || !plat_file_write_atomic(b, t, (size_t)size)) return printf("can't copy %s\n", a), 1;
                free(t);
            } else if (!strcmp(p[0], "reread")) mod_data_pages_reread();
            else if (!strcmp(p[0], "ini") && n >= 2) {
                char path[1400];
                uint64_t size = 0;
                snprintf(path, sizeof path, "%s/%s.ini", argv[3], p[1]);
                char *t = (char *)plat_file_read(path, &size);
                printf("ini ");
                for (uint64_t k = 0; t && k < size; k++) putchar(t[k] == '\n' ? '|' : t[k]);
                printf("%s\n", t ? "" : "-");
                free(t);
            }
            else return printf("bad command %s\n", argv[i]), 1;
        }
        return 0;
    }
    return printf("usage: mod_page_check page <file> | pages <mods> <settings> <commands>\n"), 1;
}
