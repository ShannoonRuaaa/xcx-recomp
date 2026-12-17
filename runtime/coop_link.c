// The co-op pair link (coop_link.h, docs/sim-online/link.md): one Mbed TLS DTLS session fed by its caller.
#include "coop_link.h"

#include <stdlib.h>
#include <string.h>

#include "mbedtls/platform_util.h"
#include "mbedtls/sha256.h"
#include "mbedtls/ssl.h"

// An unanswered flight is sent again after 0.5, 1, 2 and 4 seconds; then the link is broken.
enum { RETRY_FIRST_MS = 500, RETRY_LAST_MS = 4000, CONFIRM_MS = 250 };

struct CoopLink {
    CoopLinkConfig config;
    int state;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    const uint8_t *in;          // the datagram being read; NULL once the library took it
    size_t in_size;
    uint64_t now;               // the latest time given
    int timer;                  // the library's retransmission timer runs
    uint64_t intermediate, final;
    int calls;                  // this end is the one that calls
    int heard;                  // a message came: the peer is up
    uint64_t confirmed;         // the calling end: when it last said that it is up
};

static const int SUITES[] = {MBEDTLS_TLS_ECJPAKE_WITH_AES_128_CCM_8, 0};

// ---- what the library calls

static int link_random(void *context, unsigned char *out, size_t size) {
    return ((CoopLink *)context)->config.random(out, size) ? 0 : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

static int link_send(void *context, const unsigned char *bytes, size_t size) {
    CoopLink *link = context;
    link->config.send(link->config.context, bytes, size);
    return (int)size;
}

static int link_take(void *context, unsigned char *out, size_t size) {
    CoopLink *link = context;
    if (!link->in || link->in_size > size) return MBEDTLS_ERR_SSL_WANT_READ;
    memcpy(out, link->in, link->in_size);
    link->in = NULL;
    return (int)link->in_size;
}

static void link_timer_set(void *context, uint32_t intermediate_ms, uint32_t final_ms) {
    CoopLink *link = context;
    link->timer = final_ms != 0;
    link->intermediate = link->now + intermediate_ms;
    link->final = link->now + final_ms;
}

static int link_timer_get(void *context) {
    const CoopLink *link = context;
    if (!link->timer) return -1;
    return link->now >= link->final ? 2 : link->now >= link->intermediate;
}

// ----

// The password of the key exchange: the secret together with who the two are. Every pair of a room uses the same
// secret, so without the ids someone between the members could connect one's link for peer A to another's for peer B,
// or to its own, and both ends would come up.
static int password(const CoopLinkConfig *c, uint8_t out[32]) {
    static const char label[] = "xcx co-op pair link 1";
    uint8_t low = c->self < c->peer ? c->self : c->peer, high = c->self < c->peer ? c->peer : c->self;
    uint8_t text[sizeof label + 4 + COOP_LINK_SECRET_MAX];
    size_t n = sizeof label;
    memcpy(text, label, sizeof label);
    text[n++] = low, text[n++] = high;
    text[n++] = (uint8_t)c->generation, text[n++] = (uint8_t)(c->generation >> 8);
    memcpy(text + n, c->secret, c->secret_size);
    int bad = mbedtls_sha256(text, n + c->secret_size, out, 0);
    mbedtls_platform_zeroize(text, sizeof text);
    return !bad;
}

static int valid(const CoopLinkConfig *c) {
    return c->self >= 1 && c->self <= COOP_MAX_PEERS && c->peer >= 1 && c->peer <= COOP_MAX_PEERS &&
           c->self != c->peer && c->secret && c->secret_size && c->secret_size <= COOP_LINK_SECRET_MAX && c->send &&
           c->random;
}

CoopLink *coop_link_open(const CoopLinkConfig *config, uint64_t now_ms) {
    uint8_t key[32];
    if (!valid(config)) return NULL;
    CoopLink *link = calloc(1, sizeof *link);
    if (!link) return NULL;
    link->config = *config;
    link->now = now_ms;
    link->state = COOP_LINK_CONNECTING;
    link->calls = config->self > config->peer;
    mbedtls_ssl_init(&link->ssl);
    mbedtls_ssl_config_init(&link->conf);
    int role = link->calls ? MBEDTLS_SSL_IS_CLIENT : MBEDTLS_SSL_IS_SERVER;
    int ok = password(config, key) && !mbedtls_ssl_config_defaults(&link->conf, role, MBEDTLS_SSL_TRANSPORT_DATAGRAM,
                                                                   MBEDTLS_SSL_PRESET_DEFAULT);
    if (ok) {
        mbedtls_ssl_conf_rng(&link->conf, link_random, link);
        mbedtls_ssl_conf_ciphersuites(&link->conf, SUITES);
        mbedtls_ssl_conf_handshake_timeout(&link->conf, RETRY_FIRST_MS, RETRY_LAST_MS);
        ok = !mbedtls_ssl_setup(&link->ssl, &link->conf) &&
             !mbedtls_ssl_set_hs_ecjpake_password(&link->ssl, key, sizeof key);
    }
    if (ok) {
        mbedtls_ssl_set_mtu(&link->ssl, COOP_LINK_DATAGRAM);
        mbedtls_ssl_set_bio(&link->ssl, link, link_send, link_take, NULL);
        mbedtls_ssl_set_timer_cb(&link->ssl, link, link_timer_set, link_timer_get);
    }
    mbedtls_platform_zeroize(key, sizeof key);
    link->config.secret = NULL;     // the caller's, and not needed again
    if (!ok) {
        coop_link_close(link);
        return NULL;
    }
    return link;
}

void coop_link_close(CoopLink *link) {
    if (!link) return;
    mbedtls_ssl_free(&link->ssl);
    mbedtls_ssl_config_free(&link->conf);
    free(link);
}

int coop_link_state(const CoopLink *link) { return link->state; }

// Takes the connecting as far as it goes with the datagram and the time at hand.
static void handshake(CoopLink *link) {
    int r = mbedtls_ssl_handshake(&link->ssl);
    if (r == MBEDTLS_ERR_SSL_INVALID_MAC || r == MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE) {
        // With another secret the two derive different keys. The waiting end notices it first, at the calling end's
        // first protected record, and the library tells the calling end with an alert.
        link->state = COOP_LINK_REFUSED;
    } else if (r && r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE) {
        link->state = COOP_LINK_BROKEN;
    }
}

// The link is up when the exchange is over and a whole message fits a datagram. After a second loss in a row the
// library sends the exchange in datagrams of 508 bytes, and the waiting end keeps to that size until a first protected
// record shows it that the calling end has finished too. The calling end sends one for it, an empty one (confirm).
static void look_whether_up(CoopLink *link) {
    if (link->state == COOP_LINK_CONNECTING && mbedtls_ssl_is_handshake_over(&link->ssl) &&
        mbedtls_ssl_get_max_out_record_payload(&link->ssl) >= COOP_LINK_MESSAGE)
        link->state = COOP_LINK_UP;
}

static void confirm(CoopLink *link) {
    if (link->state != COOP_LINK_UP || !link->calls || link->heard ||
        (link->confirmed && link->now - link->confirmed < CONFIRM_MS))
        return;
    mbedtls_ssl_write(&link->ssl, (const uint8_t *)"", 0);
    link->confirmed = link->now ? link->now : 1;
}

static void time_is(CoopLink *link, uint64_t now_ms) {
    if (now_ms > link->now) link->now = now_ms;
}

void coop_link_tick(CoopLink *link, uint64_t now_ms) {
    time_is(link, now_ms);
    if (link->state == COOP_LINK_CONNECTING) handshake(link);
    look_whether_up(link);
    confirm(link);
}

// 1 when the datagram is nothing but whole records, as everything the library sends is. The library is given no other:
// of a datagram with a record it skips and a few bytes after it, less than a record's header, it keeps those bytes and
// fails every later read with an internal error (mbedtls_ssl_fetch_input), so one forged datagram would end a link.
static int whole_records(const uint8_t *datagram, size_t size) {
    enum { HEADER = 13, LENGTH = 11 };
    size_t at = 0;
    while (size - at >= HEADER) {
        size_t record = HEADER + ((size_t)datagram[at + LENGTH] << 8 | datagram[at + LENGTH + 1]);
        if (record > size - at) return 0;
        at += record;
    }
    return at == size;
}

size_t coop_link_receive(CoopLink *link, const uint8_t *datagram, size_t size, uint64_t now_ms,
                         uint8_t out[COOP_LINK_MESSAGE]) {
    uint8_t more[COOP_LINK_MESSAGE];
    size_t got = 0;
    time_is(link, now_ms);
    if (!size || size > COOP_LINK_DATAGRAM || !whole_records(datagram, size) || link->state >= COOP_LINK_REFUSED)
        return 0;
    link->in = datagram, link->in_size = size;
    if (link->state == COOP_LINK_CONNECTING) handshake(link);
    // Until the library has no more to give: nothing of this datagram may wait in it for the next call. A peer sends
    // one message to a datagram; of several, the first counts.
    while (link->state < COOP_LINK_REFUSED && mbedtls_ssl_is_handshake_over(&link->ssl)) {
        int r = mbedtls_ssl_read(&link->ssl, got ? more : out, COOP_LINK_MESSAGE);
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) break;
        if (r <= 0) link->state = COOP_LINK_BROKEN;     // only the peer itself can cause this
        else if (!got) got = (size_t)r, link->heard = 1;
    }
    look_whether_up(link);
    confirm(link);
    link->in = NULL;
    return got;
}

int coop_link_send(CoopLink *link, const void *message, size_t size) {
    if (link->state != COOP_LINK_UP || !size || size > COOP_LINK_MESSAGE) return 0;
    return mbedtls_ssl_write(&link->ssl, message, size) == (int)size;
}
