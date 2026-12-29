// The library side of runtime/wasm_mod.h: wasm2c's C, after wasm_check.c's step pass, with what it needs, as one file.
#ifdef _WIN32
#define _WIN32_WINNT 0x0A00
#else
#define _GNU_SOURCE
#endif
#include "wasm-rt.h"
#include "wasm_mod.h"
#ifdef _WIN32
#include "guard_win.inc"
#include <windows.h>
#define EXPORT __declspec(dllexport)
static void stack_limits(uintptr_t *low, uintptr_t *high) {
    ULONG_PTR l, h;
    GetCurrentThreadStackLimits(&l, &h);
    *low = l, *high = h;
}
#else
#include "guard_linux.inc"
#include <pthread.h>
#define EXPORT __attribute__((visibility("default")))
// Asked once a thread: glibc allocates for the answer, and reads /proc for the first thread.
static void stack_limits(uintptr_t *low, uintptr_t *high) {
    static _Thread_local uintptr_t l, h;
    if (__builtin_expect(!h, 0)) {
        pthread_attr_t a;
        void *base = NULL;
        size_t size = 0;
        if (!pthread_getattr_np(pthread_self(), &a)) pthread_attr_getstack(&a, &base, &size), pthread_attr_destroy(&a);
        l = (uintptr_t)base, h = l + size;   // both 0 after a failure: no address is inside, so the call is refused
    }
    *low = l, *high = h;
}
#endif
#include <stddef.h>
#include <string.h>
enum { STACK = 64 << 10, SPARE = 64 << 10 /* the game answers the mod's calls on this stack */, CALL_COST = 32 };
// The counters lie right in front of the instance, which every function wasm2c writes has as `instance`: a thread-local or global
// lookup at each step would cost more than the step.
typedef struct {
    int64_t steps_left;
    char *stack_floor;
} Limits;
_Static_assert(sizeof(Limits) == 16, "in front of the instance without a gap");
#define LIMITS ((Limits *)(void *)instance - 1)
__attribute__((noreturn, cold, noinline)) static void stop(int code);
void wasm_rt_trap(wasm_rt_trap_t code) { stop((int)code); }
void wasm_rt_init(void) {}
bool wasm_rt_is_initialized(void) { return true; }
#define MOD_STEP(n) do { if (__builtin_expect((LIMITS->steps_left -= (n)) < 0, 0)) stop(WASM_MOD_OUT_OF_STEPS); } while (0)
#define MOD_STEP_N(n) do { if (__builtin_expect((LIMITS->steps_left -= 1 + ((uint64_t)(n) >> 6)) < 0, 0)) stop(WASM_MOD_OUT_OF_STEPS); } while (0)
#define MOD_ENTER() do { if (__builtin_expect((char *)__builtin_frame_address(0) < LIMITS->stack_floor, 0)) stop(WASM_RT_TRAP_EXHAUSTION); } while (0)
struct w2c_host;
#include MOD_C

typedef struct {
    _Alignas(16) Limits lim;
    w2c_mod inst;
    uint32_t steps_given;
    int side, live, was;   // was: inst holds memory to free
    void *save[2];
    // the script's
    const uint32_t *fields;
    WasmModAnswer answer;
    void *mod;
    // any side's
    WasmKeepAnswer keep;
    void *keeper;
    // the drawing's
    uint32_t ms, stay, len;
    const WasmModFeed *feed;
    const uint8_t *state;
    WasmBox at;
    int has_box, nshapes, missing;
    char missed[65];
    WasmShape shapes[WASM_MOD_SHAPES];
} Side;
#ifdef MOD_SCREEN   // what a page gives in a frame; only its side uses it
static struct {
    WasmPageMeasure measure;
    void *user;
    int n, close;
    uint32_t text_n, a, b;
    char text[WASM_PAGE_TEXT];
    WasmPageShape shapes[WASM_PAGE_SHAPES];
} page;
#endif
_Static_assert(offsetof(Side, inst) == sizeof(Limits), "the counters lie in front of the instance");
static Side sides[WASM_MOD_SIDES];
static _Thread_local Side *now;   // the side this thread is in: a trap says only its reason
static const uint32_t no_fields[WASM_FIELDS];
static void stop(int code) { guard_trap(now->save, code); }

static void cost(Side *s, uint64_t size) {
    if ((s->lim.steps_left -= CALL_COST + (int64_t)size) < 0) stop(WASM_MOD_OUT_OF_STEPS);
}
static void only(const Side *s, int side) {
    if (s->side != side) stop(WASM_MOD_WRONG_PLACE);
}
static uint8_t *bytes(Side *s, u32 p, u32 n) {
    if ((uint64_t)p + n > s->inst.w2c_memory.size) stop(WASM_MOD_BAD_POINTER);
    return s->inst.w2c_memory.data + p;
}

// ---- What a mod may ask for: tools/data/mod_calls.json. The game's pointer is the side. The text is the mod's own memory, which nothing
// else writes while the game reads it.
static u32 ask(Side *s, uint32_t what, u32 p, u32 n, u32 a, u32 b, u32 c) {
    only(s, WASM_MOD_SCRIPT), cost(s, n);
    const WasmModAsk k = {.what = what, .text = (const char *)bytes(s, p, n), .len = n, .a = a, .b = b, .c = c};
    uint32_t out = 0;
    if (!s->answer || !s->answer(s->mod, &k, &out)) stop(WASM_MOD_REFUSED);
    return out;
}
// A value or setting by its name, from what the game fed the draw.
static u32 named(Side *s, u32 p, u32 n, const char *names, size_t size, const uint32_t *v, uint32_t count) {
    cost(s, n);
    const uint8_t *name = bytes(s, p, n);
    if (n < size)
        for (uint32_t i = 0; i < count; i++, names += size)
            if (!memcmp(names, name, n) && !names[n]) return v[i];
    const uint32_t keep = n < sizeof s->missed ? n : (uint32_t)sizeof s->missed - 1;
    for (uint32_t i = 0; i < keep; i++) s->missed[i] = name[i] > ' ' && name[i] < 0x7f ? (char)name[i] : '?';   // it goes to the log
    s->missed[keep] = 0, s->missing = 1;
    return 0;
}
// A page's shape with its text, which is kept whole; one that does not fit in the frame stops the page.
static const char *add_page(Side *s, WasmPageShape k, u32 p, u32 n) {
    only(s, WASM_MOD_SCREEN), cost(s, n);
    const uint8_t *from = bytes(s, p, n);
#ifdef MOD_SCREEN
    if (page.n == WASM_PAGE_SHAPES || n > WASM_PAGE_TEXT - page.text_n) stop(WASM_MOD_TOO_MANY_SHAPES);
    k.at = page.text_n, k.len = n;
    char *to = memcpy(page.text + page.text_n, from, n);
    page.text_n += n, page.shapes[page.n++] = k;
    return to;
#else
    return (void)k, (const char *)from;
#endif
}
static f32 measured(Side *s, int what, const char *text, u32 n, f32 size, f32 w, f32 line) {
#ifdef MOD_SCREEN
    s->lim.steps_left -= 4 * (int64_t)n;   // the game looks at each letter
    return page.measure ? page.measure(page.user, what, text, n, size, w, line) : 0;
#else
    return (void)s, (void)what, (void)text, (void)n, (void)size, (void)w, (void)line, 0.0f;
#endif
}
static void add_shape(Side *s, const WasmShape *k, u32 p, u32 n) {
    if (s->side == WASM_MOD_SCREEN) {
        WasmPageShape to = {.what = k->what, .style = k->style, .color = k->color, .line = k->line};
        memcpy(to.v, k->v, sizeof to.v);
        add_page(s, to, p, n);
        return;
    }
    only(s, WASM_MOD_DRAWS), cost(s, n);
    const uint8_t *from = bytes(s, p, n);
    if (s->nshapes == WASM_MOD_SHAPES) stop(WASM_MOD_TOO_MANY_SHAPES);
    WasmShape *to = &s->shapes[s->nshapes++];
    memcpy(to, k, offsetof(WasmShape, len));
    to->len = n;
    memcpy(to->text, from, n < WASM_MOD_TEXT ? n : WASM_MOD_TEXT);
}
// What the mod keeps and shares, from any side. size: the bytes that change hands.
static u32 keep(Side *s, WasmKeepAsk k, u32 p, u32 n, u32 size) {
    cost(s, (uint64_t)n + (size >> 6));
    k.side = (uint32_t)s->side, k.name = (const char *)bytes(s, p, n), k.len = n;
    uint32_t out = k.what == WASM_ASK_STORE_GET ? k.value : 0;
    if (s->keep) s->keep(s->keeper, &k, &out);
    return out;
}
#define H struct w2c_host *h
#define S ((Side *)(void *)h)
void w2c_host_log(H, u32 p, u32 n) { ask(S, WASM_ASK_LOG, p, n, 0, 0, 0); }
u32 w2c_host_has(H, u32 p, u32 n) { return ask(S, WASM_ASK_HAS, p, n, 0, 0, 0); }
u32 w2c_host_limit(H, u32 p, u32 n) { return ask(S, WASM_ASK_LIMIT, p, n, 0, 0, 0); }
u32 w2c_host_event_get(H, u32 field) { return only(S, WASM_MOD_SCRIPT), cost(S, 0), field < WASM_FIELDS ? S->fields[field] : 0; }
u32 w2c_host_flag(H, u32 p, u32 n) { return ask(S, WASM_ASK_FLAG, p, n, 0, 0, 0); }
u32 w2c_host_value(H, u32 p, u32 n) {
    if (S->side == WASM_MOD_SCRIPT) return ask(S, WASM_ASK_VALUE, p, n, 0, 0, 0);
    return named(S, p, n, (const char *)S->feed->value_names, sizeof *S->feed->value_names, S->feed->values, S->feed->nvalues);
}
u32 w2c_host_setting(H, u32 p, u32 n) {
    if (S->side == WASM_MOD_SCRIPT) return ask(S, WASM_ASK_SETTING, p, n, 0, 0, 0);
    return named(S, p, n, (const char *)S->feed->setting_names, sizeof *S->feed->setting_names, S->feed->settings, S->feed->nsettings);
}
u32 w2c_host_action_flag(H, u32 p, u32 n, u32 v) { return ask(S, WASM_ASK_SET_FLAG, p, n, v, 0, 0); }
u32 w2c_host_action_give(H, u32 type, u32 id, u32 count) { return ask(S, WASM_ASK_GIVE, 0, 0, type, id, count); }
u32 w2c_host_action_toast(H, u32 p, u32 n) { return ask(S, WASM_ASK_TOAST, p, n, 0, 0, 0); }
u32 w2c_host_action_tutorial(H) { return ask(S, WASM_ASK_TUTORIAL, 0, 0, 0, 0, 0); }
void w2c_host_show(H, u32 p, u32 n) {
    if (n > WASM_MOD_STATE) stop(WASM_MOD_SHOWS_TOO_MUCH);
    ask(S, WASM_ASK_SHOW, p, n, 0, 0, 0);
}
u32 w2c_host_now(H) { return S->side == WASM_MOD_SCREEN ? (void)0 : only(S, WASM_MOD_DRAWS), cost(S, 0), S->ms; }
u32 w2c_host_target(H) { return only(S, WASM_MOD_DRAWS), cost(S, 0), S->feed->target; }
u32 w2c_host_state(H, u32 p, u32 cap) {   // the bytes written: never more than cap
    only(S, WASM_MOD_DRAWS), cost(S, S->len);
    const uint32_t n = S->len < cap ? S->len : cap;
    memcpy(bytes(S, p, n), S->state, n);
    return n;
}
void w2c_host_box(H, u32 anchor, f32 w, f32 height) { only(S, WASM_MOD_DRAWS), cost(S, 0), S->at = (WasmBox){anchor, w, height}, S->has_box = 1; }
void w2c_host_panel(H, u32 style, f32 x, f32 y, f32 w, f32 height, f32 slant) {
    add_shape(S, &(WasmShape){.what = WASM_SHAPE_PANEL, .style = style, .v = {x, y, w, height, slant}}, 0, 0);
}
void w2c_host_quad(H, f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, f32 x3, f32 y3, u32 fill, u32 line, f32 width, u32 flags) {
    add_shape(S, &(WasmShape){.what = WASM_SHAPE_QUAD, .style = flags, .color = fill, .line = line, .v = {x0, y0, x1, y1, x2, y2, x3, y3, width}}, 0, 0);
}
void w2c_host_text(H, u32 p, u32 n, f32 x, f32 y, f32 size, f32 angle, u32 color, u32 flags) {
    add_shape(S, &(WasmShape){.what = WASM_SHAPE_TEXT, .style = flags, .color = color, .v = {x, y, size, angle}}, p, n);
}
void w2c_host_bar(H, f32 x, f32 y, f32 w, f32 height, f32 share, u32 color) {
    add_shape(S, &(WasmShape){.what = WASM_SHAPE_BAR, .color = color, .v = {x, y, w, height, share}}, 0, 0);
}
// The page's own
void w2c_host_rect(H, f32 x, f32 y, f32 w, f32 height, u32 fill, u32 line, f32 width) {
    add_page(S, (WasmPageShape){.what = WASM_PAGE_RECT, .color = fill, .line = line, .v = {x, y, w, height, width}}, 0, 0);
}
void w2c_host_line(H, f32 x0, f32 y0, f32 x1, f32 y1, u32 color, f32 width) {
    add_page(S, (WasmPageShape){.what = WASM_PAGE_LINE, .color = color, .v = {x0, y0, x1, y1, width}}, 0, 0);
}
void w2c_host_circle(H, f32 x, f32 y, f32 radius, u32 fill, u32 line, f32 width) {
    add_page(S, (WasmPageShape){.what = WASM_PAGE_CIRCLE, .color = fill, .line = line, .v = {x, y, radius, width}}, 0, 0);
}
void w2c_host_clip(H, f32 x, f32 y, f32 w, f32 height) { add_page(S, (WasmPageShape){.what = WASM_PAGE_CLIP, .v = {x, y, w, height}}, 0, 0); }
void w2c_host_piece(H, u32 which, u32 p, u32 n, f32 x, f32 y, f32 w, f32 height) {
    add_page(S, (WasmPageShape){.what = WASM_PAGE_PIECE, .style = which, .v = {x, y, w, height}}, p, n);
}
f32 w2c_host_text_fit(H, u32 p, u32 n, f32 x, f32 y, f32 size, f32 w, u32 color, u32 flags) {
    const char *text = add_page(S, (WasmPageShape){.what = WASM_PAGE_FIT, .style = flags, .color = color, .v = {x, y, size, w}}, p, n);
    const f32 took = measured(S, WASM_MEASURE_WIDTH, text, n, size, 0, 0);
    return took < w ? took : w;
}
f32 w2c_host_para(H, u32 p, u32 n, f32 x, f32 y, f32 size, f32 w, f32 line, u32 color) {
    const char *text = color & 255 ? add_page(S, (WasmPageShape){.what = WASM_PAGE_PARA, .color = color, .v = {x, y, size, w, line}}, p, n)
                                   : (only(S, WASM_MOD_SCREEN), cost(S, n), (const char *)bytes(S, p, n));
    return measured(S, WASM_MEASURE_PARA, text, n, size, w, line);
}
f32 w2c_host_text_width(H, u32 p, u32 n, f32 size) {
    only(S, WASM_MOD_SCREEN), cost(S, n);
    return measured(S, WASM_MEASURE_WIDTH, (const char *)bytes(S, p, n), n, size, 0, 0);
}
void w2c_host_crumb(H, u32 p, u32 n) { add_page(S, (WasmPageShape){.what = WASM_PAGE_CRUMB}, p, n); }
void w2c_host_hint(H, u32 button, u32 p, u32 n) { add_page(S, (WasmPageShape){.what = WASM_PAGE_HINT, .style = button}, p, n); }
void w2c_host_note(H, u32 p, u32 n) { add_page(S, (WasmPageShape){.what = WASM_PAGE_NOTE}, p, n); }
void w2c_host_screen_close(H) {
    only(S, WASM_MOD_SCREEN), cost(S, 0);
#ifdef MOD_SCREEN
    page.close = 1;
#endif
}
static void not_in_draw(const Side *s) {
    if (s->side == WASM_MOD_DRAWS) stop(WASM_MOD_WRONG_PLACE);
}
u32 w2c_host_store_get(H, u32 p, u32 n, u32 none) { return not_in_draw(S), keep(S, (WasmKeepAsk){.what = WASM_ASK_STORE_GET, .value = none}, p, n, 0); }
u32 w2c_host_store_set(H, u32 p, u32 n, u32 v) { return not_in_draw(S), keep(S, (WasmKeepAsk){.what = WASM_ASK_STORE_SET, .value = v}, p, n, 0); }
u32 w2c_host_share(H, u32 p, u32 n, u32 from, u32 size) {
    return keep(S, (WasmKeepAsk){.what = WASM_ASK_SHARE, .from = bytes(S, from, size), .n = size}, p, n, size);
}
u32 w2c_host_shared(H, u32 p, u32 n, u32 to, u32 cap) {   // the bytes written: never more than cap
    const u32 room = cap < WASM_KEEP_BYTES ? cap : WASM_KEEP_BYTES;
    return keep(S, (WasmKeepAsk){.what = WASM_ASK_SHARED, .to = bytes(S, to, room), .n = room}, p, n, room);
}
#undef S
#undef H

// ---- The calls into the mod
__attribute__((noinline)) static int guarded(Side *s, void (*fn)(void), uint32_t steps) {
    uintptr_t low, high;
    char *here = __builtin_frame_address(0);
    s->has_box = s->nshapes = s->missing = 0;
    s->lim.steps_left = s->steps_given = steps;
    stack_limits(&low, &high);
    if ((uintptr_t)here < low || (uintptr_t)here > high || (uintptr_t)here - low < STACK + SPARE) return WASM_MOD_NO_STACK;   // nothing of the mod ran
    s->lim.stack_floor = here - STACK;
    now = s;
    const int code = guard_call(fn, s->save);
    if (__builtin_expect(code != 0, 0)) s->live = s->has_box = s->nshapes = 0;
    return code;
}
#ifdef MOD_IMPORTS   // wasm2c leaves the host out for a module that asks for nothing
static void run_start(void) { wasm2c_mod_instantiate(&now->inst, (struct w2c_host *)(void *)now); }
#else
static void run_start(void) { wasm2c_mod_instantiate(&now->inst); }
#endif
// handlers.h, from wasm_build.c: MOD_HANDLERS is X(on_enemy_defeated) for each handler the module has, MOD_DRAWS is there when it has a draw.
#define X(name) static void run_##name(void) { w2c_mod_##name(&now->inst); }
MOD_HANDLERS
#undef X
#define X(name) run_##name,
static void (*const runs[])(void) = {MOD_HANDLERS NULL};
#undef X
#define X(name) #name,
static const char *const handlers[] = {MOD_HANDLERS NULL};
#undef X

static void host(WasmModAnswer answer, void *mod) { sides[WASM_MOD_SCRIPT].answer = answer, sides[WASM_MOD_SCRIPT].mod = mod; }
static void keep_host(int side, WasmKeepAnswer answer, void *mod) { sides[side].keep = answer, sides[side].keeper = mod; }
static void end(int side) {
    Side *s = &sides[side];
    if (s->was) wasm2c_mod_free(&s->inst);
    memset(&s->inst, 0, sizeof s->inst), s->was = s->live = 0;
}
static int start(int side, uint32_t steps) {
    static const WasmModFeed nothing;
    Side *s = &sides[side];
    end(side);
    s->side = side, s->was = 1, s->fields = no_fields, s->feed = &nothing, s->len = 0;
    const int code = guarded(s, run_start, steps);
    if (code) return code;
    s->live = 1;
    return 0;
}
static int call(int handler, const uint32_t fields[WASM_FIELDS], uint32_t steps) {
    Side *s = &sides[WASM_MOD_SCRIPT];
    if (!s->live) return WASM_MOD_NOT_LIVE;
    s->fields = fields ? fields : no_fields;
    const int code = guarded(s, runs[handler], steps);
    s->fields = no_fields;
    return code;
}
static uint32_t steps_used(int side) { return (uint32_t)(sides[side].steps_given - sides[side].lim.steps_left); }
static uint32_t memory(int side) { return sides[side].live ? (uint32_t)sides[side].inst.w2c_memory.size : 0; }
#ifdef MOD_SCREEN
static void run_open(void) { w2c_mod_screen_open(&now->inst); }
static void run_input(void) { w2c_mod_screen_input(&now->inst, page.a, page.b); }
static void run_page(void) { w2c_mod_screen_draw(&now->inst, now->ms); }
static int screen(int what, uint32_t a, uint32_t b, const WasmModFeed *feed, uint32_t steps, WasmPage *out) {
    static void (*const run[])(void) = {[WASM_SCREEN_OPEN] = run_open, [WASM_SCREEN_INPUT] = run_input, [WASM_SCREEN_DRAW] = run_page};
    Side *s = &sides[WASM_MOD_SCREEN];
    page.n = page.close = 0, page.text_n = 0, page.a = a, page.b = b;
    if (what != WASM_SCREEN_INPUT) s->ms = a;   // the presses come with the clock of the frame before
    int code = WASM_MOD_NOT_LIVE;
    if (s->live) s->feed = feed, code = guarded(s, run[what], steps);
    if (code) page.n = 0;
    *out = (WasmPage){page.shapes, page.text, page.n, page.close};
    return code;
}
static void screen_host(WasmPageMeasure measure, void *user) { page.measure = measure, page.user = user; }
#else
#define screen NULL
#define screen_host NULL
#endif
#ifdef MOD_DRAWS
static void run_draw(void) { now->stay = w2c_mod_draw(&now->inst, now->ms); }
static int draw(uint32_t ms, const WasmModFeed *feed, const uint8_t *state, uint32_t len, uint32_t steps, int *stay) {
    Side *s = &sides[WASM_MOD_DRAWS];
    *stay = 0;
    if (!s->live) return WASM_MOD_NOT_LIVE;
    s->ms = ms, s->feed = feed, s->state = state, s->len = len;
    const int code = guarded(s, run_draw, steps);
    if (!code) *stay = s->stay != 0;
    return code;
}
static int shapes(const WasmBox **box, const WasmShape **out) {
    const Side *s = &sides[WASM_MOD_DRAWS];
    *box = s->has_box ? &s->at : NULL, *out = s->shapes;
    return s->nshapes;
}
#else
#define draw NULL
#define shapes NULL
#endif
static const char *missed(int side) { return sides[side].missing ? sides[side].missed : NULL; }
EXPORT const WasmModApi *wasm_mod_api(void) {
    static const WasmModApi api = {WASM_MOD_ABI, sizeof api, handlers, host, start, call, steps_used, memory, end, draw, shapes, missed, screen, screen_host, keep_host};
    return &api;
}
// WABT ends the program when the PC has no memory for the module, or goes on without looking: here the call ends.
#include <stdlib.h>
static void *zeroed(size_t n, size_t size) {
    void *p = calloc(n, size);
    if (!p && n) stop(WASM_MOD_NO_MEMORY);
    return p;
}
#define abort() stop(WASM_MOD_NO_MEMORY)
#define calloc zeroed
#include "wasm-rt-mem-impl.c"
#define WASM_RT_TABLE_OPS_FUNCREF
#include "wasm-rt-impl-tableops.inc"
