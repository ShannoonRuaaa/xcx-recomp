// The co-op transport (runtime/coop_transport.c, docs/sim-online/transport.md) on the backend its argument names,
// `loopback` or `dtls`: real sockets on 127.0.0.1 and real threads, four games in one process.
// tests/coop_transport_test.py builds and runs it with the platform file of the system it runs on.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "coop_transport.h"
#include "platform/platform.h"

// the rest of the game's one call into the platform file's exit path
void rt_mods_shutdown(void) {}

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

// A crash names the step that ran and where it happened, as offsets in the check's executable that
// tests/coop_transport_test.py turns into functions and lines when it finds a symbolizer.
static const char *step = "start";
static void crashed(const PlatCrash *c) {
    printf("CRASH in %s: %s (0x%08x)", step, c->what, c->code);
    if (c->access >= 0) printf(", %s at 0x%llx", c->access == 1 ? "write" : c->access == 8 ? "execute" : "read",
                               (unsigned long long)c->addr);
    printf("\n  at %s+0x%llx\n", c->module ? (*c->module ? c->module : "?") : "exe", (unsigned long long)c->offset);
    for (int i = 0; i < c->nframes; i++)
        printf("  from %s+0x%llx\n", c->frame_module[i] ? (*c->frame_module[i] ? c->frame_module[i] : "?") : "exe",
               (unsigned long long)c->frame_offset[i]);
    fflush(stdout);
    plat_exit(3);
}

enum { GAMES = 4, LOG = 8192, WAIT = 15000 };

typedef struct {
    uint8_t type, peer, creator, reason, kind, to_all, capacity;
    uint32_t size, sum;
} Seen;

typedef struct {
    CoopTp *tp;
    Seen log[LOG];
    int n;
} Game;

// A message's bytes are a function of its tag and its size, so a receiver checks every byte. The tag is in the first
// two bytes (a one-byte message has tags below 256).
static uint8_t byte_of(uint32_t tag, uint32_t i) {
    return i == 0 ? (uint8_t)tag : i == 1 ? (uint8_t)(tag >> 8) : (uint8_t)(tag * 31u + i * 7u + (i >> 8));
}

static uint8_t scratch[COOP_WIRE_MESSAGE_MAX + 1];

static const uint8_t *message(uint32_t tag, size_t size) {
    for (size_t i = 0; i < size; i++) scratch[i] = byte_of(tag, (uint32_t)i);
    return scratch;
}

// The tag a message was made with, or 0xffffffff when a byte of it is not what that tag gives.
static uint32_t tag_of(const uint8_t *bytes, size_t size) {
    uint32_t tag = (size > 0 ? bytes[0] : 0) | (size > 1 ? bytes[1] << 8 : 0);
    for (size_t i = 0; i < size; i++)
        if (bytes[i] != byte_of(tag, (uint32_t)i)) return 0xffffffffu;
    return tag;
}

static void seen(void *context, const CoopTpEvent *e) {
    Game *g = context;
    if (g->n == LOG) return;
    Seen *s = &g->log[g->n++];
    *s = (Seen){e->type, e->peer, e->creator, e->reason, e->kind, e->to_all, e->capacity, (uint32_t)e->size, 0};
    if (e->type == COOP_TP_MESSAGE) s->sum = tag_of(e->bytes, e->size);
}

static void poll(Game *g) {
    if (g->tp) coop_tp_poll(g->tp, seen, g);
}

static int count(const Game *g, unsigned type, unsigned peer) {
    int n = 0;
    for (int i = 0; i < g->n; i++) n += g->log[i].type == type && (!peer || g->log[i].peer == peer);
    return n;
}

static const Seen *last(const Game *g, unsigned type) {
    for (int i = g->n - 1; i >= 0; i--)
        if (g->log[i].type == type) return &g->log[i];
    return NULL;
}

// Messages with this tag that g has seen.
static int tagged(const Game *g, uint32_t tag) {
    int n = 0;
    for (int i = 0; i < g->n; i++) n += g->log[i].type == COOP_TP_MESSAGE && g->log[i].sum == tag;
    return n;
}

// Polls every game until done() says so. 0 when it never did.
static Game games[GAMES + 2];
static void fake_pump(void);
static void relay_pump(void);
static int until(int (*done)(void)) {
    uint64_t t0 = plat_now_ms();
    for (;;) {
        fake_pump(), relay_pump();
        for (int i = 0; i < GAMES + 2; i++) poll(&games[i]);
        if (done()) return 1;
        if (plat_now_ms() - t0 > WAIT) return 0;
        plat_sleep_ms(2);
    }
}

static void quiet(uint32_t ms) {
    uint64_t t0 = plat_now_ms();
    while (plat_now_ms() - t0 < ms) {
        fake_pump(), relay_pump();
        for (int i = 0; i < GAMES + 2; i++) poll(&games[i]);
        plat_sleep_ms(2);
    }
}

static unsigned port, backend = COOP_TP_LOOPBACK;
static const char secret[] = "7Q2M9XKD";
#define ROOM .backend = (uint8_t)backend, .ip4 = PLAT_UDP_LOCALHOST, .secret = secret, .secret_size = sizeof secret - 1

static CoopTp *join_room(void) {
    return coop_tp_open(&(CoopTpConfig){ROOM, .port = (uint16_t)port, .alive_ms = 100,
                                        .loss_ms = 1500});
}

static int all_joined(void) {
    for (int i = 0; i < GAMES; i++)
        if (coop_tp_roster(games[i].tp) != 0xf) return 0;
    return 1;
}

static uint32_t want_tag;
static int want_game, want_count;
static int got_tag(void) { return tagged(&games[want_game], want_tag) >= want_count; }
static int wait_tag(int game, uint32_t tag, int n) {
    want_game = game, want_tag = tag, want_count = n;
    return until(got_tag);
}

static unsigned want_type, want_peer;
static int got_event(void) { return count(&games[want_game], want_type, want_peer) >= want_count; }
static int wait_event(int game, unsigned type, unsigned peer, int n) {
    want_game = game, want_type = type, want_peer = peer, want_count = n;
    return until(got_event);
}

// ---- a member that is no transport: a bare socket, to say what a transport never says

typedef struct {
    PlatUdp *socket;
    unsigned self;
    uint16_t generation;
    uint64_t token;
} Bare;

static void put64(uint8_t *p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static uint64_t get64(const uint8_t *p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)p[i] << (8 * i);
    return v;
}

static void bare_send(Bare *b, CoopWireHeader h, const uint8_t *body, size_t size) {
    static uint8_t out[COOP_WIRE_HEADER + COOP_WIRE_MESSAGE_MAX];
    h.version = COOP_WIRE_VERSION;
    if (!h.parts) h.parts = 1;
    coop_wire_put(&h, out);
    memcpy(out + COOP_WIRE_HEADER, body, size);
    plat_udp_send(b->socket, plat_udp_address(PLAT_UDP_LOCALHOST, (uint16_t)port), out, COOP_WIRE_HEADER + size);
}

static int bare_join(Bare *b) {
    uint8_t hello[COOP_HUB_HELLO_SIZE] = {COOP_HUB_HELLO}, in[256];
    uint64_t from, t0 = plat_now_ms();
    b->socket = plat_udp_open(PLAT_UDP_LOCALHOST, 0, 0);
    if (!b->socket) return 0;
    put64(hello + COOP_HUB_HELLO_NONCE, 0x1234567890abcdefull);
    while (plat_now_ms() - t0 < WAIT) {
        bare_send(b, (CoopWireHeader){.kind = COOP_WIRE_CONTROL}, hello, sizeof hello);
        int n = plat_udp_recv(b->socket, &from, in, sizeof in, 100);
        CoopWireHeader h;
        const uint8_t *body;
        size_t size;
        if (n > 0 && coop_wire_get(in, (size_t)n, &h, &body, &size) && h.kind == COOP_WIRE_CONTROL &&
            size == COOP_HUB_WELCOME_SIZE && body[0] == COOP_HUB_WELCOME) {
            b->self = body[COOP_HUB_WELCOME_PEER], b->generation = h.generation;
            b->token = get64(body + COOP_HUB_WELCOME_TOKEN);
            return 1;
        }
    }
    return 0;
}

static void bare_alive(Bare *b) {
    uint8_t alive[COOP_HUB_ALIVE_SIZE] = {COOP_HUB_ALIVE};
    put64(alive + 1, b->token);
    bare_send(b, (CoopWireHeader){.kind = COOP_WIRE_CONTROL, .src = (uint8_t)b->self, .generation = b->generation},
              alive, sizeof alive);
}

// ---- a hub that is no hub: a bare socket the joiner's `port` points at. It says what a hub never says, falls
// silent, answers CHALLENGE and skips a notice, so that the transport's own checks are tested and not the hub's.

enum { FAKE_SILENT, FAKE_ANSWERS, FAKE_JUNK, FAKE_NOT_MEMBER, FAKE_CHALLENGES };

static struct {
    PlatUdp *socket;
    unsigned port;
    int mode;                   // what it does with a HELLO or an ALIVE: FAKE_ ..
    uint16_t generation;
    uint64_t member;            // where the last HELLO came from
    uint64_t nonce, cookie;     // of the last HELLO
    uint8_t roster, seatings[COOP_MAX_PEERS];   // what FAKE_ANSWERS answers an ALIVE with
    unsigned self;              // the peer id it gave
    uint32_t sequence;
    int hellos, alives, ends;
} fake;

static void fake_send(CoopWireHeader h, const uint8_t *body, size_t size) {
    static uint8_t out[COOP_WIRE_HEADER + COOP_WIRE_MESSAGE_MAX];
    h.version = COOP_WIRE_VERSION;
    if (!h.parts) h.parts = 1;
    coop_wire_put(&h, out);
    memcpy(out + COOP_WIRE_HEADER, body, size);
    plat_udp_send(fake.socket, fake.member, out, COOP_WIRE_HEADER + size);
}

static void fake_say(unsigned dst, uint16_t generation, const uint8_t *body, size_t size) {
    fake_send((CoopWireHeader){.kind = COOP_WIRE_CONTROL, .dst = (uint8_t)dst, .generation = generation,
                               .sequence = fake.sequence++}, body, size);
}

static void fake_challenge(uint64_t cookie) {
    uint8_t body[COOP_HUB_CHALLENGE_SIZE] = {COOP_HUB_CHALLENGE};
    put64(body + COOP_HUB_CHALLENGE_NONCE, fake.nonce);
    put64(body + COOP_HUB_CHALLENGE_COOKIE, cookie);
    fake_say(0, fake.generation, body, sizeof body);
}

static void fake_welcome(unsigned peer, unsigned creator, unsigned roster) {
    uint8_t body[COOP_HUB_WELCOME_SIZE] = {COOP_HUB_WELCOME, (uint8_t)peer, (uint8_t)creator, 4, (uint8_t)roster};
    put64(body + COOP_HUB_WELCOME_TOKEN, 0x7071727374757677ull);
    put64(body + COOP_HUB_WELCOME_NONCE, fake.nonce);
    memcpy(body + COOP_HUB_WELCOME_SEATINGS, fake.seatings, COOP_MAX_PEERS);
    fake_say(peer, fake.generation, body, sizeof body);
}

static void fake_alive(uint16_t generation) {
    uint8_t body[COOP_HUB_ALIVE_ANSWER_SIZE] = {COOP_HUB_ALIVE, 1, fake.roster, 0};
    memcpy(body + COOP_HUB_ALIVE_SEATINGS, fake.seatings, COOP_MAX_PEERS);
    fake_say(fake.self, generation, body, sizeof body);
}

static void fake_end(unsigned dst, uint16_t generation, unsigned reason) {
    fake_say(dst, generation, (uint8_t[]){COOP_HUB_END, (uint8_t)reason}, COOP_HUB_ENDED_SIZE);
}

// Reads what the joiner said, without waiting, and answers as the mode has it.
static void fake_pump(void) {
    uint8_t in[COOP_TP_DATAGRAM];
    uint64_t from;
    CoopWireHeader h;
    const uint8_t *body;
    size_t size;
    for (int n; fake.socket && (n = plat_udp_recv(fake.socket, &from, in, sizeof in, 0)) > 0;) {
        if (!coop_wire_get(in, (size_t)n, &h, &body, &size) || h.kind != COOP_WIRE_CONTROL || !size) continue;
        if (body[0] == COOP_HUB_HELLO && size == COOP_HUB_HELLO_SIZE) {
            fake.member = from, fake.hellos++;
            fake.nonce = get64(body + COOP_HUB_HELLO_NONCE), fake.cookie = get64(body + COOP_HUB_HELLO_COOKIE);
            if (fake.mode == FAKE_CHALLENGES) fake_challenge(fake.cookie + 1);
        } else if (body[0] == COOP_HUB_ALIVE && size == COOP_HUB_ALIVE_SIZE) {
            fake.alives++;
            if (fake.mode == FAKE_ANSWERS) fake_alive(fake.generation);
            if (fake.mode == FAKE_NOT_MEMBER) fake_end(0, (uint16_t)(fake.generation + 1), COOP_HUB_NOT_MEMBER);
            if (fake.mode == FAKE_JUNK) {
                // everything a transport must not take for a word of its hub: the answer in another generation and
                // to another peer, a forwarded datagram of another generation, an END for another member, bytes
                // that are no datagram
                fake_alive((uint16_t)(fake.generation + 1));
                fake_say(fake.self == 1 ? 2 : 1, fake.generation,
                         (uint8_t[]){COOP_HUB_ALIVE, 1, fake.roster, 0, 1, 1, 1, 1}, COOP_HUB_ALIVE_ANSWER_SIZE);
                fake_send((CoopWireHeader){.kind = COOP_WIRE_STATE, .src = 1, .dst = (uint8_t)fake.self,
                                           .generation = (uint16_t)(fake.generation + 1)}, message(4900, 32), 32);
                fake_end(fake.self == 1 ? 2 : 1, fake.generation, COOP_HUB_CLOSED);
                fake_end(fake.self, (uint16_t)(fake.generation + 1), COOP_HUB_CLOSED);
                plat_udp_send(fake.socket, fake.member, "no datagram", 11);
            }
        } else if (body[0] == COOP_HUB_END && size == COOP_HUB_END_SIZE) {
            fake.ends++;
        }
    }
}

static int fake_heard_hello(void) { return fake.hellos > 0; }
static int fake_heard_end(void) { return fake.ends > 0; }

// A game joins at the fake hub and is welcomed as peer 2 of a room whose creator is peer 1.
static int fake_join(int game, uint32_t loss_ms) {
    fake.hellos = fake.alives = fake.ends = 0, fake.mode = FAKE_ANSWERS, fake.self = 2;
    fake.roster = 3, memcpy(fake.seatings, (uint8_t[]){1, 1, 0, 0}, COOP_MAX_PEERS);
    games[game].n = 0;
    games[game].tp = coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .port = (uint16_t)fake.port,
                                                  .alive_ms = 100, .loss_ms = loss_ms});
    if (!games[game].tp || !until(fake_heard_hello)) return 0;
    fake_welcome(2, 1, 3);
    return wait_event(game, COOP_TP_PEER_JOINED, 1, 1);
}

static void fake_leave(int game) {
    coop_tp_close(games[game].tp);
    games[game].tp = NULL, games[game].n = 0;
    quiet(20);                  // its END, if it said one, is read and forgotten
}

static int many_alives(void) { return fake.alives > 20; }

static void test_fake_hub(void) {
    fake.socket = plat_udp_open(PLAT_UDP_LOCALHOST, 0, COOP_TP_SOCKET_BUFFER);
    CHECK(fake.socket, "the fake hub's socket opened");
    if (!fake.socket) return;
    fake.port = plat_udp_port(fake.socket), fake.generation = 0x4242;
    Game *g = &games[0];

    // CHALLENGE: the cookie comes back in the next HELLO.
    fake.mode = FAKE_SILENT, fake.hellos = 0;
    g->tp = coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .port = (uint16_t)fake.port, .alive_ms = 100,
                                         .loss_ms = 1500});
    CHECK(g->tp && until(fake_heard_hello), "a joiner says HELLO to the fake hub");
    if (!g->tp) return;
    fake_challenge(0xc00c1e5ull);
    fake.hellos = 0;
    CHECK(until(fake_heard_hello) && fake.cookie == 0xc00c1e5ull, "CHALLENGE: the next HELLO carries the cookie");

    // A WELCOME whose creator or own seat the roster does not have is not taken.
    memcpy(fake.seatings, (uint8_t[]){1, 1, 0, 0}, COOP_MAX_PEERS);
    fake_welcome(2, 0, 3), fake_welcome(2, 5, 3), fake_welcome(2, 3, 3), fake_welcome(2, 1, 1), fake_welcome(5, 1, 3);
    quiet(100);
    CHECK(!g->n && !coop_tp_self(g->tp), "a WELCOME with a creator or a seat that is none is not taken");
    fake.self = 2, fake.roster = 3, fake.mode = FAKE_ANSWERS;
    fake_welcome(2, 1, 3);
    CHECK(wait_event(0, COOP_TP_PEER_JOINED, 1, 1) && g->log[0].type == COOP_TP_JOINED && coop_tp_self(g->tp) == 2 &&
              coop_tp_creator(g->tp) == 1 && coop_tp_generation(g->tp) == 0x4242, "a good one is");

    // The ALIVE answer makes up for a notice that was never sent: a member that appeared, one that went (reason 0),
    // a seat whose seating number changed.
    fake.roster = 7, fake.seatings[2] = 1;
    CHECK(wait_event(0, COOP_TP_PEER_JOINED, 3, 1), "the ALIVE answer shows a member whose PEER_JOINED was lost");
    fake.roster = 3;
    CHECK(wait_event(0, COOP_TP_PEER_LEFT, 3, 1) && !last(g, COOP_TP_PEER_LEFT)->reason,
          "and one whose PEER_LEFT was lost, with no reason");
    fake.roster = 7, fake.seatings[2] = 2;
    CHECK(wait_event(0, COOP_TP_PEER_JOINED, 3, 2), "the seat is taken again");
    fake.seatings[2] = 3;
    CHECK(wait_event(0, COOP_TP_PEER_JOINED, 3, 3) && count(g, COOP_TP_PEER_LEFT, 3) == 2,
          "another seating number in a seat is PEER_LEFT then PEER_JOINED");

    // The transport's own receive filter. The fake hub forwards what a real hub would have dropped: another
    // generation, this game as the sender, a sender that is no member or no seat, another destination, a CARRIER
    // to all. Then a good datagram to this game and a good STATE to all.
    CoopWireHeader good = {.kind = COOP_WIRE_CARRIER, .src = 1, .dst = 2, .generation = fake.generation};
    CoopWireHeader h = good;
    int before = count(g, COOP_TP_MESSAGE, 0);
    h.generation++, fake_send(h, message(4000, 64), 64);
    h = good, h.src = 2, fake_send(h, message(4001, 64), 64);
    h = good, h.src = 4, fake_send(h, message(4002, 64), 64);
    h = good, h.src = 0, fake_send(h, message(4003, 64), 64);
    h = good, h.dst = 3, fake_send(h, message(4004, 64), 64);
    h = good, h.dst = 0, fake_send(h, message(4005, 64), 64);
    fake_send(good, message(4006, 64), 64);
    h = good, h.kind = COOP_WIRE_STATE, h.dst = 0, fake_send(h, message(4007, 64), 64);
    CHECK(wait_tag(0, 4006, 1) && wait_tag(0, 4007, 1), "the transport takes a good datagram and a STATE to all");
    quiet(100);
    CHECK(count(g, COOP_TP_MESSAGE, 0) == before + 2, "and none of the six a hub would have dropped");

    // A member whose hub answers stays, for twice the loss time. Then the hub's address goes on sending, but
    // nothing this game takes: after loss_ms the room has ended, as with a hub that is silent.
    quiet(3000);
    CHECK(until(many_alives) && !count(g, COOP_TP_ENDED, 0), "a member whose hub answers stays");
    fake.mode = FAKE_JUNK;
    uint64_t t0 = plat_now_ms();
    CHECK(wait_event(0, COOP_TP_ENDED, 0, 1) && last(g, COOP_TP_ENDED)->reason == COOP_TP_NO_ANSWER,
          "a member that hears only what it does not take ends with: no answer");
    CHECK(plat_now_ms() - t0 >= 1300 && plat_now_ms() - t0 < 4000, "after loss_ms (%u ms)",
          (unsigned)(plat_now_ms() - t0));
    CHECK(g->log[g->n - 1].type == COOP_TP_ENDED && !tagged(g, 4900), "and ENDED is the last event");
    fake_leave(0);

    // END. For another member or in another generation it is not this game's; to dst 0 it is "you hold no seat
    // here" from whatever hub has the port now, and ends the room at once.
    CHECK(fake_join(0, 1500), "a second joiner is welcomed");
    fake_end(1, fake.generation, COOP_HUB_CLOSED);
    fake_end(2, (uint16_t)(fake.generation + 1), COOP_HUB_CLOSED);
    quiet(200);
    CHECK(!count(g, COOP_TP_ENDED, 0), "an END for another member, or in another generation, is not taken");
    fake.mode = FAKE_NOT_MEMBER;
    t0 = plat_now_ms();
    CHECK(wait_event(0, COOP_TP_ENDED, 0, 1) && last(g, COOP_TP_ENDED)->reason == COOP_HUB_NOT_MEMBER,
          "END to dst 0 in another generation ends the room: not a member");
    CHECK(plat_now_ms() - t0 < 1000, "at once, not after loss_ms");
    fake_leave(0);

    // A join that is answered CHALLENGE every time, and never a seat, ends after loss_ms all the same.
    fake.mode = FAKE_CHALLENGES, fake.hellos = 0;
    t0 = plat_now_ms();
    g->tp = coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .port = (uint16_t)fake.port, .alive_ms = 100,
                                         .loss_ms = 600});
    CHECK(wait_event(0, COOP_TP_ENDED, 0, 1) && last(g, COOP_TP_ENDED)->reason == COOP_TP_NO_ANSWER && g->n == 1,
          "a join that only ever gets CHALLENGE ends: no answer, the only event");
    CHECK(plat_now_ms() - t0 >= 600 && fake.hellos > 2, "after loss_ms, having answered the challenges");
    fake_leave(0);

    // A queue of nothing but room events: the game does not poll while a seat changes hands more often than the
    // queue has entries. The event that cannot be kept ends the room for this game; the hub is told; the game gets
    // a queue of events and then ENDED.
    CHECK(fake_join(0, 1500), "a third joiner is welcomed");
    CoopTp *sleeper = g->tp;
    g->tp = NULL, g->n = 0;
    for (unsigned i = 0; i < COOP_TP_QUEUE / 2 + 32; i++) {
        uint8_t seating = (uint8_t)(1 + i % 200);
        fake_say(2, fake.generation, (uint8_t[]){COOP_HUB_PEER_JOINED, 3, 7, 1, seating}, COOP_HUB_PEER_JOINED_SIZE);
        fake_say(2, fake.generation, (uint8_t[]){COOP_HUB_PEER_LEFT, 3, COOP_HUB_LEFT, 3, seating},
                 COOP_HUB_PEER_LEFT_SIZE);
        if (i % 32 == 31) quiet(1);
    }
    CHECK(until(fake_heard_end), "a transport that cannot keep a room event tells the hub END");
    g->tp = sleeper;
    CHECK(wait_event(0, COOP_TP_ENDED, 0, 1) && last(g, COOP_TP_ENDED)->reason == COOP_TP_OVERRUN,
          "and the game hears the end: overrun");
    CHECK(g->n == COOP_TP_QUEUE + 1 && g->log[g->n - 1].type == COOP_TP_ENDED,
          "after a queue of room events (%d), ENDED last", g->n - 1);
    CHECK(!coop_tp_send(g->tp, 1, COOP_WIRE_STATE, "x", 1), "and sends nothing more");
    fake_leave(0);

    // The case the dst 0 rule is for. A room's creator is gone without a word (the fake hub's socket closes) and
    // the next room opens on the same port in another generation. The member of the old room goes on saying ALIVE;
    // the new hub answers "not a member", and the old room ends for it at once.
    CHECK(fake_join(0, 600), "a fourth joiner is welcomed");
    plat_udp_close(fake.socket);
    fake.socket = NULL;
    games[1].tp = coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .create = 1, .capacity = 2,
                                               .port = (uint16_t)fake.port, .generation_set = 1,
                                               .generation = 0x4243, .alive_ms = 100, .loss_ms = 600});
    CHECK(games[1].tp, "the next room opens on the dead room's port");
    CHECK(wait_event(0, COOP_TP_ENDED, 0, 1) && last(g, COOP_TP_ENDED)->reason == COOP_HUB_NOT_MEMBER,
          "the old room's member is told by the new hub: not a member");
    CHECK(wait_event(1, COOP_TP_JOINED, 0, 1) && !count(&games[1], COOP_TP_PEER_JOINED, 0),
          "and the new room never had it");
    fake_leave(0);
    coop_tp_close(games[1].tp);
    games[1].tp = NULL, games[1].n = 0;
}

// ---- the tests

static void test_room(void) {
    // Four games: the first creates the room on a port the OS picks, three join it.
    games[0].tp = coop_tp_open(&(CoopTpConfig){ROOM, .create = 1, .capacity = 4,
                                               .alive_ms = 100, .loss_ms = 1500, .hold_ms = 300});
    CHECK(games[0].tp, "the creator's transport opened");
    if (!games[0].tp) return;
    port = coop_tp_port(games[0].tp);
    CHECK(port, "the hub has a port");
    CHECK(!coop_tp_self(games[0].tp) && !coop_tp_send(games[0].tp, 2, COOP_WIRE_CARRIER, "x", 1),
          "nothing is sent before JOINED was polled");
    for (int i = 1; i < GAMES; i++) CHECK((games[i].tp = join_room()), "game %d opened", i);
    CHECK(until(all_joined), "every game heard of every other");
    unsigned ids = 0;
    for (int i = 0; i < GAMES; i++) {
        Game *g = &games[i];
        ids |= 1u << coop_tp_self(g->tp);
        CHECK(g->log[0].type == COOP_TP_JOINED && count(g, COOP_TP_JOINED, 0) == 1, "game %d: JOINED first, once", i);
        CHECK(coop_tp_creator(g->tp) == 1 && g->log[0].creator == 1, "game %d knows the creator", i);
        CHECK(g->log[0].capacity == 4, "game %d reads the room's four seats", i);
        CHECK(count(g, COOP_TP_PEER_JOINED, 0) == 3 && !count(g, COOP_TP_PEER_JOINED, coop_tp_self(g->tp)),
              "game %d: each other member joined once", i);
        CHECK(coop_tp_generation(g->tp) == coop_tp_generation(games[0].tp), "game %d has the room's generation", i);
    }
    CHECK(coop_tp_self(games[0].tp) == 1 && ids == 0x1e, "the creator is peer 1 and the ids are 1 to 4");

    // A fifth game finds the room full.
    games[4].tp = join_room();
    CHECK(wait_event(4, COOP_TP_ENDED, 0, 1) && last(&games[4], COOP_TP_ENDED)->reason == COOP_TP_FULL,
          "a fifth game is told the room is full");
    CHECK(!count(&games[4], COOP_TP_JOINED, 0), "and never joined");
    coop_tp_close(games[4].tp);
    games[4].tp = NULL, games[4].n = 0;
}

// The game whose peer id is `peer`.
static int game_of(unsigned peer) {
    for (int i = 0; i < GAMES + 2; i++)
        if (games[i].tp && coop_tp_self(games[i].tp) == peer) return i;
    return -1;
}

static void test_messages(void) {
    // Every size class from every member to every other: one byte, the longest that fits one datagram, the first
    // that is split, the game's packet capacity, the longest message.
    size_t whole = (backend == COOP_TP_DTLS ? COOP_LINK_MESSAGE : COOP_TP_DATAGRAM) - COOP_WIRE_HEADER;
    const size_t sizes[] = {1, whole, whole + 1, COOP_TP_PACKET, COOP_WIRE_MESSAGE_MAX};
    uint32_t tag = 1;
    for (unsigned from = 1; from <= 4; from++)
        for (unsigned to = 1; to <= 4; to++)
            for (unsigned s = 0; s < 5 && from != to; s++, tag++) {
                unsigned kind = s & 1 ? COOP_WIRE_CARRIER : COOP_WIRE_LINK;
                CHECK(coop_tp_send(games[game_of(from)].tp, to, kind, message(tag, sizes[s]), sizes[s]),
                      "%u -> %u, %zu bytes: sent", from, to, sizes[s]);
                CHECK(wait_tag(game_of(to), tag, 1), "%u -> %u, %zu bytes: arrived whole", from, to, sizes[s]);
                const Seen *m = last(&games[game_of(to)], COOP_TP_MESSAGE);
                CHECK(m->peer == from && m->kind == kind && m->size == sizes[s] && !m->to_all,
                      "%u -> %u: sender, kind and size as sent", from, to);
            }
    quiet(50);
    for (int i = 0; i < GAMES; i++)
        CHECK(count(&games[i], COOP_TP_MESSAGE, 0) == 15, "game %d got 15 messages, each once", i);

    // To all: STATE reaches each other member once and not its sender; anything else is refused at the sender.
    CHECK(coop_tp_send(games[1].tp, 0, COOP_WIRE_STATE, message(900, 700), 700), "STATE to all: sent");
    CHECK(!coop_tp_send(games[1].tp, 0, COOP_WIRE_CARRIER, message(901, 700), 700), "CARRIER to all is refused");
    CHECK(!coop_tp_send(games[1].tp, 0, COOP_WIRE_LINK, message(901, 700), 700), "LINK to all is refused");
    for (int i = 0; i < GAMES; i++)
        if (i != 1) {
            CHECK(wait_tag(i, 900, 1), "STATE to all reached game %d", i);
            CHECK(last(&games[i], COOP_TP_MESSAGE)->to_all == 1, "and is marked as sent to all");
        }
    quiet(50);
    for (int i = 0; i < GAMES; i++) CHECK(tagged(&games[i], 900) == (i != 1), "once, and not its sender (game %d)", i);

    // "To all" counts on its own: a split message to all and a split message to one member, sent in turns, both join.
    unsigned a = coop_tp_self(games[2].tp), b = coop_tp_self(games[3].tp);
    for (int i = 0; i < 8; i++) {
        CHECK(coop_tp_send(games[2].tp, 0, COOP_WIRE_STATE, message(910 + i, 3000), 3000), "to all, split");
        CHECK(coop_tp_send(games[2].tp, b, COOP_WIRE_STATE, message(920 + i, 3000), 3000), "to one, split");
    }
    for (int i = 0; i < 8; i++) CHECK(wait_tag(3, 910 + i, 1) && wait_tag(3, 920 + i, 1), "both kinds joined (%d)", i);
    (void)a;

    // What a transport refuses to send.
    CoopTp *tp = games[1].tp;
    CHECK(!coop_tp_send(tp, coop_tp_self(tp), COOP_WIRE_CARRIER, "x", 1), "nothing to itself");
    CHECK(!coop_tp_send(tp, 5, COOP_WIRE_CARRIER, "x", 1) && !coop_tp_send(tp, 200, COOP_WIRE_STATE, "x", 1),
          "nothing to an id that is no seat");
    CHECK(!coop_tp_send(tp, 1, COOP_WIRE_CONTROL, "x", 1) && !coop_tp_send(tp, 1, 9, "x", 1), "only the three kinds");
    CHECK(!coop_tp_send(tp, 1, COOP_WIRE_CARRIER, message(1, COOP_WIRE_MESSAGE_MAX + 1), COOP_WIRE_MESSAGE_MAX + 1),
          "nothing longer than the longest message");
    CHECK(coop_tp_send(tp, 1, COOP_WIRE_STATE, NULL, 0) && wait_tag(0, 0, 1), "an empty message is a message");
}

static void test_budget(void) {
    CoopTp *tp = games[1].tp;
    unsigned self = coop_tp_self(tp), to = self == 2 ? 3 : 2, other = self == 4 ? 3 : 4;
    quiet(20);
    CHECK(coop_tp_budget(tp, to) == COOP_TP_BUDGET, "a full budget after a poll");
    CHECK(!coop_tp_budget(tp, self) && !coop_tp_budget(tp, 0) && !coop_tp_budget(tp, 5), "none for what is no member");
    for (int i = 0; i < 5; i++) coop_tp_send(tp, to, COOP_WIRE_CARRIER, message(1000, 1400), 1400);
    coop_tp_send(tp, to, COOP_WIRE_STATE, message(1001, 100), 100);
    CHECK(coop_tp_budget(tp, to) == COOP_TP_BUDGET - 5,
          "each of the game's packets takes one, split or not; STATE none");
    CHECK(coop_tp_budget(tp, other) == COOP_TP_BUDGET, "counted per destination");
    for (int i = 0; i < COOP_TP_BUDGET + 3; i++) coop_tp_send(tp, to, COOP_WIRE_CARRIER, "x", 1);
    CHECK(coop_tp_budget(tp, to) == 0, "it ends at 0");
    coop_tp_poll(tp, seen, &games[1]);
    CHECK(coop_tp_budget(tp, to) == COOP_TP_BUDGET, "the next pass begins with the poll");
    CHECK(wait_tag(game_of(to), 1001, 1), "the pass arrived");
    quiet(100);

    // A whole budget of full packets to one member in one pass: 0x200 packets, 1,024 datagrams, through the hub. The
    // sockets' buffers and the queue are sized for it (COOP_TP_SOCKET_BUFFER, COOP_TP_QUEUE).
    coop_tp_poll(tp, seen, &games[1]);
    int took = 0;
    for (int i = 0; i < COOP_TP_BUDGET; i++) took += coop_tp_send(tp, to, COOP_WIRE_CARRIER, message(1100, 1400), 1400);
    CHECK(took == COOP_TP_BUDGET && !coop_tp_budget(tp, to), "a full budget of full packets is handed to the OS");
    quiet(500);
    int arrived = tagged(&games[game_of(to)], 1100);
    printf("a full budget in one pass: %d of %d packets arrived\n", arrived, COOP_TP_BUDGET);
#ifdef _WIN32
    CHECK(arrived == COOP_TP_BUDGET && !coop_tp_overflowed(games[game_of(to)].tp), "and all of it arrives");
#else
    // Linux gives a socket at most net.core.rmem_max, which is less than was asked for unless the system raised it.
    CHECK(arrived > 0, "and arrives, as far as the OS's buffers hold it");
#endif
}

static void test_hub_checks(void) {
    // Game 3 leaves and a bare socket takes its seat once the hub lets it go.
    unsigned left = coop_tp_self(games[3].tp);
    coop_tp_close(games[3].tp);
    games[3].tp = NULL;
    for (int i = 0; i < 3; i++) {
        CHECK(wait_event(i, COOP_TP_PEER_LEFT, left, 1), "game %d heard that %u left", i, left);
        CHECK(last(&games[i], COOP_TP_PEER_LEFT)->reason == COOP_HUB_LEFT, "with the reason: it said so");
        CHECK(!coop_tp_budget(games[i].tp, left) && !coop_tp_send(games[i].tp, left, COOP_WIRE_STATE, "x", 1),
              "and sends it nothing more");
    }
    Bare bare = {0};
    CHECK(bare_join(&bare) && bare.self == left, "the seat is taken again after the hold");
    for (int i = 0; i < 3; i++)
        CHECK(wait_event(i, COOP_TP_PEER_JOINED, left, 2), "game %d heard of the new member", i);

    // A wrong src, a stale generation, an oversize datagram and a CARRIER to all are dropped by the hub; the good
    // message sent after them is the next thing the receiver gets.
    unsigned to = coop_tp_self(games[1].tp);
    int before = count(&games[1], COOP_TP_MESSAGE, 0);
    CoopWireHeader good = {.kind = COOP_WIRE_CARRIER, .src = (uint8_t)bare.self, .dst = (uint8_t)to,
                           .generation = bare.generation};
    CoopWireHeader h = good;
    h.src = (uint8_t)(to == 1 ? 3 : 1);
    bare_send(&bare, h, message(2000, 64), 64);                         // another member's id
    h = good, h.generation = (uint16_t)(bare.generation - 1);
    bare_send(&bare, h, message(2001, 64), 64);                         // the generation before
    bare_send(&bare, good, message(2002, COOP_TP_DATAGRAM), COOP_TP_DATAGRAM);  // 16 bytes too long
    h = good, h.dst = 0;
    bare_send(&bare, h, message(2003, 64), 64);                         // CARRIER to all
    h = good, h.sequence = 1;
    bare_send(&bare, h, message(2004, 64), 64);
    CHECK(wait_tag(1, 2004, 1), "the good datagram arrived");
    quiet(100);
    CHECK(count(&games[1], COOP_TP_MESSAGE, 0) == before + 1, "and none of the four before it");
    for (int i = 0; i < 3; i++)
        for (uint32_t tag = 2000; tag < 2004; tag++) CHECK(!tagged(&games[i], tag), "game %d never saw %u", i, tag);

    // "To all" is a destination of its own at the receiver: the first halves of a message to all and of a message to
    // this game alone, both with split id 5, then the second halves. Each joins with its own half.
    static uint8_t whole[2][200];
    for (int k = 0; k < 2; k++) memcpy(whole[k], message(2010 + k, 200), 200);
    for (int part = 0; part < 2; part++)
        for (int k = 0; k < 2; k++) {
            h = good, h.kind = COOP_WIRE_STATE, h.dst = (uint8_t)(k ? to : 0), h.sequence = 10 + part, h.split_id = 5;
            h.part = (uint8_t)part, h.parts = 2;
            bare_send(&bare, h, whole[k] + part * 100, 100);
        }
    CHECK(wait_tag(1, 2010, 1) && wait_tag(1, 2011, 1), "a split message to all and one to this game do not mix");

    // And at the sender: its datagrams to all, to the bare member and to a third member each count their own
    // sequence and split id, without a gap, whatever is sent in between. The bare member is new, so its count is at 0.
    unsigned third = to == 1 ? 3 : 1;
    for (int i = 0; i < 3; i++) {
        coop_tp_send(games[1].tp, 0, COOP_WIRE_STATE, message(2020, 3000), 3000);
        coop_tp_send(games[1].tp, third, COOP_WIRE_STATE, message(2021, 3000), 3000);
        coop_tp_send(games[1].tp, bare.self, COOP_WIRE_STATE, message(2022, 3000), 3000);
    }
    int got[2] = {0, 0}, in_order = 1;
    uint32_t first_sequence[2] = {0, 0};
    uint16_t first_split[2] = {0, 0};
    for (uint64_t t0 = plat_now_ms(); plat_now_ms() - t0 < WAIT && got[0] + got[1] < 18;) {
        uint8_t in[COOP_TP_DATAGRAM];
        uint64_t from;
        const uint8_t *body;
        size_t size;
        int n = plat_udp_recv(bare.socket, &from, in, sizeof in, 50);
        if (n <= 0 || !coop_wire_get(in, (size_t)n, &h, &body, &size) || h.kind != COOP_WIRE_STATE || h.src != to)
            continue;
        int k = h.dst != 0;                             // 0: to all, 1: to the bare member
        if (!got[k]) first_sequence[k] = h.sequence, first_split[k] = h.split_id;
        in_order &= h.sequence == first_sequence[k] + got[k] && h.split_id == (uint16_t)(first_split[k] + got[k] / 3) &&
                    h.part == got[k] % 3 && h.parts == 3;
        got[k]++;
    }
    CHECK(got[0] == 9 && got[1] == 9, "the bare member got 9 datagrams to all, 9 to itself (%d, %d)", got[0], got[1]);
    CHECK(in_order, "each destination's sequence and split id go up by one, on their own");
    CHECK(first_sequence[1] == 0 && first_split[1] == 0, "and a new member's start at 0");
    quiet(100);

    // The bare member falls silent: after loss_ms the hub gives it up and says why.
    for (int i = 0; i < 25; i++) bare_alive(&bare), quiet(100);     // well past loss_ms
    CHECK(count(&games[0], COOP_TP_PEER_LEFT, left) == 1, "a member that answers stays");
    for (int i = 0; i < 3; i++) {
        CHECK(wait_event(i, COOP_TP_PEER_LEFT, left, 2), "game %d heard that the silent member is gone", i);
        CHECK(last(&games[i], COOP_TP_PEER_LEFT)->reason == COOP_HUB_LOST, "with the reason: lost");
    }
    plat_udp_close(bare.socket);
}

static int two_and_three(void) { return tagged(&games[1], 3000) >= 40 && tagged(&games[2], 3001) >= 40; }

static void test_loading_game(void) {
    // The creator's game does not poll for at least twice the loss time, as while it loads. Its threads keep it in
    // the room and keep the hub forwarding between the others.
    unsigned a = coop_tp_self(games[1].tp), b = coop_tp_self(games[2].tp);
    CoopTp *creator = games[0].tp;
    games[0].tp = NULL;                                 // until() and quiet() leave it alone
    uint64_t t0 = plat_now_ms();
    int sent = 0;
    while (plat_now_ms() - t0 < 3000 || sent < 40) {     // on a busy PC a round takes longer than its 50 ms
        if (sent < 40) {
            coop_tp_send(games[1].tp, b, COOP_WIRE_CARRIER, message(3001, 1400), 1400);
            coop_tp_send(games[2].tp, a, COOP_WIRE_CARRIER, message(3000, 1400), 1400);
            coop_tp_send(games[1].tp, 1, COOP_WIRE_STATE, message(3002, 200), 200);
            sent++;
        }
        quiet(50);
    }
    CHECK(until(two_and_three), "the others exchanged 40 packets each way meanwhile");
    CHECK(!count(&games[1], COOP_TP_ENDED, 0) && !count(&games[2], COOP_TP_ENDED, 0) &&
              !count(&games[1], COOP_TP_PEER_LEFT, 1), "and nobody lost the creator");
    games[0].tp = creator;
    CHECK(wait_tag(0, 3002, 40), "the creator finds what was sent to it meanwhile, on its next polls");
    CHECK(!count(&games[0], COOP_TP_ENDED, 0) && !coop_tp_overflowed(creator), "still a member, nothing dropped");
}

static void test_overflow(void) {
    // A game that does not poll while more arrives than the queue holds loses the oldest messages and counts them;
    // the news about the room is kept.
    CoopTp *sleeper = games[2].tp;
    unsigned to = coop_tp_self(sleeper);
    int joins = count(&games[2], COOP_TP_PEER_JOINED, 0);
    games[2].tp = NULL;
    for (int i = 0; i < COOP_TP_QUEUE + 200; i++) {
        coop_tp_send(games[1].tp, to, COOP_WIRE_STATE, message(3500, 32), 32);
        if (i % 16 == 15) quiet(2);                     // no faster than the OS's socket buffer takes
    }
    games[3].tp = join_room();                          // and a member joins meanwhile
    CHECK(wait_event(3, COOP_TP_JOINED, 0, 1), "a new game joined");
    quiet(300);
    games[2].tp = sleeper;
    CHECK(wait_event(2, COOP_TP_PEER_JOINED, 0, joins + 1), "the sleeper still hears of the join");
    CHECK(coop_tp_overflowed(sleeper) > 0, "and what it lost is counted");
    CHECK(tagged(&games[2], 3500) <= COOP_TP_QUEUE, "at most a queue of messages was kept");
}

static void test_end(void) {
    // The creator closes: the room ends for everyone, with the reason.
    coop_tp_close(games[0].tp);
    games[0].tp = NULL;
    for (int i = 1; i < GAMES; i++) {
        CHECK(wait_event(i, COOP_TP_ENDED, 0, 1), "game %d heard the room end", i);
        CHECK(last(&games[i], COOP_TP_ENDED)->reason == COOP_HUB_CLOSED, "with the reason: closed");
        int n = games[i].n;
        CHECK(!coop_tp_send(games[i].tp, 1, COOP_WIRE_STATE, "x", 1) && !coop_tp_budget(games[i].tp, 1),
              "nothing is sent after the end");
        quiet(50);
        CHECK(games[i].n == n, "and nothing follows ENDED");
        coop_tp_close(games[i].tp);
        games[i].tp = NULL;
    }
    for (int i = 0; i < GAMES + 2; i++) games[i].n = 0;

    // The port is free again, and a room's next session opens with the generation it is given.
    games[0].tp = coop_tp_open(&(CoopTpConfig){ROOM, .create = 1, .capacity = 2,
                                               .port = (uint16_t)port, .generation_set = 1, .generation = 0x8001,
                                               .alive_ms = 100, .loss_ms = 600});
    CHECK(games[0].tp, "a second room opens on the same port");
    if (!games[0].tp) return;
    CHECK(!coop_tp_open(&(CoopTpConfig){ROOM, .create = 1, .capacity = 2,
                                        .port = (uint16_t)port}), "and a third on that port does not");
    games[1].tp = coop_tp_open(&(CoopTpConfig){ROOM, .port = (uint16_t)port, .alive_ms = 100,
                                               .loss_ms = 600});
    CHECK(wait_event(1, COOP_TP_PEER_JOINED, 1, 1) && wait_event(0, COOP_TP_PEER_JOINED, 2, 1), "two games in it");
    CHECK(coop_tp_generation(games[0].tp) == 0x8001 && coop_tp_generation(games[1].tp) == 0x8001,
          "both have the generation asked for");
    games[2].tp = join_room();
    CHECK(wait_event(2, COOP_TP_ENDED, 0, 1) && last(&games[2], COOP_TP_ENDED)->reason == COOP_TP_FULL,
          "a room of two is full with two");
    coop_tp_close(games[2].tp);
    games[2].tp = NULL;

    // The creator's process is gone without a word (its threads stop here without the hub's goodbye being heard:
    // the joiner's socket is the one that closes). What is left is a game whose hub never answers again.
    coop_tp_close(games[1].tp);
    coop_tp_close(games[0].tp);
    games[0].tp = games[1].tp = NULL;
    for (int i = 0; i < GAMES + 2; i++) games[i].n = 0;
    uint64_t t0 = plat_now_ms();
    games[1].tp = coop_tp_open(&(CoopTpConfig){ROOM, .port = (uint16_t)port, .alive_ms = 100,
                                               .loss_ms = 600});
    CHECK(wait_event(1, COOP_TP_ENDED, 0, 1) && last(&games[1], COOP_TP_ENDED)->reason == COOP_TP_NO_ANSWER,
          "a hub that never answers ends the room: no answer");
    CHECK(plat_now_ms() - t0 >= 600, "not before loss_ms");
    coop_tp_close(games[1].tp);
    games[1].tp = NULL;

    // What open refuses.
    CHECK(!coop_tp_open(&(CoopTpConfig){.backend = 0, .create = 1, .capacity = 4}), "no backend");
    CHECK(!coop_tp_open(&(CoopTpConfig){ROOM}), "joining needs a port");
    CHECK(!coop_tp_open(&(CoopTpConfig){ROOM, .create = 1, .capacity = 1}), "a room of one");
    CHECK(!coop_tp_open(&(CoopTpConfig){ROOM, .create = 1, .capacity = 5}), "a room of five");
    CHECK(!coop_tp_open(&(CoopTpConfig){ROOM, .create = 1, .capacity = 2, .alive_ms = 600,
                                        .loss_ms = 600}) &&
              !coop_tp_open(&(CoopTpConfig){ROOM, .create = 1, .capacity = 2, .alive_ms = 10000}),
          "a keep-alive no faster than the loss time");
    coop_tp_close(NULL);
}

// ---- the dtls backend: what stands between two computers is a relay, a joiner's `port` points at it

enum { RELAYS = 3, KEPT = 4096 };

typedef struct {
    PlatUdp *near, *far;            // the joiner's side, the hub's side
    uint64_t joiner;
    int drop;                       // of 100 datagrams, lost; as many again are sent twice, and held back
    int change;                     // of 100 datagrams, one byte is another
    int cut;                        // all lost
    unsigned cut_between;           // LINK datagrams from or to this peer are lost
    int readable;                   // datagrams that held a run of message() bytes
    uint8_t held[2][COOP_TP_DATAGRAM];
    size_t held_size[2];
    // What went by towards the joiner [0] and the hub [1], to be said again.
    uint8_t (*kept)[COOP_TP_DATAGRAM];
    uint16_t kept_size[KEPT];
    uint8_t kept_way[KEPT];
    int n;
} Relay;

static Relay relays[RELAYS];
static uint32_t dice_state = 0x2545f491u;       // main: another start with an argument
static int dice(int n) {
    dice_state ^= dice_state << 13, dice_state ^= dice_state >> 17, dice_state ^= dice_state << 5;
    return (int)(dice_state % (unsigned)n);
}

static void relay_out(Relay *r, int way, const uint8_t *d, size_t n) {
    if (way) plat_udp_send(r->far, plat_udp_address(PLAT_UDP_LOCALHOST, (uint16_t)port), d, n);
    else if (r->joiner) plat_udp_send(r->near, r->joiner, d, n);
}

// Whether the bytes hold 24 in a row of some message(): its bytes 2 on go up by 7 for 256 bytes.
static int readable(const uint8_t *d, size_t n) {
    unsigned run = 0;
    for (size_t i = 1; i < n; i++) {
        run = (uint8_t)(d[i] - d[i - 1]) == 7 ? run + 1 : 0;
        if (run == 24) return 1;
    }
    return 0;
}

static void relay_one(Relay *r, int way, uint8_t *d, size_t n) {
    CoopWireHeader h;
    const uint8_t *body;
    size_t size;
    r->readable += readable(d, n);
    if (r->cut) return;
    if (r->cut_between && coop_wire_get(d, n, &h, &body, &size) && h.kind == COOP_WIRE_LINK &&
        (h.src == r->cut_between || h.dst == r->cut_between))
        return;
    if (r->kept && r->n < KEPT) {
        memcpy(r->kept[r->n], d, n);
        r->kept_size[r->n] = (uint16_t)n, r->kept_way[r->n++] = (uint8_t)way;
    }
    if (dice(100) < r->change) d[dice((int)n)] ^= (uint8_t)(1 + dice(255));
    if (r->drop) {
        if (dice(100) < r->drop) return;
        if (dice(100) < r->drop) relay_out(r, way, d, n);
        if (dice(100) < r->drop && !r->held_size[way]) {
            memcpy(r->held[way], d, n), r->held_size[way] = n;      // comes after the next one
            return;
        }
    }
    relay_out(r, way, d, n);
    if (r->held_size[way]) relay_out(r, way, r->held[way], r->held_size[way]), r->held_size[way] = 0;
}

static void relay_pump(void) {
    uint8_t in[COOP_TP_DATAGRAM];
    uint64_t from;
    for (int i = 0; i < RELAYS; i++) {
        Relay *r = &relays[i];
        if (!r->near) continue;
        // plat_udp_recv reports a datagram longer than the buffer as one byte more than it: none is relayed, as
        // `held` and `kept` hold a datagram of COOP_TP_DATAGRAM at most.
        for (int n; (n = plat_udp_recv(r->near, &from, in, sizeof in, 0)) > 0;)
            if (n <= (int)sizeof in) r->joiner = from, relay_one(r, 1, in, (size_t)n);
        for (int n; (n = plat_udp_recv(r->far, &from, in, sizeof in, 0)) > 0;)
            if (n <= (int)sizeof in) relay_one(r, 0, in, (size_t)n);
    }
}

static void relay_open(int i) {
    relays[i].near = plat_udp_open(PLAT_UDP_LOCALHOST, 0, COOP_TP_SOCKET_BUFFER);
    relays[i].far = plat_udp_open(PLAT_UDP_LOCALHOST, 0, COOP_TP_SOCKET_BUFFER);
    CHECK(relays[i].near && relays[i].far, "relay %d's sockets opened", i);
}

static void relay_close(int i) {
    plat_udp_close(relays[i].near), plat_udp_close(relays[i].far);
    free(relays[i].kept);
    relays[i] = (Relay){0};
}

static CoopTp *join_through(int relay, const char *with) {
    return coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_DTLS, .ip4 = PLAT_UDP_LOCALHOST, .secret = with,
                                        .secret_size = strlen(with),
                                        .port = (uint16_t)plat_udp_port(relays[relay].near),
                                        .alive_ms = 100, .loss_ms = relays[relay].drop ? 10000 : 3000});
}

static void open_room(uint32_t loss_ms) {
    for (int i = 0; i < GAMES + 2; i++) games[i].n = 0;
    games[0].tp = coop_tp_open(&(CoopTpConfig){ROOM, .create = 1, .capacity = 4, .alive_ms = 100, .loss_ms = loss_ms,
                                               .hold_ms = 300});
    CHECK(games[0].tp, "a room opened");
    port = coop_tp_port(games[0].tp);
}

static void close_room(void) {
    for (int i = GAMES + 1; i >= 0; i--) {
        coop_tp_close(games[i].tp);
        games[i].tp = NULL, games[i].n = 0;
    }
    for (int i = 0; i < RELAYS; i++) relay_close(i);
}

static void test_secret(void) {
    open_room(1500);
    relay_open(0);
    // Another secret. The joiner hears it, the room never hears of the joiner, and the seat is free again.
    for (int i = 0; i < 3; i++) {
        games[1].n = 0;
        games[1].tp = join_through(0, i == 1 ? "7Q2M9XKE" : i == 2 ? "7Q2M9XK" : "x");
        CHECK(wait_event(1, COOP_TP_ENDED, 0, 1) && last(&games[1], COOP_TP_ENDED)->reason == COOP_HUB_REFUSED &&
                  games[1].n == 1, "another secret is refused, and that is all its game hears (%d)",
              games[1].n ? games[1].log[0].reason : -1);
        coop_tp_close(games[1].tp);
        games[1].tp = NULL, games[1].n = 0;
    }
    quiet(100);
    CHECK(games[0].n == 1, "the room never heard of a refused game");

    // After three failures the address is not heard for a second; then the right secret gets in.
    uint64_t t0 = plat_now_ms();
    games[1].tp = join_through(0, secret);
    CHECK(wait_event(1, COOP_TP_PEER_JOINED, 1, 1) && wait_event(0, COOP_TP_PEER_JOINED, 0, 1),
          "the right secret gets in");
    unsigned waited = (unsigned)(plat_now_ms() - t0);
    CHECK(waited >= 500 && waited < 2800, "after the wait its address had earned (%u ms)", waited);
    CHECK(games[1].log[0].type == COOP_TP_JOINED && games[1].n == 2, "JOINED first, then the creator");
    coop_tp_close(games[1].tp);
    games[1].tp = NULL, games[1].n = 0;
    CHECK(wait_event(0, COOP_TP_PEER_LEFT, 0, 1) && last(&games[0], COOP_TP_PEER_LEFT)->reason == COOP_HUB_LEFT,
          "its END went through the link");
    t0 = plat_now_ms();
    quiet(350);                                         // the held seat
    games[1].tp = join_through(0, secret);
    CHECK(wait_event(1, COOP_TP_PEER_JOINED, 1, 1) && plat_now_ms() - t0 < 1000, "and the next join does not wait");
    close_room();
}

// ---- a member of a dtls room that is no transport: it has the secret, and says what a transport never says

typedef struct {
    Bare b;
    uint64_t cookie;
    CoopLink *link;
    uint8_t inside[COOP_LINK_MESSAGE];
} BareLink;

static void bare_link_out(void *context, const uint8_t *datagram, size_t size) {
    BareLink *m = context;
    bare_send(&m->b, (CoopWireHeader){.kind = COOP_WIRE_LINK, .src = (uint8_t)m->b.self, .dst = 1,
                                      .generation = m->b.generation}, datagram, size);
}

// HELLO, CHALLENGE, HELLO, WELCOME: a provisional seat.
static int bare_seat(BareLink *m) {
    uint8_t hello[COOP_HUB_HELLO_SIZE] = {COOP_HUB_HELLO}, in[COOP_TP_DATAGRAM];
    uint64_t from, t0 = plat_now_ms();
    m->b.socket = plat_udp_open(PLAT_UDP_LOCALHOST, 0, 0);
    put64(hello + COOP_HUB_HELLO_NONCE, 0x1234567890abcdefull);
    while (m->b.socket && plat_now_ms() - t0 < WAIT) {
        bare_send(&m->b, (CoopWireHeader){.kind = COOP_WIRE_CONTROL}, hello, sizeof hello);
        int n = plat_udp_recv(m->b.socket, &from, in, sizeof in, 100);
        CoopWireHeader h;
        const uint8_t *body;
        size_t size;
        if (n <= 0 || !coop_wire_get(in, (size_t)n, &h, &body, &size) || h.kind != COOP_WIRE_CONTROL) continue;
        if (body[0] == COOP_HUB_CHALLENGE) memcpy(hello + COOP_HUB_HELLO_COOKIE, body + COOP_HUB_CHALLENGE_COOKIE, 8);
        if (body[0] == COOP_HUB_WELCOME && size == COOP_HUB_WELCOME_SIZE) {
            m->b.self = body[COOP_HUB_WELCOME_PEER], m->b.generation = h.generation;
            m->b.token = get64(body + COOP_HUB_WELCOME_TOKEN);
            CHECK(!(body[COOP_HUB_WELCOME_ROSTER] >> (m->b.self - 1) & 1), "WELCOME does not list a seat that waits");
            return 1;
        }
    }
    return 0;
}

static int bare_link_up(BareLink *m) {
    CoopLinkConfig c = {.self = (uint8_t)m->b.self, .peer = 1, .generation = m->b.generation, .secret = secret,
                        .secret_size = sizeof secret - 1, .send = bare_link_out, .random = plat_random, .context = m};
    uint64_t t0 = plat_now_ms(), from;
    uint8_t in[COOP_TP_DATAGRAM];
    m->link = coop_link_open(&c, t0);
    while (m->link && coop_link_state(m->link) == COOP_LINK_CONNECTING && plat_now_ms() - t0 < WAIT) {
        CoopWireHeader h;
        const uint8_t *body;
        size_t size;
        int n = plat_udp_recv(m->b.socket, &from, in, sizeof in, 10);
        if (n > 0 && coop_wire_get(in, (size_t)n, &h, &body, &size) && h.kind == COOP_WIRE_LINK)
            coop_link_receive(m->link, body, size, plat_now_ms(), m->inside);
        coop_link_tick(m->link, plat_now_ms());
    }
    return m->link && coop_link_state(m->link) == COOP_LINK_UP;
}

static void bare_say(BareLink *m, CoopWireHeader h, const uint8_t *body, size_t size) {
    uint8_t out[COOP_LINK_MESSAGE];
    h.version = COOP_WIRE_VERSION, h.parts = 1;
    coop_wire_put(&h, out);
    memcpy(out + COOP_WIRE_HEADER, body, size);
    CHECK(coop_link_send(m->link, out, COOP_WIRE_HEADER + size), "the bare member's link took a datagram");
}

static void bare_link_alive(BareLink *m) {
    uint8_t alive[COOP_HUB_ALIVE_SIZE] = {COOP_HUB_ALIVE};
    put64(alive + 1, m->b.token);
    bare_say(m, (CoopWireHeader){.kind = COOP_WIRE_CONTROL, .src = (uint8_t)m->b.self, .generation = m->b.generation},
             alive, sizeof alive);
}

static void test_liar(void) {
    open_room(1500);
    games[1].tp = join_room();
    CHECK(wait_event(1, COOP_TP_PEER_JOINED, 1, 1) && wait_event(0, COOP_TP_PEER_JOINED, 2, 1), "two games");

    // A seat without a link: nobody hears of it, nothing it says openly counts, and it is free again after loss_ms.
    BareLink m = {0};
    CHECK(bare_seat(&m) && m.b.self == 3, "a bare socket gets a seat that waits");
    CoopWireHeader open = {.kind = COOP_WIRE_CARRIER, .src = 3, .dst = 1, .generation = m.b.generation};
    bare_send(&m.b, open, message(5000, 64), 64);
    open.dst = 2, bare_send(&m.b, open, message(5000, 64), 64);
    open.kind = COOP_WIRE_STATE, open.dst = 0, bare_send(&m.b, open, message(5000, 64), 64);
    bare_alive(&m.b);
    quiet(2000);
    CHECK(count(&games[0], COOP_TP_PEER_JOINED, 0) == 1 && count(&games[1], COOP_TP_PEER_JOINED, 0) == 1 &&
              !tagged(&games[0], 5000) && !tagged(&games[1], 5000), "the room heard nothing of it");
    plat_udp_close(m.b.socket);

    // With the secret it is a member. It is heard as itself and as nobody else.
    m = (BareLink){0};
    CHECK(bare_seat(&m) && m.b.self == 3 && bare_link_up(&m), "the seat is free again, and a link makes a member");
    CHECK(wait_event(0, COOP_TP_PEER_JOINED, 3, 1), "which the creator hears of");
    CoopWireHeader h = {.kind = COOP_WIRE_CARRIER, .src = 3, .dst = 1, .generation = m.b.generation};
    CoopWireHeader x = h;
    x.src = 2, bare_say(&m, x, message(5001, 64), 64);                                  // as another member
    x = h, x.generation++, bare_say(&m, x, message(5001, 64), 64);
    x = h, x.dst = 2, bare_say(&m, x, message(5001, 64), 64);
    x = h, x.dst = 0, bare_say(&m, x, message(5001, 64), 64);                           // CARRIER to all
    bare_send(&m.b, h, message(5001, 64), 64);                                          // openly
    coop_link_send(m.link, "short", 5);
    uint8_t end[COOP_HUB_END_SIZE] = {COOP_HUB_END};
    x = (CoopWireHeader){.kind = COOP_WIRE_CONTROL, .src = 2, .generation = m.b.generation};
    bare_say(&m, x, end, sizeof end);                                                   // game 1's goodbye, not its own
    put64(end + 1, m.b.token), end[COOP_HUB_END_REASON] = COOP_HUB_LEFT;
    x.src = 3, bare_send(&m.b, x, end, sizeof end);                                     // its own, but openly
    bare_say(&m, h, message(5002, 64), 64);
    CHECK(wait_tag(0, 5002, 1) && last(&games[0], COOP_TP_MESSAGE)->peer == 3, "its own word arrives as its own");
    for (int i = 0; i < 20; i++) bare_link_alive(&m), quiet(100);
    CHECK(!tagged(&games[0], 5001) && !tagged(&games[1], 5001), "nothing it said in another's name arrived");
    CHECK(!count(&games[0], COOP_TP_PEER_LEFT, 0), "and nobody left for what it said");
    CHECK(!count(&games[1], COOP_TP_PEER_JOINED, 3), "game 1 does not hear of a member it has no link with");
    bare_say(&m, x, end, sizeof end);
    CHECK(wait_event(0, COOP_TP_PEER_LEFT, 3, 1) && last(&games[0], COOP_TP_PEER_LEFT)->reason == COOP_HUB_LEFT,
          "its goodbye through the link is taken");
    coop_link_close(m.link);
    plat_udp_close(m.b.socket);
    close_room();
}

// Someone on the way who reads, repeats, changes and makes up datagrams.
static void test_on_the_way(void) {
    open_room(3000);
    relay_open(0);
    Relay *r = &relays[0];
    r->kept = malloc(KEPT * sizeof *r->kept);
    games[1].tp = join_through(0, secret);
    CHECK(wait_event(1, COOP_TP_PEER_JOINED, 1, 1) && wait_event(0, COOP_TP_PEER_JOINED, 2, 1), "joined by a relay");
    for (uint32_t i = 0; i < 100; i++) {
        coop_tp_send(games[0].tp, 2, COOP_WIRE_CARRIER, message(6000 + i, 1400), 1400);
        coop_tp_send(games[1].tp, 1, COOP_WIRE_STATE, message(6100 + i, 300), 300);
        coop_tp_send(games[1].tp, 0, COOP_WIRE_STATE, message(6200 + i, 300), 300);
        quiet(2);
    }
    CHECK(wait_tag(1, 6099, 1) && wait_tag(0, 6299, 1), "messages both ways");
    CHECK(r->n > 400 && !r->readable, "what goes by shows no message (%d datagrams, %d readable)", r->n, r->readable);
    CHECK(readable(message(6000, 64), 64), "which the check would see");

    // Every datagram of the session again, to whom it went and to whom it did not; also cut short and changed.
    int before[2] = {count(&games[0], COOP_TP_MESSAGE, 0), count(&games[1], COOP_TP_MESSAGE, 0)}, n = r->n;
    for (int i = 0; i < n; i++) {
        uint8_t d[COOP_TP_DATAGRAM];
        size_t size = r->kept_size[i];
        memcpy(d, r->kept[i], size);
        relay_out(r, r->kept_way[i], d, size);
        relay_out(r, !r->kept_way[i], d, size);
        relay_out(r, r->kept_way[i], d, (size_t)dice((int)size));
        d[dice((int)size)] ^= (uint8_t)(1 + dice(255));
        relay_out(r, r->kept_way[i], d, size);
        if (i % 16 == 15) quiet(2);
    }
    // Made-up words of the hub to the joiner and of the joiner to the hub, with everything right that can be read on
    // the way: the ids, the generation, and the token, which WELCOME carried openly.
    uint64_t token = 0;
    for (int i = 0; i < n; i++)
        if (!r->kept_way[i] && r->kept_size[i] == COOP_WIRE_HEADER + COOP_HUB_WELCOME_SIZE &&
            r->kept[i][COOP_WIRE_HEADER] == COOP_HUB_WELCOME)
            token = get64(r->kept[i] + COOP_WIRE_HEADER + COOP_HUB_WELCOME_TOKEN);
    CHECK(token, "the token was read on the way");
    for (unsigned dst = 0; dst < 3; dst += 2) {
        uint8_t d[COOP_WIRE_HEADER + 64] = {0}, *body = d + COOP_WIRE_HEADER;
        CoopWireHeader h = {.version = COOP_WIRE_VERSION, .kind = COOP_WIRE_CONTROL, .dst = (uint8_t)dst, .parts = 1,
                            .generation = (uint16_t)coop_tp_generation(games[0].tp)};
        coop_wire_put(&h, d);
        body[0] = COOP_HUB_END, body[1] = COOP_HUB_CLOSED;
        relay_out(r, 0, d, COOP_WIRE_HEADER + COOP_HUB_ENDED_SIZE);
        memcpy(body, (uint8_t[]){COOP_HUB_PEER_LEFT, 1, COOP_HUB_LEFT, 2, 1}, 5);
        relay_out(r, 0, d, COOP_WIRE_HEADER + COOP_HUB_PEER_LEFT_SIZE);
        memcpy(body, (uint8_t[]){COOP_HUB_ALIVE, 1, 1, 0, 1, 0, 0, 0}, 8);
        relay_out(r, 0, d, COOP_WIRE_HEADER + COOP_HUB_ALIVE_ANSWER_SIZE);
        h.kind = COOP_WIRE_STATE, h.src = 1, coop_wire_put(&h, d);
        memcpy(body, message(6500, 48), 48);
        relay_out(r, 0, d, COOP_WIRE_HEADER + 48);
        h.src = 2, h.dst = dst ? 1 : 0, coop_wire_put(&h, d);
        relay_out(r, 1, d, COOP_WIRE_HEADER + 48);
        h.kind = COOP_WIRE_CONTROL, h.dst = 0, coop_wire_put(&h, d);
        body[0] = COOP_HUB_END, put64(body + 1, token), body[COOP_HUB_END_REASON] = COOP_HUB_LEFT;
        relay_out(r, 1, d, COOP_WIRE_HEADER + COOP_HUB_END_SIZE);
    }
    quiet(500);
    CHECK(count(&games[0], COOP_TP_MESSAGE, 0) == before[0] && count(&games[1], COOP_TP_MESSAGE, 0) == before[1],
          "nothing repeated, changed or made up arrived");
    for (int i = 0; i < 2; i++)
        CHECK(!count(&games[i], COOP_TP_ENDED, 0) && !count(&games[i], COOP_TP_PEER_LEFT, 0), "game %d stays", i);
    coop_tp_send(games[0].tp, 2, COOP_WIRE_CARRIER, message(6600, 1400), 1400);
    coop_tp_send(games[1].tp, 1, COOP_WIRE_CARRIER, message(6601, 1400), 1400);
    CHECK(wait_tag(1, 6600, 1) && wait_tag(0, 6601, 1), "and the two still hear each other");
    close_room();
}

static int again[2];                    // joins through relay 0 and 1 that got no answer and were begun again
// The three games agree on a room of three that holds each of them. The seats need not be 1, 2 and 3: a join begun
// again while the hub still holds the seat of the try before it is given the next free one (#658).
static int three_joined(void) {
    unsigned room = coop_tp_roster(games[0].tp), members = 0;
    for (unsigned r = room; r; r &= r - 1) members++;
    if (members != 3) return 0;
    for (int g = 0; g < 3; g++) {
        unsigned self = coop_tp_self(games[g].tp);
        if (coop_tp_roster(games[g].tp) != room || !self || !(room >> (self - 1) & 1)) return 0;
    }
    return 1;
}

// As a player does: a join that got no answer is begun again. So is one told FULL, which is what the hub answers while
// the try before it, from the same address, still has its seat, and one told NOT_SEATED, which a lossy way gets when
// its link did not come up within the hub's seat time.
static int three_or_again(void) {
    for (int i = 0; i < 2; i++) {
        const Seen *end = last(&games[1 + i], COOP_TP_ENDED);
        if (!end || (end->reason != COOP_TP_NO_ANSWER && end->reason != COOP_TP_FULL &&
                     end->reason != COOP_HUB_NOT_SEATED))
            continue;
        coop_tp_close(games[1 + i].tp);
        games[1 + i].n = 0, again[i]++;
        games[1 + i].tp = join_through(i, secret);
    }
    return three_joined();
}

static void test_bad_network(void) {
    // Two joiners, each behind a network that loses, repeats and reorders, and once they are in the room changes bytes
    // too (a byte changed in the key exchange looks like another secret, and ends that try). What arrives arrived whole
    // and once.
    int joined = 0, sent = 0, arrived = 0;
    again[0] = again[1] = 0;
    for (int round = 0; round < 6; round++) {
        open_room(10000);
        relay_open(0), relay_open(1);
        relays[0].drop = relays[1].drop = 2 + 2 * round;
        games[1].tp = join_through(0, secret);
        games[2].tp = join_through(1, secret);
        int ok = 0;
        for (int tries = 0; tries < 4 && !ok; tries++) ok = until(three_or_again);
        CHECK(ok, "three games found each other at %d%%", relays[0].drop);
        if (!ok)
            for (int g = 0; g < 3; g++)
                printf("game %d: roster %x, ended %d\n", g, coop_tp_roster(games[g].tp),
                       last(&games[g], COOP_TP_ENDED) ? last(&games[g], COOP_TP_ENDED)->reason : -1);
        joined += ok;
        if (ok) {
            relays[0].change = relays[1].change = relays[0].drop;
            for (uint32_t i = 0; i < 200; i++) {
                for (int g = 0; g < 3; g++) {
                    unsigned to = coop_tp_self(games[(g + 1) % 3].tp);
                    sent += coop_tp_send(games[g].tp, to, COOP_WIRE_CARRIER, message(7000 + i, 1400), 1400);
                }
                quiet(2);
            }
            quiet(100);
            for (int g = 0; g < 3; g++) {
                for (uint32_t i = 0; i < 200; i++) {
                    CHECK(tagged(&games[g], 7000 + i) <= 1, "a message arrives once at most");
                    arrived += tagged(&games[g], 7000 + i);
                }
                CHECK(!tagged(&games[g], 0xffffffffu), "and as it was sent");
                CHECK(!count(&games[g], COOP_TP_ENDED, 0), "game %d is still in the room", g);
            }
        }
        close_room();
    }
    printf("bad networks: %d of 6 rooms (%d joins begun again), %d of %d packets arrived\n", joined,
           again[0] + again[1], arrived, sent);
    CHECK(arrived > sent / 3, "a good part arrives");
}

static int apart(void) {
    unsigned a = coop_tp_self(games[1].tp), b = coop_tp_self(games[2].tp);
    return !(coop_tp_roster(games[1].tp) >> (b - 1) & 1) && !(coop_tp_roster(games[2].tp) >> (a - 1) & 1);
}

static void test_cut(void) {
    // The way between two joiners is cut and the one to the hub is not: each hears that the other is lost, stays, and
    // hears of it again once the way is there.
    open_room(1200);
    relay_open(0), relay_open(1);
    for (int i = 0; i < 2; i++)
        games[1 + i].tp = coop_tp_open(&(CoopTpConfig){ROOM, .port = (uint16_t)plat_udp_port(relays[i].near),
                                                       .alive_ms = 100, .loss_ms = 1200});
    CHECK(until(three_joined), "three games, two of them by relays");
    unsigned other = coop_tp_self(games[2].tp);
    relays[0].cut_between = other;
    CHECK(until(apart), "two members that cannot hear each other are told so");
    CHECK(last(&games[1], COOP_TP_PEER_LEFT)->reason == COOP_HUB_LOST &&
              last(&games[2], COOP_TP_PEER_LEFT)->reason == COOP_HUB_LOST, "with the reason: lost");
    quiet(2500);                                        // links begun anew fail too
    CHECK(coop_tp_roster(games[0].tp) == 7 && !count(&games[0], COOP_TP_PEER_LEFT, 0), "the creator has both");
    relays[0].cut_between = 0;
    CHECK(until(three_joined), "and they find each other again");
    coop_tp_send(games[1].tp, other, COOP_WIRE_CARRIER, message(8000, 1400), 1400);
    CHECK(wait_tag(2, 8000, 1), "and hear each other");

    // A joiner whose way is cut altogether: it ends with no answer, the others lose it.
    unsigned gone = coop_tp_self(games[1].tp);
    relays[0].cut = 1;
    CHECK(wait_event(1, COOP_TP_ENDED, 0, 1) && last(&games[1], COOP_TP_ENDED)->reason == COOP_TP_NO_ANSWER,
          "a joiner that is cut off ends: no answer");
    CHECK(wait_event(0, COOP_TP_PEER_LEFT, gone, 1) && wait_event(2, COOP_TP_PEER_LEFT, gone, 2), "the others lose it");

    // The creator closes: the one that is left hears it through its link.
    coop_tp_close(games[0].tp);
    games[0].tp = NULL;
    CHECK(wait_event(2, COOP_TP_ENDED, 0, 1) && last(&games[2], COOP_TP_ENDED)->reason == COOP_HUB_CLOSED,
          "the room's end is heard through a relay");
    close_room();

    // What open refuses on this backend.
    CHECK(!coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_DTLS, .create = 1, .capacity = 2}), "no secret");
    CHECK(!coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_DTLS, .secret = secret, .create = 1, .capacity = 2,
                                        .secret_size = COOP_LINK_SECRET_MAX + 1}),
          "a secret too long");
    CHECK(!coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_DTLS, .secret = "x", .secret_size = 1, .port = 1}),
          "joining needs an address");
}

// The creator falls silent: killed, or its network gone. Nobody is told anything, and each link would run out on its own
// clock. Every joiner must end with no answer and every member still in the room, so that all of them name the same
// next creator. With games that only keep their links alive, and with games that send every 33 ms.
static int silent_joiners;
static int all_see_all(void) {
    for (int i = 0; i <= silent_joiners; i++)
        if (count(&games[i], COOP_TP_PEER_JOINED, 0) != silent_joiners) return 0;
    return 1;
}
static int all_ended(void) {
    for (int i = 1; i <= silent_joiners; i++)
        if (!count(&games[i], COOP_TP_ENDED, 0)) return 0;
    return 1;
}
static void send_around(void) {
    for (int i = 1; i <= silent_joiners; i++)
        for (unsigned id = 1; id <= (unsigned)silent_joiners + 1; id++)
            if (id != coop_tp_self(games[i].tp)) coop_tp_send(games[i].tp, id, COOP_WIRE_CARRIER, message(8100, 40), 40);
}
static void test_creator_silent(void) {
    for (int traffic = 0; traffic < 2; traffic++) {
        for (silent_joiners = 2; silent_joiners <= 3; silent_joiners++) {
            open_room(1200);
            for (int i = 0; i < silent_joiners; i++) {
                relay_open(i);
                games[1 + i].tp = coop_tp_open(&(CoopTpConfig){ROOM, .port = (uint16_t)plat_udp_port(relays[i].near),
                                                               .alive_ms = 100, .loss_ms = 1200});
            }
            CHECK(until(all_see_all), "%d games, every link up", silent_joiners + 1);
            for (int k = 0; k < 10; k++) {
                if (traffic) send_around();
                quiet(33);
            }
            for (int i = 0; i < silent_joiners; i++) relays[i].cut = 1;
            uint64_t t0 = plat_now_ms();
            while (!all_ended() && plat_now_ms() - t0 < 5000) {
                if (traffic) send_around();
                quiet(33);
            }
            for (int i = 1; i <= silent_joiners; i++) {
                const Seen *end = last(&games[i], COOP_TP_ENDED);
                CHECK(end && end->reason == COOP_TP_NO_ANSWER && !count(&games[i], COOP_TP_PEER_LEFT, 0),
                      "%d games%s, game %d: ends with no answer (%d) and lost no member first (%d)",
                      silent_joiners + 1, traffic ? ", sending" : "", i, end ? end->reason : -1,
                      count(&games[i], COOP_TP_PEER_LEFT, 0));
            }
            close_room();
        }
    }
}

// A joiner that was given several addresses: nobody at the first, someone who is no hub at the second, the room at the
// third. And the same with nobody anywhere.
static void test_addresses(void) {
    uint8_t in[COOP_TP_DATAGRAM], end[COOP_WIRE_HEADER + COOP_HUB_ENDED_SIZE];
    PlatUdp *nobody = plat_udp_open(PLAT_UDP_LOCALHOST, 0, 0), *other = plat_udp_open(PLAT_UDP_LOCALHOST, 0, 0);
    CoopWireHeader h = {.version = COOP_WIRE_VERSION, .kind = COOP_WIRE_CONTROL, .parts = 1};
    CHECK(nobody && other, "two sockets that are no hub");
    if (!nobody || !other) return;
    coop_wire_put(&h, end);
    end[COOP_WIRE_HEADER] = COOP_HUB_END, end[COOP_WIRE_HEADER + 1] = COOP_HUB_CLOSED;
    for (int there = 1; there >= 0; there--) {
        open_room(1500);
        uint64_t second = plat_udp_address(PLAT_UDP_LOCALHOST, plat_udp_port(other)), from;
        if (!there) coop_tp_close(games[0].tp), games[0].tp = NULL;
        games[1].tp = coop_tp_open(&(CoopTpConfig){ROOM, .port = plat_udp_port(nobody), .alive_ms = 100, .loss_ms = 800,
                                                   .also = {second, plat_udp_address(PLAT_UDP_LOCALHOST,
                                                                                     (uint16_t)port)}});
        // the one that is no hub is heard first: its END and its noise count for nothing
        CHECK(plat_udp_recv(other, &from, in, sizeof in, 2000) > 0, "HELLO went to the second address too");
        plat_udp_send(other, from, end, sizeof end);
        plat_udp_send(other, from, in, 40);
        if (there) {
            CHECK(wait_event(1, COOP_TP_PEER_JOINED, 1, 1) && wait_event(0, COOP_TP_PEER_JOINED, 2, 1),
                  "the room at the third address is joined");
            CHECK(coop_tp_port(games[1].tp) == port, "and is the hub from then on");
            while (plat_udp_recv(other, &from, in, sizeof in, 0) > 0) {}
            coop_tp_send(games[1].tp, 1, COOP_WIRE_CARRIER, message(9000, 1400), 1400);
            CHECK(wait_tag(0, 9000, 1) && plat_udp_recv(other, &from, in, sizeof in, 300) == 0,
                  "only it hears anything more");
        } else {
            CHECK(wait_event(1, COOP_TP_ENDED, 0, 1) && last(&games[1], COOP_TP_ENDED)->reason == COOP_TP_NO_ANSWER,
                  "with nobody at any of them: no answer");
        }
        close_room();
    }
    plat_udp_close(nobody), plat_udp_close(other);
}

// Every network of this computer, as a room for other computers is opened.
static void test_every_network(void) {
    games[0].tp = coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_DTLS, .secret = secret, .secret_size = 8,
                                               .create = 1, .capacity = 2, .alive_ms = 100, .loss_ms = 1500,
                                               .hold_ms = 300});
    CHECK(games[0].tp, "a room on every network opened");
    port = coop_tp_port(games[0].tp);
    games[1].tp = join_room();
    CHECK(wait_event(1, COOP_TP_PEER_JOINED, 1, 1) && wait_event(0, COOP_TP_PEER_JOINED, 2, 1), "and is joined");
    // and at the address other computers of the network reach it at, when there is a network
    uint32_t own = plat_udp_own_ip4();
    if (own) {
        coop_tp_close(games[1].tp);
        games[1].tp = NULL, games[1].n = 0;                 // quiet() polls every game that has one
        quiet(500);
        games[1].tp = coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_DTLS, .secret = secret, .secret_size = 8,
                                                   .ip4 = own, .port = (uint16_t)port, .alive_ms = 100,
                                                   .loss_ms = 5000});
        CHECK(wait_event(1, COOP_TP_PEER_JOINED, 1, 1), "and at the network's own address");
    }
    close_room();
}

static void game_leaves(void) {
    coop_tp_close(games[3].tp);
    games[3].tp = NULL, games[3].n = 0;
    quiet(500);
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    int dtls = argc > 1 && !strcmp(argv[1], "dtls");
    if (dtls) backend = COOP_TP_DTLS;
    if (argc > 2) dice_state += (uint32_t)atoi(argv[2]) * 7919u;
    plat_crash_hook(crashed);
#define RUN(when, test) if (!failures && (when)) step = #test, test()
    RUN(1, test_room);
    RUN(1, test_messages);
    RUN(1, test_budget);
    RUN(!dtls, test_hub_checks);
    RUN(dtls, game_leaves);
    RUN(1, test_loading_game);
    RUN(1, test_overflow);
    RUN(1, test_end);
    RUN(!dtls, test_fake_hub);
    RUN(dtls, test_every_network);
    RUN(dtls, test_addresses);
    RUN(dtls, test_secret);
    RUN(dtls, test_liar);
    RUN(dtls, test_on_the_way);
    RUN(dtls, test_bad_network);
    RUN(dtls, test_cut);
    RUN(dtls, test_creator_silent);
    step = "closing";
    plat_udp_close(fake.socket);
    for (int i = 0; i < GAMES + 2; i++) coop_tp_close(games[i].tp);
    printf("coop_transport_check %s: %d checks, %d failures\n", dtls ? "dtls" : "loopback", checks, failures);
    return failures != 0;
}
