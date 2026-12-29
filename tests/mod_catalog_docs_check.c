// Checks for a mod's own documents on its catalog page (tests/mod_catalog_docs_test.py): the safe Markdown reader
// (runtime/mod_catalog_docs.c), built alone.
//
//   md <file.md>                 -> one line per block: "<type> L<level> [n<number>] [c<cells>] [p<path>] [k<kind>]
//                                   [t<tone><tone>] [s<signer>] [side b<beside>] [f<x>,<y>] | runs" (k, t, s, side, f
//                                   only when set),
//                                   a run "<style>:<cell>:<text>"; then "pictures N dropped N cut N"
//   version <file.md> <version>  -> "version <block>"
//   steps <file.md>              -> "steps <characters the searches for a closing mark looked at> bytes <of the file>"
//   log <file.md>                -> a changelog's headings, a * at each that names a version
//   load <file>                  -> what cat_doc_load read of it, and the change hash
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_catalog.h"
#include "mod_catalog_docs.h"
#include "ui_text.h"

const char *menu_text(UiTextId id) { (void)id; return "%s"; }   // mod_catalog_text.c, whose capitals alone are used here
// mod_catalog_paths.c, whose rules for a path alone are used here
const CatRow *cat_row(int i) { (void)i; return NULL; }
int cat_source_file(int row, const char *name, char *out, size_t cap) { (void)row, (void)name, (void)out, (void)cap; return 0; }
int cat_remote_path(const char *id, const char *rel, char *out, size_t cap) { (void)id, (void)rel, (void)out, (void)cap; return 0; }

static char *slurp(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)sz + 1);
    *n = fread(b, 1, (size_t)sz, f);
    b[*n] = 0;
    fclose(f);
    return b;
}

static CatMdDoc doc;
unsigned long long cat_md_steps;   // mod_catalog_docs.c, built with CAT_MD_COUNT_STEPS

// the positional reader cat_doc_load is given, over stdio: notes the furthest byte asked for
static unsigned long long g_furthest;
static int64_t load_read(void *f, void *buf, uint32_t n, uint64_t off) {
    if (off + n > g_furthest) g_furthest = off + n;
    if (fseek((FILE *)f, (long)off, SEEK_SET)) return -1;
    return (int64_t)fread(buf, 1, n, (FILE *)f);
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    size_t n = 0;
    char *text = slurp(argv[2], &n);
    if (!text) return 3;
    if (!strcmp(argv[1], "steps")) {
        cat_md_parse(&doc, text, n);
        printf("steps %llu bytes %zu\n", cat_md_steps, n);
        return 0;
    }
    if (!strcmp(argv[1], "md") || !strcmp(argv[1], "version") || !strcmp(argv[1], "log")) {
        cat_md_parse(&doc, text, n);
        if (!strcmp(argv[1], "log")) {   // a changelog's headings, a * at each that is a version's
            cat_md_changelog(&doc);
            for (int i = 0; i < doc.block_count; i++) {
                char t[256];
                if (doc.blocks[i].type > CAT_MD_H3) continue;
                cat_md_plain(&doc, i, t, sizeof t);
                printf("%s%s\n", doc.blocks[i].kind == CAT_MD_K_VERSION ? "*" : "", t);
            }
            return 0;
        }
        if (!strcmp(argv[1], "version")) {
            printf("version %d\n", cat_md_version_heading(&doc, argc > 3 ? argv[3] : ""));
            return 0;
        }
        static const char *const types[] = {"h1", "h2", "h3", "para", "item", "numbered", "quote", "code", "head", "row", "picture", "rule"};
        for (int i = 0; i < doc.block_count; i++) {
            const CatMdBlock *b = &doc.blocks[i];
            printf("%s L%d", types[b->type], b->level);
            if (b->type == CAT_MD_NUMBERED) printf(" n%d", b->number);
            if (b->type == CAT_MD_TABLE_HEAD || b->type == CAT_MD_TABLE_ROW) printf(" c%d", b->cells);
            if (b->type == CAT_MD_PICTURE) {
                char p[CAT_PATH];
                cat_md_path(&doc, b, p, sizeof p);
                printf(" p%s", p);
                if (b->side) printf(" side b%d", b->beside);
                if (b->focus_x != 50 || b->focus_y != 50) printf(" f%d,%d", b->focus_x, b->focus_y);
            }
            if (b->kind) printf(" k%d", b->kind);
            if (b->tone[0] || b->tone[1]) printf(" t%d%d", b->tone[0], b->tone[1]);
            if (b->sign_len) printf(" s%.*s", (int)b->sign_len, doc.text + b->sign_at);
            printf(" |");
            for (uint32_t k = 0; k < b->runs; k++) {
                const CatMdRun *r = &doc.runs[b->run + k];
                printf(" %d:%d:%.*s", r->style, r->cell, (int)r->len, doc.text + r->at);
                if (k + 1 < b->runs) printf(" ~");
            }
            printf("\n");
        }
        printf("pictures %d dropped %d cut %d\n", doc.pictures, doc.pictures_dropped, doc.cut);
        return 0;
    }
    if (!strcmp(argv[1], "load") && argc >= 3) {   // cat_doc_load through a reader that records how far it was asked
        FILE *f = fopen(argv[2], "rb");
        if (!f) return 1;
        fseek(f, 0, SEEK_END);
        const long size = ftell(f);
        size_t len = 0;
        char *t = cat_doc_load(f, load_read, (uint64_t)size, &len);
        static CatMdDoc d;
        cat_md_parse(&d, t, len);
        printf("size %ld read %zu furthest %llu cut %d hash %u\n", size, len, (unsigned long long)g_furthest, d.cut,
               cat_doc_hash_sized(t, len, (uint64_t)size));
        free(t);
        fclose(f);
        return 0;
    }
    return 2;
}
