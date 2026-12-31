// The mod catalog's picture rules (mod_catalog_media.h).
#include "mod_catalog_media.h"

#include <stdio.h>

static const char *kind_name(int kind) {
    return kind == CAT_PIC_COVER ? "cover" : kind == CAT_PIC_SHELF ? "collection cover" : "picture";
}

uint64_t cat_media_max_bytes(int kind) { return kind == CAT_PIC_COVER ? CAT_MEDIA_COVER_BYTES : CAT_MEDIA_GALLERY_BYTES; }

const char *cat_media_size(uint64_t bytes, char *out, size_t cap) {
    const uint64_t kb = (bytes + 1023) >> 10, tenths = (bytes * 10 + (1u << 20) - 1) >> 20;
    if (kb < 1024) snprintf(out, cap, "%u KB", (unsigned)kb);
    else if (tenths % 10) snprintf(out, cap, "%u.%u MB", (unsigned)(tenths / 10), (unsigned)(tenths % 10));
    else snprintf(out, cap, "%u MB", (unsigned)(tenths / 10));
    return out;
}

int cat_media_judge(int kind, uint64_t bytes, int w, int h, char *why, size_t cap) {
    char none[1];
    if (!why || !cap) why = none, cap = sizeof none;
    why[0] = 0;
    const uint64_t max_bytes = cat_media_max_bytes(kind);
    const int max_w = kind == CAT_PIC_COVER ? CAT_MEDIA_COVER_W : CAT_MEDIA_GALLERY_W;
    const int max_h = kind == CAT_PIC_COVER ? CAT_MEDIA_COVER_H : CAT_MEDIA_GALLERY_H;
    if (bytes > max_bytes) {
        char size[24], most[24];
        snprintf(why, cap, "%s is %s, over the %s limit: skipped", kind_name(kind), cat_media_size(bytes, size, sizeof size),
                 cat_media_size(max_bytes, most, sizeof most));
        return CAT_MEDIA_SKIP;
    }
    if (w <= 0 || h <= 0) {
        snprintf(why, cap, "%s is not a PNG or JPEG the catalog can read: skipped", kind_name(kind));
        return CAT_MEDIA_SKIP;
    }
    if (w > CAT_MEDIA_HARD_DIM || h > CAT_MEDIA_HARD_DIM) {
        snprintf(why, cap, "%s is %d x %d, over %d on a side: skipped", kind_name(kind), w, h, CAT_MEDIA_HARD_DIM);
        return CAT_MEDIA_SKIP;
    }
    if (w > max_w || h > max_h) {
        snprintf(why, cap, "%s is %d x %d, over %d x %d: shown scaled down", kind_name(kind), w, h, max_w, max_h);
        return CAT_MEDIA_SCALED;
    }
    // 16:9 within 1 % (1366 x 768 passes): the card and the page cut anything else around its middle
    const long a = (long)w * 9, b = (long)h * 16, d = a > b ? a - b : b - a;
    if (d * 100 > b) {
        snprintf(why, cap, "%s is %d x %d, not 16:9: its edges are cut off", kind_name(kind), w, h);
        return CAT_MEDIA_SCALED;
    }
    return CAT_MEDIA_OK;
}

int cat_media_budget_cut(const int64_t *bytes, const int *kinds, int n) {
    uint64_t sum = 0;
    for (int i = 0; i < n; i++) {
        if (bytes[i] < 0) continue;
        if ((uint64_t)bytes[i] > cat_media_max_bytes(kinds[i])) continue;   // skipped on its own: never loaded
        sum += (uint64_t)bytes[i];
        if (sum > CAT_MEDIA_MOD_BYTES) return i;
    }
    return n;
}
