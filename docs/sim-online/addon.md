# The built-in co-op add-on

`runtime/coop_addon.c` is the co-op add-on that comes with the recomp: native code that registers with the Online
routing table ([coop.md](coop.md), "The registration call") and makes or joins a co-op room when the player uses the
game's own Online cards. It is the piece between the screens, the session ([session.md](session.md)) and the game
([provider.md](provider.md)); the plan is jmars125/xcx-recomp#396.

**What this file adds.** A room's session and roster: who is in it, with which peer id and game station, and who the
owner is, and the game's own play session between its members ([provider.md](provider.md)). The log and the details
screen show that. No game object is read or written by this file: the players and enemies of a room are in
[players.md](players.md) and [enemies.md](enemies.md).

It registers at start unless `coop_addon` is `0`. Registered, it only adds Co-op and Hybrid to the Online mode row and to
the online prompt at a save's load; the row's default stays Off, and until a player picks one of the two the game runs as
before.

## Turning it on

| `xcx.ini` key | Environment | Values | Default | What it does |
|---|---|---|---|---|
| `coop_addon` | `XCX_COOP_ADDON` | `0`, `1` | `1` | `1`: the add-on registers at start, so Online mode Co-op and Hybrid apply; `0` keeps it out |
| `coop_port` | `XCX_COOP_PORT` | `0` to `65535` | unset | the UDP port of a room this game creates. Unset: `24872` for a room open to other computers, any free port for one on this computer; `0`: any free port. An internet room also needs it reachable on the next in line ([The room starts again](#the-room-starts-again)) |
| `coop_network` | `XCX_COOP_NETWORK` | `0`, `1` | `0` | `1`: a room this game creates is open to other computers, and its passcode is an invite. Joining needs no setting |
| `coop_address` | `XCX_COOP_ADDRESS` | `a.b.c.d` or `a.b.c.d:port`, up to three | unset | addresses for the invite besides this computer's own: the router's, or one on a private network. The next in line needs its own too |
| `coop_secret` | `XCX_COOP_SECRET` | 8 letters and digits (no `U`) | unset | the room's secret; unset: a new one for each room. With `coop_port` set too, the invite is the same every time |
| `coop_start` | `XCX_COOP_START` | `create`, or a passcode | unset | makes or joins a room at start, with no card |
| `coop_players` | `XCX_COOP_PLAYERS` | `2`, `3`, `4` | `2` | the seats of a room this game creates, this game included. A join takes the room's |

`coop_addon` and `coop_start` are read at start, the others when a room is made or joined; `coop_port` is kept from
there for the whole squad. They have rows in the settings table (`runtime/cfg_rows/coop.inc`). `coop_players`,
`coop_network`, `coop_port` and `coop_address` have lines in `xcx.ini.example` and rows in the F1 menu, on the Game tab
under Online mode: **Co-op players** (the game's own create window has no choice of room size), **Open to other
computers**, **Port** and **Address**. **Port** and **Address** open the text entry. **Port** shows the port the next
room takes, or that it takes any free one. **Address** shows only whether one is set, so that it stays out of
screenshots. An entry that is not a port or an address is refused and the setting stays.
The rows show only with the add-on registered, and are grayed in Online mode Off and Simulated. A room keeps its seats
until it ends; a join past them is turned away as a full room. How to use them:
[playing co-op with friends](../coop-with-friends.md).

A port that can't be opened is told on the screen, with its number: the failure window of the create card, or a toast
for a room of `coop_start` and for a room that could not start again.

With `online_mode = coop` (or `hybrid`) and `coop_addon` at its default, the log at start shows:

```text
online: add-on co-op registered, serving create passcode
sim online: online mode coop: connect=sim quick=sim friends=game create=ext passcode=ext members=sim ...
```

An add-on a mod registered (`host.online.register_addon`) keeps the place: mods load first, one add-on registers at a
time, and the built-in one then stays out with a log line. With `coop_addon = 0` nothing registers, and Co-op
and Hybrid run as Simulated.

## A room from the cards

The add-on serves two cards, Create Private Squad (`create`) and Play in Private Squad (`passcode`), and has a details
screen (`ONLINE_ADDON_DETAILS`). Play with Friends and Quick Assignment are not its own: they stay with the mode's other
owner.

| The player | The add-on | The screens and the log |
|---|---|---|
| confirms Create Private Squad | opens a room (`coop_session_create`) and answers 2, pending | the game's busy window |
| | the session reports its start | the details screen opens with the passcode and `Players: 1 / 2` (the second number is the room's seats); `online_ext_session(1)`; `coop: session started: ...`; `coop: the details screen shows 1 / 2` |
| confirms Play in Private Squad and types a passcode | joins the room it names (`coop_session_join`) and answers 2 | the busy window |
| | the seat comes | the details screen, as above; the members already there follow as joins, and the count they make reaches the screen once it is open |
| | the room does not answer, or is full | the game's failure window: its own "squad not found" message for no answer, "The squad is full." for a full room; no session |
| | another game joins or leaves | the count on the details screen changes; `coop: peer 2 joined at station 2 ...`; `coop: the details screen shows 2 / 2` |
| presses Leave on the details screen | leaves the room (`coop_session_leave`); when the creator leaves with two or more others, they get a new room (below) | `online_ext_session(0)`; `coop: session ended: left (reason 1) ...` |
| presses Start (Return to Game when the screen was opened in the field, Start Game at a load) | nothing yet: a room has nothing to start | `coop: Start pressed with 2 in the room (members 0x3)`; the screen closes as the game's own does |
| | the room ends from the other side | when the creator went and two or more games are left, the room starts again (below). Otherwise a toast ("The squad has ended."), `online_ext_session(0)`, the end and its reason in the log. If the details screen is up, the game also shows its own window for a squad that ended and closes the screen |

A passcode that names no room (neither a port, 1 to 65535, nor an invite) is refused at once with a log line and the
game's own failure window. While this game is in a room a second create or join is refused; the join card then asks
with an empty text ([coop.md](coop.md), "The handlers"), and the answer is 1.

**A mod that isn't for co-op.** While one runs, no room is made or joined, by a card, by `coop_start` or for a second player on this PC: `begin` in
`runtime/coop_addon.c` asks `online_kept_out` ([coop.md](coop.md)) for every one of them, logs it and answers a card's wait with the reason. In a
room, while one is made or joined and while it starts again, such a mod can't be turned on ([mod-catalog-cards.md](../mod-catalog-cards.md#a-mod-that-isnt-for-co-op)).

**What a passcode is.** For a room on this computer its port in decimal, up to five digits, which fit the details
screen's field. For a room with `coop_network = 1` an invite ([invite.md](invite.md)), which does not fit: the screen
puts it on the clipboard and the field says "Copied". The join card takes either, typed or pasted. A room of the first
kind is on the transport's `loopback` backend, one of the second on `dtls`.

**The card's wait.** A create or a join answers 2 and the outcome answers the numbered wait once
(`online_addon_report_details` for a room that is up, `online_addon_report` for one that is not). When the wait times out, the host calls `leave`: the attempt is dropped and no answer is sent for it. When the
wait closed another way and the room came up all the same, the session is on and the log says the answer was not taken;
Leave ends it.

**When the session is told on.** `online_ext_session(1)` is called when this game has its seat, after the card's
answer, and `online_ext_session(0)` when the session ends, whichever way it ends. The creator is in its room alone
until someone joins; the game's screens see a squad from the start.

**The room across the title.** Going back to the title leaves the room (`coop_addon_title`, called by
`runtime/sim_online.c` where it notices the title), with the toast of a room that ended.

**The words.** A room that does not answer, or a create or join that fails any other way, reports no text, so the
failure window shows the game's own message in the game's language. Eight texts are the add-on's: "The squad is full.",
the toasts ("The squad has ended.", "You were removed from the squad.", "The squad is restarting.", "The squad is now
yours."), the port that is in use or blocked, the details screen's label "Players:" and its "Copied". They are in the text catalog (`UI_COOP_*` in `runtime/ui_text.c` and `runtime/i18n/`) and follow the
game's language like the menu's own texts, with the game's own word for a squad in each (machine-assisted, as the README
says of the menu's translations). The label, the toasts and "The squad is full." are written into rows of the game's
tables, which hold the text of the language the game runs in ([05-native-ui-hooks.md](../mods/05-native-ui-hooks.md),
"The details screen"); `tests/coop_addon_text_test.py` checks that every language's text fits its rows. The two toasts
of a room that starts again and the toast of a port that is in use are the recomp's own toasts instead
(`mod_action_toast`), which show in the field; the overlay's font takes their glyphs for the game's language (`fonts_up` in `runtime/ui/menu.cpp`). "Copied" goes
into the passcode field, whose numeral font has ASCII and Latin-1 only, so it stays English in Japanese, Korean and both
Chinese scripts. A modified table is not touched: the details screen then shows the player count with no label beside
it, a toast is not shown, and a full room gets the game's own message for a squad that was not found.

## A room from the settings

`coop_start = create` makes a room at the first controller read, `coop_start = <passcode>` joins one, as the cards
would, with no card answered. It is for a second copy started beside the first and for runs with no player. It applies
only in Online mode Co-op or Hybrid with this add-on registered, and it is read once: after a room that ended, the
setting is not used again (a room whose creator went is made again, below). The one exception is the
[split screen](../split-screen.md), which both games start this way: a room that ended without its player leaving is
made again on the same port, and joined again, every five seconds until it works. With `coop_network = 1` no screen
shows the invite of such a room, so it is put on the clipboard.

Two copies on one computer, each with its own `xcx.ini` or environment:

```text
copy 1: online_mode = coop, coop_start = create, coop_port = 24872
copy 2: online_mode = coop, coop_start = 24872
```

For a third or fourth copy, copy 1 also sets `coop_players` to 3 or 4.

```text
copy 1: coop: coop_start: creating a room on port 24872
        coop: session started: room on port 24872, generation 40218, this game is peer 1 at station 1, the owner is peer 1, 2 seats
        coop: peer 2 joined at station 2 (arrival 2): 2 in the room
copy 2: coop: coop_start: joining the room on port 24872
        coop: session started: room on port 24872, generation 40218, this game is peer 2 at station 2, the owner is peer 1, 2 seats
        coop: peer 1 joined at station 1 (arrival 2): 2 in the room
```

## The room starts again

When the creator leaves or is lost and two or more games are left, they get a new room without anyone typing a
passcode. With one game left, the room ends as it always did; so it does for a kick, for this game's own leave and at
the title.

**Who creates it.** The member with the lowest peer id besides the creator's (`coop_next_creator`, [session.md](session.md)).
Every member works that out from the roster it had, so they agree with nothing sent. The new room has the same seats,
the next generation, and the new creator is its peer 1 at station 1. If that creator goes too, the same happens again.

**How the others find it.** A step of its own (`again_room`), apart from who creates and from making or joining the
room, so another way to meet (a relay's room) goes there.

- A room on this computer: the same port.
- A room between computers: the next in line tells the other members where it would listen, its addresses as an invite
  would hold them ([invite.md](invite.md)), over the links of the room. It tells them again when the roster changes and
  every 5 seconds. Nobody else's addresses are sent. The others keep them until the session ends, never log them, and
  join with the room's secret. The new creator listens on the `coop_port` it had when it joined, or without one on the
  port the room had.
  A game that never got the addresses says so in the log and its squad ends.
- Across the internet, the next in line needs what a creator needs: a reachable `coop_port` and a `coop_address`
  ([invite.md](invite.md)). Without them nobody can join its room, and the squad ends after the 30 seconds.

**What the player sees.** The squad stays on for the screens (`online_ext_session` is not turned off), and a toast says
"The squad is restarting.". The game's own play session is ended and started again under the new room
([provider.md](provider.md)). The new creator gets "The squad is now yours." when the first member is back. The details
screen shows the new room's passcode from then on (`online_addon_session_passcode`); for a room between computers that
is a new invite, which the screen puts on the clipboard when it is opened, not before. A room made with `coop_start`
has no card to open, so the new creator's invite goes on the clipboard by itself.

**When it fails.** A restart has 30 seconds, from the end this game saw, to be up with another member in it: ending the
old play session alone can take close to 20 of them. Until then a join that does not get there is tried again. After
that the squad ends as it would have, with its toast. If the next in line goes too before the room is up, the others
wait the 30 seconds and the squad ends. While the restart runs a create or a second join is refused, the join card
answers as in a squad, and Leave ends it. A give-up of the add-on or the return to the title ends it with the toast of
an ended squad, in the field too.

```text
coop: session ended: the room closed (reason 4), room on port 24880
coop: the room starts again: this game creates it
coop: session started: room on port 24880, generation 20298, this game is peer 1 at station 1, the owner is peer 1, 3 seats
coop: the room is up again
coop: peer 2 joined at station 2 (arrival 2): 2 in the room
coop: the room is this game's now
```

## Threads and cost

The cards' handlers run on the game's UI thread and the poll on the thread that reads the controller
(`ov_input.c` `npad_states`); the session takes calls from one thread at a time, so one lock is around every use of
it. The session's callbacks run inside that lock and call only the host's report functions. The first room of a run
also starts one thread, which sleeps until the game ends (below).

With `coop_addon = 0` the poll is one test of a flag per controller read. With the add-on registered and no room
wanted it is that test and one atomic load. With a room, each controller read takes the lock and polls the session,
which hands over what the transport's own thread received.

When the game ends, it leaves the room, so the other members are told at once and do not wait for the keep-alive to
miss this game. A game run ends in `plat_exit` (the window closed, the game's own exit, the end of a `--seconds` run)
or on purpose by the OS (Ctrl+C, the console closed, log-off), and both run the exit hook: `main.c` `exit_hook` calls
`coop_addon_exit`, then removes the run marker. The hook also runs at the end of a crash report, where the thread may
hold the add-on's lock or be one of the transport's own, and on Linux in a signal handler. So it does not leave by
itself: it wakes the sleeping thread, which does, and waits until the room is left, for half a second at most (a leave
takes about 20 ms). The wake takes no lock either, since the signal can interrupt the sleeping thread itself; then no
thread is left to do the leave, the wait runs out, and the members see the game lost by the keep-alive.
`coop_addon_close`, after `rt_boot`, is for a guest that returns. A process that is killed tells nobody; its members
see it lost by the keep-alive too.

## What is tested

`tests/coop_addon_test.py` builds `tests/coop_addon_check.c`, which includes the add-on's source and plays the host
around it: the settings, the log, the registration, the cards' waits and reports, the toast and
`online_ext_session`. The session, the transport and the loopback backend are the real ones, and the other members of
a room are sessions the test opens beside the add-on's. No game files.

- it registers only with the setting, not over another add-on, and a refused registration starts nothing;
- what it registers: the two cards, the details screen, no credit of its own;
- the create card: pending, then the answer with the passcode and the session on, in that order; other games join by
  the passcode and leave; the count follows; a second create or join is refused; Leave ends it with no toast;
- `coop_port`: the room's port, a taken port fails at once with its number on the screen (the create card,
  `coop_start` and a room that starts again), a value that is no port is ignored; a room open to other computers takes
  24872 without one, a room on this computer any free port; the next in line keeps the value it had at the join;
- what the F1 menu's **Port** and **Address** rows accept, and what the **Port** row shows;
- the join card: into another game's room; the room's end reaches the screens; a second session in the same process;
- a mod that isn't for co-op: create, join and both kinds of `coop_start` are refused with the reason, once;
- passcodes that name no room, a room that does not answer (the game's own message) and a full room (its words);
- `coop_players`: the default of two seats turns a third game away, a joiner shows the seats of the room it joined, a
  value that is no room size means two;
- a room by invite: its addresses, the card's answer, another game joining by it, another secret refused, the join card
  with an invite typed small and without hyphens whose first two addresses do not answer, the settings' own secret, the
  clipboard, and no invite in the log;
- a wait that timed out is answered nothing, and a room that came up after its wait closed is on and can be left;
- `coop_start`: create and join, read once, ignored with a log line outside Co-op and Hybrid, when the add-on was let
  go and for a value that is neither;
- a room that starts again: the next in line creates it and the others join it, twice in a row, after a creator that
  left and one that was lost, after another member had left before, and by invite with the addresses the next in line
  sent; a room by invite whose creator falls silent, with three and four games; an end with one game left, a kick and
  a restart that fails or is left end the squad as before;
- the game adapter's side: it is told of the room, the members and their messages, sends by station, and the return to
  the title leaves the room;
- the split screen's room: made again on its port after the return to the title, and not after a leave;
- the game's end tells the members: by the close, and by the exit hook in a process that ends through `plat_exit`, with
  code 0 and with a crash's; an exit during a poll waits its turn, and one on the thread that holds the lock comes back
  after half a second.

Not covered by a test: the handlers called by the real card hooks in the game (the screens' side is
`tests/native_ui`), and two copies of the game. Those need the game and are the next step's ground.
