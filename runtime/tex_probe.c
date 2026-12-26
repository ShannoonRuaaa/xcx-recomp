// xcx.exe --probe-vkmem: texture memory checks. The CPU part: block-linear copies against an
// independent reference, ASTC void-extent blocks, and the NVN -> VkFormat table against GPU0. The GPU part:
// guest heap imported as a VkBuffer, write watch against CPU, GPU and ReadFile writes, the virtual-pool page table,
// and textures uploaded from block-linear storage and read back.
// The reference swizzler walks the GOBs in storage order and places each byte by bit operations, so it shares no
// addressing code with nvn_bl_offset.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host.h"
#include "nvn_api.h"
#include "tex.h"
#include "vk.h"
#include "platform/platform.h"

static uint64_t g_rng = 0x9E3779B97F4A7C15ull;
static uint8_t rnd8(void) {
    g_rng ^= g_rng << 13; g_rng ^= g_rng >> 7; g_rng ^= g_rng << 17;
    return (uint8_t)(g_rng >> 32);
}

// Byte offset inside a 64 x 8 GOB from the bit layout: x[3:0] -> 0-3, y[0] -> 4, x[4] -> 5, y[2:1] -> 6-7, x[5] -> 8.
static unsigned gob_bits(unsigned x, unsigned y) {
    return (x & 15) | (y & 1) << 4 | (x >> 4 & 1) << 5 | (y >> 1 & 3) << 6 | (x >> 5 & 1) << 8;
}

// lin: slices * rows * row_bytes (tight). bl: block-linear storage, pre-filled with a marker.
static void ref_swizzle(const uint8_t *lin, uint8_t *bl, uint32_t row_bytes, uint32_t rows, uint32_t slices,
                        unsigned th, unsigned td) {
    uint32_t bh = 1u << th, bd = 1u << td;
    uint32_t gx = (row_bytes + 63) / 64, by = (rows + 8 * bh - 1) / (8 * bh), bz = (slices + bd - 1) / bd;
    uint8_t *p = bl;
    for (uint32_t kz = 0; kz < bz; kz++)
        for (uint32_t ky = 0; ky < by; ky++)
            for (uint32_t kx = 0; kx < gx; kx++)
                for (uint32_t z = 0; z < bd; z++)          // GOBs of a block: y fastest, then z
                    for (uint32_t g = 0; g < bh; g++) {
                        for (unsigned y = 0; y < 8; y++)
                            for (unsigned x = 0; x < 64; x++) {
                                uint32_t ax = kx * 64 + x, ay = (ky * bh + g) * 8 + y, az = kz * bd + z;
                                if (ax < row_bytes && ay < rows && az < slices)
                                    p[gob_bits(x, y)] = lin[((size_t)az * rows + ay) * row_bytes + ax];
                            }
                        p += 512;
                    }
}

static size_t bl_size(uint32_t row_bytes, uint32_t rows, uint32_t slices, unsigned th, unsigned td) {
    uint32_t bh = 1u << th, bd = 1u << td;
    return (size_t)((row_bytes + 63) / 64) * ((rows + 8 * bh - 1) / (8 * bh)) * ((slices + bd - 1) / bd) * 512 * bh * bd;
}

static unsigned g_cases;

static int check_swizzle(uint32_t row_bytes, uint32_t rows, uint32_t slices, unsigned th, unsigned td, uint32_t bpb) {
    size_t n = (size_t)row_bytes * rows * slices, bn = bl_size(row_bytes, rows, slices, th, td);
    uint8_t *lin = malloc(n), *back = malloc(n), *ref = malloc(bn), *got = malloc(bn);
    for (size_t i = 0; i < n; i++) lin[i] = rnd8();
    memset(ref, 0xEE, bn);
    memset(got, 0xEE, bn);
    ref_swizzle(lin, ref, row_bytes, rows, slices, th, td);
    tex_bl_copy(got, lin, row_bytes, row_bytes, rows, slices, th, td, 0);
    int bad = 0;
    if (memcmp(ref, got, bn)) { printf("probe-vkmem: FAIL swizzle bpb=%u th=%u td=%u %ux%ux%u differs from the reference\n", bpb, th, td, row_bytes, rows, slices); bad = 1; }
    memset(back, 0, n);
    tex_bl_copy(ref, back, row_bytes, row_bytes, rows, slices, th, td, 1);
    if (!bad && memcmp(lin, back, n)) { printf("probe-vkmem: FAIL deswizzle bpb=%u th=%u td=%u %ux%ux%u differs from the source\n", bpb, th, td, row_bytes, rows, slices); bad = 1; }
    g_cases++;
    free(lin); free(back); free(ref); free(got);
    return bad;
}

static int test_deswizzle(void) {
    static const uint32_t bpbs[] = {1, 2, 4, 8, 16};
    for (unsigned b = 0; b < 5; b++)
        for (unsigned th = 0; th <= 5; th++) {
            uint32_t w = 37 * bpbs[b];
            if (check_swizzle(w, 61, 1, th, 0, bpbs[b])) return 1;        // spans several blocks in x and y
            if (check_swizzle(bpbs[b], 1, 1, th, 0, bpbs[b])) return 1;   // one block
            if (check_swizzle(70 * bpbs[b], 9, 1, th, 0, bpbs[b])) return 1;
        }
    for (unsigned td = 1; td <= 3; td++)                                  // 3D: depth 5 against block depths 2, 4, 8
        for (unsigned th = 0; th <= 2; th++)
            if (check_swizzle(23 * 4, 19, 5, th, td, 4)) return 1;

    // Through a descriptor: RGBA8 2D with mip levels, level 1 and 2, layer 0, against the reference on the same geometry.
    nvn_texdesc d = {.target = 1, .format = 0x25, .width = 200, .height = 150, .depth = 1, .levels = 4};
    nvn_texlayout L;
    nvn_tex_layout(&d, &L);
    uint8_t *store = malloc(L.size), *lin;
    for (uint64_t i = 0; i < L.size; i++) store[i] = rnd8();
    for (unsigned lv = 0; lv < 4; lv++) {
        uint32_t rb, rows, sl, bpb; uint64_t base; unsigned th, td;
        if (nvn_deswizzle_geom(&d, lv, 0, &rb, &rows, &sl, &base, &th, &td, &bpb)) { printf("probe-vkmem: FAIL geometry of level %u\n", lv); return 1; }
        size_t pitch = rb + 16, n = (size_t)pitch * rows;
        lin = calloc(1, n);
        if (nvn_deswizzle(&d, lv, 0, store, lin, pitch)) { printf("probe-vkmem: FAIL nvn_deswizzle level %u\n", lv); return 1; }
        size_t bn = bl_size(rb, rows, sl, th, td);
        uint8_t *tight = malloc((size_t)rb * rows), *ref0 = malloc(bn), *ref1 = malloc(bn);
        for (uint32_t y = 0; y < rows; y++) memcpy(tight + (size_t)y * rb, lin + (size_t)y * pitch, rb);
        memset(ref0, 0x00, bn);
        memset(ref1, 0xFF, bn);
        ref_swizzle(tight, ref0, rb, rows, sl, th, td);
        ref_swizzle(tight, ref1, rb, rows, sl, th, td);
        // bytes where both fills agree were written by the reference; the untouched storage must hold the same
        for (size_t i = 0; i < bn; i++)
            if (ref0[i] == ref1[i] && store[base + i] != ref0[i]) { printf("probe-vkmem: FAIL level %u differs from the reference at byte %zu\n", lv, i); return 1; }
        // swizzling the linear copy back leaves the storage unchanged
        uint8_t *keep = malloc(bn);
        memcpy(keep, store + base, bn);
        if (nvn_swizzle(&d, lv, 0, lin, pitch, store)) { printf("probe-vkmem: FAIL nvn_swizzle level %u\n", lv); return 1; }
        if (memcmp(keep, store + base, bn)) { printf("probe-vkmem: FAIL swizzle round trip level %u\n", lv); return 1; }
        free(keep); free(ref0); free(ref1);
        g_cases++;
        free(lin); free(tight);
    }
    free(store);
    return 0;
}

// nvn_texels_box against the whole-level path on random boxes: a box read equals the box cut from the deswizzled level,
// and a box write leaves the storage as deswizzle, overwrite the box, swizzle does (nothing outside the box changes).
static int check_box(const nvn_texdesc *d, unsigned lv, unsigned layer) {
    uint32_t rb, rows, sl, bpb; uint64_t base; unsigned th, td;
    if (nvn_deswizzle_geom(d, lv, layer, &rb, &rows, &sl, &base, &th, &td, &bpb)) { printf("probe-vkmem: FAIL box geometry\n"); return 1; }
    nvn_texlayout L;
    nvn_tex_layout(d, &L);
    uint8_t *store = malloc(L.size), *want = malloc(L.size), *lin = malloc((size_t)rb * rows * sl);
    for (uint64_t i = 0; i < L.size; i++) store[i] = rnd8();
    uint32_t cols = rb / bpb;
    for (int k = 0; k < 8; k++) {
        uint32_t bx = rnd8() % cols, bn = 1 + rnd8() % (cols - bx), y = rnd8() % rows, h = 1 + rnd8() % (rows - y);
        uint32_t z = sl > 1 ? rnd8() % sl : 0, x = bx * bpb, wb = bn * bpb;
        size_t pitch = wb + 8;
        uint8_t *box = malloc(pitch * h), *ref = malloc(pitch * h);
        // read
        if (nvn_deswizzle(d, lv, layer, store, lin, rb)) { printf("probe-vkmem: FAIL box deswizzle\n"); return 1; }
        memset(box, 0xAB, pitch * h), memset(ref, 0xAB, pitch * h);
        for (uint32_t r = 0; r < h; r++) memcpy(ref + r * pitch, lin + ((size_t)z * rows + y + r) * rb + x, wb);
        if (nvn_texels_box(d, lv, layer, x, y, z, wb, h, store, box, pitch, 1) || memcmp(box, ref, pitch * h)) {
            printf("probe-vkmem: FAIL box read format %#x level %u layer %u box %u,%u,%u %ux%u\n", d->format, lv, layer, x, y, z, wb, h);
            return 1;
        }
        // write
        for (size_t i = 0; i < pitch * h; i++) box[i] = rnd8();
        memcpy(want, store, L.size);
        for (uint32_t r = 0; r < h; r++) memcpy(lin + ((size_t)z * rows + y + r) * rb + x, box + r * pitch, wb);
        if (nvn_swizzle(d, lv, layer, lin, rb, want)) { printf("probe-vkmem: FAIL box swizzle\n"); return 1; }
        if (nvn_texels_box(d, lv, layer, x, y, z, wb, h, store, box, pitch, 0) || memcmp(store, want, L.size)) {
            printf("probe-vkmem: FAIL box write format %#x level %u layer %u box %u,%u,%u %ux%u\n", d->format, lv, layer, x, y, z, wb, h);
            return 1;
        }
        g_cases++;
        free(box), free(ref);
    }
    free(store), free(want), free(lin);
    return 0;
}

static int test_box(void) {
    // one format per block size: 1, 8 and 16 bytes per texel, 8 and 16 bytes per 4x4 block
    int fmt[5] = {0}, n = 0;
    static const int want_bpb[5] = {1, 8, 16, 8, 16}, want_bw[5] = {1, 1, 1, 4, 4};
    for (int f = 1; f < 0x200 && n < 5; f++) {
        int bw, bh, bpb = nvn_fmt_bpb(f, &bw, &bh);
        for (int i = 0; i < 5; i++)
            if (!fmt[i] && bpb == want_bpb[i] && bw == want_bw[i] && bh == bw) fmt[i] = f, n++;
    }
    for (int i = 0; i < 5; i++) {
        if (!fmt[i]) continue;
        nvn_texdesc d2 = {.target = 1, .format = fmt[i], .width = 300, .height = 170, .depth = 1, .levels = 3};
        nvn_texdesc da = {.target = 4, .format = fmt[i], .width = 96, .height = 80, .depth = 3, .levels = 2};
        nvn_texdesc d3 = {.target = 2, .format = fmt[i], .width = 72, .height = 40, .depth = 5, .levels = 2};
        for (unsigned lv = 0; lv < 2; lv++)
            if (check_box(&d2, lv, 0) || check_box(&da, lv, 2) || check_box(&d3, lv, 0)) return 1;
    }
    return 0;
}

// ---- ASTC ----
static void void_block(uint8_t b[16], uint16_t r, uint16_t g, uint16_t bl, uint16_t a, int hdr) {
    uint64_t lo = 0xFFFFFFFFFFFFFDFCull;     // 0x1FC mode, LDR, reserved bits 11, extent all ones
    if (hdr) lo |= 0x200;
    memcpy(b, &lo, 8);
    uint16_t c[4] = {r, g, bl, a};
    memcpy(b + 8, c, 8);
}

static unsigned g_astc_blocks;

static int test_astc(void) {
    static const uint8_t dims[14][2] = {{4, 4}, {5, 4}, {5, 5}, {6, 5}, {6, 6}, {8, 5}, {8, 6},
                                        {8, 8}, {10, 5}, {10, 6}, {10, 8}, {10, 10}, {12, 10}, {12, 12}};
    for (int i = 0; i < 14; i++) {
        unsigned bw = dims[i][0], bh = dims[i][1];
        // a 3x2 grid of void-extent blocks cropped to a size that cuts the last column and row
        unsigned w = bw * 3 - 1, h = bh * 2 - 1;
        uint8_t blocks[6 * 16];
        uint8_t want[6][4];
        for (int k = 0; k < 6; k++) {
            uint8_t c[4];
            for (int j = 0; j < 4; j++) c[j] = rnd8();
            // UNORM16 = c * 257 gives back c in the top 8 bits, plus noise in the low byte that must be dropped
            uint16_t v[4];
            for (int j = 0; j < 4; j++) v[j] = (uint16_t)(c[j] << 8 | rnd8());
            void_block(blocks + 16 * k, v[0], v[1], v[2], v[3], 0);
            memcpy(want[k], c, 4);
        }
        uint8_t *out = calloc(1, (size_t)w * h * 4);
        for (int s = 0; s < 2; s++) {
            astc_decode_ldr(blocks, w, h, bw, bh, s, out);
            for (unsigned y = 0; y < h; y++)
                for (unsigned x = 0; x < w; x++)
                    if (memcmp(out + ((size_t)y * w + x) * 4, want[y / bh * 3 + x / bw], 4)) {
                        printf("probe-vkmem: FAIL astc %ux%u void extent at (%u,%u)\n", bw, bh, x, y);
                        return 1;
                    }
        }
        free(out);
        // HDR void extent is an error block in LDR: magenta, and astc_decode_block reports it
        uint8_t hb[16], tmp[12 * 12 * 4];
        void_block(hb, 0x1234, 0x5678, 0x9ABC, 0xDEF0, 1);
        if (astc_decode_block(hb, bw, bh, false, tmp) || memcmp(tmp, "\xff\x00\xff\xff", 4)) {
            printf("probe-vkmem: FAIL astc %ux%u HDR void extent is not an error block\n", bw, bh);
            return 1;
        }
        g_astc_blocks += 7;
    }
    // sRGB void extent: the colour is the stored top byte as well (no transfer curve for constant blocks)
    uint8_t b[16], px[16 * 4];
    void_block(b, 0xFF00, 0x8000, 0x0100, 0xFFFF, 0);
    astc_decode_block(b, 4, 4, true, px);
    if (memcmp(px, "\xff\x80\x01\xff", 4)) { printf("probe-vkmem: FAIL astc sRGB void extent\n"); return 1; }
    g_astc_blocks++;
    // the worker-pool decode gives the same bytes: random blocks (every mode, error blocks included), cropped edges
    for (int i = 0; i < 14; i++) {
        unsigned bw = dims[i][0], bh = dims[i][1], w = 1021, h = 517, n = (w + bw - 1) / bw * ((h + bh - 1) / bh);
        uint8_t *blk = malloc((size_t)n * 16), *a = malloc((size_t)w * h * 4), *m = malloc((size_t)w * h * 4);
        for (size_t k = 0; k < (size_t)n * 16; k++) blk[k] = rnd8();
        for (int s = 0; s < 2; s++) {
            memset(a, 0x11, (size_t)w * h * 4), memset(m, 0x22, (size_t)w * h * 4);
            astc_decode_ldr(blk, w, h, bw, bh, s, a);
            astc_decode_ldr_mt(blk, w, h, bw, bh, s, m);
            if (memcmp(a, m, (size_t)w * h * 4)) {
                printf("probe-vkmem: FAIL astc %ux%u: the worker-pool decode differs from astc_decode_ldr\n", bw, bh);
                return 1;
            }
        }
        free(blk), free(a), free(m);
        g_astc_blocks += n;
    }
    return 0;
}

// ---- formats ----
static unsigned n_mapped, n_supported, n_unmapped, n_unsupported, n_fallback;

static int test_formats(void) {
    if (!vk_init()) { printf("probe-vkmem: FAIL vk_init\n"); return 1; }
    printf("probe-vkmem: GPU %s\n", vk_ctx()->props.deviceName);
    for (int f = 0; f <= 0x9C; f++) {
        TexVkFormat t;
        int ok = tex_vk_format(f, &t);
        if (!ok) {
            n_unmapped++;
            printf("probe-vkmem: unmapped %#x: %s\n", f, t.reason ? t.reason : "(no reason)");
            if (!t.reason) return 1;
            continue;
        }
        n_mapped++;
        if (t.vk != t.ideal) n_fallback++;
        int bw, bh, bpb = nvn_fmt_bpb(f, &bw, &bh);
        if (t.astc_bw && (bpb != 16 || bw != t.astc_bw || bh != t.astc_bh)) {
            printf("probe-vkmem: FAIL ASTC format %#x: block %dx%d/%d bytes, table says %ux%u\n", f, bw, bh, bpb, t.astc_bw, t.astc_bh);
            return 1;
        }
        if (tex_vk_format_supported(&t)) n_supported++;
        else {
            n_unsupported++;
            printf("probe-vkmem: unsupported %#x: VkFormat %d lacks features %#x on this GPU\n", f, (int)t.vk, (unsigned)t.need);
        }
    }
    // The GPU-side promises of the fallbacks: RGBA8 and D32S8 must be usable, otherwise the fallback is empty.
    TexVkFormat t;
    tex_vk_format(0x79, &t);
    int ok_astc = tex_vk_format_supported(&t);
    tex_vk_format(0x35, &t);
    int ok_d = tex_vk_format_supported(&t) && t.vk == VK_FORMAT_D32_SFLOAT_S8_UINT;
    if (!ok_astc || !ok_d) { printf("probe-vkmem: FAIL fallback formats (RGBA8 %d, D32S8 %d)\n", ok_astc, ok_d); return 1; }
    return 0;
}

// ---- GPU part ----
#define GCHECK(cond, ...)                                                                                              \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            printf("probe-vkmem: FAIL ");                                                                              \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

static unsigned g_gpu_checks;
static uint64_t g_gpu_seen, g_rf_seen[2], g_rf_us[2];

static void copy_wait(VkBuffer src, VkDeviceSize so, VkBuffer dst, VkDeviceSize doff, VkDeviceSize n) {
    VkCommandBuffer cb = vk_upload_begin();
    VkBufferCopy rg = {so, doff, n};
    vkCmdCopyBuffer(cb, src, dst, 1, &rg);
    VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
                           .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT, .dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT,
                           .dstAccessMask = VK_ACCESS_2_HOST_READ_BIT};
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
    vkCmdPipelineBarrier2(cb, &di);
    vk_upload_end();
    vk_upload_flush(1);
}

// A CPU-visible pool over the guest heap: GPU writes land in guest memory, CPU writes are read by the GPU, write watch
// reports the CPU writes and the explicit ones. GPU writes are noted and reported as the replay does
// (vk_mem_gpu_pending, vk_gpu_written at the fence), and a GPU read follows vk_mem_shadow_sync as a submit does: with
// shadow storage that is what moves the bytes; with an import they are already in place.
static int test_import(pool_t *pool) {
    VkCtx *c = vk_ctx();
    uint8_t *m = pool->mem;
    uint64_t a = (uintptr_t)m, pages[64], n;
    GCHECK(vk_pool_init(pool), "vk_pool_init of a CPU-visible pool at %#llx", (unsigned long long)a);
    VkMemSpan sp;
    GCHECK(vk_mem_resolve(a + 0x1000, 0x20000, &sp) && sp.buffer && sp.offset == 0x1000 && sp.avail == pool->size - 0x1000,
           "resolve inside the imported pool (offset %#llx, avail %#llx)", (unsigned long long)sp.offset,
           (unsigned long long)sp.avail);
    GCHECK(!vk_mem_resolve(a + pool->size - 0x10, 0x20, &sp), "a range past the pool end resolved");
    g_gpu_checks += 2;

    VkBuffer sb;
    VmaAllocation sa;
    uint8_t *s = vk_staging(0x20000, &sb, &sa);
    for (int i = 0; i < 0x20000; i++) s[i] = rnd8();
    vmaFlushAllocation(c->vma, sa, 0, VK_WHOLE_SIZE);
    vk_mem_resolve(a + 0x1000, 0x20000, &sp);
    mem_written_pages(a, pool->size, pages, 64);
    vk_mem_gpu_pending(a + 0x1000, 0x20000);
    copy_wait(sb, 0, sp.buffer, sp.offset, 0x20000);
    vk_gpu_written(a + 0x1000, 0x20000);
    GCHECK(!memcmp(m + 0x1000, s, 0x20000), "GPU copy into the imported heap range differs from the source");
    n = mem_written_pages(a, pool->size, pages, 64);
    g_gpu_seen = n;
    printf("probe-vkmem: GPU copy of 128 KiB into the imported heap: equal; write watch reported %llu of 32 pages\n",
           (unsigned long long)n);

    // CPU writes: reported exactly, and the GPU reads them through the same buffer
    for (int i = 0; i < 0x4000; i++) m[0x30000 + i] = rnd8();
    n = mem_written_peek(a, pool->size, pages, 64);
    GCHECK(n == 4 && pages[0] == a + 0x30000 && pages[3] == a + 0x33000, "CPU writes to 4 pages: %llu reported",
           (unsigned long long)n);
    vk_mem_resolve(a + 0x30000, 0x4000, &sp);
    vk_mem_shadow_sync();
    copy_wait(sp.buffer, sp.offset, sb, 0, 0x4000);
    vmaInvalidateAllocation(c->vma, sa, 0, VK_WHOLE_SIZE);
    GCHECK(!memcmp(s, m + 0x30000, 0x4000), "GPU read of CPU-written heap differs");

    // A range noted as GPU-written that the CPU also writes, as the movie's 32-byte block: the CPU's bytes reach the
    // GPU, the GPU's bytes reach the CPU, and neither side loses its own, also when the CPU writes after the last sync.
    uint8_t *b = m + 0x38000, want[32];
    uint64_t ba = a + 0x38000;
    memset(b, 0x11, 32);
    vk_mem_resolve(ba, 32, &sp);
    vk_mem_shadow_sync();
    vk_mem_resolve(ba, 32, &sp);
    vk_mem_gpu_pending(ba, 32);
    memset(b, 0, 8);
    vk_mem_shadow_sync();
    b[1] = 0x55;
    for (int i = 0; i < 32; i++) s[i] = rnd8() | 0x80;
    vmaFlushAllocation(c->vma, sa, 0, VK_WHOLE_SIZE);
    copy_wait(sb, 16, sp.buffer, sp.offset + 16, 16);
    vk_gpu_written(ba, 32);
    memset(want, 0, 8), want[1] = 0x55;
    memset(want + 8, 0x11, 8);
    memcpy(want + 16, s + 16, 16);
    GCHECK(!memcmp(b, want, 32), "guest copy of a range both sides write lost a side's bytes");
    vk_mem_resolve(ba, 32, &sp);
    vk_mem_shadow_sync();
    copy_wait(sp.buffer, sp.offset, sb, 0, 32);
    vmaInvalidateAllocation(c->vma, sa, 0, VK_WHOLE_SIZE);
    GCHECK(!memcmp(s, want, 32), "GPU read of a range both sides write lost a side's bytes");
    printf("probe-vkmem: a range the CPU and the GPU both write keeps both sides' bytes\n");
    g_gpu_checks += 2;
    vmaDestroyBuffer(c->vma, sb, sa);

    // generations: written after `since` -> 1, then 0, explicit host write -> 1
    uint32_t g0, g1, g2, g3;
    vk_mem_changed(a, pool->size, 0, &g0);
    m[0x8000] = 1;
    GCHECK(vk_mem_changed(a + 0x8000, 0x1000, g0, &g1) == 1, "a CPU write after a generation is not seen");
    GCHECK(vk_mem_changed(a, pool->size, g1, &g2) == 0, "no write since the last generation is reported as written");
    vk_guest_written(a + 0x9000, 4);
    GCHECK(vk_mem_changed(a + 0x9000, 0x1000, g2, &g3) == 1, "an explicit guest_written range is not seen");
    GCHECK(vk_mem_changed(RT_KERNEL_BASE, 0x1000, 0, &g3) == -1, "the kernel region is reported as tracked");
    printf("probe-vkmem: write watch: CPU writes reported page-exact; generations see CPU and explicit writes\n");
    g_gpu_checks += 7;
    return 0;
}

// ReadFile into a watched page, buffered and unbuffered: timed, and whether write watch saw the kernel's write.
static int test_readfile(uint8_t *dst) {
    char dir[PLAT_PATH_MAX], path[PLAT_PATH_MAX + 64];
    GCHECK(plat_temp_dir(dir, sizeof dir), "temp directory");
    snprintf(path, sizeof path, "%s/tvk-%u.tmp", dir, plat_process_id());
    static uint8_t data[0x2000];
    for (size_t i = 0; i < sizeof data; i++) data[i] = rnd8();
    GCHECK(plat_file_write(path, data, sizeof data), "temp file write");
    for (int k = 0; k < 2; k++) {
        uint8_t *p = dst + (size_t)k * 0x2000;
        uint64_t pages[8];
        PlatFile *h = k ? plat_file_open_unbuffered(path) : plat_file_open(path);
        GCHECK(h, "temp file open");
        mem_written_pages((uintptr_t)p, 0x2000, pages, 8);
        uint64_t t0 = plat_now_ns();
        int64_t got = plat_file_pread(h, p, 0x2000, 0);
        uint64_t t1 = plat_now_ns();
        plat_file_close(h);
        GCHECK(got == 0x2000 && !memcmp(p, data, sizeof data), "ReadFile (%s) result", k ? "unbuffered" : "buffered");
        g_rf_seen[k] = mem_written_pages((uintptr_t)p, 0x2000, pages, 8);
        g_rf_us[k] = (t1 - t0) / 1000;
        printf("probe-vkmem: ReadFile %s of 8 KiB into a watched page: %llu us, write watch saw %llu of 2 pages\n",
               k ? "unbuffered" : "buffered", (unsigned long long)g_rf_us[k], (unsigned long long)g_rf_seen[k]);
    }
    plat_file_delete(path);
    g_gpu_checks += 2;
    return 0;
}

// A physical pool, a virtual pool mapping 64 KiB pages of it, resolution and unmapping; the GPU writes through a
// virtual address and the bytes are read through the physical one.
static int test_virtual(pool_t *phys, pool_t *virt) {
    VkCtx *c = vk_ctx();
    GCHECK(vk_pool_init(phys) && vk_pool_init(virt), "vk_pool_init of physical / virtual pools");
    uint64_t p = (uintptr_t)phys->mem, v = (uintptr_t)virt->mem;
    nvn_mapping_t rq[2] = {{(const NVNmemoryPool *)(const void *)phys, 0x20000, 0, 0x20000, 0, 0},
                           {(const NVNmemoryPool *)(const void *)phys, 0, 0x50000, 0x10000, 0, 0}};
    GCHECK(vk_pool_map_virtual(virt, 2, rq), "MapVirtual of 2 requests");
    VkMemSpan ps, sp;
    GCHECK(vk_mem_resolve(p, 0x40000, &ps) && ps.offset == 0 && ps.alloc, "resolve of the physical pool");
    GCHECK(vk_mem_resolve(v + 8, 4, &sp) && sp.buffer == ps.buffer && sp.offset == 0x20008, "virtual page 0 -> %#llx",
           (unsigned long long)sp.offset);
    GCHECK(vk_mem_resolve(v + 0x10010, 0x10, &sp) && sp.offset == 0x30010, "virtual page 1 -> %#llx", (unsigned long long)sp.offset);
    GCHECK(vk_mem_resolve(v + 0x8000, 0x18000, &sp) && sp.avail == 0x18000, "contiguous pages 0-1 (avail %#llx)",
           (unsigned long long)sp.avail);
    GCHECK(!vk_mem_resolve(v + 0x18000, 0x10000, &sp), "a range into unmapped page 2 resolved");
    GCHECK(!vk_mem_resolve(v + 0x20000, 4, &sp), "unmapped page 2 resolved");
    GCHECK(vk_mem_resolve(v + 0x50000, 0x10000, &sp) && sp.offset == 0 && sp.alloc_offset == 0, "virtual page 5 -> %#llx",
           (unsigned long long)sp.offset);
    VkCommandBuffer cb = vk_upload_begin();
    vkCmdFillBuffer(cb, sp.buffer, sp.offset + 0x100, 0x100, 0xA5C3A5C3u);
    VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT,
                           .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT, .dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
                           .dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT};
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
    vkCmdPipelineBarrier2(cb, &di);
    vk_upload_end();
    VkBuffer rb;
    VmaAllocation ra;
    uint32_t *r = vk_staging(0x100, &rb, &ra);
    copy_wait(ps.buffer, 0x100, rb, 0, 0x100);
    vmaInvalidateAllocation(c->vma, ra, 0, VK_WHOLE_SIZE);
    int same = 1;
    for (int i = 0; i < 0x40; i++) same &= r[i] == 0xA5C3A5C3u;
    vmaDestroyBuffer(c->vma, rb, ra);
    GCHECK(same, "a GPU fill through virtual page 5 is not in physical page 0");
    nvn_mapping_t un = {NULL, 0, 0, 0x10000, 0, 0};
    GCHECK(vk_pool_map_virtual(virt, 1, &un), "MapVirtual unmap");
    GCHECK(!vk_mem_resolve(v + 8, 4, &sp), "unmapped page 0 still resolves");
    GCHECK(vk_mem_resolve(v + 0x10000, 4, &sp) && sp.offset == 0x30000, "page 1 lost by unmapping page 0");
    printf("probe-vkmem: virtual pool: 3 pages mapped, 1 unmapped, resolution and a GPU write through the alias correct\n");
    g_gpu_checks += 12;
    return 0;
}

static tex_t make_tex(pool_t *pool, int64_t off, int format, uint32_t w, uint32_t h, uint32_t levels, uint64_t serial) {
    tex_t t;
    memset(&t, 0, sizeof t);
    t.magic = MAGIC('T', 'E', 'X', 0);
    t.d.target = 1, t.d.format = format, t.d.width = w, t.d.height = h, t.d.depth = 1, t.d.levels = levels;
    nvn_tex_layout(&t.d, &t.L);
    t.pool = pool, t.off = off;
    t.mem = (uint8_t *)((uintptr_t)pool->mem + (uint64_t)off);
    t.serial = serial;
    t.pool_flags = (uint16_t)pool->flags;
    t.in_pool = (uint8_t)(pool->magic == NVN_POOL_MAGIC && pool->mem && off >= 0 &&
                          (uint64_t)off <= pool->size && t.L.size <= pool->size - (uint64_t)off);
    return t;
}

// Fills every level of t's storage with random texels through the reference swizzler; lin[lv] keeps them tight.
static int fill_storage(const tex_t *t, uint8_t **lin) {
    for (unsigned lv = 0; lv < t->d.levels; lv++) {
        uint32_t rb, rows, sl, bpb; uint64_t base; unsigned th, td;
        GCHECK(!nvn_deswizzle_geom(&t->d, lv, 0, &rb, &rows, &sl, &base, &th, &td, &bpb), "geometry of level %u", lv);
        size_t n = (size_t)rb * rows;
        if (!lin[lv]) lin[lv] = malloc(n);
        for (size_t i = 0; i < n; i++) lin[lv][i] = rnd8();
        ref_swizzle(lin[lv], t->mem + base, rb, rows, 1, th, td);
    }
    return 0;
}

static int read_back(const tex_t *t, unsigned lv, uint8_t *const *lin, int gpu, const char *what) {
    uint32_t rb, rows, sl, bpb; uint64_t base; unsigned th, td;
    nvn_deswizzle_geom(&t->d, lv, 0, &rb, &rows, &sl, &base, &th, &td, &bpb);
    view_t v;
    memset(&v, 0, sizeof v);
    v.set_levels = 1, v.base_level = (uint8_t)lv, v.nlevels = 1;
    NVNcopyRegion r = {0, 0, 0, (int)(t->d.width >> lv ? t->d.width >> lv : 1), (int)(t->d.height >> lv ? t->d.height >> lv : 1), 1};
    size_t n = (size_t)rb * rows;
    uint8_t *got = calloc(1, n);
    int ok = gpu ? vk_texture_read_image(t, &v, &r, got, rb, n) : (vk_read_texels(t, &v, &r, got, rb, n), 1);
    int same = ok && !memcmp(got, lin[lv], n);
    free(got);
    GCHECK(same, "%s level %u (%ux%u, format %#x) read back %s the CPU reference", what, lv, r.width, r.height,
           t->d.format, ok ? "differs from" : "failed against");
    g_gpu_checks++;
    return 0;
}

static int test_textures(pool_t *tpool, pool_t *phys) {
    uint8_t *lin[4] = {0};
    // block-linear RGBA8 with 3 levels in a CPU-visible pool: uploaded through the GPU, read back from the image
    tex_t t = make_tex(tpool, 0, 0x25, 200, 120, 3, 1);
    if (fill_storage(&t, lin)) return 1;
    const VkTexImage *img = vk_texture_get(&t);
    GCHECK(img && img->mirrored && img->levels == 3 && img->format == VK_FORMAT_R8G8B8A8_UNORM, "RGBA8 texture image");
    for (unsigned lv = 0; lv < 3; lv++)
        if (read_back(&t, lv, lin, 1, "RGBA8")) return 1;
    // CPU writes to the storage: write watch -> re-upload on the next use
    uint64_t up0, re0, re1;
    vk_texture_stats(NULL, &up0, &re0);
    if (fill_storage(&t, lin)) return 1;
    for (unsigned lv = 0; lv < 3; lv++)
        if (read_back(&t, lv, lin, 1, "RGBA8 rewritten")) return 1;
    vk_texture_stats(NULL, NULL, &re1);
    GCHECK(re1 == re0 + 1, "storage rewritten: %llu re-uploads (want 1)", (unsigned long long)(re1 - re0));
    if (read_back(&t, 1, lin, 0, "RGBA8 ReadTexels from storage")) return 1;

    // BC1, 64x48: blocks uploaded as they are, read back from the image
    uint8_t *bl[4] = {0};
    tex_t b = make_tex(tpool, 0x40000, 0x42, 64, 48, 1, 2);
    if (fill_storage(&b, bl)) return 1;
    img = vk_texture_get(&b);
    GCHECK(img && img->format == VK_FORMAT_BC1_RGBA_UNORM_BLOCK, "BC1 texture image");
    if (read_back(&b, 0, bl, 1, "BC1")) return 1;

    // RGBA8 in a physical pool: aliases the pool memory; WriteTexels then ReadTexels through the image
    tex_t g = make_tex(phys, 0, 0x25, 64, 64, 1, 3);
    img = vk_texture_get(&g);
    GCHECK(img && !img->mirrored && img->bound, "texture in a physical pool (mirrored %d, bound %d)", img ? img->mirrored : -1,
           img ? img->bound : -1);
    uint8_t *gl[1] = {malloc(64 * 64 * 4)};
    for (int i = 0; i < 64 * 64 * 4; i++) gl[0][i] = rnd8();
    NVNcopyRegion all = {0, 0, 0, 64, 64, 1};
    vk_write_texels(&g, NULL, &all, gl[0], 256, 256 * 64);
    if (read_back(&g, 0, gl, 0, "physical-pool RGBA8 WriteTexels")) return 1;

    // a slot of a finalized texture follows the live texture at the same storage (MNG hle_nvn.c)
    vk_texture_register(5, &b, NULL);
    vk_texture_release(&b);
    tex_t b2 = make_tex(tpool, 0x40000, 0x25, 16, 12, 1, 4);
    const VkTexImage *live = vk_texture_get(&b2);
    VkImage live_img = live ? live->image : VK_NULL_HANDLE;
    const VkTexImage *slot = vk_texture_by_id(5, NULL, NULL);
    GCHECK(live && slot && slot->image == live_img, "slot 5 does not follow the live texture at its storage");
    // A newer different-shape slot at recycled storage must not resolve to an older un-finalized live entry
    VkTexCensus c0, c1;
    vk_texture_census(&c0);
    tex_t b3 = make_tex(tpool, 0x40000, 0x42, 32, 24, 1, 5);
    vk_texture_register(6, &b3, NULL);
    const VkTexImage *slot6 = vk_texture_by_id(6, NULL, NULL);
    vk_texture_census(&c1);
    GCHECK(slot6 && slot6->image != live_img && slot6->format == VK_FORMAT_BC1_RGBA_UNORM_BLOCK &&
           slot6->width == 32 && slot6->height == 24 && c1.released == c0.released + 1,
           "slot 6 resolved to stale un-finalized texture or failed to release it");
    // Finalized slot 5 must re-resolve cleanly to newer b3 after b2 was marked released
    const VkTexImage *slot5b = vk_texture_by_id(5, NULL, NULL);
    GCHECK(slot5b && slot5b->image == slot6->image, "slot 5 did not redirect to replacement texture");
    // Swizzle-only alias still shares the live image and applies the slot's swizzle
    tex_t b3_swz = b3;
    b3_swz.serial = 6;
    b3_swz.d.swizzle_r = NVN_TEXTURE_SWIZZLE_R, b3_swz.d.swizzle_g = NVN_TEXTURE_SWIZZLE_G;
    b3_swz.d.swizzle_b = NVN_TEXTURE_SWIZZLE_B, b3_swz.d.swizzle_a = NVN_TEXTURE_SWIZZLE_ONE;
    vk_texture_register(7, &b3_swz, NULL);
    view_t sv = {0};
    int shv = 0;
    const VkTexImage *slot7 = vk_texture_by_id(7, &sv, &shv);
    GCHECK(slot7 && slot7->image == slot6->image && shv && sv.set_swizzle && sv.swz[3] == NVN_TEXTURE_SWIZZLE_ONE,
           "slot 7 did not alias live image with slot swizzle");
    // Linear stride mismatch (LINEAR 32B align vs LINEAR_RENDER_TARGET 128B align) is not same_shape
    tex_t lin_a = make_tex(tpool, 0x60000, 0x25, 40, 16, 1, 7);
    lin_a.d.flags = NVN_TEXTURE_FLAGS_LINEAR;
    nvn_tex_layout(&lin_a.d, &lin_a.L);
    vk_texture_register(8, &lin_a, NULL);
    const VkTexImage *slot8 = vk_texture_by_id(8, NULL, NULL);
    tex_t lin_b = make_tex(tpool, 0x60000, 0x25, 40, 16, 1, 8);
    lin_b.d.flags = NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET;
    nvn_tex_layout(&lin_b.d, &lin_b.L);
    vk_texture_register(9, &lin_b, NULL);
    const VkTexImage *slot9 = vk_texture_by_id(9, NULL, NULL);
    GCHECK(slot8 && slot9 && slot9->image != slot8->image, "linear stride mismatch treated as same_shape");
    // Mirrored texture with gpu_owned = 1 must not be released by a newer different-shape entry
    tex_t g2 = make_tex(tpool, 0x70000, 0x25, 32, 32, 1, 9);
    vk_texture_gpu_written(&g2);
    vk_texture_census(&c0);
    tex_t g3 = make_tex(tpool, 0x70000, 0x42, 16, 16, 1, 10);
    vk_texture_register(10, &g3, NULL);
    const VkTexImage *slot10 = vk_texture_by_id(10, NULL, NULL);
    vk_texture_census(&c1);
    GCHECK(slot10 && slot10->format == VK_FORMAT_BC1_RGBA_UNORM_BLOCK && c1.released == c0.released,
           "gpu_owned mirrored entry was unexpectedly released");
    // Simultaneous alias-compatible formats (RGBA8 vs RGBA8_SRGB) stay live and do not hijack each other
    tex_t al_a = make_tex(tpool, 0x80000, 0x25, 32, 32, 1, 11);
    vk_texture_register(11, &al_a, NULL);
    const VkTexImage *slot11 = vk_texture_by_id(11, NULL, NULL);
    vk_texture_census(&c0);
    tex_t al_b = make_tex(tpool, 0x80000, NVN_FORMAT_RGBA8_SRGB, 32, 32, 1, 12);
    vk_texture_register(12, &al_b, NULL);
    const VkTexImage *slot12 = vk_texture_by_id(12, NULL, NULL);
    const VkTexImage *slot11b = vk_texture_by_id(11, NULL, NULL);
    vk_texture_census(&c1);
    GCHECK(slot11 && slot12 && slot11b && slot11b->image == slot11->image && slot12->image != slot11->image &&
           slot12->format == VK_FORMAT_R8G8B8A8_SRGB && c1.released == c0.released,
           "simultaneous alias-compatible formats failed to stay live independently");
    // Live slot_resolve() refreshes e->t.serial and vk_texture_release() ignores older stale serials
    tex_t rs_old = make_tex(tpool, 0xd0000, 0x25, 32, 32, 1, 101);
    const VkTexImage *rs_live = vk_texture_get(&rs_old);
    VkImage rs_img = rs_live ? rs_live->image : VK_NULL_HANDLE;
    tex_t rs_new = rs_old;
    rs_new.serial = 102;
    vk_texture_register(12, &rs_new, NULL);
    const VkTexImage *rs_slot = vk_texture_by_id(12, NULL, NULL);
    vk_texture_census(&c0);
    vk_texture_release(&rs_old);
    vk_texture_census(&c1);
    GCHECK(rs_live && rs_slot && rs_slot->image == rs_img && c1.released == c0.released,
           "stale-serial release dropped a live texture refreshed by slot_resolve");
    // Newer same-key slot registration resurrects released own instead of returning a released entry
    vk_texture_release(&rs_new);
    vk_texture_census(&c0);
    tex_t rs_rev = rs_new;
    rs_rev.serial = 103;
    vk_texture_register(12, &rs_rev, NULL);
    const VkTexImage *slot_rev = vk_texture_by_id(12, NULL, NULL);
    vk_texture_census(&c1);
    GCHECK(slot_rev && slot_rev->image == rs_img && c1.released + 1 == c0.released,
           "newer same-key slot failed to resurrect released own entry");
    VkTexCensus c2, c3;
    // Paired D16 descriptors at the same storage (COMPRESSIBLE RT vs COMPRESSIBLE | IMAGE sampled slot):
    // sampling the slot before the RT is first rendered must still redirect once the RT is GPU-written,
    // without automatically retiring the empty sampled sibling.
    tex_t sh_rt = make_tex(phys, 0x10000, 0x32, 64, 64, 1, 13);
    sh_rt.d.flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE;
    nvn_tex_layout(&sh_rt.d, &sh_rt.L);
    tex_t sh_samp = make_tex(phys, 0x10000, 0x32, 64, 64, 1, 14);
    sh_samp.d.flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_IMAGE;
    nvn_tex_layout(&sh_samp.d, &sh_samp.L);
    vk_texture_register(13, &sh_samp, NULL);
    const VkTexImage *s13_0 = vk_texture_by_id(13, NULL, NULL);
    VkImage before_img = s13_0 ? s13_0->image : VK_NULL_HANDLE;
    const VkTexImage *rt_img = vk_texture_get(&sh_rt);
    const VkTexImage *s13_mid = vk_texture_by_id(13, NULL, NULL);
    GCHECK(s13_0 && rt_img && s13_mid && s13_mid->image == before_img,
           "slot 13 redirected to unwritten RT before vk_texture_gpu_written");
    uint64_t tok1 = vk_texture_slot_token(13);
    vk_texture_census(&c0);
    vk_texture_gpu_written(&sh_rt);
    vk_texture_census(&c1);
    const VkTexImage *s13_1 = vk_texture_by_id(13, NULL, NULL);
    GCHECK(s13_1 && vk_texture_slot_token(13) != tok1 && s13_1->image == rt_img->image &&
           s13_1->image != before_img && s13_1->gpu_owned && c1.released == c0.released,
           "slot 13 stayed pinned to empty sampled image or unexpectedly retired it after RT write");
    // Swizzle-only alias sampled before first render must follow ping-pong writes and keep the slot's swizzle
    tex_t sw_rt = make_tex(phys, 0x20000, 0x25, 32, 32, 1, 15);
    tex_t sw_samp = sw_rt;
    sw_samp.serial = 16;
    sw_samp.d.swizzle_r = sw_samp.d.swizzle_g = sw_samp.d.swizzle_b = sw_samp.d.swizzle_a = NVN_TEXTURE_SWIZZLE_A;
    vk_texture_register(14, &sw_samp, NULL);
    const VkTexImage *s14_0 = vk_texture_by_id(14, NULL, NULL);
    const VkTexImage *sw_img = vk_texture_get(&sw_rt);
    const VkTexImage *s14_mid = vk_texture_by_id(14, NULL, NULL);
    vk_texture_gpu_written(&sw_rt);
    memset(&sv, 0, sizeof sv);
    shv = 0;
    const VkTexImage *s14_1 = vk_texture_by_id(14, &sv, &shv);
    GCHECK(s14_0 && sw_img && s14_mid && s14_mid->image == s14_0->image && s14_1 && s14_1->image == sw_img->image &&
           shv && sv.set_swizzle && sv.swz[0] == NVN_TEXTURE_SWIZZLE_A && sv.swz[1] == NVN_TEXTURE_SWIZZLE_A &&
           sv.swz[2] == NVN_TEXTURE_SWIZZLE_A && sv.swz[3] == NVN_TEXTURE_SWIZZLE_A,
           "slot 14 swizzle alias did not follow RT or lost slot swizzle");
    uint64_t tok_pp1 = vk_texture_slot_token(14);
    vk_texture_gpu_written(&sw_samp);
    uint64_t tok_pp2 = vk_texture_slot_token(14);
    const VkTexImage *s14_pp1 = vk_texture_by_id(14, NULL, NULL);
    vk_texture_gpu_written(&sw_rt);
    const VkTexImage *s14_pp2 = vk_texture_by_id(14, NULL, NULL);
    GCHECK(tok_pp1 != tok_pp2 && vk_texture_slot_token(14) != tok_pp2 && s14_pp1 && s14_pp2 &&
           s14_pp1->image == s14_0->image && s14_pp2->image == sw_img->image,
           "slot 14 failed to track ping-pong GPU writes");
    // Colour COMPRESSIBLE RT vs COMPRESSIBLE | IMAGE storage slot: storage lookup keeps STORAGE_BIT,
    // and writable storage binds advance wr_seq so sampling follows the written storage image.
    tex_t st_rt = make_tex(phys, 0x28000, NVN_FORMAT_RGBA16F, 32, 32, 1, 17);
    st_rt.d.flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE;
    nvn_tex_layout(&st_rt.d, &st_rt.L);
    tex_t st_img = make_tex(phys, 0x28000, NVN_FORMAT_RGBA16F, 32, 32, 1, 18);
    st_img.d.flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_IMAGE;
    nvn_tex_layout(&st_img.d, &st_img.L);
    vk_texture_register(15, &st_img, NULL);
    const VkTexImage *st_img_0 = vk_texture_by_id(15, NULL, NULL);
    const VkTexImage *st_rt_img = vk_texture_get(&st_rt);
    vk_texture_gpu_written(&st_rt);
    const VkTexImage *s15_samp = vk_texture_by_id(15, NULL, NULL);
    vk_texture_lock();
    const VkTexImage *st_stor = vk_texture_storage_by_id_locked(15, NULL, NULL, 0);
    vk_texture_unlock();
    GCHECK(st_img_0 && st_rt_img && s15_samp && st_stor && s15_samp->image == st_rt_img->image &&
           st_stor->image == st_img_0->image && (st_stor->usage & VK_IMAGE_USAGE_STORAGE_BIT),
           "storage lookup lost VK_IMAGE_USAGE_STORAGE_BIT or sampled lookup failed to follow RT");
    vk_texture_lock();
    vk_texture_storage_bound_locked(st_stor, 15, 0);
    vk_texture_unlock();
    const VkTexImage *s15_ro = vk_texture_by_id(15, NULL, NULL);
    GCHECK(s15_ro && s15_ro->image == st_rt_img->image,
           "read-only storage bind shifted sampled slot 15 away from RT");
    vk_texture_lock();
    vk_texture_storage_bound_locked(st_stor, 15, 1);
    vk_texture_unlock();
    const VkTexImage *s15_after = vk_texture_by_id(15, NULL, NULL);
    GCHECK(s15_after && s15_after->image == st_stor->image,
           "sampled slot 15 failed to follow writable storage image write");
    vk_texture_lock();
    const VkTexImage *st_stor2 = vk_texture_storage_by_id_locked(15, NULL, NULL, 0);
    vk_texture_unlock();
    GCHECK(st_stor2 == st_stor, "cached storage lookup failed on slot 15");
    // Un-created slot key at same address as a live unwritten same_but_swizzle entry and a GPU-written same_shape RT
    // must follow the GPU-written RT rather than the empty swizzle sibling.
    tex_t p_swz = make_tex(phys, 0x30000, NVN_FORMAT_RGBA16F, 32, 32, 1, 19);
    p_swz.d.flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_IMAGE;
    p_swz.d.swizzle_r = NVN_TEXTURE_SWIZZLE_R, p_swz.d.swizzle_g = NVN_TEXTURE_SWIZZLE_R;
    p_swz.d.swizzle_b = NVN_TEXTURE_SWIZZLE_R, p_swz.d.swizzle_a = NVN_TEXTURE_SWIZZLE_ONE;
    nvn_tex_layout(&p_swz.d, &p_swz.L);
    vk_texture_get(&p_swz);
    tex_t p_rt = make_tex(phys, 0x30000, NVN_FORMAT_RGBA16F, 32, 32, 1, 20);
    p_rt.d.flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE;
    nvn_tex_layout(&p_rt.d, &p_rt.L);
    const VkTexImage *p_rt_img = vk_texture_get(&p_rt);
    vk_texture_census(&c0);
    vk_texture_gpu_written(&p_rt);
    vk_texture_census(&c1);
    tex_t p_slot = p_swz;
    p_slot.serial = 21;
    p_slot.d.swizzle_r = p_slot.d.swizzle_g = p_slot.d.swizzle_b = p_slot.d.swizzle_a = 0;
    vk_texture_register(16, &p_slot, NULL);
    const VkTexImage *s16 = vk_texture_by_id(16, NULL, NULL);
    GCHECK(p_rt_img && s16 && s16->image == p_rt_img->image && c1.released == c0.released,
           "slot 16 preferred unwritten same_but_swizzle sibling over GPU-written same_shape RT");
    // Releasing an older serial must not mark a newer live entry released, and resurrecting with the older serial
    // must still allow that older serial to release it cleanly later.
    tex_t sr_old = make_tex(tpool, 0x90000, 0x25, 32, 32, 1, 22);
    tex_t sr_new = sr_old;
    sr_new.serial = 23;
    const VkTexImage *sr_img = vk_texture_get(&sr_new);
    vk_texture_census(&c0);
    vk_texture_release(&sr_old);
    vk_texture_census(&c1);
    vk_texture_release(&sr_new);
    vk_texture_census(&c2);
    vk_texture_get(&sr_old);
    VkTexCensus c_mid;
    vk_texture_census(&c_mid);
    vk_texture_release(&sr_old);
    vk_texture_census(&c3);
    GCHECK(sr_img && c1.released == c0.released && c2.released == c0.released + 1 &&
           c_mid.released == c0.released && c3.released == c0.released + 1,
           "stale serial release or resurrection release misbehaved");
    // Mirrored paired textures track GPU write lead across both siblings
    tex_t mr_rt = make_tex(tpool, 0x98000, 0x25, 16, 16, 1, 24);
    tex_t mr_samp = mr_rt;
    mr_samp.serial = 25;
    mr_samp.d.swizzle_r = NVN_TEXTURE_SWIZZLE_R, mr_samp.d.swizzle_g = NVN_TEXTURE_SWIZZLE_G;
    mr_samp.d.swizzle_b = NVN_TEXTURE_SWIZZLE_B, mr_samp.d.swizzle_a = NVN_TEXTURE_SWIZZLE_ONE;
    vk_texture_register(17, &mr_samp, NULL);
    const VkTexImage *s17_0 = vk_texture_by_id(17, NULL, NULL);
    const VkTexImage *mr_rt_img = vk_texture_get(&mr_rt);
    vk_texture_gpu_written(&mr_rt);
    const VkTexImage *s17_1 = vk_texture_by_id(17, NULL, NULL);
    vk_texture_gpu_written(&mr_samp);
    const VkTexImage *s17_2 = vk_texture_by_id(17, NULL, NULL);
    vk_texture_gpu_written(&mr_rt);
    const VkTexImage *s17_3 = vk_texture_by_id(17, NULL, NULL);
    GCHECK(s17_0 && mr_rt_img && s17_1 && s17_2 && s17_3 && s17_1->image == mr_rt_img->image &&
           s17_2->image == s17_0->image && s17_3->image == mr_rt_img->image,
           "mirrored slot 17 failed to track GPU write lead");
    // Registering and resolving a newer serial on slot 17 without calling vk_texture_get() must protect it from
    // releasing the older serial.
    tex_t mr_rt_new = mr_rt;
    mr_rt_new.serial = 30;
    vk_texture_register(17, &mr_rt_new, NULL);
    const VkTexImage *s17_ser = vk_texture_by_id(17, NULL, NULL);
    vk_texture_census(&c2);
    vk_texture_release(&mr_rt);
    vk_texture_census(&c3);
    GCHECK(s17_ser && s17_ser->image == mr_rt_img->image && c3.released == c2.released,
           "older serial released a live entry refreshed only through slot_resolve");
    // Mirrored non-gpu_owned slot follows GPU-written sibling, then returns to own on write-back and CPU rewrite
    tex_t mr_cpu_rt = make_tex(tpool, 0x9c000, 0x25, 16, 16, 1, 26);
    tex_t mr_cpu_samp = mr_cpu_rt;
    mr_cpu_samp.serial = 27;
    mr_cpu_samp.d.swizzle_r = NVN_TEXTURE_SWIZZLE_R, mr_cpu_samp.d.swizzle_g = NVN_TEXTURE_SWIZZLE_G;
    mr_cpu_samp.d.swizzle_b = NVN_TEXTURE_SWIZZLE_B, mr_cpu_samp.d.swizzle_a = NVN_TEXTURE_SWIZZLE_ONE;
    vk_texture_register(18, &mr_cpu_samp, NULL);
    const VkTexImage *s18_0 = vk_texture_by_id(18, NULL, NULL);
    const VkTexImage *mr_cpu_rt_img = vk_texture_get(&mr_cpu_rt);
    vk_texture_gpu_written(&mr_cpu_rt);
    const VkTexImage *s18_1 = vk_texture_by_id(18, NULL, NULL);
    GCHECK(s18_0 && !s18_0->gpu_owned && mr_cpu_rt_img && s18_1 && s18_1->image == mr_cpu_rt_img->image,
           "mirrored slot 18 failed to follow GPU-written sibling");
    uint64_t tok18_wb = vk_texture_slot_token(18);
    uint64_t re_wb0, re_wb1;
    vk_texture_stats(NULL, NULL, &re_wb0);
    vk_texture_write_back((uintptr_t)mr_cpu_rt.mem, mr_cpu_rt.L.size);
    const VkTexImage *s18_2 = vk_texture_by_id(18, NULL, NULL);
    vk_texture_stats(NULL, NULL, &re_wb1);
    GCHECK(vk_texture_slot_token(18) != tok18_wb && s18_2 && s18_2->image == s18_0->image && re_wb1 == re_wb0 + 1,
           "mirrored slot 18 failed to return to CPU sibling or re-upload after write-back");
    vk_texture_gpu_written(&mr_cpu_rt);
    const VkTexImage *s18_3 = vk_texture_by_id(18, NULL, NULL);
    uint64_t tok18_cpu = vk_texture_slot_token(18);
    memset(mr_cpu_rt.mem, 0x5a, mr_cpu_rt.L.size);
    vk_guest_written((uintptr_t)mr_cpu_rt.mem, mr_cpu_rt.L.size);
    vk_texture_new_submit();
    const VkTexImage *s18_4 = vk_texture_by_id(18, NULL, NULL);
    GCHECK(s18_3 && s18_3->image == mr_cpu_rt_img->image && vk_texture_slot_token(18) != tok18_cpu && s18_4 &&
           s18_4->image == s18_0->image,
           "mirrored slot 18 failed to return to CPU sibling after CPU rewrite");
    // Mirrored non-gpu_owned slot follows a mirrored writable storage sibling without thrashing slot tokens
    tex_t mr_st_samp = make_tex(tpool, 0x9e000, 0x25, 16, 16, 1, 28);
    mr_st_samp.d.swizzle_r = NVN_TEXTURE_SWIZZLE_R, mr_st_samp.d.swizzle_g = NVN_TEXTURE_SWIZZLE_G;
    mr_st_samp.d.swizzle_b = NVN_TEXTURE_SWIZZLE_B, mr_st_samp.d.swizzle_a = NVN_TEXTURE_SWIZZLE_ONE;
    vk_texture_register(19, &mr_st_samp, NULL);
    const VkTexImage *s19_0 = vk_texture_by_id(19, NULL, NULL);
    tex_t mr_st_img = make_tex(tpool, 0x9e000, 0x25, 16, 16, 1, 29);
    mr_st_img.d.flags = NVN_TEXTURE_FLAGS_IMAGE;
    nvn_tex_layout(&mr_st_img.d, &mr_st_img.L);
    const VkTexImage *mr_st_img_0 = vk_texture_get(&mr_st_img);
    vk_texture_lock();
    const VkTexImage *mr_st_stor = vk_texture_storage_by_id_locked(19, NULL, NULL, 1);
    vk_texture_unlock();
    GCHECK(s19_0 && s19_0->mirrored && !s19_0->gpu_owned && mr_st_img_0 && mr_st_stor == mr_st_img_0 &&
           (mr_st_stor->usage & VK_IMAGE_USAGE_STORAGE_BIT),
           "mirrored storage lookup failed on slot 19");
    vk_texture_lock();
    vk_texture_storage_bound_locked(mr_st_stor, 19, 1);
    vk_texture_unlock();
    const VkTexImage *s19_1 = vk_texture_by_id(19, NULL, NULL);
    uint64_t tok19 = vk_texture_slot_token(19);
    vk_texture_lock();
    vk_texture_storage_bound_locked(mr_st_stor, 19, 1);
    vk_texture_unlock();
    GCHECK(s19_1 && s19_1->image == mr_st_img_0->image && vk_texture_slot_token(19) == tok19,
           "mirrored slot 19 failed to follow writable storage sibling or thrashed slot token");
    // Single-entry mirrored alias followed before its own entry exists must still invalidate after a CPU rewrite
    tex_t mr_solo_rt = make_tex(tpool, 0xa4000, 0x25, 16, 16, 1, 31);
    const VkTexImage *mr_solo_rt_img = vk_texture_get(&mr_solo_rt);
    vk_texture_gpu_written(&mr_solo_rt);
    tex_t mr_solo_samp = mr_solo_rt;
    mr_solo_samp.serial = 32;
    mr_solo_samp.d.swizzle_r = NVN_TEXTURE_SWIZZLE_R, mr_solo_samp.d.swizzle_g = NVN_TEXTURE_SWIZZLE_G;
    mr_solo_samp.d.swizzle_b = NVN_TEXTURE_SWIZZLE_B, mr_solo_samp.d.swizzle_a = NVN_TEXTURE_SWIZZLE_ONE;
    vk_texture_register(20, &mr_solo_samp, NULL);
    const VkTexImage *s20_0 = vk_texture_by_id(20, NULL, NULL);
    GCHECK(mr_solo_rt_img && s20_0 && s20_0->image == mr_solo_rt_img->image,
           "mirrored slot 20 failed to follow solo GPU-written sibling");
    uint64_t tok20 = vk_texture_slot_token(20);
    memset(mr_solo_rt.mem, 0x3c, mr_solo_rt.L.size);
    vk_guest_written((uintptr_t)mr_solo_rt.mem, mr_solo_rt.L.size);
    vk_texture_new_submit();
    const VkTexImage *s20_1 = vk_texture_by_id(20, NULL, NULL);
    GCHECK(vk_texture_slot_token(20) != tok20 && s20_1 && s20_1->image != mr_solo_rt_img->image && !s20_1->gpu_owned,
           "mirrored slot 20 stayed pinned to stale solo GPU-written sibling after CPU rewrite");
    // Storage lookup must not fall back to an unrelated different-shape storage texture
    tex_t st_any_rt = make_tex(tpool, 0xac000, 0x25, 16, 16, 1, 33);
    const VkTexImage *st_any_rt_img = vk_texture_get(&st_any_rt);
    vk_texture_gpu_written(&st_any_rt);
    tex_t st_any_big = make_tex(tpool, 0xac000, 0x25, 64, 64, 1, 34);
    st_any_big.d.flags = NVN_TEXTURE_FLAGS_IMAGE;
    nvn_tex_layout(&st_any_big.d, &st_any_big.L);
    const VkTexImage *st_any_big_img = vk_texture_get(&st_any_big);
    tex_t st_any_b = make_tex(tpool, 0xac000, 0x25, 16, 16, 1, 35);
    st_any_b.d.flags = NVN_TEXTURE_FLAGS_IMAGE;
    nvn_tex_layout(&st_any_b.d, &st_any_b.L);
    vk_texture_register(21, &st_any_b, NULL);
    const VkTexImage *s21_samp = vk_texture_by_id(21, NULL, NULL);
    vk_texture_lock();
    const VkTexImage *s21_stor = vk_texture_storage_by_id_locked(21, NULL, NULL, 0);
    vk_texture_unlock();
    GCHECK(st_any_rt_img && st_any_big_img && s21_samp && s21_stor && s21_samp->image == st_any_rt_img->image &&
           s21_stor->width == 16 && s21_stor->height == 16 && s21_stor->image != st_any_big_img->image &&
           (s21_stor->usage & VK_IMAGE_USAGE_STORAGE_BIT),
           "storage lookup on slot 21 selected unrelated different-shape texture");
    // Mirrored gpu_owned storage image written after write-back must regain live GPU content
    tex_t mr_wb_samp = make_tex(tpool, 0xc0000, 0x25, 16, 16, 1, 36);
    mr_wb_samp.d.swizzle_r = NVN_TEXTURE_SWIZZLE_R, mr_wb_samp.d.swizzle_g = NVN_TEXTURE_SWIZZLE_G;
    mr_wb_samp.d.swizzle_b = NVN_TEXTURE_SWIZZLE_B, mr_wb_samp.d.swizzle_a = NVN_TEXTURE_SWIZZLE_ONE;
    vk_texture_register(22, &mr_wb_samp, NULL);
    const VkTexImage *s22_0 = vk_texture_by_id(22, NULL, NULL);
    tex_t mr_wb_st = make_tex(tpool, 0xc0000, 0x25, 16, 16, 1, 37);
    mr_wb_st.d.flags = NVN_TEXTURE_FLAGS_IMAGE;
    nvn_tex_layout(&mr_wb_st.d, &mr_wb_st.L);
    const VkTexImage *mr_wb_st_img = vk_texture_get(&mr_wb_st);
    vk_texture_gpu_written(&mr_wb_st);
    vk_texture_write_back((uintptr_t)mr_wb_st.mem, mr_wb_st.L.size);
    const VkTexImage *s22_1 = vk_texture_by_id(22, NULL, NULL);
    GCHECK(s22_0 && mr_wb_st_img && s22_1 && s22_1->image == s22_0->image,
           "mirrored slot 22 failed to return to CPU sibling after storage write-back");
    uint64_t tok22_wb = vk_texture_slot_token(22);
    vk_texture_write_back_small(0, 1);
    vk_texture_lock();
    const VkTexImage *mr_wb_st_after = vk_texture_storage_by_id_locked(22, NULL, NULL, 1);
    if (mr_wb_st_after) vk_texture_storage_bound_locked(mr_wb_st_after, 22, 1);
    vk_texture_unlock();
    GCHECK(mr_wb_st_after && mr_wb_st_after->image == mr_wb_st_img->image && vk_texture_small_dirty() != 0,
           "storage lookup after write-back on slot 22 failed or skipped small_pending");
    const VkTexImage *s22_2 = vk_texture_by_id(22, NULL, NULL);
    uint64_t tok22_st = vk_texture_slot_token(22);
    vk_texture_lock();
    vk_texture_storage_bound_locked(mr_wb_st_after, 22, 1);
    vk_texture_unlock();
    GCHECK(vk_texture_slot_token(22) != tok22_wb && s22_2 && s22_2->image == mr_wb_st_img->image &&
           vk_texture_slot_token(22) == tok22_st,
           "mirrored slot 22 failed to follow writable storage after write-back or thrashed token");
    // Released storage entry selected by writable storage bind must be resurrected so sampling follows it
    tex_t rel_rt = make_tex(phys, 0x34000, NVN_FORMAT_RGBA16F, 16, 16, 1, 38);
    rel_rt.d.flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE;
    nvn_tex_layout(&rel_rt.d, &rel_rt.L);
    const VkTexImage *rel_rt_img = vk_texture_get(&rel_rt);
    vk_texture_gpu_written(&rel_rt);
    tex_t rel_st = make_tex(phys, 0x34000, NVN_FORMAT_RGBA16F, 16, 16, 1, 39);
    rel_st.d.flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_IMAGE;
    nvn_tex_layout(&rel_st.d, &rel_st.L);
    const VkTexImage *rel_st_img = vk_texture_get(&rel_st);
    VkImage rel_st_vk = rel_st_img ? rel_st_img->image : VK_NULL_HANDLE;
    vk_texture_release(&rel_st);
    tex_t rel_st_old = rel_st;
    rel_st_old.serial = 38;
    vk_texture_register(23, &rel_st_old, NULL);
    vk_texture_census(&c0);
    vk_texture_lock();
    const VkTexImage *rel_stor = vk_texture_storage_by_id_locked(23, NULL, NULL, 1);
    if (rel_stor) vk_texture_storage_bound_locked(rel_stor, 23, 1);
    vk_texture_unlock();
    vk_texture_census(&c1);
    const VkTexImage *s23 = vk_texture_by_id(23, NULL, NULL);
    GCHECK(rel_rt_img && rel_st_vk && rel_stor && rel_stor->image == rel_st_vk &&
           c1.released == c0.released - 1 && s23 && s23->image == rel_st_vk,
           "writable storage bind on slot 23 did not resurrect released storage entry");
    vk_texture_release(&rel_st_old);
    vk_texture_census(&c2);
    GCHECK(c2.released == c1.released + 1,
           "storage-resurrected slot 23 rejected release from resurrecting older serial");
    // Incompatible linear strides (LINEAR vs LINEAR_RENDER_TARGET) must not live-redirect
    tex_t lin_samp = make_tex(tpool, 0xc8000, 0x25, 40, 16, 1, 41);
    lin_samp.d.flags = NVN_TEXTURE_FLAGS_LINEAR;
    nvn_tex_layout(&lin_samp.d, &lin_samp.L);
    vk_texture_register(24, &lin_samp, NULL);
    const VkTexImage *s24_0 = vk_texture_by_id(24, NULL, NULL);
    tex_t lin_rt = make_tex(tpool, 0xc8000, 0x25, 40, 16, 1, 40);
    lin_rt.d.flags = NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET;
    nvn_tex_layout(&lin_rt.d, &lin_rt.L);
    const VkTexImage *lin_rt_img = vk_texture_get(&lin_rt);
    vk_texture_gpu_written(&lin_rt);
    const VkTexImage *s24_1 = vk_texture_by_id(24, NULL, NULL);
    GCHECK(s24_0 && lin_rt_img && s24_1 && s24_1->image == s24_0->image && s24_1->image != lin_rt_img->image,
           "slot 24 redirected between incompatible linear strides");
    // Failed WriteTexels on packed depth-stencil (0x36) must not advance wr_seq or redirect a paired slot
    tex_t ds_rt = make_tex(phys, 0x38000, 0x36, 16, 16, 1, 42);
    ds_rt.d.flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE;
    nvn_tex_layout(&ds_rt.d, &ds_rt.L);
    tex_t ds_samp = make_tex(phys, 0x38000, 0x36, 16, 16, 1, 43);
    ds_samp.d.flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_IMAGE;
    nvn_tex_layout(&ds_samp.d, &ds_samp.L);
    vk_texture_register(25, &ds_samp, NULL);
    const VkTexImage *s25_0 = vk_texture_by_id(25, NULL, NULL);
    const VkTexImage *ds_rt_img = vk_texture_get(&ds_rt);
    NVNcopyRegion ds_r = {0, 0, 0, 16, 16, 1};
    uint8_t ds_src[16 * 16 * 8] = {0};
    vk_write_texels(&ds_rt, NULL, &ds_r, ds_src, 0, 0);
    const VkTexImage *s25_1 = vk_texture_by_id(25, NULL, NULL);
    GCHECK(s25_0 && ds_rt_img && s25_1 && s25_1->image == s25_0->image && s25_1->image != ds_rt_img->image,
           "failed WriteTexels on packed depth-stencil redirected slot 25");
    // Combined #599 + #651 check: an older un-finalized different-shape live entry must not hijack a newer slot,
    // and the newer slot's same-shape RT must win once GPU-written.
    tex_t cmb_old = make_tex(phys, 0x18000, 0x32, 32, 32, 1, 44);
    cmb_old.d.flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE;
    nvn_tex_layout(&cmb_old.d, &cmb_old.L);
    const VkTexImage *cmb_old_img = vk_texture_get(&cmb_old);
    vk_texture_gpu_written(&cmb_old);
    tex_t cmb_samp = make_tex(phys, 0x18000, 0x32, 64, 64, 1, 45);
    cmb_samp.d.flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_IMAGE;
    nvn_tex_layout(&cmb_samp.d, &cmb_samp.L);
    vk_texture_register(26, &cmb_samp, NULL);
    const VkTexImage *s26_0 = vk_texture_by_id(26, NULL, NULL);
    GCHECK(cmb_old_img && s26_0 && s26_0->image != cmb_old_img->image && s26_0->width == 64 && s26_0->height == 64,
           "slot 26 followed older different-shape live entry instead of creating its own 64x64 image");
    tex_t cmb_rt = make_tex(phys, 0x18000, 0x32, 64, 64, 1, 46);
    cmb_rt.d.flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE;
    nvn_tex_layout(&cmb_rt.d, &cmb_rt.L);
    const VkTexImage *cmb_rt_img = vk_texture_get(&cmb_rt);
    vk_texture_gpu_written(&cmb_rt);
    const VkTexImage *s26_1 = vk_texture_by_id(26, NULL, NULL);
    GCHECK(cmb_rt_img && s26_1 && s26_1->image == cmb_rt_img->image &&
           s26_1->image != s26_0->image && s26_1->image != cmb_old_img->image,
           "slot 26 did not follow same-shape RT after GPU write");
    // Storage fast-path must skip a sampled cache entry that came from the different-shape any fallback
    tex_t st_fp_big = make_tex(tpool, 0xe0000, 0x25, 64, 64, 1, 48);
    st_fp_big.d.flags = NVN_TEXTURE_FLAGS_IMAGE;
    nvn_tex_layout(&st_fp_big.d, &st_fp_big.L);
    const VkTexImage *st_fp_big_img = vk_texture_get(&st_fp_big);
    tex_t st_fp_own = make_tex(tpool, 0xe0000, 0x25, 16, 16, 1, 47);
    st_fp_own.d.flags = NVN_TEXTURE_FLAGS_IMAGE;
    nvn_tex_layout(&st_fp_own.d, &st_fp_own.L);
    const VkTexImage *st_fp_own_img = vk_texture_get(&st_fp_own);
    VkImage st_fp_own_vk = st_fp_own_img ? st_fp_own_img->image : VK_NULL_HANDLE;
    vk_texture_release(&st_fp_own);
    vk_texture_register(27, &st_fp_own, NULL);
    const VkTexImage *s27_samp = vk_texture_by_id(27, NULL, NULL);
    GCHECK(st_fp_own_vk && st_fp_big_img && s27_samp && s27_samp->image == st_fp_big_img->image,
           "slot 27 sampled lookup did not cache newer different-shape any fallback");
    vk_texture_lock();
    const VkTexImage *s27_stor = vk_texture_storage_by_id_locked(27, NULL, NULL, 0);
    vk_texture_unlock();
    GCHECK(s27_stor && s27_stor->image == st_fp_own_vk && s27_stor->image != st_fp_big_img->image &&
           s27_stor->width == 16 && s27_stor->height == 16 && (s27_stor->usage & VK_IMAGE_USAGE_STORAGE_BIT),
           "storage lookup fast path on slot 27 returned cached different-shape any fallback");
    // Released CPU-owned mirrored entry with newer registration must not lose to a stale GPU-owned sibling
    tex_t h6_gpu = make_tex(tpool, 0xe8000, 0x25, 16, 16, 1, 50);
    const VkTexImage *h6_gpu_img = vk_texture_get(&h6_gpu);
    vk_texture_gpu_written(&h6_gpu);
    vk_texture_write_back((uintptr_t)h6_gpu.mem, h6_gpu.L.size);
    tex_t h6_own = make_tex(tpool, 0xe8000, 0x25, 16, 16, 1, 49);
    h6_own.d.swizzle_r = NVN_TEXTURE_SWIZZLE_R, h6_own.d.swizzle_g = NVN_TEXTURE_SWIZZLE_G;
    h6_own.d.swizzle_b = NVN_TEXTURE_SWIZZLE_B, h6_own.d.swizzle_a = NVN_TEXTURE_SWIZZLE_ONE;
    const VkTexImage *h6_own_img = vk_texture_get(&h6_own);
    VkImage h6_own_vk = h6_own_img ? h6_own_img->image : VK_NULL_HANDLE;
    vk_texture_release(&h6_own);
    tex_t h6_own_new = h6_own;
    h6_own_new.serial = 51;
    vk_texture_register(28, &h6_own_new, NULL);
    const VkTexImage *s28 = vk_texture_by_id(28, NULL, NULL);
    GCHECK(h6_gpu_img && h6_own_vk && s28 && !s28->gpu_owned &&
           s28->image == h6_own_vk && s28->image != h6_gpu_img->image,
           "slot 28 let stale GPU-owned sibling beat resurrecting released CPU-owned entry");
    // Cold and warm storage lookups must agree for two storage-capable mirrored siblings after write-back
    tex_t m1_a = make_tex(tpool, 0xf0000, 0x25, 16, 16, 1, 52);
    m1_a.d.flags = NVN_TEXTURE_FLAGS_IMAGE;
    m1_a.d.swizzle_r = NVN_TEXTURE_SWIZZLE_R, m1_a.d.swizzle_g = NVN_TEXTURE_SWIZZLE_G;
    m1_a.d.swizzle_b = NVN_TEXTURE_SWIZZLE_B, m1_a.d.swizzle_a = NVN_TEXTURE_SWIZZLE_ONE;
    nvn_tex_layout(&m1_a.d, &m1_a.L);
    vk_texture_register(29, &m1_a, NULL);
    const VkTexImage *s29_a = vk_texture_by_id(29, NULL, NULL);
    tex_t m1_b = make_tex(tpool, 0xf0000, 0x25, 16, 16, 1, 53);
    m1_b.d.flags = NVN_TEXTURE_FLAGS_IMAGE;
    nvn_tex_layout(&m1_b.d, &m1_b.L);
    vk_texture_get(&m1_b);
    vk_texture_gpu_written(&m1_b);
    vk_texture_write_back((uintptr_t)m1_b.mem, m1_b.L.size);
    const VkTexImage *s29_cold = vk_texture_storage_by_id(29, NULL, NULL, 0);
    const VkTexImage *s29_samp = vk_texture_by_id(29, NULL, NULL);
    const VkTexImage *s29_warm = vk_texture_storage_by_id(29, NULL, NULL, 0);
    GCHECK(s29_a && s29_cold && s29_samp && s29_warm &&
           s29_cold->image == s29_a->image && s29_samp->image == s29_a->image && s29_warm->image == s29_a->image,
           "cold and warm storage lookup disagreed on slot 29 after write-back");
    // Non-IMAGE mirrored slot with no own entry must agree on cold/warm storage and sampled lookup after write-back
    tex_t m2_b = make_tex(tpool, 0xf2000, 0x25, 16, 16, 1, 54);
    m2_b.d.flags = NVN_TEXTURE_FLAGS_IMAGE;
    nvn_tex_layout(&m2_b.d, &m2_b.L);
    const VkTexImage *m2_b_img = vk_texture_get(&m2_b);
    vk_texture_gpu_written(&m2_b);
    vk_texture_write_back((uintptr_t)m2_b.mem, m2_b.L.size);
    tex_t m2_c = make_tex(tpool, 0xf2000, 0x25, 16, 16, 1, 55);
    m2_c.d.flags = NVN_TEXTURE_FLAGS_IMAGE;
    m2_c.d.swizzle_r = NVN_TEXTURE_SWIZZLE_R, m2_c.d.swizzle_g = NVN_TEXTURE_SWIZZLE_G;
    m2_c.d.swizzle_b = NVN_TEXTURE_SWIZZLE_B, m2_c.d.swizzle_a = NVN_TEXTURE_SWIZZLE_ONE;
    nvn_tex_layout(&m2_c.d, &m2_c.L);
    const VkTexImage *m2_c_img = vk_texture_get(&m2_c);
    tex_t m2_slot = make_tex(tpool, 0xf2000, 0x25, 16, 16, 1, 56);
    m2_slot.d.swizzle_r = NVN_TEXTURE_SWIZZLE_R, m2_slot.d.swizzle_g = NVN_TEXTURE_SWIZZLE_R;
    m2_slot.d.swizzle_b = NVN_TEXTURE_SWIZZLE_R, m2_slot.d.swizzle_a = NVN_TEXTURE_SWIZZLE_ONE;
    nvn_tex_layout(&m2_slot.d, &m2_slot.L);
    vk_texture_register(30, &m2_slot, NULL);
    const VkTexImage *s30_cold = vk_texture_storage_by_id(30, NULL, NULL, 0);
    const VkTexImage *s30_samp = vk_texture_by_id(30, NULL, NULL);
    const VkTexImage *s30_warm = vk_texture_storage_by_id(30, NULL, NULL, 0);
    const VkTexImage *s30_rw = vk_texture_storage_by_id(30, NULL, NULL, 1);
    GCHECK(m2_b_img && m2_c_img && s30_cold && s30_samp && s30_warm && s30_rw &&
           s30_cold->image == m2_c_img->image && s30_samp->image == m2_c_img->image &&
           s30_warm->image == m2_c_img->image && s30_rw->image == m2_c_img->image &&
           s30_cold->image != m2_b_img->image,
           "cold and warm non-IMAGE storage lookups disagreed on slot 30 after write-back");
    // Writable storage bind keeps live storage-capable own; read-only storage and sampled follow newer GPU sibling
    tex_t rw_a = make_tex(tpool, 0xf4000, 0x25, 16, 16, 1, 57);
    rw_a.d.flags = NVN_TEXTURE_FLAGS_IMAGE;
    rw_a.d.swizzle_r = NVN_TEXTURE_SWIZZLE_R, rw_a.d.swizzle_g = NVN_TEXTURE_SWIZZLE_G;
    rw_a.d.swizzle_b = NVN_TEXTURE_SWIZZLE_B, rw_a.d.swizzle_a = NVN_TEXTURE_SWIZZLE_ONE;
    nvn_tex_layout(&rw_a.d, &rw_a.L);
    vk_texture_register(31, &rw_a, NULL);
    const VkTexImage *s31_a = vk_texture_by_id(31, NULL, NULL);
    tex_t rw_b = make_tex(tpool, 0xf4000, 0x25, 16, 16, 1, 58);
    rw_b.d.flags = NVN_TEXTURE_FLAGS_IMAGE;
    nvn_tex_layout(&rw_b.d, &rw_b.L);
    const VkTexImage *s31_b = vk_texture_get(&rw_b);
    vk_texture_gpu_written(&rw_b);
    const VkTexImage *s31_samp = vk_texture_by_id(31, NULL, NULL);
    const VkTexImage *s31_ro = vk_texture_storage_by_id(31, NULL, NULL, 0);
    const VkTexImage *s31_rw = vk_texture_storage_by_id(31, NULL, NULL, 1);
    vk_texture_lock();
    if (s31_rw) vk_texture_storage_bound_locked(s31_rw, 31, 1);
    vk_texture_unlock();
    const VkTexImage *s31_after = vk_texture_by_id(31, NULL, NULL);
    GCHECK(s31_a && s31_b && s31_samp && s31_ro && s31_rw && s31_after &&
           s31_samp->image == s31_b->image && s31_ro->image == s31_b->image &&
           s31_rw->image == s31_a->image && s31_after->image == s31_a->image,
           "writable storage bind on slot 31 redirected away from live storage-capable own");
    // Explicit WriteTexels on mirrored CPU-owned entry must displace an older unmirrored COMPRESSIBLE GPU sibling
    tex_t wt_cpu = make_tex(tpool, 0xf8000, 0x25, 64, 64, 1, 59);
    vk_texture_register(32, &wt_cpu, NULL);
    const VkTexImage *s32_0 = vk_texture_by_id(32, NULL, NULL);
    tex_t wt_rt = make_tex(tpool, 0xf8000, 0x25, 64, 64, 1, 60);
    wt_rt.d.flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE;
    nvn_tex_layout(&wt_rt.d, &wt_rt.L);
    const VkTexImage *wt_rt_img = vk_texture_get(&wt_rt);
    vk_texture_gpu_written(&wt_rt);
    const VkTexImage *s32_1 = vk_texture_by_id(32, NULL, NULL);
    uint8_t px[64];
    memset(px, 0x5a, sizeof px);
    NVNcopyRegion wr = {0, 0, 0, 4, 4, 1};
    vk_write_texels(&wt_cpu, NULL, &wr, px, 16, 64);
    const VkTexImage *s32_2 = vk_texture_by_id(32, NULL, NULL);
    GCHECK(s32_0 && s32_0->mirrored && !s32_0->gpu_owned && wt_rt_img && !wt_rt_img->mirrored &&
           s32_1 && s32_1->image == wt_rt_img->image && s32_2 && s32_2->image == s32_0->image,
           "WriteTexels on mirrored slot 32 failed to displace unmirrored GPU sibling");
    samp_par sp;
    memset(&sp, 0, sizeof sp);
    sp.minf = NVN_MIN_FILTER_LINEAR_MIPMAP_LINEAR, sp.magf = NVN_MAG_FILTER_LINEAR, sp.ws = sp.wt = sp.wr = NVN_WRAP_MODE_REPEAT;
    sp.lod_max = 1000, sp.aniso = 16;
    vk_sampler_register(0, &sp);
    VkSampler s0 = vk_sampler_by_id(0), s1 = vk_sampler_for(&sp);
    GCHECK(s0 && s0 == s1 && !vk_sampler_by_id(1), "sampler slots");
    // 1) Out-of-pool texture wrapping onto a live in-pool texture's address (has_layout = 1 and small COMPRESSIBLE)
    uint8_t *heap_base = tpool->mem - 0x400000;
    pool_t oob_pool = {.magic = NVN_POOL_MAGIC, .flags = 0x22, .mem = heap_base + 0x200000, .size = 0x10000,
                       .game_mem = heap_base + 0x200000};
    GCHECK(vk_pool_init(&oob_pool), "vk_pool_init of out-of-pool probe pool");
    int64_t wrap_off = (int64_t)((uintptr_t)(tpool->mem + 0xfc000) - (uintptr_t)oob_pool.mem);
    tex_t ip = make_tex(tpool, 0xfc000, 0x25, 1, 1, 1, 61);
    ip.d.flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE;
    nvn_tex_layout(&ip.d, &ip.L);
    ip.in_pool = (uint8_t)((uint64_t)ip.off <= tpool->size && ip.L.size <= tpool->size - (uint64_t)ip.off);
    GCHECK(ip.in_pool == 1 && ip.L.size <= 4096, "in-pool target fits at tpool+0xfc000");
    memset(ip.mem, 0x3c, (size_t)ip.L.size);
    vk_texture_register(33, &ip, NULL);
    const VkTexImage *ip_img = vk_texture_by_id(33, NULL, NULL);
    GCHECK(ip_img && ip_img->mirrored, "in-pool small compressible texture is mirrored");

    tex_t oob_hl = make_tex(&oob_pool, wrap_off, 0x25, 1, 1, 1, 62);
    oob_hl.has_layout = 1;
    tex_t oob_c = make_tex(&oob_pool, wrap_off, 0x25, 1, 1, 1, 63);
    oob_c.d.flags = NVN_TEXTURE_FLAGS_COMPRESSIBLE;
    nvn_tex_layout(&oob_c.d, &oob_c.L);
    GCHECK(!oob_hl.in_pool && !oob_c.in_pool && oob_hl.mem == ip.mem && oob_c.mem == ip.mem,
           "out-of-pool wrapped textures computed as expected");
    const VkTexImage *oob_hl_img = vk_texture_get(&oob_hl);
    const VkTexImage *oob_c_img = vk_texture_get(&oob_c);
    vk_texture_register(34, &oob_c, NULL);
    const VkTexImage *s34 = vk_texture_by_id(34, NULL, NULL);
    const VkTexImage *s33_after = vk_texture_by_id(33, NULL, NULL);
    GCHECK(oob_hl_img && !oob_hl_img->mirrored && !oob_hl_img->bound && oob_hl_img->image != ip_img->image &&
           oob_c_img && !oob_c_img->mirrored && !oob_c_img->bound && oob_c_img->image != ip_img->image &&
           s34 && s34->image == oob_c_img->image &&
           s33_after && s33_after->image == ip_img->image,
           "out-of-pool wrapped textures stayed unmirrored/unbound and isolated from in-pool slot 33");
    vk_texture_gpu_written(&oob_c);
    vk_texture_write_back((uintptr_t)oob_c.mem, oob_c.L.size);
    vk_texture_write_back_small(~0ull, 1);
    uint8_t oob_px[4] = {0x11, 0x22, 0x33, 0x44}, got_px[4] = {0};
    NVNcopyRegion r1 = {0, 0, 0, 1, 1, 1};
    vk_write_texels(&oob_c, NULL, &r1, oob_px, 4, 4);
    vk_texture_write_back((uintptr_t)oob_c.mem, oob_c.L.size);
    int host_clean = 1;
    for (uint64_t i = 0; i < ip.L.size; i++)
        if (ip.mem[i] != 0x3c) { host_clean = 0; break; }
    GCHECK(host_clean, "out-of-pool GPU write/write_back/WriteTexels left in-pool host bytes untouched");
    vk_read_texels(&oob_c, NULL, &r1, got_px, 4, 4);
    GCHECK(!memcmp(got_px, oob_px, 4), "out-of-pool ReadTexels reads back from GPU image");

    // 2) Same-pool out-of-pool swizzle alias still resolves to the out-of-pool image with its swizzle applied
    tex_t oob_swz = oob_c;
    oob_swz.serial = 64;
    oob_swz.d.swizzle_r = NVN_TEXTURE_SWIZZLE_R, oob_swz.d.swizzle_g = NVN_TEXTURE_SWIZZLE_G;
    oob_swz.d.swizzle_b = NVN_TEXTURE_SWIZZLE_B, oob_swz.d.swizzle_a = NVN_TEXTURE_SWIZZLE_ONE;
    vk_texture_register(35, &oob_swz, NULL);
    view_t osv = {0};
    int oshv = 0;
    const VkTexImage *s35 = vk_texture_by_id(35, &osv, &oshv);
    GCHECK(s35 && s35->image == oob_c_img->image && oshv && osv.set_swizzle && osv.swz[3] == NVN_TEXTURE_SWIZZLE_ONE,
           "same-pool out-of-pool swizzle alias did not resolve to out-of-pool image");

    // 3) Out-of-pool texture wrapping onto a resolvable, bindable physical-pool address gets own memory instead of aliasing phys
    const VkTexImage *g_live = vk_texture_get(&g);
    pool_t oob_phys_src = {.magic = NVN_POOL_MAGIC, .flags = 0x189, .mem = phys->mem + phys->size, .size = 0x10000};
    tex_t oob_phys = make_tex(&oob_phys_src, -(int64_t)phys->size, 0x25, 64, 64, 1, 65);
    const VkTexImage *oob_phys_img = vk_texture_get(&oob_phys);
    GCHECK(!oob_phys.in_pool && oob_phys.mem == phys->mem && g_live && g_live->bound &&
           oob_phys_img && !oob_phys_img->mirrored && !oob_phys_img->bound && oob_phys_img->image != g_live->image,
           "out-of-pool texture at resolvable physical-pool address stayed unmirrored, unbound and distinct");

    // 4) pool_flags snapshot survives pool zeroing before vk_texture_get()
    pool_t tmp_pool = *tpool;
    tex_t snap = make_tex(&tmp_pool, 0xfa000, 0x25, 16, 16, 1, 66);
    memset(&tmp_pool, 0, sizeof tmp_pool);
    const VkTexImage *snap_img = vk_texture_get(&snap);
    GCHECK(snap.in_pool && snap_img && snap_img->mirrored,
           "pool_flags snapshot did not survive zeroed pool before vk_texture_get");

    // 5) vk_pool_fini(&oob_pool) drops out-of-pool entries owned by oob_pool without disturbing in-pool slot 33
    vk_texture_census(&c0);
    vk_pool_fini(&oob_pool);
    vk_texture_census(&c1);
    const VkTexImage *s33_end = vk_texture_by_id(33, NULL, NULL);
    GCHECK(c1.live + 2 <= c0.live && s33_end && s33_end->image == ip_img->image,
           "vk_pool_fini(&oob_pool) dropped wrong entries (before %llu after %llu)",
           (unsigned long long)c0.live, (unsigned long long)c1.live);

    g_gpu_checks += 61;
    vk_texture_range_gone(&oob_phys_src, 0, 0, NULL);
    vk_texture_release(&ip), vk_texture_release(&snap);
    vk_texture_release(&t), vk_texture_release(&b2), vk_texture_release(&b3), vk_texture_release(&g);
    vk_texture_release(&lin_a), vk_texture_release(&lin_b), vk_texture_release(&g2), vk_texture_release(&g3);
    vk_texture_release(&al_a), vk_texture_release(&al_b), vk_texture_release(&rs_rev);
    vk_texture_release(&sh_rt), vk_texture_release(&sh_samp);
    vk_texture_release(&sw_rt), vk_texture_release(&sw_samp);
    vk_texture_release(&st_rt), vk_texture_release(&st_img);
    vk_texture_release(&p_swz), vk_texture_release(&p_rt);
    vk_texture_release(&mr_rt_new), vk_texture_release(&mr_samp);
    vk_texture_release(&mr_cpu_rt), vk_texture_release(&mr_cpu_samp);
    vk_texture_release(&mr_st_img), vk_texture_release(&mr_st_samp);
    vk_texture_release(&mr_solo_rt), vk_texture_release(&mr_solo_samp);
    vk_texture_release(&st_any_rt), vk_texture_release(&st_any_big), vk_texture_release(&st_any_b);
    vk_texture_release(&mr_wb_st), vk_texture_release(&mr_wb_samp);
    vk_texture_release(&rel_rt), vk_texture_release(&rel_st);
    vk_texture_release(&lin_samp), vk_texture_release(&lin_rt);
    vk_texture_release(&ds_rt), vk_texture_release(&ds_samp);
    vk_texture_release(&cmb_old), vk_texture_release(&cmb_samp), vk_texture_release(&cmb_rt);
    vk_texture_release(&st_fp_big);
    vk_texture_release(&h6_own_new), vk_texture_release(&h6_gpu);
    vk_texture_release(&m1_a), vk_texture_release(&m1_b);
    vk_texture_release(&m2_b), vk_texture_release(&m2_c), vk_texture_release(&m2_slot);
    vk_texture_release(&rw_a), vk_texture_release(&rw_b);
    vk_texture_release(&wt_cpu), vk_texture_release(&wt_rt);
    for (int i = 0; i < 4; i++) free(lin[i]), free(bl[i]);
    // Queue distinct mip chains before the first readback flushes the upload batch.
    // A missing slice offset would make later images read texels from the first one.
    tex_t burst[8];
    uint8_t *refs[8][2] = {0};
    for (unsigned i = 0; i < 8; i++) {
        burst[i] = make_tex(tpool, 0x20000 + i * 0x4000, 0x25, 48, 48, 2, 100 + i);
        GCHECK(burst[i].L.size <= 0x4000, "burst texture exceeds its slot");
        if (fill_storage(&burst[i], refs[i])) return 1;
        GCHECK(vk_texture_get(&burst[i]), "burst upload %u", i);
    }
    for (unsigned i = 0; i < 8; i++) {
        for (unsigned lv = 0; lv < 2; lv++) {
            if (read_back(&burst[i], lv, refs[i], 1, "burst")) return 1;
            free(refs[i][lv]);
        }
        vk_texture_release(&burst[i]);
    }
    free(gl[0]);
    uint64_t images, ups, reups;
    vk_texture_stats(&images, &ups, &reups);
    printf("probe-vkmem: textures: RGBA8 3 levels and BC1 equal to the CPU reference after upload, re-upload after CPU "
           "writes, physical-pool alias WriteTexels/ReadTexels, slot redirect, samplers (%llu images, %llu uploads, "
           "%llu re-uploads)\n", (unsigned long long)images, (unsigned long long)ups, (unsigned long long)reups);
    return 0;
}

static int test_gpu(void) {
    uint64_t heap = 0;
    GCHECK(mem_set_heap_size(16ull << 20, &heap) == 0 && heap, "SetHeapSize 16 MiB");
    uint8_t *h = (uint8_t *)(uintptr_t)heap;
    pool_t pool = {.magic = NVN_POOL_MAGIC, .flags = 0x24, .mem = h + 0x100000, .size = 0x40000, .game_mem = h + 0x100000};
    pool_t tpool = {.magic = NVN_POOL_MAGIC, .flags = 0x22, .mem = h + 0x400000, .size = 0x100000, .game_mem = h + 0x400000};
    pool_t phys = {.magic = NVN_POOL_MAGIC, .flags = 0x189, .mem = (uint8_t *)(uintptr_t)(RT_GPU_VA_BASE + 0x100000000ull),
                   .size = 0x40000, .game_mem = h + 0x800000, .span = 0x40000};
    pool_t virt = {.magic = NVN_POOL_MAGIC, .flags = 0x2a1, .mem = (uint8_t *)(uintptr_t)(RT_GPU_VA_BASE + 0x200000000ull),
                   .size = 0x80000, .span = 0x80000};
    // Straddle a 2 MiB generation boundary in the unused top half of the heap.
    uint64_t edge = (heap + (12ull << 20)) & ~((2ull << 20) - 1);
    uint32_t base, now;
    GCHECK(vk_mem_changed(edge - 0x2000, 0x4000, 0, &base) >= 0, "boundary pages are untracked");
    vk_guest_written(edge + 0x1000, 1);
    GCHECK(vk_mem_changed(edge - 1, 2, base, &now) == 0, "a neighbouring page dirtied the range");
    vk_guest_written(edge, 1);
    GCHECK(vk_mem_changed(edge - 1, 2, base, &now) == 1, "missed a write in the second region");
    base = now;
    vk_guest_written(edge - 1, 1);
    GCHECK(vk_mem_changed(edge - 1, 2, base, &now) == 1, "missed a write in the first region");
    g_gpu_checks += 4;
    if (test_import(&pool) || test_readfile(pool.mem + 0x38000) || test_virtual(&phys, &virt)) return 1;
    GCHECK(vk_pool_init(&tpool), "vk_pool_init of the texture pool");
    if (test_textures(&tpool, &phys)) return 1;
    VkMemStats st;
    vk_mem_stats(&st);
    GCHECK(st.imported_pools == 2 && st.physical_pools == 1 && st.virtual_pools == 1 && !st.import_failures,
           "pool counts %llu/%llu/%llu, %llu import failures", (unsigned long long)st.imported_pools,
           (unsigned long long)st.physical_pools, (unsigned long long)st.virtual_pools, (unsigned long long)st.import_failures);
    vk_pool_fini(&virt), vk_pool_fini(&phys), vk_pool_fini(&tpool), vk_pool_fini(&pool);
    vk_mem_stats(&st);
    GCHECK(!st.imported_pools && !st.physical_pools && !st.virtual_pools, "pools left after fini");
    g_gpu_checks += 2;
    return 0;
}

int probe_vkmem(void) {
    if (test_deswizzle() || test_box() || test_astc() || test_formats()) return 1;
    printf("probe-vkmem: cpu part passed (%u deswizzle cases, %u astc blocks, formats: %u mapped, %u supported by the GPU, "
           "%u unsupported by the GPU, %u unmapped, %u with a fallback)\n",
           g_cases, g_astc_blocks, n_mapped, n_supported, n_unsupported, n_unmapped, n_fallback);
    int bad = test_gpu();
    vk_mem_shutdown();
    vk_shutdown();
    long errors = vk_validation_errors_total();
    if (bad || errors) {
        printf("probe-vkmem: FAILED (%s, %ld validation errors)\n", bad ? "a GPU check failed" : "GPU checks passed", errors);
        return 1;
    }
    printf("probe-vkmem: passed (%u deswizzle cases, %u astc blocks, %u formats mapped, %u GPU checks, GPU writes seen by "
           "write watch %llu/32 pages, ReadFile seen %llu/2 buffered and %llu/2 unbuffered, 0 validation errors)\n",
           g_cases, g_astc_blocks, n_mapped, g_gpu_checks, (unsigned long long)g_gpu_seen,
           (unsigned long long)g_rf_seen[0], (unsigned long long)g_rf_seen[1]);
    return 0;
}
