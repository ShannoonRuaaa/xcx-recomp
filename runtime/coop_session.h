// The co-op session and roster: one game's view of the room it is in (docs/sim-online/session.md). Who the members
// are, which of them this game is, who created the room, the room's generation, and the game station each member
// is. It sits on the transport (coop_transport.h) and knows nothing of records, party entries or enemies; the game
// adapter above it asks it who is there and is told when that changes.
//
// The plan's names (issue #396) and these: coop_session_create/join/leave, coop_roster_count, coop_peer,
// coop_on_peer, coop_auth_owner and coop_auth_is_mine, each with a handle, since a test runs several sessions in one
// process. A game has one.
//
// Every function is called from one thread, the game's, and every callback runs on it, inside coop_session_poll or
// coop_session_leave. A callback may call any function here except coop_session_free: coop_session_leave ends the
// session, coop_session_poll does nothing, and coop_session_create and coop_session_join start the next session from
// the end callback (from any other callback they answer 0, since a session is there or is ending).
#ifndef COOP_SESSION_H
#define COOP_SESSION_H

#include <stddef.h>
#include <stdint.h>

#include "coop_transport.h"

// What a peer can own. Both have one owner, the room's creator, for the whole generation.
enum {
    COOP_DOMAIN_WORLD = 1,  // clock, weather, story state, fast travel
    COOP_DOMAIN_ENEMY = 2,  // which enemies exist and what they do
};

enum {
    COOP_SESSION_IDLE,      // no room
    COOP_SESSION_JOINING,   // asked for a seat; no answer yet
    COOP_SESSION_ACTIVE,    // in the room
};

// Why a session ended: one of the hub's reasons (COOP_HUB_LEFT ..; COOP_HUB_LEFT also when this game left), one of
// the transport's (COOP_TP_NO_ANSWER ..), or this.
enum {
    COOP_SESSION_OWNER_LEFT = 32,   // the creator left a room that goes on without it: its world went with it
};

typedef struct {
    uint8_t id;             // peer id, 1 to COOP_MAX_PEERS
    uint8_t station;        // the game station this member is in this generation: 1 for the creator
    uint8_t self;           // 1 for this game
    uint8_t creator;        // 1 for the room's creator
    uint32_t arrival;       // counts the members this game has seen arrive in this session, self first (1). A
                            // peer id that is given out again has another arrival number
} CoopPeer;

// What the session runs on: the five functions of a transport, the room's port, and its generation once the
// transport's JOINED was polled. NULL in coop_session_new means coop_tp_open and the rest. A test passes a transport
// that exists only in memory.
typedef struct {
    void *(*open)(void *context, const CoopTpConfig *config);
    int (*send)(void *tp, unsigned dst, unsigned kind, const void *bytes, size_t size);
    unsigned (*budget)(const void *tp, unsigned dst);
    void (*poll)(void *tp, CoopTpPoll callback, void *context);
    void (*close)(void *tp);
    unsigned (*port)(const void *tp);
    unsigned (*generation)(const void *tp);
} CoopSessionTransport;

typedef struct CoopSession CoopSession;

CoopSession *coop_session_new(const CoopSessionTransport *transport, void *transport_context);
// Leaves first, which tells the members as left and the end. Not from a callback. A coop_session_create or
// coop_session_join from that end callback answers 0: the session is going away.
void coop_session_free(CoopSession *s);

// Creates a room (this game is its creator and the owner of every domain) or joins the one at config->port. `create`
// in the config is set by the function. 1 when the transport opened: the session is JOINING, and a later
// coop_session_poll reports the start or the end. 0 when a session is already there or the transport did not open.
int coop_session_create(CoopSession *s, const CoopTpConfig *config);
int coop_session_join(CoopSession *s, const CoopTpConfig *config);

// Leaves the room; the creator's leaving ends it for everyone. Each other member is reported as left, then the end,
// before it returns (called from a callback: before the coop_session_poll around it returns). Nothing when IDLE.
void coop_session_leave(CoopSession *s);

// Once per frame: takes what the transport has, updates the roster and runs the callbacks, in the order things
// happened. It also begins the next pass of the packet budget. Nothing when called from a callback.
void coop_session_poll(CoopSession *s);

unsigned coop_session_state(const CoopSession *s);       // COOP_SESSION_IDLE, JOINING or ACTIVE
unsigned coop_session_port(const CoopSession *s);        // the room's port; from JOINING on, 0 when IDLE

// ---- the roster. Everything here answers 0 or NULL unless the session is ACTIVE.
unsigned coop_session_self(const CoopSession *s);        // this game's peer id
unsigned coop_session_creator(const CoopSession *s);
unsigned coop_session_generation(const CoopSession *s);  // 0 is also a generation: ask the state for "no session"
unsigned coop_roster_count(const CoopSession *s);        // members, this game included
unsigned coop_roster_mask(const CoopSession *s);         // bit (id - 1) for each
const CoopPeer *coop_peer(const CoopSession *s, unsigned id);           // NULL for an id that is no member
const CoopPeer *coop_peer_at_station(const CoopSession *s, unsigned station);

// The game station of peer `id` in a room created by `creator`: 1 for the creator, and 2 to COOP_MAX_PEERS for the
// other ids in rising order. 0 for an id that is no seat. Every game works it out alike from the two numbers, and it
// does not depend on who is in the room. With the creator as peer 1 it is the peer id.
unsigned coop_station_of(unsigned id, unsigned creator);

// ---- authority
// The owner's peer id: the creator. 0 unless ACTIVE. While an end is told the session is still ACTIVE, so it answers
// the creator also in the peer-left callbacks after the creator's own, when coop_peer(creator) is NULL.
unsigned coop_auth_owner(const CoopSession *s, unsigned domain);
int coop_auth_is_mine(const CoopSession *s, unsigned domain);

// ---- what the session reports. One callback of each kind; NULL takes it away.
// The session started (this game has its seat; the roster holds this game alone, and the members that were there
// before follow as joins) or ended. `reason` is 0 for a start. After an end the session is IDLE and may be started
// again, also from this callback.
typedef void (*CoopOnSession)(void *context, int started, unsigned reason);
// Another member joined or left. `peer` is valid during the callback; for a leave it is the member as it was, and
// the roster no longer has it. `reason` is 0 for a join; for a leave a COOP_HUB_ reason, 0 when the hub's notice was
// lost, or the session's end reason when the session ends: every member is reported as left before the end is.
typedef void (*CoopOnPeer)(void *context, const CoopPeer *peer, int joined, unsigned reason);
// A whole message from a member. `bytes` is valid during the callback.
typedef void (*CoopOnMessage)(void *context, const CoopPeer *from, unsigned kind, const uint8_t *bytes, size_t size,
                              int to_all);
void coop_on_session(CoopSession *s, CoopOnSession callback, void *context);
void coop_on_peer(CoopSession *s, CoopOnPeer callback, void *context);
void coop_on_message(CoopSession *s, CoopOnMessage callback, void *context);

// ---- sending, by peer id: the transport's coop_tp_send and coop_tp_budget for a session that is ACTIVE.
int coop_session_send(CoopSession *s, unsigned dst, unsigned kind, const void *bytes, size_t size);
unsigned coop_session_budget(const CoopSession *s, unsigned dst);

unsigned coop_session_last_end(const CoopSession *s);           // why the last session ended; 0 before any did
// The generation of the last session that started. 0 before any did, and 0 is also a generation.
unsigned coop_session_last_generation(const CoopSession *s);
uint64_t coop_session_refused(const CoopSession *s);            // transport events that broke its contract, ignored

#endif
