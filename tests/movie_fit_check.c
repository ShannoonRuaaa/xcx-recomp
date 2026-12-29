// Checks of the production movie shape fit (runtime/ov_movie.c, from "// ---- Keeping the movie's shape" to
// "static int free_out") against synthetic I420 planes: the geometry of movie_fit_new and the black-bar result of
// movie_fit_apply. Built and run by tests/movie_fit_check.py.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void rt_log(const char *fmt, ...) { (void)fmt; }   // movie_fit_new logs on out of memory only

typedef struct MovieFit MovieFit;
#include "movie_fit.c"

static int checks, failures;
#define CHECK(condition, name) do { \
    checks++; \
    if (!(condition)) { failures++; printf("FAIL movie fit: %s\n", name); } \
} while (0)

static void fill(uint8_t *p, size_t n, uint8_t v) { memset(p, v, n); }

int main(void) {
    CHECK(movie_fit_new(1920, 1080, 1920, 1080) == NULL, "matching shapes need no fit");
    CHECK(movie_fit_new(1920, 1080, 1919, 1080) == NULL, "shapes within 1% need no fit");
    CHECK(movie_fit_new(8, 8, 16, 16) == NULL, "tiny frames are not fitted");
    CHECK(movie_fit_new(1921, 1080, 2560, 1080) == NULL, "odd frame sizes are not fitted");

    MovieFit *wide = movie_fit_new(1920, 1080, 2560, 1080);   // wider output: squeeze sideways
    CHECK(wide != NULL, "a wider output gets a fit");
    if (wide) {
        CHECK(wide->pw < 1920 && wide->ph == 1080 && wide->x0 > 0 && wide->y0 == 0,
              "wider output squeezes sideways, centred");
        CHECK(wide->x0 % 2 == 0 && wide->pw % 2 == 0, "the picture corner and size stay even");
        uint8_t *y = malloc(1920 * 1080), *u = malloc(960 * 540), *v = malloc(960 * 540);
        uint8_t *dst = malloc(1920 * 1080 + 1920 * 540);
        fill(y, 1920 * 1080, 100); fill(u, 960 * 540, 90); fill(v, 960 * 540, 110);
        const uint8_t *planes[3] = {y, u, v};
        int stride[3] = {1920, 960, 960};
        movie_fit_apply(wide, planes, stride, dst);
        CHECK(dst[0] == 16 && dst[wide->x0 - 1] == 16, "the left bar is limited-range black");
        CHECK(dst[wide->x0] == 100 && dst[wide->x0 + wide->pw - 1] == 100, "a constant picture stays constant");
        CHECK(dst[1920 * 1079 + 1919] == 16, "the right bar is black on the last row");
        uint8_t *uv = dst + 1920 * 1080;
        CHECK(uv[0] == 128 && uv[2 * (wide->x0 / 2)] == 90 && uv[2 * (wide->x0 / 2) + 1] == 110,
              "chroma bars are 128 and the picture keeps its U and V");
        free(y); free(u); free(v); free(dst);
        movie_fit_free(wide);
    }

    FitAxis narrow = {0};
    if (axis_build(&narrow, 1440, 2)) {
        for (int i = 0; i < narrow.n; i++) {
            unsigned total = 0;
            for (int t = 0; t < narrow.taps; t++) total += narrow.wt[i * narrow.taps + t];
            CHECK(total == FIT_ONE, "a narrow output preserves the total weight");
        }
    } else CHECK(0, "build the narrow filter");
    axis_free(&narrow);

    MovieFit *tall = movie_fit_new(1920, 1080, 1920, 1200);   // taller output: squeeze vertically
    CHECK(tall != NULL, "a taller output gets a fit");
    if (tall) {
        CHECK(tall->ph < 1080 && tall->pw == 1920 && tall->y0 > 0 && tall->x0 == 0,
              "taller output squeezes vertically, centred");
        movie_fit_free(tall);
    }
    printf("Movie fit: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
