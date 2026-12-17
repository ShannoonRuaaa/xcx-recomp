# The co-op pair link

The encrypted connection between two members of a room. It is the part of the `dtls` backend (issue #396, step 5a)
that needs no socket: the two prove to each other that they hold the room's secret, and from then on what one sends
only the other can read, and nobody can change it or send it twice. The code is `runtime/coop_link.c`
(`coop_link.h`); the cryptography is all Mbed TLS ([deps/mbedtls](../../deps/mbedtls/README.md)). Nothing in the game
uses it yet; the transport ([transport.md](transport.md)) is its user in the next step.

## What it is

DTLS 1.2 with one cipher suite, `TLS-ECJPAKE-WITH-AES-128-CCM-8`. EC J-PAKE is a password-authenticated key exchange:
neither a recorded exchange nor one answered by an impostor lets anyone test guesses of the secret afterwards. Every
guess costs one live exchange with a member, so a short secret (eight letters and digits, 40 bits) is enough as long
as the backend limits failed exchanges per source.

| | |
|---|---|
| Roles | The lower peer id waits (DTLS server), the higher one calls |
| Password of the exchange | SHA-256 of a label, the two peer ids, the room's generation and the secret |
| One datagram | at most 1,184 bytes: the transport's 1,200 less the 16-byte header in front |
| One message | at most 1,155 bytes; protecting it adds 29 (record header 13, nonce 8, tag 8) |
| Replay | DTLS's own window: a datagram seen before is dropped |
| Loss | messages are not repeated; only the exchange at the start is |
| Cost | 6 ms for both ends of one exchange, 1.5 µs to protect a full message (one Windows computer, -O2) |

**Why the ids and the generation are in the password.** Every pair of a room has the same secret. Without the ids,
someone between the members could connect A's link for B with A's link for C, or with C's link for A, and both ends
would come up believing the wrong name. With them such a pair derives different keys and is refused. A link of one
generation cannot meet one of the next, for the same reason.

## The interface

`coop_link_open` makes a link for one pair, `coop_link_receive` takes a datagram, `coop_link_tick` passes time,
`coop_link_send` protects a message, `coop_link_close` frees it and wipes the keys. The caller brings the time, the
random source and a function that sends a datagram, so a link can be tested with both ends in one process.

| State | Meaning | What the caller does |
|---|---|---|
| `CONNECTING` | the exchange is under way. The waiting end stays here until someone calls | gives it a time limit (the hub's `seat_ms`) |
| `UP` | messages of the full size can be sent | |
| `REFUSED` | the other end holds another secret, or another view of who the two are | counts it against the source |
| `BROKEN` | no answer in 7.5 s, or an exchange that could not be finished | may open another link |

The calling end repeats an unanswered step after 0.5, 1, 2 and 4 seconds.

Until the keys are there nothing can tell a forged datagram from the peer's, so someone who can send from the peer's
address can make an exchange end as `REFUSED` or `BROKEN`. They cannot make it come up. Once a link is up, no datagram
without the keys changes its state.

## Two things the library needs from us

- **Only whole records.** Mbed TLS 3.6.8 takes a datagram apart into records and skips one from another epoch. When
  fewer than 13 bytes follow the skipped record, it keeps them and fails every later read with an internal error
  (`mbedtls_ssl_fetch_input`). A single forged datagram would end a link that way, so `coop_link_receive` drops a
  datagram that is not whole records from end to end. What the library sends always is.
- **The size after losses.** When a step of the exchange is lost twice in a row the library goes over to datagrams of
  508 bytes, and the waiting end keeps that limit for messages too until it gets a first protected record. So the
  waiting end is `UP` only when a full message fits, and the calling end sends an empty record every 250 ms until it
  hears a message.

## What the backend adds

- Which datagrams belong to which link: one link per other member, opened again when the seat's number changes.
- The header's fields inside the protected message. The 16-byte header travels in the clear because the hub routes by
  it, so the receiver must compare it with what the link protected ([wire.md](wire.md)).
- The limit on failed exchanges per source, and the time limit on a provisional seat ([hub.md](hub.md)).
- The room's secret, from the invite.

## Test

`tests/coop_link_test.py` builds `tests/coop_link_check.c` at `-O0` and `-O2`, with two ends in one process and a
network of its own. Messages of every size from 1 byte to the longest; another secret, generation or pair refused at
both ends; a datagram with each of its bytes altered, cut short at every length, repeated, or sent back; two messages
in one datagram; 40,000 forged datagrams against a link that is up; no answer; the last step lost; 150 links over
networks that lose, repeat, alter and shuffle up to 30% of the datagrams, where every message arrives as it was sent
and at most once; 3,000 exchanges fed with noise, none of which comes up. The secret appears in no datagram.
