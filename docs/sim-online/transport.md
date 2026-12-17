# The co-op transport

The transport is one game's end of a room. It joins the room at the hub, keeps the game in it, sends and receives
whole messages for the layers above, and tells them who the other members are. This page is for whoever writes the
session and roster on top of it, or another backend below it. The code is `runtime/coop_transport.c`
(`coop_transport.h`); the datagram is in [wire.md](wire.md), the hub in [hub.md](hub.md); the plan is issue #396.

The session and roster ([session.md](session.md)) are its user; nothing in the game calls either yet.

## The interface

| The plan's name | Function | What it does |
|---|---|---|
| `tp_open` | `coop_tp_open(config)` | opens the socket, starts the threads, begins to join. Creating a room starts its hub too |
| `tp_send` | `coop_tp_send(tp, dst, kind, bytes, size)` | one message to member `dst`, or `STATE` to every other member with `dst` 0 |
| `tp_budget` | `coop_tp_budget(tp, dst)` | how many more of the game's packets `dst` takes in this pass |
| `tp_poll` | `coop_tp_poll(tp, callback, context)` | hands over what happened since the last call, in order; begins the next pass |
| `tp_close` | `coop_tp_close(tp)` | leaves the room, stops the threads. Not from the poll's callback |

The functions take a handle because a test runs four transports in one process; a game has one.

`coop_tp_poll` reports five things, each once and in the order they happened:

| Event | Meaning |
|---|---|
| `COOP_TP_JOINED` | this game has its seat: its peer id and the creator's (the room's generation is `coop_tp_generation` from then on). The first event, unless the join fails: then `ENDED` (`FULL`, `NO_ANSWER`, or the hub's reason) is the only one |
| `COOP_TP_PEER_JOINED` | another member, by peer id. The members that were there before this game follow its `JOINED` |
| `COOP_TP_PEER_LEFT` | a member left, with the hub's reason (left, lost, kicked); 0 when the hub's notice was lost and the keep-alive's answer showed it |
| `COOP_TP_MESSAGE` | a whole message: sender, kind, bytes, and whether it was sent to all |
| `COOP_TP_ENDED` | the room is over for this game, with the reason. It comes after everything received before the end; nothing follows it, and the poll that reports it returns |

A message is never reported from a member the game has not been told of, or after it was told the member left. A seat
that changes hands between two polls is reported as `PEER_LEFT` then `PEER_JOINED` for the same peer id (the hub's
seating number tells the two members apart), and nothing half-received from the first member meets the second.

Sending is refused, with 0, before `JOINED` was polled, after `ENDED`, to a peer id that is no member, to itself, to
all for anything but `STATE`, for `CONTROL`, and for a message over 4,096 bytes. A 1 says that every datagram of the
message was handed to the OS. Delivery is not promised: the game's packets carry their own acknowledgements, and a
state message that must arrive is repeated by the adapter (issue #396).

## Threads

| Thread | Runs in | Does |
|---|---|---|
| the game's | every game | every `coop_tp_` call; the callback of `coop_tp_poll` |
| `coop transport` | every game | receives, answers the hub, sends the keep-alive, notices a hub that fell silent |
| `coop hub` | the game that created the room | the hub: `coop_hub_receive` for each datagram, `coop_hub_tick` every 50 ms, `coop_hub_close` when the creator closes |

So a game that is loading, and polls nothing for a while, stays in the room, and the hub in it keeps forwarding
between the others. The test holds the creator's game still for twice the loss time while two others exchange packets.

The hub has no lock and needs none: after `coop_tp_open` only the hub's thread touches it. The creator's own game
talks to its hub the way every other does, through its socket.

Between the transport's thread and the game's is one queue of 3,072 entries (received datagrams and room events,
about 3.7 MB), under one lock that is held only to move an entry. 3,072 is what the three other members can send one
game in one pass: (`COOP_MAX_PEERS` - 1) x the budget x the two datagrams of a full packet. Messages are joined on the
game's thread, at the poll. Nothing is queued on the way out: a send goes to the OS in the caller.

If the game does not poll for so long that the queue fills, the oldest datagram is dropped for each new entry and
counted (`coop_tp_overflowed`). A room event is not dropped. When the queue holds nothing but room events (3,072
changes of membership without one poll) the next one cannot be kept, and the game's view of the room could not be made
right again: the room ends for this game with `COOP_TP_OVERRUN`, and the transport tells the hub `END`.

The end of the room is not a queue entry. It is kept as the transport's state with its reason and reported by the
poll that finds the queue empty, so no full queue loses it.

The callback of `coop_tp_poll` may call `coop_tp_send` and `coop_tp_budget`. It does not call `coop_tp_close`, which
frees what the poll is reading; the game closes after the poll that reported `ENDED` has returned.

## Joining and staying

1. The transport says `HELLO` with a random nonce, and again every 250 ms until an answer carries that nonce:
   `WELCOME` (its peer id, token, the roster; the header's generation is the room's), `FULL`, or `CHALLENGE` on a
   backend that sets it, whose cookie goes into the next `HELLO`.
2. The creator's transport opens the hub with its own socket's address and its nonce before the hub's thread starts,
   so it is peer 1 whoever is heard first, and then says `HELLO` like anyone.
3. A member says `ALIVE` every second (`alive_ms`). The answer is the roster with each seat's seating number; a seat
   that appeared, went, or changed its number since the transport last heard becomes `PEER_JOINED` and `PEER_LEFT`
   events. That is how a lost `PEER_JOINED` or `PEER_LEFT` notice is made up for, within a second.
4. What the transport **takes** from the hub counts as hearing from it, by the time of receipt: a control message
   for its nonce or its generation, or a forwarded datagram that passes its filter (below). A datagram from the hub's
   address that it does not take is not a word from its hub; the next room on the same port answers an old room's
   member too. After 10 s (`loss_ms`) without, the room has ended for this game with `COOP_TP_NO_ANSWER`. A join has
   the same time from its beginning, whatever the hub said meanwhile: one that is never answered, or is answered
   `CHALLENGE` each time and never gets a seat, ends the same way. The hub gives up a member it has not heard for the
   same time. Both are well under the roughly 30 s at which the game's reliable channel closes a session by itself.
   `alive_ms` must be less than `loss_ms`; `coop_tp_open` refuses a config where it is not.
5. Closing: a member says `END`; if that is lost the hub notices the silence. The creator's hub says `END` to every
   member, so the room ends for all, as the plan has it for `loopback` and `dtls`.

A joiner that closes before its `WELCOME` arrived cannot say `END`, which needs the token `WELCOME` carries. The hub
then keeps its seat for `loss_ms` and holds it for `hold_ms`, so in a room of two a close and an immediate second
join can be answered `FULL` for that long.

A transport takes control messages only from the hub's address, only for its own nonce or (as a member) its own
generation, and never as a split datagram. Two exceptions, both `END`:

- While joining, an `END` is taken with neither check, so that a joiner whose `WELCOME` was lost still hears the room
  close.
- As a member, an `END` addressed to `dst` 0 is taken whatever its generation. That is the hub's "you hold no seat
  here" (`NOT_MEMBER`), and the hub that says it may be the next room on the port, in another generation: the old
  room's creator crashed or its `END` was lost. The member of the old room hears it on its next `ALIVE`.

A `WELCOME` is taken only if the roster it carries has this game's seat and the creator's.

What the hub forwards is taken only from a member this game knows, not itself, in the room's generation, to this game
or (`STATE`) to all. The hub drops the rest first; the transport checks again because a backend with pair links
receives without a hub in between.

## Splitting and counting

Three numbers, all settings next to each other in `coop_transport.h`:

| Setting | Value | Meaning |
|---|---|---|
| `COOP_TP_PACKET` | 1,400 | the packet capacity the game is told (its backend's answer), what it fills each packet to |
| `COOP_TP_DATAGRAM` | 1,200 | the longest datagram sent, header included. The hub's `datagram_max` is the same number |
| `COOP_TP_BUDGET` | 0x200 | the game's packets one destination takes per pass |
| `COOP_TP_QUEUE` | 3,072 | entries between the transport's thread and the game's: one pass from every other member |
| `COOP_TP_SOCKET_BUFFER` | 3,686,400 | bytes asked of the OS for each socket's receive and send buffer: the same pass |

A message of up to 1,184 bytes is one datagram; a full game packet of 1,400 is two. The sender splits
(`coop_wire_split`), the hub forwards the parts as ordinary datagrams, the receiver joins (`coop_wire_join`).

The sender keeps one sequence and one split id **per destination**, "to all" being a destination of its own, and
continues the sequence from the number `coop_wire_split` reports. The receiver keeps two joiners per member: one for
what that member sent to this game, one for what it sent to all. When a seat gets another member, the counters
towards it and its joiners start again.

## The budget

The game asks its network backend how many packets it may build for a station in a pass, and stops a player's
movement from being sent when the answer is too small (issue #396, "Budget"). `coop_tp_budget(dst)` is that answer:
0x200, the original's own number, less the `CARRIER` messages sent to `dst` since the last poll. A split packet
counts once: the budget is in the game's packets, not in datagrams. `STATE` and `LINK` do not count. For a peer id
that is no member the answer is 0.

A backend with a real limit (a relay's rate, a congested link) answers less; the interface does not change.

## The `loopback` backend

UDP on 127.0.0.1, for games on one computer. The hub listens on the room's port (given, or picked by the OS and read
back with `coop_tp_port`); every transport, the creator's included, has a socket on a port the OS picks. Both are
bound to 127.0.0.1, so nothing off the computer reaches them.

- **Sender.** The hub binds a peer id to the address its `HELLO` came from and drops a datagram whose `src` is not
  that seat's. On this backend that check is the proof of the sender: a transport takes `src` as the sender of what
  the hub forwards. A backend with pair links takes the sender from the link instead.
- **Replay.** None is filtered. Another program on the same computer can send to the ports; the computer's own
  programs are trusted here, as they are with the game's saves. Between two sessions, whatever program holds the
  room's port is the hub to a joiner. While a room is up, its sockets ask Windows for the port exclusively
  (`SO_EXCLUSIVEADDRUSE`), so no second program binds it beside the hub; Linux refuses a second bind by default.
- **`challenge` and `confirm_seats`** are off: an address on 127.0.0.1 cannot be made up from outside, and there is no
  pair link to wait for.
- **Loss.** The OS drops datagrams when a socket's buffer is full. A sender at full budget toward one member sends
  1,024 datagrams of 1,200 bytes in one pass, so each socket asks for buffers of `COOP_TP_SOCKET_BUFFER` bytes.
  Measured on Windows with the test's burst (0x200 packets of 1,400 bytes to one member, through the hub): 512 of 512
  arrived, four runs; with the OS's default buffers 107 and 153 of 512. Linux gives a socket at most
  `net.core.rmem_max` (212,992 bytes by default), less than is asked for; what a full pass loses there is not
  measured, and whether the game comes near a full budget in one frame is measured with the adapter.
- **Sockets.** They do not block: the thread that waits for a datagram and finds it gone when it reads (Linux may
  report one and then discard it for a bad checksum) goes on, checks its timers and can be stopped. A send the OS has
  no room for fails instead of waiting, and `coop_tp_send` answers 0. They are not inherited by a process the game
  starts, which would otherwise keep the hub's port bound after the game closed it.

The sockets are `plat_udp_*` in `runtime/platform/udp.c`, one file for Windows and Linux.

## What is not here yet

- The game does not call it. The backend object the game talks to (capacity, send, the packet count per pass) is
  connected in the adapter's pull requests.
- `dtls` and `relay`. They add a backend below the same five functions: pair links ([link.md](link.md), written and
  not connected yet), `challenge`, provisional seats.
- A kick. The hub has it; the transport gets a call for it when the session layer has a use.
- A measured loss time and datagram size. 10 s and 1,200 are the plan's starting values.

## Test

`tests/coop_transport_test.py` builds `tests/coop_transport_check.c` with the platform file of the system it runs
on, at `-O0` and `-O2`. Four games in one process, real sockets and threads: joining, ids and rosters; a fifth game
told the room is full; every size class between every pair, checked byte by byte; a message to all; what a transport
refuses to send; the budget; a wrong `src`, a stale generation, an oversize datagram and a `CARRIER` to all, sent by a
bare socket and seen not to arrive; the separate counters for "to all" at the sender and the receiver; a member that
leaves, one that falls silent, a hub that closes and one that never answers; a game that does not poll while it
loads; a queue that overflows; a second room on the same port with a given generation; a full budget of full packets
in one pass.

A second bare socket plays the hub for one joiner, to test what the hub would otherwise do first: `CHALLENGE` and the
cookie; a `WELCOME` with a creator or seat that is none; the `ALIVE` answer making up for notices that were never
sent; the transport's own receive filter; a member that stays while its hub answers and ends with `NO_ANSWER` when
the hub's address sends only what it does not take; `END` for another member, in another generation, and to `dst` 0;
a join that only ever gets `CHALLENGE`; a queue of nothing but room events; and a dead room whose port the next room
takes.
