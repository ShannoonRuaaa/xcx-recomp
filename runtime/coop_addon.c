// The built-in co-op add-on (coop_addon.h, docs/sim-online/addon.md). It is the piece between the game's Online
// screens and the co-op session (coop_session.h): the cards' handlers start a session, and what the session reports
// goes back to the screens (the answer to the card's wait, the details screen's passcode and player count) and to
// online_ext_session, which is how the rest of the runtime learns that a squad of real players is on.
//
// Backend. `loopback` is the one transport backend so far, so a room is a UDP port on this computer and the room's
// passcode is that port in decimal digits. The handlers below do not know that: passcode_of and port_of are the two
// places a backend's way of naming a room lives.
//
// Threads. The cards' handlers run on the game's UI thread and the poll on the thread that reads the controller; the
// session takes calls from one thread at a time, so one lock is around every use of it. The session's callbacks run
// inside that lock (from the poll, or from a leave) and call the host's report functions, which take their own locks
// and never call back into this file. A room's first start also starts one thread that sleeps until the game ends
// (coop_addon_exit).
#include "coop_addon.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "coop_session.h"
#include "host.h"
#include "platform/platform.h"

static const char addon_name[] = "co-op";

static struct {
    PlatMutex lock;
    CoopSession *session;
    int registered;         // online_addon_register accepted this add-on
    atomic_int start_read;  // the setting coop_start was read (once, at the first poll); written under the lock
    unsigned wait;          // the card wait this attempt answers (online_addon_wait); 0: none, or it has its answer
    int told_on;            // online_ext_session(1) was called for the session that is up
    int leaving;            // the end being told is this game's own leave
    unsigned port;          // the room's port, kept for the log line of the end
    // 1 from a create or join until the session's end was told: what the poll reads before it takes the lock, so a
    // run with no room pays one load per controller read.
    atomic_int live;
} g;

// The leave at the game's end (coop_addon_exit). Not in `g`: the thread serves every room of the process.
enum { EXIT_WAIT_MS = 500 };    // a leave takes the transport's two threads one receive wait each, about 20 ms
static atomic_int exit_asked;   // set with no lock held: the asker can be a signal handler on the waiting thread
static PlatMutex exit_lock;     // the waiting thread's own, for exit_wake; nobody else takes it
static PlatCond exit_wake;
static int exit_ready;          // the thread runs; written under the lock, before `live` goes up

// The transport's periods. Zero means the transport's own defaults; the test shortens them.
static CoopTpConfig addon_times;

static const char *reason_words(unsigned reason) {
    switch (reason) {
    case COOP_HUB_LEFT: return "left";
    case COOP_HUB_LOST: return "lost";
    case COOP_HUB_KICKED: return "kicked";
    case COOP_HUB_CLOSED: return "the room closed";
    case COOP_HUB_NOT_MEMBER: return "not a member";
    case COOP_HUB_NOT_SEATED: return "the seat was not confirmed";
    case COOP_TP_NO_ANSWER: return "no answer";
    case COOP_TP_FULL: return "the room is full";
    case COOP_TP_OVERRUN: return "the game fell behind the room";
    case COOP_SESSION_OWNER_LEFT: return "the owner left";
    default: return "no reason given";
    }
}

// The words of the game's failure window for a join or create that did not get a seat (75 printable characters at
// most, host.h online_addon_report). NULL: the game's own message, in the game's language ("squad not found" for a
// join, "could not create" for a create). Only a full room needs words the game's message does not have; they are
// English, as the toasts and the details screen's label are so far (addon.md, "The words").
static const char *failure_text(unsigned reason) { return reason == COOP_TP_FULL ? "The squad is full." : NULL; }

// A room's passcode on loopback: its port. 1 to 5 digits, so it fits the details screen's field
// (ONLINE_ADDON_FIELD_MAX).
static void passcode_of(unsigned port, char *out, size_t cap) { snprintf(out, cap, "%u", port); }

// The port a passcode names, 0 when it names none: 1 to 5 digits and nothing else, 1 to 65535.
static unsigned port_of(const char *passcode) {
    size_t n = passcode ? strlen(passcode) : 0;
    if (!n || n > 5 || strspn(passcode, "0123456789") != n) return 0;
    unsigned long port = strtoul(passcode, NULL, 10);
    return port <= 65535 ? (unsigned)port : 0;
}

// The details screen's player count ("2 / 4"), in place of its countdown. Refused, and not needed, while that
// screen is closed.
static void show_count(void) {
    char status[ONLINE_ADDON_STATUS_MAX + 1];
    snprintf(status, sizeof status, "%u / %u", coop_roster_count(g.session), (unsigned)COOP_MAX_PEERS);
    online_addon_details_status(status);
}

static void on_session(void *context, int started, unsigned reason) {
    (void)context;
    if (started) {
        const CoopPeer *me = coop_peer(g.session, coop_session_self(g.session));
        g.port = coop_session_port(g.session);
        rt_log("coop: session started: room on port %u, generation %u, this game is peer %u at station %u, the owner "
               "is peer %u", g.port, coop_session_generation(g.session), coop_session_self(g.session),
               me ? me->station : 0u, coop_auth_owner(g.session, COOP_DOMAIN_WORLD));
        if (g.wait) {
            char passcode[ONLINE_ADDON_PASSCODE_MAX + 1], status[ONLINE_ADDON_STATUS_MAX + 1];
            passcode_of(g.port, passcode, sizeof passcode);
            snprintf(status, sizeof status, "%u / %u", coop_roster_count(g.session), (unsigned)COOP_MAX_PEERS);
            OnlineAddonDetails details = {.passcode = passcode, .mode = ONLINE_ADDON_MODE_DEFAULT, .label = "Players:",
                                          .status = status};
            if (!online_addon_report_details(g.wait, &details))
                rt_log("coop: the card's wait %u did not take the answer (it timed out or the screen closed)", g.wait);
            g.wait = 0;
        }
        g.told_on = 1;
        online_ext_session(1);
        return;
    }
    rt_log("coop: session ended: %s (reason %u), room on port %u", reason_words(reason), reason, g.port);
    if (g.wait) {   // the card is still waiting: this create or join never got its seat
        online_addon_report(g.wait, ONLINE_ADDON_FAILED, failure_text(reason));
        g.wait = 0;
    } else if (g.told_on && !g.leaving) {
        online_addon_toast(reason == COOP_HUB_KICKED ? "You were removed from the squad." : "The squad has ended.");
    }
    if (g.told_on) online_ext_session(0);
    g.told_on = 0;
    g.port = 0;
    atomic_store(&g.live, 0);
}

static void on_peer(void *context, const CoopPeer *peer, int joined, unsigned reason) {
    (void)context;
    if (joined)
        rt_log("coop: peer %u joined at station %u (arrival %u): %u in the room", peer->id, peer->station,
               peer->arrival, coop_roster_count(g.session));
    else
        rt_log("coop: peer %u left station %u: %s (reason %u): %u in the room", peer->id, peer->station,
               reason_words(reason), reason, coop_roster_count(g.session));
    show_count();
}

static void exit_main(void *unused) {
    (void)unused;
    for (;;) {
        plat_mutex_lock(&exit_lock);
        while (!atomic_exchange(&exit_asked, 0)) plat_cond_wait(&exit_wake, &exit_lock);
        plat_mutex_unlock(&exit_lock);
        coop_addon_close();
    }
}

// Starts a session: creates a room on `port` (0: a port the OS picks) or joins the room there. `wait` is the card's
// wait the outcome answers, 0 for a room the settings asked for. The lock is held.
static int begin(int create, unsigned port, unsigned wait) {
    CoopTpConfig config = addon_times;
    config.backend = COOP_TP_LOOPBACK;
    config.capacity = COOP_MAX_PEERS;
    config.port = (uint16_t)port;
    if (!g.session) {
        g.session = coop_session_new(NULL, NULL);
        if (!g.session) return 0;
        coop_on_session(g.session, on_session, NULL);
        coop_on_peer(g.session, on_peer, NULL);
    }
    if (!(create ? coop_session_create(g.session, &config) : coop_session_join(g.session, &config))) return 0;
    g.wait = wait;
    g.leaving = 0;
    g.port = coop_session_port(g.session);
    if (!exit_ready) {
        exit_ready = plat_thread_spawn(exit_main, NULL, "coop exit", PLAT_STACK_MIN);
        if (!exit_ready) rt_log("coop: no thread for the leave at the game's end: the others would see a lost game");
    }
    atomic_store(&g.live, 1);
    return 1;
}

// The port a created room takes: the setting coop_port, 0 or unset for one the OS picks.
static unsigned create_port(void) {
    const char *set = cfg_get("XCX_COOP_PORT");
    unsigned port = set && *set ? port_of(set) : 0;
    if (set && *set && !port && strcmp(set, "0"))
        rt_log("coop: coop_port %s is not a port (1 to 65535): any free port", set);
    return port;
}

// The Create Private Squad card. 2: the room is being made, and on_session answers the card's wait.
static int addon_create(char *passcode, int passcode_cap) {
    if (passcode && passcode_cap > 0) passcode[0] = 0;
    plat_mutex_lock(&g.lock);
    int ok = 0;
    if (g.session && coop_session_state(g.session) != COOP_SESSION_IDLE) {
        rt_log("coop: create refused: this game is already in the room on port %u", g.port);
    } else if (!begin(1, create_port(), online_addon_wait())) {
        rt_log("coop: create failed: the room's port could not be opened (is coop_port in use?)");
    } else {
        // the same passcode the answer carries, for a caller that reads the buffer
        if (passcode && passcode_cap > 0) passcode_of(g.port, passcode, (size_t)passcode_cap);
        rt_log("coop: creating a room on port %u", g.port);
        ok = 2;
    }
    plat_mutex_unlock(&g.lock);
    return ok;
}

// The Play in Private Squad card. An empty passcode is the card asked while this add-on's session is up (host.h
// OnlineAddon.join): the answer is whether this game is in a room.
static int addon_join(const char *passcode) {
    plat_mutex_lock(&g.lock);
    int ok = 0;
    unsigned state = g.session ? coop_session_state(g.session) : COOP_SESSION_IDLE;
    if (!passcode || !*passcode) {
        ok = state == COOP_SESSION_ACTIVE;
    } else if (state != COOP_SESSION_IDLE) {
        rt_log("coop: join refused: this game is already in the room on port %u", g.port);
    } else if (!port_of(passcode)) {
        rt_log("coop: join refused: the passcode is not a room's port (1 to 65535)");
    } else if (!begin(0, port_of(passcode), online_addon_wait())) {
        rt_log("coop: join failed: no socket could be opened");
    } else {
        rt_log("coop: joining the room on port %u", g.port);
        ok = 2;
    }
    plat_mutex_unlock(&g.lock);
    return ok;
}

// The card's wait timed out, or the details screen's Leave button. A wait that timed out is closed, so its answer
// is dropped here and on_session reports nothing for it.
static void addon_leave(void) {
    plat_mutex_lock(&g.lock);
    if (g.session && coop_session_state(g.session) != COOP_SESSION_IDLE) {
        rt_log("coop: leaving the room on port %u", g.port);
        g.wait = 0;
        g.leaving = 1;
        coop_session_leave(g.session);
    }
    plat_mutex_unlock(&g.lock);
}

// The details screen's Start button. The screen closes by itself; a room has nothing to start yet, so this only
// says who was in it.
static void addon_start(void) {
    plat_mutex_lock(&g.lock);
    if (g.session && coop_session_state(g.session) == COOP_SESSION_ACTIVE)
        rt_log("coop: Start pressed with %u in the room (members %#x)", coop_roster_count(g.session),
               coop_roster_mask(g.session));
    plat_mutex_unlock(&g.lock);
}

void coop_addon_init(void) {
    const char *set = cfg_get("XCX_COOP_ADDON");
    if (!set || !*set || !strcmp(set, "0")) return;
    if (online_addon()) {
        rt_log("coop: another add-on registered first: the built-in co-op add-on stays out");
        return;
    }
    static const OnlineAddon addon = {
        .size = sizeof addon,
        .name = addon_name,
        .options = 1u << OPT_CREATE | 1u << OPT_PASSCODE,
        .create = addon_create,
        .join = addon_join,
        .leave = addon_leave,
        .flags = ONLINE_ADDON_DETAILS,
        .start = addon_start,
    };
    g.registered = online_addon_register(&addon);
}

// The setting coop_start, read once at the first controller read: "create", or the passcode of a room to join. It
// makes the room the cards would, with no card: for a second copy started beside the first, and for runs with no
// player. Only in Online mode Co-op or Hybrid with this add-on still registered (a game build without online play
// lets an add-on go, online_route.c online_route_close).
static void start_from_settings(void) {
    const char *set = cfg_get("XCX_COOP_START");
    if (!set || !*set) return;
    const OnlineAddon *now = online_addon();
    if (!now || now->name != addon_name || (online_mode() != ONLINE_COOP && online_mode() != ONLINE_HYBRID)) {
        rt_log("coop: coop_start %s ignored: the Online mode is not Co-op or Hybrid with the built-in add-on", set);
        return;
    }
    if (!strcmp(set, "create")) {
        if (begin(1, create_port(), 0)) rt_log("coop: coop_start: creating a room on port %u", g.port);
        else rt_log("coop: coop_start: create failed: the room's port could not be opened (is coop_port in use?)");
    } else if (port_of(set)) {
        if (begin(0, port_of(set), 0)) rt_log("coop: coop_start: joining the room on port %u", g.port);
        else rt_log("coop: coop_start: join failed: no socket could be opened");
    } else {
        rt_log("coop: coop_start %s is not create or a room's port (1 to 65535): ignored", set);
    }
}

void coop_addon_poll(void) {
    if (!g.registered) return;
    if (atomic_load_explicit(&g.start_read, memory_order_relaxed) &&
        !atomic_load_explicit(&g.live, memory_order_relaxed))
        return;
    plat_mutex_lock(&g.lock);
    if (!atomic_load(&g.start_read)) atomic_store(&g.start_read, 1), start_from_settings();
    if (g.session) coop_session_poll(g.session);
    plat_mutex_unlock(&g.lock);
}

void coop_addon_close(void) {
    plat_mutex_lock(&g.lock);
    CoopSession *session = g.session;
    if (session) {
        g.wait = 0;
        g.leaving = 1;
        coop_session_free(session);   // leaves first: on_session tells the end while g.session is still valid
        g.session = NULL;
    }
    plat_mutex_unlock(&g.lock);
}

// Runs in the exit hook, so on any thread and in any state: a crash's own exit can come from the thread that holds
// the lock or from one of the transport's threads, which a leave waits for, and on Linux SIGHUP interrupts a thread
// anywhere, the allocator included. So nothing is locked, allocated or logged here: the waiting thread leaves the
// room, and this one only watches `live`, which falls after the others were told. Bounded, whatever that thread meets.
// A PlatEvent would not do: setting one takes its lock, which the interrupted thread may hold. Without that lock a
// signal can fall between the waiting thread's look at `exit_asked` and its sleep, and be lost; so it is repeated.
void coop_addon_exit(void) {
    if (!atomic_load(&g.live) || !exit_ready) return;
    atomic_store(&exit_asked, 1);
    for (uint64_t t0 = plat_now_ms(); atomic_load(&g.live) && plat_now_ms() - t0 < EXIT_WAIT_MS;) {
        plat_cond_signal(&exit_wake);
        plat_sleep_ms(2);
    }
}
