// A mod's PNG or JPEG picture as texels, for the picture thread (ui/catalog_covers.cpp, the only file of the game that
// includes this); in a header of its own so that tests/mod_catalog_shrink_check.c runs the same code. Plain C.
#pragma once

#include <stdint.h>
#include <stdlib.h>

#include "mod_catalog_media.h"

// The most a buffer may grow to while a picture is decoded. stb_image makes every buffer it can size beforehand with
// malloc and grows two with realloc: a PNG's packed data, as long as its chunks say they are, and the unpacked data, as
// long as they turn out to be. A 291 KB file of a 16 x 9 picture took 298 MB that way.
static __thread size_t cat_grow_max;
static void *cat_grow(void *p, size_t size) {
    return size <= cat_grow_max ? realloc(p, size) : NULL;   // NULL: stb gives the picture up and frees what it has
}

// stb_image (third_party/stb, MIT or public domain; THIRD_PARTY_NOTICES.md), PNG and JPEG only, its code built here
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS CAT_MEDIA_HARD_DIM
#define STBI_MALLOC(size) malloc(size)
#define STBI_REALLOC(p, size) cat_grow(p, size)
#define STBI_FREE(p) free(p)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#include "third_party/stb/stb_image.h"
#pragma clang diagnostic pop

// The picture's size from its header: 1, or 0 when it has none.
static int cat_picture_size(const uint8_t *file, size_t n, int *w, int *h) {
    int comp;
    return stbi_info_from_memory(file, (int)n, w, h, &comp);
}

// The picture as RGBA texels (free them with stbi_image_free), or NULL.
static uint8_t *cat_picture_decode(const uint8_t *file, size_t n, int *w, int *h) {
    int comp;
    if (!stbi_info_from_memory(file, (int)n, w, h, &comp)) return NULL;
    // the unpacked data: a filter byte and the texels of each row. stb doubles a buffer that is too small, and an
    // interlaced picture has more rows than its height, so twice that; the packed data doubles past the file's size.
    const size_t texel = (size_t)comp * (stbi_is_16_bit_from_memory(file, (int)n) ? 2 : 1);
    const size_t raw = 2 * (size_t)*h * (1 + (size_t)*w * texel), packed = 2 * n;
    cat_grow_max = raw > packed ? raw : packed;
    if (cat_grow_max < 16384) cat_grow_max = 16384;
    uint8_t *px = stbi_load_from_memory(file, (int)n, w, h, &comp, 4);
    cat_grow_max = 0;
    return px;
}
