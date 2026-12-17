// Driver for tests/map_ground_test.py: runs runtime/map_ground.c on a group chunk, a vertex data chunk and a ground
// file, and writes the built chunks, or prints the reason it was refused.
//   map_ground_check <chunk> <vertex data> <ground> <material> <x> <y> <z> <vdi> <out>
//   -> "OK <template vertex data> <vertex data chunks> <lo xyz> <hi xyz>" (<out>: the group chunk, <out>.<k>: vertex
//   data chunk k) or "REFUSED <why>"
#include <stdio.h>
#include <stdlib.h>

#include "map_ground.h"

static unsigned char *load(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) exit(2);
    fseek(f, 0, SEEK_END);
    *n = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc(*n ? *n : 1);   // exactly the file's size, so a sanitizer sees a read past it
    if (!b || fread(b, 1, *n, f) != *n) exit(2);
    fclose(f);
    return b;
}

static void save(const char *path, const unsigned char *b, size_t n) {
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(b, 1, n, f) != n) exit(2);
    fclose(f);
}

int main(int argc, char **argv) {
    if (argc != 10) return 2;
    size_t n, sn, gn, on;
    unsigned char *src = load(argv[1], &n), *svd = load(argv[2], &sn), *g = load(argv[3], &gn), *out;
    unsigned material = (unsigned)strtoul(argv[4], NULL, 10), vdi = (unsigned)strtoul(argv[8], NULL, 10), tmpl;
    float pos[3] = {strtof(argv[5], NULL), strtof(argv[6], NULL), strtof(argv[7], NULL)}, lo[3], hi[3];
    char why[256];
    if (!map_ground_check(g, gn, why, sizeof why) || !map_ground_template(src, n, material, &tmpl, why, sizeof why)) {
        printf("REFUSED %s\n", why);
        free(src), free(svd), free(g);
        return 0;
    }
    uint32_t nvd = map_ground_chunks(g);
    MapGroundData *vd = calloc((size_t)nvd + 1, sizeof *vd);
    if (!vd) return 2;
    if (map_ground_group(src, n, svd, sn, g, gn, material, pos, vdi, nvd + 1, &out, &on, vd, lo, hi, why, sizeof why) == 1)
        return 2;   // a file with another chunk count than the caller read is refused
    if (map_ground_group(src, n, svd, sn, g, gn, material, pos, vdi, nvd, &out, &on, vd, lo, hi, why, sizeof why) != 1) {
        for (uint32_t k = 0; k < nvd; k++)
            if (vd[k].d) return 2;   // nothing is left for the caller to free
        printf("REFUSED %s\n", why);
        free(vd), free(src), free(svd), free(g);
        return 0;
    }
    save(argv[9], out, on);
    for (uint32_t k = 0; k < nvd; k++) {
        char p[1200];
        snprintf(p, sizeof p, "%s.%u", argv[9], k);
        save(p, vd[k].d, vd[k].n);
        free(vd[k].d);
    }
    printf("OK %u %u %.9g %.9g %.9g %.9g %.9g %.9g\n", tmpl, nvd, lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
    free(vd);
    free(out);
    free(src);
    free(svd);
    free(g);
    return 0;
}
