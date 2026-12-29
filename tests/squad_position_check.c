// runtime/squad_position.c on fighters made here: the arts a mod lists, which side counts, where a member is sent, how a request of the
// game's own AI is held, sent again and given up, and that nothing is read with the mod off. Built and run by tests/squad_position_test.py.
#include <stdint.h>
static uint8_t main_[0x1d56000], table_[0x100];   // the game's module, and its table of handles
#define MAIN ((uint64_t)(uintptr_t)main_)
#include "../runtime/squad_position.c"
#include <stdarg.h>

const char rt_game_name[] = "2.0.0";
static int failures, checks;
#define CHECK(cond, ...) \
    do { checks++; if (!(cond)) failures++, printf("FAIL %d: ", __LINE__), printf(__VA_ARGS__), puts(""); } while (0)

static uint64_t clock_ns = 1000000000000ull;
static uint8_t me_[0x400], foe_[0x400], ai_[0x200], other_[0x400], holder_[0x1300], arts_[0x6000];
static uint64_t at(void *p) { return (uint64_t)(uintptr_t)p; }
#define PUT(type, base, off, v) (*(type *)(void *)((base) + (off)) = (v))
enum { ME = 1 << 19 | 1, FOE = 2 << 19 | 1, OTHER = 3 << 19 | 1 };   // handles: the place in the table, the serial
static int queued, queued_slot, palette[8] = {145, 74, 28};

uint64_t kern_now_ns(void) { return clock_ns; }
void rt_log(const char *f, ...) { (void)f; }
int cfg_bool(const char *k) { (void)k; return 0; }
static const char *forced;   // XCX_POSITIONING in the environment
int cfg_from_env(const char *k) { return forced && !strcmp(k, "XCX_POSITIONING"); }
const char *cfg_get(const char *k) { return cfg_from_env(k) ? forced : NULL; }
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *b = malloc(1 << 20);
    b[*size = fread(b, 1, (1 << 20) - 1, f)] = 0;
    fclose(f);
    return b;
}
static int mod_on = 1, asked, alone;
static uint32_t mods_version;
uint32_t mod_state_features_version(void) { return mods_version; }
int mod_state_feature(const char *f, char *o, size_t n) { (void)o, (void)n, asked++; return mod_on && !strcmp(f, "positioning"); }
static int elsewhere;
int coop_players_elsewhere(uint64_t actor) { (void)actor; return elsewhere; }
int mod_state_on(void) { return 1; }
int romfs_mods_priority(char (*ids)[65], int cap) {   // the mod that wins first
    if (alone) return strcpy(ids[0], "positioning"), 1;
    (void)cap, strcpy(ids[0], "wins"), strcpy(ids[1], "big"), strcpy(ids[2], "positioning");
    return 3;
}
int romfs_mods_unmet(const char *id, char *why, size_t cap) { (void)id, (void)why, (void)cap; return 0; }
const char *romfs_mods_dir(void) { return MODS_DIR; }
uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    va_list ap;
    va_start(ap, n);
    uint64_t v[8] = {0};
    for (int i = 0; i < n; i++) v[i] = va_arg(ap, uint64_t);
    va_end(ap);
    memset(c->x, 0xee, sizeof c->x);   // the game's code keeps none of them
    if (fn == MAIN + IS_CLASS) return 1;
    if (fn == MAIN + ART_OF_SLOT) return (uint64_t)palette[v[1]];
    if (fn == MAIN + QUEUE) queued++, queued_slot = (int)v[2];
    return 0;
}

// The member at an angle around the foe (0 = its front, which looks to +z) and a distance.
static void stand(float deg, float dist) {
    PUT(float, me_, 0x50, dist * sinf(deg * PI_F / 180)), PUT(float, me_, 0x58, dist * cosf(deg * PI_F / 180));
}
static void later(double s) { clock_ns += (uint64_t)(s * 1e9); }
static void fresh(void) {
    memset(places, 0, sizeof places), memset(wants, 0, sizeof wants), memset(ai_, 0, sizeof ai_);
    PUT(uint32_t, ai_, 8, ME);
    PUT(uint32_t, me_, 0x130, ME), PUT(uint32_t, me_, 0x138, FOE), PUT(uint8_t, me_, 0xb4, 2), PUT(uint16_t, me_, 0xb6, 0x20);
    PUT(uint16_t, me_, 0x28c, 11), PUT(uint16_t, me_, 0x28e, 1), PUT(uint64_t, me_, 0x1e0, at(holder_));
    PUT(uint64_t, holder_, 0x12b8, at(arts_)), PUT(uint32_t, arts_, 0x512c, 0xffffffffu);
    PUT(uint32_t, foe_, 0x130, FOE), PUT(uint32_t, foe_, 0x138, OTHER);
    queued = 0;
}
static int walking(void) { return rd32(at(ai_) + MOVER + MODE) == 1; }

static Cpu cpu;
static int request(int act, int slot) {
    cpu.x[0] = at(ai_), cpu.x[1] = (uint64_t)act, cpu.x[2] = (uint64_t)slot, cpu.x[3] = 90, cpu.x[4] = 0, cpu.x[30] = 0x7000001234ull;
    const int held_ = rt_squad_position_queue(&cpu);
    CHECK(cpu.x[0] == at(ai_) && cpu.x[3] == 90 && cpu.x[30] == 0x7000001234ull, "the game's registers changed");
    return held_;
}
static void tick(void) { cpu.x[1] = at(ai_); rt_squad_position_step(&cpu); CHECK(cpu.x[1] == at(ai_), "the tick changed the game's registers"); }

static void arts(void) {
    int back = 0, side = 0;
    for (int i = 0; i < ARTS; i++) back += side_of(i) == BACK, side += side_of(i) == SIDE;
    CHECK(back == 7 && side == 4, "%d back and %d side arts in the mods' folders", back, side);
    CHECK(side_of(2000) == SIDE, "two mods name one art, and the one that loses counts");
    CHECK(side_of(2001) == BACK, "a list past the first 64 KB of a mod.json isn't read");
    sides[2000] = sides[2001] = 0;
    CHECK(side_of(145) == BACK && side_of(25) == SIDE && !side_of(28), "an art has the wrong side");
    CHECK(!side_of(-1) && !side_of(0) && !side_of(ARTS), "an art out of range");
    static const char t[] = "{\"back\": [ 7,8 , 99999, \"x\", \"9\", -10, 11.5, 12e1], \"side\":[]}";
    CHECK(add_list(t, t + sizeof t - 1, "back", BACK) == 2 && add_list(t, t + sizeof t - 1, "side", 2) == 0, "a list with odd entries");
    sides[7] = sides[8] = 0;
}

// Where the mover is sent: the angle around the foe and the distance from it.
static void goal(float *deg, float *dist) {
    const float x = rdf(at(ai_) + MOVER + GOAL), z = rdf(at(ai_) + MOVER + GOAL + 8);
    *deg = atan2f(x, z) * 180 / PI_F, *dist = hypotf(x, z);
}

// A request from an angle and a distance at a foe as big as the game makes them, and where that sends the member.
static void way(int slot, float from, float dist, float *a, float *d) {
    fresh(), stand(from, dist);
    PUT(uint32_t, ai_, MOVER + MODE, FOLLOW), PUT(float, ai_, MOVER + RADIUS, 97);
    CHECK(request(ACT_ART, slot), "not held from %.0f degrees, %.0f m", from, dist);
    PUT(uint32_t, ai_, MOVER + MODE, 0), tick(), goal(a, d);
}

static void ways(void) {
    float a, d;
    way(1, 25, 35, &a, &d);
    CHECK(fabsf(a - 55) < 1 && d > 29 && d < 31, "to a big foe's side from 25 degrees and 35 m: %.0f degrees, %.1f m", a, d);
    way(1, -25, 35, &a, &d);
    CHECK(fabsf(a + 55) < 1, "the same on its other side: %.0f degrees", a);
    way(1, 155, 35, &a, &d);
    CHECK(fabsf(a - 125) < 1 && d > 24, "to its side from behind: %.0f degrees, %.1f m", a, d);
    way(0, 100, 25, &a, &d);
    CHECK(fabsf(a - 145) < 1 && d > 17, "behind it from its side: %.0f degrees, %.1f m", a, d);
    way(0, 5, 12, &a, &d);
    CHECK(fabsf(a - 145) < 1 && d <= 5, "behind it from its front, past its middle: %.0f degrees, %.1f m", a, d);
    for (int i = 0; i < 6; i++) later(0.2), PUT(uint32_t, ai_, MOVER + MODE, 0), tick();   // and it gets nowhere
    goal(&a, &d);
    CHECK(fabsf(a - 65) < 1 && d > 11, "blocked, and not round it: %.0f degrees, %.1f m", a, d);
    // which side counts: no request is held from the right one
    static const struct { int slot; float deg; int held; } at_[] = {{0, 134, 1}, {0, 136, 0}, {0, -136, 0}, {1, 44, 1}, {1, 46, 0}, {1, 134, 0}, {1, 136, 1}};
    for (unsigned i = 0; i < sizeof at_ / sizeof *at_; i++) {
        fresh(), stand(at_[i].deg, 5);
        CHECK(request(ACT_ART, at_[i].slot) == at_[i].held, "slot %d from %.0f degrees: not %d", at_[i].slot, at_[i].deg, at_[i].held);
    }
    fresh(), stand(0, 5), PUT(uint32_t, foe_, 0x138, ME);
    CHECK(!request(ACT_ART, 0), "held though the foe faces the member");
}

static int now_wanted(void) { return wants[0].ai && clock_ns - wants[0].ns <= LIVE_NS ? wants[0].side : 0; }

static void holds(void) {
    fresh(), stand(0, 5);
    CHECK(!request(ACT_ART, 2), "an art for anywhere is held");
    CHECK(!request(188, 0), "Revive is held");
    CHECK(request(ACT_ART, 0), "a back art from the front isn't held");
    CHECK(request(ACT_ART, 2), "meanwhile another art goes in");
    tick();
    CHECK(walking() && !queued, "the member doesn't walk, or the art is out already");
    stand(180, 5), later(1), tick();
    CHECK(queued == 1 && queued_slot == 0, "there, but not sent again");
    PUT(uint32_t, ai_, Q_ACT, ACT_ART), PUT(uint32_t, ai_, Q_SLOT, 0);
    CHECK(request(192, 40), "an act of the script's takes the queued art's place");
    PUT(uint32_t, arts_, 0x512c, 0), PUT(uint32_t, arts_, 0x38, 145), tick();
    CHECK(!places[0].state && !places[0].lost, "it started, but the hold goes on");
    CHECK(!request(192, 40), "the script is held after the art");

    // Revive and Overdrive end a hold, in either state: they go in, nobody is steered on, and the art isn't sent over them
    static const int first[] = {ACT_REVIVE, ACT_OVERDRIVE};
    for (int i = 0; i < 4; i++) {
        fresh(), stand(0, 5), request(ACT_ART, 0), tick();
        if (i & 1) stand(180, 5), later(1), tick(), PUT(uint32_t, ai_, Q_ACT, ACT_ART), PUT(uint32_t, ai_, Q_SLOT, 0);
        const int sent = queued;
        CHECK(places[0].state == 1 + (i & 1) && !request(first[i / 2], 0), "act %d is held in state %d", first[i / 2], 1 + (i & 1));
        PUT(uint32_t, ai_, MOVER + MODE, 2), rt_squad_position_move(at(ai_) + MOVER);
        for (int k = 0; k < 60; k++) later(0.1), tick(), rt_squad_position_move(at(ai_) + MOVER);
        CHECK(!walking() && queued == sent, "steered, or the art sent, after act %d", first[i / 2]);
    }

    fresh(), stand(0, 5), request(ACT_ART, 1), stand(46, 5), later(1), tick();
    CHECK(!queued, "sent from the very edge of the side");
    stand(49, 5), later(0.1), tick();
    CHECK(queued == 1 && queued_slot == 1, "not sent from inside the side");
    fresh(), stand(0, 5), request(ACT_ART, 0);
    for (int i = 0; i < 49; i++) later(0.1), tick();
    CHECK(!queued, "sent before the 5 s are over");
    later(0.2), tick();
    CHECK(queued == 1, "not sent after 5 s");
    later(4.1), tick();
    CHECK(!places[0].state && places[0].lost == 1, "never started, and not given up");

    fresh(), stand(0, 5), request(ACT_ART, 0), stand(180, 12), later(1), tick(), later(3), tick();
    CHECK(now_wanted() == 0, "still steered 3 s after it was sent, though the script does something else");
    PUT(uint32_t, ai_, ACT_NOW, ACT_ART), tick();
    CHECK(now_wanted() == (BACK | CLOSE), "not kept behind the foe while the game walks them in");
    PUT(uint32_t, foe_, 0x138, ME), PUT(uint32_t, ai_, MOVER + MODE, 0), tick();
    CHECK(!walking(), "steered on though the foe has turned to them");
    fresh(), stand(0, 5), request(ACT_ART, 0), PUT(uint32_t, foe_, 0x138, ME), later(0.1), tick();
    CHECK(queued == 1, "the foe turned to them, and they still walk");
    fresh(), stand(0, 5), request(ACT_ART, 0), PUT(uint32_t, me_, 0x138, OTHER), later(0.1), tick();
    CHECK(!queued && !places[0].state, "held for a foe that isn't the target any more");
    fresh(), stand(0, 21);
    CHECK(!request(ACT_ART, 0), "held 21 m off a man-sized foe");
    PUT(uint32_t, ai_, MOVER + MODE, FOLLOW), PUT(float, ai_, MOVER + RADIUS, 97), stand(130, 60);
    CHECK(request(ACT_ART, 0), "not held 60 m from the middle of a giant, a short way from behind it");
    fresh(), stand(0, 18);
    CHECK(!request(ACT_ART, 0), "held for a walk of over 20 m");
    stand(11, 19);
    CHECK(request(ACT_ART, 1), "not held for a walk of under 20 m");
    fresh(), PUT(uint32_t, ai_, MOVER + MODE, FOLLOW), PUT(float, ai_, MOVER + RADIUS, 37), stand(130, 40), tick();
    PUT(uint32_t, ai_, MOVER + MODE, 0);
    CHECK(request(ACT_ART, 0), "between two orders of the game a big foe's size is forgotten");
    places[0].state = 0, PUT(uint32_t, me_, 0x138, OTHER), PUT(uint32_t, other_, 0x130, OTHER), PUT(uint32_t, other_, 0x138, FOE), tick();
    CHECK(!request(ACT_ART, 0), "a big foe's size counts for the next target");
    fresh(), stand(0, 5), PUT(uint16_t, me_, 0x28e, 0);
    CHECK(!request(ACT_ART, 0), "the leader's art is held");
    fresh(), stand(0, 5), PUT(uint8_t, me_, 0xb4, 3);
    CHECK(!request(ACT_ART, 0), "a Skell's art is held");
    fresh(), stand(0, 5), elsewhere = 1;
    CHECK(!request(ACT_ART, 0), "the art of another game's character is held");
    elsewhere = 0, request(ACT_ART, 0), elsewhere = 1, later(0.1), tick();
    CHECK(!walking(), "another game's character is sent somewhere");
    elsewhere = 0;
    fresh(), stand(0, 5), cpu.x[0] = at(ai_), cpu.x[1] = ACT_ART, cpu.x[2] = 0, cpu.x[30] = RT_RET_HOST;
    CHECK(!rt_squad_position_queue(&cpu), "our own request is held");
}

// The player switches mods in F1 > Mods in a fight. This one off: nobody is held or steered from there on. On again: the next art is
// held, and the old one is not sent.
static void idle(void) { PUT(uint32_t, ai_, MOVER + MODE, 0), later(0.1), tick(); }   // the game leaves the mover without an order
static void switched(void) {
    fresh(), stand(0, 5);
    CHECK(request(ACT_ART, 0), "not held");
    idle();
    CHECK(walking(), "held, and not sent anywhere");
    const int before = queued;
    mod_on = 0, mods_version++, idle();
    PUT(uint32_t, ai_, MOVER + MODE, 2), rt_squad_position_move(at(ai_) + MOVER);   // the script's own next order
    CHECK(!walking() && !live && !request(ACT_ART, 0), "switched off, and a member is still held or sent");
    later(6), idle();
    CHECK(queued == before, "switched off, and the held art is sent");
    mod_on = 1, mods_version++, idle();
    CHECK(queued == before && !walking(), "switched on again, and the old hold is back");
    CHECK(side_of(145) == BACK && request(ACT_ART, 0), "switched on in the game, and nothing is held");
    idle();
    CHECK(walking(), "switched on in the game, and nobody walks");

    // off once the art is sent again and still in the queue: the script's next act goes in
    stand(180, 5), later(1), tick(), PUT(uint32_t, ai_, Q_ACT, ACT_ART), PUT(uint32_t, ai_, Q_SLOT, 0);
    CHECK(places[0].state == 2 && request(192, 40), "not sent again, or the script's act takes its place");
    mod_on = 0, mods_version++, idle();
    CHECK(!places[0].state && !request(192, 40), "switched off, and the script's acts are still held");

    // the environment stands in for the switch, also after a change
    forced = "1", mods_version++, idle();
    CHECK(on, "XCX_POSITIONING=1, and the mod's switch counts");
    forced = "0", mod_on = 1, mods_version++, idle();
    CHECK(!on, "XCX_POSITIONING=0, and the mod's switch counts");
    forced = NULL, mods_version++, idle();

    // another mod off while this one stays on: its arts go, ours stay, and a hold ends
    fresh(), stand(0, 5);
    CHECK(side_of(2000) == SIDE && side_of(2001) == BACK && request(ACT_ART, 0), "the other mods' arts are not in the list");
    alone = 1, mods_version++, idle();
    CHECK(on && !side_of(2000) && !side_of(2001) && side_of(145) == BACK, "the arts of a mod that is off are still in the list");
    CHECK(!places[0].state && request(ACT_ART, 0), "a hold outlives the list it came from, or nothing is held after it");
    const int before2 = asked;
    for (int i = 0; i < 20; i++) idle();
    CHECK(asked == before2, "the mod is asked about with nothing changed");
    mods_version++, idle();
    CHECK(asked == before2 + 1, "a change is not asked about once");
}

// Off: the first step asks once, and after that no hook reads anything (1 is no address).
static void off(void) {
    fresh(), stand(0, 5), mod_on = 0, mods_version++;
    tick();
    CHECK(active == 0 && !request(ACT_ART, 0), "the mod is off, and a request is held");
    memset(&cpu, 0, sizeof cpu), cpu.x[0] = cpu.x[1] = 1;
    rt_squad_position_step(&cpu), rt_squad_position_move(1);
    CHECK(!rt_squad_position_queue(&cpu), "held with the mod off");
}

int main(void) {
    PUT(uint64_t, main_, HANDLES, at(table_));
    void *const who[] = {me_, foe_, other_};
    for (int i = 0; i < 3; i++) PUT(uint64_t, table_, (i + 1) * 0x18 + 0x10, at(who[i])), PUT(uint32_t, table_, (i + 1) * 0x18 + 0x20, 1);
    fresh();
    CHECK(!request(ACT_ART, 0), "held before the mod was asked about");
    tick();
    CHECK(active == 1 && on, "the mod is on, and the first battle step doesn't see it");
    arts(), ways(), holds(), switched(), off();
    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
