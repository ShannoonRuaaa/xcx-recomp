// The co-op pair link: the encrypted connection between two members of a room (docs/sim-online/link.md). The two prove
// to each other that they hold the room's secret, without sending it, and from then on everything one protects only
// the other can read, and nobody can change it or send it twice. DTLS 1.2 with the EC J-PAKE key exchange, all of it
// by Mbed TLS (deps/mbedtls).
//
// Nothing here opens a socket, starts a thread or reads a clock: the caller hands over each datagram and the time, and
// gets datagrams to send through one function. The functions of one link are called by one thread at a time.
#ifndef COOP_LINK_H
#define COOP_LINK_H

#include <stddef.h>
#include <stdint.h>

#include "coop_wire.h"

enum {
    COOP_LINK_DATAGRAM = 1200 - COOP_WIRE_HEADER,   // the longest datagram it sends or takes: the transport's, less
                                                    // the header in front of it
    COOP_LINK_OVERHEAD = 29,                        // what protecting a message adds: record header, nonce, tag
    COOP_LINK_MESSAGE = COOP_LINK_DATAGRAM - COOP_LINK_OVERHEAD,
    COOP_LINK_SECRET_MAX = 64,
};

enum {
    COOP_LINK_CONNECTING = 1,
    COOP_LINK_UP,
    COOP_LINK_REFUSED,   // the other side holds another secret, or another view of who the two are
    COOP_LINK_BROKEN,    // no answer in time, or an exchange that could not be finished. Another link may work
};

typedef struct {
    uint8_t self, peer;        // peer ids, 1 to COOP_MAX_PEERS. The lower one waits, the higher one calls
    uint16_t generation;       // the room's
    const void *secret;        // read during coop_link_open only
    size_t secret_size;        // 1 to COOP_LINK_SECRET_MAX
    // Sends one datagram to the peer. It may be lost, and it is valid only during the call. Called from inside
    // coop_link_receive, coop_link_tick and coop_link_send; it must not call back into the link.
    void (*send)(void *context, const uint8_t *datagram, size_t size);
    int (*random)(void *out, size_t size);   // the OS's random source; 1 on success (plat_random)
    void *context;                           // send's first argument
} CoopLinkConfig;

typedef struct CoopLink CoopLink;

// A link that has sent nothing yet. NULL for a config that names no pair, or when memory or the random source fails.
CoopLink *coop_link_open(const CoopLinkConfig *config, uint64_t now_ms);
void coop_link_close(CoopLink *link);   // frees it and wipes its keys; the peer is not told
int coop_link_state(const CoopLink *link);

// Time passing: begins the call and repeats what was not answered. About every 50 ms.
// The waiting end learns from the calling end's first protected record that both are up; until the calling end hears a
// message it sends an empty record for that, every 250 ms.
void coop_link_tick(CoopLink *link, uint64_t now_ms);

// One datagram that came for this link. Returns the size of the message it held, now in out, or 0: it was part of the
// connecting, or it was dropped (altered, from someone else, or seen before).
size_t coop_link_receive(CoopLink *link, const uint8_t *datagram, size_t size, uint64_t now_ms,
                         uint8_t out[COOP_LINK_MESSAGE]);

// Protects one message and sends it as one datagram. 0 when the link is not up or the message is empty or longer than
// COOP_LINK_MESSAGE. Whether it arrives is not known.
int coop_link_send(CoopLink *link, const void *message, size_t size);

#endif
