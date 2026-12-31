// runtime/game_watch.c on its own, for tests/game_watch_test.py: the events it tells, the family of a defeat, and the
// watch standing still while nobody listens. No game files: the game's memory
// is a buffer laid out at the offsets the watch reads.
#include <stdio.h>
#include <stdlib.h>
#include "../runtime/game_watch.c"

static int fails, listened, world = 1;
static uint32_t loads, zone;
static float pos[3];
static int here = 1;
uint32_t mod_state_save_loads(void) { return loads; }
int rt_world_loaded(void) { return world; }
static uint64_t now_ns;
uint64_t kern_now_ns(void) { return now_ns; }
uint32_t dev_warp_zone(void) { return zone; }
int dev_warp_player_pos(float p[3]) {
    if (here) memcpy(p, pos, sizeof pos);
    return here;
}
static uint8_t *mem;   // the module's image, up to the wipe state's pointer
static uint8_t gdata[0x92000], wipe[0x20];
static RtLoaded mod;
const RtLoaded *ldr_module(int i) { return i ? NULL : &mod; }
int mod_events_listened(uint32_t kind) { (void)kind; return listened; }

// What was told, in order, with the event's first two values.
static char told[512];
static void note(char who, uint32_t kind, const uint32_t *a) {
    char s[48];
    snprintf(s, sizeof s, "%c%u:%u,%u ", who, kind, a ? a[0] : 0, a ? a[1] : 0);
    strncat(told, s, sizeof told - strlen(told) - 1);
}
void mod_event_fire(uint32_t kind, const uint32_t *a, int n) { note('M', kind, n ? a : NULL); }

#define WANT(cond, ...) do { if (!(cond)) fails++, printf("FAIL line %d: ", __LINE__), printf(__VA_ARGS__), puts(""); } while (0)
#define TOLD(s) do { WANT(!strcmp(told, s), "told \"%s\", wanted \"%s\"", told, s); told[0] = 0; } while (0)

static void set_stats(uint32_t fast_travels, uint32_t wiped) {
    memcpy(gdata + GW_STATS + (GW_FAST_TRAVEL - 512) * 4, &fast_travels, 4);
    memcpy(wipe + 0x10, &wiped, 4);
}
// A present: time moves on by a frame
static void present_after(uint32_t ms) { now_ns += ms * 1000000ull, game_watch_update(); }
static void present(void) { now_ns += 16666667ull, game_watch_update(); }
static void map_jump(void) { Cpu c = {0}; rt_watch_jump(&c); }

int main(void) {
    mem = calloc(1, GW_WIPE_STATE + 8);
    if (!mem) return 2;
    mod.base = (uint64_t)(uintptr_t)mem;
    const uint64_t gd = (uint64_t)(uintptr_t)gdata, ws = (uint64_t)(uintptr_t)wipe;
    memcpy(mem + GW_DATA, &gd, 8), memcpy(mem + GW_WIPE_STATE, &ws, 8);
    zone = 1501;

    // nobody listens: nothing is read or told, and a map jump is not even noted
    set_stats(3, 0), present();
    set_stats(4, GW_WIPE_BIT), present();
    map_jump();
    WANT(!game_watch_running() && !game_watch_jumping(), "running with nobody listening");
    zone = 1601, present();
    TOLD("");

    // a mod listens: the first values are taken in, then a rise, a wipe turning on (once), and nothing more
    listened = 1, zone = 1501;
    present();
    TOLD("");
    set_stats(5, 0), present();
    TOLD("M4:0,0 ");
    set_stats(5, GW_WIPE_BIT), present(), present();
    TOLD("M5:0,0 ");
    set_stats(5, 0), present();
    TOLD("");

    // a map jump that lands in another zone: zone.moved with where it landed and where it started
    map_jump(), present();
    WANT(game_watch_jumping(), "the jump was not noted");
    zone = 0, here = 0, present();             // the load
    zone = 1601, here = 1, present();
    TOLD("M6:1601,1501 ");
    WANT(!game_watch_jumping(), "the jump is still under way");
    // one that lands where it started is no move; a border walked later is not taken for it
    map_jump(), present(), zone = 0, here = 0, present(), zone = 1601, here = 1, present();
    for (int i = 0; i < 70; i++) present();    // settled
    zone = 1701, present();
    TOLD("");
    // behind a door the zone id can follow 30 frames late: told however long those frames take, slow ones or one hitch
    map_jump(), present(), here = 0, present(), here = 1, present();
    for (int i = 0; i < 29; i++) present_after(50);
    TOLD("");
    zone = 1601, present();
    TOLD("M6:1601,1701 ");
    map_jump(), present(), here = 0, present(), here = 1, present();
    for (int i = 0; i < 29; i++) present_after(i == 15 ? 1500 : 16);
    zone = 1701, present();
    TOLD("M6:1701,1601 ");
    // at a high rate many frames are little time: 400 ms is not settled yet
    map_jump(), present(), here = 0, present(), here = 1, present();
    for (int i = 0; i < 100; i++) present_after(4);
    zone = 1601, present();
    TOLD("M6:1601,1701 ");
    // away again after the landing: the second landing gets its whole wait
    map_jump(), present(), here = 0, present(), here = 1, present();
    for (int i = 0; i < 40; i++) present();
    here = 0, present(), here = 1, present();
    for (int i = 0; i < 29; i++) present_after(50);
    zone = 1701, present();
    TOLD("M6:1701,1601 ");
    // at a low rate too a jump that stayed in its zone ends, and a border walked later is no move
    map_jump(), present(), here = 0, present(), here = 1, present();
    for (int i = 0; i < 70; i++) present_after(50);
    WANT(!game_watch_jumping(), "the jump never ends at a low rate");
    zone = 1601, present();
    TOLD("");
    // one from before a save load is dropped
    map_jump(), present(), loads++, zone = 0, here = 0, present(), zone = 1501, here = 1, present();
    TOLD("");

    // coming into New LA from the field, and not between its districts or on the way out
    zone = 1501, present(), zone = 1001, present();
    TOLD("M7:1001,1501 ");
    zone = 1101, present(), zone = 1501, present(), zone = 0, present(), zone = 1401, present();
    TOLD("M7:1401,1501 ");

    // the family the game counted an enemy under, for that enemy's report
    {
        static uint8_t enemy[GW_COUNTS + 2][0x3d70];
        Cpu c = {0};
        int counted = 7;
        for (int i = 0; i < GW_COUNTS + 2; i++) {
            const uint16_t fam = (uint16_t)(610 + i);
            memcpy(enemy[i] + GW_FAMILY_AT, &fam, 2);
        }
#define PART(i) ((uint64_t)(uintptr_t)enemy[i])
#define COUNT(i) (c.x[0] = PART(i), rt_watch_family(&c))
#define REPORT(i) (rt_watch_dying(PART(i)), game_watch_family_take(&counted))
        COUNT(0);
        WANT(REPORT(0) == 610 && counted == 1, "the family");
        WANT(REPORT(0) == 0 && !counted, "taken once");
        COUNT(0), COUNT(1), COUNT(2);   // one blow for three, and one that another player's blow ended among their reports
        WANT(REPORT(1) == 611 && counted, "the second of three first");
        WANT(REPORT(3) == 0 && !counted, "one that was not counted");
        WANT(REPORT(0) == 610 && counted, "the first");
        WANT(REPORT(2) == 612 && counted, "the third");
        COUNT(0);   // never reported
        WANT(REPORT(1) == 0 && !counted, "a count without a report went to another enemy");
        loads++;
        WANT(REPORT(0) == 0 && !counted, "a count from before a load, reported right after it");
        COUNT(0), loads++, COUNT(1);
        WANT(REPORT(0) == 0 && !counted && REPORT(1) == 611, "a count from before a load");
        for (int i = 0; i < GW_COUNTS + 2; i++) COUNT(i), COUNT(i);
        WANT(REPORT(0) == 0 && REPORT(1) == 0 && REPORT(2) == 612 && REPORT(GW_COUNTS + 1) == 610 + GW_COUNTS + 1, "the newest are kept");
        memset(enemy[0] + GW_FAMILY_AT, 0, 2), COUNT(0);
        WANT(REPORT(0) == 0 && counted, "counted, without a family");
        c.x[0] = 0, rt_watch_family(&c), rt_watch_dying(0);
        WANT(game_watch_family_take(&counted) == 0 && !counted, "without an enemy");
        COUNT(4);
        WANT(game_watch_family_take(&counted) == 0 && !counted, "a report that no death came before");
    }

    // nobody listens again: travels made then are not told once a listener is back; the title stops it too
    listened = 0, present();
    set_stats(9, 0), present();
    listened = 1, present();
    TOLD("");
    world = 0, map_jump(), present(), world = 1;
    zone = 1601, present();
    TOLD("");

    printf("%s: %d failure(s)\n", fails ? "FAIL" : "ok", fails);
    free(mem);
    return fails != 0;
}
