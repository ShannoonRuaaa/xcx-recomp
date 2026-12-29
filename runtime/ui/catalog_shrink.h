// What the picture thread (ui/catalog_covers.cpp) does to a mod's picture without the graphics device, in a header of its
// own so that tests/mod_catalog_shrink_check.c runs the same code. Plain C.
#pragma once

#include <stddef.h>
#include <stdint.h>

// RGBA texels w x h, box-filtered down by a whole factor until at most max_w x max_h (in place; *w, *h updated). A picture
// thinner than the factor keeps its one row or column, filtered over the texels it has.
static void cat_shrink(uint8_t *px, uint32_t *w, uint32_t *h, uint32_t max_w, uint32_t max_h) {
    uint32_t f = 1;
    while (*w / f > max_w || *h / f > max_h) f++;
    if (f == 1) return;
    const uint32_t nw = *w / f ? *w / f : 1, nh = *h / f ? *h / f : 1;
    const uint32_t fw = f < *w ? f : *w, fh = f < *h ? f : *h;
    for (uint32_t y = 0; y < nh; y++)
        for (uint32_t x = 0; x < nw; x++) {
            uint32_t sum[4] = {0, 0, 0, 0};
            for (uint32_t dy = 0; dy < fh; dy++)
                for (uint32_t dx = 0; dx < fw; dx++) {
                    const uint8_t *s = px + (((size_t)(y * f + dy) * *w) + x * f + dx) * 4;
                    for (int c = 0; c < 4; c++) sum[c] += s[c];
                }
            uint8_t *d = px + ((size_t)y * nw + x) * 4;   // never ahead of what is still to be read
            for (int c = 0; c < 4; c++) d[c] = (uint8_t)(sum[c] / (fw * fh));
        }
    *w = nw, *h = nh;
}
