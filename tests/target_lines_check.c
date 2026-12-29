// runtime/battle_actors.c, target_lines.c and plan_challenge.c on a fake game memory, for tests/target_lines_test.py: the actor
// registry's walk, handles with their serials (on foot and the second block), the leader on foot and in a Skell, which
// arcs each value of the setting gives, fighters that join, fall or change target between two walks, the body part the
// player goes for, a fight's morale, soul voices and button challenges, a test plan's answers to them, and the arcs' shape and motion (runtime/target_arcs.c). No game files.
#include <stdarg.h>
#include <stdio.h>
#include "../runtime/battle_actors.c"
#include "../runtime/mod_switch.c"
#include "../runtime/mod_carry_rows.c"
#include "../runtime/target_lines.c"
#include "../runtime/target_arcs.c"
#include "../runtime/plan_challenge.c"

static int fails, checks;
#define WANT(cond, ...)                                                                                               \
    do {                                                                                                              \
        checks++;                                                                                                     \
        if (!(cond)) fails++, printf("FAIL line %d: ", __LINE__), printf(__VA_ARGS__), puts("");                      \
    } while (0)

// ---- the fake memory: one heap block; the module's few words are answered by address
enum {
    HEAP_SIZE = 0x200000, TABLE = 0x1000, REG = 0x60000, PARTY_OBJ = 0x61000, GROUP0 = 0x62000, NODES = 0x70000,
    ACTORS = 0x100000, BODIES = 0x180000, PARTS = 0x1c0000, OD_TABLE = 0x1f0000,
    SOUL = 0x1f1000, INPUT = 0x1f3000, SCREENS = 0x80000, RINGS = 0x1f4000,   // SCREENS + 0x94d80 lies in an actor no test makes
};
#define HEAP 0x400000000ull
static uint8_t heap[HEAP_SIZE];
static uint32_t event_state;
static int reads, movie, no_slots;
static int no_table;   // the handle table cannot be read
static int no_input;   // nor the input object
static int no_soul;    // no soul voices' object yet
static uint64_t now = 1000000000ull;
static unsigned version;
static const char *setting = "off";
const char rt_game_name[] = "2.0.0";

static void w64(uint32_t o, uint64_t v) { memcpy(heap + o, &v, 8); }
static void w32(uint32_t o, uint32_t v) { memcpy(heap + o, &v, 4); }

int plat_mem_read(uint64_t a, void *out, size_t n) {
    reads++;
    uint64_t v = 0;
    if (a == MAIN + REGISTRY_GOT) v = HEAP + REG;
    else if (a == MAIN + HANDLES_GOT) v = HEAP + TABLE;
    else if (a == MAIN + PARTY_GOT) v = HEAP + PARTY_OBJ;
    else if (a == MAIN + 0x1fefaf4) v = event_state;
    else if (a == MAIN + OVERDRIVE) v = HEAP + OD_TABLE;
    else if (a == MAIN + SOUL_GOT || a == MAIN + INPUT_GOT || a == MAIN + SCREENS_GOT) v = a + 0x100000;   // a variable's address
    else if (a == MAIN + SOUL_GOT + 0x100000) v = no_soul ? 0 : HEAP + SOUL;
    else if (a == MAIN + INPUT_GOT + 0x100000) v = HEAP + INPUT;
    else if (a == MAIN + SCREENS_GOT + 0x100000) v = HEAP + SCREENS;
    else {
        if (no_slots && a == HEAP + PARTY_OBJ + 0xc && n > 4) return 0;
        if (no_input && a >= HEAP + INPUT && a < HEAP + RINGS) return 0;
        if (no_table && a >= HEAP + TABLE && a < HEAP + REG) return 0;
        if (a < HEAP || a - HEAP > HEAP_SIZE || n > HEAP_SIZE - (a - HEAP)) return 0;
        memcpy(out, heap + (a - HEAP), n);
        return 1;
    }
    memcpy(out, &v, n);
    return 1;
}
uint64_t plat_now_ns(void) { return now; }
int movie_playing(void) { return movie; }
// the mod's folder and its switch, as mod_switch.c asks for them: "off", or on with this choice. env: the environment's
static const char *env_word, *kept = "all";
static int pages_read;
int cfg_from_env(const char *name) { return !strcmp(name, "XCX_TARGET_LINES") && env_word; }
const char *cfg_get(const char *name) { return cfg_from_env(name) ? env_word : NULL; }
int mod_state_feature(const char *feature, char *owner, size_t cap) {
    (void)owner, (void)cap;
    return !strcmp(feature, "target-lines") && strcmp(setting, "off");
}
uint32_t mod_state_features_version(void) { return version; }
uint32_t mod_data_pages_version(void) { return version; }
int mod_data_page_value(const char *folder, const char *field, int *type, int *value, char *option, size_t cap) {
    pages_read++;
    if (strcmp(folder, "target-lines") || strcmp(field, "arcs") || !kept) return 0;
    return *type = MOD_ENUM, *value = 0, snprintf(option, cap, "%s", kept), 1;
}
static char logged[4000];   // the test plan's lines since it was emptied
void rt_log(const char *fmt, ...) {
    const size_t at = strlen(logged);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(logged + at, sizeof logged - at, fmt, ap);
    va_end(ap);
    strncat(logged, "\n", sizeof logged - strlen(logged) - 1);
}
static int no_pad, b_down, b_presses;   // the fake pad's B
int input_fake_pad_button(int bit, int down) {
    if (bit != B_B || no_pad) return 0;
    b_presses += down && !b_down, b_down = down;
    return 1;
}

// ---- actors: index i lives at ACTORS + i * 0x400; block: the handle table's second block (bit 31 set)
typedef struct { uint32_t h, at; } Who;
static uint32_t nact, nnode;
static uint32_t entry_of(uint32_t h) {
    return h & 0x80000000u ? TABLE + 0x1a028 + ((h >> 19) & 0xfff) * 0x18 : TABLE + (h >> 19) * 0x18;
}
static Who actor(int group, int block, float x) {
    const uint32_t i = ++nact, serial = 0x100 + i, h = (block ? 0x80000000u : 0) | i << 19 | serial;
    const uint32_t at = ACTORS + i * 0x400, node = NODES + ++nnode * 0x20;
    const uint32_t head = NODES - 0x1000 + (uint32_t)group * 0x20;
    w64(entry_of(h) + 0x10, HEAP + at), w32(entry_of(h) + 0x20, serial);
    const float p[3] = {x, 1, 2};
    memcpy(heap + at + 0x50, p, sizeof p);
    const uint32_t grp = GROUP0 + (uint32_t)group * 0x100;
    if (!*(uint64_t *)(heap + REG + 0x70 + 8 * group)) {
        w64(REG + 0x70 + 8 * (uint32_t)group, HEAP + grp), w32(grp + 0x84, 1u << group), w64(grp + 0x20, HEAP + head);
        w64(head, HEAP + head);   // empty: the sentinel names itself
    }
    uint64_t first;
    memcpy(&first, heap + head, 8);
    w64(node, first), w32(node + 0x10, h), w64(head, HEAP + node);
    return (Who){h, at};
}
// its model part and the two points of its body: the middle, height over the feet, and the top, 4 m over the middle
static void body(Who a, float height) {
    const uint32_t m = BODIES + (a.at - ACTORS);
    float p[3];
    memcpy(p, heap + a.at + 0x50, sizeof p), p[1] += height;
    w64(a.at + 0xa0, HEAP + m), w64(m + 0x1f0, HEAP + m + 0x200), memcpy(heap + m + 0x250, p, sizeof p);
    p[1] += 4, memcpy(heap + m + 0x230, p, sizeof p);
}
// its body parts: n records, each 1 m over the one before and part way to the side
static uint32_t parts(Who a, uint32_t n) {
    const uint32_t o = PARTS, rec = PARTS + 0x1000;
    w64(a.at + 0x208, HEAP + o), w32(o + 8, a.h), w64(o + 0xd0, HEAP + rec), w32(o + 0xd8, n);
    for (uint32_t i = 0; i < n; i++) {
        const float p[3] = {10.5f + (float)i, 3 + (float)i, 2};
        w32(rec + i * 0x4f0 + 0x20, 7 + i), memcpy(heap + rec + i * 0x4f0 + 0x4e0, p, sizeof p);
    }
    return rec;
}
static void goes_for(Who a, uint32_t part) { w32(a.at + 0x2a8, part); }
static void fights(Who a, int on) { heap[a.at + 0xb6] = on ? 0x20 : 0; }
static void target(Who a, uint32_t h) { w32(a.at + 0x138, h); }
static void drive(Who a, int foot) {
    heap[PARTY_OBJ + 0x16] = (uint8_t)foot, w32(PARTY_OBJ + (foot ? 0xc : 0x10), a.h);
}
static void set(const char *v) {
    setting = v, version++;
    if (strcmp(v, "off")) kept = v;
}

static RtTargetLine L[64];
// the arcs a frame later, and after the next walk
static int arcs(void) {   // as each frame asks (vk_lines.c)
    now += 16000000;
    return rt_target_lines_live() ? rt_target_lines(rt_target_lines_mode(), L, 64) : 0;
}
static int arcs_walk(void) { return now += 300000000, arcs(); }
static int kinds(int n, int kind) {
    int c = 0;
    for (int i = 0; i < n; i++) c += L[i].kind == kind;
    return c;
}

// ---- the shape (target_arcs.c): a camera at the origin looking down -z, 90 degrees high, over a 1280 x 720 picture
static const float CAM[24] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.5625f, 0, 0, 0, 0, -1, 0, 0, 0, 0, -1, -0.1f};
static TargetArcVertex V[TARGET_ARCS_VERTICES];
static const float *cam = CAM;
static int drawn_at(uint64_t t, const RtTargetLine *l, int n) { return target_arcs(l, n, cam, 1280, 720, t, V); }
static RtTargetLine line_to(int kind, uint32_t from, uint32_t to, float x0, float x1) {
    return (RtTargetLine){{x0, 0, -10}, {x1, 0, -10}, -1.2f, -1.2f, kind, from, to, 0};
}
// the stroke's farthest point to the right, its widest half width and strongest opacity, of the vertices [a, b)
static float far_x(int a, int b) { float x = -1e9f; for (; a < b; a++) if (V[a].x > x) x = V[a].x; return x; }
static float widest(int a, int b) { float w = 0; for (; a < b; a++) if (V[a].half > w) w = V[a].half; return w; }
static uint32_t strongest(int a, int b) { uint32_t o = 0; for (; a < b; a++) if (V[a].rgba >> 24 > o) o = V[a].rgba >> 24; return o; }

static void shape(void) {
    const uint64_t MS = 1000000, t0 = 50000 * MS;
    RtTargetLine a = line_to(RT_TL_PARTY, 1, 2, -5, 5), b = line_to(RT_TL_ENEMY, 2, 1, 5, -5);
    const float right = 640 + 5 * 36;   // 5 m to the right at 10 m away
    WANT(drawn_at(t0 - 100 * MS, &a, 0) == 0 && !target_arcs_fading(t0 - 100 * MS), "no arcs: something to draw");
    // the draw-on: 1.2 s, behind the even pace at first, there at the end
    int n = drawn_at(t0, &a, 1);
    for (int i = 1; i <= 37; i++) n = drawn_at(t0 + (uint64_t)i * 16 * MS, &a, 1);
    const float half_way = far_x(0, n);
    WANT(half_way > 640 - 5 * 36 && half_way < 640, "half the time: the end at %.0f", half_way);
    for (int i = 38; i <= 80; i++) n = drawn_at(t0 + (uint64_t)i * 16 * MS, &a, 1);
    WANT(n == 2 * 2 * TARGET_ARC_POINTS + 2, "one whole arc: %d vertices", n);
    WANT(fabsf(far_x(0, n) - right) < 3, "drawn: the end at %.1f, not %.1f", far_x(0, n), right);
    WANT(V[0].half < 0.51f && V[n - 1].half < 0.51f && V[0].rgba >> 24 == 0 && V[n - 1].rgba >> 24 == 0, "no point at the ends");
    WANT(fabsf(widest(2 * TARGET_ARC_POINTS + 2, n) - 1) < 0.01f, "the core's half width %.2f", widest(2 * TARGET_ARC_POINTS + 2, n));
    WANT(strongest(0, n) == (uint32_t)(235 * 0.85f), "the party's strongest: %u", strongest(0, n));
    WANT((V[n - 60].rgba & 0xffffff) == (106u | 203u << 8 | 251u << 16), "the party's color %06x", V[n - 60].rgba & 0xffffff);
    int bad = 0;
    for (int i = 0; i < n; i++) bad += !isfinite(V[i].x) || !isfinite(V[i].y) || fabsf(V[i].across) < V[i].half;
    WANT(!bad, "%d bad vertices", bad);
    uint64_t t = t0 + 80 * 16 * MS;

    // a pair that attack each other: two arcs, the enemy's after the party's whatever the order they come in
    const RtTargetLine pair[2] = {b, a};
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, pair, 2);
    const int one = 2 * 2 * TARGET_ARC_POINTS + 2;
    WANT(n == 2 * one + 2, "a pair: %d vertices", n);
    WANT((V[10].rgba & 0xff) == 106 && (V[n - 60].rgba & 0xff) == 232, "the enemy's arc is not on top");
    // and they lie apart: the enemy's rises higher, seen from the side; each leans to its own right, seen along it
    const int mid = TARGET_ARC_POINTS - 1;   // a strip's middle point: the first of its two vertices
    const float up = V[mid].y - V[one + 2 + mid].y;
    WANT(up > 8 && up < 20, "the enemy's arc is %.1f px higher", up);
    WANT(V[mid].rgba >> 24 == (uint32_t)(56 * 0.85f), "the party's middle: opacity %u", V[mid].rgba >> 24);
    WANT(V[16].rgba >> 24 < V[mid].rgba >> 24, "the party's arc does not start fainter");
    {
        RtTargetLine in = a, back = b;
        in.from[0] = in.to[0] = back.from[0] = back.to[0] = 0;
        in.from[2] = back.to[2] = -14, in.to[2] = back.from[2] = -6;
        const RtTargetLine along[2] = {in, back};
        for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, along, 2);
        float left = 1e9f, right_x = -1e9f;
        for (int i = 0; i < n; i++) {
            if ((V[i].rgba & 0xff) == 106) left = fminf(left, V[i].x);
            else right_x = fmaxf(right_x, V[i].x);
        }
        const float apart = fabsf(left - 640) + fabsf(right_x - 640);
        WANT(apart > 25, "along the view the pair is %.1f px apart", apart);
        for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, pair, 2);   // back to the side
    }

    // a change of target: the end goes over, half way in the middle of the time, and the arc is not drawn on again
    a = line_to(RT_TL_PARTY, 1, 3, -5, 1);
    n = drawn_at(t += 16 * MS, &a, 1);
    WANT(fabsf(far_x(0, one) - right) < 3, "a new target: the end jumped to %.1f", far_x(0, one));
    for (int i = 0; i < 9; i++) n = drawn_at(t += 16 * MS, &a, 1);   // half of 0.3 s
    WANT(n == one && fabsf(far_x(0, n) - (640 + 3 * 36)) < 8, "half way: %d vertices, the end at %.1f", n, far_x(0, n));
    for (int i = 0; i < 11; i++) n = drawn_at(t += 16 * MS, &a, 1);
    WANT(fabsf(far_x(0, n) - (640 + 36)) < 3, "turned: the end at %.1f", far_x(0, n));

    // another body part of the same target: the end goes over in the same way
    a.to_part = 2, a.to[0] = 3;
    n = drawn_at(t += 16 * MS, &a, 1);
    WANT(fabsf(far_x(0, n) - (640 + 36)) < 3, "a new part: the end jumped to %.1f", far_x(0, n));
    for (int i = 0; i < 9; i++) n = drawn_at(t += 16 * MS, &a, 1);
    WANT(n == one && fabsf(far_x(0, n) - (640 + 2 * 36)) < 8, "half way to the part: the end at %.1f", far_x(0, n));
    for (int i = 0; i < 11; i++) n = drawn_at(t += 16 * MS, &a, 1);
    WANT(fabsf(far_x(0, n) - (640 + 3 * 36)) < 3, "at the part: the end at %.1f", far_x(0, n));

    // another target in the middle of a turn: the end goes on from where it is
    a = line_to(RT_TL_PARTY, 1, 4, -5, -1);
    for (int i = 0; i < 10; i++) n = drawn_at(t += 16 * MS, &a, 1);
    const float was = far_x(0, n);
    WANT(fabsf(was - (640 + 36)) < 8, "half way from the part: the end at %.1f", was);
    a = line_to(RT_TL_PARTY, 1, 5, -5, 3);
    n = drawn_at(t += 16 * MS, &a, 1);
    WANT(fabsf(far_x(0, n) - was) < 3, "a new target during a turn: from %.1f to %.1f", was, far_x(0, n));
    for (int i = 0; i < 20; i++) n = drawn_at(t += 16 * MS, &a, 1);
    WANT(fabsf(far_x(0, n) - (640 + 3 * 36)) < 3, "turned twice: the end at %.1f", far_x(0, n));

    // an enemy's arc turns in the same time
    RtTargetLine e = line_to(RT_TL_ENEMY, 50, 1, -5, 5);
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, &e, 1);
    e = line_to(RT_TL_ENEMY, 50, 2, -5, 1);
    for (int i = 0; i < 10; i++) n = drawn_at(t += 16 * MS, &e, 1);
    WANT(n == one && fabsf(far_x(0, n) - (640 + 3 * 36)) < 8, "an enemy half way: the end at %.1f", far_x(0, n));
    for (int i = 0; i < 11; i++) n = drawn_at(t += 16 * MS, &e, 1);
    WANT(fabsf(far_x(0, n) - (640 + 36)) < 3, "an enemy turned: the end at %.1f", far_x(0, n));

    // an attack on the player is thicker, also when it turns into one with the same target (out of a Skell)
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, &b, 1);
    b.kind = RT_TL_ON_YOU;
    for (int i = 0; i < 40; i++) n = drawn_at(t += 16 * MS, &b, 1);
    WANT(n == one && fabsf(widest(2 * TARGET_ARC_POINTS + 2, n) - 1.5f) < 0.01f, "on you: half width %.2f", widest(2 * TARGET_ARC_POINTS + 2, n));

    // a long frame: the arc goes on. A real end: it fades within 150 ms, and a new one draws on again
    n = drawn_at(t += 700 * MS, &b, 1);
    WANT(n == one && V[n - 60].rgba >> 24 == 235, "a long frame drew the arc on again");
    n = drawn_at(t += 75 * MS, &b, 0);
    WANT(n == one && target_arcs_fading(t) && strongest(0, n) > 100 && strongest(0, n) < 130, "fading: %u", strongest(0, n));
    n = drawn_at(t += 100 * MS, &b, 0);
    WANT(n == 0 && !target_arcs_fading(t), "faded: %d vertices", n);
    n = drawn_at(t += 16 * MS, &b, 1);
    WANT(strongest(0, n) == 0, "back after its end: not drawn on again");

    // a giant: the end at its chest over the picture slides down to 22% of the height, and no farther than its knees
    RtTargetLine g = line_to(RT_TL_PARTY, 88, 1, -5, 5);
    g.to[1] = 30, g.to_feet = -8;
    t += 1000 * MS, drawn_at(t, &g, 0), drawn_at(t += 16 * MS, &g, 1);
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, &g, 1);
    WANT(fabsf(V[n - 1].y - 0.22f * 720) < 3, "a giant: the end at %.1f of 720", V[n - 1].y);
    // at a body part it goes on up to the reticle, as far as 12%, and gets there without a jump
    g.to_part = 1, n = drawn_at(t += 16 * MS, &g, 1);
    WANT(fabsf(V[n - 1].y - 0.22f * 720) < 3, "a giant's part: the end jumped to %.1f of 720", V[n - 1].y);
    for (int i = 0; i < 40; i++) n = drawn_at(t += 16 * MS, &g, 1);
    WANT(fabsf(V[n - 1].y - 0.12f * 720) < 3, "a giant's part over the picture: the end at %.1f of 720", V[n - 1].y);
    g.to[1] = 7, n = drawn_at(t += 16 * MS, &g, 1);
    WANT(fabsf(V[n - 1].y - (360 - 7 * 36)) < 3, "a giant's part high in the picture: the end at %.1f", V[n - 1].y);
    g.to_part = 0, g.to[1] = 30;
    // its feet over the picture's 22% line as well: the end stops 1.2 m over them
    g.from_id = 89, g.to_feet = 8;
    t += 1000 * MS, drawn_at(t, &g, 0), drawn_at(t += 16 * MS, &g, 1);
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, &g, 1);
    WANT(fabsf(V[n - 1].y - (360 - 9.2f * 36)) < 3, "a giant up a hill: the end at %.1f, not 1.2 m over its feet", V[n - 1].y);

    // beside one with the camera looking 45 degrees up: its feet are behind the camera, its chest over the picture
    const float c45 = 0.70710678f;
    const float up45[24] = {1, 0, 0, 0, 0, c45, c45, 0, 0, -c45, c45, 0, 0.5625f, 0, 0, 0, 0, -1, 0, 0, 0, 0, -1, -0.1f};
    g = line_to(RT_TL_PARTY, 90, 1, 0, 0);
    g.from[1] = 3, g.from[2] = -3, g.from_feet = 1.8f, g.to[1] = 9, g.to[2] = -2, g.to_feet = -31.2f;
    cam = up45, t += 1000 * MS, drawn_at(t, &g, 0), drawn_at(t += 16 * MS, &g, 1);
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, &g, 1);
    WANT(n > 4 && fabsf(V[n - 1].y - 0.22f * 720) < 3, "looking up at a giant: %d vertices, the end at %.1f", n, n ? V[n - 1].y : 0);
    cam = CAM;

    // behind the camera, cut by it part way, and every arc at once
    RtTargetLine c = b;
    c.from_id = 77, c.from[2] = 5, c.to[2] = 8;
    t += 1000 * MS, drawn_at(t, &c, 0), drawn_at(t += 16 * MS, &c, 1);
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, &c, 1);
    WANT(n == 0, "behind the camera: %d vertices", n);
    c.to[2] = -8;
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, &c, 1);
    bad = 0;
    for (int i = 0; i < n; i++) bad += !isfinite(V[i].x) || !isfinite(V[i].y) || fabsf(V[i].x) > 4000 || fabsf(V[i].y) > 4000;
    WANT(n > 4 && n < one && !bad, "from behind the camera: %d vertices, %d bad", n, bad);
    static RtTargetLine many[TARGET_ARCS_MAX + 8];
    for (int i = 0; i < TARGET_ARCS_MAX + 8; i++) many[i] = line_to(RT_TL_ENEMY, 100 + (uint32_t)i, 1, -5 + 0.1f * (float)i, 5);
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, many, TARGET_ARCS_MAX + 8);
    WANT(n == TARGET_ARCS_MAX * (one + 2) - 2 && n <= TARGET_ARCS_VERTICES, "all arcs: %d of %d", n, TARGET_ARCS_VERTICES);

    // along the view: the arc comes down where it went up, and is round at its top instead of a spike
    for (int lean = 0; lean < 20; lean++) {
        RtTargetLine e = line_to(RT_TL_ON_YOU, 300 + (uint32_t)lean, 1, 0.1f * (float)(lean - 10), 0);
        e.from[2] = -18, e.to[2] = -4;
        t += 1000 * MS, drawn_at(t, &e, 0), drawn_at(t += 16 * MS, &e, 1);
        for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, &e, 1);
        float spike = 0;
        for (int i = 0; i + 1 < n; i += 2) {   // a pair: the stroke's two sides at one point
            const float reach = V[i].half + 1, x = V[i].x - V[i + 1].x, y = V[i].y - V[i + 1].y;
            const int joint = i && V[i].x == V[i - 1].x && V[i].y == V[i - 1].y;   // of two strips: no area
            if (!joint) spike = fmaxf(spike, sqrtf(x * x + y * y) / (2 * reach));
        }
        int close = 0;   // points in nearly the same place are one
        for (int i = 2; i + 3 < n; i += 2) {
            const float x0 = (V[i].x + V[i + 1].x) / 2, y0 = (V[i].y + V[i + 1].y) / 2;
            const float x1 = (V[i + 2].x + V[i + 3].x) / 2, y1 = (V[i + 2].y + V[i + 3].y) / 2, half = V[i].half;
            const float step = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
            const int plain = V[i].across == -V[i + 1].across && V[i + 2].across == -V[i + 3].across;   // no round join
            close += plain && half > 3 && step > 0.01f && step < half * 0.4f;
        }
        WANT(!close, "along the view %d: %d points closer than the stroke allows", lean, close);
        WANT(n > 40 && spike < 1.2f, "along the view %d: %d vertices, %.2f times as wide as the stroke", lean, n, spike);
    }
}

// ---- the button challenges: the flag, the ring found among the listeners, its time and result
enum { SCREEN = RINGS + 0x1000, RING = SCREEN + 0x78 };
static void wf(uint32_t o, float v) { memcpy(heap + o, &v, 4); }
static void soul(void) {
    uint32_t level = 7, cue = 7;
    float secs = 7;
    const uint32_t me = ACTORS + 0x7f000, voice = SOUL + 8 + 2 * 0x410 + 0x3c;   // an actor no test makes, third in the party
    no_soul = 1;
    WANT(!battle_morale(&level, &secs) && !battle_soul_cue(HEAP + me, &cue) && level == 7 && secs == 7 && cue == 7, "no soul voices to read");
    no_soul = 0;
    w32(SOUL + 0x10a8, 2), wf(SOUL + 0x10ac, 31.5f);
    WANT(battle_morale(&level, &secs) && level == 2 && secs == 31.5f, "morale %u for %g s", level, secs);
    w32(SOUL + 0x10a8, 0);
    WANT(battle_morale(&level, &secs) && level == 0 && secs == 0, "no morale, an old time in its place");
    w32(SOUL + 0x10a8, 4);
    WANT(!battle_morale(&level, &secs), "a level there is not");
    w32(SOUL + 0x10a8, 1), wf(SOUL + 0x10ac, NAN);
    WANT(!battle_morale(&level, &secs), "a time that is no number");
    heap[me + 0x28e] = 2, heap[voice] = 1, heap[voice + 15 * 0x28] = 15, w32(voice + 0x20, 4);
    WANT(battle_soul_cue(HEAP + me, &cue) && !cue, "voices that wait: cue %u", cue);
    w32(voice + 15 * 0x28 + 0x20, 1);
    WANT(battle_soul_cue(HEAP + me, &cue) && cue == 15 && !battle_soul_cue(0, &cue), "the voice out: cue %u", cue);
    heap[me + 0x28e] = 4;
    WANT(!battle_soul_cue(HEAP + me, &cue) && cue == 15, "a place there is not");
    heap[me + 0x28e] = 0;
}
static void challenges(void) {
    BattleChallenge c = {.left = 7};
    no_input = 1;
    WANT(!battle_challenge(&c) && c.left == 7, "the input object cannot be read");
    no_input = 0;
    WANT(battle_challenge(&c) && !c.up && !c.kind && !c.closing && c.result == -1, "no challenge yet");
    const uint32_t list = RINGS + 0x100, other = RINGS + 0x800, hub = SCREENS + 0x94d80;
    w64(list, HEAP + other + 0x1e0), w64(list + 8, HEAP + SCREEN + 0x1e0), w64(list + 16, HEAP + other + 0x1e0);
    w64(hub + 8, HEAP + list), w64(hub + 16, HEAP + list + 24), heap[INPUT + 0xb0] = 0x21;
    WANT(battle_challenge(&c) && c.up && !c.kind, "listeners without a ring");
    // it comes in: the time stands
    w64(SCREEN + 0x1d8, HEAP + RING), heap[RING + 0x118] = 1, w32(RING + 0x158, 2);
    w32(RING + 0x10c, 5), w32(RING + 0x110, 0xffffffffu), wf(RING + 0x11c, 30), wf(RING + 0x120, 1);
    WANT(battle_challenge(&c) && c.up && c.kind == CHALLENGE_SOUL && !c.closing && c.result == -1 && c.left == 30 && c.step == 1,
         "coming in: up %d kind %d closing %d", c.up, c.kind, c.closing);
    w32(RING + 0x158, 0), wf(RING + 0x11c, 9);
    WANT(battle_challenge(&c) && c.closing && c.left == 9, "closing");
    w32(RING + 0x110, 2);
    WANT(battle_challenge(&c) && c.up && !c.closing && c.result == CHALLENGE_PERFECT && c.left == 9, "its result");
    heap[INPUT + 0xb0] = 1, reads = 0;
    WANT(battle_challenge(&c) && !c.up && !c.kind && reads <= 3, "the buttons are back: %d reads", reads);
    heap[INPUT + 0xb0] = 0x21, heap[RING + 0x118] = 0;
    WANT(battle_challenge(&c) && !c.kind && c.result == -1, "a ring off the screen");
    heap[RING + 0x118] = 1, w32(RING + 0x10c, 9);
    WANT(battle_challenge(&c) && !c.kind, "a kind there is not");
    w32(RING + 0x10c, 5), wf(RING + 0x11c, NAN);
    WANT(battle_challenge(&c) && !c.kind, "a time that is no number");
    w64(SCREEN + 0x1d8, HEAP + RING + 0x10), wf(RING + 0x11c, 9);
    WANT(battle_challenge(&c) && !c.kind, "a pointer to something else");
    w64(hub + 16, ~0ull), reads = 0;
    WANT(battle_challenge(&c) && !c.kind && reads < 2000, "a list without an end: %d reads", reads);
    w64(hub + 16, HEAP + list + 24), w64(SCREEN + 0x1d8, HEAP + RING), heap[INPUT + 0xb0] = 0;
}

static int times(const char *what) {
    int n = 0;
    for (const char *p = logged; (p = strstr(p, what)); p++) n++;
    return n;
}
// ---- the test plan's challenges line: the game's side of a ring, run frame by frame
static uint64_t at_frame;
static int blink, long_at = -1, long_for, press_at;   // now and then no ring to read; the first of `long_for` long frames; the press's
static int waited;   // frames a line's Y waited, of the last challenge
static float judged_at;
// main+0x5c64c0: what a press at that time gives
static int judge(float left) {
    if (!(left >= 0 && left <= 15)) return CHALLENGE_MISS;
    return left >= 6.9f && left <= 12 ? CHALLENGE_PERFECT : CHALLENGE_GOOD;
}
// One challenge from its first frame until the buttons are back: 5 frames to come in, then a ring that loses `fall` a
// frame, `step` in a 30th of a second. As measured in the game, a B that goes down is judged two updates later, by the time
// left before that update takes its share. Its result.
static int challenge(float step, float fall, const char *no_press) {
    float left = 30;
    int result = -1, b = 0, seen = 0;
    waited = press_at = 0;
    heap[INPUT + 0xb0] = 0x20, heap[RING + 0x118] = 1, w32(RING + 0x158, 2), w32(RING + 0x110, 0xffffffffu);
    w64(SCREEN + 0x1d8, HEAP + RING), wf(RING + 0x11c, left), wf(RING + 0x120, step);
    for (int i = 0, after = 0; after < 20; i++) {
        if (i == 5) w32(RING + 0x158, 0);
        if (i > 5 && result < 0) {
            if (left < 0 || seen) result = judge(judged_at = left);
            left -= i >= long_at && i < long_at + long_for ? (long_for == 1 ? 5 : 3) * fall : fall;
            wf(RING + 0x11c, left), w32(RING + 0x110, (uint32_t)result);
        }
        after += result >= 0, seen = b;
        plan_challenge_frame(++at_frame, no_press);
        if (b_down && !b) press_at = i;
        heap[RING + 0x118] = !(blink && (i == 19 || (press_at && i == press_at)));   // next frame; also between press and result
        b = b_down;
        waited += plan_challenge_keeps(B_Y);
        WANT(!plan_challenge_keeps(B_A) && !plan_challenge_keeps(B_LEFT), "arts wait");
    }
    heap[INPUT + 0xb0] = 0, heap[RING + 0x118] = 0;
    for (int i = 0; i < 10; i++) plan_challenge_frame(++at_frame, no_press);
    WANT(!b_down && !plan_challenge_keeps(B_Y), "over: B %d", b_down);
    return result;
}
static void answers(void) {
    const Who me = {0x80000000u | 0x50u << 19 | 0x99, ACTORS + 0x7f000};
    const uint32_t part = PARTS + 0x18000;
    w64(entry_of(me.h) + 0x10, HEAP + me.at), w32(entry_of(me.h) + 0x20, 0x99), drive(me, 1);
    w64(me.at + 0x200, HEAP + part), w32(part + 0x250, 500), w32(part + 0x254, 1000), w32(part + 0x268, 3000);
    w32(SOUL + 0x10a8, 0), wf(SOUL + 0x10ac, 0);
    WANT(plan_challenge_word("off") == OFF && plan_challenge_word("perfect") == PERFECT && plan_challenge_word("Good") == -1 &&
         plan_challenge_word("") == -1 && plan_challenge_word("perfect now") == -1, "the line's words");

    logged[0] = 0, reads = 0;
    WANT(challenge(1, 0.5f, NULL) == CHALLENGE_MISS && !reads && !*logged && !waited, "no challenges line: %d reads", reads);

    // each speed of the game's table (30, 26, 22 and 18 updates), at 60 fps, at 30, faster and in between
    static const int updates[] = {30, 26, 22, 18};
    static const float share[] = {0.5f, 1, 0.25f, 0.61f};
    static const int gives[] = {[MISS] = CHALLENGE_MISS, [GOOD] = CHALLENGE_GOOD, [PERFECT] = CHALLENGE_PERFECT};
    for (int u = 0; u < 4; u++)
        for (int f = 0; f < 4; f++)
            for (int want = MISS; want <= PERFECT; want++) {
                const float step = 30.0f / (float)updates[u];
                char at[32];
                logged[0] = 0, plan_challenge_set(want), b_presses = 0;
                const int got = challenge(step, step * share[f], NULL);
                WANT(got == gives[want] && b_presses == (want != MISS), "%s with %d updates, %g of a step a frame: %d at %g, %d presses",
                     kWords[want], updates[u], (double)share[f], got, (double)judged_at, b_presses);
                snprintf(at, sizeof at, "judged at %.1f\n", (double)judged_at);
                WANT(want == MISS || times(at) == 1, "not %s%s", at, logged);
                WANT(waited > 20 && (f == 2 || waited < WAIT_MOST), "waited %d", waited);
            }
    logged[0] = 0, plan_challenge_end();
    WANT(times("48 in all: 16 perfect, 16 good, 16 missed") == 1, "%s", logged);

    plan_challenge_set(OFF), b_presses = 0, logged[0] = 0;
    WANT(challenge(1, 0.5f, NULL) == CHALLENGE_MISS && !b_presses && !waited && times(": up at") == 1 && times("missed") == 1 &&
         times("no press,") == 1, "off: %s", logged);
    plan_challenge_set(PERFECT), logged[0] = 0;
    WANT(challenge(1, 0.5f, "our menu is open") == CHALLENGE_MISS && !b_presses && times("no press: our menu is open") == 1, "%s", logged);
    no_pad = 1, logged[0] = 0;
    WANT(challenge(1, 0.5f, NULL) == CHALLENGE_MISS && times("no press: no fake pad") == 1, "%s", logged);
    no_pad = 0;

    // what a result gives, and a value that cannot be read
    logged[0] = 0, challenge(1, 0.5f, NULL);
    WANT(times("kind 5, a Soul Challenge\n") == 1 && !times("frames after its result"), "no voice out, nothing changed: %s", logged);
    heap[me.at + 0x28e] = 0, heap[SOUL + 8 + 0x3c] = 14, w32(SOUL + 8 + 0x3c + 0x20, 1), logged[0] = 0, challenge(1, 0.5f, NULL);
    WANT(times("kind 5, a Soul Challenge by cue 14\n") == 1, "%s", logged);
    w32(SOUL + 8 + 0x3c + 0x20, 0);

    // a ring that can't be read for a few frames is the same challenge, with one answer
    logged[0] = 0, b_presses = 0, blink = 1;
    WANT(challenge(1, 0.5f, NULL) == CHALLENGE_PERFECT && b_presses == 1 && times(": up at") == 1 && !times("gone"), "%s", logged);
    // one frame of five shares, or two of three in a row, at any point of the ring's fastest close
    blink = 0;
    for (int want = GOOD; want <= PERFECT; want++)
        for (long_for = 1; long_for <= 2; long_for++)
            for (long_at = 6; long_at < 60; long_at++) {
                plan_challenge_set(want);
                const int got = challenge(30.0f / 18, 15.0f / 18, NULL);
                WANT(got == gives[want], "%s, %d long from %d, pressed at %d: %d at %g", kWords[want], long_for, long_at,
                     press_at, got, (double)judged_at);
            }
    long_for = 0;
    heap[INPUT + 0xb0] = 0x20, heap[RING + 0x118] = 1, w32(RING + 0x110, 0xffffffffu), wf(RING + 0x11c, 30);
    plan_challenge_frame(++at_frame, NULL), w32(RING + 0x110, 2), logged[0] = 0, plan_challenge_frame(++at_frame, NULL);
    w32(part + 0x250, 400), plan_challenge_frame(++at_frame, NULL);
    WANT(!times("after its result"), "a hit taken: %s", logged);
    w32(part + 0x254, 0), plan_challenge_frame(++at_frame, NULL);   // HP not read in this frame
    WANT(!times("after its result"), "HP not read for a frame: %s", logged);
    w32(part + 0x254, 1000), w32(part + 0x250, 500), w32(part + 0x268, 3100), w32(SOUL + 0x10a8, 1), wf(SOUL + 0x10ac, 100), plan_challenge_frame(++at_frame, NULL);
    WANT(times("3 frames after its result hp 400 to 500 of 1000, tp 3000 to 3100, morale 0 to 1 (100 s)") == 1, "%s", logged);
    at_frame += REWARD, w32(part + 0x268, 3200), logged[0] = 0, plan_challenge_frame(++at_frame, NULL);
    WANT(!*logged, "long after it: %s", logged);

    // the next one right behind it waits in full; one that stays, comes and goes, or has no ring never holds a plan for good
    w32(RING + 0x110, 0xffffffffu), waited = 0, logged[0] = 0, plan_challenge_set(MISS);
    for (int i = 0; i < 1000; i++) plan_challenge_frame(++at_frame, NULL), waited += plan_challenge_keeps(B_Y);
    WANT(waited == WAIT_MOST && times("over 180 frames") == 1 && times(": up at") == 1, "a ring that stays: %d frames, %s", waited, logged);
    heap[INPUT + 0xb0] = 0, plan_challenge_frame(++at_frame, NULL);
    WANT(times("gone without a result") == 1, "%s", logged);
    heap[INPUT + 0xb0] = 0x20, heap[RING + 0x118] = 0, waited = 0, logged[0] = 0;
    for (int i = 0; i < 1000; i++) plan_challenge_frame(++at_frame, NULL), waited += plan_challenge_keeps(B_Y);
    WANT(waited == WAIT_BLIND && times("no ring can be read for 60 frames") == 1, "no ring to read: %d frames, %s", waited, logged);
    heap[INPUT + 0xb0] = 0, plan_challenge_frame(++at_frame, NULL), heap[INPUT + 0xb0] = 0x20, waited = 0;
    for (int i = 0; i < 1000; i++)
        heap[RING + 0x118] = i % 50 == 0, plan_challenge_frame(++at_frame, NULL), waited += plan_challenge_keeps(B_Y);
    WANT(waited == WAIT_MOST, "a ring that comes and goes: %d frames", waited);
    heap[INPUT + 0xb0] = 0, plan_challenge_frame(++at_frame, NULL);

    // a line's B waits while the answer's is down, also after off
    plan_challenge_set(PERFECT), heap[INPUT + 0xb0] = 0x20, heap[RING + 0x118] = 1, wf(RING + 0x11c, 9.5f), plan_challenge_frame(++at_frame, NULL);
    plan_challenge_set(OFF), plan_challenge_frame(++at_frame, NULL);
    WANT(b_down && plan_challenge_keeps(B_B) && !plan_challenge_keeps(B_Y), "the answer's B");
    at_frame += B_DOWN_FOR, plan_challenge_frame(++at_frame, NULL);
    WANT(!b_down && plan_challenge_keeps(B_B), "let go in this frame");
    plan_challenge_frame(++at_frame, NULL);
    WANT(!plan_challenge_keeps(B_B), "a frame later");
    heap[INPUT + 0xb0] = 0, plan_challenge_frame(++at_frame, NULL);

    // it cannot be read whether one is up, with the answer's B down
    plan_challenge_set(PERFECT), heap[INPUT + 0xb0] = 0x20, heap[RING + 0x118] = 1, wf(RING + 0x11c, 9.5f), plan_challenge_frame(++at_frame, NULL);
    WANT(b_down && plan_challenge_keeps(B_B), "the answer");
    no_input = 1;
    for (int i = 0; i <= B_DOWN_FOR; i++) plan_challenge_frame(++at_frame, NULL);
    WANT(!b_down && !plan_challenge_keeps(B_B), "nothing to read");
    no_input = 0, heap[INPUT + 0xb0] = 0, plan_challenge_frame(++at_frame, NULL);
    heap[INPUT + 0xb0] = 0x20, plan_challenge_frame(++at_frame, NULL), b_presses = 0;
    WANT(b_down, "the next answer");
    plan_challenge_end();
    WANT(!b_down, "the plan's end lets go of B");
    w64(SCREEN + 0x1d8, 0), heap[INPUT + 0xb0] = 0, w64(entry_of(me.h) + 0x10, 0), w32(entry_of(me.h) + 0x20, 0);
    w32(PARTY_OBJ + 0xc, 0), heap[PARTY_OBJ + 0x16] = 0;
}

int main(void) {
    shape();
    soul();
    challenges();
    answers();
    const Who cross = actor(2, 0, 1), elma = actor(2, 0, 2), skell = actor(4, 1, 3);
    const Who foe = actor(5, 1, 10), foe2 = actor(5, 1, 20), idle = actor(5, 1, 30), prop = actor(7, 0, 40);
    drive(cross, 1);
    target(cross, foe.h), target(elma, foe.h), target(foe, cross.h), target(foe2, elma.h);

    reads = 0;
    WANT(rt_target_lines_mode() == 0 && !rt_target_lines_live() && reads == 0, "off read the game %d times", reads);
    set("all");
    WANT(!rt_target_lines_live() && arcs() == 0, "arcs outside a fight");

    // the player attacks from out of reach: only they fight so far
    fights(cross, 1);
    int n = arcs();
    WANT(n == 1 && L[0].from_id == cross.h && L[0].to_id == foe.h, "the first attack: %d", n);
    target(foe, 0), n = arcs();
    WANT(n == 1, "the first attack on an enemy with no target: %d", n);
    set("enemies");
    WANT(arcs() == 0, "the first attack, only enemies");
    set("all");
    target(cross, foe2.h), n = arcs();
    WANT(n == 1 && L[0].to_id == foe2.h, "the first attack goes to another enemy: %d", n);
    target(cross, elma.h);
    WANT(arcs() == 0, "a target on the player's side");
    target(cross, foe.h), target(foe, cross.h);

    fights(elma, 1), fights(foe, 1), fights(foe2, 1), fights(prop, 1), target(prop, cross.h);
    n = arcs_walk();
    WANT(rt_target_lines_live() && n == 4, "all: %d arcs", n);
    WANT(kinds(n, RT_TL_PARTY) == 2 && kinds(n, RT_TL_ENEMY) == 1 && kinds(n, RT_TL_ON_YOU) == 1, "all: kinds");
    for (int i = 0; i < n; i++)
        if (L[i].kind == RT_TL_ON_YOU)
            WANT(L[i].from[0] == 10 && L[i].to[0] == 1 && L[i].from_id == foe.h && L[i].to_id == cross.h,
                 "on you: ends");
    set("enemies"), n = arcs();
    WANT(n == 2 && !kinds(n, RT_TL_PARTY), "enemies: %d", n);
    set("on_you"), n = arcs();
    WANT(n == 1 && L[0].kind == RT_TL_ON_YOU, "on_you: %d", n);
    set("sometimes");
    WANT(rt_target_lines_mode() == 3, "a choice this code doesn't know: the default");
    kept = NULL, version++;
    WANT(rt_target_lines_mode() == 3, "a folder without the choice: the default");
    set("on_you");
    WANT(rt_target_lines_mode() == 1, "on_you again");
    const int had = pages_read;
    for (int i = 0; i < 100; i++) rt_target_lines_mode();
    WANT(pages_read == had, "the choice is read once, not each frame: %d", pages_read - had);
    set("off");
    WANT(rt_target_lines_mode() == 0, "turned off");
    env_word = "enemies", version++;
    WANT(rt_target_lines_mode() == 2, "the environment turns it on");
    set("all"), env_word = "off", version++;
    WANT(rt_target_lines_mode() == 0, "the environment turns it off");
    env_word = NULL;
    set("all");
    WANT(rt_target_lines(3, L, 2) == 2, "max arcs");

    // between two walks: targets, deaths and gone actors are seen at once, a new fighter at the next walk
    arcs_walk();
    target(foe2, cross.h), n = arcs();
    WANT(kinds(n, RT_TL_ON_YOU) == 2, "a target change between walks");
    fights(foe2, 0), n = arcs();
    WANT(n == 3, "a fallen enemy keeps its arc: %d", n);
    fights(foe2, 1);
    WANT(arcs() == 4, "a fighter missed for one frame is back at the next");
    fights(foe2, 0);
    target(idle, cross.h), fights(idle, 1);
    WANT(arcs() == 3 && arcs_walk() == 4, "a new fighter: the next walk");
    w32(entry_of(idle.h) + 0x20, 0x777), n = arcs();   // its table slot went to another actor
    WANT(n == 3, "a stale handle still resolves: %d", n);
    target(elma, foe2.h);
    WANT(arcs() == 2, "a target outside the fight");
    target(elma, elma.h);
    WANT(arcs() == 2, "its own target");
    target(elma, foe.h);
    fights(foe, 0), n = arcs();
    WANT(n == 0 || (n == 1 && L[0].to_id != foe.h), "the player's target fell: %d", n);
    fights(cross, 0), arcs(), fights(cross, 1), n = arcs();
    WANT(n >= 1 && kinds(n, RT_TL_PARTY) >= 1, "the next fight with the same enemy: %d", n);
    // it leaves this fight too, and the player's own ends later: attacked again, it has its arc at once
    fights(elma, 0), fights(foe, 1), arcs_walk(), fights(foe, 0);
    WANT(arcs() == 0 && arcs_walk() == 0, "the target left the fight");
    fights(cross, 0), arcs(), fights(cross, 1), n = arcs();
    WANT(n == 1 && L[0].to_id == foe.h, "the same enemy attacked again: %d", n);
    // it falls while another value of the setting is on
    fights(foe, 1), set("enemies"), arcs_walk(), fights(foe, 0), arcs(), set("all");
    WANT(arcs() == 0, "a target that fell before the change to All");
    fights(elma, 1), fights(foe, 1), arcs_walk();

    // the body part a fighter goes for: its arc ends there (the player's and a party member's alike)
    {
        const uint32_t rec = parts(foe, 3);
        const RtTargetLine *mine = NULL;
#define MINE() (n = arcs(), mine = NULL, (void)0); for (int i = 0; i < n; i++) if (L[i].from_id == cross.h) mine = &L[i]
#define AT_CHEST() (mine && !mine->to_part && mine->to[0] == 10 && mine->to[1] == 2.2f)
        MINE();
        WANT(AT_CHEST(), "no part: not at the chest");
        goes_for(cross, 2), goes_for(elma, 3);
        MINE();
        WANT(mine && mine->to_part == 2 && mine->to[0] == 11.5f && mine->to[1] == 4, "part 2: at %g %g", mine ? mine->to[0] : 0, mine ? mine->to[1] : 0);
        // an arc to a target without parts (the enemy's arc to the player) stays at the chest
        int elma_at = 0;
        for (int i = 0; i < n; i++) {
            if (L[i].from_id == elma.h) elma_at = L[i].to_part == 3 && L[i].to[0] == 12.5f && L[i].to[1] == 5;
            else WANT(L[i].from_id == cross.h || !L[i].to_part, "an arc to a target without parts ends at a part");
        }
        WANT(elma_at, "a party member's arc does not end at the part she goes for");
        goes_for(cross, 4);
        MINE();
        WANT(AT_CHEST(), "a part the enemy does not have");
        goes_for(cross, 1), w32(rec + 0x20, 0xffffffffu);
        MINE();
        WANT(AT_CHEST(), "a part without a bone");
        w32(rec + 0x20, 7), memcpy(heap + rec + 0x4e0, &(float){0.0f / 0.0f}, 4);
        MINE();
        WANT(AT_CHEST(), "a part at no number");
        parts(foe, 3), w32(PARTS + 8, foe2.h);
        MINE();
        WANT(AT_CHEST(), "another enemy's parts");
        w64(foe.at + 0x208, 0);
        MINE();
        WANT(AT_CHEST(), "an enemy without parts");
        goes_for(cross, 0), goes_for(elma, 0);
    }

    // the leader in a Skell: their own actor there, the pilot's on foot out of it
    fights(cross, 0), drive(skell, 0), fights(skell, 1), target(skell, foe.h), target(foe, skell.h);
    n = arcs_walk();
    WANT(rt_target_lines_live() && n == 3 && kinds(n, RT_TL_ON_YOU) == 1, "in a Skell: %d", n);
    for (int i = 0; i < n; i++) {
        // no model part: 5 m up for a Skell, 1.2 m for anyone else
        WANT(L[i].from[1] == (L[i].from_id == skell.h ? 6.0f : 2.2f), "an end without a body point: %g", L[i].from[1]);
        WANT(L[i].to[1] == (L[i].to_id == skell.h ? 6.0f : 2.2f), "an end without a body point: %g", L[i].to[1]);
    }

    // its arc ends at the body part the Skell goes for
    parts(foe, 3), goes_for(skell, 2), n = arcs();
    int at_part = 0;
    for (int i = 0; i < n; i++) at_part += L[i].from_id == skell.h && L[i].to_part == 2 && L[i].to[0] == 11.5f;
    WANT(at_part == 1, "in a Skell, part 2: %d arcs end there", at_part);
    goes_for(skell, 0), w64(foe.at + 0x208, 0);
    // the game leaves the pilot inside fighting, with a target; so it does the Skell they get out of
    fights(cross, 1), target(cross, foe.h), n = arcs_walk();
    WANT(n == 3, "the pilot in the Skell has an arc too: %d", n);
    for (int i = 0; i < n; i++) WANT(L[i].from_id != cross.h, "an arc from the pilot in the Skell");
    target(foe, cross.h), n = arcs();
    WANT(n == 3 && kinds(n, RT_TL_ON_YOU) == 1, "an attack on the pilot in the Skell: %d", n);
    drive(cross, 1), n = arcs();
    WANT(n == 3 && kinds(n, RT_TL_ON_YOU) == 1, "out of the Skell: %d", n);
    for (int i = 0; i < n; i++) WANT(L[i].from_id != skell.h, "an arc from the empty Skell");
    target(foe, skell.h), n = arcs();
    WANT(n == 3 && kinds(n, RT_TL_ON_YOU) == 0, "an attack on the empty Skell is one on you: %d", n);
    w32(PARTY_OBJ + 0xc + 0x14, elma.h), n = arcs();   // another member, without a Skell
    WANT(n == 3, "a member without a Skell: %d", n);
    w32(PARTY_OBJ + 0x10 + 0x14, skell.h), w32(PARTY_OBJ + 0x10, 0), n = arcs();   // and in one
    WANT(n == 3, "another member in a Skell: %d", n);
    for (int i = 0; i < n; i++) WANT(L[i].from_id != elma.h, "an arc from another pilot in a Skell");
    w32(PARTY_OBJ + 0xc + 0x14, 0), w32(PARTY_OBJ + 0x10 + 0x14, 0);
    // aboard a Skell the last walk did not see fighting: the arcs go on in the next frame, not at the next walk
    drive(cross, 1), fights(skell, 0), target(foe, cross.h), n = arcs_walk();
    WANT(n == 3 && kinds(n, RT_TL_ON_YOU) == 1, "before boarding: %d", n);
    drive(skell, 0), fights(skell, 1), n = arcs();
    WANT(n == 3 && kinds(n, RT_TL_ON_YOU) == 1, "the frame after boarding: %d", n);
    int from_skell = 0;
    for (int i = 0; i < n; i++) from_skell += L[i].from_id == skell.h;
    WANT(from_skell == 1, "the frame after boarding: %d arcs from the Skell", from_skell);
    reads = 0, arcs();
    const int refresh = reads;
    reads = 0, arcs_walk();
    WANT(refresh < reads, "the walk runs every frame aboard a Skell: %d reads, %d with a walk", refresh, reads);
    no_slots = 1;   // the party's slots cannot be read: everyone the game says fights has an arc
    BattlePilot none[BATTLE_PARTY];
    WANT(battle_actor_pilots(none) == 0 && arcs_walk() == 4, "without the party's slots");
    no_slots = 0;
    drive(skell, 0), target(foe, skell.h), fights(cross, 0), arcs_walk();

    body(foe, 10), body(skell, 4.5f), n = arcs();
    WANT(n == 3, "arcs with body points: %d", n);
    for (int i = 0; i < n; i++) {
        WANT(L[i].from_id != foe.h || L[i].from[1] == 12, "a big enemy's chest: %g", L[i].from[1]);
        WANT(L[i].to_id != skell.h || L[i].to[1] == 6.5f, "a Skell's chest: %g", L[i].to[1]);
    }
    body(foe, 300), n = arcs();
    WANT(n == 3, "arcs with body points: %d", n);
    for (int i = 0; i < n; i++) WANT(L[i].from_id != foe.h || L[i].from[1] == 2.2f, "a point far from its feet");
    body(foe, 0.0f / 0.0f), n = arcs();
    for (int i = 0; i < n; i++) WANT(L[i].from_id != foe.h || L[i].from[1] == 2.2f, "a point that is no number");

    event_state = 2;
    WANT(arcs() == 0, "a cutscene");
    event_state = 0, movie = 1;
    WANT(arcs() == 0, "a movie");
    movie = 0;
    const float nan3[3] = {0.0f / 0.0f, 0, 0};
    memcpy(heap + elma.at + 0x50, nan3, sizeof nan3);
    WANT(arcs_walk() == 2, "a position that is no number");
    fights(skell, 0);
    WANT(arcs() == 0 && !rt_target_lines_live(), "the fight is over");

    // whom a fighter targets, how far and which way, the part it goes for, its table row
    const uint64_t me = HEAP + cross.at, it = HEAP + foe.at;
    uint32_t row = 7, aim = 7;
    float m = 7, yaw = 7;
    w32(cross.at + 0x138, foe.h), goes_for(cross, 3), w32(foe.at + 0x28c, 1900);
    uint64_t whom = 7;
    uint32_t on_it = 7;
    WANT(battle_actor_target(me, &whom) && whom == it, "its target");
    w32(cross.at + 0x138, 0);
    WANT(battle_actor_target(me, &whom) && !whom, "no target");
    w32(cross.at + 0x138, foe.h), no_table = 1;
    whom = 7;
    WANT(!battle_actor_target(me, &whom) && whom == 7, "its entry in the handle table cannot be read");
    no_table = 0;
    WANT(!battle_actor_target(0, &whom) && !battle_actor_target(HEAP + HEAP_SIZE, &whom) && whom == 7 &&
         !battle_actor_fighting(0, &on_it) && !battle_actor_fighting(HEAP + HEAP_SIZE, &on_it) && on_it == 7, "not read");
    fights(cross, 1);
    WANT(battle_actor_fighting(me, &on_it) && on_it == 1, "in a fight");
    fights(cross, 0);
    WANT(battle_actor_fighting(me, &on_it) && on_it == 0, "in no fight");
    w32(cross.at + 0x138, foe.h);
    WANT(battle_actor_aim(me, &aim) && aim == 3 && !battle_actor_aim(0, &aim), "part %u", aim);
    WANT(battle_actor_row(it, &row) && row == 1900, "row %u", row);
    w32(foe.at + 0x28c, 0);
    WANT(!battle_actor_row(it, &row) && row == 1900, "no row");
    uint32_t fam = 7;
    enum { FOE_PART = 0x40000 };   // free: the table above ends before it
    uint64_t kept;
    memcpy(&kept, heap + foe.at + 0x200, 8);
    WANT(battle_actor_family(me, &fam) && !fam, "a party member has no family: %u", fam);
    heap[foe.at + 0xb4] = 5, w64(foe.at + 0x200, 0), fam = 7;
    WANT(!battle_actor_family(it, &fam) && !battle_actor_family(0, &fam) && fam == 7, "a family that can't be read");
    w64(foe.at + 0x200, HEAP + FOE_PART);
    static const uint16_t given[] = {512, 610, 1023, 0, 511, 1024}, says[] = {512, 610, 1023, 0, 0, 0};
    for (int i = 0; i < 6; i++) {
        memcpy(heap + FOE_PART + 0x3d66, &given[i], 2);
        WANT(battle_actor_family(it, &fam) && fam == says[i], "family %u: %u", given[i], fam);
    }
    heap[foe.at + 0xb4] = 0, w64(foe.at + 0x200, kept);
    const float at_me[3] = {10, 0, 10}, at_it[3] = {13, 90, 6};
    memcpy(heap + cross.at + 0x50, at_me, 12), memcpy(heap + foe.at + 0x50, at_it, 12);
    WANT(battle_actor_dist(me, it, &m) && m == 5, "5 m, heights left out: %g", m);
    WANT(battle_actor_yaw(me, it, &yaw) && fabsf(yaw - 143.13f) < 0.01f, "the way there: %g", yaw);
    const float nowhere = NAN;
    memcpy(heap + foe.at + 0x50, &nowhere, 4);
    WANT(!battle_actor_dist(me, it, &m) && !battle_actor_yaw(me, it, &yaw) && !battle_actor_dist(me, 0, &m) && m == 5, "nowhere");
    memcpy(heap + foe.at + 0x50, at_it, 12);

    // HP, TP and buffs of the battle part, the Overdrive entry
    const uint32_t part = PARTS + 0x10000, slot = part + 0x368;
    uint32_t hp = 7, max = 7, tp = 7;
    BattleBuff bf[BATTLE_BUFFS];
    w64(foe.at + 0x200, 0);
    WANT(!battle_actor_hp(it, &hp, &max) && !battle_actor_tp(it, &tp) && hp == 7 && tp == 7 && battle_actor_buffs(it, bf) == -1 &&
         !battle_actor_hp(0, &hp, &max), "no battle part");
    w64(foe.at + 0x200, HEAP + part), w32(part + 0x250, 2500), w32(part + 0x254, 10000), w32(part + 0x268, 3000);
    WANT(battle_actor_hp(it, &hp, &max) && hp == 2500 && max == 10000, "HP %u of %u", hp, max);
    WANT(battle_actor_tp(it, &tp) && tp == 3000, "TP %u", tp);
    WANT(battle_actor_buffs(it, bf) == 0, "no buffs");
    const float left = 12.5f, takes = 3;
    w32(slot + 4, 30), heap[slot + 0xc] = 5, memcpy(heap + slot + 0x14, &left, 4), memcpy(heap + slot + 0x30, &takes, 4);
    w32(slot + 62 * 0x88 + 4, 99), heap[slot + 62 * 0x88 + 0x28] = 1;
    WANT(battle_actor_buffs(it, bf) == 2 && bf[0].row == 30 && bf[0].level == 5 && bf[0].left == left && bf[0].value == 3 &&
         bf[1].row == 99 && isinf(bf[1].left), "the first and the last class of buffs");
    w32(part + 0x254, 0);
    WANT(!battle_actor_hp(it, &hp, &max), "a maximum of 0");
    uint32_t hits = 7;
    float secs = 7;
    w32(OD_TABLE + 8, 1), w32(OD_TABLE + 8 + 4, 65), memcpy(heap + OD_TABLE + 8 + 24, &left, 4);
    WANT(battle_overdrive(&hits, &secs) && hits == 65 && secs == left, "65 hits, %u", hits);
    w32(OD_TABLE + 8, 0);
    WANT(battle_overdrive(&hits, &secs) && hits == 0 && secs == 0, "no Overdrive, old numbers in its entry");

    // the palette: how far an art is charged, and the art under the cursor: a slot's, the ring, an empty slot, nothing to read
    const uint32_t holder = PARTS + 0x20000, pad = holder + 0x2000, arts = holder + 0x3000;
    uint32_t on = 7, charge = 7;
    w64(foe.at + 0x1e0, 0);
    WANT(!battle_actor_cursor(it, &on) && !battle_actor_cursor(0, &on) && on == 7 && !battle_actor_art(it, 141, &charge), "no arts");
    w64(foe.at + 0x1e0, HEAP + holder), w64(holder + 0x28, HEAP + pad), w64(holder + 0x12b8, HEAP + arts);
    w32(arts + 0x38 + 4 * 0x130, 141), w32(arts + 0x4c + 4 * 0x130, 2), w32(arts + 0x38 + 5 * 0x130, 0xffffffffu), w32(pad + 0xc, 4);
    w32(arts + 0x38 + 8 * 0x130, 150);   // past the palette
    WANT(battle_actor_art(it, 141, &charge) && charge == 2, "charged to %u", charge);
    WANT(!battle_actor_art(it, 150, &charge) && !battle_actor_art(it, 0, &charge) && charge == 2, "an art that is not on the palette");
    WANT(battle_actor_cursor(it, &on) && on == 141, "slot 4: art %u", on);
    w32(pad + 0xc, 5);
    WANT(battle_actor_cursor(it, &on) && on == 0, "an empty slot: %u", on);
    on = 7, w32(pad + 0xc, 8);
    WANT(battle_actor_cursor(it, &on) && on == 0, "the ring: %u", on);
    on = 7, w32(pad + 0xc, 9);
    WANT(!battle_actor_cursor(it, &on) && on == 7, "no such slot");

    // a list that never comes back to its head ends at the cap
    BattleActor all[16];
    WANT(battle_actors(all, 16, 0) == 4 && battle_actors(all, 3, 0) == 3, "the walk: four readable, then its maximum");
    const uint32_t last = NODES + 0x20;   // the first node made is the last of its ring
    w64(last, HEAP + last);
    reads = 0;
    battle_actors(all, 16, 1);
    WANT(reads < 8 * PER_GROUP, "a looping list: %d reads", reads);

    printf("%s: %d checks, %d failure(s)\n", fails ? "FAILED" : "ok", checks, fails);
    return fails != 0;
}
