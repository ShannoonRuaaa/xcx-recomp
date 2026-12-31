// Game resolution: the size the game composes its frame in, above or beside the shipped 1920x1080 (2560x1440,
// 3840x2160, 21:9 3440x1440). The game does the rendering itself, as with the community resolution mods for 1.0.1 by
// Fl4sh_ (github.com/Fl4sh9174/Switch-Emulator-Ultrawide-FPS-Mods), which this follows.
//
// The game reads its frame size from a table in its read-only data, main+0x17fe914 in 2.0.0 (1.0.0 +0x180d840):
// {docked width, height, handheld width, height}, shipped {1920, 1080, 1280, 720}. Its users (main+0x971a30,
// +0x9ca190, +0xa478d8) take the frame size and the aspect ratio from it, so a wider table widens the 3D view as well.
// The mods rewrite the table; res_init writes it once the modules are loaded, before the game runs: the docked size is
// XCX_OUTPUT_RES = <w>x<h> (default 1920x1080), the handheld size half of it.
//
// One more site reads the table: main+0x9ccce0 sizes two buffers from a width it loads (main+0x9cccec) and the table's
// docked height (main+0x9ccd00). The mods replace both loads with sizes of their own that differ per mod (1280x720 at
// 3840x2160, 1920x1080 at 2560x1440, none at 5160x2160). The patch set "resbuf" (recomp/patches-upd.txt) loads them
// from the patch page's +0x50 and +0x54 instead: XCX_RES_BUFFER = <w>x<h> switches it on, unset keeps the game's.
//
// A menu with a 3D model draws in a second view that asks for 1920x1080 by itself, so the patch set "viewsize"
// (recomp/patches-upd.txt) gives such a view the main view's size whenever the game resolution is set.
//
// XCX_RENDER_SCALE sets the share of the game resolution the 3D scene draws in. The game picks that share itself by
// dynamic resolution (at 100 % in every run so far, even at 19 fps), only inside its full-size render targets, so a scale
// above 100 would draw outside them: the patch sets "scene" and "scenefull" (recomp/patches-upd.txt) replace the game's
// share with a fixed smaller or a whole one, and a higher value counts as 100. "game" keeps the dynamic one. Supersampling
// is a game resolution above the window's.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "host.h"
#include "layout.h"
#include "nvn_tex.h"
#include "platform/platform.h"

#define BASE_W 1920
#define BASE_H 1080
#define TABLE (MOD_MAIN_BASE + 0x17fe914)
#define GPU_ROOT_BASE 0x21700000ull        // retail GPU root heap (main+0xec0): 535 MiB
#define RT_POOL_BASE 0x18200000ull         // retail 0xa4 compressible RT pool (main+0x952f88): 386 MiB
#define GPU_ROOT_LIMIT 0x80000000ull       // strict < 2 GiB signed 32-bit guest allocator ceiling
#define RT_POOL_ALIGN (16ull << 20)        // 16 MiB rounding step for RT pool growth
#define RT_HEAP_HANDLE_GOT (MOD_MAIN_BASE + 0x1d64e30ull)   // pointer to uint32_t 0xa4 heap handle (main+0x2767948)

static struct {
    int decided;
    int planned;
    unsigned ow, oh;   // output (docked)
    int clamped;       // 1 when an oversized XCX_OUTPUT_RES was lowered to fit the < 2 GiB GPU root heap
    unsigned req_ow, req_oh;
    int has_resbuf;
    unsigned bw, bh;   // XCX_RES_BUFFER scratch dimensions when active
    int rt_pool_on;    // 1 when rtpool patch set is available and XCX_RT_POOL is not "0"
    uint64_t rt_extra; // extra bytes added to GPU root heap and 0xa4 RT pool
    int rt_overflow;   // 1 when explicit XCX_RES_BUFFER would reach or exceed 2 GiB
    int has_app_pool;  // explicit XCX_APP_POOL supplied in mem_init
    int pool_too_small;
    char bad_app_pool[128];
    uint64_t app_pool, def_pool;
    int on;            // res_init wrote the table
    float ui_fit;      // read with the output size, applied only after the table write succeeds
    int scale;         // XCX_RENDER_SCALE in percent, 0 for the game's own
} R;

static int parse(const char *s, unsigned *w, unsigned *h) {
    char tail;
    return s && sscanf(s, "%ux%u%c", w, h, &tail) == 2 && *w >= 640 && *h >= 360 && *w <= 7680 && *h <= 4320;
}

static void decide(void) {
    if (R.decided) return;
    R.decided = 1;
    R.ow = BASE_W;
    R.oh = BASE_H;
    const char *o = cfg_value("XCX_OUTPUT_RES");
    unsigned w, h;
    if (parse(o, &w, &h)) {
        R.ow = w & ~1u;
        R.oh = h & ~1u;
    } else {
        rt_log("resolution: XCX_OUTPUT_RES=%s is not <width>x<height> in 640x360..7680x4320; 1920x1080", o);
    }
    // The interface's widest shape (full stretches it): 21:9 or 16:9, the old 1 and 0 spellings included.
    unsigned fit_num = 0, fit_den = 1;   // 0: full
    const char *fit = cfg_value("XCX_UI_FIT");
    if (!strcmp(fit, "21:9")) fit_num = 21, fit_den = 9;
    else if (strcmp(fit, "full") && strcmp(fit, "0")) fit_num = 16, fit_den = 9;
    R.ui_fit = 1.0f;
    if (fit_num && (uint64_t)R.ow * fit_den > (uint64_t)R.oh * fit_num)
        R.ui_fit = ((float)fit_num * R.oh) / ((float)fit_den * R.ow);
    const char *s = cfg_value("XCX_RENDER_SCALE");
    int pct = s ? atoi(s) : 0;
    if (pct >= 25) {
        R.scale = pct > 100 ? 100 : pct;
    } else if (s && strcmp(s, "game")) {
        rt_log("resolution: XCX_RENDER_SCALE=%s is not game or a percentage from 25; the game's own", s);
    }
}

// Switches the game's scene scale for XCX_RENDER_SCALE; unset keeps the game's.
static void scene_scale(void) {
    int part = rt_patch_set("scene"), full = rt_patch_set("scenefull");
    uint8_t *page = rt_patch_page();
    if (part < 0 || full < 0 || !page) {
        if (R.scale) rt_log("resolution: this build has no 3D render scale; the game's own");
        R.scale = 0;
    } else {
        float f = R.scale / 100.0f;
        memcpy(page + 0x58, &f, sizeof f);
        if (R.scale) rt_log("resolution: 3D render scale %d %%", R.scale);
    }
    rt_patch_switch(part, R.scale && R.scale < 100);
    rt_patch_switch(full, R.scale == 100);
}

// World positions projected for the narrowed interface (patches-upd.txt, uifit) spread by the inverse of res_ui_fit. The
// interface's own test of what lies on screen takes the canvas x range that the narrowed canvas shows across the whole
// frame, from +0x70 to +0x74. The limits that stop a target marker (24 canvas pixels from each side) and the label windows
// (70) at the canvas's sides move out by the room beside it: +0x80 to +0x8c.
static void ui_fit_init(void) {
    int set = rt_patch_set("uifit");
    uint8_t *page = rt_patch_page();
    float k = res_ui_fit(), f = 1 / k, lo = (1 - f) / 2, hi = 1 - lo;
    if (set < 0 || !page) return;
    memcpy(page + 0x68, &f, sizeof f);
    memcpy(page + 0x70, &lo, sizeof lo);
    memcpy(page + 0x74, &hi, sizeof hi);
    float room = (f - 1) / 2 * BASE_W, limit[4] = {24 - room, 24 + room, 70 - room, room - 70};
    memcpy(page + 0x80, limit, sizeof limit);
    rt_patch_switch(set, k < 1);
    rt_log("resolution: interface fit %.3f", k);
}

// XCX sizes the GPU root heap (main+0xec0, 535 MiB) and its 0xa4 compressible RT pool (main+0x952f88, 386 MiB) with
// hardcoded constants. Above 1080p the startup scratch allocation (main+0x9cccb0 + main+0x9ce7d4) and 4 display
// swapchain frames exceed 386 MiB.
static uint64_t align_up_u64(uint64_t v, uint64_t a) {
    return (v + a - 1) / a * a;
}

static void add_tex(uint64_t *off, unsigned w, unsigned h, int fmt, int flags) {
    nvn_texdesc d = {.target = NVN_TEXTURE_TARGET_2D, .format = fmt, .flags = flags,
                     .samples = 1, .width = w, .height = h, .depth = 1, .levels = 1};
    nvn_texlayout L;
    nvn_tex_layout(&d, &L);
    uint64_t a = L.align ? L.align : 512;
    *off = align_up_u64(*off, a) + align_up_u64(L.size, a);
}

// Reproduces the 88 texture size queries made by main+0x9cccb0 and main+0x9ce7d4 plus the 16 MiB slack added at the end.
static uint64_t scratch_bytes(unsigned w, unsigned h) {
    unsigned wh = w >> 1, hh = h >> 1;
    unsigned w5 = (unsigned)(((uint64_t)w * 0xcccccccdull) >> 34);
    unsigned h5 = (unsigned)(((uint64_t)h * 0xcccccccdull) >> 34);
    unsigned wq = w >> 2, hq = h >> 2;
    unsigned wqe = (wq + 1u) & ~1u, hqe = (hq + 1u) & ~1u;
    unsigned w8e = ((w >> 3) + 1u) & ~1u, h8e = ((h >> 3) + 1u) & ~1u;
    unsigned w16e = ((w >> 4) + 1u) & ~1u, h16e = ((h >> 4) + 1u) & ~1u;
    unsigned wcq = (((w + 3u) >> 2) + 1u) & ~1u, hcq = (((h + 3u) >> 2) + 1u) & ~1u;
    unsigned w45 = ((unsigned)((((uint64_t)(w << 2) + 9u) * 0xcccccccdull) >> 35) + 1u) & ~1u;
    unsigned h45 = ((unsigned)((((uint64_t)(h << 2) + 9u) * 0xcccccccdull) >> 35) + 1u) & ~1u;
    unsigned w_q = (w + 3u) >> 2, h_q = (h + 3u) >> 2;   // ceil(w * 0.25)
    unsigned w_h = (w + 1u) >> 1, h_h = (h + 1u) >> 1;   // ceil(w * 0.5)
    uint64_t off = 0;

    add_tex(&off, w, h, 0x35, NVN_TEXTURE_FLAGS_COMPRESSIBLE);
    for (int i = 0; i < 5; i++) add_tex(&off, w, h, 0x25, 0x0c);
    add_tex(&off, w, h, 0x3f, 0x0c);
    for (int i = 0; i < 2; i++) add_tex(&off, w, h, 0x25, 0x0c);
    add_tex(&off, 64, 64, 0x2e, 0x0c);
    for (int i = 0; i < 2; i++) add_tex(&off, 64, 64, 0x3f, 0x0c);
    add_tex(&off, wh, hh, 0x0a, 0x0c);
    add_tex(&off, w, h, 0x25, 0x0c);
    // main+0x9cd2e0 loop: two 1024x1024 passes and one 512x512 pass, 10 depth targets each.
    for (int i = 0; i < 20; i++) add_tex(&off, 1024, 1024, 0x32, NVN_TEXTURE_FLAGS_COMPRESSIBLE);
    for (int i = 0; i < 10; i++) add_tex(&off, 512, 512, 0x32, NVN_TEXTURE_FLAGS_COMPRESSIBLE);
    for (int i = 0; i < 2; i++) add_tex(&off, wh, hh, 0x0d, 0x0c);
    add_tex(&off, wh, hh, 0x3f, 0x0c);
    add_tex(&off, 128, 128, 0x05, 0x0c);
    add_tex(&off, 32, 32, 0x05, 0x0c);
    add_tex(&off, 8, 8, 0x05, 0x0c);
    for (int i = 0; i < 2; i++) add_tex(&off, w5, h5, 0x3f, 0x0c);
    add_tex(&off, wq, hq, 0x3f, 0x0c);
    for (int i = 0; i < 2; i++) add_tex(&off, wqe, hqe, 0x3f, 0x0c);
    for (int i = 0; i < 2; i++) add_tex(&off, w8e, h8e, 0x3f, 0x0c);
    for (int i = 0; i < 2; i++) add_tex(&off, w16e, h16e, 0x3f, 0x0c);
    for (int i = 0; i < 2; i++) add_tex(&off, w8e, h8e, 0x3f, 0x0c);
    for (int i = 0; i < 2; i++) add_tex(&off, wcq, hcq, 0x25, 0x0c);
    add_tex(&off, w45, h45, 0x29, 0x0c);
    add_tex(&off, wcq, hcq, 0x32, NVN_TEXTURE_FLAGS_COMPRESSIBLE);
    for (int i = 0; i < 3; i++) add_tex(&off, w, h, 0x29, 0x0c);
    add_tex(&off, w, h, 0x3f, 0x0c);
    add_tex(&off, 4, 4, 0x0a, 0x0c);
    for (int i = 0; i < 2; i++) add_tex(&off, 1, 1, 0x16, 0x0c);
    add_tex(&off, w, h, 0x01, 0x0c);
    add_tex(&off, w, h, 0x25, 0x0c);
    add_tex(&off, w, h, 0x29, 0x0c);
    add_tex(&off, 192, 128, 0x0d, 0x0c);
    add_tex(&off, 48, 32, 0x0d, 0x0c);
    add_tex(&off, 12, 8, 0x0d, 0x0c);
    for (int i = 0; i < 2; i++) add_tex(&off, 1, 1, 0x25, 0x0c);
    // main+0x9ce7d4 aligns the running offset to 4 KiB before adding 6 sub-targets.
    off = align_up_u64(off, 4096);
    add_tex(&off, w, h, 0x01, 0x0c);
    add_tex(&off, w_q, h_q, 0x01, 0x0c);
    for (int i = 0; i < 2; i++) add_tex(&off, w_h, h_h, 0x3f, 0x0c);
    for (int i = 0; i < 2; i++) add_tex(&off, w_h, h_h, 0x29, 0x0c);
    add_tex(&off, 2048, 2048, 0x32, NVN_TEXTURE_FLAGS_COMPRESSIBLE);
    add_tex(&off, w, h, 0x25, 0x0c);
    return off + 0x1000000ull;
}

static uint64_t display_frame_bytes(unsigned w, unsigned h) {
    nvn_texdesc d = {.target = NVN_TEXTURE_TARGET_2D, .format = NVN_FORMAT_RGBA8,
                     .flags = NVN_TEXTURE_FLAGS_DISPLAY | NVN_TEXTURE_FLAGS_COMPRESSIBLE,
                     .samples = 1, .width = w, .height = h, .depth = 1, .levels = 1};
    nvn_texlayout L;
    nvn_tex_layout(&d, &L);
    return L.size;
}

// Opening the Ground/Fashion/Skell Gear 3D preview allocates one unaliased full-resolution RGBA8 render target
// (fmt=0x25, flags=0x0c) above the boot scratch block (~31.9 MiB at 4K, ~57.5 MiB at 5K); include it so 4K and 5K
// keep retail-like headroom under the OOM guard while 5120x2880 stays under the 2 GiB GPU root heap limit.
static uint64_t menu_rt_bytes(unsigned w, unsigned h) {
    nvn_texdesc d = {.target = NVN_TEXTURE_TARGET_2D, .format = NVN_FORMAT_RGBA8,
                     .flags = NVN_TEXTURE_FLAGS_IMAGE | NVN_TEXTURE_FLAGS_COMPRESSIBLE,
                     .samples = 1, .width = w, .height = h, .depth = 1, .levels = 1};
    nvn_texlayout L;
    nvn_tex_layout(&d, &L);
    return L.size;
}

static uint64_t rt_extra_for(unsigned ow, unsigned oh, unsigned sw, unsigned sh, int *overflow) {
    static uint64_t base;
    if (!base)
        base = scratch_bytes(BASE_W, BASE_H) + 4 * display_frame_bytes(BASE_W, BASE_H) + menu_rt_bytes(BASE_W, BASE_H);
    uint64_t need = scratch_bytes(sw, sh) + 4 * display_frame_bytes(ow, oh) + menu_rt_bytes(ow, oh);
    if (need <= base) {
        *overflow = 0;
        return 0;
    }
    uint64_t extra = align_up_u64(need - base, RT_POOL_ALIGN);
    *overflow = (GPU_ROOT_BASE + extra >= GPU_ROOT_LIMIT);
    return extra;
}

// Largest even width/height with the same aspect ratio as (ow, oh) that stays under the < 2 GiB GPU root heap limit.
static void fit_same_aspect(unsigned ow, unsigned oh, unsigned *out_w, unsigned *out_h) {
    unsigned lo = 320, hi = ow / 2, best_w = 0, best_h = 0;
    while (lo <= hi) {
        unsigned mid = lo + (hi - lo) / 2;
        unsigned w = mid * 2;
        unsigned h = (unsigned)(((uint64_t)w * oh + ow / 2) / ow) & ~1u;
        int ov = 0;
        if (h >= 360) rt_extra_for(w, h, w, h, &ov);
        if (h >= 360 && !ov) {
            best_w = w;
            best_h = h;
            lo = mid + 1;
        } else {
            if (mid == 0) break;
            hi = mid - 1;
        }
    }
    if (best_w && best_h) {
        *out_w = best_w;
        *out_h = best_h;
    } else {
        *out_w = BASE_W;
        *out_h = BASE_H;
    }
}

static void plan_init(void);

int res_output_fits(unsigned w, unsigned h) {
    plan_init();
    w &= ~1u;
    h &= ~1u;
    if (w < 640 || h < 360 || w > 7680 || h > 4320) return 0;
    unsigned sw = R.has_resbuf ? R.bw : w;
    unsigned sh = R.has_resbuf ? R.bh : h;
    // row_sizes() calls this every frame while the Display tab is open; cache per candidate and active budget.
    static struct {
        uint32_t w, h, sw, sh;
        uint64_t app_pool, def_pool;
        uint8_t has_app_pool, rt_pool_on, valid, fits;
    } cache[32];
    static unsigned next;
    uint8_t has_pool = (uint8_t)(R.has_app_pool != 0);
    uint8_t rt_on = (uint8_t)(R.rt_pool_on != 0);
    for (unsigned i = 0; i < 32; i++) {
        if (cache[i].valid && cache[i].w == w && cache[i].h == h && cache[i].sw == sw && cache[i].sh == sh &&
            cache[i].has_app_pool == has_pool && cache[i].rt_pool_on == rt_on &&
            cache[i].app_pool == R.app_pool && cache[i].def_pool == R.def_pool)
            return cache[i].fits;
    }
    int overflow = 0;
    uint64_t extra = rt_extra_for(w, h, sw, sh, &overflow);
    int fits = !rt_on ? (extra == 0)
                      : (!overflow && !(R.has_app_pool && extra > 0 &&
                                        (R.app_pool < R.def_pool || R.app_pool - R.def_pool < extra)));
    unsigned slot = next++ % 32;
    cache[slot].w = w;
    cache[slot].h = h;
    cache[slot].sw = sw;
    cache[slot].sh = sh;
    cache[slot].app_pool = R.app_pool;
    cache[slot].def_pool = R.def_pool;
    cache[slot].has_app_pool = has_pool;
    cache[slot].rt_pool_on = rt_on;
    cache[slot].valid = 1;
    cache[slot].fits = (uint8_t)fits;
    return fits;
}

static void plan_init(void) {
    if (R.planned) return;
    R.planned = 1;
    decide();
    unsigned bw = 0, bh = 0;
    if (rt_patch_set("resbuf") >= 0 && parse(cfg_get("XCX_RES_BUFFER"), &bw, &bh)) {
        R.has_resbuf = 1;
        R.bw = bw;
        R.bh = bh;
    }
    const char *e = cfg_get("XCX_RT_POOL");
    int pool_off = e && !strcmp(e, "0");
    R.rt_pool_on = (rt_patch_set("rtpool") >= 0 && !pool_off);
    if (R.rt_pool_on) {
        unsigned sw = R.has_resbuf ? R.bw : R.ow;
        unsigned sh = R.has_resbuf ? R.bh : R.oh;
        R.rt_extra = rt_extra_for(R.ow, R.oh, sw, sh, &R.rt_overflow);
        // Existing configs saved from 0.2.0 may name 7680x2160 or 8K; fall back cleanly instead of blocking boot.
        if (R.rt_overflow && !R.has_resbuf) {
            R.clamped = 1;
            R.req_ow = R.ow;
            R.req_oh = R.oh;
            fit_same_aspect(R.req_ow, R.req_oh, &R.ow, &R.oh);
            R.rt_extra = rt_extra_for(R.ow, R.oh, R.ow, R.oh, &R.rt_overflow);
        }
    } else {
        R.rt_extra = 0;
        R.rt_overflow = 0;
    }
}

static void check_rt_budget(void) {
    if (R.bad_app_pool[0]) {
        rt_fatal("memory: invalid XCX_APP_POOL=%s", R.bad_app_pool);
    }
    if (R.rt_overflow) {
        unsigned sw = R.has_resbuf ? R.bw : R.ow;
        unsigned sh = R.has_resbuf ? R.bh : R.oh;
        rt_fatal("resolution: %ux%u (buffers %ux%u) needs a %llu MiB GPU root heap, which exceeds the game's 2048 MiB "
                 "allocator limit; lower XCX_OUTPUT_RES (for example 3840x2160 or 5120x2880) or XCX_RES_BUFFER in xcx.ini",
                 R.ow, R.oh, sw, sh, (unsigned long long)((GPU_ROOT_BASE + R.rt_extra) >> 20));
    }
    if (R.pool_too_small) {
        rt_fatal("memory: XCX_APP_POOL (%llu MiB) sets the whole pool and is too small for %ux%u (needs at least %llu "
                 "MiB; RT growth is not added on top of an explicit XCX_APP_POOL); increase or unset XCX_APP_POOL",
                 (unsigned long long)(R.app_pool >> 20), R.ow, R.oh, (unsigned long long)((R.def_pool + R.rt_extra) >> 20));
    }
}

uint64_t res_heap_extra_bytes(void) {
    plan_init();
    return R.rt_overflow ? 0 : R.rt_extra;
}
void res_pool_check(uint64_t app_pool, uint64_t def_pool) {
    plan_init();
    R.has_app_pool = 1;
    R.app_pool = app_pool;
    R.def_pool = def_pool;
    R.pool_too_small = R.rt_extra > 0 && !R.rt_overflow &&
                       (app_pool < def_pool || app_pool - def_pool < R.rt_extra);
}
void res_pool_bad(const char *val) {
    plan_init();
    snprintf(R.bad_app_pool, sizeof R.bad_app_pool, "%s", val ? val : "");
}

// Runs on NULL returns from main+0x13e0bf0 (via patch set rtguard at main+0x13e0cb0); c->x[1] holds the 32-bit heap
// handle reloaded from the frame, and c->x[29]/x30/sp are already restored.
static void rt_alloc_oom(Cpu *c) {
    uint64_t handle_ptr = 0;
    uint32_t rt_heap = 0;
    if (!plat_mem_read(RT_HEAP_HANDLE_GOT, &handle_ptr, sizeof handle_ptr) || !handle_ptr ||
        !plat_mem_read(handle_ptr, &rt_heap, sizeof rt_heap) || !rt_heap)
        return;
    if ((uint32_t)c->x[1] != rt_heap) return;
    char at[160];
    uint64_t lr = c->x[30];
    ldr_describe(lr >= 4 ? lr - 4 : lr, at, sizeof at);
    unsigned sw = R.has_resbuf ? R.bw : R.ow;
    unsigned sh = R.has_resbuf ? R.bh : R.oh;
    rt_fatal("resolution: render-target pool (%u MiB) ran out of memory at %s (output %ux%u, buffers %ux%u); "
             "lower XCX_OUTPUT_RES or XCX_RES_BUFFER",
             (unsigned)((RT_POOL_BASE + R.rt_extra) >> 20), at, R.ow, R.oh, sw, sh);
}

void res_init(void) {
    plan_init();
    scene_scale();
    int resbuf = rt_patch_set("resbuf");
    int rtpool = rt_patch_set("rtpool");
    int rtguard = rt_patch_set("rtguard");
    rt_patch_switch(rt_patch_set("uifit"), 0);   // ui_fit_init turns it on once the resolution is in place
    rt_patch_switch(resbuf, 0);
    rt_patch_switch(rtpool, 0);
    rt_patch_switch(rtguard, 0);
    uint32_t table[4];
    if (!plat_mem_read(TABLE, table, sizeof table) || table[0] != BASE_W || table[1] != BASE_H || table[2] != 1280 ||
        table[3] != 720) {
        rt_log("resolution: no {1920, 1080, 1280, 720} at main+0x17fe914; the game keeps its own resolution");
        return;
    }
    check_rt_budget();
    if (R.clamped)
        rt_log("resolution: %ux%u exceeds the 2048 MiB GPU root heap limit; using %ux%u instead (lower XCX_OUTPUT_RES in xcx.ini)",
               R.req_ow, R.req_oh, R.ow, R.oh);
    uint8_t *page = rt_patch_page();
    const char *guard_env = cfg_get("XCX_RT_GUARD");
    if (rtguard >= 0 && page && !(guard_env && !strcmp(guard_env, "0"))) {
        static uint64_t oom_fn;
        if (!oom_fn) oom_fn = hostfn_register("<rt_alloc_oom>", rt_alloc_oom);
        memcpy(page + 0x158, &oom_fn, sizeof oom_fn);
        rt_patch_switch(rtguard, 1);
    }
    // patches.c switched resbuf on for any value but 0; only a valid size keeps it on.
    if (R.has_resbuf && resbuf >= 0 && page) {
        uint32_t v[2] = {R.bw, R.bh};
        memcpy(page + 0x50, v, sizeof v);
        rt_patch_switch(resbuf, 1);
        rt_log("resolution: the buffers of main+0x9ccce0 at %ux%u", R.bw, R.bh);
    }
    if (R.rt_extra > 0 && rtpool >= 0 && page) {
        uint32_t root = (uint32_t)(GPU_ROOT_BASE + R.rt_extra);
        uint32_t rt = (uint32_t)(RT_POOL_BASE + R.rt_extra);
        memcpy(page + 0x150, &root, sizeof root);
        memcpy(page + 0x154, &rt, sizeof rt);
        rt_patch_switch(rtpool, 1);
        rt_log("resolution: RT pool +%llu MiB (root %u MiB, 0xa4 %u MiB)",
               (unsigned long long)(R.rt_extra >> 20), (unsigned)(root >> 20), (unsigned)(rt >> 20));
    }
    if (R.ow == BASE_W && R.oh == BASE_H) {
        rt_log("resolution: the game's own (1920x1080)");
        return;
    }
    uint32_t want[4] = {R.ow, R.oh, (R.ow / 2) & ~1u, (R.oh / 2) & ~1u};
    uint64_t page_at = TABLE & ~0xfffull;
    if (!plat_mem_protect(page_at, 0x1000, PLAT_PROT_RW)) {
        if (!R.has_resbuf) rt_patch_switch(rtpool, 0);
        rt_log("resolution: main+0x17fe914 cannot be made writable; the game keeps its own resolution");
        return;
    }
    memcpy((void *)(uintptr_t)TABLE, want, sizeof want);
    plat_mem_protect(page_at, 0x1000, PLAT_PROT_READ);
    R.on = 1;
    rt_log("resolution: %ux%u (handheld %ux%u)", want[0], want[1], want[2], want[3]);
    rt_patch_switch(rt_patch_set("viewsize"), 1);
    ui_fit_init();
}

// One side of the scene at this scale, as main+0x9dc9f4 sizes it: up to a multiple of 8. The patch page holds 0 until
// the first frame.
static unsigned scene_side(unsigned side, float scale) {
    if (!(scale > 0) || scale >= 1) return side;
    unsigned s = ((unsigned)((float)side * scale) + 7) & ~7u;
    return s < side ? s : side;
}

void res_sizes(unsigned out[2], unsigned scene[2]) {
    decide();
    out[0] = R.on ? R.ow : BASE_W, out[1] = R.on ? R.oh : BASE_H;
    uint8_t *page = rt_patch_page();
    uint32_t used[2] = {0, 0};   // the patch set sceneread
    if (page) {
        used[0] = __atomic_load_n((uint32_t *)(page + 0x60), __ATOMIC_RELAXED);
        used[1] = __atomic_load_n((uint32_t *)(page + 0x64), __ATOMIC_RELAXED);
    }
    float scale[2];
    memcpy(scale, used, sizeof scale);
    scene[0] = scene_side(out[0], scale[0]), scene[1] = scene_side(out[1], scale[1]);
}

// The interface's horizontal scale on a frame wider than XCX_UI_FIT's chosen width (nvn_api_cmd.c ui_fit), 1
// otherwise. full keeps the stretched interface.
float res_ui_fit(void) {
    return R.on ? R.ui_fit : 1.0f;
}
