// Adapted from MacNativeGames games/totk/runtime/loader.c (lines 456-477) and services.c (lines 219-235) @ b75be8cf
// (MIT, Copyright (c) 2026 MacNativeGames contributors) and LAS Recomp runtime/main.c (lines 16-35, 141-159) @
// da35b83 (MIT, Copyright (c) 2026 Peiikai).
// The boot driver: the guest main thread runs the game's own nn::init::Start
// with three host callbacks, the second of which runs DT_INIT of main, subsdk0 and sdk; Start then calls nnMain.
// --boot ends at the first nvnBootstrapLoader call (main+0x953264 -> returns to main+0x953268), logs the run
// statistics and exits 0.
// With --seconds S the run continues past that call; rt_frame_presented ends it once the world clock passed S.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "achievements.h"
#include "avatar_beard.h"
#include "avatar_beard_fit.h"
#include "avatar_hair.h"
#include "creator_fit.h"
#include "cfg.h"
#include "cheats.h"
#include "dev_state.h"
#include "state_log.h"
#include "dev_warp.h"
#include "freeze_count.h"
#include "fs.h"
#include "romfs_mods.h"
#include "builtin_mods.h"
#include "mod_carry.h"
#include "avatar_beard_icons.h"
#include "collect_sheets.h"
#include "gfx.h"
#include "minimap_tiles.h"
#include "feats_tutorial.h"
#include "folder_text.h"
#include "tutorials.h"
#include "game_watch.h"
#include "mod_archive.h"
#include "mod_boot.h"
#include "mod_events.h"
#include "mod_rules.h"
#include "mod_menu.h"
#include "mod_state.h"
#include "nvn_api.h"
#include "test_hooks.h"
#include "vk.h"
#include "vk_upscale.h"
#include "platform/platform.h"

#define SYM_INIT_START "_ZN2nn4init5StartEmmPFvvES2_S2_"
// XCX DE 2.0.0: first nvnBootstrapLoader call returns to main+0x953268 (the call is at +0x953264).
#define NVN_RET 0x953268ull
#define CTOR_DONE 2                      // a module's constructor flag after its DT_INIT ran the init_array

// XCX DE 2.0.0 init_array sizes (DT_INIT_ARRAYSZ of its modules).
typedef struct { const char *name; uint64_t entries; } InitCount;
static const InitCount inits_xcx[] = {{"main", 1998}, {"subsdk0", 45}, {"sdk", 87}};

static volatile int32_t inits_done;
uint64_t rt_guest_start_ns;

static const RtLoaded *module_named(const char *name) {
    for (int i = 0; i < ldr_count(); i++)
        if (!strcmp(ldr_module(i)->name, name)) return ldr_module(i);
    rt_fatal("boot: module %s is not loaded", name);
}

static uint32_t ctor_state(const RtLoaded *m) { return LD32(m->ctor_flag); }

static const char *caller(const Cpu *c, char *buf, int n) { return ldr_describe(c->x[30] - 4, buf, n); }

// main.npdm META: the main thread's priority (+0xE), core (+0xF) and stack size (+0x1C). kernel.c builds the main
// thread with these values; a different npdm means a different game build.
static void check_npdm(void) {
    size_t n;
    uint8_t *npdm = ldr_read_verified(rt_config()->exefs, "main.npdm", &n);
    if (n < 0x80 || memcmp(npdm, "META", 4)) rt_fatal("boot: main.npdm has no META header");
    uint32_t stack;
    memcpy(&stack, npdm + 0x1C, 4);
    int prio = npdm[0xE], core = npdm[0xF];
    free(npdm);
    if (prio != 44 || core != 0 || stack != 0x100000)
        rt_fatal("boot: main.npdm asks for priority %d, core %d, stack %#x; kernel.c builds 44, 0, 0x100000", prio,
                 core, stack);
}

// ---- the three callbacks of nn::init::Start (rtld's job on hardware)
static void cb_loader_ready(Cpu *c) {
    (void)c;
    rt_log("boot: rtld callback: modules linked");
}

// DT_INIT registers the module with musl (__nnmusl_init_dso) and runs its init_array; the constructor flag reads 2
// afterwards (MacNativeGames loader.c:458-462).
static void cb_module_inits(Cpu *c) {
    if (plat_cas32(&inits_done, 0, 0)) rt_fatal("boot: module constructors requested twice");
    for (unsigned k = 0; k < sizeof inits_xcx / sizeof *inits_xcx; k++) {
        const RtLoaded *m = module_named(inits_xcx[k].name);
        uint64_t entries = m->init_array_size / 8;
        if (!m->init) rt_fatal("boot: %s has no DT_INIT", m->name);
        rt_log("boot: ENTER %s DT_INIT (%llu init_array entries)", m->name, (unsigned long long)entries);
        rt_call(c, m->init, 0);
        uint32_t state = ctor_state(m);
        rt_logf("boot: DT_INIT %s state=%u (%llu)\n", m->name, state, (unsigned long long)entries);
        if (state != CTOR_DONE) rt_fatal("boot: %s DT_INIT left its constructor flag at %u, not 2", m->name, state);
        if (entries != inits_xcx[k].entries)
            rt_fatal("boot: %s has %llu init_array entries, this game version has %llu", m->name, (unsigned long long)entries,
                     (unsigned long long)inits_xcx[k].entries);
    }
    plat_xchg32(&inits_done, 1);
}

static void cb_module_finis(Cpu *c) {
    char lr[128];
    rt_fatal("boot: the game asked for module finalizers (from %s): the guest exited", caller(c, lr, sizeof lr));
}

// ---- boot events (host.h)
static void stats_line(void) {
    RtStats s = rt_stats();
    rt_logf("boot: passed (%llu SVCs, %llu threads, %llu host calls)\n", (unsigned long long)s.svcs,
           (unsigned long long)s.threads, (unsigned long long)s.host_calls);
}

void rt_boot_event(const char *what, Cpu *c, const char *detail) {
    char at[128];
    const RtLoaded *main_mod = module_named("main");
    uint64_t ret = c->x[30];
    caller(c, at, sizeof at);
    if (!strcmp(what, "nvn")) {
        if (ret != main_mod->base + NVN_RET)
            rt_fatal("boot: first NVN call %s(\"%s\") from %s, expected main+%#llx", "nvnBootstrapLoader", detail, at,
                     (unsigned long long)NVN_RET);
        rt_logf("boot: first NVN call nvnBootstrapLoader(\"%s\") from main+%#llx\n", detail,
               (unsigned long long)(ret - main_mod->base));
        if (rt_config()->seconds) return;   // --seconds: the run goes on into the world
        if (rt_trace & RT_TRACE_HOSTCALL) hostfn_report();
        stats_line();
        fflush(stdout);
        fflush(stderr);
        plat_exit(0);   // other guest threads are still running; nothing of theirs needs an orderly end
    }
    rt_fatal("boot: unknown boot event %s (%s) from %s", what, detail ? detail : "", at);
}

// ---- --seconds S
// A PNG with stored (uncompressed) deflate blocks: no compression library, and the shot is only read by tools.
// rt_write_png (declared in vk.h) is shared with the XCX_DUMP frame dump (vk_dump.c).
static uint32_t crc32_update(uint32_t crc, const uint8_t *p, size_t n) {
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    for (size_t i = 0; i < n; i++) crc = table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return crc;
}

static void png_chunk(FILE *f, const char *type, const uint8_t *data, uint32_t n) {
    uint8_t hdr[8] = {(uint8_t)(n >> 24), (uint8_t)(n >> 16), (uint8_t)(n >> 8), (uint8_t)n};
    memcpy(hdr + 4, type, 4);
    uint32_t crc = crc32_update(crc32_update(~0u, hdr + 4, 4), data, n) ^ ~0u;
    uint8_t tail[4] = {(uint8_t)(crc >> 24), (uint8_t)(crc >> 16), (uint8_t)(crc >> 8), (uint8_t)crc};
    fwrite(hdr, 1, 8, f);
    if (n) fwrite(data, 1, n, f);
    fwrite(tail, 1, 4, f);
}

// 1 written, 0 the file could not be written, -1 out of memory.
static int write_png(const char *path, const uint8_t *rgba, uint32_t w, uint32_t h) {
    uint64_t row = 1 + 4ull * w, raw_n = row * h;
    uint8_t *raw = malloc(raw_n);
    if (!raw) return -1;
    for (uint32_t y = 0; y < h; y++) {
        raw[y * row] = 0;   // filter: none
        memcpy(raw + y * row + 1, rgba + 4ull * w * y, 4ull * w);
    }
    uint64_t blocks = (raw_n + 65534) / 65535;
    uint8_t *z = malloc(2 + raw_n + 5 * blocks + 4);
    if (!z) {
        free(raw);
        return -1;
    }
    uint64_t zn = 0;
    z[zn++] = 0x78, z[zn++] = 0x01;
    uint32_t a = 1, b = 0;
    for (uint64_t off = 0; off < raw_n; off += 65535) {
        uint32_t k = raw_n - off > 65535 ? 65535 : (uint32_t)(raw_n - off);
        z[zn++] = off + k >= raw_n;
        z[zn++] = (uint8_t)k, z[zn++] = (uint8_t)(k >> 8), z[zn++] = (uint8_t)~k, z[zn++] = (uint8_t)(~k >> 8);
        memcpy(z + zn, raw + off, k);
        zn += k;
        for (uint32_t i = 0; i < k; i++) a = (a + raw[off + i]) % 65521, b = (b + a) % 65521;
    }
    uint32_t ad = b << 16 | a;
    z[zn++] = (uint8_t)(ad >> 24), z[zn++] = (uint8_t)(ad >> 16), z[zn++] = (uint8_t)(ad >> 8), z[zn++] = (uint8_t)ad;
    free(raw);
    FILE *f = fopen(path, "wb");
    if (!f) {
        free(z);
        return 0;
    }
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    uint8_t ihdr[13] = {(uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w,
                        (uint8_t)(h >> 24), (uint8_t)(h >> 16), (uint8_t)(h >> 8), (uint8_t)h, 8, 6, 0, 0, 0};
    fwrite(sig, 1, 8, f);
    png_chunk(f, "IHDR", ihdr, 13);
    png_chunk(f, "IDAT", z, (uint32_t)zn);
    png_chunk(f, "IEND", NULL, 0);
    free(z);
    int ok = !ferror(f);
    return fclose(f) == 0 && ok;
}

void rt_write_png(const char *path, const uint8_t *rgba, uint32_t w, uint32_t h) {
    int r = write_png(path, rgba, w, h);
    if (r < 0) rt_fatal("boot: out of memory for the shot");
    if (!r) rt_fatal("boot: cannot write %s", path);
}

// The presented texture as a PNG. --shot stops the run on a failure; a test hook's picture (hook) only logs it, as the
// hook's own work (a saved test spot) is already done.
static void save_shot(const tex_t *t, const char *path, int hook) {
    int fmt = t->d.format;
    int bgra = fmt == NVN_FORMAT_BGRA8 || fmt == NVN_FORMAT_BGRA8_SRGB;
    if (!bgra && fmt != NVN_FORMAT_RGBA8 && fmt != NVN_FORMAT_RGBA8_SRGB) {
        if (!hook)
            rt_fatal("boot: --shot supports 8-bit RGBA and BGRA targets, the presented texture has NVN format %#x", fmt);
        rt_log("boot: no picture %s: the presented texture has NVN format %#x (8-bit RGBA and BGRA only)", path, fmt);
        return;
    }
    uint32_t w = t->d.width, h = t->d.height;
    uint8_t *px = malloc(4ull * w * h);
    if (!px) {
        if (!hook) rt_fatal("boot: out of memory for the shot");
        rt_log("boot: no picture %s: out of memory", path);
        return;
    }
    view_t view;
    memset(&view, 0, sizeof view);
    NVNcopyRegion r = {.width = (int)w, .height = (int)h, .depth = 1};
    if (gfx_replay_async()) gfx_backend()->finish();   // the presented frame may still be queued for the replay
    gfx_backend()->read_texels(t, &view, &r, px, 4ull * w, 4ull * w * h);
    if (bgra)
        for (uint64_t i = 0; i < 4ull * w * h; i += 4) {
            uint8_t x = px[i];
            px[i] = px[i + 2];
            px[i + 2] = x;
        }
    int ok = 1;
    if (hook) ok = write_png(path, px, w, h) > 0;
    else rt_write_png(path, px, w, h);
    free(px);
    if (ok) rt_logf("boot: shot %s (%ux%u)\n", path, w, h);
    else rt_log("boot: no picture %s: the file could not be written", path);
}

// XCX_SHOTS=lo-hi:step [XCX_SHOTS_DIR=dir]: every step-th present in [lo, hi] saved as <dir>/f<n>.png (n the
// present), box-filtered to 480x270; XCX_SHOTS=w<lo>-<hi>:<step> takes them by world-clock seconds instead, the first
// present at or after each step (full size with XCX_SHOTS_FULL=1), for finding short glitches. Pipeline builds stay asynchronous, so the
// pictures show what a player sees.
static void series_shot(const tex_t *t, uint64_t n) {
    static int parsed;
    static unsigned long long lo, hi, step, next;
    static const char *dir;
    static int full, world;
    if (!parsed) {
        full = cfg_get("XCX_SHOTS_FULL") != NULL;
        const char *e = cfg_get("XCX_SHOTS");
        double wl, wh, ws;
        if (e && e[0] == 'w' && sscanf(e + 1, "%lf-%lf:%lf", &wl, &wh, &ws) == 3 && ws > 0)   // world-clock seconds
            world = 1, lo = (unsigned long long)(wl * 1e6), hi = (unsigned long long)(wh * 1e6),
            step = (unsigned long long)(ws * 1e6), next = lo;
        else if (!e || sscanf(e, "%llu-%llu:%llu", &lo, &hi, &step) != 3 || !step) hi = 0;
        dir = cfg_get("XCX_SHOTS_DIR") ? cfg_get("XCX_SHOTS_DIR") : ".";
        if (hi) plat_file_mkdir_p(dir);
        parsed = 1;
    }
    if (world) {   // the first present at or after each step of the world clock
        int64_t w = frame_step_world_us();
        if (w < 0 || (unsigned long long)w < next || next > hi) return;
        while (next <= (unsigned long long)w) next += step;
    } else if (n < lo || n > hi || (n - lo) % step) {
        return;
    }
    int fmt = t->d.format;
    int bgra = fmt == NVN_FORMAT_BGRA8 || fmt == NVN_FORMAT_BGRA8_SRGB;
    if (!bgra && fmt != NVN_FORMAT_RGBA8 && fmt != NVN_FORMAT_RGBA8_SRGB) return;
    uint32_t w = t->d.width, h = t->d.height, ow = full ? w : 480, oh = full ? h : 270;
    uint8_t *px = malloc(4ull * w * h), *out = malloc(4ull * ow * oh);
    if (!px || !out) rt_fatal("boot: out of memory for a XCX_SHOTS frame");
    view_t view;
    memset(&view, 0, sizeof view);
    NVNcopyRegion r = {.width = (int)w, .height = (int)h, .depth = 1};
    if (gfx_replay_async()) gfx_backend()->finish();   // the presented frame may still be queued for the replay
    gfx_backend()->read_texels(t, &view, &r, px, 4ull * w, 4ull * w * h);
    for (uint32_t y = 0; y < oh; y++)
        for (uint32_t x = 0; x < ow; x++) {
            uint32_t x0 = x * w / ow, x1 = (x + 1) * w / ow, y0 = y * h / oh, y1 = (y + 1) * h / oh;
            if (x1 <= x0) x1 = x0 + 1;
            if (y1 <= y0) y1 = y0 + 1;
            uint32_t sum[4] = {0}, k = 0;
            for (uint32_t sy = y0; sy < y1; sy++)
                for (uint32_t sx = x0; sx < x1; sx++, k++)
                    for (int c = 0; c < 4; c++) sum[c] += px[4ull * (sy * (uint64_t)w + sx) + (uint32_t)c];
            uint8_t *o = out + 4ull * (y * ow + x);
            for (int c = 0; c < 4; c++) o[c] = (uint8_t)(sum[bgra && c != 3 ? 2 - c : c] / k);
            o[3] = 255;
        }
    char path[PLAT_PATH_MAX];
    snprintf(path, sizeof path, "%s/f%05llu.png", dir, (unsigned long long)n);
    rt_write_png(path, out, ow, oh);
    free(out);
    free(px);
}

// XCX_HANG_DUMP=<seconds>: when no frame was presented for that long, kern_hang_dump logs every guest thread's wait
// and call chain, once per stall. Started by the first present, so loading before it does not count.
// XCX_STATE_DUMP=<seconds>: the same dump three times, that long after the first present and 0.3 s apart, stall or
// not (what the threads wait for in a frame that runs slow).
static volatile int64_t g_last_present_ms;

static void state_watch(void *arg) {
    plat_sleep_ms((uint32_t)(uintptr_t)arg * 1000);
    for (int i = 0; i < 3; i++) {
        rt_log("state dump %d", i);
        kern_hang_dump();
        plat_sleep_ms(300);
    }
}

static void hang_watch(void *arg) {
    int64_t limit = (int64_t)(uintptr_t)arg * 1000, dumped = 0;
    for (;;) {
        plat_sleep_ms(1000);
        int64_t last = plat_cas64(&g_last_present_ms, 0, 0), now = (int64_t)plat_now_ms();
        if (now - last < limit || last == dumped) continue;
        dumped = last;
        rt_log("hang: no frame presented for %lld s", (long long)((now - last) / 1000));
        kern_hang_dump();
    }
}

// XCX_FREEZE_REPORT=<seconds> (default 15, 0 off): when no frame has been presented for that long while the window is
// visible and in focus, main.c rt_freeze_report writes crash.txt of kind freeze (every guest thread's wait and place,
// the host threads' stacks, the log's last lines) and leaves the game running; when frames come back it adds how long
// the freeze lasted. Once per run; a later freeze only gets a line there and in the run marker (rt_freeze_again). A player who waits that long before opening Task Manager (which takes the focus)
// then still has a report. Out of focus or minimized the count starts over: a game in the background may well not
// present. Costs nothing per frame: it reads the present time hang_note_present keeps anyway.
// A wait for the player is not a freeze either: while the host's text entry (swkbd_sdl.c, swkbd_win.c text_entry_run)
// waits on a guest thread, the game presents nothing of its own, and the entry is in the game's own window or process,
// so it keeps the focus. rt_freeze_watch_hold counts such waits; while one is open the count starts over, as out of
// focus.
static volatile int32_t g_freeze_test;   // the crash test's freeze (crash_test): counted out of focus too
static volatile int32_t g_freeze_hold;   // waits for the player now open (rt_freeze_watch_hold)

void rt_freeze_watch_hold(int on) {
    if (on) plat_inc32(&g_freeze_hold);
    else plat_dec32(&g_freeze_hold);
}

static void freeze_watch(void *arg) {
    const int64_t limit = (int64_t)(uintptr_t)arg * 1000;
    FreezeCount c = {.seen = plat_cas64(&g_last_present_ms, 0, 0)};
    int64_t prev = (int64_t)plat_now_ms();
    for (int times = 0;;) {
        plat_sleep_ms(1000);
        const int64_t last = plat_cas64(&g_last_present_ms, 0, 0), now = (int64_t)plat_now_ms(), step = now - prev;
        prev = now;
        const int waits = !g_freeze_test && (!gfx_window_focused() || gfx_window_minimized() || g_freeze_hold > 0);
        const int is = freeze_look(&c, last, step, waits, limit);
        const unsigned secs = (unsigned)(c.stalled / 1000);   // the time counted: visible and in focus
        if (is == FREEZE_ENDED) rt_freeze_recovered((unsigned)((last - c.frozen_at) / 1000));
        else if (is == FREEZE_BEGAN && !times++) rt_freeze_report(secs);
        else if (is == FREEZE_BEGAN) rt_freeze_again(secs);
    }
}

// ---- a start that hangs before its first frame, where the watch above doesn't run yet: the run marker says so, and when the run is ended
// like that, the next start asks whether to run without mods (mod_boot.h). Each part of the start has a time of its own: starting the mods is
// a matter of milliseconds, the rest of seconds (under a minute on a busy PC with nothing in the disk cache).
#define START_MODS_MS 15000
#define START_PART_MS 60000
static volatile int32_t g_start_at;

void rt_start_at(int phase) { plat_xchg32(&g_start_at, phase); }

static void start_watch(void *arg) {
    (void)arg;
    FreezeCount c = {.seen = START_MODS};
    int64_t prev = (int64_t)plat_now_ms();
    while (!plat_cas64(&g_last_present_ms, 0, 0)) {
        plat_sleep_ms(500);
        const int64_t now = (int64_t)plat_now_ms(), at = plat_cas32(&g_start_at, 0, 0);
        const int is = freeze_look(&c, at, now - prev, at == START_SHADERS || gfx_window_minimized(), at == START_MODS ? START_MODS_MS : START_PART_MS);
        prev = now;
        if (is == FREEZE_NOTHING) continue;
        if (is == FREEZE_BEGAN) rt_log("start: no frame yet, and nothing moved for %d s (part %d of the start)", (int)(c.stalled / 1000), (int)at);
        rt_start_stopped(is == FREEZE_BEGAN);
    }
    if (c.frozen) rt_start_stopped(0);
}

void rt_start_watch(void) {
    rt_start_at(START_MODS);
    if (!plat_thread_spawn(start_watch, NULL, "start watch", PLAT_STACK_MIN)) rt_log("start: its watch could not start");
}

static void hang_note_present(void) {
    static volatile int32_t started;
    plat_xchg64(&g_last_present_ms, (int64_t)plat_now_ms());
    if (started || plat_xchg32(&started, 1)) return;
    const char *e = cfg_get("XCX_HANG_DUMP");
    long s = e ? strtol(e, NULL, 10) : 0;
    if (s > 0) plat_thread_detach(plat_thread_new(hang_watch, (void *)(uintptr_t)s, "hang_watch"));
    e = cfg_get("XCX_STATE_DUMP");
    s = e ? strtol(e, NULL, 10) : 0;
    if (s > 0) plat_thread_detach(plat_thread_new(state_watch, (void *)(uintptr_t)s, "state_watch"));
    s = cfg_int("XCX_FREEZE_REPORT");
    if (s > 120) s = 120;   // the settings row's range: past it clamps, as the menu shows it
    if (s > 0) plat_thread_detach(plat_thread_new(freeze_watch, (void *)(uintptr_t)s, "freeze_watch"));
}

// XCX_CRASH_TEST=<frame>[:<kind>]: a debugging hook that crashes on purpose at that present, on the guest thread that
// presents, to check the crash report (main.c crash_handler, rt_crash_fatal) and crash.txt. Kinds: write (default; a
// write to address 0x10 in this executable), null (a call through a null pointer, rip 0), foreign (strlen in the C
// runtime library reads address 8: a fault in another module, as in a driver), abort, fatal (rt_fatal), freeze (no
// present for 25 s: the freeze report, counted out of focus too, then its "recovered" line), failfast (the process ends
// the way Windows ends a corrupted one, plat_fail_fast: no report now, the "ended without a report" one at the next
// start), hang (no present ever again: a freeze that lasts, counted out of focus too), kill (the process ends as when another program ends it, plat_kill_self: no report now or at the next start,
// only a log line there).
static size_t (*volatile crash_test_strlen)(const char *) = strlen;
static void (*volatile crash_test_null)(void);

static void crash_test(uint64_t n) {
    static uint64_t at = UINT64_MAX;
    static const char *kind;
    if (at == UINT64_MAX) {
        const char *e = cfg_get("XCX_CRASH_TEST");
        at = e ? strtoull(e, NULL, 10) : 0;
        kind = e && strchr(e, ':') ? strchr(e, ':') + 1 : "write";
        if (at) rt_log("crash test: a %s crash at present %llu", kind, (unsigned long long)at);
    }
    if (!at || n != at) return;
    if (!strcmp(kind, "null")) crash_test_null();
    else if (!strcmp(kind, "foreign")) rt_log("crash test: %zu", crash_test_strlen((const char *)(uintptr_t)8));
    else if (!strcmp(kind, "abort")) abort();
    else if (!strcmp(kind, "fatal")) rt_fatal("crash test: rt_fatal at present %llu", (unsigned long long)n);
    else if (!strcmp(kind, "freeze")) {
        plat_xchg32(&g_freeze_test, 1);
        rt_log("crash test: no present for 25 s");
        plat_sleep_ms(25000);
    } else if (!strcmp(kind, "hang")) {
        plat_xchg32(&g_freeze_test, 1);
        rt_log("crash test: no present any more");
        for (;;) plat_sleep_ms(1000);
    } else if (!strcmp(kind, "failfast")) {
        rt_log("crash test: fail-fast at present %llu", (unsigned long long)n);
        plat_fail_fast();
    } else if (!strcmp(kind, "kill")) {
        rt_log("crash test: ended as by another program at present %llu", (unsigned long long)n);
        plat_kill_self();
    }
    else *(volatile int *)(uintptr_t)0x10 = 1;
}

// A --seconds run ends at the first present after the world clock (game time since the first present,
// frame_step_world_us) passed S seconds, so a run covers the same game time at any frame rate; any other frame is
// counted by the back end only. A test plan that ended (test_hooks_frame) ends the run the same way.
void rt_frame_presented(const tex_t *t, uint64_t n) {
    const RtConfig *cfg = rt_config();
    rt_aniso_update();
    hang_note_present();
    crash_test(n);
    series_shot(t, n);
    rt_grass_update();
    rt_objlod_update();
    rt_crowd_update();
    rt_day_length_update();
    rt_dawn_dusk_update();
    rt_water_clock();
    rt_battle_results_update();
    rt_battle_spoils_update();
    rt_battle_music_update();
    rt_field_update();   // the field's HUD, while a mod's toast or a feat's card waits (runtime/game_field.c)
    game_watch_update();   // fast travels, wipes, zone moves, New LA, while a mod listens (runtime/game_watch.c)
    rt_feats_update();   // the Feats records and their notices (runtime/feats.c)
    mod_state_update();   // a save the game loaded: its mods' state (runtime/mod_state.c)
    collect_box_update();   // the mods' collectibles in the item box (runtime/collect_box.c)
    folder_texts_poll();   // the mods' texts after a change of language (runtime/folder_text.c)
    mod_rules_update();   // the enabled mods' rules, read again when the mods change (runtime/mod_rules.c)
    mod_events_update();   // save.loaded, zone.entered and the mods' toasts (runtime/mod_events.c)
    avatar_beard_present();   // the creator closed: its Mustache and Beard picks to their file (runtime/avatar_beard.c)
    avatar_hair_present();   // the hairs around that need a fit, and the kept copies of the player (runtime/avatar_hair.c)
    avatar_beard_fit_present();   // the player's own values of a mustache and a beard on the avatar's head (runtime/avatar_beard_fit.c)
    creator_fit_present();   // the player's own hairstyle values to their file (runtime/creator_fit.c)
    int quit = 0;
    if (TEST_HOOKS_ON()) {
        quit = test_hooks_frame(n);   // a test plan that ended asks the run to end here
        char *pic = test_hooks_take_shot();   // a hook's picture of this frame (a saved test spot's)
        if (pic) save_shot(t, pic, 1);
        free(pic);
    }
    int64_t w = cfg->seconds ? frame_step_world_us() : -1;
    if (!quit && (w < 0 || (double)w < cfg->seconds * 1e6)) return;
    if (cfg->shot) save_shot(t, cfg->shot, 0);
    GfxStats g = gfx_stats();
    rt_logf("boot: frames %llu presented (nvn calls %llu, distinct %llu, unimplemented %llu, validation errors %llu, "
           "shader failures %llu, draws skipped %llu)\n", (unsigned long long)g.frames,
           (unsigned long long)g.nvn_calls, (unsigned long long)g.nvn_distinct, (unsigned long long)g.unimplemented,
           (unsigned long long)g.validation_errors, (unsigned long long)g.shader_failures,
           (unsigned long long)g.draws_skipped);
    stats_line();
    fflush(stdout);
    fflush(stderr);
    fs_save_flush();
    avatar_beard_flush();
    creator_fit_flush();
    if (TEST_HOOKS_ON()) save_meta_flush();   // XCX_SAVE_META: the dumps still being written
    vk_pipeline_save();   // no-op without the Vulkan back end
    prof_write();
    playtime_save();
    fflush(stderr);
    plat_exit(0);
}

// ---- steps 9-14
static uint64_t cb_addr[3];

static void guest_main(Cpu *c) {
    uint32_t handle = kern_main_thread(&c);
    uint64_t start = ldr_symbol(SYM_INIT_START);
    if (!start) rt_fatal("boot: %s is not exported", SYM_INIT_START);
    char d[128];
    rt_log("boot: ENTER nn::init::Start at %s, main thread %#x", ldr_describe(start, d, sizeof d), handle);
    // nn::init::Start(main thread handle, arguments region, loader_ready, module_inits, module_finis)
    rt_call(c, start, 5, (uint64_t)handle, (uint64_t)0, cb_addr[0], cb_addr[1], cb_addr[2]);
    rt_fatal("boot: nn::init::Start returned");
}

static void prewarm_main(void *arg) {
    (void)arg;
    vk_pipeline_prewarm();
    gfx_shader_prepare_start();   // its own thread: the guest does not wait for it
    const char *prep = getenv("XCX_TEST_PREPARE_SHADERS");   // Task 2.3 test hook; Task 2.6 builds the preparation
    if (prep && !strcmp(prep, "1")) {
        int cpus = (int)plat_cpu_count();
        gfx_shader_prepare_recorded(cpus, cpus / 2 > 16 ? 16 : cpus / 2 < 1 ? 1 : cpus / 2);
    }
    return;
}

void rt_boot(void) {
    check_npdm();
    vk_upscale_enable();   // the prewarm thread can be the first to create the Vulkan device
    if (!rt_config()->shot) vk_pipeline_async_enable();   // a --shot image must not depend on build timing
    gfx_shader_cache_clear_at_start();   // the menu's "Clear shader cache", before the prewarm reads any of it
    // Shaders and pipelines recorded in earlier runs are made ready while the modules load; the guest waits for them.
    PlatThread *warm = plat_thread_new(prewarm_main, NULL, "prewarm");
    ldr_load(rt_config()->exefs);
    rt_patches_init();
    rt_dawn_dusk_init();
    if (!mod_boot_without_mods()) builtin_mods_install();   // the mods that come with the build into the mods folder, before any game-file mod is read
    if (!mod_boot_without_mods()) mod_carry_run();   // features that became mods: their old xcx.ini settings, once, before any mod is read (runtime/mod_carry.c)
    sim_online_init();   // host functions on the patch page before the seal below; the Online mode applied (sim_online.c)
    rt_aniso_init();
    frame_step_init();
    res_init();
    rt_grass_init();
    rt_crowd_init();
    if (TEST_HOOKS_ON()) {   // after rt_patches_init: the weather set
        test_weather_init();
        test_time_init();
        test_world_probe_init();   // the camera, the party leader, warp, jump, spots, turn
        test_draw_init();          // what a draw is: XCX_DRAW_HIDE, XCX_DRAW_CALLERS, the plan's framedump
        test_traces_init();        // plan lines fnrec and watch
        test_dev_grant_init();     // XCX_DEV_GRANT
        test_fight_lab_init();     // the plan line "lab": HP, TP, arts, buffs, an enemy's place, a fight started over
        test_save_meta_init();     // XCX_SAVE_META
        test_game_menu_init();     // the game's main menu: what it shows and where the cursor is
        test_perf_init();          // the perf stepper, plan lines "perf" and "perfstep"
        test_avatar_init();        // plan lines "face", "facialhair", "hair" and "modify"
        mod_archive_probe_init();  // plan line "archive"
    }
    voice_lang_init();
    folder_texts_start();   // the language the game's own words are in for this run (runtime/folder_text.c)
    feats_tutorial_init();   // the Feats' tutorial, before the game lists its tips (runtime/feats_tutorial.c)
    tutorials_init();   // tutorials of our features in the game's tip window (runtime/tutorials.c)
    minimap_tiles_init();   // the minimap's and map screen's grids and tiles for mods' tiles (runtime/minimap_tiles.c)
    romfs_mods_claim_also(collect_sheets_claims);   // the Collectopedia's picture sheets (runtime/collect_sheets.c)
    if (avatar_beard_hooks_built()) romfs_mods_claim_also(avatar_beard_icons_claims);   // the creator's style pictures
    cheats_start();
    achievements_start();
    mod_capabilities_builtin();   // the build's own capabilities (runtime/mod_state.c)
    // game events and actions for Lua mods: the 2.0.0 game, the build with the frame hook (docs/mod-logic.md)
    mod_capability_set("game-events", dev_warp_available());
    mod_capability_set("chest-events", dev_warp_available());   // chest.dropped and a defeat's "own", newer than the rest
    mod_capability_set("mod-tutorials", dev_warp_available());   // a mod's "tutorial" and what opens it (mod_tutorials.c)
    // rules in a mod.json's "logic" (runtime/mod_rules.c): they run on the same events
    mod_capability_set("mod-rules", dev_warp_available());
    // the questions the game asks mods ("tables" and "answers" in "logic", host.answer.set)
    mod_rules_capabilities(dev_warp_available());
    // "menu": a mod's page in the game's menu, in a build with the menu's hooks (docs/mod-screens.md)
    mod_capability_set("mod-screens", rt_mod_menu_capable());
    // the runtime's feature for every hairstyle in the character creator, in a build with its hooks (docs/character-creator.md)
    mod_capability_set(AVATAR_HAIR_FEATURE, avatar_beard_hooks_built());
    // and the one for Mustache and Beard styles (docs/character-creator-beards.md)
    mod_capability_set(AVATAR_BEARD_FEATURE, avatar_beard_hooks_built());
    // the capabilities registered so far (mod_capability_set), for XCX Setup's Mods window (mods/capabilities.txt)
    mod_capabilities_publish();
    if (TEST_HOOKS_ON()) { void cat_dump_start(void); cat_dump_start(); }   // XCX_CATALOG_DUMP, after the capabilities: mods need them
    dev_state_start();
    state_log_start();
    dev_warp_start();
    cb_addr[0] = hostfn_register("<rtld loader_ready>", cb_loader_ready);
    cb_addr[1] = hostfn_register("<rtld module_inits>", cb_module_inits);
    cb_addr[2] = hostfn_register("<rtld module_finis>", cb_module_finis);
    hostfn_seal();
    uint64_t held = plat_now_ms();
    rt_start_at(START_SHADERS);
    if (warm) plat_thread_join(warm);
    else vk_pipeline_prewarm();
    held = plat_now_ms() - held;
    rt_start_at(START_GAME);
    rt_log("boot: guest starts %llu ms after process start (%llu ms of it waiting for the prewarm)",
           (unsigned long long)(plat_process_uptime_ns() / 1000000), (unsigned long long)held);
    rt_guest_start_ns = kern_now_ns();
    kern_run_on_guest_main(guest_main);
    rt_fatal("boot: the guest main thread ended");
}
