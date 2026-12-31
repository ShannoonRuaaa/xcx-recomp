// The built-in co-op add-on (coop_addon.h, docs/sim-online/addon.md). It is the piece between the game's Online
// screens and the co-op session (coop_session.h): the cards' handlers start a session, and what the session reports
// goes back to the screens (the answer to the card's wait, the details screen's passcode and player count) and to
// online_ext_session, which is how the rest of the runtime learns that a squad of real players is on.
//
// Rooms. A passcode of digits is a port: a room between games on this computer, on the transport's `loopback` backend.
// Any other is an invite (coop_invite.h): a room between computers, on `dtls`. The setting coop_network says which kind
// this game creates; it joins either. Room, room_new and room_of are the places that know.
//
// Starting again. When the creator leaves or is lost and two or more games are left, one of them makes the room
// again and the others join it (docs/sim-online/addon.md, "The room starts again"). Three steps, kept apart: who that
// is (coop_next_creator), how the others find it (again_room, the addresses in an internet room), and making or
// joining the room (begin). `g.restart` is the restart under way; the screens keep their squad meanwhile.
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
#include "coop_couch.h"
#include "coop_game.h"
#include "coop_invite.h"
#include "coop_session.h"
#include "host.h"
#include "mod_events.h"
#include "platform/platform.h"
#include "ui_text.h"

static const char addon_name[] = "co-op";

// The port of a room open to other computers when the setting coop_port names none, so that a router is set up for it
// once. The default of the settings table's row (cfg_rows/coop.inc), which the F1 menu shows.
enum { DEFAULT_PORT = 24872 };

// What names a room: a port on this computer, or with a `count` in it an invite.
typedef struct {
    unsigned port;
    unsigned capacity;      // a room this game creates: its seats
    int again;              // a room made again: `generation` is the one it opens as
    uint16_t generation;
    CoopInvite invite;
} Room;

// The add-on's own messages between members (COOP_WIRE_STATE). The first byte is the domain, as in the game
// adapter's messages (coop_game.c), which has 0, 1 and 3: the domain, the type, the number of addresses, a byte of 0,
// then 6 bytes for each address (plat_udp_address, little-endian).
enum { DOMAIN_ADDON = 2, TYPE_ADDRESSES = 1, ADDRESSES_HEADER = 4, ADDRESS_BYTES = 6 };

static struct {
    PlatMutex lock;
    CoopSession *session;
    int registered;         // online_addon_register accepted this add-on
    atomic_int start_read;  // the setting coop_start was read (once, at the first poll); written under the lock
    uint64_t up_at;         // when the session that is up began, ms; 0 none
    unsigned couch_wait;    // split screen: the wait before the last new try, ms; it grows while rooms do not last
    uint64_t again;         // split screen: when the settings' room is tried once more, ms; 0 never
    unsigned couch_port;    // and the port its first game keeps for it
    unsigned wait;          // the card wait this attempt answers (online_addon_wait); 0: none, or it has its answer
    int show_invite;        // the settings made this room: no details screen shows its invite
    int told_on;            // online_ext_session(1) was called for the session that is up
    int leaving;            // the end being told is this game's own leave
    int count_due;          // the details screen was answered and has not taken a count since: the poll sends it
    unsigned count_shown;   // the count in the screen's last text, while count_due
    unsigned port;          // the room's port, kept for the log line of the end
    Room room;              // the room this game is in or asked for
    unsigned own_port;      // coop_port as it was at the create or join, 0 none: the menu can change it during the squad
    int in_room;            // coop_game_room(1) was called for the session that is up
    int from_settings;      // the room is the one coop_start asked for: a new invite of it goes on the clipboard
    int code_told;          // the screens were given the passcode of a room made again
    struct {
        int on;             // the room is being made again
        int mine;           // this game is the one that makes it
        unsigned next;      // the peer id of that game, in the room that ended
        uint64_t until, retry;
        Room room;          // the room that ended; on a game that joins, with the addresses of the one that creates
        unsigned busy;      // on the game that creates: the port the last try could not open, 0 none
    } restart;
    // An internet room: the addresses the members next in line sent, by peer id, for the session that is up. They are
    // in the invite's terms: never in a log, and forgotten when the session ends.
    CoopInvite heard[COOP_MAX_PEERS];
    CoopInvite mine;        // this game's, once it was next in line
    uint64_t addresses_sent;    // when they were last sent; 0: send now
    // 1 from a create or join until the session's end was told: what the poll reads before it takes the lock, so a
    // run with no room pays one load per controller read.
    atomic_int live;
    atomic_int retry;       // split screen: the room ended and is made again at `again`; none in between for a mod (mod_room.h)
    atomic_int opening;     // begin is at it: up before it asks whether a mod keeps the room out (mod_room.h)
} g;

// The leave at the game's end (coop_addon_exit). Not in `g`: the thread serves every room of the process.
enum { EXIT_WAIT_MS = 500 };    // a leave takes the transport's two threads one receive wait each, about 20 ms
static atomic_int exit_asked;   // set with no lock held: the asker can be a signal handler on the waiting thread
static PlatMutex exit_lock;     // the waiting thread's own, for exit_wake; nobody else takes it
static PlatCond exit_wake;
static int exit_ready;          // the thread runs; written under the lock, before `live` goes up

// The transport's periods. Zero means the transport's own defaults; the test shortens them.
static CoopTpConfig addon_times;

// A room that is made again has RESTART_MS, from the end this game saw, to be up with another member in it: ending
// the game's old play session alone can take close to 20 s. ADDRESS_MS: the next in line sends its addresses again,
// for a message that was lost. The test shortens both.
enum { RESTART_MS = 30000, ADDRESS_MS = 5000, RETRY_MS = 250 };
static unsigned restart_ms = RESTART_MS, address_ms = ADDRESS_MS;

static void add_addresses(CoopInvite *invite, unsigned port);
static unsigned create_port(void);
static int begin(int create, const Room *room, unsigned wait);
static int open_room(int create, const Room *room, unsigned wait);
static void passcode_of(const Room *room, char *out, size_t cap);

static const char *reason_words(unsigned reason) {
    switch (reason) {
    case COOP_HUB_LEFT: return "left";
    case COOP_HUB_LOST: return "lost";
    case COOP_HUB_KICKED: return "kicked";
    case COOP_HUB_CLOSED: return "the room closed";
    case COOP_HUB_NOT_MEMBER: return "not a member";
    case COOP_HUB_NOT_SEATED: return "the seat was not confirmed";
    case COOP_HUB_REFUSED: return "another secret than the room's";
    case COOP_TP_NO_ANSWER: return "no answer";
    case COOP_TP_FULL: return "the room is full";
    case COOP_TP_OVERRUN: return "the game fell behind the room";
    case COOP_SESSION_OWNER_LEFT: return "the owner left";
    default: return "no reason given";
    }
}

// The words of the game's failure window for a join or create that did not get a seat (host.h online_addon_report).
// NULL: the game's own message, in the game's language ("squad not found" for a join, "could not create" for a
// create). Only a full room needs words the game's message does not have. They and the add-on's other words on the
// game's screens (the toasts, the details screen's label and field) are in the game's language, from the text catalog
// (runtime/ui_text.c, runtime/i18n; addon.md, "The words").
static const char *failure_text(unsigned reason) { return reason == COOP_TP_FULL ? ui_text(UI_COOP_SQUAD_FULL) : NULL; }

_Static_assert(COOP_INVITE_MAX <= ONLINE_ADDON_PASSCODE_MAX, "an invite fits the cards' passcode");

// A room's passcode: the port, which fits the details screen's field, or the invite, which the screen puts on the
// clipboard.
static void passcode_of(const Room *room, char *out, size_t cap) {
    char invite[COOP_INVITE_MAX + 1];
    if (room->invite.count && coop_invite_put(&room->invite, invite)) snprintf(out, cap, "%s", invite);
    else snprintf(out, cap, "%u", room->port);
}

// The port a passcode names, 0 when it names none: 1 to 5 digits and nothing else, 1 to 65535.
static unsigned port_of(const char *passcode) {
    size_t n = passcode ? strlen(passcode) : 0;
    if (!n || n > 5 || strspn(passcode, "0123456789") != n) return 0;
    unsigned long port = strtoul(passcode, NULL, 10);
    return port <= 65535 ? (unsigned)port : 0;
}

// The room a passcode names; 0 when it names none.
static int room_of(const char *passcode, Room *room) {
    memset(room, 0, sizeof *room);
    room->port = port_of(passcode);
    return room->port || coop_invite_get(passcode, &room->invite);
}

// The details screen's player count ("2 / 4"), in place of its countdown. Refused, and not needed, while that
// screen is closed. The screen opens some frames after the card's answer: a member who arrives in between (on a
// joiner, the members already in the room arrive just after its seat) changes the count before the screen can take
// it, so until the screen has taken a count the poll sends one that differs from the answer's (count_due).
static void show_count(void) {
    char status[ONLINE_ADDON_STATUS_MAX + 1];
    snprintf(status, sizeof status, "%u / %u", coop_roster_count(g.session), coop_session_capacity(g.session));
    if (online_addon_details_status(status)) {
        g.count_due = 0;
        rt_log("coop: the details screen shows %s", status);   // for a test's --expect, in place of a picture
    }
}

// The details screen's passcode for a room made again: the screen the join card opens in a squad shows it, and puts
// one too long for its field on the clipboard. Empty: forget it.
static void tell_passcode(const Room *room) {
    char passcode[ONLINE_ADDON_PASSCODE_MAX + 1] = "";
    if (room) passcode_of(room, passcode, sizeof passcode);
    online_addon_session_passcode(passcode);
    g.code_told = room != NULL;
}

// The squad is over for the screens. The lock is held.
static void squad_off(void) {
    if (g.told_on) online_ext_session(0);
    g.told_on = 0;
    if (g.code_told) tell_passcode(NULL);
    atomic_store(&g.live, 0);
}

static void say_ended(unsigned reason) {
    online_addon_toast(ui_text(reason == COOP_HUB_KICKED ? UI_COOP_REMOVED : UI_COOP_ENDED));
}

// What the screens say of a port that could not be opened.
static void port_words(unsigned port, char *out, size_t cap) { snprintf(out, cap, ui_text(UI_COOP_PORT_BUSY), port); }

static void say_port(unsigned port) {
    char words[MOD_ACT_TEXT];
    port_words(port, words, sizeof words);
    mod_action_toast(addon_name, words);
}

// The restart is over, one way or the other: nothing of it is kept.
static void again_forget(void) { memset(&g.restart, 0, sizeof g.restart); }

// The room is not made again after all: the squad ends as it would have without the restart. The toast of an end
// draws on the game's squad screen, so a player in the field, who saw the restart begin, gets it there too.
static void again_fail(const char *why) {
    rt_log("coop: the room did not start again: %s", why);
    if (g.restart.busy) say_port(g.restart.busy);
    again_forget();
    mod_action_toast(addon_name, ui_text(UI_COOP_ENDED));
    if (coop_session_state(g.session) != COOP_SESSION_IDLE) coop_session_leave(g.session);   // on_session tells it
    else say_ended(0), squad_off();
}

// An end that was the creator going, with two or more games left: the room is to be made again. 0: it is over.
static int again_plan(unsigned reason) {
    if (coop_couch_half()) return 0;    // the split screen makes its room again itself (couch_again)
    // LOST: the hub gave up its creator. NOT_MEMBER: on one computer, a member that missed the close and was told so
    // by the next room on the port.
    if (reason != COOP_HUB_CLOSED && reason != COOP_HUB_LOST && reason != COOP_TP_NO_ANSWER &&
        !(reason == COOP_HUB_NOT_MEMBER && !g.room.invite.count))
        return 0;
    CoopSessionLast last = coop_session_last(g.session);
    unsigned next = coop_next_creator(last.roster, last.creator);
    unsigned left = next ? last.roster & ~(1u << (last.creator - 1)) : 0;
    if (!(left & (left - 1))) return 0;     // fewer than two bits
    uint64_t now = plat_now_ms();
    g.restart.on = 1;
    g.restart.next = next;
    g.restart.mine = next == last.self;
    g.restart.until = now + restart_ms;
    g.restart.retry = now;
    g.restart.room = g.room;
    g.restart.room.capacity = last.capacity;
    g.restart.room.again = 1;
    g.restart.room.generation = (uint16_t)(coop_session_last_generation(g.session) + 1);
    if (g.room.invite.count && !g.restart.mine) {
        g.restart.room.invite.count = g.heard[next - 1].count;
        memcpy(g.restart.room.invite.address, g.heard[next - 1].address, sizeof g.heard[next - 1].address);
    }
    if (g.restart.mine) rt_log("coop: the room starts again: this game creates it");
    else rt_log("coop: the room starts again: the game that was peer %u creates it", next);
    return 1;
}

// How this game finds the room that is made again, apart from who makes it and from making or joining it: another way
// to find it (a relay's room) goes here. 0: there is no way to it.
static int again_room(Room *room) {
    *room = g.restart.room;
    if (!*room->invite.secret) return 1;    // on one computer: the same port
    if (!g.restart.mine) return room->invite.count != 0;     // the addresses its creator sent, if they came
    if (g.own_port) room->port = g.own_port;    // this game's own port if it named one, else the room's
    return 1;
}

static void again_step(void) {
    uint64_t now = plat_now_ms();
    if (now >= g.restart.until) {
        again_fail(g.restart.mine ? "nobody joined in time" : "it could not be joined in time");
        return;
    }
    if (online_kept_out(ONLINE_COOP)) {
        again_fail("a mod that is on is not for co-op");
        return;
    }
    if (coop_session_state(g.session) != COOP_SESSION_IDLE || now < g.restart.retry) return;
    g.restart.retry = now + RETRY_MS;
    Room room;
    if (!again_room(&room)) {
        again_fail("the addresses of the game that creates it never came");
        return;
    }
    // A port that is still taken, or no socket: tried again until the time is over.
    int up = begin(g.restart.mine, &room, 0);
    g.restart.busy = !up && g.restart.mine ? room.port : 0;
    if (up) g.show_invite = g.restart.mine && g.from_settings && *room.invite.secret;
}

// The next in line tells the others where it would listen, so that they can find the room it makes. In an internet
// room only: on one computer they know the port.
static void tell_addresses(void) {
    if (!g.room.invite.count || coop_session_state(g.session) != COOP_SESSION_ACTIVE) return;
    unsigned self = coop_session_self(g.session), creator = coop_session_creator(g.session);
    if (coop_next_creator(coop_roster_mask(g.session), creator) != self) return;
    uint64_t now = plat_now_ms();
    if (g.addresses_sent && now - g.addresses_sent < address_ms) return;
    if (!g.mine.count) add_addresses(&g.mine, g.own_port ? g.own_port : g.port);
    uint8_t m[ADDRESSES_HEADER + COOP_INVITE_ADDRESSES * ADDRESS_BYTES] = {DOMAIN_ADDON, TYPE_ADDRESSES,
                                                                          (uint8_t)g.mine.count};
    for (unsigned i = 0; i < g.mine.count; i++)
        for (unsigned k = 0; k < ADDRESS_BYTES; k++)
            m[ADDRESSES_HEADER + i * ADDRESS_BYTES + k] = (uint8_t)(g.mine.address[i] >> 8 * k);
    int missed = 0;
    for (unsigned id = 1; id <= COOP_MAX_PEERS; id++)
        if (id != self && id != creator && coop_peer(g.session, id))
            missed |= !coop_session_send(g.session, id, COOP_WIRE_STATE, m,
                                         ADDRESSES_HEADER + g.mine.count * ADDRESS_BYTES);
    // a link that is not up yet: again soon
    g.addresses_sent = missed && address_ms > RETRY_MS ? now - address_ms + RETRY_MS : now;
}

static void heard_addresses(unsigned peer, const uint8_t *bytes, size_t size) {
    if (size < ADDRESSES_HEADER || bytes[1] != TYPE_ADDRESSES || !bytes[2] || bytes[2] > COOP_INVITE_ADDRESSES ||
        size != (size_t)ADDRESSES_HEADER + bytes[2] * ADDRESS_BYTES)
        return;
    CoopInvite *to = &g.heard[peer - 1];
    to->count = bytes[2];
    for (unsigned i = 0; i < to->count; i++) {
        to->address[i] = 0;
        for (unsigned k = 0; k < ADDRESS_BYTES; k++)
            to->address[i] |= (uint64_t)bytes[ADDRESSES_HEADER + i * ADDRESS_BYTES + k] << 8 * k;
    }
}

// Split screen (coop_couch.h): a room that ended without this player leaving it, such as on the way to the title, is made
// or joined again, on the same port, until it works. Everywhere else coop_start is read once. A room that does not last
// (the game may hold the last play session until the title) is tried less and less often, with one toast for them all.
enum { COUCH_AGAIN_MS = 5000, COUCH_AGAIN_MAX_MS = 40000, COUCH_LASTS_MS = 60000 };
static int couch_brief(void) { return g.couch_wait && (!g.up_at || plat_now_ms() - g.up_at < COUCH_LASTS_MS); }
static void couch_again(void) {
    if (!coop_couch_half() || g.leaving) return;
    unsigned longer = g.couch_wait * 2 < COUCH_AGAIN_MAX_MS ? g.couch_wait * 2 : COUCH_AGAIN_MAX_MS;
    g.couch_wait = couch_brief() ? longer : COUCH_AGAIN_MS;
    g.again = plat_now_ms() + g.couch_wait;
    atomic_store(&g.retry, 1);
    atomic_store(&g.start_read, 0);
}

static void on_session(void *context, int started, unsigned reason) {
    (void)context;
    if (started) {
        const CoopPeer *me = coop_peer(g.session, coop_session_self(g.session));
        g.port = coop_session_port(g.session);
        rt_log("coop: session started: room on port %u, generation %u, this game is peer %u at station %u, the owner "
               "is peer %u, %u seats", g.port, coop_session_generation(g.session), coop_session_self(g.session),
               me ? me->station : 0u, coop_auth_owner(g.session, COOP_DOMAIN_WORLD), coop_session_capacity(g.session));
        if (g.wait) {
            char passcode[ONLINE_ADDON_PASSCODE_MAX + 1], status[ONLINE_ADDON_STATUS_MAX + 1];
            passcode_of(&g.room, passcode, sizeof passcode);
            snprintf(status, sizeof status, "%u / %u", coop_roster_count(g.session), coop_session_capacity(g.session));
            OnlineAddonDetails details = {.passcode = passcode, .mode = ONLINE_ADDON_MODE_DEFAULT,
                                          .label = ui_text(UI_COOP_PLAYERS), .status = status,
                                          .field = g.room.invite.count ? ui_text(UI_COOP_COPIED) : NULL};
            if (online_addon_report_details(g.wait, &details)) {
                g.count_due = 1, g.count_shown = coop_roster_count(g.session);
                rt_log("coop: the details screen shows %s", status);
            }
            else
                rt_log("coop: the card's wait %u did not take the answer (it timed out or the screen closed)", g.wait);
            g.wait = 0;
        } else if (g.show_invite) {
            char invite[COOP_INVITE_MAX + 1];
            int ok = coop_invite_put(&g.room.invite, invite) && plat_clipboard_set(invite);
            rt_log("coop: coop_start: the room's invite %s the clipboard", ok ? "is on" : "could not be put on");
        }
        g.show_invite = 0;
        memset(g.heard, 0, sizeof g.heard);
        memset(&g.mine, 0, sizeof g.mine);
        g.addresses_sent = 0;
        int again = g.restart.on;
        if (again) {
            rt_log("coop: the room is up again");
            tell_passcode(&g.room);
            if (!g.restart.mine) again_forget();   // this game is back in it; the one that made it waits for another
        }
        if (!g.told_on) g.told_on = 1, online_ext_session(1);
        g.up_at = plat_now_ms();
        coop_game_room(1, me ? me->station : 0);
        g.in_room = 1;
        if (again) show_count();
        if (!g.room.invite.count && me && me->id == coop_auth_owner(g.session, COOP_DOMAIN_WORLD)) {
            if (coop_couch_split()) g.couch_port = g.port;
            coop_couch_room(g.port);
        }
        return;
    }
    rt_log("coop: session ended: %s (reason %u), room on port %u", reason_words(reason), reason, g.port);
    if (g.wait) {   // the card is still waiting: this create or join never got its seat
        online_addon_report(g.wait, ONLINE_ADDON_FAILED, failure_text(reason));
        g.wait = 0;
    } else if (g.restart.on) {
        g.restart.retry = plat_now_ms() + RETRY_MS;   // an attempt that did not get there: again, until the time is over
    } else if (g.told_on && !g.leaving) {
        if (again_plan(reason)) mod_action_toast(addon_name, ui_text(UI_COOP_RESTARTING));
        else if (!couch_brief()) say_ended(reason);
    }
    if (g.in_room) coop_game_room(0, 0);
    g.in_room = 0;
    memset(g.heard, 0, sizeof g.heard);
    memset(&g.mine, 0, sizeof g.mine);
    g.count_due = 0;
    g.port = 0;
    couch_again();   // before squad_off: this game is in a room without a break
    if (!g.restart.on) squad_off();
    g.up_at = 0;
}

static void on_peer(void *context, const CoopPeer *peer, int joined, unsigned reason) {
    (void)context;
    if (joined)
        rt_log("coop: peer %u joined at station %u (arrival %u): %u in the room", peer->id, peer->station,
               peer->arrival, coop_roster_count(g.session));
    else
        rt_log("coop: peer %u left station %u: %s (reason %u): %u in the room", peer->id, peer->station,
               reason_words(reason), reason, coop_roster_count(g.session));
    coop_game_member(peer, joined);
    show_count();
    g.addresses_sent = 0;       // the roster changed: the next in line tells the members as they are now
    if (!joined) return;
    memset(&g.heard[peer->id - 1], 0, sizeof g.heard[0]);    // another member in that seat
    if (g.restart.on && g.restart.mine) {
        again_forget();
        rt_log("coop: the room is this game's now");
        mod_action_toast(addon_name, ui_text(UI_COOP_YOURS));
    }
}

static void on_message(void *context, const CoopPeer *from, unsigned kind, const uint8_t *bytes, size_t size,
                       int to_all) {
    (void)context;
    (void)to_all;
    if (kind == COOP_WIRE_STATE && size && bytes[0] == DOMAIN_ADDON) heard_addresses(from->id, bytes, size);
    else coop_game_message(from, kind, bytes, size);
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

// The addresses in the invite of a room this game created on `port`: those of the setting coop_address, which only the
// player can know (the router's, with the port it passes on, or a private network's), then this computer's own.
static void add_addresses(CoopInvite *invite, unsigned port) {
    const char *set = cfg_get("XCX_COOP_ADDRESS");
    invite->count = 0;
    // An entry is named by its place in the setting, never by its text: players post their logs, and an entry they
    // mistyped is usually their own public address.
    unsigned entry = 0;
    for (const char *p = set ? set : ""; *p;) {
        size_t used = 0, word = strcspn(p, ", ");
        if (word) {
            entry++;
            uint64_t address = coop_invite_address(p, port, &used);
            if (!address || used != word)
                rt_log("coop: coop_address: entry %u is no address (a.b.c.d or a.b.c.d:port)", entry);
            else if (invite->count == COOP_INVITE_ADDRESSES)
                rt_log("coop: coop_address: an invite holds %d addresses: entry %u is left out", COOP_INVITE_ADDRESSES,
                       entry);
            else invite->address[invite->count++] = address;
        }
        p += word + (p[word] != 0);
    }
    uint32_t own = plat_udp_own_ip4();
    uint64_t address = plat_udp_address(own ? own : PLAT_UDP_LOCALHOST, (uint16_t)port);
    for (unsigned i = 0; i < invite->count; i++)
        if (invite->address[i] == address) return;
    if (invite->count < COOP_INVITE_ADDRESSES) invite->address[invite->count++] = address;
}

int coop_addon_port_typed(const char *typed, char out[8]) {
    while (*typed == ' ') typed++;
    size_t n = strlen(typed);
    while (n && typed[n - 1] == ' ') n--;
    out[0] = 0;
    if (!n) return 1;
    if (n > 5 || strspn(typed, "0123456789") < n) return 0;
    unsigned long port = strtoul(typed, NULL, 10);
    if (port > 65535) return 0;
    snprintf(out, 8, "%lu", port);
    return 1;
}

unsigned coop_addon_next_port(void) {   // as room_new, without its log lines: the menu asks on every frame
    const char *set = cfg_get("XCX_COOP_PORT"), *network = cfg_get("XCX_COOP_NETWORK");
    const unsigned port = set ? port_of(set) : 0;
    if (port || (set && !strcmp(set, "0"))) return port;
    return network && !strcmp(network, "1") ? DEFAULT_PORT : 0;
}

int coop_addon_address_typed(const char *typed, char *out, size_t cap) {
    size_t at = 0, entries = 0;
    if (cap) out[0] = 0;
    for (const char *p = typed; *p;) {
        size_t used = 0, word = strcspn(p, ", ");
        if (word) {
            if (!coop_invite_address(p, DEFAULT_PORT, &used) || used != word || ++entries > COOP_INVITE_ADDRESSES ||
                at + word + 3 > cap) {
                if (cap) out[0] = 0;
                return 0;
            }
            at += (size_t)snprintf(out + at, cap - at, "%s%.*s", at ? ", " : "", (int)word, p);
        }
        p += word + (p[word] != 0);
    }
    return 1;
}

// Starts a session: creates a room (port 0: one the OS picks) or joins it. `wait` is the card's wait the outcome
// answers, 0 for a room the settings asked for. The lock is held. Every room of this add-on begins here, so this is where a mod that
// is not for co-op stops it, whoever asked: the wait gets the reason.
static int begin(int create, const Room *room, unsigned wait) {
    atomic_store(&g.opening, 1);
    int ok = open_room(create, room, wait);
    atomic_store(&g.opening, 0);    // `live` is up by now, or there is no room
    return ok;
}
static int open_room(int create, const Room *room, unsigned wait) {
    if (online_kept_out(ONLINE_COOP)) {
        rt_log("coop: no room: a mod that is on is not for co-op (its page in the mod catalog says so)");
        if (wait) online_addon_report(wait, ONLINE_ADDON_FAILED, ui_text(UI_COOP_KEPT_OUT));
        return 0;
    }
    CoopTpConfig config = addon_times;
    const CoopInvite *invite = &room->invite;
    config.backend = COOP_TP_LOOPBACK;
    config.capacity = (uint8_t)room->capacity;     // a join takes the room's
    config.port = (uint16_t)room->port;
    config.generation_set = (uint8_t)(create && room->again);
    config.generation = room->generation;
    if (*invite->secret) config.backend = COOP_TP_DTLS, config.secret = invite->secret,
                         config.secret_size = COOP_INVITE_SECRET;
    if (*invite->secret && !create) {
        config.ip4 = (uint32_t)(invite->address[0] >> 16), config.port = (uint16_t)invite->address[0];
        for (unsigned i = 1; i < invite->count; i++) config.also[i - 1] = invite->address[i];
    }
    if (!g.session) {
        g.session = coop_session_new(NULL, NULL);
        if (!g.session) return 0;
        coop_on_session(g.session, on_session, NULL);
        coop_on_peer(g.session, on_peer, NULL);
        coop_on_message(g.session, on_message, NULL);
    }
    if (!(create ? coop_session_create(g.session, &config) : coop_session_join(g.session, &config))) return 0;
    g.wait = wait;
    if (!room->again) {
        const char *port = cfg_get("XCX_COOP_PORT");
        g.own_port = port ? port_of(port) : 0;
    }
    g.show_invite = create && !wait && *invite->secret;
    g.leaving = 0;
    g.port = coop_session_port(g.session);
    g.room = *room;
    g.room.port = g.port;
    if (create && *invite->secret) add_addresses(&g.room.invite, g.port);
    if (!exit_ready) {
        exit_ready = plat_thread_spawn(exit_main, NULL, "coop exit", PLAT_STACK_MIN);
        if (!exit_ready) rt_log("coop: no thread for the leave at the game's end: the others would see a lost game");
    }
    if (g.again) atomic_store(&g.start_read, 1);   // a room is up, whoever asked for it
    atomic_store(&g.live, 1);
    atomic_store(&g.retry, 0);  // also for a card's room between two tries: this one is it, and leaving it leaves no try to come
    return 1;
}

// Which kind of room it is, for the log. Never the invite itself: players post their logs.
static const char *kind_words(void) { return g.room.invite.count ? ", by invite" : ""; }

// The port the setting coop_port names, 0 when it names none.
static unsigned create_port(void) {
    const char *set = cfg_get("XCX_COOP_PORT");
    unsigned port = set && *set ? port_of(set) : 0;
    if (set && *set && !port && strcmp(set, "0"))
        rt_log("coop: coop_port %s is not a port (1 to 65535): ignored", set);
    return port;
}

// The seats of a room this game creates: the setting coop_players. The room keeps them until it ends.
static unsigned create_capacity(void) {
    const char *set = cfg_value("XCX_COOP_PLAYERS");
    if (set[0] >= '2' && set[0] <= '0' + COOP_MAX_PEERS && !set[1]) return (unsigned)(set[0] - '0');
    rt_log("coop: coop_players %s is not 2 to %d: 2", set, COOP_MAX_PEERS);
    return 2;
}

// The room the settings have this game create, by the card too. The split screen's first game keeps one port, any free one
// at first: its second game knows the room by it. The lock is held.
static void room_new(Room *room) {
    memset(room, 0, sizeof *room);
    room->port = coop_couch_split() ? g.couch_port : create_port();
    room->capacity = create_capacity();
    const char *network = cfg_get("XCX_COOP_NETWORK"), *secret = cfg_get("XCX_COOP_SECRET");
    if (!network || strcmp(network, "1")) return;
    if (!(secret && *secret && coop_invite_secret_get(secret, room->invite.secret))) {
        if (secret && *secret) rt_log("coop: coop_secret is not %d letters and digits: a new one", COOP_INVITE_SECRET);
        uint8_t random[5];
        if (!plat_random(random, sizeof random)) {
            rt_log("coop: no random numbers for a secret: the room is for this computer only");
            return;
        }
        coop_invite_secret(random, room->invite.secret);
    }
    // A room open to other computers has a fixed port unless the player asks for another, or for any free one (0).
    const char *port = cfg_get("XCX_COOP_PORT");
    if (!room->port && !(port && !strcmp(port, "0"))) room->port = DEFAULT_PORT;
}

// The Create Private Squad card. 2: the room is being made, and on_session answers the card's wait.
static int addon_create(char *passcode, int passcode_cap) {
    Room room;
    if (passcode && passcode_cap > 0) passcode[0] = 0;
    plat_mutex_lock(&g.lock);
    room_new(&room);
    unsigned wait = online_addon_wait();
    int ok = 0;
    if (g.restart.on || (g.session && coop_session_state(g.session) != COOP_SESSION_IDLE)) {
        rt_log("coop: create refused: this game is already in the room on port %u",
               g.restart.on ? g.restart.room.port : g.port);
    } else if (!begin(1, &room, wait)) {
        if (!online_kept_out(ONLINE_COOP)) {    // else the wait has its reason already
            rt_log("coop: create failed: port %u (0: any free one) could not be opened (is it in use?)", room.port);
            if (room.port) {    // the card's failure window says which port, in place of the game's own words
                char words[MOD_ACT_TEXT];
                port_words(room.port, words, sizeof words);
                if (online_addon_report(wait, ONLINE_ADDON_FAILED, words)) ok = 2;
            }
        }
    } else {
        // the same passcode the answer carries, for a caller that reads the buffer
        if (passcode && passcode_cap > 0) passcode_of(&g.room, passcode, (size_t)passcode_cap);
        g.from_settings = 0;
        rt_log("coop: creating a room on port %u%s", g.port, kind_words());
        ok = 2;
    }
    plat_mutex_unlock(&g.lock);
    return ok;
}

// The Play in Private Squad card. An empty passcode is the card asked while this add-on's session is up (host.h
// OnlineAddon.join): the answer is whether this game is in a room.
static int addon_join(const char *passcode) {
    Room room;
    plat_mutex_lock(&g.lock);
    int ok = 0;
    unsigned state = g.session ? coop_session_state(g.session) : COOP_SESSION_IDLE;
    if (!passcode || !*passcode) {
        ok = state == COOP_SESSION_ACTIVE || g.restart.on;
    } else if (state != COOP_SESSION_IDLE || g.restart.on) {
        rt_log("coop: join refused: this game is already in the room on port %u",
               g.restart.on ? g.restart.room.port : g.port);
    } else if (!room_of(passcode, &room)) {
        rt_log("coop: join refused: the passcode is no invite and not a room's port (1 to 65535)");
    } else if (!begin(0, &room, online_addon_wait())) {
        if (!online_kept_out(ONLINE_COOP)) rt_log("coop: join failed: no socket could be opened");
    } else {
        g.from_settings = 0;
        rt_log("coop: joining the room on port %u%s", g.port, kind_words());
        ok = 2;
    }
    plat_mutex_unlock(&g.lock);
    return ok;
}

// The card's wait timed out, or the details screen's Leave button. A wait that timed out is closed, so its answer
// is dropped here and on_session reports nothing for it.
static void addon_leave(void) {
    plat_mutex_lock(&g.lock);
    int up = g.session && coop_session_state(g.session) != COOP_SESSION_IDLE;
    if (up || g.restart.on) {
        rt_log("coop: leaving the room on port %u", up ? g.port : g.restart.room.port);
        g.wait = 0;
        g.leaving = 1;
        again_forget();
        if (up) coop_session_leave(g.session);
        else squad_off();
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

int coop_addon_registered(void) { return g.registered; }
// The room last, once more: one that was being opened, or waited for its next try, at the first look may be up by the others.
int coop_addon_in_room(void) { return atomic_load(&g.live) || atomic_load(&g.opening) || atomic_load(&g.retry) || atomic_load(&g.live); }

void coop_addon_init(void) {
    // On unless coop_addon is 0: it only offers Co-op and Hybrid in the Online mode row, whose default stays Off.
    if (!strcmp(cfg_value("XCX_COOP_ADDON"), "0")) return;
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
    if (g.registered) coop_game_register(addon_name);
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
        rt_log("coop: coop_start ignored: the Online mode is not Co-op or Hybrid with the built-in add-on");
        return;
    }
    Room room;
    g.from_settings = 1;
    if (!strcmp(set, "create")) {
        room_new(&room);
        if (begin(1, &room, 0)) rt_log("coop: coop_start: creating a room on port %u%s", g.port, kind_words());
        else if (!online_kept_out(ONLINE_COOP)) {   // no later try helps with such a mod, on until the player turns it off or longer
            rt_log("coop: coop_start: create failed: the room's port %u could not be opened (is it in use?)", room.port);
            if (room.port && !couch_brief()) say_port(room.port);   // no card: a toast, once for the split screen's tries
            couch_again();
        }
    } else if (room_of(set, &room)) {
        if (begin(0, &room, 0)) rt_log("coop: coop_start: joining the room on port %u%s", g.port, kind_words());
        else if (!online_kept_out(ONLINE_COOP)) rt_log("coop: coop_start: join failed: no socket could be opened"), couch_again();
    } else {
        rt_log("coop: coop_start is not create, an invite or a room's port (1 to 65535): ignored");
    }
}

void coop_addon_poll(void) {
    if (!g.registered) return;
    if (atomic_load_explicit(&g.start_read, memory_order_relaxed) &&
        !atomic_load_explicit(&g.live, memory_order_relaxed))
        return;
    plat_mutex_lock(&g.lock);
    if (!atomic_load(&g.start_read) && !atomic_load(&g.live) && plat_now_ms() >= g.again) {
        atomic_store(&g.start_read, 1), start_from_settings();
        if (atomic_load(&g.start_read)) atomic_store(&g.retry, 0);   // a room by now, or no later try
    }
    if (g.session) coop_session_poll(g.session);
    if (g.restart.on) again_step();
    if (g.session) tell_addresses();
    if (g.count_due && g.session && coop_roster_count(g.session) != g.count_shown) show_count();
    plat_mutex_unlock(&g.lock);
}

int coop_addon_send(unsigned station, unsigned kind, const void *bytes, size_t size) {
    plat_mutex_lock(&g.lock);
    const CoopPeer *peer = g.session ? coop_peer_at_station(g.session, station) : NULL;
    int ok = peer && !peer->self && coop_session_send(g.session, peer->id, kind, bytes, size);
    plat_mutex_unlock(&g.lock);
    return ok;
}

unsigned coop_addon_budget(unsigned station) {
    plat_mutex_lock(&g.lock);
    const CoopPeer *peer = g.session ? coop_peer_at_station(g.session, station) : NULL;
    unsigned n = peer && !peer->self ? coop_session_budget(g.session, peer->id) : 0;
    plat_mutex_unlock(&g.lock);
    return n;
}

// Leaves the room with the toast an end gets that the player did not ask for (g.leaving stays 0).
static void drop(const char *why) {
    if (!atomic_load(&g.live)) return;
    plat_mutex_lock(&g.lock);
    int up = g.session && coop_session_state(g.session) != COOP_SESSION_IDLE, again = g.restart.on;
    if (up || again) {
        rt_log("coop: leaving the room on port %u: %s", up ? g.port : g.restart.room.port, why);
        again_forget();
        // as in again_fail: a player in the field saw the restart begin and hears of its end there
        if (again) mod_action_toast(addon_name, ui_text(UI_COOP_ENDED));
        if (up) coop_session_leave(g.session);
        else say_ended(0), squad_off();
    }
    plat_mutex_unlock(&g.lock);
}
void coop_addon_give_up(const char *why) { drop(why); }
void coop_addon_title(void) { drop("back at the title"); }

void coop_addon_close(void) {
    plat_mutex_lock(&g.lock);
    CoopSession *session = g.session;
    if (session) {
        g.wait = 0;
        g.leaving = 1;
        again_forget();
        coop_session_free(session);   // leaves first: on_session tells the end while g.session is still valid
        g.session = NULL;
        squad_off();                  // between two tries to make the room again there is no session to end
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
