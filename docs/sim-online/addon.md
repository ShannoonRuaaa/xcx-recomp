# The built-in co-op add-on

`runtime/coop_addon.c` is the co-op add-on that comes with the recomp: native code that registers with the Online
routing table ([coop.md](coop.md), "The registration call") and makes or joins a co-op room when the player uses the
game's own Online cards. It is step 3b of jmars125/xcx-recomp#396, the piece between the screens and the session
([session.md](session.md)).

**What a room is so far.** Its session and roster: who is in it, with which peer id and game station, and who the
owner is. The log and the details screen show that. Nothing of the game's world is shared, no player of another game
appears, and no game object is read or written by this file. Sharing the world starts with the next step (4b).

It is off unless asked for, and the game runs as before without it.

## Turning it on

| `xcx.ini` key | Environment | Values | Default | What it does |
|---|---|---|---|---|
| `coop_addon` | `XCX_COOP_ADDON` | `0`, `1` | `0` | `1`: the add-on registers at start, so Online mode Co-op and Hybrid apply |
| `coop_port` | `XCX_COOP_PORT` | `0` to `65535` | `0` | the UDP port of a room this game creates; `0`: any free port |
| `coop_start` | `XCX_COOP_START` | `create`, or a passcode | unset | makes or joins a room at start, with no card |

All three are read at start. They have rows in the settings table (`runtime/cfg_rows/coop.inc`) and no row in the F1
menu and no line in `xcx.ini.example` yet: until a room shares the world there is nothing for a player in them.

With `coop_addon = 1` and `online_mode = coop` (or `hybrid`), the log at start shows:

```text
online: add-on co-op registered, serving create passcode
sim online: online mode coop: connect=game quick=game friends=game create=ext passcode=ext ...
```

An add-on a mod registered (`host.online.register_addon`) keeps the place: mods load first, one add-on registers at a
time, and the built-in one then stays out with a log line. With `coop_addon` unset or `0` nothing registers, and Co-op
and Hybrid run as Simulated, as before.

## A room from the cards

The add-on serves two cards, Create Private Squad (`create`) and Play in Private Squad (`passcode`), and has a details
screen (`ONLINE_ADDON_DETAILS`). Play with Friends and Quick Assignment are not its own: they stay with the mode's other
owner.

| The player | The add-on | The screens and the log |
|---|---|---|
| confirms Create Private Squad | opens a room (`coop_session_create`) and answers 2, pending | the game's busy window |
| | the session reports its start | the details screen opens with the passcode and `Players: 1 / 4`; `online_ext_session(1)`; `coop: session started: ...` |
| confirms Play in Private Squad and types a passcode | joins the room it names (`coop_session_join`) and answers 2 | the busy window |
| | the seat comes | the details screen, as above; the members already there follow as joins |
| | the room does not answer, or is full | the game's failure window: its own "squad not found" message for no answer, "The squad is full." for a full room; no session |
| | another game joins or leaves | the count on the details screen changes; `coop: peer 2 joined at station 2 ...` |
| presses Leave on the details screen | leaves the room (`coop_session_leave`); the creator's leaving ends it for everyone | `online_ext_session(0)`; `coop: session ended: left (reason 1) ...` |
| presses Start | nothing yet: a room has nothing to start | `coop: Start pressed with 2 in the room (members 0x3)`; the screen closes as the game's own does |
| | the room ends from the other side | a toast ("The squad has ended."), `online_ext_session(0)`, the end and its reason in the log |

A passcode that names no room (anything but 1 to 5 digits, 1 to 65535) is refused at once with a log line and the
game's own failure window. While this game is in a room a second create or join is refused; the join card then asks
with an empty text ([coop.md](coop.md), "The handlers"), and the answer is 1.

**The passcode is the room's port.** `loopback` is the one transport backend so far ([transport.md](transport.md)), so
a room is a UDP port on this computer, and its passcode is that port in decimal: up to five digits, which fit the
details screen's field. A backend that reaches another computer names a room in its own way; in the code that is two
functions (`passcode_of`, `port_of`), and nothing else here knows what a passcode is made of.

**The card's wait.** A create or a join answers 2 and the outcome answers the numbered wait once
(`online_addon_report_details` for a room that is up, `online_addon_report` for one that is not). When the wait times out, the host calls `leave`: the attempt is dropped and no answer is sent for it. When the
wait closed another way and the room came up all the same, the session is on and the log says the answer was not taken;
Leave ends it.

**When the session is told on.** `online_ext_session(1)` is called when this game has its seat, after the card's
answer, and `online_ext_session(0)` when the session ends, whichever way it ends. The creator is in its room alone
until someone joins; the game's screens see a squad from the start.

**The room across the title.** Going back to the title, or loading another save, does not end a room yet: the session
and `online_ext_session(1)` stay on into the save loaded next. While a room shares nothing that changes nothing in the
game. From step 4b on, when a room has players in the world, the return to the title ends the session, as the plan in
jmars125/xcx-recomp#396 has it.

**The words.** A room that does not answer, or a create or join that fails any other way, reports no text, so the
failure window shows the game's own message in the game's language. Four texts are the add-on's and English only so
far: "The squad is full.", the two toasts ("The squad has ended.", "You were removed from the squad.") and the details
screen's label "Players:". They get their words in the game's nine languages with step 4b.

## A room from the settings

`coop_start = create` makes a room at the first controller read, `coop_start = <passcode>` joins one, as the cards
would, with no card answered. It is for a second copy started beside the first and for runs with no player. It applies
only in Online mode Co-op or Hybrid with this add-on registered, and it is read once: a room that ended is not made
again.

Two copies on one computer, each with its own `xcx.ini` or environment:

```text
copy 1: online_mode = coop, coop_addon = 1, coop_start = create, coop_port = 24872
copy 2: online_mode = coop, coop_addon = 1, coop_start = 24872
```

```text
copy 1: coop: coop_start: creating a room on port 24872
        coop: session started: room on port 24872, generation 40218, this game is peer 1 at station 1, the owner is peer 1
        coop: peer 2 joined at station 2 (arrival 2): 2 in the room
copy 2: coop: coop_start: joining the room on port 24872
        coop: session started: room on port 24872, generation 40218, this game is peer 2 at station 2, the owner is peer 1
        coop: peer 1 joined at station 1 (arrival 2): 2 in the room
```

## Threads and cost

The cards' handlers run on the game's UI thread and the poll on the thread that reads the controller
(`ov_input.c` `npad_states`); the session takes calls from one thread at a time, so one lock is around every use of
it. The session's callbacks run inside that lock and call only the host's report functions. The first room of a run
also starts one thread, which sleeps until the game ends (below).

Without `coop_addon` the poll is one test of a flag per controller read. With the add-on registered and no room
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
- `coop_port`: the room's port, a taken port fails at once, a value that is no port means any free port;
- the join card: into another game's room; the room's end reaches the screens; a second session in the same process;
- passcodes that name no room, a room that does not answer (the game's own message) and a full room (its words);
- a wait that timed out is answered nothing, and a room that came up after its wait closed is on and can be left;
- `coop_start`: create and join, read once, ignored with a log line outside Co-op and Hybrid, when the add-on was let
  go and for a value that is neither;
- the game's end tells the members: by the close, and by the exit hook in a process that ends through `plat_exit`, with
  code 0 and with a crash's; an exit during a poll waits its turn, and one on the thread that holds the lock comes back
  after half a second.

Not covered by a test: the handlers called by the real card hooks in the game (the screens' side is
`tests/native_ui`), and two copies of the game. Those need the game and are the next step's ground.
