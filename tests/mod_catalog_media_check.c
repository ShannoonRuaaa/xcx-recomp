// Checks for the mod catalog's pictures (tests/mod_catalog_media_test.py): the limits (runtime/mod_catalog_media.c)
// and the card's "gallery", "shots" and "video" (runtime/mod_catalog_card.c), built alone with stubs for the rest.
//
//   judge <kind> <bytes> <w> <h>          -> "judge <verdict> <why>"
//   limits                               -> "limits <cover> <gallery>", in bytes
//   source <address>                     -> "source <0 imported, 2 Nexus Mods, 3 GameBanana, 4 any other listing>"
//   size <bytes>                         -> "size <in words>"
//   card <file.json> <lang>               -> "shots N", "shot i <path> | <caption>", "video <url>", "warn <line>"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_catalog_media.h"
#include "mod_catalog_source.h"
#include "ui_text.h"

// stubs: what mod_catalog_card.c and mod_catalog_paths.c reach outside themselves
const char *menu_text(UiTextId id) {
    (void)id;
    return "";
}
CatCategory cat_category_of(const char *id) {
    (void)id;
    return (CatCategory)0;
}
const CatRow *cat_row(int i) {
    (void)i;
    return NULL;
}
int cat_remote_path(const char *id, const char *rel, char *out, size_t cap) {   // mod_catalog_remote.c: tested apart
    (void)id, (void)rel;
    if (out && cap) out[0] = 0;
    return 0;
}
int cat_source_file(int row, const char *rel, char *out, size_t cap) {
    (void)row, (void)rel, (void)out, (void)cap;
    return 0;
}

static void warn(void *ctx, const char *what) {
    (void)ctx;
    printf("warn %s\n", what);
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "source")) {
        printf("source %d\n", cat_source_of(argv[2], 0));
        return 0;
    }
    if (argc >= 6 && !strcmp(argv[1], "judge")) {
        char why[160];
        const int v = cat_media_judge(atoi(argv[2]), strtoull(argv[3], NULL, 10), atoi(argv[4]), atoi(argv[5]), why, sizeof why);
        printf("judge %d %s\n", v, why);
        return 0;
    }
    if (argc >= 2 && !strcmp(argv[1], "limits")) {
        printf("limits %u %u\n", (unsigned)cat_media_max_bytes(CAT_PIC_COVER), (unsigned)cat_media_max_bytes(CAT_PIC_GALLERY));
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "size")) {
        char t[24];
        printf("size %s\n", cat_media_size(strtoull(argv[2], NULL, 10), t, sizeof t));
        return 0;
    }
    if (argc >= 4 && !strcmp(argv[1], "card")) {
        FILE *f = fopen(argv[2], "rb");
        if (!f) return 2;
        static char buf[1 << 16];
        const size_t n = fread(buf, 1, sizeof buf, f);
        fclose(f);
        static CatRow r;
        cat_card_defaults(&r, "test-mod");
        cat_card_json(&r, buf, n, strcmp(argv[3], "en") ? argv[3] : NULL, warn, NULL);
        printf("shots %d\n", r.shot_count);
        for (int i = 0; i < r.shot_count; i++) printf("shot %d %s | %s\n", i, r.shots[i], r.shot_caption[i]);
        printf("cover %s\n", r.cover);
        printf("video %s\n", r.link_video);
        return 0;
    }
    return 2;
}
