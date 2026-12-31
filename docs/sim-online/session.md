# The co-op session and roster

The session is one game's view of the room it is in: who the members are, which of them this game is, who created
the room, the room's generation, and which game station each member is. This page is for whoever writes the add-on
registration and the game adapter on top of it. The code is `runtime/coop_session.c` (`coop_session.h`); below it is
the transport ([transport.md](transport.md)); the plan is issue #396.

Its user is the built-in add-on ([addon.md](addon.md)).

The session knows nothing of records, party entries or enemies. It does not read a message; it hands it on with the
member it came from.

## The interface

| The plan's name | Function | What it does |
|---|---|---|
| `coop_session_create` | `coop_session_create(s, config)` | opens a transport that creates a room; this game is the creator |
| `coop_session_join` | `coop_session_join(s, config)` | opens a transport that joins the room at `config->port` |
| `coop_session_leave` | `coop_session_leave(s)` | leaves; the creator's leaving ends the room for everyone |
| | `coop_session_poll(s)` | once per frame: takes what the transport has, updates the roster, runs the callbacks |
| `coop_roster_count` | `coop_roster_count(s)` | members, this game included; `coop_roster_mask` gives them as bits |
| | `coop_session_capacity(s)` | the room's seats, 2 to 4, as its creator set them |
| `coop_peer` | `coop_peer(s, id)` | the member with that peer id, or NULL; `coop_peer_at_station` finds it by station |
| `coop_on_peer` | `coop_on_peer(s, callback, context)` | another member joined or left |
| | `coop_on_session`, `coop_on_message` | the session started or ended; a whole message from a member |
| | `coop_session_last(s)` | the last session as it was when it ended: this game, the creator, the members then and the seats |
| | `coop_next_creator(roster, creator)` | the member that makes the room again: the lowest peer id besides the creator's, 0 with none |
| `coop_auth_owner` | `coop_auth_owner(s, domain)` | the owner's peer id for `COOP_DOMAIN_WORLD` and `COOP_DOMAIN_ENEMY`: the creator |
| `coop_auth_is_mine` | `coop_auth_is_mine(s, domain)` | whether this game is that owner |
| | `coop_session_send`, `coop_session_budget` | the transport's send and budget, by peer id, for members only |

The functions take a handle because a test runs several sessions in one process; a game has one. Everything is called
from the game's thread, and the callbacks run on it.

A session is `IDLE`, `JOINING` (the transport is open, the room has not answered) or `ACTIVE`. The roster, the ids, the
generation and the owner answer 0 or NULL unless it is `ACTIVE`.

## What is told, and in what order

| Callback | When |
|---|---|
| session started | this game has its seat. The roster holds this game alone at that moment |
| peer joined | another member, already in the roster when it is told. The members that were there before this game follow the start as joins |
| peer left | a member left, already out of the roster when it is told, with the hub's reason (0 when the hub's notice was lost) |
| message | a whole `CARRIER`, `STATE` or `LINK` message, with the member it came from |
| session ended | the session is over, with the reason; the session is `IDLE` and may be started again, also from this callback |

**An end is always the same sequence**, whatever caused it (this game left, the room closed, this game was lost or
kicked, the join was refused, the hub fell silent): every other member is reported as left with the end's reason,
lowest peer id first, then the transport is closed, then the end is reported. So the adapter removes remote players
in one place, the "peer left" callback, and when the end is told the room's port is free again. A join that fails
reports the end alone.

**The creator leaves.** On `loopback` and `dtls` the hub is in the creator's game, so the room ends for everyone and
each session ends with the hub's reason (`COOP_HUB_CLOSED`, or `COOP_TP_NO_ANSWER` after a silence). If a room goes on
without its creator (a hub that is not in its game), the session ends itself when it hears that the creator left,
with `COOP_SESSION_OWNER_LEFT`: the world and the enemies were the creator's, and nothing is promoted (issue #396,
"The owner leaves", stage 1). Making the next room (stage 2) is the add-on's ([addon.md](addon.md), "The room starts
again"); what it needs from this layer is below.

**A callback may leave.** `coop_session_leave` from inside a callback stops the telling at once: nothing more of that
poll is reported except the members as left and the end, and the transport is closed after its poll has returned, as
its contract asks.

**A callback may not poll or free.** `coop_session_poll` from inside a callback does nothing, in the transport's poll
and during an end alike: the adapter removes a remote player in the "peer left" callback, that runs game code, and a
frame tick reached from there must not take the session through its end a second time. `coop_session_create` and
`coop_session_join` start the next session from the "session ended" callback only; from any other callback they
answer 0. `coop_session_free` is never called from a callback; it leaves first and tells the end, and a create or
join from that end answers 0, so no transport is left open behind a freed session.

## Peer ids and stations

A member has two numbers:

- its **peer id**, 1 to 4, from the hub; messages are sent by it;
- its **station**, the number the game's own network code knows it by. The game treats station 1 as the host
  (*Read*, issue #396 section 6), so the creator is station 1 in every generation.

`coop_station_of(id, creator)` is the map: 1 for the creator, and 2, 3, 4 for the other peer ids in rising order.

| Creator | Peer 1 | Peer 2 | Peer 3 | Peer 4 |
|---|---|---|---|---|
| 1 | 1 | 2 | 3 | 4 |
| 2 | 2 | 1 | 3 | 4 |
| 3 | 2 | 3 | 1 | 4 |
| 4 | 2 | 3 | 4 | 1 |

It depends on the two numbers alone, not on who is in the room or in what order they came, so every game works out
the same station for the same member, and a game that joins late agrees with the others without being told. On
`loopback` and `dtls` the creator is always peer 1 and the station is the peer id. The other rows are for a room
that re-created itself under another creator on a hub that outlived the first.

A peer id is given out again after a member left (the hub holds the seat for 5 seconds first, as long as the game
holds the place). The new member has the same peer id and station and another **arrival number**: `CoopPeer.arrival`
counts the members this game has seen arrive in this session, itself first. Code that keeps something per member
keys it by peer id and compares the arrival number, never by a position in a list.

This is the plan's "a rejoin is a leave followed by a join with a new station" (issue #396, "Joining late") seen from
this layer: the game is told a leave and then a join of a new member, with nothing carried over. When the hub gives
that member the seat the old one had, the peer id and the station number are the same; it is the same free place, not
the same member, and the arrival number says so.

## Authority

Both domains, `WORLD` (clock, weather, story state, fast travel) and `ENEMY` (which enemies exist and what they do),
have one owner for the whole generation: the creator. `coop_auth_owner` answers its peer id and `coop_auth_is_mine`
whether that is this game; both answer 0 outside a session and for any other domain number. They are two names so
that the code that asks says what it asks about.

While an end is told the session is still `ACTIVE`, and the members leave the roster lowest peer id first. When the
creator is among them (the room ended, or the creator left a room that goes on), the "peer left" callbacks after its
own still get the creator from `coop_auth_owner` while `coop_peer` of that id is NULL. The owner is a peer id for the
generation, not a pointer into the roster.

## Generations

`coop_session_generation` is the room's generation, which a joiner learns from the hub. When a session ends, nothing
of it is kept except why it ended (`coop_session_last_end`), its generation
(`coop_session_last_generation`) and who was in it (`coop_session_last`). All other state is one struct that is cleared at the end, so a second session in
the same process starts from nothing: no member, arrival number or pending end of the first can be met in the second.

The game that makes a room's next session passes `generation_set` with the last generation plus one in the config,
and the others join it as a first join. Who that game is comes from `coop_next_creator`; when it does so is the
add-on's.

**0 is a generation.** The transport picks a first generation at random from all 65536 values, and "plus one" wraps
from 65535 to 0. `coop_session_generation` and `coop_session_last_generation` also answer 0 for "none", so neither is
the question "is there a session" or "was there one": `coop_session_state` and the "session started" callback are.
The session itself never reads 0 as "none".

## The transport underneath

A session runs on five functions and two questions (`CoopSessionTransport`: open, send, budget, poll, close; port,
generation). `coop_session_new(NULL, NULL)` takes the real transport. The test passes one that exists only in memory.

The session keeps to the transport's rules: it never closes the transport inside its poll, never polls it after
`ENDED`, and closes it exactly once. An event the transport's contract rules out (a second `JOINED`, a join of a
member that is there, a leave or a message of one that is not, an id that is no seat) changes nothing and is counted
(`coop_session_refused`).

## What is not here yet

- A kick. The hub has it; it comes with its first user.

## Test

`tests/coop_session_test.py` builds `tests/coop_session_check.c` with the platform file of the system it runs on, at
`-O0` and `-O2`.

Most of it runs on a fake transport in the test file: a room with seats and one queue per game, no sockets, threads
or clock, where the test decides when a game gets its seat and when a member goes. On it: a room of one, of three, a
fourth joining late; messages to one and to all and the budget; a member that leaves, the seat given out again, a
member lost, one kicked, a leave with no reason; the creator leaving a room that ends and one that goes on; a join
that is refused and a leave while joining; callbacks that leave on a start, a join, a message and a leave; a
peer-left callback that polls, while the room ends, while this game leaves, and before an end callback that creates
the next session; a free whose end callback tries to start a session; a second
generation in the same sessions with another creator, and one created from inside the end callback; a creator that
is not peer 1; ten kinds of event that break the contract. The fake also counts a close inside a poll, a second
close and a poll after the end.

Then three sessions run on the real transport's `loopback` backend: join, messages both ways, a member leaving and
joining again, the creator leaving, and the next generation created by another game on the same port.
