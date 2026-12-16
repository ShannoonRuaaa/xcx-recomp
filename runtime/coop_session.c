// The co-op session and roster (coop_session.h, docs/sim-online/session.md).
//
// Everything a session knows is in one struct, `now`, that is cleared when the session ends. A second session in the
// same process therefore starts from nothing, which is what a new generation needs: no peer, arrival number or
// pending end of the session before can be met again.
#include "coop_session.h"

#include <stdlib.h>
#include <string.h>

struct CoopSession {
    CoopSessionTransport transport;
    void *transport_context;
    CoopOnSession on_session;
    void *on_session_context;
    CoopOnPeer on_peer;
    void *on_peer_context;
    CoopOnMessage on_message;
    void *on_message_context;
    unsigned last_end, last_generation;
    uint64_t refused;
    int polling;                // inside the transport's poll: the transport must not be closed
    int freeing;                // inside coop_session_free: no session is started from the end it tells

    struct {                    // one session; all zero when IDLE
        void *tp;
        unsigned state, port;
        unsigned self, creator, generation;
        uint32_t arrivals;
        CoopPeer peer[COOP_MAX_PEERS];      // [id - 1]; id 0: no member
        int ending;             // the session is over as soon as the transport's poll has returned
        unsigned end_reason;
    } now;
};

static void *tp_open(void *context, const CoopTpConfig *config) {
    (void)context;
    return coop_tp_open(config);
}
static int tp_send(void *tp, unsigned dst, unsigned kind, const void *bytes, size_t size) {
    return coop_tp_send(tp, dst, kind, bytes, size);
}
static unsigned tp_budget(const void *tp, unsigned dst) { return coop_tp_budget(tp, dst); }
static void tp_poll(void *tp, CoopTpPoll callback, void *context) { coop_tp_poll(tp, callback, context); }
static void tp_close(void *tp) { coop_tp_close(tp); }
static unsigned tp_port(const void *tp) { return coop_tp_port(tp); }
static unsigned tp_generation(const void *tp) { return coop_tp_generation(tp); }

CoopSession *coop_session_new(const CoopSessionTransport *transport, void *transport_context) {
    static const CoopSessionTransport real = {tp_open,  tp_send, tp_budget, tp_poll,
                                              tp_close, tp_port, tp_generation};
    CoopSession *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->transport = transport ? *transport : real;
    s->transport_context = transport_context;
    return s;
}

void coop_session_free(CoopSession *s) {
    if (!s) return;
    s->freeing = 1;             // a session the end callback started here would lose its transport unclosed
    coop_session_leave(s);
    free(s);
}

unsigned coop_station_of(unsigned id, unsigned creator) {
    if (id < 1 || id > COOP_MAX_PEERS || creator < 1 || creator > COOP_MAX_PEERS) return 0;
    return id == creator ? 1 : id < creator ? id + 1 : id;
}

static int active(const CoopSession *s) { return s->now.state == COOP_SESSION_ACTIVE; }

static CoopPeer *seat(CoopSession *s, unsigned id) {
    return id >= 1 && id <= COOP_MAX_PEERS && s->now.peer[id - 1].id ? &s->now.peer[id - 1] : NULL;
}

static void add(CoopSession *s, unsigned id) {
    s->now.peer[id - 1] = (CoopPeer){.id = (uint8_t)id, .station = (uint8_t)coop_station_of(id, s->now.creator),
                                     .self = id == s->now.self, .creator = id == s->now.creator,
                                     .arrival = ++s->now.arrivals};
}

// The member leaves the roster first, so a callback that looks at the roster sees it as it is now.
static void remove_peer(CoopSession *s, unsigned id, unsigned reason) {
    CoopPeer was = s->now.peer[id - 1];
    memset(&s->now.peer[id - 1], 0, sizeof was);
    if (s->on_peer) s->on_peer(s->on_peer_context, &was, 0, reason);
}

// The session is over: every other member is reported as left, the transport is closed, nothing of the session is
// kept, and then the end is reported. Not inside the transport's poll.
static void finish(CoopSession *s, unsigned reason) {
    int started = active(s);
    s->now.ending = 1;          // a callback below that leaves again, or sends, finds nothing to do
    for (unsigned id = 1; started && id <= COOP_MAX_PEERS; id++)
        if (seat(s, id) && id != s->now.self) remove_peer(s, id, reason);
    void *tp = s->now.tp;
    memset(&s->now, 0, sizeof s->now);
    s->transport.close(tp);
    s->last_end = reason;
    if (s->on_session) s->on_session(s->on_session_context, 0, reason);
}

static void end_after_poll(CoopSession *s, unsigned reason) {
    if (s->now.ending) return;
    s->now.ending = 1, s->now.end_reason = reason;
}

static void event(void *context, const CoopTpEvent *e) {
    CoopSession *s = context;
    if (s->now.ending) return;      // what the transport still has belongs to a session that is over
    switch (e->type) {
    case COOP_TP_JOINED:
        if (s->now.state != COOP_SESSION_JOINING || !coop_station_of(e->peer, e->creator)) break;
        s->now.state = COOP_SESSION_ACTIVE;
        s->now.self = e->peer, s->now.creator = e->creator;
        s->now.generation = s->last_generation = s->transport.generation(s->now.tp);
        add(s, e->peer);
        if (s->on_session) s->on_session(s->on_session_context, 1, 0);
        return;
    case COOP_TP_PEER_JOINED:
        if (!active(s) || e->peer < 1 || e->peer > COOP_MAX_PEERS || seat(s, e->peer)) break;
        add(s, e->peer);
        if (s->on_peer) s->on_peer(s->on_peer_context, seat(s, e->peer), 1, 0);
        return;
    case COOP_TP_PEER_LEFT:
        if (!active(s) || !seat(s, e->peer) || e->peer == s->now.self) break;
        if (e->peer == s->now.creator) {
            // The room may go on (a hub that is not in the creator's game), but the world and the enemies were the
            // creator's: for this game the session is over. Each member is reported as left with that reason.
            end_after_poll(s, COOP_SESSION_OWNER_LEFT);
            return;
        }
        remove_peer(s, e->peer, e->reason);
        return;
    case COOP_TP_MESSAGE:
        if (!active(s) || !seat(s, e->peer) || e->peer == s->now.self) break;
        if (s->on_message)
            s->on_message(s->on_message_context, seat(s, e->peer), e->kind, e->bytes, e->size, e->to_all);
        return;
    case COOP_TP_ENDED:
        end_after_poll(s, e->reason);
        return;
    }
    s->refused++;
}

static int start(CoopSession *s, const CoopTpConfig *config, int create) {
    if (s->now.state != COOP_SESSION_IDLE || s->now.ending || s->freeing) return 0;
    CoopTpConfig c = *config;
    c.create = (uint8_t)create;
    void *tp = s->transport.open(s->transport_context, &c);
    if (!tp) return 0;
    s->now.tp = tp;
    s->now.state = COOP_SESSION_JOINING;
    s->now.port = s->transport.port(tp);
    return 1;
}

int coop_session_create(CoopSession *s, const CoopTpConfig *config) { return start(s, config, 1); }
int coop_session_join(CoopSession *s, const CoopTpConfig *config) { return start(s, config, 0); }

void coop_session_leave(CoopSession *s) {
    if (s->now.state == COOP_SESSION_IDLE || s->now.ending) return;
    if (s->polling) {
        // Called from a callback: the transport is in its poll and cannot be closed there. The members are reported
        // as left and the end is reported when that poll has returned, before coop_session_poll does.
        end_after_poll(s, COOP_HUB_LEFT);
        return;
    }
    finish(s, COOP_HUB_LEFT);
}

void coop_session_poll(CoopSession *s) {
    // `ending` outside the transport's poll: a callback of the end sequence (finish) polls. The state is still
    // ACTIVE there, and a second pass would run the end sequence again, on whatever session the end callback started.
    if (s->now.state == COOP_SESSION_IDLE || s->polling || s->now.ending) return;
    s->polling = 1;
    s->transport.poll(s->now.tp, event, s);
    s->polling = 0;
    if (s->now.ending) finish(s, s->now.end_reason);
}

unsigned coop_session_state(const CoopSession *s) { return s->now.state; }
unsigned coop_session_self(const CoopSession *s) { return active(s) ? s->now.self : 0; }
unsigned coop_session_creator(const CoopSession *s) { return active(s) ? s->now.creator : 0; }
unsigned coop_session_generation(const CoopSession *s) { return active(s) ? s->now.generation : 0; }
unsigned coop_session_port(const CoopSession *s) { return s->now.port; }

unsigned coop_roster_mask(const CoopSession *s) {
    unsigned mask = 0;
    for (unsigned id = 1; active(s) && id <= COOP_MAX_PEERS; id++)
        mask |= (unsigned)(s->now.peer[id - 1].id != 0) << (id - 1);
    return mask;
}

unsigned coop_roster_count(const CoopSession *s) {
    unsigned n = 0;
    for (unsigned mask = coop_roster_mask(s); mask; mask >>= 1) n += mask & 1;
    return n;
}

const CoopPeer *coop_peer(const CoopSession *s, unsigned id) { return active(s) ? seat((CoopSession *)s, id) : NULL; }

const CoopPeer *coop_peer_at_station(const CoopSession *s, unsigned station) {
    for (unsigned id = 1; id <= COOP_MAX_PEERS; id++) {
        const CoopPeer *p = coop_peer(s, id);
        if (p && p->station == station) return p;
    }
    return NULL;
}

unsigned coop_auth_owner(const CoopSession *s, unsigned domain) {
    return active(s) && (domain == COOP_DOMAIN_WORLD || domain == COOP_DOMAIN_ENEMY) ? s->now.creator : 0;
}

int coop_auth_is_mine(const CoopSession *s, unsigned domain) {
    unsigned owner = coop_auth_owner(s, domain);
    return owner && owner == s->now.self;
}

void coop_on_session(CoopSession *s, CoopOnSession callback, void *context) {
    s->on_session = callback, s->on_session_context = context;
}
void coop_on_peer(CoopSession *s, CoopOnPeer callback, void *context) {
    s->on_peer = callback, s->on_peer_context = context;
}
void coop_on_message(CoopSession *s, CoopOnMessage callback, void *context) {
    s->on_message = callback, s->on_message_context = context;
}

int coop_session_send(CoopSession *s, unsigned dst, unsigned kind, const void *bytes, size_t size) {
    if (!active(s) || s->now.ending || (dst && (!seat(s, dst) || dst == s->now.self))) return 0;
    return s->transport.send(s->now.tp, dst, kind, bytes, size);
}

unsigned coop_session_budget(const CoopSession *s, unsigned dst) {
    if (!active(s) || s->now.ending || !seat((CoopSession *)s, dst) || dst == s->now.self) return 0;
    return s->transport.budget(s->now.tp, dst);
}

unsigned coop_session_last_end(const CoopSession *s) { return s->last_end; }
unsigned coop_session_last_generation(const CoopSession *s) { return s->last_generation; }
uint64_t coop_session_refused(const CoopSession *s) { return s->refused; }
