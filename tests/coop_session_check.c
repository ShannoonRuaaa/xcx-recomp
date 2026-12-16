// The co-op session and roster (runtime/coop_session.c, docs/sim-online/session.md) on a transport that exists only
// in this file: a room with seats and queues and no sockets, threads or clock, so every case is told step by step.
// At the end three sessions run on the real transport's loopback backend, to show the two fit.
// tests/coop_session_test.py builds it with the platform file of the system it runs on.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/coop_session.c"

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

// ---- the fake transport. A Room is what a hub would be; an End is one game's transport.

enum { ENDS = 8, QUEUE = 64 };

typedef struct {
    CoopTpEvent e;
    uint8_t bytes[64];
} Queued;

typedef struct Room Room;
typedef struct {
    Room *room;
    int open, polling;
    unsigned id;                    // its seat; 0 while it waits
    unsigned sent[COOP_MAX_PEERS + 1];
    Queued queue[QUEUE];
    int n;
    int closes, closed_in_poll, polled_after_end, ended;
} End;

struct Room {
    End end[ENDS];
    int ends;
    unsigned creator, generation, port;
    unsigned creator_id;            // the seat the creator gets; 0: seat 1
    int refuse_open, goes_on;       // goes_on: the room outlives its creator (a hub that is not in its game)
};

static void put(End *t, CoopTpEvent e) {
    if (!t->open) return;
    // A test that queues more than the fake holds would go on with less than it meant to check: that is a failure.
    if (t->n == QUEUE || (e.type == COOP_TP_MESSAGE && e.size > sizeof t->queue[0].bytes)) {
        CHECK(0, "the fake transport holds %d events of %d bytes: event %d of %u bytes is lost", QUEUE,
              (int)sizeof t->queue[0].bytes, t->n + 1, (unsigned)e.size);
        return;
    }
    Queued *q = &t->queue[t->n++];
    q->e = e;
    if (e.type == COOP_TP_MESSAGE) memcpy(q->bytes, e.bytes, e.size);
}

static End *seated(Room *r, unsigned id) {
    for (int i = 0; i < r->ends; i++)
        if (r->end[i].open && r->end[i].id == id) return &r->end[i];
    return NULL;
}

// The room gives `t` the seat `id` and tells everyone, as a hub does.
static void admit(End *t, unsigned id) {
    Room *r = t->room;
    t->id = id;
    put(t, (CoopTpEvent){.type = COOP_TP_JOINED, .peer = (uint8_t)id, .creator = (uint8_t)r->creator});
    for (unsigned k = 1; k <= COOP_MAX_PEERS; k++) {
        End *o = seated(r, k);
        if (!o || o == t) continue;
        put(t, (CoopTpEvent){.type = COOP_TP_PEER_JOINED, .peer = (uint8_t)k, .creator = (uint8_t)r->creator});
        put(o, (CoopTpEvent){.type = COOP_TP_PEER_JOINED, .peer = (uint8_t)id, .creator = (uint8_t)r->creator});
    }
}

// The member in seat `id` is gone for `reason`. The creator's going ends the room unless it goes on.
static void gone(Room *r, unsigned id, unsigned reason) {
    End *t = seated(r, id);
    if (!t) return;
    t->id = 0;
    for (unsigned k = 1; k <= COOP_MAX_PEERS; k++) {
        End *o = seated(r, k);
        if (!o) continue;
        if (id == r->creator && !r->goes_on) {
            put(o, (CoopTpEvent){.type = COOP_TP_ENDED, .peer = (uint8_t)k, .reason = COOP_HUB_CLOSED});
            o->id = 0;
        } else {
            put(o, (CoopTpEvent){.type = COOP_TP_PEER_LEFT, .peer = (uint8_t)id, .reason = (uint8_t)reason});
        }
    }
}

// The room tells the member in seat `id` that it is over for it (lost, kicked), and the others that it left.
static void drop(Room *r, unsigned id, unsigned reason) {
    End *t = seated(r, id);
    gone(r, id, reason);
    if (t) put(t, (CoopTpEvent){.type = COOP_TP_ENDED, .peer = (uint8_t)id, .reason = (uint8_t)reason});
}

static int open_ends;                // transports open now, in every room

static void *fake_open(void *context, const CoopTpConfig *config) {
    Room *r = context;
    if (r->refuse_open || r->ends == ENDS) return NULL;
    End *t = &r->end[r->ends++];
    memset(t, 0, sizeof *t);
    t->room = r, t->open = 1;
    open_ends++;
    if (config->create) {
        r->creator = r->creator_id ? r->creator_id : 1;
        r->generation = config->generation_set ? config->generation : 0x4000;
        r->port = config->port ? config->port : 40000;
        admit(t, r->creator);
    }
    return t;
}

static int fake_send(void *tp, unsigned dst, unsigned kind, const void *bytes, size_t size) {
    End *t = tp;
    Room *r = t->room;
    if (!t->id || size > 64) return 0;
    CoopTpEvent e = {.type = COOP_TP_MESSAGE, .peer = (uint8_t)t->id, .creator = (uint8_t)r->creator,
                     .kind = (uint8_t)kind, .to_all = !dst, .bytes = bytes, .size = size};
    for (unsigned k = 1; k <= COOP_MAX_PEERS; k++) {
        End *o = seated(r, k);
        if (o && o != t && (!dst || dst == k)) put(o, e);
    }
    if (dst && kind == COOP_WIRE_CARRIER) t->sent[dst]++;
    return 1;
}

static unsigned fake_budget(const void *tp, unsigned dst) {
    const End *t = tp;
    return dst <= COOP_MAX_PEERS ? COOP_TP_BUDGET - t->sent[dst] : 0;
}

static void fake_poll(void *tp, CoopTpPoll callback, void *context) {
    End *t = tp;
    if (t->ended) t->polled_after_end++;
    memset(t->sent, 0, sizeof t->sent);
    t->polling = 1;
    for (int i = 0; i < t->n && t->open; i++) {
        Queued q = t->queue[i];
        q.e.bytes = q.bytes;
        callback(context, &q.e);
        if (q.e.type == COOP_TP_ENDED) {    // nothing follows, and the poll that reports it returns
            t->ended = 1;
            break;
        }
    }
    t->n = 0;
    t->polling = 0;
}

static void fake_close(void *tp) {
    End *t = tp;
    t->closes++;
    open_ends -= t->open;
    if (t->polling) t->closed_in_poll++;
    if (t->id) gone(t->room, t->id, COOP_HUB_LEFT);
    t->open = 0;
}

static unsigned fake_port(const void *tp) { return ((const End *)tp)->room->port; }
static unsigned fake_generation(const void *tp) { return ((const End *)tp)->room->generation; }

static const CoopSessionTransport fake = {fake_open,  fake_send, fake_budget,    fake_poll,
                                          fake_close, fake_port, fake_generation};

// The room's first waiting End takes the lowest free seat.
static void admit_next(Room *r) {
    unsigned id = 0;
    for (unsigned k = COOP_MAX_PEERS; k >= 1; k--)
        if (!seated(r, k)) id = k;
    for (int i = 0; i < r->ends; i++)
        if (r->end[i].open && !r->end[i].id && !r->end[i].ended) {
            admit(&r->end[i], id);
            return;
        }
}

// ---- a game: a session and a log of what it was told

enum { GAMES = 4, LOG = 256 };
typedef struct {
    char what;                      // 'S' started, 'E' ended, 'J' joined, 'L' left, 'M' message
    unsigned peer, station, reason, arrival, kind, size, to_all, creator;
    unsigned roster_then;           // the roster as the callback saw it
    uint8_t first;
} Told;

typedef struct {
    CoopSession *s;
    Told log[LOG];
    int n;
    int leave_on;                   // a callback of this kind leaves the session ('S', 'J', 'M', 'L'); 0: none
    int poll_on_left;               // the peer-left callback polls the session, as a frame run from game code would
    Room *restart_room;             // set: the end callback creates the next room at once, in this room
    CoopTpConfig restart_config;
    int restarted;
    int open_at_end;                // transports open when the end was told
} Game;

static Told *told(Game *g, char what) {
    Told *t = &g->log[g->n < LOG ? g->n++ : LOG - 1];
    *t = (Told){.what = what, .roster_then = coop_roster_mask(g->s)};
    return t;
}

static void on_session(void *context, int started, unsigned reason) {
    Game *g = context;
    Told *t = told(g, started ? 'S' : 'E');
    t->reason = reason, t->peer = coop_session_self(g->s);
    if (!started) g->open_at_end = open_ends;
    if (started && g->leave_on == 'S') coop_session_leave(g->s);
    if (!started && g->restart_room) {
        // The session runs on the room it was made with; the test empties that room for the next one.
        memset(g->restart_room, 0, sizeof *g->restart_room);
        g->restart_room = NULL;
        g->restarted = coop_session_create(g->s, &g->restart_config);
    }
}

static void on_peer(void *context, const CoopPeer *p, int joined, unsigned reason) {
    Game *g = context;
    Told *t = told(g, joined ? 'J' : 'L');
    t->peer = p->id, t->station = p->station, t->reason = reason, t->arrival = p->arrival, t->creator = p->creator;
    if (g->leave_on == (joined ? 'J' : 'L')) coop_session_leave(g->s);
    if (!joined && g->poll_on_left) coop_session_poll(g->s);
}

static void on_message(void *context, const CoopPeer *from, unsigned kind, const uint8_t *bytes, size_t size,
                       int to_all) {
    Game *g = context;
    Told *t = told(g, 'M');
    t->peer = from->id, t->station = from->station, t->kind = kind, t->size = (unsigned)size, t->to_all = to_all;
    t->first = size ? bytes[0] : 0;
    if (g->leave_on == 'M') coop_session_leave(g->s);
}

static Game game[GAMES];

static void new_game(Game *g, const CoopSessionTransport *transport, void *room) {
    coop_session_free(g->s);
    memset(g, 0, sizeof *g);
    g->s = coop_session_new(transport, room);
    coop_on_session(g->s, on_session, g);
    coop_on_peer(g->s, on_peer, g);
    coop_on_message(g->s, on_message, g);
}

static void free_games(void) {
    for (int i = 0; i < GAMES; i++) {
        coop_session_free(game[i].s);
        game[i].s = NULL;
    }
}

static void poll_all(void) {
    for (int round = 0; round < 3; round++)
        for (int i = 0; i < GAMES; i++)
            if (game[i].s) coop_session_poll(game[i].s);
}

// The log as a string, one word per entry: S, E<reason>, J<peer>, L<peer>.<reason>, M<peer>.
static const char *story(const Game *g) {
    static char text[4][2048];
    static int turn;
    char *out = text[turn++ & 3], *p = out;
    for (int i = 0; i < g->n; i++) {
        const Told *t = &g->log[i];
        if (t->what == 'S') p += sprintf(p, "S ");
        else if (t->what == 'E') p += sprintf(p, "E%u ", t->reason);
        else if (t->what == 'J') p += sprintf(p, "J%u ", t->peer);
        else if (t->what == 'L') p += sprintf(p, "L%u.%u ", t->peer, t->reason);
        else p += sprintf(p, "M%u ", t->peer);
    }
    if (p > out) p[-1] = 0;
    else *p = 0;
    return out;
}

#define STORY(g, want) CHECK(!strcmp(story(g), want), "told \"%s\", expected \"%s\"", story(g), want)

static const CoopTpConfig config = {.backend = COOP_TP_LOOPBACK, .capacity = 4, .port = 40000};

// A room of `n` on the fake transport: game 0 creates, the others join in order. `creator_id` 0: peer 1.
static void room_of(Room *r, int n, unsigned creator_id) {
    free_games();
    memset(r, 0, sizeof *r);
    r->creator_id = creator_id;
    for (int i = 0; i < n; i++) {
        new_game(&game[i], &fake, r);
        CHECK(i ? coop_session_join(game[i].s, &config) : coop_session_create(game[i].s, &config), "game %d opened", i);
        if (i) admit_next(r);
    }
    poll_all();
}

static void close_checks(const Room *r) {
    for (int i = 0; i < r->ends; i++) {
        CHECK(!r->end[i].closed_in_poll, "transport %d was never closed inside its poll", i);
        CHECK(r->end[i].closes <= 1, "transport %d was closed once at most", i);
        CHECK(!r->end[i].polled_after_end, "transport %d was not polled after it ended", i);
    }
}

// ---- the tests

static void test_idle(void) {
    static Room r;
    new_game(&game[0], &fake, &r);
    CoopSession *s = game[0].s;
    CHECK(coop_session_state(s) == COOP_SESSION_IDLE && !coop_roster_count(s) && !coop_roster_mask(s), "idle: empty");
    CHECK(!coop_session_self(s) && !coop_session_creator(s) && !coop_session_generation(s), "idle: no ids");
    CHECK(!coop_peer(s, 1) && !coop_peer_at_station(s, 1), "idle: no peers");
    CHECK(!coop_auth_owner(s, COOP_DOMAIN_WORLD) && !coop_auth_is_mine(s, COOP_DOMAIN_ENEMY), "idle: nobody owns");
    CHECK(!coop_session_send(s, 1, COOP_WIRE_STATE, "x", 1) && !coop_session_budget(s, 1), "idle: nothing is sent");
    coop_session_leave(s);
    coop_session_poll(s);
    CHECK(game[0].n == 0, "idle: leaving and polling tell nothing");
    r.refuse_open = 1;
    CHECK(!coop_session_create(s, &config) && coop_session_state(s) == COOP_SESSION_IDLE, "no transport, no session");
    r.refuse_open = 0;

    // Stations: 1 for the creator, the others in rising order, whoever the creator is.
    static const uint8_t want[4][4] = {{1, 2, 3, 4}, {2, 1, 3, 4}, {2, 3, 1, 4}, {2, 3, 4, 1}};
    for (unsigned creator = 1; creator <= 4; creator++) {
        unsigned seen = 0;
        for (unsigned id = 1; id <= 4; id++) {
            CHECK(coop_station_of(id, creator) == want[creator - 1][id - 1], "station of %u under %u", id, creator);
            seen |= 1u << coop_station_of(id, creator);
        }
        CHECK(seen == 0x1e, "creator %u: the four stations are 1 to 4", creator);
    }
    CHECK(!coop_station_of(0, 1) && !coop_station_of(5, 1) && !coop_station_of(1, 0) && !coop_station_of(1, 5),
          "no station outside the seats");
}

static void test_join(void) {
    // The creator alone, then two join, then a fourth joins late.
    static Room r;
    room_of(&r, 1, 0);
    CoopSession *a = game[0].s;
    STORY(&game[0], "S");
    CHECK(coop_session_state(a) == COOP_SESSION_ACTIVE && coop_roster_count(a) == 1, "a room of one is a session");
    CHECK(coop_session_self(a) == 1 && coop_session_creator(a) == 1 && coop_session_generation(a) == 0x4000,
          "the creator knows itself and the generation");
    CHECK(game[0].log[0].roster_then == 1, "at the start the roster is this game alone");
    CHECK(coop_auth_owner(a, COOP_DOMAIN_WORLD) == 1 && coop_auth_owner(a, COOP_DOMAIN_ENEMY) == 1 &&
              coop_auth_is_mine(a, COOP_DOMAIN_WORLD) && coop_auth_is_mine(a, COOP_DOMAIN_ENEMY),
          "the creator owns both");
    CHECK(!coop_auth_owner(a, 0) && !coop_auth_owner(a, 3) && !coop_auth_is_mine(a, 3), "no other domain is owned");

    for (int i = 1; i < 3; i++) {
        new_game(&game[i], &fake, &r);
        CHECK(coop_session_join(game[i].s, &config), "game %d opened", i);
        CHECK(coop_session_state(game[i].s) == COOP_SESSION_JOINING && !coop_roster_count(game[i].s) &&
                  !coop_session_self(game[i].s) && coop_session_port(game[i].s) == 40000,
              "joining: a port, no roster");
        CHECK(!coop_session_join(game[i].s, &config) && !coop_session_create(game[i].s, &config), "no second start");
        poll_all();
        CHECK(game[i].n == 0, "nothing is told while the room has not answered");
        admit_next(&r);
        poll_all();
    }
    STORY(&game[0], "S J2 J3");
    STORY(&game[1], "S J1 J3");
    STORY(&game[2], "S J1 J2");
    for (int i = 0; i < 3; i++) {
        CoopSession *s = game[i].s;
        unsigned self = (unsigned)i + 1;
        CHECK(coop_roster_count(s) == 3 && coop_roster_mask(s) == 7, "game %d: three members", i);
        CHECK(coop_session_self(s) == self && coop_session_creator(s) == 1, "game %d: self and creator", i);
        CHECK(coop_session_generation(s) == 0x4000, "game %d: the room's generation", i);
        CHECK(coop_auth_owner(s, COOP_DOMAIN_ENEMY) == 1 && coop_auth_is_mine(s, COOP_DOMAIN_WORLD) == !i,
              "game %d: the owner", i);
        for (unsigned id = 1; id <= 3; id++) {
            const CoopPeer *p = coop_peer(s, id);
            CHECK(p && p->id == id && p->station == id && p->self == (id == self) && p->creator == (id == 1),
                  "game %d: peer %u as it is", i, id);
            CHECK(coop_peer_at_station(s, id) == p, "game %d: found by station", i);
        }
        CHECK(!coop_peer(s, 4) && !coop_peer(s, 0) && !coop_peer(s, 5) && !coop_peer_at_station(s, 4), "no fourth");
        CHECK(coop_peer(s, self)->arrival == 1, "game %d: its own arrival is the first", i);
    }
    CHECK(game[2].log[1].roster_then == 5 && game[2].log[2].roster_then == 7, "a join is in the roster when told");

    // Late: the fourth finds three, and each of the three is told once.
    new_game(&game[3], &fake, &r);
    coop_session_join(game[3].s, &config);
    admit_next(&r);
    poll_all();
    STORY(&game[3], "S J1 J2 J3");
    STORY(&game[0], "S J2 J3 J4");
    for (int i = 0; i < 4; i++) CHECK(coop_roster_count(game[i].s) == 4, "game %d: four members", i);
    CHECK(game[3].log[1].creator == 1 && game[3].log[2].creator == 0, "the late joiner is told who the creator is");
    close_checks(&r);
}

static void test_messages(void) {
    static Room r;
    room_of(&r, 3, 0);
    for (int i = 0; i < 3; i++) game[i].n = 0;
    CoopSession *a = game[0].s;
    CHECK(coop_session_send(a, 2, COOP_WIRE_CARRIER, "a", 1), "to one");
    CHECK(coop_session_send(game[1].s, 0, COOP_WIRE_STATE, "bc", 2), "to all");
    CHECK(!coop_session_send(a, 1, COOP_WIRE_STATE, "x", 1), "not to itself");
    CHECK(!coop_session_send(a, 4, COOP_WIRE_STATE, "x", 1) && !coop_session_send(a, 9, COOP_WIRE_STATE, "x", 1),
          "not to a peer that is not there");
    CHECK(coop_session_budget(a, 2) == COOP_TP_BUDGET - 1 && coop_session_budget(a, 3) == COOP_TP_BUDGET,
          "the transport's budget, per member");
    CHECK(!coop_session_budget(a, 1) && !coop_session_budget(a, 4) && !coop_session_budget(a, 0),
          "no budget for itself or a peer that is not there");
    poll_all();
    STORY(&game[0], "M2");
    STORY(&game[1], "M1");
    STORY(&game[2], "M2");
    const Told *m = &game[1].log[0];
    CHECK(m->kind == COOP_WIRE_CARRIER && m->size == 1 && m->first == 'a' && !m->to_all && m->station == 1, "as sent");
    m = &game[2].log[0];
    CHECK(m->kind == COOP_WIRE_STATE && m->size == 2 && m->first == 'b' && m->to_all && m->station == 2, "to all");
    CHECK(coop_session_budget(a, 2) == COOP_TP_BUDGET, "the poll begins the next pass");
    close_checks(&r);
}

static void test_leaves(void) {
    // A member leaves by itself: it is told every other member left and the end; the others are told it left.
    static Room r;
    room_of(&r, 4, 0);
    for (int i = 0; i < 4; i++) game[i].n = 0;
    coop_session_leave(game[2].s);
    STORY(&game[2], "L1.1 L2.1 L4.1 E1");
    CHECK(game[2].open_at_end == 3, "its transport is closed before the end is told, so the port is free then");
    CHECK(coop_session_state(game[2].s) == COOP_SESSION_IDLE && !coop_roster_count(game[2].s) &&
              coop_session_last_end(game[2].s) == COOP_HUB_LEFT, "it is idle, and says why");
    CHECK(game[2].log[0].station == 1 && game[2].log[0].creator == 1 && game[2].log[2].station == 4, "as they were");
    poll_all();
    STORY(&game[0], "L3.1");
    STORY(&game[3], "L3.1");
    CHECK(game[0].log[0].roster_then == 0xb, "a leave is out of the roster when it is told");
    CHECK(coop_roster_mask(game[0].s) == 0xb && !coop_peer(game[0].s, 3), "the others' roster is without it");
    CHECK(!coop_session_send(game[0].s, 3, COOP_WIRE_STATE, "x", 1) && !coop_session_budget(game[0].s, 3),
          "and nothing goes to it");

    // The seat is given out again: the same peer id and station, another arrival number.
    unsigned before = game[0].log[0].arrival;
    coop_session_join(game[2].s, &config);
    admit_next(&r);
    poll_all();
    STORY(&game[0], "L3.1 J3");
    CHECK(before == 3 && game[0].log[1].station == 3 && game[0].log[1].arrival == 5, "another arrival in the seat");
    CHECK(coop_peer(game[2].s, 3)->arrival == 1, "and for the one that rejoined everything starts again");

    // A member is lost: the hub tells it and the others, each with the reason.
    for (int i = 0; i < 4; i++) game[i].n = 0;
    drop(&r, 2, COOP_HUB_LOST);
    poll_all();
    STORY(&game[1], "L1.2 L3.2 L4.2 E2");
    STORY(&game[0], "L2.2");
    CHECK(coop_session_last_end(game[1].s) == COOP_HUB_LOST && !coop_session_state(game[1].s), "lost");
    // Kicked, and a leave whose notice was lost (reason 0).
    drop(&r, 4, COOP_HUB_KICKED);
    gone(&r, 3, 0);
    poll_all();
    STORY(&game[3], "L2.2 L1.3 L3.3 E3");
    STORY(&game[0], "L2.2 L4.3 L3.0");
    CHECK(coop_roster_count(game[0].s) == 1 && coop_session_state(game[0].s) == COOP_SESSION_ACTIVE,
          "the creator alone is still a session");
    close_checks(&r);
}

static void test_creator_leaves(void) {
    // The hub is in the creator's game: its leaving ends the room, and every member's session, with the reason.
    static Room r;
    room_of(&r, 4, 0);
    for (int i = 0; i < 4; i++) game[i].n = 0;
    coop_session_send(game[0].s, 2, COOP_WIRE_STATE, "z", 1);
    coop_session_leave(game[0].s);
    STORY(&game[0], "L2.1 L3.1 L4.1 E1");
    poll_all();
    STORY(&game[1], "M1 L1.4 L3.4 L4.4 E4");
    STORY(&game[2], "L1.4 L2.4 L4.4 E4");
    for (int i = 0; i < 4; i++) {
        CoopSession *s = game[i].s;
        CHECK(coop_session_state(s) == COOP_SESSION_IDLE && !coop_roster_count(s) && !coop_auth_owner(s, 1) &&
                  !coop_session_self(s) && !coop_session_generation(s) && !coop_session_port(s),
              "game %d: idle, nothing kept", i);
        CHECK(coop_session_last_end(s) == (i ? COOP_HUB_CLOSED : COOP_HUB_LEFT), "game %d: why", i);
        CHECK(coop_session_last_generation(s) == 0x4000, "game %d: the generation that ended", i);
    }
    int n = game[1].n;
    poll_all();
    CHECK(game[1].n == n, "nothing more is told");
    close_checks(&r);

    // The room goes on without its creator (a hub that is not in its game): the members end their sessions
    // themselves, since the world was the creator's, and say so.
    room_of(&r, 3, 0);
    r.goes_on = 1;
    for (int i = 0; i < 3; i++) game[i].n = 0;
    gone(&r, 1, COOP_HUB_LOST);
    coop_session_send(game[1].s, 3, COOP_WIRE_STATE, "late", 4);    // behind the creator's leaving in game 2's queue
    coop_session_poll(game[2].s);
    STORY(&game[2], "L1.32 L2.32 E32");
    coop_session_poll(game[1].s);
    STORY(&game[1], "L1.32 L3.32 E32");
    CHECK(coop_session_last_end(game[2].s) == COOP_SESSION_OWNER_LEFT, "the reason is: the owner left");
    CHECK(r.end[1].closes == 1 && r.end[2].closes == 1, "each closed its transport, which tells the room");
    close_checks(&r);
}

static void test_join_fails(void) {
    // A join that is refused: the end is the only thing told, and the session can be started again.
    static Room r;
    room_of(&r, 1, 0);
    new_game(&game[1], &fake, &r);
    coop_session_join(game[1].s, &config);
    put(&r.end[1], (CoopTpEvent){.type = COOP_TP_ENDED, .reason = COOP_TP_FULL});
    poll_all();
    STORY(&game[1], "E17");
    CHECK(coop_session_state(game[1].s) == COOP_SESSION_IDLE && coop_session_last_end(game[1].s) == COOP_TP_FULL &&
              !coop_session_last_generation(game[1].s), "full: idle, and no generation was ever known");
    CHECK(coop_session_join(game[1].s, &config), "and joins again");
    admit_next(&r);
    poll_all();
    STORY(&game[1], "E17 S J1");
    // Leaving while still joining.
    new_game(&game[2], &fake, &r);
    coop_session_join(game[2].s, &config);
    coop_session_leave(game[2].s);
    STORY(&game[2], "E1");
    CHECK(r.end[3].closes == 1, "its transport is closed");
    close_checks(&r);
}

static void test_callbacks_that_leave(void) {
    // A callback leaves the session: the rest of that poll is not told, the transport is closed after its poll, and
    // the members are reported as left before the end is.
    static const struct {
        int on;
        const char *want;
    } cases[] = {{'S', "S E1"},
                 {'J', "S J1 L1.1 E1"},
                 {'M', "S J1 J2 M1 L1.1 L2.1 E1"},
                 {'L', "S J1 J2 M1 M1 L2.1 L1.1 E1"}};
    for (unsigned c = 0; c < 4; c++) {
        static Room r;
        room_of(&r, 2, 0);
        new_game(&game[2], &fake, &r);
        game[2].leave_on = cases[c].on;
        coop_session_join(game[2].s, &config);
        admit_next(&r);
        coop_session_poll(game[0].s);       // the creator knows the third member before it sends to it
        coop_session_send(game[0].s, 3, COOP_WIRE_STATE, "m", 1);
        coop_session_send(game[0].s, 3, COOP_WIRE_STATE, "n", 1);
        gone(&r, 2, COOP_HUB_LEFT);
        coop_session_send(game[0].s, 3, COOP_WIRE_STATE, "o", 1);
        coop_session_poll(game[2].s);
        STORY(&game[2], cases[c].want);
        CHECK(coop_session_state(game[2].s) == COOP_SESSION_IDLE, "case %c: idle when the poll returns", cases[c].on);
        CHECK(r.end[2].closes == 1, "case %c: closed", cases[c].on);
        close_checks(&r);
        poll_all();
        CHECK(coop_roster_mask(game[0].s) == 1, "case %c: the creator saw both go", cases[c].on);
    }
}

static void test_callbacks_that_poll(void) {
    // A peer-left callback polls the session while the end is being told (the adapter removes a remote player there,
    // which runs game code, and a frame from it is easy to reach). The poll does nothing: one end with its reason,
    // one close, no poll of a transport that ended.
    static Room r;
    // The room ends under the game (ENDED from the transport).
    room_of(&r, 3, 0);
    game[1].n = 0, game[1].poll_on_left = 1;
    coop_session_leave(game[0].s);
    coop_session_poll(game[1].s);
    STORY(&game[1], "L1.4 L3.4 E4");
    CHECK(coop_session_state(game[1].s) == COOP_SESSION_IDLE && coop_session_last_end(game[1].s) == COOP_HUB_CLOSED,
          "polled from a leave, room closed: idle, with the reason");
    CHECK(r.end[1].closes == 1, "polled from a leave, room closed: closed once");
    close_checks(&r);

    // The game leaves by itself, outside a poll.
    room_of(&r, 3, 0);
    game[1].n = 0, game[1].poll_on_left = 1;
    coop_session_leave(game[1].s);
    STORY(&game[1], "L1.1 L3.1 E1");
    CHECK(coop_session_last_end(game[1].s) == COOP_HUB_LEFT, "polled from a leave, own leave: the reason is LEFT");
    CHECK(r.end[1].closes == 1, "polled from a leave, own leave: closed once");
    close_checks(&r);

    // A member is lost while the others go on: that leave is told inside a poll, where a second poll does nothing.
    room_of(&r, 3, 0);
    game[0].n = 0, game[0].poll_on_left = 1;
    drop(&r, 2, COOP_HUB_LOST);
    coop_session_send(game[2].s, 1, COOP_WIRE_STATE, "after", 5);
    coop_session_poll(game[0].s);
    STORY(&game[0], "L2.2 M3");
    close_checks(&r);

    // The end callback creates the next session, and the peer-left callbacks before it polled: the new session
    // stands when the poll returns, and its transport was not closed.
    static Room r2;
    CoopTpConfig c = config;
    c.generation_set = 1, c.generation = 0x4001;
    room_of(&r2, 3, 0);
    game[1].n = 0, game[1].poll_on_left = 1;
    game[1].restart_room = &r2, game[1].restart_config = c;
    coop_session_leave(game[0].s);
    coop_session_poll(game[1].s);
    CHECK(game[1].restarted && coop_session_state(game[1].s) == COOP_SESSION_JOINING,
          "polled from a leave, then restarted: the new session is joining");
    CHECK(r2.ends == 1 && r2.end[0].open && !r2.end[0].closes, "and its transport is open");
    coop_session_poll(game[1].s);
    STORY(&game[1], "L1.4 L3.4 E4 S");
    CHECK(coop_session_generation(game[1].s) == 0x4001, "in the generation asked for");
    // Games 0 and 2 point into the emptied room: they are idle and are only freed.

    // coop_session_free leaves first and tells the end; a callback cannot start the next session from that end, so
    // no transport is left open behind the freed session.
    static Room r3, r4;
    room_of(&r3, 2, 0);
    int open_then = open_ends;
    game[1].n = 0;
    game[1].restart_room = &r4, game[1].restart_config = c;
    coop_session_free(game[1].s);
    game[1].s = NULL;
    CHECK(game[1].n == 2 && game[1].log[0].what == 'L' && game[1].log[1].what == 'E' &&
              game[1].log[1].reason == COOP_HUB_LEFT, "a free tells the member left and the end");
    CHECK(!game[1].restarted && !r4.ends && open_ends == open_then - 1, "and no session starts from that end");
    close_checks(&r3);
}

static void test_generations(void) {
    // A room ends and the next one is made in the same processes, by another game, under the next generation. Nothing
    // of the first session is met in the second.
    static Room r, r3;
    room_of(&r, 3, 0);
    coop_session_leave(game[1].s);
    coop_session_join(game[1].s, &config);
    admit_next(&r);             // arrivals beyond 3 in the first session
    poll_all();
    coop_session_leave(game[0].s);
    poll_all();
    unsigned next = coop_session_last_generation(game[2].s) + 1;
    CHECK(next == 0x4001, "every game knows the generation that ended");

    // The sessions are the same objects as before; only the room they run on is new.
    CoopTpConfig c = config;
    c.generation_set = 1, c.generation = (uint16_t)next;
    memset(&r, 0, sizeof r);
    for (int i = 0; i < 3; i++) game[i].n = 0;
    CHECK(coop_session_create(game[2].s, &c), "the third game creates the next room");
    CHECK(coop_session_join(game[0].s, &c) && coop_session_join(game[1].s, &c), "the others join it");
    admit_next(&r);
    admit_next(&r);
    poll_all();
    STORY(&game[2], "S J2 J3");
    STORY(&game[0], "S J1 J3");
    for (int i = 0; i < 3; i++) {
        CoopSession *s = game[i].s;
        CHECK(coop_session_generation(s) == 0x4001 && coop_session_creator(s) == 1, "game %d: the next generation", i);
        CHECK(coop_auth_is_mine(s, COOP_DOMAIN_WORLD) == (i == 2), "game %d: the new creator owns", i);
        CHECK(coop_peer(s, coop_session_self(s))->arrival == 1 && coop_roster_count(s) == 3, "game %d: anew", i);
        CHECK(game[i].log[1].arrival == 2 && game[i].log[2].arrival == 3, "game %d: arrivals start again", i);
    }
    CHECK(coop_session_self(game[2].s) == 1 && coop_session_self(game[0].s) == 2, "ids are the new room's");
    close_checks(&r);

    // The same from inside the end callback: a game that creates the next room the moment it is told the old one
    // ended, in the same poll.
    room_of(&r3, 3, 0);
    game[1].restart_room = &r3;
    game[1].restart_config = c;
    game[1].restart_config.generation = 0x4002;
    game[1].n = 0;
    coop_session_leave(game[0].s);
    coop_session_poll(game[1].s);
    CHECK(game[1].restarted, "a new session was created from the end callback");
    CHECK(coop_session_state(game[1].s) == COOP_SESSION_JOINING, "and is joining when the poll returns");
    coop_session_poll(game[1].s);
    STORY(&game[1], "L1.4 L3.4 E4 S");
    CHECK(coop_session_generation(game[1].s) == 0x4002 && coop_roster_count(game[1].s) == 1 &&
              coop_auth_is_mine(game[1].s, COOP_DOMAIN_ENEMY), "it is the creator of generation 0x4002, alone");
    // Games 0 and 2 still point into the emptied room: they are idle and are only freed.
}

static void test_other_creator(void) {
    // A room whose creator is not peer 1 (a room that re-created itself on a hub that outlived its creator): the
    // creator is station 1 on every game, and the others take 2 to 4 in the order of their ids.
    static Room r;
    room_of(&r, 1, 3);
    for (int i = 1; i < 4; i++) {
        new_game(&game[i], &fake, &r);
        coop_session_join(game[i].s, &config);
        admit_next(&r);
    }
    poll_all();
    static const uint8_t station[5] = {0, 2, 3, 1, 4};
    for (int i = 0; i < 4; i++) {
        CoopSession *s = game[i].s;
        CHECK(coop_session_creator(s) == 3 && coop_auth_owner(s, COOP_DOMAIN_WORLD) == 3, "game %d: creator 3", i);
        CHECK(coop_auth_is_mine(s, COOP_DOMAIN_ENEMY) == (coop_session_self(s) == 3), "game %d: only it owns", i);
        for (unsigned id = 1; id <= 4; id++) {
            CHECK(coop_peer(s, id) && coop_peer(s, id)->station == station[id], "game %d: station of %u", i, id);
            CHECK(coop_peer_at_station(s, station[id]) == coop_peer(s, id), "game %d: and back", i);
        }
    }
    CHECK(coop_session_self(game[0].s) == 3 && coop_peer(game[0].s, 3)->station == 1, "the creator is station 1");
    close_checks(&r);
}

static void test_contract(void) {
    // Events a transport never sends are counted and change nothing.
    static Room r, r2;
    room_of(&r, 3, 0);
    End *t = &r.end[1];
    game[1].n = 0;
    put(t, (CoopTpEvent){.type = COOP_TP_JOINED, .peer = 4, .creator = 1});         // a second JOINED
    put(t, (CoopTpEvent){.type = COOP_TP_PEER_JOINED, .peer = 3});                  // already there
    put(t, (CoopTpEvent){.type = COOP_TP_PEER_JOINED, .peer = 2});                  // itself
    put(t, (CoopTpEvent){.type = COOP_TP_PEER_JOINED, .peer = 5});                  // no seat
    put(t, (CoopTpEvent){.type = COOP_TP_PEER_JOINED, .peer = 0});
    put(t, (CoopTpEvent){.type = COOP_TP_PEER_LEFT, .peer = 4});                    // not there
    put(t, (CoopTpEvent){.type = COOP_TP_PEER_LEFT, .peer = 2});                    // itself
    put(t, (CoopTpEvent){.type = COOP_TP_MESSAGE, .peer = 4, .bytes = (const uint8_t *)"x", .size = 1});
    put(t, (CoopTpEvent){.type = COOP_TP_MESSAGE, .peer = 2, .bytes = (const uint8_t *)"x", .size = 1});
    put(t, (CoopTpEvent){.type = 99});
    poll_all();
    CHECK(game[1].n == 0 && coop_session_refused(game[1].s) == 10, "ten refused, nothing told (%d told, %u refused)",
          game[1].n, (unsigned)coop_session_refused(game[1].s));
    CHECK(coop_roster_mask(game[1].s) == 7 && coop_session_self(game[1].s) == 2 &&
              coop_session_creator(game[1].s) == 1, "and the roster is as it was");
    // A JOINED that names no seat leaves the session joining.
    new_game(&game[3], &fake, &r);
    coop_session_join(game[3].s, &config);
    put(&r.end[3], (CoopTpEvent){.type = COOP_TP_JOINED, .peer = 4, .creator = 0});
    put(&r.end[3], (CoopTpEvent){.type = COOP_TP_PEER_JOINED, .peer = 1});
    poll_all();
    CHECK(coop_session_state(game[3].s) == COOP_SESSION_JOINING && coop_session_refused(game[3].s) == 2 &&
              !game[3].n, "a JOINED without a creator is refused, and so is what follows");

    // No callbacks set: everything still works.
    room_of(&r2, 2, 0);
    coop_on_session(game[1].s, NULL, NULL);
    coop_on_peer(game[1].s, NULL, NULL);
    coop_on_message(game[1].s, NULL, NULL);
    game[1].n = 0;
    coop_session_send(game[0].s, 2, COOP_WIRE_STATE, "x", 1);
    coop_session_leave(game[0].s);
    poll_all();
    CHECK(game[1].n == 0 && coop_session_state(game[1].s) == COOP_SESSION_IDLE, "a session without callbacks ends");
    coop_session_free(NULL);
}

// ---- the same layer on the real transport

#include "platform/platform.h"
#ifndef _WIN32
#include <stdbool.h>
bool SDL_SetClipboardText(const char *text) { (void)text; return true; }   // the one SDL call linux.c makes
#endif
void rt_mods_shutdown(void) {}      // the rest of the game's one call into the platform file's exit path

static int wait_for(int (*done)(void)) {
    for (uint64_t t0 = plat_now_ms(); plat_now_ms() - t0 < 15000; plat_sleep_ms(2)) {
        poll_all();
        if (done()) return 1;
    }
    return 0;
}
static int three(void) {
    return coop_roster_count(game[0].s) == 3 && coop_roster_count(game[1].s) == 3 && coop_roster_count(game[2].s) == 3;
}
static int last_is_message(const Game *g) { return g->n && g->log[g->n - 1].what == 'M'; }
static int heard(void) { return last_is_message(&game[0]) && last_is_message(&game[2]); }
static int all_idle(void) {
    return !coop_session_state(game[0].s) && !coop_session_state(game[1].s) && !coop_session_state(game[2].s);
}
static int two_left(void) { return coop_roster_count(game[0].s) == 2 && coop_roster_count(game[2].s) == 2; }

// The same layer on the real transport: sockets on 127.0.0.1, the hub in the creator's game.
static void test_real(void) {
    CoopTpConfig c = {.backend = COOP_TP_LOOPBACK, .capacity = 4, .alive_ms = 100, .loss_ms = 2000, .hold_ms = 200};
    free_games();
    for (int i = 0; i < 3; i++) new_game(&game[i], NULL, NULL);
    for (int round = 0; round < 2; round++) {
        // Round 0: game 0 creates. Round 1: game 2 creates the next generation on the same port.
        int creator = round ? 2 : 0;
        for (int i = 0; i < 3; i++) game[i].n = 0;
        CHECK(coop_session_create(game[creator].s, &c), "round %d: created", round);
        c.port = (uint16_t)coop_session_port(game[creator].s);
        CHECK(c.port, "round %d: the room has a port", round);
        for (int i = 0; i < 3; i++)
            if (i != creator) CHECK(coop_session_join(game[i].s, &c), "round %d: game %d joins", round, i);
        CHECK(wait_for(three), "round %d: three members on every game", round);
        unsigned gen = coop_session_generation(game[0].s);
        for (int i = 0; i < 3; i++) {
            CoopSession *s = game[i].s;
            CHECK(coop_session_creator(s) == 1 && coop_session_generation(s) == gen && coop_roster_mask(s) == 7,
                  "round %d, game %d: creator, generation, roster", round, i);
            CHECK(coop_auth_is_mine(s, COOP_DOMAIN_WORLD) == (i == creator), "round %d, game %d: owner", round, i);
            CHECK(coop_peer(s, coop_session_self(s))->station == coop_session_self(s), "round %d: stations", round);
        }
        if (round) CHECK(gen == c.generation, "round 1: the generation asked for");
        unsigned a = coop_session_self(game[0].s), b = coop_session_self(game[2].s);
        CHECK(coop_session_send(game[0].s, b, COOP_WIRE_CARRIER, "abc", 3) &&
                  coop_session_send(game[2].s, a, COOP_WIRE_STATE, "de", 2), "round %d: sent both ways", round);
        CHECK(wait_for(heard), "round %d: and heard", round);
        const Told *m = &game[2].log[game[2].n - 1];
        CHECK(m->peer == a && m->size == 3 && m->first == 'a', "round %d: from whom, and what", round);
        if (!round) {
            // A member leaves and the others go on; then it joins again once the hub lets the seat go.
            coop_session_leave(game[1].s);
            CHECK(wait_for(two_left), "the others see the member go");
            plat_sleep_ms(400);
            CHECK(coop_session_join(game[1].s, &c), "it asks again");
            CHECK(wait_for(three), "and is a member again");
        }
        coop_session_leave(game[creator].s);
        CHECK(wait_for(all_idle), "round %d: the creator left and every session ended", round);
        for (int i = 0; i < 3; i++)
            CHECK(coop_session_last_end(game[i].s) == (i == creator ? COOP_HUB_LEFT : COOP_HUB_CLOSED),
                  "round %d, game %d: with the reason (%u)", round, i, coop_session_last_end(game[i].s));
        CHECK(coop_session_last_generation(game[1].s) == gen, "round %d: the generation is remembered", round);
        c.generation_set = 1, c.generation = (uint16_t)(gen + 1);
    }
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    test_idle();
    test_join();
    test_messages();
    test_leaves();
    test_creator_leaves();
    test_join_fails();
    test_callbacks_that_leave();
    test_callbacks_that_poll();
    test_generations();
    test_other_creator();
    test_contract();
    test_real();
    free_games();
    printf("coop_session_check: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
