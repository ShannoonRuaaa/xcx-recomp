// Compare the mirror counter against an independent byte-range intersection for every 64 KiB region.
#include <assert.h>
#include "mirror_coverage.h"

static void check(uint64_t size) {
    uint64_t step = 65536;
    uint64_t edges[] = {0, 1, step - 1, step, step + 1, 2 * step, size, size + 1, UINT64_MAX};
    for (size_t i = 0; i < sizeof edges / sizeof *edges; i++) {
        for (size_t j = 0; j < sizeof edges / sizeof *edges; j++) {
            MirrorCoverage *c = mirror_coverage_new(size);
            assert(c && c->covered == 0 && !c->remainder);
            uint64_t off = edges[i], len = edges[j], want = 0;
            for (uint64_t lo = 0; lo < size; lo += step) {
                uint64_t hi = lo + step < size ? lo + step : size;
                if (len && off < hi && (off >= lo || len > lo - off)) want += hi - lo;
            }
            mirror_coverage_mark(c, size, off, len, 0);
            assert(c->covered == want);
            mirror_coverage_mark(c, size, off, len, 0);
            assert(c->covered == want);
            free(c);
        }
    }
}

int main(void) {
    check(0);
    check(1);
    check(65535);
    check(65536);
    check(65537);
    check(196607);
    for (int life = 0; life < 2; life++) {
        MirrorCoverage *c = mirror_coverage_new(131073);
        assert(c && c->covered == 0 && !c->remainder);
        mirror_coverage_mark(c, 131073, 65535, 2, 0);
        assert(c->covered == 131072);
        mirror_coverage_mark(c, 131073, 131071, 2, 1);
        assert(c->covered == 131073 && c->remainder == 1);
        mirror_coverage_mark(c, 131073, 0, 131073, 1);
        mirror_coverage_mark(c, 131073, 131072, 1, 0);
        assert(c->covered == 131073 && c->remainder == 1);
        free(c);
    }
}
