// runtime/coop_link.c, two ends in one process with a network between them that loses, repeats, reorders and alters
// datagrams as a test asks. Time and randomness are the test's own, so every run is the same. Run by
// tests/coop_link_test.py.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "coop_link.h"

enum { WIRE = 512, GENERATION = 0x1234 };

static unsigned checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static uint64_t seed = 1;
static uint32_t dice(void) {    // splitmix64
    uint64_t z = seed += 0x9e3779b97f4a7c15ull;
    z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ z >> 27) * 0x94d049bb133111ebull;
    return (uint32_t)(z >> 32);
}

static int random_works = 1;
static int test_random(void *out, size_t size) {
    for (size_t i = 0; i < size; i++) ((uint8_t *)out)[i] = (uint8_t)dice();
    return random_works;
}

typedef struct {
    size_t size;
    uint8_t bytes[COOP_LINK_DATAGRAM];
} Datagram;

// An end of the link and what is on its way to the other end.
typedef struct {
    CoopLink *link;
    Datagram out[WIRE];
    unsigned count;
} End;

static End a, b;        // a waits (the lower id), b calls
static uint64_t now;
static const char secret[] = "K7QX2M9D";

static void sent(void *context, const uint8_t *datagram, size_t size) {
    End *e = context;
    CHECK(size && size <= COOP_LINK_DATAGRAM);
    CHECK(e->count < WIRE);
    for (size_t i = 0; i + sizeof secret - 1 <= size; i++) CHECK(memcmp(datagram + i, secret, sizeof secret - 1));
    e->out[e->count].size = size;
    memcpy(e->out[e->count++].bytes, datagram, size);
}

static CoopLinkConfig config(End *e, unsigned self, unsigned peer) {
    return (CoopLinkConfig){.self = (uint8_t)self, .peer = (uint8_t)peer, .generation = GENERATION, .secret = secret,
                            .secret_size = sizeof secret - 1, .send = sent, .random = test_random, .context = e};
}

static void open_end(End *e, const CoopLinkConfig *c) {
    coop_link_close(e->link);
    e->count = 0;
    e->link = coop_link_open(c, now);
    CHECK(e->link && coop_link_state(e->link) == COOP_LINK_CONNECTING);
}

static void open_pair(void) {
    CoopLinkConfig one = config(&a, 1, 2), two = config(&b, 2, 1);
    open_end(&a, &one), open_end(&b, &two);
}

// Hands `to` everything `from` sent, in order. Returns the size of the last message that came out of it.
static size_t carry(End *from, End *to, uint8_t *message) {
    static Datagram taken[WIRE];
    unsigned n = from->count;
    size_t got = 0;
    memcpy(taken, from->out, n * sizeof *taken);
    from->count = 0;
    for (unsigned i = 0; i < n; i++) {
        size_t size = coop_link_receive(to->link, taken[i].bytes, taken[i].size, now, message);
        if (size) got = size;
    }
    return got;
}

static int connecting(void) {
    return coop_link_state(a.link) == COOP_LINK_CONNECTING || coop_link_state(b.link) == COOP_LINK_CONNECTING;
}

static void run(unsigned ms) {
    uint8_t message[COOP_LINK_MESSAGE];
    for (uint64_t end = now + ms; now < end && connecting(); now += 10) {
        coop_link_tick(a.link, now), coop_link_tick(b.link, now);
        CHECK(!carry(&b, &a, message) && !carry(&a, &b, message));
    }
}

static void up(void) {
    open_pair();
    run(1000);
    CHECK(coop_link_state(a.link) == COOP_LINK_UP && coop_link_state(b.link) == COOP_LINK_UP);
    a.count = b.count = 0;
}

static void configs(void) {
    CoopLinkConfig good = config(&a, 1, 2), c;
    CHECK((c = good, c.self = 0, !coop_link_open(&c, 0)));
    CHECK((c = good, c.peer = COOP_MAX_PEERS + 1, !coop_link_open(&c, 0)));
    CHECK((c = good, c.peer = 1, !coop_link_open(&c, 0)));
    CHECK((c = good, c.secret = NULL, !coop_link_open(&c, 0)));
    CHECK((c = good, c.secret_size = 0, !coop_link_open(&c, 0)));
    CHECK((c = good, c.secret_size = COOP_LINK_SECRET_MAX + 1, !coop_link_open(&c, 0)));
    CHECK((c = good, c.send = NULL, !coop_link_open(&c, 0)));
    CHECK((c = good, c.random = NULL, !coop_link_open(&c, 0)));
    coop_link_close(NULL);
}

static void messages(void) {
    uint8_t message[COOP_LINK_MESSAGE + 1], got[COOP_LINK_MESSAGE];
    open_pair();
    CHECK(!coop_link_send(a.link, "early", 5) && !coop_link_send(b.link, "early", 5));
    up();
    for (size_t size = 1; size <= COOP_LINK_MESSAGE; size++) {
        End *from = size & 1 ? &a : &b, *to = size & 1 ? &b : &a;
        for (size_t i = 0; i < size; i++) message[i] = (uint8_t)dice();
        CHECK(coop_link_send(from->link, message, size));
        CHECK(from->count == 1 && from->out[0].size == size + COOP_LINK_OVERHEAD);
        // Only the other end gets it out, and what is on the wire is not the message.
        if (size >= 16) CHECK(memcmp(from->out[0].bytes + COOP_LINK_OVERHEAD - 8, message, 16));
        CHECK(carry(from, to, got) == size && !memcmp(got, message, size));
    }
    CHECK(!coop_link_send(a.link, message, 0) && !coop_link_send(a.link, message, COOP_LINK_MESSAGE + 1));
    CHECK(!a.count);
}

static void mismatch(CoopLinkConfig one, CoopLinkConfig two) {
    open_end(&a, &one), open_end(&b, &two);
    run(20000);
    CHECK(coop_link_state(a.link) == COOP_LINK_REFUSED && coop_link_state(b.link) == COOP_LINK_REFUSED);
    CHECK(!coop_link_send(a.link, "x", 1) && !coop_link_send(b.link, "x", 1));
}

static void refusals(void) {
    CoopLinkConfig one = config(&a, 1, 2), two = config(&b, 2, 1), c;
    c = two, c.secret = "K7QX2M9E", mismatch(one, c);
    c = two, c.secret_size--, mismatch(one, c);
    c = two, c.generation++, mismatch(one, c);
    // The same secret and another pair: peer 3's call to peer 2 led to peer 1, and to peer 3's own waiting end.
    c = config(&b, 3, 2), mismatch(one, c);
    one = config(&a, 3, 4), mismatch(one, config(&b, 3, 1));
}

static void altered_and_repeated(void) {
    uint8_t got[COOP_LINK_MESSAGE], bad[COOP_LINK_DATAGRAM + 1] = {0};
    up();
    CHECK(coop_link_send(a.link, "a message", 9) && a.count == 1);
    Datagram d = a.out[0];
    for (size_t i = 0; i < d.size; i++) {
        memcpy(bad, d.bytes, d.size);
        bad[i] ^= (uint8_t)(1 + dice() % 255);
        CHECK(!coop_link_receive(b.link, bad, d.size, now, got));
        CHECK(!coop_link_receive(b.link, d.bytes, i, now, got));
    }
    CHECK(coop_link_receive(b.link, d.bytes, d.size, now, got) == 9 && !memcmp(got, "a message", 9));
    CHECK(!coop_link_receive(b.link, d.bytes, d.size, now, got));       // seen before
    CHECK(!coop_link_receive(a.link, d.bytes, d.size, now, got));       // its own, sent back to it
    CHECK(!coop_link_receive(b.link, bad, sizeof bad, now, got));       // longer than any
    // Two messages glued into one datagram: the first counts, and nothing of the second comes out later.
    a.count = 0;
    CHECK(coop_link_send(a.link, "one", 3) && coop_link_send(a.link, "two", 3));
    memcpy(bad, a.out[0].bytes, a.out[0].size), memcpy(bad + a.out[0].size, a.out[1].bytes, a.out[1].size);
    CHECK(coop_link_receive(b.link, bad, a.out[0].size + a.out[1].size, now, got) == 3 && !memcmp(got, "one", 3));
    a.count = 0;
    CHECK(coop_link_send(a.link, "three", 5) && carry(&a, &b, got) == 5 && !memcmp(got, "three", 5));
    // From someone without the keys: an alert that ends a connection, noise, and the first call of a new link.
    CoopLinkConfig c = config(&b, 2, 1);
    static const uint8_t alert[] = {21, 254, 253, 0, 0, 0, 0, 0, 0, 0, 9, 0, 2, 2, 40};
    CHECK(!coop_link_receive(a.link, alert, sizeof alert, now, got));
    for (int i = 0; i < 40000; i++) {
        size_t n = 1 + dice() % COOP_LINK_DATAGRAM;
        test_random(bad, n);
        if (i & 1) bad[0] = (uint8_t)(20 + dice() % 4), bad[1] = 254, bad[2] = 253, bad[3] = 0, bad[4] = i >> 1 & 1;
        // every other one of those with a length that fits, or leaves a few bytes after the record
        size_t tail = i & 8 ? dice() % 16 : 0;
        if ((i & 5) == 5 && n > 13 + tail) {
            size_t length = n - 13 - tail;
            bad[11] = (uint8_t)(length >> 8), bad[12] = (uint8_t)length;
        }
        CHECK(!coop_link_receive(a.link, bad, n, now, got) && coop_link_state(a.link) == COOP_LINK_UP);
    }
    b.count = 0;
    CHECK(coop_link_send(b.link, "still", 5) && carry(&b, &a, got) == 5 && !memcmp(got, "still", 5));
    coop_link_close(b.link), b.link = NULL;
    open_end(&b, &c);
    coop_link_tick(b.link, now);
    CHECK(b.count && !carry(&b, &a, got) && coop_link_state(a.link) == COOP_LINK_UP);
}

static void silence(void) {
    uint64_t began = now;
    open_pair();
    while (coop_link_state(b.link) == COOP_LINK_CONNECTING && now < began + 60000) {
        coop_link_tick(a.link, now), coop_link_tick(b.link, now);
        now += 10;
    }
    CHECK(coop_link_state(b.link) == COOP_LINK_BROKEN && now - began >= 7000 && now - began <= 8000);
    CHECK(b.count == 4 && !a.count);                                    // the call, and three repeats
    CHECK(coop_link_state(a.link) == COOP_LINK_CONNECTING);             // it waits as long as its caller lets it
    CoopLinkConfig c = config(&b, 2, 1);
    open_end(&b, &c);
    run(1000);
    CHECK(coop_link_state(a.link) == COOP_LINK_UP && coop_link_state(b.link) == COOP_LINK_UP);
    // A clock that steps back is no time passed, and a random source that fails opens no working link.
    coop_link_tick(a.link, 0);
    CHECK(coop_link_state(a.link) == COOP_LINK_UP);
    random_works = 0;
    CoopLink *link = coop_link_open(&c, now);
    if (link) {
        b.count = 0;
        coop_link_tick(link, now);
        CHECK(coop_link_state(link) == COOP_LINK_BROKEN && !b.count);
        coop_link_close(link);
    }
    random_works = 1;
}

// The waiting end is up as soon as it sent its last flight. When that is lost the calling end asks again, and the
// waiting end, up and sending already, answers.
static void last_flight_lost(void) {
    uint8_t got[COOP_LINK_MESSAGE];
    open_pair();
    while (coop_link_state(a.link) != COOP_LINK_UP) {
        coop_link_tick(b.link, now);
        carry(&b, &a, got);
        if (coop_link_state(a.link) == COOP_LINK_UP) break;
        carry(&a, &b, got);
        CHECK((now += 10) < 1u << 30);
    }
    a.count = 0;                                                        // lost
    CHECK(coop_link_state(b.link) == COOP_LINK_CONNECTING && coop_link_send(a.link, "before", 6));
    CHECK(!carry(&a, &b, got));
    run(2000);
    CHECK(coop_link_state(b.link) == COOP_LINK_UP);
    CHECK(coop_link_send(a.link, "after", 5) && carry(&a, &b, got) == 5 && !memcmp(got, "after", 5));
    CHECK(coop_link_send(b.link, "back", 4) && carry(&b, &a, got) == 4 && !memcmp(got, "back", 4));
}

// One direction of a bad network: each datagram is lost, repeated or altered now and then, and they arrive shuffled.
static unsigned arrived, came_up;
static uint8_t seen[2][4096];
static void bad_network(End *from, End *to, unsigned percent) {
    static Datagram taken[2 * WIRE];
    uint8_t got[COOP_LINK_MESSAGE];
    unsigned n = 0, side = to == &b;
    for (unsigned i = 0; i < from->count; i++) {
        if (dice() % 100 < percent) continue;
        taken[n++] = from->out[i];
        if (dice() % 100 < percent) taken[n++] = from->out[i];
        if (dice() % 100 < percent) taken[n] = from->out[i], taken[n].bytes[dice() % taken[n].size] ^= 1, n++;
    }
    from->count = 0;
    for (unsigned i = n; i > 1; i--) {
        unsigned k = dice() % i;
        Datagram d = taken[i - 1];
        taken[i - 1] = taken[k], taken[k] = d;
    }
    for (unsigned i = 0; i < n; i++) {
        size_t size = coop_link_receive(to->link, taken[i].bytes, taken[i].size, now, got);
        if (!size) continue;
        unsigned number = got[0] | (unsigned)got[1] << 8;
        CHECK(size >= 3 && number < 4096 && got[2] == side && !seen[side][number]);     // one that was sent, once
        for (size_t k = 3; k < size; k++) CHECK(got[k] == (uint8_t)(number + k));
        seen[side][number] = 1;
        arrived++;
    }
}

static void bad_networks(void) {
    unsigned sends = 0;
    for (unsigned round = 0; round < 150; round++) {
        unsigned percent = round % 4 * 10;
        memset(seen, 0, sizeof seen);
        open_pair();
        for (unsigned tries = 0; connecting(); now += 50) {
            coop_link_tick(a.link, now), coop_link_tick(b.link, now);
            bad_network(&b, &a, percent), bad_network(&a, &b, percent);
            // An altered datagram may end an exchange: until the keys are there, nothing can tell it from the peer's.
            // Both ends then begin again, as the caller of a link does.
            if (coop_link_state(a.link) >= COOP_LINK_REFUSED || coop_link_state(b.link) >= COOP_LINK_REFUSED) {
                CHECK(percent && ++tries < 200);
                open_pair();
            }
        }
        came_up++;
        for (unsigned number = 0; number < 200; number++) {
            uint8_t message[COOP_LINK_MESSAGE];
            size_t size = 3 + dice() % (COOP_LINK_MESSAGE - 2);
            for (unsigned side = 0; side < 2; side++) {
                message[0] = (uint8_t)number, message[1] = (uint8_t)(number >> 8), message[2] = (uint8_t)side;
                for (size_t k = 3; k < size; k++) message[k] = (uint8_t)(number + k);
                CHECK(coop_link_send(side ? a.link : b.link, message, size));
                sends++;
            }
            if (number % 8 == 7) bad_network(&b, &a, percent), bad_network(&a, &b, percent), now += 20;
        }
        CHECK(coop_link_state(a.link) == COOP_LINK_UP && coop_link_state(b.link) == COOP_LINK_UP);
        if (!percent) CHECK(arrived == sends);
        CHECK(arrived * 10 >= sends * 6);
        arrived = sends = 0;
    }
}

// Whatever arrives while it is connecting: the link may end, and it never comes up or hands out a message.
static void noise_while_connecting(void) {
    uint8_t got[COOP_LINK_MESSAGE], bytes[COOP_LINK_DATAGRAM];
    for (unsigned round = 0; round < 3000; round++) {
        open_pair();
        coop_link_tick(b.link, now);
        if (round & 1) carry(&b, &a, got);
        End *to = round & 2 ? &a : &b;
        Datagram d = round & 1 ? a.out[0] : b.out[0];
        for (int i = 0; i < 6; i++) {
            size_t n = i & 1 ? d.size : 1 + dice() % COOP_LINK_DATAGRAM;
            if (i & 1) {
                memcpy(bytes, d.bytes, n);
                for (int k = 0; k < 4; k++) bytes[dice() % n] = (uint8_t)dice();
            } else {
                test_random(bytes, n);
                bytes[0] = (uint8_t)(20 + dice() % 4), bytes[1] = 254, bytes[2] = 253, bytes[3] = bytes[4] = 0;
                if (n > 13) bytes[11] = (uint8_t)((n - 13) >> 8), bytes[12] = (uint8_t)(n - 13);
            }
            CHECK(!coop_link_receive(to->link, bytes, n, now, got) && coop_link_state(to->link) != COOP_LINK_UP);
        }
    }
}

int main(void) {
    configs();
    messages();
    refusals();
    altered_and_repeated();
    silence();
    last_flight_lost();
    bad_networks();
    noise_while_connecting();
    coop_link_close(a.link), coop_link_close(b.link);
    printf("%u checks, 0 failed (%u links over bad networks)\n", checks, came_up);
    return 0;
}
