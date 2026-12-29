// What only a mod's page shows of its mod.json (runtime/mod_catalog_card.c) and the pictures it may load
// (runtime/mod_catalog_media.c), for tests/mod_page_card_test.py:
//
//   card <file.json> <lang>            "read <1 it is JSON>", "perf <perf> | <perf_deck>", "tutorial <0|1>", "safe <0|1>"
//   credits <file.json> <lang>         "read <1 it is JSON> groups <n>", "group <kind> <group> | <line> | <name>, <name>"
//   budget <kind>:<bytes> ...          "budget <the first picture left out, or how many there are>"
// and "warn <line>" for what a reader says.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_catalog_card.h"
#include "mod_catalog_media.h"
#include "mod_catalog_source.h"
#include "ui_text.h"

// what mod_catalog_card.c and mod_catalog_paths.c reach outside themselves
const char *menu_text(UiTextId id) { return (void)id, ""; }
const CatRow *cat_row(int i) { return (void)i, NULL; }
int cat_remote_path(const char *id, const char *rel, char *out, size_t cap) { return (void)id, (void)rel, (void)out, (void)cap, 0; }
int cat_source_file(int row, const char *rel, char *out, size_t cap) { return (void)row, (void)rel, (void)out, (void)cap, 0; }

static void warn(void *ctx, const char *what) { (void)ctx, printf("warn %s\n", what); }

int main(int argc, char **argv) {
    if (argc >= 3 && !strcmp(argv[1], "budget")) {
        int64_t bytes[32];
        int kinds[32], n = 0;
        for (int i = 2; i < argc && n < 32; i++, n++) {
            const char *c = strchr(argv[i], ':');
            if (!c) return 2;
            kinds[n] = atoi(argv[i]), bytes[n] = strtoll(c + 1, NULL, 10);
        }
        printf("budget %d\n", cat_media_budget_cut(bytes, kinds, n));
        return 0;
    }
    if (argc < 4) return 2;
    FILE *f = fopen(argv[2], "rb");
    if (!f) return 2;
    static char text[1 << 16];
    const size_t n = fread(text, 1, sizeof text, f);
    fclose(f);
    if (!strcmp(argv[1], "card")) {
        static CatRow r;
        cat_card_defaults(&r, "m");
        printf("read %d\n", cat_card_json(&r, text, n, argv[3], warn, NULL) > 0);
        printf("perf %s | %s\ntutorial %d\nsafe %d\n", r.perf, r.perf_deck, (r.flags & CAT_F_TUTORIAL) != 0, r.saves_safe);
        return 0;
    }
    if (strcmp(argv[1], "credits")) return 2;
    static CatCredits c;
    const int ok = cat_card_credits(text, n, argv[3], &c, warn, NULL);
    printf("read %d groups %d\n", ok, c.count);
    for (int i = 0; i < c.count; i++) {
        const CatCreditGroup *g = &c.groups[i];
        printf("group %d %s | %s | ", g->kind, g->group, g->line);
        for (int k = 0; k < g->name_count; k++) printf("%s%s", k ? ", " : "", g->names[k]);
        printf("\n");
    }
    return 0;
}
