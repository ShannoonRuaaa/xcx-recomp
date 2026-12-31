// Host check of runtime/online_route.c (the Online options' routing table and the co-op add-on registration): a fake
// add-on registers, and each Online mode routes its options. Run by tests/online_route_test.py. No game files.
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "../runtime/online_route.c"

// ---- stubs for what online_route.c reaches
static const char *mode_setting, *owners_setting;
const char *cfg_get(const char *key) {
    if (!strcmp(key, "XCX_ONLINE_MODE")) return mode_setting;
    return NULL;
}
static int never_mod, asked;   // a mod that is not for co-op runs
int cat_coop_kept_out(void) { return asked++, never_mod; }
static int ext_session, own_room;   // an add-on's session is on; the built-in add-on is in a room or about to be
static unsigned card_wait;          // a card's wait is open
int online_ext_on(void) { return ext_session; }
int coop_addon_in_room(void) { return own_room; }
unsigned online_addon_wait(void) { return card_wait; }
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
const char *test_key(const char *key) { return !strcmp(key, "XCX_ONLINE_OWNERS") ? owners_setting : NULL; }
static const char *credited;   // credit_set's last "by" for Online mode Co-op
void credit_set(const char *key, const char *value, const char *by) {
    if (!strcmp(key, "ONLINE_MODE") && !strcmp(value, "coop")) credited = by;
}
static char last_log[512];
static int unknown_logged;   // the line for an online_mode that isn't one of the four
static char drop_log[512];   // the last line about options left out for a NULL handler
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_log, sizeof last_log, fmt, ap);
    va_end(ap);
    unknown_logged |= strstr(last_log, "is not off, simulated, coop or hybrid") != NULL;
    if (strstr(last_log, "without their handler")) snprintf(drop_log, sizeof drop_log, "%s", last_log);
}

static int fails;
// Simulated online's owner where it would serve an option: only the options this build answers (answered[]); the
// rest stay the game's.
#define SIMV(o) (answered[o] ? OWN_SIM : OWN_GAME)
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s (log: %s)\n", __FILE__, __LINE__, #c, last_log); fails++; } } while (0)

static void reset(const char *mode) {   // a fresh start: no add-on, the table not filled
    mode_now = -1, addon_on = 0, sealed = 0;
    memset(&addon, 0, sizeof addon);
    mode_setting = mode, owners_setting = NULL, credited = NULL;
}

static int fake_create(char *passcode, int passcode_cap) { snprintf(passcode, (size_t)passcode_cap, "ABC123"); return 1; }
static int fake_join(const char *passcode) { return !strcmp(passcode, "ABC123"); }
static int fake_friends(void) { return 1; }
static int left;
static void fake_leave(void) { left++; }
static int started;
static void fake_start(void) { started++; }

static const unsigned PRIVATE = 1u << OPT_FRIENDS | 1u << OPT_CREATE | 1u << OPT_PASSCODE;
static OnlineAddon fake(void) {
    OnlineAddon a = {sizeof(OnlineAddon), "test add-on", PRIVATE, fake_create, fake_join, fake_friends, fake_leave,
                     NULL, 0, NULL};
    return a;
}

int main(void) {
    // No add-on: Co-op and Hybrid run as Simulated; nothing to hand out.
    reset("coop");
    CHECK(!online_coop_available() && !online_addon());
    CHECK(online_route_apply() == 1);
    CHECK(online_mode() == ONLINE_SIMULATED);
    for (int o = 0; o < OPT_COUNT; o++) CHECK(online_owner(o) == SIMV(o));

    // A mod that is not for co-op: kept out of Co-op and Hybrid, whose mode stays so the cards can say why; not of the others.
    never_mod = 1;
    CHECK(online_kept_out(ONLINE_COOP) && online_kept_out(ONLINE_HYBRID));
    asked = 0;
    CHECK(!online_kept_out(ONLINE_OFF) && !online_kept_out(ONLINE_SIMULATED) && !asked);
    static const char *const modes[] = {"off", "simulated", "coop", "hybrid"};
    for (int m = 0; m < 4; m++) {
        reset(modes[m]);
        OnlineAddon there = fake();
        CHECK(online_addon_register(&there) == 1);
        online_route_apply();
        CHECK(online_mode() == m);
    }
    never_mod = 0;
    CHECK(!online_kept_out(ONLINE_COOP) && !online_kept_out(ONLINE_HYBRID));

    // In a room or about to be: a session of whichever add-on, the built-in one's room, or a card that waits for its answer.
    CHECK(!mod_room_on());
    ext_session = 1;
    CHECK(mod_room_on());
    ext_session = 0, own_room = 1;
    CHECK(mod_room_on());
    own_room = 0, card_wait = 3;
    CHECK(mod_room_on());
    card_wait = 0;
    CHECK(!mod_room_on());

    // Accepted: the copy holds every field, the handlers work through online_addon().
    reset("coop");
    OnlineAddon a = fake();
    CHECK(online_addon_register(&a) == 1);
    CHECK(online_coop_available());
    const OnlineAddon *got = online_addon();
    CHECK(got && got != &a && got->options == PRIVATE && !strcmp(got->name, "test add-on"));
    char code[8];
    CHECK(got && got->create(code, sizeof code) == 1 && got->join(code) == 1 && got->friends() == 1);
    if (got) got->leave();
    CHECK(left == 1);

    // One add-on at a time.
    OnlineAddon b = fake();
    b.name = "second";
    CHECK(online_addon_register(&b) == 0 && !strcmp(online_addon()->name, "test add-on"));

    // Co-op: what it registered is its own, the rest ours where simulated online answers it, else the game's.
    CHECK(online_route_apply() == 1);
    CHECK(online_mode() == ONLINE_COOP);
    for (int o = 0; o < OPT_COUNT; o++) CHECK(online_owner(o) == (PRIVATE & 1u << o ? OWN_EXT : SIMV(o)));

    // Late: once the table is filled, a registration is logged and ignored.
    reset("coop");
    CHECK(online_route_apply() == 1 && online_mode() == ONLINE_SIMULATED);   // no add-on yet: Simulated
    a = fake();
    CHECK(online_addon_register(&a) == 0 && !online_coop_available() && strstr(last_log, "after the Online mode"));
    CHECK(online_mode() == ONLINE_SIMULATED);

    // Hybrid: what it registered is its own, the rest ours. Only what it registered goes to it.
    reset("hybrid");
    a = fake();
    a.options = 1u << OPT_FRIENDS;
    CHECK(online_addon_register(&a) == 1);
    CHECK(online_route_apply() == 1 && online_mode() == ONLINE_HYBRID);
    for (int o = 0; o < OPT_COUNT; o++) CHECK(online_owner(o) == (o == OPT_FRIENDS ? OWN_EXT : SIMV(o)));

    // Hybrid keeps Quick Assignment's squad simulated: an add-on that registers Connect to Server, that card and
    // the squad's records too gets only the rest.
    reset("hybrid");
    a = fake();
    a.options = PRIVATE | 1u << OPT_CONNECT | 1u << OPT_QUICK | 1u << OPT_MEMBERS;
    CHECK(online_addon_register(&a) == 1);
    CHECK(online_route_apply() == 1);
    for (int o = 0; o < OPT_COUNT; o++) CHECK(online_owner(o) == (PRIVATE & 1u << o ? OWN_EXT : SIMV(o)));
    // ... while Co-op hands them over.
    reset("coop");
    a = fake();
    a.options = PRIVATE | 1u << OPT_CONNECT | 1u << OPT_QUICK | 1u << OPT_MEMBERS;
    CHECK(online_addon_register(&a) == 1);
    CHECK(online_route_apply() == 1 && online_owner(OPT_CONNECT) == OWN_EXT && online_owner(OPT_QUICK) == OWN_EXT &&
          online_owner(OPT_MEMBERS) == OWN_EXT && online_owner(OPT_TASKS) == OWN_SIM);
    // ... and one that serves all four of simulated online's options leaves its patch set off in Co-op.
    reset("coop");
    a = fake();
    a.options = PRIVATE | 1u << OPT_CONNECT | 1u << OPT_QUICK | 1u << OPT_MEMBERS | 1u << OPT_TASKS;
    CHECK(online_addon_register(&a) == 1);
    CHECK(online_route_apply() == 0 && online_owner(OPT_TASKS) == OWN_EXT);
    CHECK(online_addon_serves_squad());
    CHECK(!online_mode_uses_sim(ONLINE_COOP) && online_mode_uses_sim(ONLINE_HYBRID) && online_mode_uses_sim(ONLINE_SIMULATED) &&
          !online_mode_uses_sim(ONLINE_OFF));
    reset("coop");
    a = fake();
    a.options = PRIVATE | 1u << OPT_QUICK;
    CHECK(online_addon_register(&a) == 1 && !online_addon_serves_squad() && online_mode_uses_sim(ONLINE_COOP));

    // Simulated and Off: a registered add-on serves nothing.
    reset("simulated");
    a = fake();
    CHECK(online_addon_register(&a) == 1 && online_route_apply() == 1);
    for (int o = 0; o < OPT_COUNT; o++) CHECK(online_owner(o) == SIMV(o));
    reset("off");
    a = fake();
    CHECK(online_addon_register(&a) == 1 && online_route_apply() == 0);
    for (int o = 0; o < OPT_COUNT; o++) CHECK(online_owner(o) == OWN_GAME);

    // Size: an add-on built with a shorter struct (up to options) is read that far; its handlers read as NULL, so the
    // options that need them are left out and stay with the mode's other owner.
    reset("coop");
    a = fake();
    a.options = PRIVATE | 1u << OPT_QUICK;
    a.size = (unsigned)(offsetof(OnlineAddon, options) + sizeof a.options);
    CHECK(online_addon_register(&a) == 1);
    got = online_addon();
    CHECK(got && got->options == 1u << OPT_QUICK && !got->create && !got->join && !got->friends && !got->leave);
    CHECK(got && got->size == sizeof(OnlineAddon));
    CHECK(online_route_apply() == 1);
    for (int o = 0; o < OPT_COUNT; o++) CHECK(online_owner(o) == (o == OPT_QUICK ? OWN_EXT : SIMV(o)));

    // flags and start come after leave: an add-on built without them reads as no details screen, one built with them keeps both, a start
    // handler without the flag is dropped and a flag this build doesn't have is left out.
    reset("coop");
    a = fake();
    a.size = (unsigned)(offsetof(OnlineAddon, leave) + sizeof a.leave);
    a.flags = ONLINE_ADDON_DETAILS, a.start = fake_start;
    CHECK(online_addon_register(&a) == 1);
    got = online_addon();
    CHECK(got && got->leave == fake_leave && !got->flags && !got->start);
    reset("coop");
    a = fake();
    a.flags = ONLINE_ADDON_DETAILS, a.start = fake_start;
    CHECK(online_addon_register(&a) == 1);
    got = online_addon();
    CHECK(got && got->flags == ONLINE_ADDON_DETAILS && got->start == fake_start);
    if (got) got->start();
    CHECK(started == 1);
    reset("coop");
    a = fake();
    a.start = fake_start;
    CHECK(online_addon_register(&a) == 1 && !online_addon()->flags && !online_addon()->start);
    reset("coop");
    a = fake();
    a.flags = ONLINE_ADDON_DETAILS | 1u << 20, a.start = fake_start;
    CHECK(online_addon_register(&a) == 1 && online_addon()->flags == ONLINE_ADDON_DETAILS);

    // A handler left NULL takes only its own option out, and the log names it: create missing drops Create Private
    // Squad, join missing drops Play in Private Squad; Hybrid routes them as usual (the game's: simulated online
    // doesn't answer them).
    reset("hybrid");
    a = fake();
    a.create = NULL;
    drop_log[0] = 0;
    CHECK(online_addon_register(&a) == 1 && strstr(last_log, "registered") && online_addon()->options ==
          (1u << OPT_FRIENDS | 1u << OPT_PASSCODE));
    CHECK(strstr(drop_log, "left out: create (no create)") && !strstr(drop_log, "friends") && !strstr(drop_log, "join"));
    CHECK(online_route_apply() == 1);
    for (int o = 0; o < OPT_COUNT; o++)
        CHECK(online_owner(o) == (o == OPT_FRIENDS || o == OPT_PASSCODE ? OWN_EXT : SIMV(o)));
    reset("coop");
    a = fake();
    a.join = NULL, a.friends = NULL;
    drop_log[0] = 0;
    CHECK(online_addon_register(&a) == 1 && online_addon()->options == 1u << OPT_CREATE);
    CHECK(strstr(drop_log, "left out: friends (no friends) passcode (no join)"));
    // ... a NULL handler whose option isn't named drops nothing and logs nothing.
    reset("coop");
    a = fake();
    a.options = 1u << OPT_FRIENDS;
    a.create = NULL, a.join = NULL;
    drop_log[0] = 0;
    CHECK(online_addon_register(&a) == 1 && online_addon()->options == 1u << OPT_FRIENDS && !drop_log[0]);
    // ... and an add-on left with nothing still counts as present: Co-op applies, every option as in Simulated.
    reset("coop");
    a = fake();
    a.create = NULL, a.join = NULL, a.friends = NULL;
    CHECK(online_addon_register(&a) == 1 && online_addon()->options == 0 && strstr(last_log, "nothing"));
    CHECK(online_route_apply() == 1 && online_mode() == ONLINE_COOP);
    for (int o = 0; o < OPT_COUNT; o++) CHECK(online_owner(o) == SIMV(o));

    // The add-on's credit becomes Online mode Co-op's; an add-on built before the field, or without one, gives none.
    reset("coop");
    a = fake();
    a.credit = "m90403|WarpedEdge";
    CHECK(online_addon_register(&a) == 1 && credited && !strcmp(credited, "m90403|WarpedEdge"));
    reset("coop");
    a = fake();
    a.credit = "m90403";
    a.size = (unsigned)offsetof(OnlineAddon, credit);
    CHECK(online_addon_register(&a) == 1 && !credited && !online_addon()->credit);
    reset("coop");   // a size that ends inside the pointer gives none either
    a = fake();
    a.credit = "m90403";
    a.size = (unsigned)(offsetof(OnlineAddon, credit) + sizeof a.credit / 2);
    CHECK(online_addon_register(&a) == 1 && !credited && !online_addon()->credit);
    reset("coop");
    a = fake();
    CHECK(online_addon_register(&a) == 1 && !credited);

    // ... one without its options, or none at all, is refused.
    reset("coop");
    a = fake();
    a.size = (unsigned)offsetof(OnlineAddon, options);
    CHECK(online_addon_register(&a) == 0 && !online_coop_available());
    CHECK(online_addon_register(NULL) == 0 && !online_coop_available());

    // ... one built with a longer struct (a later version) is read up to the fields this build knows.
    reset("coop");
    struct { OnlineAddon a; void *later; } big = {fake(), &big};
    big.a.size = sizeof big;
    CHECK(online_addon_register(&big.a) == 1 && online_addon()->leave == fake_leave);

    // Options this build doesn't have are left out.
    reset("coop");
    a = fake();
    a.options = PRIVATE | 1u << 30;
    CHECK(online_addon_register(&a) == 1 && online_addon()->options == PRIVATE);

    // The test key still overrides single options after the add-on's routing.
    reset("hybrid");
    a = fake();
    CHECK(online_addon_register(&a) == 1);
    owners_setting = "create:game";
    online_route_apply();
    CHECK(online_owner(OPT_CREATE) == OWN_GAME && online_owner(OPT_FRIENDS) == OWN_EXT && online_owner(OPT_QUICK) == OWN_SIM);

    // A game build without the patch set: Off, the add-on let go, a later one refused.
    reset("coop");
    a = fake();
    CHECK(online_addon_register(&a) == 1);
    online_route_close();
    CHECK(online_mode() == ONLINE_OFF && !online_addon() && !online_coop_available());
    a = fake();
    CHECK(online_addon_register(&a) == 0 && !online_addon());
    for (int o = 0; o < OPT_COUNT; o++) CHECK(online_owner(o) == OWN_GAME);

    // No online_mode, or one that isn't one of the four: Off, the row's default (logged when it was set to
    // something else); the menu row (online_mode_setting) shows what a start runs.
    reset(NULL);
    unknown_logged = 0;
    CHECK(online_mode_setting() == ONLINE_OFF);
    CHECK(online_route_apply() == 0 && online_mode() == ONLINE_OFF && !unknown_logged);
    for (int o = 0; o < OPT_COUNT; o++) CHECK(online_owner(o) == OWN_GAME);
    reset("bogus");
    CHECK(online_mode_setting() == ONLINE_OFF);
    unknown_logged = 0;
    CHECK(online_route_apply() == 0 && online_mode() == ONLINE_OFF && unknown_logged);
    reset("hybrid");
    CHECK(online_mode_setting() == ONLINE_HYBRID);   // as set: the add-on check is online_route_apply's

    if (fails) return 1;
    printf("ok: online_route.c registration and routing\n");
    return 0;
}
