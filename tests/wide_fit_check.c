// Run the real resolution selection, RT pool sizing and OOM guard without a game or graphics device.
#include <assert.h>
#include <setjmp.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include "resolution.c"
#include "ui_pane.h"

enum { SET_SCENE, SET_SCENEFULL, SET_UIFIT, SET_RESBUF, SET_VIEWSIZE, SET_RTPOOL, SET_RTGUARD, SET_N };

static const char *size = "1920x1080", *resbuf_cfg, *rtpool_cfg, *rtguard_cfg, *fit_cfg = "16:9";
static int patch_state[SET_N], have_page, table_ok, protect_ok;
static uint8_t fake_page[0x1000];
static uint32_t fake_handle = 0x1234u;
static uint64_t fake_handle_ptr = 0xdeadbeef00000000ull;
static jmp_buf fatal_jmp;
static int fatal_armed, fatal_hits;
static char last_fatal[512], last_log[512];
static int saw_clamp_log;

static void (*reg_oom_fn)(Cpu *);

const char *cfg_value(const char *name) {
    if (!strcmp(name, "XCX_OUTPUT_RES")) return size;
    if (!strcmp(name, "XCX_UI_FIT")) return fit_cfg;
    return "game";
}
int cfg_bool(const char *name) { (void)name; return 0; }
const char *cfg_get(const char *name) {
    if (!strcmp(name, "XCX_RES_BUFFER")) return resbuf_cfg;
    if (!strcmp(name, "XCX_RT_POOL")) return rtpool_cfg;
    if (!strcmp(name, "XCX_RT_GUARD")) return rtguard_cfg;
    return NULL;
}
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_log, sizeof last_log, fmt, ap);
    va_end(ap);
    if (strstr(last_log, "exceeds the 2048 MiB GPU root heap limit")) saw_clamp_log = 1;
}
_Noreturn void rt_fatal(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_fatal, sizeof last_fatal, fmt, ap);
    va_end(ap);
    fatal_hits++;
    assert(fatal_armed);
    longjmp(fatal_jmp, 1);
}
uint64_t hostfn_register(const char *name, void (*fn)(Cpu *)) {
    reg_oom_fn = fn;
    return 0x7005001234ull;
}
const char *ldr_describe(uint64_t addr, char *out, int n) {
    snprintf(out, (size_t)n, "main+%#llx", (unsigned long long)(addr - MOD_MAIN_BASE));
    return out;
}
void *rt_patch_page(void) { return have_page ? fake_page : NULL; }
void rt_patch_switch(int set, int on) {
    if (set >= 0 && set < SET_N) patch_state[set] = on != 0;
}
int rt_patch_set(const char *name) {
    if (!strcmp(name, "scene")) return SET_SCENE;
    if (!strcmp(name, "scenefull")) return SET_SCENEFULL;
    if (!strcmp(name, "uifit")) return SET_UIFIT;
    if (!strcmp(name, "resbuf")) return SET_RESBUF;
    if (!strcmp(name, "viewsize")) return SET_VIEWSIZE;
    if (!strcmp(name, "rtpool")) return SET_RTPOOL;
    if (!strcmp(name, "rtguard")) return SET_RTGUARD;
    return -1;
}
int plat_mem_read(uint64_t addr, void *out, size_t n) {
    if (addr == TABLE && n == 16) {
        uint32_t ok[4] = {1920, 1080, 1280, 720}, bad[4] = {1, 2, 3, 4};
        memcpy(out, table_ok ? ok : bad, n);
        return 1;
    }
    if (addr == RT_HEAP_HANDLE_GOT && n == sizeof fake_handle_ptr) {
        memcpy(out, &fake_handle_ptr, n);
        return 1;
    }
    if (addr == fake_handle_ptr && n == sizeof fake_handle) {
        memcpy(out, &fake_handle, n);
        return 1;
    }
    return 0;
}
int plat_mem_protect(uint64_t addr, uint64_t n, int prot) { return protect_ok; }

static void reset(const char *out_res) {
    memset(&R, 0, sizeof R);
    memset(patch_state, 0, sizeof patch_state);
    memset(fake_page, 0, sizeof fake_page);
    size = out_res;
    resbuf_cfg = rtpool_cfg = rtguard_cfg = NULL;
    fit_cfg = "16:9";
    have_page = 1;
    table_ok = 1;
    protect_ok = 1;
    fatal_hits = 0;
    last_fatal[0] = 0;
    last_log[0] = 0;
    saw_clamp_log = 0;
}

static int expect_fatal(void (*fn)(void)) {
    fatal_hits = 0;
    fatal_armed = 1;
    if (!setjmp(fatal_jmp)) fn();
    fatal_armed = 0;
    return fatal_hits;
}

static void call_res_init(void) { res_init(); }
static void call_oom_match(void) {
    Cpu c = {0};
    c.x[1] = fake_handle;
    c.x[30] = MOD_MAIN_BASE + 0x95fc38ull;
    reg_oom_fn(&c);
}

static void check_size(const char *value, const char *fit, float want) {
    reset(value);
    fit_cfg = fit;
    decide();
    assert(res_ui_fit() == 1.0f);
    R.on = 1;   // simulate a successful resolution table write
    assert(res_ui_fit() == want);
}

static void check_golden(void) {
    static const struct { unsigned w, h; uint64_t scratch, disp, extra_mib; int fits; } cases[] = {
        {1280, 720,  0x0a265000ull, 0x003c0000ull,    0, 1},
        {1920, 1080, 0x1188d000ull, 0x00870000ull,    0, 1},
        {2560, 1080, 0x15efb000ull, 0x00b40000ull,   96, 1},
        {2560, 1440, 0x1b6bb000ull, 0x00f00000ull,  192, 1},
        {3440, 1440, 0x235fd000ull, 0x01428000ull,  352, 1},
        {3840, 2160, 0x35cb1000ull, 0x01fe0000ull,  704, 1},
        {5120, 1440, 0x32847000ull, 0x01e00000ull,  640, 1},
        {5120, 2160, 0x46487000ull, 0x02a80000ull, 1024, 1},
        {5120, 2880, 0x5d15f000ull, 0x03980000ull, 1456, 1},
        {7680, 4320, 0xc891b000ull, 0x07f80000ull, 3536, 0},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        assert(scratch_bytes(cases[i].w, cases[i].h) == cases[i].scratch);
        assert(display_frame_bytes(cases[i].w, cases[i].h) == cases[i].disp);
        int ov = 0;
        uint64_t extra = rt_extra_for(cases[i].w, cases[i].h, cases[i].w, cases[i].h, &ov);
        assert(extra == (cases[i].extra_mib << 20));
        assert(ov == !cases[i].fits);
        assert(res_output_fits(cases[i].w, cases[i].h) == cases[i].fits);
    }
    assert(!res_output_fits(7680, 2160));
}

static int map_fake_table(void) {
    uintptr_t base = (uintptr_t)(TABLE & ~0xffffull);
#ifdef _WIN32
    return VirtualAlloc((void *)base, 0x10000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == (void *)base;
#else
    return mmap((void *)base, 0x10000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) ==
           (void *)base;
#endif
}

// The pause menu at 3440x1440, with the places and parents its elements have in the game: the character pane (MAIN) and the
// Skell box (DOLL) hang side by side off one layout (TOP), made at run time under ROOT.
enum { ROOT = 0x100, TOP = 0x200, MAIN = 0x300, DOLL = 0x400, INNER = 0x500, OTHER = 0x600 };

static int in_pane(const ui_panes_t *p, ui_groups_t g, float lo, float hi, float ylo, float yhi) {
    return ui_in_pane(p, 0, &g, lo, hi, ylo, yhi);
}

static void check_pause_pane(void) {
    const ui_groups_t main_ = {{MAIN, TOP}}, level = {{INNER, MAIN, TOP}}, doll = {{DOLL, TOP}}, icon = {{INNER, DOLL, TOP}};
    // The settled menu, then its first frame on opening and its last on closing, each slid to the right.
    static const float slide[] = {0, 0.047f, 0.081f};
    for (int s = 0; s < 3; s++) {
        float d = slide[s];
        ui_panes_t p = {.n = 1, .lo = {0.158f + d}, .hi = {1 + d}, .ylo = {-1}, .yhi = {-0.48f}, .side = {1}, .group = {MAIN}, .layout = {TOP}};
        // The whole Skell box goes with the pane: frame, picture, both numbers, name.
        assert(in_pane(&p, doll, -0.225f + d, 0.283f + d, -0.95f, -0.80f));
        assert(in_pane(&p, icon, -0.141f + d, -0.049f + d, -0.83f, -0.72f));
        assert(in_pane(&p, doll, 0.119f + d, 0.160f + d, -0.92f, -0.89f));
        assert(in_pane(&p, doll, 0.064f + d, 0.105f + d, -0.87f, -0.84f));
        assert(in_pane(&p, doll, -0.146f + d, 0.271f + d, -0.79f, -0.76f));
        // The pane's own elements as before: by place, the name row above it included.
        assert(in_pane(&p, main_, 0.217f + d, 0.575f + d, -0.95f, -0.80f));
        assert(in_pane(&p, level, 0.331f + d, 0.481f + d, -0.52f, -0.26f));
        assert(in_pane(&p, main_, 0.196f + d, 0.254f + d, -0.50f, -0.40f));
        assert(!in_pane(&p, main_, -0.10f + d, 0.10f + d, -0.95f, -0.80f));
        // Another layout beside the pane stays, and so does anything of this one far above it.
        assert(!in_pane(&p, (ui_groups_t){{OTHER, ROOT}}, 0.20f + d, 0.28f + d, -0.95f, -0.80f));
        assert(!in_pane(&p, doll, -0.225f + d, 0.283f + d, 0.50f, 0.60f));
        // A pane in no such layout (the map's survey rates) carries nothing beside it.
        p.layout[0] = 0;
        assert(!in_pane(&p, doll, -0.225f + d, 0.283f + d, -0.95f, -0.80f));
        assert(in_pane(&p, main_, 0.217f + d, 0.575f + d, -0.95f, -0.80f));
    }
    // As the menu closes, two of the pane's elements are off the canvas before the border comes: no scrolling layer (#816).
    ui_offscreen_t off = {0};
    ui_note_offscreen(&off, main_, 1.01f, 1.05f, -0.77f, -0.75f);
    ui_note_offscreen(&off, level, 1.02f, 1.06f, -0.92f, -0.90f);
    assert(!ui_scrolls(&off, MAIN, 0.239f, 1.081f, -1, -0.48f));
    // An element of another parent off the canvas is one.
    ui_note_offscreen(&off, doll, 1.02f, 1.06f, -0.92f, -0.90f);
    assert(ui_scrolls(&off, MAIN, 0.239f, 1.081f, -1, -0.48f));
}

int main(void) {
    check_pause_pane();
    assert(map_fake_table());
    check_size("1920x1080", "16:9", 1);
    check_size("1280x800", "16:9", 1);
    check_size("3440x1440", "16:9", 2560.0f / 3440);
    check_size("5120x1440", "16:9", 0.5f);
    check_size("5120x1440", "unknown", 0.5f);
    check_size("7680x2160", "full", 1);
    check_size("9000x1080", "16:9", 1);
    check_size("3440x1440", "21:9", (21.0f * 1440) / (9.0f * 3440));
    check_size("5120x1440", "21:9", (21.0f * 1440) / (9.0f * 5120));
    check_size("3440x1440", "1", 2560.0f / 3440);   // the old spellings
    check_size("3440x1440", "0", 1);
    check_golden();

    // XCX_RES_BUFFER decouples scratch dimensions from docked display dimensions.
    // 4K output + 1080p buffers adds 5 * (0x01fe0000 - 0x00870000) = 117.19 MiB -> 128 MiB aligned.
    // 1080p output + 4K buffers adds (0x35cb1000 - 0x1188d000) = 580.14 MiB -> 592 MiB aligned.
    reset("3840x2160");
    resbuf_cfg = "1920x1080";
    assert(res_heap_extra_bytes() == (128ull << 20));
    reset("1920x1080");
    resbuf_cfg = "3840x2160";
    assert(res_heap_extra_bytes() == (592ull << 20));
    res_init();
    assert(patch_state[SET_RTPOOL] == 1 && patch_state[SET_RESBUF] == 1 && patch_state[SET_RTGUARD] == 1);

    // Oversized XCX_OUTPUT_RES without XCX_RES_BUFFER falls back cleanly to the largest fitting same-aspect size.
    reset("7680x4320");
    uint64_t extra_8k = res_heap_extra_bytes();
    assert(R.clamped && R.ow < 7680 && R.oh < 4320 && !(R.ow & 1u) && !(R.oh & 1u) && R.ui_fit == 1.0f);
    assert(extra_8k > 0 && GPU_ROOT_BASE + extra_8k < GPU_ROOT_LIMIT);
    assert(llabs((long long)R.ow * 4320 - (long long)R.oh * 7680) * 100 <= (long long)R.oh * 7680);
    res_init();
    uint32_t written[4] = {0};
    memcpy(written, (const void *)(uintptr_t)TABLE, sizeof written);
    assert(written[0] == R.ow && written[1] == R.oh && saw_clamp_log);
    reset("7680x2160");
    uint64_t extra_dw = res_heap_extra_bytes();
    assert(R.clamped && R.ow < 7680 && R.oh < 2160 && !(R.ow & 1u) && !(R.oh & 1u) && R.ui_fit == 0.5f);
    assert(extra_dw > 0 && GPU_ROOT_BASE + extra_dw < GPU_ROOT_LIMIT);
    assert(llabs((long long)R.ow * 2160 - (long long)R.oh * 7680) * 100 <= (long long)R.oh * 7680);
    res_init();
    memcpy(written, (const void *)(uintptr_t)TABLE, sizeof written);
    assert(written[0] == R.ow && written[1] == R.oh);
    // Explicit XCX_RES_BUFFER that overflows still stops in res_init().
    reset("7680x4320");
    resbuf_cfg = "7680x4320";
    assert(res_heap_extra_bytes() == 0);
    assert(expect_fatal(call_res_init) == 1);
    // res_output_fits() reflects active XCX_RES_BUFFER and caches repeated checks.
    reset("7680x2160");
    assert(!res_output_fits(7680, 2160) && !res_output_fits(7680, 2160));
    reset("7680x2160");
    resbuf_cfg = "1920x1080";
    assert(res_output_fits(7680, 2160) && res_output_fits(7680, 2160));
    // With XCX_RT_POOL=0, res_output_fits() only allows sizes needing no pool growth.
    reset("1920x1080");
    rtpool_cfg = "0";
    assert(res_output_fits(1920, 1080) && !res_output_fits(2560, 1440) && !res_output_fits(2560, 1440));

    // Explicit XCX_APP_POOL is reflected in res_output_fits() and defers fatal until res_init().
    reset("2560x1440");
    res_pool_check(0xcd500000ull + (192ull << 20), 0xcd500000ull);
    assert(res_output_fits(2560, 1440));
    res_pool_check(0xcd500000ull, 0xcd500000ull);
    assert(!res_output_fits(2560, 1440) && !res_output_fits(2560, 1440));
    assert(expect_fatal(call_res_init) == 1);
    assert(strstr(last_fatal, "whole pool") != NULL);
    // Invalid XCX_APP_POOL (e.g. negative string) defers fatal until res_init().
    reset("1920x1080");
    res_pool_bad("-1");
    assert(expect_fatal(call_res_init) == 1);
    assert(strstr(last_fatal, "invalid XCX_APP_POOL=-1") != NULL);

    // 1080p keeps rtpool off and arms rtguard with a populated callback slot.
    reset("1920x1080");
    res_init();
    uint64_t oom_slot = 0;
    memcpy(&oom_slot, fake_page + 0x158, sizeof oom_slot);
    assert(patch_state[SET_RTPOOL] == 0 && patch_state[SET_RTGUARD] == 1 && oom_slot != 0);

    // 1440p populates +0x150 (root 727 MiB) and +0x154 (0xa4 578 MiB) before enabling rtpool.
    reset("2560x1440");
    res_init();
    uint32_t root = 0, rt = 0;
    memcpy(&root, fake_page + 0x150, sizeof root);
    memcpy(&rt, fake_page + 0x154, sizeof rt);
    assert(patch_state[SET_RTPOOL] == 1 && root == 0x2d700000u && rt == 0x24200000u && patch_state[SET_RTGUARD] == 1);

    // Table mismatch leaves resbuf, rtpool, and rtguard disabled.
    reset("2560x1440");
    resbuf_cfg = "1920x1080";
    table_ok = 0;
    res_init();
    assert(!patch_state[SET_RESBUF] && !patch_state[SET_RTPOOL] && !patch_state[SET_RTGUARD]);

    // Failed table protect switches rtpool back off when XCX_RES_BUFFER is unset.
    reset("2560x1440");
    protect_ok = 0;
    res_init();
    assert(!patch_state[SET_RTPOOL] && patch_state[SET_RTGUARD] == 1);

    // Explicit opt-outs keep the sets disabled.
    reset("2560x1440");
    rtpool_cfg = "0";
    assert(res_heap_extra_bytes() == 0);
    res_init();
    assert(!patch_state[SET_RTPOOL]);
    reset("1920x1080");
    rtguard_cfg = "0";
    res_init();
    assert(!patch_state[SET_RTGUARD]);

    // OOM guard ignores other heaps and aborts clearly on the 0xa4 RT heap.
    reset("2560x1440");
    res_init();
    assert(reg_oom_fn != NULL);
    Cpu other = {0};
    other.x[1] = 0x9999u;
    reg_oom_fn(&other);
    assert(expect_fatal(call_oom_match) == 1);
    return 0;
}
