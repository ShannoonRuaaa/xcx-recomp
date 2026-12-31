// Asks runtime/mod_read.c what it makes of a file, for tests/mod_read_test.py.
//   mod_read_check read <file> [<bytes> <levels> <values>]   its result and line, then one line per value
//   mod_read_check format <file> <newest>
//   mod_read_check text <cap> <file>          the file's text for one line on screen
//   mod_read_check path <cap> <id>...         mod_read_path("mods", id, ".ini")
//   mod_read_check hostile <file>             every cut and every changed byte of it
#include "mod_limits.h"
#include "mod_read.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void rt_mods_shutdown(void) {}   // platform/ ends the game with it

static void show(const ModValue *v, int depth) {
    static const char *const types[] = {"null", "bool", "number", "text", "list", "object"};
    for (; v; v = v->next) {
        printf("%d\t%d\t%s\t%s\t", depth, v->line, v->key ? v->key : "", types[v->type]);
        if (v->type == MOD_VALUE_TEXT) printf("%s\n", v->text);
        else if (v->type == MOD_VALUE_NUMBER && !v->whole) printf("%.17g\n", v->number);
        else if (v->type >= MOD_VALUE_LIST) printf("%d\n", v->count);
        else printf("%lld\n", (long long)v->i);
        show(v->child, depth + 1);
    }
}

static int walk(const ModValue *v) {   // every value and text once, so a sanitizer sees a bad pointer
    int n = 0;
    for (; v; v = v->next) n += 1 + (v->key ? strlen(v->key) > 1u << 20 : 0) + (v->text ? strlen(v->text) > 1u << 20 : 0) + walk(v->child);
    return n;
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    ModReadResult why = MOD_READ_OK;
    int line = 0;
    if (!strcmp(argv[1], "read")) {
        const ModReadCaps own = {argc > 5 ? (size_t)atol(argv[3]) : 0, argc > 5 ? atoi(argv[4]) : 0, argc > 5 ? atoi(argv[5]) : 0};
        ModDoc *d = mod_doc_read(argv[2], argc > 5 ? &own : &MOD_READ_SHARED, &why, &line);
        printf("%s\t%d\n", mod_read_why(why), line);
        if (!d != (why != MOD_READ_OK)) return 3;
        show(mod_doc_root(d), 0);
        mod_doc_free(d);
    } else if (!strcmp(argv[1], "format")) {
        int format = 0;
        ModDoc *d = mod_doc_read(argv[2], &MOD_READ_SHARED, NULL, NULL);
        printf("%s\t", mod_read_why(mod_read_format(d, atoi(argv[3]), &format)));
        printf("%d\n", format);
        mod_doc_free(d);
    } else if (!strcmp(argv[1], "text")) {
        size_t n;
        char out[4096];
        char *s = mod_read_file(argv[3], sizeof out, &n, &why);
        if (!s) return 3;
        const size_t len = mod_read_text(out, (size_t)atoi(argv[2]), s);
        if (len != strlen(out)) return 3;
        printf("[%s]\n", out);
        free(s);
    } else if (!strcmp(argv[1], "path")) {
        for (int i = 3; i < argc; i++) {
            char out[256] = "?";
            const int ok = mod_read_path(out, (size_t)atoi(argv[2]), "mods", argv[i], ".ini");
            printf("%d %s\n", ok, out);
        }
    } else if (!strcmp(argv[1], "hostile")) {
        size_t n;
        char *s = mod_read_file(argv[2], 1 << 20, &n, &why);
        int read = 0, refused = 0;
        if (!s) return 3;
        for (size_t cut = 0; cut <= n; cut++) {
            char *part = malloc(cut ? cut : 1);   // exactly as long, so reading past it shows
            memcpy(part, s, cut);
            ModDoc *d = mod_doc_parse(part, cut, &MOD_READ_SHARED, &why, &line);
            if (cut < n && d) return 4;   // half a file is never taken
            read += walk(mod_doc_root(d)) > 0;
            mod_doc_free(d);
            free(part);
        }
        static const unsigned char other[] = {0, 1, '"', '\\', '{', '}', '[', ']', ',', ':', '0', '-', 'e', 'u', 0x7f, 0x80, 0xc3, 0xe2, 0xff};
        for (size_t at = 0; at < n; at++)
            for (size_t k = 0; k < sizeof other; k++) {
                const char was = s[at];
                s[at] = (char)other[k];
                ModDoc *d = mod_doc_parse(s, n, &MOD_READ_SHARED, &why, &line);
                if (!d != (why != MOD_READ_OK) || (!d && line < 0)) return 5;
                d ? (void)(read += walk(mod_doc_root(d)) > 0) : (void)refused++;
                mod_doc_free(d);
                s[at] = was;
            }
        free(s);
        printf("read %d refused %d\n", read, refused);
    } else return 2;
    return 0;
}
