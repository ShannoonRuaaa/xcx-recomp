// Reads and scales pictures as the mod catalog does (runtime/ui/catalog_decode.h, catalog_shrink.h), for
// tests/mod_catalog_media_test.py.
//
//   decode <file>                    -> "decode <w> <h> <first texel> <last texel> <the largest buffer grown to>", w and h
//                                       0 and no texels when it is refused
//   shrink <w> <h> <max_w> <max_h>   -> "shrink <w> <h> <1 when every texel is the picture's color>"
//
// The picture shrink scales is one color, and the texels after it, which nothing may read, are another.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t grown;
static void *counted_realloc(void *p, size_t size) {
    if (size > grown) grown = size;
    return realloc(p, size);
}
#define realloc counted_realloc
#include "ui/catalog_decode.h"
#undef realloc
#include "ui/catalog_shrink.h"

int main(int argc, char **argv) {
    if (argc == 6 && !strcmp(argv[1], "shrink")) {
        uint32_t w = (uint32_t)atoi(argv[2]), h = (uint32_t)atoi(argv[3]);
        const uint32_t max_w = (uint32_t)atoi(argv[4]), max_h = (uint32_t)atoi(argv[5]);
        // the texels after it: as many as a square of the longer side has, which the largest factor cannot pass
        const size_t n = (size_t)w * h * 4, side = w > h ? w : h, all = n + side * side * 4;
        uint8_t *px = malloc(all);
        if (!px) return 1;
        memset(px, 40, n);
        memset(px + n, 200, all - n);
        cat_shrink(px, &w, &h, max_w, max_h);
        int same = 1;
        for (size_t i = 0; i < (size_t)w * h * 4; i++) same &= px[i] == 40;
        printf("shrink %u %u %d\n", w, h, same);
        free(px);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "decode")) {
        static uint8_t file[1 << 20];
        FILE *f = fopen(argv[2], "rb");
        if (!f) return 1;
        const size_t n = fread(file, 1, sizeof file, f);
        fclose(f);
        int w = 0, h = 0;
        uint8_t *px = cat_picture_size(file, n, &w, &h) ? cat_picture_decode(file, n, &w, &h) : NULL;
        if (px) {
            const uint8_t *e = px + ((size_t)w * h - 1) * 4;
            printf("decode %d %d %02x%02x%02x%02x %02x%02x%02x%02x %zu\n", w, h, px[0], px[1], px[2], px[3], e[0], e[1], e[2],
                   e[3], grown);
        } else {
            printf("decode 0 0 %zu\n", grown);
        }
        stbi_image_free(px);
        return 0;
    }
    return 2;
}
