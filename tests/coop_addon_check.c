// The built-in co-op add-on (runtime/coop_addon.c, docs/sim-online/addon.md) with the host around it replaced: the
// settings, the log, the add-on registration, the cards' waits and reports, the toast and online_ext_session are in
// this file, so each case says what the screens and the log were told. The session, the transport and its loopback
// backend are the real ones: the other members of a room are sessions this file opens beside the add-on's.
// tests/coop_addon_test.py builds it with the platform file of the system it runs on.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// the clipboard is this file's: a test leaves the computer's alone
#define plat_clipboard_set test_clipboard_set
// and the add-on's session runs on the real transport behind this file's, which can lose the room for it
#include "../runtime/coop_session.h"
CoopSession *test_session_new(const CoopSessionTransport *transport, void *context);
#define coop_session_new test_session_new
#include "../runtime/coop_addon.c"
#undef coop_session_new
CoopSession *coop_session_new(const CoopSessionTransport *transport, void *transport_context);

// Not 0: the add-on's transport reports its room as ended for this reason at its next poll, as it does when the
// creator is killed (COOP_TP_NO_ANSWER) or a close was missed (COOP_HUB_NOT_MEMBER); what the room said is not heard.
static unsigned lose_reason;
static void *seam_open(void *context, const CoopTpConfig *config) { (void)context; return coop_tp_open(config); }
static int seam_send(void *tp, unsigned dst, unsigned kind, const void *bytes, size_t size) {
    return coop_tp_send(tp, dst, kind, bytes, size);
}
static unsigned seam_budget(const void *tp, unsigned dst) { return coop_tp_budget(tp, dst); }
static void seam_poll(void *tp, CoopTpPoll callback, void *context) {
    if (!lose_reason) {
        coop_tp_poll(tp, callback, context);
        return;
    }
    CoopTpEvent end = {.type = COOP_TP_ENDED, .reason = (uint8_t)lose_reason};
    lose_reason = 0;
    callback(context, &end);
}
static void seam_close(void *tp) { coop_tp_close(tp); }
static unsigned seam_port(const void *tp) { return coop_tp_port(tp); }
static unsigned seam_generation(const void *tp) { return coop_tp_generation(tp); }
CoopSession *test_session_new(const CoopSessionTransport *transport, void *context) {
    static const CoopSessionTransport seam = {seam_open,  seam_send, seam_budget,    seam_poll,
                                              seam_close, seam_port, seam_generation};
    (void)transport, (void)context;
    return coop_session_new(&seam, NULL);
}

// The sockets are this file's too: every one is opened on 127.0.0.1, so no case listens on the computer's network (a
// socket on all of them makes Windows ask whoever runs the check to let it through the firewall, for each new build
// of it). "This computer's address" is one kept for documentation (RFC 5737), the same on every computer, so the
// invite that adds it is checked everywhere. A datagram from a loopback socket to another address never leaves the
// computer; the transport ignores the failed send, as it ignores a send nobody answers.
#define plat_udp_open udp_open_any
#define plat_udp_own_ip4 udp_own_ip4_any
#define plat_udp_send udp_send_any
#include "../runtime/platform/udp.c"
#undef plat_udp_open
#undef plat_udp_own_ip4
#undef plat_udp_send
// A creator that falls silent: what is opened while `recording` is kept (a session's two sockets, its own and its
// hub's), and while `muted` is set nothing sent from those goes out.
static int recording;
static PlatUdp *silent_socket[2];
static int silent_sockets;
static atomic_int muted;
PlatUdp *plat_udp_open(uint32_t ip4, uint16_t port, size_t buffer) {
    PlatUdp *u = udp_open_any(ip4 ? ip4 : PLAT_UDP_LOCALHOST, port, buffer);
    if (recording && silent_sockets < 2) silent_socket[silent_sockets++] = u;
    return u;
}
int plat_udp_send(PlatUdp *u, uint64_t to, const void *bytes, size_t n) {
    if (atomic_load(&muted) && (u == silent_socket[0] || u == silent_socket[1])) return 1;
    return udp_send_any(u, to, bytes, n);
}
uint32_t plat_udp_own_ip4(void) { return 0xc0000201u; }   // 192.0.2.1

// the game adapter, as this file plays it: what the add-on told it
static int game_registered, game_rooms, game_station, game_members, game_messages, game_message_from, game_message_kind;
static int game_message_byte;
int coop_game_register(const char *owner) { return game_registered += !strcmp(owner, "co-op"); }
static unsigned couch_port;   // the room coop_couch.c was told of, for a second player on this computer
void coop_couch_room(unsigned port) { couch_port = port; }
void coop_game_room(int on, unsigned station) { game_rooms += on ? 1 : -1, game_station = (int)station, game_members = 0; }
void coop_game_member(const CoopPeer *peer, int joined) { (void)peer, game_members += joined ? 1 : -1; }
void coop_game_message(const CoopPeer *from, unsigned kind, const uint8_t *bytes, size_t size) {
    game_messages++, game_message_from = from->station, game_message_kind = (int)kind;
    game_message_byte = size ? bytes[0] : -1;
}

static int failures, checks;
#define CHECK(cond, ...)                                                                                              \
    do {                                                                                                              \
        checks++;                                                                                                     \
        if (!(cond)) {                                                                                                \
            failures++;                                                                                               \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                               \
            printf(__VA_ARGS__);                                                                                      \
            printf("\n");                                                                                             \
        }                                                                                                             \
    } while (0)

// A check inside the host's functions: it fails the test like CHECK, but is not counted, since how often the add-on
// calls the host depends on the order in which the hub hears the games.
#define MUST(cond, ...)                                                                                               \
    do {                                                                                                              \
        if (!(cond)) {                                                                                                \
            failures++;                                                                                               \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                               \
            printf(__VA_ARGS__);                                                                                      \
            printf("\n");                                                                                             \
        }                                                                                                             \
    } while (0)

// ---- the host, as this file plays it

// The log since the last host_clear, one line after the other.
static char logged[16384];
void rt_log(const char *fmt, ...) {
    size_t n = strlen(logged);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(logged + n, sizeof logged - n, fmt, ap);
    va_end(ap);
    n = strlen(logged);
    if (n + 1 < sizeof logged) logged[n] = '\n', logged[n + 1] = 0;
}
static int log_has(const char *text) { return strstr(logged, text) != NULL; }

static char clipboard[128];
int test_clipboard_set(const char *utf8) { return snprintf(clipboard, sizeof clipboard, "%s", utf8) > 0; }

static const char *set_addon, *set_port, *set_start, *set_network, *set_address, *set_secret, *set_players;
const char *cfg_get(const char *name) {
    if (!strcmp(name, "XCX_COOP_ADDON")) return set_addon;
    if (!strcmp(name, "XCX_COOP_PORT")) return set_port;
    if (!strcmp(name, "XCX_COOP_START")) return set_start;
    if (!strcmp(name, "XCX_COOP_NETWORK")) return set_network;
    if (!strcmp(name, "XCX_COOP_ADDRESS")) return set_address;
    if (!strcmp(name, "XCX_COOP_SECRET")) return set_secret;
    return NULL;
}
// The two settings the add-on reads with their defaults: NULL or empty here stands for the row's "1" and "2".
const char *cfg_value(const char *name) {
    if (!strcmp(name, "XCX_COOP_ADDON")) return set_addon && *set_addon ? set_addon : "1";
    MUST(!strcmp(name, "XCX_COOP_PLAYERS"), "cfg_value(%s)", name);
    return set_players ? set_players : "2";
}

static int kept_out;   // a mod that is not for co-op runs
static int asked_outside;   // it was asked while a mod switched on now would not have seen that a room is coming (mod_room.h)
int online_kept_out(int mode) {
    asked_outside += !coop_addon_in_room();
    return kept_out && mode == ONLINE_COOP;
}
static OnlineAddon kept;            // the registration, as online_route.c keeps it
static int kept_on, registrations;
static const OnlineAddon *other_addon;   // an add-on that registered before ours
static int accept_registration = 1;
int online_addon_register(const OnlineAddon *a) {
    registrations++;
    if (!accept_registration) return 0;
    kept = *a;
    kept_on = 1;
    return 1;
}
const OnlineAddon *online_addon(void) { return other_addon ? other_addon : kept_on ? &kept : NULL; }

static int mode = ONLINE_COOP;
int online_mode(void) { return mode; }

static unsigned wait_now;           // the card's open wait
unsigned online_addon_wait(void) { return wait_now; }

// What the add-on told the screens, in order: "D<wait>:<passcode>:<mode>:<label>:<status>" for a report with
// details, "F<wait>:<text>" ("F<wait>:(the game's)" for no text) and "K<wait>" for a plain report, "T:<text>" for a toast, "S:<status>" for a status,
// "E1" and "E0" for online_ext_session.
static char told[4096];
static int details_open;            // the details screen is open: a status is accepted
static int details_later;           // the answer leaves the screen closed (it opens some frames later in the game)
static int session_on, sessions_begun;
static void tell(const char *fmt, ...) {
    size_t n = strlen(told);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(told + n, sizeof told - n, fmt, ap);
    va_end(ap);
    n = strlen(told);
    if (n + 1 < sizeof told) told[n] = ' ', told[n + 1] = 0;
}
int online_addon_report(unsigned wait, int ok, const char *text) {
    if (!wait || wait != wait_now) return 0;
    if (ok) tell("K%u", wait);
    else tell("F%u:%s", wait, text ? text : "(the game's)");
    wait_now = 0;
    return 1;
}
int online_addon_report_details(unsigned wait, const OnlineAddonDetails *d) {
    if (!wait || wait != wait_now) return 0;
    tell("D%u:%s:%d:%s:%s", wait, d->passcode ? d->passcode : "", d->mode, d->label ? d->label : "",
         d->status ? d->status : "");
    MUST(!d->passcode || (strlen(d->passcode) >= 1 && strlen(d->passcode) <= ONLINE_ADDON_PASSCODE_MAX &&
                          (strlen(d->passcode) > ONLINE_ADDON_FIELD_MAX) == (d->field != NULL)),
         "the passcode %s fits the screen's field, or the field has words", d->passcode);
    MUST(!d->field || strlen(d->field) <= ONLINE_ADDON_FIELD_MAX, "and the words fit");
    MUST(!d->label || strlen(d->label) <= ONLINE_ADDON_LABEL_MAX, "the label fits");
    MUST(!d->status || strlen(d->status) <= ONLINE_ADDON_STATUS_MAX, "the status fits");
    wait_now = 0;
    details_open = !details_later;
    return 1;
}
int online_addon_details_status(const char *status) {
    MUST(strlen(status) >= 1 && strlen(status) <= ONLINE_ADDON_STATUS_MAX, "the status %s fits", status);
    if (!details_open) return 0;
    tell("S:%s", status);
    return 1;
}
// The text catalog (runtime/ui_text.c) in English: the add-on takes its words on the game's screens from it. The catalog's
// own entries and their fit in each language's rows are checked by tests/native_ui (message_text_test.c).
const char *ui_text(UiTextId id) {
    switch (id) {
    case UI_COOP_KEPT_OUT: return "Kept out.";
    case UI_COOP_SQUAD_FULL: return "The squad is full.";
    case UI_COOP_REMOVED: return "You were removed from the squad.";
    case UI_COOP_ENDED: return "The squad has ended.";
    case UI_COOP_PLAYERS: return "Players:";
    case UI_COOP_COPIED: return "Copied";
    case UI_COOP_RESTARTING: return "The squad is restarting.";
    case UI_COOP_YOURS: return "The squad is now yours.";
    case UI_COOP_PORT_BUSY: return "Port %u is in use or blocked.";
    default: return "";
    }
}
// The toast on the field (mod_events.c): "A:<text>".
int mod_action_toast(const char *owner, const char *text) {
    MUST(!strcmp(owner, "co-op") && strlen(text) >= 1 && strlen(text) < MOD_ACT_TEXT, "the field toast fits: %s", text);
    tell("A:%s", text);
    return 1;
}
// The passcode of a room made again, for the details screen: "P:<passcode>", "P:" to forget it.
static char session_passcode[ONLINE_ADDON_PASSCODE_MAX + 1];
void online_addon_session_passcode(const char *passcode) {
    snprintf(session_passcode, sizeof session_passcode, "%s", passcode);
    tell("P:%s", passcode);
}
int online_addon_toast(const char *text) {
    MUST(strlen(text) >= 1 && strlen(text) <= 46, "the toast fits: %s", text);
    tell("T:%s", text);
    return 1;
}
void online_ext_session(int on) {
    MUST(on != session_on, "online_ext_session(%d) is a change", on);
    session_on = on;
    sessions_begun += on;
    tell("E%d", on);
}

void rt_mods_shutdown(void) {}      // the rest of the game's one call into the platform file's exit path

static void host_clear(void) { logged[0] = 0, told[0] = 0; }

// A new run of the game: the add-on as it is before coop_addon_init, and the host with nothing registered.
static void new_run(const char *addon, const char *port, const char *start) {
    coop_addon_close();
    memset(&g, 0, sizeof g);
    memset(&kept, 0, sizeof kept);
    kept_on = registrations = 0;
    other_addon = NULL;
    accept_registration = 1;
    mode = ONLINE_COOP;
    wait_now = 0;
    details_open = details_later = session_on = sessions_begun = 0;
    set_addon = addon, set_port = port, set_start = start, set_network = set_address = set_secret = NULL;
    set_players = "4";  // most cases fill a room of four; test_capacity takes the default
    clipboard[0] = 0;
    session_passcode[0] = 0;
    lose_reason = 0;
    restart_ms = 4000, address_ms = 100;
    // short periods, so a member that is lost and a room that never answers are seen in a second
    addon_times = (CoopTpConfig){.alive_ms = 50, .loss_ms = 700, .hold_ms = 100};
    host_clear();
}

// ---- the other games of a room: sessions on the real transport

enum { OTHERS = 4 };
static CoopSession *other[OTHERS];
static void others_poll(void) {
    for (int i = 0; i < OTHERS; i++)
        if (other[i]) coop_session_poll(other[i]);
}
static CoopSession *other_new(int i) {
    if (!other[i]) other[i] = coop_session_new(NULL, NULL);
    return other[i];
}
static void others_free(void) {
    for (int i = 0; i < OTHERS; i++)
        if (other[i]) coop_session_free(other[i]), other[i] = NULL;
}
static CoopTpConfig other_config(unsigned port) {
    CoopTpConfig c = {.backend = COOP_TP_LOOPBACK, .capacity = COOP_MAX_PEERS, .port = (uint16_t)port,
                      .alive_ms = 50, .loss_ms = 700, .hold_ms = 100};
    return c;
}

// Polls the add-on and the other games until done() or five seconds.
static int until(int (*done)(void)) {
    for (uint64_t t0 = plat_now_ms(); plat_now_ms() - t0 < 5000; plat_sleep_ms(2)) {
        coop_addon_poll();
        others_poll();
        if (done()) return 1;
    }
    return 0;
}
static int addon_active(void) { return g.session && coop_session_state(g.session) == COOP_SESSION_ACTIVE; }
static int addon_idle(void) { return !g.session || coop_session_state(g.session) == COOP_SESSION_IDLE; }
static unsigned want_count;
static int addon_counts(void) { return addon_active() && coop_roster_count(g.session) == want_count; }
static int other0_active(void) { return coop_session_state(other[0]) == COOP_SESSION_ACTIVE; }
static int other0_knows_two(void) { return other0_active() && coop_roster_count(other[0]) == 2; }
static int two_active(void) { return other0_active() && coop_session_state(other[1]) == COOP_SESSION_ACTIVE; }
static int count_is(unsigned n) { return want_count = n, until(addon_counts); }

static unsigned third_reason;
static void third_hears(void *context, int started, unsigned reason) {
    (void)context;
    if (!started) third_reason = reason;
}
static int third_ended(void) { return third_reason != 0; }

// ---- the cases

// With coop_addon 0 nothing registers and the poll does nothing; unset or empty it registers, as the row's default 1
// says. With another add-on there first, ours stays out.
static void test_not_asked(void) {
    new_run("0", NULL, "create");
    coop_addon_init();
    CHECK(!registrations && !g.registered, "coop_addon 0 registers nothing");
    for (int k = 0; k < 3; k++) coop_addon_poll();
    CHECK(!g.session && !logged[0] && !told[0], "and a poll does nothing, coop_start included");
    const char *unset[] = {NULL, ""};
    for (int i = 0; i < 2; i++) {
        new_run(unset[i], NULL, NULL);
        coop_addon_init();
        CHECK(registrations == 1 && g.registered == 1, "coop_addon %s registers: the default is on",
              unset[i] ? "empty" : "unset");
        for (int k = 0; k < 3; k++) coop_addon_poll();
        CHECK(!g.session && !logged[0] && !told[0], "and with no card or setting nothing starts");
    }
    new_run("1", NULL, "create");
    static const OnlineAddon lua = {.size = sizeof lua, .name = "a mod's add-on"};
    other_addon = &lua;
    coop_addon_init();
    CHECK(!registrations && !g.registered && log_has("another add-on registered first"),
          "another add-on keeps the place");
    coop_addon_poll();
    CHECK(!g.session && !told[0], "and nothing is started");
    new_run("1", NULL, "create");
    accept_registration = 0;   // the Online mode had applied, or the table refused it
    coop_addon_init();
    CHECK(registrations == 1 && !g.registered, "a refused registration");
    coop_addon_poll();
    CHECK(!g.session && !told[0], "starts nothing");
}

static void test_registration(void) {
    new_run("1", NULL, NULL);
    coop_addon_init();
    CHECK(registrations == 1 && g.registered == 1, "registered once");
    CHECK(kept.size == sizeof kept && !strcmp(kept.name, "co-op"), "size and name");
    CHECK(kept.options == (1u << OPT_CREATE | 1u << OPT_PASSCODE),
          "serves create and passcode only (%#x)", kept.options);
    CHECK(kept.create && kept.join && kept.leave && !kept.friends, "handlers for what it serves");
    CHECK(kept.flags == ONLINE_ADDON_DETAILS && kept.start, "a details screen with Start");
    CHECK(!kept.credit, "no credit of its own: the row file's line stands");
    for (int k = 0; k < 3; k++) coop_addon_poll();
    CHECK(!g.session && !told[0] && !logged[0], "no room until a card or a setting asks");
    CHECK(kept.join("") == 0, "the join card with a session up, and none is: 0");
    kept.leave();
    kept.start();
    CHECK(!g.session && !told[0] && !logged[0], "leave and Start with no room do nothing");
}

// While a mod that is not for co-op runs, no room is made or joined, by a card or by the setting coop_start, and a card is told why.
static void test_kept_out(void) {
    new_run("1", NULL, NULL);
    coop_addon_init();
    kept_out = 1, asked_outside = 0;
    char passcode[ONLINE_ADDON_PASSCODE_MAX + 1] = "x";
    wait_now = 7;
    CHECK(kept.create(passcode, sizeof passcode) == 0 && !passcode[0] && !g.session, "no room is made");
    CHECK(asked_outside == 1 && !coop_addon_in_room(), "asked as one that is opening, and it is none after the no");   // the other: for the log line, after it
    CHECK(strstr(told, "7") && strstr(told, "Kept out"), "the card's wait gets the reason: %s", told);
    CHECK(log_has("not for co-op") && !log_has("could not be opened"), "the log has the reason, not a port's: %s", logged);
    host_clear();
    wait_now = 8;
    CHECK(kept.join("12345") == 0 && !g.session && strstr(told, "Kept out"), "nor joined: %s", told);
    wait_now = 0;
    const char *starts[] = {"create", "12345"};
    for (int i = 0; i < 2; i++) {
        new_run("1", NULL, starts[i]);
        coop_addon_init();
        kept_out = 1;
        for (int k = 0; k < 3; k++) coop_addon_poll();
        CHECK(!g.session && !told[0] && log_has("not for co-op") && !log_has("failed"), "coop_start %s: %s", starts[i], logged);
        host_clear();
        coop_addon_poll();
        CHECK(!logged[0], "asked once, not at every poll: %s", logged);
    }
    kept_out = 0;
    new_run("1", NULL, "create");
    coop_addon_init();
    coop_addon_poll();
    CHECK(coop_addon_in_room(), "in a room from the moment it is asked for");
    CHECK(until(addon_active) && coop_addon_in_room(), "without such a mod the room comes up");
    kept.leave();
    CHECK(addon_idle() && !coop_addon_in_room(), "and ends");
}

// The create card: the wait is answered with the room's passcode once the room is up, the session is told on, other
// games join and leave by that passcode, and Leave ends it.
static void test_create_card(void) {
    new_run("1", NULL, NULL);
    coop_addon_init();
    char passcode[ONLINE_ADDON_PASSCODE_MAX + 1] = "x";
    wait_now = 7;
    CHECK(kept.create(passcode, sizeof passcode) == 2, "create answers pending");
    unsigned port = (unsigned)atoi(passcode);
    CHECK(port >= 1 && port <= 65535 && port == g.port, "the buffer has the room's port (%s)", passcode);
    CHECK(!told[0] && wait_now == 7, "nothing is told before the room is up");
    CHECK(log_has("coop: creating a room on port"), "the log says so");
    CHECK(kept.join("") == 0, "the join card's question while the room is still being made: not in a session yet");
    CHECK(until(addon_active), "the room comes up");
    char want[128];
    snprintf(want, sizeof want, "D7:%s:%d:Players::1 / 4 E1 ", passcode, ONLINE_ADDON_MODE_DEFAULT);
    CHECK(!strcmp(told, want), "the wait's answer, then the session on: %s", told);
    CHECK(couch_port == g.port, "a room on this computer is told to coop_couch.c");
    couch_port = 0;
    CHECK(log_has("coop: session started: room on port") &&
          log_has("this game is peer 1 at station 1, the owner is peer 1"),
          "the start in the log: %s", logged);
    CHECK(kept.join("") == 1, "the join card with the session up: this game is in it");
    char second[ONLINE_ADDON_PASSCODE_MAX + 1];
    wait_now = 8;
    CHECK(kept.create(second, sizeof second) == 0 && !second[0] && log_has("create refused"), "no second room");
    CHECK(kept.join("12345") == 0 && log_has("join refused: this game is already in the room"),
          "and no join elsewhere");
    wait_now = 0;

    host_clear();
    CoopTpConfig c = other_config(port);
    CHECK(coop_session_join(other_new(0), &c) && coop_session_join(other_new(1), &c), "two games join by the passcode");
    CHECK(count_is(3) && until(two_active), "the add-on's roster has them");
    CHECK(log_has("joined at station 2") && log_has("joined at station 3") && log_has("3 in the room"),
          "log: %s", logged);
    CHECK(strstr(told, "S:2 / 4 ") && strstr(told, "S:3 / 4 "), "the details screen's count follows: %s", told);
    host_clear();
    kept.start();
    CHECK(log_has("Start pressed with 3 in the room (members 0x7)") && !told[0], "Start only logs: %s", logged);

    host_clear();
    unsigned leaver = coop_session_self(other[0]);   // 2 or 3: the hub seats the two in the order it heard them
    coop_session_leave(other[0]);
    CHECK(count_is(2), "one leaves");
    snprintf(want, sizeof want, "peer %u left station %u: left (reason 1): 2 in the room", leaver, leaver);
    CHECK(leaver >= 2 && log_has(want) && !strcmp(told, "S:2 / 4 "), "%s|%s", logged, told);
    host_clear();
    coop_session_free(other[1]), other[1] = NULL;   // as a game that closes
    CHECK(count_is(1), "the other goes");
    CHECK(session_on == 1 && !strstr(told, "E0"), "the session stays on with this game alone");

    host_clear();
    kept.leave();
    CHECK(addon_idle() && !strcmp(told, "E0 "), "Leave ends it, with no toast and no report: %s", told);
    CHECK(log_has("coop: leaving the room on port") && log_has("coop: session ended: left (reason 1)"),
          "log: %s", logged);
    CHECK(kept.join("") == 0 && !atomic_load(&g.live), "and this game is in no room");
    others_free();
}

// A create with the port set, and one whose port is taken.
static void test_create_port(void) {
    CoopTpConfig c = other_config(0);
    CHECK(coop_session_create(other_new(0), &c) && until(other0_active), "another game's room");
    unsigned taken = coop_session_port(other[0]);
    char text[16];
    snprintf(text, sizeof text, "%u", taken);
    new_run("1", text, NULL);
    coop_addon_init();
    char passcode[ONLINE_ADDON_PASSCODE_MAX + 1] = "x";
    wait_now = 3;
    char want[64];
    snprintf(want, sizeof want, "F3:Port %u is in use or blocked. ", taken);
    CHECK(kept.create(passcode, sizeof passcode) == 2 && !passcode[0] && !strcmp(told, want),
          "create on a taken port fails at once, and the screen says which port: %s", told);
    CHECK(log_has("create failed") && !session_on && addon_idle() && !atomic_load(&g.live), "and nothing is left over");
    others_free();
    // the same port, free now
    wait_now = 4;
    CHECK(kept.create(passcode, sizeof passcode) == 2 && (unsigned)atoi(passcode) == taken,
          "coop_port is the room's port");
    CHECK(until(addon_active), "it comes up");
    const char *bad[] = {"port", "70000", "-1", "80a"};
    for (int i = 0; i < 4; i++) {
        new_run("1", bad[i], NULL);
        coop_addon_init();
        wait_now = 5;
        CHECK(kept.create(passcode, sizeof passcode) == 2 && log_has("is not a port"),
              "coop_port %s: any free port", bad[i]);
    }
    new_run("1", "0", NULL);
    coop_addon_init();
    wait_now = 6;
    CHECK(kept.create(passcode, sizeof passcode) == 2 && !log_has("is not a port"), "coop_port 0 is any free port");
}

// A room open to other computers takes a fixed port unless coop_port says otherwise; one for this computer takes any.
// The test's other build runs beside this one and takes the same port for a moment, so both steps are tried again.
static PlatUdp *held_port;
static int hold_port(void) { return (held_port = plat_udp_open(0, 24872, 0)) != NULL; }
static int create_default(void) {
    char passcode[ONLINE_ADDON_PASSCODE_MAX + 1];
    new_run("1", NULL, NULL);
    set_network = "1";
    coop_addon_init();
    wait_now = 8;
    return kept.create(passcode, sizeof passcode) == 2 && strstr(told, "D8:") == NULL && !strstr(told, "F8:") &&
           until(addon_active);
}
static void test_default_port(void) {
    CHECK(DEFAULT_PORT == 24872, "the port the guide names");
    CHECK(until(hold_port), "24872 is held");
    char passcode[ONLINE_ADDON_PASSCODE_MAX + 1];
    new_run("1", NULL, NULL);
    set_network = "1";
    coop_addon_init();
    wait_now = 7;
    CHECK(kept.create(passcode, sizeof passcode) == 2 && !strcmp(told, "F7:Port 24872 is in use or blocked. "),
          "an open room asks for 24872: %s", told);
    CHECK(coop_addon_next_port() == 24872, "and the Port row shows it");
    plat_udp_close(held_port);
    CHECK(until(create_default) && g.port == 24872, "and takes it when it is free: %u", g.port);
    new_run("1", "0", NULL);
    set_network = "1";
    coop_addon_init();
    wait_now = 9;
    CHECK(kept.create(passcode, sizeof passcode) == 2 && until(addon_active) && g.port != 24872,
          "coop_port 0 is any free port for an open room too: %u", g.port);
    CHECK(!coop_addon_next_port(), "which the Port row shows as any");
    new_run("1", NULL, NULL);
    coop_addon_init();
    wait_now = 10;
    CHECK(kept.create(passcode, sizeof passcode) == 2 && until(addon_active) && g.port != 24872,
          "a room on this computer takes any free port: %u", g.port);
    CHECK(!coop_addon_next_port(), "which the Port row shows as any");
}

// What the Port row shows (0: "Any") for coop_port and Open to other computers.
static void test_next_port(void) {
    const struct { const char *port, *network; unsigned next; } rows[] = {
        {NULL, NULL, 0},      {NULL, "0", 0},        {"", NULL, 0},          {NULL, "1", 24872},
        {"", "1", 24872},     {"0", "1", 0},         {"24999", NULL, 24999}, {"24999", "1", 24999},
        {"port", NULL, 0},    {"port", "1", 24872}};
    for (size_t i = 0; i < sizeof rows / sizeof *rows; i++) {
        new_run("1", rows[i].port, NULL);
        set_network = rows[i].network;
        CHECK(coop_addon_next_port() == rows[i].next, "coop_port %s, coop_network %s: %u",
              rows[i].port ? rows[i].port : "unset", rows[i].network ? rows[i].network : "unset",
              coop_addon_next_port());
    }
}

// What the menu takes from the player for coop_port and coop_address.
static void test_typed(void) {
    char port[8];
    const struct { const char *typed, *port; } ports[] = {
        {"", ""}, {"  ", ""}, {"0", "0"}, {" 24872 ", "24872"}, {"65535", "65535"}, {"00080", "80"}};
    for (size_t i = 0; i < sizeof ports / sizeof *ports; i++)
        CHECK(coop_addon_port_typed(ports[i].typed, port) && !strcmp(port, ports[i].port), "port \"%s\": %s",
              ports[i].typed, port);
    const char *not_ports[] = {"65536", "123456", "-1", "80a", "8 0", "port"};
    for (size_t i = 0; i < sizeof not_ports / sizeof *not_ports; i++)
        CHECK(!coop_addon_port_typed(not_ports[i], port) && !port[0], "no port: %s", not_ports[i]);
    char text[128];
    CHECK(coop_addon_address_typed("", text, sizeof text) && !text[0], "no address");
    CHECK(coop_addon_address_typed(" 192.0.2.5 ", text, sizeof text) && !strcmp(text, "192.0.2.5"), "one: %s", text);
    CHECK(coop_addon_address_typed("192.0.2.5:40000,198.51.100.7  203.0.113.9:1,", text, sizeof text) &&
              !strcmp(text, "192.0.2.5:40000, 198.51.100.7, 203.0.113.9:1"), "three: %s", text);
    const char *not_addresses[] = {"192.0.2", "host.example", "192.0.2.5:", "192.0.2.5:65536", "192.0.2.256",
                                   "192.0.2.5, x", "192.0.2.1 192.0.2.2 192.0.2.3 192.0.2.4"};
    for (size_t i = 0; i < sizeof not_addresses / sizeof *not_addresses; i++)
        CHECK(!coop_addon_address_typed(not_addresses[i], text, sizeof text) && !text[0], "no address: %s",
              not_addresses[i]);
    CHECK(!coop_addon_address_typed("192.0.2.5", text, 8) && !text[0], "nor one that does not fit");
}

// The join card: by passcode into another game's room; the room's end reaches the screens.
static void test_join_card(void) {
    couch_port = 0;
    CoopTpConfig c = other_config(0);
    CHECK(coop_session_create(other_new(0), &c) && until(other0_active), "another game's room");
    char passcode[16];
    snprintf(passcode, sizeof passcode, "%u", coop_session_port(other[0]));
    new_run("1", NULL, NULL);
    coop_addon_init();
    wait_now = 11;
    CHECK(kept.join(passcode) == 2 && !told[0], "join answers pending");
    CHECK(until(addon_active), "the seat comes");
    char want[128];
    snprintf(want, sizeof want, "D11:%s:%d:Players::1 / 4 E1 S:2 / 4 ", passcode, ONLINE_ADDON_MODE_DEFAULT);
    CHECK(count_is(2) && !strcmp(told, want), "the answer, the session on, then the creator as a member: %s", told);
    CHECK(couch_port != g.port, "somebody else's room is not");
    CHECK(log_has("this game is peer 2 at station 2, the owner is peer 1") && log_has("peer 1 joined at station 1"),
          "log: %s", logged);
    CHECK(kept.join("") == 1, "in the session");

    host_clear();
    coop_session_leave(other[0]);   // the creator leaves: the room ends
    CHECK(until(addon_idle), "the end reaches the add-on");
    CHECK(!strcmp(told, "S:1 / 4 T:The squad has ended. E0 "), "the creator left, a toast, the session off: %s", told);
    CHECK(log_has("coop: session ended: the room closed (reason 4)"), "log: %s", logged);
    CHECK(kept.join("") == 0, "in no session");

    // the same games again: a second session in one process
    CHECK(coop_session_create(other[0], &c) && until(other0_active), "the room again");
    snprintf(passcode, sizeof passcode, "%u", coop_session_port(other[0]));
    host_clear();
    wait_now = 12;
    CHECK(kept.join(passcode) == 2 && count_is(2), "a second join");
    CHECK(strstr(told, "D12:") && strstr(told, " E1 ") && sessions_begun == 2, "told as the first was: %s", told);
    host_clear();
    coop_session_leave(other[0]);
    CHECK(until(addon_idle) && strstr(told, "E0"), "and ended as the first was");

    // the screen opens after the creator arrived (as in the game): the poll gives it the count it missed, once
    CHECK(coop_session_create(other[0], &c) && until(other0_active), "the room a third time");
    snprintf(passcode, sizeof passcode, "%u", coop_session_port(other[0]));
    host_clear();
    wait_now = 13, details_later = 1;
    CHECK(kept.join(passcode) == 2 && count_is(2), "a third join");
    snprintf(want, sizeof want, "D13:%s:%d:Players::1 / 4 E1 ", passcode, ONLINE_ADDON_MODE_DEFAULT);
    CHECK(!strcmp(told, want), "the creator's arrival found no screen: %s", told);
    details_open = 1;
    for (int i = 0; i < 3; i++) coop_addon_poll();
    CHECK(!strcmp(told + strlen(want), "S:2 / 4 "), "the open screen got the count once: %s", told);
    CHECK(log_has("coop: the details screen shows 1 / 4") && log_has("coop: the details screen shows 2 / 4"),
          "the counts the screen took are in the log: %s", logged);
    details_later = 0;
    host_clear();
    coop_session_leave(other[0]);
    CHECK(until(addon_idle) && strstr(told, "E0"), "and ended");
    others_free();
}

// Passcodes that name no room, a room that does not answer, and a full room.
static void test_join_fails(void) {
    new_run("1", NULL, NULL);
    coop_addon_init();
    const char *bad[] = {"abc", "0", "65536", "123456", "000080", "12-3", "1 2", " 80", "0x50", "99999999999999999999"};
    for (int i = 0; i < 10; i++) {
        wait_now = 30;
        CHECK(kept.join(bad[i]) == 0 && addon_idle() && !told[0], "passcode %s is refused at once", bad[i]);
    }
    CHECK(log_has("the passcode is no invite and not a room's port") && !g.session, "with a line and no session made");

    // a port nobody listens on: another game's room that has ended
    CoopTpConfig c = other_config(0);
    CHECK(coop_session_create(other_new(0), &c) && until(other0_active), "a room");
    char passcode[16];
    snprintf(passcode, sizeof passcode, "%u", coop_session_port(other[0]));
    others_free();
    host_clear();
    wait_now = 31;
    CHECK(kept.join(passcode) == 2, "join answers pending");
    CHECK(until(addon_idle), "it gives up after loss_ms");
    CHECK(!strcmp(told, "F31:(the game's) "), "the game's own message, in its language, and no session: %s", told);
    CHECK(log_has("coop: session ended: no answer (reason 16)") && !session_on, "log: %s", logged);

    // a full room
    CHECK(coop_session_create(other_new(0), &c) && until(other0_active), "a room");
    c.port = (uint16_t)coop_session_port(other[0]);
    snprintf(passcode, sizeof passcode, "%u", c.port);
    for (int i = 1; i < OTHERS; i++) CHECK(coop_session_join(other_new(i), &c), "member %d", i);
    for (uint64_t t0 = plat_now_ms(); plat_now_ms() - t0 < 5000 && coop_roster_count(other[0]) < 4; plat_sleep_ms(2))
        others_poll();
    CHECK(coop_roster_count(other[0]) == 4, "four games fill it");
    host_clear();
    wait_now = 32;
    CHECK(kept.join(passcode) == 2 && until(addon_idle), "a fifth is turned away");
    CHECK(!strcmp(told, "F32:The squad is full. ") && log_has("the room is full (reason 17)"), "%s|%s", told, logged);
    others_free();
}

// The seats of a room this game creates (coop_players), and the count a joiner reads from the room itself.
static void test_capacity(void) {
    new_run("1", NULL, NULL);
    set_players = NULL;     // the default
    coop_addon_init();
    char passcode[ONLINE_ADDON_PASSCODE_MAX + 1];
    wait_now = 33;
    CHECK(kept.create(passcode, sizeof passcode) == 2 && until(addon_active), "a room with the default seats");
    char want[128];
    snprintf(want, sizeof want, "D33:%s:%d:Players::1 / 2 E1 ", passcode, ONLINE_ADDON_MODE_DEFAULT);
    CHECK(!strcmp(told, want) && log_has("the owner is peer 1, 2 seats"), "%s|%s", told, logged);
    CoopTpConfig c = other_config((unsigned)atoi(passcode));
    CHECK(coop_session_join(other_new(0), &c) && count_is(2) && until(other0_active), "a second player");
    CHECK(coop_session_capacity(other[0]) == 2, "who reads the room's seats from it, not from its own config");
    CoopSession *third = other_new(1);
    coop_on_session(third, third_hears, NULL);
    third_reason = 0;
    CHECK(coop_session_join(third, &c) && until(third_ended), "a third is turned away");
    CHECK(third_reason == COOP_TP_FULL && coop_roster_count(g.session) == 2, "as full (%u)", third_reason);
    kept.leave();
    others_free();

    // another game's room of three: the joining add-on shows its seats
    c = other_config(0);
    c.capacity = 3;
    CHECK(coop_session_create(other_new(0), &c) && until(other0_active), "another game's room of three");
    snprintf(passcode, sizeof passcode, "%u", coop_session_port(other[0]));
    new_run("1", NULL, NULL);
    coop_addon_init();
    wait_now = 34;
    CHECK(kept.join(passcode) == 2 && until(addon_active) && count_is(2), "the join");
    CHECK(strstr(told, "Players::1 / 3 ") && strstr(told, "S:2 / 3 "), "%s", told);
    kept.leave();
    others_free();

    // a value that is no room size
    new_run("1", NULL, NULL);
    set_players = "9";
    coop_addon_init();
    wait_now = 35;
    CHECK(kept.create(passcode, sizeof passcode) == 2 && until(addon_active), "a room all the same");
    CHECK(log_has("coop_players 9 is not 2 to 4: 2") && coop_session_capacity(g.session) == 2, "%s", logged);
    kept.leave();
}

// The card's wait times out (the host calls leave), or the screen closed it: the late outcome reports nothing.
static void test_wait_closed(void) {
    new_run("1", NULL, NULL);
    coop_addon_init();
    char passcode[ONLINE_ADDON_PASSCODE_MAX + 1];
    wait_now = 41;
    CHECK(kept.create(passcode, sizeof passcode) == 2, "create pending");
    kept.leave();       // the wait timed out: the host calls leave, and the card already shows the failure
    CHECK(addon_idle() && !told[0] && wait_now == 41, "leave drops the attempt and answers no wait: %s", told);
    wait_now = 0;
    CHECK(log_has("coop: session ended: left"), "log: %s", logged);
    for (int k = 0; k < 50; k++) coop_addon_poll(), plat_sleep_ms(2);
    CHECK(!told[0] && !session_on, "and nothing comes later");

    // the wait closed (the player left the screen) and the room still came up: the session is on, with no answer
    host_clear();
    wait_now = 42;
    CHECK(kept.create(passcode, sizeof passcode) == 2, "create pending again");
    wait_now = 0;
    CHECK(until(addon_active), "the room comes up");
    CHECK(!strcmp(told, "E1 ") && log_has("did not take the answer"),
          "the session on, the refused answer logged: %s", told);
    host_clear();
    kept.leave();
    CHECK(!strcmp(told, "E0 "), "and Leave ends it: %s", told);
}

// coop_start: a room with no card.
static void test_start_setting(void) {
    new_run("1", NULL, "create");
    coop_addon_init();
    CHECK(!g.session, "nothing before the first poll");
    CHECK(until(addon_active), "coop_start create makes a room");
    CHECK(!strcmp(told, "E1 ") && log_has("coop: coop_start: creating a room on port"),
          "no card is answered: %s", told);
    unsigned port = coop_session_port(g.session);
    CoopTpConfig c = other_config(port);
    CHECK(coop_session_join(other_new(0), &c) && count_is(2), "another game joins it");
    CHECK(!strstr(told, "S:"), "no status while no details screen is open: %s", told);
    others_free();
    CHECK(count_is(1), "and goes");

    // a second copy: coop_start with the passcode
    c = other_config(0);
    CHECK(coop_session_create(other_new(0), &c) && until(other0_active), "another game's room");
    char passcode[16];
    snprintf(passcode, sizeof passcode, "%u", coop_session_port(other[0]));
    new_run("1", NULL, passcode);
    coop_addon_init();
    CHECK(until(addon_active) && count_is(2), "coop_start with a passcode joins");
    CHECK(strstr(told, "E1 ") && log_has("coop: coop_start: joining the room on port"), "log: %s", logged);
    others_free();
    CHECK(until(addon_idle), "the room ends");

    // read once: the room is not made again after it ended
    host_clear();
    for (int k = 0; k < 20; k++) coop_addon_poll();
    CHECK(addon_idle() && !logged[0], "coop_start is read once");

    const char *bad[] = {"host", "0", "70000", "create "};
    for (int i = 0; i < 4; i++) {
        new_run("1", NULL, bad[i]);
        coop_addon_init();
        for (int k = 0; k < 3; k++) coop_addon_poll();
        CHECK(!g.session && log_has("is not create, an invite or a room's port"), "coop_start %s is ignored, with a line",
              bad[i]);
    }
    // not in Online mode Off or Simulated, and not when the add-on was let go
    int modes[] = {ONLINE_OFF, ONLINE_SIMULATED};
    for (int i = 0; i < 2; i++) {
        new_run("1", NULL, "create");
        coop_addon_init();
        mode = modes[i];
        for (int k = 0; k < 3; k++) coop_addon_poll();
        CHECK(!g.session && !told[0] && log_has("coop_start ignored"), "mode %d makes no room", modes[i]);
    }
    new_run("1", NULL, "create");
    coop_addon_init();
    kept_on = 0;    // online_route_close: this game build has no online play
    for (int k = 0; k < 3; k++) coop_addon_poll();
    CHECK(!g.session && log_has("coop_start ignored"), "an add-on that was let go makes no room");
    new_run("1", NULL, "create");
    coop_addon_init();
    mode = ONLINE_HYBRID;
    CHECK(until(addon_active), "Hybrid makes the room");

    // a port that is taken: no card to tell, so a toast
    c = other_config(0);
    others_free();
    CHECK(coop_session_create(other_new(0), &c) && until(other0_active), "another game's room");
    char taken[16], want[64];
    snprintf(taken, sizeof taken, "%u", coop_session_port(other[0]));
    snprintf(want, sizeof want, "A:Port %s is in use or blocked. ", taken);
    new_run("1", taken, "create");
    coop_addon_init();
    for (int k = 0; k < 3; k++) coop_addon_poll();
    CHECK(addon_idle() && !strcmp(told, want), "coop_start create on a taken port: %s", told);
    others_free();
}

// A room for other computers: created with coop_network, joined with its invite, from the cards and the settings.
static int other1_idle(void) { return coop_session_state(other[1]) == COOP_SESSION_IDLE; }
static CoopTpConfig by_invite(const CoopInvite *invite, unsigned i) {
    CoopTpConfig c = other_config((unsigned)(invite->address[i] & 0xffff));
    c.backend = COOP_TP_DTLS, c.ip4 = (uint32_t)(invite->address[i] >> 16);
    c.secret = invite->secret, c.secret_size = COOP_INVITE_SECRET;
    return c;
}
static void test_invite(void) {
    couch_port = 0;
    new_run("1", "0", NULL);    // any free port: the other build of this check takes the fixed one in test_default_port
    set_network = "1";
    set_address = "203.0.113.7:40000, 10.1.2, 127.0.0.1";
    coop_addon_init();
    char passcode[ONLINE_ADDON_PASSCODE_MAX + 1] = "x", want[256];
    wait_now = 61;
    CHECK(kept.create(passcode, sizeof passcode) == 2 && until(addon_active), "a room for others");
    CoopInvite invite;
    CHECK(coop_invite_get(passcode, &invite), "its passcode is an invite: %s", passcode);
    CHECK(invite.count == 3 && invite.address[0] == plat_udp_address(0xcb007107u, 40000) &&
              invite.address[1] == plat_udp_address(PLAT_UDP_LOCALHOST, (uint16_t)g.port) &&
              invite.address[2] == plat_udp_address(plat_udp_own_ip4(), (uint16_t)g.port),
          "the addresses of the setting, with the room's port where they name none, then this computer's (%u)",
          invite.count);
    CHECK(log_has("entry 2 is no address") && !log_has("10.1.2") && !log_has("203.0.113.7"),
          "and a line for what is none, without the setting's text: %s", logged);
    snprintf(want, sizeof want, "D61:%s:%d:Players::1 / 4 E1 ", passcode, ONLINE_ADDON_MODE_DEFAULT);
    CHECK(!strcmp(told, want) && !clipboard[0], "the card gets the invite: %s", told);
    CHECK(!couch_port, "nor is a room by invite");
    CHECK(log_has(", by invite") && !log_has(passcode) && !log_has(invite.secret), "the log has no invite: %s", logged);

    CoopTpConfig c = by_invite(&invite, 1);
    CHECK(coop_session_join(other_new(0), &c) && count_is(2) && until(other0_active), "another game joins by it");
    c.secret = "ZZZZZZZZ";
    CHECK(coop_session_join(other_new(1), &c), "a game with another secret asks");
    CHECK(until(other1_idle) && coop_session_last_end(other[1]) == COOP_HUB_REFUSED &&
              coop_roster_count(g.session) == 2, "and is refused");
    others_free();
    kept.leave();
    char before[sizeof passcode];
    strcpy(before, passcode);
    wait_now = 62;
    CHECK(kept.create(passcode, sizeof passcode) == 2 && coop_invite_get(passcode, &invite) &&
              strncmp(before + 1, passcode + 1, 4), "the next room has another secret");

    // The join card with an invite, typed small and without hyphens; the first two addresses answer nothing.
    c = by_invite(&invite, 0);
    c.ip4 = PLAT_UDP_LOCALHOST, c.port = 0, c.secret = "7Q2M9XKD";
    new_run("1", NULL, NULL);
    CHECK(coop_session_create(other_new(0), &c) && until(other0_active), "another game's room");
    CoopInvite theirs = {.count = 3, .secret = "7Q2M9XKD"};
    theirs.address[0] = plat_udp_address(0xcb007107u, 40000), theirs.address[1] = plat_udp_address(0xc6336407u, 1);
    theirs.address[2] = plat_udp_address(PLAT_UDP_LOCALHOST, (uint16_t)coop_session_port(other[0]));
    char typed[COOP_INVITE_MAX + 1], *t = typed;
    coop_invite_put(&theirs, passcode);
    for (const char *p = passcode; *p; p++)
        if (*p != '-') *t++ = (char)(*p >= 'A' ? *p - 'A' + 'a' : *p);
    *t = 0;
    coop_addon_init();
    wait_now = 63;
    CHECK(kept.join(typed) == 2 && count_is(2), "the join card takes an invite, whatever coop_network says");
    CHECK(strstr(told, passcode) && strstr(told, "E1 "), "and shows it in full: %s", told);
    CHECK(log_has(", by invite") && !log_has("7Q2M9XKD"), "log: %s", logged);
    kept.leave();

    // The wrong secret from the card.
    theirs.secret[0] = '8';
    coop_invite_put(&theirs, passcode);
    host_clear();
    wait_now = 64;
    CHECK(kept.join(passcode) == 2 && until(addon_idle) && !strcmp(told, "F64:(the game's) ") &&
              log_has("another secret than the room's (reason 7)"), "another secret: %s|%s", told, logged);
    others_free();

    // From the settings, with a secret of the player's own: the invite is the same every time.
    char first[sizeof clipboard];
    for (int round = 0; round < 2; round++) {
        char text[16];
        snprintf(text, sizeof text, "%u", round ? g.port : 0);
        new_run("1", text, "create");
        set_network = "1", set_secret = "7q2m9xkd";
        coop_addon_init();
        CHECK(until(addon_active) && coop_invite_get(clipboard, &invite) && !strcmp(invite.secret, "7Q2M9XKD") &&
                  log_has("the room's invite is on the clipboard"), "coop_start create: %s|%s", clipboard, logged);
        if (round) CHECK(!strcmp(first, clipboard), "the same port and secret give the same invite");
        strcpy(first, clipboard);
    }
    new_run("1", "0", "create");
    set_network = "1", set_secret = "short";
    coop_addon_init();
    CHECK(until(addon_active) && log_has("coop_secret is not 8 letters and digits") && clipboard[0], "a bad secret");

    c = by_invite(&theirs, 2);
    c.port = 0, c.secret = "7Q2M9XKD";
    CHECK(coop_session_create(other_new(0), &c) && until(other0_active), "another game's room");
    theirs.address[2] = plat_udp_address(PLAT_UDP_LOCALHOST, (uint16_t)coop_session_port(other[0]));
    theirs.secret[0] = '7';
    coop_invite_put(&theirs, passcode);
    new_run("1", NULL, passcode);
    coop_addon_init();
    CHECK(until(addon_active) && count_is(2) && !clipboard[0] && !log_has(passcode), "coop_start with an invite joins");
    others_free();
}

// The game ends with a room up: the members are told.
static void test_close(void) {
    new_run("1", NULL, NULL);
    coop_addon_init();
    char passcode[ONLINE_ADDON_PASSCODE_MAX + 1];
    wait_now = 51;
    CHECK(kept.create(passcode, sizeof passcode) == 2 && until(addon_active), "a room");
    CoopTpConfig c = other_config((unsigned)atoi(passcode));
    CHECK(coop_session_join(other_new(0), &c) && count_is(2) && until(other0_active), "with a member");
    host_clear();
    coop_addon_close();
    CHECK(!g.session && !strcmp(told, "S:1 / 4 E0 "), "close tells the session off, with no toast: %s", told);
    for (uint64_t t0 = plat_now_ms(); plat_now_ms() - t0 < 5000 && other0_active(); plat_sleep_ms(2)) others_poll();
    CHECK(coop_session_state(other[0]) == COOP_SESSION_IDLE && coop_session_last_end(other[0]) == COOP_HUB_CLOSED,
          "and the member's session ended with the room (reason %u)", coop_session_last_end(other[0]));
    coop_addon_close();
    coop_addon_poll();
    CHECK(!g.session, "a second close and a poll after it do nothing");
    others_free();
}

// ---- the room made again

// What another game of the room does when its room ends: nothing, join the next room, or create it.
enum { STAYS_OUT, JOINS, CREATES };
typedef struct {
    int does;
    CoopTpConfig next;      // the room to join or create; `backend` 0: the port of the one that ended, on loopback
    unsigned port;          // of the room it was in
    unsigned ended, roster; // why its last session ended, and who was in it then
} Heir;
static Heir heir[OTHERS];
static void heir_session(void *context, int started, unsigned reason) {
    Heir *h = context;
    CoopSession *s = other[h - heir];
    if (started) {
        h->port = coop_session_port(s);
        return;
    }
    h->ended = reason, h->roster = coop_session_last(s).roster;
    if (h->does == STAYS_OUT || reason == COOP_HUB_LEFT) return;    // this file's own leaves and frees
    CoopTpConfig c = h->next.backend ? h->next : other_config(h->port);
    if (h->does == CREATES) {
        c.generation_set = 1, c.generation = (uint16_t)(coop_session_last_generation(s) + 1);
        c.capacity = coop_session_last(s).capacity;
        coop_session_create(s, &c);
    } else {
        coop_session_join(s, &c);
    }
}
static CoopSession *heir_new(int i, int does) {
    heir[i] = (Heir){.does = does};
    CoopSession *s = other_new(i);
    coop_on_session(s, heir_session, &heir[i]);
    return s;
}
static void heirs_free(void) {
    for (int i = 0; i < OTHERS; i++) heir[i].does = STAYS_OUT;
    others_free();
}
static int other_is_active(int i) { return coop_session_state(other[i]) == COOP_SESSION_ACTIVE; }
static unsigned want_generation;
static int addon_in_next(void) {
    return addon_active() && coop_session_generation(g.session) == want_generation &&
           coop_roster_count(g.session) == want_count && !g.restart.on;
}
static int addon_back(unsigned generation, unsigned count) {
    want_generation = (uint16_t)generation, want_count = count;
    return until(addon_in_next);
}
static int addon_off(void) { return !atomic_load(&g.live); }
static int joining_at;      // the index of the game heir_is_in() waits for
static int heir_is_in(void) { return other_is_active(joining_at); }
static int join_as(int i, int does, const CoopTpConfig *c, unsigned count) {
    CoopSession *s = heir_new(i, does);
    joining_at = i;
    return coop_session_join(s, c) && until(heir_is_in) && count_is(count);
}

// A room on this computer that game 0 created, with `capacity` 4: the port.
static unsigned their_room(int does) {
    CoopTpConfig c = other_config(0);
    CHECK(coop_session_create(heir_new(0, does), &c) && until(other0_active), "another game's room");
    return coop_session_port(other[0]);
}
static void addon_joins(unsigned port, unsigned count) {
    char passcode[16];
    snprintf(passcode, sizeof passcode, "%u", port);
    new_run("1", NULL, NULL);
    coop_addon_init();
    wait_now = 71;
    CHECK(kept.join(passcode) == 2 && count_is(count), "the add-on joins it: %u in the room", count);
}

// The creator leaves and this game is the lowest peer id left: it makes the room again, on the same port, with the same
// seats and the next generation, and the others join it. Then once more, with this game still the lowest.
static int restart_on(void) { return g.restart.on; }
static void test_again_mine(void) {
    unsigned port = their_room(STAYS_OUT);
    addon_joins(port, 2);
    CoopTpConfig c = other_config(port);
    CHECK(join_as(1, JOINS, &c, 3), "a third game");
    unsigned generation = coop_session_generation(g.session);
    host_clear();
    game_rooms = 1;
    coop_session_leave(other[0]);
    CHECK(addon_back(generation + 1, 2), "the room is up again with the third game");
    CHECK(coop_session_self(g.session) == 1 && coop_session_creator(g.session) == 1 &&
              coop_session_port(g.session) == port && coop_session_capacity(g.session) == 4,
          "this game made it: same port, same seats, the next generation");
    CHECK(strstr(told, "A:The squad is restarting.") && strstr(told, "A:The squad is now yours.") &&
              !strstr(told, "T:") && !strstr(told, "E0") && !strstr(told, "E1") && session_on,
          "a toast at the start, one for its new creator, the squad on throughout: %s", told);
    char want[32];
    snprintf(want, sizeof want, "P:%u ", port);
    CHECK(strstr(told, want) && !clipboard[0], "the details screen has the passcode, the clipboard is left: %s", told);
    CHECK(game_rooms == 1 && game_station == 1 && game_members == 1, "the game side left one room and entered the next");
    CHECK(log_has("coop: the room starts again: this game creates it") && log_has("coop: the room is this game's now"),
          "log: %s", logged);
    CHECK(kept.join("") == 1, "in the squad");

    // a second restart needs a room this game did not create: it leaves, and joins a new one as the second in line
    host_clear();
    kept.leave();
    CHECK(strstr(told, "E0 ") && strstr(told, "P: ") && !strstr(told, "T:") && !strstr(told, "A:"),
          "leaving its own room is no restart: %s", told);
    heirs_free();
}

// Two restarts in one process: the next in line makes the second room, this game the third.
static void test_again_twice(void) {
    unsigned port = their_room(STAYS_OUT);
    CoopTpConfig c = other_config(port);
    new_run("1", NULL, NULL);
    CHECK(coop_session_join(heir_new(1, CREATES), &c), "the second game");
    for (uint64_t t0 = plat_now_ms(); plat_now_ms() - t0 < 5000 && !other_is_active(1); plat_sleep_ms(2)) others_poll();
    coop_addon_init();
    char passcode[16];
    snprintf(passcode, sizeof passcode, "%u", port);
    wait_now = 72;
    CHECK(kept.join(passcode) == 2 && count_is(3), "this game is the third");
    CHECK(join_as(2, STAYS_OUT, &c, 4), "and a fourth");
    unsigned generation = coop_session_generation(g.session);
    host_clear();
    game_rooms = 1;
    heir[2].does = JOINS;
    coop_session_leave(other[0]);
    CHECK(addon_back(generation + 1, 3), "the second room, made by the game that was peer 2");
    CHECK(coop_session_self(g.session) != 1 && game_rooms == 1, "this game joined it");
    CHECK(strstr(told, "A:The squad is restarting.") && !strstr(told, "now yours") && !strstr(told, "T:") && session_on,
          "no toast for a new creator here: %s", told);
    CHECK(log_has("coop: the room starts again: the game that was peer 2 creates it"), "log: %s", logged);

    // that creator goes too: whoever of the two left has the lower peer id creates the third
    int mine = coop_session_self(g.session) < coop_session_self(other[2]);
    heir[2].does = mine ? JOINS : CREATES;
    host_clear();
    coop_session_leave(other[1]);
    CHECK(addon_back(generation + 2, 2), "the third room");
    CHECK((coop_session_self(g.session) == 1) == mine && coop_session_port(g.session) == port,
          "made by the lower of the two");
    CHECK(strstr(told, "A:The squad is restarting.") && !strstr(told, "T:") && session_on, "%s", told);
    heirs_free();
}

// The creator is not heard from: the same, from a silence; and a member that missed the close.
static void test_again_lost(void) {
    unsigned reasons[] = {COOP_TP_NO_ANSWER, COOP_HUB_NOT_MEMBER, COOP_HUB_LOST};
    for (int i = 0; i < 3; i++) {
        unsigned port = their_room(STAYS_OUT);
        addon_joins(port, 2);
        CoopTpConfig c = other_config(port);
        CHECK(join_as(1, JOINS, &c, 3), "a third game");
        unsigned generation = coop_session_generation(g.session);
        host_clear();
        coop_session_leave(other[0]);   // the port is free, as after a creator that was killed; this game hears nothing
        lose_reason = reasons[i];
        CHECK(addon_back(generation + 1, 2) && coop_session_self(g.session) == 1,
              "reason %u: the room is up again, made by this game", reasons[i]);
        CHECK(!strstr(told, "T:") && session_on, "%s", told);
        heirs_free();
    }
    // reasons that are this game's own end the squad as before
    unsigned over[] = {COOP_HUB_KICKED, COOP_TP_OVERRUN};
    for (int i = 0; i < 2; i++) {
        unsigned port = their_room(STAYS_OUT);
        addon_joins(port, 2);
        CoopTpConfig c = other_config(port);
        CHECK(join_as(1, STAYS_OUT, &c, 3), "a third game");
        host_clear();
        lose_reason = over[i];
        CHECK(until(addon_off) && !g.restart.on && strstr(told, "T:") && strstr(told, "E0") && !strstr(told, "A:"),
              "reason %u: no restart: %s", over[i], told);
        heirs_free();
    }
}

// A lower peer left before the creator: this game is the lowest then.
static void test_again_earlier_leave(void) {
    unsigned port = their_room(STAYS_OUT);
    CoopTpConfig c = other_config(port);
    new_run("1", NULL, NULL);
    CHECK(coop_session_join(heir_new(1, STAYS_OUT), &c), "the second game");
    for (uint64_t t0 = plat_now_ms(); plat_now_ms() - t0 < 5000 && !other_is_active(1); plat_sleep_ms(2)) others_poll();
    coop_addon_init();
    char passcode[16];
    snprintf(passcode, sizeof passcode, "%u", port);
    wait_now = 73;
    CHECK(kept.join(passcode) == 2 && count_is(3), "this game is the third");
    CHECK(join_as(2, JOINS, &c, 4), "and a fourth");
    unsigned generation = coop_session_generation(g.session);
    coop_session_leave(other[1]);
    CHECK(count_is(3), "the second goes");
    host_clear();
    coop_session_leave(other[0]);
    CHECK(addon_back(generation + 1, 2) && coop_session_self(g.session) == 1, "this game makes the room");
    heirs_free();
}

// Where it ends as before: two games, a next creator that never makes the room, and a room nobody comes back to.
static void test_again_fails(void) {
    unsigned port = their_room(STAYS_OUT);
    addon_joins(port, 2);
    host_clear();
    coop_session_leave(other[0]);
    CHECK(until(addon_off) && !g.restart.on && !strstr(told, "A:") && !strcmp(told, "S:1 / 4 T:The squad has ended. E0 "),
          "one game left: it ends as before: %s", told);
    heirs_free();

    port = their_room(STAYS_OUT);
    CoopTpConfig c = other_config(port);
    new_run("1", NULL, NULL);
    CHECK(coop_session_join(heir_new(1, STAYS_OUT), &c), "a second game that will not create the room");
    for (uint64_t t0 = plat_now_ms(); plat_now_ms() - t0 < 5000 && !other_is_active(1); plat_sleep_ms(2)) others_poll();
    coop_addon_init();
    char passcode[16];
    snprintf(passcode, sizeof passcode, "%u", port);
    wait_now = 74;
    CHECK(kept.join(passcode) == 2 && count_is(3), "this game is the third");
    restart_ms = 1500;
    host_clear();
    coop_session_leave(other[0]);
    CHECK(until(addon_idle) && g.restart.on && session_on, "the squad stays on while this game tries");
    // the cards meanwhile: the squad is there, and no other room is made or joined
    char second[ONLINE_ADDON_PASSCODE_MAX + 1];
    CHECK(kept.join("") == 1 && kept.create(second, sizeof second) == 0 && kept.join("12345") == 0,
          "in the squad, and in no other");
    uint64_t t0 = plat_now_ms();
    CHECK(until(addon_off) && plat_now_ms() - t0 < 3000, "given up after the time");
    CHECK(!g.restart.on && !session_on && strstr(told, "A:The squad is restarting.") &&
              strstr(told, "A:The squad has ended.") && strstr(told, "T:The squad has ended. E0"),
          "the old toast when it fails, on the field too: %s", told);
    CHECK(log_has("the room did not start again: it could not be joined in time"), "log: %s", logged);
    heirs_free();

    port = their_room(STAYS_OUT);
    addon_joins(port, 2);
    c = other_config(port);
    CHECK(join_as(1, STAYS_OUT, &c, 3), "a third game that will not come back");
    restart_ms = 1500;
    host_clear();
    coop_session_leave(other[0]);
    CHECK(until(restart_on) && until(addon_active) && g.restart.on && coop_session_self(g.session) == 1, "this game makes the room");
    CHECK(until(addon_off) && !g.restart.on && !session_on && strstr(told, "T:The squad has ended. E0") &&
              !strstr(told, "now yours") && log_has("nobody joined in time"),
          "and closes it when nobody joins: %s|%s", told, logged);
    heirs_free();
}

// What ends a restart from this side: Leave, the title, the game's end.
static void again_waiting(int mine) {
    unsigned port = their_room(STAYS_OUT);
    CoopTpConfig c = other_config(port);
    new_run("1", NULL, NULL);
    CHECK(coop_session_join(heir_new(1, STAYS_OUT), &c), "a second game");
    for (uint64_t t0 = plat_now_ms(); plat_now_ms() - t0 < 5000 && !other_is_active(1); plat_sleep_ms(2)) others_poll();
    coop_addon_init();
    char passcode[16];
    snprintf(passcode, sizeof passcode, "%u", port);
    wait_now = 75;
    CHECK(kept.join(passcode) == 2 && count_is(3), "this game is the third");
    if (mine) {     // the second goes first, so this game is next in line
        CHECK(join_as(2, STAYS_OUT, &c, 4), "a fourth");
        coop_session_leave(other[1]);
        CHECK(count_is(3), "the second goes");
    }
    host_clear();
    coop_session_leave(other[0]);
    if (coop_couch_half())
        CHECK(until(addon_off) && !g.restart.on && !strstr(told, "A:"), "no restart on the split screen: %s", told);
    else
        CHECK(until(restart_on) && (mine ? until(addon_active) : until(addon_idle)) && g.restart.on, "a restart under way");
    host_clear();
}
static void test_again_stopped(void) {
    for (int mine = 0; mine < 2; mine++) {
        again_waiting(mine);
        kept.leave();
        CHECK(addon_idle() && addon_off() && !g.restart.on && !session_on && !strstr(told, "T:") && strstr(told, "E0"),
              "Leave: the restart is dropped, with no toast (%d): %s", mine, told);
        for (int k = 0; k < 20; k++) coop_addon_poll(), plat_sleep_ms(2);
        CHECK(addon_idle(), "and no room is made afterwards");
        heirs_free();

        again_waiting(mine);
        coop_addon_title();
        CHECK(addon_idle() && addon_off() && !g.restart.on && strstr(told, "T:The squad has ended.") && !session_on &&
                  strstr(told, "A:The squad has ended."),
              "the title: the squad ends (%d): %s", mine, told);
        heirs_free();

        again_waiting(mine);
        coop_addon_give_up("the test gave up");
        CHECK(addon_idle() && addon_off() && !g.restart.on && !session_on && strstr(told, "T:The squad has ended.") &&
                  strstr(told, "A:The squad has ended."),
              "a give-up: the squad ends, on the field too (%d): %s", mine, told);
        heirs_free();

        again_waiting(mine);
        coop_addon_close();
        CHECK(!g.session && addon_off() && !g.restart.on && !session_on && !strstr(told, "T:"),
              "the game's close (%d): %s", mine, told);
        heirs_free();

        again_waiting(mine);
        uint64_t t0 = plat_now_ms();
        coop_addon_exit();
        CHECK(plat_now_ms() - t0 < EXIT_WAIT_MS && addon_off() && !session_on, "the exit hook does not wait (%d)", mine);
        heirs_free();
    }
    // The split screen makes its own room again (couch_again), so this restart stays out of it.
    plat_setenv("XCX_COUCH_SPLIT", "1280x360");
    again_waiting(0);
    plat_setenv("XCX_COUCH_SPLIT", NULL);
    heirs_free();
    g.again = 0, g.couch_wait = 0;
    atomic_store(&g.start_read, 1);
}

// The add-on's addresses message: what it sends as the next in line, and what it takes from another.
static uint8_t got_addresses[64];
static size_t got_size;
static unsigned got_times;
static void heir_hears(void *context, const CoopPeer *from, unsigned kind, const uint8_t *bytes, size_t size,
                       int to_all) {
    (void)context, (void)from, (void)to_all;
    if (kind == COOP_WIRE_STATE && size >= 4 && bytes[0] == DOMAIN_ADDON && size <= sizeof got_addresses) {
        memcpy(got_addresses, bytes, size);
        got_size = size, got_times++;
    }
}
static int addresses_came(void) { return got_times >= 2; }
static uint64_t address_at(unsigned i) {
    uint64_t a = 0;
    for (int k = 0; k < ADDRESS_BYTES; k++) a |= (uint64_t)got_addresses[4 + i * ADDRESS_BYTES + k] << 8 * k;
    return a;
}
static int heir0_and_1(void) { return other_is_active(0) && other_is_active(1); }

// A room for other computers that game 0 created, with game `second` in it before the add-on, which joins by the
// invite (coop_start when `start`).
static const char *join_port;   // coop_port while their_invite_room joins
static CoopInvite their_invite_room(int second_does, int start) {
    CoopInvite theirs = {.count = 1, .secret = "7Q2M9XKD"};
    CoopTpConfig c = other_config(0);
    c.backend = COOP_TP_DTLS, c.ip4 = PLAT_UDP_LOCALHOST, c.secret = "7Q2M9XKD", c.secret_size = COOP_INVITE_SECRET;
    silent_sockets = 0, recording = 1;     // this game's sockets, for a test that mutes it
    CHECK(coop_session_create(heir_new(0, STAYS_OUT), &c) && until(other0_active), "a room for others");
    recording = 0;
    theirs.address[0] = plat_udp_address(PLAT_UDP_LOCALHOST, (uint16_t)coop_session_port(other[0]));
    static char passcode[COOP_INVITE_MAX + 1];
    coop_invite_put(&theirs, passcode);
    new_run("1", join_port, start ? passcode : NULL);
    set_address = "127.0.0.1";
    coop_addon_init();
    if (second_does >= 0) {
        CoopTpConfig j = by_invite(&theirs, 0);
        j.secret = "7Q2M9XKD";
        CHECK(coop_session_join(heir_new(1, second_does), &j), "a second game");
        for (uint64_t t0 = plat_now_ms(); plat_now_ms() - t0 < 5000 && !heir0_and_1(); plat_sleep_ms(2)) others_poll();
    }
    if (!start) {
        wait_now = 76;
        CHECK(kept.join(passcode) == 2, "the add-on joins by the invite");
    }
    return theirs;
}

// Next in line in an internet room: its addresses go to the others, and it makes the room again with the same secret.
// The next in line listens on the coop_port it had when it joined, and says so when that port is taken.
static void test_again_port(void) {
    CoopTpConfig c = other_config(0);
    CHECK(coop_session_create(other_new(3), &c), "a socket on a port of its own");
    for (uint64_t t0 = plat_now_ms(); plat_now_ms() - t0 < 5000 && coop_session_state(other[3]) != COOP_SESSION_ACTIVE;
         plat_sleep_ms(2))
        others_poll();
    static char taken[16];
    snprintf(taken, sizeof taken, "%u", coop_session_port(other[3]));
    for (int changed = 0; changed < 2; changed++) {
        join_port = changed ? NULL : taken;
        CoopInvite theirs = their_invite_room(-1, 0);
        join_port = NULL;
        CHECK(count_is(2), "this game is the second");
        CoopTpConfig j = by_invite(&theirs, 0);
        j.secret = "7Q2M9XKD";
        CHECK(join_as(1, STAYS_OUT, &j, 3), "a third");
        unsigned generation = coop_session_generation(g.session), port = g.port;
        set_port = changed ? taken : NULL;      // changed in the menu during the squad
        restart_ms = 1500;
        host_clear();
        coop_session_leave(other[0]);
        if (changed) {
            CHECK(until(restart_on) && until(addon_active) && coop_session_generation(g.session) == generation + 1 &&
                      coop_session_port(g.session) == port && !strstr(told, "is in use"),
                  "the setting as it was at the join: the room's port (%s)", told);
        } else {
            char want[64];
            snprintf(want, sizeof want, "A:Port %s is in use or blocked. ", taken);
            CHECK(until(addon_off) && strstr(told, want) && strstr(told, "A:The squad has ended."),
                  "the room could not start again, and the screen says why: %s", told);
        }
        kept.leave();
        heirs_free();
    }
    others_free();
}

static void test_again_invite_mine(void) {
    for (int start = 0; start < 2; start++) {
        CoopInvite theirs = their_invite_room(-1, start);
        CHECK(count_is(2), "this game is the second");
        CoopTpConfig j = by_invite(&theirs, 0);
        j.secret = "7Q2M9XKD";
        got_times = 0;
        CHECK(join_as(1, STAYS_OUT, &j, 3), "a third");
        coop_on_message(other[1], heir_hears, NULL);
        CHECK(until(addresses_came), "the next in line sends its addresses, and again");
        CHECK(got_addresses[1] == TYPE_ADDRESSES && got_addresses[2] == 2 && got_size == 4 + 2 * ADDRESS_BYTES &&
                  address_at(0) == plat_udp_address(PLAT_UDP_LOCALHOST, (uint16_t)g.port) &&
                  address_at(1) == plat_udp_address(plat_udp_own_ip4(), (uint16_t)g.port),
              "those of coop_address and its own, with the room's port");
        unsigned generation = coop_session_generation(g.session), port = g.port;
        // the third joins the room this game makes, at the address it was sent
        heir[1].does = JOINS;
        heir[1].next = other_config(port);
        heir[1].next.backend = COOP_TP_DTLS, heir[1].next.ip4 = PLAT_UDP_LOCALHOST,
        heir[1].next.secret = "7Q2M9XKD", heir[1].next.secret_size = COOP_INVITE_SECRET;
        host_clear();
        coop_session_leave(other[0]);
        CHECK(addon_back(generation + 1, 2) && coop_session_self(g.session) == 1 && coop_session_port(g.session) == port,
              "the room is made again (%d)", start);
        CoopInvite now;
        CHECK(coop_invite_get(session_passcode, &now) && now.count == 2 && !strcmp(now.secret, "7Q2M9XKD") &&
                  now.address[0] == plat_udp_address(PLAT_UDP_LOCALHOST, (uint16_t)port),
              "the details screen gets the new invite: %s", session_passcode);
        CHECK(start ? !strcmp(clipboard, session_passcode) : !clipboard[0],
              "the clipboard only for a room of coop_start (%d): %s", start, clipboard);
        CHECK(!log_has(session_passcode) && !log_has("7Q2M9XKD") && !log_has("127.0.0.1"),
              "no invite, secret or address in the log: %s", logged);
        CHECK(!strstr(told, "T:") && session_on, "%s", told);
        kept.leave();
        CHECK(!session_passcode[0], "the passcode is forgotten with the squad");
        heirs_free();
    }
}

// Not next in line: it takes the addresses of the one that is, and joins the room that one makes.
static void test_again_invite_theirs(void) {
    for (int sent = 0; sent < 2; sent++) {
        CoopInvite theirs = their_invite_room(CREATES, 0);
        CHECK(count_is(3) && coop_session_self(g.session) == 3, "this game is the third");
        CoopTpConfig j = by_invite(&theirs, 0);
        j.secret = "7Q2M9XKD";
        got_times = 0;
        coop_on_message(other[1], heir_hears, NULL);
        for (int k = 0; k < 100; k++) coop_addon_poll(), others_poll(), plat_sleep_ms(2);
        CHECK(!got_times, "not the next in line: it sends no addresses");
        unsigned port = coop_session_port(other[0]), generation = coop_session_generation(g.session);
        uint64_t at = plat_udp_address(PLAT_UDP_LOCALHOST, (uint16_t)port);
        if (sent) {
            uint8_t m[4 + ADDRESS_BYTES] = {DOMAIN_ADDON, TYPE_ADDRESSES, 1, 0};
            for (int k = 0; k < ADDRESS_BYTES; k++) m[4 + k] = (uint8_t)(at >> 8 * k);
            CHECK(coop_session_send(other[1], 3, COOP_WIRE_STATE, m, sizeof m), "the next in line's addresses");
            for (int k = 0; k < 100; k++) coop_addon_poll(), others_poll(), plat_sleep_ms(2);
            CHECK(g.heard[1].count == 1 && g.heard[1].address[0] == at, "are kept for the restart");
        }
        heir[1].next = j;
        heir[1].next.ip4 = PLAT_UDP_LOCALHOST, heir[1].next.port = (uint16_t)port;
        host_clear();
        coop_session_leave(other[0]);
        if (sent) {
            CHECK(addon_back(generation + 1, 2), "and it joins the room made at them");
            CoopInvite now;
            CHECK(coop_invite_get(session_passcode, &now) && now.count == 1 && now.address[0] == at &&
                      !strcmp(now.secret, "7Q2M9XKD") && !clipboard[0], "the new invite: %s", session_passcode);
            CHECK(!strstr(told, "T:") && session_on && !g.heard[1].count, "%s", told);
        } else {
            CHECK(until(addon_off) && !g.restart.on && strstr(told, "T:The squad has ended. E0") &&
                      log_has("the addresses of the game that creates it never came"),
                  "with no address it ends as before: %s|%s", told, logged);
        }
        CHECK(!log_has("7Q2M9XKD") && !log_has("127.0.0.1"), "log: %s", logged);
        heirs_free();
    }
}

// The creator of an internet room falls silent: nothing it sends goes out, and nothing tells the others. With three and
// four games, this one next in line or not, every game left must end with no answer and the whole room in mind, so
// that all of them name the same next creator, and this one must start the restart.
static unsigned silent_games;
static int every_game_sees_all(void) {
    for (unsigned i = 0; i < silent_games; i++)
        if (i != 0 && other[i] && coop_roster_count(other[i]) != silent_games) return 0;
    return addon_counts() && coop_roster_count(other[0]) == silent_games;
}
static int others_ended(void) {
    for (unsigned i = 1; i < silent_games; i++)
        if (other[i] && !heir[i].ended) return 0;
    return g.restart.on || addon_off();
}
static void test_again_creator_silent(void) {
    for (silent_games = 3; silent_games <= 4; silent_games++) {
        for (int mine = 0; mine < 2; mine++) {
            // other[1] is the second game when this one is not next in line; the add-on has no heir of its own
            CoopInvite theirs = their_invite_room(mine ? -1 : STAYS_OUT, 0);
            CoopTpConfig j = by_invite(&theirs, 0);
            j.secret = "7Q2M9XKD";
            CHECK(count_is(mine ? 2 : 3), "this game is in");   // before the others: peer ids go by who comes first
            for (unsigned i = mine ? 1 : 2; i < silent_games - 1; i++) {
                CoopSession *s = heir_new((int)i, STAYS_OUT);
                joining_at = (int)i;
                CHECK(coop_session_join(s, &j) && until(heir_is_in), "game %u is in", i + 2);
            }
            want_count = silent_games;
            CHECK(until(every_game_sees_all), "%u games, every link up", silent_games);
            unsigned port = coop_session_port(other[0]), generation = coop_session_generation(g.session);
            if (!mine) {    // the next in line's addresses
                uint64_t at = plat_udp_address(PLAT_UDP_LOCALHOST, (uint16_t)port);
                uint8_t m[4 + ADDRESS_BYTES] = {DOMAIN_ADDON, TYPE_ADDRESSES, 1, 0};
                for (int k = 0; k < ADDRESS_BYTES; k++) m[4 + k] = (uint8_t)(at >> 8 * k);
                CHECK(coop_session_send(other[1], coop_session_self(g.session), COOP_WIRE_STATE, m, sizeof m),
                      "the next in line's addresses");
            }
            for (int k = 0; k < 100; k++) coop_addon_poll(), others_poll(), plat_sleep_ms(2);
            for (int i = 0; i < OTHERS; i++) heir[i].ended = 0;
            host_clear();
            atomic_store(&muted, 1);
            CHECK(until(others_ended), "%u games: every game's room ended", silent_games);
            unsigned all = (1u << silent_games) - 1;
            for (unsigned i = 1; i < silent_games; i++)
                if (other[i])
                    CHECK(heir[i].ended == COOP_TP_NO_ANSWER && heir[i].roster == all,
                          "%u games, game %u: no answer (%u), the whole room (%#x)", silent_games, i + 1,
                          heir[i].ended, heir[i].roster);
            CHECK(g.restart.on && g.restart.next == 2 && g.restart.mine == mine && !strstr(told, "T:") && session_on,
                  "%u games: a restart, made by peer 2 (%d): %s|%s", silent_games, mine, told, logged);
            // the creator was killed: its port is free again, and the others make and join the room
            coop_session_free(other[0]), other[0] = NULL;
            atomic_store(&muted, 0), silent_socket[0] = silent_socket[1] = NULL;
            CoopTpConfig next = j;
            next.ip4 = PLAT_UDP_LOCALHOST, next.port = (uint16_t)port;
            next.loss_ms = 5000;    // these join once, one address after the other; the add-on tries again, they don't
            if (!mine) {
                CoopTpConfig c = next;
                c.generation_set = 1, c.generation = (uint16_t)(generation + 1), c.capacity = COOP_MAX_PEERS;
                CHECK(coop_session_create(other[1], &c), "the next in line makes the room");
            } else {
                CHECK(until(addon_active), "this game makes the room");
            }
            for (unsigned i = mine ? 1 : 2; i < silent_games - 1; i++)
                CHECK(coop_session_join(other[i], &next), "game %u joins it", i + 2);
            CHECK(addon_back(generation + 1, silent_games - 1), "%u games: the room is up again (%d): %s",
                  silent_games, mine, logged);
            kept.leave();
            heirs_free();
        }
    }
}

// The exit hook's leave. In the game it runs on any thread, also on one that holds the add-on's lock (a crash inside
// a poll), so it must come back either way.
static atomic_int exit_returned;

static int heard_kind, heard_size;
static void other_hears(void *context, const CoopPeer *from, unsigned kind, const uint8_t *bytes, size_t size, int to_all) {
    (void)context, (void)bytes, (void)to_all;
    if (from->station == 1) heard_kind = (int)kind, heard_size = (int)size;
}
static int other_heard(void) { return heard_kind != 0; }
static int game_heard(void) { return game_messages != 0; }

// The game adapter's side: it is told of the room, the members and their messages; it sends by station; and it, or the
// way back to the title, ends the room with the toast of an end the player did not ask for.
static void test_game_side(void) {
    new_run("1", "0", "create");
    game_registered = game_rooms = game_messages = 0;
    coop_addon_title();
    CHECK(!logged[0], "the title with no room: %s", logged);
    coop_addon_init();
    CHECK(game_registered == 1, "the adapter was not registered");
    CHECK(until(addon_active) && game_rooms == 1 && game_station == 1, "told of the room as station %d", game_station);
    CoopTpConfig c = other_config(g.port);
    CHECK(coop_session_join(other_new(0), &c) && count_is(2) && until(other0_active) && game_members == 1, "a member");
    heard_kind = 0;
    coop_on_message(other[0], other_hears, NULL);
    CHECK(until(other0_knows_two), "the member knows this game");
    CHECK(coop_addon_budget(2) == COOP_TP_BUDGET && !coop_addon_budget(1) && !coop_addon_budget(3), "the budgets");
    CHECK(coop_addon_send(2, COOP_WIRE_CARRIER, "abc", 3) && until(other_heard) && heard_kind == COOP_WIRE_CARRIER &&
          heard_size == 3, "a packet to station 2: kind %d, %d bytes", heard_kind, heard_size);
    CHECK(!coop_addon_send(1, COOP_WIRE_CARRIER, "abc", 3) && !coop_addon_send(3, COOP_WIRE_CARRIER, "abc", 3),
          "a packet to this game, or to nobody");
    CHECK(coop_session_send(other[0], 1, COOP_WIRE_STATE, "x", 1) && until(game_heard) && game_message_from == 2 &&
          game_message_kind == COOP_WIRE_STATE && game_message_byte == 'x', "a message from station %d", game_message_from);
    host_clear();
    coop_addon_title();
    CHECK(game_rooms == 0 && strstr(told, "T:The squad has ended. E0") && log_has("back at the title"), "%s|%s", told, logged);
    for (int k = 0; k < 3; k++) coop_addon_poll();
    CHECK(!g.again && !atomic_load(&g.live), "coop_start is read once");
    others_free();
}

// The split screen's first game makes its room again on the same port; a room the player left stays left.
static void test_split(void) {
    plat_setenv("XCX_COUCH_SPLIT", "1280x360");
    new_run("1", NULL, "create");
    couch_port = 0;
    coop_addon_init();
    CHECK(until(addon_active) && couch_port, "a room");
    const unsigned port = couch_port;
    coop_addon_title();
    CHECK(!atomic_load(&g.live) && g.again, "tried again later");
    coop_addon_poll();
    CHECK(!atomic_load(&g.live) && coop_addon_in_room(), "not at once, and in between no mod comes in that isn't for co-op");
    g.again = 1;
    couch_port = 0;
    CHECK(until(addon_active) && couch_port == port, "on port %u, not %u", couch_port, port);
    for (int k = 0; k < 6; k++) {   // rooms that do not last: a longer wait each time, up to the limit, and no toast
        host_clear();
        coop_addon_title();
        CHECK(!told[0] || !strstr(told, "T:"), "no toast again: %s", told);
        CHECK(g.couch_wait == (k == 0 ? 10000u : k == 1 ? 20000u : 40000u), "wait %u after %d", g.couch_wait, k);
        g.again = 1;
        CHECK(until(addon_active), "and back");
    }
    g.up_at -= COUCH_LASTS_MS;
    host_clear();
    coop_addon_title();
    CHECK(g.couch_wait == COUCH_AGAIN_MS && strstr(told, "T:"), "a room that lasted starts over: %u %s", g.couch_wait, told);
    g.again = 1;
    CHECK(until(addon_active), "and back");
    g.again = 0;
    coop_addon_close();
    for (int k = 0; k < 3; k++) coop_addon_poll();
    CHECK(!g.again && !coop_addon_in_room(), "left: not made again");
    couch_port = 0;
    char passcode[ONLINE_ADDON_PASSCODE_MAX + 1];
    CHECK(addon_create(passcode, sizeof passcode) == 2 && until(addon_active) && couch_port == port,
          "the card's room keeps the port: %u", couch_port);
    // it ends, and before the next try the player takes a card and then leaves: no try is left, and no mod is kept out any more
    coop_addon_title();
    CHECK(g.again && coop_addon_in_room(), "between two tries");
    CHECK(addon_create(passcode, sizeof passcode) == 2 && until(addon_active), "a card's room in between");
    addon_leave();
    CHECK(until(addon_off), "left");
    for (int k = 0; k < 3; k++) coop_addon_poll();
    CHECK(!coop_addon_in_room(), "in no room, for good");
    plat_setenv("XCX_COUCH_SPLIT", NULL);
}

static void exit_thread(void *unused) {
    (void)unused;
    coop_addon_exit();
    atomic_store(&exit_returned, 1);
}
static int other0_told(void) {
    for (uint64_t t0 = plat_now_ms(); plat_now_ms() - t0 < 5000 && other0_active(); plat_sleep_ms(2)) others_poll();
    return coop_session_state(other[0]) == COOP_SESSION_IDLE && coop_session_last_end(other[0]) == COOP_HUB_CLOSED;
}
static int not_live(void) { return !atomic_load(&g.live); }
static void room_with_member(void) {
    new_run("1", NULL, "create");
    coop_addon_init();
    CHECK(until(addon_active), "a room");
    CoopTpConfig c = other_config(coop_session_port(g.session));
    // the creator counts the member before that has its own seat, and a game still joining is told of no room's end
    CHECK(coop_session_join(other_new(0), &c) && count_is(2) && until(other0_active), "with a member");
    host_clear();
}
static void test_exit(void) {
    new_run("1", NULL, NULL);
    coop_addon_init();
    uint64_t t0 = plat_now_ms();
    coop_addon_exit();
    CHECK(plat_now_ms() - t0 < EXIT_WAIT_MS && !g.session && !logged[0], "with no room the exit does nothing");

    room_with_member();
    coop_addon_exit();
    CHECK(not_live() && !strcmp(told, "E0 "), "the room is left when it returns, with no toast: %s", told);
    CHECK(other0_told(), "and the member was told (reason %u)", coop_session_last_end(other[0]));
    coop_addon_exit();      // Windows can run the hook a second time
    coop_addon_close();
    coop_addon_poll();
    CHECK(!g.session, "a second exit, a close and a poll after it do nothing");
    others_free();

    // another thread is inside a poll: the exit waits its turn
    room_with_member();
    atomic_store(&exit_returned, 0);
    plat_mutex_lock(&g.lock);
    PlatThread *t = plat_thread_new(exit_thread, NULL, "test exit");
    plat_sleep_ms(50);
    CHECK(t && !atomic_load(&exit_returned) && !not_live(), "while a poll runs the room stands and the exit waits");
    plat_mutex_unlock(&g.lock);
    if (t) plat_thread_join(t);
    CHECK(not_live() && other0_told(), "then the room is left and the member told");
    others_free();

    // the exiting thread holds the lock itself: it gives up after EXIT_WAIT_MS instead of hanging
    room_with_member();
    plat_mutex_lock(&g.lock);
    t0 = plat_now_ms();
    coop_addon_exit();
    uint64_t took = plat_now_ms() - t0;
    CHECK(took >= EXIT_WAIT_MS && took < EXIT_WAIT_MS + 2000 && !not_live(), "bounded (%u ms)", (unsigned)took);
    plat_mutex_unlock(&g.lock);
    CHECK(until(not_live) && other0_told(), "and the leave it asked for still comes when the lock is free");
    others_free();

    // the exit interrupts the waiting thread while that holds its own lock (SIGHUP on Linux): asking takes no lock,
    // so it is bounded here too
    room_with_member();
    plat_mutex_lock(&exit_lock);
    t0 = plat_now_ms();
    coop_addon_exit();
    took = plat_now_ms() - t0;
    CHECK(took >= EXIT_WAIT_MS && took < EXIT_WAIT_MS + 2000 && !not_live(), "asking takes no lock (%u ms)",
          (unsigned)took);
    plat_mutex_unlock(&exit_lock);
    coop_addon_exit();
    CHECK(not_live() && other0_told(), "and with the lock free the room is left and the member told");
    others_free();
}

// `coop_addon_check exit <code>`: the game ends through plat_exit with a room up. The hook is main.c's, without the
// run marker; what it prints is what the member had heard before the process was gone.
static void exit_hook(void) {
    coop_addon_exit();
    printf("exit hook: the member was %s\n", other0_told() ? "told" : "not told");
}
static int exit_run(int code) {
    room_with_member();
    if (failures) return 1;
    plat_exit_hook(exit_hook);
    plat_exit(code);
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc == 3 && !strcmp(argv[1], "exit")) return exit_run(atoi(argv[2]));
    test_not_asked();
    test_registration();
    test_kept_out();
    test_create_card();
    test_create_port();
    test_default_port();
    test_next_port();
    test_typed();
    test_join_card();
    test_join_fails();
    test_capacity();
    test_wait_closed();
    test_start_setting();
    test_invite();
    test_split();
    test_game_side();
    test_again_mine();
    test_again_twice();
    test_again_lost();
    test_again_earlier_leave();
    test_again_fails();
    test_again_stopped();
    test_again_invite_mine();
    test_again_port();
    test_again_invite_theirs();
    test_again_creator_silent();
    test_close();
    test_exit();
    new_run(NULL, NULL, NULL);
    others_free();
    printf("coop_addon_check: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
