// runtime/battle_results.c on its own, for tests/battle_results_test.py: the settings, the world clock and the game's
// memory (the battle manager's step, the count of enemies that left spoils, the notice pieces' done byte) are the
// test's. The order of a fight's steps is the one main+0x68c00 runs (the header comment of battle_results.c): 1 while
// fighting, 2 to 8 one a frame, 8 until the two questions say no notice is up, then 11 and 12 until the window is
// closed, then 0. The spoils count falls to 0 a frame before step 0, when the player's choice closes the window. No
// game files.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../runtime/battle_results.c"

const char rt_game_name[] = "2.0.0";
static const char *setting = "original", *spoils_setting = "original";
static unsigned version;      // 0 until a cfg_set, as in cfg.c
static int64_t world = -1;    // the world clock before the first present
static int module_there = 1, value_reads, fails;
static RtLoaded module;
static uint8_t *mem, manager[STEP + 4], piece[NOTICE_DONE + 1];

int rt_battle_spoils_on(void) { return !strcmp(spoils_setting, "streamlined"); }
const char *cfg_value(const char *name) {
    value_reads += !strcmp(name, "XCX_BATTLE_RESULTS");
    return setting;
}
unsigned cfg_version(void) { return version; }
const RtLoaded *ldr_module(int i) { return i == 0 && module_there ? &module : NULL; }
int64_t frame_step_world_us(void) { return world; }
void rt_log(const char *fmt, ...) { (void)fmt; }

#define CHECK(x, ...) do { if (!(x)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static void set_step(uint32_t s) { put32(manager + STEP, s); }
static void set_spoils(uint32_t n) { put32(mem + GROUPS, n); }
static void set(const char *v) { setting = v; version++; }

static int hold(void) { Cpu c = {0}; c.x[0] = (uint64_t)piece; return rt_battle_results_hold(&c); }
static int ask(uint64_t *answer) { Cpu c = {0}; int r = rt_battle_results_ask(&c); *answer = c.x[0]; return r; }

// One frame: a present on the world clock, then the pieces' updates.
static void frame(int64_t us) { if (world >= 0) world += us; rt_battle_results_update(); hold(), hold(); }

// A fight that ends with spoils, step by step; the time from the first frame of its end until the questions let the
// window come, in ms, or -1 when they are not answered by the hooks.
static double run_end(int64_t frame_us, uint32_t spoils) {
    uint64_t a = 1;
    set_step(1), set_spoils(spoils);
    for (int i = 0; i < 5; i++) frame(frame_us);
    set_step(2);
    int64_t t0 = world + frame_us;
    for (uint32_t s = 2; s < 8; s++) set_step(s), frame(frame_us);
    set_step(8);
    for (int i = 0; i < 20000; i++) {
        frame(frame_us);
        if (!ask(&a)) return -1;
        if (!a) {
            double ms = (double)(world - t0) / 1000;
            for (uint32_t w = 11; w <= 12; w++) {
                set_step(w);
                for (int k = 0; k < 5; k++) {
                    if (w == 12 && k == 4) set_spoils(0);   // the choice made: the group is erased
                    frame(frame_us);
                    CHECK(hold(), "a notice runs under the window (step %u, frame %d)", w, k);
                }
            }
            set_step(0), frame(frame_us);
            return ms;
        }
    }
    return -2;   // the questions never said no
}

int main(void) {
    uint64_t a;
    mem = calloc(1, GROUPS + 4);
    if (!mem) return 2;
    module.base = (uint64_t)mem;
    uint64_t m = (uint64_t)manager;
    memcpy(mem + BATTLE, &m, 8);

    // before main is loaded: nothing, and the setting's first version is not used up by it
    module_there = 0, setting = "streamlined";
    rt_battle_results_update();
    CHECK(value_reads == 0, "the setting was read before main was there");
    module_there = 1, world = 0;
    rt_battle_results_update();
    CHECK(value_reads == 1, "streamlined from xcx.ini at version 0 was not read at the start");
    double ms = run_end(16667, 1);
    CHECK(ms >= 1000 && ms < 1100, "from xcx.ini: window after %.0f ms", ms);
    for (int i = 0; i < 100; i++) rt_battle_results_update();
    CHECK(value_reads == 1, "the setting is read again without a change (%d reads)", value_reads);

    // the delay is the same at every frame rate, and the next fight gets its own
    static const int64_t rates[] = {33333, 16667, 11111, 8333, 2778};
    for (unsigned i = 0; i < sizeof rates / sizeof *rates; i++) {
        ms = run_end(rates[i], 1);
        CHECK(ms >= 1000 && ms < 1000 + 3 * rates[i] / 1000.0 + 1, "%lld us frames: %.0f ms", (long long)rates[i], ms);
    }
    ms = run_end(16667, 3);
    CHECK(ms >= 1000 && ms < 1100, "second fight in a row: %.0f ms", ms);

    // spoils nobody took stay counted after step 0: a fight that adds none is the game's own, one that adds some is
    // held until its window is closed, even when the count falls to 0 before step 0 does
    set_step(0), set_spoils(5), frame(16667);
    set_step(1), frame(16667);
    for (uint32_t s = 2; s <= 8; s++) set_step(s), frame(16667);
    CHECK(!ask(&a) && !hold(), "spoils left from an earlier fight change a fight that left none");
    set_step(0), frame(16667);
    set_step(1), frame(16667), set_spoils(6), frame(16667);
    set_step(2), frame(16667);
    CHECK(hold(), "a fight that adds to spoils left from an earlier one is not held");
    set_step(12), set_spoils(0), frame(16667);
    CHECK(hold() && ask(&a), "the count falling to 0 in the window lets the notices go");
    set_step(0), frame(16667);
    CHECK(!hold() && !ask(&a), "still held after the window closed");
    set_spoils(0), frame(16667);

    // the count outside a fight is forgotten while off: left spoils taken meanwhile, on again in the next fight
    set_spoils(5), frame(16667);
    set("original"), frame(16667), set_spoils(0), frame(16667);
    set_step(1), set_spoils(1), frame(16667);
    set("streamlined"), frame(16667);
    set_step(2), frame(16667);
    CHECK(hold(), "on again in a fight: compared with a count from before it was off");
    set_step(0), set_spoils(0), frame(16667);

    // no spoils: the game's own, the hooks stay out of it
    set_spoils(0), set_step(8);
    CHECK(!ask(&a) && !hold(), "a fight without spoils is changed");
    set_step(1), set_spoils(1);
    CHECK(!ask(&a) && !hold(), "a running fight is changed");
    set_step(0), set_spoils(0), frame(16667);

    // what a held update returns: the piece's own done byte
    set_step(2), set_spoils(1);
    for (int d = 0; d < 2; d++) {
        Cpu c = {0};
        piece[NOTICE_DONE] = (uint8_t)d, c.x[0] = (uint64_t)piece;
        CHECK(rt_battle_results_hold(&c) == 1 && c.x[0] == (uint64_t)d, "held update returns %llu, not %d",
              (unsigned long long)c.x[0], d);
    }
    piece[NOTICE_DONE] = 0;
    set_step(0), set_spoils(0), frame(16667);

    // switched off and on again during a battle's end: that end and the next one wait their full second
    set_step(1), set_spoils(1), frame(16667);
    set_step(5), frame(16667), frame(400000);
    set("original"), frame(16667);
    CHECK(!ask(&a) && !hold(), "switched off, but still held");
    for (int i = 0; i < 300; i++) frame(16667);
    set("streamlined"), frame(16667);
    set_step(8), ask(&a);
    CHECK(a == 1, "on again in the same battle's end: no delay");
    set_step(0), set_spoils(0), frame(16667);
    ms = run_end(16667, 1);
    CHECK(ms >= 1000 && ms < 1100, "the fight after that: %.0f ms", ms);

    // Battle spoils at Streamlined, whatever Battle results is: a battle's end with spoils waits for nothing and holds
    // nothing; one without spoils is as Battle results has it
    for (int i = 0; i < 4; i++) {
        spoils_setting = "streamlined", set(i & 1 ? "streamlined" : "original"), frame(16667);
        set_step(1), set_spoils(i >> 1), frame(16667);
        CHECK(!ask(&a) && !hold(), "Streamlined spoils change a running fight (%d)", i);
        for (uint32_t s = 2; s <= 8; s++) set_step(s), frame(16667);
        if (i >> 1) {
            CHECK(ask(&a) && !a, "Streamlined spoils: the battle's end waits for the notices (%d)", i);
            CHECK(!hold(), "Streamlined spoils: a notice is held (%d)", i);
        } else   // no spoils, no window: Battle results as it is set (Streamlined waits only after a window)
            CHECK(!ask(&a) && !hold(), "Streamlined spoils change an end without spoils (%d)", i);
        set_step(0), set_spoils(0), frame(16667);
    }
    spoils_setting = "original", set("streamlined"), frame(16667);
    ms = run_end(16667, 1);
    CHECK(ms >= 1000 && ms < 1100, "Battle results after Original spoils again: %.0f ms", ms);

    // an unknown word, and the case of it, mean Original
    for (int i = 0; i < 3; i++) {
        static const char *const words[] = {"", "Streamlined", "on"};
        set(words[i]), frame(16667);
        set_step(8), set_spoils(1);
        CHECK(!ask(&a) && !hold(), "\"%s\" is not Original", words[i]);
        set_step(0), set_spoils(0);
    }

    // no world clock yet: no delay, nothing hangs
    set("streamlined"), world = -1, frame(0);
    set_step(8), set_spoils(1);
    CHECK(ask(&a) && a == 0, "no world clock: the window waits for ever");
    set_step(0), set_spoils(0), world = 0, frame(16667);

    // no battle manager
    memset(mem + BATTLE, 0, 8), set_spoils(1);
    CHECK(!ask(&a) && !hold(), "no battle manager, but changed");

    printf(fails ? "%d failure(s)\n" : "battle results: all checks passed\n", fails);
    free(mem);
    return fails != 0;
}
